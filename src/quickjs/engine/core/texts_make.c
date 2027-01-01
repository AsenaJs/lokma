static inline uint32_t atom_get_free(const JSAtomStruct *p)
{
    return (uintptr_t)p >> 1;
}

static inline bool atom_is_free(const JSAtomStruct *p)
{
    return (uintptr_t)p & 1;
}

static inline JSAtomStruct *atom_set_free(uint32_t v)
{
    return (JSAtomStruct *)(((uintptr_t)v << 1) | 1);
}

/* Note: the string contents are uninitialized */
static JSString *js_alloc_string_rt(JSRuntime *rt, int max_len, int is_wide_char)
{
    JSString *str;
    str = js_malloc_rt(rt, sizeof(JSString) + (max_len << is_wide_char) + 1 - is_wide_char);
    if (unlikely(!str))
        return NULL;
    JS_REF_COUNT(str) = 1;
    JS_CELL_KIND(str, JS_TAG_STRING);
    str->is_wide_char = is_wide_char;
    str->len = max_len;
    str->kind = JS_STRING_KIND_NORMAL;
    str->atom_type = 0;
    str->hash = 0;          /* optional but costless */
    str->hash_next = 0;     /* optional */
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    list_add_tail(&str->link, &rt->string_list);
#endif
    return str;
}

static no_inline __exception int js_count_work(JSContext *ctx, uint64_t work);

/// Counts `work` steps of a built-in function, each about as long as a turn of a loop in a script, and asks the host when it is time. A function
/// that goes over memory which is there in one pass says so before it, so that many such calls are stopped between two of them. Little work is
/// not counted: the call itself is.
static inline __exception int js_poll_work(JSContext *ctx, uint64_t work)
{
    return unlikely(work >= 16) ? js_count_work(ctx, work) : 0;
}

static inline void js_count_quietly(JSContext *ctx, uint32_t work);

/// From this length on the making of a text counts as work of the script that asks for it (js_poll_work).
#define JS_LONG_TEXT 4096

static no_inline __attribute__((cold)) JSString *js_alloc_long_string(JSContext *ctx, int max_len, int is_wide_char)
{
    JSString *p;

    if (ctx->rt->current_stack_frame && js_poll_work(ctx, max_len / 16))
        return NULL;
    p = js_alloc_string_rt(ctx->rt, max_len, is_wide_char);
    if (!p)
        JS_ThrowOutOfMemory(ctx);
    return p;
}

static JSString *js_alloc_string(JSContext *ctx, int max_len, int is_wide_char)
{
    JSString *p;
    if (unlikely(max_len >= JS_LONG_TEXT))
        return js_alloc_long_string(ctx, max_len, is_wide_char);
    p = js_alloc_string_rt(ctx->rt, max_len, is_wide_char);
    if (unlikely(!p)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return p;
}

static inline void js_free_string0(JSRuntime *rt, JSString *str);

/* same as JS_FreeValueRT() but faster */
static inline void js_free_string(JSRuntime *rt, JSString *str)
{
    if (JS_REF_COUNT_DEC(str) <= 0)
        js_free_string0(rt, str);
}

static inline void js_free_string0(JSRuntime *rt, JSString *str)
{
    JSStringSlice *slice;

    if (str->atom_type) {
        JS_FreeAtomStruct(rt, str);
    } else {
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
        list_del(&str->link);
#endif
        switch (str->kind) {
        case JS_STRING_KIND_SLICE:
            slice = (void *)&str[1];
            js_free_string(rt, slice->parent); // safe, recurses only 1 level
            break;
        case JS_STRING_KIND_INDIRECT:
            js_free_rt(rt, strv(str));
            break;
        case JS_STRING_KIND_EXTERNAL: {
            JSStringExternal *external = (void *)&str[1];
            external->release(rt, external->characters, external->opaque);
            break;
        }
        }
        js_free_rt(rt, str);
    }
}

