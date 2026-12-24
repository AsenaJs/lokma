static int short_deaths;
#define JS_ON_SHORT_DEATH() (short_deaths++)
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSClassID mark_class;
static int order[4096], died;

static void mark_finalizer(JSRuntime *of, JSValueConst value)
{
    order[died++ % countof(order)] = (int)(intptr_t)JS_GetOpaque(value, mark_class);
}

/// `mark(n)`: an object of the host that writes its number down when it dies.
static JSValue new_mark(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue value = JS_NewObjectProtoClass(of, JS_NULL, mark_class);
    int number = 0;
    JS_ToInt32(of, &number, argv[0]);
    JS_SetOpaque(value, (void *)(intptr_t)number);
    return value;
}

/// `lets(f)`: calls the function twice and lets go of what the second call gives. The first one keeps the layouts alive. Says how many blocks
/// and bytes that has given back, how many objects of the host died and how many objects ended in the short way.
static size_t gone_blocks, gone_bytes;
static int gone_marks, gone_short;
static JSValue lets_go(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue sample = JS_Call(of, argv[0], JS_UNDEFINED, 0, NULL);
    JSValue made = JS_Call(of, argv[0], JS_UNDEFINED, 0, NULL);
    CHECK(!JS_IsException(sample) && !JS_IsException(made));
    died = short_deaths = 0;
    JSRuntime *all = JS_GetRuntime(of);
    size_t blocks = all->malloc_state.malloc_count, bytes = all->malloc_state.malloc_size;
    CHECK(all->gc_phase == JS_GC_PHASE_NONE);
    JS_FreeValue(of, made);
    CHECK(all->gc_phase == JS_GC_PHASE_NONE && list_empty(&all->gc_zero_ref_count_list));
    gone_blocks = blocks - all->malloc_state.malloc_count;
    gone_bytes = bytes - all->malloc_state.malloc_size;
    gone_marks = died;
    gone_short = short_deaths;
    JS_FreeValue(of, sample);
    return JS_UNDEFINED;
}

static void hear_nothing(JSRuntime *of, void *ptr) {}

static void prepare(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_NewClassID(rt, &mark_class);
    JS_NewClass(rt, mark_class, &(JSClassDef){ .class_name = "Mark", .finalizer = mark_finalizer });
    JS_SetPropertyStr(ctx, global, "mark", JS_NewCFunction(ctx, new_mark, "mark", 1));
    JS_SetPropertyStr(ctx, global, "lets", JS_NewCFunction(ctx, lets_go, "lets", 1));
    JS_FreeValue(ctx, global);
}

/// The last two begin with an object that needs more than letting go, so nothing of them ends in the short way.
enum { LONG_ONES = 2 };
static const char *const families[] = {
    "() => ({ a: 1, b: 'x' })",
    "() => []",
    "() => [1, 'text' + Math.random(), [2, [3, { a: [] }]]]",
    "() => ({ a: { b: { c: [{ d: 1 }, { e: 2 }] } }, f: [[], [], {}] })",
    "() => ({ a: mark(1), b: [mark(2), { c: mark(3) }, mark(4)], d: mark(5) })",
    "() => [mark(1), [mark(2), [mark(3), mark(4)], mark(5)], { a: mark(6), b: { c: mark(7) } }, mark(8)]",
    "() => { const shared = { m: mark(1) }; return [shared, { shared }, [shared, mark(2)], mark(3)]; }",
    "() => ({ a: () => 1, b: [mark(1)], c: { d: mark(2) } })",
    "() => ({ a: [mark(1)], c: { get b() { return 1; }, d: mark(2), e: [mark(3)] }, f: { g: mark(4) } })",
    "() => { const o = { m: mark(1) }; for (let i = 0; i < 40; i++) o['name' + i] = [i, mark(i + 2)]; return [o, { m: mark(99) }]; }",
    "() => { const seen = { m: mark(1) }; globalThis.weak = new WeakRef(seen); return [mark(2), [seen], mark(3)]; }",
    "() => { const key = { m: mark(1) }; globalThis.map.set(key, [mark(2)]); return { a: mark(3), key, b: mark(4) }; }",
    "() => [Symbol('a'), 10n ** 40n, 'a'.repeat(9) + Math.random(), ('left' + Math.random()) + ('right' + Math.random()).repeat(40), new Map([[1, mark(1)]]), new Date(0), /x/g, mark(2)]",
    "() => { const s = Symbol('s'); globalThis.map.set(s, [mark(1)]); return { a: mark(2), s, b: [mark(3)] }; }",
    "() => { const s = Symbol('s'), shared = [mark(1)]; globalThis.map.set(s, { shared, m: mark(2), n: [mark(3), mark(4)] }); return [shared, mark(5), s, mark(6), [s, mark(7)]]; }",
    "() => { const list = []; list.length = 5; list[7] = mark(1); return [list, [, mark(2), , mark(3)]]; }",
    "() => { let all = null; for (let i = 0; i < 3000; i++) all = i % 2 ? [all] : { all }; return all; }",
    "() => Array.from({ length: 700 }, (_, i) => ({ i, m: i % 90 ? 0 : mark(i) }))",
    "() => { class A { x = mark(1); y = [mark(2)]; } class B extends A { z = { w: mark(3) }; } return [new B(), new A(), new B()]; }",
    "() => { const once = Object.create({ up: mark(1) }); once['only' + Math.random()] = [mark(2)]; return { once, b: mark(3) }; }",
    "() => ({ a: [mark(1)], get b() { return 1; }, c: { d: mark(2) } })",
    "() => Object.freeze([Object.freeze({ a: mark(1) }), Object.seal([mark(2)])])",
};

/// A listener for freed blocks sends every death the long way. Both ways end the same objects in the same order and give the same back.
static void both_ways_are_the_same(void)
{
    prepare();
    js("globalThis.map = new WeakMap(); undefined");
    for (size_t i = 0; i < countof(families); i++) {
        static char code[4096];
        int count[2] = { 0, 0 };
        static int seen[2][countof(order)];
        size_t blocks[2], bytes[2];
        snprintf(code, sizeof code, "lets(%s); undefined", families[i]);
        for (int turn = 0; turn < 4; turn++) {
            JS_SetFreeHook(rt, turn % 2 ? hear_nothing : NULL);
            js(code);
            CHECK(!JS_HasException(ctx));
            count[turn % 2] = gone_marks;
            CHECK((gone_short > 0) == (turn % 2 == 0 && i < countof(families) - LONG_ONES));
            blocks[turn % 2] = gone_blocks;
            bytes[turn % 2] = gone_bytes;
        }
        JS_SetFreeHook(rt, NULL);
        bool is_same = count[0] == count[1] && !memcmp(seen[0], seen[1], sizeof(int) * min_int(count[0], countof(order))) && blocks[0] == blocks[1];
        CHECK(is_same);
        CHECK(strstr(families[i], "random") || bytes[0] == bytes[1]);
        if (!is_same)
            printf("     %s\n", families[i]);
    }
    js("globalThis.map = undefined; globalThis.weak = undefined; undefined");
}

/// What was made and let go of is gone to the last byte, also when the lists of blocks are full.
static void nothing_is_left(void)
{
    static const char code[] = "for (let turn = 0; turn < 3; turn++) { let all = []; for (let i = 0; i < 5000; i++) all.push({ i, list: [i, [i]], text: 'number ' + i }); all = null; }";
    js(code);
    JS_RunGC(rt);
    size_t blocks = rt->malloc_state.malloc_count, bytes = rt->malloc_state.malloc_size;
    for (int i = 0; i < 3; i++) {
        js(code);
        JS_RunGC(rt);
        CHECK(rt->malloc_state.malloc_count == blocks && rt->malloc_state.malloc_size == bytes);
    }
}

/// The birth out of a list of blocks asks for a collection where js_trigger_gc() would, and fails where js_malloc() would.
static void a_birth_asks_what_it_asked_before(void)
{
#ifndef FORCE_GC_AT_MALLOC
    size_t threshold = JS_GetGCThreshold(rt);
    JS_FreeValue(ctx, JS_NewObject(ctx));
    for (int young = 0; young < 2; young++) {
        JS_RunGC(rt);
        js("globalThis.ring = () => { const a = {}, b = { a }; a.b = b; }; for (let i = 0; i < 100; i++) ring(); undefined");
        size_t blocks = rt->malloc_state.malloc_count;
        rt->malloc_gc_threshold = young ? rt->malloc_state.malloc_size + (64 << 20) : 1;
        rt->young_threshold = young ? 1 : SIZE_MAX;
        JS_FreeValue(ctx, JS_NewObject(ctx));
        CHECK(rt->malloc_state.malloc_count < blocks - 150);
    }
    JS_SetGCThreshold(rt, threshold);
#endif
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (256 << 10));
    CHECK(holds("(() => { const kept = []; try { for (;;) kept.push({ a: {}, b: [] }); } catch (error) { return kept.length > 100; } })()"));
    JS_SetMemoryLimit(rt, 0);
    CHECK(holds("[{ a: 1 }, [2]].length === 2"));
}

RUN_TESTS(
    { "both ways are the same", both_ways_are_the_same },
    { "nothing is left", nothing_is_left },
    { "a birth asks what it asked before", a_birth_asks_what_it_asked_before }
)
