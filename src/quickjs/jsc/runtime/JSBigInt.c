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

static inline Span span(const Digit *p, size_t n) { return (Span){ (Digit *)p, n }; }
static inline Span digitsOf(const JSBigInt *x) { return span(x->data, x->length); }
static inline Span first(Span x, size_t n)
{
    RELEASE_ASSERT(n <= x.n);
    return span(x.p, n);
}
static inline Span from(Span x, size_t offset)
{
    RELEASE_ASSERT(offset <= x.n);
    return span(x.p + offset, x.n - offset);
}
static inline Span clampedSubspan(Span x, size_t offset, size_t length)
{
    offset = offset < x.n ? offset : x.n;
    return span(x.p + offset, length < x.n - offset ? length : x.n - offset);
}
static inline Span normalize(Span x)
{
    while (x.n && !x.p[x.n - 1])
        x.n--;
    return x;
}
static inline void zeroSpan(Span x)
{
    if (x.n)
        memset(x.p, 0, x.n * sizeof(Digit));
}
static inline void copyAndZeroExtend(Span destination, Span source)
{
    RELEASE_ASSERT(source.n <= destination.n);
    if (source.n)
        memmove(destination.p, source.p, source.n * sizeof(Digit));
    zeroSpan(from(destination, source.n));
}

/// Vector<Digit, 32>: scratch memory that lies on the stack while it is small.
typedef struct Vector { Span span; Digit inlineBuffer[32]; } Vector;
static inline Span Vector_begin(Vector *v, size_t n)
{
    v->span = span(v->inlineBuffer, n);
    if (unlikely(n > 32)) {
        v->span.p = malloc(n * sizeof(Digit));
        RELEASE_ASSERT(v->span.p);
    }
    return v->span;
}
static inline void Vector_end(Vector *v)
{
    if (unlikely(v->span.p != v->inlineBuffer))
        free(v->span.p);
}

static inline unsigned clz(Digit x) { return x ? (unsigned)__builtin_clzll(x) : digitBits; }
static inline unsigned bitWidth(size_t x) { return x ? digitBits - (unsigned)__builtin_clzll(x) : 0; }
static inline Digit digitAdd(Digit a, Digit b, Digit *carry)
{
    Digit result;
    *carry += __builtin_add_overflow(a, b, &result);
    return result;
}
static inline Digit digitAdd3(Digit a, Digit b, Digit c, Digit *carry)
{
    TwoDigit result = (TwoDigit)a + b + c;
    *carry = (Digit)(result >> digitBits);
    return (Digit)result;
}
static inline Digit digitSub(Digit a, Digit b, Digit *borrow)
{
    Digit result;
    *borrow += __builtin_sub_overflow(a, b, &result);
    return result;
}
static inline Digit digitSub2(Digit a, Digit b, Digit borrowIn, Digit *borrowOut)
{
    *borrowOut = 0;
    return digitSub(digitSub(a, b, borrowOut), borrowIn, borrowOut);
}
/// `high` is smaller than the divisor, so the quotient is one digit.
static inline Digit digitDiv(Digit high, Digit low, Digit divisor, Digit *remainder)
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
static Digit digitPow(Digit base, unsigned exponent)
{
    Digit result = 1;
    for (; exponent; exponent >>= 1, base *= base)
        if (exponent & 1)
            result *= base;
    return result;
}
static inline bool productGreaterThan(Digit factor1, Digit factor2, Digit high, Digit low) { return (TwoDigit)factor1 * factor2 > ((TwoDigit)high << digitBits | low); }

static JSBigIntComparisonResult compareDigits(Span x, Span y)
{
    x = normalize(x), y = normalize(y);
    if (x.n != y.n)
        return x.n < y.n ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    for (size_t i = x.n; i-- > 0;)
        if (x.p[i] != y.p[i])
            return x.p[i] < y.p[i] ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    return JSBigInt_Equal;
}

static Digit addAndReturnCarry(Span z, Span x, Span y)
{
    RELEASE_ASSERT(z.n >= y.n && x.n >= y.n);
    Digit carry = 0;
    for (size_t i = 0; i < y.n; i++)
        z.p[i] = digitAdd3(x.p[i], y.p[i], carry, &carry);
    return carry;
}
static Digit subtractAndReturnBorrow(Span z, Span x, Span y)
{
    RELEASE_ASSERT(z.n >= y.n && x.n >= y.n);
    Digit borrow = 0;
    for (size_t i = 0; i < y.n; i++) {
        Digit borrowOut;
        z.p[i] = digitSub2(x.p[i], y.p[i], borrow, &borrowOut);
        borrow = borrowOut;
    }
    return borrow;
}
static Digit inplaceAdd(Span z, Span x) { return addAndReturnCarry(z, z, x); }
static Digit inplaceSub(Span z, Span x) { return subtractAndReturnBorrow(z, z, x); }
static Digit addDigitAndPropagate(Span x, Digit carry)
{
    for (size_t i = 0; i < x.n && carry; i++) {
        Digit newCarry = 0;
        x.p[i] = digitAdd(x.p[i], carry, &newCarry);
        carry = newCarry;
    }
    return carry;
}
static Digit subtractDigitAndPropagate(Span x, Digit borrow)
{
    for (size_t i = 0; i < x.n && borrow; i++) {
        Digit newBorrow = 0;
        x.p[i] = digitSub(x.p[i], borrow, &newBorrow);
        borrow = newBorrow;
    }
    return borrow;
}
static Digit inplaceAddAndPropagate(Span z, Span x)
{
    x = normalize(x);
    return addDigitAndPropagate(from(z, x.n), inplaceAdd(z, x));
}
static Digit inplaceSubAndPropagate(Span z, Span x)
{
    x = normalize(x);
    return subtractDigitAndPropagate(from(z, x.n), inplaceSub(z, x));
}
/// Z := X + Y with X at least as long as Y. Z has one digit more than X.
static Span addSchoolbook(Span x, Span y, Span z)
{
    RELEASE_ASSERT(x.n >= y.n && z.n > x.n);
    Digit carry = addAndReturnCarry(z, x, y);
    for (size_t i = y.n; i < x.n; i++) {
        Digit newCarry = 0;
        z.p[i] = digitAdd(x.p[i], carry, &newCarry);
        carry = newCarry;
    }
    z.p[x.n] = carry;
    return first(z, x.n + 1);
}
/// Z := X - Y with X at least as large as Y.
static Span subSchoolbook(Span x, Span y, Span z)
{
    RELEASE_ASSERT(x.n >= y.n && z.n >= x.n);
    Digit borrow = subtractAndReturnBorrow(z, x, y);
    for (size_t i = y.n; i < x.n; i++) {
        Digit newBorrow = 0;
        z.p[i] = digitSub(x.p[i], borrow, &newBorrow);
        borrow = newBorrow;
    }
    ASSERT(!borrow);
    return first(z, x.n);
}
static Span absoluteAddOne(Span x, Span z)
{
    copyAndZeroExtend(first(z, x.n + 1), x);
    addDigitAndPropagate(first(z, x.n + 1), 1);
    return first(z, x.n + 1);
}
static Span absoluteSubOne(Span x, Span z)
{
    copyAndZeroExtend(first(z, x.n), x);
    subtractDigitAndPropagate(first(z, x.n), 1);
    return first(z, x.n);
}
static Span leftShift(Span z, Span x, unsigned shift)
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
        return first(z, i + 1);
    }
    ASSERT(!carry);
    return first(z, i);
}
static Span rightShift(Span z, Span x, unsigned shift)
{
    x = normalize(x);
    RELEASE_ASSERT(z.n >= x.n);
    for (size_t i = 0; i < x.n; i++)
        z.p[i] = x.p[i] >> shift | (shift && i + 1 < x.n ? x.p[i + 1] << (digitBits - shift) : 0);
    return first(z, x.n);
}

static Span multiplySingle(Span x, Digit multiplier, Span z)
{
    RELEASE_ASSERT(z.n > x.n);
    Digit carry = 0;
    for (size_t i = 0; i < x.n; i++) {
        TwoDigit product = (TwoDigit)x.p[i] * multiplier + carry;
        z.p[i] = (Digit)product;
        carry = (Digit)(product >> digitBits);
    }
    z.p[x.n] = carry;
    return first(z, x.n + 1);
}
/// DigitColumnAccumulator: the sum of one column in three digits.
typedef struct Accumulator { TwoDigit low; Digit high; } Accumulator;
static inline __attribute__((always_inline)) void mac(Accumulator *a, Digit x, Digit y) { a->high += __builtin_add_overflow(a->low, (TwoDigit)x * y, &a->low); }
static inline __attribute__((always_inline)) void macTwice(Accumulator *a, Digit x, Digit y) { mac(a, x, y), mac(a, x, y); }
static inline __attribute__((always_inline)) Digit storeAndShift(Accumulator *a)
{
    Digit result = (Digit)a->low;
    a->low = a->low >> digitBits | (TwoDigit)a->high << digitBits;
    a->high = 0;
    return result;
}
static inline __attribute__((always_inline)) Span multiplyCombaFixed(const Digit *x, const Digit *y, Digit *z, size_t n)
{
    Accumulator a = { 0, 0 };
    for (size_t k = 0; k < 2 * n - 1; k++) {
        for (size_t i = k < n ? 0 : k - n + 1; i <= k && i < n; i++)
            mac(&a, x[i], y[k - i]);
        z[k] = storeAndShift(&a);
    }
    z[2 * n - 1] = (Digit)a.low;
    return span(z, 2 * n);
}
static inline __attribute__((always_inline)) Span squareCombaFixed(const Digit *x, Digit *z, size_t n)
{
    Accumulator a = { 0, 0 };
    for (size_t k = 0; k < 2 * n - 1; k++) {
        for (size_t i = k < n ? 0 : k - n + 1; 2 * i < k; i++)
            macTwice(&a, x[i], x[k - i]);
        if (!(k & 1))
            mac(&a, x[k / 2], x[k / 2]);
        z[k] = storeAndShift(&a);
    }
    z[2 * n - 1] = (Digit)a.low;
    return span(z, 2 * n);
}
/// Product scanning. JavaScriptCore has two forms of it, multiplySchoolbook and multiplyComba; what divides them there is which compiler makes the better loop.
static Span multiplyComba(Span x, Span y, Span z)
{
    RELEASE_ASSERT(y.n && x.n >= y.n && z.n >= x.n + y.n);
    Accumulator a = { 0, 0 };
    size_t last = x.n + y.n - 1;
    for (size_t k = 0; k < last; k++) {
        size_t begin = k < y.n ? 0 : k - y.n + 1, end = k < x.n ? k : x.n - 1;
        for (size_t i = begin; i <= end; i++)
            mac(&a, x.p[i], y.p[k - i]);
        z.p[k] = storeAndShift(&a);
    }
    z.p[last] = (Digit)a.low;
    return first(z, last + 1);
}

enum { karatsubaThreshold = 44 };
static Span multiplyDigits(Span x, Span y, Span z);

static size_t karatsubaRoundUpLength(size_t length)
{
    if (length <= 36)
        return (length + 1) & ~(size_t)1;
    unsigned shift = bitWidth(length) - 5;
    if (length >> shift >= 0x18)
        shift++;
    size_t additive = ((size_t)1 << shift) - 1;
    if (shift >= 2 && (length & additive) < (size_t)1 << (shift - 2))
        return length;
    return (length + additive) >> shift << shift;
}
static size_t karatsubaLength(size_t n)
{
    unsigned i = 0;
    for (n = karatsubaRoundUpLength(n); n > karatsubaThreshold; n >>= 1)
        i++;
    return n << i;
}
static void karatsubaAbsoluteDifference(Span result, Span x, Span y, bool *negative)
{
    x = normalize(x), y = normalize(y);
    if (compareDigits(x, y) == JSBigInt_LessThan) {
        *negative = !*negative;
        Span other = x;
        x = y, y = other;
    }
    zeroSpan(from(result, subSchoolbook(x, y, result).n));
}
static void multiplyZeroPadded(Span x, Span y, Span z) { zeroSpan(from(z, multiplyDigits(x, y, z).n)); }
static void karatsubaMain(Span z, Span x, Span y, Span scratch, size_t n)
{
    if (n < karatsubaThreshold) {
        multiplyZeroPadded(x, y, clampedSubspan(z, 0, 2 * n));
        return;
    }
    scratch = first(scratch, 4 * n);
    ASSERT(!(n & 1));
    size_t n2 = n >> 1;
    Span x0 = clampedSubspan(x, 0, n2), x1 = clampedSubspan(x, n2, n2), y0 = clampedSubspan(y, 0, n2), y1 = clampedSubspan(y, n2, n2);
    Span rest = from(scratch, 2 * n), p0 = first(scratch, n), p2 = clampedSubspan(scratch, n, n);
    karatsubaMain(p0, x0, y0, rest, n2);
    copyAndZeroExtend(first(z, n), p0);
    karatsubaMain(p2, x1, y1, rest, n2);
    Span z2 = clampedSubspan(z, n, n);
    ASSERT(normalize(p2).n <= z2.n);
    copyAndZeroExtend(z2, first(p2, z2.n));
    Digit overflow = inplaceAddAndPropagate(from(z, n2), p0);
    overflow += inplaceAddAndPropagate(from(z, n2), p2);
    Span xDifference = first(scratch, n2), yDifference = clampedSubspan(scratch, n2, n2), p1 = clampedSubspan(scratch, n, n);
    bool negative = false;
    karatsubaAbsoluteDifference(xDifference, x1, x0, &negative);
    karatsubaAbsoluteDifference(yDifference, y0, y1, &negative);
    karatsubaMain(p1, xDifference, yDifference, rest, n2);
    if (negative)
        overflow -= inplaceSubAndPropagate(from(z, n2), p1);
    else
        overflow += inplaceAddAndPropagate(from(z, n2), p1);
    ASSERT(!overflow);
    (void)overflow;
}
static void karatsubaStart(Span z, Span x, Span y, Span scratch, size_t k);
static void karatsubaChunk(Span z, Span x, Span y, Span scratch)
{
    x = normalize(x), y = normalize(y);
    if (x.n < y.n) {
        Span other = x;
        x = y, y = other;
    }
    if (y.n < karatsubaThreshold)
        multiplyZeroPadded(x, y, z);
    else
        karatsubaStart(z, x, y, scratch, karatsubaLength(y.n));
}
static void karatsubaStart(Span z, Span x, Span y, Span scratch, size_t k)
{
    RELEASE_ASSERT(y.n <= z.n && x.n <= z.n - y.n);
    karatsubaMain(z, x, y, scratch, k);
    if (z.n > 2 * k)
        zeroSpan(from(z, 2 * k));
    if (k >= x.n)
        return;
    Vector chunkProduct;
    Span product = Vector_begin(&chunkProduct, 2 * k), x0 = first(x, k), y0 = clampedSubspan(y, 0, k), y1 = clampedSubspan(y, k, y.n);
    Digit overflow = 0;
    if (y1.n) {
        karatsubaChunk(product, x0, y1, scratch);
        overflow += inplaceAddAndPropagate(from(z, k), product);
    }
    for (size_t i = k; i < x.n; i += k) {
        Span xi = clampedSubspan(x, i, k);
        karatsubaChunk(product, xi, y0, scratch);
        overflow += inplaceAddAndPropagate(from(z, i), product);
        if (y1.n) {
            karatsubaChunk(product, xi, y1, scratch);
            overflow += inplaceAddAndPropagate(from(z, i + k), product);
        }
    }
    ASSERT(!overflow);
    (void)overflow;
    Vector_end(&chunkProduct);
}
static Span multiplyKaratsuba(Span x, Span y, Span z)
{
    size_t k = karatsubaLength(y.n);
    Vector scratch;
    z = first(z, x.n + y.n);
    karatsubaStart(z, x, y, Vector_begin(&scratch, 4 * k), k);
    Vector_end(&scratch);
    return z;
}
static Span multiplyDigitsInto(Span x, Span y, Span z)
{
    RELEASE_ASSERT(y.n && x.n >= y.n && z.n >= x.n + y.n);
    if (x.n == y.n) {
        bool isSquare = x.p == y.p;
        switch (y.n) {
        case 1: return isSquare ? squareCombaFixed(x.p, z.p, 1) : multiplyCombaFixed(x.p, y.p, z.p, 1);
        case 2: return isSquare ? squareCombaFixed(x.p, z.p, 2) : multiplyCombaFixed(x.p, y.p, z.p, 2);
        case 4: return isSquare ? squareCombaFixed(x.p, z.p, 4) : multiplyCombaFixed(x.p, y.p, z.p, 4);
        case 8: return isSquare ? squareCombaFixed(x.p, z.p, 8) : multiplyCombaFixed(x.p, y.p, z.p, 8);
        case 16: return isSquare ? squareCombaFixed(x.p, z.p, 16) : multiplyCombaFixed(x.p, y.p, z.p, 16);
        }
    }
    if (y.n == 1)
        return multiplySingle(x, y.p[0], z);
    if (y.n >= karatsubaThreshold)
        return multiplyKaratsuba(x, y, z);
    return multiplyComba(x, y, z);
}
static Span multiplyDigits(Span x, Span y, Span z)
{
    x = normalize(x), y = normalize(y);
    if (!x.n || !y.n)
        return first(z, 0);
    return normalize(x.n >= y.n ? multiplyDigitsInto(x, y, z) : multiplyDigitsInto(y, x, z));
}

/// Q may be empty: then only the remainder is wanted. It may be A.
static Span divideSingle(Span q, Digit *remainder, Span a, Digit b)
{
    RELEASE_ASSERT(b && a.n);
    Digit rest = 0;
    for (size_t i = a.n; i-- > 0;) {
        Digit digit = digitDiv(rest, a.p[i], b, &rest);
        if (q.n)
            q.p[i] = digit;
    }
    *remainder = rest;
    return q.n ? first(q, a.n) : q;
}
/// DigitDiv: Moeller's and Granlund's division by a normalized divisor with its inverse.
static inline Digit divideByInverse(Digit high, Digit low, Digit divisor, Digit inverse, Digit *remainder)
{
    Digit q = high + (Digit)((TwoDigit)high * inverse >> digitBits);
    TwoDigit rest = ((TwoDigit)high << digitBits | low) - (TwoDigit)q * divisor;
    while (rest >= divisor)
        q++, rest -= divisor;
    *remainder = (Digit)rest;
    return q;
}
/// Knuth, volume 2, 4.3.1, algorithm D. Q or R may be empty. Neither comes back trimmed.
static void divideSchoolbook(Span *q, Span *r, Span a, Span b)
{
    RELEASE_ASSERT(b.n >= 2 && a.n >= b.n && b.n <= maxLength);
    RELEASE_ASSERT(!q->n || q->n >= a.n - b.n);
    RELEASE_ASSERT(!r->n || r->n >= b.n);
    const size_t n = b.n, m = a.n - n;
    unsigned shift = clz(b.p[n - 1]);
    Vector divisorStorage, dividendStorage, productStorage;
    Span divisor = Vector_begin(&divisorStorage, n), u = Vector_begin(&dividendStorage, a.n + 1), qhatv = Vector_begin(&productStorage, n + 1);
    leftShift(divisor, b, shift);
    zeroSpan(from(u, leftShift(u, a, shift).n));
    if (q->n)
        *q = first(*q, m + 1 < q->n ? m + 1 : q->n);
    Digit vn1 = divisor.p[n - 1], vn2 = divisor.p[n - 2], inverse = (Digit)(~(TwoDigit)0 / vn1);
    for (size_t j = m + 1; j-- > 0;) {
        Span window = span(u.p + j, n + 1);
        Digit qhat = ~(Digit)0, ujn = window.p[n];
        if (ujn != vn1) {
            Digit rhat;
            qhat = divideByInverse(ujn, window.p[n - 1], vn1, inverse, &rhat);
            while (productGreaterThan(qhat, vn2, rhat, window.p[n - 2])) {
                qhat--;
                if (__builtin_add_overflow(rhat, vn1, &rhat))
                    break;
            }
        }
        if (qhat && inplaceSub(window, multiplySingle(divisor, qhat, qhatv))) {
            window.p[n] += inplaceAdd(window, divisor);
            qhat--;
        }
        if (j < q->n)
            q->p[j] = qhat;
        else
            ASSERT(!q->n || !qhat);
    }
    if (r->n)
        *r = rightShift(*r, u, shift);
    Vector_end(&divisorStorage), Vector_end(&dividendStorage), Vector_end(&productStorage);
}

enum { burnikelZieglerThreshold = 16, minBurnikelZieglerDivisorSize = 24, minBurnikelZieglerQuotientSize = 48 };
static bool greaterThanOrEqual(Span a, Span b) { return compareDigits(a, b) != JSBigInt_LessThan; }
static void burnikelZieglerBasecase(Span q, Span r, Span a, Span b)
{
    a = normalize(a);
    JSBigIntComparisonResult comparison = compareDigits(a, b);
    if (comparison != JSBigInt_GreaterThan) {
        zeroSpan(q);
        if (comparison == JSBigInt_Equal)
            zeroSpan(r), q.p[0] = 1;
        else
            copyAndZeroExtend(r, a);
        return;
    }
    Span quotient = q, remainder = r;
    divideSchoolbook(&quotient, &remainder, a, b);
    zeroSpan(from(q, quotient.n)), zeroSpan(from(r, remainder.n));
}
static void burnikelZieglerD2n1n(Span q, Span r, Span a, Span b, Span scratch);
static void burnikelZieglerD3n2n(Span q, Span r, Span a1a2, Span a3, Span b, Span scratch)
{
    RELEASE_ASSERT(!(b.n & 1));
    size_t n = b.n / 2;
    RELEASE_ASSERT(a1a2.n == 2 * n && a3.n == n && q.n == n && r.n == 2 * n && scratch.n >= 2 * n);
    Span a1 = from(a1a2, n), a2 = first(a1a2, n), b1 = from(b, n), b2 = first(b, n), r1 = from(r, n);
    Digit r1High = 0;
    if (compareDigits(a1, b1) == JSBigInt_LessThan)
        burnikelZieglerD2n1n(q, r1, a1a2, b1, scratch);
    else {
        memset(q.p, 0xff, n * sizeof(Digit));
        zeroSpan(from(r1, subSchoolbook(a1, b1, r1).n));
        r1High = r1.p[0];
        r1High += addAndReturnCarry(r1, a2, b1);
    }
    Span d = first(scratch, 2 * n);
    multiplyZeroPadded(q, b2, d);
    copyAndZeroExtend(first(r, n), a3);
    while (!r1High && !greaterThanOrEqual(r, d)) {
        r1High += inplaceAdd(r, b);
        subtractDigitAndPropagate(q, 1);
    }
    Digit borrow = inplaceSub(r, d);
    ASSERT(borrow == r1High);
    (void)borrow;
}
static void burnikelZieglerD2n1n(Span q, Span r, Span a, Span b, Span scratch)
{
    size_t n = b.n;
    RELEASE_ASSERT(a.n == 2 * n && q.n == n && r.n == n);
    if (n & 1 || n < burnikelZieglerThreshold) {
        burnikelZieglerBasecase(q, r, a, b);
        return;
    }
    RELEASE_ASSERT(scratch.n >= 2 * n);
    Span r1 = first(scratch, n), rest = from(scratch, n);
    burnikelZieglerD3n2n(from(q, n / 2), r1, from(a, n), clampedSubspan(a, n / 2, n / 2), b, rest);
    burnikelZieglerD3n2n(first(q, n / 2), r, r1, first(a, n / 2), b, rest);
}
static void divideBurnikelZiegler(Span *q, Span *r, Span a, Span b)
{
    size_t quotientLength = a.n - b.n + 1, s = b.n;
    size_t m = (size_t)1 << bitWidth(s / burnikelZieglerThreshold), n = (s + m - 1) / m * m;
    unsigned sigma = clz(b.p[s - 1]);
    size_t digitShift = n - s, extraDigit = clz(a.p[a.n - 1]) < sigma + 1, aLength = a.n + digitShift + extraDigit;
    Vector storage;
    Span temp = Vector_begin(&storage, n * 7 + aLength);
    Span bShifted = first(temp, n), z = clampedSubspan(temp, n, 2 * n), ri = clampedSubspan(temp, 3 * n, n), qi = clampedSubspan(temp, 4 * n, n), scratch = clampedSubspan(temp, 5 * n, 2 * n);
    Span aShifted = clampedSubspan(temp, 7 * n, aLength);
    zeroSpan(first(bShifted, digitShift));
    leftShift(from(bShifted, digitShift), b, sigma);
    zeroSpan(first(aShifted, digitShift));
    zeroSpan(from(aShifted, digitShift + leftShift(from(aShifted, digitShift), a, sigma).n));
    size_t t = (aLength + n - 1) / n > 2 ? (aLength + n - 1) / n : 2;
    copyAndZeroExtend(z, clampedSubspan(aShifted, n * (t - 2), 2 * n));
    burnikelZieglerD2n1n(qi, ri, z, bShifted, scratch);
    if (q->n)
        copyAndZeroExtend(from(*q, n * (t - 2)), normalize(qi));
    for (size_t i = t - 2; i-- > 0;) {
        copyAndZeroExtend(from(z, n), ri);
        copyAndZeroExtend(first(z, n), clampedSubspan(aShifted, n * i, n));
        burnikelZieglerD2n1n(q->n ? clampedSubspan(*q, i * n, n) : qi, ri, z, bShifted, scratch);
    }
    if (r->n) {
        zeroSpan(from(*r, rightShift(*r, from(ri, digitShift), sigma).n));
        *r = first(*r, s);
    }
    if (q->n)
        *q = first(*q, quotientLength);
    Vector_end(&storage);
}
static void divideDigitsInto(Span *q, Span *r, Span a, Span b)
{
    RELEASE_ASSERT(!q->n || q->n > a.n - b.n);
    if (b.n >= minBurnikelZieglerDivisorSize && a.n - b.n + 1 >= minBurnikelZieglerQuotientSize)
        divideBurnikelZiegler(q, r, a, b);
    else
        divideSchoolbook(q, r, a, b);
}
/// The top digit of a is larger than that of b, and both have as many: the quotient fits into a digit, and this is it or one more.
static Digit estimateQhat(Span a, Span b)
{
    const size_t n = a.n;
    unsigned shift = clz(b.p[n - 1]), back = digitBits - shift;
    Digit vn1 = b.p[n - 1], vn2 = b.p[n - 2], un = 0, un1 = a.p[n - 1], un2 = a.p[n - 2], rhat;
    if (shift) {
        vn1 = b.p[n - 1] << shift | b.p[n - 2] >> back;
        vn2 = b.p[n - 2] << shift | (n >= 3 ? b.p[n - 3] >> back : 0);
        un = a.p[n - 1] >> back;
        un1 = a.p[n - 1] << shift | a.p[n - 2] >> back;
        un2 = a.p[n - 2] << shift | (n >= 3 ? a.p[n - 3] >> back : 0);
    }
    Digit qhat = digitDiv(un, un1, vn1, &rhat);
    while (productGreaterThan(qhat, vn2, rhat, un2)) {
        qhat--;
        if (__builtin_add_overflow(rhat, vn1, &rhat))
            break;
    }
    return qhat;
}
/// r := a - qhat * b. True if that is negative.
static bool subtractProduct(Span r, Span a, Span b, Digit qhat)
{
    Digit mulCarry = 0, subBorrow = 0;
    for (size_t i = 0; i < a.n; i++) {
        TwoDigit product = (TwoDigit)qhat * b.p[i] + mulCarry;
        Digit borrowOut;
        r.p[i] = digitSub2(a.p[i], (Digit)product, subBorrow, &borrowOut);
        mulCarry = (Digit)(product >> digitBits), subBorrow = borrowOut;
    }
    return mulCarry || subBorrow;
}

static const CellAttributes attributes = { DoesNotNeedDestruction, HeapCell_JSCell };
static JSBigInt *tooLarge(JSGlobalObject *ctx)
{
    JS_ThrowRangeError(ctx, "BigInt is too large to allocate");
    return NULL;
}
static JSBigInt *birth(JSGlobalObject *ctx, size_t length)
{
    VM *vm = JS_GetRuntime(ctx);
    JSBigInt *x = Heap_allocate(vm, sizeof(JSBigInt) + length * sizeof(Digit), attributes, AllocationFailureMode_ReturnNull);
    if (unlikely(!x)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    x->cell = VM_bigInts(vm)->head;
    x->length = (uint32_t)length;
    x->hash = 0;
    return x;
}
static JSBigInt *tryCreateFrom(JSGlobalObject *ctx, bool sign, Span digits)
{
    digits = normalize(digits);
    if (!digits.n)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (unlikely(digits.n > maxLength))
        return tooLarge(ctx);
    JSBigInt *x = birth(ctx, digits.n);
    if (likely(x)) {
        memcpy(x->data, digits.p, digits.n * sizeof(Digit));
        JSBigInt_setSign(x, sign);
    }
    return JSCell_finishCreation(JS_GetRuntime(ctx), x);
}
JSBigInt *JSBigInt_tryCreateFrom(JSGlobalObject *ctx, bool sign, const Digit *digits, size_t length) { return tryCreateFrom(ctx, sign, span(digits, length)); }
JSBigInt *JSBigInt_createZero(VM *vm) { return VM_bigInts(vm)->zero; }
JSBigInt *JSBigInt_createWithLength(JSGlobalObject *ctx, uint32_t length) { return length > maxLength ? tooLarge(ctx) : birth(ctx, length); }
JSBigInt *JSBigInt_createFromUInt64(JSGlobalObject *ctx, uint64_t value) { return tryCreateFrom(ctx, false, span(&value, 1)); }
JSBigInt *JSBigInt_createFromInt64(JSGlobalObject *ctx, int64_t value)
{
    Digit size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    return tryCreateFrom(ctx, value < 0, span(&size, 1));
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
    return tryCreateFrom(ctx, value < 0, span(digits, exponent / digitBits + 1));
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
    JSBigInt *zero = Heap_allocate(vm, sizeof(JSBigInt), attributes, AllocationFailureMode_Assert);
    zero->cell = b->head;
    zero->length = zero->hash = 0;
    b->zero = zero;
}
void VMBigInts_visit(VM *vm, SlotVisitor *v)
{
    if (VM_bigInts(vm)->structure)
        SlotVisitor_appendCell(v, (JSCell *)VM_bigInts(vm)->structure);
    if (VM_bigInts(vm)->zero)
        SlotVisitor_appendCell(v, &VM_bigInts(vm)->zero->cell);
}

static inline JSBigIntComparisonResult absoluteCompare(const JSBigInt *x, const JSBigInt *y) { return compareDigits(digitsOf(x), digitsOf(y)); }
static JSBigInt *absoluteAdd(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, bool sign)
{
    if (x->length < y->length) {
        JSBigInt *other = x;
        x = y, y = other;
    }
    if (!y->length)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector z;
    JSBigInt *result = tryCreateFrom(ctx, sign, addSchoolbook(digitsOf(x), digitsOf(y), Vector_begin(&z, x->length + 1)));
    Vector_end(&z);
    return result;
}
static JSBigInt *absoluteSub(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, bool sign)
{
    JSBigIntComparisonResult comparison = absoluteCompare(x, y);
    if (comparison == JSBigInt_Equal)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (comparison == JSBigInt_LessThan) {
        JSBigInt *other = x;
        x = y, y = other, sign = !sign;
    }
    if (!y->length)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector z;
    JSBigInt *result = tryCreateFrom(ctx, sign, subSchoolbook(digitsOf(x), digitsOf(y), Vector_begin(&z, x->length)));
    Vector_end(&z);
    return result;
}
JSBigInt *JSBigInt_add(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    return xSign == JSBigInt_sign(y) ? absoluteAdd(ctx, x, y, xSign) : absoluteSub(ctx, x, y, xSign);
}
JSBigInt *JSBigInt_sub(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    return xSign != JSBigInt_sign(y) ? absoluteAdd(ctx, x, y, xSign) : absoluteSub(ctx, x, y, xSign);
}
JSBigInt *JSBigInt_unaryMinus(JSGlobalObject *ctx, JSBigInt *x) { return x->length ? tryCreateFrom(ctx, !JSBigInt_sign(x), digitsOf(x)) : x; }

static JSBigInt *withOneMore(JSGlobalObject *ctx, Span x, bool sign)
{
    Vector z;
    JSBigInt *result = tryCreateFrom(ctx, sign, absoluteAddOne(x, Vector_begin(&z, x.n + 1)));
    Vector_end(&z);
    return result;
}
static JSBigInt *withOneLess(JSGlobalObject *ctx, Span x, bool sign)
{
    Vector z;
    JSBigInt *result = tryCreateFrom(ctx, sign, absoluteSubOne(x, Vector_begin(&z, x.n)));
    Vector_end(&z);
    return result;
}
JSBigInt *JSBigInt_inc(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) ? withOneLess(ctx, digitsOf(x), true) : withOneMore(ctx, digitsOf(x), false); }
JSBigInt *JSBigInt_dec(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) || !x->length ? withOneMore(ctx, digitsOf(x), true) : withOneLess(ctx, digitsOf(x), false); }
JSBigInt *JSBigInt_bitwiseNot(JSGlobalObject *ctx, JSBigInt *x) { return JSBigInt_sign(x) ? withOneLess(ctx, digitsOf(x), false) : withOneMore(ctx, digitsOf(x), true); }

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
        return tooLarge(ctx);
    JSBigInt *result = birth(ctx, length);
    if (unlikely(!result))
        return NULL;
    Span digits = normalize(multiplyDigitsInto(digitsOf(x), digitsOf(y), span(result->data, length)));
    ensureStillAlive(x);
    ensureStillAlive(y);
    result->length = (uint32_t)digits.n;
    JSBigInt_setSign(result, sign);
    JSCell_finishCreation(JS_GetRuntime(ctx), result);
    return unlikely(digits.n > maxLength) ? tooLarge(ctx) : result;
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
        Span digits = Vector_begin(&power, n / digitBits + 1);
        zeroSpan(digits);
        digits.p[n / digitBits] = (Digit)1 << n % digitBits;
        JSBigInt *result = tryCreateFrom(ctx, JSBigInt_sign(base) && n & 1, digits);
        Vector_end(&power);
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

static JSBigInt *divisionByZero(JSGlobalObject *ctx)
{
    JS_ThrowRangeError(ctx, "BigInt division by zero");
    return NULL;
}
JSBigInt *JSBigInt_divide(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    if (!y->length)
        return divisionByZero(ctx);
    bool sign = JSBigInt_sign(x) != JSBigInt_sign(y);
    JSBigIntComparisonResult comparison = absoluteCompare(x, y);
    if (comparison == JSBigInt_LessThan)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (comparison == JSBigInt_Equal)
        return JSBigInt_createFromInt64(ctx, sign ? -1 : 1);
    Span a = digitsOf(x), b = digitsOf(y);
    if (b.n == 1 && b.p[0] == 1)
        return sign == JSBigInt_sign(x) ? x : JSBigInt_unaryMinus(ctx, x);
    Vector storage;
    Span q = Vector_begin(&storage, a.n + 1), r = { 0 };
    if (b.n == 1) {
        Digit remainder;
        q = divideSingle(q, &remainder, a, b.p[0]);
    } else if (a.n == b.n) {
        q.p[0] = a.p[a.n - 1] == b.p[b.n - 1] ? 1 : estimateQhat(a, b);
        q.p[0] -= subtractProduct(from(q, 1), a, b, q.p[0]);
        q.n = 1;
    } else
        divideDigitsInto(&q, &r, a, b);
    JSBigInt *result = tryCreateFrom(ctx, sign, q);
    Vector_end(&storage);
    return result;
}
JSBigInt *JSBigInt_remainder(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    if (!y->length)
        return divisionByZero(ctx);
    JSBigIntComparisonResult comparison = absoluteCompare(x, y);
    if (comparison == JSBigInt_LessThan)
        return x;
    Span a = digitsOf(x), b = digitsOf(y);
    if (comparison == JSBigInt_Equal || (b.n == 1 && b.p[0] == 1))
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    Vector storage;
    Span q = { 0 }, r = Vector_begin(&storage, b.n);
    if (b.n == 1)
        divideSingle(q, &r.p[0], a, b.p[0]);
    else if (a.n == b.n) {
        if (subtractProduct(r, a, b, a.p[a.n - 1] == b.p[b.n - 1] ? 1 : estimateQhat(a, b)))
            inplaceAdd(r, b);
    } else
        divideDigitsInto(&q, &r, a, b);
    JSBigInt *result = tryCreateFrom(ctx, JSBigInt_sign(x), r);
    Vector_end(&storage);
    return result;
}

typedef enum BitwiseOp { BitwiseAnd, BitwiseOr, BitwiseAndNot, BitwiseXor } BitwiseOp;
/// What is longer than the other goes into the result of `or` and `xor`, and so does what x has more in `and not`.
static Span absoluteBitwiseOp(Span x, Span y, BitwiseOp op, Span z)
{
    size_t length = op == BitwiseAnd ? (x.n < y.n ? x.n : y.n) : op == BitwiseAndNot ? x.n : x.n > y.n ? x.n : y.n;
    z = first(z, length);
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
static JSBigInt *bitwise(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y, BitwiseOp whenBothPositive, BitwiseOp whenMixed, BitwiseOp whenBothNegative, bool mixedIsNegative, bool bothIsNegative)
{
    bool xSign = JSBigInt_sign(x), ySign = JSBigInt_sign(y), sign = xSign && ySign ? bothIsNegative : (xSign || ySign) && mixedIsNegative;
    size_t longest = (x->length > y->length ? x->length : y->length) + 1;
    Vector xStorage, yStorage, zStorage;
    Span a = digitsOf(x), b = digitsOf(y), z = Vector_begin(&zStorage, longest);
    Span ofX = Vector_begin(&xStorage, xSign ? a.n : 0), ofY = Vector_begin(&yStorage, ySign ? b.n : 0);
    if (xSign)
        a = absoluteSubOne(a, ofX);
    if (ySign)
        b = absoluteSubOne(b, ofY);
    bool swap = whenMixed == BitwiseAndNot && xSign != ySign && (mixedIsNegative ? ySign : xSign);
    Span digits = absoluteBitwiseOp(swap ? b : a, swap ? a : b, xSign && ySign ? whenBothNegative : xSign || ySign ? whenMixed : whenBothPositive, z);
    if (sign) {
        Digit carry = addDigitAndPropagate(digits, 1);
        z.p[digits.n] = carry;
        digits = first(z, digits.n + 1);
    }
    JSBigInt *result = tryCreateFrom(ctx, sign, digits);
    Vector_end(&xStorage), Vector_end(&yStorage), Vector_end(&zStorage);
    return result;
}
JSBigInt *JSBigInt_bitwiseAnd(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return bitwise(ctx, x, y, BitwiseAnd, BitwiseAndNot, BitwiseOr, false, true); }
JSBigInt *JSBigInt_bitwiseOr(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return bitwise(ctx, x, y, BitwiseOr, BitwiseAndNot, BitwiseAnd, true, true); }
JSBigInt *JSBigInt_bitwiseXor(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y) { return bitwise(ctx, x, y, BitwiseXor, BitwiseXor, BitwiseXor, true, false); }

JSBigInt *JSBigInt_leftShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift)
{
    if (!shift || !x->length)
        return x;
    if (shift > maxLengthBits)
        return tooLarge(ctx);
    Span digits = digitsOf(x);
    size_t digitShift = shift / digitBits;
    unsigned bitsShift = shift % digitBits;
    bool grow = bitsShift && digits.p[digits.n - 1] >> (digitBits - bitsShift);
    size_t length = digits.n + digitShift + grow;
    if (length > maxLength)
        return tooLarge(ctx);
    Vector storage;
    Span z = Vector_begin(&storage, length);
    zeroSpan(first(z, digitShift));
    leftShift(from(z, digitShift), digits, bitsShift);
    JSBigInt *result = tryCreateFrom(ctx, JSBigInt_sign(x), z);
    Vector_end(&storage);
    return result;
}
JSBigInt *JSBigInt_rightShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift)
{
    if (!shift || !x->length)
        return x;
    bool sign = JSBigInt_sign(x);
    Span digits = digitsOf(x);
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
    Span z = Vector_begin(&storage, digits.n - digitShift + 1);
    zeroSpan(from(z, rightShift(z, from(digits, digitShift), bitsShift).n));
    if (mustRoundDown)
        addDigitAndPropagate(z, 1);
    JSBigInt *result = tryCreateFrom(ctx, sign, z);
    Vector_end(&storage);
    return result;
}
/// toShiftAmount, with a number that is larger than every limit in place of nothing.
static uint64_t toShiftAmount(const JSBigInt *x) { return !x->length ? 0 : x->length > 1 ? UINT64_MAX : x->data[0]; }
JSBigInt *JSBigInt_leftShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    return JSBigInt_sign(y) ? JSBigInt_rightShiftByAbsolute(ctx, x, toShiftAmount(y)) : JSBigInt_leftShiftByAbsolute(ctx, x, toShiftAmount(y));
}
JSBigInt *JSBigInt_signedRightShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y)
{
    return JSBigInt_sign(y) ? JSBigInt_leftShiftByAbsolute(ctx, x, toShiftAmount(y)) : JSBigInt_rightShiftByAbsolute(ctx, x, toShiftAmount(y));
}

/// The lowest n bits of the size, and with `subtract` what is missing from there to 2^n.
static JSBigInt *truncate(JSGlobalObject *ctx, unsigned n, const JSBigInt *x, bool subtract, bool sign)
{
    size_t needed = ((size_t)n + digitBits - 1) / digitBits;
    Vector storage;
    Span z = Vector_begin(&storage, needed);
    copyAndZeroExtend(z, clampedSubspan(digitsOf(x), 0, needed));
    if (subtract) {
        for (size_t i = 0; i < needed; i++)
            z.p[i] = ~z.p[i];
        addDigitAndPropagate(z, 1);
    }
    if (n % digitBits)
        z.p[needed - 1] &= ((Digit)1 << n % digitBits) - 1;
    JSBigInt *result = tryCreateFrom(ctx, sign, z);
    Vector_end(&storage);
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
        return truncate(ctx, (unsigned)n, x, false, JSBigInt_sign(x));
    if (!JSBigInt_sign(x))
        return truncate(ctx, (unsigned)n, x, true, true);
    bool isPowerOfTwo = !(topDigit & (compareDigit - 1));
    for (uint64_t i = neededLength - 1; i-- > 0 && isPowerOfTwo;)
        isPowerOfTwo = !x->data[i];
    if (!isPowerOfTwo)
        return truncate(ctx, (unsigned)n, x, true, false);
    return x->length == neededLength && topDigit == compareDigit ? x : truncate(ctx, (unsigned)n, x, false, true);
}
JSBigInt *JSBigInt_asUintN(JSGlobalObject *ctx, uint64_t n, JSBigInt *x)
{
    if (!x->length)
        return x;
    if (!n)
        return JSBigInt_createZero(JS_GetRuntime(ctx));
    if (JSBigInt_sign(x))
        return n > maxLengthBits ? tooLarge(ctx) : truncate(ctx, (unsigned)n, x, true, false);
    if (n >= maxLengthBits)
        return x;
    size_t neededLength = (n + digitBits - 1) / digitBits;
    if (x->length < neededLength || (x->length == neededLength && (!(n % digitBits) || !(x->data[neededLength - 1] >> n % digitBits))))
        return x;
    return truncate(ctx, (unsigned)n, x, false, false);
}

JSBigIntComparisonResult JSBigInt_compare(const JSBigInt *x, const JSBigInt *y)
{
    bool xSign = JSBigInt_sign(x);
    if (xSign != JSBigInt_sign(y))
        return xSign ? JSBigInt_LessThan : JSBigInt_GreaterThan;
    return xSign ? absoluteCompare(y, x) : absoluteCompare(x, y);
}
bool JSBigInt_equals(const JSBigInt *x, const JSBigInt *y)
{
    return x == y || (JSBigInt_sign(x) == JSBigInt_sign(y) && x->length == y->length && !memcmp(x->data, y->data, x->length * sizeof(Digit)));
}
/// The 64 highest bits of a size that is not zero, the first of them set, and whether anything below them is.
static uint64_t highestBits(const JSBigInt *x, bool *more)
{
    unsigned shift = clz(x->data[x->length - 1]);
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
    int64_t bitLength = (int64_t)x->length * digitBits - clz(x->data[x->length - 1]);
    if (bitLength != exponent)
        return bitLength > exponent ? larger : smaller;
    bool more;
    uint64_t high = highestBits(x, &more);
    return high > mantissa || (high == mantissa && more) ? larger : high < mantissa ? smaller : JSBigInt_Equal;
}
double JSBigInt_toNumber(const JSBigInt *x)
{
    if (!x->length)
        return 0;
    int64_t bitLength = (int64_t)x->length * digitBits - clz(x->data[x->length - 1]);
    if (bitLength > 1024)
        return JSBigInt_sign(x) ? -INFINITY : INFINITY;
    bool more;
    uint64_t high = highestBits(x, &more), mantissa = high >> 11, rest = high & 0x7ff;
    if (rest > 0x400 || (rest == 0x400 && (more || mantissa & 1)))
        mantissa++;
    double size = ldexp((double)mantissa, (int)bitLength - 53);
    return JSBigInt_sign(x) ? -size : size;
}
uint64_t JSBigInt_toBigUInt64(const JSBigInt *x) { return !x->length ? 0 : JSBigInt_sign(x) ? -x->data[0] : x->data[0]; }

/// maxBitsPerCharTable: the bits of a letter in every base, times 32, rounded up.
static unsigned maxBitsPerChar(unsigned radix)
{
    static const uint8_t table[] = { 0, 0, 32, 51, 64, 75, 83, 90, 96, 102, 107, 111, 115, 119, 122, 126, 128, 131, 134, 136, 139, 141, 143, 145, 147, 149, 151, 153, 154, 156, 158, 159, 160, 162, 163, 165, 166 };
    RELEASE_ASSERT(radix >= 2 && radix <= 36);
    return table[radix];
}
enum { bitsPerCharTableShift = 5, bitsPerCharTableMultiplier = 1 << bitsPerCharTableShift, toStringDivideAndConquerThreshold = 12 };
static const char radixDigits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
static size_t bitLengthOf(Span x) { return x.n * digitBits - clz(x.p[x.n - 1]); }

size_t JSBigInt_maximumCharactersRequired(const JSBigInt *x, unsigned radix)
{
    if (!x->length)
        return 1;
    unsigned minBitsPerChar = maxBitsPerChar(radix) - 1;
    return (bitLengthOf(digitsOf(x)) * bitsPerCharTableMultiplier + minBitsPerChar - 1) / minBitsPerChar + JSBigInt_sign(x);
}
typedef struct ToStringFormatter { unsigned radix; size_t chunkChars; char *out; Span divisors[20]; } ToStringFormatter;
static Span consumeSpan(Span *x, size_t n)
{
    Span taken = first(*x, n);
    *x = from(*x, n);
    return taken;
}
static size_t format(const ToStringFormatter *f, size_t depth, Span chunk, size_t position, Span scratch)
{
    chunk = normalize(chunk);
    if (chunk.n < toStringDivideAndConquerThreshold) {
        Span rest = first(scratch, chunk.n);
        while (chunk.n > 1) {
            Digit remainder;
            chunk = normalize(divideSingle(rest, &remainder, chunk, f->divisors[0].p[0]));
            for (size_t i = 0; i < f->chunkChars; i++, remainder /= f->radix)
                f->out[--position] = radixDigits[remainder % f->radix];
        }
        for (Digit digit = chunk.n ? chunk.p[0] : 0; digit; digit /= f->radix)
            f->out[--position] = radixDigits[digit % f->radix];
        return position;
    }
    RELEASE_ASSERT(depth);
    Span divisor = f->divisors[depth - 1];
    if (compareDigits(chunk, divisor) == JSBigInt_LessThan)
        return format(f, depth - 1, chunk, position, scratch);
    size_t chars = f->chunkChars << (depth - 1), trailingZeroDigits = chars * (size_t)__builtin_ctz(f->radix) / digitBits;
    Span quotient = consumeSpan(&scratch, chunk.n - divisor.n + 1), remainderStorage = consumeSpan(&scratch, divisor.n), remainder = from(remainderStorage, trailingZeroDigits);
    copyAndZeroExtend(first(remainderStorage, trailingZeroDigits), first(chunk, trailingZeroDigits));
    divideDigitsInto(&quotient, &remainder, from(chunk, trailingZeroDigits), from(divisor, trailingZeroDigits));
    size_t start = position - chars;
    position = format(f, depth - 1, first(remainderStorage, trailingZeroDigits + remainder.n), position, scratch);
    memset(f->out + start, '0', position - start);
    return format(f, depth - 1, quotient, start, scratch);
}
static size_t toStringGeneric(Span digits, unsigned radix, char *out, size_t position)
{
    ToStringFormatter f = { .radix = radix, .chunkChars = digitBits * bitsPerCharTableMultiplier / maxBitsPerChar(radix), .out = out };
    size_t depth = 0;
    Vector storage;
    Span scratch = Vector_begin(&storage, digits.n < toStringDivideAndConquerThreshold ? digits.n + 1 : 8 * digits.n + 128), divisor = consumeSpan(&scratch, 1);
    divisor.p[0] = digitPow(radix, (unsigned)f.chunkChars);
    f.divisors[depth++] = divisor;
    while (digits.n >= toStringDivideAndConquerThreshold && bitLengthOf(divisor) * 2 - 1 <= bitLengthOf(digits)) {
        RELEASE_ASSERT(depth < sizeof f.divisors / sizeof *f.divisors);
        divisor = consumeSpan(&scratch, multiplyDigits(divisor, divisor, first(scratch, 2 * divisor.n)).n);
        f.divisors[depth++] = divisor;
    }
    position = format(&f, depth, digits, position, scratch);
    Vector_end(&storage);
    return position;
}
static size_t toStringBasePowerOfTwo(Span x, unsigned radix, char *out, size_t position)
{
    unsigned bitsPerChar = (unsigned)__builtin_ctz(radix), availableBits = 0;
    Digit digit = 0;
    for (size_t i = 0; i < x.n; i++) {
        Digit newDigit = x.p[i];
        out[--position] = radixDigits[(digit | newDigit << availableBits) & (radix - 1)];
        unsigned consumedBits = bitsPerChar - availableBits;
        digit = newDigit >> consumedBits;
        for (availableBits = digitBits - consumedBits; i + 1 < x.n ? availableBits >= bitsPerChar : digit != 0; availableBits -= bitsPerChar, digit >>= bitsPerChar)
            out[--position] = radixDigits[digit & (radix - 1)];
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
    size_t position = radix & (radix - 1) ? toStringGeneric(digitsOf(x), radix, out, size) : toStringBasePowerOfTwo(digitsOf(x), radix, out, size);
    if (JSBigInt_sign(x))
        out[--position] = '-';
    return position;
}
static void multiplyAdd(Span x, Digit factor, Digit summand)
{
    for (size_t i = 0; i < x.n; i++) {
        TwoDigit product = (TwoDigit)x.p[i] * factor + summand;
        x.p[i] = (Digit)product;
        summand = (Digit)(product >> digitBits);
    }
    RELEASE_ASSERT(!summand);
}
JSBigInt *JSBigInt_parseInt(JSGlobalObject *ctx, const char *letters, size_t length, unsigned radix, bool sign)
{
    size_t p = 0;
    while (p < length && letters[p] == '0')
        p++;
    size_t bits = length - p > INT32_MAX ? SIZE_MAX : (maxBitsPerChar(radix) * (length - p) + bitsPerCharTableMultiplier - 1) >> bitsPerCharTableShift;
    if (bits > maxLengthBits)
        return tooLarge(ctx);
    unsigned lengthLimitForInt32 = radix == 2 ? 30 : radix == 8 ? 10 : radix == 10 ? 9 : radix == 16 ? 7 : 1;
    Vector storage;
    Span digits = Vector_begin(&storage, (bits + digitBits - 1) / digitBits);
    zeroSpan(digits);
    while (p < length) {
        Digit digit = 0, multiplier = 1;
        for (unsigned i = 0; i < lengthLimitForInt32 && p < length; i++, p++) {
            char c = letters[p];
            unsigned value = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
            RELEASE_ASSERT(value < radix);
            digit = digit * radix + value;
            multiplier *= radix;
        }
        multiplyAdd(digits, multiplier, digit);
    }
    JSBigInt *result = tryCreateFrom(ctx, sign, digits);
    Vector_end(&storage);
    return result;
}
