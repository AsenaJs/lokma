/// The lowering of comparisons, of truth, of `typeof`, of the questions about the kind of a value, and of ToThis, ToPrimitive, ToNumber and their kin. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two
/// clauses).
#include "ftl.h"
#include "thunks.h"
#include "AssemblyHelpers.h"
#include "FTLLowerSupport.h"

typedef FTLLowerDFGToB3 L;
typedef LValue Binary(FTLOutput *o, LValue left, LValue right);
#define LOW(name, e) FTLLowerDFGToB3_low##name(l, e)
#define SET(name, v) FTLLowerDFGToB3_set##name(l, v)
#define ASK(question, v, type) FTLLowerDFGToB3_##question(l, v, type)
#define OUT(name, ...) FTLOutput_##name(o, __VA_ARGS__)
#define BLOCK(name) LBasicBlock name = FTLOutput_newBlock(o)
#define TO(how, block) FTLWeightedTarget_##how(block)
#define USE(e) DFGEdge_useKind(e)
#define BOX(v) FTL_jsValueValue(v)
#define CELL_CONSTANT(cell) FTLLowerDFGToB3_weakPointer(l, cell)
#define REALM CELL_CONSTANT((JSCell *)realmOf(l))
#define PHI(type, ...) FTLOutput_phi(o, type, sizeof((FTLValueFromBlock[]){ __VA_ARGS__ }) / sizeof(FTLValueFromBlock), (FTLValueFromBlock[]){ __VA_ARGS__ })

static SpeculatedType typeOf(L *l, DFGEdge e) { return FTLLowerDFGToB3_provenType(l, e); }
static JSGlobalObject *realmOf(L *l) { return DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject; }
static bool isBinary(const DFGNode *node, DFGUseKind left, DFGUseKind right) { return USE(FTL_CHILD1) == left && USE(FTL_CHILD2) == right; }
static bool isBoth(const DFGNode *node, DFGUseKind use) { return isBinary(node, use, use); }
static bool isSymmetric(const DFGNode *node, DFGUseKind a, DFGUseKind b) { return isBinary(node, a, b) || isBinary(node, b, a); }
static bool nobodyMasquerades(L *l) { return DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, realmOf(l), &JSGlobalObject_watchpoints(realmOf(l))->masqueradesAsUndefinedWatchpointSet); }
static LValue flagsOf(L *l, LValue cell) { return FTLOutput_load8ZeroExt32At(&l->out, cell, &l->heaps->JSCell_typeInfoFlags); }
static LValue isOfThisRealm(L *l, LValue cell, bool wanted)
{
    FTLOutput *o = &l->out;
    LValue realm = REALM, realmOfCell = OUT(loadPtrAt, FTLLowerDFGToB3_loadStructure(l, cell), &l->heaps->Structure_realm);
    return wanted ? OUT(equal, realm, realmOfCell) : OUT(notEqual, realm, realmOfCell);
}
static LValue isNotZero(L *l, LValue v) { return FTLOutput_notNull(&l->out, v); }

static bool isBigIntZero(DFGEdge e)
{
    const DFGNode *n = DFGEdge_node(e);
    if (!DFGNode_isConstant(n) || !JSValue_isCell(DFGNode_constant(n)->value))
        return false;
    const JSCell *cell = JSValue_asCell(DFGNode_constant(n)->value);
    return cell->type == HeapBigIntType && !((const JSBigInt *)cell)->length;
}
static LValue compareHeapBigIntWithZero(L *l, DFGNodeType op, LValue left, LValue right)
{
    FTLOutput *o = &l->out;
    LValue value = left, zero = right;
    if (isBigIntZero(l->node->children.child[0])) {
        value = right;
        zero = left;
        op = op == DFG_CompareLess ? DFG_CompareGreater : op == DFG_CompareLessEq ? DFG_CompareGreaterEq : op == DFG_CompareGreater ? DFG_CompareLess : op == DFG_CompareGreaterEq ? DFG_CompareLessEq : op;
    }
    if (op == DFG_CompareEq || op == DFG_CompareStrictEq)
        return OUT(equal, value, zero);
    LValue isNonNegative = OUT(testIsZero32, flagsOf(l, value), OUT(constInt32, TypeInfoPerCellBit));
    if (op == DFG_CompareGreaterEq)
        return isNonNegative;
    if (op == DFG_CompareLess)
        return OUT(logicalNot, isNonNegative);
    LValue isPositive = OUT(bitAnd, isNonNegative, OUT(notEqual, value, zero));
    if (op == DFG_CompareGreater)
        return isPositive;
    FTL_ASSERT(op == DFG_CompareLessEq);
    return OUT(logicalNot, isPositive);
}

static void genericJSValueCompare(L *l, DFGNode *node, Binary *compareInts, JITOperationID helper)
{
    FTLOutput *o = &l->out;
    LValue left = LOW(JSValueManual, FTL_CHILD1), right = LOW(JSValueManual, FTL_CHILD2);
    FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD1);
    FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD2);
    BLOCK(fastPath);
    BLOCK(slowPath);
    BLOCK(continuation);
    OUT(branch, FTLLowerDFGToB3_areNotBothInt32(l, left, typeOf(l, FTL_CHILD1), right, typeOf(l, FTL_CHILD2)), TO(rarely, slowPath), TO(usually, fastPath));
    LBasicBlock lastNext = OUT(appendTo, fastPath, slowPath);
    FTLValueFromBlock fastResult = OUT(anchor, compareInts(o, FTLLowerDFGToB3_unboxInt32(l, left), FTLLowerDFGToB3_unboxInt32(l, right)));
    OUT(jump, continuation);
    OUT(appendTo, slowPath, continuation);
    FTLValueFromBlock slowResult = OUT(anchor, isNotZero(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, helper, 3, (LValue[]){ REALM, left, right })));
    OUT(jump, continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, PHI(B3_Int32, fastResult, slowResult));
}

typedef struct Comparison { Binary *ints, *doubles; const void *letters; JITOperationID texts, bigInts, values; } Comparison;
static void compare(L *l, DFGNode *node, const Comparison *c)
{
    FTLOutput *o = &l->out;
    if (isBoth(node, Int32Use)) {
        LValue left = LOW(Int32, FTL_CHILD1), right = LOW(Int32, FTL_CHILD2);
        SET(Boolean, c->ints(o, left, right));
    } else if (isBoth(node, Int52RepUse)) {
        FTLInt52Kind kind;
        LValue left = FTLLowerDFGToB3_lowWhicheverInt52(l, FTL_CHILD1, &kind), right = FTLLowerDFGToB3_lowInt52OfKind(l, FTL_CHILD2, kind);
        SET(Boolean, c->ints(o, left, right));
    } else if (isBoth(node, DoubleRepUse)) {
        LValue left = LOW(Double, FTL_CHILD1), right = LOW(Double, FTL_CHILD2);
        SET(Boolean, c->doubles(o, left, right));
    } else if (isBoth(node, StringIdentUse)) {
        LValue left = LOW(StringIdent, FTL_CHILD1), right = LOW(StringIdent, FTL_CHILD2);
        SET(Boolean, OUT(callWithoutSideEffects, B3_Int32, c->letters, 2, (LValue[]){ left, right }));
    } else if (isBoth(node, StringUse)) {
        LValue left = LOW(Cell, FTL_CHILD1), right = LOW(Cell, FTL_CHILD2);
        FTLLowerDFGToB3_speculateStringCell(l, FTL_CHILD1, left);
        FTLLowerDFGToB3_speculateStringCell(l, FTL_CHILD2, right);
        SET(Boolean, isNotZero(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, c->texts, 3, (LValue[]){ REALM, left, right })));
    } else if (isBoth(node, HeapBigIntUse)) {
        LValue left = LOW(HeapBigInt, FTL_CHILD1), right = LOW(HeapBigInt, FTL_CHILD2);
        if (isBigIntZero(FTL_CHILD1) || isBigIntZero(FTL_CHILD2))
            SET(Boolean, compareHeapBigIntWithZero(l, node->op, left, right));
        else
            SET(Boolean, isNotZero(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, c->bigInts, 2, (LValue[]){ left, right })));
    } else {
        FTL_ASSERT(isBoth(node, UntypedUse));
        genericJSValueCompare(l, node, c->ints, c->values);
    }
}
#define COMPARE(suffix, int, double) \
    FTL_NODE(Compare##suffix) \
    { \
        static const Comparison c = { FTLOutput_##int, FTLOutput_##double, (const void *)operationCompareStringImpl##suffix, operationIDCompareString##suffix, operationIDCompareHeapBigInt##suffix, operationIDCompare##suffix }; \
        compare(l, node, &c); \
    }
COMPARE(Less, lessThan, doubleLessThan)
COMPARE(LessEq, lessThanOrEqual, doubleLessThanOrEqual)
COMPARE(Greater, greaterThan, doubleGreaterThan)
COMPARE(GreaterEq, greaterThanOrEqual, doubleGreaterThanOrEqual)

FTL_NODE(CompareBelow)
{
    LValue left = LOW(Int32, FTL_CHILD1), right = LOW(Int32, FTL_CHILD2);
    SET(Boolean, FTLOutput_below(&l->out, left, right));
}
FTL_NODE(CompareBelowEq)
{
    LValue left = LOW(Int32, FTL_CHILD1), right = LOW(Int32, FTL_CHILD2);
    SET(Boolean, FTLOutput_belowOrEqual(&l->out, left, right));
}
FTL_NODE(CompareEqPtr)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    SET(Boolean, FTLOutput_equal(&l->out, value, CELL_CONSTANT(JSValue_asCell(DFGNode_cellOperand(node)->value))));
}
FTL_NODE(SameValue)
{
    FTLOutput *o = &l->out;
    if (isBoth(node, DoubleRepUse)) {
        LValue left = LOW(Double, FTL_CHILD1), right = LOW(Double, FTL_CHILD2);
        LValue sameBits = OUT(equal, OUT(bitCast, left, B3_Int64), OUT(bitCast, right, B3_Int64));
        SET(Boolean, OUT(bitOr, sameBits, OUT(bitAnd, OUT(doubleNotEqualOrUnordered, left, left), OUT(doubleNotEqualOrUnordered, right, right))));
        return;
    }
    FTL_ASSERT(isBoth(node, UntypedUse));
    LValue left = LOW(JSValue, FTL_CHILD1), right = LOW(JSValue, FTL_CHILD2);
    SET(Boolean, isNotZero(l, FTL_VM_CALL(l, B3_Int64, SameValue, REALM, left, right)));
}

typedef struct Results { FTLValueFromBlock list[12]; uint32_t count; } Results;
static void endWith(L *l, Results *r, LValue v, LBasicBlock continuation)
{
    r->list[r->count++] = FTLOutput_anchor(&l->out, v);
    FTLOutput_jump(&l->out, continuation);
}
static void branchWith(L *l, Results *r, LValue v, LValue condition, FTLWeightedTarget taken, FTLWeightedTarget notTaken)
{
    r->list[r->count++] = FTLOutput_anchor(&l->out, v);
    FTLOutput_branch(&l->out, condition, taken, notTaken);
}
static LValue phiOf(L *l, B3Type type, const Results *r) { return FTLOutput_phi(&l->out, type, r->count, r->list); }

/// Node::tryGetString. A text that is a rope has no letters yet.
static const StringImpl *tryGetString(const DFGNode *n)
{
    JSValue v = ValueEmpty;
    if (n->op == DFG_LazyJSConstant) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(n);
        if (lazy->kind == DFG_KnownStringImpl)
            return lazy->letters;
        v = lazy->value->value;
    } else if (DFGNode_isConstant(n))
        v = DFGNode_constant(n)->value;
    if (!JSValue_isCell(v) || JSValue_asCell(v)->type != StringType)
        return NULL;
    const uintptr_t fiber = ((const JSString *)JSValue_asCell(v))->fiber;
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)(fiber & ~(uintptr_t)7);
}
static bool isAtomConstant(const StringImpl *s) { return s && s->hashAndFlags & StringImpl_flagIsAtom; }
static bool canBeRope(L *l, DFGEdge e)
{
    if (!(typeOf(l, e) & SpecString & ~SpecStringResolved))
        return false;
    const JSValue v = FTLLowerDFGToB3_provenValue(l, e);
    if (JSValue_isCell(v) && JSValue_asCell(v)->type == StringType && !(((const JSString *)JSValue_asCell(v))->fiber & isRopeInPointer))
        return false;
    return DFGEdge_node(e)->op != DFG_LazyJSConstant;
}
static LValue isRopeString(L *l, LValue string, DFGEdge e)
{
    FTLOutput *o = &l->out;
    return canBeRope(l, e) ? OUT(testNonZeroPtr, OUT(loadPtrAt, string, l->heaps->JSString_value), OUT(constInt64, isRopeInPointer)) : o->booleanFalse;
}

static void generateStringEqualThunkCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)params;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    MacroAssembler_callOperation(jit, JITThunks_getByGenerator(data, stringEqualThunkGenerator));
    MacroAssembler_endScratchScope(jit, before);
}
static LValue callStringEqualThunk(L *l, LValue left, LValue right)
{
    FTLOutput *o = &l->out;
    FTLLowerDFGToB3_callPreflight(l);
    LValue realm = REALM;
    B3PatchpointValue *call = OUT(patchpoint, B3Procedure_addTuple(l->proc, (B3Type[]){ B3_Int64, B3_Int64 }, 2));
    B3StackmapValue_append(l->proc, &call->stackmap, realm, B3ValueRep_reg(argumentGPR0));
    B3StackmapValue_append(l->proc, &call->stackmap, left, B3ValueRep_reg(argumentGPR1));
    B3StackmapValue_append(l->proc, &call->stackmap, right, B3ValueRep_reg(argumentGPR2));
    call->resultConstraints.size = 0;
    Vector_append(l->proc->arena, &call->resultConstraints, B3ValueRep_reg(returnValueGPR));
    Vector_append(l->proc->arena, &call->resultConstraints, B3ValueRep_reg(returnValueGPR2));
    const RegisterSet all = RegisterSet_merge(RegisterSet_allGPRs(), RegisterSet_allFPRs());
    B3StackmapValue_clobber(&call->stackmap, RegisterSet_registersToSaveForCCall(all));
    call->effects = B3Effects_forCall();
    B3StackmapValue_setGenerator(&call->stackmap, generateStringEqualThunkCall, l->graph->vm);
    LValue pair = &call->stackmap.base;
    FTLLowerDFGToB3_operationExceptionCheck(l, operationIDCompareStringEq, pair);
    return FTLLowerDFGToB3_unboxBoolean(l, OUT(extract, pair, 0));
}

enum { maxInlineConstantStringCompareLength = 16, wordSize = 8 };
typedef struct Letters { const uint8_t *bytes; uint32_t size; LValue data; const B3AbstractHeap *heap; } Letters;
static LValue loadedChunk(L *l, const Letters *t, uint32_t offset, uint32_t size)
{
    FTLOutput *o = &l->out;
    const B3TypedPointer p = { t->heap, OUT(add, t->data, OUT(constInt64, offset)) };
    return size == 1 ? OUT(load8ZeroExt32, p) : size == 2 ? OUT(load16ZeroExt32, p) : size == 4 ? OUT(load32, p) : OUT(load64, p);
}
static LValue expectedChunk(L *l, const Letters *t, uint32_t offset, uint32_t size)
{
    uint64_t bits = 0;
    memcpy(&bits, t->bytes + offset, size);
    return size == 8 ? FTLOutput_constInt64(&l->out, (int64_t)bits) : FTLOutput_constInt32(&l->out, (int32_t)bits);
}
static LValue difference(L *l, const Letters *t, uint32_t offset, uint32_t size) { return FTLOutput_bitXor(&l->out, loadedChunk(l, t, offset, size), expectedChunk(l, t, offset, size)); }
static LValue lettersAre(L *l, const Letters *t)
{
    FTLOutput *o = &l->out;
    const uint32_t size = t->size;
    if (!size)
        return o->booleanTrue;
    if (size > 8) {
        LValue differences = difference(l, t, 0, 8);
        for (uint32_t offset = 8; offset + 8 < size; offset += 8)
            differences = OUT(bitOr, differences, difference(l, t, offset, 8));
        return OUT(isZero64, OUT(bitOr, differences, difference(l, t, size - 8, 8)));
    }
    const uint32_t head = size >= 8 ? 8 : size >= 4 ? 4 : size >= 2 ? 2 : 1, rest = size - head, tail = rest <= 1 ? rest : rest == 2 ? 2 : 4;
    if (!rest)
        return OUT(equal, loadedChunk(l, t, 0, head), expectedChunk(l, t, 0, head));
    return OUT(isZero32, OUT(bitOr, difference(l, t, 0, head), difference(l, t, size - tail, tail)));
}
static LValue stringEqualsShortConstant(L *l, LValue string, DFGEdge e, LValue constantString, const StringImpl *constant)
{
    FTLOutput *o = &l->out;
    B3AbstractHeapRepository *heaps = l->heaps;
    const uint32_t length = constant->length;
    uint8_t characters8[maxInlineConstantStringCompareLength];
    uint16_t characters16[maxInlineConstantStringCompareLength];
    bool fitsIn8Bit = true;
    for (uint32_t i = 0; i < length; i++) {
        characters16[i] = constant->hashAndFlags & StringImpl_flagIs8Bit ? ((const uint8_t *)constant->data)[i] : ((const uint16_t *)constant->data)[i];
        characters8[i] = (uint8_t)characters16[i];
        fitsIn8Bit &= characters16[i] < 256;
    }
    BLOCK(nonRopeCase);
    BLOCK(nonRopeLengthMatched);
    BLOCK(ropeCase);
    BLOCK(ropeLengthMatched);
    BLOCK(substringCase);
    BLOCK(substring8BitCase);
    BLOCK(substring16BitCase);
    BLOCK(compare8BitCase);
    BLOCK(compare16BitCase);
    BLOCK(falseCase);
    BLOCK(slowCase);
    BLOCK(continuation);
    LValue is8Bit = OUT(constInt32, StringImpl_flagIs8Bit);
#define TO_16(block) (fitsIn8Bit ? TO(rarely, block) : TO(unsure, block))
#define TO_8(block) (fitsIn8Bit ? TO(usually, block) : TO(unsure, block))
    LValue value = OUT(loadPtrAt, string, heaps->JSString_value);
    if (canBeRope(l, e))
        OUT(branch, OUT(testNonZeroPtr, value, OUT(constInt64, isRopeInPointer)), TO(unsure, ropeCase), TO(unsure, nonRopeCase));
    else
        OUT(jump, nonRopeCase);
    LBasicBlock lastNext = OUT(appendTo, nonRopeCase, nonRopeLengthMatched);
    OUT(branch, OUT(notEqual, OUT(load32At, value, &heaps->StringImpl_length), OUT(constInt32, (int32_t)length)), TO(unsure, falseCase), TO(unsure, nonRopeLengthMatched));
    OUT(appendTo, nonRopeLengthMatched, ropeCase);
    LValue nonRopeData = OUT(loadPtrAt, value, &heaps->StringImpl_data);
    FTLValueFromBlock nonRopeData8 = OUT(anchor, nonRopeData), nonRopeData16 = OUT(anchor, nonRopeData);
    OUT(branch, OUT(testIsZero32, OUT(load32At, value, &heaps->StringImpl_state), is8Bit), TO_16(compare16BitCase), TO_8(compare8BitCase));
    OUT(appendTo, ropeCase, ropeLengthMatched);
    OUT(branch, OUT(notEqual, OUT(load32NonNegativeAt, string, &heaps->JSRopeString_length), OUT(constInt32, (int32_t)length)), TO(unsure, falseCase), TO(unsure, ropeLengthMatched));
    OUT(appendTo, ropeLengthMatched, substringCase);
    OUT(branch, OUT(testIsZeroPtr, value, OUT(constInt64, isSubstringInPointer)), TO(rarely, slowCase), TO(usually, substringCase));
    OUT(appendTo, substringCase, substring8BitCase);
    LValue lengthAndBaseLower = OUT(load64At, string, &heaps->JSRopeString_fiber1), baseUpperAndOffset = OUT(load64At, string, &heaps->JSRopeString_fiber2);
    LValue base = OUT(bitOr, OUT(lShr, lengthAndBaseLower, OUT(constInt32, 32)), OUT(shl, OUT(bitAnd, baseUpperAndOffset, OUT(constInt64, 0xffff)), OUT(constInt32, 32)));
    LValue baseImpl = OUT(loadPtrAt, base, heaps->JSString_value), offset = OUT(lShr, baseUpperAndOffset, OUT(constInt32, 16)), baseData = OUT(loadPtrAt, baseImpl, &heaps->StringImpl_data);
    OUT(branch, OUT(testIsZero32, OUT(load32At, baseImpl, &heaps->StringImpl_state), is8Bit), TO_16(substring16BitCase), TO_8(substring8BitCase));
    OUT(appendTo, substring8BitCase, substring16BitCase);
    FTLValueFromBlock substringData8 = OUT(anchor, OUT(add, baseData, offset));
    OUT(jump, compare8BitCase);
    OUT(appendTo, substring16BitCase, compare8BitCase);
    FTLValueFromBlock substringData16 = OUT(anchor, OUT(add, baseData, OUT(shl, offset, o->int32One)));
    OUT(jump, compare16BitCase);
#undef TO_16
#undef TO_8
    Results results = { 0 };
    OUT(appendTo, compare8BitCase, compare16BitCase);
    const Letters letters8 = { characters8, length, PHI(B3_Int64, nonRopeData8, substringData8), &heaps->characters8.atAnyIndex };
    endWith(l, &results, fitsIn8Bit ? lettersAre(l, &letters8) : o->booleanFalse, continuation);
    OUT(appendTo, compare16BitCase, falseCase);
    const Letters letters16 = { (const uint8_t *)characters16, 2 * length, PHI(B3_Int64, nonRopeData16, substringData16), &heaps->characters16.atAnyIndex };
    endWith(l, &results, lettersAre(l, &letters16), continuation);
    OUT(appendTo, falseCase, slowCase);
    endWith(l, &results, o->booleanFalse, continuation);
    OUT(appendTo, slowCase, continuation);
    endWith(l, &results, callStringEqualThunk(l, string, constantString), continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}

/// The length of a text that may be a rope; new blocks go in front of `next`.
static LValue lengthOfAny(L *l, LValue string, DFGEdge e, LBasicBlock next)
{
    FTLOutput *o = &l->out;
    BLOCK(ropePath);
    BLOCK(nonRopePath);
    BLOCK(lengthLoaded);
    LValue isRope = isRopeString(l, string, e);
    OUT(branch, isRope, TO(unsure, ropePath), TO(unsure, nonRopePath));
    Results lengths = { 0 };
    OUT(appendTo, ropePath, nonRopePath);
    endWith(l, &lengths, OUT(load32NonNegativeAt, string, &l->heaps->JSRopeString_length), lengthLoaded);
    OUT(appendTo, nonRopePath, lengthLoaded);
    endWith(l, &lengths, OUT(load32NonNegativeAt, OUT(loadPtrAt, string, l->heaps->JSString_value), &l->heaps->StringImpl_length), lengthLoaded);
    OUT(appendTo, lengthLoaded, next);
    return phiOf(l, B3_Int32, &lengths);
}
/// The letters of an atom have an address that stays while the plan and the code name it.
static LValue dataOfAtom(L *l, const StringImpl *s)
{
    Vector_for(&l->graph->identifiers, i)
        if (l->graph->identifiers.data[i] == s->atom)
            return FTLOutput_constIntPtr(&l->out, s->data);
    Vector_append(l->graph->arena, &l->graph->identifiers, s->atom);
    return FTLOutput_constIntPtr(&l->out, s->data);
}
static LValue stringsEqual(L *l, LValue leftString, LValue rightString, DFGEdge leftEdge, DFGEdge rightEdge)
{
    FTLOutput *o = &l->out;
    B3AbstractHeapRepository *heaps = l->heaps;
    const StringImpl *leftConstant = tryGetString(DFGEdge_node(leftEdge)), *rightConstant = tryGetString(DFGEdge_node(rightEdge));
    if (rightConstant && rightConstant->length <= maxInlineConstantStringCompareLength && !leftConstant)
        return stringEqualsShortConstant(l, leftString, leftEdge, rightString, rightConstant);
    if (leftConstant && leftConstant->length <= maxInlineConstantStringCompareLength && !rightConstant)
        return stringEqualsShortConstant(l, rightString, rightEdge, leftString, leftConstant);
    const StringImpl *leftAtom = isAtomConstant(leftConstant) ? leftConstant : NULL, *rightAtom = isAtomConstant(rightConstant) ? rightConstant : NULL;
    BLOCK(notTriviallyUnequalCase);
    BLOCK(notEmptyCase);
    BLOCK(bothReadyCase);
    BLOCK(widthMatchedCase);
    BLOCK(is16BitCase);
    BLOCK(byteLengthReady);
    BLOCK(byteLoop);
    BLOCK(bytesEqual);
    BLOCK(wordLoopPreheader);
    BLOCK(wordLoop);
    BLOCK(wordsEqual);
    BLOCK(wordTail);
    BLOCK(wordTailCompare);
    BLOCK(trueCase);
    BLOCK(falseCase);
    BLOCK(ropeCase);
    BLOCK(slowCase);
    BLOCK(continuation);
    LValue left = leftAtom ? NULL : OUT(loadPtrAt, leftString, heaps->JSString_value), right = rightAtom ? NULL : OUT(loadPtrAt, rightString, heaps->JSString_value), ropeBits = NULL;
    if (left && canBeRope(l, leftEdge))
        ropeBits = left;
    if (right && canBeRope(l, rightEdge))
        ropeBits = ropeBits ? OUT(bitOr, ropeBits, right) : right;
    if (ropeBits)
        OUT(branch, OUT(testNonZeroPtr, ropeBits, OUT(constInt64, isRopeInPointer)), TO(rarely, ropeCase), TO(usually, bothReadyCase));
    else
        OUT(jump, bothReadyCase);
    LBasicBlock lastNext = OUT(appendTo, bothReadyCase, notTriviallyUnequalCase);
    LValue length = leftAtom ? OUT(constInt32, (int32_t)leftAtom->length) : OUT(load32At, left, &heaps->StringImpl_length);
    LValue rightLength = rightAtom ? OUT(constInt32, (int32_t)rightAtom->length) : OUT(load32At, right, &heaps->StringImpl_length);
    OUT(branch, OUT(notEqual, length, rightLength), TO(unsure, falseCase), TO(unsure, notTriviallyUnequalCase));
    OUT(appendTo, notTriviallyUnequalCase, notEmptyCase);
    OUT(branch, OUT(isZero32, length), TO(unsure, trueCase), TO(unsure, notEmptyCase));
    OUT(appendTo, notEmptyCase, widthMatchedCase);
    LValue is8Bit = OUT(constInt32, StringImpl_flagIs8Bit);
    LValue leftFlags = leftAtom ? OUT(constInt32, (int32_t)(leftAtom->hashAndFlags & StringImpl_flagIs8Bit)) : OUT(load32At, left, &heaps->StringImpl_state);
    LValue rightFlags = rightAtom ? OUT(constInt32, (int32_t)(rightAtom->hashAndFlags & StringImpl_flagIs8Bit)) : OUT(load32At, right, &heaps->StringImpl_state);
    OUT(branch, OUT(testNonZero32, OUT(bitXor, leftFlags, rightFlags), is8Bit), TO(rarely, slowCase), TO(usually, widthMatchedCase));
    OUT(appendTo, widthMatchedCase, is16BitCase);
    Results byteLengths = { 0 };
    branchWith(l, &byteLengths, length, OUT(testIsZero32, leftFlags, is8Bit), TO(rarely, is16BitCase), TO(usually, byteLengthReady));
    OUT(appendTo, is16BitCase, byteLengthReady);
    endWith(l, &byteLengths, OUT(shl, length, o->int32One), byteLengthReady);
    OUT(appendTo, byteLengthReady, byteLoop);
    LValue byteLength = phiOf(l, B3_Int32, &byteLengths);
    LValue leftData = leftAtom ? dataOfAtom(l, leftAtom) : OUT(loadPtrAt, left, &heaps->StringImpl_data);
    LValue rightData = rightAtom ? dataOfAtom(l, rightAtom) : OUT(loadPtrAt, right, &heaps->StringImpl_data);
    FTLValueFromBlock byteIndexAtStart = OUT(anchor, byteLength);
    OUT(branch, OUT(below, byteLength, OUT(constInt32, wordSize)), TO(usually, byteLoop), TO(rarely, wordLoopPreheader));
    OUT(appendTo, byteLoop, bytesEqual);
    LValue byteIndexAtTop = PHI(B3_Int32, byteIndexAtStart), byteIndex = OUT(sub, byteIndexAtTop, o->int32One);
    LValue leftByte = OUT(load8ZeroExt32, OUT(baseIndex, &heaps->characters8, leftData, OUT(zeroExtPtr, byteIndex), ValueEmpty, 0));
    LValue rightByte = OUT(load8ZeroExt32, OUT(baseIndex, &heaps->characters8, rightData, OUT(zeroExtPtr, byteIndex), ValueEmpty, 0));
    OUT(branch, OUT(notEqual, leftByte, rightByte), TO(unsure, falseCase), TO(unsure, bytesEqual));
    OUT(appendTo, bytesEqual, wordLoopPreheader);
    FTLOutput_addIncomingToPhi(byteIndexAtTop, OUT(anchor, byteIndex));
    OUT(branch, OUT(notZero32, byteIndex), TO(unsure, byteLoop), TO(unsure, trueCase));
    OUT(appendTo, wordLoopPreheader, wordLoop);
    FTLValueFromBlock wordIndexAtStart = OUT(anchor, byteLength);
    OUT(jump, wordLoop);
    OUT(appendTo, wordLoop, wordsEqual);
    LValue wordIndexAtTop = PHI(B3_Int32, wordIndexAtStart), wordIndex = OUT(sub, wordIndexAtTop, OUT(constInt32, wordSize)), wordOffset = OUT(zeroExtPtr, wordIndex);
#define WORD_AT(pointer) OUT(load64, (B3TypedPointer){ &heaps->characters8.atAnyIndex, pointer })
    OUT(branch, OUT(notEqual, WORD_AT(OUT(add, leftData, wordOffset)), WORD_AT(OUT(add, rightData, wordOffset))), TO(unsure, falseCase), TO(unsure, wordsEqual));
    OUT(appendTo, wordsEqual, wordTail);
    FTLOutput_addIncomingToPhi(wordIndexAtTop, OUT(anchor, wordIndex));
    OUT(branch, OUT(aboveOrEqual, wordIndex, OUT(constInt32, wordSize)), TO(unsure, wordLoop), TO(unsure, wordTail));
    OUT(appendTo, wordTail, wordTailCompare);
    OUT(branch, OUT(isZero32, wordIndex), TO(unsure, trueCase), TO(unsure, wordTailCompare));
    OUT(appendTo, wordTailCompare, trueCase);
    OUT(branch, OUT(notEqual, WORD_AT(leftData), WORD_AT(rightData)), TO(unsure, falseCase), TO(unsure, trueCase));
#undef WORD_AT
    Results results = { 0 };
    OUT(appendTo, trueCase, falseCase);
    endWith(l, &results, o->booleanTrue, continuation);
    OUT(appendTo, falseCase, ropeCase);
    endWith(l, &results, o->booleanFalse, continuation);
    OUT(appendTo, ropeCase, slowCase);
    LValue leftRopeLength = leftAtom ? OUT(constInt32, (int32_t)leftAtom->length) : lengthOfAny(l, leftString, leftEdge, slowCase);
    LValue rightRopeLength = rightAtom ? OUT(constInt32, (int32_t)rightAtom->length) : lengthOfAny(l, rightString, rightEdge, slowCase);
    OUT(branch, OUT(notEqual, leftRopeLength, rightRopeLength), TO(usually, falseCase), TO(rarely, slowCase));
    OUT(appendTo, slowCase, continuation);
    endWith(l, &results, callStringEqualThunk(l, leftString, rightString), continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}

static void untypedAgainstString(L *l, DFGEdge stringEdge, DFGEdge untypedEdge)
{
    FTLOutput *o = &l->out;
    LValue string = LOW(Cell, stringEdge), value = LOW(JSValue, untypedEdge);
    const SpeculatedType type = typeOf(l, untypedEdge);
    FTLLowerDFGToB3_speculateStringCell(l, stringEdge, string);
    BLOCK(testUntypedEdgeIsCell);
    BLOCK(testUntypedEdgeIsString);
    BLOCK(testStringEquality);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanTrue, OUT(equal, string, value), TO(unsure, continuation), TO(unsure, testUntypedEdgeIsCell));
    LBasicBlock lastNext = OUT(appendTo, testUntypedEdgeIsCell, testUntypedEdgeIsString);
    branchWith(l, &results, o->booleanFalse, ASK(isNotCell, value, type), TO(unsure, continuation), TO(unsure, testUntypedEdgeIsString));
    OUT(appendTo, testUntypedEdgeIsString, testStringEquality);
    branchWith(l, &results, o->booleanFalse, ASK(isNotString, value, type), TO(unsure, continuation), TO(unsure, testStringEquality));
    OUT(appendTo, testStringEquality, continuation);
    endWith(l, &results, stringsEqual(l, string, value, stringEdge, untypedEdge), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}

static void neitherDoubleNorHeapBigIntAgainstNotDouble(L *l, DFGEdge leftEdge, DFGEdge rightEdge)
{
    FTLOutput *o = &l->out;
    LValue left = LOW(JSValueManual, leftEdge), right = LOW(JSValueManual, rightEdge);
    const SpeculatedType leftType = typeOf(l, leftEdge), rightType = typeOf(l, rightEdge);
    BLOCK(triviallyEqualCase);
    BLOCK(leftIsNotInt32EqualCase);
    BLOCK(leftIsCellEqualCase);
    BLOCK(returnTrueBlock);
    BLOCK(notTriviallyEqualCase);
    BLOCK(leftIsCell);
    BLOCK(leftIsString);
    BLOCK(rightIsCell);
    BLOCK(rightIsString);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, OUT(equal, left, right), TO(unsure, triviallyEqualCase), TO(unsure, notTriviallyEqualCase));
    LBasicBlock lastNext = OUT(appendTo, triviallyEqualCase, leftIsNotInt32EqualCase);
    OUT(branch, ASK(isInt32, left, leftType), TO(unsure, returnTrueBlock), TO(unsure, leftIsNotInt32EqualCase));
    OUT(appendTo, leftIsNotInt32EqualCase, leftIsCellEqualCase);
    FTLLowerDFGToB3_typeCheckWithoutUpdatingInterpreter(l, ExitKind_BadType, BOX(left), leftEdge, ~SpecFullDouble, ASK(isNumber, left, SpecFullTop));
    OUT(branch, ASK(isCell, left, leftType & ~SpecFullNumber), TO(unsure, leftIsCellEqualCase), TO(unsure, returnTrueBlock));
    OUT(appendTo, leftIsCellEqualCase, returnTrueBlock);
    FTLLowerDFGToB3_typeCheckWithoutUpdatingInterpreter(l, ExitKind_BadType, BOX(left), leftEdge, ~SpecHeapBigInt, ASK(isHeapBigInt, left, SpecFullTop));
    OUT(jump, returnTrueBlock);
    OUT(appendTo, returnTrueBlock, notTriviallyEqualCase);
    endWith(l, &results, o->booleanTrue, continuation);
    OUT(appendTo, notTriviallyEqualCase, leftIsCell);
    FTLLowerDFGToB3_speculateNotDouble(l, leftEdge);
    FTLLowerDFGToB3_speculateNotDouble(l, rightEdge);
    branchWith(l, &results, o->booleanFalse, ASK(isNotCell, left, leftType & ~SpecFullDouble), TO(unsure, continuation), TO(unsure, leftIsCell));
    OUT(appendTo, leftIsCell, leftIsString);
    FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(left), leftEdge, ~SpecHeapBigInt, ASK(isHeapBigInt, left, SpecFullTop));
    branchWith(l, &results, o->booleanFalse, ASK(isNotString, left, leftType & SpecCell & ~SpecHeapBigInt), TO(unsure, continuation), TO(unsure, leftIsString));
    OUT(appendTo, leftIsString, rightIsCell);
    branchWith(l, &results, o->booleanFalse, ASK(isNotCell, right, rightType & ~SpecFullDouble), TO(unsure, continuation), TO(unsure, rightIsCell));
    OUT(appendTo, rightIsCell, rightIsString);
    branchWith(l, &results, o->booleanFalse, ASK(isNotString, right, rightType & SpecCell & ~SpecFullDouble), TO(unsure, continuation), TO(unsure, rightIsString));
    OUT(appendTo, rightIsString, continuation);
    endWith(l, &results, stringsEqual(l, left, right, leftEdge, rightEdge), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}

static void identAgainstNotStringVar(L *l, DFGEdge identEdge, DFGEdge otherEdge)
{
    FTLOutput *o = &l->out;
    LValue letters = LOW(StringIdent, identEdge), value = LOW(JSValueManual, otherEdge);
    BLOCK(isCellCase);
    BLOCK(isStringCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanFalse, ASK(isCell, value, typeOf(l, otherEdge)), TO(unsure, isCellCase), TO(unsure, continuation));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, isStringCase);
    branchWith(l, &results, o->booleanFalse, ASK(isString, value, typeOf(l, otherEdge)), TO(unsure, isStringCase), TO(unsure, continuation));
    OUT(appendTo, isStringCase, continuation);
    LValue otherLetters = OUT(loadPtrAt, value, l->heaps->JSString_value);
    FTLLowerDFGToB3_speculateStringIdentLetters(l, otherEdge, value, otherLetters);
    endWith(l, &results, OUT(equal, letters, otherLetters), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}

static void compareStringsStrictly(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LValue left = LOW(Cell, FTL_CHILD1), right = LOW(Cell, FTL_CHILD2);
    BLOCK(notTriviallyEqualCase);
    BLOCK(continuation);
    FTLLowerDFGToB3_speculateStringCell(l, FTL_CHILD1, left);
    Results results = { 0 };
    branchWith(l, &results, o->booleanTrue, OUT(equal, left, right), TO(unsure, continuation), TO(unsure, notTriviallyEqualCase));
    LBasicBlock lastNext = OUT(appendTo, notTriviallyEqualCase, continuation);
    FTLLowerDFGToB3_speculateStringCell(l, FTL_CHILD2, right);
    endWith(l, &results, stringsEqual(l, left, right, FTL_CHILD1, FTL_CHILD2), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
static void compareHeapBigIntsStrictly(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LValue left = LOW(HeapBigInt, FTL_CHILD1), right = LOW(HeapBigInt, FTL_CHILD2);
    if (isBigIntZero(FTL_CHILD1) || isBigIntZero(FTL_CHILD2)) {
        SET(Boolean, compareHeapBigIntWithZero(l, DFG_CompareEq, left, right));
        return;
    }
    BLOCK(notTriviallyEqualCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanTrue, OUT(equal, left, right), TO(rarely, continuation), TO(usually, notTriviallyEqualCase));
    LBasicBlock lastNext = OUT(appendTo, notTriviallyEqualCase, continuation);
    endWith(l, &results, isNotZero(l, FTL_VM_CALL(l, B3_Int64, CompareHeapBigIntEq, left, right)), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
static void compareValuesStrictly(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LValue left = LOW(JSValueManual, FTL_CHILD1), right = LOW(JSValueManual, FTL_CHILD2);
    FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD1);
    FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD2);
    BLOCK(notDoubleCase);
    BLOCK(checkCellCase);
    BLOCK(slowPath);
    BLOCK(continuation);
    const uint64_t lowestOfHighBits = UINT64_C(1) << 49;
    _Static_assert(DoubleEncodeOffset == UINT64_C(1) << 49, "a boxed double plus this is 2^50 or more, everything else is less");
    LValue lowest = OUT(constInt64, (int64_t)lowestOfHighBits), both = OUT(bitOr, OUT(add, left, lowest), OUT(add, right, lowest));
    OUT(branch, OUT(aboveOrEqual, both, OUT(constInt64, (int64_t)(lowestOfHighBits << 1))), TO(rarely, slowPath), TO(usually, notDoubleCase));
    Results results = { 0 };
    LBasicBlock lastNext = OUT(appendTo, notDoubleCase, checkCellCase);
    branchWith(l, &results, o->booleanTrue, OUT(equal, left, right), TO(unsure, continuation), TO(unsure, checkCellCase));
    OUT(appendTo, checkCellCase, slowPath);
    branchWith(l, &results, o->booleanFalse, ASK(isCell, OUT(bitOr, left, right), SpecFullTop), TO(rarely, slowPath), TO(usually, continuation));
    OUT(appendTo, slowPath, continuation);
    endWith(l, &results, isNotZero(l, FTL_VM_CALL(l, B3_Int64, CompareStrictEq, REALM, left, right)), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
static bool comparesBits(const DFGNode *node)
{
    return isBoth(node, MiscUse) || isSymmetric(node, MiscUse, UntypedUse) || isBoth(node, OtherUse) || isSymmetric(node, OtherUse, UntypedUse) || isSymmetric(node, BooleanUse, UntypedUse)
        || isSymmetric(node, NotDoubleUse, NeitherDoubleNorHeapBigIntNorStringUse);
}
static void compareStrictly(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    if (isBoth(node, Int32Use)) {
        LValue left = LOW(Int32, FTL_CHILD1), right = LOW(Int32, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, Int52RepUse)) {
        FTLInt52Kind kind;
        LValue left = FTLLowerDFGToB3_lowWhicheverInt52(l, FTL_CHILD1, &kind), right = FTLLowerDFGToB3_lowInt52OfKind(l, FTL_CHILD2, kind);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, DoubleRepUse)) {
        LValue left = LOW(Double, FTL_CHILD1), right = LOW(Double, FTL_CHILD2);
        SET(Boolean, OUT(doubleEqual, left, right));
    } else if (isBoth(node, StringIdentUse)) {
        LValue left = LOW(StringIdent, FTL_CHILD1), right = LOW(StringIdent, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, StringUse))
        compareStringsStrictly(l, node);
    else if (isSymmetric(node, ObjectUse, UntypedUse)) {
        const bool objectIsLeft = USE(FTL_CHILD1) == ObjectUse;
        LValue object = LOW(NonNullObject, objectIsLeft ? FTL_CHILD1 : FTL_CHILD2), value = LOW(JSValue, objectIsLeft ? FTL_CHILD2 : FTL_CHILD1);
        SET(Boolean, OUT(equal, object, value));
    } else if (isBoth(node, ObjectUse)) {
        LValue left = LOW(NonNullObject, FTL_CHILD1), right = LOW(NonNullObject, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, BooleanUse)) {
        LValue left = LOW(Boolean, FTL_CHILD1), right = LOW(Boolean, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, SymbolUse)) {
        LValue left = LOW(Symbol, FTL_CHILD1), right = LOW(Symbol, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBoth(node, HeapBigIntUse))
        compareHeapBigIntsStrictly(l, node);
    else if (isSymmetric(node, SymbolUse, UntypedUse)) {
        const bool symbolIsLeft = USE(FTL_CHILD1) == SymbolUse;
        LValue symbol = LOW(Symbol, symbolIsLeft ? FTL_CHILD1 : FTL_CHILD2), value = LOW(JSValue, symbolIsLeft ? FTL_CHILD2 : FTL_CHILD1);
        SET(Boolean, OUT(equal, symbol, value));
    } else if (comparesBits(node)) {
        FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD1);
        FTLLowerDFGToB3_speculateEdge(l, FTL_CHILD2);
        LValue left = LOW(JSValueManual, FTL_CHILD1), right = LOW(JSValueManual, FTL_CHILD2);
        SET(Boolean, OUT(equal, left, right));
    } else if (isBinary(node, StringIdentUse, NotStringVarUse))
        identAgainstNotStringVar(l, FTL_CHILD1, FTL_CHILD2);
    else if (isBinary(node, NotStringVarUse, StringIdentUse))
        identAgainstNotStringVar(l, FTL_CHILD2, FTL_CHILD1);
    else if (isBinary(node, StringUse, UntypedUse))
        untypedAgainstString(l, FTL_CHILD1, FTL_CHILD2);
    else if (isBinary(node, UntypedUse, StringUse))
        untypedAgainstString(l, FTL_CHILD2, FTL_CHILD1);
    else if (isBinary(node, NeitherDoubleNorHeapBigIntUse, NotDoubleUse))
        neitherDoubleNorHeapBigIntAgainstNotDouble(l, FTL_CHILD1, FTL_CHILD2);
    else if (isBinary(node, NotDoubleUse, NeitherDoubleNorHeapBigIntUse))
        neitherDoubleNorHeapBigIntAgainstNotDouble(l, FTL_CHILD2, FTL_CHILD1);
    else {
        FTL_ASSERT(isBoth(node, UntypedUse));
        compareValuesStrictly(l, node);
    }
}
FTL_NODE(CompareStrictEq) { compareStrictly(l, node); }

static void speculateTruthyObject(L *l, DFGEdge e, LValue cell, SpeculatedType filter)
{
    FTLOutput *o = &l->out;
    FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(cell), e, filter, ASK(isNotObject, cell, SpecFullTop));
    if (!nobodyMasquerades(l))
        FTLLowerDFGToB3_speculate(l, ExitKind_BadType, BOX(cell), DFGEdge_node(e), OUT(testNonZero32, flagsOf(l, cell), OUT(constInt32, MasqueradesAsUndefined)));
}
static void objectOrOtherAgainstObject(L *l, DFGEdge leftEdge, DFGEdge rightEdge)
{
    FTLOutput *o = &l->out;
    LValue right = LOW(Cell, rightEdge), left = LOW(JSValueManual, leftEdge);
    speculateTruthyObject(l, rightEdge, right, SpecObject);
    BLOCK(leftCellCase);
    BLOCK(leftNotCellCase);
    BLOCK(continuation);
    OUT(branch, ASK(isCell, left, typeOf(l, leftEdge)), TO(unsure, leftCellCase), TO(unsure, leftNotCellCase));
    Results results = { 0 };
    LBasicBlock lastNext = OUT(appendTo, leftCellCase, leftNotCellCase);
    speculateTruthyObject(l, leftEdge, left, SpecObject | ~SpecCellCheck);
    endWith(l, &results, OUT(equal, right, left), continuation);
    OUT(appendTo, leftNotCellCase, continuation);
    FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(left), leftEdge, SpecOther | SpecCellCheck, ASK(isNotOther, left, SpecFullTop));
    endWith(l, &results, o->booleanFalse, continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}

typedef enum CellMode { AllCellsAreFalse, CellCaseSpeculatesObject } CellMode;
typedef enum PrimitiveMode { EqualUndefined, EqualNullOrUndefined, SpeculateNullOrUndefined } PrimitiveMode;
static LValue equalNullOrUndefined(L *l, DFGEdge e, CellMode cells, PrimitiveMode primitives, bool isManual)
{
    FTLOutput *o = &l->out;
    LValue value = isManual ? LOW(JSValueManual, e) : LOW(JSValue, e);
    BLOCK(cellCase);
    BLOCK(primitiveCase);
    BLOCK(continuation);
    OUT(branch, ASK(isNotCell, value, typeOf(l, e)), TO(unsure, primitiveCase), TO(unsure, cellCase));
    LBasicBlock lastNext = OUT(appendTo, cellCase, primitiveCase);
    Results results = { 0 };
    if (cells == CellCaseSpeculatesObject)
        FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(value), e, ~SpecCellCheck | SpecObject, ASK(isNotObject, value, SpecFullTop));
    if (nobodyMasquerades(l))
        endWith(l, &results, o->booleanFalse, continuation);
    else {
        BLOCK(masqueradesCase);
        branchWith(l, &results, o->booleanFalse, OUT(testNonZero32, flagsOf(l, value), OUT(constInt32, MasqueradesAsUndefined)), TO(rarely, masqueradesCase), TO(usually, continuation));
        OUT(appendTo, masqueradesCase, primitiveCase);
        endWith(l, &results, isOfThisRealm(l, value, true), continuation);
    }
    OUT(appendTo, primitiveCase, continuation);
    LValue answer = NULL;
    switch (primitives) {
    case EqualUndefined: answer = OUT(equal, value, OUT(constInt64, (int64_t)ValueUndefined)); break;
    case EqualNullOrUndefined: answer = ASK(isOther, value, typeOf(l, e)); break;
    case SpeculateNullOrUndefined:
        FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(value), e, SpecCellCheck | SpecOther, ASK(isNotOther, value, SpecFullTop));
        answer = o->booleanTrue;
        break;
    }
    endWith(l, &results, answer, continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}
FTL_NODE(CompareEq)
{
    static const uint8_t strict[] = { Int32Use, Int52RepUse, DoubleRepUse, ObjectUse, BooleanUse, SymbolUse, StringIdentUse, StringUse, HeapBigIntUse };
    for (uint32_t i = 0; i < sizeof strict; i++)
        if (isBoth(node, strict[i])) {
            compareStrictly(l, node);
            return;
        }
    if (isBinary(node, ObjectUse, ObjectOrOtherUse))
        objectOrOtherAgainstObject(l, FTL_CHILD2, FTL_CHILD1);
    else if (isBinary(node, ObjectOrOtherUse, ObjectUse))
        objectOrOtherAgainstObject(l, FTL_CHILD1, FTL_CHILD2);
    else if (USE(FTL_CHILD1) == KnownOtherUse)
        SET(Boolean, equalNullOrUndefined(l, FTL_CHILD2, AllCellsAreFalse, EqualNullOrUndefined, true));
    else if (USE(FTL_CHILD2) == KnownOtherUse)
        SET(Boolean, equalNullOrUndefined(l, FTL_CHILD1, AllCellsAreFalse, EqualNullOrUndefined, true));
    else {
        FTL_ASSERT(isBoth(node, UntypedUse));
        genericJSValueCompare(l, node, FTLOutput_equal, operationIDCompareEq);
    }
}

static LValue isNotEmptyText(L *l, LValue string) { return FTLOutput_notEqual(&l->out, string, CELL_CONSTANT((JSCell *)jsEmptyString(l->graph->vm))); }
static LValue truthOfStringOrOther(L *l, DFGEdge e)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValueManual, e);
    BLOCK(cellCase);
    BLOCK(notCellCase);
    BLOCK(continuation);
    OUT(branch, ASK(isCell, value, typeOf(l, e)), TO(unsure, cellCase), TO(unsure, notCellCase));
    Results results = { 0 };
    LBasicBlock lastNext = OUT(appendTo, cellCase, notCellCase);
    FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(value), e, ~SpecCellCheck | SpecString, ASK(isNotString, value, SpecFullTop));
    endWith(l, &results, isNotEmptyText(l, value), continuation);
    OUT(appendTo, notCellCase, continuation);
    FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, BOX(value), e, SpecCellCheck | SpecOther, ASK(isNotOther, value, SpecFullTop));
    endWith(l, &results, o->booleanFalse, continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}
static LValue truthOfValue(L *l, DFGEdge e)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, e);
    const SpeculatedType type = typeOf(l, e);
    BLOCK(cellCase);
    BLOCK(notStringCase);
    BLOCK(stringCase);
    BLOCK(heapBigIntCase);
    BLOCK(notStringNorHeapBigIntCase);
    BLOCK(notCellCase);
    BLOCK(int32Case);
    BLOCK(notInt32Case);
    BLOCK(doubleCase);
    BLOCK(notDoubleCase);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, ASK(isCell, value, type), TO(unsure, cellCase), TO(unsure, notCellCase));
    LBasicBlock lastNext = OUT(appendTo, cellCase, notStringCase);
    OUT(branch, ASK(isString, value, type & SpecCell), TO(unsure, stringCase), TO(unsure, notStringCase));
    OUT(appendTo, notStringCase, stringCase);
    OUT(branch, ASK(isHeapBigInt, value, type & (SpecCell - SpecString)), TO(unsure, heapBigIntCase), TO(unsure, notStringNorHeapBigIntCase));
    OUT(appendTo, stringCase, heapBigIntCase);
    endWith(l, &results, isNotEmptyText(l, value), continuation);
    OUT(appendTo, heapBigIntCase, notStringNorHeapBigIntCase);
    endWith(l, &results, OUT(notZero32, OUT(load32NonNegativeAt, value, &l->heaps->JSBigInt_length)), continuation);
    OUT(appendTo, notStringNorHeapBigIntCase, notCellCase);
    if (nobodyMasquerades(l))
        endWith(l, &results, o->booleanTrue, continuation);
    else {
        BLOCK(masqueradesCase);
        branchWith(l, &results, o->booleanTrue, OUT(testIsZero32, flagsOf(l, value), OUT(constInt32, MasqueradesAsUndefined)), TO(usually, continuation), TO(rarely, masqueradesCase));
        OUT(appendToBlock, masqueradesCase);
        endWith(l, &results, isOfThisRealm(l, value, false), continuation);
    }
    OUT(appendTo, notCellCase, int32Case);
    OUT(branch, ASK(isInt32, value, type & ~SpecCell), TO(unsure, int32Case), TO(unsure, notInt32Case));
    OUT(appendTo, int32Case, notInt32Case);
    endWith(l, &results, OUT(notZero32, FTLLowerDFGToB3_unboxInt32(l, value)), continuation);
    OUT(appendTo, notInt32Case, doubleCase);
    OUT(branch, ASK(isNumber, value, type & ~SpecCell), TO(unsure, doubleCase), TO(unsure, notDoubleCase));
    OUT(appendTo, doubleCase, notDoubleCase);
    endWith(l, &results, OUT(doubleNotEqualAndOrdered, FTLLowerDFGToB3_unboxDouble(l, value, NULL), o->doubleZero), continuation);
    OUT(appendTo, notDoubleCase, continuation);
    endWith(l, &results, OUT(equal, value, OUT(constInt64, (int64_t)ValueTrue)), continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}
/// The truth of a value as 0 or 1: for ToBoolean and LogicalNot, and for Branch.
LValue FTLLowerDFGToB3_boolify(L *l, DFGEdge e)
{
    FTLOutput *o = &l->out;
    const DFGUseKind use = USE(e);
    if (use == BooleanUse || use == KnownBooleanUse)
        return LOW(Boolean, e);
    if (use == Int32Use)
        return OUT(notZero32, LOW(Int32, e));
    if (use == DoubleRepUse)
        return OUT(doubleNotEqualAndOrdered, LOW(Double, e), o->doubleZero);
    if (use == ObjectOrOtherUse)
        return OUT(logicalNot, equalNullOrUndefined(l, e, CellCaseSpeculatesObject, SpeculateNullOrUndefined, true));
    if (use == StringUse)
        return isNotEmptyText(l, LOW(String, e));
    if (use == StringOrOtherUse)
        return truthOfStringOrOther(l, e);
    FTL_ASSERT(use == UntypedUse);
    return truthOfValue(l, e);
}
FTL_NODE(ToBoolean) { SET(Boolean, FTLLowerDFGToB3_boolify(l, FTL_CHILD1)); }
FTL_NODE(LogicalNot) { SET(Boolean, FTLOutput_logicalNot(&l->out, FTLLowerDFGToB3_boolify(l, FTL_CHILD1))); }

FTL_NODE(TypeOf)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    const SpeculatedType type = typeOf(l, FTL_CHILD1);
    Results results = { 0 };
    BLOCK(continuation);
    LBasicBlock lastNext = OUT(insertNewBlocksBefore, continuation);
    BLOCK(cellCase);
    BLOCK(objectCase);
    BLOCK(functionCase);
    BLOCK(notFunctionCase);
    BLOCK(reallyObjectCase);
    BLOCK(slowPath);
    BLOCK(unreachable);
    BLOCK(notObjectCase);
    BLOCK(stringCase);
    BLOCK(notStringCase);
    BLOCK(bigIntCase);
    BLOCK(notBigIntCase);
    BLOCK(symbolCase);
    BLOCK(notSymbolCase);
    BLOCK(notCellCase);
    BLOCK(numberCase);
    BLOCK(notNumberCase);
    BLOCK(notNullCase);
    BLOCK(booleanCase);
    BLOCK(undefinedCase);
#define ANSWER(type) endWith(l, &results, CELL_CONSTANT((JSCell *)VM_typeofString(l->graph->vm, TypeofType_##type)), continuation)
    OUT(branch, ASK(isCell, value, type), TO(unsure, cellCase), TO(unsure, notCellCase));
    OUT(appendTo, cellCase, objectCase);
    OUT(branch, ASK(isObject, value, type), TO(unsure, objectCase), TO(unsure, notObjectCase));
    OUT(appendTo, objectCase, functionCase);
    OUT(branch, ASK(isFunction, value, type & SpecObject), TO(unsure, functionCase), TO(unsure, notFunctionCase));
    OUT(appendTo, functionCase, notFunctionCase);
    ANSWER(Function);
    OUT(appendTo, notFunctionCase, reallyObjectCase);
    OUT(branch, ASK(isExoticForTypeof, value, type & (SpecObject - SpecFunction)), TO(rarely, slowPath), TO(usually, reallyObjectCase));
    OUT(appendTo, reallyObjectCase, slowPath);
    ANSWER(Object);
    OUT(appendTo, slowPath, unreachable);
    LValue answer = FTL_LAZY_CALL(l, TypeOfObjectAsTypeofType, FTL_lazyPointer(realmOf(l)), FTL_lazyValue(value));
    const FTLSwitchCase cases[] = {
        { OUT(constInt32, TypeofType_Undefined), undefinedCase, FTLWeight_unset }, { OUT(constInt32, TypeofType_Object), reallyObjectCase, FTLWeight_unset }, { OUT(constInt32, TypeofType_Function), functionCase, FTLWeight_unset },
    };
    OUT(switchInstruction, OUT(castToInt32, answer), cases, 3, unreachable, FTLWeight_unset);
    OUT(appendTo, unreachable, notObjectCase);
    FTLOutput_unreachable(o);
    OUT(appendTo, notObjectCase, stringCase);
    OUT(branch, ASK(isString, value, type & (SpecCell - SpecObject)), TO(unsure, stringCase), TO(unsure, notStringCase));
    OUT(appendTo, stringCase, notStringCase);
    ANSWER(String);
    OUT(appendTo, notStringCase, bigIntCase);
    OUT(branch, ASK(isHeapBigInt, value, type & (SpecCell - SpecObject - SpecString)), TO(unsure, bigIntCase), TO(unsure, notBigIntCase));
    OUT(appendTo, bigIntCase, notBigIntCase);
    ANSWER(BigInt);
    OUT(appendTo, notBigIntCase, symbolCase);
    OUT(branch, ASK(isSymbol, value, type & (SpecCell - SpecObject - SpecString - SpecHeapBigInt)), TO(unsure, symbolCase), TO(unsure, notSymbolCase));
    OUT(appendTo, symbolCase, notSymbolCase);
    ANSWER(Symbol);
    OUT(appendTo, notSymbolCase, notCellCase);
    ANSWER(Object);
    OUT(appendTo, notCellCase, numberCase);
    OUT(branch, ASK(isNumber, value, type & ~SpecCell), TO(unsure, numberCase), TO(unsure, notNumberCase));
    OUT(appendTo, numberCase, notNumberCase);
    ANSWER(Number);
    OUT(appendTo, notNumberCase, notNullCase);
    OUT(branch, type & SpecOther ? OUT(equal, value, OUT(constInt64, (int64_t)ValueNull)) : o->booleanFalse, TO(unsure, reallyObjectCase), TO(unsure, notNullCase));
    OUT(appendTo, notNullCase, booleanCase);
    OUT(branch, ASK(isBoolean, value, type & ~(SpecCell | SpecFullNumber)), TO(unsure, booleanCase), TO(unsure, undefinedCase));
    OUT(appendTo, booleanCase, undefinedCase);
    ANSWER(Boolean);
    OUT(appendTo, undefinedCase, continuation);
    ANSWER(Undefined);
#undef ANSWER
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}

FTL_NODE(IsEmpty) { SET(Boolean, FTLOutput_isZero64(&l->out, LOW(JSValue, FTL_CHILD1))); }
FTL_NODE(IsEmptyStorage) { SET(Boolean, FTLOutput_isZero64(&l->out, LOW(Storage, FTL_CHILD1))); }
FTL_NODE(TypeOfIsUndefined) { SET(Boolean, equalNullOrUndefined(l, FTL_CHILD1, AllCellsAreFalse, EqualUndefined, false)); }
FTL_NODE(IsUndefinedOrNull)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    SET(Boolean, ASK(isOther, value, typeOf(l, FTL_CHILD1)));
}
FTL_NODE(IsBoolean)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    SET(Boolean, ASK(isBoolean, value, typeOf(l, FTL_CHILD1)));
}
FTL_NODE(IsNumber)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    SET(Boolean, ASK(isNumber, value, typeOf(l, FTL_CHILD1)));
}
FTL_NODE(IsCellWithType)
{
    FTLOutput *o = &l->out;
    const uint8_t first = (uint8_t)node->opInfo, last = (uint8_t)(node->opInfo >> 8);
    const SpeculatedType queried = speculationFromJSTypeRange(first, last);
    if (USE(FTL_CHILD1) == CellUse) {
        LValue cell = LOW(Cell, FTL_CHILD1);
        SET(Boolean, FTLLowerDFGToB3_isCellWithType(l, cell, first, last, queried, typeOf(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue value = LOW(JSValue, FTL_CHILD1);
    BLOCK(isCellCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanFalse, ASK(isCell, value, typeOf(l, FTL_CHILD1)), TO(unsure, isCellCase), TO(unsure, continuation));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, continuation);
    endWith(l, &results, FTLLowerDFGToB3_isCellWithType(l, value, first, last, queried, typeOf(l, FTL_CHILD1)), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}

FTL_NODE(CheckIsConstant)
{
    FTLOutput *o = &l->out;
    const ExitKind kind = (ExitKind)node->opInfo2 == ExitKind_Unset ? ExitKind_BadConstantValue : (ExitKind)node->opInfo2;
    const JSValue wanted = DFGNode_constant(node)->value;
    const bool isCell = USE(FTL_CHILD1) == CellUse;
    LValue value = isCell ? LOW(Cell, FTL_CHILD1) : LOW(JSValue, FTL_CHILD1);
    FTL_ASSERT(isCell == JSValue_isCell(wanted));
    FTLLowerDFGToB3_speculate(l, kind, BOX(value), DFGEdge_node(FTL_CHILD1), OUT(notEqual, value, isCell ? CELL_CONSTANT(JSValue_asCell(wanted)) : OUT(constInt64, (int64_t)wanted)));
}
FTL_NODE(CheckBadValue)
{
    (void)node;
    FTLLowerDFGToB3_terminate(l, ExitKind_BadConstantValue);
}
FTL_NODE(CheckNotEmpty)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    FTLLowerDFGToB3_speculate(l, ExitKind_TDZFailure, FTL_NO_VALUE, NULL, FTLOutput_isZero64(&l->out, value));
}
static void generateAssertNotEmpty(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    const GPRReg input = params->reps[0].reg;
    Jump done = branchTest64_crr(jit, NonZero, input, input);
    breakpoint(jit);
    Jump_link(jit, done);
}
FTL_NODE(AssertNotEmpty)
{
    if (!Options.validateGraph && !Options.validateGraphAtEachPhase)
        return;
    LValue value = LOW(JSValue, FTL_CHILD1);
    B3PatchpointValue *check = FTLOutput_patchpoint(&l->out, B3_Void);
    B3StackmapValue_append(l->proc, &check->stackmap, value, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_setGenerator(&check->stackmap, generateAssertNotEmpty, NULL);
}

/// JSGlobalObject::addressOfGlobalThis. In the realm's own file.
const JSValue *JSGlobalObject_addressOfGlobalThis(JSGlobalObject *realm);
/// A scope is never `this`, but the global object is one like any other object: quickjs-ng has no proxy in front of it.
FTL_NODE(ToThis)
{
    FTLOutput *o = &l->out;
    const bool isStrict = DFGNode_ecmaMode(node) == 0;
    LValue value = LOW(JSValue, FTL_CHILD1);
    BLOCK(isCellCase);
    BLOCK(isObjectCase);
    BLOCK(scopeCase);
    BLOCK(slowCase);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, ASK(isCell, value, typeOf(l, FTL_CHILD1)), TO(usually, isCellCase), TO(rarely, slowCase));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, isObjectCase);
    OUT(branch, ASK(isObject, value, typeOf(l, FTL_CHILD1) & SpecCellCheck), TO(usually, isObjectCase), TO(rarely, slowCase));
    OUT(appendTo, isObjectCase, scopeCase);
    branchWith(l, &results, value, FTLLowerDFGToB3_isTypeInRange(l, value, FirstScopeType + 1, LastScopeType), TO(rarely, scopeCase), TO(usually, continuation));
    OUT(appendTo, scopeCase, slowCase);
    endWith(l, &results, isStrict ? OUT(constInt64, (int64_t)ValueUndefined) : OUT(loadPtr, OUT(absolute, JSGlobalObject_addressOfGlobalThis(realmOf(l)))), continuation);
    OUT(appendTo, slowCase, continuation);
    endWith(l, &results, FTLLowerDFGToB3_vmCall(l, B3_Int64, isStrict ? operationIDToThisStrict : operationIDToThis, 2, (LValue[]){ REALM, value }), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}
FTL_NODE(ToPrimitive)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    BLOCK(isCellCase);
    BLOCK(isObjectCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, value, ASK(isCell, value, typeOf(l, FTL_CHILD1)), TO(unsure, isCellCase), TO(unsure, continuation));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, isObjectCase);
    branchWith(l, &results, value, ASK(isObject, value, typeOf(l, FTL_CHILD1)), TO(unsure, isObjectCase), TO(unsure, continuation));
    OUT(appendTo, isObjectCase, continuation);
    endWith(l, &results, FTL_VM_CALL(l, B3_Int64, ToPrimitive, REALM, value), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}
static void numberOr(L *l, DFGNode *node, LValue value, JITOperationID operation, bool keepsBigInts)
{
    FTLOutput *o = &l->out;
    const SpeculatedType type = typeOf(l, FTL_CHILD1);
    BLOCK(notNumber);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, value, ASK(isNumber, value, type), TO(unsure, continuation), TO(unsure, notNumber));
    LBasicBlock lastNext = OUT(appendTo, notNumber, continuation);
    if (keepsBigInts) {
        BLOCK(isCellPath);
        BLOCK(slowPath);
        OUT(branch, ASK(isCell, value, type), TO(unsure, isCellPath), TO(unsure, slowPath));
        OUT(appendToBlock, isCellPath);
        branchWith(l, &results, value, ASK(isHeapBigInt, value, type), TO(unsure, continuation), TO(unsure, slowPath));
        OUT(appendToBlock, slowPath);
    }
    endWith(l, &results, FTLLowerDFGToB3_vmCall(l, B3_Int64, operation, 2, (LValue[]){ REALM, value }), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}
enum { numberOfDigitsForSafeInt32 = 9 };
static void toNumberOfString(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    B3AbstractHeapRepository *heaps = l->heaps;
    LValue string = LOW(String, FTL_CHILD1);
    BLOCK(notRope);
    BLOCK(isShort);
    BLOCK(is8Bit);
    BLOCK(loop);
    BLOCK(isDigit);
    BLOCK(isInteger);
    BLOCK(notInteger);
    BLOCK(slowPath);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, isRopeString(l, string, FTL_CHILD1), TO(rarely, slowPath), TO(usually, notRope));
    LBasicBlock lastNext = OUT(appendTo, notRope, isShort);
    LValue letters = OUT(loadPtrAt, string, heaps->JSString_value), length = OUT(load32NonNegativeAt, letters, &heaps->StringImpl_length);
    OUT(branch, OUT(aboveOrEqual, OUT(sub, length, o->int32One), OUT(constInt32, numberOfDigitsForSafeInt32)), TO(unsure, slowPath), TO(unsure, isShort));
    OUT(appendTo, isShort, is8Bit);
    OUT(branch, OUT(testIsZero32, OUT(load32At, letters, &heaps->StringImpl_state), OUT(constInt32, StringImpl_flagIs8Bit)), TO(rarely, slowPath), TO(usually, is8Bit));
    OUT(appendTo, is8Bit, loop);
    LValue data = OUT(loadPtrAt, letters, &heaps->StringImpl_data), end = OUT(zeroExtPtr, length);
    FTLValueFromBlock initialIndex = OUT(anchor, o->intPtrZero), initialNumber = OUT(anchor, o->int32Zero);
    OUT(jump, loop);
    OUT(appendTo, loop, isDigit);
    LValue index = PHI(B3_Int64, initialIndex), number = PHI(B3_Int32, initialNumber);
    LValue digit = OUT(sub, OUT(load8ZeroExt32, OUT(baseIndex, &heaps->characters8, data, index, ValueEmpty, 0)), OUT(constInt32, '0'));
    OUT(branch, OUT(above, digit, OUT(constInt32, 9)), TO(unsure, notInteger), TO(usually, isDigit));
    OUT(appendTo, isDigit, isInteger);
    LValue nextNumber = OUT(add, OUT(mul, number, OUT(constInt32, 10)), digit), nextIndex = OUT(add, index, o->intPtrOne);
    FTLOutput_addIncomingToPhi(index, OUT(anchor, nextIndex));
    FTLOutput_addIncomingToPhi(number, OUT(anchor, nextNumber));
    OUT(branch, OUT(below, nextIndex, end), TO(unsure, loop), TO(unsure, isInteger));
    OUT(appendTo, isInteger, notInteger);
    endWith(l, &results, FTLLowerDFGToB3_boxInt32(l, nextNumber), continuation);
    OUT(appendTo, notInteger, slowPath);
    endWith(l, &results, FTL_VM_CALL(l, B3_Int64, ToNumberStringAfterInteger, REALM, string, OUT(castToInt32, index), number), continuation);
    OUT(appendTo, slowPath, continuation);
    endWith(l, &results, FTL_VM_CALL(l, B3_Int64, ToNumberString, REALM, string), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}
FTL_NODE(ToNumber)
{
    if (USE(FTL_CHILD1) == StringUse) {
        toNumberOfString(l, node);
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue value = LOW(JSValue, FTL_CHILD1);
    if (typeOf(l, FTL_CHILD1) & SpecBytecodeNumber)
        numberOr(l, node, value, operationIDToNumber, false);
    else
        SET(JSValue, FTL_VM_CALL(l, B3_Int64, ToNumber, REALM, value));
}
FTL_NODE(ToNumeric)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    if (typeOf(l, FTL_CHILD1) & (SpecBytecodeNumber | SpecHeapBigInt))
        numberOr(l, node, value, operationIDToNumeric, true);
    else
        SET(JSValue, FTL_VM_CALL(l, B3_Int64, ToNumeric, REALM, value));
}
FTL_NODE(CallNumberConstructor) { numberOr(l, node, LOW(JSValue, FTL_CHILD1), operationIDCallNumberConstructor, false); }

typedef LValue Predicate(FTLOutput *o, LValue number);
static LValue doubleIsNaN(FTLOutput *o, LValue number) { return OUT(doubleNotEqualOrUnordered, number, number); }
static LValue doubleIsFinite(FTLOutput *o, LValue number)
{
    LValue difference = OUT(doubleSub, number, number);
    return OUT(doubleEqual, difference, difference);
}
/// A number less its whole part is zero; for NaN and the infinities the difference is NaN.
static LValue doubleIsInteger(FTLOutput *o, LValue number) { return OUT(doubleEqual, OUT(doubleSub, number, OUT(doubleTrunc, number)), OUT(constDouble, 0)); }
static LValue doubleIsSafeInteger(FTLOutput *o, LValue number)
{
    LValue isInteger = OUT(doubleEqual, number, OUT(doubleTrunc, number));
    return OUT(bitAnd, isInteger, OUT(doubleLessThanOrEqual, OUT(doubleAbs, number), OUT(constDouble, 9007199254740991.0)));
}
static LValue numberPredicate(L *l, DFGEdge edge, bool resultForInt32, Predicate *predicate)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, edge);
    BLOCK(notInt32Case);
    BLOCK(doubleCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, OUT(constInt32, resultForInt32), ASK(isInt32, value, typeOf(l, edge)), TO(unsure, continuation), TO(unsure, notInt32Case));
    LBasicBlock lastNext = OUT(appendTo, notInt32Case, doubleCase);
    branchWith(l, &results, o->booleanFalse, ASK(isNotNumber, value, typeOf(l, edge) & ~SpecInt32Only), TO(unsure, continuation), TO(unsure, doubleCase));
    OUT(appendTo, doubleCase, continuation);
    endWith(l, &results, predicate(o, FTLLowerDFGToB3_unboxDouble(l, value, NULL)), continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, B3_Int32, &results);
}
static void askNumber(L *l, DFGNode *node, bool resultForInt32, Predicate *predicate)
{
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        SET(Boolean, predicate(&l->out, LOW(Double, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    SET(Boolean, numberPredicate(l, FTL_CHILD1, resultForInt32, predicate));
}
FTL_NODE(NumberIsNaN) { askNumber(l, node, false, doubleIsNaN); }
FTL_NODE(NumberIsFinite) { askNumber(l, node, true, doubleIsFinite); }
FTL_NODE(NumberIsSafeInteger) { askNumber(l, node, true, doubleIsSafeInteger); }
FTL_NODE(NumberIsInteger)
{
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    SET(Boolean, numberPredicate(l, FTL_CHILD1, true, doubleIsInteger));
}

/// An int32 has its answer at once; `ofInt32` is NULL where the int32 itself is the answer. All else asks the operation.
static LValue int32OrCall(L *l, DFGNode *node, B3Type type, LValue ofInt32, JITOperationID operation)
{
    FTLOutput *o = &l->out;
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue argument = LOW(JSValue, FTL_CHILD1);
    if (!(typeOf(l, FTL_CHILD1) & SpecInt32Only))
        return FTLLowerDFGToB3_vmCall(l, type, operation, 2, (LValue[]){ REALM, argument });
    BLOCK(notInt32NumberCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, ofInt32 ? ofInt32 : argument, ASK(isInt32, argument, typeOf(l, FTL_CHILD1)), TO(unsure, continuation), TO(unsure, notInt32NumberCase));
    LBasicBlock lastNext = OUT(appendTo, notInt32NumberCase, continuation);
    endWith(l, &results, FTLLowerDFGToB3_vmCall(l, type, operation, 2, (LValue[]){ REALM, argument }), continuation);
    OUT(appendTo, continuation, lastNext);
    return phiOf(l, type, &results);
}
FTL_NODE(GlobalIsNaN) { SET(Boolean, int32OrCall(l, node, B3_Int32, l->out.booleanFalse, operationIDIsNaN)); }
FTL_NODE(GlobalIsFinite) { SET(Boolean, int32OrCall(l, node, B3_Int32, l->out.booleanTrue, operationIDIsFinite)); }
FTL_NODE(ToIntegerOrInfinity)
{
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        LValue argument = LOW(Double, FTL_CHILD1);
        SET(JSValue, FTL_VM_CALL(l, B3_Int64, ToIntegerOrInfinityDouble, argument));
        return;
    }
    SET(JSValue, int32OrCall(l, node, B3_Int64, NULL, operationIDToIntegerOrInfinityUntyped));
}
FTL_NODE(ToLength)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == Int32Use) {
        LValue argument = LOW(Int32, FTL_CHILD1);
        SET(Int32, OUT(select, OUT(lessThan, argument, o->int32Zero), o->int32Zero, argument));
        return;
    }
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        LValue argument = LOW(Double, FTL_CHILD1);
        SET(JSValue, FTL_VM_CALL(l, B3_Int64, ToLengthDouble, argument));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue argument = LOW(JSValue, FTL_CHILD1);
    if (!(typeOf(l, FTL_CHILD1) & SpecInt32Only)) {
        SET(JSValue, FTL_VM_CALL(l, B3_Int64, ToLengthUntyped, REALM, argument));
        return;
    }
    BLOCK(int32Case);
    BLOCK(notInt32NumberCase);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, ASK(isInt32, argument, typeOf(l, FTL_CHILD1)), TO(unsure, int32Case), TO(unsure, notInt32NumberCase));
    LBasicBlock lastNext = OUT(appendTo, int32Case, notInt32NumberCase);
    LValue isNegative = OUT(lessThan, FTLLowerDFGToB3_unboxInt32(l, argument), o->int32Zero);
    endWith(l, &results, OUT(select, isNegative, OUT(constInt64, (int64_t)JSValue_fromInt32(0)), argument), continuation);
    OUT(appendTo, notInt32NumberCase, continuation);
    endWith(l, &results, FTL_VM_CALL(l, B3_Int64, ToLengthUntyped, REALM, argument), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(JSValue, phiOf(l, B3_Int64, &results));
}

FTL_NODE(IsObject)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    BLOCK(isCellCase);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanFalse, ASK(isCell, value, typeOf(l, FTL_CHILD1)), TO(unsure, isCellCase), TO(unsure, continuation));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, continuation);
    endWith(l, &results, ASK(isObject, value, typeOf(l, FTL_CHILD1)), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
FTL_NODE(TypeOfIsObject)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    const SpeculatedType type = typeOf(l, FTL_CHILD1);
    BLOCK(cellCase);
    BLOCK(notFunctionCase);
    BLOCK(objectCase);
    BLOCK(slowPath);
    BLOCK(notCellCase);
    BLOCK(continuation);
    Results results = { 0 };
    OUT(branch, ASK(isCell, value, type), TO(unsure, cellCase), TO(unsure, notCellCase));
    LBasicBlock lastNext = OUT(appendTo, cellCase, notFunctionCase);
    branchWith(l, &results, o->booleanFalse, ASK(isFunction, value, type), TO(unsure, continuation), TO(unsure, notFunctionCase));
    OUT(appendTo, notFunctionCase, objectCase);
    branchWith(l, &results, o->booleanFalse, ASK(isObject, value, type), TO(unsure, objectCase), TO(unsure, continuation));
    OUT(appendTo, objectCase, slowPath);
    branchWith(l, &results, o->booleanTrue, ASK(isExoticForTypeof, value, type), TO(rarely, slowPath), TO(usually, continuation));
    OUT(appendTo, slowPath, notCellCase);
    endWith(l, &results, isNotZero(l, FTL_LAZY_CALL(l, TypeOfIsObject, FTL_lazyPointer(realmOf(l)), FTL_lazyValue(value))), continuation);
    OUT(appendTo, notCellCase, continuation);
    endWith(l, &results, OUT(equal, value, OUT(constInt64, (int64_t)ValueNull)), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
/// The two questions differ only in the operation; FTL_LAZY_CALL takes a name, so each has its own call.
static void isCallable(L *l, DFGNode *node, bool isTypeOf)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    const SpeculatedType type = typeOf(l, FTL_CHILD1);
    BLOCK(cellCase);
    BLOCK(notFunctionCase);
    BLOCK(slowPath);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanFalse, ASK(isCell, value, type), TO(unsure, cellCase), TO(unsure, continuation));
    LBasicBlock lastNext = OUT(appendTo, cellCase, notFunctionCase);
    branchWith(l, &results, o->booleanTrue, ASK(isFunction, value, type), TO(unsure, continuation), TO(unsure, notFunctionCase));
    OUT(appendTo, notFunctionCase, slowPath);
    branchWith(l, &results, o->booleanFalse, ASK(isExoticForTypeof, value, type), TO(rarely, slowPath), TO(usually, continuation));
    OUT(appendTo, slowPath, continuation);
    LValue answer = isTypeOf ? FTL_LAZY_CALL(l, TypeOfIsFunction, FTL_lazyPointer(realmOf(l)), FTL_lazyValue(value)) : FTL_LAZY_CALL(l, ObjectIsCallable, FTL_lazyPointer(realmOf(l)), FTL_lazyValue(value));
    endWith(l, &results, isNotZero(l, answer), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
FTL_NODE(IsCallable) { isCallable(l, node, false); }
FTL_NODE(TypeOfIsFunction) { isCallable(l, node, true); }
FTL_NODE(IsConstructor)
{
    LValue value = LOW(JSValue, FTL_CHILD1);
    SET(Boolean, FTL_VM_CALL(l, B3_Int32, IsConstructor, REALM, value));
}
static_assert(DerivedArrayType == ArrayType + 1 && ProxyObjectType > DerivedArrayType, "one unsigned comparison asks for both kinds of arrays");
FTL_NODE(ArrayIsArray)
{
    FTLOutput *o = &l->out;
    LValue value = LOW(JSValue, FTL_CHILD1);
    BLOCK(isCellCase);
    BLOCK(checkProxy);
    BLOCK(slowPath);
    BLOCK(continuation);
    Results results = { 0 };
    branchWith(l, &results, o->booleanFalse, ASK(isCell, value, typeOf(l, FTL_CHILD1)), TO(usually, isCellCase), TO(rarely, continuation));
    LBasicBlock lastNext = OUT(appendTo, isCellCase, checkProxy);
    LValue adjustedType = OUT(sub, OUT(load8ZeroExt32At, value, &l->heaps->JSCell_typeInfoType), OUT(constInt32, ArrayType));
    branchWith(l, &results, o->booleanTrue, OUT(belowOrEqual, adjustedType, OUT(constInt32, DerivedArrayType - ArrayType)), TO(usually, continuation), TO(unsure, checkProxy));
    OUT(appendTo, checkProxy, slowPath);
    branchWith(l, &results, o->booleanFalse, OUT(equal, adjustedType, OUT(constInt32, ProxyObjectType - ArrayType)), TO(rarely, slowPath), TO(usually, continuation));
    OUT(appendTo, slowPath, continuation);
    endWith(l, &results, isNotZero(l, FTL_LAZY_CALL(l, ArrayIsArray, FTL_lazyPointer(realmOf(l)), FTL_lazyValue(value))), continuation);
    OUT(appendTo, continuation, lastNext);
    SET(Boolean, phiOf(l, B3_Int32, &results));
}
