#include "../realm.h"

/// `Atomics.waitAsync`: the promise is settled on the thread that waits, by its event loop. It does not keep that loop
/// alive, neither with a timeout nor without.
///
/// A wait belongs to the runtime that asked for it, from `atomics_wait_async` until its promise is settled or the
/// runtime is over. `js_atomics_mutex` guards `waiter`. Another thread sees a wait only through the list of waiters: it
/// takes it out and posts it, and touches nothing of it afterwards. The timer is there before the wait is in that list,
/// so that nothing can fail once another thread can see it.

LkValue Bun__Timer__setTimeout(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);
LkValue Bun__Timer__clearTimeout(JSContext *ctx, LkValue id);
LK_JS_CALL LkValue Bun__Bindgen__TimeoutPrototype__unref(JSContext *ctx, LkValue timer);
const void *Bun__VmHandle__retain(void *bun_vm);
void Bun__VmHandle__release(const void *handle);
bool Bun__VmHandle__scriptAllowed(const void *handle);

typedef struct AtomicsWait {
    JSAtomicsWaiter waiter;
    struct list_head link;
    double id;
    const void *vm_handle;
    JSContext *realm;
    JSValue array;
    JSValue resolve;
    JSValue timer;
    double time_left;
} AtomicsWait;

bool mi_on_thread_idle_start(void);
void mi_on_thread_idle_end(void);
void Bun__queueJSCDeferredWorkTaskConcurrently(const void *vm_handle, AtomicsWait *wait);

typedef struct AtomicsState {
    struct list_head waits;
    double last_id;
    const void *vm_handle;
} AtomicsState;

/// The longest delay of a timer. What waits longer starts the next one when one ends.
#define ATOMICS_LONGEST_TIMER 2147483647

static void atomics_wait_free(JSRuntime *rt, AtomicsWait *wait)
{
    js_mutex_lock(&js_atomics_mutex);
    if (wait->waiter.linked)
        list_del(&wait->waiter.link);
    js_mutex_unlock(&js_atomics_mutex);
    list_del(&wait->link);
    JS_FreeValueRT(rt, wait->array);
    JS_FreeValueRT(rt, wait->resolve);
    JS_FreeValueRT(rt, wait->timer);
    JS_FreeContext(wait->realm);
    js_free_rt(rt, wait);
}

static void atomics_state_release(JSRuntime *rt, void *opaque)
{
    AtomicsState *state = opaque;
    while (state->waits.next && !list_empty(&state->waits))
        atomics_wait_free(rt, list_entry(state->waits.next, AtomicsWait, link));
}

static void atomics_state_destroy(JSRuntime *rt, void *opaque)
{
    AtomicsState *state = opaque;
    atomics_state_release(rt, state);
    if (state->vm_handle)
        Bun__VmHandle__release(state->vm_handle);
}

static AtomicsState *atomics_state(JSRuntime *rt)
{
    static const LkStateOps ops = {
        .size = sizeof(AtomicsState),
        .release = atomics_state_release,
        .destroy = atomics_state_destroy,
    };
    AtomicsState *state = lk_runtime_state(rt, LK_UNIT_ATOMICS, &ops);
    if (!state->waits.next) {
        init_list_head(&state->waits);
        state->vm_handle = Bun__VmHandle__retain(lk_runtime_of(rt)->bun_vm);
    }
    return state;
}

/// Runs on the thread that notifies, with the mutex.
static void atomics_wake(JSAtomicsWaiter *waiter)
{
    AtomicsWait *wait = container_of(waiter, AtomicsWait, waiter);
    Bun__queueJSCDeferredWorkTaskConcurrently(wait->vm_handle, wait);
}

static void atomics_settle(AtomicsWait *wait, JSAtom outcome)
{
    JSContext *ctx = JS_DupContext(wait->realm);
    JSValue resolve = js_dup(wait->resolve);
    JSValue timer = js_dup(wait->timer);
    atomics_wait_free(ctx->rt, wait);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    if (!JS_IsUndefined(timer))
        Bun__Timer__clearTimeout(ctx, lk_peek(timer));
    if (!lk_realm_is_retired(ctx)) {
        JSValue text = JS_AtomToString(ctx, outcome);
        JS_FreeValue(ctx, JS_Call(ctx, resolve, JS_UNDEFINED, 1, vc(&text)));
        JS_FreeValue(ctx, text);
    }
    lk_scope_close(runtime, mark);
    JS_FreeValue(ctx, timer);
    JS_FreeValue(ctx, resolve);
    JS_FreeContext(ctx);
}

/// The task that `atomics_wake` posted, on the thread that waits.
void Bun__runDeferredWork(AtomicsWait *wait)
{
    if (Bun__VmHandle__scriptAllowed(wait->vm_handle))
        atomics_settle(wait, JS_ATOM_ok);
}

/// The task does not run. The wait stays with its runtime, which frees it: this can be another thread.
void Bun__deleteDeferredWorkTask(AtomicsWait *wait)
{
}

/// For `bun test`, which gives up on a test when nothing is left that can end it.
bool Bun__hasDeferredWorkNotKeepingEventLoopAlive(JSContext *ctx)
{
    return !list_empty(&atomics_state(ctx->rt)->waits);
}

static bool atomics_start_timer(JSContext *ctx, AtomicsWait *wait);

static JSValue atomics_on_timeout(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    AtomicsState *state = atomics_state(ctx->rt);
    struct list_head *element;
    list_for_each(element, &state->waits) {
        AtomicsWait *wait = list_entry(element, AtomicsWait, link);
        if (wait->id != JS_VALUE_GET_FLOAT64(data[0]))
            continue;
        if (wait->time_left > 0) {
            JS_FreeValue(ctx, wait->timer);
            wait->timer = JS_UNDEFINED;
            return atomics_start_timer(ctx, wait) ? JS_UNDEFINED : JS_EXCEPTION;
        }
        js_mutex_lock(&js_atomics_mutex);
        bool is_waiting = wait->waiter.linked;
        if (is_waiting) {
            list_del(&wait->waiter.link);
            wait->waiter.linked = false;
        }
        js_mutex_unlock(&js_atomics_mutex);
        if (is_waiting)
            atomics_settle(wait, JS_ATOM_timed_out);
        break;
    }
    return JS_UNDEFINED;
}

static bool atomics_start_timer(JSContext *ctx, AtomicsWait *wait)
{
    double delay = fmin(ceil(wait->time_left), ATOMICS_LONGEST_TIMER);
    wait->time_left -= delay;
    JSValue id = __JS_NewFloat64(wait->id);
    LkValue callback = lk_own(ctx, JS_NewCFunctionData(ctx, atomics_on_timeout, 0, 0, 1, vc(&id)));
    if (callback == LK_EMPTY)
        return false;
    LkValue timer = Bun__Timer__setTimeout(ctx, callback, LK_UNDEFINED, lk_own(ctx, JS_NewFloat64(ctx, delay)));
    if (timer == LK_EMPTY)
        return false;
    wait->timer = lk_dup(timer);
    return Bun__Bindgen__TimeoutPrototype__unref(ctx, timer) != LK_EMPTY;
}

static JSValue atomics_result(JSContext *ctx, bool is_async, JSValue value)
{
    JSValue result = JS_IsException(value) ? JS_EXCEPTION : JS_NewObject(ctx);
    if (JS_IsException(result)) {
        JS_FreeValue(ctx, value);
        return result;
    }
    if (JS_DefinePropertyValue(ctx, result, JS_ATOM_async, js_bool(is_async), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, result, JS_ATOM_value, value, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

static JSValue atomics_wait_async(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    uint64_t index;
    JSObject *array = js_atomics_get_buf(ctx, argv[0], argv[1], NULL, &index, 2);
    if (!array)
        return JS_EXCEPTION;
    bool is_wide = js_class_of(array) == JS_CLASS_BIG_INT64_ARRAY;
    int64_t expected;
    int32_t narrow = 0;
    double timeout;
    if (is_wide ? JS_ToBigInt64(ctx, &expected, argv[2]) : JS_ToInt32(ctx, &narrow, argv[2]))
        return JS_EXCEPTION;
    if (JS_ToFloat64(ctx, &timeout, argv[3]))
        return JS_EXCEPTION;
    if (index >= js_elements_length(array))
        return JS_ThrowRangeError(ctx, "out-of-bounds access");
    void *address = ((uint8_t *)js_view_memory(array)) + ((size_t)index << (is_wide ? 3 : 2));
    AtomicsState *state = atomics_state(ctx->rt);
    AtomicsWait *wait = js_mallocz(ctx, sizeof(*wait));
    if (!wait)
        return JS_EXCEPTION;
    JSValue functions[2];
    JSValue promise = JS_NewPromiseCapability(ctx, functions);
    if (JS_IsException(promise)) {
        js_free(ctx, wait);
        return promise;
    }
    JS_FreeValue(ctx, functions[1]);
    *wait = (AtomicsWait){
        .waiter = { .ptr = address, .wake = atomics_wake },
        .id = ++state->last_id,
        .vm_handle = state->vm_handle,
        .realm = JS_DupContext(ctx),
        .array = js_dup(argv[0]),
        .resolve = functions[0],
        .timer = JS_UNDEFINED,
        .time_left = timeout > 0 && isfinite(timeout) ? timeout : 0,
    };
    list_add_tail(&wait->link, &state->waits);
    if (wait->time_left > 0 && !atomics_start_timer(ctx, wait)) {
        atomics_wait_free(ctx->rt, wait);
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    js_mutex_lock(&js_atomics_mutex);
    bool is_equal = is_wide ? atomic_load((_Atomic int64_t *)address) == expected : atomic_load((_Atomic int32_t *)address) == narrow;
    bool is_waiting = is_equal && !(timeout <= 0);
    if (is_waiting) {
        wait->waiter.linked = true;
        list_add_tail(&wait->waiter.link, &js_atomics_waiter_list);
    }
    js_mutex_unlock(&js_atomics_mutex);
    if (is_waiting)
        return atomics_result(ctx, true, promise);
    if (!JS_IsUndefined(wait->timer))
        Bun__Timer__clearTimeout(ctx, lk_peek(wait->timer));
    atomics_wait_free(ctx->rt, wait);
    JS_FreeValue(ctx, promise);
    return atomics_result(ctx, false, JS_AtomToString(ctx, is_equal ? JS_ATOM_timed_out : JS_ATOM_not_equal));
}

void lk_atomics_install(JSRuntime *rt)
{
    JS_SetAtomicsWaitAsync(rt, atomics_wait_async);
    JS_SetAtomicsWaitParking(rt, mi_on_thread_idle_start, mi_on_thread_idle_end);
}
