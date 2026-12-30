/// The way into a function that has plans. What every plan takes for granted is asked here once, written by hand and the same for all: that the caller is of
/// the realm of the function, that it is no `new`, how many arguments there are, that the slots fit on the stack, and that nobody counts calls.
///
/// A new plan is on probation: the function runs as well, and both have to say the same. That begins with the call that the plan was made on. One difference, and
/// the function gets no plan any more. Later an answer is compared again each time that a plan has given twice as many, and at the latest after P_EACH. When JSRuntime.surroundings has moved, a plan goes back on probation.

/// LOKMA_REHEARSE: 0 no plans, 1 plans. For tests 2: a function is rehearsed at its second call, and a plan answers alone from its first answer on.
/// 3 and more: a seed. The rule of worth decides as with 1, only from the ninth call of a function on and by a clock that the seed makes up, so two runs make the same plans.
#ifndef P_IS_ON
#define P_IS_ON 0
#endif
static int p_setting = P_IS_ON;
/// The interpreter asks for plans of a function after so many calls, machine code when it has settled, see p_is_hot().
#ifdef LOKMA_CHECKED
static uint32_t p_calls_before = 2;
static uint32_t p_probation = 16;
#else
static uint32_t p_calls_before = 1000;
static uint32_t p_probation = 4;
#endif
/// So many rehearsals in a row without a plan are enough, and so many without one that wins something.
#ifdef LOKMA_CHECKED
static uint32_t p_refusals = 24, p_tries = 24;
#else
static uint32_t p_refusals = 6, p_tries = 8;
#endif
/// Whether plans have to be worth it. Tests want plans that are not.
#ifdef LOKMA_CHECKED
static bool p_is_strict;
#else
static bool p_is_strict = true;
#endif
enum { P_SEEDS = 3, P_PAUSE = 60, P_MOST_TRIES = 24, P_MOST_SENT_BACK = 8 };

/// The rule of worth. Nothing is guessed: a call that a plan answers changes nothing, so on probation the plan and the function both answer it against the clock.
/// The least of each counts, and the difference is what every later answer wins. A function has an account of what its plans have won and what questions without an answer and rehearsals have
/// cost. It can hold the price of P_DEPTH rehearsals. When it is as far below zero the function gets no plans any more. Nobody learns while plans take more than a quarter of what the runtime has.
/// Who has won something rehearses again when the calls without an answer would have won the price. All others live on the purse of the runtime: it begins with P_CREDIT, gets P_WAGE
/// at each end of the counter of interrupts, about 1/1000 of the time that scripts take, and one part in P_SHARE_OF_WINS of all that is won.
///
/// P_LOOKS calls are timed before the first rehearsal, and who takes less than P_LEAST ticks is not worth one. A plan costs P_DOOR ticks more than its lines, and P_ASK with P_LINE for each line where it has no answer. A call without any answer costs P_WAY_IN besides.
/// A rehearsal is timed once, so it is never booked with more than P_MOST_PRICE and P_MOST_STEP for each step: an interruption by the system would take the money of all others. The steps are what the counter of interrupts says, and when it began anew meanwhile, because the host was asked, none are counted.
#ifndef P_LEAST
#define P_LEAST 300
#endif
#ifndef P_DOOR
#define P_DOOR 160
#endif
#ifndef P_LOSERS
#define P_LOSERS 2
#endif
#ifndef P_MARGIN
#define P_MARGIN 600
#endif
#ifndef P_HEAVY
#define P_HEAVY 5000
#endif
#ifndef P_SURE
#define P_SURE 4
#endif
#ifndef P_SHARE_OF_WINS
#define P_SHARE_OF_WINS 16
#endif
#ifndef P_WAGE
#define P_WAGE 1500
#endif
enum { P_DESKS = 6, P_PATIENCE = 1000, P_LOOKS = 4, P_WAY_IN = 80, P_ASK = 40, P_LINE = 5, P_MOST_PRICE = 50000, P_MOST_STEP = 300, P_MOST_WIN = 1 << 24, P_DEPTH = 8 };

/// A clock that costs next to nothing, in parts of a quarter of a nanosecond or so. Only differences are used, and only to choose which functions keep plans: a clock that is slow, stands still or jumps can
/// cost time, but it never makes an answer wrong. With a seed the clock is a row of numbers that belongs to it, some of them jumps, so that each choice can be had and had again.
static inline int64_t p_ticks(JSPlanRoom *room)
{
    if (unlikely(room->seed)) {
        room->seed ^= room->seed << 13;
        room->seed ^= room->seed >> 7;
        room->seed ^= room->seed << 17;
        return room->seed >> 50;
    }
#ifdef __x86_64__
    return (int64_t)__builtin_ia32_rdtsc();
#else
    return (int64_t)js__hrtime_ns() * 4;
#endif
}
/// As long as a function has won nothing it is rehearsed after so many calls without an answer, and after twice as many each time that a rehearsal has given no plan.
static uint32_t p_pause(void) { return min_uint32(p_calls_before, P_PAUSE); }
/// A processor whose clock lies behind that of the one before counts as an interruption.
static int32_t p_ticks_since(JSPlanRoom *room, int64_t began)
{
    const uint64_t ticks = (uint64_t)(p_ticks(room) - began);
    return ticks < INT32_MAX ? (int32_t)ticks : INT32_MAX;
}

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
    JSValue x = JS_ToString(ctx, a), y = JS_IsException(x) ? x : JS_ToString(ctx, b);
    bool is_same = !JS_IsException(y) && !js_string_compare(JS_VALUE_GET_STRING(x), JS_VALUE_GET_STRING(y));
    if (JS_IsException(y))
        p_drop_exception(ctx);
    JS_FreeValue(ctx, x);
    JS_FreeValue(ctx, y);
    return is_same;
}
/// Whether two different objects have the same layout, class, flags and values, as far as a plan can make them.
static P_SMALL bool p_is_alike_inside(JSContext *ctx, PPairs *pairs, const JSObject *a, const JSObject *b)
{
    const JSShape *sh = a->shape;

    if (p_word(a) != p_word(b) || a->is_prototype != b->is_prototype || a->first_weak_ref || b->first_weak_ref || (a->class_id != JS_CLASS_OBJECT && a->class_id != JS_CLASS_ARRAY))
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

/// Whether the host has said stop where an answer was looked for. Then the call ends with it, and `ret` says so.
static bool p_is_stopped(JSPlanRoom *room, JSValue *ret)
{
    if (likely(!room->is_stopped))
        return false;
    room->is_stopped = false;
    *ret = JS_EXCEPTION;
    return true;
}

/// Opens or closes the way that leads the calls of a function here. When it is closed a call costs what it does without plans.
static P_SMALL void p_turn(JSPlans *plans, bool is_open)
{
    plans->is_given_up = !is_open;
#ifdef LOKMA_JIT
    for (T2Code *code = plans->b->t2_own; code; code = code == plans->b->t2 ? NULL : plans->b->t2) {
        code->asks_plans = is_open;
        code->small_frame = !is_open && !code->only_looks && code->fits_small_frame;
        j2_choose_entry(code);
    }
#endif
}
static P_SMALL void p_give_up(JSRuntime *rt, JSPlans *plans)
{
    P_COUNT_ONE(given_up);
    p_turn(plans, false);
    p_let_go(rt, plans);
}
/// Nobody can pay the first rehearsal of a function now. p_wake() lets it try again.
static P_SMALL void p_wait(JSRuntime *rt, JSPlans *plans)
{
    p_turn(plans, false);
    plans->waits = true;
    list_del(&plans->link);
    list_add_tail(&plans->link, &rt->plans->waiting);
}
/// The counter of interrupts is at its end.
static P_SMALL void p_wake(JSRuntime *rt)
{
    JSPlanRoom *room = rt->plans;

    if (!room)
        return;
    room->purse += P_WAGE;
    if (room->purse <= 0 || list_empty(&room->waiting))
        return;
    JSPlans *plans = list_entry(room->waiting.next, JSPlans, link);
    list_del(&plans->link);
    list_add_tail(&plans->link, &room->all);
    plans->waits = false;
    plans->b->plan_calls = P_PAUSE << p_refusals;
    p_turn(plans, true);
}

/// Gives up if the plans of a function have cost too much.
static P_SMALL bool p_weigh(JSRuntime *rt, JSPlans *plans)
{
    if (!p_is_strict || !plans->price || plans->account >= -(int64_t)P_DEPTH * plans->price)
        return false;
    p_give_up(rt, plans);
    return true;
}

/// Runs a function as if it had no plans. The caller holds its bytecode, all else may be gone behind it.
static P_SMALL JSValue p_run_past(JSContext *ctx, JSFunctionBytecode *b, JSValue function, JSValueConst this_obj, int argc, JSValueConst *argv, int32_t *ticks)
{
    JSPlanRoom *room = ctx->rt->plans;

    room->runs_itself = b;
    const int64_t began = p_ticks(room);
    JSValue answer = JS_CallInternal(ctx, function, this_obj, JS_UNDEFINED, argc, argv, JS_CALL_FLAG_COPY_ARGV);
    *ticks = p_ticks_since(room, began);
    room->runs_itself = NULL;
    return answer;
}

/// Times a call before the first rehearsal. A function that is done in no time gets none.
static P_SMALL JSValue p_look(JSContext *ctx, JSPlans *plans, JSValue function, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    JSFunctionBytecode *b = plans->b;
    int32_t ticks;

    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    plans->is_timed = true;
    JSValue answer = p_run_past(ctx, b, function, this_obj, argc, argv, &ticks);
    plans->is_timed = false;
    plans->looked = plans->looks ? min_int(plans->looked, ticks) : ticks;
    if (++plans->looks == P_LOOKS && plans->looked < P_LEAST)
        p_give_up(ctx->rt, plans);
    JS_FreeValueRT(ctx->rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    return answer;
}

/// What an answer of a plan saves. It has to win more than what the two times can be wrong by, and that grows with its own. Whoever was interrupted each time has INT32_MAX, which says nothing about a plan or a function: neither loses nor wins without limit.
static P_SMALL int32_t p_wins_of(int32_t with, int32_t without)
{
    const int64_t wins = (int64_t)without - with - min_int(with, P_MARGIN) - P_DOOR;
    return (int32_t)max_int64(min_int64(wins, P_MOST_WIN), -P_MOST_PRICE);
}

/// Runs a plan that fits and then the function, and hands out what the function says. The first time all other plans are shut, because a wrong plan inside of the function would make both wrong in
/// the same way, and nothing is timed. False if there was no memory for the plan. A stop of the host says nothing about the plan.
static P_SMALL bool p_run_beside(JSContext *ctx, JSPlans *plans, PPlan *plan, JSValue function, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue *ret)
{
    JSRuntime *rt = ctx->rt;
    JSPlanRoom *room = rt->plans;
    JSFunctionBytecode *b = plans->b;
    const bool was_shut = room->is_shut, is_first = plan->hits == 1;
    const int64_t began = p_ticks(room);
    JSValue answer;
    int32_t with, without;

    if (!p_replay(ctx, plan, function, this_obj, argv, &answer))
        return p_is_stopped(room, ret);
    with = p_ticks_since(room, began);
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    room->is_shut = is_first || was_shut;
    *ret = p_run_past(ctx, b, function, this_obj, argc, argv, &without);
    room->is_shut = was_shut;
    P_COUNT_ONE(compared);
    const bool is_alike = p_is_alike(ctx, answer, *ret), is_stopped = JS_IsException(*ret) && JS_IsUncatchableError(rt->current_exception);
    if (room->is_stopped) {
        JS_FreeValue(ctx, *ret);
        p_is_stopped(room, ret);
    } else if (!is_alike && !is_stopped) {
        P_COUNT_ONE(differ);
#ifdef LOKMA_CHECKED
        checked_ends(ctx, b, "a plan says something else than its function");
#endif
        p_give_up(rt, plans);
    }
    JS_FreeValue(ctx, answer);
    for (PPlan *one = plans->first; one; one = one->next) {
        if (one != plan)
            continue;
        if (!is_first) {
            plan->least_with = min_int(plan->least_with, with);
            plan->least_without = min_int(plan->least_without, without);
        }
        plan->on_probation -= plan->on_probation != 0;
        if (plan->on_probation)
            break;
        plan->again = plan->hits + min_uint32(plan->hits, P_EACH);
        plan->wins = p_is_strict ? p_wins_of(plan->least_with, plan->least_without) : 1;
        if (plan->wins > 0) {
            plans->wins = p_is_strict ? plan->wins : 0;
            plans->fruitless = 0;
        } else if (!plans->wins && plans->fruitless >= P_LOSERS) {
            p_give_up(rt, plans);
        }
        break;
    }
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    return true;
}

/// Whether a function that had no answer may be rehearsed on this call. A function without a plan gives up when it may not learn any more, and then its calls cost what they did before.
static P_SMALL bool p_may_learn(JSRuntime *rt, JSPlans *plans)
{
    if (plans->is_timed || plans->count == P_MOST_PLANS || (p_is_strict && rt->plans->bytes > rt->malloc_state.malloc_size / 4))
        return false;
    if (plans->fruitless >= p_tries || plans->refused >= p_refusals) {
        if (!plans->first)
            p_give_up(rt, plans);
        return false;
    }
    if (plans->wins)
        return plans->missed >= (int64_t)P_SURE * plans->price * (1 + plans->fruitless);
    if (++plans->b->plan_calls < p_pause() << (p_is_strict ? plans->refused : 0))
        return false;
    if (plans->looks == P_LOOKS && !plans->is_settled && plans->b->plan_calls < P_PATIENCE)
        return false;
    if (p_is_strict && plans->looks == P_LOOKS && rt->plans->purse <= 0) {
        plans->b->plan_calls = 0;
        if (!plans->first)
            p_wait(rt, plans);
        return false;
    }
    return true;
}

/// Makes one more plan, if that is worth it. The call that it was made on is the first that it answers on probation. `walked`: what the questions of the plans that did not fit have cost.
static P_SMALL bool p_try(JSContext *caller, JSObject *function, JSValueConst this_obj, int argc, JSValueConst *argv, int walked, JSValue *ret)
{
    JSFunctionBytecode *b = function->u.func.function_bytecode;
    JSPlans *plans = b->plans;
    JSRuntime *rt = caller->rt;
    JSValue self = JS_MKPTR(JS_TAG_OBJECT, function);
    const char *why;

    P_COUNT_ONE(misses);
    plans->account = min_int64(plans->account, (int64_t)P_DEPTH * plans->price) - walked - P_WAY_IN;
    plans->missed += plans->wins;
    if (p_weigh(rt, plans) || !p_may_learn(rt, plans))
        return false;
    if (p_is_strict && plans->looks < P_LOOKS) {
        *ret = p_look(caller, plans, self, this_obj, argc, argv);
        return true;
    }
    b->plan_calls = 0;
    plans->fruitless++;
    plans->refused++;
    rt->plans->is_shut = true;
    const int before = caller->interrupt_counter;
    const int64_t began = p_ticks(rt->plans);
    PPlan *plan = p_rehearse(caller, self, this_obj, argc, argv, &why);
    plans->price = min_int(p_ticks_since(rt->plans, began), P_MOST_PRICE + P_MOST_STEP * max_int(0, before - caller->interrupt_counter));
    rt->plans->is_shut = false;
    plans->account -= plans->price;
    plans->missed = 0;
    if (!plans->wins)
        rt->plans->purse -= plans->price;
    P_COUNT_ONE(rehearsals);
    P_SAY_WHY(why);
    if (!plan)
        return p_is_stopped(rt->plans, ret);
    P_COUNT_ONE(plans);
    plan->next = plans->first;
    plans->first = plan;
    plans->count++;
    plans->refused = 0;
    plan->on_probation = p_probation;
    plan->least_with = plan->least_without = INT32_MAX;
    plan->wins = !p_probation;
    P_PLAN_MADE(caller, function, this_obj, argc, argv, plan);
    if (!p_probation || js_check_stack_overflow(rt, p_stack_of(plan)))
        return false;
    plan->hits++;
    return p_run_beside(caller, plans, plan, self, this_obj, argc, argv, ret);
}

/// A plan has given `answer`, and it is not known whether it can be trusted, or whether it is worth it. False if the function has to run.
static P_SMALL bool p_doubt(JSContext *caller, JSPlans *plans, PPlan *plan, JSValue self, JSValueConst this_obj, int argc, JSValueConst *argv, JSValue *answer)
{
    if (plan->has_moved) {
        plan->has_moved = false;
        plan->on_probation = p_probation;
        plan->least_with = plan->least_without = INT32_MAX;
        plan->wins = !p_probation;
        if (++plan->sent_back > P_MOST_SENT_BACK) {
            JS_FreeValue(caller, *answer);
            p_give_up(caller->rt, plans);
            return false;
        }
    }
    if (plan->on_probation || plan->hits == plan->again) {
        JS_FreeValue(caller, *answer);
        return p_run_beside(caller, plans, plan, self, this_obj, argc, argv, answer);
    }
    if (!p_weigh(caller->rt, plans) && plan != plans->first) {
        PPlan **place = &plans->first;
        while (*place != plan)
            place = &(*place)->next;
        *place = plan->next;
        plan->next = plans->first;
        plans->first = plan;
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
    int walked = 0;
    for (PPlan *plan = plans->first; plan; plan = plan->next) {
        if (plan->argc != argc || js_check_stack_overflow(rt, p_stack_of(plan)))
            continue;
        if (!p_replay(caller, plan, self, this_obj, argv, ret)) {
            if (unlikely(p_is_stopped(room, ret)))
                return true;
            walked += P_ASK + P_LINE * plan->failed_at;
            continue;
        }
        P_COUNT_ONE(answers);
        plan->hits++;
        plans->account += plan->wins - walked;
        room->purse += plan->wins / P_SHARE_OF_WINS;
        return likely(!plan->has_moved && plan->wins > walked && plan->hits != plan->again) || p_doubt(caller, plans, plan, self, this_obj, argc, argv, ret);
    }
    return p_try(caller, function, this_obj, argc, argv, walked, ret);
}

/// Whether a runtime is large enough for rehearsals: a desk would be more than a sixth of what a small one has, and whoever limits its memory may count it. A function that has run often in a small one gets no plans.
static P_SMALL bool p_has_room(const JSRuntime *rt) { return !p_is_strict || p_setting >= P_SEEDS || rt->malloc_state.malloc_size >= P_DESKS * sizeof(PDesk); }

static P_SMALL void p_begin(JSRuntime *rt, JSFunctionBytecode *b)
{
    const bool is_first = !rt->plans;

    p_open_plans(rt, b);
    if (is_first && rt->plans && p_setting >= P_SEEDS)
        rt->plans->seed = p_setting * 0x9e3779b97f4a7c15;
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
    if (p_setting && ++b->plan_calls == p_calls_before && p_has_room(rt)) {
        p_begin(rt, b);
        b->plan_calls = p_pause() - 1;
        if (b->plans)
            b->plans->is_settled = true;
    }
    return b->plans && !b->plans->is_given_up;
}
/// The same for new machine code, which does not count calls on its short way.
static P_SMALL bool p_will_ask(JSRuntime *rt, JSFunctionBytecode *b)
{
    if (p_setting && !b->plans && p_calls_before <= P_PAUSE) {
        p_begin(rt, b);
        b->plan_calls = 0;
        if (b->plans)
            b->plans->is_settled = true;
    }
    return b->plans && !b->plans->is_given_up;
}
/// Machine code has run a function so often that it is judged soon, or it has been: then its calls inside of others are where they stay. Before that its time says little about what it will cost, only whether it is heavy.
static P_SMALL void p_is_hot(JSRuntime *rt, JSFunctionBytecode *b, bool is_settled)
{
    if (!b->plans && p_setting && b->func_kind == JS_FUNC_NORMAL && p_has_room(rt)) {
        p_begin(rt, b);
        b->plan_calls = 0;
        if (b->plans && !b->plans->is_given_up)
            p_turn(b->plans, true);
    }
    if (is_settled && b->plans && !b->plans->is_settled) {
        b->plans->is_settled = true;
        b->plans->looks = 0;
        b->plan_calls = 0;
    }
}
/// Whether a function takes so long that a call of it inside of another one saves next to nothing, while its plans would never be asked there.
static P_SMALL bool p_is_heavy(const JSFunctionBytecode *b) { return b->plans && !b->plans->is_given_up && b->plans->looked > P_HEAVY; }

static P_SMALL void p_read_switch_once(void)
{
    const char *setting = getenv("LOKMA_REHEARSE");

    if (setting)
        p_setting = atoi(setting);
    if (p_setting >= P_SEEDS)
        p_calls_before = 8;
    if (p_setting == 2) {
        p_calls_before = 1;
        p_probation = 0;
        p_refusals = p_tries = P_MOST_TRIES;
        p_is_strict = false;
    }
}
static void p_read_switch(void)
{
    static js_once_t once = JS_ONCE_INIT;
    js_once(&once, p_read_switch_once);
}
