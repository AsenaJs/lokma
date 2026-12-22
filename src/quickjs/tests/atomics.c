#include "harness.h"
#include "../glue/atomics.c"

static AtomicsWait *posted[8];
static int posted_count;
static int refused;
static bool is_gone;
static bool is_stopped;
static bool is_retired;
static bool refuses_timers;
static int retained;
static int unrefs;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    retained++;
    return &retained;
}

void Bun__VmHandle__release(const void *handle)
{
    CHECK(handle == &retained);
    retained--;
}

bool Bun__VmHandle__scriptAllowed(const void *handle)
{
    return !is_stopped;
}

bool lk_realm_is_retired(JSContext *context)
{
    return is_retired;
}

void Bun__queueJSCDeferredWorkTaskConcurrently(const void *vm_handle, AtomicsWait *wait)
{
    CHECK(vm_handle == &retained);
    if (is_gone) {
        refused++;
        Bun__deleteDeferredWorkTask(wait);
        return;
    }
    posted[posted_count++] = wait;
}

LkValue Bun__Timer__setTimeout(JSContext *context, LkValue callback, LkValue arguments, LkValue countdown)
{
    if (refuses_timers) {
        JS_ThrowRangeError(context, "no timer");
        return LK_EMPTY;
    }
    give("callback", callback);
    give("countdown", countdown);
    return js("timers.push({ callback, countdown }), timers.at(-1)");
}

LkValue Bun__Timer__clearTimeout(JSContext *context, LkValue id)
{
    give("cleared", id);
    js("cleared.callback = null");
    return LK_UNDEFINED;
}

LK_JS_CALL LkValue Bun__Bindgen__TimeoutPrototype__unref(JSContext *context, LkValue timer)
{
    unrefs++;
    return timer;
}

static void run_posted(void)
{
    int count = posted_count;
    posted_count = 0;
    for (int i = 0; i < count; i++)
        Bun__runDeferredWork(posted[i]);
    jobs();
}

static void set_up(void)
{
    lk_atomics_install(rt);
    js("timers = []; seen = []; a = new Int32Array(new SharedArrayBuffer(16)); b = new BigInt64Array(new SharedArrayBuffer(16));"
       "note = wait => { if (!wait.async) throw new Error(wait.value); wait.value.then(v => seen.push(v)) };"
       "outcome = f => { try { const r = f(); return r.async + ' ' + r.value } catch (e) { return e.name } }");
}

static void answers_at_once(void)
{
    CHECK(holds("Atomics.waitAsync.length === 4 && Atomics.waitAsync.name === 'waitAsync'"));
    CHECK(holds("Reflect.ownKeys(Atomics).filter(k => k === 'waitAsync').length === 1"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 1)) === 'false not-equal'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 1, 50)) === 'false not-equal' && timers.pop().callback === null"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 0, 0)) === 'false timed-out'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 0, -5)) === 'false timed-out'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(b, 0, 1n)) === 'false not-equal'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(new Int32Array(4), 0, 0)) === 'TypeError'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(new Uint8Array(new SharedArrayBuffer(4)), 0, 0)) === 'TypeError'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 9, 0)) === 'RangeError' && outcome(() => Atomics.waitAsync({}, 0, 0)) === 'TypeError'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(b, 0, 0)) === 'TypeError'"));
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 0, { valueOf() { throw new EvalError() } })) === 'EvalError'"));
    refuses_timers = true;
    CHECK(holds("outcome(() => Atomics.waitAsync(a, 0, 0, 5)) === 'RangeError'"));
    refuses_timers = false;
    CHECK(!Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
}

static void a_notification_settles(void)
{
    js("note(Atomics.waitAsync(a, 0, 0)); note(Atomics.waitAsync(a, 0, 0, Infinity)); note(Atomics.waitAsync(a, 1, 0)); note(Atomics.waitAsync(b, 1, 0n, 1e12))");
    CHECK(holds("timers.length === 0") && Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
    CHECK(holds("Atomics.notify(a, 0, 1) === 1 && Atomics.notify(a, 2) === 0"));
    jobs();
    CHECK(holds("seen.length === 0") && posted_count == 1);
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok'"));
    CHECK(holds("Atomics.notify(a, 0) + Atomics.notify(a, 1) + Atomics.notify(b, 1) === 3"));
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok,ok,ok'") && !Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
}

static void a_timeout_settles(void)
{
    int before = unrefs;
    js("note(Atomics.waitAsync(a, 0, 0, 9.5)); note(Atomics.waitAsync(a, 0, 0, 20))");
    CHECK(unrefs == before + 2 && holds("timers[0].countdown === 10 && timers[1].countdown === 20"));
    js("fire = timers[0].callback; fire(); fire()");
    jobs();
    CHECK(holds("seen.splice(0).join() === 'timed-out' && Atomics.notify(a, 0) === 1"));
    js("timers[1].callback()");
    jobs();
    CHECK(holds("seen.length === 0"));
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok' && timers.splice(0)[1].callback === null"));
}

static void *notify_there(void *opaque)
{
    uint8_t *bytes = opaque;
    JSRuntime *other_runtime = lk_runtime_create(NULL);
    JSContext *other = lk_context_create(other_runtime, NULL);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "a", JS_NewArrayBuffer(other, bytes, 16, 16, NULL, NULL, true));
    JS_FreeValue(other, global);
    JSValue result = JS_Eval(other, "Atomics.notify(new Int32Array(a), 3)", 36, "other", JS_EVAL_TYPE_GLOBAL);
    int count = JS_VALUE_GET_INT(result);
    lk_context_destroy(other);
    lk_runtime_destroy(other_runtime);
    return (void *)(intptr_t)count;
}

static int notify_from_another_thread(void)
{
    size_t size;
    LkValue buffer = js("a.buffer");
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, lk_decode(buffer));
    pthread_t thread;
    void *count = NULL;
    CHECK(pthread_create(&thread, NULL, notify_there, bytes) == 0 && pthread_join(thread, &count) == 0);
    return (int)(intptr_t)count;
}

static void another_thread_notifies(void)
{
    js("note(Atomics.waitAsync(a, 3, 0)); note(Atomics.waitAsync(a, 3, 0, 1000))");
    CHECK(notify_from_another_thread() == 2 && posted_count == 2);
    jobs();
    CHECK(holds("seen.length === 0"));
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok,ok' && timers.splice(0)[0].callback === null"));
    is_gone = true;
    js("note(Atomics.waitAsync(a, 3, 0))");
    CHECK(notify_from_another_thread() == 1 && refused == 1 && posted_count == 0);
    is_gone = false;
    CHECK(Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
}

static void nothing_runs_when_script_is_over(void)
{
    js("note(Atomics.waitAsync(a, 0, 0)); Atomics.notify(a, 0)");
    is_stopped = true;
    run_posted();
    is_stopped = false;
    js("note(Atomics.waitAsync(a, 0, 0)); Atomics.notify(a, 0)");
    is_retired = true;
    run_posted();
    is_retired = false;
    CHECK(holds("seen.length === 0"));
}

static void the_runtime_frees_what_waits(void)
{
    js("note(Atomics.waitAsync(a, 0, 0)); note(Atomics.waitAsync(a, 0, 0, 50))");
    atomics_state_release(rt, atomics_state(rt));
    CHECK(list_empty(&js_atomics_waiter_list) && list_empty(&atomics_state(rt)->waits));
    CHECK(holds("Atomics.notify(a, 0) === 0 && seen.length === 0"));
    js("note(Atomics.waitAsync(a, 0, 0))");
    js("timers = a = b = fire = callback = cleared = undefined");
}

RUN_TESTS(
    { "set up", set_up },
    { "answers at once", answers_at_once },
    { "a notification settles", a_notification_settles },
    { "a timeout settles", a_timeout_settles },
    { "another thread notifies", another_thread_notifies },
    { "nothing runs when script is over", nothing_runs_when_script_is_over },
    { "the runtime frees what waits", the_runtime_frees_what_waits }, )
