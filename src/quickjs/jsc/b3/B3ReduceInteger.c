/// JavaScriptCore: b3/B3ReduceStrength.cpp (BSD, two clauses), the rules for Add to RotL, in its order, written anew in C. The numbers for dividing by a constant come from Henry S. Warren,
/// "Hacker's Delight", chapter 10, not from JavaScriptCore's file.
#include <math.h>
#include "B3ReduceStrength.h"

#define KIND(opcode) B3Kind_make(B3_##opcode)
#define IS(v, opcode) B3Value_is((v), B3_##opcode)
#define A (r->value->child[0])
#define B (r->value->child[1])

static bool isAllOnes(const B3Value *v, B3Type type)
{
    return type == B3_Int64 ? B3Value_isInt64(v, -1) : type == B3_Int32 && B3Value_isInt32(v, -1);
}

/// A number of the form 2^n - 1, n > 0.
static bool isLowMask(uint64_t mask)
{
    return mask && !(mask & (mask + 1));
}

static uint64_t datasizeOf(const B3Value *v)
{
    return v->type == B3_Int64 ? 64 : 32;
}

static B3Value *insertMask(B3ReduceStrength *r, uint64_t datasize, uint64_t mask)
{
    return datasize == 32 ? B3ReduceStrength_insertInt32(r, (int32_t)mask) : B3ReduceStrength_insertInt64(r, (int64_t)mask);
}

/// Op(Op(x, c1), c2) becomes Op(x, c).
static bool joinConstants(B3ReduceStrength *r, B3FoldBinary *fold)
{
    B3Value *newConstant = fold(r->proc, B, A->child[1]);
    if (!newConstant)
        return false;
    B3ReduceStrength_insertValue(r, newConstant);
    A = A->child[0];
    B = newConstant;
    r->changed = true;
    return true;
}

/// The operand that two binary values share, looked for in JavaScriptCore's order, and the other two.
static bool findShared(B3Value *left, B3Value *right, B3Value **x1, B3Value **x2, B3Value **x3)
{
    for (int i = 0; i < 4; i++) {
        int inLeft = i & 1, inRight = i >> 1;
        if (left->child[inLeft] != right->child[inRight])
            continue;
        *x1 = left->child[inLeft];
        *x2 = left->child[!inLeft];
        *x3 = right->child[!inRight];
        return true;
    }
    return false;
}

static bool handleMulDistributivity(B3ReduceStrength *r)
{
    B3Value *x1, *x2, *x3;
    if (!IS(A, Mul) || !IS(B, Mul) || !findShared(A, B, &x1, &x2, &x3))
        return false;
    B3_RULE("Op(Mul(x1, x2), Mul(x1, x3))");
    B3Value *newOp = B3ReduceStrength_insert2(r, B3Kind_make(r->value->kind.opcode), x2, x3);
    B3ReduceStrength_replaceWithNew2(r, KIND(Mul), x1, newOp);
    return true;
}

static bool handleBitAndDistributivity(B3ReduceStrength *r)
{
    B3Value *x1 = NULL, *x2 = NULL, *x3 = NULL;
    if (IS(A, BitAnd) && IS(B, BitAnd)) {
        if (findShared(A, B, &x1, &x2, &x3))
            B3_RULE("Op(BitAnd(x1, x2), BitAnd(x1, x3))");
    } else if (IS(A, BitAnd) || IS(B, BitAnd)) {
        B3Value *bitAnd = IS(A, BitAnd) ? A : B, *other = IS(A, BitAnd) ? B : A;
        if (bitAnd->child[0] == other || bitAnd->child[1] == other) {
            B3_RULE("Op(BitAnd(x1, x2), x1)");
            x1 = x3 = other;
            x2 = bitAnd->child[bitAnd->child[0] == other];
        }
    }
    if (!x1)
        return false;
    B3Value *bitOp = B3ReduceStrength_insert2(r, B3Kind_make(r->value->kind.opcode), x2, x3);
    B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), x1, bitOp);
    return true;
}

static bool rotateFrom(B3ReduceStrength *r, const B3Value *shl, const B3Value *shr)
{
    if (!IS(shl, Shl) || !IS(shr, ZShr) || shl->child[0] != shr->child[0] || !B3Value_hasInt32(shl->child[1]) || !B3Value_hasInt32(shr->child[1]))
        return false;
    uint32_t width = (uint32_t)datasizeOf(r->value);
    uint32_t n = (uint32_t)B3Value_asInt32(shl->child[1]) & (width - 1), m = (uint32_t)B3Value_asInt32(shr->child[1]) & (width - 1);
    if (!n || n + m != width)
        return false;
    B3_RULE("BitOr(Shl(x, n), ZShr(x, m)) to RotR");
    B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)m);
    B3ReduceStrength_replaceWithNew2(r, KIND(RotR), shl->child[0], amount);
    return true;
}

static bool handleRotateFromShiftXorOr(B3ReduceStrength *r)
{
    return B3Value_isInteger(r->value) && (rotateFrom(r, A, B) || rotateFrom(r, B, A));
}

static void maskConstantShiftAmount(B3ReduceStrength *r)
{
    if (!B3Value_hasInt32(B))
        return;
    int32_t amount = B3Value_asInt32(B), maskedAmount = amount & (int32_t)(datasizeOf(r->value) - 1);
    if (amount == maskedAmount)
        return;
    B3_RULE("shift by a constant beyond the width");
    B = B3ReduceStrength_insertInt32(r, maskedAmount);
    r->changed = true;
}

static void handleShiftAmount(B3ReduceStrength *r)
{
    if (B3Value_isInt32(B, 0)) {
        B3_RULE("shift by 0");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }
    int32_t mask = (int32_t)datasizeOf(r->value) - 1;
    if (IS(B, BitAnd) && B3Value_hasInt32(B->child[1]) && (B3Value_asInt32(B->child[1]) & mask) == mask) {
        B3_RULE("shift by BitAnd(y, 31 or 63)");
        B = B->child[0];
        r->changed = true;
    }
}

static void reduceAdd(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);
    bool isInteger = B3Value_isInteger(r->value);

    if (IS(A, Add) && isInteger) {
        if (joinConstants(r, B3Value_addConstant)) {
            B3_RULE("Add(Add(x, c1), c2)");
            return;
        }
        if (!B3Value_hasInt(B) && B3Value_hasInt(A->child[1])) {
            B3_RULE("Add(Add(x, c), y)");
            B3Value *constant = A->child[1];
            A = B3ReduceStrength_insert2(r, KIND(Add), A->child[0], B);
            B = constant;
            r->changed = true;
            return;
        }
    }

    if (isInteger && !B3Value_hasInt(A) && IS(B, Add) && B3Value_hasInt(B->child[1])) {
        B3_RULE("Add(y, Add(x, c))");
        B3Value *constant = B->child[1];
        A = B3ReduceStrength_insert2(r, KIND(Add), B->child[0], A);
        B = constant;
        r->changed = true;
        return;
    }

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_addConstant(r->proc, A, B))) {
        B3_RULE("Add(c1, c2)");
        return;
    }

    if (isInteger && A == B) {
        B3_RULE("Add(x, x)");
        B3Value *one = B3ReduceStrength_insertInt32(r, 1);
        B3ReduceStrength_replaceWithNew2(r, KIND(Shl), A, one);
        return;
    }

    if (B3Value_isInt(B, 0)) {
        B3_RULE("Add(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (!isInteger)
        return;

    if (IS(B, Neg)) {
        B3_RULE("Add(x, Neg(y))");
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), A, B->child[0]);
        return;
    }

    if (IS(A, Neg)) {
        B3_RULE("Add(Neg(x), y)");
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), B, A->child[0]);
        return;
    }

    if (IS(A, Sub) && B3Value_isInt(B, -1) && B3Value_isInt(A->child[0], 0)) {
        B3_RULE("Add(Sub(0, x), -1)");
        B3ReduceStrength_replaceWithNew2(r, KIND(BitXor), A->child[1], B);
        return;
    }

    handleMulDistributivity(r);
}

static void reduceSub(B3ReduceStrength *r)
{
    if (IS(A, BitXor) && IS(A->child[0], BitAnd) && B3Value_hasInt(A->child[0]->child[1]) && B3Value_hasInt(A->child[1]) && B3Value_hasInt(B)) {
        B3Value *bitAnd = A->child[0];
        uint64_t mask1 = (uint64_t)B3Value_asInt(bitAnd->child[1]), mask2 = (uint64_t)B3Value_asInt(A->child[1]), mask3 = (uint64_t)B3Value_asInt(B);
        uint64_t width = (uint64_t)__builtin_popcountll(mask1), datasize = datasizeOf(bitAnd);
        if (isLowMask(mask1) && width < datasize && mask2 == mask3 && (mask2 << 1) - 1 == mask1) {
            B3_RULE("Sub(BitXor(BitAnd(x, m1), m2), m2)");
            B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)(datasize - width));
            B3Value *shl = B3ReduceStrength_insert2(r, KIND(Shl), bitAnd->child[0], amount);
            B3ReduceStrength_replaceWithNew2(r, KIND(SShr), shl, amount);
            return;
        }
    }

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_subConstant(r->proc, A, B))) {
        B3_RULE("Sub(c1, c2)");
        return;
    }

    if (!B3Value_isInteger(r->value))
        return;

    if (IS(A, Neg) && B3Value_isInt(B, 1)) {
        B3_RULE("Sub(Neg(x), 1)");
        B3Value *minusOne = insertMask(r, datasizeOf(A->child[0]), UINT64_MAX);
        B3ReduceStrength_replaceWithNew2(r, KIND(BitXor), A->child[0], minusOne);
        return;
    }

    if (B3Value_isInt(B, 0)) {
        B3_RULE("Sub(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    B3Value *negatedConstant = B3Value_negConstant(r->proc, B);
    if (negatedConstant) {
        B3_RULE("Sub(x, c)");
        B3ReduceStrength_insertValue(r, negatedConstant);
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), A, negatedConstant);
        return;
    }

    if (B3Value_isInt(A, 0)) {
        B3_RULE("Sub(0, x)");
        B3ReduceStrength_replaceWithNew1(r, KIND(Neg), B);
        return;
    }

    if (A == B) {
        B3_RULE("Sub(x, x)");
        B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addIntConstant(r->proc, r->value->origin, r->value->type, 0));
        return;
    }

    if (IS(B, Neg)) {
        B3_RULE("Sub(x, Neg(y))");
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), A, B->child[0]);
        return;
    }

    if (IS(A, Neg)) {
        B3_RULE("Sub(Neg(x), y)");
        B3Value *sum = B3ReduceStrength_insert2(r, KIND(Add), A->child[0], B);
        B3ReduceStrength_replaceWithNew1(r, KIND(Neg), sum);
        return;
    }

    if (IS(A, Sub)) {
        B3_RULE("Sub(Sub(a, b), c)");
        B3Value *sum = B3ReduceStrength_insert2(r, KIND(Add), A->child[1], B);
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), A->child[0], sum);
        return;
    }

    if (IS(B, Sub)) {
        B3_RULE("Sub(a, Sub(b, c))");
        B3Value *difference = B3ReduceStrength_insert2(r, KIND(Sub), A, B->child[0]);
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), difference, B->child[1]);
        return;
    }

    if (IS(A, Add)) {
        B3_RULE("Sub(Add(a, b), c)");
        B3Value *difference = B3ReduceStrength_insert2(r, KIND(Sub), A->child[1], B);
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), A->child[0], difference);
        return;
    }

    handleMulDistributivity(r);
}

static void reduceNeg(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_negConstant(r->proc, A))) {
        B3_RULE("Neg(c)");
        return;
    }

    if (IS(A, Neg)) {
        B3_RULE("Neg(Neg(x))");
        B3ReduceStrength_replaceWithIdentity(r, A->child[0]);
        return;
    }

    if (!B3Value_isInteger(r->value))
        return;

    if (IS(A, Sub)) {
        B3_RULE("Neg(Sub(x, y))");
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), A->child[1], A->child[0]);
        return;
    }

    if (IS(A, Mul) && B3Value_hasInt(A->child[1])) {
        int64_t factor = B3Value_asInt(A->child[1]);
        if (factor == (r->value->type == B3_Int32 ? INT32_MIN : INT64_MIN))
            return;
        B3_RULE("Neg(Mul(x, c))");
        B3Value *newFactor = B3ReduceStrength_insertIntConstant(r, A->child[1], -factor);
        B3ReduceStrength_replaceWithNew2(r, KIND(Mul), A->child[0], newFactor);
    }
}

static B3Value *insertNegativeZero(B3ReduceStrength *r)
{
    return r->value->type == B3_Float ? B3ReduceStrength_insertFloat(r, -0.0f) : B3ReduceStrength_insertDouble(r, -0.0);
}

/// The constant of floating point as a double, which holds every float.
static bool constantOfFP(const B3Value *v, double *value)
{
    if (B3Value_hasFloat(v))
        *value = B3Value_asFloat(v);
    else if (B3Value_hasDouble(v))
        *value = B3Value_asDouble(v);
    else
        return false;
    return true;
}

static void reduceMul(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_mulConstant(r->proc, A, B))) {
        B3_RULE("Mul(c1, c2)");
        return;
    }

    if (B3Value_hasInt(B)) {
        int64_t factor = B3Value_asInt(B);
        if (!factor) {
            B3_RULE("Mul(x, 0)");
            B3ReduceStrength_replaceWithIdentity(r, B);
            return;
        }
        if (factor == 1) {
            B3_RULE("Mul(x, 1)");
            B3ReduceStrength_replaceWithIdentity(r, A);
            return;
        }
        if (factor == -1) {
            B3_RULE("Mul(x, -1)");
            B3ReduceStrength_replaceWithNew1(r, KIND(Neg), A);
            return;
        }
        if (__builtin_popcountll((uint64_t)factor) == 1) {
            B3_RULE("Mul(x, 2^k)");
            B3Value *amount = B3ReduceStrength_insertInt32(r, __builtin_ctzll((uint64_t)factor));
            B3ReduceStrength_replaceWithNew2(r, KIND(Shl), A, amount);
            return;
        }
    }

    if (B3Value_isInteger(r->value)) {
        if (IS(B, Neg)) {
            B3_RULE("Mul(x, Neg(y))");
            B3Value *newMul = B3ReduceStrength_insert2(r, KIND(Mul), A, B->child[0]);
            B3ReduceStrength_replaceWithNew1(r, KIND(Neg), newMul);
            return;
        }
        if (IS(A, Neg)) {
            B3_RULE("Mul(Neg(x), y)");
            B3Value *newMul = B3ReduceStrength_insert2(r, KIND(Mul), A->child[0], B);
            B3ReduceStrength_replaceWithNew1(r, KIND(Neg), newMul);
            return;
        }
    }

    double factor;
    if (!constantOfFP(B, &factor))
        return;
    if (factor == 2) {
        B3_RULE("Mul(x, 2.0)");
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), A, A);
    } else if (factor == -1) {
        B3_RULE("Mul(x, -1.0)");
        B3Value *negativeZero = insertNegativeZero(r);
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), negativeZero, A);
    } else if (factor == -2) {
        B3_RULE("Mul(x, -2.0)");
        B3Value *sum = B3ReduceStrength_insert2(r, KIND(Add), A, A);
        B3Value *negativeZero = insertNegativeZero(r);
        B3ReduceStrength_replaceWithNew2(r, KIND(Sub), negativeZero, sum);
    }
}

static void reduceMulHigh(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);
    if (IS(r->value, MulHigh)) {
        if (B3ReduceStrength_replaceWithNewValue(r, B3Value_mulHighConstant(r->proc, A, B)))
            B3_RULE("MulHigh(c1, c2)");
    } else if (B3ReduceStrength_replaceWithNewValue(r, B3Value_uMulHighConstant(r->proc, A, B)))
        B3_RULE("UMulHigh(c1, c2)");
}

/// DivisionMagic<int32_t>: n / d is the high half of multiplier * n, plus or minus n when the multiplier has the other sign than d, shifted right by `shift`, plus one if that is negative.
typedef struct SignedMagic { int32_t multiplier; uint32_t shift; } SignedMagic;

/// The book's section on signed division by 2 and more, and by -2 and less: with nc the largest dividend that leaves |d| - 1, the smallest p from 32 on with
/// 2^p > nc * (|d| - 2^p mod |d|) gives the multiplier (2^p + |d| - 2^p mod |d|) / |d|.
static SignedMagic signedMagic(int32_t divisor)
{
    uint64_t d = divisor < 0 ? 0 - (uint64_t)(int64_t)divisor : (uint64_t)divisor;
    uint64_t limit = (UINT64_C(1) << 31) + (divisor < 0), nc = limit - 1 - limit % d;
    uint32_t p = 32;
    while ((UINT64_C(1) << p) <= nc * (d - (UINT64_C(1) << p) % d))
        p++;
    uint64_t power = UINT64_C(1) << p;
    uint32_t multiplier = (uint32_t)((power + d - power % d) / d);
    return (SignedMagic){ (int32_t)(divisor < 0 ? 0 - multiplier : multiplier), p - 32 };
}

/// DivisionMagic<uint32_t>. A power of two has the multiplier 0 and is a shift alone. With `add` the multiplier has a 33rd bit that is not in it, and `shift` is one less than the book's.
typedef struct UnsignedMagic { uint32_t multiplier, preShift, shift; bool add; } UnsignedMagic;

/// The book's section on unsigned division: with nc the largest dividend below 2^(32 - leadingZeros) that leaves d - 1, the smallest p from 32 on with
/// 2^p > nc * (d - 1 - (2^p - 1) mod d) gives the multiplier (2^p + d - 1 - (2^p - 1) mod d) / d.
static UnsignedMagic unsignedMagicBelow(uint32_t divisor, uint32_t leadingZeros)
{
    uint64_t d = divisor, limit = UINT64_C(1) << (32 - leadingZeros), nc = limit - 1 - limit % d;
    uint32_t p = 32;
    while ((unsigned __int128)1 << p <= (unsigned __int128)nc * (d - 1 - (uint64_t)((((unsigned __int128)1 << p) - 1) % d)))
        p++;
    unsigned __int128 power = (unsigned __int128)1 << p;
    uint64_t multiplier = (uint64_t)((power + d - 1 - (power - 1) % d) / d);
    bool add = multiplier >> 32;
    return (UnsignedMagic){ (uint32_t)multiplier, 0, p - 32 - add, add };
}

static UnsignedMagic unsignedMagic(uint32_t divisor)
{
    if (__builtin_popcount(divisor) == 1)
        return (UnsignedMagic){ .shift = (uint32_t)__builtin_ctz(divisor) };
    UnsignedMagic result = unsignedMagicBelow(divisor, 0);
    if (!result.add || divisor & 1)
        return result;
    uint32_t preShift = (uint32_t)__builtin_ctz(divisor);
    result = unsignedMagicBelow(divisor >> preShift, preShift);
    B3_check(!result.add, "a division whose dividend was shifted needs no 33rd bit");
    result.preShift = preShift;
    return result;
}

static void divideByConstant(B3ReduceStrength *r, int32_t divisor)
{
    SignedMagic magic = signedMagic(divisor);
    B3Value *dividend = A, *quotient;
    bool adds = divisor > 0 && magic.multiplier < 0, subtracts = divisor < 0 && magic.multiplier > 0;
    if (!adds && !subtracts) {
        B3_RULE("Div(x, c) with MulHigh");
        B3Value *multiplier = B3ReduceStrength_insertInt32(r, magic.multiplier);
        quotient = B3ReduceStrength_insert2(r, KIND(MulHigh), dividend, multiplier);
    } else {
        B3Value *wide = B3ReduceStrength_insert1(r, KIND(SExt32), dividend);
        B3Value *multiplier = B3ReduceStrength_insertInt64(r, magic.multiplier);
        B3Value *product = B3ReduceStrength_insert2(r, KIND(Mul), wide, multiplier);
        B3Value *half = B3ReduceStrength_insertInt32(r, 32);
        B3Value *high = B3ReduceStrength_insert2(r, KIND(ZShr), product, half);
        quotient = B3ReduceStrength_insert1(r, KIND(Trunc), high);
    }
    if (adds) {
        B3_RULE("Div(x, c) that adds x");
        quotient = B3ReduceStrength_insert2(r, KIND(Add), quotient, dividend);
    } else if (subtracts) {
        B3_RULE("Div(x, c) that subtracts x");
        quotient = B3ReduceStrength_insert2(r, KIND(Sub), quotient, dividend);
    }
    if (magic.shift) {
        B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)magic.shift);
        quotient = B3ReduceStrength_insert2(r, KIND(SShr), quotient, amount);
    }
    B3Value *signShift = B3ReduceStrength_insertInt32(r, 31);
    B3Value *sign = B3ReduceStrength_insert2(r, KIND(ZShr), quotient, signShift);
    B3ReduceStrength_replaceWithIdentity(r, B3ReduceStrength_insert2(r, KIND(Add), quotient, sign));
}

static void reduceDiv(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_divConstant(r->proc, A, B))) {
        B3_RULE("Div(c1, c2)");
        return;
    }

    if (B3Value_isFP(r->value) && (B3Value_hasFloat(B) || B3Value_hasDouble(B))) {
        bool isFloat = B3Value_hasFloat(B);
        double divisor = isFloat ? B3Value_asFloat(B) : B3Value_asDouble(B);
        if (divisor == -1) {
            B3_RULE("Div(x, -1.0)");
            B3Value *negativeZero = insertNegativeZero(r);
            B3ReduceStrength_replaceWithNew2(r, KIND(Sub), negativeZero, A);
            return;
        }
        bool isPowerOfTwo = isFloat ? isnormal(B3Value_asFloat(B)) && !(((const B3ConstValue *)B)->i32 & 0x007fffff)
            : isnormal(divisor) && !(((const B3ConstValue *)B)->bits & UINT64_C(0x000fffffffffffff));
        if (isPowerOfTwo) {
            B3_RULE("Div(x, 2.0^k)");
            B3Value *reciprocal = isFloat ? B3ReduceStrength_insertFloat(r, 1.0f / B3Value_asFloat(B)) : B3ReduceStrength_insertDouble(r, 1.0 / divisor);
            B3ReduceStrength_replaceWithNew2(r, KIND(Mul), A, reciprocal);
            return;
        }
    }

    if (!B3Value_hasInt(B))
        return;
    int64_t divisor = B3Value_asInt(B);
    if (divisor == -1) {
        B3_RULE("Div(x, -1)");
        B3ReduceStrength_replaceWithNew1(r, KIND(Neg), A);
    } else if (!divisor) {
        B3_RULE("Div(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, B);
    } else if (divisor == 1) {
        B3_RULE("Div(x, 1)");
        B3ReduceStrength_replaceWithIdentity(r, A);
    } else if (r->value->type == B3_Int32 && r->proc->optLevel >= 2)
        divideByConstant(r, (int32_t)divisor);
}

static void reduceUDiv(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_uDivConstant(r->proc, A, B))) {
        B3_RULE("UDiv(c1, c2)");
        return;
    }

    if (!B3Value_hasInt(B))
        return;
    if (B3Value_isInt(B, 0)) {
        B3_RULE("UDiv(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, B);
        return;
    }
    if (B3Value_isInt(B, 1)) {
        B3_RULE("UDiv(x, 1)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }
    if (r->value->type != B3_Int32 || r->proc->optLevel < 2)
        return;

    UnsignedMagic magic = unsignedMagic((uint32_t)B3Value_asInt32(B));
    B3Value *dividend = A;
    if (!magic.multiplier) {
        B3_RULE("UDiv(x, 2^k)");
        B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)magic.shift);
        B3ReduceStrength_replaceWithNew2(r, KIND(ZShr), dividend, amount);
        return;
    }
    if (magic.add) {
        B3_RULE("UDiv(x, c) with 33 bits");
        uint64_t shiftedMagic = (magic.multiplier | UINT64_C(1) << 32) << (31 - magic.shift);
        B3Value *wide = B3ReduceStrength_insert1(r, KIND(ZExt32), dividend);
        B3Value *multiplier = B3ReduceStrength_insertInt64(r, (int64_t)shiftedMagic);
        B3Value *high = B3ReduceStrength_insert2(r, KIND(UMulHigh), wide, multiplier);
        B3ReduceStrength_replaceWithNew1(r, KIND(Trunc), high);
        return;
    }
    if (magic.preShift) {
        B3_RULE("UDiv(x, c) that shifts first");
        B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)magic.preShift);
        dividend = B3ReduceStrength_insert2(r, KIND(ZShr), dividend, amount);
    }
    B3_RULE("UDiv(x, c) with UMulHigh");
    B3Value *multiplier = B3ReduceStrength_insertInt32(r, (int32_t)magic.multiplier);
    B3Value *quotient = B3ReduceStrength_insert2(r, KIND(UMulHigh), dividend, multiplier);
    if (magic.shift) {
        B3Value *amount = B3ReduceStrength_insertInt32(r, (int32_t)magic.shift);
        quotient = B3ReduceStrength_insert2(r, KIND(ZShr), quotient, amount);
    }
    B3ReduceStrength_replaceWithIdentity(r, quotient);
}

static void reduceMod(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_modConstant(r->proc, A, B))) {
        B3_RULE("Mod(c1, c2)");
        return;
    }

    if (!B3Value_hasInt(B))
        return;
    if (B3Value_isInt(B, 0)) {
        B3_RULE("Mod(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, B);
        return;
    }
    if (r->proc->optLevel < 2)
        return;
    B3_RULE("Mod(x, c)");
    B3Kind divKind = KIND(Div);
    divKind.isChill = r->value->kind.isChill;
    B3Value *quotient = B3ReduceStrength_insert2(r, divKind, A, B);
    B3Value *product = B3ReduceStrength_insert2(r, KIND(Mul), quotient, B);
    B3ReduceStrength_replaceWithIdentity(r, B3ReduceStrength_insert2(r, KIND(Sub), A, product));
}

static void reduceUMod(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_uModConstant(r->proc, A, B)))
        B3_RULE("UMod(c1, c2)");
}

/// BitXor(x, -1) on the left, or on both sides.
static bool isNot(const B3Value *v, B3Type type)
{
    return IS(v, BitXor) && isAllOnes(v->child[1], type);
}

/// BitAnd and BitOr of two values that are turned round, or of one and a constant: `dual` is the other operation.
static bool handleDeMorgan(B3ReduceStrength *r, B3Kind dual)
{
    B3Type type = r->value->type;
    if (!isNot(A, type))
        return false;
    if (isNot(B, type)) {
        B3_RULE("BitAnd or BitOr(Not(x), Not(y))");
        B3Value *allOnes = B->child[1];
        B3Value *inner = B3ReduceStrength_insert2(r, dual, A->child[0], B->child[0]);
        B3ReduceStrength_replaceWithNew2(r, KIND(BitXor), inner, allOnes);
        return true;
    }
    if (!B3Value_hasInt(B))
        return false;
    B3_RULE("BitAnd or BitOr(Not(x), c)");
    B3Value *newConstant = B3Value_bitXorConstant(r->proc, B, A->child[1]);
    B3_check(newConstant, "constants of two types");
    B3ReduceStrength_insertValue(r, newConstant);
    B3Value *inner = B3ReduceStrength_insert2(r, dual, A->child[0], newConstant);
    B3ReduceStrength_replaceWithNew2(r, KIND(BitXor), inner, A->child[1]);
    return true;
}

/// maskShift = mask << shiftAmount with mask = 2^width - 1, 0 < width < datasize, and nothing of it beyond the datasize.
static bool isShiftedMask(uint64_t maskShift, uint64_t shiftAmount, uint64_t datasize, uint64_t *mask)
{
    if (!maskShift || shiftAmount >= datasize || (uint64_t)__builtin_ctzll(maskShift) != shiftAmount)
        return false;
    *mask = maskShift >> shiftAmount;
    uint64_t width = (uint64_t)__builtin_popcountll(*mask);
    return isLowMask(*mask) && width < datasize && shiftAmount + width <= datasize;
}

static bool hasShiftAmount(const B3Value *shift)
{
    return B3Value_hasInt(shift->child[1]) && B3Value_asInt(shift->child[1]) >= 0;
}

static void reduceBitAnd(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_bitAndConstant(r->proc, A, B))) {
        B3_RULE("BitAnd(c1, c2)");
        return;
    }

    if (IS(A, BitAnd) && joinConstants(r, B3Value_bitAndConstant))
        B3_RULE("BitAnd(BitAnd(x, c1), c2)");

    if (A == B) {
        B3_RULE("BitAnd(x, x)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (B3Value_isInt(B, 0)) {
        B3_RULE("BitAnd(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, B);
        return;
    }

    if (IS(A, ZShr) && hasShiftAmount(A) && B3Value_hasInt(B)) {
        uint64_t shiftAmount = (uint64_t)B3Value_asInt(A->child[1]), mask = (uint64_t)B3Value_asInt(B), datasize = datasizeOf(A->child[0]);
        if (shiftAmount < datasize && isLowMask(mask) && shiftAmount + (uint64_t)__builtin_popcountll(mask) >= datasize) {
            B3_RULE("BitAnd(ZShr(x, n), mask)");
            B3ReduceStrength_replaceWithIdentity(r, A);
            return;
        }
    }

    if (IS(A, Shl) && hasShiftAmount(A) && B3Value_hasInt(B)) {
        uint64_t datasize = datasizeOf(A->child[0]), mask;
        if (isShiftedMask((uint64_t)B3Value_asInt(B), (uint64_t)B3Value_asInt(A->child[1]), datasize, &mask)) {
            B3_RULE("BitAnd(Shl(x, n), mask << n)");
            B3Value *maskValue = insertMask(r, datasize, mask);
            B3Value *bitAnd = B3ReduceStrength_insert2(r, KIND(BitAnd), A->child[0], maskValue);
            B3ReduceStrength_replaceWithNew2(r, KIND(Shl), bitAnd, A->child[1]);
            return;
        }
    }

    if (isAllOnes(B, r->value->type)) {
        B3_RULE("BitAnd(x, -1)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (B3Value_isInt64(B, 0xffffffff)) {
        B3_RULE("BitAnd(x, 32 ones)");
        B3Value *low = B3ReduceStrength_insert1(r, KIND(Trunc), A);
        B3ReduceStrength_replaceWithIdentity(r, B3ReduceStrength_insert1(r, KIND(ZExt32), low));
        return;
    }

    if (IS(A, SExt8) && B3Value_hasInt32(B) && !(B3Value_asInt32(B) & ~0xff)) {
        B3_RULE("BitAnd(SExt8(x), mask)");
        A = A->child[0];
        r->changed = true;
        return;
    }

    if (IS(A, SExt16) && B3Value_hasInt32(B) && !(B3Value_asInt32(B) & ~0xffff)) {
        B3_RULE("BitAnd(SExt16(x), mask)");
        A = A->child[0];
        r->changed = true;
        return;
    }

    if (IS(A, SExt32) && B3Value_hasInt64(B) && !((uint64_t)B3Value_asInt64(B) >> 32)) {
        B3_RULE("BitAnd(SExt32(x), mask)");
        A = B3ReduceStrength_insert1(r, KIND(ZExt32), A->child[0]);
        r->changed = true;
        return;
    }

    if (B3Value_hasInt(B) && (IS(A, BitOr) || IS(A, BitXor)) && B3Value_hasInt(A->child[1]) && !(B3Value_asInt(A->child[1]) & B3Value_asInt(B))) {
        B3_RULE("BitAnd(BitOr or BitXor(x, c1), c2) without a common bit");
        A = A->child[0];
        r->changed = true;
        return;
    }

    handleDeMorgan(r, KIND(BitOr));
}

static void reduceBitOr(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_bitOrConstant(r->proc, A, B))) {
        B3_RULE("BitOr(c1, c2)");
        return;
    }

    if (IS(A, BitOr) && joinConstants(r, B3Value_bitOrConstant))
        B3_RULE("BitOr(BitOr(x, c1), c2)");

    if (A == B) {
        B3_RULE("BitOr(x, x)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (B3Value_isInt(B, 0)) {
        B3_RULE("BitOr(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (isAllOnes(B, r->value->type)) {
        B3_RULE("BitOr(x, -1)");
        B3ReduceStrength_replaceWithIdentity(r, B);
        return;
    }

    if (handleDeMorgan(r, KIND(BitAnd)) || handleBitAndDistributivity(r))
        return;
    handleRotateFromShiftXorOr(r);
}

static void reduceBitXor(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_bitXorConstant(r->proc, A, B))) {
        B3_RULE("BitXor(c1, c2)");
        return;
    }

    if (IS(A, BitXor) && joinConstants(r, B3Value_bitXorConstant))
        B3_RULE("BitXor(BitXor(x, c1), c2)");

    if (B3Value_isInt32(B, 1) && B3ReduceStrength_replaceWithNewValue(r, B3Value_invertedCompare(r->proc, A))) {
        B3_RULE("BitXor(compare, 1)");
        return;
    }

    if (A == B) {
        B3_RULE("BitXor(x, x)");
        B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addIntConstant(r->proc, r->value->origin, r->value->type, 0));
        return;
    }

    if (B3Value_isInt(B, 0)) {
        B3_RULE("BitXor(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, A);
        return;
    }

    if (!handleBitAndDistributivity(r))
        handleRotateFromShiftXorOr(r);
}

static void reduceShl(B3ReduceStrength *r)
{
    maskConstantShiftAmount(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_shlConstant(r->proc, A, B))) {
        B3_RULE("Shl(c1, c2)");
        return;
    }

    if ((IS(A, SShr) || IS(A, ZShr)) && B3Value_hasInt(A->child[1]) && B3Value_hasInt(B) && B3Value_asInt(A->child[1]) == B3Value_asInt(B)) {
        B3_RULE("Shl(SShr or ZShr(x, n), n)");
        uint64_t shiftAmount = (uint64_t)B3Value_asInt(B) & (datasizeOf(r->value) - 1);
        B3Value *mask = B3ReduceStrength_insertIntConstant(r, r->value, (int64_t)(UINT64_MAX << shiftAmount));
        B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), A->child[0], mask);
        return;
    }

    handleShiftAmount(r);
}

static void reduceSShr(B3ReduceStrength *r)
{
    maskConstantShiftAmount(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_sShrConstant(r->proc, A, B))) {
        B3_RULE("SShr(c1, c2)");
        return;
    }

    if (B3Value_hasInt32(B) && IS(A, Shl) && B3Value_isInt32(A->child[1], B3Value_asInt32(B))) {
        int32_t amount = B3Value_asInt32(B);
        B3Value *x = A->child[0];
        if (r->value->type == B3_Int32 && (amount == 16 || amount == 24)) {
            B3_RULE("SShr(Shl(x, 16 or 24), the same)");
            B3ReduceStrength_replaceWithNew1(r, amount == 16 ? KIND(SExt16) : KIND(SExt8), x);
            return;
        }
        if (r->value->type == B3_Int64 && (amount == 32 || amount == 48 || amount == 56)) {
            B3_RULE("SShr(Shl(x, 32, 48 or 56), the same)");
            B3Value *low = B3ReduceStrength_insert1(r, KIND(Trunc), x);
            B3ReduceStrength_replaceWithNew1(r, amount == 32 ? KIND(SExt32) : amount == 48 ? KIND(SExt16To64) : KIND(SExt8To64), low);
            return;
        }
    }

    if (B3Value_hasInt32(B) && IS(A, Mul) && B3Value_hasInt(A->child[1])) {
        int32_t amount = B3Value_asInt32(B);
        B3Value *multiply = A;
        int64_t multiplier = B3Value_asInt(multiply->child[1]);
        if (amount > 0 && (uint64_t)amount < datasizeOf(r->value) && !((uint64_t)multiplier & ((UINT64_C(1) << amount) - 1))
            && !IntRange_couldOverflowMul(B3ReduceStrength_rangeFor(multiply->child[0]), B3ReduceStrength_rangeFor(multiply->child[1]), r->value->type)) {
            B3_RULE("SShr(Mul(x, c << n), n)");
            B3Value *factor = B3ReduceStrength_insertIntConstant(r, r->value, multiplier >> amount);
            B3ReduceStrength_replaceWithNew2(r, KIND(Mul), multiply->child[0], factor);
            return;
        }
    }

    handleShiftAmount(r);
}

static void reduceZShr(B3ReduceStrength *r)
{
    maskConstantShiftAmount(r);

    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_zShrConstant(r->proc, A, B))) {
        B3_RULE("ZShr(c1, c2)");
        return;
    }

    if (IS(A, Shl) && hasShiftAmount(A) && hasShiftAmount(r->value)) {
        uint64_t amount1 = (uint64_t)B3Value_asInt(A->child[1]), amount2 = (uint64_t)B3Value_asInt(B), datasize = datasizeOf(A->child[0]);
        if (amount1 == amount2 && amount1 < datasize) {
            B3_RULE("ZShr(Shl(x, n), n)");
            B3Value *maskValue = insertMask(r, datasize, UINT64_MAX >> (64 - datasize + amount1));
            B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), A->child[0], maskValue);
            return;
        }
    }

    if (IS(A, BitAnd) && B3Value_hasInt(A->child[1]) && hasShiftAmount(r->value)) {
        uint64_t datasize = datasizeOf(A->child[0]), mask;
        if (isShiftedMask((uint64_t)B3Value_asInt(A->child[1]), (uint64_t)B3Value_asInt(B), datasize, &mask)) {
            B3_RULE("ZShr(BitAnd(x, mask << n), n)");
            B3Value *maskValue = insertMask(r, datasize, mask);
            B3Value *shifted = B3ReduceStrength_insert2(r, KIND(ZShr), A->child[0], B);
            B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), shifted, maskValue);
            return;
        }
    }

    handleShiftAmount(r);
}

static void reduceRotate(B3ReduceStrength *r)
{
    maskConstantShiftAmount(r);
    B3Value *constant = IS(r->value, RotR) ? B3Value_rotRConstant(r->proc, A, B) : B3Value_rotLConstant(r->proc, A, B);
    if (B3ReduceStrength_replaceWithNewValue(r, constant)) {
        B3_RULE("RotR or RotL(c1, c2)");
        return;
    }
    handleShiftAmount(r);
}

void B3_reduceInteger(B3ReduceStrength *r)
{
    static void (*const rules[])(B3ReduceStrength *) = {
        [B3_Add] = reduceAdd, [B3_Sub] = reduceSub, [B3_Mul] = reduceMul, [B3_Div] = reduceDiv, [B3_UDiv] = reduceUDiv, [B3_Mod] = reduceMod, [B3_UMod] = reduceUMod,
        [B3_MulHigh] = reduceMulHigh, [B3_UMulHigh] = reduceMulHigh, [B3_Neg] = reduceNeg, [B3_BitAnd] = reduceBitAnd, [B3_BitOr] = reduceBitOr, [B3_BitXor] = reduceBitXor,
        [B3_Shl] = reduceShl, [B3_SShr] = reduceSShr, [B3_ZShr] = reduceZShr, [B3_RotR] = reduceRotate, [B3_RotL] = reduceRotate,
    };
    B3Opcode opcode = r->value->kind.opcode;
    B3_check(opcode >= B3_Add && opcode <= B3_RotL && rules[opcode], "B3_reduceInteger of another opcode");
    rules[opcode](r);
}
