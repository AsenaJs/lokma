/// Numbers, bits and comparisons, after llint/LowLevelInterpreter.asm and LowLevelInterpreter64.asm (two-clause BSD).
#include "../runtime/CommonSlowPaths.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter1.c"

enum {
    ArithProfileInt = ObservedType_TypeInt32 << ArithProfile_argObservedTypeShift,
    ArithProfileNumber = ObservedType_TypeNumber << ArithProfile_argObservedTypeShift,
#define LLINT_KINDS(left, right) (ObservedType_Type##left << ArithProfile_lhsObservedTypeShift | ObservedType_Type##right << ArithProfile_rhsObservedTypeShift)
    ArithProfileIntInt = LLINT_KINDS(Int32, Int32),
    ArithProfileNumberInt = LLINT_KINDS(Number, Int32),
    ArithProfileIntNumber = LLINT_KINDS(Int32, Number),
    ArithProfileNumberNumber = LLINT_KINDS(Number, Number),
#undef LLINT_KINDS
};
/// pow with a small exponent is multiplied out.
enum { maxExponentForIntegerMathPow = 1000 };
#define LLINT_UPDATE_ARITH(profiles, index, bits) \
    do { ArithProfile *llintProfile = &cfr->codeBlock->unlinkedCode->profiles[LLINT_GETU(index)]; ArithProfile_setObserved(llintProfile, (bits)); } while (0)

LLINT_INLINE bool LLInt_isInt32(EncodedJSValue v, uint64_t numberTag) { return v >= numberTag; }
LLINT_INLINE bool LLInt_isNumber(EncodedJSValue v, uint64_t numberTag) { return v & numberTag; }
/// Of a value that is a number.
LLINT_INLINE double LLInt_toDouble(EncodedJSValue v, uint64_t numberTag) { return LLInt_isInt32(v, numberTag) ? (double)(int32_t)v : LLInt_asDouble(v); }
/// truncateToInt32. No: the value is no number, or beyond the range in which every processor truncates alike.
LLINT_INLINE bool LLInt_truncate(EncodedJSValue v, uint64_t numberTag, uint32_t *result)
{
    if (!LLInt_isNumber(v, numberTag))
        return false;
    double d = LLInt_asDouble(v);
    if ((((v - DoubleEncodeOffset) >> 52) & 0x7ff) >= 1023 + 63)
        return false;
    *result = (uint32_t)(int64_t)d;
    return true;
}
LLINT_INLINE bool LLInt_addInt32(int32_t a, int32_t b, int32_t *r) { return !__builtin_add_overflow(a, b, r); }
LLINT_INLINE bool LLInt_subInt32(int32_t a, int32_t b, int32_t *r) { return !__builtin_sub_overflow(a, b, r); }
LLINT_INLINE bool LLInt_mulInt32(int32_t a, int32_t b, int32_t *r) { return !__builtin_mul_overflow(a, b, r) && (*r || (a >= 0 && b >= 0)); }
#if defined(__x86_64__)
LLINT_INLINE bool LLInt_divInt32(int32_t a, int32_t b, int32_t *r)
{
    if (!b || (b == -1 && a == INT32_MIN) || (!a && b < 0))
        return false;
    *r = a / b;
    return *r * b == a;
}
#endif
#include "LLIntWidths.h"
#else

#define LLINT_ARITH(name, onInt32, operator) \
    LLINT_OP(name) \
    { \
        EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2); \
        uint32_t kinds; \
        if (__builtin_expect(LLInt_isInt32(a, numberTag) && LLInt_isInt32(b, numberTag), 1)) { \
            int32_t result; \
            if (__builtin_expect(!onInt32((int32_t)a, (int32_t)b, &result), 0)) \
                LLINT_SLOW(name, slow_path_##name); \
            LLINT_REGISTER(0) = numberTag | (uint32_t)result; \
            kinds = ArithProfileIntInt; \
        } else { \
            if (__builtin_expect(!LLInt_isNumber(a, numberTag) || !LLInt_isNumber(b, numberTag), 0)) \
                LLINT_SLOW(name, slow_path_##name); \
            kinds = LLInt_isInt32(a, numberTag) ? ArithProfileIntNumber : LLInt_isInt32(b, numberTag) ? ArithProfileNumberInt : ArithProfileNumberNumber; \
            LLINT_REGISTER(0) = LLInt_fromDouble(LLInt_toDouble(a, numberTag) operator LLInt_toDouble(b, numberTag)); \
        } \
        LLINT_UPDATE_ARITH(binaryArithProfiles, 3, kinds); \
        LLINT_DISPATCH(name); \
    }
LLINT_ARITH(add, LLInt_addInt32, +)
LLINT_ARITH(sub, LLInt_subInt32, -)
LLINT_ARITH(mul, LLInt_mulInt32, *)
#if defined(__x86_64__)
LLINT_ARITH(div, LLInt_divInt32, /)
#else
LLINT_OP(div) { LLINT_SLOW(div, slow_path_div); }
#endif
#undef LLINT_ARITH

LLINT_OP(mod)
{
#if defined(__x86_64__)
    EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2);
    if (__builtin_expect(LLInt_isInt32(a, numberTag) && LLInt_isInt32(b, numberTag), 1)) {
        int32_t left = (int32_t)a, right = (int32_t)b;
        if (__builtin_expect(right && !(right == -1 && left == INT32_MIN), 1)) {
            int32_t result = left % right;
            if (__builtin_expect(result || left >= 0, 1))
                LLINT_RETURN(mod, 0, numberTag | (uint32_t)result);
        }
    }
#endif
    LLINT_SLOW(mod, slow_path_mod);
}

LLINT_OP(pow)
{
    EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2);
    int32_t exponent = (int32_t)b;
    if (!LLInt_isInt32(b, numberTag) || exponent < 0 || exponent > maxExponentForIntegerMathPow || !LLInt_isNumber(a, numberTag))
        LLINT_SLOW(pow, slow_path_pow);
    double base = LLInt_toDouble(a, numberTag), result = 1;
    do {
        if (exponent & 1)
            result *= base;
        base *= base;
        exponent >>= 1;
    } while (exponent);
    LLINT_RETURN(pow, 0, LLInt_fromDouble(result));
}

#define LLINT_BITS(name, profiled, expression) \
    LLINT_OP(name) \
    { \
        EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2); \
        uint32_t left = (uint32_t)a, right = (uint32_t)b; \
        if (__builtin_expect(!LLInt_isInt32(a, numberTag) || !LLInt_isInt32(b, numberTag), 0)) { \
            if (!LLInt_isInt32(a, numberTag) && !LLInt_truncate(a, numberTag, &left)) \
                LLINT_SLOW(name, slow_path_##name); \
            if (!LLInt_isInt32(b, numberTag) && !LLInt_truncate(b, numberTag, &right)) \
                LLINT_SLOW(name, slow_path_##name); \
            profiled(LLInt_isInt32(a, numberTag) ? ArithProfileIntNumber : LLInt_isInt32(b, numberTag) ? ArithProfileNumberInt : ArithProfileNumberNumber); \
        } \
        LLINT_RETURN(name, 0, numberTag | (uint32_t)(expression)); \
    }
/// Two int32 write nothing: that is what an empty profile of these instructions means.
#define LLINT_BIT_PROFILE(bits) LLINT_UPDATE_ARITH(binaryArithProfiles, 3, bits)
#define LLINT_NO_PROFILE(bits) ((void)(bits))
LLINT_BITS(lshift, LLINT_BIT_PROFILE, left << (right & 31))
LLINT_BITS(rshift, LLINT_BIT_PROFILE, (int32_t)left >> (right & 31))
LLINT_BITS(urshift, LLINT_NO_PROFILE, left >> (right & 31))
LLINT_BITS(bitand, LLINT_BIT_PROFILE, left &right)
LLINT_BITS(bitor, LLINT_BIT_PROFILE, left | right)
LLINT_BITS(bitxor, LLINT_BIT_PROFILE, left ^ right)
#undef LLINT_BITS
#undef LLINT_BIT_PROFILE
#undef LLINT_NO_PROFILE

LLINT_OP(bitnot)
{
    EncodedJSValue value = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isInt32(value, numberTag), 0))
        LLINT_SLOW(bitnot, slow_path_bitnot);
    LLINT_RETURN(bitnot, 0, numberTag | ~(uint32_t)value);
}
LLINT_OP(unsigned)
{
    EncodedJSValue value = LLINT_VALUE(1);
    if (__builtin_expect((int32_t)value < 0, 0))
        LLINT_SLOW(unsigned, slow_path_unsigned);
    LLINT_RETURN(unsigned, 0, value);
}

#define LLINT_PRE(name, onInt32) \
    LLINT_OP(name) \
    { \
        EncodedJSValue value = LLINT_REGISTER(0); \
        int32_t result; \
        if (__builtin_expect(!LLInt_isInt32(value, numberTag) || !onInt32((int32_t)value, 1, &result), 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        LLINT_REGISTER(0) = numberTag | (uint32_t)result; \
        LLINT_UPDATE_ARITH(unaryArithProfiles, 1, ArithProfileInt); \
        LLINT_DISPATCH(name); \
    }
LLINT_PRE(inc, LLInt_addInt32)
LLINT_PRE(dec, LLInt_subInt32)
#undef LLINT_PRE

LLINT_OP(negate)
{
    EncodedJSValue value = LLINT_VALUE(1);
    uint32_t kind = ArithProfileInt;
    if (LLInt_isInt32(value, numberTag)) {
        if (__builtin_expect(!(value & 0x7fffffff), 0))
            LLINT_SLOW(negate, slow_path_negate);
        value = numberTag | (0u - (uint32_t)value);
    } else {
        if (__builtin_expect(!LLInt_isNumber(value, numberTag), 0))
            LLINT_SLOW(negate, slow_path_negate);
        value ^= UINT64_C(1) << 63;
        kind = ArithProfileNumber;
    }
    LLINT_UPDATE_ARITH(unaryArithProfiles, 2, kind);
    LLINT_RETURN(negate, 0, value);
}

/// Numbers are compared here, everything else goes the slow way.
#define LLINT_NUMBERS(answer, a, b, operator, slow) \
    bool answer; \
    if (__builtin_expect(LLInt_isInt32(a, numberTag) && LLInt_isInt32(b, numberTag), 1)) \
        answer = (int32_t)a operator(int32_t) b; \
    else { \
        if (__builtin_expect(!LLInt_isNumber(a, numberTag) || !LLInt_isNumber(b, numberTag), 0)) \
            slow; \
        answer = LLInt_toDouble(a, numberTag) operator LLInt_toDouble(b, numberTag); \
    }
#define LLINT_COMPARE(name, operator) \
    LLINT_OP(name) \
    { \
        EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2); \
        LLINT_NUMBERS(answer, a, b, operator, LLINT_SLOW(name, llint_slow_path_##name)) \
        LLINT_RETURN(name, 0, ValueFalse | answer); \
    }
#define LLINT_COMPARE_JUMP(name, operator, jumpsIf) \
    LLINT_OP(name) \
    { \
        EncodedJSValue a = LLINT_VALUE(0), b = LLINT_VALUE(1); \
        LLINT_NUMBERS(answer, a, b, operator, LLINT_SLOW_JUMP(llint_slow_path_##name)) \
        if (answer == jumpsIf) \
            LLINT_JUMP_TARGET(2); \
        LLINT_DISPATCH(name); \
    }
LLINT_COMPARE(less, <)
LLINT_COMPARE(lesseq, <=)
LLINT_COMPARE(greater, >)
LLINT_COMPARE(greatereq, >=)
LLINT_COMPARE_JUMP(jless, <, true)
LLINT_COMPARE_JUMP(jlesseq, <=, true)
LLINT_COMPARE_JUMP(jgreater, >, true)
LLINT_COMPARE_JUMP(jgreatereq, >=, true)
LLINT_COMPARE_JUMP(jnless, <, false)
LLINT_COMPARE_JUMP(jnlesseq, <=, false)
LLINT_COMPARE_JUMP(jngreater, >, false)
LLINT_COMPARE_JUMP(jngreatereq, >=, false)
#undef LLINT_COMPARE
#undef LLINT_COMPARE_JUMP
#undef LLINT_NUMBERS

/// The operands are int32 that count as unsigned.
#define LLINT_COMPARE_UNSIGNED(name, operator) \
    LLINT_OP(name) { LLINT_RETURN(name, 0, ValueFalse | ((uint32_t)LLINT_VALUE(1) operator(uint32_t) LLINT_VALUE(2))); } \
    LLINT_OP(j##name) \
    { \
        if ((uint32_t)LLINT_VALUE(0) operator(uint32_t) LLINT_VALUE(1)) \
            LLINT_JUMP_TARGET(2); \
        LLINT_DISPATCH(j##name); \
    }
LLINT_COMPARE_UNSIGNED(below, <)
LLINT_COMPARE_UNSIGNED(beloweq, <=)
#undef LLINT_COMPARE_UNSIGNED

/// Two int32 or two booleans.
#define LLINT_SAME_KIND(a, b) ((LLInt_isInt32(a, numberTag) && LLInt_isInt32(b, numberTag)) || (((a) & ~UINT64_C(1)) == ValueFalse && ((b) & ~UINT64_C(1)) == ValueFalse))
#define LLINT_EQUALITY(name, operator) \
    LLINT_OP(name) \
    { \
        EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2); \
        if (__builtin_expect(!LLINT_SAME_KIND(a, b), 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        LLINT_RETURN(name, 0, ValueFalse | ((uint32_t)a operator(uint32_t) b)); \
    } \
    LLINT_OP(j##name) \
    { \
        EncodedJSValue a = LLINT_VALUE(0), b = LLINT_VALUE(1); \
        if (__builtin_expect(!LLINT_SAME_KIND(a, b), 0)) \
            LLINT_SLOW_JUMP(llint_slow_path_j##name); \
        if ((uint32_t)a operator(uint32_t) b) \
            LLINT_JUMP_TARGET(2); \
        LLINT_DISPATCH(j##name); \
    }
LLINT_EQUALITY(eq, ==)
LLINT_EQUALITY(neq, !=)
#undef LLINT_EQUALITY
#undef LLINT_SAME_KIND

#if LLINT_WIDTH == 1
/// 1, 0, or -1 for the slow way: a double, or two texts or big numbers whose letters or digits have to be looked at.
LLINT_INLINE int LLInt_strictEqual(EncodedJSValue a, EncodedJSValue b, uint64_t mask)
{
    if (((a + DoubleEncodeOffset) | (b + DoubleEncodeOffset)) >= DoubleEncodeOffset << 1)
        return -1;
    if (a == b)
        return 1;
    if ((a & mask) || (b & mask))
        return 0;
    const JSString *left = (const JSString *)(uintptr_t)a, *right = (const JSString *)(uintptr_t)b;
    if (left->cell.type > LastValueCompareCellType || right->cell.type > LastValueCompareCellType)
        return 0;
    if (left->cell.type != StringType || right->cell.type != StringType || (left->fiber & isRopeInPointer) || (right->fiber & isRopeInPointer))
        return -1;
    const StringImpl *l = (const StringImpl *)left->fiber, *r = (const StringImpl *)right->fiber;
    if (!(l->hashAndFlags & StringImpl_flagIsAtom) || !(r->hashAndFlags & StringImpl_flagIsAtom))
        return -1;
    return l == r;
}
#endif
#define LLINT_STRICT(name, equal) \
    LLINT_OP(name) \
    { \
        int same = LLInt_strictEqual(LLINT_VALUE(1), LLINT_VALUE(2), LLINT_NOT_CELL_MASK); \
        if (__builtin_expect(same < 0, 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        LLINT_RETURN(name, 0, ValueFalse | (same == equal)); \
    } \
    LLINT_OP(j##name) \
    { \
        int same = LLInt_strictEqual(LLINT_VALUE(0), LLINT_VALUE(1), LLINT_NOT_CELL_MASK); \
        if (__builtin_expect(same < 0, 0)) \
            LLINT_SLOW_JUMP(llint_slow_path_j##name); \
        if (same == equal) \
            LLINT_JUMP_TARGET(2); \
        LLINT_DISPATCH(j##name); \
    }
LLINT_STRICT(stricteq, 1)
LLINT_STRICT(nstricteq, 0)
#undef LLINT_STRICT
#endif
