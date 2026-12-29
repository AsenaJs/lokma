#if defined(__linux__) && !defined(FORCE_GC_AT_MALLOC)
#define P_COUNTS
static void plan_made(void *in, void *function, const void *this_obj, int argc, const void *argv, void *plan);
#define P_PLAN_MADE(ctx, function, this_obj, argc, argv, plan) plan_made(ctx, function, &(this_obj), argc, argv, plan)
#include "checker.h"
#else
#include "harness.h"
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char ordinary[] = {
#embed "checker/ordinary.js"
    , 0
};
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

#if defined(__linux__) && !defined(FORCE_GC_AT_MALLOC)
static uint64_t answers_so_far(void) { return p_counts.answers; }
#include "plans/run.h"

/// Functions that need all that their plans ask. Elsewhere a passport may say more than somebody wanted to know, and to forget it is no mistake.
static const char needs[] = "const hot = (f, ...args) => { for (let i = 0; i < 8; i++) f(...args); };"
    "class A { constructor() { this.a = { b: { c: 5 } }; } get none() {} } A.prototype.above = 1; const silent = Object.defineProperty({}, 'g', { set() {}, configurable: true });"
    "hot(o => o.a, { a: 1 }); hot(o => o.a.b.c, new A()); hot(o => o.above, new A()); hot(o => o.nowhere, new A()); hot(l => l[7], [1, 2]);"
    "hot(l => l[3] === undefined && l[4], ['x']); hot(o => o.g, silent); hot((k, o) => k in o, 'x', { a: 1 }); hot((o, t) => o instanceof t, new A(), A); hot(f => f.name, () => 1); hot((o, k) => o[k], { q: 1 }, 'q');";

#ifndef MOST_CHECKS
#define MOST_CHECKS 700
#endif
static bool is_on, is_busy, has_plants;
static int planted[P_GIVE], noticed[P_GIVE];

typedef struct Question {
    JSContext *ctx;
    JSValue function;
    JSValueConst this_obj;
    PPlan *plan;
} Question;

/// What lies in the slots of a plan, as far as it was there before the call.
static CHECKER_QUIET JSValue *slots_of(const Question *q, const JSValue *argv)
{
    const PHeld held = { q->plan->held, q->plan->passports };
    JSValue *s = calloc(q->plan->slot_count, sizeof(JSValue));

    s[0] = q->function;
    s[1] = unsafe_unconst(q->this_obj);
    for (int i = 0; i < q->plan->argc; i++)
        s[2 + i] = argv[i];
    for (int i = 0; i < q->plan->line_count; i++)
        if (q->plan->lines[i].op >= P_FILLS && q->plan->lines[i].op < P_COMPUTE)
            p_fill(q->ctx, held, q->plan->lines[i].op, &q->plan->lines[i], s);
    return s;
}

/// Two texts that lie at the same place are not read to compare them, although that is what is asked.
static CHECKER_QUIET void read_text(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING)
        checker_note((uintptr_t)(JS_VALUE_GET_STRING(v) + 1), (size_t)JS_VALUE_GET_STRING(v)->len << JS_VALUE_GET_STRING(v)->is_wide_char, false, NULL);
}

/// Goes through a plan as a call does. Nothing is born in it, so letting its answer go changes nothing.
static no_inline bool plan_holds(const void *answer, int argc, const JSValue *argv)
{
    const Question *q = answer;
    JSValue given, *s = slots_of(q, argv);

    for (int i = 0; i < q->plan->line_count; i++) {
        const PLine *line = &q->plan->lines[i];
        if (line->op == P_TEXT || line->op == P_COMPARE)
            read_text(s[line->a]);
        if (line->op == P_COMPARE)
            read_text(s[line->b]);
    }
    free(s);
    if (!p_replay(q->ctx, q->plan, q->function, q->this_obj, vc((JSValue *)argv), &given))
        return false;
    JS_FreeValue(q->ctx, given);
    return true;
}

/// Whether memory stays that nobody has read if this question is not asked. Not for questions about a value that was read already: whoever has asked too little of one is
/// found by the mechanical list. And not if the plan has met the same object on another way and asks there.
static bool can_be_forgotten(const Question *q, const PLine *line, const JSValue *argv)
{
    JSValue *s = slots_of(q, argv);
    int asked = 0;

    for (int i = 0; i < q->plan->line_count; i++)
        asked += q->plan->lines[i].op == line->op && p_is_same(s[q->plan->lines[i].a], s[line->a]);
    free(s);
    return asked == 1 && (line->op == P_PASS || line->op == P_COUNT || line->op == P_GETTER);
}

static void plan_made(void *in, void *function, const void *this_obj, int argc, const void *argv, void *plan)
{
    Question q = { in, JS_MKPTR(JS_TAG_OBJECT, function), *(const JSValueConst *)this_obj, plan };

    if (!is_on || is_busy || checker_checks >= MOST_CHECKS)
        return;
    is_busy = true;
    q.ctx->rt->plans->is_shut = true;
    checker_run(in, function, q.this_obj, argc, argv, plan_holds, &q);
    int found = checker_found, checks = checker_checks;
    checker_is_planted = true;
    for (int i = 0; i < q.plan->line_count && has_plants; i++) {
        PLine *line = (PLine *)&q.plan->lines[i], was = *line;
        if (!can_be_forgotten(&q, line, argv))
            continue;
        *line = (PLine){ P_KIND, P_OBJECT, line->a, 0, 0 };
        planted[was.op]++;
        noticed[was.op] += checker_run(in, function, q.this_obj, argc, argv, plan_holds, &q) != 0;
        *line = was;
    }
    checker_is_planted = false;
    checker_found = found;
    checker_checks = checks;
    q.ctx->rt->plans->is_shut = false;
    is_busy = false;
}

static void look_beside(const char *name, const char *source, int parts)
{
    checker_begin();
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    p_setting = 1;
    p_calls_before = 2;
    checker_found = checker_kept = checker_checks = 0;
    printed[0].length = silent.length = 0;
    JSContext *of = new_realm();
    JSValue global = JS_GetGlobalObject(of);
    JS_SetPropertyStr(of, global, "part", JS_NewInt32(of, 5));
    JS_SetPropertyStr(of, global, "parts", JS_NewInt32(of, parts));
    JS_FreeValue(of, JS_Eval(of, "globalThis.console = { log: print };", 36, "before.js", JS_EVAL_TYPE_GLOBAL));
    JS_FreeValue(of, global);
    is_on = true;
    JSValue ran = JS_Eval(of, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
    is_on = false;
    p_setting = 0;
    CHECK(!JS_IsException(ran));
    JS_FreeValue(of, ran);
    jobs();
    while (realm_count)
        lk_context_destroy(realms[--realm_count]);
    lk_context_destroy(of);
    CHECK(checker_checks >= 10);
    CHECK(checker_found == 0);
    CHECK(checker_lost == 0);
    for (int i = 0; i < checker_kept; i++)
        printf("     %s\n", checker_findings[i].text);
    printf("     %s: %d plans\n", name, checker_checks);
}

static void plans_ask_for_all_that_is_read(void)
{
    look_beside("ordinary.js", ordinary, 1);
    look_beside("cases.js", cases, 1);
    look_beside("attack.js", attack, 1);
    look_beside("kinds.js", kinds, 199);
}
static void what_is_forgotten_is_found(void)
{
    has_plants = true;
    look_beside("needs", needs, 1);
    has_plants = false;
    static const PLineOp ops[] = { P_PASS, P_COUNT, P_GETTER };
    static const char *const names[] = { "passport", "count of a list", "getter" };
    for (size_t i = 0; i < countof(ops); i++) {
        printf("     a forgotten %s: found %d of %d\n", names[i], noticed[ops[i]], planted[ops[i]]);
        CHECK(planted[ops[i]] && noticed[ops[i]] == planted[ops[i]]);
    }
}
#else
/// Another linker cannot put the reports of the address sanitizer into other hands, and a build that collects at every allocation has nothing to add here.
static void plans_ask_for_all_that_is_read(void) {}
static void what_is_forgotten_is_found(void) {}
#endif

RUN_TESTS({ "plans ask for all that is read", plans_ask_for_all_that_is_read }, { "what is forgotten is found", what_is_forgotten_is_found })
