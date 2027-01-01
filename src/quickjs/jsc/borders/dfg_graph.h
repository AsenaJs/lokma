/// Border of block 3: the graph. JavaScriptCore: dfg/DFGNode.h, DFGNodeType.h, DFGNodeFlags.h, DFGNodeOrigin.h, DFGAdjacencyList.h, DFGBasicBlock.h, DFGGraph.h,
/// DFGVariableAccessData.h, DFGFlushFormat.h, DFGFrozenValue.h, DFGLazyJSValue.h, DFGInsertionSet.h, DFGCommon.h (all two-clause BSD). Names and meanings are those, no line is copied.
///
/// Block 2 reads the graph in FTL's lowering. All memory is the arena of the plan.
#ifndef DFG_GRAPH_H
#define DFG_GRAPH_H
#include "wtf_graph.h"
#include "inline_cache.h"
#include "code_block.h"
#include "dfg_use.h"
#include "dfg_array_mode.h"

typedef struct DFGNode DFGNode;
typedef struct DFGBasicBlock DFGBasicBlock;
typedef struct DFGGraph DFGGraph;
struct JITPlan;
struct ICStatusMap;

enum {
    NodeResultMask = 7, NodeResultJS = 1, NodeResultNumber, NodeResultDouble, NodeResultInt32, NodeResultInt52, NodeResultBoolean, NodeResultStorage,
    NodeMustGenerate = 1 << 3, NodeHasVarArgs = 1 << 4,
    /// What the profiles of the lower tiers and the exits of this one have seen as the result of arithmetic.
    NodeMayHaveDoubleResult = 1 << 5, NodeMayOverflowInt52 = 1 << 6, NodeMayOverflowInt32InBaseline = 1 << 7, NodeMayOverflowInt32InDFG = 1 << 8,
    NodeMayNegZeroInBaseline = 1 << 9, NodeMayNegZeroInDFG = 1 << 10, NodeMayHaveHeapBigIntResult = 1 << 12, NodeMayHaveNonNumericResult = 1 << 13,
    /// What the users can tell apart: BackwardsPropagation.
    NodeBytecodeUsesAsNumber = 1 << 14, NodeBytecodeNeedsNegZero = 1 << 15, NodeBytecodeNeedsNaNOrInfinity = 1 << 16, NodeBytecodeUsesAsOther = 1 << 17, NodeBytecodeUsesAsInt = 1 << 18, NodeBytecodePrefersArrayIndex = 1 << 19,
    NodeBytecodeUsesAsValue = NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeBytecodeNeedsNaNOrInfinity | NodeBytecodeUsesAsOther,
    NodeBytecodeBackPropMask = NodeBytecodeUsesAsValue | NodeBytecodeUsesAsInt | NodeBytecodePrefersArrayIndex,
    NodeMayHaveNonIntResult = NodeMayHaveDoubleResult | NodeMayHaveNonNumericResult | NodeMayHaveHeapBigIntResult,
    NodeBehaviorMask = NodeMayHaveNonIntResult | NodeMayOverflowInt52 | NodeMayOverflowInt32InBaseline | NodeMayOverflowInt32InDFG | NodeMayNegZeroInBaseline | NodeMayNegZeroInDFG,
    NodeArithFlagsMask = NodeBehaviorMask | NodeBytecodeBackPropMask,
    NodeIsFlushed = 1 << 20, NodeMiscFlag1 = 1 << 21, NodeMiscFlag2 = 1 << 22,
};
typedef uint32_t DFGNodeFlags;

typedef enum DFGNodeType {
#define DFG_NODE(name, flags) DFG_##name,
#include "dfg_nodes.def"
#undef DFG_NODE
    DFG_NODE_TYPE_COUNT
} DFGNodeType;
extern const char *const DFG_nodeNames[DFG_NODE_TYPE_COUNT];
extern const DFGNodeFlags DFG_defaultFlags[DFG_NODE_TYPE_COUNT];

/// `semantic` is the instruction that the node does something for, `forExit` the one at which an exit goes on. They differ for a node that was moved, and for a store that is put
/// off to the next instruction. Only where `exitOK` stands may the node leave: between an effect and the end of its instruction it does not.
typedef struct DFGNodeOrigin { CodeOrigin semantic, forExit; bool exitOK, wasHoisted; } DFGNodeOrigin;

/// Three children, or `first` and `count` in DFGGraph.varArgChildren if NodeHasVarArgs is set. Empty places come last.
typedef union DFGAdjacencyList { DFGEdge child[3]; struct { uint64_t first, count; } list; } DFGAdjacencyList;

struct DFGNode {
    DFGNodeOrigin origin;
    DFGAdjacencyList children;
    /// Up to two things that the kind of the node asks for: DFGNode_variableAccessData(), DFGNode_storageAccessData(), DFGNode_arrayMode() and so on read them.
    uint64_t opInfo, opInfo2;
    SpeculatedType prediction;
    /// Only in SSA, and only while a phase keeps it.
    DFGBasicBlock *owner;
    /// Within a phase only. `replacement` for substitution, `epoch` for the analyses that count epochs.
    union { DFGNode *replacement; uint32_t epoch; };
    uint16_t op;
    DFGNodeFlags flags;
    /// Its place in DFGGraph.nodes. A generator's spill slot. How many use it, exact only behind DCE.
    uint32_t index;
    VirtualRegister virtualRegister;
    uint32_t refCount;
};

/// Arguments, then locals, then the temporaries of checkpoints, in one row.
typedef struct DFGOperandCounts { uint32_t arguments, locals, tmps; } DFGOperandCounts;
typedef enum DFGOperandKind { DFG_OPERAND_ARGUMENT, DFG_OPERAND_LOCAL, DFG_OPERAND_TMP } DFGOperandKind;
typedef struct DFGOperand { uint8_t kind; int32_t value; } DFGOperand;
static inline uint32_t DFGOperandCounts_operandIndex(DFGOperandCounts c, DFGOperand o) { return o.kind == DFG_OPERAND_ARGUMENT ? (uint32_t)o.value : o.kind == DFG_OPERAND_LOCAL ? c.arguments + (uint32_t)o.value : c.arguments + c.locals + (uint32_t)o.value; }
static inline uint32_t DFGOperandCounts_numberOfOperands(DFGOperandCounts c) { return c.arguments + c.locals + c.tmps; }

/// How a variable lies on the machine stack.
typedef enum DFGFlushFormat { DeadFlush, FlushedInt32, FlushedInt52, FlushedDouble, FlushedCell, FlushedBoolean, FlushedJSValue, ConflictingFlush } DFGFlushFormat;
DFGNodeFlags DFG_resultFor(DFGFlushFormat f);
DFGUseKind DFG_useKindFor(DFGFlushFormat f), DFG_uncheckedUseKindFor(DFGFlushFormat f);
SpeculatedType DFG_typeFilterForFlushFormat(DFGFlushFormat f);

/// One variable in one stretch of its life. Union-find: phis unite the pieces (Unification), and only the root of each class is asked.
typedef struct DFGVariableAccessData {
    struct DFGVariableAccessData *parent;
    DFGOperand operand;
    VirtualRegister machineLocal;
    SpeculatedType prediction, argumentAwarePrediction;
    DFGNodeFlags flags;
    bool shouldNeverUnbox, structureCheckHoistingFailed, checkArrayHoistingFailed, isProfitableToUnbox, isLoadedFrom;
    /// Votes of the users: [0] want a value, [1] want a double. A ratio of 2 (doubleVoteRatioForDoubleFormat) decides for the double.
    float votes[2];
    uint8_t doubleFormatState;
} DFGVariableAccessData;
typedef enum DFGDoubleFormatState { EmptyDoubleFormatState, UsingDoubleFormat, NotUsingDoubleFormat, CantUseDoubleFormat } DFGDoubleFormatState;
/// Puts a new one into DFGGraph.variableAccessData.
DFGVariableAccessData *DFGGraph_addVariableAccessData(DFGGraph *g, DFGOperand operand);
/// Only the root answers for the class. `prediction`, `argumentAwarePrediction` and `doubleFormatState` are asked there; the flags, `shouldNeverUnbox` and the rest are those of the object that is asked.
DFGVariableAccessData *DFGVariableAccessData_find(DFGVariableAccessData *v);
bool DFGVariableAccessData_mergeArgumentAwarePrediction(DFGVariableAccessData *v, SpeculatedType more), DFGVariableAccessData_mergeDoubleFormatState(DFGVariableAccessData *v, DFGDoubleFormatState state),
    DFGVariableAccessData_makePredictionForDoubleFormat(DFGVariableAccessData *v), DFGVariableAccessData_couldRepresentInt52(DFGVariableAccessData *v), DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(DFGVariableAccessData *v);
void DFGVariableAccessData_unify(DFGVariableAccessData *a, DFGVariableAccessData *b);
bool DFGVariableAccessData_predict(DFGVariableAccessData *v, SpeculatedType more);
DFGFlushFormat DFGVariableAccessData_flushFormat(DFGVariableAccessData *v);
bool DFGVariableAccessData_shouldUnboxIfPossible(DFGVariableAccessData *v), DFGVariableAccessData_shouldUseDoubleFormat(DFGVariableAccessData *v), DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(DFGVariableAccessData *v);

/// A constant of the graph. Weak: the code goes when the cell is not marked (weak references of the plan). Strong: the code keeps it alive, as a constant of the source. `structure` is that at the moment of freezing.
typedef struct DFGFrozenValue { JSValue value; Structure *structure; bool isStrong; } DFGFrozenValue;
/// A text that nobody has made yet: known letters, or one letter.
typedef struct DFGLazyJSValue { enum { DFG_KnownValue, DFG_KnownStringImpl } kind; union { DFGFrozenValue *value; StringImpl *letters; }; } DFGLazyJSValue;

/// While the parser runs a target is an offset in the bytecode, behind linkBlocks() a block. `count` is the estimate of StaticExecutionCountEstimation.
typedef struct DFGBranchTarget { union { DFGBasicBlock *block; uintptr_t bytecodeIndex; }; float count; } DFGBranchTarget;
typedef struct DFGBranchData { DFGBranchTarget taken, notTaken; } DFGBranchData;
typedef enum DFGSwitchKind { DFG_SwitchImm, DFG_SwitchChar, DFG_SwitchString, DFG_SwitchCell } DFGSwitchKind;
typedef struct DFGSwitchCase { DFGLazyJSValue value; DFGBranchTarget target; } DFGSwitchCase;
typedef struct DFGSwitchData { Vector(DFGSwitchCase) cases; DFGBranchTarget fallThrough; uint32_t switchTableIndex; uint8_t kind; bool didUseJumpTable; } DFGSwitchData;

typedef struct DFGStorageAccessData { PropertyOffset offset; uint32_t identifierNumber; } DFGStorageAccessData;
typedef struct DFGStackAccessData { DFGOperand operand; VirtualRegister machineLocal; uint8_t format; } DFGStackAccessData;
typedef struct DFGTransition { Structure *previous, *next; } DFGTransition;
/// How one of several layouts is read: a constant, from a holder, or from the object itself.
typedef struct DFGGetByOffsetMethod { enum { DFG_MethodInvalid, DFG_MethodConstant, DFG_MethodLoad, DFG_MethodLoadFromPrototype } kind; DFGFrozenValue *constantOrPrototype; PropertyOffset offset; } DFGGetByOffsetMethod;
typedef struct DFGMultiGetByOffsetCase { StructureSet set; DFGGetByOffsetMethod method; } DFGMultiGetByOffsetCase;
typedef struct DFGMultiGetByOffsetData { uint32_t identifierNumber; Vector(DFGMultiGetByOffsetCase) cases; } DFGMultiGetByOffsetData;
/// `result`: of a delete only, what `delete` answers. A delete that finds nothing to take away has no `newStructure` and invalidOffset.
typedef struct DFGMultiPutByOffsetCase { StructureSet oldStructures; Structure *newStructure; PropertyOffset offset; bool isTransition, reallocates, result; } DFGMultiPutByOffsetCase;
typedef struct DFGMultiPutByOffsetData { uint32_t identifierNumber; Vector(DFGMultiPutByOffsetCase) cases; } DFGMultiPutByOffsetData;
typedef struct DFGMultiDeleteByOffsetData { uint32_t identifierNumber; Vector(DFGMultiPutByOffsetCase) cases; } DFGMultiDeleteByOffsetData;
typedef struct DFGMatchStructureData { Vector(struct { Structure *structure; bool result; }) variants; } DFGMatchStructureData;
typedef struct DFGMultiByValData { ArrayModes arrayModes, observedArrayModes; DFGArrayMode arrayMode; } DFGMultiByValData;
typedef struct DFGLoadVarargsData { VirtualRegister start, count, machineStart, machineCount; uint32_t offset, mandatoryMinimum, limit; BitVector *bitVector; } DFGLoadVarargsData;
typedef struct DFGCallVarargsData { int32_t firstVarArgOffset; BitVector *bitVector; } DFGCallVarargsData;
/// These three fill one opInfo of 64 bits each. `isLittleEndian` is a TriState: Indeterminate asks a child of the node. `isFloatingPoint` is for DataViewSet.
typedef union DFGNewArrayBufferData { struct { uint32_t vectorLengthHint, indexingMode; }; uint64_t asQuadWord; } DFGNewArrayBufferData;
typedef union DFGDataViewData { struct { uint8_t byteSize; bool isSigned, isResizable, isFloatingPoint; uint8_t isLittleEndian; }; uint64_t asQuadWord; } DFGDataViewData;
typedef union DFGNewArrayWithSpeciesData { struct { uint32_t arrayMode; uint8_t indexingMode, vectorLengthHint; }; uint64_t asQuadWord; } DFGNewArrayWithSpeciesData;
_Static_assert(sizeof(DFGNewArrayBufferData) == 8 && sizeof(DFGDataViewData) == 8 && sizeof(DFGNewArrayWithSpeciesData) == 8, "one opInfo");
typedef struct DFGEntrySwitchData { Vector(DFGBasicBlock *) cases; } DFGEntrySwitchData;
typedef struct DFGCallCustomAccessorData { const void *customAccessor; CacheableIdentifier identifier; } DFGCallCustomAccessorData;
/// `throwsIfAbsent`: a global by its name, a ReferenceError if it is gone.
typedef struct DFGGetByIdData { CacheableIdentifier identifier; uint8_t cacheType; bool throwsIfAbsent; } DFGGetByIdData;

/// What an object that was never made has in it, by name of the place: for exits and for MaterializeNewObject.
typedef enum DFGPromotedLocationKind {
    InvalidPromotedLocationKind, ActivationScopePLoc, ActivationSymbolTablePLoc, ArgumentCountPLoc, ArgumentPLoc, ArgumentsCalleePLoc, ArrayButterflyPLoc,
    ArrayIndexedPropertyPLoc, ArrayButterflyPublicLengthPLoc, ClosureVarPLoc, InternalFieldObjectPLoc, FunctionActivationPLoc, FunctionExecutablePLoc,
    IndexedPropertyPLoc, NamedPropertyPLoc, StructurePLoc, PublicLengthPLoc, VectorLengthPLoc, SpreadPLoc, NewArrayWithSpreadArgumentPLoc,
    NewArrayBufferPLoc, RegExpObjectRegExpPLoc, RegExpObjectLastIndexPLoc
} DFGPromotedLocationKind;
typedef struct DFGPromotedLocationDescriptor { uint8_t kind; uint32_t info; } DFGPromotedLocationDescriptor;
typedef struct DFGPromotedHeapLocation { DFGNode *base; DFGPromotedLocationDescriptor meta; } DFGPromotedHeapLocation;
typedef struct DFGObjectMaterializationData { Vector(DFGPromotedLocationDescriptor) properties; } DFGObjectMaterializationData;

/// Where an exit finds the value of an operand: in a node, or on the stack in this format. A node of 1 is "not available", NULL "nobody has decided yet".
typedef struct DFGFlushedAt { uint8_t format; VirtualRegister virtualRegister; } DFGFlushedAt;
typedef struct DFGAvailability { DFGNode *node; DFGFlushedAt flushedAt; } DFGAvailability;
#define DFG_UNAVAILABLE ((DFGNode *)1)
/// For the operands, and for the fields of objects that were not made.
typedef struct DFGAvailabilityMap { DFGAvailability *locals; Vector(struct { DFGPromotedHeapLocation at; DFGAvailability value; }) heap; } DFGAvailabilityMap;

struct DFGAbstractValue;
/// A node, or in SSA the shadow of a phi: the value that Upsilons have given it and that it does not have yet. The lowest bit of the address says shadow.
typedef struct DFGNodeFlowProjection { uintptr_t word; } DFGNodeFlowProjection;

typedef enum DFGBranchDirection { DFG_InvalidBranchDirection, DFG_TakeTrue, DFG_TakeFalse, DFG_TakeBoth } DFGBranchDirection;
/// Whether a constant whose structure is watched surely still has it: no longer behind an effect, again behind an invalidation point.
typedef enum DFGStructureClobberState { DFG_StructuresAreWatched, DFG_StructuresAreClobbered } DFGStructureClobberState;

struct DFGBasicBlock {
    BytecodeIndex bytecodeBegin;
    uint32_t index;
    uint8_t cfaStructureClobberStateAtHead, cfaStructureClobberStateAtTail, cfaBranchDirection;
    bool cfaHasVisited, cfaShouldRevisit, cfaDidFinish, intersectionOfCFAHasVisited, isOSRTarget, isCatchEntrypoint, isLinked, isReachable, isExcludedFromFTLCodeSizeEstimation;
    float executionCount;
    Vector(DFGNode *) nodes;
    Vector(DFGNode *) phis;
    Vector(DFGBasicBlock *) predecessors;
    /// One for each operand (DFGGraph.operands). NULL where the operand is dead.
    DFGNode **variablesAtHead, **variablesAtTail;
    struct DFGAbstractValue *valuesAtHead, *valuesAtTail, *intersectionOfPastValuesAtHead;
    struct DFGSSAData {
        DFGAvailabilityMap availabilityAtHead, availabilityAtTail;
        Vector(DFGNodeFlowProjection) liveAtHead;
        Vector(DFGNodeFlowProjection) liveAtTail;
        struct DFGNodeAbstractValuePair *valuesAtHead, *valuesAtTail;
        /// How many they are: a later liveness changes liveAtHead and liveAtTail, not these.
        uint32_t valuesAtHeadCount, valuesAtTailCount;
    } *ssa;
};

typedef enum DFGGraphForm { DFG_LoadStore, DFG_ThreadedCPS, DFG_SSA } DFGGraphForm;
typedef enum DFGUnificationState { DFG_LocallyUnified, DFG_GloballyUnified } DFGUnificationState;
typedef enum DFGRefCountState { DFG_EverythingIsLive, DFG_ExactRefCount } DFGRefCountState;
typedef enum DFGFixpointState { DFG_BeforeFixpoint, DFG_FixpointNotConverged, DFG_FixpointConverged } DFGFixpointState;
typedef enum DFGPlanStage { DFG_StageInitial, DFG_AfterFixup, DFG_LICMAndLater, DFG_AfterStackLayout } DFGPlanStage;

struct DFGGraph {
    Arena *arena;
    VM *vm;
    struct JITPlan *plan;
    /// The one that is compiled, and the one whose profiles are read.
    CodeBlock *codeBlock, *profiledBlock;
    Vector(DFGBasicBlock *) blocks;
    Vector(DFGBasicBlock *) roots;
    Vector(DFGEdge) varArgChildren;
    /// By DFGNode.index. A place that a dead node leaves is used again.
    Vector(DFGNode *) nodes;
    Vector(uint32_t) freeNodeIndices;
    HashMap frozenValueMap;
    Vector(DFGFrozenValue *) frozenValues;
    Vector(DFGVariableAccessData *) variableAccessData;
    Vector(struct DFGArgumentPosition *) argumentPositions;
    Vector(struct DFGInlineVariableData { InlineCallFrame *frame; uint32_t argumentPositionStart; DFGVariableAccessData *calleeVariable; }) inlineVariableData;
    Vector(InlineCallFrame *) inlineCallFrames;
    Vector(JSAtom) identifiers;
    Vector(struct DFGTupleData { uint32_t refCount; VirtualRegister virtualRegister; DFGNodeFlags resultFlags; }) tupleData;
    Vector(DFGStackAccessData *) stackAccessData;
    Vector(struct { DFGBasicBlock *root; DFGNode **arguments; }) rootToArguments;
    Vector(DFGFlushFormat *) argumentFormats;
    Vector(struct { JSObject *object; PropertyOffset offset; }) safeToLoad;
    /// CodeBlock to FullBytecodeLiveness.
    HashMap bytecodeLiveness;
    /// DesiredWatchpoints.m_registeredNotWatchedStructures: registered, and nobody has asked yet that they be watched.
    HashSet registeredNotWatchedStructures;
    /// Integers from 0 on that were frozen, for the heap locations of clobberize.
    Vector(uint32_t) uint32ValuesInUse;
    /// The tables of `switch`. The parser copies those of merged functions here, the generator fills them and gives them to the DFGJITCode.
    Vector(const struct UnlinkedSimpleJumpTable *) unlinkedSwitchJumpTables;
    Vector(struct SimpleJumpTable *) switchJumpTables;
    Vector(const struct UnlinkedStringJumpTable *) unlinkedStringSwitchJumpTables;
    Vector(struct StringJumpTable *) stringSwitchJumpTables;
    Vector(ConcatKeyAtomStringCache *) concatKeyAtomStringCaches;
    /// Texts that the compiler made and only the graph holds (LazyJSValue): they are counted, and given back with the plan, on the thread of the runtime.
    HashMap localStrings;
    /// LinkerIR while the code is made: value to number. The key is `type << 56 | pointer`.
    Vector(struct DFGLinkerConstant *) constantPool;
    HashMap constantPoolMap;
    /// Entry of `catch`: number of the entrance to BytecodeIndex, what is known of each, and how many locals the largest needs.
    HashMap entrypointIndexToCatchBytecodeIndex;
    Vector(struct DFGCatchEntrypointData *) catchEntrypoints;
    uint32_t maxLocalsForCatchOSREntry;
    bool hasMaxLocalsForCatchOSREntry;
    /// Accesses by index that profiles call slow, so the generator writes the call at once.
    HashMap slowGetByVal, slowPutByVal;
    /// `ssaCFG` reads the blocks as they are at each question: a node is a block. It is there from DFGGraph_init() on. `cpsCFG` is a copy with an artificial root: block n is node n + 1.
    CFG cpsCFG, ssaCFG;
    Dominators *cpsDominators, *ssaDominators, *backwardsDominators;
    struct DFGControlEquivalenceAnalysis *controlEquivalenceAnalysis;
    NaturalLoops *cpsNaturalLoops, *ssaNaturalLoops;
    DFGOperandCounts operands;
    uint32_t localVars, tmps, nextMachineLocal, parameterSlots, numberOfEntrypoints;
    uint8_t fixpointState, form, unificationState, planStage, refCountState;
    bool allStructuresAreRegistered, hasDebuggerEnabled, hasExceptionHandlers, isInSSAConversion, isValidating, shouldFixAvailability;
};

DFGNode *DFGGraph_addNode(DFGGraph *g, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge b, DFGEdge c);
DFGNode *DFGGraph_addVarArgNode(DFGGraph *g, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, uint32_t firstChild, uint32_t count);
void DFGGraph_deleteNode(DFGGraph *g, DFGNode *node);
void DFGNode_setOpAndDefaultFlags(DFGNode *node, DFGNodeType op);
static inline DFGNodeFlags DFG_canonicalResultRepresentation(DFGNodeFlags flags) { flags &= NodeResultMask; return flags == NodeResultDouble || flags == NodeResultInt52 || flags == NodeResultStorage ? flags : NodeResultJS; }
static inline DFGUseKind DFG_useKindForResult(DFGNodeFlags result) { return result == NodeResultInt52 ? Int52RepUse : result == NodeResultDouble ? DoubleRepUse : result == NodeResultStorage ? KnownStorageUse : UntypedUse; }
static inline bool DFGNode_hasVarArgs(const DFGNode *n) { return n->flags & NodeHasVarArgs; }
static inline DFGEdge DFGNode_defaultEdge(DFGNode *n) { return DFGEdge_make(n, DFG_useKindForResult(n->flags & NodeResultMask)); }
void DFGNode_setFlags(DFGNode *node, DFGNodeFlags flags);
bool DFGNode_mergeFlags(DFGNode *node, DFGNodeFlags flags), DFGNode_filterFlags(DFGNode *node, DFGNodeFlags flags), DFGNode_clearFlags(DFGNode *node, DFGNodeFlags flags);
void DFGNode_setResult(DFGNode *node, DFGNodeFlags result);
void DFGNode_removeWithoutChecks(DFGNode *node);
void DFGNode_replaceWithWithoutChecks(DFGNode *node, DFGNode *by);
bool DFGNode_isTerminal(const DFGNode *node), DFGNode_isTuple(const DFGNode *node), DFGNode_isConstant(const DFGNode *node);
bool DFGNode_hasVariableAccessData(const DFGNode *node, const DFGGraph *g);
bool DFGNode_hasStructureSet(const DFGNode *node), DFGNode_hasStructure(const DFGNode *node), DFGNode_hasCellOperand(const DFGNode *node), DFGNode_hasStorageAccessData(const DFGNode *node),
    DFGNode_hasIdentifier(const DFGNode *node), DFGNode_hasStackAccessData(const DFGNode *node), DFGNode_hasUnlinkedOperand(const DFGNode *node), DFGNode_hasTransition(const DFGNode *node),
    DFGNode_hasArrayMode(const DFGNode *node), DFGNode_hasArrayModes(const DFGNode *node), DFGNode_hasHeapPrediction(const DFGNode *node), DFGNode_hasConstant(const DFGNode *node),
    DFGNode_isCheckNode(const DFGNode *node), DFGNode_hasArgumentsChild(const DFGNode *node), DFGNode_hasCacheableIdentifier(const DFGNode *node), DFGNode_hasGetByIdData(const DFGNode *node),
    DFGNode_hasAccessorAttributes(const DFGNode *node), DFGNode_hasVectorLengthHint(const DFGNode *node), DFGNode_hasIndexingType(const DFGNode *node), DFGNode_hasNumberOfFrameSlots(const DFGNode *node),
    DFGNode_hasCallVarargsData(const DFGNode *node), DFGNode_hasLoadVarargsData(const DFGNode *node), DFGNode_hasNumericResult(const DFGNode *node), DFGNode_hasIntrinsic(const DFGNode *node),
    DFGNode_hasStorageChild(const DFGNode *node), DFGNode_hasObjectMaterializationData(const DFGNode *node), DFGNode_isPhantomAllocation(const DFGNode *node), DFGNode_hasECMAMode(const DFGNode *node),
    DFGNode_hasArithMode(const DFGNode *node), DFGNode_hasArithRoundingMode(const DFGNode *node), DFGNode_isFunctionAllocation(const DFGNode *node), DFGNode_isPhantomFunctionAllocation(const DFGNode *node);

/// What lies in opInfo and opInfo2. Ask the `has...` in front of it: nothing here looks at the kind of the node unless the place depends on it.
#define DFG_INFO(name, type, field) static inline type *DFGNode_##name(const DFGNode *n) { return (type *)(uintptr_t)n->field; }
DFG_INFO(cellOperand, DFGFrozenValue, opInfo) DFG_INFO(cellOperand2, DFGFrozenValue, opInfo2) DFG_INFO(lazyJSValue, DFGLazyJSValue, opInfo)
DFG_INFO(phi, DFGNode, opInfo) DFG_INFO(structureSet, StructureSet, opInfo) DFG_INFO(structure, Structure, opInfo) DFG_INFO(transition, DFGTransition, opInfo) DFG_INFO(storagePointer, void, opInfo)
DFG_INFO(storageAccessData, DFGStorageAccessData, opInfo) DFG_INFO(stackAccessData, DFGStackAccessData, opInfo) DFG_INFO(getByIdData, DFGGetByIdData, opInfo)
DFG_INFO(callCustomAccessorData, DFGCallCustomAccessorData, opInfo) DFG_INFO(multiGetByOffsetData, DFGMultiGetByOffsetData, opInfo) DFG_INFO(multiPutByOffsetData, DFGMultiPutByOffsetData, opInfo)
DFG_INFO(multiDeleteByOffsetData, DFGMultiDeleteByOffsetData, opInfo) DFG_INFO(multiByValData, DFGMultiByValData, opInfo) DFG_INFO(matchStructureData, DFGMatchStructureData, opInfo)
DFG_INFO(objectMaterializationData, DFGObjectMaterializationData, opInfo2) DFG_INFO(callVarargsData, DFGCallVarargsData, opInfo) DFG_INFO(loadVarargsData, DFGLoadVarargsData, opInfo)
DFG_INFO(branchData, DFGBranchData, opInfo) DFG_INFO(switchData, DFGSwitchData, opInfo) DFG_INFO(entrySwitchData, DFGEntrySwitchData, opInfo) DFG_INFO(targetBlock, DFGBasicBlock, opInfo)
DFG_INFO(watchpointSet, WatchpointSet, opInfo) DFG_INFO(variablePointer, WriteBarrier, opInfo) DFG_INFO(argumentsInlineCallFrame, InlineCallFrame, opInfo)
#undef DFG_INFO
/// The root of its class, NULL before somebody has given it one.
static inline DFGVariableAccessData *DFGNode_variableAccessData(const DFGNode *n) { return n->opInfo ? DFGVariableAccessData_find((DFGVariableAccessData *)(uintptr_t)n->opInfo) : NULL; }
static inline uint32_t DFGNode_identifierNumber(const DFGNode *n) { return (uint32_t)n->opInfo; }
static inline uint32_t DFGNode_getPutInfo(const DFGNode *n) { return (uint32_t)(n->opInfo >> 32); }
static inline SpeculatedType DFGNode_getHeapPrediction(const DFGNode *n) { return n->opInfo2; }
/// Operand::asBits(): the value in the lower half, the kind above it.
static inline uint64_t DFGOperand_asBits(DFGOperand o) { return (uint64_t)o.kind << 32 | (uint32_t)o.value; }
static inline DFGOperand DFGOperand_fromBits(uint64_t bits) { return (DFGOperand){ (uint8_t)(bits >> 32), (int32_t)bits }; }
static inline DFGOperand DFGNode_unlinkedOperand(const DFGNode *n) { return DFGOperand_fromBits(n->opInfo); }
/// The empty value for PhantomDirectArguments and PhantomClonedArguments.
const DFGFrozenValue *DFGNode_constant(const DFGNode *node);
/// Where the array mode lies depends on the node.
DFGArrayMode DFGNode_arrayMode(const DFGNode *node);
bool DFGNode_setArrayMode(DFGNode *node, DFGArrayMode mode);
CacheableIdentifier DFGNode_cacheableIdentifier(const DFGNode *node);
uint32_t DFGNode_vectorLengthHint(const DFGNode *node), DFGNode_storageChildIndex(const DFGNode *node);
int32_t DFGNode_accessorAttributes(const DFGNode *node);
/// `indexingMode` has the bit CopyOnWrite, `indexingType` has not.
uint8_t DFGNode_indexingMode(const DFGNode *node), DFGNode_indexingType(const DFGNode *node), DFGNode_ecmaMode(const DFGNode *node);
DFGEdge *DFGNode_argumentsChild(DFGNode *node);
/// The bits of arithmetic; only a node that can make a negative zero is asked about it.
DFGNodeFlags DFGNode_arithNodeFlags(const DFGNode *node);
/// Arith::Mode, in opInfo of the nodes that have one, and Arith::RoundingMode.
typedef enum DFGArithMode { ArithMode_NotSet, ArithMode_Unchecked, ArithMode_CheckOverflow, ArithMode_CheckOverflowAndNegativeZero, ArithMode_DoOverflow } DFGArithMode;
typedef enum DFGArithRoundingMode { ArithRoundingMode_Int32, ArithRoundingMode_Int32WithNegativeZeroCheck, ArithRoundingMode_Double } DFGArithRoundingMode;
/// A tuple has no register of its own: `virtualRegister` is the local whose number is its first place in DFGGraph.tupleData.
static inline uint32_t DFGNode_tupleOffset(const DFGNode *n) { return VirtualRegister_toLocal(n->virtualRegister); }
static inline uint32_t DFGNode_tupleSize(const DFGNode *n) { return DFGNode_isTuple(n) ? 2 : 0; }
static inline bool DFGNode_hasVirtualRegister(const DFGNode *n) { return n->virtualRegister != InvalidVirtualRegister && !DFGNode_isTuple(n); }

static inline bool CodeOrigin_isSet(CodeOrigin o) { return o.bytecodeIndex != invalidBytecodeIndex; }
static inline DFGNodeOrigin DFGNodeOrigin_withSemantic(DFGNodeOrigin o, CodeOrigin semantic) { if (CodeOrigin_isSet(o.semantic) && CodeOrigin_isSet(semantic)) o.semantic = semantic; return o; }
static inline DFGNodeOrigin DFGNodeOrigin_withForExitAndExitOK(DFGNodeOrigin o, CodeOrigin forExit, bool exitOK) { if (CodeOrigin_isSet(o.semantic)) { if (CodeOrigin_isSet(forExit)) o.forExit = forExit; o.exitOK = exitOK; } return o; }
static inline DFGNodeOrigin DFGNodeOrigin_withExitOK(DFGNodeOrigin o, bool exitOK) { o.exitOK = exitOK; return o; }
static inline DFGNodeOrigin DFGNodeOrigin_takeValidExit(DFGNodeOrigin o, bool *canExit) { o.exitOK &= *canExit; *canExit = false; return o; }
static inline DFGNodeOrigin DFGNodeOrigin_withWasHoisted(DFGNodeOrigin o) { o.wasHoisted = true; return o; }

/// Those of the three that the user still has to check, at the front.
DFGAdjacencyList DFGAdjacencyList_justChecks(const DFGAdjacencyList *list);
/// The conversions of DFGNode.h: each clears flags, children and opInfo in its own way.
void DFGNode_convertToCheckStructure(DFGNode *node, const StructureSet *set), DFGNode_convertToCheckStructureOrEmpty(DFGNode *node, const StructureSet *set);
void DFGNode_convertCheckStructureOrEmptyToCheckStructure(DFGNode *node), DFGNode_convertToCheckStructureImmediate(DFGNode *node, DFGNode *structure), DFGNode_convertCheckArrayOrEmptyToCheckArray(DFGNode *node);
void DFGNode_convertToIdentity(DFGNode *node), DFGNode_convertToIdentityOn(DFGNode *node, DFGNode *child);
void DFGNode_convertToConstant(DFGNode *node, DFGFrozenValue *value);
void DFGNode_convertToLazyJSConstant(DFGGraph *g, DFGNode *node, DFGLazyJSValue value);
SpeculatedType DFG_speculatedTypeOfLazyJSValue(const DFGLazyJSValue *v);
void DFGNode_convertToConstantStoragePointer(DFGNode *node, void *pointer);
void DFGNode_convertToPutStack(DFGNode *node, DFGStackAccessData *data), DFGNode_convertToGetStack(DFGNode *node, DFGStackAccessData *data);
void DFGNode_convertToGetByOffset(DFGNode *node, DFGStorageAccessData *data, DFGEdge storage, DFGEdge base), DFGNode_convertToPutByOffset(DFGNode *node, DFGStorageAccessData *data, DFGEdge storage, DFGEdge base);
void DFGNode_convertToMultiGetByOffset(DFGNode *node, DFGMultiGetByOffsetData *data), DFGNode_convertToMultiPutByOffset(DFGNode *node, DFGMultiPutByOffsetData *data);
void DFGNode_convertToMultiGetByVal(DFGNode *node, DFGMultiByValData *data), DFGNode_convertToMultiPutByVal(DFGNode *node, DFGMultiByValData *data);
void DFGNode_convertToNewRegExp(DFGNode *node, DFGFrozenValue *regExp, DFGEdge index);
void DFGNode_convertToPhantomNewArrayWithButterfly(DFGNode *node), DFGNode_convertToPhantomNewButterflyWithSize(DFGNode *node), DFGNode_convertToPhantomNewObject(DFGNode *node),
    DFGNode_convertToPhantomNewFunction(DFGNode *node), DFGNode_convertToPhantomNewGeneratorFunction(DFGNode *node), DFGNode_convertToPhantomNewInternalFieldObject(DFGNode *node),
    DFGNode_convertToPhantomNewAsyncFunction(DFGNode *node), DFGNode_convertToPhantomNewAsyncGeneratorFunction(DFGNode *node), DFGNode_convertToPhantomCreateActivation(DFGNode *node),
    DFGNode_convertToPhantomNewRegExp(DFGNode *node), DFGNode_convertToPhantomNewPromise(DFGNode *node);
void DFGNode_convertPhantomToPhantomLocal(DFGNode *node), DFGNode_convertFlushToPhantomLocal(DFGNode *node), DFGNode_convertToToString(DFGNode *node), DFGNode_convertToArithNegate(DFGNode *node);
void DFGNode_convertToCompareEqPtr(DFGNode *node, DFGFrozenValue *cell, DFGEdge operand), DFGNode_convertToNumberToStringWithValidRadixConstant(DFGNode *node, int32_t radix);
void DFGNode_convertToGetGlobalThis(DFGNode *node), DFGNode_convertToCallObjectConstructor(DFGNode *node, DFGFrozenValue *globalObject);
void DFGNode_convertToNewStringObject(DFGNode *node, Structure *structure), DFGNode_convertToNewObject(DFGNode *node, Structure *structure),
    DFGNode_convertToNewInternalFieldObject(DFGNode *node, Structure *structure), DFGNode_convertToNewPromise(DFGNode *node, Structure *structure);
void DFGNode_convertToNewResolvedPromise(DFGNode *node, DFGEdge argument, bool isResolvedValueKnownNonThenable);
void DFGNode_convertToSetRegExpObjectLastIndex(DFGNode *node), DFGNode_convertToPurifyNaN(DFGNode *node, DFGNode *input);
void DFGNode_convertToNewArrayBuffer(DFGNode *node, DFGFrozenValue *immutableButterfly), DFGNode_convertToNewArrayWithSize(DFGNode *node),
    DFGNode_convertToNewArrayWithButterfly(DFGNode *node, DFGEdge size, DFGNode *butterfly), DFGNode_convertToNewArrayWithSizeAndStructure(DFGGraph *g, DFGNode *node, Structure *structure);
void DFGNode_convertToNewBoundFunction(DFGNode *node, DFGFrozenValue *executable), DFGNode_convertToDirectCall(DFGNode *node, DFGFrozenValue *executable);
void DFGNode_convertToRegExpExecNonGlobalOrStickyWithoutChecks(DFGNode *node, DFGFrozenValue *regExp), DFGNode_convertToRegExpExecStickyWithoutChecks(DFGNode *node, DFGFrozenValue *regExp),
    DFGNode_convertToRegExpMatchFastGlobalWithoutChecks(DFGNode *node, DFGFrozenValue *regExp), DFGNode_convertToRegExpMatchFast(DFGNode *node, DFGNode *globalObjectNode),
    DFGNode_convertToRegExpSearch(DFGNode *node, DFGNode *globalObjectNode), DFGNode_convertToRegExpTestInline(DFGNode *node, DFGFrozenValue *globalObject, DFGFrozenValue *regExp);
void DFGNode_convertToDefineDataProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge property, DFGEdge value, DFGEdge attributes),
    DFGNode_convertToDefineAccessorProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge property, DFGEdge getter, DFGEdge setter, DFGEdge attributes),
    DFGNode_convertToEnumeratorHasOwnProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge propertyName, DFGEdge index, DFGEdge mode, DFGEdge enumerator, DFGArrayMode arrayMode, uint32_t enumeratorMetadata),
    DFGNode_convertToObjectDefinePropertyFromFields(DFGGraph *g, DFGNode *node, DFGEdge target, DFGEdge key, DFGEdge enumerable, DFGEdge configurable, DFGEdge value, DFGEdge writable, DFGEdge getter, DFGEdge setter),
    DFGNode_convertToPutByIdDirect(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge value, CacheableIdentifier identifier, uint8_t ecmaMode),
    DFGNode_convertToDeleteById(DFGNode *node, CacheableIdentifier identifier), DFGNode_convertToGetByIdMaybeMegamorphic(DFGGraph *g, DFGNode *node, CacheableIdentifier identifier),
    DFGNode_convertToPutByIdMaybeMegamorphic(DFGGraph *g, DFGNode *node, CacheableIdentifier identifier), DFGNode_convertToInByIdMaybeMegamorphic(DFGNode *node, CacheableIdentifier identifier);
/// Of bytecode/InlineCacheCompiler.h, block 1: names that the shared cache for many structures may answer.
bool canUseMegamorphicGetById(JSAtom uid), canUseMegamorphicInById(JSAtom uid), canUseMegamorphicPutById(JSAtom uid);
/// Turns a node into Check with those children that still have to ask, or into nothing (Node::remove).
void DFGNode_remove(DFGGraph *g, DFGNode *node);
/// Becomes Identity in CPS and is taken out by the next CSE; `replacement` in SSA (Node::replaceWith).
void DFGNode_replaceWith(DFGGraph *g, DFGNode *node, DFGNode *by);
DFGEdge *DFGGraph_children(DFGGraph *g, DFGNode *node, uint32_t *count);
void DFGGraph_init(DFGGraph *g, Arena *arena);
DFGBasicBlock *DFGBasicBlock_new(DFGGraph *g, BytecodeIndex bytecodeBegin, float executionCount);
StructureSet *DFGGraph_addStructureSet(DFGGraph *g, uint32_t capacity);
void DFGGraph_convertToConstant(DFGGraph *g, DFGNode *node, DFGFrozenValue *value);
static inline DFGEdge *DFGGraph_varArgChild(DFGGraph *g, const DFGNode *node, uint32_t i) { return &g->varArgChildren.data[node->children.list.first + i]; }
#define DFG_DO_TO_CHILDREN(g, node, edge) \
    for (uint32_t edge##_count, edge##_i = 0, edge##_once = 1; edge##_once; edge##_once = 0) \
        for (DFGEdge *edge = DFGGraph_children(g, node, &edge##_count); edge##_i < edge##_count; edge++, edge##_i++) \
            if (!DFGEdge_node(*edge)) { } else
DFGNode *DFGBasicBlock_terminal(const DFGBasicBlock *b, uint32_t *index);
uint32_t DFGBasicBlock_numSuccessors(const DFGBasicBlock *b);
DFGBasicBlock **DFGBasicBlock_successor(DFGBasicBlock *b, uint32_t number);
DFGNode *DFGBasicBlock_appendNode(DFGGraph *g, DFGBasicBlock *b, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge c, DFGEdge d);
DFGNode *DFGBasicBlock_replaceTerminal(DFGGraph *g, DFGBasicBlock *b, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo);

DFGNode *DFGGraph_cloneAndAdd(DFGGraph *g, const DFGNode *node), *DFGBasicBlock_cloneAndAppend(DFGGraph *g, DFGBasicBlock *b, const DFGNode *node);
void DFGBasicBlock_append(DFGGraph *g, DFGBasicBlock *b, DFGNode *node), DFGBasicBlock_insertBeforeTerminal(DFGGraph *g, DFGBasicBlock *b, DFGNode *node);
bool DFGBasicBlock_isInPhis(const DFGBasicBlock *b, const DFGNode *node), DFGBasicBlock_isInBlock(const DFGBasicBlock *b, const DFGNode *node);
void DFGBasicBlock_removePredecessor(DFGBasicBlock *b, const DFGBasicBlock *gone), DFGBasicBlock_replacePredecessor(DFGBasicBlock *b, const DFGBasicBlock *from, DFGBasicBlock *to);

/// Nodes that go into a block all at once at the end of a walk through it, sorted by their place.
typedef struct DFGInsertionSet { DFGGraph *graph; Vector(struct { uint32_t index; DFGNode *node; }) insertions; } DFGInsertionSet;
void DFGInsertionSet_insert(DFGInsertionSet *s, uint32_t index, DFGNode *node);
DFGNode *DFGInsertionSet_insertNode(DFGInsertionSet *s, uint32_t index, SpeculatedType type, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge b, DFGEdge c);
DFGNode *DFGInsertionSet_insertConstant(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, JSValue value, DFGNodeType op);
DFGNode *DFGInsertionSet_insertFrozenConstant(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, const DFGFrozenValue *value, DFGNodeType op);
/// The constant in the representation that the use wants. `Bottom`: NaN, 0 or undefined.
DFGEdge DFGInsertionSet_insertConstantForUse(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGFrozenValue *value, DFGUseKind use), DFGInsertionSet_insertBottomConstantForUse(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGUseKind use);
/// A Check of those children of `node`, or of this edge, that still have to ask; NULL and nothing inserted if there are none.
DFGNode *DFGInsertionSet_insertCheckOfNode(DFGInsertionSet *s, uint32_t index, const DFGNode *node), *DFGInsertionSet_insertCheckOfEdge(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGEdge edge);
/// insertSlow(): called by insert() when the place lies in front of the last one.
void DFGInsertionSet_insertOutOfOrder(DFGInsertionSet *s, uint32_t index, DFGNode *node);
uint32_t DFGInsertionSet_execute(DFGInsertionSet *s, DFGBasicBlock *b);
typedef struct DFGBlockInsertionSet { DFGGraph *graph; Vector(struct { uint32_t index; DFGBasicBlock *block; }) insertions; } DFGBlockInsertionSet;
DFGBasicBlock *DFGBlockInsertionSet_insertBefore(DFGBlockInsertionSet *s, uint32_t index, float executionCount);
bool DFGBlockInsertionSet_execute(DFGBlockInsertionSet *s);

/// From ThreadedCPS to LoadStore: the phis lose their children (Graph::dethread).
void DFGGraph_dethread(DFGGraph *g);
void DFGGraph_performSubstitution(DFGGraph *g, DFGNode *node);
void DFGGraph_substituteGetLocal(DFGGraph *g, DFGBasicBlock *b, uint32_t from, DFGVariableAccessData *variable, DFGNode *by);
void DFGGraph_clearReplacements(DFGGraph *g), DFGGraph_clearEpochs(DFGGraph *g), DFGGraph_initializeNodeOwners(DFGGraph *g), DFGGraph_computeRefCounts(DFGGraph *g), DFGGraph_packNodeIndices(DFGGraph *g);
void DFGGraph_resetReachability(DFGGraph *g), DFGGraph_determineReachability(DFGGraph *g), DFGGraph_killUnreachableBlocks(DFGGraph *g), DFGGraph_killBlockAndItsContents(DFGGraph *g, DFGBasicBlock *b);
void DFGGraph_invalidateCFG(DFGGraph *g), DFGGraph_invalidateNodeLiveness(DFGGraph *g);
void DFGGraph_blocksInPreOrder(DFGGraph *g, NodeList *o), DFGGraph_blocksInPostOrder(DFGGraph *g, NodeList *o);
Dominators *DFGGraph_ensureCPSDominators(DFGGraph *g), *DFGGraph_ensureSSADominators(DFGGraph *g), *DFGGraph_ensureBackwardsDominators(DFGGraph *g);
NaturalLoops *DFGGraph_ensureCPSNaturalLoops(DFGGraph *g), *DFGGraph_ensureSSANaturalLoops(DFGGraph *g);
/// CPS before SSA is made, SSA from the conversion on. In CPS, and in the backwards dominators, block n is node n + 1: SingleRootGraph_node(), SingleRootGraph_block() of wtf_graph.h.
CFG *DFGGraph_ensureCPSCFG(DFGGraph *g);
void DFGGraph_clearCPSCFGData(DFGGraph *g);
typedef struct DFGControlEquivalenceAnalysis { Dominators *dominators, *backwardsDominators; } DFGControlEquivalenceAnalysis;
DFGControlEquivalenceAnalysis *DFGGraph_ensureControlEquivalenceAnalysis(DFGGraph *g);
/// `a` runs before every `b`, and `b` after every `a`. Exits and entries are not looked at.
bool DFGControlEquivalenceAnalysis_dominatesEquivalently(const DFGControlEquivalenceAnalysis *c, const DFGBasicBlock *a, const DFGBasicBlock *b);
bool DFGControlEquivalenceAnalysis_areEquivalent(const DFGControlEquivalenceAnalysis *c, const DFGBasicBlock *a, const DFGBasicBlock *b);
/// ensureLocals, ensureTmps of all blocks at once: `operands` counts for the whole graph. Never fewer.
void DFGGraph_ensureLocals(DFGGraph *g, uint32_t locals), DFGGraph_ensureTmps(DFGGraph *g, uint32_t tmps);

/// What the graph takes for granted. Each writes the wish into the plan (watch.h, DesiredWatchpoints) and says whether it may be relied on.
DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v), *DFGGraph_freezeStrong(DFGGraph *g, JSValue v);
Structure *DFGGraph_registerStructure(DFGGraph *g, Structure *s);
/// `watch` wants the transition set of the structure. `tryWatch` does it if Structure_dfgMayWatch(); registering alone does not.
bool DFGGraph_tryWatch(DFGGraph *g, Structure *s);
void DFGGraph_watch(DFGGraph *g, Structure *s);
/// InferredValue: one scope of this table, one closure of this text. The cell is frozen as a strong one too, so that its set outlives the code.
void DFGGraph_watchSymbolTable(DFGGraph *g, SymbolTable *table), DFGGraph_watchFunctionExecutable(DFGGraph *g, struct FunctionExecutable *executable);
void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s);
/// DesiredWatchpoints.isWatched: its transition set is among the wishes.
bool DFGGraph_isWatched(DFGGraph *g, Structure *s);
/// The sets of the realm, by their name in watch.h: `isWatchingArrayPrototypeChainIsSaneWatchpoint` is DFGGraph_isWatchingGlobalObjectWatchpoint(g, ctx, &sets->arrayPrototypeChainIsSaneWatchpointSet).
bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set);
bool DFGGraph_watchCondition(DFGGraph *g, const ObjectPropertyCondition *c), DFGGraph_watchConditions(DFGGraph *g, const ObjectPropertyConditionSet *c);
/// ValueEmpty if it is not constant. Loads under the lock of the cell, and watches the replacement of the property.
JSValue DFGGraph_tryGetConstantProperty(DFGGraph *g, JSValue base, const StructureSet *set, PropertyOffset offset), DFGGraph_tryGetConstantClosureVar(DFGGraph *g, JSValue environment, uint32_t offset);
/// A load from a prototype becomes a constant if its structure can be watched and the value is known.
DFGGetByOffsetMethod DFGGraph_promoteToConstant(DFGGraph *g, DFGGetByOffsetMethod method);
/// False: a `let` of this name has come since, and what the metadata says is old. The caller leaves.
bool DFGGraph_watchGlobalProperty(DFGGraph *g, JSGlobalObject *ctx, uint32_t identifierNumber);
/// ValueEmpty if the node is not a constant GetterSetter.
JSValue DFGGraph_tryGetConstantGetter(DFGGraph *g, const DFGNode *getterSetter), DFGGraph_tryGetConstantSetter(DFGGraph *g, const DFGNode *getterSetter);
/// A watched condition says that there is a value at this offset of this object.
bool DFGGraph_isSafeToLoad(DFGGraph *g, JSObject *base, PropertyOffset offset);
/// The code whose profiles speak for this frame; NULL is the function that is compiled.
static inline CodeBlock *DFGGraph_baselineCodeBlockFor(const DFGGraph *g, const InlineCallFrame *frame) { return frame ? frame->baselineCodeBlock : g->profiledBlock; }
bool DFGGraph_hasExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind), DFGGraph_hasGlobalExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind);

/// Which registers live in the bytecode at this place, of the function itself and of all those around it (FullBytecodeLiveness of block 1).
void DFGGraph_forAllLiveInBytecode(DFGGraph *g, CodeOrigin at, void (*each)(void *data, DFGOperand o), void *data);
/// The same without the arguments of the function itself, which always live.
void DFGGraph_forAllLocalsAndTmpsLiveInBytecode(DFGGraph *g, CodeOrigin at, void (*each)(void *data, DFGOperand o), void *data);
/// Computed at the first question for this code, and kept in the graph.
const FullBytecodeLiveness *DFGGraph_livenessFor(DFGGraph *g, const CodeBlock *codeBlock);
LivenessCalculationPoint DFGGraph_appropriateLivenessCalculationPoint(DFGGraph *g, CodeOrigin origin, bool isCallerOrigin);
/// Those that live in front of `before` and no longer behind it (ForAllKills.h).
void DFG_forAllKilledOperands(DFGGraph *g, const DFGNode *before, const DFGNode *after, void (*each)(void *data, DFGOperand o), void *data);
bool DFGGraph_isLiveInBytecode(DFGGraph *g, DFGOperand o, CodeOrigin at);
bool DFGGraph_willCatchExceptionInMachineFrame(DFGGraph *g, CodeOrigin at, CodeOrigin *catchOrigin, const UnlinkedHandlerInfo **handler);

/// Prints the graph as JavaScriptCore does: `D@12:<!2:loc3>  GetByOffset(...)`. Tests compare with it.
void DFGGraph_dump(DFGGraph *g, const char *title);
/// The same text in the arena of the graph, ended by a 0. `node` alone, or the whole graph.
char *DFGGraph_toText(DFGGraph *g, const char *title), *DFGGraph_nodeToText(DFGGraph *g, const DFGNode *node);
/// Into a PrintStream of bytecode.h: what others print of their own things takes it.
__attribute__((format(printf, 2, 3))) void PrintStream_printf(PrintStream *out, const char *format, ...);
/// The end of a line: what the node reads and writes, whether it exits. DFGDumpEffects.c asks clobberize for it; each item begins with ", ".
void DFGGraph_dumpEffects(DFGGraph *g, const DFGNode *node, PrintStream *out);
/// The values at the head and tail of a block, by part 3.A2: "loc0:(...) loc1:(...)".
void DFGGraph_dumpAbstractValues(DFGGraph *g, const struct DFGAbstractValue *values, PrintStream *out);
void dumpNodeFlags(DFGNodeFlags flags, PrintStream *out);
/// The rules of DFGValidate.cpp. Runs behind every phase in a build for tests; stops the program with the graph and the rule.
void DFG_validate(DFGGraph *g, bool dumpOnFailure, const char *phase);
#endif
