/// The plan that makes the code of Baseline for one CodeBlock beside the program. After jit/BaselineJITPlan.cpp and .h of JavaScriptCore (two-clause BSD).
///
/// The code belongs to the UnlinkedCodeBlock and serves every CodeBlock of it, so no collection stops this compile: the plan keeps its CodeBlock alive until somebody cancels it.
#include "baseline.h"
#include "executable.h"
#include <stdlib.h>

typedef struct BaselineJITPlan { JITPlan base; BaselineJITCode *jitCode; } BaselineJITPlan;
static BaselineJITPlan *plan(JITPlan *base) { return (BaselineJITPlan *)base; }

static CompilationPath compileInThread(JITPlan *base)
{
    CodeBlock_updatePredictionsConcurrently(base->codeBlock);
    Safepoint safepoint = { .plan = base };
    Safepoint_begin(&safepoint, false);
    BaselineJITCode *jitCode = JIT_compileAndLinkWithoutFinalizing(base->vm, &base->arena, base->codeBlock, JITCompilationCanFail);
    if (!Safepoint_end(&safepoint))
        return CancelPath;
    plan(base)->jitCode = jitCode;
    return BaselinePath;
}
/// WTF::crossModifyingCodeFence: the thread that will run the code has not written it.
static void crossModifyingCodeFence(void)
{
#if defined(__aarch64__)
    __asm__ volatile("isb sy" : : : "memory");
#elif defined(__x86_64__)
    uint32_t a = 0, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d) : : "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
static CompilationResult finalize(JITPlan *base)
{
    CodeBlock *codeBlock = base->codeBlock;
    BaselineJITCode *jitCode = plan(base)->jitCode;
    plan(base)->jitCode = NULL;
    CompilationResult result = JIT_finalizeOnMainThread(codeBlock, jitCode);
    switch (result) {
    case CompilationFailed:
        CodeBlock_dontJITAnytimeSoon(codeBlock);
        codeBlock->didFailJITCompilation = true;
        return result;
    case CompilationSuccessful:
        crossModifyingCodeFence();
        ScriptExecutable_installCode(codeBlock);
        CodeBlock_jitNextInvocation(codeBlock);
        return result;
    case CompilationInvalidated:
    case CompilationDeferred: break;
    }
    abort();
}
/// The memory for code belongs to the runtime, which destroy() may not touch: finished code of a plan that nobody wants goes here.
static void cancel(JITPlan *base)
{
    BaselineJITCode *jitCode = plan(base)->jitCode;
    plan(base)->jitCode = NULL;
    if (jitCode)
        JITCode_deref(base->vm, &jitCode->base);
    JITPlan_cancel(base);
}
static size_t codeSize(const JITPlan *base)
{
    const BaselineJITCode *jitCode = ((const BaselineJITPlan *)base)->jitCode;
    return jitCode ? jitCode->base.code->size : 0;
}
/// The interpreter asks at its next turn or call, not only when its counter runs out.
static void notifyReady(JITPlan *base)
{
    JITPlan_notifyReady(base);
    ExecutionCounter_forceSlowPathConcurrently(&base->codeBlock->unlinkedCode->llintExecuteCounter);
}
static bool isKnownToBeLiveAfterGC(JITPlan *base) { return base->stage != JITPlanStage_Canceled; }
static bool isKnownToBeLiveDuringGC(JITPlan *base, SlotVisitor *visitor)
{
    (void)visitor;
    return base->stage != JITPlanStage_Canceled;
}

const JITPlanMethods baselineJITPlanMethods = {
    .compileInThreadImpl = compileInThread, .finalize = finalize, .cancel = cancel, .codeSize = codeSize, .notifyReady = notifyReady,
    .isKnownToBeLiveAfterGC = isKnownToBeLiveAfterGC, .isKnownToBeLiveDuringGC = isKnownToBeLiveDuringGC,
};
/// Only a function with code of Baseline is merged into another one, so its realm is ready for compiler threads before any DFG asks.
void VM_readyConstantsForCode(JSGlobalObject *ctx);
__attribute__((weak)) void VM_readyConstantsForCode(JSGlobalObject *ctx) { (void)ctx; }
JITPlan *BaselineJITPlan_create(CodeBlock *codeBlock)
{
    VM_readyConstantsForCode(codeBlock->globalObject);
    return JITPlan_create(sizeof(BaselineJITPlan), &baselineJITPlanMethods, JITCompilationMode_Baseline, codeBlock);
}
/// The name that the interpreter calls (LLIntSlowPaths.h).
JITPlan *BaselineJITPlan_new(CodeBlock *codeBlock);
JITPlan *BaselineJITPlan_new(CodeBlock *codeBlock) { return BaselineJITPlan_create(codeBlock); }
