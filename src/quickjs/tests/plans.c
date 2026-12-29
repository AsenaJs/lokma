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

static uint64_t answers_so_far(void) { return 0; }
#include "plans/run.h"

/// Whether something may answer in the place of a function that has run often. So far this is the JIT with the answers that it remembers.
static void answer_for_functions(bool may)
{
#ifdef LOKMA_JIT
    t2_enabled = may;
    t2_calls_before = 1;
#endif
}

/// Runs a script in a realm of its own twice, once so that every function runs in the interpreter each time that it is called. Every line has to be the same.
static void same_answers(const char *name, const char *source, int part, int parts)
{
    for (run_index = 0; run_index < 2; run_index++) {
        JSContext *of = new_realm();
        JSValue global = JS_GetGlobalObject(of);
        JS_SetPropertyStr(of, global, "part", JS_NewInt32(of, part));
        JS_SetPropertyStr(of, global, "parts", JS_NewInt32(of, parts));
        JS_FreeValue(of, global);
        printed[run_index].length = silent.length = 0;
        answer_for_functions(run_index);
        JSValue ran = JS_Eval(of, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
        bool threw = JS_IsException(ran);
        if (threw) {
            JSValue error = JS_GetException(of);
            const char *text = JS_ToCString(of, error);
            printf("     %s threw %s\n", name, text);
            JS_FreeCString(of, text);
            JS_FreeValue(of, error);
        }
        CHECK(!threw);
        JS_FreeValue(of, ran);
        jobs();
        answer_for_functions(true);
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
            printf("     expected %.200s\n     came     %.200s\n", x, y);
    }
    CHECK(wrong == 0);
    printf("     %s: %d lines, %d wrong\n", name, lines, wrong);
}

static void the_second_list(void) { same_answers("cases.js", cases, 0, 1); }
static void the_attack(void) { same_answers("attack.js", attack, 0, 1); }
/// A build that collects at every allocation takes a small part of what is long.
#ifdef FORCE_GC_AT_MALLOC
#define ROUNDS "8"
#define PARTS 6007
#else
#define ROUNDS "120"
#define PARTS 97
#endif

/// The world changes at random between the calls. Each function has a twin beside it that says `arguments`, so nobody answers for it, and the script itself compares the two.
static void the_changing_world(void)
{
    static const char start[] = "globalThis.process = { argv: [0, 0, 7, " ROUNDS "], env: {} }; globalThis.console = { log: print };\n";
    char *source = malloc(sizeof(start) + sizeof(looks));
    strcpy(source, start);
    strcat(source, looks);
    same_answers("looks.js", source, 0, 1);
    CHECK(strstr(printed[1].text, "every answer is still true") != NULL);
    free(source);
}
/// All of the list takes minutes under a sanitizer. LOKMA_KINDS=<part>/<parts> takes another part than the one that is taken here.
static void the_mechanical_list(void)
{
    int part = 11, parts = PARTS;
    if (getenv("LOKMA_KINDS"))
        sscanf(getenv("LOKMA_KINDS"), "%d/%d", &part, &parts);
    same_answers("kinds.js", kinds, part, parts);
}
RUN_TESTS({ "the second list", the_second_list }, { "the attack", the_attack }, { "the changing world", the_changing_world }, { "the mechanical list", the_mechanical_list })
