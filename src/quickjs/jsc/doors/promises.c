/// The doors of library/promise.c and of the jobs of core/runtime.c on the new core, over JSPromise.c and JSMicrotask.c. In the unit of the engine. Behaviour and texts are those of today's bodies.
#include "WeakClassesDoors.h"
#include "RealmPromises.h"
#include "JSGenerator.h"
#include "NativeExecutable.h"
extern const ClassInfo JSFunctionWithFields_info;

static JSPromise *promiseOf(JSValueConst v) { return js_is_object(v) && JSValue_asCell(v)->type == JSPromiseType ? (JSPromise *)(void *)JSValue_asCell(v) : NULL; }
/// The caller of a door holds what it gets.
static JSValue held(const void *cell) { return js_dup(JSValue_fromCell(cell)); }

bool VM_catchException(VM *vm, JSValue *value)
{
    const Exception *e = (const Exception *)(const void *)VM_fields(vm)->exception;
    if (!e || VM_isTerminationException(vm, &e->cell) || JS_IsUncatchableError(js_exception_get(vm)))
        return false;
    *value = js_exception_take(vm);
    Heap_unprotect(vm, *value);
    return true;
}
void JSGlobalObject_throwTypeError(JSGlobalObject *ctx, const char *message) { JS_ThrowTypeError(ctx, "%s", message); }
JSValue JSGlobalObject_createTypeError(JSGlobalObject *ctx, const char *message)
{
    JS_ThrowTypeError(ctx, "%s", message);
    JSValue error = js_exception_take(ctx->rt);
    Heap_unprotect(ctx->rt, error);
    return error;
}
bool isReactionToStop(JSValue handler, JSValue reason) { return js_is_reaction_to_stop(handler, reason); }
static JSValue capabilityOf(JSContext *ctx, JSValueConst promise, JSValueConst *functions)
{
    JSValue capability = JS_NewObject(ctx);
    if (JS_IsException(capability))
        return capability;
    if (JS_DefinePropertyValue(ctx, capability, JS_ATOM_promise, js_dup(promise), JS_PROP_C_W_E) < 0 || JS_DefinePropertyValue(ctx, capability, JS_ATOM_resolve, js_dup(functions[0]), JS_PROP_C_W_E) < 0 ||
        JS_DefinePropertyValue(ctx, capability, JS_ATOM_reject, js_dup(functions[1]), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, capability);
        return JS_EXCEPTION;
    }
    return capability;
}
JSValue JSPromise_createNewPromiseCapability(JSGlobalObject *ctx, JSValue constructor)
{
    JSValue functions[2], promise = js_new_promise_capability(ctx, functions, constructor);
    if (JS_IsException(promise))
        return promise;
    JSValue capability = capabilityOf(ctx, promise, functions);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    JS_FreeValue(ctx, promise);
    Heap_unprotect(ctx->rt, capability);
    return capability;
}

/// The executor is a JSNativeStdFunction: its two values are what the constructor has called it with.
static JSValue js_new_promise_capability(JSContext *ctx, JSValue *resolving_funcs, JSValueConst ctor)
{
    if (JS_IsUndefined(ctor) || ctor == ctx->promise_ctor)
        return js_promise_new(ctx, JS_UNDEFINED, resolving_funcs);
    if (!JS_IsConstructor(ctx, ctor))
        return JS_ThrowTypeError(ctx, "argument is not a constructor");
    JSValue executor = js_promise_executor_new(ctx);
    if (JS_IsException(executor))
        return executor;
    JSValue promise = JS_CallConstructor(ctx, ctor, 1, &executor);
    const JSNativeStdFunction *f = (const JSNativeStdFunction *)(const void *)JSValue_asCell(executor);
    for (int i = 0; i < 2 && !JS_IsException(promise); i++) {
        if (JS_IsFunction(ctx, f->captures[i]))
            continue;
        JS_FreeValue(ctx, promise);
        promise = JS_ThrowTypeError(ctx, "executor did not take a %s function", i ? "reject" : "resolve");
    }
    for (int i = 0; i < 2 && !JS_IsException(promise); i++)
        resolving_funcs[i] = js_dup(f->captures[i]);
    JS_FreeValue(ctx, executor);
    return promise;
}

/// Only for the question whether it is one: nobody may read a field through it.
static JSPromiseData *js_promise_of(JSValueConst v) { return (JSPromiseData *)(void *)promiseOf(v); }
JSPromiseStateEnum JS_PromiseState(JSContext *ctx, JSValueConst promise)
{
    (void)ctx;
    JSPromise *p = promiseOf(promise);
    return !p ? JS_PROMISE_NOT_A_PROMISE : JSPromise_status(p) == JSPromise_Pending ? JS_PROMISE_PENDING : JSPromise_status(p) == JSPromise_Fulfilled ? JS_PROMISE_FULFILLED : JS_PROMISE_REJECTED;
}
JSValue JS_PromiseResult(JSContext *ctx, JSValueConst promise)
{
    (void)ctx;
    JSPromise *p = promiseOf(promise);
    return p ? js_dup(JSPromise_result(p)) : JS_UNDEFINED;
}
static void js_promise_set_handled(JSContext *ctx, JSValueConst promise)
{
    JSPromise *p = promiseOf(promise);
    if (!p)
        return;
    if (JSPromise_status(p) == JSPromise_Rejected && !JSPromise_isHandled(p))
        JSGlobalObject_promiseRejectionTracker(ctx, p, true);
    JSPromise_markAsHandled(p);
}
static bool js_promise_follows_std(JSContext *ctx, JSValueConst v)
{
    JSPromise *p = promiseOf(v);
    return p && ctx->std_promise_species && JSCell_structure(&p->object.cell)->realm == ctx && promiseSpeciesConstructor_isUntouched(p);
}
static bool js_promise_has_std_then(JSContext *ctx, JSValueConst v)
{
    JSPromise *p = promiseOf(v);
    return p && ctx->std_promise_then && JSCell_structure(&p->object.cell)->realm == ctx && JSPromise_isThenFastAndNonObservable(p);
}

static void fulfill_or_reject_promise(JSContext *ctx, JSValueConst promise, JSValueConst value, bool is_reject)
{
    JSPromise *p = promiseOf(promise);
    if (!p || JSPromise_status(p) != JSPromise_Pending)
        return;
    if (is_reject)
        JSPromise_rejectPromise(ctx->rt, p, value);
    else
        JSPromise_fulfillPromise(ctx->rt, p, value);
}
static JSValue js_promise_settle(JSContext *ctx, JSValueConst promise, JSValueConst resolution, bool is_reject)
{
    JSPromise *p = promiseOf(promise);
    if (is_reject)
        JSPromise_reject(ctx->rt, p, resolution);
    else
        JSPromise_resolve(JSCell_structure(&p->object.cell)->realm, p, resolution);
    return JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
}
static void holdBoth(JSValue *functions, ResolvingFunctions both)
{
    functions[0] = held(both.resolve);
    functions[1] = held(both.reject);
}
static int js_create_resolving_functions(JSContext *ctx, JSValue *resolving_funcs, JSValueConst promise)
{
    holdBoth(resolving_funcs, JSPromise_createResolvingFunctions(ctx, promiseOf(promise)));
    return 0;
}
static JSValue js_promise_new(JSContext *ctx, JSValueConst new_target, JSValue *resolving_funcs)
{
    Structure *s = JSGlobalObject_promiseStructure(ctx);
    if (js_is_object(new_target) && new_target != ctx->promise_ctor) {
        JSObject *target = (JSObject *)(void *)JSValue_asCell(new_target);
        JSGlobalObject *realm = getFunctionRealm(ctx, target);
        s = realm ? InternalFunction_createSubclassStructure(ctx, target, JSGlobalObject_promiseStructure(realm)) : NULL;
        if (!s)
            return JS_EXCEPTION;
    }
    JSValue promise = held(JSPromise_create(ctx->rt, s));
    if (resolving_funcs)
        holdBoth(resolving_funcs, JSPromise_createFirstResolvingFunctions(ctx, promiseOf(promise)));
    return promise;
}
/// `functions`: twice the promise that is settled, its two functions, or twice null or undefined if nobody wants to know. ValueEmpty as a handler hands the outcome on.
static int perform_promise_then(JSContext *ctx, JSValueConst promise, JSValueConst *handlers, JSValueConst *functions)
{
    JSPromise *p = promiseOf(promise), *to = promiseOf(functions[0]);
    if (handlers[0] == ValueEmpty) {
        JSPromise_performPromiseThenWithInternalMicrotask(ctx->rt, p, InternalMicrotask_PromiseResolveWithoutHandlerJob, &to->object.cell, ValueUndefined, ValueEmpty);
        return 0;
    }
    JSValue settles = to ? js_dup(functions[0]) : js_is_object(functions[0]) ? capabilityOf(ctx, JS_UNDEFINED, functions) : JS_UNDEFINED;
    if (JS_IsException(settles))
        return -1;
    JSPromise_performPromiseThen(ctx, p, handlers[0], handlers[1], settles);
    JS_FreeValue(ctx, settles);
    return 0;
}
JSValue js_promise_then(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    JSPromise *p = promiseOf(this_val);
    if (!p)
        return JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_PROMISE);
    JSObject *constructor = promiseSpeciesConstructor(ctx, &p->object);
    if (!constructor)
        return JS_EXCEPTION;
    if (constructor == JSGlobalObject_promiseConstructor(ctx)) {
        JSValue result = held(JSPromise_create(ctx->rt, JSGlobalObject_promiseStructure(ctx)));
        JSPromise_performPromiseThen(ctx, p, argv[0], argv[1], result);
        return result;
    }
    JSValue functions[2], result = js_new_promise_capability(ctx, functions, JSValue_fromCell(constructor));
    if (JS_IsException(result))
        return result;
    int failed = perform_promise_then(ctx, this_val, argv, functions);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    if (!failed)
        return result;
    JS_FreeValue(ctx, result);
    return JS_EXCEPTION;
}
static JSValue js_promise_follow_member(JSContext *ctx, JSValueConst ctor_of_all, JSValue promise, bool was_given, JSValueConst *handlers)
{
    JSValueConst nowhere[2] = { JS_NULL, JS_NULL };
    bool direct = ctx->std_promise_resolve && js_is_untouched(ctx, NULL, Untouched_promiseResolve) && ctor_of_all == ctx->promise_ctor && js_promise_has_std_then(ctx, promise);
    if (direct && !js_promise_follows_std(ctx, promise) && (was_given || JSPromise_status(promiseOf(promise)) != JSPromise_Fulfilled)) {
        JSObject *constructor = promiseSpeciesConstructor(ctx, &promiseOf(promise)->object);
        if (!constructor) {
            JS_FreeValue(ctx, promise);
            return JS_EXCEPTION;
        }
        direct = constructor == JSGlobalObject_promiseConstructor(ctx);
    }
    if (!direct)
        return JS_InvokeFree(ctx, promise, JS_ATOM_then, 2, handlers);
    int failed = perform_promise_then(ctx, promise, handlers, nowhere);
    JS_FreeValue(ctx, promise);
    return failed ? JS_EXCEPTION : JS_UNDEFINED;
}
static JSValue js_promise_all_resolve_element(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *func_data)
{
    JSValue ret = js_promise_all_take_element(ctx, this_val, argc, argv, magic, func_data);
    JSValueConst f = func_data[3];
    if (!JS_IsException(ret) || js_is_stopped(ctx) || !js_is_object(f) || JSCell_classInfo(JSValue_asCell(f)) != &JSFunctionWithFields_info)
        return ret;
    JSPromise *p = promiseOf(((JSFunctionWithFields *)(void *)JSValue_asCell(f))->internalFields[FunctionField_ResolvingPromise]);
    if (!p || JSPromise_flags(p) & JSPromise_isFirstResolvingFunctionCalledFlag)
        return ret;
    JSValue error = JS_GetException(ctx);
    JSPromise_reject(ctx->rt, p, error);
    JS_FreeValue(ctx, error);
    return JS_UNDEFINED;
}
static JSValue js_promise_finally_directly(JSContext *ctx, JSValueConst promise, JSValueConst on_finally)
{
    JSValue result = held(JSPromise_create(ctx->rt, JSGlobalObject_promiseStructure(ctx))), handlers[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValueConst data[2] = { on_finally, result };
    for (int i = 0; i < 2; i++) {
        handlers[i] = JS_NewCFunctionData(ctx, js_promise_finally_job, 1, i, 2, data);
        if (JS_IsException(handlers[i])) {
            JS_FreeValue(ctx, handlers[0]);
            JS_FreeValue(ctx, result);
            return JS_EXCEPTION;
        }
    }
    JSPromise_performPromiseThen(ctx, promiseOf(promise), handlers[0], handlers[1], result);
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    return result;
}
/// JavaScriptCore gives each job the context that it was made in; a job that passes something on has none.
static void js_leave_async_context(JSContext *ctx)
{
    if (!ctx->holds_jobs)
        ctx->rt->async_context = ctx->rt->async_context_of_jobs;
}

/// Jobs. The active context is a root of the runtime and has no protection of its own: `async_context` goes over and is let go of at once.
void JS_SetAsyncContext(JSRuntime *rt, JSValue async_context)
{
    rt->async_context = async_context;
    Heap_unprotect(rt, async_context);
}
_Static_assert(sizeof(JSJobFunc *) == sizeof(OpaqueJobFunction *), "a job of the host runs as it is");
static int js_try_enqueue_job(JSContext *ctx, JSJobFunc *job_func, int argc, JSValueConst *argv, JSValueConst async_context)
{
    assert(!ctx->rt->in_free);
    return JSGlobalObject_queueOpaqueJob(ctx, (OpaqueJobFunction *)job_func, argc, argv, async_context) ? 0 : -1;
}
static bool js_release_held_job(JSContext *ctx) { return JSGlobalObject_releaseHeldJob(ctx); }
static void js_hold_jobs(JSContext *ctx)
{
    ctx->holds_jobs = ctx->promises.keepsJobs = ctx->rt->has_held_jobs = true;
    ctx->std_promise_then = ctx->std_promise_species = ctx->std_promise_resolve = false;
}
bool JS_IsJobPending(JSRuntime *rt) { return rt->promises.queue.count || WeakClasses_hasScheduledWork(rt); }
JSContext *JS_GetPendingJobContext(JSRuntime *rt)
{
    const MicrotaskQueue *q = &rt->promises.queue;
    return q->count ? q->tasks[q->head].realm : NULL;
}
/// The realm is held by the stack of whoever calls, which the collector reads: it is there in any case, and never NULL.
int JS_ExecutePendingJob(JSRuntime *rt, JSContext **pctx)
{
    *pctx = NULL;
    if (!VM_runOneMicrotask(rt, pctx))
        return VM_runDeferredWork(rt, pctx);
    return JS_HasException(*pctx) ? -1 : 1;
}

/// Nobody else gives these two yet (the interpreter and ProxyObject.c ask too).
