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
static uint32_t p_calls_before = 60;
static uint32_t p_probation = 4;
/// So many rehearsals in a row without a plan are enough.
static uint32_t p_refusals = 6;
enum { P_MOST_TRIES = 24, P_MOST_SENT_BACK = 8, P_EACH = 4096, P_MOST_MISSES = 256 };

#ifdef P_COUNTS
/// What happened, for the tests.
static struct PCounts { uint64_t rehearsals, plans, answers, misses, compared, differ, given_up; const char *why; } p_counts;
#define P_COUNT_ONE(what) (p_counts.what++)
#ifndef P_SAY_WHY
#define P_SAY_WHY(text) (p_counts.why = (text))
#endif
#else
#define P_COUNT_ONE(what) ((void)0)
#define P_SAY_WHY(text) ((void)0)
#endif

/// What a test does with a plan that was just made.
#ifndef P_PLAN_MADE
#define P_PLAN_MADE(ctx, function, this_obj, argc, argv, plan)
#endif

/// Two objects that have to be one and the same, or both new and alike. `seen` counts how often the walk has come to them.
typedef struct PPair {
    const JSObject *a, *b;
    int seen;
} PPair;
typedef struct PPairs {
    int count;
    PPair of[P_MOST_PAPERS];
} PPairs;

/// Whether two values are the same. `pairs` can be NULL if they are not two objects. Two objects that are not one go into the list of pairs, where their contents are compared later.
static P_SMALL bool p_is_alike_here(JSContext *ctx, PPairs *pairs, JSValueConst a, JSValueConst b)
{
    PKind kind = p_kind(a);

    if (JS_IsException(a) || JS_IsException(b))
        return false;
    if (kind != p_kind(b))
        return false;
    if (kind == P_OBJECT && JS_VALUE_GET_PTR(a) != JS_VALUE_GET_PTR(b)) {
        const PPair own = { JS_VALUE_GET_OBJ(a), JS_VALUE_GET_OBJ(b), 1 };
        for (int i = 0; i < pairs->count; i++)
            if (pairs->of[i].a == own.a || pairs->of[i].b == own.b)
                return pairs->of[i].seen++, pairs->of[i].a == own.a && pairs->of[i].b == own.b;
        if (pairs->count == P_MOST_PAPERS)
            return false;
        pairs->of[pairs->count++] = own;
        return true;
    }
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
/// Whether two different objects have the same layout, class, flags and values, as far as a plan can make them.
static P_SMALL bool p_is_alike_inside(JSContext *ctx, PPairs *pairs, const JSObject *a, const JSObject *b)
{
    const JSShape *sh = a->shape;

    if (p_word(a) != p_word(b) || a->is_prototype != b->is_prototype || a->first_weak_ref || b->first_weak_ref || (a->class_id != JS_CLASS_OBJECT && !(a->class_id == JS_CLASS_ARRAY && a->fast_array)))
        return false;
    if (sh != b->shape && !p_same_layout(a->shape, b->shape))
        return false;
    for (int i = 0; i < sh->prop_count; i++)
        if ((get_shape_prop(a->shape)[i].flags & JS_PROP_TMASK) || !p_is_alike_here(ctx, pairs, a->prop[i].u.value, b->prop[i].u.value))
            return false;
    if (a->class_id != JS_CLASS_ARRAY)
        return true;
    if (a->u.array.count != b->u.array.count)
        return false;
    for (uint32_t i = 0; i < a->u.array.count; i++)
        if (!p_is_alike_here(ctx, pairs, a->u.array.u.values[i], b->u.array.u.values[i]))
            return false;
    return true;
}
/// Whether the function and its plan have given the same. An object that was there has to be the very same one. New ones have to be alike in all that can be seen, and
/// connected in the same way. That they are new is seen by their counts: whoever else holds one is not on the walk.
static P_SMALL bool p_is_alike(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    if (JS_VALUE_GET_TAG(a) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(b) != JS_TAG_OBJECT || JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b))
        return p_is_alike_here(ctx, NULL, a, b);

    PPairs *pairs = js_malloc_rt(ctx->rt, sizeof(PPairs));
    bool is_same;
    if (!pairs)
        return false;
    pairs->count = 0;
    is_same = p_is_alike_here(ctx, pairs, a, b);
    for (int i = 0; i < pairs->count && is_same; i++)
        is_same = p_is_alike_inside(ctx, pairs, pairs->of[i].a, pairs->of[i].b);
    for (int i = 0; i < pairs->count && is_same; i++)
        is_same = JS_REF_COUNT(pairs->of[i].a) == pairs->of[i].seen && JS_REF_COUNT(pairs->of[i].b) == pairs->of[i].seen;
    js_free_rt(ctx->rt, pairs);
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
        p_give_up(rt, plans);
    }
    JS_FreeValue(ctx, answer);
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    return real;
}

/// Whether a function that had no answer may learn from this call. Its plans have to answer more calls than they miss, else it loses them for good: each miss has walked through all of them for
/// nothing. While it still learns nobody judges. A function without a plan gives up when it may not learn any more, and then its calls cost what they did before.
static P_SMALL bool p_may_learn(JSRuntime *rt, JSPlans *plans)
{
    if (plans->first && ++plans->misses == P_MOST_MISSES) {
        if (plans->answers < plans->misses) {
            p_give_up(rt, plans);
            return false;
        }
        plans->answers = plans->misses = 0;
    }
    if (plans->count == P_MOST_PLANS)
        return false;
    if (plans->rehearsals == P_MOST_TRIES || plans->refused >= p_refusals) {
        if (!plans->first)
            p_give_up(rt, plans);
        return false;
    }
    if (++plans->b->plan_calls < p_calls_before)
        return false;
    plans->b->plan_calls = 0;
    return true;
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
    if (!p_may_learn(rt, plans))
        return false;
    plans->rehearsals++;
    plans->refused++;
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
    plans->refused = 0;
    plans->answers = plans->misses = 0;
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
        plans->answers++;
        return likely(!plan->has_moved && !plan->on_probation && plan->hits % P_EACH) || p_doubt(caller, plans, plan, self, this_obj, argc, argv, ret);
    }
    return p_try(caller, function, this_obj, argc, argv, ret);
}

/// Whether a call has to ask p_answer().
static bool p_asks(JSRuntime *rt, JSFunctionBytecode *b)
{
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

static P_SMALL void p_read_switch_once(void)
{
    const char *setting = getenv("LOKMA_REHEARSE");

    if (setting)
        p_setting = atoi(setting);
    if (p_setting == 2) {
        p_calls_before = 1;
        p_probation = 0;
        p_refusals = P_MOST_TRIES;
    }
}
static void p_read_switch(void)
{
    static js_once_t once = JS_ONCE_INIT;
    js_once(&once, p_read_switch_once);
}
