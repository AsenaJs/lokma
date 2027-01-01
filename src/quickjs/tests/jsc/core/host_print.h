static JSValue Test262_print(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *text = argc ? JS_ToCString(ctx, argv[0]) : NULL;
    if (argc && !text)
        return JS_EXCEPTION;
    if (text && !Host_self)
        snprintf(Test262_said, sizeof Test262_said, "%s", text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}
