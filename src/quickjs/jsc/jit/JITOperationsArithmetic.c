/// The operations of numbers, comparison, BigInt, `Math` and conversion that compiled code calls (part C5 of borders/operations.tsv), after jit/JITOperations.cpp, dfg/DFGOperations.cpp and
/// runtime/MathCommon.cpp of JavaScriptCore (two-clause BSD). The work is done by the shared half, under the names of OperatorsForCode.h and NumbersForCode.h.
///
/// Compiled with frame pointers: the prologue takes the frame that called from __builtin_frame_address(1).
#include "../runtime/NumbersForCode.h"
#include "../runtime/JSBigInt.h"
#include "../runtime/JSString.h"
#include "code_block.h"
#include "operations.h"
#include "profile.h"
#include <math.h>

/// Of the maps (JSOrderedHashTable.c): the hash of a normalized key. It asks for the realm only where a text has to be made plain.
uint32_t jsMapHash(JSGlobalObject *ctx, JSValue normalizedKey);

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define RETURN_VALUE(x) \
    do { \
        JSValue operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define RETURN_IF_EXCEPTION() do { if (HAS_EXCEPTION()) OPERATION_RETURN(vm, 0); } while (0)
#define RETURN_ANSWER(x) \
    do { \
        int operationAnswer = (x); \
        OPERATION_RETURN(vm, operationAnswer > 0); \
    } while (0)
#if defined(__x86_64__) || defined(_M_X64)
#define RETURN_DOUBLE(x) return (ExceptionOperationDoubleResult){ (x), VM_fields(vm)->exception }
#else
#define RETURN_DOUBLE(x) return (ExceptionOperationDoubleResult){ (x) }
#endif
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(JSGlobalObject *ctx, __VA_ARGS__)
#define DOUBLE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationDoubleResult operation##name(JSGlobalObject *ctx, __VA_ARGS__)
#define BARE_OPERATION(type, name, ...) JIT_OPERATION_ATTRIBUTES type operation##name(__VA_ARGS__)

/// --- comparison
#define COMPARISON(name, function) \
    VALUE_OPERATION(name, EncodedJSValue left, EncodedJSValue right) \
    { \
        PROLOGUE(); \
        RETURN_ANSWER(function(ctx, left, right)); \
    }
COMPARISON(CompareLess, jsLess)
COMPARISON(CompareLessEq, jsLessEq)
COMPARISON(CompareGreater, jsGreater)
COMPARISON(CompareGreaterEq, jsGreaterEq)
COMPARISON(CompareEq, JSValue_equal)
COMPARISON(CompareStrictEq, JSValue_strictEqual)
COMPARISON(SameValue, JSValue_sameValue)
#undef COMPARISON
/// The caller has asked already whether it is the same cell. Not declared as throwing: without memory for a rope the exception stands in VM.exception alone.
BARE_OPERATION(uint64_t, CompareStrictEqCell, JSGlobalObject *ctx, JSCell *left, JSCell *right)
{
    PROLOGUE();
    return JSValue_strictEqual(ctx, JSValue_fromCell(left), JSValue_fromCell(right)) > 0;
}
/// The one comparison that gives a boolean value and not a word.
VALUE_OPERATION(CompareStringEq, JSCell *left, JSCell *right)
{
    PROLOGUE();
    int equal = JSValue_strictEqual(ctx, JSValue_fromCell(left), JSValue_fromCell(right));
    RETURN_VALUE(equal > 0 ? ValueTrue : ValueFalse);
}
#define STRING_COMPARISON(name, operator) \
    BARE_OPERATION(uint64_t, CompareStringImpl##name, StringImpl *a, StringImpl *b) { return StringView_compare(StringImpl_view(a), StringImpl_view(b)) operator 0; } \
    VALUE_OPERATION(CompareString##name, JSString *a, JSString *b) \
    { \
        PROLOGUE(); \
        StringImpl *left = JSString_value(ctx, a); \
        RETURN_IF_EXCEPTION(); \
        StringImpl *right = JSString_value(ctx, b); \
        RETURN_IF_EXCEPTION(); \
        OPERATION_RETURN(vm, StringView_compare(StringImpl_view(left), StringImpl_view(right)) operator 0); \
    }
STRING_COMPARISON(Less, <)
STRING_COMPARISON(LessEq, <=)
STRING_COMPARISON(Greater, >)
STRING_COMPARISON(GreaterEq, >=)
#undef STRING_COMPARISON

/// --- + - * and unary minus, with and without a profile, with and without a JITMathIC
static inline ArithProfile *profileOf(const JITMathIC *ic) { return ic->arithProfile; }
static CodeBlock *codeBlockOf(VM *vm) { return VM_fields(vm)->topCallFrame->codeBlock; }
/// `notesNothing`: whether the result is noted although there is none. profiledAdd() of JavaScriptCore does that and writes NonNumeric, profiledMul() and profiledSub() do not.
static JSValue profiled(VM *vm, ArithProfile *profile, JSValue result, bool notesNothing)
{
    if (!HAS_EXCEPTION() || notesNothing)
        ArithProfile_observeResult(profile, HAS_EXCEPTION() ? ValueEmpty : result);
    return result;
}
#define BINARY_MATH(name, operator, notesNothing) \
    static JSValue unprofiled##name(JSGlobalObject *ctx, JSValue left, JSValue right) { return JSValue_normalizeNumber(operator(ctx, left, right)); } \
    VALUE_OPERATION(Value##name, EncodedJSValue left, EncodedJSValue right) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(unprofiled##name(ctx, left, right)); \
    } \
    VALUE_OPERATION(Value##name##Profiled, EncodedJSValue left, EncodedJSValue right, BinaryArithProfile *profile) \
    { \
        PROLOGUE(); \
        ArithProfile_observeLHSAndRHS(profile, left, right); \
        RETURN_VALUE(profiled(vm, profile, unprofiled##name(ctx, left, right), notesNothing)); \
    } \
    VALUE_OPERATION(Value##name##ProfiledNoOptimize, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic) \
    { \
        PROLOGUE(); \
        ArithProfile_observeLHSAndRHS(profileOf(ic), left, right); \
        RETURN_VALUE(profiled(vm, profileOf(ic), unprofiled##name(ctx, left, right), notesNothing)); \
    } \
    VALUE_OPERATION(Value##name##ProfiledOptimize, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic) \
    { \
        PROLOGUE(); \
        ArithProfile *profile = profileOf(ic); \
        ArithProfile_observeLHSAndRHS(profile, left, right); \
        JITMathIC_generateOutOfLine(vm, codeBlockOf(vm), ic, (const void *)operationValue##name##ProfiledNoOptimize); \
        RETURN_VALUE(profiled(vm, profile, unprofiled##name(ctx, left, right), notesNothing)); \
    } \
    VALUE_OPERATION(Value##name##NoOptimize, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic) \
    { \
        (void)ic; \
        PROLOGUE(); \
        RETURN_VALUE(unprofiled##name(ctx, left, right)); \
    } \
    VALUE_OPERATION(Value##name##Optimize, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic) \
    { \
        PROLOGUE(); \
        if (profileOf(ic)) \
            ArithProfile_observeLHSAndRHS(profileOf(ic), left, right); \
        JITMathIC_generateOutOfLine(vm, codeBlockOf(vm), ic, (const void *)operationValue##name##NoOptimize); \
        RETURN_VALUE(unprofiled##name(ctx, left, right)); \
    }
BINARY_MATH(Add, jsAdd, true)
BINARY_MATH(Sub, jsSub, false)
BINARY_MATH(Mul, jsMul, false)
#undef BINARY_MATH
VALUE_OPERATION(ValueAddNotNumber, EncodedJSValue left, EncodedJSValue right)
{
    PROLOGUE();
    RETURN_VALUE(unprofiledAdd(ctx, left, right));
}

static JSValue negated(JSGlobalObject *ctx, JSValue operand) { return JSValue_normalizeNumber(jsNegate(ctx, operand)); }
VALUE_OPERATION(ArithNegate, EncodedJSValue operand)
{
    PROLOGUE();
    RETURN_VALUE(negated(ctx, operand));
}
VALUE_OPERATION(ArithNegateProfiled, EncodedJSValue operand, UnaryArithProfile *profile)
{
    PROLOGUE();
    ArithProfile_observeArg(profile, operand);
    RETURN_VALUE(profiled(vm, profile, negated(ctx, operand), false));
}
static JIT_OPERATION_ATTRIBUTES ExceptionOperationResult arithNegateProfiledNoOptimize(JSGlobalObject *ctx, EncodedJSValue operand, JITMathIC *ic)
{
    PROLOGUE();
    ArithProfile *profile = profileOf(ic);
    ArithProfile_observeArg(profile, operand);
    RETURN_VALUE(profiled(vm, profile, negated(ctx, operand), false));
}
VALUE_OPERATION(ArithNegateProfiledOptimize, EncodedJSValue operand, JITMathIC *ic)
{
    PROLOGUE();
    ArithProfile *profile = profileOf(ic);
    ArithProfile_observeArg(profile, operand);
    JITMathIC_generateOutOfLine(vm, codeBlockOf(vm), ic, (const void *)arithNegateProfiledNoOptimize);
    RETURN_VALUE(profiled(vm, profile, negated(ctx, operand), false));
}
VALUE_OPERATION(ArithNegateOptimize, EncodedJSValue operand, JITMathIC *ic)
{
    PROLOGUE();
    if (profileOf(ic))
        ArithProfile_observeArg(profileOf(ic), operand);
    JITMathIC_generateOutOfLine(vm, codeBlockOf(vm), ic, (const void *)operationArithNegate);
    RETURN_VALUE(negated(ctx, operand));
}

/// --- the other operators
#define BINARY(name, operator) \
    VALUE_OPERATION(name, EncodedJSValue left, EncodedJSValue right) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(JSValue_normalizeNumber(operator(ctx, left, right))); \
    }
#define UNARY(name, operator) \
    VALUE_OPERATION(name, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(JSValue_normalizeNumber(operator(ctx, value))); \
    }
BINARY(ValueMod, jsRemainder)
BINARY(ValueDiv, jsDiv)
BINARY(ValuePow, jsPow)
BINARY(ValueBitAnd, jsBitwiseAnd)
BINARY(ValueBitOr, jsBitwiseOr)
BINARY(ValueBitXor, jsBitwiseXor)
BINARY(ValueBitLShift, jsLShift)
BINARY(ValueBitRShift, jsRShift)
BINARY(ValueBitURShift, jsURShift)
UNARY(ValueBitNot, jsBitwiseNot)
UNARY(Inc, jsInc)
UNARY(Dec, jsDec)
UNARY(ToNumber, JSValue_toNumber)
UNARY(ToNumeric, JSValue_toNumeric)
#undef BINARY
#undef UNARY

/// --- BigInts in cells, both sides known. NULL after an exception is the empty value.
#define BIGINT_BINARY(name, function) \
    VALUE_OPERATION(name##HeapBigInt, JSCell *left, JSCell *right) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(JSValue_fromCell(function(ctx, (JSBigInt *)(void *)left, (JSBigInt *)(void *)right))); \
    }
BIGINT_BINARY(Add, JSBigInt_add)
BIGINT_BINARY(Sub, JSBigInt_sub)
BIGINT_BINARY(Mul, JSBigInt_multiply)
BIGINT_BINARY(Div, JSBigInt_divide)
BIGINT_BINARY(Mod, JSBigInt_remainder)
BIGINT_BINARY(Pow, JSBigInt_exponentiate)
BIGINT_BINARY(BitAnd, JSBigInt_bitwiseAnd)
BIGINT_BINARY(BitOr, JSBigInt_bitwiseOr)
BIGINT_BINARY(BitXor, JSBigInt_bitwiseXor)
BIGINT_BINARY(BitLShift, JSBigInt_leftShift)
BIGINT_BINARY(BitRShift, JSBigInt_signedRightShift)
#undef BIGINT_BINARY
VALUE_OPERATION(BitNotHeapBigInt, JSCell *operand)
{
    PROLOGUE();
    RETURN_VALUE(JSValue_fromCell(JSBigInt_bitwiseNot(ctx, (JSBigInt *)(void *)operand)));
}
#define BIGINT_COMPARISON(name, operator) \
    BARE_OPERATION(uint64_t, CompareHeapBigInt##name, JSCell *a, JSCell *b) \
    { \
        JSBigIntComparisonResult order = JSBigInt_compare((const JSBigInt *)(const void *)a, (const JSBigInt *)(const void *)b); \
        return operator; \
    }
BIGINT_COMPARISON(Less, order == JSBigInt_LessThan)
BIGINT_COMPARISON(LessEq, order == JSBigInt_LessThan || order == JSBigInt_Equal)
BIGINT_COMPARISON(Greater, order == JSBigInt_GreaterThan)
BIGINT_COMPARISON(GreaterEq, order == JSBigInt_GreaterThan || order == JSBigInt_Equal)
#undef BIGINT_COMPARISON
BARE_OPERATION(uint64_t, CompareHeapBigIntEq, JSCell *a, JSCell *b) { return JSBigInt_equals((const JSBigInt *)(const void *)a, (const JSBigInt *)(const void *)b); }
VALUE_OPERATION(Int64ToBigInt, int64_t value)
{
    PROLOGUE();
    RETURN_VALUE(JSValue_fromCell(JSBigInt_createFromInt64(ctx, value)));
}
VALUE_OPERATION(UInt64ToBigInt, uint64_t value)
{
    PROLOGUE();
    RETURN_VALUE(JSValue_fromCell(JSBigInt_createFromUInt64(ctx, value)));
}

/// --- Math of a value
#define MATH(name, lower) \
    DOUBLE_OPERATION(Arith##name, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        double number = JSValue_toNumberAsDouble(ctx, value); \
        RETURN_DOUBLE(HAS_EXCEPTION() ? purifyNaN(NAN) : Math_##lower(number)); \
    }
FOR_EACH_ARITH_UNARY_OP(MATH)
MATH(Abs, fabs)
MATH(Sign, sign)
MATH(FRound, fround)
MATH(F16Round, f16round)
MATH(Sqrt, sqrt)
#undef MATH
#define ROUNDING(name, lower) \
    VALUE_OPERATION(Arith##name, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        double number = JSValue_toNumberAsDouble(ctx, value); \
        RETURN_IF_EXCEPTION(); \
        OPERATION_RETURN(vm, jsNumber(Math_##lower(number))); \
    }
ROUNDING(Round, round)
ROUNDING(Floor, floor)
ROUNDING(Ceil, ceil)
ROUNDING(Trunc, trunc)
#undef ROUNDING
VALUE_OPERATION(ArithClz32, EncodedJSValue value)
{
    PROLOGUE();
    uint32_t bits = JSValue_toUInt32(ctx, value);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, bits ? __builtin_clz(bits) : 32);
}
BARE_OPERATION(double, ArithMinMultipleDouble, const double *buffer, uint32_t elementCount)
{
    double result = buffer[0];
    for (uint32_t i = 1; i < elementCount; i++)
        result = Math_jsMinDouble(result, buffer[i]);
    return result;
}
BARE_OPERATION(double, ArithMaxMultipleDouble, const double *buffer, uint32_t elementCount)
{
    double result = buffer[0];
    for (uint32_t i = 1; i < elementCount; i++)
        result = Math_jsMaxDouble(result, buffer[i]);
    return result;
}

/// --- the bare functions of runtime/MathCommon. Folding calls the same ones.
BARE_OPERATION(double, MathPow, double x, double y) { return Math_pow(x, y); }
BARE_OPERATION(double, StdPowDouble, double x, double y) { return pow(x, y); }
BARE_OPERATION(double, FModDouble, double x, double y) { return fmod(x, y); }
BARE_OPERATION(double, FModOnInts, int32_t a, int32_t b) { return fmod(a, b); }
BARE_OPERATION(double, JSRound, double value) { return Math_round(value); }
BARE_OPERATION(double, RoundDouble, double value) { return Math_round(value); }
BARE_OPERATION(double, TruncDouble, double value) { return trunc(value); }
BARE_OPERATION(float, TruncFloat, float value) { return truncf(value); }
BARE_OPERATION(double, CeilDouble, double value) { return ceil(value); }
BARE_OPERATION(float, CeilFloat, float value) { return ceilf(value); }
BARE_OPERATION(double, FloorDouble, double value) { return floor(value); }
BARE_OPERATION(float, FloorFloat, float value) { return floorf(value); }
BARE_OPERATION(double, SqrtDouble, double value) { return sqrt(value); }
BARE_OPERATION(float, SqrtFloat, float value) { return sqrtf(value); }
/// toInt32: the 32 bits from the units place on. The mantissa is moved to its place; what is above 2^83 or below 1 has none there.
static inline uint64_t toInt32(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    int32_t exponent = (int32_t)(bits >> 52 & 0x7ff) - 1023;
    if ((uint32_t)exponent > 83)
        return 0;
    uint64_t mantissa = (bits & ((UINT64_C(1) << 52) - 1)) | UINT64_C(1) << 52;
    uint32_t result = (uint32_t)(exponent > 52 ? mantissa << (exponent - 52) : mantissa >> (52 - exponent));
    return bits >> 63 ? 0u - result : result;
}
BARE_OPERATION(uint64_t, ToInt32, double value) { return toInt32(value); }
BARE_OPERATION(uint64_t, ToInt32SensibleSlow, double value) { return toInt32(value); }

/// --- conversions and questions
/// isStrWhiteSpace of one letter: white space and line ends of the language.
static bool isStrWhiteSpace(uint32_t c)
{
    return (c >= 9 && c <= 13) || c == 32 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000 || c == 0xfeff;
}
static uint32_t letterAt(StringView view, uint32_t i) { return view.is8Bit ? ((const uint8_t *)view.data)[i] : ((const uint16_t *)view.data)[i]; }
VALUE_OPERATION(ToNumberString, JSString *string)
{
    PROLOGUE();
    StringImpl *letters = JSString_value(ctx, string);
    RETURN_IF_EXCEPTION();
    StringView view = StringImpl_view(letters);
    if (view.length == 1) {
        uint32_t c = letterAt(view, 0);
        if (c - '0' < 10)
            OPERATION_RETURN(vm, JSValue_fromInt32((int32_t)(c - '0')));
        OPERATION_RETURN(vm, isStrWhiteSpace(c) ? JSValue_fromInt32(0) : jsNumber(NAN));
    }
    if (view.length == 2 && letterAt(view, 0) == '-') {
        uint32_t c = letterAt(view, 1);
        if (c - '0' < 10)
            OPERATION_RETURN(vm, jsNumber(-(double)(c - '0')));
        OPERATION_RETURN(vm, jsNumber(NAN));
    }
    RETURN_VALUE(JSValue_normalizeNumber(JSValue_toNumber(ctx, JSValue_fromCell(string))));
}
static const double exactPowersOfTen[23] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7,
    1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
    1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
};
/// `integer` is what the first `integerLength` ASCII digits mean, as compiled code has read them already. Continues reading an 8-bit plain decimal number from `integerLength` while the mantissa and scale stay exact in IEEE-754 double, falling back to full string-to-number conversion otherwise.
VALUE_OPERATION(ToNumberStringAfterInteger, JSString *string, uint32_t integerLength, uint32_t integer)
{
    PROLOGUE();
    StringImpl *letters = JSString_value(ctx, string);
    RETURN_IF_EXCEPTION();
    StringView view = StringImpl_view(letters);
    if (view.is8Bit && integerLength <= view.length) {
        const uint8_t *chars = (const uint8_t *)view.data;
        uint32_t i = integerLength;
        uint64_t mantissa = integer;
        bool hasDigits = integerLength > 0;
        bool exact = true;
        while (i < view.length && chars[i] >= '0' && chars[i] <= '9') {
            uint32_t digit = (uint32_t)(chars[i] - '0');
            if (mantissa > UINT64_C(900719925474099) || (mantissa == UINT64_C(900719925474099) && digit > 1)) {
                exact = false;
                break;
            }
            mantissa = mantissa * 10 + digit;
            hasDigits = true;
            i++;
        }
        uint32_t fracDigits = 0;
        if (exact && i < view.length && chars[i] == '.') {
            i++;
            while (i < view.length && chars[i] >= '0' && chars[i] <= '9') {
                uint32_t digit = (uint32_t)(chars[i] - '0');
                if (fracDigits == 22 || mantissa > UINT64_C(900719925474099) || (mantissa == UINT64_C(900719925474099) && digit > 1)) {
                    exact = false;
                    break;
                }
                mantissa = mantissa * 10 + digit;
                fracDigits++;
                hasDigits = true;
                i++;
            }
        }
        if (exact && hasDigits) {
            while (i < view.length && isStrWhiteSpace(chars[i]))
                i++;
            if (i == view.length) {
                double result = fracDigits ? (double)mantissa / exactPowersOfTen[fracDigits] : (double)mantissa;
                OPERATION_RETURN(vm, jsNumber(result));
            }
        }
    }
    RETURN_VALUE(JSValue_normalizeNumber(JSValue_toNumber(ctx, JSValue_fromCell(string))));
}
VALUE_OPERATION(CallNumberConstructor, EncodedJSValue value)
{
    PROLOGUE();
    JSValue numeric = JSValue_toNumeric(ctx, value);
    RETURN_IF_EXCEPTION();
    if (JSValue_isNumber(numeric))
        OPERATION_RETURN(vm, JSValue_normalizeNumber(numeric));
    OPERATION_RETURN(vm, jsNumber(JSBigInt_toNumber((const JSBigInt *)(const void *)JSValue_asCell(numeric))));
}
static double maxSafeInteger(void) { return 9007199254740991.0; }
static bool isSafeInteger(double value) { return trunc(value) == value && fabs(value) <= maxSafeInteger(); }
VALUE_OPERATION(NumberIsInteger, EncodedJSValue value)
{
    PROLOGUE();
    bool isInteger = JSValue_isInt32(value) || (JSValue_isDouble(value) && isfinite(JSValue_asDouble(value)) && trunc(JSValue_asDouble(value)) == JSValue_asDouble(value));
    OPERATION_RETURN(vm, isInteger);
}
BARE_OPERATION(uint64_t, NumberIsSafeInteger, EncodedJSValue value) { return JSValue_isInt32(value) || (JSValue_isDouble(value) && isSafeInteger(JSValue_asDouble(value))); }
BARE_OPERATION(uint64_t, NumberIsSafeIntegerDouble, double value) { return isSafeInteger(value); }
VALUE_OPERATION(IsFinite, EncodedJSValue value)
{
    PROLOGUE();
    double number = JSValue_toNumberAsDouble(ctx, value);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, !!isfinite(number));
}
VALUE_OPERATION(IsNaN, EncodedJSValue value)
{
    PROLOGUE();
    double number = JSValue_toNumberAsDouble(ctx, value);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, !!isnan(number));
}
static JSValue toIntegerOrInfinity(double d) { return jsNumber(isnan(d) ? 0.0 : trunc(d) + 0.0); }
static JSValue toLength(double argument)
{
    double d = trunc(isnan(argument) ? 0.0 : argument + 0.0);
    return d <= 0 ? JSValue_fromInt32(0) : jsNumber(d < maxSafeInteger() ? d : maxSafeInteger());
}
BARE_OPERATION(EncodedJSValue, ToIntegerOrInfinityDouble, double d) { return toIntegerOrInfinity(d); }
BARE_OPERATION(EncodedJSValue, ToLengthDouble, double d) { return toLength(d); }
VALUE_OPERATION(ToIntegerOrInfinityUntyped, EncodedJSValue value)
{
    PROLOGUE();
    double number = JSValue_toNumberAsDouble(ctx, value);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, toIntegerOrInfinity(number));
}
VALUE_OPERATION(ToLengthUntyped, EncodedJSValue value)
{
    PROLOGUE();
    double number = JSValue_toNumberAsDouble(ctx, value);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, toLength(number));
}
/// A BigInt is its own key: normalizeMapKey changes only numbers.
JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operationNormalizeMapKeyHeapBigInt(VM *vm, JSBigInt *key)
{
    JIT_OPERATION_PROLOGUE(vm);
    OPERATION_RETURN(vm, JSValue_fromCell(key));
}
JIT_OPERATION_ATTRIBUTES uint64_t operationMapHashHeapBigInt(VM *vm, JSBigInt *key)
{
    JIT_OPERATION_PROLOGUE(vm);
    return jsMapHash(NULL, JSValue_fromCell(key));
}

/// --- numbers and texts
#define TO_STRING(name, type) \
    VALUE_OPERATION(name, type value, int32_t radix) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(JSValue_numberToString(ctx, jsNumber((double)value), radix)); \
    }
/// The first three ask whether the radix is one, for the others it has been asked. The body behind them asks always.
TO_STRING(Int32ToString, int32_t)
TO_STRING(Int52ToString, int64_t)
TO_STRING(DoubleToString, double)
TO_STRING(Int32ToStringWithValidRadix, int32_t)
TO_STRING(Int52ToStringWithValidRadix, int64_t)
TO_STRING(DoubleToStringWithValidRadix, double)
#undef TO_STRING

/// parseIntDouble: false where the letters of the number have to be read, because an exponent stands in them or the answer is -0.
static bool parseIntDouble(double n, JSValue *result)
{
    if (!n) {
        *result = JSValue_fromInt32(0);
        return true;
    }
    if (fabs(n) <= maxSafeInteger() && (n >= 0.000001 || n <= -1.0)) {
        *result = jsNumber(trunc(n));
        return true;
    }
    return false;
}
static ExceptionOperationResult parsedInt(JSGlobalObject *ctx, VM *vm, JSValue value, int32_t radix)
{
    JSValue result;
    if ((radix == 10 || !radix) && JSValue_isNumber(value) && parseIntDouble(JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value), &result))
        OPERATION_RETURN(vm, result);
    RETURN_VALUE(JSValue_normalizeNumber(JSValue_parseInt(ctx, value, radix)));
}
VALUE_OPERATION(ParseIntDoubleNoRadix, double value)
{
    PROLOGUE();
    return parsedInt(ctx, vm, jsNumber(value), 0);
}
VALUE_OPERATION(ParseIntStringNoRadix, JSString *string)
{
    PROLOGUE();
    return parsedInt(ctx, vm, JSValue_fromCell(string), 0);
}
VALUE_OPERATION(ParseIntGenericNoRadix, EncodedJSValue value)
{
    PROLOGUE();
    return parsedInt(ctx, vm, value, 0);
}
VALUE_OPERATION(ParseIntInt32, int32_t value, int32_t radix)
{
    PROLOGUE();
    return parsedInt(ctx, vm, JSValue_fromInt32(value), radix);
}
VALUE_OPERATION(ParseIntDouble, double value, int32_t radix)
{
    PROLOGUE();
    return parsedInt(ctx, vm, jsNumber(value), radix);
}
VALUE_OPERATION(ParseIntString, JSString *string, int32_t radix)
{
    PROLOGUE();
    return parsedInt(ctx, vm, JSValue_fromCell(string), radix);
}
VALUE_OPERATION(ParseIntGeneric, EncodedJSValue value, int32_t radix)
{
    PROLOGUE();
    return parsedInt(ctx, vm, value, radix);
}
