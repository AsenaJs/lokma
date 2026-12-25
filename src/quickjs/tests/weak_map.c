#include "harness.h"

/// A value of a WeakMap lives while the map and the key are both reached, and no longer: js_mark_weak_values() and js_weak_map_mark().
void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

enum { EACH = 50 };

typedef struct Form {
    const char *name;
    /// `watch(object)` watches an object, `keep(object)` holds it until the end.
    const char *make;
    int alive;
} Form;

static const Form forms[] = {
    { "the value holds the map, the key lives", "const key = keep({}); return () => { const m = new WeakMap(); m.set(key, { m }); watch(m); }", 0 },
    { "a closure in the value holds the map, the key lives", "const key = keep({}); return () => { const m = new WeakMap(); m.set(key, () => m); watch(m); }", 0 },
    { "the map is its own value, the key lives", "const key = keep({}); return () => { const m = new WeakMap(); m.set(key, m); watch(m); }", 0 },
    { "what hangs on the value goes with it", "const key = keep({}); return () => { const m = new WeakMap(), far = { list: [1] }; m.set(key, { m, near: { far } }); watch(far); }", 0 },
    { "the map is its own key", "return () => { const m = new WeakMap(); m.set(m, { m }); watch(m); }", 0 },
    { "the map is its own key and lives", "return () => { const m = keep(new WeakMap()), v = {}; m.set(m, v); watch(v); }", EACH },
    { "three maps hold each other through their values, one key lives", "const key = keep({}); return () => { const a = new WeakMap(), b = new WeakMap(), c = new WeakMap(); a.set(key, { b }); b.set(key, { c }); c.set(key, { a }); watch(a); watch(b); watch(c); }", 0 },
    { "the same, and one of the maps lives", "const key = keep({}); return () => { const a = keep(new WeakMap()), b = new WeakMap(), c = new WeakMap(); a.set(key, { b }); b.set(key, { c }); c.set(key, { a }); watch(c); }", EACH },
    { "each value is the key of the next map, the maps live", "const a = keep(new WeakMap()), b = keep(new WeakMap()), c = keep(new WeakMap()); return () => { const x = {}, y = {}, z = {}; a.set(x, y); b.set(y, z); c.set(z, x); watch(x); watch(y); watch(z); }", 0 },
    { "the same, and the first key lives", "const a = keep(new WeakMap()), b = keep(new WeakMap()), c = keep(new WeakMap()); return () => { const x = keep({}), y = {}, z = {}; a.set(x, y); b.set(y, z); c.set(z, x); watch(z); }", EACH },
    { "the same, the maps older than the keys and the other way round", "const maps = [], late = []; return i => { const x = keep({}), y = {}, z = {}, m = i % 2 ? maps.pop() ?? new WeakMap() : new WeakMap(); maps.push(m); keep(m); m.set(x, y); m.set(y, z); watch(z); }", EACH },
    { "the map is held by its key, the key lives", "return () => { const m = new WeakMap(), key = keep({ m }), v = { m, key }; m.set(key, v); watch(v); }", EACH },
    { "the map is held by its key, nobody holds the key", "return () => { const m = new WeakMap(), key = { m }; m.set(key, { m, key }); watch(m); }", 0 },
    { "the map is reached only through the value of another map", "const outer = keep(new WeakMap()), key = keep({}); return () => { const k = keep({}), inner = new WeakMap(), v = { inner }; outer.set(k, { inner }); inner.set(key, v); watch(v); }", EACH },
    { "a dead map beside a living one on the same key", "const m = keep(new WeakMap()); return () => { const key = keep({}), dead = new WeakMap(), v = {}; dead.set(key, { dead, v }); m.set(key, 1); watch(v); }", 0 },
    { "an entry that was deleted", "const m = keep(new WeakMap()); return () => { const key = keep({}), v = { key }; m.set(key, v); m.delete(key); watch(v); }", 0 },
    { "an entry that was written twice", "const m = keep(new WeakMap()); return () => { const key = keep({}), first = { key }, second = { key }; m.set(key, first); m.set(key, second); watch(first); }", 0 },
    { "the last value of an entry that was written twice", "const m = keep(new WeakMap()); return () => { const key = keep({}), first = { key }, second = { key }; m.set(key, first); m.set(key, second); watch(second); }", EACH },
    { "a set whose member holds it", "return () => { const s = new WeakSet(), o = { s }; s.add(o); watch(s); }", 0 },
};

static void begin_a_form(const Form *form)
{
    char text[4096];
    snprintf(text, sizeof(text),
        "globalThis.kept = []; globalThis.refs = []; globalThis.keep = o => (kept.push(o), o); globalThis.watch = o => { refs.push(new WeakRef(o)); };"
        "{ const make = (() => { %s })(); for (let i = 0; i < %d; i++) make(i); } undefined", form->make, EACH);
    js(text);
}

static int number_of(const char *source)
{
    JSValue value = JS_Eval(ctx, source, strlen(source), "number.js", JS_EVAL_TYPE_GLOBAL);
    int number = JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : -1;
    JS_FreeValue(ctx, value);
    return number;
}

static void check_a_form(const Form *form, const char *when)
{
    int alive = number_of("refs.filter(r => r.deref() !== undefined).length"), watched = number_of("refs.length");
    CHECK(watched >= EACH);
    if (alive != (form->alive ? watched : 0))
        printf("%s, %s: %d of %d are alive\n", form->name, when, alive, watched);
    CHECK(alive == (form->alive ? watched : 0));
}

static void one_collection_finds_all_of_it(void)
{
    for (size_t i = 0; i < countof(forms); i++) {
        begin_a_form(&forms[i]);
        collect();
        check_a_form(&forms[i], "after one collection");
        collect();
        check_a_form(&forms[i], "after two");
    }
}

/// Small collections see only a part of map, key and value. They may leave garbage, but nothing that lives may go, and one collection of everything finds the rest.
static void small_collections_lose_nothing(void)
{
    for (size_t i = 0; i < countof(forms); i++) {
        begin_a_form(&forms[i]);
        for (int k = 0; k < 4; k++) {
            js_collect_young(rt);
            if (forms[i].alive)
                check_a_form(&forms[i], "after a small collection");
        }
        collect();
        check_a_form(&forms[i], "after small ones and one of everything");
    }
}

/// Map, key and value come in turns, with small collections between them, so each is old while another is young.
static void old_and_young_ones_together(void)
{
    static const char *const orders[] = { "mkv", "mvk", "kmv", "kvm", "vmk", "vkm" };
    for (size_t i = 0; i < countof(orders); i++)
        for (int lives = 0; lives < 2; lives++) {
            js("globalThis.m = globalThis.k = globalThis.v = null; undefined");
            for (const char *at = orders[i]; *at; at++) {
                js(*at == 'm' ? "m = Array.from({ length: 50 }, () => new WeakMap()); undefined" : *at == 'k' ? "k = Array.from({ length: 50 }, () => ({})); undefined" : "v = Array.from({ length: 50 }, () => ({})); undefined");
                js_collect_young(rt);
                js_collect_young(rt);
            }
            js("for (let i = 0; i < 50; i++) { v[i].m = m[i]; m[i].set(k[i], v[i]); } globalThis.refs = v.map(o => new WeakRef(o)); v = null; undefined");
            if (!lives)
                js("m = null; undefined");
            js_collect_young(rt);
            js_collect_young(rt);
            if (lives)
                CHECK(holds("refs.every(r => r.deref() !== undefined) && k.every((key, i) => m[i].get(key) === refs[i].deref())"));
            collect();
            CHECK(holds(lives ? "refs.every(r => r.deref() !== undefined) && k.every((key, i) => m[i].get(key) === refs[i].deref())" : "refs.every(r => r.deref() === undefined)"));
        }
    js("m = k = v = refs = null; undefined");
    collect();
}

/// The list of a key stays whole, in both directions, whoever leaves it.
static void the_records_of_a_key_know_their_place(void)
{
    js("globalThis.key = {}; globalThis.maps = Array.from({ length: 30 }, () => new WeakMap()); globalThis.refs = []; for (const m of maps) { m.set(key, {}); refs.push(new WeakRef(key)); } undefined");
    static const char *const leave[] = { "undefined", "maps[7].delete(key); undefined", "maps.splice(3, 5); undefined", "refs.splice(0, 9); undefined", "maps[0].delete(key); maps.at(-1).delete(key); undefined", "maps.length = 0; undefined", "refs.length = 0; undefined" };
    for (size_t i = 0; i < countof(leave); i++) {
        js(leave[i]);
        collect();
        JSValue global = JS_GetGlobalObject(ctx), key = JS_GetPropertyStr(ctx, global, "key");
        JS_FreeValue(ctx, global);
        JSWeakRefRecord **back = &JS_VALUE_GET_OBJ(key)->first_weak_ref;
        for (JSWeakRefRecord *wr = *back; wr; back = &wr->next_weak_ref, wr = wr->next_weak_ref) {
            CHECK(wr->back == back);
            CHECK(wr->kind != JS_WEAK_REF_KIND_MAP || wr->u.map_record->weak == wr);
        }
        CHECK(i + 1 < countof(leave) || !JS_VALUE_GET_OBJ(key)->first_weak_ref);
        JS_FreeValue(ctx, key);
    }
    js("delete globalThis.key; delete globalThis.maps; delete globalThis.refs; undefined");
}

/// A realm goes in the same collection as the map that it made.
static void a_map_of_a_realm_that_goes(void)
{
    js("globalThis.key = {}; globalThis.refs = []; undefined");
    for (int i = 0; i < 3; i++) {
        JSContext *other = JS_NewContext(rt);
        CHECK(other != NULL);
        JSValue global = JS_GetGlobalObject(other), mine = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(other, global, "outer", mine);
        const char *source = "{ const m = new WeakMap(); m.set(outer.key, { m, all: globalThis }); outer.refs.push(new outer.WeakRef(m)); } undefined";
        JSValue made = JS_Eval(other, source, strlen(source), "realm.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(!JS_IsException(made));
        JS_FreeValue(other, global);
        JS_FreeContext(other);
        collect();
        CHECK(holds("refs.length > 0 && refs.every(r => r.deref() === undefined)"));
    }
    js("delete globalThis.key; delete globalThis.refs; undefined");
}

static void end(void)
{
    js("delete globalThis.kept; delete globalThis.refs; delete globalThis.keep; delete globalThis.watch; undefined");
    collect();
}

RUN_TESTS({ "one collection finds all of it", one_collection_finds_all_of_it },
    { "small collections lose nothing", small_collections_lose_nothing },
    { "old and young ones together", old_and_young_ones_together },
    { "the records of a key know their place", the_records_of_a_key_know_their_place },
    { "a map of a realm that goes", a_map_of_a_realm_that_goes },
    { "end", end })
