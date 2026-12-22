#include "harness.h"
#include "../glue/native_modules.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static bool making_fails;

static LkValue exports_with(const char *source)
{
    return making_fails ? lk_own(ctx, JS_ThrowTypeError(ctx, "no")) : js(source);
}

LkValue Bun__NativeModule__utilTypes(JSContext *realm)
{
    return exports_with("({ default: { isDate: 1 }, isDate: 1 })");
}

LkValue Bun__NativeModule__constants(JSContext *realm)
{
    return exports_with("({ default: Object.freeze({ SIGINT: 2 }), SIGINT: 2 })");
}

LkValue Bun__NativeModule__abortController(JSContext *realm)
{
    return exports_with("({ default: class AbortController {}, __esModule: true })");
}

JSValue lk_realm_object(JSContext *realm, LkRealmObject object)
{
    if (making_fails)
        return JS_ThrowTypeError(realm, "no");
    return JS_NewString(realm, object == LK_REALM_PROCESS ? "process" : object == LK_REALM_BUN ? "Bun" : "?");
}

LkValue bindgen_StructuredClone_jsSerialize(JSContext *realm, LkCallFrame *frame)
{
    return js("'serialized'");
}

LkValue bindgen_StructuredClone_jsDeserialize(JSContext *realm, LkCallFrame *frame)
{
    return js("'deserialized'");
}

BunString URL__getFileURLString(const BunString *path)
{
    JSValue value = lk_from_bun(ctx, path);
    JSValue href = JS_ConcatString3(ctx, "file://", value, "");
    BunString result = lk_to_bun(ctx, href);
    JS_FreeValue(ctx, href);
    return result;
}

LkValue lk_heap_snapshot(JSContext *realm, LkCallFrame *frame)
{
    return js("'snapshot'");
}

static int collections, weak_refs_released;
static JSContext *drained;
static bool draining_stops;

size_t JSC__VM__heapSize(JSRuntime *engine)
{
    return 100 + collections;
}

size_t JSC__VM__heapCapacity(JSRuntime *engine)
{
    return 200;
}

size_t JSC__VM__extraMemorySize(JSRuntime *engine)
{
    return 5000000000;
}

size_t JSC__VM__runGC(JSRuntime *engine, bool sync)
{
    collections += sync;
    return 0;
}

void JSC__VM__releaseWeakRefs(JSRuntime *engine)
{
    weak_refs_released++;
}

uint8_t JSC__JSGlobalObject__drainMicrotasks(JSContext *realm)
{
    drained = realm;
    if (draining_stops)
        JS_ThrowTypeError(realm, "stopped");
    return 0;
}

JSContext *lk_realm_default(JSContext *realm)
{
    return ctx;
}

static LkValue strong_values[8];
static size_t strong_count;

LkValue *lk_strong_values(JSRuntime *engine, size_t *count)
{
    LkValue *copy = malloc(sizeof(strong_values));
    memcpy(copy, strong_values, sizeof(strong_values));
    *count = strong_count;
    return copy;
}

int getRSS(size_t *rss)
{
    *rss = 11;
    return 0;
}

int getPeakRSS(size_t *peak)
{
    *peak = 12;
    return 0;
}

void mi_free(void *pointer)
{
    free(pointer);
}

void mi_collect(bool force)
{
}

void mi_process_info(size_t *elapsed, size_t *user, size_t *system, size_t *rss, size_t *peak_rss, size_t *commit, size_t *peak_commit, size_t *page_faults)
{
    *rss = *peak_rss = 1;
    *commit = 13;
    *peak_commit = 14;
    *page_faults = 15;
}

static const char *stats_text = "{\"pages\": 3}";

char *mi_stats_json(void)
{
    return stats_text ? strdup(stats_text) : NULL;
}

char *mi_heap_dump_json(bool with_blocks, bool hide_addresses)
{
    return strdup(with_blocks ? "\"with blocks\"" : "\"without\"");
}

static void gives_the_default_export(void)
{
    give("types", lk_native_module_NodeUtilTypes(ctx));
    CHECK(holds("Object.keys(types).join() === 'isDate' && types.isDate === 1"));
    give("constants", lk_native_module_NodeConstants(ctx));
    CHECK(holds("Object.isFrozen(constants) && constants.SIGINT === 2"));
    give("controller", lk_native_module_AbortControllerModule(ctx));
    CHECK(holds("controller.name === 'AbortController'"));
    give("made", lk_native_module_NodeProcess(ctx));
    CHECK(holds("made === 'process'"));
    give("made", lk_native_module_BunObject(ctx));
    CHECK(holds("made === 'Bun'"));
}

static void passes_a_failure_on(void)
{
    static LkValue (*const makers[])(JSContext *) = { lk_native_module_NodeUtilTypes, lk_native_module_NodeConstants,
        lk_native_module_AbortControllerModule, lk_native_module_NodeProcess, lk_native_module_BunObject };
    making_fails = true;
    for (size_t i = 0; i < countof(makers); i++) {
        CHECK(makers[i](ctx) == LK_EMPTY);
        CHECK(threw("TypeError"));
    }
    making_fails = false;
}

static void nothing_was_compiled_ahead_of_time(void)
{
    BunString path = { .tag = LK_BUN_STRING_EMPTY };
    CHECK(!Bun__isCompiledProgramFile(&path) && !Bun__refusesCodeOutsideExecutable(ctx));
    CHECK(!lk_module_graph_context(ctx));
}

static void gives_what_the_engine_can_answer(void)
{
    give("jsc", lk_native_module_BunJSC(ctx));
    CHECK(holds("Object.keys(jsc).length === 15 && Object.entries(jsc).every(([name, f]) => f.name === name && f.length === 1)"));
    CHECK(holds("jsc.serialize() === 'serialized' && jsc.deserialize() === 'deserialized' && jsc.generateHeapSnapshotForDebugging() === 'snapshot'"));
    CHECK(holds("jsc.percentAvailableMemoryInUse() === null && jsc.heapSize() === 100"));
    CHECK(holds("jsc.gcAndSweep() === 101 && jsc.fullGC() === 102 && jsc.edenGC() === 103"));
    CHECK(holds("jsc.releaseWeakRefs() === undefined") && weak_refs_released == 1);
    CHECK(holds("JSON.stringify(jsc.memoryUsage()) === '{\"current\":11,\"peak\":12,\"currentCommit\":13,\"peakCommit\":14,\"pageFaults\":15}'"));
    CHECK(holds("jsc.drainMicrotasks() === undefined") && drained == ctx);
    draining_stops = true;
    CHECK(js("jsc.drainMicrotasks()") == LK_EMPTY);
    CHECK(threw("TypeError"));
    draining_stops = false;
}

static void tells_a_rope_until_it_is_read(void)
{
    CHECK(holds("globalThis.long = 'x'.repeat(9000); globalThis.rope = long + long; jsc.isRope(rope)"));
    CHECK(holds("!jsc.isRope(long) && !jsc.isRope('abcdefgh') && !jsc.isRope(5) && !jsc.isRope()"));
    CHECK(holds("rope.charCodeAt(9000) === 120 && !jsc.isRope(rope)"));
}

static LkValue run_as(const char *file, const char *source)
{
    return lk_own(ctx, JS_Eval(ctx, source, strlen(source), file, JS_EVAL_TYPE_GLOBAL));
}

static bool origin_is(const char *file, const char *source, const char *expected)
{
    give("origin", run_as(file, source));
    give("expected", lk_own(ctx, JS_NewString(ctx, expected)));
    return holds("origin === expected");
}

static void names_the_script_that_calls(void)
{
    const char *call = "jsc.callerSourceOrigin()";
    CHECK(origin_is("/app/a.js", call, "file:///app/a.js"));
    CHECK(origin_is("/app/\xc3\xa4.js", call, "file:///app/\xc3\xa4.js"));
    CHECK(origin_is("node:async_hooks", call, "builtin://node/async_hooks"));
    CHECK(origin_is("bun:sqlite", call, "builtin://bun/sqlite"));
    CHECK(origin_is("internal:shared", call, "builtin://internal:shared"));
    CHECK(origin_is("/app/b.js", "eval('jsc.callerSourceOrigin()')", "file:///app/b.js"));
    CHECK(origin_is("/app/c.js", "[1].map(jsc.callerSourceOrigin)[0]", "file:///app/c.js"));
    LkCallFrame frame = { .ctx = ctx };
    CHECK(native_modules_caller_source_origin(ctx, &frame) == LK_NULL);
}

static void counts_the_heap(void)
{
    js("globalThis.kept = [new Map, new Map, new Map]; globalThis.other = new Set");
    JSValue global = JS_GetGlobalObject(ctx);
    strong_values[0] = js("kept[0]");
    strong_values[1] = js("kept[1]");
    strong_values[2] = js("other");
    strong_values[3] = js("'a' + kept.length");
    strong_values[4] = js("Symbol('s')");
    strong_values[5] = js("2n ** 80n");
    strong_values[6] = lk_own(ctx, global);
    strong_count = 7;
    CHECK(holds("(globalThis.stats = jsc.heapStats()).objectTypeCounts.Map === 3 && stats.objectTypeCounts.Set === 1"));
    CHECK(holds("stats.objectTypeCounts.Function > 100 && Object.keys(stats.objectTypeCounts)[0] === 'Function'"));
    CHECK(holds("Object.values(stats.objectTypeCounts).reduce((a, b) => a + b) === stats.objectCount"));
    CHECK(holds("Object.values(stats.objectTypeCounts).every((count, i, all) => !i || count <= all[i - 1])"));
    CHECK(holds("const { Map, Set, string, symbol, BigInt } = stats.protectedObjectTypeCounts; Map === 2 && Set === 1 && string === 1 && symbol === 1 && BigInt === 1"));
    CHECK(holds("Object.keys(stats.protectedObjectTypeCounts)[0] === 'Map' && stats.protectedObjectCount === 7"));
    CHECK(holds("stats.globalObjectCount === 1 && stats.protectedGlobalObjectCount === 1"));
    CHECK(holds("stats.heapCapacity === 200 && stats.extraMemorySize === 5000000000 && stats.mimalloc.pages === 3 && !('mimallocDump' in stats)"));
    CHECK(holds("jsc.heapStats({ dump: true }).mimallocDump === 'without' && jsc.heapStats({ dump: 'blocks' }).mimallocDump === 'with blocks'"));
    CHECK(holds("jsc.heapStats({ dump: 'blocks\\0extra' }).mimallocDump === 'without'"));
    CHECK(holds("!('mimallocDump' in jsc.heapStats({ dump: 0 }))"));
    CHECK(holds("const found = jsc.getProtectedObjects(); found.length === 4 && found[0] === kept[0] && found[2] === other && found[3] === globalThis"));
    CHECK(js("jsc.heapStats({ get dump() { throw new RangeError() } })") == LK_EMPTY);
    CHECK(threw("RangeError"));
    stats_text = NULL;
    CHECK(holds("!('mimalloc' in jsc.heapStats())"));
    strong_count = 0;
    CHECK(holds("jsc.getProtectedObjects().length === 0 && Object.keys(jsc.heapStats().protectedObjectTypeCounts).length === 0"));
    js("delete globalThis.stats; delete globalThis.kept; delete globalThis.jsc");
}

static void orders_counts_as_javascriptcore(void)
{
    NativeModulesTypeCount counts[] = { { "Map", 1 }, { "MapIterator", 1 }, { "Array", 1 }, { "Set", 2 } };
    qsort(counts, countof(counts), sizeof(*counts), native_modules_compare_counts);
    CHECK(!strcmp(counts[0].name, "Set") && !strcmp(counts[1].name, "Array") && !strcmp(counts[2].name, "MapIterator") && !strcmp(counts[3].name, "Map"));
}

RUN_TESTS({ "gives the default export", gives_the_default_export },
    { "passes a failure on", passes_a_failure_on },
    { "nothing was compiled ahead of time", nothing_was_compiled_ahead_of_time },
    { "gives what the engine can answer", gives_what_the_engine_can_answer },
    { "tells a rope until it is read", tells_a_rope_until_it_is_read },
    { "names the script that calls", names_the_script_that_calls },
    { "counts the heap", counts_the_heap },
    { "orders counts as JavaScriptCore", orders_counts_as_javascriptcore })
