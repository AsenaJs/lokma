/// The questions of Baseline whether two values are the same: ==, ===, with null and undefined, with a known cell, and their jumps. After the like-named functions of jit/JITOpcodes.cpp of
/// JavaScriptCore (two-clause BSD).
#include "baseline.h"
#include "AssemblerBuffer.h"
#include "AssemblyHelpers.h"
#include "layout.h"
#include <assert.h>

#define OPERAND(n) (i->operands[n])
#define EMIT(name) void JIT_emit_op_##name(JIT *jit, const JSInstruction *i)
#define EMIT_SLOW(name) void JIT_emitSlow_op_##name(JIT *jit, const JSInstruction *i)
static Imm imm(int64_t value) { return TrustedImm(value); }
static Address fieldOf(GPRReg cell, size_t offset) { return (Address){ cell, (int32_t)offset }; }
static void addSlow(JIT *jit, Jump jump) { JIT_addSlowCase(jit, jump); }
static void append(JIT *jit, JumpList *list, Jump jump) { JumpList_append(jit->masm, list, jump); }
static void emitPutBoolean(JIT *jit, VirtualRegister dst, GPRReg gpr)
{
    boxBoolean(jit->masm, gpr, gpr);
    JIT_emitPutVirtualRegister(jit, dst, gpr);
}
static void emitTurnUndefinedIntoNull(JIT *jit, GPRReg gpr) { and64_ir(jit->masm, imm(~(ValueUndefined ^ ValueNull)), gpr); }

/// document.all is for no program of ours, but the bit is asked as in JavaScriptCore: such an object is == null in its own realm only.
static void emitEqualsNull(JIT *jit, const JSInstruction *i, RelationalCondition cond)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump isImmediate = branchIfNotCell(masm, regT0);
    Jump isMasqueradesAsUndefined = branchTest8_cmi(masm, NonZero, fieldOf(regT0, offsetof(JSCell, flags)), imm(MasqueradesAsUndefined));
    move32_ir(masm, imm(cond == NotEqual), regT0);
    Jump wasNotMasqueradesAsUndefined = MacroAssembler_jump(masm);

    JIT_link(jit, isMasqueradesAsUndefined);
    emitLoadStructure(masm, regT0, regT2);
    JIT_loadGlobalObject(masm, regT0);
    load64_mr(masm, fieldOf(regT2, offsetof(Structure, realm)), regT2);
    compare64_crrr(masm, cond, regT0, regT2, regT0);
    Jump wasNotImmediate = MacroAssembler_jump(masm);

    JIT_link(jit, isImmediate);
    emitTurnUndefinedIntoNull(jit, regT0);
    compare64_crir(masm, cond, regT0, imm(ValueNull), regT0);

    JIT_link(jit, wasNotImmediate);
    JIT_link(jit, wasNotMasqueradesAsUndefined);
    emitPutBoolean(jit, OPERAND(0), regT0);
}
EMIT(eq_null) { emitEqualsNull(jit, i, Equal); }
EMIT(neq_null) { emitEqualsNull(jit, i, NotEqual); }
EMIT(jeq_null)
{
    MacroAssembler *masm = jit->masm;
    int32_t target = JIT_jumpTarget(jit, i);
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    Jump isImmediate = branchIfNotCell(masm, regT0);
    Jump isNotMasqueradesAsUndefined = branchTest8_cmi(masm, Zero, fieldOf(regT0, offsetof(JSCell, flags)), imm(MasqueradesAsUndefined));
    emitLoadStructure(masm, regT0, regT2);
    JIT_loadGlobalObject(masm, regT0);
    JIT_addJump(jit, branch64_cmr(masm, Equal, fieldOf(regT2, offsetof(Structure, realm)), regT0), target);
    Jump masqueradesGlobalObjectIsForeign = MacroAssembler_jump(masm);
    JIT_link(jit, isImmediate);
    emitTurnUndefinedIntoNull(jit, regT0);
    JIT_addJump(jit, branch64_cri(masm, Equal, regT0, imm(ValueNull)), target);
    JIT_link(jit, isNotMasqueradesAsUndefined);
    JIT_link(jit, masqueradesGlobalObjectIsForeign);
}
EMIT(jneq_null)
{
    MacroAssembler *masm = jit->masm;
    int32_t target = JIT_jumpTarget(jit, i);
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    Jump isImmediate = branchIfNotCell(masm, regT0);
    JIT_addJump(jit, branchTest8_cmi(masm, Zero, fieldOf(regT0, offsetof(JSCell, flags)), imm(MasqueradesAsUndefined)), target);
    emitLoadStructure(masm, regT0, regT2);
    JIT_loadGlobalObject(masm, regT0);
    JIT_addJump(jit, branch64_cmr(masm, NotEqual, fieldOf(regT2, offsetof(Structure, realm)), regT0), target);
    Jump wasNotImmediate = MacroAssembler_jump(masm);
    JIT_link(jit, isImmediate);
    emitTurnUndefinedIntoNull(jit, regT0);
    JIT_addJump(jit, branch64_cri(masm, NotEqual, regT0, imm(ValueNull)), target);
    JIT_link(jit, wasNotImmediate);
}
EMIT(jeq_ptr)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    JIT_loadCodeBlockConstant(jit, OPERAND(1), regT2);
    JIT_addJump(jit, branch64_crr(jit->masm, Equal, regT0, regT2), JIT_jumpTarget(jit, i));
}
EMIT(jneq_ptr)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    JIT_loadCodeBlockConstant(jit, OPERAND(1), regT2);
    Jump equal = branch64_crr(jit->masm, Equal, regT0, regT2);
    store8_im(jit->masm, imm(1), JIT_metadataAddress(jit, i, offsetof(OpJneqPtr_Metadata, hasJumped)));
    JIT_addJump(jit, MacroAssembler_jump(jit->masm), JIT_jumpTarget(jit, i));
    JIT_link(jit, equal);
}

/// == with `true` or `false` in the text of the program.
typedef struct BooleanLiteralEquality { VirtualRegister operand; bool literal, isSet; } BooleanLiteralEquality;
static bool isOperandConstantBoolean(JIT *jit, VirtualRegister r) { return JIT_isConstantOwnedByUnlinkedCodeBlock(jit, r) && JSValue_isBoolean(JIT_getConstantOperand(jit, r)); }
static BooleanLiteralEquality booleanLiteralEquality(JIT *jit, VirtualRegister lhs, VirtualRegister rhs)
{
    if (isOperandConstantBoolean(jit, rhs))
        return (BooleanLiteralEquality){ lhs, JIT_getConstantOperand(jit, rhs) == ValueTrue, true };
    if (isOperandConstantBoolean(jit, lhs))
        return (BooleanLiteralEquality){ rhs, JIT_getConstantOperand(jit, lhs) == ValueTrue, true };
    return (BooleanLiteralEquality){ .isSet = false };
}
static void addSlowCaseIfNotInts(JIT *jit, VirtualRegister lhs, VirtualRegister rhs)
{
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { lhs, regT0 }, { rhs, regT1 } });
    addSlow(jit, branchIfNotInt32(jit->masm, regT0));
    addSlow(jit, branchIfNotInt32(jit->masm, regT1));
}
static void compileOpEq(JIT *jit, const JSInstruction *i, bool isEq)
{
    BooleanLiteralEquality equality = booleanLiteralEquality(jit, OPERAND(1), OPERAND(2));
    if (equality.isSet) {
        JIT_emitGetVirtualRegister(jit, equality.operand, regT0);
        addSlow(jit, branchIfNotBoolean(jit->masm, regT0, regT2));
        if (equality.literal != isEq)
            xor64_ir(jit->masm, imm(1), regT0);
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
        return;
    }
    addSlowCaseIfNotInts(jit, OPERAND(1), OPERAND(2));
    compare32_crrr(jit->masm, isEq ? Equal : NotEqual, regT1, regT0, regT0);
    emitPutBoolean(jit, OPERAND(0), regT0);
}
static void compileOpEqJump(JIT *jit, const JSInstruction *i, bool isEq)
{
    int32_t target = JIT_jumpTarget(jit, i);
    BooleanLiteralEquality equality = booleanLiteralEquality(jit, OPERAND(0), OPERAND(1));
    if (equality.isSet) {
        int64_t jumpValue = equality.literal == isEq ? ValueTrue : ValueFalse;
        JIT_emitGetVirtualRegister(jit, equality.operand, regT0);
        JIT_addJump(jit, branch64_cri(jit->masm, Equal, regT0, imm(jumpValue)), target);
        addSlow(jit, branch64_cri(jit->masm, NotEqual, regT0, imm(jumpValue ^ 1)));
        return;
    }
    addSlowCaseIfNotInts(jit, OPERAND(0), OPERAND(1));
    JIT_addJump(jit, branch32_crr(jit->masm, isEq ? Equal : NotEqual, regT0, regT1), target);
}
/// The other side of a question with a literal goes into regT1. Else: jumps for a side that is no boolean.
static bool loadLiteralOrBranchIfNotBooleans(JIT *jit, VirtualRegister lhs, VirtualRegister rhs, JumpList *notBothBoolean)
{
    BooleanLiteralEquality equality = booleanLiteralEquality(jit, lhs, rhs);
    if (equality.isSet) {
        moveValue(jit->masm, equality.literal ? ValueTrue : ValueFalse, regT1, HaveTagRegisters);
        return true;
    }
    append(jit, notBothBoolean, branchIfNotBoolean(jit->masm, regT0, regT2));
    append(jit, notBothBoolean, branchIfNotBoolean(jit->masm, regT1, regT2));
    return false;
}
static void compileOpEqSlowCase(JIT *jit, const JSInstruction *i, bool isEq)
{
    MacroAssembler *masm = jit->masm;
    JumpList notBothBoolean = { 0 };
    JIT_linkAllSlowCases(jit);
    if (!loadLiteralOrBranchIfNotBooleans(jit, OPERAND(1), OPERAND(2), &notBothBoolean)) {
        compare64_crrr(masm, isEq ? Equal : NotEqual, regT0, regT1, regT0);
        emitPutBoolean(jit, OPERAND(0), regT0);
        JIT_emitJumpSlowToHot(jit, MacroAssembler_jump(masm), i->size);
        JIT_linkList(jit, &notBothBoolean);
    }
    JIT_callOperation(jit, operationCompareEq, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argument(regT1));
    if (!isEq)
        xor32_ir(masm, imm(1), returnValueGPR);
    emitPutBoolean(jit, OPERAND(0), returnValueGPR);
}
static void compileOpEqJumpSlowCase(JIT *jit, const JSInstruction *i, bool isEq)
{
    MacroAssembler *masm = jit->masm;
    int32_t target = JIT_jumpTarget(jit, i);
    JumpList notBothBoolean = { 0 };
    JIT_linkAllSlowCases(jit);
    if (!loadLiteralOrBranchIfNotBooleans(jit, OPERAND(0), OPERAND(1), &notBothBoolean)) {
        JIT_emitJumpSlowToHot(jit, branch64_crr(masm, isEq ? Equal : NotEqual, regT0, regT1), target);
        JIT_emitJumpSlowToHot(jit, MacroAssembler_jump(masm), i->size);
        JIT_linkList(jit, &notBothBoolean);
    }
    JIT_callOperation(jit, operationCompareEq, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argument(regT1));
    JIT_emitJumpSlowToHot(jit, branchTest32_crr(masm, isEq ? NonZero : Zero, returnValueGPR, returnValueGPR), target);
}
EMIT(eq) { compileOpEq(jit, i, true); }
EMIT(neq) { compileOpEq(jit, i, false); }
EMIT(jeq) { compileOpEqJump(jit, i, true); }
EMIT(jneq) { compileOpEqJump(jit, i, false); }
EMIT_SLOW(eq) { compileOpEqSlowCase(jit, i, true); }
EMIT_SLOW(neq) { compileOpEqSlowCase(jit, i, false); }
EMIT_SLOW(jeq) { compileOpEqJumpSlowCase(jit, i, true); }
EMIT_SLOW(jneq) { compileOpEqJumpSlowCase(jit, i, false); }

/// undefined, null, true, false: the same bits or not the same value. 0 is no such constant.
static JSValue tryGetBitwiseComparableConstant(JIT *jit, VirtualRegister src)
{
    if (!JIT_isConstantOwnedByUnlinkedCodeBlock(jit, src))
        return 0;
    JSValue value = JIT_getConstantOperand(jit, src);
    return JSValue_isUndefinedOrNull(value) || JSValue_isBoolean(value) ? value : 0;
}
static const StringImpl *tryGetAtomStringConstant(JIT *jit, VirtualRegister src)
{
    if (!JIT_isConstantOwnedByUnlinkedCodeBlock(jit, src))
        return NULL;
    JSValue value = JIT_getConstantOperand(jit, src);
    if (!JSValue_isCell(value) || !value || JSValue_asCell(value)->type != StringType)
        return NULL;
    uintptr_t fiber = ((const JSString *)(const void *)JSValue_asCell(value))->fiber;
    if (fiber & isRopeInPointer)
        return NULL;
    const StringImpl *impl = (const StringImpl *)fiber;
    return impl->hashAndFlags & StringImpl_flagIsAtom ? impl : NULL;
}
static bool mayBeCell(JIT *jit, VirtualRegister src) { return !VirtualRegister_isConstant(src) || JIT_isKnownCell(jit, src); }
static void addSlowCaseIfNotAtomStringImpl(JIT *jit, GPRReg string, GPRReg impl)
{
    JumpList notAtom = branchIfNotAtomStringImpl(jit->masm, string, impl, true);
    jit->linkedJumps++;
    JIT_addSlowCases(jit, &notAtom);
}
static Jump branchIfTypeAbove(JIT *jit, GPRReg cell) { return branch8_cmi(jit->masm, Above, fieldOf(cell, offsetof(JSCell, type)), imm(LastValueCompareCellType)); }
/// Both are cells whose text has to be looked at: slow unless both are atoms, whose letters come into regT2 and regT3.
static void emitLoadAtoms(JIT *jit)
{
    MacroAssembler *masm = jit->masm;
    addSlow(jit, branchIfNotString(masm, regT0));
    addSlow(jit, branchIfNotString(masm, regT1));
    load64_mr(masm, fieldOf(regT0, offsetof(JSString, fiber)), regT2);
    addSlowCaseIfNotAtomStringImpl(jit, regT0, regT2);
    load64_mr(masm, fieldOf(regT1, offsetof(JSString, fiber)), regT3);
    addSlowCaseIfNotAtomStringImpl(jit, regT1, regT3);
}
static void addSlowCaseIfDouble(JIT *jit, GPRReg gpr)
{
    Jump ok = branchIfInt32(jit->masm, gpr);
    addSlow(jit, branchIfNumber(jit->masm, gpr));
    JIT_link(jit, ok);
}
/// The side that is no constant is loaded and compared bit for bit.
static bool loadForBitwiseComparison(JIT *jit, VirtualRegister src1, VirtualRegister src2, GPRReg *operand, JSValue *value)
{
    if ((*value = tryGetBitwiseComparableConstant(jit, src1)))
        JIT_emitGetVirtualRegister(jit, src2, *operand = regT1);
    else if ((*value = tryGetBitwiseComparableConstant(jit, src2)))
        JIT_emitGetVirtualRegister(jit, src1, *operand = regT0);
    return *value;
}

static void emitStringConstantFastPath(JIT *jit, VirtualRegister dst, bool isEq, GPRReg string, GPRReg knownString, const StringImpl *impl)
{
    MacroAssembler *masm = jit->masm;
    JumpList fallThrough = { 0 };
    moveValue(masm, isEq ? ValueFalse : ValueTrue, regT2, HaveTagRegisters);
    Jump equal = branch64_crr(masm, Equal, string, knownString);
    append(jit, &fallThrough, branchIfNotCell(masm, string));
    append(jit, &fallThrough, branchIfNotString(masm, string));
    load64_mr(masm, fieldOf(string, offsetof(JSString, fiber)), regT5);
    addSlowCaseIfNotAtomStringImpl(jit, string, regT5);
    append(jit, &fallThrough, branch64_cri(masm, NotEqual, regT5, imm((int64_t)(intptr_t)impl)));
    JIT_link(jit, equal);
    moveValue(masm, isEq ? ValueTrue : ValueFalse, regT2, HaveTagRegisters);
    JIT_linkList(jit, &fallThrough);
    JIT_emitPutVirtualRegister(jit, dst, regT2);
}
static void compileOpStrictEq(JIT *jit, const JSInstruction *i, bool isEq)
{
    MacroAssembler *masm = jit->masm;
    VirtualRegister dst = OPERAND(0), src1 = OPERAND(1), src2 = OPERAND(2);
    RelationalCondition cond = isEq ? Equal : NotEqual;
    GPRReg operand;
    JSValue value;
    if (loadForBitwiseComparison(jit, src1, src2, &operand, &value)) {
        compare64_crir(masm, cond, operand, imm((int64_t)value), regT2);
        emitPutBoolean(jit, dst, regT2);
        return;
    }
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { src1, regT0 }, { src2, regT1 } });
    const StringImpl *impl;
    if ((impl = tryGetAtomStringConstant(jit, src1))) {
        emitStringConstantFastPath(jit, dst, isEq, regT1, regT0, impl);
        return;
    }
    if ((impl = tryGetAtomStringConstant(jit, src2))) {
        emitStringConstantFastPath(jit, dst, isEq, regT0, regT1, impl);
        return;
    }
    JumpList comparePointers = { 0 }, compareAtoms = { 0 };
    if (mayBeCell(jit, src1) && mayBeCell(jit, src2)) {
        or64_rrr(masm, regT1, regT0, regT2);
        Jump includesNonCell = branchIfNotCell(masm, regT2);
        append(jit, &comparePointers, branch64_crr(masm, Equal, regT0, regT1));
        append(jit, &comparePointers, branchIfTypeAbove(jit, regT0));
        append(jit, &comparePointers, branchIfTypeAbove(jit, regT1));
        emitLoadAtoms(jit);
        compare64_crrr(masm, cond, regT2, regT3, regT0);
        append(jit, &compareAtoms, MacroAssembler_jump(masm));
        JIT_link(jit, includesNonCell);
    }
    addSlowCaseIfDouble(jit, regT0);
    addSlowCaseIfDouble(jit, regT1);
    JIT_linkList(jit, &comparePointers);
    compare64_crrr(masm, cond, regT1, regT0, regT0);
    JIT_linkList(jit, &compareAtoms);
    emitPutBoolean(jit, dst, regT0);
}
EMIT(stricteq) { compileOpStrictEq(jit, i, true); }
EMIT(nstricteq) { compileOpStrictEq(jit, i, false); }

static void emitStringConstantJump(JIT *jit, int32_t target, bool isEq, GPRReg string, GPRReg knownString, const StringImpl *impl)
{
    MacroAssembler *masm = jit->masm;
    JumpList equal = { 0 }, different = { 0 };
    append(jit, &equal, branch64_crr(masm, Equal, string, knownString));
    append(jit, &different, branchIfNotCell(masm, string));
    append(jit, &different, branchIfNotString(masm, string));
    load64_mr(masm, fieldOf(string, offsetof(JSString, fiber)), regT2);
    addSlowCaseIfNotAtomStringImpl(jit, string, regT2);
    append(jit, isEq ? &equal : &different, branch64_cri(masm, isEq ? Equal : NotEqual, regT2, imm((int64_t)(intptr_t)impl)));
    JIT_addJumps(jit, isEq ? &equal : &different, target);
    JIT_linkList(jit, isEq ? &different : &equal);
}
static void compileOpStrictEqJump(JIT *jit, const JSInstruction *i, bool isEq)
{
    MacroAssembler *masm = jit->masm;
    VirtualRegister src1 = OPERAND(0), src2 = OPERAND(1);
    int32_t target = JIT_jumpTarget(jit, i);
    RelationalCondition cond = isEq ? Equal : NotEqual;
    GPRReg operand;
    JSValue value;
    if (loadForBitwiseComparison(jit, src1, src2, &operand, &value)) {
        JIT_addJump(jit, branch64_cri(masm, cond, operand, imm((int64_t)value)), target);
        return;
    }
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { src1, regT0 }, { src2, regT1 } });
    const StringImpl *impl;
    if ((impl = tryGetAtomStringConstant(jit, src1))) {
        emitStringConstantJump(jit, target, isEq, regT1, regT0, impl);
        return;
    }
    if ((impl = tryGetAtomStringConstant(jit, src2))) {
        emitStringConstantJump(jit, target, isEq, regT0, regT1, impl);
        return;
    }
    JumpList taken = { 0 }, notTaken = { 0 };
    JumpList *same = isEq ? &taken : &notTaken, *different = isEq ? &notTaken : &taken;
    if (mayBeCell(jit, src1) && mayBeCell(jit, src2)) {
        or64_rrr(masm, regT1, regT0, regT2);
        Jump includesNonCell = branchIfNotCell(masm, regT2);
        append(jit, same, branch64_crr(masm, Equal, regT1, regT0));
        append(jit, different, branchIfTypeAbove(jit, regT0));
        append(jit, different, branchIfTypeAbove(jit, regT1));
        emitLoadAtoms(jit);
        append(jit, same, branch64_crr(masm, Equal, regT2, regT3));
        append(jit, different, MacroAssembler_jump(masm));
        JIT_link(jit, includesNonCell);
    }
    addSlowCaseIfDouble(jit, regT0);
    addSlowCaseIfDouble(jit, regT1);
    JIT_addJump(jit, branch64_crr(masm, cond, regT1, regT0), target);
    JIT_linkList(jit, &notTaken);
    JIT_addJumps(jit, &taken, target);
}
static void compileOpStrictEqJumpSlowCase(JIT *jit, const JSInstruction *i, ResultCondition cond)
{
    JIT_linkAllSlowCases(jit);
    JIT_callOperation(jit, operationCompareStrictEq, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argument(regT1));
    JIT_emitJumpSlowToHot(jit, branchTest32_crr(jit->masm, cond, returnValueGPR, returnValueGPR), JIT_jumpTarget(jit, i));
}
EMIT(jstricteq) { compileOpStrictEqJump(jit, i, true); }
EMIT(jnstricteq) { compileOpStrictEqJump(jit, i, false); }
EMIT_SLOW(jstricteq) { compileOpStrictEqJumpSlowCase(jit, i, NonZero); }
EMIT_SLOW(jnstricteq) { compileOpStrictEqJumpSlowCase(jit, i, Zero); }
