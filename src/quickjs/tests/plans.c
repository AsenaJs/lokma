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
static const char attack[] = {
#embed "plans/attack.js"
    , 0
};
static const char kinds[] = {
#embed "plans/kinds.js"
    , 0
};
static const char looks[] = {
#embed "jit/looks.js"
    , 0
};

static uint64_t answers_so_far(void) { return p_counts.answers; }
#include "plans/run.h"

/// Runs a script in a realm of its own, once without plans and once with them. Every line has to be the same. With `probation` the function runs beside the first
/// answers of a plan, without it a plan answers alone from the start, which hides nothing.
/// With the JIT its remembered answers are asked first, so a silence there says nothing.
static void same_with_plans(const char *name, const char *source, int part, int parts, uint32_t probation, bool has_plans)
{
    for (run_index = 0; run_index < 2; run_index++) {
        JSContext *of = new_realm();
        JSValue global = JS_GetGlobalObject(of);
        JS_SetPropertyStr(of, global, "part", JS_NewInt32(of, part));
        JS_SetPropertyStr(of, global, "parts", JS_NewInt32(of, parts));
        JS_FreeValue(of, global);
        printed[run_index].length = silent.length = 0;
        p_setting = run_index;
        p_calls_before = 2;
        p_refusals = P_MOST_TRIES;
        p_probation = probation;
        memset(&p_counts, 0, sizeof(p_counts));
        CHECK(ran_to_its_end(of, source, name));
        p_setting = 0;
        while (realm_count)
            lk_context_destroy(realms[--realm_count]);
        lk_context_destroy(of);
    }
    int wrong = 0, lines = 0;
    char *a = printed[0].text, *b = printed[1].text;
    CHECK(printed[0].length > 0 && printed[0].length == printed[1].length);
    for (char *x = strtok_r(a, "\n", &a), *y = strtok_r(b, "\n", &b); x && y; x = strtok_r(NULL, "\n", &a), y = strtok_r(NULL, "\n", &b)) {
        lines++;
        if (strcmp(x, y) && wrong++ < 40)
            printf("     without plans %.200s\n     with plans    %.200s\n", x, y);
    }
    CHECK(wrong == 0);
    CHECK(!has_plans || p_counts.answers > 0);
    CHECK(p_counts.differ == 0);
#ifndef LOKMA_JIT
    CHECK(!silent.length);
    if (silent.length)
        printf("     no plan has answered in %s", silent.text);
#endif
    printf("     %s, probation %u: %d lines, %d wrong. %llu rehearsals, %llu plans, %llu answers, %llu misses, %llu compared, %llu differ\n", name, probation, lines, wrong, (long long)p_counts.rehearsals,
        (long long)p_counts.plans, (long long)p_counts.answers, (long long)p_counts.misses, (long long)p_counts.compared, (long long)p_counts.differ);
}

static void the_second_list(void)
{
    same_with_plans("cases.js", cases, 0, 1, 0, true);
    same_with_plans("cases.js", cases, 0, 1, 4, true);
}
static void the_attack(void)
{
    same_with_plans("attack.js", attack, 0, 1, 0, true);
    same_with_plans("attack.js", attack, 0, 1, 4, true);
}
/// A build that collects at every allocation takes a small part of what is long.
#ifdef FORCE_GC_AT_MALLOC
#define ROUNDS "8"
#define PARTS 6007
#else
#define ROUNDS "120"
#define PARTS 97
#endif

/// The world changes at random between the calls. Each function has a twin beside it that says `arguments` and so never gets a plan, and the script itself compares the two.
static void the_changing_world(void)
{
    static const char start[] = "globalThis.process = { argv: [0, 0, 7, " ROUNDS "], env: {} }; globalThis.console = { log: print };\n";
    char *source = malloc(sizeof(start) + sizeof(looks));
    strcpy(source, start);
    strcat(source, looks);
    same_with_plans("looks.js", source, 0, 1, 0, true);
    CHECK(strstr(printed[1].text, "every answer is still true") != NULL);
    free(source);
}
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

RUN_TESTS({ "the second list", the_second_list }, { "the attack", the_attack }, { "the changing world", the_changing_world }, { "the mechanical list", the_mechanical_list },
    { "a rehearsal takes its steps off the counter", a_rehearsal_takes_its_steps_off_the_counter })
