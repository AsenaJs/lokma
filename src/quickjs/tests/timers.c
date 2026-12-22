#include "harness.h"
#include "../glue/collections.c"
#include "../glue/promise.c"
#include "../glue/timers.c"

static bool stopped;
static bool forbidden;
static int retained_handles;
static int taken_terminations;
static int handle;
static int reported;
static bool rust_throws;
static bool module_is_missing;
static bool error_cannot_be_made;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

bool JSC__JSValue__pinArrayBuffer(LkValue value)
{
    return true;
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    CHECK(bun_vm == (void *)0x1234567890ull);
    retained_handles++;
    return &handle;
}

void Bun__VmHandle__release(const void *released)
{
    if (released != &handle)
        abort();
    retained_handles--;
}

bool Bun__VmHandle__scriptAllowed(const void *asked)
{
    return !stopped;
}

bool JSC__VM__executionForbidden(JSRuntime *asked)
{
    return forbidden;
}

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *asked)
{
    return JS_IsUncatchableError(asked->rt->current_exception);
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *asked)
{
    if (lk_script_is_running(asked->rt) || !JSC__JSGlobalObject__hasPendingTerminationException(asked))
        return false;
    taken_terminations++;
    JS_FreeValue(asked, JS_GetException(asked));
    return true;
}

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    reported++;
    give("reportedError", error);
    give("reportedContext", lk_own(context, JS_GetAsyncContext(context->rt)));
}

LkValue JSGlobalObject__tryTakeException(JSContext *context)
{
    if (!JS_HasException(context))
        return LK_EMPTY;
    JSValue cell = JS_NewObject(context);
    JSValue value = JS_GetException(context);
    JS_SetPropertyStr(context, cell, "cell", JS_TRUE);
    JS_SetPropertyStr(context, cell, "value", value);
    return lk_own(context, cell);
}

LkValue lk_exception_value(LkValue v)
{
    if (!lk_is_heap(v) || !JS_IsObject(lk_decode(v)))
        return v;
    JSValue marker = JS_GetPropertyStr(ctx, lk_decode(v), "cell");
    bool is_cell = JS_IsBool(marker) && JS_VALUE_GET_BOOL(marker);
    JS_FreeValue(ctx, marker);
    return is_cell ? lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(v), "value")) : v;
}

void Bun__handleRejectedPromise(JSContext *context, LkValue promise, LkValue owner)
{
}

void Bun__handleHandledPromise(JSContext *context, LkValue promise)
{
}

void Bun__NativePromiseContext__destroy(void *native, uint8_t tag)
{
}

static LkValue scheduled(JSContext *context, const char *kind, LkValue callback, LkValue arguments, LkValue countdown)
{
    if (rust_throws) {
        JS_ThrowRangeError(context, "from Rust");
        return LK_EMPTY;
    }
    give("lastKind", lk_own(context, JS_NewString(context, kind)));
    give("lastCallback", callback);
    give("lastArguments", arguments);
    give("lastCountdown", countdown);
    return lk_own(context, JS_NewString(context, kind));
}

LkValue Bun__Timer__setTimeout(JSContext *context, LkValue callback, LkValue arguments, LkValue countdown)
{
    return scheduled(context, "timeout", callback, arguments, countdown);
}

LkValue Bun__Timer__setInterval(JSContext *context, LkValue callback, LkValue arguments, LkValue countdown)
{
    return scheduled(context, "interval", callback, arguments, countdown);
}

LkValue Bun__Timer__setImmediate(JSContext *context, LkValue callback, LkValue arguments)
{
    return scheduled(context, "immediate", callback, arguments, LK_UNDEFINED);
}

static LkValue cleared(JSContext *context, const char *kind, LkValue id)
{
    if (rust_throws) {
        JS_ThrowRangeError(context, "from Rust");
        return LK_EMPTY;
    }
    give("lastKind", lk_own(context, JS_NewString(context, kind)));
    give("lastId", id);
    return LK_UNDEFINED;
}

LkValue Bun__Timer__clearTimeout(JSContext *context, LkValue id)
{
    return cleared(context, "clearTimeout", id);
}

LkValue Bun__Timer__clearInterval(JSContext *context, LkValue id)
{
    return cleared(context, "clearInterval", id);
}

LkValue Bun__Timer__clearImmediate(JSContext *context, LkValue id)
{
    return cleared(context, "clearImmediate", id);
}

LkValue Bun__JSValue__call(JSContext *context, LkValue function, LkValue this_value, size_t argc, const LkValue *argv)
{
    if (!JS_IsFunction(context, lk_decode(function))) {
        JS_ThrowTypeError(context, "is not a function");
        return LK_EMPTY;
    }
    return lk_call(context, function, this_value, argc, argv);
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    if (error_cannot_be_made)
        return JS_ThrowRangeError(context, "no error to be had");
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    return !module_is_missing && length == 20 && !memcmp(name, "node:timers/promises", 20) ? 7 : -1;
}

LkValue lk_builtin_module(JSContext *context, uint32_t id)
{
    return js("globalThis.promises ||= { setTimeout() {}, setInterval() {}, setImmediate() {} }");
}

static JSValue get_context(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_GetAsyncContext(context->rt);
}

static JSValue terminate(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_ThrowInternalError(context, "terminated");
    JSValue error = JS_GetException(context);
    JS_SetUncatchableError(context, error);
    return JS_Throw(context, error);
}

static void set_up(void)
{
    lk_promise_install(rt);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "getContext", JS_NewCFunction(ctx, get_context, "getContext", 0));
    JS_SetPropertyStr(ctx, global, "terminate", JS_NewCFunction(ctx, terminate, "terminate", 0));
    JS_FreeValue(ctx, global);
    give("setTimeout", createSetTimeoutFunction(ctx));
    give("setInterval", createSetIntervalFunction(ctx));
    give("setImmediate", createSetImmediateFunction(ctx));
    give("clearTimeout", lk_own(ctx, lk_new_host_function(ctx, "clearTimeout", 1, functionClearTimeout, false)));
    give("clearInterval", lk_own(ctx, lk_new_host_function(ctx, "clearInterval", 1, functionClearInterval, false)));
    give("clearImmediate", lk_own(ctx, lk_new_host_function(ctx, "clearImmediate", 1, functionClearImmediate, false)));
    js("globalThis.failure = f => { try { f(); } catch (e) { return e.constructor.name + ' ' + (e.code ?? '-') + ' ' + e.message; } };"
       "globalThis.custom = Symbol.for('nodejs.util.promisify.custom');");
}

static void the_functions_look_like_those_of_bun(void)
{
    CHECK(holds("['setTimeout', 'setInterval', 'setImmediate'].every(name => {"
                "  const f = globalThis[name], d = Object.getOwnPropertyDescriptor(f, custom);"
                "  return f.name === name && f.length === 1 && d.enumerable && !d.configurable && d.set === undefined"
                "    && d.get.name === 'get' && d.get.length === 0;"
                "})"));
    CHECK(holds("failure(() => new setTimeout(() => {})).startsWith('TypeError')"));
    CHECK(holds("setTimeout[custom] === promises.setTimeout && setInterval[custom] === promises.setInterval"
                " && setImmediate[custom] === promises.setImmediate"));
    module_is_missing = true;
    CHECK(holds("failure(() => setTimeout[custom]) === 'Error - there is no built-in module node:timers/promises'"));
    module_is_missing = false;
}

static void schedules_timeouts_and_intervals(void)
{
    CHECK(holds("['setTimeout', 'setInterval'].every(name => {"
                "  const f = globalThis[name];"
                "  return failure(() => f()) === 'Error ERR_INVALID_ARG_TYPE ' + name + ' requires 1 argument (a function)'"
                "    && [1, 'x', {}, null, undefined].every(v =>"
                "      failure(() => f(v)) === 'Error ERR_INVALID_ARG_TYPE ' + name + ' expects a function');"
                "})"));
    CHECK(holds("var f = () => {}; setTimeout(f) === 'timeout' && lastCallback === f && lastArguments === undefined"
                " && lastCountdown === undefined"));
    CHECK(holds("setInterval(f, '5') === 'interval' && lastCountdown === '5' && lastArguments === undefined"));
    CHECK(holds("var list = [1, 2]; setTimeout(f, 1, list), lastArguments === list"));
    CHECK(holds("setTimeout(f, 1, undefined), lastArguments === undefined"));
    CHECK(holds("setTimeout(f, 1, 'd\u011fer'), lastArguments === 'd\u011fer'"));
    CHECK(holds("setTimeout(f, 1, 1, 2, 3), !Array.isArray(lastArguments) && typeof lastArguments === 'object'"));
    LkValue arguments = js("lastArguments");
    CHECK(lk_is_cell_butterfly(arguments) && JSC__JSCellButterfly__length(arguments) == 3);
    CHECK(JSC__JSCellButterfly__get(arguments, 2) == js("3"));
    CHECK(!lk_is_cell_butterfly(js("[1]")) && !lk_is_cell_butterfly(js("({})")) && !lk_is_cell_butterfly(js("1")));
    CHECK(!lk_is_cell_butterfly(js("'text'")) && !lk_is_cell_butterfly(LK_UNDEFINED));
    CHECK(holds("var proxied = new Proxy(f, {}); setTimeout(proxied), lastCallback === proxied"));
    rust_throws = true;
    CHECK(holds("failure(() => setTimeout(f)) === 'RangeError - from Rust'"));
    CHECK(holds("failure(() => setInterval(f)) === 'RangeError - from Rust'"));
    rust_throws = false;
}

static void schedules_immediates(void)
{
    CHECK(holds("failure(() => setImmediate()) === 'Error ERR_INVALID_ARG_TYPE setImmediate requires 1 argument (a function)'"
                " && failure(() => setImmediate(1)) === 'Error ERR_INVALID_ARG_TYPE setImmediate expects a function'"));
    CHECK(holds("var f = () => {}; setImmediate(f) === 'immediate' && lastCallback === f && lastArguments === undefined"));
    CHECK(holds("setImmediate(f, 7), lastArguments === 7"));
    CHECK(holds("setImmediate(f, 7, 8), typeof lastArguments === 'object'"));
    CHECK(JSC__JSCellButterfly__length(js("lastArguments")) == 2);
    rust_throws = true;
    CHECK(holds("failure(() => setImmediate(f)) === 'RangeError - from Rust'"));
    rust_throws = false;
}

static void throws_what_stopped_the_error_from_being_made(void)
{
    error_cannot_be_made = true;
    CHECK(holds("failure(() => setTimeout()) === 'RangeError - no error to be had'"));
    CHECK(holds("failure(() => setImmediate(1)) === 'RangeError - no error to be had'"));
    error_cannot_be_made = false;
}

static void throws_when_the_argument_list_cannot_be_made(void)
{
    js("lastKind = undefined;");
    LkValue argv[] = { js("(() => {})"), js("1"), js("'a'"), js("'b'") };
    LkCallFrame frame = { .ctx = ctx, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 4, .argv = argv };
    size_t limit = rt->malloc_state.malloc_limit;
    JS_SetMemoryLimit(rt, 1);
    LkValue result = timers_set_timeout(ctx, &frame);
    JS_SetMemoryLimit(rt, limit);
    CHECK(result == LK_EMPTY);
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(holds("lastKind === undefined"));
}

static void clears(void)
{
    CHECK(holds("clearTimeout(4), lastKind === 'clearTimeout' && lastId === 4"));
    CHECK(holds("clearInterval('5'), lastKind === 'clearInterval' && lastId === '5'"));
    CHECK(holds("var timer = {}; clearImmediate(timer), lastKind === 'clearImmediate' && lastId === timer"));
    CHECK(holds("clearTimeout() === undefined && lastId === undefined"));
    CHECK(holds("clearInterval(), lastId === undefined"));
    CHECK(holds("clearImmediate(), lastId === undefined"));
    rust_throws = true;
    CHECK(holds("failure(() => clearTimeout(1)) === 'RangeError - from Rust'"));
    rust_throws = false;
}

/// Calls what the last `setTimeout` gave Rust.
static bool fire(LkValue *thrown)
{
    return Bun__JSTimeout__call(ctx, js("globalThis.timer ||= {}"), js("lastCallback"), js("lastArguments"), thrown);
}

static void calls_the_callback_with_its_arguments(void)
{
    js("var seen; var record = function (...values) { seen = [this, values]; };");
    CHECK(holds("setTimeout(record), true"));
    CHECK(!fire(NULL));
    CHECK(holds("seen[0] === timer && seen[1].length === 0"));
    CHECK(holds("setTimeout(record, 0, [1, 2]), true"));
    CHECK(!fire(NULL));
    CHECK(holds("seen[1].length === 1 && seen[1][0].join() === '1,2'"));
    CHECK(holds("setTimeout(record, 0, 'a', null, undefined, 4), true"));
    CHECK(!fire(NULL));
    CHECK(holds("seen[1].length === 4 && seen[1][0] === 'a' && seen[1][1] === null && seen[1][2] === undefined && seen[1][3] === 4"));
    CHECK(reported == 0 && retained_handles == 0);
}

static void hands_on_what_is_thrown(void)
{
    CHECK(holds("setTimeout(() => { throw new SyntaxError('boom') }), true"));
    CHECK(fire(NULL));
    CHECK(reported == 1 && holds("reportedError.value.message === 'boom'"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown) && thrown != LK_EMPTY && reported == 1);
    give("thrownError", thrown);
    CHECK(holds("thrownError.message === 'boom'"));
    CHECK(Bun__JSTimeout__call(ctx, LK_UNDEFINED, js("5"), LK_UNDEFINED, &thrown));
    give("thrownError", thrown);
    CHECK(holds("thrownError.constructor === TypeError"));
    thrown = LK_EMPTY;
    CHECK(holds("setTimeout(() => {}), true"));
    CHECK(!fire(&thrown) && thrown == LK_EMPTY);
    reported = 0;
}

static void reports_the_exception_and_hands_on_its_value(void)
{
    CHECK(holds("setTimeout(() => { throw new SyntaxError('framed') }), true"));
    CHECK(fire(NULL));
    CHECK(holds("reportedError.cell === true && reportedError.value.message === 'framed'"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown));
    give("thrownError", thrown);
    CHECK(holds("thrownError.cell === undefined && thrownError.constructor === SyntaxError && thrownError.message === 'framed'"));
    CHECK(reported == 1);
    reported = 0;
}

static void leaves_no_scope_open(void)
{
    uint32_t depth = runtime->depth;
    CHECK(holds("setTimeout(() => { throw new Error('kept') }), true"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown));
    CHECK(runtime->depth == depth);
    collect();
    give("thrownError", thrown);
    CHECK(holds("thrownError.message === 'kept'"));
    CHECK(fire(NULL));
    CHECK(runtime->depth == depth);
    CHECK(holds("setTimeout(() => {}), true"));
    CHECK(!fire(&thrown));
    CHECK(runtime->depth == depth);
    CHECK(!fire(NULL));
    CHECK(runtime->depth == depth);
    reported = 0;
}

static void resolves_the_promise_of_a_sleep(void)
{
    LkValue promise = JSC__JSPromise__create(ctx);
    give("slept", promise);
    js("var woke = 'no'; slept.then(value => { woke = value === undefined ? 'yes' : 'with a value'; })");
    CHECK(!Bun__JSTimeout__call(ctx, LK_UNDEFINED, promise, LK_UNDEFINED, NULL));
    lk_run_jobs(rt);
    CHECK(holds("woke === 'yes'"));
}

static void runs_nothing_when_script_is_over(void)
{
    js("var runs = 0;");
    CHECK(holds("setTimeout(() => { runs++ }), true"));
    stopped = true;
    CHECK(fire(NULL));
    stopped = false;
    forbidden = true;
    CHECK(fire(NULL));
    forbidden = false;
    CHECK(holds("runs === 0") && retained_handles == 0);
    CHECK(!fire(NULL));
    CHECK(holds("runs === 1"));
}

static void takes_a_termination(void)
{
    CHECK(holds("setTimeout(() => terminate()), true"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown) && thrown == LK_EMPTY);
    CHECK(taken_terminations == 1 && reported == 0 && !JS_HasException(ctx));
    CHECK(JS_IsException(JS_Eval(ctx, "terminate()", 11, "test.js", JS_EVAL_TYPE_GLOBAL)));
    js("runs = 0;");
    CHECK(Bun__JSTimeout__call(ctx, LK_UNDEFINED, LK_UNDEFINED, LK_UNDEFINED, NULL));
    CHECK(taken_terminations == 1 && reported == 0);
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static LkValue in_context(const char *context, const char *callback)
{
    JS_SetAsyncContext(rt, lk_dup(js(context)));
    LkValue frame = AsyncContextFrame__withAsyncContextIfNeeded(ctx, js(callback));
    JS_SetAsyncContext(rt, JS_UNDEFINED);
    return frame;
}

static bool context_is(const char *expression)
{
    give("current", lk_own(ctx, JS_GetAsyncContext(rt)));
    return holds(expression);
}

static void calls_in_the_async_context_of_the_callback(void)
{
    js("var store = { name: 'store' }, during;");
    LkValue frame = in_context("store", "(function () { during = getContext(); })");
    CHECK(Bun__JSValue__isAsyncContextFrame(frame));
    CHECK(AsyncContextFrame__contextOf(frame) == js("store"));
    CHECK(AsyncContextFrame__contextOf(js("(() => {})")) == LK_UNDEFINED);
    CHECK(!Bun__JSTimeout__call(ctx, LK_UNDEFINED, frame, LK_UNDEFINED, NULL));
    CHECK(holds("during === store") && context_is("current === undefined"));

    frame = in_context("store", "(() => { throw new Error('inside') })");
    CHECK(Bun__JSTimeout__call(ctx, LK_UNDEFINED, frame, LK_UNDEFINED, NULL));
    CHECK(reported == 1 && holds("reportedContext === store") && context_is("current === undefined"));
    reported = 0;

    LkValue promise = JSC__JSPromise__create(ctx);
    JS_SetAsyncContext(rt, lk_dup(js("store")));
    LkValue wrapped = AsyncContextFrame__withAsyncContextIfNeeded(ctx, promise);
    JS_SetAsyncContext(rt, JS_UNDEFINED);
    CHECK(!Bun__JSTimeout__call(ctx, LK_UNDEFINED, wrapped, LK_UNDEFINED, NULL));
    CHECK(JS_PromiseState(ctx, lk_decode(promise)) == JS_PROMISE_FULFILLED);
}

static void drops_a_stale_context_after_a_throw(void)
{
    JS_SetAsyncContext(rt, lk_dup(js("globalThis.stale ||= {}")));
    CHECK(!Bun__JSTimeout__call(ctx, LK_UNDEFINED, js("(() => {})"), LK_UNDEFINED, NULL));
    CHECK(context_is("current === stale"));
    CHECK(Bun__JSTimeout__call(ctx, LK_UNDEFINED, js("(() => { throw 1 })"), LK_UNDEFINED, NULL));
    CHECK(context_is("current === undefined"));
    reported = 0;
}

RUN_TESTS(
    { "set up", set_up },
    { "the functions look like those of Bun", the_functions_look_like_those_of_bun },
    { "schedules timeouts and intervals", schedules_timeouts_and_intervals },
    { "schedules immediates", schedules_immediates },
    { "throws what stopped the error from being made", throws_what_stopped_the_error_from_being_made },
    { "throws when the argument list cannot be made", throws_when_the_argument_list_cannot_be_made },
    { "clears", clears },
    { "calls the callback with its arguments", calls_the_callback_with_its_arguments },
    { "hands on what is thrown", hands_on_what_is_thrown },
    { "reports the exception and hands on its value", reports_the_exception_and_hands_on_its_value },
    { "leaves no scope open", leaves_no_scope_open },
    { "resolves the promise of a sleep", resolves_the_promise_of_a_sleep },
    { "runs nothing when script is over", runs_nothing_when_script_is_over },
    { "takes a termination", takes_a_termination },
    { "calls in the async context of the callback", calls_in_the_async_context_of_the_callback },
    { "drops a stale context after a throw", drops_a_stale_context_after_a_throw }, )
