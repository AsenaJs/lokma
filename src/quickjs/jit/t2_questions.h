/// The places that ask a function which only looks (T2Question, `ask`), as far as machine code needs C for them: what a place learns. A question that it
/// cannot answer goes the way that it would go without it.
///
/// A place learns from the table in front (T2Fast), which has answers that are told of every change. That table knows a question once the function
/// has been asked it, so a place learns what it is asked a second time. It never learns what is not told (T2Answer.is_told), and as soon as anything
/// is told JSRuntime.t2_changed is another number, and all that the places know is not known any more.
///
/// A place counts the function, the class, the prototypes of its kinds and what was in `ref`. The variable `ref` belongs to the function. All else that
/// an answer rests on is reached from these through values and layouts that tell when they change, so it lives as long as nothing is told, whether
/// the table still has the answer or not.

/// Stands for the captured variable of an answer that has read none.
static JSVarRef t2_none_read = { .pvalue = &t2_none_read.value, .value = { { .uint64 = 0 }, JS_TAG_UNDEFINED } };
#define T2_ADDRESS_BITS 48

/// Whether a place shall ask what is in a variable now: a function of two arguments that only looks. If it has been asked already, it is known by what
/// it knows them, and that has to be the prototype of the first and the second itself, and whether the table in front takes its answers. If not, its
/// text has to say that it looks at several things: the answer of one that asks a single question is found faster than remembered (T2_WORTH). All of
/// that is a guess about the place and not about the answer. Another function may be in the variable later.
static T2_SMALL bool t2_may_be_asked(JSValueConst func)
{
    enum { SEVERAL = 3 };
    static const uint8_t looks[] = { OP_in, OP_instanceof, OP_call_method, OP_get_array_el };
    int found = 0;

    if (T2_TAG(func) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(func)->class_id != JS_CLASS_BYTECODE_FUNCTION)
        return false;
    const JSFunctionBytecode *b = JS_VALUE_GET_OBJ(func)->u.func.function_bytecode;
    if (b->arg_count != 2 || !(b->t2 ? b->t2->only_looks : t2_may_only_look(b)))
        return false;
    if (b->t2 && b->t2->look_func)
        return b->t2->look_modes == (T2_BY_PROTO | T2_BY_SELF << 2) && b->t2->look_behind < T2_FRONT_TRIES;
    for (int at = 0; at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at))
        found += memchr(looks, b->byte_code_buf[at], sizeof(looks)) != NULL;
    return found >= SEVERAL;
}

static bool t2_has_read(const T2Question *q) { return q->ref != &t2_none_read; }

static void t2_start_question(T2Question *q)
{
    q->stamp = T2_NO_STAMP;
    q->func = q->second = NULL;
    q->ref = &t2_none_read;
    q->seen_bits = 0;
    q->seen_tag = JS_TAG_UNDEFINED;
    memset(q->nothing, 0, sizeof(q->nothing));
    memset(q->kinds, 0, sizeof(q->kinds));
}

static void t2_free_kind(JSRuntime *rt, uint64_t kind)
{
    uintptr_t proto = kind & ((1ull << T2_ADDRESS_BITS) - 1);

    if (proto)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, (void *)proto));
}

/// Lets go of what a place held. It holds something else already, or nothing, because this can run a script.
static void t2_free_question(JSRuntime *rt, const T2Question *q)
{
    if (!q->func)
        return;
    for (int i = 0; i < T2_KINDS * 2; i++)
        t2_free_kind(rt, q->kinds[i / 2][i & 1]);
    JS_FreeValueRT(rt, JS_MKPTR(q->seen_tag, (void *)q->seen_bits));
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, q->second));
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, q->func));
}

static void t2_empty_question(JSRuntime *rt, T2Question *q)
{
    T2Question old = *q;

    t2_start_question(q);
    q->waits = q->fruitless = 0;
    t2_free_question(rt, &old);
}

/// Whether what the place knows holds now. Only the kind is not asked.
static bool t2_question_holds(const JSRuntime *rt, const T2Question *q, const JSObject *func, const JSObject *second)
{
    return q->stamp == rt->t2_changed && q->func == func && q->second == second
        && *(const uint64_t *)&q->ref->pvalue->u == q->seen_bits && (int32_t)T2_TAG(*q->ref->pvalue) == q->seen_tag;
}

/// The place learns what the table in front has just said about `value`. If all four kinds of an answer are taken, one gives way, each in its turn. An
/// object that looks like nothing is not seen by its kind, so a runtime that has one teaches nothing. False if nothing was learned, or a kind was
/// forgotten for it, or all that the place knew, which had not held more often than the place waits now: that is no gain, learning costs as much as
/// two answers save.
static bool t2_learn_answer(JSRuntime *rt, T2Question *q, JSObject *func, JSValueConst value, JSObject *second, const T2Fast *e)
{
    JSObject *proto = T2_TAG(value) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(value)->shape->proto : NULL;
    int answer = JS_VALUE_GET_BOOL(e->answer), i = 0;
    uint64_t replaced = 0;
    T2Question old = *q;
    bool stays = t2_question_holds(rt, q, func, second) && (!e->ref || !t2_has_read(q) || q->ref == e->ref), is_gain = stays || !q->func || q->hits > q->waits + 2u;

    if (rt->t2_sees_nothing || (uintptr_t)proto >> T2_ADDRESS_BITS || (T2_TAG(value) != JS_TAG_OBJECT && !t2_is_null_or_undefined(value)))
        return false;
    if (!stays) {
        t2_start_question(q);
        q->stamp = rt->t2_changed;
        q->func = func;
        q->second = second;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, func));
        js_dup(JS_MKPTR(JS_TAG_OBJECT, second));
    }
    if (e->ref && !t2_has_read(q)) {
        q->ref = e->ref;
        q->seen_bits = e->ref_bits;
        q->seen_tag = e->ref_tag;
        js_dup(JS_MKPTR(q->seen_tag, (void *)q->seen_bits));
    }
    if (T2_TAG(value) == JS_TAG_OBJECT) {
        while (i < T2_KINDS && q->kinds[i][answer])
            i++;
        if (i == T2_KINDS) {
            i = q->fruitless % T2_KINDS;
            is_gain = false;
        }
        replaced = q->kinds[i][answer];
        q->kinds[i][answer] = t2_kind_of(JS_VALUE_GET_OBJ(value));
        if (proto)
            js_dup(JS_MKPTR(JS_TAG_OBJECT, proto));
    } else {
        q->nothing[T2_TAG(value) - JS_TAG_NULL] = 1 + answer;
    }
    t2_free_kind(rt, replaced);
    if (!stays)
        t2_free_question(rt, &old);
    return is_gain;
}

static JSValueConst t2_captured_at(const JSStackFrame *sf, uint32_t at) { return *(*(JSVarRef *const *)((const char *)sf->closure_refs + at))->pvalue; }

/// What the table in front says to a question that its place cannot answer, 1 or 0, or -1 if it knows nothing or something else than yes and no. The place
/// learns it. If that is no gain, it does not come here again before 0 other questions have passed that it cannot answer, the next time 1, then 3, 7
/// and so on up to 63. What it has answered itself counts for the function, which is asked no more if it is mostly asked for nothing.
static no_inline int t2_far_learn(JSContext *ctx, JSStackFrame *sf, const JSValue *value, T2Question *q)
{
    enum { MOST_TIMES_TWICE = 6, MOST = 255 };
    JSRuntime *rt = ctx->rt;
    const T2Looks *looks = t2_look_state(rt)->looks;
    const JSValue func = t2_captured_at(sf, q->func_at), second = t2_captured_at(sf, q->second_at), args[2] = { *value, second };
    T2Key keys[2];
    uint32_t slot;

    q->waits = (1 << min_int(q->fruitless, MOST_TIMES_TWICE)) - 1;
    q->fruitless += q->fruitless < MOST ? 1 : 1 - T2_KINDS;
    if (!looks || T2_TAG(func) != JS_TAG_OBJECT || T2_TAG(second) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(func)->class_id != JS_CLASS_BYTECODE_FUNCTION)
        return -1;
    JSObject *f = JS_VALUE_GET_OBJ(func);
    T2Code *code = f->u.func.function_bytecode->t2;
    if (!code || !code->only_looks || code->look_modes != (T2_BY_PROTO | T2_BY_SELF << 2) || !t2_keys_of(code->look_modes, 2, args, keys, &slot))
        return -1;
    slot = t2_fast_slot(f, keys[0].bits, keys[1].bits);
    for (int i = 0; i < 2; i++) {
        const T2Fast *e = &looks->fast[slot ^ i];
        if (e->func != f || e->stamp != rt->t2_changed + 2 || !t2_is_same_key(e->keys, keys, 2) || !t2_is_ref_same(e) || T2_TAG(e->answer) != JS_TAG_BOOL)
            continue;
        int answer = JS_VALUE_GET_BOOL(e->answer);
        t2_check_notes(e);
        code->look_hits += 1 + q->hits;
        if (t2_learn_answer(rt, q, f, args[0], JS_VALUE_GET_OBJ(second), e))
            q->waits = q->fruitless = 0;
        q->hits = 0;
        return answer;
    }
    return -1;
}

#ifndef NDEBUG
/// How many questions the places have answered, for the tests.
static uint64_t t2_place_hits;

static void t2_check_question(JSContext *ctx, JSStackFrame *sf, const JSValue *value, const uint8_t *pc)
{
    const T2Code *code = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode->t2;

    for (uint32_t i = 0; i < code->question_count; i++) {
        const T2Question *q = &t2_questions_of(code)[i];
        if (code->b->byte_code_buf + q->pc != pc)
            continue;
        int said = -1;
        if (!t2_place_holds(q, ctx->rt, sf->closure_refs, *(JSVarRef *const *)((const char *)sf->closure_refs + q->func_at)))
            return;
        if (t2_is_null_or_undefined(*value))
            said = q->nothing[T2_TAG(*value) - JS_TAG_NULL] - 1;
        for (int k = 0; k < T2_KINDS * 2 && T2_TAG(*value) == JS_TAG_OBJECT && said < 0; k++)
            if (q->kinds[k / 2][k & 1] == t2_kind_of(JS_VALUE_GET_OBJ(*value)))
                said = k & 1;
        if (said >= 0) {
            const JSValue args[2] = { *value, t2_captured_at(sf, q->second_at) };
            t2_place_hits++;
            t2_check_answer(ctx, q->func, 2, args, js_bool(said));
        }
        return;
    }
}
#endif
