/// Machine code of the DFG for numbers: conversions between the forms, + - * / % **, bits, Math. Follows the arithmetic of dfg/DFGSpeculativeJIT.cpp and DFGSpeculativeJIT64.cpp, and emitRandomThunk and
/// emitDoubleModByPowerOfTwo of jit/AssemblyHelpers.cpp of JavaScriptCore (two-clause BSD).
#include "DFGSpeculativeJITArithWanted.h"
#include "AssemblyHelpers.h"
#include "JITSnippets.h"
#include "dfg_abstract.h"
#include "../runtime/NumbersForCode.h"
#include <math.h>

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define M (j->masm)
#define T(n) TrustedImm(n)
#define CHILD(i) (node->children.child[i])
#define USE(i) DFGEdge_useKind(CHILD(i))
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define POINTER(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define NUMBER(n) ((EmitArg){ .kind = Arg_Imm, .value = (n) })
#define ARGS(...) (sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg)), (EmitArg[]){ __VA_ARGS__ }
#define REALM POINTER(realmOf(j, node))
#define OPERATION(name) ((const void *)operation##name)
/// FPRResult: behind flushRegisters(), the register in which C gives a double.
#define FPR_RESULT(name) DFG_GPR_SPECIFIC(name, returnValueFPR)
#define EXIT_IF(kind, jump) SELF(speculationCheckJump)(j, ExitKind_##kind, InvalidReg, NULL, jump)
#define MAYBE_OPERAND(name) DFG_SCOPED name = { .jit = j, .reg = InvalidReg }
enum { maxExponentForIntegerMathPow = 1000 };

static JSGlobalObject *realmOf(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static bool shouldCheckOverflow(const DFGNode *node)
{
    switch ((DFGArithMode)node->opInfo) {
    case ArithMode_Unchecked: case ArithMode_DoOverflow: return false;
    case ArithMode_CheckOverflow: case ArithMode_CheckOverflowAndNegativeZero: return true;
    case ArithMode_NotSet: break;
    }
    __builtin_trap();
}
static bool shouldCheckNegativeZero(const DFGNode *node) { return node->opInfo == ArithMode_CheckOverflowAndNegativeZero; }
static bool isInt32Constant(DFGEdge e, int32_t *value)
{
    const DFGNode *node = DFGEdge_node(e);
    if (!DFGNode_hasConstant(node) || !JSValue_isInt32(DFGNode_constant(node)->value))
        return false;
    *value = JSValue_asInt32(DFGNode_constant(node)->value);
    return true;
}
static bool isDoubleConstant(DFGEdge e, double *value)
{
    const DFGNode *node = DFGEdge_node(e);
    if (!DFGNode_hasConstant(node) || !JSValue_isDouble(DFGNode_constant(node)->value))
        return false;
    *value = JSValue_asDouble(DFGNode_constant(node)->value);
    return true;
}
static DFGAbstractValue *stateOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }
static bool couldBe(J *j, DFGEdge e, SpeculatedType type) { return stateOf(j, e)->type & type; }
static bool isKnownNotNumber(J *j, DFGEdge e) { return !couldBe(j, e, SpecFullNumber); }
static uint8_t resultTypeOf(J *j, DFGEdge e)
{
    const DFGAbstractValue *v = stateOf(j, e);
    if (DFGAbstractValue_isType(v, SpecBoolean))
        return ResultType_booleanType;
    if (DFGAbstractValue_isType(v, SpecInt32Only))
        return ResultType_numberTypeIsInt32;
    if (DFGAbstractValue_isType(v, SpecBytecodeNumber))
        return ResultType_numberType;
    if (DFGAbstractValue_isType(v, SpecString))
        return ResultType_TypeMaybeString;
    if (DFGAbstractValue_isType(v, SpecString | SpecBytecodeNumber))
        return ResultType_TypeMaybeString | ResultType_TypeMaybeNumber;
    return ResultType_unknownType;
}
static bool hasFeature(uint32_t feature) { return CPUFeatures_supported() & feature; }
static bool supportsFloatingPointRounding(void)
{
#if defined(__x86_64__)
    return hasFeature(CPU_SSE4_1);
#else
    return true;
#endif
}
static void moveDoubleConstant(J *j, double value, FPRReg f)
{
    uint64_t bits;
    memcpy(&bits, &value, 8);
    move64ToDouble_if(M, T((int64_t)bits), f);
}
static void int32ResultIn(J *j, Reg r, DFGNode *node, DataFormat format)
{
    if (format == DataFormatInt32)
        SELF(strictInt32Result)(j, r, node);
    else
        SELF(jsInt32Result)(j, r, node);
}
static void int52ResultIn(J *j, Reg r, DFGNode *node, DFGRegisterOperandKind kind)
{
    if (kind == DFG_SpeculateStrictInt52)
        SELF(strictInt52Result)(j, r, node);
    else
        SELF(int52Result)(j, r, node);
}
/// SpeculateWhicheverInt52Operand: the form that the value has already.
static DFGRegisterOperandKind whicheverInt52(J *j, DFGEdge e)
{
    const DFGGenerationInfo *info = SELF(generationInfo)(j, DFGEdge_node(e));
    return info->registerFormat == DataFormatInt52 || info->spillFormat == DataFormatInt52 ? DFG_SpeculateInt52 : DFG_SpeculateStrictInt52;
}
#define INT52_OPERAND(name, kind, e) DFG_SCOPED name = DFGRegisterOperand_begin(j, kind, e, false)

static void checkException(J *j, const void *operation)
{
    const JITOperationInfo *info = JITOperation_find(operation);
    if (!info || info->declaredThrowing)
        SELF(exceptionCheck)(j, InvalidReg);
}
static void callOperationWithSilentSpill(J *j, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    SELF(silentSpillAllRegisters)(j, result);
    SELF(callOperationWithoutExceptionCheck)(j, operation, result, count, args);
    SELF(silentFillAllRegisters)(j);
    checkException(j, operation);
}
/// One value in, one out, through the realm: everything is spilled.
static void unaryCall(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND(op1, JSValue, CHILD(0));
    const Reg a = DFG_reg(op1);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, operation, DFG_reg(result), ARGS(REALM, REG(a)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
static void unaryCallForDouble(J *j, DFGNode *node, const void *operation)
{
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(op1, JSValue, CHILD(0));
    const Reg a = DFG_reg(op1);
    SELF(flushRegisters)(j);
    FPR_RESULT(result);
    SELF(callOperation)(j, operation, DFG_reg(result), ARGS(REALM, REG(a)));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
static void binaryCall(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND_MANUAL(left, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(right, JSValue, CHILD(1));
    SELF(speculate)(j, CHILD(0));
    SELF(speculate)(j, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, operation, DFG_reg(result), ARGS(REALM, REG(a), REG(b)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
static bool isBinary(const DFGNode *node, DFGUseKind use) { return USE(0) == use && USE(1) == use; }
/// True if both sides are big numbers; then the node is written.
static bool heapBigIntCall(J *j, DFGNode *node, const void *operation)
{
    if (!isBinary(node, HeapBigIntUse))
        return false;
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculateCellKind)(j, CHILD(0), a, HeapBigIntUse);
    SELF(speculateCellKind)(j, CHILD(1), b, HeapBigIntUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, operation, DFG_reg(result), ARGS(REALM, REG(a), REG(b)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
    return true;
}

static void emitDoubleToInt32(J *j, FPRReg f, GPRReg r)
{
    JumpList slow = { 0 };
    const void *operation = OPERATION(ToInt32);
#if !defined(__x86_64__) && !defined(_M_X64)
    if (hasFeature(CPU_ARM64_JSCVT)) {
        convertDoubleToInt32UsingJavaScriptSemantics_fr(M, f, r);
        return;
    }
    JumpList_append(M, &slow, branchTruncateDoubleToInt32_fr(M, f, r, false));
#else
    JumpList_append(M, &slow, branchTruncateDoubleToInt32ViaInt64_fr(M, f, r));
    operation = OPERATION(ToInt32SensibleSlow);
#endif
    SELF(addSlowPathGeneratorForCall)(j, &slow, operation, r, ARGS(REG(f)));
}
NODE(ValueToInt32)
{
    const DFGEdge e = CHILD(0);
    if (USE(0) == Int52RepUse) {
        DFG_OPERAND(op1, SpeculateStrictInt52, e);
        DFG_GPR_REUSE(result, op1);
        zeroExtend32ToWord_rr(M, DFG_reg(op1), DFG_reg(result));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    if (USE(0) == DoubleRepUse) {
        DFG_GPR_TEMPORARY(result);
        DFG_OPERAND(op1, SpeculateDouble, e);
        emitDoubleToInt32(j, DFG_reg(op1), DFG_reg(result));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(USE(0) == NumberUse || USE(0) == NotCellNorBigIntUse);
    const DataFormat had = SELF(generationInfo)(j, DFGEdge_node(e))->registerFormat;
    if (had == DataFormatCell) {
        SELF(terminateSpeculativeExecution)(j, ExitKind_BadType, InvalidReg, NULL);
        return;
    }
    if (had == DataFormatInt32 || had == DataFormatJSInt32) {
        DFG_OPERAND_MANUAL(op1, SpeculateInt32, e);
        DFG_GPR_REUSE(result, op1);
        move_rr(M, DFG_reg(op1), DFG_reg(result));
        int32ResultIn(j, DFG_reg(result), node, DFGRegisterOperand_format(&op1));
        return;
    }
    DFG_GPR_TEMPORARY(result);
    DFG_OPERAND_MANUAL(op1, JSValue, e);
    const Reg v = DFG_reg(op1), r = DFG_reg(result);
    DFG_FPR_TEMPORARY(temp);
    const Reg f = DFG_reg(temp);
    const Jump isInteger = branchIfInt32(M, v);
    JumpList converted = { 0 };
    if (USE(0) == NumberUse)
        DFG_TYPE_CHECK(v, e, SpecBytecodeNumber, branchIfNotNumber(M, v));
    else {
        const Jump isNumber = branchIfNumber(M, v);
        DFG_TYPE_CHECK(v, e, ~SpecCellCheck, branchIfCell(M, v));
        compare64_crir(M, Equal, v, T(ValueTrue), r);
        JumpList_append(M, &converted, MacroAssembler_jump(M));
        Jump_link(M, isNumber);
    }
    unboxDouble(M, v, r, f);
    emitDoubleToInt32(j, f, r);
    JumpList_append(M, &converted, MacroAssembler_jump(M));
    Jump_link(M, isInteger);
    zeroExtend32ToWord_rr(M, v, r);
    JumpList_link(M, &converted);
    SELF(strictInt32Result)(j, r, node);
}
NODE(UInt32ToNumber)
{
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    if (node->opInfo == ArithMode_DoOverflow) {
        DFG_GPR_REUSE(result, op1);
        zeroExtend32ToWord_rr(M, DFG_reg(op1), DFG_reg(result));
        SELF(strictInt52Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(node->opInfo == ArithMode_CheckOverflow);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    move_rr(M, DFG_reg(op1), r);
    EXIT_IF(Overflow, branch32_cri(M, LessThan, r, T(0)));
    int32ResultIn(j, r, node, DFGRegisterOperand_format(&op1));
}
NODE(DoubleAsInt32)
{
    DFG_ASSERT(shouldCheckOverflow(node));
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_FPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(result);
    JumpList failures = { 0 };
    branchConvertDoubleToInt32(M, DFG_reg(op1), DFG_reg(result), &failures, DFG_reg(scratch), shouldCheckNegativeZero(node));
    SELF(speculationCheck)(j, ExitKind_Overflow, InvalidReg, NULL, &failures, NULL);
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
static void int32ToDoubleRep(J *j, DFGNode *node, bool manual)
{
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, CHILD(0), manual);
    DFG_FPR_TEMPORARY(result);
    convertInt32ToDouble_rf(M, DFG_reg(op1), DFG_reg(result));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
NODE(DoubleRep)
{
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = USE(0);
    if (use == Int32Use) {
        int32ToDoubleRep(j, node, false);
        return;
    }
    if (use == Int52RepUse) {
        DFG_OPERAND(value, SpeculateStrictInt52, e);
        DFG_FPR_TEMPORARY(result);
        convertInt64ToDouble_rf(M, DFG_reg(value), DFG_reg(result));
        SELF(doubleResult)(j, DFG_reg(result), node);
        return;
    }
    if (use == RealNumberUse) {
        DFG_OPERAND_MANUAL(op1, JSValue, e);
        DFG_FPR_TEMPORARY(result);
        const Reg v = DFG_reg(op1), f = DFG_reg(result);
        DFG_GPR_TEMPORARY(temp);
        unboxDouble(M, v, DFG_reg(temp), f);
        const Jump done = branchIfNotNaN(M, f);
        DFG_TYPE_CHECK(v, e, SpecBytecodeRealNumber, branchIfNotInt32(M, v));
        convertInt32ToDouble_rf(M, v, f);
        Jump_link(M, done);
        SELF(doubleResult)(j, f, node);
        return;
    }
    DFG_ASSERT(use == NotCellNorBigIntUse || use == NumberUse);
    const SpeculatedType possible = stateOf(j, e)->type;
    if (possible && !(possible & ~SpecInt32Only)) {
        int32ToDoubleRep(j, node, true);
        return;
    }
    DFG_OPERAND_MANUAL(op1, JSValue, e);
    DFG_FPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(temp);
    const Reg v = DFG_reg(op1), t = DFG_reg(temp), f = DFG_reg(result);
    JumpList done = { 0 };
    const Jump isInteger = branchIfInt32(M, v);
    if (use == NotCellNorBigIntUse) {
        const Jump isNumber = branchIfNumber(M, v), isUndefined = branch64_cri(M, Equal, v, T(ValueUndefined));
        moveZeroToDouble_f(M, f);
        JumpList_append(M, &done, branch64_cri(M, Equal, v, T(ValueNull)));
        DFG_TYPE_CHECK(v, e, ~SpecCellCheck & ~SpecBigInt, branchTest64_cri(M, Zero, v, T(BoolTag)));
        const Jump isFalse = branch64_cri(M, Equal, v, T(ValueFalse));
        moveDoubleConstant(j, 1.0, f);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        JumpList_append(M, &done, isFalse);
        Jump_link(M, isUndefined);
        move64ToDouble_if(M, T((int64_t)PNaN_BITS), f);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, isNumber);
    } else
        DFG_TYPE_CHECK(v, e, SpecBytecodeNumber, branchIfNotNumber(M, v));
    unboxDouble(M, v, t, f);
    JumpList_append(M, &done, MacroAssembler_jump(M));
    Jump_link(M, isInteger);
    convertInt32ToDouble_rf(M, v, f);
    JumpList_link(M, &done);
    SELF(doubleResult)(j, f, node);
}
NODE(ValueRep)
{
    const DFGEdge e = CHILD(0);
    if (USE(0) == Int52RepUse) {
        DFG_OPERAND(value, SpeculateStrictInt52, e);
        DFG_GPR_TEMPORARY(result);
        const Reg v = DFG_reg(value), r = DFG_reg(result);
        DFG_FPR_TEMPORARY(scratch);
        boxInt52(M, v, r, r, DFG_reg(scratch));
        SELF(jsValueResult)(j, r, node);
        return;
    }
    DFG_ASSERT(USE(0) == DoubleRepUse);
    DFG_OPERAND(value, SpeculateDouble, e);
    DFG_GPR_TEMPORARY(result);
    const Reg f = DFG_reg(value), r = DFG_reg(result);
    const bool mayBeImpure = couldBe(j, e, SpecDoubleImpureNaN);
    if (!mayBeImpure && !(node->opInfo && couldBe(j, e, SpecAnyIntAsDouble))) {
        boxDouble(M, f, r);
        SELF(jsValueResult)(j, r, node);
        return;
    }
    DFG_FPR_TEMPORARY(temp);
    const Reg t = DFG_reg(temp);
    Jump done = { 0 };
    const bool boxesIntegers = node->opInfo && couldBe(j, e, SpecAnyIntAsDouble);
    if (boxesIntegers) {
        JumpList notInt32 = { 0 };
        branchConvertDoubleToInt32(M, f, r, &notInt32, t, true);
        boxInt32(M, r, r);
        done = MacroAssembler_jump(M);
        JumpList_link(M, &notInt32);
    }
    if (mayBeImpure)
        purifyNaN_ff(M, f, t);
    boxDouble(M, mayBeImpure ? t : f, r);
    if (boxesIntegers)
        Jump_link(M, done);
    SELF(jsValueResult)(j, r, node);
}
static void convertAnyInt(J *j, DFGEdge e, Reg result, bool canIgnoreNegativeZero)
{
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_FPR_TEMPORARY(scratch2);
    DFG_FPR_TEMPORARY(scratch3);
    const Reg v = DFG_reg(value);
    JumpList failures = { 0 };
    JumpList_append(M, &failures, branchIfNotNumber(M, v));
    const Jump notInt32 = branchIfNotInt32(M, v);
    signExtend32To64_rr(M, v, result);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notInt32);
    unboxDouble(M, v, result, DFG_reg(scratch2));
    branchConvertDoubleToInt52(M, DFG_reg(scratch2), result, &failures, DFG_reg(scratch1), DFG_reg(scratch3), canIgnoreNegativeZero);
    Jump_link(M, done);
    SELF(filter)(j, e, SpecInt32Only | SpecAnyIntAsDouble | (canIgnoreNegativeZero ? SpecDoubleReal : 0));
    SELF(speculationCheck)(j, ExitKind_BadType, v, DFGEdge_node(e), &failures, NULL);
}
NODE(Int52Rep)
{
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = USE(0);
    if (use == Int32Use) {
        DFG_OPERAND(operand, SpeculateInt32, e);
        DFG_GPR_REUSE(result, operand);
        signExtend32To64_rr(M, DFG_reg(operand), DFG_reg(result));
        SELF(strictInt52Result)(j, DFG_reg(result), node);
        return;
    }
    if (use == AnyIntUse || use == RealNumberUse) {
        DFG_GPR_TEMPORARY(result);
        convertAnyInt(j, e, DFG_reg(result), use == RealNumberUse);
        SELF(strictInt52Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(use == DoubleRepAnyIntUse || use == DoubleRepRealUse);
    DFG_OPERAND(value, SpeculateDouble, e);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_FPR_TEMPORARY(scratch2);
    JumpList failures = { 0 };
    branchConvertDoubleToInt52(M, DFG_reg(value), DFG_reg(result), &failures, DFG_reg(scratch1), DFG_reg(scratch2), use == DoubleRepRealUse);
    if (use == DoubleRepRealUse || SELF(needsTypeCheck)(j, e, SpecAnyIntAsDouble)) {
        SELF(filter)(j, e, use == DoubleRepRealUse ? SpecDoubleReal : SpecAnyIntAsDouble);
        SELF(speculationCheck)(j, ExitKind_Int52Overflow, InvalidReg, DFGEdge_node(e), &failures, NULL);
    }
    SELF(strictInt52Result)(j, DFG_reg(result), node);
}
NODE(PurifyNaN)
{
    DFG_OPERAND(value, SpeculateDouble, CHILD(0));
    DFG_FPR_TEMPORARY(result);
    purifyNaN_ff(M, DFG_reg(value), DFG_reg(result));
    SELF(doubleResult)(j, DFG_reg(result), node);
}

NODE(ValueBitNot)
{
    if (USE(0) != HeapBigIntUse) {
        unaryCall(j, node, OPERATION(ValueBitNot));
        return;
    }
    DFG_OPERAND(operand, SpeculateCell, CHILD(0));
    const Reg a = DFG_reg(operand);
    SELF(speculateCellKind)(j, CHILD(0), a, HeapBigIntUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, OPERATION(BitNotHeapBigInt), DFG_reg(result), ARGS(REALM, REG(a)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(ArithBitNot)
{
    DFG_OPERAND(operand, SpeculateInt32, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    move_rr(M, DFG_reg(operand), DFG_reg(result));
    not32_r(M, DFG_reg(result));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
static void setConstant(SnippetOperand *o, int32_t value) { o->constant = Snippet_ConstInt32, o->int32Value = value; }
/// A snippet with its call behind it, in the middle of the code: bits, shifts and /.
static void snippetWithCall(J *j, DFGNode *node, JITSnippetKind kind, const void *operation)
{
    const bool isDiv = kind == JITDivGenerator, isRightShift = kind == JITRightShiftGenerator || kind == JITUnsignedRightShiftGenerator;
    if (isKnownNotNumber(j, CHILD(0)) || isKnownNotNumber(j, CHILD(1))) {
        binaryCall(j, node, operation);
        return;
    }
    DFG_ASSERT(isBinary(node, UntypedUse));
    MAYBE_OPERAND(left);
    MAYBE_OPERAND(right);
    MAYBE_OPERAND(leftNumber);
    MAYBE_OPERAND(rightNumber);
    MAYBE_OPERAND(fprScratch);
    MAYBE_OPERAND(scratch);
    if (isDiv || isRightShift)
        leftNumber = DFGRegisterOperand_fprTemporary(j);
    if (isDiv) {
        rightNumber = DFGRegisterOperand_fprTemporary(j);
        fprScratch = DFGRegisterOperand_fprTemporary(j);
    }
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    if (isDiv || isRightShift || kind == JITBitAndGenerator)
        scratch = DFGRegisterOperand_temporary(j);
    JITBinaryGenerator gen = { .result = r, .leftGPR = InvalidReg, .rightGPR = InvalidReg, .scratchGPR = scratch.reg, .leftFPR = leftNumber.reg, .rightFPR = rightNumber.reg, .scratchFPR = fprScratch.reg };
    gen.left = gen.right = (SnippetOperand){ .gpr = InvalidReg, .resultType = ResultType_unknownType };
    if (isDiv) {
        gen.left.resultType = resultTypeOf(j, CHILD(0));
        gen.right.resultType = resultTypeOf(j, CHILD(1));
    }
    int32_t whole;
    double number;
    for (uint32_t i = 0; i < 2 && !SnippetOperand_isConst(&gen.left); i++) {
        SnippetOperand *o = i ? &gen.right : &gen.left;
        if (isInt32Constant(CHILD(i), &whole))
            setConstant(o, whole);
        else if (isDiv && isDoubleConstant(CHILD(i), &number))
            o->constant = Snippet_ConstDouble, o->doubleValue = number;
    }
    if (!SnippetOperand_isConst(&gen.left)) {
        left = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(0), false);
        gen.left.gpr = gen.leftGPR = DFG_reg(left);
    }
    if (!SnippetOperand_isConst(&gen.right)) {
        right = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(1), false);
        gen.right.gpr = gen.rightGPR = DFG_reg(right);
    }
    JITSnippet_generateFastPath(M, kind, &gen, NULL, false);
    DFG_ASSERT(gen.didEmitFastPath);
    JumpList_append(M, &gen.endJumpList, MacroAssembler_jump(M));
    JumpList_link(M, &gen.slowPathJumpList);
    Reg a = gen.leftGPR, b = gen.rightGPR;
    if (SnippetOperand_isConst(&gen.left))
        moveValue(M, DFGNode_constant(DFGEdge_node(CHILD(0)))->value, a = r, HaveTagRegisters);
    else if (SnippetOperand_isConst(&gen.right))
        moveValue(M, DFGNode_constant(DFGEdge_node(CHILD(1)))->value, b = r, HaveTagRegisters);
    callOperationWithSilentSpill(j, operation, r, ARGS(REALM, REG(a), REG(b)));
    JumpList_link(M, &gen.endJumpList);
    SELF(jsValueResult)(j, r, node);
}
#define VALUE_BITS(name, generator, big) \
    NODE(Value##name) \
    { \
        if (!heapBigIntCall(j, node, OPERATION(big##HeapBigInt))) \
            snippetWithCall(j, node, generator, OPERATION(Value##name)); \
    }
VALUE_BITS(BitAnd, JITBitAndGenerator, BitAnd)
VALUE_BITS(BitOr, JITBitOrGenerator, BitOr)
VALUE_BITS(BitXor, JITBitXorGenerator, BitXor)
VALUE_BITS(BitLShift, JITLeftShiftGenerator, BitLShift)
VALUE_BITS(BitRShift, JITRightShiftGenerator, BitRShift)
NODE(ValueBitURShift) { snippetWithCall(j, node, JITUnsignedRightShiftGenerator, OPERATION(ValueBitURShift)); }
NODE(ValueDiv)
{
    if (!heapBigIntCall(j, node, OPERATION(DivHeapBigInt)))
        snippetWithCall(j, node, JITDivGenerator, OPERATION(ValueDiv));
}
NODE(ValueMod)
{
    if (!heapBigIntCall(j, node, OPERATION(ModHeapBigInt)))
        binaryCall(j, node, OPERATION(ValueMod));
}
NODE(ValuePow)
{
    if (!heapBigIntCall(j, node, OPERATION(PowHeapBigInt)))
        binaryCall(j, node, OPERATION(ValuePow));
}

typedef void BitsOfConstant(MacroAssembler *, Imm, GPRReg, GPRReg);
typedef void BitsOfRegisters(MacroAssembler *, GPRReg, GPRReg, GPRReg);
static void bitwiseOp(J *j, DFGNode *node, BitsOfConstant *withConstant, BitsOfRegisters *withRegister)
{
    int32_t constant;
    const uint32_t which = isInt32Constant(CHILD(0), &constant) ? 0 : isInt32Constant(CHILD(1), &constant) ? 1 : 2;
    if (which < 2) {
        DFG_OPERAND(op, SpeculateInt32, CHILD(1 - which));
        DFG_GPR_REUSE(result, op);
        withConstant(M, ScriptImm(constant), DFG_reg(op), DFG_reg(result));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_REUSE2(result, op1, op2);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    withRegister(M, a, b, DFG_reg(result));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
NODE(ArithBitAnd) { bitwiseOp(j, node, and32_irr, and32_rrr); }
NODE(ArithBitOr) { bitwiseOp(j, node, or32_irr, or32_rrr); }
NODE(ArithBitXor) { bitwiseOp(j, node, xor32_irr, xor32_rrr); }
typedef void ShiftByConstant(MacroAssembler *, GPRReg, Imm, GPRReg);
static void shiftOp(J *j, DFGNode *node, ShiftByConstant *withConstant, BitsOfRegisters *withRegister)
{
    int32_t constant;
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    if (isInt32Constant(CHILD(1), &constant)) {
        DFG_GPR_REUSE(result, op1);
        withConstant(M, DFG_reg(op1), ScriptImm(constant & 0x1f), DFG_reg(result));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_REUSE(result, op1);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    withRegister(M, a, b, DFG_reg(result));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
NODE(ArithBitLShift) { shiftOp(j, node, lshift32_rir, lshift32_rrr); }
NODE(ArithBitRShift) { shiftOp(j, node, rshift32_rir, rshift32_rrr); }
NODE(ArithBitURShift) { shiftOp(j, node, urshift32_rir, urshift32_rrr); }

typedef struct MathICSlowPath { JITMathIC *ic; MathICGenerationState state; DFGSilentRegisterSavePlans plans; Label done; const void *repatching, *plain; JSGlobalObject *realm; JSValue constants[2]; bool isUnary; } MathICSlowPath;
static void finalizeMathIC(LinkBuffer *link, void *data)
{
    MathICSlowPath *s = data;
    JITMathIC_finalizeInlineCode(s->ic, &s->state, link);
}
static void generateMathICSlowPath(J *j, DFGSlowPathGenerator *self)
{
    MathICSlowPath *s = self->data;
    JumpList_link(M, &s->state.slowPathJumps);
    s->state.slowPathStart = MacroAssembler_label(M);
    const Reg r = s->ic->result;
    Reg sides[2] = { s->ic->left.gpr, s->ic->right.gpr };
    for (uint32_t i = 0; i < 2; i++) {
        if (s->constants[i])
            moveValue(M, s->constants[i], sides[i] = r, HaveTagRegisters);
    }
    const EmitArg args[4] = { POINTER(s->realm), REG(sides[0]), s->isUnary ? POINTER(s->ic) : REG(sides[1]), POINTER(s->ic) };
    const uint32_t plainCount = s->isUnary ? 2 : 3;
    const void *operation = s->state.shouldSlowPathRepatch ? s->repatching : s->plain;
    SELF(silentSpill)(j, &s->plans);
    store32_im(M, T((int32_t)SELF(addCallSite)(j, j->origin.semantic)), (Address){ callFrameRegister, offsetof(CallFrame, callSiteIndex) });
    setupArguments(M, plainCount + s->state.shouldSlowPathRepatch, args);
    prepareCallOperation(M, j->vm);
    s->state.slowPathCall = MacroAssembler_moveWithPatch(M, (uint64_t)(uintptr_t)operation, scratchRegister);
    call_r(M, scratchRegister);
    if (r != returnValueGPR)
        move_rr(M, returnValueGPR, r);
    SELF(silentFill)(j, &s->plans);
    checkException(j, operation);
    Jump_linkTo(M, MacroAssembler_jump(M), s->done);
    SELF(addLinkTask)(j, finalizeMathIC, s);
}
static MathICSlowPath *mathICSlowPath(J *j, DFGNode *node, JITMathIC *ic, const void *repatching, const void *plain, bool isUnary)
{
    MathICSlowPath *s = Arena_allocate(j->graph->arena, sizeof *s);
    *s = (MathICSlowPath){ .ic = ic, .repatching = repatching, .plain = plain, .realm = realmOf(j, node), .isUnary = isUnary };
    return s;
}
static bool generateMathIC(J *j, MathICSlowPath *s)
{
    if (!JITMathIC_generateInline(M, s->ic, &s->state, false, false))
        return false;
    DFG_ASSERT(s->state.slowPathJumps.size);
    SELF(silentSavePlans)(j, &s->plans, s->ic->result);
    s->done = MacroAssembler_label(M);
    SELF(addSlowPathGenerator)(j, generateMathICSlowPath, s);
    return true;
}
static CodeBlock *profiledCode(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame); }
static void binaryMathIC(J *j, DFGNode *node, MathICKind kind, JITSnippetKind snippet, const void *repatching, const void *plain)
{
    JITMathIC *ic = SELF(addMathIC)(j, kind, CodeBlock_binaryArithProfileForBytecodeIndex(profiledCode(j, node), node->origin.semantic.bytecodeIndex));
    MAYBE_OPERAND(left);
    MAYBE_OPERAND(right);
    DFG_FPR_TEMPORARY(leftNumber);
    DFG_FPR_TEMPORARY(rightNumber);
    DFG_GPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    ic->left = (SnippetOperand){ .gpr = InvalidReg, .resultType = resultTypeOf(j, CHILD(0)) };
    ic->right = (SnippetOperand){ .gpr = InvalidReg, .resultType = resultTypeOf(j, CHILD(1)) };
    int32_t whole;
    if (isInt32Constant(CHILD(0), &whole))
        setConstant(&ic->left, whole);
    else if (isInt32Constant(CHILD(1), &whole))
        setConstant(&ic->right, whole);
    ic->result = r;
    ic->scratch = DFG_reg(scratch);
    ic->leftFPR = DFG_reg(leftNumber);
    ic->rightFPR = DFG_reg(rightNumber);
    ic->scratchFPR = InvalidReg;
    const bool withoutLeft = JITSnippet_isOperandValidConstant(snippet, &ic->left), withoutRight = JITSnippet_isOperandValidConstant(snippet, &ic->right);
    DFG_ASSERT(!withoutLeft || !withoutRight);
    if (!withoutLeft) {
        left = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(0), false);
        ic->left.gpr = DFG_reg(left);
    }
    if (!withoutRight) {
        right = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(1), false);
        ic->right.gpr = DFG_reg(right);
    }
    MathICSlowPath *s = mathICSlowPath(j, node, ic, repatching, plain, false);
    if (withoutLeft)
        s->constants[0] = DFGNode_constant(DFGEdge_node(CHILD(0)))->value;
    else if (withoutRight)
        s->constants[1] = DFGNode_constant(DFGEdge_node(CHILD(1)))->value;
    if (!generateMathIC(j, s)) {
        if (withoutLeft)
            left = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(0), false);
        else if (withoutRight)
            right = DFGRegisterOperand_begin(j, DFG_JSValue, CHILD(1), false);
        const Reg a = DFG_reg(left), b = DFG_reg(right);
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, plain, r, ARGS(REALM, REG(a), REG(b)));
    }
    SELF(jsValueResult)(j, r, node);
}
NODE(ValueAdd)
{
    if (heapBigIntCall(j, node, OPERATION(AddHeapBigInt)))
        return;
    if (isKnownNotNumber(j, CHILD(0)) || isKnownNotNumber(j, CHILD(1)))
        binaryCall(j, node, OPERATION(ValueAddNotNumber));
    else
        binaryMathIC(j, node, MathIC_Add, JITAddGenerator, OPERATION(ValueAddOptimize), OPERATION(ValueAdd));
}
NODE(ValueSub)
{
    if (!heapBigIntCall(j, node, OPERATION(SubHeapBigInt)))
        binaryMathIC(j, node, MathIC_Sub, JITSubGenerator, OPERATION(ValueSubOptimize), OPERATION(ValueSub));
}
NODE(ValueMul)
{
    if (heapBigIntCall(j, node, OPERATION(MulHeapBigInt)))
        return;
    if (isKnownNotNumber(j, CHILD(0)) || isKnownNotNumber(j, CHILD(1)))
        binaryCall(j, node, OPERATION(ValueMul));
    else
        binaryMathIC(j, node, MathIC_Mul, JITMulGenerator, OPERATION(ValueMulOptimize), OPERATION(ValueMul));
}
NODE(ValueNegate)
{
    JITMathIC *ic = SELF(addMathIC)(j, MathIC_Negate, CodeBlock_unaryArithProfileForBytecodeIndex(profiledCode(j, node), node->origin.semantic.bytecodeIndex));
    DFG_GPR_TEMPORARY(scratch);
    DFG_OPERAND(child, JSValue, CHILD(0));
    const Reg a = DFG_reg(child);
    DFG_GPR_REUSE(result, child);
    const Reg r = DFG_reg(result);
    ic->left = (SnippetOperand){ .gpr = a, .resultType = ResultType_unknownType };
    ic->right = (SnippetOperand){ .gpr = InvalidReg };
    ic->result = r;
    ic->scratch = DFG_reg(scratch);
    ic->leftFPR = ic->rightFPR = ic->scratchFPR = InvalidReg;
    if (!generateMathIC(j, mathICSlowPath(j, node, ic, OPERATION(ArithNegateOptimize), OPERATION(ArithNegate), true))) {
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, OPERATION(ArithNegate), r, ARGS(REALM, REG(a)));
    }
    SELF(jsValueResult)(j, r, node);
}
NODE(Inc) { unaryCall(j, node, OPERATION(Inc)); }
NODE(Dec) { unaryCall(j, node, OPERATION(Dec)); }

typedef void DoubleBinary(MacroAssembler *, FPRReg, FPRReg, FPRReg);
static void doubleBinary(J *j, DFGNode *node, DoubleBinary *emit, bool mayReuseRight)
{
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_OPERAND(op2, SpeculateDouble, CHILD(1));
    DFG_SCOPED result = DFGRegisterOperand_reuse(&op1, mayReuseRight ? &op2 : NULL);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    emit(M, a, b, DFG_reg(result));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
/// Both sides in the same form of Int52 and without a question about overflow, if there can be none.
static bool int52WithoutOverflow(J *j, DFGNode *node, BitsOfRegisters *emit)
{
    DFG_ASSERT(!shouldCheckNegativeZero(node));
    if (shouldCheckOverflow(node) && (couldBe(j, CHILD(0), SpecNonInt32AsInt52) || couldBe(j, CHILD(1), SpecNonInt32AsInt52)))
        return false;
    const DFGRegisterOperandKind kind = whicheverInt52(j, CHILD(0));
    INT52_OPERAND(op1, kind, CHILD(0));
    INT52_OPERAND(op2, kind, CHILD(1));
    DFG_GPR_REUSE(result, op1);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    emit(M, a, b, DFG_reg(result));
    int52ResultIn(j, DFG_reg(result), node, kind);
    return true;
}
static void checkAdd(J *j, Jump overflow, DFGSpeculationRecovery *recovery)
{
    JumpList jumps = { 0 };
    JumpList_append(M, &jumps, overflow);
    SELF(speculationCheck)(j, ExitKind_Overflow, InvalidReg, NULL, &jumps, recovery);
}
NODE(ArithAdd)
{
    if (isBinary(node, DoubleRepUse)) {
        doubleBinary(j, node, addDouble_fff, true);
        return;
    }
    if (isBinary(node, Int52RepUse)) {
        if (int52WithoutOverflow(j, node, add64_rrr))
            return;
        DFG_OPERAND(op1, SpeculateInt52, CHILD(0));
        DFG_OPERAND(op2, SpeculateInt52, CHILD(1));
        DFG_GPR_TEMPORARY(result);
        const Reg r = DFG_reg(result);
        move_rr(M, DFG_reg(op1), r);
        EXIT_IF(Int52Overflow, branchAdd64_crr(M, Overflow, DFG_reg(op2), r));
        SELF(int52Result)(j, r, node);
        return;
    }
    DFG_ASSERT(isBinary(node, Int32Use) && !shouldCheckNegativeZero(node));
    int32_t constant;
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    if (isInt32Constant(CHILD(1), &constant)) {
        DFG_GPR_REUSE(result, op1);
        const Reg a = DFG_reg(op1), r = DFG_reg(result);
        if (!shouldCheckOverflow(node))
            add32_irr(M, ScriptImm(constant), a, r);
        else {
            const Jump overflow = branchAdd32_crir(M, Overflow, a, ScriptImm(constant), r);
            DFGSpeculationRecovery recovery = { .type = DFG_SpeculativeAddImmediate, .dest = a, .src = InvalidReg, .immediate = constant };
            checkAdd(j, overflow, a == r ? &recovery : NULL);
        }
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_REUSE2(result, op1, op2);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    if (!shouldCheckOverflow(node))
        add32_rrr(M, a, b, r);
    else {
        const Jump overflow = branchAdd32_crrr(M, Overflow, a, b, r);
        DFGSpeculationRecovery recovery = { .type = a == r && b == r ? DFG_SpeculativeAddSelf : DFG_SpeculativeAdd, .dest = r, .src = a == r ? b : a };
        checkAdd(j, overflow, a == r || b == r ? &recovery : NULL);
    }
    SELF(strictInt32Result)(j, r, node);
}
NODE(ArithSub)
{
    if (isBinary(node, DoubleRepUse)) {
        doubleBinary(j, node, subDouble_fff, false);
        return;
    }
    if (isBinary(node, Int52RepUse)) {
        if (int52WithoutOverflow(j, node, sub64_rrr))
            return;
        DFG_OPERAND(op1, SpeculateInt52, CHILD(0));
        DFG_OPERAND(op2, SpeculateInt52, CHILD(1));
        DFG_GPR_TEMPORARY(result);
        const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
#if !defined(__x86_64__) && !defined(_M_X64)
        EXIT_IF(Int52Overflow, branchSub64_crrr(M, Overflow, a, b, r));
#else
        move_rr(M, a, r);
        EXIT_IF(Int52Overflow, branchSub64_crr(M, Overflow, b, r));
#endif
        SELF(int52Result)(j, r, node);
        return;
    }
    DFG_ASSERT(isBinary(node, Int32Use) && !shouldCheckNegativeZero(node));
    const bool checks = shouldCheckOverflow(node);
    int32_t constant;
    if (isInt32Constant(CHILD(1), &constant)) {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        const Reg a = DFG_reg(op1), r = DFG_reg(result);
        if (checks)
            EXIT_IF(Overflow, branchSub32_crir(M, Overflow, a, ScriptImm(constant), r));
        else
            sub32_rir(M, a, ScriptImm(constant), r);
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    if (isInt32Constant(CHILD(0), &constant)) {
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        DFG_GPR_TEMPORARY(result);
        const Reg b = DFG_reg(op2), r = DFG_reg(result);
        move32_ir(M, ScriptImm(constant), r);
        if (checks)
            EXIT_IF(Overflow, branchSub32_crr(M, Overflow, b, r));
        else
            sub32_rr(M, b, r);
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    if (checks)
        EXIT_IF(Overflow, branchSub32_crrr(M, Overflow, a, b, r));
    else
        sub32_rrr(M, a, b, r);
    SELF(strictInt32Result)(j, r, node);
}
NODE(ArithNegate)
{
    if (USE(0) == DoubleRepUse) {
        DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
        DFG_FPR_TEMPORARY(result);
        negateDouble_ff(M, DFG_reg(op1), DFG_reg(result));
        SELF(doubleResult)(j, DFG_reg(result), node);
        return;
    }
    if (USE(0) == Int32Use) {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        const Reg r = DFG_reg(result);
        move_rr(M, DFG_reg(op1), r);
        if (!shouldCheckOverflow(node))
            neg32_r(M, r);
        else if (!shouldCheckNegativeZero(node))
            EXIT_IF(Overflow, branchNeg32_cr(M, Overflow, r));
        else {
            EXIT_IF(Overflow, branchTest32_cri(M, Zero, r, T(0x7fffffff)));
            neg32_r(M, r);
        }
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_ASSERT(USE(0) == Int52RepUse && shouldCheckOverflow(node));
    const bool mayOverflow = couldBe(j, CHILD(0), SpecNonInt32AsInt52);
    const DFGRegisterOperandKind kind = mayOverflow ? DFG_SpeculateInt52 : whicheverInt52(j, CHILD(0));
    INT52_OPERAND(op1, kind, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    move_rr(M, DFG_reg(op1), r);
    if (mayOverflow)
        EXIT_IF(Int52Overflow, branchNeg64_cr(M, Overflow, r));
    else
        neg64_r(M, r);
    if (shouldCheckNegativeZero(node))
        EXIT_IF(NegativeZero, branchTest64_crr(M, Zero, r, r));
    int52ResultIn(j, r, node, kind);
}
NODE(ArithMul)
{
    if (isBinary(node, DoubleRepUse)) {
        doubleBinary(j, node, mulDouble_fff, true);
        return;
    }
    if (isBinary(node, Int52RepUse)) {
        DFG_ASSERT(shouldCheckOverflow(node));
        const DFGRegisterOperandKind kind = whicheverInt52(j, CHILD(0));
        INT52_OPERAND(op1, kind, CHILD(0));
        INT52_OPERAND(op2, kind == DFG_SpeculateInt52 ? DFG_SpeculateStrictInt52 : DFG_SpeculateInt52, CHILD(1));
        DFG_GPR_TEMPORARY(result);
        const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
        EXIT_IF(Int52Overflow, branchMul64_crrr(M, Overflow, a, b, r));
        if (shouldCheckNegativeZero(node)) {
            const Jump nonZero = branchTest64_crr(M, NonZero, r, r);
            EXIT_IF(NegativeZero, branch64_cri(M, LessThan, a, T(0)));
            EXIT_IF(NegativeZero, branch64_cri(M, LessThan, b, T(0)));
            Jump_link(M, nonZero);
        }
        SELF(int52Result)(j, r, node);
        return;
    }
    DFG_ASSERT(isBinary(node, Int32Use));
    int32_t constant;
    DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
    if (isInt32Constant(CHILD(1), &constant)) {
        DFG_GPR_TEMPORARY(result);
        const Reg a = DFG_reg(op1), r = DFG_reg(result);
        if (shouldCheckOverflow(node))
            EXIT_IF(Overflow, branchMul32_crir(M, Overflow, a, ScriptImm(constant), r));
        else
            mul32_irr(M, ScriptImm(constant), a, r);
        if (shouldCheckNegativeZero(node) && constant <= 0)
            EXIT_IF(NegativeZero, constant ? branchTest32_crr(M, Zero, r, r) : branchTest32_crr(M, Signed, a, a));
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    if (shouldCheckOverflow(node))
        EXIT_IF(Overflow, branchMul32_crrr(M, Overflow, a, b, r));
    else
        mul32_rrr(M, a, b, r);
    if (shouldCheckNegativeZero(node)) {
        const Jump nonZero = branchTest32_crr(M, NonZero, r, r);
        EXIT_IF(NegativeZero, branchTest32_crr(M, Signed, a, a));
        EXIT_IF(NegativeZero, branchTest32_crr(M, Signed, b, b));
        Jump_link(M, nonZero);
    }
    SELF(strictInt32Result)(j, r, node);
}

#if defined(__x86_64__)
enum { eax = 0, edx = 2 };
/// A copy where `r` is one of the two registers of the division; `copy` says whether there is one to unlock.
static Reg awayFromDivision(J *j, Reg r, bool *copy)
{
    *copy = r == eax || r == edx;
    return *copy ? SELF(allocate)(j) : r;
}
/// / and % of two Int32 in registers: one instruction, and what it cannot do before it.
static void int32Division(J *j, DFGNode *node, bool isMod)
{
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, isMod ? DFG_SpeculateStrictInt32 : DFG_SpeculateInt32, CHILD(0), false);
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    DFG_GPR_SPECIFIC(quotient, eax);
    DFG_GPR_SPECIFIC(remainder, edx);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), result = isMod ? edx : eax;
    bool copiesRight, savesLeft = false;
    const Reg divisor = awayFromDivision(j, b, &copiesRight), temp = copiesRight ? divisor : a == eax ? edx : eax;
    Reg saved = a;
    if (isMod) {
        saved = awayFromDivision(j, a, &savesLeft);
        if (savesLeft)
            move_rr(M, a, saved);
    }
    DFG_ASSERT(temp != a && temp != b);
    add32_irr(M, T(1), b, temp);
    const Jump safeDenominator = branch32_cri(M, Above, temp, T(1));
    JumpList done = { 0 };
    if (shouldCheckOverflow(node)) {
        EXIT_IF(Overflow, branchTest32_crr(M, Zero, b, b));
        EXIT_IF(Overflow, branch32_cri(M, Equal, a, T(INT32_MIN)));
    } else {
        const Jump notZero = branchTest32_crr(M, NonZero, b, b);
        move32_ir(M, T(0), result);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, notZero);
        const Jump notMinimum = branch32_cri(M, NotEqual, a, T(INT32_MIN));
        if (isMod)
            move32_ir(M, T(0), edx);
        else
            zeroExtend32ToWord_rr(M, a, eax);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, notMinimum);
    }
    Jump_link(M, safeDenominator);
    if (!isMod && shouldCheckNegativeZero(node)) {
        const Jump nonZero = branchTest32_crr(M, NonZero, a, a);
        EXIT_IF(NegativeZero, branch32_cri(M, LessThan, b, T(0)));
        Jump_link(M, nonZero);
    }
    if (copiesRight)
        move_rr(M, b, divisor);
    move_rr(M, a, eax);
    x86ConvertToDoubleWord32_rr(M, eax, edx);
    x86Div32_rrr(M, eax, edx, divisor);
    if (copiesRight)
        SELF(unlock)(j, divisor);
    if (!isMod && shouldCheckOverflow(node))
        EXIT_IF(Overflow, branchTest32_crr(M, NonZero, edx, edx));
    if (isMod && shouldCheckNegativeZero(node)) {
        const Jump positive = branch32_cri(M, GreaterThanOrEqual, saved, T(0));
        EXIT_IF(Overflow, branchTest32_crr(M, Zero, edx, edx));
        Jump_link(M, positive);
    }
    if (savesLeft)
        SELF(unlock)(j, saved);
    JumpList_link(M, &done);
    SELF(strictInt32Result)(j, result, node);
}
static void int32ModByConstant(J *j, DFGNode *node, int32_t constant)
{
    DFG_OPERAND(op1, SpeculateStrictInt32, CHILD(0));
    const Reg a = DFG_reg(op1);
    DFG_GPR_SPECIFIC(quotient, eax);
    DFG_GPR_SPECIFIC(remainder, edx);
    DFG_GPR_TEMPORARY(scratch);
    bool saves;
    const Reg saved = awayFromDivision(j, a, &saves);
    if (saves)
        move_rr(M, a, saved);
    move_rr(M, a, eax);
    move32_ir(M, T(constant), DFG_reg(scratch));
    x86ConvertToDoubleWord32_rr(M, eax, edx);
    x86Div32_rrr(M, eax, edx, DFG_reg(scratch));
    if (shouldCheckNegativeZero(node)) {
        const Jump positive = branch32_cri(M, GreaterThanOrEqual, saved, T(0));
        EXIT_IF(Overflow, branchTest32_crr(M, Zero, edx, edx));
        Jump_link(M, positive);
    }
    if (saves)
        SELF(unlock)(j, saved);
    SELF(strictInt32Result)(j, edx, node);
}
static void int52Mod(J *j, DFGNode *node)
{
    DFG_OPERAND(op1, SpeculateStrictInt52, CHILD(0));
    DFG_OPERAND(op2, SpeculateStrictInt52, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_GPR_SPECIFIC(quotient, eax);
    DFG_GPR_SPECIFIC(remainder, edx);
    bool saves, copies;
    const Reg saved = awayFromDivision(j, a, &saves);
    if (saves)
        move_rr(M, a, saved);
    const Reg divisor = awayFromDivision(j, b, &copies);
    if (copies)
        move_rr(M, b, divisor);
    Jump done = { 0 };
    const bool checks = shouldCheckOverflow(node);
    if (checks)
        EXIT_IF(Int52Overflow, branchTest64_crr(M, Zero, divisor, divisor));
    else {
        const Jump notZero = branchTest64_crr(M, NonZero, divisor, divisor);
        move_ir(M, T(0), edx);
        done = MacroAssembler_jump(M);
        Jump_link(M, notZero);
    }
    move_rr(M, saved, eax);
    x86ConvertToQuadWord64_rr(M, eax, edx);
    x86Div64_rrr(M, eax, edx, divisor);
    if (shouldCheckNegativeZero(node)) {
        const Jump positive = branch64_cri(M, GreaterThanOrEqual, saved, T(0));
        EXIT_IF(NegativeZero, branchTest64_crr(M, Zero, edx, edx));
        Jump_link(M, positive);
    }
    if (!checks)
        Jump_link(M, done);
    if (saves)
        SELF(unlock)(j, saved);
    if (copies)
        SELF(unlock)(j, divisor);
    SELF(strictInt52Result)(j, edx, node);
}
#else
static void int32Division(J *j, DFGNode *node, bool isMod)
{
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, isMod ? DFG_SpeculateStrictInt32 : DFG_SpeculateInt32, CHILD(0), false);
    DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_GPR_TEMPORARY(quotient);
    const Reg q = DFG_reg(quotient);
    if (!isMod) {
        DFG_GPR_TEMPORARY(product);
        if (shouldCheckNegativeZero(node)) {
            const Jump nonZero = branchTest32_crr(M, NonZero, a, a);
            EXIT_IF(NegativeZero, branch32_cri(M, LessThan, b, T(0)));
            Jump_link(M, nonZero);
        }
        if (shouldCheckOverflow(node))
            EXIT_IF(Overflow, branchTest32_crr(M, Zero, b, b));
        div32_rrr(M, a, b, q);
        if (shouldCheckOverflow(node)) {
            EXIT_IF(Overflow, branchMul32_crrr(M, Overflow, q, b, DFG_reg(product)));
            EXIT_IF(Overflow, branch32_crr(M, NotEqual, DFG_reg(product), a));
        }
        SELF(strictInt32Result)(j, q, node);
        return;
    }
    Jump done = { 0 };
    if (shouldCheckOverflow(node))
        EXIT_IF(Overflow, branchTest32_crr(M, Zero, b, b));
    else {
        const Jump notZero = branchTest32_crr(M, NonZero, b, b);
        move32_ir(M, T(0), q);
        done = MacroAssembler_jump(M);
        Jump_link(M, notZero);
    }
    div32_rrr(M, a, b, q);
    multiplySub32_rrrr(M, q, b, a, q);
    if (shouldCheckNegativeZero(node)) {
        const Jump positive = branch32_cri(M, GreaterThanOrEqual, a, T(0));
        EXIT_IF(Overflow, branchTest32_crr(M, Zero, q, q));
        Jump_link(M, positive);
    }
    if (!shouldCheckOverflow(node))
        Jump_link(M, done);
    SELF(strictInt32Result)(j, q, node);
}
static void int52Mod(J *j, DFGNode *node)
{
    DFG_OPERAND(op1, SpeculateStrictInt52, CHILD(0));
    DFG_OPERAND(op2, SpeculateStrictInt52, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_GPR_TEMPORARY(quotient);
    DFG_GPR_TEMPORARY(result);
    const Reg q = DFG_reg(quotient), r = DFG_reg(result);
    Jump done = { 0 };
    if (shouldCheckOverflow(node))
        EXIT_IF(Int52Overflow, branchTest64_crr(M, Zero, b, b));
    else {
        const Jump notZero = branchTest64_crr(M, NonZero, b, b);
        move_ir(M, T(0), r);
        done = MacroAssembler_jump(M);
        Jump_link(M, notZero);
    }
    div64_rrr(M, a, b, q);
    mul64_rrr(M, q, b, r);
    sub64_rrr(M, a, r, r);
    if (shouldCheckNegativeZero(node)) {
        const Jump positive = branch64_cri(M, GreaterThanOrEqual, a, T(0));
        EXIT_IF(NegativeZero, branchTest64_crr(M, Zero, r, r));
        Jump_link(M, positive);
    }
    if (!shouldCheckOverflow(node))
        Jump_link(M, done);
    SELF(strictInt52Result)(j, r, node);
}
#endif
NODE(ArithDiv)
{
    if (isBinary(node, DoubleRepUse))
        doubleBinary(j, node, divDouble_fff, false);
    else {
        DFG_ASSERT(isBinary(node, Int32Use));
        int32Division(j, node, false);
    }
}
static void int32ModByPowerOfTwo(J *j, DFGNode *node, int32_t constant)
{
    DFG_OPERAND(op1, SpeculateStrictInt32, CHILD(0));
    const Reg a = DFG_reg(op1);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    move_rr(M, a, r);
    rshift32_ir(M, T(31), r);
    urshift32_ir(M, T(32 - __builtin_ctz((uint32_t)constant)), r);
    add32_rr(M, a, r);
    and32_ir(M, T(-constant), r);
    sub32_rrr(M, a, r, r);
    if (shouldCheckNegativeZero(node)) {
        const Jump positive = branch32_cri(M, GreaterThanOrEqual, a, T(0));
        EXIT_IF(NegativeZero, branchTest32_crr(M, Zero, r, r));
        Jump_link(M, positive);
    }
    SELF(strictInt32Result)(j, r, node);
}
/// compileArithModDoubleByPowerOfTwo with emitDoubleModByPowerOfTwo.
static bool doubleModByPowerOfTwo(J *j, DFGNode *node)
{
    const JSValue value = stateOf(j, CHILD(1))->value;
    if (!supportsFloatingPointRounding() || !value || !JSValue_isNumber(value))
        return false;
    int exponent;
    const double divisor = fabs(JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value));
    if (!isfinite(divisor) || divisor < 1 || frexp(divisor, &exponent) != 0.5)
        return false;
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_FPR_TEMPORARY(result);
    DFG_FPR_TEMPORARY(scratch);
    const Reg a = DFG_reg(op1), r = DFG_reg(result), s = DFG_reg(scratch);
    if (divisor == 1)
        roundTowardZeroDouble_ff(M, a, r);
    else {
        moveDoubleConstant(j, 1 / divisor, s);
        mulDouble_fff(M, a, s, r);
        roundTowardZeroDouble_ff(M, r, r);
        moveDoubleConstant(j, divisor, s);
        mulDouble_fff(M, r, s, r);
    }
    subDouble_fff(M, a, r, r);
    move64ToDouble_if(M, T(INT64_MIN), s);
    andDouble_fff(M, a, s, s);
    orDouble_fff(M, r, s, r);
    SELF(doubleResult)(j, r, node);
    return true;
}
NODE(ArithMod)
{
    int32_t constant;
    if (isBinary(node, Int32Use)) {
        const bool isConstant = isInt32Constant(CHILD(1), &constant);
        if (isConstant && constant > 1 && !(constant & (constant - 1))) {
            int32ModByPowerOfTwo(j, node, constant);
            return;
        }
#if defined(__x86_64__)
        if (isConstant && constant && constant != -1) {
            int32ModByConstant(j, node, constant);
            return;
        }
#endif
        int32Division(j, node, true);
        return;
    }
    if (isBinary(node, Int52RepUse)) {
        int52Mod(j, node);
        return;
    }
    DFG_ASSERT(isBinary(node, DoubleRepUse));
    if (doubleModByPowerOfTwo(j, node))
        return;
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_OPERAND(op2, SpeculateDouble, CHILD(1));
#if !defined(__x86_64__) && !defined(_M_X64)
    DFG_FPR_TEMPORARY(scratch);
    DFG_FPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(temp);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result), s = DFG_reg(scratch);
    SELF(flushRegisters)(j);
    JumpList slow = { 0 };
    const Reg sides[] = { a, b };
    for (uint32_t i = 0; i < 2; i++) {
        truncateDoubleToInt32_fr(M, sides[i], DFG_reg(temp));
        convertInt32ToDouble_rf(M, DFG_reg(temp), s);
        JumpList_append(M, &slow, branchDouble_cff(M, DoubleNotEqualOrUnordered, sides[i], s));
        JumpList_append(M, &slow, branchDoubleWithZero_cf(M, DoubleLessThanOrEqualOrUnordered, sides[i]));
    }
    divDouble_fff(M, a, b, r);
    roundTowardZeroDouble_ff(M, r, r);
    mulDouble_fff(M, r, b, r);
    subDouble_fff(M, a, r, r);
    JumpList_append(M, &slow, branchDoubleWithZero_cf(M, DoubleLessThanAndOrdered, r));
    JumpList_append(M, &slow, branchDouble_cff(M, DoubleGreaterThanOrEqualOrUnordered, r, b));
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slow);
    SELF(callOperationWithoutExceptionCheck)(j, OPERATION(FModDouble), r, ARGS(REG(a), REG(b)));
    Jump_link(M, done);
#else
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    SELF(flushRegisters)(j);
    FPR_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperationWithoutExceptionCheck)(j, OPERATION(FModDouble), r, ARGS(REG(a), REG(b)));
#endif
    SELF(doubleResult)(j, r, node);
}
/// Fixup makes ArithMul out of it, and only FTL makes FiatInt52.
NODE(ArithIMul) { DFG_CRASH("Unexpected node in DFG backend"); }
NODE(FiatInt52) { DFG_CRASH("Unexpected node in DFG backend"); }

NODE(ArithSign)
{
    if (USE(0) == Int32Use) {
        DFG_OPERAND(op1, SpeculateStrictInt32, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_REUSE(scratch, op1);
        const Reg a = DFG_reg(op1), r = DFG_reg(result), s = DFG_reg(scratch);
        rshift32_rir(M, a, T(31), r);
        neg32_rr(M, a, s);
        urshift32_ir(M, T(31), s);
        or32_rr(M, s, r);
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    if (USE(0) != DoubleRepUse) {
        unaryCallForDouble(j, node, OPERATION(ArithSign));
        return;
    }
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_GPR_REUSE(result, op1);
    DFG_FPR_TEMPORARY(zero);
    const Reg a = DFG_reg(op1), r = DFG_reg(result), z = DFG_reg(zero);
    moveZeroToDouble_f(M, z);
    moveDouble_ff(M, a, r);
    const Jump notPositive = branchDouble_cff(M, DoubleLessThanOrEqualOrUnordered, a, z);
    moveDoubleConstant(j, 1.0, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notPositive);
    const Jump notNegative = branchDouble_cff(M, DoubleGreaterThanOrEqualOrUnordered, a, z);
    moveDoubleConstant(j, -1.0, r);
    Jump_link(M, notNegative);
    Jump_link(M, done);
    SELF(doubleResult)(j, r, node);
}
NODE(ArithAbs)
{
    if (USE(0) == Int32Use) {
        DFG_OPERAND(op1, SpeculateStrictInt32, CHILD(0));
        DFG_GPR_REUSE(result, op1);
        DFG_GPR_TEMPORARY(scratch);
        const Reg r = DFG_reg(result), s = DFG_reg(scratch);
        move_rr(M, DFG_reg(op1), r);
        rshift32_rir(M, r, T(31), s);
        add32_rr(M, s, r);
        xor32_rr(M, s, r);
        if (shouldCheckOverflow(node))
            EXIT_IF(Overflow, branchTest32_crr(M, Signed, r, r));
        SELF(strictInt32Result)(j, r, node);
    } else if (USE(0) == DoubleRepUse) {
        DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
        DFG_FPR_TEMPORARY(result);
        absDouble_ff(M, DFG_reg(op1), DFG_reg(result));
        SELF(doubleResult)(j, DFG_reg(result), node);
    } else
        unaryCallForDouble(j, node, OPERATION(ArithAbs));
}
NODE(ArithClz32)
{
    if (USE(0) == Int32Use || USE(0) == KnownInt32Use) {
        DFG_OPERAND(value, SpeculateInt32, CHILD(0));
        DFG_GPR_REUSE(result, value);
        countLeadingZeros32_rr(M, DFG_reg(value), DFG_reg(result));
        SELF(strictInt32Result)(j, DFG_reg(result), node);
        return;
    }
    DFG_OPERAND(op1, JSValue, CHILD(0));
    const Reg a = DFG_reg(op1);
    DFG_GPR_TEMPORARY(result);
    SELF(flushRegisters)(j);
    SELF(callOperation)(j, OPERATION(ArithClz32), DFG_reg(result), ARGS(REALM, REG(a)));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
typedef void DoubleUnary(MacroAssembler *, FPRReg, FPRReg);
static void doubleUnary(J *j, DFGNode *node, DoubleUnary *emit, DoubleUnary *back, const void *operation)
{
    if (USE(0) != DoubleRepUse) {
        unaryCallForDouble(j, node, operation);
        return;
    }
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_GPR_REUSE(result, op1);
    const Reg r = DFG_reg(result);
    emit(M, DFG_reg(op1), r);
    if (back)
        back(M, r, r);
    SELF(doubleResult)(j, r, node);
}
NODE(ArithFRound) { doubleUnary(j, node, convertDoubleToFloat_ff, convertFloatToDouble_ff, OPERATION(ArithFRound)); }
#if !defined(__x86_64__) && !defined(_M_X64)
NODE(ArithF16Round) { doubleUnary(j, node, convertDoubleToFloat16_ff, convertFloat16ToDouble_ff, OPERATION(ArithF16Round)); }
#else
/// The assembler has no form with F16C yet, so a call stands where JavaScriptCore has two instructions.
NODE(ArithF16Round)
{
    if (USE(0) != DoubleRepUse) {
        unaryCallForDouble(j, node, OPERATION(ArithF16Round));
        return;
    }
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    const Reg a = DFG_reg(op1);
    SELF(flushRegisters)(j);
    FPR_RESULT(result);
    SELF(callOperationWithoutExceptionCheck)(j, (const void *)Math_f16round, DFG_reg(result), ARGS(REG(a)));
    SELF(doubleResult)(j, DFG_reg(result), node);
}
#endif
NODE(ArithSqrt) { doubleUnary(j, node, sqrtDouble_ff, NULL, OPERATION(ArithSqrt)); }

static void roundingResult(J *j, DFGNode *node, Reg f)
{
    if (node->opInfo == ArithRoundingMode_Double) {
        SELF(doubleResult)(j, f, node);
        return;
    }
    DFG_GPR_TEMPORARY(whole);
    DFG_FPR_TEMPORARY(scratch);
    JumpList failures = { 0 };
    branchConvertDoubleToInt32(M, f, DFG_reg(whole), &failures, DFG_reg(scratch), node->opInfo == ArithRoundingMode_Int32WithNegativeZeroCheck);
    SELF(speculationCheck)(j, ExitKind_Overflow, InvalidReg, node, &failures, NULL);
    SELF(strictInt32Result)(j, DFG_reg(whole), node);
}
static void rounding(J *j, DFGNode *node, DoubleUnary *emit, const void *forDouble, const void *operation)
{
    if (USE(0) != DoubleRepUse) {
        DFG_ASSERT(USE(0) == UntypedUse);
        unaryCall(j, node, operation);
        return;
    }
    DFG_OPERAND(value, SpeculateDouble, CHILD(0));
    const Reg a = DFG_reg(value);
    if (!supportsFloatingPointRounding()) {
        SELF(flushRegisters)(j);
        FPR_RESULT(rounded);
        SELF(callOperationWithoutExceptionCheck)(j, forDouble, DFG_reg(rounded), ARGS(REG(a)));
        roundingResult(j, node, DFG_reg(rounded));
        return;
    }
    DFG_FPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    emit(M, a, r);
    if (node->op == DFG_ArithRound) {
        DFG_FPR_TEMPORARY(scratch);
        const Reg s = DFG_reg(scratch);
        moveDoubleConstant(j, -0.5, s);
        addDouble_ff(M, r, s);
        const Jump usesCeiled = branchDouble_cff(M, DoubleLessThanOrEqualAndOrdered, s, a);
        moveDoubleConstant(j, -1.0, s);
        addDouble_ff(M, s, r);
        Jump_link(M, usesCeiled);
    }
    roundingResult(j, node, r);
}
NODE(ArithRound) { rounding(j, node, ceilDouble_ff, OPERATION(RoundDouble), OPERATION(ArithRound)); }
NODE(ArithFloor) { rounding(j, node, floorDouble_ff, OPERATION(FloorDouble), OPERATION(ArithFloor)); }
NODE(ArithCeil) { rounding(j, node, ceilDouble_ff, OPERATION(CeilDouble), OPERATION(ArithCeil)); }
NODE(ArithTrunc) { rounding(j, node, truncDouble_ff, OPERATION(TruncDouble), OPERATION(ArithTrunc)); }

static const void *arithUnaryOperation(DFGArithUnaryType type)
{
    switch (type) {
#define DFG_ONE(name, function) case ArithUnary_##name: return OPERATION(Arith##name);
        DFG_ARITH_UNARY_OPS(DFG_ONE)
#undef DFG_ONE
    }
    __builtin_trap();
}
NODE(ArithUnary)
{
    const DFGArithUnaryType type = (DFGArithUnaryType)node->opInfo;
    if (USE(0) != DoubleRepUse) {
        unaryCallForDouble(j, node, arithUnaryOperation(type));
        return;
    }
    const void *function = (const void *)DFG_arithUnaryFunction(type);
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    const Reg a = DFG_reg(op1);
    if (type != ArithUnary_Cos && type != ArithUnary_Sin) {
        SELF(flushRegisters)(j);
        FPR_RESULT(result);
        SELF(callOperationWithoutExceptionCheck)(j, function, DFG_reg(result), ARGS(REG(a)));
        SELF(doubleResult)(j, DFG_reg(result), node);
        return;
    }
    DFG_FPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    DFGRegisterOperand_use(&op1);
    moveZeroToDouble_f(M, r);
    JumpList notZero = { 0 };
    JumpList_append(M, &notZero, branchDouble_cff(M, DoubleNotEqualOrUnordered, a, r));
    if (type == ArithUnary_Cos)
        moveDoubleConstant(j, 1.0, r);
    else
        moveDouble_ff(M, a, r);
    SELF(addSlowPathGeneratorForCall)(j, &notZero, function, r, ARGS(REG(a)));
    SELF(doubleResultUsed)(j, r, node);
}

static uint32_t numChildren(const DFGNode *node) { return node->flags & NodeHasVarArgs ? node->children.list.count : 2; }
static DFGEdge childAt(J *j, DFGNode *node, uint32_t i) { return node->flags & NodeHasVarArgs ? *DFGGraph_varArgChild(j->graph, node, i) : CHILD(i); }
static void minMax(J *j, DFGNode *node, bool isMin)
{
    const uint32_t count = numChildren(node);
    const DFGEdge first = childAt(j, node, 0);
    if (DFGEdge_useKind(first) == Int32Use) {
        DFG_OPERAND(op1, SpeculateStrictInt32, first);
        const RelationalCondition condition = isMin ? GreaterThan : LessThan;
        if (count == 2) {
            DFG_OPERAND(op2, SpeculateStrictInt32, childAt(j, node, 1));
            DFG_GPR_REUSE(result, op1);
            const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
            move_rr(M, a, r);
            moveConditionally32_crrrr(M, condition, r, b, b, r);
            SELF(strictInt32Result)(j, r, node);
            return;
        }
        DFG_GPR_TEMPORARY(result);
        const Reg r = DFG_reg(result);
        move_rr(M, DFG_reg(op1), r);
        for (uint32_t i = 1; i < count; i++) {
            DFG_OPERAND(op2, SpeculateStrictInt32, childAt(j, node, i));
            const Reg b = DFG_reg(op2);
            moveConditionally32_crrrr(M, condition, r, b, b, r);
        }
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(first) == DoubleRepUse);
#if !defined(__x86_64__) && !defined(_M_X64)
    DFG_OPERAND(op1, SpeculateDouble, first);
    DFG_FPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    moveDouble_ff(M, DFG_reg(op1), r);
    for (uint32_t i = 1; i < count; i++) {
        DFG_OPERAND(op2, SpeculateDouble, childAt(j, node, i));
        (isMin ? doubleMin_fff : doubleMax_fff)(M, r, DFG_reg(op2), r);
    }
    SELF(doubleResult)(j, r, node);
#else
    if (count == 2) {
        DFG_OPERAND(op1, SpeculateDouble, first);
        DFG_OPERAND(op2, SpeculateDouble, childAt(j, node, 1));
        DFG_GPR_REUSE(result, op1);
        const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
        JumpList done = { 0 };
        const Jump op1Less = branchDouble_cff(M, isMin ? DoubleLessThanAndOrdered : DoubleGreaterThanAndOrdered, a, b);
        const Jump notEqual = branchDouble_cff(M, DoubleNotEqualOrUnordered, a, b);
        (isMin ? orDouble_fff : andDouble_fff)(M, a, b, r);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, notEqual);
        const Jump op2Less = branchDouble_cff(M, isMin ? DoubleGreaterThanAndOrdered : DoubleLessThanAndOrdered, a, b);
        addDouble_fff(M, a, b, r);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, op2Less);
        moveDouble_ff(M, b, r);
        if (a != r)
            JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, op1Less);
        if (a != r)
            moveDouble_ff(M, a, r);
        JumpList_link(M, &done);
        SELF(doubleResult)(j, r, node);
        return;
    }
    DFG_GPR_TEMPORARY(buffer);
    const Reg to = DFG_reg(buffer);
    move_ir(M, T((int64_t)(uintptr_t)VM_scratchBufferForSize(j->vm, sizeof(double) * count)->values), to);
    for (uint32_t i = 0; i < count; i++) {
        DFG_OPERAND(op, SpeculateDouble, childAt(j, node, i));
        storeDouble_fm(M, DFG_reg(op), (Address){ to, (int32_t)(sizeof(double) * i) });
    }
    SELF(flushRegisters)(j);
    FPR_RESULT(result);
    SELF(callOperationWithoutExceptionCheck)(j, isMin ? OPERATION(ArithMinMultipleDouble) : OPERATION(ArithMaxMultipleDouble), DFG_reg(result), ARGS(REG(to), NUMBER(count)));
    SELF(doubleResult)(j, DFG_reg(result), node);
#endif
}
NODE(ArithMin) { minMax(j, node, true); }
NODE(ArithMax) { minMax(j, node, false); }

/// Multiplies as long as the exponent has bits. `x` and `y` are overwritten; falls out where the exponent is too large or negative. The answer jumps over the call.
static Jump powIntegerFastPath(J *j, FPRReg x, GPRReg y, FPRReg result)
{
    const Jump skipFastPath = branch32_cri(M, Above, y, T(maxExponentForIntegerMathPow));
    moveDoubleConstant(j, 1.0, result);
    const Label loop = MacroAssembler_label(M);
    const Jump isEven = branchTest32_cri(M, Zero, y, T(1));
    mulDouble_ff(M, x, result);
    Jump_link(M, isEven);
    mulDouble_ff(M, x, x);
    rshift32_ir(M, T(1), y);
    Jump_linkTo(M, branchTest32_crr(M, NonZero, y, y), loop);
    const Jump skipSlowPath = MacroAssembler_jump(M);
    Jump_link(M, skipFastPath);
    return skipSlowPath;
}
/// x ** 0.5 and x ** -0.5: a root, but not for 0, -0 and -Infinity.
static void powByHalf(J *j, DFGNode *node, bool isNegative)
{
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_FPR_TEMPORARY(scratch);
    DFG_FPR_TEMPORARY(result);
    const Reg x = DFG_reg(op1), r = DFG_reg(result), s = DFG_reg(scratch);
    JumpList done = { 0 };
    moveZeroToDouble_f(M, r);
    const Jump isZero = branchDouble_cff(M, DoubleEqualAndOrdered, x, r);
    moveDoubleConstant(j, -INFINITY, r);
    const Jump isMinusInfinity = branchDouble_cff(M, DoubleEqualAndOrdered, x, r);
    if (isNegative) {
        moveDoubleConstant(j, 1.0, r);
        sqrtDouble_ff(M, x, s);
        divDouble_fff(M, r, s, r);
    } else
        sqrtDouble_ff(M, x, r);
    JumpList_append(M, &done, MacroAssembler_jump(M));
    Jump_link(M, isNegative ? isZero : isMinusInfinity);
    moveDoubleConstant(j, INFINITY, r);
    if (isNegative) {
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, isMinusInfinity);
        moveZeroToDouble_f(M, r);
    } else
        Jump_link(M, isZero);
    JumpList_link(M, &done);
    SELF(doubleResult)(j, r, node);
}
NODE(ArithPow)
{
    if (USE(1) == Int32Use) {
        DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        const Reg x = DFG_reg(op1), y = DFG_reg(op2);
        DFG_FPR_TEMPORARY(yAsDouble);
        SELF(flushRegisters)(j);
        FPR_RESULT(result);
        DFG_FPR_TEMPORARY(xCopy);
        DFG_GPR_TEMPORARY(counter);
        moveDouble_ff(M, x, DFG_reg(xCopy));
        move_rr(M, y, DFG_reg(counter));
        const Jump done = powIntegerFastPath(j, DFG_reg(xCopy), DFG_reg(counter), DFG_reg(result));
        convertInt32ToDouble_rf(M, y, DFG_reg(yAsDouble));
        SELF(callOperationWithoutExceptionCheck)(j, OPERATION(MathPow), DFG_reg(result), ARGS(REG(x), REG(DFG_reg(yAsDouble))));
        Jump_link(M, done);
        SELF(doubleResult)(j, DFG_reg(result), node);
        return;
    }
    double exponent;
    if (DFGEdge_node(CHILD(1))->op == DFG_DoubleConstant && isDoubleConstant(CHILD(1), &exponent) && fabs(exponent) == 0.5) {
        powByHalf(j, node, exponent < 0);
        return;
    }
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_OPERAND(op2, SpeculateDouble, CHILD(1));
    const Reg x = DFG_reg(op1), y = DFG_reg(op2);
    SELF(flushRegisters)(j);
    FPR_RESULT(result);
    DFG_FPR_TEMPORARY(xCopy);
    DFG_FPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(yInteger);
    JumpList failed = { 0 };
    branchConvertDoubleToInt32(M, y, DFG_reg(yInteger), &failed, DFG_reg(scratch), false);
    moveDouble_ff(M, x, DFG_reg(xCopy));
    const Jump done = powIntegerFastPath(j, DFG_reg(xCopy), DFG_reg(yInteger), DFG_reg(result));
    JumpList_link(M, &failed);
    SELF(callOperationWithoutExceptionCheck)(j, OPERATION(MathPow), DFG_reg(result), ARGS(REG(x), REG(y)));
    Jump_link(M, done);
    SELF(doubleResult)(j, DFG_reg(result), node);
}
NODE(ArithRandom)
{
    WeakRandom *random = JSGlobalObject_weakRandom(realmOf(j, node));
    const AbsoluteAddress low = { &random->low }, high = { &random->high };
    DFG_GPR_TEMPORARY(temp1);
    DFG_GPR_TEMPORARY(temp2);
    DFG_GPR_TEMPORARY(temp3);
    DFG_FPR_TEMPORARY(result);
    const Reg x = DFG_reg(temp1), y = DFG_reg(temp2), t = DFG_reg(temp3), f = DFG_reg(result);
    load64_ar(M, low, x);
    load64_ar(M, high, y);
    store64_ra(M, y, low);
    lshift64_rir(M, x, T(23), t);
    xor64_rr(M, t, x);
    urshift64_rir(M, x, T(17), t);
    xor64_rr(M, t, x);
    urshift64_rir(M, y, T(26), t);
    xor64_rr(M, y, t);
    xor64_rr(M, t, x);
    store64_ra(M, x, high);
    add64_rr(M, y, x);
    move_ir(M, T((INT64_C(1) << 53) - 1), t);
    and64_rr(M, t, x);
    convertInt64ToDouble_rf(M, x, f);
    static const double scale = 1.0 / (UINT64_C(1) << 53);
    move_ir(M, T((int64_t)(uintptr_t)&scale), y);
    mulDouble_mf(M, (Address){ y, 0 }, f);
    SELF(doubleResult)(j, f, node);
}
