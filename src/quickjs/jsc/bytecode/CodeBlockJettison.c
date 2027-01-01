/// Throwing code away. After CodeBlock::jettison, tallyFrequentExitSites and hasOnlyExitedInOwnCode of bytecode/CodeBlock.cpp (three-clause BSD) and profiler/ProfilerJettisonReason.h (two-clause).
/// Two things are done: a frame that comes back into this code leaves it at its next invalidation point, and nobody enters it any more. The memory stays until no look at the stack finds it.
#include "CodeBlockWanted.h"
#include "CodeLife.h"
#include "osr.h"
#include "watch.h"

__attribute__((weak)) void OSRExitBase_considerAddingAsFrequentExitSite(const OSRExitBase *e, CodeBlock *profiledCodeBlock, ExitingJITType jitType);

enum { maxUncountedReoptimizations = 3 };

static bool isSpeculationFailure(JettisonReason reason)
{
    switch (reason) {
    case JettisonDueToOSRExit: case JettisonDueToUnprofiledWatchpoint: case JettisonDueToBaselineLoopReoptimizationTrigger: case JettisonDueToBaselineLoopReoptimizationTriggerOnOSREntryFail:
        return true;
    case JettisonDueToSingletonInvalidation: case JettisonDueToWeakReference: case JettisonDueToDebuggerBreakpoint: case JettisonDueToDebuggerStepping: case JettisonDueToOldAge:
    case JettisonDueToVMTraps: case NotJettisoned:
        return false;
    }
    __builtin_trap();
}
static bool isGeneratorOrAsyncFunctionBody(SourceParseMode mode)
{
    return mode == SourceParseMode_GeneratorBodyMode || mode == SourceParseMode_AsyncFunctionBodyMode || mode == SourceParseMode_AsyncArrowFunctionBodyMode || mode == SourceParseMode_AsyncGeneratorBodyMode;
}

typedef struct ExitLook { bool onlyCoverageExits, sawExit, sawForeign; } ExitLook;
static void considerExit(void *opaque, const OSRExitBase *exit)
{
    ExitLook *look = opaque;
    if (!exitKindMayJettison((ExitKind)exit->kind))
        return;
    look->sawExit = true;
    look->sawForeign |= (look->onlyCoverageExits && exit->kind != ExitKind_InadequateCoverage) || exit->codeOriginForExitProfile.inlineCallFrame;
}
/// An exit into a function that was merged in need not refresh what the next compile reads of that one, so it counts.
static bool hasOnlyExitedInOwnCode(CodeBlock *code, bool onlyCoverageExits)
{
    ExitLook look = { .onlyCoverageExits = onlyCoverageExits };
    if (JITCode_isOptimizingJIT(CodeBlock_jitType(code)))
        code->jitCode->vtable->forEachTakenExit(code->jitCode, code, considerExit, &look);
    return look.sawExit && !look.sawForeign;
}
static bool isUncountableAfterExits(CodeBlock *code, const CodeBlock *baseline, JettisonReason reason)
{
    bool isGeneratorBody = isGeneratorOrAsyncFunctionBody((SourceParseMode)baseline->unlinkedCode->parseMode);
    if (reason == JettisonDueToBaselineLoopReoptimizationTrigger)
        return hasOnlyExitedInOwnCode(code, isGeneratorBody);
    if (reason == JettisonDueToOSRExit && !isGeneratorBody && (int32_t)CodeBlock_bytecodeCost(baseline) >= Options.valueProfileFillingRateMonitoringBytecodeCost)
        return hasOnlyExitedInOwnCode(code, true);
    return false;
}
static void noteUncountedReoptimization(CodeBlock *baseline)
{
    if (baseline->uncountedReoptimizations < UINT8_MAX)
        baseline->uncountedReoptimizations++;
}
static void countReoptimization(CodeBlock *code, JettisonReason reason, ReoptimizationMode mode)
{
    CodeBlock *baseline = CodeBlock_baselineAlternative(code);
    if (mode == DontCountReoptimization) {
        if (reason == JettisonDueToSingletonInvalidation)
            noteUncountedReoptimization(baseline);
    } else if (baseline->uncountedExitReoptimizations < maxUncountedReoptimizations && isUncountableAfterExits(code, baseline, reason)) {
        baseline->uncountedExitReoptimizations++;
        noteUncountedReoptimization(baseline);
    } else if (reason == JettisonDueToUnprofiledWatchpoint && baseline->uncountedWatchpointReoptimizations < maxUncountedReoptimizations) {
        baseline->uncountedWatchpointReoptimizations++;
        noteUncountedReoptimization(baseline);
    } else
        CodeBlock_countReoptimization(baseline);
}

typedef struct ExitTally { CodeBlock *profiled; ExitingJITType type; } ExitTally;
static void tallyExit(void *opaque, const OSRExitBase *exit)
{
    const ExitTally *tally = opaque;
    if (OSRExitBase_considerAddingAsFrequentExitSite)
        OSRExitBase_considerAddingAsFrequentExitSite(exit, tally->profiled, tally->type);
}
static void letGoOfStub(void *opaque, PropertyInlineCache *cache) { (void)opaque; PropertyInlineCache_deref(cache); }

void CodeBlock_jettison(CodeBlock *code, JettisonReason reason, ReoptimizationMode mode, const FireDetail *detail)
{
    VM *vm = code->vm;
    JITType type = CodeBlock_jitType(code);
    bool isOptimized = JITCode_isOptimizingJIT(type), isCollecting = VM_heap(vm)->isCollecting;
    (void)detail;
    RELEASE_ASSERT(reason != NotJettisoned && (isOptimized || reason == JettisonDueToOldAge));
    code->isJettisoned = true;
    if (type == JITType_DFGJIT && isSpeculationFailure(reason))
        code->unlinkedCode->quickDFGTierUp = TriState_False;
    if (type == JITType_FTLJIT && isSpeculationFailure(reason))
        code->unlinkedCode->quickFTLTierUp = false;
    if (code->jitCode && code->jitCode->vtable->forEachPropertyInlineCache) {
        Lock_lock(&code->lock);
        code->jitCode->vtable->forEachPropertyInlineCache(code->jitCode, code, letGoOfStub, NULL);
        Lock_unlock(&code->lock);
    }

    Heap_incrementDeferralDepth(vm);
    if (isOptimized)
        code->jitCode->vtable->clearWatchpoints(code->jitCode, code);
    if (reason != JettisonDueToOldAge && !code->jitCode->vtable->invalidate(code->jitCode, code)) {
        RELEASE_ASSERT(code != CodeBlock_replacement(code) || (isCollecting && !Heap_isMarked(code->ownerExecutable)));
        Heap_decrementDeferralDepth(vm);
        return;
    }
    countReoptimization(code, reason, mode);

    if (code == CodeBlock_replacement(code)) {
        if (code->alternative)
            CodeBlock_optimizeAfterWarmUp(code->alternative);
        if (isOptimized && reason != JettisonDueToOldAge && reason != JettisonDueToVMTraps) {
            ExitTally tally = { code->alternative, type == JITType_DFGJIT ? ExitFromDFG : ExitFromFTL };
            code->jitCode->vtable->forEachTakenExit(code->jitCode, code, tallyExit, &tally);
        }
        if (!isCollecting || Heap_isMarked(code->ownerExecutable)) {
            if (code->alternative)
                ScriptExecutable_installCode(code->alternative);
            else
                ScriptExecutable_removeCode(vm, code->ownerExecutable, (CodeSpecializationKind)code->specializationKind);
        }
    }
    CodeBlock_unlinkOrUpgradeIncomingCalls(vm, code, NULL);
    Heap_decrementDeferralDepth(vm);
}
