#define P_COUNTS
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Gives the function `f` one plan that was written by hand, and says it is right for any call with one argument: it gives back the held value.
static JSPlans *plan_that_gives(const char *held, uint32_t probation)
{
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(lk_decode(js("f")))->u.func.function_bytecode;
    JSValue value = lk_decode(js(held));
    const PLine lines[] = { { P_LET, 0, 0, 0, 3 }, { P_GIVE, 0, 3, 0, 0 } };

    p_setting = 0;
    if (!b->plans)
        p_open_plans(rt, b);
    b->plans->is_given_up = false;
    b->plan_calls = 0;
    p_let_go(rt, b->plans);
    PPlan *made = p_new_plan(rt, 1, 4, &value, 1, NULL, 0, lines, countof(lines), NULL, 0, NULL, 0);
    made->on_probation = p_probation = probation;
    b->plans->first = made;
    b->plans->count = 1;
#ifdef LOKMA_JIT
    if (b->t2)
        b->t2->small_frame = false;
#endif
    memset(&p_counts, 0, sizeof(p_counts));
    return b->plans;
}

/// On probation the function has the last word, and one difference is the end of all its plans.
static void a_wrong_plan_is_caught(void)
{
    js("globalThis.f = function (x) { return x + 1; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    CHECK(holds("f(1) === 5 && f(4) === 5"));
    CHECK(p_counts.answers == 2 && p_counts.compared == 0);
    plans = plan_that_gives("5", 4);
    CHECK(holds("f(4) === 5"));
    CHECK(p_counts.compared == 1 && p_counts.differ == 0 && !plans->is_given_up);
    CHECK(holds("f(1) === 2"));
    CHECK(p_counts.compared == 2 && p_counts.differ == 1 && plans->is_given_up && !plans->first);
    CHECK(holds("f(1) === 2 && f(7) === 8"));
}

/// What differs, although it looks nearly the same.
static void each_difference_is_one(void)
{
    static const struct {
        const char *body, *held;
        bool is_same;
    } pairs[] = {
        { "0", "-0", false }, { "-0", "-0", true }, { "NaN", "NaN", true }, { "1", "1", true }, { "1", "'1'", false }, { "null", "undefined", false }, { "'a' + String('b')", "'ab'", true },
        { "'ab'", "'ac'", false }, { "({})", "({})", false }, { "globalThis", "globalThis", true }, { "1n", "1", false }, { "(() => { throw 1; })()", "undefined", false }, { "true", "1", false },
    };
    for (size_t i = 0; i < countof(pairs); i++) {
        char source[200];
        snprintf(source, sizeof(source), "globalThis.f = function (x) { return %s; }; undefined", pairs[i].body);
        js(source);
        JSPlans *plans = plan_that_gives(pairs[i].held, 4);
        js("try { f(1) } catch {}; undefined");
        CHECK(p_counts.compared == 1);
        if (plans->is_given_up == pairs[i].is_same) {
            CHECK(!"the comparison is wrong");
            printf("     %s and %s\n", pairs[i].body, pairs[i].held);
        }
    }
}

/// Values that are no new objects are compared without memory, so that a lack of it is no difference.
static void simple_values_need_no_memory(void)
{
    const size_t limit = rt->malloc_state.malloc_limit;
    JSValue old = lk_decode(js("globalThis"));
    rt->malloc_state.malloc_limit = 1;
    CHECK(p_is_alike(ctx, js_int32(5), js_int32(5)) && !p_is_alike(ctx, js_int32(5), js_int32(6)) && p_is_alike(ctx, old, old) && !p_is_alike(ctx, old, JS_NULL));
    rt->malloc_state.malloc_limit = limit;
}

/// A plan of one function is asked in place of another one that gives something else. What is new has to be alike in all that can be seen of it.
static void what_is_born_is_compared_as_a_whole(void)
{
    static const struct {
        const char *plan, *body;
        bool is_same;
    } pairs[] = {
        { "{ a: 1, b: 'x' }", "{ a: 1, b: 'x' }", true }, { "{ a: 1, b: 'x' }", "{ b: 'x', a: 1 }", false }, { "{ a: 1, b: 'x' }", "{ a: 1, b: 'y' }", false }, { "{ a: 1 }", "{ a: 1, b: undefined }", false },
        { "{ a: 0 }", "{ a: -0 }", false }, { "{ a: 1 }", "Object.freeze({ a: 1 })", false }, { "{ a: 1 }", "Object.preventExtensions({ a: 1 })", false }, { "{ a: 1 }", "{ __proto__: null, a: 1 }", false },
        { "{ a: 1 }", "{ get a() { return 1; } }", false }, { "{ a: 1 }", "Object.defineProperty({ a: 1 }, 'a', { enumerable: false })", false }, { "{}", "[]", false }, { "{}", "() => 1", false }, { "{}", "new Date(0)", false },
        { "[1, 'b']", "[1, 'b']", true }, { "[1, 'b']", "[1, 'b', 3]", false }, { "[1, 'b']", "[1, 'c']", false }, { "[1, undefined]", "[1, , ]", false }, { "[]", "new (class extends Array {})()", false },
        { "[1]", "Object.assign([1], { q: 1 })", false }, { "[[1], [1]]", "[[1], [1]]", true }, { "[[1], [1]]", "(l => [l, l])([1])", false }, { "(l => [l, l])([1])", "[[1], [1]]", false }, { "(l => [l, l])([1])", "(l => [l, l])([1])", true },
        { "((k, l) => [k, l, k, l])([1], [1])", "((k, l) => [k, l, l, k])([1], [1])", false }, { "((k, l) => [k, l, k])([1], [1])", "((k, l) => [k, l, l])([1], [1])", false }, { "[[[1]]]", "[[[2]]]", false },
        { "{ a: 1 }", "old", false }, { "{ q: { a: 1 } }", "{ q: old }", false }, { "{ q: old }", "{ q: old }", true }, { "{ q: old }", "{ q: { a: 1 } }", false }, { "{ q: old }", "{ q: twin }", false },
        { "{ a: 1 }", "keep({ a: 1 })", false }, { "{ q: [2] }", "{ q: keep([2]) }", false }, { "{ a: 1 }", "(o => (kept.push(new WeakRef(o)), o))({ a: 1 })", false }, { "{ a: 1 }", "(o => (Object.create(o), o))({ a: 1 })", false },
        { "{ a: 1 }", "5", false }, { "[]", "null", false },
    };
    js("globalThis.old = { a: 1 }; globalThis.twin = { a: 1 }; globalThis.kept = []; globalThis.keep = o => (kept.push(o), o); undefined");
    for (size_t i = 0; i < countof(pairs); i++) {
        char source[400];
        const char *why;
        snprintf(source, sizeof(source), "globalThis.f = function (x) { return (%s); }; globalThis.g = function (x) { return (%s); }; undefined", pairs[i].body, pairs[i].plan);
        js(source);
        JSPlans *plans = plan_that_gives("5", 4);
        p_let_go(rt, plans);
        JSValue argument = js_int32(1);
        PPlan *made = p_rehearse(ctx, lk_decode(js("g")), JS_UNDEFINED, 1, vc(&argument), &why);
        CHECK(made != NULL);
        made->on_probation = 4;
        plans->first = made;
        plans->count = 1;
        js("f(1); undefined");
        CHECK(p_counts.compared == 1);
        if (plans->is_given_up == pairs[i].is_same) {
            CHECK(!"the comparison is wrong");
            printf("     %s and %s\n", pairs[i].plan, pairs[i].body);
        }
    }
    js("kept = 0; undefined");
}

/// The preamble: whoever calls in another way gets the function.
static void other_calls_get_the_function(void)
{
    js("globalThis.f = function (x) { return new.target ? { made: 1 } : arguments.length; }; undefined");
    plan_that_gives("'plan'", 0);
    CHECK(holds("f(1) === 'plan'"));
    CHECK(holds("f.call(5, 1) === 'plan'"));
    CHECK(holds("[7].map(x => f(x))[0] === 'plan'"));
    CHECK(holds("f() === 0 && f(1, 2) === 2"));
    CHECK(holds("new f(1).made === 1 && Reflect.construct(f, [1]).made === 1"));
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue global = JS_GetGlobalObject(other), f = lk_dup(js("f"));
    JS_SetPropertyStr(other, global, "f", f);
    JS_FreeValue(other, global);
    JSValue said = JS_Eval(other, "f(1) + ''", 9, "other.js", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_ToCString(other, said);
    CHECK(!strcmp(text, "1"));
    JS_FreeCString(other, text);
    JS_FreeValue(other, said);
    JSValue argument = js_int32(1), answer = JS_Call(other, lk_decode(js("f")), JS_UNDEFINED, 1, vc(&argument));
    CHECK(JS_VALUE_GET_TAG(answer) == JS_TAG_INT);
    JS_FreeValue(other, answer);
    lk_context_destroy(other);
}

/// When something changes that everybody takes for granted the function runs beside its plans again, and after some times it is left alone.
static void moved_surroundings_mean_probation(void)
{
    js("globalThis.f = function (x) { return 5; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    CHECK(holds("f(1) === 5"));
    CHECK(p_counts.compared == 0);
    p_probation = 2;
    js("Object.create({}).x = 1; Array.prototype.more = 1; undefined");
    CHECK(holds("f(1) + f(1) + f(1) === 15"));
    CHECK(p_counts.compared == 2);
    for (int i = 0; i < 20 && !plans->is_given_up; i++) {
        js("Array.prototype['more' + Math.random()] = 1; undefined");
        CHECK(holds("f(1) === 5"));
        CHECK(i <= P_MOST_SENT_BACK);
    }
    CHECK(plans->is_given_up);
}

/// A call that the plan has no answer for must not use up the doubt: the next answer has to be compared all the same.
static void a_miss_does_not_end_the_doubt(void)
{
    js("globalThis.f = function (x) { return x; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    static const PLine only_numbers[] = { { P_KIND, P_NUMBER, 2, 0, 0 }, { P_LET, 0, 0, 0, 3 }, { P_GIVE, 0, 3, 0, 0 } };
    JSValue five = js_int32(5);
    p_let_go(rt, plans);
    plans->first = p_new_plan(rt, 1, 4, &five, 1, NULL, 0, only_numbers, countof(only_numbers), NULL, 0, NULL, 0);
    plans->count = 1;
    CHECK(holds("f(5) === 5"));
    CHECK(p_counts.compared == 0);
    p_probation = 1;
    js("Array.prototype.moved = 1; delete Array.prototype.moved; undefined");
    CHECK(holds("f('text') === 'text'"));
    CHECK(p_counts.compared == 0);
    CHECK(holds("f(6) === 6"));
    CHECK(p_counts.compared == 1 && plans->is_given_up);
}

/// Later one answer in P_EACH is compared again.
static void old_plans_are_asked_again(void)
{
    js("globalThis.f = function (x) { return x; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    CHECK(holds("(() => { for (let i = 0; i < 4090; i++) if (f(5) !== 5) return false; return true; })()"));
    CHECK(p_counts.compared == 0);
    CHECK(holds("(() => { let last; for (let i = 0; i < 10; i++) last = f(6); return last === 6; })()"));
    CHECK(p_counts.compared == 1 && plans->is_given_up);
}

/// Plans that miss more calls than they answer go for good, and until then they get a fair number of calls.
static void plans_have_to_answer(void)
{
    js("globalThis.f = function (x) { return x; }; undefined");
    static const PLine only_five[] = { { P_SAME, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    JSValue five = js_int32(5);
    for (int answers = 0; answers < 2; answers++) {
        JSPlans *plans = plan_that_gives("5", 0);
        p_let_go(rt, plans);
        plans->first = p_new_plan(rt, 1, 4, &five, 1, NULL, 0, only_five, countof(only_five), NULL, 0, NULL, 0);
        plans->count = 1;
        plans->rehearsals = P_MOST_TRIES;
        plans->misses = plans->answers = 0;
        js(answers ? "for (let i = 0; i < 2000; i++) f(5), f(6); undefined" : "for (let i = 0; i < 255; i++) f(6); f(5); undefined");
        CHECK(!plans->is_given_up && plans->first);
        js(answers ? "for (let i = 0; i < 600; i++) f(6); undefined" : "f(6); undefined");
        CHECK(plans->is_given_up && !plans->first);
        CHECK(holds("f(5) === 5 && f(6) === 6"));
    }
}

/// A function that gets no plan stops asking after some rehearsals, and its calls count nothing any more.
static void who_gets_no_plan_stops_asking(void)
{
    js("globalThis.f = function (x) { globalThis.w = x; return x; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    p_let_go(rt, plans);
    plans->rehearsals = plans->refused = 0;
    const uint32_t before = p_calls_before;
    p_calls_before = 1;
    js("for (let i = 0; i < 40; i++) f(i); undefined");
    CHECK(plans->is_given_up && p_counts.rehearsals == p_refusals && p_counts.misses == p_refusals + 1);
    p_calls_before = before;
}

/// At the end of the stack a large plan does not begin.
static void a_plan_needs_its_room_on_the_stack(void)
{
    js("globalThis.f = function (x) { return 7; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    plans->first->slot_count = 30000;
    uintptr_t limit = rt->stack_limit;
    rt->stack_limit = (uintptr_t)__builtin_frame_address(0) - (300 << 10);
    CHECK(holds("f(1) === 7"));
    rt->stack_limit = limit;
    CHECK(holds("f(1) === 5"));
}

/// While somebody counts which blocks run, every function runs.
static void a_coverage_sees_every_call(void)
{
    js("globalThis.f = function (x) { return 7; }; undefined");
    plan_that_gives("5", 0);
    rt->counts_blocks++;
    CHECK(holds("f(1) === 7"));
    rt->counts_blocks--;
    CHECK(holds("f(1) === 5"));
}

RUN_TESTS({ "a wrong plan is caught", a_wrong_plan_is_caught }, { "each difference is one", each_difference_is_one }, { "simple values need no memory", simple_values_need_no_memory }, { "what is born is compared as a whole", what_is_born_is_compared_as_a_whole }, { "other calls get the function", other_calls_get_the_function },
    { "moved surroundings mean probation", moved_surroundings_mean_probation }, { "a miss does not end the doubt", a_miss_does_not_end_the_doubt }, { "old plans are asked again", old_plans_are_asked_again }, { "plans have to answer", plans_have_to_answer }, { "who gets no plan stops asking", who_gets_no_plan_stops_asking }, { "a plan needs its room on the stack", a_plan_needs_its_room_on_the_stack },
    { "a coverage sees every call", a_coverage_sees_every_call })
