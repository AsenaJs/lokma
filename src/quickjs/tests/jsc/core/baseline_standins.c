/// Stand-ins for what Baseline asks of parts that are not joined yet, all weak: the real one takes the place when it is linked. After Baseline's core's tests/jsc/baseline/standins.c. And the counts of a run.
#include "baseline.h"
#include "thunks.h"
#include "options.h"
#include "ExecutableAllocator.h"
#include "LinkBuffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// The DFG's parser: no function can go to DFG yet. PROFILING=1 lets Baseline write its profiles and counters all the same.
__attribute__((weak)) CapabilityLevel DFG_capabilityLevel(CodeBlock *codeBlock)
{
    (void)codeBlock;
    return getenv("PROFILING") ? CanCompile : CannotCompile;
}

/// Every machine code of Baseline that was made: link.py puts this in front of the function of the same name.
_Atomic uint32_t Baseline_compiled, Baseline_refused, Baseline_bytes;
CompilationResult __real_JIT_finalizeOnMainThread(CodeBlock *codeBlock, BaselineJITCode *jitCode);
CompilationResult __wrap_JIT_finalizeOnMainThread(CodeBlock *codeBlock, BaselineJITCode *jitCode)
{
    const uint32_t size = jitCode ? (uint32_t)jitCode->base.code->size : 0;
    const CompilationResult result = __real_JIT_finalizeOnMainThread(codeBlock, jitCode);
    if (result == CompilationSuccessful) {
        Baseline_compiled++;
        Baseline_bytes += size;
    } else
        Baseline_refused++;
    return result;
}
/// How often a running loop went on in machine code.
_Atomic uint32_t Baseline_enteredLoops;
UGPRPair __real_llint_loop_osr(CallFrame *callFrame, const uint8_t *pc), __wrap_llint_loop_osr(CallFrame *callFrame, const uint8_t *pc);
UGPRPair __wrap_llint_loop_osr(CallFrame *callFrame, const uint8_t *pc)
{
    const UGPRPair answer = __real_llint_loop_osr(callFrame, pc);
    Baseline_enteredLoops += !!answer.first;
    return answer;
}

static const char *const opcodeNames[numOpcodeIDs] = {
#define OP(name, ...) [op_##name] = #name,
    FOR_EACH_BYTECODE_ID(OP)
#undef OP
};
/// For table.py: how many texts were compiled, and which instruction stopped each of the others.
void Baseline_say(FILE *to)
{
    fprintf(to, "BASELINE compiled %u refused %u bytes %u loops %u\n", Baseline_compiled, Baseline_refused, Baseline_bytes, Baseline_enteredLoops);
    for (uint32_t i = 0; i < numOpcodeIDs; i++)
        if (JIT_missingOpcodeCounts[i])
            fprintf(to, "MISSING %s %u\n", opcodeNames[i], JIT_missingOpcodeCounts[i]);
}

static ExecutableMemoryHandle *stops(VM *vm)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *masm = MacroAssembler_new(&arena);
    breakpoint(masm);
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(masm, vm, Profile_Thunk, JITCompilationMustSucceed), "stand-in");
    Arena_end(&arena);
    return code;
}
/// The handlers by name to the stubs of the FTL: a handler that nobody has written stops the program when it is entered.
#define ONE(name, generator) __attribute__((weak)) ExecutableMemoryHandle *generator(void) { return stops(NULL); }
INLINE_CACHE_SHARED_EAGER_THUNKS(ONE) INLINE_CACHE_SHARED_LAZY_THUNKS(ONE)
#undef ONE
#define ONE(name, generator) __attribute__((weak)) ExecutableMemoryHandle *generator(VM *vm) { return stops(vm); }
RUNTIME_EAGER_THUNKS(ONE) INLINE_CACHE_RUNTIME_LAZY_THUNKS(ONE)

/// The caches: for a place of Baseline it is MacroAssembler::repatchCall.
__attribute__((weak)) void ftlThunkAwareRepatchCall(CodeBlock *codeBlock, void *callLocation, const void *newCallee)
{
    (void)codeBlock;
    MacroAssembler_repatchPointer(callLocation, (uint64_t)(uintptr_t)newCallee);
}

/// Block 3: no code of DFG comes back. operationOptimize then waits longer, as after any failure.
__attribute__((weak)) CompilationResult DFG_compile(VM *vm, CodeBlock *codeBlock, CodeBlock *profiledDFGCodeBlock, JITCompilationMode mode, BytecodeIndex index, const OptionalJSValue *values, uint32_t count,
    const DeferredCompilationCallback *callback, void *context)
{
    (void)vm, (void)codeBlock, (void)profiledDFGCodeBlock, (void)mode, (void)index, (void)values, (void)count, (void)callback, (void)context;
    return CompilationFailed;
}
