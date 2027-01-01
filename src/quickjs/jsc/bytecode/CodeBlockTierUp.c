/// When code goes to the next tier, and how patient it is after it had to leave one. After bytecode/CodeBlock.cpp of JavaScriptCore (three-clause BSD). Who compiles is not in here: these are the
/// decisions, the calls come from the interpreter (LLIntSlowPaths.c), from operationOptimize and from the compiler's callback.
#include "CodeLife.h"
#include "executable.h"
#include "plan.h"
#include <math.h>

/// Until the worklist is linked nobody compiles, so nothing is known of any code.
__attribute__((weak)) JITWorklistState JITWorklist_compilationState(VM *vm, JITCompilationKey key) { return (void)vm, (void)key, JITWorklist_NotKnown; }

/// The lists. The parser of quickjs-ng makes the list of a tagged template itself and puts it among the constants, so no cell is a descriptor.
__attribute__((weak)) bool JSCell_isTemplateObjectDescriptor(const JSCell *cell) { (void)cell; return false; }

bool CodeBlock_checkIfJITThresholdReached(CodeBlock *code)
{
    if (JITWorklist_compilationState(code->vm, (JITCompilationKey){ &code->unlinkedCode->cell, JITCompilationMode_Baseline }) == JITWorklist_Compiled)
        return true;
    return ExecutionCounter_checkIfThresholdCrossedAndSet(&code->unlinkedCode->llintExecuteCounter, CountingForBaseline, code);
}
void CodeBlock_dontJITAnytimeSoon(CodeBlock *code) { ExecutionCounter_deferIndefinitely(&code->unlinkedCode->llintExecuteCounter); }
void CodeBlock_jitNextInvocation(CodeBlock *code) { ExecutionCounter_setNewThreshold(&code->unlinkedCode->llintExecuteCounter, CountingForBaseline, 0, code); }
void CodeBlock_jitSoon(CodeBlock *code)
{
    ExecutionCounter_setNewThreshold(&code->unlinkedCode->llintExecuteCounter, CountingForBaseline, UnlinkedCodeBlock_thresholdForJIT(code->unlinkedCode, Options.thresholdForJITSoon), code);
}

/// NULL while the interpreter runs the code: then there is nothing to count towards DFG.
static BaselineExecutionCounter *executeCounter(CodeBlock *code)
{
    return CodeBlock_jitType(code) == JITType_BaselineJIT && code->jitData ? &((BaselineJITData *)code->jitData)->executeCounter : NULL;
}
static void setThreshold(CodeBlock *code, int32_t threshold)
{
    BaselineExecutionCounter *counter = executeCounter(code);
    if (counter)
        ExecutionCounter_setNewThreshold(counter, CountingForBaseline, threshold, code);
}

static int32_t codeTypeThresholdMultiplier(const CodeBlock *code) { return code->unlinkedCode->codeType == EvalCode ? Options.evalThresholdMultiplier : 1; }
/// A small function is cheap to compile and soon worth it, a large one has to earn it: JavaScriptCore's fit through six points.
double CodeBlock_optimizationThresholdScalingFactor(const CodeBlock *code)
{
    const double a = 0.061504, b = 1.02406, d = 0.825914;
    ASSERT(CodeBlock_bytecodeCost(code));
    return (d + a * sqrt(CodeBlock_bytecodeCost(code) + b)) * codeTypeThresholdMultiplier(code);
}
int32_t CodeBlock_adjustedCounterValue(const CodeBlock *code, int32_t desiredThreshold)
{
    ASSERT(code->reoptimizationRetryCounter <= Options.reoptimizationRetryCounterMax);
    double threshold = (double)desiredThreshold * CodeBlock_optimizationThresholdScalingFactor(code) * (double)(1u << code->reoptimizationRetryCounter);
    return threshold < 1.0 ? 1 : threshold > (double)INT32_MAX ? INT32_MAX : (int32_t)threshold;
}

bool CodeBlock_checkIfOptimizationThresholdReached(CodeBlock *code)
{
    if (JITWorklist_compilationState(code->vm, (JITCompilationKey){ &code->cell, JITCompilationMode_DFG }) == JITWorklist_Compiled) {
        CodeBlock_optimizeNextInvocation(code);
        return true;
    }
    BaselineExecutionCounter *counter = executeCounter(code);
    return counter && ExecutionCounter_checkIfThresholdCrossedAndSet(counter, CountingForBaseline, code);
}
void CodeBlock_optimizeNextInvocation(CodeBlock *code) { setThreshold(code, 0); }
void CodeBlock_dontOptimizeAnytimeSoon(CodeBlock *code)
{
    if (executeCounter(code))
        ExecutionCounter_deferIndefinitely(executeCounter(code));
}
void CodeBlock_optimizeAfterWarmUpIgnoreQuickTierUp(CodeBlock *code) { setThreshold(code, CodeBlock_adjustedCounterValue(code, Options.thresholdForOptimizeAfterWarmUp)); }
/// A text whose optimized code never had to leave waits a fifth as long.
void CodeBlock_optimizeAfterWarmUp(CodeBlock *code)
{
    int32_t threshold = Options.thresholdForOptimizeAfterWarmUp;
    if (code->unlinkedCode->quickDFGTierUp == TriState_True)
        threshold = (int32_t)(threshold * Options.quickDFGTierUpThresholdFactor);
    setThreshold(code, CodeBlock_adjustedCounterValue(code, threshold));
}
void CodeBlock_optimizeAfterLongWarmUp(CodeBlock *code) { setThreshold(code, CodeBlock_adjustedCounterValue(code, Options.thresholdForOptimizeAfterLongWarmUp)); }
void CodeBlock_optimizeSoon(CodeBlock *code) { setThreshold(code, CodeBlock_adjustedCounterValue(code, Options.thresholdForOptimizeSoon)); }
/// From the compiler thread when the code is ready.
void CodeBlock_forceOptimizationSlowPathConcurrently(CodeBlock *code)
{
    if (executeCounter(code))
        ExecutionCounter_forceSlowPathConcurrently(executeCounter(code));
}

void CodeBlock_countReoptimization(CodeBlock *code)
{
    if (code->reoptimizationRetryCounter < Options.reoptimizationRetryCounterMax)
        code->reoptimizationRetryCounter++;
}
uint32_t CodeBlock_numberOfDFGCompiles(CodeBlock *code)
{
    uint32_t reoptimizations = (uint32_t)code->reoptimizationRetryCounter + code->uncountedReoptimizations;
    ASSERT(JITCode_isBaselineCode(CodeBlock_jitType(code)));
    if (Options.testTheFTL)
        return code->didFailFTLCompilation ? 1000000 : code->hasBeenCompiledWithFTL + reoptimizations;
    CodeBlock *replacement = CodeBlock_replacement(code);
    return (replacement && JITCode_isOptimizingJIT(CodeBlock_jitType(replacement))) + reoptimizations;
}

/// Runs on the thread of the runtime when DFG's work on `code` (Baseline) is over, or was put into the queue.
void CodeBlock_setOptimizationThresholdBasedOnCompilationResult(CodeBlock *code, CompilationResult result, ReoptimizationMode mode)
{
    CodeBlock *replacement = CodeBlock_replacement(code);
    RELEASE_ASSERT(CodeBlock_jitType(code) == JITType_BaselineJIT);
    RELEASE_ASSERT((result == CompilationSuccessful) == (replacement && replacement != code));
    switch (result) {
    case CompilationSuccessful:
        RELEASE_ASSERT(JITCode_isOptimizingJIT(CodeBlock_jitType(replacement)));
        CodeBlock_optimizeNextInvocation(code);
        return;
    case CompilationFailed:
        CodeBlock_dontOptimizeAnytimeSoon(code);
        CodeBlock_didFailDFGCompilation(code);
        return;
    case CompilationDeferred:
        setThreshold(code, maximumExecutionCountsBetweenCheckpoints(CountingForBaseline, code));
        return;
    case CompilationInvalidated:
        if (mode == CountReoptimization)
            CodeBlock_countReoptimization(code);
        else if (code->uncountedReoptimizations < UINT8_MAX)
            code->uncountedReoptimizations++;
        CodeBlock_optimizeAfterWarmUp(code);
        return;
    }
    __builtin_trap();
}

static uint32_t adjustedExitCountThreshold(CodeBlock *code, uint32_t desiredThreshold)
{
    ASSERT(JITCode_isOptimizingJIT(CodeBlock_jitType(code)));
    uint64_t result = (uint64_t)desiredThreshold << CodeBlock_baselineVersion(code)->reoptimizationRetryCounter;
    return result > UINT32_MAX ? UINT32_MAX : (uint32_t)result;
}
uint32_t CodeBlock_exitCountThresholdForReoptimization(CodeBlock *code) { return adjustedExitCountThreshold(code, Options.osrExitCountForReoptimization * (uint32_t)codeTypeThresholdMultiplier(code)); }
uint32_t CodeBlock_exitCountThresholdForReoptimizationFromLoop(CodeBlock *code)
{
    return adjustedExitCountThreshold(code, Options.osrExitCountForReoptimizationFromLoop * (uint32_t)codeTypeThresholdMultiplier(code));
}
bool CodeBlock_shouldReoptimizeNow(CodeBlock *code) { return code->osrExitCounter >= CodeBlock_exitCountThresholdForReoptimization(code); }
bool CodeBlock_shouldReoptimizeFromLoopNow(CodeBlock *code) { return code->osrExitCounter >= CodeBlock_exitCountThresholdForReoptimizationFromLoop(code); }

/// On a Mac each new code of DFG gives the text its short wait back; elsewhere a text that lost it once has lost it.
void CodeBlock_didInstallDFGCode(CodeBlock *code)
{
    if (code->unlinkedCode->metadata)
        code->unlinkedCode->metadata->didOptimize = TriState_True;
#ifndef __APPLE__
    if (code->unlinkedCode->quickDFGTierUp != TriState_Indeterminate)
        return;
#endif
    code->unlinkedCode->quickDFGTierUp = TriState_True;
}
void CodeBlock_didFailDFGCompilation(CodeBlock *code)
{
    CodeBlock_baselineVersion(code)->didFailDFGCompilation = true;
    code->unlinkedCode->quickDFGTierUp = TriState_False;
}
void CodeBlock_didInstallFTLCode(CodeBlock *code)
{
    CodeBlock_baselineVersion(code)->hasBeenCompiledWithFTL = true;
    code->unlinkedCode->quickFTLTierUp = true;
}
void CodeBlock_didFailFTLCompilation(CodeBlock *code)
{
    CodeBlock_baselineVersion(code)->didFailFTLCompilation = true;
    code->unlinkedCode->quickFTLTierUp = false;
}

/// Have the profiles seen enough? A large function also goes when they saw nothing new at the last check; in front of its first instruction it needs more such checks, in a loop waiting helps nobody.
bool CodeBlock_shouldOptimizeNowFromBaseline(CodeBlock *code, BytecodeIndex index)
{
    if (code->optimizationDelayCounter >= Options.maximumOptimizationDelay)
        return true;
    uint32_t live, samples, others = code->metadata ? MetadataTable_numValueProfiles(code->metadata) : 0, all = others + (code->argumentValueProfiles ? code->numParameters : 0);
    CodeBlock_updateValueProfilePredictionsAndCountLiveness(code, &live, &samples);
    CodeBlock_updateLazyValueProfilePredictions(code);
    CodeBlock_updateAllArrayProfilePredictions(code);
    CodeBlock_updateAllArrayAllocationProfilePredictions(code);

    double livenessRate = others ? (double)live / others : 1.0, fullnessRate = all ? (double)samples / all : 1.0;
    double relaxed = code->unlinkedCode->quickDFGTierUp == TriState_True ? Options.relaxedProfileCoverageFactorForQuickDFGTierUp : 1.0;
    bool isOldEnough = code->optimizationDelayCounter + 1u >= Options.minimumOptimizationDelay;
    if (livenessRate >= Options.desiredProfileLivenessRate * relaxed && fullnessRate >= Options.desiredProfileFullnessRate * relaxed && isOldEnough)
        return true;

    if (CodeBlock_jitType(code) == JITType_BaselineJIT) {
        BaselineJITCode *jitCode = (BaselineJITCode *)code->jitCode;
        if (jitCode->livenessRate && jitCode->fullnessRate && jitCode->livenessRate == livenessRate && jitCode->fullnessRate == fullnessRate) {
            if (jitCode->checksWithoutProfileGrowth < UINT8_MAX)
                jitCode->checksWithoutProfileGrowth++;
        } else
            jitCode->checksWithoutProfileGrowth = 0;
        int32_t cost = (int32_t)CodeBlock_bytecodeCost(code);
        if (isOldEnough && cost >= Options.valueProfileFillingRateMonitoringBytecodeCost) {
            uint32_t requiredChecks = 1;
            if (!BytecodeIndex_offset(index) && Options.highCostBaselineProfilingFunctionBytecodeCost > 0)
                requiredChecks += (uint32_t)(cost / Options.highCostBaselineProfilingFunctionBytecodeCost);
            if (jitCode->checksWithoutProfileGrowth >= requiredChecks)
                return true;
        }
        jitCode->livenessRate = livenessRate;
        jitCode->fullnessRate = fullnessRate;
    }
    code->optimizationDelayCounter++;
    CodeBlock_optimizeAfterWarmUp(code);
    return false;
}
