/// What glue/promise.c defines, as far as glue/builtins.c calls it: the first call decides about a promise.
static void standin_settle(JSContext *ctx, LkValue promise, LkValue value, bool is_reject)
{
    JSPromiseData *data = JS_GetOpaque(lk_decode(promise), JS_CLASS_PROMISE);
    if (data->promise_state != JS_PROMISE_PENDING || !JS_IsUndefined(data->promise_result))
        return;
    JSValue settle[2];
    if (js_create_resolving_functions(ctx, settle, lk_decode(promise)) < 0)
        return;
    JSValueConst argument = lk_decode(value);
    JS_FreeValue(ctx, JS_Call(ctx, settle[is_reject], JS_UNDEFINED, 1, &argument));
    JS_FreeValue(ctx, settle[0]);
    JS_FreeValue(ctx, settle[1]);
    if (data->promise_state == JS_PROMISE_PENDING)
        data->promise_result = JS_TRUE;
}

void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value)
{
    standin_settle(ctx, promise, value, false);
}

void JSC__JSPromise__reject(LkValue promise, JSContext *ctx, LkValue reason)
{
    standin_settle(ctx, promise, reason, true);
}
