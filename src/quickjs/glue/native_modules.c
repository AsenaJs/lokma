#include "../lokma.h"
#include "../builtins.h"
#include "../realm.h"

LkValue Bun__NativeModule__utilTypes(JSContext *ctx);
LkValue Bun__NativeModule__constants(JSContext *ctx);
LkValue Bun__NativeModule__abortController(JSContext *ctx);

LkValue lk_native_module_NodeUtilTypes(JSContext *ctx);
LkValue lk_native_module_NodeConstants(JSContext *ctx);
LkValue lk_native_module_AbortControllerModule(JSContext *ctx);
LkValue lk_native_module_NodeProcess(JSContext *ctx);
LkValue lk_native_module_BunObject(JSContext *ctx);
const void *lk_module_graph_context(JSContext *ctx);
bool Bun__refusesCodeOutsideExecutable(JSContext *ctx);
bool Bun__isCompiledProgramFile(const BunString *path);

/// `Bun.ModuleGraph` does not exist here, so no script runs in one.
const void *lk_module_graph_context(JSContext *ctx)
{
    return NULL;
}

/// No executable holds code that was compiled ahead of time.
bool Bun__refusesCodeOutsideExecutable(JSContext *ctx)
{
    return false;
}

bool Bun__isCompiledProgramFile(const BunString *path)
{
    return false;
}

static LkValue native_modules_default_of(JSContext *ctx, LkValue exports)
{
    return exports == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_GetProperty(ctx, lk_decode(exports), JS_ATOM_default));
}

LkValue lk_native_module_NodeUtilTypes(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__utilTypes(ctx));
}

LkValue lk_native_module_NodeConstants(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__constants(ctx));
}

LkValue lk_native_module_AbortControllerModule(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__abortController(ctx));
}

LkValue lk_native_module_NodeProcess(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_PROCESS));
}

LkValue lk_native_module_BunObject(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_BUN));
}
