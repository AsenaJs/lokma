#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

typedef struct Program {
    const char *source;
    /// Holds in the same context, after the program has ended and its garbage is gone.
    const char *question;
} Program;

static const Program programs[] = {
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, s); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { [s]: 1 }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, () => s); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, Object(s)); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, [new Map([[s, s]]), new Set([s]), Promise.resolve(s), new Proxy({}, { s })]); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); function* g(a) { const b = a; yield b; yield b; } const i = g(s); i.next(); m.set(s, i); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); async function f(a) { const b = a; await new Promise((r) => { m.set(s, r); }); return b; } f(s); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const a = Symbol('a'), b = Symbol('b'), c = Symbol('c'); m.set(a, { b }); m.set(b, { c }); m.set(c, { a }); globalThis.w = [a, b, c].map((x) => new WeakRef(x)); }",
        "w.every((x) => x.deref() === undefined)" },
    { "globalThis.m = new WeakMap(); globalThis.a = Symbol('a'); { const b = Symbol('b'); m.set(a, { b }); m.set(b, { a, x: 7 }); }",
        "m.get(m.get(a).b).x === 7 && m.get(m.get(a).b).a === a" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s, x: 7 }); globalThis.h = { [s]: 1 }; }",
        "m.get(Object.getOwnPropertySymbols(h)[0]).x === 7" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s, x: 7 }); globalThis.h = { s: 1 }; h.s = s; }",
        "m.get(h.s).x === 7" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s, x: 7 }); globalThis.h = () => s; }",
        "m.get(h()).x === 7" },
    { "{ const a = new WeakMap(), b = new WeakMap(), s = Symbol('s'), t = Symbol('t'); a.set(s, { b, t }); b.set(t, { a, s }); globalThis.w = [a, b, s, t].map((x) => new WeakRef(x)); }",
        "w.every((x) => x.deref() === undefined)" },
    { "{ const m = new WeakMap(); m.set(Symbol.iterator, m); globalThis.w = new WeakRef(m); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); m.set(Symbol.iterator, { x: 7 }); m.set({}, 1); m.set(Symbol.toStringTag, { y: 8, m }); globalThis.o = {}; m.set(o, 5);",
        "m.get(Symbol.iterator).x === 7 && m.get(Symbol.toStringTag).y === 8 && m.get(o) === 5" },
    { "{ const m = new WeakMap(); m.set(Symbol.iterator, m); }",
        "true" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s }); m.delete(s); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s }); m.set(s, 5); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, 5); m.set(s, { s }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.getOrInsert(s, { s }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.getOrInsertComputed(s, (k) => { m.set(k, 1); return { k }; }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); globalThis.n = new WeakSet(); { const s = Symbol('s'); n.add(s); m.set(s, { s }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); globalThis.s = Symbol('s'); { const n = new WeakMap(); n.set(s, { s }); m.set(s, { s, x: 7 }); }",
        "m.get(s).x === 7" },
    { "globalThis.m = new WeakMap(); globalThis.c = []; globalThis.r = new FinalizationRegistry((x) => c.push(x)); { const s = Symbol('s'); m.set(s, { s }); r.register(s, 'gone', s); }",
        "c.length === 1 && c[0] === 'gone'" },
    { "globalThis.m = new WeakMap(); globalThis.c = []; globalThis.r = new FinalizationRegistry((x) => c.push(x)); { const s = Symbol('s'), t = Symbol('t'); m.set(s, { s }); m.set(t, { t, x: 7 }); r.register(s, t); }",
        "c.length === 1 && m.get(c[0]).x === 7" },
    { "globalThis.m = new WeakMap(); globalThis.c = []; globalThis.cb = (x) => c.push(x); { const s = Symbol('s'), t = Symbol('t'), r = new FinalizationRegistry(cb); m.set(s, { s, r }); m.set(t, { t, s, x: 7 }); r.register(s, t); }",
        "c.every((x) => m.get(x)?.x === 7)" },
    { "globalThis.m = new WeakMap(); globalThis.c = []; globalThis.cb = (x) => c.push(x); { const s = Symbol('s'), t = Symbol('t'), r = new FinalizationRegistry(cb); m.set(t, { t, s, x: 7 }); m.set(s, { s, r }); r.register(s, t); }",
        "c.every((x) => m.get(x)?.x === 7)" },
    { "globalThis.m = new WeakMap(); { const o = {}, s = Symbol('s'); m.set(o, { s }); m.set(s, { o }); globalThis.w = [new WeakRef(o), new WeakRef(s)]; }",
        "w.every((x) => x.deref() === undefined)" },
    { "globalThis.m = new WeakMap(); { let s = Symbol('s'); for (let i = 0; i < 20000; i++) { const t = Symbol('t'); m.set(s, { t }); if (!i) globalThis.w = new WeakRef(s); s = t; } }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); m.set(s, { s, n: Symbol.for('n') }); } let e = 0; try { m.set(Symbol.for('x'), 1); } catch (x) { e = x.name === 'TypeError'; } globalThis.e = e",
        "e === true" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('s'); class A { #p = s; q() { return this.#p; } } m.set(s, new A()); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); (() => { const s = Symbol('s'); const f = (o) => o[s]; const o = { [s]: 1 }; let n = 0; for (let i = 0; i < 20000; i++) n += f(o); m.set(s, { f, o }); globalThis.w = new WeakRef(s); })()",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); (() => { const s = Symbol('s'); class A { [s]() { return 1; } } let n = 0; const a = new A(); for (let i = 0; i < 20000; i++) n += a[s](); m.set(s, a); globalThis.w = new WeakRef(s); })()",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); globalThis.n = new WeakMap(); { const s = Symbol('s'); m.set(s, { s, n }); n.set(s, { s, m }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.r = new FinalizationRegistry(() => {}); { const s = Symbol('s'); r.register(s, { s }); globalThis.w = new WeakRef(s); }",
        "typeof w.deref() === 'symbol'" },
    { "globalThis.r = new FinalizationRegistry(() => {}); globalThis.o = {}; { const s = Symbol('s'); r.register(o, 1, s); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.s = new WeakSet(); { const a = Symbol('a'); s.add(a); globalThis.w = new WeakRef(a); }",
        "w.deref() === undefined" },
    { "{ const m = new WeakMap(), o = {}; m.set(o, 1); m.set(globalThis, 2); m.set(Symbol.iterator, m); globalThis.w = new WeakRef(m); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); globalThis.c = []; globalThis.cb = (x) => c.push(x); { const s = Symbol('s'), t = Symbol('t'); m.set(s, 1); m.set(t, { t, x: 7 }); const r = new FinalizationRegistry(cb); r.register(s, t); m.set(s, { s, r }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined && c.every((x) => m.get(x)?.x === 7)" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('n' + m); m.set(s, { name: s.description }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.c = []; globalThis.f = new FinalizationRegistry((x) => c.push(x)); { const s = Symbol('n' + f); f.register(s, s.description); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined && c.join() === 'n[object FinalizationRegistry]'" },
    { "globalThis.m = new WeakMap(); { const t = 'n' + m, s = Symbol(t); m.set(s, { t }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const long = 'n'.repeat(9000) + m, s = Symbol(long); m.set(s, [long, long.slice(2), s.description.slice(2), s.description + '', String(s), s.toString()]); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('\\u0416' + m); m.set(s, { [s.description]: 1, [s]() {}, names: [{ [s]: () => 1 }[s].name, { [s]: class {} }[s].name] }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
    { "globalThis.m = new WeakMap(); { const s = Symbol('n' + m); let e; try { s + ''; } catch (x) { e = x; } let g; try { null[s]; } catch (x) { g = x; } m.set(s, { e, g, keys: Object.entries(Object.getOwnPropertyDescriptors({ [s]: 1 })) }); globalThis.w = new WeakRef(s); }",
        "w.deref() === undefined" },
};

static bool run(JSContext *of, const char *source, JSValue *result)
{
    *result = JS_Eval(of, source, strlen(source), "program.js", JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsException(*result))
        return true;
    JS_FreeValue(of, JS_GetException(of));
    return false;
}

static void collect_and_run_jobs(JSRuntime *of)
{
    for (int round = 0; round < 3; round++) {
        JSContext *job;
        JS_RunGC(of);
        while (JS_ExecutePendingJob(of, &job) > 0)
            ;
    }
}

/// The maps come from a context of their own with `is_foreign`. Returns how many objects are left when the contexts have ended, or -1 if the
/// question does not hold.
static int64_t left_by(const Program *program, bool is_foreign)
{
    JSRuntime *own = JS_NewRuntime();
    JSContext *of = JS_NewContext(own), *other = is_foreign ? JS_NewContext(own) : NULL;
    JSValue global = JS_GetGlobalObject(of), result;
    if (other) {
        JSValue from = JS_GetGlobalObject(other);
        JS_SetPropertyStr(of, global, "WeakMap", JS_GetPropertyStr(other, from, "WeakMap"));
        JS_FreeValue(other, from);
    }
    JS_FreeValue(of, global);
    bool is_right = run(of, program->source, &result);
    JS_FreeValue(of, result);
    collect_and_run_jobs(own);
    is_right &= run(of, program->question, &result) && JS_ToBool(of, result) == 1;
    JS_FreeValue(of, result);
    if (other)
        JS_FreeContext(other);
    JS_FreeContext(of);
    JS_RunGC(own);
    int64_t left = 0;
    struct list_head *el;
    list_for_each(el, &own->gc_obj_list)
        left++;
    if (left == 0)
        JS_FreeRuntime(own);
    return is_right ? left : -1;
}

static void a_runtime_gives_everything_back(void)
{
    for (size_t i = 0; i < countof(programs); i++) {
        for (int is_foreign = 0; is_foreign < 2; is_foreign++) {
            int64_t left = left_by(&programs[i], is_foreign);
            if (left)
                printf("     %lld left, two contexts: %d: %s\n", (long long)left, is_foreign, programs[i].source);
            CHECK(left == 0);
        }
    }
}

/// Young garbage goes with a small collection, and what an old map has for a symbol that is still held stays.
static void a_small_collection_finds_it_too(void)
{
    js("globalThis.m = new WeakMap(); globalThis.kept = Symbol('kept'); m.set(kept, { kept, x: 7 }); undefined");
    collect();
    js("{ const s = Symbol('s'); m.set(s, { s, kept }); globalThis.w = new WeakRef(s); } undefined");
    js_collect_young(rt);
    CHECK(holds("w.deref() === undefined && m.get(kept).x === 7"));
    js("{ const s = Symbol('s'); m.set(s, { s, kept }); m.set(kept, { s, x: 8 }); globalThis.w = new WeakRef(s); } undefined");
    for (int i = 0; i < 4; i++)
        js_collect_young(rt);
    CHECK(holds("typeof w.deref() === 'symbol' && m.get(kept).x === 8 && m.get(w.deref()).kept === kept"));
    js("delete globalThis.kept; undefined");
    collect();
    CHECK(holds("w.deref() === undefined"));
    js("delete globalThis.m; delete globalThis.w; undefined");
}

/// What stands for a symbol is there as long as the symbol is a key, and no longer.
static void nothing_stays_behind_for_a_symbol(void)
{
    size_t before = rt->key_symbol_count;
    js("globalThis.m = new WeakMap(); globalThis.n = new WeakMap(); globalThis.s = Symbol('s'); m.set(s, 1); m.set(s, 2); n.set(s, { s }); m.set(Symbol.iterator, 1); undefined");
    CHECK(rt->key_symbol_count == before + 1);
    js("m.delete(s); undefined");
    CHECK(rt->key_symbol_count == before + 1);
    js("n.delete(s); undefined");
    CHECK(rt->key_symbol_count == before);
    js("m.set(s, 1); undefined");
    js("m = n = undefined; undefined");
    collect();
    CHECK(rt->key_symbol_count == before);
    js("delete globalThis.m; delete globalThis.n; delete globalThis.s; undefined");
}

/// A long chain, in which each value holds the next key, goes without a deep call.
static void a_long_chain_goes(void)
{
    js("globalThis.m = new WeakMap(); globalThis.first = Symbol('first'); { let s = first; for (let i = 0; i < 20000; i++) { const t = Symbol('t'); m.set(s, { t }); s = t; } m.set(s, { first }); globalThis.w = new WeakRef(s); } undefined");
    collect();
    CHECK(holds("typeof w.deref() === 'symbol'"));
    js("delete globalThis.first; undefined");
    collect();
    CHECK(holds("w.deref() === undefined"));
    js("delete globalThis.m; delete globalThis.w; undefined");
}

RUN_TESTS(
    { "a runtime gives everything back", a_runtime_gives_everything_back },
    { "a small collection finds it too", a_small_collection_finds_it_too },
    { "nothing stays behind for a symbol", nothing_stays_behind_for_a_symbol },
    { "a long chain goes", a_long_chain_goes })
