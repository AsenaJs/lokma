#include "harness.h"
#include "../glue/heap_snapshot.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

size_t Bun__Feature__heap_snapshot;

static LkValue strong;
static size_t strong_count;

LkValue *lk_strong_values(JSRuntime *engine, size_t *count)
{
    LkValue *values = malloc(2 * sizeof(LkValue));
    values[0] = strong;
    values[1] = LK_TRUE;
    *count = strong_count;
    return values;
}

size_t JSC__VM__runGC(JSRuntime *engine, bool sync)
{
    JS_RunGC(engine);
    return 0;
}

static const char *const reader =
    "globalThis.read = () => {"
    "  const s = globalThis.shot = snapshot(), className = new Map, label = new Map, out = new Map, from = new Map, reason = new Map;"
    "  for (let i = 0; i < s.nodes.length; i += 7) className.set(s.nodes[i], s.nodeClassNames[s.nodes[i + 2]]), label.set(s.nodes[i], s.labels[s.nodes[i + 4]]);"
    "  for (let i = 0; i < s.edges.length; i += 4) out.has(s.edges[i]) ? out.get(s.edges[i]).push(s.edges[i + 1]) : out.set(s.edges[i], [s.edges[i + 1]]);"
    "  for (let i = 0; i < s.roots.length; i += 3) reason.set(s.roots[i], s.labels[s.roots[i + 1]]);"
    "  const queue = [...reason.keys()], reached = new Set(queue);"
    "  for (const id of queue) for (const next of out.get(id) ?? []) if (!reached.has(next)) reached.add(next), queue.push(next);"
    "  const of = name => [...className].filter(([, n]) => n === name).map(([id]) => id);"
    "  return { className, label, out, reason, reached, of };"
    "}";

static void install(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "snapshot", lk_new_host_function(ctx, "snapshot", 1, lk_heap_snapshot, false));
    JS_FreeValue(ctx, global);
    js(reader);
}

static void names_an_ordinary_object_by_its_constructor(void)
{
    install();
    js("globalThis.Tree = class Tree {}, globalThis.trees = [new Tree, new Tree], globalThis.bare = Object.create(null)");
    js("globalThis.heap = read()");
    CHECK(holds("heap.of('Tree').length === 2 && heap.of('Object').length > 2 && shot.nodeClassNames.filter(name => name === 'Tree').length === 1"));
    CHECK(holds("(() => { const local = new Tree; local.leaf = new class Leaf {}; const { of, reason, reached } = read();"
                " return local && of('Tree').length === 3 && of('Leaf').length === 1 && !reached.has(of('Leaf')[0]) })()"));
    CHECK(holds("delete globalThis.trees && delete globalThis.bare && delete globalThis.heap"));
}

static void has_the_form_of_javascriptcore(void)
{
    install();
    js("globalThis.heap = read()");
    CHECK(holds("Object.keys(shot).join() === 'version,type,nodes,nodeClassNames,edges,edgeTypes,edgeNames,roots,labels'"));
    CHECK(holds("shot.version === 3 && shot.type === 'GCDebugging' && shot.edgeTypes.join() === 'Internal,Property'"));
    CHECK(holds("shot.nodes.length % 7 === 0 && shot.edges.length % 4 === 0 && shot.roots.length % 3 === 0"));
    CHECK(holds("shot.nodes.slice(0, 7).join() === '0,0,0,0,0,0x0,0x0' && heap.className.get(0) === '<root>'"));
    CHECK(holds("heap.className.size === shot.nodes.length / 7 && heap.of('Shape').length > 10"));
    CHECK(holds("shot.nodes.filter((v, i) => i % 7 === 2 && v === shot.nodeClassNames.indexOf('Context')).length === 1"));
    CHECK(holds("[...heap.className.values(), ...heap.label.values()].every(text => typeof text === 'string')"));
    CHECK(holds("heap.out.get(0).length === heap.reason.size && heap.out.get(0).every(id => heap.reason.has(id))"));
    CHECK(holds("shot.nodes.every((value, i) => i < 7 || i % 7 !== 1 || value > 0) && shot.nodes.every((value, i) => i % 7 < 5 || BigInt(value) >= 0n)"));
    CHECK(holds("shot.nodeClassNames.indexOf('Function') === shot.nodes[shot.nodes.findIndex((v, i) => i % 7 === 0 && heap.className.get(v) === 'Function') + 2]"));
    js("const one = String(Math.random()); globalThis.holders = [{ sharedName: one }, { sharedName: one }, { sharedName: String(Math.random()) }]; heap = read()");
    CHECK(holds("shot.edges.filter((v, i) => i % 4 === 3 && shot.edgeTypes[shot.edges[i - 1]] === 'Property' && shot.edgeNames[v] === 'sharedName').length === 3"));
    CHECK(holds("new Set(shot.edges.filter((v, i) => i % 4 === 1 && shot.edgeTypes[shot.edges[i + 1]] === 'Property' && shot.edgeNames[shot.edges[i + 2]] === 'sharedName')).size === 2"));
    js("const rope = 'a'.repeat(9000) + 'b'.repeat(9000); globalThis.ropes = [{ ropeName: rope }]; rope.charCodeAt(1); ropes.push({ ropeName: rope }); heap = read()");
    CHECK(holds("new Set(shot.edges.filter((v, i) => i % 4 === 1 && shot.edgeTypes[shot.edges[i + 1]] === 'Property' && shot.edgeNames[shot.edges[i + 2]] === 'ropeName')).size === 1"));
}

static void counts_every_snapshot(void)
{
    size_t before = Bun__Feature__heap_snapshot;
    js("read(); 0");
    CHECK(Bun__Feature__heap_snapshot == before + 1);
    CHECK(!lk_heap_snapshot_is_kept(rt));
    HeapSnapshot heap;
    heap_snapshot_walk(rt, &heap);
    CHECK(lk_heap_snapshot_is_kept(rt));
    heap_snapshot_free(rt, &heap);
    CHECK(!lk_heap_snapshot_is_kept(rt));
}

static void follows_what_holds_a_cell(void)
{
    js("globalThis.held = { inner: new Map([[1, new WeakMap]]) }; globalThis.heap = read(); 0");
    CHECK(holds("heap.of('WeakMap').length === 1 && heap.of('Map').some(map => heap.out.get(map)?.includes(heap.of('WeakMap')[0]))"));
    the_stack_holds_nothing();
    CHECK(holds("heap.reached.size === heap.className.size - 1 && !heap.reason.has(heap.of('WeakMap')[0])"));
    the_stack_holds_again();
    js("held = undefined; globalThis.heap = read(); 0");
    CHECK(holds("heap.of('WeakMap').length === 0"));
}

/// A symbol that is a key of a weak map stands in the snapshot, with what the map has for it.
static void a_symbol_holds_what_a_weak_map_has_for_it(void)
{
    js("globalThis.map = new WeakMap; globalThis.held = { key: Symbol('key') }; map.set(held.key, new Map([[1, held.key]])); globalThis.heap = read(); 0");
    CHECK(holds("heap.of('Symbol').length === 1 && !heap.reason.has(heap.of('Symbol')[0]) && heap.reached.has(heap.of('Symbol')[0])"));
    CHECK(holds("heap.out.get(heap.of('Symbol')[0]).some(id => heap.of('Map').includes(id) && heap.out.get(id).includes(heap.of('Symbol')[0]) && !heap.reason.has(id))"));
    js("held = undefined; globalThis.heap = read(); 0");
    CHECK(holds("heap.of('Symbol').length === 0"));
    js("delete globalThis.map; delete globalThis.held; 0");
}

static void tells_the_roots_apart(void)
{
    strong = js("new WeakSet");
    CHECK(strong != LK_EMPTY);
    strong_count = 2;
    js("globalThis.heap = read()");
    CHECK(holds("heap.of('WeakSet').length === 1 && heap.reason.get(heap.of('WeakSet')[0]) === 'StrongHandles'"));
    strong_count = 0;
    js("heap = undefined; globalThis.heap = read()");
    CHECK(holds("heap.reason.get(heap.of('WeakSet')[0]) === 'NativeReferences'"));
    js("heap = undefined");
}

/// What the variables of a running function hold is no root. That is so too for one that stands in the listing of its caller and has no frame.
static void a_function_without_a_frame_holds_no_root(void)
{
    install();
#ifdef LOKMA_JIT
    const uint32_t before = t2_runs_before, watched = t2_runs_watched, apart = t2_runs_apart, calls = t2_calls_before;
    const bool translates = t2_enabled, makes = t2_makes_second;
    t2_enabled = t2_makes_second = true;
    t2_calls_before = 1;
    t2_runs_before = 3;
    t2_runs_watched = t2_runs_apart = 1;
#endif
    js("'use strict'; globalThis.Kept = class Kept {}; globalThis.inner = reads => { const local = new Kept(); local.reads = reads; if (!reads) return true; const found = read(), here = found.of('Kept'); return local !== undefined && here.length === 1 && !found.reached.has(here[0]); };"
       "globalThis.outer = reads => inner(reads) === true; 0");
    CHECK(holds("[1, 2, 3, 4, 5, 6].every(() => outer(false))"));
#ifdef LOKMA_JIT
    const JSFunctionBytecode *second = JS_VALUE_GET_OBJ(lk_decode(js("outer")))->u.func.function_bytecode->second;
    CHECK(second && heap_snapshot_size(&second->header) >= sizeof(*second) + second->byte_code_len + sizeof(JSParts) + 2 * sizeof(JSPart));
    t2_enabled = translates;
    t2_makes_second = makes;
    t2_calls_before = calls;
    t2_runs_before = before;
    t2_runs_watched = watched;
    t2_runs_apart = apart;
#endif
    CHECK(holds("outer(true)"));
    js("for (const name of ['Kept', 'inner', 'outer']) delete globalThis[name]; 0");
}

static void names_functions_without_running_anything(void)
{
    js("globalThis.ran = 0; globalThis.f = function namedByMe() {}; globalThis.g = class { static get name() { ran++ } }; globalThis.heap = read()");
    CHECK(holds("[...heap.label.values()].includes('namedByMe') && ran === 0"));
}

static void finalize_nothing(void *native)
{
}

static void gives_the_native_object(void)
{
    static int native;
    const LkClass *known = lk_class_register(rt, "Native", 0, finalize_nothing);
    JSValue instance = lk_instance_create(ctx, known, JS_NULL, &native);
    give("instance", lk_own(ctx, instance));
    char text[32];
    snprintf(text, sizeof(text), "0x%" PRIxPTR, (uintptr_t)&native);
    give("native", lk_own(ctx, JS_NewString(ctx, text)));
    snprintf(text, sizeof(text), "0x%" PRIxPTR, (uintptr_t)JS_VALUE_GET_PTR(instance));
    give("cell", lk_own(ctx, JS_NewString(ctx, text)));
    js("globalThis.heap = read(); globalThis.at = shot.nodes.indexOf(native)");
    CHECK(holds("at % 7 === 6 && shot.nodes[at - 1] === cell && heap.of('Native')[0] === shot.nodes[at - 6]"));
}

static void tells_the_size_of_a_string(void)
{
    install();
    js("globalThis.texts = { long: 'x'.repeat(100000), wide: '\\u0131'.repeat(50000) }; texts.slice = texts.long.slice(1000, 90000)");
    js("globalThis.sizeOf = name => { const s = snapshot(), at = s.edges.findIndex((from, i) => i % 4 === 0 && s.edges[i + 2] === 1"
       " && s.edgeNames[s.edges[i + 3]] === name); return s.nodes[s.edges[at + 1] * 7 + 1] }");
    CHECK(holds("sizeOf('long') > 100000 && sizeOf('long') < 100100"));
    CHECK(holds("sizeOf('wide') >= 100000 && sizeOf('wide') < 100100"));
    CHECK(holds("sizeOf('slice') < 100"));
    CHECK(holds("delete globalThis.texts"));
}

RUN_TESTS({ "tells the size of a string", tells_the_size_of_a_string },
    { "has the form of JavaScriptCore", has_the_form_of_javascriptcore },
    { "names an ordinary object by its constructor", names_an_ordinary_object_by_its_constructor },
    { "counts every snapshot", counts_every_snapshot },
    { "follows what holds a cell", follows_what_holds_a_cell },
    { "a symbol holds what a weak map has for it", a_symbol_holds_what_a_weak_map_has_for_it },
    { "tells the roots apart", tells_the_roots_apart },
    { "a function without a frame holds no root", a_function_without_a_frame_holds_no_root },
    { "names functions without running anything", names_functions_without_running_anything },
    { "gives the native object", gives_the_native_object })
