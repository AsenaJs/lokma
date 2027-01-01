/// Doors of 4.G1.3 that only promises, async functions and their jobs use, with the bodies of today's core. `calls/coroutines.c` includes them behind its structs.
/// The new core brings its own: JSPromise_create, and for a function that waits the JSGenerator or JSAsyncFunctionGenerator with its slot in the reactions.
#ifndef LOKMA_DOORS_PROMISE_TODAY_H
#define LOKMA_DOORS_PROMISE_TODAY_H

/// A function that waits, as the handler that js_waiting_of() takes. No script sees it.
JS_DOOR JSValueConst js_waiting_handler(JSWaiting *waiting) { return JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, waiting); }

/// Whoever puts the job of the function into a list keeps the function by it, until the job has run or is freed.
JS_DOOR void js_waiting_keep(JSWaiting *waiting) { JS_REF_COUNT_INC(waiting); }

JS_DOOR JSObject *js_promise_resolver_new(JSContext *ctx, bool reject)
{
    JSProperty props[2] = { { .u.value = js_int32(1) }, { .u.value = JS_AtomToString(ctx, JS_ATOM_empty_string) } };
    JSValue made = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->function_shape), JS_CLASS_PROMISE_RESOLVE_FUNCTION + reject, props);
    return JS_IsException(made) ? NULL : JS_VALUE_GET_OBJ(made);
}

/// A promise that looks for its shape, and leaves it for the next ones if they can be born with it. If not, none is kept.
static no_inline JSValue js_promise_born_slowly(JSContext *ctx)
{
    JSValue obj = js_create_from_ctor(ctx, JS_UNDEFINED, JS_CLASS_PROMISE);
    if (!JS_IsException(obj)) {
        JSShape *sh = JS_VALUE_GET_OBJ(obj)->shape;
        if (sh != ctx->promise_shape) {
            js_free_shape_null(ctx->rt, ctx->promise_shape);
            ctx->promise_shape = sh->is_hashed && sh->prop_size <= JS_PROPS_INSIDE_MAX ? js_dup_shape(sh) : NULL;
        }
    }
    return obj;
}

/// A promise of the class itself. Its shape counts the births as JS_NewObjectProtoClass() does, and is asked for anew at each 64th.
static inline JSValue js_promise_birth(JSContext *ctx)
{
    JSShape *sh = ctx->promise_shape;
    JSObject *p;

    if (unlikely(!sh || sh->births.left <= 1))
        return js_promise_born_slowly(ctx);
    sh->births.left--;
    p = js_birth(ctx, sh, (JSObject){ .extensible = true, .class_id = JS_CLASS_PROMISE }, 0);
    if (unlikely(!p))
        return JS_EXCEPTION;
    p->u.promise = (JSPromiseData){ .promise_result = { JS_UNDEFINED } };
    return JS_MKPTR(JS_TAG_OBJECT, p);
}
#endif
