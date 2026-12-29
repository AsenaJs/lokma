#include "harness.h"
#include "../glue/native_modules.c"

LkValue ByteRangeMapping__findExecutedLines(JSContext *context, const BunString *source_url, bool ignore_source_map)
{
    return LK_NULL;
}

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

JSAtom lk_lazy_made_name(JSContext *ctx, JSValueConst object, uint32_t *index)
{
    return JS_ATOM_NULL;
}

JSValueConst lk_process_properties(JSContext *ctx, JSValueConst object)
{
    return object;
}

LkValue lk_heap_snapshot(JSContext *realm, LkCallFrame *frame)
{
    return js("'snapshot'");
}

#define STAND_IN_PROFILER(name)                          \
    LkValue name(JSContext *realm, LkCallFrame *frame)   \
    {                                                    \
        return js("'" #name "'");                        \
    }
STAND_IN_PROFILER(lk_profiler_start_sampling)
STAND_IN_PROFILER(lk_profiler_stack_traces)
STAND_IN_PROFILER(lk_profiler_profile)
STAND_IN_PROFILER(lk_profiler_start_remote_debugger)

static int collections, weak_refs_released;
static JSContext *drained;
static int jobs_drained;
static bool draining_stops;

size_t lk_vm_heap_size(JSRuntime *engine)
{
    return 100 + collections;
}

static size_t heap_capacity = 200;

size_t JSC__VM__heapCapacity(JSRuntime *engine)
{
    return heap_capacity;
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

void JSC__VM__drainMicrotasks(JSRuntime *engine)
{
    drained = NULL;
    jobs_drained++;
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

static char time_zone[64];

bool JSGlobalObject__setTimeZone(JSContext *realm, const EncodedSlice *zone)
{
    static const char *const known[] = { "", "UTC", "GMT", "Europe/Istanbul" };
    for (size_t i = 0; i < countof(known); i++) {
        if (strlen(known[i]) == zone->len && !memcmp((const void *)((uintptr_t)zone->ptr & LK_SLICE_POINTER), known[i], zone->len)) {
            strcpy(time_zone, known[i]);
            return true;
        }
    }
    return false;
}

static JSClassID instance_class;
static size_t instance_struct_size = 40;

static size_t reports_the_struct(const void *payload)
{
    return *(const size_t *)payload;
}

static size_t reports_twice_the_struct(const void *payload)
{
    return 2 * reports_the_struct(payload);
}

static const BindgenClass base_type = { .cell_size = 24, .struct_size = &instance_struct_size, .estimated_size = reports_the_struct };
static const BindgenClass both_type
    = { .cell_size = 24, .struct_size = &instance_struct_size, .estimated_size = reports_the_struct, .memory_cost = reports_twice_the_struct };
static const BindgenClass derived_type = { .base = &base_type, .cell_size = 100 };
static const BindgenClass silent_type = { .cell_size = 32 };
static const BindgenClass *instance_type;
static size_t instance_payload = 1000;
static bool instance_has_no_payload;

const BindgenClass *bindgen_class_of(LkValue v)
{
    return JS_GetClassID(lk_decode(v)) == instance_class ? instance_type : NULL;
}

void *bindgen_payload(LkValue v, const BindgenClass *type)
{
    return instance_has_no_payload ? NULL : &instance_payload;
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
}

static void gives_what_the_engine_can_answer(void)
{
    give("jsc", lk_native_module_BunJSC(ctx));
    CHECK(holds("Object.keys(jsc).length === 37 && Object.entries(jsc).every(([name, f]) => f.name === name && f.length === 1)"));
    CHECK(holds("Object.keys(jsc).join(' ') === 'bytecodeOrderStats callerSourceOrigin jscDescribe jscDescribeArray drainMicrotasks edenGC fullGC gcAndSweep getRandomSeed heapSize heapStats startSamplingProfiler samplingProfilerStackTraces noInline isRope memoryUsage noFTL noOSRExitFuzzing numberOfDFGCompiles optimizeNextInvocation releaseWeakRefs reoptimizationRetryCount setRandomSeed startRemoteDebugger totalCompileTime getProtectedObjects generateHeapSnapshotForDebugging profile setTimeZone serialize deserialize estimateShallowMemoryUsageOf percentAvailableMemoryInUse describe describeArray setTimezone codeCoverageForFile'"));
    CHECK(holds("jsc.serialize() === 'serialized' && jsc.deserialize() === 'deserialized' && jsc.generateHeapSnapshotForDebugging() === 'snapshot'"));
    CHECK(holds("jsc.percentAvailableMemoryInUse() === null && jsc.heapSize() === 100"));
    CHECK(holds("jsc.gcAndSweep() === 101 && jsc.fullGC() === 102 && jsc.edenGC() === 103"));
    CHECK(holds("jsc.releaseWeakRefs() === undefined") && weak_refs_released == 1);
    CHECK(holds("JSON.stringify(jsc.memoryUsage()) === '{\"current\":11,\"peak\":12,\"currentCommit\":13,\"peakCommit\":14,\"pageFaults\":15}'"));
    CHECK(holds("jsc.drainMicrotasks() === undefined") && drained == ctx && jobs_drained == 1);
    draining_stops = true;
    CHECK(js("jsc.drainMicrotasks()") == LK_EMPTY);
    CHECK(threw("TypeError"));
    draining_stops = false;
}

static void answers_as_a_bun_without_a_jit(void)
{
    CHECK(holds("[jsc.noInline, jsc.noFTL, jsc.noOSRExitFuzzing, jsc.optimizeNextInvocation].every(f => f() === undefined && f(f) === undefined && f(1) === undefined)"));
    CHECK(holds("globalThis.plain = function () {}; [plain, () => 1, class {}, async () => {}, function* () {}, async function* () {}, ({ m() {} }).m]"
                ".every(f => jsc.numberOfDFGCompiles(f) === 1000000)"));
    CHECK(holds("[Math.max, plain.bind(), new Proxy(plain, {}), {}, 1, 'plain', undefined, null].every(v => jsc.numberOfDFGCompiles(v) === 0)"));
    CHECK(holds("jsc.numberOfDFGCompiles() === undefined && jsc.reoptimizationRetryCount() === undefined"));
    CHECK(holds("jsc.reoptimizationRetryCount(plain) === 0 && jsc.reoptimizationRetryCount(1) === 0"));
    CHECK(holds("jsc.totalCompileTime() === 0 && jsc.totalCompileTime(plain) === 0 && jsc.bytecodeOrderStats() === null"));
}

static void describes_values(void)
{
    CHECK(holds("jsc.describe !== jsc.jscDescribe && jsc.describe() === undefined"));
    CHECK(holds("[undefined, null, true, false].map(v => jsc.describe(v)).join() === 'Undefined,Null,True,False'"));
    CHECK(holds("jsc.jscDescribe(1) === 'Int32: 1' && jsc.jscDescribe(-5) === 'Int32: -5'"));
    CHECK(holds("jsc.jscDescribe(Math.fround(1)) === 'Int32: 1'"));
    CHECK(holds("jsc.jscDescribe(-0) === 'Double: -9223372036854775808, -0.000000' && jsc.jscDescribe(1.5) === 'Double: 4609434218613702656, 1.500000'"));
    CHECK(holds("jsc.jscDescribe(1.7976931348623157e308).endsWith('.000000')"));
    CHECK(holds("jsc.jscDescribe(5n) === 'BigInt[short]: 5' && jsc.jscDescribe(-5n) === 'BigInt[short]: -5'"));
    CHECK(holds("/^BigInt\\[heap-allocated\\]: addr=0x[0-9a-f]+, length=\\d+, sign=false$/.test(jsc.jscDescribe(2n ** 200n))"));
    CHECK(holds("jsc.jscDescribe(-(2n ** 200n)).endsWith('sign=true')"));
    CHECK(holds("/^Symbol: 0x[0-9a-f]+$/.test(jsc.jscDescribe(Symbol('s')))"));
    CHECK(holds("jsc.jscDescribe('abc') === 'String (atomic),8Bit:(1),length:(3): abc'"));
    CHECK(holds("jsc.jscDescribe('\\u0161\\u20ac') === 'String (atomic),8Bit:(0),length:(2): \\u0161\\u20ac'"));
    CHECK(holds("jsc.jscDescribe(String(123456789)) === 'String,8Bit:(1),length:(9): 123456789'"));
    CHECK(holds("jsc.jscDescribe('a\\0b') === 'String (atomic),8Bit:(1),length:(3): a\\0b'"));
}

static void leaves_marks_of_ours_out_of_a_description(void)
{
    JSValue symbol = JS_NewPrivateSymbol(ctx, "vmContext");
    JSAtom mark = JS_ValueToAtom(ctx, symbol);
    JSValue object = JS_NewObject(ctx);
    CHECK(JS_DefinePropertyValue(ctx, object, mark, JS_TRUE, 0) >= 0);
    JS_FreeAtom(ctx, mark);
    JS_FreeValue(ctx, symbol);
    give("marked", lk_own(ctx, object));
    CHECK(holds("jsc.jscDescribe(marked).includes(', {}')"));
    CHECK(holds("class Named { #x = 1; static read = o => o.#x } jsc.jscDescribe(new Named()).includes('{#x:0}')"));
    js("marked = undefined");
}

static void names_the_class_where_javascriptcore_does(void)
{
    CHECK(holds("[[Promise.resolve(1), 'Promise'], [[], 'Array'], [() => 1, 'Function'], [new Proxy({}, {}), 'ProxyObject']]"
                ".every(([value, name]) => /^Object: .*?\\[0x[0-9a-f]+\\/\\d+, (\\w+),/.exec(jsc.describe(value))?.[1] === name)"));
    CHECK(holds("globalThis.lazy = function () {}; !jsc.jscDescribe(lazy).includes('prototype:') && !!lazy.prototype && jsc.jscDescribe(lazy).includes('prototype:')"));
}

static void describes_a_rope_without_reading_it(void)
{
    CHECK(holds("globalThis.half = 'y'.repeat(9000); globalThis.tied = half + half; jsc.jscDescribe(tied) === 'String (rope) (unresolved),8Bit:(1),length:(18000)'"));
    CHECK(holds("jsc.isRope(tied)"));
    CHECK(holds("globalThis.wide = '\\u0161' + half + half; jsc.jscDescribe(wide) === 'String (rope) (unresolved),8Bit:(0),length:(18001)'"));
    CHECK(holds("tied.charCodeAt(9000) === 121 && jsc.jscDescribe(tied) === 'String,8Bit:(1),length:(18000): ' + tied"));
}

static void describes_an_object_by_its_shape(void)
{
    CHECK(holds("globalThis.number = text => /StructureID: (\\d+)$/.exec(jsc.jscDescribe(text))[1]; "
                "globalThis.first = { a: 1, b: 2 }; globalThis.second = { a: 3, b: 4 }; "
                "number(first) === number(second) && number(first) !== number({ b: 1 })"));
    CHECK(holds("/^Object: 0x[0-9a-f]+ \\(Structure 0x[0-9a-f]+:\\[0x[0-9a-f]+\\/\\d+, Object, \\{a:0, b:1\\}, Proto:0x[0-9a-f]+\\]\\), StructureID: \\d+$/.test(jsc.jscDescribe(first))"));
    CHECK(holds("/0x[0-9a-f]+/.exec(jsc.jscDescribe(first))[0] === /0x[0-9a-f]+/.exec(jsc.jscDescribe(first))[0]"));
    CHECK(holds("/0x[0-9a-f]+/.exec(jsc.jscDescribe(first))[0] !== /0x[0-9a-f]+/.exec(jsc.jscDescribe(second))[0]"));
    CHECK(holds("delete first.a; jsc.jscDescribe(first).includes('{b:')"));
    CHECK(holds("jsc.jscDescribe({ [Symbol('key')]: 1, '\\u0161': 2 }).includes('{key:0, \\u0161:1}')"));
    CHECK(holds("!jsc.jscDescribe(Object.create(null)).includes('Proto') && jsc.jscDescribe(Object.create(null)).includes(', Object, {}')"));
    CHECK(holds("/\\{(.*?)\\}/.exec(jsc.jscDescribe({}))[1] === ''"));
    CHECK(holds("[[[], 'Array'], [new Map, 'Map'], [new Date, 'Date'], [() => 1, 'Function'], [new Proxy({}, { get() { throw 1 } }), 'ProxyObject'], "
                "[new Uint8Array(1), 'Uint8Array']].every(([v, name]) => jsc.jscDescribe(v).includes(`, ${name}, `))"));
}

static void describes_the_elements_of_an_array(void)
{
    CHECK(holds("jsc.describeArray !== jsc.jscDescribeArray && jsc.jscDescribeArray() === undefined"));
    CHECK(holds("[1, 'a', 1n, null, undefined, Symbol()].every(v => jsc.jscDescribeArray(v) === '<not object>')"));
    CHECK(holds("[{}, { 0: 1, length: 1 }, new Uint8Array(4), () => 1].every(v => jsc.jscDescribeArray(v) === '<Elements: (nil); public length: 0; vector length: 0>')"));
    CHECK(holds("globalThis.parts = v => /^<Elements: (0x[0-9a-f]+|\\(nil\\)); public length: (\\d+); vector length: (\\d+)>$/.exec(jsc.describeArray(v)).slice(1); "
                "const [at, length, room] = parts([1, 2, 3]); at.startsWith('0x') && length === '3' && +room >= 3"));
    CHECK(holds("const sparse = []; sparse[100000] = 1; parts(sparse).join() === '(nil),100001,0'"));
    CHECK(holds("const huge = []; huge.length = 4294967295; parts(huge)[1] === '4294967295'"));
    CHECK(holds("const long = []; long.length = 100; parts(long)[1] === '100' && +parts(long)[2] < 100"));
}

static double size_of(const char *expression)
{
    char source[256];
    snprintf(source, sizeof(source), "jsc.estimateShallowMemoryUsageOf(%s)", expression);
    double size = -1;
    JS_ToFloat64(ctx, &size, lk_decode(js(source)));
    return size;
}

static void estimates_what_a_value_holds(void)
{
    static const char *const without_cell[] = { "", "undefined", "null", "1", "1.5", "true", "5n" };
    for (size_t i = 0; i < countof(without_cell); i++)
        CHECK(size_of(without_cell[i]) == 0);
    CHECK(size_of("'a'.repeat(100)") == size_of("''") + 100);
    CHECK(size_of("'\\u0161'.repeat(100)") == size_of("''") + 200 - 1);
    CHECK(size_of("half + half") == sizeof(JSStringRope));
    CHECK(size_of("Symbol('abc')") > 0 && size_of("2n ** 200n") > size_of("2n ** 70n"));
    CHECK(size_of("({})") >= sizeof(JSObject));
    CHECK(size_of("({ a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8 })") > size_of("({})"));
    CHECK(size_of("({ a: 'x'.repeat(1000) })") == size_of("({ a: 1 })"));
    CHECK(size_of("new Array(1000).fill(1)") >= size_of("[]") + 1000 * sizeof(JSValue));
    CHECK(size_of("new ArrayBuffer(1000)") >= size_of("new ArrayBuffer(0)") + 1000);
    CHECK(size_of("new SharedArrayBuffer(1000)") >= 1000);
    CHECK(size_of("new Uint8Array(1000)") == size_of("new Uint8Array(1)"));
    CHECK(size_of("new Map([[1, 2], [3, 4]])") > size_of("new Map"));
    CHECK(size_of("new Set([1, 2])") > size_of("new Set"));
    CHECK(size_of("(function () { let a = 1, b = 2; return () => a + b })()") > size_of("() => 1"));
    CHECK(size_of("plain.bind(null, 1, 2, 3)") > size_of("plain.bind(null)"));
    CHECK(size_of("Promise.resolve()") >= sizeof(JSObject) && size_of("Promise.resolve()") <= size_of("({})") && size_of("Math.max") >= sizeof(JSObject));
    CHECK(size_of("(function () { return arguments })(1, 2, 3)") > size_of("(function () { return arguments })()"));
}

static void adds_what_a_generated_class_reports(void)
{
    JSClassDef definition = { .class_name = "Reporting" };
    JS_NewClassID(rt, &instance_class);
    JS_NewClass(rt, instance_class, &definition);
    JSValue object = JS_NewObjectClass(ctx, instance_class);
    static int opaque;
    JS_SetOpaque(object, &opaque);
    give("reporting", lk_own(ctx, object));
    instance_type = NULL;
    double plain = size_of("reporting");
    size_t instance = offsetof(LkInstance, class_info);
    instance_type = &silent_type;
    CHECK(size_of("reporting") == plain + instance + 32);
    instance_type = &base_type;
    CHECK(size_of("reporting") == plain + instance + 24 + 40 + 1000);
    instance_type = &both_type;
    CHECK(size_of("reporting") == plain + instance + 24 + 40 + 2000);
    instance_type = &derived_type;
    CHECK(size_of("reporting") == plain + instance + 100 + 1000);
    instance_has_no_payload = true;
    CHECK(size_of("reporting") == plain + instance + 100);
    instance_has_no_payload = false;
    const JSObject *cell = JS_VALUE_GET_OBJ(object);
    instance_type = NULL;
    CHECK(lk_instance_memory(cell) == 0);
    instance_type = &silent_type;
    CHECK(lk_instance_memory(cell) == 0);
    instance_type = &base_type;
    CHECK(lk_instance_memory(cell) == 40 + 1000);
    instance_type = &both_type;
    CHECK(lk_instance_memory(cell) == 40 + 2000);
    instance_type = &derived_type;
    CHECK(lk_instance_memory(cell) == 1000);
    instance_has_no_payload = true;
    CHECK(lk_instance_memory(cell) == 0);
    instance_has_no_payload = false;
    instance_type = &base_type;
    JS_SetOpaque(object, NULL);
    CHECK(size_of("reporting") == plain);
    js("delete globalThis.reporting");
}

static void seeds_math_random(void)
{
    CHECK(holds("const seed = jsc.getRandomSeed(); Number.isInteger(seed) && seed >= 0 && seed < 2 ** 32 && jsc.getRandomSeed() === seed"));
    CHECK(holds("jsc.setRandomSeed(jsc.getRandomSeed()) === undefined"));
    CHECK(holds("globalThis.draw = seed => { jsc.setRandomSeed(seed); return [Math.random(), Math.random(), Math.random()].join() }; draw(7) === draw(7)"));
    CHECK(holds("draw(7) !== draw(8) && draw(0) === draw() && new Set(draw(0).split(',')).size === 3"));
    CHECK(holds("jsc.setRandomSeed(5); Math.random(); jsc.getRandomSeed() === 5"));
    CHECK(holds("[[-1, 4294967295], [2 ** 32 + 7, 7], ['12', 12], [1.9, 1], [undefined, 0]].every(([given, kept]) => (jsc.setRandomSeed(given), jsc.getRandomSeed() === kept))"));
    CHECK(js("jsc.setRandomSeed(1n)") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(js("jsc.setRandomSeed({ valueOf() { throw new RangeError() } })") == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("jsc.getRandomSeed() === 0"));
}

static void sets_the_time_zone(void)
{
    CHECK(holds("jsc.setTimeZone !== jsc.setTimezone && jsc.setTimeZone('Europe/Istanbul') === 'Europe/Istanbul'") && !strcmp(time_zone, "Europe/Istanbul"));
    CHECK(holds("jsc.setTimezone('UTC') === 'Etc/UTC' && jsc.setTimeZone('GMT') === 'Etc/GMT' && jsc.setTimeZone('') === ''") && !*time_zone);
    static const char *const refused[] = { "jsc.setTimeZone()", "jsc.setTimeZone(1)", "jsc.setTimeZone(new String('UTC'))" };
    for (size_t i = 0; i < countof(refused); i++) {
        CHECK(js(refused[i]) == LK_EMPTY);
        CHECK(threw("TypeError") && holds("thrown.message === 'setTimeZone requires a timezone string'"));
    }
    CHECK(js("jsc.setTimeZone('Nope/Zone')") == LK_EMPTY);
    CHECK(threw("TypeError") && holds("thrown.message === 'Invalid timezone: \"Nope/Zone\"'"));
    CHECK(js("jsc.setTimeZone('Nope\\0Zone')") == LK_EMPTY);
    CHECK(threw("TypeError") && holds("thrown.message === 'Invalid timezone: \"Nope\\0Zone\"'"));
    CHECK(js("jsc.setTimeZone(half + '\\u0161')") == LK_EMPTY);
    CHECK(threw("TypeError") && holds("thrown.message === `Invalid timezone: \"${half}\\u0161\"`"));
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
    CHECK(holds("stats.objectTypeCounts.Function > 100 && Object.keys(stats.objectTypeCounts).find(name => name !== 'string' && name !== 'Structure') === 'Function'"));
    CHECK(holds("Object.entries(stats.objectTypeCounts).reduce((sum, [name, count]) => name === 'string' || name === 'Structure' ? sum : sum + count, 0) === stats.objectCount"));
    CHECK(holds("stats.objectTypeCounts.Structure > 0"));
    CHECK(holds("globalThis.held = Array.from({ length: 1000 }, (_, i) => 'held ' + i); jsc.heapStats().objectTypeCounts.string - stats.objectTypeCounts.string >= 1000"));
    CHECK(holds("const before = jsc.heapStats().objectTypeCounts.string; globalThis.again = Array(1000).fill('held ' + 7); jsc.heapStats().objectTypeCounts.string - before < 10"));
    CHECK(holds("const unpassed = jsc.heapStats().objectTypeCounts.string; globalThis.passed = (function (a) { return arguments })(...Array.from({ length: 1000 }, (_, i) => 'passed ' + i)); jsc.heapStats().objectTypeCounts.string - unpassed >= 1000"));
    CHECK(holds("const fast = jsc.heapStats().objectTypeCounts.string; Object.defineProperty(passed, 'more', { get() {} }); delete passed[0]; const slow = jsc.heapStats().objectTypeCounts.string; Math.abs(slow - fast) < 10"));
    CHECK(holds("Object.values(stats.objectTypeCounts).every((count, i, all) => !i || count <= all[i - 1])"));
    CHECK(holds("const { Map, Set, string, symbol, BigInt } = stats.protectedObjectTypeCounts; Map === 2 && Set === 1 && string === 1 && symbol === 1 && BigInt === 1"));
    CHECK(holds("Object.keys(stats.protectedObjectTypeCounts)[0] === 'Map' && stats.protectedObjectCount === 7"));
    CHECK(holds("stats.globalObjectCount === 1 && stats.protectedGlobalObjectCount === 1"));
    JSValue record = JS_Eval(ctx, "export const one = 1", strlen("export const one = 1"), "one-record.js", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(!JS_IsException(record) && holds("jsc.heapStats().objectTypeCounts.ModuleRecord === 1"));
    CHECK(holds("!('ModuleNamespaceObject' in jsc.heapStats().objectTypeCounts)"));
    JSValue evaluated = JS_EvalFunction(ctx, JS_DupValue(ctx, record));
    CHECK(!JS_IsException(evaluated));
    JS_FreeValue(ctx, evaluated);
    JSValue namespace = JS_GetModuleNamespace(ctx, JS_VALUE_GET_PTR(record));
    CHECK(!JS_IsException(namespace) && holds("jsc.heapStats().objectTypeCounts.ModuleNamespaceObject === 1"));
    JS_FreeValue(ctx, namespace);
    JSValue deferred = JS_NewObjectClass(ctx, JS_CLASS_DEFERRED_MODULE_NS);
    CHECK(!JS_IsException(deferred) && holds("jsc.heapStats().objectTypeCounts.ModuleNamespaceObject === 2"));
    JS_FreeValue(ctx, deferred);
    JS_FreeValue(ctx, record);
    JSContext *shared = lk_context_share(ctx, JS_UNDEFINED);
    CHECK(holds("(globalThis.stats = jsc.heapStats()).objectTypeCounts.GlobalObject === 1 && stats.globalObjectCount === 1"));
    lk_context_release(shared);
    CHECK(holds("stats.heapCapacity === 200 && stats.extraMemorySize === 5000000000 && stats.mimalloc.pages === 3 && !('mimallocDump' in stats)"));
    heap_capacity = 50;
    CHECK(holds("jsc.heapStats().heapCapacity === jsc.heapStats().heapSize"));
    heap_capacity = 200;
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
    { "answers as a Bun without a JIT", answers_as_a_bun_without_a_jit },
    { "describes values", describes_values },
    { "leaves marks of ours out of a description", leaves_marks_of_ours_out_of_a_description },
    { "names the class where JavaScriptCore does", names_the_class_where_javascriptcore_does },
    { "describes a rope without reading it", describes_a_rope_without_reading_it },
    { "describes an object by its shape", describes_an_object_by_its_shape },
    { "describes the elements of an array", describes_the_elements_of_an_array },
    { "estimates what a value holds", estimates_what_a_value_holds },
    { "adds what a generated class reports", adds_what_a_generated_class_reports },
    { "seeds Math.random", seeds_math_random },
    { "sets the time zone", sets_the_time_zone },
    { "names the script that calls", names_the_script_that_calls },
    { "counts the heap", counts_the_heap },
    { "orders counts as JavaScriptCore", orders_counts_as_javascriptcore })
