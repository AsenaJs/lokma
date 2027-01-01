#ifdef FORCE_GC_AT_MALLOC
#undef FORCE_GC_AT_MALLOC
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wbuiltin-macro-redefined"
#undef __SANITIZE_ADDRESS__
#undef __has_feature
#define __has_feature(feature) 0
#pragma clang diagnostic pop
#endif
#include "harness.h"

/// The heap of the engine between two full collections. No run of this file collects at every allocation, as the runs of the
/// other units do: nothing would grow old. The second run has the small blocks of the release, which the address sanitizer
/// replaces by one allocation each.
void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// How many shapes begin with a property of this name.
static int shapes_that_begin_with(const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    int count = 0;
    for (int i = 0; i < rt->shape_hash_size; i++)
        for (JSShape *shape = rt->shape_hash[i]; shape; shape = shape->shape_hash_next)
            count += shape->prop_count > 0 && get_shape_prop(shape)->atom == atom;
    JS_FreeAtom(ctx, atom);
    return count;
}

static void prepare(void)
{
    rt->keeps_shapes = true;
    js("globalThis.kept = null; undefined");
    collect();
}

/// The caches of the JIT hold shapes too, so what the kept shapes do is counted with the interpreter alone.
static void translate(bool does)
{
#ifdef LOKMA_JIT
    t2_enabled = does;
#endif
}

/// Chooses the multipliers of the shape hash so that each shape that an object goes through, when it gets these properties one
/// by one, has a slot of its own among the shapes that were seen once. With random ones, and with addresses in the hash, two of
/// them share a slot now and then: then each takes the slot from the other and neither is seen to come again.
static void give_each_shape_a_slot(const char *const *names, size_t count)
{
    JSValue prototype = JS_GetClassProto(ctx, JS_CLASS_OBJECT);
    for (uint64_t odd = 1;; odd += 2) {
        rt->shape_hash_mul[0] = odd * 0x9E3779B97F4A7C15u;
        rt->shape_hash_mul[1] = odd * 0xC2B2AE3D27D4EB4Fu;
        uint32_t hash = shape_initial_hash(JS_VALUE_GET_OBJ(prototype)), taken[16];
        size_t placed = 0;
        for (; placed < count; placed++) {
            JSAtom atom = JS_NewAtom(ctx, names[placed]);
            hash = shape_hash(rt, hash, atom, JS_PROP_C_W_E);
            JS_FreeAtom(ctx, atom);
            taken[placed] = hash % (JS_KEPT_SHAPES / 2);
            size_t other = 0;
            while (other < placed && taken[other] != taken[placed])
                other++;
            if (other < placed)
                break;
        }
        if (placed == count)
            break;
    }
    JS_FreeValue(ctx, prototype);
}

static void a_shape_that_comes_again_stays(void)
{
    translate(false);
    static const char make[] = "kept = make()";
    js("globalThis.make = () => ({ sku: 1, count: 2, price: 3, name: 4, tags: 5, done: 6 }); undefined");
    static const char *const names[] = { "sku", "count", "price", "name", "tags", "done" };
    give_each_shape_a_slot(names, countof(names));
    size_t mark = lk_scope_open(runtime);
    js(make);
    js("kept = null");
    lk_scope_close(runtime, mark);
    CHECK(shapes_that_begin_with("sku") == 0);

    mark = lk_scope_open(runtime);
    js(make);
    js("kept = null");
    lk_scope_close(runtime, mark);
    CHECK(shapes_that_begin_with("sku") == 6);

    mark = lk_scope_open(runtime);
    js(make);
    CHECK(shapes_that_begin_with("sku") == 6);
    JSShape *shape = JS_VALUE_GET_OBJ(lk_decode(js("kept")))->shape;
    CHECK(shape->prop_count == 6 && shape->prev_shape && shape->prev_shape->next_shape == shape && shape->prev_shape->prop_count == 5);
    CHECK(holds("JSON.stringify(kept) === '{\"sku\":1,\"count\":2,\"price\":3,\"name\":4,\"tags\":5,\"done\":6}'"));
    js("kept = null");
    lk_scope_close(runtime, mark);
    collect();
    CHECK(shapes_that_begin_with("sku") == 0);
    js("delete globalThis.make");
    translate(true);
}

/// What the statements of `node:sqlite` do for their rows.
static void an_object_holds_its_shape_for_others(void)
{
    static const char make[] = "(() => { const row = Object.create(null); row.uno = 1; row.dos = 2; row.tres = 3; return row })()";
    collect();
    size_t outer = lk_scope_open(runtime);
    const JSShape *held = JS_VALUE_GET_OBJ(lk_decode(js(make)))->shape;
    for (int i = 0; i < 4; i++) {
        size_t mark = lk_scope_open(runtime);
        CHECK(JS_VALUE_GET_OBJ(lk_decode(js(make)))->shape == held);
        lk_scope_close(runtime, mark);
        if (i == 1)
            collect();
    }
    lk_scope_close(runtime, outer);
}

static void a_kept_shape_is_not_changed(void)
{
    CHECK(holds("(() => { const make = () => ({ sku: 1, count: 2, price: 3 }); let last;"
                "  for (let i = 0; i < 8; i++) {"
                "    const deleted = make(), frozen = make(), moved = make(), other = make(), grown = make(), hidden = make();"
                "    delete deleted.count; deleted.late = 4;"
                "    Object.freeze(frozen);"
                "    Object.setPrototypeOf(moved, null);"
                "    other.other = 4; grown.late = 4; grown.later = 5;"
                "    Object.defineProperty(hidden, 'late', { value: 4, enumerable: false });"
                "    last = [make(), deleted, frozen, moved, other, grown, hidden].map(o => Object.keys(o).join()"
                "      + Object.isFrozen(o) + (Object.getPrototypeOf(o) === null)).join(' ');"
                "    if (last !== 'sku,count,pricefalsefalse sku,price,latefalsefalse sku,count,pricetruefalse sku,count,pricefalsetrue '"
                "      + 'sku,count,price,otherfalsefalse sku,count,price,late,laterfalsefalse sku,count,pricefalsefalse') return false;"
                "  } return true })()"));
    CHECK(holds("(() => { const wide = n => { const o = {}; for (let i = 0; i < n; i++) o['p' + i] = i; return o };"
                "  for (let i = 0; i < 4; i++) for (const n of [47, 48, 49, 200]) { const o = wide(n);"
                "    if (Object.keys(o).length !== n || o['p' + (n - 1)] !== n - 1 || o['p' + n] !== undefined) return false }"
                "  return true })()"));
    collect();
}

static void a_freed_block_is_used_again(void)
{
    if (JS_ARENA_LARGE_BLOCKS_ONLY)
        return;
    js_flush_block_caches(rt);
    size_t used = rt->malloc_state.malloc_size, blocks = rt->malloc_state.malloc_count;
    for (size_t size = 1; size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader); size++) {
        uint8_t *first = js_malloc_rt(rt, size), *second = js_malloc_rt(rt, size);
        JSBlockCache *cache = &rt->arena_state.cache[container_of(first, JSMallocBlockHeader, user_data)->block_size_idx];
        size_t usable = js_malloc_usable_size_rt(rt, first);
        uint32_t before = cache->count;
        js_free_rt(rt, first);
        js_free_rt(rt, second);
        if (usable < size || cache->count != before + 2 || cache->head != second || js_malloc_rt(rt, size) != second || js_malloc_rt(rt, size) != first
            || cache->count != before || js_malloc_usable_size_rt(rt, first) != usable) {
            CHECK(!"a block of this size comes back");
            printf("     %zu bytes\n", size);
        }
        memset(first, 0xff, size);
        memset(second, 0xff, size);
        js_free_rt(rt, first);
        js_free_rt(rt, second);
    }
    CHECK(rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);

    void *many[3 * JS_BLOCK_CACHE_MAX];
    for (size_t i = 0; i < countof(many); i++)
        many[i] = js_malloc_rt(rt, 100);
    for (size_t i = 0; i < countof(many); i++)
        js_free_rt(rt, many[i]);
    int full = 0;
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        full += rt->arena_state.cache[i].count == rt->arena_state.cache[i].limit;
    CHECK(full == 1 && rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);
    js_flush_block_caches(rt);
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        CHECK(!rt->arena_state.cache[i].count && !rt->arena_state.cache[i].head);
    CHECK(rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);
}

static void prepare_cycles(void)
{
    js("globalThis.cycle = more => { const request = { more }, answer = { request }; request.answer = answer; request.done = () => answer; return request };"
       "globalThis.watch = object => { globalThis.weak = new WeakRef(object); return object };"
       "globalThis.gone = () => weak.deref() === undefined; undefined");
    collect();
    CHECK(rt->young_threshold == rt->malloc_state.malloc_size + JS_YOUNG_STEP);
}

static void young_garbage_goes_without_a_full_collection(void)
{
    js("watch(cycle()); undefined");
    CHECK(holds("!gone()"));
    js_collect_young(rt);
    CHECK(holds("gone()"));

    js("globalThis.held = watch(cycle()); undefined");
    for (int i = 0; i < 4; i++)
        js_collect_young(rt);
    size_t mark = lk_scope_open(runtime);
    CHECK(JS_GC_AGE(JS_VALUE_GET_PTR(lk_decode(js("held")))) == JS_GC_OLD);
    lk_scope_close(runtime, mark);
    CHECK(holds("!gone() && held.answer.request === held && held.done() === held.answer"));
    js("delete globalThis.held");
    js_collect_young(rt);
    CHECK(holds("!gone()"));
    collect();
    CHECK(holds("gone()"));
}

/// What is old and only young garbage holds goes with it: objects, variables, functions that wait, a prototype.
static void old_objects_go_with_the_young_that_held_them(void)
{
    static const char *const old[] = {
        "({ a: { b: [1, 'two'] } })",
        "(() => { let count = { n: 1 }; return () => count.n++ })()",
        "(() => { let go; const wait = new Promise(r => { go = r }); const f = async () => { const o = { wait }; await wait; return o }; return { p: f(), go } })()",
        "(() => { const steps = (function* () { const o = {}; yield o; yield 2 })(); steps.next(); return steps })()",
        "new (class Old { #x = [1]; get x() { return this.#x } })()",
        "new Map([[{}, []], ['a', new Set([{}])]])",
        "Promise.reject(1).catch(() => {}).then(() => ({}))",
    };
    for (size_t i = 0; i < countof(old); i++) {
        js("globalThis.before = null; undefined");
        collect();
        size_t mark = lk_scope_open(runtime);
        give("before", js(old[i]));
        js("watch(before); undefined");
        lk_scope_close(runtime, mark);
        jobs();
        for (int j = 0; j < 4; j++)
            js_collect_young(rt);
        CHECK(holds("!gone()"));
        js("cycle(before); before = null; undefined");
        CHECK(holds("!gone()"));
        js_collect_young(rt);
        CHECK(holds("gone()"));
    }
    js("delete globalThis.before");
}

static void a_growing_heap_is_collected_in_small_steps(void)
{
    size_t threshold = JS_GetGCThreshold(rt);
    collect();
    JS_SetGCThreshold(rt, (size_t)1 << 40);
    size_t used = rt->malloc_state.malloc_size;
    js("globalThis.kept = []; for (let i = 0; i < 30000; i++) { const request = cycle(i); if (i % 1000 === 0) kept.push(request) } undefined");
    CHECK(JS_GetGCThreshold(rt) == (size_t)1 << 40);
    CHECK(rt->malloc_state.malloc_size < used + 2 * JS_YOUNG_STEP + (64u << 10));
    CHECK(holds("kept.length === 30 && kept.every((request, i) => request.more === i * 1000 && request.done() === request.answer)"));

    JS_SetGCThreshold(rt, SIZE_MAX);
    CHECK(rt->young_threshold == SIZE_MAX);
    js("kept = []; for (let i = 0; i < 10000; i++) cycle(i); undefined");
    CHECK(rt->malloc_state.malloc_size > used + 2 * JS_YOUNG_STEP);
    js("kept = null");
    JS_SetGCThreshold(rt, threshold);
    collect();
    CHECK(rt->young_threshold != SIZE_MAX);
}

#ifdef LOKMA_JIT
static int full_collections;
static void count_a_full_collection(JSRuntime *rt, bool is_after) { full_collections += is_after; }

/// A collection of everything forgets the layouts of a class with a thousand names. Learning them again must not lead to the next collection: only the last object lives, so there is nothing to collect.
static void what_is_learned_again_does_not_fill_the_room(void)
{
    size_t threshold = JS_GetGCThreshold(rt);
    collect();
    JS_SetGCThreshold(rt, rt->malloc_state.malloc_size + rt->malloc_state.malloc_size / 2);
    full_collections = 0;
    JS_SetCollectionHook(rt, count_a_full_collection);
    js("globalThis.Wide = new Function(`return class { constructor() { ${Array.from({ length: 1000 }, (_, i) => `this.r${i} = 1;`).join('')} } }`)(); for (let i = 0; i < 100; i++) globalThis.last = new Wide(); undefined");
    JS_SetCollectionHook(rt, NULL);
    CHECK(full_collections <= 10);
    CHECK(holds("Object.keys(last).length === 1000 && last.r999 === 1"));
    js("delete globalThis.last; delete globalThis.Wide");
    JS_SetGCThreshold(rt, threshold);
    collect();
}
#endif

/// Sets the limit of the next collection of everything as the engine does after one, `room` above what the heap has now.
static void give_room(size_t room)
{
    JS_SetGCThreshold(rt, rt->malloc_state.malloc_size + room);
    js_set_young_step(rt);
    js_plan_young(rt);
}

static int all_collections, planned_collections;
static void count_a_collection_of_everything(JSRuntime *of, bool is_after)
{
    all_collections += is_after;
    planned_collections += is_after && of->young_threshold == of->malloc_state.malloc_size + of->young_step;
}

/// A heap of less than 2 MB may grow by less than JS_YOUNG_STEP before everything is collected. Its small collections come first all the same.
static void a_small_heap_has_small_collections(void)
{
    size_t threshold = JS_GetGCThreshold(rt), used;
    collect();
    rt->young_rest = rt->young_failures = 0;
    used = rt->malloc_state.malloc_size;
    give_room((size_t)600 << 10);
    CHECK(rt->young_step == (size_t)300 << 10 && rt->young_threshold == used + ((size_t)300 << 10));
    all_collections = 0;
    JS_SetCollectionHook(rt, count_a_collection_of_everything);
    js("globalThis.kept = []; for (let i = 0; i < 30000; i++) { const request = cycle(i); if (i % 1000 === 0) kept.push(request) } undefined");
    JS_SetCollectionHook(rt, NULL);
    CHECK(all_collections == 0 && !rt->young_rest && !rt->young_failures);
    CHECK(rt->malloc_state.malloc_size < used + ((size_t)600 << 10));
    CHECK(holds("kept.length === 30 && kept.every((request, i) => request.more === i * 1000 && request.done() === request.answer)"));
    js("delete globalThis.kept");

    give_room((size_t)100 << 10);
    CHECK(rt->young_step == JS_YOUNG_LEAST_STEP);
    JS_SetMemoryLimit(rt, (size_t)1 << 30);
    give_room((size_t)100 << 10);
    CHECK(rt->young_step == JS_YOUNG_STEP);
    JS_SetMemoryLimit(rt, 0);
    give_room((size_t)8 << 20);
    CHECK(rt->young_step == JS_YOUNG_STEP);
    JS_SetGCThreshold(rt, threshold);
    collect();
}

/// Nobody but the engine sets a limit or a step here: a heap of about 1 MB makes rings that die at once, fifteen times its own size of them. Were there only
/// full collections, one would come after each half of the heap.
static void the_engine_by_itself_collects_a_small_heap_in_small_steps(void)
{
    size_t threshold = JS_GetGCThreshold(rt), before, used;
    js("globalThis.kept = []; for (let i = 0; i < 4000; i++) kept.push({ i, list: [i] }); undefined");
    collect();
    rt->young_rest = rt->young_failures = 0;
    used = rt->malloc_state.malloc_size;
    CHECK(used > (size_t)600 << 10 && used < (size_t)2 << 20);
    JS_SetGCThreshold(rt, used);
    rt->young_step = JS_YOUNG_STEP;
    all_collections = planned_collections = 0;
    JS_SetCollectionHook(rt, count_a_collection_of_everything);
    js("cycle(0); undefined");
    CHECK(all_collections == 1 && planned_collections == 1);
    CHECK(rt->young_step < JS_YOUNG_STEP && rt->young_threshold < JS_GetGCThreshold(rt));
    all_collections = 0;
    before = rt->collections;
    js("for (let i = 0; i < 40000; i++) cycle(i); undefined");
    JS_SetCollectionHook(rt, NULL);
    CHECK(all_collections <= 2 && rt->collections - before - all_collections >= 20);
    CHECK(holds("kept.length === 4000 && kept.every((one, i) => one.i === i && one.list[0] === i)"));
    js("delete globalThis.kept");
    JS_SetGCThreshold(rt, threshold);
    collect();
}

/// A small collection says whether a quarter of what it has looked at was garbage.
static void a_quarter_of_garbage_pays(void)
{
    static const struct { int rings; bool pays; } cases[] = { { 0, false }, { 200, false }, { 300, true }, { 1000, true } };
    size_t threshold = JS_GetGCThreshold(rt);
    JS_SetGCThreshold(rt, (size_t)1 << 40);
    for (size_t i = 0; i < countof(cases); i++) {
        static char code[256];
        js("globalThis.kept = []; undefined");
        collect();
        for (int j = 0; j < 3; j++)
            js_collect_young(rt);
        snprintf(code, sizeof code, "for (let i = 0; i < 1000; i++) { const one = {}; if (i < %d) one.one = one; else kept.push(one); } undefined", cases[i].rings);
        js(code);
        CHECK(js_collect_young(rt) == cases[i].pays);
    }
    js("delete globalThis.kept");
    JS_SetGCThreshold(rt, threshold);
    collect();
}

/// Where the small step finds next to nothing it rests, each time longer, and one that pays ends that.
static void a_small_step_that_does_not_pay_rests(void)
{
    static const int rests[] = { 2, 4, 8, 16, 16 };
    size_t threshold = JS_GetGCThreshold(rt);
    collect();
    rt->young_rest = rt->young_failures = 0;
    give_room((size_t)600 << 10);
    js("globalThis.kept = []; for (let i = 0; i < 4000; i++) kept.push({ i }); undefined");
    CHECK(rt->young_rest == 2 && rt->young_failures == 1);
    js("delete globalThis.kept");

    rt->young_rest = rt->young_failures = 0;
    for (size_t i = 0; i < countof(rests); i++) {
        js_judge_young(rt, false);
        CHECK(rt->young_rest == rests[i] && rt->young_threshold == rt->malloc_state.malloc_size + JS_YOUNG_STEP);
        js_judge_young(rt, true);
        CHECK(rt->young_rest == rests[i]);
        for (int j = 1; j <= rests[i]; j++) {
            JS_RunGC(rt);
            CHECK(rt->young_threshold == rt->malloc_state.malloc_size + (j < rests[i] ? JS_YOUNG_STEP : rt->young_step));
        }
    }
    js_judge_young(rt, true);
    js_judge_young(rt, false);
    CHECK(rt->young_rest == 2);
    rt->young_rest = rt->young_failures = 0;
    give_room((size_t)8 << 20);
    js_judge_young(rt, false);
    CHECK(!rt->young_rest);
    JS_SetGCThreshold(rt, threshold);
    collect();
}

/// The room after a collection of everything is half of the heap, or twice of the forgotten layouts if that is more, and these ask for 4 MB at most.
static void the_room_follows_the_forgotten_layouts(void)
{
    size_t forgotten, half;
    collect();
    forgotten = rt->forgotten;
    half = rt->malloc_state.malloc_size / 2;
    CHECK(half < (size_t)3 << 20);
    rt->forgotten = 0;
    CHECK(js_room_after_collection(rt) == half);
    rt->forgotten = (size_t)3 << 19;
    CHECK(js_room_after_collection(rt) == (size_t)3 << 20);
    rt->forgotten = (size_t)64 << 20;
    CHECK(js_room_after_collection(rt) == (size_t)4 << 20);
    rt->forgotten = forgotten;
}

/// A learned layout holds its prototype, and that holds a body. The body dies with the layout and counts for nothing.
static void what_hangs_on_a_prototype_is_not_forgotten(void)
{
    size_t threshold = JS_GetGCThreshold(rt), before;
    collect();
    JS_SetGCThreshold(rt, (size_t)1 << 40);
    before = rt->malloc_state.malloc_size;
    js("{ const read = scope => scope.user + scope.route.length + scope.n; let sum = 0; for (let i = 0; i < 200; i++) { const scope = Object.create({ user: i, route: '/r', n: 1, body: new Array(10000).fill(i) }); scope.local = i; for (let k = 0; k < 3; k++) sum += read(scope); } globalThis.sum = sum; }");
#ifdef LOKMA_JIT
    CHECK(rt->malloc_state.malloc_size > before + ((size_t)2 << 20));
#endif
    collect();
    CHECK(rt->forgotten < (size_t)1 << 20);
    CHECK(rt->malloc_state.malloc_size < before + ((size_t)1 << 20));
    js("delete globalThis.sum");
    JS_SetGCThreshold(rt, threshold);
}

RUN_TESTS({ "prepare", prepare },
    { "a shape that comes again stays", a_shape_that_comes_again_stays },
    { "an object holds its shape for others", an_object_holds_its_shape_for_others },
    { "a kept shape is not changed", a_kept_shape_is_not_changed },
    { "a freed block is used again", a_freed_block_is_used_again },
    { "prepare cycles", prepare_cycles },
    { "young garbage goes without a full collection", young_garbage_goes_without_a_full_collection },
    { "old objects go with the young that held them", old_objects_go_with_the_young_that_held_them },
    { "a growing heap is collected in small steps", a_growing_heap_is_collected_in_small_steps },
#ifdef LOKMA_JIT
    { "what is learned again does not fill the room", what_is_learned_again_does_not_fill_the_room },
#endif
    { "a small heap has small collections", a_small_heap_has_small_collections },
    { "the engine by itself collects a small heap in small steps", the_engine_by_itself_collects_a_small_heap_in_small_steps },
    { "a quarter of garbage pays", a_quarter_of_garbage_pays },
    { "a small step that does not pay rests", a_small_step_that_does_not_pay_rests },
    { "the room follows the forgotten layouts", the_room_follows_the_forgotten_layouts },
    { "what hangs on a prototype is not forgotten", what_hangs_on_a_prototype_is_not_forgotten })
