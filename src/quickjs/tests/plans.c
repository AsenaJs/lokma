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

RUN_TESTS({ "the second list", the_second_list }, { "the mechanical list", the_mechanical_list }, { "a rehearsal takes its steps off the counter", a_rehearsal_takes_its_steps_off_the_counter })
