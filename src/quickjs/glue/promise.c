#include "promise.h"
#include "../module.h"

void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
LkValue JSGlobalObject__tryTakeException(JSContext *ctx);
void Bun__handleRejectedPromise(JSContext *ctx, LkValue promise, LkValue rejection_owner);
void Bun__handleHandledPromise(JSContext *ctx, LkValue promise);
void Bun__NativePromiseContext__destroy(void *native, uint8_t tag);
const void *Bun__VmHandle__retain(void *bun_vm);
void Bun__VmHandle__release(const void *handle);
bool Bun__VmHandle__scriptAllowed(const void *handle);
bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx);
bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx);
bool JSC__VM__executionForbidden(JSRuntime *rt);

typedef LkValue PromiseProducer(void *opaque, JSContext *ctx);

typedef struct PromiseHandler {
    JSContext *realm;
    LkHostFunction *function;
    JSValue context;
} PromiseHandler;

typedef struct PromiseNativeContext {
    void *native;
    uint8_t tag;
    bool holds;
} PromiseNativeContext;

typedef struct PromiseRejection {
    JSValue promise;
    JSValue owner;
    JSValue async_context;
} PromiseRejection;

/// The rejections that wait before the handled ones among them are dropped. After that it takes twice as many as were left.
#define PROMISE_REJECTIONS_BEFORE_A_SWEEP 64

typedef struct PromiseRejections {
    PromiseRejection *entries;
    size_t length;
    size_t capacity;
    size_t sweep_at;
} PromiseRejections;

typedef struct PromiseState {
    bool ready;
    JSClassID handler_class;
    const LkClass *frame_class;
    const LkClass *native_context_class;
    const LkClass *tick_queue_class;
    const LkModuleGraphHooks *graphs;
    const void *vm_handle;
    PromiseRejections rejected;
    PromiseRejections held;
    JSValue reported;
    JSValue escaped;
    JSContext *realm_of_new_tick_queue;
    JSContext *reporting_realm;
    uint32_t running_jobs;
    /// The jobs of a FinalizationRegistry that were queued after a drain had come to the first of them. The next drain takes them over.
    struct list_head later_cleanups;
} PromiseState;

typedef struct PromiseRealm {
    JSValue tick_queue;
} PromiseRealm;

enum { PROMISE_FRAME_CALLBACK, PROMISE_FRAME_CONTEXT, PROMISE_FRAME_SLOTS };
enum { PROMISE_TICKS_SCHEDULED, PROMISE_TICKS_QUEUE, PROMISE_TICKS_DRAIN, PROMISE_TICKS_SLOTS };
enum { PROMISE_DRAINED = 0, PROMISE_STOPPED = 1, PROMISE_EXCEPTION_PENDING = 2 };

static void promise_rejection_free(JSRuntime *rt, PromiseRejection *entry)
{
    JS_FreeValueRT(rt, entry->promise);
    JS_FreeValueRT(rt, entry->owner);
    JS_FreeValueRT(rt, entry->async_context);
}

static void promise_rejections_clear(JSRuntime *rt, PromiseRejections *list)
{
    PromiseRejections old = *list;
    *list = (PromiseRejections){ 0 };
    for (size_t i = 0; i < old.length; i++)
        promise_rejection_free(rt, &old.entries[i]);
    free(old.entries);
}

static void promise_requeue_cleanups(JSRuntime *rt, PromiseState *state)
{
    while (!list_empty(&state->later_cleanups)) {
        struct list_head *el = state->later_cleanups.next;
        list_del(el);
        list_add_tail(el, &rt->job_list);
    }
}

static void promise_state_release(JSRuntime *rt, void *opaque)
{
    PromiseState *state = opaque;
    promise_requeue_cleanups(rt, state);
    promise_rejections_clear(rt, &state->rejected);
    promise_rejections_clear(rt, &state->held);
    JSValue reported = state->reported;
    JSValue escaped = state->escaped;
    JSContext *realm = state->realm_of_new_tick_queue;
    state->reported = JS_UNDEFINED;
    state->escaped = JS_UNINITIALIZED;
    state->realm_of_new_tick_queue = NULL;
    JSContext *reporting_realm = state->reporting_realm;
    state->reporting_realm = NULL;
    JS_FreeValueRT(rt, reported);
    JS_FreeValueRT(rt, escaped);
    if (realm)
        JS_FreeContext(realm);
    if (reporting_realm)
        JS_FreeContext(reporting_realm);
}

static void promise_state_destroy(JSRuntime *rt, void *opaque)
{
    PromiseState *state = opaque;
    promise_state_release(rt, state);
    if (state->vm_handle)
        Bun__VmHandle__release(state->vm_handle);
}

static const LkStateOps promise_state_ops = {
    .size = sizeof(PromiseState),
    .release = promise_state_release,
    .destroy = promise_state_destroy,
};

static void promise_native_context_finalize(void *opaque)
{
    PromiseNativeContext *context = opaque;
    if (context->native)
        Bun__NativePromiseContext__destroy(context->native, context->tag);
    free(context);
}

static JSValue promise_handler_call(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags);

static void promise_handler_finalizer(JSRuntime *rt, JSValueConst v)
{
    JSClassID id;
    PromiseHandler *handler = JS_GetAnyOpaque(v, &id);
    if (!handler)
        return;
    JS_FreeValueRT(rt, handler->context);
    JS_FreeContext(handler->realm);
    js_free_rt(rt, handler);
}

static void promise_handler_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    JSClassID id;
    PromiseHandler *handler = JS_GetAnyOpaque(v, &id);
    if (!handler)
        return;
    JS_MarkValue(rt, handler->context, mark);
    mark(rt, &handler->realm->header);
}

static __attribute__((noinline)) PromiseState *promise_state_first(JSRuntime *rt)
{
    PromiseState *state = lk_runtime_state(rt, LK_UNIT_PROMISE, &promise_state_ops);
    if (state->ready)
        return state;
    state->ready = true;
    state->reported = JS_UNDEFINED;
    state->escaped = JS_UNINITIALIZED;
    init_list_head(&state->later_cleanups);
    lk_register_internal_class(lk_runtime_of(rt), &state->handler_class, &(JSClassDef){
        .class_name = "Function",
        .finalizer = promise_handler_finalizer,
        .gc_mark = promise_handler_mark,
        .call = promise_handler_call,
    });
    state->frame_class = lk_class_register(rt, "AsyncContextFrame", PROMISE_FRAME_SLOTS, NULL);
    state->native_context_class = lk_class_register(rt, "NativePromiseContext", 1, promise_native_context_finalize);
    state->tick_queue_class = lk_class_register(rt, "NextTickQueue", PROMISE_TICKS_SLOTS, NULL);
    return state;
}

/// promise_state() in place, for what runs with each request.
static __attribute__((always_inline)) inline PromiseState *promise_state_here(JSRuntime *rt)
{
    PromiseState *state = lk_runtime_of(rt)->states[LK_UNIT_PROMISE].state;
    return likely(state && state->ready) ? state : promise_state_first(rt);
}

static __attribute__((noinline)) PromiseState *promise_state(JSRuntime *rt)
{
    return promise_state_here(rt);
}

static void promise_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    JS_MarkValue(rt, ((PromiseRealm *)opaque)->tick_queue, mark);
}

static void promise_realm_release(JSRuntime *rt, void *opaque)
{
    PromiseRealm *realm = opaque;
    JSValue queue = realm->tick_queue;
    realm->tick_queue = JS_UNDEFINED;
    JS_FreeValueRT(rt, queue);
}

static const LkStateOps promise_realm_ops = {
    .size = sizeof(PromiseRealm),
    .mark = promise_realm_mark,
    .release = promise_realm_release,
};

static bool promise_vm_is_stopped(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    PromiseState *state = promise_state_here(runtime->rt);
    if (!state->vm_handle)
        state->vm_handle = Bun__VmHandle__retain(runtime->bun_vm);
    return !Bun__VmHandle__scriptAllowed(state->vm_handle) || JSC__VM__executionForbidden(runtime->rt);
}

static void promise_report(JSContext *ctx, JSValue error)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    Bun__reportUnhandledError(ctx, lk_own(ctx, error));
    lk_scope_close(runtime, mark);
}

/// Reports what is pending together with the async context that it was thrown in.
static void promise_report_pending(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    promise_report(ctx, js_dup(lk_decode(JSGlobalObject__tryTakeException(ctx))));
    lk_scope_close(runtime, mark);
}

static JSPromiseData *promise_data(LkValue promise)
{
    return js_promise_of(lk_decode(promise));
}

static LkValue promise_create(JSContext *ctx)
{
    JSValue promise = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_PROMISE], JS_CLASS_PROMISE);
    if (JS_IsException(promise))
        abort();
    return lk_own(ctx, promise);
}

static bool promise_claim(LkValue promise)
{
    JSPromiseData *data = promise_data(promise);
    if (!data || data->promise_state != JS_PROMISE_PENDING || !JS_IsUndefined(WriteBarrier_get(&data->promise_result)))
        return false;
    WriteBarrier_initialize(&data->promise_result, JS_TRUE);
    return true;
}

static void promise_settle(JSContext *ctx, LkValue promise, LkValue value, bool is_reject)
{
    fulfill_or_reject_promise(ctx, lk_decode(promise), lk_decode(value), is_reject);
}

static void promise_reject(JSContext *ctx, LkValue promise, LkValue reason)
{
    if (promise_claim(promise))
        promise_settle(ctx, promise, reason, true);
}

static bool promise_reject_with_pending(JSContext *ctx, LkValue promise)
{
    if (JS_IsUncatchableError(ctx->rt->current_exception))
        return false;
    promise_settle(ctx, promise, lk_own(ctx, JS_GetException(ctx)), true);
    return true;
}

static void promise_resolve(JSContext *ctx, LkValue promise, LkValue value)
{
    if (!promise_claim(promise))
        return;
    JSValueConst resolution = lk_decode(value);
    if (!JS_IsObject(resolution)) {
        promise_settle(ctx, promise, value, false);
        return;
    }
    if (promise == value) {
        JS_ThrowTypeError(ctx, "Cannot resolve a promise with itself");
        promise_reject_with_pending(ctx, promise);
        return;
    }
    JSValue then = JS_GetProperty(ctx, resolution, JS_ATOM_then);
    if (JS_IsException(then)) {
        promise_reject_with_pending(ctx, promise);
        return;
    }
    if (JS_IsFunction(ctx, then)) {
        JSValueConst arguments[] = { lk_decode(promise), resolution, then };
        if (JS_EnqueueJob(ctx, js_promise_resolve_thenable_job, 3, arguments) < 0)
            promise_reject_with_pending(ctx, promise);
    } else {
        promise_settle(ctx, promise, value, false);
    }
    JS_FreeValue(ctx, then);
}

static LkValue promise_fulfilled_with(JSContext *ctx, LkValue value)
{
    LkValue promise = promise_create(ctx);
    promise_settle(ctx, promise, value, false);
    return promise;
}

static LkValue promise_rejected_with(JSContext *ctx, LkValue reason)
{
    LkValue promise = promise_create(ctx);
    promise_reject(ctx, promise, reason);
    return promise;
}

static LkValue promise_from_value(JSContext *ctx, LkValue value)
{
    JSValueConst resolution = lk_decode(value);
    return lk_own(ctx, js_promise_resolve(ctx, ctx->promise_ctor, 1, &resolution, 0));
}

static JSValue promise_handler_create(JSContext *ctx, LkHostFunction *function, LkValue context)
{
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, promise_state(ctx->rt)->handler_class);
    if (JS_IsException(object))
        return object;
    PromiseHandler *handler = js_malloc(ctx, sizeof(*handler));
    if (!handler) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    handler->realm = JS_DupContext(ctx);
    handler->function = function;
    handler->context = context == LK_EMPTY ? JS_UNDEFINED : lk_dup(context);
    JS_SetOpaque(object, handler);
    return object;
}

static JSValue promise_handler_call(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    if (js_check_native_recursion(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx);
    LkRuntime *runtime = lk_runtime(ctx);
    PromiseState *state = promise_state(runtime->rt);
    PromiseHandler *handler = JS_GetOpaque(callee, state->handler_class);
    LkValue arguments[] = { argc > 0 ? lk_peek(argv[0]) : LK_UNDEFINED, lk_peek(handler->context) };
    LkCallFrame frame = {
        .ctx = handler->realm,
        .callee = lk_peek(callee),
        .this_value = LK_UNDEFINED,
        .new_target = LK_UNDEFINED,
        .argc = arguments[1] == LK_UNDEFINED || arguments[1] == LK_NULL ? 1 : 2,
        .argv = arguments,
    };
    size_t mark = lk_scope_open(runtime);
    handler->function(frame.ctx, &frame);
    lk_settle(runtime, mark);
    runtime->depth--;
    if (!JS_HasException(ctx))
        return JS_UNDEFINED;
    if (JS_IsUncatchableError(runtime->rt->current_exception))
        return JS_EXCEPTION;
    JSValue previous = state->escaped;
    state->escaped = JS_GetException(ctx);
    JS_FreeValue(ctx, previous);
    return JS_UNDEFINED;
}

static bool promise_react(JSContext *ctx, LkValue promise, LkHostFunction *on_fulfilled, LkHostFunction *on_rejected, LkValue context)
{
    JSValue handlers[] = { promise_handler_create(ctx, on_fulfilled, context), JS_UNDEFINED };
    if (JS_IsException(handlers[0]))
        return false;
    int result = -1;
    handlers[1] = promise_handler_create(ctx, on_rejected, context);
    if (!JS_IsException(handlers[1])) {
        JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
        result = perform_promise_then(ctx, lk_decode(promise), vc(handlers), nobody);
    }
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    return result == 0;
}

static LkValue promise_pipe_fulfilled(JSContext *ctx, LkCallFrame *frame)
{
    promise_settle(ctx, frame->argv[1], frame->argv[0], false);
    return LK_UNDEFINED;
}

static LkValue promise_pipe_rejected(JSContext *ctx, LkCallFrame *frame)
{
    promise_settle(ctx, frame->argv[1], frame->argv[0], true);
    return LK_UNDEFINED;
}

LkValue JSC__JSPromise__create(JSContext *ctx)
{
    return promise_create(ctx);
}

LkValue JSC__JSPromise__resolvedPromise(JSContext *ctx, LkValue value)
{
    return promise_fulfilled_with(ctx, value);
}

LkValue JSC__JSPromise__resolvedPromiseValue(JSContext *ctx, LkValue value)
{
    return promise_fulfilled_with(ctx, value);
}

LkValue JSC__JSInternalPromise__resolvedPromise(JSContext *ctx, LkValue value)
{
    return promise_from_value(ctx, value);
}

LkValue JSC__JSPromise__rejectedPromise(JSContext *ctx, LkValue reason)
{
    return reason == LK_EMPTY ? promise_create(ctx) : promise_rejected_with(ctx, reason);
}

void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value)
{
    promise_resolve(ctx, promise, value);
}

void JSC__JSPromise__reject(LkValue promise, JSContext *ctx, LkValue reason)
{
    promise_reject(ctx, promise, reason);
}

void JSC__JSPromise__rejectAsHandled(LkValue promise, JSContext *ctx, LkValue reason)
{
    if (!promise_claim(promise))
        return;
    promise_data(promise)->is_handled = true;
    promise_settle(ctx, promise, reason, true);
}

uint32_t JSC__JSPromise__status(LkValue promise)
{
    return promise_data(promise)->promise_state;
}

LkValue JSC__JSPromise__result(LkValue promise, JSRuntime *rt)
{
    JSPromiseData *data = promise_data(promise);
    if (data->promise_state == JS_PROMISE_PENDING)
        return LK_EMPTY;
    if (data->promise_state == JS_PROMISE_REJECTED && data->is_derived)
        data->is_handled = true;
    return lk_own_runtime(lk_runtime_of(rt), js_dup(WriteBarrier_get(&data->promise_result)));
}

void JSC__JSPromise__setHandled(LkValue promise)
{
    promise_data(promise)->is_handled = true;
}

void JSC__JSPromise__pipeFrom(LkValue promise, JSContext *ctx, LkValue from)
{
    if (promise_claim(promise) && !promise_react(ctx, from, promise_pipe_fulfilled, promise_pipe_rejected, promise))
        WriteBarrier_initialize(&promise_data(promise)->promise_result, JS_UNDEFINED);
}

void JSC__JSValue___then(LkValue value, JSContext *ctx, LkValue context, LkHostFunction *on_fulfilled, LkHostFunction *on_rejected)
{
    if (promise_data(value))
        promise_react(ctx, value, on_fulfilled, on_rejected, context);
}

LkValue JSC__JSPromise__wrap(JSContext *ctx, void *opaque, PromiseProducer *produce)
{
    LkValue result = produce(opaque, ctx);
    if (!JS_HasException(ctx)) {
        if (promise_data(result))
            return lk_own(ctx, lk_dup(result));
        if (JS_IsError(lk_decode(result)))
            return promise_rejected_with(ctx, result);
        LkValue promise = promise_from_value(ctx, result);
        if (promise != LK_EMPTY)
            return promise;
    }
    if (JS_IsUncatchableError(ctx->rt->current_exception))
        return LK_EMPTY;
    return promise_rejected_with(ctx, lk_own(ctx, JS_GetException(ctx)));
}

void JSC__AnyPromise__wrap(JSContext *ctx, LkValue promise, void *opaque, PromiseProducer *produce)
{
    LkValue result = produce(opaque, ctx);
    if (JS_HasException(ctx)) {
        if (!JS_IsUncatchableError(ctx->rt->current_exception))
            promise_reject(ctx, promise, lk_own(ctx, JS_GetException(ctx)));
        return;
    }
    if (JS_IsError(lk_decode(result)))
        promise_reject(ctx, promise, result);
    else
        promise_resolve(ctx, promise, result);
}

LkValue Bun__NativePromiseContext__create(JSContext *ctx, void *native, uint8_t tag, LkValue held)
{
    PromiseNativeContext *context = calloc(1, sizeof(*context));
    if (!context)
        abort();
    context->native = native;
    context->tag = tag;
    context->holds = held != LK_EMPTY;
    const LkClass *class_info = promise_state(ctx->rt)->native_context_class;
    JSValue object = lk_instance_create(ctx, class_info, JS_NULL, context);
    if (JS_IsException(object))
        abort();
    if (context->holds)
        lk_instance_set_slot(lk_runtime(ctx), lk_instance_of(object, class_info), 0, lk_dup(held));
    return lk_own(ctx, object);
}

static LkInstance *promise_native_context(LkValue value)
{
    return lk_instance_of(lk_decode(value), promise_state(lk_thread_runtime->rt)->native_context_class);
}

void *Bun__NativePromiseContext__take(LkValue value)
{
    PromiseNativeContext *context = promise_native_context(value)->native;
    void *native = context->native;
    context->native = NULL;
    return native;
}

LkValue Bun__NativePromiseContext__takeHeld(LkValue value)
{
    LkInstance *instance = promise_native_context(value);
    PromiseNativeContext *context = instance->native;
    if (!context->holds)
        return LK_EMPTY;
    context->holds = false;
    LkValue held = lk_own_runtime(lk_thread_runtime, js_dup(instance->slots[0]));
    lk_instance_set_slot(lk_thread_runtime, instance, 0, JS_UNDEFINED);
    return held;
}

static LkValue promise_same(LkValue value)
{
    return lk_own_runtime(lk_thread_runtime, lk_dup(value));
}

static LkInstance *promise_frame(LkValue value)
{
    return lk_instance_of(lk_decode(value), promise_state(lk_thread_runtime->rt)->frame_class);
}

static LkValue promise_frame_create(JSContext *ctx, LkValue callback, LkValue async_context)
{
    LkRuntime *runtime = lk_runtime(ctx);
    const LkClass *class_info = promise_state(runtime->rt)->frame_class;
    JSValue object = lk_instance_create(ctx, class_info, JS_NULL, NULL);
    if (JS_IsException(object))
        abort();
    LkInstance *frame = lk_instance_of(object, class_info);
    lk_instance_set_slot(runtime, frame, PROMISE_FRAME_CALLBACK, lk_dup(callback));
    lk_instance_set_slot(runtime, frame, PROMISE_FRAME_CONTEXT, lk_dup(async_context));
    return lk_own(ctx, object);
}

static LkValue promise_current_context(JSContext *ctx)
{
    return lk_own(ctx, JS_GetAsyncContext(ctx->rt));
}

static void promise_enter_context(JSContext *ctx, LkValue async_context)
{
    JS_SetAsyncContext(ctx->rt, lk_dup(async_context));
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    if (graphs)
        graphs->entered(ctx, async_context);
}

static bool promise_context_is_stopped(JSContext *ctx, LkInstance *frame)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    return graphs && graphs->is_stopped(ctx, lk_peek(frame->slots[PROMISE_FRAME_CONTEXT]));
}

LkValue AsyncContextFrame__withAsyncContextIfNeeded(JSContext *ctx, LkValue callback)
{
    if (JS_IsUndefined(ctx->rt->async_context) || promise_frame(callback))
        return promise_same(callback);
    return promise_frame_create(ctx, callback, lk_peek(ctx->rt->async_context));
}

LkValue AsyncContextFrame__withAsyncContext(JSContext *ctx, LkValue callback)
{
    return promise_frame_create(ctx, callback, lk_peek(ctx->rt->async_context));
}

LkValue AsyncContextFrame__withGraphContextIfNeeded(JSContext *ctx, LkValue callback)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    LkValue graph_frame = graphs ? graphs->current_frame(ctx) : LK_EMPTY;
    if (graph_frame == LK_EMPTY || promise_frame(callback))
        return promise_same(callback);
    return promise_frame_create(ctx, callback, graph_frame);
}

LkValue AsyncContextFrame__callbackOf(LkValue stored)
{
    LkInstance *frame = promise_frame(stored);
    return frame ? lk_own_runtime(lk_thread_runtime, js_dup(frame->slots[PROMISE_FRAME_CALLBACK])) : promise_same(stored);
}

bool AsyncContextFrame__isOfStoppedGraph(JSContext *ctx, LkValue stored)
{
    LkInstance *frame = promise_frame(stored);
    return frame && promise_context_is_stopped(ctx, frame);
}

bool Bun__JSValue__isAsyncContextFrame(LkValue value)
{
    return promise_frame(value) != NULL;
}

LkValue AsyncContextFrame__contextOf(LkValue stored)
{
    LkInstance *frame = promise_frame(stored);
    return frame ? lk_own_runtime(lk_thread_runtime, js_dup(frame->slots[PROMISE_FRAME_CONTEXT])) : LK_UNDEFINED;
}

LkValue Bun__AsyncContext__currentStores(JSContext *ctx)
{
    LkValue current = promise_current_context(ctx);
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    return graphs && current != LK_UNDEFINED ? graphs->without_graphs(ctx, current) : current;
}

LkValue Bun__AsyncContext__enter(JSContext *ctx, LkValue snapshot)
{
    LkValue previous = promise_current_context(ctx);
    if (snapshot != previous)
        promise_enter_context(ctx, snapshot);
    return previous;
}

void Bun__AsyncContext__leave(JSContext *ctx, LkValue previous)
{
    promise_enter_context(ctx, previous);
}

LkValue lk_call_with_async_context(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    if (!lk_is_heap(function) || promise_vm_is_stopped(ctx))
        return LK_UNDEFINED;
    if (likely(argc <= LK_FEW_ARGUMENTS && lk_is_plain_function(function))) {
        JSValueConst arguments[LK_FEW_ARGUMENTS];
        for (uint32_t i = 0; i < argc; i++)
            arguments[i] = lk_decode(argv[i]);
        return lk_own(ctx, JS_Call(ctx, lk_decode(function), lk_decode(this_value), (int)argc, arguments));
    }
    LkInstance *frame = promise_frame(function);
    if (!frame)
        return lk_call(ctx, function, this_value, argc, argv);
    if (promise_context_is_stopped(ctx, frame))
        return LK_UNDEFINED;
    LkValue callback = lk_own(ctx, js_dup(frame->slots[PROMISE_FRAME_CALLBACK]));
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JS_SetAsyncContext(ctx->rt, js_dup(frame->slots[PROMISE_FRAME_CONTEXT]));
    LkValue result = lk_call(ctx, callback, this_value, argc, argv);
    JS_SetAsyncContext(ctx->rt, previous);
    return result;
}

bool lk_script_is_running(JSRuntime *rt)
{
    return rt->current_stack_frame || promise_state_here(rt)->running_jobs;
}

void lk_drop_async_context_at_event_loop(JSContext *ctx)
{
    if (lk_script_is_running(ctx->rt))
        return;
    const LkModuleGraphHooks *graphs = promise_state_here(ctx->rt)->graphs;
    JS_SetAsyncContext(ctx->rt, graphs ? lk_dup(graphs->context_at_event_loop(ctx)) : JS_UNDEFINED);
}

static bool promise_is_handled(const PromiseRejection *entry)
{
    return promise_data(lk_peek(entry->promise))->is_handled;
}

static void promise_rejections_reserve(PromiseRejections *list, size_t capacity)
{
    if (capacity <= list->capacity)
        return;
    PromiseRejection *entries = realloc(list->entries, capacity * sizeof(*entries));
    if (!entries)
        abort();
    list->entries = entries;
    list->capacity = capacity;
}

static void promise_rejections_append(PromiseRejections *list, PromiseRejection entry)
{
    if (list->length == list->capacity)
        promise_rejections_reserve(list, list->capacity ? list->capacity * 2 : 16);
    list->entries[list->length++] = entry;
}

static PromiseRejections promise_rejections_take_unhandled(JSRuntime *rt, PromiseRejections *list, size_t mark)
{
    PromiseRejections taken = { 0 };
    PromiseRejections handled = { 0 };
    for (size_t i = mark; i < list->length; i++)
        promise_rejections_append(promise_is_handled(&list->entries[i]) ? &handled : &taken, list->entries[i]);
    list->length = mark;
    list->sweep_at = 0;
    promise_rejections_clear(rt, &handled);
    return taken;
}

static void promise_rejections_put_first(PromiseRejections *list, PromiseRejections first)
{
    PromiseRejections later = *list;
    *list = first;
    for (size_t i = 0; i < later.length; i++)
        promise_rejections_append(list, later.entries[i]);
    free(later.entries);
}

static void promise_was_rejected(JSContext *ctx, PromiseState *state, JSValueConst promise)
{
    PromiseRejections *list = &state->rejected;
    if (list->length >= PROMISE_REJECTIONS_BEFORE_A_SWEEP && list->length >= list->sweep_at) {
        PromiseRejections unhandled = promise_rejections_take_unhandled(ctx->rt, list, 0);
        promise_rejections_put_first(list, unhandled);
        list->sweep_at = 2 * list->length;
    }
    LkValue owner = state->graphs ? state->graphs->rejecting(ctx) : LK_NULL;
    promise_rejections_append(list, (PromiseRejection){
        .promise = js_dup(promise),
        .owner = lk_dup(owner),
        .async_context = JS_GetAsyncContext(ctx->rt),
    });
}

static void promise_was_handled(JSContext *ctx, PromiseState *state, JSValueConst promise)
{
    PromiseRejections *list = &state->rejected;
    if (list->length && JS_VALUE_GET_PTR(list->entries[list->length - 1].promise) == JS_VALUE_GET_PTR(promise)) {
        do {
            PromiseRejection last = list->entries[--list->length];
            promise_rejection_free(ctx->rt, &last);
        } while (list->length && promise_is_handled(&list->entries[list->length - 1]));
        return;
    }
    if (JS_IsUndefined(state->reported))
        return;
    if (state->reporting_realm && JS_VALUE_GET_BOOL(js_map_has(ctx, state->reported, 1, &promise, MAGIC_SET | MAGIC_WEAK)))
        Bun__handleHandledPromise(state->reporting_realm, lk_peek(promise));
}

static void promise_rejection_tracker(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool is_handled, void *opaque)
{
    PromiseState *state = promise_state(ctx->rt);
    if (is_handled)
        promise_was_handled(ctx, state, promise);
    else
        promise_was_rejected(ctx, state, promise);
}

static void promise_mark_reported(JSContext *ctx, PromiseState *state, JSValueConst promise)
{
    if (JS_IsUndefined(state->reported)) {
        JSValue set = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET | MAGIC_WEAK);
        if (JS_IsException(set) || JS_SetPrototype(ctx, set, JS_NULL) < 0)
            abort();
        state->reported = set;
    }
    JSValue result = js_map_set(ctx, state->reported, 1, &promise, MAGIC_SET | MAGIC_WEAK);
    if (JS_IsException(result))
        abort();
    JS_FreeValue(ctx, result);
}

static void promise_report_rejection(JSContext *ctx, PromiseState *state, const PromiseRejection *entry, JSValueConst outer)
{
    promise_mark_reported(ctx, state, entry->promise);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue async_context = lk_peek(entry->async_context);
    if (state->graphs && async_context != LK_UNDEFINED)
        async_context = state->graphs->without_graphs(ctx, async_context);
    JS_SetAsyncContext(ctx->rt, async_context == LK_UNDEFINED ? js_dup(outer) : lk_dup(async_context));
    Bun__handleRejectedPromise(ctx, lk_peek(entry->promise), lk_peek(entry->owner));
    if (JS_HasException(ctx) && !JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        promise_report_pending(ctx);
    lk_scope_close(runtime, mark);
}

void lk_promise_forget_realm(JSContext *ctx)
{
    PromiseState *state = promise_state(ctx->rt);
    if (state->reporting_realm != ctx)
        return;
    state->reporting_realm = NULL;
    JS_FreeContext(ctx);
}

void lk_promise_drop_later_cleanups(JSContext *ctx)
{
    PromiseState *state = promise_state(ctx->rt);
    while (!list_empty(&state->later_cleanups))
        lk_drop_job(ctx->rt, list_entry(state->later_cleanups.next, JSJobEntry, link));
}

void lk_report_rejections(JSContext *ctx)
{
    PromiseState *state = promise_state(ctx->rt);
    if (!state->rejected.length)
        return;
    if (state->reporting_realm != ctx) {
        JSContext *previous = state->reporting_realm;
        state->reporting_realm = JS_DupContext(ctx);
        if (previous)
            JS_FreeContext(previous);
    }
    JSValue outer = JS_GetAsyncContext(ctx->rt);
    while (state->rejected.length && !JS_HasException(ctx)) {
        PromiseRejections entries = promise_rejections_take_unhandled(ctx->rt, &state->rejected, 0);
        for (size_t i = 0; i < entries.length && !JS_HasException(ctx); i++) {
            if (!promise_is_handled(&entries.entries[i]))
                promise_report_rejection(ctx, state, &entries.entries[i], outer);
        }
        promise_rejections_clear(ctx->rt, &entries);
    }
    JS_SetAsyncContext(ctx->rt, outer);
}

size_t lk_hold_rejections(JSRuntime *rt)
{
    PromiseState *state = promise_state(rt);
    size_t mark = state->held.length;
    for (size_t i = 0; i < state->rejected.length; i++)
        promise_rejections_append(&state->held, state->rejected.entries[i]);
    state->rejected.length = 0;
    return mark;
}

void lk_release_rejections(JSRuntime *rt, size_t mark)
{
    PromiseState *state = promise_state(rt);
    PromiseRejections unhandled = promise_rejections_take_unhandled(rt, &state->held, mark);
    promise_rejections_put_first(&state->rejected, unhandled);
}

void lk_promise_install(JSRuntime *rt)
{
    promise_state(rt);
    JS_SetHostPromiseRejectionTracker(rt, promise_rejection_tracker, NULL);
}

void lk_promise_set_module_graph_hooks(JSRuntime *rt, const LkModuleGraphHooks *hooks)
{
    promise_state(rt)->graphs = hooks;
}

/// Whether the error belongs to a `Bun.ModuleGraph` whose `onError` took it. The graph is that of the context in which the
/// error was thrown. Without the hooks nobody has made a graph, as in C++, which asks `hasModuleGraphs()` first.
bool Bun__ModuleGraph__handleUncaughtException(JSContext *ctx, LkValue error)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    return graphs && graphs->handle_uncaught_exception(ctx, error);
}

bool Bun__ModuleGraph__handleUnhandledRejection(JSContext *ctx, LkValue reason, LkValue owner)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    return graphs && graphs->handle_unhandled_rejection(ctx, reason, owner);
}

LkValue Bun__ModuleGraph__rejecting(JSContext *ctx)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    return graphs ? graphs->rejecting(ctx) : LK_NULL;
}

/// Gives the context to restore, or nothing when no graph was entered.
LkValue Bun__ModuleGraph__leaveEnteredContexts(JSContext *ctx)
{
    const LkModuleGraphHooks *graphs = promise_state(ctx->rt)->graphs;
    LkValue entered = graphs ? graphs->context_at_event_loop(ctx) : LK_UNDEFINED;
    if (entered == LK_UNDEFINED)
        return LK_EMPTY;
    Bun__AsyncContext__leave(ctx, LK_UNDEFINED);
    return entered;
}

const LkModuleGraphHooks *lk_promise_module_graph_hooks(JSRuntime *rt)
{
    return promise_state(rt)->graphs;
}

static inline PromiseRealm *promise_realm(JSContext *ctx)
{
    LkContext *context = lk_context(ctx);
    void *made = (context->host ? context->host : context)->states[LK_UNIT_PROMISE].state;
    return likely(made != NULL) ? made : lk_state(ctx, LK_UNIT_PROMISE, &promise_realm_ops);
}

static LkInstance *promise_ticks(JSContext *ctx)
{
    return lk_instance_of(promise_realm(ctx)->tick_queue, promise_state_here(ctx->rt)->tick_queue_class);
}

static bool promise_has_ticks(JSContext *ctx)
{
    LkInstance *queue = promise_ticks(ctx);
    if (!queue)
        return false;
    JSValueConst scheduled = queue->slots[PROMISE_TICKS_SCHEDULED];
    return JS_VALUE_GET_TAG(scheduled) != JS_TAG_INT || JS_VALUE_GET_INT(scheduled) != 0;
}

static void promise_run_ticks(JSContext *ctx)
{
    JSValue between_ticks = JS_GetAsyncContext(ctx->rt);
    while (!JS_HasException(ctx)) {
        LkInstance *queue = promise_ticks(ctx);
        if (!queue || !JS_IsObject(queue->slots[PROMISE_TICKS_DRAIN]))
            break;
        JSValue drain = js_dup(queue->slots[PROMISE_TICKS_DRAIN]);
        JSValue result = JS_Call(ctx, drain, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(ctx, drain);
        JS_FreeValue(ctx, result);
        if (!JS_IsException(result) || JSC__JSGlobalObject__hasPendingTerminationException(ctx))
            break;
        promise_report_pending(ctx);
        JS_SetAsyncContext(ctx->rt, js_dup(between_ticks));
    }
    JS_FreeValue(ctx, between_ticks);
}

static void promise_run_ticks_of_new_queue(PromiseState *state)
{
    JSContext *ctx = state->realm_of_new_tick_queue;
    if (!ctx)
        return;
    state->realm_of_new_tick_queue = NULL;
    if (promise_has_ticks(ctx))
        promise_run_ticks(ctx);
    JS_FreeContext(ctx);
}

LkValue lk_next_tick_queue(JSContext *ctx)
{
    PromiseRealm *realm = promise_realm(ctx);
    if (JS_IsObject(realm->tick_queue))
        return lk_own(ctx, js_dup(realm->tick_queue));
    PromiseState *state = promise_state(ctx->rt);
    JSValue queue = lk_instance_create(ctx, state->tick_queue_class, JS_NULL, NULL);
    if (JS_IsException(queue))
        return LK_EMPTY;
    lk_instance_set_slot(lk_runtime(ctx), lk_instance_of(queue, state->tick_queue_class), PROMISE_TICKS_SCHEDULED, JS_NewInt32(ctx, 0));
    realm->tick_queue = js_dup(queue);
    if (state->running_jobs && !state->realm_of_new_tick_queue)
        state->realm_of_new_tick_queue = JS_DupContext(ctx);
    return lk_own(ctx, queue);
}

static JSValue promise_microtask_job(JSContext *ctx, int argc, JSValueConst *argv);

static bool promise_realm_is_retired(JSContext *ctx)
{
    const LkContext *realm = ctx ? lk_context(ctx) : NULL;
    return realm && realm->is_retired;
}

/// The realm of a function that a job calls: for an `await` that of the async function that goes on.
static JSContext *promise_realm_of_function(LkRuntime *runtime, JSContext *ctx, JSValueConst function)
{
    const JSAsyncFunctionData *suspended = js_async_handler(function);
    if (suspended)
        return suspended->is_active ? JS_GetFunctionRealm(ctx, suspended->func_state.frame.cur_func) : ctx;
    if (!JS_IsObject(function))
        return ctx;
    JSObject *object = JS_VALUE_GET_OBJ(function);
    if (js_class_of(object) == runtime->host_function_class)
        return ((LkHostFunctionData *)js_fields(object, opaque))->realm;
    if (js_class_of(object) == promise_state(runtime->rt)->handler_class)
        return ((PromiseHandler *)js_fields(object, opaque))->realm;
    if (js_class_of(object) == JS_CLASS_ASYNC_FUNCTION_RESOLVE || js_class_of(object) == JS_CLASS_ASYNC_FUNCTION_REJECT) {
        const JSAsyncFunctionData *waiting = js_fields(object, async_function_data);
        return waiting->is_active ? JS_GetFunctionRealm(ctx, waiting->func_state.frame.cur_func) : ctx;
    }
    return js_class_of(object) == JS_CLASS_PROXY ? ctx : JS_GetFunctionRealm(ctx, function);
}

/// Whether a job would go on with script of a realm that is retired. The context of the job tells that only if it calls no
/// function: it is that of whoever settled the promise.
static bool promise_job_is_retired(LkRuntime *runtime, const JSJobEntry *job)
{
    JSValueConst function = JS_UNDEFINED;
    if (js_async_handler_of(job))
        function = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, js_async_handler_of(job));
    else if (job->job_func == promise_reaction_job || job->job_func == js_promise_resolve_thenable_job)
        function = WriteBarrier_get(&job->argv[2]);
    else if (job->job_func == promise_microtask_job)
        function = WriteBarrier_get(&job->argv[1]);
    return promise_realm_is_retired(promise_realm_of_function(runtime, job->ctx, function));
}

/// What a job lets escape is reported in the context of its `Bun.ModuleGraph`, whose `onError` takes it.
static void promise_report_of_job(JSContext *ctx, PromiseState *state, JSValue error, JSValueConst of_job)
{
    if (!state->graphs || state->graphs->of_context(ctx, lk_peek(of_job), NULL) == LK_EMPTY) {
        promise_report(ctx, error);
        return;
    }
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JS_SetAsyncContext(ctx->rt, js_dup(of_job));
    promise_report(ctx, error);
    JS_SetAsyncContext(ctx->rt, previous);
}

/// Runs `job`, the first that waits, as JS_ExecutePendingJob() does, in a scope of its own.
static bool promise_run_job(LkRuntime *runtime, PromiseState *state, JSJobEntry *job)
{
    JSRuntime *rt = runtime->rt;
    JSContext *ctx = job->ctx;
    size_t mark = lk_scope_open(runtime);
    JSValue previous = rt->async_context;
    JSValue of_job = unlikely(state->graphs != NULL) ? js_dup(WriteBarrier_get(&job->async_context)) : JS_UNDEFINED;
    list_del(&job->link);
    state->running_jobs++;
    rt->async_context = WriteBarrier_take(rt, &job->async_context);
    JSAsyncFunctionData *waiting = js_async_handler_of(job);
    bool has_thrown;
    if (waiting) {
        JSValue value = js_async_take_value(rt, waiting);
        has_thrown = !js_async_step(ctx, waiting, js_dup(value));
        JS_SetAsyncContext(rt, previous);
        js_async_function_free(rt, waiting);
        JS_FreeValueRT(rt, value);
    } else {
        for (int i = 0; i < job->argc; i++)
            WriteBarrier_protect(rt, &job->argv[i]);
        JSValue result = WriteBarrier_callJob(ctx, job->job_func, job->argc, job->argv);
        has_thrown = JS_IsException(result);
        JS_SetAsyncContext(rt, previous);
        for (int i = 0; i < job->argc; i++)
            WriteBarrier_release(rt, &job->argv[i]);
        JS_FreeValueRT(rt, result);
        js_free_rt(rt, job);
    }
    if (unlikely(has_thrown) && !JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        promise_report_of_job(ctx, state, js_dup(lk_decode(JSGlobalObject__tryTakeException(ctx))), of_job);
    if (unlikely(!JS_IsUninitialized(state->escaped))) {
        JSValue escaped = state->escaped;
        state->escaped = JS_UNINITIALIZED;
        promise_report_of_job(ctx, state, escaped, of_job);
    }
    JS_FreeValueRT(rt, of_job);
    if (unlikely(state->realm_of_new_tick_queue != NULL) && !JS_HasException(ctx))
        promise_run_ticks_of_new_queue(state);
    state->running_jobs--;
    bool is_done = !JS_HasException(ctx);
    lk_scope_close(runtime, mark);
    JS_FreeContext(ctx);
    return is_done;
}

static size_t promise_count_cleanups(const JSRuntime *rt)
{
    size_t count = 0;
    struct list_head *el;
    list_for_each(el, &rt->job_list)
        count += list_entry(el, JSJobEntry, link)->job_func == js_finrec_job;
    return count;
}

bool lk_run_jobs(JSRuntime *rt)
{
    LkRuntime *runtime = lk_runtime_of(rt);
    PromiseState *state = promise_state_here(rt);
    if (unlikely(!list_empty(&state->later_cleanups)) && !state->running_jobs)
        promise_requeue_cleanups(rt, state);
    if (JS_IsJobPending(rt) && JSC__VM__executionForbidden(rt))
        lk_drop_jobs(rt);
    bool is_done = JS_IsUninitialized(rt->current_exception);
    JSValueConst outer = rt->async_context_of_jobs;
    JSValue context = js_dup(rt->async_context);
    rt->async_context_of_jobs = context;
    size_t cleanups = SIZE_MAX;
    while (is_done && JS_IsJobPending(rt)) {
        JSJobEntry *job = list_entry(rt->job_list.next, JSJobEntry, link);
        if (unlikely(runtime->has_retired_realm) && promise_job_is_retired(runtime, job)) {
            lk_drop_job(rt, job);
            continue;
        }
        if (unlikely(job->job_func == js_finrec_job)) {
            if (cleanups == SIZE_MAX)
                cleanups = promise_count_cleanups(rt);
            if (!cleanups) {
                list_del(&job->link);
                list_add_tail(&job->link, &state->later_cleanups);
                continue;
            }
            cleanups--;
        }
        is_done = promise_run_job(runtime, state, job);
    }
    rt->async_context_of_jobs = outer;
    JS_FreeValueRT(rt, context);
    return is_done;
}

LkValue lk_run_jobs_function(JSContext *ctx, LkCallFrame *frame)
{
    return lk_run_jobs(ctx->rt) ? LK_UNDEFINED : LK_EMPTY;
}

static bool promise_checkpoint_ended(JSContext *ctx, uint8_t *result)
{
    if (!JS_HasException(ctx))
        return false;
    if (JSC__JSGlobalObject__hasPendingTerminationException(ctx)) {
        Bun__VM__takeTerminationOutsideScript(ctx);
        *result = PROMISE_STOPPED;
        return true;
    }
    promise_report_pending(ctx);
    *result = PROMISE_DRAINED;
    return true;
}

static uint8_t promise_checkpoint(JSContext *ctx)
{
    uint8_t result = PROMISE_DRAINED;
    if (promise_has_ticks(ctx)) {
        promise_run_ticks(ctx);
        if (promise_checkpoint_ended(ctx, &result))
            return result;
    }
    lk_run_jobs(ctx->rt);
    if (promise_checkpoint_ended(ctx, &result))
        return result;
    if (promise_has_ticks(ctx)) {
        promise_run_ticks(ctx);
        promise_checkpoint_ended(ctx, &result);
    }
    return result;
}

/// Whether promise_drain() would find nothing to do, which is so after most events. Looks at the things themselves that it asks for, so
/// whoever puts something there has nobody to tell. Whatever is not there yet, or not as it was left, means the long way. Who teaches the
/// drain something new has to ask for it here too: promise_drain_changes_nothing() notices it in a debug build.
static inline bool promise_has_nothing(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    const LkRuntime *runtime = lk_runtime_of(rt);
    PromiseState *state = runtime->states[LK_UNIT_PROMISE].state;
    if (!JS_IsUninitialized(rt->current_exception) || JS_IsJobPending(rt) || !JS_IsUndefined(rt->async_context))
        return false;
    if (!state || !state->ready || state->graphs || runtime->has_file_context || runtime->dead || !list_empty(&state->later_cleanups) ||
        js_has_self_held_to_ask(rt))
        return false;
    if (!state->vm_handle || !Bun__VmHandle__scriptAllowed(state->vm_handle) || JSC__VM__executionForbidden(rt))
        return false;
    const LkContext *context = lk_context(ctx);
    const PromiseRealm *realm = (context->host ? context->host : context)->states[LK_UNIT_PROMISE].state;
    if (!realm || !JS_IsObject(realm->tick_queue))
        return true;
    JSValueConst scheduled = ((const LkInstance *)js_fields(JS_VALUE_GET_OBJ(realm->tick_queue), opaque))->slots[PROMISE_TICKS_SCHEDULED];
    return JS_VALUE_GET_TAG(scheduled) == JS_TAG_INT && JS_VALUE_GET_INT(scheduled) == 0;
}

static __attribute__((noinline)) uint8_t promise_drain(JSContext *ctx)
{
    bool is_pending = JS_HasException(ctx);
    if (is_pending && !JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        return PROMISE_EXCEPTION_PENDING;
    if (is_pending || promise_vm_is_stopped(ctx)) {
        Bun__VM__takeTerminationOutsideScript(ctx);
        return PROMISE_STOPPED;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    lk_drop_async_context_at_event_loop(ctx);
    if (!lk_script_is_running(ctx->rt)) {
        lk_module_forget_file_context(ctx);
        if (unlikely(js_has_self_held_to_ask(ctx->rt)))
            js_ask_self_held(ctx->rt);
    }
    uint8_t result = promise_checkpoint(ctx);
    lk_scope_close(runtime, mark);
    return result;
}

/// Goes the long way after promise_has_nothing() has said yes. Only for assert(): a stop from another thread can come in between, all else
/// has to be as it was, down to the number of blocks of memory.
static __maybe_unused bool promise_drain_changes_nothing(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    const LkRuntime *runtime = lk_runtime_of(rt);
    size_t blocks = rt->malloc_state.malloc_count, handles = runtime->length, rejected = promise_state(rt)->rejected.length;
    uint8_t result = promise_drain(ctx);
    return (result == PROMISE_DRAINED || !Bun__VmHandle__scriptAllowed(promise_state(rt)->vm_handle)) && rt->malloc_state.malloc_count == blocks &&
        runtime->length == handles && promise_state(rt)->rejected.length == rejected && !JS_HasException(ctx) && !JS_IsJobPending(rt) &&
        JS_IsUndefined(rt->async_context) && !promise_has_ticks(ctx);
}

uint8_t JSC__JSGlobalObject__drainMicrotasks(JSContext *ctx)
{
    if (likely(promise_has_nothing(ctx))) {
        assert(promise_drain_changes_nothing(ctx));
        return PROMISE_DRAINED;
    }
    return promise_drain(ctx);
}

bool Bun__hasJobsForCheckpoint(JSContext *ctx)
{
    return promise_has_ticks(ctx) || JS_IsJobPending(ctx->rt) || promise_state(ctx->rt)->rejected.length;
}

static JSValue promise_microtask_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[1], JS_UNDEFINED, argc - 2, argv + 2);
}

void lk_queue_microtask(JSContext *ctx, LkValue function, uint32_t argc, const LkValue *argv)
{
    JSValueConst async_context = ctx->rt->async_context;
    LkInstance *frame = promise_frame(function);
    if (frame) {
        if (promise_context_is_stopped(ctx, frame))
            return;
        async_context = frame->slots[PROMISE_FRAME_CONTEXT];
        function = lk_peek(frame->slots[PROMISE_FRAME_CALLBACK]);
    }
    if (!JS_IsFunction(ctx, lk_decode(function)))
        return;
    JSValueConst inline_arguments[8];
    JSValueConst *arguments = argc + 2 <= countof(inline_arguments) ? inline_arguments : js_malloc(ctx, sizeof(*arguments) * (argc + 2));
    if (!arguments)
        return;
    arguments[0] = ctx->function_proto;
    arguments[1] = lk_decode(function);
    for (uint32_t i = 0; i < argc; i++)
        arguments[i + 2] = argv[i] == LK_EMPTY ? JS_UNDEFINED : lk_decode(argv[i]);
    js_enqueue_job(ctx, promise_microtask_job, argc + 2, arguments, async_context);
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
}

void JSC__JSGlobalObject__queueMicrotaskJob(JSContext *ctx, LkValue function, LkValue first, LkValue second)
{
    lk_queue_microtask(ctx, function, 2, (LkValue[]){ first, second });
}

void lk_discard_jobs(JSContext *ctx)
{
    promise_requeue_cleanups(ctx->rt, promise_state(ctx->rt));
    lk_drop_jobs(ctx->rt);
    LkInstance *queue = promise_ticks(ctx);
    if (!queue)
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    lk_instance_set_slot(runtime, queue, PROMISE_TICKS_SCHEDULED, JS_NewInt32(ctx, 0));
    lk_instance_set_slot(runtime, queue, PROMISE_TICKS_DRAIN, JS_UNDEFINED);
}

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *ctx, void *data), void (*destroy)(void *data), void *data)
{
    LkEventLoopTask *task = malloc(sizeof(*task));
    if (!task)
        abort();
    *task = (LkEventLoopTask){ .run = run, .destroy = destroy, .data = data };
    return task;
}

void Bun__deleteEventLoopTask(LkEventLoopTask *task)
{
    if (task->destroy)
        task->destroy(task->data);
    free(task);
}

void Bun__performTask(JSContext *ctx, LkEventLoopTask *task)
{
    task->run(ctx, task->data);
    Bun__deleteEventLoopTask(task);
}
