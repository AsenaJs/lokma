/// Machine code for texts, lists as wholes, Map, Set, Date, promises and regular expressions. Follows dfg/DFGSpeculativeJIT.cpp, DFGSpeculativeJIT64.cpp and DFGSpeculativeJIT.h of JavaScriptCore (two-clause BSD).
#include "dfg_codegen.h"
#include "DFGSpeculativeJITTuple.h"
#include "AssemblyHelpers.h"
#include "layout.h"
#include "operations.h"
#include "thunks.h"
#include "yarr.h"

/// The longest text (runtime/StringImpl.h). No border has it yet; the test on the real heap compares the two.
#ifndef JSString_MaxLength
#define JSString_MaxLength ((UINT32_C(1) << 30) - 1)
#endif

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define M (j->masm)
#define CHILD(i) (node->children.child[i])
#define HAS(e) (DFGEdge_node(e) != NULL)
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define PTR(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define NUM(n) ((EmitArg){ .kind = Arg_Imm, .value = (n) })
#define REALM realmArgument(j, node)
#define OP(name) ((const void *)operation##name)
#define ARGS(...) sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ }
#define FIELD(base, type, field) ((Address){ (base), offsetof(type, field) })
#define DFG_MAYBE(name) DFG_SCOPED name = { .jit = j, .reg = InvalidReg }
#define LETTER(base, index, scale) ((BaseIndex){ (base), (index), (scale), 0, 0 })
/// slowPathCall: the jumps of `list` go to a call behind the function that comes back to here.
#define SLOW(list, operation, result, ...) SELF(addSlowPathGeneratorForCall)(j, &(list), operation, result, ARGS(__VA_ARGS__))

enum { maxSingleCharacterString = 0xff, stringIteratorDoneIndex = -1 };
static const int64_t fiberAddressMask = INT64_C(0xffffffffffff);
JSString *jsEmptyString(VM *vm);

/// LinkableConstant::globalObject as an argument: unlinked code reads it through jitDataRegister.
static EmitArg realmArgument(J *j, const DFGNode *node)
{
    const DFGLinkableConstant c = SELF(globalObjectConstant)(j, node->origin.semantic);
    return c.isUnlinked ? (EmitArg){ .kind = Arg_Addr, .reg = jitDataRegister, .offset = (int32_t)(offsetof(DFGJITData, constants) + c.index * sizeof(void *)) } : PTR(c.pointer);
}
static DFGAbstractValue *valueOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, (DFGNodeFlowProjection){ (uintptr_t)DFGEdge_node(e) }); }
static void add(J *j, JumpList *list, Jump jump) { JumpList_append(M, list, jump); }
static void exitIf(J *j, ExitKind kind, Jump jump) { SELF(speculationCheckJump)(j, kind, InvalidReg, NULL, jump); }
static void moveNumber(J *j, int32_t n, Reg to) { move_ir(M, TrustedImm(n), to); }
static void moveCell(J *j, const void *cell, Reg to) { move_ir(M, TrustedImm((int64_t)(uintptr_t)cell), to); }
static void speculateString(J *j, DFGEdge e, Reg cell) { SELF(speculateCellKind)(j, e, cell, StringUse); }
static const JSString *constantString(J *j, DFGEdge e)
{
    const JSValue v = valueOf(j, e)->value;
    return v != ValueEmpty && JSValue_isCell(v) && ((const JSCell *)(uintptr_t)v)->type == StringType ? (const JSString *)(uintptr_t)v : NULL;
}
static bool canBeRope(J *j, DFGEdge e)
{
    if (!HAS(e))
        return true;
    if (!(valueOf(j, e)->type & SpecString & ~SpecStringResolved))
        return false;
    const JSString *s = constantString(j, e);
    if (s && !(__atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE) & isRopeInPointer))
        return false;
    return DFGEdge_node(e)->op != DFG_LazyJSConstant;
}
/// How long the text is, or -1 for "not known". The thread of the runtime may resolve a constant meanwhile; the length stays.
static int64_t tryGetConstantStringLength(J *j, DFGEdge e)
{
    const DFGNode *node = DFGEdge_node(e);
    if (node->op == DFG_LazyJSConstant && DFGNode_lazyJSValue(node)->kind == DFG_KnownStringImpl)
        return DFGNode_lazyJSValue(node)->letters->length;
    const JSString *s = constantString(j, e);
    if (!s)
        return -1;
    const uintptr_t fiber = __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? ((const JSRopeString *)s)->length : ((const StringImpl *)fiber)->length;
}
static Jump branchIf16Bit(J *j, Reg impl) { return branchTest32_cmi(M, Zero, FIELD(impl, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIs8Bit)); }
/// `impl` holds the letters, which begin at `offset`. A slice is read in its base, any other rope is resolved. Ask for the width of `impl` behind this: the base of a slice can have become an atom of the other width.
static void loadStringCharacters(J *j, DFGNode *node, Reg string, Reg impl, Reg offset, Reg length)
{
    load64_mr(M, FIELD(string, JSString, fiber), impl);
    const Jump isResolved = branchIfNotRopeStringImpl(M, impl);
    JumpList isNotSubstring = { 0 };
    add(j, &isNotSubstring, branchTest64_cri(M, Zero, impl, TrustedImm(isSubstringInPointer)));
    load64_mr(M, FIELD(string, JSRopeString, fiber1Lower), impl);
    and64_ir(M, TrustedImm(fiberAddressMask), impl);
    load64_mr(M, FIELD(impl, JSString, fiber), impl);
    load32_mr(M, FIELD(string, JSRopeString, fiber2Lower), offset);
    load32_mr(M, FIELD(string, JSRopeString, length), length);
    const Jump done = MacroAssembler_jump(M);

    Jump_link(M, isResolved);
    SLOW(isNotSubstring, OP(ResolveRope), impl, REALM, REG(string));
    moveNumber(j, 0, offset);
    load32_mr(M, FIELD(impl, StringImpl, length), length);
    Jump_link(M, done);
}
/// The text of the one letter in `letter`, which gets it. `bigCharacter` are the jumps for letters above maxSingleCharacterString.
static void singleCharacterString(J *j, Reg letter, JumpList bigCharacter)
{
    lshift32_ir(M, TrustedImm(3), letter);
    add64_ir(M, TrustedImm((int64_t)(uintptr_t)VM_singleCharacterStrings(j->vm)), letter);
    load64_mr(M, (Address){ letter, 0 }, letter);
    SLOW(bigCharacter, OP(SingleCharacterString), letter, PTR(j->vm), REG(letter));
}

NODE(ResolveRope)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg from = DFG_reg(base), r = DFG_reg(result);
    load64_mr(M, FIELD(from, JSString, fiber), r);
    JumpList slow = { 0 };
    add(j, &slow, branchIfRopeStringImpl(M, r));
    move_rr(M, from, r);
    SLOW(slow, OP(ResolveRopeString), r, REALM, REG(from));
    SELF(cellResult)(j, r, node);
}
NODE(StringCharCodeAt)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    DFG_OPERAND(index, SpeculateStrictInt32, CHILD(1));
    const Reg text = DFG_reg(string), at = DFG_reg(index);
    DFG_ASSERT(!SELF(needsTypeCheck)(j, CHILD(0), SpecString));
    DFG_GPR_TEMPORARY(scratch);
    const Reg r = DFG_reg(scratch);
    Reg place = at;
    DFG_MAYBE(offset);
    DFG_MAYBE(length);
    if (canBeRope(j, CHILD(0))) {
        offset = DFGRegisterOperand_temporary(j);
        length = DFGRegisterOperand_temporary(j);
        loadStringCharacters(j, node, text, r, DFG_reg(offset), DFG_reg(length));
        exitIf(j, ExitKind_Uncountable, branch32_crr(M, AboveOrEqual, at, DFG_reg(length)));
        add32_rr(M, at, DFG_reg(offset));
        place = DFG_reg(offset);
    } else {
        load64_mr(M, FIELD(text, JSString, fiber), r);
        const int64_t known = tryGetConstantStringLength(j, CHILD(0));
        exitIf(j, ExitKind_Uncountable, known >= 0 ? branch32_cri(M, AboveOrEqual, at, TrustedImm(known)) : branch32_crm(M, AboveOrEqual, at, FIELD(r, StringImpl, length)));
    }
    const Jump is16Bit = branchIf16Bit(j, r);
    load64_mr(M, FIELD(r, StringImpl, data), r);
    load8_xr(M, LETTER(r, place, TimesOne), r);
    const Jump cont8Bit = MacroAssembler_jump(M);
    Jump_link(M, is16Bit);
    load64_mr(M, FIELD(r, StringImpl, data), r);
    load16_xr(M, LETTER(r, place, TimesTwo), r);
    Jump_link(M, cont8Bit);
    SELF(strictInt32Result)(j, r, node);
}
NODE(StringCodePointAt)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    DFG_OPERAND(index, SpeculateStrictInt32, CHILD(1));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const Reg text = DFG_reg(string), at = DFG_reg(index), r = DFG_reg(scratch1), length = DFG_reg(scratch2), second = DFG_reg(scratch3), data = DFG_reg(scratch4);
    Reg place = at;
    DFG_MAYBE(offset);
    if (canBeRope(j, CHILD(0))) {
        offset = DFGRegisterOperand_temporary(j);
        place = DFG_reg(offset);
        loadStringCharacters(j, node, text, r, place, length);
    } else {
        load64_mr(M, FIELD(text, JSString, fiber), r);
        const int64_t known = tryGetConstantStringLength(j, CHILD(0));
        if (known >= 0)
            move_ir(M, TrustedImm(known), length);
        else
            load32_mr(M, FIELD(r, StringImpl, length), length);
    }
    exitIf(j, ExitKind_Uncountable, branch32_crr(M, AboveOrEqual, at, length));
    if (place != at)
        add32_rr(M, at, place);
    load64_mr(M, FIELD(r, StringImpl, data), data);
    const Jump is16Bit = branchIf16Bit(j, r);
    JumpList done = { 0 };
    load8_xr(M, LETTER(data, place, TimesOne), r);
    add(j, &done, MacroAssembler_jump(M));
    Jump_link(M, is16Bit);
    load16_xr(M, LETTER(data, place, TimesTwo), r);
    add32_irr(M, TrustedImm(1), at, second);
    add(j, &done, branch32_crr(M, AboveOrEqual, second, length));
    and32_irr(M, TrustedImm((int32_t)0xfffffc00), r, length);
    add(j, &done, branch32_cri(M, NotEqual, length, TrustedImm(0xd800)));
    load16_xr(M, (BaseIndex){ data, place, TimesTwo, 2, 0 }, second);
    and32_irr(M, TrustedImm((int32_t)0xfffffc00), second, length);
    add(j, &done, branch32_cri(M, NotEqual, length, TrustedImm(0xdc00)));
    lshift32_ir(M, TrustedImm(10), r);
    getEffectiveAddress_xr(M, (BaseIndex){ r, second, TimesOne, -((0xd800 << 10) + 0xdc00 - 0x10000), 0 }, r);
    JumpList_link(M, &done);
    SELF(strictInt32Result)(j, r, node);
}
static void stringAt(J *j, DFGNode *node)
{
    const bool isAt = node->op == DFG_StringAt;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const bool givesUndefined = isAt && DFGArrayMode_isOutOfBounds(mode);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(property, SpeculateStrictInt32, CHILD(1));
    DFG_GPR_TEMPORARY(propertyTemp);
    const Reg text = DFG_reg(base), index = DFG_reg(property), place = DFG_reg(propertyTemp);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    JumpList done = { 0 }, big = { 0 };
    move_rr(M, index, place);
    const int64_t known = tryGetConstantStringLength(j, CHILD(0));
    if (isAt) {
        const Jump isNotNegative = branch32_cri(M, GreaterThanOrEqual, place, TrustedImm(0));
        if (known >= 0)
            add32_ir(M, TrustedImm(known), place);
        else {
            load64_mr(M, FIELD(text, JSString, fiber), r);
            load32_mr(M, FIELD(r, StringImpl, length), r);
            add32_rr(M, r, place);
        }
        Jump_link(M, isNotNegative);
    }
    load64_mr(M, FIELD(text, JSString, fiber), r);
    const Jump outside = known >= 0 ? branch32_cri(M, AboveOrEqual, place, TrustedImm(known)) : branch32_crm(M, AboveOrEqual, place, FIELD(r, StringImpl, length));
    if (isAt && !givesUndefined)
        exitIf(j, ExitKind_OutOfBounds, outside);
    const Jump is16Bit = branchIf16Bit(j, r);
    load64_mr(M, FIELD(r, StringImpl, data), r);
    load8_xr(M, LETTER(r, place, TimesOne), r);
    const Jump cont8Bit = MacroAssembler_jump(M);
    if (!isAt || givesUndefined) {
        Jump_link(M, outside);
        if (isAt)
            move_ir(M, TrustedImm((int64_t)ValueUndefined), r);
        else
            moveCell(j, jsEmptyString(j->vm), r);
        add(j, &done, MacroAssembler_jump(M));
    }
    Jump_link(M, is16Bit);
    load64_mr(M, FIELD(r, StringImpl, data), r);
    load16_xr(M, LETTER(r, place, TimesTwo), r);
    add(j, &big, branch32_cri(M, Above, r, TrustedImm(maxSingleCharacterString)));
    Jump_link(M, cont8Bit);
    singleCharacterString(j, r, big);
    JumpList_link(M, &done);
    if (givesUndefined)
        SELF(jsValueResult)(j, r, node);
    else
        SELF(cellResult)(j, r, node);
}
NODE(StringCharAt) { stringAt(j, node); }
NODE(StringAt) { stringAt(j, node); }
NODE(StringFromCharCode)
{
    const bool isCodePoint = node->op == DFG_StringFromCodePoint;
    if (DFGEdge_useKind(CHILD(0)) == UntypedUse) {
        DFG_OPERAND(value, JSValue, CHILD(0));
        const Reg v = DFG_reg(value);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        SELF(callOperation)(j, isCodePoint ? OP(StringFromCodePointUntyped) : OP(StringFromCharCodeUntyped), DFG_reg(result), ARGS(REALM, REG(v)));
        SELF(jsValueResult)(j, DFG_reg(result), node);
        return;
    }
    DFG_OPERAND(property, SpeculateStrictInt32, CHILD(0));
    const Reg letter = DFG_reg(property);
    DFG_GPR_TEMPORARY(smallStrings);
    DFG_GPR_TEMPORARY(scratch);
    const Reg r = DFG_reg(scratch), table = DFG_reg(smallStrings);
    JumpList slow = { 0 };
    add(j, &slow, branch32_cri(M, Above, letter, TrustedImm(maxSingleCharacterString)));
    moveCell(j, VM_singleCharacterStrings(j->vm), table);
    load64_xr(M, LETTER(table, letter, TimesEight), r);
    add(j, &slow, branchTest32_crr(M, Zero, r, r));
    SLOW(slow, isCodePoint ? OP(StringFromCodePoint) : OP(StringFromCharCode), r, REALM, REG(letter));
    SELF(cellResult)(j, r, node);
}
NODE(StringFromCodePoint) { DFGSpeculativeJIT_compileStringFromCharCode(j, node); }

static bool isInt32Constant(DFGEdge e, int32_t *value)
{
    const DFGNode *node = DFGEdge_node(e);
    if (node->op != DFG_JSConstant || !JSValue_isInt32(DFGNode_constant(node)->value))
        return false;
    *value = JSValue_asInt32(DFGNode_constant(node)->value);
    return true;
}
/// The place that a relative one means: from the end if it is negative, and never outside.
static void emitPopulateSliceIndex(J *j, DFGEdge target, Reg index, Reg length, Reg result)
{
    JumpList done = { 0 };
    int32_t value;
    if (isInt32Constant(target, &value)) {
        if (!value) {
            moveNumber(j, 0, result);
            return;
        }
        if (value > 0) {
            moveNumber(j, value, result);
            add(j, &done, branch32_crr(M, BelowOrEqual, result, length));
            move_rr(M, length, result);
        } else {
            move_rr(M, length, result);
            add(j, &done, branchAdd32_cir(M, PositiveOrZero, TrustedImm(value), result));
            moveNumber(j, 0, result);
        }
        JumpList_link(M, &done);
        return;
    }
    const Jump isPositive = branch32_cri(M, GreaterThanOrEqual, index, TrustedImm(0));
    move_rr(M, length, result);
    add(j, &done, branchAdd32_crr(M, PositiveOrZero, index, result));
    moveNumber(j, 0, result);
    add(j, &done, MacroAssembler_jump(M));
    Jump_link(M, isPositive);
    move_rr(M, index, result);
    add(j, &done, branch32_crr(M, BelowOrEqual, result, length));
    move_rr(M, length, result);
    JumpList_link(M, &done);
}
static void emitPopulateSubstringIndex(J *j, DFGEdge target, Reg index, Reg length, Reg result)
{
    int32_t value;
    if (isInt32Constant(target, &value)) {
        moveNumber(j, value <= 0 ? 0 : value, result);
        if (value > 0)
            moveConditionally32_crrrrr(M, Above, result, length, length, result, result);
        return;
    }
    moveConditionally32_crrrrr(M, GreaterThan, index, length, length, index, result);
    moveConditionally32_criirr(M, LessThan, result, TrustedImm(0), TrustedImm(0), result, result);
}
/// `temp` holds how many letters from `startIndex` on, not 0, and gets their text: one letter at once, more through operationStringSubstr.
static void emitShortSubstring(J *j, DFGNode *node, Reg string, Reg startIndex, Reg temp, Reg temp2)
{
    JumpList slow = { 0 }, big = { 0 };
    add(j, &slow, branch32_cri(M, NotEqual, temp, TrustedImm(1)));
    load64_mr(M, FIELD(string, JSString, fiber), temp2);
    load64_mr(M, FIELD(temp2, StringImpl, data), temp);
    zeroExtend32ToWord_rr(M, startIndex, startIndex);
    const Jump is16Bit = branchIf16Bit(j, temp2);
    load8_xr(M, LETTER(temp, startIndex, TimesOne), temp);
    const Jump cont8Bit = MacroAssembler_jump(M);
    Jump_link(M, is16Bit);
    load16_xr(M, LETTER(temp, startIndex, TimesTwo), temp);
    add(j, &big, branch32_cri(M, Above, temp, TrustedImm(maxSingleCharacterString)));
    Jump_link(M, cont8Bit);
    singleCharacterString(j, temp, big);
    SLOW(slow, OP(StringSubstr), temp, REALM, REG(string), REG(startIndex), REG(temp));
}
NODE(StringSlice)
{
    const bool isSubstring = node->op == DFG_StringSubstring, hasEnd = HAS(CHILD(2));
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    const Reg text = DFG_reg(string);
    speculateString(j, CHILD(0), text);
    DFG_OPERAND(start, SpeculateInt32, CHILD(1));
    const Reg from = DFG_reg(start);
    DFG_MAYBE(end);
    if (hasEnd)
        end = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, CHILD(2), false);
    const Reg to = hasEnd ? DFG_reg(end) : InvalidReg;
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(temp2);
    DFG_GPR_TEMPORARY(startIndex);
    const Reg r = DFG_reg(temp), t = DFG_reg(temp2), first = DFG_reg(startIndex);
    JumpList isRope = { 0 };
    load64_mr(M, FIELD(text, JSString, fiber), r);
    const bool mayBeRope = canBeRope(j, CHILD(0));
    if (mayBeRope)
        add(j, &isRope, branchIfRopeStringImpl(M, r));
    load32_mr(M, FIELD(r, StringImpl, length), t);
    if (isSubstring) {
        emitPopulateSubstringIndex(j, CHILD(1), from, t, first);
        if (hasEnd) {
            emitPopulateSubstringIndex(j, CHILD(2), to, t, r);
            move_rr(M, first, t);
            moveConditionally32_crrrrr(M, Above, first, r, r, first, first);
            moveConditionally32_crrrrr(M, Above, t, r, t, r, r);
        } else
            move_rr(M, t, r);
    } else {
        emitPopulateSliceIndex(j, CHILD(1), from, t, first);
        if (hasEnd)
            emitPopulateSliceIndex(j, CHILD(2), to, t, r);
        else
            move_rr(M, t, r);
    }
    const Jump isNotEmpty = branch32_crr(M, Below, first, r);
    moveCell(j, jsEmptyString(j->vm), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isNotEmpty);
    sub32_rr(M, first, r);
    emitShortSubstring(j, node, text, first, r, t);
    if (mayBeRope) {
        if (hasEnd)
            SLOW(isRope, isSubstring ? OP(StringSubstringWithEnd) : OP(StringSliceWithEnd), r, REALM, REG(text), REG(from), REG(to));
        else
            SLOW(isRope, isSubstring ? OP(StringSubstring) : OP(StringSlice), r, REALM, REG(text), REG(from));
    }
    Jump_link(M, done);
    SELF(cellResult)(j, r, node);
}
NODE(StringSubstring) { DFGSpeculativeJIT_compileStringSlice(j, node); }
NODE(StringSubstr)
{
    const bool hasLength = HAS(CHILD(2));
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    DFG_OPERAND(start, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(temp2);
    DFG_GPR_TEMPORARY(startIndex);
    const Reg text = DFG_reg(string), from = DFG_reg(start);
    DFG_MAYBE(length);
    if (hasLength)
        length = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, CHILD(2), false);
    const Reg count = hasLength ? DFG_reg(length) : InvalidReg;
    const Reg r = DFG_reg(temp), t = DFG_reg(temp2), first = DFG_reg(startIndex);
    speculateString(j, CHILD(0), text);
    JumpList isRope = { 0 };
    load64_mr(M, FIELD(text, JSString, fiber), r);
    const bool mayBeRope = canBeRope(j, CHILD(0));
    if (mayBeRope)
        add(j, &isRope, branchIfRopeStringImpl(M, r));
    load32_mr(M, FIELD(r, StringImpl, length), t);
    emitPopulateSliceIndex(j, CHILD(1), from, t, first);
    sub32_rrr(M, t, first, r);
    if (hasLength) {
        moveConditionally32_crrrrr(M, LessThan, count, r, count, r, r);
        moveConditionally32_criirr(M, LessThan, r, TrustedImm(0), TrustedImm(0), r, r);
    }
    const Jump isNotEmpty = branchTest32_crr(M, NonZero, r, r);
    moveCell(j, jsEmptyString(j->vm), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isNotEmpty);
    emitShortSubstring(j, node, text, first, r, t);
    if (mayBeRope)
        SLOW(isRope, OP(StringSubstrGeneric), r, REALM, REG(text), REG(from), hasLength ? REG(count) : NUM(INT32_MAX));
    Jump_link(M, done);
    SELF(cellResult)(j, r, node);
}
/// Letters below 0x80 that need no change are passed over; the first other one goes to the operation with its place.
static void scanForChange(J *j, bool isWide, char firstLetter, Reg data, Reg index, Reg letter, Reg length, JumpList *slow, JumpList *loopDone)
{
    const Label loop = MacroAssembler_label(M);
    add(j, loopDone, branch32_crr(M, AboveOrEqual, index, length));
    if (isWide)
        load16_xr(M, LETTER(data, index, TimesTwo), letter);
    else
        load8_xr(M, LETTER(data, index, TimesOne), letter);
    add(j, slow, branchTest32_cri(M, NonZero, letter, TrustedImm(~0x7f)));
    sub32_ir(M, TrustedImm(firstLetter), letter);
    add(j, slow, branch32_cri(M, BelowOrEqual, letter, TrustedImm('z' - 'a')));
    add32_ir(M, TrustedImm(1), index);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
}
static void changeCase(J *j, DFGNode *node, char firstLetter, const void *operation)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(data);
    DFG_GPR_TEMPORARY(index);
    DFG_GPR_TEMPORARY(letter);
    DFG_GPR_TEMPORARY(length);
    const Reg text = DFG_reg(string), impl = DFG_reg(temp), at = DFG_reg(index), r = DFG_reg(length);
    JumpList slow = { 0 }, loopDone = { 0 };
    speculateString(j, CHILD(0), text);
    moveNumber(j, 0, at);
    load64_mr(M, FIELD(text, JSString, fiber), impl);
    if (canBeRope(j, CHILD(0)))
        add(j, &slow, branchIfRopeStringImpl(M, impl));
    load32_mr(M, FIELD(impl, StringImpl, length), r);
    load64_mr(M, FIELD(impl, StringImpl, data), DFG_reg(data));
    const Jump is16Bit = branchIf16Bit(j, impl);
    scanForChange(j, false, firstLetter, DFG_reg(data), at, DFG_reg(letter), r, &slow, &loopDone);
    Jump_link(M, is16Bit);
    scanForChange(j, true, firstLetter, DFG_reg(data), at, DFG_reg(letter), r, &slow, &loopDone);
    JumpList_link(M, &slow);
    SELF(callOperationWithSilentSpill)(j, NULL, operation, r, ARGS(REALM, REG(text), REG(at)));
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &loopDone);
    move_rr(M, text, r);
    Jump_link(M, done);
    SELF(cellResult)(j, r, node);
}
NODE(ToUpperCase) { changeCase(j, node, 'a', OP(ToUpperCase)); }
NODE(ToLowerCase) { changeCase(j, node, 'A', OP(ToLowerCase)); }
NODE(StringTrim)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    const Reg text = DFG_reg(string);
    speculateString(j, CHILD(0), text);
    const Intrinsic which = (Intrinsic)node->opInfo;
    DFG_ASSERT(which == StringPrototypeTrimIntrinsic || which == StringPrototypeTrimStartIntrinsic || which == StringPrototypeTrimEndIntrinsic);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, which == StringPrototypeTrimIntrinsic ? OP(StringTrim) : which == StringPrototypeTrimStartIntrinsic ? OP(StringTrimStart) : OP(StringTrimEnd), DFG_reg(result), ARGS(REALM, REG(text)));
    SELF(cellResult)(j, DFG_reg(result), node);
}

/// The allocator of the space for ropes, which the birth in C uses too. Any thread. Body: the texts, who holds the space.
LocalAllocator *JSRopeString_allocator(VM *vm);
/// JSRopeString::offsetOfFlags: the bits in the first fiber stand where StringImpl has its own, so the question for the width is the same for both.
_Static_assert((uint32_t)StringImpl_flagIs8Bit == (uint32_t)is8BitInPointer && offsetof(JSRopeString, fiber1Lower) == offsetof(JSRopeString, length) + 4, "MakeRope counts on it");
static const JSString *constantStringOf(DFGEdge e)
{
    const DFGNode *node = DFGEdge_node(e);
    if (node->op != DFG_JSConstant)
        return NULL;
    const JSValue v = DFGNode_constant(node)->value;
    return JSValue_isCell(v) && ((const JSCell *)(uintptr_t)v)->type == StringType ? (const JSString *)(uintptr_t)v : NULL;
}
/// Length and width of a constant, read once each: another thread may resolve it, and neither changes by that.
static void readConstantString(const JSString *s, int32_t *length, bool *is8Bit)
{
    const uintptr_t fiber = __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE);
    const bool isRope = fiber & isRopeInPointer;
    *length = (int32_t)(isRope ? ((const JSRopeString *)s)->length : ((const StringImpl *)fiber)->length);
    *is8Bit = isRope ? fiber & is8BitInPointer : __atomic_load_n(&((const StringImpl *)fiber)->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIs8Bit;
}
/// JavaScriptCore asks for an overflow, because its longest text has 2^31 - 1 letters. Ours has JSString_MaxLength: two of them overflow nothing, so the sum is compared after each step.
static void tooLong(J *j, Reg length, JumpList *outOfMemory) { add(j, outOfMemory, branch32_cri(M, Above, length, TrustedImm(JSString_MaxLength))); }
NODE(MakeRope)
{
    const uint32_t count = HAS(CHILD(2)) ? 3 : 2;
    DFG_OPERAND(op1, SpeculateCell, CHILD(0));
    DFG_OPERAND(op2, SpeculateCell, CHILD(1));
    DFG_MAYBE(op3);
    if (count == 3)
        op3 = DFGRegisterOperand_begin(j, DFG_SpeculateCell, CHILD(2), false);
    for (uint32_t i = 0; i < count; i++)
        DFG_ASSERT(DFGEdge_useKind(CHILD(i)) == KnownStringUse);
    const Reg pieces[3] = { DFG_reg(op1), DFG_reg(op2), count == 3 ? DFG_reg(op3) : InvalidReg };
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(allocatorTemporary);
    DFG_GPR_TEMPORARY(scratchTemporary);
    DFG_GPR_TEMPORARY(scratch2Temporary);
    const Reg r = DFG_reg(result), length = DFG_reg(allocatorTemporary), scratch = DFG_reg(scratchTemporary), scratch2 = DFG_reg(scratch2Temporary);
    JumpList slow = { 0 }, outOfMemory = { 0 };
    int32_t known;
    bool is8Bit;
    emitAllocateJSCell(M, r, (JITAllocator){ JITAllocator_Constant, JSRopeString_allocator(j->vm) }, length, DFGGraph_stringStructure(j->graph), scratch, &slow, SlowAllocationResult_UndefinedBehavior);
    store64_im(M, TrustedImm(isRopeInPointer), FIELD(r, JSString, fiber));
    if (constantStringOf(CHILD(0))) {
        readConstantString(constantStringOf(CHILD(0)), &known, &is8Bit);
        moveNumber(j, is8Bit ? StringImpl_flagIs8Bit : 0, scratch);
        moveNumber(j, known, length);
    } else {
        const bool mayBeRope = canBeRope(j, CHILD(0));
        Jump isRope = { 0 };
        load64_mr(M, FIELD(pieces[0], JSString, fiber), scratch2);
        if (mayBeRope)
            isRope = branchIfRopeStringImpl(M, scratch2);
        load32_mr(M, FIELD(scratch2, StringImpl, hashAndFlags), scratch);
        load32_mr(M, FIELD(scratch2, StringImpl, length), length);
        if (mayBeRope) {
            const Jump done = MacroAssembler_jump(M);
            Jump_link(M, isRope);
            load32_mr(M, FIELD(pieces[0], JSString, fiber), scratch);
            load32_mr(M, FIELD(pieces[0], JSRopeString, length), length);
            Jump_link(M, done);
        }
    }
    if (count == 2 && DFGEdge_node(CHILD(0)) == DFGEdge_node(CHILD(1))) {
        add32_rr(M, length, length);
        tooLong(j, length, &outOfMemory);
    } else {
        for (uint32_t i = 1; i < count; i++) {
            if (constantStringOf(CHILD(i))) {
                readConstantString(constantStringOf(CHILD(i)), &known, &is8Bit);
                and32_ir(M, TrustedImm(is8Bit ? StringImpl_flagIs8Bit : 0), scratch);
                add32_ir(M, TrustedImm(known), length);
                tooLong(j, length, &outOfMemory);
                continue;
            }
            const bool mayBeRope = canBeRope(j, CHILD(i));
            Jump isRope = { 0 };
            load64_mr(M, FIELD(pieces[i], JSString, fiber), scratch2);
            if (mayBeRope)
                isRope = branchIfRopeStringImpl(M, scratch2);
            add32_mr(M, FIELD(scratch2, StringImpl, length), length);
            load32_mr(M, FIELD(scratch2, StringImpl, hashAndFlags), scratch2);
            and32_rr(M, scratch2, scratch);
            if (mayBeRope) {
                const Jump done = MacroAssembler_jump(M);
                Jump_link(M, isRope);
                and32_mr(M, FIELD(pieces[i], JSString, fiber), scratch);
                load32_mr(M, FIELD(pieces[i], JSRopeString, length), scratch2);
                add32_rr(M, scratch2, length);
                Jump_link(M, done);
            }
            tooLong(j, length, &outOfMemory);
        }
    }
    SELF(speculationCheckOutOfMemory)(j, &outOfMemory);

    and32_ir(M, TrustedImm(StringImpl_flagIs8Bit), scratch);
    or64_rr(M, pieces[0], scratch);
    or64_ir(M, TrustedImm(isRopeInPointer), scratch);
    store64_rm(M, scratch, FIELD(r, JSString, fiber));
    lshift64_rir(M, pieces[1], TrustedImm(32), scratch);
    or64_rr(M, length, scratch);
    store64_rm(M, scratch, FIELD(r, JSRopeString, length));
    urshift64_rir(M, pieces[1], TrustedImm(32), scratch);
    if (count == 3) {
        lshift64_rir(M, pieces[2], TrustedImm(16), scratch2);
        or64_rr(M, scratch2, scratch);
    }
    store64_rm(M, scratch, FIELD(r, JSRopeString, fiber1Upper));
    const Jump isNotEmpty = branchTest32_crr(M, NonZero, length, length);
    moveCell(j, jsEmptyString(j->vm), r);
    Jump_link(M, isNotEmpty);
    mutatorFence(M, j->vm);
    if (count == 3)
        SLOW(slow, OP(MakeRope3), r, REALM, REG(pieces[0]), REG(pieces[1]), REG(pieces[2]));
    else
        SLOW(slow, OP(MakeRope2), r, REALM, REG(pieces[0]), REG(pieces[1]));
    SELF(cellResult)(j, r, node);
}

/// Node::tryGetString: the letters of a constant that is no rope.
static const StringImpl *lettersOf(JSValue v)
{
    if (v == ValueEmpty || !JSValue_isCell(v) || ((const JSCell *)(uintptr_t)v)->type != StringType)
        return NULL;
    const uintptr_t fiber = __atomic_load_n(&((const JSString *)(uintptr_t)v)->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)fiber;
}
static const StringImpl *tryGetString(DFGEdge e)
{
    DFGNode *node = DFGEdge_node(e);
    if (node->op == DFG_LazyJSConstant) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(node);
        return lazy->kind == DFG_KnownStringImpl ? lazy->letters : lazy->kind == DFG_KnownValue ? lettersOf(lazy->value->value) : NULL;
    }
    return node->op == DFG_JSConstant ? lettersOf(DFGNode_constant(node)->value) : NULL;
}
static uint16_t letterAt(const StringImpl *s, uint32_t i) { return s->hashAndFlags & StringImpl_flagIs8Bit ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }

ConcatKeyAtomStringCache *ConcatKeyAtomStringCache_new(CodeBlock *owner, uint8_t mode);
/// Graph::tryAddConcatKeyAtomStringCache. The cache goes with the graph into the code (DFGCommonData.concatKeyAtomStringCaches); without memory there is none.
ConcatKeyAtomStringCache *DFGGraph_tryAddConcatKeyAtomStringCache(DFGGraph *g, const StringImpl *s0, const StringImpl *s1, uint8_t mode);
ConcatKeyAtomStringCache *DFGGraph_tryAddConcatKeyAtomStringCache(DFGGraph *g, const StringImpl *s0, const StringImpl *s1, uint8_t mode)
{
    if ((uint64_t)s0->length + (s1 ? s1->length : 0) > ConcatKeyAtomStringCache_maxStringLengthForCache)
        return NULL;
    ConcatKeyAtomStringCache *cache = ConcatKeyAtomStringCache_new(g->codeBlock, mode);
    if (cache)
        Vector_append(g->arena, &g->concatKeyAtomStringCaches, cache);
    return cache;
}
/// The two keys that were seen first are compared by their cells, without a call.
static void askQuickCache(J *j, Reg variable, Reg cache, int32_t entry, Reg result, JumpList *done)
{
    const Jump isOther = branch64_crm(M, NotEqual, variable, (Address){ cache, entry + (int32_t)offsetof(__typeof__(((ConcatKeyAtomStringCache *)0)->quickCache0), key) });
    load64_mr(M, (Address){ cache, entry + (int32_t)offsetof(__typeof__(((ConcatKeyAtomStringCache *)0)->quickCache0), value) }, result);
    add(j, done, MacroAssembler_jump(M));
    Jump_link(M, isOther);
}
NODE(MakeAtomString)
{
    const uint32_t count = HAS(CHILD(2)) ? 3 : HAS(CHILD(1)) ? 2 : 1;
    DFG_OPERAND(op1, SpeculateCell, CHILD(0));
    DFG_MAYBE(op2);
    DFG_MAYBE(op3);
    if (count > 1)
        op2 = DFGRegisterOperand_begin(j, DFG_SpeculateCell, CHILD(1), false);
    if (count > 2)
        op3 = DFGRegisterOperand_begin(j, DFG_SpeculateCell, CHILD(2), false);
    DFG_GPR_TEMPORARY(cachePointer);
    const Reg pieces[3] = { DFG_reg(op1), count > 1 ? DFG_reg(op2) : InvalidReg, count > 2 ? DFG_reg(op3) : InvalidReg }, known = DFG_reg(cachePointer);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    if (count == 1) {
        SELF(callOperation)(j, OP(MakeAtomString1), r, ARGS(REALM, REG(pieces[0])));
        SELF(cellResult)(j, r, node);
        return;
    }
    const StringImpl *s[3] = { tryGetString(CHILD(0)), tryGetString(CHILD(1)), count > 2 ? tryGetString(CHILD(2)) : NULL };
    ConcatKeyAtomStringCache *cache = NULL;
    uint32_t variable = 0;
    if (count == 2 && (s[0] || s[1])) {
        variable = s[0] ? 1 : 0;
        cache = DFGGraph_tryAddConcatKeyAtomStringCache(j->graph, s[!variable], NULL, variable ? ConcatKeyAtomStringCache_Variable1 : ConcatKeyAtomStringCache_Variable0);
    } else if (count == 3 && !!s[0] + !!s[1] + !!s[2] >= 2) {
        variable = s[0] && s[1] ? 2 : s[0] ? 1 : 0;
        cache = DFGGraph_tryAddConcatKeyAtomStringCache(j->graph, s[variable ? 0 : 1], s[variable == 2 ? 1 : 2], variable == 2 ? ConcatKeyAtomStringCache_Variable2 : variable ? ConcatKeyAtomStringCache_Variable1 : ConcatKeyAtomStringCache_Variable0);
    }
    JumpList done = { 0 };
    if (cache) {
        move_ir(M, TrustedImm((int64_t)(uintptr_t)cache), known);
        askQuickCache(j, pieces[variable], known, offsetof(ConcatKeyAtomStringCache, quickCache0), r, &done);
        askQuickCache(j, pieces[variable], known, offsetof(ConcatKeyAtomStringCache, quickCache1), r, &done);
        if (count == 2)
            SELF(callOperation)(j, OP(MakeAtomString2WithCache), r, ARGS(REALM, REG(pieces[0]), REG(pieces[1]), REG(known)));
        else
            SELF(callOperation)(j, OP(MakeAtomString3WithCache), r, ARGS(REALM, REG(pieces[0]), REG(pieces[1]), REG(pieces[2]), REG(known)));
        JumpList_link(M, &done);
    } else if (count == 2)
        SELF(callOperation)(j, OP(MakeAtomString2), r, ARGS(REALM, REG(pieces[0]), REG(pieces[1])));
    else
        SELF(callOperation)(j, OP(MakeAtomString3), r, ARGS(REALM, REG(pieces[0]), REG(pieces[1]), REG(pieces[2])));
    SELF(cellResult)(j, r, node);
}

/// SmallStrings.undefinedString and nullString.
JSString *jsUndefinedString(VM *vm), *jsNullString(VM *vm);
/// The hash of NumericStrings.c (WTF::intHash of 32 bits), which JavaScriptCore has exchanged for rapidHashMix64 in both places.
static void emitIntHash(J *j, Reg key, Reg temp)
{
    move_rr(M, key, temp), lshift32_ir(M, TrustedImm(15), temp), not32_r(M, temp), add32_rr(M, temp, key);
    move_rr(M, key, temp), urshift32_ir(M, TrustedImm(10), temp), xor32_rr(M, temp, key);
    move_rr(M, key, temp), lshift32_ir(M, TrustedImm(3), temp), add32_rr(M, temp, key);
    move_rr(M, key, temp), urshift32_ir(M, TrustedImm(6), temp), xor32_rr(M, temp, key);
    move_rr(M, key, temp), lshift32_ir(M, TrustedImm(11), temp), not32_r(M, temp), add32_rr(M, temp, key);
    move_rr(M, key, temp), urshift32_ir(M, TrustedImm(16), temp), xor32_rr(M, temp, key);
}
_Static_assert(sizeof(NumericStrings_StringWithJSString) == 16 && sizeof(NumericStrings_IntCacheEntry) == 24, "the places are worked out with it");
static void int32ToStringRadix10(J *j, DFGNode *node)
{
    DFG_OPERAND(value, SpeculateStrictInt32, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch);
    const Reg v = DFG_reg(value), r = DFG_reg(result), t = DFG_reg(scratch);
    NumericStrings *caches = VM_numericStrings(j->vm);
    JumpList slow = { 0 }, done = { 0 };
    const Jump notSmall = branch32_cri(M, AboveOrEqual, v, TrustedImm(NumericStrings_cacheSize));
    move_rr(M, v, r);
    lshift64_ir(M, TrustedImm(4), r);
    add64_ir(M, TrustedImm((int64_t)(uintptr_t)caches->smallIntCache), r);
    load64_mr(M, FIELD(r, NumericStrings_StringWithJSString, jsString), r);
    add(j, &done, branchTest64_crr(M, NonZero, r, r));
    add(j, &slow, MacroAssembler_jump(M));

    Jump_link(M, notSmall);
    zeroExtend32ToWord_rr(M, v, r);
    emitIntHash(j, r, t);
    and32_ir(M, TrustedImm(NumericStrings_cacheSize - 1), r);
    mul32_irr(M, TrustedImm(sizeof(NumericStrings_IntCacheEntry)), r, r);
    add64_ir(M, TrustedImm((int64_t)(uintptr_t)caches->intCache), r);
    add(j, &slow, branch32_cmr(M, NotEqual, FIELD(r, NumericStrings_IntCacheEntry, key), v));
    load64_mr(M, FIELD(r, NumericStrings_IntCacheEntry, jsString), r);
    add(j, &slow, branchTest64_crr(M, Zero, r, r));
    JumpList_link(M, &done);
    SLOW(slow, OP(Int32ToStringWithValidRadix), r, REALM, REG(v), NUM(10));
    SELF(cellResult)(j, r, node);
}
/// compileNumberToStringWithValidRadixConstant and compileNumberToStringWithRadix: `known` is the radix, or 0 for the one of the second child.
static void numberToString(J *j, DFGNode *node, int32_t known)
{
    const DFGUseKind use = DFGEdge_useKind(CHILD(0));
    DFG_ASSERT(use == Int32Use || use == Int52RepUse || use == DoubleRepUse);
    if (use == Int32Use && known == 10) {
        int32ToStringRadix10(j, node);
        return;
    }
    int32_t constant = 0;
    const bool isValid = known || (isInt32Constant(CHILD(1), &constant) && constant >= 2 && constant <= 36);
    DFGRegisterOperand value __attribute__((cleanup(DFGRegisterOperand_end))) = DFGRegisterOperand_begin(j, use == Int32Use ? DFG_SpeculateStrictInt32 : use == Int52RepUse ? DFG_SpeculateStrictInt52 : DFG_SpeculateDouble, CHILD(0), false);
    DFG_MAYBE(radix);
    if (!known)
        radix = DFGRegisterOperand_begin(j, DFG_SpeculateStrictInt32, CHILD(1), false);
    const Reg v = DFG_reg(value);
    const EmitArg by = known ? NUM(known) : REG(DFG_reg(radix));
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    const void *operation = use == Int32Use ? (isValid ? OP(Int32ToStringWithValidRadix) : OP(Int32ToString)) : use == Int52RepUse ? (isValid ? OP(Int52ToStringWithValidRadix) : OP(Int52ToString))
        : isValid ? OP(DoubleToStringWithValidRadix) : OP(DoubleToString);
    SELF(callOperation)(j, operation, r, ARGS(REALM, REG(v), by));
    SELF(cellResult)(j, r, node);
}
NODE(NumberToStringWithValidRadixConstant) { numberToString(j, node, (int32_t)node->opInfo); }
NODE(NumberToStringWithRadix) { numberToString(j, node, 0); }

static const void *toStringOperation(J *j, const DFGNode *node, bool isCell)
{
    if (node->op == DFG_ToString)
        return isCell ? OP(ToStringOnCell) : OP(ToString);
    if (node->op == DFG_CallStringConstructor)
        return isCell ? OP(CallStringConstructorOnCell) : OP(CallStringConstructor);
    DFG_ASSERT(node->op == DFG_StringValueOf && !isCell);
    return OP(StringValueOf);
}
static void toStringOfOther(J *j, DFGNode *node)
{
    DFG_OPERAND_MANUAL(arg, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(arg), r = DFG_reg(result);
    JumpList done = { 0 };
    const Jump notCell = branchIfNotCell(M, v);
    DFG_TYPE_CHECK(v, CHILD(0), ~SpecCellCheck | SpecString, branchIfNotType(M, v, StringType, StringType));
    move_rr(M, v, r);
    add(j, &done, MacroAssembler_jump(M));
    Jump_link(M, notCell);
    if (node->op == DFG_StringValueOf) {
        DFG_TYPE_CHECK(v, CHILD(0), SpecCellCheck | SpecOther, branchIfNotOther(M, v, r));
        JumpList slow = { 0 };
        add(j, &slow, MacroAssembler_jump(M));
        SLOW(slow, OP(StringValueOf), r, REALM, REG(v));
    } else {
        const Jump isUndefined = branch64_cri(M, Equal, v, TrustedImm((int64_t)ValueUndefined)), isNull = branch64_cri(M, Equal, v, TrustedImm((int64_t)ValueNull));
        DFG_TYPE_CHECK(v, CHILD(0), SpecCellCheck | SpecOther, MacroAssembler_jump(M));
        Jump_link(M, isUndefined);
        moveCell(j, jsUndefinedString(j->vm), r);
        add(j, &done, MacroAssembler_jump(M));
        Jump_link(M, isNull);
        moveCell(j, jsNullString(j->vm), r);
    }
    JumpList_link(M, &done);
    SELF(cellResult)(j, r, node);
}
/// ToString, CallStringConstructor and StringValueOf.
static void toString(J *j, DFGNode *node)
{
    const DFGUseKind use = DFGEdge_useKind(CHILD(0));
    if (use == Int32Use || use == Int52RepUse || use == DoubleRepUse) {
        numberToString(j, node, 10);
        return;
    }
    if (use == StringOrOtherUse) {
        toStringOfOther(j, node);
        return;
    }
    if (use == StringObjectUse || use == StringOrStringObjectUse) {
        DFG_OPERAND(op1, SpeculateCell, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        const Reg o = DFG_reg(op1), r = DFG_reg(result);
        Jump isString = { 0 };
        if (use == StringObjectUse)
            SELF(speculateCellKind)(j, CHILD(0), o, StringObjectUse);
        else {
            load8_mr(M, FIELD(o, JSCell, type), r);
            isString = branch32_cri(M, Equal, r, TrustedImm(StringType));
            DFG_TYPE_CHECK(o, CHILD(0), SpecString | SpecStringObject, branch32_cri(M, NotEqual, r, TrustedImm(StringObjectType)));
        }
        load64_mr(M, (Address){ o, offsetof(JSInternalFieldObject, internalFields) }, r);
        if (use == StringOrStringObjectUse) {
            const Jump done = MacroAssembler_jump(M);
            Jump_link(M, isString);
            move_rr(M, o, r);
            Jump_link(M, done);
        }
        SELF(cellResult)(j, r, node);
        return;
    }
    DFG_ASSERT(use == NotCellUse || use == CellUse || use == UntypedUse || use == KnownPrimitiveUse);
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, use == CellUse ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), use != CellUse);
    const Reg v = DFG_reg(op1);
    if (use == NotCellUse)
        DFG_TYPE_CHECK(v, CHILD(0), ~SpecCellCheck, branchIfCell(M, v));
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    JumpList slow = { 0 };
    Jump done = { 0 };
    const bool mayBeString = use != NotCellUse && DFGEdge_node(CHILD(0))->prediction & SpecString;
    if (mayBeString) {
        if (use != CellUse)
            add(j, &slow, branchIfNotCell(M, v));
        add(j, &slow, branchIfNotType(M, v, StringType, StringType));
        move_rr(M, v, r);
        done = MacroAssembler_jump(M);
        JumpList_link(M, &slow);
    }
    SELF(callOperation)(j, toStringOperation(j, node, use == CellUse), r, ARGS(REALM, REG(v)));
    if (mayBeString)
        Jump_link(M, done);
    SELF(cellResult)(j, r, node);
}
NODE(ToString) { toString(j, node); }
NODE(CallStringConstructor) { toString(j, node); }
NODE(StringValueOf) { toString(j, node); }

/// indexOf and lastIndexOf: a constant of one letter goes to an operation that looks for a letter.
static void indexOf(J *j, DFGNode *node, const void *plain, const void *oneChar, const void *withIndex, const void *withIndexOneChar)
{
    const StringImpl *search = tryGetString(CHILD(1));
    const bool isOne = search && search->length == 1, hasIndex = HAS(CHILD(2));
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(argument, SpeculateCell, CHILD(1));
    DFG_MAYBE(index);
    if (hasIndex)
        index = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, CHILD(2), false);
    const Reg text = DFG_reg(base), what = DFG_reg(argument), from = hasIndex ? DFG_reg(index) : InvalidReg;
    speculateString(j, CHILD(0), text);
    speculateString(j, CHILD(1), what);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    if (hasIndex && isOne)
        SELF(callOperation)(j, withIndexOneChar, r, ARGS(REALM, REG(text), REG(from), NUM(letterAt(search, 0))));
    else if (hasIndex)
        SELF(callOperation)(j, withIndex, r, ARGS(REALM, REG(text), REG(what), REG(from)));
    else if (isOne)
        SELF(callOperation)(j, oneChar, r, ARGS(REALM, REG(text), NUM(letterAt(search, 0))));
    else
        SELF(callOperation)(j, plain, r, ARGS(REALM, REG(text), REG(what)));
    SELF(strictInt32Result)(j, r, node);
}
NODE(StringIndexOf) { indexOf(j, node, OP(StringIndexOf), OP(StringIndexOfWithOneChar), OP(StringIndexOfWithIndex), OP(StringIndexOfWithIndexWithOneChar)); }
NODE(StringLastIndexOf) { indexOf(j, node, OP(StringLastIndexOf), OP(StringLastIndexOfWithOneChar), OP(StringLastIndexOfWithIndex), OP(StringLastIndexOfWithIndexWithOneChar)); }
NODE(StringLocaleCompare)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(argument, SpeculateCell, CHILD(1));
    const Reg x = DFG_reg(base), y = DFG_reg(argument);
    speculateString(j, CHILD(0), x);
    speculateString(j, CHILD(1), y);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, OP(StringLocaleCompare), DFG_reg(result), ARGS(REALM, REG(x), REG(y)));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}

/// --- Map, Set, WeakMap, WeakSet
static void speculateKind(J *j, DFGEdge e, Reg cell) { SELF(speculateCellKind)(j, e, cell, DFGEdge_useKind(e)); }
static bool isMapUse(J *j, DFGEdge e)
{
    const DFGUseKind use = DFGEdge_useKind(e);
    DFG_ASSERT(use == MapObjectUse || use == SetObjectUse);
    return use == MapObjectUse;
}
static Address entryOf(Reg storage, uint32_t index) { return (Address){ storage, (int32_t)(offsetof(JSCellButterfly, values) + index * sizeof(JSValue)) }; }
static uint32_t entrySizeOf(bool isMap) { return isMap ? JSMap_EntrySize : JSSet_EntrySize; }
/// AssemblyHelpers::rapidHashMix64: the 128 bits of (key ^ one) * (key ^ other), the upper half xor the lower. JSOrderedHashTable.h has the same.
static void emitRapidHashMix64(J *j, Reg inputAndResult, Reg scratch1, Reg scratch2)
{
    const int64_t one = INT64_C(0x2d358dccaa6c78a5), other = (int64_t)UINT64_C(0x8bb84b93962eacc9);
    DFG_ASSERT(scratch1 != scratch2 && scratch1 != inputAndResult && scratch2 != inputAndResult);
#if defined(__x86_64__) || defined(_M_X64)
    const Reg saves[2] = { scratch1, scratch2 };
    const Reg fixed[2] = { X86_eax, X86_edx };
    Reg kept[2] = { InvalidReg, InvalidReg };
    uint32_t next = 0;
    move_rr(M, inputAndResult, scratchRegister);
    for (uint32_t i = 0; i < 2; i++) {
        if (scratch1 == fixed[i] || scratch2 == fixed[i] || inputAndResult == fixed[i])
            continue;
        while (next < 2 && (saves[next] == X86_eax || saves[next] == X86_edx))
            next++;
        DFG_ASSERT(next < 2);
        kept[i] = saves[next++];
        move_rr(M, fixed[i], kept[i]);
    }
    move_ir(M, TrustedImm(one), X86_eax);
    xor64_rr(M, scratchRegister, X86_eax);
    move_ir(M, TrustedImm(other), X86_edx);
    xor64_rr(M, scratchRegister, X86_edx);
    x86UMulHigh64_rrr(M, X86_edx, X86_eax, X86_edx);
    xor64_rr(M, X86_edx, X86_eax);
    move_rr(M, X86_eax, scratchRegister);
    for (uint32_t i = 0; i < 2; i++) {
        if (kept[i] != InvalidReg)
            move_rr(M, kept[i], fixed[i]);
    }
    zeroExtend32ToWord_rr(M, scratchRegister, inputAndResult);
#else
    move_ir(M, TrustedImm(one), scratch1);
    xor64_rr(M, inputAndResult, scratch1);
    move_ir(M, TrustedImm(other), scratch2);
    xor64_rr(M, inputAndResult, scratch2);
    uMulHigh64_rrr(M, scratch1, scratch2, inputAndResult);
    mul64_rrr(M, scratch1, scratch2, scratch1);
    xor64_rr(M, scratch1, inputAndResult);
    zeroExtend32ToWord_rr(M, inputAndResult, inputAndResult);
#endif
}
/// The hash that the letters keep, else the operation, which makes a rope plain first.
static void hashOfString(J *j, DFGNode *node, Reg string, Reg result)
{
    JumpList slow = { 0 };
    load64_mr(M, FIELD(string, JSString, fiber), result);
    add(j, &slow, branchIfRopeStringImpl(M, result));
    load32_mr(M, FIELD(result, StringImpl, hashAndFlags), result);
    urshift32_ir(M, TrustedImm(StringImpl_flagCount), result);
    add(j, &slow, branchTest32_crr(M, Zero, result, result));
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slow);
    SELF(callOperationWithSilentSpill)(j, NULL, OP(MapHash), result, ARGS(REALM, REG(string)));
    Jump_link(M, done);
}
NODE(MapHash)
{
    const DFGUseKind use = DFGEdge_useKind(CHILD(0));
    if (use == BooleanUse || use == Int32Use || use == SymbolUse || use == ObjectUse) {
        DFG_OPERAND_MANUAL(input, JSValue, CHILD(0));
        const Reg v = DFG_reg(input);
        SELF(speculate)(j, CHILD(0));
        DFG_GPR_REUSE(result, input);
        DFG_GPR_TEMPORARY(temp);
        DFG_GPR_TEMPORARY(temp2);
        const Reg r = DFG_reg(result);
        move_rr(M, v, r);
        emitRapidHashMix64(j, r, DFG_reg(temp), DFG_reg(temp2));
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    if (use == HeapBigIntUse) {
        DFG_OPERAND(input, SpeculateCell, CHILD(0));
        const Reg v = DFG_reg(input);
        speculateKind(j, CHILD(0), v);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        SELF(callOperationWithoutExceptionCheck)(j, OP(MapHashHeapBigInt), DFG_reg(result), ARGS(PTR(j->vm), REG(v)));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    if (use == StringUse) {
        DFG_OPERAND(input, SpeculateCell, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        const Reg v = DFG_reg(input), r = DFG_reg(result);
        speculateString(j, CHILD(0), v);
        hashOfString(j, node, v, r);
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_ASSERT(use == CellUse || use == UntypedUse);
    DFG_SCOPED input = DFGRegisterOperand_begin(j, use == CellUse ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(temp2);
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(input), r = DFG_reg(result), t = DFG_reg(temp), t2 = DFG_reg(temp2);
    JumpList isBig = { 0 };
    const Jump notCell = use == UntypedUse ? branchIfNotCell(M, v) : (Jump){ 0 };
    const Jump isString = branchIfType(M, v, StringType, StringType);
    add(j, &isBig, branchIfType(M, v, HeapBigIntType, HeapBigIntType));
    if (use == UntypedUse)
        Jump_link(M, notCell);
    move_rr(M, v, r);
    emitRapidHashMix64(j, r, t, t2);
    SLOW(isBig, OP(MapHashHeapBigInt), r, PTR(j->vm), REG(v));
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isString);
    hashOfString(j, node, v, r);
    Jump_link(M, done);
    SELF(strictInt32Result)(j, r, node);
}
NODE(NormalizeMapKey)
{
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == UntypedUse);
    DFG_OPERAND(key, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, key);
    DFG_GPR_TEMPORARY(scratch);
    DFG_FPR_TEMPORARY(doubleValue);
    DFG_FPR_TEMPORARY(temp);
    const Reg k = DFG_reg(key), r = DFG_reg(result), t = DFG_reg(scratch), d = DFG_reg(doubleValue);
    JumpList passThrough = { 0 }, done = { 0 }, slow = { 0 };
    const Jump notCell = branchIfNotCell(M, k);
    add(j, &passThrough, branchIfNotType(M, k, HeapBigIntType, HeapBigIntType));
    add(j, &slow, MacroAssembler_jump(M));
    Jump_link(M, notCell);
    add(j, &passThrough, branchIfNotNumber(M, k));
    add(j, &passThrough, branchIfInt32(M, k));
    unboxDouble(M, k, t, d);
    const Jump notNaN = branchIfNotNaN(M, d);
    move_ir(M, TrustedImm((int64_t)JSValue_fromDouble(__builtin_nan(""))), r);
    add(j, &done, MacroAssembler_jump(M));
    Jump_link(M, notNaN);
    branchConvertDoubleToInt32(M, d, t, &passThrough, DFG_reg(temp), false);
    boxInt32(M, t, r);
    add(j, &done, MacroAssembler_jump(M));
    JumpList_link(M, &passThrough);
    move_rr(M, k, r);
    SLOW(slow, OP(NormalizeMapKeyHeapBigInt), r, PTR(j->vm), REG(k));
    JumpList_link(M, &done);
    SELF(jsValueResult)(j, r, node);
}
/// Both are cells, or one of them is none: `differ` when they cannot be the same key, `ask` when only the letters or the digits say it.
static void compareKeys(J *j, DFGUseKind use, Reg entryKey, Reg key, JumpList *differ, JumpList *ask)
{
    if (use == BooleanUse || use == Int32Use || use == SymbolUse || use == ObjectUse)
        return;
    add(j, differ, branchIfNotCell(M, entryKey));
    if (use == StringUse || use == HeapBigIntUse) {
        const uint8_t type = use == StringUse ? StringType : HeapBigIntType;
        add(j, differ, branchIfNotType(M, entryKey, type, type));
        add(j, ask, MacroAssembler_jump(M));
        return;
    }
    DFG_ASSERT(use == CellUse || use == UntypedUse);
    if (use == UntypedUse)
        add(j, differ, branchIfNotCell(M, key));
    const Jump isString = branchIfType(M, entryKey, StringType, StringType);
    add(j, differ, branchIfNotType(M, entryKey, HeapBigIntType, HeapBigIntType));
    add(j, ask, branchIfType(M, key, HeapBigIntType, HeapBigIntType));
    add(j, differ, MacroAssembler_jump(M));
    Jump_link(M, isString);
    add(j, differ, branchIfNotType(M, key, StringType, StringType));
    add(j, ask, MacroAssembler_jump(M));
}
/// The place of the key in the storage, or NULL.
NODE(MapGet)
{
    const bool isMap = isMapUse(j, CHILD(0));
    const DFGUseKind use = DFGEdge_useKind(CHILD(1));
    DFG_OPERAND(map, SpeculateCell, CHILD(0));
    DFG_OPERAND_MANUAL(key, JSValue, CHILD(1));
    DFG_OPERAND(hash, SpeculateInt32, CHILD(2));
    DFG_GPR_TEMPORARY(storage);
    DFG_GPR_TEMPORARY(bucketIndexOrDeletedValue);
    DFG_GPR_TEMPORARY(entryKeySlot);
    DFG_GPR_TEMPORARY(entryKeyIndex);
    DFG_GPR_TEMPORARY(entryKey);
    const Reg m = DFG_reg(map), k = DFG_reg(key), h = DFG_reg(hash), data = DFG_reg(storage), bucket = DFG_reg(bucketIndexOrDeletedValue), slot = DFG_reg(entryKeySlot), at = DFG_reg(entryKeyIndex), found = DFG_reg(entryKey);
    speculateKind(j, CHILD(0), m);
    if (use != UntypedUse)
        SELF(speculate)(j, CHILD(1));
    JumpList notPresent = { 0 }, done = { 0 }, ask = { 0 }, around = { 0 };
    load64_mr(M, FIELD(m, JSOrderedHashTable, storage), data);
    add(j, &notPresent, branchTest64_crr(M, Zero, data, data));
    add64_ir(M, TrustedImm(offsetof(JSCellButterfly, values)), data);
    load32_mr(M, (Address){ data, JSOrderedHashTable_capacityIndex * sizeof(JSValue) }, bucket);
    sub32_ir(M, TrustedImm(1), bucket);
    and32_rr(M, h, bucket);
    add32_ir(M, TrustedImm(JSOrderedHashTable_hashTableStartIndex), bucket);
    load64_xr(M, (BaseIndex){ data, bucket, TimesEight, 0, 0 }, at);
    moveCell(j, VM_orderedHashTableDeletedValue(j->vm), bucket);
    const Label loop = MacroAssembler_label(M);
    add(j, &notPresent, branchIfEmpty(M, at));
    zeroExtend32ToWord_rr(M, at, at);
    lshift64_ir(M, TrustedImm(3), at);
    move_rr(M, data, slot);
    add64_rr(M, at, slot);
    load64_mr(M, (Address){ slot, 0 }, found);
    add(j, &around, branch64_crr(M, Equal, found, bucket));
    add(j, &done, branch64_crr(M, Equal, found, k));
    compareKeys(j, use, found, k, &around, &ask);
    JumpList_link(M, &around);
    load64_mr(M, (Address){ slot, (int32_t)((entrySizeOf(isMap) - 1) * sizeof(JSValue)) }, at);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    if (use != BooleanUse && use != Int32Use && use != SymbolUse && use != ObjectUse) {
        JumpList_link(M, &ask);
        SELF(callOperationWithSilentSpill)(j, NULL, isMap ? OP(MapGet) : OP(SetGet), slot, ARGS(REALM, REG(m), REG(k), REG(h)));
        add(j, &done, MacroAssembler_jump(M));
    }
    JumpList_link(M, &notPresent);
    moveNumber(j, 0, slot);
    JumpList_link(M, &done);
    SELF(storageResult)(j, slot, node);
}
NODE(LoadMapValue)
{
    DFG_OPERAND(keySlot, Storage, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg slot = DFG_reg(keySlot), r = DFG_reg(result);
    const Jump notPresent = branchTest64_crr(M, Zero, slot, slot);
    load64_mr(M, (Address){ slot, sizeof(JSValue) }, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notPresent);
    move_ir(M, TrustedImm((int64_t)ValueUndefined), r);
    Jump_link(M, done);
    SELF(jsValueResult)(j, r, node);
}
NODE(MapOrSetSize)
{
    DFG_OPERAND(table, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(storage);
    DFG_GPR_TEMPORARY(result);
    const Reg t = DFG_reg(table), s = DFG_reg(storage), r = DFG_reg(result);
    (void)isMapUse(j, CHILD(0));
    speculateKind(j, CHILD(0), t);
    load64_mr(M, FIELD(t, JSOrderedHashTable, storage), s);
    moveNumber(j, 0, r);
    const Jump isNull = branchTest64_crr(M, Zero, s, s);
    load32_mr(M, entryOf(s, JSOrderedHashTable_aliveEntryCountIndex), r);
    Jump_link(M, isNull);
    SELF(strictInt32Result)(j, r, node);
}
/// SetAdd, MapSet, WeakSetAdd, WeakMapSet: an operation. `value` has no node for a set. The key of the weak ones is a cell.
static void storeEntry(J *j, DFGNode *node, DFGEdge base, DFGEdge key, DFGEdge value, DFGEdge hash, bool isWeak, const void *operation)
{
    DFG_OPERAND(table, SpeculateCell, base);
    DFG_SCOPED k = DFGRegisterOperand_begin(j, isWeak ? DFG_SpeculateCell : DFG_JSValue, key, false);
    DFG_MAYBE(v);
    if (HAS(value))
        v = DFGRegisterOperand_begin(j, DFG_JSValue, value, false);
    DFG_OPERAND(h, SpeculateInt32, hash);
    const Reg t = DFG_reg(table), kr = DFG_reg(k), vr = HAS(value) ? DFG_reg(v) : InvalidReg, hr = DFG_reg(h);
    speculateKind(j, base, t);
    if (isWeak && DFGEdge_useKind(key) == ObjectUse)
        speculateKind(j, key, kr);
    SELF(flushRegisters)(j);
    if (HAS(value))
        SELF(callOperation)(j, operation, InvalidReg, ARGS(REALM, REG(t), REG(kr), REG(vr), REG(hr)));
    else
        SELF(callOperation)(j, operation, InvalidReg, ARGS(REALM, REG(t), REG(kr), REG(hr)));
    SELF(noResult)(j, node);
}
static DFGEdge varArg(J *j, const DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(j->graph, node, i); }
NODE(SetAdd) { storeEntry(j, node, CHILD(0), CHILD(1), DFG_NO_EDGE, CHILD(2), false, OP(SetAdd)); }
NODE(MapSet) { storeEntry(j, node, varArg(j, node, 0), varArg(j, node, 1), varArg(j, node, 2), varArg(j, node, 3), false, OP(MapSet)); }
NODE(WeakSetAdd) { storeEntry(j, node, CHILD(0), CHILD(1), DFG_NO_EDGE, CHILD(2), true, OP(WeakSetAdd)); }
NODE(WeakMapSet) { storeEntry(j, node, varArg(j, node, 0), varArg(j, node, 1), varArg(j, node, 2), varArg(j, node, 3), true, OP(WeakMapSet)); }
NODE(MapOrSetDelete)
{
    const bool isMap = isMapUse(j, CHILD(0));
    DFG_OPERAND(table, SpeculateCell, CHILD(0));
    DFG_OPERAND(key, JSValue, CHILD(1));
    DFG_OPERAND(hash, SpeculateInt32, CHILD(2));
    const Reg t = DFG_reg(table), k = DFG_reg(key), h = DFG_reg(hash);
    speculateKind(j, CHILD(0), t);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, isMap ? OP(MapDelete) : OP(SetDelete), DFG_reg(result), ARGS(REALM, REG(t), REG(k), REG(h)));
    SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
}
/// The value of the key, or ValueEmpty; for a set the key itself. An empty place and a deleted one have ValueEmpty too.
NODE(WeakMapGet)
{
    const bool isMap = DFGEdge_useKind(CHILD(0)) == WeakMapObjectUse;
    const DFGUseKind use = DFGEdge_useKind(CHILD(1));
    DFG_ASSERT(isMap || DFGEdge_useKind(CHILD(0)) == WeakSetObjectUse);
    DFG_GPR_TEMPORARY(mask);
    DFG_GPR_TEMPORARY(buffer);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(bucket);
    DFG_GPR_TEMPORARY(index);
    const Reg n = DFG_reg(mask), b = DFG_reg(buffer), r = DFG_reg(result), at = DFG_reg(bucket), i = DFG_reg(index);
    {
        DFG_OPERAND(hash, SpeculateInt32, CHILD(2));
        move_rr(M, DFG_reg(hash), i);
    }
    {
        DFG_OPERAND(weakMap, SpeculateCell, CHILD(0));
        const Reg m = DFG_reg(weakMap);
        speculateKind(j, CHILD(0), m);
        load32_mr(M, FIELD(m, WeakMapImpl, capacity), n);
        load64_mr(M, FIELD(m, WeakMapImpl, buffer), b);
    }
    DFG_OPERAND(key, SpeculateCell, CHILD(1));
    const Reg k = DFG_reg(key);
    if (use == ObjectUse || use == SymbolUse)
        speculateKind(j, CHILD(1), k);
    sub32_ir(M, TrustedImm(1), n);
    const Label loop = MacroAssembler_label(M);
    and32_rr(M, n, i);
    zeroExtend32ToWord_rr(M, i, at);
    lshift64_ir(M, TrustedImm(isMap ? 4 : 3), at);
    add64_rr(M, b, at);
    load64_mr(M, (Address){ at, 0 }, r);
    const Jump found = branch64_crr(M, Equal, r, k), notPresent = branchTest64_crr(M, Zero, r, r);
    add32_ir(M, TrustedImm(1), i);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    Jump_link(M, notPresent);
    Jump_link(M, found);
    if (isMap)
        load64_mr(M, FIELD(at, WeakMapBucket, value), r);
    SELF(jsValueResult)(j, r, node);
}
_Static_assert(sizeof(WeakMapBucket) == 16 && sizeof(WeakSetBucket) == 8, "the places are worked out with it");
NODE(ExtractValueFromWeakMapGet)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    move_rr(M, DFG_reg(value), r);
    const Jump done = branchTest64_crr(M, NonZero, r, r);
    move_ir(M, TrustedImm((int64_t)ValueUndefined), r);
    Jump_link(M, done);
    SELF(jsValueResult)(j, r, node);
}

/// --- lists and numbers that nobody else has: Array.isArray, parseInt, the key of a store
NODE(ArrayIsArray)
{
    _Static_assert(DerivedArrayType == ArrayType + 1 && ProxyObjectType > DerivedArrayType, "one comparison covers the two kinds of lists");
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(value), r = DFG_reg(result);
    JumpList isProxy = { 0 };
    const Jump notCell = branchIfNotCell(M, v);
    load8_mr(M, FIELD(v, JSCell, type), r);
    sub32_ir(M, TrustedImm(ArrayType), r);
    const Jump isArray = branch32_cri(M, BelowOrEqual, r, TrustedImm(DerivedArrayType - ArrayType));
    add(j, &isProxy, branch32_cri(M, Equal, r, TrustedImm(ProxyObjectType - ArrayType)));
    Jump_link(M, notCell);
    moveNumber(j, 0, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isArray);
    moveNumber(j, 1, r);
    SLOW(isProxy, OP(ArrayIsArray), r, REALM, REG(v));
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(ParseInt)
{
    const DFGUseKind use = DFGEdge_useKind(CHILD(0));
    const bool hasRadix = HAS(CHILD(1));
    DFG_ASSERT(use == UntypedUse || use == StringUse || use == DoubleRepUse || (use == Int32Use && hasRadix));
    DFG_MAYBE(radix);
    if (hasRadix)
        radix = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, CHILD(1), false);
    DFGRegisterOperand value __attribute__((cleanup(DFGRegisterOperand_end))) = DFGRegisterOperand_begin(j, use == StringUse ? DFG_SpeculateCell : use == Int32Use ? DFG_SpeculateInt32 : use == DoubleRepUse ? DFG_SpeculateDouble : DFG_JSValue, CHILD(0), false);
    const Reg n = hasRadix ? DFG_reg(radix) : InvalidReg, v = DFG_reg(value);
    if (use == StringUse)
        speculateString(j, CHILD(0), v);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    if (hasRadix)
        SELF(callOperation)(j, use == UntypedUse ? OP(ParseIntGeneric) : use == StringUse ? OP(ParseIntString) : use == Int32Use ? OP(ParseIntInt32) : OP(ParseIntDouble), r, ARGS(REALM, REG(v), REG(n)));
    else
        SELF(callOperation)(j, use == UntypedUse ? OP(ParseIntGenericNoRadix) : use == StringUse ? OP(ParseIntStringNoRadix) : OP(ParseIntDoubleNoRadix), r, ARGS(REALM, REG(v)));
    SELF(jsValueResult)(j, r, node);
}
NODE(ToPropertyKeyOrNumber)
{
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, argument);
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    JumpList isKey = { 0 }, slow = { 0 };
    DFGRegisterOperand_use(&argument);
    add(j, &isKey, branchIfNumber(M, v));
    add(j, &slow, branchIfNotCell(M, v));
    add(j, &isKey, branchIfType(M, v, SymbolType, SymbolType));
    add(j, &slow, branchIfNotType(M, v, StringType, StringType));
    JumpList_link(M, &isKey);
    move_rr(M, v, r);
    SLOW(slow, OP(ToPropertyKeyOrNumber), r, REALM, REG(v));
    SELF(jsValueResultUsed)(j, r, node);
}

/// --- lists as a whole
enum { arrayIndexOfVectorizedThreshold = 32, baseContiguousVectorLen = 3, baseContiguousVectorLenEmpty = 5, sizeStep = 16 };
static const CellAttributes cellKind = { DoesNotNeedDestruction, HeapCell_JSCell }, auxiliaryKind = { DoesNotNeedDestruction, HeapCell_Auxiliary };
static const int32_t publicLengthOffset = -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, publicLength), vectorLengthOffset = -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, vectorLength);
Structure *VM_cellButterflyOnlyAtomStringsStructure(VM *vm), *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingMode);
static JSGlobalObject *realmOf(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static void populateSliceIndex(J *j, DFGEdge target, Reg length, Reg result)
{
    int32_t value;
    if (isInt32Constant(target, &value)) {
        emitPopulateSliceIndex(j, target, InvalidReg, length, result);
        return;
    }
    DFG_OPERAND(index, SpeculateInt32, target);
    emitPopulateSliceIndex(j, target, DFG_reg(index), length, result);
}
/// An operation that gives NULL for lists that are not simple any more: then the code leaves.
static void listOrExit(J *j, DFGNode *node, const void *operation, Reg list, Reg with)
{
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperation)(j, operation, r, ARGS(REALM, REG(list), REG(with)));
    exitIf(j, ExitKind_ExoticObjectMode, branchTest64_crr(M, Zero, r, r));
    SELF(cellResult)(j, r, node);
}
NODE(ArrayConcatArray)
{
    DFG_OPERAND(first, SpeculateCell, CHILD(0));
    DFG_OPERAND(second, SpeculateCell, CHILD(1));
    const Reg x = DFG_reg(first), y = DFG_reg(second);
    listOrExit(j, node, OP(ArrayConcatArray), x, y);
}
NODE(ArrayConcatAppendOne)
{
    DFG_OPERAND(first, SpeculateCell, CHILD(0));
    DFG_OPERAND(second, JSValue, CHILD(1));
    const Reg x = DFG_reg(first), y = DFG_reg(second);
    listOrExit(j, node, OP(ArrayConcatAppendOne), x, y);
}
NODE(ArrayJoin)
{
    const DFGEdge separatorEdge = varArg(j, node, 1);
    const bool isString = DFGEdge_useKind(separatorEdge) == StringUse;
    DFG_OPERAND(array, SpeculateCell, varArg(j, node, 0));
    DFG_SCOPED separator = DFGRegisterOperand_begin(j, isString ? DFG_SpeculateCell : DFG_JSValue, separatorEdge, false);
    const Reg a = DFG_reg(array), s = DFG_reg(separator);
    if (isString)
        speculateString(j, separatorEdge, s);
    listOrExit(j, node, isString ? OP(ArrayJoin) : OP(ArrayJoinGeneric), a, s);
}
NODE(ArraySplice)
{
    const uint32_t refCount = node->refCount - !!(node->flags & NodeMustGenerate), insertionCount = node->children.list.count - 3;
    const void *operation = refCount ? OP(ArraySplice) : OP(ArraySpliceIgnoreResult);
    DFG_OPERAND(base, SpeculateCell, varArg(j, node, 0));
    DFG_OPERAND(start, SpeculateInt32, varArg(j, node, 1));
    DFG_OPERAND(deleteCount, SpeculateInt32, varArg(j, node, 2));
    DFG_GPR_TEMPORARY(buffer);
    const Reg a = DFG_reg(base), from = DFG_reg(start), n = DFG_reg(deleteCount), items = DFG_reg(buffer);
    SELF(speculateCellKind)(j, varArg(j, node, 0), a, ArrayUse);
    moveCell(j, insertionCount ? VM_scratchBufferForSize(j->vm, insertionCount * sizeof(EncodedJSValue))->values : NULL, items);
    for (uint32_t i = 0; i < insertionCount; i++) {
        DFG_OPERAND(item, JSValue, varArg(j, node, i + 3));
        store64_rm(M, DFG_reg(item), (Address){ items, (int32_t)(i * sizeof(EncodedJSValue)) });
    }
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, operation, DFG_reg(result), ARGS(REALM, REG(a), REG(from), REG(n), REG(items), NUM(insertionCount)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}

/// `index` is the place where the search ended: the length if nothing was found. It becomes the answer.
static void searchEnds(J *j, bool isIncludes, Reg index, Reg length, Jump notFound, JumpList *found)
{
    Jump_link(M, notFound);
    if (!isIncludes)
        moveNumber(j, -1, index);
    JumpList_link(M, found);
    if (isIncludes)
        compare32_crrr(M, NotEqual, index, length, index);
}
static void searchResult(J *j, DFGNode *node, bool isIncludes, Reg r)
{
    if (isIncludes)
        SELF(unblessedBooleanResult)(j, r, node);
    else
        SELF(strictInt32Result)(j, r, node);
}
/// Numbers: a loop for short lists, an operation from arrayIndexOfVectorizedThreshold on. `temp` is InvalidReg for whole numbers.
static void searchNumber(J *j, DFGNode *node, bool isIncludes, Reg storage, Reg index, Reg length, Reg sought, Reg scratch, Reg temp, const void *operation)
{
    JumpList isLong = { 0 }, found = { 0 };
    zeroExtend32ToWord_rr(M, length, length);
    zeroExtend32ToWord_rr(M, index, index);
    sub32_rrr(M, length, index, scratch);
    add(j, &isLong, branch32_cri(M, AboveOrEqual, scratch, TrustedImm(arrayIndexOfVectorizedThreshold)));
    const Label loop = MacroAssembler_label(M);
    const Jump notFound = branch32_crr(M, Equal, index, length);
    if (temp == InvalidReg)
        add(j, &found, branch64_cxr(M, Equal, LETTER(storage, index, TimesEight), sought));
    else {
        loadDouble_xf(M, LETTER(storage, index, TimesEight), temp);
        add(j, &found, branchDouble_cff(M, DoubleEqualAndOrdered, temp, sought));
    }
    add32_ir(M, TrustedImm(1), index);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    searchEnds(j, isIncludes, index, length, notFound, &found);
    SLOW(isLong, operation, index, REG(storage), REG(sought), REG(index));
    searchResult(j, node, isIncludes, index);
}
/// The base is a literal that nobody has written to, whose texts may all be names.
static bool isCopyOnWriteArrayWithContiguous(J *j, DFGNode *node)
{
    const DFGStructureAbstractValue *structures = &valueOf(j, varArg(j, node, 0))->structure;
    if (!DFGStructureAbstractValue_isFinite(structures))
        return false;
    const Structure *only = DFGStructureAbstractValue_onlyStructure(structures);
    return only && only == JSGlobalObject_originalArrayStructureForIndexingType(realmOf(j, node), IsArray | ContiguousShape | CopyOnWrite);
}
static void searchString(J *j, DFGNode *node, bool isIncludes, Reg storage, Reg index, Reg length)
{
    const DFGEdge edge = varArg(j, node, 1);
    DFG_OPERAND(searchElement, SpeculateCell, edge);
    const Reg sought = DFG_reg(searchElement);
    speculateString(j, edge, sought);
    zeroExtend32ToWord_rr(M, length, length);
    zeroExtend32ToWord_rr(M, index, index);
    DFG_GPR_TEMPORARY(tempLengthForCompare);
    DFG_GPR_TEMPORARY(tempLeft);
    DFG_GPR_TEMPORARY(tempRight);
    DFG_GPR_TEMPORARY(tempLeftChar);
    DFG_GPR_TEMPORARY(tempRightChar);
    const Reg n = DFG_reg(tempLengthForCompare), left = DFG_reg(tempLeft), right = DFG_reg(tempRight), leftChar = DFG_reg(tempLeftChar), rightChar = DFG_reg(tempRightChar);
    const void *operation = isIncludes ? OP(ArrayIncludesString) : OP(ArrayIndexOfString);
    const StringImpl *constant = tryGetString(edge);
    if (constant && !(constant->hashAndFlags & StringImpl_flagIsAtom))
        constant = NULL;
    const bool isKnownAtom = constant || !SELF(needsTypeCheck)(j, edge, SpecStringIdent | ~SpecString);
    JumpList slow = { 0 };
    if (constant)
        moveCell(j, constant, right);
    else {
        load64_mr(M, FIELD(sought, JSString, fiber), right);
        if (!isKnownAtom && canBeRope(j, edge))
            add(j, &slow, branchIfRopeStringImpl(M, right));
    }
    Jump skipGeneric = { 0 };
    const bool isLiteral = isCopyOnWriteArrayWithContiguous(j, node);
    if (isLiteral) {
        if (!isIncludes)
            operation = OP(CopyOnWriteArrayIndexOfString);
        const Structure *onlyAtoms = DFGGraph_registerStructure(j->graph, VM_cellButterflyOnlyAtomStringsStructure(j->vm));
        const Jump notAtoms = branch32_cmi(M, NotEqual, (Address){ storage, (int32_t)offsetof(JSCell, structureID) - (int32_t)offsetof(JSCellButterfly, values) }, TrustedImm((int32_t)StructureID_encode(onlyAtoms)));
        if (!isKnownAtom)
            add(j, &slow, branchTest32_cmi(M, Zero, FIELD(right, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIsAtom)));
        JumpList found = { 0 };
        const Label loop = MacroAssembler_label(M);
        const Jump notFound = branch32_crr(M, Equal, index, length);
        load64_xr(M, LETTER(storage, index, TimesEight), left);
        load64_mr(M, FIELD(left, JSString, fiber), left);
        add(j, &found, branch64_crr(M, Equal, left, right));
        add32_ir(M, TrustedImm(1), index);
        Jump_linkTo(M, MacroAssembler_jump(M), loop);
        searchEnds(j, isIncludes, index, length, notFound, &found);
        skipGeneric = MacroAssembler_jump(M);
        Jump_link(M, notAtoms);
    }
    if (constant) {
        if (!(constant->hashAndFlags & StringImpl_flagIs8Bit))
            add(j, &slow, MacroAssembler_jump(M));
    } else
        add(j, &slow, branchTest32_cmi(M, Zero, FIELD(right, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIs8Bit)));
    JumpList same = { 0 }, other = { 0 };
    const Label loop = MacroAssembler_label(M);
    const Jump notFound = branch32_crr(M, Equal, index, length);
    load64_xr(M, LETTER(storage, index, TimesEight), left);
    add(j, &other, branchIfEmpty(M, left));
    add(j, &other, branchIfNotCell(M, left));
    add(j, &other, branchIfNotType(M, left, StringType, StringType));
    load64_mr(M, FIELD(left, JSString, fiber), leftChar);
    if (!constant)
        load64_mr(M, FIELD(sought, JSString, fiber), right);
    const Jump notRope = branchIfNotRopeStringImpl(M, leftChar);
    load32_mr(M, FIELD(left, JSRopeString, length), n);
    add(j, &other, constant ? branch32_cri(M, NotEqual, n, TrustedImm(constant->length)) : branch32_cmr(M, NotEqual, FIELD(right, StringImpl, length), n));
    add(j, &slow, MacroAssembler_jump(M));
    Jump_link(M, notRope);
    move_rr(M, leftChar, left);
    load32_mr(M, FIELD(left, StringImpl, length), n);
    add(j, &other, constant ? branch32_cri(M, NotEqual, n, TrustedImm(constant->length)) : branch32_cmr(M, NotEqual, FIELD(right, StringImpl, length), n));
    add(j, &same, branchTest32_crr(M, Zero, n, n));
    add(j, &slow, branchTest32_cmi(M, Zero, FIELD(left, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIs8Bit)));
    load64_mr(M, FIELD(left, StringImpl, data), left);
    if (constant)
        moveCell(j, constant->data, right);
    else
        load64_mr(M, FIELD(right, StringImpl, data), right);
    const Jump isLong = branch32_cri(M, AboveOrEqual, n, TrustedImm(sizeof(void *)));
    const Label byteLoop = MacroAssembler_label(M);
    sub32_ir(M, TrustedImm(1), n);
    load8_xr(M, LETTER(left, n, TimesOne), leftChar);
    load8_xr(M, LETTER(right, n, TimesOne), rightChar);
    add(j, &other, branch32_crr(M, NotEqual, leftChar, rightChar));
    Jump_linkTo(M, branchTest32_crr(M, NonZero, n, n), byteLoop);
    add(j, &same, MacroAssembler_jump(M));
    Jump_link(M, isLong);
    const Label wordLoop = MacroAssembler_label(M);
    sub32_ir(M, TrustedImm(sizeof(void *)), n);
    load64_xr(M, LETTER(left, n, TimesOne), leftChar);
    load64_xr(M, LETTER(right, n, TimesOne), rightChar);
    add(j, &other, branch64_crr(M, NotEqual, leftChar, rightChar));
    Jump_linkTo(M, branch32_cri(M, AboveOrEqual, n, TrustedImm(sizeof(void *))), wordLoop);
    add(j, &same, branchTest32_crr(M, Zero, n, n));
    load64_mr(M, (Address){ left, 0 }, leftChar);
    load64_mr(M, (Address){ right, 0 }, rightChar);
    add(j, &same, branch64_crr(M, Equal, leftChar, rightChar));
    JumpList_link(M, &other);
    add32_ir(M, TrustedImm(1), index);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    searchEnds(j, isIncludes, index, length, notFound, &same);
    if (isLiteral)
        Jump_link(M, skipGeneric);
    SLOW(slow, operation, index, REALM, REG(storage), REG(sought), REG(index));
    searchResult(j, node, isIncludes, index);
}
static void searchArray(J *j, DFGNode *node)
{
    const bool isIncludes = node->op == DFG_ArrayIncludes;
    const uint32_t count = node->children.list.count;
    const DFGEdge edge = varArg(j, node, 1);
    const DFGUseKind use = DFGEdge_useKind(edge);
    const DFGArrayType type = (DFGArrayType)DFGNode_arrayMode(node).type;
    DFG_OPERAND(elements, Storage, varArg(j, node, count == 3 ? 2 : 3));
    DFG_GPR_TEMPORARY(place);
    DFG_GPR_TEMPORARY(tempLength);
    const Reg storage = DFG_reg(elements), index = DFG_reg(place), length = DFG_reg(tempLength);
    load32_mr(M, (Address){ storage, publicLengthOffset }, length);
    if (count == 4)
        populateSliceIndex(j, varArg(j, node, 2), length, index);
    else
        moveNumber(j, 0, index);
    if (use == Int32Use) {
        DFG_ASSERT(type == Array_Int32);
        DFG_OPERAND_MANUAL(searchElement, JSValue, edge);
        DFG_GPR_TEMPORARY(scratch);
        const Reg v = DFG_reg(searchElement);
        SELF(speculate)(j, edge);
        searchNumber(j, node, isIncludes, storage, index, length, v, DFG_reg(scratch), InvalidReg, isIncludes ? OP(ArrayIncludesNonStringIdentityValueContiguous) : OP(ArrayIndexOfNonStringIdentityValueContiguous));
        return;
    }
    if (use == DoubleRepUse) {
        DFG_ASSERT(type == Array_Double);
        DFG_OPERAND(searchElement, SpeculateDouble, edge);
        DFG_FPR_TEMPORARY(temp);
        DFG_GPR_TEMPORARY(scratch);
        searchNumber(j, node, isIncludes, storage, index, length, DFG_reg(searchElement), DFG_reg(scratch), DFG_reg(temp), isIncludes ? OP(ArrayIncludesDouble) : OP(ArrayIndexOfDouble));
        return;
    }
    if (use == StringUse) {
        DFG_ASSERT(type == Array_Contiguous);
        searchString(j, node, isIncludes, storage, index, length);
        return;
    }
    if (use == ObjectUse || use == SymbolUse || use == OtherUse) {
        DFG_ASSERT(type == Array_Contiguous);
        DFG_OPERAND_MANUAL(value, JSValue, edge);
        const Reg v = DFG_reg(value);
        SELF(speculate)(j, edge);
        SELF(flushRegisters)(j);
        SELF(callOperationWithoutExceptionCheck)(j, isIncludes ? OP(ArrayIncludesNonStringIdentityValueContiguous) : OP(ArrayIndexOfNonStringIdentityValueContiguous), length, ARGS(REG(storage), REG(v), REG(index)));
        searchResult(j, node, isIncludes, length);
        return;
    }
    DFG_ASSERT(use == UntypedUse);
    DFG_OPERAND(searchElement, JSValue, edge);
    const Reg v = DFG_reg(searchElement);
    SELF(flushRegisters)(j);
    if (type == Array_Double)
        SELF(callOperation)(j, isIncludes ? OP(ArrayIncludesValueDouble) : OP(ArrayIndexOfValueDouble), length, ARGS(REG(storage), REG(v), REG(index)));
    else {
        DFG_ASSERT(type == Array_Int32 || type == Array_Contiguous);
        const void *operation = type == Array_Int32 ? (isIncludes ? OP(ArrayIncludesValueInt32) : OP(ArrayIndexOfValueInt32)) : isIncludes ? OP(ArrayIncludesValueInt32OrContiguous) : OP(ArrayIndexOfValueInt32OrContiguous);
        SELF(callOperation)(j, operation, length, ARGS(REALM, REG(storage), REG(v), REG(index)));
    }
    searchResult(j, node, isIncludes, length);
}
NODE(ArrayIndexOf) { searchArray(j, node); }
NODE(ArrayIncludes) { searchArray(j, node); }

/// A list of `size` elements that are all `empty`, with the structure in a register: emitAllocateButterfly, emitInitializeButterfly and emitAllocateJSObject. The caller writes the elements before anything can collect.
static void allocateArrayWithStructure(J *j, DFGNode *node, Reg structure, Reg size, Reg empty, Reg r)
{
    DFG_GPR_TEMPORARY(butterfly);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg storage = DFG_reg(butterfly), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    moveNumber(j, 0, storage);
    add(j, &slow, branch32_cri(M, AboveOrEqual, size, TrustedImm(2 * (largeCutoff / sizeStep))));
    moveNumber(j, baseContiguousVectorLen, scratch1);
    moveConditionally32_crirrr(M, Below, size, TrustedImm(baseContiguousVectorLen), scratch1, size, r);
    moveNumber(j, baseContiguousVectorLenEmpty, scratch1);
    moveConditionally32_crirrr(M, Equal, size, TrustedImm(0), scratch1, r, r);
    lshift32_rir(M, r, TrustedImm(3), scratch1);
    add32_ir(M, TrustedImm(sizeof(IndexingHeader)), scratch1);
    emitAllocateVariableSized(M, Heap_allocatorTable(j->vm, auxiliaryKind), scratch1, storage, scratch1, scratch2, &slow);
    add64_ir(M, TrustedImm(sizeof(IndexingHeader)), storage);
    store32_rm(M, size, (Address){ storage, publicLengthOffset });
    store32_rm(M, r, (Address){ storage, vectorLengthOffset });
    const Label loop = MacroAssembler_label(M);
    sub32_ir(M, TrustedImm(1), r);
    store64_rx(M, empty, LETTER(storage, r, TimesEight));
    Jump_linkTo(M, branchTest32_crr(M, NonZero, r, r), loop);
    emitAllocate(M, r, (JITAllocator){ JITAllocator_Constant, Heap_allocatorFor(j->vm, sizeof(JSObject), cellKind, false) }, scratch1, scratch2, &slow, SlowAllocationResult_UndefinedBehavior);
    emitStoreStructureWithTypeInfo_r(M, structure, r, scratch1);
    store64_rm(M, storage, FIELD(r, JSObject, butterfly));
    mutatorFence(M, j->vm);
    SLOW(slow, OP(NewArrayWithSize), r, REALM, REG(structure), REG(size), REG(storage));
}
NODE(ArraySlice)
{
    static const uint8_t shapes[3] = { IsArray | DoubleShape, IsArray | ContiguousShape, IsArray | Int32Shape };
    const uint32_t count = node->children.list.count;
    DFG_ASSERT(count >= 2 && count <= 4);
    DFG_GPR_TEMPORARY(temp);
    DFG_OPERAND(elements, Storage, varArg(j, node, count - 1));
    DFG_GPR_TEMPORARY(result);
    const Reg storage = DFG_reg(elements), r = DFG_reg(result), size = DFG_reg(temp);
    int32_t from = -1;
    if (count == 2)
        load32_mr(M, (Address){ storage, publicLengthOffset }, size);
    else {
        DFG_GPR_TEMPORARY(tempLength);
        const Reg length = DFG_reg(tempLength);
        load32_mr(M, (Address){ storage, publicLengthOffset }, length);
        if (count == 4)
            populateSliceIndex(j, varArg(j, node, 2), length, size);
        else
            move_rr(M, length, size);
        if (!isInt32Constant(varArg(j, node, 1), &from) || from) {
            DFG_GPR_TEMPORARY(tempStartIndex);
            const Reg start = DFG_reg(tempStartIndex);
            populateSliceIndex(j, varArg(j, node, 1), length, start);
            const Jump tooBig = branch32_crr(M, Above, start, size);
            sub32_rr(M, start, size);
            const Jump done = MacroAssembler_jump(M);
            Jump_link(M, tooBig);
            moveNumber(j, 0, size);
            Jump_link(M, done);
        }
    }
    DFG_GPR_TEMPORARY(temp3);
    const Reg value = DFG_reg(temp3);
    {
        DFG_OPERAND(cell, SpeculateCell, varArg(j, node, 0));
        load8_mr(M, FIELD(DFG_reg(cell), JSCell, indexingTypeAndMisc), value);
        and32_ir(M, TrustedImm(IsArray | IndexingShapeMask), value);
        DFG_GPR_TEMPORARY(emptyValue);
        const Reg empty = DFG_reg(emptyValue);
        JumpList done = { 0 };
        Jump is[3] = { 0 };
        for (uint32_t i = 1; i < 3; i++)
            is[i] = branch32_cri(M, Equal, value, TrustedImm(shapes[i]));
        for (uint32_t i = 0; i < 3; i++) {
            if (i)
                Jump_link(M, is[i]);
            moveCell(j, DFGGraph_registerStructure(j->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(realmOf(j, node), shapes[i])), value);
            move_ir(M, TrustedImm(i ? 0 : (int64_t)PNaN_BITS), empty);
            if (i < 2)
                add(j, &done, MacroAssembler_jump(M));
        }
        JumpList_link(M, &done);
        allocateArrayWithStructure(j, node, value, size, empty, r);
    }
    DFG_GPR_TEMPORARY(temp4);
    const Reg loadIndex = DFG_reg(temp4);
    if (count == 2) {
        load32_mr(M, (Address){ storage, publicLengthOffset }, size);
        moveNumber(j, 0, loadIndex);
    } else {
        load32_mr(M, (Address){ storage, publicLengthOffset }, value);
        if (count == 4)
            populateSliceIndex(j, varArg(j, node, 2), value, size);
        else
            move_rr(M, value, size);
        populateSliceIndex(j, varArg(j, node, 1), value, loadIndex);
    }
    DFG_GPR_TEMPORARY(temp5);
    DFG_GPR_TEMPORARY(temp2);
    const Reg storeIndex = DFG_reg(temp5), to = DFG_reg(temp2);
    moveNumber(j, 0, storeIndex);
    load64_mr(M, FIELD(r, JSObject, butterfly), to);
    zeroExtend32ToWord_rr(M, size, size);
    zeroExtend32ToWord_rr(M, loadIndex, loadIndex);
    const Jump done = branch64_crr(M, AboveOrEqual, loadIndex, size);
    const Label loop = MacroAssembler_label(M);
    load64_xr(M, LETTER(storage, loadIndex, TimesEight), value);
    store64_rx(M, value, LETTER(to, storeIndex, TimesEight));
    add64_ir(M, TrustedImm(1), loadIndex);
    add64_ir(M, TrustedImm(1), storeIndex);
    Jump_linkTo(M, branch64_crr(M, Below, loadIndex, size), loop);
    Jump_link(M, done);
    mutatorFence(M, j->vm);
    SELF(cellResult)(j, r, node);
}

/// --- nodes that check their operands, flush and call one operation: texts that are replaced and split, regular expressions, promises
typedef enum CallResult { GivesCell, GivesValue, GivesBoolean, GivesInt32, GivesNothing } CallResult;
enum { mostOperands = 5 };
/// The operands become arguments in their order, behind the realm (`hasRealm`) and `extra`, if there is one, and in front of `last`. The use kind of an edge says how it is taken; the check of a cell stands behind all of them, as in JavaScriptCore.
static void callNode(J *j, DFGNode *node, const void *operation, CallResult gives, uint32_t count, const DFGEdge *edges, const EmitArg *realm, const EmitArg *extra)
{
    DFGRegisterOperand operands[mostOperands];
    EmitArg args[mostOperands + 2];
    uint32_t n = 0;
    DFG_ASSERT(count <= mostOperands);
    if (realm)
        args[n++] = *realm;
    if (extra)
        args[n++] = *extra;
    for (uint32_t i = 0; i < count; i++) {
        const DFGUseKind use = DFGEdge_useKind(edges[i]);
        operands[i] = DFGRegisterOperand_begin(j, use == UntypedUse ? DFG_JSValue : use == Int32Use ? DFG_SpeculateInt32 : DFG_SpeculateCell, edges[i], false);
        args[n++] = REG(DFG_reg(operands[i]));
    }
    for (uint32_t i = 0; i < count; i++) {
        const DFGUseKind use = DFGEdge_useKind(edges[i]);
        if (use != UntypedUse && use != Int32Use && use != CellUse && use != KnownCellUse && use != KnownStringUse)
            speculateKind(j, edges[i], DFG_reg(operands[i]));
    }
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = gives == GivesNothing ? InvalidReg : DFG_reg(result);
    SELF(callOperation)(j, operation, r, n, args);
    switch (gives) {
    case GivesCell: SELF(cellResult)(j, r, node); break;
    case GivesValue: SELF(jsValueResult)(j, r, node); break;
    case GivesBoolean: SELF(unblessedBooleanResult)(j, r, node); break;
    case GivesInt32: SELF(strictInt32Result)(j, r, node); break;
    case GivesNothing: SELF(noResult)(j, node); break;
    }
    for (uint32_t i = count; i--;)
        DFGRegisterOperand_end(&operands[i]);
}
/// With the realm of the code.
static void callWithRealm(J *j, DFGNode *node, const void *operation, CallResult gives, uint32_t count)
{
    const EmitArg realm = REALM;
    callNode(j, node, operation, gives, count, (const DFGEdge[]){ CHILD(0), CHILD(1), CHILD(2) }, &realm, NULL);
}
static bool isKind(DFGEdge e, DFGUseKind use) { return HAS(e) && DFGEdge_useKind(e) == use; }
static bool isEmptyConstant(J *j, DFGEdge e) { return tryGetConstantStringLength(j, e) == 0; }

/// StringReplace, StringReplaceAll and StringReplaceRegExp.
static void stringReplace(J *j, DFGNode *node)
{
    const bool isAll = node->op == DFG_StringReplaceAll;
    if (isKind(CHILD(0), StringUse) && isKind(CHILD(1), RegExpObjectUse) && isKind(CHILD(2), StringUse)) {
        if (isEmptyConstant(j, CHILD(2)))
            callWithRealm(j, node, isAll ? OP(StringProtoFuncReplaceAllRegExpEmptyStr) : OP(StringProtoFuncReplaceRegExpEmptyStr), GivesCell, 2);
        else
            callWithRealm(j, node, isAll ? OP(StringProtoFuncReplaceAllRegExpString) : OP(StringProtoFuncReplaceRegExpString), GivesCell, 3);
        return;
    }
    DFG_ASSERT(isKind(CHILD(1), StringUse) || isKind(CHILD(1), UntypedUse));
    const EmitArg realm = REALM;
    const DFGEdge edges[3] = { DFGEdge_make(DFGEdge_node(CHILD(0)), UntypedUse), CHILD(1), DFGEdge_make(DFGEdge_node(CHILD(2)), UntypedUse) };
    callNode(j, node, isAll ? OP(StringProtoFuncReplaceAllGeneric) : OP(StringProtoFuncReplaceGeneric), GivesCell, 3, edges, &realm, NULL);
}
NODE(StringReplace) { stringReplace(j, node); }
NODE(StringReplaceAll) { stringReplace(j, node); }
NODE(StringReplaceRegExp) { stringReplace(j, node); }
static bool hasDollar(const StringImpl *s)
{
    for (uint32_t i = 0; i < s->length; i++) {
        if (letterAt(s, i) == '$')
            return true;
    }
    return false;
}
/// The tables of tryAddStringSearchTable8 have no owner in DFGGraph yet: long constants are sought without one.
NODE(StringReplaceString)
{
    if (!isKind(CHILD(2), StringUse)) {
        callWithRealm(j, node, OP(StringReplaceStringGeneric), GivesCell, 3);
        return;
    }
    const StringImpl *replacement = tryGetString(CHILD(2));
    if (replacement && !replacement->length)
        callWithRealm(j, node, OP(StringReplaceStringEmptyString), GivesCell, 2);
    else
        callWithRealm(j, node, replacement && !hasDollar(replacement) ? OP(StringReplaceStringStringWithoutSubstitution) : OP(StringReplaceStringString), GivesCell, 3);
}
NODE(StringSplit)
{
    const bool isRegExp = isKind(CHILD(1), RegExpObjectUse);
    callWithRealm(j, node, isRegExp ? OP(StringSplitRegExp) : OP(StringSplit), isRegExp ? GivesValue : GivesCell, 3);
}
NODE(StringMatch) { callWithRealm(j, node, isKind(CHILD(1), RegExpObjectUse) ? OP(StringMatchRegExp) : OP(StringMatch), GivesValue, 2); }
NODE(StringSearch) { callWithRealm(j, node, isKind(CHILD(1), RegExpObjectUse) ? OP(StringSearchRegExp) : OP(StringSearch), GivesValue, 2); }

/// A constant of 1 to 16 narrow letters: compared as words, the last of which may overlap the one in front.
static void startsOrEndsWithConstant(J *j, DFGNode *node, bool isStartsWith, const uint8_t *search, uint32_t count)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(argument, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(impl);
    DFG_GPR_TEMPORARY(tempLength);
    DFG_GPR_TEMPORARY(scratch);
    const Reg text = DFG_reg(base), what = DFG_reg(argument), data = DFG_reg(impl), length = DFG_reg(tempLength), t = DFG_reg(scratch);
    speculateString(j, CHILD(0), text);
    speculateString(j, CHILD(1), what);
    JumpList no = { 0 }, slow = { 0 };
    load64_mr(M, FIELD(text, JSString, fiber), data);
    const Jump isRope = branchIfRopeStringImpl(M, data);
    load32_mr(M, FIELD(data, StringImpl, length), length);
    add(j, &no, branch32_cri(M, Below, length, TrustedImm(count)));
    add(j, &slow, branchIf16Bit(j, data));
    load64_mr(M, FIELD(data, StringImpl, data), data);
    const Label haveCharacters = MacroAssembler_label(M);
    if (!isStartsWith) {
        add64_rr(M, length, data);
        sub64_ir(M, TrustedImm(count), data);
    }
    const uint32_t width = count >= 8 ? 8 : count >= 4 ? 4 : count >= 2 ? 2 : 1;
    for (uint32_t at = 0;; at = count - width) {
        uint64_t word = 0;
        memcpy(&word, search + at, width);
        const Address a = { data, (int32_t)at };
        width == 8 ? load64_mr(M, a, t) : width == 4 ? load32_mr(M, a, t) : width == 2 ? load16_mr(M, a, t) : load8_mr(M, a, t);
        add(j, &no, width == 8 ? branch64_cri(M, NotEqual, t, TrustedImm((int64_t)word)) : branch32_cri(M, NotEqual, t, TrustedImm((int32_t)word)));
        if (at + width == count)
            break;
    }
    const Jump yes = MacroAssembler_jump(M);
    Jump_link(M, isRope);
    load32_mr(M, FIELD(text, JSRopeString, length), length);
    add(j, &no, branch32_cri(M, Below, length, TrustedImm(count)));
    add(j, &slow, branchTest64_cri(M, Zero, data, TrustedImm(isSubstringInPointer)));
    load64_mr(M, FIELD(text, JSRopeString, fiber1Lower), data);
    and64_ir(M, TrustedImm(fiberAddressMask), data);
    load64_mr(M, FIELD(data, JSString, fiber), data);
    add(j, &slow, branchIf16Bit(j, data));
    load64_mr(M, FIELD(data, StringImpl, data), data);
    load32_mr(M, FIELD(text, JSRopeString, fiber2Lower), t);
    add64_rr(M, t, data);
    Jump_linkTo(M, MacroAssembler_jump(M), haveCharacters);
    JumpList_link(M, &no);
    moveNumber(j, 0, data);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, yes);
    moveNumber(j, 1, data);
    Jump_link(M, done);
    SLOW(slow, isStartsWith ? OP(StringStartsWith) : OP(StringEndsWith), data, REALM, REG(text), REG(what));
    SELF(unblessedBooleanResult)(j, data, node);
}
static void startsOrEndsWith(J *j, DFGNode *node, bool isStartsWith)
{
    enum { maxConstantSearchLength = 16 };
    if (HAS(CHILD(2))) {
        callWithRealm(j, node, isStartsWith ? OP(StringStartsWithWithIndex) : OP(StringEndsWithWithEndPosition), GivesBoolean, 3);
        return;
    }
    const StringImpl *search = tryGetString(CHILD(1));
    if (search && search->length && search->length <= maxConstantSearchLength && search->hashAndFlags & StringImpl_flagIs8Bit)
        startsOrEndsWithConstant(j, node, isStartsWith, search->data, search->length);
    else
        callWithRealm(j, node, isStartsWith ? OP(StringStartsWith) : OP(StringEndsWith), GivesBoolean, 2);
}
NODE(StringStartsWith) { startsOrEndsWith(j, node, true); }
NODE(StringEndsWith) { startsOrEndsWith(j, node, false); }

/// --- regular expressions. The realm is the first child of most of them. The quick ways that ask the first letter or call the code of the expression itself are not written: the operation does all of it.
static const JSCell *regExpOf(DFGNode *node) { return JSValue_asCell(DFGNode_cellOperand(node)->value); }
static void regExpNode(J *j, DFGNode *node, const void *withString, const void *withValue, const void *generic, CallResult gives)
{
    const bool isRegExp = isKind(CHILD(1), RegExpObjectUse), isString = isKind(CHILD(2), StringUse);
    callNode(j, node, isRegExp && isString ? withString : isRegExp ? withValue : generic, gives, 3, node->children.child, NULL, NULL);
}
NODE(RegExpExec) { regExpNode(j, node, OP(RegExpExecString), OP(RegExpExec), OP(RegExpExecGeneric), GivesValue); }
NODE(RegExpTest) { regExpNode(j, node, OP(RegExpTestString), OP(RegExpTest), OP(RegExpTestGeneric), GivesBoolean); }
NODE(RegExpMatchFast) { callNode(j, node, OP(RegExpMatchFastString), GivesValue, 3, node->children.child, NULL, NULL); }
/// The realm, the expression as a constant, then the operands behind the realm.
static void knownRegExpNode(J *j, DFGNode *node, const void *operation, uint32_t count)
{
    DFG_OPERAND(globalObject, SpeculateCell, CHILD(0));
    const EmitArg realm = REG(DFG_reg(globalObject)), regExp = PTR(regExpOf(node));
    callNode(j, node, operation, GivesValue, count, &node->children.child[1], &realm, &regExp);
}
NODE(RegExpExecNonGlobalOrSticky) { knownRegExpNode(j, node, OP(RegExpExecNonGlobalOrSticky), 1); }
NODE(RegExpExecSticky) { knownRegExpNode(j, node, OP(RegExpExecStickyKnownRegExp), 2); }
NODE(RegExpMatchFastGlobal) { knownRegExpNode(j, node, OP(RegExpMatchFastGlobalString), 1); }
NODE(RegExpSplitFast) { callWithRealm(j, node, OP(RegExpSplitFast), GivesValue, 3); }
NODE(RegExpSearch)
{
    DFG_OPERAND(globalObject, SpeculateCell, CHILD(0));
    DFG_OPERAND(base, SpeculateCell, CHILD(1));
    const bool isString = isKind(CHILD(2), StringUse);
    DFG_SCOPED argument = DFGRegisterOperand_begin(j, isString ? DFG_SpeculateCell : DFG_JSValue, CHILD(2), false);
    const Reg realm = DFG_reg(globalObject), o = DFG_reg(base), v = DFG_reg(argument);
    speculateKind(j, CHILD(1), o);
    if (isString)
        speculateString(j, CHILD(2), v);
    exitIf(j, ExitKind_ExoticObjectMode, branchTest64_cmi(M, NonZero, FIELD(o, RegExpObject, regExpAndFlags), TrustedImm(RegExpObject_lastIndexIsNotWritableFlag)));
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, isString ? OP(RegExpSearchString) : OP(RegExpSearch), DFG_reg(result), ARGS(REG(realm), REG(o), REG(v)));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
NODE(GetRegExpObjectLastIndex)
{
    DFG_OPERAND(regExp, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    speculateKind(j, CHILD(0), DFG_reg(regExp));
    load64_mr(M, FIELD(DFG_reg(regExp), RegExpObject, lastIndex), DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
/// opInfo: ignoreLastIndexIsWritable, for an expression that this code has made itself.
NODE(SetRegExpObjectLastIndex)
{
    DFG_OPERAND(regExp, SpeculateCell, CHILD(0));
    DFG_OPERAND(value, JSValue, CHILD(1));
    const Reg o = DFG_reg(regExp), v = DFG_reg(value);
    if (!node->opInfo) {
        speculateKind(j, CHILD(0), o);
        exitIf(j, ExitKind_ExoticObjectMode, branchTest64_cmi(M, NonZero, FIELD(o, RegExpObject, regExpAndFlags), TrustedImm(RegExpObject_lastIndexIsNotWritableFlag)));
    }
    store64_rm(M, v, FIELD(o, RegExpObject, lastIndex));
    SELF(noResult)(j, node);
}
NODE(NewRegExpUntyped)
{
    const EmitArg realm = REALM, structure = PTR(DFGNode_structure(node));
    callNode(j, node, isKind(CHILD(0), StringUse) && isKind(CHILD(1), StringUse) ? OP(NewRegExpString) : OP(NewRegExpUntyped), GivesCell, 2, node->children.child, &realm, &structure);
}
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
NODE(NewRegExp)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_OPERAND(lastIndex, JSValue, CHILD(0));
    const Reg r = DFG_reg(result), v = DFG_reg(lastIndex), t = DFG_reg(first);
    JumpList slow = { 0 };
    const Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_regExpStructure(realmOf(j, node)));
    emitAllocateJSObject(M, r, (JITAllocator){ JITAllocator_Constant, Heap_allocatorFor(j->vm, sizeof(RegExpObject), cellKind, false) }, t, structure, DFG_reg(second), &slow, SlowAllocationResult_UndefinedBehavior);
    moveCell(j, regExpOf(node), t);
    store64_rm(M, t, FIELD(r, RegExpObject, regExpAndFlags));
    store64_rm(M, v, FIELD(r, RegExpObject, lastIndex));
    mutatorFence(M, j->vm);
    SLOW(slow, OP(NewRegExpWithLastIndex), r, REALM, PTR(regExpOf(node)), REG(v));
    SELF(cellResult)(j, r, node);
}

/// --- Date
NODE(DateNow)
{
    SELF(flushRegisters)(j);
    DFG_FPR_TEMPORARY(result);
    SELF(callOperationWithoutExceptionCheck)(j, OP(DateNow), DFG_reg(result), ARGS(REALM));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
/// opInfo: UTC. A day of 0 in the word says that nobody has worked it out, or for another time.
NODE(DateGetStorage)
{
    const bool isUTC = node->opInfo;
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg d = DFG_reg(base), r = DFG_reg(result);
    speculateKind(j, CHILD(0), d);
    load64_mr(M, isUTC ? FIELD(d, DateInstance, cachedGregorianDateTimeUTC) : FIELD(d, DateInstance, cachedGregorianDateTime), r);
    JumpList slow = { 0 };
    add(j, &slow, branchTest64_cri(M, Zero, r, TrustedImm(((INT64_C(1) << PlainGregorianDateTime_monthDayWidth) - 1) << PlainGregorianDateTime_monthDayOffset)));
    SLOW(slow, isUTC ? OP(DateGetStorageUTC) : OP(DateGetStorage), r, PTR(j->vm), REG(d));
    SELF(storageResult)(j, r, node);
}
NODE(DateGetInt32OrNaN)
{
    int32_t offset = 0, width = 0;
    const uint32_t which = (uint32_t)node->opInfo;
    if (which == DatePrototypeGetFullYearIntrinsic || which == DatePrototypeGetUTCFullYearIntrinsic || which == DatePrototypeGetYearIntrinsic)
        offset = PlainGregorianDateTime_yearOffset, width = PlainGregorianDateTime_yearWidth;
    else if (which == DatePrototypeGetMonthIntrinsic || which == DatePrototypeGetUTCMonthIntrinsic)
        offset = PlainGregorianDateTime_monthOffset, width = PlainGregorianDateTime_monthWidth;
    else if (which == DatePrototypeGetDateIntrinsic || which == DatePrototypeGetUTCDateIntrinsic)
        offset = PlainGregorianDateTime_monthDayOffset, width = PlainGregorianDateTime_monthDayWidth;
    else if (which == DatePrototypeGetDayIntrinsic || which == DatePrototypeGetUTCDayIntrinsic)
        offset = PlainGregorianDateTime_weekDayOffset, width = PlainGregorianDateTime_weekDayWidth;
    else if (which == DatePrototypeGetHoursIntrinsic || which == DatePrototypeGetUTCHoursIntrinsic)
        offset = PlainGregorianDateTime_hourOffset, width = PlainGregorianDateTime_hourWidth;
    else if (which == DatePrototypeGetMinutesIntrinsic || which == DatePrototypeGetUTCMinutesIntrinsic)
        offset = PlainGregorianDateTime_minuteOffset, width = PlainGregorianDateTime_minuteWidth;
    else if (which == DatePrototypeGetSecondsIntrinsic || which == DatePrototypeGetUTCSecondsIntrinsic)
        offset = PlainGregorianDateTime_secondOffset, width = PlainGregorianDateTime_secondWidth;
    else if (which == DatePrototypeGetTimezoneOffsetIntrinsic)
        offset = PlainGregorianDateTime_utcOffsetInMinuteOffset, width = PlainGregorianDateTime_utcOffsetInMinuteWidth;
    DFG_ASSERT(width);
    const bool isYear = offset == PlainGregorianDateTime_yearOffset, isZone = which == DatePrototypeGetTimezoneOffsetIntrinsic;
    DFG_OPERAND(storage, Storage, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg s = DFG_reg(storage), r = DFG_reg(result);
    move_ir(M, TrustedImm((int64_t)JSValue_fromDouble(__builtin_nan(""))), r);
    const Jump isInvalid = branchTest64_crr(M, Zero, s, s);
    move_rr(M, s, r);
    lshift64_ir(M, TrustedImm(64 - width - offset), r);
    if (isYear || isZone)
        rshift64_ir(M, TrustedImm(64 - width), r);
    else
        urshift64_ir(M, TrustedImm(64 - width), r);
    if (isZone)
        neg32_r(M, r);
    if (which == DatePrototypeGetYearIntrinsic)
        sub32_ir(M, TrustedImm(1900), r);
    zeroExtend32ToWord_rr(M, r, r);
    boxInt32(M, r, r);
    Jump_link(M, isInvalid);
    SELF(jsValueResult)(j, r, node);
}
static void moveDouble(J *j, double value, Reg to) { move64ToDouble_if(M, TrustedImm((int64_t)__builtin_bit_cast(uint64_t, value)), to); }
NODE(DateGetMilliseconds)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_FPR_TEMPORARY(temp1);
    DFG_FPR_TEMPORARY(temp2);
    DFG_FPR_TEMPORARY(temp3);
    const Reg d = DFG_reg(base), r = DFG_reg(result), time = DFG_reg(temp1), second = DFG_reg(temp2), whole = DFG_reg(temp3);
    speculateKind(j, CHILD(0), d);
    move_ir(M, TrustedImm((int64_t)JSValue_fromDouble(__builtin_nan(""))), r);
    loadDouble_mf(M, FIELD(d, DateInstance, internalNumber), time);
    const Jump isNaN = branchIfNaN(M, time);
    moveDouble(j, 1000, second);
    divDouble_fff(M, time, second, whole);
    floorDouble_ff(M, whole, whole);
    mulDouble_fff(M, whole, second, whole);
    subDouble_fff(M, time, whole, time);
    truncateDoubleToInt32_fr(M, time, r);
    boxInt32(M, r, r);
    Jump_link(M, isNaN);
    SELF(jsValueResult)(j, r, node);
}
NODE(DateGetTime)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_FPR_TEMPORARY(result);
    speculateKind(j, CHILD(0), DFG_reg(base));
    loadDouble_mf(M, FIELD(DFG_reg(base), DateInstance, internalNumber), DFG_reg(result));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
/// compileDateSet: the time without its fraction, -0 as 0, and NaN outside of what a Date can hold. The two calendars are marked as of another time.
NODE(DateSetTime)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(time, SpeculateDouble, CHILD(1));
    DFG_FPR_TEMPORARY(scratch1);
    DFG_FPR_TEMPORARY(scratch2);
    DFG_FPR_TEMPORARY(scratch3);
    DFG_FPR_TEMPORARY(scratch4);
    const Reg d = DFG_reg(base), t = DFG_reg(time), r = DFG_reg(scratch1), size = DFG_reg(scratch2), most = DFG_reg(scratch3), nan = DFG_reg(scratch4);
    speculateKind(j, CHILD(0), d);
    roundTowardZeroDouble_ff(M, t, r);
    moveDouble(j, 0, size);
    addDouble_ff(M, size, r);
    moveDouble(j, 8.64e15, most);
    moveDouble(j, __builtin_nan(""), nan);
    absDouble_ff(M, t, size);
    const Jump fits = branchDouble_cff(M, DoubleLessThanOrEqualAndOrdered, size, most);
    moveDouble_ff(M, nan, r);
    Jump_link(M, fits);
    storeDouble_fm(M, r, FIELD(d, DateInstance, internalNumber));
    store64_im(M, TrustedImm(PlainGregorianDateTime_staleMarker), FIELD(d, DateInstance, cachedGregorianDateTime));
    store64_im(M, TrustedImm(PlainGregorianDateTime_staleMarker), FIELD(d, DateInstance, cachedGregorianDateTimeUTC));
    SELF(doubleResult)(j, r, node);
}

/// --- promises
NODE(ResolvePromiseFirstResolving) { callWithRealm(j, node, OP(ResolvePromiseFirstResolving), GivesNothing, 2); }
NODE(RejectPromiseFirstResolving) { callWithRealm(j, node, OP(RejectPromiseFirstResolving), GivesNothing, 2); }
NODE(FulfillPromiseFirstResolving) { callWithRealm(j, node, OP(FulfillPromiseFirstResolving), GivesNothing, 2); }
NODE(PromiseResolve) { callWithRealm(j, node, OP(PromiseResolve), GivesCell, 2); }
NODE(PromiseReject) { callWithRealm(j, node, OP(PromiseReject), GivesCell, 2); }
NODE(PromiseThen) { callWithRealm(j, node, OP(PromiseThen), GivesCell, 3); }
NODE(PerformPromiseThen)
{
    const EmitArg realm = REALM;
    callNode(j, node, OP(PerformPromiseThen), GivesNothing, 4, DFGGraph_varArgChild(j->graph, node, 0), &realm, NULL);
}
JSValue *VM_asyncContext(VM *vm);
/// One handler, and the promise is still untouched: the reaction lies in the promise itself. opInfo: the kind of the reaction.
/// Such a reaction cannot carry an async context: with one the operation is asked.
NODE(PerformPromiseThenOneHandler)
{
    const uint64_t kind = node->opInfo;
    DFG_OPERAND(inputPromise, SpeculateCell, CHILD(0));
    DFG_OPERAND(handler, SpeculateCell, CHILD(1));
    DFG_OPERAND(resultPromise, SpeculateCell, CHILD(2));
    DFG_GPR_TEMPORARY(packed);
    const Reg p = DFG_reg(inputPromise), h = DFG_reg(handler), to = DFG_reg(resultPromise), t = DFG_reg(packed);
    const int64_t untouched = (INT64_C(1) << JSPromise_flagsShift) - 1 | (int64_t)(JSPromise_stateMask | JSPromise_inlineReactionKindMask) << JSPromise_flagsShift;
    JumpList slow = { 0 };
    load64_mr(M, FIELD(p, JSPromise, packed), t);
    add(j, &slow, branchTest64_cri(M, NonZero, t, TrustedImm(untouched)));
    load64_ar(M, (AbsoluteAddress){ VM_asyncContext(j->graph->vm) }, t);
    add(j, &slow, branch64_cri(M, NotEqual, t, TrustedImm((int64_t)ValueUndefined)));
    load64_mr(M, FIELD(p, JSPromise, packed), t);
    or64_ir(M, TrustedImm((int64_t)((JSPromise_isHandledFlag | kind << JSPromise_inlineReactionKindShift) << JSPromise_flagsShift)), t);
    or64_rr(M, to, t);
    store64_rm(M, h, FIELD(p, JSPromise, slot));
    store64_rm(M, t, FIELD(p, JSPromise, packed));
    SLOW(slow, OP(PerformPromiseThenOneHandler), InvalidReg, REALM, REG(p), REG(h), REG(to), NUM(kind));
    SELF(noResult)(j, node);
}
/// --- walking over a Map or a Set. opInfo: BucketOwnerType, 0 for a map.
static bool isOfMap(const DFGNode *node) { return !node->opInfo; }
static void speculateCellButterfly(J *j, DFGEdge e, Reg cell) { DFG_TYPE_CHECK(cell, e, SpecCellOther, branchIfNotType(M, cell, JSCellButterflyType, JSCellButterflyType)); }
NODE(MapStorage)
{
    DFG_OPERAND(map, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    (void)isMapUse(j, CHILD(0));
    speculateKind(j, CHILD(0), DFG_reg(map));
    load64_mr(M, FIELD(DFG_reg(map), JSOrderedHashTable, storage), DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(MapStorageOrSentinel)
{
    DFG_OPERAND(map, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(sentinel);
    const Reg r = DFG_reg(result), none = DFG_reg(sentinel);
    (void)isMapUse(j, CHILD(0));
    speculateKind(j, CHILD(0), DFG_reg(map));
    load64_mr(M, FIELD(DFG_reg(map), JSOrderedHashTable, storage), r);
    moveCell(j, VM_orderedHashTableSentinel(j->vm), none);
    moveConditionallyTest64_crrrrr(M, Zero, r, r, none, r, r);
    SELF(cellResult)(j, r, node);
}
/// The value at `offset` of the entry whose number is in `entry`. `result` is overwritten first: it may be `entry`.
static void loadMapEntryData(J *j, bool isMap, Reg storage, Reg entry, Reg scratch, Reg result, int32_t offset)
{
    mul32_irr(M, TrustedImm(entrySizeOf(isMap)), entry, scratch);
    load32_mr(M, entryOf(storage, JSOrderedHashTable_capacityIndex), result);
    add32_rr(M, result, scratch);
    add32_ir(M, TrustedImm(JSOrderedHashTable_hashTableStartIndex + offset), scratch);
    load64_xr(M, (BaseIndex){ storage, scratch, TimesEight, offsetof(JSCellButterfly, values), 0 }, result);
}
/// `entry` counts from 1 here: the iterator stands behind the entry that it gives.
static void mapIteratorData(J *j, DFGNode *node, int32_t offset)
{
    const bool isMap = isOfMap(node);
    DFG_OPERAND(storage, SpeculateCell, CHILD(0));
    DFG_OPERAND(entry, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch);
    loadMapEntryData(j, isMap, DFG_reg(storage), DFG_reg(entry), DFG_reg(scratch), DFG_reg(result), offset - (int32_t)entrySizeOf(isMap));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(MapIteratorKey) { mapIteratorData(j, node, 0); }
NODE(MapIteratorValue) { mapIteratorData(j, node, 1); }
/// An operation with two results behind the function. The registers of the results are temporaries, so no plan saves them.
typedef struct PairCall { JumpList from; Label to; DFGSilentRegisterSavePlans plans; const void *operation; Reg first, second; uint32_t count; EmitArg args[4]; bool undefinedAtEnd; } PairCall;
static void generatePairCall(J *j, DFGSlowPathGenerator *self)
{
    const PairCall *c = self->data;
    GPRReg exception;
    JumpList from = c->from;
    JumpList_link(M, &from);
    SELF(silentSpill)(j, &c->plans);
    SELF(callOperationWithoutExceptionCheck)(j, c->operation, InvalidReg, c->count, c->args);
    const bool isAsked = SELF(tryHandleOrGetExceptionUnderSilentSpill)(j, &c->plans, c->operation, c->first, &exception);
    setupResults(M, c->first, c->second);
    if (c->undefinedAtEnd) {
        const Jump notDone = branch32_cri(M, NotEqual, c->second, TrustedImm(stringIteratorDoneIndex));
        move_ir(M, TrustedImm((int64_t)ValueUndefined), c->first);
        Jump_link(M, notDone);
    }
    SELF(silentFill)(j, &c->plans);
    if (isAsked)
        SELF(exceptionCheck)(j, exception);
    Jump_linkTo(M, MacroAssembler_jump(M), c->to);
}
static void pairSlowPath(J *j, const JumpList *from, const void *operation, Reg first, Reg second, bool undefinedAtEnd, uint32_t count, const EmitArg *args)
{
    PairCall *c = Arena_allocate(j->graph->arena, sizeof *c);
    *c = (PairCall){ .from = *from, .to = MacroAssembler_label(M), .operation = operation, .first = first, .second = second, .count = count, .undefinedAtEnd = undefinedAtEnd };
    memcpy(c->args, args, count * sizeof *args);
    SELF(silentSavePlans)(j, &c->plans, InvalidReg);
    SELF(addSlowPathGenerator)(j, generatePairCall, c);
}
/// Two results: the storage or the sentinel, and the number behind the entry that was found. The storage is empty in front of the first step.
NODE(MapIteratorNext)
{
    const bool isMap = isMapUse(j, CHILD(1));
    DFG_OPERAND(storageOperand, JSValue, CHILD(0));
    DFG_OPERAND(iterated, SpeculateCell, CHILD(1));
    DFG_OPERAND(currentEntry, SpeculateInt32, CHILD(2));
    DFG_GPR_TEMPORARY(newStorage);
    DFG_GPR_TEMPORARY(newEntry);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    const Reg storage = DFG_reg(storageOperand), object = DFG_reg(iterated), current = DFG_reg(currentEntry), r = DFG_reg(newStorage), e = DFG_reg(newEntry), at = DFG_reg(scratch1), t = DFG_reg(scratch2);
    speculateKind(j, CHILD(1), object);
    JumpList slow = { 0 }, done = { 0 };
    const Jump storageEmpty = branchTest64_crr(M, Zero, storage, storage);
    moveCell(j, VM_orderedHashTableSentinel(j->vm), r);
    const Jump isSentinel = branch64_crr(M, Equal, storage, r);
    load64_mr(M, entryOf(storage, JSOrderedHashTable_aliveEntryCountIndex), t);
    add(j, &slow, branchIfNotInt32(M, t));
    move_rr(M, current, e);
    load32_mr(M, entryOf(storage, JSOrderedHashTable_capacityIndex), at);
    add32_ir(M, TrustedImm(JSOrderedHashTable_hashTableStartIndex), at);
    mul32_irr(M, TrustedImm(entrySizeOf(isMap)), e, t);
    add32_rr(M, t, at);
    moveCell(j, VM_orderedHashTableDeletedValue(j->vm), r);
    const Label loop = MacroAssembler_label(M);
    load64_xr(M, (BaseIndex){ storage, at, TimesEight, offsetof(JSCellButterfly, values), 0 }, t);
    const Jump atEnd = branchTest64_crr(M, Zero, t, t);
    add32_ir(M, TrustedImm(1), e);
    add32_ir(M, TrustedImm(entrySizeOf(isMap)), at);
    Jump_linkTo(M, branch64_crr(M, Equal, t, r), loop);
    move_rr(M, storage, r);
    add(j, &done, MacroAssembler_jump(M));
    Jump_link(M, storageEmpty);
    load64_mr(M, FIELD(object, JSOrderedHashTable, storage), at);
    add(j, &slow, branchTest64_crr(M, NonZero, at, at));
    Jump_link(M, atEnd);
    Jump_link(M, isSentinel);
    moveCell(j, VM_orderedHashTableSentinel(j->vm), r);
    move32_ir(M, TrustedImm(0), e);
    JumpList_link(M, &done);
    pairSlowPath(j, &slow, isMap ? OP(MapIteratorNext) : OP(SetIteratorNext), r, e, false, 4, (EmitArg[]){ PTR(j->vm), REG(storage), REG(object), REG(current) });
    SELF(useChildren)(j, node);
    SELF(tupleResultWithoutUsingChildren)(j, r, node, 0, DataFormatCell, SpillOrderCell);
    SELF(strictInt32TupleResultWithoutUsingChildren)(j, e, node, 1);
}
/// Letters up to 0xff are the texts of one letter that the engine keeps; ropes and the others go to the operation. Behind the end: the empty text or `undefined`, and -1.
static void stringIteratorNext(J *j, DFGNode *node, bool undefinedAtEnd)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    DFG_OPERAND(position, SpeculateStrictInt32, CHILD(1));
    DFG_GPR_TEMPORARY(resultValue);
    DFG_GPR_TEMPORARY(resultPosition);
    const Reg s = DFG_reg(string), at = DFG_reg(position), v = DFG_reg(resultValue), next = DFG_reg(resultPosition);
    speculateString(j, CHILD(0), s);
    JumpList slow = { 0 };
    load64_mr(M, FIELD(s, JSString, fiber), v);
    add(j, &slow, branchIfRopeStringImpl(M, v));
    load32_mr(M, FIELD(v, StringImpl, length), next);
    const Jump isDone = branch32_crr(M, AboveOrEqual, at, next);
    load64_mr(M, FIELD(v, StringImpl, data), next);
    const Jump is16Bit = branchIf16Bit(j, v);
    load8_xr(M, LETTER(next, at, TimesOne), v);
    const Label haveCharacter = MacroAssembler_label(M);
    move_ir(M, TrustedImm((int64_t)(uintptr_t)VM_singleCharacterStrings(j->vm)), next);
    load64_xr(M, LETTER(next, v, TimesEight), v);
    add32_irr(M, TrustedImm(1), at, next);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, is16Bit);
    load16_xr(M, LETTER(next, at, TimesTwo), v);
    add(j, &slow, branch32_cri(M, Above, v, TrustedImm(maxSingleCharacterString)));
    Jump_linkTo(M, MacroAssembler_jump(M), haveCharacter);
    Jump_link(M, isDone);
    if (undefinedAtEnd)
        move_ir(M, TrustedImm((int64_t)ValueUndefined), v);
    else
        moveCell(j, &jsEmptyString(j->vm)->cell, v);
    move32_ir(M, TrustedImm(stringIteratorDoneIndex), next);
    Jump_link(M, done);
    pairSlowPath(j, &slow, OP(StringIteratorNext), v, next, undefinedAtEnd, 3, (EmitArg[]){ REALM, REG(s), REG(at) });
    SELF(useChildren)(j, node);
    SELF(tupleResultWithoutUsingChildren)(j, v, node, 0, undefinedAtEnd ? DataFormatJS : DataFormatCell, SpillOrderJS);
    SELF(strictInt32TupleResultWithoutUsingChildren)(j, next, node, 1);
}
NODE(StringIteratorNext) { stringIteratorNext(j, node, false); }
NODE(StringIteratorNextWithUndefined) { stringIteratorNext(j, node, true); }
/// The next entry that is alive, from `currentEntry` on: its number goes into the storage and the storage is the answer; at the end the sentinel. A storage that was exchanged is walked by the operation.
NODE(MapIterationNext)
{
    const bool isMap = isOfMap(node);
    DFG_OPERAND(storageOperand, SpeculateCell, CHILD(0));
    DFG_OPERAND(currentEntry, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(entry);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    const Reg storage = DFG_reg(storageOperand), current = DFG_reg(currentEntry), r = DFG_reg(result), e = DFG_reg(entry), at = DFG_reg(scratch1), t = DFG_reg(scratch2);
    speculateCellButterfly(j, CHILD(0), storage);
    JumpList slow = { 0 }, exhausted = { 0 };
    moveCell(j, VM_orderedHashTableSentinel(j->vm), r);
    add(j, &exhausted, branch64_crr(M, Equal, storage, r));
    load64_mr(M, entryOf(storage, JSOrderedHashTable_aliveEntryCountIndex), t);
    add(j, &slow, branchIfNotInt32(M, t));
    move_rr(M, current, e);
    load32_mr(M, entryOf(storage, JSOrderedHashTable_capacityIndex), at);
    add32_ir(M, TrustedImm(JSOrderedHashTable_hashTableStartIndex), at);
    mul32_irr(M, TrustedImm(entrySizeOf(isMap)), e, t);
    add32_rr(M, t, at);
    moveCell(j, VM_orderedHashTableDeletedValue(j->vm), r);
    const Label loop = MacroAssembler_label(M);
    load64_xr(M, (BaseIndex){ storage, at, TimesEight, offsetof(JSCellButterfly, values), 0 }, t);
    add(j, &exhausted, branchTest64_crr(M, Zero, t, t));
    const Jump found = branch64_crr(M, NotEqual, t, r);
    add32_ir(M, TrustedImm(1), e);
    add32_ir(M, TrustedImm(entrySizeOf(isMap)), at);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    Jump_link(M, found);
    boxInt32(M, e, t);
    store64_rm(M, t, entryOf(storage, JSOrderedHashTable_iterationEntryIndex));
    move_rr(M, storage, r);
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &exhausted);
    moveCell(j, VM_orderedHashTableSentinel(j->vm), r);
    Jump_link(M, done);
    SLOW(slow, isMap ? OP(MapIterationNext) : OP(SetIterationNext), r, PTR(j->vm), REG(storage), REG(current));
    SELF(cellResult)(j, r, node);
}
NODE(MapIterationEntry)
{
    DFG_OPERAND(storage, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    speculateCellButterfly(j, CHILD(0), DFG_reg(storage));
    load64_mr(M, entryOf(DFG_reg(storage), JSOrderedHashTable_iterationEntryIndex), DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
static void mapIterationEntryData(J *j, DFGNode *node, int32_t offset)
{
    DFG_OPERAND(storage, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch);
    const Reg s = DFG_reg(storage), r = DFG_reg(result);
    speculateCellButterfly(j, CHILD(0), s);
    load32_mr(M, entryOf(s, JSOrderedHashTable_iterationEntryIndex), r);
    loadMapEntryData(j, isOfMap(node), s, r, DFG_reg(scratch), r, offset);
    SELF(jsValueResult)(j, r, node);
}
NODE(MapIterationEntryKey) { mapIterationEntryData(j, node, 0); }
NODE(MapIterationEntryValue) { mapIterationEntryData(j, node, 1); }

/// --- an argument of this frame, or of a merged one with a count that nobody knows. opInfo: its number, `this` counts.
NODE(GetArgument)
{
    const InlineCallFrame *frame = node->origin.semantic.inlineCallFrame;
    const int32_t index = (int32_t)node->opInfo;
    int32_t start = CallFrameSlot_firstArgument;
    if (frame && frame->argumentsWithFixupCount > 1) {
        DFG_ASSERT(frame->argumentsWithFixup[1].technique == DisplacedInJSStack);
        start = frame->argumentsWithFixup[1].source.virtualReg;
    } else if (frame)
        start = -1;
    DFG_GPR_TEMPORARY(argumentCount);
    DFG_GPR_TEMPORARY(result);
    const Reg count = DFG_reg(argumentCount), r = DFG_reg(result);
    load32_mr(M, (Address){ callFrameRegister, (frame ? frame->argumentCountRegister : CallFrameSlot_argumentCountIncludingThis) * (int32_t)sizeof(JSValue) }, count);
    const Jump outOfBounds = branch32_cri(M, LessThanOrEqual, count, TrustedImm(index));
    load64_mr(M, (Address){ callFrameRegister, (start + index - 1) * (int32_t)sizeof(JSValue) }, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, outOfBounds);
    move_ir(M, TrustedImm((int64_t)ValueUndefined), r);
    Jump_link(M, done);
    SELF(jsValueResult)(j, r, node);
}
/// opInfo: the bit of the flag.
NODE(GetRegExpFlag)
{
    DFG_OPERAND(regExpObject, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(regExp);
    DFG_GPR_TEMPORARY(result);
    const Reg o = DFG_reg(regExpObject), t = DFG_reg(regExp), r = DFG_reg(result);
    speculateKind(j, CHILD(0), o);
    load64_mr(M, FIELD(o, RegExpObject, regExpAndFlags), t);
    and64_ir(M, TrustedImm(~(int64_t)RegExpObject_flagsMask), t);
    load16_mr(M, FIELD(t, RegExp, flags), r);
    test32_crir(M, NonZero, r, TrustedImm((int64_t)node->opInfo), r);
    SELF(unblessedBooleanResult)(j, r, node);
}
