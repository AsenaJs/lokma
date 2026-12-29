/// The way into a function that has plans. What every plan takes for granted is asked here once, written by hand and the same for all: that the caller is of
/// the realm of the function, that it is no `new`, how many arguments there are, that the slots fit on the stack, and that nobody counts calls.
///
/// A new plan is on probation: the function runs as well, and both have to say the same. That begins with the call that the plan was made on. One difference, and
/// the function gets no plan any more. Later one answer in P_EACH is compared again. When JSRuntime.surroundings has moved, a plan goes back on probation.

/// LOKMA_REHEARSE: 0 no plans, 1 plans. For tests 2: a function is rehearsed at its second call, and a plan answers alone from its first answer on.
#ifndef P_IS_ON
#define P_IS_ON 0
#endif
static int p_setting = P_IS_ON;
/// A function is rehearsed after so many calls, and again after as many calls without an answer, until it has had P_MOST_TRIES rehearsals.
#ifdef LOKMA_CHECKED
static uint32_t p_calls_before = 2;
static uint32_t p_probation = 16;
#else
static uint32_t p_calls_before = 60;
static uint32_t p_probation = 4;
#endif
enum { P_MOST_TRIES = 24, P_MOST_SENT_BACK = 8, P_EACH = 4096 };

#ifdef P_COUNTS
/// What happened, for the tests.
static struct PCounts { uint64_t rehearsals, plans, answers, misses, compared, differ, given_up; const char *why; } p_counts;
#define P_COUNT_ONE(what) (p_counts.what++)
#define P_SAY_WHY(text) (p_counts.why = (text))
#else
#define P_COUNT_ONE(what) ((void)0)
#define P_SAY_WHY(text) ((void)0)
#endif

/// What a test does with a plan that was just made.
#ifndef P_PLAN_MADE
#define P_PLAN_MADE(ctx, function, this_obj, argc, argv, plan)
#endif

/// Whether the function and its plan have given the same. An object has to be the very same one, because nothing is born in a plan.
static P_SMALL bool p_is_alike(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    PKind kind = p_kind(a);

    if (JS_IsException(a) || JS_IsException(b))
        return false;
    if (kind != p_kind(b))
        return false;
    if (kind != P_STRING)
        return js_same_value(ctx, a, b);
    JSValue x = JS_ToString(ctx, a), y = JS_ToString(ctx, b);
    bool is_same = !JS_IsException(x) && !JS_IsException(y) && !js_string_compare(JS_VALUE_GET_STRING(x), JS_VALUE_GET_STRING(y));
    if (JS_IsException(x) || JS_IsException(y))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, x);
    JS_FreeValue(ctx, y);
    return is_same;
}

static P_SMALL void p_give_up(JSRuntime *rt, JSPlans *plans)
{
    P_COUNT_ONE(given_up);
    plans->is_given_up = true;
#ifdef LOKMA_JIT
    if (plans->b->t2 && !plans->b->t2->only_looks)
        plans->b->t2->small_frame = plans->b->t2->fits_small_frame;
#endif
    p_let_go(rt, plans);
}

/// Runs the function beside a plan that has answered already, and hands out what the function says. The first comparison of a plan is made without any
/// other plan, because a wrong plan inside of the function would make both wrong in the same way.
static P_SMALL JSValue p_run_beside(JSContext *ctx, JSPlans *plans, JSValue function, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue answer, bool is_first)
{
    JSRuntime *rt = ctx->rt;
    JSPlanRoom *room = rt->plans;
    JSFunctionBytecode *b = plans->b;
    const bool was_shut = room->is_shut;

    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    room->is_shut = is_first || was_shut;
    room->runs_itself = b;
    JSValue real = JS_CallInternal(ctx, function, this_obj, JS_UNDEFINED, argc, argv, JS_CALL_FLAG_COPY_ARGV);
    room->runs_itself = NULL;
    room->is_shut = was_shut;
    P_COUNT_ONE(compared);
    if (!p_is_alike(ctx, answer, real)) {
        P_COUNT_ONE(differ);
#ifdef LOKMA_CHECKED
        checked_ends(ctx, b, "a plan says something else than its function");
#endif
        p_give_up(rt, plans);
    }
    JS_FreeValue(ctx, answer);
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    return real;
}

/// Makes one more plan, if the function has been asked often enough without an answer. The call that it was made on is the first that it answers on probation.
static P_SMALL bool p_try(JSContext *caller, JSObject *function, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue *ret)
{
    JSFunctionBytecode *b = function->u.func.function_bytecode;
    JSPlans *plans = b->plans;
    JSRuntime *rt = caller->rt;
    JSValue self = JS_MKPTR(JS_TAG_OBJECT, function), answer;
    const char *why;

    P_COUNT_ONE(misses);
    if (++b->plan_calls < p_calls_before || plans->count == P_MOST_PLANS)
        return false;
    b->plan_calls = 0;
    if (plans->rehearsals++ == P_MOST_TRIES) {
        p_give_up(rt, plans);
        return false;
    }
    rt->plans->is_shut = true;
    PPlan *plan = p_rehearse(caller, self, this_obj, argc, argv, &why);
    rt->plans->is_shut = false;
    P_COUNT_ONE(rehearsals);
    P_SAY_WHY(why);
    if (!plan)
        return false;
    P_COUNT_ONE(plans);
    plan->next = plans->first;
    plans->first = plan;
    plans->count++;
    plan->on_probation = p_probation;
    P_PLAN_MADE(caller, function, this_obj, argc, argv, plan);
    if (!p_probation || js_check_stack_overflow(rt, p_stack_of(plan)) || !p_replay(caller, plan, self, this_obj, argv, &answer))
        return false;
    plan->hits++;
    plan->on_probation--;
    *ret = p_run_beside(caller, plans, self, this_obj, argc, argv, answer, true);
    return true;
}

/// A plan has given `answer`, and it is not known whether it can be trusted by now. False if the function gets no plans any more and has to run.
static P_SMALL bool p_doubt(JSContext *caller, JSPlans *plans, PPlan *plan, JSValue self, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue *answer)
{
    if (plan->has_moved) {
        plan->has_moved = false;
        plan->on_probation = p_probation;
        if (++plan->sent_back > P_MOST_SENT_BACK) {
            JS_FreeValue(caller, *answer);
            p_give_up(caller->rt, plans);
            return false;
        }
    }
    if (plan->on_probation || plan->hits % P_EACH == 0) {
        bool is_first = plan->hits == 1;
        plan->on_probation -= plan->on_probation != 0;
        *answer = p_run_beside(caller, plans, self, this_obj, argc, argv, *answer, is_first);
    }
    return true;
}

/// Whether a plan has the answer to a call. `ret` gets it, or the exception of the function that ran beside it.
static no_inline bool p_answer(JSContext *caller, JSObject *function, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue *ret)
{
    JSFunctionBytecode *b = function->u.func.function_bytecode;
    JSPlans *plans = b->plans;
    JSRuntime *rt = caller->rt;
    JSPlanRoom *room = rt->plans;
    JSValue self = JS_MKPTR(JS_TAG_OBJECT, function);

    if (unlikely(room->runs_itself == b)) {
        room->runs_itself = NULL;
        return false;
    }
    if (unlikely(room->is_shut || plans->is_given_up || b->realm != caller || rt->counts_blocks))
        return false;
    for (PPlan *plan = plans->first; plan; plan = plan->next) {
        if (plan->argc != argc || js_check_stack_overflow(rt, p_stack_of(plan)) || !p_replay(caller, plan, self, this_obj, argv, ret))
            continue;
        P_COUNT_ONE(answers);
        plan->hits++;
        return likely(!plan->has_moved && !plan->on_probation && plan->hits % P_EACH) || p_doubt(caller, plans, plan, self, this_obj, argc, argv, ret);
    }
    return p_try(caller, function, this_obj, argc, argv, ret);
}

/// Whether a call has to ask p_answer().
static bool p_asks(JSRuntime *rt, JSFunctionBytecode *b)
{
#ifdef LOKMA_CHECKED
    if (checked_phase != CHECKED_REST)
        return false;
#endif
    if (likely(b->plans != NULL))
        return !b->plans->is_given_up;
    if (p_setting && ++b->plan_calls == p_calls_before) {
        p_open_plans(rt, b);
        b->plan_calls = p_calls_before - 1;
    }
    return b->plans && !b->plans->is_given_up;
}
/// The same for machine code, which does not count the calls that a function gets on its short way: from now on every call takes the long one.
static P_SMALL bool p_will_ask(JSRuntime *rt, JSFunctionBytecode *b)
{
    if (p_setting && !b->plans) {
        p_open_plans(rt, b);
        b->plan_calls = 0;
    }
    return p_asks(rt, b);
}

/// Every runtime of a process reads the same, so only the first one writes.
static P_SMALL void p_read_switch(void)
{
    const char *text = getenv("LOKMA_REHEARSE");
    const int setting = text ? atoi(text) : P_IS_ON;

    if (!text || setting == p_setting)
        return;
    p_calls_before = setting == 2 ? 1 : 60;
    p_probation = setting == 2 ? 0 : 4;
    p_setting = setting;
}
