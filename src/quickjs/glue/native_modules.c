#include "../module_live.h"
#include "../lokma.h"
#include "../bindgen.h"
#include "../builtins.h"
#include "../realm.h"

LkValue Bun__NativeModule__utilTypes(JSContext *ctx);
LkValue Bun__NativeModule__constants(JSContext *ctx);
LkValue Bun__NativeModule__abortController(JSContext *ctx);
LkValue bindgen_StructuredClone_jsSerialize(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_StructuredClone_jsDeserialize(JSContext *ctx, LkCallFrame *frame);
BunString URL__getFileURLString(const BunString *path);
size_t lk_vm_heap_size(JSRuntime *rt);
size_t JSC__VM__heapCapacity(JSRuntime *rt);
size_t JSC__VM__extraMemorySize(JSRuntime *rt);
size_t JSC__VM__runGC(JSRuntime *rt, bool sync);
void JSC__VM__releaseWeakRefs(JSRuntime *rt);
uint8_t JSC__JSGlobalObject__drainMicrotasks(JSContext *ctx);
void JSC__VM__drainMicrotasks(JSRuntime *rt);
LkValue lk_heap_snapshot(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_start_sampling(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_stack_traces(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_profile(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_start_remote_debugger(JSContext *ctx, LkCallFrame *frame);
LkValue *lk_strong_values(JSRuntime *rt, size_t *count);
int getRSS(size_t *rss);
int getPeakRSS(size_t *peak);
bool JSGlobalObject__setTimeZone(JSContext *ctx, const EncodedSlice *time_zone);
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
bool Bun__refusesCodeOutsideExecutable(JSContext *ctx);
bool Bun__isCompiledProgramFile(const BunString *path);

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
    for (JSWalk walk = js_walk_begin(ctx->rt); walk.frame; js_walk_next(&walk)) {
        if (!walk.code)
            continue;
        JSAtom name = walk.code->filename;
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

/// `drainMicrotasks()` of `bun:jsc`: the jobs run before the ticks, which come first at every other checkpoint.
static LkValue native_modules_drain_microtasks(JSContext *ctx, LkCallFrame *frame)
{
    JSC__VM__drainMicrotasks(ctx->rt);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    JSC__JSGlobalObject__drainMicrotasks(lk_realm_default(ctx));
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue native_modules_heap_size(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewInt64(ctx, lk_vm_heap_size(ctx->rt)));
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
    return lk_bool(JS_VALUE_GET_TAG(right) != JS_TAG_STRING || js_text_length(JS_VALUE_GET_STRING(right)) != 0);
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

/// `counts` has one number per class, then those of strings, symbols, BigInts, shapes, which JavaScriptCore calls Structure,
/// module records, readable and writable streams, module namespaces.
static LkValue native_modules_count_object(JSContext *ctx, const uint32_t *counts, uint32_t class_count)
{
    LkValue result = lk_own(ctx, JS_NewObject(ctx));
    if (result == LK_EMPTY)
        return LK_EMPTY;
    JSAtom shape = JS_NewAtom(ctx, "Structure");
    if (shape == JS_ATOM_NULL)
        return LK_EMPTY;
    JSAtom record = JS_NewAtom(ctx, "ModuleRecord");
    if (record == JS_ATOM_NULL) {
        JS_FreeAtom(ctx, shape);
        return LK_EMPTY;
    }
    JSAtom readable = JS_NewAtom(ctx, "ReadableStream");
    JSAtom writable = JS_NewAtom(ctx, "WritableStream");
    JSAtom namespaces = JS_NewAtom(ctx, "ModuleNamespaceObject");
    if (readable == JS_ATOM_NULL || writable == JS_ATOM_NULL || namespaces == JS_ATOM_NULL) {
        JS_FreeAtom(ctx, shape);
        JS_FreeAtom(ctx, record);
        JS_FreeAtom(ctx, readable);
        JS_FreeAtom(ctx, writable);
        JS_FreeAtom(ctx, namespaces);
        return LK_EMPTY;
    }
    const JSAtom primitives[] = { JS_ATOM_string, JS_ATOM_symbol, JS_ATOM_BigInt, shape, record, readable, writable, namespaces };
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
    JS_FreeAtom(ctx, shape);
    JS_FreeAtom(ctx, record);
    JS_FreeAtom(ctx, readable);
    JS_FreeAtom(ctx, writable);
    JS_FreeAtom(ctx, namespaces);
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

typedef struct NativeModulesStrings {
    const void **items;
    size_t count;
    size_t capacity;
} NativeModulesStrings;

static void native_modules_note_string(NativeModulesStrings *strings, JSValueConst value)
{
    int tag = JS_VALUE_GET_TAG(value);
    if (tag != JS_TAG_STRING && tag != JS_TAG_STRING_ROPE)
        return;
    if (strings->count == strings->capacity) {
        strings->capacity = strings->capacity ? strings->capacity * 2 : 4096;
        strings->items = realloc(strings->items, strings->capacity * sizeof(*strings->items));
        if (!strings->items)
            abort();
    }
    strings->items[strings->count++] = JS_VALUE_GET_PTR(value);
}

/// The strings that the properties and the elements of `object` hold.
static void native_modules_note_strings(NativeModulesStrings *strings, const JSObject *object)
{
    const JSShape *shape = object->shape;
    const JSShapeProperty *property = get_shape_prop((JSShape *)shape);
    for (int i = 0; i < shape->prop_count; i++) {
        if (property[i].atom == JS_ATOM_NULL)
            continue;
        int kind = property[i].flags & JS_PROP_TMASK;
        if (kind == JS_PROP_NORMAL)
            native_modules_note_string(strings, object->prop[i].u.value);
        else if (kind == JS_PROP_VARREF)
            native_modules_note_string(strings, *object->prop[i].u.var_ref->pvalue);
    }
    if (js_has_fast_elements(object) && (js_class_of(object) == JS_CLASS_ARRAY || js_class_of(object) == JS_CLASS_ARGUMENTS)) {
        for (uint32_t i = 0; i < js_elements_length(object); i++)
            native_modules_note_string(strings, js_elements_as_values(object)[i]);
    }
    if (js_has_fast_elements(object) && js_class_of(object) == JS_CLASS_MAPPED_ARGUMENTS) {
        for (uint32_t i = 0; i < js_elements_length(object); i++)
            native_modules_note_string(strings, *object->u.array.u.var_refs[i]->pvalue);
    }
}

static int native_modules_compare_addresses(const void *left, const void *right)
{
    uintptr_t a = (uintptr_t)*(const void *const *)left, b = (uintptr_t)*(const void *const *)right;
    return (a > b) - (a < b);
}

/// The engine keeps no list of its strings. What objects hold is counted, each string once.
static uint32_t native_modules_distinct_strings(NativeModulesStrings *strings)
{
    if (strings->count)
        qsort(strings->items, strings->count, sizeof(*strings->items), native_modules_compare_addresses);
    uint32_t distinct = 0;
    for (size_t i = 0; i < strings->count; i++)
        distinct += !i || strings->items[i] != strings->items[i - 1];
    free(strings->items);
    return distinct;
}

/// Whether `object` has a `[Symbol.toStringTag]` of its own that is the string `tag`.
static bool native_modules_has_tag(JSObject *object, const char *tag)
{
    if (!object)
        return false;
    JSProperty *property;
    const JSShapeProperty *found = find_own_property(&property, object, JS_ATOM_Symbol_toStringTag);
    if (!found || (found->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(property->u.value) != JS_TAG_STRING)
        return false;
    JSString *text = JS_VALUE_GET_STRING(property->u.value);
    return !js_text_is_wide(text) && js_text_length(text) == strlen(tag) && !memcmp(str8(text), tag, js_text_length(text));
}

/// The web streams are classes of JavaScript here: their objects are of the class `Object`. They and their prototypes
/// are counted by the names that JavaScriptCore has them under, and so are the classes of module namespaces.
static uint32_t native_modules_type_of(JSRuntime *rt, JSObject *object)
{
    if (js_is_module_ns(object) || lk_module_live_is(JS_MKPTR(JS_TAG_OBJECT, (void *)object)))
        return rt->class_count + 7;
    if (js_class_of(object) != JS_CLASS_OBJECT)
        return js_class_of(object);
    static const char *const streams[] = { "ReadableStream", "WritableStream" };
    for (size_t i = 0; i < countof(streams); i++) {
        if (native_modules_has_tag(object, streams[i]) || native_modules_has_tag(object->shape->proto, streams[i]))
            return rt->class_count + 5 + i;
    }
    return js_class_of(object);
}

static void native_modules_count_heap(JSRuntime *rt, NativeModulesHeap *heap)
{
    *heap = (NativeModulesHeap){ .class_count = rt->class_count };
    heap->counts = calloc(2 * ((size_t)rt->class_count + 8), sizeof(uint32_t));
    if (!heap->counts)
        abort();
    heap->protected_counts = heap->counts + rt->class_count + 8;
    NativeModulesStrings strings = { 0 };
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_SHAPE)
            heap->counts[rt->class_count + 3]++;
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        heap->objects++;
        heap->counts[native_modules_type_of(rt, (JSObject *)header)]++;
        native_modules_note_strings(&strings, (JSObject *)header);
    }
    heap->counts[rt->class_count] = native_modules_distinct_strings(&strings);
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (lk_context_host(realm) != realm)
            continue;
        heap->globals++;
        struct list_head *module;
        list_for_each(module, &realm->loaded_modules) {
            heap->objects++;
            heap->counts[rt->class_count + 4]++;
        }
        if (JS_IsObject(realm->global_obj))
            heap->counts[js_class_of(JS_VALUE_GET_OBJ(realm->global_obj))]--;
    }
    LkValue *values = lk_strong_values(rt, &heap->protected_values);
    for (size_t i = 0; i < heap->protected_values; i++) {
        JSValueConst value = lk_decode(values[i]);
        int tag = JS_VALUE_GET_TAG(value);
        uint32_t type = tag == JS_TAG_OBJECT ? native_modules_type_of(rt, JS_VALUE_GET_OBJ(value))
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
    if (protected_types == LK_EMPTY || !native_modules_put_size(ctx, lk_decode(types), "GlobalObject", heap.globals))
        return LK_EMPTY;
    LkValue stats = lk_own(ctx, JS_NewObject(ctx));
    if (stats == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst object = lk_decode(stats);
    size_t size = lk_vm_heap_size(rt), capacity = JSC__VM__heapCapacity(rt);
    if (capacity < size)
        capacity = size;
    if (!native_modules_put(ctx, object, "objectTypeCounts", lk_dup(types)) || !native_modules_put(ctx, object, "protectedObjectTypeCounts", lk_dup(protected_types))
        || !native_modules_put_size(ctx, object, "heapSize", size) || !native_modules_put_size(ctx, object, "heapCapacity", capacity)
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

/// quickjs-ng has no JIT. The answer of a Bun whose JIT is off, to whatever it is asked about.
static LkValue native_modules_leave_the_compiler(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

/// A Bun without a JIT says 1000000 for a function that has bytecode, so that a loop which waits for the optimizing compiler
/// ends. quickjs-ng makes the bytecode of a function when it reads the script, so here that holds for one that never ran too.
static LkValue native_modules_number_of_dfg_compiles(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return LK_UNDEFINED;
    JSValueConst value = lk_decode(frame->argv[0]);
    bool has_bytecode = JS_IsObject(value) && js_class_has_bytecode(js_class_of(JS_VALUE_GET_OBJ(value)));
    return lk_peek(JS_NewInt32(ctx, has_bytecode ? 1000000 : 0));
}

/// Nothing is optimized, so nothing is optimized a second time.
static LkValue native_modules_reoptimization_retry_count(JSContext *ctx, LkCallFrame *frame)
{
    return frame->argc ? lk_peek(JS_NewInt32(ctx, 0)) : LK_UNDEFINED;
}

/// No time is spent compiling to machine code.
static LkValue native_modules_total_compile_time(JSContext *ctx, LkCallFrame *frame)
{
    return lk_peek(JS_NewInt32(ctx, 0));
}

/// No executable has bytecode that an order file arranged, which is the case in which JavaScriptCore answers `null`.
static LkValue native_modules_bytecode_order_stats(JSContext *ctx, LkCallFrame *frame)
{
    return LK_NULL;
}

static __attribute__((format(printf, 2, 3))) void native_modules_write(StringBuffer *text, const char *format, ...)
{
    char part[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(part, sizeof(part), format, arguments);
    va_end(arguments);
    string_buffer_puts8(text, part);
}

static void native_modules_write_atom(JSContext *ctx, StringBuffer *text, JSAtom atom)
{
    string_buffer_concat_value_free(text, JS_AtomToString(ctx, atom));
}

/// A rope that nobody has read is not read for its description, which would end it being one.
static void native_modules_describe_string(StringBuffer *text, JSValueConst value)
{
    while (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE) {
        const JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
        if (JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || js_text_length(JS_VALUE_GET_STRING(rope->right)) != 0) {
            native_modules_write(text, "String (rope) (unresolved),8Bit:(%d),length:(%" PRIu32 ")", !rope->is_wide_char, rope->len);
            return;
        }
        value = rope->left;
    }
    JSString *string = JS_VALUE_GET_STRING(value);
    native_modules_write(text, "String%s,8Bit:(%d),length:(%" PRIu32 "): ", js_text_kind(string) ? " (atomic)" : "",
        !js_text_is_wide(string), (uint32_t)js_text_length(string));
    string_buffer_concat(text, string, 0, js_text_length(string));
}

/// A private symbol that is no `#name` of a class is bookkeeping of ours, which JavaScriptCore keeps beside the object.
static bool native_modules_is_mark(JSContext *ctx, JSAtom name)
{
    if (JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_PRIVATE)
        return false;
    JSString *description = ctx->rt->atom_array[name];
    return !js_text_length(description) || string_get(description, 0) != '#';
}

/// What JavaScriptCore calls a structure is a shape here: objects that have the same one share its number.
JSAtom lk_lazy_made_name(JSContext *ctx, JSValueConst object, uint32_t *index);
JSValueConst lk_process_properties(JSContext *ctx, JSValueConst object);

static void native_modules_describe_object(JSContext *ctx, StringBuffer *text, const JSObject *object)
{
    JSShape *shape = object->shape;
    native_modules_write(text, "Object: 0x%" PRIxPTR " (Structure 0x%" PRIxPTR ":[0x%" PRIxPTR "/%u, ", (uintptr_t)object,
        (uintptr_t)shape, (uintptr_t)shape, (unsigned)js_class_of(object));
    if (js_class_of(object) == JS_CLASS_PROXY)
        native_modules_write(text, "ProxyObject");
    else if (js_class_of(object) == JS_CLASS_MODULE_NS || lk_module_live_is(JS_MKPTR(JS_TAG_OBJECT, (void *)object)))
        native_modules_write(text, "ModuleNamespaceObject");
    else
        native_modules_write_atom(ctx, text, ctx->rt->class_array[js_class_of(object)].class_name);
    native_modules_write(text, ", {");
    const char *separator = "";
    for (int i = 0; i < shape->prop_count; i++) {
        JSAtom name = get_shape_prop(shape)[i].atom;
        if (name == JS_ATOM_NULL || js_is_made_by_host(&object->prop[i], get_shape_prop(shape)[i].flags) || native_modules_is_mark(ctx, name))
            continue;
        native_modules_write(text, "%s", separator);
        native_modules_write_atom(ctx, text, name);
        native_modules_write(text, ":%d", i);
        separator = ", ";
    }
    JSValueConst holder = lk_process_properties(ctx, JS_MKPTR(JS_TAG_OBJECT, (void *)object));
    uint32_t index = 0;
    for (JSAtom name; (name = lk_lazy_made_name(ctx, holder, &index)) != JS_ATOM_NULL;) {
        native_modules_write(text, "%s", separator);
        native_modules_write_atom(ctx, text, name);
        native_modules_write(text, ":%" PRIu32, shape->prop_count + index - 1);
        separator = ", ";
    }
    native_modules_write(text, "}");
    if (shape->proto)
        native_modules_write(text, ", Proto:0x%" PRIxPTR, (uintptr_t)shape->proto);
    native_modules_write(text, "]), StructureID: %" PRIuPTR, (uintptr_t)shape);
}

static LkValue native_modules_describe(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return LK_UNDEFINED;
    JSValueConst value = lk_decode(frame->argv[0]);
    StringBuffer text;
    if (string_buffer_init(ctx, &text, 64))
        return LK_EMPTY;
    switch (JS_VALUE_GET_NORM_TAG(value)) {
    case JS_TAG_UNDEFINED:
        native_modules_write(&text, "Undefined");
        break;
    case JS_TAG_NULL:
        native_modules_write(&text, "Null");
        break;
    case JS_TAG_BOOL:
        native_modules_write(&text, JS_VALUE_GET_BOOL(value) ? "True" : "False");
        break;
    case JS_TAG_INT:
        native_modules_write(&text, "Int32: %" PRId32, JS_VALUE_GET_INT(value));
        break;
    case JS_TAG_FLOAT64: {
        double number = JS_VALUE_GET_FLOAT64(value);
        int64_t bits;
        memcpy(&bits, &number, sizeof(bits));
        native_modules_write(&text, "Double: %" PRId64 ", %f", bits, number);
        break;
    }
    case JS_TAG_SHORT_BIG_INT:
        native_modules_write(&text, "BigInt[short]: %" PRId64, (int64_t)JS_VALUE_GET_SHORT_BIG_INT(value));
        break;
    case JS_TAG_BIG_INT: {
        const JSBigInt *number = JS_VALUE_GET_PTR(value);
        native_modules_write(&text, "BigInt[heap-allocated]: addr=0x%" PRIxPTR ", length=%" PRIu32 ", sign=%s", (uintptr_t)number,
            number->len, (js_slimb_t)number->tab[number->len - 1] < 0 ? "true" : "false");
        break;
    }
    case JS_TAG_SYMBOL:
        native_modules_write(&text, "Symbol: 0x%" PRIxPTR, (uintptr_t)JS_VALUE_GET_PTR(value));
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
        native_modules_describe_string(&text, value);
        break;
    case JS_TAG_OBJECT:
        native_modules_describe_object(ctx, &text, JS_VALUE_GET_OBJ(value));
        break;
    default:
        native_modules_write(&text, "Cell: 0x%" PRIxPTR, (uintptr_t)JS_VALUE_GET_PTR(value));
        break;
    }
    return lk_own(ctx, string_buffer_end(&text));
}

/// The elements of an array that has them side by side: where they are, and for how many there is room. Every other object,
/// and an array that keeps its elements as properties, has no such memory.
static LkValue native_modules_describe_array(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return LK_UNDEFINED;
    JSValueConst value = lk_decode(frame->argv[0]);
    if (!JS_IsObject(value))
        return lk_own(ctx, JS_NewString(ctx, "<not object>"));
    const JSObject *object = JS_VALUE_GET_OBJ(value);
    const void *elements = NULL;
    uint32_t length = 0, room = 0;
    if (js_class_of(object) == JS_CLASS_ARRAY) {
        JSValueConst stored = object->prop[0].u.value;
        length = JS_VALUE_GET_TAG(stored) == JS_TAG_INT ? (uint32_t)JS_VALUE_GET_INT(stored) : (uint32_t)JS_VALUE_GET_FLOAT64(stored);
        if (js_has_fast_elements(object)) {
            elements = js_elements_as_values(object);
            room = object->u.array.u1.size;
        }
    }
    char address[32] = "(nil)", text[128];
    if (elements)
        snprintf(address, sizeof(address), "0x%" PRIxPTR, (uintptr_t)elements);
    snprintf(text, sizeof(text), "<Elements: %s; public length: %" PRIu32 "; vector length: %" PRIu32 ">", address, length, room);
    return lk_own(ctx, JS_NewString(ctx, text));
}

static size_t native_modules_string_size(const JSString *string)
{
    size_t characters = ((size_t)js_text_length(string) << js_text_is_wide(string)) + !js_text_is_wide(string);
    if (string->kind == JS_STRING_KIND_SLICE)
        return sizeof(JSString) + sizeof(JSStringSlice);
    if (string->kind == JS_STRING_KIND_INDIRECT)
        return sizeof(JSString) + sizeof(void *) + characters;
    if (string->kind == JS_STRING_KIND_EXTERNAL)
        return sizeof(JSString) + sizeof(JSStringExternal) + characters;
    return sizeof(JSString) + characters;
}

/// What the engine holds for the object itself. What it refers to is not counted.
static size_t native_modules_object_size(const JSObject *object)
{
    size_t size = sizeof(*object) + (size_t)object->shape->prop_size * sizeof(JSProperty);
    switch (js_class_of(object)) {
    case JS_CLASS_ARRAY:
        return size + (js_has_fast_elements(object) ? (size_t)object->u.array.u1.size * sizeof(JSValue) : 0);
    case JS_CLASS_ARGUMENTS:
        return size + (js_has_fast_elements(object) ? (size_t)js_elements_length(object) * sizeof(JSValue) : 0);
    case JS_CLASS_MAPPED_ARGUMENTS:
        return size + (js_has_fast_elements(object) ? (size_t)js_elements_length(object) * sizeof(JSVarRef *) : 0);
    case JS_CLASS_ARRAY_BUFFER:
    case JS_CLASS_SHARED_ARRAY_BUFFER:
        return size + sizeof(JSArrayBuffer) + js_fields(object, array_buffer)->byte_length;
    case JS_CLASS_MAP:
    case JS_CLASS_SET:
    case JS_CLASS_WEAKMAP:
    case JS_CLASS_WEAKSET: {
        const JSMapState *map = js_fields(object, map_state);
        return size + sizeof(*map) + map->record_count * (map->is_weak ? sizeof(JSWeakMapRecord) : sizeof(JSMapRecord)) + map->hash_size * sizeof(*map->hash_table);
    }
    case JS_CLASS_PROMISE:
        return size;
    case JS_CLASS_BOUND_FUNCTION:
        return size + sizeof(JSBoundFunction) + (size_t)js_fields(object, bound_function)->argc * sizeof(JSValue);
    default:
        if (js_class_has_bytecode(js_class_of(object)))
            return size + (size_t)object->u.func.function_bytecode->closure_var_count * sizeof(JSVarRef *);
        if (js_class_of(object) >= JS_CLASS_UINT8C_ARRAY && js_class_of(object) <= JS_CLASS_DATAVIEW)
            return size + sizeof(JSTypedArray);
        return size;
    }
}

/// What a generated class reports for the native memory of an object: `memory_cost`, else `estimated_size`. 0 for a class
/// that reports nothing.
static size_t native_modules_reported_size(LkValue value, const BindgenClass *type)
{
    while (type && !type->memory_cost && !type->estimated_size)
        type = type->base;
    const void *payload = type ? bindgen_payload(value, type) : NULL;
    if (!payload)
        return 0;
    return (type->memory_cost ? type->memory_cost : type->estimated_size)(payload);
}

/// The cell and the struct of a generated class, and what the class reports for them.
static size_t native_modules_instance_size(LkValue value, const BindgenClass *type)
{
    size_t size = offsetof(LkInstance, class_info) + type->cell_size + (type->struct_size ? *type->struct_size : 0);
    return size + native_modules_reported_size(value, type);
}

/// The native memory behind an object of a generated class: its struct and what the class reports. 0 for every other
/// object.
size_t lk_instance_memory(const JSObject *object)
{
    LkValue value = lk_peek(JS_MKPTR(JS_TAG_OBJECT, (JSObject *)object));
    const BindgenClass *type = bindgen_class_of(value);
    if (!type || !js_fields(object, opaque))
        return 0;
    size_t reported = native_modules_reported_size(value, type);
    return reported ? reported + (type->struct_size ? *type->struct_size : 0) : 0;
}

/// What a heap snapshot gives as the size of an object, the struct of a generated class included.
size_t lk_object_memory(const JSObject *object)
{
    LkValue value = lk_peek(JS_MKPTR(JS_TAG_OBJECT, (JSObject *)object));
    const BindgenClass *type = bindgen_class_of(value);
    return native_modules_object_size(object) + (type && js_fields(object, opaque) ? native_modules_instance_size(value, type) : 0);
}

size_t lk_string_memory(const JSString *string)
{
    return native_modules_string_size(string);
}

static LkValue native_modules_estimate_shallow_memory_usage(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    size_t size = 0;
    switch (JS_VALUE_GET_NORM_TAG(value)) {
    case JS_TAG_STRING:
    case JS_TAG_SYMBOL:
        size = native_modules_string_size(JS_VALUE_GET_PTR(value));
        break;
    case JS_TAG_STRING_ROPE:
        size = sizeof(JSStringRope);
        break;
    case JS_TAG_BIG_INT:
        size = sizeof(JSBigInt) + ((const JSBigInt *)JS_VALUE_GET_PTR(value))->len * sizeof(js_limb_t);
        break;
    case JS_TAG_OBJECT: {
        const JSObject *object = JS_VALUE_GET_OBJ(value);
        size = native_modules_object_size(object);
        const BindgenClass *type = bindgen_class_of(frame->argv[0]);
        if (type && js_fields(object, opaque))
            size += native_modules_instance_size(frame->argv[0], type);
        break;
    }
    }
    return lk_own(ctx, JS_NewInt64(ctx, size));
}

/// The seed of `Math.random` of a context. The engine keeps only the state that follows from it.
typedef struct NativeModulesRandom {
    uint32_t seed;
    bool is_seeded;
} NativeModulesRandom;

static const LkStateOps native_modules_random_ops = { .size = sizeof(NativeModulesRandom) };

/// SplitMix64 spreads the seed over the state of the engine's generator, which must not be zero.
static void native_modules_seed(JSContext *ctx, NativeModulesRandom *random, uint32_t seed)
{
    uint64_t state = seed + 0x9e3779b97f4a7c15ull;
    state = (state ^ state >> 30) * 0xbf58476d1ce4e5b9ull;
    state = (state ^ state >> 27) * 0x94d049bb133111ebull;
    state ^= state >> 31;
    ctx->random_state = state ? state : 1;
    *random = (NativeModulesRandom){ seed, true };
}

/// A context starts with a random state and no seed. The first one that is asked for is drawn from that state and applied, so
/// that `setRandomSeed` with it repeats what follows.
static LkValue native_modules_get_random_seed(JSContext *ctx, LkCallFrame *frame)
{
    NativeModulesRandom *random = lk_state(ctx, LK_UNIT_NATIVE_MODULES, &native_modules_random_ops);
    if (!random->is_seeded)
        native_modules_seed(ctx, random, ctx->random_state >> 32);
    return lk_own(ctx, JS_NewInt64(ctx, random->seed));
}

static LkValue native_modules_set_random_seed(JSContext *ctx, LkCallFrame *frame)
{
    uint32_t seed;
    if (JS_ToUint32(ctx, &seed, frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED))
        return LK_EMPTY;
    native_modules_seed(ctx, lk_state(ctx, LK_UNIT_NATIVE_MODULES, &native_modules_random_ops), seed);
    return LK_UNDEFINED;
}

/// The message has the whole name, whatever its length and also with a NUL in it.
static JSValue native_modules_refuse_time_zone(JSContext *ctx, JSValueConst name)
{
    JSValue message = JS_ConcatString3(ctx, "Invalid timezone: \"", js_dup(name), "\"");
    if (JS_IsException(message))
        return JS_EXCEPTION;
    JSValue error = JS_MakeError2(ctx, JS_TYPE_ERROR, true, "");
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, message);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

/// Returns the name of the zone as it was given: there is no table of the other names of a zone here, as ICU has one.
static LkValue native_modules_set_time_zone(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    if (!JS_IsString(value))
        return lk_own(ctx, JS_ThrowTypeError(ctx, "setTimeZone requires a timezone string"));
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, value);
    if (!name)
        return LK_EMPTY;
    EncodedSlice zone = { (const unsigned char *)((uintptr_t)name | LK_SLICE_UTF8), length };
    JSValue result;
    if (!JSGlobalObject__setTimeZone(ctx, &zone))
        result = native_modules_refuse_time_zone(ctx, value);
    else if (!strcmp(name, "UTC") || !strcmp(name, "GMT"))
        result = JS_NewString(ctx, *name == 'U' ? "Etc/UTC" : "Etc/GMT");
    else
        result = JS_NewStringLen(ctx, name, length);
    JS_FreeCString(ctx, name);
    return lk_own(ctx, result);
}

LkValue ByteRangeMapping__findExecutedLines(JSContext *ctx, const BunString *source_url, bool ignore_source_map);

/// The row that the table of `bun test --coverage` has for a file so far.
static LkValue native_modules_code_coverage_for_file(JSContext *ctx, LkCallFrame *frame)
{
    BunString name = lk_to_bun(ctx, frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED);
    if (name.tag == LK_BUN_STRING_DEAD)
        return LK_EMPTY;
    bool ignores_source_map = frame->argc > 1 && JS_ToBool(ctx, lk_decode(frame->argv[1])) > 0;
    LkValue row = ByteRangeMapping__findExecutedLines(ctx, &name, ignores_source_map);
    if (name.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(name.impl.wtf);
    if (row == LK_NULL)
        return lk_own(ctx, JS_ThrowPlainError(ctx, "No source for file"));
    if (row == LK_UNDEFINED)
        return lk_own(ctx, JS_NewArray(ctx));
    return row;
}

/// What quickjs-ng can answer, in the order of Bun. A missing name is `undefined` to `require` and a `SyntaxError` to `import`.
LkValue lk_native_module_BunJSC(JSContext *ctx)
{
    static const struct {
        const char *name;
        LkHostFunction *function;
    } functions[] = {
        { "bytecodeOrderStats", native_modules_bytecode_order_stats },
        { "callerSourceOrigin", native_modules_caller_source_origin },
        { "jscDescribe", native_modules_describe },
        { "jscDescribeArray", native_modules_describe_array },
        { "drainMicrotasks", native_modules_drain_microtasks },
        { "edenGC", native_modules_collect },
        { "fullGC", native_modules_collect },
        { "gcAndSweep", native_modules_collect },
        { "getRandomSeed", native_modules_get_random_seed },
        { "heapSize", native_modules_heap_size },
        { "heapStats", native_modules_heap_stats },
        { "startSamplingProfiler", lk_profiler_start_sampling },
        { "samplingProfilerStackTraces", lk_profiler_stack_traces },
        { "noInline", native_modules_leave_the_compiler },
        { "isRope", native_modules_is_rope },
        { "memoryUsage", native_modules_memory_usage },
        { "noFTL", native_modules_leave_the_compiler },
        { "noOSRExitFuzzing", native_modules_leave_the_compiler },
        { "numberOfDFGCompiles", native_modules_number_of_dfg_compiles },
        { "optimizeNextInvocation", native_modules_leave_the_compiler },
        { "releaseWeakRefs", native_modules_release_weak_refs },
        { "reoptimizationRetryCount", native_modules_reoptimization_retry_count },
        { "setRandomSeed", native_modules_set_random_seed },
        { "startRemoteDebugger", lk_profiler_start_remote_debugger },
        { "totalCompileTime", native_modules_total_compile_time },
        { "getProtectedObjects", native_modules_protected_objects },
        { "generateHeapSnapshotForDebugging", lk_heap_snapshot },
        { "profile", lk_profiler_profile },
        { "setTimeZone", native_modules_set_time_zone },
        { "serialize", bindgen_StructuredClone_jsSerialize },
        { "deserialize", bindgen_StructuredClone_jsDeserialize },
        { "estimateShallowMemoryUsageOf", native_modules_estimate_shallow_memory_usage },
        { "percentAvailableMemoryInUse", native_modules_percent_available_memory_in_use },
        { "describe", native_modules_describe },
        { "describeArray", native_modules_describe_array },
        { "setTimezone", native_modules_set_time_zone },
        { "codeCoverageForFile", native_modules_code_coverage_for_file },
    };
    LkValue exports = lk_own(ctx, JS_NewObject(ctx));
    for (size_t i = 0; i < countof(functions) && exports != LK_EMPTY; i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, 1, functions[i].function, false);
        if (JS_IsException(function) || !native_modules_put(ctx, lk_decode(exports), functions[i].name, function))
            return LK_EMPTY;
    }
    return exports;
}
