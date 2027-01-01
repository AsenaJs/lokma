/// What the operations of t2_ops.h call: caches of properties, calls, the slow half of arithmetic, and one function for each
/// instruction that has no operation of its own.


#include "t2_layout.h"

#if defined(__OPTIMIZE__) && defined(NDEBUG)
/// Nobody defines this function. A call that is left after the optimizer has seen the flags stops the compiler.
__attribute__((error("a flag that the machine code reads has moved: change its mask in t2_layout.h and run src/quickjs/jit/stencils.ts"))) void t2_flag_has_moved(void);
#else
#define t2_flag_has_moved() abort()
#endif

/// Sets each flag alone in an empty object or text and compares what is there with its mask. In an optimized build the compiler knows
/// all answers and nothing is left of it, in any other build it runs once before the first runtime.
static inline __attribute__((always_inline)) void t2_check_flags(void)
{
#define T2_CHECK_FLAG(type, word, at, mask, ...) do { \
        union { type whole; word words[sizeof(type) / sizeof(word)]; } alone = { .words = { 0 } }; \
        alone.whole.__VA_ARGS__; \
        if (alone.words[(at) / sizeof(word)] != (mask)) t2_flag_has_moved(); \
    } while (0)
    T2_CHECK_FLAG(JSObject, uint16_t, T2_FLAGS_AT, T2_IS_PROTOTYPE, is_prototype = 1);
    T2_CHECK_FLAG(JSObject, uint16_t, T2_FLAGS_AT, T2_IS_EXTENSIBLE, extensible = 1);
    T2_CHECK_FLAG(JSObject, uint16_t, T2_FLAGS_AT, T2_IS_FAST, fast_array = 1);
    T2_CHECK_FLAG(JSObject, uint16_t, T2_FLAGS_AT, T2_IS_HTMLDDA, is_HTMLDDA = 1);
    T2_CHECK_FLAG(JSObject, uint16_t, T2_FLAGS_AT, 0x0020, is_constructor = 1);
    T2_CHECK_FLAG(JSString, uint32_t, 0, T2_LENGTH, len = T2_LENGTH);
    T2_CHECK_FLAG(JSString, uint32_t, T2_NAME_AT, T2_NAME, atom_type = 3);
    T2_CHECK_FLAG(JSString, uint32_t, T2_NAME_AT, T2_TEXT_NAME, atom_type = JS_ATOM_TYPE_STRING);
#undef T2_CHECK_FLAG
}

#define T2_X_LAZY_SHIFT 10
#define T2_X_LAZY_BITS 18
#define T2_X_OWNS_A (1u << 28)
#define T2_X_OWNS_B (1u << 29)
#define T2_X_NUMBER_B (1u << 30)
#define T2_X_VARIABLE (1u << 31)
/// The two last bits for an element of a captured variable, which has no use for what they say elsewhere: how long the instruction between
/// `get_var_ref` and `get_array_el` is, so that a variable without a value is found, and the place of its error.
#define T2_X_KEY_SHIFT 30
/// What a debug build expects at a place that a `return` leaves behind.
#define T2_NO_MARK ((uintptr_t)1)
#define T2_MARK_OF(value) ((uintptr_t)(value) + 2)

static const uint64_t *t2_entry(T2Code *code, uint32_t pc);

/// From now on a call of `b` runs `code`, beginning at `start`. After a code is born this is the only place where either of the two changes, and only
/// t2_free_code() ends it. Whoever remembers them for a call has to hear of both.
static void t2_run_from(JSFunctionBytecode *b, T2Code *code, const char *start)
{
    code->start = start;
    b->t2 = code;
}

/// The counter of interrupts gets back what is left of it, but nobody takes back a stop that somebody wants, or steps that were counted. The realm of the run may have gone since.
static void t2_end_watched_run(JSRuntime *rt)
{
    T2Watch *w = rt->t2_watch;
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (ctx == w->ctx && ctx->interrupt_counter > JS_INTERRUPT_STEPS)
            ctx->interrupt_counter = w->counter;
    }
    w->ctx = NULL;
}

/// The host is asked now, and the counter begins anew.
static void t2_leave_watched_run(JSContext *ctx)
{
    if (ctx->rt->t2_watch->ctx == ctx)
        ctx->rt->t2_watch->ctx = NULL;
}

/// Whether a watched run is under way. Counts for it what a call or a turn takes from the counter of interrupts, and ends it when it is over, when it
/// takes too long, when somebody wants a stop, or when enough steps were counted (js_count_steps).
static no_inline bool t2_is_watched(JSContext *ctx)
{
    T2Watch *w = ctx->rt->t2_watch;
    if (!w || w->ctx != ctx)
        return false;
    if (ctx->interrupt_counter > JS_INTERRUPT_STEPS && (uintptr_t)__builtin_frame_address(0) <= w->begin && --w->counter > 1 && --w->left > 0)
        return true;
    t2_end_watched_run(ctx->rt);
    return false;
}

/// Whether the counter stands at its end only because of a watched run, so that nobody has to be asked yet.
static bool t2_is_only_watched(JSContext *ctx)
{
    if (ctx->rt->t2_watch->ctx != ctx)
        return false;
    if (t2_is_watched(ctx))
        ctx->interrupt_counter = 1;
    return ctx->interrupt_counter > 0;
}

/// The place of a call among the notes, or a free one if `makes`, or NULL.
static T2Note *t2_note_of(T2Watch *w, const uint8_t *pc, bool makes)
{
    T2Note *first = &w->notes[(uintptr_t)pc * 0x9e3779b97f4a7c15u >> 32 & (T2_NOTES - 1)], *is_free = NULL;
    for (T2Note *note = first; note < first + T2_NOTE_TRIES; note++) {
        if (note->pc == pc)
            return note;
        if (!note->pc && !is_free)
            is_free = note;
    }
    return makes ? is_free : NULL;
}

static void t2_drop_note(JSRuntime *rt, T2Note *note)
{
    JSFunctionBytecode *met = note->met;
    *note = (T2Note){ 0 };
    if (met)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, met));
}

/// The call that ends at `pc` meets `function` in a watched run.
static void t2_take_note(JSRuntime *rt, const uint8_t *pc, JSValueConst function)
{
    if (T2_TAG(function) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(function)->class_id != JS_CLASS_BYTECODE_FUNCTION)
        return;
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(function)->u.func.function_bytecode;
    T2Note *note = t2_note_of(rt->t2_watch, pc, true);
    if (!note)
        return;
    if (note->met == b) {
        note->times++;
    } else if (++note->others > note->times) {
        t2_drop_note(rt, note);
        JS_REF_COUNT_INC(b);
        *note = (T2Note){ .pc = pc, .met = b, .times = 1 };
    }
}

/// A function that could get a second listing has run often. The run that begins now is watched, `begin` is the frame of whoever says so. If one around it is
/// watched, that one goes on, and its calls leave notes for both. The mark lies `SLACK` bytes higher than `begin`: on arm64 a frame begins below the registers
/// that it saves, so what the run calls next can stand a little higher than who began it. Its caller is further away, a `JSStackFrame` lies between them.
static bool t2_begin_watched_run(T2Code *code, const JSStackFrame *sf, uintptr_t begin)
{
    enum { SLACK = 128 };
    JSContext *ctx = code->b->realm;
    JSRuntime *rt = ctx->rt;
    T2Watch *w = rt->t2_watch;

    if (!w && !(w = rt->t2_watch = js_mallocz_rt(rt, sizeof(T2Watch))))
        return false;
    if (w->ctx && begin > w->begin)
        t2_end_watched_run(rt);
    if (!w->ctx && ctx->interrupt_counter > 1) {
        w->ctx = ctx;
        w->counter = ctx->interrupt_counter;
        w->left = T2_MOST_WATCHED;
        w->begin = begin + SLACK;
        w->frame = sf;
        ctx->interrupt_counter = 1;
    }
    return w->ctx == ctx;
}

/// The function has waited in the middle of a watched run and goes on now. async_func_go_on() still takes one from the counter behind this.
static no_inline __attribute__((cold)) void t2_watch_on(T2Code *code, const JSStackFrame *sf)
{
    if (t2_begin_watched_run(code, sf, (uintptr_t)__builtin_frame_address(0)))
        code->b->realm->interrupt_counter = 2;
}

/// The async function has gone out, at an `await` or at its end. If its run was watched, that is over until it goes on.
static void t2_watch_no_more(JSRuntime *rt, const JSAsyncFunctionState *s)
{
    if (unlikely(s->t2_near >= T2_WATCHED_LAST) && rt->t2_watch && rt->t2_watch->ctx && rt->t2_watch->frame == &s->frame)
        t2_end_watched_run(rt);
}

/// Second listings have gone. Who found no room counts its runs once more, from the beginning.
static void t2_ask_again(JSRuntime *rt)
{
    struct list_head *el;
    rt->t2_has_room_again = false;
    list_for_each(el, &rt->t2_codes) {
        T2Code *code = list_entry(el, T2Code, link);
        if (code->waits_for_room) {
            code->waits_for_room = false;
            code->watched = 0;
            code->runs_left = t2_runs_before;
            t2_run_from(code->b, code, code->base);
        }
    }
}

/// A function has run often enough to be worth a thought: whether it gets a second listing (t2_inline.h). Before that some of its runs are watched.
/// Then its runs are not counted any more: a call begins behind the operation that counts, or in the code of the second listing. Whoever is in the
/// code already goes on in it. While modules are linked the async function of one is called like any other: then its frame belongs to no JSAsyncFunctionState.
static no_inline __attribute__((cold)) void t2_judge(JSStackFrame *sf)
{
    T2Code *code = sf->t2_code;
    const uint64_t *first = t2_entry(code, 0);
    assert(first != NULL && code->start == code->base);
    if (code->waits_for_second) {
        t2_run_from(code->b->parts ? code->b->parts->list[0].code : code->b, code, (const char *)first);
        j2_judge(code);
#ifdef LOKMA_PLANS
        p_is_hot(code->b->realm->rt, code->b->parts ? code->b->parts->list[0].code : code->b, true);
#endif
        return;
    }
    if (code->b->realm->rt->t2_has_room_again)
        t2_ask_again(code->b->realm->rt);
    code->waits_for_room = t2_can_have_second(code) && code->b->realm->rt->t2_second_bytes >= t2_second_room;
    if (!code->waits_for_room && t2_can_have_second(code) && code->watched < t2_runs_watched) {
        code->runs_left = t2_runs_apart;
#ifdef LOKMA_PLANS
        p_is_hot(code->b->realm->rt, code->b, false);
#endif
        if (t2_begin_watched_run(code, sf, (uintptr_t)__builtin_frame_address(0))) {
            code->watched++;
            if (code->b->func_kind == JS_FUNC_ASYNC && sf->cur_gc_obj) {
                container_of(sf, JSAsyncFunctionState, frame)->t2_near = T2_WATCHED_FRAME;
                if (code->watched >= t2_runs_watched)
                    code->runs_left = t2_runs_waited;
            }
        }
        return;
    }
    t2_run_from(code->b, code, (const char *)first);
    if (!code->waits_for_room)
        t2_make_second(code);
    if (code->b->t2 == code)
        j2_judge(code);
#ifdef LOKMA_PLANS
    p_is_hot(code->b->realm->rt, code->b, code->b->t2 == code);
#endif
}

/// An exception: the stack is as deep as `x` says. Places that hold no value yet, because the value is still only named, get
/// one, so that the interpreter can let go of all of them while it looks for the handler.
static no_inline __attribute__((cold)) JSValue t2_throw(JSStackFrame *sf, JSValue *fp, uint32_t x)
{
    JSFunctionBytecode *b = js_code_of(sf);
    JSValue *sp = fp + b->arg_count + b->var_count + (x & ((1u << T2_X_LAZY_SHIFT) - 1));
    uint32_t lazy = (x >> T2_X_LAZY_SHIFT) & ((1u << T2_X_LAZY_BITS) - 1);

    for (int i = 0; lazy; i++, lazy >>= 1)
        if (lazy & 1)
            sp[-1 - i] = JS_UNDEFINED;
    sf->cur_sp = sp;
    sf->t2_status = j2_begins_round(b->realm->rt, sf) ? T2_ROUND : T2_THROWN;
    return JS_EXCEPTION;
}

/// The interpreter goes on at `pc`.
static no_inline __attribute__((cold)) JSValue t2_leave(JSStackFrame *sf, JSValue *sp, const uint8_t *pc)
{
    sf->cur_pc = (uint8_t *)pc;
    sf->cur_sp = sp;
    sf->t2_status = T2_LEFT;
    return JS_EXCEPTION;
}

/// `index` is the number of a variable of the function, or for a captured one the distance of its place in bytes.
static no_inline __attribute__((cold)) void t2_throw_uninitialized(JSContext *ctx, JSStackFrame *sf, int index, bool is_ref, const uint8_t *pc)
{
    sf->cur_pc = (uint8_t *)pc;
    JS_ThrowReferenceErrorUninitialized2(is_ref ? ctx : sf->t2_caller, js_code_of(sf), is_ref ? index / (int)sizeof(JSVarRef *) : index, is_ref);
}

static no_inline __attribute__((cold)) int t2_read_uninitialized(JSContext *ctx, JSStackFrame *sf, int distance, JSValue *to, const uint8_t *pc)
{
    int index = distance / (int)sizeof(JSVarRef *);
    sf->cur_pc = (uint8_t *)pc;
    JSValue v = js_read_uninitialized(ctx, sf->closure_refs[index], js_code_of(sf)->closure_var[index].var_name);
    if (JS_IsException(v))
        return 1;
    *to = v;
    return 0;
}

static no_inline __attribute__((cold)) int t2_read_uninitialized_of(JSContext *ctx, JSStackFrame *sf, const JSValue *function, int distance, JSValue *to, const uint8_t *pc)
{
    const JSObject *p = JS_VALUE_GET_OBJ(*function);
    int index = distance / (int)sizeof(JSVarRef *);
    sf->cur_pc = (uint8_t *)pc;
    JSValue v = js_read_uninitialized(ctx, p->u.func.var_refs[index], p->u.func.function_bytecode->closure_var[index].var_name);
    if (JS_IsException(v))
        return 1;
    *to = v;
    return 0;
}

static no_inline int t2_poll(JSContext *ctx, JSStackFrame *sf, const uint8_t *pc)
{
    sf->cur_pc = (uint8_t *)pc;
    return js_counter_is_out(ctx) || j2_wants_round(ctx, sf, pc);
}

/// Each text is there only once among the names of the engine. The description of a symbol is none of them.
static bool t2_same_text(JSString *a, JSString *b)
{
    return a->len == b->len && !(a->atom_type == JS_ATOM_TYPE_STRING && b->atom_type == JS_ATOM_TYPE_STRING) && js_string_eq(a, b);
}

static no_inline bool t2_truth(JSContext *ctx, JSValueConst v)
{
    return JS_ToBool(ctx, v);
}

static no_inline int t2_operator(JSContext *ctx, JSValue *sp, int opcode)
{
    switch (opcode) {
    case OP_add: return js_add_slow(ctx, sp);
    case OP_shl: case OP_sar: case OP_and: case OP_or: case OP_xor: return js_binary_logic_slow(ctx, sp, opcode);
    case OP_shr: return js_shr_slow(ctx, sp);
    default: return js_binary_arith_slow(ctx, sp, opcode);
    }
}

/// Two texts of which the second is not empty, and the first only if the second is long. Short ones of 8 bits become a new text. If nobody but its place holds the first one, it may grow where it
/// lies: `JS_ConcatString2` decides that, and does the rest of the short ones.
static no_inline int t2_join_long(JSContext *ctx, JSValue *a, JSValue *b, JSValue *d, uint32_t x)
{
    JSValue left = *a, right = *b, made;
    JSString *p = JS_VALUE_GET_STRING(left), *q = JS_VALUE_GET_STRING(right);
    bool owns_left = x & T2_X_OWNS_A, owns_right = x & T2_X_OWNS_B;
    if (owns_left && !JS_IsUndefined(made = js_grow_captured(ctx, left, right))) {
        if (owns_right)
            JS_FreeValueRT(ctx->rt, right);
        *d = made;
        return 0;
    }
    if (q->len > JS_STRING_ROPE_SHORT_LEN || p->len > JS_STRING_ROPE_SHORT2_LEN || p->is_wide_char || q->is_wide_char || (owns_left && JS_REF_COUNT(p) == 1)) {
        left = owns_left ? left : js_dup(left);
        right = owns_right ? right : js_dup(right);
        made = q->len > JS_STRING_ROPE_SHORT_LEN || p->len > JS_STRING_ROPE_SHORT2_LEN ? JS_ConcatString(ctx, left, right) : JS_ConcatString2(ctx, left, right);
        if (unlikely(JS_IsException(made)))
            return -1;
        *d = made;
        return 0;
    }
    JSString *text = js_alloc_string(ctx, p->len + q->len, 0);
    if (likely(text != NULL)) {
        memcpy(str8(text), str8(p), p->len);
        memcpy(str8(text) + p->len, str8(q), q->len);
        str8(text)[text->len] = '\0';
    }
    if (owns_left)
        JS_FreeValueRT(ctx->rt, left);
    if (owns_right)
        JS_FreeValueRT(ctx->rt, right);
    if (unlikely(!text))
        return -1;
    *d = JS_MKPTR(JS_TAG_STRING, text);
    return 0;
}

/// Two texts are most of what `t2_binary_slow` is asked for. If one of them is empty, the other one is the answer. But a template begins with an empty text, and more
/// comes behind its first part: a long one becomes a rope, or each step would copy it.
static no_inline int t2_join(JSContext *ctx, JSValue *a, JSValue *b, JSValue *d, uint32_t x)
{
    JSValue kept = *a, gone = *b;
    bool owns_kept = x & T2_X_OWNS_A, owns_gone = x & T2_X_OWNS_B;
    if (JS_VALUE_GET_STRING(gone)->len != 0) {
        if (JS_VALUE_GET_STRING(kept)->len != 0 || JS_VALUE_GET_STRING(gone)->len > JS_STRING_ROPE_SHORT_LEN)
            return t2_join_long(ctx, a, b, d, x);
        kept = *b, gone = *a;
        owns_kept = x & T2_X_OWNS_B, owns_gone = x & T2_X_OWNS_A;
    }
    *d = owns_kept ? kept : js_dup(kept);
    if (owns_gone)
        JS_FreeValueRT(ctx->rt, gone);
    return 0;
}

static no_inline int t2_binary_slow(JSContext *ctx, JSStackFrame *sf, JSValue *fp, int32_t a, int32_t b, int32_t d, uint32_t x, const uint8_t *pc, int opcode)
{
    JSValue pair[2];

#define AT(offset) (*(JSValue *)((char *)fp + (offset)))
    sf->cur_pc = (uint8_t *)pc;
    if (opcode == OP_add && T2_TAG(AT(a)) == JS_TAG_STRING && !(x & T2_X_NUMBER_B) && T2_TAG(AT(b)) == JS_TAG_STRING)
        return t2_join(ctx, &AT(a), &AT(b), &AT(d), x);
    pair[0] = x & T2_X_OWNS_A ? AT(a) : js_dup(AT(a));
    pair[1] = x & T2_X_NUMBER_B ? js_int32(b) : x & T2_X_OWNS_B ? AT(b) : js_dup(AT(b));
    if (t2_operator(ctx, pair + 2, opcode))
        return -1;
    AT(d) = pair[0];
    return 0;
}

/// Whether `x & b` is not 0 when `x` is no whole number, or -1 if there is an exception.
static no_inline int t2_and_slow(JSContext *ctx, JSStackFrame *sf, JSValue *fp, int32_t a, int32_t b, uint32_t x, const uint8_t *pc)
{
    JSValue pair[2];

    sf->cur_pc = (uint8_t *)pc;
    pair[0] = x & T2_X_OWNS_A ? AT(a) : js_dup(AT(a));
    pair[1] = js_int32(b);
    if (t2_operator(ctx, pair + 2, OP_and))
        return -1;
    return JS_VALUE_GET_INT(pair[0]) != 0;
}

/// A test counts here which way a call took, and how often `===` or a private name was left to C.
#ifndef T2_TAKES
#define T2_TAKES(way)
#endif

static no_inline int t2_compare_slow(JSContext *ctx, JSStackFrame *sf, JSValue *fp, int32_t a, int32_t b, uint32_t x, const uint8_t *pc, int opcode)
{
    JSValue pair[2], left = AT(a), right = x & T2_X_NUMBER_B ? js_int32(b) : AT(b);
    int result;

    if (opcode == OP_strict_eq) {
        T2_TAKES(COMPARED);
        if (T2_TAG(left) == T2_TAG(right) && T2_TAG(left) == JS_TAG_OBJECT)
            result = JS_VALUE_GET_PTR(left) == JS_VALUE_GET_PTR(right);
        else
            result = js_strict_eq(ctx, left, right);
        if (x & T2_X_OWNS_A)
            JS_FreeValue(ctx, left);
        if (x & T2_X_OWNS_B)
            JS_FreeValue(ctx, right);
        return result;
    }
    double p, q;
    if (T2_TAG(left) == JS_TAG_FLOAT64) p = JS_VALUE_GET_FLOAT64(left); else if (T2_TAG(left) == JS_TAG_INT) p = T2_INT(left); else goto other;
    if (T2_TAG(right) == JS_TAG_FLOAT64) q = JS_VALUE_GET_FLOAT64(right); else if (T2_TAG(right) == JS_TAG_INT) q = T2_INT(right); else goto other;
    switch (opcode) {
    case OP_lt: return p < q;
    case OP_lte: return p <= q;
    case OP_gt: return p > q;
    case OP_gte: return p >= q;
    default: return p == q;
    }
other:
    sf->cur_pc = (uint8_t *)pc;
    pair[0] = x & T2_X_OWNS_A ? left : js_dup(left);
    pair[1] = x & (T2_X_OWNS_B | T2_X_NUMBER_B) ? right : js_dup(right);
    if (opcode == OP_eq ? js_eq_slow(ctx, pair + 2, 0) : js_relational_slow(ctx, pair + 2, opcode))
        return -1;
    return JS_VALUE_GET_BOOL(pair[0]);
}

static no_inline int t2_increment_slow(JSContext *ctx, JSStackFrame *sf, JSValue *at, int step, const uint8_t *pc)
{
    JSValue v = js_dup(*at);

    sf->cur_pc = (uint8_t *)pc;
    if (js_unary_arith_slow(ctx, &v + 1, step > 0 ? OP_inc : OP_dec))
        return -1;
    set_value(ctx, at, v);
    return 0;
}

/// Lets go of what a call has met.
static void t2_empty_met(JSRuntime *rt, T2Met *met)
{
    void *what = met->what;
    *met = (T2Met){ 0 };
    if (t2_is_script(what))
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, what));
}

/// The call meets another function than the one that is noted. One that only the note still holds stays until the next full collection: a note frees nothing, because
/// what goes with a function could run a finalizer in the middle of an operation that says it runs no script.
static no_inline void t2_note_other(T2Met *met, JSObject *p)
{
    const bool is_script = p->class_id == JS_CLASS_BYTECODE_FUNCTION, was_script = t2_is_script(met->what);
    void *what = is_script ? (void *)p->u.func.function_bytecode : &t2_no_script;
    if (!is_script) {
        const void *engine = p->class_id == JS_CLASS_C_FUNCTION ? (const void *)p->u.cfunc.c_function.generic : &t2_no_script;
        met->engine = !met->engine || met->engine == engine ? engine : &t2_no_script;
    }
    if (met->what == what) {
        met->times++;
        return;
    }
    if (met->what && ++met->others <= met->times)
        return;
    if (was_script && JS_REF_COUNT(met->what) == 1)
        return;
    if (is_script)
        JS_REF_COUNT_INC(what);
    if (was_script)
        JS_REF_COUNT_DEC(met->what);
    *met = (T2Met){ .what = what, .times = 1, .others = met->others, .engine = met->engine };
}

static void t2_empty_way(JSRuntime *rt, T2Way *way)
{
    JSShape *shape = way->shape, *next = way->next_shape;

    way->shape = NULL;
    way->next_shape = NULL;
    way->holder = NULL;
    js_free_shape_null(rt, shape);
    js_free_shape_null(rt, next);
}

static inline void *t2_key(void *name, int kind)
{
    assert(name && !((uintptr_t)name & 7));
    return (char *)name + kind;
}

/// Whether the address of a key is that of a name, which the table may know. A text has to be one itself: `Symbol.for(text)` makes the block
/// of the text the symbol, and `Symbol.keyFor()` gives it back as a text. The kind of a block does not change as long as it is a name.
static inline bool t2_can_be_name(JSValueConst key)
{
    return T2_TAG(key) == JS_TAG_SYMBOL || (T2_TAG(key) == JS_TAG_STRING && T2_IS_NAME(JS_VALUE_GET_PTR(key)));
}

/// The bits of the hash that say the place, for every size of the table. A larger one takes more of them, so the two entries that lie side by side never meet
/// others when the table grows.
enum { T2_LOOKUP_SHIFT = 14 };

/// Where the table has room for what a name leads to in a shape. An address into the table is good until its holder asks the table again
/// or calls something that learns, lets go or collects: t2_look() and t2_learn() replace the table when it grows, before they give an address or take one, and a full collection when it shrinks.
static inline T2Known *t2_known(const JSRuntime *rt, const JSShape *shape, const void *key)
{
    uint32_t h = (uint32_t)(uintptr_t)shape * 0x9e3779b1u + (uint32_t)(uintptr_t)key * 0x2545f491u;
    _Static_assert(sizeof(T2Known) == 32, "the place in the table is counted in bytes");
    return (T2Known *)((char *)rt->t2_lookups + (h >> T2_LOOKUP_SHIFT & rt->t2_lookup_mask));
}

static inline bool t2_is_known(const T2Known *known, const JSShape *shape, const void *key)
{
    return known->shape == shape && known->key == key;
}

/// The other place that an entry may have. Only C looks there: two entries of the same place would else chase each other away.
static inline T2Known *t2_beside(const JSRuntime *rt, const T2Known *known)
{
    return &rt->t2_lookups[(known - rt->t2_lookups) ^ 1];
}

/// How many places the table has.
static inline uint32_t t2_places(const JSRuntime *rt) { return rt->t2_lookup_mask / sizeof(T2Known) + 1; }

/// Behind the places of the table: a bit for each one whose entry goes when a prototype changes. So a change costs what hangs on it and not the size of the table.
static inline uint64_t *t2_dependent(const JSRuntime *rt) { return (uint64_t *)&rt->t2_lookups[t2_places(rt)]; }

/// Writes a place of the table. What stood there is not let go of.
static void t2_put_known(JSRuntime *rt, T2Known *known, T2Known value)
{
    const uint32_t i = known - rt->t2_lookups;
    uint64_t *word = &t2_dependent(rt)[i / 64];
    *word = (*word & ~(1ull << i % 64)) | (uint64_t)(value.holder != NULL) << i % 64;
    *known = value;
}

#ifdef J2_ASKS
/// Asks the whole table: each entry lies where it is looked for, and each bit belongs to an entry that hangs on a prototype.
static no_inline void t2_ask_table(const JSRuntime *rt)
{
    for (uint32_t i = 0; rt->t2_lookups && i < t2_places(rt); i++) {
        const T2Known *known = &rt->t2_lookups[i];
        const bool depends = t2_dependent(rt)[i / 64] >> i % 64 & 1;
        if (depends != (known->holder != NULL) || (known->holder && !known->shape) || (known->shape && known->shape != known->key && (t2_known(rt, known->shape, known->key) - rt->t2_lookups | 1) != (i | 1))) {
            fprintf(stderr, "jit2 asks: the place %u of %u in the table is wrong: shape %p, holder %p, bit %d\n", i, t2_places(rt), (void *)known->shape, (void *)known->holder, depends);
            abort();
        }
    }
}
#endif

/// Behind those: for each two places that lie side by side a sign of somebody who has found them taken. It is made of the names of the layout and not of its address, so a layout
/// that dies and is built again has the same one.
static inline uint32_t *t2_turned_away(const JSRuntime *rt) { return (uint32_t *)&t2_dependent(rt)[t2_places(rt) / 64]; }

static inline uint32_t t2_sign_of(const JSRuntime *rt, const JSShape *shape, const void *key, uint32_t atom)
{
    const uint32_t name = atom == JS_ATOM_NULL ? (uint32_t)(uintptr_t)key : rt->atom_array[atom]->hash * 8 + ((uintptr_t)key & 7);
    return (shape->hash * 0x9e3779b1u + name * 0x2545f491u) & ~255u;
}

static T2Known *t2_new_table(JSRuntime *rt, uint32_t places) { return js_mallocz_rt(rt, places * sizeof(T2Known) + places / 8 + places / 2 * sizeof(uint32_t)); }

/// Gives the table another size. All entries go over: into a larger one they always fit, a smaller one is only made of an empty one. Without memory it stays as it is.
static no_inline bool t2_resize_table(JSRuntime *rt, uint32_t places)
{
    const uint32_t before = t2_places(rt);
    T2Known *old = rt->t2_lookups, *made = t2_new_table(rt, places);

    if (!made)
        return false;
    rt->t2_lookups = made;
    rt->t2_lookup_mask = (places - 1) * sizeof(T2Known);
    for (uint32_t i = 0; i < before; i++) {
        if (!old[i].shape)
            continue;
        T2Known *known = t2_known(rt, old[i].shape, old[i].key);
        if (known->shape)
            known = t2_beside(rt, known);
        assert(!known->shape && places > before);
        t2_put_known(rt, known, old[i]);
    }
    if (unlikely(t2_log))
        fprintf(t2_log, "table\t%u\n", places);
#ifdef J2_ASKS
    t2_ask_table(rt);
    for (uint32_t i = 0; i < before; i++)
        old[i].holder = (void *)8;
#endif
    js_free_rt(rt, old);
    return true;
}

/// `sign` has found the places at `known` taken. Whether that has happened to it before, more than 64 to 128 crowded questions ago: only then a larger table helps. A program that makes ever
/// new layouts, objects with names that are data, asks for each one a few times in a row and never again, and a larger table would only hold more dead ones. If not, `other` is remembered
/// when it is time for another one. The last byte of what is kept says when that was. `-DT2_RESIZES_OFTEN` is for tests: everybody counts, and each full collection gives back what has grown.
static bool t2_comes_back(JSRuntime *rt, const T2Known *known, uint32_t sign, uint32_t other)
{
    uint32_t *turned_away = &t2_turned_away(rt)[(known - rt->t2_lookups) / 2];
    const uint32_t now = rt->t2_misses / 64;
#ifdef T2_RESIZES_OFTEN
    return true;
#endif
    if ((*turned_away ^ sign) < 256)
        return (uint8_t)(now - *turned_away) > 1;
    if (!*turned_away || rt->t2_misses % 4 == 0)
        *turned_away = other | (uint8_t)now;
    return false;
}

/// An entry has met another one at its place again. If that comes often between two full collections the table gets twice the size. True if there is another table now.
static inline bool t2_grow_table(JSRuntime *rt)
{
    if (t2_places(rt) >= T2_MOST_LOOKUPS || ++rt->t2_crowded < t2_places(rt) / T2_CROWDED_PART)
        return false;
    rt->t2_crowded = 0;
    return t2_resize_table(rt, 2 * t2_places(rt));
}

/// A full collection has emptied the table. If nobody has learned anything since the last one the runtime is idle, and what the table has grown is given back.
static void t2_shrink_table(JSRuntime *rt, bool is_idle)
{
#ifdef T2_RESIZES_OFTEN
    is_idle = true;
#endif
    rt->t2_crowded = 0;
    if (is_idle && t2_places(rt) > T2_LOOKUPS)
        t2_resize_table(rt, T2_LOOKUPS);
}

/// An entry is not at its first place, where machine code looks. If it is at the second one the two change at each fourth time, so that the machine code finds what
/// is asked for most, and that counts as if there had been no room: where both are asked for all the time only a larger table helps.
static no_inline const T2Known *t2_look_beside(JSRuntime *rt, T2Known *known, const JSShape *shape, const void *key)
{
    T2Known *beside = t2_beside(rt, known);

    if (!t2_is_known(beside, shape, key))
        return NULL;
    if (++rt->t2_misses % 4)
        return beside;
    if (known->shape && t2_comes_back(rt, known, t2_sign_of(rt, shape, key, beside->atom & ~T2_ABSENT), t2_sign_of(rt, known->shape, known->key, known->atom & ~T2_ABSENT)) && t2_grow_table(rt)) {
        known = t2_known(rt, shape, key);
        return t2_is_known(known, shape, key) ? known : t2_beside(rt, known);
    }
    T2Known other = *known;
    t2_put_known(rt, known, *beside);
    t2_put_known(rt, beside, other);
    return known;
}

/// What the table says, or NULL.
static inline const T2Known *t2_look(JSRuntime *rt, const JSShape *shape, const void *key)
{
    T2Known *known = t2_known(rt, shape, key);
    return likely(t2_is_known(known, shape, key)) ? known : t2_look_beside(rt, known, shape, key);
}

/// Puts `value` in the place of an entry and then lets go of that one. What dies by it may come back to the table, so nobody looks at `known` after that.
static void t2_replace_known(JSRuntime *rt, T2Known *known, T2Known value)
{
    T2Known old = *known;

    t2_put_known(rt, known, value);
    JS_FreeAtomRT(rt, old.atom & ~T2_ABSENT);
    js_free_shape_null(rt, old.shape);
    if ((uintptr_t)old.key & (T2_WRITE | T2_DEFINE))
        js_free_shape_null(rt, old.holder);
}
static void t2_empty_known(JSRuntime *rt, T2Known *known) { t2_replace_known(rt, known, (T2Known){ 0 }); }

static bool t2_close_looks(JSRuntime *rt, bool gives_back);
static void t2_open_looks(JSRuntime *rt);
static bool t2_ask(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, JSValue *ret);
static no_inline int t2_enter_looking(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method, T2Code *code);

/// Empties the caches before a full collection, or those that depend on a prototype when one changes. Emptying can free a prototype,
/// and with it any function. So each one is held for as long as its caches are looked at, and the list is taken apart and put
/// together again.
static no_inline void t2_forget(JSRuntime *rt, bool only_prototypes)
{
    struct list_head done;
    bool opens = t2_close_looks(rt, !only_prototypes);
    T2Watch *watch = only_prototypes ? NULL : rt->t2_watch;
    bool ends_watch = watch != NULL;

    if (ends_watch) {
        t2_end_watched_run(rt);
        rt->t2_watch = NULL;
        for (int i = 0; i < countof(watch->notes); i++)
            t2_drop_note(rt, &watch->notes[i]);
        js_free_rt(rt, watch);
    }

    rt->t2_uses_prototypes = false;
    if (!only_prototypes)
        rt->t2_hides_lost -= min_int(rt->t2_hides_lost, T2_HIDES_FORGIVEN);
    else if (rt->t2_hides)
        rt->t2_hides_lost++;
    rt->t2_hides = false;
#ifdef J2_ASKS
    t2_ask_table(rt);
#endif
    bool is_idle = true;
    for (uint32_t i = 0; rt->t2_lookups && !only_prototypes && i < t2_places(rt); i++) {
        if (rt->t2_lookups[i].shape) {
            t2_empty_known(rt, &rt->t2_lookups[i]);
            is_idle = false;
        }
    }
    if (rt->t2_lookups && !only_prototypes)
        t2_shrink_table(rt, is_idle);
    for (uint32_t i = 0; rt->t2_lookups && only_prototypes && i < t2_places(rt) / 64; i++)
        while (t2_dependent(rt)[i])
            t2_empty_known(rt, &rt->t2_lookups[i * 64 + ctz64(t2_dependent(rt)[i])]);
    j2_forget_names(rt);
    if (!only_prototypes)
        j2_free_walks(rt);
    init_list_head(&done);
    while (!list_empty(&rt->t2_codes)) {
        T2Code *code = list_entry(rt->t2_codes.next, T2Code, link);
        JSFunctionBytecode *b = code->b;
        list_del(&code->link);
        list_add_tail(&code->link, &done);
        JS_REF_COUNT_INC(b);
        if (ends_watch)
            code->watched = 0;
        for (uint32_t i = 0; i < code->ic_count; i++) {
            T2IC *ic = &code->ics[i];
            if ((ic->way.shape || ic->way.next_shape) && (!only_prototypes || ic->way.holder)) {
                ic->patience = 1;
                t2_empty_way(rt, &ic->way);
            }
        }
        for (uint32_t i = 0; !only_prototypes && i < code->met_count; i++)
            t2_empty_met(rt, &code->mets[i]);
        j2_forget(rt, code, only_prototypes);
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    }
    list_move_all(&done, &rt->t2_codes);
    if (opens)
        t2_open_looks(rt);
}

static no_inline bool t2_can_pay(JSRuntime *rt, uint32_t names);
/// What t2_may_step says to a step. One that costs nothing is only kept if it leads to a layout that is new or that a cache has counted.
enum { T2_NO_STEP, T2_FREE_STEP, T2_PAID_STEP };
static int t2_may_step(JSRuntime *rt, const JSShape *shape, const void *key, bool pays);
static void t2_has_stepped(JSRuntime *rt, const JSShape *shape);
static bool t2_is_counted(JSRuntime *rt, const JSShape *shape);
static void t2_counts(JSRuntime *rt, const JSShape *shape);

/// The largest layout that is copied for nothing.
#ifndef T2_NAMES_FREE
#define T2_NAMES_FREE 64
#endif

/// A counted layout is copied when its object gets one more name, and then it is counted anew: an object that is used as a dictionary would be
/// copied for each name. So a large layout that no cache counts yet is only counted now and then. That other objects share it does not make it free:
/// a cache keeps it when they have all gone on.
static inline bool t2_has_price(JSRuntime *rt, const JSShape *shape) { return shape->prop_count > T2_NAMES_FREE && !t2_is_counted(rt, shape); }

/// Whether a place, the table or an answer may count a layout, asked right before it does.
static inline bool t2_may_count(JSRuntime *rt, const JSShape *shape)
{
    if (likely(!t2_has_price(rt, shape)))
        return true;
    if (!t2_can_pay(rt, shape->prop_count))
        return false;
    t2_counts(rt, shape);
    return true;
}

/// Makes a way the one that its place knows without the table. `holder` is set for whatever depends on a prototype, also for a
/// property that is added because no prototype has it. With `shape` and `next` it is the step to a new name, and t2_write_named has asked for both.
static void t2_place_way(JSRuntime *rt, T2IC *ic, JSShape *shape, JSObject *holder, JSShape *next, uint32_t offset)
{
    if (!(shape && next) && !t2_may_count(rt, shape ? shape : next))
        return;
    if (shape)
        JS_REF_COUNT_INC(shape);
    if (next)
        JS_REF_COUNT_INC(next);
    t2_empty_way(rt, &ic->way);
    if (holder)
        rt->t2_uses_prototypes = true;
    ic->way = (T2Way){ .shape = shape, .holder = holder, .next_shape = next, .offset = offset };
    ic->patience = T2_PATIENCE;
}

/// Whether a place knows nothing yet, or has asked the table so often that it should know what it sees now.
static inline bool t2_wants_way(const T2IC *ic)
{
    return !ic->patience || (!ic->way.shape && !ic->way.next_shape);
}

/// Puts what is new into the table. Where both places are taken the second one gives way, but only at each fourth time: a program that
/// walks through ever new shapes or names shall not empty the table for all others. False if the table has not taken it.
static bool t2_learn(JSRuntime *rt, JSShape *shape, void *key, void *holder, uint32_t offset, uint32_t atom)
{
    T2Known *known = t2_known(rt, shape, key);
    uint32_t is_absent = atom & T2_ABSENT;
    bool is_step = holder && (uintptr_t)key & (T2_WRITE | T2_DEFINE);

    assert(key);
    atom &= ~T2_ABSENT;
    if (atom != JS_ATOM_NULL && rt->atom_array[atom]->len > T2_LONGEST_NAME)
        return false;
    if (known->shape && t2_beside(rt, known)->shape) {
        const uint32_t sign = t2_sign_of(rt, shape, key, atom);
        if (t2_comes_back(rt, known, sign, sign) && t2_grow_table(rt))
            known = t2_known(rt, shape, key);
    }
    if (known->shape) {
        known = t2_beside(rt, known);
        if (known->shape && !(is_step && ((JSShape *)holder)->prop_count > T2_NAMES_FREE) && ++rt->t2_misses % 4)
            return false;
    }
    if (!is_step && !t2_may_count(rt, shape))
        return false;
    JS_REF_COUNT_INC(shape);
    if (is_step)
        JS_REF_COUNT_INC(holder);
    if (!__JS_AtomIsConst(atom))
        JS_REF_COUNT_INC(rt->atom_array[atom]);
    if (holder)
        rt->t2_uses_prototypes = true;
    t2_replace_known(rt, known, (T2Known){ .shape = shape, .holder = holder, .key = key, .offset = offset, .atom = atom | is_absent });
    return true;
}

/// Whether it is known that an empty object with the layout `empty` can take the layout `from` as it is when it gets all its properties. A spread defines
/// them, `Object.assign` writes them and so has asked the prototypes: two kinds. Like a write that adds a property the entry goes when a prototype changes.
/// The table holds every layout that it knows, so one that a single object has is not in it.
static bool t2_copies_whole(JSRuntime *rt, JSShape *from, JSShape *empty, bool assigns)
{
    return JS_REF_COUNT(from) > 1 && rt->t2_lookups && t2_look(rt, from, t2_key(empty, assigns ? T2_WRITE : T2_DEFINE));
}

/// Only at each fourth time: a program that copies ever new layouts shall not pay for remembering all of them.
/// Puts a copy into the table. Copies come here at each fourth time, by a count of their own, `t2_copies`: with the count of the others a loop could always
/// come at the wrong time. So whoever is here has waited enough, and a full table takes it.
static void t2_learn_waited(JSRuntime *rt, JSShape *from, JSShape *to, uint32_t kind, uint32_t places)
{
    rt->t2_misses |= 3;
    t2_learn(rt, from, t2_key(to, kind), to, places, JS_ATOM_NULL);
}

static no_inline __attribute__((minsize)) void t2_learn_copy(JSRuntime *rt, JSShape *from, JSShape *empty, bool assigns)
{
    if (rt->t2_lookups && from->is_hashed && empty->is_hashed && ++rt->t2_copies % 4 == 0)
        t2_learn_waited(rt, from, empty, assigns ? T2_WRITE : T2_DEFINE, 0);
}

/// The value that a way or an entry of the table leads to, for an object of the right shape.
static inline const JSValue *t2_found_at(JSObject *holder, uint32_t offset, JSObject *p)
{
    return (JSValue *)((char *)(holder ? holder : p)->prop + offset);
}
static inline const JSValue *t2_found(const T2Way *way, JSObject *p) { return t2_found_at(way->holder, way->offset, p); }

static inline bool t2_passes_names(JSObject *p)
{
    return !p->is_exotic || (p->fast_array && !is_typed_array(p->class_id));
}

/// Whether a name is the private one of a class (`#x`). Only the object itself is asked for such a name, a proxy too, and never a prototype.
static inline bool t2_is_private(const JSRuntime *rt, JSAtom atom)
{
    return !__JS_AtomIsTaggedInt(atom) && rt->atom_array[atom]->atom_type == JS_ATOM_TYPE_SYMBOL && rt->atom_array[atom]->hash == JS_ATOM_HASH_PRIVATE;
}

/// Looks for an ordinary property with a value. Returns NULL if there is none or if only the general way can tell.
static const JSValue *t2_find(JSObject *p, JSAtom atom, JSObject **holder, uint32_t *offset, bool *is_absent)
{
    JSObject *start = p;

    *is_absent = false;
    for (;;) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        if (prs) {
            *holder = p == start ? NULL : p;
            *offset = (char *)pr - (char *)p->prop;
            if (prs->flags & JS_PROP_TMASK)
                return NULL;
            return &pr->u.value;
        }
        if (!t2_passes_names(p)) {
            *holder = p == start ? NULL : p;
            *offset = UINT32_MAX;
            return NULL;
        }
        p = p->shape->proto;
        if (!p) {
            *is_absent = true;
            return NULL;
        }
    }
}

/// Holds what a read of a property gives that no object of the chain has.
static JSValue t2_no_value = { { .uint64 = 0 }, JS_TAG_UNDEFINED };
static JSObject t2_nothing = { .prop = (JSProperty *)&t2_no_value };

/// The value of an ordinary property, by the table or by looking for it. `way` gets the holder and the offset. NULL if only the
/// general way can tell.
static const JSValue *t2_find_shared(JSContext *ctx, JSObject *p, JSAtom atom, void *key, T2Way *way, bool learns)
{
    JSRuntime *rt = ctx->rt;
    const T2Known *known = t2_look(rt, p->shape, key);
    bool is_absent;

    if (known) {
        way->holder = known->holder;
        way->offset = known->offset;
        return t2_found(way, p);
    }
    const JSValue *found;
    if (unlikely(t2_is_private(rt, atom))) {
        JSProperty *pr;
        is_absent = !find_own_property(&pr, p, atom);
        found = is_absent ? NULL : &pr->u.value;
        way->holder = NULL;
        way->offset = is_absent ? 0 : (char *)pr - (char *)p->prop;
    } else {
        found = t2_find(p, atom, &way->holder, &way->offset, &is_absent);
    }
    if (!found) {
        if (!is_absent)
            return NULL;
        way->holder = &t2_nothing;
        way->offset = 0;
        found = &t2_no_value;
        atom |= T2_ABSENT;
    }
    if (learns)
        t2_learn(rt, p->shape, key, way->holder, way->offset, atom);
    return found;
}

/// JS_GetProperty() for a name that C asks of ever the same kinds of objects: what the chain has or has not comes from the table, a
/// getter or an object that answers by itself is asked as always, once.
static JSValue t2_get_named(JSContext *ctx, JSValueConst object, JSAtom name)
{
    if (likely(ctx->rt->t2_lookups != NULL)) {
        T2Way way;
        const JSValue *found = t2_find_shared(ctx, JS_VALUE_GET_OBJ(object), name, ctx->rt->atom_array[name], &way, true);
        if (found)
            return js_dup(*found);
    }
    return JS_GetPropertyInternal(ctx, object, name, object, false);
}

static inline JSValue t2_get_with_receiver(JSContext *ctx, JSValueConst object, JSValueConst receiver, JSAtom atom, void *name, T2IC *ic)
{
    T2Way way;
    JSObject *p = JS_VALUE_GET_OBJ(object);
    void *key = t2_key(name, T2_GETTER);
    const T2Known *known = t2_look(ctx->rt, p->shape, key);
    if (known) {
        way.holder = known->holder;
        way.offset = known->offset;
    } else {
        bool wants = ic && t2_wants_way(ic);
        const JSValue *found = t2_find_shared(ctx, p, atom, name, &way, !wants);
        if (found) {
            if (wants)
                t2_place_way(ctx->rt, ic, p->shape, way.holder, NULL, way.offset);
            return js_dup(*found);
        }
        JSObject *holder = way.holder ? way.holder : p;
        if (way.offset == UINT32_MAX)
            return JS_GetPropertyInternal(ctx, JS_MKPTR(JS_TAG_OBJECT, holder), atom, receiver, false);
        JSShapeProperty *prs = &get_shape_prop(holder->shape)[way.offset / sizeof(JSProperty)];
        if ((prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
            return JS_GetPropertyInternal(ctx, object, atom, receiver, false);
        t2_learn(ctx->rt, p->shape, key, way.holder, way.offset, atom);
    }
    JSProperty *getter = (JSProperty *)t2_found(&way, p);
    JSObject *function = getter->u.getset.getter;
    return function ? JS_CallFree(ctx, js_dup(JS_MKPTR(JS_TAG_OBJECT, function)), receiver, 0, NULL) : JS_UNDEFINED;
}

static no_inline JSValue t2_get_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, T2IC *ic)
{
    int tag = T2_TAG(object);
    T2Way way;

    sf->cur_pc = (uint8_t *)ic->pc;
    if (tag == JS_TAG_OBJECT && ic->key) {
        return t2_get_with_receiver(ctx, object, object, ic->atom, ic->key, ic);
    } else if ((tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE) && ic->key && ic->atom != JS_ATOM_length) {
        JSObject *texts = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING]);
        bool wants = t2_wants_way(ic);
        const JSValue *found = t2_find_shared(ctx, texts, ic->atom, ic->key, &way, !wants);
        if (found) {
            if (wants)
                t2_place_way(ctx->rt, ic, NULL, way.holder ? way.holder : texts, texts->shape, way.offset);
            return js_dup(*found);
        }
    }
    return JS_GetPropertyInternal(ctx, object, ic->atom, object, false);
}

/// Adds the property that leads from the shape of the object to `next`. Takes over `value`.
static int t2_add_known(JSContext *ctx, JSObject *p, JSShape *next, JSValue value)
{
    JSShape *old = p->shape;

    if (next->prop_size != old->prop_size) {
        JSProperty *props = js_resize_props(ctx, p, old->prop_size, next->prop_size);
        if (!props) {
            JS_FreeValue(ctx, value);
            return -1;
        }
        p->prop = props;
    }
    p->prop[next->prop_count - 1].u.value = value;
    JS_REF_COUNT_INC(next);
    p->shape = next;
    if (unlikely(next->prop_size > old->prop_size))
        js_count_growth(ctx->rt, p, old->prop_size);
    js_free_shape(ctx->rt, old);
    return 0;
}

static bool t2_leads_to(JSShape *old, JSShape *next, JSAtom atom, int flags)
{
    return old->is_hashed && next->is_hashed && next->prop_count == old->prop_count + 1 && get_shape_prop(next)[old->prop_count].atom == atom
        && get_shape_prop(next)[old->prop_count].flags == flags && next->proto == old->proto;
}

/// Keeps where a write leads: at its place if that knows nothing yet, else in the table. `ic` is NULL for a name in brackets. False if it is not kept.
static bool t2_keep_write(JSRuntime *rt, T2IC *ic, JSShape *shape, void *key, JSShape *next, uint32_t offset, JSAtom atom)
{
    assert(!shape->is_watched && (!next || !next->is_watched));
    if (!ic || !t2_wants_way(ic))
        return t2_learn(rt, shape, key, next, offset, atom);
    t2_place_way(rt, ic, shape, next ? shape->proto : NULL, next, offset);
    return true;
}

/// Writes a property as the table says. Returns 2 where it does not say it, or where the object takes nothing new or is a prototype,
/// which its shape does not tell. Otherwise takes over `value`.
static int t2_write_known(JSContext *ctx, JSObject *p, void *key, JSValue value, T2IC *ic)
{
    const T2Known *known = t2_look(ctx->rt, p->shape, key);
    JSShape *next = known ? known->holder : NULL;
    uint32_t offset;

    if (!known || unlikely(next && (!p->extensible || p->is_prototype)))
        return 2;
    offset = known->offset;
    if (ic && !--ic->patience)
        t2_place_way(ctx->rt, ic, p->shape, next ? p->shape->proto : NULL, next, offset);
    if (next)
        return t2_add_known(ctx, p, next, value);
    set_value(ctx, (JSValue *)((char *)p->prop + offset), value);
    return 0;
}

/// Whether nobody has a say in it when an object with these prototypes gets a new property: none of them has the name, or the first one that
/// has it holds a plain value that can be written. That one is hidden then.
static bool t2_may_hide(JSObject *prototype, JSAtom atom, bool *hides)
{
    *hides = false;
    for (JSObject *p = prototype; p; p = p->shape->proto) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        if (prs) {
            *hides = true;
            return (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) == JS_PROP_WRITABLE;
        }
        if (!t2_passes_names(p))
            return false;
    }
    return true;
}

/// Whether the way of a name that hides one of a prototype is worth remembering. Only if add_property() makes a new layout for it and keeps that, because it
/// has come this way before: then it costs nothing more to hold the old one. An object that exists once, or has very many names, grows in place. And not
/// while prototypes change again and again: each change throws such ways away.
static bool t2_remembers_hiding(JSRuntime *rt, const JSShape *shape, JSAtom atom, int flags)
{
    uint32_t hash = shape_hash(rt, shape->hash, atom, flags);
    return rt->t2_hides_lost < T2_MOST_HIDES_LOST && shape->prop_count < JS_KEPT_SHAPE_PROPERTIES && rt->keeps_shapes && js_shape_was_seen(rt, hash);
}

/// `object.name = value` or, with T2_DEFINE, the definition of a property that can be changed in every way, by the general way.
/// Keeps where it leads if the shape says so. Takes over `value`. A step to a new name counts two shapes, and t2_may_step is asked once for both.
static no_inline int t2_write_named(JSContext *ctx, JSValueConst object, JSAtom atom, void *name, int kind, JSValue value, T2IC *ic)
{
    const bool is_private = T2_TAG(object) == JS_TAG_OBJECT && name && t2_is_private(ctx->rt, atom);
    int flags = kind == T2_WRITE ? JS_PROP_THROW_STRICT : JS_PROP_C_W_E | JS_PROP_THROW, step = T2_NO_STEP, ret;
    void *key = name ? t2_key(name, kind) : NULL;
    JSRuntime *rt = ctx->rt;
    JSShape *old = NULL;
    bool hides = false, pays = false;

    if (T2_TAG(object) == JS_TAG_OBJECT && name) {
        JSObject *p = JS_VALUE_GET_OBJ(object);
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        uint32_t index;
        if (prs) {
            if (kind == T2_WRITE && (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) == JS_PROP_WRITABLE) {
                js_tell_change(rt, p);
                if (unlikely(p->is_prototype) && js_is_iteration_name(atom))
                    js_check_std_array_iterator(ctx, p, atom);
                else if (likely(!p->shape->is_watched))
                    t2_keep_write(rt, ic, p->shape, key, NULL, (char *)pr - (char *)p->prop, atom);
                set_value(ctx, &pr->u.value, value);
                return 0;
            }
            if (kind == T2_DEFINE && !is_private && !p->is_exotic && !p->is_prototype && (prs->flags & (JS_PROP_TMASK | JS_PROP_C_W_E | JS_PROP_LENGTH)) == JS_PROP_C_W_E) {
                js_tell_change(rt, p);
                set_value(ctx, &pr->u.value, value);
                return 0;
            }
        } else if (p->extensible && t2_passes_names(p) && !p->is_prototype && p->shape->is_hashed
                   && (!p->is_exotic || (atom != JS_ATOM_length && !JS_AtomIsArrayIndex(ctx, &index, atom)))
                   && (kind == T2_DEFINE || (!is_private && t2_may_hide(p->shape->proto, atom, &hides) && (!hides || t2_remembers_hiding(rt, p->shape, atom, JS_PROP_C_W_E))))) {
            pays = t2_has_price(rt, p->shape);
            step = t2_may_step(rt, p->shape, key, pays);
            if (step != T2_NO_STEP) {
                old = js_dup_shape(p->shape);
                js_dup(object);
            }
        }
    }
    rt->learns_step = old != NULL;
    if (unlikely(is_private))
        ret = kind == T2_WRITE ? JS_SetPrivateField(ctx, object, JS_MKPTR(JS_TAG_SYMBOL, name), value) : JS_DefinePrivateField(ctx, object, JS_MKPTR(JS_TAG_SYMBOL, name), value);
    else
        ret = kind == T2_WRITE ? JS_SetPropertyInternal2(ctx, object, atom, value, object, flags) : JS_DefinePropertyValue(ctx, object, atom, value, flags);
    rt->learns_step = false;
    if (old) {
        JSShape *next = JS_VALUE_GET_OBJ(object)->shape;
        bool is_others = step == T2_FREE_STEP && JS_REF_COUNT(next) != 1 && !t2_is_counted(rt, next);
        if (ret >= 0 && !is_others && t2_leads_to(old, next, atom, JS_PROP_C_W_E)) {
            if (pays)
                t2_counts(rt, old);
            if (t2_has_price(rt, next))
                t2_counts(rt, next);
            if (t2_keep_write(rt, ic, old, key, next, 0, atom))
                rt->t2_hides |= hides;
        }
        t2_has_stepped(rt, is_others ? NULL : next);
        js_free_shape(rt, old);
        JS_FreeValue(ctx, object);
    }
    return ret;
}

/// Defines a property of a literal, whose object nobody else has seen yet. If it was born with the shape that the literal ends with, the
/// name is there and only the value is missing. Otherwise the last definition tells the place of the literal what it ended with.
static int t2_define_in_literal(JSContext *ctx, JSObject *p, JSValue value, T2IC *ic)
{
    T2IC *literal = ic - ic->back;
    JSProperty *pr;
    int ret;

    if (p->shape == literal->way.shape && find_own_property(&pr, p, ic->atom)) {
        t2_place_way(ctx->rt, ic, p->shape, NULL, NULL, (char *)pr - (char *)p->prop);
        set_value(ctx, &pr->u.value, value);
        return 0;
    }
    ret = p->shape == ic->way.shape && ic->way.next_shape ? t2_add_known(ctx, p, ic->way.next_shape, value)
                                                          : t2_write_named(ctx, JS_MKPTR(JS_TAG_OBJECT, p), ic->atom, ic->key, T2_DEFINE, value, ic);
    if (ret >= 0 && ic->ends && !literal->way.shape && p->shape->is_hashed && (uint32_t)p->shape->prop_count == literal->way.offset)
        literal->way.shape = js_dup_shape(p->shape);
    return ret;
}

/// Takes over `value`. What t2_bind_late() has written already comes here as the mark of something that is not there.
static no_inline int t2_set_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValue value, T2IC *ic, int kind)
{
    if (unlikely(T2_TAG(value) == JS_TAG_UNINITIALIZED))
        return 0;
    sf->cur_pc = (uint8_t *)ic->pc;
    if (ic->back)
        return t2_define_in_literal(ctx, JS_VALUE_GET_OBJ(object), value, ic);
    if (T2_TAG(object) == JS_TAG_OBJECT && ic->key) {
        JSObject *p = JS_VALUE_GET_OBJ(object);
        if (p->shape == ic->way.shape) {
            if (!ic->way.next_shape) {
                set_value(ctx, (JSValue *)((char *)p->prop + ic->way.offset), value);
                return 0;
            }
            if (likely(p->extensible && !p->is_prototype))
                return t2_add_known(ctx, p, ic->way.next_shape, value);
        } else {
            int ret = t2_write_known(ctx, p, t2_key(ic->key, kind), value, ic);
            if (ret != 2)
                return ret;
        }
    }
    return t2_write_named(ctx, object, ic->atom, ic->key, kind, value, ic);
}

/// The place of a private name, made ready for `name`: it is this one that it knows, or it knows nothing yet, or it has met others so often that it changes over. NULL if it
/// stays with another name. Then only the table is asked. A place without a layout holds no name, and the address that it has kept can be that of a new one with another number.
static T2IC *t2_place_of_private(JSRuntime *rt, T2IC *ic, void *name, JSAtom atom)
{
    if (ic->key == name) {
        ic->atom = atom;
        return ic;
    }
    if (!t2_wants_way(ic) && --ic->patience)
        return NULL;
    t2_empty_way(rt, &ic->way);
    ic->key = name;
    ic->atom = atom;
    ic->patience = 1;
    return ic;
}

/// Where the private field `name`, the address of a symbol, lies in an object, or NULL if it has none.
static const JSValue *t2_find_private(JSContext *ctx, JSObject *p, void *name, T2IC *ic)
{
    JSAtom atom = js_symbol_to_atom(ctx, JS_MKPTR(JS_TAG_SYMBOL, name));
    T2IC *place = t2_place_of_private(ctx->rt, ic, name, atom);
    const bool wants = place && t2_wants_way(place);
    T2Way way;
    T2_TAKES(PRIVATE);
    const JSValue *found = t2_find_shared(ctx, p, atom, name, &way, !wants);
    if (unlikely(way.holder != NULL))
        return NULL;
    if (wants)
        t2_place_way(ctx->rt, place, p->shape, NULL, NULL, way.offset);
    return found;
}

/// `object.#name`. Nothing is let go of.
static no_inline JSValue t2_private_get_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValueConst name, T2IC *ic)
{
    sf->cur_pc = (uint8_t *)ic->pc;
    if (likely(T2_TAG(object) == JS_TAG_OBJECT && T2_TAG(name) == JS_TAG_SYMBOL)) {
        const JSValue *found = t2_find_private(ctx, JS_VALUE_GET_OBJ(object), JS_VALUE_GET_PTR(name), ic);
        if (likely(found != NULL))
            return js_dup(*found);
    }
    return JS_GetPrivateField(ctx, object, name);
}

/// `object.#name = value`, or with T2_DEFINE a new field. Takes over `value` and nothing else. Where a class is made OP_add_brand has no object yet, only the class gets its mark.
static no_inline int t2_private_set_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValueConst name, JSValue value, T2IC *ic, int kind)
{
    sf->cur_pc = (uint8_t *)ic->pc;
    T2_TAKES(PRIVATE);
    if (likely(T2_TAG(object) == JS_TAG_OBJECT && T2_TAG(name) == JS_TAG_SYMBOL)) {
        JSObject *p = JS_VALUE_GET_OBJ(object);
        void *own = JS_VALUE_GET_PTR(name);
        JSAtom atom = js_symbol_to_atom(ctx, name);
        T2IC *place = t2_place_of_private(ctx->rt, ic, own, atom);
        if (place && p->shape == place->way.shape) {
            if (!place->way.next_shape) {
                set_value(ctx, (JSValue *)((char *)p->prop + place->way.offset), value);
                return 0;
            }
            if (likely(p->extensible && !p->is_prototype))
                return t2_add_known(ctx, p, place->way.next_shape, value);
        }
        if (unlikely(ic->pc[-1] == OP_add_brand && (p->extensible || JS_PRIVATE_ON_NON_EXTENSIBLE) && find_own_property1(p, atom))) {
            JS_ThrowTypeError(ctx, "private method is already present");
            return -1;
        }
        int ret = t2_write_known(ctx, p, t2_key(own, kind), value, place);
        return ret != 2 ? ret : t2_write_named(ctx, object, atom, own, kind, value, place);
    }
    if (ic->pc[-1] == OP_add_brand)
        return 0;
    return kind == T2_WRITE ? JS_SetPrivateField(ctx, object, name, value) : JS_DefinePrivateField(ctx, object, name, value);
}

/// The mark of the class that has its methods on `home`, which holds it. Makes it if the class has none yet.
static no_inline JSValueConst t2_private_mark_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst home, T2IC *ic)
{
    JSProperty *pr;
    sf->cur_pc = (uint8_t *)ic->pc;
    T2_TAKES(PRIVATE);
    if (unlikely(JS_AddBrand(ctx, JS_NULL, home) < 0))
        return JS_EXCEPTION;
    JSObject *p = JS_VALUE_GET_OBJ(home);
    find_own_property(&pr, p, JS_ATOM_Private_brand);
    if (t2_wants_way(ic) || !--ic->patience)
        t2_place_way(ctx->rt, ic, p->shape, NULL, NULL, (char *)pr - (char *)p->prop);
    return pr->u.value;
}

/// Asks whether `object` has the private methods of the class that `function` belongs to, and throws if not. A place that sees another class or layout than before asks
/// as the interpreter does, and now and then it changes over.
static no_inline int t2_private_brand_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValueConst function, T2IC *ic)
{
    JSRuntime *rt = ctx->rt;
    int ret;

    sf->cur_pc = (uint8_t *)ic->pc;
    T2_TAKES(PRIVATE);
    ret = JS_CheckBrand(ctx, object, function);
    if (!ret)
        js_throw_evaluating(ctx, "Cannot access private method or acessor");
    if (ret <= 0)
        return -1;
    if (t2_wants_way(ic) || !--ic->patience) {
        JSObject *p = JS_VALUE_GET_OBJ(object), *home = JS_VALUE_GET_OBJ(function)->u.func.home_object;
        JSProperty *pr;
        find_own_property(&pr, home, JS_ATOM_Private_brand);
        void *brand = JS_VALUE_GET_PTR(pr->u.value);
        if (t2_may_count(rt, p->shape) && t2_may_count(rt, home->shape)) {
            t2_place_way(rt, ic, p->shape, NULL, home->shape, (char *)pr - (char *)home->prop);
            ic->key = brand;
            ic->atom = js_get_atom_index(rt, brand);
        }
    }
    return 0;
}

static no_inline JSValue t2_get_var_slow(JSContext *ctx, JSStackFrame *sf, T2IC *ic, bool throws)
{
    JSObject *vars = JS_VALUE_GET_OBJ(ctx->global_var_obj), *global = JS_VALUE_GET_OBJ(ctx->global_obj);

    if (!find_own_property1(vars, ic->atom)) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, global, ic->atom);
        if (prs && !(prs->flags & JS_PROP_TMASK)) {
            if (!t2_may_count(ctx->rt, global->shape) || !t2_may_count(ctx->rt, vars->shape))
                return js_dup(pr->u.value);
            t2_empty_way(ctx->rt, &ic->way);
            ic->way = (T2Way){ .shape = js_dup_shape(global->shape), .next_shape = js_dup_shape(vars->shape), .offset = (char *)pr - (char *)global->prop };
            return js_dup(pr->u.value);
        }
        if (!prs && global->is_exotic) {
            const JSClassExoticMethods *em = ctx->rt->class_array[global->class_id].exotic;
            if (em && em->get_own_value_slot) {
                JSValue *slot = em->get_own_value_slot(ctx, ctx->global_obj, ic->atom);
                if (slot) {
                    if (!t2_may_count(ctx->rt, global->shape) || !t2_may_count(ctx->rt, vars->shape))
                        return js_dup(*slot);
                    t2_empty_way(ctx->rt, &ic->way);
                    ctx->rt->t2_uses_prototypes = true;
                    ic->way = (T2Way){ .shape = js_dup_shape(global->shape), .holder = (JSObject *)slot, .next_shape = js_dup_shape(vars->shape) };
                    return js_dup(*slot);
                }
            }
        }
    }
    sf->cur_pc = (uint8_t *)ic->pc;
    return JS_GetGlobalVar(ctx, ic->atom, throws);
}

/// Whether a key is a name of the engine. A text has to be one itself: `Symbol.for(text)` makes the block of the text the symbol,
/// and `Symbol.keyFor()` gives it back as a text. So the address alone does not tell a text from a symbol.
static inline bool t2_is_plain_name(JSValueConst key)
{
    return T2_TAG(key) == JS_TAG_SYMBOL || (T2_TAG(key) == JS_TAG_STRING && JS_VALUE_GET_STRING(key)->atom_type == JS_ATOM_TYPE_STRING);
}

static JSAtom t2_name_of_key(JSContext *ctx, JSValueConst key)
{
    if (t2_is_plain_name(key)) {
        JSAtom atom = js_get_atom_index(ctx->rt, JS_VALUE_GET_PTR(key));
        return __JS_AtomIsTaggedInt(atom) ? JS_ATOM_NULL : atom;
    }
    return JS_ATOM_NULL;
}

/// Whether nobody has an element at `index`: an array without holes has none behind its last one. `std_array_prototype` says that no element
/// of a prototype has a say in a write. For a read `Array.prototype`, which is an array itself, must have none at all.
static inline bool t2_is_behind_end(JSContext *ctx, JSValueConst object, JSValueConst index)
{
    JSObject *p = JS_VALUE_GET_OBJ(object), *above = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]);
    return T2_TAG(object) == JS_TAG_OBJECT && T2_TAG(index) == JS_TAG_INT && p->class_id == JS_CLASS_ARRAY && p->fast_array
        && T2_INT(index) >= 0 && (uint32_t)T2_INT(index) >= p->u.array.count
        && p->shape->proto == above && ctx->std_array_prototype && above->u.array.count == 0;
}

static no_inline int t2_far_element(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *key, JSValue *to, uint32_t x, const uint8_t *pc);
/// `key` in a captured variable that has no value. `pc` is behind `get_array_el`.
static no_inline __attribute__((cold)) JSValue t2_element_of_unborn(JSContext *ctx, JSStackFrame *sf, JSValue key, uint32_t x, const uint8_t *pc)
{
    const uint8_t *behind = pc - 1 - (x >> T2_X_KEY_SHIFT);
    JSValue object, value;
    assert(behind[-3] == OP_get_var_ref_check);
    if (t2_read_uninitialized(ctx, sf, get_u16(behind - 2) * (int)sizeof(JSVarRef *), &object, behind)
        || t2_far_element(ctx, sf, &object, &key, &value, (x & ((1u << T2_X_KEY_SHIFT) - 1)) | T2_X_OWNS_A, pc))
        return JS_EXCEPTION;
    return value;
}
static no_inline JSValue t2_element_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValue key, uint32_t x, const uint8_t *pc)
{
    if (unlikely(T2_TAG(object) == JS_TAG_UNINITIALIZED) && x >> T2_X_KEY_SHIFT)
        return t2_element_of_unborn(ctx, sf, key, x, pc);
    if (t2_is_behind_end(ctx, object, key))
        return JS_UNDEFINED;
    JSAtom atom = t2_name_of_key(ctx, key);
    if (T2_TAG(object) == JS_TAG_OBJECT && atom != JS_ATOM_NULL) {
        JSObject *p = JS_VALUE_GET_OBJ(object);
        T2Way way;
        const JSValue *found = t2_find_shared(ctx, p, atom, JS_VALUE_GET_PTR(key), &way, true);
        if (found) {
            JSValue v = js_dup(*found);
            if (x & T2_X_OWNS_B)
                JS_FreeValue(ctx, key);
            return v;
        }
    }
    sf->cur_pc = (uint8_t *)pc;
    return JS_GetPropertyValue(ctx, object, x & T2_X_OWNS_B ? key : js_dup(key));
}

/// `object[key] = value` or the definition of a field with such a name. Returns 2 if the key is no name, otherwise takes over `value`.
static int t2_write_by_key(JSContext *ctx, JSValueConst object, JSValueConst key, int kind, JSValue value)
{
    int ret = t2_write_known(ctx, JS_VALUE_GET_OBJ(object), t2_key(JS_VALUE_GET_PTR(key), kind), value, NULL);
    if (ret == 2) {
        JSAtom atom = t2_name_of_key(ctx, key);
        if (atom != JS_ATOM_NULL)
            ret = t2_write_named(ctx, object, atom, JS_VALUE_GET_PTR(key), kind, value, NULL);
    }
    return ret;
}

static no_inline int t2_set_element_slow(JSContext *ctx, JSStackFrame *sf, JSValueConst object, JSValue key, JSValue value, uint32_t x, const uint8_t *pc)
{
    if (T2_TAG(object) == JS_TAG_OBJECT && T2_TAG(key) == JS_TAG_INT) {
        JSObject *p = JS_VALUE_GET_OBJ(object);
        uint32_t index = T2_INT(key);
        if (p->class_id == JS_CLASS_ARRAY && index == p->u.array.count && p->fast_array && p->extensible
            && p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) && ctx->std_array_prototype
            && T2_TAG(p->prop[0].u.value) == JS_TAG_INT && index + 1 <= p->u.array.u1.size
            && (index < (uint32_t)T2_INT(p->prop[0].u.value) || (get_shape_prop(p->shape)->flags & JS_PROP_WRITABLE))) {
            p->u.array.u.values[index] = value;
            p->u.array.count = index + 1;
            if (index + 1 > (uint32_t)T2_INT(p->prop[0].u.value))
                p->prop[0].u.value = js_int32(index + 1);
            return 0;
        }
    }
    sf->cur_pc = (uint8_t *)pc;
    if (T2_TAG(object) == JS_TAG_OBJECT && t2_can_be_name(key)) {
        int ret = t2_write_by_key(ctx, object, key, T2_WRITE, value);
        if (ret != 2) {
            if (x & T2_X_OWNS_B)
                JS_FreeValue(ctx, key);
            return ret;
        }
    }
    return JS_SetPropertyValue(ctx, object, x & T2_X_OWNS_B ? key : js_dup(key), value, JS_PROP_THROW_STRICT);
}

static no_inline void t2_close_var_refs(JSRuntime *rt, JSStackFrame *sf)
{
    close_var_refs(rt, sf);
    js_assert_var_refs_closed(sf);
}

typedef uint64_t T2Half __attribute__((may_alias));

/// A value goes in two halves, as the machine code writes and reads it. One read of 16 bytes behind two writes of 8 has to wait until both
/// have reached the cache, about 20 cycles, and so does the read of a tag behind one write of 16, about 8. The empty assembly keeps the
/// compiler from making one move of the two.
static inline __attribute__((always_inline)) void t2_move_value(JSValue *to, const JSValue *from)
{
    T2Half halves[2] = { ((const T2Half *)from)[0], ((const T2Half *)from)[1] };
    __asm__("" : "+r"(halves[0]));
    ((T2Half *)to)[0] = halves[0];
    ((T2Half *)to)[1] = halves[1];
}
_Static_assert(sizeof(JSValue) == 2 * sizeof(T2Half), "a value has two halves");

static no_inline __attribute__((cold)) void t2_copy_values(JSValue *dst, const JSValue *src, int n)
{
    for (int i = 0; i < n; i++)
        t2_move_value(&dst[i], &src[i]);
}

static no_inline __attribute__((cold)) void t2_dup_values(JSValue *dst, const JSValue *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = js_dup(src[i]);
}

static no_inline __attribute__((cold)) void t2_free_values(JSContext *ctx, JSValue *values, int n)
{
    for (int i = 0; i < n; i++)
        JS_FreeValue(ctx, values[i]);
}

static no_inline __attribute__((cold)) JSValue t2_overflow_free(JSContext *ctx, JSValue *argv, int argc)
{
    for (int i = 0; i < argc; i++)
        JS_FreeValue(ctx, argv[i]);
    return JS_ThrowStackOverflow(ctx);
}

static no_inline __attribute__((cold)) JSValue t2_call_unwind(JSContext *caller_ctx, JSStackFrame *sf, int flags, bool borrowed, int given)
{
    if (sf->t2_status == T2_ROUND)
        return j2_go_round(sf, borrowed);
    if (borrowed)
        for (int i = 0; i < given; i++)
            js_dup(sf->arg_buf[i]);
#ifdef J2_TALLY
    for (JSValue *at = sf->arg_buf; at < sf->cur_sp; at++) {
        const int tag = T2_TAG(*at);
        if (tag < JS_TAG_FIRST || tag > JS_TAG_FLOAT64 || (tag < 0 && ((uintptr_t)at->u.ptr < 4096 || JS_REF_COUNT(at->u.ptr) <= 0))) {
            const JSFunctionBytecode *b = js_code_of(sf);
            char name[128];
            fprintf(stderr, "jit2: unwinding %s:%d, status %d, operation %d at %d, borrowed %d, finds %p with the tag %d at place %d of %d + %d, second %d, stack to %d, below %s\n", JS_AtomGetStrRT(caller_ctx->rt, name, sizeof(name), b->func_name), b->line_num,
                sf->t2_status, sf->cur_pc ? sf->cur_pc[-1] : -1, sf->cur_pc ? (int)(sf->cur_pc - b->byte_code_buf) : -1, borrowed, at->u.ptr, tag, (int)(at - sf->arg_buf), b->arg_count, b->var_count, b->parts != NULL, (int)(sf->cur_sp - sf->arg_buf), j2_say_frames(sf->prev_frame));
            abort();
        }
    }
#endif
    return JS_CallInternal(caller_ctx, JS_MKPTR(JS_TAG_INT, sf), sf->t2_this, sf->t2_new_target, sf->t2_argc, sf->t2_argv, JS_CALL_FLAG_T2_FRAME | (flags & JS_CALL_FLAG_CONSTRUCTOR));
}

#ifdef T2_ASKS_HELD
/// For a test: a function borrows what a caller in C gives it. Asks behind the call whether that caller still holds everything, and in the same memory.
enum { T2_IS_ASKED = 1 << 20 };
static no_inline JSValue t2_call_asked(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags)
{
    enum { MOST = 16 };
    JSValue held[MOST + 1], ret;
    const int count = min_int(argc, MOST);
    for (int i = 0; i < count; i++)
        held[i] = js_dup(argv[i]);
    held[count] = js_dup(this_obj);
    js_dup(JS_MKPTR(JS_TAG_OBJECT, p));
    ret = t2_call(caller_ctx, p, this_obj, new_target, argc, argv, flags | T2_IS_ASKED, false);
    for (int i = 0; i <= count; i++) {
        const bool is_lost = JS_VALUE_HAS_REF_COUNT(held[i]) && JS_REF_COUNT(JS_VALUE_GET_PTR(held[i])) == 1, is_moved = i < count && (argv[i].u.uint64 != held[i].u.uint64 || argv[i].tag != held[i].tag);
        if (is_lost || is_moved) {
            char name[128];
            fflush(stdout);
            fprintf(stderr, "jit asks: behind %s:%d its caller in C %s argument %d of %d\n", JS_AtomGetStrRT(caller_ctx->rt, name, sizeof(name), p->u.func.function_bytecode->func_name), p->u.func.function_bytecode->line_num, is_lost ? "does not hold any more" : "has something else in the place of", i, count);
            abort();
        }
        JS_FreeValueRT(caller_ctx->rt, held[i]);
    }
    JS_FreeValueRT(caller_ctx->rt, JS_MKPTR(JS_TAG_OBJECT, p));
    return ret;
}
#endif

/// Runs a function in its second form. `argv` belongs to the caller, or goes over to the function if `moves`.
static no_inline JSValue t2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves)
{
    JSRuntime *rt = caller_ctx->rt;
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    JSContext *ctx = b->realm;
    T2Code *code = b->t2;
    JSStackFrame frame, *sf = &frame;
    int arg_count = b->arg_count, held = arg_count + b->var_count, i, given;
    size_t size = code->frame_bytes;
    bool borrowed = !moves && code->pure_args;
    JSValue *fp, ret;

#ifdef T2_ASKS_HELD
    if (!moves && !(flags & T2_IS_ASKED))
        return t2_call_asked(caller_ctx, p, this_obj, new_target, argc, argv, flags);
#endif
#ifdef LOKMA_PLANS
    if (unlikely(code->asks_plans) && !moves && !(flags & JS_CALL_FLAG_CONSTRUCTOR) && p_answer(caller_ctx, p, this_obj, argc, vc(argv), &ret))
        return ret;
#endif
    if (code->j2)
        return j2_call(caller_ctx, p, this_obj, new_target, argc, argv, flags, moves);
    if (unlikely(js_check_stack_overflow(rt, size)))
        return moves ? t2_overflow_free(caller_ctx, argv, argc) : JS_ThrowStackOverflow(caller_ctx);
    fp = alloca(size);
    given = min_int(argc, arg_count);
    if (likely(moves || borrowed)) {
        if (given > 0) {
            t2_move_value(&fp[0], &argv[0]);
            if (given > 1) {
                t2_move_value(&fp[1], &argv[1]);
                if (given > 2) {
                    t2_move_value(&fp[2], &argv[2]);
                    if (unlikely(given > 3))
                        t2_copy_values(fp + 3, argv + 3, given - 3);
                }
            }
        }
    } else if (given > 0) {
        t2_dup_values(fp, argv, given);
    }
    #pragma clang loop unroll(disable) vectorize(disable)
    for (i = given; i < held; i++)
        fp[i] = JS_UNDEFINED;
    sf->is_strict_mode = b->is_strict_mode;
    sf->is_constructor = (flags & JS_CALL_FLAG_CONSTRUCTOR) != 0;
    sf->cur_func = JS_MKPTR(JS_TAG_OBJECT, p);
    sf->arg_count = max_int(argc, arg_count);
    sf->arg_buf = fp;
    sf->var_buf = fp + arg_count;
    sf->var_refs = (JSVarRef **)((char *)fp + code->refs_at);
    sf->var_ref_count = b->var_ref_count;
    if (unlikely(b->var_ref_count != 0)) {
        #pragma clang loop unroll(disable) vectorize(disable)
        for (i = 0; i < b->var_ref_count; i++)
            sf->var_refs[i] = NULL;
    }
    sf->cur_gc_obj = NULL;
    sf->cur_pc = NULL;
    sf->closure_refs = p->u.func.var_refs;
    sf->t2_this = this_obj;
    sf->t2_new_target = new_target;
    sf->t2_caller = caller_ctx;
    sf->t2_code = code;
    sf->t2_argc = argc;
    sf->t2_argv = vc(argv);
    sf->prev_frame = rt->current_stack_frame;
    rt->current_stack_frame = sf;
    if (!moves)
        JS_REF_COUNT_INC(p);
    ret = t2_go(code, code->start, fp, ctx, sf);
    if (likely(!JS_IsException(ret))) {
        if (unlikely(b->var_ref_count != 0))
            t2_close_var_refs(rt, sf);
        #pragma clang loop unroll(disable) vectorize(disable)
        for (i = borrowed ? arg_count : 0; i < held; i++)
            JS_FreeValue(ctx, fp[i]);
        rt->current_stack_frame = sf->prev_frame;
    } else {
        ret = t2_call_unwind(caller_ctx, sf, flags, borrowed, given);
    }
    if (!moves)
        JS_FreeValueRT(rt, sf->cur_func);
    else if (unlikely(argc > given))
        t2_free_values(ctx, argv + given, argc - given);
    return ret;
}

static no_inline JSValue t2_call_copy(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, int argc, JSValue *argv)
{
#ifdef T2_ASKS_HELD
    return t2_call_asked(caller_ctx, p, this_obj, JS_UNDEFINED, argc, argv, 0);
#endif
    JSRuntime *rt = caller_ctx->rt;
    if (unlikely(js_check_stack_overflow(rt, 0)))
        return JS_ThrowStackOverflow(caller_ctx);
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    int arg_count = b->arg_count, held = arg_count + b->var_count;
    JSContext *ctx = b->realm;
    T2Code *code = b->t2;
    JSStackFrame sf;
    JSValue fp[T2_SMALL_FRAME];
    if (code->j2)
        return j2_call(caller_ctx, p, this_obj, JS_UNDEFINED, argc, argv, 0, false);
    int given = min_int(argc, arg_count), i;
    bool borrowed = code->pure_args;
    if (likely(borrowed)) {
        if (given > 0) {
            t2_move_value(&fp[0], &argv[0]);
            if (given > 1) {
                t2_move_value(&fp[1], &argv[1]);
                if (given > 2) {
                    t2_move_value(&fp[2], &argv[2]);
                    if (unlikely(given > 3))
                        t2_copy_values(fp + 3, argv + 3, given - 3);
                }
            }
        }
    } else if (given > 0) {
        t2_dup_values(fp, argv, given);
    }
    #pragma clang loop unroll(disable) vectorize(disable)
    for (i = given; i < held; i++)
        fp[i] = JS_UNDEFINED;
    sf.is_strict_mode = b->is_strict_mode;
    sf.is_constructor = false;
    sf.cur_func = JS_MKPTR(JS_TAG_OBJECT, p);
    sf.arg_count = max_int(argc, arg_count);
    sf.arg_buf = fp;
    sf.var_buf = fp + arg_count;
    sf.var_refs = NULL;
    sf.var_ref_count = 0;
    sf.cur_gc_obj = NULL;
    sf.cur_pc = NULL;
    sf.closure_refs = p->u.func.var_refs;
    sf.t2_this = this_obj;
    sf.t2_new_target = JS_UNDEFINED;
    sf.t2_caller = caller_ctx;
    sf.t2_code = code;
    sf.t2_argc = argc;
    sf.t2_argv = vc(argv);
    sf.prev_frame = rt->current_stack_frame;
    rt->current_stack_frame = &sf;
    JS_REF_COUNT_INC(p);
    JSValue ret = t2_go(code, code->start, fp, ctx, &sf);
    if (likely(!JS_IsException(ret))) {
        #pragma clang loop unroll(disable) vectorize(disable)
        for (i = borrowed ? arg_count : 0; i < held; i++)
            JS_FreeValue(ctx, fp[i]);
        rt->current_stack_frame = sf.prev_frame;
    } else {
        ret = t2_call_unwind(caller_ctx, &sf, 0, borrowed, given);
    }
    JS_FreeValueRT(rt, sf.cur_func);
    return ret;
}

static no_inline JSValue t2_construct(JSContext *ctx, int argc, JSValue *argv)
{
    JSValueConst func = argv[-2], new_target = argv[-1];
    if (likely(T2_TAG(func) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(func);
        if (likely(p->is_constructor) && likely(--ctx->interrupt_counter > 0)) {
            if (p->class_id == JS_CLASS_BYTECODE_FUNCTION) {
                if (likely(p->u.func.function_bytecode->t2 != NULL)) {
                    JSFunctionBytecode *b = p->u.func.function_bytecode;
                    JSValue ret;
                    if (!b->is_derived_class_constructor) {
                        JSValue obj = js_create_from_ctor(ctx, new_target, JS_CLASS_OBJECT);
                        if (unlikely(JS_IsException(obj))) {
                            for (int i = -2; i < argc; i++)
                                JS_FreeValue(ctx, argv[i]);
                            return JS_EXCEPTION;
                        }
                        ret = t2_call(ctx, p, obj, new_target, argc, argv, JS_CALL_FLAG_CONSTRUCTOR, true);
                        JS_FreeValue(ctx, argv[-2]);
                        JS_FreeValue(ctx, argv[-1]);
                        if (T2_TAG(ret) == JS_TAG_OBJECT || JS_IsException(ret)) {
                            JS_FreeValue(ctx, obj);
                            return ret;
                        }
                        JS_FreeValue(ctx, ret);
                        return obj;
                    }
                    ret = t2_call(ctx, p, JS_UNDEFINED, new_target, argc, argv, JS_CALL_FLAG_CONSTRUCTOR, true);
                    JS_FreeValue(ctx, argv[-2]);
                    JS_FreeValue(ctx, argv[-1]);
                    return ret;
                }
            } else {
                JSClassCall *call_func = ctx->rt->class_array[p->class_id].call;
                if (likely(call_func != NULL)) {
                    JSValue ret = call_func(ctx, func, new_target, argc, vc(argv), JS_CALL_FLAG_CONSTRUCTOR);
                    for (int i = -2; i < argc; i++)
                        JS_FreeValue(ctx, argv[i]);
                    return ret;
                }
            }
        }
    }
    JSValue ret = JS_CallConstructorInternal(ctx, func, new_target, argc, vc(argv), 0);

    for (int i = -2; i < argc; i++)
        JS_FreeValue(ctx, argv[i]);
    return ret;
}

/// The next step of a loop over an array iterator or over one of `Map` and `Set`, without the layers in between. The loop has read `next`
/// once, at its start, so the function that lies on the stack tells whether somebody has replaced it.
static no_inline int t2_for_of_next(JSContext *ctx, JSStackFrame *sf, JSValue *sp, int offset, const uint8_t *pc)
{
    if (T2_TAG(sp[offset]) == JS_TAG_OBJECT && T2_TAG(sp[offset + 1]) == JS_TAG_OBJECT) {
        JSObject *iterator = JS_VALUE_GET_OBJ(sp[offset]), *next = JS_VALUE_GET_OBJ(sp[offset + 1]);
        if (iterator->class_id == JS_CLASS_ARRAY_ITERATOR && next->class_id == JS_CLASS_C_FUNCTION
            && next->u.cfunc.c_function.iterator_next == js_array_iterator_next && next->u.cfunc.magic == 0) {
            JSArrayIteratorData *it = iterator->u.array_iterator_data;
            JSValueConst iterated = WriteBarrier_get(&it->obj);
            if (T2_TAG(iterated) == JS_TAG_OBJECT) {
                JSObject *list = JS_VALUE_GET_OBJ(iterated);
                if (list->class_id == JS_CLASS_ARRAY && T2_TAG(list->prop[0].u.value) == JS_TAG_INT) {
                    uint32_t len = (uint32_t)T2_INT(list->prop[0].u.value);
                    if (it->kind == JS_ITERATOR_KIND_VALUE) {
                        if (it->idx < list->u.array.count && it->idx < len) {
                            sp[0] = js_dup(list->u.array.u.values[it->idx++]);
                            sp[1] = JS_FALSE;
                            return 0;
                        }
                    } else if (it->kind == JS_ITERATOR_KIND_KEY_AND_VALUE && next->u.cfunc.realm == ctx) {
                        if (it->idx < list->u.array.count && it->idx < len) {
                            uint32_t idx = it->idx++;
                            JSValue pair[2] = { js_int32(idx), js_dup(list->u.array.u.values[idx]) };
                            JSValue tup = JS_NewArrayFrom(ctx, 2, pair);
                            if (unlikely(JS_IsException(tup))) {
                                JS_FreeValue(ctx, sp[offset]);
                                sp[offset] = JS_UNDEFINED;
                                sf->cur_pc = (uint8_t *)pc;
                                return -1;
                            }
                            sp[0] = tup;
                            sp[1] = JS_FALSE;
                            return 0;
                        }
                        if (it->idx >= len) {
                            WriteBarrier_set(ctx->rt, &it->obj, iterator, JS_UNDEFINED);
                            JS_FreeValue(ctx, sp[offset]);
                            sp[offset] = JS_UNDEFINED;
                            sp[0] = JS_UNDEFINED;
                            sp[1] = JS_TRUE;
                            return 0;
                        }
                    }
                }
            }
        } else if (next->class_id == JS_CLASS_C_FUNCTION && next->u.cfunc.c_function.iterator_next == js_map_iterator_next
                   && iterator->class_id == JS_CLASS_MAP_ITERATOR + next->u.cfunc.magic) {
            int done;
            sf->cur_pc = (uint8_t *)pc;
            JSValue value = js_map_iterator_next(next->u.cfunc.realm, sp[offset], 0, NULL, &done, next->u.cfunc.magic);
            bool failed = JS_IsException(value);
            if (unlikely(done || failed)) {
                JS_FreeValue(ctx, sp[offset]);
                sp[offset] = JS_UNDEFINED;
                if (failed)
                    return -1;
            }
            sp[0] = value;
            sp[1] = js_bool(done);
            return 0;
        }
    }
    sf->cur_pc = (uint8_t *)pc;
    return js_for_of_next(ctx, sp, offset);
}

/// The first of the long ways of the operations, `t2_far_…`. Each stores its result itself and returns whether there was an
/// exception. An operand that is not taken over is held all the same: a getter could change the variable that it was read from.
static no_inline void t2_free(JSContext *ctx, JSValue v) { js_free_value_rt(ctx->rt, v); }

static no_inline int t2_far_get(JSContext *ctx, JSStackFrame *sf, const JSValue *object, JSValue *to, T2IC *ic)
{
    JSValue held = js_dup(*object), v = t2_get_slow(ctx, sf, held, ic);
    JS_FreeValue(ctx, held);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
static no_inline int t2_far_get_free(JSContext *ctx, JSStackFrame *sf, const JSValue *at, JSValue *to, T2IC *ic)
{
    JSValue object = *at, v = t2_get_slow(ctx, sf, object, ic);
    JS_FreeValue(ctx, object);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
static no_inline int t2_far_length(JSContext *ctx, JSStackFrame *sf, const JSValue *at, JSValue *to, T2IC *ic, bool frees)
{
    JSValue object = frees ? *at : js_dup(*at), v = T2_TAG(object) == JS_TAG_STRING ? js_int32(JS_VALUE_GET_STRING(object)->len) : t2_get_slow(ctx, sf, object, ic);
    JS_FreeValue(ctx, object);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
static no_inline int t2_far_set(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *value, T2IC *ic, bool frees)
{
    JSValue object = *at;
    int r = t2_set_slow(ctx, sf, object, *value, ic, T2_WRITE);
    if (frees)
        JS_FreeValue(ctx, object);
    return r < 0;
}
static no_inline int t2_far_define(JSContext *ctx, JSStackFrame *sf, const JSValue *object, const JSValue *value, T2IC *ic)
{
    return t2_set_slow(ctx, sf, *object, *value, ic, T2_DEFINE) < 0;
}
static inline __attribute__((always_inline)) void t2_let_go_of_private(JSContext *ctx, JSValue object, JSValue name, uint32_t x)
{
    if (x & T2_X_OWNS_B)
        JS_FreeValue(ctx, name);
    if (x & T2_X_OWNS_A)
        JS_FreeValue(ctx, object);
}
static no_inline int t2_far_private_get(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *name, JSValue *to, uint32_t x, T2IC *ic)
{
    JSValue object = *at, key = *name, v = t2_private_get_slow(ctx, sf, object, key, ic);
    t2_let_go_of_private(ctx, object, key, x);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
static no_inline int t2_far_private_set(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *name, const JSValue *value, uint32_t x, T2IC *ic)
{
    JSValue object = *at, key = *name;
    int r = t2_private_set_slow(ctx, sf, object, key, *value, ic, T2_WRITE);
    t2_let_go_of_private(ctx, object, key, x);
    return r < 0;
}
static no_inline int t2_far_private_define(JSContext *ctx, JSStackFrame *sf, const JSValue *object, const JSValue *name, const JSValue *value, uint32_t x, T2IC *ic)
{
    JSValue key = *name;
    int r = t2_private_set_slow(ctx, sf, *object, key, *value, ic, T2_DEFINE);
    t2_let_go_of_private(ctx, JS_UNDEFINED, key, x & T2_X_OWNS_B);
    return r < 0;
}
static no_inline int t2_far_private_mark(JSContext *ctx, JSStackFrame *sf, const JSValue *home, JSValue *to, uint32_t x, T2IC *ic)
{
    JSValue object = *home, mark = t2_private_mark_slow(ctx, sf, object, ic);
    if (x & T2_X_OWNS_A)
        JS_FreeValue(ctx, object);
    if (unlikely(JS_IsException(mark)))
        return 1;
    *to = mark;
    return 0;
}
static no_inline int t2_far_private_brand(JSContext *ctx, JSStackFrame *sf, const JSValue *object, const JSValue *function, T2IC *ic)
{
    return t2_private_brand_slow(ctx, sf, *object, *function, ic) < 0;
}
static no_inline int t2_far_get_var(JSContext *ctx, JSStackFrame *sf, JSValue *to, T2IC *ic, int throws)
{
    JSValue v = t2_get_var_slow(ctx, sf, ic, throws);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
/// Something with a place of its own could not be born, because there is no memory for it. Only now the frame says where it is: as long as there is memory nobody asks behind a birth, and
/// the unwinding does.
static no_inline __attribute__((cold)) int t2_not_born(JSContext *ctx, const uint8_t *pc)
{
    ctx->rt->current_stack_frame->cur_pc = (uint8_t *)pc;
    return 1;
}
/// The general way of `at[key]`.
static inline __attribute__((always_inline)) int t2_element_of(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *key, JSValue *to, uint32_t x, const uint8_t *pc)
{
    JSValue object = x & T2_X_OWNS_A ? *at : js_dup(*at), v;
    const bool is_there = T2_TAG(object) == JS_TAG_OBJECT && T2_TAG(*key) == JS_TAG_INT && js_get_fast_array_element(ctx, JS_VALUE_GET_OBJ(object), T2_INT(*key), &v);
    if (!is_there)
        v = t2_element_slow(ctx, sf, object, *key, x, pc);
    JS_FreeValue(ctx, object);
    if (unlikely(JS_IsException(v)))
        return is_there ? t2_not_born(ctx, pc) : 1;
    *to = v;
    return 0;
}
static no_inline int t2_far_element(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *key, JSValue *to, uint32_t x, const uint8_t *pc) { return t2_element_of(ctx, sf, at, key, to, x, pc); }
/// Whether an element is `null`. -1 if reading it throws.
static no_inline int t2_far_element_null(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *key, uint32_t x, const uint8_t *pc)
{
    JSValue v;
    if (t2_element_of(ctx, sf, at, key, &v, x, pc))
        return -1;
    JS_FreeValue(ctx, v);
    return T2_TAG(v) == JS_TAG_NULL;
}
static no_inline int t2_far_set_element(JSContext *ctx, JSStackFrame *sf, const JSValue *at, const JSValue *key, const JSValue *value, uint32_t x, const uint8_t *pc)
{
    JSValue object = *at;
    int r = t2_set_element_slow(ctx, sf, object, *key, *value, x, pc);
    if (x & T2_X_OWNS_A)
        JS_FreeValue(ctx, object);
    return r < 0;
}
typedef long long T2Pair __attribute__((vector_size(16), aligned(8), may_alias));
#define T2_NOTHING ((T2Pair){ 0, JS_TAG_UNDEFINED })
_Static_assert(sizeof(JSValue) == sizeof(T2Pair) && offsetof(JSValue, tag) == 8 && sizeof(T2FrameHead) == sizeof(T2Pair)
        && offsetof(JSStackFrame, arg_count) - offsetof(JSStackFrame, var_ref_count) == offsetof(T2FrameHead, arg_count)
        && offsetof(JSStackFrame, is_strict_mode) - offsetof(JSStackFrame, var_ref_count) == offsetof(T2FrameHead, is_strict_mode)
        && offsetof(JSStackFrame, is_constructor) - offsetof(JSStackFrame, var_ref_count) == offsetof(T2FrameHead, is_constructor)
        && offsetof(JSStackFrame, cur_sp) - offsetof(JSStackFrame, var_ref_count) == sizeof(T2FrameHead), "a frame lies as T2FrameHead says");

/// The ways into a function from machine code. On the stack of `caller` lie the object, if it is a method, the function and `argc`
/// arguments. All of them are used up, and the result takes the place of the first. While the code of a frame runs, this frame is
/// `current_stack_frame`: every function of the engine puts back what it finds.
static inline __attribute__((always_inline)) int t2_leave_call(JSRuntime *rt, JSValue *argv, bool is_method, JSValue ret)
{
    if (JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(argv[-1])) <= 0)
        js_free_value_rt(rt, argv[-1]);
    if (is_method)
        JS_FreeValueRT(rt, argv[-2]);
    argv[is_method ? -2 : -1] = ret;
    return JS_IsException(ret);
}

/// Everything that has no way of its own: no function, no machine code, more arguments than parameters, other classes, an interrupt.
static no_inline int t2_call_other(JSContext *ctx, JSValue *argv, int argc, bool is_method)
{
    JSValue func = argv[-1], ret;
    JSValueConst this_obj = is_method ? argv[-2] : JS_UNDEFINED;

    T2_TAKES(OTHER);
    if (likely(T2_TAG(func) == JS_TAG_OBJECT) && likely(--ctx->interrupt_counter > 0)) {
        JSObject *p = JS_VALUE_GET_OBJ(func);
        JSClassCall *call_func = ctx->rt->class_array[p->class_id].call;
        if (p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode->t2) {
            ret = t2_call(ctx, p, this_obj, JS_UNDEFINED, argc, argv, 0, true);
            goto taken;
        }
        if (likely(call_func != NULL)) {
            ret = call_func(ctx, func, this_obj, argc, vc(argv), 0);
            goto done;
        }
    }
    ret = JS_CallInternal(ctx, func, this_obj, JS_UNDEFINED, argc, vc(argv), 0);
done:
    for (int i = 0; i < argc; i++)
        JS_FreeValue(ctx, argv[i]);
taken:
    JS_FreeValue(ctx, func);
    if (is_method)
        JS_FreeValue(ctx, argv[-2]);
    argv[is_method ? -2 : -1] = ret;
    return JS_IsException(ret);
}

static inline __attribute__((always_inline)) JSValue t2_enter_frame(JSContext *caller_ctx, JSStackFrame *caller, JSStackFrame *sf, JSValue *fp, JSValue *argv, int argc, bool is_method, bool is_small)
{
    JSObject *p = JS_VALUE_GET_OBJ(argv[-1]);
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    T2Code *code = b->t2;
    JSRuntime *rt;
    JSValue *at = fp + argc, *end = fp + code->held, ret;

    assert(caller_ctx->rt->current_stack_frame == caller);
    if (argc > 0) {
        t2_move_value(fp, argv);
        if (argc > 1) {
            t2_move_value(fp + 1, argv + 1);
            if (unlikely(argc > 2))
                t2_copy_values(fp + 2, argv + 2, argc - 2);
        }
    }
    #pragma clang loop unroll(disable) vectorize(disable)
    for (; at < end; at++)
        *(T2Pair *)at = T2_NOTHING;
    sf->prev_frame = caller;
    sf->cur_func = JS_MKPTR(JS_TAG_OBJECT, p);
    sf->arg_buf = fp;
    sf->var_buf = (JSValue *)((char *)fp + code->var_at);
    sf->var_refs = NULL;
    sf->cur_pc = NULL;
    *(T2Pair *)&sf->var_ref_count = *(const T2Pair *)&code->head;
    if (!is_small) {
        sf->var_refs = (JSVarRef **)((char *)fp + code->refs_at);
        #pragma clang loop unroll(disable) vectorize(disable)
        for (int i = 0; i < code->head.var_ref_count; i++)
            sf->var_refs[i] = NULL;
    }
    sf->cur_gc_obj = NULL;
    sf->closure_refs = p->u.func.var_refs;
    if (is_method)
        t2_move_value((JSValue *)&sf->t2_this, &argv[-2]);
    else
        *(T2Pair *)&sf->t2_this = T2_NOTHING;
    *(T2Pair *)&sf->t2_new_target = T2_NOTHING;
    sf->t2_caller = caller_ctx;
    sf->t2_code = code;
    sf->t2_argc = argc;
    sf->t2_argv = vc(argv);
    caller_ctx->rt->current_stack_frame = sf;
    ret = t2_go(code, code->start, fp, b->realm, sf);
    rt = sf->t2_caller->rt;
    if (unlikely(JS_IsException(ret)))
        return t2_call_unwind(sf->t2_caller, sf, 0, false, sf->t2_argc);
    if (!is_small) {
        #pragma clang loop unroll(disable) vectorize(disable)
        for (int i = 0; i < sf->var_ref_count; i++) {
            if (unlikely(sf->var_refs[i] != NULL)) {
                t2_close_var_refs(rt, sf);
                break;
            }
        }
    }
    at = sf->arg_buf;
    end = at + sf->t2_code->held;
    #pragma clang loop unroll(disable) vectorize(disable)
    for (; at < end; at++)
        JS_FreeValueRT(rt, *at);
    rt->current_stack_frame = sf->prev_frame;
    return ret;
}

static inline __attribute__((always_inline)) int t2_enter_small(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method)
{
    struct { JSStackFrame sf; JSValue fp[T2_SMALL_FRAME]; } frame;
    T2_TAKES(SMALL);
    JSValue ret = t2_enter_frame(ctx, caller, &frame.sf, frame.fp, argv, argc, is_method, true);
    return t2_leave_call(frame.sf.t2_caller->rt, (JSValue *)frame.sf.t2_argv, is_method, ret);
}
static no_inline int t2_enter_function(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc) { return t2_enter_small(ctx, caller, argv, argc, false); }
static no_inline int t2_enter_method(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc) { return t2_enter_small(ctx, caller, argv, argc, true); }
#ifdef LOKMA_PLANS
static no_inline int j2_call_from_first(JSContext *ctx, JSObject *p, JSValue *argv, int argc, bool is_method);
#endif
static no_inline int t2_enter_large(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method)
{
    JSStackFrame sf;
    JSValue *fp = alloca(JS_VALUE_GET_OBJ(argv[-1])->u.func.function_bytecode->t2->frame_bytes);
    T2_TAKES(LARGE);
#ifdef LOKMA_PLANS
    JSObject *f = JS_VALUE_GET_OBJ(argv[-1]);
    JSValue planned;
    if (unlikely(f->u.func.function_bytecode->t2->asks_plans)
        && p_answer(ctx, f, is_method ? argv[-2] : JS_UNDEFINED, argc, vc(argv), &planned)) {
        t2_free_values(ctx, argv, argc);
        return t2_leave_call(ctx->rt, argv, is_method, planned);
    }
    if (f->u.func.function_bytecode->t2->j2)
        return j2_call_from_first(ctx, f, argv, argc, is_method);
#endif
    JSValue ret = t2_enter_frame(ctx, caller, &sf, fp, argv, argc, is_method, false);
    return t2_leave_call(ctx->rt, argv, is_method, ret);
}

static inline __attribute__((always_inline)) int t2_enter_c(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method)
{
    JSObject *p = JS_VALUE_GET_OBJ(argv[-1]);
    JSRuntime *rt = ctx->rt;
    JSValueConst this_obj = is_method ? argv[-2] : JS_UNDEFINED;
    JSStackFrame sf;
    JSValue ret;

    assert(rt->current_stack_frame == caller);
    T2_TAKES(ENGINE);
    sf.prev_frame = caller;
    sf.cur_func = JS_MKPTR(JS_TAG_OBJECT, p);
    sf.arg_buf = argv;
    sf.arg_count = argc;
    sf.is_strict_mode = false;
    sf.is_constructor = false;
    rt->current_stack_frame = &sf;
    ret = p->u.cfunc.cproto == JS_CFUNC_generic
        ? p->u.cfunc.c_function.generic(p->u.cfunc.realm, this_obj, argc, vc(argv))
        : p->u.cfunc.c_function.generic_magic(p->u.cfunc.realm, this_obj, argc, vc(argv), p->u.cfunc.magic);
    rt->current_stack_frame = caller;
    #pragma clang loop unroll(disable) vectorize(disable)
    for (int i = 0; i < argc; i++)
        JS_FreeValueRT(rt, argv[i]);
    return t2_leave_call(rt, argv, is_method, ret);
}
static no_inline int t2_enter_c_function(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc) { return t2_enter_c(ctx, caller, argv, argc, false); }
static no_inline int t2_enter_c_method(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc) { return t2_enter_c(ctx, caller, argv, argc, true); }

/// Functions of the engine that machine code answers itself, as long as no script can run and nothing is thrown that a script could catch: so
/// nobody can see that the function had no frame. The number in the object always belongs to the function in it: js_replace_c_function()
/// sets both.
enum {
    T2_ASK, T2_PROTOTYPE_OF, T2_IS_ARRAY, T2_CALL, T2_PUSH, T2_HAS_OWN, T2_BIND,
    T2_INDEX_OF, T2_INCLUDES, T2_STARTS_WITH, T2_ENDS_WITH, T2_CHAR_CODE_AT, T2_CHAR_AT, T2_AT, T2_SLICE,
    T2_FIRST_OF_TEXT = T2_INDEX_OF,
};

/// Whether `func` is the function of the engine with this number.
#define T2_ANSWERS(func, number) (T2_TAG(func) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(func)->class_id == JS_CLASS_C_FUNCTION && JS_VALUE_GET_OBJ(func)->u.cfunc.t2_answer == (number))

/// Lets go of values that lie side by side on the stack, all of them objects or texts, if none of them dies by it. One that lies there twice and
/// is held by nobody else dies too. Otherwise nothing has changed.
static inline __attribute__((always_inline)) bool t2_let_go_of_all(const JSValue *at, int count)
{
    int i = 0;
    for (; i < count; i++) if (unlikely(JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(at[i])) == 0)) goto back;
    return true;
back:
    __asm__("" : "+r"(i));
    #pragma clang loop unroll(disable)
    do JS_REF_COUNT_INC(JS_VALUE_GET_PTR(at[i])); while (i--);
    return false;
}

static JSValue js_string_indexOf(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int lastIndexOf);
static JSValue js_string_includes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);
static JSValue js_string_charCodeAt(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue js_string_charAt(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue js_string_at(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue js_string_slice(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static int string_indexof(JSString *p1, JSString *p2, int from);
static int string_cmp(JSString *p1, JSString *p2, int x1, int x2, int len);
static inline int js_place_in(int place, int len);

static uint8_t t2_answer_of(JSCFunction *func, int magic)
{
    if (func == (JSCFunction *)js_object_getPrototypeOf && !magic)
        return T2_PROTOTYPE_OF;
    if (func == js_array_isArray)
        return T2_IS_ARRAY;
    if (func == js_function_call)
        return T2_CALL;
    if (func == (JSCFunction *)js_array_push && !magic)
        return T2_PUSH;
    if (func == js_object_hasOwnProperty)
        return T2_HAS_OWN;
    if (func == js_function_bind)
        return T2_BIND;
    if (func == (JSCFunction *)js_string_indexOf && !magic)
        return T2_INDEX_OF;
    if (func == (JSCFunction *)js_string_includes)
        return T2_INCLUDES + magic;
    if (func == js_string_charCodeAt)
        return T2_CHAR_CODE_AT;
    if (func == js_string_charAt)
        return T2_CHAR_AT;
    if (func == js_string_at)
        return T2_AT;
    if (func == js_string_slice)
        return T2_SLICE;
    return T2_ASK;
}

/// Whether `list` is an array to which a value can be added without a question to anybody, as js_array_push asks it.
static bool t2_takes_values(JSContext *realm, JSValueConst list)
{
    JSObject *p = JS_VALUE_GET_OBJ(list);
    return T2_TAG(list) == JS_TAG_OBJECT && p->class_id == JS_CLASS_ARRAY && p->fast_array && p->extensible
        && p->shape->proto == JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_ARRAY]) && realm->std_array_prototype
        && T2_TAG(p->prop[0].u.value) == JS_TAG_INT && (uint32_t)T2_INT(p->prop[0].u.value) == p->u.array.count
        && (get_shape_prop(p->shape)->flags & JS_PROP_WRITABLE);
}

/// Functions of a text, with a flat text for `this`, flat texts and whole numbers for the arguments, and nothing missing but the last one: no
/// script can run then, and nothing but the end of the memory can throw, an error that never says where it was. Everything else goes the
/// usual way, and so does a search in a long text, which has to be stopped.
static no_inline int t2_enter_text(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc)
{
    JSObject *f = JS_VALUE_GET_OBJ(argv[-1]);
    JSRuntime *rt = ctx->rt;
    int answer = f->u.cfunc.t2_answer, length, from, to;
    JSString *text, *part;
    JSValue ret;

    assert(answer == t2_answer_of(f->u.cfunc.c_function.generic, f->u.cfunc.magic));
    if (unlikely(T2_TAG(argv[-2]) != JS_TAG_STRING || argc < 1 || argc > 2 || (argc == 2 && T2_TAG(argv[1]) != JS_TAG_INT)))
        goto ask;
    text = JS_VALUE_GET_STRING(argv[-2]);
    length = text->len;
    if (answer <= T2_ENDS_WITH) {
        if (unlikely(T2_TAG(argv[0]) != JS_TAG_STRING || length >= JS_LONG_TEXT))
            goto ask;
        part = JS_VALUE_GET_STRING(argv[0]);
        from = argc == 2 ? js_place_in(T2_INT(argv[1]), length) : answer == T2_ENDS_WITH ? length : 0;
        if (answer <= T2_INCLUDES) {
            if (likely(part->len == 1 && !part->is_wide_char && !text->is_wide_char)) {
                const uint8_t *letters = str8(text), *found = memchr(letters + from, *str8(part), length - from);
                from = found ? (int)(found - letters) : -1;
            } else {
                from = string_indexof(text, part, from);
            }
            ret = answer == T2_INDEX_OF ? js_int32(from) : js_bool(from >= 0);
        } else {
            if (answer == T2_ENDS_WITH)
                from -= part->len;
            ret = js_bool(from >= 0 && (int)part->len <= length - from && !string_cmp(text, part, from, 0, part->len));
        }
        JS_FreeValueRT(rt, argv[0]);
    } else {
        if (unlikely(T2_TAG(argv[0]) != JS_TAG_INT))
            goto ask;
        from = T2_INT(argv[0]);
        if (answer == T2_SLICE) {
            to = argc == 2 ? T2_INT(argv[1]) : length;
            from = js_place_in(from < 0 ? from + length : from, length);
            to = max_int(from, js_place_in(to < 0 ? to + length : to, length));
        } else {
            if (answer == T2_AT && from < 0)
                from += length;
            if (unlikely((uint32_t)from >= (uint32_t)length)) {
                if (answer != T2_CHAR_AT) {
                    ret = answer == T2_AT ? JS_UNDEFINED : JS_NAN;
                    goto done;
                }
                from = to = 0;
            } else if (answer == T2_CHAR_CODE_AT) {
                ret = js_int32(string_get(text, from));
                goto done;
            } else {
                to = from + 1;
            }
        }
        ret = js_sub_string(ctx, text, from, to);
    }
done:
    T2_TAKES(ANSWER);
    return t2_leave_call(rt, argv, true, ret);
ask:
    return likely(argc >= f->u.cfunc.length) ? t2_enter_c_method(ctx, caller, argv, argc) : t2_call_other(ctx, argv, argc, true);
}

/// The machine code did not know the step to the layout in which a property that is there waits, so the layout was copied. Each class costs a method that once,
/// and once more after a collection. When it happens at three of four objects, over many of them, waiting costs more than it saves.
static void t2_count_unknown(JSFunctionBytecode *b)
{
    enum { T2_MOST_UNKNOWN = 64 };
    if (b->bound_unknown < UINT8_MAX)
        b->bound_unknown++;
    if (b->bound_unknown >= T2_MOST_UNKNOWN && b->bound_unknown * 4 >= b->bound_left * 3)
        b->is_bound_at_once = true;
}

/// More properties than this wait in no object. Each that is asked for changes the layout, and that is a walk over all of them.
#ifndef T2_MOST_THAT_WAIT
#define T2_MOST_THAT_WAIT 256
#endif

/// `object.name = func.bind(object)` with nothing else bound: the property only takes over `func` and waits until somebody reads it. A function whose name or
/// length is no plain value or can be written, a setter or a locked property in the way, an object that is not a plain one, or the name `constructor`, which
/// the words of an error look at without reading it: false, and nothing has changed. The table remembers the way from a layout to the one with the property
/// that waits, for a new one as for one that is there. For the latter the layout is walked over and copied until the table knows it. When the table hardly
/// ever knows it, because a collection empties it before a class has its next turn, the method does not wait any more (t2_count_unknown). Of a wide object
/// the copies are so large that they bring the next collection, which empties the table, and the next object makes them again. So there a function is bound
/// at once, and that counts as if somebody had asked for it.
static no_inline bool t2_bind_late(JSContext *realm, JSValueConst func, JSValueConst object, JSAtom atom)
{
    enum { T2_WAITS = JS_PROP_C_W_E | JS_PROP_AUTOINIT };
    JSRuntime *rt = realm->rt;
    JSObject *f = JS_VALUE_GET_OBJ(func), *p = JS_VALUE_GET_OBJ(object);
    JSShape *old = p->shape, *next;
    JSProperty *slot;
    uint32_t offset;
    bool hides;

    if ((f->shape != realm->function_shape && !(js_is_settled(f, JS_ATOM_length) && js_is_settled(f, JS_ATOM_name)))
        || f->u.func.function_bytecode->realm != realm || p->class_id != JS_CLASS_OBJECT || p->is_exotic || p->is_prototype
        || !old->is_hashed || __JS_AtomIsTaggedInt(atom) || atom == JS_ATOM_constructor)
        return false;
    void *key = t2_key(rt->atom_array[atom], T2_BIND_LATE);
    const T2Known *known = t2_look(rt, old, key);
    if (likely(known)) {
        next = known->holder;
        offset = known->offset;
        if (next->prop_count != old->prop_count && !p->extensible)
            return false;
        JS_REF_COUNT_INC(next);
    } else {
        JSShapeProperty *prs = find_own_property(&slot, p, atom);
        if (prs) {
            if ((prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH | JS_PROP_C_W_E)) != JS_PROP_C_W_E)
                return false;
            if (old->prop_count > JS_KEPT_SHAPE_PROPERTIES) {
                js_count_asked(f->u.func.function_bytecode, old->prop_count);
                return false;
            }
            t2_count_unknown(f->u.func.function_bytecode);
            offset = (char *)slot - (char *)p->prop;
            next = js_shape_with_flags(realm, old, prs - get_shape_prop(old), T2_WAITS);
            if (!next)
                goto no_memory;
            if (t2_may_count(rt, old) && t2_may_count(rt, next))
                t2_learn(rt, old, key, next, offset, atom);
        } else {
            if (!p->extensible || !t2_may_hide(p->shape->proto, atom, &hides))
                return false;
            if (old->prop_count >= T2_MOST_THAT_WAIT) {
                js_count_asked(f->u.func.function_bytecode, old->prop_count);
                return false;
            }
            bool is_kept = t2_remembers_hiding(rt, old, atom, T2_WAITS);
            if (is_kept)
                js_dup_shape(old);
            slot = add_property(realm, p, atom, T2_WAITS);
            if (slot && is_kept && p->shape != old && p->shape->is_hashed && t2_learn(rt, old, key, p->shape, (char *)slot - (char *)p->prop, atom))
                rt->t2_hides |= hides;
            if (is_kept)
                js_free_shape(rt, old);
            if (!slot)
                goto no_memory;
            goto fill;
        }
    }
    if (next->prop_size != old->prop_size) {
        JSProperty *props = js_resize_props(realm, p, old->prop_size, next->prop_size);
        if (!props) {
            js_free_shape(rt, next);
            goto no_memory;
        }
        p->prop = props;
    }
    slot = (JSProperty *)((char *)p->prop + offset);
    p->shape = next;
    if (next->prop_count == old->prop_count) {
        JSValue was = slot->u.value;
        slot->u.init.realm_and_id = JS_AUTOINIT_ID_BOUND;
        slot->u.init.opaque = f;
        f->is_bound_late = true;
        js_free_shape(rt, old);
        JS_FreeValueRT(rt, was);
        return true;
    }
    if (unlikely(next->prop_size > old->prop_size))
        js_count_growth(rt, p, old->prop_size);
    js_free_shape(rt, old);
fill:
    slot->u.init.realm_and_id = JS_AUTOINIT_ID_BOUND;
    slot->u.init.opaque = f;
    f->is_bound_late = true;
    return true;
no_memory:
    JS_FreeValue(realm, JS_GetException(realm));
    return false;
}

/// Whether the method call that goes on at `pc` is followed by a store of its answer in a named property. A tail call can be the last of its function:
/// behind it nothing is read.
static bool t2_stores_next(const uint8_t *pc)
{
    return pc[-3] == OP_call_method && *pc == OP_put_field;
}

/// One more property waits for a function to be bound. The two counts are of the last 128 to 255.
static void t2_count_left(JSFunctionBytecode *b)
{
    if (b->bound_left == UINT8_MAX) {
        b->bound_left /= 2;
        b->bound_unknown /= 2;
        b->bound_asked /= 2;
    }
    b->bound_left++;
}

/// Whether a property may wait for this function to be bound. Asked in front of t2_bind_late(), so that a method that does not wait any more costs no call.
static inline bool t2_can_wait(const JSRuntime *rt, JSValueConst func)
{
    return T2_TAG(func) == JS_TAG_OBJECT && js_class_has_bytecode(JS_VALUE_GET_OBJ(func)->class_id)
        && !JS_VALUE_GET_OBJ(func)->u.func.function_bytecode->is_bound_at_once && !rt->binds_at_once;
}

/// The answer without a frame, or the usual way.
static no_inline int t2_enter_answer(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc)
{
    JSObject *f = JS_VALUE_GET_OBJ(argv[-1]), *p;
    JSRuntime *rt = ctx->rt;
    JSValue this_obj = argv[-2], value = argv[0], ret;

    assert(f->u.cfunc.t2_answer == t2_answer_of(f->u.cfunc.c_function.generic, f->u.cfunc.magic));
    switch (f->u.cfunc.t2_answer) {
    case T2_IS_ARRAY:
        p = JS_VALUE_GET_OBJ(value);
        if (unlikely(argc != 1 || T2_TAG(value) != JS_TAG_OBJECT || p->class_id == JS_CLASS_PROXY))
            break;
        ret = js_bool(p->class_id == JS_CLASS_ARRAY);
        JS_FreeValueRT(rt, value);
        goto done;
    case T2_CALL: {
        T2Way way;
        JSAtom name;
        p = JS_VALUE_GET_OBJ(value);
        if (argc != 2 || !T2_ANSWERS(this_obj, T2_HAS_OWN) || T2_TAG(value) != JS_TAG_OBJECT || p->is_exotic || !t2_can_be_name(argv[1]))
            break;
        name = js_get_atom_index(rt, (JSAtomStruct *)JS_VALUE_GET_PTR(argv[1]));
        if (rt->atom_array[name]->len <= T2_LONGEST_NAME && t2_find_shared(ctx, p, name, JS_VALUE_GET_PTR(argv[1]), &way, true)) {
            ret = js_bool(!way.holder);
        } else {
            JSShapeProperty *prs = find_own_property1(p, name);
            if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF)
                break;
            ret = js_bool(prs != NULL);
        }
        JS_FreeValueRT(rt, value);
        JS_FreeValueRT(rt, argv[1]);
        goto done;
    }
    case T2_BIND:
        if (argc != 1 || !t2_can_wait(rt, this_obj) || T2_TAG(value) != JS_TAG_OBJECT || !t2_stores_next(caller->cur_pc) || T2_TAG(argv[-3]) != JS_TAG_OBJECT
            || JS_VALUE_GET_PTR(argv[-3]) != JS_VALUE_GET_PTR(value) || !t2_bind_late(f->u.cfunc.realm, this_obj, value, get_u32(caller->cur_pc + 1)))
            break;
        t2_count_left(JS_VALUE_GET_OBJ(this_obj)->u.func.function_bytecode);
        T2_TAKES(ANSWER);
        JS_FreeValueRT(rt, value);
        JS_FreeValueRT(rt, argv[-1]);
        argv[-2] = JS_MKVAL(JS_TAG_UNINITIALIZED, 0);
        return 0;
    case T2_PUSH:
        p = JS_VALUE_GET_OBJ(this_obj);
        if (argc != 1 || !t2_takes_values(f->u.cfunc.realm, this_obj) || p->u.array.count >= INT32_MAX)
            break;
        if (p->u.array.count >= p->u.array.u1.size && unlikely(expand_fast_array(ctx, p, p->u.array.count + 1))) {
            JS_FreeValueRT(rt, value);
            ret = JS_EXCEPTION;
            goto done;
        }
        p->u.array.u.values[p->u.array.count++] = value;
        ret = p->prop[0].u.value = js_int32(p->u.array.count);
        goto done;
    }
    return t2_enter_c_method(ctx, caller, argv, argc);
done:
    T2_TAKES(ANSWER);
    return t2_leave_call(rt, argv, true, ret);
}

/// A call of a function that may only look: the answer that is known, or the usual way.
static no_inline int t2_enter_looking_any(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method)
{
    JSObject *p = JS_VALUE_GET_OBJ(argv[-1]);
    JSValue ret;

    if (t2_ask(ctx, p, argc, argv, &ret)) {
        T2_TAKES(LOOKED);
        #pragma clang loop unroll(disable) vectorize(disable)
        for (int i = 0; i < argc; i++)
            JS_FreeValueRT(ctx->rt, argv[i]);
        return t2_leave_call(ctx->rt, argv, is_method, ret);
    }
    if (!p->u.func.function_bytecode->t2->fits_small_frame)
        return t2_enter_large(ctx, caller, argv, argc, is_method);
    return is_method ? t2_enter_method(ctx, caller, argv, argc) : t2_enter_function(ctx, caller, argv, argc);
}

/// What the entry itself needs of the stack beside the places of a frame, and what a C function gets for its arguments at most.
#define T2_ENTRY_STACK 1024
#define T2_C_STACK 4352

/// The counter of interrupts is at its end. If that is so only because the run is watched, the call leaves a note and goes in as always: a recursion needs
/// no more of the stack while it is watched. A function that is judged already needs no notes.
static no_inline __attribute__((cold)) bool t2_call_is_watched(JSContext *ctx, JSStackFrame *sf, JSValueConst function)
{
    if (!t2_is_watched(ctx))
        return false;
    if (sf->t2_code->runs_left)
        t2_take_note(ctx->rt, sf->cur_pc, function);
    ctx->interrupt_counter = 2;
    return true;
}

/// A call from the first JIT into code of the second compiler.
static no_inline int j2_call_from_first(JSContext *ctx, JSObject *p, JSValue *argv, int argc, bool is_method)
{
    return t2_leave_call(ctx->rt, argv, is_method, j2_call(ctx, p, is_method ? argv[-2] : JS_UNDEFINED, JS_UNDEFINED, argc, argv, 0, true));
}

static inline __attribute__((always_inline)) int t2_call_at(JSContext *ctx, JSStackFrame *sf, JSValue *argv, int argc, const uint8_t *pc, bool is_method)
{
    sf->cur_pc = (uint8_t *)pc;
    if (unlikely(ctx->interrupt_counter <= 1) && !t2_call_is_watched(ctx, sf, argv[-1])) {
        const int throws = t2_call_other(ctx, argv, argc, is_method);
        j2_asks_loop(ctx, sf);
        return throws;
    }
    if (likely(T2_TAG(argv[-1]) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(argv[-1]);
        if (p->class_id == JS_CLASS_BYTECODE_FUNCTION) {
            T2Code *code = p->u.func.function_bytecode->t2;
            if (likely(code != NULL) && likely(argc <= (int)code->head.arg_count) && likely(!js_check_stack_overflow(ctx->rt, (size_t)code->frame_bytes + T2_ENTRY_STACK))) {
#ifdef LOKMA_PLANS
                if (code->j2 && likely(!code->asks_plans))
#else
                if (code->j2)
#endif
                    return j2_call_from_first(ctx, p, argv, argc, is_method);
                ctx->interrupt_counter--;
                if (unlikely(!code->small_frame))
                    return code->only_looks ? t2_enter_looking(ctx, sf, argv, argc, is_method, code) : t2_enter_large(ctx, sf, argv, argc, is_method);
                return is_method ? t2_enter_method(ctx, sf, argv, argc) : t2_enter_function(ctx, sf, argv, argc);
            }
        } else if (p->class_id == JS_CLASS_C_FUNCTION && likely(p->u.cfunc.cproto <= JS_CFUNC_generic_magic) && likely(argc >= p->u.cfunc.length) && likely(!js_check_stack_overflow(ctx->rt, T2_C_STACK))) {
            ctx->interrupt_counter--;
            if (is_method && p->u.cfunc.t2_answer)
                return p->u.cfunc.t2_answer >= T2_FIRST_OF_TEXT ? t2_enter_text(ctx, sf, argv, argc) : t2_enter_answer(ctx, sf, argv, argc);
            return is_method ? t2_enter_c_method(ctx, sf, argv, argc) : t2_enter_c_function(ctx, sf, argv, argc);
        } else if (is_method && p->class_id == JS_CLASS_C_FUNCTION && p->u.cfunc.t2_answer >= T2_FIRST_OF_TEXT && likely(!js_check_stack_overflow(ctx->rt, T2_C_STACK))) {
            ctx->interrupt_counter--;
            return t2_enter_text(ctx, sf, argv, argc);
        }
    }
    return t2_call_other(ctx, argv, argc, is_method);
}
static no_inline int t2_far_call(JSContext *ctx, JSStackFrame *sf, JSValue *argv, int argc, const uint8_t *pc) { return t2_call_at(ctx, sf, argv, argc, pc, false); }
static no_inline int t2_far_call_method(JSContext *ctx, JSStackFrame *sf, JSValue *argv, int argc, const uint8_t *pc) { return t2_call_at(ctx, sf, argv, argc, pc, true); }
static no_inline int t2_far_construct(JSContext *ctx, JSStackFrame *sf, JSValue *argv, int argc, const uint8_t *pc)
{
    JSValue v;
    sf->cur_pc = (uint8_t *)pc;
    v = t2_construct(ctx, argc, argv);
    argv[-2] = v;
    return JS_IsException(v);
}
static no_inline int t2_far_object(JSContext *ctx, JSStackFrame *sf, JSValue *to, const uint8_t *pc)
{
    sf->cur_pc = (uint8_t *)pc;
    JSValue v = JS_NewObject(ctx);
    if (unlikely(JS_IsException(v)))
        return 1;
    *to = v;
    return 0;
}
/// An object for a literal, with all the names that it will get and room for them. Until its last definition only the stack of the
/// function holds it, so no script can see that a name is there too early.
static no_inline int t2_far_literal(JSContext *ctx, JSValue *to, T2IC *ic)
{
    JSShape *shape = ic->way.shape;
    if (!shape || unlikely(shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT])))
        return t2_far_object(ctx, ctx->rt->current_stack_frame, to, ic->pc);
    JSValue v = JS_NewObjectFromShape(ctx, js_dup_shape(shape), JS_CLASS_OBJECT, NULL);
    if (unlikely(JS_IsException(v)))
        return t2_not_born(ctx, ic->pc);
    JSProperty *pr = JS_VALUE_GET_OBJ(v)->prop;
    for (int i = 0; i < shape->prop_count; i++)
        pr[i].u.value = JS_UNDEFINED;
    *to = v;
    return 0;
}
/// The object of a literal, which takes `values` over. The place keeps the shape that the names lead to.
static no_inline int t2_far_object_from(JSContext *ctx, const JSValue *values, JSValue *to, T2IC *ic)
{
    JSShape *shape = ic->way.shape;
    JSValue v;
    if (likely(shape != NULL) && likely(shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]))) {
        v = js_new_object_of_values(ctx, shape, values);
    } else {
        v = js_object_from(ctx, ic->pc, ic->way.offset, values);
        if (!shape && !JS_IsException(v)) {
            shape = JS_VALUE_GET_OBJ(v)->shape;
            if (shape->is_hashed && (uint32_t)shape->prop_count == ic->way.offset)
                ic->way.shape = js_dup_shape(shape);
        }
    }
    if (unlikely(JS_IsException(v)))
        return t2_not_born(ctx, ic->pc);
    *to = v;
    return 0;
}
static no_inline void t2_raise(JSContext *ctx, JSStackFrame *sf, JSValue v, const uint8_t *pc)
{
    sf->cur_pc = (uint8_t *)pc;
    js_throw_kept(ctx, v);
}
static no_inline const uint64_t *t2_return_from_finally(JSStackFrame *sf, JSValueConst position)
{
    return T2_TAG(position) == JS_TAG_INT ? t2_entry(sf->t2_code, T2_INT(position)) : NULL;
}

/// An instruction that has no operation of its own.
typedef int T2Helper(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc);

#define HELPER(name) static no_inline int t2h_##name(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc)
#define AFTER(operands) (sf->cur_pc = (uint8_t *)pc + 1 + (operands))
#define FAILED(v) unlikely(JS_IsException(v))

HELPER(special_object)
{
    JSValue v;
    AFTER(1);
    switch (pc[1]) {
    case OP_SPECIAL_OBJECT_ARGUMENTS: v = js_build_arguments(ctx, sf->t2_argc, sf->t2_argv); break;
    case OP_SPECIAL_OBJECT_THIS_FUNC: v = js_dup(sf->cur_func); break;
    case OP_SPECIAL_OBJECT_NEW_TARGET: v = js_dup(sf->t2_new_target); break;
    case OP_SPECIAL_OBJECT_HOME_OBJECT: {
        JSObject *home = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.home_object;
        v = home ? js_dup(JS_MKPTR(JS_TAG_OBJECT, home)) : JS_UNDEFINED;
        break;
    }
    case OP_SPECIAL_OBJECT_VAR_OBJECT: v = JS_NewObjectProto(ctx, JS_NULL); break;
    case OP_SPECIAL_OBJECT_IMPORT_META: v = js_import_meta(ctx); break;
    case OP_SPECIAL_OBJECT_HOLDS_SELF: js_watch_self_held(ctx, sf->t2_this); v = JS_UNDEFINED; break;
    default: v = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_OBJECT); break;
    }
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(rest)
{
    int first = min_int(get_u16(pc + 1), sf->t2_argc), n = sf->t2_argc - first;
    JSValue v = js_create_array(ctx, n, n ? &sf->t2_argv[first] : NULL);
    AFTER(2);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(push_this)
{
    JSValueConst this_obj = sf->t2_this;
    int tag = T2_TAG(this_obj);
    JSValue v;
    if (sf->is_strict_mode || tag == JS_TAG_OBJECT)
        v = js_dup(this_obj);
    else if (tag == JS_TAG_NULL || tag == JS_TAG_UNDEFINED)
        v = js_dup(ctx->global_obj);
    else
        v = JS_ToObject(ctx, this_obj);
    AFTER(0);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(closure)
{
    JSFunctionBytecode *b = js_code_of(sf);
    JSValue v = js_closure(ctx, js_dup(b->cpool[pc[0] == OP_fclosure8 ? pc[1] : get_u32(pc + 1)]), sf->closure_refs, sf);
    AFTER(pc[0] == OP_fclosure8 ? 1 : 4);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(array_from)
{
    int n = get_u16(pc + 1);
    JSValue v;
    AFTER(2);
    v = js_new_array_of_values(ctx, n, sp - n);
    if (FAILED(v)) {
        for (int i = 0; i < n; i++)
            sp[-1 - i] = JS_UNDEFINED;
        return 1;
    }
    sp[-n] = v;
    return 0;
}
HELPER(apply)
{
    JSValue v;
    sf->cur_pc = (uint8_t *)pc + 1;
    v = js_function_apply(ctx, sp[-3], 2, vc(&sp[-2]), get_u16(pc + 1));
    if (FAILED(v))
        return 1;
    JS_FreeValue(ctx, sp[-3]);
    JS_FreeValue(ctx, sp[-2]);
    JS_FreeValue(ctx, sp[-1]);
    sp[-3] = v;
    return 0;
}
HELPER(regexp)
{
    AFTER(0);
    sp[-2] = js_regexp_constructor_internal(ctx, JS_UNDEFINED, sp[-2], sp[-1]);
    sp[-1] = JS_UNDEFINED;
    return FAILED(sp[-2]);
}
HELPER(get_super)
{
    AFTER(0);
    JSValue v = JS_GetPrototype(ctx, sp[-1]);
    if (FAILED(v))
        return 1;
    set_value(ctx, &sp[-1], v);
    return 0;
}
HELPER(private_symbol)
{
    JSValue v = JS_NewSymbolFromAtom(ctx, get_u32(pc + 1), JS_ATOM_TYPE_PRIVATE);
    AFTER(4);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(set_name) { AFTER(4); return JS_DefineObjectName(ctx, sp[-1], get_u32(pc + 1), JS_PROP_CONFIGURABLE) < 0; }
HELPER(set_name_computed) { AFTER(0); return JS_DefineObjectNameComputed(ctx, sp[-1], sp[-2], JS_PROP_CONFIGURABLE) < 0; }
HELPER(set_proto)
{
    JSValue proto = sp[-1];
    AFTER(0);
    if ((JS_IsObject(proto) || JS_IsNull(proto)) && JS_SetPrototypeInternal(ctx, sp[-2], proto, true) < 0)
        return 1;
    JS_FreeValue(ctx, proto);
    return 0;
}
HELPER(set_home_object) { js_method_set_home_object(ctx, sp[-1], sp[-2]); return 0; }
HELPER(define_method)
{
    bool computed = pc[0] == OP_define_method_computed;
    JSAtom atom;
    int ret, op_flags = computed ? pc[1] : pc[5], flags = JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_THROW;
    JSValue getter = JS_UNDEFINED, setter = JS_UNDEFINED, value = JS_UNDEFINED, object = sp[-2 - computed];
    if (computed) {
        AFTER(0);
        atom = JS_ValueToAtom(ctx, sp[-2]);
        if (atom == JS_ATOM_NULL)
            return 1;
    } else {
        atom = get_u32(pc + 1);
        AFTER(5);
    }
    if (op_flags & OP_DEFINE_METHOD_ENUMERABLE)
        flags |= JS_PROP_ENUMERABLE;
    op_flags &= 3;
    if (op_flags == OP_DEFINE_METHOD_METHOD) {
        value = sp[-1];
        flags |= JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_WRITABLE;
    } else if (op_flags == OP_DEFINE_METHOD_GETTER) {
        getter = sp[-1];
        flags |= JS_PROP_HAS_GET;
    } else {
        setter = sp[-1];
        flags |= JS_PROP_HAS_SET;
    }
    ret = js_method_set_properties(ctx, sp[-1], atom, flags, object);
    if (ret >= 0)
        ret = JS_DefineProperty(ctx, object, atom, value, getter, setter, flags);
    JS_FreeValue(ctx, sp[-1]);
    sp[-1] = JS_UNDEFINED;
    if (computed) {
        JS_FreeAtom(ctx, atom);
        JS_FreeValue(ctx, sp[-2]);
        sp[-2] = JS_UNDEFINED;
    }
    return ret < 0;
}
HELPER(define_class)
{
    AFTER(5);
    return js_op_define_class(ctx, sp, get_u32(pc + 1), pc[5], sf->closure_refs, sf, pc[0] == OP_define_class_computed) < 0;
}
HELPER(define_array_el)
{
    if (likely(T2_TAG(sp[-3]) == JS_TAG_OBJECT && T2_TAG(sp[-2]) == JS_TAG_INT)) {
        JSObject *p = JS_VALUE_GET_OBJ(sp[-3]);
        int32_t raw = T2_INT(sp[-2]);
        if (likely(raw >= 0 && p->class_id == JS_CLASS_ARRAY && p->fast_array)) {
            uint32_t idx = (uint32_t)raw;
            if (idx == p->u.array.count && likely(p->extensible && idx < INT32_MAX)) {
                int ret = add_fast_array_element(ctx, p, sp[-1], JS_PROP_C_W_E | JS_PROP_THROW);
                AFTER(0);
                sp[-1] = JS_UNDEFINED;
                return ret < 0;
            }
            if (idx < p->u.array.count) {
                set_value(ctx, &p->u.array.u.values[idx], sp[-1]);
                AFTER(0);
                sp[-1] = JS_UNDEFINED;
                return 0;
            }
        }
    }
    int ret = 2;
    AFTER(0);
    if (T2_TAG(sp[-3]) == JS_TAG_OBJECT && t2_can_be_name(sp[-2]))
        ret = t2_write_by_key(ctx, sp[-3], sp[-2], T2_DEFINE, sp[-1]);
    if (ret == 2)
        ret = JS_DefinePropertyValueValue(ctx, sp[-3], js_dup(sp[-2]), sp[-1], JS_PROP_C_W_E | JS_PROP_THROW);
    sp[-1] = JS_UNDEFINED;
    return ret < 0;
}
HELPER(append)
{
    AFTER(0);
    if (js_append_enumerate(ctx, sp))
        return 1;
    JS_FreeValue(ctx, sp[-1]);
    return 0;
}
/// Whether a loop over `list` gives its elements and asks nobody, as js_append_enumerate asks it.
static bool t2_is_plain_list(JSContext *ctx, JSValueConst list)
{
    JSObject *p = JS_VALUE_GET_OBJ(list);
    return T2_TAG(list) == JS_TAG_OBJECT && ctx->std_array_iterator && p->class_id == JS_CLASS_ARRAY && p->fast_array
        && p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY])
        && T2_TAG(p->prop[0].u.value) == JS_TAG_INT && (uint32_t)T2_INT(p->prop[0].u.value) == p->u.array.count
        && (p->shape == ctx->array_shape || !find_own_property1(p, JS_ATOM_Symbol_iterator));
}

/// Stands for `append drop perm3 apply` behind `object.push(...list)`. On the stack are the object, the function, the place of an array that
/// was never made, its length 0 and the list. With the push of the engine, an array that takes values and a plain list the elements go
/// straight to the array: no script can run in between that would miss the other one. The list may be the array itself, so its elements are
/// looked up after the array has grown.
HELPER(push_spread)
{
    JSValue object = sp[-5], func = sp[-4], list = sp[-1], ret;
    JSObject *f = JS_VALUE_GET_OBJ(func);

    AFTER(0);
    if (likely(T2_TAG(func) == JS_TAG_OBJECT && f->class_id == JS_CLASS_C_FUNCTION && f->u.cfunc.c_function.generic == (JSCFunction *)js_array_push)
        && likely(!f->u.cfunc.magic && t2_takes_values(f->u.cfunc.realm, object) && t2_is_plain_list(ctx, list))) {
        JSObject *to = JS_VALUE_GET_OBJ(object), *from = JS_VALUE_GET_OBJ(list);
        uint32_t count = from->u.array.count, length = to->u.array.count;
        if (likely(count <= JS_MAX_CALL_ARGUMENTS && count <= INT32_MAX - length)) {
            T2_TAKES(SPREAD);
            if (length + count > to->u.array.u1.size && expand_fast_array(ctx, to, length + count))
                return 1;
            #pragma clang loop unroll(disable) vectorize(disable)
            for (uint32_t i = 0; i < count; i++)
                to->u.array.u.values[length + i] = js_dup(from->u.array.u.values[i]);
            to->u.array.count = length + count;
            ret = to->prop[0].u.value = js_int32(length + count);
            JS_FreeValue(ctx, list);
            JS_FreeValue(ctx, func);
            JS_FreeValue(ctx, object);
            sp[-5] = ret;
            return 0;
        }
    }
    ret = JS_NewArray(ctx);
    if (FAILED(ret))
        return 1;
    sp[-3] = ret;
    if (js_append_enumerate(ctx, sp))
        return 1;
    JS_FreeValue(ctx, list);
    sp[-1] = JS_UNDEFINED;
    AFTER(3);
    ret = js_function_apply(ctx, func, 2, vc((JSValue[]){ object, sp[-3] }), 0);
    if (FAILED(ret))
        return 1;
    JS_FreeValue(ctx, sp[-3]);
    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, object);
    sp[-5] = ret;
    return 0;
}
HELPER(copy_data_properties)
{
    int mask = pc[1];
    AFTER(1);
    return JS_CopyDataProperties(ctx, sp[-1 - (mask & 3)], sp[-1 - ((mask >> 2) & 7)], sp[-1 - ((mask >> 5) & 7)], 0) != 0;
}
HELPER(for_in_start) { AFTER(0); return js_for_in_start(ctx, sp) != 0; }
HELPER(for_in_next) { AFTER(0); return js_for_in_next(ctx, sp) != 0; }
HELPER(for_of_start)
{
    AFTER(0);
    if (pc[0] == OP_for_await_of_start ? js_for_of_start(ctx, sp, true) : js_for_of_start_lazy(ctx, sp))
        return 1;
    sp[1] = JS_NewCatchOffset(ctx, 0);
    return 0;
}
HELPER(iterator_get_value_done) { AFTER(0); return js_iterator_get_value_done(ctx, sp) != 0; }
HELPER(iterator_close)
{
    JSValue object = sp[-3];
    JSValue next = sp[-2];
    AFTER(0);
    sp[-1] = sp[-2] = JS_UNDEFINED;
    if (T2_TAG(next) == JS_TAG_UNINITIALIZED) {
        if (likely(ctx->std_array_iterator)) {
            JS_FreeValue(ctx, object);
            sp[-3] = JS_UNDEFINED;
            return 0;
        }
        JSValue rec[2] = { object, next };
        if (js_for_of_materialize(ctx, rec)) {
            sp[-3] = rec[0];
            JS_FreeValue(ctx, rec[1]);
            return 1;
        }
        JS_FreeValue(ctx, rec[1]);
        object = rec[0];
        sp[-3] = object;
    } else {
        JS_FreeValue(ctx, next);
    }
    if (!JS_IsUndefined(object)) {
        if (JS_IteratorClose(ctx, object, false))
            return 1;
        JS_FreeValue(ctx, object);
        sp[-3] = JS_UNDEFINED;
    }
    return 0;
}
HELPER(iterator_next)
{
    JSValue v;
    AFTER(0);
    if (unlikely(T2_TAG(sp[-3]) == JS_TAG_UNINITIALIZED) && js_for_of_materialize(ctx, sp - 4))
        return 1;
    v = JS_Call(ctx, sp[-3], sp[-4], 1, vc(sp - 1));
    if (FAILED(v))
        return 1;
    set_value(ctx, &sp[-1], v);
    return 0;
}
HELPER(iterator_call)
{
    JSValue method, v;
    int flags = pc[1];
    AFTER(1);
    if (unlikely(T2_TAG(sp[-3]) == JS_TAG_UNINITIALIZED) && js_for_of_materialize(ctx, sp - 4))
        return 1;
    method = JS_GetProperty(ctx, sp[-4], (flags & 1) ? JS_ATOM_throw : JS_ATOM_return);
    if (FAILED(method))
        return 1;
    if (JS_IsUndefined(method) || JS_IsNull(method)) {
        sp[0] = JS_TRUE;
        return 0;
    }
    v = JS_CallFree(ctx, method, sp[-4], (flags & 2) ? 0 : 1, (flags & 2) ? NULL : vc(sp - 1));
    if (FAILED(v))
        return 1;
    set_value(ctx, &sp[-1], v);
    sp[0] = JS_FALSE;
    return 0;
}
HELPER(check_object)
{
    AFTER(0);
    if (JS_IsObject(sp[-1]))
        return 0;
    JS_ThrowTypeErrorNotAnObject(ctx);
    return 1;
}
HELPER(to_object)
{
    JSValue v;
    AFTER(0);
    if (JS_IsObject(sp[-1]))
        return 0;
    v = JS_ToObject(ctx, sp[-1]);
    if (FAILED(v))
        return 1;
    set_value(ctx, &sp[-1], v);
    return 0;
}
HELPER(to_propkey)
{
    int tag = T2_TAG(sp[-1]);
    JSValue v;
    AFTER(0);
    if (pc[0] == OP_to_propkey2 && (JS_IsUndefined(sp[-2]) || JS_IsNull(sp[-2]))) {
        js_throw_no_member(ctx, sp[-2], sp[-1]);
        return 1;
    }
    if (tag == JS_TAG_INT || tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE || tag == JS_TAG_SYMBOL)
        return 0;
    v = JS_ToPropertyKey(ctx, sp[-1]);
    if (FAILED(v))
        return 1;
    set_value(ctx, &sp[-1], v);
    return 0;
}
HELPER(get_super_value)
{
    JSAtom atom;
    JSValue v;
    AFTER(0);
    if (JS_IsNull(sp[-2])) {
        js_throw_not_an_object(ctx, sp[-2], JS_ATOM_NULL);
        return 1;
    }
    atom = t2_name_of_key(ctx, sp[-1]);
    if (T2_TAG(sp[-2]) == JS_TAG_OBJECT && atom != JS_ATOM_NULL) {
        v = t2_get_with_receiver(ctx, sp[-2], sp[-3], atom, JS_VALUE_GET_PTR(sp[-1]), NULL);
    } else {
        atom = JS_ValueToAtom(ctx, sp[-1]);
        if (atom == JS_ATOM_NULL)
            return 1;
        v = JS_GetPropertyInternal(ctx, sp[-2], atom, sp[-3], false);
        JS_FreeAtom(ctx, atom);
    }
    if (FAILED(v))
        return 1;
    JS_FreeValue(ctx, sp[-1]);
    JS_FreeValue(ctx, sp[-2]);
    set_value(ctx, &sp[-3], v);
    return 0;
}
HELPER(delete) { AFTER(0); return js_operator_delete(ctx, sp) != 0; }
HELPER(instanceof) { AFTER(0); return js_operator_instanceof(ctx, sp) != 0; }
HELPER(typeof)
{
    JSAtom atom = js_operator_typeof(ctx, sp[-1]);
    set_value(ctx, &sp[-1], JS_AtomToString(ctx, atom));
    return 0;
}
HELPER(unary)
{
    JSValue v = sp[-1];
    int tag = T2_TAG(v);
    AFTER(0);
    switch (pc[0]) {
    case OP_plus:
        if (tag == JS_TAG_INT || tag == JS_TAG_FLOAT64)
            return 0;
        break;
    case OP_neg:
        if (tag == JS_TAG_INT && T2_INT(v) != 0 && T2_INT(v) != INT32_MIN) { sp[-1] = js_int32(-T2_INT(v)); return 0; }
        if (tag == JS_TAG_INT) { sp[-1] = js_float64(-(double)T2_INT(v)); return 0; }
        if (tag == JS_TAG_FLOAT64) { sp[-1] = js_float64(-JS_VALUE_GET_FLOAT64(v)); return 0; }
        break;
    case OP_not:
        if (tag == JS_TAG_INT) { sp[-1] = js_int32(~T2_INT(v)); return 0; }
        return js_not_slow(ctx, sp) != 0;
    case OP_inc:
        if (tag == JS_TAG_INT && T2_INT(v) != INT32_MAX) { sp[-1] = js_int32(T2_INT(v) + 1); return 0; }
        break;
    case OP_dec:
        if (tag == JS_TAG_INT && T2_INT(v) != INT32_MIN) { sp[-1] = js_int32(T2_INT(v) - 1); return 0; }
        break;
    }
    return js_unary_arith_slow(ctx, sp, pc[0]) != 0;
}
HELPER(post)
{
    int step = pc[0] == OP_post_inc ? 1 : -1, r;
    AFTER(0);
    if (T2_TAG(sp[-1]) == JS_TAG_INT && !__builtin_add_overflow(T2_INT(sp[-1]), step, &r)) {
        sp[0] = js_int32(r);
        return 0;
    }
    return js_post_inc_slow(ctx, sp, pc[0]) != 0;
}
HELPER(put_var)
{
    JSValue v = sp[-1];
    AFTER(4);
    sp[-1] = JS_UNDEFINED;
    return JS_SetGlobalVar(ctx, get_u32(pc + 1), v, pc[0] - OP_put_var) < 0;
}
HELPER(shuffle)
{
    JSValue t, u;
    switch (pc[0]) {
    case OP_nip: JS_FreeValue(ctx, sp[-2]); sp[-2] = sp[-1]; break;
    case OP_nip1: JS_FreeValue(ctx, sp[-3]); sp[-3] = sp[-2]; sp[-2] = sp[-1]; break;
    case OP_dup1: sp[0] = sp[-1]; sp[-1] = js_dup(sp[-2]); break;
    case OP_dup2: sp[0] = js_dup(sp[-2]); sp[1] = js_dup(sp[-1]); break;
    case OP_dup3: sp[0] = js_dup(sp[-3]); sp[1] = js_dup(sp[-2]); sp[2] = js_dup(sp[-1]); break;
    case OP_insert2: sp[0] = sp[-1]; sp[-1] = sp[-2]; sp[-2] = js_dup(sp[0]); break;
    case OP_insert3: sp[0] = sp[-1]; sp[-1] = sp[-2]; sp[-2] = sp[-3]; sp[-3] = js_dup(sp[0]); break;
    case OP_insert4: sp[0] = sp[-1]; sp[-1] = sp[-2]; sp[-2] = sp[-3]; sp[-3] = sp[-4]; sp[-4] = js_dup(sp[0]); break;
    case OP_perm3: t = sp[-2]; sp[-2] = sp[-3]; sp[-3] = t; break;
    case OP_perm4: t = sp[-2]; sp[-2] = sp[-3]; sp[-3] = sp[-4]; sp[-4] = t; break;
    case OP_perm5: t = sp[-2]; sp[-2] = sp[-3]; sp[-3] = sp[-4]; sp[-4] = sp[-5]; sp[-5] = t; break;
    case OP_rot3l: t = sp[-3]; sp[-3] = sp[-2]; sp[-2] = sp[-1]; sp[-1] = t; break;
    case OP_rot3r: t = sp[-1]; sp[-1] = sp[-2]; sp[-2] = sp[-3]; sp[-3] = t; break;
    case OP_rot4l: t = sp[-4]; sp[-4] = sp[-3]; sp[-3] = sp[-2]; sp[-2] = sp[-1]; sp[-1] = t; break;
    case OP_rot5l: t = sp[-5]; sp[-5] = sp[-4]; sp[-4] = sp[-3]; sp[-3] = sp[-2]; sp[-2] = sp[-1]; sp[-1] = t; break;
    case OP_swap: t = sp[-2]; sp[-2] = sp[-1]; sp[-1] = t; break;
    case OP_swap2: t = sp[-4]; u = sp[-3]; sp[-4] = sp[-2]; sp[-3] = sp[-1]; sp[-2] = t; sp[-1] = u; break;
    }
    return 0;
}
HELPER(close_loc) { close_lexical_var(ctx, js_code_of(sf), sf, get_u16(pc + 1)); return 0; }
HELPER(check_ctor)
{
    AFTER(0);
    if (!JS_IsUndefined(sf->t2_new_target))
        return 0;
    char name[64];
    js_copy_function_name(ctx, sf->cur_func, name, sizeof(name));
    JS_ThrowTypeError(ctx, "Cannot call a class constructor%s%s without |new|", *name ? " " : "", name);
    return 1;
}
HELPER(init_ctor)
{
    JSValue super, v;
    AFTER(0);
    if (JS_IsUndefined(sf->t2_new_target))
        return t2h_check_ctor(ctx, sf, sp, pc);
    super = JS_GetPrototype(ctx, sf->cur_func);
    if (FAILED(super))
        return 1;
    v = JS_CallConstructor2(ctx, super, sf->t2_new_target, sf->t2_argc, sf->t2_argv);
    JS_FreeValue(ctx, super);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(keep_thrown)
{
    sp[-1] = js_keep_thrown(ctx, sp[-1]);
    set_value(ctx, &ctx->rt->exception_async_context, JS_UNDEFINED);
    return 0;
}
HELPER(ref_init)
{
    JSValue *at = sf->closure_refs[get_u16(pc + 1)]->pvalue;
    AFTER(2);
    if (!JS_IsUninitialized(*at)) {
        JS_ThrowReferenceErrorUninitialized2(ctx, js_code_of(sf), get_u16(pc + 1), true);
        return 1;
    }
    set_value(ctx, at, sp[-1]);
    return 0;
}
HELPER(loc_init)
{
    JSValue *at = &sf->var_buf[get_u16(pc + 1)];
    AFTER(2);
    if (!JS_IsUninitialized(*at)) {
        JS_ThrowReferenceError(ctx, "'super()' can't be called more than once in a constructor.");
        return 1;
    }
    set_value(ctx, at, sp[-1]);
    return 0;
}

/// `key in object`, and `#key in object`, whose instruction is the one before `pc`. Returns -1 after an exception.
static no_inline int t2_in(JSContext *ctx, JSStackFrame *sf, const JSValue *key, const JSValue *object, uint32_t x, const uint8_t *pc)
{
    JSValue left = *key, right = *object;
    const bool is_private = pc[-1] == OP_private_in;
    JSAtom atom = !is_private ? t2_name_of_key(ctx, left) : T2_TAG(left) == JS_TAG_SYMBOL ? js_symbol_to_atom(ctx, left) : JS_ATOM_NULL;
    T2Way way;
    if (is_private)
        T2_TAKES(PRIVATE);
    const JSValue *found = T2_TAG(right) != JS_TAG_OBJECT || atom == JS_ATOM_NULL ? NULL : t2_find_shared(ctx, JS_VALUE_GET_OBJ(right), atom, JS_VALUE_GET_PTR(left), &way, true);
    if (found) {
        if (x & T2_X_OWNS_A)
            JS_FreeValue(ctx, left);
        if (x & T2_X_OWNS_B)
            JS_FreeValue(ctx, right);
        return way.holder != &t2_nothing;
    }
    JSValue pair[2];
    sf->cur_pc = (uint8_t *)pc;
    pair[is_private] = (x & T2_X_OWNS_A) ? left : js_dup(left);
    pair[!is_private] = (x & T2_X_OWNS_B) ? right : js_dup(right);
    if (is_private ? js_operator_private_in(ctx, pair + 2) : js_operator_in(ctx, pair + 2)) {
        JS_FreeValue(ctx, pair[0]);
        JS_FreeValue(ctx, pair[1]);
        return -1;
    }
    return T2_INT(pair[0]);
}

HELPER(atom_value)
{
    JSValue v = JS_AtomToValue(ctx, get_u32(pc + 1));
    AFTER(4);
    sp[0] = FAILED(v) ? JS_UNDEFINED : v;
    return FAILED(v);
}
HELPER(check_ctor_return)
{
    AFTER(0);
    if (JS_IsObject(sp[-1])) {
        sp[0] = JS_FALSE;
        return 0;
    }
    if (!JS_IsUndefined(sp[-1])) {
        char name[64];
        js_copy_function_name(sf->t2_caller, sf->cur_func, name, sizeof(name));
        JS_ThrowTypeError(sf->t2_caller, "Cannot return a non-object type in the constructor of a derived class%s%s.", *name ? " " : "", name);
        return 1;
    }
    sp[0] = JS_TRUE;
    return 0;
}

/// Where the `prototype` of a class lies, if its shape leads to the built-in test of `Function.prototype`, which no script can replace.
/// The table keeps it under a key of its own, with the class in the upper half of `offset`: a bound function can have the shape of a class, but
/// its `prototype` says nothing. NULL if only the general way can tell.
static const JSValue *t2_prototype_of(JSContext *ctx, JSObject *type, T2IC *ic)
{
    const T2Known *known = t2_look(ctx->rt, type->shape, T2_CLASS_KEY);
    JSObject *holder;
    JSProperty *pr;
    uint32_t offset;
    bool is_absent;

    if (known && known->offset >> 16 == type->class_id) {
        offset = known->offset;
        if (t2_wants_way(ic))
            t2_place_way(ctx->rt, ic, type->shape, known->holder, NULL, offset);
        return (JSValue *)((char *)type->prop + (offset & 0xffff));
    }
    if (type->is_exotic || type->class_id == JS_CLASS_BOUND_FUNCTION || !JS_IsFunction(ctx, JS_MKPTR(JS_TAG_OBJECT, type)))
        return NULL;
    const JSValue *test = t2_find(type, JS_ATOM_Symbol_hasInstance, &holder, &offset, &is_absent);
    JSShapeProperty *prs = find_own_property(&pr, type, JS_ATOM_prototype);
    if (!test || holder != JS_VALUE_GET_OBJ(ctx->function_proto) || T2_TAG(*test) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(*test)->class_id != JS_CLASS_C_FUNCTION
        || JS_VALUE_GET_OBJ(*test)->u.cfunc.c_function.generic != js_function_hasInstance || !prs || prs->flags & JS_PROP_TMASK)
        return NULL;
    offset = (char *)pr - (char *)type->prop;
    if (offset <= 0xffff) {
        offset |= (uint32_t)type->class_id << 16;
        if (t2_wants_way(ic))
            t2_place_way(ctx->rt, ic, type->shape, holder, NULL, offset);
        else
            t2_learn(ctx->rt, type->shape, T2_CLASS_KEY, holder, offset, JS_ATOM_NULL);
    }
    return &pr->u.value;
}

/// `value instanceof type`.
static no_inline int t2_instanceof(JSContext *ctx, JSStackFrame *sf, const JSValue *value, const JSValue *type_val, uint32_t x, T2IC *ic)
{
    JSValue left = *value, right = *type_val;
    if (T2_TAG(right) == JS_TAG_OBJECT) {
        const JSValue *place = t2_prototype_of(ctx, JS_VALUE_GET_OBJ(right), ic);
        JSValue wanted = place ? *place : JS_UNDEFINED;
        if (T2_TAG(wanted) == JS_TAG_OBJECT) {
            bool result = false;
            if (T2_TAG(left) == JS_TAG_OBJECT) {
                JSObject *p = JS_VALUE_GET_OBJ(left);
                for (;;) {
                    JSObject *next = p->shape->proto;
                    if (!next) {
                        if (p->class_id == JS_CLASS_PROXY)
                            goto general;
                        break;
                    }
                    p = next;
                    if (p == JS_VALUE_GET_OBJ(wanted)) {
                        result = true;
                        break;
                    }
                }
            }
            if (x & T2_X_OWNS_A)
                JS_FreeValue(ctx, left);
            if (x & T2_X_OWNS_B)
                JS_FreeValue(ctx, right);
            return result;
        }
    }
general:;
    JSValue pair[2];
    sf->cur_pc = (uint8_t *)ic->pc;
    pair[0] = (x & T2_X_OWNS_A) ? left : js_dup(left);
    pair[1] = (x & T2_X_OWNS_B) ? right : js_dup(right);
    if (js_operator_instanceof(ctx, pair + 2)) {
        JS_FreeValue(ctx, pair[0]);
        JS_FreeValue(ctx, pair[1]);
        return -1;
    }
    return T2_INT(pair[0]);
}

#ifndef NDEBUG
/// A debug build comes here when a part has ended.
HELPER(left)
{
    sf->cur_pc = (uint8_t *)js_nowhere;
    return 0;
}
/// Before a debug build stores a value over an empty variable without freeing what is there, it comes here.
HELPER(is_empty)
{
    if (JS_VALUE_HAS_REF_COUNT(*sp)) {
        fprintf(stderr, "JIT: a variable that should be empty holds something\n");
        abort();
    }
    return 0;
}
/// Before a debug build lets go of what a `return` leaves behind, it comes here. `pc` is T2_NO_MARK for a place above the mark of the handler, and
/// for the mark itself T2_MARK_OF of what it holds: so no handler in between is passed over.
HELPER(is_mark)
{
    bool is_mark = T2_TAG(*sp) == JS_TAG_CATCH_OFFSET;
    if ((uintptr_t)pc == T2_NO_MARK ? is_mark : !is_mark || (uintptr_t)pc != T2_MARK_OF(JS_VALUE_GET_INT(*sp))) {
        fprintf(stderr, "JIT: a return leaves another handler than it should\n");
        abort();
    }
    return 0;
}
/// Every use of a lent value comes here first in a debug build: the variable must still hold it.
HELPER(is_still_lent)
{
    if (memcmp(sf->closure_refs[(uintptr_t)pc - 1]->pvalue, sp, sizeof(JSValue))) {
        fprintf(stderr, "JIT: the value of a captured variable is used after the variable has changed\n");
        abort();
    }
    return 0;
}
#endif

enum {
    T2H_special_object, T2H_rest, T2H_push_this, T2H_closure, T2H_array_from, T2H_apply, T2H_regexp, T2H_get_super, T2H_private_symbol, T2H_set_name,
    T2H_set_name_computed, T2H_set_proto, T2H_set_home_object, T2H_define_method, T2H_define_class, T2H_define_array_el, T2H_append,
    T2H_copy_data_properties, T2H_for_in_start, T2H_for_in_next, T2H_for_of_start, T2H_iterator_get_value_done, T2H_iterator_close, T2H_iterator_next,
    T2H_iterator_call, T2H_check_object, T2H_to_object, T2H_to_propkey, T2H_get_super_value,
    T2H_delete, T2H_instanceof, T2H_typeof, T2H_unary, T2H_post, T2H_put_var,
    T2H_shuffle, T2H_close_loc, T2H_check_ctor, T2H_init_ctor, T2H_keep_thrown, T2H_ref_init, T2H_loc_init, T2H_atom_value, T2H_check_ctor_return, T2H_push_spread,
#ifndef NDEBUG
    T2H_is_still_lent, T2H_is_empty, T2H_is_mark, T2H_left,
#endif
    T2H_COUNT
};

static T2Helper *const t2_helpers[] = {
    t2h_special_object, t2h_rest, t2h_push_this, t2h_closure, t2h_array_from, t2h_apply, t2h_regexp, t2h_get_super, t2h_private_symbol, t2h_set_name,
    t2h_set_name_computed, t2h_set_proto, t2h_set_home_object, t2h_define_method, t2h_define_class, t2h_define_array_el, t2h_append,
    t2h_copy_data_properties, t2h_for_in_start, t2h_for_in_next, t2h_for_of_start, t2h_iterator_get_value_done, t2h_iterator_close, t2h_iterator_next,
    t2h_iterator_call, t2h_check_object, t2h_to_object, t2h_to_propkey, t2h_get_super_value,
    t2h_delete, t2h_instanceof, t2h_typeof, t2h_unary, t2h_post, t2h_put_var,
    t2h_shuffle, t2h_close_loc, t2h_check_ctor, t2h_init_ctor, t2h_keep_thrown, t2h_ref_init, t2h_loc_init, t2h_atom_value, t2h_check_ctor_return, t2h_push_spread,
#ifndef NDEBUG
    t2h_is_still_lent, t2h_is_empty, t2h_is_mark, t2h_left,
#endif
};
