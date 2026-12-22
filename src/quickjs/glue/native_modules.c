#include "../lokma.h"
#include "../builtins.h"
#include "../realm.h"

LkValue Bun__NativeModule__utilTypes(JSContext *ctx);
LkValue Bun__NativeModule__constants(JSContext *ctx);
LkValue Bun__NativeModule__abortController(JSContext *ctx);
LkValue bindgen_StructuredClone_jsSerialize(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_StructuredClone_jsDeserialize(JSContext *ctx, LkCallFrame *frame);
BunString URL__getFileURLString(const BunString *path);
size_t JSC__VM__heapSize(JSRuntime *rt);
size_t JSC__VM__heapCapacity(JSRuntime *rt);
size_t JSC__VM__extraMemorySize(JSRuntime *rt);
size_t JSC__VM__runGC(JSRuntime *rt, bool sync);
void JSC__VM__releaseWeakRefs(JSRuntime *rt);
uint8_t JSC__JSGlobalObject__drainMicrotasks(JSContext *ctx);
LkValue lk_heap_snapshot(JSContext *ctx, LkCallFrame *frame);
LkValue *lk_strong_values(JSRuntime *rt, size_t *count);
int getRSS(size_t *rss);
int getPeakRSS(size_t *peak);
void mi_free(void *pointer);
void mi_collect(bool force);
void mi_process_info(size_t *elapsed, size_t *user, size_t *system, size_t *rss, size_t *peak_rss, size_t *commit, size_t *peak_commit, size_t *page_faults);
char *mi_stats_json(void);
char *mi_heap_dump_json(bool with_blocks, bool hide_addresses);

LkValue lk_native_module_NodeUtilTypes(JSContext *ctx);
LkValue lk_native_module_NodeConstants(JSContext *ctx);
LkValue lk_native_module_AbortControllerModule(JSContext *ctx);
LkValue lk_native_module_NodeProcess(JSContext *ctx);
LkValue lk_native_module_BunObject(JSContext *ctx);
LkValue lk_native_module_BunJSC(JSContext *ctx);
const void *lk_module_graph_context(JSContext *ctx);
bool Bun__refusesCodeOutsideExecutable(JSContext *ctx);
bool Bun__isCompiledProgramFile(const BunString *path);

/// `Bun.ModuleGraph` does not exist here, so no script runs in one.
const void *lk_module_graph_context(JSContext *ctx)
{
    return NULL;
}

/// No executable holds code that was compiled ahead of time.
bool Bun__refusesCodeOutsideExecutable(JSContext *ctx)
{
    return false;
}

bool Bun__isCompiledProgramFile(const BunString *path)
{
    return false;
}

static LkValue native_modules_default_of(JSContext *ctx, LkValue exports)
{
    return exports == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_GetProperty(ctx, lk_decode(exports), JS_ATOM_default));
}

LkValue lk_native_module_NodeUtilTypes(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__utilTypes(ctx));
}

LkValue lk_native_module_NodeConstants(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__constants(ctx));
}

LkValue lk_native_module_AbortControllerModule(JSContext *ctx)
{
    return native_modules_default_of(ctx, Bun__NativeModule__abortController(ctx));
}

LkValue lk_native_module_NodeProcess(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_PROCESS));
}

LkValue lk_native_module_BunObject(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_BUN));
}

static bool native_modules_put(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

static bool native_modules_put_size(JSContext *ctx, JSValueConst object, const char *name, size_t size)
{
    return native_modules_put(ctx, object, name, JS_NewInt64(ctx, size));
}

/// The script that calls. The code of a direct `eval` is called `<input>`, it belongs to the script around it.
static JSAtom native_modules_calling_script(JSContext *ctx)
{
    for (JSStackFrame *frame = ctx->rt->current_stack_frame; frame; frame = frame->prev_frame) {
        JSValueConst function = frame->cur_func;
        if (JS_VALUE_GET_TAG(function) != JS_TAG_OBJECT || !js_class_has_bytecode(JS_VALUE_GET_OBJ(function)->class_id))
            continue;
        JSAtom name = JS_VALUE_GET_OBJ(function)->u.func.function_bytecode->filename;
        char text[16];
        if (strcmp(JS_AtomGetStr(ctx, text, sizeof(text), name), "<input>") != 0)
            return name;
    }
    return JS_ATOM_NULL;
}

static LkValue native_modules_caller_source_origin(JSContext *ctx, LkCallFrame *frame)
{
    JSAtom script = native_modules_calling_script(ctx);
    if (script == JS_ATOM_NULL)
        return LK_NULL;
    size_t length;
    const char *name = JS_AtomToCStringLen(ctx, &length, script);
    if (!name)
        return LK_EMPTY;
    JSValue origin;
    if (strncmp(name, "node:", 5) == 0) {
        origin = JS_NewStringLen(ctx, name + 5, length - 5);
        origin = JS_ConcatString3(ctx, "builtin://node/", origin, "");
    } else if (strncmp(name, "bun:", 4) == 0) {
        origin = JS_NewStringLen(ctx, name + 4, length - 4);
        origin = JS_ConcatString3(ctx, "builtin://bun/", origin, "");
    } else if (strncmp(name, "internal:", 9) == 0) {
        origin = JS_ConcatString3(ctx, "builtin://", JS_NewStringLen(ctx, name, length), "");
    } else {
        BunString path = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)name | LK_SLICE_UTF8), length } };
        BunString url = URL__getFileURLString(&path);
        origin = lk_from_bun(ctx, &url);
        if (url.tag == LK_BUN_STRING_IMPL)
            lk_impl_deref(url.impl.wtf);
    }
    JS_FreeCString(ctx, name);
    return lk_own(ctx, origin);
}

static LkValue native_modules_drain_microtasks(JSContext *ctx, LkCallFrame *frame)
{
    JSC__JSGlobalObject__drainMicrotasks(lk_realm_default(ctx));
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue native_modules_heap_size(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewInt64(ctx, JSC__VM__heapSize(ctx->rt)));
}

static LkValue native_modules_collect(JSContext *ctx, LkCallFrame *frame)
{
    JSC__VM__runGC(ctx->rt, true);
    return native_modules_heap_size(ctx, frame);
}

static LkValue native_modules_release_weak_refs(JSContext *ctx, LkCallFrame *frame)
{
    JSC__VM__releaseWeakRefs(ctx->rt);
    return LK_UNDEFINED;
}

/// A rope that has been read holds its whole text in the left half.
static LkValue native_modules_is_rope(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    if (JS_VALUE_GET_TAG(value) != JS_TAG_STRING_ROPE)
        return LK_FALSE;
    JSValueConst right = JS_VALUE_GET_STRING_ROPE(value)->right;
    return lk_bool(JS_VALUE_GET_TAG(right) != JS_TAG_STRING || JS_VALUE_GET_STRING(right)->len != 0);
}

static LkValue native_modules_memory_usage(JSContext *ctx, LkCallFrame *frame)
{
    size_t elapsed = 0, user = 0, system = 0, current = 0, peak = 0, commit = 0, peak_commit = 0, page_faults = 0;
    mi_process_info(&elapsed, &user, &system, &current, &peak, &commit, &peak_commit, &page_faults);
    getRSS(&current);
    getPeakRSS(&peak);
    LkValue usage = lk_own(ctx, JS_NewObject(ctx));
    JSValueConst object = lk_decode(usage);
    if (usage == LK_EMPTY || !native_modules_put_size(ctx, object, "current", current) || !native_modules_put_size(ctx, object, "peak", peak)
        || !native_modules_put_size(ctx, object, "currentCommit", commit) || !native_modules_put_size(ctx, object, "peakCommit", peak_commit)
        || !native_modules_put_size(ctx, object, "pageFaults", page_faults))
        return LK_EMPTY;
    return usage;
}

/// The answer of JavaScriptCore too.
static LkValue native_modules_percent_available_memory_in_use(JSContext *ctx, LkCallFrame *frame)
{
    return LK_NULL;
}

static LkValue native_modules_protected_objects(JSContext *ctx, LkCallFrame *frame)
{
    size_t count, kept = 0;
    LkValue *values = lk_strong_values(ctx->rt, &count);
    JSValue *objects = malloc(sizeof(*objects) * (count + 1));
    if (!objects)
        abort();
    for (size_t i = 0; i < count; i++)
        if (JS_IsObject(lk_decode(values[i])))
            objects[kept++] = lk_dup(values[i]);
    free(values);
    JSValue array = JS_NewArrayFrom(ctx, kept, objects);
    free(objects);
    return lk_own(ctx, array);
}

typedef struct NativeModulesTypeCount {
    const char *name;
    uint32_t count;
} NativeModulesTypeCount;

/// JavaScriptCore's order: the most frequent first, then by name, a longer name before its own beginning.
static int native_modules_compare_counts(const void *left, const void *right)
{
    const NativeModulesTypeCount *a = left, *b = right;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    size_t a_length = strlen(a->name), b_length = strlen(b->name);
    int order = strncmp(a->name, b->name, a_length < b_length ? a_length : b_length);
    return order ? order : (a_length < b_length) - (a_length > b_length);
}

/// `counts` has one number per class, then those of strings, symbols and BigInts.
static LkValue native_modules_count_object(JSContext *ctx, const uint32_t *counts, uint32_t class_count)
{
    static const JSAtom primitives[] = { JS_ATOM_string, JS_ATOM_symbol, JS_ATOM_BigInt };
    LkValue result = lk_own(ctx, JS_NewObject(ctx));
    if (result == LK_EMPTY)
        return LK_EMPTY;
    NativeModulesTypeCount *types = calloc(class_count + countof(primitives), sizeof(*types));
    if (!types)
        abort();
    size_t used = 0;
    bool succeeded = true;
    for (uint32_t i = 0; i < class_count + countof(primitives) && succeeded; i++) {
        if (!counts[i])
            continue;
        const char *name = JS_AtomToCString(ctx, i < class_count ? ctx->rt->class_array[i].class_name : primitives[i - class_count]);
        size_t at = 0;
        succeeded = name;
        while (succeeded && at < used && strcmp(types[at].name, name) != 0)
            at++;
        if (!succeeded)
            break;
        types[at].count += counts[i];
        if (at < used)
            JS_FreeCString(ctx, name);
        else
            types[used++].name = name;
    }
    qsort(types, used, sizeof(*types), native_modules_compare_counts);
    for (size_t i = 0; i < used; i++) {
        succeeded = succeeded && native_modules_put_size(ctx, lk_decode(result), types[i].name, types[i].count);
        JS_FreeCString(ctx, types[i].name);
    }
    free(types);
    return succeeded ? result : LK_EMPTY;
}

typedef struct NativeModulesHeap {
    uint32_t class_count;
    uint32_t *counts;
    uint32_t *protected_counts;
    size_t objects;
    size_t globals;
    size_t protected_values;
    size_t protected_globals;
} NativeModulesHeap;

static bool native_modules_is_global(JSRuntime *rt, JSValueConst value)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (JS_VALUE_GET_PTR(realm->global_obj) == JS_VALUE_GET_PTR(value))
            return true;
    }
    return false;
}

static void native_modules_count_heap(JSRuntime *rt, NativeModulesHeap *heap)
{
    *heap = (NativeModulesHeap){ .class_count = rt->class_count };
    heap->counts = calloc(2 * ((size_t)rt->class_count + 3), sizeof(uint32_t));
    if (!heap->counts)
        abort();
    heap->protected_counts = heap->counts + rt->class_count + 3;
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_JS_CONTEXT)
            heap->globals++;
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        heap->objects++;
        heap->counts[((JSObject *)header)->class_id]++;
    }
    LkValue *values = lk_strong_values(rt, &heap->protected_values);
    for (size_t i = 0; i < heap->protected_values; i++) {
        JSValueConst value = lk_decode(values[i]);
        int tag = JS_VALUE_GET_TAG(value);
        uint32_t type = tag == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(value)->class_id
            : rt->class_count + (tag == JS_TAG_SYMBOL ? 1 : tag == JS_TAG_BIG_INT ? 2 : 0);
        heap->protected_counts[type]++;
        heap->protected_globals += tag == JS_TAG_OBJECT && native_modules_is_global(rt, value);
    }
    free(values);
}

static bool native_modules_put_json(JSContext *ctx, JSValueConst object, const char *name, char *json)
{
    if (!json)
        return true;
    JSValue parsed = JS_ParseJSON(ctx, json, strlen(json), name);
    mi_free(json);
    return !JS_IsException(parsed) && native_modules_put(ctx, object, name, parsed);
}

static bool native_modules_put_dump(JSContext *ctx, JSValueConst object, JSValueConst options)
{
    if (!JS_IsObject(options))
        return true;
    LkValue dump = lk_own(ctx, JS_GetPropertyStr(ctx, options, "dump"));
    if (dump == LK_EMPTY)
        return false;
    JSValueConst wanted = lk_decode(dump);
    if (!JS_ToBool(ctx, wanted))
        return true;
    bool with_blocks = false;
    if (JS_IsString(wanted)) {
        size_t length;
        const char *text = JS_ToCStringLen(ctx, &length, wanted);
        if (!text)
            return false;
        with_blocks = length == strlen("blocks") && memcmp(text, "blocks", length) == 0;
        JS_FreeCString(ctx, text);
    }
#ifdef BUN_DEBUG
    const bool hides_addresses = false;
#else
    const bool hides_addresses = true;
#endif
    return native_modules_put_json(ctx, object, "mimallocDump", mi_heap_dump_json(with_blocks, hides_addresses));
}

static LkValue native_modules_heap_stats(JSContext *ctx, LkCallFrame *frame)
{
    JSRuntime *rt = ctx->rt;
    NativeModulesHeap heap;
    native_modules_count_heap(rt, &heap);
    LkValue types = native_modules_count_object(ctx, heap.counts, heap.class_count);
    LkValue protected_types = types == LK_EMPTY ? LK_EMPTY : native_modules_count_object(ctx, heap.protected_counts, heap.class_count);
    free(heap.counts);
    if (protected_types == LK_EMPTY)
        return LK_EMPTY;
    LkValue stats = lk_own(ctx, JS_NewObject(ctx));
    if (stats == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst object = lk_decode(stats);
    if (!native_modules_put(ctx, object, "objectTypeCounts", lk_dup(types)) || !native_modules_put(ctx, object, "protectedObjectTypeCounts", lk_dup(protected_types))
        || !native_modules_put_size(ctx, object, "heapSize", JSC__VM__heapSize(rt)) || !native_modules_put_size(ctx, object, "heapCapacity", JSC__VM__heapCapacity(rt))
        || !native_modules_put_size(ctx, object, "extraMemorySize", JSC__VM__extraMemorySize(rt)) || !native_modules_put_size(ctx, object, "objectCount", heap.objects)
        || !native_modules_put_size(ctx, object, "protectedObjectCount", heap.protected_values) || !native_modules_put_size(ctx, object, "globalObjectCount", heap.globals)
        || !native_modules_put_size(ctx, object, "protectedGlobalObjectCount", heap.protected_globals))
        return LK_EMPTY;
    mi_collect(false);
    if (!native_modules_put_json(ctx, object, "mimalloc", mi_stats_json())
        || !native_modules_put_dump(ctx, object, frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED))
        return LK_EMPTY;
    return stats;
}

/// What quickjs-ng can answer. A missing name is `undefined` to `require` and a `SyntaxError` to `import`.
LkValue lk_native_module_BunJSC(JSContext *ctx)
{
    static const struct {
        const char *name;
        LkHostFunction *function;
    } functions[] = {
        { "callerSourceOrigin", native_modules_caller_source_origin },
        { "drainMicrotasks", native_modules_drain_microtasks },
        { "edenGC", native_modules_collect },
        { "fullGC", native_modules_collect },
        { "gcAndSweep", native_modules_collect },
        { "heapSize", native_modules_heap_size },
        { "heapStats", native_modules_heap_stats },
        { "isRope", native_modules_is_rope },
        { "memoryUsage", native_modules_memory_usage },
        { "releaseWeakRefs", native_modules_release_weak_refs },
        { "getProtectedObjects", native_modules_protected_objects },
        { "generateHeapSnapshotForDebugging", lk_heap_snapshot },
        { "serialize", bindgen_StructuredClone_jsSerialize },
        { "deserialize", bindgen_StructuredClone_jsDeserialize },
        { "percentAvailableMemoryInUse", native_modules_percent_available_memory_in_use },
    };
    LkValue exports = lk_own(ctx, JS_NewObject(ctx));
    for (size_t i = 0; i < countof(functions) && exports != LK_EMPTY; i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, 1, functions[i].function, false);
        if (JS_IsException(function) || !native_modules_put(ctx, lk_decode(exports), functions[i].name, function))
            return LK_EMPTY;
    }
    return exports;
}
