#include "../lokma.h"

#include <inttypes.h>
#include <time.h>

size_t JSC__VM__runGC(JSRuntime *rt, bool sync);
void lk_process_each(JSRuntime *rt, void (*each)(void *opaque, JSValueConst process), void *opaque);
void lk_bindgen_each_field(JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque);
void lk_module_each_field(JSRuntime *rt, JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque);
void lk_module_each_child(JSRuntime *rt, JSValueConst value, void (*child)(void *opaque, JSValueConst value), void *opaque);
size_t JSC__VM__heapSize(JSRuntime *rt);
size_t JSC__VM__heapCapacity(JSRuntime *rt);
size_t JSC__VM__extraMemorySize(JSRuntime *rt);
size_t lk_object_memory(const JSObject *object);
size_t lk_string_memory(const JSString *string);
void lk_error_remap_position(JSContext *ctx, BunString *source_url, int32_t *line, int32_t *column);
bool Bun__mkdirp(JSContext *ctx, const char *path);
void Bun__VirtualMachine__setSamplingProfilerDirectory(void *bun_vm, const BunString *directory);
extern size_t Bun__Feature__heap_snapshot;

LkValue lk_profiler_heap_snapshot(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_start_sampling(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_stack_traces(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_profile(JSContext *ctx, LkCallFrame *frame);
LkValue lk_profiler_start_remote_debugger(JSContext *ctx, LkCallFrame *frame);
uint8_t Bun__codeGenerationFromStrings(void);

enum {
    PROFILER_DEFAULT_INTERVAL_US = 1000,
    PROFILER_POLLS_WHILE_SAMPLING = 100,
    PROFILER_MOST_FRAMES = 512,
    PROFILER_LONGEST_NAME = 1024,
    PROFILER_KNOWN_NAMES = 64,
    PROFILER_CPU_LOG = 0,
    PROFILER_JSC_LOG = 1,
    PROFILER_V8_LOG = 2,
    PROFILER_LOGS = 3,
};

static void *profiler_grow(void *items, size_t *capacity, size_t needed, size_t size)
{
    if (needed <= *capacity)
        return items;
    size_t wanted = *capacity ? *capacity : 64;
    while (wanted < needed)
        wanted *= 2;
    items = realloc(items, wanted * size);
    if (!items)
        abort();
    *capacity = wanted;
    return items;
}

static void *profiler_allocate(size_t count, size_t size)
{
    void *memory = calloc(count ? count : 1, size);
    if (!memory)
        abort();
    return memory;
}

/// Keys are never zero.
typedef struct ProfilerMap {
    uint64_t *keys;
    uint32_t *values;
    size_t mask;
    size_t count;
} ProfilerMap;

static size_t profiler_map_slot(const ProfilerMap *map, uint64_t key)
{
    size_t i = (key * 0x9e3779b97f4a7c15ull) >> 32 & map->mask;
    while (map->keys[i] && map->keys[i] != key)
        i = (i + 1) & map->mask;
    return i;
}

static uint32_t *profiler_map_find(const ProfilerMap *map, uint64_t key)
{
    if (!map->keys)
        return NULL;
    size_t i = profiler_map_slot(map, key);
    return map->keys[i] ? &map->values[i] : NULL;
}

static uint32_t *profiler_map_add(ProfilerMap *map, uint64_t key, bool *is_new)
{
    if (!map->keys || (map->count + 1) * 2 > map->mask) {
        ProfilerMap old = *map;
        size_t size = old.keys ? (old.mask + 1) * 2 : 64;
        map->keys = profiler_allocate(size, sizeof(*map->keys));
        map->values = profiler_allocate(size, sizeof(*map->values));
        map->mask = size - 1;
        for (size_t i = 0; old.keys && i <= old.mask; i++) {
            if (!old.keys[i])
                continue;
            size_t to = profiler_map_slot(map, old.keys[i]);
            map->keys[to] = old.keys[i];
            map->values[to] = old.values[i];
        }
        free(old.keys);
        free(old.values);
    }
    size_t i = profiler_map_slot(map, key);
    *is_new = !map->keys[i];
    if (*is_new) {
        map->keys[i] = key;
        map->values[i] = 0;
        map->count++;
    }
    return &map->values[i];
}

static void profiler_map_free(ProfilerMap *map)
{
    free(map->keys);
    free(map->values);
    *map = (ProfilerMap){ 0 };
}

/// Texts, each one once. They are UTF-8, or WTF-8 where a text of the engine has half of a surrogate pair.
typedef struct ProfilerStrings {
    char **items;
    size_t count;
    size_t capacity;
    ProfilerMap map;
} ProfilerStrings;

static uint64_t profiler_hash_text(const char *text)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (; *text; text++)
        hash = (hash ^ (uint8_t)*text) * 0x100000001b3ull;
    return hash ? hash : 1;
}

static uint32_t profiler_intern(ProfilerStrings *strings, const char *text)
{
    uint64_t key = profiler_hash_text(text);
    bool is_new;
    uint32_t *found;
    for (;; key += 2) {
        found = profiler_map_add(&strings->map, key, &is_new);
        if (is_new)
            break;
        if (!strcmp(strings->items[*found], text))
            return *found;
    }
    strings->items = profiler_grow(strings->items, &strings->capacity, strings->count + 1, sizeof(*strings->items));
    strings->items[strings->count] = strdup(text);
    if (!strings->items[strings->count])
        abort();
    *found = strings->count;
    return strings->count++;
}

static void profiler_strings_free(ProfilerStrings *strings)
{
    for (size_t i = 0; i < strings->count; i++)
        free(strings->items[i]);
    free(strings->items);
    profiler_map_free(&strings->map);
    *strings = (ProfilerStrings){ 0 };
}

static void profiler_put_code_point(DynBuf *out, uint32_t c)
{
    uint8_t bytes[4];
    size_t length;
    if (c < 0x80) {
        bytes[0] = c, length = 1;
    } else if (c < 0x800) {
        bytes[0] = 0xc0 | c >> 6, bytes[1] = 0x80 | (c & 63), length = 2;
    } else if (c < 0x10000) {
        bytes[0] = 0xe0 | c >> 12, bytes[1] = 0x80 | (c >> 6 & 63), bytes[2] = 0x80 | (c & 63), length = 3;
    } else {
        bytes[0] = 0xf0 | c >> 18, bytes[1] = 0x80 | (c >> 12 & 63), bytes[2] = 0x80 | (c >> 6 & 63), bytes[3] = 0x80 | (c & 63), length = 4;
    }
    dbuf_put(out, bytes, length);
}

/// Appends at most `most` code units of a text of the engine, without linearizing or allocating anything in it.
static void profiler_put_string(DynBuf *out, const JSString *string, size_t most)
{
    size_t length = js_text_length(string) < most ? js_text_length(string) : most;
    const void *data = strv((JSString *)string);
    for (size_t i = 0; i < length; i++) {
        uint32_t c = js_text_is_wide(string) ? ((const uint16_t *)data)[i] : ((const uint8_t *)data)[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < js_text_length(string)) {
            uint32_t low = ((const uint16_t *)data)[i + 1];
            if (low >= 0xdc00 && low < 0xe000) {
                c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
                i++;
            }
        }
        if (c)
            profiler_put_code_point(out, c);
        else
            dbuf_put(out, "\xc0\x80", 2);
    }
}

/// The text so far, terminated. The next append overwrites the terminator.
static const char *profiler_text(DynBuf *out)
{
    dbuf_putc(out, 0);
    if (dbuf_error(out))
        abort();
    out->size--;
    return (const char *)out->buf;
}

static void profiler_put_atom(JSRuntime *rt, DynBuf *out, JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom))
        dbuf_printf(out, "%" PRIu32, __JS_AtomToUInt32(atom));
    else if (atom != JS_ATOM_NULL)
        profiler_put_string(out, rt->atom_array[atom], PROFILER_LONGEST_NAME);
}

static uint32_t profiler_intern_atom(JSRuntime *rt, ProfilerStrings *strings, const char *prefix, JSAtom atom, const char *suffix)
{
    DynBuf text;
    dbuf_init(&text);
    dbuf_putstr(&text, prefix);
    profiler_put_atom(rt, &text, atom);
    dbuf_putstr(&text, suffix);
    uint32_t id = profiler_intern(strings, profiler_text(&text));
    dbuf_free(&text);
    return id;
}

/// A JSON string in ASCII. Reads WTF-8 and the two bytes that stand for a zero.
static void profiler_put_json_text(DynBuf *out, const char *text)
{
    const uint8_t *p = (const uint8_t *)text;
    dbuf_putc(out, '"');
    while (*p) {
        uint32_t c = *p++;
        if (c >= 0x80) {
            int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
            c &= 0x3f >> more;
            for (; more && (*p & 0xc0) == 0x80; more--)
                c = c << 6 | (*p++ & 63);
        }
        if (c == '"' || c == '\\')
            dbuf_printf(out, "\\%c", c);
        else if (c >= 0x20 && c < 0x7f)
            dbuf_putc(out, c);
        else if (c < 0x10000)
            dbuf_printf(out, "\\u%04x", c);
        else
            dbuf_printf(out, "\\u%04x\\u%04x", 0xd800 + ((c - 0x10000) >> 10), 0xdc00 + (c & 0x3ff));
    }
    dbuf_putc(out, '"');
}

/// The value of an own data property `atom` if it is a string, read without running anything.
static const JSString *profiler_own_string(const JSObject *object, JSAtom atom)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, (JSObject *)object, atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(property->u.value) != JS_TAG_STRING)
        return NULL;
    return JS_VALUE_GET_STRING(property->u.value);
}

static bool profiler_is_function(const JSRuntime *rt, const JSObject *object)
{
    return js_class_of(object) != JS_CLASS_PROXY && (js_class_has_bytecode(js_class_of(object)) || rt->class_array[js_class_of(object)].call);
}

enum {
    PROFILER_V8_HIDDEN,
    PROFILER_V8_ARRAY,
    PROFILER_V8_STRING,
    PROFILER_V8_OBJECT,
    PROFILER_V8_CODE,
    PROFILER_V8_CLOSURE,
    PROFILER_V8_REGEXP,
    PROFILER_V8_NUMBER,
    PROFILER_V8_NATIVE,
    PROFILER_V8_SYNTHETIC,
    PROFILER_V8_CONCATENATED_STRING,
    PROFILER_V8_SLICED_STRING,
    PROFILER_V8_SYMBOL,
    PROFILER_V8_BIGINT,
    PROFILER_V8_OBJECT_SHAPE,
};

enum {
    PROFILER_EDGE_CONTEXT,
    PROFILER_EDGE_ELEMENT,
    PROFILER_EDGE_PROPERTY,
    PROFILER_EDGE_INTERNAL,
    PROFILER_EDGE_HIDDEN,
    PROFILER_EDGE_SHORTCUT,
    PROFILER_EDGE_WEAK,
};

enum {
    PROFILER_NODE_ROOT,
    PROFILER_NODE_GC_ROOTS,
    PROFILER_NODE_CELL,
    PROFILER_NODE_LEAF,
};

typedef struct ProfilerNode {
    const void *pointer;
    uint64_t size;
    uint32_t id;
    uint32_t name;
    uint32_t class_name;
    uint32_t edge_count;
    JSAtom variable;
    uint8_t kind;
    uint8_t type;
    int tag;
} ProfilerNode;

typedef struct ProfilerEdge {
    uint32_t to;
    uint32_t name_or_index;
    uint8_t type;
} ProfilerEdge;

typedef struct ProfilerGraph {
    JSRuntime *rt;
    ProfilerNode *nodes;
    size_t count;
    size_t capacity;
    ProfilerEdge *edges;
    size_t edge_count;
    size_t edge_capacity;
    uint32_t *covered;
    uint32_t *inner_references;
    size_t covered_capacity;
    size_t cells_end;
    ProfilerMap map;
    ProfilerStrings strings;
    uint32_t from;
} ProfilerGraph;

typedef struct ProfilerSample {
    uint64_t time_ns;
    uint64_t delta_ns;
    size_t first;
    uint32_t depth;
} ProfilerSample;

/// Innermost frame first. `line` and `column` count from 1 in the code that runs, and are 0 for native code. quickjs-ng
/// keeps the place in a frame when it calls and at a poll after a jump: until then they are those of the function, and
/// `is_placed` is false.
typedef struct ProfilerFrame {
    uint32_t function;
    int32_t line;
    int32_t column;
    bool is_placed;
} ProfilerFrame;

typedef struct ProfilerFunction {
    /// Holds the bytecode, so that its address stays its own while the log has samples of it.
    JSValue code;
    uint32_t name;
    uint32_t file;
    int32_t line;
    int32_t column;
    bool is_native;
    bool is_async;
} ProfilerFunction;

typedef struct ProfilerLog {
    bool is_active;
    /// Stays when sampling ends. 0 if it never started.
    uint64_t interval_ns;
    uint64_t start_ns;
    uint64_t start_epoch_us;
    uint64_t last_ns;
    uint64_t last_cpu_ns;
    ProfilerSample *samples;
    size_t count;
    size_t capacity;
    ProfilerFrame *frames;
    size_t frame_count;
    size_t frame_capacity;
} ProfilerLog;

typedef struct ProfilerCollection {
    uint64_t cost_us;
    size_t used_before, used_after;
    size_t capacity, external;
} ProfilerCollection;

typedef struct ProfilerSession {
    uint32_t id;
    ProfilerCollection *items;
    size_t count;
    size_t capacity;
} ProfilerSession;

typedef struct ProfilerState {
    ProfilerGraph *graph;
    ProfilerMap ids;
    uint32_t last_id;

    ProfilerLog logs[PROFILER_LOGS];
    ProfilerFunction *functions;
    size_t function_count;
    size_t function_capacity;
    ProfilerMap function_map;
    ProfilerStrings names;
    JSAtom display_name;
    /// The `displayName`s seen last, with their numbers in `names`. Each string is held: its text and its address stay.
    struct {
        JSString *string;
        uint32_t name;
    } known_names[PROFILER_KNOWN_NAMES];

    ProfilerSession *sessions;
    size_t session_count;
    size_t session_capacity;
    uint32_t last_session;
    uint64_t collection_start_ns;
    ProfilerCollection collection;
} ProfilerState;

static void profiler_state_release(JSRuntime *rt, void *opaque);
static void profiler_state_destroy(JSRuntime *rt, void *opaque);

static const LkStateOps profiler_state_ops = {
    .size = sizeof(ProfilerState),
    .release = profiler_state_release,
    .destroy = profiler_state_destroy,
};

static ProfilerState *profiler_state(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_PROFILER, &profiler_state_ops);
}

static uint32_t profiler_add_node(ProfilerGraph *graph, ProfilerNode node)
{
    graph->nodes = profiler_grow(graph->nodes, &graph->capacity, graph->count + 1, sizeof(*graph->nodes));
    graph->nodes[graph->count] = node;
    if (graph->count + 1 > graph->covered_capacity) {
        size_t old = graph->covered_capacity;
        graph->covered_capacity = old ? old * 2 : 1024;
        graph->covered = realloc(graph->covered, graph->covered_capacity * sizeof(*graph->covered));
        graph->inner_references = realloc(graph->inner_references, graph->covered_capacity * sizeof(*graph->inner_references));
        if (!graph->covered || !graph->inner_references)
            abort();
    }
    graph->covered[graph->count] = 0;
    graph->inner_references[graph->count] = 0;
    return graph->count++;
}

static uint32_t profiler_node_of_cell(const ProfilerGraph *graph, const void *cell)
{
    uint32_t *found = profiler_map_find(&graph->map, (uintptr_t)cell);
    return found ? *found : 0;
}

static void profiler_add_edge(ProfilerGraph *graph, uint8_t type, uint32_t name_or_index, uint32_t to)
{
    if (!to)
        return;
    graph->edges = profiler_grow(graph->edges, &graph->edge_capacity, graph->edge_count + 1, sizeof(*graph->edges));
    graph->edges[graph->edge_count++] = (ProfilerEdge){ to, name_or_index, type };
    graph->nodes[graph->from].edge_count++;
    graph->covered[to] = graph->from + 1;
}

/// The node of a value. Strings, big integers and symbols that are no key of a weak map are no cells of the collector: they get a node when the
/// first cell that holds them is walked.
static uint32_t profiler_node_of_value(ProfilerGraph *graph, JSValueConst value)
{
    int tag = JS_VALUE_GET_NORM_TAG(value);
    if (tag == JS_TAG_OBJECT || tag == JS_TAG_FUNCTION_BYTECODE)
        return profiler_node_of_cell(graph, JS_VALUE_GET_PTR(value));
    if (tag != JS_TAG_STRING && tag != JS_TAG_STRING_ROPE && tag != JS_TAG_SYMBOL && tag != JS_TAG_BIG_INT)
        return 0;
    if (tag == JS_TAG_SYMBOL && js_key_symbol_of(JS_VALUE_GET_PTR(value)))
        return profiler_node_of_cell(graph, &js_key_symbol_of(JS_VALUE_GET_PTR(value))->header);
    const void *pointer = JS_VALUE_GET_PTR(value);
    bool is_new;
    uint32_t *found = profiler_map_add(&graph->map, (uintptr_t)pointer, &is_new);
    if (!is_new)
        return *found;
    ProfilerNode node = { .pointer = pointer, .kind = PROFILER_NODE_LEAF, .tag = tag };
    DynBuf text;
    dbuf_init(&text);
    if (tag == JS_TAG_STRING) {
        const JSString *string = pointer;
        node.type = string->kind == JS_STRING_KIND_SLICE ? PROFILER_V8_SLICED_STRING : PROFILER_V8_STRING;
        node.size = lk_string_memory(string);
        profiler_put_string(&text, string, PROFILER_LONGEST_NAME);
        node.class_name = profiler_intern(&graph->strings, "string");
    } else if (tag == JS_TAG_STRING_ROPE) {
        node.type = PROFILER_V8_CONCATENATED_STRING;
        node.size = sizeof(JSStringRope);
        dbuf_putstr(&text, "(concatenated string)");
        node.class_name = profiler_intern(&graph->strings, "string");
    } else if (tag == JS_TAG_SYMBOL) {
        const JSString *string = pointer;
        node.type = PROFILER_V8_SYMBOL;
        node.size = lk_string_memory(string);
        dbuf_putstr(&text, "Symbol(");
        profiler_put_string(&text, string, PROFILER_LONGEST_NAME);
        dbuf_putstr(&text, ")");
        node.class_name = profiler_intern(&graph->strings, "symbol");
    } else {
        node.type = PROFILER_V8_BIGINT;
        node.size = sizeof(JSBigInt) + ((const JSBigInt *)pointer)->len * sizeof(js_limb_t);
        dbuf_putstr(&text, "bigint");
        node.class_name = profiler_intern(&graph->strings, "BigInt");
    }
    node.name = profiler_intern(&graph->strings, profiler_text(&text));
    dbuf_free(&text);
    uint32_t index = profiler_add_node(graph, node);
    *found = index;
    return index;
}

static void profiler_value_edge(ProfilerGraph *graph, uint8_t type, uint32_t name_or_index, JSValueConst value)
{
    profiler_add_edge(graph, type, name_or_index, profiler_node_of_value(graph, value));
}

static void profiler_cell_edge(ProfilerGraph *graph, uint8_t type, const char *name, const void *cell)
{
    if (cell)
        profiler_add_edge(graph, type, profiler_intern(&graph->strings, name), profiler_node_of_cell(graph, cell));
}

static void profiler_named_value_edge(ProfilerGraph *graph, const char *name, JSValueConst value)
{
    profiler_value_edge(graph, PROFILER_EDGE_INTERNAL, profiler_intern(&graph->strings, name), value);
}

static void profiler_on_child_count(JSRuntime *rt, JSGCObjectHeader *cell)
{
    ProfilerGraph *graph = profiler_state(rt)->graph;
    uint32_t to = profiler_node_of_cell(graph, cell);
    if (to)
        graph->inner_references[to]++;
}

static void profiler_on_child_edge(JSRuntime *rt, JSGCObjectHeader *cell)
{
    ProfilerGraph *graph = profiler_state(rt)->graph;
    uint32_t to = profiler_node_of_cell(graph, cell);
    if (to && graph->covered[to] != graph->from + 1)
        profiler_add_edge(graph, PROFILER_EDGE_INTERNAL, profiler_intern(&graph->strings, "internal"), to);
}

/// The name of the constructor that the prototypes of an object name, or 0.
static uint32_t profiler_constructor_name(ProfilerGraph *graph, const JSObject *object)
{
    const JSObject *prototype = object->shape->proto;
    for (int depth = 0; prototype && depth < 32; depth++, prototype = prototype->shape->proto) {
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, (JSObject *)prototype, JS_ATOM_constructor);
        if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(property->u.value) != JS_TAG_OBJECT)
            continue;
        const JSString *name = profiler_own_string(JS_VALUE_GET_OBJ(property->u.value), JS_ATOM_name);
        if (!name || !js_text_length(name))
            continue;
        DynBuf text;
        dbuf_init(&text);
        profiler_put_string(&text, name, PROFILER_LONGEST_NAME);
        uint32_t id = profiler_intern(&graph->strings, profiler_text(&text));
        dbuf_free(&text);
        return id;
    }
    return 0;
}

static void profiler_describe_object(ProfilerGraph *graph, ProfilerNode *node, const JSObject *object)
{
    JSRuntime *rt = graph->rt;
    node->class_name = profiler_intern_atom(rt, &graph->strings, "", rt->class_array[js_class_of(object)].class_name, "");
    node->type = PROFILER_V8_OBJECT;
    node->size = lk_object_memory(object);
    if (js_class_of(object) == JS_CLASS_REGEXP) {
        DynBuf text;
        dbuf_init(&text);
        dbuf_putc(&text, '/');
        if (js_fields(object, regexp).pattern)
            profiler_put_string(&text, js_fields(object, regexp).pattern, PROFILER_LONGEST_NAME);
        dbuf_putc(&text, '/');
        if (js_fields(object, regexp).bytecode) {
            int flags = lre_get_flags(strv(js_fields(object, regexp).bytecode));
            static const char letters[] = "gimsuyd";
            for (int i = 0; i < 7; i++)
                if (flags & (1 << i))
                    dbuf_putc(&text, letters[i]);
            if (flags & LRE_FLAG_UNICODE_SETS)
                dbuf_putc(&text, 'v');
        }
        node->type = PROFILER_V8_REGEXP;
        node->name = profiler_intern(&graph->strings, profiler_text(&text));
        dbuf_free(&text);
        return;
    }
    if (profiler_is_function(rt, object)) {
        const JSString *name = profiler_own_string(object, JS_ATOM_name);
        DynBuf text;
        dbuf_init(&text);
        if (name)
            profiler_put_string(&text, name, PROFILER_LONGEST_NAME);
        node->type = PROFILER_V8_CLOSURE;
        node->name = profiler_intern(&graph->strings, profiler_text(&text));
        dbuf_free(&text);
        return;
    }
    uint32_t constructor = profiler_constructor_name(graph, object);
    node->name = constructor ? constructor : node->class_name;
}

/// What the runtime has for it alone: the text and the positions of a function of an image stand once in the process.
static uint64_t profiler_bytecode_size(const JSFunctionBytecode *code)
{
    if (js_is_unread(code))
        return sizeof(*code);
    if (code->parts)
        return sizeof(*code) + code->byte_code_len + code->cpool_count * sizeof(JSValue) + js_parts_size(code->parts);
    return sizeof(*code) + code->byte_code_len + code->cpool_count * sizeof(JSValue) + (code->arg_count + code->var_count) * sizeof(JSVarDef)
        + code->closure_var_count * sizeof(JSClosureVar) + (code->in_image ? 0 : code->source_len + js_pc2line_len(code));
}

static void profiler_describe_cell(ProfilerGraph *graph, ProfilerNode *node, JSGCObjectHeader *cell)
{
    JSRuntime *rt = graph->rt;
    node->pointer = cell;
    node->kind = PROFILER_NODE_CELL;
    node->tag = JS_GC_TYPE(cell);
    const char *class_name = "Context";
    switch (JS_GC_TYPE(cell)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        profiler_describe_object(graph, node, (const JSObject *)cell);
        return;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {
        const JSFunctionBytecode *code = (const JSFunctionBytecode *)cell;
        node->type = PROFILER_V8_CODE;
        node->size = profiler_bytecode_size(code);
        node->name = profiler_intern_atom(rt, &graph->strings, "", code->func_name, "");
        class_name = "FunctionBytecode";
        break;
    }
    case JS_GC_OBJ_TYPE_SHAPE: {
        const JSShape *shape = (const JSShape *)cell;
        node->type = PROFILER_V8_OBJECT_SHAPE;
        node->size = get_shape_size(shape->prop_hash_mask + 1, shape->prop_size);
        node->name = profiler_intern(&graph->strings, "system / Map");
        class_name = "Shape";
        break;
    }
    case JS_GC_OBJ_TYPE_VAR_REF:
        node->type = PROFILER_V8_HIDDEN;
        node->size = sizeof(JSVarRef);
        node->name = profiler_intern(&graph->strings, "system / Context");
        class_name = "VarRef";
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        node->type = PROFILER_V8_HIDDEN;
        node->size = sizeof(JSAsyncFunctionData);
        node->name = profiler_intern(&graph->strings, "system / AsyncFunctionState");
        class_name = "AsyncFunctionState";
        break;
    case JS_GC_OBJ_TYPE_KEY_SYMBOL: {
        const JSString *symbol = ((const JSKeySymbol *)cell)->symbol;
        node->type = PROFILER_V8_SYMBOL;
        node->size = sizeof(JSKeySymbol) + lk_string_memory(symbol);
        node->name = profiler_intern_atom(rt, &graph->strings, "Symbol(", symbol->hash_next, ")");
        class_name = "symbol";
        break;
    }
    default:
        node->type = PROFILER_V8_NATIVE;
        node->size = sizeof(JSContext);
        node->name = profiler_intern(&graph->strings, "system / NativeContext");
        break;
    }
    node->class_name = profiler_intern(&graph->strings, class_name);
}

/// Notes on each variable that functions close over the name under which they know it.
static void profiler_name_variables(ProfilerGraph *graph, const JSObject *object)
{
    JSShape *shape = object->shape;
    for (int i = 0; i < shape->prop_count; i++) {
        const JSShapeProperty *entry = &get_shape_prop(shape)[i];
        if (entry->atom == JS_ATOM_NULL || (entry->flags & JS_PROP_TMASK) != JS_PROP_VARREF)
            continue;
        uint32_t index = profiler_node_of_cell(graph, object->prop[i].u.var_ref);
        if (index)
            graph->nodes[index].variable = entry->atom;
    }
    if (!js_class_has_bytecode(js_class_of(object)) || !object->u.func.var_refs)
        return;
    const JSFunctionBytecode *code = object->u.func.function_bytecode;
    for (int i = 0; i < code->closure_var_count; i++) {
        uint32_t index = profiler_node_of_cell(graph, object->u.func.var_refs[i]);
        if (index && code->closure_var)
            graph->nodes[index].variable = code->closure_var[i].var_name;
    }
}

/// A field that native code keeps: a property edge under its name, in place of the unnamed `internal` edge.
static void profiler_on_field(void *opaque, const char *name, JSValueConst value)
{
    ProfilerGraph *graph = opaque;
    if (profiler_node_of_value(graph, value))
        profiler_value_edge(graph, PROFILER_EDGE_PROPERTY, profiler_intern(&graph->strings, name), value);
}

/// From a `Module` to a child, as if the object held it itself and not through the array of `children`.
static void profiler_on_module_child(void *opaque, JSValueConst value)
{
    ProfilerGraph *graph = opaque;
    if (profiler_node_of_value(graph, value))
        profiler_value_edge(graph, PROFILER_EDGE_INTERNAL, profiler_intern(&graph->strings, "child"), value);
}

static void profiler_property_edges(ProfilerGraph *graph, const JSObject *object)
{
    JSRuntime *rt = graph->rt;
    JSShape *shape = object->shape;
    profiler_cell_edge(graph, PROFILER_EDGE_INTERNAL, "map", shape);
    if (shape->proto)
        profiler_cell_edge(graph, PROFILER_EDGE_PROPERTY, "__proto__", shape->proto);
    for (int i = 0; i < shape->prop_count; i++) {
        const JSShapeProperty *entry = &get_shape_prop(shape)[i];
        const JSProperty *property = &object->prop[i];
        JSAtom atom = entry->atom;
        if (atom == JS_ATOM_NULL)
            continue;
        bool is_index = __JS_AtomIsTaggedInt(atom);
        bool is_symbol = !is_index && rt->atom_array[atom]->atom_type == JS_ATOM_TYPE_SYMBOL && rt->atom_array[atom]->hash == JS_ATOM_HASH_SYMBOL;
        const char *prefix = is_symbol ? "Symbol(" : "", *suffix = is_symbol ? ")" : "";
        switch (entry->flags & JS_PROP_TMASK) {
        case JS_PROP_NORMAL:
            if (profiler_node_of_value(graph, property->u.value))
                profiler_value_edge(graph, is_index ? PROFILER_EDGE_ELEMENT : PROFILER_EDGE_PROPERTY,
                    is_index ? __JS_AtomToUInt32(atom) : profiler_intern_atom(rt, &graph->strings, prefix, atom, suffix), property->u.value);
            break;
        case JS_PROP_GETSET:
            if (property->u.getset.getter)
                profiler_add_edge(graph, PROFILER_EDGE_PROPERTY, profiler_intern_atom(rt, &graph->strings, "get ", atom, ""),
                    profiler_node_of_cell(graph, property->u.getset.getter));
            if (property->u.getset.setter)
                profiler_add_edge(graph, PROFILER_EDGE_PROPERTY, profiler_intern_atom(rt, &graph->strings, "set ", atom, ""),
                    profiler_node_of_cell(graph, property->u.getset.setter));
            break;
        case JS_PROP_VARREF:
            if (property->u.var_ref->is_detached || property->u.var_ref->is_coro)
                profiler_add_edge(graph, PROFILER_EDGE_PROPERTY, profiler_intern_atom(rt, &graph->strings, prefix, atom, suffix),
                    profiler_node_of_cell(graph, property->u.var_ref));
            break;
        }
    }
}

static void profiler_object_edges(ProfilerGraph *graph, const JSObject *object)
{
    JSRuntime *rt = graph->rt;
    profiler_property_edges(graph, object);
    lk_bindgen_each_field(JS_MKPTR(JS_TAG_OBJECT, (JSObject *)object), profiler_on_field, graph);
    lk_module_each_field(rt, JS_MKPTR(JS_TAG_OBJECT, (JSObject *)object), profiler_on_field, graph);
    lk_module_each_child(rt, JS_MKPTR(JS_TAG_OBJECT, (JSObject *)object), profiler_on_module_child, graph);
    if (js_has_fast_elements(object) && (js_class_of(object) == JS_CLASS_ARRAY || js_class_of(object) == JS_CLASS_ARGUMENTS)) {
        for (uint32_t i = 0; i < js_elements_length(object); i++)
            profiler_value_edge(graph, PROFILER_EDGE_ELEMENT, i, js_elements_as_values(object)[i]);
    } else if (js_has_fast_elements(object) && js_class_of(object) == JS_CLASS_MAPPED_ARGUMENTS) {
        for (uint32_t i = 0; i < js_elements_length(object); i++)
            profiler_add_edge(graph, PROFILER_EDGE_ELEMENT, i, profiler_node_of_cell(graph, object->u.array.u.var_refs[i]));
    } else if (js_class_has_bytecode(js_class_of(object))) {
        const JSFunctionBytecode *code = object->u.func.function_bytecode;
        profiler_cell_edge(graph, PROFILER_EDGE_INTERNAL, "shared", code);
        for (int i = 0; object->u.func.var_refs && i < code->closure_var_count; i++)
            profiler_add_edge(graph, PROFILER_EDGE_CONTEXT, profiler_intern_atom(rt, &graph->strings, "", code->closure_var ? code->closure_var[i].var_name : JS_ATOM_empty_string, ""),
                profiler_node_of_cell(graph, object->u.func.var_refs[i]));
        profiler_cell_edge(graph, PROFILER_EDGE_INTERNAL, "home_object", object->u.func.home_object);
    } else if (js_class_of(object) == JS_CLASS_BOUND_FUNCTION) {
        const JSBoundFunction *bound = js_fields(object, bound_function);
        profiler_named_value_edge(graph, "bound_function", WriteBarrier_get(&bound->func_obj));
        profiler_named_value_edge(graph, "bound_this", WriteBarrier_get(&bound->this_val));
        for (int i = 0; i < bound->argc; i++)
            profiler_named_value_edge(graph, "bound_argument", WriteBarrier_get(&bound->argv[i]));
    } else if (js_class_of(object) == JS_CLASS_MAP || js_class_of(object) == JS_CLASS_SET) {
        const JSMapState *map = js_fields(object, map_state);
        struct list_head *el;
        list_for_each(el, &map->records) {
            const JSMapRecord *record = list_entry(el, JSMapRecord, link);
            if (record->empty)
                continue;
            if (js_class_of(object) == JS_CLASS_MAP)
                profiler_named_value_edge(graph, "key", record->key);
            profiler_named_value_edge(graph, "value", js_class_of(object) == JS_CLASS_MAP ? record->value : record->key);
        }
    } else if (js_class_of(object) == JS_CLASS_PROMISE) {
        profiler_named_value_edge(graph, "result", WriteBarrier_get(&js_fields(object, promise).promise_result));
    } else if (js_class_of(object) == JS_CLASS_PROXY && object->u.proxy_data) {
        profiler_named_value_edge(graph, "target", WriteBarrier_get(&object->u.proxy_data->target));
        profiler_named_value_edge(graph, "handler", WriteBarrier_get(&object->u.proxy_data->handler));
    } else if (js_class_of(object) >= JS_CLASS_UINT8C_ARRAY && js_class_of(object) <= JS_CLASS_DATAVIEW && js_fields(object, typed_array)) {
        profiler_cell_edge(graph, PROFILER_EDGE_INTERNAL, "buffer", js_fields(object, typed_array)->buffer);
    }
}

static void profiler_cell_edges(ProfilerGraph *graph, JSGCObjectHeader *cell)
{
    JSRuntime *rt = graph->rt;
    switch (JS_GC_TYPE(cell)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        profiler_object_edges(graph, (const JSObject *)cell);
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {
        const JSFunctionBytecode *code = (const JSFunctionBytecode *)cell;
        for (int i = 0; !code->parts && i < code->cpool_count; i++)
            profiler_named_value_edge(graph, "constant", code->cpool[i]);
        break;
    }
    case JS_GC_OBJ_TYPE_VAR_REF: {
        const JSVarRef *variable = (const JSVarRef *)cell;
        if (variable->is_detached) {
            JSAtom name = graph->nodes[graph->from].variable;
            uint32_t label = name == JS_ATOM_NULL ? profiler_intern(&graph->strings, "value") : profiler_intern_atom(rt, &graph->strings, "", name, "");
            profiler_value_edge(graph, PROFILER_EDGE_CONTEXT, label, variable->value);
        }
        break;
    }
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        profiler_named_value_edge(graph, "global_object", ((JSContext *)cell)->global_obj);
        break;
    default:
        break;
    }
    mark_children(rt, cell, profiler_on_child_edge);
}

static void profiler_graph_free(ProfilerGraph *graph)
{
    free(graph->nodes);
    free(graph->edges);
    free(graph->covered);
    free(graph->inner_references);
    profiler_map_free(&graph->map);
    profiler_strings_free(&graph->strings);
}

/// The next cell at this address gets a number of its own.
static void profiler_on_free(JSRuntime *rt, void *pointer)
{
    uint32_t *id = profiler_map_find(&profiler_state(rt)->ids, (uintptr_t)pointer);
    if (id)
        *id = 0;
}

/// Numbers that stay the same from one snapshot to the next for as long as a cell lives, so that the tools can compare
/// two of them.
static void profiler_number_nodes(ProfilerState *state, ProfilerGraph *graph)
{
    ProfilerMap ids = { 0 };
    for (size_t i = 2; i < graph->count; i++) {
        ProfilerNode *node = &graph->nodes[i];
        uint64_t key = (uintptr_t)node->pointer;
        uint32_t *old = profiler_map_find(&state->ids, key);
        if (!old || !*old)
            state->last_id += 2;
        node->id = old && *old ? *old : state->last_id;
        bool is_new;
        *profiler_map_add(&ids, key, &is_new) = node->id;
    }
    profiler_map_free(&state->ids);
    state->ids = ids;
    JS_SetFreeHook(graph->rt, profiler_on_free);
}

/// Bun's `process` has a class of that name, here its prototypes name `EventEmitter`.
static void profiler_name_process(void *opaque, JSValueConst process)
{
    ProfilerGraph *graph = opaque;
    uint32_t index = profiler_node_of_value(graph, process);
    if (index)
        graph->nodes[index].name = graph->nodes[index].class_name = profiler_intern(&graph->strings, "Process");
}

/// The heap as the collector sees it. Node 0 is the root of the snapshot, node 1 holds what has more references than the
/// cells of the heap have: handles, fields of native code and running functions.
static void profiler_graph_build(JSRuntime *rt, ProfilerGraph *graph)
{
    ProfilerState *state = profiler_state(rt);
    *graph = (ProfilerGraph){ .rt = rt };
    state->graph = graph;
    profiler_intern(&graph->strings, "");
    profiler_add_node(graph, (ProfilerNode){ .kind = PROFILER_NODE_ROOT, .type = PROFILER_V8_SYNTHETIC, .id = 1,
                                 .class_name = profiler_intern(&graph->strings, "<root>") });
    profiler_add_node(graph, (ProfilerNode){ .kind = PROFILER_NODE_GC_ROOTS, .type = PROFILER_V8_SYNTHETIC, .id = 3,
                                 .name = profiler_intern(&graph->strings, "(GC roots)"), .class_name = profiler_intern(&graph->strings, "(GC roots)") });
    if (state->last_id < 3)
        state->last_id = 3;
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *cell = list_entry(el, JSGCObjectHeader, link);
        bool is_new;
        uint32_t *index = profiler_map_add(&graph->map, (uintptr_t)cell, &is_new);
        *index = profiler_add_node(graph, (ProfilerNode){ .pointer = cell });
    }
    graph->cells_end = graph->count;
    rt->collections++;
    for (size_t i = 2; i < graph->cells_end; i++) {
        JSGCObjectHeader *cell = (JSGCObjectHeader *)graph->nodes[i].pointer;
        profiler_describe_cell(graph, &graph->nodes[i], cell);
        if (JS_GC_TYPE(cell) == JS_GC_OBJ_TYPE_JS_OBJECT)
            profiler_name_variables(graph, (const JSObject *)cell);
        mark_children(rt, cell, profiler_on_child_count);
    }
    struct list_head *contexts;
    list_for_each(contexts, &rt->context_list) {
        JSContext *context = list_entry(contexts, JSContext, link);
        uint32_t global = profiler_node_of_value(graph, context->global_obj);
        if (global)
            graph->nodes[global].name = profiler_intern(&graph->strings, "GlobalObject");
    }
    lk_process_each(rt, profiler_name_process, graph);

    graph->from = 0;
    profiler_add_edge(graph, PROFILER_EDGE_ELEMENT, 1, 1);
    list_for_each(contexts, &rt->context_list) {
        JSContext *context = list_entry(contexts, JSContext, link);
        profiler_add_edge(graph, PROFILER_EDGE_SHORTCUT, profiler_intern(&graph->strings, "global"), profiler_node_of_value(graph, context->global_obj));
    }
    graph->from = 1;
    uint32_t number = 0;
    for (size_t i = 2; i < graph->cells_end; i++)
        if (JS_REF_COUNT(graph->nodes[i].pointer) > (int)graph->inner_references[i])
            profiler_add_edge(graph, PROFILER_EDGE_ELEMENT, number++, i);
    for (graph->from = 2; graph->from < graph->count; graph->from++) {
        ProfilerNode node = graph->nodes[graph->from];
        if (node.kind == PROFILER_NODE_CELL)
            profiler_cell_edges(graph, (JSGCObjectHeader *)node.pointer);
        else if (node.tag == JS_TAG_STRING_ROPE) {
            const JSStringRope *rope = node.pointer;
            profiler_named_value_edge(graph, "first", rope->left);
            profiler_named_value_edge(graph, "second", rope->right);
        } else if (node.type == PROFILER_V8_SLICED_STRING) {
            const JSStringSlice *slice = (const JSStringSlice *)((const JSString *)node.pointer + 1);
            profiler_named_value_edge(graph, "parent", JS_MKPTR(JS_TAG_STRING, slice->parent));
        }
    }
    profiler_number_nodes(state, graph);
    state->graph = NULL;
}

static void profiler_graph_take(JSRuntime *rt, ProfilerGraph *graph)
{
    JSC__VM__runGC(rt, true);
    profiler_graph_build(rt, graph);
}

static void profiler_write_v8(const ProfilerGraph *graph, DynBuf *out)
{
    dbuf_putstr(out, "{\"snapshot\":{\"meta\":{"
        "\"node_fields\":[\"type\",\"name\",\"id\",\"self_size\",\"edge_count\",\"trace_node_id\",\"detachedness\"],"
        "\"node_types\":[[\"hidden\",\"array\",\"string\",\"object\",\"code\",\"closure\",\"regexp\",\"number\",\"native\",\"synthetic\","
        "\"concatenated string\",\"sliced string\",\"symbol\",\"bigint\",\"object shape\"],\"string\",\"number\",\"number\",\"number\",\"number\",\"number\"],"
        "\"edge_fields\":[\"type\",\"name_or_index\",\"to_node\"],"
        "\"edge_types\":[[\"context\",\"element\",\"property\",\"internal\",\"hidden\",\"shortcut\",\"weak\"],\"string_or_number\",\"node\"],"
        "\"trace_function_info_fields\":[\"function_id\",\"name\",\"script_name\",\"script_id\",\"line\",\"column\"],"
        "\"trace_node_fields\":[\"id\",\"function_info_index\",\"count\",\"size\",\"children\"],"
        "\"sample_fields\":[\"timestamp_us\",\"last_assigned_id\"],"
        "\"location_fields\":[\"object_index\",\"script_id\",\"line\",\"column\"]},");
    dbuf_printf(out, "\"node_count\":%zu,\"edge_count\":%zu,\"trace_function_count\":0},\n\"nodes\":[", graph->count, graph->edge_count);
    for (size_t i = 0; i < graph->count; i++) {
        const ProfilerNode *node = &graph->nodes[i];
        dbuf_printf(out, "%s%u,%" PRIu32 ",%" PRIu32 ",%" PRIu64 ",%" PRIu32 ",0,0", i ? ",\n" : "", node->type, node->name, node->id, node->size, node->edge_count);
    }
    dbuf_putstr(out, "],\n\"edges\":[");
    for (size_t i = 0; i < graph->edge_count; i++) {
        const ProfilerEdge *edge = &graph->edges[i];
        dbuf_printf(out, "%s%u,%" PRIu32 ",%" PRIu64, i ? ",\n" : "", edge->type, edge->name_or_index, (uint64_t)edge->to * 7);
    }
    dbuf_putstr(out, "],\n\"trace_function_infos\":[],\n\"trace_tree\":[],\n\"samples\":[],\n\"locations\":[],\n\"strings\":[");
    for (size_t i = 0; i < graph->strings.count; i++) {
        if (i)
            dbuf_putstr(out, ",\n");
        profiler_put_json_text(out, graph->strings.items[i]);
    }
    dbuf_putstr(out, "]}");
}

typedef struct ProfilerOrder {
    uint32_t id;
    uint32_t index;
} ProfilerOrder;

static int profiler_compare_ids(const void *a, const void *b)
{
    uint32_t first = ((const ProfilerOrder *)a)->id, second = ((const ProfilerOrder *)b)->id;
    return (first > second) - (first < second);
}

/// The `Inspector` snapshot of JavaScriptCore: `nodes` has <id, size, class, flags>, `edges` <from, to, type, data>. The
/// root has number 0 and holds the GC roots itself. The prototype is no property edge: tools put the names of those into
/// plain objects.
static void profiler_write_inspector(const ProfilerGraph *graph, DynBuf *out)
{
    ProfilerOrder *order = profiler_allocate(graph->count, sizeof(*order));
    size_t count = 0;
    for (size_t i = 0; i < graph->count; i++)
        if (i != 1)
            order[count++] = (ProfilerOrder){ i ? graph->nodes[i].id : 0, i };
    qsort(order, count, sizeof(*order), profiler_compare_ids);
    ProfilerStrings classes = { 0 }, names = { 0 };
    profiler_intern(&classes, "<root>");
    dbuf_putstr(out, "{\"version\":3,\"type\":\"Inspector\",\"nodes\":[");
    for (size_t i = 0; i < count; i++) {
        const ProfilerNode *node = &graph->nodes[order[i].index];
        bool is_internal = node->kind == PROFILER_NODE_CELL && node->tag != JS_GC_OBJ_TYPE_JS_OBJECT;
        bool is_subtype = node->kind == PROFILER_NODE_CELL && node->tag == JS_GC_OBJ_TYPE_JS_OBJECT && ((const JSObject *)node->pointer)->class_id != JS_CLASS_OBJECT;
        dbuf_printf(out, "%s%" PRIu32 ",%" PRIu64 ",%" PRIu32 ",%d", i ? "," : "", order[i].id, node->size,
            profiler_intern(&classes, graph->strings.items[node->class_name]), is_internal ? 1 : is_subtype ? 2 : 0);
    }
    dbuf_putstr(out, "],\"nodeClassNames\":[");
    for (size_t i = 0; i < classes.count; i++) {
        dbuf_putstr(out, i ? "," : "");
        profiler_put_json_text(out, classes.items[i]);
    }
    dbuf_putstr(out, "],\"edges\":[");
    size_t first = 0, *starts = profiler_allocate(graph->count, sizeof(*starts));
    for (size_t i = 0; i < graph->count; first += graph->nodes[i].edge_count, i++)
        starts[i] = first;
    bool has_edge = false;
    for (size_t i = 0; i < count; i++) {
        uint32_t index = order[i].index == 0 ? 1 : order[i].index;
        const ProfilerNode *node = &graph->nodes[index];
        for (size_t j = 0; j < node->edge_count; j++) {
            const ProfilerEdge *edge = &graph->edges[starts[index] + j];
            bool is_property = edge->type == PROFILER_EDGE_PROPERTY && strcmp(graph->strings.items[edge->name_or_index], "__proto__");
            int type = is_property ? 1 : edge->type == PROFILER_EDGE_ELEMENT ? 2 : edge->type == PROFILER_EDGE_CONTEXT ? 3 : 0;
            uint32_t data = type == 0 ? 0 : type == 2 ? edge->name_or_index : profiler_intern(&names, graph->strings.items[edge->name_or_index]);
            if (order[i].index == 0)
                type = 0, data = 0;
            dbuf_printf(out, "%s%" PRIu32 ",%" PRIu32 ",%d,%" PRIu32, has_edge ? "," : "", order[i].id, graph->nodes[edge->to].id, type, data);
            has_edge = true;
        }
    }
    dbuf_putstr(out, "],\"edgeTypes\":[\"Internal\",\"Property\",\"Index\",\"Variable\"],\"edgeNames\":[");
    for (size_t i = 0; i < names.count; i++) {
        dbuf_putstr(out, i ? "," : "");
        profiler_put_json_text(out, names.items[i]);
    }
    dbuf_putstr(out, "]}");
    free(starts);
    free(order);
    profiler_strings_free(&classes);
    profiler_strings_free(&names);
}

typedef struct ProfilerDominators {
    size_t *starts;
    uint32_t *post_order;
    uint32_t *order;
    uint32_t *dominator;
    uint64_t *retained;
    size_t *incoming_starts;
    uint32_t *incoming;
    uint32_t *incoming_edge;
} ProfilerDominators;

/// Cooper, Harvey and Kennedy: a node is retained by its closest dominator. Nodes that the root does not reach count as
/// held by the root.
static ProfilerDominators profiler_dominators(const ProfilerGraph *graph)
{
    size_t count = graph->count;
    ProfilerDominators tree = {
        .starts = profiler_allocate(count + 1, sizeof(size_t)),
        .post_order = profiler_allocate(count, sizeof(uint32_t)),
        .order = profiler_allocate(count, sizeof(uint32_t)),
        .dominator = profiler_allocate(count, sizeof(uint32_t)),
        .retained = profiler_allocate(count, sizeof(uint64_t)),
        .incoming_starts = profiler_allocate(count + 1, sizeof(size_t)),
        .incoming = profiler_allocate(graph->edge_count, sizeof(uint32_t)),
        .incoming_edge = profiler_allocate(graph->edge_count, sizeof(uint32_t)),
    };
    for (size_t i = 0; i < count; i++)
        tree.starts[i + 1] = tree.starts[i] + graph->nodes[i].edge_count;
    for (size_t i = 0; i < graph->edge_count; i++)
        tree.incoming_starts[graph->edges[i].to + 1]++;
    for (size_t i = 0; i < count; i++)
        tree.incoming_starts[i + 1] += tree.incoming_starts[i];
    size_t *filled = profiler_allocate(count, sizeof(*filled));
    for (size_t from = 0; from < count; from++)
        for (size_t e = tree.starts[from]; e < tree.starts[from + 1]; e++) {
            uint32_t to = graph->edges[e].to;
            size_t at = tree.incoming_starts[to] + filled[to]++;
            tree.incoming[at] = from;
            tree.incoming_edge[at] = e;
        }
    free(filled);

    uint32_t *stack = profiler_allocate(count, sizeof(*stack));
    size_t *next = profiler_allocate(count, sizeof(*next));
    bool *visited = profiler_allocate(count, sizeof(*visited));
    size_t done = 0, depth = 1;
    visited[0] = true;
    next[0] = tree.starts[0];
    while (depth) {
        uint32_t node = stack[depth - 1];
        if (next[node] < tree.starts[node + 1]) {
            uint32_t to = graph->edges[next[node]++].to;
            if (!visited[to]) {
                visited[to] = true;
                next[to] = tree.starts[to];
                stack[depth++] = to;
            }
            continue;
        }
        depth--;
        if (!node) {
            for (size_t i = 1; i < count; i++)
                if (!visited[i])
                    tree.post_order[i] = done, tree.order[done++] = i;
        }
        tree.post_order[node] = done;
        tree.order[done++] = node;
    }
    free(stack);
    free(next);

    uint32_t root = count - 1, *dominators = profiler_allocate(count, sizeof(*dominators));
    for (size_t i = 0; i < count; i++)
        dominators[i] = visited[tree.order[i]] ? UINT32_MAX : root;
    dominators[root] = root;
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t post = root; post-- > 0;) {
            uint32_t node = tree.order[post];
            if (!visited[node])
                continue;
            uint32_t found = UINT32_MAX;
            for (size_t i = tree.incoming_starts[node]; i < tree.incoming_starts[node + 1]; i++) {
                uint32_t other = tree.post_order[tree.incoming[i]];
                if (dominators[other] == UINT32_MAX)
                    continue;
                if (found == UINT32_MAX) {
                    found = other;
                    continue;
                }
                while (other != found) {
                    while (other < found)
                        other = dominators[other];
                    while (found < other)
                        found = dominators[found];
                }
            }
            if (found != UINT32_MAX && dominators[post] != found) {
                dominators[post] = found;
                changed = true;
            }
        }
    }
    for (size_t i = 0; i < count; i++)
        tree.retained[i] = graph->nodes[i].size;
    for (size_t post = 0; post < root; post++) {
        uint32_t node = tree.order[post];
        uint32_t above = dominators[post] == UINT32_MAX ? 0 : tree.order[dominators[post]];
        tree.dominator[node] = above;
        tree.retained[above] += tree.retained[node];
    }
    free(dominators);
    free(visited);
    return tree;
}

static void profiler_dominators_free(ProfilerDominators *tree)
{
    free(tree->starts);
    free(tree->post_order);
    free(tree->order);
    free(tree->dominator);
    free(tree->retained);
    free(tree->incoming_starts);
    free(tree->incoming);
    free(tree->incoming_edge);
}

static void profiler_put_bytes(DynBuf *out, uint64_t bytes)
{
    static const char *const units[] = { "KB", "MB", "GB" };
    if (bytes < 1024) {
        dbuf_printf(out, "%" PRIu64 " B", bytes);
        return;
    }
    int unit = bytes < 1024 * 1024 ? 0 : bytes < 1024ull * 1024 * 1024 ? 1 : 2;
    uint64_t size = 1024ull << (10 * unit);
    dbuf_printf(out, "%" PRIu64 ".%" PRIu64 " %s", bytes / size, bytes % size * 10 / size, units[unit]);
}

/// Text for a cell of a Markdown table, at most `most` bytes of it.
static void profiler_put_markdown(DynBuf *out, const char *text, size_t most)
{
    size_t i = 0;
    for (; text[i] && i < most; i++) {
        uint8_t c = text[i];
        if (c == '\n')
            dbuf_putstr(out, "\\n");
        else if (c == '\r')
            dbuf_putstr(out, "\\r");
        else if (c == '\t')
            dbuf_putstr(out, "\\t");
        else if (c == '\\' || c == '"' || c == '|' || c == '`')
            dbuf_printf(out, "\\%c", c);
        else if (c == 0xc0 && (uint8_t)text[i + 1] == 0x80)
            i++;
        else if (c >= 32 && c != 127)
            dbuf_putc(out, c);
    }
    for (; text[i] && (text[i] & 0xc0) == 0x80; i++)
        dbuf_putc(out, text[i]);
    if (text[i])
        dbuf_putstr(out, "...");
}

typedef struct ProfilerType {
    uint32_t name;
    uint32_t count;
    uint64_t self;
    uint64_t retained;
    uint64_t largest;
    uint32_t largest_id;
} ProfilerType;

typedef struct ProfilerRanked {
    uint64_t retained;
    uint32_t index;
} ProfilerRanked;

static int profiler_compare_ranked(const void *a, const void *b)
{
    const ProfilerRanked *first = a, *second = b;
    if (first->retained != second->retained)
        return first->retained < second->retained ? 1 : -1;
    return (first->index > second->index) - (first->index < second->index);
}

static int profiler_compare_types(const void *a, const void *b)
{
    const ProfilerType *first = a, *second = b;
    if (first->retained != second->retained)
        return first->retained < second->retained ? 1 : -1;
    return (first->name > second->name) - (first->name < second->name);
}

static void profiler_put_edge_name(DynBuf *out, const ProfilerGraph *graph, const ProfilerEdge *edge)
{
    if (edge->type == PROFILER_EDGE_ELEMENT)
        dbuf_printf(out, "[%" PRIu32 "]", edge->name_or_index);
    else
        profiler_put_markdown(out, graph->strings.items[edge->name_or_index], 100);
}

/// The path from the closest GC root to a node, found backwards from the node.
static void profiler_put_retainers(DynBuf *out, const ProfilerGraph *graph, const ProfilerDominators *tree, const bool *is_root, uint32_t node)
{
    uint32_t *queue = profiler_allocate(graph->count, sizeof(*queue)), *towards = profiler_allocate(graph->count, sizeof(*towards));
    bool *seen = profiler_allocate(graph->count, sizeof(*seen));
    size_t head = 0, tail = 0;
    queue[tail++] = node;
    seen[node] = true;
    uint32_t root = 0;
    while (head < tail && !root) {
        uint32_t current = queue[head++];
        if (is_root[current]) {
            root = current;
            break;
        }
        for (size_t i = tree->incoming_starts[current]; i < tree->incoming_starts[current + 1]; i++) {
            uint32_t retainer = tree->incoming[i];
            if (retainer < 2 || seen[retainer])
                continue;
            seen[retainer] = true;
            towards[retainer] = tree->incoming_edge[i];
            queue[tail++] = retainer;
        }
    }
    dbuf_putstr(out, "```\n");
    if (!root)
        dbuf_putstr(out, "(no path to GC root found)\n");
    for (uint32_t current = root, indent = 0; current; indent++) {
        for (uint32_t i = 0; i < indent && i < 32; i++)
            dbuf_putstr(out, "    ");
        profiler_put_markdown(out, graph->strings.items[graph->nodes[current].class_name], 100);
        dbuf_printf(out, "#%" PRIu32 "%s (", graph->nodes[current].id, is_root[current] ? " [ROOT]" : "");
        profiler_put_bytes(out, graph->nodes[current].size);
        dbuf_putc(out, ')');
        if (current == node) {
            dbuf_putc(out, '\n');
            break;
        }
        const ProfilerEdge *edge = &graph->edges[towards[current]];
        dbuf_putstr(out, " .");
        profiler_put_edge_name(out, graph, edge);
        dbuf_putstr(out, " -> \n");
        current = edge->to;
    }
    dbuf_putstr(out, "```\n\n");
    free(queue);
    free(towards);
    free(seen);
}

static void profiler_write_markdown(const ProfilerGraph *graph, DynBuf *out)
{
    static const char *const edge_types[] = { "Variable", "Index", "Property", "Internal", "Internal", "Internal", "Weak" };
    ProfilerDominators tree = profiler_dominators(graph);
    bool *is_root = profiler_allocate(graph->count, sizeof(*is_root));
    size_t root_count = 0;
    for (size_t e = tree.starts[1]; e < tree.starts[2]; e++, root_count++)
        is_root[graph->edges[e].to] = true;

    ProfilerType *types = profiler_allocate(graph->strings.count, sizeof(*types));
    ProfilerRanked *ranked = profiler_allocate(graph->count, sizeof(*ranked));
    uint64_t total = 0;
    size_t object_count = 0;
    for (size_t i = 2; i < graph->count; i++) {
        const ProfilerNode *node = &graph->nodes[i];
        ProfilerType *type = &types[node->class_name];
        type->name = node->class_name;
        type->count++;
        type->self += node->size;
        type->retained += tree.retained[i];
        if (tree.retained[i] > type->largest)
            type->largest = tree.retained[i], type->largest_id = node->id;
        total += node->size;
        ranked[object_count++] = (ProfilerRanked){ tree.retained[i], i };
    }
    size_t type_count = 0;
    for (size_t i = 0; i < graph->strings.count; i++)
        if (types[i].count)
            types[type_count++] = types[i];
    qsort(types, type_count, sizeof(*types), profiler_compare_types);
    qsort(ranked, object_count, sizeof(*ranked), profiler_compare_ranked);

    dbuf_putstr(out, "# Bun Heap Profile\n\nGenerated by `bun --heap-prof-md`. This profile contains complete heap data in markdown format.\n\n"
        "**Quick Search Commands:**\n```bash\ngrep '| `Function`' file.md            # Find all Function objects\n"
        "grep 'gcroot=1' file.md               # Find all GC roots\n"
        "grep '| 12345 |' file.md              # Find object #12345 or edges involving it\n```\n\n---\n\n");
    dbuf_putstr(out, "## Summary\n\n| Metric | Value |\n|--------|------:|\n| Total Heap Size | ");
    profiler_put_bytes(out, total);
    dbuf_printf(out, " (%" PRIu64 " bytes) |\n| Total Objects | %zu |\n| Total Edges | %zu |\n| Unique Types | %zu |\n| GC Roots | %zu |\n\n",
        total, object_count, graph->edge_count, type_count, root_count);

    dbuf_putstr(out, "## Top 50 Types by Retained Size\n\n| Rank | Type | Count | Self Size | Retained Size | Largest Instance |\n"
        "|-----:|------|------:|----------:|--------------:|-----------------:|\n");
    for (size_t i = 0; i < type_count && i < 50; i++) {
        dbuf_printf(out, "| %zu | `", i + 1);
        profiler_put_markdown(out, graph->strings.items[types[i].name], 100);
        dbuf_printf(out, "` | %" PRIu32 " | ", types[i].count);
        profiler_put_bytes(out, types[i].self);
        dbuf_putstr(out, " | ");
        profiler_put_bytes(out, types[i].retained);
        dbuf_putstr(out, " | ");
        profiler_put_bytes(out, types[i].largest);
        dbuf_putstr(out, " |\n");
    }

    dbuf_putstr(out, "\n## Top 50 Largest Objects\n\nObjects that retain the most memory (potential memory leak sources):\n\n"
        "| Rank | ID | Type | Self Size | Retained Size | Out-Edges | In-Edges |\n|-----:|---:|------|----------:|--------------:|----------:|---------:|\n");
    for (size_t i = 0; i < object_count && i < 50; i++) {
        uint32_t index = ranked[i].index;
        const ProfilerNode *node = &graph->nodes[index];
        dbuf_printf(out, "| %zu | %" PRIu32 " | `", i + 1, node->id);
        profiler_put_markdown(out, graph->strings.items[node->class_name], 100);
        dbuf_putstr(out, "` | ");
        profiler_put_bytes(out, node->size);
        dbuf_putstr(out, " | ");
        profiler_put_bytes(out, tree.retained[index]);
        dbuf_printf(out, " | %" PRIu32 " | %zu |\n", node->edge_count, tree.incoming_starts[index + 1] - tree.incoming_starts[index]);
    }

    dbuf_putstr(out, "\n## Retainer Chains\n\nHow the top 20 largest objects are kept alive (path from GC root to object):\n\n");
    for (size_t i = 0; i < object_count && i < 20; i++) {
        uint32_t index = ranked[i].index;
        dbuf_printf(out, "### %zu. Object #%" PRIu32 " - `", i + 1, graph->nodes[index].id);
        profiler_put_markdown(out, graph->strings.items[graph->nodes[index].class_name], 100);
        dbuf_putstr(out, "` (");
        profiler_put_bytes(out, tree.retained[index]);
        dbuf_putstr(out, " retained)\n\n");
        profiler_put_retainers(out, graph, &tree, is_root, index);
    }

    dbuf_putstr(out, "## GC Roots\n\nObjects directly held by the runtime (prevent garbage collection):\n\n"
        "| ID | Type | Size | Retained | Label |\n|---:|------|-----:|---------:|-------|\n");
    size_t shown = 0;
    for (size_t i = 2; i < graph->count && shown < 100; i++) {
        if (!is_root[i])
            continue;
        const ProfilerNode *node = &graph->nodes[i];
        dbuf_printf(out, "| %" PRIu32 " | `", node->id);
        profiler_put_markdown(out, graph->strings.items[node->class_name], 100);
        dbuf_putstr(out, "` | ");
        profiler_put_bytes(out, node->size);
        dbuf_putstr(out, " | ");
        profiler_put_bytes(out, tree.retained[i]);
        dbuf_putstr(out, " | ");
        profiler_put_markdown(out, graph->strings.items[node->name], 50);
        dbuf_putstr(out, " |\n");
        shown++;
    }
    if (root_count > 100)
        dbuf_printf(out, "\n*... and %zu more GC roots*\n", root_count - 100);

    dbuf_printf(out, "\n## All Objects\n\n<details>\n<summary>Click to expand %zu objects (searchable with grep)</summary>\n\n"
        "| ID | Type | Size | Retained | Flags | Label |\n|---:|------|-----:|---------:|-------|-------|\n", object_count);
    for (size_t i = 2; i < graph->count; i++) {
        const ProfilerNode *node = &graph->nodes[i];
        dbuf_printf(out, "| %" PRIu32 " | `", node->id);
        profiler_put_markdown(out, graph->strings.items[node->class_name], 100);
        dbuf_printf(out, "` | %" PRIu64 " | %" PRIu64 " | %s%s | ", node->size, tree.retained[i], is_root[i] ? "gcroot=1 " : "",
            node->kind == PROFILER_NODE_CELL && node->tag != JS_GC_OBJ_TYPE_JS_OBJECT ? "internal=1" : "");
        profiler_put_markdown(out, graph->strings.items[node->name], 40);
        dbuf_putstr(out, " |\n");
    }

    dbuf_printf(out, "\n</details>\n\n## All Edges\n\n<details>\n<summary>Click to expand %zu edges (object reference graph)</summary>\n\n"
        "| From | To | Type | Name |\n|-----:|---:|------|------|\n", graph->edge_count);
    for (size_t from = 0, e = 0; from < graph->count; from++)
        for (; e < tree.starts[from + 1]; e++) {
            const ProfilerEdge *edge = &graph->edges[e];
            dbuf_printf(out, "| %" PRIu32 " | %" PRIu32 " | %s | ", graph->nodes[from].id, graph->nodes[edge->to].id, edge_types[edge->type]);
            profiler_put_edge_name(out, graph, edge);
            dbuf_putstr(out, " |\n");
        }

    dbuf_putstr(out, "\n</details>\n\n## String Values\n\nString objects (useful for identifying leak sources by content):\n\n"
        "<details>\n<summary>Click to expand string values</summary>\n\n| ID | Size | Value |\n|---:|-----:|-------|\n");
    for (size_t i = 2; i < graph->count; i++) {
        const ProfilerNode *node = &graph->nodes[i];
        if (node->kind != PROFILER_NODE_LEAF || node->tag != JS_TAG_STRING)
            continue;
        dbuf_printf(out, "| %" PRIu32 " | %" PRIu64 " | `", node->id, node->size);
        profiler_put_markdown(out, graph->strings.items[node->name], 100);
        dbuf_putstr(out, "` |\n");
    }

    dbuf_printf(out, "\n</details>\n\n## Complete Type Statistics\n\n<details>\n<summary>Click to expand all %zu types</summary>\n\n"
        "| Type | Count | Self Size | Retained Size | Largest ID |\n|------|------:|----------:|--------------:|-----------:|\n", type_count);
    for (size_t i = 0; i < type_count; i++) {
        dbuf_putstr(out, "| `");
        profiler_put_markdown(out, graph->strings.items[types[i].name], 100);
        dbuf_printf(out, "` | %" PRIu32 " | %" PRIu64 " | %" PRIu64 " | %" PRIu32 " |\n", types[i].count, types[i].self, types[i].retained, types[i].largest_id);
    }
    dbuf_putstr(out, "\n</details>\n\n---\n\n*End of heap profile*\n");
    free(types);
    free(ranked);
    free(is_root);
    profiler_dominators_free(&tree);
}

enum {
    PROFILER_FORM_V8,
    PROFILER_FORM_INSPECTOR,
    PROFILER_FORM_MARKDOWN,
};

static void profiler_heap_text(JSRuntime *rt, int form, DynBuf *out)
{
    ProfilerGraph graph;
    profiler_graph_take(rt, &graph);
    dbuf_init(out);
    if (form == PROFILER_FORM_V8)
        profiler_write_v8(&graph, out);
    else if (form == PROFILER_FORM_INSPECTOR)
        profiler_write_inspector(&graph, out);
    else
        profiler_write_markdown(&graph, out);
    profiler_graph_free(&graph);
}

static BunString profiler_bun_string(const void *bytes, size_t length)
{
    if (!length)
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    LkStringImpl *impl = length <= INT32_MAX ? lk_impl_create(bytes, length, false) : NULL;
    if (!impl)
        return (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

/// Text with characters outside of ASCII becomes a string of UTF-16 units.
static BunString profiler_bun_string_utf8(JSContext *ctx, const DynBuf *text)
{
    bool is_ascii = true;
    for (size_t i = 0; i < text->size && is_ascii; i++)
        is_ascii = text->buf[i] < 0x80;
    if (is_ascii)
        return profiler_bun_string(text->buf, text->size);
    JSValue string = JS_NewStringLen(ctx, (const char *)text->buf, text->size);
    if (JS_IsException(string)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    }
    BunString result = lk_to_bun(ctx, string);
    JS_FreeValue(ctx, string);
    return result;
}

BunString Bun__generateHeapSnapshotV8(JSRuntime *rt)
{
    Bun__Feature__heap_snapshot += 1;
    DynBuf out;
    profiler_heap_text(rt, PROFILER_FORM_V8, &out);
    BunString result = dbuf_error(&out) ? (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY } : profiler_bun_string(out.buf, out.size);
    dbuf_free(&out);
    return result;
}

/// The context that reports are written with when no script asks for them.
static JSContext *profiler_first_context(JSRuntime *rt)
{
    return list_entry(rt->context_list.next, JSContext, link);
}

BunString Bun__generateHeapProfile(JSRuntime *rt)
{
    Bun__Feature__heap_snapshot += 1;
    DynBuf out;
    profiler_heap_text(rt, PROFILER_FORM_MARKDOWN, &out);
    LkRuntime *runtime = lk_runtime_of(rt);
    size_t mark = lk_scope_open(runtime);
    BunString result = dbuf_error(&out) ? (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY } : profiler_bun_string_utf8(profiler_first_context(rt), &out);
    lk_scope_close(runtime, mark);
    dbuf_free(&out);
    return result;
}

static LkValue profiler_heap_object(JSContext *ctx)
{
    DynBuf out;
    profiler_heap_text(ctx->rt, PROFILER_FORM_INSPECTOR, &out);
    JSValue parsed = JS_ParseJSON(ctx, profiler_text(&out), out.size, "<heap snapshot>");
    dbuf_free(&out);
    return lk_own(ctx, parsed);
}

LkValue JSC__JSGlobalObject__generateHeapSnapshot(JSContext *ctx)
{
    Bun__Feature__heap_snapshot += 1;
    return profiler_heap_object(ctx);
}

static bool profiler_is_text(const char *text, size_t length, const char *wanted)
{
    return length == strlen(wanted) && !memcmp(text, wanted, length);
}

LkValue lk_profiler_heap_snapshot(JSContext *ctx, LkCallFrame *frame)
{
    Bun__Feature__heap_snapshot += 1;
    bool is_v8 = false, is_array_buffer = false;
    size_t length;
    if (frame->argc && JS_IsString(lk_decode(frame->argv[0]))) {
        const char *format = JS_ToCStringLen(ctx, &length, lk_decode(frame->argv[0]));
        if (!format)
            return LK_EMPTY;
        is_v8 = profiler_is_text(format, length, "v8");
        bool is_known = is_v8 || profiler_is_text(format, length, "jsc");
        JS_FreeCString(ctx, format);
        if (!is_known) {
            JS_ThrowTypeError(ctx, "Bun.generateHeapSnapshot() expects \"jsc\", \"v8\" or undefined as its first argument");
            return LK_EMPTY;
        }
    }
    if (!is_v8)
        return profiler_heap_object(ctx);
    if (frame->argc > 1 && JS_IsString(lk_decode(frame->argv[1]))) {
        const char *encoding = JS_ToCStringLen(ctx, &length, lk_decode(frame->argv[1]));
        if (!encoding)
            return LK_EMPTY;
        is_array_buffer = profiler_is_text(encoding, length, "arraybuffer");
        JS_FreeCString(ctx, encoding);
        if (!is_array_buffer) {
            JS_ThrowTypeError(ctx, "Bun.generateHeapSnapshot(\"v8\") expects \"arraybuffer\" or undefined as its second argument");
            return LK_EMPTY;
        }
    }
    DynBuf out;
    profiler_heap_text(ctx->rt, PROFILER_FORM_V8, &out);
    JSValue result = dbuf_error(&out) ? JS_ThrowOutOfMemory(ctx)
        : is_array_buffer             ? JS_NewArrayBufferCopy(ctx, out.buf, out.size)
                                      : JS_NewStringLen(ctx, (const char *)out.buf, out.size);
    dbuf_free(&out);
    return lk_own(ctx, result);
}

static uint64_t profiler_thread_cpu_ns(void)
{
    struct timespec now;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static uint32_t profiler_add_function(ProfilerState *state, uint64_t key, ProfilerFunction function)
{
    bool is_new;
    uint32_t *found = profiler_map_add(&state->function_map, key, &is_new);
    if (!is_new)
        return *found;
    state->functions = profiler_grow(state->functions, &state->function_capacity, state->function_count + 1, sizeof(*state->functions));
    state->functions[state->function_count] = function;
    *found = state->function_count;
    return state->function_count++;
}

/// A sampled function keeps its whole name, as in Bun.
static uint32_t profiler_intern_engine_string(ProfilerStrings *strings, const JSString *string)
{
    DynBuf text;
    dbuf_init(&text);
    profiler_put_string(&text, string, js_text_length(string));
    uint32_t id = profiler_intern(strings, profiler_text(&text));
    dbuf_free(&text);
    return id;
}

/// The number of a `displayName`. Every frame of every sample asks for it, so a long text is read only the first time.
static uint32_t profiler_intern_displayed_name(JSRuntime *rt, ProfilerState *state, const JSString *string)
{
    size_t slot = ((uintptr_t)string >> 4) % PROFILER_KNOWN_NAMES;
    JSString *known = state->known_names[slot].string;
    if (known != string) {
        if (known)
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, known));
        state->known_names[slot].string = JS_VALUE_GET_STRING(js_dup(JS_MKPTR(JS_TAG_STRING, (JSString *)string)));
        state->known_names[slot].name = profiler_intern_engine_string(&state->names, string);
    }
    return state->known_names[slot].name;
}

/// `displayName` if it is a string that is not empty, else NULL.
static const JSString *profiler_displayed_name(JSContext *ctx, ProfilerState *state, const JSObject *object)
{
    if (state->display_name == JS_ATOM_NULL)
        state->display_name = JS_NewAtom(ctx, "displayName");
    const JSString *shown = state->display_name == JS_ATOM_NULL ? NULL : profiler_own_string(object, state->display_name);
    return shown && js_text_length(shown) ? shown : NULL;
}

/// The number of a sampled function. One with bytecode is found by it, and by its `displayName` too if it has one: the
/// closures of one function may differ in that name. Without one, a function that is known is found with no text made. A callback
/// inside of a loop of the engine has `code` and no object.
static uint32_t profiler_function_of_frame(JSContext *ctx, ProfilerState *state, const JSObject *object, JSFunctionBytecode *code)
{
    const JSString *displayed = object ? profiler_displayed_name(ctx, state, object) : NULL;
    if (object && !js_class_has_bytecode(js_class_of(object))) {
        const JSString *given = displayed ? NULL : profiler_own_string(object, JS_ATOM_name);
        uint32_t name = displayed ? profiler_intern_displayed_name(ctx->rt, state, displayed)
            : given               ? profiler_intern_engine_string(&state->names, given)
                                  : profiler_intern(&state->names, "");
        uint32_t file = profiler_intern(&state->names, "");
        return profiler_add_function(state, (uint64_t)name << 1 | 1, (ProfilerFunction){ .code = JS_UNDEFINED, .name = name, .file = file, .is_native = true });
    }
    if (object)
        code = object->u.func.function_bytecode;
    uint64_t key = (uintptr_t)code;
    uint32_t name = 0;
    if (displayed) {
        name = profiler_intern_displayed_name(ctx->rt, state, displayed);
        char pair[40];
        snprintf(pair, sizeof(pair), "%" PRIxPTR " %" PRIu32, (uintptr_t)code, name);
        key = (uint64_t)profiler_intern(&state->names, pair) << 2 | 2;
    }
    uint32_t *found = profiler_map_find(&state->function_map, key);
    if (found)
        return *found;
    if (!displayed) {
        const JSString *given = object ? profiler_own_string(object, JS_ATOM_name) : NULL;
        name = given && js_text_length(given) ? profiler_intern_engine_string(&state->names, given)
                                   : profiler_intern_atom(ctx->rt, &state->names, "", code->func_name, "");
    }
    bool is_module = !strcmp(state->names.items[name], "<eval>");
    if (is_module)
        name = profiler_intern(&state->names, "(module)");
    uint32_t file = profiler_intern_atom(ctx->rt, &state->names, "", code->filename, "");
    ProfilerFunction function = {
        .code = JS_DupValue(ctx, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, code)),
        .name = name,
        .file = file,
        .line = code->line_num,
        .column = code->col_num,
        .is_async = !is_module && code->func_kind & JS_FUNC_ASYNC,
    };
    return profiler_add_function(state, key, function);
}

static size_t profiler_capture(JSContext *ctx, ProfilerState *state, ProfilerFrame *frames)
{
    size_t depth = 0;
    for (JSWalk walk = js_walk_begin(ctx->rt); walk.frame && depth < PROFILER_MOST_FRAMES; js_walk_next(&walk)) {
        const JSObject *object = JS_IsObject(walk.function) ? JS_VALUE_GET_OBJ(walk.function) : NULL;
        if (!object && !walk.code)
            continue;
        ProfilerFrame sampled = { .function = profiler_function_of_frame(ctx, state, object, walk.code) };
        if (walk.code) {
            sampled.line = walk.code->line_num;
            sampled.column = walk.code->col_num;
            if (walk.pc && walk.pc > walk.code->byte_code_buf) {
                int column;
                sampled.line = find_line_num(ctx, walk.code, js_walk_position(&walk), &column);
                sampled.column = column;
                sampled.is_placed = true;
            }
        }
        frames[depth++] = sampled;
    }
    return depth;
}

static void profiler_log_add(ProfilerLog *log, uint64_t time, uint64_t delta, const ProfilerFrame *frames, size_t depth)
{
    log->samples = profiler_grow(log->samples, &log->capacity, log->count + 1, sizeof(*log->samples));
    log->samples[log->count++] = (ProfilerSample){ time, delta, log->frame_count, depth };
    if (!depth)
        return;
    log->frames = profiler_grow(log->frames, &log->frame_capacity, log->frame_count + depth, sizeof(*log->frames));
    memcpy(log->frames + log->frame_count, frames, depth * sizeof(*frames));
    log->frame_count += depth;
}

/// One sample for each log whose interval is over. Time in which the thread did not run, waiting for an event, becomes a
/// sample without frames. Not so after native code, which may wait by itself.
static void profiler_sample(JSContext *ctx, bool after_native)
{
    ProfilerState *state = profiler_state(ctx->rt);
    if (ctx->interrupt_counter > PROFILER_POLLS_WHILE_SAMPLING)
        ctx->interrupt_counter = PROFILER_POLLS_WHILE_SAMPLING;
    uint64_t now = js__hrtime_ns();
    bool is_due[PROFILER_LOGS], any = false;
    for (int i = 0; i < PROFILER_LOGS; i++) {
        is_due[i] = state->logs[i].is_active && now - state->logs[i].last_ns >= state->logs[i].interval_ns;
        any = any || is_due[i];
    }
    if (!any)
        return;
    uint64_t cpu = profiler_thread_cpu_ns();
    ProfilerFrame frames[PROFILER_MOST_FRAMES];
    size_t depth = profiler_capture(ctx, state, frames);
    for (int i = 0; i < PROFILER_LOGS; i++) {
        if (!is_due[i])
            continue;
        ProfilerLog *log = &state->logs[i];
        uint64_t wall = now - log->last_ns, busy = cpu - log->last_cpu_ns;
        if (!after_native && wall > busy + 2 * log->interval_ns && wall - busy > 5000000) {
            profiler_log_add(log, now - busy, wall - busy, frames, 0);
            wall = busy;
        }
        profiler_log_add(log, now, wall, frames, depth);
        log->last_ns = now;
        log->last_cpu_ns = cpu;
    }
}

static void profiler_log_clear(ProfilerLog *log)
{
    free(log->samples);
    free(log->frames);
    log->samples = NULL;
    log->frames = NULL;
    log->count = log->capacity = log->frame_count = log->frame_capacity = 0;
}

static void profiler_forget_functions(JSRuntime *rt, ProfilerState *state)
{
    for (size_t i = 0; i < state->function_count; i++)
        JS_FreeValueRT(rt, state->functions[i].code);
    free(state->functions);
    state->functions = NULL;
    state->function_count = state->function_capacity = 0;
    profiler_map_free(&state->function_map);
    for (size_t i = 0; i < PROFILER_KNOWN_NAMES; i++) {
        if (state->known_names[i].string)
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, state->known_names[i].string));
        state->known_names[i].string = NULL;
    }
    profiler_strings_free(&state->names);
}

/// Sets the hook that samples, and forgets the functions once no log refers to one.
static void profiler_update_sampling(JSRuntime *rt)
{
    ProfilerState *state = profiler_state(rt);
    bool is_active = false, has_samples = false;
    for (int i = 0; i < PROFILER_LOGS; i++) {
        is_active = is_active || state->logs[i].is_active;
        has_samples = has_samples || state->logs[i].count;
    }
    lk_sampler = is_active ? profiler_sample : NULL;
    if (!is_active && !has_samples)
        profiler_forget_functions(rt, state);
    if (!is_active)
        return;
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *context = list_entry(el, JSContext, link);
        if (context->interrupt_counter > PROFILER_POLLS_WHILE_SAMPLING)
            context->interrupt_counter = PROFILER_POLLS_WHILE_SAMPLING;
    }
}

static void profiler_log_start(JSRuntime *rt, int which, uint64_t interval_us)
{
    ProfilerLog *log = &profiler_state(rt)->logs[which];
    log->interval_ns = (interval_us ? interval_us : 1) * 1000;
    if (!log->is_active) {
        log->is_active = true;
        log->start_ns = log->last_ns = js__hrtime_ns();
        log->last_cpu_ns = profiler_thread_cpu_ns();
        log->start_epoch_us = js__gettimeofday_us();
    }
    profiler_update_sampling(rt);
}

static void profiler_log_stop(JSRuntime *rt, int which)
{
    ProfilerLog *log = &profiler_state(rt)->logs[which];
    log->is_active = false;
    profiler_log_clear(log);
    profiler_update_sampling(rt);
}

static void profiler_state_release(JSRuntime *rt, void *opaque)
{
    ProfilerState *state = opaque;
    for (int i = 0; i < PROFILER_LOGS; i++) {
        if (state->logs[i].is_active)
            lk_sampler = NULL;
        state->logs[i].is_active = false;
        profiler_log_clear(&state->logs[i]);
    }
    if (state->session_count)
        lk_collection_observer = NULL;
    JS_SetCollectionHook(rt, NULL);
    JS_SetFreeHook(rt, NULL);
    profiler_forget_functions(rt, state);
    JS_FreeAtomRT(rt, state->display_name);
    state->display_name = JS_ATOM_NULL;
}

static void profiler_state_destroy(JSRuntime *rt, void *opaque)
{
    ProfilerState *state = opaque;
    for (size_t i = 0; i < state->session_count; i++)
        free(state->sessions[i].items);
    free(state->sessions);
    profiler_map_free(&state->ids);
}

/// A position in the program's own files. Lines and columns count from 1 and are 0 when there is none.
typedef struct ProfilerPlace {
    uint32_t url;
    int32_t line;
    int32_t column;
} ProfilerPlace;

typedef struct ProfilerReport {
    JSContext *ctx;
    ProfilerState *state;
    ProfilerStrings strings;
    ProfilerPlace *places;
    size_t count;
    size_t capacity;
    ProfilerMap map;
} ProfilerReport;

static void profiler_report_free(ProfilerReport *report)
{
    profiler_strings_free(&report->strings);
    profiler_map_free(&report->map);
    free(report->places);
}

static void profiler_put_file_url(DynBuf *out, const char *path)
{
    if (path[0] != '/') {
        dbuf_putstr(out, path);
        return;
    }
    dbuf_putstr(out, "file://");
    for (const uint8_t *p = (const uint8_t *)path; *p; p++) {
        if (*p > 32 && *p < 127 && !strchr("\"#%<>?`{}", *p))
            dbuf_putc(out, *p);
        else
            dbuf_printf(out, "%%%02X", *p);
    }
}

static ProfilerPlace profiler_remap(ProfilerReport *report, uint32_t file, int32_t line, int32_t column)
{
    const char *path = report->state->names.items[file];
    ProfilerPlace place = { .line = line, .column = column };
    JSContext *ctx = report->ctx;
    if (path[0] != '/' || line <= 0) {
        place.url = profiler_intern(&report->strings, path);
        return place;
    }
    JSValue name = JS_NewString(ctx, path);
    BunString url = JS_IsException(name) ? (BunString){ .tag = LK_BUN_STRING_DEAD } : lk_to_bun(ctx, name);
    JS_FreeValue(ctx, name);
    if (url.tag != LK_BUN_STRING_IMPL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        place.url = profiler_intern(&report->strings, path);
        return place;
    }
    lk_error_remap_position(ctx, &url, &place.line, &place.column);
    JSValue remapped = lk_from_bun(ctx, &url);
    const char *text = JS_IsException(remapped) ? NULL : JS_ToCString(ctx, remapped);
    if (!text)
        JS_FreeValue(ctx, JS_GetException(ctx));
    place.url = profiler_intern(&report->strings, text ? text : path);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, remapped);
    if (url.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(url.impl.wtf);
    return place;
}

/// The place in the program's own files of a line and column of the code that runs, each asked for once.
static ProfilerPlace profiler_place(ProfilerReport *report, uint32_t function, int32_t line, int32_t column)
{
    uint64_t key = (uint64_t)(function + 1) << 44 | ((uint64_t)line & 0xffffff) << 20 | ((uint64_t)column & 0xfffff);
    bool is_new;
    uint32_t *found = profiler_map_add(&report->map, key, &is_new);
    if (is_new) {
        ProfilerPlace place = profiler_remap(report, report->state->functions[function].file, line, column);
        report->places = profiler_grow(report->places, &report->capacity, report->count + 1, sizeof(*report->places));
        report->places[report->count] = place;
        *found = report->count++;
    }
    return report->places[*found];
}

typedef struct ProfilerTick {
    int32_t line;
    uint32_t ticks;
} ProfilerTick;

typedef struct ProfilerTreeNode {
    uint32_t function;
    uint32_t hits;
    uint32_t first_child;
    uint32_t last_child;
    uint32_t next_sibling;
    ProfilerTick *ticks;
    size_t tick_count;
    size_t tick_capacity;
} ProfilerTreeNode;

static uint32_t profiler_tree_child(ProfilerTreeNode **nodes, size_t *count, size_t *capacity, ProfilerMap *map, uint32_t parent, uint32_t function)
{
    bool is_new;
    uint32_t *found = profiler_map_add(map, (uint64_t)(parent + 1) << 32 | function, &is_new);
    if (!is_new)
        return *found;
    *nodes = profiler_grow(*nodes, capacity, *count + 1, sizeof(**nodes));
    uint32_t index = (*count)++;
    (*nodes)[index] = (ProfilerTreeNode){ .function = function };
    if ((*nodes)[parent].first_child)
        (*nodes)[(*nodes)[parent].last_child].next_sibling = index;
    else
        (*nodes)[parent].first_child = index;
    (*nodes)[parent].last_child = index;
    *found = index;
    return index;
}

static int profiler_compare_ticks(const void *a, const void *b)
{
    return ((const ProfilerTick *)a)->line - ((const ProfilerTick *)b)->line;
}

/// The `.cpuprofile` of Chrome's DevTools.
static void profiler_write_cpuprofile(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    ProfilerState *state = report->state;
    ProfilerTreeNode *nodes = NULL;
    size_t count = 0, capacity = 0;
    ProfilerMap map = { 0 };
    nodes = profiler_grow(nodes, &capacity, 1, sizeof(*nodes));
    nodes[count++] = (ProfilerTreeNode){ .function = UINT32_MAX };
    uint32_t *samples = profiler_allocate(log->count, sizeof(*samples));
    uint32_t idle = 0;
    for (size_t i = 0; i < log->count; i++) {
        const ProfilerSample *sample = &log->samples[i];
        uint32_t node = 0;
        if (!sample->depth) {
            if (!idle)
                idle = profiler_tree_child(&nodes, &count, &capacity, &map, 0, UINT32_MAX - 1);
            node = idle;
        }
        for (size_t j = sample->depth; j-- > 0;)
            node = profiler_tree_child(&nodes, &count, &capacity, &map, node, log->frames[sample->first + j].function);
        samples[i] = node;
        nodes[node].hits++;
        if (!sample->depth)
            continue;
        const ProfilerFrame *top = &log->frames[sample->first];
        const ProfilerFunction *function = &state->functions[top->function];
        if (function->is_native || !top->is_placed || top->line <= 0)
            continue;
        ProfilerPlace at = profiler_place(report, top->function, top->line, top->column);
        ProfilerPlace defined = profiler_place(report, top->function, function->line, function->column);
        if (at.url != defined.url || at.line <= 0)
            continue;
        ProfilerTreeNode *tree = &nodes[node];
        size_t t = 0;
        while (t < tree->tick_count && tree->ticks[t].line != at.line)
            t++;
        if (t == tree->tick_count) {
            tree->ticks = profiler_grow(tree->ticks, &tree->tick_capacity, t + 1, sizeof(*tree->ticks));
            tree->ticks[tree->tick_count++] = (ProfilerTick){ at.line, 0 };
        }
        tree->ticks[t].ticks++;
    }
    ProfilerStrings scripts = { 0 };
    profiler_intern(&scripts, "");
    dbuf_putstr(out, "{\"nodes\":[");
    for (size_t i = 0; i < count; i++) {
        ProfilerTreeNode *node = &nodes[i];
        const char *name = !i ? "(root)" : "(idle)";
        ProfilerPlace place = { 0 };
        DynBuf url;
        dbuf_init(&url);
        if (node->function < state->function_count) {
            const ProfilerFunction *function = &state->functions[node->function];
            name = state->names.items[function->name];
            if (!function->is_native) {
                place = profiler_place(report, node->function, function->line, function->column);
                profiler_put_file_url(&url, report->strings.items[place.url]);
            }
        }
        dbuf_printf(out, "%s{\"id\":%zu,\"callFrame\":{\"functionName\":", i ? "," : "", i + 1);
        profiler_put_json_text(out, name);
        dbuf_printf(out, ",\"scriptId\":\"%" PRIu32 "\",\"url\":", url.size ? profiler_intern(&scripts, profiler_text(&url)) : 0);
        profiler_put_json_text(out, profiler_text(&url));
        dbuf_printf(out, ",\"lineNumber\":%d,\"columnNumber\":%d},\"hitCount\":%" PRIu32, place.line > 0 ? place.line - 1 : -1,
            place.line > 0 ? (place.column > 0 ? place.column - 1 : 0) : -1, node->hits);
        dbuf_free(&url);
        if (node->first_child) {
            dbuf_putstr(out, ",\"children\":[");
            for (uint32_t child = node->first_child; child; child = nodes[child].next_sibling)
                dbuf_printf(out, "%s%" PRIu32, child == node->first_child ? "" : ",", child + 1);
            dbuf_putc(out, ']');
        }
        if (node->tick_count) {
            qsort(node->ticks, node->tick_count, sizeof(*node->ticks), profiler_compare_ticks);
            dbuf_putstr(out, ",\"positionTicks\":[");
            for (size_t t = 0; t < node->tick_count; t++)
                dbuf_printf(out, "%s{\"line\":%d,\"ticks\":%" PRIu32 "}", t ? "," : "", node->ticks[t].line, node->ticks[t].ticks);
            dbuf_putc(out, ']');
        }
        dbuf_putc(out, '}');
        free(node->ticks);
    }
    uint64_t end = log->count ? log->samples[log->count - 1].time_ns : log->start_ns;
    dbuf_printf(out, "],\"startTime\":%" PRIu64 ",\"endTime\":%" PRIu64 ",\"samples\":[", log->start_epoch_us,
        log->start_epoch_us + (end - log->start_ns) / 1000);
    for (size_t i = 0; i < log->count; i++)
        dbuf_printf(out, "%s%" PRIu32, i ? "," : "", samples[i] + 1);
    dbuf_putstr(out, "],\"timeDeltas\":[");
    for (size_t i = 0; i < log->count; i++)
        dbuf_printf(out, "%s%" PRIu64, i ? "," : "", log->samples[i].delta_ns / 1000);
    dbuf_putstr(out, "]}");
    free(samples);
    free(nodes);
    profiler_map_free(&map);
    profiler_strings_free(&scripts);
}

typedef struct ProfilerCount {
    uint32_t other;
    uint32_t count;
} ProfilerCount;

typedef struct ProfilerCounts {
    ProfilerCount *items;
    size_t count;
    size_t capacity;
} ProfilerCounts;

static void profiler_count(ProfilerCounts *counts, uint32_t other)
{
    for (size_t i = 0; i < counts->count; i++)
        if (counts->items[i].other == other) {
            counts->items[i].count++;
            return;
        }
    counts->items = profiler_grow(counts->items, &counts->capacity, counts->count + 1, sizeof(*counts->items));
    counts->items[counts->count++] = (ProfilerCount){ other, 1 };
}

typedef struct ProfilerStats {
    uint32_t name;
    uint32_t location;
    uint64_t self_us;
    uint64_t total_us;
    uint32_t self_samples;
    size_t seen_in;
    ProfilerCounts callers;
    ProfilerCounts callees;
} ProfilerStats;

typedef struct ProfilerSorted {
    uint64_t value;
    uint32_t index;
} ProfilerSorted;

static int profiler_compare_sorted(const void *a, const void *b)
{
    const ProfilerSorted *first = a, *second = b;
    if (first->value != second->value)
        return first->value < second->value ? 1 : -1;
    return (first->index > second->index) - (first->index < second->index);
}

static void profiler_put_time(DynBuf *out, uint64_t us)
{
    if (us >= 1000000)
        dbuf_printf(out, "%" PRIu64 ".%02" PRIu64 "s", us / 1000000, us % 1000000 / 10000);
    else if (us >= 1000)
        dbuf_printf(out, "%" PRIu64 ".%" PRIu64 "ms", us / 1000, us % 1000 / 100);
    else
        dbuf_printf(out, "%" PRIu64 "us", us);
}

static void profiler_put_percent(DynBuf *out, uint64_t value, uint64_t total)
{
    uint64_t permille = total ? value * 1000 / total : 0;
    if (permille > 1000)
        permille = 1000;
    dbuf_printf(out, "%" PRIu64 ".%" PRIu64 "%%", permille / 10, permille % 10);
}

/// An inline code span of CommonMark that can stand in a table.
static void profiler_put_code(DynBuf *out, const char *text)
{
    size_t longest = 0, run = 0;
    for (const char *p = text; *p; p++) {
        run = *p == '`' ? run + 1 : 0;
        if (run > longest)
            longest = run;
    }
    bool is_padded = longest && (text[0] == '`' || text[strlen(text) - 1] == '`');
    for (size_t i = 0; i <= longest; i++)
        dbuf_putc(out, '`');
    if (is_padded)
        dbuf_putc(out, ' ');
    for (const char *p = text; *p; p++) {
        if (*p == '|')
            dbuf_putc(out, '\\');
        dbuf_putc(out, *p);
    }
    if (is_padded)
        dbuf_putc(out, ' ');
    for (size_t i = 0; i <= longest; i++)
        dbuf_putc(out, '`');
}

static void profiler_put_related(DynBuf *out, ProfilerReport *report, const ProfilerStats *stats, const ProfilerCounts *counts, const char *title)
{
    if (!counts->count)
        return;
    ProfilerSorted *sorted = profiler_allocate(counts->count, sizeof(*sorted));
    for (size_t i = 0; i < counts->count; i++)
        sorted[i] = (ProfilerSorted){ counts->items[i].count, i };
    qsort(sorted, counts->count, sizeof(*sorted), profiler_compare_sorted);
    dbuf_printf(out, "\n**%s:**\n", title);
    for (size_t i = 0; i < counts->count; i++) {
        const ProfilerCount *entry = &counts->items[sorted[i].index];
        dbuf_putstr(out, "- ");
        profiler_put_code(out, report->strings.items[stats[entry->other].name]);
        dbuf_printf(out, " (%" PRIu32 ")\n", entry->count);
    }
    free(sorted);
}

static void profiler_put_location(DynBuf *out, ProfilerReport *report, const ProfilerFrame *frame)
{
    const ProfilerFunction *function = &report->state->functions[frame->function];
    if (function->is_native) {
        dbuf_putstr(out, "[native code]");
        return;
    }
    ProfilerPlace place = profiler_place(report, frame->function, frame->line, frame->column);
    const char *url = report->strings.items[place.url];
    if (!url[0])
        dbuf_putstr(out, "[native code]");
    else if (place.line > 0)
        dbuf_printf(out, "%s:%d", url, place.line);
    else
        dbuf_putstr(out, url);
}

/// The report of `--cpu-prof-md`: a function is a name and a line.
static void profiler_write_cpu_markdown(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    if (!log->count) {
        dbuf_putstr(out, "No samples collected.\n");
        return;
    }
    ProfilerState *state = report->state;
    ProfilerStats *stats = NULL;
    size_t count = 0, capacity = 0;
    ProfilerMap map = { 0 };
    uint64_t total_us = 0;
    for (size_t i = 0; i < log->count; i++) {
        const ProfilerSample *sample = &log->samples[i];
        uint64_t delta = sample->delta_ns / 1000;
        total_us += delta;
        uint32_t previous = 0;
        for (size_t j = sample->depth; j-- > 0;) {
            const ProfilerFrame *frame = &log->frames[sample->first + j];
            const ProfilerFunction *function = &state->functions[frame->function];
            const char *given = state->names.items[function->name];
            DynBuf name, location;
            dbuf_init(&name);
            dbuf_init(&location);
            if (function->is_async && strncmp(given, "async ", 6))
                dbuf_putstr(&name, "async ");
            dbuf_putstr(&name, given[0] ? given : "(anonymous)");
            profiler_put_location(&location, report, frame);
            uint32_t name_id = profiler_intern(&report->strings, profiler_text(&name));
            uint32_t location_id = profiler_intern(&report->strings, profiler_text(&location));
            dbuf_free(&name);
            dbuf_free(&location);
            bool is_new;
            uint32_t *found = profiler_map_add(&map, (uint64_t)(name_id + 1) << 32 | location_id, &is_new);
            if (is_new) {
                stats = profiler_grow(stats, &capacity, count + 1, sizeof(*stats));
                stats[count] = (ProfilerStats){ .name = name_id, .location = location_id };
                *found = count++;
            }
            uint32_t entry = *found;
            if (stats[entry].seen_in != i + 1) {
                stats[entry].seen_in = i + 1;
                stats[entry].total_us += delta;
            }
            if (!j) {
                stats[entry].self_samples++;
                stats[entry].self_us += delta;
            }
            if (previous) {
                profiler_count(&stats[entry].callers, previous - 1);
                profiler_count(&stats[previous - 1].callees, entry);
            }
            previous = entry + 1;
        }
    }
    ProfilerSorted *by_self = profiler_allocate(count, sizeof(*by_self)), *by_total = profiler_allocate(count, sizeof(*by_total));
    for (size_t i = 0; i < count; i++) {
        by_self[i] = (ProfilerSorted){ stats[i].self_us, i };
        by_total[i] = (ProfilerSorted){ stats[i].total_us, i };
    }
    qsort(by_self, count, sizeof(*by_self), profiler_compare_sorted);
    qsort(by_total, count, sizeof(*by_total), profiler_compare_sorted);
    const char *const *texts = (const char *const *)report->strings.items;

    dbuf_putstr(out, "# CPU Profile\n\n| Duration | Samples | Interval | Functions |\n|----------|---------|----------|----------|\n| ");
    profiler_put_time(out, (log->samples[log->count - 1].time_ns - log->start_ns) / 1000);
    dbuf_printf(out, " | %zu | ", log->count);
    profiler_put_time(out, log->interval_ns / 1000);
    dbuf_printf(out, " | %zu |\n\n**Top 10:** ", count);
    for (size_t i = 0; i < count && i < 10 && by_self[i].value; i++) {
        texts = (const char *const *)report->strings.items;
        dbuf_putstr(out, i ? ", " : "");
        profiler_put_code(out, texts[stats[by_self[i].index].name]);
        dbuf_putc(out, ' ');
        profiler_put_percent(out, by_self[i].value, total_us);
    }
    dbuf_putstr(out, "\n\n## Hot Functions (Self Time)\n\n| Self% | Self | Total% | Total | Function | Location |\n"
        "|------:|-----:|-------:|------:|----------|----------|\n");
    for (size_t i = 0; i < count && by_self[i].value; i++) {
        const ProfilerStats *entry = &stats[by_self[i].index];
        dbuf_putstr(out, "| ");
        profiler_put_percent(out, entry->self_us, total_us);
        dbuf_putstr(out, " | ");
        profiler_put_time(out, entry->self_us);
        dbuf_putstr(out, " | ");
        profiler_put_percent(out, entry->total_us, total_us);
        dbuf_putstr(out, " | ");
        profiler_put_time(out, entry->total_us);
        dbuf_putstr(out, " | ");
        profiler_put_code(out, texts[entry->name]);
        dbuf_putstr(out, " | ");
        profiler_put_code(out, texts[entry->location]);
        dbuf_putstr(out, " |\n");
    }
    dbuf_putstr(out, "\n## Call Tree (Total Time)\n\n| Total% | Total | Self% | Self | Function | Location |\n"
        "|-------:|------:|------:|-----:|----------|----------|\n");
    for (size_t i = 0; i < count; i++) {
        const ProfilerStats *entry = &stats[by_total[i].index];
        dbuf_putstr(out, "| ");
        profiler_put_percent(out, entry->total_us, total_us);
        dbuf_putstr(out, " | ");
        profiler_put_time(out, entry->total_us);
        dbuf_putstr(out, " | ");
        profiler_put_percent(out, entry->self_us, total_us);
        dbuf_putstr(out, " | ");
        profiler_put_time(out, entry->self_us);
        dbuf_putstr(out, " | ");
        profiler_put_code(out, texts[entry->name]);
        dbuf_putstr(out, " | ");
        profiler_put_code(out, texts[entry->location]);
        dbuf_putstr(out, " |\n");
    }
    dbuf_putstr(out, "\n## Function Details\n\n");
    for (size_t i = 0; i < count; i++) {
        const ProfilerStats *entry = &stats[by_self[i].index];
        if (!entry->self_us && !entry->callers.count && !entry->callees.count)
            continue;
        dbuf_putstr(out, "### ");
        profiler_put_code(out, texts[entry->name]);
        dbuf_putc(out, '\n');
        profiler_put_code(out, texts[entry->location]);
        dbuf_putstr(out, " | Self: ");
        profiler_put_percent(out, entry->self_us, total_us);
        dbuf_putstr(out, " (");
        profiler_put_time(out, entry->self_us);
        dbuf_putstr(out, ") | Total: ");
        profiler_put_percent(out, entry->total_us, total_us);
        dbuf_putstr(out, " (");
        profiler_put_time(out, entry->total_us);
        dbuf_printf(out, ") | Samples: %" PRIu32 "\n", entry->self_samples);
        profiler_put_related(out, report, stats, &entry->callers, "Called by");
        profiler_put_related(out, report, stats, &entry->callees, "Calls");
        dbuf_putc(out, '\n');
    }

    ProfilerStrings files = { 0 };
    uint64_t *file_us = profiler_allocate(count, sizeof(*file_us));
    for (size_t i = 0; i < count; i++) {
        char *file = strdup(texts[stats[i].location]);
        if (!file)
            abort();
        char *colon = strrchr(file, ':');
        if (colon && colon != file && strspn(colon + 1, "0123456789") == strlen(colon + 1))
            *colon = 0;
        file_us[profiler_intern(&files, file)] += stats[i].self_us;
        free(file);
    }
    ProfilerSorted *by_file = profiler_allocate(files.count, sizeof(*by_file));
    for (size_t i = 0; i < files.count; i++)
        by_file[i] = (ProfilerSorted){ file_us[i], i };
    qsort(by_file, files.count, sizeof(*by_file), profiler_compare_sorted);
    dbuf_putstr(out, "## Files\n\n| Self% | Self | File |\n|------:|-----:|------|\n");
    for (size_t i = 0; i < files.count && by_file[i].value; i++) {
        dbuf_putstr(out, "| ");
        profiler_put_percent(out, by_file[i].value, total_us);
        dbuf_putstr(out, " | ");
        profiler_put_time(out, by_file[i].value);
        dbuf_putstr(out, " | ");
        profiler_put_code(out, files.items[by_file[i].index]);
        dbuf_putstr(out, " |\n");
    }
    free(by_file);
    free(file_us);
    profiler_strings_free(&files);
    free(by_self);
    free(by_total);
    for (size_t i = 0; i < count; i++) {
        free(stats[i].callers.items);
        free(stats[i].callees.items);
    }
    free(stats);
    profiler_map_free(&map);
}

/// Writes what `write` makes of a log, as a string of Bun.
static void profiler_report_string(JSRuntime *rt, int which, void (*write)(ProfilerReport *, const ProfilerLog *, DynBuf *), BunString *result)
{
    ProfilerState *state = profiler_state(rt);
    LkRuntime *runtime = lk_runtime_of(rt);
    size_t mark = lk_scope_open(runtime);
    ProfilerReport report = { .ctx = profiler_first_context(rt), .state = state };
    profiler_intern(&report.strings, "");
    DynBuf out;
    dbuf_init(&out);
    write(&report, &state->logs[which], &out);
    *result = dbuf_error(&out) ? (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY } : profiler_bun_string_utf8(report.ctx, &out);
    dbuf_free(&out);
    profiler_report_free(&report);
    lk_scope_close(runtime, mark);
}

static _Thread_local int profiler_cpu_interval_us = PROFILER_DEFAULT_INTERVAL_US;

void Bun__setSamplingInterval(int interval_microseconds)
{
    profiler_cpu_interval_us = interval_microseconds > 0 ? interval_microseconds : 1;
}

bool Bun__isCPUProfilerRunning(void)
{
    return lk_thread_runtime && profiler_state(lk_thread_runtime->rt)->logs[PROFILER_CPU_LOG].is_active;
}

void Bun__startCPUProfiler(JSRuntime *rt)
{
    profiler_log_start(rt, PROFILER_CPU_LOG, profiler_cpu_interval_us);
}

void Bun__stopCPUProfiler(JSRuntime *rt, BunString *out_json, BunString *out_text)
{
    ProfilerLog *log = &profiler_state(rt)->logs[PROFILER_CPU_LOG];
    log->is_active = false;
    if (out_json)
        profiler_report_string(rt, PROFILER_CPU_LOG, profiler_write_cpuprofile, out_json);
    if (out_text)
        profiler_report_string(rt, PROFILER_CPU_LOG, profiler_write_cpu_markdown, out_text);
    profiler_log_stop(rt, PROFILER_CPU_LOG);
}

LkValue jsFunction_startPreciseCoverage(JSContext *ctx, LkCallFrame *frame)
{
    JS_SetBlockCounting(ctx->rt, true);
    return LK_UNDEFINED;
}

LkValue jsFunction_stopPreciseCoverage(JSContext *ctx, LkCallFrame *frame)
{
    JS_SetBlockCounting(ctx->rt, false);
    return LK_UNDEFINED;
}

/// The ranges of a script as `[start, end, count]`, or those of its functions as `[start, end, has_run]`. The block of a
/// function that is the whole script ends one before it: `node:inspector` takes a block that spans all of it for the
/// script's own.
static void profiler_put_counted(DynBuf *out, const JSCountedScript *script, bool functions)
{
    bool has_one = false;
    for (int i = 0; i < script->range_count; i++) {
        const JSCountedRange *range = &script->ranges[i];
        if (range->start >= range->end || (functions && range->kind != JS_COUNTED_FUNCTION))
            continue;
        bool is_whole_script = !functions && range->kind == JS_COUNTED_FUNCTION && !range->start && range->end == script->length;
        dbuf_printf(out, "%s[%" PRIu32 ",%" PRIu32 ",%" PRIu32 "]", has_one ? "," : "", range->start, range->end - is_whole_script,
            functions ? range->count > 0 : range->count);
        has_one = true;
    }
}

/// The JSON that `node:inspector` makes the answer of `Profiler.takePreciseCoverage` of, `null` if nothing was counted.
LkValue jsFunction_collectPreciseCoverage(JSContext *ctx, LkCallFrame *frame)
{
    if (!JS_GetCountedScript(ctx->rt, 0))
        return LK_NULL;
    DynBuf out;
    dbuf_init(&out);
    dbuf_putc(&out, '[');
    const JSCountedScript *script;
    for (int i = 0; (script = JS_GetCountedScript(ctx->rt, i)); i++) {
        dbuf_printf(&out, "%s{\"url\":", i ? "," : "");
        profiler_put_json_text(&out, script->filename);
        dbuf_printf(&out, ",\"scriptId\":%d,\"sourceLength\":%" PRIu32 ",\"blocks\":[", i + 1, script->length);
        profiler_put_counted(&out, script, false);
        dbuf_putstr(&out, "],\"functions\":[");
        profiler_put_counted(&out, script, true);
        dbuf_putstr(&out, "]}");
    }
    dbuf_putc(&out, ']');
    JSValue result = dbuf_error(&out) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (const char *)out.buf, out.size);
    dbuf_free(&out);
    return lk_own(ctx, result);
}

LkValue jsFunction_startCPUProfiler(JSContext *ctx, LkCallFrame *frame)
{
    Bun__startCPUProfiler(ctx->rt);
    return LK_UNDEFINED;
}

LkValue jsFunction_stopCPUProfiler(JSContext *ctx, LkCallFrame *frame)
{
    BunString json = { .tag = LK_BUN_STRING_EMPTY };
    Bun__stopCPUProfiler(ctx->rt, &json, NULL);
    JSValue result = lk_from_bun(ctx, &json);
    if (json.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(json.impl.wtf);
    return lk_own(ctx, result);
}

LkValue jsFunction_isCPUProfilerRunning(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(Bun__isCPUProfilerRunning());
}

LkValue jsFunction_setCPUSamplingInterval(JSContext *ctx, LkCallFrame *frame)
{
    double interval = 0;
    JSValueConst value = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    if (!JS_IsNumber(value)) {
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_ARG_TYPE", "The \"interval\" argument must be of type number"));
        return LK_EMPTY;
    }
    JS_ToFloat64(ctx, &interval, value);
    if (!(interval >= 1 && interval <= INT32_MAX) || interval != (int)interval) {
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_OUT_OF_RANGE", "The value of \"interval\" is out of range. It must be an integer >= 1"));
        return LK_EMPTY;
    }
    Bun__setSamplingInterval(interval);
    return LK_UNDEFINED;
}

/// The reports of the sampling profiler that `bun:jsc` returns as text.
static void profiler_write_top(ProfilerReport *report, const ProfilerLog *log, DynBuf *out, bool is_by_line)
{
    ProfilerState *state = report->state;
    ProfilerStrings names = { 0 };
    uint64_t *counts = NULL;
    size_t capacity = 0;
    for (size_t i = 0; i < log->count; i++) {
        if (!log->samples[i].depth)
            continue;
        const ProfilerFrame *top = &log->frames[log->samples[i].first];
        const ProfilerFunction *function = &state->functions[top->function];
        const char *name = state->names.items[function->name];
        DynBuf key;
        dbuf_init(&key);
        dbuf_putstr(&key, name[0] ? name : "(anonymous)");
        dbuf_putc(&key, ':');
        if (is_by_line)
            profiler_put_location(&key, report, top);
        else {
            ProfilerFrame defined = { top->function, function->line, function->column };
            profiler_put_location(&key, report, &defined);
        }
        size_t before = names.count;
        uint32_t id = profiler_intern(&names, profiler_text(&key));
        dbuf_free(&key);
        counts = profiler_grow(counts, &capacity, names.count, sizeof(*counts));
        if (id == before)
            counts[id] = 0;
        counts[id]++;
    }
    ProfilerSorted *sorted = profiler_allocate(names.count, sizeof(*sorted));
    for (size_t i = 0; i < names.count; i++)
        sorted[i] = (ProfilerSorted){ counts[i], i };
    qsort(sorted, names.count, sizeof(*sorted), profiler_compare_sorted);
    dbuf_printf(out, "\n\nSampling rate: %f microseconds. Total samples: %zu\n", log->interval_ns / 1000.0, log->count);
    dbuf_putstr(out, is_by_line ? "Hottest lines as <numSamples  'functionName:location'>\n" : "Top functions as <numSamples  'functionName:location'>\n");
    for (size_t i = 0; i < names.count && i < 40; i++)
        dbuf_printf(out, "%6" PRIu64 "    '%s'\n", sorted[i].value, names.items[sorted[i].index]);
    free(sorted);
    free(counts);
    profiler_strings_free(&names);
}

static void profiler_write_functions(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    profiler_write_top(report, log, out, false);
}

static void profiler_write_lines(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    profiler_write_top(report, log, out, true);
}

static void profiler_write_report(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    profiler_write_top(report, log, out, false);
    profiler_write_top(report, log, out, true);
}

void Bun__SamplingProfiler__report(JSRuntime *rt, BunString *out)
{
    if (!profiler_state(rt)->logs[PROFILER_JSC_LOG].interval_ns)
        return;
    profiler_report_string(rt, PROFILER_JSC_LOG, profiler_write_report, out);
}

/// `{ interval, traces, sources }` of `samplingProfilerStackTraces`, innermost frame first.
static void profiler_write_traces(ProfilerReport *report, const ProfilerLog *log, DynBuf *out)
{
    ProfilerState *state = report->state;
    ProfilerStrings sources = { 0 };
    profiler_intern(&sources, "");
    dbuf_printf(out, "{\"interval\":%.9g,\"traces\":[", log->interval_ns / 1e9);
    bool has_trace = false;
    for (size_t i = 0; i < log->count; i++) {
        const ProfilerSample *sample = &log->samples[i];
        if (!sample->depth)
            continue;
        dbuf_printf(out, "%s{\"timestamp\":%.9f,\"frames\":[", has_trace ? "," : "", sample->time_ns / 1e9);
        has_trace = true;
        for (size_t j = 0; j < sample->depth; j++) {
            const ProfilerFrame *frame = &log->frames[sample->first + j];
            const ProfilerFunction *function = &state->functions[frame->function];
            ProfilerPlace place = { 0 };
            if (!function->is_native)
                place = profiler_place(report, frame->function, frame->line, frame->column);
            const char *url = report->strings.items[place.url];
            uint32_t source = url[0] ? profiler_intern(&sources, url) : 0;
            dbuf_printf(out, "%s{\"sourceID\":%" PRIu32 ",\"name\":%" PRIu32, j ? "," : "", source, frame->function);
            dbuf_putstr(out, ",\"location\":");
            DynBuf location;
            dbuf_init(&location);
            profiler_put_location(&location, report, frame);
            profiler_put_json_text(out, profiler_text(&location));
            dbuf_free(&location);
            if (source) {
                dbuf_putstr(out, ",\"sourceURL\":");
                profiler_put_json_text(out, url);
            }
            dbuf_printf(out, ",\"line\":%u,\"column\":%u,\"category\":\"%s\",\"flags\":0}", place.line > 0 ? (unsigned)place.line : UINT32_MAX,
                place.line > 0 ? (unsigned)place.column : UINT32_MAX, function->is_native ? "Host" : "Interpreter");
        }
        dbuf_putstr(out, "]}");
    }
    dbuf_putstr(out, "],\"sources\":[");
    for (size_t i = 1; i < sources.count; i++) {
        dbuf_printf(out, "%s{\"sourceID\":%zu,\"url\":", i > 1 ? "," : "", i);
        profiler_put_json_text(out, sources.items[i]);
        dbuf_putc(out, '}');
    }
    dbuf_putstr(out, "]}");
    profiler_strings_free(&sources);
}

/// `profiler_write_traces` writes the number of a function where its name belongs. One string then stands for the name in
/// every frame of it: the names of all frames together may be longer than a string can be.
static bool profiler_name_frames(JSContext *ctx, const ProfilerState *state, JSValueConst result)
{
    size_t function_count = state->function_count;
    JSValue *names = profiler_allocate(function_count, sizeof(*names));
    for (size_t i = 0; i < function_count; i++)
        names[i] = JS_UNDEFINED;
    JSValue traces = JS_GetPropertyStr(ctx, result, "traces");
    int64_t trace_count = 0;
    bool is_done = !JS_IsException(traces) && JS_GetLength(ctx, traces, &trace_count) >= 0;
    for (int64_t i = 0; is_done && i < trace_count; i++) {
        JSValue trace = JS_GetPropertyInt64(ctx, traces, i);
        JSValue frames = JS_IsException(trace) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, trace, "frames");
        int64_t frame_count = 0;
        is_done = !JS_IsException(frames) && JS_GetLength(ctx, frames, &frame_count) >= 0;
        for (int64_t j = 0; is_done && j < frame_count; j++) {
            JSValue frame = JS_GetPropertyInt64(ctx, frames, j);
            JSValue number = JS_IsException(frame) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, frame, "name");
            uint32_t function = 0;
            is_done = !JS_IsException(number) && JS_ToUint32(ctx, &function, number) >= 0 && function < function_count;
            if (is_done && JS_IsUndefined(names[function])) {
                DynBuf json;
                dbuf_init(&json);
                profiler_put_json_text(&json, state->names.items[state->functions[function].name]);
                const char *text = profiler_text(&json);
                names[function] = JS_ParseJSON(ctx, text, json.size, "<stack traces>");
                dbuf_free(&json);
                is_done = !JS_IsException(names[function]);
            }
            is_done = is_done && JS_SetPropertyStr(ctx, frame, "name", JS_DupValue(ctx, names[function])) >= 0;
            JS_FreeValue(ctx, number);
            JS_FreeValue(ctx, frame);
        }
        JS_FreeValue(ctx, frames);
        JS_FreeValue(ctx, trace);
    }
    JS_FreeValue(ctx, traces);
    for (size_t i = 0; i < function_count; i++)
        JS_FreeValue(ctx, names[i]);
    free(names);
    return is_done;
}

/// A string or a parsed object of one report of the sampling profiler. Failure is `JS_EXCEPTION`.
static JSValue profiler_report_value(JSContext *ctx, void (*write)(ProfilerReport *, const ProfilerLog *, DynBuf *), bool is_json)
{
    ProfilerReport report = { .ctx = ctx, .state = profiler_state(ctx->rt) };
    profiler_intern(&report.strings, "");
    DynBuf out;
    dbuf_init(&out);
    write(&report, &report.state->logs[PROFILER_JSC_LOG], &out);
    const char *text = profiler_text(&out);
    JSValue result = is_json ? JS_ParseJSON(ctx, text, out.size, "<stack traces>") : JS_NewStringLen(ctx, text, out.size);
    dbuf_free(&out);
    if (is_json && !JS_IsException(result) && !profiler_name_frames(ctx, report.state, result)) {
        JS_FreeValue(ctx, result);
        result = JS_EXCEPTION;
    }
    profiler_report_free(&report);
    return result;
}

LkValue lk_profiler_start_sampling(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst directory = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    JSValueConst interval = frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED;
    if (JS_IsString(directory)) {
        size_t length;
        const char *path = JS_ToCStringLen(ctx, &length, directory);
        if (!path)
            return LK_EMPTY;
        if (strlen(path) != length) {
            JS_FreeCString(ctx, path);
            JS_ThrowTypeError(ctx, "directory must not contain null bytes");
            return LK_EMPTY;
        }
        if (length) {
            if (!Bun__mkdirp(ctx, path)) {
                JS_FreeCString(ctx, path);
                JS_ThrowTypeError(ctx, "directory couldn't be created");
                return LK_EMPTY;
            }
            BunString text = lk_to_bun(ctx, directory);
            Bun__VirtualMachine__setSamplingProfilerDirectory(lk_context(ctx)->bun_vm, &text);
            if (text.tag == LK_BUN_STRING_IMPL)
                lk_impl_deref(text.impl.wtf);
        }
        JS_FreeCString(ctx, path);
    }
    uint64_t earlier_ns = profiler_state(ctx->rt)->logs[PROFILER_JSC_LOG].interval_ns;
    uint32_t interval_us = earlier_ns ? earlier_ns / 1000 : PROFILER_DEFAULT_INTERVAL_US;
    if (JS_IsNumber(interval) && JS_ToUint32(ctx, &interval_us, interval) < 0)
        return LK_EMPTY;
    profiler_log_start(ctx->rt, PROFILER_JSC_LOG, interval_us);
    return LK_UNDEFINED;
}

/// `BUN_JSC_useSamplingProfiler`: the thread samples from its start. With a directory the report is written into it when
/// the thread's work ends.
void lk_profiler_sample_from_start(JSContext *ctx, const char *directory, uint32_t interval_us)
{
    if (directory && *directory) {
        DynBuf path = { .buf = (uint8_t *)directory, .size = strlen(directory) };
        BunString text = profiler_bun_string_utf8(ctx, &path);
        Bun__VirtualMachine__setSamplingProfilerDirectory(lk_context(ctx)->bun_vm, &text);
        if (text.tag == LK_BUN_STRING_IMPL)
            lk_impl_deref(text.impl.wtf);
    }
    profiler_log_start(ctx->rt, PROFILER_JSC_LOG, interval_us ? interval_us : PROFILER_DEFAULT_INTERVAL_US);
}

LkValue lk_profiler_stack_traces(JSContext *ctx, LkCallFrame *frame)
{
    ProfilerLog *log = &profiler_state(ctx->rt)->logs[PROFILER_JSC_LOG];
    if (!log->interval_ns) {
        JS_ThrowPlainError(ctx, "Sampling profiler was never started");
        return LK_EMPTY;
    }
    JSValue result = profiler_report_value(ctx, profiler_write_traces, true);
    profiler_log_clear(log);
    return lk_own(ctx, result);
}

/// `{ functions, bytecodes, stackTraces }` of the samples so far, and the end of this sampling. quickjs-ng has no tiers
/// of compiled code: `bytecodes` counts lines.
static LkValue profiler_finish_profile(JSContext *ctx)
{
    static const struct {
        const char *name;
        void (*write)(ProfilerReport *, const ProfilerLog *, DynBuf *);
        bool is_json;
    } parts[] = {
        { "functions", profiler_write_functions, false },
        { "bytecodes", profiler_write_lines, false },
        { "stackTraces", profiler_write_traces, true },
    };
    LkValue result = lk_own(ctx, JS_NewObject(ctx));
    for (size_t i = 0; i < countof(parts) && result != LK_EMPTY; i++) {
        JSValue part = profiler_report_value(ctx, parts[i].write, parts[i].is_json);
        if (JS_IsException(part) || JS_DefinePropertyValueStr(ctx, lk_decode(result), parts[i].name, part, JS_PROP_C_W_E) < 0)
            result = LK_EMPTY;
    }
    profiler_log_stop(ctx->rt, PROFILER_JSC_LOG);
    return result;
}

static LkValue profiler_on_profiled(JSContext *ctx, LkCallFrame *frame)
{
    return profiler_finish_profile(ctx);
}

static LkValue profiler_on_profile_failed(JSContext *ctx, LkCallFrame *frame)
{
    profiler_log_stop(ctx->rt, PROFILER_JSC_LOG);
    JS_Throw(ctx, js_dup(frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED));
    return LK_EMPTY;
}

/// The promise of the report that comes after `promise` settles.
static LkValue profiler_after(JSContext *ctx, JSValueConst promise)
{
    JSValue capability[2];
    LkValue result = lk_own(ctx, JS_NewPromiseCapability(ctx, capability));
    if (result == LK_EMPTY)
        return LK_EMPTY;
    JSValue handlers[2] = {
        lk_new_host_function(ctx, "resolve", 0, profiler_on_profiled, false),
        lk_new_host_function(ctx, "reject", 0, profiler_on_profile_failed, false),
    };
    bool is_attached = !JS_IsException(handlers[0]) && !JS_IsException(handlers[1])
        && perform_promise_then(ctx, promise, vc(handlers), vc(capability)) >= 0;
    for (int i = 0; i < 2; i++) {
        JS_FreeValue(ctx, handlers[i]);
        JS_FreeValue(ctx, capability[i]);
    }
    return is_attached ? result : LK_EMPTY;
}

LkValue lk_profiler_profile(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst function = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    if (!JS_IsFunction(ctx, function)) {
        JS_ThrowTypeError(ctx, "First argument must be a function.");
        return LK_EMPTY;
    }
    uint32_t interval_us = PROFILER_DEFAULT_INTERVAL_US;
    if (frame->argc > 1 && JS_IsNumber(lk_decode(frame->argv[1])) && JS_ToUint32(ctx, &interval_us, lk_decode(frame->argv[1])) < 0)
        return LK_EMPTY;
    int count = frame->argc > 2 ? frame->argc - 2 : 0;
    JSValue *arguments = js_malloc(ctx, sizeof(*arguments) * (count + 1));
    if (!arguments)
        return LK_EMPTY;
    for (int i = 0; i < count; i++)
        arguments[i] = lk_decode(frame->argv[i + 2]);
    profiler_log_start(ctx->rt, PROFILER_JSC_LOG, interval_us);
    LkValue returned = lk_own(ctx, JS_Call(ctx, function, JS_UNDEFINED, count, vc(arguments)));
    js_free(ctx, arguments);
    if (returned == LK_EMPTY) {
        profiler_log_stop(ctx->rt, PROFILER_JSC_LOG);
        return LK_EMPTY;
    }
    if (JS_IsPromise(lk_decode(returned)))
        return profiler_after(ctx, lk_decode(returned));
    return profiler_finish_profile(ctx);
}

LkValue lk_profiler_start_remote_debugger(JSContext *ctx, LkCallFrame *frame)
{
    if (Bun__codeGenerationFromStrings() == 2) {
        JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, "Code generation from strings disallowed for this context"));
        return LK_EMPTY;
    }
    JS_ThrowPlainError(ctx, "startRemoteDebugger is not available: this runtime has no debugger");
    return LK_EMPTY;
}

/// `node:v8`'s `GCProfiler` sees the collections that Bun starts, `gc()`, `Bun.gc()` and the timer, and those that the engine
/// starts by itself while it allocates. All of them are full ones: as in Bun, the capacity and the external memory of the end
/// count for the beginning too.
static void profiler_on_collection(JSRuntime *rt, bool is_done)
{
    ProfilerState *state = profiler_state(rt);
    ProfilerCollection *collection = &state->collection;
    if (!is_done) {
        collection->used_before = JSC__VM__heapSize(rt);
        state->collection_start_ns = js__hrtime_ns();
        return;
    }
    collection->cost_us = (js__hrtime_ns() - state->collection_start_ns) / 1000;
    collection->used_after = JSC__VM__heapSize(rt);
    collection->capacity = JSC__VM__heapCapacity(rt);
    collection->external = JSC__VM__extraMemorySize(rt);
    for (size_t i = 0; i < state->session_count; i++) {
        ProfilerSession *session = &state->sessions[i];
        session->items = profiler_grow(session->items, &session->capacity, session->count + 1, sizeof(*session->items));
        session->items[session->count++] = *collection;
    }
}

static LkValue profiler_start_gc(JSContext *ctx, LkCallFrame *frame)
{
    ProfilerState *state = profiler_state(ctx->rt);
    state->sessions = profiler_grow(state->sessions, &state->session_capacity, state->session_count + 1, sizeof(*state->sessions));
    state->sessions[state->session_count++] = (ProfilerSession){ .id = ++state->last_session };
    lk_collection_observer = profiler_on_collection;
    JS_SetCollectionHook(ctx->rt, profiler_on_collection);
    return lk_own(ctx, JS_NewUint32(ctx, state->last_session));
}

/// Takes the session out of the list. False if there is none with this id.
static bool profiler_take_session(JSContext *ctx, LkCallFrame *frame, ProfilerSession *session)
{
    ProfilerState *state = profiler_state(ctx->rt);
    uint32_t id = 0;
    if (frame->argc && JS_ToUint32(ctx, &id, lk_decode(frame->argv[0])) < 0)
        return false;
    for (size_t i = 0; i < state->session_count; i++) {
        if (state->sessions[i].id != id)
            continue;
        *session = state->sessions[i];
        state->sessions[i] = state->sessions[--state->session_count];
        if (!state->session_count) {
            lk_collection_observer = NULL;
            JS_SetCollectionHook(ctx->rt, NULL);
        }
        return true;
    }
    return false;
}

static LkValue profiler_discard_gc(JSContext *ctx, LkCallFrame *frame)
{
    ProfilerSession session;
    if (profiler_take_session(ctx, frame, &session))
        free(session.items);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue profiler_stop_gc(JSContext *ctx, LkCallFrame *frame)
{
    ProfilerSession session;
    if (!profiler_take_session(ctx, frame, &session))
        return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
    LkValue result = lk_own(ctx, JS_NewArray(ctx));
    for (size_t i = 0; i < session.count && result != LK_EMPTY; i++) {
        const ProfilerCollection *item = &session.items[i];
        const struct {
            const char *name;
            uint64_t value;
        } fields[] = {
            { "cost", item->cost_us },
            { "usedBefore", item->used_before },
            { "capacityBefore", item->capacity },
            { "externalBefore", item->external },
            { "usedAfter", item->used_after },
            { "capacityAfter", item->capacity },
            { "externalAfter", item->external },
        };
        JSValue entry = JS_NewObject(ctx);
        bool is_made = !JS_IsException(entry) && JS_DefinePropertyValueStr(ctx, entry, "isFullCollection", JS_TRUE, JS_PROP_C_W_E) >= 0;
        for (size_t j = 0; is_made && j < countof(fields); j++)
            is_made = JS_DefinePropertyValueStr(ctx, entry, fields[j].name, JS_NewInt64(ctx, fields[j].value), JS_PROP_C_W_E) >= 0;
        if (!is_made) {
            JS_FreeValue(ctx, entry);
            result = LK_EMPTY;
        } else if (JS_DefinePropertyValueUint32(ctx, lk_decode(result), i, entry, JS_PROP_C_W_E) < 0)
            result = LK_EMPTY;
    }
    free(session.items);
    return result;
}

LkValue createNodeV8Binding(JSContext *ctx)
{
    static const struct {
        const char *name;
        int length;
        LkHostFunction *function;
    } functions[] = {
        { "startGCProfiler", 0, profiler_start_gc },
        { "stopGCProfiler", 1, profiler_stop_gc },
        { "discardGCProfiler", 1, profiler_discard_gc },
    };
    LkValue binding = lk_own(ctx, JS_NewObjectProto(ctx, JS_NULL));
    for (size_t i = 0; i < countof(functions) && binding != LK_EMPTY; i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, functions[i].length, functions[i].function, false);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, lk_decode(binding), functions[i].name, function, JS_PROP_C_W_E) < 0)
            return LK_EMPTY;
    }
    return binding;
}
