#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

typedef enum Last { DO_NOTHING, FREE_ANOTHER, MAKE_OBJECTS, COLLECT, COLLECT_YOUNG } Last;

/// An object of the host whose finalizer does something, and notes what it saw.
typedef struct Mortal {
    Last last;
    JSValue held;
    int number;
} Mortal;

static JSClassID mortal_class;
static int order[64], died;
static bool saw_itself_listed, saw_another_phase;

static bool is_listed(JSRuntime *of, const JSGCObjectHeader *object)
{
    struct list_head *el;
    list_for_each(el, &of->gc_obj_list)
        if (list_entry(el, JSGCObjectHeader, link) == object)
            return true;
    list_for_each(el, &of->gc_zero_ref_count_list)
        if (list_entry(el, JSGCObjectHeader, link) == object)
            return true;
    return false;
}

static void mortal_finalizer(JSRuntime *of, JSValueConst value)
{
    Mortal *mortal = JS_GetOpaque(value, mortal_class);
    saw_itself_listed |= is_listed(of, JS_VALUE_GET_PTR(value));
    saw_another_phase |= of->gc_phase != JS_GC_PHASE_DECREF;
    order[died++ % countof(order)] = mortal->number;
    JS_FreeValueRT(of, mortal->held);
    switch (mortal->last) {
    case DO_NOTHING:
    case FREE_ANOTHER:
        break;
    case MAKE_OBJECTS:
        for (int i = 0; i < 1000; i++)
            JS_FreeValueRT(of, JS_NewObject(ctx));
        break;
    case COLLECT:
        JS_RunGC(of);
        break;
    case COLLECT_YOUNG:
        js_collect_young(of);
        break;
    }
    free(mortal);
}

static JSValue new_mortal(Last last, int number, JSValue held)
{
    if (!mortal_class) {
        JS_NewClassID(rt, &mortal_class);
        JS_NewClass(rt, mortal_class, &(JSClassDef){ .class_name = "Mortal", .finalizer = mortal_finalizer });
    }
    JSValue value = JS_NewObjectProtoClass(ctx, JS_NULL, mortal_class);
    Mortal *mortal = malloc(sizeof(*mortal));
    *mortal = (Mortal){ last, held, number };
    JS_SetOpaque(value, mortal);
    return value;
}

static void begin(void)
{
    died = 0;
    saw_itself_listed = saw_another_phase = false;
}

static bool is_quiet(void)
{
    return rt->gc_phase == JS_GC_PHASE_NONE && list_empty(&rt->gc_zero_ref_count_list);
}

/// This is what fails if the object goes through the list of the dead, or stays in the list of all objects while it dies.
static void the_first_one_stands_in_no_list(void)
{
    begin();
    JS_FreeValue(ctx, new_mortal(DO_NOTHING, 1, JS_UNDEFINED));
    CHECK(died == 1 && !saw_itself_listed && !saw_another_phase && is_quiet());
}

static void a_finalizer_that_collects(void)
{
    static const Last lasts[] = { MAKE_OBJECTS, COLLECT, COLLECT_YOUNG };
    for (size_t i = 0; i < countof(lasts); i++) {
        begin();
        JSValue cycle = lk_dup(js("(() => { const a = {}, b = { a }; a.b = b; return a })()"));
        JS_FreeValue(ctx, cycle);
        JS_FreeValue(ctx, new_mortal(lasts[i], 1, JS_UNDEFINED));
        CHECK(died == 1 && is_quiet());
        CHECK(holds("[{ a: 1 }, [2]].length === 2"));
    }
}

/// The dead that wait for their turn hold others. A collection in between leaves that to them, and does not free the one
/// whose finalizer is running either.
static void a_collection_leaves_the_waiting_alone(void)
{
    static const Last lasts[] = { COLLECT, COLLECT_YOUNG };
    for (size_t i = 0; i < countof(lasts); i++) {
        begin();
        JSValue list = JS_NewArray(ctx);
        for (int j = 0; j < 3; j++)
            JS_SetPropertyUint32(ctx, list, j, new_mortal(lasts[i], j + 2, JS_UNDEFINED));
        JS_FreeValue(ctx, new_mortal(lasts[i], 1, list));
        CHECK(died == 4 && !saw_another_phase && is_quiet());
    }
}

/// The first one, then what dies with it, the last one first, and none before the finalizer that let go of it is over.
static void the_order_of_the_dead(void)
{
    begin();
    JSValue list = JS_NewArray(ctx);
    for (int i = 0; i < 3; i++)
        JS_SetPropertyUint32(ctx, list, i, new_mortal(DO_NOTHING, i + 2, new_mortal(DO_NOTHING, i + 12, JS_UNDEFINED)));
    JS_FreeValue(ctx, new_mortal(FREE_ANOTHER, 1, list));
    static const int expected[] = { 1, 4, 14, 3, 13, 2, 12 };
    CHECK(died == countof(expected) && memcmp(order, expected, sizeof(expected)) == 0 && is_quiet());
}

/// A build that collects at each birth walks over all that are there, so its chain is short.
#ifdef FORCE_GC_AT_MALLOC
enum { CHAIN = 1000 };
#else
enum { CHAIN = 300000 };
#endif

static void a_long_chain_needs_no_stack(void)
{
    begin();
    size_t before = rt->malloc_state.malloc_count;
    JSValue chain = JS_UNDEFINED;
    for (int i = 0; i < CHAIN; i++) {
        JSValue next = i % 3 == 0 ? JS_NewArray(ctx) : JS_NewObject(ctx);
        if (i % 3 == 0)
            JS_SetPropertyUint32(ctx, next, 0, chain);
        else
            JS_SetPropertyStr(ctx, next, "next", chain);
        chain = next;
    }
    JS_FreeValue(ctx, chain);
    CHECK(is_quiet());
    CHECK(rt->malloc_state.malloc_count <= before + 16);
}

static JSValue answers_nothing(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_UNDEFINED;
}

static void every_kind_of_property_dies(void)
{
    begin();
    JSValue object = JS_NewObject(ctx);
    JSAtom name = JS_NewAtom(ctx, "getter");
    JS_SetPropertyStr(ctx, object, "value", new_mortal(DO_NOTHING, 1, JS_UNDEFINED));
    JSValue getter = JS_NewCFunction(ctx, answers_nothing, "getter", 0);
    JS_SetPropertyStr(ctx, getter, "mortal", new_mortal(DO_NOTHING, 2, JS_UNDEFINED));
    JS_DefinePropertyGetSet(ctx, object, name, getter, JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, name);
    JS_SetPropertyStr(ctx, object, "text", JS_NewString(ctx, "some text"));
    JS_FreeValue(ctx, object);
    CHECK(died == 2 && is_quiet());
    CHECK(holds("var made = 0; for (let i = 0; i < 2000; i++) { const f = function () { return i }; f.x = [f.name, i, { i }]; made += f().valueOf() === f.x[1] } made === 2000"));
    CHECK(holds("var gone = (function* () { const o = { a: [1, { b: 2 }] }; yield o; })(); gone.next(); gone = null; true"));
}

static bool has_other_kinds(const char *source)
{
    return JS_VALUE_GET_OBJ(lk_decode(js(source)))->shape->has_other_kinds;
}

/// A shape says whether all of its properties are and always were values, and only then its objects die without a look at each kind. Each way in
/// which a property becomes something else has to tell the shape, and the one that has been told passes it on.
static void a_shape_knows_what_kinds_it_has(void)
{
    static const struct { const char *source; bool has; } objects[] = {
        { "({ a: 1, b: [] })", false }, { "[1, 2]", false }, { "(() => 1)", false }, { "new (class { x = 1; #y = 2 })", false }, { "Object.freeze({ a: 1, b: 2 })", false },
        { "(() => { const o = { a: 1, b: 2 }; delete o.a; return o })()", false }, { "Object.defineProperty({ a: 1 }, 'a', { enumerable: false })", false },
        { "({ get a() { return 1 } })", true }, { "({ a: 1, set b(v) {} })", true }, { "Object.defineProperty({ a: 1 }, 'a', { get() {} })", true },
        { "Object.defineProperty({ a: 1 }, 'b', { get() {} })", true }, { "(() => { const o = { get a() { return 1 } }; delete o.a; o.b = 1; return o })()", true },
        { "Object.defineProperty(Object.defineProperty({ a: 1 }, 'a', { get() {}, configurable: true }), 'a', { value: 2 })", true },
        { "(() => { const o = {}; for (let i = 0; i < 40; i++) o['k' + i] = i; o.__defineGetter__('k7', () => 1); for (let i = 0; i < 30; i++) delete o['k' + i]; return o })()", true },
        { "Object.assign(Object.create({}, { a: { get() {}, enumerable: true } }), { b: 1 })", true }, { "(function f() {})", true },
        { "Object.getOwnPropertyDescriptor({ get a() {} }, 'a')", false }, { "globalThis", true },
    };
    for (size_t i = 0; i < countof(objects); i++)
        if (has_other_kinds(objects[i].source) != objects[i].has)
            CHECK(!objects[i].source);
    js("globalThis.f = function () {}; f.prototype; undefined");
    CHECK(has_other_kinds("f"));
    js("delete globalThis.f");
}

/// Whatever a property of another kind holds goes with its object, on both ways: the first that dies, and one that dies with another.
static void other_kinds_let_go_of_what_they_hold(void)
{
    js("globalThis.kinds = i => { const big = { i }, o = { v: big, get a() { return big }, set a(v) { big.v = v } }; o.__defineGetter__('v', () => big); const p = Object.defineProperty({ held: o }, 'late', { get: () => o, configurable: true });"
       "Object.defineProperty(p, 'late', { value: [big, o] }); return { first: p, f: function () { return big }, g: function* () { yield big }, date: new Date(i), map: new Map([[big, o]]) } }; undefined");
    int64_t left[4];
    static const char *const turns[] = { "for (let i = 0; i < 500; i++) kinds(i)", "for (let i = 0; i < 500; i++) kinds(i)", "for (let i = 0; i < 005; i++) kinds(i)", "for (let i = 0; i < 500; i++) kinds(i)" };
    for (int i = 0; i < 4; i++) {
        int64_t blocks = rt->malloc_state.malloc_count;
        js(turns[i]);
        collect();
        left[i] = rt->malloc_state.malloc_count - blocks;
    }
    CHECK(left[2] == left[3]);
    js("delete globalThis.kinds");
}

static void pass_mortal(JSValue mortal)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "mortal", mortal);
    JS_FreeValue(ctx, global);
}

/// Whoever lets go of a value may still point to it while the value dies: a map whose record gets another value, a small collection, and a weak key
/// whose value waits. So a finalizer that asks for a collection there gets none.
static void a_finalizer_collects_behind_what_dies(void)
{
    static const Last lasts[] = { MAKE_OBJECTS, COLLECT, COLLECT_YOUNG };
    for (size_t i = 0; i < countof(lasts); i++) {
        js("globalThis.key = {}; globalThis.weak = new WeakMap(); for (let i = 0; i < 9; i++) { const o = { i }; weak.set(o, [o]); } globalThis.map = new Map(); undefined");
        for (int round = 0; round < 2; round++) {
            begin();
            pass_mortal(new_mortal(lasts[i], 1, JS_UNDEFINED));
            js("weak.set(key, mortal); mortal = 0; for (let i = 0; i < 9; i++) { const o = { i }; weak.set(o, [o]); } undefined");
            CHECK(died == 0);
            js(round ? "weak.set(key, 1); undefined" : "key = {}; undefined");
            CHECK(died == 1 && is_quiet());
            pass_mortal(new_mortal(lasts[i], 1, JS_UNDEFINED));
            js("map.set(key, mortal); mortal = 0; map.set(key, 1); undefined");
            CHECK(died == 2 && is_quiet());
        }
        js("globalThis.kept = []; for (let i = 0; i < 40; i++) { const a = { i }, b = { a, c: [i] }; a.b = b; kept.push(a); } undefined");
        for (int round = 0; round < 6; round++) {
            begin();
            for (int j = 0; j < 5; j++) {
                pass_mortal(new_mortal(lasts[i], j, JS_UNDEFINED));
                js("{ const o = { mortal, p: [] }; o.p.push(o); weak.set(o, { o }); } mortal = 0; undefined");
            }
            js("kept.length -= 6; undefined");
            if (round % 2)
                collect();
            else
                js_collect_young(rt);
            CHECK(died == 5 && is_quiet());
        }
        js("delete globalThis.key; delete globalThis.weak; delete globalThis.map; delete globalThis.kept; delete globalThis.mortal; undefined");
    }
}

/// Also where the host has switched automatic collections off: it is the host that has asked.
static void a_collection_that_was_refused_comes_later(void)
{
    static const size_t thresholds[] = { SIZE_MAX, (size_t)1 << 30 };
    size_t threshold = JS_GetGCThreshold(rt);
    for (size_t i = 0; i < countof(thresholds); i++) {
        JS_SetGCThreshold(rt, thresholds[i]);
        js("{ const o = {}; o.o = o; globalThis.gone = new WeakRef(o); } undefined");
        js("({}); undefined");
#ifndef FORCE_GC_AT_MALLOC
        CHECK(holds("gone.deref() !== undefined"));
#endif
        begin();
        JS_FreeValue(ctx, new_mortal(COLLECT, 1, JS_UNDEFINED));
        CHECK(died == 1 && is_quiet() && rt->collection_waits);
        js("({}); undefined");
        CHECK(!rt->collection_waits && holds("gone.deref() === undefined"));
        CHECK((JS_GetGCThreshold(rt) == SIZE_MAX) == (thresholds[i] == SIZE_MAX));
    }
    JS_SetGCThreshold(rt, threshold);
    js("delete globalThis.gone; undefined");
}

static void makes_cycles(JSRuntime *of, JSValueConst value)
{
    js("for (let i = 0; i < 20000; i++) { const o = { i }; o.o = o; } undefined");
}

/// Memory that only grows inside of finalizers is looked at as soon as they are over.
static void what_finalizers_make_is_collected_behind_them(void)
{
    static JSClassID maker;
    JS_NewClassID(rt, &maker);
    JS_NewClass(rt, maker, &(JSClassDef){ .class_name = "Maker", .finalizer = makes_cycles });
    size_t threshold = JS_GetGCThreshold(rt), most = 0;
    collect();
    size_t before = rt->malloc_state.malloc_size;
    JS_SetGCThreshold(rt, before + ((size_t)1 << 18));
    for (int i = 0; i < 20; i++) {
        JS_FreeValue(ctx, JS_NewObjectProtoClass(ctx, JS_NULL, maker));
        CHECK(rt->malloc_state.malloc_size > before + ((size_t)1 << 20));
        js("({}); undefined");
        most = max_int64(most, rt->malloc_state.malloc_size);
    }
    CHECK(most < before + ((size_t)1 << 20));
    JS_SetGCThreshold(rt, threshold);
}

RUN_TESTS(
    { "a finalizer collects behind what dies", a_finalizer_collects_behind_what_dies },
    { "a collection that was refused comes later", a_collection_that_was_refused_comes_later },
    { "what finalizers make is collected behind them", what_finalizers_make_is_collected_behind_them },
    { "the first one stands in no list", the_first_one_stands_in_no_list },
    { "a finalizer that collects", a_finalizer_that_collects },
    { "a collection leaves the waiting alone", a_collection_leaves_the_waiting_alone },
    { "the order of the dead", the_order_of_the_dead },
    { "a long chain needs no stack", a_long_chain_needs_no_stack },
    { "every kind of property dies", every_kind_of_property_dies },
    { "a shape knows what kinds it has", a_shape_knows_what_kinds_it_has },
    { "other kinds let go of what they hold", other_kinds_let_go_of_what_they_hold })
