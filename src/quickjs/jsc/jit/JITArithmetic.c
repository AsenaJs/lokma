/// The arithmetic of Baseline: + to >>>, unary minus, ++ and --, ToNumber, the comparisons by size and their jumps. After jit/JITArithmetic.cpp of JavaScriptCore, and op_to_number and op_to_numeric of
/// jit/JITOpcodes.cpp (two-clause BSD). The machine code of the operators is that of JITSnippets.c.
#include "AssemblyHelpers.h"
#include "JITMathICHolder.h"
#include "JITMathICWanted.h"
#include "JITSnippets.h"
#include "AssemblerBuffer.h"
#include "layout.h"
#include <assert.h>
#include <stdlib.h>

#define OPERAND(n) (i->operands[n])
#define EMIT(name) void JIT_emit_op_##name(JIT *jit, const JSInstruction *i)
#define EMIT_SLOW(name) void JIT_emitSlow_op_##name(JIT *jit, const JSInstruction *i)
static Imm imm(int64_t value) { return TrustedImm(value); }
enum { maxExponentForIntegerMathPow = 1000, fpRegT0 = firstFPRIndex, fpRegT1, fpRegT2 };

static bool isOwnConstant(JIT *jit, VirtualRegister r)
{
    if (!VirtualRegister_isConstant(r))
        return false;
    const uint8_t *all = jit->unlinkedCodeBlock->constantsSourceCodeRepresentation;
    return !all || all[VirtualRegister_toConstantIndex(r)] != SourceCodeRepresentation_LinkTimeConstant;
}
static int32_t getOperandConstantInt(JIT *jit, VirtualRegister r) { return JSValue_asInt32(JIT_getConstantOperand(jit, r)); }
static bool isOperandConstantDouble(JIT *jit, VirtualRegister r) { return isOwnConstant(jit, r) && JSValue_isDouble(JIT_getConstantOperand(jit, r)); }
/// The text of one letter that the constant is, or NULL.
static const StringImpl *getOperandConstantChar(JIT *jit, VirtualRegister r)
{
    if (!isOwnConstant(jit, r))
        return NULL;
    JSValue value = JIT_getConstantOperand(jit, r);
    if (!JSValue_isCell(value) || JSValue_asCell(value)->type != StringType)
        return NULL;
    uintptr_t fiber = ((const JSString *)(const void *)JSValue_asCell(value))->fiber;
    if (fiber & isRopeInPointer)
        return NULL;
    const StringImpl *impl = (const StringImpl *)fiber;
    return impl->length == 1 ? impl : NULL;
}
static int32_t firstLetter(const StringImpl *impl)
{
    return impl->hashAndFlags & StringImpl_flagIs8Bit ? *(const uint8_t *)impl->data : *(const uint16_t *)impl->data;
}
static void addSlowCaseIfNotInt(JIT *jit, GPRReg gpr) { JIT_addSlowCase(jit, branchIfNotInt32(jit->masm, gpr)); }
static void emitPutInt32(JIT *jit, VirtualRegister dst, GPRReg gpr)
{
    boxInt32(jit->masm, gpr, gpr);
    JIT_emitPutVirtualRegister(jit, dst, gpr);
}
static void emitPutBoolean(JIT *jit, VirtualRegister dst, GPRReg gpr)
{
    boxBoolean(jit->masm, gpr, gpr);
    JIT_emitPutVirtualRegister(jit, dst, gpr);
}
static void emitToSame(JIT *jit, VirtualRegister dst, VirtualRegister src, GPRReg gpr)
{
    if (src != dst)
        JIT_emitPutVirtualRegister(jit, dst, gpr);
    else
        JIT_noteVirtualRegisterIsInRegister(jit, dst, gpr);
}

/// What a comparison does with its answer: into a register of the bytecode, or a jump.
typedef struct Comparison { VirtualRegister dst, lhs, rhs; bool jumps; int32_t target; } Comparison;
static Comparison comparisonOf(JIT *jit, const JSInstruction *i, bool jumps)
{
    if (jumps)
        return (Comparison){ .lhs = OPERAND(0), .rhs = OPERAND(1), .jumps = true, .target = JIT_jumpTarget(jit, i) };
    return (Comparison){ .dst = OPERAND(0), .lhs = OPERAND(1), .rhs = OPERAND(2) };
}
static RelationalCondition commute(RelationalCondition cond)
{
    switch (cond) {
    case Above: return Below;
    case AboveOrEqual: return BelowOrEqual;
    case Below: return Above;
    case BelowOrEqual: return AboveOrEqual;
    case GreaterThan: return LessThan;
    case GreaterThanOrEqual: return LessThanOrEqual;
    case LessThan: return GreaterThan;
    case LessThanOrEqual: return GreaterThanOrEqual;
    case Equal:
    case NotEqual: return cond;
    }
    __builtin_trap();
}
static void emitCompareWithImm(JIT *jit, const Comparison *c, RelationalCondition cond, GPRReg left, int32_t right)
{
    if (c->jumps) {
        JIT_addJump(jit, branch32_cri(jit->masm, cond, left, ScriptImm(right)), c->target);
        return;
    }
    compare32_crir(jit->masm, cond, left, ScriptImm(right), left);
    emitPutBoolean(jit, c->dst, left);
}
static void emitCompareRegisters(JIT *jit, const Comparison *c, RelationalCondition cond, GPRReg left, GPRReg right)
{
    if (c->jumps) {
        JIT_addJump(jit, branch32_crr(jit->masm, cond, left, right), c->target);
        return;
    }
    compare32_crrr(jit->masm, cond, left, right, left);
    emitPutBoolean(jit, c->dst, left);
}

/// The one letter of a text of one letter; regT1 is overwritten.
static void emitLoadCharacterString(JIT *jit, GPRReg src, GPRReg dst)
{
    MacroAssembler *masm = jit->masm;
    JIT_addSlowCase(jit, branchIfNotString(masm, src));
    load64_mr(masm, (Address){ src, offsetof(JSString, fiber) }, dst);
    JIT_addSlowCase(jit, branchIfRopeStringImpl(masm, dst));
    JIT_addSlowCase(jit, branch32_cmi(masm, NotEqual, (Address){ dst, offsetof(StringImpl, length) }, imm(1)));
    load64_mr(masm, (Address){ dst, offsetof(StringImpl, data) }, regT1);
    Jump is16Bit = branchTest32_cmi(masm, Zero, (Address){ dst, offsetof(StringImpl, hashAndFlags) }, imm(StringImpl_flagIs8Bit));
    load8_mr(masm, (Address){ regT1, 0 }, dst);
    Jump done = MacroAssembler_jump(masm);
    JIT_link(jit, is16Bit);
    load16_mr(masm, (Address){ regT1, 0 }, dst);
    JIT_link(jit, done);
}
static bool handleConstantCharOperand(JIT *jit, const Comparison *c, VirtualRegister left, VirtualRegister right, RelationalCondition cond)
{
    const StringImpl *letter = getOperandConstantChar(jit, left);
    if (!letter)
        return false;
    JIT_emitGetVirtualRegister(jit, right, regT0);
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, regT0));
    emitLoadCharacterString(jit, regT0, regT0);
    emitCompareWithImm(jit, c, commute(cond), regT0, firstLetter(letter));
    return true;
}
static bool handleConstantIntOperand(JIT *jit, const Comparison *c, VirtualRegister left, VirtualRegister right, GPRReg rightGPR, RelationalCondition cond)
{
    if (!JIT_isOperandConstantInt(jit, left))
        return false;
    JIT_emitGetVirtualRegister(jit, right, rightGPR);
    addSlowCaseIfNotInt(jit, rightGPR);
    emitCompareWithImm(jit, c, commute(cond), rightGPR, getOperandConstantInt(jit, left));
    return true;
}
/// Inline: two whole numbers, one of them may be a constant, and a text of one letter with a constant of one letter.
static void emit_compareImpl(JIT *jit, const Comparison *c, RelationalCondition condition)
{
    if (handleConstantCharOperand(jit, c, c->lhs, c->rhs, condition) || handleConstantCharOperand(jit, c, c->rhs, c->lhs, commute(condition)))
        return;
    if (handleConstantIntOperand(jit, c, c->lhs, c->rhs, regT2, condition) || handleConstantIntOperand(jit, c, c->rhs, c->lhs, regT0, commute(condition)))
        return;
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { c->lhs, regT0 }, { c->rhs, regT2 } });
    addSlowCaseIfNotInt(jit, regT0);
    addSlowCaseIfNotInt(jit, regT2);
    emitCompareRegisters(jit, c, condition, regT0, regT2);
}

/// The slow way of a comparison: the question for doubles, the operation of C and what its answer means for the jump.
typedef struct SlowComparison { DoubleCondition condition; const void *operation; bool invert; } SlowComparison;
static void handleReturnValueGPR(JIT *jit, const Comparison *c, const SlowComparison *slow)
{
    if (c->jumps) {
        JIT_emitJumpSlowToHot(jit, branchTest32_crr(jit->masm, slow->invert ? Zero : NonZero, returnValueGPR, returnValueGPR), c->target);
        return;
    }
    boxBoolean(jit->masm, returnValueGPR, regT0);
    JIT_emitPutVirtualRegister(jit, c->dst, regT0);
}
static void emitDoubleCompare(JIT *jit, const JSInstruction *i, const Comparison *c, const SlowComparison *slow)
{
    if (c->jumps)
        JIT_emitJumpSlowToHot(jit, branchDouble_cff(jit->masm, slow->condition, fpRegT0, fpRegT1), c->target);
    else {
        compareDouble_cffr(jit->masm, slow->condition, fpRegT0, fpRegT1, regT0);
        emitPutBoolean(jit, c->dst, regT0);
    }
    JIT_emitJumpSlowToHot(jit, MacroAssembler_jump(jit->masm), i->size);
}
static void callComparison(JIT *jit, const SlowComparison *slow, GPRReg left, GPRReg right)
{
    JIT_callOperationAt(jit, slow->operation, true, operationCompareLess_exception, JIT_ARGUMENTS(JIT_argumentGlobalObject(), JIT_argument(left), JIT_argument(right)));
}
static bool handleConstantIntOperandSlow(JIT *jit, const JSInstruction *i, const Comparison *c, const SlowComparison *slow, VirtualRegister op, GPRReg gpr1, FPRReg fpr1, GPRReg gpr2, FPRReg fpr2)
{
    if (!JIT_isOperandConstantInt(jit, op))
        return false;
    MacroAssembler *masm = jit->masm;
    JIT_linkAllSlowCases(jit);
    Jump notNumber = branchIfNotNumber(masm, gpr2);
    unboxDouble(masm, gpr2, gpr2, fpr2);
    move32_ir(masm, ScriptImm(getOperandConstantInt(jit, op)), gpr1);
    convertInt32ToDouble_rf(masm, gpr1, fpr1);
    emitDoubleCompare(jit, i, c, slow);
    JIT_link(jit, notNumber);
    JIT_emitGetVirtualRegister(jit, op, gpr1);
    callComparison(jit, slow, regT0, regT2);
    handleReturnValueGPR(jit, c, slow);
    return true;
}
/// Inline too: a double with a constant whole number, and two doubles.
static void emit_compareSlowImpl(JIT *jit, const JSInstruction *i, bool jumps, SlowComparison slowComparison)
{
    MacroAssembler *masm = jit->masm;
    const Comparison comparison = comparisonOf(jit, i, jumps), *c = &comparison;
    const SlowComparison *slow = &slowComparison;
    if (getOperandConstantChar(jit, c->lhs) || getOperandConstantChar(jit, c->rhs)) {
        JIT_linkAllSlowCases(jit);
        JIT_emitGetVirtualRegister(jit, c->lhs, argumentGPR1);
        JIT_emitGetVirtualRegister(jit, c->rhs, argumentGPR2);
        callComparison(jit, slow, argumentGPR1, argumentGPR2);
        handleReturnValueGPR(jit, c, slow);
        return;
    }
    if (handleConstantIntOperandSlow(jit, i, c, slow, c->lhs, regT0, fpRegT0, regT2, fpRegT1) || handleConstantIntOperandSlow(jit, i, c, slow, c->rhs, regT2, fpRegT1, regT0, fpRegT0))
        return;
    JIT_linkSlowCase(jit);
    Jump leftNotNumber = branchIfNotNumber(masm, regT0), rightNotNumber = branchIfNotNumber(masm, regT2), rightInt32 = branchIfInt32(masm, regT2);
    unboxDouble(masm, regT0, regT0, fpRegT0);
    unboxDouble(masm, regT2, regT2, fpRegT1);
    emitDoubleCompare(jit, i, c, slow);
    JIT_link(jit, leftNotNumber);
    JIT_link(jit, rightNotNumber);
    JIT_link(jit, rightInt32);
    JIT_linkSlowCase(jit);
    callComparison(jit, slow, regT0, regT2);
    handleReturnValueGPR(jit, c, slow);
}
_Static_assert(operationCompareLess_exception == operationCompareLessEq_exception && operationCompareLess_exception == operationCompareGreater_exception
    && operationCompareLess_exception == operationCompareGreaterEq_exception, "callComparison looks for the exception in one place");

/// name, jumps, question for whole numbers, for doubles, operation, whether its answer is turned round.
#define FOR_EACH_COMPARISON(V) \
    V(less, false, LessThan, DoubleLessThanAndOrdered, operationCompareLess, false) V(lesseq, false, LessThanOrEqual, DoubleLessThanOrEqualAndOrdered, operationCompareLessEq, false) \
    V(greater, false, GreaterThan, DoubleGreaterThanAndOrdered, operationCompareGreater, false) \
    V(greatereq, false, GreaterThanOrEqual, DoubleGreaterThanOrEqualAndOrdered, operationCompareGreaterEq, false) \
    V(jless, true, LessThan, DoubleLessThanAndOrdered, operationCompareLess, false) V(jlesseq, true, LessThanOrEqual, DoubleLessThanOrEqualAndOrdered, operationCompareLessEq, false) \
    V(jgreater, true, GreaterThan, DoubleGreaterThanAndOrdered, operationCompareGreater, false) \
    V(jgreatereq, true, GreaterThanOrEqual, DoubleGreaterThanOrEqualAndOrdered, operationCompareGreaterEq, false) \
    V(jnless, true, GreaterThanOrEqual, DoubleGreaterThanOrEqualOrUnordered, operationCompareLess, true) \
    V(jnlesseq, true, GreaterThan, DoubleGreaterThanOrUnordered, operationCompareLessEq, true) \
    V(jngreater, true, LessThanOrEqual, DoubleLessThanOrEqualOrUnordered, operationCompareGreater, true) \
    V(jngreatereq, true, LessThan, DoubleLessThanOrUnordered, operationCompareGreaterEq, true)
#define ONE(name, jumps, condition, doubleCondition, operation, invert) \
    EMIT(name) \
    { \
        Comparison c = comparisonOf(jit, i, jumps); \
        emit_compareImpl(jit, &c, condition); \
    } \
    EMIT_SLOW(name) { emit_compareSlowImpl(jit, i, jumps, (SlowComparison){ doubleCondition, (const void *)(uintptr_t)operation, invert }); }
FOR_EACH_COMPARISON(ONE)
#undef ONE

/// Both sides are whole numbers of 32 bits: the program that writes the bytecode has seen to it.
static void emit_compareUnsigned(JIT *jit, const JSInstruction *i, bool jumps, RelationalCondition condition)
{
    Comparison c = comparisonOf(jit, i, jumps);
    if (JIT_isOperandConstantInt(jit, c.rhs)) {
        JIT_emitGetVirtualRegister(jit, c.lhs, regT0);
        emitCompareWithImm(jit, &c, condition, regT0, getOperandConstantInt(jit, c.rhs));
    } else if (JIT_isOperandConstantInt(jit, c.lhs)) {
        JIT_emitGetVirtualRegister(jit, c.rhs, regT0);
        emitCompareWithImm(jit, &c, commute(condition), regT0, getOperandConstantInt(jit, c.lhs));
    } else {
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { c.lhs, regT0 }, { c.rhs, regT1 } });
        emitCompareRegisters(jit, &c, condition, regT0, regT1);
    }
}
EMIT(below) { emit_compareUnsigned(jit, i, false, Below); }
EMIT(beloweq) { emit_compareUnsigned(jit, i, false, BelowOrEqual); }
EMIT(jbelow) { emit_compareUnsigned(jit, i, true, Below); }
EMIT(jbeloweq) { emit_compareUnsigned(jit, i, true, BelowOrEqual); }

EMIT(unsigned)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    addSlowCaseIfNotInt(jit, regT0);
    JIT_addSlowCase(jit, branch32_cri(jit->masm, LessThan, regT0, imm(0)));
    emitPutInt32(jit, OPERAND(0), regT0);
}
EMIT(inc)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    addSlowCaseIfNotInt(jit, regT0);
    JIT_addSlowCase(jit, branchAdd32_cir(jit->masm, Overflow, imm(1), regT0));
    emitPutInt32(jit, OPERAND(0), regT0);
}
EMIT(dec)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    addSlowCaseIfNotInt(jit, regT0);
    JIT_addSlowCase(jit, branchSub32_cir(jit->masm, Overflow, imm(1), regT0));
    emitPutInt32(jit, OPERAND(0), regT0);
}
EMIT(bitnot)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    addSlowCaseIfNotInt(jit, regT0);
    not32_r(jit->masm, regT0);
    emitPutInt32(jit, OPERAND(0), regT0);
}

/// The kinds of the operand of an instruction with one, where the profile notes them.
enum { observedNumberBits = ObservedType_TypeNumber << ArithProfile_argObservedTypeShift, observedNonNumberBits = ObservedType_TypeNonNumber << ArithProfile_argObservedTypeShift };
static ArithProfile *unaryArithProfile(JIT *jit, int32_t index) { return &jit->unlinkedCodeBlock->unaryArithProfiles[index]; }
static ArithProfile *binaryArithProfile(JIT *jit, int32_t index) { return &jit->unlinkedCodeBlock->binaryArithProfiles[index]; }
EMIT(to_number)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump isInt32 = branchIfInt32(jit->masm, regT0);
    JIT_addSlowCase(jit, branchIfNotNumber(jit->masm, regT0));
    if (jit->shouldEmitProfiling)
        ArithProfile_emitUnconditionalSet(jit->masm, unaryArithProfile(jit, OPERAND(2)), observedNumberBits);
    JIT_link(jit, isInt32);
    emitToSame(jit, OPERAND(0), OPERAND(1), regT0);
}
EMIT(to_numeric)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump isInt32 = branchIfInt32(masm, regT0), isNotCell = branchIfNotCell(masm, regT0);
    JIT_addSlowCase(jit, branchIfNotType(masm, regT0, HeapBigIntType, HeapBigIntType));
    if (jit->shouldEmitProfiling)
        move32_ir(masm, imm(observedNonNumberBits), regT5);
    Jump isBigInt = MacroAssembler_jump(masm);
    JIT_link(jit, isNotCell);
    JIT_addSlowCase(jit, branchIfNotNumber(masm, regT0));
    if (jit->shouldEmitProfiling)
        move32_ir(masm, imm(observedNumberBits), regT5);
    JIT_link(jit, isBigInt);
    if (jit->shouldEmitProfiling)
        or16_ra(masm, regT5, (AbsoluteAddress){ unaryArithProfile(jit, OPERAND(2)) });
    JIT_link(jit, isInt32);
    emitToSame(jit, OPERAND(0), OPERAND(1), regT0);
}

static bool supportsFloatingPointRounding(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    return CPUFeatures_supported() & CPU_SSE4_1;
#else
    return true;
#endif
}
static bool emitModByPowerOfTwoConstant(JIT *jit, const JSInstruction *i)
{
    MacroAssembler *masm = jit->masm;
    VirtualRegister op2 = OPERAND(2);
    bool isInt = JIT_isOperandConstantInt(jit, op2);
    if (!supportsFloatingPointRounding() || (!isInt && !isOperandConstantDouble(jit, op2)))
        return false;
    double divisor = powerOfTwoDivisorForDoubleMod(isInt ? getOperandConstantInt(jit, op2) : JSValue_asDouble(JIT_getConstantOperand(jit, op2)));
    if (!divisor)
        return false;

    JumpList done = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    if (divisor > 0x1p31)
        JumpList_append(masm, &done, branchIfInt32(masm, regT0));
    else {
        Jump notInt32 = branchIfNotInt32(masm, regT0);
        int32_t mask = (int32_t)(divisor - 1);
        if (mask) {
            if (mask == 1)
                urshift32_rir(masm, regT0, imm(31), regT1);
            else {
                rshift32_rir(masm, regT0, imm(31), regT1);
                and32_ir(masm, imm(mask), regT1);
            }
            add32_rrr(masm, regT0, regT1, regT2);
            and32_ir(masm, imm(mask), regT2);
            sub32_rrr(masm, regT2, regT1, regT2);
            boxInt32(masm, regT2, regT2);
        } else
            move_rr(masm, numberTagRegister, regT2);
        xor32_irr(masm, imm(INT32_MIN), regT0, regT1);
        moveValue(masm, JSValue_fromDouble(-0.0), regT0, HaveTagRegisters);
        and32_ir(masm, imm(INT32_MIN | mask), regT1);
        moveConditionally32_crirrr(masm, NotEqual, regT1, imm(0), regT2, regT0, regT0);
        JumpList_append(masm, &done, MacroAssembler_jump(masm));
        JIT_link(jit, notInt32);
    }
    JIT_addSlowCase(jit, branchIfNotNumber(masm, regT0));
    unboxDouble(masm, regT0, regT1, fpRegT0);
    emitDoubleModByPowerOfTwoIgnoringSignOfZero(masm, fpRegT0, divisor, fpRegT1, fpRegT2);
    moveDoubleTo64_fr(masm, fpRegT1, regT3);
    and64_ir(masm, imm(INT64_MIN), regT1);
    or64_rr(masm, regT1, regT3);
    truncateDoubleToInt32_fr(masm, fpRegT1, regT2);
    convertInt32ToDouble_rf(masm, regT2, fpRegT2);
    moveDoubleTo64_fr(masm, fpRegT2, regT1);
    boxInt32(masm, regT2, regT2);
    sub64_rrr(masm, regT3, numberTagRegister, regT0);
    moveConditionally64_crrrrr(masm, Equal, regT3, regT1, regT2, regT0, regT0);
    JIT_linkList(jit, &done);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    return true;
}
EMIT(mod)
{
    MacroAssembler *masm = jit->masm;
    if (emitModByPowerOfTwoConstant(jit, i))
        return;
#if defined(__x86_64__) || defined(_M_X64)
    const GPRReg eax = regT0, edx = regT2, ecx = regT3;
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), regT4 }, { OPERAND(2), ecx } });
    addSlowCaseIfNotInt(jit, regT4);
    addSlowCaseIfNotInt(jit, ecx);
    move_rr(masm, regT4, eax);
    JIT_addSlowCase(jit, branchTest32_crr(masm, Zero, ecx, ecx));
    Jump denominatorNotNeg1 = branch32_cri(masm, NotEqual, ecx, imm(-1));
    JIT_addSlowCase(jit, branch32_cri(masm, Equal, eax, imm(INT32_MIN)));
    JIT_link(jit, denominatorNotNeg1);
    x86ConvertToDoubleWord32_rr(masm, eax, edx);
    x86Div32_rrr(masm, eax, edx, ecx);
    Jump numeratorPositive = branch32_cri(masm, GreaterThanOrEqual, regT4, imm(0));
    JIT_addSlowCase(jit, branchTest32_crr(masm, Zero, edx, edx));
    JIT_link(jit, numeratorPositive);
    boxInt32(masm, edx, eax);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), eax);
#else
    const GPRReg dividend = regT0, divisor = regT2, remainder = regT4;
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), dividend }, { OPERAND(2), divisor } });
    addSlowCaseIfNotInt(jit, dividend);
    addSlowCaseIfNotInt(jit, divisor);
    JIT_addSlowCase(jit, branchTest32_crr(masm, Zero, divisor, divisor));
    div32_rrr(masm, dividend, divisor, remainder);
    multiplySub32_rrrr(masm, remainder, divisor, dividend, remainder);
    Jump numeratorPositive = branch32_cri(masm, GreaterThanOrEqual, dividend, imm(0)), nonZeroRemainder = branchTest32_crr(masm, NonZero, remainder, remainder);
    moveValue(masm, JSValue_fromDouble(-0.0), regT0, HaveTagRegisters);
    Jump done = MacroAssembler_jump(masm);
    JIT_link(jit, numeratorPositive);
    JIT_link(jit, nonZeroRemainder);
    boxInt32(masm, remainder, regT0);
    JIT_link(jit, done);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
#endif
}
EMIT(pow)
{
    MacroAssembler *masm = jit->masm;
    const GPRReg left = regT0, right = regT2, result = left, scratch = regT4;
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), left }, { OPERAND(2), right } });
    addSlowCaseIfNotInt(jit, right);
    JIT_addSlowCase(jit, branch32_cri(masm, LessThan, right, imm(0)));
    JIT_addSlowCase(jit, branch32_cri(masm, GreaterThan, right, imm(maxExponentForIntegerMathPow)));
    Jump leftNotInt = branchIfNotInt32(masm, left);
    convertInt32ToDouble_rf(masm, left, fpRegT0);
    Jump leftReady = MacroAssembler_jump(masm);
    JIT_link(jit, leftNotInt);
    JIT_addSlowCase(jit, branchIfNotNumber(masm, left));
    unboxDouble(masm, left, scratch, fpRegT0);
    JIT_link(jit, leftReady);
    move32_ir(masm, imm(1), scratch);
    convertInt32ToDouble_rf(masm, scratch, fpRegT1);
    Label loop = MacroAssembler_label(masm);
    Jump exponentIsEven = branchTest32_cri(masm, Zero, right, imm(1));
    mulDouble_ff(masm, fpRegT0, fpRegT1);
    JIT_link(jit, exponentIsEven);
    mulDouble_ff(masm, fpRegT0, fpRegT0);
    rshift32_ir(masm, imm(1), right);
    Jump_linkTo(masm, branchTest32_crr(masm, NonZero, right, right), loop);
    boxDouble(masm, fpRegT1, result);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), result);
}

static SnippetOperand operandOf(uint32_t resultType, GPRReg gpr) { return (SnippetOperand){ .gpr = gpr, .resultType = (uint8_t)resultType }; }
static void setConstInt32(SnippetOperand *o, int32_t value) { o->constant = Snippet_ConstInt32, o->int32Value = value; }
static void setConstDouble(SnippetOperand *o, double value) { o->constant = Snippet_ConstDouble, o->doubleValue = value; }
/// One side at most is a constant, so that the snippet has a register.
static void setConstants(JIT *jit, const JSInstruction *i, SnippetOperand *left, SnippetOperand *right, bool takesDoubles)
{
    VirtualRegister op1 = OPERAND(1), op2 = OPERAND(2);
    if (JIT_isOperandConstantInt(jit, op1))
        setConstInt32(left, getOperandConstantInt(jit, op1));
    else if (takesDoubles && isOperandConstantDouble(jit, op1))
        setConstDouble(left, JSValue_asDouble(JIT_getConstantOperand(jit, op1)));
    else if (JIT_isOperandConstantInt(jit, op2))
        setConstInt32(right, getOperandConstantInt(jit, op2));
    else if (takesDoubles && isOperandConstantDouble(jit, op2))
        setConstDouble(right, JSValue_asDouble(JIT_getConstantOperand(jit, op2)));
}
static void loadVariables(JIT *jit, const JSInstruction *i, bool leftIsConstant, GPRReg left, bool rightIsConstant, GPRReg right)
{
    if (leftIsConstant)
        JIT_emitGetVirtualRegister(jit, OPERAND(2), right);
    else if (rightIsConstant)
        JIT_emitGetVirtualRegister(jit, OPERAND(1), left);
    else
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), left }, { OPERAND(2), right } });
}
/// The operators without a cache: the snippet is written once, with left in regT0 and right in regT2.
static bool emitSnippet(JIT *jit, const JSInstruction *i, JITSnippetKind kind, int32_t operandTypes, ArithProfile *profile)
{
    const GPRReg left = regT0, right = regT2, scratch = regT4;
    JITBinaryGenerator gen = {
        .left = operandOf(operandTypes & 0xff, left), .right = operandOf((uint32_t)operandTypes >> 8 & 0xff, right), .result = left, .leftGPR = left, .rightGPR = right, .scratchGPR = scratch,
        .leftFPR = fpRegT0, .rightFPR = fpRegT1, .scratchFPR = fpRegT2,
    };
    setConstants(jit, i, &gen.left, &gen.right, kind == JITDivGenerator);
    loadVariables(jit, i, SnippetOperand_isConst(&gen.left), left, SnippetOperand_isConst(&gen.right), right);
    JITSnippet_generateFastPath(jit->masm, kind, &gen, profile, profile != NULL);
    if (!gen.didEmitFastPath)
        return false;
    JIT_linkList(jit, &gen.endJumpList);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), left);
    JIT_addSlowCases(jit, &gen.slowPathJumpList);
    return true;
}
enum { UNKNOWN_TYPES = ResultType_unknownType | ResultType_unknownType << 8 };
EMIT(bitand) { emitSnippet(jit, i, JITBitAndGenerator, OPERAND(4), NULL); }
EMIT(bitor) { emitSnippet(jit, i, JITBitOrGenerator, OPERAND(4), NULL); }
EMIT(bitxor) { emitSnippet(jit, i, JITBitXorGenerator, OPERAND(4), NULL); }
EMIT(lshift) { emitSnippet(jit, i, JITLeftShiftGenerator, UNKNOWN_TYPES, NULL); }
EMIT(rshift) { emitSnippet(jit, i, JITRightShiftGenerator, UNKNOWN_TYPES, NULL); }
EMIT(urshift) { emitSnippet(jit, i, JITUnsignedRightShiftGenerator, UNKNOWN_TYPES, NULL); }

extern SlowPathFunction slow_path_bitand, slow_path_bitor, slow_path_bitxor, slow_path_lshift, slow_path_div;
/// Doubles that become whole numbers of 32 bits, before C is asked. The usual way has left what is no constant in regT0 and regT2; it may be overwritten, for C loads its operands from the frame.
static void emitToInt32(JIT *jit, VirtualRegister operand, GPRReg gpr, JumpList *slowCases)
{
    MacroAssembler *masm = jit->masm;
    if (JIT_isOperandConstantInt(jit, operand)) {
        move32_ir(masm, imm(getOperandConstantInt(jit, operand)), gpr);
        return;
    }
    Jump isInt32 = branchIfInt32(masm, gpr);
    JumpList_append(masm, slowCases, branchIfNotNumber(masm, gpr));
    unboxDouble(masm, gpr, gpr, fpRegT0);
#if !defined(__x86_64__) && !defined(_M_X64)
    if (CPUFeatures_supported() & CPU_ARM64_JSCVT)
        convertDoubleToInt32UsingJavaScriptSemantics_fr(masm, fpRegT0, gpr);
    else
#endif
        JumpList_append(masm, slowCases, branchTruncateDoubleToInt32_fr(masm, fpRegT0, gpr, false));
    JIT_link(jit, isInt32);
}
typedef void Emit32(MacroAssembler *masm, GPRReg left, GPRReg right, GPRReg dest);
static void emitBitBinaryOpSlowPath(JIT *jit, const JSInstruction *i, Emit32 *operation, SlowPathFunction *slowPath)
{
    MacroAssembler *masm = jit->masm;
    JumpList slowCases = { 0 };
    JIT_linkAllSlowCases(jit);
    emitToInt32(jit, OPERAND(1), regT0, &slowCases);
    emitToInt32(jit, OPERAND(2), regT2, &slowCases);
    operation(masm, regT0, regT2, regT0);
    emitPutInt32(jit, OPERAND(0), regT0);
    Jump_linkTo(masm, MacroAssembler_jump(masm), JIT_fastPathResumePoint(jit));
    JIT_linkList(jit, &slowCases);
    JITSlowPathCall_call(masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), slowPath);
}
EMIT_SLOW(bitand) { emitBitBinaryOpSlowPath(jit, i, and32_rrr, slow_path_bitand); }
EMIT_SLOW(bitor) { emitBitBinaryOpSlowPath(jit, i, or32_rrr, slow_path_bitor); }
EMIT_SLOW(bitxor) { emitBitBinaryOpSlowPath(jit, i, xor32_rrr, slow_path_bitxor); }
EMIT_SLOW(lshift) { emitBitBinaryOpSlowPath(jit, i, lshift32_rrr, slow_path_lshift); }

EMIT(div)
{
    ArithProfile *profile = jit->shouldEmitProfiling ? binaryArithProfile(jit, OPERAND(3)) : NULL;
    if (!emitSnippet(jit, i, JITDivGenerator, OPERAND(4), profile))
        JITSlowPathCall_call(jit->masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), slow_path_div);
}

/// What the compile knows of a cache and the finished code does not need. On the arena.
typedef struct MathICPlan { MathICGenerationState state; BytecodeIndex bytecodeIndex; bool hasSlowPath; struct MathICNode *last, *cursor; } MathICPlan;
typedef struct MathICNode { JITMathIC ic; struct MathICNode *next; MathICPlan *plan; } MathICNode;
_Static_assert(!offsetof(MathICNode, ic), "a list begins with the address of a cache");

static JITMathIC **listOf(JIT *jit, MathICKind kind)
{
    switch (kind) {
    case MathIC_Add: return &jit->addICs;
    case MathIC_Sub: return &jit->subICs;
    case MathIC_Mul: return &jit->mulICs;
    case MathIC_Negate: return &jit->negICs;
    }
    __builtin_trap();
}
static MathICNode *addMathIC(JIT *jit, MathICKind kind, ArithProfile *profile)
{
    MathICNode *node = calloc(1, sizeof *node);
    if (!node)
        abort();
    node->ic.kind = (uint8_t)kind;
    node->ic.arithProfile = profile;
    node->plan = Arena_allocate(jit->arena, sizeof *node->plan);
    *node->plan = (MathICPlan){ .bytecodeIndex = jit->bytecodeIndex };
    MathICNode **first = (MathICNode **)(void *)listOf(jit, kind);
    if (*first) {
        (*first)->plan->last->next = node;
        (*first)->plan->last = node;
    } else {
        *first = node;
        node->plan->last = node->plan->cursor = node;
    }
    return node;
}
/// The slow pass goes through the instructions in the order of the main pass, so each question goes on where the one before stopped.
static MathICNode *mathICOf(JIT *jit, MathICKind kind)
{
    MathICPlan *list = ((MathICNode *)(void *)*listOf(jit, kind))->plan;
    while (list->cursor->plan->bytecodeIndex != jit->bytecodeIndex)
        list->cursor = list->cursor->next;
    return list->cursor;
}
static void finalizeList(JITMathIC *first, LinkBuffer *link)
{
    for (MathICNode *node = (MathICNode *)(void *)first; node; node = node->next) {
        if (node->plan->hasSlowPath)
            JITMathIC_finalizeInlineCode(&node->ic, &node->plan->state, link);
        node->plan = NULL;
    }
}
void JIT_finalizeMathICs(JIT *jit, LinkBuffer *link)
{
    finalizeList(jit->addICs, link);
    finalizeList(jit->subICs, link);
    finalizeList(jit->mulICs, link);
    finalizeList(jit->negICs, link);
}
void MathICHolder_destroy(VM *vm, JITMathIC *first)
{
    for (MathICNode *node = (MathICNode *)(void *)first, *next; node; node = next) {
        next = node->next;
        if (node->ic.code)
            ExecutableMemoryHandle_deref(vm, node->ic.code);
        free(node);
    }
}

/// The four operations of a kind: into the profile, without one, and the two that write the cache anew at their first call.
typedef struct MathICOperations { const void *profiled, *nonProfiled, *profiledRepatch, *repatch; } MathICOperations;
#define OPERATIONS(name) (MathICOperations){ (const void *)(uintptr_t)operation##name##Profiled, (const void *)(uintptr_t)operation##name, (const void *)(uintptr_t)operation##name##ProfiledOptimize, (const void *)(uintptr_t)operation##name##Optimize }
static MathICOperations operationsOf(MathICKind kind)
{
    switch (kind) {
    case MathIC_Add: return OPERATIONS(ValueAdd);
    case MathIC_Sub: return OPERATIONS(ValueSub);
    case MathIC_Mul: return OPERATIONS(ValueMul);
    case MathIC_Negate: return OPERATIONS(ArithNegate);
    }
    __builtin_trap();
}
static JITSnippetKind snippetKindOf(MathICKind kind)
{
    switch (kind) {
    case MathIC_Add: return JITAddGenerator;
    case MathIC_Sub: return JITSubGenerator;
    case MathIC_Mul: return JITMulGenerator;
    case MathIC_Negate: return JITNegGenerator;
    }
    __builtin_trap();
}
/// The result is in returnValueGPR. The label is that of the address of the operation, which the cache can replace.
static Call callMathOperation(JIT *jit, const JITMathIC *ic, const void *operation, const void *last)
{
    EmitArg arguments[4];
    uint32_t count = 0;
    arguments[count++] = JIT_argumentGlobalObject();
    arguments[count++] = JIT_argument(argumentGPR1);
    if (ic->kind != MathIC_Negate)
        arguments[count++] = JIT_argument(argumentGPR2);
    if (last)
        arguments[count++] = JIT_argumentPtr(last);
    setupArguments(jit->masm, count, arguments);
    JIT_updateTopCallFrame(jit);
    Call call = MacroAssembler_moveWithPatch(jit->masm, (uint64_t)(uintptr_t)operation, scratchRegister);
    call_r(jit->masm, scratchRegister);
    JIT_exceptionCheckAt(jit, branchTest64_crr(jit->masm, NonZero, returnValueGPR2, returnValueGPR2));
    return call;
}
_Static_assert(operationValueAdd_exception == ExceptionPlace_InSecond && operationValueMulOptimize_exception == ExceptionPlace_InSecond && operationArithNegateProfiled_exception == ExceptionPlace_InSecond,
    "callMathOperation looks there");

static void emitMathICFast(JIT *jit, const JSInstruction *i, MathICKind kind)
{
    MacroAssembler *masm = jit->masm;
    bool isNegate = kind == MathIC_Negate;
    ArithProfile *profile = isNegate ? unaryArithProfile(jit, OPERAND(2)) : binaryArithProfile(jit, OPERAND(3));
    MathICNode *node = addMathIC(jit, kind, profile);
    JITMathIC *ic = &node->ic;
    const GPRReg left = argumentGPR1, right = argumentGPR2;
    GPRReg result = returnValueGPR;
    if (isNegate) {
        ic->left = operandOf(OPERAND(3) & 0xff, left);
        ic->right = operandOf(ResultType_unknownType, InvalidReg);
        ic->scratch = argumentGPR0;
        result = left;
        JIT_emitGetVirtualRegister(jit, OPERAND(1), left);
    } else {
        JITSnippetKind snippet = snippetKindOf(kind);
        ic->left = operandOf(OPERAND(4) & 0xff, left);
        ic->right = operandOf((uint32_t)OPERAND(4) >> 8 & 0xff, right);
        ic->scratch = regT5;
        ic->leftFPR = fpRegT0, ic->rightFPR = fpRegT1, ic->scratchFPR = InvalidReg;
        setConstants(jit, i, &ic->left, &ic->right, false);
        loadVariables(jit, i, JITSnippet_isOperandValidConstant(snippet, &ic->left), left, JITSnippet_isOperandValidConstant(snippet, &ic->right), right);
    }
    ic->result = result;
    if (JITMathIC_generateInline(masm, ic, &node->plan->state, true, jit->shouldEmitProfiling)) {
        jit->linkedJumps++;
        node->plan->hasSlowPath = node->plan->state.slowPathJumps.size;
        JIT_addSlowCases(jit, &node->plan->state.slowPathJumps);
    } else {
        if (SnippetOperand_isConst(&ic->left))
            JIT_emitGetVirtualRegister(jit, OPERAND(1), left);
        else if (SnippetOperand_isConst(&ic->right))
            JIT_emitGetVirtualRegister(jit, OPERAND(2), right);
        MathICOperations operations = operationsOf(kind);
        callMathOperation(jit, ic, jit->shouldEmitProfiling ? operations.profiled : operations.nonProfiled, jit->shouldEmitProfiling ? profile : NULL);
        if (result != returnValueGPR)
            move_rr(masm, returnValueGPR, result);
    }
    JIT_emitPutVirtualRegister(jit, OPERAND(0), result);
}
static void emitMathICSlow(JIT *jit, const JSInstruction *i, MathICKind kind)
{
    JIT_linkAllSlowCases(jit);
    MathICNode *node = mathICOf(jit, kind);
    JITMathIC *ic = &node->ic;
    MathICGenerationState *state = &node->plan->state;
    state->slowPathStart = MacroAssembler_label(jit->masm);
    if (kind != MathIC_Negate) {
        JITSnippetKind snippet = snippetKindOf(kind);
        if (JITSnippet_isOperandValidConstant(snippet, &ic->left))
            JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR1);
        else if (JITSnippet_isOperandValidConstant(snippet, &ic->right))
            JIT_emitGetVirtualRegister(jit, OPERAND(2), argumentGPR2);
    }
    MathICOperations operations = operationsOf(kind);
    if (jit->shouldEmitProfiling)
        state->slowPathCall = state->shouldSlowPathRepatch ? callMathOperation(jit, ic, operations.profiledRepatch, ic) : callMathOperation(jit, ic, operations.profiled, ic->arithProfile);
    else
        state->slowPathCall = callMathOperation(jit, ic, operations.repatch, ic);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);
}
EMIT(add) { emitMathICFast(jit, i, MathIC_Add); }
EMIT(sub) { emitMathICFast(jit, i, MathIC_Sub); }
EMIT(mul) { emitMathICFast(jit, i, MathIC_Mul); }
EMIT(negate) { emitMathICFast(jit, i, MathIC_Negate); }
EMIT_SLOW(add) { emitMathICSlow(jit, i, MathIC_Add); }
EMIT_SLOW(sub) { emitMathICSlow(jit, i, MathIC_Sub); }
EMIT_SLOW(mul) { emitMathICSlow(jit, i, MathIC_Mul); }
EMIT_SLOW(negate) { emitMathICSlow(jit, i, MathIC_Negate); }
