/* JS Numbers are not allowed */
static JSValue JS_ToBigIntFree(JSContext *ctx, JSValue val)
{
    uint32_t tag;

 redo:
    tag = JS_VALUE_GET_NORM_TAG(val);
    switch(tag) {
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        break;
    case JS_TAG_INT:
    case JS_TAG_NULL:
    case JS_TAG_UNDEFINED:
    case JS_TAG_FLOAT64:
        goto fail;
    case JS_TAG_BOOL:
        val = __JS_NewShortBigInt(ctx, JS_VALUE_GET_INT_LIKE(val));
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
        val = JS_StringToBigIntErr(ctx, val);
        if (JS_IsException(val))
            return val;
        goto redo;
    case JS_TAG_OBJECT:
        val = JS_ToPrimitiveFree(ctx, val, HINT_NUMBER);
        if (JS_IsException(val))
            return val;
        goto redo;
    default:
    fail:
        JS_FreeValue(ctx, val);
        return JS_ThrowTypeError(ctx, "cannot convert to bigint");
    }
    return val;
}

static JSValue JS_ToBigInt(JSContext *ctx, JSValueConst val)
{
    return JS_ToBigIntFree(ctx, js_dup(val));
}

/* XXX: merge with JS_ToInt64Free with a specific flag */
static int JS_ToBigInt64Free(JSContext *ctx, int64_t *pres, JSValue val)
{
    uint64_t res;

    val = JS_ToBigIntFree(ctx, val);
    if (JS_IsException(val)) {
        *pres = 0;
        return -1;
    }
    if (JS_VALUE_GET_TAG(val) == JS_TAG_SHORT_BIG_INT) {
        res = JS_VALUE_GET_SHORT_BIG_INT(val);
    } else {
        JSBigInt *p = JS_VALUE_GET_PTR(val);
#ifndef LOKMA_CORE
        /* return the value mod 2^64 */
        res = p->tab[0];
        if (p->len >= 2)
            res |= (uint64_t)p->tab[1] << 32;
#else
        res = js_bigint_low64(p);
#endif
        JS_FreeValue(ctx, val);
    }
    *pres = res;
    return 0;
}

int JS_ToBigInt64(JSContext *ctx, int64_t *pres, JSValueConst val)
{
    return JS_ToBigInt64Free(ctx, pres, js_dup(val));
}

int JS_ToBigUint64(JSContext *ctx, uint64_t *pres, JSValueConst val)
{
    return JS_ToBigInt64Free(ctx, (int64_t *)pres, js_dup(val));
}

/// The operators with borrowed values: `js_*_value` and `js_*_values` take operands that the caller holds and go on holding, also after an exception, and give back a new value with a count of its
/// own or JS_EXCEPTION. Those that ask (`js_compare_values`, `js_equal_values`, `js_in_values`, `js_private_in_values`, `js_delete_value`, JS_IsInstanceOf) give 1, 0, or -1 after an exception;
/// js_strict_eq() never throws. They take nothing from the stack of the interpreter, so any tier can call them, but the texts of some errors quote the instruction that the topmost script runs, by its `cur_pc`. The order of conversions is that of the language.
///
/// `js_*_slow` and `js_operator_*` are the same for an interpreter that has its operands at `sp` and gives them away.

/// `OP_inc`, `OP_dec`, `OP_plus` and `OP_neg`.
static JSValue js_unary_arith_value(JSContext *ctx, JSValueConst value, OPCodeEnum op)
{
    JSValue op1 = unsafe_unconst(value);
    int v;
    uint32_t tag;
    JSBigIntBuf buf1;
    JSBigInt *p1;

    /* fast path for float64 */
    if (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(op1)))
        goto handle_float64;
    op1 = JS_ToNumeric(ctx, op1);
    if (JS_IsException(op1))
        return JS_EXCEPTION;
    tag = JS_VALUE_GET_TAG(op1);
    switch(tag) {
    case JS_TAG_INT:
        {
            int64_t v64;
            v64 = JS_VALUE_GET_INT(op1);
            switch(op) {
            case OP_inc:
            case OP_dec:
                v = 2 * (op - OP_dec) - 1;
                v64 += v;
                break;
            case OP_plus:
                break;
            case OP_neg:
                if (v64 == 0)
                    return js_float64(-0.0);
                v64 = -v64;
                break;
            default:
                abort();
            }
            return js_int64(v64);
        }
        break;
    case JS_TAG_SHORT_BIG_INT:
        {
            int64_t v;
            v = JS_VALUE_GET_SHORT_BIG_INT(op1);
            switch(op) {
            case OP_plus:
                JS_ThrowTypeError(ctx, "bigint argument with unary +");
                return JS_EXCEPTION;
            case OP_inc:
                if (v == JS_SHORT_BIG_INT_MAX)
                    goto bigint_slow_case;
                return __JS_NewShortBigInt(ctx, v + 1);
            case OP_dec:
                if (v == JS_SHORT_BIG_INT_MIN)
                    goto bigint_slow_case;
                return __JS_NewShortBigInt(ctx, v - 1);
            case OP_neg:
                v = JS_VALUE_GET_SHORT_BIG_INT(op1);
                if (v == JS_SHORT_BIG_INT_MIN) {
                bigint_slow_case:
                    p1 = js_bigint_set_short(&buf1, op1);
                    goto bigint_slow_case1;
                }
                return __JS_NewShortBigInt(ctx, -v);
            default:
                abort();
            }
        }
        break;
    case JS_TAG_BIG_INT:
        {
            JSBigInt *r;
            p1 = JS_VALUE_GET_PTR(op1);
        bigint_slow_case1:
            switch(op) {
            case OP_plus:
                JS_ThrowTypeError(ctx, "bigint argument with unary +");
                JS_FreeValue(ctx, op1);
                return JS_EXCEPTION;
            case OP_inc:
            case OP_dec:
                {
                    JSBigIntBuf buf2;
                    JSBigInt *p2;
                    p2 = js_bigint_set_si(&buf2, 2 * (op - OP_dec) - 1);
                    r = js_bigint_add(ctx, p1, p2, 0);
                }
                break;
            case OP_neg:
                r = js_bigint_neg(ctx, p1);
                break;
            case OP_not:
                r = js_bigint_not(ctx, p1);
                break;
            default:
                abort();
            }
            JS_FreeValue(ctx, op1);
            if (!r)
                return JS_EXCEPTION;
            return JS_CompactBigInt(ctx, r);
        }
        break;
    default:
    handle_float64:
        {
            double d;
            d = JS_VALUE_GET_FLOAT64(op1);
            switch(op) {
            case OP_inc:
            case OP_dec:
                v = 2 * (op - OP_dec) - 1;
                d += v;
                break;
            case OP_plus:
                break;
            case OP_neg:
                d = -d;
                break;
            default:
                abort();
            }
            return js_float64(d);
        }
        break;
    }
}

static no_inline __exception int js_unary_arith_slow(JSContext *ctx, JSValue *sp, OPCodeEnum op)
{
    const JSValue result = js_unary_arith_value(ctx, sp[-1], op);
    JS_FreeValue(ctx, sp[-1]);
    if (unlikely(JS_IsException(result))) {
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-1] = result;
    return 0;
}

static __exception int js_post_inc_slow(JSContext *ctx,
                                        JSValue *sp, OPCodeEnum op)
{
    JSValue op1;

    /* XXX: allow custom operators */
    op1 = sp[-1];
    op1 = JS_ToNumericFree(ctx, op1);
    if (JS_IsException(op1)) {
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-1] = op1;
    op1 = js_unary_arith_value(ctx, op1, op - OP_post_dec + OP_dec);
    if (JS_IsException(op1)) {
        sp[0] = JS_UNDEFINED;
        return -1;
    }
    sp[0] = op1;
    return 0;
}

/// `~value`.
static JSValue js_not_value(JSContext *ctx, JSValueConst value)
{
    JSValue op1 = JS_ToNumeric(ctx, value);
    int32_t v1;

    if (JS_IsException(op1))
        return JS_EXCEPTION;
    if (JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT)
        return __JS_NewShortBigInt(ctx, ~JS_VALUE_GET_SHORT_BIG_INT(op1));
    if (JS_VALUE_GET_TAG(op1) == JS_TAG_BIG_INT) {
        JSBigInt *r = js_bigint_not(ctx, JS_VALUE_GET_PTR(op1));
        JS_FreeValue(ctx, op1);
        return r ? JS_CompactBigInt(ctx, r) : JS_EXCEPTION;
    }
    if (unlikely(JS_ToInt32Free(ctx, &v1, op1)))
        return JS_EXCEPTION;
    return js_int32(~v1);
}

static no_inline int js_not_slow(JSContext *ctx, JSValue *sp)
{
    const JSValue result = js_not_value(ctx, sp[-1]);
    JS_FreeValue(ctx, sp[-1]);
    if (unlikely(JS_IsException(result))) {
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-1] = result;
    return 0;
}

/// Both sides go over if they do not fit together.
static __exception int js_check_bigint_mix(JSContext *ctx, JSValue op1, JSValue op2,
                                           OPCodeEnum op)
{
    uint32_t tag1 = JS_VALUE_GET_NORM_TAG(op1);
    uint32_t tag2 = JS_VALUE_GET_NORM_TAG(op2);
    const char *name;

    if ((tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT) ==
        (tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT))
        return 0;
    switch(op) {
    case OP_sub:
        name = "subtraction";
        break;
    case OP_mul:
        name = "multiplication";
        break;
    case OP_div:
        name = "division";
        break;
    case OP_mod:
        name = "remainder";
        break;
    case OP_pow:
        name = "exponentiation";
        break;
    case OP_and:
        name = "bitwise 'and' operation";
        break;
    case OP_or:
        name = "bitwise 'or' operation";
        break;
    case OP_xor:
        name = "bitwise 'xor' operation";
        break;
    case OP_shl:
        name = "left shift operation";
        break;
    case OP_sar:
        name = "signed right shift operation";
        break;
    default:
        name = "addition";
        break;
    }
    JS_ThrowTypeError(ctx, "Invalid mix of BigInt and other type in %s.", name);
    JS_FreeValue(ctx, op1);
    JS_FreeValue(ctx, op2);
    return -1;
}

static int js_numeric_pair_free(JSContext *ctx, JSValue *left, JSValue *right)
{
    *left = JS_ToNumericFree(ctx, *left);
    if (!JS_IsException(*left)) {
        *right = JS_ToNumericFree(ctx, *right);
        if (!JS_IsException(*right))
            return 0;
    }
    JS_FreeValue(ctx, JS_IsException(*left) ? *right : *left);
    return -1;
}

/// `OP_sub`, `OP_mul`, `OP_div`, `OP_mod` and `OP_pow`.
static JSValue js_binary_arith_free(JSContext *ctx, JSValue op1, JSValue op2, OPCodeEnum op)
{
    uint32_t tag1, tag2;
    double d1, d2;

    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);
    /* fast path for float operations */
    if (tag1 == JS_TAG_FLOAT64 && tag2 == JS_TAG_FLOAT64) {
        d1 = JS_VALUE_GET_FLOAT64(op1);
        d2 = JS_VALUE_GET_FLOAT64(op2);
        goto handle_float64;
    }
    /* fast path for short big int operations */
    if (tag1 == JS_TAG_SHORT_BIG_INT && tag2 == JS_TAG_SHORT_BIG_INT) {
        js_slimb_t v1, v2;
        js_sdlimb_t v;
        v1 = JS_VALUE_GET_SHORT_BIG_INT(op1);
        v2 = JS_VALUE_GET_SHORT_BIG_INT(op2);
        switch(op) {
        case OP_sub:
            v = (js_sdlimb_t)v1 - (js_sdlimb_t)v2;
            break;
        case OP_mul:
            v = (js_sdlimb_t)v1 * (js_sdlimb_t)v2;
            break;
        case OP_div:
            if (v2 == 0 ||
                ((js_limb_t)v1 == (js_limb_t)1 << (JS_LIMB_BITS - 1) &&
                 v2 == -1)) {
                goto slow_big_int;
            }
            return __JS_NewShortBigInt(ctx, v1 / v2);
        case OP_mod:
            if (v2 == 0 ||
                ((js_limb_t)v1 == (js_limb_t)1 << (JS_LIMB_BITS - 1) &&
                 v2 == -1)) {
                goto slow_big_int;
            }
            return __JS_NewShortBigInt(ctx, v1 % v2);
        case OP_pow:
            goto slow_big_int;
        default:
            abort();
        }
        if (likely(v >= JS_SHORT_BIG_INT_MIN && v <= JS_SHORT_BIG_INT_MAX)) {
            return __JS_NewShortBigInt(ctx, v);
        } else {
            JSBigInt *r = js_bigint_new_di(ctx, v);
            if (!r)
                return JS_EXCEPTION;
            return JS_MKPTR(JS_TAG_BIG_INT, r);
        }
    }
    if (js_numeric_pair_free(ctx, &op1, &op2))
        return JS_EXCEPTION;
    if (js_check_bigint_mix(ctx, op1, op2, op))
        return JS_EXCEPTION;
    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);

    if (tag1 == JS_TAG_INT && tag2 == JS_TAG_INT) {
        int32_t v1, v2;
        int64_t v;
        v1 = JS_VALUE_GET_INT(op1);
        v2 = JS_VALUE_GET_INT(op2);
        switch(op) {
        case OP_sub:
            v = (int64_t)v1 - (int64_t)v2;
            break;
        case OP_mul:
            v = (int64_t)v1 * (int64_t)v2;
            if (v == 0 && (v1 | v2) < 0) {
                return js_float64(-0.0);
            }
            break;
        case OP_div:
            {
                JS_X87_FPCW_SAVE_AND_ADJUST(fpcw);
                op1 = js_number((double)v1 / (double)v2);
                JS_X87_FPCW_RESTORE(fpcw);
            }
            return op1;
        case OP_mod:
            if (v1 < 0 || v2 <= 0) {
                JS_X87_FPCW_SAVE_AND_ADJUST(fpcw);
                op1 = js_number(fmod(v1, v2));
                JS_X87_FPCW_RESTORE(fpcw);
                return op1;
            } else {
                v = (int64_t)v1 % (int64_t)v2;
            }
            break;
        case OP_pow:
            return js_number(js_math_pow(v1, v2));
        default:
            abort();
        }
        return js_int64(v);
    } else if ((tag1 == JS_TAG_SHORT_BIG_INT || tag1 == JS_TAG_BIG_INT) &&
               (tag2 == JS_TAG_SHORT_BIG_INT || tag2 == JS_TAG_BIG_INT)) {
        JSBigInt *p1, *p2, *r;
        JSBigIntBuf buf1, buf2;
    slow_big_int:
        /* bigint result */
        if (JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT)
            p1 = js_bigint_set_short(&buf1, op1);
        else
            p1 = JS_VALUE_GET_PTR(op1);
        if (JS_VALUE_GET_TAG(op2) == JS_TAG_SHORT_BIG_INT)
            p2 = js_bigint_set_short(&buf2, op2);
        else
            p2 = JS_VALUE_GET_PTR(op2);
        switch(op) {
        case OP_add:
            r = js_bigint_add(ctx, p1, p2, 0);
            break;
        case OP_sub:
            r = js_bigint_add(ctx, p1, p2, 1);
            break;
        case OP_mul:
            r = js_bigint_mul(ctx, p1, p2);
            break;
        case OP_div:
            r = js_bigint_divrem(ctx, p1, p2, false);
            break;
        case OP_mod:
            r = js_bigint_divrem(ctx, p1, p2, true);
            break;
        case OP_pow:
            r = js_bigint_pow(ctx, p1, p2);
            break;
        default:
            abort();
        }
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
        if (!r)
            return JS_EXCEPTION;
        return JS_CompactBigInt(ctx, r);
    } else {
        double dr;
        /* float64 result */
        if (JS_ToFloat64Free(ctx, &d1, op1)) {
            JS_FreeValue(ctx, op2);
            return JS_EXCEPTION;
        }
        if (JS_ToFloat64Free(ctx, &d2, op2))
            return JS_EXCEPTION;
    handle_float64:
        JS_X87_FPCW_SAVE_AND_ADJUST(fpcw);
        switch(op) {
        case OP_sub:
            dr = d1 - d2;
            break;
        case OP_mul:
            dr = d1 * d2;
            break;
        case OP_div:
            dr = d1 / d2;
            break;
        case OP_mod:
            dr = fmod(d1, d2);
            break;
        case OP_pow:
            dr = js_math_pow(d1, d2);
            break;
        default:
            abort();
        }
        JS_X87_FPCW_RESTORE(fpcw);
        return js_float64(dr);
    }
}

static inline __maybe_unused JSValue js_binary_arith_values(JSContext *ctx, JSValueConst left, JSValueConst right, OPCodeEnum op)
{
    return js_binary_arith_free(ctx, js_dup(left), js_dup(right), op);
}

static no_inline __exception int js_binary_arith_slow(JSContext *ctx, JSValue *sp, OPCodeEnum op)
{
    const JSValue result = js_binary_arith_free(ctx, sp[-2], sp[-1], op);
    if (unlikely(JS_IsException(result))) {
        sp[-2] = JS_UNDEFINED;
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-2] = result;
    return 0;
}

static JSValue js_add_numeric_free(JSContext *ctx, JSValue op1, JSValue op2)
{
    uint32_t tag1 = JS_VALUE_GET_NORM_TAG(op1), tag2 = JS_VALUE_GET_NORM_TAG(op2);

    /* fast path for float64 */
    if (tag1 == JS_TAG_FLOAT64 && tag2 == JS_TAG_FLOAT64) {
        double d1, d2;
        d1 = JS_VALUE_GET_FLOAT64(op1);
        d2 = JS_VALUE_GET_FLOAT64(op2);
        return js_float64(d1 + d2);
    }
    /* fast path for short bigint */
    if (tag1 == JS_TAG_SHORT_BIG_INT && tag2 == JS_TAG_SHORT_BIG_INT) {
        js_slimb_t v1, v2;
        js_sdlimb_t v;
        v1 = JS_VALUE_GET_SHORT_BIG_INT(op1);
        v2 = JS_VALUE_GET_SHORT_BIG_INT(op2);
        v = (js_sdlimb_t)v1 + (js_sdlimb_t)v2;
        if (likely(v >= JS_SHORT_BIG_INT_MIN && v <= JS_SHORT_BIG_INT_MAX)) {
            return __JS_NewShortBigInt(ctx, v);
        } else {
            JSBigInt *r = js_bigint_new_di(ctx, v);
            if (!r)
                return JS_EXCEPTION;
            return JS_MKPTR(JS_TAG_BIG_INT, r);
        }
    }

    if (js_numeric_pair_free(ctx, &op1, &op2))
        return JS_EXCEPTION;
    if (js_check_bigint_mix(ctx, op1, op2, OP_add))
        return JS_EXCEPTION;
    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);

    if (tag1 == JS_TAG_INT && tag2 == JS_TAG_INT) {
        int32_t v1, v2;
        int64_t v;
        v1 = JS_VALUE_GET_INT(op1);
        v2 = JS_VALUE_GET_INT(op2);
        v = (int64_t)v1 + (int64_t)v2;
        return js_int64(v);
    } else if ((tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT) &&
               (tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT)) {
        JSBigInt *p1, *p2, *r;
        JSBigIntBuf buf1, buf2;
        /* bigint result */
        if (JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT)
            p1 = js_bigint_set_short(&buf1, op1);
        else
            p1 = JS_VALUE_GET_PTR(op1);
        if (JS_VALUE_GET_TAG(op2) == JS_TAG_SHORT_BIG_INT)
            p2 = js_bigint_set_short(&buf2, op2);
        else
            p2 = JS_VALUE_GET_PTR(op2);
        r = js_bigint_add(ctx, p1, p2, 0);
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
        if (!r)
            return JS_EXCEPTION;
        return JS_CompactBigInt(ctx, r);
    } else {
        double d1, d2;
        /* float64 result */
        if (JS_ToFloat64Free(ctx, &d1, op1)) {
            JS_FreeValue(ctx, op2);
            return JS_EXCEPTION;
        }
        if (JS_ToFloat64Free(ctx, &d2, op2))
            return JS_EXCEPTION;
        JS_X87_FPCW_SAVE_AND_ADJUST(fpcw);
        d1 += d2;
        JS_X87_FPCW_RESTORE(fpcw);
        return js_float64(d1);
    }
}

static int js_primitive_pair_free(JSContext *ctx, JSValue *left, JSValue *right, int hint)
{
    *left = JS_ToPrimitiveFree(ctx, *left, hint);
    if (!JS_IsException(*left)) {
        *right = JS_ToPrimitiveFree(ctx, *right, hint);
        if (!JS_IsException(*right))
            return 0;
    }
    JS_FreeValue(ctx, JS_IsException(*left) ? *right : *left);
    return -1;
}

/// `left + right`. A text is never lengthened where it lies: the caller still holds it.
static __maybe_unused JSValue js_add_values(JSContext *ctx, JSValueConst left, JSValueConst right)
{
    uint32_t tag1 = JS_VALUE_GET_NORM_TAG(left);
    uint32_t tag2 = JS_VALUE_GET_NORM_TAG(right);

    if (tag1 == JS_TAG_OBJECT || tag2 == JS_TAG_OBJECT) {
        JSValue op1 = js_dup(left);
        JSValue op2 = js_dup(right);
        if (js_primitive_pair_free(ctx, &op1, &op2, HINT_NONE))
            return JS_EXCEPTION;
        JSValue sum = js_add_values(ctx, op1, op2);
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
        return sum;
    }

    if (tag_is_string(tag1) || tag_is_string(tag2))
        return JS_ConcatString(ctx, js_dup(left), js_dup(right));

    return js_add_numeric_free(ctx, js_dup(left), js_dup(right));
}

static no_inline __exception int js_add_slow(JSContext *ctx, JSValue *sp)
{
    JSValue op1 = sp[-2], op2 = sp[-1], sum;
    uint32_t tag1 = JS_VALUE_GET_NORM_TAG(op1), tag2 = JS_VALUE_GET_NORM_TAG(op2);

    if (tag1 == JS_TAG_OBJECT || tag2 == JS_TAG_OBJECT) {
        if (js_primitive_pair_free(ctx, &op1, &op2, HINT_NONE))
            goto exception;
        tag1 = JS_VALUE_GET_NORM_TAG(op1);
        tag2 = JS_VALUE_GET_NORM_TAG(op2);
    }
    if (tag_is_string(tag1) || tag_is_string(tag2)) {
        sum = js_grow_captured(ctx, op1, op2);
        if (JS_IsUndefined(sum))
            sum = JS_ConcatString(ctx, op1, op2);
        else
            JS_FreeValue(ctx, op2);
    } else {
        sum = js_add_numeric_free(ctx, op1, op2);
    }
    if (JS_IsException(sum))
        goto exception;
    sp[-2] = sum;
    return 0;
 exception:
    sp[-2] = JS_UNDEFINED;
    sp[-1] = JS_UNDEFINED;
    return -1;
}

/// `OP_and`, `OP_or`, `OP_xor`, `OP_shl` and `OP_sar`.
static JSValue js_binary_logic_free(JSContext *ctx, JSValue op1, JSValue op2, OPCodeEnum op)
{
    uint32_t tag1, tag2;
    uint32_t v1, v2, r;

    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);

    if (tag1 == JS_TAG_SHORT_BIG_INT && tag2 == JS_TAG_SHORT_BIG_INT) {
        js_slimb_t v1, v2, v;
        js_sdlimb_t vd;
        v1 = JS_VALUE_GET_SHORT_BIG_INT(op1);
        v2 = JS_VALUE_GET_SHORT_BIG_INT(op2);
        /* bigint fast path */
        switch(op) {
        case OP_and:
            v = v1 & v2;
            break;
        case OP_or:
            v = v1 | v2;
            break;
        case OP_xor:
            v = v1 ^ v2;
            break;
        case OP_sar:
            if (v2 > (JS_LIMB_BITS - 1)) {
                goto slow_big_int;
            } else if (v2 < 0) {
                if (v2 < -(JS_LIMB_BITS - 1))
                    goto slow_big_int;
                v2 = -v2;
                goto bigint_shl;
            }
        bigint_sar:
            v = v1 >> v2;
            break;
        case OP_shl:
            if (v2 > (JS_LIMB_BITS - 1)) {
                goto slow_big_int;
            } else if (v2 < 0) {
                if (v2 < -(JS_LIMB_BITS - 1))
                    goto slow_big_int;
                v2 = -v2;
                goto bigint_sar;
            }
        bigint_shl:
            vd = (js_dlimb_t)v1 << v2;
            if (likely(vd >= JS_SHORT_BIG_INT_MIN &&
                       vd <= JS_SHORT_BIG_INT_MAX)) {
                v = vd;
            } else {
                JSBigInt *r = js_bigint_new_di(ctx, vd);
                if (!r)
                    return JS_EXCEPTION;
                return JS_MKPTR(JS_TAG_BIG_INT, r);
            }
            break;
        default:
            abort();
        }
        return __JS_NewShortBigInt(ctx, v);
    }
    if (js_numeric_pair_free(ctx, &op1, &op2))
        return JS_EXCEPTION;
    if (js_check_bigint_mix(ctx, op1, op2, op))
        return JS_EXCEPTION;

    tag1 = JS_VALUE_GET_TAG(op1);
    tag2 = JS_VALUE_GET_TAG(op2);
    if ((tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT) &&
        (tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT)) {
        JSBigInt *p1, *p2, *r;
        JSBigIntBuf buf1, buf2;
    slow_big_int:
        // silence -Wmaybe-uninitialized false positive
        memset(&buf2, 0, sizeof(buf2));
        if (JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT)
            p1 = js_bigint_set_short(&buf1, op1);
        else
            p1 = JS_VALUE_GET_PTR(op1);
        if (JS_VALUE_GET_TAG(op2) == JS_TAG_SHORT_BIG_INT)
            p2 = js_bigint_set_short(&buf2, op2);
        else
            p2 = JS_VALUE_GET_PTR(op2);
        switch(op) {
        case OP_and:
        case OP_or:
        case OP_xor:
            r = js_bigint_logic(ctx, p1, p2, op);
            break;
        case OP_shl:
        case OP_sar:
            {
                js_slimb_t shift;
                shift = js_bigint_get_si_sat(p2);
                if (shift > INT32_MAX)
                    shift = INT32_MAX;
                else if (shift < -INT32_MAX)
                    shift = -INT32_MAX;
                if (op == OP_sar)
                    shift = -shift;
                if (shift >= 0)
                    r = js_bigint_shl(ctx, p1, shift);
                else
                    r = js_bigint_shr(ctx, p1, -shift);
            }
            break;
        default:
            abort();
        }
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
        if (!r)
            return JS_EXCEPTION;
        return JS_CompactBigInt(ctx, r);
    } else {
        if (unlikely(JS_ToInt32Free(ctx, (int32_t *)&v1, op1))) {
            JS_FreeValue(ctx, op2);
            return JS_EXCEPTION;
        }
        if (unlikely(JS_ToInt32Free(ctx, (int32_t *)&v2, op2)))
            return JS_EXCEPTION;
        switch(op) {
        case OP_shl:
            r = v1 << (v2 & 0x1f);
            break;
        case OP_sar:
            r = (int)v1 >> (v2 & 0x1f);
            break;
        case OP_and:
            r = v1 & v2;
            break;
        case OP_or:
            r = v1 | v2;
            break;
        case OP_xor:
            r = v1 ^ v2;
            break;
        default:
            abort();
        }
        return js_int32(r);
    }
}

static inline __maybe_unused JSValue js_binary_logic_values(JSContext *ctx, JSValueConst left, JSValueConst right, OPCodeEnum op)
{
    return js_binary_logic_free(ctx, js_dup(left), js_dup(right), op);
}

static no_inline __exception int js_binary_logic_slow(JSContext *ctx, JSValue *sp, OPCodeEnum op)
{
    const JSValue result = js_binary_logic_free(ctx, sp[-2], sp[-1], op);
    if (unlikely(JS_IsException(result))) {
        sp[-2] = JS_UNDEFINED;
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-2] = result;
    return 0;
}

/* op1 must be a bigint or int. */
static JSBigInt *JS_ToBigIntBuf(JSContext *ctx, JSBigIntBuf *buf1,
                                JSValueConst op1)
{
    JSBigInt *p1;

    switch(JS_VALUE_GET_TAG(op1)) {
    case JS_TAG_INT:
        p1 = js_bigint_set_si(buf1, JS_VALUE_GET_INT(op1));
        break;
    case JS_TAG_SHORT_BIG_INT:
        p1 = js_bigint_set_short(buf1, op1);
        break;
    case JS_TAG_BIG_INT:
        p1 = JS_VALUE_GET_PTR(op1);
        break;
    default:
        abort();
    }
    return p1;
}

/* op1 and op2 must be numeric types and at least one must be a
   bigint. No exception is generated. */
static int js_compare_bigint(JSContext *ctx, OPCodeEnum op,
                             JSValueConst op1, JSValueConst op2)
{
    int res, val, tag1, tag2;
    JSBigIntBuf buf1, buf2;
    JSBigInt *p1, *p2;

    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);
    if ((tag1 == JS_TAG_SHORT_BIG_INT || tag1 == JS_TAG_INT) &&
        (tag2 == JS_TAG_SHORT_BIG_INT || tag2 == JS_TAG_INT)) {
        /* fast path */
        js_slimb_t v1, v2;
        if (tag1 == JS_TAG_INT)
            v1 = JS_VALUE_GET_INT(op1);
        else
            v1 = JS_VALUE_GET_SHORT_BIG_INT(op1);
        if (tag2 == JS_TAG_INT)
            v2 = JS_VALUE_GET_INT(op2);
        else
            v2 = JS_VALUE_GET_SHORT_BIG_INT(op2);
        val = (v1 > v2) - (v1 < v2);
    } else {
        if (tag1 == JS_TAG_FLOAT64) {
            p2 = JS_ToBigIntBuf(ctx, &buf2, op2);
            val = js_bigint_float64_cmp(ctx, p2, JS_VALUE_GET_FLOAT64(op1));
            if (val == 2)
                goto unordered;
            val = -val;
        } else if (tag2 == JS_TAG_FLOAT64) {
            p1 = JS_ToBigIntBuf(ctx, &buf1, op1);
            val = js_bigint_float64_cmp(ctx, p1, JS_VALUE_GET_FLOAT64(op2));
            if (val == 2)
                goto unordered;
        } else {
            p1 = JS_ToBigIntBuf(ctx, &buf1, op1);
            p2 = JS_ToBigIntBuf(ctx, &buf2, op2);
            val = js_bigint_cmp(ctx, p1, p2);
        }
    }

    switch(op) {
    case OP_lt:
        res = val < 0;
        break;
    case OP_lte:
        res = val <= 0;
        break;
    case OP_gt:
        res = val > 0;
        break;
    case OP_gte:
        res = val >= 0;
        break;
    case OP_eq:
        res = val == 0;
        break;
    default:
        abort();
    }
    return res;
 unordered:
    return false;
}

static int js_compare_primitives(JSContext *ctx, JSValue op1, JSValue op2, OPCodeEnum op)
{
    uint32_t tag1 = JS_VALUE_GET_NORM_TAG(op1), tag2 = JS_VALUE_GET_NORM_TAG(op2);
    int res;

    if (tag_is_string(tag1) && tag_is_string(tag2)) {
        if (tag1 == JS_TAG_STRING && tag2 == JS_TAG_STRING) {
            js_count_quietly(ctx, js_text_length(JS_VALUE_GET_STRING(op1)) / 256);
            res = js_string_compare(JS_VALUE_GET_STRING(op1),
                                    JS_VALUE_GET_STRING(op2));
        } else {
            js_count_quietly(ctx, js_steps_of_letters(string_rope_get_len(op1)));
            res = js_string_rope_compare(op1, op2, false);
        }
        switch(op) {
        case OP_lt:
            res = (res < 0);
            break;
        case OP_lte:
            res = (res <= 0);
            break;
        case OP_gt:
            res = (res > 0);
            break;
        default:
        case OP_gte:
            res = (res >= 0);
            break;
        }
        return res;
    }
    if (((tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT) && tag_is_string(tag2)) ||
        ((tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT) && tag_is_string(tag1))) {
        if (tag_is_string(tag1)) {
            op1 = js_string_to_compared_bigint(ctx, op1);
            if (JS_IsException(op1))
                return -1;
            res = !JS_VALUE_IS_NAN(op1) && js_compare_bigint(ctx, op, op1, op2);
            JS_FreeValue(ctx, op1);
        } else {
            op2 = js_string_to_compared_bigint(ctx, op2);
            if (JS_IsException(op2))
                return -1;
            res = !JS_VALUE_IS_NAN(op2) && js_compare_bigint(ctx, op, op1, op2);
            JS_FreeValue(ctx, op2);
        }
        return res;
    }
    if ((tag1 > JS_TAG_NULL && tag1 != JS_TAG_FLOAT64) ||
        (tag2 > JS_TAG_NULL && tag2 != JS_TAG_FLOAT64)) {
        op1 = JS_ToNumeric(ctx, op1);
        if (JS_IsException(op1))
            return -1;
        op2 = JS_ToNumeric(ctx, op2);
        if (JS_IsException(op2)) {
            JS_FreeValue(ctx, op1);
            return -1;
        }
        tag1 = JS_VALUE_GET_NORM_TAG(op1);
        tag2 = JS_VALUE_GET_NORM_TAG(op2);
        if (tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT ||
            tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT) {
            res = js_compare_bigint(ctx, op, op1, op2);
            JS_FreeValue(ctx, op1);
            JS_FreeValue(ctx, op2);
            return res;
        }
    }
    {
        const double d1 = tag1 == JS_TAG_FLOAT64 ? JS_VALUE_GET_FLOAT64(op1) : JS_VALUE_GET_INT_LIKE(op1);
        const double d2 = tag2 == JS_TAG_FLOAT64 ? JS_VALUE_GET_FLOAT64(op2) : JS_VALUE_GET_INT_LIKE(op2);
        switch(op) {
        case OP_lt:
            return d1 < d2;
        case OP_lte:
            return d1 <= d2;
        case OP_gt:
            return d1 > d2;
        default:
        case OP_gte:
            return d1 >= d2;
        }
    }
}

static int js_compare_objects_free(JSContext *ctx, JSValue left, JSValue right, OPCodeEnum op)
{
    if (js_primitive_pair_free(ctx, &left, &right, HINT_NUMBER))
        return -1;
    int result = js_compare_primitives(ctx, left, right, op);
    JS_FreeValue(ctx, left);
    JS_FreeValue(ctx, right);
    return result;
}

/// `OP_lt`, `OP_lte`, `OP_gt` and `OP_gte`: 1, 0, or -1 after an exception.
static __maybe_unused int js_compare_values(JSContext *ctx, JSValueConst left, JSValueConst right, OPCodeEnum op)
{
    if (JS_IsObject(left) || JS_IsObject(right))
        return js_compare_objects_free(ctx, js_dup(left), js_dup(right), op);
    return js_compare_primitives(ctx, unsafe_unconst(left), unsafe_unconst(right), op);
}

static no_inline __exception int js_relational_slow(JSContext *ctx, JSValue *sp, OPCodeEnum op)
{
    JSValue left = sp[-2], right = sp[-1];
    int result;
    if (JS_IsObject(left) || JS_IsObject(right)) {
        result = js_compare_objects_free(ctx, left, right, op);
    } else {
        result = js_compare_primitives(ctx, left, right, op);
        JS_FreeValue(ctx, left);
        JS_FreeValue(ctx, right);
    }
    if (unlikely(result < 0)) {
        sp[-2] = JS_UNDEFINED;
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-2] = js_bool(result);
    return 0;
}

static bool tag_is_number(uint32_t tag)
{
    return (tag == JS_TAG_INT ||
            tag == JS_TAG_FLOAT64 ||
            tag == JS_TAG_BIG_INT || tag == JS_TAG_SHORT_BIG_INT);
}

/// `left == right`: 1, 0, or -1 after an exception.
static int js_equal_values(JSContext *ctx, JSValueConst left, JSValueConst right)
{
    JSValue op1 = unsafe_unconst(left), op2 = unsafe_unconst(right);
    int res;
    uint32_t tag1, tag2;

 redo:
    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);
    if (tag_is_number(tag1) && tag_is_number(tag2)) {
        if (tag1 == JS_TAG_INT && tag2 == JS_TAG_INT) {
            res = JS_VALUE_GET_INT(op1) == JS_VALUE_GET_INT(op2);
        } else if ((tag1 == JS_TAG_FLOAT64 &&
                    (tag2 == JS_TAG_INT || tag2 == JS_TAG_FLOAT64)) ||
                   (tag2 == JS_TAG_FLOAT64 &&
                    (tag1 == JS_TAG_INT || tag1 == JS_TAG_FLOAT64))) {
            double d1, d2;
            if (tag1 == JS_TAG_FLOAT64) {
                d1 = JS_VALUE_GET_FLOAT64(op1);
            } else {
                d1 = JS_VALUE_GET_INT(op1);
            }
            if (tag2 == JS_TAG_FLOAT64) {
                d2 = JS_VALUE_GET_FLOAT64(op2);
            } else {
                d2 = JS_VALUE_GET_INT(op2);
            }
            res = (d1 == d2);
        } else {
            res = js_compare_bigint(ctx, OP_eq, op1, op2);
        }
    } else if (tag1 == tag2 || (tag_is_string(tag1) && tag_is_string(tag2))) {
        res = js_strict_eq2(ctx, op1, op2, JS_EQ_STRICT);
    } else if ((tag1 == JS_TAG_NULL && tag2 == JS_TAG_UNDEFINED) ||
               (tag2 == JS_TAG_NULL && tag1 == JS_TAG_UNDEFINED)) {
        res = true;
    } else if ((tag_is_string(tag1) && tag_is_number(tag2)) ||
               (tag_is_string(tag2) && tag_is_number(tag1))) {

        if (tag1 == JS_TAG_BIG_INT || tag1 == JS_TAG_SHORT_BIG_INT ||
            tag2 == JS_TAG_BIG_INT || tag2 == JS_TAG_SHORT_BIG_INT) {
            if (tag_is_string(tag1)) {
                op1 = js_string_to_compared_bigint(ctx, op1);
                if (JS_IsException(op1))
                    return -1;
                res = !JS_VALUE_IS_NAN(op1) && js_strict_eq(ctx, op1, op2);
                JS_FreeValue(ctx, op1);
            } else {
                op2 = js_string_to_compared_bigint(ctx, op2);
                if (JS_IsException(op2))
                    return -1;
                res = !JS_VALUE_IS_NAN(op2) && js_strict_eq(ctx, op1, op2);
                JS_FreeValue(ctx, op2);
            }
        } else {
            op1 = JS_ToNumeric(ctx, op1);
            if (JS_IsException(op1))
                return -1;
            op2 = JS_ToNumeric(ctx, op2);
            if (JS_IsException(op2)) {
                JS_FreeValue(ctx, op1);
                return -1;
            }
            res = js_strict_eq(ctx, op1, op2);
            JS_FreeValue(ctx, op1);
            JS_FreeValue(ctx, op2);
        }
    } else if (tag1 == JS_TAG_BOOL) {
        op1 = js_int32(JS_VALUE_GET_INT_LIKE(op1));
        goto redo;
    } else if (tag2 == JS_TAG_BOOL) {
        op2 = js_int32(JS_VALUE_GET_INT_LIKE(op2));
        goto redo;
    } else if ((tag1 == JS_TAG_OBJECT &&
                (tag_is_number(tag2) || tag_is_string(tag2) || tag2 == JS_TAG_SYMBOL)) ||
               (tag2 == JS_TAG_OBJECT &&
                (tag_is_number(tag1) || tag_is_string(tag1) || tag1 == JS_TAG_SYMBOL))) {
        op1 = JS_ToPrimitive(ctx, op1, HINT_NONE);
        if (JS_IsException(op1))
            return -1;
        op2 = JS_ToPrimitive(ctx, op2, HINT_NONE);
        if (JS_IsException(op2)) {
            JS_FreeValue(ctx, op1);
            return -1;
        }
        res = js_equal_values(ctx, op1, op2);
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
    } else {
        /* IsHTMLDDA object is equivalent to undefined for '==' and '!=' */
        if ((JS_IsHTMLDDA(ctx, op1) &&
             (tag2 == JS_TAG_NULL || tag2 == JS_TAG_UNDEFINED)) ||
            (JS_IsHTMLDDA(ctx, op2) &&
             (tag1 == JS_TAG_NULL || tag1 == JS_TAG_UNDEFINED))) {
            res = true;
        } else {
            res = false;
        }
    }
    return res;
}

static no_inline __exception int js_eq_slow(JSContext *ctx, JSValue *sp, bool is_neq)
{
    const int result = js_equal_values(ctx, sp[-2], sp[-1]);
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    if (unlikely(result < 0)) {
        sp[-2] = JS_UNDEFINED;
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-2] = js_bool(result ^ is_neq);
    return 0;
}

/// `left >>> right`.
static JSValue js_shr_free(JSContext *ctx, JSValue op1, JSValue op2)
{
    uint32_t v1, v2, r;

    if (js_numeric_pair_free(ctx, &op1, &op2))
        return JS_EXCEPTION;

    if (JS_VALUE_GET_TAG(op1) == JS_TAG_BIG_INT ||
        JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT ||
        JS_VALUE_GET_TAG(op2) == JS_TAG_BIG_INT ||
        JS_VALUE_GET_TAG(op2) == JS_TAG_SHORT_BIG_INT) {
        JS_ThrowTypeError(ctx, "BigInt operands are forbidden for >>>");
        JS_FreeValue(ctx, op1);
        JS_FreeValue(ctx, op2);
        return JS_EXCEPTION;
    }
    /* cannot give an exception */
    JS_ToUint32Free(ctx, &v1, op1);
    JS_ToUint32Free(ctx, &v2, op2);
    r = v1 >> (v2 & 0x1f);
    return js_uint32(r);
}

static inline __maybe_unused JSValue js_shr_values(JSContext *ctx, JSValueConst left, JSValueConst right)
{
    return js_shr_free(ctx, js_dup(left), js_dup(right));
}

static no_inline int js_shr_slow(JSContext *ctx, JSValue *sp)
{
    const JSValue result = js_shr_free(ctx, sp[-2], sp[-1]);
    if (unlikely(JS_IsException(result))) {
        sp[-2] = JS_UNDEFINED;
        sp[-1] = JS_UNDEFINED;
        return -1;
    }
    sp[-2] = result;
    return 0;
}

static bool js_strict_eq2(JSContext *ctx, JSValueConst op1, JSValueConst op2,
                          JSStrictEqModeEnum eq_mode)
{
    bool res;
    int tag1, tag2;
    double d1, d2;

    tag1 = JS_VALUE_GET_NORM_TAG(op1);
    tag2 = JS_VALUE_GET_NORM_TAG(op2);
    switch(tag1) {
    case JS_TAG_BOOL:
        if (tag1 != tag2) {
            res = false;
        } else {
            res = JS_VALUE_GET_INT(op1) == JS_VALUE_GET_INT(op2);
        }
        break;
    case JS_TAG_NULL:
    case JS_TAG_UNDEFINED:
        res = (tag1 == tag2);
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
        {
            if (!tag_is_string(tag2)) {
                res = false;
            } else if (tag1 == JS_TAG_STRING && tag2 == JS_TAG_STRING) {
                JSString *text1 = JS_VALUE_GET_STRING(op1), *text2 = JS_VALUE_GET_STRING(op2);
                res = js_text_length(text1) == js_text_length(text2);
                if (res) {
                    js_count_quietly(ctx, js_text_length(text1) / 256);
                    res = js_string_memcmp(text1, text2, js_text_length(text1)) == 0;
                }
            } else {
                js_count_quietly(ctx, js_steps_of_letters(string_rope_get_len(op1)));
                res = (js_string_rope_compare(op1, op2, true) == 0);
            }
        }
        break;
    case JS_TAG_SYMBOL:
        {
            JSAtomStruct *p1, *p2;
            if (tag1 != tag2) {
                res = false;
            } else {
                p1 = JS_VALUE_GET_PTR(op1);
                p2 = JS_VALUE_GET_PTR(op2);
                res = (p1 == p2);
            }
        }
        break;
    case JS_TAG_OBJECT:
        if (tag1 != tag2)
            res = false;
        else
            res = JS_VALUE_GET_OBJ(op1) == JS_VALUE_GET_OBJ(op2);
        break;
    case JS_TAG_INT:
        d1 = JS_VALUE_GET_INT(op1);
        if (tag2 == JS_TAG_INT) {
            d2 = JS_VALUE_GET_INT(op2);
            goto number_test;
        } else if (tag2 == JS_TAG_FLOAT64) {
            d2 = JS_VALUE_GET_FLOAT64(op2);
            goto number_test;
        } else {
            res = false;
        }
        break;
    case JS_TAG_FLOAT64:
        d1 = JS_VALUE_GET_FLOAT64(op1);
        if (tag2 == JS_TAG_FLOAT64) {
            d2 = JS_VALUE_GET_FLOAT64(op2);
        } else if (tag2 == JS_TAG_INT) {
            d2 = JS_VALUE_GET_INT(op2);
        } else {
            res = false;
            break;
        }
    number_test:
        if (unlikely(eq_mode >= JS_EQ_SAME_VALUE)) {
            JSFloat64Union u1, u2;
            /* NaN is not always normalized, so this test is necessary */
            if (isnan(d1) || isnan(d2)) {
                res = isnan(d1) == isnan(d2);
            } else if (eq_mode == JS_EQ_SAME_VALUE_ZERO) {
                res = (d1 == d2); /* +0 == -0 */
            } else {
                u1.d = d1;
                u2.d = d2;
                res = (u1.u64 == u2.u64); /* +0 != -0 */
            }
        } else {
            res = (d1 == d2); /* if NaN return false and +0 == -0 */
        }
        break;
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        {
            JSBigIntBuf buf1, buf2;
            JSBigInt *p1, *p2;

            if (tag2 != JS_TAG_SHORT_BIG_INT &&
                tag2 != JS_TAG_BIG_INT) {
                res = false;
                break;
            }

            if (JS_VALUE_GET_TAG(op1) == JS_TAG_SHORT_BIG_INT)
                p1 = js_bigint_set_short(&buf1, op1);
            else
                p1 = JS_VALUE_GET_PTR(op1);
            if (JS_VALUE_GET_TAG(op2) == JS_TAG_SHORT_BIG_INT)
                p2 = js_bigint_set_short(&buf2, op2);
            else
                p2 = JS_VALUE_GET_PTR(op2);
            res = (js_bigint_cmp(ctx, p1, p2) == 0);
        }
        break;
    default:
        res = false;
        break;
    }
    return res;
}

static bool js_strict_eq(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_strict_eq2(ctx, op1, op2, JS_EQ_STRICT);
}

static bool js_same_value(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_strict_eq2(ctx, op1, op2, JS_EQ_SAME_VALUE);
}

static bool js_same_value_zero(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_strict_eq2(ctx, op1, op2, JS_EQ_SAME_VALUE_ZERO);
}

static no_inline int js_strict_eq_slow(JSContext *ctx, JSValue *sp,
                                       bool is_neq)
{
    bool res;
    res = js_strict_eq(ctx, sp[-2], sp[-1]);
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-2] = js_bool(res ^ is_neq);
    return 0;
}

/// `key in object`: 1, 0, or -1 after an exception.
static int js_in_values(JSContext *ctx, JSValueConst key, JSValueConst object)
{
    JSAtom atom;
    int ret;

    if (JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT) {
        js_throw_invalid_right_side(ctx, object, "in", "is not an Object.");
        return -1;
    }
    atom = JS_ValueToAtom(ctx, key);
    if (unlikely(atom == JS_ATOM_NULL))
        return -1;
    ret = JS_HasProperty(ctx, object, atom);
    JS_FreeAtom(ctx, atom);
    return ret;
}

static __exception int js_operator_in(JSContext *ctx, JSValue *sp)
{
    const int result = js_in_values(ctx, sp[-2], sp[-1]);
    if (unlikely(result < 0))
        return -1;
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-2] = js_bool(result);
    return 0;
}

/// `#name in object`, where `name` is the private name or the method that carries the brand: 1, 0, or -1 after an exception.
static int js_private_in_values(JSContext *ctx, JSValueConst object, JSValueConst name)
{
    int ret;
    if (JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT) {
        js_throw_not_an_object_text(ctx, object, " is not an Object.");
        return -1;
    }
    if (JS_IsObject(name)) {
        /* method: use the brand */
        ret = JS_CheckBrand(ctx, object, name);
        if (ret < 0)
            return -1;
    } else {
        JSAtom atom;
        JSPlace place;
        /* field */
        atom = JS_ValueToAtom(ctx, name);
        if (unlikely(atom == JS_ATOM_NULL))
            return -1;
        ret = js_find_own(ctx, JS_VALUE_GET_OBJ(object), atom, &place);
        JS_FreeAtom(ctx, atom);
    }
    return ret;
}

static __exception int js_operator_private_in(JSContext *ctx, JSValue *sp)
{
    const int result = js_private_in_values(ctx, sp[-2], sp[-1]);
    if (unlikely(result < 0))
        return -1;
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-2] = js_bool(result);
    return 0;
}

static __exception int js_has_unscopable(JSContext *ctx, JSValueConst obj,
                                         JSAtom atom)
{
    JSValue arr, val;
    int ret;

    arr = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_unscopables);
    if (JS_IsException(arr))
        return -1;
    ret = 0;
    if (JS_IsObject(arr)) {
        val = JS_GetProperty(ctx, arr, atom);
        ret = JS_ToBoolFree(ctx, val);
    }
    JS_FreeValue(ctx, arr);
    return ret;
}

static __exception int js_operator_instanceof(JSContext *ctx, JSValue *sp)
{
    const int result = JS_IsInstanceOf(ctx, sp[-2], sp[-1]);
    if (unlikely(result < 0))
        return -1;
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-2] = js_bool(result);
    return 0;
}

static __exception int js_operator_typeof(JSContext *ctx, JSValueConst op1)
{
    JSAtom atom;
    uint32_t tag;

    tag = JS_VALUE_GET_NORM_TAG(op1);
    switch(tag) {
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        atom = JS_ATOM_bigint;
        break;
    case JS_TAG_INT:
    case JS_TAG_FLOAT64:
        atom = JS_ATOM_number;
        break;
    case JS_TAG_UNDEFINED:
        atom = JS_ATOM_undefined;
        break;
    case JS_TAG_BOOL:
        atom = JS_ATOM_boolean;
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
        atom = JS_ATOM_string;
        break;
    case JS_TAG_OBJECT:
        {
            if (unlikely(JS_IsHTMLDDA(ctx, op1)))
                atom = JS_ATOM_undefined;
            else if (JS_IsFunction(ctx, op1))
                atom = JS_ATOM_function;
            else
                goto obj_type;
        }
        break;
    case JS_TAG_NULL:
    obj_type:
        atom = JS_ATOM_object;
        break;
    case JS_TAG_SYMBOL:
        atom = JS_ATOM_symbol;
        break;
    default:
        atom = JS_ATOM_unknown;
        break;
    }
    return atom;
}

/// `delete object[key]`: 1, 0, or -1 after an exception.
static int js_delete_value(JSContext *ctx, JSValueConst object, JSValueConst key, int flags)
{
    JSAtom atom;
    int ret;

    if (unlikely(js_key_of_nothing(ctx, object, key)))
        return -1;
    atom = JS_ValueToAtom(ctx, key);
    if (unlikely(atom == JS_ATOM_NULL))
        return -1;
    ret = JS_DeleteProperty(ctx, object, atom, flags);
    JS_FreeAtom(ctx, atom);
    return ret;
}

static __exception int js_operator_delete(JSContext *ctx, JSValue *sp)
{
    const int result = js_delete_value(ctx, sp[-2], sp[-1], JS_PROP_THROW_STRICT);
    if (unlikely(result < 0))
        return -1;
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-2] = js_bool(result);
    return 0;
}

static JSValue js_throw_type_error(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    JSCode *b = js_function_code(this_val);
    if (!b || js_code_is(b, JSCodeFlag_strict) || !js_code_is(b, JSCodeFlag_prototype)) {
        return JS_ThrowTypeError(ctx, "invalid property access");
    }
    return JS_UNDEFINED;
}

static JSValue js_function_proto_fileName(JSContext *ctx,
                                          JSValueConst this_val)
{
    JSCode *b = js_function_code(this_val);
    if (b) {
        return JS_AtomToString(ctx, js_code_file(b));
    }
    return JS_UNDEFINED;
}

static JSValue js_function_proto_place(JSContext *ctx,
                                       JSValueConst this_val,
                                       int is_column)
{
    JSCode *b = js_function_code(this_val);
    if (b) {
        return js_int32(is_column ? js_code_column(b) : js_code_line(b));
    }
    return JS_UNDEFINED;
}

