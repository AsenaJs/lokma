/// Border of block 1: the numbers, as runtime/OptionsList.h (two-clause BSD) of JavaScriptCore had them on 30 December 2026, and the switches of its tests. The variable
/// LOKMA_<name>=value sets one, as BUN_JSC_<name> does in Bun. The rows of `options_b3.def` (block 2) and DFG_OPTIONS (block 3) are in here.
/// Numbers of threads: 0 means "by the machine". Baseline at most 6, DFG 3 less 1, FTL 8 less 1, the smallest number of threads 3, each at least 2 and at most the cores less 1.
/// Options_initialize() then writes over some, before the environment is read. On arm64 of Apple: Baseline, DFG and FTL 6 threads each at most, minNumberOfWorklistThreads 1,
/// worklistLoadFactor 20, load weights 2, 5 and 20.
/// jitEnabledByDefault() is `true` in a build with LOKMA_JIT. Options that JavaScriptCore switches on with its assertions are on in our debug build.
/// X(type, name, default)
#ifndef LOKMA_OPTIONS_H
#define LOKMA_OPTIONS_H
#include <stdbool.h>
#include <stdint.h>
#if defined(__APPLE__)
#define DEFAULT_QUICK_DFG_FACTOR 0.15
#define DEFAULT_QUICK_DFG_COVERAGE 0.85
#define DEFAULT_QUICK_FTL_FACTOR 0.15
#else
#define DEFAULT_QUICK_DFG_FACTOR 0.2
#define DEFAULT_QUICK_DFG_COVERAGE 1.0
#define DEFAULT_QUICK_FTL_FACTOR 1.0
#endif
#define FOR_EACH_JSC_OPTION(X) \
    X(bool, useGenerationalGC, true) X(bool, useConcurrentGC, true) X(bool, verifyHeap, false) X(uint32_t, slowPathAllocsBetweenGCs, 0) X(bool, useZombieMode, false) \
    X(bool, sweepSynchronously, false) X(bool, forceCodeBlockLiveness, false) X(uint32_t, thresholdForGlobalLexicalBindingEpoch, UINT32_MAX) \
    X(double, minMarkedBlockUtilization, 0.9) \
    X(double, sizeClassProgression, 1.4) \
    X(bool, stealEmptyBlocksFromOtherAllocators, true) \
    X(bool, scribbleFreeCells, false) \
    X(bool, usePollingTraps, false) X(bool, useArrayAllocationProfiling, true) X(bool, useAirTailCallCodeGenerator, true) \
    X(bool, useJIT, true) X(bool, useBaselineJIT, true) X(bool, useDFGJIT, true) X(bool, useFTLJIT, true) \
    X(bool, forceEagerCompilation, false) X(bool, useConcurrentJIT, true) X(bool, useLLIntICs, true) X(bool, useBaselineJITCodeSharing, true) \
    X(bool, useOSREntryToDFG, true) X(bool, useOSREntryToFTL, true) X(bool, forceOSRExitToLLInt, false) \
    X(double, jitPolicyScale, 1.0) \
    X(int32_t, thresholdForJITAfterWarmUp, 500) X(int32_t, thresholdForJITSoon, 100) \
    X(uint32_t, minimumBytecodeCostToScaleBaselineThresholdForCalls, 50000) \
    X(int32_t, thresholdForOptimizeAfterWarmUp, 1000) X(int32_t, thresholdForOptimizeAfterLongWarmUp, 1000) X(int32_t, thresholdForOptimizeSoon, 1000) \
    X(int32_t, executionCounterIncrementForLoop, 1) X(int32_t, executionCounterIncrementForEntry, 15) \
    X(int32_t, thresholdForFTLOptimizeAfterWarmUp, 64000) X(int32_t, thresholdForFTLOptimizeSoon, 1000) \
    X(int32_t, ftlTierUpCounterIncrementForLoop, 1) X(int32_t, ftlTierUpCounterIncrementForReturn, 15) \
    X(uint32_t, ftlOSREntryFailureCountForReoptimization, 15) X(uint32_t, ftlOSREntryRetryThreshold, 100) \
    X(int32_t, evalThresholdMultiplier, 10) \
    X(int32_t, maximumExecutionCountsBetweenCheckpointsForBaseline, 1000) X(int32_t, maximumExecutionCountsBetweenCheckpointsForUpperTiers, 30000) \
    X(uint32_t, osrExitCountForReoptimization, 100) X(uint32_t, osrExitCountForReoptimizationFromLoop, 5) \
    X(uint32_t, minimumOptimizationDelay, 1) X(uint32_t, maximumOptimizationDelay, 5) \
    X(double, desiredProfileLivenessRate, 0.75) X(double, desiredProfileFullnessRate, 0.35) \
    X(double, quickDFGTierUpThresholdFactor, DEFAULT_QUICK_DFG_FACTOR) X(double, relaxedProfileCoverageFactorForQuickDFGTierUp, DEFAULT_QUICK_DFG_COVERAGE) X(double, quickFTLTierUpThresholdFactor, DEFAULT_QUICK_FTL_FACTOR) \
    X(int32_t, highCostBaselineProfilingFunctionBytecodeCost, 10000) X(int32_t, valueProfileFillingRateMonitoringBytecodeCost, 2000) \
    X(uint32_t, repatchCountForCoolDown, 8) X(uint32_t, initialCoolDownCount, 20) X(uint32_t, repatchBufferingCountdown, 6) \
    X(uint32_t, maxAccessVariantListSize, 8) X(uint32_t, prototypeHitCountForLLIntCaching, 2) X(uint32_t, getByValICMaxNumberOfIdentifiers, 4) \
    X(uint32_t, maximumOptimizationCandidateBytecodeCost, 100000) X(uint32_t, maximumFTLCandidateBytecodeCost, 60000) \
    X(uint32_t, numberOfBaselineCompilerThreads, 0) X(uint32_t, numberOfDFGCompilerThreads, 0) X(uint32_t, numberOfFTLCompilerThreads, 0) \
    X(uint32_t, worklistLoadFactor, 1) X(uint32_t, minNumberOfWorklistThreads, 0) X(uint32_t, worklistBaselineLoadWeight, 1) X(uint32_t, worklistDFGLoadWeight, 1) \
    X(uint32_t, worklistFTLLoadWeight, 1) X(uint32_t, maximumEvalCacheableSourceLength, 256) \
    X(uint32_t, switchJumpTableAmountThreshold, 15) X(bool, useICStats, false) X(bool, dumpGeneratedBytecodes, false) X(bool, dumpBytecodesBeforeGeneratorification, false) X(bool, verifyGC, false) \
    X(bool, forceCodeBlockToJettisonDueToOldAge, false) X(bool, useEagerCodeBlockJettisonTiming, false) \
    X(bool, useOSRExitFuzz, false) X(uint32_t, fireOSRExitFuzzAt, 0) X(uint32_t, fireOSRExitFuzzAtOrAfter, 0) \
    X(bool, collectContinuously, false) X(bool, validateGraph, false) X(bool, dumpDisassembly, false) X(bool, verboseOSR, false) \
    X(bool, useTailCalls, true) X(bool, useAccessInlining, true) X(bool, forceICFailure, false) X(double, thresholdForUndesiredMegamorphicAccessVariantListSize, 0.5) \
    X(uint32_t, maxPolymorphicAccessInliningListSize, 8) X(uint32_t, maxPolymorphicCallVariantListSize, 8) X(uint32_t, maxPolymorphicCallVariantListSizeForTopTier, 5) \
    X(uint32_t, maxPolymorphicCallVariantsForInlining, 5) X(uint32_t, frequentCallThreshold, 2) X(double, minimumCallToKnownRate, 0.51) \
    X(uint32_t, maximumFunctionForCallInlineCandidateBytecodeCostForDFG, 80) X(uint32_t, maximumFunctionForClosureCallInlineCandidateBytecodeCostForDFG, 80) \
    X(uint32_t, maximumFunctionForConstructInlineCandidateBytecodeCostForDFG, 80) X(uint32_t, maximumFunctionForCallInlineCandidateBytecodeCostForFTL, 170) \
    X(uint32_t, maximumFunctionForClosureCallInlineCandidateBytecodeCostForFTL, 100) X(uint32_t, maximumFunctionForConstructInlineCandidateBytecodeCostForFTL, 100) \
    X(uint32_t, maximumInliningDepth, 5) X(uint32_t, maximumInliningRecursion, 2) X(uint32_t, maximumInliningCallerBytecodeCost, 10000) \
    X(bool, usePutStackSinking, true) X(bool, optimizeRecursiveTailCalls, true) X(bool, clobberAllRegsInFTLICSlowPath, false) X(uint32_t, jitMemoryReservationSize, 0) \
    X(bool, validateBytecode, false) X(bool, validateGraphAtEachPhase, false) X(bool, validateBoundsCheckElimination, false) X(bool, validateDFGClobberize, false) \
    X(bool, validateDFGMayExit, false) X(bool, validateFTLOSRExitLiveness, false) X(bool, validateDFGExceptionHandling, false) X(bool, validateExceptionChecks, false) \
    X(bool, validateAbstractInterpreterState, false) X(bool, validateDoesGC, false) \
    X(uint32_t, seedOfVMRandomForFuzzer, 0) X(uint32_t, seedOfRandomizingFuzzerAgent, 1) \
    X(bool, useGlobalInliningPlanner, true) X(uint32_t, globalInliningPlanBudgetForDFG, 2500) X(uint32_t, globalInliningPlanBudgetForFTL, 12000) \
    X(uint32_t, maximumGlobalInliningPlanSites, 20000) X(double, inliningPlanTierBonusBase, 2.0) X(double, inliningPlanTierBonusPowerForFTL, 3.0) \
    X(double, inliningPlanTierBonusPowerForDFG, 2.0) X(double, inliningPlanTierBonusPowerForBaseline, 1.0) X(double, inliningPlanDepthPenalty, 1.5) \
    X(uint32_t, maximumVarargsForInlining, 100) X(bool, useArityFixupInlining, true) X(bool, usePolymorphicCallInlining, true) \
    X(bool, usePolymorphicCallInliningForNonStubStatus, false) X(bool, usePolyvariantDevirtualization, true) X(bool, usePolymorphicAccessInlining, true) \
    X(bool, useMovHintRemoval, true) X(bool, useObjectAllocationSinking, true) X(bool, useArrayAllocationSinking, true) \
    X(bool, useValueRepElimination, true) X(bool, createPreHeaders, true) X(bool, useLoopUnrolling, true) X(bool, usePartialLoopUnrolling, true) \
    X(double, structureCheckVoteRatioForHoisting, 1) X(double, checkArrayVoteRatioForHoisting, 1) X(double, doubleVoteRatioForDoubleFormat, 2) \
    X(uint32_t, maxDFGNodesInBasicBlockForPreciseAnalysis, 20000) X(bool, safepointBeforeEachPhase, true) X(bool, dumpGraphAfterParsing, false) \
    X(bool, dumpDFGGraphAtEachPhase, false) X(bool, verboseCFA, false) X(bool, useLICMFuzzing, false) X(uint32_t, seedForLICMFuzzer, 424242) \
    X(double, allowHoistingLICMProbability, 0.5) X(uint32_t, maxIntegerRangeOptimizationRelationshipsPerNode, 24) \
    X(uint32_t, maxIntegerRangeOptimizationWork, 50000000) X(uint32_t, maxLoopUnrollingCount, 5) X(uint32_t, maxLoopUnrollingBodyNodeSize, 200) \
    X(uint32_t, maxLoopUnrollingIterationCount, 4) X(uint32_t, maxPartialLoopUnrollingBodyNodeSize, 70) \
    X(uint32_t, maxPartialLoopUnrollingIterationCount, 4) X(bool, disallowLoopUnrollingForNonInnermost, true) \
    X(uint32_t, maximumBinaryStringSwitchCaseLength, 50) X(uint32_t, maximumBinaryStringSwitchTotalLength, 2000) \
    X(uint32_t, maximumDirectCallStackSize, 200) X(double, ratioFTLNodesToBytecodeCost, 1.9) X(uint32_t, defaultB3OptLevel, 2) X(bool, useB3TailDup, true) \
    X(uint32_t, maxB3TailDupBlockSize, 3) X(uint32_t, maxB3TailDupBlockSuccessors, 3) X(bool, useB3HoistLoopInvariantValues, true) \
    X(bool, useB3CanonicalizePrePostIncrements, false) X(bool, useB3SpecializeSelect, true) X(double, rareBlockPenalty, 0.001) \
    X(bool, coalesceSpillSlots, true) X(bool, useAirOptimizePairedLoadStore, true) X(double, airGreedyRegAllocSplitMultiplier, 2.0) \
    X(bool, airGreedyRegAllocSplitAroundLoops, false) X(double, airGreedyRegAllocLoopSplitMaxLoopFraction, 0.75) \
    X(bool, airGreedyRegAllocSpillsEverything, false) X(bool, airValidateGreedRegAlloc, false) X(bool, airRandomizeRegs, false) \
    X(uint32_t, airRandomizeRegsSeed, 0) X(bool, b3AlwaysFailsBeforeCompile, false) X(bool, b3AlwaysFailsBeforeLink, false) \
    X(bool, dumpB3GraphAtEachPhase, false) X(bool, dumpAirGraphAtEachPhase, false) X(bool, dumpFTLDisassembly, false) X(bool, logPhaseTimes, false)
typedef struct OptionsStorage {
#define LOKMA_ONE(type, name, value) type name;
    FOR_EACH_JSC_OPTION(LOKMA_ONE)
#undef LOKMA_ONE
} OptionsStorage;
extern OptionsStorage Options;
void Options_initialize(void);
/// Every option with its value in force, for the record of a test run. False for a name that is not in the list: a test may not go on with an option that nobody knows.
void Options_dump(void (*line)(void *opaque, const char *name, const char *value), void *opaque);
bool Options_setOption(const char *name, const char *value);
#endif
