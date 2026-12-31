/// The nodes for texts and regular expressions, from the graph of the DFG to B3. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "layout.h"
#include "thunks.h"
#include "yarr.h"
#include "FTLLowerSupport.h"
#include "FTLLowerStringsWanted.h"
#include "../assembler/LinkBuffer.h"
#include "../dfg/DFGPlan.h"
#include "../runtime/JSString.h"
#include "../runtime/StringImpl.h"

#ifndef JSString_MaxLength
#define JSString_MaxLength ((UINT32_C(1) << 30) - 1)
#endif

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define O (&l->out)
#define HEAP(name) (&l->heaps->name)
#define NUM(n) FTLOutput_constInt32(O, (n))
#define PTRNUM(n) FTLOutput_constInt64(O, (int64_t)(n))
#define USUALLY FTLWeightedTarget_usually
#define RARELY FTLWeightedTarget_rarely
#define UNSURE FTLWeightedTarget_unsure
#define CALL(operation, ...) FTL_VM_CALL(l, B3_Int64, operation, __VA_ARGS__)
#define REALM realmOf(l)

/// The values that one node gives, each at the end of its block.
typedef struct Results { uint32_t count; FTLValueFromBlock from[8]; } Results;
static void give(L *l, Results *r, LValue v)
{
    FTL_ASSERT(r->count < 8);
    r->from[r->count++] = FTLOutput_anchor(O, v);
}
static void giveAndJump(L *l, Results *r, LValue v, LBasicBlock to)
{
    give(l, r, v);
    FTLOutput_jump(O, to);
}
static LValue phi(L *l, B3Type type, const Results *r) { return FTLOutput_phi(O, type, r->count, r->from); }

static LValue realmOf(L *l) { return SELF(weakPointer)(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject); }
static LValue emptyString(L *l) { return SELF(weakPointer)(l, (JSCell *)jsEmptyString(l->graph->vm)); }
static LValue fiberOf(L *l, LValue string) { return FTLOutput_loadPtrAt(O, string, l->heaps->JSString_value); }
static LValue stateOf(L *l, LValue impl) { return FTLOutput_load32At(O, impl, HEAP(StringImpl_state)); }
static LValue is16BitImpl(L *l, LValue impl) { return FTLOutput_testIsZero32(O, stateOf(l, impl), NUM(StringImpl_flagIs8Bit)); }
static LValue lengthOfImpl(L *l, LValue impl) { return FTLOutput_load32NonNegativeAt(O, impl, HEAP(StringImpl_length)); }
static LValue dataOfImpl(L *l, LValue impl) { return FTLOutput_loadPtrAt(O, impl, HEAP(StringImpl_data)); }
static LValue keepAlive(L *l, LValue v) { return SELF(ensureStillAliveHere)(l, 1, &v), v; }

/// Node::dynamicCastConstant<JSString*>.
static const JSString *constantText(DFGEdge e)
{
    const DFGNode *n = DFGEdge_node(e);
    if (n->op != DFG_JSConstant)
        return NULL;
    const JSValue v = DFGNode_constant(n)->value;
    return JSValue_isCell(v) && ((const JSCell *)(uintptr_t)v)->type == StringType ? (const JSString *)(uintptr_t)v : NULL;
}
static uint32_t lengthOfText(const JSString *s)
{
    const uintptr_t fiber = __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? ((const JSRopeString *)s)->length : ((const StringImpl *)fiber)->length;
}
static bool isText8Bit(const JSString *s)
{
    const uintptr_t fiber = __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? fiber & is8BitInPointer : ((const StringImpl *)fiber)->hashAndFlags & StringImpl_flagIs8Bit;
}
static bool canBeRope(L *l, DFGEdge e)
{
    if (!DFGEdge_node(e))
        return true;
    if (!(SELF(provenType)(l, e) & SpecString & ~SpecStringResolved))
        return false;
    const JSValue v = SELF(provenValue)(l, e);
    if (v != ValueEmpty && JSValue_isCell(v) && ((const JSCell *)(uintptr_t)v)->type == StringType && !(__atomic_load_n(&((const JSString *)(uintptr_t)v)->fiber, __ATOMIC_ACQUIRE) & isRopeInPointer))
        return false;
    return DFGEdge_node(e)->op != DFG_LazyJSConstant;
}
static LValue isRopeString(L *l, LValue string, DFGEdge e)
{
    return canBeRope(l, e) ? FTLOutput_testNonZeroPtr(O, fiberOf(l, string), PTRNUM(isRopeInPointer)) : O->booleanFalse;
}
/// The length as a constant, or NULL. A thread of the runtime may resolve the text meanwhile; its length stays.
static LValue tryGetConstantStringLength(L *l, DFGEdge e)
{
    const DFGNode *n = DFGEdge_node(e);
    if (n->op == DFG_LazyJSConstant && DFGNode_lazyJSValue(n)->kind == DFG_KnownStringImpl)
        return NUM((int32_t)DFGNode_lazyJSValue(n)->letters->length);
    const JSString *s = constantText(e);
    return s ? NUM((int32_t)lengthOfText(s)) : NULL;
}
static LValue lengthOfResolved(L *l, LValue impl, DFGEdge e)
{
    LValue known = tryGetConstantStringLength(l, e);
    return known ? known : lengthOfImpl(l, impl);
}

static bool isZeroOffset(LValue offset) { return offset->kind.opcode == B3_Const32 && !((const B3ConstValue *)offset)->i32; }
/// baseIndexWithProvenValue.
static B3TypedPointer letterAt(L *l, B3IndexedAbstractHeap *heap, LValue data, LValue index, DFGEdge indexEdge)
{
    return FTLOutput_baseIndex(O, heap, data, FTLOutput_zeroExtPtr(O, index), SELF(provenValue)(l, indexEdge), 0);
}
static B3TypedPointer characterAddress(L *l, B3IndexedAbstractHeap *heap, LValue data, LValue index, LValue offset, DFGEdge indexEdge)
{
    if (isZeroOffset(offset))
        return letterAt(l, heap, data, index, indexEdge);
    return FTLOutput_baseIndex(O, heap, data, FTLOutput_zeroExtPtr(O, FTLOutput_add(O, index, offset)), ValueEmpty, 0);
}

typedef struct StringCharacters { LValue impl, offset, length; } StringCharacters;
/// The letters of a text begin at `offset` in `impl`. A slice is read in its base, any other rope is resolved. Ask `impl` for the width, not the rope: the base can have become an atom of the other width.
static StringCharacters stringCharacters(L *l, LValue string, DFGEdge e)
{
    if (!canBeRope(l, e)) {
        LValue impl = fiberOf(l, string);
        return (StringCharacters){ impl, O->int32Zero, lengthOfResolved(l, impl, e) };
    }
    LBasicBlock resolvedCase = FTLOutput_newBlock(O), ropeCase = FTLOutput_newBlock(O), substringCase = FTLOutput_newBlock(O), resolveCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results impls = { 0 }, offsets = { 0 }, lengths = { 0 };
    LValue fiber = fiberOf(l, string);
    FTLOutput_branch(O, FTLOutput_testNonZeroPtr(O, fiber, PTRNUM(isRopeInPointer)), UNSURE(ropeCase), UNSURE(resolvedCase));

    LBasicBlock lastNext = FTLOutput_appendTo(O, resolvedCase, ropeCase);
    give(l, &impls, fiber);
    give(l, &offsets, O->int32Zero);
    giveAndJump(l, &lengths, lengthOfImpl(l, fiber), continuation);

    FTLOutput_appendTo(O, ropeCase, substringCase);
    FTLOutput_branch(O, FTLOutput_testIsZeroPtr(O, fiber, PTRNUM(isSubstringInPointer)), RARELY(resolveCase), USUALLY(substringCase));

    FTLOutput_appendTo(O, substringCase, resolveCase);
    LValue lengthAndBaseLower = FTLOutput_load64At(O, string, HEAP(JSRopeString_fiber1)), baseUpperAndOffset = FTLOutput_load64At(O, string, HEAP(JSRopeString_fiber2));
    LValue base = FTLOutput_bitOr(O, FTLOutput_lShr(O, lengthAndBaseLower, NUM(32)), FTLOutput_shl(O, FTLOutput_bitAnd(O, baseUpperAndOffset, PTRNUM(0xffff)), NUM(32)));
    give(l, &impls, fiberOf(l, base));
    give(l, &offsets, FTLOutput_castToInt32(O, FTLOutput_lShr(O, baseUpperAndOffset, NUM(16))));
    giveAndJump(l, &lengths, FTLOutput_load32NonNegativeAt(O, string, HEAP(JSRopeString_length)), continuation);

    FTLOutput_appendTo(O, resolveCase, continuation);
    LValue impl = fiberOf(l, CALL(ResolveRopeString, REALM, string));
    give(l, &impls, impl);
    give(l, &offsets, O->int32Zero);
    giveAndJump(l, &lengths, lengthOfImpl(l, impl), continuation);

    FTLOutput_appendTo(O, continuation, lastNext);
    return (StringCharacters){ phi(l, B3_Int64, &impls), phi(l, B3_Int32, &offsets), phi(l, B3_Int32, &lengths) };
}

/// The text of one letter of a resolved text: the end of charAt, at, slice, substring and substr. Writing goes on in a block of the caller, `next` is the block behind the last one of these.
static void singleCharacter(L *l, Results *results, LValue impl, LValue index, JSValue indexAsConstant, LBasicBlock next, LBasicBlock continuation)
{
    LBasicBlock is8Bit = FTLOutput_newBlock(O), is16Bit = FTLOutput_newBlock(O), bigCharacter = FTLOutput_newBlock(O), bitsContinuation = FTLOutput_newBlock(O);
    Results letters = { 0 };
    LValue data = dataOfImpl(l, impl);
    FTLOutput_branch(O, is16BitImpl(l, impl), UNSURE(is16Bit), UNSURE(is8Bit));

    FTLOutput_appendTo(O, is8Bit, is16Bit);
    giveAndJump(l, &letters, FTLOutput_load8ZeroExt32(O, FTLOutput_baseIndex(O, HEAP(characters8), data, FTLOutput_zeroExtPtr(O, index), indexAsConstant, 0)), bitsContinuation);

    FTLOutput_appendTo(O, is16Bit, bigCharacter);
    LValue wide = FTLOutput_load16ZeroExt32(O, FTLOutput_baseIndex(O, HEAP(characters16), data, FTLOutput_zeroExtPtr(O, index), indexAsConstant, 0));
    give(l, &letters, wide);
    FTLOutput_branch(O, FTLOutput_above(O, wide, NUM(maxSingleCharacterString)), RARELY(bigCharacter), USUALLY(bitsContinuation));

    FTLOutput_appendTo(O, bigCharacter, bitsContinuation);
    giveAndJump(l, results, CALL(SingleCharacterString, l->vmValue, wide), continuation);

    FTLOutput_appendTo(O, bitsContinuation, next);
    LValue singles = FTLOutput_constIntPtr(O, VM_singleCharacterStrings(l->graph->vm));
    giveAndJump(l, results, FTLOutput_loadPtr(O, FTLOutput_baseIndex(O, HEAP(singleCharacterStrings), singles, FTLOutput_zeroExtPtr(O, phi(l, B3_Int32, &letters)), ValueEmpty, 0)), continuation);
}

FTL_NODE(ResolveRope)
{
    LValue string = SELF(lowCell)(l, FTL_CHILD1);
    LBasicBlock slowPath = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    give(l, &results, string);
    FTLOutput_branch(O, isRopeString(l, string, FTL_CHILD1), RARELY(slowPath), USUALLY(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(O, slowPath, continuation);
    giveAndJump(l, &results, CALL(ResolveRopeString, REALM, string), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}

FTL_NODE(StringCharCodeAt)
{
    LBasicBlock is8Bit = FTLOutput_newBlock(O), is16Bit = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    LValue base = SELF(lowString)(l, FTL_CHILD1), index = SELF(lowInt32)(l, FTL_CHILD2);
    const StringCharacters s = stringCharacters(l, base, FTL_CHILD1);
    LValue data = dataOfImpl(l, s.impl);
    if (!DFGArrayMode_isInBounds(DFGNode_arrayMode(node)))
        SELF(speculate)(l, ExitKind_Uncountable, FTL_NO_VALUE, NULL, FTLOutput_aboveOrEqual(O, index, s.length));
    FTLOutput_branch(O, is16BitImpl(l, s.impl), UNSURE(is16Bit), UNSURE(is8Bit));
    Results letters = { 0 };
    LBasicBlock lastNext = FTLOutput_appendTo(O, is8Bit, is16Bit);
    giveAndJump(l, &letters, FTLOutput_load8ZeroExt32(O, characterAddress(l, HEAP(characters8), data, index, s.offset, FTL_CHILD2)), continuation);
    FTLOutput_appendTo(O, is16Bit, continuation);
    giveAndJump(l, &letters, FTLOutput_load16ZeroExt32(O, characterAddress(l, HEAP(characters16), data, index, s.offset, FTL_CHILD2)), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    keepAlive(l, base);
    SELF(setInt32)(l, phi(l, B3_Int32, &letters));
}

FTL_NODE(StringCodePointAt)
{
    LBasicBlock is8Bit = FTLOutput_newBlock(O), is16Bit = FTLOutput_newBlock(O), isLeadSurrogate = FTLOutput_newBlock(O), mayHaveTrailSurrogate = FTLOutput_newBlock(O), hasTrailSurrogate = FTLOutput_newBlock(O),
                continuation = FTLOutput_newBlock(O);
    LValue base = SELF(lowString)(l, FTL_CHILD1), index = SELF(lowInt32)(l, FTL_CHILD2);
    const StringCharacters s = stringCharacters(l, base, FTL_CHILD1);
    if (!DFGArrayMode_isInBounds(DFGNode_arrayMode(node)))
        SELF(speculate)(l, ExitKind_Uncountable, FTL_NO_VALUE, NULL, FTLOutput_aboveOrEqual(O, index, s.length));
    LValue data = dataOfImpl(l, s.impl), mask = NUM((int32_t)0xfffffc00);
    FTLOutput_branch(O, is16BitImpl(l, s.impl), UNSURE(is16Bit), UNSURE(is8Bit));
    Results results = { 0 };

    LBasicBlock lastNext = FTLOutput_appendTo(O, is8Bit, is16Bit);
    giveAndJump(l, &results, FTLOutput_load8ZeroExt32(O, characterAddress(l, HEAP(characters8), data, index, s.offset, FTL_CHILD2)), continuation);

    FTLOutput_appendTo(O, is16Bit, isLeadSurrogate);
    LValue lead = FTLOutput_load16ZeroExt32(O, characterAddress(l, HEAP(characters16), data, index, s.offset, FTL_CHILD2));
    give(l, &results, lead);
    FTLOutput_branch(O, FTLOutput_notEqual(O, FTLOutput_bitAnd(O, lead, mask), NUM(0xd800)), UNSURE(continuation), UNSURE(isLeadSurrogate));

    FTLOutput_appendTo(O, isLeadSurrogate, mayHaveTrailSurrogate);
    LValue nextIndex = FTLOutput_add(O, index, O->int32One);
    give(l, &results, lead);
    FTLOutput_branch(O, FTLOutput_aboveOrEqual(O, nextIndex, s.length), UNSURE(continuation), UNSURE(mayHaveTrailSurrogate));

    FTLOutput_appendTo(O, mayHaveTrailSurrogate, hasTrailSurrogate);
    const JSValue known = SELF(provenValue)(l, FTL_CHILD2);
    const JSValue nextKnown = known != ValueEmpty && JSValue_isInt32(known) && JSValue_asInt32(known) != INT32_MAX ? JSValue_fromInt32(JSValue_asInt32(known) + 1) : ValueEmpty;
    LValue trail = FTLOutput_load16ZeroExt32(O, isZeroOffset(s.offset) ? FTLOutput_baseIndex(O, HEAP(characters16), data, FTLOutput_zeroExtPtr(O, nextIndex), nextKnown, 0)
                                                                      : FTLOutput_baseIndex(O, HEAP(characters16), data, FTLOutput_zeroExtPtr(O, FTLOutput_add(O, nextIndex, s.offset)), ValueEmpty, 0));
    give(l, &results, lead);
    FTLOutput_branch(O, FTLOutput_notEqual(O, FTLOutput_bitAnd(O, trail, mask), NUM(0xdc00)), UNSURE(continuation), UNSURE(hasTrailSurrogate));

    FTLOutput_appendTo(O, hasTrailSurrogate, continuation);
    enum { surrogateOffset = (0xd800 << 10) + 0xdc00 - 0x10000 };
    giveAndJump(l, &results, FTLOutput_sub(O, FTLOutput_add(O, FTLOutput_shl(O, lead, NUM(10)), trail), NUM(surrogateOffset)), continuation);

    FTLOutput_appendTo(O, continuation, lastNext);
    keepAlive(l, base);
    SELF(setInt32)(l, phi(l, B3_Int32, &results));
}

static JSGlobalObject *realmFor(L *l, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(l->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
#define IS_WATCHING(node, set) DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, realmFor(l, node), &JSGlobalObject_watchpoints(realmFor(l, node))->set)
bool FTLLowerDFGToB3_isWatchingStringPrototypeChain(L *l, DFGNode *node) { return IS_WATCHING(node, stringPrototypeChainIsSaneWatchpointSet); }

/// compileStringCharAtImpl: charAt, at, and GetByVal of a text.
LValue FTLLowerDFGToB3_stringCharAt(L *l, DFGNode *node)
{
    uint32_t childCount;
    const DFGEdge *children = DFGGraph_children(l->graph, node, &childCount), baseEdge = children[0], indexEdge = children[1];
    LValue base = SELF(lowString)(l, baseEdge), originalIndex = SELF(lowInt32)(l, indexEdge), impl = fiberOf(l, base), length = lengthOfResolved(l, impl, baseEdge);
    const bool isAt = node->op == DFG_StringAt, boundsCheckLowered = isAt && DFGArrayMode_isInBounds(DFGNode_arrayMode(node));
    LValue index = isAt && !boundsCheckLowered ? FTLOutput_select(O, FTLOutput_lessThan(O, originalIndex, O->int32Zero), FTLOutput_add(O, length, originalIndex), originalIndex) : originalIndex;
    LBasicBlock fastPath = FTLOutput_newBlock(O), slowPath = boundsCheckLowered ? NULL : FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    if (boundsCheckLowered)
        FTLOutput_jump(O, fastPath);
    else
        FTLOutput_branch(O, FTLOutput_aboveOrEqual(O, index, length), RARELY(slowPath), USUALLY(fastPath));
    Results results = { 0 };
    LBasicBlock behindFast = slowPath ? slowPath : continuation, lastNext = FTLOutput_appendTo(O, fastPath, behindFast);
    singleCharacter(l, &results, impl, index, isAt ? ValueEmpty : SELF(provenValue)(l, indexEdge), behindFast, continuation);

    if (slowPath) {
        FTLOutput_appendTo(O, slowPath, continuation);
        if (node->op == DFG_StringCharAt)
            give(l, &results, emptyString(l));
        else if (DFGArrayMode_isInBounds(DFGNode_arrayMode(node))) {
            SELF(speculate)(l, ExitKind_OutOfBounds, FTL_NO_VALUE, NULL, O->booleanTrue);
            give(l, &results, O->intPtrZero);
        } else if (isAt)
            give(l, &results, PTRNUM(ValueUndefined));
        else {
            if (FTLLowerDFGToB3_isWatchingStringPrototypeChain(l, node)) {
                LBasicBlock negativeIndex = FTLOutput_newBlock(O);
                give(l, &results, PTRNUM(ValueUndefined));
                FTLOutput_branch(O, FTLOutput_lessThan(O, index, O->int32Zero), RARELY(negativeIndex), USUALLY(continuation));
                FTLOutput_appendTo(O, negativeIndex, continuation);
            }
            give(l, &results, CALL(GetByValStringInt, REALM, base, index));
        }
        FTLOutput_jump(O, continuation);
    }
    FTLOutput_appendTo(O, continuation, lastNext);
    keepAlive(l, base);
    return phi(l, B3_Int64, &results);
}
void FTLLowerDFGToB3_getByValOfString(L *l, DFGNode *node) { SELF(setJSValue)(l, SELF(stringCharAt)(l, node)); }
void FTLLowerDFGToB3_getArrayLengthOfString(L *l, DFGNode *node)
{
    LValue string = SELF(lowCell)(l, FTL_CHILD1), known = tryGetConstantStringLength(l, FTL_CHILD1);
    if (known) {
        SELF(setInt32)(l, known);
        return;
    }
    LBasicBlock ropePath = FTLOutput_newBlock(O), nonRopePath = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results lengths = { 0 };
    FTLOutput_branch(O, isRopeString(l, string, FTL_CHILD1), RARELY(ropePath), USUALLY(nonRopePath));
    LBasicBlock lastNext = FTLOutput_appendTo(O, ropePath, nonRopePath);
    giveAndJump(l, &lengths, FTLOutput_load32NonNegativeAt(O, string, HEAP(JSRopeString_length)), continuation);
    FTLOutput_appendTo(O, nonRopePath, continuation);
    giveAndJump(l, &lengths, lengthOfImpl(l, fiberOf(l, string)), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setInt32)(l, phi(l, B3_Int32, &lengths));
}
FTL_NODE(StringCharAt) { SELF(setJSValue)(l, SELF(stringCharAt)(l, node)); }
FTL_NODE(StringAt) { SELF(setJSValue)(l, SELF(stringCharAt)(l, node)); }

static void fromCharCodeOrCodePoint(L *l, DFGNode *node, bool isCodePoint)
{
    if (DFGEdge_useKind(FTL_CHILD1) == UntypedUse) {
        LValue v = SELF(lowJSValue)(l, FTL_CHILD1);
        SELF(setJSValue)(l, isCodePoint ? CALL(StringFromCodePointUntyped, REALM, v) : CALL(StringFromCharCodeUntyped, REALM, v));
        return;
    }
    LValue value = SELF(lowInt32)(l, FTL_CHILD1);
    LBasicBlock smallIntCase = FTLOutput_newBlock(O), slowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    FTLOutput_branch(O, FTLOutput_above(O, value, NUM(maxSingleCharacterString)), RARELY(slowCase), USUALLY(smallIntCase));
    LBasicBlock lastNext = FTLOutput_appendTo(O, smallIntCase, slowCase);
    LValue singles = FTLOutput_constIntPtr(O, VM_singleCharacterStrings(l->graph->vm));
    giveAndJump(l, &results, FTLOutput_loadPtr(O, FTLOutput_baseIndex(O, HEAP(singleCharacterStrings), singles, FTLOutput_zeroExtPtr(O, value), ValueEmpty, 0)), continuation);
    FTLOutput_appendTo(O, slowCase, continuation);
    giveAndJump(l, &results, isCodePoint ? CALL(StringFromCodePoint, REALM, value) : CALL(StringFromCharCode, REALM, value), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
FTL_NODE(StringFromCharCode) { fromCharCodeOrCodePoint(l, node, false); }
FTL_NODE(StringFromCodePoint) { fromCharCodeOrCodePoint(l, node, true); }

/// populateSliceRange and populateSubstringRange. `end` may be NULL: to the end of the text.
typedef struct TextRange { LValue from, to; } TextRange;
static LValue pickIndex(L *l, LValue index, LValue length)
{
    return FTLOutput_select(O, FTLOutput_greaterThanOrEqual(O, index, O->int32Zero), FTLOutput_select(O, FTLOutput_above(O, index, length), length, index),
        FTLOutput_select(O, FTLOutput_lessThan(O, FTLOutput_add(O, length, index), O->int32Zero), O->int32Zero, FTLOutput_add(O, length, index)));
}
static TextRange sliceRange(L *l, LValue start, LValue end, LValue length)
{
    LValue to = end ? pickIndex(l, end, length) : length;
    return (TextRange){ pickIndex(l, start, length), to };
}
static LValue clampIndex(L *l, LValue index, LValue length)
{
    return FTLOutput_select(O, FTLOutput_lessThan(O, index, O->int32Zero), O->int32Zero, FTLOutput_select(O, FTLOutput_greaterThan(O, index, length), length, index));
}
static TextRange substringRange(L *l, LValue start, LValue end, LValue length)
{
    if (!end)
        return (TextRange){ clampIndex(l, start, length), length };
    LValue isReversed = FTLOutput_greaterThan(O, start, end);
    return (TextRange){ clampIndex(l, FTLOutput_select(O, isReversed, end, start), length), clampIndex(l, FTLOutput_select(O, isReversed, start, end), length) };
}

/// A rope of which nobody has written the pieces yet; the empty first piece keeps it safe for the collector if the node leaves before they are there.
static LValue allocateRope(L *l, LBasicBlock slowPath)
{
    LValue structure = SELF(weakStructure)(l, DFGGraph_stringStructure(l->graph));
    return SELF(allocateCell)(l, FTLOutput_constIntPtr(O, JSRopeString_allocator(l->graph->vm)), structure, slowPath);
}

static void sliceOrSubstring(L *l, DFGNode *node)
{
    const bool isSlice = node->op == DFG_StringSlice;
    LBasicBlock lengthCheckCase = FTLOutput_newBlock(O), emptyCase = FTLOutput_newBlock(O), notEmptyCase = FTLOutput_newBlock(O), oneCharCase = FTLOutput_newBlock(O), multiCharCase = FTLOutput_newBlock(O),
                notLengthTwoCase = FTLOutput_newBlock(O), ropeAllocCase = FTLOutput_newBlock(O), ropeSlowAlloc = FTLOutput_newBlock(O), ropeSlowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    LValue string = SELF(lowString)(l, FTL_CHILD1), start = SELF(lowInt32)(l, FTL_CHILD2), end = DFGEdge_node(FTL_CHILD3) ? SELF(lowInt32)(l, FTL_CHILD3) : NULL;
    FTLOutput_branch(O, isRopeString(l, string, FTL_CHILD1), RARELY(ropeSlowCase), USUALLY(lengthCheckCase));
    Results results = { 0 };

    LBasicBlock lastNext = FTLOutput_appendTo(O, lengthCheckCase, emptyCase);
    LValue impl = fiberOf(l, string), length = lengthOfResolved(l, impl, FTL_CHILD1);
    const TextRange range = isSlice ? sliceRange(l, start, end, length) : substringRange(l, start, end, length);
    LValue span = FTLOutput_sub(O, range.to, range.from);
    FTLOutput_branch(O, FTLOutput_lessThanOrEqual(O, span, O->int32Zero), UNSURE(emptyCase), UNSURE(notEmptyCase));

    FTLOutput_appendTo(O, emptyCase, notEmptyCase);
    giveAndJump(l, &results, emptyString(l), continuation);
    FTLOutput_appendTo(O, notEmptyCase, oneCharCase);
    FTLOutput_branch(O, FTLOutput_equal(O, span, O->int32One), UNSURE(oneCharCase), UNSURE(multiCharCase));

    FTLOutput_appendTo(O, oneCharCase, multiCharCase);
    singleCharacter(l, &results, impl, range.from, ValueEmpty, multiCharCase, continuation);

    FTLOutput_appendTo(O, multiCharCase, notLengthTwoCase);
    give(l, &results, string);
    FTLOutput_branch(O, FTLOutput_equal(O, span, length), UNSURE(continuation), UNSURE(notLengthTwoCase));
    FTLOutput_appendTo(O, notLengthTwoCase, ropeAllocCase);
    FTLOutput_branch(O, FTLOutput_equal(O, span, NUM(2)), RARELY(ropeSlowAlloc), USUALLY(ropeAllocCase));

    FTLOutput_appendTo(O, ropeAllocCase, ropeSlowAlloc);
    LValue rope = allocateRope(l, ropeSlowAlloc);
    LValue widthOfBase = FTLOutput_zeroExtPtr(O, FTLOutput_bitAnd(O, stateOf(l, impl), NUM(StringImpl_flagIs8Bit)));
    FTLOutput_storePtrAt(O, FTLOutput_bitOr(O, PTRNUM(isRopeInPointer | isSubstringInPointer), widthOfBase), rope, HEAP(JSRopeString_fiber0));
    FTLOutput_storePtrAt(O, FTLOutput_bitOr(O, FTLOutput_zeroExtPtr(O, span), FTLOutput_shl(O, string, NUM(32))), rope, HEAP(JSRopeString_fiber1));
    FTLOutput_storePtrAt(O, FTLOutput_bitOr(O, FTLOutput_lShr(O, string, NUM(32)), FTLOutput_shl(O, FTLOutput_zeroExtPtr(O, range.from), NUM(16))), rope, HEAP(JSRopeString_fiber2));
    SELF(mutatorFence)(l);
    giveAndJump(l, &results, rope, continuation);

    FTLOutput_appendTo(O, ropeSlowAlloc, ropeSlowCase);
    giveAndJump(l, &results, CALL(StringSubstr, REALM, string, range.from, span), continuation);

    FTLOutput_appendTo(O, ropeSlowCase, continuation);
    LValue whole = isSlice ? (end ? CALL(StringSliceWithEnd, REALM, string, start, end) : CALL(StringSlice, REALM, string, start)) : end ? CALL(StringSubstringWithEnd, REALM, string, start, end) : CALL(StringSubstring, REALM, string, start);
    giveAndJump(l, &results, whole, continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
FTL_NODE(StringSlice) { sliceOrSubstring(l, node); }
FTL_NODE(StringSubstring) { sliceOrSubstring(l, node); }

FTL_NODE(StringSubstr)
{
    LBasicBlock lengthCheckCase = FTLOutput_newBlock(O), emptyCase = FTLOutput_newBlock(O), notEmptyCase = FTLOutput_newBlock(O), oneCharCase = FTLOutput_newBlock(O), slowCase = FTLOutput_newBlock(O), ropeSlowCase = FTLOutput_newBlock(O),
                continuation = FTLOutput_newBlock(O);
    LValue string = SELF(lowString)(l, FTL_CHILD1), start = SELF(lowInt32)(l, FTL_CHILD2), length = DFGEdge_node(FTL_CHILD3) ? SELF(lowInt32)(l, FTL_CHILD3) : NULL;
    FTLOutput_branch(O, isRopeString(l, string, FTL_CHILD1), RARELY(ropeSlowCase), USUALLY(lengthCheckCase));
    Results results = { 0 };

    LBasicBlock lastNext = FTLOutput_appendTo(O, lengthCheckCase, emptyCase);
    LValue impl = fiberOf(l, string), whole = lengthOfResolved(l, impl, FTL_CHILD1), from = pickIndex(l, start, whole), maxSize = FTLOutput_sub(O, whole, from);
    LValue span = length ? FTLOutput_select(O, FTLOutput_lessThan(O, length, maxSize), length, maxSize) : maxSize;
    FTLOutput_branch(O, FTLOutput_lessThanOrEqual(O, span, O->int32Zero), UNSURE(emptyCase), UNSURE(notEmptyCase));

    FTLOutput_appendTo(O, emptyCase, notEmptyCase);
    giveAndJump(l, &results, emptyString(l), continuation);
    FTLOutput_appendTo(O, notEmptyCase, oneCharCase);
    FTLOutput_branch(O, FTLOutput_equal(O, span, O->int32One), UNSURE(oneCharCase), UNSURE(slowCase));
    FTLOutput_appendTo(O, oneCharCase, slowCase);
    singleCharacter(l, &results, impl, from, ValueEmpty, slowCase, continuation);

    FTLOutput_appendTo(O, slowCase, ropeSlowCase);
    giveAndJump(l, &results, CALL(StringSubstr, REALM, string, from, span), continuation);
    FTLOutput_appendTo(O, ropeSlowCase, continuation);
    giveAndJump(l, &results, CALL(StringSubstrGeneric, REALM, string, start, length ? length : NUM(INT32_MAX)), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}

/// The way through the letters of one width: stops at the first one that the operation has to look at.
static void scanForCharacterNeedingConversion(L *l, LBasicBlock top, LBasicBlock body, LBasicBlock next, B3IndexedAbstractHeap *heap, LValue data, LValue length, char first, Results *indices, LBasicBlock slowPath, LBasicBlock continuation)
{
    const FTLValueFromBlock begin = FTLOutput_anchor(O, O->int32Zero);
    FTLOutput_jump(O, top);
    FTLOutput_appendTo(O, top, body);
    LValue index = FTLOutput_phi(O, B3_Int32, 1, &begin);
    FTLOutput_branch(O, FTLOutput_below(O, index, length), UNSURE(body), UNSURE(continuation));
    FTLOutput_appendTo(O, body, next);
    const B3TypedPointer place = FTLOutput_baseIndex(O, heap, data, FTLOutput_zeroExtPtr(O, index), ValueEmpty, 0);
    LValue character = heap == HEAP(characters8) ? FTLOutput_load8ZeroExt32(O, place) : FTLOutput_load16ZeroExt32(O, place);
    LValue isNotAscii = FTLOutput_bitAnd(O, character, NUM(~0x7f)), isOfTheOtherCase = FTLOutput_belowOrEqual(O, FTLOutput_sub(O, character, NUM(first)), NUM('z' - 'a'));
    give(l, indices, index);
    FTLOutput_addIncomingToPhi(index, FTLOutput_anchor(O, FTLOutput_add(O, index, O->int32One)));
    FTLOutput_branch(O, FTLOutput_bitOr(O, isNotAscii, isOfTheOtherCase), UNSURE(slowPath), UNSURE(top));
}
static void changeCase(L *l, DFGNode *node, bool toUpper)
{
    LBasicBlock notRope = FTLOutput_newBlock(O), is8Bit = FTLOutput_newBlock(O), loop8Top = FTLOutput_newBlock(O), loop8Body = FTLOutput_newBlock(O), is16Bit = FTLOutput_newBlock(O), loop16Top = FTLOutput_newBlock(O),
                loop16Body = FTLOutput_newBlock(O), slowPath = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    LValue string = SELF(lowString)(l, FTL_CHILD1);
    Results indices = { 0 }, results = { 0 };
    give(l, &indices, O->int32Zero);
    FTLOutput_branch(O, isRopeString(l, string, FTL_CHILD1), RARELY(slowPath), USUALLY(notRope));

    LBasicBlock lastNext = FTLOutput_appendTo(O, notRope, is8Bit);
    LValue impl = fiberOf(l, string), length = lengthOfResolved(l, impl, FTL_CHILD1), data = dataOfImpl(l, impl);
    give(l, &results, string);
    FTLOutput_branch(O, is16BitImpl(l, impl), UNSURE(is16Bit), UNSURE(is8Bit));
    const char first = toUpper ? 'a' : 'A';
    FTLOutput_appendTo(O, is8Bit, loop8Top);
    scanForCharacterNeedingConversion(l, loop8Top, loop8Body, is16Bit, HEAP(characters8), data, length, first, &indices, slowPath, continuation);
    FTLOutput_appendTo(O, is16Bit, loop16Top);
    scanForCharacterNeedingConversion(l, loop16Top, loop16Body, slowPath, HEAP(characters16), data, length, first, &indices, slowPath, continuation);

    FTLOutput_appendTo(O, slowPath, continuation);
    LValue at = phi(l, B3_Int32, &indices);
    LValue changed = toUpper ? CALL(ToUpperCase, REALM, string, at) : CALL(ToLowerCase, REALM, string, at);
    give(l, &results, changed);
    FTLOutput_jump(O, continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
FTL_NODE(ToUpperCase) { changeCase(l, node, true); }
FTL_NODE(ToLowerCase) { changeCase(l, node, false); }

FTL_NODE(StringTrim)
{
    LValue string = SELF(lowString)(l, FTL_CHILD1);
    if (node->opInfo == StringPrototypeTrimIntrinsic)
        SELF(setJSValue)(l, CALL(StringTrim, REALM, string));
    else if (node->opInfo == StringPrototypeTrimStartIntrinsic)
        SELF(setJSValue)(l, CALL(StringTrimStart, REALM, string));
    else {
        FTL_ASSERT(node->opInfo == StringPrototypeTrimEndIntrinsic);
        SELF(setJSValue)(l, CALL(StringTrimEnd, REALM, string));
    }
}

_Static_assert(StringImpl_flagIs8Bit == is8BitInPointer, "the width of a rope and of its letters is the same bit");
typedef struct FlagsAndLength { LValue flags, length; } FlagsAndLength;
static FlagsAndLength flagsAndLengthOf(L *l, DFGEdge e, LValue child)
{
    const JSString *known = constantText(e);
    if (known)
        return (FlagsAndLength){ NUM(isText8Bit(known) ? StringImpl_flagIs8Bit : 0), NUM((int32_t)lengthOfText(known)) };
    LBasicBlock continuation = FTLOutput_newBlock(O), ropeCase = FTLOutput_newBlock(O), notRopeCase = FTLOutput_newBlock(O);
    Results flags = { 0 }, lengths = { 0 };
    FTLOutput_branch(O, isRopeString(l, child, e), UNSURE(ropeCase), UNSURE(notRopeCase));
    LBasicBlock lastNext = FTLOutput_appendTo(O, ropeCase, notRopeCase);
    give(l, &flags, FTLOutput_load32NonNegativeAt(O, child, HEAP(JSRopeString_flags)));
    giveAndJump(l, &lengths, FTLOutput_load32NonNegativeAt(O, child, HEAP(JSRopeString_length)), continuation);
    FTLOutput_appendTo(O, notRopeCase, continuation);
    LValue impl = fiberOf(l, child);
    give(l, &flags, stateOf(l, impl));
    giveAndJump(l, &lengths, lengthOfImpl(l, impl), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    return (FlagsAndLength){ phi(l, B3_Int32, &flags), phi(l, B3_Int32, &lengths) };
}
/// JavaScriptCore takes speculateAdd here, because its longest text is INT32_MAX. Ours is 2^30 - 1: the sum of two never overflows and has to be compared.
static LValue addLengths(L *l, LValue a, LValue b)
{
    LValue sum = FTLOutput_add(O, a, b), isTooLong = FTLOutput_above(O, sum, NUM(JSString_MaxLength));
    if (isTooLong != O->booleanFalse)
        SELF(blessSpeculationOutOfMemory)(l, FTLOutput_speculate(O, isTooLong), FTL_NO_VALUE, NULL, l->origin);
    return sum;
}
FTL_NODE(MakeRope)
{
    const uint32_t count = DFGEdge_node(FTL_CHILD3) ? 3 : 2;
    LValue kids[3] = { 0 };
    for (uint32_t i = 0; i < count; i++)
        kids[i] = SELF(lowCell)(l, node->children.child[i]);
    LBasicBlock emptyCase = FTLOutput_newBlock(O), slowPath = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    LValue result = allocateRope(l, slowPath);
    FTLOutput_storePtrAt(O, PTRNUM(isRopeInPointer), result, HEAP(JSRopeString_fiber0));

    FlagsAndLength sum = flagsAndLengthOf(l, FTL_CHILD1, kids[0]);
    if (count == 2 && kids[0] == kids[1])
        sum.length = addLengths(l, sum.length, sum.length);
    else {
        for (uint32_t i = 1; i < count; i++) {
            const FlagsAndLength next = flagsAndLengthOf(l, node->children.child[i], kids[i]);
            sum.flags = FTLOutput_bitAnd(O, sum.flags, next.flags);
            sum.length = addLengths(l, sum.length, next.length);
        }
    }
    LValue width = FTLOutput_bitAnd(O, PTRNUM(is8BitInPointer), FTLOutput_zeroExtPtr(O, sum.flags)), upper = FTLOutput_lShr(O, kids[1], NUM(32));
    FTLOutput_storePtrAt(O, FTLOutput_bitOr(O, FTLOutput_bitOr(O, kids[0], PTRNUM(isRopeInPointer)), width), result, HEAP(JSRopeString_fiber0));
    FTLOutput_storePtrAt(O, FTLOutput_bitOr(O, FTLOutput_zeroExtPtr(O, sum.length), FTLOutput_shl(O, kids[1], NUM(32))), result, HEAP(JSRopeString_fiber1));
    FTLOutput_storePtrAt(O, count == 2 ? upper : FTLOutput_bitOr(O, upper, FTLOutput_shl(O, kids[2], NUM(16))), result, HEAP(JSRopeString_fiber2));
    SELF(mutatorFence)(l);
    Results results = { 0 };
    give(l, &results, result);
    FTLOutput_branch(O, FTLOutput_isZero32(O, sum.length), RARELY(emptyCase), USUALLY(continuation));

    LBasicBlock lastNext = FTLOutput_appendTo(O, emptyCase, slowPath);
    giveAndJump(l, &results, emptyString(l), continuation);
    FTLOutput_appendTo(O, slowPath, continuation);
    const FTLLazyArgument realm = FTL_lazyPointer(SELF(globalObject)(l));
    LValue slowResult = count == 2 ? FTL_LAZY_CALL(l, MakeRope2, realm, FTL_lazyValue(kids[0]), FTL_lazyValue(kids[1]))
                                   : FTL_LAZY_CALL(l, MakeRope3, realm, FTL_lazyValue(kids[0]), FTL_lazyValue(kids[1]), FTL_lazyValue(kids[2]));
    giveAndJump(l, &results, slowResult, continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}

/// Node::tryGetString: the letters of a constant, NULL for a rope.
static const StringImpl *tryGetString(DFGEdge e)
{
    const DFGNode *n = DFGEdge_node(e);
    if (n->op == DFG_LazyJSConstant && DFGNode_lazyJSValue(n)->kind == DFG_KnownStringImpl)
        return DFGNode_lazyJSValue(n)->letters;
    const JSString *s = constantText(e);
    const uintptr_t fiber = s ? __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE) : isRopeInPointer;
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)fiber;
}
static bool is8BitLetters(const StringImpl *s) { return s->hashAndFlags & StringImpl_flagIs8Bit; }
static uint16_t letterOf(const StringImpl *s, uint32_t at) { return is8BitLetters(s) ? ((const uint8_t *)s->data)[at] : ((const uint16_t *)s->data)[at]; }
#define CALL_INT32(operation, ...) FTL_VM_CALL(l, B3_Int32, operation, __VA_ARGS__)

FTL_NODE(StringIndexOf)
{
    const StringImpl *known = tryGetString(FTL_CHILD2);
    LValue character = known && known->length == 1 ? NUM(letterOf(known, 0)) : NULL;
    LValue base = SELF(lowString)(l, FTL_CHILD1), search = SELF(lowString)(l, FTL_CHILD2);
    if (DFGEdge_node(FTL_CHILD3)) {
        LValue index = SELF(lowInt32)(l, FTL_CHILD3);
        SELF(setInt32)(l, character ? CALL_INT32(StringIndexOfWithIndexWithOneChar, REALM, base, index, character) : CALL_INT32(StringIndexOfWithIndex, REALM, base, search, index));
        return;
    }
    SELF(setInt32)(l, character ? CALL_INT32(StringIndexOfWithOneChar, REALM, base, character) : CALL_INT32(StringIndexOf, REALM, base, search));
}
FTL_NODE(StringLastIndexOf)
{
    const StringImpl *known = tryGetString(FTL_CHILD2);
    LValue character = known && known->length == 1 ? NUM(letterOf(known, 0)) : NULL;
    LValue base = SELF(lowString)(l, FTL_CHILD1), search = SELF(lowString)(l, FTL_CHILD2);
    if (DFGEdge_node(FTL_CHILD3)) {
        LValue index = SELF(lowInt32)(l, FTL_CHILD3);
        SELF(setInt32)(l, character ? CALL_INT32(StringLastIndexOfWithIndexWithOneChar, REALM, base, index, character) : CALL_INT32(StringLastIndexOfWithIndex, REALM, base, search, index));
        return;
    }
    SELF(setInt32)(l, character ? CALL_INT32(StringLastIndexOfWithOneChar, REALM, base, character) : CALL_INT32(StringLastIndexOf, REALM, base, search));
}

enum { maxConstantSearchLength = 16 };
/// `width` letters of the searched text as one number, the first one lowest.
static uint64_t chunkOf(const uint8_t *search, uint32_t offset, uint32_t width)
{
    uint64_t value = 0;
    for (uint32_t i = 0; i < width; i++)
        value |= (uint64_t)search[offset + i] << (i * 8);
    return value;
}
static LValue chunkMatches(L *l, LValue window, const uint8_t *search, uint32_t offset, uint32_t width)
{
    const B3TypedPointer place = { &HEAP(characters8)->atAnyIndex, FTLOutput_add(O, window, PTRNUM(offset)) };
    const uint64_t chunk = chunkOf(search, offset, width);
    if (width == 8)
        return FTLOutput_equal(O, FTLOutput_load64(O, place), PTRNUM(chunk));
    LValue got = width == 4 ? FTLOutput_load32(O, place) : width == 2 ? FTLOutput_load16ZeroExt32(O, place) : FTLOutput_load8ZeroExt32(O, place);
    return FTLOutput_equal(O, got, NUM((int32_t)(uint32_t)chunk));
}
/// A constant of 1 to 16 narrow letters is compared in place, with loads that overlap when its length is no power of two. A slice is read in its base.
static void startsOrEndsWithConstant(L *l, DFGNode *node, bool isStartsWith, const StringImpl *known)
{
    const uint8_t *search = known->data;
    const uint32_t count = known->length;
    LValue base = SELF(lowString)(l, FTL_CHILD1), argument = SELF(lowString)(l, FTL_CHILD2);
    LBasicBlock notRopeCase = FTLOutput_newBlock(O), lengthOKCase = FTLOutput_newBlock(O), ropeCase = FTLOutput_newBlock(O), ropeLengthOKCase = FTLOutput_newBlock(O), substringCase = FTLOutput_newBlock(O),
                is8BitCase = FTLOutput_newBlock(O), trueCase = FTLOutput_newBlock(O), falseCase = FTLOutput_newBlock(O), slowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results datas = { 0 }, lengths = { 0 }, results = { 0 };
    FTLOutput_branch(O, isRopeString(l, base, FTL_CHILD1), RARELY(ropeCase), USUALLY(notRopeCase));

    LBasicBlock lastNext = FTLOutput_appendTo(O, notRopeCase, lengthOKCase);
    LValue impl = fiberOf(l, base), length = lengthOfImpl(l, impl);
    FTLOutput_branch(O, FTLOutput_below(O, length, NUM((int32_t)count)), UNSURE(falseCase), UNSURE(lengthOKCase));
    FTLOutput_appendTo(O, lengthOKCase, ropeCase);
    give(l, &datas, dataOfImpl(l, impl));
    give(l, &lengths, length);
    FTLOutput_branch(O, is16BitImpl(l, impl), RARELY(slowCase), USUALLY(is8BitCase));

    FTLOutput_appendTo(O, ropeCase, ropeLengthOKCase);
    LValue ropeLength = FTLOutput_load32NonNegativeAt(O, base, HEAP(JSRopeString_length));
    FTLOutput_branch(O, FTLOutput_below(O, ropeLength, NUM((int32_t)count)), UNSURE(falseCase), UNSURE(ropeLengthOKCase));
    FTLOutput_appendTo(O, ropeLengthOKCase, substringCase);
    FTLOutput_branch(O, FTLOutput_testIsZeroPtr(O, FTLOutput_loadPtrAt(O, base, HEAP(JSRopeString_fiber0)), PTRNUM(isSubstringInPointer)), UNSURE(slowCase), UNSURE(substringCase));
    FTLOutput_appendTo(O, substringCase, is8BitCase);
    LValue lengthAndBaseLower = FTLOutput_load64At(O, base, HEAP(JSRopeString_fiber1)), baseUpperAndOffset = FTLOutput_load64At(O, base, HEAP(JSRopeString_fiber2));
    LValue whole = fiberOf(l, FTLOutput_bitOr(O, FTLOutput_lShr(O, lengthAndBaseLower, NUM(32)), FTLOutput_shl(O, FTLOutput_bitAnd(O, baseUpperAndOffset, PTRNUM(0xffff)), NUM(32))));
    give(l, &datas, FTLOutput_add(O, dataOfImpl(l, whole), FTLOutput_lShr(O, baseUpperAndOffset, NUM(16))));
    give(l, &lengths, ropeLength);
    FTLOutput_branch(O, is16BitImpl(l, whole), RARELY(slowCase), USUALLY(is8BitCase));

    FTLOutput_appendTo(O, is8BitCase, trueCase);
    LValue window = phi(l, B3_Int64, &datas), available = phi(l, B3_Int32, &lengths);
    if (!isStartsWith)
        window = FTLOutput_add(O, window, FTLOutput_zeroExtPtr(O, FTLOutput_sub(O, available, NUM((int32_t)count))));
    const uint32_t width = count >= 8 ? 8 : count >= 4 ? 4 : count >= 2 ? 2 : 1;
    LValue matches = chunkMatches(l, window, search, 0, width);
    if (count > width)
        matches = FTLOutput_bitAnd(O, matches, chunkMatches(l, window, search, count - width, width));
    FTLOutput_branch(O, matches, UNSURE(trueCase), UNSURE(falseCase));

    FTLOutput_appendTo(O, trueCase, falseCase);
    giveAndJump(l, &results, O->booleanTrue, continuation);
    FTLOutput_appendTo(O, falseCase, slowCase);
    giveAndJump(l, &results, O->booleanFalse, continuation);
    FTLOutput_appendTo(O, slowCase, continuation);
    giveAndJump(l, &results, isStartsWith ? CALL_INT32(StringStartsWith, REALM, base, argument) : CALL_INT32(StringEndsWith, REALM, base, argument), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    keepAlive(l, base);
    SELF(setBoolean)(l, phi(l, B3_Int32, &results));
}
static void startsOrEndsWith(L *l, DFGNode *node, bool isStartsWith)
{
    const bool hasIndex = DFGEdge_node(FTL_CHILD3);
    const StringImpl *known = hasIndex ? NULL : tryGetString(FTL_CHILD2);
    if (known && known->length && known->length <= maxConstantSearchLength && is8BitLetters(known)) {
        startsOrEndsWithConstant(l, node, isStartsWith, known);
        return;
    }
    LValue base = SELF(lowString)(l, FTL_CHILD1), search = SELF(lowString)(l, FTL_CHILD2);
    if (hasIndex) {
        LValue index = SELF(lowInt32)(l, FTL_CHILD3);
        SELF(setBoolean)(l, isStartsWith ? CALL_INT32(StringStartsWithWithIndex, REALM, base, search, index) : CALL_INT32(StringEndsWithWithEndPosition, REALM, base, search, index));
        return;
    }
    SELF(setBoolean)(l, isStartsWith ? CALL_INT32(StringStartsWith, REALM, base, search) : CALL_INT32(StringEndsWith, REALM, base, search));
}
FTL_NODE(StringStartsWith) { startsOrEndsWith(l, node, true); }
FTL_NODE(StringEndsWith) { startsOrEndsWith(l, node, false); }

FTL_NODE(MakeAtomString)
{
    const uint32_t count = DFGEdge_node(FTL_CHILD3) ? 3 : DFGEdge_node(FTL_CHILD2) ? 2 : 1;
    LValue strings[3] = { 0 };
    const StringImpl *known[3] = { 0 };
    uint32_t variable = 0, variables = 0;
    for (uint32_t i = 0; i < count; i++) {
        strings[i] = SELF(lowCell)(l, node->children.child[i]);
        known[i] = tryGetString(node->children.child[i]);
    }
    if (count == 1) {
        SELF(setJSValue)(l, CALL(MakeAtomString1, REALM, strings[0]));
        return;
    }
    for (uint32_t i = count; i--;) {
        if (!known[i])
            variable = i, variables++;
    }
    if (!variables)
        variable = count - 1;
    ConcatKeyAtomStringCache *cache = NULL;
    if (variables <= 1) {
        const StringImpl *first = known[variable ? 0 : 1], *second = count == 2 ? NULL : known[variable == 2 ? 1 : 2];
        cache = DFGGraph_tryAddConcatKeyAtomStringCache(l->graph, first, second,
            variable == 2 ? ConcatKeyAtomStringCache_Variable2 : variable ? ConcatKeyAtomStringCache_Variable1 : ConcatKeyAtomStringCache_Variable0);
    }
    if (!cache) {
        SELF(setJSValue)(l, count == 2 ? CALL(MakeAtomString2, REALM, strings[0], strings[1]) : CALL(MakeAtomString3, REALM, strings[0], strings[1], strings[2]));
        return;
    }
    LBasicBlock cacheHit0Case = FTLOutput_newBlock(O), cacheCheck1Case = FTLOutput_newBlock(O), cacheHit1Case = FTLOutput_newBlock(O), genericCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    LValue place = FTLOutput_constIntPtr(O, cache);
    FTLOutput_branch(O, FTLOutput_equal(O, strings[variable], FTLOutput_loadPtrAt(O, place, HEAP(ConcatKeyAtomStringCache_quickCache0_key))), UNSURE(cacheHit0Case), UNSURE(cacheCheck1Case));
    LBasicBlock lastNext = FTLOutput_appendTo(O, cacheHit0Case, cacheCheck1Case);
    giveAndJump(l, &results, FTLOutput_loadPtrAt(O, place, HEAP(ConcatKeyAtomStringCache_quickCache0_value)), continuation);
    FTLOutput_appendTo(O, cacheCheck1Case, cacheHit1Case);
    FTLOutput_branch(O, FTLOutput_equal(O, strings[variable], FTLOutput_loadPtrAt(O, place, HEAP(ConcatKeyAtomStringCache_quickCache1_key))), UNSURE(cacheHit1Case), UNSURE(genericCase));
    FTLOutput_appendTo(O, cacheHit1Case, genericCase);
    giveAndJump(l, &results, FTLOutput_loadPtrAt(O, place, HEAP(ConcatKeyAtomStringCache_quickCache1_value)), continuation);
    FTLOutput_appendTo(O, genericCase, continuation);
    giveAndJump(l, &results, count == 2 ? CALL(MakeAtomString2WithCache, REALM, strings[0], strings[1], place) : CALL(MakeAtomString3WithCache, REALM, strings[0], strings[1], strings[2], place), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}

#define KIND(edge) DFGEdge_useKind(edge)
#define CONVERT(node, name, ...) ((node)->op == DFG_ToString ? CALL(ToString##name, __VA_ARGS__) : CALL(CallStringConstructor##name, __VA_ARGS__))

/// WTF::intHash of 32 bits: NumericStrings.c finds the places of its caches with it, where JavaScriptCore has rapidHashMix64 in both places.
static LValue intHash(L *l, LValue key)
{
    key = FTLOutput_add(O, key, FTLOutput_bitNot(O, FTLOutput_shl(O, key, NUM(15))));
    key = FTLOutput_bitXor(O, key, FTLOutput_lShr(O, key, NUM(10)));
    key = FTLOutput_add(O, key, FTLOutput_shl(O, key, NUM(3)));
    key = FTLOutput_bitXor(O, key, FTLOutput_lShr(O, key, NUM(6)));
    key = FTLOutput_add(O, key, FTLOutput_bitNot(O, FTLOutput_shl(O, key, NUM(11))));
    return FTLOutput_bitXor(O, key, FTLOutput_lShr(O, key, NUM(16)));
}
static LValue int32ToStringRadix10(L *l, DFGEdge e)
{
    LBasicBlock smallIntCase = FTLOutput_newBlock(O), intCacheCase = FTLOutput_newBlock(O), intCacheKeyMatchCase = FTLOutput_newBlock(O), slowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    NumericStrings *caches = VM_numericStrings(l->graph->vm);
    Results results = { 0 };
    LValue value = SELF(lowInt32)(l, e);
    FTLOutput_branch(O, FTLOutput_aboveOrEqual(O, value, NUM(NumericStrings_cacheSize)), UNSURE(intCacheCase), UNSURE(smallIntCase));

    LBasicBlock lastNext = FTLOutput_appendTo(O, smallIntCase, intCacheCase);
    LValue small = FTLOutput_loadPtr(O, FTLOutput_baseIndex(O, HEAP(SmallIntCache), FTLOutput_constIntPtr(O, caches->smallIntCache), FTLOutput_zeroExtPtr(O, value), SELF(provenValue)(l, e), offsetof(NumericStrings_StringWithJSString, jsString)));
    give(l, &results, small);
    FTLOutput_branch(O, FTLOutput_isNull(O, small), UNSURE(slowCase), UNSURE(continuation));

    FTLOutput_appendTo(O, intCacheCase, intCacheKeyMatchCase);
    LValue slot = FTLOutput_zeroExtPtr(O, FTLOutput_bitAnd(O, intHash(l, value), NUM(NumericStrings_cacheSize - 1))), cache = FTLOutput_constIntPtr(O, caches->intCache);
    LValue key = FTLOutput_load32(O, FTLOutput_baseIndex(O, HEAP(IntCache), cache, slot, ValueEmpty, offsetof(NumericStrings_IntCacheEntry, key)));
    LValue string = FTLOutput_loadPtr(O, FTLOutput_baseIndex(O, HEAP(IntCache), cache, slot, ValueEmpty, offsetof(NumericStrings_IntCacheEntry, jsString)));
    FTLOutput_branch(O, FTLOutput_equal(O, key, value), UNSURE(intCacheKeyMatchCase), UNSURE(slowCase));
    FTLOutput_appendTo(O, intCacheKeyMatchCase, slowCase);
    give(l, &results, string);
    FTLOutput_branch(O, FTLOutput_isNull(O, string), UNSURE(slowCase), UNSURE(continuation));

    FTLOutput_appendTo(O, slowCase, continuation);
    giveAndJump(l, &results, CALL(Int32ToStringWithValidRadix, REALM, value, NUM(10)), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    return phi(l, B3_Int64, &results);
}
static LValue numberToStringWithValidRadixConstant(L *l, DFGEdge e, int32_t radix)
{
    if (KIND(e) == Int32Use)
        return radix == 10 ? int32ToStringRadix10(l, e) : CALL(Int32ToStringWithValidRadix, REALM, SELF(lowInt32)(l, e), NUM(radix));
    if (KIND(e) == Int52RepUse)
        return CALL(Int52ToStringWithValidRadix, REALM, SELF(lowStrictInt52)(l, e), NUM(radix));
    FTL_ASSERT(KIND(e) == DoubleRepUse);
    return CALL(DoubleToStringWithValidRadix, REALM, SELF(lowDouble)(l, e), NUM(radix));
}
FTL_NODE(NumberToStringWithValidRadixConstant) { SELF(setJSValue)(l, numberToStringWithValidRadixConstant(l, FTL_CHILD1, (int32_t)node->opInfo)); }
FTL_NODE(NumberToStringWithRadix)
{
    const DFGNode *radixNode = DFGEdge_node(FTL_CHILD2);
    if (radixNode->op == DFG_JSConstant && JSValue_isInt32(DFGNode_constant(radixNode)->value)) {
        const int32_t known = JSValue_asInt32(DFGNode_constant(radixNode)->value);
        if (known >= 2 && known <= 36) {
            SELF(setJSValue)(l, numberToStringWithValidRadixConstant(l, FTL_CHILD1, known));
            return;
        }
    }
    if (KIND(FTL_CHILD1) == Int32Use) {
        LValue value = SELF(lowInt32)(l, FTL_CHILD1), radix = SELF(lowInt32)(l, FTL_CHILD2);
        SELF(setJSValue)(l, CALL(Int32ToString, REALM, value, radix));
    } else if (KIND(FTL_CHILD1) == Int52RepUse) {
        LValue value = SELF(lowStrictInt52)(l, FTL_CHILD1), radix = SELF(lowInt32)(l, FTL_CHILD2);
        SELF(setJSValue)(l, CALL(Int52ToString, REALM, value, radix));
    } else {
        FTL_ASSERT(KIND(FTL_CHILD1) == DoubleRepUse);
        LValue value = SELF(lowDouble)(l, FTL_CHILD1), radix = SELF(lowInt32)(l, FTL_CHILD2);
        SELF(setJSValue)(l, CALL(DoubleToString, REALM, value, radix));
    }
}

static LValue wrappedText(L *l, LValue object) { return FTLOutput_loadPtrAt(O, object, B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), JSWrapperObject_WrappedValue)); }
static void toStringOfStringOrOther(L *l, DFGNode *node)
{
    const DFGEdge e = FTL_CHILD1;
    const bool isValueOf = node->op == DFG_StringValueOf;
    LBasicBlock cellCase = FTLOutput_newBlock(O), notCellCase = FTLOutput_newBlock(O), undefinedCase = FTLOutput_newBlock(O), nullCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    LValue value = SELF(lowJSValueManual)(l, e), isCell = SELF(isCell)(l, value, SELF(provenType)(l, e));
    if (isValueOf)
        FTLOutput_branch(O, isCell, USUALLY(cellCase), RARELY(notCellCase));
    else
        FTLOutput_branch(O, isCell, UNSURE(cellCase), UNSURE(notCellCase));

    LBasicBlock lastNext = FTLOutput_appendTo(O, cellCase, notCellCase);
    FTL_TYPE_CHECK(FTL_jsValueValue(value), e, ~SpecCellCheck | SpecString, SELF(isNotString)(l, value, SpecFullTop));
    giveAndJump(l, &results, value, continuation);
    if (isValueOf) {
        FTLOutput_appendTo(O, notCellCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), e, SpecCellCheck | SpecOther, SELF(isNotOther)(l, value, SELF(provenType)(l, e)));
        giveAndJump(l, &results, CALL(StringValueOf, REALM, value), continuation);
    } else {
        FTLOutput_appendTo(O, notCellCase, undefinedCase);
        FTLOutput_branch(O, FTLOutput_equal(O, value, PTRNUM(ValueUndefined)), UNSURE(undefinedCase), UNSURE(nullCase));
        FTLOutput_appendTo(O, undefinedCase, nullCase);
        giveAndJump(l, &results, SELF(weakPointer)(l, (JSCell *)jsUndefinedString(l->graph->vm)), continuation);
        FTLOutput_appendTo(O, nullCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), e, SpecCellCheck | SpecOther, FTLOutput_notEqual(O, value, PTRNUM(ValueNull)));
        giveAndJump(l, &results, SELF(weakPointer)(l, (JSCell *)jsNullString(l->graph->vm)), continuation);
    }
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
/// compileToStringOrCallStringConstructorOrStringValueOf.
static void toString(L *l, DFGNode *node)
{
    const DFGEdge e = FTL_CHILD1;
    const DFGUseKind use = KIND(e);
    if (use == Int32Use || use == Int52RepUse || use == DoubleRepUse) {
        SELF(setJSValue)(l, numberToStringWithValidRadixConstant(l, e, 10));
        return;
    }
    if (use == StringOrOtherUse) {
        toStringOfStringOrOther(l, node);
        return;
    }
    if (use == StringObjectUse) {
        LValue cell = SELF(lowCell)(l, e);
        SELF(speculateStringObjectCell)(l, e, cell);
        SELF(setJSValue)(l, wrappedText(l, cell));
        return;
    }
    LBasicBlock notString = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    if (use == StringOrStringObjectUse) {
        LValue cell = SELF(lowCell)(l, e), type = FTLOutput_load8ZeroExt32At(O, cell, HEAP(JSCell_typeInfoType));
        give(l, &results, cell);
        FTLOutput_branch(O, FTLOutput_equal(O, type, NUM(StringType)), UNSURE(continuation), UNSURE(notString));
        LBasicBlock lastNext = FTLOutput_appendTo(O, notString, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(cell), e, SpecString | SpecStringObject, FTLOutput_notEqual(O, type, NUM(StringObjectType)));
        giveAndJump(l, &results, wrappedText(l, cell), continuation);
        FTLOutput_appendTo(O, continuation, lastNext);
        SELF(setJSValue)(l, phi(l, B3_Int64, &results));
        return;
    }
    FTL_ASSERT(use == CellUse || use == NotCellUse || use == UntypedUse || use == KnownPrimitiveUse);
    LValue value = use == CellUse ? SELF(lowCell)(l, e) : use == NotCellUse ? SELF(lowNotCell)(l, e) : use == UntypedUse ? SELF(lowJSValue)(l, e) : SELF(lowJSValueManual)(l, e);
    LBasicBlock cellCase = FTLOutput_newBlock(O);
    FTLOutput_branch(O, use == CellUse ? O->booleanTrue : use == NotCellUse ? O->booleanFalse : SELF(isCell)(l, value, SELF(provenType)(l, e)), UNSURE(cellCase), UNSURE(notString));
    LBasicBlock lastNext = FTLOutput_appendTo(O, cellCase, notString);
    give(l, &results, value);
    FTLOutput_branch(O, DFGEdge_node(e)->prediction & SpecString ? SELF(isString)(l, value, SELF(provenType)(l, e)) : O->booleanFalse, UNSURE(continuation), UNSURE(notString));

    FTLOutput_appendTo(O, notString, continuation);
    LValue converted;
    if (node->op == DFG_StringValueOf) {
        FTL_ASSERT(use != CellUse);
        converted = CALL(StringValueOf, REALM, value);
    } else
        converted = use == CellUse ? CONVERT(node, OnCell, REALM, value) : CONVERT(node, , REALM, value);
    giveAndJump(l, &results, converted, continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
FTL_NODE(ToString) { toString(l, node); }
FTL_NODE(CallStringConstructor) { toString(l, node); }
FTL_NODE(StringValueOf) { toString(l, node); }

/// Two that are one text are equal. JavaScriptCore compares ASCII letters by a table of its collator behind that, if the realm says canDoASCIIUCADUCETLocaleCompare. Nothing ever sets it here: localeCompare
/// is quickjs-ng's, with an order of its own, so that way could never be taken and is not written.
FTL_NODE(StringLocaleCompare)
{
    LValue left = SELF(lowString)(l, FTL_CHILD1), right = SELF(lowString)(l, FTL_CHILD2);
    LBasicBlock checkLeftRope = FTLOutput_newBlock(O), checkRightRope = FTLOutput_newBlock(O), bothResolved = FTLOutput_newBlock(O), slowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    Results results = { 0 };
    give(l, &results, O->int32Zero);
    FTLOutput_branch(O, FTLOutput_equal(O, left, right), UNSURE(continuation), UNSURE(checkLeftRope));
    LBasicBlock lastNext = FTLOutput_appendTo(O, checkLeftRope, checkRightRope);
    FTLOutput_branch(O, isRopeString(l, left, FTL_CHILD1), RARELY(slowCase), USUALLY(checkRightRope));
    FTLOutput_appendTo(O, checkRightRope, bothResolved);
    FTLOutput_branch(O, isRopeString(l, right, FTL_CHILD2), RARELY(slowCase), USUALLY(bothResolved));
    FTLOutput_appendTo(O, bothResolved, slowCase);
    give(l, &results, O->int32Zero);
    FTLOutput_branch(O, FTLOutput_equal(O, fiberOf(l, left), fiberOf(l, right)), UNSURE(continuation), UNSURE(slowCase));
    FTLOutput_appendTo(O, slowCase, continuation);
    giveAndJump(l, &results, CALL_INT32(StringLocaleCompare, REALM, left, right), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setInt32)(l, phi(l, B3_Int32, &results));
}

FTL_NODE(StringSplit)
{
    LValue base = SELF(lowString)(l, FTL_CHILD1), limit = SELF(lowJSValue)(l, FTL_CHILD3);
    if (KIND(FTL_CHILD2) == RegExpObjectUse) {
        LValue separator = SELF(lowRegExpObject)(l, FTL_CHILD2);
        SELF(setJSValue)(l, CALL(StringSplitRegExp, REALM, base, separator, limit));
        return;
    }
    LValue separator = SELF(lowString)(l, FTL_CHILD2);
    SELF(setJSValue)(l, CALL(StringSplit, REALM, base, separator, limit));
}
FTL_NODE(StringMatch)
{
    const bool isRegExp = KIND(FTL_CHILD2) == RegExpObjectUse;
    LValue base = SELF(lowString)(l, FTL_CHILD1), sought = isRegExp ? SELF(lowRegExpObject)(l, FTL_CHILD2) : SELF(lowString)(l, FTL_CHILD2);
    SELF(setJSValue)(l, isRegExp ? CALL(StringMatchRegExp, REALM, base, sought) : CALL(StringMatch, REALM, base, sought));
}
FTL_NODE(StringSearch)
{
    const bool isRegExp = KIND(FTL_CHILD2) == RegExpObjectUse;
    LValue base = SELF(lowString)(l, FTL_CHILD1), sought = isRegExp ? SELF(lowRegExpObject)(l, FTL_CHILD2) : SELF(lowString)(l, FTL_CHILD2);
    SELF(setJSValue)(l, isRegExp ? CALL(StringSearchRegExp, REALM, base, sought) : CALL(StringSearch, REALM, base, sought));
}

static void stringReplace(L *l, DFGNode *node)
{
    const bool isAll = node->op == DFG_StringReplaceAll;
    if (KIND(FTL_CHILD1) == StringUse && KIND(FTL_CHILD2) == RegExpObjectUse && KIND(FTL_CHILD3) == StringUse) {
        const JSString *known = constantText(FTL_CHILD3);
        LValue string = SELF(lowString)(l, FTL_CHILD1), regExp = SELF(lowRegExpObject)(l, FTL_CHILD2);
        if (known && !lengthOfText(known)) {
            SELF(setJSValue)(l, isAll ? CALL(StringProtoFuncReplaceAllRegExpEmptyStr, REALM, string, regExp) : CALL(StringProtoFuncReplaceRegExpEmptyStr, REALM, string, regExp));
            return;
        }
        LValue replace = SELF(lowString)(l, FTL_CHILD3);
        SELF(setJSValue)(l, isAll ? CALL(StringProtoFuncReplaceAllRegExpString, REALM, string, regExp, replace) : CALL(StringProtoFuncReplaceRegExpString, REALM, string, regExp, replace));
        return;
    }
    LValue search = KIND(FTL_CHILD2) == StringUse ? SELF(lowString)(l, FTL_CHILD2) : SELF(lowJSValue)(l, FTL_CHILD2);
    LValue string = SELF(lowJSValue)(l, FTL_CHILD1), replace = SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setJSValue)(l, isAll ? CALL(StringProtoFuncReplaceAllGeneric, REALM, string, search, replace) : CALL(StringProtoFuncReplaceGeneric, REALM, string, search, replace));
}
FTL_NODE(StringReplace) { stringReplace(l, node); }
FTL_NODE(StringReplaceAll) { stringReplace(l, node); }
FTL_NODE(StringReplaceRegExp) { stringReplace(l, node); }
/// The tables of tryAddStringSearchTable8 have no owner in DFGGraph yet: long constants are sought without one, as in the DFG.
FTL_NODE(StringReplaceString)
{
    LValue string = SELF(lowString)(l, FTL_CHILD1), search = SELF(lowString)(l, FTL_CHILD2);
    if (KIND(FTL_CHILD3) != StringUse) {
        LValue replace = SELF(lowJSValue)(l, FTL_CHILD3);
        SELF(setJSValue)(l, CALL(StringReplaceStringGeneric, REALM, string, search, replace));
        return;
    }
    const StringImpl *replacement = tryGetString(FTL_CHILD3);
    if (replacement && !replacement->length) {
        SELF(setJSValue)(l, CALL(StringReplaceStringEmptyString, REALM, string, search));
        return;
    }
    bool hasDollar = !replacement;
    for (uint32_t i = 0; !hasDollar && i < replacement->length; i++)
        hasDollar = letterOf(replacement, i) == '$';
    LValue replace = SELF(lowString)(l, FTL_CHILD3);
    SELF(setJSValue)(l, hasDollar ? CALL(StringReplaceStringString, REALM, string, search, replace) : CALL(StringReplaceStringStringWithoutSubstitution, REALM, string, search, replace));
}

/// --- regular expressions. The realm is the first child of most of them. Not written, as in the DFG: the ways that ask the bitmap of the first letter (regExpFirstCharacterBitmap has no body yet) and the calls of the expression's own machine code (the compiler of expressions).
#define REGEXP_CELL(node) SELF(frozenPointer)(l, DFGNode_cellOperand(node))
FTL_NODE(RegExpExec)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1);
    if (KIND(FTL_CHILD2) == RegExpObjectUse) {
        LValue base = SELF(lowRegExpObject)(l, FTL_CHILD2);
        if (KIND(FTL_CHILD3) == StringUse) {
            LValue string = SELF(lowString)(l, FTL_CHILD3);
            SELF(setJSValue)(l, CALL(RegExpExecString, realm, base, string));
            return;
        }
        LValue argument = SELF(lowJSValue)(l, FTL_CHILD3);
        SELF(setJSValue)(l, CALL(RegExpExec, realm, base, argument));
        return;
    }
    LValue base = SELF(lowJSValue)(l, FTL_CHILD2), argument = SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setJSValue)(l, CALL(RegExpExecGeneric, realm, base, argument));
}
FTL_NODE(RegExpExecNonGlobalOrSticky)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1), argument = SELF(lowString)(l, FTL_CHILD2);
    SELF(setJSValue)(l, CALL(RegExpExecNonGlobalOrSticky, realm, REGEXP_CELL(node), argument));
}
FTL_NODE(RegExpExecSticky)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1), base = SELF(lowRegExpObject)(l, FTL_CHILD2), argument = SELF(lowString)(l, FTL_CHILD3);
    SELF(setJSValue)(l, CALL(RegExpExecStickyKnownRegExp, realm, REGEXP_CELL(node), base, argument));
}
FTL_NODE(RegExpMatchFastGlobal)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1), argument = SELF(lowString)(l, FTL_CHILD2);
    SELF(setJSValue)(l, CALL(RegExpMatchFastGlobalString, realm, REGEXP_CELL(node), argument));
}
FTL_NODE(RegExpMatchFast)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1), base = SELF(lowRegExpObject)(l, FTL_CHILD2), argument = SELF(lowString)(l, FTL_CHILD3);
    SELF(setJSValue)(l, CALL(RegExpMatchFastString, realm, base, argument));
}
FTL_NODE(RegExpSplitFast)
{
    LValue base = SELF(lowRegExpObject)(l, FTL_CHILD1), argument = SELF(lowString)(l, FTL_CHILD2), limit = SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setJSValue)(l, CALL(RegExpSplitFast, REALM, base, argument, limit));
}
static LValue isLastIndexNotWritable(L *l, LValue regExp) { return FTLOutput_testNonZeroPtr(O, FTLOutput_loadPtrAt(O, regExp, HEAP(RegExpObject_regExpAndFlags)), PTRNUM(RegExpObject_lastIndexIsNotWritableFlag)); }
FTL_NODE(RegExpSearch)
{
    FTL_ASSERT(KIND(FTL_CHILD2) == RegExpObjectUse);
    LValue realm = SELF(lowCell)(l, FTL_CHILD1), base = SELF(lowRegExpObject)(l, FTL_CHILD2);
    SELF(speculate)(l, ExitKind_ExoticObjectMode, FTL_NO_VALUE, NULL, isLastIndexNotWritable(l, base));
    const bool isString = KIND(FTL_CHILD3) == StringUse;
    LValue argument = isString ? SELF(lowString)(l, FTL_CHILD3) : SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setInt32)(l, isString ? CALL_INT32(RegExpSearchString, realm, base, argument) : CALL_INT32(RegExpSearch, realm, base, argument));
}
/// emitRegExpTestMinimumLengthFilter with the size out of the expression: a text that is too short is no match, without a call. An expression that is not compiled yet has the size 0. `lastIndex` has to be a
/// number, else its conversion could be seen.
static LValue testWithMinimumLength(L *l, LValue realm, LValue base, LValue argument, DFGEdge e)
{
    const bool isString = KIND(e) == StringUse || KIND(e) == KnownStringUse;
    LBasicBlock isCellCase = isString ? NULL : FTLOutput_newBlock(O), isStringCase = isString ? NULL : FTLOutput_newBlock(O), ropeCase = FTLOutput_newBlock(O), nonRopeCase = FTLOutput_newBlock(O), checkLength = FTLOutput_newBlock(O),
                checkFlags = FTLOutput_newBlock(O), checkLastIndex = FTLOutput_newBlock(O), falseCase = FTLOutput_newBlock(O), operationCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(O, isString ? ropeCase : isCellCase);
    Results lengths = { 0 }, results = { 0 };
    if (!isString) {
        FTLOutput_branch(O, SELF(isCell)(l, argument, SELF(provenType)(l, e)), USUALLY(isCellCase), RARELY(operationCase));
        FTLOutput_appendTo(O, isCellCase, isStringCase);
        FTLOutput_branch(O, SELF(isString)(l, argument, SELF(provenType)(l, e)), USUALLY(isStringCase), RARELY(operationCase));
        FTLOutput_appendTo(O, isStringCase, ropeCase);
    }
    FTLOutput_branch(O, isRopeString(l, argument, e), RARELY(ropeCase), USUALLY(nonRopeCase));
    FTLOutput_appendTo(O, ropeCase, nonRopeCase);
    giveAndJump(l, &lengths, FTLOutput_load32NonNegativeAt(O, argument, HEAP(JSRopeString_length)), checkLength);
    FTLOutput_appendTo(O, nonRopeCase, checkLength);
    giveAndJump(l, &lengths, lengthOfImpl(l, fiberOf(l, argument)), checkLength);

    FTLOutput_appendTo(O, checkLength, checkFlags);
    LValue regExp = FTLOutput_bitAnd(O, FTLOutput_loadPtrAt(O, base, HEAP(RegExpObject_regExpAndFlags)), PTRNUM(~(int64_t)RegExpObject_flagsMask));
    FTLOutput_branch(O, FTLOutput_below(O, phi(l, B3_Int32, &lengths), FTLOutput_load32At(O, regExp, HEAP(RegExp_minimumSize))), UNSURE(checkFlags), UNSURE(operationCase));
    FTLOutput_appendTo(O, checkFlags, checkLastIndex);
    FTLOutput_branch(O, FTLOutput_testNonZero32(O, FTLOutput_load8ZeroExt32At(O, regExp, HEAP(RegExp_flags)), NUM(YarrFlag_Global | YarrFlag_Sticky)), UNSURE(operationCase), UNSURE(checkLastIndex));
    FTLOutput_appendTo(O, checkLastIndex, falseCase);
    FTLOutput_branch(O, SELF(isNotInt32)(l, FTLOutput_load64At(O, base, HEAP(RegExpObject_lastIndex)), SpecFullTop), RARELY(operationCase), USUALLY(falseCase));

    FTLOutput_appendTo(O, falseCase, operationCase);
    giveAndJump(l, &results, O->int32Zero, continuation);
    FTLOutput_appendTo(O, operationCase, continuation);
    giveAndJump(l, &results, isString ? CALL_INT32(RegExpTestString, realm, base, argument) : CALL_INT32(RegExpTest, realm, base, argument), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    return phi(l, B3_Int32, &results);
}
FTL_NODE(RegExpTest)
{
    LValue realm = SELF(lowCell)(l, FTL_CHILD1);
    if (KIND(FTL_CHILD2) == RegExpObjectUse) {
        LValue base = SELF(lowRegExpObject)(l, FTL_CHILD2), argument = KIND(FTL_CHILD3) == StringUse ? SELF(lowString)(l, FTL_CHILD3) : SELF(lowJSValue)(l, FTL_CHILD3);
        SELF(setBoolean)(l, testWithMinimumLength(l, realm, base, argument, FTL_CHILD3));
        return;
    }
    LValue base = SELF(lowJSValue)(l, FTL_CHILD2), argument = SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setBoolean)(l, CALL_INT32(RegExpTestGeneric, realm, base, argument));
}

FTL_NODE(GetRegExpObjectLastIndex) { SELF(setJSValue)(l, FTLOutput_load64At(O, SELF(lowRegExpObject)(l, FTL_CHILD1), HEAP(RegExpObject_lastIndex))); }
/// opInfo: ignoreLastIndexIsWritable, for an expression that this code has made itself.
FTL_NODE(SetRegExpObjectLastIndex)
{
    if (node->opInfo) {
        LValue value = SELF(lowJSValue)(l, FTL_CHILD2), regExp = SELF(lowCell)(l, FTL_CHILD1);
        FTLOutput_store64At(O, value, regExp, HEAP(RegExpObject_lastIndex));
        return;
    }
    LValue regExp = SELF(lowRegExpObject)(l, FTL_CHILD1), value = SELF(lowJSValue)(l, FTL_CHILD2);
    SELF(speculate)(l, ExitKind_ExoticObjectMode, FTL_NO_VALUE, NULL, isLastIndexNotWritable(l, regExp));
    FTLOutput_store64At(O, value, regExp, HEAP(RegExpObject_lastIndex));
}
/// The flags have 8 bits here.
FTL_NODE(GetRegExpFlag)
{
    LValue regExp = FTLOutput_bitAnd(O, FTLOutput_loadPtrAt(O, SELF(lowRegExpObject)(l, FTL_CHILD1), HEAP(RegExpObject_regExpAndFlags)), PTRNUM(~(int64_t)RegExpObject_flagsMask));
    SELF(setBoolean)(l, FTLOutput_notZero32(O, FTLOutput_bitAnd(O, FTLOutput_load8ZeroExt32At(O, regExp, HEAP(RegExp_flags)), NUM((int32_t)node->opInfo))));
}
/// storeRegExpCachedResult. The fields lie at the same place of every realm, and the cell of a realm is its beginning.
FTL_NODE(RecordRegExpCachedResult)
{
    uint32_t count;
    const DFGEdge *children = DFGGraph_children(l->graph, node, &count);
    FTL_ASSERT(count == 5);
    JSGlobalObject *any = realmFor(l, node);
    LValue realm = SELF(lowCell)(l, children[0]);
    LValue regExp = SELF(lowCell)(l, children[1]), string = SELF(lowCell)(l, children[2]), start = FTLOutput_zeroExt(O, SELF(lowInt32)(l, children[3]), B3_Int64), end = FTLOutput_zeroExt(O, SELF(lowInt32)(l, children[4]), B3_Int64);
    FTL_ASSERT((void *)JSGlobalObject_cell(any) == (void *)any);
    LValue fields = FTLOutput_add(O, realm, PTRNUM((const char *)JSGlobalObject_fields(any) - (const char *)any));
    FTLOutput_storePtrAt(O, regExp, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_lastRegExp));
    FTLOutput_storePtrAt(O, string, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_lastInput));
    FTLOutput_store64At(O, start, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_result_start));
    FTLOutput_store64At(O, end, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_result_end));
    FTLOutput_store32As8At(O, O->int32Zero, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_reified));
    FTLOutput_store32As8At(O, O->int32Zero, fields, HEAP(JSGlobalObject_regExpGlobalData_cachedResult_oneCharacterMatch));
}

FTL_NODE(NewRegExp)
{
    LValue lastIndex = SELF(lowJSValue)(l, FTL_CHILD1);
    LBasicBlock slowCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O), lastNext = FTLOutput_insertNewBlocksBefore(O, slowCase);
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_regExpStructure(realmFor(l, node)));
    LValue object = SELF(allocateObjectOfSize)(l, sizeof(RegExpObject), SELF(weakStructure)(l, structure), O->intPtrZero, slowCase);
    FTLOutput_storePtrAt(O, REGEXP_CELL(node), object, HEAP(RegExpObject_regExpAndFlags));
    FTLOutput_store64At(O, lastIndex, object, HEAP(RegExpObject_lastIndex));
    SELF(mutatorFence)(l);
    Results results = { 0 };
    giveAndJump(l, &results, object, continuation);
    FTLOutput_appendTo(O, slowCase, continuation);
    const FTLLazyArgument realm = FTL_lazyPointer(realmFor(l, node)), regExp = FTL_lazyPointer(JSValue_asCell(DFGNode_cellOperand(node)->value));
    giveAndJump(l, &results, FTL_LAZY_CALL(l, NewRegExpWithLastIndex, realm, regExp, FTL_lazyValue(lastIndex)), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
FTL_NODE(NewRegExpUntyped)
{
    LValue structure = SELF(weakStructure)(l, DFGNode_structure(node));
    if (KIND(FTL_CHILD1) == StringUse && KIND(FTL_CHILD2) == StringUse) {
        LValue pattern = SELF(lowString)(l, FTL_CHILD1), flags = SELF(lowString)(l, FTL_CHILD2);
        SELF(setJSValue)(l, CALL(NewRegExpString, REALM, structure, pattern, flags));
        return;
    }
    LValue pattern = SELF(lowJSValue)(l, FTL_CHILD1), flags = SELF(lowJSValue)(l, FTL_CHILD2);
    SELF(setJSValue)(l, CALL(NewRegExpUntyped, REALM, structure, pattern, flags));
}

/// LazyJSValue::emit: letters that the compiler made become a cell on the thread of the runtime, when the code is installed. The code block holds it, and the place in the code gets its address. The generator may
/// run more than once for a node (B3 copies blocks), so each place has a record of its own.
typedef struct LazyText { DataLabelPtr label; void *place; CodeBlock *codeBlock; StringImpl *letters; JITPlan *plan; } LazyText;
static void makeText(void *data)
{
    const LazyText *t = data;
    StringImpl_ref(t->letters);
    JSString *made = JSString_create(t->codeBlock->vm, t->letters), *atom = jsAtomString(t->codeBlock->globalObject, made), *text = atom ? atom : made;
    CodeBlock_addConstantForCode(t->codeBlock, JSValue_fromCell((JSCell *)text));
    MacroAssembler_repatchPointer(t->place, (uint64_t)(uintptr_t)text);
}
static void linkText(LinkBuffer *link, void *data)
{
    LazyText *t = *(LazyText **)data;
    t->place = LinkBuffer_locationOf(link, t->label);
    JITPlan_addMainThreadFinalizationTask(t->plan, makeText, t);
}
typedef struct LazyTextSite { DFGGraph *graph; StringImpl *letters; } LazyTextSite;
static void generateLazyText(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const LazyTextSite *site = data;
    LazyText *t = Arena_allocate(site->graph->arena, sizeof *t);
    *t = (LazyText){ .label = MacroAssembler_moveWithPatch(jit, 0xd1e7beef, params->reps[0].reg), .codeBlock = site->graph->codeBlock, .letters = site->letters, .plan = &DFGGraph_plan(site->graph)->base };
    MacroAssembler_addLinkTask(jit, linkText, &t, sizeof t);
}
FTL_NODE(LazyJSConstant)
{
    const DFGLazyJSValue *value = DFGNode_lazyJSValue(node);
    if (value->kind == DFG_KnownValue) {
        SELF(setJSValue)(l, PTRNUM(value->value->value));
        return;
    }
    FTL_ASSERT(value->kind == DFG_KnownStringImpl);
    LazyTextSite *site = Arena_allocate(l->ftlState->arena, sizeof *site);
    *site = (LazyTextSite){ l->graph, value->letters };
    B3PatchpointValue *patchpoint = FTLOutput_patchpoint(O, B3_Int64);
    B3StackmapValue_setGenerator(&patchpoint->stackmap, generateLazyText, site);
    patchpoint->effects = (B3Effects){ .writes = B3_HEAP_BOTTOM, .reads = B3_HEAP_BOTTOM };
    SELF(setJSValue)(l, &patchpoint->stackmap.base);
}

/// A text or a symbol is a name already, an int32 or a number that is one stays; everything else is converted.
FTL_NODE(ToPropertyKeyOrNumber)
{
    FTL_ASSERT(KIND(FTL_CHILD1) == UntypedUse);
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1);
    LBasicBlock notNumberCase = FTLOutput_newBlock(O), isCellCase = FTLOutput_newBlock(O), notStringCase = FTLOutput_newBlock(O), slowPathCase = FTLOutput_newBlock(O), continuation = FTLOutput_newBlock(O);
    const SpeculatedType known = SELF(provenType)(l, FTL_CHILD1);
    Results results = { 0 };
    give(l, &results, value);
    FTLOutput_branch(O, SELF(isNumber)(l, value, known), UNSURE(continuation), UNSURE(notNumberCase));
    LBasicBlock lastNext = FTLOutput_appendTo(O, notNumberCase, isCellCase);
    give(l, &results, value);
    FTLOutput_branch(O, SELF(isCell)(l, value, known), UNSURE(isCellCase), UNSURE(slowPathCase));
    FTLOutput_appendTo(O, isCellCase, notStringCase);
    FTLOutput_branch(O, SELF(isString)(l, value, known), UNSURE(continuation), UNSURE(notStringCase));
    FTLOutput_appendTo(O, notStringCase, slowPathCase);
    give(l, &results, value);
    FTLOutput_branch(O, SELF(isSymbol)(l, value, known), UNSURE(continuation), UNSURE(slowPathCase));
    FTLOutput_appendTo(O, slowPathCase, continuation);
    giveAndJump(l, &results, CALL(ToPropertyKeyOrNumber, REALM, value), continuation);
    FTLOutput_appendTo(O, continuation, lastNext);
    SELF(setJSValue)(l, phi(l, B3_Int64, &results));
}
