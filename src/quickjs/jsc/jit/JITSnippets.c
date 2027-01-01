/// The usual ways of +, -, *, /, unary -, &, |, ^, <<, >> and >>> that Baseline, DFG and FTL share. After jit/JITAddGenerator, JITSubGenerator, JITMulGenerator, JITDivGenerator, JITNegGenerator,
/// JITBitAndGenerator, JITBitOrGenerator, JITBitXorGenerator, JITLeftShiftGenerator and JITRightShiftGenerator, and the code of bytecode/ArithProfile.cpp, of JavaScriptCore (two-clause BSD).
///
/// Every snippet has the same shape: two Int32, then one or two doubles, and a jump for all else. No operand is written before the last jump into the slow way, but where the result is an operand.
#include <math.h>
#include <string.h>
#include "JITSnippets.h"

enum {
    doubleResults = ObservedResults_Int32Overflow | ObservedResults_NegZeroDouble | ObservedResults_NonNegZeroDouble,
    allDoubleResults = doubleResults | ObservedResults_Int52Overflow,
};
static const uint64_t signBit = UINT64_C(1) << 63;
static uint64_t bitsOf(double d) { uint64_t bits; memcpy(&bits, &d, sizeof bits); return bits; }
static void demand(bool condition) { if (!condition) __builtin_trap(); }
static bool isAllSet(const ArithProfile *p, uint32_t mask) { return (ArithProfile_bits(p) & mask) == mask; }

bool ArithProfile_shouldEmitSetDouble(const ArithProfile *p) { return !isAllSet(p, allDoubleResults); }
bool ArithProfile_shouldEmitSetNonNumeric(const ArithProfile *p) { return !isAllSet(p, ObservedResults_NonNumeric); }
bool ArithProfile_shouldEmitSetHeapBigInt(const ArithProfile *p) { return !isAllSet(p, ObservedResults_HeapBigInt); }
void ArithProfile_emitUnconditionalSet(MacroAssembler *jit, ArithProfile *p, uint32_t mask) { or16_ia(jit, TrustedImm(mask), (AbsoluteAddress){ p }); }
void ArithProfile_emitSetDouble(MacroAssembler *jit, ArithProfile *p, GPRReg scratch)
{
    if (!ArithProfile_shouldEmitSetDouble(p))
        return;
#if defined(__x86_64__) || defined(_M_X64)
    (void)scratch;
    ArithProfile_emitUnconditionalSet(jit, p, allDoubleResults);
#else
    move32_ir(jit, TrustedImm(allDoubleResults), scratch);
    or16_ra(jit, scratch, (AbsoluteAddress){ p });
#endif
}
void ArithProfile_emitSetInt52OverflowIfNeeded(MacroAssembler *jit, ArithProfile *p, GPRReg doubleBits)
{
    const double overflowPoint = 0x1p51;
    JumpList inRange = { 0 };
    JumpList_append(jit, &inRange, branch64_cri(jit, Equal, doubleBits, TrustedImm((int64_t)bitsOf(-overflowPoint))));
    lshift64_ir(jit, TrustedImm(1), doubleBits);
    JumpList_append(jit, &inRange, branch64_cri(jit, Below, doubleBits, TrustedImm((int64_t)(bitsOf(overflowPoint) << 1))));
    ArithProfile_emitUnconditionalSet(jit, p, ObservedResults_Int52Overflow);
    JumpList_link(jit, &inRange);
}
void ArithProfile_emitSetNonNumeric(MacroAssembler *jit, ArithProfile *p)
{
    if (ArithProfile_shouldEmitSetNonNumeric(p))
        ArithProfile_emitUnconditionalSet(jit, p, ObservedResults_NonNumeric);
}
void ArithProfile_emitSetHeapBigInt(MacroAssembler *jit, ArithProfile *p)
{
    if (ArithProfile_shouldEmitSetHeapBigInt(p))
        ArithProfile_emitUnconditionalSet(jit, p, ObservedResults_HeapBigInt);
}
void ArithProfile_emitObserveResult(MacroAssembler *jit, ArithProfile *p, GPRReg value, GPRReg temp, TagRegistersMode mode)
{
    if (!ArithProfile_shouldEmitSetDouble(p) && !ArithProfile_shouldEmitSetNonNumeric(p) && !ArithProfile_shouldEmitSetHeapBigInt(p))
        return;
    JumpList done = { 0 }, nonNumeric = { 0 };
    JumpList_append(jit, &done, branchIfInt32_mode(jit, value, mode));
    Jump notDouble = branchIfNotNumber_mode(jit, value, mode);
    if (ArithProfile_shouldEmitSetDouble(p)) {
        if (!isAllSet(p, doubleResults))
            ArithProfile_emitUnconditionalSet(jit, p, doubleResults);
        if (!ArithProfile_didObserve(p, ObservedResults_Int52Overflow)) {
            if (mode == DoNotHaveTagRegisters) {
                move_ir(jit, TrustedImm((int64_t)NumberTag), temp);
                add64_rr(jit, value, temp);
            } else
                add64_rrr(jit, numberTagRegister, value, temp);
            ArithProfile_emitSetInt52OverflowIfNeeded(jit, p, temp);
        }
    }
    JumpList_append(jit, &done, MacroAssembler_jump(jit));
    Jump_link(jit, notDouble);
    JumpList_append(jit, &nonNumeric, branchIfNotCell_mode(jit, value, mode));
    JumpList_append(jit, &nonNumeric, branchIfNotType(jit, value, HeapBigIntType, HeapBigIntType));
    ArithProfile_emitSetHeapBigInt(jit, p);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));
    JumpList_link(jit, &nonNumeric);
    ArithProfile_emitSetNonNumeric(jit, p);
    JumpList_link(jit, &done);
}

bool safeReciprocalForDivByConst(double constant, double *reciprocal)
{
    int exponent;
    if (!constant || !isnormal(constant) || frexp(constant, &exponent) != 0.5)
        return false;
    exponent -= 1;
    if (exponent == 1023)
        return false;
    *reciprocal = ldexp(1, -exponent);
    return true;
}

bool JITSnippet_isOperandValidConstant(JITSnippetKind kind, const SnippetOperand *operand)
{
    switch (kind) {
    case JITAddGenerator: case JITMulGenerator:
        return SnippetOperand_isPositiveConstInt32(operand);
    case JITDivGenerator:
        return SnippetOperand_isConst(operand);
    case JITBitAndGenerator: case JITBitOrGenerator: case JITBitXorGenerator: case JITLeftShiftGenerator: case JITRightShiftGenerator: case JITUnsignedRightShiftGenerator:
        return SnippetOperand_isConstInt32(operand);
    case JITSubGenerator: case JITNegGenerator:
        return false;
    }
    __builtin_trap();
}

/// The way of two doubles out of all pairs with at least one double. It arrives with the left side as a double in leftFPR and the right one in rightFPR.
static void loadDoubles(MacroAssembler *jit, JITBinaryGenerator *gen, Jump leftNotInt, Jump rightNotInt)
{
    JumpList *slow = &gen->slowPathJumpList;
    Jump_link(jit, leftNotInt);
    if (!SnippetOperand_definitelyIsNumber(&gen->left))
        JumpList_append(jit, slow, branchIfNotNumber(jit, gen->leftGPR));
    if (!SnippetOperand_definitelyIsNumber(&gen->right))
        JumpList_append(jit, slow, branchIfNotNumber(jit, gen->rightGPR));
    unboxDouble(jit, gen->leftGPR, gen->scratchGPR, gen->leftFPR);
    Jump rightIsDouble = branchIfNotInt32(jit, gen->rightGPR);
    convertInt32ToDouble_rf(jit, gen->rightGPR, gen->rightFPR);
    Jump rightWasInteger = MacroAssembler_jump(jit);

    Jump_link(jit, rightNotInt);
    if (!SnippetOperand_definitelyIsNumber(&gen->right))
        JumpList_append(jit, slow, branchIfNotNumber(jit, gen->rightGPR));
    convertInt32ToDouble_rf(jit, gen->leftGPR, gen->leftFPR);

    Jump_link(jit, rightIsDouble);
    unboxDouble(jit, gen->rightGPR, gen->scratchGPR, gen->rightFPR);
    Jump_link(jit, rightWasInteger);
}
/// The same for one variable and a constant whole number, which goes to rightFPR whichever side it stands on: + and * do not care.
static void loadDoubleAndConstant(MacroAssembler *jit, JITBinaryGenerator *gen, Jump notInt32, GPRReg var, const SnippetOperand *varOperand, int32_t constant)
{
    Jump_link(jit, notInt32);
    if (!SnippetOperand_definitelyIsNumber(varOperand))
        JumpList_append(jit, &gen->slowPathJumpList, branchIfNotNumber(jit, var));
    unboxDouble(jit, var, gen->scratchGPR, gen->leftFPR);
    move32_ir(jit, ScriptImm(constant), gen->scratchGPR);
    convertInt32ToDouble_rf(jit, gen->scratchGPR, gen->rightFPR);
}
static void unboxBothDoubles(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow)
{
    demand(gen->leftGPR != InvalidReg && gen->rightGPR != InvalidReg);
    JumpList_append(jit, slow, unboxDoubleOrBranchIfNotDouble(jit, gen->leftGPR, gen->scratchGPR, gen->leftFPR));
    JumpList_append(jit, slow, unboxDoubleOrBranchIfNotDouble(jit, gen->rightGPR, gen->scratchGPR, gen->rightFPR));
}

static void demandScratch(const JITBinaryGenerator *gen)
{
    demand(gen->scratchGPR != InvalidReg && gen->scratchGPR != gen->leftGPR && gen->scratchGPR != gen->rightGPR);
}
static void demandOneVariable(const JITBinaryGenerator *gen) { demand(!SnippetOperand_isConstInt32(&gen->left) || !SnippetOperand_isConstInt32(&gen->right)); }

static JITMathICInlineResult generateInlineAdd(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow, uint32_t lhs, uint32_t rhs)
{
    bool leftConst = SnippetOperand_isConstInt32(&gen->left), rightConst = SnippetOperand_isConstInt32(&gen->right);
    if (lhs == ObservedType_TypeNumber && rhs == ObservedType_TypeNumber && !SnippetOperand_isConst(&gen->left) && !SnippetOperand_isConst(&gen->right)) {
        unboxBothDoubles(jit, gen, slow);
        addDouble_ff(jit, gen->rightFPR, gen->leftFPR);
        boxDouble(jit, gen->leftFPR, gen->result);
        return GeneratedFastPath;
    }
    if ((lhs == ObservedType_TypeInt32 || leftConst) && (rhs == ObservedType_TypeInt32 || rightConst)) {
        demandOneVariable(gen);
        if (!leftConst)
            JumpList_append(jit, slow, branchIfNotInt32(jit, gen->leftGPR));
        if (!rightConst)
            JumpList_append(jit, slow, branchIfNotInt32(jit, gen->rightGPR));
        GPRReg scratch = gen->scratchGPR;
        if (leftConst || rightConst) {
            GPRReg var = leftConst ? gen->rightGPR : gen->leftGPR;
            if (var != gen->result)
                scratch = gen->result;
            JumpList_append(jit, slow, branchAdd32_crir(jit, Overflow, var, ScriptImm(leftConst ? gen->left.int32Value : gen->right.int32Value), scratch));
        } else {
            if (gen->leftGPR != gen->result && gen->rightGPR != gen->result)
                scratch = gen->result;
            JumpList_append(jit, slow, branchAdd32_crrr(jit, Overflow, gen->rightGPR, gen->leftGPR, scratch));
        }
        boxInt32(jit, scratch, gen->result);
        return GeneratedFastPath;
    }
    return GenerateFullSnippet;
}
static void emitDoubleResult(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    if (profile && shouldEmitProfiling)
        ArithProfile_emitSetDouble(jit, profile, gen->scratchGPR);
    boxDouble(jit, gen->leftFPR, gen->result);
    gen->didEmitFastPath = true;
}
static void generateAdd(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    demandScratch(gen);
    demandOneVariable(gen);
    if (!SnippetOperand_mightBeNumber(&gen->left) || !SnippetOperand_mightBeNumber(&gen->right))
        return;
    bool leftConst = SnippetOperand_isConstInt32(&gen->left);
    GPRReg scratch = gen->scratchGPR;
    if (leftConst || SnippetOperand_isConstInt32(&gen->right)) {
        GPRReg var = leftConst ? gen->rightGPR : gen->leftGPR;
        int32_t constant = leftConst ? gen->left.int32Value : gen->right.int32Value;
        Jump notInt32 = branchIfNotInt32(jit, var);
        if (var != gen->result)
            scratch = gen->result;
        JumpList_append(jit, &gen->slowPathJumpList, branchAdd32_crir(jit, Overflow, var, ScriptImm(constant), scratch));
        boxInt32(jit, scratch, gen->result);
        JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
        loadDoubleAndConstant(jit, gen, notInt32, var, leftConst ? &gen->right : &gen->left, constant);
    } else {
        Jump leftNotInt = branchIfNotInt32(jit, gen->leftGPR), rightNotInt = branchIfNotInt32(jit, gen->rightGPR);
        if (gen->leftGPR != gen->result && gen->rightGPR != gen->result)
            scratch = gen->result;
        JumpList_append(jit, &gen->slowPathJumpList, branchAdd32_crrr(jit, Overflow, gen->rightGPR, gen->leftGPR, scratch));
        boxInt32(jit, scratch, gen->result);
        JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
        loadDoubles(jit, gen, leftNotInt, rightNotInt);
    }
    addDouble_ff(jit, gen->rightFPR, gen->leftFPR);
    emitDoubleResult(jit, gen, profile, shouldEmitProfiling);
}

static Jump subtractInt32(MacroAssembler *jit, JITBinaryGenerator *gen)
{
#if defined(__x86_64__) || defined(_M_X64)
    move_rr(jit, gen->leftGPR, gen->scratchGPR);
    return branchSub32_crr(jit, Overflow, gen->rightGPR, gen->scratchGPR);
#else
    return branchSub32_crrr(jit, Overflow, gen->leftGPR, gen->rightGPR, gen->scratchGPR);
#endif
}
static JITMathICInlineResult generateInlineSub(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow, uint32_t lhs, uint32_t rhs)
{
    if (lhs == ObservedType_TypeNumber && rhs == ObservedType_TypeNumber) {
        unboxBothDoubles(jit, gen, slow);
        subDouble_ff(jit, gen->rightFPR, gen->leftFPR);
        boxDouble(jit, gen->leftFPR, gen->result);
        return GeneratedFastPath;
    }
    if (lhs == ObservedType_TypeInt32 && rhs == ObservedType_TypeInt32) {
        demandOneVariable(gen);
        JumpList_append(jit, slow, branchIfNotInt32(jit, gen->leftGPR));
        JumpList_append(jit, slow, branchIfNotInt32(jit, gen->rightGPR));
        JumpList_append(jit, slow, subtractInt32(jit, gen));
        boxInt32(jit, gen->scratchGPR, gen->result);
        return GeneratedFastPath;
    }
    return GenerateFullSnippet;
}
static void generateSub(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    demandScratch(gen);
    Jump leftNotInt = branchIfNotInt32(jit, gen->leftGPR), rightNotInt = branchIfNotInt32(jit, gen->rightGPR);
    JumpList_append(jit, &gen->slowPathJumpList, subtractInt32(jit, gen));
    boxInt32(jit, gen->scratchGPR, gen->result);
    JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
    loadDoubles(jit, gen, leftNotInt, rightNotInt);
    subDouble_ff(jit, gen->rightFPR, gen->leftFPR);
    emitDoubleResult(jit, gen, profile, shouldEmitProfiling);
}

/// Two variables that give 0 go the slow way: one of them may have been negative, and the result is -0 then. A positive constant times an Int32 is never -0.
static void multiplyInt32(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow)
{
    JumpList_append(jit, slow, branchMul32_crrr(jit, Overflow, gen->rightGPR, gen->leftGPR, gen->scratchGPR));
    JumpList_append(jit, slow, branchTest32_crr(jit, Zero, gen->scratchGPR, gen->scratchGPR));
    boxInt32(jit, gen->scratchGPR, gen->result);
}
static JITMathICInlineResult generateInlineMul(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow, uint32_t lhs, uint32_t rhs)
{
    bool leftConst = SnippetOperand_isPositiveConstInt32(&gen->left), rightConst = SnippetOperand_isPositiveConstInt32(&gen->right);
    if (lhs == ObservedType_TypeNumber && rhs == ObservedType_TypeNumber && !SnippetOperand_isConst(&gen->left) && !SnippetOperand_isConst(&gen->right)) {
        unboxBothDoubles(jit, gen, slow);
        mulDouble_ff(jit, gen->rightFPR, gen->leftFPR);
        boxDouble(jit, gen->leftFPR, gen->result);
        return GeneratedFastPath;
    }
    if ((lhs == ObservedType_TypeInt32 || leftConst) && (rhs == ObservedType_TypeInt32 || rightConst)) {
        demand(!leftConst || !rightConst);
        if (!leftConst)
            JumpList_append(jit, slow, branchIfNotInt32(jit, gen->leftGPR));
        if (!rightConst)
            JumpList_append(jit, slow, branchIfNotInt32(jit, gen->rightGPR));
        if (leftConst || rightConst) {
            JumpList_append(jit, slow, branchMul32_crir(jit, Overflow, leftConst ? gen->rightGPR : gen->leftGPR, ScriptImm(leftConst ? gen->left.int32Value : gen->right.int32Value), gen->scratchGPR));
            boxInt32(jit, gen->scratchGPR, gen->result);
        } else
            multiplyInt32(jit, gen, slow);
        return GeneratedFastPath;
    }
    return GenerateFullSnippet;
}
static void generateMul(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    demandScratch(gen);
    demand(gen->scratchGPR != gen->result);
    bool leftConst = SnippetOperand_isPositiveConstInt32(&gen->left), rightConst = SnippetOperand_isPositiveConstInt32(&gen->right);
    demand(!leftConst || !rightConst);
    if (!SnippetOperand_mightBeNumber(&gen->left) || !SnippetOperand_mightBeNumber(&gen->right))
        return;
    if (leftConst || rightConst) {
        GPRReg var = leftConst ? gen->rightGPR : gen->leftGPR;
        int32_t constant = leftConst ? gen->left.int32Value : gen->right.int32Value;
        Jump notInt32 = branchIfNotInt32(jit, var);
        GPRReg product = gen->result == var ? gen->scratchGPR : gen->result;
        JumpList_append(jit, &gen->slowPathJumpList, branchMul32_crir(jit, Overflow, var, ScriptImm(constant), product));
        boxInt32(jit, product, gen->result);
        JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
        loadDoubleAndConstant(jit, gen, notInt32, var, leftConst ? &gen->right : &gen->left, constant);
    } else {
        Jump leftNotInt = branchIfNotInt32(jit, gen->leftGPR), rightNotInt = branchIfNotInt32(jit, gen->rightGPR);
        multiplyInt32(jit, gen, &gen->slowPathJumpList);
        JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
        loadDoubles(jit, gen, leftNotInt, rightNotInt);
    }
    mulDouble_ff(jit, gen->rightFPR, gen->leftFPR);
    gen->didEmitFastPath = true;
    if (!profile || !shouldEmitProfiling) {
        boxDouble(jit, gen->leftFPR, gen->result);
        return;
    }
    moveDoubleTo64_fr(jit, gen->leftFPR, gen->result);
    Jump notNegativeZero = branch64_cri(jit, NotEqual, gen->result, TrustedImm((int64_t)signBit));
    ArithProfile_emitUnconditionalSet(jit, profile, ObservedResults_NegZeroDouble);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, notNegativeZero);
    ArithProfile_emitUnconditionalSet(jit, profile, ObservedResults_NonNegZeroDouble);
    if (!ArithProfile_didObserve(profile, ObservedResults_Int52Overflow)) {
        move_rr(jit, gen->result, gen->scratchGPR);
        ArithProfile_emitSetInt52OverflowIfNeeded(jit, profile, gen->scratchGPR);
    }
    Jump_link(jit, done);
    sub64_rr(jit, numberTagRegister, gen->result);
}

static void loadDivOperand(MacroAssembler *jit, JITBinaryGenerator *gen, const SnippetOperand *operand, GPRReg gpr, FPRReg dest)
{
    if (SnippetOperand_isConstInt32(operand)) {
        move32_ir(jit, ScriptImm(operand->int32Value), gen->scratchGPR);
        convertInt32ToDouble_rf(jit, gen->scratchGPR, dest);
        return;
    }
    if (SnippetOperand_isConstDouble(operand)) {
        move_ir(jit, ScriptImm(operand->rawBits), gen->scratchGPR);
        move64ToDouble_rf(jit, gen->scratchGPR, dest);
        return;
    }
    if (!SnippetOperand_definitelyIsNumber(operand))
        JumpList_append(jit, &gen->slowPathJumpList, branchIfNotNumber(jit, gpr));
    Jump notInt32 = branchIfNotInt32(jit, gpr);
    convertInt32ToDouble_rf(jit, gpr, dest);
    Jump isLoaded = MacroAssembler_jump(jit);
    Jump_link(jit, notInt32);
    unboxDouble(jit, gpr, gen->scratchGPR, dest);
    Jump_link(jit, isLoaded);
}
/// A quotient that is whole comes out as Int32, also 0, so that what follows stays with whole numbers; every other one is noted in the profile, and DFG does not try to divide whole numbers then.
static void generateDiv(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    demandScratch(gen);
    if (!SnippetOperand_mightBeNumber(&gen->left) || !SnippetOperand_mightBeNumber(&gen->right))
        return;
    demandOneVariable(gen);
    gen->didEmitFastPath = true;
    loadDivOperand(jit, gen, &gen->left, gen->leftGPR, gen->leftFPR);
    double reciprocal;
    if (SnippetOperand_isConst(&gen->right) && safeReciprocalForDivByConst(SnippetOperand_isConstInt32(&gen->right) ? gen->right.int32Value : gen->right.doubleValue, &reciprocal)) {
        move_ir(jit, ScriptImm((int64_t)bitsOf(reciprocal)), gen->scratchGPR);
        move64ToDouble_rf(jit, gen->scratchGPR, gen->rightFPR);
        mulDouble_ff(jit, gen->rightFPR, gen->leftFPR);
    } else {
        loadDivOperand(jit, gen, &gen->right, gen->rightGPR, gen->rightFPR);
        divDouble_ff(jit, gen->rightFPR, gen->leftFPR);
    }
    JumpList notInt32 = { 0 };
    branchConvertDoubleToInt32(jit, gen->leftFPR, gen->scratchGPR, &notInt32, gen->scratchFPR, true);
    boxInt32(jit, gen->scratchGPR, gen->result);
    JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));

    JumpList_link(jit, &notInt32);
    moveDoubleTo64_fr(jit, gen->leftFPR, gen->scratchGPR);
    Jump notDoubleZero = branchTest64_crr(jit, NonZero, gen->scratchGPR, gen->scratchGPR);
    move_rr(jit, numberTagRegister, gen->result);
    JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
    Jump_link(jit, notDoubleZero);
    emitDoubleResult(jit, gen, profile, shouldEmitProfiling);
}

/// 0 and INT32_MIN go the slow way: -0 and 2147483648 are no Int32.
static JITMathICInlineResult generateInlineNeg(MacroAssembler *jit, JITBinaryGenerator *gen, JumpList *slow, uint32_t seen)
{
    GPRReg src = gen->leftGPR;
    demand(seen);
    if (seen == ObservedType_TypeNonNumber)
        return DontGenerate;
    if (seen == ObservedType_TypeInt32) {
        move_rr(jit, src, gen->result);
        JumpList_append(jit, slow, branchIfNotInt32(jit, src));
        JumpList_append(jit, slow, branchTest32_cri(jit, Zero, src, TrustedImm(0x7fffffff)));
        neg32_r(jit, gen->result);
        boxInt32(jit, gen->result, gen->result);
        return GeneratedFastPath;
    }
    if (seen == ObservedType_TypeNumber) {
        JumpList_append(jit, slow, branchIfInt32(jit, src));
        JumpList_append(jit, slow, branchIfNotNumber(jit, src));
        xor64_irr(jit, TrustedImm((int64_t)signBit), src, gen->result);
        return GeneratedFastPath;
    }
    return GenerateFullSnippet;
}
static void generateNeg(MacroAssembler *jit, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    GPRReg src = gen->leftGPR;
    demand(gen->scratchGPR != InvalidReg && gen->scratchGPR != src && gen->scratchGPR != gen->result);
    move_rr(jit, src, gen->result);
    Jump srcNotInt = branchIfNotInt32(jit, src);
    JumpList_append(jit, &gen->slowPathJumpList, branchTest32_cri(jit, Zero, src, TrustedImm(0x7fffffff)));
    neg32_r(jit, gen->result);
    boxInt32(jit, gen->result, gen->result);
    JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));

    Jump_link(jit, srcNotInt);
    JumpList_append(jit, &gen->slowPathJumpList, branchIfNotNumber(jit, src));
    xor64_ir(jit, TrustedImm((int64_t)signBit), gen->result);
    if (shouldEmitProfiling && profile && !(ArithProfile_argObservedType(profile) & ObservedType_TypeNumber) && !ArithProfile_didObserveDouble(profile))
        ArithProfile_emitSetDouble(jit, profile, gen->scratchGPR);
    gen->didEmitFastPath = true;
}

/// Baseline calls operators with a constant or with two that are true or false; the second loses its tag bits.
static bool isBothBoolean(const JITBinaryGenerator *gen) { return SnippetOperand_definitelyIsBoolean(&gen->left) && SnippetOperand_definitelyIsBoolean(&gen->right); }
static void boxOneBit(MacroAssembler *jit, GPRReg result)
{
    and32_ir(jit, TrustedImm(1), result);
    boxInt32(jit, result, result);
}
static void generateBitOp(MacroAssembler *jit, JITSnippetKind kind, JITBinaryGenerator *gen)
{
    demandOneVariable(gen);
    JumpList *slow = &gen->slowPathJumpList;
    GPRReg left = gen->leftGPR, right = gen->rightGPR, result = gen->result;
    bool leftConst = SnippetOperand_isConstInt32(&gen->left);
    gen->didEmitFastPath = true;
    if (leftConst || SnippetOperand_isConstInt32(&gen->right)) {
        GPRReg var = leftConst ? right : left;
        int32_t constant = leftConst ? gen->left.int32Value : gen->right.int32Value;
        JumpList_append(jit, slow, branchIfNotInt32(jit, var));
        if (kind == JITBitXorGenerator) {
            xor32_irr(jit, ScriptImm(constant), var, result);
            boxInt32(jit, result, result);
        } else if (constant == (kind == JITBitAndGenerator ? -1 : 0))
            move_rr(jit, var, result);
        else if (kind == JITBitAndGenerator) {
            and64_irr(jit, ScriptImm(constant), var, result);
            if (constant >= 0)
                boxInt32(jit, result, result);
        } else
            or64_irr(jit, TrustedImm((int64_t)(uint32_t)constant), var, result);
        return;
    }
    if (isBothBoolean(gen)) {
        if (kind == JITBitAndGenerator)
            and32_rrr(jit, left, right, result);
        else if (kind == JITBitOrGenerator)
            or32_rrr(jit, left, right, result);
        else
            xor32_rrr(jit, left, right, result);
        boxOneBit(jit, result);
        return;
    }
    if (kind == JITBitAndGenerator) {
        demandScratch(gen);
        and64_rrr(jit, left, right, gen->scratchGPR);
        JumpList_append(jit, slow, branchIfNotInt32(jit, gen->scratchGPR));
        move_rr(jit, gen->scratchGPR, result);
        return;
    }
    JumpList_append(jit, slow, branchIfNotInt32(jit, left));
    JumpList_append(jit, slow, branchIfNotInt32(jit, right));
    if (kind == JITBitOrGenerator)
        or64_rrr(jit, right, left, result);
    else {
        xor32_rrr(jit, right, left, result);
        boxInt32(jit, result, result);
    }
}

static void generateLeftShift(MacroAssembler *jit, JITBinaryGenerator *gen)
{
    demandOneVariable(gen);
    JumpList *slow = &gen->slowPathJumpList;
    gen->didEmitFastPath = true;
    if (SnippetOperand_isConstInt32(&gen->right)) {
        JumpList_append(jit, slow, branchIfNotInt32(jit, gen->leftGPR));
        lshift32_rir(jit, gen->leftGPR, ScriptImm(gen->right.int32Value), gen->result);
    } else {
        JumpList_append(jit, slow, branchIfNotInt32(jit, gen->rightGPR));
        if (SnippetOperand_isConstInt32(&gen->left))
            lshift32_irr(jit, ScriptImm(gen->left.int32Value), gen->rightGPR, gen->result);
        else {
            JumpList_append(jit, slow, branchIfNotInt32(jit, gen->leftGPR));
            lshift32_rrr(jit, gen->leftGPR, gen->rightGPR, gen->result);
        }
    }
    boxInt32(jit, gen->result, gen->result);
}

/// Every double that the processor can cut off to a whole number of 32 bits by itself; with the instruction that arm64 has for this language, all.
static void truncateLeftDouble(MacroAssembler *jit, JITBinaryGenerator *gen)
{
    JumpList_append(jit, &gen->slowPathJumpList, branchIfNotNumber(jit, gen->leftGPR));
    unboxDouble(jit, gen->leftGPR, gen->scratchGPR, gen->leftFPR);
#if !defined(__x86_64__) && !defined(_M_X64)
    if (CPUFeatures_supported() & CPU_ARM64_JSCVT) {
        convertDoubleToInt32UsingJavaScriptSemantics_fr(jit, gen->leftFPR, gen->scratchGPR);
        return;
    }
#endif
    JumpList_append(jit, &gen->slowPathJumpList, branchTruncateDoubleToInt32_fr(jit, gen->leftFPR, gen->scratchGPR, false));
}
static void generateRightShift(MacroAssembler *jit, JITBinaryGenerator *gen, bool isSigned)
{
    demandScratch(gen);
    demandOneVariable(gen);
    GPRReg left = gen->leftGPR, right = gen->rightGPR, scratch = gen->scratchGPR, result = gen->result;
    gen->didEmitFastPath = true;
    if (SnippetOperand_isConstInt32(&gen->right)) {
        Jump notInt = branchIfNotInt32(jit, left);
        int32_t amount = gen->right.int32Value & 31;
        if (amount) {
            (isSigned ? rshift32_rir : urshift32_rir)(jit, left, ScriptImm(amount), result);
            boxInt32(jit, result, result);
        } else
            move_rr(jit, left, result);
        JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
        Jump_link(jit, notInt);
        truncateLeftDouble(jit, gen);
        if (amount)
            (isSigned ? rshift32_ir : urshift32_ir)(jit, ScriptImm(amount), scratch);
        boxInt32(jit, scratch, result);
        return;
    }
    JumpList_append(jit, &gen->slowPathJumpList, branchIfNotInt32(jit, right));
    if (SnippetOperand_isConstInt32(&gen->left)) {
        (isSigned ? rshift32_irr : urshift32_irr)(jit, ScriptImm(gen->left.int32Value), right, result);
        boxInt32(jit, result, result);
        return;
    }
    Jump leftNotInt = branchIfNotInt32(jit, left);
    (isSigned ? rshift32_rrr : urshift32_rrr)(jit, left, right, result);
    boxInt32(jit, result, result);
    JumpList_append(jit, &gen->endJumpList, MacroAssembler_jump(jit));
    Jump_link(jit, leftNotInt);
    truncateLeftDouble(jit, gen);
    (isSigned ? rshift32_rr : urshift32_rr)(jit, right, scratch);
    boxInt32(jit, scratch, result);
}

JITMathICInlineResult JITSnippet_generateInline(MacroAssembler *jit, JITSnippetKind kind, JITBinaryGenerator *gen, MathICGenerationState *state, const uint16_t *profile)
{
    JumpList *slow = &state->slowPathJumps;
    if (kind == JITNegGenerator)
        return generateInlineNeg(jit, gen, slow, profile ? ArithProfile_argObservedType(profile) : ObservedType_TypeInt32);
    uint32_t lhs = profile ? ArithProfile_lhsObservedType(profile) : ObservedType_TypeInt32, rhs = profile ? ArithProfile_rhsObservedType(profile) : ObservedType_TypeInt32;
    if (lhs == ObservedType_TypeNonNumber && rhs == ObservedType_TypeNonNumber)
        return DontGenerate;
    switch (kind) {
    case JITAddGenerator: return generateInlineAdd(jit, gen, slow, lhs, rhs);
    case JITSubGenerator: return generateInlineSub(jit, gen, slow, lhs, rhs);
    case JITMulGenerator: return generateInlineMul(jit, gen, slow, lhs, rhs);
    case JITNegGenerator: case JITDivGenerator: case JITBitAndGenerator: case JITBitOrGenerator: case JITBitXorGenerator: case JITLeftShiftGenerator: case JITRightShiftGenerator:
    case JITUnsignedRightShiftGenerator: break;
    }
    __builtin_trap();
}

void JITSnippet_generateFastPath(MacroAssembler *jit, JITSnippetKind kind, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling)
{
    gen->didEmitFastPath = false;
    switch (kind) {
    case JITAddGenerator: generateAdd(jit, gen, profile, shouldEmitProfiling); return;
    case JITSubGenerator: generateSub(jit, gen, profile, shouldEmitProfiling); return;
    case JITMulGenerator: generateMul(jit, gen, profile, shouldEmitProfiling); return;
    case JITDivGenerator: generateDiv(jit, gen, profile, shouldEmitProfiling); return;
    case JITNegGenerator: generateNeg(jit, gen, profile, shouldEmitProfiling); return;
    case JITBitAndGenerator: case JITBitOrGenerator: case JITBitXorGenerator: generateBitOp(jit, kind, gen); return;
    case JITLeftShiftGenerator: generateLeftShift(jit, gen); return;
    case JITRightShiftGenerator: generateRightShift(jit, gen, true); return;
    case JITUnsignedRightShiftGenerator: generateRightShift(jit, gen, false); return;
    }
    __builtin_trap();
}
