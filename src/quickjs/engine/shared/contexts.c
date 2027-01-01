/// What of `core/contexts.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

/// What the makers of the objects of a context answer at their end: -1 when memory ran out since `count` was read, so that something is missing.
static int js_made_all(JSContext *ctx, uint32_t count)
{
    return ctx->rt->out_of_memory_count == count ? 0 : -1;
}

/// Frees a context that could not be made as a whole, and the error of out of memory that came of it.
static JSContext *js_abandon_context(JSContext *ctx, uint32_t out_of_memory_count)
{
    if (ctx->rt->out_of_memory_count != out_of_memory_count)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeContext(ctx);
    return NULL;
}

JSContext *JS_NewContext(JSRuntime *rt)
{
    uint32_t count = rt->out_of_memory_count;
    JSContext *ctx;
    ctx = JS_NewContextRaw(rt);
    if (!ctx)
        return NULL;

    if (JS_AddIntrinsicBaseObjects(ctx) ||
        JS_AddIntrinsicDate(ctx) ||
        JS_AddIntrinsicEval(ctx) ||
        JS_AddIntrinsicRegExp(ctx) ||
        JS_AddIntrinsicJSON(ctx) ||
        JS_AddIntrinsicProxy(ctx) ||
        JS_AddIntrinsicMapSet(ctx) ||
        JS_AddIntrinsicTypedArrays(ctx) ||
        JS_AddIntrinsicPromise(ctx) ||
        JS_AddIntrinsicWeakRef(ctx) ||
        JS_AddIntrinsicAToB(ctx) ||
#if defined(LOKMA_WASM) && !defined(LOKMA_WASM_HOSTED)
        JS_AddIntrinsicWebAssembly(ctx) ||
#endif
        JS_AddPerformance(ctx) ||
        js_made_all(ctx, count))
        return js_abandon_context(ctx, count);

    return ctx;
}

void *JS_GetContextOpaque(JSContext *ctx)
{
    return ctx->user_opaque;
}

void JS_SetContextOpaque(JSContext *ctx, void *opaque)
{
    ctx->user_opaque = opaque;
}

JSValue JS_GetFunctionProto(JSContext *ctx)
{
    return js_dup(ctx->function_proto);
}

JSRuntime *JS_GetRuntime(JSContext *ctx)
{
    return ctx->rt;
}
