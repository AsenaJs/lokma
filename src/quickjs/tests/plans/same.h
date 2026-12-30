/// Runs the same script without plans and with them, for ../plans.c and ../plans_attack.c.
static uint64_t answers_so_far(void) { return p_counts.answers; }
#include "run.h"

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
        p_refusals = p_tries = P_MOST_TRIES;
        p_is_strict = false;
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
