/// What of `core/errors.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

JSValue JS_GetGlobalObject(JSContext *ctx)
{
    return js_dup(ctx->global_obj);
}

JSValue JS_GetExceptionAsyncContext(JSRuntime *rt)
{
    return js_dup(rt->exception_async_context);
}

/// Throws on what was thrown in another async context, which stays the one of the error.
static JSValue js_throw_from(JSContext *ctx, JSValue obj, JSValue async_context)
{
    JS_Throw(ctx, obj);
    set_value(ctx, &ctx->rt->exception_async_context, async_context);
    return JS_EXCEPTION;
}

static void dbuf_put_leb128(DynBuf *s, uint32_t v)
{
    uint32_t a;
    for(;;) {
        a = v & 0x7f;
        v >>= 7;
        if (v != 0) {
            dbuf_putc(s, a | 0x80);
        } else {
            dbuf_putc(s, a);
            break;
        }
    }
}

static void dbuf_put_sleb128(DynBuf *s, int32_t v1)
{
    uint32_t v = v1;
    dbuf_put_leb128(s, (2 * v) ^ -(v >> 31));
}

static int get_leb128(uint32_t *pval, const uint8_t *buf,
                      const uint8_t *buf_end)
{
    const uint8_t *ptr = buf;
    uint32_t v, a, i;
    v = 0;
    for(i = 0; i < 5; i++) {
        if (unlikely(ptr >= buf_end))
            break;
        a = *ptr++;
        v |= (a & 0x7f) << (i * 7);
        if (!(a & 0x80)) {
            *pval = v;
            return ptr - buf;
        }
    }
    *pval = 0;
    return -1;
}

static int get_sleb128(int32_t *pval, const uint8_t *buf,
                       const uint8_t *buf_end)
{
    int ret;
    uint32_t val;
    ret = get_leb128(&val, buf, buf_end);
    if (ret < 0) {
        *pval = 0;
        return -1;
    }
    *pval = (val >> 1) ^ -(val & 1);
    return ret;
}

/// `is_lent`: the text is not copied. `buf` outlives the runtime's last function and has a zero behind the text.
static JSSourceText *js_new_source_text2(JSContext *ctx, const char *buf,
                                         size_t len, bool is_lent)
{
    JSSourceText *text;

    if (len > INT32_MAX) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    text = js_malloc(ctx, sizeof(*text) + (is_lent ? 0 : len + 1));
    if (!text)
        return NULL;
    text->ref_count = 1;
    text->len = len;
    text->script = JS_ATOM_NULL;
    text->buf = buf;
    if (!is_lent) {
        char *own = (char *)(text + 1);
        memcpy(own, buf, len);
        own[len] = '\0';
        text->buf = own;
    }
    return text;
}

static JSSourceText *js_new_source_text(JSContext *ctx, const char *buf,
                                        size_t len)
{
    return js_new_source_text2(ctx, buf, len, false);
}

static void js_free_source_text(JSRuntime *rt, JSSourceText *text)
{
    if (text && --text->ref_count == 0) {
        JS_FreeAtomRT(rt, text->script);
        js_free_rt(rt, text);
    }
}

JSValue JS_NewError(JSContext *ctx)
{
    JSValue obj = JS_NewObjectClass(ctx, JS_CLASS_ERROR);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, 0)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue js_make_error_len(JSContext *ctx, JSErrorEnum error_num,
                                 bool add_backtrace, const char *message,
                                 size_t len)
{
    JSValue obj, msg;

    if (error_num == JS_PLAIN_ERROR) {
        obj = JS_NewObjectClass(ctx, JS_CLASS_ERROR);
    } else {
        obj = JS_NewObjectProtoClass(ctx, ctx->native_error_proto[error_num],
                                     JS_CLASS_ERROR);
    }
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    msg = JS_NewStringLen(ctx, message, len);
    if (JS_IsException(msg)
    ||  JS_DefinePropertyValue(ctx, obj, JS_ATOM_message, msg,
                               JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
    ||  (add_backtrace && build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, 0))) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue JS_MakeError2(JSContext *ctx, JSErrorEnum error_num,
                             bool add_backtrace, const char *message)
{
    return js_make_error_len(ctx, error_num, add_backtrace, message,
                             strlen(message));
}

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#endif // __GNUC__
static JSValue JS_ThrowTypeErrorAtom(JSContext *ctx, const char *fmt, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JS_AtomGetStr(ctx, buf, sizeof(buf), atom);
    return JS_ThrowTypeError(ctx, fmt, buf);
}

static JSValue JS_ThrowSyntaxErrorAtom(JSContext *ctx, const char *fmt, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JS_AtomGetStr(ctx, buf, sizeof(buf), atom);
    return JS_ThrowSyntaxError(ctx, fmt, buf);
}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop // ignored "-Wformat-nonliteral"
#endif // __GNUC__

static JSValue js_throw_in_builtin(JSContext *ctx, const char *prefix,
                                   const char *text)
{
    char name[64];
    js_get_builtin_name(ctx, name, sizeof(name));
    return JS_ThrowTypeError(ctx, "%s.%s %s", prefix, name, text);
}

static JSValue js_throw_without_new(JSContext *ctx)
{
    char name[64];
    js_get_builtin_name(ctx, name, sizeof(name));
    if (!strcmp(name, "Promise"))
        return JS_ThrowTypeError(ctx, "Cannot call a constructor Promise without |new|");
    return JS_ThrowTypeError(ctx, "calling %s constructor without new is invalid",
                             strcmp(name, "SharedArrayBuffer") ? name : "ArrayBuffer");
}

static int JS_ThrowTypeErrorReadOnly(JSContext *ctx, int flags, JSAtom atom)
{
    if ((flags & JS_PROP_THROW) ||
        ((flags & JS_PROP_THROW_STRICT) && is_strict_mode(ctx))) {
        JS_ThrowTypeError(ctx, "Attempted to assign to readonly property.");
        return -1;
    } else {
        return false;
    }
}

JSValue JS_ThrowOutOfMemory(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    rt->out_of_memory_count++;
    if (!rt->in_out_of_memory) {
        rt->in_out_of_memory = true;
        JS_ThrowRangeError(ctx, "Out of memory");
        rt->in_out_of_memory = false;
    }
    return JS_EXCEPTION;
}

static JSValue JS_ThrowStringTooLong(JSContext *ctx)
{
    return JS_ThrowRangeError(ctx, "Out of memory");
}

static JSValue JS_ThrowStackOverflow(JSContext *ctx)
{
    return JS_ThrowRangeError(ctx, "Maximum call stack size exceeded");
}

static JSValue JS_ThrowTypeErrorNotAnObject(JSContext *ctx)
{
    return JS_ThrowTypeError(ctx, "not an object");
}

static JSValue JS_ThrowTypeErrorNotASymbol(JSContext *ctx)
{
    return JS_ThrowTypeError(ctx, "not a symbol");
}

static JSValue JS_ThrowReferenceErrorNotDefined(JSContext *ctx, JSAtom name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    return JS_ThrowReferenceError(ctx, "%s is not defined",
                                  JS_AtomGetStr(ctx, buf, sizeof(buf), name));
}

static JSValue JS_ThrowReferenceErrorUninitialized(JSContext *ctx, JSAtom name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    if (name == JS_ATOM_this)
        return JS_ThrowReferenceError(ctx, "'super()' must be called in derived constructor before accessing |this| or returning non-object.");
    if (name == JS_ATOM_NULL)
        return JS_ThrowReferenceError(ctx, "Cannot access uninitialized variable.");
    return JS_ThrowReferenceError(ctx, "Cannot access '%s' before initialization.",
                                  JS_AtomGetStr(ctx, buf, sizeof(buf), name));
}
