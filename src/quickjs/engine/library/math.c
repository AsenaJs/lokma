/* Math */

/* precondition: a and b are not NaN */
static double js_fmin(double a, double b)
{
    if (a == 0 && b == 0) {
        JSFloat64Union a1, b1;
        a1.d = a;
        b1.d = b;
        a1.u64 |= b1.u64;
        return a1.d;
    } else {
        return a < b ? a : b;
    }
}

/* precondition: a and b are not NaN */
static double js_fmax(double a, double b)
{
    if (a == 0 && b == 0) {
        JSFloat64Union a1, b1;
        a1.d = a;
        b1.d = b;
        a1.u64 &= b1.u64;
        return a1.d;
    } else {
        return a < b ? b : a;
    }
}

static JSValue js_math_min_max(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv, int magic)
{
    bool is_max = magic;
    double r, a;
    int i;
    uint32_t tag;

    if (unlikely(argc == 0)) {
        return js_float64(is_max ? -INFINITY : INFINITY);
    }

    tag = JS_VALUE_GET_TAG(argv[0]);
    if (tag == JS_TAG_INT) {
        int a1, r1 = JS_VALUE_GET_INT(argv[0]);
        for(i = 1; i < argc; i++) {
            tag = JS_VALUE_GET_TAG(argv[i]);
            if (tag != JS_TAG_INT) {
                r = r1;
                goto generic_case;
            }
            a1 = JS_VALUE_GET_INT(argv[i]);
            if (is_max)
                r1 = max_int(r1, a1);
            else
                r1 = min_int(r1, a1);

        }
        return js_int32(r1);
    } else {
        if (JS_ToFloat64(ctx, &r, argv[0]))
            return JS_EXCEPTION;
        i = 1;
    generic_case:
        while (i < argc) {
            if (JS_ToFloat64(ctx, &a, argv[i]))
                return JS_EXCEPTION;
            if (!isnan(r)) {
                if (isnan(a)) {
                    r = a;
                } else {
                    if (is_max)
                        r = js_fmax(r, a);
                    else
                        r = js_fmin(r, a);
                }
            }
            i++;
        }
        return js_number(r);
    }
}

static double js_math_sign(double a)
{
    if (isnan(a) || a == 0.0)
        return a;
    if (a < 0)
        return -1;
    else
        return 1;
}

static double js_math_round(double a)
{
    JSFloat64Union u;
    uint64_t frac_mask, one;
    unsigned int e, s;

    u.d = a;
    e = (u.u64 >> 52) & 0x7ff;
    if (e < 1023) {
        /* abs(a) < 1 */
        if (e == (1023 - 1) && u.u64 != 0xbfe0000000000000) {
            /* abs(a) > 0.5 or a = 0.5: return +/-1.0 */
            u.u64 = (u.u64 & ((uint64_t)1 << 63)) | ((uint64_t)1023 << 52);
        } else {
            /* return +/-0.0 */
            u.u64 &= (uint64_t)1 << 63;
        }
    } else if (e < (1023 + 52)) {
        s = u.u64 >> 63;
        one = (uint64_t)1 << (52 - (e - 1023));
        frac_mask = one - 1;
        u.u64 += (one >> 1) - s;
        u.u64 &= ~frac_mask; /* truncate to an integer */
    }
    /* otherwise: abs(a) >= 2^52, or NaN, +/-Infinity: no change */
    return u.d;
}

/// The sums are those of JavaScriptCore, so that the last digit is the same: two numbers go to the C library, three are
/// scaled by the largest, more are scaled as they come.
static JSValue js_math_hypot(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    double first[3] = { 0, 0, 0 }, number, most = 0, sum = 0, ratio;
    bool has_infinity = false, has_nan = false;
    int i;

    for (i = 0; i < argc; i++) {
        if (JS_ToFloat64(ctx, &number, argv[i]))
            return JS_EXCEPTION;
        number = fabs(number);
        if (i < 3)
            first[i] = number;
        if (isinf(number)) {
            has_infinity = true;
        } else if (isnan(number)) {
            has_nan = true;
        } else if (number > most) {
            ratio = most / number;
            sum = fma(sum, ratio * ratio, 1);
            most = number;
        } else if (most > 0) {
            ratio = number / most;
            sum = fma(ratio, ratio, sum);
        }
    }
    if (has_infinity)
        return js_float64(INFINITY);
    if (has_nan)
        return js_float64(NAN);
    if (most == 0)
        return js_int32(0);
    if (argc == 1)
        return js_float64(first[0]);
    if (argc == 2)
        return js_float64(hypot(first[0], first[1]));
    if (argc == 3) {
        double x = first[0] / most, y = first[1] / most, z = first[2] / most;
        return js_float64(most * sqrt(x * x + y * y + z * z));
    }
    return js_float64(sqrt(sum) * most);
}

static double js_math_f16round(double a)
{
    return fromfp16(tofp16(a));
}

static double js_math_fround(double a)
{
    return (float)a;
}

static JSValue js_math_imul(JSContext *ctx, JSValueConst this_val,
                            int argc, JSValueConst *argv)
{
    uint32_t a, b, c;
    int32_t d;

    if (JS_ToUint32(ctx, &a, argv[0]))
        return JS_EXCEPTION;
    if (JS_ToUint32(ctx, &b, argv[1]))
        return JS_EXCEPTION;
    c = a * b;
    memcpy(&d, &c, sizeof(d));
    return js_int32(d);
}

static JSValue js_math_clz32(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    uint32_t a, r;

    if (JS_ToUint32(ctx, &a, argv[0]))
        return JS_EXCEPTION;
    if (a == 0)
        r = 32;
    else
        r = clz32(a);
    return js_int32(r);
}

/* we add one extra limb to avoid having to test for overflows during the sum */
#define SUM_PRECISE_ACC_LEN 34

typedef enum {
    SUM_PRECISE_STATE_MINUS_ZERO,
    SUM_PRECISE_STATE_FINITE,
    SUM_PRECISE_STATE_INFINITY,
    SUM_PRECISE_STATE_MINUS_INFINITY, /* must be after SUM_PRECISE_STATE_INFINITY */
    SUM_PRECISE_STATE_NAN, /* must be after SUM_PRECISE_STATE_MINUS_INFINITY */
} SumPreciseStateEnum;

typedef struct {
    uint64_t acc[SUM_PRECISE_ACC_LEN];
    int n_limbs; /* acc is not necessarily normalized */
    SumPreciseStateEnum state;
} SumPreciseState;

static void sum_precise_init(SumPreciseState *s)
{
    s->state = SUM_PRECISE_STATE_MINUS_ZERO;
    s->acc[0] = 0;
    s->n_limbs = 1;
}

#define ADDC64(res, carry_out, op1, op2, carry_in)      \
do {                                                    \
    uint64_t __v, __a, __k, __k1;                       \
    __v = (op1);                                        \
    __a = __v + (op2);                                  \
    __k1 = __a < __v;                                   \
    __k = (carry_in);                                   \
    __a = __a + __k;                                    \
    carry_out = (__a < __k) | __k1;                     \
    res = __a;                                          \
} while (0)

static void sum_precise_add(SumPreciseState *s, double d)
{
    uint64_t a, m, a0, carry, acc_sign, a_sign;
    int sgn, e, p, n, i;
    unsigned shift;

    a = float64_as_uint64(d);
    sgn = a >> 63;
    e = (a >> 52) & ((1 << 11) - 1);
    m = a & (((uint64_t)1 << 52) - 1);
    if (unlikely(e == 2047)) {
        if (m == 0) {
            /* +/- infinity */
            if (s->state == SUM_PRECISE_STATE_NAN ||
                (s->state == SUM_PRECISE_STATE_MINUS_INFINITY && !sgn) ||
                (s->state == SUM_PRECISE_STATE_INFINITY && sgn)) {
                s->state = SUM_PRECISE_STATE_NAN;
            } else {
                s->state = SUM_PRECISE_STATE_INFINITY + sgn;
            }
        } else {
            /* NaN */
            s->state = SUM_PRECISE_STATE_NAN;
        }
    } else if (e == 0) {
        if (likely(m == 0)) {
            /* zero */
            if (s->state == SUM_PRECISE_STATE_MINUS_ZERO && !sgn)
                s->state = SUM_PRECISE_STATE_FINITE;
        } else {
            /* subnormal */
            p = 0;
            shift = 0;
            goto add;
        }
    } else {
        m |= (uint64_t)1 << 52;
        shift = e - 1;
        p = shift / 64;
        /* 'p' is the position of a0 in acc */
        shift %= 64;
    add:
        if (s->state >= SUM_PRECISE_STATE_INFINITY)
            return;
        s->state = SUM_PRECISE_STATE_FINITE;
        n = s->n_limbs;

        acc_sign = (int64_t)s->acc[n - 1] >> 63;

        /* sign extend acc */
        for(i = n; i <= p; i++)
            s->acc[i] = acc_sign;

        carry = sgn;
        a_sign = -sgn;
        a0 = m << shift;
        ADDC64(s->acc[p], carry, s->acc[p], a0 ^ a_sign, carry);
        if (shift >= 12) {
            p++;
            if (p >= n)
                s->acc[p] = acc_sign;
            a0 = m >> (64 - shift);
            ADDC64(s->acc[p], carry, s->acc[p], a0 ^ a_sign, carry);
        }
        p++;
        if (p >= n) {
            n = p;
        } else {
            /* carry */
            for(i = p; i < n; i++) {
                /* if 'a' positive: stop condition: carry = 0.
                   if 'a' negative: stop condition: carry = 1. */
                if (carry == sgn)
                    goto done;
                ADDC64(s->acc[i], carry, s->acc[i], a_sign, carry);
            }
        }

        /* extend the accumulator if needed */
        a0 = carry + acc_sign + a_sign;
        /* -1 <= a0 <= 1 (if both acc and a are negative, carry is set) */
        if (a0 != ((int64_t)s->acc[n - 1] >> 63)) {
            s->acc[n++] = a0;
        }
    done:
        s->n_limbs = n;
    }
}

static double sum_precise_get_result(SumPreciseState *s)
{
    int n, shift, e, p, is_neg, i;
    uint64_t m, addend, carry;

    if (s->state != SUM_PRECISE_STATE_FINITE) {
        switch(s->state) {
        default:
        case SUM_PRECISE_STATE_MINUS_ZERO:
            return -0.0;
        case SUM_PRECISE_STATE_INFINITY:
            return INFINITY;
        case SUM_PRECISE_STATE_MINUS_INFINITY:
            return -INFINITY;
        case SUM_PRECISE_STATE_NAN:
            return NAN;
        }
    }

    /* extract the sign and absolute value */
    n = s->n_limbs;
    is_neg = s->acc[n - 1] >> 63;
    if (is_neg) {
        /* acc = -acc */
        carry = 1;
        for(i = 0; i < n; i++) {
            ADDC64(s->acc[i], carry, ~s->acc[i], 0, carry);
        }
    }
    /* normalize */
    while (n > 0 && s->acc[n - 1] == 0)
        n--;
    /* zero result. The spec tells it is always positive in the finite case */
    if (n == 0)
        return 0.0;
    /* subnormal case */
    if (n == 1 && s->acc[0] < ((uint64_t)1 << 52))
        return uint64_as_float64(((uint64_t)is_neg << 63) | s->acc[0]);
    /* normal case */
    e = n * 64;
    p = n - 1;
    m = s->acc[p];
    shift = clz64(m);
    e = e - shift - 52;
    if (shift != 0) {
        m <<= shift;
        if (p > 0) {
            int shift1;
            uint64_t nz;
            p--;
            shift1 = 64 - shift;
            nz = s->acc[p] & (((uint64_t)1 << shift1) - 1);
            m = m | (s->acc[p] >> shift1) | (nz != 0);
        }
    }
    if ((m & ((1 << 10) - 1)) == 0) {
        /* see if the LSB part is non zero for the final rounding  */
        while (p > 0) {
            p--;
            if (s->acc[p] != 0) {
                m |= 1;
                break;
            }
        }
    }
    /* rounding to nearest with ties to even */
    addend = (1 << 10) - 1 + ((m >> 11) & 1);
    m = (m + addend) >> 11;
    /* handle overflow in the rounding */
    if (m == 0)
        e++;
    if (unlikely(e >= 2047)) {
        /* infinity */
        return uint64_as_float64(((uint64_t)is_neg << 63) | ((uint64_t)2047 << 52));
    } else {
        m &= (((uint64_t)1 << 52) - 1);
        return uint64_as_float64(((uint64_t)is_neg << 63) | ((uint64_t)e << 52) | m);
    }
}

static JSValue js_math_sumPrecise(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSValue iter, next, item, ret;
    uint32_t tag;
    int done;
    double d;
    SumPreciseState s_s, *s = &s_s;

    iter = JS_GetIterator(ctx, argv[0], /*is_async*/false);
    if (JS_IsException(iter))
        return JS_EXCEPTION;
    ret = JS_EXCEPTION;
    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next))
        goto fail;
    sum_precise_init(s);
    for (;;) {
        item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
        if (JS_IsException(item))
            goto fail;
        if (done)
            break;
        tag = JS_VALUE_GET_TAG(item);
        if (JS_TAG_IS_FLOAT64(tag)) {
            d = JS_VALUE_GET_FLOAT64(item);
        } else if (tag == JS_TAG_INT) {
            d = JS_VALUE_GET_INT(item);
        } else {
            JS_FreeValue(ctx, item);
            JS_ThrowTypeError(ctx, "Math.sumPrecise was passed a non-number");
            JS_IteratorClose(ctx, iter, /*is_exception_pending*/true);
            goto fail;
        }
        sum_precise_add(s, d);
    }
    ret = js_float64(sum_precise_get_result(s));
fail:
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return ret;
}

#ifndef LOKMA_CORE
/* xorshift* random number generator by Marsaglia */
static uint64_t xorshift64star(uint64_t *pstate)
{
    uint64_t x;
    x = *pstate;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *pstate = x;
    return x * 0x2545F4914F6CDD1D;
}

#endif
static JSValue js_math_random(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
#ifndef LOKMA_CORE
    JSFloat64Union u;
    uint64_t v;

    v = xorshift64star(&ctx->random_state);
    /* 1.0 <= u.d < 2 */
    u.u64 = ((uint64_t)0x3ff << 52) | (v >> 12);
    return js_float64(u.d - 1.0);
#else
    return js_float64(js_random_number(ctx));
#endif
}

/* use local wrappers for math functions to
   - avoid initializing data with dynamic library entry points.
   - avoid some overhead if the call can be inlined at compile or link time.
 */
static double js_math_fabs(double d) { return fabs(d); }
static double js_math_floor(double d) { return floor(d); }
static double js_math_ceil(double d) { return ceil(d); }
static double js_math_sqrt(double d) { return sqrt(d); }
static double js_math_acos(double d) { return acos(d); }
static double js_math_asin(double d) { return asin(d); }
static double js_math_atan(double d) { return atan(d); }
static double js_math_atan2(double a, double b) { return atan2(a, b); }
static double js_math_cos(double d) { return cos(d); }
static double js_math_exp(double d) { return exp(d); }
static double js_math_log(double d) { return log(d); }
static double js_math_sin(double d) { return sin(d); }
static double js_math_tan(double d) { return tan(d); }
static double js_math_trunc(double d) { return trunc(d); }
static double js_math_cosh(double d) { return cosh(d); }
static double js_math_sinh(double d) { return sinh(d); }
static double js_math_tanh(double d) { return tanh(d); }
static double js_math_acosh(double d) { return acosh(d); }
static double js_math_asinh(double d) { return asinh(d); }
static double js_math_atanh(double d) { return atanh(d); }
static double js_math_expm1(double d) { return expm1(d); }
static double js_math_log1p(double d) { return log1p(d); }
static double js_math_log2(double d) { return log2(d); }
static double js_math_log10(double d) { return log10(d); }
static double js_math_cbrt(double d) { return cbrt(d); }

static const JSCFunctionListEntry js_math_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_min], 2, js_math_min_max, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_max], 2, js_math_min_max, 1 ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_abs], 1, f_f, js_math_fabs ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_floor], 1, f_f, js_math_floor ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_ceil], 1, f_f, js_math_ceil ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_round], 1, f_f, js_math_round ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_sqrt], 1, f_f, js_math_sqrt ),

    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_acos], 1, f_f, js_math_acos ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_asin], 1, f_f, js_math_asin ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_atan], 1, f_f, js_math_atan ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_atan2], 2, f_f_f, js_math_atan2 ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_cos], 1, f_f, js_math_cos ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_exp], 1, f_f, js_math_exp ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_log], 1, f_f, js_math_log ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_pow], 2, f_f_f, js_math_pow ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_sin], 1, f_f, js_math_sin ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_tan], 1, f_f, js_math_tan ),
    /* ES6 */
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_trunc], 1, f_f, js_math_trunc ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_sign], 1, f_f, js_math_sign ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_cosh], 1, f_f, js_math_cosh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_sinh], 1, f_f, js_math_sinh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_tanh], 1, f_f, js_math_tanh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_acosh], 1, f_f, js_math_acosh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_asinh], 1, f_f, js_math_asinh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_atanh], 1, f_f, js_math_atanh ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_expm1], 1, f_f, js_math_expm1 ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_log1p], 1, f_f, js_math_log1p ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_log2], 1, f_f, js_math_log2 ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_log10], 1, f_f, js_math_log10 ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_cbrt], 1, f_f, js_math_cbrt ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_hypot], 2, js_math_hypot ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_random], 0, js_math_random ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_f16round], 1, f_f, js_math_f16round ),
    JS_CFUNC_SPECIAL_DEF(&builtin[JS_ATOM_fround], 1, f_f, js_math_fround ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_imul], 2, js_math_imul ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_clz32], 1, js_math_clz32 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_sumPrecise], 1, js_math_sumPrecise ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Math", JS_PROP_CONFIGURABLE ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_E], 2.718281828459045, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_LN10], 2.302585092994046, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_LN2], 0.6931471805599453, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_LOG2E], 1.4426950408889634, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_LOG10E], 0.4342944819032518, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_PI], 3.141592653589793, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_SQRT1_2], 0.7071067811865476, 0 ),
    JS_PROP_DOUBLE_DEF(&builtin[JS_ATOM_SQRT2], 1.4142135623730951, 0 ),
};

static const JSCFunctionListEntry js_math_obj[] = {
    JS_OBJECT_DEF(&builtin[JS_ATOM_Math], js_math_funcs, countof(js_math_funcs), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE ),
};

/* Date */

// Returns the current time in nanoseconds since the Unix epoch.
static int64_t js_realtime_ns(JSRuntime *rt)
{
    if (rt->realtime_clock)
        return rt->realtime_clock(rt->clock_opaque);
#ifdef QJS_DISABLE_OS_CLOCK
    return 0;
#else
    return js__gettimeofday_us() * 1000;
#endif
}

// Returns the current time in nanoseconds. Only the difference between
// two readings has meaning.
static int64_t js_monotonic_ns(JSRuntime *rt)
{
    if (rt->monotonic_clock)
        return rt->monotonic_clock(rt->clock_opaque);
#ifdef QJS_DISABLE_OS_CLOCK
    return 0;
#else
    return js__hrtime_ns();
#endif
}

#ifndef QJS_DISABLE_OS_CLOCK
static bool (*js_zone_offset_source)(int64_t time, int *offset);

/* OS dependent. d = argv[0] is in ms from 1970. Return the difference
   between UTC time and local time 'd' in minutes */
static int os_timezone_offset(int64_t time) {
    int given;
    bool (*source)(int64_t, int *) = __atomic_load_n(&js_zone_offset_source, __ATOMIC_RELAXED);
    if (source && source(time, &given))
        return given;
#if defined(_WIN32)
    DWORD r;
    TIME_ZONE_INFORMATION t;
    r = GetTimeZoneInformation(&t);
    if (r == TIME_ZONE_ID_INVALID)
        return 0;
    if (r == TIME_ZONE_ID_DAYLIGHT)
         return (int)(t.Bias + t.DaylightBias) * 60;
    return (int)t.Bias * 60;
#else
    time_t ti;
    struct tm tm;

    time /= 1000; /* convert to seconds */
    if (sizeof(time_t) == 4) {
        /* on 32-bit systems, we need to clamp the time value to the
           range of `time_t`. This is better than truncating values to
           32 bits and hopefully provides the same result as 64-bit
           implementation of localtime_r.
         */
        if ((time_t)-1 < 0) {
            if (time < INT32_MIN) {
                time = INT32_MIN;
            } else if (time > INT32_MAX) {
                time = INT32_MAX;
            }
        } else {
            if (time < 0) {
                time = 0;
            } else if (time > UINT32_MAX) {
                time = UINT32_MAX;
            }
        }
    }
    ti = time;
    localtime_r(&ti, &tm);
#ifdef NO_TM_GMTOFF
    struct tm gmt;
    gmtime_r(&ti, &gmt);

    /* disable DST adjustment on the local tm struct */
    tm.tm_isdst = 0;

    return (int)difftime(mktime(&gmt), mktime(&tm));
#else
    return -tm.tm_gmtoff;
#endif /* NO_TM_GMTOFF */
#endif
}
#endif // QJS_DISABLE_OS_CLOCK

// Returns the difference in seconds between UTC and local time at |time|,
// in milliseconds since the Unix epoch.
static int getTimezoneOffset(JSRuntime *rt, int64_t time)
{
    int offset;

    if (rt->timezone_offset) {
        offset = rt->timezone_offset(rt->clock_opaque, time);
        // keep a misbehaving callback from pushing dates out of range
        if (offset < -24 * 60)
            offset = -24 * 60;
        if (offset > 24 * 60)
            offset = 24 * 60;
        return offset * 60;
    }
#ifdef QJS_DISABLE_OS_CLOCK
    return 0;
#else
    return os_timezone_offset(time);
#endif
}

