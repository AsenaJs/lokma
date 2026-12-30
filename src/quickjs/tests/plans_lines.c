#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Plans that are written here by hand, for `f`, so that what a line means is tested without the evaluator that writes lines.
static JSValue function;
static JSPlans *plans;

static JSObject *object_of(const char *source) { return JS_VALUE_GET_OBJ(lk_decode(js(source))); }
static JSValue value_of(const char *source) { return lk_decode(js(source)); }
static PPassport passport_of(const char *source)
{
    JSObject *p = object_of(source);
    return (PPassport){ p->shape, p_word(p) };
}

static JSPlans *plans_of(const char *name)
{
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(value_of(name))->u.func.function_bytecode;
    if (!b->plans)
        p_open_plans(rt, b);
    return b->plans;
}

static void begin(void)
{
    js("globalThis.f = function (o) { return o; }; globalThis.o = { a: 1, b: 'text' }; undefined");
    function = value_of("f");
    plans = plans_of("f");
    CHECK(plans != NULL);
}
static PPlan *plan(const JSValue *held, int held_count, const PPassport *passports, int passport_count, const PLine *lines, int line_count, const PLine *settled, int settled_count)
{
    PPlan *made = p_new_plan(rt, 1, 8, held, held_count, passports, passport_count, lines, line_count, settled, settled_count, NULL, 0);
    CHECK(made != NULL);
    made->next = plans->first;
    plans->first = made;
    plans->count++;
    return made;
}
/// What a plan of one argument says to a value: its text, or NULL for no answer.
static const char *says(PPlan *made, const char *source)
{
    static char text[200];
    JSValue argument = value_of(source), answer;
    if (!p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer))
        return NULL;
    const char *said = JS_ToCString(ctx, answer);
    snprintf(text, sizeof(text), "%s", said);
    JS_FreeCString(ctx, said);
    JS_FreeValue(ctx, answer);
    return text;
}
#define SAYS(made, source, expected) CHECK(says(made, source) && !strcmp(says(made, source), expected))
#define IS_SILENT(made, source) CHECK(says(made, source) == NULL)

/// `o => o.a` for objects like `o`.
static void a_passport_knows_layout_class_and_flags(void)
{
    begin();
    PPassport passport = passport_of("o");
    const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_LOAD, 0, 2, 0, 3 }, { P_GIVE, 0, 3, 0, 0 } };
    PPlan *made = plan(NULL, 0, &passport, 1, lines, countof(lines), NULL, 0);
    SAYS(made, "o", "1");
    SAYS(made, "({ a: 5, b: 0 })", "5");
    SAYS(made, "(() => { const q = { a: 6 }; q.b = 1; return q; })()", "6");
    IS_SILENT(made, "({ a: 5 })");
    IS_SILENT(made, "({ b: 5, a: 1 })");
    IS_SILENT(made, "({ a: 5, b: 0, c: 1 })");
    IS_SILENT(made, "Object.freeze({ a: 5, b: 0 })");
    IS_SILENT(made, "Object.preventExtensions({ a: 5, b: 0 })");
    IS_SILENT(made, "({ get a() { return 5; }, b: 0 })");
    IS_SILENT(made, "Object.setPrototypeOf({ a: 5, b: 0 }, null)");
    IS_SILENT(made, "new Proxy({ a: 5, b: 0 }, {})");
    IS_SILENT(made, "7");
    IS_SILENT(made, "undefined");
    js("globalThis.early = { a: 1, b: 0 }; undefined");
    JSValue *place = &object_of("early")->prop[0].u.value;
    *place = JS_UNINITIALIZED;
    IS_SILENT(made, "early");
    *place = js_int32(1);
    SAYS(made, "early", "1");
}

/// Whatever is asked of an object beside its layout, one thing after the other: its class, and each flag that decides something.
static void a_passport_forgets_nothing(void)
{
    begin();
    js("globalThis.other = { a: 1, b: 0 }; undefined");
    PPassport passport = passport_of("o");
    const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    PPlan *made = plan(NULL, 0, &passport, 1, lines, countof(lines), NULL, 0);
    JSObject *p = object_of("other");
    JSValue argument = JS_MKPTR(JS_TAG_OBJECT, p), answer;
#define DIFFERS(field, value)                                                                                                    \
    do {                                                                                                                         \
        int was = p->field;                                                                                                      \
        p->field = value;                                                                                                        \
        bool answers = p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer);                                      \
        p->field = was;                                                                                                          \
        if (answers)                                                                                                             \
            JS_FreeValue(ctx, answer);                                                                                           \
        CHECK(!answers);                                                                                                         \
        CHECK(p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer));                                              \
        JS_FreeValue(ctx, answer);                                                                                               \
    } while (0)
    DIFFERS(class_id, JS_CLASS_DATE);
    DIFFERS(class_id, JS_CLASS_PROXY);
    DIFFERS(is_exotic, 1);
    DIFFERS(fast_array, 1);
    DIFFERS(is_constructor, 1);
    DIFFERS(is_HTMLDDA, 1);
    DIFFERS(extensible, 0);
#undef DIFFERS
}

/// A question with the held value 0, and what it says to all these values.
static void check_question(PLine question, const char *held, const char *const *right, const char *const *wrong)
{
    JSValue value = value_of(held);
    const PLine lines[] = { question, { P_LET, 0, 0, 0, 3 }, { P_GIVE, 0, 3, 0, 0 } };
    PPlan *made = plan(&value, 1, NULL, 0, lines, countof(lines), NULL, 0);
    for (; *right; right++)
        if (!says(made, *right)) {
            CHECK(!"no answer to a value that is right");
            printf("     line %d, %s\n", question.op, *right);
        }
    for (; *wrong; wrong++)
        if (says(made, *wrong)) {
            CHECK(!"an answer to a value that is wrong");
            printf("     line %d, %s\n", question.op, *wrong);
        }
}
#define LIST(...) (const char *const[]) { __VA_ARGS__, NULL }

static void each_question_knows_its_values(void)
{
    begin();
    check_question((PLine){ P_KIND, P_NUMBER, 2 }, "1", LIST("1", "1.5", "NaN", "-0"), LIST("'1'", "true", "null", "undefined", "1n", "({})", "Symbol.iterator"));
    check_question((PLine){ P_KIND, P_OBJECT, 2 }, "1", LIST("({})", "[]", "() => 1", "new Proxy({}, {})"), LIST("'1'", "null", "undefined", "Symbol.iterator"));
    check_question((PLine){ P_KIND, P_NULL, 2 }, "1", LIST("null"), LIST("undefined", "0", "''", "false", "({})"));
    check_question((PLine){ P_TRUTH, 1, 2 }, "1", LIST("1", "'a'", "({})", "true", "Symbol.iterator", "Infinity"), LIST("0", "-0", "NaN", "''", "null", "undefined", "false", "0n", "1n"));
    check_question((PLine){ P_TRUTH, 0, 2 }, "1", LIST("0", "-0", "NaN", "''", "null", "undefined", "false"), LIST("1", "'a'", "({})", "0n"));
    check_question((PLine){ P_SAME, 1, 2, 0 }, "o", LIST("o"), LIST("({ a: 1, b: 'text' })", "f", "1", "undefined"));
    check_question((PLine){ P_SAME, 1, 2, 0 }, "7", LIST("7"), LIST("8", "'7'", "7n", "true", "NaN"));
    check_question((PLine){ P_SAME, 1, 2, 0 }, "-0", LIST("-0"), LIST("0"));
    check_question((PLine){ P_SAME, 1, 2, 0 }, "true", LIST("true"), LIST("false", "1"));
    check_question((PLine){ P_TEXT, 1, 2, 0 }, "'text'", LIST("'text'", "'te' + String('xt')", "o.b"), LIST("'texT'", "'tex'", "'textt'", "new String('text')", "1", "'t\\u20ac'"));
    check_question((PLine){ P_COMPARE, 1, 2, 2, P_STRICT }, "1", LIST("1", "'a'", "o", "null", "Symbol.iterator"), LIST("NaN", "1n"));
    check_question((PLine){ P_COMPARE, 0, 2, 2, P_STRICT }, "1", LIST("NaN"), LIST("1", "'a'", "1n"));
    check_question((PLine){ P_COMPARE, 1, 2, 2, OP_lte }, "1", LIST("1", "'a'", "1.5", "null", "true"), LIST("NaN", "undefined", "({})", "Symbol.iterator", "1n"));
}

static void a_list_is_its_elements(void)
{
    begin();
    PPassport passport = passport_of("[1, 2]");
    const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_COUNT, 1, 2, 2, 0 }, { P_ITEM, 0, 2, 1, 3 }, { P_GIVE, 0, 3, 0, 0 } };
    PPlan *made = plan(NULL, 0, &passport, 1, lines, countof(lines), NULL, 0);
    SAYS(made, "[7, 8]", "8");
    SAYS(made, "['x', 'y']", "y");
    IS_SILENT(made, "[1]");
    IS_SILENT(made, "[1, 2, 3]");
    IS_SILENT(made, "[1, , 2]");
    IS_SILENT(made, "(() => { const l = [1, 2]; l.length = 5; return l; })()");
    IS_SILENT(made, "(() => { const l = [1, 2, 3]; l.length = 2; l.name = 1; return l; })()");
    IS_SILENT(made, "new (class L extends Array {})(1, 2)");
    IS_SILENT(made, "Object.freeze([1, 2])");
    IS_SILENT(made, "(function () { return arguments; })(1, 2)");
}

/// `o => o.a + 1`: what a line has made belongs to the plan, also when a later line has another answer.
static void what_is_computed_is_let_go(void)
{
    begin();
    PPassport passport = passport_of("o");
    JSValue one = js_int32(1), text = value_of("'long enough to be a text of its own'");
    const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_LOAD, 0, 2, 0, 3 }, { P_LET, 0, 0, 1, 4 }, { P_COMPUTE, OP_add, 3, 4, 5 }, { P_LET, 0, 0, 0, 6 }, { P_COMPUTE, OP_add, 5, 6, 7 }, { P_TRUTH, 1, 3, 0, 0 }, { P_DROP, 0, 5, 0, 0 }, { P_GIVE, 0, 7 | P_TAKES, 0, 0 } };
    PPlan *made = plan((JSValue[]){ one, text }, 2, &passport, 1, lines, countof(lines), NULL, 0);
    SAYS(made, "({ a: 5, b: 0 })", "5long enough to be a text of its own1");
    SAYS(made, "({ a: 'x', b: 0 })", "xlong enough to be a text of its own1");
    IS_SILENT(made, "({ a: 0, b: 0 })");
    IS_SILENT(made, "({ a: Symbol(), b: 0 })");
    IS_SILENT(made, "({ a: { valueOf: () => { throw 1; } }, b: 0 })");
    CHECK(!JS_HasException(ctx));
}

/// A new object with the same new list in both its places: `o.a`, a text, the text and `o.a` in one, `o.a`. And `o.a` and the text in one, which nobody takes.
static const PLine births[] = { { P_PASS, 1, 2, 0, 0 }, { P_LOAD, 0, 2, 0, 3 }, { P_LET, 0, 0, 0, 4 }, { P_COMPUTE, OP_add, 3, 4, 5 }, { P_COMPUTE, OP_add, 4, 3, 6 }, { P_BEAR_LIST, 0, 4, 0, 7 },
    { P_BEAR_OBJECT, 0, 1, 4, 0 }, { P_DROP, 0, 5, 0, 0 }, { P_GIVE, 0, 0 | P_TAKES, 0, 0 } };
static const uint16_t birth_sources[] = { 3, 0 | P_FROM_HELD, 6 | P_TAKES, 3, 7, 7 | P_TAKES };
static PPlan *plan_of_births(void)
{
    const PPassport like[] = { passport_of("o"), passport_of("({ first: 1, second: 2 })") };
    JSValue text = value_of("'long enough to be a text of its own'");
    PPlan *made = p_new_plan(rt, 1, 8, &text, 1, like, 2, births, countof(births), NULL, 0, birth_sources, countof(birth_sources));
    CHECK(made != NULL && made->most_values == 4);
    made->next = plans->first;
    plans->first = made;
    plans->count++;
    return made;
}

/// What a plan gives away is new in each call, and the plan does not have it.
static void what_is_born_is_new(void)
{
    begin();
    PPlan *made = plan_of_births();
    JSValue argument = value_of("({ a: 'x', b: 0 })"), one, two;
    CHECK(p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &one) && p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &two));
    CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(one)) == 1 && JS_REF_COUNT(JS_VALUE_GET_PTR(two)) == 1);
    give("one", lk_own(ctx, one));
    give("two", lk_own(ctx, two));
    CHECK(holds("JSON.stringify(one) === JSON.stringify(two) && Object.keys(one).join() === 'first,second'"));
    CHECK(holds("one !== two && one.first !== two.first && one.first === one.second && one.first.length === 4"));
    CHECK(holds("one.first[0] === 'x' && one.first[2] === 'long enough to be a text of its ownx' && one.first[3] === 'x'"));
    CHECK(holds("one.first.push(5) === 5 && two.first.length === 4 && (one.third = 1, !('third' in two))"));
    CHECK(holds("Object.isExtensible(one) && Object.getPrototypeOf(one) === Object.prototype && Array.isArray(one.first)"));
}

/// A layout belongs to the plan alone when nobody has such an object any more, so it counts, and its names do.
static void layouts_of_births_count(void)
{
    begin();
    const PPassport like[] = { passport_of("o"), passport_of("({ first: 1, second: 2 })") };
    p_let_go(rt, plans);
    const size_t before = rt->plans->bytes;
    PPlan *made = plan_of_births();
    const size_t block = sizeof(PPlan) + sizeof(JSValue) + 2 * sizeof(PPassport) + sizeof(births) + sizeof(birth_sources);
    CHECK(rt->plans->bytes - before == made->bytes);
    CHECK(made->bytes >= block + get_shape_size(like[1].shape->prop_hash_mask + 1, like[1].shape->prop_size));
    const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    const PPassport named = passport_of("({ ['n'.repeat(200000)]: 1 })"), wide = passport_of("(() => { const o = {}; for (let i = 0; i < 1000; i++) o['x' + i] = i; return o; })()");
    CHECK(plan(NULL, 0, &named, 1, lines, 2, NULL, 0)->bytes >= 200000);
    CHECK(plan(NULL, 0, &wide, 1, lines, 2, NULL, 0)->bytes >= 1000 * sizeof(JSShapeProperty));
}

/// There may be no memory for any of the births, and then it is as if the plan had said nothing.
static void a_birth_can_fail(void)
{
    begin();
    PPlan *made = plan_of_births();
    JSValue argument = value_of("({ a: 'x', b: 0 })"), answer;
    const size_t limit = rt->malloc_state.malloc_limit;
    int failed = 0;
    for (size_t room = 0; room < 8192; room += 8) {
        for (int i = 0; i < made->line_count; i++)
            if (made->lines[i].op == P_BEAR_LIST || made->lines[i].op == P_BEAR_OBJECT)
                ((PLine *)made->lines)[i].k = room >= 4096;
        const size_t size = rt->malloc_state.malloc_size;
        rt->malloc_state.malloc_limit = size + room % 4096;
        const bool answers = p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer);
        rt->malloc_state.malloc_limit = limit;
        if (answers)
            JS_FreeValue(ctx, answer);
        failed += !answers;
        CHECK(!JS_HasException(ctx) && !made->is_playing);
        CHECK(rt->malloc_state.malloc_size == size);
    }
    CHECK(failed >= 6);
    CHECK(p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer));
    give("cold", lk_own(ctx, answer));
    CHECK(holds("Object.isFrozen(cold) && Object.isFrozen(cold.first) && cold.first === cold.second && cold.first.length === 4 && cold.first[3] === 'x'"));
    js("cold = null; undefined");
}

/// A program that makes everything in plans collects as well, before a plan has borrowed anything. The collection lets go of plans that nobody has asked, but not of the one that is at work.
static void births_let_others_collect(void)
{
    begin();
    PPlan *made = plan_of_births();
    JSValue argument = value_of("({ a: 'x', b: 0 })"), answer;
    const uint32_t collections = rt->plans->collections;
    const size_t threshold = rt->malloc_gc_threshold;
    rt->malloc_gc_threshold = 1;
    CHECK(p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer));
    CHECK(rt->plans->collections > collections);
    CHECK(rt->malloc_gc_threshold > 1 && rt->malloc_gc_threshold != SIZE_MAX);
    JS_FreeValue(ctx, answer);
    made->used = 0;
    rt->plans->collections = P_COLLECTIONS - 1;
    rt->malloc_gc_threshold = 1;
    CHECK(p_replay(ctx, made, function, JS_UNDEFINED, vc(&argument), &answer));
    CHECK(rt->plans->collections == P_COLLECTIONS && plans->first == made);
    JS_FreeValue(ctx, answer);
    rt->malloc_gc_threshold = threshold;
}

/// Whether lists are walked in the usual way is asked again when the surroundings have moved.
static void how_lists_are_walked_is_settled(void)
{
    begin();
    const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } }, settled[] = { { P_WALKS, 1, 0, 0, 0 } };
    PPlan *made = plan(NULL, 0, NULL, 0, lines, 1, settled, 1);
    SAYS(made, "1", "1");
    CHECK(p_runs(ctx, (PHeld){ NULL, NULL }, settled[0], (JSValue[]){ JS_UNDEFINED }));
    ctx->std_array_iterator = false;
    rt->surroundings++;
    IS_SILENT(made, "1");
    ctx->std_array_iterator = true;
    SAYS(made, "1", "1");
}

/// The layout of a prototype is asked again only when some layout of that kind has changed anywhere.
static void prototypes_are_settled(void)
{
    begin();
    js("globalThis.Kind = class { m() {} }; new Kind(); undefined");
    PPassport passport = passport_of("Kind.prototype");
    JSValue proto = value_of("Kind.prototype");
    const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } }, settled[] = { { P_PASS, 1, 0, 0, 0 } };
    PPlan *made = plan(&proto, 1, &passport, 1, lines, 1, settled, 1);
    SAYS(made, "1", "1");
    js("(class { }).prototype.x = 1; Object.create(Kind); Kind.z = 5; undefined");
    CHECK(made->surroundings != rt->surroundings && !made->has_moved);
    SAYS(made, "2", "2");
    CHECK(made->surroundings == rt->surroundings && made->has_moved);
    js("Kind.prototype.more = 1; undefined");
    IS_SILENT(made, "3");
}

/// A collection that lets go of plans.
static void collect_everything(void)
{
    rt->plans->collections = P_COLLECTIONS - 1;
    collect();
}

/// A plan holds what it compares, and goes with a collection that nobody has asked it before.
static void who_holds_a_plan(void)
{
    begin();
    p_let_go(rt, plans);
    CHECK(plans->count == 0 && rt->plans->bytes == 0);
    js("globalThis.kept = { q: 1 }; globalThis.dies = new WeakRef(kept); undefined");
    size_t mark = lk_scope_open(runtime);
    JSValue held = value_of("dies.deref()");
    PPassport passport = passport_of("dies.deref()");
    const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } };
    PPlan *made = plan(&held, 1, &passport, 1, lines, 1, NULL, 0);
    CHECK(rt->plans->bytes == made->bytes);
    SAYS(made, "1", "1");
    lk_scope_close(runtime, mark);
    js("kept = null; undefined");
    jobs();
    collect_everything();
    CHECK(plans->count == 1 && holds("dies.deref() !== undefined"));
    jobs();
    collect_everything();
    CHECK(plans->count == 0 && rt->plans->bytes == 0);
    CHECK(holds("dies.deref() === undefined"));
}

/// A plan that holds its own function is found by the collector.
static void a_ring_through_a_plan_is_found(void)
{
    begin();
    js("globalThis.ring = new WeakRef(f); undefined");
    JSValue self = js_dup(function);
    const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } };
    size_t mark = lk_scope_open(runtime);
    PPlan *made = plan(&self, 1, NULL, 0, lines, 1, NULL, 0);
    made->used = 1;
    JS_FreeValue(ctx, self);
    js("f = null; undefined");
    lk_scope_close(runtime, mark);
}
static void the_ring_is_gone(void)
{
    jobs();
    collect_everything();
    CHECK(holds("ring.deref() === undefined"));
    CHECK(rt->plans->bytes == 0);
}

/// Two functions whose only holders are their own plans. To let go of one plan frees its function, and with it the list that is being walked.
static void a_plan_is_the_last_to_hold_its_function(void)
{
    static const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } };
    begin();
    p_let_go(rt, plans);
    for (int i = 0; i < 2; i++) {
        size_t mark = lk_scope_open(runtime);
        js("globalThis.g = new Function('o', 'return o'); undefined");
        JSValue self = value_of("g");
        JSPlans *own = plans_of("g");
        own->first = p_new_plan(rt, 1, 8, &self, 1, NULL, 0, lines, 1, NULL, 0, NULL, 0);
        own->count = 1;
        own->first->used = 0;
        js("g = null; undefined");
        lk_scope_close(runtime, mark);
    }
    CHECK(rt->plans->bytes > 0);
    collect_everything();
    CHECK(rt->plans->bytes == 0);
}

/// The texts that plans hold count like the plans themselves, whichever way the engine keeps them. A collection would let go of them all, so there is none meanwhile.
static void texts_count(void)
{
    static const PLine lines[] = { { P_TEXT, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    static const char *const kinds[] = { "'x'.repeat(300000)", "'\u20ac'.repeat(150000)", "'y'.repeat(300100).slice(50, 300050)", "Symbol('z'.repeat(300000))" };
    begin();
    p_let_go(rt, plans);
    size_t threshold = rt->malloc_gc_threshold;
    rt->malloc_gc_threshold = SIZE_MAX;
    for (int i = 0; i < 40; i++) {
        size_t mark = lk_scope_open(runtime);
        JSValue text = value_of(kinds[i % 4]);
        PPlan *made = p_new_plan(rt, 1, 8, &text, 1, NULL, 0, lines, countof(lines), NULL, 0, NULL, 0);
        CHECK(made && made->bytes >= 300000 && rt->plans->bytes <= P_MOST_BYTES);
        made->next = plans->first;
        plans->first = made;
        plans->count++;
        lk_scope_close(runtime, mark);
    }
    CHECK(plans->count == 3);
    JSValue huge = value_of("'z'.repeat(2000000)");
    CHECK(!p_new_plan(rt, 1, 8, &huge, 1, NULL, 0, lines, countof(lines), NULL, 0, NULL, 0) && plans->count == 3);
    p_let_go(rt, plans);
    CHECK(rt->plans->bytes == 0);
    rt->malloc_gc_threshold = threshold;
}

/// Puts one plan away as if it had been forgotten.
static void let_go_of(PPlan *made)
{
    PPlan **place = &plans->first;
    while (*place != made)
        place = &(*place)->next;
    *place = made->next;
    plans->count--;
    p_free_plan(rt, made);
}
static int shared_count(void)
{
    int count = 0;
    for (size_t i = 0; i < countof(rt->plans->shared); i++)
        for (PShared *at = rt->plans->shared[i]; at; at = at->next)
            count++;
    return count;
}
/// What several plans hold counts once, as long as one of them is there, and whichever goes first.
static void what_plans_share_counts_once(void)
{
    static const PLine lines[] = { { P_PASS, 1, 2, 0, 0 }, { P_TEXT, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    begin();
    p_let_go(rt, plans);
    const size_t threshold = rt->malloc_gc_threshold;
    rt->malloc_gc_threshold = SIZE_MAX;
    JSValue held[] = { value_of("'s'.repeat(100000)"), JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, object_of("new Function('/*' + 'x'.repeat(50000) + '*/ return 1;')")->u.func.function_bytecode), JS_NewInt32(ctx, 7), function };
    const PPassport like[] = { passport_of("o"), passport_of("o"), passport_of("({ alone: 1 })") };
    const size_t memory = rt->malloc_state.malloc_size;
    CHECK(rt->plans->bytes == 0 && shared_count() == 0);
    for (int first_goes = 0; first_goes < 2; first_goes++) {
        PPlan *one = plan(held, 4, like, 2, lines, countof(lines), NULL, 0);
        const size_t alone = rt->plans->bytes;
        CHECK(alone >= 150000 && alone <= one->bytes && shared_count() == 3);
        PPlan *two = plan(held, 4, like, 3, lines, countof(lines), NULL, 0);
        CHECK(two->bytes > 150000 && rt->plans->bytes < alone + 2000 && shared_count() == 4);
        let_go_of(first_goes ? one : two);
        CHECK(shared_count() == (first_goes ? 4 : 3));
        CHECK(first_goes ? rt->plans->bytes > alone && rt->plans->bytes < alone + 2000 : rt->plans->bytes == alone);
        let_go_of(first_goes ? two : one);
        CHECK(rt->plans->bytes == 0 && shared_count() == 0);
        CHECK(rt->malloc_state.malloc_size == memory);
    }
    for (int i = 0; i < 60; i++)
        plan(held, 4, like, 3, lines, countof(lines), NULL, 0);
    CHECK(plans->count == 60 && rt->plans->bytes < 200000);
    p_let_go(rt, plans);
    CHECK(rt->plans->bytes == 0 && rt->malloc_state.malloc_size == memory);
    rt->malloc_gc_threshold = threshold;
}
/// A plan that finds no memory for its count leaves nothing of itself.
static void counting_can_fail(void)
{
    static const PLine lines[] = { { P_GIVE, 0, 2, 0, 0 } };
    begin();
    p_let_go(rt, plans);
    JSValue held[] = { value_of("'one text'"), value_of("'another text'") };
    const PPassport like[] = { passport_of("o"), passport_of("({ alone: 1 })") };
    PPlan *there = plan(held, 1, like, 1, lines, 1, NULL, 0);
    const size_t bytes = rt->plans->bytes, limit = rt->malloc_state.malloc_limit, memory = rt->malloc_state.malloc_size;
    int failed = 0;
    PPlan *made = NULL;
    for (size_t room = 0; room < 4000 && !made; room += 8) {
        rt->malloc_state.malloc_limit = memory + room;
        const size_t most = p_most_bytes(rt);
        made = p_new_plan(rt, 1, 8, held, 2, like, 2, lines, 1, NULL, 0, NULL, 0);
        rt->malloc_state.malloc_limit = limit;
        CHECK(made || (rt->plans->bytes == bytes && shared_count() == 2 && rt->malloc_state.malloc_size == memory));
        failed += !made && most > bytes;
    }
    CHECK(failed > 0 && made);
    if (made)
        p_free_plan(rt, made);
    CHECK(rt->plans->bytes == bytes && rt->malloc_state.malloc_size == memory && plans->first == there);
}

/// The code and the source of a function that a plan calls count as well: nobody else may have it any more.
static void code_counts(void)
{
    static const PLine lines[] = { { P_CODE, 1, 2, 0, 0 }, { P_GIVE, 0, 2, 0, 0 } };
    begin();
    p_let_go(rt, plans);
    JSValue code = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, object_of("new Function('/*' + 'x'.repeat(300000) + '*/ return 1;')")->u.func.function_bytecode);
    CHECK(plan(&code, 1, NULL, 0, lines, countof(lines), NULL, 0)->bytes >= 300000);
    JSFunctionBytecode *outer = object_of("new Function('return () => () => [' + '1.5,'.repeat(20000) + ']')")->u.func.function_bytecode;
    code = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, outer);
    const int length = outer->source_len;
    outer->source_len = 0;
    const size_t bytes = p_text_bytes(code);
    outer->source_len = length;
    CHECK(outer->byte_code_len < 100 && bytes >= 20000);
}

/// All plans together stay below their limit, and the one that has answered least goes first.
static void there_is_a_limit(void)
{
    enum { MANY = 3000 };
    static PLine lines[MANY];
    begin();
    p_let_go(rt, plans);
    for (int i = 0; i < MANY; i++)
        lines[i] = (PLine){ P_KIND, P_NUMBER, 2, 0, 0 };
    lines[MANY - 1] = (PLine){ P_GIVE, 0, 2, 0, 0 };
    PPlan *first = plan(NULL, 0, NULL, 0, lines, MANY, NULL, 0);
    first->hits = 10;
    for (int i = 0; i < 100; i++) {
        plan(NULL, 0, NULL, 0, lines, MANY, NULL, 0)->hits = 1;
        CHECK(rt->plans->bytes <= P_MOST_BYTES);
    }
    bool is_there = false;
    for (PPlan *at = plans->first; at; at = at->next)
        is_there |= at == first;
    CHECK(is_there);
    PLine *huge = calloc(P_MOST_BYTES, 1);
    size_t bytes = rt->plans->bytes;
    CHECK(!p_new_plan(rt, 1, 8, NULL, 0, NULL, 0, huge, P_MOST_BYTES / sizeof(PLine), NULL, 0, NULL, 0));
    CHECK(rt->plans->bytes == bytes);
    free(huge);
    p_let_go(rt, plans);
    size_t limit = rt->malloc_state.malloc_limit;
    rt->malloc_state.malloc_limit = 64 << 20 > rt->malloc_state.malloc_size * 2 ? 64 << 20 : rt->malloc_state.malloc_size * 2;
    CHECK(p_most_bytes(rt) == P_MOST_BYTES);
    rt->malloc_state.malloc_limit = 16 << 20;
    CHECK(p_most_bytes(rt) == (16 << 20) / P_SHARE);
    rt->malloc_state.malloc_limit = limit;
}

RUN_TESTS({ "a passport knows layout, class and flags", a_passport_knows_layout_class_and_flags }, { "a passport forgets nothing", a_passport_forgets_nothing }, { "each question knows its values", each_question_knows_its_values }, { "a list is its elements", a_list_is_its_elements },
    { "what is computed is let go", what_is_computed_is_let_go }, { "what is born is new", what_is_born_is_new }, { "layouts of births count", layouts_of_births_count }, { "a birth can fail", a_birth_can_fail }, { "births let others collect", births_let_others_collect },
    { "how lists are walked is settled", how_lists_are_walked_is_settled }, { "prototypes are settled", prototypes_are_settled }, { "who holds a plan", who_holds_a_plan },
    { "a ring through a plan is made", a_ring_through_a_plan_is_found }, { "a ring through a plan is found", the_ring_is_gone }, { "a plan is the last to hold its function", a_plan_is_the_last_to_hold_its_function }, { "texts count", texts_count }, { "what plans share counts once", what_plans_share_counts_once }, { "counting can fail", counting_can_fail }, { "code counts", code_counts }, { "there is a limit", there_is_a_limit })
