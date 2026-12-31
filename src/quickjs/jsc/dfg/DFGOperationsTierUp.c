/// What code of the DFG calls when its counter towards the FTL is full: operationTriggerTierUpNow, operationTriggerTierUpNowInLoop, operationTriggerOSREntryNow and what they share. After
/// dfg/DFGOperations.cpp and JITCode::reconstruct of dfg/DFGJITCode.cpp of JavaScriptCore (two-clause BSD).
#include "DFGTierUp.h"
#include "VM.h"
#include "dfg_codegen.h"
#include "executable.h"
#include "frame.h"
#include "ftl.h"
#include "operations.h"
#include "options.h"
#include "plan.h"
#include <stdio.h>
#include <stdlib.h>


DFGTierUpEntry *DFGJITCode_tierUpEntry(const DFGJITCode *code, BytecodeIndex loop)
{
    for (uint32_t i = 0; i < code->tierUpEntryCount; i++) {
        if (code->tierUpEntries[i].loop == loop)
            return &code->tierUpEntries[i];
    }
    return NULL;
}
/// tierUpEntryTriggers.size().
static uint32_t triggerCount(const DFGJITCode *code)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < code->tierUpEntryCount; i++)
        count += code->tierUpEntries[i].canOSREnter;
    return count;
}
/// The compiler thread writes a trigger too, when a compile becomes ready.
static uint8_t triggerOf(const DFGTierUpEntry *e) { return __atomic_load_n(&e->trigger, __ATOMIC_RELAXED); }
static void setTrigger(DFGTierUpEntry *e, DFGTriggerReason reason) { __atomic_store_n(&e->trigger, (uint8_t)reason, __ATOMIC_RELAXED); }

static DFGJITCode *dfgCodeOf(CodeBlock *codeBlock)
{
    if (CodeBlock_jitType(codeBlock) != JITType_DFGJIT)
        abort();
    return (DFGJITCode *)(void *)codeBlock->jitCode;
}
static void say(const CodeBlock *codeBlock, const char *what, BytecodeIndex at)
{
    if (Options.verboseOSR)
        fprintf(stderr, "%p: %s bc#%u, counter = %d\n", (const void *)codeBlock, what, BytecodeIndex_offset(at), CodeBlock_dfgJITData((CodeBlock *)(uintptr_t)codeBlock)->tierUpCounter.counter);
}
static void setThresholdForDeferred(DFGJITCode *code, CodeBlock *codeBlock) { DFGJITCode_setOptimizationThresholdBasedOnCompilationResult(code, codeBlock, CompilationDeferred, CountReoptimization); }

static bool shouldTriggerFTLCompile(CodeBlock *codeBlock, DFGJITCode *code)
{
    if (CodeBlock_baselineVersion(codeBlock)->didFailFTLCompilation) {
        say(codeBlock, "FTL-inability, no compile", invalidBytecodeIndex);
        DFGJITCode_dontOptimizeAnytimeSoon(code, codeBlock);
        return false;
    }
    if (!CodeBlock_hasOptimizedReplacement(codeBlock) && !DFGJITCode_checkIfOptimizationThresholdReached(code, codeBlock)) {
        say(codeBlock, "the threshold for the FTL is not reached", invalidBytecodeIndex);
        return false;
    }
    return true;
}
static void triggerFTLReplacementCompile(VM *vm, CodeBlock *codeBlock, DFGJITCode *code)
{
    if (codeBlock->unlinkedCode->codeType == GlobalCode) {
        DFGJITCode_optimizeAfterWarmUp(code, codeBlock);
        return;
    }
    const JITWorklistState state = JITWorklist_completeAllReadyPlansForVM(vm, (JITCompilationKey){ &CodeBlock_baselineVersion(codeBlock)->cell, JITCompilationMode_FTL });
    if (state == JITWorklist_Compiling) {
        setThresholdForDeferred(code, codeBlock);
        return;
    }
    if (CodeBlock_hasOptimizedReplacement(codeBlock)) {
        DFGJITCode_optimizeSoon(code, codeBlock);
        return;
    }
    if (state == JITWorklist_Compiled)
        return;
    say(codeBlock, "compile of the whole function by the FTL", invalidBytecodeIndex);
    DFG_compile(vm, CodeBlock_newReplacement(codeBlock), codeBlock, JITCompilationMode_FTL, invalidBytecodeIndex, NULL, 0, &ToFTLDeferredCompilationCallback, NULL);
    setThresholdForDeferred(code, codeBlock);
}

/// JITCode::reconstruct: the values of the frame at a place in the stream. NULL: none is there.
static OptionalJSValue *reconstruct(CallFrame *frame, CodeBlock *codeBlock, CodeOrigin origin, uint32_t streamIndex, uint32_t *count)
{
    DFGOperandCounts counts;
    DFG_reconstruct(codeBlock, origin, streamIndex, NULL, &counts);
    *count = DFGOperandCounts_numberOfOperands(counts);
    ValueRecovery *recoveries = calloc(*count + 1, sizeof *recoveries);
    OptionalJSValue *values = calloc(*count + 1, sizeof *values);
    if (!recoveries || !values)
        abort();
    DFG_reconstruct(codeBlock, origin, streamIndex, recoveries, &counts);
    for (uint32_t i = 0; i < *count; i++)
        values[i] = (OptionalJSValue){ ValueRecovery_recover(&recoveries[i], frame), true };
    free(recoveries);
    return values;
}

static void *failedOSREntry(CodeBlock *codeBlock, DFGJITCode *code)
{
    CodeBlock *entryBlock = code->osrEntryBlock;
    if (!entryBlock) {
        CodeBlock_countReoptimization(CodeBlock_baselineVersion(codeBlock));
        return NULL;
    }
    FTLJITCode *entryCode = (FTLJITCode *)(void *)entryBlock->jitCode;
    if (++entryCode->entryFailureCount < Options.ftlOSREntryFailureCountForReoptimization) {
        setThresholdForDeferred(code, codeBlock);
        return NULL;
    }
    say(codeBlock, "the code for the entry fits no more and is dropped, bytecode of the loop", entryCode->entryBytecodeIndex);
    CodeBlock_countReoptimization(CodeBlock_baselineVersion(codeBlock));
    DFGJITCode_clearOSREntryBlockAndResetThresholds(code, codeBlock);
    return NULL;
}
/// From the outermost loop inwards: the first one that was not asked yet compiles at its next turn.
static bool tryTriggerOuterLoopToCompile(const DFGJITCode *code, const DFGTierUpEntry *here)
{
    if (!here)
        return false;
    for (uint32_t i = here->outerLoopCount; i--;) {
        DFGTierUpEntry *outer = DFGJITCode_tierUpEntry(code, here->outerLoops[i]);
        if (triggerOf(outer) == TriggerReason_StartCompilation)
            continue;
        setTrigger(outer, TriggerReason_StartCompilation);
        return true;
    }
    return false;
}

static void *tierUpCommon(VM *vm, CallFrame *frame, BytecodeIndex origin, bool canOSREnterHere)
{
    CodeBlock *codeBlock = frame->codeBlock;
    const JITWorklistState state = JITWorklist_completeAllReadyPlansForVM(vm, (JITCompilationKey){ &CodeBlock_baselineVersion(codeBlock)->cell, JITCompilationMode_FTLForOSREntry });
    DFGJITCode *code = dfgCodeOf(codeBlock);
    DFGTierUpEntry *here = DFGJITCode_tierUpEntry(code, origin), *trigger = here && here->canOSREnter ? here : NULL;
    bool triggeredSlowPathToStartCompilation = false;
    if (trigger) {
        switch ((DFGTriggerReason)triggerOf(trigger)) {
        case TriggerReason_DontTrigger:
        case TriggerReason_CompilationDone: break;
        case TriggerReason_StartCompilation:
            setTrigger(trigger, TriggerReason_DontTrigger);
            triggeredSlowPathToStartCompilation = true;
            break;
        }
    }
    if (state == JITWorklist_Compiling) {
        setThresholdForDeferred(code, codeBlock);
        return NULL;
    }
    if (canOSREnterHere && here && here->streamIndex != UINT32_MAX && code->osrEntryBlock) {
        void *address = FTL_prepareOSREntry(vm, frame, codeBlock, code->osrEntryBlock, origin, here->streamIndex);
        return address ? address : failedOSREntry(codeBlock, code);
    }
    if (state == JITWorklist_Compiled)
        return NULL;

    if (!shouldTriggerFTLCompile(codeBlock, code) && !triggeredSlowPathToStartCompilation)
        return NULL;
    if (!CodeBlock_dfgJITData(codeBlock)->neverExecutedEntry && !triggeredSlowPathToStartCompilation) {
        triggerFTLReplacementCompile(vm, codeBlock, code);
        if (!CodeBlock_hasOptimizedReplacement(codeBlock))
            return NULL;
        if (code->osrEntryRetry < Options.ftlOSREntryRetryThreshold) {
            code->osrEntryRetry++;
            return NULL;
        }
    }
    if (code->osrEntryBlock) {
        if (code->osrEntryRetry < Options.ftlOSREntryRetryThreshold) {
            code->osrEntryRetry++;
            setThresholdForDeferred(code, codeBlock);
            return NULL;
        }
        return failedOSREntry(codeBlock, code);
    }
    if (!triggeredSlowPathToStartCompilation && tryTriggerOuterLoopToCompile(code, here)) {
        setThresholdForDeferred(code, codeBlock);
        return NULL;
    }
    if (!canOSREnterHere || !trigger) {
        setThresholdForDeferred(code, codeBlock);
        return NULL;
    }

    say(codeBlock, "compile by the FTL for an entry at", origin);
    const uint32_t streamIndex = trigger->streamIndex;
    uint32_t count;
    OptionalJSValue *mustHandleValues = reconstruct(frame, codeBlock, (CodeOrigin){ .bytecodeIndex = origin }, streamIndex, &count);
    const CompilationResult result = DFG_compile(vm, CodeBlock_newReplacement(codeBlock), codeBlock, JITCompilationMode_FTLForOSREntry, origin, mustHandleValues, count, &ToFTLForOSREntryDeferredCompilationCallback, &trigger->trigger);
    free(mustHandleValues);
    if (CodeBlock_dfgJITData(codeBlock)->neverExecutedEntry)
        triggerFTLReplacementCompile(vm, codeBlock, code);
    if (result != CompilationSuccessful) {
        setThresholdForDeferred(code, codeBlock);
        return NULL;
    }
    void *address = FTL_prepareOSREntry(vm, frame, codeBlock, code->osrEntryBlock, origin, streamIndex);
    return address ? address : failedOSREntry(codeBlock, code);
}

JIT_OPERATION_ATTRIBUTES void operationTriggerTierUpNow(VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_incrementDeferralDepth(vm);
    CodeBlock *codeBlock = VM_fields(vm)->topCallFrame->codeBlock;
    DFGJITCode *code = dfgCodeOf(codeBlock);
    say(codeBlock, "operationTriggerTierUpNow", invalidBytecodeIndex);
    if (shouldTriggerFTLCompile(codeBlock, code))
        triggerFTLReplacementCompile(vm, codeBlock, code);
    if (CodeBlock_hasOptimizedReplacement(codeBlock)) {
        const uint32_t triggers = triggerCount(code);
        if (!triggers || (code->osrEntryBlock && triggers == 1))
            DFGJITCode_dontOptimizeAnytimeSoon(code, codeBlock);
    }
    Heap_decrementDeferralDepth(vm);
}
JIT_OPERATION_ATTRIBUTES void operationTriggerTierUpNowInLoop(VM *vm, uint32_t bytecodeIndexBits)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_incrementDeferralDepth(vm);
    CallFrame *frame = VM_fields(vm)->topCallFrame;
    CodeBlock *codeBlock = frame->codeBlock;
    DFGJITCode *code = dfgCodeOf(codeBlock);
    say(codeBlock, "operationTriggerTierUpNowInLoop", bytecodeIndexBits);
    const DFGTierUpEntry *here = DFGJITCode_tierUpEntry(code, bytecodeIndexBits);
    if (here && here->outerLoopCount)
        tierUpCommon(vm, frame, bytecodeIndexBits, false);
    else if (shouldTriggerFTLCompile(codeBlock, code))
        triggerFTLReplacementCompile(vm, codeBlock, code);
    if (CodeBlock_hasOptimizedReplacement(codeBlock))
        setThresholdForDeferred(code, codeBlock);
    Heap_decrementDeferralDepth(vm);
}
JIT_OPERATION_ATTRIBUTES void *operationTriggerOSREntryNow(VM *vm, uint32_t bytecodeIndexBits)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_incrementDeferralDepth(vm);
    CallFrame *frame = VM_fields(vm)->topCallFrame;
    say(frame->codeBlock, "operationTriggerOSREntryNow", bytecodeIndexBits);
    void *address = tierUpCommon(vm, frame, bytecodeIndexBits, true);
    Heap_decrementDeferralDepth(vm);
    return address;
}
