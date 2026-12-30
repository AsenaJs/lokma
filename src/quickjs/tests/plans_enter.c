#define P_COUNTS
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Whether machine code may take functions into their callers, where nobody asks their plans. These tests count who asks.
static void let_functions_go_in(bool may)
{
#ifdef LOKMA_JIT
    t2_makes_second = may;
#endif
}

/// Gives the function `f` one plan that was written by hand, and says it is right for any call with one argument: it gives back the held value.
static JSPlans *plan_that_gives(const char *held, uint32_t probation)
{
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(lk_decode(js("f")))->u.func.function_bytecode;
    JSValue value = lk_decode(js(held));
    const PLine lines[] = { { P_LET, 0, 0, 0, 3 }, { P_GIVE, 0, 3, 0, 0 } };

    p_setting = 0;
    p_is_strict = false;
    let_functions_go_in(false);
    if (!b->plans)
        p_open_plans(rt, b);
    b->plans->is_given_up = false;
    b->plan_calls = 0;
    p_let_go(rt, b->plans);
    PPlan *made = p_new_plan(rt, 1, 4, &value, 1, NULL, 0, lines, countof(lines), NULL, 0, NULL, 0);
    made->on_probation = p_probation = probation;
    b->plans->first = made;
    b->plans->count = 1;
    p_turn(b->plans, true);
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

/// A plan that has the answer to 5 and wins `wins` each time, for a function whose last rehearsal has cost 1,000 ticks.
static JSPlans *plan_for_five(int32_t wins)
{
    static const PLine only_five[] = { { P_SAME, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    JSValue five = js_int32(5);

    js("globalThis.f = function (x) { return x; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    p_let_go(rt, plans);
    plans->first = p_new_plan(rt, 1, 4, &five, 1, NULL, 0, only_five, countof(only_five), NULL, 0, NULL, 0);
    plans->first->wins = wins;
    plans->count = 1;
    plans->price = 1000;
    plans->looks = P_LOOKS;
    plans->fruitless = p_tries;
    p_is_strict = true;
    return plans;
}

/// The account of a function: answers that win pay for the calls without one, and who only loses goes for good, at the price of some rehearsals.
static void plans_have_to_be_worth_it(void)
{
    JSPlans *plans = plan_for_five(1000);
    js("for (let i = 0; i < 2000; i++) f(5), f(6); undefined");
    CHECK(!plans->is_given_up && plans->first && plans->account > 0 && plans->account <= P_DEPTH * 1000 + 1000);
    js("for (let i = 0; i < 200; i++) f(6); undefined");
    CHECK(plans->is_given_up && !plans->first && p_counts.given_up == 1);
    CHECK(p_counts.answers == 2000 && p_counts.misses < 2000 + 2 * P_DEPTH * 1000 / P_WAY_IN);
    CHECK(holds("f(5) === 5 && f(6) === 6"));
    CHECK(p_counts.answers == 2000);

    plans = plan_for_five(-100);
    js("for (let i = 0; i < 79; i++) f(5); undefined");
    CHECK(!plans->is_given_up && plans->account == -7900);
    js("for (let i = 0; i < 2; i++) f(5); undefined");
    CHECK(plans->is_given_up && !plans->first && holds("f(5) === 5"));

    plans = plan_for_five(20);
    js("for (let i = 0; i < 81; i++) f(5), f(6); undefined");
    CHECK(plans->is_given_up);
    p_is_strict = false;
}

/// What an answer wins is known when the probation is over, and the least time counts: a plan that takes longer than its function wins nothing.
static void both_are_timed_on_probation(void)
{
    JSPlans *plans = plan_for_five(0);
    PPlan *plan = plans->first;
    plan->on_probation = 4;
    plan->least_with = plan->least_without = INT32_MAX;
    p_probation = 4;
    js("f(5); undefined");
    CHECK(plan->least_with == INT32_MAX && plan->least_without == INT32_MAX && plan->wins == 0);
    js("f(5), f(5); undefined");
    CHECK(plan->least_with < INT32_MAX && plan->least_without < INT32_MAX && plan->wins == 0);
    plan->least_with = 0;
    plan->least_without = 1;
    plans->wins = 1;
    js("f(5); undefined");
    CHECK(!plan->on_probation && plan->wins < 0 && plan->again == 8 && plans->first == plan);
    CHECK(p_wins_of(100, 1000) == 1000 - 200 - P_DOOR && p_wins_of(10000, 20000) == 10000 - P_MARGIN - P_DOOR && p_wins_of(400, 900) < 0);
    CHECK(p_wins_of(INT32_MAX, 5) == -P_MOST_PRICE && p_wins_of(5, INT32_MAX) == P_MOST_WIN && p_wins_of(INT32_MAX, INT32_MAX) < 0);
    CHECK(p_ticks_since(rt->plans, p_ticks(rt->plans) + 1000000000) == INT32_MAX);
    p_is_strict = false;
}

/// One with the answer further behind comes to the front if the way to it costs more than it wins.
static void who_answers_comes_to_the_front(void)
{
    static const PLine only_six[] = { { P_SAME, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    JSValue six = js_int32(6);
    JSPlans *plans = plan_for_five(1000);
    PPlan *five = plans->first, *other = p_new_plan(rt, 1, 4, &six, 1, NULL, 0, only_six, countof(only_six), NULL, 0, NULL, 0);
    const int64_t purse = rt->plans->purse;
    other->wins = 1;
    five->next = other;
    plans->count = 2;
    CHECK(holds("f(5) === 5 && f(6) === 6"));
    CHECK(plans->account == 1000 + 1 - P_ASK && rt->plans->purse == purse + 1000 / P_SHARE_OF_WINS);
    CHECK(plans->first == other && other->next == five && !five->next && plans->count == 2);
    CHECK(holds("f(5) === 5"));
    CHECK(plans->first == other);
    p_is_strict = false;
}

/// Who cannot pay a rehearsal waits, and its calls cost nothing. When there is money again it may try once more. The counter of interrupts pays when it is at its end, so it begins anew here.
static void who_cannot_pay_waits(void)
{
    JSPlans *plans = plan_for_five(0);
    p_let_go(rt, plans);
    plans->fruitless = plans->refused = plans->price = 0;
    plans->account = 0;
    plans->is_settled = true;
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
    rt->plans->purse = -P_WAGE;
    js("for (let i = 0; i < 500; i++) f(5); undefined");
    CHECK(plans->waits && plans->is_given_up && p_counts.rehearsals == 0 && p_counts.misses == P_PAUSE);
    p_wake(rt);
    CHECK(plans->waits && rt->plans->purse == 0);
    p_wake(rt);
    CHECK(!plans->waits && !plans->is_given_up && list_empty(&rt->plans->waiting));
    CHECK(holds("f(5) === 5"));
    CHECK(p_counts.rehearsals == 1 && plans->price > 0 && rt->plans->purse == P_WAGE - plans->price);
    rt->plans->purse = -P_WAGE;
    plans = plan_for_five(0);
    p_let_go(rt, plans);
    plans->fruitless = plans->refused = plans->price = 0;
    plans->account = 0;
    plans->is_settled = true;
    js("for (let i = 0; i < 500; i++) f(5); undefined");
    CHECK(plans->waits && !list_empty(&rt->plans->waiting));
    rt->plans->purse = 1000000;
    p_is_strict = false;
}

/// A function that calls itself is timed once for a call from outside, and what it calls inside of that takes no more of the stack than ever.
static void a_recursion_is_timed_once(void)
{
    js("globalThis.f = function (x) { return x > 0 ? f(x - 1) + 1 : 0; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    p_let_go(rt, plans);
    plans->looks = plans->fruitless = plans->refused = 0;
    plans->price = 0;
    plans->is_settled = true;
    plans->b->plan_calls = P_PAUSE;
    p_is_strict = true;
    CHECK(holds("f(20) === 20"));
    CHECK(plans->looks == 1 && !plans->is_timed && p_counts.rehearsals == 0 && !plans->is_given_up);
    CHECK(holds("f(20) === 20"));
    CHECK(plans->looks == 2);
    p_is_strict = false;
}

#ifdef LOKMA_JIT
/// Whoever calls a function asks its plans, also compiled code that knows the function and goes straight to it: as a function, as a method, and through `call` and `apply`. The function is compiled
/// itself before it gets a plan, as a hot one in a program is.
static void every_way_in_asks(void)
{
    static const char *const ways[] = { "f(1)", "o.f(1)", "f.call(o, 1)", "f.apply(o, l)", "f.apply(null, [1])", "Reflect.apply(f, o, l)", "l.map(x => f(x))[0]" };
    enum { CALLS = 4000 };

    for (size_t i = 0; i < countof(ways); i++) {
        char source[300];
        js("globalThis.f = function (x) { return 7; }; globalThis.o = { f }; globalThis.l = [1]; for (let i = 0; i < 4000; i++) f(1); undefined");
        JSPlans *plans = plan_that_gives("5", 0);
        plans->looked = P_HEAVY + 1;
        let_functions_go_in(true);
        snprintf(source, sizeof(source), "globalThis.g = function (f, o, l) { return %s; }; (() => { let sum = 0; for (let i = 0; i < %d; i++) sum += g(f, o, l); return sum; })() === 5 * %d", ways[i], CALLS, CALLS);
        CHECK(holds(source));
        CHECK(p_counts.answers == CALLS);
        if (p_counts.answers != CALLS)
            printf("     %s: %d of %d calls were answered by the plan\n", ways[i], (int)p_counts.answers, CALLS);
    }
    let_functions_go_in(false);
}

/// Machine code does not take a function into its caller that is known to be heavy: there nobody would ask its plans.
static void the_heavy_stay_calls(void)
{
    static const bool is_heavy[] = { false, true };
    let_functions_go_in(true);
    for (int i = 0; i < 2; i++) {
        js("globalThis.f = function (x) { return x.a + 1; }; globalThis.g = function (x) { return f(x) + 1; }; globalThis.one = { a: 1 }; undefined");
        JSFunctionBytecode *inner = JS_VALUE_GET_OBJ(lk_decode(js("f")))->u.func.function_bytecode, *outer = JS_VALUE_GET_OBJ(lk_decode(js("g")))->u.func.function_bytecode;
        p_setting = 0;
        p_open_plans(rt, inner);
        inner->plans->looked = is_heavy[i] ? P_HEAVY + 1 : P_HEAVY;
        js("for (let i = 0; i < 3000; i++) g(one); undefined");
        bool is_inside = false;
        for (int k = 1; outer->second && k < outer->second->parts->count; k++)
            is_inside |= outer->second->parts->list[k].code == inner;
        CHECK(is_inside == !is_heavy[i]);
    }
}
#endif

/// A function that is done in no time is timed and never rehearsed. One that takes long gets its plans.
static void what_takes_no_time_is_left_alone(void)
{
    static const struct {
        const char *body;
        bool gets_plans;
    } bodies[] = { { "return x;", false }, { "let n = 0; for (let i = 0; i < 300; i++) n += x.a; return n;", true } };
    js("globalThis.one = { a: 1 }; undefined");
    for (size_t i = 0; i < countof(bodies); i++) {
        char source[300];
        snprintf(source, sizeof(source), "globalThis.f = function (x) { %s }; undefined", bodies[i].body);
        js(source);
        JSPlans *plans = plan_that_gives("5", 0);
        p_let_go(rt, plans);
        plans->looks = plans->fruitless = plans->refused = 0;
        plans->price = 0;
        plans->is_settled = true;
        if (!bodies[i].gets_plans)
            plans->looked = 0;
        p_is_strict = true;
        js("for (let i = 0; i < 200; i++) f(one); undefined");
        p_is_strict = false;
        CHECK(plans->looks == P_LOOKS);
        if (bodies[i].gets_plans)
            CHECK(p_counts.rehearsals > 0 && plans->looked >= P_LEAST);
        else if (plans->looked < P_LEAST)
            CHECK(p_counts.rehearsals == 0 && plans->is_given_up);
    }
}

/// With a seed the clock is made up. The same seed chooses the same plans, others choose others, and whatever the clock says the answers are right.
static void a_seed_chooses_the_same_again(void)
{
    static const char script[] = "const fs = []; for (let i = 0; i < 12; i++) fs.push(new Function('o', 'k', 'let n = ' + i + '; for (let i = 0; i < 3; i++) n += o.a + k; return [n, { b: o.t }]'));"
                                 "let said = ''; for (let k = 0; k < 6000; k++) { const x = fs[k % 12]({ a: k % 5, t: 't' + k % 3 }, k % 4); said += x[0] + x[1].b; } let sum = 0; for (let i = 0; i < said.length; i++) sum = (sum * 31 + said.charCodeAt(i)) | 0; sum";
    struct PCounts seen[2][20];
    int32_t sums[2][20];
    int others = 0;
    const uint32_t before = p_calls_before, probation = p_probation;
    let_functions_go_in(false);
    for (int run = 0; run < 2; run++) {
        for (int i = 0; i < 20; i++) {
            JSRuntime *own = JS_NewRuntime();
            JSContext *of = JS_NewContext(own);
            p_setting = i ? P_SEEDS + i : 0;
            p_calls_before = 8;
            p_probation = 4;
            p_is_strict = true;
            memset(&p_counts, 0, sizeof(p_counts));
            JSValue v = JS_Eval(of, script, sizeof(script) - 1, "seed.js", JS_EVAL_TYPE_GLOBAL);
            CHECK(JS_VALUE_GET_TAG(v) == JS_TAG_INT);
            sums[run][i] = JS_VALUE_GET_INT(v);
            seen[run][i] = p_counts;
            seen[run][i].why = NULL;
            p_setting = 0;
            p_is_strict = false;
            JS_FreeContext(of);
            JS_FreeRuntime(own);
            CHECK(sums[run][i] == sums[0][0]);
            CHECK(!memcmp(&seen[run][i], &seen[0][i], sizeof(seen[0][i])));
            CHECK(p_counts.differ == 0);
            others += i > 1 && memcmp(&seen[run][i], &seen[run][1], sizeof(seen[0][i])) != 0;
        }
    }
    p_calls_before = before;
    p_probation = probation;
    CHECK(others > 30);
}

/// A host that counts what a runtime takes and refuses more than `most`, as one with many tenants does.
static size_t host_has, host_most = SIZE_MAX, host_refused;
static bool host_gives(size_t bytes)
{
    host_refused += host_has + bytes > host_most;
    return host_has + bytes <= host_most;
}
static void host_free(void *opaque, void *p)
{
    host_has -= p ? js__malloc_usable_size(p) : 0;
    free(p);
}
static void *host_calloc(void *opaque, size_t count, size_t size)
{
    void *p = host_gives(count * size) ? calloc(count, size) : NULL;
    host_has += p ? js__malloc_usable_size(p) : 0;
    return p;
}
static void *host_malloc(void *opaque, size_t size)
{
    void *p = host_gives(size) ? malloc(size) : NULL;
    host_has += p ? js__malloc_usable_size(p) : 0;
    return p;
}
static void *host_realloc(void *opaque, void *p, size_t size)
{
    const size_t old = p ? js__malloc_usable_size(p) : 0;
    if (!size) {
        host_free(opaque, p);
        return NULL;
    }
    if (size > old && !host_gives(size - old))
        return NULL;
    p = realloc(p, size);
    host_has += js__malloc_usable_size(p) - old;
    return p;
}
static size_t host_size(const void *p) { return js__malloc_usable_size(p); }

/// A runtime in which the desk of a rehearsal would be a large part makes none, asks its host for nothing, and has all of its memory. A larger one gets plans.
static void a_small_runtime_makes_no_plans(void)
{
    static const JSMallocFunctions host = { host_calloc, host_malloc, host_free, host_realloc, host_size };
    static const char hot[] = "for (let i = 0; i < 4; i++) { const f = new Function('o', 'let n = ' + i + '; for (let i = 0; i < 100; i++) n += o.a; return n'), o = { a: 1 }; for (let k = 0; k < 1400; k++) f(o); } undefined";
    size_t took[3], rehearsals[3];
    let_functions_go_in(false);
    const uint32_t before = p_calls_before;
    for (int i = 0; i < 3; i++) {
        host_most = SIZE_MAX;
        JSRuntime *small = JS_NewRuntime2(&host, NULL);
        JSContext *of = JS_NewContext(small);
        void *filling = i == 2 ? js_malloc_rt(small, P_DESKS * sizeof(PDesk)) : NULL;
        const size_t begin = host_has;
        host_refused = 0;
        host_most = i == 2 ? SIZE_MAX : begin + (600 << 10);
        p_setting = i > 0;
        p_calls_before = 100;
        p_is_strict = true;
        memset(&p_counts, 0, sizeof(p_counts));
        JSValue v = JS_Eval(of, hot, sizeof(hot) - 1, "hot.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(!JS_IsException(v));
        JS_FreeValue(of, v);
        took[i] = host_has - begin;
        rehearsals[i] = p_counts.rehearsals;
        CHECK(!host_refused);
        p_setting = 0;
        p_is_strict = false;
        js_free_rt(small, filling);
        JS_FreeContext(of);
        JS_FreeRuntime(small);
        CHECK(!host_has);
    }
    p_calls_before = before;
    CHECK(took[1] == took[0] && !rehearsals[1] && rehearsals[2] > 0);
}

/// A function that gets no plan stops asking after some rehearsals, and its calls count nothing any more.
static void who_gets_no_plan_stops_asking(void)
{
    js("globalThis.f = function (x) { globalThis.w = x; return x; }; undefined");
    JSPlans *plans = plan_that_gives("5", 0);
    p_let_go(rt, plans);
    plans->fruitless = plans->refused = 0;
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

/// The body of a function out of an image is read at its first call, and until then nobody knows its variables. A rehearsal can come to such a function as long as it is only made. One that is called gets no plan.
static void nobody_looks_into_a_body_that_was_not_read(void)
{
    static const char *const bodies[] = { "const g = () => x; return [x];", "const g = () => x; return [g()];" };
    for (int i = 0; i < 2; i++) {
        char source[200];
        const char *why;
        snprintf(source, sizeof(source), "globalThis.f = function (x) { %s }; undefined", bodies[i]);
        js(source);
        const JSValue f = lk_decode(js("f")), argument = js_int32(7);
        const JSFunctionBytecode *b = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode;
        JSFunctionBytecode *inner = NULL;
        for (int k = 0; k < b->cpool_count; k++)
            if (JS_VALUE_GET_TAG(b->cpool[k]) == JS_TAG_FUNCTION_BYTECODE)
                inner = JS_VALUE_GET_PTR(b->cpool[k]);
        plan_that_gives("5", 0);
        CHECK(inner && inner->closure_var_count == 1);
        const JSFunctionBytecode was = *inner;
        inner->byte_code_buf = (uint8_t *)js_unread_listing;
        inner->closure_var = NULL;
        PPlan *made = p_rehearse(ctx, f, JS_UNDEFINED, 1, vc(&argument), &why);
        inner->byte_code_buf = was.byte_code_buf;
        inner->closure_var = was.closure_var;
        CHECK((made != NULL) == (i == 0));
        if (made)
            p_free_plan(rt, made);
        made = p_rehearse(ctx, f, JS_UNDEFINED, 1, vc(&argument), &why);
        CHECK(made != NULL);
        if (made)
            p_free_plan(rt, made);
    }
}

/// A host can put another function of C into the object of one of the engine. It stays the same object, and that is all that a plan asks for.
static void a_function_that_is_exchanged_has_no_plans(void)
{
    const uint32_t calls_before = p_calls_before, probation = p_probation;
    js("globalThis.f = x => [Array.isArray(x, 0)]; undefined");
    plan_that_gives("5", 0);
    p_let_go(rt, JS_VALUE_GET_OBJ(lk_decode(js("f")))->u.func.function_bytecode->plans);
    p_calls_before = 1;
    p_probation = 0;
    CHECK(holds("[f([]), f([]), f([]), f([])].join() === 'true,true,true,true'"));
    CHECK(p_counts.answers >= 2);
    const JSPlans *plans = JS_VALUE_GET_OBJ(lk_decode(js("f")))->u.func.function_bytecode->plans;
    js_replace_c_function(rt, lk_decode(js("WeakRef.prototype.deref")), js_weakref_deref);
    CHECK(plans->first != NULL);
    js_replace_c_function(rt, lk_decode(js("Array.isArray")), (JSCFunction *)js_object_is);
    CHECK(plans->first == NULL);
    CHECK(holds("[f([]), f([]), f([])].join() === 'false,false,false'"));
    js_replace_c_function(rt, lk_decode(js("Array.isArray")), js_array_isArray);
    CHECK(holds("[f([]), f([]), f([])].join() === 'true,true,true'"));
    p_calls_before = calls_before;
    p_probation = probation;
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

/// A host that says stop where memory is asked for, a single time: the exception is there before the allocation fails, and that failure does not take its place. So a stop comes at each place in a plan
/// where anything can throw, whether the engine asks the host there today or not. The stop is made before, because nobody may collect in the middle of an allocation.
static JSValue the_stop;
static long until_stop;
static bool has_stopped;
static JSMallocFunctions usual_memory;
static bool stops_here(void)
{
    if (!until_stop || --until_stop)
        return false;
    has_stopped = true;
    JS_Throw(ctx, js_dup(the_stop));
    rt->in_out_of_memory = true;
    return true;
}
static void *malloc_until_stop(void *opaque, size_t size) { return stops_here() ? NULL : usual_memory.js_malloc(opaque, size); }
static void *calloc_until_stop(void *opaque, size_t count, size_t size) { return stops_here() ? NULL : usual_memory.js_calloc(opaque, count, size); }
static void *realloc_until_stop(void *opaque, void *old, size_t size) { return size && stops_here() ? NULL : usual_memory.js_realloc(opaque, old, size); }

/// The host says stop at its next question, a single time.
static bool says_stop;
static int stop_once(JSContext *in, void *opaque)
{
    const bool stops = says_stop;
    says_stop = false;
    has_stopped |= stops;
    return stops;
}

static const struct {
    const char *body, *argument;
} stopped[] = {
    { "return { t: x + ' and a text behind it', l: [x, x + 'y'], n: [[x]] };", "'some text'" },
    { "return Object.freeze({ l: Object.freeze([x + 1, x]) });", "'cold'" },
    { "return [x.replace(/\"/g, \"'\"), x.split(','), x.trim(), ' ' + x];", "' a,b '" },
    { "const o = { a: 1 }; o[x + 'k'] = x; return { ...o, z: Object.entries(o) };", "'name'" },
    { "return x + x;", "'r'.repeat(9000)" },
    { "return [[x, 'b'].join('-'), x > 'a', x == null, -5 + x.length];", "'abc'" },
    { "const o = { a: 1 }; return [o[x], x];", "('q' + 'x'.repeat(9000) + 'yz').slice(1, 8990)" },
    { "return [x < 5, x];", "'\\u3000'.repeat(4500) + '3'" },
};
static JSPlans *begin_again(JSObject *f)
{
    JSFunctionBytecode *b = f->u.func.function_bytecode;
    if (!b->plans)
        p_open_plans(rt, b);
    p_let_go(rt, b->plans);
    b->plans->refused = b->plans->fruitless = b->plan_calls = 0;
    b->plans->wins = b->plans->price = 0;
    b->plans->account = b->plans->missed = 0;
    b->plans->is_settled = true;
    b->plans->is_given_up = false;
    return b->plans;
}
/// Asks for an answer while the host may say stop, and says whether that was lost. Where the plans ask for memory without an exception nobody can know of the stop: there it is still pending.
static bool loses_a_stop(JSObject *f, JSValue argument, int *ended)
{
    JSValue given = JS_UNDEFINED;
    const bool answers = p_answer(ctx, f, JS_UNDEFINED, 1, vc(&argument), &given), is_pending = JS_IsUncatchableError(rt->current_exception);

    until_stop = 0;
    rt->in_out_of_memory = false;
    const bool is_lost = has_stopped && !is_pending;
    if (has_stopped && answers && JS_IsException(given))
        ++*ended;
    CHECK(!rt->plans->is_stopped && !rt->plans->is_shut && !rt->plans->runs_itself);
    CHECK(has_stopped || !JS_HasException(ctx));
    if (answers)
        JS_FreeValue(ctx, given);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return is_lost;
}
static void a_stop_goes_on(void)
{
    enum { REHEARSED, ALONE, BESIDE, WAYS };
    static const char *const ways[] = { "rehearsed", "a plan alone", "a plan on probation" };
    const uint32_t calls_before = p_calls_before, probation = p_probation;
    int ended[WAYS] = { 0 }, lost = 0;

    p_setting = 0;
    p_is_strict = false;
    JS_ThrowInterrupted(ctx);
    the_stop = JS_GetException(ctx);
    usual_memory = rt->mf;
    for (size_t i = 0; i < countof(stopped); i++) {
        char source[300];
        snprintf(source, sizeof(source), "globalThis.f = function (x) { %s }; f(%s); undefined", stopped[i].body, stopped[i].argument);
        js(source);
        JSObject *f = JS_VALUE_GET_OBJ(lk_decode(js("f")));
        JSValue argument = lk_decode(js(stopped[i].argument));
        for (int way = 0; way < WAYS; way++)
            for (long at = 1, more = 1; more && at < 600; at++) {
                int unused = 0;
                JSPlans *plans = begin_again(f);
                p_calls_before = 1;
                p_probation = way == ALONE ? 0 : 4;
                if (way != REHEARSED) {
                    CHECK(!loses_a_stop(f, argument, &unused) && plans->count == 1);
                    if (plans->count != 1) {
                        printf("     %s: no plan, because of %s\n", stopped[i].body, p_counts.why);
                        break;
                    }
                    plans->first->on_probation = p_probation;
                }
                has_stopped = false;
                rt->mf.js_malloc = malloc_until_stop;
                rt->mf.js_calloc = calloc_until_stop;
                rt->mf.js_realloc = realloc_until_stop;
                until_stop = at;
                const int before = ended[way];
                const bool is_lost = loses_a_stop(f, argument, &ended[way]);
                rt->mf = usual_memory;
                more = has_stopped;
                CHECK(!is_lost);
                CHECK(way != BESIDE || ended[way] == before || plans->count == 1);
                if (is_lost && lost++ < 5)
                    printf("     %s, %s: the stop at place %ld is lost\n", stopped[i].body, ways[way], at);
                has_stopped = false;
                CHECK(!loses_a_stop(f, argument, &unused));
            }
        JS_SetInterruptHandler(rt, stop_once, NULL);
        for (int counter = 1; counter < 80; counter++) {
            int unused = 0;
            begin_again(f);
            p_probation = counter < 40 ? 4 : 0;
            says_stop = true;
            has_stopped = false;
            ctx->interrupt_counter = counter % 40 + 1;
            CHECK(!loses_a_stop(f, argument, &unused) && unused == has_stopped);
            ended[REHEARSED] += unused;
        }
        JS_SetInterruptHandler(rt, NULL, NULL);
        ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
        says_stop = has_stopped = false;
        begin_again(f);
    }
    JS_FreeValue(ctx, the_stop);
    p_calls_before = calls_before;
    p_probation = probation;
    printf("     ended by a stop: %d %s, %d %s, %d %s\n", ended[0], ways[0], ended[1], ways[1], ended[2], ways[2]);
    CHECK(ended[REHEARSED] > 30 && ended[ALONE] > 15 && ended[BESIDE] > 15);
}

static int asked_inside;
static int is_asked_inside(JSContext *in, void *opaque)
{
    asked_inside += rt->plans && rt->plans->is_shut;
    return 0;
}
/// A rehearsal that takes long asks the host, and the counter of interrupts begins anew. What it has cost is never less than nothing: else its function would be given up at once and the purse of all others filled.
static void a_question_makes_no_price_smaller(void)
{
    const uint32_t calls_before = p_calls_before;

    p_setting = 0;
    p_is_strict = false;
    js("globalThis.f = function (x) { return [x.includes('zz')]; }; f('xa'.repeat(50000)); undefined");
    JSObject *f = JS_VALUE_GET_OBJ(lk_decode(js("f")));
    JSValue argument = lk_decode(js("'xa'.repeat(50000)"));
    p_calls_before = 1;
    asked_inside = 0;
    JS_SetInterruptHandler(rt, is_asked_inside, NULL);
    for (int counter = 1; counter < 20; counter++) {
        JSPlans *plans = begin_again(f);
        JSValue given = JS_UNDEFINED;
        const int64_t purse = rt->plans->purse;
        ctx->interrupt_counter = counter;
        if (p_answer(ctx, f, JS_UNDEFINED, 1, vc(&argument), &given))
            JS_FreeValue(ctx, given);
        CHECK(plans->price > 0 && rt->plans->purse < purse && plans->account < 0);
    }
    printf("     the host was asked in %d of 19 rehearsals\n", asked_inside);
    CHECK(asked_inside > 0);
    JS_SetInterruptHandler(rt, NULL, NULL);
    begin_again(f);
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
    p_calls_before = calls_before;
}

/// Most functions with plans take less than a microsecond, so a clock that moves in whole ones chooses by chance.
static void the_clock_is_finer_than_a_call(void)
{
    JSPlanRoom room = { .seed = 0 };
    int64_t least = INT64_MAX, before = p_ticks(&room);
    for (int i = 0; i < 100000; i++) {
        const int64_t now = p_ticks(&room);
        if (now > before && now - before < least)
            least = now - before;
        before = now;
    }
    CHECK(least < 1000);
}

/// What new things hold that hang on each other is counted together: the values of the inner ones take room before those of the one around them are written. `values`: of the lists from the inside out,
/// where each holds the one before.
static void nested_births_share_the_room(void)
{
    static const struct {
        int values[8];
        bool has_plan;
    } chains[] = {
        { { P_MOST_SOURCES }, true }, { { P_MOST_SOURCES + 1 }, false }, { { 500, P_MOST_SOURCES - 500 }, true }, { { 500, P_MOST_SOURCES - 499 }, false }, { { P_MOST_SOURCES - 1, 1 }, true },
        { { P_MOST_SOURCES, 1 }, false }, { { 1, P_MOST_SOURCES }, false }, { { 600, 600 }, false }, { { 250, 250, 250, 250 }, true }, { { 250, 250, 250, 251 }, false }, { { 480, 999, 999, 999 }, false },
        { { 400, 400, 400, 400, 400, 400, 400, 400 }, false },
    };
    const uint32_t calls_before = p_calls_before, probation = p_probation;

    p_setting = 0;
    p_is_strict = false;
    for (size_t i = 0; i < countof(chains); i++) {
        char source[2500], is_right[300];
        int at = snprintf(source, sizeof(source), "globalThis.f = function (x) { let inner = x; const many = []; for (let i = 0; i < 100; i++) many.push(x);"), all = 0;
        for (int k = 0; k < countof(chains[i].values) && chains[i].values[k]; all += chains[i].values[k++]) {
            at += snprintf(source + at, sizeof(source) - at, " { const list = [inner");
            for (int more = (chains[i].values[k] - 1) / 100; more > 0; more--)
                at += snprintf(source + at, sizeof(source) - at, ", ...many");
            at += snprintf(source + at, sizeof(source) - at, "]; for (let i = %d; i < %d; i++) list.push(x); inner = list; }", (chains[i].values[k] - 1) / 100 * 100 + 1, chains[i].values[k]);
        }
        snprintf(source + at, sizeof(source) - at, " return inner; }; undefined");
        snprintf(is_right, sizeof(is_right), "(() => { let n = 0; for (let at = globalThis.given; at !== 7; at = at[0]) { n += at.length; for (let i = 1; i < at.length; i++) if (at[i] !== 7) return false } return n === %d })()", all);
        js(source);
        JSObject *f = JS_VALUE_GET_OBJ(lk_decode(js("f")));
        JSPlans *plans = begin_again(f);
        p_calls_before = 1;
        p_probation = 4;
        p_counts.why = NULL;
        for (int call = 0; call < 3; call++) {
            JSValue given = JS_UNDEFINED, argument = js_int32(7);
            if (!p_answer(ctx, f, JS_UNDEFINED, 1, vc(&argument), &given))
                given = JS_Call(ctx, JS_MKPTR(JS_TAG_OBJECT, f), JS_UNDEFINED, 1, vc(&argument));
            give("given", lk_own(ctx, given));
            CHECK(holds(is_right));
            if (!call && !chains[i].has_plan)
                CHECK(p_counts.why && !strcmp(p_counts.why, "too large"));
        }
        CHECK(plans->count == chains[i].has_plan && (!plans->first || (plans->first->source_count == all && !plans->is_given_up)));
        if (plans->count != chains[i].has_plan)
            printf("     chain %zu with %d values: %d plans, %s\n", i, all, plans->count, p_counts.why ? p_counts.why : "no reason");
        p_let_go(rt, plans);
    }
    js("delete globalThis.given; undefined");
    p_calls_before = calls_before;
    p_probation = probation;
}

RUN_TESTS({ "the clock is finer than a call", the_clock_is_finer_than_a_call },
    { "a stop goes on", a_stop_goes_on }, { "nested births share the room", nested_births_share_the_room }, { "a question of the host makes no price smaller", a_question_makes_no_price_smaller }, { "a wrong plan is caught", a_wrong_plan_is_caught }, { "each difference is one", each_difference_is_one }, { "simple values need no memory", simple_values_need_no_memory }, { "what is born is compared as a whole", what_is_born_is_compared_as_a_whole }, { "other calls get the function", other_calls_get_the_function },
    { "moved surroundings mean probation", moved_surroundings_mean_probation }, { "a miss does not end the doubt", a_miss_does_not_end_the_doubt }, { "old plans are asked again", old_plans_are_asked_again }, { "plans have to be worth it", plans_have_to_be_worth_it }, { "both are timed on probation", both_are_timed_on_probation }, { "who answers comes to the front", who_answers_comes_to_the_front },
    { "who cannot pay waits", who_cannot_pay_waits }, { "what takes no time is left alone", what_takes_no_time_is_left_alone }, { "a seed chooses the same again", a_seed_chooses_the_same_again }, { "a recursion is timed once", a_recursion_is_timed_once }, { "a small runtime makes no plans", a_small_runtime_makes_no_plans },
#ifdef LOKMA_JIT
    { "every way in asks", every_way_in_asks }, { "the heavy stay calls", the_heavy_stay_calls },
#endif
    { "who gets no plan stops asking", who_gets_no_plan_stops_asking }, { "a plan needs its room on the stack", a_plan_needs_its_room_on_the_stack },
    { "a coverage sees every call", a_coverage_sees_every_call }, { "a function that is exchanged has no plans", a_function_that_is_exchanged_has_no_plans }, { "nobody looks into a body that was not read", nobody_looks_into_a_body_that_was_not_read })
