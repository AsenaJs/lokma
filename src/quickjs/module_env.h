#ifndef LOKMA_MODULE_ENV_H
#define LOKMA_MODULE_ENV_H

#include "lokma.h"

/// What other units use of the `import.meta.env` that `bun test` makes, `glue/module.c`: a view of `process.env`, as Bun's
/// `ImportMetaEnv` (`src/jsc/bindings/ImportMetaEnv.cpp`) is.

static inline bool lk_module_env_is(JSValueConst value)
{
    JSClassID id = lk_thread_runtime ? lk_thread_runtime->module_env_class : 0;
    return id && JS_GetClassID(value) == id;
}

/// The `process.env` behind `value` if it is that view, `value` otherwise. Takes over the reference to `value`.
static inline JSValue lk_module_env_behind(JSContext *ctx, JSValue value)
{
    if (!lk_module_env_is(value))
        return value;
    JSValue process = JS_GetPropertyStr(ctx, ctx->global_obj, "process");
    if (JS_IsException(process)) {
        JS_FreeValue(ctx, value);
        return process;
    }
    JSValue env = JS_IsObject(process) ? JS_GetPropertyStr(ctx, process, "env") : JS_UNDEFINED;
    JS_FreeValue(ctx, process);
    if (JS_IsException(env) || (JS_IsObject(env) && !lk_module_env_is(env))) {
        JS_FreeValue(ctx, value);
        return env;
    }
    JS_FreeValue(ctx, env);
    return value;
}

#endif
