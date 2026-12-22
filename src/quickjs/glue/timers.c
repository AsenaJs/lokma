#include "../builtins.h"
#include "../lokma.h"
#include "promise.h"

/// `setTimeout`, `setInterval`, `setImmediate`, their clear functions and the call into JavaScript when one is due, on
/// quickjs-ng: the counterpart of src/jsc/bindings/node/NodeTimers.cpp and src/jsc/bindings/NodeTimerObject.cpp. The
/// timers themselves and their classes are Rust. Fake timers are not here.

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

/// `setImmediate`. `node:net` also takes it by this name, whatever the program does to the global.
LkValue functionSetImmediate(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return timers_refuse(ctx, "setImmediate requires 1 argument (a function)");
    if (!JS_IsFunction(ctx, lk_decode(frame->argv[0])))
        return timers_refuse(ctx, "setImmediate expects a function");
    LkValue arguments = timers_arguments(ctx, frame, 1);
    return arguments == LK_EMPTY ? LK_EMPTY : Bun__Timer__setImmediate(ctx, frame->argv[0], arguments);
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

/// A function with Node's `[util.promisify.custom]`: an enumerable accessor that cannot be removed.
static LkValue timers_function(JSContext *ctx, const char *name, LkHostFunction *function, LkHostFunction *promisified)
{
    LkValue made = lk_own(ctx, lk_new_host_function(ctx, name, 1, function, false));
    if (made == LK_EMPTY)
        return LK_EMPTY;
    LkValue description = lk_own(ctx, JS_NewString(ctx, "nodejs.util.promisify.custom"));
    if (description == LK_EMPTY)
        return LK_EMPTY;
    JSValue argument = lk_decode(description);
    LkValue symbol = lk_own(ctx, js_symbol_for(ctx, JS_UNDEFINED, 1, (JSValueConst *)&argument));
    if (symbol == LK_EMPTY)
        return LK_EMPTY;
    JSAtom key = JS_ValueToAtom(ctx, lk_decode(symbol));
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
