/// Throwing and taking from the shared half, on the exceptions of the exceptions. In the unit of the engine.
JSValue JS_Throw(JSContext *ctx, JSValue value)
{
    VM_throwException(ctx, value);
    JS_FreeValue(ctx, value);
    return JS_EXCEPTION;
}

JSValue JS_GetException(JSContext *ctx) { return VM_takeExceptionForHost(ctx); }

/// Every error has its stack from its birth on.
static JSValue JS_PRINTF_FORMAT_ATTR(3, 0) JS_ThrowError(JSContext *ctx, JSErrorEnum kind, JS_PRINTF_FORMAT const char *format, va_list values)
{
    return JS_ThrowError2(ctx, kind, !ctx->rt->in_out_of_memory, format, values);
}
