#ifdef LOKMA_JIT
/// Few slots, so that every question meets every answer, and every function that only looks stays with the table, however little that brings.
#define T2_LOOK_SLOTS 1
#define T2_FAST_SLOTS 2
#define T2_WORTH 0
#define T2_LOOK_CREDIT 1000000000
#endif
#include "harness.h"
#include "../glue/property.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Nobody asks for these here.
LkValue lk_private_symbol(JSRuntime *of, LkPrivateName name) { abort(); }
LkStringImpl *JSC__Identifier__create(JSContext *context, const EncodedSlice *name) { abort(); }
bool lk_module_is_require_cache(JSRuntime *of, JSClassID class_id) { return false; }

#ifdef LOKMA_JIT
static void translate_after(uint32_t calls)
{
    t2_enabled = calls != 0;
    t2_calls_before = calls ? calls : 1;
}

static const char writes[] = {
#embed "answers/writes.js"
    , 0
};
static const char apart[] = {
#embed "answers/apart.js"
    , 0
};

typedef struct Case {
    const char *name, *setup, *before, *change, *after;
    void (*change_in_c)(void);
    bool is_translated, only_once;
} Case;

static JSValue global(const char *name) { return JS_GetPropertyStr(ctx, ctx->global_obj, name); }

static void set_from_c(void)
{
    JSValue type = global("Kind");
    JS_SetPropertyStr(ctx, type, "mark", js_int32(2));
    JS_FreeValue(ctx, type);
}

static void set_slot(void)
{
    JSValue type = global("Kind"), proto = JS_GetPropertyStr(ctx, type, "prototype");
    JSAtom atom = JS_NewAtom(ctx, "mark");
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, JS_VALUE_GET_OBJ(proto), atom);
    CHECK(prs != NULL);
    JSC__JSFinalObject__setSlot(lk_peek(proto), ctx, prs - get_shape_prop(JS_VALUE_GET_OBJ(proto)->shape), lk_peek(js_int32(2)));
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, type);
}

static void put_direct(void)
{
    JSValue type = global("Kind");
    JSAtom atom = JS_NewAtom(ctx, "mark");
    CHECK(property_put_direct(ctx, type, atom, js_int32(2), JS_PROP_C_W_E) == 0);
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, type);
}

static void delete_direct(void)
{
    JSValue type = global("Kind");
    JSAtom atom = JS_NewAtom(ctx, "mark");
    property_delete_keeping_slots(ctx, JS_VALUE_GET_OBJ(type), atom);
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, type);
}

#define KIND "globalThis.Kind = class { static mark = 1; }; globalThis.one = new Kind(); globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t ? t.mark : 'other'; } }; globalThis.ask = () => looksAt.f(one, Kind);"
#define ABOVE "globalThis.Kind = class {}; Kind.prototype.mark = 1; globalThis.one = new Kind(); globalThis.looksAt = { f(v, t) { return v instanceof t ? t.prototype.mark : 'other'; } }; globalThis.ask = () => looksAt.f(one, Kind);"
#define UNUSED "globalThis.Kind = class {}; Kind.prototype.mark = 1; globalThis.one = {}; globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : t.prototype.mark; } }; globalThis.ask = () => looksAt.f(one, Kind);"
#define NAMES "globalThis.Kind = class { static mark = 1; }; globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null || !t.mark ? 'none' : 'late' in t; } }; globalThis.one = new Kind(); globalThis.ask = () => looksAt.f(one, Kind);"
#define THING(how) how " globalThis.looksAt = { f(v) { return Object.getPrototypeOf(v) !== null && v instanceof Thing; } }; globalThis.one = []; globalThis.ask = () => looksAt.f(Array.prototype.concat);"

static const Case cases[] = {
    { "a class gets a name", NAMES, "false", "Kind.late = 1;", "true" },
    { "a class loses a name", KIND, "1", "delete Kind.mark;", "undefined" },
    { "a value becomes a getter", KIND, "1", "Object.defineProperty(Kind, 'mark', { get() { return 2; } });", "2" },
    { "a class gets something else above it", NAMES, "false", "Object.setPrototypeOf(Kind, { late: 1 });", "true" },
    { "Reflect.set", KIND, "1", "Reflect.set(Kind, 'mark', 2);", "2" },
    { "a write from C", KIND, "1", NULL, "2", set_from_c },
    { "a definition with the same attributes", KIND, "1", "Object.defineProperty(Kind, 'mark', { value: 2 });", "2" },
    { "a definition from C on what is above", ABOVE, "1", "Object.defineProperty(Kind.prototype, 'mark', { value: 2 });", "2" },
    { "a global name", THING("globalThis.Thing = Function;"), "true", "Thing = Map;", "false" },
    { "Object.assign to the global object", THING("globalThis.Thing = Function;"), "true", "Object.assign(globalThis, { Thing: Map });", "false" },
    { "Object.assign to what no object has above it yet", UNUSED, "1", "Object.assign(Kind.prototype, { mark: 2 });", "2" },
    { "a later `let` hides a global name", THING("globalThis.Thing = Function;"), "true", "let Thing = Map;", "false", .only_once = true },
    { "an ordinary function gets another prototype", "globalThis.Kind = function () {}; globalThis.one = new Kind(); globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t; } }; globalThis.ask = () => looksAt.f(one, Kind);", "true", "Kind.prototype = {};", "false" },
    { "a class above says itself what is an instance", "globalThis.Above = class {}; globalThis.Kind = class extends Above {}; globalThis.one = {}; globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t; } }; globalThis.ask = () => looksAt.f(one, Kind);", "false",
      "Object.defineProperty(Above, Symbol.hasInstance, { value: () => true, configurable: true });", "true" },
    { "a write in the interpreter", KIND, "1", "Kind.mark = 2;", "2" },
    { "a write in the interpreter to what is above", ABOVE, "1", "Kind.prototype.mark = 2;", "2" },
    { "a write in machine code", KIND "globalThis.write = v => { Kind.mark = v; }; for (let i = 0; i < 9; i++) write(1);", "1", "write(2);", "2", .is_translated = true },
    { "a write in machine code that has seen the class before", KIND "globalThis.write = (o, v) => { o.mark = v; };", "1", "for (let i = 0; i < 9; i++) write(Kind, 1); ask(); ask(); ask(); write(Kind, 2);", "2", .is_translated = true },
    { "a new name from a write in machine code", NAMES "globalThis.write = (o, v) => { o.late = v; };", "false", "write(Kind, 1);", "true", .is_translated = true },
    { "a write in machine code by a name in brackets", KIND "globalThis.write = (o, k, v) => { o[k] = v; };", "1", "for (let i = 0; i < 9; i++) write(Kind, 'mark', 1); ask(); ask(); write(Kind, 'mark', 2);", "2", .is_translated = true },
    { "a deletion that keeps the places of the others", KIND, "1", NULL, "undefined", delete_direct },
    { "a slot from Rust", ABOVE, "1", NULL, "2", set_slot },
    { "a direct write from Rust", KIND, "1", NULL, "2", put_direct },
};

static bool says(const char *wanted)
{
    char text[200];
    snprintf(text, sizeof text, "[ask(), ask(), ask(), ask()].map(String).join() === '%s,%s,%s,%s'", wanted, wanted, wanted, wanted);
    return holds(text);
}

/// Each way to change what an answer rests on: the table in front has answered until then, and says the new thing from the next question on.
/// First the function is asked as a method, then by itself, which is a way of its own.
static void every_change_is_told(void)
{
    for (size_t i = 0; i < 2 * countof(cases); i++) {
        const Case *c = &cases[i / 2];
        if (i % 2 && c->only_once)
            continue;
        translate_after(1);
        js(c->setup);
        if (i % 2)
            js("ask = new Function('f', `return ${ask.toString().replace('looksAt.f', 'f')}`)(looksAt.f); undefined");
        int failed = failures;
        CHECK(says(c->before) && says(c->before));
        uint64_t answered = t2_fast_hits, changed = rt->t2_changed;
        CHECK(says(c->before));
        CHECK(t2_fast_hits >= answered + 4 && rt->t2_changed == changed);
        if (!c->is_translated)
            translate_after(0);
        if (c->change_in_c)
            c->change_in_c();
        else
            js(c->change);
        CHECK(!JS_HasException(ctx));
        translate_after(1);
        CHECK(rt->t2_changed > changed);
        CHECK(says(c->after));
        if (failed != failures)
            printf("     %s%s\n", c->name, i % 2 ? ", plain" : "");
        JS_RunGC(rt);
    }
}

static bool is_watched(JSValueConst value) { return JS_VALUE_GET_OBJ(value)->shape->is_watched; }

/// Who is written all the time is not watched any more, so that machine code can learn to write to it. Its answers stay right, and the object
/// is watched again after the next full collection. The first write without any answer has the same effect.
static void what_changes_all_the_time_is_let_go(void)
{
    translate_after(1);
    js("globalThis.Kind = class { static mark = 1; static count = 0; }; globalThis.Other = class { static mark = 5; }; globalThis.one = new Kind();"
       "globalThis.is = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t ? t.mark : 'other'; } }.f; globalThis.ask = () => { const f = is; return f(one, Kind); };"
       "globalThis.askOther = () => { const f = is; return f(one, Other); }; globalThis.counts = n => { for (let i = 0; i < n; i++) Kind.count++; }; undefined");
    JSValue type = global("Kind"), other = global("Other"), is = global("is");
    for (int turn = 0; turn < 2; turn++) {
        uint64_t before = t2_fast_hits;
        CHECK(holds("ask() === 1 && ask() === 1 && ask() === 1 && askOther() === 'other' && askOther() === 'other'") && is_watched(type) && is_watched(other));
        CHECK(t2_fast_hits > before);
        const T2Code *code = JS_VALUE_GET_OBJ(is)->u.func.function_bytecode->t2;
        js("counts(100); undefined");
        CHECK(is_watched(type) && holds("ask() === 1 && ask() === 1"));
        js("counts(5000); undefined");
        CHECK(!is_watched(type) && is_watched(other));
        uint64_t changed = rt->t2_changed, answered = t2_fast_hits;
        js("counts(100); undefined");
        CHECK(rt->t2_changed == changed);
        CHECK(holds("ask() === 1 && ask() === 1 && ask() === 1") && t2_fast_hits == answered && !is_watched(type));
        js("Kind.mark = 2; undefined");
        CHECK(holds("ask() === 2 && ask() === 2"));
        js("for (let i = 0; i < 20; i++) ask(); undefined");
        CHECK(code->look_behind == T2_FRONT_TRIES);
        js("askOther(); undefined");
        CHECK(code->look_behind == 0);
        js("Kind.mark = 1; undefined");
        CHECK(holds("ask() === 1 && askOther() === 'other' && askOther() === 'other' && askOther() === 'other'") && !is_watched(type) && t2_fast_hits > answered);
        t2_forget(rt, false);
    }
    CHECK(holds("ask() === 1 && ask() === 1") && is_watched(type));
    t2_forget(rt, false);
    CHECK(is_watched(type));
    js("counts(1); undefined");
    CHECK(!is_watched(type));
    CHECK(holds("counts(3), Kind.count === 10404"));
    JS_FreeValue(ctx, is);
    JS_FreeValue(ctx, other);
    JS_FreeValue(ctx, type);
}

/// The same for an answer that knows only a value of the object, because that is a prototype, and for one that knows only its layout.
static void an_answer_of_one_kind_is_let_go(void)
{
    static const char *const cases[][4] = {
        { "globalThis.changing = { constructor: 0, mark: 1, count: 0 }; globalThis.one = Object.create(changing); globalThis.is = { f(v) { return Object.getPrototypeOf(v) === null ? 'none' : v.mark; } }.f; globalThis.ask = () => { const f = is; return f(one); };", "changing.mark = 2;", "1", "2" },
        { "globalThis.changing = class { static count = 0; }; globalThis.one = {}; globalThis.is = (held => ({ f(v) { return Object.getPrototypeOf(v) === null ? 'none' : 'late' in held; } }).f)(changing); globalThis.ask = () => { const f = is; return f(one); };", "changing.late = 1;", "false", "true" },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        translate_after(1);
        js(cases[i][0]);
        js("globalThis.counts = n => { for (let i = 0; i < n; i++) changing.count++; }; globalThis.says = v => ask() === v && ask() === v && ask() === v; undefined");
        char before[40], after[40];
        snprintf(before, sizeof before, "says(%s)", cases[i][2]);
        snprintf(after, sizeof after, "says(%s)", cases[i][3]);
        CHECK(holds(before));
        JSValue changing = global("changing");
        CHECK(is_watched(changing));
        js("counts(5000); undefined");
        CHECK(!is_watched(changing) && holds(before));
        js(cases[i][1]);
        CHECK(holds(after));
        JS_FreeValue(ctx, changing);
        t2_forget(rt, false);
    }
}

/// No memory while an object gets its own layout, and the error for it starts a full collection, which takes the table away. The answer is right
/// or there is an error, and afterwards everything goes on.
static void no_memory_for_a_layout(void)
{
    translate_after(1);
    js("globalThis.is = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t ? t.mark : 'other'; } }.f; globalThis.asks = (v, t) => { const f = is; return f(v, t); };"
       "globalThis.kinds = Array.from({ length: 200 }, (_, i) => { const T = class { static mark = i; }; for (let k = 0; k < 40; k++) T['name' + k] = k; return T; }); globalThis.things = kinds.map(T => new T()); asks(things[0], kinds[0]); asks(things[0], kinds[0]); asks(things[0], kinds[0]); undefined");
    JSValue asks = global("asks"), kinds = global("kinds"), things = global("things");
    size_t threshold = JS_GetGCThreshold(rt);
    int failed = 0;
    for (int i = 1; i < 200; i++) {
        JSValue args[2] = { JS_GetPropertyUint32(ctx, things, i), JS_GetPropertyUint32(ctx, kinds, i) };
        JS_SetGCThreshold(rt, 1);
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 40 * i);
        JSValue ret = JS_Call(ctx, asks, JS_UNDEFINED, 2, vc(args));
        JS_SetMemoryLimit(rt, 0);
        JS_SetGCThreshold(rt, threshold);
        if (JS_IsException(ret)) {
            failed++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        } else {
            CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == i);
        }
        for (int k = 0; k < 4; k++) {
            ret = JS_Call(ctx, asks, JS_UNDEFINED, 2, vc(args));
            CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == i);
        }
        JS_FreeValue(ctx, args[0]);
        JS_FreeValue(ctx, args[1]);
    }
    CHECK(failed < 199);
    JS_FreeValue(ctx, asks);
    JS_FreeValue(ctx, kinds);
    JS_FreeValue(ctx, things);
}

/// Rust holds the layout of an object to see whether that changes while it reads by place, and makes other objects with it (`structuredClone`,
/// `new Headers(record)`). It gets the very layout of the object, which is not watched any more, so every change of the object gives it another one.
static void a_layout_that_rust_holds_is_not_watched(void)
{
    static const char *const changes[] = { "Object.defineProperty(above, 'mark', { enumerable: false });", "delete above.other;", "above.late = 1;", "Object.defineProperty(above, 'other', { get: () => 3 });",
        "for (let i = 0; i < 9; i++) delete above['k' + i]; for (let i = 0; i < 9; i++) above['n' + i] = i;", "for (let i = 15; i >= 0; i--) delete above['k' + i]; for (let i = 15; i >= 0; i--) above['k' + i] = i;" };
    for (size_t i = 0; i < countof(changes); i++) {
        translate_after(1);
        js("globalThis.above = { constructor: 0, mark: 1, other: 2 }; for (let i = 0; i < 16; i++) above['k' + i] = i; globalThis.one = Object.create(above); globalThis.looksAt = { f(v) { return Object.getPrototypeOf(v) === null ? 'none' : v.mark; } }; globalThis.ask = () => looksAt.f(one); undefined");
        CHECK(says("1") && says("1"));
        JSValue above = global("above");
        CHECK(is_watched(above));
        uint64_t changed = rt->t2_changed;
        LkValue structure = JSC__JSFinalObject__structure(lk_peek(above));
        uint32_t id = JSC__JSFinalObject__structureID(lk_peek(above));
        CHECK(structure != LK_EMPTY && !is_watched(above) && rt->t2_changed > changed);
        CHECK(JS_VALUE_GET_OBJ(lk_decode(structure))->shape == JS_VALUE_GET_OBJ(above)->shape);
        CHECK(says("1") && !is_watched(above));
        js(changes[i]);
        CHECK(JSC__JSFinalObject__structureID(lk_peek(above)) != id);
        CHECK(JS_VALUE_GET_OBJ(lk_decode(structure))->shape != JS_VALUE_GET_OBJ(above)->shape);
        js("above.mark = 4; undefined");
        CHECK(says("4"));
        JS_FreeValue(ctx, above);
        t2_forget(rt, false);
    }
}

/// Whether any answer in the table in front could still be given.
static bool one_is_left(void)
{
    const T2Looks *looks = t2_look_state(rt)->looks;
    for (int i = 0; looks && i < T2_FAST_SLOTS; i++)
        if (looks->fast[i].func && looks->fast[i].stamp >> 3 == rt->t2_changed >> 3)
            return true;
    return false;
}

/// Runs a script that says itself whether everything is right, in the interpreter and in machine code.
static void run_script(const char *source, const char *name, uint64_t least)
{
    static const uint32_t settings[] = { 0, 1, 2 };
    for (size_t i = 0; i < countof(settings); i++) {
        translate_after(settings[i]);
        js("globalThis.lines = []; globalThis.quiet = true; globalThis.console = { log: (...words) => { lines.push(words.join(' ')); } }; undefined");
        uint64_t answered = t2_fast_hits;
        JSValue ran = JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
        CHECK(!JS_IsException(ran));
        JS_FreeValue(ctx, ran);
        jobs();
        bool is_right = holds("lines.join() === 'every answer is still true'");
        CHECK(is_right);
        if (!is_right)
            js("throw new Error(lines.join('\\n'))");
        CHECK(!settings[i] || t2_fast_hits > answered + least);
    }
    translate_after(1);
}
static void every_way_to_write_is_told(void) { run_script(writes, "writes.js", 1000); }
static void questions_are_told_apart(void) { run_script(apart, "apart.js", 500); }

/// An answer from the table in front takes over the arguments as a call does, also the last count of the first one.
static void an_answer_counts_like_a_call(void)
{
    translate_after(1);
    js("globalThis.Kind = class { static mark = 1; }; globalThis.value = new Kind(); globalThis.is = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : t.mark; } }.f;"
       "globalThis.asks = (v, t) => { const f = is; return f(v, t); }; globalThis.asksNew = () => { const f = is; return f(new Kind(), Kind); }; undefined");
    JSValue asks = global("asks"), args[2] = { global("value"), global("Kind") }, is = global("is"), *all[] = { &args[0], &args[1], &is };
    int counts[countof(all)];
    for (int i = 0; i < 4; i++)
        JS_FreeValue(ctx, JS_Call(ctx, asks, JS_UNDEFINED, 2, vc(args)));
    for (size_t i = 0; i < countof(all); i++)
        counts[i] = JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i]));
    uint64_t answered = t2_fast_hits;
    for (int i = 0; i < 50; i++) {
        JSValue ret = JS_Call(ctx, asks, JS_UNDEFINED, 2, vc(args));
        CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == 1);
    }
    CHECK(t2_fast_hits == answered + 50);
    for (size_t i = 0; i < countof(all); i++)
        CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(*all[i])) == counts[i]);
    CHECK(holds("asksNew() === 1 && asksNew() === 1"));
    JSMemoryUsage before, after;
    JS_ComputeMemoryUsage(rt, &before);
    CHECK(holds("asksNew() === 1 && asksNew() === 1"));
    JS_ComputeMemoryUsage(rt, &after);
    CHECK(after.obj_count == before.obj_count);
    for (size_t i = 0; i < countof(all); i++)
        JS_FreeValue(ctx, *all[i]);
    JS_FreeValue(ctx, asks);
}

static int left_at_the_end = -1;
static void at_the_end(JSRuntime *of, JSValueConst value) { left_at_the_end = one_is_left(); }

/// Nothing of an answer that is let go of can be given any more, from the first moment on: what dies with it may ask questions.
/// Only the answers hold the class at the end, and nothing is written before they go.
static void what_is_let_go_is_not_given(void)
{
    static JSClassID class_id;
    static const JSClassDef watcher = { "Watcher", .finalizer = at_the_end };
    JS_NewClassID(rt, &class_id);
    JS_NewClass(rt, class_id, &watcher);
    for (int all = 0; all < 2; all++) {
        translate_after(1);
        js("globalThis.asks = (o, v, t) => o.f(v, t); undefined");
        static const char source[] = "(() => { const Kind = class { static mark = 1; }; delete Kind.prototype.constructor; return [{ f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : t.mark; } }, {}, Kind]; })()";
        JSValue asks = global("asks"), made = JS_Eval(ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL);

        JSValue args[3];
        for (int i = 0; i < 3; i++)
            args[i] = JS_GetPropertyUint32(ctx, made, i);
        JS_DefinePropertyValueStr(ctx, args[2], "watcher", JS_NewObjectClass(ctx, class_id), JS_PROP_C_W_E);
        uint64_t answered = t2_fast_hits;
        for (int i = 0; i < 9; i++) {
            JSValue ret = JS_Call(ctx, asks, JS_UNDEFINED, 3, vc(args));
            CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == 1);
        }
        CHECK(t2_fast_hits >= answered + 4);
        JS_FreeValue(ctx, made);
        for (int i = 0; i < 3; i++)
            JS_FreeValue(ctx, args[i]);
        JS_FreeValue(ctx, asks);
        CHECK(one_is_left());
        left_at_the_end = -1;
        if (all) {
            t2_forget(rt, false);
        } else {
            T2Looks *looks = t2_look_state(rt)->looks;
            for (uint32_t slot = 0; slot < T2_LOOK_SLOTS; slot++)
                while (looks->slots[slot])
                    t2_drop_answer(rt, looks, &looks->slots[slot]);
        }
        CHECK(!one_is_left());
        CHECK(left_at_the_end == 0);
        JS_RunGC(rt);
    }
}

/// The one place of `world.ask` that asks, or NULL.
static T2Question *the_place(void)
{
    const T2Code *code = JS_VALUE_GET_OBJ(lk_decode(js("world.ask")))->u.func.function_bytecode->t2;
    return code && code->question_count == 1 ? &t2_questions_of(code)[0] : NULL;
}

/// A place that never knows an answer would be right all the same, because it calls the function then. So it is counted how often it answers itself.
static void a_place_answers_itself(void)
{
    translate_after(8);
    js("globalThis.world = (() => { class A {} class B extends A {} class C {} class D {} var is = (value, type) => value instanceof type, Class = A;"
       "  const values = [new B(), new C(), undefined, new D(), null, new A(), Object.create(null)], first = value => is(value, Class), ask = value => { if (is(value, Class)) return 1; return 0; };"
       "  const many = (f, ...values) => { let n = 0; for (let i = 0; i < 100; i++) for (const value of values) n += f(value); return n; }; many(first, values[0], values[1]);"
       "  return { A, B, C, D, values, ask, many, set is(f) { is = f; }, set Class(c) { Class = c; } }; })(); undefined");
    CHECK(holds("world.many(world.ask, world.values[0]) === 100"));
    T2Question *q = the_place();
    CHECK(q && q->func && q->stamp == rt->t2_changed && q->hits >= 85);
    if (!q)
        return;
    CHECK(holds("world.values.slice(0, 6).map(value => world.many(world.ask, value)).join() === '100,0,0,0,0,100'"));
    uint64_t answered = t2_place_hits;
    CHECK(holds("world.many(world.ask, ...world.values.slice(0, 6)) === 200") && t2_place_hits == answered + 600 && !q->fruitless && !q->waits);
    CHECK(holds("world.many(world.ask, ...world.values, 5, 'text') === 200") && t2_place_hits >= answered + 1100);

    JS_RunGC(rt);
    CHECK(!q->func && !q->second && q->stamp == T2_NO_STAMP && !q->kinds[0][0] && !q->kinds[0][1]);
    CHECK(holds("world.many(world.ask, world.values[1]) === 0") && q->func && q->hits >= 85 && q->kinds[0][0] && !q->kinds[0][1]);

    uint64_t stamp = q->stamp;
    CHECK(holds("Object.setPrototypeOf(world.C.prototype, world.A.prototype); world.many(world.ask, world.values[1]) === 100"));
    CHECK(q->stamp > stamp && q->hits >= 85 && !q->kinds[0][0] && q->kinds[0][1]);
    CHECK(holds("world.Class = world.D; world.many(world.ask, world.values[1]) === 0 && world.many(world.ask, world.values[3]) === 100") && q->hits >= 85);
    CHECK(holds("world.is = (value, type) => 'text'; world.many(world.ask, world.values[1]) === 100") && q->hits >= 85);
    CHECK(holds("world.is = (value, type) => value instanceof type; world.many(world.ask, world.values[1]) === 0 && world.many(world.ask, world.values[3]) === 100"));

    js("delete globalThis.world");
    translate_after(1);
}

/// A place that learns nothing hardly tries any more, so that it costs little, and learns all the same when there is something to learn. In a second
/// listing the small functions here would stand in place of their calls, and nobody would ask the place.
static void a_place_waits(void)
{
    translate_after(8);
    js("globalThis.world = (() => { const kinds = Array.from({ length: 9 }, () => class {}), values = kinds.map(Kind => new Kind()), one = (value, type) => value instanceof type, other = (value, type) => value instanceof type;"
       "  var is = one, Class = kinds[0]; const first = value => is(value, Class), ask = value => { if (is(value, Class)) return 1; return 0; };"
       "  const many = (f, ...values) => { let n = 0; for (let i = 0; i < 100; i++) for (const value of values) n += f(value); return n; }; many(first, values[0], values[1]);"
       "  return { values, ask, many, turns: () => { let n = 0; for (let i = 0; i < 100; i++) { is = i & 1 ? one : other; n += ask(values[0]); } is = one; return n; } }; })(); undefined");
    CHECK(holds("world.many(world.ask, world.values[0]) === 100"));
    T2Question *q = the_place();
    CHECK(q && q->func && !q->fruitless && !q->waits);
    if (!q)
        goto done;
    CHECK(holds("world.many(world.ask, 0.5) === 0") && q->fruitless == 7 && q->waits == 27);
    uint64_t answered = t2_place_hits;
    CHECK(holds("world.many(world.ask, world.values[1]) === 0") && t2_place_hits == answered + 72 && !q->fruitless && !q->waits);

    CHECK(holds("world.values.map(value => world.many(world.ask, value)).join() === '100,0,0,0,0,0,0,0,0'"));
    for (int i = 0; i < T2_KINDS; i++)
        CHECK(q->kinds[i][0]);
    CHECK(holds("world.many(world.ask, ...world.values) === 100") && q->fruitless > 7);

    JS_RunGC(rt);
    CHECK(!q->func);
    CHECK(holds("world.many(world.ask, world.values[0]) === 100") && !q->fruitless);
    CHECK(holds("world.turns() === 100") && q->fruitless >= 6);
done:
    js("delete globalThis.world");
    translate_after(1);
}

/// An object that looks like nothing has the kind of others that do not. So a runtime with one teaches its places nothing.
static void nothing_has_no_kind(void)
{
    JSValue nothing = JS_NewObject(ctx);
    bool before = rt->t2_sees_nothing;

    translate_after(8);
    js("globalThis.world = (() => { class A {} var is = (value, type) => typeof value === 'object' && value instanceof type, Class = Object; const first = value => is(value, Class);"
       "  const ask = value => { if (is(value, Class)) return 1; return 0; }, many = (f, value) => { let n = 0; for (let i = 0; i < 100; i++) n += f(value); return n; };"
       "  many(first, {}); many(first, 5); return { ask, many }; })(); undefined");
    CHECK(holds("world.many(world.ask, {}) === 100") && the_place() && the_place()->hits >= 85);
    JS_SetIsHTMLDDA(ctx, nothing);
    JS_SetPropertyStr(ctx, ctx->global_obj, "nothing", nothing);
    CHECK(holds("world.many(world.ask, nothing) === 0 && world.many(world.ask, {}) === 100 && world.many(world.ask, nothing) === 0"));
    CHECK(the_place() && the_place()->hits == 0);
    js("delete globalThis.nothing; delete globalThis.world");
    rt->t2_sees_nothing = before;
    translate_after(1);
}
#endif

#ifdef LOKMA_JIT
/// An object without a `constructor` of its own is not watched, so a copy of it still shares its layout. Its answers are right all the same.
static void a_plain_object_keeps_its_layout(void)
{
    translate_after(1);
    js("globalThis.plain = { mark: 1, other: 2 }; globalThis.one = Object.create(plain); globalThis.looksAt = { f(v) { return Object.getPrototypeOf(v) === null ? 'none' : v.mark; } }; globalThis.ask = () => looksAt.f(one); undefined");
    CHECK(holds("ask() === 1 && ask() === 1 && ask() === 1"));
    js("globalThis.copy = { ...plain }; undefined");
    JSValue plain = global("plain"), copy = global("copy");
    CHECK(!is_watched(plain) && JS_VALUE_GET_OBJ(plain)->shape == JS_VALUE_GET_OBJ(copy)->shape);
    CHECK(holds("(plain.mark = 3, ask() === 3) && (delete plain.mark, ask() === undefined) && (plain.mark = 4, ask() === 4) && ask() === 4"));
    JS_FreeValue(ctx, plain);
    JS_FreeValue(ctx, copy);
}

/// Machine code that has learned to write to an object must not write to it unseen once it is watched: not the first time, and not the second time after
/// it was let go of because it changed all the time. What was learned counts the layout, so the watched one is another.
static void warm_writes_meet_a_second_watch(void)
{
    translate_after(1);
    js("globalThis.Kind = class { static mark = 0; static count = 0; }; globalThis.one = new Kind(); globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v instanceof t ? t.mark : 'other'; } };"
       "globalThis.ask = () => looksAt.f(one, Kind); globalThis.set = v => { Kind.mark = v; }; globalThis.counts = n => { for (let i = 0; i < n; i++) Kind.count++; }; undefined");
    JSValue type = global("Kind");
    for (int turn = 0; turn < 4; turn++) {
        js("for (let i = 0; i < 300; i++) set(i); undefined");
        CHECK(holds("ask() === 299 && ask() === 299 && ask() === 299") && is_watched(type));
        for (int i = 0; i < 5; i++)
            CHECK(holds("(set(7), ask() === 7) && ask() === 7 && (set(8), ask() === 8) && ask() === 8"));
        js("counts(5000); undefined");
        CHECK(!is_watched(type));
        CHECK(holds("(set(9), ask() === 9) && ask() === 9 && (set(299), ask() === 299)"));
        t2_forget(rt, false);
    }
    JS_FreeValue(ctx, type);
}

/// A name more for a large prototype between two questions copies no layout. The next full collection is as far away as in a program.
static void a_large_one_is_watched_where_it_stands(void)
{
    enum { TURNS = 200 };
    translate_after(1);
    js("globalThis.Large = class { static mark = 1; }; Large.prototype.mark = 1; for (let i = 0; i < 3000; i++) Large.prototype['k' + i] = i; globalThis.one = new Large();"
       "globalThis.looksAt = { f(v, t) { return Object.getPrototypeOf(v) === null ? 'none' : v.mark === t.mark; } }; globalThis.ask = () => looksAt.f(one, Large); globalThis.next = 0; undefined");
    JSValue type = global("Large"), large = JS_GetPropertyStr(ctx, type, "prototype");
    size_t threshold = JS_GetGCThreshold(rt);
    JS_SetGCThreshold(rt, rt->malloc_state.malloc_size + (8 << 20));
    const JSShape *last = JS_VALUE_GET_OBJ(large)->shape;
    int watched = 0;
    uint64_t copied = 0;
    for (int i = 0; i < TURNS; i++) {
        js("Large.prototype['n' + next++] = 1; undefined");
        CHECK(says("true"));
        const JSShape *now = JS_VALUE_GET_OBJ(large)->shape;
        copied += now != last ? now->prop_count : 0;
        last = now;
        watched += now->is_watched;
    }
    CHECK(copied < 20000);
    CHECK(watched == TURNS);
    CHECK(holds("(Large.prototype.mark = 2, ask() === false) && (Large.mark = 2, ask() === true) && (delete Large.prototype.mark, ask() === false)"));
    JS_SetGCThreshold(rt, threshold);
    JS_FreeValue(ctx, large);
    JS_FreeValue(ctx, type);
}

/// `{ ...object }` takes the layout of a large object as a whole, and puts it into the table of layouts before, where others find it. A watched one
/// belongs to its object alone, so it stays out of the table and the copy gets its names one by one. First an object whose names can all be copied,
/// then the `prototype` of a class, whose methods a copy leaves out.
static void a_copy_takes_no_watched_layout(void)
{
    static const char *const kinds[] = {
        "globalThis.Kind = function () {}; Kind.prototype = { constructor: Kind }; for (let i = 0; i < 200; i++) Kind.prototype['m' + i] = i; undefined",
        "globalThis.Kind = Function('return class { static a = 1; get m7() { return 7; } ' + Array.from({ length: 200 }, (_, i) => 'x' + i + '() {} ').join('') + '}')(); Object.defineProperty(Kind.prototype, 'm7', { value: 7, writable: true, configurable: true }); undefined",
    };
    for (size_t i = 0; i < countof(kinds); i++) {
        translate_after(1);
        js(kinds[i]);
        js("globalThis.one = new Kind(); globalThis.looksAt = { f(v) { return Object.getPrototypeOf(v) === null ? 'none' : v.m7; } }; globalThis.ask = () => looksAt.f(one); undefined");
        JSValue type = global("Kind"), above = JS_GetPropertyStr(ctx, type, "prototype");
        CHECK(holds("ask() === 7 && ask() === 7 && ask() === 7"));
        for (int turn = 0; turn < 3; turn++) {
            CHECK(is_watched(above));
            js("globalThis.copy = { ...Kind.prototype }; undefined");
            JSValue copy = global("copy");
            CHECK(is_watched(above) && !JS_VALUE_GET_OBJ(above)->shape->is_hashed && !is_watched(copy) && JS_VALUE_GET_OBJ(copy)->shape != JS_VALUE_GET_OBJ(above)->shape);
            JS_FreeValue(ctx, copy);
            CHECK(holds(i ? "Object.keys(copy).length === 0" : "Object.keys(copy).length === 201 && copy.m7 === 7"));
            CHECK(holds("copy.more = 1, delete copy.more, copy.m7 = 'copied', Kind.prototype.m7 = 8, ask() === 8 && ask() === 8 && copy.m7 === 'copied'"));
            CHECK(holds("Kind.prototype.m7 = 7, ask() === 7 && ask() === 7 && ask() === 7"));
        }
        JS_FreeValue(ctx, above);
        JS_FreeValue(ctx, type);
        js("for (const name of ['copy', 'one', 'looksAt', 'ask', 'Kind']) delete globalThis[name]; undefined");
    }
}
#endif

RUN_TESTS(
#ifdef LOKMA_JIT
    { "every change is told", every_change_is_told },
    { "every way to write is told", every_way_to_write_is_told },
    { "questions are told apart", questions_are_told_apart },
    { "an answer counts like a call", an_answer_counts_like_a_call },
    { "what changes all the time is let go", what_changes_all_the_time_is_let_go },
    { "an answer of one kind is let go", an_answer_of_one_kind_is_let_go },
    { "no memory for a layout", no_memory_for_a_layout },
    { "a layout that Rust holds is not watched", a_layout_that_rust_holds_is_not_watched },
    { "what is let go is not given", what_is_let_go_is_not_given },
    { "a plain object keeps its layout", a_plain_object_keeps_its_layout },
    { "warm writes meet a second watch", warm_writes_meet_a_second_watch },
    { "a large one is watched where it stands", a_large_one_is_watched_where_it_stands },
    { "a copy takes no watched layout", a_copy_takes_no_watched_layout },
    { "a place answers itself", a_place_answers_itself },
    { "a place waits", a_place_waits },
    { "nothing has no kind", nothing_has_no_kind },
#endif
    )
