#ifdef __linux__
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

#ifdef __linux__
static uint64_t answers_so_far(void) { return p_counts.answers; }
#include "plans/run.h"

/// Functions that need all that their plans ask. Elsewhere a passport may say more than somebody wanted to know, and to forget it is no mistake.
static const char needs[] = "const hot = function (f, ...args) { for (let i = 0; i < 7 + (arguments.length > 0); i++) f(...args); };"
    "class A { constructor() { this.a = { b: { c: 5 } }; } get none() {} } A.prototype.above = 1; const silent = Object.defineProperty({}, 'g', { set() {}, configurable: true });"
    "hot(o => o.a, { a: 1 }); hot(o => o.a.b.c, new A()); hot(o => o.above, new A()); hot(o => o.nowhere, new A()); hot(l => l[7], [1, 2]);"
    "hot((a, b) => ({ x: a, y: b }), 1, 2); hot(a => [a, 5], 1); hot(o => ({ p: o.q, r: [o.z, 7] }), { q: 2, z: 3 }); hot(o => { const { q, ...r } = o; return [r, q]; }, { q: 2, z: 3, n: 4 });"
    "hot(l => l[3] === undefined && l[4], ['x']); hot(o => o.g, silent); hot((k, o) => k in o, 'x', { a: 1 }); hot((o, t) => o instanceof t, new A(), A); hot(f => f.name, () => 1); hot((o, k) => o[k], { q: 1 }, 'q');";

/// Functions that look for a name up to `Object.prototype` and walk a list as well. To walk one excuses a lot (checker_asks_walking), but not that nobody has asked for the layout there.
static const char walks[] = "const hot = function (f, ...args) { for (let i = 0; i < 7 + (arguments.length > 0); i++) f(...args); }; Object.prototype.up = 1;"
    "hot((o, l) => { let n = o.up; for (const x of l) n += x; return n; }, { a: 1 }, [1, 2]); hot((o, l) => { let n = o.up; for (const x of l) n += x; return [n, o.a]; }, { a: 1 }, [1, 2]);"
    "hot((o, l) => [o.down, ...l], { a: 1 }, [1, 2]); hot(l => [...l, l.up], [1]); hot((o, l) => l.map(x => x + o.up), { a: 1 }, [1]); hot((o, l) => { for (const [i, x] of l.entries()) return [i, x, o.up]; }, { a: 1 }, [1]);";

#ifndef MOST_CHECKS
#define MOST_CHECKS 700
#endif
static bool is_on, is_busy, has_plants, forgets_prototypes;
/// How often the question for the layout of `Object.prototype` was forgotten on purpose, and how often somebody has seen it.
static int forgotten_prototypes, seen_prototypes;
static int planted[P_GIVE], noticed[P_GIVE];
/// Births that were made in a wrong way on purpose, and how many of them the comparison of probation has seen: two values exchanged, another layout, a list without its last element.
enum { WRONG_VALUES, WRONG_LAYOUT, WRONG_COUNT, WRONG_BIRTHS };
static int misborn[WRONG_BIRTHS], seen_misborn[WRONG_BIRTHS];

typedef struct Question {
    JSContext *ctx;
    JSValue function;
    JSValueConst this_obj;
    PPlan *plan;
} Question;

/// How many places a plan has read, and in how many of them a mark of the engine was taken for a value.
static int marked, trusted;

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
        checker_note((uintptr_t)strv(JS_VALUE_GET_STRING(v)), (size_t)JS_VALUE_GET_STRING(v)->len << JS_VALUE_GET_STRING(v)->is_wide_char, false, NULL);
}

/// The plan without its births: all that it asks, and then nothing. What is born would read layouts that nobody has asked for.
static PPlan *only_questions(PPlan *plan)
{
    PLine *lines = calloc(plan->line_count * 2 + 1, sizeof(PLine));
    int count = 0;

    while (plan->lines[count].op < P_BEAR) {
        lines[count] = plan->lines[count];
        count++;
    }
    for (int i = 0, asked = count; i < asked; i++)
        if (lines[i].op == P_COMPUTE)
            lines[count++] = (PLine){ P_DROP, 0, lines[i].to, 0, 0 };
    lines[count++] = (PLine){ P_GIVE, 0, 0, 0, 0 };
    plan->is_playing = true;
    PPlan *made = p_new_plan(rt, plan->argc, plan->slot_count, plan->held, plan->held_count, plan->passports, plan->passport_count, lines, count, plan->settled, plan->settled_count, NULL, 0);
    plan->is_playing = false;
    free(lines);
    CHECK(made != NULL);
    return made;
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

/// Puts a mark of the engine for a moment where a plan reads a value, one place after the other: a variable that is not there yet, a place to catch at, an exception. No plan may play with one.
/// The function has read the same memory and would have thrown, so nobody sees this by what was read.
static void marks_are_no_values(const Question *q, const JSValue *argv)
{
    static const int marks[] = { JS_TAG_UNINITIALIZED, JS_TAG_CATCH_OFFSET, JS_TAG_EXCEPTION };
    JSValue *s = slots_of(q, argv), given;

    for (int i = 0; i < q->plan->line_count; i++) {
        const PLine *line = &q->plan->lines[i];
        if (line->op != P_LOAD && line->op != P_BOUND && line->op != P_ITEM && line->op != P_CELL && line->op != P_MEMBER)
            continue;
        JSObject *p = JS_VALUE_GET_OBJ(s[line->a]);
        JSValue *place = line->op == P_LOAD ? &p->prop[line->b].u.value : line->op == P_BOUND ? p->prop[line->b].u.var_ref->pvalue : line->op == P_ITEM ? &p->u.array.u.values[line->b] : line->op == P_MEMBER ? p_member(p->u.map_state, line->b)
            : p->u.func.var_refs[line->b]->pvalue;
        const JSValue was = *place;
        for (size_t k = 0; k < countof(marks); k++) {
            *place = JS_MKVAL(marks[k], 0);
            marked++;
            if (p_replay(q->ctx, q->plan, q->function, q->this_obj, vc((JSValue *)argv), &given))
                trusted++;
        }
        *place = was;
    }
    free(s);
}

/// Makes one thing in another way than the function does and compares what comes out.
static void judge_wrong_birth(const Question *q, const JSValue *argv, JSValueConst given, int what)
{
    JSValue wrong;

    CHECK(p_replay(q->ctx, q->plan, q->function, q->this_obj, vc((JSValue *)argv), &wrong));
    misborn[what]++;
    seen_misborn[what] += !p_is_alike(q->ctx, given, wrong);
    JS_FreeValue(q->ctx, wrong);
}
static void births_go_wrong(const Question *q, const JSValue *argv, JSValueConst given)
{
    uint16_t *sources = (uint16_t *)q->plan->sources;

    for (int i = 0; i < q->plan->line_count; i++) {
        PLine *line = (PLine *)&q->plan->lines[i], was = *line;
        if (line->op != P_BEAR_OBJECT && line->op != P_BEAR_LIST)
            continue;
        const int count = line->op == P_BEAR_LIST ? line->a : q->plan->passports[line->a].shape->prop_count;
        if (count >= 2) {
            const uint16_t first = sources[line->b];
            sources[line->b] = sources[line->b + 1];
            sources[line->b + 1] = first;
            judge_wrong_birth(q, argv, given, WRONG_VALUES);
            sources[line->b + 1] = sources[line->b];
            sources[line->b] = first;
        }
        if (line->op == P_BEAR_LIST && count && !(sources[line->b + count - 1] & P_TAKES)) {
            line->a--;
            judge_wrong_birth(q, argv, given, WRONG_COUNT);
            *line = was;
        }
        for (int k = 0; line->op == P_BEAR_OBJECT && k < q->plan->passport_count; k++)
            if (k != was.a && q->plan->passports[k].word == q->plan->passports[was.a].word && q->plan->passports[k].shape->prop_count == count) {
                line->a = k;
                judge_wrong_birth(q, argv, given, WRONG_LAYOUT);
                *line = was;
            }
    }
}

/// The function itself and what the plan holds are the very same objects in each call.
static const Question *asked;
static bool is_known(const JSObject *p)
{
    bool knows = p == JS_VALUE_GET_OBJ(asked->function);
    for (int i = 0; i < asked->plan->held_count && !knows; i++)
        knows = JS_VALUE_GET_TAG(asked->plan->held[i]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(asked->plan->held[i]) == p;
    return knows;
}

static void plan_made(void *in, void *function, const void *this_obj, int argc, const void *argv, void *plan)
{
    Question q = { in, JS_MKPTR(JS_TAG_OBJECT, function), *(const JSValueConst *)this_obj, plan };

    if (!is_on || is_busy || checker_checks >= MOST_CHECKS)
        return;
    is_busy = true;
    q.ctx->rt->plans->is_shut = true;
    JSValue given = JS_UNDEFINED;
    CHECK(p_replay(q.ctx, q.plan, q.function, q.this_obj, vc((JSValue *)argv), &given));
    if (has_plants)
        births_go_wrong(&q, argv, given);
    q.plan = only_questions(plan);
    asked = &q;
    checker_run(in, function, q.this_obj, argc, argv, plan_holds, &q, given);
    marks_are_no_values(&q, argv);
    int found = checker_found, checks = checker_checks;
    checker_is_planted = true;
    for (int i = 0; i < q.plan->line_count && has_plants; i++) {
        PLine *line = (PLine *)&q.plan->lines[i], was = *line;
        if (!can_be_forgotten(&q, line, argv))
            continue;
        *line = (PLine){ P_KIND, P_OBJECT, line->a, 0, 0 };
        planted[was.op]++;
        noticed[was.op] += checker_run(in, function, q.this_obj, argc, argv, plan_holds, &q, given) != 0;
        *line = was;
    }
    for (int i = 0; i < q.plan->settled_count && forgets_prototypes; i++) {
        PLine *line = (PLine *)&q.plan->settled[i], was = *line;
        if (was.op != P_PASS || !p_is_same(q.plan->held[was.a], q.ctx->class_proto[JS_CLASS_OBJECT]))
            continue;
        *line = (PLine){ P_SAME, 1, was.a, was.a, 0 };
        forgotten_prototypes++;
        seen_prototypes += checker_run(in, function, q.this_obj, argc, argv, plan_holds, &q, given) != 0;
        *line = was;
    }
    JS_FreeValue(q.ctx, given);
    p_free_plan(rt, q.plan);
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
    p_refusals = p_tries = P_MOST_TRIES;
    p_is_strict = false;
    checker_found = checker_kept = checker_checks = 0;
    printed[0].length = silent.length = 0;
    JSContext *of = new_realm();
    JSValue global = JS_GetGlobalObject(of);
    JS_SetPropertyStr(of, global, "part", JS_NewInt32(of, 5));
    JS_SetPropertyStr(of, global, "parts", JS_NewInt32(of, parts));
    JS_FreeValue(of, JS_Eval(of, "globalThis.console = { log: print };", 36, "before.js", JS_EVAL_TYPE_GLOBAL));
    JS_FreeValue(of, global);
    is_on = true;
    checker_knows = is_known;
    CHECK(ran_to_its_end(of, source, name));
    is_on = false;
    p_setting = 0;
    while (realm_count)
        lk_context_destroy(realms[--realm_count]);
    lk_context_destroy(of);
    CHECK(checker_checks >= (forgets_prototypes ? 5 : 10));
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
    printf("     a mark of the engine in %d places, taken for a value in %d\n", marked, trusted);
    CHECK(marked > 500 && trusted == 0);
}
static void what_is_forgotten_is_found(void)
{
    has_plants = true;
    look_beside("needs", needs, 1);
    has_plants = false;
    forgets_prototypes = true;
    look_beside("walks", walks, 1);
    forgets_prototypes = false;
    printf("     a forgotten Object.prototype beside a walk: found %d of %d\n", seen_prototypes, forgotten_prototypes);
    CHECK(forgotten_prototypes >= 5 && seen_prototypes == forgotten_prototypes);
    static const PLineOp ops[] = { P_PASS, P_COUNT, P_GETTER };
    static const char *const names[] = { "passport", "count of a list", "getter" };
    for (size_t i = 0; i < countof(ops); i++) {
        printf("     a forgotten %s: found %d of %d\n", names[i], noticed[ops[i]], planted[ops[i]]);
        CHECK(planted[ops[i]] && noticed[ops[i]] == planted[ops[i]]);
    }
    static const char *const births[] = { "values exchanged", "another layout", "a list too short" };
    for (int i = 0; i < WRONG_BIRTHS; i++) {
        printf("     born with %s: seen %d of %d\n", births[i], seen_misborn[i], misborn[i]);
        CHECK(misborn[i] && seen_misborn[i] == misborn[i]);
    }
}

RUN_TESTS({ "plans ask for all that is read", plans_ask_for_all_that_is_read }, { "what is forgotten is found", what_is_forgotten_is_found })
#else
int main(void)
{
    printf("nothing is checked here: only the linker of Linux puts the reports of the address sanitizer into other hands\n");
    return 0;
}
#endif
