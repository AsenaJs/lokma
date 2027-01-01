/// What of `core/collector.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

void JS_FreeValue(JSContext *ctx, JSValue v)
{
    JS_FreeValueRT(ctx->rt, v);
}
