/// Nodes with numbers: Arith*, Value* with an arithmetic operator, the conversions between int32, 52 bits, double and value. Follows ftl/FTLLowerDFGToB3.cpp of JavaScriptCore (BSD), the lowering of numbers.
#include "ftl.h"
#include <stdlib.h>
#include "AssemblyHelpers.h"
#include "DFGSpeculativeJITArithWanted.h"
#include "FTLLowerSupport.h"
#include "FTLSlowPathCall.h"
#include "JITSnippets.h"
#include "LinkBuffer.h"
#include "baseline.h"
#include "code_block.h"
#include "dfg_codegen.h"
#include "layout.h"
#include "operations.h"
#include "profile.h"

#define SELF(name) FTLLowerDFGToB3_##name
#define USE(e) DFGEdge_useKind(e)

static DFGArithMode arithMode(const DFGNode *node) { return (DFGArithMode)node->opInfo; }
static bool shouldCheckOverflow(FTLLowerDFGToB3 *l, const DFGNode *node)
{
    switch (arithMode(node)) {
    case ArithMode_Unchecked: case ArithMode_DoOverflow: return false;
    case ArithMode_CheckOverflow: case ArithMode_CheckOverflowAndNegativeZero: return true;
    case ArithMode_NotSet: break;
    }
    FTL_CRASH("a node without an ArithMode");
}
static bool shouldCheckNegativeZero(const DFGNode *node) { return arithMode(node) == ArithMode_CheckOverflowAndNegativeZero; }
static void leaveIfOverflow(FTLLowerDFGToB3 *l, B3CheckValue *result) { SELF(blessSpeculation)(l, result, ExitKind_Overflow, FTL_NO_VALUE, NULL, l->origin); }

static void addOrSub(FTLLowerDFGToB3 *l, DFGNode *node, bool isSub)
{
    FTLOutput *o = &l->out;
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use == Int32Use) {
        LValue left = SELF(lowInt32)(l, FTL_CHILD1), right = SELF(lowInt32)(l, FTL_CHILD2);
        if (!shouldCheckOverflow(l, node)) {
            SELF(setInt32)(l, isSub ? FTLOutput_sub(o, left, right) : FTLOutput_add(o, left, right));
            return;
        }
        B3CheckValue *result = isSub ? FTLOutput_speculateSub(o, left, right) : FTLOutput_speculateAdd(o, left, right);
        leaveIfOverflow(l, result);
        SELF(setInt32)(l, (LValue)result);
        return;
    }
    if (use == Int52RepUse) {
        if (!shouldCheckOverflow(l, node)
            || (!DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD1), SpecNonInt32AsInt52) && !DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD2), SpecNonInt32AsInt52))) {
            FTLInt52Kind kind;
            LValue left = SELF(lowWhicheverInt52)(l, FTL_CHILD1, &kind), right = SELF(lowInt52OfKind)(l, FTL_CHILD2, kind);
            SELF(setInt52OfKind)(l, isSub ? FTLOutput_sub(o, left, right) : FTLOutput_add(o, left, right), kind);
            return;
        }
        LValue left = SELF(lowInt52)(l, FTL_CHILD1), right = SELF(lowInt52)(l, FTL_CHILD2);
        B3CheckValue *result = isSub ? FTLOutput_speculateSub(o, left, right) : FTLOutput_speculateAdd(o, left, right);
        leaveIfOverflow(l, result);
        SELF(setInt52)(l, (LValue)result);
        return;
    }
    FTL_ASSERT(use == DoubleRepUse);
    LValue left = SELF(lowDouble)(l, FTL_CHILD1), right = SELF(lowDouble)(l, FTL_CHILD2);
    SELF(setDouble)(l, isSub ? FTLOutput_doubleSub(o, left, right) : FTLOutput_doubleAdd(o, left, right));
}
FTL_NODE(ArithAdd) { addOrSub(l, node, false); }
FTL_NODE(ArithSub) { addOrSub(l, node, true); }

FTL_NODE(DoubleRep)
{
    FTLOutput *o = &l->out;
    switch ((int)USE(FTL_CHILD1)) {
    case RealNumberUse: {
        LValue value = SELF(lowJSValueManual)(l, FTL_CHILD1), number = SELF(unboxDouble)(l, value, NULL);
        LBasicBlock intCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
        FTLValueFromBlock from[2] = { FTLOutput_anchor(o, number) };
        FTLOutput_branch(o, FTLOutput_doubleEqual(o, number, number), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(intCase));
        LBasicBlock lastNext = FTLOutput_appendTo(o, intCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), FTL_CHILD1, SpecBytecodeRealNumber, SELF(isNotInt32)(l, value, SELF(provenType)(l, FTL_CHILD1) & ~SpecDoubleReal));
        from[1] = FTLOutput_anchor(o, FTLOutput_intToDouble(o, SELF(unboxInt32)(l, value)));
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
        SELF(setDouble)(l, FTLOutput_phi(o, B3_Double, 2, from));
        return;
    }
    case Int32Use:
        SELF(setDouble)(l, FTLOutput_intToDouble(o, SELF(lowInt32)(l, FTL_CHILD1)));
        return;
    case NotCellNorBigIntUse: case NumberUse: {
        LValue value = SELF(lowJSValueManual)(l, FTL_CHILD1);
        LBasicBlock intCase = FTLOutput_newBlock(o), doubleTesting = FTLOutput_newBlock(o), doubleCase = FTLOutput_newBlock(o), nonDoubleCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
        FTLValueFromBlock from[6];
        FTLOutput_branch(o, SELF(isNotInt32)(l, value, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_unsure(doubleTesting), FTLWeightedTarget_unsure(intCase));
        LBasicBlock lastNext = FTLOutput_appendTo(o, intCase, doubleTesting);
        from[0] = FTLOutput_anchor(o, FTLOutput_intToDouble(o, SELF(unboxInt32)(l, value)));
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, doubleTesting, doubleCase);
        FTLOutput_branch(o, SELF(isNumber)(l, value, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_usually(doubleCase), FTLWeightedTarget_rarely(nonDoubleCase));
        FTLOutput_appendTo(o, doubleCase, nonDoubleCase);
        from[1] = FTLOutput_anchor(o, SELF(unboxDouble)(l, value, NULL));
        FTLOutput_jump(o, continuation);
        if (USE(FTL_CHILD1) == NumberUse) {
            FTLOutput_appendTo(o, nonDoubleCase, continuation);
            FTL_TYPE_CHECK(FTL_jsValueValue(value), FTL_CHILD1, SpecBytecodeNumber, o->booleanTrue);
            FTLOutput_unreachable(o);
            FTLOutput_appendTo(o, continuation, lastNext);
            SELF(setDouble)(l, FTLOutput_phi(o, B3_Double, 2, from));
            return;
        }
        static const struct { JSValue value; double number; } others[] = { { ValueUndefined, __builtin_nan("") }, { ValueNull, 0 }, { ValueTrue, 1 } };
        LBasicBlock test = nonDoubleCase;
        for (uint32_t i = 0; i < 3; i++) {
            LBasicBlock is = FTLOutput_newBlock(o), isNot = FTLOutput_newBlock(o);
            FTLOutput_appendTo(o, test, is);
            FTLOutput_branch(o, FTLOutput_equal(o, value, FTLOutput_constInt64(o, (int64_t)others[i].value)), FTLWeightedTarget_unsure(is), FTLWeightedTarget_unsure(isNot));
            FTLOutput_appendTo(o, is, isNot);
            from[2 + i] = FTLOutput_anchor(o, FTLOutput_constDouble(o, others[i].number));
            FTLOutput_jump(o, continuation);
            test = isNot;
        }
        FTLOutput_appendTo(o, test, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), FTL_CHILD1, ~SpecCellCheck & ~SpecBigInt, FTLOutput_notEqual(o, value, FTLOutput_constInt64(o, ValueFalse)));
        from[5] = FTLOutput_anchor(o, FTLOutput_constDouble(o, 0));
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
        SELF(setDouble)(l, FTLOutput_phi(o, B3_Double, 6, from));
        return;
    }
    case Int52RepUse:
        SELF(setDouble)(l, SELF(strictInt52ToDouble)(l, SELF(lowStrictInt52)(l, FTL_CHILD1)));
        return;
    }
    FTL_CRASH("a use kind");
}

FTL_NODE(ValueRep)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == Int52RepUse) {
        SELF(setJSValue)(l, SELF(strictInt52ToJSValue)(l, SELF(lowStrictInt52)(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == DoubleRepUse);
    LValue value = SELF(lowDouble)(l, FTL_CHILD1);
    if (DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD1), SpecDoubleImpureNaN))
        value = FTLOutput_purifyNaN(o, value);
    if (node->opInfo && DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD1), SpecAnyIntAsDouble)) {
        LValue asInt = FTLOutput_doubleToInt32(o, value), isExact = FTLOutput_doubleEqual(o, FTLOutput_intToDouble(o, asInt), value);
        LValue notNegativeZero = FTLOutput_bitOr(o, FTLOutput_notZero32(o, asInt), FTLOutput_isZero64(o, FTLOutput_bitCast(o, value, B3_Int64)));
        SELF(setJSValue)(l, FTLOutput_select(o, FTLOutput_bitAnd(o, isExact, notNegativeZero), SELF(boxInt32)(l, asInt), SELF(boxDouble)(l, value)));
        return;
    }
    SELF(setJSValue)(l, SELF(boxDouble)(l, value));
}

FTL_NODE(Int52Rep)
{
    FTLOutput *o = &l->out;
    const bool canIgnoreNegativeZero = !(DFGNode_arithNodeFlags(node) & NodeBytecodeNeedsNegZero);
    switch ((int)USE(FTL_CHILD1)) {
    case Int32Use:
        SELF(setStrictInt52)(l, FTLOutput_signExt32To64(o, SELF(lowInt32)(l, FTL_CHILD1)));
        return;
    case AnyIntUse: case RealNumberUse:
        SELF(setStrictInt52)(l, SELF(jsValueToStrictInt52)(l, FTL_CHILD1, SELF(lowJSValueManual)(l, FTL_CHILD1), canIgnoreNegativeZero));
        return;
    case DoubleRepAnyIntUse: case DoubleRepRealUse: {
        LValue result = SELF(doubleToStrictInt52)(l, ExitKind_Int52Overflow, DFGEdge_node(FTL_CHILD1), SELF(lowDouble)(l, FTL_CHILD1), canIgnoreNegativeZero);
        SELF(simulatedTypeCheck)(l, FTL_CHILD1, USE(FTL_CHILD1) == DoubleRepAnyIntUse ? SpecAnyIntAsDouble : SpecDoubleReal);
        SELF(setStrictInt52)(l, result);
        return;
    }
    }
    FTL_CRASH("a use kind");
}

static LValue realmOf(FTLLowerDFGToB3 *l) { return SELF(weakPointer)(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject); }
/// The operand of a node that takes any value: an operation makes the number.
#define DOUBLE_OF_ANY(name) SELF(setDouble)(l, FTL_VM_CALL(l, B3_Double, name, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1)))

/// -0 instead of 0 if one of the two is negative.
static void leaveIfNegativeZero(FTLLowerDFGToB3 *l, LValue isNotZero, LValue left, LValue right, LValue zero)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, isNotZero, FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(slowCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, slowCase, continuation);
    SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, FTLOutput_lessThan(o, FTLOutput_bitOr(o, left, right), zero));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
FTL_NODE(ArithMul)
{
    FTLOutput *o = &l->out;
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use == Int32Use) {
        LValue left = SELF(lowInt32)(l, FTL_CHILD1), right = SELF(lowInt32)(l, FTL_CHILD2), result;
        if (!shouldCheckOverflow(l, node))
            result = FTLOutput_mul(o, left, right);
        else {
            B3CheckValue *check = FTLOutput_speculateMul(o, left, right);
            leaveIfOverflow(l, check);
            result = (LValue)check;
        }
        if (shouldCheckNegativeZero(node))
            leaveIfNegativeZero(l, FTLOutput_notZero32(o, result), left, right, o->int32Zero);
        SELF(setInt32)(l, result);
        return;
    }
    if (use == Int52RepUse) {
        FTLInt52Kind kind;
        LValue left = SELF(lowWhicheverInt52)(l, FTL_CHILD1, &kind), right = SELF(lowInt52OfKind)(l, FTL_CHILD2, FTLInt52Kind_opposite(kind));
        B3CheckValue *result = FTLOutput_speculateMul(o, left, right);
        leaveIfOverflow(l, result);
        if (shouldCheckNegativeZero(node))
            leaveIfNegativeZero(l, FTLOutput_notZero64(o, (LValue)result), left, right, o->int64Zero);
        SELF(setInt52)(l, (LValue)result);
        return;
    }
    FTL_ASSERT(use == DoubleRepUse);
    LValue left = SELF(lowDouble)(l, FTL_CHILD1), right = SELF(lowDouble)(l, FTL_CHILD2);
    SELF(setDouble)(l, FTLOutput_doubleMul(o, left, right));
}

FTL_NODE(ArithDiv)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        LValue left = SELF(lowDouble)(l, FTL_CHILD1), right = SELF(lowDouble)(l, FTL_CHILD2);
        SELF(setDouble)(l, FTLOutput_doubleDiv(o, left, right));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == Int32Use);
    LValue numerator = SELF(lowInt32)(l, FTL_CHILD1), denominator = SELF(lowInt32)(l, FTL_CHILD2);
    if (shouldCheckNegativeZero(node)) {
        LBasicBlock zeroNumerator = FTLOutput_newBlock(o), numeratorContinuation = FTLOutput_newBlock(o);
        FTLOutput_branch(o, FTLOutput_isZero32(o, numerator), FTLWeightedTarget_rarely(zeroNumerator), FTLWeightedTarget_usually(numeratorContinuation));
        LBasicBlock lastNext = FTLOutput_appendTo(o, zeroNumerator, numeratorContinuation);
        SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, FTLOutput_lessThan(o, denominator, o->int32Zero));
        FTLOutput_jump(o, numeratorContinuation);
        FTLOutput_appendTo(o, numeratorContinuation, lastNext);
    }
    if (!shouldCheckOverflow(l, node)) {
        SELF(setInt32)(l, FTLOutput_chillDiv(o, numerator, denominator));
        return;
    }
    LBasicBlock unsafeDenominator = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, FTLOutput_above(o, FTLOutput_add(o, denominator, o->int32One), o->int32One), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(unsafeDenominator));
    LBasicBlock lastNext = FTLOutput_appendTo(o, unsafeDenominator, continuation);
    SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_bitOr(o, FTLOutput_isZero32(o, denominator), FTLOutput_equal(o, numerator, FTLOutput_constInt32(o, INT32_MIN))));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    LValue result = FTLOutput_div(o, numerator, denominator);
    SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_notEqual(o, FTLOutput_mul(o, result, denominator), numerator));
    SELF(setInt32)(l, result);
}

FTL_NODE(ArithNegate)
{
    FTLOutput *o = &l->out;
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use == Int32Use) {
        LValue value = SELF(lowInt32)(l, FTL_CHILD1), result;
        if (!shouldCheckOverflow(l, node))
            result = FTLOutput_neg(o, value);
        else if (!shouldCheckNegativeZero(node)) {
            B3CheckValue *check = FTLOutput_speculateSub(o, o->int32Zero, value);
            leaveIfOverflow(l, check);
            result = (LValue)check;
        } else {
            SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_testIsZero32(o, value, FTLOutput_constInt32(o, INT32_MAX)));
            result = FTLOutput_neg(o, value);
        }
        SELF(setInt32)(l, result);
        return;
    }
    if (use == Int52RepUse) {
        if (!DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD1), SpecNonInt32AsInt52)) {
            FTLInt52Kind kind;
            LValue result = FTLOutput_neg(o, SELF(lowWhicheverInt52)(l, FTL_CHILD1, &kind));
            if (shouldCheckNegativeZero(node))
                SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, FTLOutput_isZero64(o, result));
            SELF(setInt52OfKind)(l, result, kind);
            return;
        }
        B3CheckValue *result = FTLOutput_speculateSub(o, o->int64Zero, SELF(lowInt52)(l, FTL_CHILD1));
        SELF(blessSpeculation)(l, result, ExitKind_Int52Overflow, FTL_NO_VALUE, NULL, l->origin);
        if (shouldCheckNegativeZero(node))
            SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, FTLOutput_isZero64(o, (LValue)result));
        SELF(setInt52)(l, (LValue)result);
        return;
    }
    FTL_ASSERT(use == DoubleRepUse);
    SELF(setDouble)(l, FTLOutput_doubleNeg(o, SELF(lowDouble)(l, FTL_CHILD1)));
}

FTL_NODE(ArithSign)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == Int32Use) {
        LValue value = SELF(lowInt32)(l, FTL_CHILD1), by = FTLOutput_constInt32(o, 31);
        SELF(setInt32)(l, FTLOutput_bitOr(o, FTLOutput_aShr(o, value, by), FTLOutput_lShr(o, FTLOutput_neg(o, value), by)));
        return;
    }
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        LValue value = SELF(lowDouble)(l, FTL_CHILD1), zero = FTLOutput_constDouble(o, 0);
        LValue notPositive = FTLOutput_select(o, FTLOutput_doubleLessThan(o, value, zero), FTLOutput_constDouble(o, -1), value);
        SELF(setDouble)(l, FTLOutput_select(o, FTLOutput_doubleGreaterThan(o, value, zero), FTLOutput_constDouble(o, 1), notPositive));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    DOUBLE_OF_ANY(ArithSign);
}
FTL_NODE(ArithAbs)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == Int32Use) {
        LValue value = SELF(lowInt32)(l, FTL_CHILD1), mask = FTLOutput_aShr(o, value, FTLOutput_constInt32(o, 31)), result = FTLOutput_bitXor(o, mask, FTLOutput_add(o, mask, value));
        if (shouldCheckOverflow(l, node))
            SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_lessThan(o, result, o->int32Zero));
        SELF(setInt32)(l, result);
        return;
    }
    if (USE(FTL_CHILD1) == DoubleRepUse) {
        SELF(setDouble)(l, FTLOutput_doubleAbs(o, SELF(lowDouble)(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    DOUBLE_OF_ANY(ArithAbs);
}
FTL_NODE(ArithClz32)
{
    if (USE(FTL_CHILD1) == Int32Use || USE(FTL_CHILD1) == KnownInt32Use) {
        SELF(setInt32)(l, FTLOutput_ctlz32(&l->out, SELF(lowInt32)(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    SELF(setInt32)(l, FTL_VM_CALL(l, B3_Int32, ArithClz32, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1)));
}
FTL_NODE(ArithSqrt)
{
    if (USE(FTL_CHILD1) == DoubleRepUse)
        SELF(setDouble)(l, FTLOutput_doubleSqrt(&l->out, SELF(lowDouble)(l, FTL_CHILD1)));
    else
        DOUBLE_OF_ANY(ArithSqrt);
}

FTL_NODE(ArithMin) { FTLLowerDFGToB3_compileArithMax(l, node); }
FTL_NODE(ArithMax)
{
    FTLOutput *o = &l->out;
    const bool isMin = node->op == DFG_ArithMin;
    LValue left = NULL;
    DFGUseKind use = Int32Use;
    DFG_DO_TO_CHILDREN(l->graph, node, e) {
        use = USE(*e);
        FTL_ASSERT(use == Int32Use || use == DoubleRepUse);
        LValue right = use == Int32Use ? SELF(lowInt32)(l, *e) : SELF(lowDouble)(l, *e);
        if (!left)
            left = right;
        else if (use == Int32Use)
            left = FTLOutput_select(o, isMin ? FTLOutput_lessThan(o, left, right) : FTLOutput_lessThan(o, right, left), left, right);
        else
            left = isMin ? FTLOutput_doubleMin(o, left, right) : FTLOutput_doubleMax(o, left, right);
    }
    if (use == Int32Use)
        SELF(setInt32)(l, left);
    else
        SELF(setDouble)(l, left);
}

FTL_NODE(ArithBitNot) { SELF(setInt32)(l, FTLOutput_bitNot(&l->out, SELF(lowInt32)(l, FTL_CHILD1))); }
#define BITS(name, function) \
    FTL_NODE(name) \
    { \
        LValue left = SELF(lowInt32)(l, FTL_CHILD1), right = SELF(lowInt32)(l, FTL_CHILD2); \
        SELF(setInt32)(l, function(&l->out, left, right)); \
    }
#define SHIFT(name, function) \
    FTL_NODE(name) \
    { \
        LValue left = SELF(lowInt32)(l, FTL_CHILD1), right = SELF(lowInt32)(l, FTL_CHILD2); \
        SELF(setInt32)(l, function(&l->out, left, FTLOutput_bitAnd(&l->out, right, FTLOutput_constInt32(&l->out, 31)))); \
    }
BITS(ArithIMul, FTLOutput_mul) BITS(ArithBitAnd, FTLOutput_bitAnd) BITS(ArithBitOr, FTLOutput_bitOr) BITS(ArithBitXor, FTLOutput_bitXor)
SHIFT(ArithBitRShift, FTLOutput_aShr) SHIFT(ArithBitLShift, FTLOutput_shl) SHIFT(ArithBitURShift, FTLOutput_lShr)

FTL_NODE(UInt32ToNumber)
{
    LValue value = SELF(lowInt32)(l, FTL_CHILD1);
    if (arithMode(node) == ArithMode_DoOverflow) {
        SELF(setStrictInt52)(l, FTLOutput_zeroExtPtr(&l->out, value));
        return;
    }
    SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_lessThan(&l->out, value, l->out.int32Zero));
    SELF(setInt32)(l, value);
}
FTL_NODE(DoubleAsInt32) { SELF(setInt32)(l, SELF(convertDoubleToInt32)(l, SELF(lowDouble)(l, FTL_CHILD1), shouldCheckNegativeZero(node))); }
FTL_NODE(PurifyNaN)
{
    LValue value = SELF(lowDouble)(l, FTL_CHILD1);
    SELF(setDouble)(l, DFGAbstractValue_couldBeType(SELF(abstractValue)(l, FTL_CHILD1), SpecDoubleImpureNaN) ? FTLOutput_purifyNaN(&l->out, value) : value);
}

/// doubleToInt32: ToInt32 of a double. x64 cuts to 64 bits and calls for what does not fit; arm64 has an instruction for it, or asks whether the number lies in the range first.
#if defined(__x86_64__) || defined(_M_X64)
static LValue doubleToInt32(FTLLowerDFGToB3 *l, LValue number)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LValue wide = FTLOutput_doubleToInt64(o, number);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, FTLOutput_castToInt32(o, wide)) };
    FTLOutput_branch(o, FTLOutput_equal(o, wide, FTLOutput_constInt64(o, INT64_MIN)), FTLWeightedTarget_rarely(slowPath), FTLWeightedTarget_usually(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(o, slowPath, continuation);
    from[1] = FTLOutput_anchor(o, FTLOutput_castToInt32(o, FTLOutput_callWithoutSideEffects(o, B3_Int64, (const void *)operationToInt32SensibleSlow, 1, &number)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Int32, 2, from);
}
#else
static void generateDoubleToInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)data, convertDoubleToInt32UsingJavaScriptSemantics_fr(jit, params->reps[1].reg, params->reps[0].reg); }
static LValue doubleToInt32(FTLLowerDFGToB3 *l, LValue number)
{
    FTLOutput *o = &l->out;
    if (CPUFeatures_supported() & CPU_ARM64_JSCVT) {
        B3PatchpointValue *p = FTLOutput_patchpoint(o, B3_Int32);
        B3StackmapValue_append(l->proc, &p->stackmap, number, B3ValueRep_make(B3ValueRep_SomeRegister));
        B3StackmapValue_setGenerator(&p->stackmap, generateDoubleToInt32, NULL);
        p->effects = (B3Effects){ 0 };
        return (LValue)p;
    }
    LBasicBlock greatEnough = FTLOutput_newBlock(o), withinRange = FTLOutput_newBlock(o), slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, FTLOutput_doubleGreaterThanOrEqual(o, number, FTLOutput_constDouble(o, -(double)INT32_MAX)), FTLWeightedTarget_unsure(greatEnough), FTLWeightedTarget_unsure(slowPath));
    LBasicBlock lastNext = FTLOutput_appendTo(o, greatEnough, withinRange);
    FTLOutput_branch(o, FTLOutput_doubleLessThanOrEqual(o, number, FTLOutput_constDouble(o, INT32_MAX)), FTLWeightedTarget_unsure(withinRange), FTLWeightedTarget_unsure(slowPath));
    FTLOutput_appendTo(o, withinRange, slowPath);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, FTLOutput_doubleToInt32(o, number)) };
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    from[1] = FTLOutput_anchor(o, FTLOutput_castToInt32(o, FTLOutput_callWithoutSideEffects(o, B3_Int64, (const void *)operationToInt32, 1, &number)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Int32, 2, from);
}
#endif
/// numberOrNotCellNorBigIntToInt32.
static LValue valueToInt32(FTLLowerDFGToB3 *l, DFGEdge e, LValue value)
{
    FTLOutput *o = &l->out;
    const bool isNumberUse = USE(e) == NumberUse;
    LBasicBlock intCase = FTLOutput_newBlock(o), notIntCase = FTLOutput_newBlock(o);
    LBasicBlock doubleCase = isNumberUse ? NULL : FTLOutput_newBlock(o), notNumberCase = isNumberUse ? NULL : FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock from[3];
    uint32_t count = 0;
    FTLOutput_branch(o, SELF(isNotInt32)(l, value, SpecFullTop), FTLWeightedTarget_unsure(notIntCase), FTLWeightedTarget_unsure(intCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, intCase, notIntCase);
    from[count++] = FTLOutput_anchor(o, SELF(unboxInt32)(l, value));
    FTLOutput_jump(o, continuation);
    if (isNumberUse) {
        FTLOutput_appendTo(o, notIntCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), e, SpecBytecodeNumber, SELF(isCellOrMisc)(l, value, SpecFullTop));
    } else {
        FTLOutput_appendTo(o, notIntCase, doubleCase);
        FTLOutput_branch(o, SELF(isCellOrMisc)(l, value, SELF(provenType)(l, e)), FTLWeightedTarget_unsure(notNumberCase), FTLWeightedTarget_unsure(doubleCase));
        FTLOutput_appendTo(o, doubleCase, notNumberCase);
    }
    from[count++] = FTLOutput_anchor(o, doubleToInt32(l, SELF(unboxDouble)(l, value, NULL)));
    FTLOutput_jump(o, continuation);
    if (!isNumberUse) {
        FTLOutput_appendTo(o, notNumberCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), e, ~SpecCellCheck, SELF(isCell)(l, value, SpecFullTop));
        from[count++] = FTLOutput_anchor(o, FTLOutput_equal(o, value, FTLOutput_constInt64(o, ValueTrue)));
        FTLOutput_jump(o, continuation);
    }
    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Int32, count, from);
}
FTL_NODE(ValueToInt32)
{
    FTLOutput *o = &l->out;
    switch ((int)USE(FTL_CHILD1)) {
    case Int52RepUse:
        SELF(setInt32)(l, FTLOutput_castToInt32(o, SELF(lowStrictInt52)(l, FTL_CHILD1)));
        return;
    case DoubleRepUse:
        SELF(setInt32)(l, doubleToInt32(l, SELF(lowDouble)(l, FTL_CHILD1)));
        return;
    case NumberUse: case NotCellNorBigIntUse: {
        const uint32_t of = DFGEdge_node(FTL_CHILD1)->index;
        if (SELF(isValid)(l, l->int32Values[of]))
            SELF(setInt32)(l, l->int32Values[of].value);
        else if (SELF(isValid)(l, l->jsValueValues[of]))
            SELF(setInt32)(l, valueToInt32(l, FTL_CHILD1, l->jsValueValues[of].value));
        else
            SELF(setInt32)(l, valueToInt32(l, FTL_CHILD1, SELF(lowJSValueManual)(l, FTL_CHILD1)));
        return;
    }
    }
    FTL_CRASH("a use kind");
}
FTL_NODE(BooleanToNumber)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == BooleanUse || USE(FTL_CHILD1) == KnownBooleanUse) {
        SELF(setInt32)(l, SELF(lowBoolean)(l, FTL_CHILD1));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1);
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, FTL_CHILD1, SpecBoolInt32 | SpecBoolean)) {
        SELF(setInt32)(l, FTLOutput_bitAnd(o, FTLOutput_castToInt32(o, value), o->int32One));
        return;
    }
    LBasicBlock booleanCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, value) };
    FTLOutput_branch(o, SELF(isBoolean)(l, value, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_unsure(booleanCase), FTLWeightedTarget_unsure(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(o, booleanCase, continuation);
    from[1] = FTLOutput_anchor(o, SELF(boxInt32)(l, SELF(unboxBoolean)(l, value)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    SELF(setJSValue)(l, FTLOutput_phi(o, B3_Int64, 2, from));
}

static uint8_t resultTypeOf(FTLLowerDFGToB3 *l, DFGEdge e)
{
    const DFGAbstractValue *v = SELF(abstractValue)(l, e);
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
#define REGISTER(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define ADDRESS(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define OPERATION(name) ((const void *)operation##name)
/// What the generators of the patchpoints below know from the lowering. A patchpoint may be written more than once, so nothing here changes.
typedef struct SnippetSite {
    FTLState *state;
    FTLPatchpointExceptionHandle *handle;
    CodeOrigin origin;
    JSGlobalObject *realm;
    ArithProfile *profile;
    const void *repatching, *plain;
    uint32_t sides;
    uint8_t leftType, rightType;
    MathICKind cache;
    JITSnippetKind snippet;
} SnippetSite;
/// One slow way: `cache` is NULL for a snippet that is whole from the start.
typedef struct SnippetSlowPath {
    const SnippetSite *site;
    JITMathIC *cache;
    MathICGenerationState state;
    JumpList *jumps, *exceptions;
    Label done;
    RegisterSet used;
    Reg result, sides[2];
} SnippetSlowPath;

/// CommonData::addJITAddIC and its three neighbours. The code has the address in it, so each stands alone; DFGCommonData_destroy() frees them.
static JITMathIC *addMathIC(FTLState *s, MathICKind kind, ArithProfile *profile)
{
    DFGCommonData *common = s->jitCode->dfgCommon;
    JITMathIC *ic = calloc(1, sizeof *ic);
    JITMathIC **all = realloc(common->mathICs, (common->mathICCount + 1) * sizeof *all);
    if (!ic || !all)
        abort();
    ic->kind = (uint8_t)kind;
    ic->arithProfile = profile;
    common->mathICs = all;
    all[common->mathICCount++] = ic;
    return ic;
}
static Call callSlowOperation(MacroAssembler *jit, const SnippetSlowPath *w, const void *operation, bool passesCache)
{
    const SnippetSite *site = w->site;
    EmitArg args[4] = { ADDRESS(site->realm) };
    uint32_t count = 1;
    for (uint32_t i = 0; i < site->sides; i++)
        args[count++] = REGISTER(w->sides[i]);
    if (passesCache)
        args[count++] = ADDRESS(w->cache);
    return FTL_callOperation(jit, site->state->graph->vm, w->used, FTLState_addUniqueCallSiteIndex(site->state, site->origin), w->exceptions, operation, w->result, count, args);
}
static void finalizeCache(LinkBuffer *link, void *data)
{
    const SnippetSlowPath *w = data;
    JITMathIC_finalizeInlineCode(w->cache, &w->state, link);
}
static void generateSnippetSlowPath(MacroAssembler *jit, void *data)
{
    SnippetSlowPath *w = data;
    const bool allowedScratch = MacroAssembler_beginAllowScratch(jit);
    JumpList_link(jit, w->jumps);
    w->state.slowPathStart = MacroAssembler_label(jit);
    const bool repatches = w->cache && w->state.shouldSlowPathRepatch;
    w->state.slowPathCall = callSlowOperation(jit, w, repatches ? w->site->repatching : w->site->plain, repatches);
    Jump_linkTo(jit, MacroAssembler_jump(jit), w->done);
    if (w->cache)
        MacroAssembler_addLinkTask(jit, finalizeCache, w, sizeof *w);
    MacroAssembler_endScratchScope(jit, allowedScratch);
}
static SnippetSlowPath *beginSnippet(MacroAssembler *jit, const B3StackmapGenerationParams *params, const SnippetSite *site)
{
    SnippetSlowPath *w = Arena_allocate(site->state->arena, sizeof *w);
    *w = (SnippetSlowPath){ .site = site, .result = params->reps[0].reg, .sides = { params->reps[1].reg, site->sides > 1 ? params->reps[2].reg : InvalidReg } };
    w->exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    w->used = B3StackmapGenerationParams_unavailableRegisters(params);
    return w;
}
static void generateMathIC(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const SnippetSite *site = data;
    const bool allowedScratch = MacroAssembler_beginAllowScratch(jit);
    SnippetSlowPath *w = beginSnippet(jit, params, site);
    JITMathIC *ic = w->cache = addMathIC(site->state, site->cache, site->profile);
    ic->left = (SnippetOperand){ .gpr = w->sides[0], .resultType = site->leftType };
    ic->right = (SnippetOperand){ .gpr = w->sides[1], .resultType = site->rightType };
    ic->result = w->result;
    ic->scratch = params->gpScratch[0];
    ic->leftFPR = site->sides > 1 ? params->fpScratch[0] : InvalidReg;
    ic->rightFPR = site->sides > 1 ? params->fpScratch[1] : InvalidReg;
    ic->scratchFPR = InvalidReg;
    if (JITMathIC_generateInline(jit, ic, &w->state, false, false)) {
        w->jumps = &w->state.slowPathJumps;
        w->done = MacroAssembler_label(jit);
        B3StackmapGenerationParams_addLatePath(params, generateSnippetSlowPath, w);
    } else
        callSlowOperation(jit, w, site->plain, false);
    MacroAssembler_endScratchScope(jit, allowedScratch);
}
static void generateSnippet(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const SnippetSite *site = data;
    const bool allowedScratch = MacroAssembler_beginAllowScratch(jit);
    SnippetSlowPath *w = beginSnippet(jit, params, site);
    const B3PatchpointValue *p = (const B3PatchpointValue *)(const void *)params->value;
    JITBinaryGenerator *generator = Arena_allocate(site->state->arena, sizeof *generator);
    *generator = (JITBinaryGenerator){ .left = { .gpr = w->sides[0], .resultType = site->leftType }, .right = { .gpr = w->sides[1], .resultType = site->rightType }, .result = w->result,
        .leftGPR = w->sides[0], .rightGPR = w->sides[1], .scratchGPR = p->numGPScratchRegisters ? params->gpScratch[0] : InvalidReg, .leftFPR = p->numFPScratchRegisters ? params->fpScratch[0] : InvalidReg,
        .rightFPR = p->numFPScratchRegisters > 1 ? params->fpScratch[1] : InvalidReg, .scratchFPR = p->numFPScratchRegisters > 2 ? params->fpScratch[2] : InvalidReg };
    JITSnippet_generateFastPath(jit, site->snippet, generator, NULL, false);
    if (generator->didEmitFastPath) {
        JumpList_link(jit, &generator->endJumpList);
        w->jumps = &generator->slowPathJumpList;
        w->done = MacroAssembler_label(jit);
        B3StackmapGenerationParams_addLatePath(params, generateSnippetSlowPath, w);
    } else
        callSlowOperation(jit, w, site->plain, false);
    MacroAssembler_endScratchScope(jit, allowedScratch);
}
/// The patchpoint of one operator on any values: its operands, the way of an exception, then the registers it wants.
static void snippet(FTLLowerDFGToB3 *l, DFGNode *node, SnippetSite about, B3StackmapGenerator *generator, uint32_t generalScratches, uint32_t doubleScratches, bool hasEarlyResult)
{
    LValue left = SELF(lowJSValue)(l, FTL_CHILD1), right = about.sides > 1 ? SELF(lowJSValue)(l, FTL_CHILD2) : NULL;
    SnippetSite *site = Arena_allocate(l->ftlState->arena, sizeof *site);
    *site = about;
    site->state = l->ftlState;
    site->origin = l->origin.semantic;
    site->realm = SELF(globalObject)(l);
    site->leftType = about.sides > 1 ? resultTypeOf(l, FTL_CHILD1) : ResultType_unknownType;
    site->rightType = about.sides > 1 ? resultTypeOf(l, FTL_CHILD2) : ResultType_unknownType;
    l->proc->needsUsedRegisters = true;
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Int64);
    B3StackmapValue_append(l->proc, &p->stackmap, left, B3ValueRep_make(B3ValueRep_SomeRegister));
    if (right)
        B3StackmapValue_append(l->proc, &p->stackmap, right, B3ValueRep_make(B3ValueRep_SomeRegister));
    SELF(appendTagRegistersLate)(l, p);
    site->handle = SELF(preparePatchpointForExceptions)(l, p);
    p->numGPScratchRegisters = (uint8_t)generalScratches;
    p->numFPScratchRegisters = (uint8_t)doubleScratches;
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    if (doubleScratches > 2) {
        RegisterSet macroClobberedFPRs = { 0, 0 };
        RegisterSet_add(&macroClobberedFPRs, fpTempRegister);
        B3StackmapValue_clobber(&p->stackmap, macroClobberedFPRs);
    }
    if (hasEarlyResult)
        p->resultConstraints.data[0] = B3ValueRep_make(B3ValueRep_SomeEarlyRegister);
    B3StackmapValue_setGenerator(&p->stackmap, generator, site);
    SELF(setJSValue)(l, (LValue)p);
}
/// compileBinaryMathIC and compileUnaryMathIC.
static void mathIC(FTLLowerDFGToB3 *l, DFGNode *node, MathICKind kind, const void *repatching, const void *plain)
{
    CodeBlock *baseline = DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame);
    const BytecodeIndex at = l->origin.semantic.bytecodeIndex;
    const bool isUnary = kind == MathIC_Negate;
    ArithProfile *profile = isUnary ? CodeBlock_unaryArithProfileForBytecodeIndex(baseline, at) : CodeBlock_binaryArithProfileForBytecodeIndex(baseline, at);
    snippet(l, node, (SnippetSite){ .profile = profile, .repatching = repatching, .plain = plain, .sides = isUnary ? 1 : 2, .cache = kind }, generateMathIC, 1, isUnary ? 0 : 2, false);
}
static bool isBinaryUse(const DFGNode *node, DFGUseKind use) { return USE(FTL_CHILD1) == use && USE(FTL_CHILD2) == use; }
#define BIG_INT_CALL(name) \
    if (isBinaryUse(node, HeapBigIntUse)) { \
        LValue left = SELF(lowHeapBigInt)(l, FTL_CHILD1), right = SELF(lowHeapBigInt)(l, FTL_CHILD2); \
        SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, name##HeapBigInt, realmOf(l), left, right)); \
        return; \
    }
FTL_NODE(ValueAdd)
{
    BIG_INT_CALL(Add)
    mathIC(l, node, MathIC_Add, OPERATION(ValueAddOptimize), OPERATION(ValueAdd));
}
FTL_NODE(ValueSub)
{
    BIG_INT_CALL(Sub)
    mathIC(l, node, MathIC_Sub, OPERATION(ValueSubOptimize), OPERATION(ValueSub));
}
FTL_NODE(ValueMul)
{
    BIG_INT_CALL(Mul)
    mathIC(l, node, MathIC_Mul, OPERATION(ValueMulOptimize), OPERATION(ValueMul));
}
FTL_NODE(ValueNegate)
{
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    mathIC(l, node, MathIC_Negate, OPERATION(ArithNegateOptimize), OPERATION(ArithNegate));
}
FTL_NODE(ValueDiv)
{
    BIG_INT_CALL(Div)
    snippet(l, node, (SnippetSite){ .plain = OPERATION(ValueDiv), .sides = 2, .snippet = JITDivGenerator }, generateSnippet, 1, 3, true);
}
#define VALUE_BITS(name, generator, generalScratches, doubleScratches) \
    FTL_NODE(Value##name) \
    { \
        BIG_INT_CALL(name) \
        snippet(l, node, (SnippetSite){ .plain = OPERATION(Value##name), .sides = 2, .snippet = generator }, generateSnippet, generalScratches, doubleScratches, true); \
    }
VALUE_BITS(BitAnd, JITBitAndGenerator, 1, 0)
VALUE_BITS(BitOr, JITBitOrGenerator, 0, 0)
VALUE_BITS(BitXor, JITBitXorGenerator, 0, 0)
VALUE_BITS(BitLShift, JITLeftShiftGenerator, 0, 0)
VALUE_BITS(BitRShift, JITRightShiftGenerator, 1, 1)
FTL_NODE(ValueBitURShift) { snippet(l, node, (SnippetSite){ .plain = OPERATION(ValueBitURShift), .sides = 2, .snippet = JITUnsignedRightShiftGenerator }, generateSnippet, 1, 1, true); }

/// Operators without a fast way: a call.
#define VALUE_CALL(name) \
    FTL_NODE(Value##name) \
    { \
        BIG_INT_CALL(name) \
        FTL_ASSERT(isBinaryUse(node, UntypedUse)); \
        LValue left = SELF(lowJSValue)(l, FTL_CHILD1), right = SELF(lowJSValue)(l, FTL_CHILD2); \
        SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, Value##name, realmOf(l), left, right)); \
    }
VALUE_CALL(Mod) VALUE_CALL(Pow)
FTL_NODE(ValueBitNot)
{
    if (USE(FTL_CHILD1) == HeapBigIntUse) {
        SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, BitNotHeapBigInt, realmOf(l), SELF(lowHeapBigInt)(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, ValueBitNot, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1)));
}
FTL_NODE(Inc) { SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, Inc, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1))); }
FTL_NODE(Dec) { SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, Dec, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1))); }

/// -0 in place of 0 for a numerator below 0.
static void leaveIfNegativeZeroRemainder(FTLLowerDFGToB3 *l, LValue isNegative, LValue isZero)
{
    FTLOutput *o = &l->out;
    LBasicBlock negativeNumerator = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, isNegative, FTLWeightedTarget_unsure(negativeNumerator), FTLWeightedTarget_unsure(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(o, negativeNumerator, continuation);
    SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, isZero);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
FTL_NODE(ArithMod)
{
    FTLOutput *o = &l->out;
    const DFGUseKind use = USE(FTL_CHILD1);
    if (use == Int32Use) {
        LValue numerator = SELF(lowInt32)(l, FTL_CHILD1), denominator = SELF(lowInt32)(l, FTL_CHILD2), remainder;
        const JSValue known = SELF(provenValue)(l, FTL_CHILD2);
        const int32_t divisor = JSValue_isInt32(known) ? JSValue_asInt32(known) : 0;
        if (divisor > 1 && !(divisor & (divisor - 1))) {
            const int32_t logarithm = __builtin_ctz((uint32_t)divisor);
            LValue upwards = FTLOutput_lShr(o, FTLOutput_aShr(o, numerator, FTLOutput_constInt32(o, 31)), FTLOutput_constInt32(o, 32 - logarithm));
            LValue multiple = FTLOutput_bitAnd(o, FTLOutput_add(o, numerator, upwards), FTLOutput_constInt32(o, -divisor));
            remainder = FTLOutput_sub(o, numerator, multiple);
            if (shouldCheckNegativeZero(node)) {
                LBasicBlock negativeNumerator = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
                FTLOutput_branch(o, FTLOutput_lessThan(o, numerator, o->int32Zero), FTLWeightedTarget_rarely(negativeNumerator), FTLWeightedTarget_usually(continuation));
                LBasicBlock lastNext = FTLOutput_appendTo(o, negativeNumerator, continuation);
                SELF(speculate)(l, ExitKind_NegativeZero, FTL_NO_VALUE, NULL, FTLOutput_isZero32(o, FTLOutput_bitAnd(o, numerator, FTLOutput_constInt32(o, divisor - 1))));
                FTLOutput_jump(o, continuation);
                FTLOutput_appendTo(o, continuation, lastNext);
            }
            SELF(setInt32)(l, remainder);
            return;
        }
        if (shouldCheckOverflow(l, node)) {
            LBasicBlock unsafeDenominator = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
            FTLOutput_branch(o, FTLOutput_above(o, FTLOutput_add(o, denominator, o->int32One), o->int32One), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(unsafeDenominator));
            LBasicBlock lastNext = FTLOutput_appendTo(o, unsafeDenominator, continuation);
            SELF(speculate)(l, ExitKind_Overflow, FTL_NO_VALUE, NULL, FTLOutput_bitOr(o, FTLOutput_isZero32(o, denominator), FTLOutput_equal(o, numerator, FTLOutput_constInt32(o, INT32_MIN))));
            FTLOutput_jump(o, continuation);
            FTLOutput_appendTo(o, continuation, lastNext);
            remainder = FTLOutput_mod(o, numerator, denominator);
        } else
            remainder = FTLOutput_chillMod(o, numerator, denominator);
        if (shouldCheckNegativeZero(node))
            leaveIfNegativeZeroRemainder(l, FTLOutput_lessThan(o, numerator, o->int32Zero), FTLOutput_isZero32(o, remainder));
        SELF(setInt32)(l, remainder);
        return;
    }
    if (use == Int52RepUse) {
        LValue numerator = SELF(lowStrictInt52)(l, FTL_CHILD1), denominator = SELF(lowStrictInt52)(l, FTL_CHILD2);
        if (shouldCheckOverflow(l, node))
            SELF(speculate)(l, ExitKind_Int52Overflow, FTL_NO_VALUE, NULL, FTLOutput_isZero64(o, denominator));
        LValue remainder = FTLOutput_chillMod(o, numerator, denominator);
        if (shouldCheckNegativeZero(node))
            leaveIfNegativeZeroRemainder(l, FTLOutput_lessThan(o, numerator, o->int64Zero), FTLOutput_isZero64(o, remainder));
        SELF(setStrictInt52)(l, remainder);
        return;
    }
    FTL_ASSERT(use == DoubleRepUse);
    LValue left = SELF(lowDouble)(l, FTL_CHILD1), right = SELF(lowDouble)(l, FTL_CHILD2);
    SELF(setDouble)(l, FTLOutput_doubleMod(o, left, right));
}

/// A rounded double in the form that the mode wants.
static void setRounded(FTLLowerDFGToB3 *l, const DFGNode *node, LValue rounded)
{
    switch ((DFGArithRoundingMode)node->opInfo) {
    case ArithRoundingMode_Int32: SELF(setInt32)(l, SELF(convertDoubleToInt32)(l, rounded, false)); return;
    case ArithRoundingMode_Int32WithNegativeZeroCheck: SELF(setInt32)(l, SELF(convertDoubleToInt32)(l, rounded, true)); return;
    case ArithRoundingMode_Double: SELF(setDouble)(l, rounded); return;
    }
    FTL_CRASH("a rounding mode");
}
#define ROUND(name, rounded) \
    FTL_NODE(name) \
    { \
        FTLOutput *o = &l->out; \
        if (USE(FTL_CHILD1) == DoubleRepUse) { \
            LValue value = SELF(lowDouble)(l, FTL_CHILD1); \
            setRounded(l, node, rounded); \
            return; \
        } \
        FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse); \
        SELF(setJSValue)(l, FTL_VM_CALL(l, B3_Int64, name, realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1))); \
    }
/// The ceiling, or one less if it lies more than a half above.
static LValue roundHalfUp(FTLOutput *o, LValue value)
{
    LValue ceiling = FTLOutput_doubleCeil(o, value), minusHalf = FTLOutput_doubleSub(o, ceiling, FTLOutput_constDouble(o, 0.5));
    return FTLOutput_select(o, FTLOutput_doubleGreaterThanOrUnordered(o, minusHalf, value), FTLOutput_doubleSub(o, ceiling, FTLOutput_constDouble(o, 1)), ceiling);
}
ROUND(ArithRound, roundHalfUp(o, value)) ROUND(ArithFloor, FTLOutput_doubleFloor(o, value)) ROUND(ArithCeil, FTLOutput_doubleCeil(o, value)) ROUND(ArithTrunc, FTLOutput_doubleTrunc(o, value))

FTL_NODE(ArithFRound)
{
    if (USE(FTL_CHILD1) == DoubleRepUse)
        SELF(setDouble)(l, FTLOutput_fround(&l->out, SELF(lowDouble)(l, FTL_CHILD1)));
    else
        DOUBLE_OF_ANY(ArithFRound);
}
FTL_NODE(ArithF16Round)
{
    if (USE(FTL_CHILD1) == DoubleRepUse)
        SELF(setDouble)(l, FTLOutput_f16round(&l->out, SELF(lowDouble)(l, FTL_CHILD1)));
    else
        DOUBLE_OF_ANY(ArithF16Round);
}
static JITOperationID arithUnaryOperation(DFGArithUnaryType type)
{
    switch (type) {
#define DFG_ONE(name, function) case ArithUnary_##name: return operationIDArith##name;
        DFG_ARITH_UNARY_OPS(DFG_ONE)
#undef DFG_ONE
    }
    __builtin_trap();
}
FTL_NODE(ArithUnary)
{
    FTLOutput *o = &l->out;
    const DFGArithUnaryType type = (DFGArithUnaryType)node->opInfo;
    if (USE(FTL_CHILD1) != DoubleRepUse) {
        LValue args[2] = { realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1) };
        SELF(setDouble)(l, SELF(vmCall)(l, B3_Double, arithUnaryOperation(type), 2, args));
        return;
    }
    LValue argument = SELF(lowDouble)(l, FTL_CHILD1);
    if (type != ArithUnary_Cos && type != ArithUnary_Sin) {
        SELF(setDouble)(l, FTLOutput_doubleUnary(o, type, argument));
        return;
    }
    LBasicBlock slowCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, type == ArithUnary_Cos ? FTLOutput_constDouble(o, 1) : argument) };
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, argument, FTLOutput_constDouble(o, 0)), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(slowCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, slowCase, continuation);
    from[1] = FTLOutput_anchor(o, FTLOutput_doubleUnary(o, type, argument));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    SELF(setDouble)(l, FTLOutput_phi(o, B3_Double, 2, from));
}

/// maxExponentForIntegerMathPow.
enum { maxExponentForIntegerMathPow = 1000 };
/// Leaves the row of questions with `result` if `holds`; else the next block, which this makes, goes on.
static void powAnswer(FTLOutput *o, LValue holds, LValue result, FTLValueFromBlock *from, uint32_t *count, LBasicBlock continuation, bool isRare)
{
    LBasicBlock next = FTLOutput_newBlock(o);
    from[(*count)++] = FTLOutput_anchor(o, result);
    FTLOutput_branch(o, holds, isRare ? FTLWeightedTarget_rarely(continuation) : FTLWeightedTarget_unsure(continuation), isRare ? FTLWeightedTarget_usually(next) : FTLWeightedTarget_unsure(next));
    FTLOutput_appendTo(o, next, continuation);
}
FTL_NODE(ArithPow)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD2) == Int32Use) {
        LValue base = SELF(lowDouble)(l, FTL_CHILD1);
        SELF(setDouble)(l, FTLOutput_doublePowi(o, base, SELF(lowInt32)(l, FTL_CHILD2)));
        return;
    }
    LValue base = SELF(lowDouble)(l, FTL_CHILD1), exponent = SELF(lowDouble)(l, FTL_CHILD2);
    LValue nan = FTLOutput_constDouble(o, __builtin_nan("")), infinity = FTLOutput_constDouble(o, __builtin_inf());
    LBasicBlock isSmall = FTLOutput_newBlock(o), wholeExponent = FTLOutput_newBlock(o), doubleExponent = FTLOutput_newBlock(o), exponentIsInfinite = FTLOutput_newBlock(o), testHalf = FTLOutput_newBlock(o);
    LBasicBlock isHalf = FTLOutput_newBlock(o), testNegativeHalf = FTLOutput_newBlock(o), isNegativeHalf = FTLOutput_newBlock(o), powBlock = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock from[11];
    uint32_t count = 0;
    LValue whole = FTLOutput_doubleToInt32(o, exponent);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, exponent, FTLOutput_intToDouble(o, whole)), FTLWeightedTarget_unsure(isSmall), FTLWeightedTarget_unsure(doubleExponent));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isSmall, wholeExponent);
    FTLOutput_branch(o, FTLOutput_belowOrEqual(o, whole, FTLOutput_constInt32(o, maxExponentForIntegerMathPow)), FTLWeightedTarget_usually(wholeExponent), FTLWeightedTarget_rarely(doubleExponent));
    FTLOutput_appendTo(o, wholeExponent, doubleExponent);
    from[count++] = FTLOutput_anchor(o, FTLOutput_doublePowi(o, base, whole));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, doubleExponent, exponentIsInfinite);
    LValue exponentIsNaN = SELF(provenType)(l, FTL_CHILD2) & SpecDoubleNaN ? FTLOutput_doubleNotEqualOrUnordered(o, exponent, exponent) : o->booleanFalse;
    powAnswer(o, exponentIsNaN, nan, from, &count, continuation, true);
    LValue absoluteBase = FTLOutput_doubleAbs(o, base);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, absoluteBase, FTLOutput_constDouble(o, 1)), FTLWeightedTarget_unsure(exponentIsInfinite), FTLWeightedTarget_unsure(testHalf));
    FTLOutput_appendTo(o, exponentIsInfinite, testHalf);
    powAnswer(o, FTLOutput_doubleEqual(o, FTLOutput_doubleAbs(o, exponent), infinity), nan, from, &count, continuation, true);
    from[count++] = FTLOutput_anchor(o, FTLOutput_constDouble(o, 1));
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, base, FTLOutput_constDouble(o, 1)), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(testHalf));

    FTLOutput_appendTo(o, testHalf, isHalf);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, exponent, FTLOutput_constDouble(o, 0.5)), FTLWeightedTarget_rarely(isHalf), FTLWeightedTarget_usually(testNegativeHalf));
    FTLOutput_appendTo(o, isHalf, testNegativeHalf);
    powAnswer(o, FTLOutput_doubleEqual(o, base, o->doubleZero), o->doubleZero, from, &count, continuation, true);
    powAnswer(o, FTLOutput_doubleEqual(o, absoluteBase, infinity), infinity, from, &count, continuation, true);
    from[count++] = FTLOutput_anchor(o, FTLOutput_doubleSqrt(o, base));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, testNegativeHalf, isNegativeHalf);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, exponent, FTLOutput_constDouble(o, -0.5)), FTLWeightedTarget_rarely(isNegativeHalf), FTLWeightedTarget_usually(powBlock));
    FTLOutput_appendTo(o, isNegativeHalf, powBlock);
    powAnswer(o, FTLOutput_doubleEqual(o, base, o->doubleZero), infinity, from, &count, continuation, true);
    powAnswer(o, FTLOutput_doubleEqual(o, absoluteBase, infinity), o->doubleZero, from, &count, continuation, true);
    from[count++] = FTLOutput_anchor(o, FTLOutput_doubleDiv(o, FTLOutput_constDouble(o, 1), FTLOutput_doubleSqrt(o, base)));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, powBlock, continuation);
    from[count++] = FTLOutput_anchor(o, FTLOutput_doubleStdPow(o, base, exponent));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    SELF(setDouble)(l, FTLOutput_phi(o, B3_Double, count, from));
}

/// WeakRandom::advance, and the low 53 bits of its answer as a fraction of 2^53.
FTL_NODE(ArithRandom)
{
    (void)node;
    FTLOutput *o = &l->out;
    WeakRandom *random = JSGlobalObject_weakRandom(SELF(globalObject)(l));
    const B3TypedPointer lowPlace = FTLOutput_absolute(o, &random->low), highPlace = FTLOutput_absolute(o, &random->high);
    LValue low = FTLOutput_load64(o, lowPlace), high = FTLOutput_load64(o, highPlace);
    FTLOutput_store64(o, high, lowPlace);
    LValue x = FTLOutput_bitXor(o, FTLOutput_shl(o, low, FTLOutput_constInt32(o, 23)), low);
    x = FTLOutput_bitXor(o, FTLOutput_lShr(o, x, FTLOutput_constInt32(o, 17)), x);
    x = FTLOutput_bitXor(o, FTLOutput_bitXor(o, high, FTLOutput_lShr(o, high, FTLOutput_constInt32(o, 26))), x);
    FTLOutput_store64(o, x, highPlace);
    LValue bits = FTLOutput_bitAnd(o, FTLOutput_add(o, x, high), FTLOutput_constInt64(o, (INT64_C(1) << 53) - 1));
    SELF(setDouble)(l, FTLOutput_doubleMul(o, FTLOutput_intToDouble(o, bits), FTLOutput_constDouble(o, 0x1p-53)));
}
