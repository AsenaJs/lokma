#include "harness.h"
#include "../glue/promise.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static bool stopped;
static bool forbidden;
static int retained_handles;
static int taken_terminations;
static int forgotten_files;
static bool ticks_waited;
static int handle;
static void (*during_rejection)(void);

void lk_module_forget_file_context(JSContext *asked)
{
    forgotten_files++;
    ticks_waited = promise_has_ticks(asked);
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
    CHECK(asked == &handle);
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

static void call_global(const char *name, uint32_t argc, const LkValue *argv)
{
    CHECK(lk_call(ctx, js(name), LK_UNDEFINED, argc, argv) != LK_EMPTY);
}

LkValue JSGlobalObject__tryTakeException(JSContext *context)
{
    return lk_own(context, JS_GetException(context));
}

void Bun__reportUnhandledError(JSContext *asked, LkValue error)
{
    call_global("onUncaught", 1, &error);
}

void Bun__handleRejectedPromise(JSContext *asked, LkValue promise, LkValue owner)
{
    LkValue arguments[] = { promise, JSC__JSPromise__result(promise, rt), owner };
    call_global("onUnhandled", 3, arguments);
    if (during_rejection)
        during_rejection();
}

static JSContext *handled_in;

void Bun__handleHandledPromise(JSContext *asked, LkValue promise)
{
    handled_in = asked;
    LkValue arguments[] = { promise, JSC__JSPromise__result(promise, rt) };
    call_global("onHandled", 2, arguments);
}

static void *destroyed_native;
static int destroyed_tag;
static int destroyed_count;

void Bun__NativePromiseContext__destroy(void *native, uint8_t tag)
{
    destroyed_native = native;
    destroyed_tag = tag;
    destroyed_count++;
}

static JSValue get_context(JSContext *asked, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_GetAsyncContext(asked->rt);
}

static JSValue set_context(JSContext *asked, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_SetAsyncContext(asked->rt, js_dup(argv[0]));
    return JS_UNDEFINED;
}

static LkValue queue_microtask(JSContext *realm, LkCallFrame *frame)
{
    lk_queue_microtask(realm, frame->argv[0], frame->argc - 1, frame->argv + 1);
    return LK_UNDEFINED;
}

static LkValue tick_field(JSContext *realm, LkCallFrame *frame)
{
    LkInstance *queue = lk_any_instance(lk_decode(frame->argv[0]));
    int index = JS_VALUE_GET_INT(lk_decode(frame->argv[1]));
    lk_instance_set_slot(lk_runtime(realm), queue, index, lk_dup(frame->argv[2]));
    return LK_UNDEFINED;
}

static LkValue tick_queue(JSContext *realm, LkCallFrame *frame)
{
    return lk_next_tick_queue(realm);
}

static LkValue terminate(JSContext *realm, LkCallFrame *frame)
{
    JS_ThrowInternalError(realm, "terminated");
    JS_SetUncatchableError(realm, realm->rt->current_exception);
    return LK_EMPTY;
}

static LkValue checkpoint(JSContext *realm, LkCallFrame *frame)
{
    return lk_peek(JS_NewInt32(realm, JSC__JSGlobalObject__drainMicrotasks(realm)));
}

static void give_function(const char *name, LkHostFunction *function)
{
    give(name, lk_own(ctx, lk_new_host_function(ctx, name, 0, function, false)));
}

static const char *const prelude =
    "globalThis.lines = [];"
    "globalThis.note = line => { lines.push(String(line)) };"
    "globalThis.taken = () => lines.splice(0).join(' ');"
    "globalThis.onUncaught = error => note(`uncaught:${error?.message ?? error}/${getContext()}`);"
    "globalThis.onUnhandled = (promise, reason, owner) => note(`unhandled:${reason}/${getContext()}/${owner}`);"
    "globalThis.onHandled = (promise, reason) => note(`handled:${reason}`);"
    "globalThis.within = (context, callback) => {"
    "  const previous = getContext(); setContext(context);"
    "  try { return callback() } finally { setContext(previous) }"
    "};"
    "globalThis.startTicks = () => {"
    "  const marker = tickQueue(); const ticks = [];"
    "  setTickField(marker, 2, () => {"
    "    do {"
    "      while (ticks.length) {"
    "        const { callback, context } = ticks.shift(); const restore = getContext();"
    "        setContext(context); callback(); setContext(restore);"
    "      }"
    "      runJobs();"
    "    } while (ticks.length);"
    "    setTickField(marker, 0, 0);"
    "  });"
    "  globalThis.nextTick = callback => { ticks.push({ callback, context: getContext() }); setTickField(marker, 0, 1) };"
    "};";

static void set_up(void)
{
    lk_promise_install(rt);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "getContext", JS_NewCFunction(ctx, get_context, "getContext", 0));
    JS_SetPropertyStr(ctx, global, "setContext", JS_NewCFunction(ctx, set_context, "setContext", 1));
    JS_FreeValue(ctx, global);
    give_function("queueMicrotask", queue_microtask);
    give_function("setTickField", tick_field);
    give_function("tickQueue", tick_queue);
    give_function("runJobs", lk_run_jobs_function);
    give_function("terminate", terminate);
    give_function("checkpoint", checkpoint);
    CHECK(js(prelude) != LK_EMPTY);
}

static uint8_t drain(void)
{
    return JSC__JSGlobalObject__drainMicrotasks(ctx);
}

static bool noted(const char *expected)
{
    LkValue lines = js("taken()");
    const char *text = JS_ToCString(ctx, lk_decode(lines));
    bool same = !strcmp(text, expected);
    if (!same)
        printf("     expected: %s\n     noted:    %s\n", expected, text);
    JS_FreeCString(ctx, text);
    return same;
}

static void creates_settled_promises(void)
{
    LkValue pending = JSC__JSPromise__create(ctx);
    CHECK(JSC__JSPromise__status(pending) == 0);
    CHECK(JSC__JSPromise__result(pending, rt) == LK_EMPTY);
    give("made", pending);
    CHECK(holds("made instanceof Promise && Object.getPrototypeOf(made) === Promise.prototype && Reflect.ownKeys(made).length === 0"));

    LkValue fulfilled = JSC__JSPromise__resolvedPromise(ctx, js("'value'"));
    CHECK(JSC__JSPromise__status(fulfilled) == 1);
    give("result", JSC__JSPromise__result(fulfilled, rt));
    CHECK(holds("result === 'value'"));

    LkValue inner = js("globalThis.inner = Promise.resolve(1)");
    CHECK(JSC__JSPromise__result(JSC__JSPromise__resolvedPromiseValue(ctx, inner), rt) == inner);
    CHECK(JSC__JSInternalPromise__resolvedPromise(ctx, inner) == inner);
    CHECK(JSC__JSPromise__result(JSC__JSInternalPromise__resolvedPromise(ctx, js("7")), rt) == js("7"));

    LkValue rejected = JSC__JSPromise__rejectedPromise(ctx, js("'\\u0131 reason'"));
    CHECK(JSC__JSPromise__status(rejected) == 2);
    give("result", JSC__JSPromise__result(rejected, rt));
    CHECK(holds("result === '\\u0131 reason'"));
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:\xc4\xb1 reason/undefined/null"));
    CHECK(JSC__JSPromise__status(JSC__JSPromise__rejectedPromise(ctx, LK_EMPTY)) == 0);
}

static void settles_once(void)
{
    LkValue promise = JSC__JSPromise__create(ctx);
    give("promise", promise);
    js("promise.then(value => note(`then:${value}`), error => note(`catch:${error}`))");
    JSC__JSPromise__resolve(promise, ctx, js("1"));
    JSC__JSPromise__resolve(promise, ctx, js("2"));
    JSC__JSPromise__reject(promise, ctx, js("3"));
    JSC__JSPromise__rejectAsHandled(promise, ctx, js("4"));
    CHECK(noted(""));
    CHECK(drain() == 0);
    CHECK(noted("then:1"));

    promise = JSC__JSPromise__create(ctx);
    give("promise", promise);
    js("promise.then(value => note(`then:${value}`), error => note(`catch:${error}`))");
    JSC__JSPromise__resolve(promise, ctx, js("({ then(resolve) { note('adopted'); resolve('late') } })"));
    CHECK(JSC__JSPromise__status(promise) == 0);
    CHECK(JSC__JSPromise__result(promise, rt) == LK_EMPTY);
    JSC__JSPromise__reject(promise, ctx, js("'ignored'"));
    CHECK(drain() == 0);
    CHECK(noted("adopted then:late"));

    promise = JSC__JSPromise__create(ctx);
    give("promise", promise);
    js("promise.catch(error => note(`catch:${error}`))");
    JSC__JSPromise__reject(promise, ctx, js("'bad'"));
    CHECK(drain() == 0);
    CHECK(noted("catch:bad"));
}

static void resolves_like_the_language(void)
{
    LkValue promise = JSC__JSPromise__create(ctx);
    give("promise", promise);
    js("promise.catch(error => note(error.name))");
    JSC__JSPromise__resolve(promise, ctx, promise);
    drain();
    CHECK(noted("TypeError"));

    promise = JSC__JSPromise__create(ctx);
    give("promise", promise);
    js("promise.catch(error => note(error.message))");
    JSC__JSPromise__resolve(promise, ctx, js("({ get then() { throw new Error('getter') } })"));
    drain();
    CHECK(noted("getter"));

    promise = JSC__JSPromise__create(ctx);
    JSC__JSPromise__resolve(promise, ctx, js("({ then: 5 })"));
    CHECK(JSC__JSPromise__status(promise) == 1);

    promise = JSC__JSPromise__create(ctx);
    JSC__JSPromise__resolve(promise, ctx, js("({ get then() { return terminate() } })"));
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    CHECK(JSC__JSPromise__status(promise) == 0);
    JS_FreeValue(ctx, JS_GetException(ctx));

    give("native", JSC__JSPromise__create(ctx));
    js("globalThis.resolve = undefined; globalThis.scripted = new Promise(r => { resolve = r });"
       "native.then(() => note('n1')).then(() => note('n2')).then(() => note('n3')).then(() => note('n4'));"
       "scripted.then(() => note('s1')).then(() => note('s2')).then(() => note('s3')).then(() => note('s4'));");
    JSC__JSPromise__resolve(js("native"), ctx, js("Promise.resolve()"));
    js("resolve(Promise.resolve())");
    drain();
    CHECK(noted("n1 s1 n2 s2 n3 s3 n4 s4"));
}

static void pipes(void)
{
    LkValue target = JSC__JSPromise__create(ctx);
    give("target", target);
    give("source", js("new Promise(resolve => { globalThis.resolveSource = resolve })"));
    js("target.then(value => note(`then:${value.name}`))");
    JSC__JSPromise__pipeFrom(target, ctx, js("source"));
    JSC__JSPromise__reject(target, ctx, js("'ignored'"));
    js("resolveSource({ name: 'plain', get then() { note('looked'); } })");
    drain();
    CHECK(noted("looked then:plain"));
    CHECK(JSC__JSPromise__result(target, rt) == JSC__JSPromise__result(js("source"), rt));

    target = JSC__JSPromise__create(ctx);
    give("target", target);
    js("target.catch(error => note(`catch:${error}`))");
    JSC__JSPromise__pipeFrom(target, ctx, js("Promise.reject('piped')"));
    drain();
    lk_report_rejections(ctx);
    CHECK(noted("catch:piped"));

    JSC__JSPromise__pipeFrom(target, ctx, js("Promise.reject('left alone')"));
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:left alone/undefined/null"));
}

static LkValue returns_opaque(void *opaque, JSContext *realm)
{
    return *(LkValue *)opaque;
}

static LkValue borrows_a_slot(void *opaque, JSContext *realm)
{
    JSValue global = JS_GetGlobalObject(realm);
    JSValue slot = JS_GetPropertyStr(realm, global, "slot");
    LkValue borrowed = lk_peek(slot);
    JS_FreeValue(realm, slot);
    JS_FreeValue(realm, global);
    return borrowed;
}

static LkValue throws_opaque(void *opaque, JSContext *realm)
{
    JS_Throw(realm, lk_dup(*(LkValue *)opaque));
    return LK_EMPTY;
}

static LkValue terminates(void *opaque, JSContext *realm)
{
    return terminate(realm, NULL);
}

static void wraps_a_native_call(void)
{
    size_t mark = lk_scope_open(runtime);
    js("globalThis.slot = Promise.resolve('from a slot')");
    lk_scope_close(runtime, mark);
    LkValue owned = JSC__JSPromise__wrap(ctx, NULL, borrows_a_slot);
    js("slot = undefined");
    CHECK(JSC__JSPromise__status(owned) == 1);
    LkValue value = js("'plain'");
    LkValue promise = JSC__JSPromise__wrap(ctx, &value, returns_opaque);
    CHECK(JSC__JSPromise__status(promise) == 1 && JSC__JSPromise__result(promise, rt) == value);
    value = js("Promise.resolve(4)");
    CHECK(JSC__JSPromise__wrap(ctx, &value, returns_opaque) == value);
    value = js("({ then(resolve) { resolve('from thenable') } })");
    promise = JSC__JSPromise__wrap(ctx, &value, returns_opaque);
    CHECK(JSC__JSPromise__status(promise) == 0);
    drain();
    give("result", JSC__JSPromise__result(promise, rt));
    CHECK(holds("result === 'from thenable'"));
    value = js("globalThis.error = new RangeError('returned')");
    promise = JSC__JSPromise__wrap(ctx, &value, returns_opaque);
    CHECK(JSC__JSPromise__status(promise) == 2 && JSC__JSPromise__result(promise, rt) == value);
    promise = JSC__JSPromise__wrap(ctx, &value, throws_opaque);
    CHECK(JSC__JSPromise__status(promise) == 2 && JSC__JSPromise__result(promise, rt) == value);
    CHECK(!JS_HasException(ctx));
    CHECK(JSC__JSPromise__wrap(ctx, NULL, terminates) == LK_EMPTY);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));

    promise = JSC__JSPromise__create(ctx);
    JSC__AnyPromise__wrap(ctx, promise, &value, throws_opaque);
    CHECK(JSC__JSPromise__status(promise) == 2 && JSC__JSPromise__result(promise, rt) == value);
    promise = JSC__JSPromise__create(ctx);
    JSC__AnyPromise__wrap(ctx, promise, &value, returns_opaque);
    CHECK(JSC__JSPromise__status(promise) == 2);
    value = js("12");
    promise = JSC__JSPromise__create(ctx);
    JSC__AnyPromise__wrap(ctx, promise, &value, returns_opaque);
    CHECK(JSC__JSPromise__status(promise) == 1 && JSC__JSPromise__result(promise, rt) == value);
    promise = JSC__JSPromise__create(ctx);
    JSC__AnyPromise__wrap(ctx, promise, NULL, terminates);
    CHECK(JSC__JSPromise__status(promise) == 0);
    JS_FreeValue(ctx, JS_GetException(ctx));
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:RangeError: returned/undefined/null unhandled:RangeError: returned/undefined/null "
                "unhandled:RangeError: returned/undefined/null unhandled:RangeError: returned/undefined/null"));
}

static void a_failed_allocation_rejects(void)
{
    LkValue promise = JSC__JSPromise__create(ctx);
    LkValue thenable = js("({ then() {} })");
    JS_SetMemoryLimit(rt, 1);
    JSC__JSPromise__resolve(promise, ctx, thenable);
    JS_SetMemoryLimit(rt, -1);
    CHECK(JS_HasException(ctx) || JSC__JSPromise__status(promise) == 2);
    CHECK(!JS_IsJobPending(rt));
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JSC__JSPromise__setHandled(promise);
    lk_report_rejections(ctx);

    LkValue target = JSC__JSPromise__create(ctx);
    LkValue source = js("new Promise(() => {})");
    JS_SetMemoryLimit(rt, 1);
    JSC__JSPromise__pipeFrom(target, ctx, source);
    JS_SetMemoryLimit(rt, -1);
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JSC__JSPromise__resolve(target, ctx, js("'afterwards'"));
    CHECK(JSC__JSPromise__status(target) == 1);
}

static LkValue handler_context;
static uint32_t handler_argc;

static LkValue on_fulfilled(JSContext *realm, LkCallFrame *frame)
{
    handler_argc = frame->argc;
    handler_context = frame->argc > 1 ? frame->argv[1] : LK_EMPTY;
    CHECK(realm == ctx && frame->this_value == LK_UNDEFINED && lk_script_is_running(rt));
    LkValue arguments[] = { frame->argv[0] };
    call_global("(value => note(`fulfilled:${value}/${getContext()}`))", 1, arguments);
    return LK_UNDEFINED;
}

static LkValue on_rejected(JSContext *realm, LkCallFrame *frame)
{
    JS_Throw(realm, lk_dup(frame->argv[0]));
    return LK_EMPTY;
}

static LkValue on_rejected_with_termination(JSContext *realm, LkCallFrame *frame)
{
    return terminate(realm, frame);
}

static void calls_native_handlers(void)
{
    LkValue address = 0x7f00123456780ull + LK_DOUBLE_OFFSET;
    js("setContext('A')");
    JSC__JSValue___then(js("Promise.resolve('x')"), ctx, address, on_fulfilled, on_rejected);
    js("setContext(undefined)");
    drain();
    CHECK(noted("fulfilled:x/A"));
    CHECK(handler_argc == 2 && handler_context == address);
    JSC__JSValue___then(js("Promise.resolve('y')"), ctx, LK_UNDEFINED, on_fulfilled, on_rejected);
    drain();
    CHECK(noted("fulfilled:y/undefined"));
    CHECK(handler_argc == 1);
    js("setContext('B')");
    JSC__JSValue___then(js("Promise.reject('z')"), ctx, LK_NULL, on_fulfilled, on_rejected);
    drain();
    lk_report_rejections(ctx);
    CHECK(noted("uncaught:z/undefined"));
    JSC__JSValue___then(js("({ then() { note('never') } })"), ctx, LK_UNDEFINED, on_fulfilled, on_rejected);
    JSC__JSValue___then(js("5"), ctx, LK_UNDEFINED, on_fulfilled, on_rejected);
    drain();
    CHECK(noted(""));
    JSC__JSValue___then(js("Promise.reject('t')"), ctx, LK_UNDEFINED, on_fulfilled, on_rejected_with_termination);
    js("Promise.resolve().then(() => note('after termination'))");
    int before = taken_terminations;
    CHECK(drain() == 1);
    CHECK(taken_terminations == before + 1 && !JS_HasException(ctx));
    CHECK(noted(""));
    drain();
    CHECK(noted("after termination"));
}

static void a_handler_lives_as_long_as_its_promise(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue held = js("(() => { const made = {}; globalThis.weak = new WeakRef(made); return made })()");
    give("waiting", js("new Promise(() => {})"));
    int native;
    JSC__JSValue___then(js("waiting"), ctx, Bun__NativePromiseContext__create(ctx, &native, 6, held), on_fulfilled, on_rejected);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(holds("weak.deref() !== undefined"));
    CHECK(destroyed_count == 0);
    mark = lk_scope_open(runtime);
    js("waiting = undefined");
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
}

static void gives_back_the_native_part(void)
{
    CHECK(destroyed_count == 1 && destroyed_tag == 6);
    int native;
    LkValue held = js("globalThis.held = {}");
    LkValue cell = Bun__NativePromiseContext__create(ctx, &native, 7, held);
    CHECK(Bun__NativePromiseContext__takeHeld(cell) == held);
    CHECK(Bun__NativePromiseContext__takeHeld(cell) == LK_EMPTY);
    CHECK(Bun__NativePromiseContext__take(cell) == &native);
    CHECK(Bun__NativePromiseContext__take(cell) == NULL);
    CHECK(Bun__NativePromiseContext__takeHeld(Bun__NativePromiseContext__create(ctx, &native, 2, LK_EMPTY)) == LK_EMPTY);
    CHECK(Bun__NativePromiseContext__takeHeld(Bun__NativePromiseContext__create(ctx, &native, 3, LK_UNDEFINED)) == LK_UNDEFINED);
}

static void destroys_what_nobody_took(void)
{
    let_the_unheld_die();
    CHECK(destroyed_count == 3);
    CHECK(destroyed_native != NULL);
    CHECK(destroyed_tag == 2 || destroyed_tag == 3);
}

static void reports_rejections_after_the_drain(void)
{
    js("within('C', () => { globalThis.lost = Promise.reject('lost') });"
       "Promise.reject('caught').catch(() => note('caught'));"
       "globalThis.late = Promise.reject('late');"
       "Promise.resolve().then(() => late.catch(() => note('late caught')));");
    CHECK(noted(""));
    CHECK(Bun__hasJobsForCheckpoint(ctx));
    drain();
    CHECK(noted("caught late caught"));
    js("setContext('outer')");
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:lost/C/null"));
    CHECK(holds("getContext() === 'outer'"));
    js("setContext(undefined)");
    lk_report_rejections(ctx);
    CHECK(noted(""));
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
    js("lost.catch(() => note('at last'))");
    CHECK(noted("handled:lost"));
    js("lost.catch(() => {}); late.catch(() => {})");
    drain();
    CHECK(noted("at last"));
    js("(async () => { throw 'async' })(); Promise.resolve().then(() => { throw 'derived' }); new Promise((_, reject) => reject('constructed'))");
    drain();
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:async/undefined/null unhandled:constructed/undefined/null unhandled:derived/undefined/null"));
}

static void reading_a_derived_rejection_handles_it(void)
{
    js("globalThis.derived = Promise.resolve().then(() => { throw 'derived' });"
       "globalThis.direct = Promise.reject('direct');"
       "globalThis.other = Promise.resolve().then(() => { throw 'other' });");
    drain();
    CHECK(JSC__JSPromise__result(js("derived"), rt) != LK_EMPTY && JSC__JSPromise__result(js("direct"), rt) != LK_EMPTY);
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:direct/undefined/null unhandled:other/undefined/null"));
    js("derived.catch(() => {}); direct.catch(() => {}); other.catch(() => {})");
    drain();
    CHECK(noted("handled:direct"));
}

/// A job that hands an outcome on to a promise which somebody holds derives none. `then(f, null)` of a script does.
static void only_then_derives_a_promise(void)
{
    js("globalThis.derived = Promise.reject('derived').then(() => {}, null);"
       "globalThis.outer = (async () => Promise.reject('outer'))();"
       "globalThis.plain = Promise.reject('plain').then(() => {}); undefined");
    drain();
    CHECK(JSC__JSPromise__result(js("derived"), rt) != LK_EMPTY && JSC__JSPromise__result(js("outer"), rt) != LK_EMPTY && JSC__JSPromise__result(js("plain"), rt) != LK_EMPTY);
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:outer/undefined/null"));
    js("derived.catch(() => {}); outer.catch(() => {}); plain.catch(() => {})");
    drain();
    CHECK(noted("handled:outer"));
    js("delete globalThis.derived; delete globalThis.outer; delete globalThis.plain");
}

/// Where no function of the script runs, the outcome goes on in the context of whoever runs the jobs. The answers are those of the stock Bun.
static void an_outcome_that_is_passed_on_leaves_the_context(void)
{
    static const char *const ways[][2] = {
        { "Promise.resolve().then(() => { throw 1 })", "S" },
        { "(async () => { await bad().then(null, () => {}); throw 1 })()", "S" },
        { "(async () => { for await (const x of [bad()]); })()", "S" },
        { "bad().finally(() => {})", "S" },
        { "bad().then()", "undefined" },
        { "Promise.resolve().then(() => bad())", "undefined" },
        { "(async () => bad())()", "undefined" },
        { "new Promise(done => done(bad()))", "undefined" },
        { "bad().finally(() => Promise.resolve())", "undefined" },
        { "bad().finally(() => ({ then(done) { done() } }))", "undefined" },
        { "Promise.all([bad()])", "undefined" },
        { "Promise.race([bad()])", "undefined" },
        { "Promise.any([bad()]).catch(error => { throw error.errors[0] })", "S" },
    };
    js("globalThis.bad = () => { const promise = Promise.reject(1); promise.catch(() => {}); return promise }; undefined");
    for (size_t i = 0; i < countof(ways); i++) {
        char text[300];
        snprintf(text, sizeof(text), "within('S', () => { %s }); undefined", ways[i][0]);
        js(text);
        drain();
        lk_report_rejections(ctx);
        snprintf(text, sizeof(text), "unhandled:1/%s/null", ways[i][1]);
        CHECK(noted(text));
    }
    js("delete globalThis.bad");
}

/// The same ways where Bun leaves the context to the job: another constructor or `resolve()` than those of the engine, a `then()` that
/// somebody wrote to, a realm that holds its jobs back.
static void an_outcome_keeps_the_context(void)
{
    static const char *const ways[][3] = {
        { "", "Promise.all.call(Other, [bad()])", "" },
        { "", "Promise.race.call(Other, [bad()])", "" },
        { "Promise.resolve = Promise.resolve", "Promise.all([bad()])", "" },
        { "Promise.resolve = Promise.resolve", "Promise.race([bad()])", "" },
        { "Promise.prototype.then = Promise.prototype.then", "Promise.resolve().then(() => bad())", "" },
        { "Promise.prototype.then = Promise.prototype.then", "bad().finally(() => Promise.resolve())", "" },
        { "", "bad().then()", "held" },
        { "", "bad().finally(() => Promise.resolve())", "held" },
        { "", "Promise.all([bad()])", "held" },
        { "", "Promise.resolve().then(() => bad())", "held" },
    };
    js("globalThis.bad = () => { const promise = Promise.reject(1); promise.catch(() => {}); return promise };"
       "globalThis.Other = function (run) { return new Promise(run) }; Other.resolve = value => value; undefined");
    for (size_t i = 0; i < countof(ways); i++) {
        char text[300];
        js(ways[i][0]);
        if (*ways[i][2])
            js_hold_jobs(ctx);
        snprintf(text, sizeof(text), "within('S', () => { %s }); undefined", ways[i][1]);
        js(text);
        while (js_release_held_job(ctx))
            drain();
        ctx->holds_jobs = false;
        drain();
        lk_report_rejections(ctx);
        CHECK(noted("unhandled:1/S/null"));
        ctx->std_promise_then = ctx->std_promise_species = ctx->std_promise_resolve = true;
    }
    js("delete globalThis.bad; delete globalThis.Other");
}

/// Bun tells of no late handler for a promise that `then()` or `finally()` made, whatever has rejected it.
static void a_promise_of_then_is_derived(void)
{
    js("class Own extends Promise { static get [Symbol.species]() { return Promise } }"
       "globalThis.kept = { thrown: Promise.resolve().then(() => { throw 1 }), passed: Promise.reject(2).then(), returned: Promise.resolve().then(() => Promise.reject(3)),"
       "  finals: Promise.reject(4).finally(() => {}), late: Promise.resolve().finally(() => Promise.reject(5)),"
       "  followed: new Promise(done => done(Promise.reject(6))), all: Promise.all([Promise.reject(7)]), async: (async () => { throw 8 })(), species: Own.resolve().then(() => { throw 9 }) }");
    drain();
    js("globalThis.names = Object.keys(kept); undefined");
    static const bool is_derived[] = { true, true, true, true, true, false, false, false, false };
    for (size_t i = 0; i < countof(is_derived); i++) {
        char text[40];
        snprintf(text, sizeof(text), "kept[names[%d]]", (int)i);
        LkValue promise = js(text);
        CHECK(promise_data(promise)->promise_state == JS_PROMISE_REJECTED && !promise_data(promise)->is_handled);
        JSC__JSPromise__result(promise, rt);
        CHECK(promise_data(promise)->is_handled == is_derived[i]);
    }
    js("for (const name of names) kept[name].catch(() => {}); delete globalThis.kept; delete globalThis.names");
    drain();
    CHECK(noted(""));
}

static void reads_the_next_one(void)
{
    during_rejection = NULL;
    CHECK(JSC__JSPromise__result(js("next"), rt) != LK_EMPTY);
}

static void a_report_can_read_the_next_rejection(void)
{
    js("Promise.reject('now'); globalThis.next = Promise.resolve().then(() => { throw 'next' })");
    drain();
    during_rejection = reads_the_next_one;
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:now/undefined/null"));
}

static LkValue ignores(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static void another_realm_can_go_away(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    lk_queue_microtask(other, js("(() => note('kept its realm'))"), 0, NULL);
    lk_context_destroy(other);
    collect();
    drain();
    CHECK(noted("kept its realm"));

    LkValue promise = js("globalThis.shared = Promise.reject('shared')");
    lk_report_rejections(ctx);
    other = lk_context_create(rt, (void *)0x1234567890ull);
    JSC__JSValue___then(promise, other, LK_UNDEFINED, ignores, ignores);
    CHECK(handled_in == ctx);
    drain();
    lk_context_destroy(other);
    CHECK(noted("unhandled:shared/undefined/null handled:shared"));
}

static void a_realm_that_reported_can_be_let_go(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    CHECK(js("globalThis.late = Promise.reject('late'); 0") != LK_EMPTY);
    lk_report_rejections(other);
    int held = JS_REF_COUNT(other);
    lk_promise_forget_realm(ctx);
    CHECK(JS_REF_COUNT(other) == held);
    lk_promise_forget_realm(other);
    CHECK(JS_REF_COUNT(other) == held - 1);
    CHECK(js("late.catch(() => {}); 0") != LK_EMPTY);
    drain();
    lk_context_destroy(other);
    js("delete globalThis.late; taken()");
}

static void a_handled_promise_is_not_reported(void)
{
    LkValue promise = JSC__JSPromise__create(ctx);
    JSC__JSPromise__rejectAsHandled(promise, ctx, js("'quiet'"));
    CHECK(JSC__JSPromise__status(promise) == 2);
    promise = JSC__JSPromise__create(ctx);
    JSC__JSPromise__setHandled(promise);
    JSC__JSPromise__reject(promise, ctx, js("'marked before'"));
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
    promise = JSC__JSPromise__rejectedPromise(ctx, js("'marked after'"));
    CHECK(Bun__hasJobsForCheckpoint(ctx));
    JSC__JSPromise__setHandled(promise);
    lk_report_rejections(ctx);
    CHECK(noted(""));
}

static void rejects_again(void)
{
    during_rejection = NULL;
    js("Promise.reject('second')");
}

static void throws_a_value(void)
{
    during_rejection = NULL;
    JS_Throw(ctx, JS_NewString(ctx, "from the report"));
}

static void throws_a_termination(void)
{
    during_rejection = NULL;
    terminate(ctx, NULL);
}

static void a_report_can_reject_and_throw(void)
{
    during_rejection = rejects_again;
    js("Promise.reject('first')");
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:first/undefined/null unhandled:second/undefined/null"));
    during_rejection = throws_a_value;
    js("Promise.reject('1'); Promise.reject('2')");
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:1/undefined/null uncaught:from the report/undefined unhandled:2/undefined/null"));
    during_rejection = throws_a_termination;
    js("Promise.reject('3'); Promise.reject('4')");
    lk_report_rejections(ctx);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(noted("unhandled:3/undefined/null"));
}

static void holds_rejections_back(void)
{
    js("globalThis.a = Promise.reject('a'); globalThis.b = Promise.reject('b')");
    size_t outer = lk_hold_rejections(rt);
    js("Promise.reject('c')");
    size_t inner = lk_hold_rejections(rt);
    CHECK(outer == 0 && inner == 2);
    js("Promise.reject('d')");
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:d/undefined/null"));
    lk_release_rejections(rt, inner);
    js("Promise.reject('e'); a.catch(() => {})");
    lk_release_rejections(rt, outer);
    lk_report_rejections(ctx);
    drain();
    CHECK(noted("unhandled:b/undefined/null unhandled:c/undefined/null unhandled:e/undefined/null"));
}

static void many_rejections(void)
{
    js("globalThis.kept = []; for (let i = 0; i < 300; i++) { const p = Promise.reject(i); if (i % 100) kept.push(p) }"
       "for (const p of kept) p.catch(() => {}); Promise.reject('newest');"
       "for (let i = 0; i < 300; i++) Promise.reject(i).catch(() => {});");
    drain();
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:0/undefined/null unhandled:100/undefined/null unhandled:200/undefined/null unhandled:newest/undefined/null"));
    js("kept = undefined");
}

static void handled_rejections_do_not_wait_after_a_burst(void)
{
    js("for (let i = 0; i < 1000; i++) Promise.reject(i)");
    lk_report_rejections(ctx);
    js("taken()");
    js("globalThis.before = Promise.reject(0)");
    size_t most = 0;
    for (int i = 0; i < 2000; i++) {
        js("globalThis.after = Promise.reject(1); before.catch(() => {}); before = after");
        if (promise_state(rt)->rejected.length > most)
            most = promise_state(rt)->rejected.length;
    }
    CHECK(most <= PROMISE_REJECTIONS_BEFORE_A_SWEEP);
    js("before.catch(() => {}); before = after = undefined");
    drain();
    lk_report_rejections(ctx);
    CHECK(noted(""));
}

static void a_reported_promise_can_die(void)
{
    size_t mark = lk_scope_open(runtime);
    js("(() => { const made = Promise.reject('dies'); globalThis.weak = new WeakRef(made) })()");
    lk_scope_close(runtime, mark);
    mark = lk_scope_open(runtime);
    lk_report_rejections(ctx);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(holds("weak.deref() === undefined"));
    CHECK(noted("unhandled:dies/undefined/null"));
}

static void jobs_that_throw_do_not_stop_the_drain(void)
{
    js("within('A', () => queueMicrotask(() => { throw new Error('first') }));"
       "queueMicrotask((...rest) => note(rest.join('+')), 1, 2);"
       "queueMicrotask(5); queueMicrotask(undefined);"
       "queueMicrotask((...rest) => note(rest.join('')), 1, 2, 3, 4, 5, 6, 7, 8, 9);"
       "within('D', () => queueMicrotask(() => note(getContext())));");
    CHECK(drain() == 0);
    CHECK(noted("uncaught:first/undefined 1+2 123456789 D"));
    JSC__JSGlobalObject__queueMicrotaskJob(ctx, js("(...rest) => note(`${rest.length}:${rest}`)"), LK_EMPTY, js("3"));
    CHECK(Bun__hasJobsForCheckpoint(ctx));
    drain();
    CHECK(noted("2:,3"));
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
}

static void ticks_run_in_node_order(void)
{
    js("startTicks();"
       "within('B', () => nextTick(() => { throw new Error('tick') }));"
       "within('A', () => queueMicrotask(() => { throw new Error('mt') }));"
       "queueMicrotask(() => note('mt2')); nextTick(() => note(`tick2/${getContext()}`));"
       "Promise.resolve().then(() => { note('p1'); nextTick(() => note('tick from p1')) }).then(() => note('p2'));");
    CHECK(Bun__hasJobsForCheckpoint(ctx));
    CHECK(drain() == 0);
    CHECK(noted("uncaught:tick/B tick2/undefined uncaught:mt/undefined mt2 p1 p2 tick from p1"));
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
    js("Promise.resolve().then(() => { note('p1'); nextTick(() => note('tick')) }); Promise.resolve().then(() => note('p2'))");
    drain();
    CHECK(noted("p1 p2 tick"));
    js("setContext('Z'); Promise.resolve().then(() => note(`p ${getContext()}`)); nextTick(() => note(`tick ${getContext()}`))");
    drain();
    CHECK(noted("tick Z p Z"));
    CHECK(holds("getContext() === undefined"));
    CHECK(lk_next_tick_queue(ctx) == js("tickQueue()"));
}

static void ticks_of_a_new_queue_run_after_the_job(void)
{
    JSContext *main = ctx;
    ctx = lk_context_create(rt, (void *)0x1234567890ull);
    set_up();
    js("Promise.resolve().then(() => { startTicks(); note('p1'); nextTick(() => note('tick')) }); Promise.resolve().then(() => note('p2'))");
    CHECK(drain() == 0);
    CHECK(noted("p1 tick p2"));
    js("Promise.resolve().then(() => { note('p1'); nextTick(() => note('tick')) }); Promise.resolve().then(() => note('p2'))");
    CHECK(drain() == 0);
    CHECK(noted("p1 p2 tick"));
    lk_context_destroy(ctx);
    ctx = main;
}

/// A drain with nothing to run leaves a rejection to its report, and finds what came between two drains.
static void a_drain_without_jobs_forgets_nothing(void)
{
    CHECK(drain() == 0 && noted(""));
    js("globalThis.left = Promise.reject('left')");
    CHECK(!JS_IsJobPending(rt) && Bun__hasJobsForCheckpoint(ctx));
    CHECK(drain() == 0 && drain() == 0 && noted("") && Bun__hasJobsForCheckpoint(ctx));
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:left/undefined/null") && !Bun__hasJobsForCheckpoint(ctx));
    js("left.catch(() => {}); globalThis.registry = new FinalizationRegistry(name => note('gone ' + name)); globalThis.object = {}; registry.register(object, 'object'); undefined");
    CHECK(drain() == 0 && noted("handled:left"));
    js("delete globalThis.object");
    let_the_unheld_die();
    CHECK(drain() == 0 && noted("gone object"));
    js("setContext('outer')");
    CHECK(drain() == 0 && holds("getContext() === undefined"));
    js("nextTick(() => note('tick'))");
    CHECK(drain() == 0 && noted("tick"));
    js("delete globalThis.left; delete globalThis.registry");
}

/// A context begins to hold its jobs while its functions wait already.
static void a_context_that_holds_its_jobs_gets_them(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue global = JS_GetGlobalObject(other);
    give("other", lk_peek(global));
    JS_FreeValue(other, global);
    static const char late[] = "var ran = [], noting = what => () => { ran.push(what) }, waits = promise => (async () => { await promise; ran.push('await') })()";
    JS_FreeValue(other, JS_Eval(other, late, strlen(late), "late", JS_EVAL_TYPE_GLOBAL));
    js("globalThis.settling = Promise.withResolvers(); const { promise } = settling;"
       "promise.then(other.noting('arrow')); promise.then(() => note('here')); promise.then(other.noting('bound').bind(1)); promise.then(new Proxy(other.noting('proxy'), {})); other.waits(promise); undefined");
    js_hold_jobs(other);
    js("settling.resolve(); undefined");
    drain();
    CHECK(noted("here") && holds("other.ran.join() === ''"));
    while (js_release_held_job(other))
        drain();
    CHECK(holds("other.ran.join() === 'arrow,bound,proxy,await'"));
    js("delete globalThis.other; delete globalThis.settling");
    lk_context_destroy(other);
}

static void a_stop_in_the_middle_of_a_job_keeps_the_others(void)
{
    js("Promise.resolve().then(() => { checkpoint(); terminate() }).then(() => note('never')); Promise.resolve().then(() => note('later')); queueMicrotask(() => note('last'))");
    CHECK(drain() == 1);
    CHECK(noted("later last"));
    js("Promise.resolve().then(() => terminate()).then(() => note('never')); Promise.resolve().then(() => note('later')); undefined");
    CHECK(drain() == 1 && noted("") && drain() == 0 && noted("later"));
    CHECK(promise_state(rt)->running_jobs == 0 && !rt->current_stack_frame && runtime->depth == 1);
    js("globalThis.derived = Promise.resolve().then(() => { checkpoint(); throw 'derived' }); undefined");
    drain();
    CHECK(JSC__JSPromise__result(js("derived"), rt) != LK_EMPTY);
    lk_report_rejections(ctx);
    CHECK(noted(""));
    js("derived.catch(() => {}); delete globalThis.derived");
    drain();
}

static void a_checkpoint_waits_for_an_exception(void)
{
    js("queueMicrotask(() => note('ran'))");
    JS_ThrowTypeError(ctx, "on its way");
    CHECK(drain() == 2);
    CHECK(threw("TypeError"));
    CHECK(noted(""));
    CHECK(drain() == 0);
    CHECK(noted("ran"));
}

static void a_checkpoint_under_script_keeps_the_context(void)
{
    CHECK(holds("within('S', () => { queueMicrotask(() => note(getContext())); return checkpoint() === 0 && getContext() === 'S' })"));
    CHECK(noted("S"));
    js("within('J', () => queueMicrotask(() => { checkpoint(); note(getContext()) }))");
    drain();
    CHECK(noted("J"));
}

static void a_checkpoint_forgets_the_context_of_the_last_file(void)
{
    int before = forgotten_files;
    js("nextTick(() => { checkpoint(); note('tick') }); queueMicrotask(() => { checkpoint(); note('job') })");
    CHECK(forgotten_files == before);
    drain();
    CHECK(forgotten_files == before + 1 && ticks_waited);
    CHECK(noted("job tick"));
    CHECK(holds("checkpoint() === 0") && forgotten_files == before + 1);
    lk_drop_async_context_at_event_loop(ctx);
    CHECK(forgotten_files == before + 1);
}

static void a_stopped_vm_runs_nothing(void)
{
    js("queueMicrotask(() => note('ran'))");
    stopped = true;
    CHECK(drain() == 1);
    CHECK(lk_call_with_async_context(ctx, js("(() => 5)"), LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    stopped = false;
    CHECK(noted(""));
    drain();
    CHECK(noted("ran"));
    js("queueMicrotask(() => note('dropped'))");
    forbidden = true;
    CHECK(drain() == 1);
    CHECK(lk_run_jobs(rt));
    forbidden = false;
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
    int before = taken_terminations;
    js("queueMicrotask(() => note('waits'))");
    terminate(ctx, NULL);
    CHECK(!lk_run_jobs(rt) && JS_IsJobPending(rt));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(lk_run_jobs(rt));
    CHECK(noted("waits"));
    js("queueMicrotask(() => terminate()); queueMicrotask(() => note('next'))");
    CHECK(drain() == 1);
    CHECK(noted(""));
    drain();
    CHECK(noted("next"));
    js("nextTick(() => terminate())");
    CHECK(drain() == 1);
    CHECK(taken_terminations == before + 2);
    js("nextTick(() => note('tick')); queueMicrotask(() => note('job'))");
    lk_discard_jobs(ctx);
    CHECK(!Bun__hasJobsForCheckpoint(ctx));
    CHECK(drain() == 0);
    CHECK(noted(""));
}

static void frames_carry_the_context(void)
{
    LkValue callback = js("'use strict'; globalThis.callback = function (...rest) { note(`${this}/${getContext()}/${rest}`); return 9 }");
    CHECK(AsyncContextFrame__withAsyncContextIfNeeded(ctx, callback) == callback);
    CHECK(!Bun__JSValue__isAsyncContextFrame(callback) && !Bun__JSValue__isAsyncContextFrame(LK_TRUE));
    CHECK(AsyncContextFrame__callbackOf(callback) == callback && AsyncContextFrame__callbackOf(LK_NULL) == LK_NULL);
    LkValue empty = AsyncContextFrame__withAsyncContext(ctx, callback);
    CHECK(Bun__JSValue__isAsyncContextFrame(empty));
    js("setContext('kept')");
    LkValue frame = AsyncContextFrame__withAsyncContextIfNeeded(ctx, callback);
    CHECK(Bun__JSValue__isAsyncContextFrame(frame));
    CHECK(AsyncContextFrame__callbackOf(frame) == callback);
    CHECK(AsyncContextFrame__withAsyncContextIfNeeded(ctx, frame) == frame);
    CHECK(!AsyncContextFrame__isOfStoppedGraph(ctx, frame));
    CHECK(AsyncContextFrame__withGraphContextIfNeeded(ctx, callback) == callback);
    LkValue arguments[] = { js("1"), js("'two'") };
    CHECK(lk_call_with_async_context(ctx, empty, js("'me'"), 2, arguments) == js("9"));
    js("setContext('now')");
    CHECK(lk_call_with_async_context(ctx, frame, js("'me'"), 2, arguments) == js("9"));
    CHECK(lk_call_with_async_context(ctx, callback, js("'me'"), 0, NULL) == js("9"));
    CHECK(noted("me/undefined/1,two me/kept/1,two me/now/"));
    lk_queue_microtask(ctx, frame, 1, arguments);
    drain();
    CHECK(noted("undefined/kept/1"));
    js("setContext('now')");
    LkValue thrower = AsyncContextFrame__withAsyncContext(ctx, js("(() => { setContext('left'); throw new TypeError })"));
    CHECK(lk_call_with_async_context(ctx, thrower, LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("getContext() === 'now'"));
    CHECK(lk_call_with_async_context(ctx, LK_NULL, LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    lk_drop_async_context_at_event_loop(ctx);
    CHECK(holds("getContext() === undefined"));
}

static LkValue nothing_entered(JSContext *asked)
{
    return LK_UNDEFINED;
}

/// Each thing that a drain asks for, alone. promise_has_nothing() has to see every one of them, and the drain does what it did before.
static void a_drain_sees_each_thing_that_waits(void)
{
    js("startTicks()");
    drain();
    CHECK(promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && noted(""));

    js("queueMicrotask(() => note('job'))");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && noted("job") && promise_has_nothing(ctx));
    js("nextTick(() => note('tick'))");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && noted("tick") && promise_has_nothing(ctx));
    js("queueMicrotask(() => nextTick(() => note('tick of a job'))); Promise.resolve().then(() => note('then'))");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && noted("then tick of a job") && promise_has_nothing(ctx));
    js("nextTick(() => queueMicrotask(() => note('job of a tick')))");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && noted("job of a tick") && promise_has_nothing(ctx));

    js("globalThis.Ring = class { f = () => this }; for (let i = 0; i < 40; i++) new Ring; delete globalThis.Ring");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && rt->self_held_count == 0 && promise_has_nothing(ctx));

    js("throw 1");
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_EXCEPTION_PENDING);
    JS_FreeValue(ctx, JS_GetException(ctx));
    int before = taken_terminations;
    terminate(ctx, NULL);
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_STOPPED && taken_terminations == before + 1 && promise_has_nothing(ctx));

    stopped = true;
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_STOPPED);
    stopped = false;
    forbidden = true;
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_STOPPED);
    forbidden = false;
    CHECK(promise_has_nothing(ctx));

    JS_SetAsyncContext(rt, lk_dup(js("'left'")));
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && holds("getContext() === undefined") && promise_has_nothing(ctx));

    int forgotten = forgotten_files;
    runtime->has_file_context = true;
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && forgotten_files == forgotten + 1 && !promise_has_nothing(ctx));
    runtime->has_file_context = false;

    static const LkModuleGraphHooks hooks = { .context_at_event_loop = nothing_entered };
    lk_promise_set_module_graph_hooks(rt, &hooks);
    CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED);
    lk_promise_set_module_graph_hooks(rt, NULL);

    js("globalThis.cleaned = 0; globalThis.registry = new FinalizationRegistry(() => { if (++cleaned < 3) registry.register({}, 0) }); registry.register({}, 0); 0");
    for (int i = 1; i <= 3; i++) {
        let_the_unheld_die();
        CHECK(!promise_has_nothing(ctx) && drain() == PROMISE_DRAINED);
        give("expected", lk_peek(JS_NewInt32(ctx, i)));
        CHECK(holds("cleaned === expected"));
    }
    CHECK(promise_has_nothing(ctx));
    js("delete globalThis.cleaned; delete globalThis.registry; delete globalThis.expected");

    LkInstance *dead = runtime->dead, ended = { 0 };
    runtime->dead = &ended;
    CHECK(!promise_has_nothing(ctx));
    runtime->dead = dead;

    js("globalThis.rejected = Promise.reject('kept')");
    CHECK(promise_has_nothing(ctx) && drain() == PROMISE_DRAINED && Bun__hasJobsForCheckpoint(ctx) && noted(""));
    js("rejected.catch(() => {})");
    drain();
    lk_report_rejections(ctx);
    CHECK(noted("") && promise_has_nothing(ctx));

    CHECK(holds("checkpoint() === 0"));
    js("(() => { queueMicrotask(() => note('under a script')); note(checkpoint()) })()");
    CHECK(noted("under a script 0") && promise_has_nothing(ctx));
    js("delete globalThis.rejected");
}

static LkValue call_again(JSContext *realm, LkCallFrame *frame)
{
    return lk_call_with_async_context(realm, frame->argv[0], LK_UNDEFINED, frame->argc - 1, frame->argv + 1);
}

static int stop_after;

static int stop_when_asked(JSContext *asked, void *opaque)
{
    return stop_after > 0 && --stop_after == 0;
}

/// A plain function is called without a look for a frame. What asks for the stack, for a stop and for the number of calls is still asked.
static void a_drain_lets_go_of_what_only_holds_itself(void)
{
    static const char make[] =
        "globalThis.Ring = globalThis.Ring ?? class { f = () => this; n = 1 };"
        "globalThis.rings = (() => { const made = []; for (let i = 0; i < 40; i++) made.push(new WeakRef(new Ring)); return made })();"
        "globalThis.one = new Ring; true";
    static const char gone[] = "rings.every(w => w.deref() === undefined) && one.f() === one && one.n === 1";
    drain();
    CHECK(holds(make));
    let_the_unheld_die();
    CHECK(drain() == 0 && holds(gone));
    CHECK(holds(make));
    js("queueMicrotask(() => note('ran'))");
    let_the_unheld_die();
    CHECK(drain() == 0 && noted("ran") && holds(gone));
    CHECK(holds(make));
    CHECK(holds("checkpoint(); one.f() === one"));
    js("delete globalThis.Ring; delete globalThis.rings; delete globalThis.one");
}

static void a_plain_function_is_called_at_once(void)
{
    LkValue arguments[] = { js("1"), js("2"), js("3"), js("4"), js("5"), js("6") };
    LkValue adds = js("globalThis.adds = function (...all) { return all.length * 1000 + all.reduce((a, b) => a + b, 0) }");
    for (uint32_t count = 0; count <= countof(arguments); count++)
        CHECK(lk_call_with_async_context(ctx, adds, LK_UNDEFINED, count, arguments) == lk_peek(JS_NewInt32(ctx, count * 1000 + count * (count + 1) / 2)));
    js("setContext('here')");
    give("seen", lk_call_with_async_context(ctx, js("(() => getContext())"), LK_UNDEFINED, 0, NULL));
    CHECK(holds("seen === 'here'"));
    LkValue leaves = js("(() => { setContext('left') })");
    CHECK(lk_call_with_async_context(ctx, leaves, LK_UNDEFINED, 0, NULL) == LK_UNDEFINED && holds("getContext() === 'left'"));
    js("setContext(undefined)");

    CHECK(lk_call_with_async_context(ctx, js("(() => { throw new TypeError })"), LK_UNDEFINED, 0, NULL) == LK_EMPTY && threw("TypeError"));
    CHECK(lk_call_with_async_context(ctx, js("(() => terminate())"), LK_UNDEFINED, 0, NULL) == LK_EMPTY && JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));

    give_function("callAgain", call_again);
    CHECK(js("(() => { let depth = 0; const down = () => { depth++; callAgain(down) }; try { down() } catch (e) { return e instanceof RangeError && depth > 4 } })()") == LK_TRUE);
    CHECK(holds("callAgain((a, b, c, d) => [a, b, c, d].join(), 1, 2, 3, 4) === '1,2,3,4'"));

    JS_SetInterruptHandler(rt, stop_when_asked, NULL);
    stop_after = 1;
    LkValue idle = js("(() => 1)"), last = LK_TRUE;
    int calls = 0;
    while (last != LK_EMPTY && calls < 1000000) {
        size_t mark = lk_scope_open(runtime);
        last = lk_call_with_async_context(ctx, idle, LK_UNDEFINED, 0, NULL);
        lk_scope_close(runtime, mark);
        calls++;
    }
    CHECK(last == LK_EMPTY && calls > 1 && JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JS_SetInterruptHandler(rt, NULL, NULL);
    JS_FreeValue(ctx, JS_GetException(ctx));

    JSFunctionBytecode *code = JS_VALUE_GET_OBJ(lk_decode(js("globalThis.fresh = () => 2")))->u.func.function_bytecode;
    CHECK(!code->t2);
    for (int i = 0; i < 3; i++)
        CHECK(lk_call_with_async_context(ctx, js("fresh"), LK_UNDEFINED, 0, NULL) == lk_peek(JS_NewInt32(ctx, 2)));
    CHECK(!T2_IS_BUILT || code->t2 || code->t2_calls == 3);
    js("delete globalThis.fresh; delete globalThis.adds; delete globalThis.seen; delete globalThis.callAgain");
}

static void an_unwrapped_callback_is_owned(void)
{
    LkValue returned[2];
    for (int i = 0; i < 2; i++) {
        size_t mark = lk_scope_open(runtime);
        js("globalThis.slot = () => 5");
        lk_scope_close(runtime, mark);
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue slot = JS_GetPropertyStr(ctx, global, "slot");
        returned[i] = i ? AsyncContextFrame__callbackOf(lk_peek(slot)) : AsyncContextFrame__withAsyncContextIfNeeded(ctx, lk_peek(slot));
        JS_FreeValue(ctx, slot);
        JS_SetPropertyStr(ctx, global, "slot", JS_UNDEFINED);
        JS_FreeValue(ctx, global);
        CHECK(lk_call(ctx, returned[i], LK_UNDEFINED, 0, NULL) == js("5"));
    }
}

static void enters_and_leaves(void)
{
    CHECK(Bun__AsyncContext__currentStores(ctx) == LK_UNDEFINED);
    LkValue store = js("({ name: 'store' })");
    LkValue previous = Bun__AsyncContext__enter(ctx, store);
    CHECK(previous == LK_UNDEFINED && Bun__AsyncContext__currentStores(ctx) == store);
    CHECK(Bun__AsyncContext__enter(ctx, store) == store);
    Bun__AsyncContext__leave(ctx, previous);
    CHECK(Bun__AsyncContext__currentStores(ctx) == LK_UNDEFINED);
}

static void await_keeps_the_context(void)
{
    js("globalThis.open = undefined; const gate = new Promise(resolve => { open = resolve });"
       "within('b', async () => { await null; note(getContext()); await gate; note(getContext());"
       "  await { then(resolve) { note(`then ${getContext()}`); resolve() } }; note(getContext());"
       "  await Promise.all([Promise.resolve(), null]); note(getContext());"
       "  for await (const item of (async function* () { yield getContext() })()) note(item); });"
       "gate.then(() => note(`outside ${getContext()}`)); within('c', () => gate.finally(() => note(`finally ${getContext()}`)));");
    drain();
    CHECK(noted("b"));
    js("within('resolver', () => open())");
    collect();
    drain();
    CHECK(noted("outside undefined finally c b then b b b b"));
}

static LkValue graph;
static bool graph_is_stopped;
static int entered_contexts;

static LkValue graph_frame(JSContext *realm)
{
    return graph;
}

static LkValue graph_rejecting(JSContext *realm)
{
    return js("'owner'");
}

static LkValue graph_removed(JSContext *realm, LkValue async_context)
{
    return js("'stores'");
}

static LkValue graph_at_event_loop(JSContext *realm)
{
    return js("'loop'");
}

static bool graph_stopped(JSContext *realm, LkValue async_context)
{
    return graph_is_stopped;
}

static void graph_entered(JSContext *realm, LkValue async_context)
{
    entered_contexts++;
}

static bool graph_takes_exception(JSContext *realm, LkValue error)
{
    return error == LK_TRUE;
}

static bool graph_takes_rejection(JSContext *realm, LkValue reason, LkValue owner)
{
    return reason == LK_TRUE && owner == LK_FALSE;
}

static void no_error_belongs_to_a_graph_that_nobody_made(void)
{
    CHECK(!Bun__ModuleGraph__handleUncaughtException(ctx, LK_TRUE));
    CHECK(!Bun__ModuleGraph__handleUnhandledRejection(ctx, LK_TRUE, LK_FALSE));
    CHECK(Bun__ModuleGraph__rejecting(ctx) == LK_NULL);
    js("setContext('kept')");
    CHECK(Bun__ModuleGraph__leaveEnteredContexts(ctx) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(holds("getContext() === 'kept'"));
    js("setContext(undefined)");
}

static LkValue graph_of_context(JSContext *realm, LkValue async_context, LkValue *entered_with)
{
    give("candidate", async_context);
    return holds("candidate === 'of a graph'") ? async_context : LK_EMPTY;
}

static void asks_the_module_graph(void)
{
    static const LkModuleGraphHooks hooks = {
        .current_frame = graph_frame,
        .rejecting = graph_rejecting,
        .without_graphs = graph_removed,
        .context_at_event_loop = graph_at_event_loop,
        .is_stopped = graph_stopped,
        .entered = graph_entered,
        .handle_uncaught_exception = graph_takes_exception,
        .handle_unhandled_rejection = graph_takes_rejection,
        .of_context = graph_of_context,
    };
    lk_promise_set_module_graph_hooks(rt, &hooks);
    CHECK(Bun__ModuleGraph__handleUncaughtException(ctx, LK_TRUE) && !Bun__ModuleGraph__handleUncaughtException(ctx, LK_NULL));
    CHECK(Bun__ModuleGraph__handleUnhandledRejection(ctx, LK_TRUE, LK_FALSE) && !Bun__ModuleGraph__handleUnhandledRejection(ctx, LK_TRUE, LK_NULL));
    give("owner", Bun__ModuleGraph__rejecting(ctx));
    CHECK(holds("owner === 'owner'"));
    js("setContext('inside')");
    give("entered", Bun__ModuleGraph__leaveEnteredContexts(ctx));
    CHECK(holds("entered === 'loop' && getContext() === undefined") && entered_contexts == 1);
    entered_contexts = 0;
    LkValue callback = js("(() => { note(getContext()); return 1 })");
    CHECK(AsyncContextFrame__withGraphContextIfNeeded(ctx, callback) == callback);
    graph = js("'graph'");
    LkValue frame = AsyncContextFrame__withGraphContextIfNeeded(ctx, callback);
    CHECK(Bun__JSValue__isAsyncContextFrame(frame));
    CHECK(AsyncContextFrame__withGraphContextIfNeeded(ctx, frame) == frame);
    lk_call_with_async_context(ctx, frame, LK_UNDEFINED, 0, NULL);
    CHECK(noted("graph"));
    graph_is_stopped = true;
    CHECK(AsyncContextFrame__isOfStoppedGraph(ctx, frame) && !AsyncContextFrame__isOfStoppedGraph(ctx, callback));
    CHECK(lk_call_with_async_context(ctx, frame, LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    lk_queue_microtask(ctx, frame, 0, NULL);
    CHECK(!JS_IsJobPending(rt));
    graph_is_stopped = false;
    CHECK(Bun__AsyncContext__currentStores(ctx) == LK_UNDEFINED);
    Bun__AsyncContext__leave(ctx, js("'inside'"));
    CHECK(entered_contexts == 1);
    give("stores", Bun__AsyncContext__currentStores(ctx));
    CHECK(holds("stores === 'stores'"));
    js("Promise.reject('mine')");
    lk_report_rejections(ctx);
    CHECK(noted("unhandled:mine/stores/owner"));
    lk_drop_async_context_at_event_loop(ctx);
    CHECK(holds("getContext() === 'loop'"));
    js("globalThis.kept = onUncaught; onUncaught = () => note('uncaught in ' + getContext()); setContext('of a graph')");
    lk_queue_microtask(ctx, js("(() => { throw 1 })"), 0, NULL);
    js("setContext('another')");
    lk_queue_microtask(ctx, js("(() => { throw 2 })"), 0, NULL);
    js("setContext(undefined)");
    lk_run_jobs(rt);
    CHECK(noted("uncaught in of a graph uncaught in undefined"));
    js("onUncaught = kept");
    graph = LK_EMPTY;
    lk_promise_set_module_graph_hooks(rt, NULL);
}

static int tasks_run;
static int tasks_destroyed;

static void run_task(JSContext *realm, void *data)
{
    CHECK(realm == ctx && data == &tasks_run);
    tasks_run++;
}

static void destroy_task(void *data)
{
    tasks_destroyed++;
}

static void runs_and_deletes_tasks(void)
{
    Bun__performTask(ctx, lk_event_loop_task_create(run_task, destroy_task, &tasks_run));
    CHECK(tasks_run == 1 && tasks_destroyed == 1);
    Bun__deleteEventLoopTask(lk_event_loop_task_create(run_task, destroy_task, &tasks_run));
    CHECK(tasks_run == 1 && tasks_destroyed == 2);
    Bun__deleteEventLoopTask(lk_event_loop_task_create(run_task, NULL, NULL));
}

/// The job of an `await` is part of the function that waits, and the list has the last reference to that.
static void waiting_functions_can_be_dropped(void)
{
    js("globalThis.kept = Promise.withResolvers(); globalThis.wait = async promise => { const big = {}; big.itself = big; note('begin'); await promise; note('never') };"
       "wait(1); wait(kept.promise); wait(kept.promise); wait(new Promise(() => {})); (() => { const p = Promise.withResolvers(); wait(p.promise); p.promise.then(() => note('never')) })(); undefined");
    CHECK(noted("begin begin begin begin begin") && JS_IsJobPending(rt));
    lk_discard_jobs(ctx);
    CHECK(!JS_IsJobPending(rt));
    JS_RunGC(rt);
    js("kept.resolve(); undefined");
    CHECK(JS_IsJobPending(rt));
    lk_discard_jobs(ctx);
    CHECK(!JS_IsJobPending(rt) && js_promise_first(js_promise_of(lk_decode(js("kept.promise")))) == NULL);
    js("globalThis.once = Promise.withResolvers(); (async () => { note(await once.promise); await 1; checkpoint(); note('after'); await once.promise; checkpoint(); note('end') })(); once.resolve('first'); undefined");
    CHECK(drain() == 0 && noted("first after end"));
    js("globalThis.stops = async promise => { await promise; terminate() }; stops(1); wait(1); undefined");
    CHECK(drain() == 1 && noted("begin") && drain() == 0 && noted("never"));
    js("stops(Promise.resolve()); stops(once.promise); (async () => { try { await 1; terminate() } finally { note('never') } })(); undefined");
    for (int i = 0; i < 3; i++)
        CHECK(drain() == 1);
    CHECK(drain() == 0 && noted("") && !JS_IsJobPending(rt));
    js("delete globalThis.kept; delete globalThis.once; delete globalThis.stops; delete globalThis.wait");
}

static void what_is_left_at_exit_is_let_go(void)
{
    js("globalThis.waits = async promise => { const own = {}; own.itself = own; await promise; note('never') }; globalThis.lasting = new Promise(() => {});"
       "waits(1); waits(lasting); waits(new Promise(() => {})); waits(Promise.reject(1)); waits(Promise.resolve(waits)); waits((async () => { await waits(lasting) })()); undefined");
    js("setContext({ left: true }); Promise.reject({ held: true })");
    lk_hold_rejections(rt);
    js("Promise.reject({ waiting: true }); queueMicrotask(() => {}); nextTick(() => {});"
       "globalThis.cycle = new Promise(() => {}); cycle.itself = cycle;");
    int native;
    JSC__JSValue___then(js("cycle"), ctx, Bun__NativePromiseContext__create(ctx, &native, 1, js("cycle")), on_fulfilled, on_rejected);
    AsyncContextFrame__withAsyncContext(ctx, js("(() => {})"));
    CHECK(retained_handles == 1);
}

static void a_retired_realm_runs_no_jobs(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue global = JS_GetGlobalObject(other);
    give("other", lk_peek(global));
    JS_FreeValue(other, global);
    static const char late[] = "var ran = [], settle, promise = new Promise(resolve => settle = resolve), noting = what => () => { ran.push(what) };"
                               "promise.then(noting('arrow')); promise.then(noting('bound').bind(1)); promise.then(noting('early'));"
                               "(async () => { await promise; ran.push('await') })(); Promise.resolve().then(noting('queued'))";
    JS_FreeValue(other, JS_Eval(other, late, strlen(late), "late", JS_EVAL_TYPE_GLOBAL));
    lk_context_retire(other);
    js("var here = 0; Promise.resolve().then(() => here++); other.settle(); Promise.resolve().then(() => here++)");
    lk_queue_microtask(ctx, js("other.noting('microtask')"), 0, NULL);
    js("Promise.resolve({ then: other.noting('thenable') }); other.promise.then(() => here++)");
    CHECK(lk_run_jobs(rt));
    CHECK(holds("here === 3"));
    CHECK(holds("other.ran.join() === ''"));
    lk_context(other)->is_retired = false;
    js("Promise.resolve().then(other.noting('again')); 0");
    CHECK(lk_run_jobs(rt));
    CHECK(holds("other.ran.join() === 'again'"));
    js("delete globalThis.other");
    lk_context_destroy(other);
}

static void a_cleanup_that_registers_again_waits(void)
{
    CHECK(js("var calls = 0, again = true, registry = new FinalizationRegistry(() => {"
             "  calls++; if (again) registry.register({}, 0) });"
             "registry.register({}, 0); registry.register({}, 0); 0") != LK_EMPTY);
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("calls === 2"));
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("calls === 4"));
    lk_discard_jobs(ctx);
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("calls === 4"));
    CHECK(js("var seen = 0, later = new FinalizationRegistry(async () => { seen++; await 0; if (seen < 50) later.register({}, 0) });"
             "later.register({}, 0); 0") != LK_EMPTY);
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("seen === 1"));
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("seen === 2"));
    CHECK(js("registry.register({}, 0); 0") != LK_EMPTY);
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("calls === 5 && seen === 3"));
    lk_promise_drop_later_cleanups(ctx);
    let_the_unheld_die();
    CHECK(lk_run_jobs(rt));
    CHECK(holds("calls === 5 && seen === 3"));
}

RUN_TESTS({ "set up", set_up },
    { "creates settled promises", creates_settled_promises },
    { "settles once", settles_once },
    { "resolves like the language", resolves_like_the_language },
    { "pipes", pipes },
    { "wraps a native call", wraps_a_native_call },
    { "a failed allocation rejects", a_failed_allocation_rejects },
    { "calls native handlers", calls_native_handlers },
    { "a handler lives as long as its promise", a_handler_lives_as_long_as_its_promise },
    { "gives back the native part", gives_back_the_native_part },
    { "destroys what nobody took", destroys_what_nobody_took },
    { "reports rejections after the drain", reports_rejections_after_the_drain },
    { "reading a derived rejection handles it", reading_a_derived_rejection_handles_it },
    { "only then() derives a promise", only_then_derives_a_promise },
    { "an outcome that is passed on leaves the context", an_outcome_that_is_passed_on_leaves_the_context },
    { "an outcome keeps the context", an_outcome_keeps_the_context },
    { "a promise of then is derived", a_promise_of_then_is_derived },
    { "a report can read the next rejection", a_report_can_read_the_next_rejection },
    { "another realm can go away", another_realm_can_go_away },
    { "a realm that reported can be let go", a_realm_that_reported_can_be_let_go },
    { "a retired realm runs no jobs", a_retired_realm_runs_no_jobs },
    { "a handled promise is not reported", a_handled_promise_is_not_reported },
    { "a report can reject and throw", a_report_can_reject_and_throw },
    { "holds rejections back", holds_rejections_back },
    { "many rejections", many_rejections },
    { "handled rejections do not wait after a burst", handled_rejections_do_not_wait_after_a_burst },
    { "a reported promise can die", a_reported_promise_can_die },
    { "jobs that throw do not stop the drain", jobs_that_throw_do_not_stop_the_drain },
    { "ticks run in node order", ticks_run_in_node_order },
    { "ticks of a new queue run after the job", ticks_of_a_new_queue_run_after_the_job },
    { "a drain without jobs forgets nothing", a_drain_without_jobs_forgets_nothing },
    { "a context that holds its jobs gets them", a_context_that_holds_its_jobs_gets_them },
    { "a stop in the middle of a job keeps the others", a_stop_in_the_middle_of_a_job_keeps_the_others },
    { "a checkpoint waits for an exception", a_checkpoint_waits_for_an_exception },
    { "a checkpoint under script keeps the context", a_checkpoint_under_script_keeps_the_context },
    { "a checkpoint forgets the context of the last file", a_checkpoint_forgets_the_context_of_the_last_file },
    { "a stopped vm runs nothing", a_stopped_vm_runs_nothing },
    { "frames carry the context", frames_carry_the_context },
    { "a drain sees each thing that waits", a_drain_sees_each_thing_that_waits },
    { "a drain lets go of what only holds itself", a_drain_lets_go_of_what_only_holds_itself },
    { "a plain function is called at once", a_plain_function_is_called_at_once },
    { "an unwrapped callback is owned", an_unwrapped_callback_is_owned },
    { "enters and leaves", enters_and_leaves },
    { "await keeps the context", await_keeps_the_context },
    { "asks the module graph", asks_the_module_graph },
    { "no error belongs to a graph that nobody made", no_error_belongs_to_a_graph_that_nobody_made },
    { "runs and deletes tasks", runs_and_deletes_tasks },
    { "waiting functions can be dropped", waiting_functions_can_be_dropped },
    { "a cleanup that registers again waits", a_cleanup_that_registers_again_waits },
    { "what is left at exit is let go", what_is_left_at_exit_is_let_go })
