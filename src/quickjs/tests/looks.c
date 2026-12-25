#ifdef LOKMA_JIT
/// One slot, so that every question meets every answer, and every function that only looks stays with the table, however little that brings.
#define T2_LOOK_SLOTS 1
#define T2_WORTH 0
static unsigned look_credit = 1000000000;
#define T2_LOOK_CREDIT look_credit
#endif
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char looks[] = {
#embed "jit/looks.js"
    , 0
};

/// Translates what is made from now on after so many calls. Without a JIT there is only the interpreter.
static void translate_after(uint32_t calls)
{
#ifdef LOKMA_JIT
    t2_enabled = calls != 0;
    t2_calls_before = calls ? calls : 1;
#endif
}

/// The script says itself whether everything is right.
static void answers_stay_true(void)
{
    static const uint32_t settings[] = { 0, 1, 2 };
    static const char before[] = "globalThis.lines = []; globalThis.process = { argv: [], env: {} }; globalThis.console = { log: (...words) => { lines.push(words.join(' ')); } }; undefined";
    for (size_t i = 0; i < countof(settings); i++) {
        translate_after(settings[i]);
        js(before);
        JSValue ran = JS_Eval(ctx, looks, strlen(looks), "looks.js", JS_EVAL_TYPE_MODULE);
        CHECK(!JS_IsException(ran));
        JS_FreeValue(ctx, ran);
        jobs();
        bool is_right = holds("lines.join() === 'every answer is still true'");
        CHECK(is_right);
        if (!is_right)
            js("throw new Error(lines.join('\\n'))");
    }
    translate_after(1);
}

#ifdef LOKMA_JIT
/// How often a function has been answered from the table.
static uint32_t answered(JSValueConst function) { return JS_VALUE_GET_OBJ(function)->u.func.function_bytecode->t2->look_hits; }

/// An answer takes over the arguments as a call does. The table holds what it compares, and lets all of it go when it is emptied.
static void an_answer_counts_like_a_call(void)
{
    static const char source[] =
        "globalThis.Kind = class { static name0 = 1; }; globalThis.value = new Kind(); globalThis.symbol = Symbol('a');"
        "globalThis.looksAt = { is(value, type, key) { return Object.getPrototypeOf(value) === type.prototype && !(key in value); } };"
        "globalThis.asks = (value, type, key) => looksAt.is(value, type, key); undefined";
    translate_after(1);
    js(source);
    JSValue asks = JS_GetPropertyStr(ctx, ctx->global_obj, "asks"), holder = JS_GetPropertyStr(ctx, ctx->global_obj, "looksAt"), is = JS_GetPropertyStr(ctx, holder, "is");
    JSValue args[3] = { JS_GetPropertyStr(ctx, ctx->global_obj, "value"), JS_GetPropertyStr(ctx, ctx->global_obj, "Kind"), JS_GetPropertyStr(ctx, ctx->global_obj, "symbol") };
    JSValue *all[] = { &args[0], &args[1], &args[2], &holder, &is };
    int before[countof(all)], with_table[countof(all)];
    for (int i = 0; i < 3; i++)
        JS_FreeValue(ctx, JS_Call(ctx, asks, JS_UNDEFINED, 3, vc(args)));
    t2_forget(rt, false);
    for (size_t i = 0; i < countof(all); i++)
        before[i] = JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i]));
    JS_FreeValue(ctx, JS_Call(ctx, asks, JS_UNDEFINED, 3, vc(args)));
    for (size_t i = 0; i < countof(all); i++)
        with_table[i] = JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i]));
    uint32_t hits = answered(is);
    for (int turn = 0; turn < 50; turn++) {
        JSValue ret = JS_Call(ctx, asks, JS_UNDEFINED, 3, vc(args));
        CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(ret));
    }
    CHECK(answered(is) == hits + 50);
    for (size_t i = 0; i < countof(all); i++)
        CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i])) == with_table[i]);
    CHECK(with_table[1] > before[1]);
    t2_forget(rt, true);
    for (size_t i = 0; i < countof(all); i++)
        CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i])) == before[i]);
    CHECK(t2_look_state(rt)->looks && t2_look_state(rt)->looks->bytes == 0);
    t2_forget(rt, false);
    CHECK(!t2_look_state(rt)->looks);
    for (size_t i = 0; i < countof(all); i++)
        JS_FreeValue(ctx, *all[i]);
    JS_FreeValue(ctx, asks);
}

/// What no shape tells and no script can do: an object that says it is nothing, and another function in the object of a function of the engine.
static void answers_know_what_no_shape_tells(void)
{
    translate_after(1);
    js("globalThis.looksAt = { is(v) { return Object.getPrototypeOf(v) === null ? 'none' : v ? typeof v : 'nothing'; }, asks(v) { return Object.getPrototypeOf(v) === null ? 0 : Array.isArray(v) ? 1 : 2; } };"
       "globalThis.plain = {}; globalThis.nothing = {}; globalThis.asksThree = (what, v) => [looksAt[what](v), looksAt[what](v), looksAt[what](v)].join(); undefined");
    JSValue nothing = JS_GetPropertyStr(ctx, ctx->global_obj, "nothing"), is_array = lk_decode(js("Array.isArray"));
    JS_SetIsHTMLDDA(ctx, nothing);
    CHECK(holds("asksThree('is', plain) === 'object,object,object' && asksThree('is', nothing) === 'nothing,nothing,nothing' && asksThree('is', plain) === 'object,object,object'"));
    CHECK(holds("asksThree('asks', []) === '1,1,1'"));
    js_replace_c_function(rt, is_array, (JSCFunction *)js_object_is);
    CHECK(holds("asksThree('asks', []) === '2,2,2'"));
    js_replace_c_function(rt, is_array, js_array_isArray);
    CHECK(holds("asksThree('asks', []) === '1,1,1'"));
    JS_FreeValue(ctx, nothing);
}

/// An answer lives until the next full collection, and with it all that it compares. So nothing may be among that which would have died before:
/// no object that somebody has just made, no text that still grows, no function that is made anew each time, no shape of a large object.
static void an_answer_holds_nothing_that_would_die(void)
{
    static const char *const cases[] = {
        "looksAt = { f(v) { return Object.getPrototypeOf(v) === null ? 0 : v.own; } }; made = { own: 1 }; ask = () => looksAt.f(made);",
        "looksAt = { f(v, w) { return Object.getPrototypeOf(v) === null ? 0 : v === w; } }; made = {}; ask = () => looksAt.f(made, Array);",
        "looksAt = { f(v, w) { return Object.getPrototypeOf(v) === null ? 0 : w; } }; made = {}; ask = () => looksAt.f(Array, made);",
        "{ let kept = {}; looksAt = { f(v) { return Object.getPrototypeOf(v) === null || typeof kept === 'object'; } }; made = kept; } ask = () => looksAt.f(Array);",
        "{ let kept = 'a'.repeat(9) + Math.random(); looksAt = { f(v) { return Object.getPrototypeOf(v) === null || typeof kept === 'string'; } }; made = kept; } ask = () => looksAt.f(Array);",
        "{ let kept = () => 1; looksAt = { f(v) { return Object.getPrototypeOf(v) === null || typeof kept === 'function'; } }; made = kept; } ask = () => looksAt.f(Array);",
        "class A {} made = {}; A.prototype.data = made; one = new A(); looksAt = { f(v) { return Object.getPrototypeOf(v) === null || typeof v.data === 'object'; } }; ask = () => looksAt.f(one);",
        "made = {}; for (let i = 0; i < 90; i++) made['p' + i] = i; looksAt = { f(v) { return Object.getPrototypeOf(v) !== null && 'p5' in v; } }; ask = () => looksAt.f(made);",
        "made = {}; { const make = data => ({ f(v) { return Object.getPrototypeOf(v) === null || data !== null; } }); ask = () => { for (let i = 0; i < 5; i++) make(made).f(Array); }; }",
    };
    translate_after(1);
    js("var looksAt, made, ask, one; undefined");
    for (size_t i = 0; i < countof(cases); i++) {
        t2_forget(rt, false);
        js(cases[i]);
        js("ask(); undefined");
        JSValue made = JS_GetPropertyStr(ctx, ctx->global_obj, "made");
        t2_forget(rt, false);
        int before = JS_REF_COUNT(JS_VALUE_GET_PTR(made));
        js("for (let i = 0; i < 20; i++) ask(); undefined");
        const T2Looks *left = t2_look_state(rt)->looks;
        bool is_right = JS_REF_COUNT(JS_VALUE_GET_PTR(made)) == before && (!left || left->bytes == 0);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", cases[i]);
        JS_FreeValue(ctx, made);
    }
    js("looksAt = made = ask = one = undefined; undefined");
}

/// The walk up a chain of classes that libraries ask instead of `instanceof`. Every question is answered from the second time on, also about a
/// class that nobody has made an object of.
static void a_chain_of_classes_is_answered(void)
{
    translate_after(1);
    js("globalThis.kind = Symbol('kind'); { const mark = kind; class A { static [mark] = 'A'; } class B extends A { static [mark] = 'B'; } class C extends B { static [mark] = 'C'; }"
       "class Alone { static [mark] = 'Alone'; } class Unused { static [mark] = 'Unused'; } function Old() {} Old[mark] = 'Old';"
       "globalThis.values = [new A(), new B(), new C(), new Alone(), {}, [], 'text', '', 5, null, undefined, A, new Map()]; globalThis.types = [A, B, C, Alone, Unused, Map];"
       "globalThis.looksAt = { is(value, type) { if (!value || typeof value !== 'object') return !1; if (value instanceof type) return !0; if (!Object.prototype.hasOwnProperty.call(type, mark)) return null;"
       "let cls = Object.getPrototypeOf(value).constructor; if (cls) while (cls) { if (mark in cls && cls[mark] === type[mark]) return !0; cls = Object.getPrototypeOf(cls); } return !1; } }; }"
       "globalThis.asksAll = () => { let yes = 0; for (const v of values) for (const t of types) if (looksAt.is(v, t)) yes++; return yes; }; undefined");
    CHECK(holds("asksAll() === 8 && asksAll() === 8"));
    JSValue holder = JS_GetPropertyStr(ctx, ctx->global_obj, "looksAt"), is = JS_GetPropertyStr(ctx, holder, "is");
    uint32_t before = answered(is);
    CHECK(holds("asksAll() === 8"));
    CHECK(answered(is) - before == 13 * 6);
    if (answered(is) - before != 13 * 6)
        printf("     only %u of %d questions were answered\n", answered(is) - before, 13 * 6);
    JS_FreeValue(ctx, is);
    JS_FreeValue(ctx, holder);
}

/// A function that has stopped to look leaves nothing behind.
static void what_stops_looking_lets_go(void)
{
    translate_after(1);
    js("globalThis.make = () => ({ f(v) { return Object.getPrototypeOf(v) === null || v === Array; } }); globalThis.first = make(); globalThis.ask = o => o.f(Array); ask(first); ask(first); ask(first); undefined");
    CHECK(t2_look_state(rt)->looks && t2_look_state(rt)->looks->bytes > 0);
    js("ask(make()); undefined");
    CHECK(t2_look_state(rt)->looks->bytes == 0);
}

/// What machine code answers at a place counts for the function, which is asked no more once it has missed too much. One place is asked what it knows,
/// another one a new kind now and then, and nothing changes: then the first one tells nobody by itself. The same with many places that are each asked a
/// little. A function that is only asked for new kinds is let go of. And of an account that has become large both sides are halved, because one that
/// runs over says that there was no answer: here the next hundred answers would do that. Runs before anybody makes an object that looks like nothing, because then no place learns any more.
static void what_places_answer_counts(void)
{
    static const char source[] =
        "globalThis.world = (() => { const key = Symbol('kind'), kind = i => new (class { static [key] = i; })(), T = class { static [key] = 1; }, known = [kind(2), kind(3), kind(4)], fresh = Array.from({ length: 600 }, (_, i) => kind(i + 5));"
        "  const is = (value, type) => { if (!value || typeof value !== 'object') return false; if (value instanceof type) return true; if (!Object.prototype.hasOwnProperty.call(type, key)) return false;"
        "    let c = Object.getPrototypeOf(value).constructor; while (c) { if (key in c && c[key] === type[key]) return true; c = Object.getPrototypeOf(c); } return false; };"
        "  const busy = n => { let count = 0; for (let i = 0; i < n; i++) { const value = known[i % 3]; if (is(value, T)) count++; } return count; }, other = value => { if (is(value, T)) return 1; return 0; };"
        "  const places = Array.from({ length: 40 }, () => new Function('is', 'T', 'return v => { if (is(v, T)) return 1; return 0; }')(is, T)), many = n => places.reduce((sum, ask) => { for (let i = 0; i < n; i++) sum += ask(known[1]); return sum; }, 0);"
        "  let next = 1000; const plain = n => { let last; for (let i = 0; i < n; i++) last = is(known[0], T); return last ? 1 : 0; }, newest = n => { let sum = 0; for (let i = 0; i < n; i++) sum += other(kind(next++)); return sum; };"
        "  return { is, kind, many, plain, newest, start: () => busy(30) + known.reduce((sum, value) => sum + other(value) + other(value), 0), news(n, between) { let sum = 0; for (const value of fresh.slice(0, n)) sum += busy(between) + other(value); return sum; } }; })(); undefined";
    static const struct { const char *asks; bool stays; } cases[] = { { "world.news(600, 60)", true }, { "world.many(90) + world.news(400, 0)", true }, { "world.news(600, 0)", false } };
    size_t threshold = JS_GetGCThreshold(rt);

    CHECK(!rt->t2_sees_nothing);
    look_credit = 250;
    translate_after(1);
    JS_SetGCThreshold(rt, -1);
    for (size_t i = 0; i < countof(cases); i++) {
        char code[100];
        js(source);
        CHECK(holds("world.start() === 0"));
        JSValue world = JS_GetPropertyStr(ctx, ctx->global_obj, "world"), is = JS_GetPropertyStr(ctx, world, "is");
        T2Code *asked = JS_VALUE_GET_OBJ(is)->u.func.function_bytecode->t2;
        CHECK(asked->only_looks);
        uint64_t placed = t2_place_hits;
        snprintf(code, sizeof code, "%s === 0", cases[i].asks);
        CHECK(holds(code) && asked->only_looks == cases[i].stays);
        CHECK(!cases[i].stays || (asked->look_misses > T2_LOOK_CREDIT + 100 && t2_place_hits > placed + 3000));
        if (cases[i].stays) {
            asked->look_hits = UINT32_MAX - 10;
            asked->look_misses = 1u << 20;
            CHECK(holds("world.newest(1) + world.plain(100) + world.newest(100) === 0") && asked->only_looks);
            CHECK(asked->look_hits < 1u << 31 && asked->look_misses < 1u << 20);
        }
        JS_FreeValue(ctx, is);
        JS_FreeValue(ctx, world);
        js("delete globalThis.world; undefined");
    }
    JS_SetGCThreshold(rt, threshold);
    look_credit = 1000000000;
}

/// Ever new classes push out the answers about the old ones, and the table stays as small as it may be.
static void the_table_stays_small(void)
{
    translate_after(1);
    js("globalThis.looksAt = { of(value, type) { return value instanceof type || Object.getPrototypeOf(type) === null; } }; globalThis.fills = n => { for (let i = 0; i < n; i++) { class A { static [i] = i; } looksAt.of(new A(), A); } }; undefined");
    size_t threshold = JS_GetGCThreshold(rt);
    JS_SetGCThreshold(rt, -1);
    CHECK(holds("fills(3), fills(1000), true"));
    T2Looks *looks = t2_look_state(rt)->looks;
    CHECK(looks != NULL && looks->bytes > T2_LOOK_BYTES / 2 && looks->bytes <= T2_LOOK_BYTES);
    JS_SetGCThreshold(rt, threshold);
}

/// With one slot nothing but the key tells the answers apart: the function, how many arguments there are, and each of them.
static void the_key_tells_answers_apart(void)
{
    translate_after(1);
    js("globalThis.looksAt = { missing(v, w) { return Object.getPrototypeOf(v) === null ? 0 : w === undefined; }, one(v) { return Object.getPrototypeOf(v) === null ? 0 : 1; }, two(v) { return Object.getPrototypeOf(v) === null ? 0 : 2; } };"
       "globalThis.asksThree = work => [work(), work(), work()].join(); undefined");
    CHECK(holds("asksThree(() => looksAt.missing(Array)) === 'true,true,true' && asksThree(() => looksAt.missing(Array, 1)) === 'false,false,false' && asksThree(() => looksAt.missing(Array)) === 'true,true,true'"));
    CHECK(holds("asksThree(() => looksAt.one(Array)) === '1,1,1' && asksThree(() => looksAt.two(Array)) === '2,2,2' && asksThree(() => looksAt.one(Array)) === '1,1,1'"));
}

/// A global variable that is declared later hides the property of the global object.
static void a_later_let_hides_a_global(void)
{
    translate_after(1);
    js("globalThis.Thing = Array; globalThis.looksAt = { is(v) { return Object.getPrototypeOf(v) !== null && v instanceof Thing; } }; globalThis.asksThree = v => [looksAt.is(v), looksAt.is(v), looksAt.is(v)].join(); undefined");
    CHECK(holds("asksThree([]) === 'true,true,true'"));
    js("let Thing = Map; undefined");
    CHECK(holds("asksThree([]) === 'false,false,false'"));
}

/// An answer that rests on a prototype has to say so, or a change of the prototype would not empty the table.
static void an_answer_tells_that_it_needs_prototypes(void)
{
    translate_after(1);
    js("globalThis.looksAt = { f(v) { return Object.getPrototypeOf(Object.getPrototypeOf(v)) === null; } }; globalThis.asks = v => looksAt.f(v); asks({}); asks({}); undefined");
    JSValue holder = JS_GetPropertyStr(ctx, ctx->global_obj, "looksAt"), f = JS_GetPropertyStr(ctx, holder, "f"), v = JS_NewObject(ctx), answer;
    t2_forget(rt, false);
    CHECK(!rt->t2_uses_prototypes);
    T2Evaluation e = { .ctx = ctx, .func = JS_VALUE_GET_OBJ(f), .argc = 1, .argv = &v };
    CHECK(t2_evaluate(&e, &answer) && JS_VALUE_GET_BOOL(answer));
    CHECK(rt->t2_uses_prototypes);
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, f);
    JS_FreeValue(ctx, holder);
}
#endif

RUN_TESTS(
#ifdef LOKMA_JIT
    { "an answer counts like a call", an_answer_counts_like_a_call },
    { "what places answer counts", what_places_answer_counts },
    { "answers know what no shape tells", answers_know_what_no_shape_tells },
    { "an answer holds nothing that would die", an_answer_holds_nothing_that_would_die },
    { "what stops looking lets go", what_stops_looking_lets_go },
    { "a chain of classes is answered", a_chain_of_classes_is_answered },
    { "the table stays small", the_table_stays_small },
    { "the key tells answers apart", the_key_tells_answers_apart },
    { "a later let hides a global", a_later_let_hides_a_global },
    { "an answer tells that it needs prototypes", an_answer_tells_that_it_needs_prototypes },
#endif
    { "answers stay true", answers_stay_true })
