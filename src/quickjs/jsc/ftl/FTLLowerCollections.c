/// The nodes of maps, sets, weak maps, internal fields, promises, generators, dates and `for in` in FTL's lowering. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "dfg_phases.h"
#include "FTLLowerSupport.h"
#include "executable.h"
#include "operations.h"
#include "thunks.h"

#include "FTLLowerArrays.h"

typedef FTLLowerDFGToB3 L;
#define HEAP(name) (&l->heaps->name)
#define OUT(name, ...) FTLOutput_##name(&l->out __VA_OPT__(,) __VA_ARGS__)
#define SELF(name, ...) FTLLowerDFGToB3_##name(l __VA_OPT__(,) __VA_ARGS__)
#define NUM(n) OUT(constInt32, (int32_t)(n))
#define NUM64(n) OUT(constInt64, (int64_t)(n))
#define USUALLY(b) FTLWeightedTarget_usually(b)
#define RARELY(b) FTLWeightedTarget_rarely(b)
#define UNSURE(b) FTLWeightedTarget_unsure(b)
#define PHI(type, ...) OUT(phi, type, (uint32_t)(sizeof((FTLValueFromBlock[]){ __VA_ARGS__ }) / sizeof(FTLValueFromBlock)), (FTLValueFromBlock[]){ __VA_ARGS__ })
#define USE(e) DFGEdge_useKind(e)
#define VAR_CHILD(n) *DFGGraph_varArgChild(l->graph, node, n)

static B3Type pairType(L *l) { return B3Procedure_addTuple(l->proc, (B3Type[]){ B3_Int64, B3_Int64 }, 2); }
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }
static LValue realmOf(L *l) { return SELF(weakPointer, (JSCell *)(void *)SELF(globalObject)); }
static LBasicBlock block(L *l) { return OUT(newBlock); }

static const B3AbstractHeap *fieldHeap(L *l, const DFGNode *node) { return B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), (intptr_t)(uint32_t)node->opInfo); }
/// unboxNumberAsDouble(): a double, or a whole number; it leaves if it is neither.
static LValue unboxNumberAsDouble(L *l, LValue boxed, DFGNode *node)
{
    LBasicBlock nanCase = block(l), intCase = block(l), nonIntCase = block(l), continuation = block(l), lastNext = OUT(insertNewBlocksBefore, nanCase);
    LValue number = SELF(unboxDouble, boxed, NULL);
    FTLValueFromBlock fast = OUT(anchor, number);
    OUT(branch, OUT(doubleEqual, number, number), USUALLY(continuation), RARELY(nanCase));
    OUT(appendTo, nanCase, intCase);
    OUT(branch, SELF(isInt32, boxed, SpecFullTop), UNSURE(intCase), UNSURE(nonIntCase));
    OUT(appendTo, intCase, nonIntCase);
    FTLValueFromBlock whole = OUT(anchor, OUT(intToDouble, SELF(unboxInt32, boxed)));
    OUT(jump, continuation);
    OUT(appendTo, nonIntCase, continuation);
    SELF(speculate, ExitKind_BadType, FTL_NO_VALUE, node, SELF(isNotNumber, boxed, SpecFullTop));
    FTLValueFromBlock nan = OUT(anchor, number);
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    return PHI(B3_Double, fast, whole, nan);
}
FTL_NODE(GetInternalField)
{
    LValue base = SELF(lowCell, FTL_CHILD1), boxed = OUT(load64At, base, fieldHeap(l, node));
    if (hasDoubleResult(node)) {
        SELF(setDouble, unboxNumberAsDouble(l, boxed, node));
        return;
    }
    SELF(setJSValue, boxed);
}
FTL_NODE(PutInternalField)
{
    LValue base = SELF(lowCell, FTL_CHILD1);
    if (USE(FTL_CHILD2) == DoubleRepUse) {
        LValue value = SELF(lowDouble, FTL_CHILD2);
        if (DFGAbstractValue_couldBeType(SELF(abstractValue, FTL_CHILD2), SpecDoubleImpureNaN))
            value = OUT(purifyNaN, value);
        OUT(store64At, SELF(boxDouble, value), base, fieldHeap(l, node));
        return;
    }
    OUT(store64At, SELF(lowJSValue, FTL_CHILD2), base, fieldHeap(l, node));
}

/// The hash of the bits of a key, as rapidHashMix64() of JSOrderedHashTable.h.
static LValue rapidHashMix(L *l, LValue key)
{
    LValue a = OUT(bitXor, key, NUM64(INT64_C(0x2d358dccaa6c78a5))), b = OUT(bitXor, key, NUM64((int64_t)UINT64_C(0x8bb84b93962eacc9)));
    return OUT(castToInt32, OUT(bitXor, OUT(mul, a, b), OUT(uMulHigh, a, b)));
}
static LValue isRope(L *l, LValue fiber) { return OUT(testNonZeroPtr, fiber, NUM64(isRopeInPointer)); }
static LValue hashOfLetters(L *l, LValue letters) { return OUT(lShr, OUT(load32At, letters, HEAP(StringImpl_state)), NUM(StringImpl_flagCount)); }
static LValue mapHashString(L *l, LValue string)
{
    LBasicBlock nonEmptyStringCase = block(l), slowCase = block(l), continuation = block(l);
    LValue fiber = OUT(loadPtrAt, string, l->heaps->JSString_value);
    OUT(branch, isRope(l, fiber), RARELY(slowCase), USUALLY(nonEmptyStringCase));
    LBasicBlock lastNext = OUT(appendTo, nonEmptyStringCase, slowCase);
    LValue hash = hashOfLetters(l, fiber);
    FTLValueFromBlock fast = OUT(anchor, hash);
    OUT(branch, OUT(isZero32, hash), RARELY(slowCase), USUALLY(continuation));
    OUT(appendTo, slowCase, continuation);
    FTLValueFromBlock slow = OUT(anchor, FTL_VM_CALL(l, B3_Int32, MapHash, realmOf(l), string));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    return PHI(B3_Int32, fast, slow);
}
FTL_NODE(MapHash)
{
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use == BooleanUse || use == Int32Use || use == SymbolUse || use == ObjectUse) {
        LValue key = SELF(lowJSValueManual, FTL_CHILD1);
        SELF(speculateEdge, FTL_CHILD1);
        SELF(setInt32, rapidHashMix(l, key));
        return;
    }
    if (use == HeapBigIntUse) {
        LValue key = SELF(lowHeapBigInt, FTL_CHILD1);
        SELF(setInt32, FTL_VM_CALL(l, B3_Int32, MapHashHeapBigInt, l->vmValue, key));
        return;
    }
    if (use == StringUse) {
        SELF(setInt32, mapHashString(l, SELF(lowString, FTL_CHILD1)));
        return;
    }
    if (use == CellUse) {
        LBasicBlock stringCase = block(l), notString = block(l), bigIntCase = block(l), otherCase = block(l), continuation = block(l);
        LValue value = SELF(lowCell, FTL_CHILD1);
        OUT(branch, SELF(isString, value, SELF(provenType, FTL_CHILD1)), UNSURE(stringCase), UNSURE(notString));
        LBasicBlock lastNext = OUT(appendTo, stringCase, notString);
        FTLValueFromBlock ofString = OUT(anchor, mapHashString(l, value));
        OUT(jump, continuation);
        OUT(appendTo, notString, bigIntCase);
        OUT(branch, SELF(isHeapBigInt, value, SELF(provenType, FTL_CHILD1) & ~SpecString), RARELY(bigIntCase), USUALLY(otherCase));
        OUT(appendTo, bigIntCase, otherCase);
        FTLValueFromBlock ofBigInt = OUT(anchor, FTL_VM_CALL(l, B3_Int32, MapHashHeapBigInt, l->vmValue, value));
        OUT(jump, continuation);
        OUT(appendTo, otherCase, continuation);
        FTLValueFromBlock ofOther = OUT(anchor, rapidHashMix(l, value));
        OUT(jump, continuation);
        OUT(appendTo, continuation, lastNext);
        SELF(setInt32, PHI(B3_Int32, ofString, ofBigInt, ofOther));
        return;
    }
    FTL_ASSERT(use == UntypedUse);
    LValue value = SELF(lowJSValue, FTL_CHILD1);
    const SpeculatedType type = SELF(provenType, FTL_CHILD1);
    LBasicBlock isCellCase = block(l), slowCase = block(l), straightHash = block(l), isStringCase = block(l), notStringCase = block(l), nonEmptyStringCase = block(l), continuation = block(l);
    OUT(branch, SELF(isCell, value, type), UNSURE(isCellCase), UNSURE(straightHash));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, notStringCase);
    OUT(branch, SELF(isString, value, type & SpecCell), UNSURE(isStringCase), UNSURE(notStringCase));
    OUT(appendTo, notStringCase, isStringCase);
    OUT(branch, SELF(isHeapBigInt, value, type & SpecCell & ~SpecString), RARELY(slowCase), USUALLY(straightHash));
    OUT(appendTo, isStringCase, nonEmptyStringCase);
    LValue fiber = OUT(loadPtrAt, value, l->heaps->JSString_value);
    OUT(branch, isRope(l, fiber), RARELY(slowCase), USUALLY(nonEmptyStringCase));
    OUT(appendTo, nonEmptyStringCase, straightHash);
    LValue hash = hashOfLetters(l, fiber);
    FTLValueFromBlock ofLetters = OUT(anchor, hash);
    OUT(branch, OUT(isZero32, hash), RARELY(slowCase), USUALLY(continuation));
    OUT(appendTo, straightHash, slowCase);
    FTLValueFromBlock fast = OUT(anchor, rapidHashMix(l, value));
    OUT(jump, continuation);
    OUT(appendTo, slowCase, continuation);
    FTLValueFromBlock slow = OUT(anchor, FTL_VM_CALL(l, B3_Int32, MapHash, realmOf(l), value));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setInt32, PHI(B3_Int32, fast, slow, ofLetters));
}
FTL_NODE(NormalizeMapKey)
{
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LBasicBlock isCellCase = block(l), isBigIntCase = block(l), notCellCase = block(l), isNumberCase = block(l), notInt32Case = block(l), notNaNCase = block(l), convertibleCase = block(l), continuation = block(l);
    LBasicBlock lastNext = OUT(insertNewBlocksBefore, isCellCase);
    LValue key = SELF(lowJSValue, FTL_CHILD1);
    const SpeculatedType type = SELF(provenType, FTL_CHILD1);
    FTLValueFromBlock fast = OUT(anchor, key);
    OUT(branch, SELF(isNotCell, key, type), UNSURE(notCellCase), UNSURE(isCellCase));
    OUT(appendTo, isCellCase, isBigIntCase);
    OUT(branch, SELF(isNotHeapBigInt, key, type & SpecCell), USUALLY(continuation), RARELY(isBigIntCase));
    OUT(appendTo, isBigIntCase, notCellCase);
    FTLValueFromBlock ofBigInt = OUT(anchor, FTL_VM_CALL(l, B3_Int64, NormalizeMapKeyHeapBigInt, l->vmValue, key));
    OUT(jump, continuation);
    OUT(appendTo, notCellCase, isNumberCase);
    OUT(branch, SELF(isNotNumber, key, SpecFullTop), UNSURE(continuation), UNSURE(isNumberCase));
    OUT(appendTo, isNumberCase, notInt32Case);
    OUT(branch, SELF(isInt32, key, SpecFullTop), UNSURE(continuation), UNSURE(notInt32Case));
    OUT(appendTo, notInt32Case, notNaNCase);
    LValue number = SELF(unboxDouble, key, NULL);
    FTLValueFromBlock ofNaN = OUT(anchor, NUM64(JSValue_fromDouble(__builtin_nan(""))));
    OUT(branch, OUT(doubleNotEqualOrUnordered, number, number), UNSURE(continuation), UNSURE(notNaNCase));
    OUT(appendTo, notNaNCase, convertibleCase);
    LValue whole = OUT(doubleToInt32, number);
    FTLValueFromBlock ofDouble = OUT(anchor, key);
    OUT(branch, OUT(doubleNotEqualOrUnordered, number, OUT(intToDouble, whole)), UNSURE(continuation), UNSURE(convertibleCase));
    OUT(appendTo, convertibleCase, continuation);
    FTLValueFromBlock ofWhole = OUT(anchor, SELF(boxInt32, whole));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setJSValue, PHI(B3_Int64, fast, ofBigInt, ofNaN, ofDouble, ofWhole));
}

/// The storage of a map or a set as a list of values. `index` is a constant place or a number of 64 bits.
static LValue toButterfly(L *l, LValue storage) { return OUT(addPtr, storage, (intptr_t)offsetof(JSCellButterfly, values)); }
static B3TypedPointer placeIn(L *l, LValue values, LValue index) { return OUT(baseIndex, HEAP(indexedContiguousProperties), values, index, ValueEmpty, 0); }
static B3TypedPointer fixedPlace(L *l, LValue values, int32_t index) { return OUT(baseIndex, HEAP(indexedContiguousProperties), values, NUM64(index), JSValue_fromInt32(index), 0); }
static LValue capacityOf(L *l, LValue values) { return OUT(load32, fixedPlace(l, values, JSOrderedHashTable_capacityIndex)); }
static LValue times(L *l, LValue entry, bool isMap) { return OUT(add, entry, isMap ? OUT(shl, entry, NUM(1)) : entry); }
static int32_t entrySizeOf(bool isMap) { return isMap ? JSMap_EntrySize : JSSet_EntrySize; }
static bool isOfMap(const DFGNode *node) { return !(uint32_t)node->opInfo; }
static LValue lowMapOrSet(L *l, DFGEdge e)
{
    FTL_ASSERT(USE(e) == MapObjectUse || USE(e) == SetObjectUse);
    return USE(e) == MapObjectUse ? SELF(lowMapObject, e) : SELF(lowSetObject, e);
}
static LValue sentinelOf(L *l) { return OUT(constIntPtr, VM_orderedHashTableSentinel(l->graph->vm)); }
static LValue deletedOf(L *l) { return OUT(constIntPtr, VM_orderedHashTableDeletedValue(l->graph->vm)); }

typedef struct Search { LBasicBlock present, around, slow; } Search;
static void compareStrings(L *l, const Search *to, LValue key, LValue entry)
{
    LBasicBlock bothResolved = block(l), lettersDiffer = block(l);
    LValue ofKey = OUT(loadPtrAt, key, l->heaps->JSString_value), ofEntry = OUT(loadPtrAt, entry, l->heaps->JSString_value);
    OUT(branch, isRope(l, OUT(bitOr, ofKey, ofEntry)), RARELY(to->slow), USUALLY(bothResolved));
    OUT(appendToBlock, bothResolved);
    OUT(branch, OUT(equal, ofKey, ofEntry), UNSURE(to->present), UNSURE(lettersDiffer));
    OUT(appendToBlock, lettersDiffer);
    LValue flags = OUT(bitAnd, OUT(load32At, ofKey, HEAP(StringImpl_state)), OUT(load32At, ofEntry, HEAP(StringImpl_state)));
    OUT(branch, OUT(testNonZero32, flags, NUM(StringImpl_flagIsAtom)), UNSURE(to->around), UNSURE(to->slow));
}
static void compareKeys(L *l, const Search *to, DFGEdge e, LValue key, LValue entry)
{
    const DFGUseKind use = USE(e);
    if (use == BooleanUse || use == Int32Use || use == SymbolUse || use == ObjectUse) {
        OUT(branch, OUT(equal, key, entry), UNSURE(to->present), UNSURE(to->around));
        return;
    }
    FTL_ASSERT(use == CellUse || use == StringUse || use == HeapBigIntUse || use == UntypedUse);
    LBasicBlock notBitEqual = block(l), entryIsCell = block(l);
    OUT(branch, OUT(equal, key, entry), UNSURE(to->present), UNSURE(notBitEqual));
    OUT(appendTo, notBitEqual, entryIsCell);
    OUT(branch, SELF(isCell, entry, SpecFullTop), UNSURE(entryIsCell), UNSURE(to->around));
    OUT(appendTo, entryIsCell, to->around);
    if (use == HeapBigIntUse) {
        OUT(branch, SELF(isHeapBigInt, entry, SpecFullTop), UNSURE(to->slow), UNSURE(to->around));
        return;
    }
    LBasicBlock bothAreStrings = block(l);
    if (use == StringUse) {
        OUT(branch, SELF(isString, entry, SpecFullTop), UNSURE(bothAreStrings), UNSURE(to->around));
        OUT(appendToBlock, bothAreStrings);
        compareStrings(l, to, key, entry);
        return;
    }
    if (use == UntypedUse) {
        LBasicBlock bothAreCells = block(l);
        OUT(branch, SELF(isCell, key, SELF(provenType, e)), UNSURE(bothAreCells), UNSURE(to->around));
        OUT(appendToBlock, bothAreCells);
    }
    const SpeculatedType type = SELF(provenType, e) & SpecCell;
    LBasicBlock entryIsString = block(l), entryIsNotString = block(l), entryIsBigInt = block(l);
    OUT(branch, SELF(isString, entry, SpecFullTop), UNSURE(entryIsString), UNSURE(entryIsNotString));
    OUT(appendToBlock, entryIsString);
    OUT(branch, SELF(isString, key, type), UNSURE(bothAreStrings), UNSURE(to->around));
    OUT(appendToBlock, entryIsNotString);
    OUT(branch, SELF(isHeapBigInt, entry, SpecFullTop), UNSURE(entryIsBigInt), UNSURE(to->around));
    OUT(appendToBlock, entryIsBigInt);
    OUT(branch, SELF(isHeapBigInt, key, type), UNSURE(to->slow), UNSURE(to->around));
    OUT(appendToBlock, bothAreStrings);
    compareStrings(l, to, key, entry);
}
FTL_NODE(MapGet)
{
    const bool isMap = USE(FTL_CHILD1) == MapObjectUse;
    LBasicBlock indexSetUp = block(l), loopStart = block(l), notEmptyEntry = block(l), loopAround = block(l), presentInTable = block(l), slowPath = block(l), notPresentInTable = block(l), done = block(l);
    LValue map = lowMapOrSet(l, FTL_CHILD1), key = SELF(lowJSValueManual, FTL_CHILD2);
    if (USE(FTL_CHILD2) != UntypedUse)
        SELF(speculateEdge, FTL_CHILD2);
    LValue hash = SELF(lowInt32, FTL_CHILD3), storage = OUT(loadPtrAt, map, HEAP(JSMap_storage));
    OUT(branch, OUT(isNull, storage), UNSURE(notPresentInTable), UNSURE(indexSetUp));
    LBasicBlock lastNext = OUT(appendTo, indexSetUp, loopStart);
    LValue values = toButterfly(l, storage);
    LValue bucket = OUT(add, NUM(JSOrderedHashTable_hashTableStartIndex), OUT(bitAnd, hash, OUT(sub, capacityOf(l, values), l->out.int32One)));
    FTLValueFromBlock first = OUT(anchor, OUT(load64, placeIn(l, values, OUT(zeroExtPtr, bucket))));
    OUT(jump, loopStart);
    OUT(appendTo, loopStart, notEmptyEntry);
    LValue place = PHI(B3_Int64, first);
    OUT(branch, OUT(isZero64, place), UNSURE(notPresentInTable), UNSURE(notEmptyEntry));
    OUT(appendTo, notEmptyEntry, loopAround);
    B3TypedPointer slot = placeIn(l, values, OUT(zeroExtPtr, OUT(castToInt32, place)));
    LValue entry = OUT(load64, slot);
    compareKeys(l, &(Search){ presentInTable, loopAround, slowPath }, FTL_CHILD2, key, entry);
    OUT(appendTo, loopAround, presentInTable);
    LValue next = OUT(load64, OUT(addressIn, HEAP(OrderedHashTableData), slot.value, (entrySizeOf(isMap) - 1) * (intptr_t)sizeof(JSValue)));
    FTLOutput_addIncomingToPhi(place, OUT(anchor, next));
    OUT(jump, loopStart);
    OUT(appendTo, presentInTable, slowPath);
    FTLValueFromBlock found = OUT(anchor, slot.value);
    OUT(jump, done);
    OUT(appendTo, slowPath, notPresentInTable);
    LValue args[] = { realmOf(l), map, key, hash };
    FTLValueFromBlock slow = OUT(anchor, SELF(vmCall, B3_Int64, isMap ? operationIDMapGet : operationIDSetGet, 4, args));
    OUT(jump, done);
    OUT(appendTo, notPresentInTable, done);
    FTLValueFromBlock absent = OUT(anchor, l->out.int64Zero);
    OUT(jump, done);
    OUT(appendTo, done, lastNext);
    SELF(setStorage, PHI(B3_Int64, found, slow, absent));
}
FTL_NODE(LoadMapValue)
{
    LBasicBlock present = block(l), absent = block(l), done = block(l);
    LValue slot = SELF(lowStorage, FTL_CHILD1);
    OUT(branch, OUT(isZero64, slot), UNSURE(absent), UNSURE(present));
    LBasicBlock lastNext = OUT(appendTo, absent, present);
    FTLValueFromBlock without = OUT(anchor, NUM64(ValueUndefined));
    OUT(jump, done);
    OUT(appendTo, present, done);
    FTLValueFromBlock with = OUT(anchor, OUT(load64, OUT(addressIn, HEAP(OrderedHashTableData), slot, sizeof(JSValue))));
    OUT(jump, done);
    OUT(appendTo, done, lastNext);
    SELF(setJSValue, PHI(B3_Int64, without, with));
}
FTL_NODE(MapOrSetSize)
{
    LBasicBlock hasStorage = block(l), continuation = block(l);
    LValue storage = OUT(loadPtrAt, lowMapOrSet(l, FTL_CHILD1), HEAP(JSMap_storage));
    FTLValueFromBlock none = OUT(anchor, l->out.int32Zero);
    OUT(branch, OUT(isNull, storage), UNSURE(continuation), UNSURE(hasStorage));
    LBasicBlock lastNext = OUT(appendTo, hasStorage, continuation);
    FTLValueFromBlock some = OUT(anchor, OUT(load32, fixedPlace(l, toButterfly(l, storage), JSOrderedHashTable_aliveEntryCountIndex)));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setInt32, PHI(B3_Int32, none, some));
}
FTL_NODE(MapStorage) { SELF(setJSValue, OUT(loadPtrAt, lowMapOrSet(l, FTL_CHILD1), HEAP(JSMap_storage))); }
FTL_NODE(MapStorageOrSentinel)
{
    LValue storage = OUT(loadPtrAt, lowMapOrSet(l, FTL_CHILD1), HEAP(JSMap_storage));
    SELF(setJSValue, OUT(select, OUT(isNull, storage), sentinelOf(l), storage));
}

/// What both kinds of iteration share: from `entry` on to the first key that is not deleted. At the end of the entries it goes to `exhausted`; it goes on behind this call with that entry in the result.
static LValue firstLivingEntry(L *l, LValue values, LValue entry, bool isMap, LBasicBlock exhausted, LBasicBlock next)
{
    LBasicBlock loop = block(l), checkIfDeleted = block(l), found = block(l);
    LValue start = OUT(add, NUM(JSOrderedHashTable_hashTableStartIndex), capacityOf(l, values));
    FTLValueFromBlock firstEntry = OUT(anchor, entry), firstPlace = OUT(anchor, OUT(zeroExtPtr, OUT(add, start, times(l, entry, isMap))));
    OUT(jump, loop);
    OUT(appendTo, loop, checkIfDeleted);
    LValue at = PHI(B3_Int32, firstEntry), place = PHI(B3_Int64, firstPlace), key = OUT(load64, placeIn(l, values, place));
    OUT(branch, OUT(isZero64, key), RARELY(exhausted), USUALLY(checkIfDeleted));
    OUT(appendTo, checkIfDeleted, found);
    LValue nextEntry = OUT(add, at, l->out.int32One), nextPlace = OUT(add, place, NUM64(entrySizeOf(isMap)));
    FTLOutput_addIncomingToPhi(at, OUT(anchor, nextEntry));
    FTLOutput_addIncomingToPhi(place, OUT(anchor, nextPlace));
    OUT(branch, OUT(equal, key, deletedOf(l)), RARELY(loop), USUALLY(found));
    OUT(appendTo, found, next);
    return at;
}
static LValue isOld(L *l, LValue values) { return SELF(isNotInt32, OUT(load64, fixedPlace(l, values, JSOrderedHashTable_aliveEntryCountIndex)), SpecFullTop); }
FTL_NODE(MapIterationNext)
{
    const bool isMap = isOfMap(node);
    LValue storage = SELF(lowCell, FTL_CHILD1), current = SELF(lowInt32, FTL_CHILD2);
    LBasicBlock checkObsolete = block(l), fastPath = block(l), exhausted = block(l), slowPath = block(l), continuation = block(l);
    OUT(branch, OUT(equal, storage, sentinelOf(l)), RARELY(exhausted), USUALLY(checkObsolete));
    LBasicBlock lastNext = OUT(appendTo, checkObsolete, fastPath);
    LValue values = toButterfly(l, storage);
    OUT(branch, isOld(l, values), RARELY(slowPath), USUALLY(fastPath));
    OUT(appendTo, fastPath, exhausted);
    LValue entry = firstLivingEntry(l, values, current, isMap, exhausted, exhausted);
    OUT(store64, SELF(boxInt32, entry), fixedPlace(l, values, JSOrderedHashTable_iterationEntryIndex));
    FTLValueFromBlock found = OUT(anchor, storage);
    OUT(jump, continuation);
    OUT(appendTo, exhausted, slowPath);
    FTLValueFromBlock end = OUT(anchor, sentinelOf(l));
    OUT(jump, continuation);
    OUT(appendTo, slowPath, continuation);
    LValue args[] = { l->vmValue, storage, current };
    FTLValueFromBlock slow = OUT(anchor, SELF(vmCall, B3_Int64, isMap ? operationIDMapIterationNext : operationIDSetIterationNext, 3, args));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setJSValue, PHI(B3_Int64, found, end, slow));
}
FTL_NODE(MapIterationEntry) { SELF(setJSValue, OUT(load64, fixedPlace(l, toButterfly(l, SELF(lowCell, FTL_CHILD1)), JSOrderedHashTable_iterationEntryIndex))); }
static LValue entryData(L *l, LValue values, LValue entry, bool isMap, int32_t adjust)
{
    LValue place = OUT(add, NUM(JSOrderedHashTable_hashTableStartIndex + adjust), OUT(add, capacityOf(l, values), times(l, entry, isMap)));
    return OUT(load64, placeIn(l, values, OUT(zeroExtPtr, place)));
}
static LValue iterationEntryData(L *l, DFGNode *node, int32_t adjust)
{
    LValue values = toButterfly(l, SELF(lowCell, FTL_CHILD1));
    return entryData(l, values, OUT(load32, fixedPlace(l, values, JSOrderedHashTable_iterationEntryIndex)), isOfMap(node), adjust);
}
FTL_NODE(MapIterationEntryKey) { SELF(setJSValue, iterationEntryData(l, node, 0)); }
FTL_NODE(MapIterationEntryValue)
{
    FTL_ASSERT(isOfMap(node));
    SELF(setJSValue, iterationEntryData(l, node, 1));
}
FTL_NODE(MapIteratorNext)
{
    const bool isMap = USE(FTL_CHILD2) == MapObjectUse;
    LValue storage = SELF(lowJSValue, FTL_CHILD1), iterated = lowMapOrSet(l, FTL_CHILD2), current = SELF(lowInt32, FTL_CHILD3);
    LBasicBlock checkOwnerStorage = block(l), setSentinel = block(l), checkSentinel = block(l), checkObsolete = block(l), fastPath = block(l), slowPath = block(l), continuation = block(l);
    OUT(branch, OUT(isNull, storage), RARELY(checkOwnerStorage), USUALLY(checkSentinel));
    LBasicBlock lastNext = OUT(appendTo, checkOwnerStorage, setSentinel);
    OUT(branch, OUT(isNull, OUT(loadPtrAt, iterated, HEAP(JSMap_storage))), USUALLY(setSentinel), RARELY(slowPath));
    OUT(appendTo, setSentinel, checkSentinel);
    FTLValueFromBlock endStorage = OUT(anchor, sentinelOf(l)), endEntry = OUT(anchor, l->out.int32Zero);
    OUT(jump, continuation);
    OUT(appendTo, checkSentinel, checkObsolete);
    OUT(branch, OUT(equal, storage, sentinelOf(l)), RARELY(setSentinel), USUALLY(checkObsolete));
    OUT(appendTo, checkObsolete, fastPath);
    LValue values = toButterfly(l, storage);
    OUT(branch, isOld(l, values), RARELY(slowPath), USUALLY(fastPath));
    OUT(appendTo, fastPath, slowPath);
    LValue entry = firstLivingEntry(l, values, current, isMap, setSentinel, slowPath);
    FTLValueFromBlock foundStorage = OUT(anchor, storage), foundEntry = OUT(anchor, OUT(add, entry, l->out.int32One));
    OUT(jump, continuation);
    OUT(appendTo, slowPath, continuation);
    const JITOperationID operation = isMap ? operationIDMapIteratorNext : operationIDSetIteratorNext;
    LValue args[] = { l->vmValue, storage, iterated, current }, pair = SELF(vmCall, pairType(l), operation, 4, args);
    FTLValueFromBlock slowStorage = OUT(anchor, OUT(extract, pair, 0)), slowEntry = OUT(anchor, OUT(castToInt32, OUT(extract, pair, 1)));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    LValue newStorage = PHI(B3_Int64, endStorage, foundStorage, slowStorage), newEntry = PHI(B3_Int32, endEntry, foundEntry, slowEntry);
    SELF(setTuple, 0, newStorage);
    SELF(setTuple, 1, newEntry);
}
static void iteratorData(L *l, DFGNode *node, int32_t adjust)
{
    LValue values = toButterfly(l, SELF(lowCell, FTL_CHILD1));
    SELF(setJSValue, entryData(l, values, SELF(lowInt32, FTL_CHILD2), isOfMap(node), adjust - entrySizeOf(isOfMap(node))));
}
FTL_NODE(MapIteratorKey) { iteratorData(l, node, 0); }
FTL_NODE(MapIteratorValue)
{
    FTL_ASSERT(isOfMap(node));
    iteratorData(l, node, 1);
}

FTL_NODE(SetAdd)
{
    LValue set = SELF(lowSetObject, FTL_CHILD1), key = SELF(lowJSValue, FTL_CHILD2), hash = SELF(lowInt32, FTL_CHILD3);
    FTL_VM_CALL(l, B3_Void, SetAdd, realmOf(l), set, key, hash);
}
FTL_NODE(MapSet)
{
    LValue map = SELF(lowMapObject, VAR_CHILD(0)), key = SELF(lowJSValue, VAR_CHILD(1)), value = SELF(lowJSValue, VAR_CHILD(2)), hash = SELF(lowInt32, VAR_CHILD(3));
    FTL_VM_CALL(l, B3_Void, MapSet, realmOf(l), map, key, value, hash);
}
FTL_NODE(MapOrSetDelete)
{
    LValue map = lowMapOrSet(l, FTL_CHILD1), key = SELF(lowJSValue, FTL_CHILD2), hash = SELF(lowInt32, FTL_CHILD3), args[] = { realmOf(l), map, key, hash };
    SELF(setBoolean, SELF(vmCall, B3_Int32, USE(FTL_CHILD1) == MapObjectUse ? operationIDMapDelete : operationIDSetDelete, 4, args));
}

static LValue lowWeakKey(L *l, DFGEdge e) { return USE(e) == ObjectUse ? SELF(lowObject, e) : USE(e) == SymbolUse ? SELF(lowSymbol, e) : SELF(lowCell, e); }
FTL_NODE(WeakMapGet)
{
    const bool isMap = USE(FTL_CHILD1) == WeakMapObjectUse;
    FTL_ASSERT(isMap || USE(FTL_CHILD1) == WeakSetObjectUse);
    LBasicBlock loopStart = block(l), notEqualValue = block(l), loopAround = block(l), continuation = block(l), lastNext = OUT(insertNewBlocksBefore, loopStart);
    LValue map = isMap ? SELF(lowWeakMapObject, FTL_CHILD1) : SELF(lowWeakSetObject, FTL_CHILD1), hash = SELF(lowInt32, FTL_CHILD3), key = lowWeakKey(l, FTL_CHILD2);
    LValue buffer = OUT(loadPtrAt, map, HEAP(WeakMapImpl_buffer)), mask = OUT(sub, OUT(load32At, map, HEAP(WeakMapImpl_capacity)), l->out.int32One);
    FTLValueFromBlock first = OUT(anchor, hash);
    OUT(jump, loopStart);
    OUT(appendTo, loopStart, notEqualValue);
    LValue unmasked = PHI(B3_Int32, first), index = OUT(bitAnd, mask, unmasked);
    LValue bucket = OUT(add, buffer, OUT(shl, OUT(zeroExtPtr, index), NUM(isMap ? 4 : 3))), entry = OUT(load64At, bucket, HEAP(WeakMapBucket_key));
    OUT(branch, OUT(equal, key, entry), UNSURE(continuation), UNSURE(notEqualValue));
    OUT(appendTo, notEqualValue, loopAround);
    OUT(branch, OUT(isNull, entry), UNSURE(continuation), UNSURE(loopAround));
    OUT(appendTo, loopAround, continuation);
    FTLOutput_addIncomingToPhi(unmasked, OUT(anchor, OUT(add, index, l->out.int32One)));
    OUT(jump, loopStart);
    OUT(appendTo, continuation, lastNext);
    SELF(setJSValue, isMap ? OUT(load64At, bucket, HEAP(WeakMapBucket_value)) : entry);
}
FTL_NODE(ExtractValueFromWeakMapGet)
{
    LValue value = SELF(lowJSValue, FTL_CHILD1);
    SELF(setJSValue, OUT(select, OUT(isZero64, value), NUM64(ValueUndefined), value));
}
FTL_NODE(WeakSetAdd)
{
    LValue set = SELF(lowWeakSetObject, FTL_CHILD1), key = lowWeakKey(l, FTL_CHILD2), hash = SELF(lowInt32, FTL_CHILD3);
    FTL_VM_CALL(l, B3_Void, WeakSetAdd, realmOf(l), set, key, hash);
}
FTL_NODE(WeakMapSet)
{
    LValue map = SELF(lowWeakMapObject, VAR_CHILD(0)), key = lowWeakKey(l, VAR_CHILD(1)), value = SELF(lowJSValue, VAR_CHILD(2)), hash = SELF(lowInt32, VAR_CHILD(3));
    FTL_VM_CALL(l, B3_Void, WeakMapSet, realmOf(l), map, key, value, hash);
}

/// Births. `ways` gathers what the fast and the slow way give; both end in `continuation`.
typedef struct Birth { LBasicBlock slowCase, continuation, lastNext; FTLValueFromBlock fast; } Birth;
static Birth beginBirth(L *l)
{
    Birth b = { .slowCase = block(l), .continuation = block(l) };
    b.lastNext = OUT(insertNewBlocksBefore, b.slowCase);
    return b;
}
static void beginSlowBirth(L *l, Birth *b, LValue object)
{
    SELF(mutatorFence);
    b->fast = OUT(anchor, object);
    OUT(jump, b->continuation);
    OUT(appendTo, b->slowCase, b->continuation);
}
static void endBirth(L *l, const Birth *b, LValue object)
{
    FTLValueFromBlock slow = OUT(anchor, object);
    OUT(jump, b->continuation);
    OUT(appendTo, b->continuation, b->lastNext);
    SELF(setJSValue, PHI(B3_Int64, b->fast, slow));
}
static LValue frozenStructure(L *l, Structure *s) { return SELF(frozenPointer, DFGGraph_freezeStrong(l->graph, JSValue_fromCell(&s->cell))); }
static void newFromAllocator(L *l, DFGNode *node, LValue allocator, JITOperationID operation, void (*initialize)(L *l, LValue object))
{
    Structure *structure = DFGNode_structure(node);
    Birth b = beginBirth(l);
    LValue object = SELF(allocateObject, allocator, SELF(weakStructure, structure), l->out.intPtrZero, b.slowCase);
    initialize(l, object);
    beginSlowBirth(l, &b, object);
    LValue args[] = { l->vmValue, frozenStructure(l, structure) };
    endBirth(l, &b, SELF(vmCall, B3_Int64, operation, 2, args));
}
static void newOfStructure(L *l, DFGNode *node, size_t size, JITOperationID operation, void (*initialize)(L *l, LValue object))
{
    newFromAllocator(l, node, SELF(allocatorForConstantSize, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }), operation, initialize);
}
static void initializeTable(L *l, LValue object) { OUT(storePtrAt, l->out.intPtrZero, object, HEAP(JSMap_storage)); }
static void initializeWeakMap(L *l, LValue object)
{
    OUT(storePtrAt, OUT(constIntPtr, emptyWeakMapBuffer), object, HEAP(WeakMapImpl_buffer));
    OUT(store32At, NUM(WeakMapImpl_emptyCapacity), object, HEAP(WeakMapImpl_capacity));
    OUT(store32At, l->out.int32Zero, object, HEAP(WeakMapImpl_keyCount));
    OUT(store32At, l->out.int32Zero, object, HEAP(WeakMapImpl_deleteCount));
}
static void initializePromise(L *l, LValue object)
{
    OUT(store64At, l->out.int64Zero, object, HEAP(JSPromise_packed));
    OUT(store64At, NUM64(ValueEmpty), object, HEAP(JSPromise_slot));
}
FTL_NODE(NewMap) { newOfStructure(l, node, sizeof(JSMap), operationIDNewMap, initializeTable); }
FTL_NODE(NewSet) { newOfStructure(l, node, sizeof(JSSet), operationIDNewSet, initializeTable); }
/// The spaces of their own: only there does the marking find a map.
LocalAllocator *VM_weakMapAllocator(VM *vm), *VM_weakSetAllocator(VM *vm);
FTL_NODE(NewWeakMap) { newFromAllocator(l, node, OUT(constIntPtr, VM_weakMapAllocator(l->graph->vm)), operationIDNewWeakMap, initializeWeakMap); }
FTL_NODE(NewWeakSet) { newFromAllocator(l, node, OUT(constIntPtr, VM_weakSetAllocator(l->graph->vm)), operationIDNewWeakSet, initializeWeakMap); }
FTL_NODE(NewPromise) { newOfStructure(l, node, sizeof(JSPromise), operationIDNewPromise, initializePromise); }
FTL_NODE(NewProxyObject)
{
    static_assert(offsetof(ProxyObject, handlerTrapsOffsetsCache) % 8 == 0 && sizeof(ProxyObject) % 8 == 0, "whole words");
    Structure *structure = DFGNode_structure(node);
    LValue target = SELF(lowObject, FTL_CHILD1), handler = SELF(lowObject, FTL_CHILD2);
    LBasicBlock fastCase = block(l);
    Birth b = { .slowCase = block(l), .continuation = block(l) };
    OUT(branch, OUT(bitOr, SELF(isType, target, FinalObjectType), SELF(isType, target, ArrayType)), USUALLY(fastCase), RARELY(b.slowCase));
    b.lastNext = OUT(appendTo, fastCase, b.slowCase);
    LValue object = SELF(allocateObjectOfSize, sizeof(ProxyObject), SELF(weakStructure, structure), l->out.intPtrZero, b.slowCase);
    OUT(store64At, target, object, B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), ProxyObject_Target));
    OUT(store64At, handler, object, B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), ProxyObject_Handler));
    OUT(store32At, l->out.int32Zero, object, HEAP(ProxyObject_handlerStructureID));
    OUT(store32At, l->out.int32Zero, object, HEAP(ProxyObject_handlerPrototypeStructureID));
    for (size_t offset = offsetof(ProxyObject, handlerTrapsOffsetsCache); offset < sizeof(ProxyObject); offset += 8)
        OUT(store64, NUM64(-1), OUT(addressIn, HEAP(ProxyObject_handlerTrapsOffsetsCache), object, (intptr_t)offset));
    beginSlowBirth(l, &b, object);
    LValue realm = SELF(weakPointer, (JSCell *)(void *)structure->realm);
    endBirth(l, &b, FTL_VM_CALL(l, B3_Int64, NewProxyObject, realm, target, handler));
}

Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx);
extern const ClassInfo JSPromise_info, JSGenerator_info, JSAsyncGenerator_info;
/// The structure that `callee`, a constructor of a class derived from `info`, keeps for its objects. Goes on in a block of its own, or to `slowCase`.
static LValue structureOfDerivedClass(L *l, DFGNode *node, LValue callee, const ClassInfo *info, LBasicBlock slowCase, LBasicBlock next)
{
    enum { rareDataTag = 1 };
    LBasicBlock isFunctionBlock = block(l), hasRareData = block(l), hasStructure = block(l), checkRealm = block(l), done = block(l);
    OUT(branch, SELF(isFunction, callee, SELF(provenType, FTL_CHILD1)), USUALLY(isFunctionBlock), RARELY(slowCase));
    OUT(appendTo, isFunctionBlock, hasRareData);
    LValue tagged = OUT(loadPtrAt, callee, HEAP(JSFunction_executableOrRareData));
    OUT(branch, OUT(testIsZeroPtr, tagged, NUM64(rareDataTag)), RARELY(slowCase), USUALLY(hasRareData));
    OUT(appendTo, hasRareData, hasStructure);
    LValue id = OUT(load32At, OUT(sub, tagged, NUM64(rareDataTag)), HEAP(FunctionRareData_internalFunctionAllocationProfile_structureID));
    OUT(branch, OUT(isZero32, id), RARELY(slowCase), USUALLY(hasStructure));
    OUT(appendTo, hasStructure, checkRealm);
    LValue structure = SELF(decodeNonNullStructure, id);
    OUT(branch, OUT(equal, OUT(loadPtrAt, structure, HEAP(Structure_classInfo)), OUT(constIntPtr, info)), USUALLY(checkRealm), RARELY(slowCase));
    OUT(appendTo, checkRealm, done);
    OUT(branch, OUT(equal, OUT(loadPtrAt, structure, HEAP(Structure_realm)), realmOf(l)), USUALLY(done), RARELY(slowCase));
    OUT(appendTo, done, next);
    return structure;
}
FTL_NODE(CreatePromise)
{
    JSGlobalObject *realm = SELF(globalObject);
    Structure *plain = DFGGraph_registerStructure(l->graph, JSGlobalObject_promiseStructure(realm));
    LValue callee = SELF(lowCell, FTL_CHILD1);
    LBasicBlock derivedCase = block(l), allocation = block(l);
    Birth b = { .slowCase = block(l), .continuation = block(l) };
    FTLValueFromBlock ofPromise = OUT(anchor, SELF(weakStructure, plain));
    OUT(branch, OUT(equal, callee, SELF(weakPointer, &JSGlobalObject_promiseConstructor(realm)->cell)), UNSURE(allocation), UNSURE(derivedCase));
    b.lastNext = OUT(appendTo, derivedCase, allocation);
    FTLValueFromBlock ofDerived = OUT(anchor, structureOfDerivedClass(l, node, callee, &JSPromise_info, b.slowCase, allocation));
    OUT(jump, allocation);
    OUT(appendTo, allocation, b.slowCase);
    LValue promise = SELF(allocateObjectOfSize, sizeof(JSPromise), PHI(B3_Int64, ofPromise, ofDerived), l->out.intPtrZero, b.slowCase);
    initializePromise(l, promise);
    beginSlowBirth(l, &b, promise);
    endBirth(l, &b, FTL_VM_CALL(l, B3_Int64, CreatePromise, realmOf(l), callee));
}
static void createWithFields(L *l, DFGNode *node, const ClassInfo *info, JITOperationID operation, uint32_t count, const JSValue *values)
{
    const uint32_t slots = (uint32_t)node->opInfo;
    LValue callee = SELF(lowCell, FTL_CHILD1);
    Birth b = beginBirth(l);
    LValue structure = structureOfDerivedClass(l, node, callee, info, b.slowCase, b.slowCase);
    LValue object = SELF(allocateObjectOfSize, sizeof(JSInternalFieldObject) + (count + 1 + slots) * sizeof(JSValue), structure, l->out.intPtrZero, b.slowCase);
    for (uint32_t i = 0; i < count; i++)
        OUT(store64At, NUM64(values[i]), object, B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), i));
    OUT(store64At, NUM64(slots), object, B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), count));
    LValue first = OUT(addPtr, object, (intptr_t)(offsetof(JSInternalFieldObject, internalFields) + (count + 1) * sizeof(JSValue)));
    SELF(splatWords, first, l->out.int32Zero, NUM(slots), NUM64(ValueUndefined), &HEAP(JSInternalFieldObjectImpl_internalFields)->atAnyIndex);
    beginSlowBirth(l, &b, object);
    LValue args[] = { realmOf(l), callee, NUM(slots) };
    endBirth(l, &b, SELF(vmCall, B3_Int64, operation, 3, args));
}
FTL_NODE(CreateGenerator)
{
    const JSValue values[JSGenerator_numberOfInternalFields] = { JSValue_fromInt32(JSGenerator_Init), ValueUndefined, ValueUndefined };
    createWithFields(l, node, &JSGenerator_info, operationIDCreateGenerator, JSGenerator_numberOfInternalFields, values);
}
FTL_NODE(CreateAsyncGenerator)
{
    const JSValue values[JSAsyncGenerator_numberOfInternalFields] = { JSValue_fromInt32(JSGenerator_Init), ValueUndefined, ValueUndefined, ValueNull, ValueUndefined,
        JSValue_fromInt32(JSAsyncGenerator_EmptyMode), ValueUndefined, ValueUndefined, ValueUndefined };
    createWithFields(l, node, &JSAsyncGenerator_info, operationIDCreateAsyncGenerator, JSAsyncGenerator_numberOfInternalFields, values);
}
FTL_NODE(OpenAsyncFromSyncIterator) { SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, OpenAsyncFromSyncIterator, realmOf(l), SELF(lowJSValue, FTL_CHILD1))); }
FTL_NODE(EnqueueAsyncGeneratorDriver)
{
    LValue generator = SELF(lowCell, FTL_CHILD1), driver = SELF(lowCell, FTL_CHILD2), value = SELF(lowJSValue, FTL_CHILD3);
    FTL_VM_CALL(l, B3_Void, EnqueueAsyncGeneratorDriver, realmOf(l), generator, driver, value, OUT(constIntPtr, VM_microtaskCallCache(l->graph->vm)));
}

static void settle(L *l, DFGNode *node, JITOperationID operation)
{
    LValue promise = SELF(lowCell, FTL_CHILD1), argument = SELF(lowJSValue, FTL_CHILD2), args[] = { realmOf(l), promise, argument };
    SELF(vmCall, B3_Void, operation, 3, args);
}
FTL_NODE(ResolvePromiseFirstResolving) { settle(l, node, operationIDResolvePromiseFirstResolving); }
FTL_NODE(RejectPromiseFirstResolving) { settle(l, node, operationIDRejectPromiseFirstResolving); }
FTL_NODE(FulfillPromiseFirstResolving) { settle(l, node, operationIDFulfillPromiseFirstResolving); }
FTL_NODE(NewResolvedPromise)
{
    LValue argument = SELF(lowJSValue, FTL_CHILD1);
    if (!node->opInfo && DFGAbstractValue_couldBeType(SELF(abstractValue, FTL_CHILD1), SpecObject)) {
        SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, NewResolvedPromise, realmOf(l), argument));
        return;
    }
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_promiseStructure(SELF(globalObject)));
    Birth b = beginBirth(l);
    LValue promise = SELF(allocateObjectOfSize, sizeof(JSPromise), SELF(weakStructure, structure), l->out.intPtrZero, b.slowCase);
    OUT(store64At, NUM64((uint64_t)(JSPromise_Fulfilled | JSPromise_isFirstResolvingFunctionCalledFlag) << JSPromise_flagsShift), promise, HEAP(JSPromise_packed));
    OUT(store64At, argument, promise, HEAP(JSPromise_slot));
    beginSlowBirth(l, &b, promise);
    endBirth(l, &b, FTL_VM_CALL(l, B3_Int64, NewResolvedPromise, realmOf(l), argument));
}
FTL_NODE(NewRejectedPromise) { SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, NewRejectedPromise, realmOf(l), SELF(lowJSValue, FTL_CHILD1))); }
static void settledBy(L *l, DFGNode *node, JITOperationID operation)
{
    LValue constructor = SELF(lowObject, FTL_CHILD1), argument = SELF(lowJSValue, FTL_CHILD2), args[] = { realmOf(l), constructor, argument };
    SELF(setJSValue, SELF(vmCall, B3_Int64, operation, 3, args));
}
FTL_NODE(PromiseResolve) { settledBy(l, node, operationIDPromiseResolve); }
FTL_NODE(PromiseReject) { settledBy(l, node, operationIDPromiseReject); }
FTL_NODE(PromiseThen)
{
    LValue promise = SELF(lowPromiseObject, FTL_CHILD1), onFulfilled = SELF(lowJSValue, FTL_CHILD2), onRejected = SELF(lowJSValue, FTL_CHILD3);
    SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, PromiseThen, realmOf(l), promise, onFulfilled, onRejected));
}
FTL_NODE(PerformPromiseThen)
{
    LValue promise = SELF(lowCell, VAR_CHILD(0)), onFulfilled = SELF(lowJSValue, VAR_CHILD(1)), onRejected = SELF(lowJSValue, VAR_CHILD(2)), result = SELF(lowCell, VAR_CHILD(3));
    FTL_VM_CALL(l, B3_Void, PerformPromiseThen, realmOf(l), promise, onFulfilled, onRejected, result);
}
JSValue *VM_asyncContext(VM *vm);
/// A reaction inside of the promise cannot carry an async context: with one the operation is asked.
FTL_NODE(PerformPromiseThenOneHandler)
{
    const uint32_t kind = (uint32_t)node->opInfo;
    const uint64_t pointerMask = (UINT64_C(1) << JSPromise_flagsShift) - 1, flagMask = (uint64_t)(JSPromise_stateMask | JSPromise_inlineReactionKindMask) << JSPromise_flagsShift;
    const uint64_t added = (uint64_t)(JSPromise_isHandledFlag | (kind << JSPromise_inlineReactionKindShift)) << JSPromise_flagsShift;
    LValue promise = SELF(lowCell, FTL_CHILD1), handler = SELF(lowCell, FTL_CHILD2), result = SELF(lowCell, FTL_CHILD3);
    LBasicBlock contextCheck = block(l), fastPath = block(l), slowPath = block(l), continuation = block(l);
    LValue packed = OUT(load64At, promise, HEAP(JSPromise_packed));
    OUT(branch, OUT(notZero64, OUT(bitAnd, packed, NUM64(pointerMask | flagMask))), RARELY(slowPath), USUALLY(contextCheck));
    LBasicBlock lastNext = OUT(appendTo, contextCheck, fastPath);
    LValue context = OUT(load64, OUT(absolute, VM_asyncContext(l->graph->vm)));
    OUT(branch, OUT(equal, context, NUM64(ValueUndefined)), USUALLY(fastPath), RARELY(slowPath));
    OUT(appendTo, fastPath, slowPath);
    OUT(store64At, handler, promise, HEAP(JSPromise_slot));
    OUT(store64At, OUT(bitOr, OUT(bitOr, packed, NUM64(added)), result), promise, HEAP(JSPromise_packed));
    OUT(jump, continuation);
    OUT(appendTo, slowPath, continuation);
    FTL_VM_CALL(l, B3_Void, PerformPromiseThenOneHandler, realmOf(l), promise, handler, result, NUM(kind));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
}

FTL_NODE(CheckJSCast)
{
    const bool isNegated = node->op == DFG_CheckNotJSCast;
    const ClassInfo *info = (const ClassInfo *)(uintptr_t)node->opInfo;
    LValue cell = SELF(lowCell, FTL_CHILD1);
    const uint8_t first = info->inheritsJSTypeRange[0], last = info->inheritsJSTypeRange[1];
    if (first <= last) {
        LValue hasType = SELF(isCellWithType, cell, first, last, speculationFromClassInfoInheritance(info), SpecFullTop);
        SELF(speculate, ExitKind_BadType, FTL_jsValueValue(cell), DFGEdge_node(FTL_CHILD1), isNegated ? hasType : OUT(logicalNot, hasType));
        return;
    }
    LBasicBlock loop = block(l), parentClass = block(l), continuation = block(l);
    FTLValueFromBlock own = OUT(anchor, OUT(loadPtrAt, SELF(loadStructure, cell), HEAP(Structure_classInfo)));
    OUT(jump, loop);
    LBasicBlock lastNext = OUT(appendTo, loop, parentClass);
    LValue other = PHI(B3_Int64, own), isFound = OUT(equal, other, OUT(constIntPtr, info));
    if (isNegated) {
        SELF(speculate, ExitKind_BadType, FTL_jsValueValue(cell), DFGEdge_node(FTL_CHILD1), isFound);
        OUT(jump, parentClass);
    } else
        OUT(branch, isFound, UNSURE(continuation), UNSURE(parentClass));
    OUT(appendTo, parentClass, continuation);
    LValue parent = OUT(loadPtrAt, other, HEAP(ClassInfo_parentClass)), isNone = OUT(isNull, parent);
    if (isNegated) {
        FTLOutput_addIncomingToPhi(other, OUT(anchor, parent));
        OUT(branch, isNone, UNSURE(continuation), UNSURE(loop));
    } else {
        SELF(speculate, ExitKind_BadType, FTL_jsValueValue(cell), DFGEdge_node(FTL_CHILD1), isNone);
        FTLOutput_addIncomingToPhi(other, OUT(anchor, parent));
        OUT(jump, loop);
    }
    OUT(appendTo, continuation, lastNext);
}
const bool FTLLowerDFGToB3_isWrittenCheckNotJSCast = true;
void FTLLowerDFGToB3_compileCheckNotJSCast(FTLLowerDFGToB3 *l, DFGNode *node) { FTLLowerDFGToB3_compileCheckJSCast(l, node); }

/// Dates.
FTL_NODE(DateNow) { SELF(setDouble, FTL_VM_CALL(l, B3_Double, DateNow, realmOf(l))); }
FTL_NODE(DateGetStorage)
{
    const bool isUTC = node->opInfo;
    LBasicBlock slowCase = block(l), continuation = block(l);
    LValue base = SELF(lowDateObject, FTL_CHILD1), data = OUT(load64At, base, isUTC ? HEAP(DateInstance_cachedGregorianDateTimeUTC) : HEAP(DateInstance_cachedGregorianDateTime));
    const uint64_t validityMask = ((UINT64_C(1) << PlainGregorianDateTime_monthDayWidth) - 1) << PlainGregorianDateTime_monthDayOffset;
    FTLValueFromBlock fast = OUT(anchor, data);
    OUT(branch, OUT(notZero64, OUT(bitAnd, data, NUM64(validityMask))), USUALLY(continuation), RARELY(slowCase));
    LBasicBlock lastNext = OUT(appendTo, slowCase, continuation);
    LValue args[] = { l->vmValue, base };
    FTLValueFromBlock slow = OUT(anchor, SELF(vmCall, B3_Int64, isUTC ? operationIDDateGetStorageUTC : operationIDDateGetStorage, 2, args));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setStorage, PHI(B3_Int64, fast, slow));
}
static LValue partOfDate(L *l, LValue data, uint32_t offset, uint32_t width, bool isSigned)
{
    return OUT(castToInt32, isSigned ? OUT(aShr, OUT(shl, data, NUM(64 - width - offset)), NUM(64 - width)) : OUT(bitAnd, OUT(lShr, data, NUM(offset)), NUM64((INT64_C(1) << width) - 1)));
}
FTL_NODE(DateGetInt32OrNaN)
{
#define PART(name, isSigned) partOfDate(l, data, PlainGregorianDateTime_##name##Offset, PlainGregorianDateTime_##name##Width, isSigned)
    LValue data = SELF(lowStorage, FTL_CHILD1), part;
    const uint32_t which = (uint32_t)node->opInfo;
    if (which == DatePrototypeGetFullYearIntrinsic || which == DatePrototypeGetUTCFullYearIntrinsic)
        part = PART(year, true);
    else if (which == DatePrototypeGetMonthIntrinsic || which == DatePrototypeGetUTCMonthIntrinsic)
        part = PART(month, false);
    else if (which == DatePrototypeGetDateIntrinsic || which == DatePrototypeGetUTCDateIntrinsic)
        part = PART(monthDay, false);
    else if (which == DatePrototypeGetDayIntrinsic || which == DatePrototypeGetUTCDayIntrinsic)
        part = PART(weekDay, false);
    else if (which == DatePrototypeGetHoursIntrinsic || which == DatePrototypeGetUTCHoursIntrinsic)
        part = PART(hour, false);
    else if (which == DatePrototypeGetMinutesIntrinsic || which == DatePrototypeGetUTCMinutesIntrinsic)
        part = PART(minute, false);
    else if (which == DatePrototypeGetSecondsIntrinsic || which == DatePrototypeGetUTCSecondsIntrinsic)
        part = PART(second, false);
    else if (which == DatePrototypeGetTimezoneOffsetIntrinsic)
        part = OUT(neg, PART(utcOffsetInMinute, true));
    else {
        FTL_ASSERT(which == DatePrototypeGetYearIntrinsic);
        part = OUT(sub, PART(year, true), NUM(1900));
    }
#undef PART
    SELF(setJSValue, OUT(select, OUT(isZero64, data), NUM64(JSValue_fromDouble(__builtin_nan(""))), SELF(boxInt32, part)));
}
FTL_NODE(DateGetMilliseconds)
{
    LValue time = OUT(loadDoubleAt, SELF(lowDateObject, FTL_CHILD1), HEAP(DateInstance_internalNumber)), thousand = OUT(constDouble, 1000);
    LValue seconds = OUT(doubleFloor, OUT(doubleDiv, time, thousand)), rest = OUT(doubleToInt32, OUT(doubleSub, time, OUT(doubleMul, seconds, thousand)));
    SELF(setJSValue, OUT(select, OUT(doubleNotEqualOrUnordered, time, time), NUM64(JSValue_fromDouble(__builtin_nan(""))), SELF(boxInt32, rest)));
}
FTL_NODE(DateGetTime) { SELF(setDouble, OUT(loadDoubleAt, SELF(lowDateObject, FTL_CHILD1), HEAP(DateInstance_internalNumber))); }
FTL_NODE(DateSetTime)
{
    LValue base = SELF(lowDateObject, FTL_CHILD1), wanted = SELF(lowDouble, FTL_CHILD2);
    LValue time = OUT(doubleAdd, OUT(doubleTrunc, wanted), OUT(constDouble, 0));
    LValue result = OUT(select, OUT(doubleGreaterThanOrUnordered, OUT(doubleAbs, wanted), OUT(constDouble, 8.64e15)), OUT(constDouble, __builtin_nan("")), time);
    OUT(storeDoubleAt, result, base, HEAP(DateInstance_internalNumber));
    OUT(store64At, NUM64(PlainGregorianDateTime_staleMarker), base, HEAP(DateInstance_cachedGregorianDateTime));
    OUT(store64At, NUM64(PlainGregorianDateTime_staleMarker), base, HEAP(DateInstance_cachedGregorianDateTimeUTC));
    SELF(setDouble, result);
}

/// `for in`. The names of an object are a JSPropertyNameEnumerator; `modes`, what the lower tiers have seen, is in opInfo2.
enum {
    IndexedMode = JSPropertyNameEnumerator_IndexedMode, GenericMode = JSPropertyNameEnumerator_GenericMode, OwnStructureMode = JSPropertyNameEnumerator_OwnStructureMode,
    enumerationModeMask = IndexedMode | GenericMode | OwnStructureMode, isValidatedViaTraversing = 1,
    arrayWithUndecided = UndecidedShape | IsArray, indexingTypeMask = IndexingShapeMask | IsArray,
};
JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm);
JSString *VM_sentinelString(VM *vm);
static LValue structureIDOf(L *l, LValue cell) { return OUT(load32At, cell, HEAP(JSCell_structureID)); }
static Structure *onlyStructure(L *l, DFGEdge e) { return DFGStructureAbstractValue_onlyStructure(&SELF(abstractValue, e)->structure); }
FTL_NODE(GetPropertyEnumerator)
{
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use != CellUse && use != CellOrOtherUse) {
        SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, GetPropertyEnumerator, realmOf(l), SELF(lowJSValue, FTL_CHILD1)));
        return;
    }
    LBasicBlock cellCase = use == CellOrOtherUse ? block(l) : NULL, checkExisting = block(l), notNull = block(l), rareDataCase = block(l), validation = block(l), generic = block(l), continuation = block(l), lastNext;
    LValue base = SELF(lowJSValueManual, FTL_CHILD1);
    SELF(speculateEdge, FTL_CHILD1);
    FTLValueFromBlock results[3];
    uint32_t count = 0;
    if (cellCase) {
        results[count++] = OUT(anchor, SELF(weakPointer, &VM_emptyPropertyNameEnumerator(l->graph->vm)->cell));
        OUT(branch, SELF(isOther, base, SELF(provenType, FTL_CHILD1)), UNSURE(continuation), UNSURE(cellCase));
        lastNext = OUT(appendTo, cellCase, checkExisting);
    } else
        lastNext = OUT(insertNewBlocksBefore, checkExisting);
    const DFGAbstractValue *value = SELF(abstractValue, FTL_CHILD1);
    Structure *only = NULL;
    StructureRareData *rareData = NULL;
    bool hasNoIndexing = false;
    if (DFGAbstractValue_isType(value, SpecObject) && DFGStructureAbstractValue_isFinite(&value->structure)) {
        hasNoIndexing = true;
        for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&value->structure); i++)
            hasNoIndexing &= Structure_indexingType(DFGStructureAbstractValue_at(&value->structure, i)) <= arrayWithUndecided;
        only = DFGStructureAbstractValue_onlyStructure(&value->structure);
        rareData = only ? Structure_tryRareData(only) : NULL;
    }
    LValue isPlain = hasNoIndexing ? l->out.booleanTrue
        : OUT(belowOrEqual, OUT(bitAnd, OUT(load8ZeroExt32At, base, HEAP(JSCell_indexingTypeAndMisc)), NUM(indexingTypeMask)), NUM(arrayWithUndecided));
    OUT(branch, isPlain, UNSURE(checkExisting), UNSURE(generic));
    OUT(appendTo, checkExisting, notNull);
    LValue previousOrRareData = rareData ? SELF(weakPointer, &rareData->cell) : OUT(loadPtrAt, only ? SELF(weakStructure, only) : SELF(loadStructure, base), HEAP(Structure_previousOrRareData));
    OUT(branch, OUT(notNull, previousOrRareData), UNSURE(notNull), UNSURE(generic));
    OUT(appendTo, notNull, rareDataCase);
    OUT(branch, rareData ? l->out.booleanTrue : SELF(isNotType, previousOrRareData, StructureType), UNSURE(rareDataCase), UNSURE(generic));
    OUT(appendTo, rareDataCase, validation);
    LValue cachedAndFlag = OUT(loadPtrAt, previousOrRareData, HEAP(StructureRareData_cachedPropertyNameEnumeratorAndFlag));
    OUT(branch, OUT(notNull, cachedAndFlag), UNSURE(validation), UNSURE(generic));
    OUT(appendTo, validation, generic);
    results[count++] = OUT(anchor, cachedAndFlag);
    OUT(branch, OUT(testIsZeroPtr, cachedAndFlag, NUM64(isValidatedViaTraversing)), UNSURE(continuation), UNSURE(generic));
    OUT(appendTo, generic, continuation);
    results[count++] = OUT(anchor, FTL_VM_CALL(l, B3_Int64, GetPropertyEnumeratorCell, realmOf(l), base));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SELF(setJSValue, OUT(phi, B3_Int64, count, results));
}

/// compileHasIndexedPropertyImpl(): 0 or 1. Goes on in a block of its own.
static LValue hasEnumerableIndexed(L *l, DFGNode *node, LValue index)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge baseEdge = VAR_CHILD(0);
    LValue base = SELF(lowCell, baseEdge);
    if (USE(baseEdge) == ObjectUse)
        SELF(speculateObjectCell, baseEdge, base);
    if (mode.type != Array_Int32 && mode.type != Array_Contiguous && mode.type != Array_Double && mode.type != Array_ArrayStorage)
        return OUT(notZero32, FTL_VM_CALL(l, B3_Int32, HasEnumerableIndexedProperty, realmOf(l), base, index));
    LValue storage = SELF(lowStorage, VAR_CHILD(DFGNode_storageChildIndex(node)));
    const bool isInBounds = DFGArrayMode_isInBounds(mode);
    LBasicBlock slowCase = block(l), continuation = block(l);
    if (!isInBounds) {
        LBasicBlock checkHole = block(l);
        LValue length = OUT(load32At, storage, mode.type == Array_ArrayStorage ? l->heaps->ArrayStorage_vectorLength : HEAP(Butterfly_publicLength));
        OUT(branch, OUT(aboveOrEqual, index, length), RARELY(slowCase), USUALLY(checkHole));
        OUT(appendToBlock, checkHole);
    }
    LValue notHole, place = OUT(zeroExtPtr, index);
    if (mode.type == Array_Double) {
        LValue value = OUT(loadDouble, OUT(baseIndex, HEAP(indexedDoubleProperties), storage, place, ValueEmpty, 0));
        notHole = OUT(doubleEqual, value, value);
    } else {
        B3IndexedAbstractHeap *heap = mode.type == Array_Int32 ? HEAP(indexedInt32Properties) : mode.type == Array_Contiguous ? HEAP(indexedContiguousProperties) : HEAP(ArrayStorage_vector);
        notHole = OUT(notZero64, OUT(load64, OUT(baseIndex, heap, storage, place, ValueEmpty, 0)));
    }
    FTLValueFromBlock fast = OUT(anchor, notHole);
    if (DFGArrayMode_isInBoundsSaneChain(mode))
        OUT(jump, continuation);
    else if (!isInBounds)
        OUT(branch, notHole, USUALLY(continuation), RARELY(slowCase));
    else {
        SELF(speculate, ExitKind_LoadFromHole, FTL_NO_VALUE, NULL, OUT(logicalNot, notHole));
        OUT(jump, continuation);
    }
    OUT(appendToBlock, slowCase);
    FTLValueFromBlock slow = OUT(anchor, OUT(notZero32, FTL_VM_CALL(l, B3_Int32, HasEnumerableIndexedProperty, realmOf(l), base, index)));
    OUT(jump, continuation);
    OUT(appendToBlock, continuation);
    return PHI(B3_Int32, fast, slow);
}
static LValue stepped(L *l, LValue index, LValue mode) { return OUT(select, OUT(isZero32, mode), index, OUT(add, index, l->out.int32One)); }
static LValue nextIndexAndMode(L *l, LValue base, LValue index, LValue mode, LValue enumerator)
{
    LValue args[] = { realmOf(l), base, index, mode, enumerator };
    return SELF(vmCall, pairType(l), operationIDEnumeratorNextUpdateIndexAndMode, 5, args);
}
FTL_NODE(EnumeratorNextUpdateIndexAndMode)
{
    LValue index = SELF(lowInt32, VAR_CHILD(1)), mode = SELF(lowInt32, VAR_CHILD(2)), enumerator = SELF(lowCell, VAR_CHILD(3));
    const uint32_t seen = (uint32_t)node->opInfo2;
    const DFGEdge baseEdge = VAR_CHILD(0);
    if (seen == IndexedMode) {
        SELF(speculate, ExitKind_BadCache, FTL_NO_VALUE, node, OUT(notZero32, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_endGenericPropertyIndex))));
        LBasicBlock increment = block(l), checkHasProperty = block(l), continuation = block(l);
        FTLValueFromBlock first = OUT(anchor, index), firstToCheck = OUT(anchor, index);
        OUT(branch, OUT(isZero32, mode), UNSURE(checkHasProperty), UNSURE(increment));
        OUT(appendToBlock, increment);
        LValue at = PHI(B3_Int32, first), next = OUT(add, at, l->out.int32One);
        FTLValueFromBlock incremented = OUT(anchor, next), incrementedAtEnd = OUT(anchor, next);
        OUT(branch, OUT(lessThan, next, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_indexLength))), UNSURE(checkHasProperty), UNSURE(continuation));
        OUT(appendToBlock, checkHasProperty);
        LValue property = PHI(B3_Int32, firstToCheck, incremented);
        const DFGArrayMode arrayMode = DFGNode_arrayMode(node);
        if (DFGArrayMode_permitsBoundsCheckLowering(arrayMode) && (arrayMode.type == Array_Int32 || arrayMode.type == Array_Contiguous || arrayMode.type == Array_Double || arrayMode.type == Array_ArrayStorage)) {
            LValue storage = SELF(lowStorage, VAR_CHILD(DFGNode_storageChildIndex(node)));
            LValue length = OUT(load32At, storage, arrayMode.type == Array_ArrayStorage ? l->heaps->ArrayStorage_vectorLength : HEAP(Butterfly_publicLength));
            SELF(speculate, ExitKind_OutOfBounds, FTL_NO_VALUE, NULL, OUT(aboveOrEqual, property, length));
        }
        LValue has = hasEnumerableIndexed(l, node, property);
        FTLOutput_addIncomingToPhi(at, OUT(anchor, property));
        FTLValueFromBlock found = OUT(anchor, property);
        OUT(branch, has, UNSURE(continuation), UNSURE(increment));
        OUT(appendToBlock, continuation);
        LValue last = PHI(B3_Int32, incrementedAtEnd, found);
        SELF(setTuple, 0, last);
        SELF(setTuple, 1, NUM(IndexedMode));
        return;
    }
    if (seen == OwnStructureMode && USE(baseEdge) == CellUse) {
        LValue base = SELF(lowCell, baseEdge);
        SELF(speculate, ExitKind_BadCache, FTL_NO_VALUE, node, OUT(notEqual, structureIDOf(l, base), OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_cachedStructureIDForNames))));
        SELF(speculate, ExitKind_BadCache, FTL_NO_VALUE, node, OUT(notEqual, OUT(bitAnd, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_flags)), NUM(enumerationModeMask)), NUM(OwnStructureMode)));
        SELF(setTuple, 0, stepped(l, index, mode));
        SELF(setTuple, 1, NUM(OwnStructureMode));
        return;
    }
    LValue base = SELF(lowJSValue, baseEdge);
    if (!(seen & OwnStructureMode)) {
        LValue pair = nextIndexAndMode(l, base, index, mode, enumerator);
        SELF(setTuple, 0, OUT(castToInt32, OUT(extract, pair, 0)));
        SELF(setTuple, 1, OUT(castToInt32, OUT(extract, pair, 1)));
        return;
    }
    LBasicBlock checkIsCell = block(l), checkStructure = block(l), checkGenericMode = block(l), checkIndex = block(l), operation = block(l), continuation = block(l);
    LValue flags = OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_flags));
    OUT(branch, OUT(equal, OUT(bitAnd, flags, NUM(IndexedMode | OwnStructureMode)), NUM(OwnStructureMode)), UNSURE(checkIsCell), UNSURE(operation));
    OUT(appendToBlock, checkIsCell);
    OUT(branch, SELF(isCell, base, SELF(provenType, baseEdge)), USUALLY(checkStructure), RARELY(operation));
    OUT(appendToBlock, checkStructure);
    OUT(branch, OUT(equal, structureIDOf(l, base), OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_cachedStructureIDForNames))), UNSURE(checkGenericMode), UNSURE(operation));
    OUT(appendToBlock, checkGenericMode);
    LValue next = stepped(l, index, mode), own = NUM(OwnStructureMode);
    FTLValueFromBlock ownIndex = OUT(anchor, next), ownMode = OUT(anchor, own);
    OUT(branch, OUT(testIsZero32, flags, NUM(GenericMode)), UNSURE(continuation), UNSURE(checkIndex));
    OUT(appendToBlock, checkIndex);
    FTLValueFromBlock ownIndex2 = OUT(anchor, next), ownMode2 = OUT(anchor, own);
    OUT(branch, OUT(below, next, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_endStructurePropertyIndex))), UNSURE(continuation), UNSURE(operation));
    OUT(appendToBlock, operation);
    LValue pair = nextIndexAndMode(l, base, index, mode, enumerator);
    FTLValueFromBlock slowIndex = OUT(anchor, OUT(castToInt32, OUT(extract, pair, 0))), slowMode = OUT(anchor, OUT(castToInt32, OUT(extract, pair, 1)));
    OUT(jump, continuation);
    OUT(appendToBlock, continuation);
    LValue newIndex = PHI(B3_Int32, ownIndex, ownIndex2, slowIndex), newMode = PHI(B3_Int32, ownMode, ownMode2, slowMode);
    SELF(setTuple, 0, newIndex);
    SELF(setTuple, 1, newMode);
}
FTL_NODE(EnumeratorNextUpdatePropertyName)
{
    LValue index = SELF(lowInt32, FTL_CHILD1), mode = SELF(lowInt32, FTL_CHILD2), enumerator = SELF(lowCell, FTL_CHILD3);
    if (!((uint32_t)node->opInfo2 & (OwnStructureMode | GenericMode))) {
        SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, EnumeratorNextUpdatePropertyName, realmOf(l), index, mode, enumerator));
        return;
    }
    LBasicBlock checkIndex = block(l), outOfBounds = block(l), loadName = block(l), operation = block(l), continuation = block(l);
    OUT(branch, OUT(testIsZero32, mode, NUM(IndexedMode)), UNSURE(checkIndex), UNSURE(operation));
    OUT(appendToBlock, checkIndex);
    OUT(branch, OUT(aboveOrEqual, index, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_endGenericPropertyIndex))), RARELY(outOfBounds), USUALLY(loadName));
    OUT(appendToBlock, outOfBounds);
    FTLValueFromBlock end = OUT(anchor, SELF(weakPointer, &VM_sentinelString(l->graph->vm)->cell));
    OUT(jump, continuation);
    OUT(appendToBlock, loadName);
    LValue names = OUT(loadPtrAt, enumerator, HEAP(JSPropertyNameEnumerator_cachedPropertyNamesVector));
    FTLValueFromBlock name = OUT(anchor, OUT(load64, OUT(baseIndex, HEAP(WriteBarrierBuffer_bufferContents), names, OUT(zeroExtPtr, index), ValueEmpty, 0)));
    OUT(jump, continuation);
    OUT(appendToBlock, operation);
    FTLValueFromBlock slow = OUT(anchor, FTL_VM_CALL(l, B3_Int64, EnumeratorNextUpdatePropertyName, realmOf(l), index, mode, enumerator));
    OUT(jump, continuation);
    OUT(appendToBlock, continuation);
    SELF(setJSValue, PHI(B3_Int64, end, name, slow));
}

/// What reading and writing a named property of the object share: the checks in front, and the place. `generic` takes other modes, `recover` a base that is not what the enumerator was made for.
typedef struct NamedAccess { LBasicBlock generic, recover, continuation, isInline, isOutOfLine; LValue base, index, enumerator, capacity; bool isIndexedAndOwn; } NamedAccess;
static NamedAccess beginNamedAccess(L *l, DFGEdge baseEdge, DFGEdge nameEdge, DFGEdge indexEdge, LValue mode, LValue enumerator, bool isWrite)
{
    const DFGUseKind use = USE(baseEdge);
    NamedAccess a = { .generic = block(l), .continuation = block(l), .isInline = block(l), .isOutOfLine = block(l), .enumerator = enumerator };
    a.base = DFG_isCell(use) ? SELF(lowCellManual, baseEdge) : SELF(lowJSValue, baseEdge);
    a.index = SELF(lowInt32, indexEdge);
    a.isIndexedAndOwn = DFGEdge_node(indexEdge) == DFGEdge_node(nameEdge);
    a.recover = a.isIndexedAndOwn ? block(l) : a.generic;
    LBasicBlock checkIsCell = block(l), checkStructure = block(l), checkPlace = block(l);
    OUT(branch, OUT(testNonZero32, mode, NUM(IndexedMode | GenericMode)), UNSURE(a.generic), UNSURE(checkIsCell));
    OUT(appendToBlock, checkIsCell);
    OUT(branch, SELF(isCell, a.base, SELF(provenType, baseEdge)), USUALLY(checkStructure), RARELY(a.recover));
    OUT(appendToBlock, checkStructure);
    Structure *only = onlyStructure(l, baseEdge);
    LValue id = only ? SELF(weakStructureID, only) : structureIDOf(l, a.base);
    LBasicBlock behindStructure = isWrite ? block(l) : checkPlace;
    OUT(branch, OUT(equal, id, OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_cachedStructureIDForNamesAndOffsets))), USUALLY(behindStructure), RARELY(a.recover));
    if (isWrite) {
        OUT(appendToBlock, behindStructure);
        LValue bits = OUT(load32At, SELF(decodeNonNullStructure, id), HEAP(Structure_bitField));
        OUT(branch, OUT(testNonZero32, bits, NUM(Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_isWatchingReplacement)), RARELY(a.recover), USUALLY(checkPlace));
    }
    OUT(appendToBlock, checkPlace);
    a.capacity = only ? NUM(only->inlineCapacity) : OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_cachedInlineCapacity));
    const bool isAllInline = only && !Structure_isDictionary(only) && !Structure_outOfLineCapacity(Structure_maxOffset(only));
    OUT(branch, isAllInline ? l->out.booleanTrue : OUT(below, a.index, a.capacity), UNSURE(a.isInline), UNSURE(a.isOutOfLine));
    return a;
}
static B3TypedPointer inlinePlace(L *l, const NamedAccess *a)
{
    return OUT(addressIn, &HEAP(properties)->atAnyIndex, OUT(baseIndexScaled, a->base, OUT(zeroExtPtr, a->index), FTLScale_Eight, 0), sizeof(JSObject));
}
static B3TypedPointer outOfLinePlace(L *l, const NamedAccess *a, LValue storage)
{
    LValue place = OUT(signExt32To64, OUT(neg, OUT(sub, a->index, a->capacity)));
    return OUT(addressIn, &HEAP(properties)->atAnyIndex, OUT(baseIndexScaled, storage, place, FTLScale_Eight, 0), -2 * (intptr_t)sizeof(JSValue));
}
/// The lowering of objects has the caches (FTLLowerCaches.c); these call the operation without one, for a tree that has not got them.
LValue FTLLowerDFGToB3_cachedGetByVal(L *l, LValue base, DFGEdge baseEdge, LValue name, DFGEdge property);
void FTLLowerDFGToB3_cachedPutByVal(L *l, AccessType type, LValue base, LValue name, DFGEdge property, LValue value);
__attribute__((weak)) LValue FTLLowerDFGToB3_cachedGetByVal(L *l, LValue base, DFGEdge baseEdge, LValue name, DFGEdge property)
{
    (void)baseEdge, (void)property;
    return FTL_VM_CALL(l, B3_Int64, GetByValGeneric, realmOf(l), base, name);
}
__attribute__((weak)) void FTLLowerDFGToB3_cachedPutByVal(L *l, AccessType type, LValue base, LValue name, DFGEdge property, LValue value)
{
    (void)property;
    LValue args[] = { realmOf(l), base, name, value };
    SELF(vmCall, B3_Void, type == AccessType_PutByValStrict ? operationIDPutByValStrictGeneric : operationIDPutByValSloppyGeneric, 4, args);
}
static LValue getByValImpl(L *l, DFGNode *node, LValue base, LValue name)
{
    const DFGArrayType type = DFGNode_arrayMode(node).type;
    if (type != Array_Generic && type != Array_BigInt64Array && type != Array_BigUint64Array)
        return SELF(getByValBoxed, node);
    SELF(speculateEdge, VAR_CHILD(0));
    SELF(speculateEdge, VAR_CHILD(1));
    if (HashMap_find(&l->graph->slowGetByVal, (uint64_t)(uintptr_t)node))
        return FTL_VM_CALL(l, B3_Int64, GetByValGeneric, realmOf(l), base, name);
    return SELF(cachedGetByVal, base, VAR_CHILD(0), name, VAR_CHILD(1));
}
FTL_NODE(EnumeratorGetByVal)
{
    const DFGEdge storageEdge = VAR_CHILD(2);
    LValue name = SELF(lowJSValueManual, VAR_CHILD(1)), mode = SELF(lowInt32, VAR_CHILD(4)), enumerator = SELF(lowCell, VAR_CHILD(5));
    LValue storage = DFGEdge_node(storageEdge) ? SELF(lowStorage, storageEdge) : NULL;
    const NamedAccess a = beginNamedAccess(l, VAR_CHILD(0), VAR_CHILD(1), VAR_CHILD(3), mode, enumerator, false);
    FTLValueFromBlock results[4];
    uint32_t count = 0;
    OUT(appendToBlock, a.isInline);
    results[count++] = OUT(anchor, OUT(load64, inlinePlace(l, &a)));
    OUT(jump, a.continuation);
    OUT(appendToBlock, a.isOutOfLine);
    results[count++] = OUT(anchor, OUT(load64, outOfLinePlace(l, &a, storage ? storage : OUT(loadPtrAt, a.base, HEAP(JSObject_butterfly)))));
    OUT(jump, a.continuation);
    OUT(appendToBlock, a.generic);
    results[count++] = OUT(anchor, getByValImpl(l, node, a.base, name));
    OUT(jump, a.continuation);
    if (a.isIndexedAndOwn) {
        OUT(appendToBlock, a.recover);
        results[count++] = OUT(anchor, FTL_VM_CALL(l, B3_Int64, EnumeratorRecoverNameAndGetByVal, realmOf(l), a.base, a.index, enumerator));
        OUT(jump, a.continuation);
    }
    OUT(appendToBlock, a.continuation);
    SELF(setJSValue, OUT(phi, B3_Int64, count, results));
}
FTL_NODE(EnumeratorPutByVal)
{
    LValue name = SELF(lowJSValueManual, VAR_CHILD(1)), value = SELF(lowJSValue, VAR_CHILD(2)), mode = SELF(lowInt32, VAR_CHILD(5)), enumerator = SELF(lowCell, VAR_CHILD(6));
    const bool isStrict = !DFGNode_ecmaMode(node);
    const NamedAccess a = beginNamedAccess(l, VAR_CHILD(0), VAR_CHILD(1), VAR_CHILD(4), mode, enumerator, true);
    OUT(appendToBlock, a.isInline);
    OUT(store64, value, inlinePlace(l, &a));
    OUT(jump, a.continuation);
    OUT(appendToBlock, a.isOutOfLine);
    OUT(store64, value, outOfLinePlace(l, &a, OUT(loadPtrAt, a.base, HEAP(JSObject_butterfly))));
    OUT(jump, a.continuation);
    OUT(appendToBlock, a.generic);
    SELF(cachedPutByVal, isStrict ? AccessType_PutByValStrict : AccessType_PutByValSloppy, a.base, name, VAR_CHILD(1), value);
    OUT(jump, a.continuation);
    if (a.isIndexedAndOwn) {
        OUT(appendToBlock, a.recover);
        FTL_VM_CALL(l, B3_Void, EnumeratorRecoverNameAndPutByVal, realmOf(l), a.base, value, NUM(isStrict), a.index, enumerator);
        OUT(jump, a.continuation);
    }
    OUT(appendToBlock, a.continuation);
}
static void enumeratorHasProperty(L *l, DFGNode *node, JITOperationID operation)
{
    const DFGEdge baseEdge = VAR_CHILD(0);
    LValue base = USE(baseEdge) == CellUse ? SELF(lowCell, baseEdge) : SELF(lowJSValue, baseEdge), name = SELF(lowJSValue, VAR_CHILD(1));
    LValue index = SELF(lowInt32, VAR_CHILD(2)), mode = SELF(lowInt32, VAR_CHILD(3)), enumerator = SELF(lowCell, VAR_CHILD(4));
    LBasicBlock isNamed = block(l), isCellBlock = block(l), matches = block(l), operationBlock = block(l), continuation = block(l);
    OUT(branch, OUT(testNonZero32, mode, NUM(OwnStructureMode)), UNSURE(isNamed), UNSURE(operationBlock));
    OUT(appendToBlock, isNamed);
    OUT(branch, SELF(isCell, base, SELF(provenType, baseEdge)), USUALLY(isCellBlock), RARELY(operationBlock));
    OUT(appendToBlock, isCellBlock);
    OUT(branch, OUT(equal, structureIDOf(l, base), OUT(load32At, enumerator, HEAP(JSPropertyNameEnumerator_cachedStructureIDForNames))), USUALLY(matches), RARELY(operationBlock));
    OUT(appendToBlock, matches);
    FTLValueFromBlock named = OUT(anchor, l->out.booleanTrue);
    OUT(jump, continuation);
    OUT(appendToBlock, operationBlock);
    LValue args[] = { realmOf(l), base, name, index, mode };
    FTLValueFromBlock slow = OUT(anchor, SELF(unboxBoolean, SELF(vmCall, B3_Int64, operation, 5, args)));
    OUT(jump, continuation);
    OUT(appendToBlock, continuation);
    SELF(setBoolean, PHI(B3_Int32, named, slow));
}
FTL_NODE(EnumeratorInByVal) { enumeratorHasProperty(l, node, operationIDEnumeratorInByVal); }
FTL_NODE(EnumeratorHasOwnProperty) { enumeratorHasProperty(l, node, operationIDEnumeratorHasOwnProperty); }
