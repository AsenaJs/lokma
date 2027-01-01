size_t Lokma__Scope__open(void)
{
    LkRuntime *runtime = lk_thread_runtime;
    return runtime ? lk_scope_open(runtime) : 0;
}

void Lokma__Scope__close(size_t mark)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (runtime)
        lk_scope_close(runtime, mark);
}

void Lokma__Scope__closeAndFinalize(size_t mark)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (!runtime)
        return;
    lk_pool_drain(runtime, mark);
    if (unlikely(runtime->dead != NULL))
        lk_settle(runtime, mark);
    runtime->depth--;
}

LkValue Lokma__Scope__closeWith(size_t mark, LkValue result)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (!runtime)
        return result;
    if (!lk_is_heap(result)) {
        lk_scope_close(runtime, mark);
        return result;
    }
    void *p = (void *)(uintptr_t)(result & ~LK_KIND_MASK);
    JS_REF_COUNT_INC(p);
    lk_scope_close(runtime, mark);
    assert(runtime->depth > 0 && "a value was made with no open scope");
    lk_pool_push(runtime, result);
    return result;
}

void Lokma__JSValue__retain(LkValue value)
{
    if (lk_is_heap(value)) {
        void *p = (void *)(uintptr_t)(value & ~LK_KIND_MASK);
        JS_REF_COUNT_INC(p);
    }
}

void Lokma__JSValue__release(LkValue value)
{
    if (!lk_is_heap(value))
        return;
    LkRuntime *runtime = lk_thread_runtime;
    if (runtime)
        lk_release(runtime, value);
}

LkValue Lokma__JSValue__own(LkValue value)
{
    if (lk_is_heap(value)) {
        void *p = (void *)(uintptr_t)(value & ~LK_KIND_MASK);
        JS_REF_COUNT_INC(p);
        assert(lk_thread_runtime->depth > 0 && "a value was made with no open scope");
        lk_pool_push(lk_thread_runtime, value);
    }
    return value;
}

LkValue Lokma__JSGlobalObject__toJSValue(JSContext *ctx)
{
    return lk_own(ctx, JS_GetGlobalObject(ctx));
}

JSContext *Lokma__JSGlobalObject__fromJSValue(LkValue value)
{
    struct list_head *el;
    list_for_each(el, &lk_thread_runtime->rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (lk_peek(ctx->global_obj) == value)
            return ctx;
    }
    return NULL;
}

bool Lokma__JSString__flatCharacters(LkValue value, EncodedSlice *characters)
{
    JSValue text = lk_decode(value);
    if (JS_VALUE_GET_TAG(text) == JS_TAG_STRING_ROPE) {
        JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(text);
        if (JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || js_text_length(JS_VALUE_GET_STRING(rope->right)) != 0)
            return false;
        text = rope->left;
    }
    if (JS_VALUE_GET_TAG(text) != JS_TAG_STRING)
        return false;
    JSString *string = JS_VALUE_GET_STRING(text);
    characters->ptr = (const unsigned char *)((uintptr_t)strv(string) | (js_text_is_wide(string) ? LK_SLICE_UTF16 : 0));
    characters->len = js_text_length(string);
    return true;
}
