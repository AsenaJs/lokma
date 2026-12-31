/// Lists in the lowering from the graph of the DFG to B3. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "FTLLowerArrays.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

typedef FTLLowerDFGToB3 L;
#define LOW(name) FTLLowerDFGToB3_low##name
#define SET(name) FTLLowerDFGToB3_set##name
#define OUT(name) FTLOutput_##name
#define AT(name) (&l->heaps->name)
#define EXIT_IF(kind, condition) FTLLowerDFGToB3_speculate(l, ExitKind_##kind, FTL_NO_VALUE, NULL, condition)

enum { MIN_SPARSE_ARRAY_INDEX = 100000, invalidScopeOffset = -1 };

#define NOT_THERE(name) \
    __attribute__((weak)) void FTLLowerDFGToB3_##name(L *l, DFGNode *node) { (void)node, FTLLowerDFGToB3_notThere(l, "no part has written FTLLowerDFGToB3_" #name " yet"); }
NOT_THERE(getByValOfString)
NOT_THERE(getArrayLengthOfString)
NOT_THERE(getByValOfView)
NOT_THERE(putByValOfView)
NOT_THERE(getArrayLengthOfView)
NOT_THERE(getByValWithCache)
NOT_THERE(putByValWithCache)
#undef NOT_THERE
#define NOT_THERE(name) \
    __attribute__((weak)) LValue FTLLowerDFGToB3_##name(L *l, DFGNode *node) { (void)node, FTLLowerDFGToB3_notThere(l, "no part has written FTLLowerDFGToB3_" #name " yet"); __builtin_unreachable(); }
NOT_THERE(boxedElementOfView)
NOT_THERE(stringCharAt)
__attribute__((weak)) LValue FTLLowerDFGToB3_lengthOfView(L *l, LValue base, bool acceptResizable, uint8_t type, DFGEdge edge) { (void)base, (void)acceptResizable, (void)type, (void)edge, FTLLowerDFGToB3_notThere(l, "lengthOfView, the lowering of views"); __builtin_unreachable(); }
__attribute__((weak)) LValue FTLLowerDFGToB3_loadFromView(L *l, LValue storage, LValue index, DFGArrayType type) { (void)storage, (void)index, (void)type, FTLLowerDFGToB3_notThere(l, "loadFromView, the lowering of views"); __builtin_unreachable(); }
__attribute__((weak)) void FTLLowerDFGToB3_storeInt32ToView(L *l, LValue storage, LValue index, LValue value, DFGArrayType type) { (void)storage, (void)index, (void)value, (void)type, FTLLowerDFGToB3_notThere(l, "storeInt32ToView, the lowering of views"); }
__attribute__((weak)) LValue FTLLowerDFGToB3_truncateDouble(L *l, LValue v) { (void)v, FTLLowerDFGToB3_notThere(l, "truncateDouble, the lowering of views"); __builtin_unreachable(); }

static FTLWeightedTarget rarely(LBasicBlock b) { return FTLWeightedTarget_rarely(b); }
static FTLWeightedTarget usually(LBasicBlock b) { return FTLWeightedTarget_usually(b); }
static FTLWeightedTarget unsure(LBasicBlock b) { return FTLWeightedTarget_unsure(b); }
static DFGEdge childOf(L *l, const DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(l->graph, node, i); }
static LValue realm(L *l) { return FTLLowerDFGToB3_weakPointer(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject); }
static LValue publicLength(L *l, LValue storage) { return OUT(load32NonNegativeAt)(&l->out, storage, AT(Butterfly_publicLength)); }
static LValue vectorLength(L *l, LValue storage) { return OUT(load32NonNegativeAt)(&l->out, storage, AT(Butterfly_vectorLength)); }
static void keepAlive(L *l, LValue base) { FTLLowerDFGToB3_ensureStillAliveHere(l, 1, &base); }
/// ECMAMode: 0 is strict, 1 is sloppy.
static bool isStrict(const DFGNode *node) { return !DFGNode_ecmaMode(node); }
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }

B3TypedPointer FTLLowerDFGToB3_baseIndexWithProvenValue(L *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index, DFGEdge e)
{
    return OUT(baseIndex)(&l->out, heap, storage, OUT(zeroExtPtr)(&l->out, index), FTLLowerDFGToB3_provenValue(l, e), 0);
}
static B3TypedPointer element(L *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index, DFGEdge e) { return FTLLowerDFGToB3_baseIndexWithProvenValue(l, heap, storage, index, e); }
static B3TypedPointer elementAt(L *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index) { return OUT(baseIndex)(&l->out, heap, storage, OUT(zeroExtPtr)(&l->out, index), ValueEmpty, 0); }

static LValue isArrayTypeForArrayify(L *l, LValue cell, DFGArrayMode mode)
{
    FTLOutput *o = &l->out;
    LValue indexingType = OUT(load8ZeroExt32At)(o, cell, AT(JSCell_indexingTypeAndMisc));
    if (mode.type != Array_SlowPutArrayStorage) {
        FTL_ASSERT(mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous || mode.type == Array_Undecided || mode.type == Array_ArrayStorage);
        int32_t mask = IsArray | IndexingShapeMask, shape = DFG_toIndexingShape(mode.type);
        if (mode.action == Array_Write)
            mask |= CopyOnWrite;
        switch ((DFGArrayClass)mode.arrayClass) {
        case Array_OriginalArray: case Array_OriginalNonCopyOnWriteArray: case Array_OriginalCopyOnWriteArray:
            FTL_CRASH("Unexpected original array");
        case Array_IsArray: return OUT(equal)(o, OUT(bitAnd)(o, indexingType, OUT(constInt32)(o, mask)), OUT(constInt32)(o, IsArray | shape));
        case Array_NonArray: case Array_OriginalNonArray: return OUT(equal)(o, OUT(bitAnd)(o, indexingType, OUT(constInt32)(o, mask)), OUT(constInt32)(o, shape));
        case Array_PossiblyArray: return OUT(equal)(o, OUT(bitAnd)(o, indexingType, OUT(constInt32)(o, mask & ~IsArray)), OUT(constInt32)(o, shape));
        }
        FTL_CRASH("Corrupt array class");
    }
    LBasicBlock trueCase = OUT(newBlock)(o), checkCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, o->booleanFalse) };
    LValue isStorage = OUT(belowOrEqual)(o, OUT(sub)(o, OUT(bitAnd)(o, indexingType, OUT(constInt32)(o, IndexingShapeMask)), OUT(constInt32)(o, ArrayStorageShape)),
        OUT(constInt32)(o, SlowPutArrayStorageShape - ArrayStorageShape));
    OUT(branch)(o, isStorage, unsure(checkCase), unsure(continuation));
    LBasicBlock lastNext = OUT(appendTo)(o, checkCase, trueCase);
    switch ((DFGArrayClass)mode.arrayClass) {
    case Array_OriginalArray: case Array_OriginalNonCopyOnWriteArray: case Array_OriginalCopyOnWriteArray:
        FTL_CRASH("Unexpected original array");
    case Array_IsArray: OUT(branch)(o, OUT(testNonZero32)(o, indexingType, OUT(constInt32)(o, IsArray)), unsure(trueCase), unsure(continuation)); break;
    case Array_NonArray: case Array_OriginalNonArray: OUT(branch)(o, OUT(testIsZero32)(o, indexingType, OUT(constInt32)(o, IsArray)), unsure(trueCase), unsure(continuation)); break;
    case Array_PossiblyArray: OUT(jump)(o, trueCase); break;
    }
    OUT(appendTo)(o, trueCase, continuation);
    results[1] = OUT(anchor)(o, o->booleanTrue);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    return OUT(phi)(o, B3_Int32, 2, results);
}

static LValue isArrayTypeForCheckArray(L *l, LValue cell, DFGArrayMode mode)
{
    if (mode.type >= Array_Undecided && mode.type <= Array_SlowPutArrayStorage)
        return isArrayTypeForArrayify(l, cell, mode);
    if (mode.type == Array_DirectArguments || mode.type == Array_ScopedArguments)
        return FTLLowerDFGToB3_isType(l, cell, mode.type == Array_DirectArguments ? DirectArgumentsType : ScopedArgumentsType);
    FTL_ASSERT(DFGArrayMode_isSomeTypedArrayView(mode));
    if (mode.type == Array_AnyTypedArray)
        return FTLLowerDFGToB3_isTypedArrayView(l, cell, SpecFullTop);
    return FTLLowerDFGToB3_isType(l, cell, DFG_toTypedArrayType(mode.type));
}

/// Graph::isNeverResizableOrGrowableSharedTypedArrayIncludingDataView.
static bool isNeverResizable(const DFGAbstractValue *v)
{
    if (!DFGStructureAbstractValue_isFinite(&v->structure) || DFGStructureAbstractValue_isClear(&v->structure))
        return false;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&v->structure); i++) {
        if (isResizableOrGrowableSharedTypedArrayIncludingDataView(DFGStructureAbstractValue_at(&v->structure, i)->classInfo))
            return false;
    }
    return true;
}

FTL_NODE(CheckArray)
{
    const DFGEdge edge = FTL_CHILD1;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue cell = LOW(Cell)(l, edge);
    if (!DFGArrayMode_alreadyChecked(mode, l->graph, node, FTLLowerDFGToB3_abstractValue(l, edge)))
        FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(cell), NULL, OUT(logicalNot)(&l->out, isArrayTypeForCheckArray(l, cell, mode)));
    if (DFGArrayMode_isSomeTypedArrayView(mode) && !mode.mayBeResizable && !isNeverResizable(FTLLowerDFGToB3_abstractValue(l, edge)))
        FTLLowerDFGToB3_speculate(l, ExitKind_UnexpectedResizableArrayBufferView, FTL_jsValueValue(cell), node,
            OUT(testNonZero32)(&l->out, OUT(load8ZeroExt32At)(&l->out, cell, AT(JSArrayBufferView_mode)), OUT(constInt32)(&l->out, isResizableOrGrowableSharedMode)));
}
FTL_NODE(CheckArrayOrEmpty)
{
    FTLOutput *o = &l->out;
    const DFGEdge edge = FTL_CHILD1;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue cell = LOW(Cell)(l, edge);
    DFGAbstractValue *value = FTLLowerDFGToB3_abstractValue(l, edge);
    if (DFGArrayMode_alreadyChecked(mode, l->graph, node, value)) {
        FTL_ASSERT(DFG_typeFilterFor(DFGEdge_useKind(edge)) & SpecEmpty);
        return;
    }
    const bool maySeeEmptyValue = value->type & SpecEmpty;
    LBasicBlock continuation = NULL, lastNext = NULL;
    if (maySeeEmptyValue) {
        LBasicBlock notEmpty = OUT(newBlock)(o);
        continuation = OUT(newBlock)(o);
        OUT(branch)(o, OUT(isZero64)(o, cell), unsure(continuation), unsure(notEmpty));
        lastNext = OUT(appendTo)(o, notEmpty, continuation);
    }
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(cell), NULL, OUT(logicalNot)(o, isArrayTypeForCheckArray(l, cell, mode)));
    if (maySeeEmptyValue) {
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, continuation, lastNext);
    }
}

static LValue isUnexpectedArray(L *l, DFGNode *node, LValue cell)
{
    FTLOutput *o = &l->out;
    if (node->op == DFG_Arrayify)
        return OUT(logicalNot)(o, isArrayTypeForArrayify(l, cell, DFGNode_arrayMode(node)));
    return OUT(notEqual)(o, OUT(load32At)(o, cell, AT(JSCell_structureID)), FTLLowerDFGToB3_weakStructureID(l, DFGNode_structure(node)));
}
static void arrayify(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue cell = LOW(Cell)(l, FTL_CHILD1), property = FTL_CHILD2.word ? LOW(Int32)(l, FTL_CHILD2) : NULL;
    LBasicBlock unexpectedStructure = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, isUnexpectedArray(l, node, cell), rarely(unexpectedStructure), usually(continuation));
    LBasicBlock lastNext = OUT(appendTo)(o, unexpectedStructure, continuation);
    if (property && (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous))
        EXIT_IF(Uncountable, OUT(aboveOrEqual)(o, property, OUT(constInt32)(o, MIN_SPARSE_ARRAY_INDEX)));
    if (mode.type == Array_Int32)
        FTL_VM_CALL(l, B3_Int64, EnsureInt32, l->vmValue, cell);
    else if (mode.type == Array_Double)
        FTL_VM_CALL(l, B3_Int64, EnsureDouble, l->vmValue, cell);
    else if (mode.type == Array_Contiguous)
        FTL_VM_CALL(l, B3_Int64, EnsureContiguous, l->vmValue, cell);
    else {
        FTL_ASSERT(mode.type == Array_ArrayStorage || mode.type == Array_SlowPutArrayStorage);
        FTL_VM_CALL(l, B3_Int64, EnsureArrayStorage, l->vmValue, cell);
    }
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(cell), NULL, isUnexpectedArray(l, node, cell));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
}
FTL_NODE(Arrayify) { arrayify(l, node); }
FTL_NODE(ArrayifyToStructure) { arrayify(l, node); }

FTL_NODE(CheckInBounds) { EXIT_IF(OutOfBounds, OUT(aboveOrEqual)(&l->out, LOW(Int32)(l, FTL_CHILD1), LOW(Int32)(l, FTL_CHILD2))); }

FTL_NODE(CheckInBoundsInt52)
{
    LValue index = OUT(signExt32To64)(&l->out, LOW(Int32)(l, FTL_CHILD1)), length = LOW(StrictInt52)(l, FTL_CHILD2);
    EXIT_IF(OutOfBounds, OUT(aboveOrEqual)(&l->out, index, length));
}

FTL_NODE(GetVectorLength)
{
    const uint8_t type = DFGNode_arrayMode(node).type;
    if (type == Array_ArrayStorage || type == Array_SlowPutArrayStorage)
        SET(Int32)(l, vectorLength(l, LOW(Storage)(l, FTL_CHILD2)));
}

FTL_NODE(GetArrayLength)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type >= Array_Undecided && mode.type <= Array_Contiguous) {
        SET(Int32)(l, publicLength(l, LOW(Storage)(l, FTL_CHILD2)));
        return;
    }
    if (mode.type == Array_ArrayStorage || mode.type == Array_SlowPutArrayStorage) {
        LValue length = OUT(load32At)(o, LOW(Storage)(l, FTL_CHILD2), AT(Butterfly_publicLength));
        EXIT_IF(Uncountable, OUT(lessThan)(o, length, o->int32Zero));
        SET(Int32)(l, length);
        return;
    }
    if (mode.type == Array_DirectArguments) {
        LValue arguments = LOW(Cell)(l, FTL_CHILD1);
        EXIT_IF(ExoticObjectMode, OUT(notNull)(o, OUT(loadPtrAt)(o, arguments, AT(DirectArguments_mappedArguments))));
        SET(Int32)(l, OUT(load32NonNegativeAt)(o, arguments, AT(DirectArguments_length)));
        return;
    }
    if (mode.type == Array_ScopedArguments) {
        LValue arguments = LOW(Cell)(l, FTL_CHILD1);
        EXIT_IF(ExoticObjectMode, OUT(notZero32)(o, OUT(load8ZeroExt32At)(o, arguments, AT(ScopedArguments_overrodeThings))));
        SET(Int32)(l, OUT(load32NonNegativeAt)(o, arguments, AT(ScopedArguments_totalLength)));
        return;
    }
    if (mode.type == Array_String)
        FTLLowerDFGToB3_getArrayLengthOfString(l, node);
    else {
        FTL_ASSERT(DFGArrayMode_isSomeTypedArrayView(mode));
        FTLLowerDFGToB3_getArrayLengthOfView(l, node);
    }
}

/// The way out of bounds of a read: undefined if the prototypes have no elements, else the operation.
static LValue slowGet(L *l, DFGArrayMode mode, LValue base, LValue index, LValue undefinedResult)
{
    if (!DFGArrayMode_isOutOfBoundsSaneChain(mode))
        return FTL_VM_CALL(l, B3_Int64, GetByValObjectInt, realm(l), base, index);
    EXIT_IF(NegativeIndex, OUT(lessThan)(&l->out, index, l->out.int32Zero));
    return undefinedResult;
}
static LValue getFromContiguous(L *l, DFGNode *node, DFGArrayMode mode)
{
    FTLOutput *o = &l->out;
    const DFGEdge indexEdge = childOf(l, node, 1);
    LValue index = LOW(Int32)(l, indexEdge), storage = LOW(Storage)(l, childOf(l, node, 2)), base = LOW(Cell)(l, childOf(l, node, 0));
    B3IndexedAbstractHeap *heap = mode.type == Array_Int32 ? AT(indexedInt32Properties) : AT(indexedContiguousProperties);
    if (DFGArrayMode_isInBounds(mode)) {
        LValue result = OUT(load64)(o, element(l, heap, storage, index, indexEdge)), isHole = OUT(isZero64)(o, result);
        if (DFGArrayMode_isInBoundsSaneChain(mode)) {
            FTL_ASSERT(mode.type == Array_Contiguous);
            result = OUT(select)(o, isHole, OUT(constInt64)(o, ValueUndefined), result);
        } else
            EXIT_IF(LoadFromHole, isHole);
        if (mode.type == Array_Contiguous)
            keepAlive(l, base);
        return result;
    }
    LBasicBlock fastCase = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(aboveOrEqual)(o, index, publicLength(l, storage)), rarely(slowCase), usually(fastCase));
    LBasicBlock lastNext = OUT(appendTo)(o, fastCase, slowCase);
    LValue fast = OUT(load64)(o, element(l, heap, storage, index, indexEdge));
    FTLValueFromBlock results[2] = { OUT(anchor)(o, fast) };
    OUT(branch)(o, OUT(isZero64)(o, fast), rarely(slowCase), usually(continuation));
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, slowGet(l, mode, base, index, OUT(constInt64)(o, ValueUndefined)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    if (mode.type == Array_Contiguous)
        keepAlive(l, base);
    return OUT(phi)(o, B3_Int64, 2, results);
}
static LValue getFromDouble(L *l, DFGNode *node, DFGArrayMode mode)
{
    FTLOutput *o = &l->out;
    const DFGEdge indexEdge = childOf(l, node, 1);
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, indexEdge), storage = LOW(Storage)(l, childOf(l, node, 2));
    if (DFGArrayMode_isInBounds(mode)) {
        LValue result = OUT(loadDouble)(o, element(l, AT(indexedDoubleProperties), storage, index, indexEdge));
        if (!DFGArrayMode_isInBoundsSaneChain(mode))
            EXIT_IF(LoadFromHole, OUT(doubleNotEqualOrUnordered)(o, result, result));
        return result;
    }
    const bool isDouble = hasDoubleResult(node);
    LBasicBlock inBounds = OUT(newBlock)(o), boxPath = isDouble ? NULL : OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(aboveOrEqual)(o, index, publicLength(l, storage)), rarely(slowCase), usually(inBounds));
    LBasicBlock lastNext = OUT(appendTo)(o, inBounds, boxPath ? boxPath : slowCase);
    LValue value = OUT(loadDouble)(o, element(l, AT(indexedDoubleProperties), storage, index, indexEdge));
    FTLValueFromBlock results[2];
    if (boxPath) {
        OUT(branch)(o, OUT(doubleNotEqualOrUnordered)(o, value, value), rarely(slowCase), usually(boxPath));
        OUT(appendTo)(o, boxPath, slowCase);
        results[0] = OUT(anchor)(o, FTLLowerDFGToB3_boxDouble(l, value));
    } else
        results[0] = OUT(anchor)(o, value);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, slowCase, continuation);
    FTL_ASSERT(!isDouble || DFGArrayMode_isOutOfBoundsSaneChain(mode));
    results[1] = OUT(anchor)(o, slowGet(l, mode, base, index, isDouble ? OUT(constDouble)(o, __builtin_nan("")) : OUT(constInt64)(o, ValueUndefined)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    return OUT(phi)(o, isDouble ? B3_Double : B3_Int64, 2, results);
}
static LValue getFromArrayStorage(L *l, DFGNode *node, DFGArrayMode mode)
{
    FTLOutput *o = &l->out;
    const DFGEdge indexEdge = childOf(l, node, 1);
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, indexEdge), storage = LOW(Storage)(l, childOf(l, node, 2));
    if (DFGArrayMode_isInBounds(mode)) {
        LValue result = OUT(load64)(o, element(l, AT(ArrayStorage_vector), storage, index, indexEdge));
        EXIT_IF(LoadFromHole, OUT(isZero64)(o, result));
        keepAlive(l, base);
        return result;
    }
    LBasicBlock inBounds = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(aboveOrEqual)(o, index, vectorLength(l, storage)), rarely(slowCase), usually(inBounds));
    LBasicBlock lastNext = OUT(appendTo)(o, inBounds, slowCase);
    LValue fast = OUT(load64)(o, element(l, AT(ArrayStorage_vector), storage, index, indexEdge));
    FTLValueFromBlock results[2] = { OUT(anchor)(o, fast) };
    OUT(branch)(o, OUT(isZero64)(o, fast), rarely(slowCase), usually(continuation));
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, GetByValArrayStorageInt, realm(l), base, index));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    keepAlive(l, base);
    return OUT(phi)(o, B3_Int64, 2, results);
}
static LValue getFromDirectArguments(L *l, DFGNode *node, DFGArrayMode mode)
{
    FTLOutput *o = &l->out;
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1));
    EXIT_IF(ExoticObjectMode, OUT(notNull)(o, OUT(loadPtrAt)(o, base, AT(DirectArguments_mappedArguments))));
    LValue isOutOfBounds = OUT(aboveOrEqual)(o, index, OUT(load32NonNegativeAt)(o, base, AT(DirectArguments_length)));
    if (DFGArrayMode_isInBounds(mode)) {
        EXIT_IF(OutOfBounds, isOutOfBounds);
        return OUT(load64)(o, elementAt(l, AT(DirectArguments_storage), base, index));
    }
    LBasicBlock inBounds = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, isOutOfBounds, rarely(slowCase), usually(inBounds));
    LBasicBlock lastNext = OUT(appendTo)(o, inBounds, slowCase);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(load64)(o, elementAt(l, AT(DirectArguments_storage), base, index))) };
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, GetByValObjectInt, realm(l), base, index));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    return OUT(phi)(o, B3_Int64, 2, results);
}
static LValue getFromScopedArguments(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1));
    EXIT_IF(ExoticObjectMode, OUT(aboveOrEqual)(o, index, OUT(load32NonNegativeAt)(o, base, AT(ScopedArguments_totalLength))));
    LValue table = OUT(loadPtrAt)(o, base, AT(ScopedArguments_table)), namedLength = OUT(load32At)(o, table, AT(ScopedArgumentsTable_length));
    LBasicBlock namedCase = OUT(newBlock)(o), overflowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(aboveOrEqual)(o, index, namedLength), unsure(overflowCase), unsure(namedCase));
    LBasicBlock lastNext = OUT(appendTo)(o, namedCase, overflowCase);
    LValue scope = OUT(loadPtrAt)(o, base, AT(ScopedArguments_scope)), arguments = OUT(loadPtrAt)(o, table, AT(ScopedArgumentsTable_arguments));
    LValue scopeOffset = OUT(load32)(o, elementAt(l, AT(scopedArgumentsTableArguments), arguments, index));
    EXIT_IF(ExoticObjectMode, OUT(equal)(o, scopeOffset, OUT(constInt32)(o, invalidScopeOffset)));
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(load64)(o, elementAt(l, AT(JSLexicalEnvironment_variables), scope, scopeOffset))) };
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, overflowCase, continuation);
    LValue storage = OUT(loadPtrAt)(o, base, AT(ScopedArguments_storage));
    LValue overflowValue = OUT(load64)(o, elementAt(l, AT(ScopedArguments_Storage_storage), storage, OUT(sub)(o, index, namedLength)));
    EXIT_IF(ExoticObjectMode, OUT(isZero64)(o, overflowValue));
    results[1] = OUT(anchor)(o, overflowValue);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    return OUT(phi)(o, B3_Int64, 2, results);
}

/// compileGetByValImpl of the modes that are lists. NULL: another part has the mode, or it takes a cache.
static LValue getFromList(L *l, DFGNode *node, DFGArrayMode mode)
{
    switch ((DFGArrayType)mode.type) {
    case Array_AnyTypedArray: case Array_ForceExit: case Array_SelectUsingArguments: case Array_SelectUsingPredictions: case Array_Unprofiled:
        FTL_CRASH("Bad array type");
    case Array_Undecided:
        FTLLowerDFGToB3_speculate(l, ExitKind_OutOfBounds, FTL_NO_VALUE, node, OUT(lessThan)(&l->out, LOW(Int32)(l, childOf(l, node, 1)), l->out.int32Zero));
        return OUT(constInt64)(&l->out, ValueUndefined);
    case Array_Int32: case Array_Contiguous: return getFromContiguous(l, node, mode);
    case Array_Double: return getFromDouble(l, node, mode);
    case Array_ArrayStorage: case Array_SlowPutArrayStorage: return getFromArrayStorage(l, node, mode);
    case Array_DirectArguments: return getFromDirectArguments(l, node, mode);
    case Array_ScopedArguments: return getFromScopedArguments(l, node);
    case Array_String: case Array_BigInt64Array: case Array_BigUint64Array: case Array_Generic: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array:
    case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        return NULL;
    }
    FTL_CRASH("no array mode");
}
LValue FTLLowerDFGToB3_getByValBoxed(L *l, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type == Array_String)
        return FTLLowerDFGToB3_stringCharAt(l, node);
    LValue result = getFromList(l, node, mode);
    if (!result) {
        FTL_ASSERT(DFGArrayMode_isSomeTypedArrayView(mode));
        return FTLLowerDFGToB3_boxedElementOfView(l, node);
    }
    return result->type == B3_Double ? FTLLowerDFGToB3_boxDouble(l, OUT(purifyNaN)(&l->out, result)) : result;
}
FTL_NODE(GetByVal)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue result = getFromList(l, node, mode);
    if (result) {
        if (result->type == B3_Double)
            SET(Double)(l, result);
        else
            SET(JSValue)(l, result);
        return;
    }
    if (mode.type == Array_String) {
        FTLLowerDFGToB3_getByValOfString(l, node);
        return;
    }
    if (mode.type != Array_Generic && mode.type != Array_BigInt64Array && mode.type != Array_BigUint64Array) {
        FTLLowerDFGToB3_getByValOfView(l, node);
        return;
    }
    if (!HashMap_find(&l->graph->slowGetByVal, (uint64_t)(uintptr_t)node)) {
        FTLLowerDFGToB3_getByValWithCache(l, node);
        return;
    }
    const DFGEdge base = childOf(l, node, 0), key = childOf(l, node, 1);
    if (DFGEdge_useKind(base) == ObjectUse && DFGEdge_useKind(key) == StringUse)
        result = FTL_VM_CALL(l, B3_Int64, GetByValObjectString, realm(l), LOW(Object)(l, base), LOW(String)(l, key));
    else if (DFGEdge_useKind(base) == ObjectUse && DFGEdge_useKind(key) == SymbolUse)
        result = FTL_VM_CALL(l, B3_Int64, GetByValObjectSymbol, realm(l), LOW(Object)(l, base), LOW(Symbol)(l, key));
    else
        result = FTL_VM_CALL(l, B3_Int64, GetByValGeneric, realm(l), LOW(JSValue)(l, base), LOW(JSValue)(l, key));
    SET(JSValue)(l, result);
}

#define PICK(sane, strict, direct, name) \
    ((direct) ? (sane) ? (strict) ? operationID##name##DirectBeyondArrayBoundsSaneChainStrict : operationID##name##DirectBeyondArrayBoundsSaneChainSloppy \
                       : (strict) ? operationID##name##DirectBeyondArrayBoundsStrict : operationID##name##DirectBeyondArrayBoundsSloppy \
              : (sane) ? (strict) ? operationID##name##BeyondArrayBoundsSaneChainStrict : operationID##name##BeyondArrayBoundsSaneChainSloppy \
                       : (strict) ? operationID##name##BeyondArrayBoundsStrict : operationID##name##BeyondArrayBoundsSloppy)
static void callPut(L *l, JITOperationID operation, LValue base, LValue index, LValue value) { FTLLowerDFGToB3_vmCall(l, B3_Void, operation, 4, (LValue[]){ realm(l), base, index, value }); }

static void contiguousPutByValOutOfBounds(L *l, DFGArrayMode mode, JITOperationID operation, LValue base, LValue storage, LValue index, LValue value, LBasicBlock continuation)
{
    FTLOutput *o = &l->out;
    if (DFGArrayMode_isInBounds(mode))
        return;
    LBasicBlock notInBoundsCase = OUT(newBlock)(o), performStore = OUT(newBlock)(o);
    OUT(branch)(o, OUT(aboveOrEqual)(o, index, publicLength(l, storage)), unsure(notInBoundsCase), unsure(performStore));
    LBasicBlock lastNext = OUT(appendTo)(o, notInBoundsCase, performStore);
    LValue isOutOfBounds = OUT(aboveOrEqual)(o, index, vectorLength(l, storage));
    if (!DFGArrayMode_isOutOfBounds(mode))
        EXIT_IF(OutOfBounds, isOutOfBounds);
    else {
        LBasicBlock outOfBoundsCase = OUT(newBlock)(o), holeCase = OUT(newBlock)(o);
        OUT(branch)(o, isOutOfBounds, rarely(outOfBoundsCase), usually(holeCase));
        LBasicBlock innerLastNext = OUT(appendTo)(o, outOfBoundsCase, holeCase);
        callPut(l, operation, base, index, value);
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, holeCase, innerLastNext);
    }
    OUT(store32At)(o, OUT(add)(o, index, o->int32One), storage, AT(Butterfly_publicLength));
    OUT(jump)(o, performStore);
    OUT(appendTo)(o, performStore, lastNext);
}
static void putToVector(L *l, DFGNode *node, DFGArrayMode mode, LValue base, LValue index, LValue storage)
{
    FTLOutput *o = &l->out;
    const DFGEdge indexEdge = childOf(l, node, 1), valueEdge = childOf(l, node, 2);
    const bool sane = DFGArrayMode_isOutOfBoundsSaneChain(mode), strict = isStrict(node), direct = node->op == DFG_PutByValDirect, isDouble = mode.type == Array_Double;
    LBasicBlock continuation = OUT(newBlock)(o), outerLastNext = OUT(insertNewBlocksBefore)(o, continuation);
    LValue value;
    if (isDouble) {
        value = LOW(Double)(l, valueEdge);
        FTL_TYPE_CHECK(FTL_doubleValue(value), valueEdge, SpecDoubleReal, OUT(doubleNotEqualOrUnordered)(o, value, value));
    } else {
        value = LOW(JSValueManual)(l, valueEdge);
        if (mode.type == Array_Int32)
            FTL_TYPE_CHECK(FTL_jsValueValue(value), valueEdge, SpecInt32Only, FTLLowerDFGToB3_isNotInt32(l, value, SpecFullTop));
    }
    B3TypedPointer at = element(l, B3AbstractHeapRepository_forArrayType(l->heaps, mode.type), storage, index, indexEdge);
    if (node->op != DFG_PutByValDirectResolved)
        contiguousPutByValOutOfBounds(l, mode, isDouble ? PICK(sane, strict, direct, PutDoubleByVal) : PICK(sane, strict, direct, PutByVal), base, storage, index, value, continuation);
    if (isDouble)
        OUT(storeDouble)(o, value, at);
    else
        OUT(store64)(o, value, at);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, outerLastNext);
}
static void addToNumValues(L *l, LValue storage, int32_t count)
{
    FTLOutput *o = &l->out;
    OUT(store32At)(o, OUT(add)(o, OUT(load32At)(o, storage, AT(ArrayStorage_numValuesInVector)), OUT(constInt32)(o, count)), storage, AT(ArrayStorage_numValuesInVector));
}
static void putToArrayStorage(L *l, DFGNode *node, DFGArrayMode mode, LValue base, LValue index, LValue storage)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue)(l, childOf(l, node, 2));
    B3TypedPointer at = element(l, AT(ArrayStorage_vector), storage, index, childOf(l, node, 1));
    if (node->op == DFG_PutByValDirectResolved) {
        OUT(store64)(o, value, at);
        return;
    }
    if (DFGArrayMode_isInBounds(mode)) {
        EXIT_IF(StoreToHole, OUT(isZero64)(o, OUT(load64)(o, at)));
        OUT(store64)(o, value, at);
        return;
    }
    LValue isOutOfBounds = OUT(aboveOrEqual)(o, index, vectorLength(l, storage));
    if (!DFGArrayMode_isOutOfBounds(mode)) {
        EXIT_IF(OutOfBounds, isOutOfBounds);
        isOutOfBounds = o->booleanFalse;
    }
    LBasicBlock inBoundCase = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), holeCase = OUT(newBlock)(o), doStoreCase = OUT(newBlock)(o), lengthUpdateCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, isOutOfBounds, rarely(slowCase), usually(inBoundCase));
    LBasicBlock lastNext = OUT(appendTo)(o, slowCase, inBoundCase);
    callPut(l, PICK(false, isStrict(node), node->op == DFG_PutByValDirect, PutByVal), base, index, value);
    OUT(jump)(o, continuation);
    if (DFGArrayMode_isSlowPut(mode)) {
        OUT(appendTo)(o, inBoundCase, doStoreCase);
        OUT(branch)(o, OUT(isZero64)(o, OUT(load64)(o, at)), rarely(slowCase), usually(doStoreCase));
    } else {
        OUT(appendTo)(o, inBoundCase, holeCase);
        OUT(branch)(o, OUT(isZero64)(o, OUT(load64)(o, at)), rarely(holeCase), usually(doStoreCase));
        OUT(appendTo)(o, holeCase, lengthUpdateCase);
        addToNumValues(l, storage, 1);
        OUT(branch)(o, OUT(below)(o, index, publicLength(l, storage)), unsure(doStoreCase), unsure(lengthUpdateCase));
        OUT(appendTo)(o, lengthUpdateCase, doStoreCase);
        OUT(store32At)(o, OUT(add)(o, index, o->int32One), storage, AT(Butterfly_publicLength));
        OUT(jump)(o, doStoreCase);
    }
    OUT(appendTo)(o, doStoreCase, continuation);
    OUT(store64)(o, value, at);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
}
static void putGeneric(L *l, DFGNode *node)
{
    const DFGEdge base = childOf(l, node, 0), key = childOf(l, node, 1), value = childOf(l, node, 2);
    const bool isCell = DFGEdge_useKind(base) == CellUse || DFGEdge_useKind(base) == KnownCellUse, strict = isStrict(node), direct = node->op == DFG_PutByValDirect;
    if (isCell && !HashMap_find(&l->graph->slowPutByVal, (uint64_t)(uintptr_t)node)) {
        FTLLowerDFGToB3_putByValWithCache(l, node);
        return;
    }
    if (isCell && DFGEdge_useKind(key) == StringUse) {
        LValue cell = LOW(Cell)(l, base), name = LOW(String)(l, key);
        callPut(l, direct ? strict ? operationIDPutByValDirectCellStringStrict : operationIDPutByValDirectCellStringSloppy : strict ? operationIDPutByValCellStringStrict : operationIDPutByValCellStringSloppy, cell, name, LOW(JSValue)(l, value));
        return;
    }
    if (isCell && DFGEdge_useKind(key) == SymbolUse) {
        LValue cell = LOW(Cell)(l, base), name = LOW(Symbol)(l, key);
        callPut(l, direct ? strict ? operationIDPutByValDirectCellSymbolStrict : operationIDPutByValDirectCellSymbolSloppy : strict ? operationIDPutByValCellSymbolStrict : operationIDPutByValCellSymbolSloppy, cell, name, LOW(JSValue)(l, value));
        return;
    }
    LValue object = LOW(JSValue)(l, base), property = LOW(JSValue)(l, key);
    callPut(l, direct ? strict ? operationIDDirectPutByValStrictGeneric : operationIDDirectPutByValSloppyGeneric : strict ? operationIDPutByValStrictGeneric : operationIDPutByValSloppyGeneric, object, property, LOW(JSValue)(l, value));
}
static void putByVal(L *l, DFGNode *node)
{
    const DFGArrayMode mode = DFGArrayMode_modeForPut(DFGNode_arrayMode(node));
    if (mode.type == Array_Generic || mode.type == Array_BigInt64Array || mode.type == Array_BigUint64Array) {
        putGeneric(l, node);
        return;
    }
    if (DFGArrayMode_isSomeTypedArrayView(mode)) {
        FTLLowerDFGToB3_putByValOfView(l, node);
        return;
    }
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 3));
    if (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous)
        putToVector(l, node, mode, base, index, storage);
    else {
        FTL_ASSERT(mode.type == Array_ArrayStorage || mode.type == Array_SlowPutArrayStorage);
        putToArrayStorage(l, node, mode, base, index, storage);
    }
}
FTL_NODE(PutByVal) { putByVal(l, node); }
FTL_NODE(PutByValDirect) { putByVal(l, node); }
FTL_NODE(PutByValDirectResolved) { putByVal(l, node); }

FTL_NODE(ArrayPop)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue base = LOW(Cell)(l, FTL_CHILD1), storage = LOW(Storage)(l, FTL_CHILD2), prevLength = OUT(load32At)(o, storage, AT(Butterfly_publicLength));
    FTLValueFromBlock results[3];
    uint32_t count = 0;
    if (mode.type == Array_ArrayStorage) {
        LBasicBlock vectorLengthCheckCase = OUT(newBlock)(o), popCheckCase = OUT(newBlock)(o), fastCase = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
        OUT(branch)(o, OUT(isZero32)(o, prevLength), rarely(slowCase), usually(vectorLengthCheckCase));
        LBasicBlock lastNext = OUT(appendTo)(o, vectorLengthCheckCase, popCheckCase);
        LValue newLength = OUT(sub)(o, prevLength, o->int32One);
        OUT(branch)(o, OUT(aboveOrEqual)(o, newLength, OUT(load32At)(o, storage, AT(Butterfly_vectorLength))), rarely(slowCase), usually(popCheckCase));
        OUT(appendTo)(o, popCheckCase, fastCase);
        B3TypedPointer at = elementAt(l, AT(ArrayStorage_vector), storage, newLength);
        LValue result = OUT(load64)(o, at);
        keepAlive(l, base);
        OUT(branch)(o, OUT(notZero64)(o, result), usually(fastCase), rarely(slowCase));
        OUT(appendTo)(o, fastCase, slowCase);
        OUT(store32At)(o, newLength, storage, AT(Butterfly_publicLength));
        OUT(store64)(o, o->int64Zero, at);
        addToNumValues(l, storage, -1);
        results[count++] = OUT(anchor)(o, result);
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, slowCase, continuation);
        results[count++] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, ArrayPop, realm(l), base));
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, continuation, lastNext);
        SET(JSValue)(l, OUT(phi)(o, B3_Int64, count, results));
        return;
    }
    FTL_ASSERT(mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous);
    LBasicBlock fastCase = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    results[count++] = OUT(anchor)(o, OUT(constInt64)(o, ValueUndefined));
    OUT(branch)(o, OUT(isZero32)(o, prevLength), rarely(continuation), usually(fastCase));
    LBasicBlock lastNext = OUT(appendTo)(o, fastCase, slowCase);
    LValue newLength = OUT(sub)(o, prevLength, o->int32One);
    OUT(store32At)(o, newLength, storage, AT(Butterfly_publicLength));
    B3TypedPointer at = elementAt(l, B3AbstractHeapRepository_forArrayType(l->heaps, mode.type), storage, newLength);
    if (mode.type != Array_Double) {
        LValue result = OUT(load64)(o, at);
        if (mode.type == Array_Contiguous)
            keepAlive(l, base);
        OUT(store64)(o, o->int64Zero, at);
        results[count++] = OUT(anchor)(o, result);
        OUT(branch)(o, OUT(notZero64)(o, result), usually(continuation), rarely(slowCase));
    } else {
        LValue result = OUT(loadDouble)(o, at);
        OUT(store64)(o, OUT(constInt64)(o, INT64_C(0x7ff8000000000000)), at);
        results[count++] = OUT(anchor)(o, FTLLowerDFGToB3_boxDouble(l, result));
        OUT(branch)(o, OUT(doubleEqual)(o, result, result), usually(continuation), rarely(slowCase));
    }
    OUT(appendTo)(o, slowCase, continuation);
    results[count++] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, ArrayPopAndRecoverLength, realm(l), base));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SET(JSValue)(l, OUT(phi)(o, B3_Int64, count, results));
}

static LValue slowHasIndexed(L *l, LValue base, LValue index) { return OUT(notZero64)(&l->out, FTL_VM_CALL(l, B3_Int64, HasIndexedProperty, realm(l), base, index)); }
void FTLLowerDFGToB3_hasIndexedPropertyWithCache(L *l, DFGNode *node);
FTL_NODE(HasIndexedProperty)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge baseEdge = childOf(l, node, 0), indexEdge = childOf(l, node, 1);
    if (mode.type != Array_Int32 && mode.type != Array_Double && mode.type != Array_Contiguous && mode.type != Array_ArrayStorage) {
        FTLLowerDFGToB3_hasIndexedPropertyWithCache(l, node);
        return;
    }
    LValue index = LOW(Int32)(l, indexEdge), base = LOW(Cell)(l, baseEdge);
    if (DFGEdge_useKind(baseEdge) == ObjectUse)
        FTLLowerDFGToB3_speculateObjectCell(l, baseEdge, base);
    LValue storage = LOW(Storage)(l, childOf(l, node, DFGNode_storageChildIndex(node)));
    const bool isInBounds = DFGArrayMode_isInBounds(mode);
    LBasicBlock slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o), lastNext;
    if (!isInBounds) {
        LBasicBlock checkHole = OUT(newBlock)(o);
        OUT(branch)(o, OUT(aboveOrEqual)(o, index, mode.type == Array_ArrayStorage ? vectorLength(l, storage) : publicLength(l, storage)), rarely(slowCase), usually(checkHole));
        lastNext = OUT(appendTo)(o, checkHole, slowCase);
    } else
        lastNext = OUT(insertNewBlocksBefore)(o, slowCase);
    LValue notHole;
    if (mode.type == Array_Double) {
        LValue value = OUT(loadDouble)(o, element(l, AT(indexedDoubleProperties), storage, index, indexEdge));
        notHole = OUT(doubleEqual)(o, value, value);
    } else {
        B3IndexedAbstractHeap *heap = mode.type == Array_ArrayStorage ? AT(ArrayStorage_vector) : B3AbstractHeapRepository_forArrayType(l->heaps, mode.type);
        notHole = OUT(logicalNot)(o, OUT(isZero64)(o, OUT(load64)(o, element(l, heap, storage, index, indexEdge))));
    }
    FTLValueFromBlock results[2] = { OUT(anchor)(o, notHole) };
    if (DFGArrayMode_isInBoundsSaneChain(mode))
        OUT(jump)(o, continuation);
    else if (!isInBounds)
        OUT(branch)(o, notHole, usually(continuation), rarely(slowCase));
    else {
        EXIT_IF(LoadFromHole, OUT(logicalNot)(o, notHole));
        OUT(jump)(o, continuation);
    }
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, slowHasIndexed(l, base, index));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SET(Boolean)(l, OUT(phi)(o, B3_Int32, 2, results));
}

static LValue pushedValue(L *l, DFGArrayMode mode, DFGEdge e) { return mode.type == Array_Double ? LOW(Double)(l, e) : LOW(JSValueManual)(l, e); }
static void storePushed(L *l, DFGArrayMode mode, LValue value, B3TypedPointer at)
{
    if (mode.type == Array_Double)
        OUT(storeDouble)(&l->out, value, at);
    else
        OUT(store64)(&l->out, value, at);
}
static LValue scratch(L *l, uint32_t count) { return OUT(constIntPtr)(&l->out, VM_scratchBufferForSize(l->graph->vm, sizeof(EncodedJSValue) * count)->values); }
FTL_NODE(ArrayPush)
{
    enum { elementOffset = 2 };
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const uint32_t count = node->children.list.count - elementOffset;
    LValue base = LOW(Cell)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 0));
    LValue number = OUT(constInt32)(o, (int32_t)count);
    if (mode.type == Array_SlowPutArrayStorage) {
        LValue buffer = scratch(l, count);
        for (uint32_t i = 0; i < count; i++)
            OUT(store64)(o, LOW(JSValue)(l, childOf(l, node, i + elementOffset)), OUT(addressIn)(o, &l->heaps->ArrayStorage_vector.atAnyIndex, buffer, i * 8));
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, ArrayPushMultipleSlow, realm(l), base, buffer, number));
        return;
    }
    const bool isStorage = mode.type == Array_ArrayStorage;
    FTL_ASSERT(isStorage || mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous);
    B3IndexedAbstractHeap *heap = isStorage ? AT(ArrayStorage_vector) : B3AbstractHeapRepository_forArrayType(l->heaps, mode.type);
    if (!isStorage) {
        for (uint32_t i = 0; i < count; i++)
            FTLLowerDFGToB3_speculateEdge(l, childOf(l, node, i + elementOffset));
    }
    LValue prevLength = OUT(load32At)(o, storage, AT(Butterfly_publicLength));
    if (isStorage)
        EXIT_IF(Uncountable, OUT(above)(o, prevLength, OUT(constInt32)(o, INT32_MAX - (int32_t)count)));
    FTLValueFromBlock results[2];
    if (count == 1) {
        LValue value = pushedValue(l, mode, childOf(l, node, elementOffset));
        LBasicBlock fastPath = OUT(newBlock)(o), slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
        OUT(branch)(o, OUT(aboveOrEqual)(o, prevLength, OUT(load32At)(o, storage, AT(Butterfly_vectorLength))), rarely(slowPath), usually(fastPath));
        LBasicBlock lastNext = OUT(appendTo)(o, fastPath, slowPath);
        storePushed(l, mode, value, elementAt(l, heap, storage, prevLength));
        LValue newLength = OUT(add)(o, prevLength, o->int32One);
        OUT(store32At)(o, newLength, storage, AT(Butterfly_publicLength));
        if (isStorage)
            addToNumValues(l, storage, 1);
        results[0] = OUT(anchor)(o, FTLLowerDFGToB3_boxInt32(l, newLength));
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, slowPath, continuation);
        results[1] = OUT(anchor)(o, mode.type == Array_Double ? FTL_VM_CALL(l, B3_Int64, ArrayPushDouble, realm(l), value, base) : FTL_VM_CALL(l, B3_Int64, ArrayPush, realm(l), value, base));
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, continuation, lastNext);
        SET(JSValue)(l, OUT(phi)(o, B3_Int64, 2, results));
        return;
    }
    LValue newLength = OUT(add)(o, prevLength, number);
    LBasicBlock fastPath = OUT(newBlock)(o), slowPath = OUT(newBlock)(o), setup = OUT(newBlock)(o), slowCallPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    LValue beyondVectorLength = OUT(above)(o, newLength, OUT(load32At)(o, storage, AT(Butterfly_vectorLength)));
    OUT(branch)(o, beyondVectorLength, rarely(slowPath), usually(fastPath));
    LBasicBlock lastNext = OUT(appendTo)(o, fastPath, slowPath);
    OUT(store32At)(o, newLength, storage, AT(Butterfly_publicLength));
    if (isStorage)
        addToNumValues(l, storage, (int32_t)count);
    FTLValueFromBlock buffers[2] = { OUT(anchor)(o, OUT(baseIndexScaled)(o, storage, OUT(zeroExtPtr)(o, prevLength), FTLScale_Eight, isStorage ? (intptr_t)offsetof(ArrayStorage, vector) : 0)) };
    OUT(jump)(o, setup);
    OUT(appendTo)(o, slowPath, setup);
    buffers[1] = OUT(anchor)(o, scratch(l, count));
    OUT(jump)(o, setup);
    OUT(appendTo)(o, setup, slowCallPath);
    LValue buffer = OUT(phi)(o, B3_Int64, 2, buffers);
    for (uint32_t i = 0; i < count; i++)
        storePushed(l, mode, pushedValue(l, mode, childOf(l, node, i + elementOffset)), OUT(addressIn)(o, &heap->atAnyIndex, buffer, i * 8));
    results[0] = OUT(anchor)(o, FTLLowerDFGToB3_boxInt32(l, newLength));
    OUT(branch)(o, beyondVectorLength, rarely(slowCallPath), usually(continuation));
    OUT(appendTo)(o, slowCallPath, continuation);
    results[1] = OUT(anchor)(o, mode.type == Array_Double ? FTL_VM_CALL(l, B3_Int64, ArrayPushDoubleMultiple, realm(l), base, buffer, number) : FTL_VM_CALL(l, B3_Int64, ArrayPushMultiple, realm(l), base, buffer, number));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SET(JSValue)(l, OUT(phi)(o, B3_Int64, 2, results));
}

/// --- MultiGetByVal and MultiPutByVal: a place that has seen a few kinds of lists and views asks one after the other
static uint8_t indexingModeOf(L *l, ArrayModes one)
{
    static const uint8_t all[] = { IsArray | Int32Shape, IsArray | DoubleShape, IsArray | ContiguousShape, IsArray | Int32Shape | CopyOnWrite, IsArray | DoubleShape | CopyOnWrite, IsArray | ContiguousShape | CopyOnWrite };
    for (uint32_t i = 0; i < sizeof all; i++)
        if (one == asArrayModesIgnoringTypedArrays(all[i]))
            return all[i];
    FTL_CRASH("no list of a multi access");
}
static DFGArrayType viewTypeOf(L *l, ArrayModes one)
{
    switch (one) {
    case Int8ArrayMode: return Array_Int8Array;
    case Int16ArrayMode: return Array_Int16Array;
    case Int32ArrayMode: return Array_Int32Array;
    case Uint8ArrayMode: return Array_Uint8Array;
    case Uint8ClampedArrayMode: return Array_Uint8ClampedArray;
    case Uint16ArrayMode: return Array_Uint16Array;
    case Uint32ArrayMode: return Array_Uint32Array;
    case Float16ArrayMode: return Array_Float16Array;
    case Float32ArrayMode: return Array_Float32Array;
    case Float64ArrayMode: return Array_Float64Array;
    }
    FTL_CRASH("no view of a multi access");
}
typedef struct MultiByVal {
    DFGNode *node;
    DFGArrayMode mode;
    ArrayModes modes;
    DFGEdge baseEdge, indexEdge;
    LValue base, index, value;
    LBasicBlock continuation, bailout;
    FTLValueFromBlock results[80];
    uint32_t count;
} MultiByVal;
static MultiByVal beginMultiByVal(L *l, DFGNode *node)
{
    const DFGMultiByValData *data = DFGNode_multiByValData(node);
    MultiByVal m = { .node = node, .mode = data->arrayMode, .modes = data->arrayModes, .baseEdge = childOf(l, node, 0), .indexEdge = childOf(l, node, 1) };
    m.base = LOW(Cell)(l, m.baseEdge), m.index = LOW(Int32)(l, m.indexEdge);
    m.continuation = OUT(newBlock)(&l->out), m.bailout = OUT(newBlock)(&l->out);
    return m;
}
static void giveOne(L *l, MultiByVal *m, LValue v)
{
    FTL_ASSERT(m->count < 80);
    m->results[m->count++] = OUT(anchor)(&l->out, v);
}
typedef void (*ForOneList)(L *l, MultiByVal *m, uint8_t indexing);
typedef void (*ForOneView)(L *l, MultiByVal *m, DFGArrayType type, LValue storage);
static void eachKind(L *l, MultiByVal *m, uint8_t mask, ForOneList forOneList, ForOneView forOneView)
{
    FTLOutput *o = &l->out;
    if (m->modes & ALL_ARRAY_ARRAY_MODES) {
        LValue indexing = OUT(bitAnd)(o, OUT(load8ZeroExt32At)(o, m->base, AT(JSCell_indexingTypeAndMisc)), OUT(constInt32)(o, mask));
        for (ArrayModes left = m->modes & ALL_ARRAY_ARRAY_MODES; left; left &= left - 1) {
            const uint8_t one = indexingModeOf(l, left & -left);
            LBasicBlock next = OUT(newBlock)(o), handled = OUT(newBlock)(o);
            OUT(branch)(o, OUT(equal)(o, indexing, OUT(constInt32)(o, one)), unsure(handled), unsure(next));
            OUT(appendToBlock)(o, handled);
            forOneList(l, m, one);
            OUT(appendToBlock)(o, next);
        }
    }
    const ArrayModes views = m->modes & ALL_TYPED_ARRAY_MODES;
    if (views) {
        const bool isSingle = !(views & (views - 1));
        const uint8_t single = isSingle ? DFG_toTypedArrayType(viewTypeOf(l, views)) : 0;
        LBasicBlock next = isSingle ? OUT(newBlock)(o) : m->bailout, checkLength = OUT(newBlock)(o);
        LValue isView = isSingle ? OUT(equal)(o, OUT(load8ZeroExt32At)(o, m->base, AT(JSCell_typeInfoType)), OUT(constInt32)(o, single)) : FTLLowerDFGToB3_isTypedArrayView(l, m->base, SpecFullTop);
        OUT(branch)(o, isView, unsure(checkLength), isSingle ? unsure(next) : rarely(next));
        OUT(appendToBlock)(o, checkLength);
        LValue length = FTLLowerDFGToB3_lengthOfView(l, m->base, m->mode.mayBeResizable, single, m->baseEdge);
        LValue isOutOfBounds = OUT(aboveOrEqual)(o, OUT(signExt32To64)(o, m->index), length);
        if (DFGArrayMode_isOutOfBounds(m->mode)) {
            LBasicBlock fastCase = OUT(newBlock)(o);
            if (!m->value)
                giveOne(l, m, OUT(constInt64)(o, ValueUndefined));
            OUT(branch)(o, isOutOfBounds, rarely(m->continuation), usually(fastCase));
            OUT(appendToBlock)(o, fastCase);
        } else
            EXIT_IF(OutOfBounds, isOutOfBounds);
        LValue storage = OUT(loadPtrAt)(o, m->base, AT(JSArrayBufferView_vector));
        if (isSingle) {
            forOneView(l, m, viewTypeOf(l, views), storage);
            OUT(appendToBlock)(o, next);
        } else {
            for (ArrayModes left = views; left; left &= left - 1) {
                const DFGArrayType one = viewTypeOf(l, left & -left);
                LBasicBlock other = OUT(newBlock)(o), handled = OUT(newBlock)(o);
                LValue type = OUT(load8ZeroExt32At)(o, m->base, AT(JSCell_typeInfoType));
                OUT(branch)(o, OUT(equal)(o, type, OUT(constInt32)(o, DFG_toTypedArrayType(one))), unsure(handled), unsure(other));
                OUT(appendToBlock)(o, handled);
                forOneView(l, m, one, storage);
                OUT(appendToBlock)(o, other);
            }
        }
    }
    OUT(jump)(o, m->bailout);
    OUT(appendToBlock)(o, m->bailout);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(m->base), NULL, o->booleanTrue);
    OUT(unreachable)(o);
    OUT(appendToBlock)(o, m->continuation);
}
static uint32_t resultOf(const DFGNode *node) { return node->flags & NodeResultMask; }
static B3IndexedAbstractHeap *heapOf(L *l, uint8_t indexing) { return B3AbstractHeapRepository_forIndexingType(l->heaps, indexing & (IsArray | IndexingShapeMask)); }
static void multiGetFromList(L *l, MultiByVal *m, uint8_t indexing)
{
    FTLOutput *o = &l->out;
    const uint32_t wanted = resultOf(m->node);
    const bool isDouble = (indexing & IndexingShapeMask) == DoubleShape;
    LValue storage = OUT(loadPtrAt)(o, m->base, AT(JSObject_butterfly)), isOutOfBounds = OUT(aboveOrEqual)(o, m->index, OUT(load32At)(o, storage, AT(Butterfly_publicLength)));
    B3TypedPointer at;
    if (DFGArrayMode_isInBounds(m->mode)) {
        EXIT_IF(OutOfBounds, isOutOfBounds);
        at = element(l, heapOf(l, indexing), storage, m->index, m->indexEdge);
        LValue loaded = isDouble ? OUT(loadDouble)(o, at) : OUT(load64)(o, at), result = loaded;
        LValue isHole = isDouble ? OUT(doubleNotEqualOrUnordered)(o, loaded, loaded) : OUT(isZero64)(o, loaded);
        if (wanted == NodeResultDouble)
            FTL_ASSERT(isDouble);
        else if (wanted == NodeResultInt52)
            result = isDouble ? FTLLowerDFGToB3_doubleToStrictInt52(l, ExitKind_Int52Overflow, m->node, loaded, !(DFGNode_arithNodeFlags(m->node) & NodeBytecodeNeedsNegZero))
                              : OUT(signExt32To64)(o, FTLLowerDFGToB3_unboxInt32(l, loaded));
        else if (wanted == NodeResultInt32)
            result = isDouble ? FTLLowerDFGToB3_truncateDouble(l, loaded) : FTLLowerDFGToB3_unboxInt32(l, loaded);
        else if (isDouble)
            result = FTLLowerDFGToB3_boxDouble(l, loaded);
        if (DFGArrayMode_isInBoundsSaneChain(m->mode)) {
            FTL_ASSERT(wanted != NodeResultInt52 && wanted != NodeResultInt32);
            result = OUT(select)(o, isHole, wanted == NodeResultDouble ? OUT(constDouble)(o, __builtin_nan("")) : OUT(constInt64)(o, ValueUndefined), result);
        } else
            EXIT_IF(LoadFromHole, isHole);
        giveOne(l, m, result);
        OUT(jump)(o, m->continuation);
        return;
    }
    FTL_ASSERT(wanted != NodeResultDouble && wanted != NodeResultInt52 && wanted != NodeResultInt32);
    LBasicBlock fastCase = OUT(newBlock)(o), slowCase = OUT(newBlock)(o);
    OUT(branch)(o, isOutOfBounds, rarely(slowCase), usually(fastCase));
    OUT(appendToBlock)(o, fastCase);
    at = element(l, heapOf(l, indexing), storage, m->index, m->indexEdge);
    LValue loaded = isDouble ? OUT(loadDouble)(o, at) : OUT(load64)(o, at);
    giveOne(l, m, isDouble ? FTLLowerDFGToB3_boxDouble(l, loaded) : loaded);
    OUT(branch)(o, isDouble ? OUT(doubleNotEqualOrUnordered)(o, loaded, loaded) : OUT(isZero64)(o, loaded), rarely(slowCase), usually(m->continuation));
    OUT(appendToBlock)(o, slowCase);
    giveOne(l, m, slowGet(l, m->mode, m->base, m->index, OUT(constInt64)(o, ValueUndefined)));
    OUT(jump)(o, m->continuation);
}
static void multiGetFromView(L *l, MultiByVal *m, DFGArrayType type, LValue storage)
{
    FTLOutput *o = &l->out;
    const uint32_t wanted = resultOf(m->node);
    LValue result = FTLLowerDFGToB3_loadFromView(l, storage, m->index, type);
    const bool isUnsigned32 = type == Array_Uint32Array;
    if (result->type == B3_Double) {
        FTL_ASSERT(wanted != NodeResultInt52 && wanted != NodeResultInt32);
        if (wanted != NodeResultDouble)
            result = FTLLowerDFGToB3_boxDouble(l, OUT(purifyNaN)(o, result));
    } else {
        FTL_ASSERT(wanted != NodeResultDouble);
        if (wanted == NodeResultInt52)
            result = type == Array_Int8Array || type == Array_Int16Array || type == Array_Int32Array ? OUT(signExt32To64)(o, result) : OUT(zeroExt)(o, result, B3_Int64);
        else if (wanted != NodeResultInt32) {
            if (isUnsigned32 && !isInt32Speculation(m->node->prediction))
                result = FTLLowerDFGToB3_boxDouble(l, OUT(unsignedToDouble)(o, result));
            else {
                if (isUnsigned32)
                    EXIT_IF(Overflow, OUT(lessThan)(o, result, o->int32Zero));
                result = FTLLowerDFGToB3_boxInt32(l, result);
            }
        }
    }
    giveOne(l, m, result);
    OUT(jump)(o, m->continuation);
}
FTL_NODE(MultiGetByVal)
{
    MultiByVal m = beginMultiByVal(l, node);
    eachKind(l, &m, IsArray | IndexingShapeMask, multiGetFromList, multiGetFromView);
    const uint32_t wanted = resultOf(node);
    LValue result = OUT(phi)(&l->out, wanted == NodeResultDouble ? B3_Double : wanted == NodeResultInt32 ? B3_Int32 : B3_Int64, m.count, m.results);
    if (wanted == NodeResultDouble)
        SET(Double)(l, result);
    else if (wanted == NodeResultInt32)
        SET(Int32)(l, result);
    else if (wanted == NodeResultInt52)
        SET(StrictInt52)(l, result);
    else
        SET(JSValue)(l, result);
}
static void multiPutToList(L *l, MultiByVal *m, uint8_t indexing)
{
    FTLOutput *o = &l->out;
    LValue storage = OUT(loadPtrAt)(o, m->base, AT(JSObject_butterfly)), isOutOfBounds = OUT(aboveOrEqual)(o, m->index, OUT(load32At)(o, storage, AT(Butterfly_publicLength)));
    if (DFGArrayMode_isInBounds(m->mode))
        EXIT_IF(OutOfBounds, isOutOfBounds);
    else
        contiguousPutByValOutOfBounds(l, m->mode, isStrict(m->node) ? operationIDPutByValBeyondArrayBoundsStrict : operationIDPutByValBeyondArrayBoundsSloppy, m->base, storage, m->index, m->value, m->continuation);
    B3TypedPointer at = element(l, heapOf(l, indexing), storage, m->index, m->indexEdge);
    if ((indexing & IndexingShapeMask) == DoubleShape)
        OUT(storeDouble)(o, OUT(intToDouble)(o, OUT(castToInt32)(o, m->value)), at);
    else
        OUT(store64)(o, m->value, at);
    OUT(jump)(o, m->continuation);
}
static void multiPutToView(L *l, MultiByVal *m, DFGArrayType type, LValue storage)
{
    FTLLowerDFGToB3_storeInt32ToView(l, storage, m->index, OUT(castToInt32)(&l->out, m->value), type);
    OUT(jump)(&l->out, m->continuation);
}
FTL_NODE(MultiPutByVal)
{
    MultiByVal m = beginMultiByVal(l, node);
    const DFGEdge value = childOf(l, node, 2);
    m.value = LOW(JSValueManual)(l, value);
    FTL_TYPE_CHECK(FTL_jsValueValue(m.value), value, SpecInt32Only, FTLLowerDFGToB3_isNotInt32(l, m.value, SpecFullTop));
    m.mode = DFGArrayMode_modeForPut(m.mode);
    eachKind(l, &m, IsArray | IndexingShapeMask | CopyOnWrite, multiPutToList, multiPutToView);
    keepAlive(l, m.base);
}
