/// What of `calls/calls.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

JSValue JS_Call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj,
                int argc, JSValueConst *argv)
{
    return js_call_directly(ctx, func_obj, this_obj, argc, argv);
}

static JSValue JS_CallFree(JSContext *ctx, JSValue func_obj, JSValueConst this_obj,
                           int argc, JSValueConst *argv)
{
    JSValue res = JS_Call(ctx, func_obj, this_obj, argc, argv);
    JS_FreeValue(ctx, func_obj);
    return res;
}

JSValue JS_CallConstructor2(JSContext *ctx, JSValueConst func_obj,
                            JSValueConst new_target,
                            int argc, JSValueConst *argv)
{
    JSValue held = js_dup(func_obj);
    JSValue ret = JS_CallConstructorInternal(ctx, func_obj, new_target,
                                             argc, argv,
                                             JS_CALL_FLAG_COPY_ARGV);
    JS_FreeValue(ctx, held);
    return ret;
}

JSValue JS_CallConstructor(JSContext *ctx, JSValueConst func_obj,
                           int argc, JSValueConst *argv)
{
    return JS_CallConstructor2(ctx, func_obj, func_obj, argc, argv);
}

JSValue JS_Invoke(JSContext *ctx, JSValueConst this_val, JSAtom atom,
                  int argc, JSValueConst *argv)
{
    JSValue func_obj;
    func_obj = JS_GetProperty(ctx, this_val, atom);
    if (JS_IsException(func_obj))
        return func_obj;
    return JS_CallFree(ctx, func_obj, this_val, argc, argv);
}

static JSValue JS_InvokeFree(JSContext *ctx, JSValue this_val, JSAtom atom,
                             int argc, JSValueConst *argv)
{
    JSValue res = JS_Invoke(ctx, this_val, atom, argc, argv);
    JS_FreeValue(ctx, this_val);
    return res;
}
