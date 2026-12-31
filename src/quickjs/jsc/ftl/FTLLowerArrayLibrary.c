/// Lists as a whole in the lowering from the graph of the DFG to B3: slice, splice, concat, join, indexOf, includes, shift, unshift, and the nodes that only call an operation. JavaScriptCore:
/// ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "FTLLowerArrays.h"
#include "FTLLowerSupport.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

Structure *VM_cellButterflyOnlyAtomStringsStructure(VM *vm), *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingMode),
    *JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(JSGlobalObject *ctx, uint8_t indexingType);

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define LOW(name) FTLLowerDFGToB3_low##name
#define SET(name) FTLLowerDFGToB3_set##name
#define OUT(name) FTLOutput_##name
#define O (&l->out)
#define AT(name) (&l->heaps->name)
#define EXIT_IF(kind, condition) FTLLowerDFGToB3_speculate(l, ExitKind_##kind, FTL_NO_VALUE, NULL, condition)
#define BLOCK() FTLOutput_newBlock(&l->out)
#define NUM(n) FTLOutput_constInt32(&l->out, (int32_t)(n))
#define WORD(n) FTLOutput_constInt64(&l->out, (int64_t)(n))
#define ID(name) operationID##name

/// JSArray::shiftThreshold: the generator of elements's number, see DFGSpeculativeJITElements.c.
enum { arrayIndexOfVectorizedThreshold = 32, shiftThreshold = 64 };
static const uint64_t emptyDouble = UINT64_C(0x7ff8000000000000);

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
static LValue realm(L *l) { return SELF(weakPointer)(l, (JSCell *)SELF(globalObject)(l)); }
static LValue vectorLength(L *l, LValue storage) { return OUT(load32NonNegativeAt)(O, storage, AT(Butterfly_vectorLength)); }
static void keepAlive(L *l, LValue v) { SELF(ensureStillAliveHere)(l, 1, &v); }
static B3TypedPointer place(L *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index) { return OUT(baseIndex)(O, heap, storage, index, ValueEmpty, 0); }

/// The values that one node gives, each at the end of its block.
typedef struct Results { uint32_t count; FTLValueFromBlock from[8]; } Results;
static void give(L *l, Results *r, LValue v)
{
    FTL_ASSERT(r->count < 8);
    r->from[r->count++] = OUT(anchor)(O, v);
}
static LValue taken(L *l, B3Type type, const Results *r) { return OUT(phi)(O, type, r->count, r->from); }

/// populateSliceRange: a place that may count from the end, held inside the list.
static LValue pickIndex(L *l, LValue index, LValue length)
{
    LValue fromEnd = OUT(add)(O, length, index);
    return OUT(select)(O, OUT(greaterThanOrEqual)(O, index, O->int32Zero), OUT(select)(O, OUT(above)(O, index, length), length, index),
        OUT(select)(O, OUT(lessThan)(O, fromEnd, O->int32Zero), O->int32Zero, fromEnd));
}

FTL_NODE(ArraySlice)
{
    const uint32_t children = countOf(l, node);
    LValue source = LOW(Cell)(l, childOf(l, node, 0)), storage = LOW(Storage)(l, childOf(l, node, children - 1)), inputLength = OUT(load32At)(O, storage, AT(Butterfly_publicLength));
    LValue start = O->int32Zero, length = inputLength;
    if (children != 2) {
        LValue from = LOW(Int32)(l, childOf(l, node, 1)), to = children != 3 ? LOW(Int32)(l, childOf(l, node, 2)) : NULL;
        start = pickIndex(l, from, inputLength);
        LValue end = to ? pickIndex(l, to, inputLength) : inputLength;
        length = OUT(select)(O, OUT(belowOrEqual)(O, start, end), OUT(sub)(O, end, start), O->int32Zero);
    }
    JSGlobalObject *ctx = SELF(globalObject)(l);
#define STRUCTURE(shape) SELF(weakStructure)(l, DFGGraph_registerStructure(l->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | (shape))))
    LValue indexingType = OUT(bitAnd)(O, OUT(load8ZeroExt32At)(O, source, AT(JSCell_indexingTypeAndMisc)), NUM(IsArray | IndexingShapeMask));
    LValue structure = OUT(select)(O, OUT(equal)(O, indexingType, NUM(IsArray | Int32Shape)), STRUCTURE(Int32Shape),
        OUT(select)(O, OUT(equal)(O, indexingType, NUM(IsArray | ContiguousShape)), STRUCTURE(ContiguousShape), STRUCTURE(DoubleShape)));
#undef STRUCTURE
    const FTLArrayValues result = SELF(allocateJSArray)(l, length, length, structure, indexingType, false, false);
    keepAlive(l, source);
    LBasicBlock loop = BLOCK(), continuation = BLOCK();
    length = OUT(zeroExtPtr)(O, length);
    FTLValueFromBlock firstLoad = OUT(anchor)(O, OUT(zeroExtPtr)(O, start)), firstStore = OUT(anchor)(O, O->intPtrZero);
    OUT(branch)(O, OUT(below)(O, O->intPtrZero, length), unsure(loop), unsure(continuation));
    LBasicBlock last = OUT(appendTo)(O, loop, continuation);
    LValue storeIndex = OUT(phi)(O, B3_Int64, 1, &firstStore), loadIndex = OUT(phi)(O, B3_Int64, 1, &firstLoad);
    LValue value = OUT(load64)(O, OUT(addressIn)(O, AT(root), OUT(baseIndexScaled)(O, storage, loadIndex, FTLScale_Eight, 0), 0));
    OUT(store64)(O, value, OUT(addressIn)(O, AT(root), OUT(baseIndexScaled)(O, result.butterfly, storeIndex, FTLScale_Eight, 0), 0));
    LValue next = OUT(add)(O, storeIndex, O->intPtrOne);
    OUT(addIncomingToPhi)(storeIndex, OUT(anchor)(O, next));
    OUT(addIncomingToPhi)(loadIndex, OUT(anchor)(O, OUT(add)(O, loadIndex, O->intPtrOne)));
    OUT(branch)(O, OUT(below)(O, next, length), unsure(loop), unsure(continuation));
    OUT(appendTo)(O, continuation, last);
    SELF(mutatorFence)(l);
    SET(JSValue)(l, result.array);
}

/// An operation that gives NULL for lists that are not simple any more: then the code leaves.
static void listOrExit(L *l, LValue result)
{
    EXIT_IF(ExoticObjectMode, OUT(isNull)(O, result));
    SET(JSValue)(l, result);
}
FTL_NODE(ArrayConcatArray) { listOrExit(l, FTL_VM_CALL(l, B3_Int64, ArrayConcatArray, realm(l), LOW(Cell)(l, FTL_CHILD1), LOW(Cell)(l, FTL_CHILD2))); }
FTL_NODE(ArrayConcatAppendOne) { listOrExit(l, FTL_VM_CALL(l, B3_Int64, ArrayConcatAppendOne, realm(l), LOW(Cell)(l, FTL_CHILD1), LOW(JSValue)(l, FTL_CHILD2))); }
FTL_NODE(ArrayJoin)
{
    LValue array = LOW(Cell)(l, childOf(l, node, 0));
    const DFGEdge separator = childOf(l, node, 1);
    if (DFGEdge_useKind(separator) == StringUse)
        listOrExit(l, FTL_VM_CALL(l, B3_Int64, ArrayJoin, realm(l), array, LOW(String)(l, separator)));
    else
        listOrExit(l, FTL_VM_CALL(l, B3_Int64, ArrayJoinGeneric, realm(l), array, LOW(JSValue)(l, separator)));
}
FTL_NODE(ArraySplice)
{
    const uint32_t refCount = node->refCount - !!(node->flags & NodeMustGenerate), insertionCount = countOf(l, node) - 3;
    LValue base = LOW(Cell)(l, childOf(l, node, 0));
    SELF(speculateArrayCell)(l, childOf(l, node, 0), base);
    LValue index = LOW(Int32)(l, childOf(l, node, 1)), deleteCount = LOW(Int32)(l, childOf(l, node, 2));
    EncodedJSValue *buffer = insertionCount ? (EncodedJSValue *)VM_scratchBufferForSize(l->graph->vm, sizeof(EncodedJSValue) * insertionCount)->values : NULL;
    for (uint32_t i = 0; i < insertionCount; i++)
        OUT(store64)(O, LOW(JSValue)(l, childOf(l, node, i + 3)), OUT(absolute)(O, buffer + i));
    LValue args[] = { realm(l), base, index, deleteCount, OUT(constIntPtr)(O, buffer), NUM(insertionCount) };
    SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, refCount ? ID(ArraySplice) : ID(ArraySpliceIgnoreResult), 6, args));
}

/// What indexOf and includes share. `index` and `length` are words; a found place comes as a word, or as true.
typedef struct Search { bool isIncludes; LValue base, storage, start, length; } Search;
static LValue foundAt(L *l, const Search *s, LValue index) { return s->isIncludes ? OUT(constBool)(O, true) : OUT(castToInt32)(O, index); }
static LValue foundNowhere(L *l, const Search *s) { return s->isIncludes ? OUT(constBool)(O, false) : NUM(-1); }
static void setFound(L *l, const Search *s, LValue v)
{
    if (s->isIncludes)
        SET(Boolean)(l, v);
    else
        SET(Int32)(l, v);
}
static LValue loopIndex(L *l, FTLValueFromBlock first) { return OUT(phi)(O, B3_Int64, 1, &first); }
static void nextIndex(L *l, LValue index, LBasicBlock header)
{
    OUT(addIncomingToPhi)(index, OUT(anchor)(O, OUT(add)(O, index, O->intPtrOne)));
    OUT(jump)(O, header);
}

/// Numbers: a loop for short lists, an operation from arrayIndexOfVectorizedThreshold on. A hole is never equal to the number sought.
static void searchNumber(L *l, const Search *s, DFGEdge edge)
{
    const bool isDouble = DFGEdge_useKind(edge) == DoubleRepUse;
    LValue sought;
    if (isDouble)
        sought = LOW(Double)(l, edge);
    else {
        SELF(speculateEdge)(l, edge);
        sought = LOW(JSValueManual)(l, edge);
    }
    LBasicBlock vectorized = BLOCK(), header = BLOCK(), body = BLOCK(), next = BLOCK(), notFound = BLOCK(), continuation = BLOCK();
    FTLValueFromBlock first = OUT(anchor)(O, s->start);
    OUT(branch)(O, OUT(aboveOrEqual)(O, OUT(sub)(O, s->length, s->start), WORD(arrayIndexOfVectorizedThreshold)), unsure(vectorized), unsure(header));
    Results results = { 0 };
    LBasicBlock last = OUT(appendTo)(O, vectorized, header);
    LValue args[] = { s->storage, sought, OUT(castToInt32)(O, s->start) };
    give(l, &results, SELF(vmCall)(l, B3_Int32, isDouble ? s->isIncludes ? ID(ArrayIncludesDouble) : ID(ArrayIndexOfDouble)
        : s->isIncludes ? ID(ArrayIncludesNonStringIdentityValueContiguous) : ID(ArrayIndexOfNonStringIdentityValueContiguous), 3, args));
    OUT(jump)(O, continuation);
    OUT(appendTo)(O, header, body);
    LValue index = loopIndex(l, first);
    OUT(branch)(O, OUT(notEqual)(O, index, s->length), usually(body), rarely(notFound));
    OUT(appendTo)(O, body, next);
    give(l, &results, foundAt(l, s, index));
    LValue isSame = isDouble ? OUT(doubleEqual)(O, OUT(loadDouble)(O, place(l, AT(indexedDoubleProperties), s->storage, index)), sought)
                             : OUT(equal)(O, OUT(load64)(O, place(l, AT(indexedInt32Properties), s->storage, index)), sought);
    OUT(branch)(O, isSame, rarely(continuation), usually(next));
    OUT(appendTo)(O, next, notFound);
    nextIndex(l, index, header);
    OUT(appendTo)(O, notFound, continuation);
    give(l, &results, foundNowhere(l, s));
    OUT(jump)(O, continuation);
    OUT(appendTo)(O, continuation, last);
    keepAlive(l, s->base);
    setFound(l, s, taken(l, B3_Int32, &results));
}

static bool isCopyOnWriteArrayWithContiguous(L *l, DFGEdge base)
{
    const DFGStructureAbstractValue *structures = &SELF(abstractValue)(l, base)->structure;
    if (!DFGStructureAbstractValue_isFinite(structures))
        return false;
    const Structure *only = DFGStructureAbstractValue_onlyStructure(structures);
    return only && only == JSGlobalObject_originalArrayStructureForIndexingType(SELF(globalObject)(l), IsArray | ContiguousShape | CopyOnWrite);
}
/// The letters of a constant text that is an atom already. JavaScriptCore also makes an atom of each other constant of up to maxFoldedIdentifierLength letters here; without one the text is sought like
/// any other.
static const StringImpl *constantAtom(DFGEdge e)
{
    DFGNode *n = DFGEdge_node(e);
    const StringImpl *letters = NULL;
    JSValue v = ValueEmpty;
    if (n->op == DFG_LazyJSConstant) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(n);
        if (lazy->kind == DFG_KnownStringImpl)
            letters = lazy->letters;
        else if (lazy->kind == DFG_KnownValue)
            v = lazy->value->value;
    } else if (n->op == DFG_JSConstant)
        v = DFGNode_constant(n)->value;
    if (v != ValueEmpty && JSValue_isCell(v) && ((const JSCell *)(uintptr_t)v)->type == StringType) {
        const uintptr_t fiber = __atomic_load_n(&((const JSString *)(uintptr_t)v)->fiber, __ATOMIC_ACQUIRE);
        letters = fiber & isRopeInPointer ? NULL : (const StringImpl *)fiber;
    }
    return letters && letters->hashAndFlags & StringImpl_flagIsAtom ? letters : NULL;
}
static LValue hasFlag(L *l, LValue letters, uint32_t flag) { return OUT(testNonZero32)(O, OUT(load32At)(O, letters, AT(StringImpl_state)), NUM(flag)); }
static LValue hasNotFlag(L *l, LValue letters, uint32_t flag) { return OUT(testIsZero32)(O, OUT(load32At)(O, letters, AT(StringImpl_state)), NUM(flag)); }
static LValue lettersOf(L *l, LValue string) { return OUT(loadPtrAt)(O, string, l->heaps->JSString_value); }
static LValue isRope(L *l, LValue string) { return OUT(testNonZeroPtr)(O, lettersOf(l, string), WORD(isRopeInPointer)); }
static LValue wordAt(L *l, LValue data, LValue offset) { return OUT(load64)(O, OUT(addressIn)(O, &l->heaps->characters8.atAnyIndex, OUT(add)(O, data, offset), 0)); }
static LValue byteAt(L *l, LValue data, LValue index) { return OUT(load8ZeroExt32)(O, place(l, AT(characters8), data, OUT(zeroExtPtr)(O, index))); }

/// Equal letters of `n` > 0 bytes: words of eight from the end, then the first eight again.
static void compareLetters(L *l, LValue left, LValue right, LValue n, LBasicBlock before, LBasicBlock isSame, LBasicBlock isOther)
{
    LBasicBlock bytes = BLOCK(), bytesEnd = BLOCK(), wordsStart = BLOCK(), words = BLOCK(), wordsEnd = BLOCK(), tail = BLOCK(), tailLoad = BLOCK();
    FTLValueFromBlock firstByte = OUT(anchor)(O, n);
    OUT(branch)(O, OUT(below)(O, n, NUM(sizeof(void *))), usually(bytes), rarely(wordsStart));
    OUT(appendTo)(O, bytes, bytesEnd);
    LValue top = OUT(phi)(O, B3_Int32, 1, &firstByte), at = OUT(sub)(O, top, O->int32One);
    OUT(branch)(O, OUT(notEqual)(O, byteAt(l, left, at), byteAt(l, right, at)), unsure(isOther), unsure(bytesEnd));
    OUT(appendTo)(O, bytesEnd, wordsStart);
    OUT(addIncomingToPhi)(top, OUT(anchor)(O, at));
    OUT(branch)(O, OUT(notZero32)(O, at), unsure(bytes), unsure(isSame));
    OUT(appendTo)(O, wordsStart, words);
    FTLValueFromBlock firstWord = OUT(anchor)(O, OUT(zeroExtPtr)(O, n));
    OUT(jump)(O, words);
    OUT(appendTo)(O, words, wordsEnd);
    LValue wordTop = OUT(phi)(O, B3_Int64, 1, &firstWord), offset = OUT(sub)(O, wordTop, WORD(sizeof(void *)));
    OUT(branch)(O, OUT(notEqual)(O, wordAt(l, left, offset), wordAt(l, right, offset)), unsure(isOther), unsure(wordsEnd));
    OUT(appendTo)(O, wordsEnd, tail);
    OUT(addIncomingToPhi)(wordTop, OUT(anchor)(O, offset));
    OUT(branch)(O, OUT(aboveOrEqual)(O, offset, WORD(sizeof(void *))), unsure(words), unsure(tail));
    OUT(appendTo)(O, tail, tailLoad);
    OUT(branch)(O, OUT(isNull)(O, offset), unsure(isSame), unsure(tailLoad));
    OUT(appendTo)(O, tailLoad, before);
    OUT(branch)(O, OUT(notEqual)(O, wordAt(l, left, O->intPtrZero), wordAt(l, right, O->intPtrZero)), unsure(isOther), unsure(isSame));
}

/// The questions at the front of each loop over texts: is there a place left, is it a cell, is it a text? Behind it the current block is the one of a text.
typedef struct Walk { LBasicBlock header, next; LValue index, element; } Walk;
static Walk beginWalk(L *l, const Search *s, LBasicBlock header, LBasicBlock next, LBasicBlock notFound, FTLValueFromBlock first)
{
    LBasicBlock checkEmpty = BLOCK(), checkCell = BLOCK(), checkString = BLOCK(), isText = BLOCK();
    OUT(appendToBlock)(O, header);
    Walk w = { header, next, loopIndex(l, first), NULL };
    OUT(branch)(O, OUT(notEqual)(O, w.index, s->length), usually(checkEmpty), rarely(notFound));
    OUT(appendToBlock)(O, checkEmpty);
    w.element = OUT(load64)(O, place(l, AT(indexedContiguousProperties), s->storage, w.index));
    OUT(branch)(O, OUT(isZero64)(O, w.element), rarely(next), usually(checkCell));
    OUT(appendToBlock)(O, checkCell);
    OUT(branch)(O, SELF(isCell)(l, w.element, SpecFullTop), usually(checkString), rarely(next));
    OUT(appendToBlock)(O, checkString);
    OUT(branch)(O, SELF(isString)(l, w.element, SpecFullTop), usually(isText), rarely(next));
    OUT(appendToBlock)(O, isText);
    return w;
}
static void searchString(L *l, const Search *s, DFGEdge baseEdge, DFGEdge edge)
{
    LValue sought = LOW(Cell)(l, edge);
    SELF(speculateStringCell)(l, edge, sought);
    const bool isLiteral = isCopyOnWriteArrayWithContiguous(l, baseEdge);
    const StringImpl *constant = constantAtom(edge);
    const bool isKnownAtom = constant || !DFGAbstractInterpreter_needsTypeCheck(&l->state, edge, SpecStringIdent | ~SpecString);
    LBasicBlock behindRope = BLOCK(), atomSearch = BLOCK(), atomHeader = BLOCK(), atomNext = BLOCK(), atomBailout = BLOCK(), atomNotFound = BLOCK(), check8Bit = BLOCK(), header = BLOCK(), next = BLOCK(),
        notFound = BLOCK(), slowFromLoop = BLOCK(), slowCase = BLOCK(), continuation = BLOCK();
    Results results = { 0 }, slowIndex = { 0 }, resume = { 0 };

    LValue letters = constant ? OUT(constIntPtr)(O, constant) : lettersOf(l, sought);
    give(l, &slowIndex, s->start);
    OUT(branch)(O, isKnownAtom ? O->booleanFalse : isRope(l, sought), rarely(slowCase), usually(behindRope));
    OUT(appendToBlock)(O, behindRope);
    if (isLiteral) {
        LBasicBlock checkSought = BLOCK(), literalHeader = BLOCK(), literalBody = BLOCK(), literalNext = BLOCK(), literalNotFound = BLOCK();
        LValue id = OUT(load32At)(O, OUT(sub)(O, s->storage, WORD(offsetof(JSCellButterfly, values))), AT(JSCell_structureID));
        OUT(branch)(O, OUT(equal)(O, id, SELF(weakStructureID)(l, DFGGraph_registerStructure(l->graph, VM_cellButterflyOnlyAtomStringsStructure(l->graph->vm)))), unsure(checkSought), unsure(atomSearch));
        OUT(appendToBlock)(O, checkSought);
        FTLValueFromBlock first = OUT(anchor)(O, s->start);
        give(l, &slowIndex, s->start);
        OUT(branch)(O, isKnownAtom ? O->booleanFalse : hasNotFlag(l, letters, StringImpl_flagIsAtom), rarely(slowCase), usually(literalHeader));
        OUT(appendToBlock)(O, literalHeader);
        LValue index = loopIndex(l, first);
        OUT(branch)(O, OUT(notEqual)(O, index, s->length), usually(literalBody), rarely(literalNotFound));
        OUT(appendToBlock)(O, literalBody);
        give(l, &results, foundAt(l, s, index));
        LValue element = OUT(load64)(O, place(l, AT(indexedContiguousProperties), s->storage, index));
        OUT(branch)(O, OUT(equal)(O, lettersOf(l, element), letters), rarely(continuation), usually(literalNext));
        OUT(appendToBlock)(O, literalNext);
        nextIndex(l, index, literalHeader);
        OUT(appendToBlock)(O, literalNotFound);
        give(l, &results, foundNowhere(l, s));
        OUT(jump)(O, continuation);
    } else
        OUT(jump)(O, atomSearch);

    OUT(appendToBlock)(O, atomSearch);
    FTLValueFromBlock firstAtom = OUT(anchor)(O, s->start);
    give(l, &resume, s->start);
    OUT(branch)(O, isKnownAtom ? O->booleanFalse : hasNotFlag(l, letters, StringImpl_flagIsAtom), unsure(check8Bit), unsure(atomHeader));
    const Walk atoms = beginWalk(l, s, atomHeader, atomNext, atomNotFound, firstAtom);
    LBasicBlock compareAtom = BLOCK();
    OUT(branch)(O, OUT(testNonZero32)(O, OUT(load8ZeroExt32At)(O, atoms.element, AT(JSCell_typeInfoFlags)), NUM(TypeInfoPerCellBit)), usually(compareAtom), rarely(atomBailout));
    OUT(appendToBlock)(O, compareAtom);
    give(l, &results, foundAt(l, s, atoms.index));
    OUT(branch)(O, OUT(equal)(O, lettersOf(l, atoms.element), letters), rarely(continuation), usually(atomNext));
    OUT(appendToBlock)(O, atomNext);
    nextIndex(l, atoms.index, atomHeader);
    OUT(appendToBlock)(O, atomBailout);
    give(l, &resume, atoms.index);
    OUT(jump)(O, check8Bit);
    OUT(appendToBlock)(O, atomNotFound);
    give(l, &results, foundNowhere(l, s));
    OUT(jump)(O, continuation);

    OUT(appendToBlock)(O, check8Bit);
    LValue resumeIndex = taken(l, B3_Int64, &resume);
    FTLValueFromBlock first = OUT(anchor)(O, resumeIndex);
    give(l, &slowIndex, resumeIndex);
    LValue soughtLength = constant ? NUM(constant->length) : OUT(load32At)(O, letters, AT(StringImpl_length));
    OUT(branch)(O, constant ? OUT(constBool)(O, !(constant->hashAndFlags & StringImpl_flagIs8Bit)) : hasNotFlag(l, letters, StringImpl_flagIs8Bit), unsure(slowCase), unsure(header));
    const Walk w = beginWalk(l, s, header, next, notFound, first);
    LBasicBlock checkRope = BLOCK(), checkRopeLength = BLOCK(), compareLengths = BLOCK(), checkElement8Bit = BLOCK(), checkNonEmpty = BLOCK(), loadBytes = BLOCK(), isSame = BLOCK();
    OUT(branch)(O, OUT(equal)(O, w.element, sought), rarely(isSame), usually(checkRope));
    OUT(appendToBlock)(O, checkRope);
    OUT(branch)(O, isRope(l, w.element), rarely(checkRopeLength), usually(compareLengths));
    OUT(appendToBlock)(O, compareLengths);
    LValue elementLetters = lettersOf(l, w.element), elementLength = OUT(load32At)(O, elementLetters, AT(StringImpl_length));
    OUT(branch)(O, OUT(notEqual)(O, elementLength, soughtLength), unsure(next), unsure(checkElement8Bit));
    OUT(appendToBlock)(O, checkElement8Bit);
    OUT(branch)(O, hasFlag(l, elementLetters, StringImpl_flagIs8Bit), usually(checkNonEmpty), rarely(slowFromLoop));
    OUT(appendToBlock)(O, checkNonEmpty);
    OUT(branch)(O, OUT(isZero32)(O, elementLength), rarely(isSame), usually(loadBytes));
    OUT(appendToBlock)(O, loadBytes);
    LValue elementData = OUT(loadPtrAt)(O, elementLetters, AT(StringImpl_data));
    LValue soughtData = constant && constant->hashAndFlags & StringImpl_flagIs8Bit ? OUT(constIntPtr)(O, constant->data) : OUT(loadPtrAt)(O, letters, AT(StringImpl_data));
    compareLetters(l, elementData, soughtData, elementLength, checkRopeLength, isSame, next);
    OUT(appendToBlock)(O, checkRopeLength);
    OUT(branch)(O, OUT(notEqual)(O, OUT(load32NonNegativeAt)(O, w.element, AT(JSRopeString_length)), soughtLength), usually(next), rarely(slowFromLoop));
    OUT(appendToBlock)(O, isSame);
    give(l, &results, foundAt(l, s, w.index));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, next);
    nextIndex(l, w.index, header);
    OUT(appendToBlock)(O, notFound);
    give(l, &results, foundNowhere(l, s));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, slowFromLoop);
    give(l, &slowIndex, w.index);
    OUT(jump)(O, slowCase);

    OUT(appendToBlock)(O, slowCase);
    LValue args[] = { realm(l), s->storage, sought, OUT(castToInt32)(O, taken(l, B3_Int64, &slowIndex)) };
    give(l, &results, SELF(vmCall)(l, B3_Int32, s->isIncludes ? ID(ArrayIncludesString) : isLiteral ? ID(CopyOnWriteArrayIndexOfString) : ID(ArrayIndexOfString), 4, args));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, continuation);
    keepAlive(l, s->base);
    setFound(l, s, taken(l, B3_Int32, &results));
}
static void searchArray(L *l, DFGNode *node)
{
    const DFGEdge baseEdge = childOf(l, node, 0), edge = childOf(l, node, 1);
    const uint32_t children = countOf(l, node);
    const uint8_t type = DFGNode_arrayMode(node).type;
    Search s = { .isIncludes = node->op == DFG_ArrayIncludes, .base = LOW(Cell)(l, baseEdge), .storage = LOW(Storage)(l, childOf(l, node, children - 1)) };
    LValue length = OUT(load32At)(O, s.storage, AT(Butterfly_publicLength)), start = children == 4 ? pickIndex(l, LOW(Int32)(l, childOf(l, node, 2)), length) : O->int32Zero;
    s.length = OUT(zeroExtPtr)(O, length), s.start = OUT(zeroExtPtr)(O, start);
    LValue sought;
    switch (DFGEdge_useKind(edge)) {
    case Int32Use: case DoubleRepUse:
        FTL_ASSERT(type == (DFGEdge_useKind(edge) == Int32Use ? Array_Int32 : Array_Double));
        searchNumber(l, &s, edge);
        return;
    case StringUse:
        FTL_ASSERT(type == Array_Contiguous);
        searchString(l, &s, baseEdge, edge);
        return;
    case ObjectUse: sought = LOW(Object)(l, edge); break;
    case SymbolUse: sought = LOW(Symbol)(l, edge); break;
    case OtherUse:
        SELF(speculateEdge)(l, edge);
        sought = LOW(JSValueManual)(l, edge);
        break;
    default: {
        FTL_ASSERT(DFGEdge_useKind(edge) == UntypedUse);
        sought = LOW(JSValue)(l, edge);
        LValue result;
        if (type == Array_Double) {
            LValue args[] = { s.storage, sought, start };
            result = SELF(vmCall)(l, B3_Int32, s.isIncludes ? ID(ArrayIncludesValueDouble) : ID(ArrayIndexOfValueDouble), 3, args);
        } else {
            FTL_ASSERT(type == Array_Int32 || type == Array_Contiguous);
            LValue args[] = { realm(l), s.storage, sought, start };
            result = SELF(vmCall)(l, B3_Int32, type == Array_Int32 ? s.isIncludes ? ID(ArrayIncludesValueInt32) : ID(ArrayIndexOfValueInt32)
                : s.isIncludes ? ID(ArrayIncludesValueInt32OrContiguous) : ID(ArrayIndexOfValueInt32OrContiguous), 4, args);
        }
        keepAlive(l, s.base);
        setFound(l, &s, result);
        return;
    }
    }
    FTL_ASSERT(type == Array_Contiguous);
    LValue args[] = { s.storage, sought, start };
    setFound(l, &s, SELF(vmCall)(l, B3_Int32, s.isIncludes ? ID(ArrayIncludesNonStringIdentityValueContiguous) : ID(ArrayIndexOfNonStringIdentityValueContiguous), 3, args));
}
FTL_NODE(ArrayIndexOf) { searchArray(l, node); }
FTL_NODE(ArrayIncludes) { searchArray(l, node); }

FTL_NODE(ArrayShift)
{
    LValue base = LOW(Cell)(l, FTL_CHILD1), storage = LOW(Storage)(l, FTL_CHILD2);
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    FTL_ASSERT(mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous);
    const bool isDouble = mode.type == Array_Double, canShiftElements = DFGArrayMode_isInBoundsSaneChain(mode);
    LBasicBlock checkLengthOne = BLOCK(), loadCase = BLOCK(), fastDone = BLOCK(), slowCase = BLOCK(), continuation = BLOCK(), moreThanOne = canShiftElements ? BLOCK() : slowCase;
    LValue length = OUT(load32At)(O, storage, AT(Butterfly_publicLength));
    Results results = { 0 };
    give(l, &results, WORD(ValueUndefined));
    OUT(branch)(O, OUT(isZero32)(O, length), rarely(continuation), usually(checkLengthOne));
    OUT(appendToBlock)(O, checkLengthOne);
    OUT(branch)(O, OUT(equal)(O, length, O->int32One), rarely(loadCase), usually(moreThanOne));
    if (canShiftElements) {
        LBasicBlock shiftElements = BLOCK();
        OUT(appendToBlock)(O, moreThanOne);
        OUT(branch)(O, OUT(above)(O, length, NUM(shiftThreshold)), rarely(slowCase), usually(shiftElements));
        OUT(appendToBlock)(O, shiftElements);
        LValue args[] = { l->vmValue, base };
        LValue shifted = SELF(vmCall)(l, B3_Int64, isDouble ? ID(ArrayShiftElementsDouble) : mode.type == Array_Int32 ? ID(ArrayShiftElementsInt32) : ID(ArrayShiftElementsContiguous), 2, args);
        give(l, &results, shifted);
        OUT(branch)(O, OUT(notZero64)(O, shifted), usually(continuation), rarely(slowCase));
    }
    OUT(appendToBlock)(O, loadCase);
    B3TypedPointer first = place(l, B3AbstractHeapRepository_forArrayType(l->heaps, mode.type), storage, O->intPtrZero);
    LValue value = isDouble ? OUT(loadDouble)(O, first) : OUT(load64)(O, first);
    OUT(branch)(O, isDouble ? OUT(doubleEqual)(O, value, value) : OUT(notZero64)(O, value), usually(fastDone), rarely(slowCase));
    OUT(appendToBlock)(O, fastDone);
    OUT(store64)(O, WORD(isDouble ? emptyDouble : ValueEmpty), first);
    OUT(store32At)(O, O->int32Zero, storage, AT(Butterfly_publicLength));
    give(l, &results, isDouble ? SELF(boxDouble)(l, value) : value);
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, slowCase);
    give(l, &results, FTL_VM_CALL(l, B3_Int64, ArrayShift, realm(l), base));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, continuation);
    SET(JSValue)(l, taken(l, B3_Int64, &results));
}

static LValue lowElement(L *l, DFGEdge e, bool isDouble)
{
    SELF(speculateEdge)(l, e);
    return isDouble ? LOW(Double)(l, e) : LOW(JSValueManual)(l, e);
}
static void storeElement(L *l, LValue v, B3TypedPointer to, bool isDouble)
{
    if (isDouble)
        OUT(storeDouble)(O, v, to);
    else
        OUT(store64)(O, v, to);
}
FTL_NODE(ArrayUnshift)
{
    const DFGArrayType type = (DFGArrayType)DFGNode_arrayMode(node).type;
    FTL_ASSERT(type == Array_Int32 || type == Array_Double || type == Array_Contiguous);
    const uint32_t count = countOf(l, node) - 2;
    const bool isDouble = type == Array_Double;
    LValue base = LOW(Cell)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 0));
    B3IndexedAbstractHeap *heap = B3AbstractHeapRepository_forArrayType(l->heaps, type);
    if (count != 1) {
        for (uint32_t i = 0; i < count; i++)
            SELF(speculateEdge)(l, childOf(l, node, i + 2));
        LValue buffer = OUT(constIntPtr)(O, VM_scratchBufferForSize(l->graph->vm, sizeof(EncodedJSValue) * count)->values);
        for (uint32_t i = 0; i < count; i++) {
            const DFGEdge e = childOf(l, node, i + 2);
            storeElement(l, isDouble ? LOW(Double)(l, e) : LOW(JSValueManual)(l, e), OUT(baseIndex)(O, heap, buffer, WORD(i), JSValue_fromInt32((int32_t)i), 0), isDouble);
        }
        LValue args[] = { realm(l), base, buffer, NUM(count) };
        SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, isDouble ? ID(ArrayUnshiftDoubleMultiple) : ID(ArrayUnshiftMultiple), 4, args));
        return;
    }
    LValue value = lowElement(l, childOf(l, node, 2), isDouble);
    LBasicBlock checkZero = BLOCK(), checkCapacity = BLOCK(), load = BLOCK(), shift = BLOCK(), checkEmptyCapacity = BLOCK(), writeFront = BLOCK(), slowCase = BLOCK(), continuation = BLOCK();
    LValue length = OUT(load32At)(O, storage, AT(Butterfly_publicLength)), room = vectorLength(l, storage);
    B3TypedPointer first = place(l, heap, storage, O->intPtrZero), second = place(l, heap, storage, O->intPtrOne);
    Results results = { 0 };
    OUT(branch)(O, OUT(aboveOrEqual)(O, length, NUM(2)), rarely(slowCase), usually(checkZero));
    OUT(appendToBlock)(O, checkZero);
    OUT(branch)(O, OUT(isZero32)(O, length), unsure(checkEmptyCapacity), unsure(checkCapacity));
    OUT(appendToBlock)(O, checkCapacity);
    OUT(branch)(O, OUT(below)(O, room, NUM(2)), rarely(slowCase), usually(load));
    OUT(appendToBlock)(O, load);
    LValue existing = isDouble ? OUT(loadDouble)(O, first) : OUT(load64)(O, first);
    OUT(branch)(O, isDouble ? OUT(doubleEqual)(O, existing, existing) : OUT(notZero64)(O, existing), usually(shift), rarely(slowCase));
    OUT(appendToBlock)(O, shift);
    storeElement(l, existing, second, isDouble);
    OUT(jump)(O, writeFront);
    OUT(appendToBlock)(O, checkEmptyCapacity);
    OUT(branch)(O, OUT(isZero32)(O, room), rarely(slowCase), usually(writeFront));
    OUT(appendToBlock)(O, writeFront);
    storeElement(l, value, first, isDouble);
    LValue newLength = OUT(add)(O, length, O->int32One);
    OUT(store32At)(O, newLength, storage, AT(Butterfly_publicLength));
    give(l, &results, SELF(boxInt32)(l, newLength));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, slowCase);
    LValue args[] = { realm(l), base, value };
    give(l, &results, SELF(vmCall)(l, B3_Int64, isDouble ? ID(ArrayUnshiftDouble) : ID(ArrayUnshift), 3, args));
    OUT(jump)(O, continuation);
    OUT(appendToBlock)(O, continuation);
    SET(JSValue)(l, taken(l, B3_Int64, &results));
}

/// --- nodes that only call an operation
FTL_NODE(NewArrayWithSpecies)
{
    const bool isInt32 = DFGEdge_useKind(FTL_CHILD1) == Int32Use;
    LValue args[] = { realm(l), isInt32 ? LOW(Int32)(l, FTL_CHILD1) : LOW(JSValue)(l, FTL_CHILD1), LOW(Cell)(l, FTL_CHILD2), NUM(DFGNode_indexingType(node)) };
    SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, isInt32 ? ID(NewArrayWithSpeciesInt32) : ID(NewArrayWithSpecies), 4, args));
}
FTL_NODE(MaterializeNewArrayWithButterfly)
{
    const uint8_t indexing = DFGNode_indexingType(node), shape = indexing & IndexingShapeMask;
    FTL_ASSERT(shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape);
    LValue length = LOW(Int32)(l, childOf(l, node, 0)), butterfly = LOW(Storage)(l, childOf(l, node, 1));
    const DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(node);
    B3IndexedAbstractHeap *heap = B3AbstractHeapRepository_forIndexingType(l->heaps, indexing);
    LValue *kept = Arena_allocate(l->graph->arena, sizeof(LValue) * (data->properties.size + 1));
    uint32_t count = 0;
    for (uint32_t i = 0; i < data->properties.size; i++) {
        const DFGEdge e = childOf(l, node, i + 2);
        const uint32_t at = data->properties.data[i].info;
        LValue value = shape == DoubleShape ? LOW(Double)(l, e) : LOW(JSValueManual)(l, e);
        storeElement(l, value, OUT(baseIndex)(O, heap, butterfly, WORD(at), JSValue_fromInt32((int32_t)at), 0), shape == DoubleShape);
        if (shape == ContiguousShape)
            kept[count++] = value;
    }
    LValue array = SELF(allocateJSArrayWithButterfly)(l, indexing, length, butterfly);
    if (count)
        SELF(ensureStillAliveHere)(l, count, kept);
    SET(JSValue)(l, array);
    SELF(mutatorFence)(l);
}
