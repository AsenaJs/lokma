#include "harness.h"
#include "../glue/testing.c"

#include <unistd.h>

static int destroyed;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    destroyed++;
    free(impl);
}

static const char *kernel = "";
static size_t kernel_answer;
static const void *kernel_table;

#define KERNEL(name, parameters, value) \
    size_t highway_##name parameters    \
    {                                   \
        kernel = #name;                 \
        return value;                   \
    }

KERNEL(index_of_char, (const uint8_t *text, size_t length, uint8_t byte), byte)
KERNEL(last_index_of_char, (const uint8_t *text, size_t length, uint8_t byte), length)
KERNEL(index_of_not_char, (const uint8_t *text, size_t length, uint8_t byte), kernel_answer)
KERNEL(count_char, (const uint8_t *text, size_t length, uint8_t byte), kernel_answer)
KERNEL(line_starts, (const uint8_t *text, size_t length, uint32_t *out), (out[0] = 7, 1))
KERNEL(index_of_any_char, (const uint8_t *text, size_t length, const uint8_t *chars, size_t count), count)
KERNEL(last_index_of_any_char, (const uint8_t *text, size_t length, const uint8_t *chars, size_t count), count)
KERNEL(index_of_untidy_slash, (const uint8_t *path, size_t length), length)
KERNEL(index_of_untidy_slash_or_non_ascii, (const uint8_t *path, size_t length), length)
KERNEL(last_index_of_slash, (const uint8_t *path, size_t length), length)
KERNEL(last_index_of_slash_or_dot, (const uint8_t *path, size_t length), length)
KERNEL(common_prefix_length, (const uint8_t *a, const uint8_t *b, size_t length), length)
KERNEL(count_slashes, (const uint8_t *path, size_t length), length)
KERNEL(memrmem, (const uint8_t *text, size_t length, const uint8_t *needle, size_t count), kernel_answer)
KERNEL(memmem16, (const uint16_t *text, size_t length, const uint16_t *needle, size_t count), length * 100 + count)
KERNEL(memrmem16, (const uint16_t *text, size_t length, const uint16_t *needle, size_t count), (size_t)-1)
KERNEL(byte_set_prefix_length, (const uint8_t *text, size_t length, const uint8_t *set), length)

void *highway_memmem(const uint8_t *text, size_t length, const uint8_t *needle, size_t count)
{
    kernel = "memmem";
    return needle[0] == 'x' ? NULL : (void *)(text + 2);
}

void highway_scanner_run_stops(const uint8_t *text, size_t length, uint8_t *out, size_t plane)
{
    kernel = "scanner_run_stops";
    kernel_answer = plane;
}

void highway_odd_blocks(const uint8_t *text, size_t length, uint64_t *out)
{
    kernel = "odd_blocks";
    kernel_table = out;
}

void highway_byte_bits(const uint8_t *text, size_t length, uint8_t byte, uint64_t *out)
{
    kernel = "byte_bits";
    out[0] = byte;
}

#if defined(__x86_64__)
bool highway_zstd_is_quicker(void)
{
    kernel = "zstd_is_quicker";
    return true;
}

bool highway_zstd_count_bytes(const uint8_t *bytes, size_t length, uint32_t *counts)
{
    kernel = "zstd_count_bytes";
    counts[0] += length;
    return true;
}

bool highway_zstd_write_codes(const uint8_t *symbols, size_t count, const uint16_t *codes, uint8_t *out, size_t room, uint64_t *written)
{
    kernel = "zstd_write_codes";
    written[0] = room;
    return false;
}
#endif

uint64_t highway_xxhash3_64(const uint8_t *input, size_t length, uint64_t seed)
{
    return seed * 1000 + length;
}

static bool leaks;
static LkStringImpl *leaked[2];
static int leaked_count;

static void leak(LkStringImpl *impl)
{
    lk_impl_ref(impl);
    leaked[leaked_count++] = impl;
}

static BunString testing_text(const uint8_t *characters, size_t length)
{
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create(characters, length, false) };
}

BunString BunString__fromLatin1(const uint8_t *characters, size_t length)
{
    return testing_text(characters, length);
}

BunString BunString__tryCreateAtom(const uint8_t *characters, size_t length)
{
    return testing_text(characters, length);
}

BunString BunString__threadIsolatedCopy(const BunString *string)
{
    if (leaks)
        leak(string->impl.wtf);
    return testing_text(string->impl.wtf->characters, string->impl.wtf->length);
}

void BunString__makeThreadShareable(BunString *string)
{
    LkStringImpl *previous = string->impl.wtf;
    string->impl.wtf = lk_impl_create(previous->characters, previous->length, false);
    if (leaks)
        leak(previous);
    lk_impl_deref(previous);
}

static int emitted;
static bool is_watched;

void Bun__MemoryPressure__emit(JSContext *context, int32_t level)
{
    emitted = emitted * 10 + level;
}

bool Bun__MemoryPressure__isInstalled(JSContext *context)
{
    return is_watched;
}

bool lk_lazy_has_waiting(JSContext *context, JSValueConst object)
{
    JSValue waits = JS_GetPropertyStr(context, object, "waits");
    bool result = JS_ToBool(context, waits) > 0;
    JS_FreeValue(context, waits);
    return result;
}

uint32_t lk_builtin_modules_from_bytecode(void)
{
    return 3;
}

uint32_t lk_builtin_modules_compiled(void)
{
    return 5;
}

static bool is_snapshot_kept;

bool lk_heap_snapshot_is_kept(JSRuntime *runtime)
{
    return is_snapshot_kept;
}

static void offer(const char *name, LkHostFunction *function)
{
    give(name, lk_own(ctx, lk_new_host_function(ctx, name, 0, function, false)));
}

static void tells_how_a_text_is_stored(void)
{
    give("internals", createJSCTestingHelpers(ctx));
    CHECK(holds("Object.keys(internals).join() === 'isUTF16String,isLatin1String,rawCellAddress,collectSyncWithoutSweep,isLiveCellAtRawAddress,jitTierOf'"));
    CHECK(holds("internals.isLatin1String('a\\u00e9') && !internals.isUTF16String('a\\u00e9') && internals.isUTF16String('\\u4e2d') && !internals.isLatin1String('\\u4e2d')"));
    js("internals.isLatin1String(1)");
    CHECK(threw("TypeError") && holds("thrown.message === 'Expected a string'"));
    js("internals.isUTF16String()");
    CHECK(threw("TypeError"));
    CHECK(holds("internals.jitTierOf(() => 1) === 'LLInt' && internals.jitTierOf(Math.max) === undefined && internals.jitTierOf(1) === undefined"));
}

static void knows_which_objects_are_alive(void)
{
    js("globalThis.kept = {}; globalThis.address = internals.rawCellAddress(kept)");
    CHECK(holds("typeof address === 'bigint' && internals.isLiveCellAtRawAddress(address) && internals.rawCellAddress(1) === undefined"));
    CHECK(holds("(() => { const ring = {}; ring.ring = ring; address = internals.rawCellAddress(ring); return internals.isLiveCellAtRawAddress(address) && ring.ring === ring })()"));
    CHECK(holds("internals.collectSyncWithoutSweep() === undefined && !internals.isLiveCellAtRawAddress(address) && !internals.isLiveCellAtRawAddress(0n)"));
    js("internals.isLiveCellAtRawAddress({})");
    CHECK(threw("SyntaxError"));
    js("internals = kept = address = undefined");
}

static void does_nothing(void)
{
    give("noOp", createNoOpForTesting(ctx));
    CHECK(holds("Object.getPrototypeOf(noOp) === null && noOp.function() === undefined && noOp.callback(() => 5) === 5 && noOp.getterSetter === undefined"));
    js("noOp.getterSetter = 1");
    CHECK(holds("noOp.getterSetter === undefined && Object.keys(noOp).join() === 'function,callback,getterSetter'"));
    js("noOp.callback(1)");
    CHECK(threw("TypeError"));
    give("frame", createNativeFrameForTesting(ctx));
    CHECK(holds("frame.name === 'nativeFrameForTesting' && frame.length === 1 && frame(() => 3) === 3"));
    js("frame()");
    CHECK(threw("TypeError") && holds("thrown.message === 'nativeFrameForTesting needs a function to call'"));
    give("sourceType", createIsolatedModuleCacheSourceTypeForTesting(ctx));
    CHECK(holds("sourceType('/a.ts') === null && sourceType() === null"));
    js("sourceType(Symbol('a'))");
    CHECK(threw("TypeError"));
    js("sourceType({ toString() { throw new RangeError('asked') } })");
    CHECK(threw("RangeError") && holds("thrown.message === 'asked'"));
    CHECK(jsFunction_isASANEnabled(ctx, NULL) == LK_TRUE);
}

LkValue lk_module_cached_type(JSContext *ctx, JSValueConst specifier)
{
    return LK_NULL;
}

static bool ran(const char *name)
{
    bool is_it = !strcmp(kernel, name);
    kernel = "";
    return is_it;
}

static void drives_the_kernels(void)
{
    offer("highway", Bun__highwayStringsForTesting);
    js("globalThis.text = Uint8Array.from('abcdefgh\\n', unit => unit.charCodeAt(0)); globalThis.pair = new Uint8Array([120, 121])");
    CHECK(holds("highway('indexOfChar', text, 260) === 4") && ran("index_of_char"));
    CHECK(holds("highway('lastIndexOfChar', text, 0) === 9") && ran("last_index_of_char"));
    kernel_answer = 3;
    CHECK(holds("highway('indexOfNotChar', text, 0) === 3") && ran("index_of_not_char"));
    CHECK(holds("highway('countChar', text, 0) === 3") && ran("count_char"));
    CHECK(holds("highway('indexOfAny', text, pair) === 2") && ran("index_of_any_char"));
    CHECK(holds("highway('lastIndexOfAny', text.subarray(1), pair) === 2") && ran("last_index_of_any_char"));
    CHECK(holds("highway('indexOfUntidySlash', text, 0) === 9") && ran("index_of_untidy_slash"));
    CHECK(holds("highway('indexOfUntidySlashOrNonAscii', text, 0) === 9") && ran("index_of_untidy_slash_or_non_ascii"));
    CHECK(holds("highway('lastIndexOfSlash', text, 0) === 9") && ran("last_index_of_slash"));
    CHECK(holds("highway('lastIndexOfSlashOrDot', text, 0) === 9") && ran("last_index_of_slash_or_dot"));
    CHECK(holds("highway('commonPrefixLength', text, pair) === 2") && ran("common_prefix_length"));
    CHECK(holds("highway('commonPrefixLength', text, 0) === 0") && ran("common_prefix_length"));
    CHECK(holds("highway('countSlashes', text, 0) === 9") && ran("count_slashes"));
    CHECK(holds("highway('memmem', text, pair) === -1") && ran("memmem"));
    CHECK(holds("highway('memmem', text, text) === 2") && ran("memmem"));
    CHECK(holds("highway('memmem', text, new Uint8Array(0)) === 0") && ran(""));
    CHECK(holds("highway('memrmem', text, pair) === 3") && ran("memrmem"));
    CHECK(holds("highway('memmem16', text, pair) === 401") && ran("memmem16"));
    CHECK(holds("highway('memrmem16', text, pair) === -1") && ran("memrmem16"));
}

static void lets_the_kernels_write(void)
{
    js("globalThis.planes = new Uint8Array(48)");
    CHECK(holds("highway('scannerRunStops', text, planes) === 0") && kernel_answer == 16 && ran("scanner_run_stops"));
    js("highway('scannerRunStops', text, new Uint8Array(23))");
    CHECK(threw("RangeError") && holds("thrown.message === 'each bitmap needs 8 bytes per 64 bytes of text'"));
    js("globalThis.starts = new Uint32Array(2)");
    kernel_answer = 2;
    CHECK(holds("highway('lineStarts', text, starts) === 1 && starts[0] === 7"));
    kernel_answer = 3;
    js("highway('lineStarts', text, starts)");
    CHECK(threw("RangeError"));
    kernel_answer = 0;
    js("highway('lineStarts', text, new Uint8Array(starts.buffer, 1, 4))");
    CHECK(threw("RangeError"));
    js("globalThis.words = new BigUint64Array(1)");
    kernel = "";
    CHECK(holds("highway('oddBlocks', text, words) === 0") && kernel_table && ran("odd_blocks"));
    js("highway('oddBlocks', text, new BigUint64Array(0))");
    CHECK(threw("RangeError"));
    CHECK(holds("highway('byteBits', text, words, 10) === 0 && words[0] === 10n") && ran("byte_bits"));
    js("highway('byteBits', text, words)");
    CHECK(threw("RangeError"));
    js("highway('byteBits', text, words, 1.5)");
    CHECK(threw("RangeError"));
    CHECK(holds("highway('byteSetPrefixLength', new Uint8Array(20), new Uint8Array(32)) === 20") && ran("byte_set_prefix_length"));
    js("highway('byteSetPrefixLength', text, new Uint8Array(32))");
    CHECK(threw("RangeError"));
#if defined(__x86_64__)
    CHECK(holds("highway('zstdIsQuicker', text, 0) === 1") && ran("zstd_is_quicker"));
    js("globalThis.table = new BigUint64Array(128)");
    CHECK(holds("highway('zstdCountBytes', text, table) === 1 && table[0] === 9n") && ran("zstd_count_bytes"));
    CHECK(holds("highway('zstdWriteCodes', text, table) === 0 && table[0] === 488n") && ran("zstd_write_codes"));
    js("highway('zstdWriteCodes', text, new BigUint64Array(66))");
    CHECK(threw("RangeError"));
    js("highway('zstdCountBytes', text, 0)");
    CHECK(threw("RangeError"));
#else
    static const char *const kernels_of_x64[] = {"zstdIsQuicker", "zstdCountBytes", "zstdWriteCodes"};
    for (size_t i = 0; i < sizeof(kernels_of_x64) / sizeof(*kernels_of_x64); i++) {
        char call[64];
        snprintf(call, sizeof(call), "highway('%s', text, 0)", kernels_of_x64[i]);
        js(call);
        CHECK(threw("TypeError") && holds("thrown.message === 'unknown op'"));
    }
#endif
}

static void refuses_what_is_no_kernel_call(void)
{
    js("highway('nothing', text, 0)");
    CHECK(threw("TypeError") && holds("thrown.message === 'unknown op'"));
    js("highway('countChar\\0', text, 0)");
    CHECK(threw("TypeError"));
    js("highway('countChar', [], 0)");
    CHECK(threw("TypeError") && holds("thrown.message === 'haystack must be an attached ArrayBufferView'"));
    js("highway('countChar', text, '0')");
    CHECK(threw("TypeError") && holds("thrown.message === 'arg must be a byte (number) or an attached ArrayBufferView'"));
    js("highway('countChar', text, new ArrayBuffer(1))");
    CHECK(threw("TypeError"));
    js("globalThis.gone = new Uint8Array(4); gone.buffer.transfer()");
    js("highway('countChar', gone, 0)");
    CHECK(threw("TypeError"));
    js("highway({ toString() { throw new RangeError('asked') } }, text, 0)");
    CHECK(threw("RangeError"));
    js("globalThis.late = new Uint8Array(4)");
    js("highway({ toString() { late.buffer.transfer(); return 'countChar' } }, late, 0)");
    CHECK(threw("TypeError"));
    kernel = "";
    js("highway = text = pair = planes = starts = words = table = gone = late = undefined");
}

static void hashes_the_bytes_of_a_view(void)
{
    offer("hash", Bun__xxhash3_64_forTesting);
    js("globalThis.bytes = new Uint8Array(8)");
    CHECK(holds("hash(bytes) === 8n && hash(bytes.subarray(3)) === 5n && hash(new DataView(bytes.buffer, 2)) === 6n && hash(bytes, undefined) === 8n"));
    CHECK(holds("hash(bytes, 2) === 2008n && hash(bytes, -1) === 4294967295008n && hash(bytes, 3n) === 3008n"));
    js("hash({})");
    CHECK(threw("TypeError") && holds("thrown.message === 'expected an ArrayBufferView'"));
    js("hash(bytes, '1')");
    CHECK(threw("TypeError") && holds("thrown.message === 'seed must be a number or bigint'"));
    js("bytes.buffer.transfer()");
    js("hash(bytes)");
    CHECK(threw("TypeError") && holds("thrown.message === 'ArrayBufferView is detached'"));
    js("hash = bytes = undefined");
}

static void answers_about_objects(void)
{
    offer("waits", jsFunction_hasReifiedStatic);
    offer("hasBuffer", jsFunction_arrayBufferViewHasBuffer);
    CHECK(holds("waits({ waits: true }) && !waits({}) && !waits(1) && !waits()"));
    CHECK(holds("hasBuffer(new Uint8Array(0)) && hasBuffer(new DataView(new ArrayBuffer(1)))"));
    js("hasBuffer(new ArrayBuffer(1))");
    CHECK(threw("TypeError"));
    js("waits = hasBuffer = undefined");
}

static void counts_the_references_that_are_left(void)
{
    offer("copied", jsFunction_BunString_threadIsolatedCopyRefCountDelta);
    offer("shared", jsFunction_BunString_makeThreadShareableRefCountDelta);
    destroyed = 0;
    CHECK(holds("copied() === 0 && shared() === 0"));
    CHECK(destroyed == 4);
    leaks = true;
    CHECK(holds("copied() === 1 && shared() === 1"));
    leaks = false;
    while (leaked_count)
        lk_impl_deref(leaked[--leaked_count]);
    js("copied = shared = undefined");
}

static void answers_for_the_process(void)
{
    offer("emit", jsFunction_emitMemoryPressure);
    offer("watched", jsFunction_isMemoryPressureWatcherInstalled);
    offer("snapshot", jsFunction_heapProfilerHasSnapshot);
    offer("stack", jsFunction_nativeStackTrace);
    offer("compiled", jsInternalModulesCompiledFromSource);
    offer("from_bytecode", jsInternalModulesLoadedFromBytecode);
    CHECK(holds("emit('warning') === undefined && emit('critical') === undefined"));
    CHECK(emitted == 24);
    js("emit(Symbol())");
    CHECK(threw("TypeError") && emitted == 24);
    CHECK(holds("emit('warning\\0extra') === undefined") && emitted == 244);
    CHECK(holds("!watched()"));
    is_watched = true;
    CHECK(holds("watched() && snapshot() === false && compiled() === 5 && from_bytecode() === 3"));
    is_snapshot_kept = true;
    CHECK(holds("snapshot() === true"));
    is_snapshot_kept = false;
    CHECK(holds("typeof stack() === 'string' && stack().split('\\n').length > 2"));
    js("emit = watched = snapshot = stack = compiled = undefined");
}

static void starts_threads(void)
{
    offer("spawn", jsFunction_spawnThreadsForTesting);
    int ends[2];
    CHECK(!pipe(ends));
    give("end", lk_own(ctx, JS_NewInt32(ctx, ends[1])));
    CHECK(holds("spawn(4, end, 2, false) === 0 && spawn(1, -1, 0, false) === 0 && spawn(0, end, 100, false) === 0"));
    CHECK(holds("spawn(3, end, 1, true) === 0"));
    char said[64] = { 0 };
    CHECK(read(ends[0], said, sizeof(said) - 1) > 0 && !strcmp(said, "loop finished after spawning 3\n"));
    close(ends[0]);
    close(ends[1]);
    js("spawn({ valueOf() { throw new RangeError('asked') } })");
    CHECK(threw("RangeError"));
    js("spawn = end = undefined");
}

RUN_TESTS(
    { "tells how a text is stored", tells_how_a_text_is_stored },
    { "knows which objects are alive", knows_which_objects_are_alive },
    { "does nothing", does_nothing },
    { "drives the kernels", drives_the_kernels },
    { "lets the kernels write", lets_the_kernels_write },
    { "refuses what is no kernel call", refuses_what_is_no_kernel_call },
    { "hashes the bytes of a view", hashes_the_bytes_of_a_view },
    { "answers about objects", answers_about_objects },
    { "counts the references that are left", counts_the_references_that_are_left },
    { "answers for the process", answers_for_the_process },
    { "starts threads", starts_threads })
