/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The test engine generator (tools/jsc/build.py) inserts this adapter before engine/operators/bigint.c. The shared operators and library use the cells from jsc/runtime/JSBigInt.c.
///
/// What a function promises is what today's promises, with two differences. A `JSBigInt *` is borrowed: the stack holds it, js_bigint_drop() has nothing to do, and JS_CompactBigInt() protects it
/// for whoever gets the value. And there is no short form: JS_TAG_SHORT_BIG_INT never comes out of a value, __JS_NewShortBigInt() makes a cell. A JSBigIntBuf is a number on the stack with a head
/// that has no Structure: it never gets out, because an operation that gives an operand back gives a copy of such a one.
#include "JSBigInt.h"

_Static_assert(sizeof(JSBigIntBuf) >= sizeof(JSBigInt) + sizeof(Digit) && _Alignof(JSBigIntBuf) >= _Alignof(JSBigInt), "a digit fits into a JSBigIntBuf");
_Static_assert(JS_BIGINT_MAX_SIZE * JS_LIMB_BITS == JSBigInt_maxLengthBits, "both cores have the same largest BigInt");

static JSBigInt *js_bigint_owned(JSContext *ctx, JSBigInt *r)
{
    return likely(!r || r->cell.structureID) ? r : JSBigInt_tryCreateFrom(ctx, JSBigInt_sign(r), r->data, r->length);
}
static JSBigInt *js_bigint_set_si64(JSBigIntBuf *buf, int64_t a)
{
    JSBigInt *r = (JSBigInt *)buf;
    r->cell = (JSCell){ .type = HeapBigIntType };
    r->length = a != 0;
    r->hash = 0;
    r->data[0] = a < 0 ? -(uint64_t)a : (uint64_t)a;
    JSBigInt_setSign(r, a < 0);
    return r;
}
static JSBigInt *js_bigint_set_si(JSBigIntBuf *buf, js_slimb_t a) { return js_bigint_set_si64(buf, a); }
static JSBigInt *js_bigint_set_short(JSBigIntBuf *buf, JSValueConst val) { return js_bigint_set_si64(buf, JS_VALUE_GET_SHORT_BIG_INT(val)); }
static JSBigInt *js_bigint_new_si64(JSContext *ctx, int64_t a) { return JSBigInt_createFromInt64(ctx, a); }
static JSBigInt *js_bigint_new_si(JSContext *ctx, js_slimb_t a) { return JSBigInt_createFromInt64(ctx, a); }
static JSBigInt *js_bigint_new_di(JSContext *ctx, js_sdlimb_t a) { return JSBigInt_createFromInt64(ctx, a); }
static JSBigInt *js_bigint_new_ui64(JSContext *ctx, uint64_t a) { return JSBigInt_createFromUInt64(ctx, a); }

/// Protected for the caller. NULL is an exception that was thrown.
static JSValue JS_CompactBigInt(JSContext *ctx, JSBigInt *p)
{
    if (unlikely(!p))
        return JS_EXCEPTION;
    Heap_protectCell(ctx->rt, &p->cell);
    return JSValue_fromCell(p);
}
static JSValue __JS_NewShortBigInt(JSContext *ctx, int32_t d) { return JS_CompactBigInt(ctx, JSBigInt_createFromInt64(ctx, d)); }
JSValue JS_NewBigInt64(JSContext *ctx, int64_t v) { return JS_CompactBigInt(ctx, JSBigInt_createFromInt64(ctx, v)); }
JSValue JS_NewBigUint64(JSContext *ctx, uint64_t v) { return JS_CompactBigInt(ctx, JSBigInt_createFromUInt64(ctx, v)); }

static inline int js_bigint_sign(const JSBigInt *a) { return JSBigInt_sign(a); }
static bool js_bigint_is_zero(const JSBigInt *a) { return JSBigInt_isZero(a); }
static uint64_t js_bigint_low64(const JSBigInt *a) { return JSBigInt_toBigUInt64(a); }
static uint32_t js_bigint_hash(JSRuntime *rt, const JSBigInt *a, uint32_t seed) { return hash_string8(rt, (const uint8_t *)a->data, a->length * sizeof(Digit), seed + JSBigInt_sign(a)); }
static js_slimb_t js_bigint_get_si_sat(const JSBigInt *a)
{
    if (a->length > 1 || (a->length && a->data[0] > INT32_MAX))
        return JSBigInt_sign(a) ? INT32_MIN : INT32_MAX;
    int64_t size = a->length ? (int64_t)a->data[0] : 0;
    return (js_slimb_t)(JSBigInt_sign(a) ? -size : size);
}

/// The value as today's core writes it down, in limbs of 32 bits in two's complement: how many it needs at least, and the first `count` of them, with the sign repeated behind the last.
static void js_bigint_write_limbs(const JSBigInt *a, js_limb_t *out, uint32_t count)
{
    js_limb_t sign = JSBigInt_sign(a) ? -1 : 0, carry = sign & 1;
    for (uint32_t i = 0; i < count; i++) {
        js_limb_t size = i / 2 < a->length ? (js_limb_t)(a->data[i / 2] >> i % 2 * 32) : 0;
        out[i] = (size ^ sign) + carry;
        carry = carry && !size;
    }
}
static uint32_t js_bigint_limb_count(const JSBigInt *a)
{
    if (!a->length)
        return 1;
    Digit top = a->data[a->length - 1];
    uint64_t bits = (uint64_t)a->length * 64 - __builtin_clzll(top);
    bool is_least = JSBigInt_sign(a) && !(top & (top - 1));
    for (uint32_t i = 0; i + 1 < a->length && is_least; i++)
        is_least = !a->data[i];
    return (uint32_t)((bits - is_least) / 32 + 1);
}
/// A number out of such limbs, as many as there are; the last one has the sign. NULL after an exception.
static JSBigInt *js_bigint_from_limbs(JSContext *ctx, const js_limb_t *limbs, uint32_t count)
{
    js_limb_t sign = limbs[count - 1] >> 31 ? -1 : 0, carry = sign & 1;
    Digit on_stack[8], *digits = count <= 14 ? on_stack : js_malloc(ctx, (count / 2 + 1) * sizeof *digits);
    if (!digits)
        return NULL;
    memset(digits, 0, (count / 2 + 1) * sizeof *digits);
    for (uint32_t i = 0; i < count; i++) {
        js_limb_t size = (limbs[i] ^ sign) + carry;
        carry = carry && !limbs[i];
        digits[i / 2] |= (Digit)size << i % 2 * 32;
    }
    digits[count / 2] |= (Digit)carry << count % 2 * 32;
    JSBigInt *r = JSBigInt_tryCreateFrom(ctx, sign, digits, count / 2 + 1);
    if (digits != on_stack)
        js_free(ctx, digits);
    return r;
}

static JSBigInt *js_bigint_add(JSContext *ctx, const JSBigInt *a, const JSBigInt *b, int b_neg)
{
    return js_bigint_owned(ctx, (b_neg ? JSBigInt_sub : JSBigInt_add)(ctx, (JSBigInt *)a, (JSBigInt *)b));
}
static JSBigInt *js_bigint_neg(JSContext *ctx, const JSBigInt *a) { return js_bigint_owned(ctx, JSBigInt_unaryMinus(ctx, (JSBigInt *)a)); }
static JSBigInt *js_bigint_not(JSContext *ctx, const JSBigInt *a) { return js_bigint_owned(ctx, JSBigInt_bitwiseNot(ctx, (JSBigInt *)a)); }
/// The work is counted before it is done, in steps of 64 products of today's limbs: a stop comes between two operations.
static JSBigInt *js_bigint_mul(JSContext *ctx, const JSBigInt *a, const JSBigInt *b)
{
    if (js_poll_work(ctx, (uint64_t)a->length * b->length / 16))
        return NULL;
    return js_bigint_owned(ctx, JSBigInt_multiply(ctx, (JSBigInt *)a, (JSBigInt *)b));
}
static JSBigInt *js_bigint_divrem(JSContext *ctx, const JSBigInt *a, const JSBigInt *b, bool is_rem)
{
    if (a->length >= b->length && js_poll_work(ctx, (uint64_t)(a->length - b->length + 1) * b->length / 16))
        return NULL;
    return js_bigint_owned(ctx, (is_rem ? JSBigInt_remainder : JSBigInt_divide)(ctx, (JSBigInt *)a, (JSBigInt *)b));
}
static JSBigInt *js_bigint_pow(JSContext *ctx, const JSBigInt *a, JSBigInt *b)
{
    if (a->length && b->length == 1 && b->data[0] < JSBigInt_maxLengthBits) {
        uint64_t digits = (uint64_t)a->length * b->data[0];
        digits = digits < JSBigInt_maxLength ? digits : JSBigInt_maxLength;
        if ((a->length > 1 || a->data[0] > 2) && js_poll_work(ctx, digits * digits / 32))
            return NULL;
    }
    return js_bigint_owned(ctx, JSBigInt_exponentiate(ctx, (JSBigInt *)a, b));
}
static JSBigInt *js_bigint_logic(JSContext *ctx, const JSBigInt *a, const JSBigInt *b, OPCodeEnum op)
{
    return js_bigint_owned(ctx, (op == OP_and ? JSBigInt_bitwiseAnd : op == OP_or ? JSBigInt_bitwiseOr : JSBigInt_bitwiseXor)(ctx, (JSBigInt *)a, (JSBigInt *)b));
}
static JSBigInt *js_bigint_shl(JSContext *ctx, const JSBigInt *a, unsigned int shift) { return js_bigint_owned(ctx, JSBigInt_leftShiftByAbsolute(ctx, (JSBigInt *)a, shift)); }
static JSBigInt *js_bigint_shr(JSContext *ctx, const JSBigInt *a, unsigned int shift) { return js_bigint_owned(ctx, JSBigInt_rightShiftByAbsolute(ctx, (JSBigInt *)a, shift)); }

static double js_bigint_to_float64(JSContext *ctx, const JSBigInt *a) { return JSBigInt_toNumber(a); }
static JSBigInt *js_bigint_from_float64(JSContext *ctx, int *pres, double d)
{
    *pres = !isfinite(d) ? 2 : d != trunc(d);
    return *pres ? NULL : JSBigInt_createFromDouble(ctx, d);
}
static int js_bigint_order(JSBigIntComparisonResult r) { return r == JSBigInt_Equal ? 0 : r == JSBigInt_LessThan ? -1 : r == JSBigInt_GreaterThan ? 1 : 2; }
static int js_bigint_float64_cmp(JSContext *ctx, const JSBigInt *a, double b) { return js_bigint_order(JSBigInt_compareToDouble(a, b)); }
static int js_bigint_cmp(JSContext *ctx, const JSBigInt *a, const JSBigInt *b) { return js_bigint_order(JSBigInt_compare(a, b)); }

static JSBigInt *js_bigint_from_string(JSContext *ctx, const char *str, int radix)
{
    bool is_neg = *str == '-';
    const char *p = str + is_neg;
    for (size_t zeros = 0; *p == '0'; zeros++, p++)
        if (js_poll_letter(ctx, zeros))
            return NULL;
    size_t length = strlen(p);
    if (length <= JSBigInt_maxLengthBits && js_poll_work(ctx, (uint64_t)length * length / (radix == 10 ? 30000 : 20000)))
        return NULL;
    return JSBigInt_parseInt(ctx, p, length, radix, is_neg);
}
static JSValue js_bigint_to_string1(JSContext *ctx, JSValueConst val, int radix)
{
    const JSBigInt *p = JS_VALUE_GET_PTR(val);
    char on_stack[136], *buf = on_stack;
    if (js_poll_work(ctx, (uint64_t)p->length * p->length / 64))
        return JS_EXCEPTION;
    size_t size = JSBigInt_maximumCharactersRequired(p, radix);
    if (size > sizeof on_stack && !(buf = js_malloc(ctx, size)))
        return JS_EXCEPTION;
    size_t start = JSBigInt_toString(p, radix, buf, size);
    ensureStillAlive(p);
    JSValue text = js_new_string8_len(ctx, buf + start, size - start);
    if (buf != on_stack)
        js_free(ctx, buf);
    return text;
}

static JSValue JS_ToBigInt(JSContext *ctx, JSValueConst val);
static int js_to_index(JSContext *ctx, uint64_t *plen, JSValueConst val, const char *name);
static JSValue js_bigint_asUintN(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int asIntN)
{
    uint64_t bits;
    if (js_to_index(ctx, &bits, argv[0], "number of bits"))
        return JS_EXCEPTION;
    JSValue a = JS_ToBigInt(ctx, argv[1]);
    if (JS_IsException(a))
        return JS_EXCEPTION;
    JSValue res = JS_CompactBigInt(ctx, (asIntN ? JSBigInt_asIntN : JSBigInt_asUintN)(ctx, bits, JS_VALUE_GET_PTR(a)));
    JS_FreeValue(ctx, a);
    return res;
}
