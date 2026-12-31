/// What `bun:internal-for-testing` makes when Bun's own tests load it: the counterparts of
/// src/jsc/bindings/JSCTestingHelpers.cpp, NoOpForTesting.cpp, of the functions for tests in CallSite.cpp and
/// IsolatedModuleCache.cpp, of the two wrappers that called the Highway kernels, and of the functions of
/// InternalForTesting.cpp that do not ask for JavaScriptCore.

#include "../builtins.h"
#include "../module.h"
#include "../realm.h"

#include <execinfo.h>
#include <pthread.h>
#include <sched.h>

size_t highway_index_of_char(const uint8_t *haystack, size_t haystack_len, uint8_t needle);
size_t highway_last_index_of_char(const uint8_t *haystack, size_t haystack_len, uint8_t needle);
size_t highway_index_of_not_char(const uint8_t *haystack, size_t haystack_len, uint8_t value);
size_t highway_count_char(const uint8_t *haystack, size_t haystack_len, uint8_t needle);
size_t highway_line_starts(const uint8_t *text, size_t text_len, uint32_t *out);
size_t highway_index_of_any_char(const uint8_t *text, size_t text_len, const uint8_t *chars, size_t chars_len);
size_t highway_last_index_of_any_char(const uint8_t *text, size_t text_len, const uint8_t *chars, size_t chars_len);
size_t highway_index_of_untidy_slash(const uint8_t *path, size_t len);
size_t highway_index_of_untidy_slash_or_non_ascii(const uint8_t *path, size_t len);
size_t highway_last_index_of_slash(const uint8_t *path, size_t len);
size_t highway_last_index_of_slash_or_dot(const uint8_t *path, size_t len);
size_t highway_common_prefix_length(const uint8_t *a, const uint8_t *b, size_t len);
size_t highway_count_slashes(const uint8_t *path, size_t len);
void *highway_memmem(const uint8_t *haystack, size_t haystack_len, const uint8_t *needle, size_t needle_len);
size_t highway_memrmem(const uint8_t *haystack, size_t haystack_len, const uint8_t *needle, size_t needle_len);
size_t highway_memmem16(const uint16_t *haystack, size_t haystack_len, const uint16_t *needle, size_t needle_len);
size_t highway_memrmem16(const uint16_t *haystack, size_t haystack_len, const uint16_t *needle, size_t needle_len);
void highway_scanner_run_stops(const uint8_t *text, size_t text_len, uint8_t *out, size_t plane_len);
void highway_odd_blocks(const uint8_t *text, size_t text_len, uint64_t *out);
void highway_byte_bits(const uint8_t *text, size_t text_len, uint8_t byte, uint64_t *out);
size_t highway_byte_set_prefix_length(const uint8_t *text, size_t len, const uint8_t *set);
bool highway_zstd_is_quicker(void);
bool highway_zstd_count_bytes(const uint8_t *bytes, size_t len, uint32_t *counts);
bool highway_zstd_write_codes(const uint8_t *symbols, size_t count, const uint16_t *codes, uint8_t *out, size_t room, uint64_t *written);
uint64_t highway_xxhash3_64(const uint8_t *input, size_t length, uint64_t seed);

BunString BunString__fromLatin1(const uint8_t *characters, size_t length);
BunString BunString__tryCreateAtom(const uint8_t *bytes, size_t length);
BunString BunString__threadIsolatedCopy(const BunString *string);
void BunString__makeThreadShareable(BunString *string);
void Bun__MemoryPressure__emit(JSContext *ctx, int32_t level);
bool Bun__MemoryPressure__isInstalled(JSContext *ctx);
bool lk_heap_snapshot_is_kept(JSRuntime *rt);

typedef struct TestingFunction {
    const char *name;
    int length;
    LkHostFunction *function;
} TestingFunction;

static LkValue testing_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

/// Whether the text of the first argument is stored with 16 bits per unit. LK_EMPTY: it is no string.
static LkValue testing_is_wide(JSContext *ctx, const LkCallFrame *frame, bool expected)
{
    LkStringView view;
    if (!JS_IsString(lk_decode(testing_argument(frame, 0)))) {
        JS_ThrowTypeError(ctx, "Expected a string");
        return LK_EMPTY;
    }
    if (!lk_view(ctx, lk_decode(frame->argv[0]), &view))
        return LK_EMPTY;
    return lk_bool(view.is_16_bit == expected);
}

static LkValue testing_is_utf16(JSContext *ctx, LkCallFrame *frame)
{
    return testing_is_wide(ctx, frame, true);
}

static LkValue testing_is_latin1(JSContext *ctx, LkCallFrame *frame)
{
    return testing_is_wide(ctx, frame, false);
}

/// The bits of an object, as a BigInt that does not keep it alive.
static LkValue testing_raw_address(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = testing_argument(frame, 0);
    return lk_is_heap(value) ? lk_own(ctx, JS_NewBigUint64(ctx, value)) : LK_UNDEFINED;
}

typedef struct TestingSearch {
    uintptr_t address;
    bool is_live;
} TestingSearch;

static bool testing_find(void *opaque, const void *cell, JSCellSort sort)
{
    TestingSearch *search = opaque;
    if ((uintptr_t)cell != search->address)
        return true;
    search->is_live = sort == JSCellSort_object && js_cell_is_held(cell);
    return false;
}

/// Whether an object with those bits is alive. Reads only the list of the objects, never the address itself. The engine has no
/// list of strings, symbols and BigInts: false for those. It frees an object at once, so a new one can have the same address.
static LkValue testing_is_live(JSContext *ctx, LkCallFrame *frame)
{
    int64_t bits;
    if (JS_ToBigInt64(ctx, &bits, lk_decode(testing_argument(frame, 0))) < 0)
        return LK_EMPTY;
    TestingSearch search = { (uintptr_t)bits, false };
    js_visit_cells(ctx->rt, testing_find, &search);
    return lk_bool(search.is_live);
}

static LkValue testing_collect(JSContext *ctx, LkCallFrame *frame)
{
    JS_RunGC(ctx->rt);
    return LK_UNDEFINED;
}

/// This engine only interprets, which JavaScriptCore calls "LLInt". `undefined` for what is no function of the program.
static LkValue testing_tier(JSContext *ctx, LkCallFrame *frame)
{
    return JS_GetFunctionBytecode(lk_decode(testing_argument(frame, 0))) ? lk_own(ctx, JS_NewString(ctx, "LLInt")) : LK_UNDEFINED;
}

static LkValue testing_object(JSContext *ctx, JSValueConst prototype, const TestingFunction *functions, size_t count, int flags)
{
    LkValue object = lk_own(ctx, JS_NewObjectProto(ctx, prototype));
    for (size_t i = 0; i < count && object != LK_EMPTY; i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, functions[i].length, functions[i].function, false);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, lk_decode(object), functions[i].name, function, flags) < 0)
            return LK_EMPTY;
    }
    return object;
}

LkValue createJSCTestingHelpers(JSContext *ctx)
{
    static const TestingFunction functions[] = {
        { "isUTF16String", 1, testing_is_utf16 },
        { "isLatin1String", 1, testing_is_latin1 },
        { "rawCellAddress", 1, testing_raw_address },
        { "collectSyncWithoutSweep", 0, testing_collect },
        { "isLiveCellAtRawAddress", 1, testing_is_live },
        { "jitTierOf", 1, testing_tier },
    };
    return testing_object(ctx, ctx->class_proto[JS_CLASS_OBJECT], functions, countof(functions), JS_PROP_ENUMERABLE | JS_PROP_WRITABLE);
}

static LkValue testing_no_op(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static LkValue testing_callback(JSContext *ctx, LkCallFrame *frame)
{
    return lk_call(ctx, testing_argument(frame, 0), LK_UNDEFINED, 0, NULL);
}

/// Functions and an accessor that do nothing, to measure how long a call takes. In JavaScriptCore the accessor is a native one,
/// which `Object.getOwnPropertyDescriptor` shows as a property with the value `undefined`.
LkValue createNoOpForTesting(JSContext *ctx)
{
    static const TestingFunction functions[] = {
        { "function", 0, testing_no_op },
        { "callback", 0, testing_callback },
    };
    LkValue object = testing_object(ctx, JS_NULL, functions, countof(functions), JS_PROP_C_W_E);
    LkValue getter = lk_own(ctx, lk_new_host_function(ctx, "getterSetter", 0, testing_no_op, false));
    if (object == LK_EMPTY || getter == LK_EMPTY)
        return LK_EMPTY;
    JSAtom name = JS_NewAtom(ctx, "getterSetter");
    if (name == JS_ATOM_NULL)
        return LK_EMPTY;
    int defined = JS_DefinePropertyGetSet(ctx, lk_decode(object), name, lk_dup(getter), lk_dup(getter), JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, name);
    return defined < 0 ? LK_EMPTY : object;
}

static LkValue testing_native_frame(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = testing_argument(frame, 0);
    if (JS_IsFunction(ctx, lk_decode(callback)))
        return lk_call(ctx, callback, LK_UNDEFINED, 0, NULL);
    JS_ThrowTypeError(ctx, "nativeFrameForTesting needs a function to call");
    return LK_EMPTY;
}

/// Calls its argument, so that a native frame is in the stack.
LkValue createNativeFrameForTesting(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "nativeFrameForTesting", 1, testing_native_frame, false));
}

static LkValue testing_source_type(JSContext *ctx, LkCallFrame *frame)
{
    JSValue specifier = JS_ToString(ctx, lk_decode(testing_argument(frame, 0)));
    LkValue type = JS_IsException(specifier) ? LK_EMPTY : lk_module_cached_type(ctx, specifier);
    JS_FreeValue(ctx, specifier);
    return type;
}

/// What `bun test --isolate` keeps of a file for the next realm: how it would run it, or `null` if it has to read it.
LkValue createIsolatedModuleCacheSourceTypeForTesting(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "isolatedModuleCacheSourceType", 1, testing_source_type, false));
}

/// Whether this build has the address sanitizer.
LkValue jsFunction_isASANEnabled(JSContext *ctx, LkCallFrame *frame)
{
#if defined(__SANITIZE_ADDRESS__)
    return LK_TRUE;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    return LK_TRUE;
#else
    return LK_FALSE;
#endif
#else
    return LK_FALSE;
#endif
}

/// The bytes of a view of an ArrayBuffer. False: the value is no view, or its buffer is detached.
static bool testing_view_bytes(LkValue value, uint8_t **bytes, size_t *length)
{
    JSValue v = lk_decode(value);
    if (!JS_IsObject(v))
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(v);
    bool is_data_view = js_class_of(object) == JS_CLASS_DATAVIEW;
    if (!is_data_view && !is_typed_array(js_class_of(object)))
        return false;
    JSTypedArray *view = js_fields(object, typed_array);
    JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
    if (buffer->detached)
        return false;
    *length = 0;
    if (is_data_view) {
        if (!dataview_is_oob(object))
            *length = view->track_rab ? buffer->byte_length - view->offset : view->length;
    } else if (!typed_array_is_oob(object)) {
        *length = (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
    }
    *bytes = *length ? buffer->data + view->offset : NULL;
    return true;
}

/// (view, seed?: number | bigint) -> bigint, for a test of the Highway kernel of xxHash3.
LkValue Bun__xxhash3_64_forTesting(JSContext *ctx, LkCallFrame *frame)
{
    uint8_t *bytes;
    size_t length;
    if (!testing_view_bytes(testing_argument(frame, 0), &bytes, &length)) {
        JSObject *object = JS_IsObject(lk_decode(testing_argument(frame, 0))) ? JS_VALUE_GET_OBJ(lk_decode(frame->argv[0])) : NULL;
        bool is_view = object && (js_class_of(object) == JS_CLASS_DATAVIEW || is_typed_array(js_class_of(object)));
        JS_ThrowTypeError(ctx, is_view ? "ArrayBufferView is detached" : "expected an ArrayBufferView");
        return LK_EMPTY;
    }
    uint64_t seed = 0;
    JSValue given = lk_decode(testing_argument(frame, 1));
    if (JS_IsNumber(given)) {
        uint32_t low;
        if (JS_ToUint32(ctx, &low, given) < 0)
            return LK_EMPTY;
        seed = low;
    } else if (JS_IsBigInt(given)) {
        if (JS_ToBigUint64(ctx, &seed, given) < 0)
            return LK_EMPTY;
    } else if (!JS_IsUndefined(given)) {
        JS_ThrowTypeError(ctx, "seed must be a number or bigint");
        return LK_EMPTY;
    }
    if (!testing_view_bytes(frame->argv[0], &bytes, &length)) {
        JS_ThrowTypeError(ctx, "ArrayBufferView is detached");
        return LK_EMPTY;
    }
    return lk_own(ctx, JS_NewBigUint64(ctx, highway_xxhash3_64(bytes, length, seed)));
}

typedef struct TestingHighway {
    const char *op;
    const uint8_t *haystack;
    size_t length;
    uint8_t byte;
    uint8_t *needle;
    size_t needle_length;
} TestingHighway;

static bool testing_is_aligned(const void *pointer, size_t alignment)
{
    return !((uintptr_t)pointer % alignment);
}

static LkValue testing_offset(JSContext *ctx, size_t offset)
{
    return lk_own(ctx, JS_NewFloat64(ctx, offset == (size_t)-1 ? -1.0 : (double)offset));
}

static LkValue testing_range_error(JSContext *ctx, const char *message)
{
    JS_ThrowRangeError(ctx, "%s", message);
    return LK_EMPTY;
}

static LkValue testing_highway_run(JSContext *ctx, const LkCallFrame *frame, const TestingHighway *call)
{
    const char *op = call->op;
    const uint8_t *haystack = call->haystack;
    uint8_t *needle = call->needle;
    size_t len = call->length, needle_len = call->needle_length;
    uint8_t byte = call->byte;
    size_t result = 0;

    if (!strcmp(op, "indexOfChar")) {
        result = highway_index_of_char(haystack, len, byte);
    } else if (!strcmp(op, "lastIndexOfChar")) {
        result = highway_last_index_of_char(haystack, len, byte);
    } else if (!strcmp(op, "indexOfNotChar")) {
        result = highway_index_of_not_char(haystack, len, byte);
    } else if (!strcmp(op, "countChar")) {
        result = highway_count_char(haystack, len, byte);
    } else if (!strcmp(op, "indexOfAny") || !strcmp(op, "lastIndexOfAny")) {
        if (needle_len < 2 || needle_len > 16)
            return testing_range_error(ctx, "char set must have 2..=16 bytes");
        result = op[0] == 'i' ? highway_index_of_any_char(haystack, len, needle, needle_len)
                              : highway_last_index_of_any_char(haystack, len, needle, needle_len);
    } else if (!strcmp(op, "indexOfUntidySlash")) {
        result = highway_index_of_untidy_slash(haystack, len);
    } else if (!strcmp(op, "indexOfUntidySlashOrNonAscii")) {
        result = highway_index_of_untidy_slash_or_non_ascii(haystack, len);
    } else if (!strcmp(op, "lastIndexOfSlash")) {
        result = highway_last_index_of_slash(haystack, len);
    } else if (!strcmp(op, "lastIndexOfSlashOrDot")) {
        result = highway_last_index_of_slash_or_dot(haystack, len);
    } else if (!strcmp(op, "commonPrefixLength")) {
        result = highway_common_prefix_length(haystack, needle, len < needle_len ? len : needle_len);
    } else if (!strcmp(op, "countSlashes")) {
        result = highway_count_slashes(haystack, len);
    } else if (!strcmp(op, "memmem")) {
        if (!needle_len)
            return testing_offset(ctx, 0);
        const uint8_t *found = highway_memmem(haystack, len, needle, needle_len);
        return testing_offset(ctx, found ? (size_t)(found - haystack) : (size_t)-1);
    } else if (!strcmp(op, "memrmem")) {
        return testing_offset(ctx, highway_memrmem(haystack, len, needle, needle_len));
    } else if (!strcmp(op, "memmem16")) {
        return testing_offset(ctx, highway_memmem16((const uint16_t *)haystack, len / 2, (const uint16_t *)needle, needle_len / 2));
    } else if (!strcmp(op, "memrmem16")) {
        return testing_offset(ctx, highway_memrmem16((const uint16_t *)haystack, len / 2, (const uint16_t *)needle, needle_len / 2));
    } else if (!strcmp(op, "scannerRunStops")) {
        size_t plane_len = needle_len / 3;
        if (plane_len < (len + 63) / 64 * 8)
            return testing_range_error(ctx, "each bitmap needs 8 bytes per 64 bytes of text");
        highway_scanner_run_stops(haystack, len, needle, plane_len);
    } else if (!strcmp(op, "lineStarts")) {
        if (!testing_is_aligned(needle, _Alignof(uint32_t)) || needle_len / sizeof(uint32_t) < highway_count_char(haystack, len, '\n'))
            return testing_range_error(ctx, "needs an aligned uint32 per line feed");
        result = highway_line_starts(haystack, len, (uint32_t *)needle);
    } else if (!strcmp(op, "oddBlocks")) {
        if (!testing_is_aligned(needle, _Alignof(uint64_t)) || needle_len / sizeof(uint64_t) < (len + 4095) / 4096)
            return testing_range_error(ctx, "needs an aligned uint64 per 4096 bytes of text");
        highway_odd_blocks(haystack, len, (uint64_t *)needle);
    } else if (!strcmp(op, "byteBits")) {
        JSValue mark = lk_decode(testing_argument(frame, 3));
        if (!testing_is_aligned(needle, _Alignof(uint64_t)) || needle_len / sizeof(uint64_t) < (len + 63) / 64 || JS_VALUE_GET_TAG(mark) != JS_TAG_INT)
            return testing_range_error(ctx, "needs an aligned uint64 per 64 bytes of text, and a byte");
        highway_byte_bits(haystack, len, (uint8_t)JS_VALUE_GET_INT(mark), (uint64_t *)needle);
    } else if (!strcmp(op, "byteSetPrefixLength")) {
        if (len < 16 || needle_len != 32)
            return testing_range_error(ctx, "needs 16 bytes of text and a set of 32 bytes");
        result = highway_byte_set_prefix_length(haystack, len, needle);
#if defined(__x86_64__)
    } else if (!strcmp(op, "zstdIsQuicker")) {
        result = highway_zstd_is_quicker();
    } else if (!strcmp(op, "zstdCountBytes") || !strcmp(op, "zstdWriteCodes")) {
        size_t codes = 3 * sizeof(uint64_t), room = codes + 256 * sizeof(uint16_t);
        bool counts = !strcmp(op, "zstdCountBytes");
        if (!testing_is_aligned(needle, _Alignof(uint64_t)) || needle_len < (counts ? 256 * sizeof(uint32_t) : room))
            return testing_range_error(ctx, "arg is too short, or not aligned");
        result = counts ? highway_zstd_count_bytes(haystack, len, (uint32_t *)needle)
                        : highway_zstd_write_codes(haystack, len, (uint16_t *)(needle + codes), needle + room, needle_len - room, (uint64_t *)needle);
#endif
    } else {
        JS_ThrowTypeError(ctx, "unknown op");
        return LK_EMPTY;
    }
    return testing_offset(ctx, result);
}

/// (op, haystack, arg, byte?), for tests of the byte-search kernels of highway_strings.cpp. `arg` is the byte of the *Char ops
/// and the needle or the set of the others. The answer is what the kernel returns: an index, where `haystack.length` or -1 is
/// "not found", or a count. The ops that fill a table write it into `arg` and return 0 or how much they wrote.
LkValue Bun__highwayStringsForTesting(JSContext *ctx, LkCallFrame *frame)
{
    size_t op_length;
    const char *op = JS_ToCStringLen(ctx, &op_length, lk_decode(testing_argument(frame, 0)));
    if (!op)
        return LK_EMPTY;
    TestingHighway call = { .op = strlen(op) == op_length ? op : "" };
    uint8_t *haystack;
    LkValue result = LK_EMPTY;
    uint32_t number;
    JSValue arg = lk_decode(testing_argument(frame, 2));
    if (!testing_view_bytes(testing_argument(frame, 1), &haystack, &call.length)) {
        JS_ThrowTypeError(ctx, "haystack must be an attached ArrayBufferView");
    } else if (JS_IsNumber(arg)) {
        if (JS_ToUint32(ctx, &number, arg) >= 0) {
            call.haystack = haystack;
            call.byte = (uint8_t)number;
            result = testing_highway_run(ctx, frame, &call);
        }
    } else if (testing_view_bytes(testing_argument(frame, 2), &call.needle, &call.needle_length)) {
        call.haystack = haystack;
        result = testing_highway_run(ctx, frame, &call);
    } else {
        JS_ThrowTypeError(ctx, "arg must be a byte (number) or an attached ArrayBufferView");
    }
    JS_FreeCString(ctx, op);
    return result;
}

/// Whether `Bun`, or another object with properties that are made at their first use, still has one that nobody has used.
LkValue jsFunction_hasReifiedStatic(JSContext *ctx, LkCallFrame *frame)
{
    JSValue object = lk_decode(testing_argument(frame, 0));
    return lk_bool(JS_IsObject(object) && lk_lazy_has_waiting(ctx, object));
}

/// This engine makes the ArrayBuffer together with every view, so every view has one.
LkValue jsFunction_arrayBufferViewHasBuffer(JSContext *ctx, LkCallFrame *frame)
{
    JSValue value = lk_decode(testing_argument(frame, 0));
    JSObject *object = JS_IsObject(value) ? JS_VALUE_GET_OBJ(value) : NULL;
    if (object && (js_class_of(object) == JS_CLASS_DATAVIEW || is_typed_array(js_class_of(object))))
        return lk_bool(js_fields(object, typed_array)->buffer != NULL);
    JS_ThrowTypeError(ctx, "expected an ArrayBufferView");
    return LK_EMPTY;
}

/// How many references the text of `string` has.
static int32_t testing_references(const LkStringImpl *impl)
{
    return (int32_t)(atomic_load_explicit(&impl->ref_count, memory_order_relaxed) / LK_IMPL_REF);
}

/// The change of the references of a text after `hand_over` got one of them and gave up what it had made of it. 0 is right,
/// more is a leak and less a release too many.
static LkValue testing_references_after(JSContext *ctx, BunString original, void (*hand_over)(BunString *string))
{
    if (original.tag != LK_BUN_STRING_IMPL)
        return lk_own(ctx, JS_ThrowOutOfMemory(ctx));
    LkStringImpl *impl = original.impl.wtf;
    int32_t before = testing_references(impl);
    lk_impl_ref(impl);
    hand_over(&original);
    int32_t after = testing_references(impl);
    lk_impl_deref(impl);
    return lk_own(ctx, JS_NewInt32(ctx, after - before));
}

static void testing_copy_and_release(BunString *string)
{
    BunString copy = BunString__threadIsolatedCopy(string);
    if (copy.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(copy.impl.wtf);
    lk_impl_deref(string->impl.wtf);
}

static void testing_share_and_release(BunString *string)
{
    BunString__makeThreadShareable(string);
    lk_impl_deref(string->impl.wtf);
}

LkValue jsFunction_BunString_threadIsolatedCopyRefCountDelta(JSContext *ctx, LkCallFrame *frame)
{
    static const char text[] = "BunString__threadIsolatedCopy leak test";
    return testing_references_after(ctx, BunString__fromLatin1((const uint8_t *)text, sizeof(text) - 1), testing_copy_and_release);
}

LkValue jsFunction_BunString_makeThreadShareableRefCountDelta(JSContext *ctx, LkCallFrame *frame)
{
    static const char text[] = "BunString__makeThreadShareable leak test";
    return testing_references_after(ctx, BunString__tryCreateAtom((const uint8_t *)text, sizeof(text) - 1), testing_share_and_release);
}

/// Fires `process.on("memoryPressure")` without pressure of the operating system.
LkValue jsFunction_emitMemoryPressure(JSContext *ctx, LkCallFrame *frame)
{
    size_t length;
    const char *level = JS_ToCStringLen(ctx, &length, lk_decode(testing_argument(frame, 0)));
    if (!level)
        return LK_EMPTY;
    bool is_warning = length == strlen("warning") && !memcmp(level, "warning", length);
    JS_FreeCString(ctx, level);
    Bun__MemoryPressure__emit(ctx, is_warning ? 2 : 4);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

LkValue jsFunction_isMemoryPressureWatcherInstalled(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(Bun__MemoryPressure__isInstalled(ctx));
}

/// Whether a snapshot outlived the call that took it.
LkValue jsFunction_heapProfilerHasSnapshot(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(lk_heap_snapshot_is_kept(ctx->rt));
}

/// The names of the native frames of the calling thread, a line each.
LkValue jsFunction_nativeStackTrace(JSContext *ctx, LkCallFrame *frame)
{
    void *frames[31];
    int count = backtrace(frames, countof(frames));
    char **names = backtrace_symbols(frames, count);
    if (!names)
        return lk_own(ctx, JS_ThrowOutOfMemory(ctx));
    DynBuf text;
    js_dbuf_init(ctx, &text);
    for (int i = 0; i < count; i++) {
        dbuf_putstr(&text, names[i]);
        dbuf_putc(&text, '\n');
    }
    free(names);
    JSValue result = dbuf_error(&text) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (const char *)text.buf, text.size);
    dbuf_free(&text);
    return lk_own(ctx, result);
}

LkValue jsInternalModulesLoadedFromBytecode(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewUint32(ctx, lk_builtin_modules_from_bytecode()));
}

LkValue jsInternalModulesCompiledFromSource(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewUint32(ctx, lk_builtin_modules_compiled()));
}

static void *testing_thread_entry(void *arg)
{
    return arg;
}

typedef struct TestingThreadLoop {
    int32_t iterations;
    int fd;
    bool is_detached;
    _Atomic(int32_t) *running;
} TestingThreadLoop;

/// Written at once: an exec that this thread races may end it microseconds later.
static void testing_record(int fd, const char *what, int value)
{
    char message[96];
    int length = snprintf(message, sizeof(message), "%s %d\n", what, value);
    if (fd >= 0 && length > 0 && write(fd, message, length) < 0)
        return;
}

/// Starts `iterations` detached threads that do nothing, and stops at the first that fails. Owns its argument.
static void *testing_thread_loop(void *arg)
{
    TestingThreadLoop loop = *(TestingThreadLoop *)arg;
    free(arg);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    intptr_t result = 0;
    bool is_reported = false;
    for (int32_t i = 0; i < loop.iterations; i++) {
        pthread_t thread;
        int failed = pthread_create(&thread, &attr, testing_thread_entry, NULL);
        if (!is_reported) {
            is_reported = true;
            atomic_fetch_add_explicit(loop.running, 1, memory_order_release);
        }
        if (failed) {
            testing_record(loop.fd, "pthread_create failed: errno", failed);
            result = failed;
            break;
        }
    }
    if (!is_reported)
        atomic_fetch_add_explicit(loop.running, 1, memory_order_release);
    pthread_attr_destroy(&attr);
    if (loop.is_detached && !result)
        testing_record(loop.fd, "loop finished after spawning", loop.iterations);
    return (void *)result;
}

/// (iterations, fd, parallelism, detach): see spawnThreadsForTesting in internal-for-testing.ts. Returns the first error
/// number, or 0.
LkValue jsFunction_spawnThreadsForTesting(JSContext *ctx, LkCallFrame *frame)
{
    int32_t iterations, fd, parallelism;
    if (JS_ToInt32(ctx, &iterations, lk_decode(testing_argument(frame, 0))) < 0
        || JS_ToInt32(ctx, &fd, lk_decode(testing_argument(frame, 1))) < 0
        || JS_ToInt32(ctx, &parallelism, lk_decode(testing_argument(frame, 2))) < 0)
        return LK_EMPTY;
    bool is_detached = JS_ToBool(ctx, lk_decode(testing_argument(frame, 3))) > 0;
    parallelism = parallelism < 1 ? 1 : parallelism > 64 ? 64 : parallelism;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, is_detached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE);
    _Atomic(int32_t) running = 0;
    pthread_t loops[64];
    int32_t started = 0;
    int first_error = 0;
    for (; started < parallelism; started++) {
        TestingThreadLoop *loop = malloc(sizeof(*loop));
        if (loop)
            *loop = (TestingThreadLoop){ iterations, fd, is_detached, &running };
        int failed = loop ? pthread_create(&loops[started], &attr, testing_thread_loop, loop) : ENOMEM;
        if (failed) {
            free(loop);
            testing_record(fd, "loop thread pthread_create failed: errno", failed);
            first_error = failed;
            break;
        }
    }
    pthread_attr_destroy(&attr);
    while (atomic_load_explicit(&running, memory_order_acquire) < started)
        sched_yield();
    for (int32_t i = 0; !is_detached && i < started; i++) {
        void *result = NULL;
        pthread_join(loops[i], &result);
        if (result && !first_error)
            first_error = (int)(intptr_t)result;
    }
    return lk_own(ctx, JS_NewInt32(ctx, first_error));
}
