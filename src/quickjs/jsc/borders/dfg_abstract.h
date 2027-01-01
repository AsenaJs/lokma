/// Border of block 3: what is proved of each value, and what each node reads and writes. JavaScriptCore: dfg/DFGAbstractValue.h, DFGStructureAbstractValue.h, DFGAbstractValueClobberEpoch.h,
/// DFGInPlaceAbstractState.h, DFGAtTailAbstractState.h, DFGAbstractInterpreter.h, DFGAbstractHeap.h, DFGHeapLocation.h, DFGPureValue.h, DFGClobberize.h, DFGMayExit.h, DFGDoesGC.h,
/// DFGSafeToExecute.h, DFGClobbersExitState.h (all two-clause BSD).
///
/// Every phase that moves, joins or drops anything asks here and nowhere else. The rows of DFG_clobberize() stand in dfg_nodes.tsv.
#ifndef DFG_ABSTRACT_H
#define DFG_ABSTRACT_H
#include "dfg_abstract_value.h"

typedef enum DFGClobberState { DFG_NotClobbered, DFG_FoldedClobber, DFG_ObservedTransitions, DFG_ClobberedStructures } DFGClobberState;
/// The state while one block is walked: InPlaceAbstractState. `kind` DFG_AtTail gives AtTailAbstractState, in which LICM asks and writes at the end of any block.
typedef struct DFGInPlaceAbstractState {
    DFGGraph *graph;
    enum { DFG_InPlace, DFG_AtTail } kind;
    DFGBasicBlock *block;
    /// By DFGNode.index, two for each: the node and its shadow.
    DFGAbstractValue *nodes;
    DFGAbstractValue *variables, *tupleValues;
    BitVector activeVariables;
    DFGAbstractValueClobberEpoch epochAtHead, effectEpoch;
    bool isValid, shouldTryConstantFolding;
    /// Only with DFG_AtTail: whether the interpreter may mark an edge as proved. In place it always does.
    bool trustEdgeProofs;
    uint8_t branchDirection, clobberState, structureClobberState;
    /// How many values `nodes` has room for.
    uint32_t nodeCapacity;
    /// Only with DFG_AtTail, by the number of the block: the word of a DFGNodeFlowProjection to its DFGAbstractValue, and the values of its tuples.
    HashMap *valuesAtTail;
    DFGAbstractValue **tupleValuesAtTail;
} DFGInPlaceAbstractState;
static inline DFGNodeFlowProjection DFGNodeFlowProjection_of(DFGNode *node) { return (DFGNodeFlowProjection){ (uintptr_t)node }; }
static inline DFGNodeFlowProjection DFGNodeFlowProjection_shadowOf(DFGNode *node) { return (DFGNodeFlowProjection){ (uintptr_t)node | 1 }; }
static inline DFGNode *DFGNodeFlowProjection_node(DFGNodeFlowProjection p) { return (DFGNode *)(p.word & ~(uintptr_t)1); }
static inline bool DFGNodeFlowProjection_isShadow(DFGNodeFlowProjection p) { return p.word & 1; }
/// No longer if a phase has made something else out of the phi.
static inline bool DFGNodeFlowProjection_isStillValid(DFGNodeFlowProjection p) { return p.word && (!DFGNodeFlowProjection_isShadow(p) || DFGNodeFlowProjection_node(p)->op == DFG_Phi); }
/// `_end` gives the large tables back to the arena.
void DFGInPlaceAbstractState_end(DFGInPlaceAbstractState *s);
/// AtTailAbstractState: takes the values that CFA has left in ssa->valuesAtTail. `_initializeTo` goes to the end of a block; a node that is moved there gets its place with `_createValueForNode`.
void DFGAtTailAbstractState_init(DFGInPlaceAbstractState *s, DFGGraph *g), DFGAtTailAbstractState_initializeTo(DFGInPlaceAbstractState *s, DFGBasicBlock *b), DFGAtTailAbstractState_createValueForNode(DFGInPlaceAbstractState *s, DFGNodeFlowProjection node);
/// atIndex(): the value of a variable, by its place in DFGGraph.operands. `_variables`: all of them, for the dump.
DFGAbstractValue *DFGInPlaceAbstractState_atIndex(DFGInPlaceAbstractState *s, uint32_t index), *DFGInPlaceAbstractState_operand(DFGInPlaceAbstractState *s, DFGOperand o), *DFGInPlaceAbstractState_variables(DFGInPlaceAbstractState *s),
    *DFGInPlaceAbstractState_forTupleNode(DFGInPlaceAbstractState *s, DFGNode *node, uint32_t index);
/// Throws away what the walk through a block has found, so that another may begin.
void DFGInPlaceAbstractState_reset(DFGInPlaceAbstractState *s);
/// Its value and its shadow say nothing.
bool DFGInPlaceAbstractState_hasClearedAbstractState(DFGInPlaceAbstractState *s, DFGNodeFlowProjection node);
static inline bool DFGInPlaceAbstractState_didClobberOrFolded(const DFGInPlaceAbstractState *s) { return s->clobberState != DFG_NotClobbered; }
static inline bool DFGInPlaceAbstractState_didClobber(const DFGInPlaceAbstractState *s) { return s->clobberState == DFG_ClobberedStructures; }
void DFGInPlaceAbstractState_init(DFGInPlaceAbstractState *s, DFGGraph *g), DFGInPlaceAbstractState_initializeCFA(DFGInPlaceAbstractState *s), DFGInPlaceAbstractState_beginBasicBlock(DFGInPlaceAbstractState *s, DFGBasicBlock *b);
/// Writes the values at the tail, gives them to the successors, and says whether one of these has to be looked at again.
bool DFGInPlaceAbstractState_endBasicBlock(DFGInPlaceAbstractState *s);
DFGAbstractValue *DFGInPlaceAbstractState_forNode(DFGInPlaceAbstractState *s, DFGNodeFlowProjection node);
/// One node: startExecuting, then its edges, then its effects. False if nothing goes on behind it. FTL and the generator call the steps by themselves.
bool DFGAbstractInterpreter_execute(DFGInPlaceAbstractState *s, uint32_t indexInBlock);
/// For the phases that fold: the edge is filtered and marked as proved, the effect of a call that a fold has taken away is noted, structures change in a known way.
DFGFiltrationResult DFGAbstractInterpreter_filterEdgeByUse(DFGInPlaceAbstractState *s, DFGEdge *e);
void DFGAbstractInterpreter_clobberWorld(DFGInPlaceAbstractState *s), DFGAbstractInterpreter_didFoldClobberWorld(DFGInPlaceAbstractState *s), DFGAbstractInterpreter_filterICStatus(DFGInPlaceAbstractState *s, DFGNode *node),
    DFGAbstractInterpreter_observeTransitions(DFGInPlaceAbstractState *s, uint32_t clobberLimit, const DFGTransition *list, uint32_t count);
void DFGAbstractInterpreter_startExecuting(DFGInPlaceAbstractState *s), DFGAbstractInterpreter_executeEdges(DFGInPlaceAbstractState *s, DFGNode *node), DFGAbstractInterpreter_executeKnownEdgeTypes(DFGInPlaceAbstractState *s, DFGNode *node);
bool DFGAbstractInterpreter_executeEffects(DFGInPlaceAbstractState *s, uint32_t clobberLimit, DFGNode *node);
bool DFGAbstractInterpreter_needsTypeCheck(DFGInPlaceAbstractState *s, DFGEdge e, SpeculatedType passes);

/// The functions of ArithUnary, in opInfo of the node: name and function of the C library, those that Math has too. JavaScriptCore: runtime/MathCommon.h (FOR_EACH_ARITH_UNARY_OP).
#define DFG_ARITH_UNARY_OPS(X) \
    X(Sin, sin) X(Sinh, sinh) X(Cos, cos) X(Cosh, cosh) X(Tan, tan) X(Tanh, tanh) X(ASin, asin) X(ASinh, asinh) X(ACos, acos) X(ACosh, acosh) X(ATan, atan) X(ATanh, atanh) \
    X(Log, log) X(Log10, log10) X(Log2, log2) X(Cbrt, cbrt) X(Exp, exp) X(Expm1, expm1) X(Log1p, log1p)
typedef enum DFGArithUnaryType {
#define DFG_ONE(name, function) ArithUnary_##name,
    DFG_ARITH_UNARY_OPS(DFG_ONE)
#undef DFG_ONE
} DFGArithUnaryType;
typedef double (*DFGArithUnaryFunction)(double);
DFGArithUnaryFunction DFG_arithUnaryFunction(DFGArithUnaryType type);
/// The answers of `typeof`: the text that lives as long as the runtime, its letters an atom. JavaScriptCore: runtime/TypeofType.h, SmallStrings. Body: 4.G10.
typedef enum TypeofType { TypeofType_Undefined, TypeofType_BigInt, TypeofType_Boolean, TypeofType_Number, TypeofType_String, TypeofType_Symbol, TypeofType_Object, TypeofType_Function } TypeofType;
JSString *VM_typeofString(VM *vm, TypeofType type);
/// concurrentJSMapHash of runtime/HashMapHelper.h: the number that operationMapHash gives for this key, on any thread. False if it can not be known there: a rope, or more than 10,240 letters. Bodies: 5.C8.
bool concurrentJSMapHash(JSValue key, uint32_t *hash), concurrentJSMapHashOfLetters(const StringImpl *letters, uint32_t *hash);

/// Pieces of memory, a tree: World has Stack, Heap and SideState under it, Heap all the others. One with a payload lies under the same without.
#define DFG_ABSTRACT_HEAPS(X) \
    X(InvalidAbstractHeap) X(World) X(Stack) X(Heap) X(Butterfly_publicLength) X(Butterfly_vectorLength) X(GetterSetter_getter) X(GetterSetter_setter) X(JSCell_cellState) \
    X(JSCell_indexingType) X(JSCell_structureID) X(JSCell_typeInfoFlags) X(JSObject_butterfly) X(JSPropertyNameEnumerator_cachedPropertyNames) X(RegExpObject_lastIndex) X(NamedProperties) \
    X(IndexedProperties) X(IndexedInt32Properties) X(IndexedDoubleProperties) X(IndexedContiguousProperties) X(IndexedArrayStorageProperties) X(DirectArgumentsProperties) X(ScopeProperties) \
    X(TypedArrayProperties) X(HeapObjectCount) X(RegExpState) X(MathDotRandomState) X(WallClock) X(JSDateFields) X(JSMapFields) X(JSSetFields) X(JSMapIteratorFields) X(JSSetIteratorFields) \
    X(JSWeakMapFields) X(JSWeakSetFields) X(JSInternalFields) X(InternalState) X(CatchLocals) X(Absolute) X(Watchpoint_fire) X(MiscFields) X(SideState)
typedef enum DFGAbstractHeapKind {
#define DFG_ONE(name) AbstractHeap_##name,
    DFG_ABSTRACT_HEAPS(DFG_ONE)
#undef DFG_ONE
    DFG_ABSTRACT_HEAP_COUNT
} DFGAbstractHeapKind;
typedef struct DFGAbstractHeap { uint8_t kind; bool isTop; int64_t payload; } DFGAbstractHeap;
bool DFGAbstractHeap_overlaps(DFGAbstractHeap a, DFGAbstractHeap b), DFGAbstractHeap_isStrictSubtypeOf(DFGAbstractHeap a, DFGAbstractHeap b);
typedef struct DFGClobberSet { HashMap map; } DFGClobberSet;
void DFGClobberSet_add(Arena *a, DFGClobberSet *s, DFGAbstractHeap h), DFGClobberSet_addAll(Arena *a, DFGClobberSet *s, const DFGClobberSet *other);
bool DFGClobberSet_overlaps(const DFGClobberSet *s, DFGAbstractHeap h);

#define DFG_LOCATIONS(X) \
    X(InvalidLocationKind) X(ArrayLengthLoc) X(VectorLengthLoc) X(ButterflyLoc) X(DataViewByteLengthLoc) X(DataViewByteLengthAsInt52Loc) X(CheckTypeInfoFlagsLoc) X(CheckPrivateBrandLoc) \
    X(OverridesHasInstanceLoc) X(ClosureVariableLoc) X(ClosureVariableDoubleLoc) X(DirectArgumentsLoc) X(GetterLoc) X(GlobalVariableLoc) X(GlobalVariableDoubleLoc) \
    X(EnumeratorNextUpdateIndexAndModeLoc) X(HasIndexedPropertyLoc) X(IndexedPropertyDoubleLoc) X(IndexedPropertyDoubleSaneChainLoc) X(IndexedPropertyDoubleOutOfBoundsSaneChainLoc) \
    X(IndexedPropertyDoubleOrOtherOutOfBoundsSaneChainLoc) X(IndexedPropertyInt32Loc) X(IndexedPropertyInt32OutOfBoundsSaneChainLoc) X(IndexedPropertyInt52Loc) \
    X(IndexedPropertyInt52OutOfBoundsSaneChainLoc) X(IndexedPropertyJSLoc) X(IndexedPropertyJSOutOfBoundsSaneChainLoc) X(IndexedPropertyStorageLoc) X(InvalidationPointLoc) X(IsCallableLoc) \
    X(IsConstructorLoc) X(ArrayIsArrayLoc) X(TypeOfIsObjectLoc) X(TypeOfIsFunctionLoc) X(NamedPropertyLoc) X(NamedPropertyDoubleLoc) X(RegExpObjectLastIndexLoc) X(SetterLoc) X(StructureLoc) \
    X(TypedArrayByteOffsetLoc) X(TypedArrayByteOffsetInt52Loc) X(TypedArrayLengthInt52Loc) X(PrototypeLoc) X(StackLoc) X(StackPayloadLoc) X(DateFieldLoc) X(MapIteratorNextLoc) X(MapIteratorKeyLoc) \
    X(MapIteratorValueLoc) X(MapStorageLoc) X(MapIterationNextLoc) X(MapIterationEntryLoc) X(MapIterationEntryKeyLoc) X(MapIterationEntryValueLoc) X(MapOrSetSizeLoc) X(GetRegExpFlagLoc) \
    X(MapEntryKeyLoc) X(MapEntryValueLoc) X(LoadMapValueLoc) X(WeakMapGetLoc) X(InternalFieldObjectLoc) X(InternalFieldObjectDoubleLoc)
typedef enum DFGLocationKind {
#define DFG_ONE(name) DFG_##name,
    DFG_LOCATIONS(DFG_ONE)
#undef DFG_ONE
} DFGLocationKind;
/// The value behind a def: a node, or a constant that is made only if somebody wants it.
typedef struct DFGLazyNode { DFGNode *node; const DFGFrozenValue *constant; DFGNodeType constantOp; } DFGLazyNode;
/// A place in memory as one node names it, and what is known to lie there: the key of the search for equal work. The index is a node or a constant that no node stands for, and a constant of another form (`constantOp`) is another place.
typedef struct DFGHeapLocation { uint8_t kind; DFGAbstractHeap heap; DFGNode *base; DFGLazyNode index; DFGNode *descriptor; void *extraState; } DFGHeapLocation;
typedef struct DFGPureValue { uint16_t op; DFGAdjacencyList children; uint64_t info; DFGGraph *graph; } DFGPureValue;

/// Clobberize takes four functions in C++. Each may be NULL here.
typedef struct DFGClobberizeVisitor {
    void *data;
    void (*read)(void *data, DFGAbstractHeap h);
    void (*write)(void *data, DFGAbstractHeap h);
    void (*defPure)(void *data, const DFGPureValue *v);
    void (*defLocation)(void *data, const DFGHeapLocation *at, const DFGLazyNode *v);
    void (*clobberTop)(void *data);
} DFGClobberizeVisitor;
void DFG_clobberize(DFGGraph *g, DFGNode *node, const DFGClobberizeVisitor *v);
/// Which operands of the frame a node reads and writes, in detail: PreciseLocalClobberize, for PutStackSinking and the exits.
typedef struct DFGLocalClobberizeVisitor { void *data; void (*read)(void *data, DFGOperand o), (*unconditionalWrite)(void *data, DFGOperand o), (*def)(void *data, DFGOperand o, DFGLazyNode v); } DFGLocalClobberizeVisitor;
void DFG_preciseLocalClobberize(DFGGraph *g, DFGNode *node, const DFGLocalClobberizeVisitor *v);
bool DFG_accessesOverlap(DFGGraph *g, DFGNode *node, DFGAbstractHeap h), DFG_writesOverlap(DFGGraph *g, DFGNode *node, DFGAbstractHeap h), DFG_clobbersHeap(DFGGraph *g, DFGNode *node);

typedef enum DFGExitMode { DFG_DoesNotExit, DFG_ExitsForExceptions, DFG_Exits } DFGExitMode;
DFGExitMode DFG_mayExit(DFGGraph *g, DFGNode *node);
/// Whether an exit behind this node may no longer go to its beginning.
bool DFG_clobbersExitState(DFGGraph *g, DFGNode *node);
/// Whether a collection may begin in it (heap.h, point 4). For StoreBarrierInsertion, and for the check of every allocation in test builds (validateDoesGC).
bool DFG_doesGC(DFGGraph *g, DFGNode *node);
/// Whether the node may run where its questions have not been asked, if `s` says what is known there. For LICM.
bool DFG_safeToExecute(DFGInPlaceAbstractState *s, DFGGraph *g, DFGNode *node, bool ignoreEmpty);

/// DFGGraphDesires.c. Graph::tryWatchArrayIteratorProtocol and tryWatchSetIteratorProtocol: true is ProtocolWatchResult::Proven, so to iterate over it runs no script. What to check if it is not proven is left to the phase.
bool DFGGraph_tryWatchArrayIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v), DFGGraph_tryWatchSetIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v);
/// tryEnsureAbsence and watchConditions in one: neither an object of this structure nor its prototypes have the name.
bool DFGGraph_tryWatchAbsence(DFGGraph *g, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid);
/// tryGetFoldableView: a constant view with a length whose fields can be written into the code, watched from then on. NULL if not. Ask only if the array mode is that of a typed array.
JSArrayBufferView *DFGGraph_tryGetFoldableView(DFGGraph *g, JSValue value);
#endif
