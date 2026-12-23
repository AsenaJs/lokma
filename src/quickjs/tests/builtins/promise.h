/// The unit promise with stand-ins for the functions of Rust and of the units vm and module that it calls.
#include "../../glue/promise.c"

const void *Bun__VmHandle__retain(void *bun_vm)
{
    return bun_vm;
}

void Bun__VmHandle__release(const void *handle)
{
}

bool Bun__VmHandle__scriptAllowed(const void *handle)
{
    return true;
}

bool JSC__VM__executionForbidden(JSRuntime *rt)
{
    return false;
}

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx)
{
    return JS_IsUncatchableError(ctx->rt->current_exception);
}

LkValue JSGlobalObject__tryTakeException(JSContext *context)
{
    return lk_own(context, JS_GetException(context));
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx)
{
    return false;
}

void lk_module_forget_file_context(JSContext *ctx)
{
}

void Bun__reportUnhandledError(JSContext *ctx, LkValue error)
{
    abort();
}

void Bun__handleRejectedPromise(JSContext *ctx, LkValue promise, LkValue rejection_owner)
{
}

void Bun__handleHandledPromise(JSContext *ctx, LkValue promise)
{
}

void Bun__NativePromiseContext__destroy(void *native, uint8_t tag)
{
}
