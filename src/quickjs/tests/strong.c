#include "harness.h"
#include "../glue/strong.c"

#include <pthread.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int finalized;
static void *finalized_context;
static StrongWeak *deleted_while_finalizing;

void Bun__FetchResponse_finalize(void *context)
{
    finalized++;
    finalized_context = context;
    if (deleted_while_finalizing) {
        Bun__WeakRef__delete(deleted_while_finalizing);
        deleted_while_finalizing = NULL;
    }
}

static void keeps_its_value(void)
{
    LkValue *strong;
    {
        size_t mark = lk_scope_open(runtime);
        strong = Bun__StrongRef__new(ctx, js("({ name: 'kept' })"));
        lk_scope_close(runtime, mark);
    }
    collect();
    give("kept", Bun__StrongRef__get(strong));
    CHECK(holds("kept.name === 'kept'"));
    js("kept = undefined");
    Bun__StrongRef__delete(strong);
}

static void a_value_that_was_read_outlives_the_handle(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("({ name: 'first' })"));
    lk_scope_close(runtime, mark);
    LkValue read = Bun__StrongRef__get(strong);
    mark = lk_scope_open(runtime);
    Bun__StrongRef__set(strong, ctx, js("({ name: 'second' })"));
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    give("read", read);
    CHECK(holds("read.name === 'first'"));
    js("read = undefined");
    Bun__StrongRef__delete(strong);
}

static void lets_go_of_its_value(void)
{
    js("globalThis.weak = undefined");
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("(() => { const made = {}; weak = new WeakRef(made); return made })()"));
    CHECK(holds("weak.deref() !== undefined"));
    Bun__StrongRef__delete(strong);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
}

static void protects(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue value = js("(() => { const made = []; weak = new WeakRef(made); return made })()");
    Bun__JSValue__protect(value);
    Bun__JSValue__protect(value);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() !== undefined"));
    mark = lk_scope_open(runtime);
    Bun__JSValue__unprotect(value);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() !== undefined"));
    mark = lk_scope_open(runtime);
    Bun__JSValue__unprotect(value);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
    Bun__JSValue__protect(LK_TRUE);
    Bun__JSValue__unprotect(LK_TRUE);
}

static void lists_what_it_keeps(void)
{
    size_t before, count;
    free(lk_strong_values(rt, &before));
    LkValue object = js("({})"), text = js("'a text'");
    LkValue *first = Bun__StrongRef__new(ctx, object), *second = Bun__StrongRef__new(ctx, LK_TRUE);
    Bun__JSValue__protect(text);
    Bun__JSValue__protect(text);
    LkValue *values = lk_strong_values(rt, &count);
    CHECK(count == before + 2);
    size_t objects = 0, texts = 0;
    for (size_t i = 0; i < count; i++) {
        objects += values[i] == object;
        texts += values[i] == text;
    }
    CHECK(objects == 1 && texts == 1);
    free(values);
    Bun__JSValue__unprotect(text);
    Bun__JSValue__unprotect(text);
    Bun__StrongRef__delete(first);
    Bun__StrongRef__delete(second);
    free(lk_strong_values(rt, &count));
    CHECK(count == before);
}

static void protects_many_values_in_any_order(void)
{
    enum { COUNT = 2000 };
    LkValue values[COUNT];
    js("globalThis.refs = []");
    for (int i = 0; i < COUNT; i++) {
        size_t mark = lk_scope_open(runtime);
        values[i] = js("(() => { const made = {}; refs.push(new WeakRef(made)); return made })()");
        Bun__JSValue__protect(values[i]);
        if (i % 3 == 0)
            Bun__JSValue__protect(values[i]);
        lk_scope_close(runtime, mark);
    }
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() !== undefined)"));
    size_t mark = lk_scope_open(runtime);
    for (int i = 0; i < COUNT; i++)
        Bun__JSValue__unprotect(values[i * 7 % COUNT]);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("refs.every((ref, i) => (ref.deref() !== undefined) === (i % 3 === 0))"));
    mark = lk_scope_open(runtime);
    for (int i = COUNT; i-- > 0;)
        if (i % 3 == 0)
            Bun__JSValue__unprotect(values[i]);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() === undefined)"));
    js("delete globalThis.refs");
}

static void an_empty_handle_holds_nothing(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("(() => { const made = {}; weak = new WeakRef(made); return made })()"));
    Bun__StrongRef__clear(strong);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
    CHECK(*strong == LK_EMPTY);
    Bun__StrongRef__set(strong, ctx, js("'again'"));
    give("text", Bun__StrongRef__get(strong));
    CHECK(holds("text === 'again'"));
    Bun__StrongRef__delete(strong);
}

static LkValue *held_by_a_native_object;

static void lets_go_of_the_handle(void *native)
{
    Bun__StrongRef__delete(held_by_a_native_object);
}

static void handles_that_nobody_deletes_do_not_keep_the_engine(void)
{
    JSC__WeakImpl__allocate(js("'held and ' + 'forgotten'"));
    JSC__WeakImpl__allocate(js("globalThis.forgotten = Symbol('forgotten')"));
    JSC__WeakImpl__allocate(js("(() => { const made = {}; made.itself = made; return made })()"));
    js("delete globalThis.forgotten");
    const LkClass *owner = lk_class_register(rt, "Owner", 1, lets_go_of_the_handle);
    JSValue instance = lk_instance_create(ctx, owner, ctx->class_proto[JS_CLASS_OBJECT], NULL);
    lk_instance_set_slot(runtime, lk_instance_of(instance, owner), 0, js_dup(instance));
    held_by_a_native_object = Bun__StrongRef__new(ctx, js("(() => { const made = {}; made.itself = made; return made })()"));
    CHECK(Bun__StrongRef__new(ctx, lk_own(ctx, instance)) != NULL);
    Bun__JSValue__protect(js("(() => { const made = {}; made.itself = made; return made })()"));
}

static void holds_numbers_and_strings(void)
{
    LkValue *strong = Bun__StrongRef__new(ctx, js("1.5"));
    CHECK(Bun__StrongRef__get(strong) == js("1.5"));
    Bun__StrongRef__set(strong, ctx, js("'text' + 1"));
    give("text", Bun__StrongRef__get(strong));
    CHECK(holds("text === 'text1'"));
    Bun__StrongRef__delete(strong);
}

static LkValue does_nothing(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static void run_queued_finalizers(void)
{
    size_t mark = lk_scope_open(runtime);
    give("settle", lk_own(ctx, lk_new_host_function(ctx, "settle", 0, does_nothing, false)));
    CHECK(holds("settle() === undefined"));
    js("delete globalThis.settle");
    lk_scope_close(runtime, mark);
}

static bool is_gone(StrongWeak *weak)
{
    size_t mark = lk_scope_open(runtime);
    bool gone = JSC__WeakImpl__get(weak) == LK_EMPTY;
    lk_scope_close(runtime, mark);
    return gone;
}

static bool reads_back(StrongWeak *weak, const char *expression)
{
    size_t mark = lk_scope_open(runtime);
    give("read", JSC__WeakImpl__get(weak));
    bool result = holds(expression);
    js("delete globalThis.read");
    lk_scope_close(runtime, mark);
    return result;
}

static void a_weak_handle_does_not_keep_its_object(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue object = js("globalThis.kept = { name: 'weak' }");
    StrongWeak *cell = JSC__WeakImpl__allocate(object);
    StrongWeak *ref = Bun__WeakRef__new(ctx, object, 0, NULL);
    CHECK(JSC__WeakImpl__get(cell) == object);
    CHECK(Bun__WeakRef__get(ref) == object);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(reads_back(cell, "read.name === 'weak'"));
    js("delete globalThis.kept");
    let_the_unheld_die();
    CHECK(is_gone(cell));
    CHECK(Bun__WeakRef__get(ref) == LK_EMPTY);
    JSC__WeakImpl__deallocate(cell);
    Bun__WeakRef__delete(ref);
}

static void a_value_read_from_a_weak_handle_stays_until_the_scope_closes(void)
{
    js("globalThis.kept = { name: 'read' }; globalThis.weak = new WeakRef(kept)");
    size_t mark = lk_scope_open(runtime);
    StrongWeak *cell = JSC__WeakImpl__allocate(js("kept"));
    lk_scope_close(runtime, mark);
    mark = lk_scope_open(runtime);
    LkValue read = JSC__WeakImpl__get(cell);
    js("delete globalThis.kept");
    collect();
    give("read", read);
    CHECK(holds("read.name === 'read'"));
    js("delete globalThis.read");
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
    CHECK(is_gone(cell));
    JSC__WeakImpl__deallocate(cell);
}

static void a_weak_handle_sees_a_collected_cycle(void)
{
    size_t mark = lk_scope_open(runtime);
    StrongWeak *cell = JSC__WeakImpl__allocate(js("(() => { const made = {}; made.itself = made; return made })()"));
    lk_scope_close(runtime, mark);
    CHECK(!is_gone(cell));
    collect();
    CHECK(is_gone(cell));
    JSC__WeakImpl__deallocate(cell);
}

static void weak_handles_share_an_object_with_each_other_and_with_javascript(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue object = js("globalThis.kept = {}; globalThis.map = new WeakMap([[kept, 'entry']]); globalThis.weak = new WeakRef(kept); kept");
    StrongWeak *first = JSC__WeakImpl__allocate(object);
    StrongWeak *second = JSC__WeakImpl__allocate(object);
    StrongWeak *third = JSC__WeakImpl__allocate(object);
    lk_scope_close(runtime, mark);
    JSC__WeakImpl__deallocate(second);
    CHECK(reads_back(first, "read === kept && map.get(read) === 'entry' && weak.deref() === kept"));
    CHECK(reads_back(third, "read === kept"));
    js("map.delete(kept)");
    CHECK(reads_back(first, "read === kept"));
    js("delete globalThis.kept");
    let_the_unheld_die();
    CHECK(is_gone(first));
    CHECK(is_gone(third));
    CHECK(holds("weak.deref() === undefined"));
    JSC__WeakImpl__deallocate(first);
    JSC__WeakImpl__deallocate(third);
}

static void a_symbol_of_its_own_can_be_held_weakly(void)
{
    size_t mark = lk_scope_open(runtime);
    StrongWeak *cell = JSC__WeakImpl__allocate(js("globalThis.kept = Symbol('gone')"));
    lk_scope_close(runtime, mark);
    CHECK(reads_back(cell, "read === kept"));
    js("delete globalThis.kept");
    let_the_unheld_die();
    CHECK(is_gone(cell));
    JSC__WeakImpl__deallocate(cell);
}

static void a_weak_handle_sees_a_collected_symbol_that_was_a_key(void)
{
    size_t mark = lk_scope_open(runtime);
    StrongWeak *cell = JSC__WeakImpl__allocate(js("globalThis.map = new WeakMap(); globalThis.kept = Symbol('key'); map.set(kept, { kept }); kept"));
    lk_scope_close(runtime, mark);
    collect();
    CHECK(reads_back(cell, "read === kept && map.get(read).kept === kept"));
    js("delete globalThis.kept");
    CHECK(!is_gone(cell));
    collect();
    CHECK(is_gone(cell));
    JSC__WeakImpl__deallocate(cell);
    js("delete globalThis.map");
}

static void what_cannot_be_weak_is_kept(void)
{
    static const char *const made[] = {
        "'latin ' + 'one'",
        "'sixteen \\u0131 ' + 'bits'",
        "'a rope of two halves, '.repeat(400) + 'and another one, '.repeat(400)",
        "Symbol.for('registered')",
        "Symbol.iterator",
        "1n << 100n",
        "1.5",
        "7",
        "true",
        "undefined",
    };
    for (size_t i = 0; i < sizeof(made) / sizeof(made[0]); i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue value = js(made[i]);
        StrongWeak *cell = JSC__WeakImpl__allocate(value);
        lk_scope_close(runtime, mark);
        collect();
        mark = lk_scope_open(runtime);
        CHECK(JSC__WeakImpl__get(cell) == value);
        give("read", value);
        give("expected", js(made[i]));
        CHECK(holds("read === expected"));
        js("delete globalThis.read; delete globalThis.expected");
        lk_scope_close(runtime, mark);
        if (i % 2)
            Bun__WeakRef__clear(cell);
        JSC__WeakImpl__deallocate(cell);
    }
}

static void a_cleared_weak_handle_is_empty(void)
{
    size_t mark = lk_scope_open(runtime);
    StrongWeak *object = Bun__WeakRef__new(ctx, js("globalThis.kept = {}"), 0, NULL);
    StrongWeak *text = Bun__WeakRef__new(ctx, js("'held ' + 1"), 0, NULL);
    lk_scope_close(runtime, mark);
    Bun__WeakRef__clear(object);
    Bun__WeakRef__clear(text);
    CHECK(Bun__WeakRef__get(object) == LK_EMPTY);
    CHECK(Bun__WeakRef__get(text) == LK_EMPTY);
    Bun__WeakRef__clear(object);
    Bun__WeakRef__clear(text);
    js("delete globalThis.kept");
    Bun__WeakRef__delete(object);
    Bun__WeakRef__delete(text);
}

static void a_finalizer_runs_from_the_queue(void)
{
    int context;
    finalized = 0;
    size_t mark = lk_scope_open(runtime);
    StrongWeak *ref = Bun__WeakRef__new(ctx, js("globalThis.kept = {}"), STRONG_WEAK_FETCH_RESPONSE, &context);
    lk_scope_close(runtime, mark);
    collect();
    run_queued_finalizers();
    CHECK(finalized == 0);
    js("delete globalThis.kept");
    let_the_unheld_die();
    CHECK(Bun__WeakRef__get(ref) == LK_EMPTY);
    CHECK(finalized == 0);
    run_queued_finalizers();
    CHECK(finalized == 1);
    CHECK(finalized_context == &context);
    run_queued_finalizers();
    CHECK(finalized == 1);
    Bun__WeakRef__delete(ref);
}

static void a_finalizer_of_a_cycle_runs_after_the_collection(void)
{
    int context;
    finalized = 0;
    size_t mark = lk_scope_open(runtime);
    StrongWeak *ref = Bun__WeakRef__new(ctx, js("(() => { const made = {}; made.itself = made; return made })()"), STRONG_WEAK_FETCH_RESPONSE, &context);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(Bun__WeakRef__get(ref) == LK_EMPTY);
    CHECK(finalized == 0);
    deleted_while_finalizing = ref;
    run_queued_finalizers();
    CHECK(finalized == 1);
    CHECK(deleted_while_finalizing == NULL);
}

static void a_finalizer_is_called_off(void)
{
    int context;
    finalized = 0;
    size_t mark = lk_scope_open(runtime);
    LkValue object = js("globalThis.kept = {}");
    StrongWeak *deleted_alive = Bun__WeakRef__new(ctx, object, STRONG_WEAK_FETCH_RESPONSE, &context);
    StrongWeak *cleared_alive = Bun__WeakRef__new(ctx, object, STRONG_WEAK_FETCH_RESPONSE, &context);
    StrongWeak *deleted_dead = Bun__WeakRef__new(ctx, object, STRONG_WEAK_FETCH_RESPONSE, &context);
    StrongWeak *cleared_dead = Bun__WeakRef__new(ctx, object, STRONG_WEAK_FETCH_RESPONSE, &context);
    StrongWeak *without_context = Bun__WeakRef__new(ctx, object, STRONG_WEAK_FETCH_RESPONSE, NULL);
    StrongWeak *of_another_kind = Bun__WeakRef__new(ctx, object, 2, &context);
    lk_scope_close(runtime, mark);
    Bun__WeakRef__delete(deleted_alive);
    Bun__WeakRef__clear(cleared_alive);
    js("delete globalThis.kept");
    let_the_unheld_die();
    Bun__WeakRef__delete(deleted_dead);
    Bun__WeakRef__clear(cleared_dead);
    run_queued_finalizers();
    CHECK(finalized == 0);
    Bun__WeakRef__delete(cleared_alive);
    Bun__WeakRef__delete(cleared_dead);
    Bun__WeakRef__delete(without_context);
    Bun__WeakRef__delete(of_another_kind);
}

#ifdef LOKMA_CORE
/// Blocks of 40 records that belong to the block of cells of this one.
static size_t weak_blocks_of(JSCell *cell)
{
    size_t count = 0;
    const WeakSet *set = HeapCell_isPreciseAllocation(cell) ? &PreciseAllocation_fromCell(cell)->weakSet : &MarkedBlock_blockFor(cell)->handle->weakSet;
    for (WeakBlock *block = set->head; block; block = block->next)
        count++;
    return count;
}
#endif

/// The record of a weak handle is part of the handle: the engine is asked for no memory, and its list ends with the handle.
static void a_weak_handle_costs_the_engine_nothing(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue object = js("globalThis.kept = {}; kept");
    JSObject *target = JS_VALUE_GET_OBJ(lk_decode(object));
    size_t before = rt->malloc_state.malloc_count;
    StrongWeak *weaks[3];
    for (int i = 0; i < 3; i++)
        weaks[i] = JSC__WeakImpl__allocate(object);
    CHECK(rt->malloc_state.malloc_count == before);
    static const int order[] = { 1, 2, 0 };
#ifdef LOKMA_CORE
    for (int i = 0; i < 3; i++)
        JSC__WeakImpl__deallocate(weaks[order[i]]);
    size_t blocks = weak_blocks_of(JSValue_asCell(lk_decode(object)));
    for (int round = 0; round < 1000; round++) {
        for (int i = 0; i < 3; i++)
            weaks[i] = JSC__WeakImpl__allocate(object);
        for (int i = 0; i < 3; i++)
            JSC__WeakImpl__deallocate(weaks[order[i]]);
        if (round % 100 == 99)
            collect();
    }
    CHECK(blocks >= 1 && weak_blocks_of(JSValue_asCell(lk_decode(object))) <= blocks + 100 * 3 / weakImplsPerBlock + 1);
#else
    for (int i = 0; i < 3; i++) {
        CHECK(target->first_weak_ref);
        JSC__WeakImpl__deallocate(weaks[order[i]]);
    }
    CHECK(!target->first_weak_ref);
#endif
    lk_scope_close(runtime, mark);
    js("delete globalThis.kept");
}

static JSClassID ender_class;
static int ended;

static void ender_finalizer(JSRuntime *engine, JSValueConst v)
{
    StrongWeak **weaks = JS_GetOpaque(v, ender_class);
    for (int i = 0; i < 3; i++)
        JSC__WeakImpl__deallocate(weaks[i]);
    ended++;
}

/// The value that a WeakMap holds for the object dies while the engine walks the weak references of that object, and ends some of them.
static void weak_handles_end_while_their_object_dies(void)
{
    if (!ender_class) {
        JS_NewClassID(rt, &ender_class);
        JS_NewClass(rt, ender_class, &(JSClassDef){ .class_name = "Ender", .finalizer = ender_finalizer });
    }
    for (int way = 0; way < 3; way++) {
        ended = 0;
        size_t mark = lk_scope_open(runtime);
        LkValue object = js("globalThis.map = new WeakMap(); globalThis.kept = {}; kept");
        StrongWeak *weaks[3], *last;
        weaks[0] = JSC__WeakImpl__allocate(object);
        weaks[1] = JSC__WeakImpl__allocate(object);
        JSValue ender = JS_NewObjectClass(ctx, ender_class);
        JS_SetOpaque(ender, weaks);
        give("ender", lk_peek(ender));
        JS_FreeValue(ctx, ender);
        js("map.set(kept, ender); globalThis.weak = new WeakRef(kept); delete globalThis.ender");
        weaks[2] = JSC__WeakImpl__allocate(object);
        last = JSC__WeakImpl__allocate(object);
        if (way)
            js("kept.itself = kept");
        js("delete globalThis.kept");
        lk_scope_close(runtime, mark);
        if (way == 1)
            collect_young();
        if (way == 2)
            collect();
        let_the_unheld_die();
        CHECK(ended == 1 && is_gone(last) && holds("weak.deref() === undefined"));
        JSC__WeakImpl__deallocate(last);
        js("delete globalThis.map; delete globalThis.weak");
    }
}

static JSClassID probe_class;
static int probes_that_saw_death;
static int probes_that_saw_life;

static void probe_finalizer(JSRuntime *engine, JSValueConst v)
{
    StrongWeak *other = JS_GetOpaque(v, probe_class);
    if (Bun__WeakRef__get(other) == LK_EMPTY)
        probes_that_saw_death++;
    else
        probes_that_saw_life++;
}

static void make_probes(bool in_cycles, StrongWeak *weaks[2])
{
    if (!probe_class) {
        JS_NewClassID(rt, &probe_class);
        JS_NewClass(rt, probe_class, &(JSClassDef){ .class_name = "Probe", .finalizer = probe_finalizer });
    }
    size_t mark = lk_scope_open(runtime);
    JSValue first = JS_NewObjectClass(ctx, probe_class);
    JSValue second = JS_NewObjectClass(ctx, probe_class);
    weaks[0] = Bun__WeakRef__new(ctx, lk_peek(first), 0, NULL);
    weaks[1] = Bun__WeakRef__new(ctx, lk_peek(second), 0, NULL);
    JS_SetOpaque(first, weaks[1]);
    JS_SetOpaque(second, weaks[0]);
    probes_that_saw_death = probes_that_saw_life = 0;
    if (in_cycles) {
        JS_SetPropertyStr(ctx, first, "itself", JS_DupValue(ctx, first));
        JS_SetPropertyStr(ctx, second, "itself", second);
    } else {
        JS_SetPropertyStr(ctx, first, "other", second);
    }
    JS_FreeValue(ctx, first);
    lk_scope_close(runtime, mark);
}

static void a_reader_inside_the_engine_sees_the_death(void)
{
    StrongWeak *weaks[2];
    make_probes(false, weaks);
    let_the_unheld_die();
    CHECK(probes_that_saw_death == 2);
    CHECK(probes_that_saw_life == 0);
    Bun__WeakRef__delete(weaks[0]);
    Bun__WeakRef__delete(weaks[1]);
    make_probes(true, weaks);
    collect();
    CHECK(probes_that_saw_death == 2);
    CHECK(probes_that_saw_life == 0);
    Bun__WeakRef__delete(weaks[0]);
    Bun__WeakRef__delete(weaks[1]);
}

static void *outlives_an_engine(void *out)
{
    JSRuntime *engine = lk_runtime_create(NULL);
    LkRuntime *other = lk_runtime_of(engine);
    JSContext *realm = lk_context_create(engine, NULL);
    size_t mark = lk_scope_open(other);
    static const char source[] = "globalThis.kept = {}";
    LkValue object = lk_own(realm, JS_Eval(realm, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    int context;
    StrongWeak **weaks = out;
    weaks[0] = Bun__WeakRef__new(realm, object, STRONG_WEAK_FETCH_RESPONSE, &context);
    weaks[1] = Bun__WeakRef__new(realm, lk_own(realm, JS_NewString(realm, "held")), 0, NULL);
    JSC__WeakImpl__allocate(object);
    JSC__WeakImpl__allocate(lk_own(realm, JS_NewString(realm, "forgotten")));
    lk_scope_close(other, mark);
    lk_context_destroy(realm);
    return (void *)(intptr_t)lk_runtime_destroy(engine);
}

static void a_weak_handle_can_outlive_its_engine(void)
{
    StrongWeak *weaks[2];
    pthread_t thread;
    void *left = NULL;
    finalized = 0;
    CHECK(pthread_create(&thread, NULL, outlives_an_engine, weaks) == 0);
    CHECK(pthread_join(thread, &left) == 0);
    CHECK(left == NULL);
    CHECK(finalized == 1);
    for (int i = 0; i < 2; i++) {
        CHECK(Bun__WeakRef__get(weaks[i]) == LK_EMPTY);
        Bun__WeakRef__clear(weaks[i]);
        Bun__WeakRef__delete(weaks[i]);
    }
}

typedef struct ListStorage {
    size_t words[21];
} ListStorage;

static void a_list_keeps_its_values(void)
{
    ListStorage storage;
    StrongList *list = (StrongList *)&storage;
    Bun__MarkedList__construct(list, rt);
    CHECK(Bun__MarkedList__size(list) == 0);
    CHECK(Bun__MarkedList__data(list) != NULL);
    js("globalThis.refs = []");
    enum { COUNT = 500 };
    for (int i = 0; i < COUNT; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue made = js("(() => { const made = { index: refs.length }; refs.push(new WeakRef(made)); return made })()");
        if (i % 2)
            Bun__MarkedList__push(list, made);
        else
            CHECK(Bun__MarkedList__tryPush(list, made));
        lk_scope_close(runtime, mark);
    }
    collect();
    CHECK(Bun__MarkedList__size(list) == COUNT);
    CHECK(holds("refs.every((ref, i) => ref.deref().index === i)"));
    size_t mark = lk_scope_open(runtime);
    Bun__MarkedList__truncate(list, COUNT * 2);
    CHECK(Bun__MarkedList__size(list) == COUNT);
    Bun__MarkedList__truncate(list, 10);
    CHECK(Bun__MarkedList__size(list) == 10);
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() !== undefined)"));
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("refs.every((ref, i) => (ref.deref() !== undefined) === (i < 10))"));
    mark = lk_scope_open(runtime);
    Bun__MarkedList__destroy(list);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() === undefined)"));
    js("delete globalThis.refs");
}

static void a_list_has_empty_slots_that_can_be_written(void)
{
    ListStorage storage;
    StrongList *list = (StrongList *)&storage;
    Bun__MarkedList__construct(list, rt);
    Bun__MarkedList__push(list, LK_EMPTY);
    Bun__MarkedList__pushEmpty(list, 0);
    Bun__MarkedList__pushEmpty(list, 3);
    CHECK(Bun__MarkedList__size(list) == 4);
    Bun__MarkedList__pushEmpty(list, 100);
    CHECK(Bun__MarkedList__size(list) == 104);
    for (size_t i = 0; i < 104; i++)
        CHECK(Bun__MarkedList__data(list)[i] == LK_EMPTY);
    size_t mark = lk_scope_open(runtime);
    LkValue written = js("'written ' + '\\u0131'");
    lk_dup(written);
    Bun__MarkedList__data(list)[50] = written;
    Bun__MarkedList__push(list, js("2.5"));
    lk_scope_close(runtime, mark);
    collect();
    give("read", Bun__MarkedList__data(list)[50]);
    CHECK(holds("read === 'written \\u0131'"));
    CHECK(Bun__MarkedList__data(list)[104] == js("2.5"));
    js("delete globalThis.read");
    Bun__MarkedList__destroy(list);
}

static StrongArguments *arguments_of_the_run;

static void fills_arguments(void *context, void *opaque)
{
    StrongArguments *arguments = opaque;
    arguments_of_the_run = arguments;
    CHECK(context == &arguments_of_the_run);
    CHECK(MarkedArgumentBuffer__size(arguments) == 0);
    give("empty", MarkedArgumentBuffer__constructArray(arguments, ctx));
    CHECK(holds("Array.isArray(empty) && empty.length === 0"));
    js("globalThis.refs = []");
    for (int i = 0; i < 40; i++) {
        size_t mark = lk_scope_open(runtime);
        MarkedArgumentBuffer__append(arguments, js("(() => { const made = { index: refs.length }; refs.push(new WeakRef(made)); return made })()"));
        lk_scope_close(runtime, mark);
    }
    size_t mark = lk_scope_open(runtime);
    MarkedArgumentBuffer__append(arguments, js("'latin ' + 1"));
    MarkedArgumentBuffer__append(arguments, js("'sixteen \\u0131 ' + 2"));
    MarkedArgumentBuffer__append(arguments, js("3.5"));
    MarkedArgumentBuffer__append(arguments, LK_UNDEFINED);
    MarkedArgumentBuffer__append(arguments, LK_EMPTY);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(MarkedArgumentBuffer__size(arguments) == 45);
    js("Object.defineProperty(Array.prototype, 0, { set() { throw new Error('setter') }, configurable: true })");
    give("all", MarkedArgumentBuffer__constructArray(arguments, ctx));
    give("some", MarkedArgumentBuffer__constructArrayOfRange(arguments, ctx, 39, 42));
    give("none", MarkedArgumentBuffer__constructArrayOfRange(arguments, ctx, 45, 45));
    js("delete Array.prototype[0]");
    CHECK(holds("all.length === 45 && all.slice(0, 40).every((value, i) => value === refs[i].deref() && value.index === i)"));
    CHECK(holds("all[40] === 'latin 1' && all[41] === 'sixteen \\u0131 2' && all[42] === 3.5 && all[43] === undefined && all[44] === undefined"));
    CHECK(holds("Object.keys(all).length === 45 && Object.getPrototypeOf(all) === Array.prototype"));
    CHECK(holds("some.length === 3 && some[0].index === 39 && some[1] === 'latin 1' && some[2] === 'sixteen \\u0131 2'"));
    CHECK(holds("none.length === 0"));
    js("delete globalThis.all; delete globalThis.some; delete globalThis.none; delete globalThis.empty");
}

static void reports_an_overflow(void *context, void *opaque)
{
    StrongArguments *arguments = opaque;
    MarkedArgumentBuffer__append(arguments, LK_TRUE);
    arguments->overflowed = true;
    CHECK(MarkedArgumentBuffer__constructArray(arguments, ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void an_argument_buffer_keeps_its_values_while_it_runs(void)
{
    size_t mark = lk_scope_open(runtime);
    MarkedArgumentBuffer__run(&arguments_of_the_run, fills_arguments);
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() !== undefined)"));
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("refs.every(ref => ref.deref() === undefined)"));
    js("delete globalThis.refs");
    MarkedArgumentBuffer__run(NULL, reports_an_overflow);
}

RUN_TESTS({ "keeps its value", keeps_its_value },
    { "a value that was read outlives the handle", a_value_that_was_read_outlives_the_handle },
    { "lets go of its value", lets_go_of_its_value },
    { "protects", protects },
    { "lists what it keeps", lists_what_it_keeps },
    { "protects many values in any order", protects_many_values_in_any_order },
    { "an empty handle holds nothing", an_empty_handle_holds_nothing },
    { "holds numbers and strings", holds_numbers_and_strings },
    { "handles that nobody deletes do not keep the engine", handles_that_nobody_deletes_do_not_keep_the_engine },
    { "a weak handle does not keep its object", a_weak_handle_does_not_keep_its_object },
    { "a value read from a weak handle stays until the scope closes", a_value_read_from_a_weak_handle_stays_until_the_scope_closes },
    { "a weak handle sees a collected cycle", a_weak_handle_sees_a_collected_cycle },
    { "weak handles share an object with each other and with javascript", weak_handles_share_an_object_with_each_other_and_with_javascript },
    { "a symbol of its own can be held weakly", a_symbol_of_its_own_can_be_held_weakly },
    { "a weak handle sees a collected symbol that was a key", a_weak_handle_sees_a_collected_symbol_that_was_a_key },
    { "what cannot be weak is kept", what_cannot_be_weak_is_kept },
    { "a cleared weak handle is empty", a_cleared_weak_handle_is_empty },
    { "a finalizer runs from the queue", a_finalizer_runs_from_the_queue },
    { "a finalizer of a cycle runs after the collection", a_finalizer_of_a_cycle_runs_after_the_collection },
    { "a finalizer is called off", a_finalizer_is_called_off },
    { "a weak handle costs the engine nothing", a_weak_handle_costs_the_engine_nothing },
    { "weak handles end while their object dies", weak_handles_end_while_their_object_dies },
    { "a reader inside the engine sees the death", a_reader_inside_the_engine_sees_the_death },
    { "a weak handle can outlive its engine", a_weak_handle_can_outlive_its_engine },
    { "a list keeps its values", a_list_keeps_its_values },
    { "a list has empty slots that can be written", a_list_has_empty_slots_that_can_be_written },
    { "an argument buffer keeps its values while it runs", an_argument_buffer_keeps_its_values_while_it_runs })
