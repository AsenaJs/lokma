/// Plans of rehearsed calls. A function that runs often is run once by an evaluator (evaluate.h), on its real arguments, which changes nothing and writes
/// down what the function has looked at. What is left is a plan: a list of lines, each of which asks for something or reads something, and at the
/// end what the function gives back. The next call goes through the plan. If a line has another answer than in the rehearsal, nothing has happened and the
/// function runs as always.
///
/// What the function makes and gives away is born behind the last question, new in each call. The plan has only its layout and where its values come from, never the
/// thing itself. What the function makes and nobody gets is not made at all.
///
/// This file knows what a line means. The rehearsal (door.h) and the replay run the same code for it, so nothing can be asked in one way and
/// answered in another. A line has no room for an address: it names a place in the list of what the plan holds, and so nothing can be compared that could
/// have died meanwhile.
///
/// A plan lies in one block that belongs to the bytecode of its function, and it is shown to the collector as a part of that. It holds what it compares,
/// so a collection of everything lets go of each plan that has answered nothing since the one before.
#ifndef PLANS_LINE_H
#define PLANS_LINE_H
#include "words.h"

/// `a` and `b` are slots, unless a line says something else. The first slots are the function, `this` and the arguments.
typedef enum PLineOp {
    /// Questions. The answer has to be `k`.
    /// Which kind of value, a PKind.
    P_KIND,
    /// Whether it counts as true.
    P_TRUTH,
    /// Whether it is an object like passport `b`: layout, class and flags.
    P_PASS,
    /// Whether the list, which has its passport, has `b` elements and no other length.
    P_COUNT,
    /// Whether it is the held value `b`.
    P_SAME,
    /// Whether it is the text in the held value `b`.
    P_TEXT,
    /// Whether it is a function of a script with the held bytecode `b`.
    P_CODE,
    /// Whether the getter of property `b` is the held function `to`, or none if that is P_NOTHING.
    P_GETTER,
    /// Whether lists are walked in the usual way.
    P_WALKS,
    /// Whether the set, which has its passport, has `b` members.
    P_MEMBERS,
    /// Whether no list is being joined, because one that is met again inside of that gives an empty text.
    P_ALONE,
    /// What the comparison `to`, a PCompare or an opcode, says to `a` and `b`.
    P_COMPARE,
    /// Whether regular expressions match in the way that the engine knows.
    P_FINDS,
    /// From here on a line fills slot `to`, and goes on as long as there is a value.
    P_FILLS,
    /// The held value `b`.
    P_LET = P_FILLS,
    /// The value of property `b`.
    P_LOAD,
    /// The value of the captured variable that is property `b`.
    P_BOUND,
    /// Element `b` of a list.
    P_ITEM,
    /// The captured variable `b` of a function.
    P_CELL,
    /// Member `b` of a set, in the order in which they came.
    P_MEMBER,
    /// The operation `k` on `a` and `b`. The slot owns what comes out.
    P_COMPUTE,
    /// From here on nothing is asked any more. A birth fills slot `to`, which owns it, and takes its values from the sources of the plan, beginning with number `b`. With 1 in `k` it is
    /// frozen, by the function of the engine itself.
    P_BEAR,
    /// A plain object like passport `a`.
    P_BEAR_OBJECT = P_BEAR,
    /// A list of `a` elements.
    P_BEAR_LIST,
    /// Slot `a` owns something that nobody has taken.
    P_DROP,
    /// The end: the function gives back the source `a`.
    P_GIVE,
    /// The end of lines that only ask or read.
    P_END,
} PLineOp;
typedef struct PLine {
    uint8_t op, k;
    uint16_t a, b, to;
} PLine;
_Static_assert(sizeof(PLine) == 8, "a line has no room for an address");

/// Where a value comes from that leaves the plan: a slot, or something held. Of all places that want what a slot owns the last one takes it and the others get it counted.
enum { P_FROM_HELD = 0x8000, P_TAKES = 0x4000, P_WHERE = 0x3fff };

/// What the lines name beside the slots. `word` are the class and the flags of an object as they lie in it.
typedef struct PPassport {
    JSShape *shape;
    uint32_t word;
} PPassport;
typedef struct PHeld {
    const JSValue *values;
    const PPassport *passports;
} PHeld;

typedef struct PPlan {
    struct PPlan *next;
    const JSValue *held;
    const PPassport *passports;
    const PLine *lines, *settled;
    const uint16_t *sources;
    /// What it needs if no other plan holds the same: the block, and the texts, the code and the layouts that nobody else may hold any more.
    size_t bytes;
    /// `most_values`: how many values the largest birth has.
    uint16_t line_count, settled_count, slot_count, held_count, passport_count, source_count, most_values, argc;
    /// So many of the next answers are compared with what the function says.
    uint8_t on_probation;
    /// How often the surroundings have sent it back there.
    uint8_t sent_back;
    /// The slots of some lines own what is in them.
    bool owns, bears;
    bool is_playing;
    /// The surroundings have changed since it last gave an answer. Whoever takes the next one has to doubt it.
    bool has_moved;
    /// JSRuntime.surroundings when it was made or last put on probation.
    uint64_t surroundings;
    uint32_t hits;
    /// The answer that is compared again.
    uint32_t again;
    /// Answers since the last collection of everything.
    uint32_t used;
    /// In ticks, see p_ticks(): the least that the plan and the function have taken for a call that both have answered, and what an answer of the plan saves. That is 0 until it is known.
    int32_t least_with, least_without, wins;
    /// The line that had another answer the last time.
    uint16_t failed_at;
} PPlan;

/// What a function has: its plans, or that it gets none. All that is won or lost is in ticks.
typedef struct JSPlans {
    struct list_head link;
    JSFunctionBytecode *b;
    PPlan *first;
    uint8_t count;
    /// Rehearsals in a row that gave no plan, and those since the last plan that has won something.
    uint8_t refused, fruitless;
    /// How often the function was timed before its first rehearsal.
    uint8_t looks;
    /// Its calls do not come here any more. `waits`: until somebody can pay its first rehearsal.
    bool is_given_up, waits;
    /// Its machine code is what it will stay. A call of it is being timed, and those inside of that run as if there were no plans.
    bool is_settled, is_timed;
    /// The least that a call has taken without plans. What an answer has saved in the last plan that saves something. What the last rehearsal has cost.
    int32_t looked, wins, price;
    /// What its plans have won, less what questions without an answer and rehearsals have cost. What the calls without an answer would have won since the last rehearsal.
    int64_t account, missed;
} JSPlans;

/// A text, a layout or the code of a function that at least one plan holds, and what it takes in memory together with this. Many plans hold the same ones, and each counts once.
typedef struct PShared {
    struct PShared *next;
    const void *what;
    size_t bytes;
    uint32_t holders;
} PShared;

/// What a runtime has.
typedef struct JSPlanRoom {
    struct list_head all;
    PShared *shared[256];
    /// What counts for the limit: the blocks of all plans, and what they hold.
    size_t bytes;
    uint32_t collections;
    /// The host has said stop inside of a plan or of a rehearsal. The exception is still there, and the call that has asked for an answer ends with it.
    bool is_stopped;
    /// Meanwhile no function asks for a plan. For the first comparison of a plan, and for a rehearsal.
    bool is_shut;
    /// The function that runs itself the next time that it is called.
    const JSFunctionBytecode *runs_itself;
    /// Where functions are run on paper. It is large, so it stays from one rehearsal to the next, until a collection of everything. NULL during a rehearsal, which has
    /// taken it. The collector does not count it: in a small heap it would be what a collection is due for, and each rehearsal would bring one that lets go of all young plans.
    struct PDesk *desk;
    /// What rehearsals of functions that have won nothing yet may cost, in ticks, and the functions that wait until there is something in it.
    int64_t purse;
    struct list_head waiting;
    /// Not 0: what the clock is made of, see p_ticks().
    uint64_t seed;
} JSPlanRoom;

enum { P_NOTHING = 0xffff, P_MOST_PLANS = 16, P_MOST_BYTES = 1 << 20, P_SHARE = 32, P_MOST_COMPARED_NAMES = 64, P_EACH = 4096 };

static inline __attribute__((always_inline)) PKind p_kind(JSValueConst v)
{
    static const uint8_t kinds[] = {
#define P_AT(tag) [(tag) - JS_TAG_FIRST]
        P_AT(JS_TAG_OBJECT) = P_OBJECT, P_AT(JS_TAG_STRING) = P_STRING, P_AT(JS_TAG_STRING_ROPE) = P_STRING, P_AT(JS_TAG_INT) = P_NUMBER, P_AT(JS_TAG_FLOAT64) = P_NUMBER,
        P_AT(JS_TAG_BOOL) = P_BOOL, P_AT(JS_TAG_UNDEFINED) = P_UNDEFINED, P_AT(JS_TAG_NULL) = P_NULL, P_AT(JS_TAG_SYMBOL) = P_SYMBOL,
#undef P_AT
    };
    uint32_t at = JS_VALUE_GET_NORM_TAG(v) - JS_TAG_FIRST;

    if (at == JS_TAG_OBJECT - JS_TAG_FIRST && unlikely(JS_VALUE_GET_OBJ(v)->is_HTMLDDA))
        return P_ODD;
    return at < countof(kinds) ? kinds[at] : P_ODD;
}

/// Whether two values are the same one. A small number and the same number as a double are not, and nothing goes wrong by that.
static inline bool p_is_same(JSValueConst a, JSValueConst b)
{
    int tag = JS_VALUE_GET_TAG(a);

    if (tag != JS_VALUE_GET_TAG(b))
        return false;
    if (tag == JS_TAG_UNDEFINED || tag == JS_TAG_NULL)
        return true;
    return tag == JS_TAG_INT || tag == JS_TAG_BOOL ? JS_VALUE_GET_INT(a) == JS_VALUE_GET_INT(b) : a.u.ptr == b.u.ptr;
}

/// Class and flags of an object as they lie in it, side by side, as far as something that is asked of it depends on them.
_Static_assert(offsetof(JSObject, shape) - offsetof(JSObject, class_id) >= 2 && offsetof(JSObject, class_id) == sizeof(JSGCObjectHeader) + 2, "the class lies behind the flags");
static inline __attribute__((always_inline)) uint32_t p_word(const JSObject *p)
{
    static const union {
        JSObject object;
        uint32_t words[sizeof(JSObject) / 4];
    } asked = { .object = { .is_exotic = 1, .fast_array = 1, .is_constructor = 1, .is_HTMLDDA = 1, .extensible = 1, .class_id = 0xffff } };
    uint32_t word;

    memcpy(&word, (const char *)p + sizeof(JSGCObjectHeader), sizeof(word));
    return word & asked.words[sizeof(JSGCObjectHeader) / 4];
}

/// Whether two layouts are one in all that a plan reads in them. They can lie at different places: a frozen object has a layout of its own, and
/// objects of one class are born with more or less room. A name that was deleted leaves a place without one, and that is compared as well.
static no_inline bool p_same_layout(JSShape *a, JSShape *b)
{
    const JSShapeProperty *x = get_shape_prop(a), *y = get_shape_prop(b);

    if (a->proto != b->proto || a->prop_count != b->prop_count || a->prop_count > P_MOST_COMPARED_NAMES || a->answers_names || b->answers_names)
        return false;
    for (int i = 0; i < a->prop_count; i++)
        if (x[i].atom != y[i].atom || x[i].flags != y[i].flags)
            return false;
    return true;
}

/// Neither script nor conversion of an object is ever reached from here: only these kinds are taken.
static inline bool p_is_simple(JSValueConst v)
{
    PKind kind = p_kind(v);
    return kind == P_STRING || kind == P_NUMBER || kind == P_BOOL || kind == P_UNDEFINED || kind == P_NULL;
}

/// Drops an exception: the function runs, and meets it itself. Only a stop goes on (JSPlanRoom.is_stopped), because the host may say it a single time. Whoever drops an exception here does it with
/// this, and then does nothing more that could throw.
static P_SMALL void p_drop_exception(JSContext *ctx)
{
    if (JS_IsUncatchableError(ctx->rt->current_exception))
        ctx->rt->plans->is_stopped = true;
    else
        JS_FreeValue(ctx, JS_GetException(ctx));
}

static bool p_is_unary(int op) { return op == OP_neg || op == OP_plus || op == OP_inc || op == OP_dec || op == OP_not; }

/// Runs an operation of the engine that finds its operands on a stack and leaves the result in place of the first one.
/// Texts are joined here and never by js_add_slow(): that lets a text grow where it lies if the operation that comes next puts the sum into the variable that has it (js_grow_held), and it
/// finds that out in the frame that runs. Here that is the frame of the caller, which only waits for an answer: the text would have grown already when the plan ends without one.
static no_inline JSValue p_operate(JSContext *ctx, int op, JSValueConst a, JSValueConst b)
{
    JSValue two[2] = { js_dup(a), p_is_unary(op) ? JS_UNDEFINED : js_dup(b) };
    int failed;

    if (op == OP_add && (tag_is_string(JS_VALUE_GET_TAG(a)) || tag_is_string(JS_VALUE_GET_TAG(b)))) {
        two[0] = JS_ConcatString(ctx, two[0], two[1]);
        if (likely(!JS_IsException(two[0])))
            return two[0];
        p_drop_exception(ctx);
        return JS_EXCEPTION;
    }
    switch (op) {
    case OP_neg: case OP_plus: case OP_inc: case OP_dec: failed = js_unary_arith_slow(ctx, two + 1, op); break;
    case OP_not: failed = js_not_slow(ctx, two + 1); break;
    case OP_add: failed = js_add_slow(ctx, two + 2, NULL); break;
    case OP_shr: failed = js_shr_slow(ctx, two + 2); break;
    case OP_shl: case OP_sar: case OP_and: case OP_or: case OP_xor: failed = js_binary_logic_slow(ctx, two + 2, op); break;
    case OP_lt: case OP_lte: case OP_gt: case OP_gte: failed = js_relational_slow(ctx, two + 2, op); break;
    default: failed = js_binary_arith_slow(ctx, two + 2, op); break;
    }
    if (likely(!failed))
        return two[0];
    p_drop_exception(ctx);
    return JS_EXCEPTION;
}

/// The answer to a comparison, or -1 where nobody can tell without converting an object or joining a text.
static no_inline int p_compare_slow(JSContext *ctx, int how, JSValueConst a, JSValueConst b)
{
    if (JS_VALUE_GET_TAG(a) == JS_TAG_STRING_ROPE || JS_VALUE_GET_TAG(b) == JS_TAG_STRING_ROPE || p_kind(a) == P_ODD || p_kind(b) == P_ODD)
        return -1;
    if (how == P_STRICT)
        return js_strict_eq(ctx, a, b);
    if (!p_is_simple(a) || !p_is_simple(b))
        return -1;
    JSValue answer = p_operate(ctx, how, a, b);
    return JS_IsException(answer) ? -1 : JS_VALUE_GET_BOOL(answer);
}

/// The same with a short way for what the interpreter decides by itself too: two small numbers, values of different kinds, and which object it is.
static inline __attribute__((always_inline)) int p_compare(JSContext *ctx, int how, JSValueConst a, JSValueConst b)
{
    if (JS_VALUE_GET_TAG(a) == JS_TAG_INT && JS_VALUE_GET_TAG(b) == JS_TAG_INT) {
        int32_t x = JS_VALUE_GET_INT(a), y = JS_VALUE_GET_INT(b);
        return how == P_STRICT ? x == y : how == OP_lt ? x < y : how == OP_lte ? x <= y : how == OP_gt ? x > y : x >= y;
    }
    if (how == P_STRICT) {
        PKind x = p_kind(a), y = p_kind(b);
        if (x != y)
            return x == P_ODD || y == P_ODD ? -1 : 0;
        if (x == P_OBJECT || (x == P_STRING && JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b)))
            return JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
    }
    return p_compare_slow(ctx, how, a, b);
}

/// Answers a question, with a number that fits into `k`, or 0xff if there is no answer. `op` is that of the line; the replay says it as a constant.
static inline __attribute__((always_inline)) uint8_t p_ask(JSContext *ctx, PHeld held, PLineOp op, const PLine *line, const JSValue *s)
{
    JSValueConst v = s[line->a];
    const JSObject *p = JS_VALUE_GET_OBJ(v);

    switch (op) {
    case P_KIND: return p_kind(v);
    case P_TRUTH:
        if (likely((uint32_t)JS_VALUE_GET_TAG(v) <= JS_TAG_UNDEFINED))
            return JS_VALUE_GET_INT(v) != 0;
        return p_kind(v) == P_ODD ? 0xff : JS_ToBool(ctx, v);
    case P_PASS:
        return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && p_word(p) == held.passports[line->b].word && (likely(p->shape == held.passports[line->b].shape) || p_same_layout(p->shape, held.passports[line->b].shape));
    case P_COUNT: return p->u.array.count == line->b && JS_VALUE_GET_TAG(p->prop[0].u.value) == JS_TAG_INT && JS_VALUE_GET_INT(p->prop[0].u.value) == line->b;
    case P_SAME: return p_is_same(v, held.values[line->b]);
    case P_TEXT:
        return JS_VALUE_GET_TAG(v) == JS_TAG_STRING && (JS_VALUE_GET_PTR(v) == JS_VALUE_GET_PTR(held.values[line->b]) || !js_string_compare(JS_VALUE_GET_STRING(v), JS_VALUE_GET_STRING(held.values[line->b])));
    case P_CODE: return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode == JS_VALUE_GET_PTR(held.values[line->b]);
    case P_GETTER: return p->prop[line->b].u.getset.getter == (line->to == P_NOTHING ? NULL : JS_VALUE_GET_OBJ(held.values[line->to]));
    case P_COMPARE: return (uint8_t)p_compare(ctx, line->to, v, s[line->b]);
    case P_MEMBERS: return p->u.map_state->record_count == line->b;
    case P_WALKS: return ctx->std_array_iterator;
    case P_ALONE: return !js_joins;
    case P_FINDS: return js_regexp_is_untouched(ctx, &(JSObject){ .class_id = JS_CLASS_REGEXP, .shape = ctx->regexp_shape });
    default: return 0xff;
    }
}

/// Whether something is a value of the language. Where a value can lie the engine also keeps marks of its own: a variable that is not there yet, a place to catch at, bytecode, an
/// exception. No line that reads hands one out.
static inline __attribute__((always_inline)) bool p_is_value(JSValueConst v)
{
#define P_BIT(tag) (1u << ((tag) - JS_TAG_FIRST))
    const uint32_t values = P_BIT(JS_TAG_OBJECT) | P_BIT(JS_TAG_STRING) | P_BIT(JS_TAG_STRING_ROPE) | P_BIT(JS_TAG_SYMBOL) | P_BIT(JS_TAG_BIG_INT) | P_BIT(JS_TAG_SHORT_BIG_INT) | P_BIT(JS_TAG_INT)
        | P_BIT(JS_TAG_FLOAT64) | P_BIT(JS_TAG_BOOL) | P_BIT(JS_TAG_NULL) | P_BIT(JS_TAG_UNDEFINED);
    const uint32_t at = JS_VALUE_GET_NORM_TAG(v) - JS_TAG_FIRST;
    return at < 32 && values >> at & 1;
#undef P_BIT
}

/// Where member `i` of a set lies, or NULL if it has not so many. Where one was deleted while somebody walked over it there is a place without one.
static no_inline JSValue *p_member(const JSMapState *set, int i)
{
    struct list_head *el;

    list_for_each(el, &set->records) {
        const JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (!record->empty && !i--)
            return (JSValue *)&record->key;
    }
    return NULL;
}

/// Fills a slot. False if there is no value.
static inline __attribute__((always_inline)) bool p_fill(JSContext *ctx, PHeld held, PLineOp op, const PLine *line, JSValue *s)
{
    const JSObject *p = JS_VALUE_GET_OBJ(s[line->a]);

    switch (op) {
    case P_LET: s[line->to] = held.values[line->b]; return true;
    case P_LOAD: s[line->to] = p->prop[line->b].u.value; return p_is_value(s[line->to]);
    case P_ITEM: s[line->to] = p->u.array.u.values[line->b]; return p_is_value(s[line->to]);
    case P_BOUND: s[line->to] = *p->prop[line->b].u.var_ref->pvalue; return p_is_value(s[line->to]);
    case P_CELL: s[line->to] = *p->u.func.var_refs[line->b]->pvalue; return p_is_value(s[line->to]);
    case P_MEMBER: {
        const JSValue *member = p_member(p->u.map_state, line->b);
        s[line->to] = member ? *member : JS_UNINITIALIZED;
        return p_is_value(s[line->to]);
    }
    case P_COMPUTE:
        if (!p_is_simple(s[line->a]) || !p_is_simple(s[line->b]))
            return false;
        s[line->to] = p_operate(ctx, line->k, s[line->a], s[line->b]);
        return !JS_IsException(s[line->to]);
    default: return false;
    }
}

static bool p_play(JSContext *ctx, PHeld held, const uint16_t *sources, const PLine *line, JSValue *s, JSValue *births, JSValue *answer, const PLine **ends);
/// Runs a single line with the code of the replay. Says whether the replay would go on.
static P_SMALL bool p_runs(JSContext *ctx, PHeld held, PLine line, JSValue *s)
{
    const PLine lines[] = { line, { P_END, 0, 0, 0, 0 } }, *ends;
    return p_play(ctx, held, NULL, lines, s, NULL, NULL, &ends);
}

/// Asks again for the layouts of the prototypes and of the constructors of the engine that the plan has met. As long as JSRuntime.surroundings stands still none of them
/// has changed, so they are no lines of their own: these ones name the held object in `a`.
static no_inline bool p_settle(JSContext *ctx, PPlan *plan)
{
    const PHeld held = { plan->held, plan->passports };

    for (int i = 0; i < plan->settled_count; i++)
        if (!p_runs(ctx, held, plan->settled[i], (JSValue *)plan->held))
            return false;
    plan->has_moved |= plan->surroundings != ctx->rt->surroundings;
    plan->surroundings = ctx->rt->surroundings;
    return true;
}

/// The slots, and behind them the values of what is being born.
static inline size_t p_stack_of(const PPlan *plan) { return ((size_t)plan->slot_count + plan->most_values) * sizeof(JSValue); }

/// How many values a birth has.
static inline int p_values_of(const PLine *line, const PPassport *passports) { return line->op == P_BEAR_LIST ? line->a : passports[line->a].shape->prop_count; }

/// Makes what the call gives away: a new object, which nobody has seen. JS_EXCEPTION without memory, and then the values that it takes are gone.
static no_inline JSValue p_bear(JSContext *ctx, PHeld held, const PLine *line, const uint16_t *from, const JSValue *s, JSValue *values)
{
    const int count = p_values_of(line, held.passports);

    for (int i = 0; i < count; i++) {
        const JSValue v = (from[i] & P_FROM_HELD ? held.values : s)[from[i] & P_WHERE];
        values[i] = from[i] & P_TAKES ? v : js_dup(v);
    }
    JSValue made = line->op == P_BEAR_LIST ? JS_NewArrayFrom(ctx, count, values) : js_new_object_of_values(ctx, held.passports[line->a].shape, values);
    if (line->k && !JS_IsException(made)) {
        const JSValue frozen = js_object_seal(ctx, JS_UNDEFINED, 1, vc(&made), 1);
        JS_FreeValue(ctx, made);
        made = frozen;
    }
    return made;
}

/// Lets go of all that the slots of a plan own, after `ends` had another answer or found no memory.
static no_inline void p_undo(JSContext *ctx, const PPlan *plan, const PLine *ends, JSValue *s)
{
    for (const PLine *line = plan->lines; line <= ends; line++) {
        if (line->op != P_BEAR_OBJECT && line->op != P_BEAR_LIST)
            continue;
        for (int i = 0; i < p_values_of(line, plan->passports); i++)
            if (plan->sources[line->b + i] & P_TAKES)
                s[plan->sources[line->b + i] & P_WHERE] = JS_UNDEFINED;
    }
    for (const PLine *line = plan->lines; line < ends; line++)
        if (line->op >= P_COMPUTE && line->op <= P_BEAR_LIST)
            JS_FreeValue(ctx, s[line->to]);
}

/// Goes through lines until one has another answer or the end is reached. False if one had, and then `ends` is this one. `s` has to have a place for each slot, and `births` for the values of the largest birth.
static bool p_play(JSContext *ctx, PHeld held, const uint16_t *sources, const PLine *line, JSValue *s, JSValue *births, JSValue *answer, const PLine **ends)
{
    for (;; line++) {
        switch ((PLineOp)line->op) {
#define P_ASKS(op) case op: if (unlikely(p_ask(ctx, held, op, line, s) != line->k)) goto ends; continue;
#define P_FILL(op) case op: if (unlikely(!p_fill(ctx, held, op, line, s))) goto ends; continue;
        P_ASKS(P_KIND) P_ASKS(P_TRUTH) P_ASKS(P_PASS) P_ASKS(P_COUNT) P_ASKS(P_SAME) P_ASKS(P_TEXT) P_ASKS(P_CODE) P_ASKS(P_GETTER) P_ASKS(P_WALKS) P_ASKS(P_COMPARE) P_ASKS(P_MEMBERS) P_ASKS(P_ALONE) P_ASKS(P_FINDS)
        P_FILL(P_LET) P_FILL(P_LOAD) P_FILL(P_BOUND) P_FILL(P_ITEM) P_FILL(P_CELL) P_FILL(P_MEMBER) P_FILL(P_COMPUTE)
#undef P_ASKS
#undef P_FILL
        case P_BEAR_OBJECT:
        case P_BEAR_LIST:
            ctx->rt->malloc_gc_threshold = SIZE_MAX;
            s[line->to] = p_bear(ctx, held, line, sources + line->b, s, births);
            if (likely(!JS_IsException(s[line->to])))
                continue;
            p_drop_exception(ctx);
            goto ends;
        case P_DROP:
            JS_FreeValue(ctx, s[line->a]);
            continue;
        case P_GIVE:
            *answer = (line->a & P_FROM_HELD ? held.values : s)[line->a & P_WHERE];
            if (!(line->a & P_TAKES))
                js_dup(*answer);
            return true;
        case P_END:
            return true;
        }
        __builtin_unreachable();
    }
ends:
    *ends = line;
    return false;
}

/// Goes through a plan. False if a line had another answer: then nothing has happened. The caller has asked for the room on the stack (p_stack_of).
/// From the first birth to the end the engine does not collect by itself, so a plan with births asks before its first line whether it is time to, else a program that makes everything in plans
/// would never do it. Only a collection that was put off while something was being freed (JSRuntime.collection_waits) can still begin in between, and it does no harm: what the slots have
/// borrowed hangs on the function, its arguments or the plan, which hold counts, a plan that plays stays, and what was born has a count.
static bool p_replay(JSContext *ctx, PPlan *plan, JSValue function, JSValueConst this_obj, JSValueConst *argv, JSValue *answer)
{
    const PLine *ends;
    JSValue *s = alloca(p_stack_of(plan));
    size_t threshold;

    plan->is_playing = true;
    if (plan->bears && unlikely((ctx->rt->malloc_state.malloc_size > ctx->rt->malloc_gc_threshold || ctx->rt->malloc_state.malloc_size > ctx->rt->young_threshold)))
        js_trigger_gc(ctx->rt, 0);
    threshold = ctx->rt->malloc_gc_threshold;

    if (unlikely(plan->surroundings != ctx->rt->surroundings) && !p_settle(ctx, plan)) {
        plan->is_playing = false;
        return false;
    }
#ifndef NDEBUG
    if (!p_settle(ctx, plan)) {
        fprintf(stderr, "plans: the layout of a prototype has changed and nobody has counted it\n");
        abort();
    }
#endif
    s[0] = function;
    s[1] = unsafe_unconst(this_obj);
    for (int i = 0; i < plan->argc; i++)
        s[2 + i] = unsafe_unconst(argv[i]);
    const bool is_right = p_play(ctx, (PHeld){ plan->held, plan->passports }, plan->sources, plan->lines, s, s + plan->slot_count, answer, &ends);
    if (is_right)
        plan->used++;
    else {
        plan->failed_at = ends - plan->lines;
        if (plan->owns)
            p_undo(ctx, plan, ends, s);
    }
    ctx->rt->malloc_gc_threshold = threshold;
    plan->is_playing = false;
    return is_right;
}
/// The characters of a text, or of what a symbol is called, or the code of a function with its constants and the functions in it, that a plan would keep in memory. A plan holds texts of the program and of its data, and nobody knows whether anybody else still does.
static P_SMALL size_t p_text_bytes(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE)
        return (size_t)JS_VALUE_GET_STRING_ROPE(v)->len << JS_VALUE_GET_STRING_ROPE(v)->is_wide_char;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE) {
        const JSFunctionBytecode *b = JS_VALUE_GET_PTR(v);
        size_t bytes = (size_t)b->byte_code_len + (b->source ? b->source_len : 0);
        for (int i = 0; i < b->cpool_count; i++)
            bytes += p_text_bytes(b->cpool[i]);
        return bytes;
    }
    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING && JS_VALUE_GET_TAG(v) != JS_TAG_SYMBOL)
        return 0;
    const JSString *p = JS_VALUE_GET_STRING(v);
    if (p->kind == JS_STRING_KIND_SLICE)
        p = ((const JSStringSlice *)(p + 1))->parent;
    return (size_t)p->len << p->is_wide_char;
}
/// The same for a layout and its names.
static P_SMALL size_t p_layout_bytes(JSRuntime *rt, JSShape *sh)
{
    size_t bytes = get_shape_size(sh->prop_hash_mask + 1, sh->prop_size);

    for (int i = 0; i < sh->prop_count; i++) {
        const JSAtom name = get_shape_prop(sh)[i].atom;
        if (!__JS_AtomIsTaggedInt(name) && name >= JS_ATOM_END)
            bytes += p_text_bytes(JS_MKPTR(JS_TAG_STRING, rt->atom_array[name]));
    }
    return bytes;
}

/// What place `i` of a plan holds, first its values and then its layouts, if it counts for the limit. `bytes` gets what it takes.
static P_SMALL const void *p_counted(JSRuntime *rt, const PPlan *plan, int i, size_t *bytes)
{
    JSShape *shape = i < plan->held_count ? NULL : plan->passports[i - plan->held_count].shape;

    *bytes = shape ? p_layout_bytes(rt, shape) : p_text_bytes(plan->held[i]);
    if (*bytes)
        *bytes += sizeof(PShared);
    return !*bytes ? NULL : shape ? shape : JS_VALUE_GET_PTR(plan->held[i]);
}
/// Counts what the first `count` places of a new plan hold. Says how many it has done, fewer without memory.
static P_SMALL int p_share(JSRuntime *rt, const PPlan *plan, int count)
{
    for (int i = 0; i < count; i++) {
        size_t bytes;
        const void *what = p_counted(rt, plan, i, &bytes);
        PShared **at = &rt->plans->shared[(uintptr_t)what >> 4 & 255];
        if (!what)
            continue;
        while (*at && (*at)->what != what)
            at = &(*at)->next;
        if (!*at) {
            *at = js_malloc_rt(rt, sizeof(PShared));
            if (!*at)
                return i;
            **at = (PShared){ NULL, what, bytes, 0 };
            rt->plans->bytes += bytes;
        }
        (*at)->holders++;
    }
    return count;
}
/// The same for a plan that goes, before it lets go of anything.
static P_SMALL void p_unshare(JSRuntime *rt, const PPlan *plan, int count)
{
    for (int i = 0; i < count; i++) {
        const void *what = i < plan->held_count ? JS_VALUE_GET_PTR(plan->held[i]) : plan->passports[i - plan->held_count].shape;
        PShared **at = &rt->plans->shared[(uintptr_t)what >> 4 & 255], *shared;
        while (*at && (*at)->what != what)
            at = &(*at)->next;
        shared = *at;
        if (!shared || (i < plan->held_count && !JS_VALUE_HAS_REF_COUNT(plan->held[i])) || --shared->holders)
            continue;
        *at = shared->next;
        rt->plans->bytes -= shared->bytes;
        js_free_rt(rt, shared);
    }
}

/// How large the block of a plan is.
static size_t p_block_bytes(const PPlan *plan) { return (const char *)(plan->sources + plan->source_count) - (const char *)plan; }
static P_SMALL void p_free_block(JSRuntime *rt, PPlan *plan)
{
    rt->plans->bytes -= p_block_bytes(plan);
    for (int i = 0; i < plan->held_count; i++)
        JS_FreeValueRT(rt, plan->held[i]);
    for (int i = 0; i < plan->passport_count; i++)
        js_free_shape(rt, plan->passports[i].shape);
    js_free_rt(rt, plan);
}
static P_SMALL void p_free_plan(JSRuntime *rt, PPlan *plan)
{
    p_unshare(rt, plan, plan->held_count + plan->passport_count);
    p_free_block(rt, plan);
}

/// Takes the plans of a function out of its list and puts them in front of `gone`, or only those that have answered nothing since the last collection. A plan that is at work stays.
static P_SMALL PPlan *p_take_out(JSPlans *plans, bool only_unused, PPlan *gone)
{
    PPlan **place = &plans->first;

    while (*place) {
        PPlan *plan = *place;
        if (plan->is_playing || (only_unused && plan->used)) {
            plan->used = 0;
            place = &plan->next;
            continue;
        }
        *place = plan->next;
        plan->next = gone;
        gone = plan;
        plans->count--;
    }
    return gone;
}
/// A plan can hold the last reference to its own function, whose JSPlans go with it. So everything is taken out of all lists before the first plan is freed.
static P_SMALL void p_free_plans(JSRuntime *rt, PPlan *gone)
{
    for (PPlan *next; gone; gone = next) {
        next = gone->next;
        p_free_plan(rt, gone);
    }
}

static P_SMALL void p_let_go(JSRuntime *rt, JSPlans *plans) { p_free_plans(rt, p_take_out(plans, false, NULL)); }

static P_SMALL void p_clear_desk(JSRuntime *rt)
{
    if (rt->plans) {
        rt->mf.js_free(rt->malloc_state.opaque, rt->plans->desk);
        rt->plans->desk = NULL;
    }
}

/// Before a collection of everything. A build that collects at each allocation would never see a plan answer: there it is every P_COLLECTIONS-th one.
#ifdef FORCE_GC_AT_MALLOC
#define P_COLLECTIONS 20000
#else
#define P_COLLECTIONS 1
#endif
static P_SMALL void p_forget_unused(JSRuntime *rt)
{
    struct list_head *el;
    PPlan *gone = NULL;

    if (rt->plans && ++rt->plans->collections % P_COLLECTIONS == 0)
        list_for_each(el, &rt->plans->all)
            gone = p_take_out(list_entry(el, JSPlans, link), true, gone);
    p_free_plans(rt, gone);
    p_clear_desk(rt);
}

/// Lets go of all plans.
static P_SMALL void p_forget_all(JSRuntime *rt)
{
    struct list_head *el;
    PPlan *gone = NULL;

    if (rt->plans)
        list_for_each(el, &rt->plans->all)
            gone = p_take_out(list_entry(el, JSPlans, link), false, gone);
    p_free_plans(rt, gone);
}

/// Before a runtime ends: a plan may hold its own function.
static P_SMALL void p_close(JSRuntime *rt)
{
    struct list_head *el;
    PPlan *gone = NULL;

    if (rt->plans)
        list_for_each(el, &rt->plans->all) {
            list_entry(el, JSPlans, link)->is_given_up = true;
            gone = p_take_out(list_entry(el, JSPlans, link), false, gone);
        }
    p_free_plans(rt, gone);
    p_clear_desk(rt);
}

/// The bytecode goes.
static P_SMALL void p_free_all(JSRuntime *rt, JSPlans *plans)
{
    plans->b->plans = NULL;
    list_del(&plans->link);
    p_let_go(rt, plans);
    js_free_rt(rt, plans);
}

static P_SMALL void p_mark(JSRuntime *rt, const JSPlans *plans, JS_MarkFunc *mark)
{
    for (const PPlan *plan = plans->first; plan; plan = plan->next) {
        for (int i = 0; i < plan->held_count; i++)
            JS_MarkValue(rt, plan->held[i], mark);
        for (int i = 0; i < plan->passport_count; i++)
            mark(rt, &plan->passports[i].shape->header);
    }
}

/// How much all plans of a runtime may take together.
static P_SMALL size_t p_most_bytes(const JSRuntime *rt)
{
    size_t limit = rt->malloc_state.malloc_limit;
    return limit && limit / P_SHARE < P_MOST_BYTES ? limit / P_SHARE : P_MOST_BYTES;
}

/// Makes room after a new plan was counted, and some more, so that not each new one has to look at all others. Those that have answered least go first. False if there is still too little. What a plan
/// holds may stay because of another one, so nobody knows what is won before it is gone.
static P_SMALL bool p_make_room(JSRuntime *rt)
{
    const size_t most = p_most_bytes(rt), enough = most - most / 16;

    if (rt->plans->bytes <= most)
        return true;
    for (uint64_t least = 0; least <= UINT32_MAX && rt->plans->bytes > enough; least = least * 2 + 1) {
        for (struct list_head *el = rt->plans->all.next; el != &rt->plans->all && rt->plans->bytes > enough;) {
            JSPlans *plans = list_entry(el, JSPlans, link);
            PPlan **place = &plans->first, *plan;
            while (*place && ((*place)->is_playing || (*place)->hits > least))
                place = &(*place)->next;
            plan = *place;
            if (!plan) {
                el = el->next;
                continue;
            }
            *place = plan->next;
            plans->count--;
            p_free_plan(rt, plan);
            el = rt->plans->all.next;
        }
    }
    return rt->plans->bytes <= most;
}

/// From now on a function may have plans.
static P_SMALL void p_open_plans(JSRuntime *rt, JSFunctionBytecode *b)
{
    enum { P_CREDIT = 8000000 };

    if (!rt->plans) {
        rt->plans = js_mallocz_rt(rt, sizeof(JSPlanRoom));
        if (!rt->plans)
            return;
        init_list_head(&rt->plans->all);
        init_list_head(&rt->plans->waiting);
        rt->plans->purse = P_CREDIT;
    }
    JSPlans *plans = js_mallocz_rt(rt, sizeof(JSPlans));
    if (!plans)
        return;
    plans->b = b;
    plans->is_given_up = b->func_kind != JS_FUNC_NORMAL || b->parts;
    list_add_tail(&plans->link, &rt->plans->all);
    b->plans = plans;
}
/// Makes a plan of what was written down. The plan counts what it holds, and `held` and `passports` stay with the caller. NULL without memory.
static P_SMALL PPlan *p_new_plan(JSRuntime *rt, int argc, int slot_count, const JSValue *held, int held_count, const PPassport *passports, int passport_count, const PLine *lines, int line_count, const PLine *settled, int settled_count, const uint16_t *sources, int source_count)
{
    const size_t block = sizeof(PPlan) + held_count * sizeof(JSValue) + passport_count * sizeof(PPassport) + (line_count + settled_count) * sizeof(PLine) + source_count * sizeof(uint16_t);
    const PPlan asked = { .held = held, .passports = passports, .held_count = held_count, .passport_count = passport_count };
    size_t bytes = block;
    int most_values = 0;
    for (int i = 0; i < held_count + passport_count; i++) {
        size_t own;
        p_counted(rt, &asked, i, &own);
        bytes += own;
    }
    for (int i = 0; i < line_count; i++)
        if (lines[i].op == P_BEAR_OBJECT || lines[i].op == P_BEAR_LIST)
            most_values = max_int(most_values, p_values_of(&lines[i], passports));
    PPlan *plan = bytes <= p_most_bytes(rt) ? js_malloc_rt(rt, block) : NULL;

    if (!plan)
        return NULL;
    JSValue *values = (JSValue *)(plan + 1);
    PPassport *own = (PPassport *)(values + held_count);
    *plan = (PPlan){ .held = values, .passports = own, .lines = (PLine *)(own + passport_count), .settled = (PLine *)(own + passport_count) + line_count, .bytes = bytes, .line_count = line_count, .settled_count = settled_count, .slot_count = slot_count,
        .held_count = held_count, .passport_count = passport_count, .source_count = source_count, .most_values = most_values, .argc = argc, .surroundings = rt->surroundings, .used = 1, .again = P_EACH };
    for (int i = 0; i < held_count; i++)
        values[i] = js_dup(held[i]);
    for (int i = 0; i < passport_count; i++) {
        own[i] = passports[i];
        js_dup_shape(own[i].shape);
    }
    memcpy((PLine *)plan->lines, lines, line_count * sizeof(PLine));
    if (settled_count)
        memcpy((PLine *)plan->settled, settled, settled_count * sizeof(PLine));
    plan->sources = (uint16_t *)(plan->settled + settled_count);
    if (source_count)
        memcpy((uint16_t *)plan->sources, sources, source_count * sizeof(uint16_t));
    for (int i = 0; i < line_count; i++) {
        plan->bears |= lines[i].op == P_BEAR_OBJECT || lines[i].op == P_BEAR_LIST;
        plan->owns |= plan->bears || lines[i].op == P_COMPUTE;
    }
    rt->plans->bytes += block;
    const int shared = p_share(rt, plan, held_count + passport_count);
    if (shared == held_count + passport_count && p_make_room(rt))
        return plan;
    p_unshare(rt, plan, shared);
    p_free_block(rt, plan);
    return NULL;
}
#endif
