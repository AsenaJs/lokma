#include "../builtins.h"
#include "../lokma.h"
#include "../realm.h"
#include "promise.h"

#include <math.h>

/// `setTimeout`, `setInterval`, `setImmediate`, their clear functions and the call into JavaScript when one is due, on
/// quickjs-ng: the counterpart of src/jsc/bindings/node/NodeTimers.cpp and src/jsc/bindings/NodeTimerObject.cpp. The
/// timers themselves and their classes are Rust. So are the fake timers of `jest.useFakeTimers()`: here are the functions that
/// it installs.

LkValue Bun__Timer__setTimeout(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);
LkValue Bun__Timer__setInterval(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);
LkValue Bun__Timer__setImmediate(JSContext *ctx, LkValue callback, LkValue arguments);
LkValue Bun__Timer__clearTimeout(JSContext *ctx, LkValue id);
LkValue Bun__Timer__clearInterval(JSContext *ctx, LkValue id);
LkValue Bun__Timer__clearImmediate(JSContext *ctx, LkValue id);

void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
const void *Bun__VmHandle__retain(void *bun_vm);
void Bun__VmHandle__release(const void *handle);
bool Bun__VmHandle__scriptAllowed(const void *handle);
bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx);
bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx);
bool JSC__VM__executionForbidden(JSRuntime *rt);

bool Bun__JSValue__isAsyncContextFrame(LkValue value);
LkValue AsyncContextFrame__contextOf(LkValue stored);
LkValue AsyncContextFrame__callbackOf(LkValue stored);
LkValue Bun__AsyncContext__enter(JSContext *ctx, LkValue snapshot);
void Bun__AsyncContext__leave(JSContext *ctx, LkValue previous);
void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value);

LkValue JSC__JSCellButterfly__tryCreate(JSContext *ctx, uint32_t count);
uint32_t JSC__JSCellButterfly__length(LkValue slots);
LkValue JSC__JSCellButterfly__get(LkValue slots, uint32_t index);
void JSC__JSCellButterfly__set(LkValue slots, JSContext *ctx, uint32_t index, LkValue value);
bool lk_is_cell_butterfly(LkValue value);

LkValue Bun__JSValue__call(JSContext *ctx, LkValue function, LkValue this_value, size_t argc, const LkValue *argv);
LkValue JSGlobalObject__tryTakeException(JSContext *ctx);
void JSGlobalObject__throwOutOfMemoryError(JSContext *ctx);

LkValue Bun__FakeTimers__setTimeout(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);
LkValue Bun__FakeTimers__setInterval(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);
LkValue Bun__FakeTimers__setImmediate(JSContext *ctx, LkValue callback, LkValue arguments);
LkValue Bun__FakeTimers__requestAnimationFrame(JSContext *ctx, LkValue function, LkValue callback);
void Bun__FakeTimers__queueTick(JSContext *ctx, LkValue callback, LkValue arguments);
bool Bun__FakeTimers__isInstalled(LkValue function);
void Bun__FakeTimers__runStep(JSContext *ctx, uint32_t id);
double Bun__FakeTimers__replacedPerformanceNow(void);

/// `bun_core::ffi::FfiSlice`.
typedef struct TimersSlice {
    const LkValue *values;
    size_t length;
} TimersSlice;
void Bun__Process__queueNextTick(JSContext *ctx, TimersSlice callback_and_arguments);
uint64_t Bun__readOriginTimer(void *bun_vm);
void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected);
LkValue JSC__JSPromise__create(JSContext *ctx);
LkValue Bun__JSValue__bind(LkValue function, JSContext *ctx, LkValue bind_this, const BunString *name, double length, const LkValue *args, size_t args_len);
LkValue JSMock__stateOf(LkValue value);
const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *task);

static LkValue timers_refuse(JSContext *ctx, const char *message)
{
    JSValue error = lk_error_with_code(ctx, "ERR_INVALID_ARG_TYPE", message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// What the callback gets: `undefined` for nothing, one argument as it is, and more of them as a JSCellButterfly, which
/// no script can make.
static LkValue timers_arguments(JSContext *ctx, const LkCallFrame *frame, uint32_t first)
{
    if (frame->argc <= first)
        return LK_UNDEFINED;
    if (frame->argc == first + 1)
        return frame->argv[first];
    LkValue list = JSC__JSCellButterfly__tryCreate(ctx, frame->argc - first);
    if (list == LK_EMPTY) {
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return LK_EMPTY;
    }
    for (uint32_t i = first; i < frame->argc; i++)
        JSC__JSCellButterfly__set(list, ctx, i - first, frame->argv[i]);
    return list;
}

typedef LkValue TimersSchedule(JSContext *ctx, LkValue callback, LkValue arguments, LkValue countdown);

static LkValue timers_schedule(JSContext *ctx, const LkCallFrame *frame, TimersSchedule *schedule, const char *without_arguments, const char *without_function)
{
    if (!frame->argc)
        return timers_refuse(ctx, without_arguments);
    LkValue arguments = timers_arguments(ctx, frame, 2);
    if (arguments == LK_EMPTY)
        return LK_EMPTY;
    if (!JS_IsFunction(ctx, lk_decode(frame->argv[0])))
        return timers_refuse(ctx, without_function);
    return schedule(ctx, frame->argv[0], arguments, frame->argc > 1 ? frame->argv[1] : LK_UNDEFINED);
}

static LkValue timers_set_timeout(JSContext *ctx, LkCallFrame *frame)
{
    return timers_schedule(ctx, frame, Bun__Timer__setTimeout, "setTimeout requires 1 argument (a function)", "setTimeout expects a function");
}

static LkValue timers_set_interval(JSContext *ctx, LkCallFrame *frame)
{
    return timers_schedule(ctx, frame, Bun__Timer__setInterval, "setInterval requires 1 argument (a function)", "setInterval expects a function");
}

typedef LkValue TimersScheduleImmediate(JSContext *ctx, LkValue callback, LkValue arguments);

static LkValue timers_schedule_immediate(JSContext *ctx, const LkCallFrame *frame, TimersScheduleImmediate *schedule)
{
    if (!frame->argc)
        return timers_refuse(ctx, "setImmediate requires 1 argument (a function)");
    if (!JS_IsFunction(ctx, lk_decode(frame->argv[0])))
        return timers_refuse(ctx, "setImmediate expects a function");
    LkValue arguments = timers_arguments(ctx, frame, 1);
    return arguments == LK_EMPTY ? LK_EMPTY : schedule(ctx, frame->argv[0], arguments);
}

/// `setImmediate`. `node:net` also takes it by this name, whatever the program does to the global.
LkValue functionSetImmediate(JSContext *ctx, LkCallFrame *frame)
{
    return timers_schedule_immediate(ctx, frame, Bun__Timer__setImmediate);
}

LkValue functionClearTimeout(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Timer__clearTimeout(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED);
}

LkValue functionClearInterval(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Timer__clearInterval(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED);
}

LkValue functionClearImmediate(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Timer__clearImmediate(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED);
}

/// The function of the same name of `node:timers/promises`, which is loaded at the first read.
static LkValue timers_promisified(JSContext *ctx, const char *name)
{
    static const char specifier[] = "node:timers/promises";
    int32_t id = lk_builtin_module_id(specifier, sizeof(specifier) - 1);
    if (id < 0) {
        JS_ThrowPlainError(ctx, "there is no built-in module %s", specifier);
        return LK_EMPTY;
    }
    LkValue exports = lk_builtin_module(ctx, id);
    return exports == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(exports), name));
}

static LkValue timers_promisified_timeout(JSContext *ctx, LkCallFrame *frame)
{
    return timers_promisified(ctx, "setTimeout");
}

static LkValue timers_promisified_interval(JSContext *ctx, LkCallFrame *frame)
{
    return timers_promisified(ctx, "setInterval");
}

static LkValue timers_promisified_immediate(JSContext *ctx, LkCallFrame *frame)
{
    return timers_promisified(ctx, "setImmediate");
}

/// Of `util.promisify.custom`. The caller frees it. JS_ATOM_NULL: it threw.
static JSAtom timers_promisify_key(JSContext *ctx)
{
    JSValue description = JS_NewString(ctx, "nodejs.util.promisify.custom");
    if (JS_IsException(description))
        return JS_ATOM_NULL;
    JSValue symbol = js_symbol_for(ctx, JS_UNDEFINED, 1, vc(&description));
    JS_FreeValue(ctx, description);
    if (JS_IsException(symbol))
        return JS_ATOM_NULL;
    JSAtom key = JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    return key;
}

/// A function with Node's `[util.promisify.custom]`: an enumerable accessor that cannot be removed.
static LkValue timers_function(JSContext *ctx, const char *name, LkHostFunction *function, LkHostFunction *promisified)
{
    LkValue made = lk_own(ctx, lk_new_host_function(ctx, name, 1, function, false));
    if (made == LK_EMPTY)
        return LK_EMPTY;
    JSAtom key = timers_promisify_key(ctx);
    if (key == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue getter = lk_new_host_function(ctx, "get", 0, promisified, false);
    int defined = JS_IsException(getter)
        ? -1
        : JS_DefinePropertyGetSet(ctx, lk_decode(made), key, getter, JS_UNDEFINED, JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, key);
    return defined < 0 ? LK_EMPTY : made;
}

LkValue createSetTimeoutFunction(JSContext *ctx)
{
    return timers_function(ctx, "setTimeout", timers_set_timeout, timers_promisified_timeout);
}

LkValue createSetIntervalFunction(JSContext *ctx)
{
    return timers_function(ctx, "setInterval", timers_set_interval, timers_promisified_interval);
}

LkValue createSetImmediateFunction(JSContext *ctx)
{
    return timers_function(ctx, "setImmediate", functionSetImmediate, timers_promisified_immediate);
}

static bool timers_script_is_stopped(JSContext *ctx)
{
    if (JSC__JSGlobalObject__hasPendingTerminationException(ctx) || JSC__VM__executionForbidden(JS_GetRuntime(ctx)))
        return true;
    const void *handle = Bun__VmHandle__retain(lk_runtime(ctx)->bun_vm);
    bool is_allowed = Bun__VmHandle__scriptAllowed(handle);
    Bun__VmHandle__release(handle);
    return !is_allowed;
}

/// Resolves the promise of `Bun.sleep()`, or calls the function with `timer` as `this`. False: it threw.
static bool timers_run(JSContext *ctx, LkValue timer, LkValue callback, LkValue arguments)
{
    if (JS_PromiseState(ctx, lk_decode(callback)) != JS_PROMISE_NOT_A_PROMISE) {
        JSC__JSPromise__resolve(callback, ctx, LK_UNDEFINED);
        return !JS_HasException(ctx);
    }
    if (!lk_is_cell_butterfly(arguments))
        return Bun__JSValue__call(ctx, callback, timer, arguments == LK_UNDEFINED ? 0 : 1, &arguments) != LK_EMPTY;
    uint32_t count = JSC__JSCellButterfly__length(arguments);
    LkValue *argv = js_malloc(ctx, count * sizeof(*argv));
    if (!argv)
        return false;
    for (uint32_t i = 0; i < count; i++)
        argv[i] = JSC__JSCellButterfly__get(arguments, i);
    LkValue result = Bun__JSValue__call(ctx, callback, timer, count, argv);
    js_free(ctx, argv);
    return result != LK_EMPTY;
}

/// Whether the callback threw, or script runs no more. `thrown` receives what it threw; without it, that is reported as
/// uncaught, in the async context of the callback.
bool Bun__JSTimeout__call(JSContext *ctx, LkValue timer, LkValue callback, LkValue arguments, LkValue *thrown)
{
    if (timers_script_is_stopped(ctx))
        return true;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue previous = LK_EMPTY;
    if (Bun__JSValue__isAsyncContextFrame(callback)) {
        previous = Bun__AsyncContext__enter(ctx, AsyncContextFrame__contextOf(callback));
        callback = AsyncContextFrame__callbackOf(callback);
    }
    bool threw = !timers_run(ctx, timer, callback, arguments);
    LkValue kept = LK_EMPTY;
    if (threw) {
        if (JSC__JSGlobalObject__hasPendingTerminationException(ctx)) {
            Bun__VM__takeTerminationOutsideScript(ctx);
        } else {
            LkValue exception = JSGlobalObject__tryTakeException(ctx);
            if (thrown)
                kept = lk_exception_value(exception);
            else
                Bun__reportUnhandledError(ctx, exception);
        }
    }
    if (previous != LK_EMPTY)
        Bun__AsyncContext__leave(ctx, previous);
    else if (threw)
        lk_drop_async_context_at_event_loop(ctx);
    if (kept != LK_EMPTY) {
        *thrown = lk_scope_escape(runtime, mark, kept);
        lk_scope_close(runtime, runtime->length);
    } else {
        lk_scope_close(runtime, mark);
    }
    return threw;
}

/// What a fake does while it is installed. A reference kept after `jest.useRealTimers()` behaves like the real function.
static LkValue timers_fake_set_timeout(JSContext *ctx, LkCallFrame *frame)
{
    TimersSchedule *schedule = Bun__FakeTimers__isInstalled(frame->callee) ? Bun__FakeTimers__setTimeout : Bun__Timer__setTimeout;
    return timers_schedule(ctx, frame, schedule, "setTimeout requires 1 argument (a function)", "setTimeout expects a function");
}

static LkValue timers_fake_set_interval(JSContext *ctx, LkCallFrame *frame)
{
    TimersSchedule *schedule = Bun__FakeTimers__isInstalled(frame->callee) ? Bun__FakeTimers__setInterval : Bun__Timer__setInterval;
    return timers_schedule(ctx, frame, schedule, "setInterval requires 1 argument (a function)", "setInterval expects a function");
}

static LkValue timers_fake_set_immediate(JSContext *ctx, LkCallFrame *frame)
{
    return timers_schedule_immediate(ctx, frame, Bun__FakeTimers__isInstalled(frame->callee) ? Bun__FakeTimers__setImmediate : Bun__Timer__setImmediate);
}

/// The promise that `*resolve` settles. LK_EMPTY: it threw.
static LkValue timers_promise(JSContext *ctx, LkValue *resolve)
{
    JSValue functions[2];
    LkValue promise = lk_own(ctx, JS_NewPromiseCapability(ctx, functions));
    if (promise == LK_EMPTY)
        return LK_EMPTY;
    JS_FreeValue(ctx, functions[1]);
    *resolve = lk_own(ctx, functions[0]);
    return promise;
}

/// `util.promisify(setTimeout)(delay, value)`. `this` is the fake that it belongs to.
static LkValue timers_fake_promisified_timeout(JSContext *ctx, LkCallFrame *frame)
{
    LkValue resolve;
    LkValue promise = timers_promise(ctx, &resolve);
    if (promise == LK_EMPTY)
        return LK_EMPTY;
    TimersSchedule *schedule = Bun__FakeTimers__isInstalled(frame->this_value) ? Bun__FakeTimers__setTimeout : Bun__Timer__setTimeout;
    LkValue value = frame->argc > 1 ? frame->argv[1] : LK_UNDEFINED;
    return schedule(ctx, resolve, value, frame->argc ? frame->argv[0] : LK_UNDEFINED) == LK_EMPTY ? LK_EMPTY : promise;
}

static LkValue timers_fake_promisified_immediate(JSContext *ctx, LkCallFrame *frame)
{
    LkValue resolve;
    LkValue promise = timers_promise(ctx, &resolve);
    if (promise == LK_EMPTY)
        return LK_EMPTY;
    TimersScheduleImmediate *schedule = Bun__FakeTimers__isInstalled(frame->this_value) ? Bun__FakeTimers__setImmediate : Bun__Timer__setImmediate;
    return schedule(ctx, resolve, frame->argc ? frame->argv[0] : LK_UNDEFINED) == LK_EMPTY ? LK_EMPTY : promise;
}

/// The callback in the first argument. LK_EMPTY: it is no function, and that was thrown.
static LkValue timers_callback(JSContext *ctx, const LkCallFrame *frame)
{
    LkValue callback = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    if (JS_IsFunction(ctx, lk_decode(callback)))
        return callback;
    Bun__throwInvalidArgType(ctx, callback, "callback", "function");
    return LK_EMPTY;
}

static LkValue timers_queue_fake_tick(JSContext *ctx, const LkCallFrame *frame, LkValue callback, uint32_t first)
{
    LkValue arguments = timers_arguments(ctx, frame, first);
    if (arguments == LK_EMPTY)
        return LK_EMPTY;
    Bun__FakeTimers__queueTick(ctx, AsyncContextFrame__withAsyncContextIfNeeded(ctx, callback), arguments);
    return LK_UNDEFINED;
}

static LkValue timers_fake_next_tick(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = timers_callback(ctx, frame);
    if (callback == LK_EMPTY)
        return LK_EMPTY;
    if (Bun__FakeTimers__isInstalled(frame->callee))
        return timers_queue_fake_tick(ctx, frame, callback, 1);
    Bun__Process__queueNextTick(ctx, (TimersSlice){ frame->argv, frame->argc });
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue timers_fake_queue_microtask(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = timers_callback(ctx, frame);
    if (callback == LK_EMPTY)
        return LK_EMPTY;
    if (Bun__FakeTimers__isInstalled(frame->callee))
        return timers_queue_fake_tick(ctx, frame, callback, frame->argc);
    lk_queue_microtask(lk_realm_default(ctx), callback, 0, NULL);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue timers_fake_request_animation_frame(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = timers_callback(ctx, frame);
    return callback == LK_EMPTY ? LK_EMPTY : Bun__FakeTimers__requestAnimationFrame(ctx, frame->callee, callback);
}

static LkValue timers_fake_date_now(JSContext *ctx, LkCallFrame *frame)
{
    return lk_peek(js_int64(date_now(ctx)));
}

static LkValue timers_fake_performance_now(JSContext *ctx, LkCallFrame *frame)
{
    double now = Bun__FakeTimers__replacedPerformanceNow();
    if (isnan(now))
        now = (double)Bun__readOriginTimer(lk_runtime(ctx)->bun_vm) / 1000000.0;
    return lk_peek(js_float64(now));
}

/// `FakeTimerFunction` in src/jsc/bindings/node/NodeTimers.cpp and `Api` in FakeTimers.rs.
enum {
    TIMERS_SET_TIMEOUT,
    TIMERS_CLEAR_TIMEOUT,
    TIMERS_SET_INTERVAL,
    TIMERS_CLEAR_INTERVAL,
    TIMERS_SET_IMMEDIATE,
    TIMERS_CLEAR_IMMEDIATE,
    TIMERS_NEXT_TICK,
    TIMERS_QUEUE_MICROTASK,
    TIMERS_REQUEST_ANIMATION_FRAME,
    TIMERS_CANCEL_ANIMATION_FRAME,
    TIMERS_DATE_NOW,
    TIMERS_PERFORMANCE_NOW,
    TIMERS_FAKE_COUNT,
};

static const struct {
    const char *name;
    int length;
    LkHostFunction *function;
    LkHostFunction *promisified;
} timers_fakes[TIMERS_FAKE_COUNT] = {
    [TIMERS_SET_TIMEOUT] = { "setTimeout", 1, timers_fake_set_timeout, timers_fake_promisified_timeout },
    [TIMERS_CLEAR_TIMEOUT] = { "clearTimeout", 1, functionClearTimeout },
    [TIMERS_SET_INTERVAL] = { "setInterval", 1, timers_fake_set_interval },
    [TIMERS_CLEAR_INTERVAL] = { "clearInterval", 1, functionClearInterval },
    [TIMERS_SET_IMMEDIATE] = { "setImmediate", 1, timers_fake_set_immediate, timers_fake_promisified_immediate },
    [TIMERS_CLEAR_IMMEDIATE] = { "clearImmediate", 1, functionClearImmediate },
    [TIMERS_NEXT_TICK] = { "nextTick", 1, timers_fake_next_tick },
    [TIMERS_QUEUE_MICROTASK] = { "queueMicrotask", 1, timers_fake_queue_microtask },
    [TIMERS_REQUEST_ANIMATION_FRAME] = { "requestAnimationFrame", 1, timers_fake_request_animation_frame },
    [TIMERS_CANCEL_ANIMATION_FRAME] = { "cancelAnimationFrame", 1, functionClearTimeout },
    [TIMERS_DATE_NOW] = { "now", 0, timers_fake_date_now },
    [TIMERS_PERFORMANCE_NOW] = { "now", 0, timers_fake_performance_now },
};

/// Gives a fake its own `[util.promisify.custom]`, which is bound to it.
static bool timers_promisify_fake(JSContext *ctx, LkValue fake, const char *name, LkHostFunction *function)
{
    LkValue promisified = lk_own(ctx, lk_new_host_function(ctx, name, 1, function, false));
    if (promisified == LK_EMPTY)
        return false;
    BunString shown = { .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)name, strlen(name) } };
    LkValue bound = Bun__JSValue__bind(promisified, ctx, fake, &shown, 1, NULL, 0);
    JSAtom key = bound == LK_EMPTY ? JS_ATOM_NULL : timers_promisify_key(ctx);
    if (key == JS_ATOM_NULL)
        return false;
    int defined = JS_DefinePropertyValue(ctx, lk_decode(fake), key, lk_dup(bound), JS_PROP_C_W_E);
    JS_FreeAtom(ctx, key);
    return defined >= 0;
}

/// One of the functions that `jest.useFakeTimers()` installs. @testing-library/dom knows a fake setTimeout by its `clock`.
LkValue Bun__FakeTimers__createFunction(JSContext *ctx, uint8_t which)
{
    if (which >= TIMERS_FAKE_COUNT)
        abort();
    LkValue fake = lk_own(ctx, lk_new_host_function(ctx, timers_fakes[which].name, timers_fakes[which].length, timers_fakes[which].function, false));
    if (fake == LK_EMPTY)
        return LK_EMPTY;
    if (timers_fakes[which].promisified && !timers_promisify_fake(ctx, fake, timers_fakes[which].name, timers_fakes[which].promisified))
        return LK_EMPTY;
    if (which == TIMERS_SET_TIMEOUT && JS_DefinePropertyValueStr(ctx, lk_decode(fake), "clock", JS_TRUE, JS_PROP_C_W_E) < 0)
        return LK_EMPTY;
    return fake;
}

/// The object that takes the place of `original`, the `performance` of the program.
LkValue Bun__FakeTimers__createPerformance(JSContext *ctx, LkValue original, double time_origin)
{
    LkValue create = lk_builtin_function(ctx, "createPerformance");
    if (create == LK_EMPTY)
        return LK_EMPTY;
    LkValue now = lk_own(ctx, lk_new_host_function(ctx, "now", 0, timers_fake_performance_now, false));
    if (now == LK_EMPTY)
        return LK_EMPTY;
    return lk_call(ctx, create, LK_UNDEFINED, 3, (LkValue[]){ original, now, lk_peek(js_float64(time_origin)) });
}

/// A WeakMap from each fake to the function that it replaced.
LkValue Bun__FakeTimers__createOriginals(JSContext *ctx)
{
    return lk_own(ctx, js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_WEAK));
}

void Bun__FakeTimers__setOriginal(JSContext *ctx, LkValue originals, LkValue fake, LkValue original)
{
    JSValueConst arguments[] = { lk_decode(fake), lk_decode(original) };
    JS_FreeValue(ctx, js_map_set(ctx, lk_decode(originals), 2, arguments, MAGIC_WEAK));
}

/// LK_EMPTY if `value` is no fake.
LkValue Bun__FakeTimers__originalOf(LkValue originals, LkValue value)
{
    JSRuntime *rt = lk_thread_runtime->rt;
    if (!JS_IsObject(lk_decode(value)))
        return LK_EMPTY;
    JSMapRecord *record = map_find_record(list_entry(rt->context_list.next, JSContext, link), JS_GetOpaque(lk_decode(originals), JS_CLASS_WEAKMAP), lk_decode(value));
    return record ? lk_own_runtime(lk_thread_runtime, js_dup(record->value)) : LK_EMPTY;
}

static JSAtom timers_atom(JSContext *ctx, const BunString *name)
{
    JSValue text = lk_from_bun(ctx, name);
    JSAtom atom = JS_IsException(text) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    if (atom == JS_ATOM_NULL)
        JS_FreeValue(ctx, JS_GetException(ctx));
    return atom;
}

/// A proxy has no properties of its own. Asking it for one would run its traps.
static bool timers_is_proxy(LkValue owner)
{
    return JS_VALUE_GET_OBJ(lk_decode(owner))->class_id == JS_CLASS_PROXY;
}

/// The property that `owner` has itself. Runs no JavaScript: LK_EMPTY for an accessor, which is never a fake, as for none.
LkValue Bun__FakeTimers__getDirect(JSContext *ctx, LkValue owner, const BunString *name)
{
    if (timers_is_proxy(owner))
        return LK_EMPTY;
    JSAtom atom = timers_atom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSPropertyDescriptor found;
    int has = JS_GetOwnProperty(ctx, &found, lk_decode(owner), atom);
    JS_FreeAtom(ctx, atom);
    if (has <= 0) {
        if (has < 0)
            JS_FreeValue(ctx, JS_GetException(ctx));
        return LK_EMPTY;
    }
    LkValue value = found.flags & JS_PROP_GETSET ? LK_EMPTY : lk_own(ctx, js_dup(found.value));
    js_free_desc(ctx, &found);
    return value;
}

/// Replaces the property and keeps its attributes: `Date.now` is not enumerable. Works on a value that is read-only and cannot be
/// configured. Runs no JavaScript.
void Bun__FakeTimers__putDirect(JSContext *ctx, LkValue owner, const BunString *name, LkValue value)
{
    if (timers_is_proxy(owner))
        return;
    JSAtom atom = timers_atom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return;
    int flags = JS_PROP_C_W_E;
    JSPropertyDescriptor found;
    if (JS_GetOwnProperty(ctx, &found, lk_decode(owner), atom) > 0) {
        flags = found.flags & JS_PROP_GETSET ? JS_PROP_WRITABLE | (found.flags & (JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE)) : found.flags & JS_PROP_C_W_E;
        js_free_desc(ctx, &found);
    }
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(lk_decode(owner)), atom);
    if (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL)
        set_value(ctx, &property->u.value, lk_dup(value));
    else if (JS_DefinePropertyValue(ctx, lk_decode(owner), atom, lk_dup(value), flags) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeAtom(ctx, atom);
}

/// `node:timers` and `node:timers/promises` keep the globals of the moment they are loaded, so they are loaded before the fakes
/// are installed.
void Bun__FakeTimers__loadNodeTimers(JSContext *ctx)
{
    static const char *const names[] = { "node:timers", "node:timers/promises" };
    for (size_t i = 0; i < countof(names); i++) {
        int32_t id = lk_builtin_module_id(names[i], strlen(names[i]));
        size_t scope = lk_scope_open(lk_runtime(ctx));
        bool threw = id >= 0 && lk_builtin_module(ctx, id) == LK_EMPTY;
        lk_scope_close(lk_runtime(ctx), scope);
        if (threw)
            return;
    }
}

LkValue Bun__FakeTimers__processObject(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_PROCESS));
}

LkValue Bun__FakeTimers__dateConstructor(JSContext *ctx)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_DATE]), JS_ATOM_constructor);
    return shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? lk_own(ctx, js_dup(property->u.value)) : LK_EMPTY;
}

/// Not a function of the program, and not one of `mock()` or `spyOn()`.
bool Bun__FakeTimers__isNativeFunction(LkValue value)
{
    JSValueConst function = lk_decode(value);
    if (!JS_IsObject(function) || JS_GetFunctionBytecode(function) || JSMock__stateOf(value) != LK_EMPTY)
        return false;
    JSClassID id = JS_VALUE_GET_OBJ(function)->class_id;
    return id == JS_CLASS_C_FUNCTION || id == JS_CLASS_C_FUNCTION_DATA || id == JS_CLASS_C_CLOSURE || id == JS_CLASS_BOUND_FUNCTION
        || id == lk_thread_runtime->host_function_class;
}

static void timers_run_step(JSContext *ctx, void *data)
{
    Bun__FakeTimers__runStep(ctx, (uint32_t)(uintptr_t)data);
}

/// Runs the step in a later turn of the event loop.
void Bun__FakeTimers__postStep(JSContext *ctx, uint32_t id)
{
    LkEventLoopTask *task = lk_event_loop_task_create(timers_run_step, NULL, (void *)(uintptr_t)id);
    Bun__Bindgen__DomContextNative__postTaskAfterYield(Bun__Bindgen__DomContextNative__ofRealm(ctx), task);
}

typedef struct TimersClock {
    bool is_set;
    double milliseconds;
} TimersClock;

static const LkStateOps timers_clock_ops = { .size = sizeof(TimersClock) };

static TimersClock *timers_clock(void)
{
    return lk_runtime_state(lk_thread_runtime->rt, LK_UNIT_TIMERS, &timers_clock_ops);
}

/// What the engine reads while `setSystemTime()` has set a time, in nanoseconds: it can be at most the year 2262.
static int64_t timers_read_clock(void *opaque)
{
    static const double most = 9223372036854.0;
    double milliseconds = trunc(timers_clock()->milliseconds);
    if (milliseconds > most)
        milliseconds = most;
    if (milliseconds < -most)
        milliseconds = -most;
    return (int64_t)milliseconds * 1000000;
}

/// The time that `Date` has from now on. NaN gives it back the real one.
void JSMock__setOverridenDateNow(JSContext *ctx, double milliseconds)
{
    *timers_clock() = (TimersClock){ !isnan(milliseconds), milliseconds };
    ctx->rt->realtime_clock = isnan(milliseconds) ? NULL : timers_read_clock;
}

/// NaN if no time was set.
double Bun__FakeTimers__overriddenDateNow(JSContext *ctx)
{
    const TimersClock *clock = timers_clock();
    return clock->is_set ? clock->milliseconds : NAN;
}
