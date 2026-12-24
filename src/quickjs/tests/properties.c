#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSObject *made_by(const char *code, JSValue *keep)
{
    *keep = lk_dup(js(code));
    return JS_VALUE_GET_OBJ(*keep);
}

/// The room of the block that holds the properties, in properties.
static size_t room_of(JSObject *p)
{
    if (js_props_are_inside(p))
        return (js_malloc_usable_size_rt(rt, p) - JS_PROPS_AT) / sizeof(JSProperty);
    return js_malloc_usable_size_rt(rt, p->prop) / sizeof(JSProperty);
}

static void new_objects_hold_their_properties(void)
{
    static const char *const kinds[] = { "({})", "[]", "[1, 2, 3]", "(() => 1)", "new Map", "new Date(0)", "/a/", "(function () { return arguments })()" };
    for (size_t i = 0; i < countof(kinds); i++) {
        JSValue value;
        JSObject *p = made_by(kinds[i], &value);
        CHECK(js_props_are_inside(p) && room_of(p) >= p->shape->prop_size);
        JS_FreeValue(ctx, value);
    }
}

static void one_block_for_an_object(void)
{
    JS_FreeValue(ctx, JS_NewObject(ctx));
    size_t before = rt->malloc_state.malloc_count;
    JSValue object = JS_NewObject(ctx), list = JS_NewArray(ctx);
    CHECK(rt->malloc_state.malloc_count == before + 2);
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, list);
    CHECK(rt->malloc_state.malloc_count == before);
}

static void an_object_that_outgrows_its_block(void)
{
    char name[8];
    JSValue object = JS_NewObject(ctx);
    JSObject *p = JS_VALUE_GET_OBJ(object);
    int moved_at = -1;
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof(name), "p%d", i);
        JS_SetPropertyStr(ctx, object, name, JS_NewString(ctx, name));
        if (moved_at < 0 && !js_props_are_inside(p))
            moved_at = i;
        CHECK(room_of(p) >= p->shape->prop_size && p->shape->prop_size >= p->shape->prop_count);
    }
    CHECK(moved_at == JS_PROP_INITIAL_SIZE);
    give("object", lk_own(ctx, object));
    CHECK(holds("Object.keys(object).length === 40 && Object.entries(object).every(([k, v], i) => k === v && k === 'p' + i)"));
    CHECK(holds("for (let i = 0; i < 40; i++) if (i % 5) delete object['p' + i]; Object.keys(object).join() === 'p0,p5,p10,p15,p20,p25,p30,p35' && object.p35 === 'p35'"));
    CHECK(room_of(p) >= p->shape->prop_size);
}

static void many_properties_have_a_block_of_their_own(void)
{
    JSValue object = JS_NewObjectProtoClassAlloc(ctx, JS_NULL, JS_CLASS_OBJECT, JS_PROPS_INSIDE_MAX + 1);
    CHECK(!js_props_are_inside(JS_VALUE_GET_OBJ(object)));
    JS_FreeValue(ctx, object);
    object = JS_NewObjectProtoClassAlloc(ctx, JS_NULL, JS_CLASS_OBJECT, JS_PROPS_INSIDE_MAX);
    CHECK(js_props_are_inside(JS_VALUE_GET_OBJ(object)) && room_of(JS_VALUE_GET_OBJ(object)) >= JS_PROPS_INSIDE_MAX);
    JS_FreeValue(ctx, object);
}

/// The shape shrinks while the properties stay where they are, and then grows again.
static void an_object_that_is_emptied_and_filled(void)
{
    JSValue object = JS_NewObjectProtoClassAlloc(ctx, JS_NULL, JS_CLASS_OBJECT, JS_PROPS_INSIDE_MAX);
    JSObject *p = JS_VALUE_GET_OBJ(object);
    char name[16];
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < JS_PROPS_INSIDE_MAX; i++) {
            snprintf(name, sizeof(name), "old%d_%d", round, i);
            JS_SetPropertyStr(ctx, object, name, JS_NewString(ctx, name));
        }
        CHECK(js_props_are_inside(p) == (round == 0));
        JS_RunGC(rt);
        for (int i = 0; i < JS_PROPS_INSIDE_MAX; i++) {
            snprintf(name, sizeof(name), "old%d_%d", round, i);
            JSAtom atom = JS_NewAtom(ctx, name);
            CHECK(JS_DeleteProperty(ctx, object, atom, 0) == 1);
            JS_FreeAtom(ctx, atom);
        }
        CHECK(p->shape->prop_size < JS_PROPS_INSIDE_MAX && js_props_are_inside(p) == (round == 0));
        JS_RunGC(rt);
        for (int i = 0; i < 12; i++) {
            snprintf(name, sizeof(name), "new%d", i);
            JS_SetPropertyStr(ctx, object, name, JS_NewString(ctx, name));
            JS_RunGC(rt);
            CHECK(room_of(p) >= p->shape->prop_size);
        }
        CHECK(!js_props_are_inside(p));
        for (int i = 0; i < 12; i++) {
            snprintf(name, sizeof(name), "new%d", i);
            JSValue value = JS_GetPropertyStr(ctx, object, name);
            const char *text = JS_ToCString(ctx, value);
            CHECK(text && strcmp(text, name) == 0);
            JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, value);
            JSAtom atom = JS_NewAtom(ctx, name);
            JS_DeleteProperty(ctx, object, atom, 0);
            JS_FreeAtom(ctx, atom);
        }
    }
    JS_FreeValue(ctx, object);
}

static void every_way_to_change_an_object(void)
{
    CHECK(holds(
        "var lines = [];"
        "for (let round = 0; round < 60; round++) {"
        " const o = {}, seen = [];"
        " for (let k = 0; k < 12; k++) {"
        "  o['k' + (k * 7 + round) % 13] = k;"
        "  if (k % 3 === 2) delete o['k' + (k * 5 + round) % 13];"
        "  seen.push(Object.keys(o).length);"
        " }"
        " const copy = { ...o, z: round }, frozen = Object.freeze({ a: 1, b: 2, c: 3, ...copy });"
        " Object.defineProperty(copy, 'g', { get() { return this.z + 1 }, enumerable: true, configurable: true });"
        " Object.setPrototypeOf(copy, { inherited: round });"
        " const again = { ...copy }, assigned = Object.assign({ q: 1 }, copy);"
        " lines.push([...seen, copy.inherited, again.g, assigned.g, Object.keys(frozen).length, Object.values(copy).join()].join());"
        "}"
        "var small = lines.length === 60 && lines.every((line, round) => line.includes(',' + round + ',' + (round + 1) + ',' + (round + 1) + ','));"
        "small"));
    CHECK(holds("class P { constructor(i) { this.a = i; if (i & 1) this.b = i; if (i & 2) { this.c = i; this.d = i; this.e = i; } } }"
                "var right = true;"
                "for (let i = 0; i < 3000; i++) { const p = new P(i); right &&= Object.values(p).every(v => v === i) && Object.keys(p).length === 1 + (i & 1) + (i & 2 ? 3 : 0) }"
                "right"));
    CHECK(holds("var held = [], cycles = 0;"
                "for (let i = 0; i < 5000; i++) { const a = { i }, b = { a, x: 1, y: 2 }; a.b = b; a.f = () => b; if (i % 100 === 0) held.push(a) }"
                "held.every((a, n) => a.f().a.i === n * 100 && a.b.y === 2)"));
}

/// The next birth collects again.
static void collect_at_the_next_birth(JSRuntime *runtime, bool is_done)
{
    if (is_done)
        runtime->malloc_gc_threshold = 0;
}

/// Every room from nothing to enough, with a collection at each birth: the call throws or answers, and the prototype keeps the references that it had. The long list of arguments leaves room for the error, but not for the list.
static void nothing_is_left_when_memory_runs_out(void)
{
    static const char *const works[] = {
        "(p => ({ x: 1, __proto__: p }))",
        "(p => (() => p).bind(p, 1))",
        "((list, p) => (() => p).bind(p, ...list)).bind(null, new Array(100).fill(1))",
        "(p => { const f = () => p; Object.setPrototypeOf(f, p); return Function.prototype.bind.call(f, p, 1); })",
    };
    for (size_t i = 0; i < countof(works); i++) {
        JSValue work = JS_Eval(ctx, works[i], strlen(works[i]), "work.js", JS_EVAL_TYPE_GLOBAL), prototype = JS_NewObject(ctx);
        int refused = 0, given = 0, references = 0;
        size_t threshold = rt->malloc_gc_threshold;
        JS_SetCollectionHook(rt, collect_at_the_next_birth);
        rt->malloc_gc_threshold = 0;
        for (int room = -7; room < 14000; room += room < 3000 ? 7 : 97) {
            if (room >= 0)
                JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
            JSValue result = JS_Call(ctx, work, JS_UNDEFINED, 1, &prototype);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(result)) {
                JS_FreeValue(ctx, JS_GetException(ctx));
                refused++;
            } else {
                JS_FreeValue(ctx, result);
                given++;
            }
            JS_RunGC(rt);
            if (room < 0)
                references = JS_REF_COUNT(JS_VALUE_GET_OBJ(prototype));
        }
        JS_SetCollectionHook(rt, NULL);
        rt->malloc_gc_threshold = threshold;
        CHECK(refused > 0 && given > 1);
        CHECK(JS_REF_COUNT(JS_VALUE_GET_OBJ(prototype)) == references);
        JS_FreeValue(ctx, prototype);
        JS_FreeValue(ctx, work);
    }
}

RUN_TESTS(
    { "new objects hold their properties", new_objects_hold_their_properties },
    { "one block for an object", one_block_for_an_object },
    { "an object that outgrows its block", an_object_that_outgrows_its_block },
    { "many properties have a block of their own", many_properties_have_a_block_of_their_own },
    { "an object that is emptied and filled", an_object_that_is_emptied_and_filled },
    { "every way to change an object", every_way_to_change_an_object },
    { "nothing is left when memory runs out", nothing_is_left_when_memory_runs_out })
