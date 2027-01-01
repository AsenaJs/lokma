/// Fixup of the kinds that reach the elements of lists, texts and typed arrays. JavaScriptCore: dfg/DFGFixupPhase.cpp (two-clause BSD).
#include "DFGFixup.h"

static bool neverNeedsStorage(DFGArrayMode mode)
{
    (void)mode;
    return false;
}
static void storageIfNeeded(Fixup *f, DFGEdge base, DFGEdge index, DFGEdge *storage) { Fixup_blessArrayOperation(f, base, index, storage, DFGArrayMode_canCSEStorage); }
static void makeGeneric(DFGNode *node) { DFGNode_setArrayMode(node, DFGArrayMode_make(Array_Generic, Array_NonArray, Array_InBounds, Array_AsIs, DFGNode_arrayMode(node).action)); }
static void makeOutOfBounds(DFGNode *node) { DFGNode_setArrayMode(node, DFGArrayMode_withSpeculation(DFGNode_arrayMode(node), Array_OutOfBounds)); }
static void makeGenericIfNobodyWritesIt(DFGNode *node)
{
    DFGArrayType type = DFGNode_arrayMode(node).type;
    if (type == Array_BigInt64Array || type == Array_BigUint64Array || (type == Array_Float16Array && !MacroAssembler_supportsFloat16()))
        makeGeneric(node);
}
static void truncateIndex(Fixup *f, DFGNode *node, DFGEdge *index)
{
    SpeculatedType type = nodeOf(index)->prediction;
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (isInt32Speculation(type) || !isFullNumberSpeculation(type) || !DFGArrayMode_isSpecific(mode) || !DFGArrayMode_isInBounds(mode) || mode.mayBeLargeTypedArray || DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_Overflow))
        return;
    *index = DFGEdge_withNode(*index, Fixup_insert(f, SpecInt32Only, DFG_DoubleAsInt32, ArithMode_CheckOverflow, DFGEdge_make(nodeOf(index), DoubleRepUse)));
}
static void fixName(Fixup *f, DFGEdge *name)
{
    if (!FIX_IF(String, String, name) && !FIX_IF(Symbol, Symbol, name))
        FIX(Untyped, name);
}
static ArrayModes observedArrayModes(Fixup *f, const DFGNode *node)
{
    ArrayProfile *profile = CodeBlock_getArrayProfile(DFGGraph_baselineCodeBlockFor(f->graph, node->origin.semantic.inlineCallFrame), node->origin.semantic.bytecodeIndex);
    return profile ? profile->observedArrayModes : 0;
}
static DFGMultiByValData *multiByValData(Fixup *f, ArrayModes modes, ArrayModes observed, DFGArrayMode mode)
{
    DFGMultiByValData *data = Arena_allocate(f->graph->arena, sizeof *data);
    *data = (DFGMultiByValData){ modes, observed, mode };
    return data;
}

static void fixupGenericGet(Fixup *f, DFGNode *node)
{
    DFGEdge *base = VAR(0), *index = VAR(1);
    if (node->op == DFG_GetByValMegamorphic) {
        FIX(Cell, base);
        fixName(f, index);
        return;
    }
    if (!SAW(Object, base))
        return;
    if (SAW(String, index) || SAW(Symbol, index)) {
        FIX(Object, base);
        fixName(f, index);
        return;
    }
    if (node->op != DFG_GetByVal || !Fixup_shouldSpeculateInt32Index(f, node, *index))
        return;
    if (DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_OutOfBounds))
        makeOutOfBounds(node);
    ArrayModes observed = observedArrayModes(f, node), modes = observed;
    DFGNodeFlags result = 0;
    if (!Fixup_refineArrayModesForMultiGetByVal(f, node, &modes, &result))
        return;
    FIX(Cell, base);
    FIX(Int32, index);
    DFGNode_convertToMultiGetByVal(node, multiByValData(f, modes, observed, DFGNode_arrayMode(node)));
    if (result != NodeResultJS)
        DFGNode_setResult(node, result);
}
void Fixup_fixupGetByVal(Fixup *f, DFGNode *node)
{
    const DFGNodeType op = (DFGNodeType)node->op;
    if (op == DFG_EnumeratorGetByVal) {
        FIX(KnownInt32, VAR(3));
        FIX(KnownInt32, VAR(4));
        FIX(KnownCell, VAR(5));
    }
    if (!node->prediction)
        node->prediction = SpecBytecodeTop;
    truncateIndex(f, node, VAR(1));
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(VAR(0))->prediction, nodeOf(VAR(1))->prediction, SpecNone));
    makeGenericIfNobodyWritesIt(node);
    if (op == DFG_GetByValMegamorphic || (op == DFG_EnumeratorGetByVal && DFGNode_arrayMode(node).type == Array_ForceExit))
        DFGNode_setArrayMode(node, DFGArrayMode_withType(DFGNode_arrayMode(node), Array_Generic));
    storageIfNeeded(f, *VAR(0), *VAR(1), VAR(DFGNode_arrayMode(node).type == Array_String ? 0 : 2));
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type == Array_Contiguous || mode.type == Array_Double || mode.type == Array_Int32)
        Fixup_setJSArraySaneChainIfPossible(f, node);
    else if (mode.type == Array_String && ((node->prediction & ~SpecString) || DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_OutOfBounds)))
        makeOutOfBounds(node);
    mode = DFGNode_arrayMode(node);
    switch ((DFGArrayType)mode.type) {
    case Array_SelectUsingPredictions: case Array_Unprofiled:
        DFG_crash(f->graph, node, "an array mode that nobody has refined");
    case Array_Generic:
        fixupGenericGet(f, node);
        break;
    case Array_ForceExit:
        break;
    case Array_String:
        FIX(KnownString, VAR(0));
        FIX(Int32, VAR(1));
        break;
    case Array_SelectUsingArguments: case Array_Undecided: case Array_Int32: case Array_Double: case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage: case Array_DirectArguments:
    case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        FIX(KnownCell, VAR(0));
        FIX(Int32, VAR(1));
        break;
    }
    if (op != DFG_GetByVal)
        return;
    if (mode.type == Array_Double) {
        if (!DFGArrayMode_isOutOfBounds(mode) || (DFGArrayMode_isOutOfBoundsSaneChain(mode) && !(node->flags & NodeBytecodeUsesAsOther)))
            DFGNode_setResult(node, NodeResultDouble);
    } else if (mode.type == Array_Float16Array || mode.type == Array_Float32Array || mode.type == Array_Float64Array) {
        if (!DFGArrayMode_isOutOfBounds(mode))
            DFGNode_setResult(node, NodeResultDouble);
    } else if (mode.type == Array_Uint32Array && !DFGNode_shouldSpeculateInt32(node) && !DFGArrayMode_isOutOfBounds(mode))
        DFGNode_setResult(node, DFGNode_shouldSpeculateInt52(node) ? NodeResultInt52 : NodeResultDouble);
}

static void fixupGenericPut(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    DFGEdge *base = VAR(0), *index = VAR(1), *value = VAR(2);
    if (!SAW(Cell, base) && (!SAW(CellOrOther, base) || DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType)))
        return;
    if (SAW(String, index) || SAW(Symbol, index)) {
        FIX(Cell, base);
        fixName(f, index);
        return;
    }
    if (node->op == DFG_PutByVal && Fixup_shouldSpeculateInt32Index(f, node, *index) && SAW(Int32, value)) {
        ArrayModes modes = observedArrayModes(f, node);
        if (Fixup_refineArrayModesForMultiPutByVal(modes)) {
            if (DFGGraph_nodeHasExitSite(g, node, ExitKind_OutOfBounds))
                makeOutOfBounds(node);
            FIX(Cell, base);
            FIX(Int32, index);
            FIX(Int32, value);
            DFGNode_convertToMultiPutByVal(node, multiByValData(f, modes, 0, DFGArrayMode_modeForPut(DFGNode_arrayMode(node))));
            return;
        }
    }
    if (!HashMap_find(&g->slowPutByVal, (uintptr_t)node))
        FIX(Cell, base);
}
void Fixup_fixupPutByVal(Fixup *f, DFGNode *node)
{
    DFGEdge *base = VAR(0), *index = VAR(1), *value = VAR(2);
    truncateIndex(f, node, index);
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(base)->prediction, nodeOf(index)->prediction, nodeOf(value)->prediction));
    makeGenericIfNobodyWritesIt(node);
    storageIfNeeded(f, *base, *index, VAR(3));
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (node->op != DFG_PutByValDirectResolved && (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous) && DFGArrayMode_isEffectfulOutOfBounds(mode)
        && DFGArrayMode_isJSArrayWithOriginalStructure(mode) && Fixup_watchSaneChain(f, node))
        DFGNode_setArrayMode(node, DFGArrayMode_withSpeculation(mode, Array_OutOfBoundsSaneChain));
    const DFGArrayType type = DFGArrayMode_modeForPut(DFGNode_arrayMode(node)).type;
    if (type == Array_ForceExit || type == Array_Generic) {
        fixupGenericPut(f, node);
        return;
    }
    if (type == Array_SelectUsingPredictions || type == Array_SelectUsingArguments || type == Array_Unprofiled || type == Array_Undecided)
        DFG_crash(f->graph, node, "an array mode that no store has");
    FIX(KnownCell, base);
    FIX(Int32, index);
    switch (type) {
    case Array_Int32:
        FIX(Int32, value);
        break;
    case Array_Double:
        FIX(DoubleRepReal, value);
        break;
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
        if (hasInt52Result(nodeOf(value)))
            FIX(Int52Rep, value);
        else if (SAW(Int32, value))
            Fixup_fixIntOrBooleanEdge(f, value);
        else if (!FIX_IF(Int52, Int52Rep, value))
            Fixup_fixDoubleOrBooleanEdge(f, value);
        break;
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        Fixup_fixDoubleOrBooleanEdge(f, value);
        break;
    case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage:
        Fixup_speculateForBarrier(f, *value);
        break;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_DirectArguments:
    case Array_ScopedArguments: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        break;
    }
}

void Fixup_fixupAtomics(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    const uint32_t extra = node->op == DFG_AtomicsLoad ? 0 : node->op == DFG_AtomicsCompareExchange ? 2 : 1;
    uint32_t count;
    DFGEdge *child = DFGGraph_children(g, node, &count);
    for (uint32_t i = extra; i--;) {
        const DFGEdge *e = &child[2 + i];
        if (!SAW(Int32, e) && !SAW(Int52, e) && !(SAW(NumberOrBoolean, e) && DFG_isFTL(g))) {
            makeGeneric(node);
            return;
        }
    }
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), g, node, nodeOf(&child[0])->prediction, nodeOf(&child[1])->prediction, SpecNone));
    const DFGArrayType type = DFGNode_arrayMode(node).type;
    if (type != Array_Int8Array && type != Array_Uint8Array && type != Array_Int16Array && type != Array_Uint16Array && type != Array_Int32Array && type != Array_Uint32Array) {
        makeGeneric(node);
        return;
    }
    for (uint32_t i = extra; i--;) {
        DFGEdge *e = &child[2 + i];
        if (SAW(Int32, e))
            Fixup_fixIntOrBooleanEdge(f, e);
        else if (!FIX_IF(Int52, Int52Rep, e))
            Fixup_fixDoubleOrBooleanEdge(f, e);
    }
    storageIfNeeded(f, child[0], child[1], &child[2 + extra]);
    FIX(Cell, &child[0]);
    FIX(Int32, &child[1]);
    if (node->op == DFG_AtomicsStore) {
        DFGUseKind use = DFGEdge_useKind(child[2]);
        if (use == Int52RepUse || use == DoubleRepUse)
            DFGNode_setResult(node, use == Int52RepUse ? NodeResultInt52 : NodeResultDouble);
        else if (use != Int32Use)
            DFG_crash(g, node, "Bad use kind");
    } else if (type == Array_Uint32Array)
        DFGNode_setResult(node, DFGNode_shouldSpeculateInt52(node) ? NodeResultInt52 : NodeResultDouble);
}

void Fixup_fixupArrayPushOrUnshift(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    DFGEdge *storage = VAR(0), *array = VAR(1);
    const uint32_t end = (uint32_t)node->children.list.count;
    const SpeculatedType base = nodeOf(array)->prediction & SpecCell;
    for (uint32_t i = 2; i < end; i++)
        DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), g, node, base, SpecInt32Only, nodeOf(VAR(i))->prediction));
    if (end == 2)
        DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), g, node, base, SpecInt32Only, SpecNone));
    storageIfNeeded(f, *array, DFG_NO_EDGE, storage);
    FIX(KnownCell, array);
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (end == 2 && DFGArrayMode_supportsSelfLength(mode)) {
        if (!DFG_arrayModeImpliesWritableLength(mode.type))
            Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
        const DFGAdjacencyList children = { .child = { *array, *storage, DFG_NO_EDGE } };
        DFGNode_setOpAndDefaultFlags(node, DFG_GetArrayLength);
        node->children = children;
        FIX(KnownCell, edge1(node));
        return;
    }
    for (uint32_t i = 2; i < end; i++) {
        if (mode.type == Array_Int32)
            FIX(Int32, VAR(i));
        else if (mode.type == Array_Double)
            FIX(DoubleRepReal, VAR(i));
        else if (mode.type == Array_Contiguous || mode.type == Array_ArrayStorage || mode.type == Array_SlowPutArrayStorage || mode.type == Array_ForceExit)
            Fixup_speculateForBarrier(f, *VAR(i));
    }
}
void Fixup_fixupArrayConcatAppendOne(Fixup *f, DFGNode *node)
{
    FIX(KnownCell, edge1(node));
    if (!isArraySpeculation(nodeOf(edge2(node))->prediction))
        return;
    static const uint8_t types[] = { IsArray | UndecidedShape, IsArray | Int32Shape, IsArray | ContiguousShape, IsArray | DoubleShape, IsArray | Int32Shape | CopyOnWrite, IsArray | ContiguousShape | CopyOnWrite,
        IsArray | DoubleShape | CopyOnWrite };
    enum { COUNT = sizeof types / sizeof *types };
    Structure *structures[COUNT];
    for (uint32_t i = 0; i < COUNT; i++)
        structures[i] = JSGlobalObject_originalArrayStructureForIndexingType(DFG_globalObjectFor(f->graph, node), types[i]);
    Fixup_insert(f, SpecNone, DFG_CheckStructure, (uintptr_t)Fixup_structureSet(f, structures, COUNT), DFGEdge_make(nodeOf(edge2(node)), CellUse));
    DFGNode_setOpAndDefaultFlags(node, DFG_ArrayConcatArray);
    FIX(KnownCell, edge2(node));
}
static void neverFound(Fixup *f, DFGNode *node, DFGEdge *sought, DFGUseKind use)
{
    DFGNode *value = nodeOf(sought);
    Fixup_fixEdge(f, use, sought);
    DFGInsertionSet_insertCheckOfNode(&f->insertions, f->indexInBlock, node);
    Fixup_convertToConstant(f, node, node->op == DFG_ArrayIncludes ? ValueFalse : JSValue_fromInt32(-1));
    Fixup_observeUseKindOnNode(f, value, use);
}
void Fixup_fixupArrayIndexOfOrArrayIncludes(Fixup *f, DFGNode *node)
{
    const bool hasStart = node->children.list.count == 4;
    DFGEdge *array = VAR(0), *sought = VAR(1), *storage = VAR(hasStart ? 3 : 2);
    storageIfNeeded(f, *array, DFG_NO_EDGE, storage);
    assert(storage->word);
    FIX(KnownCell, array);
    if (hasStart)
        FIX(Int32, VAR(2));
    const DFGArrayType type = DFGNode_arrayMode(node).type;
    if (type == Array_Double || type == Array_Int32) {
        if (SAW(Cell, sought))
            neverFound(f, node, sought, CellUse);
        else if (SAW(Other, sought) && node->op == DFG_ArrayIndexOf)
            neverFound(f, node, sought, OtherUse);
        else if (SAW(Boolean, sought))
            neverFound(f, node, sought, BooleanUse);
        else if (type == Array_Double)
            (void)FIX_IF(Number, DoubleRep, sought);
        else
            (void)FIX_IF(Int32, Int32, sought);
    } else if (type == Array_Contiguous)
        (void)(FIX_IF(String, String, sought) || FIX_IF(Symbol, Symbol, sought) || FIX_IF(Other, Other, sought) || FIX_IF(Object, Object, sought));
    else
        DFG_crash(f->graph, node, "no search in a list of this mode");
}

void Fixup_fixupNewArray(Fixup *f, DFGNode *node)
{
    const uint32_t count = (uint32_t)node->children.list.count;
    WATCHING(f, node, havingABadTimeWatchpointSet);
    for (uint32_t i = count; i--;)
        node->opInfo = leastUpperBoundOfIndexingTypeAndTypeForSpeculation(DFGNode_indexingType(node), nodeOf(VAR(i))->prediction);
    const uint8_t shape = DFGNode_indexingType(node) & IndexingShapeMask;
    if (shape == NoIndexingShape)
        DFG_crash(f->graph, node, "a list without a shape");
    if (shape == UndecidedShape && count)
        Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
    for (uint32_t i = 0; i < count; i++) {
        if (shape == Int32Shape)
            FIX(Int32, VAR(i));
        else if (shape == DoubleShape)
            FIX(DoubleRepReal, VAR(i));
    }
}
void Fixup_fixupNewArrayWithSpecies(Fixup *f, DFGNode *node)
{
    DFGEdge unused = DFG_NO_EDGE;
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(edge2(node))->prediction, SpecInt32Only, SpecNone));
    Fixup_blessArrayOperation(f, *edge2(node), DFG_NO_EDGE, &unused, neverNeedsStorage);
    if (!FIX_IF(Int32, Int32, edge1(node)) || !DFGArrayMode_isJSArrayWithOriginalStructure(DFGNode_arrayMode(node)))
        return;
    if (WATCHING(f, node, arraySpeciesWatchpointSet) && Fixup_watchSaneChain(f, node)) {
        DFGNode_convertToNewArrayWithSize(node);
        WATCHING(f, node, havingABadTimeWatchpointSet);
    }
}
void Fixup_fixupLength(Fixup *f, DFGNode *node, DFGStorageCheck storageCheck)
{
    DFGArrayMode mode = DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(edge1(node))->prediction, SpecInt32Only, SpecNone);
    if (mode.type == Array_Generic)
        mode = DFGArrayMode_withType(mode, Array_ForceExit);
    if (mode.type != Array_ForceExit && !(node->op == DFG_GetArrayLength ? DFGArrayMode_isSpecific(mode) : DFGArrayMode_isSomeTypedArrayView(mode)))
        DFG_crash(f->graph, node, "no length in a value of this mode");
    DFGNode_setArrayMode(node, mode);
    DFGEdge unused = DFG_NO_EDGE;
    Fixup_blessArrayOperation(f, *edge1(node), DFG_NO_EDGE, storageCheck ? edge2(node) : &unused, storageCheck ? storageCheck : neverNeedsStorage);
    FIX(KnownCell, edge1(node));
}
void Fixup_fixupHasIndexedProperty(Fixup *f, DFGNode *node)
{
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(VAR(0))->prediction, nodeOf(VAR(1))->prediction, SpecNone));
    storageIfNeeded(f, *VAR(0), *VAR(1), VAR(2));
    FIX(Cell, VAR(0));
    FIX(Int32, VAR(1));
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (DFGArrayMode_isJSArrayWithOriginalStructure(mode) && mode.speculation == Array_InBounds)
        Fixup_setSaneChainIfPossible(f, node, Array_InBoundsSaneChain);
}
void Fixup_fixupEnumeratorNextUpdateIndexAndMode(Fixup *f, DFGNode *node)
{
    DFGEdge *base = VAR(0), *index = VAR(1);
    const uint32_t metadata = (uint32_t)node->opInfo2;
    if (metadata == JSPropertyNameEnumerator_IndexedMode) {
        DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), f->graph, node, nodeOf(base)->prediction, nodeOf(index)->prediction, SpecNone));
        FIX(Cell, base);
        storageIfNeeded(f, *base, *index, VAR(DFGNode_storageChildIndex(node)));
        DFGArrayMode mode = DFGNode_arrayMode(node);
        if (DFGArrayMode_isJSArrayWithOriginalStructure(mode) && DFGArrayMode_benefitsFromOriginalArray(mode))
            Fixup_setSaneChainIfPossible(f, node, mode.speculation == Array_InBounds ? Array_InBoundsSaneChain : Array_OutOfBoundsSaneChain);
    }
    if (metadata == JSPropertyNameEnumerator_OwnStructureMode && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadCache))
        FIX(Cell, base);
    FIX(KnownInt32, index);
    FIX(KnownInt32, VAR(2));
    FIX(KnownCell, VAR(3));
}
