/// Lists that are born, in the lowering from the graph of the DFG to B3: literals, sizes, copies out of `...`, the rest of the arguments. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "FTLLowerArrays.h"
#include "FTLLowerSupport.h"
#include "heap.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define LOW(name) FTLLowerDFGToB3_low##name
#define SET(name) FTLLowerDFGToB3_set##name
#define OUT(name) FTLOutput_##name
#define AT(name) (&l->heaps->name)

Structure *VM_cellButterflyStructure(VM *vm, uint8_t indexingMode), *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingMode),
    *JSGlobalObject_originalRestParameterStructure(JSGlobalObject *ctx);
extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
enum {
    ArrayWithContiguousMode = IsArray | ContiguousShape, ArrayWithArrayStorageMode = IsArray | ArrayStorageShape, CopyOnWriteArrayWithContiguousMode = IsArray | ContiguousShape | CopyOnWrite,
    maxStorageVectorLength = IndexingHeader_maximumLength - (int)(sizeof(ArrayStorage) / sizeof(JSValue)), cellButterflyData = (int)offsetof(JSCellButterfly, values),
};

static FTLWeightedTarget rarely(LBasicBlock b) { return FTLWeightedTarget_rarely(b); }
static FTLWeightedTarget usually(LBasicBlock b) { return FTLWeightedTarget_usually(b); }
static FTLWeightedTarget unsure(LBasicBlock b) { return FTLWeightedTarget_unsure(b); }
static DFGEdge childOf(L *l, const DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(l->graph, node, i); }
static uint32_t countOf(L *l, DFGNode *node)
{
    uint32_t count;
    DFGGraph_children(l->graph, node, &count);
    return count;
}
static LValue int32(L *l, int64_t v) { return OUT(constInt32)(&l->out, (int32_t)v); }
static LValue realm(L *l) { return SELF(weakPointer)(l, (JSCell *)SELF(globalObject)(l)); }
static bool hasAnyArrayStorage(uint8_t indexing) { return (indexing & IndexingShapeMask) >= ArrayStorageShape; }
static Structure *arrayStructure(L *l, uint8_t indexing) { return DFGGraph_registerStructure(l->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(SELF(globalObject)(l), indexing)); }
/// A realm that has a bad time gives lists in ArrayStorage, whatever is asked.
static bool isPlain(const Structure *structure) { return !hasAnyArrayStorage(Structure_indexingType(structure)); }
static bool isWatchingHavingABadTime(L *l)
{
    JSGlobalObject *ctx = SELF(globalObject)(l);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet);
}
static LValue toButterfly(L *l, LValue immutableButterfly) { return OUT(add)(&l->out, immutableButterfly, OUT(constInt64)(&l->out, cellButterflyData)); }
static B3TypedPointer place(L *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index) { return OUT(baseIndex)(&l->out, heap, storage, index, ValueEmpty, 0); }
static LValue bitsOf(L *l, JSValue v) { return OUT(constInt64)(&l->out, (int64_t)v); }

FTL_NODE(NewArray)
{
    FTLOutput *o = &l->out;
    const uint32_t count = countOf(l, node);
    for (uint32_t i = 0; i < count; i++)
        SELF(speculateEdge)(l, childOf(l, node, i));
    const uint8_t indexing = DFGNode_indexingType(node);
    const bool isDouble = (indexing & IndexingShapeMask) == DoubleShape;
    Structure *structure = arrayStructure(l, indexing);
    if (isPlain(structure)) {
        const uint32_t hint = DFGNode_vectorLengthHint(node);
        FTL_ASSERT(hint >= count);
        const FTLArrayValues list = SELF(allocateUninitializedContiguousJSArray)(l, int32(l, count), int32(l, hint), structure);
        for (uint32_t i = 0; i < count; i++) {
            const DFGEdge e = childOf(l, node, i);
            FTL_ASSERT((indexing & IndexingShapeMask) >= Int32Shape);
            if (isDouble)
                OUT(storeDouble)(o, LOW(Double)(l, e), OUT(address)(o, list.butterfly, B3IndexedAbstractHeap_at(AT(indexedDoubleProperties), i), 0));
            else
                OUT(store64)(o, LOW(JSValueManual)(l, e), OUT(address)(o, list.butterfly, B3IndexedAbstractHeap_at((indexing & IndexingShapeMask) == Int32Shape ? AT(indexedInt32Properties) : AT(indexedContiguousProperties), i), 0));
        }
        SET(JSValue)(l, list.array);
        SELF(mutatorFence)(l);
        return;
    }
    if (!count) {
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewEmptyArray, l->vmValue, SELF(weakStructure)(l, structure)));
        return;
    }
    EncodedJSValue *buffer = VM_scratchBufferForSize(l->graph->vm, count * sizeof(EncodedJSValue))->values;
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge e = childOf(l, node, i);
        OUT(store64)(o, isDouble ? SELF(boxDouble)(l, LOW(Double)(l, e)) : LOW(JSValueManual)(l, e), OUT(absolute)(o, buffer + i));
    }
    SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewArray, realm(l), SELF(weakStructure)(l, structure), OUT(constIntPtr)(o, buffer), OUT(constInt64)(o, count)));
}

/// A list around a butterfly that nobody may write to.
static LValue arrayOfButterfly(L *l, Structure *structure, LValue immutableButterfly, LValue butterfly)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o), lastNext = OUT(insertNewBlocksBefore)(o, slowPath);
    FTLValueFromBlock results[2];
    results[1] = OUT(anchor)(o, SELF(allocateObjectOfSize)(l, sizeof(JSObject), SELF(weakStructure)(l, structure), butterfly, slowPath));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, slowPath, continuation);
    results[0] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, NewArrayBuffer, l->vmValue, SELF(weakStructure)(l, structure), immutableButterfly));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(mutatorFence)(l);
    return OUT(phi)(o, B3_Int64, 2, results);
}
FTL_NODE(NewArrayBuffer)
{
    Structure *structure = arrayStructure(l, DFGNode_indexingMode(node));
    const DFGFrozenValue *list = (const DFGFrozenValue *)(uintptr_t)node->opInfo;
    LValue immutableButterfly = SELF(frozenPointer)(l, list);
    if (!isPlain(structure)) {
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewArrayBuffer, l->vmValue, SELF(weakStructure)(l, structure), immutableButterfly));
        return;
    }
    SET(JSValue)(l, arrayOfButterfly(l, structure, immutableButterfly, OUT(constIntPtr)(&l->out, (const char *)(uintptr_t)list->value + cellButterflyData)));
}

FTL_NODE(NewArrayWithSize)
{
    FTLOutput *o = &l->out;
    LValue publicLength = LOW(Int32)(l, FTL_CHILD1);
    const uint8_t indexing = DFGNode_indexingType(node);
    Structure *structure = arrayStructure(l, indexing);
    if (isPlain(structure)) {
        SET(JSValue)(l, SELF(allocateJSArray)(l, publicLength, publicLength, SELF(weakStructure)(l, structure), int32(l, indexing), true, true).array);
        SELF(mutatorFence)(l);
        return;
    }
    LValue chosen = OUT(select)(o, OUT(aboveOrEqual)(o, publicLength, int32(l, MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH)), SELF(weakStructure)(l, arrayStructure(l, ArrayWithArrayStorageMode)), SELF(weakStructure)(l, structure));
    SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewArrayWithSize, realm(l), chosen, publicLength, o->intPtrZero));
}
FTL_NODE(NewArrayWithSizeAndStructure)
{
    LValue publicLength = LOW(Int32)(l, FTL_CHILD1);
    Structure *structure = DFGNode_structure(node);
    SELF(speculate)(l, ExitKind_OutOfBounds, FTL_NO_VALUE, NULL, OUT(aboveOrEqual)(&l->out, publicLength, int32(l, MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH)));
    SET(JSValue)(l, SELF(allocateJSArray)(l, publicLength, publicLength, SELF(weakStructure)(l, structure), int32(l, Structure_indexingType(structure)), true, false).array);
    SELF(mutatorFence)(l);
}
FTL_NODE(NewButterflyWithSize)
{
    FTLOutput *o = &l->out;
    FTL_ASSERT(isWatchingHavingABadTime(l) && !(DFGNode_indexingMode(node) & CopyOnWrite));
    LValue publicLength = LOW(Int32)(l, FTL_CHILD1), hint = int32(l, DFGNode_vectorLengthHint(node));
    LValue vectorLength = OUT(select)(o, OUT(aboveOrEqual)(o, publicLength, hint), publicLength, hint);
    SET(Storage)(l, SELF(allocateButterfly)(l, int32(l, DFGNode_indexingType(node)), o->int32Zero, publicLength, vectorLength, true));
}
FTL_NODE(NewArrayWithButterfly)
{
    FTL_ASSERT(isWatchingHavingABadTime(l) && !hasAnyArrayStorage(DFGNode_indexingType(node)));
    LValue publicLength = LOW(Int32)(l, FTL_CHILD1), butterfly = LOW(Storage)(l, FTL_CHILD2);
    SET(JSValue)(l, SELF(allocateJSArrayWithButterfly)(l, DFGNode_indexingType(node), publicLength, butterfly));
    SELF(mutatorFence)(l);
}

/// AssemblyHelpers::argumentsStart: the argument behind `this`.
static VirtualRegister argumentsStart(const InlineCallFrame *frame)
{
    if (!frame)
        return CallFrameSlot_firstArgument;
    return frame->argumentsWithFixupCount <= 1 ? virtualRegisterForLocal(0) : frame->argumentsWithFixup[1].source.virtualReg;
}
static LValue getArgumentsStart(L *l, const InlineCallFrame *frame) { return SELF(addressFor)(l, argumentsStart(frame)).value; }
LValue SELF(getSpreadLengthFromInlineCallFrame)(L *l, const InlineCallFrame *frame, uint32_t skip)
{
    FTLOutput *o = &l->out;
    if (frame && !InlineCallFrame_isVarargs(frame)) {
        const uint32_t known = frame->argumentCountIncludingThis - 1;
        return int32(l, known >= skip ? known - skip : 0);
    }
    const VirtualRegister counter = frame ? frame->argumentCountRegister : (VirtualRegister)CallFrameSlot_argumentCountIncludingThis;
    LValue length = OUT(sub)(o, OUT(load32)(o, SELF(lowWordFor)(l, counter)), o->int32One);
    if (!skip)
        return length;
    FTL_ASSERT(skip < (uint32_t)INT32_MIN);
    LValue fixed = OUT(sub)(o, length, int32(l, skip));
    return OUT(select)(o, OUT(greaterThanOrEqual)(o, fixed, o->int32Zero), fixed, o->int32Zero);
}
FTL_NODE(CreateRest)
{
    FTLOutput *o = &l->out;
    const InlineCallFrame *frame = l->origin.semantic.inlineCallFrame;
    const uint32_t skip = (uint32_t)node->opInfo;
    LValue length = SELF(getSpreadLengthFromInlineCallFrame)(l, frame, skip);
    if (!isWatchingHavingABadTime(l)) {
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, CreateRest, realm(l), getArgumentsStart(l, frame), int32(l, skip), length));
        return;
    }
    LBasicBlock loopStart = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    const FTLArrayValues list = SELF(allocateUninitializedContiguousJSArray)(l, length, length, arrayStructure(l, ArrayWithContiguousMode));
    const FTLValueFromBlock startLength = OUT(anchor)(o, length);
    LValue region = OUT(add)(o, getArgumentsStart(l, frame), OUT(constInt64)(o, (int64_t)sizeof(JSValue) * skip));
    OUT(branch)(o, OUT(equal)(o, length, o->int32Zero), unsure(continuation), unsure(loopStart));
    LBasicBlock lastNext = OUT(appendTo)(o, loopStart, continuation);
    LValue offset = OUT(phi)(o, B3_Int32, 1, &startLength), current = OUT(sub)(o, offset, o->int32One);
    OUT(addIncomingToPhi)(offset, OUT(anchor)(o, current));
    LValue index = OUT(zeroExtPtr)(o, current);
    OUT(store64)(o, OUT(load64)(o, place(l, AT(variables), region, index)), place(l, AT(indexedContiguousProperties), list.butterfly, index));
    OUT(branch)(o, OUT(equal)(o, current, o->int32Zero), unsure(continuation), unsure(loopStart));
    OUT(appendTo)(o, continuation, lastNext);
    SELF(mutatorFence)(l);
    SET(JSValue)(l, list.array);
}

/// The cell of a spread with both lengths, without elements; `array` is the cell.
static FTLArrayValues allocateCellButterfly(L *l, LValue length, LBasicBlock slowPath)
{
    FTLOutput *o = &l->out;
    LValue size = OUT(add)(o, OUT(shl)(o, OUT(zeroExtPtr)(o, length), int32(l, 3)), OUT(constInt64)(o, cellButterflyData));
    LValue cell = SELF(allocateVariableSizedCell)(l, size, VM_cellButterflyStructure(l->graph->vm, CopyOnWriteArrayWithContiguousMode), slowPath), storage = toButterfly(l, cell);
    OUT(store32At)(o, length, storage, AT(Butterfly_vectorLength));
    OUT(store32At)(o, length, storage, AT(Butterfly_publicLength));
    return (FTLArrayValues){ cell, storage };
}
/// One loop from the first element to the last, in the block that is open; ends with the branch to `continuation`. A hole becomes undefined.
static void copyLoop(L *l, LBasicBlock loop, LBasicBlock continuation, FTLValueFromBlock start, LValue butterfly, LValue length, LValue storage, bool isDouble)
{
    FTLOutput *o = &l->out;
    LValue index = OUT(phi)(o, B3_Int64, 1, &start), value;
    if (isDouble) {
        LValue number = OUT(loadDouble)(o, place(l, AT(indexedDoubleProperties), butterfly, index));
        value = OUT(select)(o, OUT(doubleNotEqualOrUnordered)(o, number, number), bitsOf(l, ValueUndefined), SELF(boxDouble)(l, number));
    } else {
        LValue at = OUT(add)(o, butterfly, OUT(shl)(o, index, int32(l, 3)));
        LValue item = OUT(load64)(o, OUT(addressIn)(o, AT(root), at, 0));
        value = OUT(select)(o, OUT(isZero64)(o, item), bitsOf(l, ValueUndefined), item);
    }
    OUT(store64)(o, value, place(l, AT(indexedContiguousProperties), storage, index));
    LValue next = OUT(add)(o, index, OUT(constInt64)(o, 1));
    OUT(addIncomingToPhi)(index, OUT(anchor)(o, next));
    OUT(branch)(o, OUT(below)(o, next, OUT(zeroExtPtr)(o, length)), unsure(loop), unsure(continuation));
}
static LValue spreadArray(L *l, LValue argument)
{
    FTLOutput *o = &l->out;
    LBasicBlock copyOnWriteCheck = OUT(newBlock)(o), propagation = OUT(newBlock)(o), preLoop = OUT(newBlock)(o), fastPath = OUT(newBlock)(o), loopSelection = OUT(newBlock)(o), contiguousLoop = OUT(newBlock)(o),
        doubleLoop = OUT(newBlock)(o), slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[3];
    LValue mode = OUT(load8ZeroExt32At)(o, argument, AT(JSCell_indexingTypeAndMisc)), shape = OUT(bitAnd)(o, mode, int32(l, IndexingShapeMask));
    OUT(branch)(o, OUT(belowOrEqual)(o, OUT(sub)(o, shape, int32(l, Int32Shape)), int32(l, ContiguousShape - Int32Shape)), unsure(copyOnWriteCheck), unsure(slowPath));
    LBasicBlock lastNext = OUT(appendTo)(o, copyOnWriteCheck, propagation);
    LValue butterfly = OUT(loadPtrAt)(o, argument, AT(JSObject_butterfly));
    OUT(branch)(o, OUT(equal)(o, OUT(bitAnd)(o, mode, int32(l, IndexingModeMask)), int32(l, CopyOnWriteArrayWithContiguousMode)), unsure(propagation), unsure(preLoop));
    OUT(appendTo)(o, propagation, preLoop);
    results[0] = OUT(anchor)(o, OUT(add)(o, butterfly, OUT(constInt64)(o, -(int64_t)cellButterflyData)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, preLoop, fastPath);
    LValue length = OUT(load32NonNegativeAt)(o, butterfly, AT(Butterfly_publicLength));
    OUT(branch)(o, OUT(above)(o, length, int32(l, maxStorageVectorLength)), rarely(slowPath), usually(fastPath));
    OUT(appendTo)(o, fastPath, loopSelection);
    const FTLArrayValues made = allocateCellButterfly(l, length, slowPath);
    results[1] = OUT(anchor)(o, made.array);
    const FTLValueFromBlock startOfContiguous = OUT(anchor)(o, OUT(constInt64)(o, 0)), startOfDouble = OUT(anchor)(o, OUT(constInt64)(o, 0));
    OUT(branch)(o, OUT(isZero32)(o, length), unsure(continuation), unsure(loopSelection));
    OUT(appendTo)(o, loopSelection, contiguousLoop);
    OUT(branch)(o, OUT(equal)(o, shape, int32(l, DoubleShape)), unsure(doubleLoop), unsure(contiguousLoop));
    OUT(appendTo)(o, contiguousLoop, doubleLoop);
    copyLoop(l, contiguousLoop, continuation, startOfContiguous, butterfly, length, made.butterfly, false);
    OUT(appendTo)(o, doubleLoop, slowPath);
    copyLoop(l, doubleLoop, continuation, startOfDouble, butterfly, length, made.butterfly, true);
    OUT(appendTo)(o, slowPath, continuation);
    results[2] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, SpreadFastArray, realm(l), argument));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    LValue result = OUT(phi)(o, B3_Int64, 3, results);
    SELF(mutatorFence)(l);
    return result;
}
static LValue spreadSet(L *l, DFGEdge set, LValue argument)
{
    FTLOutput *o = &l->out;
    LBasicBlock storageCheck = OUT(newBlock)(o), obsoleteCheck = OUT(newBlock)(o), deletedCheck = OUT(newBlock)(o), sizeCheck = OUT(newBlock)(o), allocation = OUT(newBlock)(o), loop = OUT(newBlock)(o),
        slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2];
    B3IndexedAbstractHeap *elements = AT(indexedContiguousProperties);
    OUT(jump)(o, DFGGraph_tryWatchSetIteratorProtocol(l->graph, DFGEdge_node(set), SELF(abstractValue)(l, set)) ? storageCheck : slowPath);
    LBasicBlock lastNext = OUT(appendTo)(o, storageCheck, obsoleteCheck);
    LValue storage = OUT(loadPtrAt)(o, argument, AT(JSSet_storage));
    OUT(branch)(o, OUT(isNull)(o, storage), rarely(slowPath), usually(obsoleteCheck));
    OUT(appendTo)(o, obsoleteCheck, deletedCheck);
    LValue from = toButterfly(l, storage), alive = OUT(load64)(o, place(l, elements, from, OUT(constInt64)(o, JSOrderedHashTable_aliveEntryCountIndex)));
    OUT(branch)(o, SELF(isNotInt32)(l, alive, SpecFullTop), rarely(slowPath), usually(deletedCheck));
    OUT(appendTo)(o, deletedCheck, sizeCheck);
    LValue length = SELF(unboxInt32)(l, alive), deleted = OUT(load32)(o, place(l, elements, from, OUT(constInt64)(o, JSOrderedHashTable_deletedEntryCountIndex)));
    OUT(branch)(o, OUT(isZero32)(o, deleted), usually(sizeCheck), rarely(slowPath));
    OUT(appendTo)(o, sizeCheck, allocation);
    OUT(branch)(o, OUT(above)(o, length, int32(l, maxStorageVectorLength)), rarely(slowPath), usually(allocation));
    OUT(appendTo)(o, allocation, loop);
    const FTLArrayValues made = allocateCellButterfly(l, length, slowPath);
    results[0] = OUT(anchor)(o, made.array);
    LValue table = OUT(add)(o, int32(l, JSOrderedHashTable_hashTableStartIndex), OUT(load32)(o, place(l, elements, from, OUT(constInt64)(o, JSOrderedHashTable_capacityIndex))));
    const FTLValueFromBlock start = OUT(anchor)(o, OUT(constInt64)(o, 0));
    OUT(branch)(o, OUT(isZero32)(o, length), unsure(continuation), unsure(loop));
    OUT(appendTo)(o, loop, slowPath);
    static_assert(JSSet_EntrySize == 2, "key and chain");
    LValue index = OUT(phi)(o, B3_Int64, 1, &start), source = OUT(add)(o, OUT(zeroExtPtr)(o, table), OUT(shl)(o, index, o->int32One));
    OUT(store64)(o, OUT(load64)(o, place(l, elements, from, source)), place(l, elements, made.butterfly, index));
    LValue next = OUT(add)(o, index, OUT(constInt64)(o, 1));
    OUT(addIncomingToPhi)(index, OUT(anchor)(o, next));
    OUT(branch)(o, OUT(below)(o, next, OUT(zeroExtPtr)(o, length)), unsure(loop), unsure(continuation));
    OUT(appendTo)(o, slowPath, continuation);
    results[1] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, SpreadSet, realm(l), argument));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    LValue result = OUT(phi)(o, B3_Int64, 2, results);
    SELF(mutatorFence)(l);
    return result;
}
/// Copies `size` values behind the elements that are there and gives the index behind them.
static LValue copyElements(L *l, B3IndexedAbstractHeap *sourceHeap, LValue from, LValue size, LValue storage, LValue index)
{
    FTLOutput *o = &l->out;
    LBasicBlock loop = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    const FTLValueFromBlock fromStart = OUT(anchor)(o, OUT(constInt64)(o, 0)), toStart = OUT(anchor)(o, index);
    FTLValueFromBlock ends[2] = { OUT(anchor)(o, index) };
    OUT(branch)(o, OUT(isZero64)(o, size), unsure(continuation), unsure(loop));
    LBasicBlock lastNext = OUT(appendTo)(o, loop, continuation);
    LValue to = OUT(phi)(o, B3_Int64, 1, &toStart), at = OUT(phi)(o, B3_Int64, 1, &fromStart);
    OUT(store64)(o, OUT(load64)(o, place(l, sourceHeap, from, at)), place(l, AT(indexedContiguousProperties), storage, to));
    LValue nextTo = OUT(add)(o, to, OUT(constInt64)(o, 1)), nextAt = OUT(add)(o, at, OUT(constInt64)(o, 1));
    ends[1] = OUT(anchor)(o, nextTo);
    OUT(addIncomingToPhi)(at, OUT(anchor)(o, nextAt));
    OUT(addIncomingToPhi)(to, OUT(anchor)(o, nextTo));
    OUT(branch)(o, OUT(below)(o, nextAt, size), unsure(loop), unsure(continuation));
    OUT(appendTo)(o, continuation, lastNext);
    return OUT(phi)(o, B3_Int64, 2, ends);
}
static LValue copySpread(L *l, LValue immutableButterfly, LValue storage, LValue index)
{
    LValue from = toButterfly(l, immutableButterfly);
    return copyElements(l, AT(indexedContiguousProperties), from, OUT(zeroExtPtr)(&l->out, OUT(load32At)(&l->out, from, AT(Butterfly_publicLength))), storage, index);
}
static LValue copyRest(L *l, const DFGNode *rest, LValue length, LValue storage, LValue index)
{
    LValue from = SELF(addressFor)(l, argumentsStart(frameOf(rest)) + (int32_t)skippedByRest(rest)).value;
    return copyElements(l, AT(variables), from, length, storage, index);
}
/// The list behind a spread, if neither was made: a PhantomNewArrayBuffer or a PhantomCreateRest.
static const DFGNode *eliminatedList(DFGEdge spread)
{
    const DFGNode *node = DFGEdge_node(spread);
    return node->op == DFG_PhantomSpread ? DFGEdge_node(node->children.child[0]) : NULL;
}
static LValue copyEliminated(L *l, const DFGNode *list, LValue storage, LValue index)
{
    FTLOutput *o = &l->out;
    if (list->op == DFG_PhantomCreateRest)
        return copyRest(l, list, OUT(zeroExtPtr)(o, SELF(getSpreadLengthFromInlineCallFrame)(l, frameOf(list), skippedByRest(list))), storage, index);
    const JSCellButterfly *constants = constantButterfly(list);
    for (uint32_t i = 0; i < constants->header.publicLength; i++)
        OUT(store64)(o, bitsOf(l, butterflyValueAt(constants, i)), OUT(baseIndex)(o, AT(indexedContiguousProperties), storage, index, ValueEmpty, (int32_t)i * 8));
    return OUT(add)(o, index, OUT(constInt64)(o, constants->header.publicLength));
}
static LValue createImmutableButterfly(L *l, LValue length) { return FTL_VM_CALL(l, B3_Int64, CreateImmutableButterfly, realm(l), length); }
/// createContiguousImmutableButterflyFromPhantomNewArrayBuffer().
static LValue butterflyOfConstants(L *l, const DFGNode *literal)
{
    FTLOutput *o = &l->out;
    const JSCellButterfly *list = constantButterfly(literal);
    const uint32_t length = list->header.publicLength;
    if ((list->cell.indexingTypeAndMisc & IndexingShapeMask) == ContiguousShape)
        return SELF(frozenPointer)(l, DFGNode_cellOperand(literal));
    LBasicBlock slowAllocation = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTL_ASSERT(length <= maxStorageVectorLength);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, allocateCellButterfly(l, int32(l, length), slowAllocation).array) };
    OUT(jump)(o, continuation);
    LBasicBlock lastNext = OUT(appendTo)(o, slowAllocation, continuation);
    results[1] = OUT(anchor)(o, createImmutableButterfly(l, int32(l, length)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    LValue cell = OUT(phi)(o, B3_Int64, 2, results), storage = toButterfly(l, cell);
    for (uint32_t i = 0; i < length; i++)
        OUT(store64)(o, bitsOf(l, butterflyValueAt(list, i)), OUT(baseIndex)(o, AT(indexedContiguousProperties), storage, OUT(constInt64)(o, i), JSValue_fromInt32((int32_t)i), 0));
    SELF(mutatorFence)(l);
    return cell;
}
/// createContiguousImmutableButterflyFromPhantomCreateRest().
static LValue butterflyOfRest(L *l, const DFGNode *rest)
{
    FTLOutput *o = &l->out;
    LBasicBlock fastAllocation = OUT(newBlock)(o), slowAllocation = OUT(newBlock)(o), copy = OUT(newBlock)(o);
    LValue length = SELF(getSpreadLengthFromInlineCallFrame)(l, frameOf(rest), skippedByRest(rest));
    OUT(branch)(o, OUT(above)(o, length, int32(l, maxStorageVectorLength)), rarely(slowAllocation), usually(fastAllocation));
    LBasicBlock lastNext = OUT(appendTo)(o, fastAllocation, slowAllocation);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, allocateCellButterfly(l, length, slowAllocation).array) };
    OUT(jump)(o, copy);
    OUT(appendTo)(o, slowAllocation, copy);
    results[1] = OUT(anchor)(o, createImmutableButterfly(l, length));
    OUT(jump)(o, copy);
    OUT(appendTo)(o, copy, lastNext);
    LValue cell = OUT(phi)(o, B3_Int64, 2, results);
    copyRest(l, rest, OUT(zeroExtPtr)(o, length), toButterfly(l, cell), OUT(constInt64)(o, 0));
    SELF(mutatorFence)(l);
    return cell;
}
static LValue butterflyOfEliminated(L *l, const DFGNode *list)
{
    FTL_ASSERT(list->op == DFG_PhantomNewArrayBuffer || list->op == DFG_PhantomCreateRest);
    return list->op == DFG_PhantomNewArrayBuffer ? butterflyOfConstants(l, list) : butterflyOfRest(l, list);
}
FTL_NODE(Spread)
{
    const DFGEdge e = FTL_CHILD1;
    const DFGNodeType from = (DFGNodeType)DFGEdge_node(e)->op;
    if (from == DFG_PhantomNewArrayBuffer || from == DFG_PhantomCreateRest) {
        FTL_ASSERT(isWatchingHavingABadTime(l));
        SET(JSValue)(l, butterflyOfEliminated(l, DFGEdge_node(e)));
        return;
    }
    LValue argument = LOW(Cell)(l, e), result;
    if (DFGEdge_useKind(e) == ArrayUse || DFGEdge_useKind(e) == SetObjectUse)
        SELF(speculateEdge)(l, e);
    if (DFGEdge_useKind(e) == ArrayUse && DFGGraph_tryWatchArrayIteratorProtocol(l->graph, DFGEdge_node(e), SELF(abstractValue)(l, e)))
        result = spreadArray(l, argument);
    else if (DFGEdge_useKind(e) == SetObjectUse)
        result = spreadSet(l, e, argument);
    else
        result = FTL_VM_CALL(l, B3_Int64, SpreadGeneric, realm(l), argument);
    SET(JSValue)(l, result);
}

static void overflows(L *l, B3CheckValue *check) { SELF(blessSpeculation)(l, check, ExitKind_Overflow, FTL_NO_VALUE, NULL, l->origin); }
FTL_NODE(NewArrayWithSpread)
{
    FTLOutput *o = &l->out;
    const BitVector *isSpread = (const BitVector *)(uintptr_t)node->opInfo;
    const uint32_t count = countOf(l, node);
    if (!isWatchingHavingABadTime(l)) {
        FTL_ASSERT(count);
        EncodedJSValue *buffer = VM_scratchBufferForSize(l->graph->vm, count * sizeof(EncodedJSValue))->values;
        for (uint32_t i = 0; i < count; i++) {
            const DFGEdge use = childOf(l, node, i);
            OUT(store64)(o, BitVector_get(isSpread, i) ? LOW(Cell)(l, use) : LOW(JSValue)(l, use), OUT(absolute)(o, buffer + i));
        }
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewArrayWithSpreadSlow, realm(l), OUT(constIntPtr)(o, buffer), int32(l, count)));
        return;
    }
    if (count == 1 && BitVector_get(isSpread, 0)) {
        const DFGNode *list = eliminatedList(childOf(l, node, 0));
        LValue immutableButterfly = list ? butterflyOfEliminated(l, list) : LOW(Cell)(l, childOf(l, node, 0));
        SET(JSValue)(l, arrayOfButterfly(l, arrayStructure(l, CopyOnWriteArrayWithContiguousMode), immutableButterfly, toButterfly(l, immutableButterfly)));
        return;
    }
    uint64_t startLength = 0;
    for (uint32_t i = 0; i < count; i++) {
        const DFGNode *list = BitVector_get(isSpread, i) ? eliminatedList(childOf(l, node, i)) : NULL;
        startLength += !BitVector_get(isSpread, i) ? 1 : list && list->op == DFG_PhantomNewArrayBuffer ? constantButterfly(list)->header.publicLength : 0;
    }
    if (startLength > INT32_MAX) {
        SELF(terminate)(l, ExitKind_Overflow);
        return;
    }
    LValue length = int32(l, startLength);
    for (uint32_t i = 0; i < count; i++) {
        if (!BitVector_get(isSpread, i))
            continue;
        const DFGNode *list = eliminatedList(childOf(l, node, i));
        if (list && list->op == DFG_PhantomNewArrayBuffer)
            continue;
        LValue more = list ? SELF(getSpreadLengthFromInlineCallFrame)(l, frameOf(list), skippedByRest(list)) : OUT(load32At)(o, toButterfly(l, LOW(Cell)(l, childOf(l, node, i))), AT(Butterfly_publicLength));
        B3CheckValue *check = OUT(speculateAdd)(o, length, more);
        overflows(l, check);
        length = (LValue)check;
    }
    overflows(l, OUT(speculate)(o, OUT(aboveOrEqual)(o, length, int32(l, MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH))));
    const FTLArrayValues list = SELF(allocateUninitializedContiguousJSArray)(l, length, length, DFGGraph_registerStructure(l->graph, JSGlobalObject_originalArrayStructureForIndexingType(SELF(globalObject)(l), ArrayWithContiguousMode)));
    LValue index = OUT(constInt64)(o, 0);
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge use = childOf(l, node, i);
        if (BitVector_get(isSpread, i)) {
            const DFGNode *eliminated = eliminatedList(use);
            index = eliminated ? copyEliminated(l, eliminated, list.butterfly, index) : copySpread(l, LOW(Cell)(l, use), list.butterfly, index);
            continue;
        }
        OUT(store64)(o, LOW(JSValue)(l, use), place(l, AT(indexedContiguousProperties), list.butterfly, index));
        index = OUT(add)(o, index, OUT(constInt64)(o, 1));
    }
    SELF(mutatorFence)(l);
    SET(JSValue)(l, list.array);
}
