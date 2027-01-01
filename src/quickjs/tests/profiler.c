#include "harness.h"
#include "../glue/profiler.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static uint8_t code_generation;

uint8_t Bun__codeGenerationFromStrings(void)
{
    return code_generation;
}

size_t Bun__Feature__heap_snapshot;

static size_t collections;

size_t JSC__VM__runGC(JSRuntime *engine, bool sync)
{
    JS_RunGC(engine);
    return 0;
}

size_t JSC__VM__heapSize(JSRuntime *engine)
{
    return 1000 + collections;
}

size_t JSC__VM__heapCapacity(JSRuntime *engine)
{
    return 2000 + collections;
}

size_t JSC__VM__extraMemorySize(JSRuntime *engine)
{
    return 30 + collections;
}

size_t lk_object_memory(const JSObject *object)
{
    size_t size = sizeof(*object) + object->shape->prop_size * sizeof(JSProperty);
    if (object->class_id == JS_CLASS_ARRAY_BUFFER)
        size += object->u.array_buffer->byte_length;
    return size;
}

size_t lk_string_memory(const JSString *string)
{
    return sizeof(*string) + (string->len << string->is_wide_char);
}

static JSValue realm_process;

void lk_process_each(JSRuntime *engine, void (*each)(void *opaque, JSValueConst process), void *opaque)
{
    if (JS_IsObject(realm_process))
        each(opaque, realm_process);
}

void lk_error_remap_position(JSContext *context, BunString *source_url, int32_t *line, int32_t *column)
{
    JSValue url = lk_from_bun(context, source_url);
    const char *text = JS_ToCString(context, url);
    if (strstr(text, "mapped")) {
        JSValue original = JS_NewString(context, "/original dir/source.ts");
        lk_impl_deref(source_url->impl.wtf);
        *source_url = lk_to_bun(context, original);
        JS_FreeValue(context, original);
        *line += 100;
    }
    JS_FreeCString(context, text);
    JS_FreeValue(context, url);
}

static char made_directory[64];
static char given_directory[64];

bool Bun__mkdirp(JSContext *context, const char *path)
{
    snprintf(made_directory, sizeof(made_directory), "%s", path);
    return strcmp(path, "refused") != 0;
}

void Bun__VirtualMachine__setSamplingProfilerDirectory(void *bun_vm, const BunString *directory)
{
    snprintf(given_directory, sizeof(given_directory), "%.*s", (int)directory->impl.wtf->length, (const char *)directory->impl.wtf->characters);
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

static JSValue native_owner, native_held;

void lk_bindgen_each_field(JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
    if (JS_IsObject(native_owner) && JS_IsStrictEqual(ctx, value, native_owner))
        edge(opaque, "heldByNativeCode", native_held);
}

void lk_module_each_field(JSRuntime *runtime, JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
}

void lk_module_each_child(JSRuntime *runtime, JSValueConst value, void (*child)(void *opaque, JSValueConst value), void *opaque)
{
    if (JS_IsObject(native_owner) && JS_IsStrictEqual(ctx, value, native_owner))
        child(opaque, native_held);
}

static int on_interrupt(JSContext *context, void *opaque)
{
    if (lk_sampler)
        lk_sampler(context, false);
    return 0;
}

static LkValue spin(JSContext *context, LkCallFrame *frame)
{
    uint64_t end = js__hrtime_ns() + 30000000;
    while (js__hrtime_ns() < end)
        ;
    return LK_UNDEFINED;
}

static void define(const char *name, LkHostFunction *function, int length)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, name, lk_new_host_function(ctx, name, length, function, false));
    JS_FreeValue(ctx, global);
}

static void run_file(const char *source, const char *file)
{
    JSValue result = JS_Eval(ctx, source, strlen(source), file, JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(result));
    JS_FreeValue(ctx, result);
}

static const char *const reader =
    "globalThis.read = text => {"
    "  const s = JSON.parse(text), fields = 7, meta = s.snapshot.meta, types = meta.node_types[0], edgeTypes = meta.edge_types[0];"
    "  const nodes = []; let first = 0;"
    "  for (let i = 0; i < s.nodes.length; i += fields) {"
    "    const node = { type: types[s.nodes[i]], name: s.strings[s.nodes[i + 1]], id: s.nodes[i + 2], size: s.nodes[i + 3], count: s.nodes[i + 4], edges: [] };"
    "    nodes.push(node);"
    "  }"
    "  for (const node of nodes) {"
    "    for (let k = 0; k < node.count; k++, first += 3) {"
    "      const type = edgeTypes[s.edges[first]];"
    "      node.edges.push({ type, name: type === 'element' ? s.edges[first + 1] : s.strings[s.edges[first + 1]], to: nodes[s.edges[first + 2] / fields] });"
    "    }"
    "  }"
    "  return { s, nodes, edgesRead: first / 3, named: name => nodes.filter(n => n.name === name),"
    "    follow: (node, ...names) => names.reduce((n, name) => n?.edges.find(e => e.name === name)?.to, node) };"
    "};";

static void install(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "snapshot", lk_new_host_function(ctx, "generateHeapSnapshot", 2, lk_profiler_heap_snapshot, false));
    JS_FreeValue(ctx, global);
    js(reader);
    JS_SetInterruptHandler(rt, on_interrupt, NULL);
}

static void v8_form_is_consistent(void)
{
    install();
    js("globalThis.text = snapshot('v8'); globalThis.heap = read(text); 0");
    CHECK(holds("typeof text === 'string' && /^[\\x00-\\x7f]*$/.test(text)"));
    CHECK(holds("Object.keys(heap.s).join() === 'snapshot,nodes,edges,trace_function_infos,trace_tree,samples,locations,strings'"));
    CHECK(holds("heap.s.snapshot.meta.node_fields.join() === 'type,name,id,self_size,edge_count,trace_node_id,detachedness'"));
    CHECK(holds("heap.s.nodes.length === heap.s.snapshot.node_count * 7 && heap.s.edges.length === heap.s.snapshot.edge_count * 3"));
    CHECK(holds("heap.edgesRead === heap.s.snapshot.edge_count && heap.nodes.every(n => n.edges.every(e => e.to && typeof e.name !== 'undefined'))"));
    CHECK(holds("heap.nodes[0].type === 'synthetic' && heap.nodes[0].name === '' && heap.nodes[0].edges[0].to === heap.nodes[1]"));
    CHECK(holds("heap.nodes[1].name === '(GC roots)' && heap.nodes[1].edges.length > 0 && heap.nodes[0].edges.some(e => e.type === 'shortcut' && e.to.name === 'GlobalObject')"));
    CHECK(holds("new Set(heap.nodes.map(n => n.id)).size === heap.nodes.length && heap.nodes.every(n => n.id % 2 === 1)"));
    CHECK(holds("(() => { const seen = new Set([heap.nodes[0]]), queue = [heap.nodes[0]];"
                " for (const node of queue) for (const e of node.edges) if (!seen.has(e.to)) seen.add(e.to), queue.push(e.to);"
                " return heap.nodes.length - seen.size <= 2; })()"));
}

static void v8_form_names_what_holds_what(void)
{
    js("globalThis.text = undefined; globalThis.heap = undefined;"
       "class Leak { constructor() { this.payload = 'needle' + 1; this['ünïcode 16 \\u{1F600}'] = [new Leak.Item]; this[Symbol('tag')] = 10n ** 40n; } }"
       "Leak.Item = class Item {};"
       "globalThis.kept = new Leak;"
       "globalThis.closure = (() => { const captured = new Map([[{ key: 1 }, 'mapped value']]); return function reader() { return captured; }; })();"
       "globalThis.bound = function target() {}.bind({ of: 'bound' }, 'argument');"
       "globalThis.pattern = /ab+/gi; globalThis.surrogate = 'lone \\ud800 half';"
       "globalThis.part = 'backing'.repeat(20000).slice(1, 100000);"
       "Object.defineProperty(globalThis, 'access', { get: function fetch() { return 1; }, enumerable: true, configurable: true }); 0");
    js("globalThis.heap = read(snapshot('v8')); globalThis.leak = heap.named('Leak').find(n => n.type === 'object'); 0");
    CHECK(holds("leak && heap.follow(leak, 'payload').name === 'needle1' && heap.follow(leak, 'payload').type === 'string'"));
    CHECK(holds("heap.follow(leak, 'ünïcode 16 \\u{1F600}').name === 'Array'"));
    CHECK(holds("heap.follow(leak, 'ünïcode 16 \\u{1F600}', 0).name === 'Item'"));
    CHECK(holds("heap.follow(leak, 'Symbol(tag)').type === 'bigint'"));
    CHECK(holds("heap.follow(leak, '__proto__', 'constructor').type === 'closure' && heap.follow(leak, 'map').type === 'object shape'"));
    CHECK(holds("heap.named('lone \\ud800 half').length === 1"));
    CHECK(holds("heap.named('/ab+/gi').some(n => n.type === 'regexp')"));
    CHECK(holds("heap.follow(heap.named('GlobalObject')[0], 'part').type === 'sliced string'"));
    CHECK(holds("heap.follow(heap.named('GlobalObject')[0], 'part', 'parent').size > 140000"));
    CHECK(holds("(() => { const reader = heap.named('reader').find(n => n.type === 'closure');"
                " const map = heap.follow(reader, 'captured', 'captured'); return map.name === 'Map' && map.edges.some(e => e.name === 'value' && e.to.name === 'mapped value'); })()"));
    CHECK(holds("heap.named('bound target').some(n => heap.follow(n, 'bound_this') && heap.follow(n, 'bound_argument').name === 'argument')"));
    CHECK(holds("heap.named('GlobalObject')[0].edges.some(e => e.name === 'get access' && e.to.name === 'fetch')"));
    CHECK(holds("heap.follow(heap.named('GlobalObject')[0], 'kept') === leak"));
}

static void a_symbol_that_is_a_weak_key_is_one_node(void)
{
    js("globalThis.map = new WeakMap; globalThis.owner = { key: Symbol('weak key') }; map.set(owner.key, { again: owner.key, markOfTheValue: {} }); globalThis.fields = read(snapshot('v8')); 0");
    CHECK(holds("fields.named('Symbol(weak key)').length === 1 && fields.named('Symbol(weak key)')[0].type === 'symbol' && fields.named('Symbol(weak key)')[0].size > 0"));
    CHECK(holds("fields.nodes.some(n => n.edges.some(e => e.name === 'key' && e.to === fields.named('Symbol(weak key)')[0]))"));
    CHECK(holds("fields.named('Symbol(weak key)')[0].edges.some(e => e.to.edges.some(f => f.name === 'markOfTheValue') && fields.follow(e.to, 'again') === fields.named('Symbol(weak key)')[0])"));
    CHECK(holds("!fields.nodes[1].edges.some(e => e.to === fields.named('Symbol(weak key)')[0])"));
    js("delete globalThis.map; delete globalThis.owner; delete globalThis.fields; 0");
}

static void fields_of_native_code_have_names(void)
{
    js("globalThis.owner = { plain: 1 }; globalThis.held = { heldMarker: {} }");
    JSValue global = JS_GetGlobalObject(ctx);
    native_owner = JS_GetPropertyStr(ctx, global, "owner");
    native_held = JS_GetPropertyStr(ctx, global, "held");
    JS_FreeValue(ctx, global);
    CHECK(holds("globalThis.fields = read(snapshot('v8')), true"));
    CHECK(holds("fields.nodes.some(n => n.edges.some(e => e.type === 'property' && e.name === 'heldByNativeCode' && e.to.edges.some(f => f.name === 'heldMarker')))"));
    CHECK(holds("fields.nodes.some(n => n.edges.some(e => e.type === 'internal' && e.name === 'child' && e.to.edges.some(f => f.name === 'heldMarker')))"));
    JS_FreeValue(ctx, native_owner);
    JS_FreeValue(ctx, native_held);
    native_owner = native_held = JS_UNDEFINED;
    js("delete globalThis.owner; delete globalThis.held; delete globalThis.fields");
}

static void the_process_of_a_realm_has_its_own_class(void)
{
    js("globalThis.real = new (class EventEmitter {})(); globalThis.process = new (class Mine {})()");
    JSValue global = JS_GetGlobalObject(ctx);
    realm_process = JS_GetPropertyStr(ctx, global, "real");
    JS_FreeValue(ctx, global);
    js("globalThis.p = read(snapshot('v8')); 0");
    CHECK(holds("p.follow(p.named('GlobalObject')[0], 'real').name === 'Process'"));
    CHECK(holds("p.follow(p.named('GlobalObject')[0], 'process').name === 'Mine'"));
    JS_FreeValue(ctx, realm_process);
    realm_process = JS_UNDEFINED;
    js("delete globalThis.real; delete globalThis.process; delete globalThis.p");
}

static void a_stack_trace_shows_whole_and_displayed_names(void)
{
    define("startSamplingProfiler", lk_profiler_start_sampling, 1);
    define("samplingProfilerStackTraces", lk_profiler_stack_traces, 0);
    define("work", spin, 0);
    js("startSamplingProfiler(undefined, 200)");
    js("function outer() { work() } outer.displayName = 'n'.repeat(5000); outer()");
    CHECK(holds("samplingProfilerStackTraces().traces.some(t => t.frames.some(f => f.name === 'n'.repeat(5000)))"));
    profiler_log_stop(rt, PROFILER_JSC_LOG);
}

static void precise_coverage(void)
{
    define("startPreciseCoverage", jsFunction_startPreciseCoverage, 0);
    define("stopPreciseCoverage", jsFunction_stopPreciseCoverage, 0);
    define("collectPreciseCoverage", jsFunction_collectPreciseCoverage, 0);
    CHECK(holds("collectPreciseCoverage() === null"));
    js("startPreciseCoverage()");
    static const char *const source =
        "function classify(n) { if (n < 0) { return 'negative'; } return 'positive'; }\n"
        "function parameter(v = one()) { return v; }\n"
        "function chain(o) { return o?.a(one()); }\n"
        "function assign(o) { o.a ||= one(); return o; }\n"
        "function* generator() { yield 1; one(); }\n"
        "function neverCalled() { return 3; }\n"
        "function cases(n) { switch (n) { case 1: n = 2; break; case 7: n = 3; default: n = 4 } try { n++ } catch (e) { n-- } finally { n = 1 } "
        "for (let i = 0; i < n; i++) { if (i > 100) break; } while (n > 5) n--; do { n++ } while (n < 2); return n ? 'y' : 'n' }\n"
        "const one = () => 1;\n"
        "classify(1); classify(2); parameter(1); parameter(); chain(); assign({ a: 1 }); generator().next(); cases(3); /* \xc3\xa9 */";
    run_file(source, "file:///counted.js");
    give("source", lk_own(ctx, JS_NewString(ctx, source)));
    CHECK(holds("globalThis.script = JSON.parse(collectPreciseCoverage()).find(s => s.url === 'file:///counted.js'),"
                "script.sourceLength === source.length"));
    CHECK(holds("globalThis.text = ([start, end, count]) => count + ':' + source.slice(start, end),"
                "globalThis.blocks = script.blocks.map(text), globalThis.functions = script.functions.map(text), true"));
    CHECK(holds("blocks[0] === '1:' + source && functions.length === 8"));
    CHECK(holds("blocks.includes(\"0:{ return 'negative'; }\") && blocks.includes(\"2:function classify(n) { if (n < 0) { return 'negative'; } return 'positive'; }\")"));
    CHECK(holds("blocks.includes('1: one()') && blocks.includes('0:?.a(one())') && blocks.includes('0: one()') && blocks.includes('0: one(); ')"));
    CHECK(holds("blocks.includes('0:case 1: n = 2; break;') && blocks.includes('0:case 7: n = 3;') && blocks.includes('1:default: n = 4')"));
    CHECK(holds("blocks.includes('0: catch (e) { n-- }') && blocks.includes(\"0: : 'n'\") && blocks.includes('0:break;') && blocks.includes('0:n--;')"));
    CHECK(holds("functions.includes('0:function neverCalled() { return 3; }') && functions.includes('1:() => 1')"));
    static const char *const shapes =
        "function after(x) {\n  if (x) {\n    return 1;\n  }\n  return 2;\n}\n"
        "function other(x) { if (x) { x++ } else { x-- } do { x++ } while (x < 3); return g(); function g() {} }\n"
        "function* notResumed() { yield 4; }\n"
        "class Held { static { notResumed; } }\n"
        "after(1); other(1); notResumed();";
    run_file(shapes, "file:///shapes.js");
    give("shapes", lk_own(ctx, JS_NewString(ctx, shapes)));
    CHECK(holds("globalThis.shaped = JSON.parse(collectPreciseCoverage()).find(s => s.url === 'file:///shapes.js').blocks"
                ".map(([start, end, count]) => count + ':' + shapes.slice(start, end)), true"));
    CHECK(holds("shaped.includes('0:\\n  return 2;\\n') && shaped.includes('0: else { x-- }') && shaped.includes('1: while (x < 3);')"));
    CHECK(holds("shaped.includes('1:function* notResumed() { yield 4; }') && shaped.includes('1:static { notResumed; }')"));
    CHECK(holds("!shaped.some(range => range.startsWith('0: function g()'))"));
    static const char *const adjacent =
        "function fallback(v=()=>1){v();v()}fallback();\n"
        "var arm=1?()=>2:0;arm();arm();arm();\n"
        "var unused=1?()=>3:0;\n"
        "var either;either||=(a=()=>4)=>a();either();either();\n"
        "async function waits(p){for await(const x of p){x}after()}waits([new Promise(()=>{})]);\n"
        "const [element = absent(1)] = [1];\n"
        "(({ property } = absent(2)) => property)({});\n"
        "const [[inner] = absent(3)] = [[1]];\n"
        "const [taken = Object(4)] = [];";
    run_file(adjacent, "file:///adjacent.js");
    give("adjacent", lk_own(ctx, JS_NewString(ctx, adjacent)));
    CHECK(holds("globalThis.beside = JSON.parse(collectPreciseCoverage()).find(s => s.url === 'file:///adjacent.js').blocks"
                ".map(([start, end, count]) => count + ':' + adjacent.slice(start, end)),"
                "globalThis.only = text => beside.filter(range => range.slice(range.indexOf(':') + 1) === text).join(), true"));
    CHECK(holds("only('()=>1') === '2:()=>1' && only('()=>2') === '3:()=>2' && only('()=>3') === '0:()=>3'"));
    CHECK(holds("only('()=>4') === '2:()=>4' && only('(a=()=>4)=>a()') === '2:(a=()=>4)=>a()' && only('after()') === '0:after()'"));
    CHECK(holds("[1, 2, 3].every(n => only(` absent(${n})`) === `0: absent(${n})`) && !beside.includes('0: Object(4)')"));
    js("startPreciseCoverage(); stopPreciseCoverage()");
    run_file("function late() {}", "file:///late.js");
    CHECK(holds("JSON.parse(collectPreciseCoverage()).some(s => s.url === 'file:///late.js')"));
    js("delete globalThis.shaped; delete globalThis.shapes; delete globalThis.adjacent; delete globalThis.beside; delete globalThis.only");
    js("stopPreciseCoverage()");
    run_file("function uncounted() {}", "file:///uncounted.js");
    CHECK(holds("!JSON.parse(collectPreciseCoverage()).some(s => s.url === 'file:///uncounted.js')"));
    js("startPreciseCoverage()");
    CHECK(holds("(() => { try { eval('(') } catch {} return true })()"));
    js("stopPreciseCoverage(); delete globalThis.script; delete globalThis.blocks; delete globalThis.functions; delete globalThis.source");
}

static void closures_of_one_function_show_their_own_displayed_names(void)
{
    define("startSamplingProfiler", lk_profiler_start_sampling, 1);
    define("samplingProfilerStackTraces", lk_profiler_stack_traces, 0);
    define("work", spin, 0);
    js("startSamplingProfiler(undefined, 200)");
    js("function make() { return function closure() { work() } }"
       "globalThis.closures = [make(), make(), make()]; closures[0].displayName = 'first'; closures[1].displayName = 'second';"
       "for (const run of closures) run(); closures[0].displayName = 'renamed'; closures[0](); 0");
    CHECK(holds("(names => ['first', 'second', 'closure', 'renamed'].every(name => names.has(name)))"
                "(new Set(samplingProfilerStackTraces().traces.flatMap(t => t.frames.map(f => f.name))))"));
    profiler_log_stop(rt, PROFILER_JSC_LOG);
    js("delete globalThis.closures");
}

static void a_long_displayed_name_is_read_once(void)
{
    ProfilerState *state = profiler_state(rt);
    js("globalThis.long = 'n'.repeat(5000); globalThis.other = 'm'.repeat(5000); 0");
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue first = JS_GetPropertyStr(ctx, global, "long"), second = JS_GetPropertyStr(ctx, global, "other");
    JS_FreeValue(ctx, global);
    JSString *text = JS_VALUE_GET_STRING(first);
    uint32_t name = profiler_intern_displayed_name(rt, state, text);
    CHECK(strlen(state->names.items[name]) == 5000);
    state->names.items[name][0] = 'x';
    CHECK(profiler_intern_displayed_name(rt, state, text) == name);
    state->names.items[name][0] = 'n';
    CHECK(profiler_intern_displayed_name(rt, state, JS_VALUE_GET_STRING(second)) != name);
    CHECK(profiler_intern_displayed_name(rt, state, text) == name);
    JS_FreeValue(ctx, first);
    JS_FreeValue(ctx, second);
    profiler_forget_functions(rt, state);
    js("delete globalThis.long; delete globalThis.other");
}

/// Neither its text nor its positions are the runtime's, and before the first call nothing but its head is.
static void a_function_of_an_image_weighs_what_the_runtime_has(void)
{
    enum { FILLED = 20000 };
    static const char begins[] = "(() => { let held = { a: 1 }; globalThis.shared = function shared(a) { const twice = a * 2; return held.a + twice; /*", ends[] = "*/ }; })()";
    char *source = malloc(sizeof(begins) + FILLED + sizeof(ends)), *end = source + sizeof(begins) - 1;
    memcpy(source, begins, sizeof(begins));
    memset(end, 'x', FILLED);
    memcpy(end + FILLED, ends, sizeof(ends));
    install();
    JSValue code = JS_Eval(ctx, source, strlen(source), "shared.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    free(source);
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_IMAGE);
    JS_FreeValue(ctx, code);
    JSCodeImage *image = JS_NewCodeImage(bytes, size);
    js_free(ctx, bytes);
    JS_FreeValue(ctx, JS_EvalFunction(ctx, JS_ReadCodeImage(ctx, image, 0)));
    JS_FreeCodeImage(image);
    js("globalThis.weighs = () => read(snapshot('v8')).nodes.filter(n => n.type === 'code' && n.name === 'shared').map(n => n.size).join(); globalThis.unread = weighs(); 0");
    give("head", lk_own(ctx, js_int32(sizeof(JSFunctionBytecode))));
    CHECK(holds("unread === String(head)"));
    js("globalThis.captures = () => read(snapshot('v8')).nodes.find(n => n.type === 'closure' && n.name === 'shared').edges.filter(e => e.type === 'context').map(e => e.name).join(); 0");
    CHECK(holds("captures() === ''"));
    CHECK(holds("shared(3) === 7"));
    CHECK(holds("captures() === 'held'"));
    CHECK(holds("+weighs() > head + 16 && +weighs() < 1000"));
    js("delete globalThis.shared; delete globalThis.weighs; delete globalThis.captures; 0");
}

static void numbers_stay_from_one_snapshot_to_the_next(void)
{
    js("globalThis.heap = undefined; globalThis.leak = undefined; globalThis.stable = new class Stable { };"
       "globalThis.idOf = () => read(snapshot('v8')).named('Stable').find(n => n.type === 'object').id; 0");
    js("globalThis.first = idOf(); globalThis.more = Array.from({ length: 100 }, () => ({})); globalThis.second = idOf(); 0");
    CHECK(holds("first === second && first > 3"));
    js("globalThis.ids = new Set(); for (let i = 0; i < 5; i++) { stable = undefined; stable = new class Stable { }; ids.add(idOf()) } 0");
    CHECK(holds("ids.size === 5 && !ids.has(first)"));
}

static void arguments_and_counting(void)
{
    size_t before = Bun__Feature__heap_snapshot;
    CHECK(holds("snapshot('v8', 'arraybuffer') instanceof ArrayBuffer"));
    CHECK(holds("String.fromCharCode(...new Uint8Array(snapshot('v8', 'arraybuffer'), 0, 11)) === '{\"snapshot\"'"));
    CHECK(Bun__Feature__heap_snapshot == before + 2);
    js("snapshot('x')");
    CHECK(threw("TypeError"));
    js("snapshot('v8', 'x')");
    CHECK(threw("TypeError"));
    js("snapshot('v8\\0junk')");
    CHECK(threw("TypeError"));
    js("snapshot('v8', 'arraybuffer\\0junk')");
    CHECK(threw("TypeError"));
    CHECK(holds("snapshot(1).type === 'Inspector' && snapshot().type === 'Inspector'"));
}

static void inspector_form(void)
{
    js("globalThis.held = new Map([['name', { inner: [new Set] }]]); globalThis.jsc = snapshot('jsc'); 0");
    CHECK(holds("Object.keys(jsc).join() === 'version,type,nodes,nodeClassNames,edges,edgeTypes,edgeNames' && jsc.version === 3"));
    CHECK(holds("jsc.nodes.length % 4 === 0 && jsc.edges.length % 4 === 0 && jsc.edgeTypes.join() === 'Internal,Property,Index,Variable'"));
    CHECK(holds("jsc.nodes[0] === 0 && jsc.nodeClassNames[0] === '<root>' && jsc.nodes.every((v, i) => i % 4 || i === 0 || v > jsc.nodes[i - 4])"));
    CHECK(holds("['Map', 'Set', 'Array', 'Object', 'Function', 'string'].every(name => jsc.nodeClassNames.includes(name))"));
    CHECK(holds("(() => { const ids = new Set(jsc.nodes.filter((v, i) => i % 4 === 0));"
                " return jsc.edges.every((v, i) => i % 4 > 1 || ids.has(v)); })()"));
    CHECK(holds("jsc.edgeNames.includes('inner') && !jsc.edgeNames.includes('__proto__') && jsc.edges.some((v, i) => i % 4 === 2 && v === 2)"));
    LkValue object = JSC__JSGlobalObject__generateHeapSnapshot(ctx);
    CHECK(object != LK_EMPTY);
    give("console", object);
    CHECK(holds("console.type === 'Inspector'"));
    js("held = jsc = console = undefined");
}

static void gives_strings_to_bun(void)
{
    BunString json = Bun__generateHeapSnapshotV8(rt);
    CHECK(json.tag == LK_BUN_STRING_IMPL);
    LkValue text = lk_own(ctx, lk_from_bun(ctx, &json));
    lk_impl_deref(json.impl.wtf);
    give("text", text);
    CHECK(holds("JSON.parse(text).snapshot.node_count > 10"));
    js("globalThis.big = new Uint8Array(1 << 20); globalThis.wide = { 'ключ': 'значение' }; text = undefined");
    BunString markdown = Bun__generateHeapProfile(rt);
    CHECK(markdown.tag == LK_BUN_STRING_IMPL);
    give("md", lk_own(ctx, lk_from_bun(ctx, &markdown)));
    lk_impl_deref(markdown.impl.wtf);
    CHECK(holds("['# Bun Heap Profile', '## Summary', '## Top 50 Types by Retained Size', '## Top 50 Largest Objects', '## Retainer Chains',"
                " '## GC Roots', '## All Objects', '## All Edges', '## String Values', '## Complete Type Statistics'].every(h => md.includes('\\n' + h) || md.startsWith(h))"));
    CHECK(holds("md.includes('значение') && md.includes('ключ') && md.includes('| `ArrayBuffer` |') && md.includes('.0 MB')"));
    CHECK(holds("/### 1\\. Object #\\d+ - `[^`]+` \\(.+ retained\\)\\n\\n```\\n.*\\[ROOT\\]/.test(md)"));
    CHECK(holds("/\\| GC Roots \\| [1-9]\\d* \\|/.test(md) && md.includes(' -> ')"));
    js("md = big = wide = undefined");
}

static LkValue profile_json(const char *source, const char *file, BunString *markdown)
{
    Bun__setSamplingInterval(500);
    Bun__startCPUProfiler(rt);
    run_file(source, file);
    BunString json = { .tag = LK_BUN_STRING_EMPTY };
    Bun__stopCPUProfiler(rt, &json, markdown);
    LkValue text = lk_own(ctx, lk_from_bun(ctx, &json));
    lk_impl_deref(json.impl.wtf);
    return text;
}

static LkValue thread_cpu_ms(JSContext *context, LkCallFrame *frame)
{
    return lk_own(context, JS_NewFloat64(context, profiler_thread_cpu_ns() / 1e6));
}

static const char *const busy =
    "function hot(n) {\n"
    "  let x = 0;\n"
    "  for (let i = 0; i < n; i++) x += i % 7 + Math.abs(0);\n"
    "  return x;\n"
    "}\n"
    "const end = threadCpuMs() + 60, deadline = Date.now() + 5000;\n"
    "while (threadCpuMs() < end) {\n"
    "  if (Date.now() > deadline) throw new Error('CPU profile workload timed out');\n"
    "  hot(20000);\n"
    "}\n"
    "spin();\n";

static void cpu_profile(void)
{
    define("threadCpuMs", thread_cpu_ms, 0);
    define("spin", spin, 0);
    CHECK(!Bun__isCPUProfilerRunning() && lk_sampler == NULL);
    BunString markdown = { .tag = LK_BUN_STRING_EMPTY };
    give("json", profile_json(busy, "/dir with space/mapped.js", &markdown));
    CHECK(!Bun__isCPUProfilerRunning() && lk_sampler == NULL);
    give("md", lk_own(ctx, lk_from_bun(ctx, &markdown)));
    lk_impl_deref(markdown.impl.wtf);
    js("globalThis.p = JSON.parse(json); globalThis.of = name => p.nodes.filter(n => n.callFrame.functionName === name);"
       "globalThis.hits = name => of(name).reduce((a, n) => a + n.hitCount, 0); 0");
    CHECK(holds("Object.keys(p).join() === 'nodes,startTime,endTime,samples,timeDeltas'"));
    int before = failures;
    CHECK(holds("p.samples.length === p.timeDeltas.length && p.samples.length > 20 && p.endTime > p.startTime && p.startTime > 1e15"));
    if (failures != before) {
        LkValue values = js("`samples=${p?.samples?.length} timeDeltas=${p?.timeDeltas?.length} startTime=${p?.startTime} endTime=${p?.endTime}`");
        const char *text = values == LK_EMPTY ? NULL : JS_ToCString(ctx, lk_decode(values));
        printf("     CPU profile %s\n", text ? text : "values unavailable");
        if (text)
            JS_FreeCString(ctx, text);
        else
            JS_FreeValue(ctx, JS_GetException(ctx));
    }
    CHECK(holds("p.nodes[0].callFrame.functionName === '(root)' && p.nodes.every((n, i) => n.id === i + 1)"));
    CHECK(holds("p.samples.every(id => p.nodes[id - 1]) && p.nodes.reduce((a, n) => a + n.hitCount, 0) === p.samples.length"));
    CHECK(holds("hits('hot') > p.samples.length / 4 && hits('spin') >= 1 && of('(module)').length === 1"));
    CHECK(holds("of('hot')[0].callFrame.url === 'file:///original%20dir/source.ts' && of('hot')[0].callFrame.lineNumber === 100"));
    CHECK(holds("of('spin')[0].callFrame.url === '' && of('spin')[0].callFrame.lineNumber === -1 && of('spin')[0].callFrame.scriptId === '0'"));
    CHECK(holds("of('(module)')[0].children.includes(of('hot')[0].id)"));
    CHECK(holds("of('hot')[0].positionTicks.length > 0 && of('hot')[0].positionTicks.every(t => t.line > 100 && t.line <= 105 && t.ticks > 0)"));
    CHECK(holds("md.startsWith('# CPU Profile\\n\\n| Duration | Samples | Interval | Functions |') && md.includes('| 500us |')"));
    CHECK(holds("['**Top 10:** `', '## Hot Functions (Self Time)', '## Call Tree (Total Time)', '## Function Details', '**Called by:**', '**Calls:**', '## Files'].every(h => md.includes(h))"));
    CHECK(holds("md.includes('`/original dir/source.ts:10') && md.includes('`[native code]`') && md.includes('### `hot`')"));
    js("json = md = p = undefined");
}

static void a_loop_without_calls_has_its_own_lines(void)
{
    Bun__setSamplingInterval(100);
    Bun__startCPUProfiler(rt);
    run_file("function busy() {\n  let x = 0;\n  for (let i = 0; i < 2e6; i++) {\n    x += i;\n  }\n  return x;\n}\nbusy();", "busy.js");
    BunString json = { .tag = LK_BUN_STRING_EMPTY };
    Bun__stopCPUProfiler(rt, &json, NULL);
    give("json", lk_own(ctx, lk_from_bun(ctx, &json)));
    lk_impl_deref(json.impl.wtf);
    CHECK(holds("globalThis.ticks = JSON.parse(json).nodes.find(n => n.callFrame.functionName === 'busy').positionTicks, ticks.length > 0"));
    CHECK(holds("ticks.filter(t => t.line === 3 || t.line === 4).reduce((a, t) => a + t.ticks, 0) > ticks.reduce((a, t) => a + t.ticks, 0) / 2"));
    js("json = ticks = undefined");
}

static void cpu_profile_without_samples_and_idle_time(void)
{
    Bun__setSamplingInterval(1000);
    Bun__startCPUProfiler(rt);
    BunString json = { .tag = LK_BUN_STRING_EMPTY };
    Bun__stopCPUProfiler(rt, &json, NULL);
    give("json", lk_own(ctx, lk_from_bun(ctx, &json)));
    lk_impl_deref(json.impl.wtf);
    CHECK(holds("JSON.parse(json).samples.length === 0 && JSON.parse(json).nodes.length === 1"));

    Bun__startCPUProfiler(rt);
    struct timespec pause = { .tv_nsec = 40000000 };
    nanosleep(&pause, NULL);
    run_file("for (let i = 0; i < 1000; i++);", "idle.js");
    for (int i = 0; i < 200; i++)
        run_file("for (let i = 0; i < 1000; i++);", "idle.js");
    Bun__stopCPUProfiler(rt, &json, NULL);
    give("json", lk_own(ctx, lk_from_bun(ctx, &json)));
    lk_impl_deref(json.impl.wtf);
    CHECK(holds("(p => { const idle = p.nodes.find(n => n.callFrame.functionName === '(idle)');"
                " return idle && p.samples.reduce((a, s, i) => a + (s === idle.id ? p.timeDeltas[i] : 0), 0) > 30000; })(JSON.parse(json))"));
}

static void inspector_bindings(void)
{
    define("start", jsFunction_startCPUProfiler, 0);
    define("stop", jsFunction_stopCPUProfiler, 0);
    define("running", jsFunction_isCPUProfilerRunning, 0);
    define("setInterval", jsFunction_setCPUSamplingInterval, 1);
    CHECK(holds("setInterval(200); !running() && (start(), running())"));
    CHECK(holds("for (let i = 0; i < 3e6; i++); JSON.parse(stop()).samples.length > 0 && !running()"));
    js("setInterval('1')");
    CHECK(threw("Error"));
    js("setInterval(0)");
    CHECK(threw("Error"));
    js("setInterval(1.5)");
    CHECK(threw("Error"));
    CHECK(holds("setInterval(1000) === undefined"));
}

static void sampling_profiler_of_bun_jsc(void)
{
    define("startSamplingProfiler", lk_profiler_start_sampling, 1);
    define("samplingProfilerStackTraces", lk_profiler_stack_traces, 1);
    define("profile", lk_profiler_profile, 1);
    define("startRemoteDebugger", lk_profiler_start_remote_debugger, 1);
    BunString report = { .tag = LK_BUN_STRING_EMPTY };
    Bun__SamplingProfiler__report(rt, &report);
    CHECK(report.tag == LK_BUN_STRING_EMPTY);
    js("samplingProfilerStackTraces()");
    CHECK(threw("Error"));
    js("startRemoteDebugger()");
    CHECK(threw("Error"));
    code_generation = 2;
    js("startRemoteDebugger(1)");
    CHECK(threw("EvalError"));
    code_generation = 0;
    js("profile(1)");
    CHECK(threw("TypeError"));
    js("profile(() => { throw new RangeError('inside') })");
    CHECK(threw("RangeError"));
    CHECK(lk_sampler == NULL);

    run_file("globalThis.work = function work(n) { let x = 0; const end = Date.now() + n; while (Date.now() < end) x++; return x; }", "/work.js");
    js("globalThis.result = profile((a, b) => { work(a + b) }, 200, 20, 10); 0");
    CHECK(lk_sampler == NULL);
    CHECK(holds("Object.keys(result).join() === 'functions,bytecodes,stackTraces'"));
    CHECK(holds("result.functions.includes('Sampling rate: 200.000000 microseconds. Total samples: ') && /\\d+    'work:\\/work\\.js:1'/.test(result.functions)"));
    CHECK(holds("result.bytecodes.includes(\"'work:/work.js:\")"));
    CHECK(holds("Object.keys(result.stackTraces).join() === 'interval,traces,sources' && result.stackTraces.interval === 0.0002"));
    CHECK(holds("result.stackTraces.traces.some(t => t.frames[0].name === 'work' || t.frames.some(f => f.name === 'work'))"));
    CHECK(holds("result.stackTraces.sources.some(s => s.url === '/work.js')"));

    js("globalThis.later = 'pending'; profile(async ms => { await 0; work(ms); return 1 }, 200, 20).then(r => later = r); 0");
    CHECK(lk_sampler != NULL);
    jobs();
    CHECK(lk_sampler == NULL);
    CHECK(holds("Object.keys(later).join() === 'functions,bytecodes,stackTraces' && later.functions.includes('work')"));
    js("globalThis.failed = 'pending'; profile(async () => { await 0; throw new RangeError('later') }).catch(e => failed = e.message); 0");
    jobs();
    CHECK(holds("failed === 'later'"));
    CHECK(lk_sampler == NULL);

    CHECK(holds("Object.keys(samplingProfilerStackTraces()).join() === 'interval,traces,sources' && samplingProfilerStackTraces().traces.length === 0"));
    js("startSamplingProfiler(undefined, 5000)");
    js("startSamplingProfiler()");
    CHECK(holds("samplingProfilerStackTraces().interval === 0.005"));

    js("startSamplingProfiler('dir', 200)");
    CHECK(!strcmp(made_directory, "dir") && !strcmp(given_directory, "dir"));
    js("startSamplingProfiler('refused')");
    CHECK(threw("TypeError"));
    js("startSamplingProfiler('a\\0b')");
    CHECK(threw("TypeError"));
    CHECK(holds("work(20), samplingProfilerStackTraces().traces.length > 0"));
    CHECK(holds("samplingProfilerStackTraces().traces.length < 3"));
    js("work(20)");
    Bun__SamplingProfiler__report(rt, &report);
    CHECK(report.tag == LK_BUN_STRING_IMPL);
    give("report", lk_own(ctx, lk_from_bun(ctx, &report)));
    lk_impl_deref(report.impl.wtf);
    CHECK(holds("report.includes('Top functions') && report.includes('Hottest lines') && report.includes('work')"));
    js("result = later = report = undefined");

    lk_profiler_sample_from_start(ctx, "early/\xc3\xa9", 200);
    CHECK(lk_sampler != NULL && profiler_state(rt)->logs[PROFILER_JSC_LOG].interval_ns == 200000);
    CHECK(holds("work(5), samplingProfilerStackTraces().traces.length > 0"));
    profiler_log_stop(rt, PROFILER_JSC_LOG);
    lk_profiler_sample_from_start(ctx, NULL, 0);
    CHECK(profiler_state(rt)->logs[PROFILER_JSC_LOG].interval_ns == PROFILER_DEFAULT_INTERVAL_US * 1000);
    profiler_log_stop(rt, PROFILER_JSC_LOG);
    CHECK(lk_sampler == NULL);
}

static void collections_of_node_v8(void)
{
    LkValue binding = createNodeV8Binding(ctx);
    CHECK(binding != LK_EMPTY);
    give("v8", binding);
    CHECK(holds("Object.keys(v8).join() === 'startGCProfiler,stopGCProfiler,discardGCProfiler' && Object.getPrototypeOf(v8) === null"));
    CHECK(lk_collection_observer == NULL);
    js("globalThis.a = v8.startGCProfiler(); globalThis.b = v8.startGCProfiler(); 0");
    CHECK(lk_collection_observer != NULL);
    lk_collection_observer(rt, false);
    collections = 5;
    lk_collection_observer(rt, true);
    js("globalThis.events = v8.stopGCProfiler(a); v8.discardGCProfiler(b); 0");
    CHECK(lk_collection_observer == NULL);
    CHECK(holds("events = events.filter(e => e.usedBefore === 1000 && e.usedAfter === 1005), events.length === 1 && events[0].isFullCollection === true"));
    CHECK(holds("events[0].cost >= 0 && events[0].capacityBefore === 2005 && events[0].capacityAfter === 2005 && events[0].externalBefore === 35 && events[0].externalAfter === 35"));
    CHECK(holds("v8.stopGCProfiler(a) === undefined && v8.stopGCProfiler(99) === undefined && v8.discardGCProfiler(99) === undefined"));
    collections = 0;
}

static void collections_of_the_engine(void)
{
    js("globalThis.c = v8.startGCProfiler(); 0");
    JS_SetGCThreshold(rt, 1);
    js("for (let i = 0; i < 50; i++) { const a = {}; a.a = a } globalThis.events = v8.stopGCProfiler(c); 0");
    CHECK(holds("events.length > 0 && events.every(e => e.cost >= 0)"));
    CHECK(rt->collection_hook == NULL);
}

static void ends_with_a_profiler_running(void)
{
    Bun__startCPUProfiler(rt);
    js("globalThis.c = v8.startGCProfiler(); for (let i = 0; i < 1e6; i++); v8 = events = undefined");
}

RUN_TESTS({ "the V8 form is consistent", v8_form_is_consistent },
    { "the V8 form names what holds what", v8_form_names_what_holds_what },
    { "a function of an image weighs what the runtime has", a_function_of_an_image_weighs_what_the_runtime_has },
    { "numbers stay from one snapshot to the next", numbers_stay_from_one_snapshot_to_the_next },
    { "precise coverage", precise_coverage },
    { "the process of a realm has its own class", the_process_of_a_realm_has_its_own_class },
    { "a symbol that is a weak key is one node", a_symbol_that_is_a_weak_key_is_one_node },
    { "fields of native code have names", fields_of_native_code_have_names },
    { "arguments and counting", arguments_and_counting },
    { "the Inspector form", inspector_form },
    { "gives strings to Bun", gives_strings_to_bun },
    { "CPU profile", cpu_profile },
    { "CPU profile without samples and idle time", cpu_profile_without_samples_and_idle_time },
    { "a loop without calls has its own lines", a_loop_without_calls_has_its_own_lines },
    { "inspector bindings", inspector_bindings },
    { "sampling profiler of bun:jsc", sampling_profiler_of_bun_jsc },
    { "a stack trace shows whole and displayed names", a_stack_trace_shows_whole_and_displayed_names },
    { "closures of one function show their own displayed names", closures_of_one_function_show_their_own_displayed_names },
    { "a long displayed name is read once", a_long_displayed_name_is_read_once },
    { "collections of node:v8", collections_of_node_v8 },
    { "collections of the engine", collections_of_the_engine },
    { "ends with a profiler running", ends_with_a_profiler_running })
