/// The slow ways of numbers, bits and equality, after runtime/CommonSlowPaths.cpp (two-clause BSD).
#include "CommonSlowPaths.h"
#include "NumbersForCode.h"

static bool CommonSlowPaths1_isHeapBigInt(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == HeapBigIntType; }
static void CommonSlowPaths1_observeNumber(ArithProfile *profile, JSValue result, bool operandsAreInt32)
{
    if (JSValue_isInt32(result))
        return;
    uint32_t bits = operandsAreInt32 ? ObservedResults_Int32Overflow : 0;
    double value = JSValue_asDouble(result);
    if (!value && __builtin_signbit(value))
        bits |= ObservedResults_NegZeroDouble;
    else
        bits |= ObservedResults_NonNegZeroDouble | (ObservedResults_isInt52Overflow(value) ? ObservedResults_Int52Overflow : 0);
    ArithProfile_setObserved(profile, bits);
}
static void CommonSlowPaths1_updateArithProfileForUnaryArithOp(ArithProfile *profile, JSValue result, JSValue operand)
{
    ArithProfile_observeArg(profile, operand);
    if (CommonSlowPaths1_isHeapBigInt(result))
        ArithProfile_setObserved(profile, ObservedResults_HeapBigInt);
    else
        CommonSlowPaths1_observeNumber(profile, result, JSValue_isInt32(operand));
}
static void CommonSlowPaths1_updateArithProfileForBinaryArithOp(ArithProfile *profile, JSValue result, JSValue left, JSValue right)
{
    if (JSValue_isNumber(result))
        CommonSlowPaths1_observeNumber(profile, result, JSValue_isInt32(left) && JSValue_isInt32(right));
    else
        ArithProfile_setObserved(profile, CommonSlowPaths1_isHeapBigInt(result) ? ObservedResults_HeapBigInt : ObservedResults_NonNumeric);
}
#define BINARY_PROFILE(index) (&codeBlock->unlinkedCode->binaryArithProfiles[bytecode.operands[index]])
#define UNARY_PROFILE(index) (&codeBlock->unlinkedCode->unaryArithProfiles[bytecode.operands[index]])

/// Each operator ends in jsNumber(), by the same function as the operations of compiled code (the operations of numbers). `observes`: whether the kinds of the operands are written before the operator runs. The fast ways of the others write them, and what gets here is seen by its result.
#define BINARY(name, operator, observes) \
    SLOW_PATH(slow_path_##name) \
    { \
        BEGIN(); \
        JSValue left = OPERAND(1), right = OPERAND(2); \
        ArithProfile *profile = BINARY_PROFILE(3); \
        if (observes) \
            ArithProfile_observeLHSAndRHS(profile, left, right); \
        JSValue result = JSValue_normalizeNumber(operator(globalObject, left, right)); \
        CHECK_EXCEPTION(); \
        STORE(result); \
        CommonSlowPaths1_updateArithProfileForBinaryArithOp(profile, result, left, right); \
        END(); \
    }
BINARY(add, jsAdd, true)
BINARY(sub, jsSub, false)
BINARY(mul, jsMul, false)
BINARY(div, jsDiv, false)
BINARY(lshift, jsLShift, true)
BINARY(rshift, jsRShift, true)
BINARY(bitand, jsBitwiseAnd, true)
BINARY(bitor, jsBitwiseOr, true)
BINARY(bitxor, jsBitwiseXor, true)
#undef BINARY
SLOW_PATH(slow_path_mod) { BEGIN(); RETURN(JSValue_normalizeNumber(jsRemainder(globalObject, OPERAND(1), OPERAND(2)))); }
SLOW_PATH(slow_path_pow) { BEGIN(); RETURN(JSValue_normalizeNumber(jsPow(globalObject, OPERAND(1), OPERAND(2)))); }
SLOW_PATH(slow_path_urshift) { BEGIN(); RETURN(jsURShift(globalObject, OPERAND(1), OPERAND(2))); }

SLOW_PATH(slow_path_inc) { BEGIN(); RETURN(JSValue_normalizeNumber(jsInc(globalObject, OPERAND(0)))); }
SLOW_PATH(slow_path_dec) { BEGIN(); RETURN(JSValue_normalizeNumber(jsDec(globalObject, OPERAND(0)))); }
SLOW_PATH(slow_path_negate)
{
    BEGIN();
    JSValue operand = OPERAND(1), result = JSValue_normalizeNumber(jsNegate(globalObject, operand));
    CHECK_EXCEPTION();
    STORE(result);
    CommonSlowPaths1_updateArithProfileForUnaryArithOp(UNARY_PROFILE(2), result, operand);
    END();
}
SLOW_PATH(slow_path_bitnot)
{
    BEGIN();
    JSValue operand = OPERAND(1), result = jsBitwiseNot(globalObject, operand);
    CHECK_EXCEPTION();
    STORE(result);
    ArithProfile *profile = UNARY_PROFILE(2);
    ArithProfile_setObserved(profile, (JSValue_isNumber(operand) ? ObservedType_TypeNumber : ObservedType_TypeNonNumber) << ArithProfile_argObservedTypeShift);
    ArithProfile_observeResult(profile, result);
    END();
}
/// Behind a `>>>`, so the operand is an int32 and nothing throws.
SLOW_PATH(slow_path_unsigned)
{
    BEGIN();
    uint32_t a = (uint32_t)JSValue_asInt32(OPERAND(1));
    JSValue result = a <= INT32_MAX ? JSValue_fromInt32((int32_t)a) : JSValue_fromDouble(a);
    STORE(result);
    ArithProfile_observeResult(UNARY_PROFILE(2), result);
    END();
}

SLOW_PATH(slow_path_eq) { BEGIN(); RETURN_BOOLEAN(JSValue_equal(globalObject, OPERAND(1), OPERAND(2))); }
SLOW_PATH(slow_path_neq) { BEGIN(); RETURN_BOOLEAN(!JSValue_equal(globalObject, OPERAND(1), OPERAND(2))); }
SLOW_PATH(slow_path_stricteq) { BEGIN(); RETURN_BOOLEAN(JSValue_strictEqual(globalObject, OPERAND(1), OPERAND(2))); }
SLOW_PATH(slow_path_nstricteq) { BEGIN(); RETURN_BOOLEAN(!JSValue_strictEqual(globalObject, OPERAND(1), OPERAND(2))); }
