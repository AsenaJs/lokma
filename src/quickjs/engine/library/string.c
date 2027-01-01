/* String */

static int js_string_get_own_property(JSContext *ctx,
                                      JSPropertyDescriptor *desc,
                                      JSValueConst obj, JSAtom prop)
{
    JSObject *p;
    JSString *p1;
    uint32_t idx, ch;

    /* This is a class exotic method: obj class_id is JS_CLASS_STRING */
    if (__JS_AtomIsTaggedInt(prop)) {
        p = JS_VALUE_GET_OBJ(obj);
        if (JS_VALUE_GET_TAG(WriteBarrier_get(&js_fields(p, object_data))) == JS_TAG_STRING) {
            p1 = JS_VALUE_GET_STRING(WriteBarrier_get(&js_fields(p, object_data)));
            idx = __JS_AtomToUInt32(prop);
            if (idx < js_text_length(p1)) {
                if (desc) {
                    ch = string_get(p1, idx);
                    desc->flags = JS_PROP_ENUMERABLE;
                    desc->value = js_new_string_char(ctx, ch);
                    desc->getter = JS_UNDEFINED;
                    desc->setter = JS_UNDEFINED;
                    if (JS_IsException(desc->value))
                        return -1;
                }
                return true;
            }
        }
    }
    return false;
}

static int js_string_define_own_property(JSContext *ctx,
                                         JSValueConst this_obj,
                                         JSAtom prop, JSValueConst val,
                                         JSValueConst getter,
                                         JSValueConst setter, int flags)
{
    uint32_t idx;
    JSObject *p;
    JSString *p1, *p2;

    if (__JS_AtomIsTaggedInt(prop)) {
        idx = __JS_AtomToUInt32(prop);
        p = JS_VALUE_GET_OBJ(this_obj);
        if (JS_VALUE_GET_TAG(WriteBarrier_get(&js_fields(p, object_data))) != JS_TAG_STRING)
            goto def;
        p1 = JS_VALUE_GET_STRING(WriteBarrier_get(&js_fields(p, object_data)));
        if (idx >= js_text_length(p1))
            goto def;
        if (!check_define_prop_flags(JS_PROP_ENUMERABLE, flags))
            goto fail;
        /* check that the same value is configured */
        if (flags & JS_PROP_HAS_VALUE) {
            if (JS_VALUE_GET_TAG(val) != JS_TAG_STRING)
                goto fail;
            p2 = JS_VALUE_GET_STRING(val);
            if (js_text_length(p2) != 1)
                goto fail;
            if (string_get(p1, idx) != string_get(p2, 0)) {
            fail:
                return JS_ThrowTypeErrorOrFalse(ctx, flags, "%s", js_refused_definition(JS_PROP_ENUMERABLE, flags));
            }
        }
        return true;
    } else {
    def:
        return JS_DefineProperty(ctx, this_obj, prop, val, getter, setter,
                                 flags | JS_PROP_NO_EXOTIC);
    }
}

static int js_string_delete_property(JSContext *ctx,
                                     JSValueConst obj, JSAtom prop)
{
    uint32_t idx;

    if (__JS_AtomIsTaggedInt(prop)) {
        idx = __JS_AtomToUInt32(prop);
        if (idx < js_string_obj_get_length(ctx, obj)) {
            return false;
        }
    }
    return true;
}

static const JSClassExoticMethods js_string_exotic_methods = {
    .get_own_property = js_string_get_own_property,
    .define_own_property = js_string_define_own_property,
    .delete_property = js_string_delete_property,
};

static JSValue js_string_constructor(JSContext *ctx, JSValueConst new_target,
                                     int argc, JSValueConst *argv)
{
    JSValue val, obj;
    if (argc == 0) {
        val = js_empty_string(ctx->rt);
    } else {
        if (JS_IsUndefined(new_target) && JS_IsSymbol(argv[0])) {
            JSAtomStruct *p = JS_VALUE_GET_PTR(argv[0]);
#ifdef LOKMA_CORE
            JSValue text = js_copy_symbol_text(ctx, p);
            val = JS_IsException(text) ? text : JS_ConcatString3(ctx, "Symbol(", text, ")");
#else
            val = js_wrap_text(ctx, "Symbol(", p, ")");
#endif
        } else {
            val = JS_ToString(ctx, argv[0]);
        }
        if (JS_IsException(val))
            return val;
    }
    if (!JS_IsUndefined(new_target)) {
        JSString *p1 = JS_VALUE_GET_STRING(val);

        obj = js_create_from_ctor(ctx, new_target, JS_CLASS_STRING);
        if (JS_IsException(obj)) {
            JS_FreeValue(ctx, val);
        } else {
            JS_SetObjectData(ctx, obj, val);
            if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_length, js_int32(js_text_length(p1)), 0) < 0) {
                JS_FreeValue(ctx, obj);
                return JS_EXCEPTION;
            }
        }
        return obj;
    } else {
        return val;
    }
}

static JSValue js_thisStringValue(JSContext *ctx, JSValueConst this_val)
{
    if (tag_is_string(JS_VALUE_GET_TAG(this_val)))
        return js_dup(this_val);

    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(this_val);
        if (js_class_of(p) == JS_CLASS_STRING) {
            if (JS_VALUE_GET_TAG(WriteBarrier_get(&js_fields(p, object_data))) == JS_TAG_STRING)
                return js_dup(WriteBarrier_get(&js_fields(p, object_data)));
        }
    }
    return JS_ThrowTypeError(ctx, "Type error");
}

static JSValue js_string_fromCharCode(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    int i;
    StringBuffer b_s, *b = &b_s;

    // shortcut for single argument common case
    if (argc == 1 && JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT) {
        uint16_t c16 = JS_VALUE_GET_INT(argv[0]);
        return js_new_string_char(ctx, c16);
    }

    string_buffer_init(ctx, b, argc);

    for(i = 0; i < argc; i++) {
        int32_t c;
        if (JS_ToInt32(ctx, &c, argv[i]) || string_buffer_putc16(b, c & 0xffff)) {
            string_buffer_free(b);
            return JS_EXCEPTION;
        }
    }
    return string_buffer_end(b);
}

static JSValue js_string_fromCodePoint(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    double d;
    int i, c;
    StringBuffer b_s, *b = NULL;

    // shortcut for single argument common case
    if (argc == 1 && JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT) {
        c = JS_VALUE_GET_INT(argv[0]);
        if (c < 0 || c > 0x10ffff)
            goto range_error;
        if (c <= 0xffff) {
            return js_new_string_char(ctx, c);
        } else {
            uint16_t c16[2];
            c16[0] = get_hi_surrogate(c);
            c16[1] = get_lo_surrogate(c);
            return js_new_string16_len(ctx, c16, 2);
        }
    }

    /* XXX: could pre-compute string length if all arguments are JS_TAG_INT */
    b = &b_s;
    if (string_buffer_init(ctx, b, argc))
        goto fail;
    for(i = 0; i < argc; i++) {
        if (JS_VALUE_GET_TAG(argv[i]) == JS_TAG_INT) {
            c = JS_VALUE_GET_INT(argv[i]);
            if (c < 0 || c > 0x10ffff)
                goto range_error;
        } else {
            if (JS_ToFloat64(ctx, &d, argv[i]))
                goto fail;
            if (!(d >= 0 && d <= 0x10ffff) || (c = (int)d) != d)
                goto range_error;
        }
        if (string_buffer_putc(b, c))
            goto fail;
    }
    return string_buffer_end(b);

 range_error:
    JS_ThrowRangeError(ctx, "invalid code point");
 fail:
    if (b) string_buffer_free(b);
    return JS_EXCEPTION;
}

static JSValue js_string_raw(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    // raw(temp,...a)
    JSValue cooked, val, raw;
    StringBuffer b_s, *b = &b_s;
    int64_t i, n;

    if (JS_IsNull(argv[0]) || JS_IsUndefined(argv[0]))
        return JS_ThrowTypeError(ctx, "String.raw requires template not be null or undefined");
    string_buffer_init(ctx, b, 0);
    raw = JS_UNDEFINED;
    cooked = JS_ToObject(ctx, argv[0]);
    if (JS_IsException(cooked))
        goto exception;
    raw = JS_ToObjectFree(ctx, JS_GetProperty(ctx, cooked, JS_ATOM_raw));
    if (JS_IsException(raw))
        goto exception;
    if (js_get_length64(ctx, &n, raw) < 0)
        goto exception;

    for (i = 0; i < n; i++) {
        if (js_poll_round(ctx, i))
            goto exception;
        val = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, raw, i));
        if (JS_IsException(val))
            goto exception;
        string_buffer_concat_value_free(b, val);
        if (i < n - 1 && i + 1 < argc) {
            if (string_buffer_concat_value(b, argv[i + 1]))
                goto exception;
        }
    }
    JS_FreeValue(ctx, cooked);
    JS_FreeValue(ctx, raw);
    return string_buffer_end(b);

exception:
    JS_FreeValue(ctx, cooked);
    JS_FreeValue(ctx, raw);
    string_buffer_free(b);
    return JS_EXCEPTION;
}

/* only used in test262 */
JSValue js_string_codePointRange(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    uint32_t start, end, i, n;
    StringBuffer b_s, *b = &b_s;

    if (JS_ToUint32(ctx, &start, argv[0]) ||
        JS_ToUint32(ctx, &end, argv[1]))
        return JS_EXCEPTION;
    end = min_uint32(end, 0x10ffff + 1);

    if (start > end) {
        start = end;
    }
    n = end - start;
    if (end > 0x10000) {
        n += end - max_uint32(start, 0x10000);
    }
    if (string_buffer_init2(ctx, b, n, end >= 0x100))
        return JS_EXCEPTION;
    for(i = start; i < end; i++) {
        string_buffer_putc(b, i);
    }
    return string_buffer_end(b);
}

static JSValue js_string_at(JSContext *ctx, JSValueConst this_val,
                            int argc, JSValueConst *argv)
{
    JSValue val, ret;
    JSString *p;
    int idx, c;

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_STRING(val);
    if (JS_ToInt32Sat(ctx, &idx, argv[0])) {
        JS_FreeValue(ctx, val);
        return JS_EXCEPTION;
    }
    if (idx < 0)
        idx = js_text_length(p) + idx;
    if (idx < 0 || idx >= js_text_length(p)) {
        ret = JS_UNDEFINED;
    } else {
        c = string_get(p, idx);
        ret = js_new_string_char(ctx, c);
    }
    JS_FreeValue(ctx, val);
    return ret;
}

static JSValue js_string_charCodeAt(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    JSValue val, ret;
    JSString *p;
    int idx, c;

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_STRING(val);
    if (JS_ToInt32Sat(ctx, &idx, argv[0])) {
        JS_FreeValue(ctx, val);
        return JS_EXCEPTION;
    }
    if (idx < 0 || idx >= js_text_length(p)) {
        ret = JS_NAN;
    } else {
        c = string_get(p, idx);
        ret = js_int32(c);
    }
    JS_FreeValue(ctx, val);
    return ret;
}

static JSValue js_string_charAt(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSValue val, ret;
    JSString *p;
    int idx, c;

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_STRING(val);
    if (JS_ToInt32Sat(ctx, &idx, argv[0])) {
        JS_FreeValue(ctx, val);
        return JS_EXCEPTION;
    }
    if (idx < 0 || idx >= js_text_length(p)) {
        ret = js_empty_string(ctx->rt);
    } else {
        c = string_get(p, idx);
        ret = js_new_string_char(ctx, c);
    }
    JS_FreeValue(ctx, val);
    return ret;
}

static JSValue js_string_codePointAt(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    JSValue val, ret;
    JSString *p;
    int idx, c;

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_STRING(val);
    if (JS_ToInt32Sat(ctx, &idx, argv[0])) {
        JS_FreeValue(ctx, val);
        return JS_EXCEPTION;
    }
    if (idx < 0 || idx >= js_text_length(p)) {
        ret = JS_UNDEFINED;
    } else {
        c = string_getc(p, &idx);
        ret = js_int32(c);
    }
    JS_FreeValue(ctx, val);
    return ret;
}

static JSValue js_string_concat(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    int i, is_wide_char;
    JSString *p, *q;
    int64_t len;
    uint32_t n;
    JSValue r;
    char *d;

    if (JS_TAG_STRING != JS_VALUE_GET_TAG(this_val))
        goto slow_path;
    p = JS_VALUE_GET_STRING(this_val);
    len = js_text_length(p);
    is_wide_char = js_text_is_wide(p);
    if (len > JS_STRING_ROPE_SHORT2_LEN)
        goto slow_path;
    for (i = 0; i < argc; i++) {
        if (JS_TAG_STRING != JS_VALUE_GET_TAG(argv[i]))
            goto slow_path;
        p = JS_VALUE_GET_STRING(argv[i]);
        if ((js_text_is_wide(p) ^ is_wide_char) || js_text_length(p) > JS_STRING_ROPE_SHORT2_LEN)
            goto slow_path;
        len += js_text_length(p);
    }
    if (len > INT_MAX>>is_wide_char)
        return JS_ThrowOutOfMemory(ctx);
    p = JS_VALUE_GET_STRING(this_val);
    if (js_text_length(p) == len)
        return js_dup(this_val);
    q = js_alloc_string(ctx, len, is_wide_char);
    if (!q)
        return JS_EXCEPTION;
    d = strv(q);
    n = js_text_length(p) << is_wide_char;
    memcpy(d, strv(p), n);
    d += n;
    for (i = 0; i < argc; i++) {
        p = JS_VALUE_GET_STRING(argv[i]);
        n = js_text_length(p) << is_wide_char;
        memcpy(d, strv(p), n);
        d += n;
    }
    if (!is_wide_char)
        *d = '\0';
    return JS_MKPTR(JS_TAG_STRING, q);
slow_path:
    r = JS_VALUE_GET_TAG(this_val) == JS_TAG_STRING_ROPE ? js_dup(this_val) : js_to_string_receiver(ctx, this_val);
    for (i = 0; i < argc; i++) {
        if (JS_IsException(r))
            break;
        r = JS_ConcatString(ctx, r, js_dup(argv[i]));
    }
    return r;
}

static int string_cmp(JSString *p1, JSString *p2, int x1, int x2, int len)
{
    int i, c1, c2;
    if (!js_text_is_wide(p1) && !js_text_is_wide(p2))
        return memcmp(str8(p1) + x1, str8(p2) + x2, len);
    for (i = 0; i < len; i++) {
        if ((c1 = string_get(p1, x1 + i)) != (c2 = string_get(p2, x2 + i)))
            return c1 - c2;
    }
    return 0;
}

/// The start of `p2` against `p1` at `x1`, for a function that makes this one comparison.
static inline int js_string_cmp_counted(JSContext *ctx, JSString *p1, JSString *p2, int x1, int len)
{
    js_count_steps(ctx->rt, js_text_is_wide(p1) || js_text_is_wide(p2) ? js_steps_of_letters(len) : js_steps_of_bytes(len));
    return string_cmp(p1, p2, x1, 0, len);
}

static int string_indexof_char(JSString *p, int c, int from)
{
    /* assuming 0 <= from <= p->len */
    int i, len = js_text_length(p);
    if (js_text_is_wide(p)) {
        for (i = from; i < len; i++) {
            if (str16(p)[i] == c)
                return i;
        }
    } else {
        if ((c & ~0xff) == 0 && from < len) {
            const uint8_t *q = memchr(str8(p) + from, c, len - from);
            if (q)
                return q - str8(p);
        }
    }
    return -1;
}

static int string_indexof(JSString *p1, JSString *p2, int from)
{
    /* assuming 0 <= from <= p1->len */
    int c, i, j, len1 = js_text_length(p1), len2 = js_text_length(p2);
    if (len2 == 0)
        return from;
    if (len2 == 1)
        return string_indexof_char(p1, string_get(p2, 0), from);
    for (i = from, c = string_get(p2, 0); i + len2 <= len1; i = j + 1) {
        j = string_indexof_char(p1, c, i);
        if (j < 0 || j + len2 > len1)
            break;
        if (!string_cmp(p1, p2, j + 1, 1, len2 - 1))
            return j;
    }
    return -1;
}

/// string_indexof() in a long text, which can be stopped: -2 then. Each place where the search begins to compare counts by the length of what is
/// looked for.
static no_inline __attribute__((cold)) int js_long_indexof(JSContext *ctx, JSString *p1, JSString *p2, int from)
{
    int first, at, len1 = js_text_length(p1), len2 = js_text_length(p2);
    uint32_t tries = 0;

    if (len2 < 2) {
        at = string_indexof(p1, p2, from);
        first = ((at < 0 ? len1 : at) - from) / 256;
        return unlikely(first > 0) && js_poll_work(ctx, first) ? -2 : at;
    }
    first = string_get(p2, 0);
    for (; from + len2 <= len1; from = at + 1) {
        at = string_indexof_char(p1, first, from);
        if (at < 0)
            return js_poll_work(ctx, (len1 - from) / 256) ? -2 : -1;
        if (at + len2 > len1)
            return js_poll_work(ctx, (at - from) / 256) ? -2 : -1;
        if (js_poll_work(ctx, 1 + (at - from) / 256 + len2 / 256) || js_poll_round(ctx, ++tries))
            return -2;
        if (!string_cmp(p1, p2, at + 1, 1, len2 - 1))
            return at;
    }
    return -1;
}

/// string_indexof() for the methods of a script. -2: the host wants a stop.
static inline int js_string_indexof(JSContext *ctx, JSString *p1, JSString *p2, int from)
{
    return likely(js_text_length(p1) - from < JS_LONG_TEXT) ? string_indexof(p1, p2, from) : js_long_indexof(ctx, p1, p2, from);
}

static int64_t string_advance_index(JSString *p, int64_t index, bool unicode)
{
    if (!unicode || index >= js_text_length(p) || !js_text_is_wide(p)) {
        index++;
    } else {
        int index32 = (int)index;
        string_getc(p, &index32);
        index = index32;
    }
    return index;
}

static JSValue js_string_isWellFormed(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    JSValue str;
    JSValue ret;
    JSString *p;
    uint32_t c, i, n, letter = 0;

    ret = JS_TRUE;
    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return JS_EXCEPTION;

    p = JS_VALUE_GET_STRING(str);
    if (js_poll_work(ctx, js_text_length(p) / 16)) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    if (!js_text_is_wide(p) || js_text_length(p) == 0)
        goto done; // by definition well-formed

    for (i = 0, n = js_text_length(p); i < n; i++) {
        if (js_poll_letter(ctx, letter++)) {
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
        c = str16(p)[i];
        if (!is_surrogate(c))
            continue;
        if (is_lo_surrogate(c) || i + 1 == n)
            break;
        c = str16(p)[++i];
        if (!is_lo_surrogate(c))
            break;
    }

    if (i < n)
        ret = JS_FALSE;

done:
    JS_FreeValue(ctx, str);
    return ret;
}

static JSValue js_string_toWellFormed(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    JSValue str;
    JSValue ret;
    JSString *p;
    uint32_t c, i, n, letter = 0;

    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return JS_EXCEPTION;

    p = JS_VALUE_GET_STRING(str);
    if (!js_text_is_wide(p) || js_text_length(p) == 0)
        return str; // by definition well-formed

    // TODO(bnoordhuis) don't clone when input is well-formed
    ret = js_new_string16_len(ctx, str16(p), js_text_length(p));
    JS_FreeValue(ctx, str);
    if (JS_IsException(ret))
        return JS_EXCEPTION;

    p = JS_VALUE_GET_STRING(ret);
    for (i = 0, n = js_text_length(p); i < n; i++) {
        if (js_poll_letter(ctx, letter++)) {
            JS_FreeValue(ctx, ret);
            return JS_EXCEPTION;
        }
        c = str16(p)[i];
        if (!is_surrogate(c))
            continue;
        if (is_lo_surrogate(c) || i + 1 == n) {
            str16(p)[i] = 0xFFFD;
            continue;
        }
        c = str16(p)[++i];
        if (!is_lo_surrogate(c))
            str16(p)[--i] = 0xFFFD;
    }

    return ret;
}

/// Two texts without a rope. Turning them into texts gives them back and runs nothing, and the caller holds both of them.
static inline bool js_are_flat(JSValueConst a, JSValueConst b)
{
    return JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING;
}

static inline int js_place_in(int place, int len)
{
    return place < 0 ? 0 : min_int(place, len);
}

static JSValue js_string_indexOf(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv, int lastIndexOf)
{
    JSValue str, v;
    int i, len, v_len, pos, start, stop, ret, inc;
    JSString *p;
    JSString *p1;

    if (!lastIndexOf && js_are_flat(this_val, argv[0]) && (argc < 2 || JS_VALUE_GET_TAG(argv[1]) == JS_TAG_INT)) {
        p = JS_VALUE_GET_STRING(this_val);
        pos = argc < 2 ? 0 : js_place_in(JS_VALUE_GET_INT(argv[1]), js_text_length(p));
        int found = js_string_indexof(ctx, p, JS_VALUE_GET_STRING(argv[0]), pos);
        return found == -2 ? JS_EXCEPTION : js_int32(found);
    }
    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    v = JS_ToString(ctx, argv[0]);
    if (JS_IsException(v))
        goto fail;
    p = JS_VALUE_GET_STRING(str);
    p1 = JS_VALUE_GET_STRING(v);
    len = js_text_length(p);
    v_len = js_text_length(p1);
    if (lastIndexOf) {
        pos = len - v_len;
        if (argc > 1) {
            double d;
            if (JS_ToFloat64(ctx, &d, argv[1]))
                goto fail;
            if (!isnan(d)) {
                if (d <= 0)
                    pos = 0;
                else if (d < pos)
                    pos = d;
            }
        }
        start = pos;
        stop = 0;
        inc = -1;
    } else {
        pos = 0;
        if (argc > 1) {
            if (JS_ToInt32Clamp(ctx, &pos, argv[1], 0, len, 0))
                goto fail;
        }
        start = pos;
        stop = len - v_len;
        inc = 1;
    }
    ret = -1;
    if (inc > 0) {
        if (len >= v_len && start <= stop)
            ret = js_string_indexof(ctx, p, p1, start);
        if (ret == -2)
            goto fail;
    } else if (len >= v_len && inc * (stop - start) >= 0) {
        for (i = start;; i += inc) {
            if (js_poll_work(ctx, 1 + v_len / 256) || js_poll_round(ctx, start - i))
                goto fail;
            if (!string_cmp(p, p1, i, 0, v_len)) {
                ret = i;
                break;
            }
            if (i == stop)
                break;
        }
    }
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, v);
    return js_int32(ret);

fail:
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, v);
    return JS_EXCEPTION;
}

/* return < 0 if exception or true/false */
static int js_is_regexp(JSContext *ctx, JSValueConst obj);

static JSValue js_string_includes(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv, int magic)
{
    JSValue str, v = JS_UNDEFINED;
    int len, v_len, pos, start, stop, ret;
    JSString *p;
    JSString *p1;

    if (magic < 2 && js_are_flat(this_val, argv[0]) && (argc < 2 || JS_VALUE_GET_TAG(argv[1]) == JS_TAG_INT)) {
        p = JS_VALUE_GET_STRING(this_val);
        p1 = JS_VALUE_GET_STRING(argv[0]);
        pos = argc < 2 ? 0 : js_place_in(JS_VALUE_GET_INT(argv[1]), js_text_length(p));
        if (magic == 0) {
            int found = js_string_indexof(ctx, p, p1, pos);
            return found == -2 ? JS_EXCEPTION : js_bool(found >= 0);
        }
        return js_bool(js_text_length(p1) <= js_text_length(p) - pos && !js_string_cmp_counted(ctx, p, p1, pos, js_text_length(p1)));
    }
    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    ret = js_is_regexp(ctx, argv[0]);
    if (ret) {
        if (ret > 0)
            JS_ThrowTypeError(ctx, "Argument to String.prototype.%s cannot be a RegExp",
                              magic == 0 ? "includes" : magic == 1 ? "startsWith" : "endsWith");
        goto fail;
    }
    v = JS_ToString(ctx, argv[0]);
    if (JS_IsException(v))
        goto fail;
    p = JS_VALUE_GET_STRING(str);
    p1 = JS_VALUE_GET_STRING(v);
    len = js_text_length(p);
    v_len = js_text_length(p1);
    pos = (magic == 2) ? len : 0;
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (JS_ToInt32Clamp(ctx, &pos, argv[1], 0, len, 0))
            goto fail;
    }
    len -= v_len;
    ret = 0;
    if (magic == 0) {
        start = pos;
        stop = len;
    } else {
        if (magic == 1) {
            if (pos > len)
                goto done;
        } else {
            pos -= v_len;
        }
        start = stop = pos;
    }
    if (start >= 0 && start <= stop) {
        if (magic == 0) {
            ret = js_string_indexof(ctx, p, p1, start);
            if (ret == -2)
                goto fail;
            ret = ret >= 0;
        } else
            ret = !js_string_cmp_counted(ctx, p, p1, start, v_len);
    }
 done:
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, v);
    return js_bool(ret);

fail:
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, v);
    return JS_EXCEPTION;
}

static int check_regexp_g_flag(JSContext *ctx, JSValueConst regexp)
{
    int ret;
    JSValue flags;

    ret = js_is_regexp(ctx, regexp);
    if (ret < 0)
        return -1;
    if (ret) {
        flags = JS_GetProperty(ctx, regexp, JS_ATOM_flags);
        if (JS_IsException(flags))
            return -1;
        if (JS_IsUndefined(flags) || JS_IsNull(flags)) {
            js_throw_in_builtin(ctx, "String.prototype", "argument must not be a non-global regular expression");
            return -1;
        }
        flags = JS_ToStringFree(ctx, flags);
        if (JS_IsException(flags))
            return -1;
        ret = string_indexof_char(JS_VALUE_GET_STRING(flags), 'g', 0);
        JS_FreeValue(ctx, flags);
        if (ret < 0) {
            js_throw_in_builtin(ctx, "String.prototype", "argument must not be a non-global regular expression");
            return -1;
        }
    }
    return 0;
}

static JSValue js_string_match(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv, int atom)
{
    // match(rx), search(rx), matchAll(rx)
    // atom is JS_ATOM_Symbol_match, JS_ATOM_Symbol_search, or JS_ATOM_Symbol_matchAll
    JSValueConst O = this_val, regexp = argv[0], args[2];
    JSValue matcher, S, rx, result, str;
    int args_len;

    if (JS_IsUndefined(O) || JS_IsNull(O))
        return js_throw_in_builtin(ctx, "String.prototype", atom == JS_ATOM_Symbol_matchAll ? "requires |this| not to be null nor undefined"
                                                                                         : "requires that |this| not be null or undefined");

    if (JS_IsObject(regexp)) {
        matcher = JS_GetProperty(ctx, regexp, atom);
        if (JS_IsException(matcher))
            return JS_EXCEPTION;
        if (atom == JS_ATOM_Symbol_matchAll) {
            if (check_regexp_g_flag(ctx, regexp) < 0) {
                JS_FreeValue(ctx, matcher);
                return JS_EXCEPTION;
            }
        }
        if (!JS_IsUndefined(matcher) && !JS_IsNull(matcher)) {
            return JS_CallFree(ctx, matcher, regexp, 1, &O);
        }
    }
    S = JS_ToString(ctx, O);
    if (JS_IsException(S))
        return JS_EXCEPTION;
    args_len = 1;
    args[0] = regexp;
    str = JS_UNDEFINED;
    if (atom == JS_ATOM_Symbol_matchAll) {
        str = js_new_string8(ctx, "g");
        if (JS_IsException(str))
            goto fail;
        args[args_len++] = str;
    }
    if (JS_IsNull(ctx->regexp_ctor))
        rx = JS_ThrowTypeError(ctx, "RegExp was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=g:RegExp");
    else
        rx = JS_CallConstructor(ctx, ctx->regexp_ctor, args_len, args);
    JS_FreeValue(ctx, str);
    if (JS_IsException(rx)) {
    fail:
        JS_FreeValue(ctx, S);
        return JS_EXCEPTION;
    }
    result = JS_InvokeFree(ctx, rx, atom, 1, vc(&S));
    JS_FreeValue(ctx, S);
    return result;
}

static JSValue js_string___GetSubstitution(JSContext *ctx, JSValueConst this_val,
                                           int argc, JSValueConst *argv)
{
    // GetSubstitution(matched, str, position, captures, namedCaptures, rep)
    JSValueConst matched, str, captures, namedCaptures, rep;
    JSValue capture, name, s;
    uint32_t position, len, matched_len, captures_len;
    int i, j, j0, k, k1;
    int c, c1;
    StringBuffer b_s, *b = &b_s;
    JSString *sp, *rp;

    matched = argv[0];
    str = argv[1];
    captures = argv[3];
    namedCaptures = argv[4];
    rep = argv[5];

    if (!JS_IsString(rep) || !JS_IsString(str))
        return JS_ThrowTypeError(ctx, "not a string");

    sp = JS_VALUE_GET_STRING(str);
    rp = JS_VALUE_GET_STRING(rep);

    string_buffer_init(ctx, b, 0);

    captures_len = 0;
    if (!JS_IsUndefined(captures)) {
        if (js_get_length32(ctx, &captures_len, captures))
            goto exception;
    }
    if (js_get_length32(ctx, &matched_len, matched))
        goto exception;
    if (JS_ToUint32(ctx, &position, argv[2]) < 0)
        goto exception;

    len = js_text_length(rp);
    i = 0;
    for(;;) {
        j = string_indexof_char(rp, '$', i);
        if (j < 0 || j + 1 >= len)
            break;
        string_buffer_concat(b, rp, i, j);
        j0 = j++;
        c = string_get(rp, j++);
        if (c == '$') {
            string_buffer_putc8(b, '$');
        } else if (c == '&') {
            if (string_buffer_concat_value(b, matched))
                goto exception;
        } else if (c == '`') {
            string_buffer_concat(b, sp, 0, position);
        } else if (c == '\'') {
            string_buffer_concat(b, sp, position + matched_len, js_text_length(sp));
        } else if (c >= '0' && c <= '9') {
            k = c - '0';
            if (j < len) {
                c1 = string_get(rp, j);
                if (c1 >= '0' && c1 <= '9') {
                    /* This behavior is specified in ES6 and refined in ECMA 2019 */
                    /* ECMA 2019 does not have the extra test, but
                       Test262 S15.5.4.11_A3_T1..3 require this behavior */
                    k1 = k * 10 + c1 - '0';
                    if (k1 >= 1 && k1 < captures_len) {
                        k = k1;
                        j++;
                    }
                }
            }
            if (k >= 1 && k < captures_len) {
                s = JS_GetPropertyInt64(ctx, captures, k);
                if (JS_IsException(s))
                    goto exception;
                if (!JS_IsUndefined(s)) {
                    if (string_buffer_concat_value_free(b, s))
                        goto exception;
                }
            } else {
                goto norep;
            }
        } else if (c == '<' && !JS_IsUndefined(namedCaptures)) {
            k = string_indexof_char(rp, '>', j);
            if (k < 0)
                goto norep;
            name = js_sub_string(ctx, rp, j, k);
            if (JS_IsException(name))
                goto exception;
            capture = JS_GetPropertyValue(ctx, namedCaptures, name);
            if (JS_IsException(capture))
                goto exception;
            if (!JS_IsUndefined(capture)) {
                if (string_buffer_concat_value_free(b, capture))
                    goto exception;
            }
            j = k + 1;
        } else {
        norep:
            string_buffer_concat(b, rp, j0, j);
        }
        i = j;
    }
    string_buffer_concat(b, rp, i, js_text_length(rp));
    return string_buffer_end(b);
exception:
    string_buffer_free(b);
    return JS_EXCEPTION;
}

static JSValue js_regexp_replace_plain(JSContext *ctx, JSValueConst text, JSValueConst rx, JSValueConst by);
static bool js_regexp_has_plain_match(JSObject *p);

static JSValue js_string_replace_usual(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int is_replaceAll);

static JSValue js_string_replace(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv,
                                 int is_replaceAll)
{
    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_STRING && JS_VALUE_GET_TAG(argv[0]) == JS_TAG_OBJECT
        && js_class_of(JS_VALUE_GET_OBJ(argv[0])) == JS_CLASS_REGEXP
        && JS_VALUE_GET_TAG(argv[1]) == JS_TAG_STRING && (!is_replaceAll || js_regexp_has_plain_match(JS_VALUE_GET_OBJ(argv[0])))) {
        JSValue replaced = js_regexp_replace_plain(ctx, this_val, argv[0], argv[1]);
        if (!JS_IsUninitialized(replaced))
            return replaced;
    }
    return js_string_replace_usual(ctx, this_val, argc, argv, is_replaceAll);
}

static no_inline JSValue js_string_replace_usual(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int is_replaceAll)
{
    // replace(rx, rep)
    JSValueConst O = this_val, searchValue = argv[0], replaceValue = argv[1];
    JSValueConst args[6];
    JSValue str, search_str, replaceValue_str, repl_str;
    JSString *sp, *searchp;
    StringBuffer b_s, *b = &b_s;
    int pos, functionalReplace, endOfLastMatch;
    bool is_first;

    if (JS_IsUndefined(O) || JS_IsNull(O))
        return js_throw_in_builtin(ctx, "String.prototype", is_replaceAll ? "requires |this| not to be null nor undefined"
                                                                         : "requires that |this| not be null or undefined");

    search_str = JS_UNDEFINED;
    replaceValue_str = JS_UNDEFINED;
    repl_str = JS_UNDEFINED;

    if (JS_IsObject(searchValue)) {
        JSValue replacer;
        if (is_replaceAll) {
            if (check_regexp_g_flag(ctx, searchValue) < 0)
                return JS_EXCEPTION;
        }
        replacer = JS_GetProperty(ctx, searchValue, JS_ATOM_Symbol_replace);
        if (JS_IsException(replacer))
            return JS_EXCEPTION;
        if (!JS_IsUndefined(replacer) && !JS_IsNull(replacer)) {
            args[0] = O;
            args[1] = replaceValue;
            return JS_CallFree(ctx, replacer, searchValue, 2, args);
        }
    }
    string_buffer_init(ctx, b, 0);

    str = JS_ToString(ctx, O);
    if (JS_IsException(str))
        goto exception;
    search_str = JS_ToString(ctx, searchValue);
    if (JS_IsException(search_str))
        goto exception;
    functionalReplace = JS_IsFunction(ctx, replaceValue);
    if (!functionalReplace) {
        replaceValue_str = JS_ToString(ctx, replaceValue);
        if (JS_IsException(replaceValue_str))
            goto exception;
    }

    sp = JS_VALUE_GET_STRING(str);
    searchp = JS_VALUE_GET_STRING(search_str);
    endOfLastMatch = 0;
    is_first = true;
    uint32_t found = 0;
    for(;;) {
        if (unlikely(js_text_length(searchp) == 0)) {
            if (is_first)
                pos = 0;
            else if (endOfLastMatch >= js_text_length(sp))
                pos = -1;
            else
                pos = endOfLastMatch + 1;
        } else {
            pos = js_string_indexof(ctx, sp, searchp, endOfLastMatch);
        }
        if (unlikely(pos == -2) || js_poll_round(ctx, found++)) {
            string_buffer_free(b);
            JS_FreeValue(ctx, search_str);
            JS_FreeValue(ctx, replaceValue_str);
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
        if (pos < 0) {
            if (is_first) {
                string_buffer_free(b);
                JS_FreeValue(ctx, search_str);
                JS_FreeValue(ctx, replaceValue_str);
                return str;
            } else {
                break;
            }
        }
        if (functionalReplace) {
            args[0] = search_str;
            args[1] = js_int32(pos);
            args[2] = str;
            repl_str = JS_ToStringFree(ctx, JS_Call(ctx, replaceValue, JS_UNDEFINED, 3, args));
        } else {
            args[0] = search_str;
            args[1] = str;
            args[2] = js_int32(pos);
            args[3] = JS_UNDEFINED;
            args[4] = JS_UNDEFINED;
            args[5] = replaceValue_str;
            repl_str = js_string___GetSubstitution(ctx, JS_UNDEFINED, 6, args);
        }
        if (JS_IsException(repl_str))
            goto exception;

        string_buffer_concat(b, sp, endOfLastMatch, pos);
        string_buffer_concat_value_free(b, repl_str);
        endOfLastMatch = pos + js_text_length(searchp);
        is_first = false;
        if (!is_replaceAll)
            break;
    }
    string_buffer_concat(b, sp, endOfLastMatch, js_text_length(sp));
    JS_FreeValue(ctx, search_str);
    JS_FreeValue(ctx, replaceValue_str);
    JS_FreeValue(ctx, str);
    return string_buffer_end(b);

exception:
    string_buffer_free(b);
    JS_FreeValue(ctx, search_str);
    JS_FreeValue(ctx, replaceValue_str);
    JS_FreeValue(ctx, str);
    return JS_EXCEPTION;
}

static JSValue js_string_split(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    // split(sep, limit)
    JSValueConst O = this_val, separator = argv[0], limit = argv[1];
    JSValueConst args[2];
    JSValue S, A, R, T;
    uint32_t lim, lengthA;
    int64_t p, q, s, r, e;
    JSString *sp, *rp;

    if (JS_IsUndefined(O) || JS_IsNull(O))
        return js_throw_in_builtin(ctx, "String.prototype", "requires that |this| not be null or undefined");

    S = JS_UNDEFINED;
    A = JS_UNDEFINED;
    R = JS_UNDEFINED;

    if (JS_IsObject(separator)) {
        JSValue splitter;
        splitter = JS_GetProperty(ctx, separator, JS_ATOM_Symbol_split);
        if (JS_IsException(splitter))
            return JS_EXCEPTION;
        if (!JS_IsUndefined(splitter) && !JS_IsNull(splitter)) {
            args[0] = O;
            args[1] = limit;
            return JS_CallFree(ctx, splitter, separator, 2, args);
        }
    }
    S = JS_ToString(ctx, O);
    if (JS_IsException(S))
        goto exception;
    A = JS_NewArray(ctx);
    if (JS_IsException(A))
        goto exception;
    lengthA = 0;
    if (JS_IsUndefined(limit)) {
        lim = 0xffffffff;
    } else {
        if (JS_ToUint32(ctx, &lim, limit) < 0)
            goto exception;
    }
    sp = JS_VALUE_GET_STRING(S);
    s = js_text_length(sp);
    R = JS_ToString(ctx, separator);
    if (JS_IsException(R))
        goto exception;
    rp = JS_VALUE_GET_STRING(R);
    r = js_text_length(rp);
    p = 0;
    if (lim == 0)
        goto done;
    if (JS_IsUndefined(separator))
        goto add_tail;
    if (s == 0) {
        if (r != 0)
            goto add_tail;
        goto done;
    }
    q = p;
    for (q = p; (q += !r) <= s - r - !r; q = p = e + r) {
        e = js_poll_round(ctx, lengthA) ? -2 : js_string_indexof(ctx, sp, rp, q);
        if (e == -2)
            goto exception;
        if (e < 0)
            break;
        T = js_sub_string(ctx, sp, p, e);
        if (JS_IsException(T))
            goto exception;
        if (JS_CreateDataPropertyUint32(ctx, A, lengthA++, T, 0) < 0)
            goto exception;
        if (lengthA == lim)
            goto done;
    }
add_tail:
    T = js_sub_string(ctx, sp, p, s);
    if (JS_IsException(T))
        goto exception;
    if (JS_CreateDataPropertyUint32(ctx, A, lengthA++, T,0 ) < 0)
        goto exception;
done:
    JS_FreeValue(ctx, S);
    JS_FreeValue(ctx, R);
    return A;

exception:
    JS_FreeValue(ctx, A);
    JS_FreeValue(ctx, S);
    JS_FreeValue(ctx, R);
    return JS_EXCEPTION;
}

static JSValue js_string_substring(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    JSValue str, ret;
    int a, b, start, end;
    JSString *p;

    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    p = JS_VALUE_GET_STRING(str);
    if (JS_ToInt32Clamp(ctx, &a, argv[0], 0, js_text_length(p), 0)) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    b = js_text_length(p);
    if (!JS_IsUndefined(argv[1])) {
        if (JS_ToInt32Clamp(ctx, &b, argv[1], 0, js_text_length(p), 0)) {
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
    }
    if (a < b) {
        start = a;
        end = b;
    } else {
        start = b;
        end = a;
    }
    ret = js_sub_string(ctx, p, start, end);
    JS_FreeValue(ctx, str);
    return ret;
}

static JSValue js_string_substr(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSValue str, ret;
    int a, len, n;
    JSString *p;

    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    p = JS_VALUE_GET_STRING(str);
    len = js_text_length(p);
    if (JS_ToInt32Clamp(ctx, &a, argv[0], 0, len, len)) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    n = len - a;
    if (!JS_IsUndefined(argv[1])) {
        if (JS_ToInt32Clamp(ctx, &n, argv[1], 0, len - a, 0)) {
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
    }
    ret = js_sub_string(ctx, p, a, a + n);
    JS_FreeValue(ctx, str);
    return ret;
}

static JSValue js_string_slice(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    JSValue str, ret;
    int len, start, end;
    JSString *p;

    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_STRING && JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT
        && (JS_VALUE_GET_TAG(argv[1]) == JS_TAG_INT || JS_IsUndefined(argv[1]))) {
        p = JS_VALUE_GET_STRING(this_val);
        len = js_text_length(p);
        start = JS_VALUE_GET_INT(argv[0]);
        end = JS_IsUndefined(argv[1]) ? len : JS_VALUE_GET_INT(argv[1]);
        start = js_place_in(start < 0 ? start + len : start, len);
        end = js_place_in(end < 0 ? end + len : end, len);
        return js_sub_string(ctx, p, start, max_int(end, start));
    }
    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    p = JS_VALUE_GET_STRING(str);
    len = js_text_length(p);
    if (JS_ToInt32Clamp(ctx, &start, argv[0], 0, len, len)) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    end = len;
    if (!JS_IsUndefined(argv[1])) {
        if (JS_ToInt32Clamp(ctx, &end, argv[1], 0, len, len)) {
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
    }
    ret = js_sub_string(ctx, p, start, max_int(end, start));
    JS_FreeValue(ctx, str);
    return ret;
}

static JSValue js_string_pad(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv, int padEnd)
{
    JSValue str, v = JS_UNDEFINED;
    StringBuffer b_s, *b = &b_s;
    JSString *p, *p1 = NULL;
    int n, len, c = ' ';

    str = js_to_string_receiver(ctx, this_val);
    if (JS_IsException(str))
        goto fail1;
    if (JS_ToInt32Sat(ctx, &n, argv[0]))
        goto fail2;
    p = JS_VALUE_GET_STRING(str);
    len = js_text_length(p);
    if (len >= n)
        return str;
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        v = JS_ToString(ctx, argv[1]);
        if (JS_IsException(v))
            goto fail2;
        p1 = JS_VALUE_GET_STRING(v);
        if (js_text_length(p1) == 0) {
            JS_FreeValue(ctx, v);
            return str;
        }
        if (js_text_length(p1) == 1) {
            c = string_get(p1, 0);
            p1 = NULL;
        }
    }
    if (n > JS_STRING_LEN_MAX) {
        JS_ThrowStringTooLong(ctx);
        goto fail3;
    }
    if (string_buffer_init(ctx, b, n))
        goto fail3;
    n -= len;
    if (padEnd) {
        if (string_buffer_concat(b, p, 0, len))
            goto fail;
    }
    if (p1) {
        while (n > 0) {
            int chunk = min_int(n, js_text_length(p1));
            if (string_buffer_concat(b, p1, 0, chunk))
                goto fail;
            n -= chunk;
        }
    } else {
        if (string_buffer_fill(b, c, n))
            goto fail;
    }
    if (!padEnd) {
        if (string_buffer_concat(b, p, 0, len))
            goto fail;
    }
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, str);
    return string_buffer_end(b);

fail:
    string_buffer_free(b);
fail3:
    JS_FreeValue(ctx, v);
fail2:
    JS_FreeValue(ctx, str);
fail1:
    return JS_EXCEPTION;
}

static JSValue js_string_repeat(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSValue str;
    StringBuffer b_s, *b = &b_s;
    JSString *p;
    double val;
    int n, len;

    str = js_to_string_receiver(ctx, this_val);
    if (JS_IsException(str))
        goto fail;
    if (JS_ToFloat64(ctx, &val, argv[0]))
        goto fail;
    // ToIntegerOrInfinity: NaN maps to zero, everything else truncates
    if (isnan(val))
        val = 0;
    else
        val = trunc(val);
    // only a negative or infinite count is out of range; a large finite
    // count is not, it merely risks exceeding the maximum string length
    if (val < 0 || val == INFINITY) {
        JS_ThrowRangeError(ctx, "invalid repeat count");
        goto fail;
    }
    p = JS_VALUE_GET_STRING(str);
    len = js_text_length(p);
    // any number of copies of the empty string is the empty string
    if (len == 0 || val == 1)
        return str;
    if (val * len > JS_STRING_LEN_MAX) {
        JS_ThrowStringTooLong(ctx);
        goto fail;
    }
    n = val;
    if (string_buffer_init2(ctx, b, n * len, js_text_is_wide(p)))
        goto fail;
    if (len == 1) {
        string_buffer_fill(b, string_get(p, 0), n);
    } else {
        while (n-- > 0) {
            string_buffer_concat(b, p, 0, len);
        }
    }
    JS_FreeValue(ctx, str);
    return string_buffer_end(b);

fail:
    JS_FreeValue(ctx, str);
    return JS_EXCEPTION;
}

static JSValue js_string_trim(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv, int magic)
{
    JSValue str, ret;
    int a, b, len;
    JSString *p;

    str = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(str))
        return str;
    p = JS_VALUE_GET_STRING(str);
    if (unlikely(js_text_length(p) >= JS_LONG_TEXT) && js_poll_work(ctx, js_text_length(p) / 16)) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    a = 0;
    b = len = js_text_length(p);
    if (magic & 1) {
        for (; a < len && lre_is_space(string_get(p, a)); a++) {
            if (js_poll_letter(ctx, a))
                goto stopped;
        }
    }
    if (magic & 2) {
        for (; b > a && lre_is_space(string_get(p, b - 1)); b--) {
            if (js_poll_letter(ctx, len - b))
                goto stopped;
        }
    }
    ret = js_sub_string(ctx, p, a, b);
    JS_FreeValue(ctx, str);
    return ret;
stopped:
    JS_FreeValue(ctx, str);
    return JS_EXCEPTION;
}

/* return 0 if before the first char */
static int string_prevc(JSString *p, int *pidx)
{
    int idx, c, c1;

    idx = *pidx;
    if (idx <= 0)
        return 0;
    idx--;
    if (js_text_is_wide(p)) {
        c = str16(p)[idx];
        if (is_lo_surrogate(c) && idx > 0) {
            c1 = str16(p)[idx - 1];
            if (is_hi_surrogate(c1)) {
                c = from_surrogate(c1, c);
                idx--;
            }
        }
    } else {
        c = str8(p)[idx];
    }
    *pidx = idx;
    return c;
}

static bool test_final_sigma(JSString *p, int sigma_pos)
{
    int k, c1;

    /* before C: skip case ignorable chars and check there is
       a cased letter */
    k = sigma_pos;
    for(;;) {
        c1 = string_prevc(p, &k);
        if (!lre_is_case_ignorable(c1))
            break;
    }
    if (!lre_is_cased(c1))
        return false;

    /* after C: skip case ignorable chars and check there is
       no cased letter */
    k = sigma_pos + 1;
    for(;;) {
        if (k >= js_text_length(p))
            return true;
        c1 = string_getc(p, &k);
        if (!lre_is_case_ignorable(c1))
            break;
    }
    return !lre_is_cased(c1);
}

static int to_utf32_buf(JSContext *ctx, JSString *p, uint32_t **pbuf)
{
    uint32_t *b;
    int i, j, n;

    j = -1;
    n = js_text_length(p);
    b = js_malloc(ctx, max_int(1, n) * sizeof(*b));
    if (b)
        for (i = j = 0; i < n;) {
            if (js_poll_letter(ctx, j)) {
                js_free(ctx, b);
                b = NULL;
                j = -1;
                break;
            }
            b[j++] = string_getc(p, &i);
        }
    *pbuf = b;
    return j;
}

/// `unicode_normalize()` for a script, which the host can stop. Returns -1 if exception.
static int js_normalize(JSContext *ctx, uint32_t **pdst, const uint32_t *src, int src_len, UnicodeNormalizationEnum n_type)
{
    int len = unicode_normalize_or_stop(pdst, src, src_len, n_type, ctx, js_dbuf_realloc, lre_check_timeout);

    if (len == -2) {
        JS_ThrowInterrupted(ctx);
        return -1;
    }
    return len;
}

static JSValue js_string_localeCompare(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    int i, n, an, bn, cmp;
    uint32_t *as, *bs, *ts;
    JSValue a, b, ret;

    ret = JS_EXCEPTION;
    as = NULL;
    bs = NULL;

    a = js_to_string_receiver(ctx, this_val);
    if (JS_IsException(a))
        return JS_EXCEPTION;

    b = JS_ToString(ctx, argv[0]);
    if (JS_IsException(b))
        goto exception;

    if (js_poll_work(ctx, ((uint64_t)js_text_length(JS_VALUE_GET_STRING(a)) + js_text_length(JS_VALUE_GET_STRING(b))) / 2))
        goto exception;
    an = to_utf32_buf(ctx, JS_VALUE_GET_STRING(a), &as);
    if (an == -1)
        goto exception;

    bn = to_utf32_buf(ctx, JS_VALUE_GET_STRING(b), &bs);
    if (bn == -1)
        goto exception;

    // TODO(bnoordhuis) skip normalization when input is latin1
    an = js_normalize(ctx, &ts, as, an, UNICODE_NFC);
    if (an == -1)
        goto exception;
    js_free(ctx, as);
    as = ts;

    // TODO(bnoordhuis) skip normalization when input is latin1
    bn = js_normalize(ctx, &ts, bs, bn, UNICODE_NFC);
    if (bn == -1)
        goto exception;
    js_free(ctx, bs);
    bs = ts;

    n = min_int(an, bn);
    for (i = 0; i < n; i++) {
        if (js_poll_letter(ctx, i))
            goto exception;
        if (as[i] != bs[i])
            break;
    }
    if (i < n)
        cmp = compare_u32(as[i], bs[i]);
    else
        cmp = compare_u32(an, bn);
    ret = js_int32(cmp);

exception:
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);
    js_free(ctx, as);
    js_free(ctx, bs);
    return ret;
}

static JSValue js_string_toLowerCase(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv, int to_lower)
{
    JSValue val;
    StringBuffer b_s, *b = &b_s;
    JSString *p;
    int i, c, j, l;
    uint32_t round = 0;
    uint32_t res[LRE_CC_RES_LEN_MAX];

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_STRING(val);
    if (js_text_length(p) == 0)
        return val;
    if (string_buffer_init(ctx, b, js_text_length(p)))
        goto fail;
    for(i = 0; i < js_text_length(p);) {
        if (js_poll_round(ctx, round++))
            goto fail;
        c = string_getc(p, &i);
        if (c == 0x3a3 && to_lower && test_final_sigma(p, i - 1)) {
            res[0] = 0x3c2; /* final sigma */
            l = 1;
        } else {
            l = lre_case_conv(res, c, to_lower);
        }
        for(j = 0; j < l; j++) {
            if (string_buffer_putc(b, res[j]))
                goto fail;
        }
    }
    JS_FreeValue(ctx, val);
    return string_buffer_end(b);
 fail:
    JS_FreeValue(ctx, val);
    string_buffer_free(b);
    return JS_EXCEPTION;
}

/* return (-1, NULL) if exception, otherwise (len, buf) */
static int JS_ToUTF32String(JSContext *ctx, uint32_t **pbuf, JSValue val1)
{
    JSValue val;
    int len;

    val = JS_ToString(ctx, val1);
    if (JS_IsException(val))
        return -1;
    len = to_utf32_buf(ctx, JS_VALUE_GET_STRING(val), pbuf);
    JS_FreeValue(ctx, val);
    return len;
}

static JSValue JS_NewUTF32String(JSContext *ctx, const uint32_t *buf, int len)
{
    int i;
    StringBuffer b_s, *b = &b_s;
    if (string_buffer_init(ctx, b, len))
        return JS_EXCEPTION;
    for(i = 0; i < len; i++) {
        if (js_poll_letter(ctx, i))
            goto fail;
        if (string_buffer_putc(b, buf[i]))
            goto fail;
    }
    return string_buffer_end(b);
 fail:
    string_buffer_free(b);
    return JS_EXCEPTION;
}

static JSValue js_string_normalize(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    const char *form, *p;
    size_t form_len;
    int is_compat, buf_len, out_len;
    UnicodeNormalizationEnum n_type;
    JSValue val;
    uint32_t *buf, *out_buf;

    val = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(val))
        return val;
    buf = NULL; // appease bogus -Wmaybe-uninitialized warning
    buf_len = JS_ToUTF32String(ctx, &buf, val);
    JS_FreeValue(ctx, val);
    if (buf_len < 0)
        return JS_EXCEPTION;
    if (js_poll_work(ctx, buf_len / 2)) {
        js_free(ctx, buf);
        return JS_EXCEPTION;
    }

    if (argc == 0 || JS_IsUndefined(argv[0])) {
        n_type = UNICODE_NFC;
    } else {
        form = JS_ToCStringLen(ctx, &form_len, argv[0]);
        if (!form)
            goto fail1;
        p = form;
        if (p[0] != 'N' || p[1] != 'F')
            goto bad_form;
        p += 2;
        is_compat = false;
        if (*p == 'K') {
            is_compat = true;
            p++;
        }
        if (*p == 'C' || *p == 'D') {
            n_type = UNICODE_NFC + is_compat * 2 + (*p - 'C');
            if ((p + 1 - form) != form_len)
                goto bad_form;
        } else {
        bad_form:
            JS_FreeCString(ctx, form);
            JS_ThrowRangeError(ctx, "bad normalization form");
        fail1:
            js_free(ctx, buf);
            return JS_EXCEPTION;
        }
        JS_FreeCString(ctx, form);
    }

    out_len = js_normalize(ctx, &out_buf, buf, buf_len, n_type);
    js_free(ctx, buf);
    if (out_len < 0)
        return JS_EXCEPTION;
    val = JS_NewUTF32String(ctx, out_buf, out_len);
    js_free(ctx, out_buf);
    return val;
}

/* also used for String.prototype.valueOf */
static JSValue js_string_toString(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    return js_thisStringValue(ctx, this_val);
}

/* String Iterator */

static JSValue js_string_iterator_next(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv,
                                       int *pdone, int magic)
{
    JSArrayIteratorData *it;
    uint32_t idx, c, start;
    JSString *p;

    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_STRING_ITERATOR);
    if (!it) {
        *pdone = false;
        return JS_EXCEPTION;
    }
    if (JS_IsUndefined(WriteBarrier_get(&it->obj)))
        goto done;
    p = JS_VALUE_GET_STRING(WriteBarrier_get(&it->obj));
    idx = it->idx;
    if (idx >= js_text_length(p)) {
        js_count_quietly(ctx, idx);
        WriteBarrier_set(ctx->rt, &it->obj, JS_VALUE_GET_OBJ(this_val), JS_UNDEFINED);
    done:
        *pdone = true;
        return JS_UNDEFINED;
    }

    if (unlikely(idx >= 0x10000) && js_poll_round(ctx, idx / 2)) {
        *pdone = false;
        return JS_EXCEPTION;
    }
    start = idx;
    c = string_getc(p, (int *)&idx);
    it->idx = idx;
    *pdone = false;
    if (c <= 0xffff) {
        return js_new_string_char(ctx, c);
    } else {
        return js_new_string16_len(ctx, str16(p) + start, 2);
    }
}

/* ES6 Annex B 2.3.2 etc. */
enum {
    magic_string_anchor,
    magic_string_big,
    magic_string_blink,
    magic_string_bold,
    magic_string_fixed,
    magic_string_fontcolor,
    magic_string_fontsize,
    magic_string_italics,
    magic_string_link,
    magic_string_small,
    magic_string_strike,
    magic_string_sub,
    magic_string_sup,
};

static JSValue js_string_CreateHTML(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv, int magic)
{
    JSValue str;
    JSString *p;
    StringBuffer b_s, *b = &b_s;
    static struct { const char *tag, *attr; } const defs[] = {
        { "a", "name" }, { "big", NULL }, { "blink", NULL }, { "b", NULL },
        { "tt", NULL }, { "font", "color" }, { "font", "size" }, { "i", NULL },
        { "a", "href" }, { "small", NULL }, { "strike", NULL },
        { "sub", NULL }, { "sup", NULL },
    };

    str = js_to_string_receiver(ctx, this_val);
    if (JS_IsException(str))
        return JS_EXCEPTION;
    string_buffer_init(ctx, b, 7);
    string_buffer_putc8(b, '<');
    string_buffer_puts8(b, defs[magic].tag);
    if (defs[magic].attr) {
        // r += " " + attr + "=\"" + value + "\"";
        JSValue value;
        int i;

        string_buffer_putc8(b, ' ');
        string_buffer_puts8(b, defs[magic].attr);
        string_buffer_puts8(b, "=\"");
        value = JS_ToString(ctx, argv[0]);
        if (JS_IsException(value)) {
            JS_FreeValue(ctx, str);
            string_buffer_free(b);
            return JS_EXCEPTION;
        }
        p = JS_VALUE_GET_STRING(value);
        for (i = 0; i < js_text_length(p); i++) {
            if (js_poll_round(ctx, i)) {
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, str);
                string_buffer_free(b);
                return JS_EXCEPTION;
            }
            int c = string_get(p, i);
            if (c == '"') {
                string_buffer_puts8(b, "&quot;");
            } else {
                string_buffer_putc16(b, c);
            }
        }
        JS_FreeValue(ctx, value);
        string_buffer_putc8(b, '\"');
    }
    // return r + ">" + str + "</" + tag + ">";
    string_buffer_putc8(b, '>');
    string_buffer_concat_value_free(b, str);
    string_buffer_puts8(b, "</");
    string_buffer_puts8(b, defs[magic].tag);
    string_buffer_putc8(b, '>');
    return string_buffer_end(b);
}

static const JSCFunctionListEntry js_string_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_fromCharCode], 1, js_string_fromCharCode ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_fromCodePoint], 1, js_string_fromCodePoint ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_raw], 1, js_string_raw ),
};

static const JSCFunctionListEntry js_string_proto_funcs[] = {
    JS_PROP_INT32_DEF(&builtin[JS_ATOM_length], 0, JS_PROP_CONFIGURABLE ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_at], 1, js_string_at ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_charCodeAt], 1, js_string_charCodeAt ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_charAt], 1, js_string_charAt ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_concat], 1, js_string_concat ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_codePointAt], 1, js_string_codePointAt ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isWellFormed], 0, js_string_isWellFormed ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toWellFormed], 0, js_string_toWellFormed ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_indexOf], 1, js_string_indexOf, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_lastIndexOf], 1, js_string_indexOf, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_includes], 1, js_string_includes, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_endsWith], 1, js_string_includes, 2 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_startsWith], 1, js_string_includes, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_match], 1, js_string_match, JS_ATOM_Symbol_match ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_matchAll], 1, js_string_match, JS_ATOM_Symbol_matchAll ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_search], 1, js_string_match, JS_ATOM_Symbol_search ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_split], 2, js_string_split ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_substring], 2, js_string_substring ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_substr], 2, js_string_substr ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_slice], 2, js_string_slice ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_repeat], 1, js_string_repeat ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_replace], 2, js_string_replace, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_replaceAll], 2, js_string_replace, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_padEnd], 1, js_string_pad, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_padStart], 1, js_string_pad, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_trim], 0, js_string_trim, 3 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_trimEnd], 0, js_string_trim, 2 ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_trimRight], &builtin[JS_ATOM_trimEnd] ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_trimStart], 0, js_string_trim, 1 ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_trimLeft], &builtin[JS_ATOM_trimStart] ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toString], 0, js_string_toString ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_valueOf], 0, js_string_toString ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_localeCompare], 1, js_string_localeCompare ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_normalize], 0, js_string_normalize ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_toLowerCase], 0, js_string_toLowerCase, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_toUpperCase], 0, js_string_toLowerCase, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_toLocaleLowerCase], 0, js_string_toLowerCase, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_toLocaleUpperCase], 0, js_string_toLowerCase, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_Symbol_iterator], 0, js_create_array_iterator, JS_ITERATOR_KIND_VALUE | 4 ),
    /* ES6 Annex B 2.3.2 etc. */
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_anchor], 1, js_string_CreateHTML, magic_string_anchor ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_big], 0, js_string_CreateHTML, magic_string_big ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_blink], 0, js_string_CreateHTML, magic_string_blink ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_bold], 0, js_string_CreateHTML, magic_string_bold ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_fixed], 0, js_string_CreateHTML, magic_string_fixed ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_fontcolor], 1, js_string_CreateHTML, magic_string_fontcolor ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_fontsize], 1, js_string_CreateHTML, magic_string_fontsize ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_italics], 0, js_string_CreateHTML, magic_string_italics ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_link], 1, js_string_CreateHTML, magic_string_link ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_small], 0, js_string_CreateHTML, magic_string_small ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_strike], 0, js_string_CreateHTML, magic_string_strike ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_sub], 0, js_string_CreateHTML, magic_string_sub ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_sup], 0, js_string_CreateHTML, magic_string_sup ),
};

static const JSCFunctionListEntry js_string_iterator_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_string_iterator_next, 0 ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "String Iterator", JS_PROP_CONFIGURABLE ),
};


