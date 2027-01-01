/// What of `core/runtime.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

void *JS_GetRuntimeOpaque(JSRuntime *rt)
{
    return rt->user_opaque;
}

void JS_SetRuntimeOpaque(JSRuntime *rt, void *opaque)
{
    rt->user_opaque = opaque;
}

JSRuntime *JS_NewRuntime(void)
{
    return JS_NewRuntime3(NULL);
}

static int js_enqueue_job(JSContext *ctx, JSJobFunc *job_func,
                          int argc, JSValueConst *argv,
                          JSValueConst async_context)
{
    if (likely(js_try_enqueue_job(ctx, job_func, argc, argv, async_context) == 0))
        return 0;
    JS_ThrowOutOfMemory(ctx);
    return -1;
}

int JS_EnqueueJob(JSContext *ctx, JSJobFunc *job_func,
                  int argc, JSValueConst *argv)
{
    return js_enqueue_job(ctx, job_func, argc, argv, ctx->rt->async_context);
}

void JS_SetAsyncContext(JSRuntime *rt, JSValue async_context)
{
    JSValue previous = rt->async_context;
    rt->async_context = async_context;
    JS_FreeValueRT(rt, previous);
}
