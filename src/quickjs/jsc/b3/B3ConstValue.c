/// JavaScriptCore: b3/B3Const32Value.cpp, B3Const64Value.cpp, B3ConstFloatValue.cpp, B3ConstDoubleValue.cpp, B3Common.h, B3Opcode.cpp, runtime/MathCommon.h (BSD, two clauses).
/// What an operation on constants gives, written anew in C. The left operand gives the origin.
#include <math.h>
#include "B3Internal.h"

typedef __int128 Int128;
typedef unsigned __int128 UInt128;

#define CONST(v) ((const B3ConstValue *)(v))
#define IS(v, opcode_) ((v)->kind.opcode == B3_##opcode_)
#define INT32(x) B3Procedure_addInt32Constant(p, v->origin, (int32_t)(x))
#define INT64(x) B3Procedure_addInt64Constant(p, v->origin, (int64_t)(x))
#define FLOAT(x) B3Procedure_addFloatConstant(p, v->origin, (x))
#define DOUBLE(x) B3Procedure_addDoubleConstant(p, v->origin, (x))

#define ON_INT32(expression) \
    if (IS(v, Const32) && IS(other, Const32)) { \
        int32_t a = CONST(v)->i32, b = CONST(other)->i32; \
        return expression; \
    }
#define ON_INT64(expression) \
    if (IS(v, Const64) && IS(other, Const64)) { \
        int64_t a = CONST(v)->i64, b = CONST(other)->i64; \
        return expression; \
    }
#define ON_FLOAT(expression) \
    if (IS(v, ConstFloat) && IS(other, ConstFloat)) { \
        float a = CONST(v)->f32, b = CONST(other)->f32; \
        return expression; \
    }
#define ON_DOUBLE(expression) \
    if (IS(v, ConstDouble) && IS(other, ConstDouble)) { \
        double a = CONST(v)->f64, b = CONST(other)->f64; \
        return expression; \
    }
/// The right operand of a shift is always an Int32.
#define ON_INT64_BY_INT32(expression) \
    if (IS(v, Const64) && IS(other, Const32)) { \
        int64_t a = CONST(v)->i64; \
        int32_t b = CONST(other)->i32; \
        return expression; \
    }
#define BINARY(name, cases) \
    B3Value *B3Value_##name(B3Procedure *p, const B3Value *v, const B3Value *other) \
    { \
        cases \
        return NULL; \
    }

static int32_t chillDiv32(int32_t a, int32_t b) { return !b ? 0 : b == -1 ? (int32_t)(0 - (uint32_t)a) : a / b; }
static int64_t chillDiv64(int64_t a, int64_t b) { return !b ? 0 : b == -1 ? (int64_t)(0 - (uint64_t)a) : a / b; }
static int32_t chillMod32(int32_t a, int32_t b) { return !b || b == -1 ? 0 : a % b; }
static int64_t chillMod64(int64_t a, int64_t b) { return !b || b == -1 ? 0 : a % b; }
static float asFloat(uint32_t bits) { return ((B3ConstValue){ .i32 = (int32_t)bits }).f32; }
static uint32_t bitsOfFloat(float x) { return (uint32_t)((B3ConstValue){ .f32 = x }).i32; }
static double asDouble(uint64_t bits) { return ((B3ConstValue){ .bits = bits }).f64; }
static uint64_t bitsOfDouble(double x) { return ((B3ConstValue){ .f64 = x }).bits; }
static uint32_t rotateRight32(uint32_t x, int32_t by) { return x >> (by & 31) | x << (-by & 31); }
static uint64_t rotateRight64(uint64_t x, int32_t by) { return x >> (by & 63) | x << (-by & 63); }

/// Math::fMax, Math::fMin: NaN wins, and +0 is more than -0.
#define EXTREMES(type, suffix) \
    static type fMax##suffix(type a, type b) \
    { \
        if (isnan(a) || isnan(b)) \
            return a + b; \
        if (a == 0 && b == 0) \
            return signbit(a) ? b : a; \
        return a < b ? b : a; \
    } \
    static type fMin##suffix(type a, type b) \
    { \
        if (isnan(a) || isnan(b)) \
            return a + b; \
        if (a == 0 && b == 0) \
            return signbit(a) ? a : b; \
        return b < a ? b : a; \
    }
EXTREMES(float, Float)
EXTREMES(double, Double)

static B3Value *checked32(B3Procedure *p, const B3Value *v, int64_t result)
{
    return result == (int32_t)result ? INT32(result) : NULL;
}

static B3Value *checked64(B3Procedure *p, const B3Value *v, Int128 result)
{
    return result == (int64_t)result ? INT64(result) : NULL;
}

BINARY(addConstant, ON_INT32(INT32((uint32_t)a + (uint32_t)b)) ON_INT64(INT64((uint64_t)a + (uint64_t)b)) ON_FLOAT(FLOAT(a + b)) ON_DOUBLE(DOUBLE(a + b)))
BINARY(subConstant, ON_INT32(INT32((uint32_t)a - (uint32_t)b)) ON_INT64(INT64((uint64_t)a - (uint64_t)b)) ON_FLOAT(FLOAT(a - b)) ON_DOUBLE(DOUBLE(a - b)))
BINARY(mulConstant, ON_INT32(INT32((uint32_t)a * (uint32_t)b)) ON_INT64(INT64((uint64_t)a * (uint64_t)b)) ON_FLOAT(FLOAT(a * b)) ON_DOUBLE(DOUBLE(a * b)))
BINARY(mulHighConstant, ON_INT32(INT32((int64_t)a * b >> 32)) ON_INT64(INT64((Int128)a * b >> 64)))
BINARY(uMulHighConstant, ON_INT32(INT32((uint64_t)(uint32_t)a * (uint32_t)b >> 32)) ON_INT64(INT64((UInt128)(uint64_t)a * (uint64_t)b >> 64)))
BINARY(checkAddConstant, ON_INT32(checked32(p, v, (int64_t)a + b)) ON_INT64(checked64(p, v, (Int128)a + b)))
BINARY(checkSubConstant, ON_INT32(checked32(p, v, (int64_t)a - b)) ON_INT64(checked64(p, v, (Int128)a - b)))
BINARY(checkMulConstant, ON_INT32(checked32(p, v, (int64_t)a * b)) ON_INT64(checked64(p, v, (Int128)a * b)))
BINARY(divConstant, ON_INT32(INT32(chillDiv32(a, b))) ON_INT64(INT64(chillDiv64(a, b))) ON_FLOAT(FLOAT(a / b)) ON_DOUBLE(DOUBLE(a / b)))
BINARY(modConstant, ON_INT32(INT32(chillMod32(a, b))) ON_INT64(INT64(chillMod64(a, b))) ON_DOUBLE(DOUBLE(fmod(a, b))))
BINARY(uDivConstant, ON_INT32(INT32(b ? (uint32_t)a / (uint32_t)b : 0)) ON_INT64(INT64(b ? (uint64_t)a / (uint64_t)b : 0)))
BINARY(uModConstant, ON_INT32(INT32(b ? (uint32_t)a % (uint32_t)b : 0)) ON_INT64(INT64(b ? (uint64_t)a % (uint64_t)b : 0)))
BINARY(fMinConstant, ON_FLOAT(FLOAT(fMinFloat(a, b))) ON_DOUBLE(DOUBLE(fMinDouble(a, b))))
BINARY(fMaxConstant, ON_FLOAT(FLOAT(fMaxFloat(a, b))) ON_DOUBLE(DOUBLE(fMaxDouble(a, b))))
BINARY(bitAndConstant, ON_INT32(INT32(a & b)) ON_INT64(INT64(a & b)) ON_FLOAT(FLOAT(asFloat(bitsOfFloat(a) & bitsOfFloat(b)))) ON_DOUBLE(DOUBLE(asDouble(bitsOfDouble(a) & bitsOfDouble(b)))))
BINARY(bitOrConstant, ON_INT32(INT32(a | b)) ON_INT64(INT64(a | b)) ON_FLOAT(FLOAT(asFloat(bitsOfFloat(a) | bitsOfFloat(b)))) ON_DOUBLE(DOUBLE(asDouble(bitsOfDouble(a) | bitsOfDouble(b)))))
BINARY(bitXorConstant, ON_INT32(INT32(a ^ b)) ON_INT64(INT64(a ^ b)) ON_FLOAT(FLOAT(asFloat(bitsOfFloat(a) ^ bitsOfFloat(b)))) ON_DOUBLE(DOUBLE(asDouble(bitsOfDouble(a) ^ bitsOfDouble(b)))))
BINARY(shlConstant, ON_INT32(INT32((uint32_t)a << (b & 31))) ON_INT64_BY_INT32(INT64((uint64_t)a << (b & 63))))
BINARY(sShrConstant, ON_INT32(INT32(a >> (b & 31))) ON_INT64_BY_INT32(INT64(a >> (b & 63))))
BINARY(zShrConstant, ON_INT32(INT32((uint32_t)a >> (b & 31))) ON_INT64_BY_INT32(INT64((uint64_t)a >> (b & 63))))
BINARY(rotRConstant, ON_INT32(INT32(rotateRight32((uint32_t)a, b & 31))) ON_INT64_BY_INT32(INT64(rotateRight64((uint64_t)a, b & 63))))
BINARY(rotLConstant, ON_INT32(INT32(rotateRight32((uint32_t)a, -(b & 31)))) ON_INT64_BY_INT32(INT64(rotateRight64((uint64_t)a, -(b & 63)))))

B3Value *B3Value_addConstantInt32(B3Procedure *p, const B3Value *v, int32_t other)
{
    if (IS(v, Const32))
        return INT32((uint32_t)CONST(v)->i32 + (uint32_t)other);
    if (IS(v, Const64))
        return INT64((uint64_t)CONST(v)->i64 + (uint64_t)(int64_t)other);
    if (IS(v, ConstFloat))
        return FLOAT(CONST(v)->f32 + (float)other);
    if (IS(v, ConstDouble))
        return DOUBLE(CONST(v)->f64 + (double)other);
    return NULL;
}

B3Value *B3Value_negConstant(B3Procedure *p, const B3Value *v)
{
    if (IS(v, Const32))
        return INT32(0 - (uint32_t)CONST(v)->i32);
    if (IS(v, Const64))
        return INT64(0 - (uint64_t)CONST(v)->i64);
    if (IS(v, ConstFloat))
        return FLOAT(-CONST(v)->f32);
    if (IS(v, ConstDouble))
        return DOUBLE(-CONST(v)->f64);
    return NULL;
}

B3Value *B3Value_checkNegConstant(B3Procedure *p, const B3Value *v)
{
    if ((IS(v, Const32) && CONST(v)->i32 != INT32_MIN) || (IS(v, Const64) && CONST(v)->i64 != INT64_MIN))
        return B3Value_negConstant(p, v);
    return NULL;
}

B3Value *B3Value_bitwiseCastConstant(B3Procedure *p, const B3Value *v)
{
    if (IS(v, Const32))
        return FLOAT(CONST(v)->f32);
    if (IS(v, Const64))
        return DOUBLE(CONST(v)->f64);
    if (IS(v, ConstFloat))
        return INT32(CONST(v)->i32);
    if (IS(v, ConstDouble))
        return INT64(CONST(v)->i64);
    return NULL;
}

B3Value *B3Value_iToDConstant(B3Procedure *p, const B3Value *v)
{
    return IS(v, Const32) ? DOUBLE((double)CONST(v)->i32) : IS(v, Const64) ? DOUBLE((double)CONST(v)->i64) : NULL;
}

B3Value *B3Value_iToFConstant(B3Procedure *p, const B3Value *v)
{
    return IS(v, Const32) ? FLOAT((float)CONST(v)->i32) : IS(v, Const64) ? FLOAT((float)CONST(v)->i64) : NULL;
}

B3Value *B3Value_doubleToFloatConstant(B3Procedure *p, const B3Value *v)
{
    return IS(v, ConstDouble) ? FLOAT((float)CONST(v)->f64) : NULL;
}

B3Value *B3Value_floatToDoubleConstant(B3Procedure *p, const B3Value *v)
{
    return IS(v, ConstFloat) ? DOUBLE((double)CONST(v)->f32) : NULL;
}

#define ROUNDING(name, onFloat, onDouble) \
    B3Value *B3Value_##name(B3Procedure *p, const B3Value *v) \
    { \
        return IS(v, ConstFloat) ? FLOAT(onFloat(CONST(v)->f32)) : IS(v, ConstDouble) ? DOUBLE(onDouble(CONST(v)->f64)) : NULL; \
    }
static float purifyFloat(float x) { return isnan(x) ? asFloat(UINT32_C(0x7fc00000)) : x; }
static double purifyDouble(double x) { return isnan(x) ? asDouble(UINT64_C(0x7ff8000000000000)) : x; }
ROUNDING(absConstant, fabsf, fabs)
ROUNDING(ceilConstant, ceilf, ceil)
ROUNDING(floorConstant, floorf, floor)
ROUNDING(fTruncConstant, truncf, trunc)
ROUNDING(sqrtConstant, sqrtf, sqrt)
ROUNDING(purifyNaNConstant, purifyFloat, purifyDouble)

static TriState triState(bool x)
{
    return x ? TriState_True : TriState_False;
}

/// `limit` is the left operand for which the answer is `atLimit`, whatever stands on the right.
#define COMPARE_INT(name, type32, type64, limit32, limit64, atLimit, operation) \
    static TriState name(const B3Value *v, const B3Value *other) \
    { \
        if ((IS(v, Const32) && (type32)CONST(v)->i32 == limit32) || (IS(v, Const64) && (type64)CONST(v)->i64 == limit64)) \
            return atLimit; \
        if (IS(v, Const32) && IS(other, Const32)) \
            return triState((type32)CONST(v)->i32 operation (type32)CONST(other)->i32); \
        if (IS(v, Const64) && IS(other, Const64)) \
            return triState((type64)CONST(v)->i64 operation (type64)CONST(other)->i64); \
        return TriState_Indeterminate; \
    }
COMPARE_INT(lessThanInt, int32_t, int64_t, INT32_MAX, INT64_MAX, TriState_False, <)
COMPARE_INT(greaterThanInt, int32_t, int64_t, INT32_MIN, INT64_MIN, TriState_False, >)
COMPARE_INT(lessEqualInt, int32_t, int64_t, INT32_MIN, INT64_MIN, TriState_True, <=)
COMPARE_INT(greaterEqualInt, int32_t, int64_t, INT32_MAX, INT64_MAX, TriState_True, >=)
COMPARE_INT(aboveInt, uint32_t, uint64_t, 0, 0, TriState_False, >)
COMPARE_INT(belowInt, uint32_t, uint64_t, UINT32_MAX, UINT64_MAX, TriState_False, <)
COMPARE_INT(aboveEqualInt, uint32_t, uint64_t, UINT32_MAX, UINT64_MAX, TriState_True, >=)
COMPARE_INT(belowEqualInt, uint32_t, uint64_t, 0, 0, TriState_True, <=)

#define COMPARE(name, onInt, operation) \
    TriState B3Value_##name(const B3Value *v, const B3Value *other) \
    { \
        ON_FLOAT(triState(a operation b)) \
        ON_DOUBLE(triState(a operation b)) \
        return onInt; \
    }
COMPARE(lessThanConstant, lessThanInt(v, other), <)
COMPARE(greaterThanConstant, greaterThanInt(v, other), >)
COMPARE(lessEqualConstant, lessEqualInt(v, other), <=)
COMPARE(greaterEqualConstant, greaterEqualInt(v, other), >=)
TriState B3Value_aboveConstant(const B3Value *v, const B3Value *other) { return aboveInt(v, other); }
TriState B3Value_belowConstant(const B3Value *v, const B3Value *other) { return belowInt(v, other); }
TriState B3Value_aboveEqualConstant(const B3Value *v, const B3Value *other) { return aboveEqualInt(v, other); }
TriState B3Value_belowEqualConstant(const B3Value *v, const B3Value *other) { return belowEqualInt(v, other); }

TriState B3Value_equalConstant(const B3Value *v, const B3Value *other)
{
    ON_INT32(triState(a == b))
    ON_INT64(triState(a == b))
    ON_FLOAT(triState(a == b))
    ON_DOUBLE(triState(a == b))
    return TriState_Indeterminate;
}

TriState B3Value_notEqualConstant(const B3Value *v, const B3Value *other)
{
    TriState equal = B3Value_equalConstant(v, other);
    return equal == TriState_Indeterminate ? equal : triState(equal == TriState_False);
}

TriState B3Value_equalOrUnorderedConstant(const B3Value *v, const B3Value *other)
{
    if ((IS(v, ConstFloat) && isnan(CONST(v)->f32)) || (IS(v, ConstDouble) && isnan(CONST(v)->f64)))
        return TriState_True;
    ON_FLOAT(triState(isnan(b) || a == b))
    ON_DOUBLE(triState(isnan(b) || a == b))
    return TriState_Indeterminate;
}

TriState B3Value_asTriState(const B3Value *v)
{
    if (IS(v, Const32))
        return triState(CONST(v)->i32 != 0);
    if (IS(v, Const64))
        return triState(CONST(v)->i64 != 0);
    if (IS(v, ConstFloat))
        return triState(CONST(v)->f32 != 0);
    if (IS(v, ConstDouble))
        return triState(CONST(v)->f64 != 0);
    return TriState_Indeterminate;
}

bool B3Value_isRounded(const B3Value *v)
{
    B3_check(B3Type_isFloat(v->type), "isRounded of something else");
    if (IS(v, ConstDouble))
        return isfinite(CONST(v)->f64) && CONST(v)->f64 == ceil(CONST(v)->f64);
    if (IS(v, ConstFloat))
        return isfinite(CONST(v)->f32) && CONST(v)->f32 == ceilf(CONST(v)->f32);
    return IS(v, Floor) || IS(v, Ceil) || IS(v, FTrunc) || IS(v, IToD) || IS(v, IToF);
}

B3Value *B3Value_invertedCompare(B3Procedure *p, const B3Value *v)
{
    static const struct { uint8_t from, to; bool isForIntOnly; } pairs[] = {
        { B3_Equal, B3_NotEqual, false }, { B3_NotEqual, B3_Equal, false }, { B3_LessThan, B3_GreaterEqual, true }, { B3_GreaterThan, B3_LessEqual, true },
        { B3_LessEqual, B3_GreaterThan, true }, { B3_GreaterEqual, B3_LessThan, true }, { B3_Above, B3_BelowEqual, false }, { B3_Below, B3_AboveEqual, false },
        { B3_AboveEqual, B3_Below, false }, { B3_BelowEqual, B3_Above, false },
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        if (v->kind.opcode == pairs[i].from && (!pairs[i].isForIntOnly || B3Type_isInt(v->child[0]->type)))
            return B3Procedure_add(p, B3Kind_make(pairs[i].to), v->type, v->origin, 2, v->child);
    }
    return NULL;
}
