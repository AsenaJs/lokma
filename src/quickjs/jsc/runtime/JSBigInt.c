/// After runtime/JSBigInt.cpp (BSD; parts of it come from V8, Dart and Go): BigInt as sign and size. Same algorithms and thresholds: product scanning, Karatsuba's multiplication, Knuth's
/// algorithm D, Burnikel's and Ziegler's division, texts by halves.
///
/// Not here: Toom-3 (from 508 digits), the multiplication by FFT, the cached inverse of a divisor that comes again. Karatsuba and the usual divisions answer in their place, with the same numbers.
#include "JSBigInt.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#undef likely
#undef unlikely
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

typedef unsigned __int128 TwoDigit;
typedef struct Span { Digit *p; size_t n; } Span;
enum { digitBits = JSBigInt_digitBits, maxLength = JSBigInt_maxLength, maxLengthBits = JSBigInt_maxLengthBits };

static inline Span JSBigInt_span(const Digit *p, size_t n) { return (Span){ (Digit *)p, n }; }
static inline Span JSBigInt_digitsOf(const JSBigInt *x) { return JSBigInt_span(x->data, x->length); }
static inline Span JSBigInt_first(Span x, size_t n)
{
    RELEASE_ASSERT(n <= x.n);
    return JSBigInt_span(x.p, n);
}
static inline Span JSBigInt_from(Span x, size_t offset)
{
    RELEASE_ASSERT(offset <= x.n);
    return JSBigInt_span(x.p + offset, x.n - offset);
}
static inline Span JSBigInt_clampedSubspan(Span x, size_t offset, size_t length)
{
    offset = offset < x.n ? offset : x.n;
    return JSBigInt_span(x.p + offset, length < x.n - offset ? length : x.n - offset);
}
static inline Span JSBigInt_normalize(Span x)
{
    while (x.n && !x.p[x.n - 1])
        x.n--;
    return x;
}
static inline void JSBigInt_zeroSpan(Span x)
{
    if (x.n)
        memset(x.p, 0, x.n * sizeof(Digit));
}
static inline void JSBigInt_copyAndZeroExtend(Span destination, Span source)
{
    RELEASE_ASSERT(source.n <= destination.n);
    if (source.n)
        memmove(destination.p, source.p, source.n * sizeof(Digit));
    JSBigInt_zeroSpan(JSBigInt_from(destination, source.n));
}

/// Vector<Digit, 32>: scratch memory that lies on the stack while it is small.
typedef struct Vector { Span span; Digit inlineBuffer[32]; } Vector;
static inline Span JSBigInt_Vector_begin(Vector *v, size_t n)
{
    v->span = JSBigInt_span(v->inlineBuffer, n);
    if (unlikely(n > 32)) {
        v->span.p = malloc(n * sizeof(Digit));
        RELEASE_ASSERT(v->span.p);
    }
    return v->span;
}
static inline void JSBigInt_Vector_end(Vector *v)
{
    if (unlikely(v->span.p != v->inlineBuffer))
        free(v->span.p);
}

static inline unsigned JSBigInt_clz(Digit x) { return x ? (unsigned)__builtin_clzll(x) : digitBits; }
static inline unsigned JSBigInt_bitWidth(size_t x) { return x ? digitBits - (unsigned)__builtin_clzll(x) : 0; }
static inline Digit JSBigInt_digitAdd(Digit a, Digit b, Digit *carry)
{
    Digit result;
    *carry += __builtin_add_overflow(a, b, &result);
    return result;
}
static inline Digit JSBigInt_digitAdd3(Digit a, Digit b, Digit c, Digit *carry)
{
    TwoDigit result = (TwoDigit)a + b + c;
    *carry = (Digit)(result >> digitBits);
    return (Digit)result;
}
static inline Digit JSBigInt_digitSub(Digit a, Digit b, Digit *borrow)
{
    Digit result;
    *borrow += __builtin_sub_overflow(a, b, &result);
    return result;
}
static inline Digit JSBigInt_digitSub2(Digit a, Digit b, Digit borrowIn, Digit *borrowOut)
{
    *borrowOut = 0;
    return JSBigInt_digitSub(JSBigInt_digitSub(a, b, borrowOut), borrowIn, borrowOut);
}
/// `high` is smaller than the divisor, so the quotient is one digit.
static inline Digit JSBigInt_digitDiv(Digit high, Digit low, Digit divisor, Digit *remainder)
{
#if defined(__x86_64__)
    Digit quotient, rest;
    __asm__("divq %[divisor]" : "=a"(quotient), "=d"(rest) : "d"(high), "a"(low), [divisor] "rm"(divisor) : "cc");
    *remainder = rest;
    return quotient;
#else
    TwoDigit dividend = (TwoDigit)high << digitBits | low;
    *remainder = (Digit)(dividend % divisor);
    return (Digit)(dividend / divisor);
#endif
}
static Digit JSBigInt_digitPow(Digit base, unsigned exponent)
{
    Digit result = 1;
    for (; exponent; exponent >>= 1, base *= base)
        if (exponent & 1)
            result *= base;
    return result;
}
static inline bool JSBigInt_productGreaterThan(Digit factor1, Digit factor2, Digit high, Digit low) { return (TwoDigit)factor1 * factor2 > ((TwoDigit)high << digitBits | low); }

static JSBigIntComparisonResult JSBigInt_compareDigits(Span x, Span y)
{
    x = JSBigInt_normalize(x), y = JSBigInt_normalize(y);
    if (x.n != y.n)
        return x.n < y.n ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    for (size_t i = x.n; i-- > 0;)
        if (x.p[i] != y.p[i])
            return x.p[i] < y.p[i] ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    return JSBigInt_Equal;
}

static Digit JSBigInt_addAndReturnCarry(Span z, Span x, Span y)
{
    RELEASE_ASSERT(z.n >= y.n && x.n >= y.n);
    Digit carry = 0;
    for (size_t i = 0; i < y.n; i++)
        z.p[i] = JSBigInt_digitAdd3(x.p[i], y.p[i], carry, &carry);
    return carry;
}
static Digit JSBigInt_subtractAndReturnBorrow(Span z, Span x, Span y)
{
    RELEASE_ASSERT(z.n >= y.n && x.n >= y.n);
    Digit borrow = 0;
    for (size_t i = 0; i < y.n; i++) {
        Digit borrowOut;
        z.p[i] = JSBigInt_digitSub2(x.p[i], y.p[i], borrow, &borrowOut);
        borrow = borrowOut;
    }
    return borrow;
}
static Digit JSBigInt_inplaceAdd(Span z, Span x) { return JSBigInt_addAndReturnCarry(z, z, x); }
static Digit JSBigInt_inplaceSub(Span z, Span x) { return JSBigInt_subtractAndReturnBorrow(z, z, x); }
static Digit JSBigInt_addDigitAndPropagate(Span x, Digit carry)
{
    for (size_t i = 0; i < x.n && carry; i++) {
        Digit newCarry = 0;
        x.p[i] = JSBigInt_digitAdd(x.p[i], carry, &newCarry);
        carry = newCarry;
    }
    return carry;
}
static Digit JSBigInt_subtractDigitAndPropagate(Span x, Digit borrow)
{
    for (size_t i = 0; i < x.n && borrow; i++) {
        Digit newBorrow = 0;
        x.p[i] = JSBigInt_digitSub(x.p[i], borrow, &newBorrow);
        borrow = newBorrow;
    }
    return borrow;
}
static Digit JSBigInt_inplaceAddAndPropagate(Span z, Span x)
{
    x = JSBigInt_normalize(x);
    return JSBigInt_addDigitAndPropagate(JSBigInt_from(z, x.n), JSBigInt_inplaceAdd(z, x));
}
static Digit JSBigInt_inplaceSubAndPropagate(Span z, Span x)
{
    x = JSBigInt_normalize(x);
    return JSBigInt_subtractDigitAndPropagate(JSBigInt_from(z, x.n), JSBigInt_inplaceSub(z, x));
}
/// Z := X + Y with X at least as long as Y. Z has one digit more than X.
static Span JSBigInt_addSchoolbook(Span x, Span y, Span z)
{
    RELEASE_ASSERT(x.n >= y.n && z.n > x.n);
    Digit carry = JSBigInt_addAndReturnCarry(z, x, y);
    for (size_t i = y.n; i < x.n; i++) {
        Digit newCarry = 0;
        z.p[i] = JSBigInt_digitAdd(x.p[i], carry, &newCarry);
        carry = newCarry;
    }
    z.p[x.n] = carry;
    return JSBigInt_first(z, x.n + 1);
}
/// Z := X - Y with X at least as large as Y.
static Span JSBigInt_subSchoolbook(Span x, Span y, Span z)
{
    RELEASE_ASSERT(x.n >= y.n && z.n >= x.n);
    Digit borrow = JSBigInt_subtractAndReturnBorrow(z, x, y);
    for (size_t i = y.n; i < x.n; i++) {
        Digit newBorrow = 0;
        z.p[i] = JSBigInt_digitSub(x.p[i], borrow, &newBorrow);
        borrow = newBorrow;
    }
    ASSERT(!borrow);
    return JSBigInt_first(z, x.n);
}
static Span JSBigInt_absoluteAddOne(Span x, Span z)
{
    JSBigInt_copyAndZeroExtend(JSBigInt_first(z, x.n + 1), x);
    JSBigInt_addDigitAndPropagate(JSBigInt_first(z, x.n + 1), 1);
    return JSBigInt_first(z, x.n + 1);
}
static Span JSBigInt_absoluteSubOne(Span x, Span z)
{
    JSBigInt_copyAndZeroExtend(JSBigInt_first(z, x.n), x);
    JSBigInt_subtractDigitAndPropagate(JSBigInt_first(z, x.n), 1);
    return JSBigInt_first(z, x.n);
}
static Span JSBigInt_leftShiftDigits(Span z, Span x, unsigned shift)
{
    RELEASE_ASSERT(z.n >= x.n);
    Digit carry = 0;
    size_t i = 0;
    for (; i < x.n; i++) {
        Digit d = x.p[i];
        z.p[i] = d << shift | carry;
        carry = shift ? d >> (digitBits - shift) : 0;
    }
    if (shift && i < z.n) {
        z.p[i] = carry;
        return JSBigInt_first(z, i + 1);
    }
    ASSERT(!carry);
    return JSBigInt_first(z, i);
}
static Span JSBigInt_rightShift(Span z, Span x, unsigned shift)
{
    x = JSBigInt_normalize(x);
    RELEASE_ASSERT(z.n >= x.n);
    for (size_t i = 0; i < x.n; i++)
        z.p[i] = x.p[i] >> shift | (shift && i + 1 < x.n ? x.p[i + 1] << (digitBits - shift) : 0);
    return JSBigInt_first(z, x.n);
}

static Span JSBigInt_multiplySingle(Span x, Digit multiplier, Span z)
{
    RELEASE_ASSERT(z.n > x.n);
    Digit carry = 0;
    for (size_t i = 0; i < x.n; i++) {
        TwoDigit product = (TwoDigit)x.p[i] * multiplier + carry;
        z.p[i] = (Digit)product;
        carry = (Digit)(product >> digitBits);
    }
    z.p[x.n] = carry;
    return JSBigInt_first(z, x.n + 1);
}
/// DigitColumnAccumulator: the sum of one column in three digits.
typedef struct Accumulator { TwoDigit low; Digit high; } Accumulator;
static inline __attribute__((always_inline)) void JSBigInt_mac(Accumulator *a, Digit x, Digit y) { a->high += __builtin_add_overflow(a->low, (TwoDigit)x * y, &a->low); }
static inline __attribute__((always_inline)) void JSBigInt_macTwice(Accumulator *a, Digit x, Digit y) { JSBigInt_mac(a, x, y), JSBigInt_mac(a, x, y); }
static inline __attribute__((always_inline)) Digit JSBigInt_storeAndShift(Accumulator *a)
{
    Digit result = (Digit)a->low;
    a->low = a->low >> digitBits | (TwoDigit)a->high << digitBits;
    a->high = 0;
    return result;
}
static inline __attribute__((always_inline)) Span JSBigInt_multiplyCombaFixed(const Digit *x, const Digit *y, Digit *z, size_t n)
{
    Accumulator a = { 0, 0 };
    for (size_t k = 0; k < 2 * n - 1; k++) {
        for (size_t i = k < n ? 0 : k - n + 1; i <= k && i < n; i++)
            JSBigInt_mac(&a, x[i], y[k - i]);
        z[k] = JSBigInt_storeAndShift(&a);
    }
    z[2 * n - 1] = (Digit)a.low;
    return JSBigInt_span(z, 2 * n);
}
static inline __attribute__((always_inline)) Span JSBigInt_squareCombaFixed(const Digit *x, Digit *z, size_t n)
{
    Accumulator a = { 0, 0 };
    for (size_t k = 0; k < 2 * n - 1; k++) {
        for (size_t i = k < n ? 0 : k - n + 1; 2 * i < k; i++)
            JSBigInt_macTwice(&a, x[i], x[k - i]);
        if (!(k & 1))
            JSBigInt_mac(&a, x[k / 2], x[k / 2]);
        z[k] = JSBigInt_storeAndShift(&a);
    }
    z[2 * n - 1] = (Digit)a.low;
    return JSBigInt_span(z, 2 * n);
}
/// Product scanning. JavaScriptCore has two forms of it, multiplySchoolbook and multiplyComba; what divides them there is which compiler makes the better loop.
static Span JSBigInt_multiplyComba(Span x, Span y, Span z)
{
    RELEASE_ASSERT(y.n && x.n >= y.n && z.n >= x.n + y.n);
    Accumulator a = { 0, 0 };
    size_t last = x.n + y.n - 1;
    for (size_t k = 0; k < last; k++) {
        size_t begin = k < y.n ? 0 : k - y.n + 1, end = k < x.n ? k : x.n - 1;
        for (size_t i = begin; i <= end; i++)
            JSBigInt_mac(&a, x.p[i], y.p[k - i]);
        z.p[k] = JSBigInt_storeAndShift(&a);
    }
    z.p[last] = (Digit)a.low;
    return JSBigInt_first(z, last + 1);
}

enum { karatsubaThreshold = 44 };
static Span JSBigInt_multiplyDigits(Span x, Span y, Span z);

static size_t JSBigInt_karatsubaRoundUpLength(size_t length)
{
    if (length <= 36)
        return (length + 1) & ~(size_t)1;
    unsigned shift = JSBigInt_bitWidth(length) - 5;
    if (length >> shift >= 0x18)
        shift++;
    size_t additive = ((size_t)1 << shift) - 1;
    if (shift >= 2 && (length & additive) < (size_t)1 << (shift - 2))
        return length;
    return (length + additive) >> shift << shift;
}
static size_t JSBigInt_karatsubaLength(size_t n)
{
    unsigned i = 0;
    for (n = JSBigInt_karatsubaRoundUpLength(n); n > karatsubaThreshold; n >>= 1)
        i++;
    return n << i;
}
static void JSBigInt_karatsubaAbsoluteDifference(Span result, Span x, Span y, bool *negative)
{
    x = JSBigInt_normalize(x), y = JSBigInt_normalize(y);
    if (JSBigInt_compareDigits(x, y) == JSBigInt_LessThan) {
        *negative = !*negative;
        Span other = x;
        x = y, y = other;
    }
    JSBigInt_zeroSpan(JSBigInt_from(result, JSBigInt_subSchoolbook(x, y, result).n));
}
static void JSBigInt_multiplyZeroPadded(Span x, Span y, Span z) { JSBigInt_zeroSpan(JSBigInt_from(z, JSBigInt_multiplyDigits(x, y, z).n)); }
static void JSBigInt_karatsubaMain(Span z, Span x, Span y, Span scratch, size_t n)
{
    if (n < karatsubaThreshold) {
        JSBigInt_multiplyZeroPadded(x, y, JSBigInt_clampedSubspan(z, 0, 2 * n));
        return;
    }
    scratch = JSBigInt_first(scratch, 4 * n);
    ASSERT(!(n & 1));
    size_t n2 = n >> 1;
    Span x0 = JSBigInt_clampedSubspan(x, 0, n2), x1 = JSBigInt_clampedSubspan(x, n2, n2), y0 = JSBigInt_clampedSubspan(y, 0, n2), y1 = JSBigInt_clampedSubspan(y, n2, n2);
    Span rest = JSBigInt_from(scratch, 2 * n), p0 = JSBigInt_first(scratch, n), p2 = JSBigInt_clampedSubspan(scratch, n, n);
    JSBigInt_karatsubaMain(p0, x0, y0, rest, n2);
    JSBigInt_copyAndZeroExtend(JSBigInt_first(z, n), p0);
    JSBigInt_karatsubaMain(p2, x1, y1, rest, n2);
    Span z2 = JSBigInt_clampedSubspan(z, n, n);
    ASSERT(JSBigInt_normalize(p2).n <= z2.n);
    JSBigInt_copyAndZeroExtend(z2, JSBigInt_first(p2, z2.n));
    Digit overflow = JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, n2), p0);
    overflow += JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, n2), p2);
    Span xDifference = JSBigInt_first(scratch, n2), yDifference = JSBigInt_clampedSubspan(scratch, n2, n2), p1 = JSBigInt_clampedSubspan(scratch, n, n);
    bool negative = false;
    JSBigInt_karatsubaAbsoluteDifference(xDifference, x1, x0, &negative);
    JSBigInt_karatsubaAbsoluteDifference(yDifference, y0, y1, &negative);
    JSBigInt_karatsubaMain(p1, xDifference, yDifference, rest, n2);
    if (negative)
        overflow -= JSBigInt_inplaceSubAndPropagate(JSBigInt_from(z, n2), p1);
    else
        overflow += JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, n2), p1);
    ASSERT(!overflow);
    (void)overflow;
}
static void JSBigInt_karatsubaStart(Span z, Span x, Span y, Span scratch, size_t k);
static void JSBigInt_karatsubaChunk(Span z, Span x, Span y, Span scratch)
{
    x = JSBigInt_normalize(x), y = JSBigInt_normalize(y);
    if (x.n < y.n) {
        Span other = x;
        x = y, y = other;
    }
    if (y.n < karatsubaThreshold)
        JSBigInt_multiplyZeroPadded(x, y, z);
    else
        JSBigInt_karatsubaStart(z, x, y, scratch, JSBigInt_karatsubaLength(y.n));
}
static void JSBigInt_karatsubaStart(Span z, Span x, Span y, Span scratch, size_t k)
{
    RELEASE_ASSERT(y.n <= z.n && x.n <= z.n - y.n);
    JSBigInt_karatsubaMain(z, x, y, scratch, k);
    if (z.n > 2 * k)
        JSBigInt_zeroSpan(JSBigInt_from(z, 2 * k));
    if (k >= x.n)
        return;
    Vector chunkProduct;
    Span product = JSBigInt_Vector_begin(&chunkProduct, 2 * k), x0 = JSBigInt_first(x, k), y0 = JSBigInt_clampedSubspan(y, 0, k), y1 = JSBigInt_clampedSubspan(y, k, y.n);
    Digit overflow = 0;
    if (y1.n) {
        JSBigInt_karatsubaChunk(product, x0, y1, scratch);
        overflow += JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, k), product);
    }
    for (size_t i = k; i < x.n; i += k) {
        Span xi = JSBigInt_clampedSubspan(x, i, k);
        JSBigInt_karatsubaChunk(product, xi, y0, scratch);
        overflow += JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, i), product);
        if (y1.n) {
            JSBigInt_karatsubaChunk(product, xi, y1, scratch);
            overflow += JSBigInt_inplaceAddAndPropagate(JSBigInt_from(z, i + k), product);
        }
    }
    ASSERT(!overflow);
    (void)overflow;
    JSBigInt_Vector_end(&chunkProduct);
}
static Span JSBigInt_multiplyKaratsuba(Span x, Span y, Span z)
{
    size_t k = JSBigInt_karatsubaLength(y.n);
    Vector scratch;
    z = JSBigInt_first(z, x.n + y.n);
    JSBigInt_karatsubaStart(z, x, y, JSBigInt_Vector_begin(&scratch, 4 * k), k);
    JSBigInt_Vector_end(&scratch);
    return z;
}
static Span JSBigInt_multiplyDigitsInto(Span x, Span y, Span z)
{
    RELEASE_ASSERT(y.n && x.n >= y.n && z.n >= x.n + y.n);
    if (x.n == y.n) {
        bool isSquare = x.p == y.p;
        switch (y.n) {
        case 1: return isSquare ? JSBigInt_squareCombaFixed(x.p, z.p, 1) : JSBigInt_multiplyCombaFixed(x.p, y.p, z.p, 1);
        case 2: return isSquare ? JSBigInt_squareCombaFixed(x.p, z.p, 2) : JSBigInt_multiplyCombaFixed(x.p, y.p, z.p, 2);
        case 4: return isSquare ? JSBigInt_squareCombaFixed(x.p, z.p, 4) : JSBigInt_multiplyCombaFixed(x.p, y.p, z.p, 4);
        case 8: return isSquare ? JSBigInt_squareCombaFixed(x.p, z.p, 8) : JSBigInt_multiplyCombaFixed(x.p, y.p, z.p, 8);
        case 16: return isSquare ? JSBigInt_squareCombaFixed(x.p, z.p, 16) : JSBigInt_multiplyCombaFixed(x.p, y.p, z.p, 16);
        }
    }
    if (y.n == 1)
        return JSBigInt_multiplySingle(x, y.p[0], z);
    if (y.n >= karatsubaThreshold)
        return JSBigInt_multiplyKaratsuba(x, y, z);
    return JSBigInt_multiplyComba(x, y, z);
}
static Span JSBigInt_multiplyDigits(Span x, Span y, Span z)
{
    x = JSBigInt_normalize(x), y = JSBigInt_normalize(y);
    if (!x.n || !y.n)
        return JSBigInt_first(z, 0);
    return JSBigInt_normalize(x.n >= y.n ? JSBigInt_multiplyDigitsInto(x, y, z) : JSBigInt_multiplyDigitsInto(y, x, z));
}

/// Q may be empty: then only the remainder is wanted. It may be A.
static Span JSBigInt_divideSingle(Span q, Digit *remainder, Span a, Digit b)
{
    RELEASE_ASSERT(b && a.n);
    Digit rest = 0;
    for (size_t i = a.n; i-- > 0;) {
        Digit digit = JSBigInt_digitDiv(rest, a.p[i], b, &rest);
        if (q.n)
            q.p[i] = digit;
    }
    *remainder = rest;
    return q.n ? JSBigInt_first(q, a.n) : q;
}
/// DigitDiv: Moeller's and Granlund's division by a normalized divisor with its inverse.
static inline Digit JSBigInt_divideByInverse(Digit high, Digit low, Digit divisor, Digit inverse, Digit *remainder)
{
    Digit q = high + (Digit)((TwoDigit)high * inverse >> digitBits);
    TwoDigit rest = ((TwoDigit)high << digitBits | low) - (TwoDigit)q * divisor;
    while (rest >= divisor)
        q++, rest -= divisor;
    *remainder = (Digit)rest;
    return q;
}
/// Knuth, volume 2, 4.3.1, algorithm D. Q or R may be empty. Neither comes back trimmed.
static void JSBigInt_divideSchoolbook(Span *q, Span *r, Span a, Span b)
{
    RELEASE_ASSERT(b.n >= 2 && a.n >= b.n && b.n <= maxLength);
    RELEASE_ASSERT(!q->n || q->n >= a.n - b.n);
    RELEASE_ASSERT(!r->n || r->n >= b.n);
    const size_t n = b.n, m = a.n - n;
    unsigned shift = JSBigInt_clz(b.p[n - 1]);
    Vector divisorStorage, dividendStorage, productStorage;
    Span divisor = JSBigInt_Vector_begin(&divisorStorage, n), u = JSBigInt_Vector_begin(&dividendStorage, a.n + 1), qhatv = JSBigInt_Vector_begin(&productStorage, n + 1);
    JSBigInt_leftShiftDigits(divisor, b, shift);
    JSBigInt_zeroSpan(JSBigInt_from(u, JSBigInt_leftShiftDigits(u, a, shift).n));
    if (q->n)
        *q = JSBigInt_first(*q, m + 1 < q->n ? m + 1 : q->n);
    Digit vn1 = divisor.p[n - 1], vn2 = divisor.p[n - 2], inverse = (Digit)(~(TwoDigit)0 / vn1);
    for (size_t j = m + 1; j-- > 0;) {
        Span window = JSBigInt_span(u.p + j, n + 1);
        Digit qhat = ~(Digit)0, ujn = window.p[n];
        if (ujn != vn1) {
            Digit rhat;
            qhat = JSBigInt_divideByInverse(ujn, window.p[n - 1], vn1, inverse, &rhat);
            while (JSBigInt_productGreaterThan(qhat, vn2, rhat, window.p[n - 2])) {
                qhat--;
                if (__builtin_add_overflow(rhat, vn1, &rhat))
                    break;
            }
        }
        if (qhat && JSBigInt_inplaceSub(window, JSBigInt_multiplySingle(divisor, qhat, qhatv))) {
            window.p[n] += JSBigInt_inplaceAdd(window, divisor);
            qhat--;
        }
        if (j < q->n)
            q->p[j] = qhat;
        else
            ASSERT(!q->n || !qhat);
    }
    if (r->n)
        *r = JSBigInt_rightShift(*r, u, shift);
    JSBigInt_Vector_end(&divisorStorage), JSBigInt_Vector_end(&dividendStorage), JSBigInt_Vector_end(&productStorage);
}

enum { burnikelZieglerThreshold = 16, minBurnikelZieglerDivisorSize = 24, minBurnikelZieglerQuotientSize = 48 };
static bool JSBigInt_greaterThanOrEqual(Span a, Span b) { return JSBigInt_compareDigits(a, b) != JSBigInt_LessThan; }
static void JSBigInt_burnikelZieglerBasecase(Span q, Span r, Span a, Span b)
{
    a = JSBigInt_normalize(a);
    JSBigIntComparisonResult comparison = JSBigInt_compareDigits(a, b);
    if (comparison != JSBigInt_GreaterThan) {
        JSBigInt_zeroSpan(q);
        if (comparison == JSBigInt_Equal)
            JSBigInt_zeroSpan(r), q.p[0] = 1;
        else
            JSBigInt_copyAndZeroExtend(r, a);
        return;
    }
    Span quotient = q, remainder = r;
    JSBigInt_divideSchoolbook(&quotient, &remainder, a, b);
    JSBigInt_zeroSpan(JSBigInt_from(q, quotient.n)), JSBigInt_zeroSpan(JSBigInt_from(r, remainder.n));
}
static void JSBigInt_burnikelZieglerD2n1n(Span q, Span r, Span a, Span b, Span scratch);
static void JSBigInt_burnikelZieglerD3n2n(Span q, Span r, Span a1a2, Span a3, Span b, Span scratch)
{
    RELEASE_ASSERT(!(b.n & 1));
    size_t n = b.n / 2;
    RELEASE_ASSERT(a1a2.n == 2 * n && a3.n == n && q.n == n && r.n == 2 * n && scratch.n >= 2 * n);
    Span a1 = JSBigInt_from(a1a2, n), a2 = JSBigInt_first(a1a2, n), b1 = JSBigInt_from(b, n), b2 = JSBigInt_first(b, n), r1 = JSBigInt_from(r, n);
    Digit r1High = 0;
    if (JSBigInt_compareDigits(a1, b1) == JSBigInt_LessThan)
        JSBigInt_burnikelZieglerD2n1n(q, r1, a1a2, b1, scratch);
    else {
        memset(q.p, 0xff, n * sizeof(Digit));
        JSBigInt_zeroSpan(JSBigInt_from(r1, JSBigInt_subSchoolbook(a1, b1, r1).n));
        r1High = r1.p[0];
        r1High += JSBigInt_addAndReturnCarry(r1, a2, b1);
    }
    Span d = JSBigInt_first(scratch, 2 * n);
    JSBigInt_multiplyZeroPadded(q, b2, d);
    JSBigInt_copyAndZeroExtend(JSBigInt_first(r, n), a3);
    while (!r1High && !JSBigInt_greaterThanOrEqual(r, d)) {
        r1High += JSBigInt_inplaceAdd(r, b);
        JSBigInt_subtractDigitAndPropagate(q, 1);
    }
    Digit borrow = JSBigInt_inplaceSub(r, d);
    ASSERT(borrow == r1High);
    (void)borrow;
}
static void JSBigInt_burnikelZieglerD2n1n(Span q, Span r, Span a, Span b, Span scratch)
{
    size_t n = b.n;
    RELEASE_ASSERT(a.n == 2 * n && q.n == n && r.n == n);
    if (n & 1 || n < burnikelZieglerThreshold) {
        JSBigInt_burnikelZieglerBasecase(q, r, a, b);
        return;
    }
    RELEASE_ASSERT(scratch.n >= 2 * n);
    Span r1 = JSBigInt_first(scratch, n), rest = JSBigInt_from(scratch, n);
    JSBigInt_burnikelZieglerD3n2n(JSBigInt_from(q, n / 2), r1, JSBigInt_from(a, n), JSBigInt_clampedSubspan(a, n / 2, n / 2), b, rest);
    JSBigInt_burnikelZieglerD3n2n(JSBigInt_first(q, n / 2), r, r1, JSBigInt_first(a, n / 2), b, rest);
}
static void JSBigInt_divideBurnikelZiegler(Span *q, Span *r, Span a, Span b)
{
    size_t quotientLength = a.n - b.n + 1, s = b.n;
    size_t m = (size_t)1 << JSBigInt_bitWidth(s / burnikelZieglerThreshold), n = (s + m - 1) / m * m;
    unsigned sigma = JSBigInt_clz(b.p[s - 1]);
    size_t digitShift = n - s, extraDigit = JSBigInt_clz(a.p[a.n - 1]) < sigma + 1, aLength = a.n + digitShift + extraDigit;
    Vector storage;
    Span temp = JSBigInt_Vector_begin(&storage, n * 7 + aLength);
    Span bShifted = JSBigInt_first(temp, n), z = JSBigInt_clampedSubspan(temp, n, 2 * n), ri = JSBigInt_clampedSubspan(temp, 3 * n, n), qi = JSBigInt_clampedSubspan(temp, 4 * n, n), scratch = JSBigInt_clampedSubspan(temp, 5 * n, 2 * n);
    Span aShifted = JSBigInt_clampedSubspan(temp, 7 * n, aLength);
    JSBigInt_zeroSpan(JSBigInt_first(bShifted, digitShift));
    JSBigInt_leftShiftDigits(JSBigInt_from(bShifted, digitShift), b, sigma);
    JSBigInt_zeroSpan(JSBigInt_first(aShifted, digitShift));
    JSBigInt_zeroSpan(JSBigInt_from(aShifted, digitShift + JSBigInt_leftShiftDigits(JSBigInt_from(aShifted, digitShift), a, sigma).n));
    size_t t = (aLength + n - 1) / n > 2 ? (aLength + n - 1) / n : 2;
    JSBigInt_copyAndZeroExtend(z, JSBigInt_clampedSubspan(aShifted, n * (t - 2), 2 * n));
    JSBigInt_burnikelZieglerD2n1n(qi, ri, z, bShifted, scratch);
    if (q->n)
        JSBigInt_copyAndZeroExtend(JSBigInt_from(*q, n * (t - 2)), JSBigInt_normalize(qi));
    for (size_t i = t - 2; i-- > 0;) {
        JSBigInt_copyAndZeroExtend(JSBigInt_from(z, n), ri);
        JSBigInt_copyAndZeroExtend(JSBigInt_first(z, n), JSBigInt_clampedSubspan(aShifted, n * i, n));
        JSBigInt_burnikelZieglerD2n1n(q->n ? JSBigInt_clampedSubspan(*q, i * n, n) : qi, ri, z, bShifted, scratch);
    }
    if (r->n) {
        JSBigInt_zeroSpan(JSBigInt_from(*r, JSBigInt_rightShift(*r, JSBigInt_from(ri, digitShift), sigma).n));
        *r = JSBigInt_first(*r, s);
    }
    if (q->n)
        *q = JSBigInt_first(*q, quotientLength);
    JSBigInt_Vector_end(&storage);
}
static void JSBigInt_divideDigitsInto(Span *q, Span *r, Span a, Span b)
{
    RELEASE_ASSERT(!q->n || q->n > a.n - b.n);
    if (b.n >= minBurnikelZieglerDivisorSize && a.n - b.n + 1 >= minBurnikelZieglerQuotientSize)
        JSBigInt_divideBurnikelZiegler(q, r, a, b);
    else
        JSBigInt_divideSchoolbook(q, r, a, b);
}
/// The top digit of a is larger than that of b, and both have as many: the quotient fits into a digit, and this is it or one more.
static Digit JSBigInt_estimateQhat(Span a, Span b)
{
    const size_t n = a.n;
    unsigned shift = JSBigInt_clz(b.p[n - 1]), back = digitBits - shift;
    Digit vn1 = b.p[n - 1], vn2 = b.p[n - 2], un = 0, un1 = a.p[n - 1], un2 = a.p[n - 2], rhat;
    if (shift) {
        vn1 = b.p[n - 1] << shift | b.p[n - 2] >> back;
        vn2 = b.p[n - 2] << shift | (n >= 3 ? b.p[n - 3] >> back : 0);
        un = a.p[n - 1] >> back;
        un1 = a.p[n - 1] << shift | a.p[n - 2] >> back;
        un2 = a.p[n - 2] << shift | (n >= 3 ? a.p[n - 3] >> back : 0);
    }
    Digit qhat = JSBigInt_digitDiv(un, un1, vn1, &rhat);
    while (JSBigInt_productGreaterThan(qhat, vn2, rhat, un2)) {
        qhat--;
        if (__builtin_add_overflow(rhat, vn1, &rhat))
            break;
    }
    return qhat;
}
/// r := a - qhat * b. True if that is negative.
static bool JSBigInt_subtractProduct(Span r, Span a, Span b, Digit qhat)
{
    Digit mulCarry = 0, subBorrow = 0;
    for (size_t i = 0; i < a.n; i++) {
        TwoDigit product = (TwoDigit)qhat * b.p[i] + mulCarry;
        Digit borrowOut;
        r.p[i] = JSBigInt_digitSub2(a.p[i], (Digit)product, subBorrow, &borrowOut);
        mulCarry = (Digit)(product >> digitBits), subBorrow = borrowOut;
    }
    return mulCarry || subBorrow;
}

static const CellAttributes JSBigInt_attributes = { DoesNotNeedDestruction, HeapCell_JSCell };
static JSBigInt *JSBigInt_tooLarge(JSGlobalObject *ctx)
{
    JS_ThrowRangeError(ctx, "BigInt is too large to allocate");
    return NULL;
}
static JSBigInt *JSBigInt_birth(JSGlobalObject *ctx, size_t length)
{
    VM *vm = JS_GetRuntime(ctx);
    JSBigInt *x = Heap_allocate(vm, sizeof(JSBigInt) + length * sizeof(Digit), JSBigInt_attributes, AllocationFailureMode_ReturnNull);
    if (unlikely(!x)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    x->cell = VM_bigInts(vm)->head;
    x->length = (uint32_t)length;
    x->hash = 0;
    return x;
}
static JSBigInt *JSBigInt_tryCreateFromSpan(JSGlobalObject *ctx, bool sign, Span digits)
{
    digits = JSBigInt_normalize(digits);
    if (!digits.n)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (unlikely(digits.n > maxLength))
        return JSBigInt_tooLarge(ctx);
    JSBigInt *x = JSBigInt_birth(ctx, digits.n);
    if (likely(x)) {
        memcpy(x->data, digits.p, digits.n * sizeof(Digit));
        JSBigInt_setSign(x, sign);
    }
    return JSCell_finishCreation(JS_GetRuntime(ctx), x);
}
JSBigInt *JSBigInt_tryCreateFrom(JSGlobalObject *ctx, bool sign, const Digit *digits, size_t length) { return JSBigInt_tryCreateFromSpan(ctx, sign, JSBigInt_span(digits, length)); }
JSBigInt *JSBigInt_createZero(VM *vm) { return VM_bigInts(vm)->zero; }
JSBigInt *JSBigInt_createWithLength(JSGlobalObject *ctx, uint32_t length) { return length > maxLength ? JSBigInt_tooLarge(ctx) : JSBigInt_birth(ctx, length); }
JSBigInt *JSBigInt_createFromUInt64(JSGlobalObject *ctx, uint64_t value) { return JSBigInt_tryCreateFromSpan(ctx, false, JSBigInt_span(&value, 1)); }
JSBigInt *JSBigInt_createFromInt64(JSGlobalObject *ctx, int64_t value)
{
    Digit size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    return JSBigInt_tryCreateFromSpan(ctx, value < 0, JSBigInt_span(&size, 1));
}
JSBigInt *JSBigInt_createFromDouble(JSGlobalObject *ctx, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    if (!value)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    int rawExponent = (int)(bits >> 52) & 0x7ff;
    RELEASE_ASSERT(rawExponent >= 0x3ff && rawExponent < 0x7ff);
    unsigned exponent = (unsigned)rawExponent - 0x3ff;
    Digit digits[1024 / digitBits] = { 0 }, mantissa = (bits & ((UINT64_C(1) << 52) - 1)) | UINT64_C(1) << 52;
    if (exponent <= 52)
        digits[0] = mantissa >> (52 - exponent);
    else {
        unsigned shift = exponent - 52, place = shift / digitBits;
        digits[place] = mantissa << shift % digitBits;
        if (shift % digitBits > digitBits - 53)
            digits[place + 1] = mantissa >> (digitBits - shift % digitBits);
    }
    return JSBigInt_tryCreateFromSpan(ctx, value < 0, JSBigInt_span(digits, exponent / digitBits + 1));
}

Structure *JSBigInt_createStructure(VM *vm)
{
    extern const ClassInfo JSBigInt_info;
    extern const TypeInfo JSBigInt_typeInfo;
    return Structure_create(vm, NULL, ValueNull, JSBigInt_typeInfo, &JSBigInt_info, 0, 0);
}
void VMBigInts_initialize(VM *vm, Structure *structure)
{
    VMBigInts *b = VM_bigInts(vm);
    b->structure = structure;
    b->head = (JSCell){ .structureID = 0x100, .type = HeapBigIntType, .cellState = DefinitelyWhite };
    if (structure) {
        b->head.structureID = StructureID_encode(structure);
        memcpy((char *)&b->head + 4, &structure->typeInfoBlob, 4);
    }
    JSBigInt *zero = Heap_allocate(vm, sizeof(JSBigInt), JSBigInt_attributes, AllocationFailureMode_Assert);
    zero->cell = b->head;
    zero->length = zero->hash = 0;
    b->zero = JSCell_finishCreation(vm, zero);
}
void VMBigInts_visit(VM *vm, SlotVisitor *v)
{
    if (VM_bigInts(vm)->structure)
        SlotVisitor_appendCell(v, (JSCell *)VM_bigInts(vm)->structure);
    if (VM_bigInts(vm)->zero)
        SlotVisitor_appendCell(v, &VM_bigInts(vm)->zero->cell);
}

static inline JSBigIntComparisonResult JSBigInt_absoluteCompare(const JSBigInt *x, const JSBigInt *y) { return JSBigInt_compareDigits(JSBigInt_digitsOf(x), JSBigInt_digitsOf(y)); }
static JSBigInt *JSBigInt_absoluteAdd(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, bool sign)
{
    if (x->length < y->length) {
        JSBigInt *other = x;
        x = y, y = other;
    }
    if (!y->length)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector z;
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, JSBigInt_addSchoolbook(JSBigInt_digitsOf(x), JSBigInt_digitsOf(y), JSBigInt_Vector_begin(&z, x->length + 1)));
    JSBigInt_Vector_end(&z);
    return result;
}
static JSBigInt *JSBigInt_absoluteSub(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, bool sign)
{
    JSBigIntComparisonResult comparison = JSBigInt_absoluteCompare(x, y);
    if (comparison == JSBigInt_Equal)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (comparison == JSBigInt_LessThan) {
        JSBigInt *other = x;
        x = y, y = other, sign = !sign;
    }
    if (!y->length)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector z;
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, JSBigInt_subSchoolbook(JSBigInt_digitsOf(x), JSBigInt_digitsOf(y), JSBigInt_Vector_begin(&z, x->length)));
    JSBigInt_Vector_end(&z);
    return result;
}
JSBigInt *JSBigInt_add(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    return xSign == JSBigInt_sign(y) ? JSBigInt_absoluteAdd(ctx, x, y, xSign) : JSBigInt_absoluteSub(ctx, x, y, xSign);
}
JSBigInt *JSBigInt_sub(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    return xSign != JSBigInt_sign(y) ? JSBigInt_absoluteAdd(ctx, x, y, xSign) : JSBigInt_absoluteSub(ctx, x, y, xSign);
}
JSBigInt *JSBigInt_unaryMinus(JSGlobalObject *ctx, JSBigInt *x) { return x->length ? JSBigInt_tryCreateFromSpan(ctx, !JSBigInt_sign(x), JSBigInt_digitsOf(x)) : x; }

static JSBigInt *JSBigInt_withOneMore(JSGlobalObject *ctx, Span x, bool sign)
{
    Vector z;
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, JSBigInt_absoluteAddOne(x, JSBigInt_Vector_begin(&z, x.n + 1)));
    JSBigInt_Vector_end(&z);
    return result;
}
static JSBigInt *JSBigInt_withOneLess(JSGlobalObject *ctx, Span x, bool sign)
{
    Vector z;
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, JSBigInt_absoluteSubOne(x, JSBigInt_Vector_begin(&z, x.n)));
    JSBigInt_Vector_end(&z);
    return result;
}
JSBigInt *JSBigInt_inc(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) ? JSBigInt_withOneLess(ctx, JSBigInt_digitsOf(x), true) : JSBigInt_withOneMore(ctx, JSBigInt_digitsOf(x), false); }
JSBigInt *JSBigInt_dec(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) || !x->length ? JSBigInt_withOneMore(ctx, JSBigInt_digitsOf(x), true) : JSBigInt_withOneLess(ctx, JSBigInt_digitsOf(x), false); }
JSBigInt *JSBigInt_bitwiseNot(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) ? JSBigInt_withOneLess(ctx, JSBigInt_digitsOf(x), false) : JSBigInt_withOneMore(ctx, JSBigInt_digitsOf(x), true); }

JSBigInt *JSBigInt_multiply(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    if (x->length < y->length) {
        JSBigInt *other = x;
        x = y, y = other;
    }
    if (!y->length)
        return y;
    bool sign = JSBigInt_sign(x) != JSBigInt_sign(y);
    if (y->length == 1 && y->data[0] == 1)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    size_t length = (size_t)x->length + y->length;
    if (unlikely(length - 1 > maxLength))
        return JSBigInt_tooLarge(ctx);
    JSBigInt *result = JSBigInt_birth(ctx, length);
    if (unlikely(!result))
        return NULL;
    Span digits = JSBigInt_normalize(JSBigInt_multiplyDigitsInto(JSBigInt_digitsOf(x), JSBigInt_digitsOf(y), JSBigInt_span(result->data, length)));
    ensureStillAlive(x);
    ensureStillAlive(y);
    result->length = (uint32_t)digits.n;
    JSBigInt_setSign(result, sign);
    JSCell_finishCreation(JS_GetRuntime(ctx), result);
    return unlikely(digits.n > maxLength) ? JSBigInt_tooLarge(ctx) : result;
}
JSBigInt *JSBigInt_exponentiate(JSGlobalObject *ctx, JSBigInt *base, JSBigInt *exponent)
{
    if (JSBigInt_sign(exponent)) {
        JS_ThrowRangeError(ctx, "BigInt negative exponent");
        return NULL;
    }
    if (!exponent->length)
        return JSBigInt_createFromInt64(ctx, 1);
    if (!base->length)
        return base;
    if (base->length == 1 && base->data[0] == 1)
        return JSBigInt_sign(base) && !(exponent->data[0] & 1) ? JSBigInt_unaryMinus(ctx, base) : base;
    if (exponent->length == 1 && exponent->data[0] == 1)
        return base;
    if (exponent->length > 1 || exponent->data[0] >= maxLengthBits) {
        JS_ThrowRangeError(ctx, "BigInt is too large");
        return NULL;
    }
    unsigned n = (unsigned)exponent->data[0];
    if (base->length == 1 && base->data[0] == 2) {
        Vector power;
        Span digits = JSBigInt_Vector_begin(&power, n / digitBits + 1);
        JSBigInt_zeroSpan(digits);
        digits.p[n / digitBits] = (Digit)1 << n % digitBits;
        JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, JSBigInt_sign(base) && n & 1, digits);
        JSBigInt_Vector_end(&power);
        return result;
    }
    JSBigInt *result = n & 1 ? base : NULL, *runningSquare = base;
    for (n >>= 1; n; n >>= 1) {
        if (!(runningSquare = JSBigInt_multiply(ctx, runningSquare, runningSquare)))
            return NULL;
        if (n & 1 && !(result = result ? JSBigInt_multiply(ctx, result, runningSquare) : runningSquare))
            return NULL;
    }
    return result;
}

static JSBigInt *JSBigInt_divisionByZero(JSGlobalObject *ctx)
{
    JS_ThrowRangeError(ctx, "BigInt division by zero");
    return NULL;
}
JSBigInt *JSBigInt_divide(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    if (!y->length)
        return JSBigInt_divisionByZero(ctx);
    bool sign = JSBigInt_sign(x) != JSBigInt_sign(y);
    JSBigIntComparisonResult comparison = JSBigInt_absoluteCompare(x, y);
    if (comparison == JSBigInt_LessThan)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (comparison == JSBigInt_Equal)
        return JSBigInt_createFromInt64(ctx, sign ? -1 : 1);
    Span a = JSBigInt_digitsOf(x), b = JSBigInt_digitsOf(y);
    if (b.n == 1 && b.p[0] == 1)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector storage;
    Span q = JSBigInt_Vector_begin(&storage, a.n + 1), r = { 0 };
    if (b.n == 1) {
        Digit remainder;
        q = JSBigInt_divideSingle(q, &remainder, a, b.p[0]);
    } else if (a.n == b.n) {
        q.p[0] = a.p[a.n - 1] == b.p[b.n - 1] ? 1 : JSBigInt_estimateQhat(a, b);
        q.p[0] -= JSBigInt_subtractProduct(JSBigInt_from(q, 1), a, b, q.p[0]);
        q.n = 1;
    } else
        JSBigInt_divideDigitsInto(&q, &r, a, b);
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, q);
    JSBigInt_Vector_end(&storage);
    return result;
}
JSBigInt *JSBigInt_remainder(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    if (!y->length)
        return JSBigInt_divisionByZero(ctx);
    JSBigIntComparisonResult comparison = JSBigInt_absoluteCompare(x, y);
    if (comparison == JSBigInt_LessThan)
        return x;
    Span a = JSBigInt_digitsOf(x), b = JSBigInt_digitsOf(y);
    if (comparison == JSBigInt_Equal || (b.n == 1 && b.p[0] == 1))
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    Vector storage;
    Span q = { 0 }, r = JSBigInt_Vector_begin(&storage, b.n);
    if (b.n == 1)
        JSBigInt_divideSingle(q, &r.p[0], a, b.p[0]);
    else if (a.n == b.n) {
        if (JSBigInt_subtractProduct(r, a, b, a.p[a.n - 1] == b.p[b.n - 1] ? 1 : JSBigInt_estimateQhat(a, b)))
            JSBigInt_inplaceAdd(r, b);
    } else
        JSBigInt_divideDigitsInto(&q, &r, a, b);
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, JSBigInt_sign(x), r);
    JSBigInt_Vector_end(&storage);
    return result;
}

typedef enum BitwiseOp { BitwiseAnd, BitwiseOr, BitwiseAndNot, BitwiseXor } BitwiseOp;
/// What is longer than the other goes into the result of `or` and `xor`, and so does what x has more in `and not`.
static Span JSBigInt_absoluteBitwiseOp(Span x, Span y, BitwiseOp op, Span z)
{
    size_t length = op == BitwiseAnd ? (x.n < y.n ? x.n : y.n) : op == BitwiseAndNot ? x.n : x.n > y.n ? x.n : y.n;
    z = JSBigInt_first(z, length);
    for (size_t i = 0; i < length; i++) {
        Digit a = i < x.n ? x.p[i] : 0, b = i < y.n ? y.p[i] : 0;
        switch (op) {
        case BitwiseAnd: z.p[i] = a & b; break;
        case BitwiseOr: z.p[i] = a | b; break;
        case BitwiseAndNot: z.p[i] = a & ~b; break;
        case BitwiseXor: z.p[i] = a ^ b; break;
        }
    }
    return z;
}
/// A negative number x is ~(|x| - 1), so the operator works on sizes that are one less, and a negative result gets that one back.
static JSBigInt *JSBigInt_bitwise(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, BitwiseOp whenBothPositive, BitwiseOp whenMixed, BitwiseOp whenBothNegative, bool mixedIsNegative, bool bothIsNegative)
{
    bool xSign = JSBigInt_sign(x), ySign = JSBigInt_sign(y), sign = xSign && ySign ? bothIsNegative : (xSign || ySign) && mixedIsNegative;
    size_t longest = (x->length > y->length ? x->length : y->length) + 1;
    Vector xStorage, yStorage, zStorage;
    Span a = JSBigInt_digitsOf(x), b = JSBigInt_digitsOf(y), z = JSBigInt_Vector_begin(&zStorage, longest);
    Span ofX = JSBigInt_Vector_begin(&xStorage, xSign ? a.n : 0), ofY = JSBigInt_Vector_begin(&yStorage, ySign ? b.n : 0);
    if (xSign)
        a = JSBigInt_absoluteSubOne(a, ofX);
    if (ySign)
        b = JSBigInt_absoluteSubOne(b, ofY);
    bool swap = whenMixed == BitwiseAndNot && xSign != ySign && (mixedIsNegative ? ySign : xSign);
    Span digits = JSBigInt_absoluteBitwiseOp(swap ? b : a, swap ? a : b, xSign && ySign ? whenBothNegative : xSign || ySign ? whenMixed : whenBothPositive, z);
    if (sign) {
        Digit carry = JSBigInt_addDigitAndPropagate(digits, 1);
        z.p[digits.n] = carry;
        digits = JSBigInt_first(z, digits.n + 1);
    }
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, digits);
    JSBigInt_Vector_end(&xStorage), JSBigInt_Vector_end(&yStorage), JSBigInt_Vector_end(&zStorage);
    return result;
}
JSBigInt *JSBigInt_bitwiseAnd(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return JSBigInt_bitwise(ctx, x, y, BitwiseAnd, BitwiseAndNot, BitwiseOr, false, true); }
JSBigInt *JSBigInt_bitwiseOr(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return JSBigInt_bitwise(ctx, x, y, BitwiseOr, BitwiseAndNot, BitwiseAnd, true, true); }
JSBigInt *JSBigInt_bitwiseXor(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return JSBigInt_bitwise(ctx, x, y, BitwiseXor, BitwiseXor, BitwiseXor, true, false); }

JSBigInt *JSBigInt_leftShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift)
{
    if (!shift || !x->length)
        return x;
    if (shift > maxLengthBits)
        return JSBigInt_tooLarge(ctx);
    Span digits = JSBigInt_digitsOf(x);
    size_t digitShift = shift / digitBits;
    unsigned bitsShift = shift % digitBits;
    bool grow = bitsShift && digits.p[digits.n - 1] >> (digitBits - bitsShift);
    size_t length = digits.n + digitShift + grow;
    if (length > maxLength)
        return JSBigInt_tooLarge(ctx);
    Vector storage;
    Span z = JSBigInt_Vector_begin(&storage, length);
    JSBigInt_zeroSpan(JSBigInt_first(z, digitShift));
    JSBigInt_leftShiftDigits(JSBigInt_from(z, digitShift), digits, bitsShift);
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, JSBigInt_sign(x), z);
    JSBigInt_Vector_end(&storage);
    return result;
}
JSBigInt *JSBigInt_rightShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift)
{
    if (!shift || !x->length)
        return x;
    bool sign = JSBigInt_sign(x);
    Span digits = JSBigInt_digitsOf(x);
    size_t digitShift = shift / digitBits;
    unsigned bitsShift = shift % digitBits;
    if (shift > maxLengthBits || digits.n <= digitShift)
        return sign ? JSBigInt_createFromInt64(ctx, -1) : JSBigInt_createZero(JS_GetRuntime(ctx));
    bool mustRoundDown = false;
    if (sign) {
        mustRoundDown = digits.p[digitShift] & (((Digit)1 << bitsShift) - 1);
        for (size_t i = 0; i < digitShift && !mustRoundDown; i++)
            mustRoundDown = digits.p[i];
    }
    Vector storage;
    Span z = JSBigInt_Vector_begin(&storage, digits.n - digitShift + 1);
    JSBigInt_zeroSpan(JSBigInt_from(z, JSBigInt_rightShift(z, JSBigInt_from(digits, digitShift), bitsShift).n));
    if (mustRoundDown)
        JSBigInt_addDigitAndPropagate(z, 1);
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, z);
    JSBigInt_Vector_end(&storage);
    return result;
}
/// toShiftAmount, with a number that is larger than every limit in place of nothing.
static uint64_t JSBigInt_toShiftAmount(const JSBigInt *x) { return !x->length ? 0 : x->length > 1 ? UINT64_MAX : x->data[0]; }
JSBigInt *JSBigInt_leftShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    return JSBigInt_sign(y) ? JSBigInt_rightShiftByAbsolute(ctx, x, JSBigInt_toShiftAmount(y)) : JSBigInt_leftShiftByAbsolute(ctx, x, JSBigInt_toShiftAmount(y));
}
JSBigInt *JSBigInt_signedRightShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    return JSBigInt_sign(y) ? JSBigInt_leftShiftByAbsolute(ctx, x, JSBigInt_toShiftAmount(y)) : JSBigInt_rightShiftByAbsolute(ctx, x, JSBigInt_toShiftAmount(y));
}

/// The lowest n bits of the size, and with `subtract` what is missing from there to 2^n.
static JSBigInt *JSBigInt_truncate(JSGlobalObject *ctx, unsigned n, const JSBigInt *x, bool subtract, bool sign)
{
    size_t needed = ((size_t)n + digitBits - 1) / digitBits;
    Vector storage;
    Span z = JSBigInt_Vector_begin(&storage, needed);
    JSBigInt_copyAndZeroExtend(z, JSBigInt_clampedSubspan(JSBigInt_digitsOf(x), 0, needed));
    if (subtract) {
        for (size_t i = 0; i < needed; i++)
            z.p[i] = ~z.p[i];
        JSBigInt_addDigitAndPropagate(z, 1);
    }
    if (n % digitBits)
        z.p[needed - 1] &= ((Digit)1 << n % digitBits) - 1;
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, z);
    JSBigInt_Vector_end(&storage);
    return result;
}
JSBigInt *JSBigInt_asIntN(JSGlobalObject *ctx, uint64_t n, JSBigInt *x)
{
    if (!x->length)
        return x;
    if (!n)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    uint64_t neededLength = n / digitBits + !!(n % digitBits);
    if (x->length < neededLength)
        return x;
    Digit topDigit = x->data[neededLength - 1], compareDigit = (Digit)1 << (n - 1) % digitBits;
    if (x->length == neededLength && topDigit < compareDigit)
        return x;
    if (!(topDigit & compareDigit))
        return JSBigInt_truncate(ctx, (unsigned)n, x, false, JSBigInt_sign(x));
    if (!JSBigInt_sign(x))
        return JSBigInt_truncate(ctx, (unsigned)n, x, true, true);
    bool isPowerOfTwo = !(topDigit & (compareDigit - 1));
    for (uint64_t i = neededLength - 1; i-- > 0 && isPowerOfTwo;)
        isPowerOfTwo = !x->data[i];
    if (!isPowerOfTwo)
        return JSBigInt_truncate(ctx, (unsigned)n, x, true, false);
    return x->length == neededLength && topDigit == compareDigit ? x : JSBigInt_truncate(ctx, (unsigned)n, x, false, true);
}
JSBigInt *JSBigInt_asUintN(JSGlobalObject *ctx, uint64_t n, JSBigInt *x)
{
    if (!x->length)
        return x;
    if (!n)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (JSBigInt_sign(x))
        return n > maxLengthBits ? JSBigInt_tooLarge(ctx) : JSBigInt_truncate(ctx, (unsigned)n, x, true, false);
    if (n >= maxLengthBits)
        return x;
    size_t neededLength = (n + digitBits - 1) / digitBits;
    if (x->length < neededLength || (x->length == neededLength && (!(n % digitBits) || !(x->data[neededLength - 1] >> n % digitBits))))
        return x;
    return JSBigInt_truncate(ctx, (unsigned)n, x, false, false);
}

JSBigIntComparisonResult JSBigInt_compare(const JSBigInt *x, const JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    if (xSign != JSBigInt_sign(y))
        return xSign ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    return xSign ? JSBigInt_absoluteCompare(y, x) : JSBigInt_absoluteCompare(x, y);
}
bool JSBigInt_equals(const JSBigInt *x, const JSBigInt *y)
{
    return x == y || (JSBigInt_sign(x) == JSBigInt_sign(y) && x->length == y->length && !memcmp(x->data, y->data, x->length * sizeof(Digit)));
}
/// The 64 highest bits of a size that is not zero, the first of them set, and whether anything below them is.
static uint64_t JSBigInt_highestBits(const JSBigInt *x, bool *more)
{
    unsigned shift = JSBigInt_clz(x->data[x->length - 1]);
    uint64_t high = x->data[x->length - 1] << shift;
    *more = false;
    if (x->length > 1) {
        Digit next = x->data[x->length - 2];
        if (shift)
            high |= next >> (digitBits - shift);
        *more = next << shift;
        for (uint32_t i = x->length - 2; i-- > 0 && !*more;)
            *more = x->data[i];
    }
    return high;
}
JSBigIntComparisonResult JSBigInt_compareToDouble(const JSBigInt *x, double y)
{
    if (isnan(y))
        return JSBigInt_Undefined;
    if (isinf(y))
        return y > 0 ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    if (!x->length)
        return y > 0 ? JSBigInt_LessThan : y < 0 ? JSBigInt_GreaterThan : JSBigInt_Equal;
    bool sign = JSBigInt_sign(x);
    JSBigIntComparisonResult larger = sign ? JSBigInt_LessThan : JSBigInt_GreaterThan, smaller = sign ? JSBigInt_GreaterThan : JSBigInt_LessThan;
    if (!y || sign != (y < 0))
        return larger;
    int exponent;
    uint64_t mantissa = (uint64_t)ldexp(frexp(fabs(y), &exponent), 64);
    int64_t bitLength = (int64_t)x->length * digitBits - JSBigInt_clz(x->data[x->length - 1]);
    if (bitLength != exponent)
        return bitLength > exponent ? larger : smaller;
    bool more;
    uint64_t high = JSBigInt_highestBits(x, &more);
    return high > mantissa || (high == mantissa && more) ? larger : high < mantissa ? smaller : JSBigInt_Equal;
}
double JSBigInt_toNumber(const JSBigInt *x)
{
    if (!x->length)
        return 0;
    int64_t bitLength = (int64_t)x->length * digitBits - JSBigInt_clz(x->data[x->length - 1]);
    if (bitLength > 1024)
        return JSBigInt_sign(x) ? -INFINITY : INFINITY;
    bool more;
    uint64_t high = JSBigInt_highestBits(x, &more), mantissa = high >> 11, rest = high & 0x7ff;
    if (rest > 0x400 || (rest == 0x400 && (more || mantissa & 1)))
        mantissa++;
    double size = ldexp((double)mantissa, (int)bitLength - 53);
    return JSBigInt_sign(x) ? -size : size;
}
uint64_t JSBigInt_toBigUInt64(const JSBigInt *x) { return !x->length ? 0 : JSBigInt_sign(x) ? -x->data[0] : x->data[0]; }

/// maxBitsPerCharTable: the bits of a letter in every base, times 32, rounded up.
static unsigned JSBigInt_maxBitsPerChar(unsigned radix)
{
    static const uint8_t table[] = { 0, 0, 32, 51, 64, 75, 83, 90, 96, 102, 107, 111, 115, 119, 122, 126, 128, 131, 134, 136, 139, 141, 143, 145, 147, 149, 151, 153, 154, 156, 158, 159, 160, 162, 163, 165, 166 };
    RELEASE_ASSERT(radix >= 2 && radix <= 36);
    return table[radix];
}
enum { bitsPerCharTableShift = 5, bitsPerCharTableMultiplier = 1 << bitsPerCharTableShift, toStringDivideAndConquerThreshold = 12 };
static const char JSBigInt_radixDigits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
static size_t JSBigInt_bitLengthOf(Span x) { return x.n * digitBits - JSBigInt_clz(x.p[x.n - 1]); }

size_t JSBigInt_maximumCharactersRequired(const JSBigInt *x, unsigned radix)
{
    if (!x->length)
        return 1;
    unsigned minBitsPerChar = JSBigInt_maxBitsPerChar(radix) - 1;
    return (JSBigInt_bitLengthOf(JSBigInt_digitsOf(x)) * bitsPerCharTableMultiplier + minBitsPerChar - 1) / minBitsPerChar + JSBigInt_sign(x);
}
typedef struct ToStringFormatter { unsigned radix; size_t chunkChars; char *out; Span divisors[20]; } ToStringFormatter;
static Span JSBigInt_consumeSpan(Span *x, size_t n)
{
    Span taken = JSBigInt_first(*x, n);
    *x = JSBigInt_from(*x, n);
    return taken;
}
static size_t JSBigInt_format(const ToStringFormatter *f, size_t depth, Span chunk, size_t position, Span scratch)
{
    chunk = JSBigInt_normalize(chunk);
    if (chunk.n < toStringDivideAndConquerThreshold) {
        Span rest = JSBigInt_first(scratch, chunk.n);
        while (chunk.n > 1) {
            Digit remainder;
            chunk = JSBigInt_normalize(JSBigInt_divideSingle(rest, &remainder, chunk, f->divisors[0].p[0]));
            for (size_t i = 0; i < f->chunkChars; i++, remainder /= f->radix)
                f->out[--position] = JSBigInt_radixDigits[remainder % f->radix];
        }
        for (Digit digit = chunk.n ? chunk.p[0] : 0; digit; digit /= f->radix)
            f->out[--position] = JSBigInt_radixDigits[digit % f->radix];
        return position;
    }
    RELEASE_ASSERT(depth);
    Span divisor = f->divisors[depth - 1];
    if (JSBigInt_compareDigits(chunk, divisor) == JSBigInt_LessThan)
        return JSBigInt_format(f, depth - 1, chunk, position, scratch);
    size_t chars = f->chunkChars << (depth - 1), trailingZeroDigits = chars * (size_t)__builtin_ctz(f->radix) / digitBits;
    Span quotient = JSBigInt_consumeSpan(&scratch, chunk.n - divisor.n + 1), remainderStorage = JSBigInt_consumeSpan(&scratch, divisor.n), remainder = JSBigInt_from(remainderStorage, trailingZeroDigits);
    JSBigInt_copyAndZeroExtend(JSBigInt_first(remainderStorage, trailingZeroDigits), JSBigInt_first(chunk, trailingZeroDigits));
    JSBigInt_divideDigitsInto(&quotient, &remainder, JSBigInt_from(chunk, trailingZeroDigits), JSBigInt_from(divisor, trailingZeroDigits));
    size_t start = position - chars;
    position = JSBigInt_format(f, depth - 1, JSBigInt_first(remainderStorage, trailingZeroDigits + remainder.n), position, scratch);
    memset(f->out + start, '0', position - start);
    return JSBigInt_format(f, depth - 1, quotient, start, scratch);
}
static size_t JSBigInt_toStringGeneric(Span digits, unsigned radix, char *out, size_t position)
{
    ToStringFormatter f = { .radix = radix, .chunkChars = digitBits * bitsPerCharTableMultiplier / JSBigInt_maxBitsPerChar(radix), .out = out };
    size_t depth = 0;
    Vector storage;
    Span scratch = JSBigInt_Vector_begin(&storage, digits.n < toStringDivideAndConquerThreshold ? digits.n + 1 : 8 * digits.n + 128), divisor = JSBigInt_consumeSpan(&scratch, 1);
    divisor.p[0] = JSBigInt_digitPow(radix, (unsigned)f.chunkChars);
    f.divisors[depth++] = divisor;
    while (digits.n >= toStringDivideAndConquerThreshold && JSBigInt_bitLengthOf(divisor) * 2 - 1 <= JSBigInt_bitLengthOf(digits)) {
        RELEASE_ASSERT(depth < sizeof f.divisors / sizeof *f.divisors);
        divisor = JSBigInt_consumeSpan(&scratch, JSBigInt_multiplyDigits(divisor, divisor, JSBigInt_first(scratch, 2 * divisor.n)).n);
        f.divisors[depth++] = divisor;
    }
    position = JSBigInt_format(&f, depth, digits, position, scratch);
    JSBigInt_Vector_end(&storage);
    return position;
}
static size_t JSBigInt_toStringBasePowerOfTwo(Span x, unsigned radix, char *out, size_t position)
{
    unsigned bitsPerChar = (unsigned)__builtin_ctz(radix), availableBits = 0;
    Digit digit = 0;
    for (size_t i = 0; i < x.n; i++) {
        Digit newDigit = x.p[i];
        out[--position] = JSBigInt_radixDigits[(digit | newDigit << availableBits) & (radix - 1)];
        unsigned consumedBits = bitsPerChar - availableBits;
        digit = newDigit >> consumedBits;
        for (availableBits = digitBits - consumedBits; i + 1 < x.n ? availableBits >= bitsPerChar : digit != 0; availableBits -= bitsPerChar, digit >>= bitsPerChar)
            out[--position] = JSBigInt_radixDigits[digit & (radix - 1)];
    }
    return position;
}
size_t JSBigInt_toString(const JSBigInt *x, unsigned radix, char *out, size_t size)
{
    RELEASE_ASSERT(size >= JSBigInt_maximumCharactersRequired(x, radix));
    if (!x->length) {
        out[size - 1] = '0';
        return size - 1;
    }
    size_t position = radix & (radix - 1) ? JSBigInt_toStringGeneric(JSBigInt_digitsOf(x), radix, out, size) : JSBigInt_toStringBasePowerOfTwo(JSBigInt_digitsOf(x), radix, out, size);
    if (JSBigInt_sign(x))
        out[--position] = '-';
    return position;
}
static unsigned JSBigInt_parseDigit(char c, unsigned radix)
{
    unsigned value = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
    RELEASE_ASSERT(value < radix);
    return value;
}
static JSBigInt *JSBigInt_parsePowerOfTwo(JSGlobalObject *ctx, const char *letters, size_t count, unsigned radix, bool sign)
{
    unsigned width = __builtin_ctz(radix);
    size_t bits = (count - 1) * width + digitBits - JSBigInt_clz(JSBigInt_parseDigit(letters[0], radix));
    if (bits > maxLengthBits)
        return JSBigInt_tooLarge(ctx);
    Vector storage;
    Span digits = JSBigInt_Vector_begin(&storage, (bits + digitBits - 1) / digitBits);
    size_t used = 0;
    unsigned shift = 0;
    TwoDigit pending = 0;
    while (count) {
        pending |= (TwoDigit)JSBigInt_parseDigit(letters[--count], radix) << shift;
        shift += width;
        if (shift >= digitBits) {
            digits.p[used++] = (Digit)pending;
            pending >>= digitBits;
            shift -= digitBits;
        }
    }
    if (pending)
        digits.p[used++] = (Digit)pending;
    RELEASE_ASSERT(used == digits.n);
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, digits);
    JSBigInt_Vector_end(&storage);
    return result;
}
static Digit JSBigInt_multiplyAdd(Span x, Digit factor, Digit summand)
{
    for (size_t i = 0; i < x.n; i++) {
        TwoDigit product = (TwoDigit)x.p[i] * factor + summand;
        x.p[i] = (Digit)product;
        summand = (Digit)(product >> digitBits);
    }
    return summand;
}
JSBigInt *JSBigInt_parseInt(JSGlobalObject *ctx, const char *letters, size_t length, unsigned radix, bool sign)
{
    size_t p = 0;
    while (p < length && letters[p] == '0')
        p++;
    size_t count = length - p;
    unsigned bitsPerChar = JSBigInt_maxBitsPerChar(radix);
    if (count > maxLengthBits || (count && (count - 1) * (bitsPerChar - 1) >= maxLengthBits * bitsPerCharTableMultiplier))
        return JSBigInt_tooLarge(ctx);
    if (!count)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (!(radix & (radix - 1)))
        return JSBigInt_parsePowerOfTwo(ctx, letters + p, count, radix, sign);
    size_t bits = (bitsPerChar * count + bitsPerCharTableMultiplier - 1) >> bitsPerCharTableShift;
    size_t capacity = bits > maxLengthBits ? maxLength : (bits + digitBits - 1) / digitBits;
    unsigned chunkLength = (digitBits - 1) * bitsPerCharTableMultiplier / bitsPerChar;
    Vector storage;
    Span digits = JSBigInt_first(JSBigInt_Vector_begin(&storage, capacity), 0);
    while (p < length) {
        Digit digit = 0, multiplier = 1;
        for (unsigned i = 0; i < chunkLength && p < length; i++, p++) {
            digit = digit * radix + JSBigInt_parseDigit(letters[p], radix);
            multiplier *= radix;
        }
        Digit carry = JSBigInt_multiplyAdd(digits, multiplier, digit);
        if (carry) {
            if (digits.n == capacity) {
                JSBigInt_Vector_end(&storage);
                return JSBigInt_tooLarge(ctx);
            }
            digits.p[digits.n++] = carry;
        }
    }
    JSBigInt *result = JSBigInt_tryCreateFromSpan(ctx, sign, digits);
    JSBigInt_Vector_end(&storage);
    return result;
}
