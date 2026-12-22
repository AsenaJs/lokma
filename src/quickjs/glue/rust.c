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
    lk_settle(runtime, mark);
    runtime->depth--;
}

LkValue Lokma__Scope__closeWith(size_t mark, LkValue result)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (!runtime)
        return result;
    JSValue kept = lk_dup(result);
    lk_scope_close(runtime, mark);
    return lk_own_runtime(runtime, kept);
}

void Lokma__JSValue__retain(LkValue value)
{
    lk_dup(value);
}

void Lokma__JSValue__release(LkValue value)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (runtime)
        lk_release(runtime, value);
}

LkValue Lokma__JSValue__own(LkValue value)
{
    return lk_own_runtime(lk_thread_runtime, lk_dup(value));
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
        if (JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || JS_VALUE_GET_STRING(rope->right)->len != 0)
            return false;
        text = rope->left;
    }
    if (JS_VALUE_GET_TAG(text) != JS_TAG_STRING)
        return false;
    JSString *string = JS_VALUE_GET_STRING(text);
    characters->ptr = (const unsigned char *)((uintptr_t)strv(string) | (string->is_wide_char ? LK_SLICE_UTF16 : 0));
    characters->len = string->len;
    return true;
}
