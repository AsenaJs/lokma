/// After dfg/DFGCloneHelper.cpp and the list FOR_EACH_NODE_CLONE_STATUS of DFGCloneHelper.h of JavaScriptCore (two-clause BSD). What of the list is ours and what theirs: borders/LICENSE-JavaScriptCore.md.
#include "DFGCloneHelper.h"

static const char phaseName[] = "clone helper";

typedef enum NodeCloneStatus {
    /// Its two words of opInfo are good for both.
    CommonClone,
    /// What opInfo points at is copied too, because a later phase writes into it.
    SpecialClone,
    /// A Phi: the block has copied it before its nodes.
    PreCloned,
    UnsupportedClone
} NodeCloneStatus;

#define DFG_COMMON_CLONES(X) \
    X(AllocatePropertyStorage) X(ArithAbs) X(ArithAdd) X(ArithBitAnd) X(ArithBitLShift) X(ArithBitNot) X(ArithBitOr) X(ArithBitRShift) X(ArithBitXor) X(ArithBitURShift) X(ArithCeil) X(ArithClz32) \
    X(ArithDiv) X(ArithF16Round) X(ArithFloor) X(ArithFRound) X(ArithIMul) X(ArithMax) X(ArithMin) X(ArithMod) X(ArithMul) X(ArithNegate) X(ArithPow) X(ArithRandom) X(ArithRound) X(ArithSign) X(ArithSqrt) \
    X(ArithSub) X(ArithTrunc) X(ArithUnary) X(ArrayIncludes) X(ArrayIndexOf) X(ArrayJoin) X(ArrayPop) X(ArrayPush) X(ArrayShift) X(ArrayUnshift) X(ArraySlice) X(ArrayConcatArray) X(ArrayConcatAppendOne) \
    X(ArraySplice) X(Arrayify) X(ArrayifyToStructure) X(AssertNotEmpty) X(BooleanToNumber) X(BottomValue) X(Call) X(CallCustomAccessorGetter) X(CallDirectEval) X(Check) X(CheckArray) X(CheckBadValue) \
    X(CheckIdent) X(CheckIsConstant) X(CheckNotEmpty) X(CheckStructure) X(CheckStructureOrEmpty) X(CheckVarargs) X(CompareBelow) X(CompareBelowEq) X(CompareEq) X(CompareEqPtr) X(CompareGreater) \
    X(CompareGreaterEq) X(CompareLess) X(CompareLessEq) X(CompareStrictEq) X(ConstantStoragePointer) X(Construct) X(CreateActivation) X(CreateDirectArguments) X(CreateRest) X(DataViewGetByteLength) \
    X(DataViewGetByteLengthAsInt52) X(DataViewGetFloat) X(DataViewGetInt) X(DataViewSet) X(DateGetTime) X(DateNow) X(DateSetTime) X(Dec) X(DeleteById) X(DirectCall) X(DirectConstruct) \
    X(DirectTailCallInlinedCaller) X(DoubleAsInt32) X(DoubleConstant) X(DoubleRep) X(EnumeratorGetByVal) X(EnumeratorHasOwnProperty) X(EnumeratorNextUpdateIndexAndMode) X(EnumeratorNextUpdatePropertyName) \
    X(EnumeratorPutByVal) X(ExitOK) X(ExtractFromTuple) X(FilterCallLinkStatus) X(FilterGetByStatus) X(FilterInByStatus) X(FilterPutByStatus) X(Flush) X(GetArrayLength) X(GetButterfly) X(GetById) \
    X(GetByIdFlush) X(GetByIdMegamorphic) X(GetByIdWithThis) X(GetByIdWithThisMegamorphic) X(GetByOffset) X(GetByVal) X(GetByValMegamorphic) X(GetByValWithThis) X(GetByValWithThisMegamorphic) \
    X(GetClosureVar) X(GetExecutable) X(GetGlobalLexicalVariable) X(GetGlobalVar) X(GetIndexedPropertyStorage) X(GetInternalField) X(GetLocal) X(GetPropertyEnumerator) X(GetPrototypeOf) \
    X(GetRegExpObjectLastIndex) X(GetScope) X(GetEvalScope) X(GetTypedArrayBuffer) X(GetUndetachedTypeArrayLength) X(GlobalIsNaN) X(HasOwnProperty) X(HasIndexedProperty) X(InById) X(InByVal) \
    X(InByValMegamorphic) X(Inc) X(InstanceOf) X(InstanceOfCustom) X(InstanceOfMegamorphic) X(Int52Constant) X(Int52Rep) X(InvalidationPoint) X(IsCellWithType) X(IsEmptyStorage) X(IsNumber) X(IsObject) \
    X(JSConstant) X(Jump) X(LoadMapValue) X(LogicalNot) X(LoopHint) X(MakeAtomString) X(MakeRope) X(MapGet) X(MapHash) X(MapIteratorKey) X(MapIteratorNext) X(MapIteratorValue) X(MapSet) X(MatchStructure) \
    X(MovHint) X(NewArray) X(NewArrayBuffer) X(NewArrayWithButterfly) X(NewArrayWithSize) X(NewArrayWithSpread) X(NewButterflyWithSize) X(NewFunction) X(NewInternalFieldObject) X(NewPromise) X(NewMap) \
    X(NewObject) X(NewProxyObject) X(NewRegExp) X(NewRegExpUntyped) X(NewSet) X(NewWeakMap) X(NewWeakSet) X(NormalizeMapKey) X(NumberToStringWithValidRadixConstant) X(NukeStructureAndSetButterfly) \
    X(ObjectAssign) X(ObjectKeys) X(ObjectToString) X(ParseInt) X(PhantomLocal) X(PurifyNaN) X(PutById) X(PutByIdFlush) X(PutByIdMegamorphic) X(PutByIdWithThis) X(PutByOffset) X(PutByVal) \
    X(PutByValDirectResolved) X(PutByValDirect) X(PutByValWithThis) X(PutClosureVar) X(PutGlobalVariable) X(PutInternalField) X(PutStructure) X(ReallocatePropertyStorage) X(RegExpTest) X(RegExpTestInline) \
    X(ResolveRope) X(SameValue) X(SetAdd) X(SetArgumentCountIncludingThis) X(SetArgumentDefinitely) X(SetArgumentMaybe) X(SetCallee) X(SetLocal) X(SkipScope) X(Spread) X(StringCharAt) X(StringCharCodeAt) \
    X(StringCodePointAt) X(StringFromCharCode) X(StringFromCodePoint) X(StringIndexOf) X(StringIteratorNext) X(StringIteratorNextWithUndefined) X(StringLastIndexOf) X(StringStartsWith) X(StringEndsWith) \
    X(StringLocaleCompare) X(StringReplace) X(StringReplaceString) X(StringSlice) X(StringSplit) X(StringMatch) X(StringSearch) X(StringSubstring) X(StringSubstr) X(StringTrim) X(StrCat) \
    X(TailCallInlinedCaller) X(ToLength) X(ToLowerCase) X(ToPrimitive) X(ToString) X(ToThis) X(TypeOf) X(TypeOfIsFunction) X(TypeOfIsObject) X(TypeOfIsUndefined) X(TypedArraySet) X(UInt32ToNumber) \
    X(ValueAdd) X(ValueBitAnd) X(ValueBitLShift) X(ValueBitOr) X(ValueBitRShift) X(ValueBitXor) X(ValueBitURShift) X(ValueNegate) X(ValueRep) X(ValueSub) X(ValueToInt32) X(ZombieHint)
#define DFG_SPECIAL_CLONES(X) \
    X(Branch) X(CallVarargs) X(CallVarargsWithSpread) X(ConstructVarargs) X(LoadVarargs) X(LoadVarargsWithSpread) X(MultiGetByOffset) X(MultiPutByOffset) X(Switch) X(TailCallForwardVarargsInlinedCaller) \
    X(TailCallVarargsInlinedCaller) X(VarargsLength) X(VarargsLengthWithSpread)
#define DFG_UNCLONEABLE_NODES(X) \
    X(LazyJSConstant) X(Identity) X(IdentityWithProfile) X(CreateThis) X(CreatePromise) X(CreateGenerator) X(CreateAsyncGenerator) X(GetCallee) X(GetArgumentCountIncludingThis) X(PutStack) X(KillStack) \
    X(GetStack) X(Phantom) X(Upsilon) X(ExtractOSREntryLocal) X(ExtractCatchLocal) X(ClearCatchLocals) X(CheckTierUpInLoop) X(CheckTierUpAndOSREnter) X(CheckTierUpAtReturn) X(ValueBitNot) X(FiatInt52) \
    X(ValueMul) X(ValueDiv) X(ValuePow) X(ValueMod) X(MultiGetByVal) X(GetMyArgumentByVal) X(GetMyArgumentByValOutOfBounds) X(ForwardVarargs) X(PutByValMegamorphic) X(MultiPutByVal) X(PutPrivateName) \
    X(PutPrivateNameById) X(CheckPrivateBrand) X(SetPrivateBrand) X(GetByIdDirect) X(GetByIdDirectFlush) X(PutByIdDirect) X(PutGetterById) X(PutSetterById) X(PutGetterSetterById) X(PutGetterByVal) \
    X(PutSetterByVal) X(DefineDataProperty) X(DefineAccessorProperty) X(ObjectDefineProperty) X(ObjectDefinePropertyFromFields) X(DeleteByVal) X(CheckArrayOrEmpty) X(GetPrivateName) X(GetPrivateNameById) \
    X(CheckDetached) X(GetGetter) X(GetSetter) X(GetGetterSetterByOffset) X(MultiDeleteByOffset) X(GetTypedArrayLengthAsInt52) X(GetVectorLength) X(GetTypedArrayByteOffset) \
    X(GetTypedArrayByteOffsetAsInt52) X(ResolveScope) X(ResolveScopeForHoistingFuncDeclInEval) X(GetGlobalObject) X(GetGlobalThis) X(GetDynamicVar) X(PutDynamicVar) X(NotifyWrite) \
    X(SetRegExpObjectLastIndex) X(RecordRegExpCachedResult) X(AssertInBounds) X(CheckInBounds) X(CheckInBoundsInt52) X(CheckTypeInfoFlags) X(CheckJSCast) X(CheckNotJSCast) X(ObjectCreate) \
    X(ObjectGetOwnPropertyNames) X(ObjectGetOwnPropertySymbols) X(ReflectOwnKeys) X(SymbolToString) X(AtomicsAdd) X(AtomicsAnd) X(AtomicsCompareExchange) X(AtomicsExchange) X(AtomicsIsLockFree) \
    X(AtomicsLoad) X(AtomicsOr) X(AtomicsStore) X(AtomicsSub) X(AtomicsXor) X(RegExpExec) X(RegExpExecNonGlobalOrSticky) X(RegExpExecSticky) X(RegExpMatchFast) X(RegExpMatchFastGlobal) X(RegExpSearch) \
    X(RegExpSplitFast) X(RegExpStringIteratorNext) X(GetRegExpFlag) X(StringReplaceAll) X(StringReplaceRegExp) X(StringAt) X(CallForwardVarargs) X(ConstructForwardVarargs) X(CallCustomAccessorSetter) \
    X(NewArrayWithSpecies) X(NewArrayWithSizeAndStructure) X(GetCellButterflySlot) X(PutCellButterflySlot) X(ArraySortCompact) X(ArraySortCommit) X(NewTypedArray) X(NewTypedArrayBuffer) X(NewSymbol) \
    X(NewStringObject) X(PhantomNewButterflyWithSize) X(PhantomNewArrayWithButterfly) X(MaterializeNewArrayWithButterfly) X(PhantomNewObject) X(PutHint) X(CheckStructureImmediate) X(MaterializeNewObject) \
    X(PhantomNewFunction) X(PhantomNewGeneratorFunction) X(PhantomNewAsyncFunction) X(PhantomNewAsyncGeneratorFunction) X(PhantomNewInternalFieldObject) X(MaterializeNewInternalFieldObject) \
    X(PhantomNewPromise) X(PhantomCreateActivation) X(MaterializeCreateActivation) X(PhantomNewRegExp) X(OverridesHasInstance) X(ArrayIsArray) X(IsEmpty) X(HasStructureWithFlags) X(IsUndefinedOrNull) \
    X(IsBoolean) X(NumberIsNaN) X(GlobalIsFinite) X(NumberIsFinite) X(NumberIsInteger) X(NumberIsSafeInteger) X(IsCallable) X(IsConstructor) X(ToBoolean) X(ToPropertyKey) X(ToPropertyKeyOrNumber) \
    X(ToNumber) X(ToNumeric) X(ToObject) X(ToIntegerOrInfinity) X(CallObjectConstructor) X(OpenAsyncFromSyncIterator) X(CallStringConstructor) X(CallNumberConstructor) X(NumberToStringWithRadix) \
    X(FunctionToString) X(FunctionBind) X(InByIdMegamorphic) X(HasPrivateName) X(HasPrivateBrand) X(SetFunctionName) X(EnqueueAsyncGeneratorDriver) X(PushWithScope) X(PhantomDirectArguments) \
    X(PhantomCreateRest) X(PhantomSpread) X(PhantomNewArrayWithSpread) X(PhantomNewArrayBuffer) X(CreateScopedArguments) X(CreateClonedArguments) X(PhantomClonedArguments) X(GetFromArguments) \
    X(PutToArguments) X(GetArgument) X(NewGeneratorFunction) X(NewAsyncGeneratorFunction) X(NewAsyncFunction) X(NewBoundFunction) X(EntrySwitch) X(Return) X(TailCall) X(DirectTailCall) X(TailCallVarargs) \
    X(TailCallForwardVarargs) X(Unreachable) X(Throw) X(ThrowStaticError) X(CountExecution) X(ForceOSRExit) X(CheckTraps) X(StoreBarrier) X(FencedStoreBarrier) X(EnumeratorInByVal) X(MapStorage) \
    X(MapStorageOrSentinel) X(MapIterationNext) X(MapIterationEntry) X(MapIterationEntryKey) X(MapIterationEntryValue) X(MapOrSetSize) X(MapOrSetDelete) X(WeakMapGet) X(WeakSetAdd) X(WeakMapSet) \
    X(ExtractValueFromWeakMapGet) X(StringValueOf) X(ToUpperCase) X(InitializeEntrypointArguments) X(FilterDeleteByStatus) X(FilterCheckPrivateBrandStatus) X(FilterSetPrivateBrandStatus) X(DateGetStorage) \
    X(DateGetInt32OrNaN) X(DateGetMilliseconds) X(ResolvePromiseFirstResolving) X(RejectPromiseFirstResolving) X(FulfillPromiseFirstResolving) X(NewResolvedPromise) X(NewRejectedPromise) X(PromiseResolve) \
    X(PromiseReject) X(PromiseThen) X(PerformPromiseThen) X(PerformPromiseThenOneHandler)

/// Without `default:`, so a new kind of node does not compile until somebody has said whether it may be copied.
static NodeCloneStatus nodeCloneStatusFor(DFGNodeType op)
{
#define DFG_ONE(name) case DFG_##name:
    switch (op) {
    DFG_COMMON_CLONES(DFG_ONE)
        return CommonClone;
    DFG_SPECIAL_CLONES(DFG_ONE)
        return SpecialClone;
    case DFG_Phi:
        return PreCloned;
    DFG_UNCLONEABLE_NODES(DFG_ONE)
    case DFG_NODE_TYPE_COUNT:
        return UnsupportedClone;
    }
#undef DFG_ONE
    return UnsupportedClone;
}

bool DFGCloneHelper_isNodeCloneable(DFGGraph *g, HashSet *cloneableCache, DFGNode *node)
{
    if (HashSet_contains(cloneableCache, (uint64_t)(uintptr_t)node))
        return true;
    const NodeCloneStatus status = nodeCloneStatusFor((DFGNodeType)node->op);
    if (status == UnsupportedClone)
        return false;
    if (status != PreCloned) {
        DFG_DO_TO_CHILDREN(g, node, edge) {
            if (!DFGCloneHelper_isNodeCloneable(g, cloneableCache, DFGEdge_node(*edge)))
                return false;
        }
    }
    HashSet_add(g->arena, cloneableCache, (uint64_t)(uintptr_t)node);
    return true;
}

static DFGNode *cloneNode(DFGCloneHelper *h, DFGBasicBlock *into, DFGNode *node);

/// Whether an edge is proved or the last one is worked out anew.
static DFGEdge cloneEdge(DFGCloneHelper *h, DFGBasicBlock *into, DFGEdge edge)
{
    return edge.word ? DFGEdge_make(cloneNode(h, into, DFGEdge_node(edge)), DFGEdge_useKind(edge)) : DFG_NO_EDGE;
}

static void cloneEdges(DFGCloneHelper *h, DFGBasicBlock *into, const DFGNode *node, DFGNode *clone)
{
    DFGGraph *g = h->graph;
    if (!DFGNode_hasVarArgs(node)) {
        for (uint32_t i = 0; i < 3; i++)
            clone->children.child[i] = cloneEdge(h, into, node->children.child[i]);
        return;
    }
    const uint32_t firstChild = g->varArgChildren.size;
    for (uint32_t i = 0; i < node->children.list.count; i++)
        Vector_append(g->arena, &g->varArgChildren, cloneEdge(h, into, *DFGGraph_varArgChild(g, node, i)));
    clone->children.list.first = firstChild;
}

static void *copyOf(Arena *arena, const void *data, size_t size) { return memcpy(Arena_allocate(arena, size), data, size); }
#define COPY_LIST(arena, list) ((list)->data = copyOf((arena), (list)->data, (list)->size * sizeof *(list)->data), (list)->capacity = (list)->size)
static void copyStructureSet(Arena *arena, StructureSet *set)
{
    if (set->size)
        set->list = copyOf(arena, set->list, set->size * sizeof *set->list);
    set->capacity = set->size;
}

/// The copy that the node gets of what its opInfo points at. The lists in it are copied too: in JavaScriptCore they are Vectors, which copy themselves.
static void *copySpecialData(DFGGraph *g, const DFGNode *node)
{
    const void *data = (const void *)(uintptr_t)node->opInfo;
    switch ((uint32_t)node->op) {
    case DFG_Branch:
        return copyOf(g->arena, data, sizeof(DFGBranchData));
    case DFG_Switch: {
        DFGSwitchData *copy = copyOf(g->arena, data, sizeof *copy);
        if (copy->cases.size)
            COPY_LIST(g->arena, &copy->cases);
        return copy;
    }
    case DFG_MultiGetByOffset: {
        DFGMultiGetByOffsetData *copy = copyOf(g->arena, data, sizeof *copy);
        if (copy->cases.size)
            COPY_LIST(g->arena, &copy->cases);
        Vector_for(&copy->cases, i)
            copyStructureSet(g->arena, &copy->cases.data[i].set);
        return copy;
    }
    case DFG_MultiPutByOffset: {
        DFGMultiPutByOffsetData *copy = copyOf(g->arena, data, sizeof *copy);
        if (copy->cases.size)
            COPY_LIST(g->arena, &copy->cases);
        Vector_for(&copy->cases, i)
            copyStructureSet(g->arena, &copy->cases.data[i].oldStructures);
        return copy;
    }
    case DFG_CallVarargs:
    case DFG_CallVarargsWithSpread:
    case DFG_ConstructVarargs:
    case DFG_TailCallVarargsInlinedCaller:
    case DFG_TailCallForwardVarargsInlinedCaller:
        return copyOf(g->arena, data, sizeof(DFGCallVarargsData));
    case DFG_LoadVarargs:
    case DFG_VarargsLength:
    case DFG_LoadVarargsWithSpread:
    case DFG_VarargsLengthWithSpread:
        return copyOf(g->arena, data, sizeof(DFGLoadVarargsData));
    }
    DFGPhase_crash(phaseName, node, "nobody knows what its opInfo points at");
}

static DFGNode *cloneNode(DFGCloneHelper *h, DFGBasicBlock *into, DFGNode *node)
{
    const uint64_t *known = HashMap_find(&h->nodeClones, (uint64_t)(uintptr_t)node);
    if (known)
        return (DFGNode *)(uintptr_t)*known;
    const NodeCloneStatus status = nodeCloneStatusFor((DFGNodeType)node->op);
    if (status == PreCloned || status == UnsupportedClone)
        DFGPhase_crash(phaseName, node, "it cannot be copied");
    DFGNode *clone = DFGBasicBlock_cloneAndAppend(h->graph, into, node);
    if (status == SpecialClone)
        clone->opInfo = (uint64_t)(uintptr_t)copySpecialData(h->graph, node);
    cloneEdges(h, into, node, clone);
    HashMap_add(h->graph->arena, &h->nodeClones, (uint64_t)(uintptr_t)node, (uint64_t)(uintptr_t)clone, NULL);
    return clone;
}

static void cloneVariables(const DFGCloneHelper *h, DFGNode **to, DFGNode *const *from)
{
    for (uint32_t i = DFGOperandCounts_numberOfOperands(h->graph->operands); i--;) {
        if (!from[i])
            continue;
        const uint64_t *clone = HashMap_find(&h->nodeClones, (uint64_t)(uintptr_t)from[i]);
        DFGPhase_require(clone, phaseName, "a variable at the head or tail of a block is not in it");
        to[i] = (DFGNode *)(uintptr_t)*clone;
    }
}

DFGBasicBlock *DFGCloneHelper_cloneBlock(DFGCloneHelper *h, DFGBasicBlock *block, DFGCustomizeSuccessors customizeSuccessors, void *data)
{
    DFGGraph *g = h->graph;
    const uint64_t *known = HashMap_find(&h->blockClones, (uint64_t)(uintptr_t)block);
    if (known)
        return (DFGBasicBlock *)(uintptr_t)*known;
    DFGBasicBlock *clone = DFGBlockInsertionSet_insertBefore(&h->blockInsertionSet, g->blocks.size, block->executionCount);
    clone->cfaHasVisited = false;
    clone->cfaDidFinish = false;
    HashMap_add(g->arena, &h->blockClones, (uint64_t)(uintptr_t)block, (uint64_t)(uintptr_t)clone, NULL);
    Vector_for(&block->phis, i) {
        const DFGNode *phi = block->phis.data[i];
        DFGNode *phiClone = DFGGraph_addNode(g, (DFGNodeType)phi->op, phi->origin, (uint64_t)(uintptr_t)DFGNode_variableAccessData(phi), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        phiClone->prediction |= phi->prediction;
        HashMap_add(g->arena, &h->nodeClones, (uint64_t)(uintptr_t)phi, (uint64_t)(uintptr_t)phiClone, NULL);
        Vector_append(g->arena, &clone->phis, phiClone);
    }
    Vector_for(&block->nodes, i)
        cloneNode(h, clone, block->nodes.data[i]);
    cloneVariables(h, clone->variablesAtTail, block->variablesAtTail);
    cloneVariables(h, clone->variablesAtHead, block->variablesAtHead);
    if (!customizeSuccessors(data, block, clone)) {
        for (uint32_t i = 0; i < DFGBasicBlock_numSuccessors(clone); i++) {
            DFGBasicBlock *copied = DFGCloneHelper_cloneBlock(h, *DFGBasicBlock_successor(block, i), customizeSuccessors, data);
            *DFGBasicBlock_successor(clone, i) = copied;
        }
    }
    clone->isExcludedFromFTLCodeSizeEstimation = true;
    return clone;
}

DFGBasicBlock *DFGCloneHelper_blockClone(const DFGCloneHelper *h, const DFGBasicBlock *block)
{
    const uint64_t *found = HashMap_find(&h->blockClones, (uint64_t)(uintptr_t)block);
    DFGPhase_require(found, phaseName, "a block was not copied");
    return (DFGBasicBlock *)(uintptr_t)*found;
}

void DFGCloneHelper_clear(DFGCloneHelper *h)
{
    h->blockClones = (HashMap){ 0 };
    h->nodeClones = (HashMap){ 0 };
}

void DFGCloneHelper_finalize(DFGCloneHelper *h)
{
    if (!DFGBlockInsertionSet_execute(&h->blockInsertionSet)) {
        DFGGraph_invalidateCFG(h->graph);
        DFGGraph_dethread(h->graph);
    }
    DFGGraph_resetReachability(h->graph);
    DFGGraph_killUnreachableBlocks(h->graph);
}
