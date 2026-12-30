#define P_COUNTS
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char cases[] = {
#embed "plans/cases.js"
    , 0
};
static const char kinds[] = {
#embed "plans/kinds.js"
    , 0
};

#include "plans/same.h"

static void the_second_list(void)
{
    same_with_plans("cases.js", cases, 0, 1, 0, true);
    same_with_plans("cases.js", cases, 0, 1, 4, true);
}
/// A build that collects at every allocation takes a small part of what is long.
#ifdef FORCE_GC_AT_MALLOC
#define PARTS 6007
#else
#define PARTS 97
#endif

/// All of the list takes minutes under a sanitizer. LOKMA_KINDS=<part>/<parts> takes another part than the one that is taken here.
static void the_mechanical_list(void)
{
    int part = 11, parts = PARTS;
    if (getenv("LOKMA_KINDS"))
        sscanf(getenv("LOKMA_KINDS"), "%d/%d", &part, &parts);
    same_with_plans("kinds.js", kinds, part, parts, 0, true);
}
/// A time limit is asked as often as without plans, also while a function is rehearsed.
static void a_rehearsal_takes_its_steps_off_the_counter(void)
{
    js("globalThis.f = function (x) { let n = 0; for (let i = 0; i < 300; i++) n += i; return n + x; }; undefined");
    JSValue function = lk_decode(js("f")), one = js_int32(1);
    const char *why;
    if (!rt->plans)
        p_open_plans(rt, JS_VALUE_GET_OBJ(function)->u.func.function_bytecode);
    ctx->interrupt_counter = 10000;
    PPlan *made = p_rehearse(ctx, function, JS_UNDEFINED, 1, vc(&one), &why);
    CHECK(made != NULL);
    CHECK(ctx->interrupt_counter < 10000 - 300 * 5);
    if (made)
        p_free_plan(rt, made);
}
static int desk_count;
static void *(*malloc_uncounted)(void *opaque, size_t size);
static void *malloc_counting_desks(void *opaque, size_t size)
{
    desk_count += size >= sizeof(PDesk);
    return malloc_uncounted(opaque, size);
}
/// A desk has hundreds of kilobytes, and a program that warms up rehearses hundreds of times.
static void rehearsals_share_a_desk_until_a_collection(void)
{
    static const char warm[] = "for (let i = 0; i < 30; i++) { const f = new Function('x', 'return x.a + ' + i), o = { a: 1 }; f(o); f(o); f(o); }";
    JS_RunGC(rt);
    malloc_uncounted = rt->mf.js_malloc;
    rt->mf.js_malloc = malloc_counting_desks;
    JS_SetGCThreshold(rt, -1);
    desk_count = 0;
    memset(&p_counts, 0, sizeof(p_counts));
    p_setting = 1;
    p_calls_before = 2;
    p_is_strict = false;
    const size_t size = rt->malloc_state.malloc_size;
    js(warm);
    CHECK(p_counts.rehearsals >= 30);
    CHECK(rt->malloc_state.malloc_size < size + sizeof(PDesk));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(desk_count == 1);
#endif
    JS_RunGC(rt);
    CHECK(!rt->plans->desk);
    js(warm);
    p_setting = 0;
    CHECK(rt->plans->desk != NULL);
    rt->mf.js_malloc = malloc_uncounted;
}

RUN_TESTS({ "the second list", the_second_list }, { "the mechanical list", the_mechanical_list }, { "a rehearsal takes its steps off the counter", a_rehearsal_takes_its_steps_off_the_counter },
    { "rehearsals share a desk until a collection", rehearsals_share_a_desk_until_a_collection })
