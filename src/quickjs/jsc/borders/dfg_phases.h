/// Border of block 3: the parser, the phases in their order, and the plan. JavaScriptCore: dfg/DFGPlan.h and .cpp, DFGByteCodeParser.h, DFGPhase.h and the headers of the phases (all two-clause BSD).
///
/// Each phase is one file and one function of the same form, so each can be written and tried alone: a test reads a graph as text, runs one phase, and compares the text.
#ifndef DFG_PHASES_H
#define DFG_PHASES_H
#include "dfg_abstract.h"
#include "plan.h"

/// False: the plan was cancelled, or nothing can be made of this code.
bool DFG_parse(DFGGraph *g);
/// Parts of the parser that a graph as text goes through as well: LiveCatchVariablePreservation, BackwardsPropagation, and what lies behind a ForceOSRExit.
/// The first one is asked in LoadStore, in front of everything else; false: the function has no handlers.
bool DFG_performLiveCatchVariablePreservation(DFGGraph *g);
void DFGGraph_pruneUnreachableNodes(DFGGraph *g);

/// DFG::ArgumentPosition: one argument of one merged call, with all variables that carry it. The parser makes it (DFGGraph.argumentPositions), PredictionPropagation unites what they know,
/// StackLayout asks the first variable where the argument lies.
typedef struct DFGArgumentPosition { SpeculatedType prediction; uint8_t doubleFormatState; bool isProfitableToUnbox, shouldNeverUnbox; Vector(DFGVariableAccessData *) variables; } DFGArgumentPosition;
/// ArgumentPosition::someVariable: the root of the first one, NULL if there is none.
static inline DFGVariableAccessData *DFGArgumentPosition_someVariable(const DFGArgumentPosition *p) { return p->variables.size ? DFGVariableAccessData_find(p->variables.data[0]) : NULL; }
/// createPreHeader of DFGLoopPreHeaderCreationPhase.h, the SSA phases: a block with only a Jump in front of a loop header, for all predecessors that are not in the loop. Not in SSA. Asks
/// DFGGraph.cpsDominators, so DFGGraph_ensureCPSDominators() comes first. OSREntrypointCreation calls it too.
DFGBasicBlock *DFG_createPreHeader(DFGGraph *g, DFGBlockInsertionSet *s, DFGBasicBlock *block);

/// X(function, form that it wants, form that it leaves). In the order of the files, not of their use: that stands in DFGPlan_compileInThreadImpl() and in the document, section 5.
#define DFG_PHASES(X) \
    X(CPSRethreading, "LoadStore", "ThreadedCPS") X(Unification, "ThreadedCPS, locally unified", "globally unified") X(PredictionInjection, "ThreadedCPS", "same") \
    X(StaticExecutionCountEstimation, "ThreadedCPS", "same") X(OSREntrypointCreation, "ThreadedCPS, FTL for one loop", "LoadStore") X(PredictionPropagation, "ThreadedCPS", "same") \
    X(Fixup, "ThreadedCPS", "same") X(InvalidationPointInjection, "not SSA", "same") X(TypeCheckHoisting, "ThreadedCPS", "same") X(BackwardsPropagation, "ThreadedCPS or behind the parser", "same") \
    X(StrengthReduction, "every form", "same") X(CFA, "ThreadedCPS, SSA", "same") X(ConstantFolding, "behind CFA", "LoadStore if a block changed") X(CFGSimplification, "LoadStore, ThreadedCPS", "LoadStore if something changed") \
    X(LocalCSE, "LoadStore, ThreadedCPS", "LoadStore if a GetLocal was eliminated") X(VarargsForwarding, "ThreadedCPS, only DFG", "same") X(TierUpCheckInjection, "ThreadedCPS, only DFG", "same") \
    X(FastStoreBarrierInsertion, "not SSA", "same") X(StoreBarrierClustering, "every form", "same") X(CleanUp, "every form", "same") X(DCE, "ThreadedCPS, SSA", "exact counts of uses") \
    X(PhantomInsertion, "ThreadedCPS, exact counts", "same") X(StackLayout, "every form", "same") X(VirtualRegisterAllocation, "ThreadedCPS", "same") \
    X(CriticalEdgeBreaking, "every form", "same") X(LoopPreHeaderCreation, "LoadStore, ThreadedCPS", "LoadStore if something changed") X(LoopUnrolling, "ThreadedCPS", "LoadStore if something changed") \
    X(SSAConversion, "ThreadedCPS", "SSA") X(SSALowering, "SSA", "same") X(PutStackSinking, "SSA", "same") X(ArgumentsElimination, "SSA", "same") X(ConstantHoisting, "SSA", "same") \
    X(GlobalCSE, "SSA", "same") X(GraphPackingAndLivenessAnalysis, "SSA", "same") X(ObjectAllocationSinking, "SSA", "same") X(ValueRepReduction, "SSA", "same") X(LICM, "SSA behind CFA", "same") \
    X(IntegerRangeOptimization, "SSA", "same") X(IntegerCheckCombining, "SSA", "same") X(GlobalStoreBarrierInsertion, "SSA behind CFA", "same") X(MovHintRemoval, "SSA", "same") \
    X(OSRAvailabilityAnalysis, "SSA", "same")
#define DFG_ONE(name, wants, leaves) bool DFG_perform##name(DFGGraph *g);
DFG_PHASES(DFG_ONE)
#undef DFG_ONE

/// RUN_PHASE of DFGPlan.cpp and runPhase of DFGPhase.h: a safepoint if Options.safepointBeforeEachPhase, the next number for the dumps, then the phase with its name in the log, and DFG_validate() in a
/// build for tests. False: cancelled at the safepoint, the plan ends with CancelPath and the phase has not run. A phase that changes nothing gives true and leaves `changed` alone.
/// `changed` gets the answer of the phase added.
bool DFG_runPhase(DFGGraph *g, bool (*phase)(DFGGraph *g), const char *name, bool *changed);


/// DFG::Plan. DFG_compile() of plan.h makes one and gives it to the worklist.
typedef struct DFGPlan {
    JITPlan base;
    CodeBlock *profiledDFGCodeBlock;
    BytecodeIndex osrEntryBytecodeIndex;
    /// Arguments with `this`, then locals, each there or not (plan.h). A value that is there and ValueEmpty is a variable before its line and has the kind SpecEmpty; one that is
    /// not there says nothing. Values of locals that are dead at osrEntryBytecodeIndex are rubbish: cleanMustHandleValuesIfNecessary() takes them out under the lock, once, before anybody reads one,
    /// in PredictionInjection, in CFA or in the collector (DFGPlan_checkLivenessAndVisitChildren).
    OptionalJSValue *mustHandleValues;
    uint32_t mustHandleArguments, mustHandleLocals;
    Lock mustHandleValueCleaningLock;
    bool mustHandleValuesMayIncludeGarbage, willTryToTierUp;
    /// Decided once, where the plan is made: op_check_traps becomes CheckTraps, else an InvalidationPoint.
    bool usePollingTraps;
    Vector(InlineCallFrame *) inlineCallFrames;
    DesiredWatchpoints watchpoints;
    DesiredIdentifiers identifiers;
    DesiredWeakReferences weakReferences;
    DesiredTransitions transitions;
    /// Copies of the statuses that Filter...Status nodes carry. The collector takes dead cells out of them.
    RecordedStatuses recordedStatuses;
    /// For each loop those around it, from the inside; and the loops where an entrance into FTL can be asked for.
    Vector(struct { BytecodeIndex loop; NodeList outerLoops; }) tierUpInLoopHierarchy;
    Vector(BytecodeIndex) tierUpAndOSREnterBytecodes;
    const DeferredCompilationCallback *callback;
    void *callbackContext;
    /// What the generator or FTL leaves for the thread of the runtime. NULL: failed.
    struct DFGFinalizer { bool (*finalize)(struct DFGFinalizer *f, struct DFGPlan *plan); void (*destroy)(struct DFGFinalizer *f); size_t codeSize; } *finalizer;
} DFGPlan;
extern const JITPlanMethods DFGPlan_methods;
void DFGPlan_cleanMustHandleValuesIfNecessary(DFGPlan *plan);
/// The order of the phases stands in here and nowhere else.
CompilationPath DFGPlan_compileInThreadImpl(JITPlan *plan);
CompilationResult DFGPlan_finalize(JITPlan *plan);
/// DFGCapabilities.cpp, for a function that is to be merged into another. That for a whole one is in plan.h.
CapabilityLevel DFG_inlineFunctionForCallCapabilityLevel(VM *vm, CodeBlock *codeBlock), DFG_inlineFunctionForClosureCallCapabilityLevel(VM *vm, CodeBlock *codeBlock), DFG_inlineFunctionForConstructCapabilityLevel(VM *vm, CodeBlock *codeBlock);
bool DFG_mightInlineFunctionForCall(CodeBlock *codeBlock, bool forFTL), DFG_mightInlineFunctionForClosureCall(CodeBlock *codeBlock, bool forFTL), DFG_mightInlineFunctionForConstruct(CodeBlock *codeBlock, bool forFTL);

/// The calculator that walks one block and knows at every node where each operand can be found. FTL makes its exits with it.
typedef struct DFGLocalOSRAvailabilityCalculator { DFGGraph *graph; DFGAvailabilityMap availability; } DFGLocalOSRAvailabilityCalculator;
void DFGLocalOSRAvailabilityCalculator_beginBlock(DFGLocalOSRAvailabilityCalculator *c, DFGBasicBlock *b), DFGLocalOSRAvailabilityCalculator_executeNode(DFGLocalOSRAvailabilityCalculator *c, DFGNode *node);

/// The rows of FOR_EACH_JSC_OPTION (options.h) that only this block reads, with the defaults of JavaScriptCore.
#define DFG_OPTIONS(X) \
    X(uint32_t, maximumInliningDepth, 5) X(uint32_t, maximumInliningRecursion, 2) X(uint32_t, maximumInliningCallerBytecodeCost, 10000) \
    X(uint32_t, maximumFunctionForCallInlineCandidateBytecodeCostForDFG, 80) X(uint32_t, maximumFunctionForClosureCallInlineCandidateBytecodeCostForDFG, 80) \
    X(uint32_t, maximumFunctionForConstructInlineCandidateBytecodeCostForDFG, 80) X(uint32_t, maximumFunctionForCallInlineCandidateBytecodeCostForFTL, 170) \
    X(uint32_t, maximumFunctionForClosureCallInlineCandidateBytecodeCostForFTL, 100) X(uint32_t, maximumFunctionForConstructInlineCandidateBytecodeCostForFTL, 100) \
    X(bool, useGlobalInliningPlanner, true) X(uint32_t, globalInliningPlanBudgetForDFG, 2500) X(uint32_t, globalInliningPlanBudgetForFTL, 12000) X(uint32_t, maximumGlobalInliningPlanSites, 20000) \
    X(double, inliningPlanTierBonusBase, 2.0) X(double, inliningPlanTierBonusPowerForFTL, 3.0) X(double, inliningPlanTierBonusPowerForDFG, 2.0) X(double, inliningPlanTierBonusPowerForBaseline, 1.0) \
    X(double, inliningPlanDepthPenalty, 1.5) X(uint32_t, maximumVarargsForInlining, 100) X(bool, useArityFixupInlining, true) X(bool, usePolymorphicCallInlining, true) \
    X(bool, usePolymorphicCallInliningForNonStubStatus, false) X(uint32_t, maxPolymorphicCallVariantsForInlining, 5) X(bool, usePolyvariantDevirtualization, true) \
    X(bool, useAccessInlining, true) X(bool, usePolymorphicAccessInlining, true) X(uint32_t, maxPolymorphicAccessInliningListSize, 8) \
    X(bool, useMovHintRemoval, true) X(bool, usePutStackSinking, true) X(bool, useObjectAllocationSinking, true) X(bool, useArrayAllocationSinking, true) X(bool, useValueRepElimination, true) \
    X(bool, createPreHeaders, true) X(bool, useLoopUnrolling, true) X(bool, usePartialLoopUnrolling, true) X(double, structureCheckVoteRatioForHoisting, 1) X(double, checkArrayVoteRatioForHoisting, 1) \
    X(uint32_t, maxDFGNodesInBasicBlockForPreciseAnalysis, 20000) X(bool, safepointBeforeEachPhase, true) \
    X(bool, validateGraphAtEachPhase, false) X(bool, validateDFGClobberize, false) X(bool, validateDFGMayExit, false) X(bool, validateDoesGC, false) X(bool, validateDFGExceptionHandling, false) \
    X(bool, validateAbstractInterpreterState, false) X(bool, dumpGraphAfterParsing, false) X(bool, dumpDFGGraphAtEachPhase, false) X(bool, verboseCFA, false) X(bool, useLICMFuzzing, false) X(uint32_t, seedForLICMFuzzer, 424242) X(double, allowHoistingLICMProbability, 0.5) \
    X(uint32_t, maxIntegerRangeOptimizationRelationshipsPerNode, 24) X(uint32_t, maxIntegerRangeOptimizationWork, 50000000) X(uint32_t, maxLoopUnrollingCount, 5) X(uint32_t, maxLoopUnrollingBodyNodeSize, 200) X(uint32_t, maxLoopUnrollingIterationCount, 4) X(uint32_t, maxPartialLoopUnrollingBodyNodeSize, 70) \
    X(uint32_t, maxPartialLoopUnrollingIterationCount, 4) X(bool, disallowLoopUnrollingForNonInnermost, true) X(uint32_t, maximumBinaryStringSwitchCaseLength, 50) \
    X(uint32_t, maximumBinaryStringSwitchTotalLength, 2000) X(uint32_t, maximumDirectCallStackSize, 200) X(double, ratioFTLNodesToBytecodeCost, 1.9)

/// For tests: a graph from the text that DFGGraph_dump() writes. NULL and a message for a text that is none.
DFGGraph *DFG_readGraph(Arena *arena, const char *text, char *message, size_t room);
#endif
