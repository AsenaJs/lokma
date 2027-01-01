/// What the operations of compiled code (jsc/jit/JITOperationsArithmetic.c) and the folding of DFG ask of numbers, beside OperatorsForCode.h. The bodies are in engine/operators/for_operations.c, which
/// belongs to the shared half and calls the same functions as `Math`, `Number` and `parseInt` of a script. So what is folded, what runs in an operation and what the interpreter says is one thing.
#ifndef LOKMA_NUMBERS_FOR_CODE_H
#define LOKMA_NUMBERS_FOR_CODE_H
#include "OperatorsForCode.h"

/// FOR_EACH_ARITH_UNARY_OP_CUSTOM and _STD of runtime/MathCommon.h: the name of the operation, the name in `Math`.
#define FOR_EACH_ARITH_UNARY_OP(OP) \
    OP(Sin, sin) OP(Sinh, sinh) OP(Cos, cos) OP(Cosh, cosh) OP(Tan, tan) OP(Tanh, tanh) OP(ASin, asin) OP(ASinh, asinh) OP(ACos, acos) OP(ACosh, acosh) OP(ATan, atan) OP(ATanh, atanh) \
    OP(Log, log) OP(Log10, log10) OP(Log1p, log1p) OP(Log2, log2) OP(Cbrt, cbrt) OP(Exp, exp) OP(Expm1, expm1)
#define FOR_EACH_OTHER_MATH_FOR_CODE(OP) OP(Abs, fabs) OP(Sign, sign) OP(FRound, fround) OP(F16Round, f16round) OP(Sqrt, sqrt) OP(Round, round) OP(Floor, floor) OP(Ceil, ceil) OP(Trunc, trunc)

/// --- for every thread: no runtime, no exception, no memory
#define LOKMA_MATH(name, lower) double Math_##lower(double value);
FOR_EACH_ARITH_UNARY_OP(LOKMA_MATH)
FOR_EACH_OTHER_MATH_FOR_CODE(LOKMA_MATH)
#undef LOKMA_MATH
double Math_pow(double base, double exponent);
/// Two numbers of Math.min and Math.max: a NaN of either side wins, -0 is less than 0.
double Math_jsMinDouble(double left, double right), Math_jsMaxDouble(double left, double right);
/// The letters of String(value) or value.toString(radix), all ASCII and without a zero behind them. Gives their number, or 0 if `size` is too small or if the digits need a BigInt (another radix than 10
/// beyond 2^53): then nothing is folded. 1,100 bytes are enough for every number.
size_t Number_toLetters(double value, int radix, char *letters, size_t size);
/// parseInt(text, radix) of a text of 8 bits a letter. False: not folded, because the text is longer than 60 letters or has one beyond ASCII.
bool Number_parseInt(const uint8_t *letters, size_t length, int32_t radix, double *result);

/// jsNumber(double): an int32 where the number is one, but not for -0. A NaN has the bits PNaN_BITS.
static inline JSValue jsNumber(double value)
{
    if (value >= INT32_MIN && value <= INT32_MAX) {
        int32_t whole = (int32_t)value;
        if (whole == value && (whole || !__builtin_signbit(value)))
            return JSValue_fromInt32(whole);
    }
    return JSValue_fromDouble(purifyNaN(value));
}
/// For what an operator of the shared half gives: where both sides were doubles it leaves the result a double, and JavaScriptCore's operators end in jsNumber().
static inline JSValue JSValue_normalizeNumber(JSValue v) { return v != ValueException && JSValue_isDouble(v) ? jsNumber(JSValue_asDouble(v)) : v; }

/// --- on the thread of the runtime
/// JSValue::toNumber: a NaN after an exception.
double JSValue_toNumberAsDouble(JSGlobalObject *ctx, JSValue value);
uint32_t JSValue_toUInt32(JSGlobalObject *ctx, JSValue value);
bool JSValue_sameValue(JSGlobalObject *ctx, JSValue left, JSValue right);
/// Number.prototype.toString with a radix, which is asked, and parseInt. Not protected; ValueException after an exception.
JSValue JSValue_numberToString(JSGlobalObject *ctx, JSValue number, int32_t radix);
JSValue JSValue_parseInt(JSGlobalObject *ctx, JSValue value, int32_t radix);
#endif
