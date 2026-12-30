#include "harness.h"
#include "../glue/collections.c"
#include "../glue/error.c"

size_t Bun__stringSyntheticAllocationLimit = UINT32_MAX;
#include "../glue/promise.c"
#include "../glue/timers.c"

static bool stopped;
static bool forbidden;
static int retained_handles;
static int forbidden_executions;
static int handle;
static int reported;
static bool reported_a_cell;
static bool rust_throws;
static bool module_is_missing;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkValue stack_name_symbol;

LkValue lk_private_symbol(JSRuntime *runtime, LkPrivateName name)
{
    CHECK(runtime == rt && name == LK_PRIVATE_stackName);
    if (stack_name_symbol == LK_EMPTY)
        stack_name_symbol = js("globalThis.stackName ??= Symbol()");
    return stack_name_symbol;
}

bool JSC__JSValue__pinArrayBuffer(LkValue value)
{
    return true;
}

void lk_module_forget_file_context(JSContext *asked)
{
    CHECK(asked == ctx);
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

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    reported++;
    reported_a_cell = error_exception_of(error) != NULL;
    give("reportedError", lk_exception_value(error));
    give("reportedContext", lk_own(context, JS_GetAsyncContext(context->rt)));
}

void Bun__reportError(JSContext *context, LkValue error)
{
    Bun__reportUnhandledError(context, error);
}

uintptr_t lk_lend_stack_to_report(JSRuntime *engine)
{
    return 0;
}

void lk_take_back_stack(JSRuntime *engine, uintptr_t limit)
{
}

void Bun__remapStackFramePositions(void *bun_vm, ErrorZigFrame *frames, size_t count)
{
}

BunString Bun__inspect_singleline(JSContext *context, LkValue value)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

LkValue Bun__Process__getExecArgv(JSContext *context)
{
    return LK_UNDEFINED;
}

void lk_forbid_execution(JSRuntime *asked)
{
    forbidden_executions++;
}

bool Bun__isCodeGenerationDisallowedByTrimming(void)
{
    return false;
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

static LkValue installed_fake;
static int steps;
static uint32_t last_step;
static LkEventLoopTask *posted;
static int origin_timer_reads;

static LkValue fake_scheduled(const char *kind, LkValue callback, LkValue arguments, LkValue countdown)
{
    char name[40];
    snprintf(name, sizeof(name), "fake %s", kind);
    return scheduled(ctx, name, callback, arguments, countdown);
}

LkValue Bun__FakeTimers__setTimeout(JSContext *context, LkValue callback, LkValue arguments, LkValue countdown)
{
    return fake_scheduled("timeout", callback, arguments, countdown);
}

LkValue Bun__FakeTimers__setInterval(JSContext *context, LkValue callback, LkValue arguments, LkValue countdown)
{
    return fake_scheduled("interval", callback, arguments, countdown);
}

LkValue Bun__FakeTimers__setImmediate(JSContext *context, LkValue callback, LkValue arguments)
{
    return fake_scheduled("immediate", callback, arguments, LK_UNDEFINED);
}

LkValue Bun__FakeTimers__requestAnimationFrame(JSContext *context, LkValue function, LkValue callback)
{
    CHECK(function == js("fakes.requestAnimationFrame"));
    return fake_scheduled("frame", callback, LK_UNDEFINED, LK_UNDEFINED);
}

void Bun__FakeTimers__queueTick(JSContext *context, LkValue callback, LkValue arguments)
{
    fake_scheduled("tick", callback, arguments, LK_UNDEFINED);
}

bool Bun__FakeTimers__isInstalled(LkValue function)
{
    return function == installed_fake;
}

void Bun__FakeTimers__runStep(JSContext *context, uint32_t id)
{
    steps++;
    last_step = id;
}

double Bun__FakeTimers__replacedPerformanceNow(void)
{
    return origin_timer_reads ? NAN : 12.5;
}

void Bun__Process__queueNextTick(JSContext *context, TimersSlice callback_and_arguments)
{
    CHECK(callback_and_arguments.length == 2);
    scheduled(context, "real tick", callback_and_arguments.values[0], callback_and_arguments.values[1], LK_UNDEFINED);
}

uint64_t Bun__readOriginTimer(void *bun_vm)
{
    return 7000000;
}

LkValue Bun__JSValue__bind(LkValue function, JSContext *context, LkValue bind_this, const BunString *name, double length, const LkValue *args, size_t args_len)
{
    CHECK(length == 1 && !args_len);
    JSValueConst target = lk_decode(function), receiver = lk_decode(bind_this);
    return lk_own(context, js_function_bind(context, target, 1, &receiver));
}

LkValue JSMock__stateOf(LkValue value)
{
    return value == js("globalThis.spy") && value != LK_UNDEFINED ? value : LK_EMPTY;
}

JSContext *lk_realm_default(JSContext *context)
{
    return context;
}

JSValue lk_realm_object(JSContext *context, LkRealmObject object)
{
    CHECK(object == LK_REALM_PROCESS);
    return lk_dup(js("({ isProcess: true })"));
}

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *context)
{
    return &handle;
}

void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *task)
{
    CHECK(context == &handle);
    posted = task;
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    CHECK(!strcmp(name, "createPerformance"));
    return js("(original, now, timeOrigin) => ({ original, now, timeOrigin })");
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
    JSC__JSGlobalObject__throwTerminationException(context);
    return JS_EXCEPTION;
}

static JSValue throw_uncatchable(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_ThrowInternalError(context, "uncatchable");
    JSValue error = JS_GetException(context);
    JS_SetUncatchableError(context, error);
    return JS_Throw(context, error);
}

static void set_up(void)
{
    lk_error_install(ctx);
    lk_promise_install(rt);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "getContext", JS_NewCFunction(ctx, get_context, "getContext", 0));
    JS_SetPropertyStr(ctx, global, "terminate", JS_NewCFunction(ctx, terminate, "terminate", 0));
    JS_SetPropertyStr(ctx, global, "throwUncatchable", JS_NewCFunction(ctx, throw_uncatchable, "throwUncatchable", 0));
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
                "  return failure(() => f()) === 'TypeError ERR_INVALID_ARG_TYPE ' + name + ' requires 1 argument (a function)'"
                "    && [1, 'x', {}, null, undefined].every(v =>"
                "      failure(() => f(v)) === 'TypeError ERR_INVALID_ARG_TYPE ' + name + ' expects a function');"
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
    CHECK(holds("failure(() => setImmediate()) === 'TypeError ERR_INVALID_ARG_TYPE setImmediate requires 1 argument (a function)'"
                " && failure(() => setImmediate(1)) === 'TypeError ERR_INVALID_ARG_TYPE setImmediate expects a function'"));
    CHECK(holds("var f = () => {}; setImmediate(f) === 'immediate' && lastCallback === f && lastArguments === undefined"));
    CHECK(holds("setImmediate(f, 7), lastArguments === 7"));
    CHECK(holds("setImmediate(f, 7, 8), typeof lastArguments === 'object'"));
    CHECK(JSC__JSCellButterfly__length(js("lastArguments")) == 2);
    rust_throws = true;
    CHECK(holds("failure(() => setImmediate(f)) === 'RangeError - from Rust'"));
    rust_throws = false;
}

static void keeps_the_reason_when_the_error_cannot_be_made(void)
{
    LkValue number = js("1");
    LkCallFrame without = { .ctx = ctx, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED };
    LkCallFrame refused = { .ctx = ctx, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = &number };
    size_t limit = rt->malloc_state.malloc_limit;
    JS_SetMemoryLimit(rt, 1);
    LkValue result = timers_set_timeout(ctx, &without);
    JS_SetMemoryLimit(rt, limit);
    CHECK(result == LK_EMPTY && JS_HasException(ctx));
    CHECK(!JS_IsException(rt->current_exception));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_SetMemoryLimit(rt, 1);
    result = functionSetImmediate(ctx, &refused);
    JS_SetMemoryLimit(rt, limit);
    CHECK(result == LK_EMPTY && JS_HasException(ctx));
    CHECK(!JS_IsException(rt->current_exception));
    JS_FreeValue(ctx, JS_GetException(ctx));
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

    LkValue many[4098];
    many[0] = argv[0];
    for (size_t i = 1; i < countof(many); i++)
        many[i] = argv[1];
    frame.argc = countof(many);
    frame.argv = many;
    collect();
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 32 * 1024);
    result = timers_set_timeout(ctx, &frame);
    JS_SetMemoryLimit(rt, limit);
    CHECK(result == LK_EMPTY && JS_HasException(ctx));
    CHECK(!JS_IsUncatchableError(rt->current_exception));
    give("thrownError", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrownError.constructor === RangeError && thrownError.message === 'Out of memory'"));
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
    CHECK(reported == 1 && holds("reportedError.message === 'boom'"));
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
    CHECK(holds("var framed = new SyntaxError('framed'); setTimeout(() => { throw framed }), true"));
    CHECK(fire(NULL));
    CHECK(reported_a_cell && holds("reportedError === framed"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown));
    CHECK(!error_exception_of(thrown) && thrown == js("framed"));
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
    LkValue thrown = LK_NULL;
    CHECK(fire(&thrown) && thrown == LK_NULL);
    CHECK(forbidden_executions == 1 && reported == 0 && !JS_HasException(ctx));
    CHECK(JS_IsException(JS_Eval(ctx, "terminate()", 11, "test.js", JS_EVAL_TYPE_GLOBAL)));
    js("runs = 0;");
    CHECK(Bun__JSTimeout__call(ctx, LK_UNDEFINED, LK_UNDEFINED, LK_UNDEFINED, NULL));
    CHECK(forbidden_executions == 1 && reported == 0);
    JSGlobalObject__clearTerminationException(ctx);
}

static void hands_on_an_uncatchable_error_that_is_not_the_termination(void)
{
    int forbidden_before = forbidden_executions;
    CHECK(holds("setTimeout(() => throwUncatchable()), true"));
    LkValue thrown = LK_EMPTY;
    CHECK(fire(&thrown) && thrown != LK_EMPTY && reported == 0);
    CHECK(JS_IsUncatchableError(lk_decode(thrown)));
    give("thrownError", thrown);
    CHECK(holds("thrownError.message === 'uncatchable'"));
    CHECK(fire(NULL));
    CHECK(reported == 1 && reported_a_cell && holds("reportedError.message === 'uncatchable'"));
    CHECK(forbidden_executions == forbidden_before && !JS_HasException(ctx));
    reported = 0;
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

static BunString named(const char *name)
{
    return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)name, strlen(name) } };
}

static bool did(const char *source, const char *kind)
{
    js("lastKind = undefined");
    if (js(source) == LK_EMPTY)
        return false;
    give("kind", lk_own(ctx, JS_NewString(ctx, kind)));
    return holds("lastKind === kind");
}

static void makes_fakes(void)
{
    static const char *const names[] = { "setTimeout", "clearTimeout", "setInterval", "clearInterval", "setImmediate", "clearImmediate",
        "nextTick", "queueMicrotask", "requestAnimationFrame", "cancelAnimationFrame", "dateNow", "performanceNow" };
    js("globalThis.fakes = {}");
    for (uint8_t i = 0; i < countof(names); i++) {
        give("made", Bun__FakeTimers__createFunction(ctx, i));
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        js("fakes[name] = made");
    }
    CHECK(holds("Object.entries(fakes).every(([name, fake]) => fake.name === (name.endsWith('Now') ? 'now' : name) && fake.length === (name.endsWith('Now') ? 0 : 1))"));
    CHECK(holds("fakes.setTimeout.clock === true && fakes.setInterval.clock === undefined"));
    CHECK(holds("typeof fakes.setTimeout[Symbol.for('nodejs.util.promisify.custom')] === 'function' && !(Symbol.for('nodejs.util.promisify.custom') in fakes.setInterval)"));
}

static void a_fake_is_real_once_it_is_removed(void)
{
    static const struct {
        const char *name;
        const char *call;
        const char *fake;
        const char *real;
    } rows[] = {
        { "fakes.setTimeout", "fakes.setTimeout(() => 1, 5, 1, 2)", "fake timeout", "timeout" },
        { "fakes.setInterval", "fakes.setInterval(() => 1, 5)", "fake interval", "interval" },
        { "fakes.setImmediate", "fakes.setImmediate(() => 1)", "fake immediate", "immediate" },
        { "fakes.nextTick", "fakes.nextTick(() => 1, 5)", "fake tick", "real tick" },
        { "fakes.setTimeout", "fakes.setTimeout[Symbol.for('nodejs.util.promisify.custom')](5, 'value')", "fake timeout", "timeout" },
        { "fakes.setImmediate", "fakes.setImmediate[Symbol.for('nodejs.util.promisify.custom')]('value')", "fake immediate", "immediate" },
    };
    for (size_t i = 0; i < countof(rows); i++) {
        installed_fake = js(rows[i].name);
        CHECK(did(rows[i].call, rows[i].fake));
        installed_fake = LK_EMPTY;
        CHECK(did(rows[i].call, rows[i].real));
    }
    installed_fake = js("fakes.queueMicrotask");
    CHECK(did("fakes.queueMicrotask(() => { globalThis.ran = 1 })", "fake tick") && holds("globalThis.ran === undefined"));
    installed_fake = LK_EMPTY;
    js("fakes.queueMicrotask(() => { globalThis.ran = 1 })");
    jobs();
    CHECK(holds("ran === 1"));
    CHECK(did("fakes.requestAnimationFrame(() => 1)", "fake frame"));
    static const char *const refused[] = { "fakes.nextTick(1)", "fakes.queueMicrotask()", "fakes.requestAnimationFrame({})", "fakes.setTimeout()", "fakes.setImmediate(1)" };
    for (size_t i = 0; i < countof(refused); i++) {
        CHECK(js(refused[i]) == LK_EMPTY);
        CHECK(threw("TypeError") && holds("thrown.code === 'ERR_INVALID_ARG_TYPE'"));
    }
    js("fakes.nextTick(1)");
    CHECK(threw("TypeError") && holds("thrown.message === 'The \"callback\" argument must be of type function. Received type number (1)'"));
}

static void a_fake_clock_moves_the_date(void)
{
    CHECK(isnan(Bun__FakeTimers__overriddenDateNow(ctx)));
    JSMock__setOverridenDateNow(ctx, 86400000.75);
    CHECK(Bun__FakeTimers__overriddenDateNow(ctx) == 86400000.75);
    CHECK(holds("Date.now() === 86400000.75 && new Date().toISOString() === '1970-01-02T00:00:00.000Z' && fakes.dateNow() === 86400000.75"));
    JSMock__setOverridenDateNow(ctx, -1500);
    CHECK(holds("Date.now() === -1500"));
    JSMock__setOverridenDateNow(ctx, -1500.5);
    CHECK(holds("new Date().getTime() === -1500"));
    JSMock__setOverridenDateNow(ctx, 8.64e15);
    CHECK(holds("new Date().getUTCFullYear() === 275760"));
    JSMock__setOverridenDateNow(ctx, 8.65e15);
    CHECK(holds("Date.now() === 8.65e15 && Number.isNaN(new Date().getTime())"));
    JSContext *other = JS_NewContext(rt);
    JSValue there = JS_Eval(other, "Date.now() > 1.6e12 && new Date().getTime() < 8e15", 50, "other.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_TAG(there) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(there));
    JS_FreeContext(other);
    JSMock__setOverridenDateNow(ctx, NAN);
    CHECK(isnan(Bun__FakeTimers__overriddenDateNow(ctx)) && holds("Date.now() > 1.6e12"));
    CHECK(holds("fakes.performanceNow() === 12.5"));
    origin_timer_reads = 1;
    CHECK(holds("fakes.performanceNow() === 7"));
    origin_timer_reads = 0;
    give("performance", Bun__FakeTimers__createPerformance(ctx, js("fakes"), 99.5));
    CHECK(holds("performance.original === fakes && performance.now() === 12.5 && performance.timeOrigin === 99.5"));
}

static void loads_the_modules_and_keeps_no_value(void)
{
    size_t length = lk_thread_runtime->length;
    Bun__FakeTimers__loadNodeTimers(ctx);
    CHECK(lk_thread_runtime->length == length && !JS_HasException(ctx));
}

static void replaces_properties_and_remembers_them(void)
{
    js("var owner = { get accessor() { throw 1 }, plain: 1 }; Object.defineProperty(owner, 'hidden', { value: 2, configurable: true, writable: true })");
    BunString hidden = named("hidden"), accessor = named("accessor"), missing = named("missing"), plain = named("plain");
    CHECK(Bun__FakeTimers__getDirect(ctx, js("owner"), &hidden) == lk_peek(js_int32(2)));
    CHECK(Bun__FakeTimers__getDirect(ctx, js("owner"), &accessor) == LK_EMPTY && Bun__FakeTimers__getDirect(ctx, js("owner"), &missing) == LK_EMPTY);
    Bun__FakeTimers__putDirect(ctx, js("owner"), &hidden, js("3"));
    Bun__FakeTimers__putDirect(ctx, js("owner"), &plain, js("4"));
    Bun__FakeTimers__putDirect(ctx, js("owner"), &missing, js("5"));
    Bun__FakeTimers__putDirect(ctx, js("owner"), &accessor, js("6"));
    CHECK(holds("owner.hidden === 3 && Object.keys(owner).join() === 'accessor,plain,missing' && owner.plain === 4 && owner.missing === 5 && owner.accessor === 6"));
    js("Object.defineProperty(owner, 'locked', { value: 7, enumerable: true })");
    BunString locked = named("locked");
    Bun__FakeTimers__putDirect(ctx, js("owner"), &locked, js("8"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(owner, 'locked')) === '{\"value\":8,\"writable\":false,\"enumerable\":true,\"configurable\":false}'"));
    js("var traps = 0; owner = new Proxy({ plain: 1 }, new Proxy({}, { get() { traps++ } }))");
    CHECK(Bun__FakeTimers__getDirect(ctx, js("owner"), &plain) == LK_EMPTY);
    Bun__FakeTimers__putDirect(ctx, js("owner"), &plain, js("2"));
    CHECK(holds("traps === 0 && owner.plain === 1"));
    js("owner = {}");
    LkValue originals = Bun__FakeTimers__createOriginals(ctx);
    Bun__FakeTimers__setOriginal(ctx, originals, js("fakes.setTimeout"), js("owner"));
    CHECK(Bun__FakeTimers__originalOf(originals, js("fakes.setTimeout")) == js("owner"));
    CHECK(Bun__FakeTimers__originalOf(originals, js("owner")) == LK_EMPTY && Bun__FakeTimers__originalOf(originals, LK_TRUE) == LK_EMPTY && Bun__FakeTimers__originalOf(originals, LK_EMPTY) == LK_EMPTY);
    js("globalThis.spy = fakes.nextTick");
    CHECK(Bun__FakeTimers__isNativeFunction(js("Date.now")) && Bun__FakeTimers__isNativeFunction(js("fakes.setTimeout")));
    CHECK(!Bun__FakeTimers__isNativeFunction(js("spy")) && !Bun__FakeTimers__isNativeFunction(js("() => 1")) && !Bun__FakeTimers__isNativeFunction(LK_TRUE));
    CHECK(Bun__FakeTimers__dateConstructor(ctx) == js("Date"));
    give("process", Bun__FakeTimers__processObject(ctx));
    CHECK(holds("process.isProcess"));
    Bun__FakeTimers__postStep(ctx, 41);
    CHECK(posted && !steps);
    Bun__performTask(ctx, posted);
    CHECK(steps == 1 && last_step == 41);
    js("delete globalThis.spy; fakes = owner = performance = process = made = undefined; lastKind = lastCallback = lastArguments = undefined");
}

RUN_TESTS(
    { "set up", set_up },
    { "the functions look like those of Bun", the_functions_look_like_those_of_bun },
    { "schedules timeouts and intervals", schedules_timeouts_and_intervals },
    { "schedules immediates", schedules_immediates },
    { "keeps the reason when the error cannot be made", keeps_the_reason_when_the_error_cannot_be_made },
    { "throws when the argument list cannot be made", throws_when_the_argument_list_cannot_be_made },
    { "clears", clears },
    { "calls the callback with its arguments", calls_the_callback_with_its_arguments },
    { "hands on what is thrown", hands_on_what_is_thrown },
    { "reports the exception and hands on its value", reports_the_exception_and_hands_on_its_value },
    { "leaves no scope open", leaves_no_scope_open },
    { "resolves the promise of a sleep", resolves_the_promise_of_a_sleep },
    { "runs nothing when script is over", runs_nothing_when_script_is_over },
    { "takes a termination", takes_a_termination },
    { "hands on an uncatchable error that is not the termination", hands_on_an_uncatchable_error_that_is_not_the_termination },
    { "calls in the async context of the callback", calls_in_the_async_context_of_the_callback },
    { "drops a stale context after a throw", drops_a_stale_context_after_a_throw },
    { "makes fakes", makes_fakes },
    { "a fake is real once it is removed", a_fake_is_real_once_it_is_removed },
    { "a fake clock moves the date", a_fake_clock_moves_the_date },
    { "loads the modules and keeps no value", loads_the_modules_and_keeps_no_value },
    { "replaces properties and remembers them", replaces_properties_and_remembers_them }, )
