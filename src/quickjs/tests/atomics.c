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
    CHECK(holds("timers.length === 1 && timers[0].countdown === 2147483647") && Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
    CHECK(holds("Atomics.notify(a, 0, 1) === 1 && Atomics.notify(a, 2) === 0"));
    jobs();
    CHECK(holds("seen.length === 0") && posted_count == 1);
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok'"));
    CHECK(holds("Atomics.notify(a, 0) + Atomics.notify(a, 1) + Atomics.notify(b, 1) === 3"));
    run_posted();
    CHECK(holds("seen.splice(0).join() === 'ok,ok,ok'") && !Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
    CHECK(holds("timers.splice(0)[0].callback === null"));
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

static void a_long_timeout_takes_more_than_one_timer(void)
{
    js("timers = []; note(Atomics.waitAsync(a, 2, 0, 2 * 2147483647 + 5))");
    CHECK(holds("timers.length === 1 && timers[0].countdown === 2147483647"));
    js("timers.shift().callback()");
    CHECK(holds("timers.length === 1 && timers[0].countdown === 2147483647"));
    js("timers.shift().callback()");
    jobs();
    CHECK(holds("timers.length === 1 && timers[0].countdown === 5 && seen.length === 0"));
    js("timers.shift().callback()");
    jobs();
    CHECK(holds("seen.splice(0).join() === 'timed-out' && Atomics.notify(a, 2) === 0"));
    CHECK(!Bun__hasDeferredWorkNotKeepingEventLoopAlive(ctx));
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

static atomic_bool is_wanted;
static int asked;

static int stops_if_wanted(JSContext *context, void *opaque)
{
    asked++;
    return atomic_load(&is_wanted);
}

static void wait_until_blocked(JSRuntime *blocked)
{
    for (bool is_blocked = false; !is_blocked;) {
        js_mutex_lock(&js_atomics_mutex);
        is_blocked = blocked->atomics_waiter != NULL;
        js_mutex_unlock(&js_atomics_mutex);
    }
}

static void *interrupt_once_blocked(void *opaque)
{
    wait_until_blocked(opaque);
    atomic_store(&is_wanted, true);
    JS_InterruptAtomicsWait(opaque);
    return NULL;
}

static bool is_thrown(const char *source)
{
    if (js(source) != LK_EMPTY)
        return false;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return true;
}

static int parks, unparks;

bool mi_on_thread_idle_start(void)
{
    parks++;
    return true;
}

void mi_on_thread_idle_end(void)
{
    unparks++;
}

static void a_wait_that_blocks_parks_the_thread(void)
{
    JS_SetCanBlock(rt, true);
    parks = unparks = 0;
    CHECK(holds("Atomics.wait(a, 0, 1) === 'not-equal'") && !parks);
    CHECK(holds("Atomics.wait(a, 0, 0, 0) === 'timed-out'") && !parks);
    CHECK(holds("Atomics.wait(a, 0, 0, 5) === 'timed-out'") && parks > 0 && parks == unparks);
}

static void an_interrupt_ends_a_wait(void)
{
    static const char *const waits[] = {
        "Atomics.wait(a, 0, 0)",
        "Atomics.wait(a, 0, 0, 60000)",
        "Atomics.wait(a, 0, 0, 1e15)",
        "Atomics.wait(b, 0, 0n, Infinity)",
    };
    JS_SetCanBlock(rt, true);
    JS_SetInterruptHandler(rt, stops_if_wanted, NULL);
    for (size_t i = 0; i < countof(waits); i++) {
        pthread_t thread;
        atomic_store(&is_wanted, false);
        CHECK(pthread_create(&thread, NULL, interrupt_once_blocked, rt) == 0);
        CHECK(is_thrown(waits[i]));
        CHECK(pthread_join(thread, NULL) == 0 && list_empty(&js_atomics_waiter_list) && !rt->atomics_waiter);
    }
    atomic_store(&is_wanted, true);
    JS_InterruptAtomicsWait(rt);
    CHECK(is_thrown("Atomics.wait(a, 0, 0)") && list_empty(&js_atomics_waiter_list));
    atomic_store(&is_wanted, false);
    asked = 0;
    JS_InterruptAtomicsWait(rt);
    CHECK(holds("Atomics.wait(a, 0, 0, 5) === 'timed-out'") && asked == 1);
    CHECK(holds("Atomics.wait(a, 0, 1) === 'not-equal' && Atomics.wait(a, 0, 0, 0) === 'timed-out' && Atomics.wait(a, 0, 0, 2) === 'timed-out'"));
    JS_SetInterruptHandler(rt, NULL, NULL);
}

typedef struct Sleeper {
    uint8_t *bytes;
    _Atomic(JSRuntime *) runtime;
    atomic_bool is_wanted;
    char outcome[16];
} Sleeper;

static int stops_this_sleeper(JSContext *context, void *opaque)
{
    Sleeper *sleeper = opaque;
    return atomic_load(&sleeper->is_wanted);
}

static void *sleep_there(void *opaque)
{
    Sleeper *sleeper = opaque;
    JSRuntime *own = lk_runtime_create(NULL);
    JSContext *other = lk_context_create(own, NULL);
    JS_SetCanBlock(own, true);
    JS_SetInterruptHandler(own, stops_this_sleeper, sleeper);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "a", JS_NewArrayBuffer(other, sleeper->bytes, 16, 16, NULL, NULL, true));
    JS_FreeValue(other, global);
    atomic_store(&sleeper->runtime, own);
    const char *source = "Atomics.wait(new Int32Array(a), 2, 0)";
    JSValue result = JS_Eval(other, source, strlen(source), "other", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_IsException(result) ? NULL : JS_ToCString(other, result);
    snprintf(sleeper->outcome, sizeof(sleeper->outcome), "%s", text ? text : "thrown");
    JS_FreeCString(other, text);
    JS_FreeValue(other, result);
    if (JS_HasException(other))
        JS_FreeValue(other, JS_GetException(other));
    atomic_store(&sleeper->runtime, NULL);
    lk_context_destroy(other);
    lk_runtime_destroy(own);
    return NULL;
}

static void only_the_interrupted_one_of_several_leaves(void)
{
    size_t size;
    LkValue buffer = js("a.buffer");
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, lk_decode(buffer));
    Sleeper sleepers[3] = { { .bytes = bytes }, { .bytes = bytes }, { .bytes = bytes } };
    pthread_t threads[3];
    for (int i = 0; i < 3; i++) {
        CHECK(pthread_create(&threads[i], NULL, sleep_there, &sleepers[i]) == 0);
        while (!atomic_load(&sleepers[i].runtime))
            ;
        wait_until_blocked(atomic_load(&sleepers[i].runtime));
    }
    atomic_store(&sleepers[1].is_wanted, true);
    JS_InterruptAtomicsWait(atomic_load(&sleepers[1].runtime));
    CHECK(pthread_join(threads[1], NULL) == 0 && strcmp(sleepers[1].outcome, "thrown") == 0);
    CHECK(holds("Atomics.notify(a, 2, 1) === 1"));
    CHECK(pthread_join(threads[0], NULL) == 0 && strcmp(sleepers[0].outcome, "ok") == 0);
    CHECK(holds("Atomics.notify(a, 2) === 1"));
    CHECK(pthread_join(threads[2], NULL) == 0 && strcmp(sleepers[2].outcome, "ok") == 0);
    CHECK(list_empty(&js_atomics_waiter_list));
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
    { "a long timeout takes more than one timer", a_long_timeout_takes_more_than_one_timer },
    { "another thread notifies", another_thread_notifies },
    { "a wait that blocks parks the thread", a_wait_that_blocks_parks_the_thread },
    { "an interrupt ends a wait", an_interrupt_ends_a_wait },
    { "only the interrupted one of several leaves", only_the_interrupted_one_of_several_leaves },
    { "nothing runs when script is over", nothing_runs_when_script_is_over },
    { "the runtime frees what waits", the_runtime_frees_what_waits }, )
