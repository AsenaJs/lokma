#include "../lokma.h"

size_t JSC__VM__runGC(JSRuntime *rt, bool sync);
LkValue *lk_strong_values(JSRuntime *rt, size_t *count);
extern size_t Bun__Feature__heap_snapshot;

LkValue lk_heap_snapshot(JSContext *ctx, LkCallFrame *frame);

typedef struct HeapSnapshotNode {
    JSGCObjectHeader *cell;
    int inner_references;
    int stack_references;
    bool is_strong;
    /// Of a realm's global object: the number of the realm's context.
    uint32_t context;
} HeapSnapshotNode;

typedef struct HeapSnapshotEdge {
    uint32_t from;
    uint32_t to;
} HeapSnapshotEdge;

/// A property of an object whose value is a string. Strings are no cells of the collector, `to` numbers them after the
/// cells, one number for each string however many properties hold it.
typedef struct HeapSnapshotString {
    const void *string;
    size_t size;
    uint32_t from;
    uint32_t to;
    JSAtom name;
} HeapSnapshotString;

/// The heap as the collector walks it. Node 0 is `<root>`, `table` finds the number of a cell.
typedef struct HeapSnapshot {
    HeapSnapshotNode *nodes;
    uint32_t count;
    uint32_t *table;
    size_t mask;
    HeapSnapshotEdge *edges;
    size_t edge_count;
    size_t edge_capacity;
    uint32_t from;
    HeapSnapshotString *strings;
    uint32_t string_edge_count;
    uint32_t string_count;
} HeapSnapshot;

typedef struct HeapSnapshotState {
    HeapSnapshot *current;
    size_t kept;
} HeapSnapshotState;

static const LkStateOps heap_snapshot_state_ops = { .size = sizeof(HeapSnapshotState) };

static void *heap_snapshot_allocate(size_t count, size_t size)
{
    void *memory = calloc(count, size);
    if (!memory)
        abort();
    return memory;
}

static uint32_t *heap_snapshot_place(const HeapSnapshot *heap, const JSGCObjectHeader *cell)
{
    size_t i = ((uintptr_t)cell >> 4) * 0x9e3779b97f4a7c15ull >> 32 & heap->mask;
    while (heap->table[i] && heap->nodes[heap->table[i]].cell != cell)
        i = (i + 1) & heap->mask;
    return &heap->table[i];
}

static void heap_snapshot_add_edge(JSRuntime *rt, JSGCObjectHeader *cell)
{
    HeapSnapshot *heap = ((HeapSnapshotState *)lk_runtime_state(rt, LK_UNIT_HEAP_SNAPSHOT, &heap_snapshot_state_ops))->current;
    uint32_t to = *heap_snapshot_place(heap, cell);
    if (!to)
        return;
    if (heap->edge_count == heap->edge_capacity) {
        heap->edge_capacity = heap->edge_capacity ? heap->edge_capacity * 2 : 1024;
        heap->edges = realloc(heap->edges, heap->edge_capacity * sizeof(*heap->edges));
        if (!heap->edges)
            abort();
    }
    heap->edges[heap->edge_count++] = (HeapSnapshotEdge){ heap->from, to };
    heap->nodes[to].inner_references++;
}

static void heap_snapshot_count_on_stack(HeapSnapshot *heap, const JSValue *values, int count)
{
    for (int i = 0; i < count; i++) {
        if (JS_VALUE_GET_TAG(values[i]) != JS_TAG_OBJECT)
            continue;
        uint32_t at = *heap_snapshot_place(heap, JS_VALUE_GET_PTR(values[i]));
        if (at)
            heap->nodes[at].stack_references++;
    }
}

/// The arguments and variables of the functions that run. JavaScriptCore's snapshot does not list what the stack alone holds
/// as a root.
static void heap_snapshot_walk_stack(JSRuntime *rt, HeapSnapshot *heap)
{
    for (JSWalk walk = js_walk_begin(rt); walk.frame; js_walk_next(&walk)) {
        const JSValue *values;
        for (int variables = 0; walk.code && variables < 2; variables++) {
            int count = js_walk_values(&walk, variables, &values);
            heap_snapshot_count_on_stack(heap, values, count);
        }
    }
}

static int heap_snapshot_compare_strings(const void *left, const void *right)
{
    uintptr_t a = (uintptr_t)((const HeapSnapshotString *)left)->string, b = (uintptr_t)((const HeapSnapshotString *)right)->string;
    return (a > b) - (a < b);
}

/// What the engine holds for a string itself: a slice and a rope refer to the characters of others.
static size_t heap_snapshot_string_size(JSValueConst value)
{
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE)
        return sizeof(JSStringRope);
    const JSString *string = JS_VALUE_GET_STRING(value);
    size_t characters = ((size_t)js_text_length(string) << js_text_is_wide(string)) + !js_text_is_wide(string);
    switch (string->kind) {
    case JS_STRING_KIND_SLICE:
        return sizeof(JSString) + sizeof(JSStringSlice);
    case JS_STRING_KIND_INDIRECT:
        return sizeof(JSString) + sizeof(void *) + characters;
    case JS_STRING_KIND_EXTERNAL:
        return sizeof(JSString) + sizeof(JSStringExternal) + characters;
    default:
        return sizeof(JSString) + characters;
    }
}

/// The string that a value of a string is. A rope that was made flat stands for the flat string that it holds.
static JSValueConst heap_snapshot_string(JSValueConst value)
{
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE) {
        const JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
        if (JS_VALUE_GET_TAG(rope->right) == JS_TAG_STRING && !js_text_length(JS_VALUE_GET_STRING(rope->right)))
            return rope->left;
    }
    return value;
}

static void heap_snapshot_walk_strings(JSRuntime *rt, HeapSnapshot *heap)
{
    size_t capacity = 0;
    for (uint32_t i = 1; i < heap->count; i++) {
        const JSObject *object = (const JSObject *)heap->nodes[i].cell;
        if (JS_GC_TYPE(heap->nodes[i].cell) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        const JSShape *shape = object->shape;
        const JSShapeProperty *properties = get_shape_prop((JSShape *)shape);
        for (int at = 0; at < shape->prop_count; at++) {
            JSAtom name = properties[at].atom;
            if (name == JS_ATOM_NULL || (properties[at].flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !JS_IsString(object->prop[at].u.value))
                continue;
            if (!__JS_AtomIsTaggedInt(name) && rt->atom_array[name]->atom_type != JS_ATOM_TYPE_STRING)
                continue;
            if (heap->string_edge_count == capacity) {
                capacity = capacity ? capacity * 2 : 1024;
                heap->strings = realloc(heap->strings, capacity * sizeof(*heap->strings));
                if (!heap->strings)
                    abort();
            }
            JSValueConst string = heap_snapshot_string(object->prop[at].u.value);
            heap->strings[heap->string_edge_count++] = (HeapSnapshotString){
                .string = JS_VALUE_GET_PTR(string), .size = heap_snapshot_string_size(string), .from = i, .name = name,
            };
        }
    }
    if (!heap->string_edge_count)
        return;
    qsort(heap->strings, heap->string_edge_count, sizeof(*heap->strings), heap_snapshot_compare_strings);
    for (uint32_t i = 0; i < heap->string_edge_count; i++) {
        if (!i || heap->strings[i].string != heap->strings[i - 1].string)
            heap->string_count++;
        heap->strings[i].to = heap->count + heap->string_count - 1;
    }
}

static void heap_snapshot_walk(JSRuntime *rt, HeapSnapshot *heap)
{
    struct list_head *el;
    size_t count = 1, capacity = 16;
    list_for_each(el, &rt->gc_obj_list)
        count++;
    while (capacity < count * 2)
        capacity *= 2;
    *heap = (HeapSnapshot){ .count = 1, .mask = capacity - 1 };
    heap->nodes = heap_snapshot_allocate(count, sizeof(*heap->nodes));
    heap->table = heap_snapshot_allocate(capacity, sizeof(*heap->table));
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *cell = list_entry(el, JSGCObjectHeader, link);
        *heap_snapshot_place(heap, cell) = heap->count;
        heap->nodes[heap->count++].cell = cell;
    }
    HeapSnapshotState *state = lk_runtime_state(rt, LK_UNIT_HEAP_SNAPSHOT, &heap_snapshot_state_ops);
    state->kept++;
    state->current = heap;
    rt->collections++;
    for (heap->from = 1; heap->from < heap->count; heap->from++)
        mark_children(rt, heap->nodes[heap->from].cell, heap_snapshot_add_edge);
    state->current = NULL;
    heap_snapshot_walk_stack(rt, heap);
    heap_snapshot_walk_strings(rt, heap);
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (lk_context(realm) && lk_context_host(realm) == realm && JS_IsObject(realm->global_obj))
            heap->nodes[*heap_snapshot_place(heap, JS_VALUE_GET_PTR(realm->global_obj))].context = *heap_snapshot_place(heap, &realm->header);
    }
    size_t strong_count;
    LkValue *values = lk_strong_values(rt, &strong_count);
    for (size_t i = 0; i < strong_count; i++)
        if (JS_IsObject(lk_decode(values[i])))
            heap->nodes[*heap_snapshot_place(heap, JS_VALUE_GET_PTR(lk_decode(values[i])))].is_strong = true;
    free(values);
}

static void heap_snapshot_free(JSRuntime *rt, HeapSnapshot *heap)
{
    free(heap->nodes);
    free(heap->table);
    free(heap->edges);
    free(heap->strings);
    ((HeapSnapshotState *)lk_runtime_state(rt, LK_UNIT_HEAP_SNAPSHOT, &heap_snapshot_state_ops))->kept--;
}

/// Whether a snapshot of this runtime was taken and not freed.
bool lk_heap_snapshot_is_kept(JSRuntime *rt)
{
    return ((HeapSnapshotState *)lk_runtime_state(rt, LK_UNIT_HEAP_SNAPSHOT, &heap_snapshot_state_ops))->kept > 0;
}

static size_t heap_snapshot_size(const JSGCObjectHeader *cell)
{
    switch (JS_GC_TYPE(cell)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        return sizeof(JSObject) + ((const JSObject *)cell)->shape->prop_size * sizeof(JSProperty);
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {
        const JSFunctionBytecode *code = (const JSFunctionBytecode *)cell;
        return sizeof(*code) + (js_is_unread(code) ? 0 : code->byte_code_len) + code->cpool_count * sizeof(JSValue) + js_parts_size(code->parts);
    }
    case JS_GC_OBJ_TYPE_SHAPE: {
        const JSShape *shape = (const JSShape *)cell;
        return get_shape_size(shape->prop_hash_mask + 1, shape->prop_size);
    }
    case JS_GC_OBJ_TYPE_VAR_REF:
        return sizeof(JSVarRef);
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        return sizeof(JSAsyncFunctionData);
    case JS_GC_OBJ_TYPE_KEY_SYMBOL:
        return sizeof(JSKeySymbol) + heap_snapshot_string_size(JS_MKPTR(JS_TAG_SYMBOL, ((const JSKeySymbol *)cell)->symbol));
    default:
        return sizeof(JSContext);
    }
}

enum {
    HEAP_SNAPSHOT_IS_INTERNAL = 1,
    HEAP_SNAPSHOT_IS_OBJECT_SUBTYPE = 2,
    HEAP_SNAPSHOT_KINDS = JS_GC_OBJ_TYPE_KEY_SYMBOL + 1,
};

/// The names of constructors that no class has.
typedef struct HeapSnapshotNames {
    JSAtom *atoms;
    uint32_t count;
    uint32_t capacity;
    uint32_t last;
} HeapSnapshotNames;

/// The name of the constructor that the prototypes of an object name, read without running anything.
static JSAtom heap_snapshot_constructor(JSContext *ctx, const JSObject *object)
{
    const JSObject *prototype = object->shape->proto;
    for (int depth = 0; prototype && depth < 32; depth++, prototype = prototype->shape->proto) {
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, (JSObject *)prototype, JS_ATOM_constructor);
        if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !JS_IsObject(property->u.value))
            continue;
        shape = find_own_property(&property, JS_VALUE_GET_OBJ(property->u.value), JS_ATOM_name);
        if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(property->u.value) != JS_TAG_STRING
            || JS_IsEmptyString(property->u.value))
            continue;
        JSAtom name = JS_ValueToAtom(ctx, property->u.value);
        if (name == JS_ATOM_NULL)
            JS_FreeValue(ctx, JS_GetException(ctx));
        return name;
    }
    return JS_ATOM_NULL;
}

static uint32_t heap_snapshot_named(JSContext *ctx, HeapSnapshotNames *names, JSAtom name)
{
    JSRuntime *rt = ctx->rt;
    uint32_t known = names->count;
    if (names->last < known && names->atoms[names->last] == name)
        known = names->last;
    for (uint32_t i = 0; known == names->count && i < names->count; i++)
        if (names->atoms[i] == name)
            known = i;
    if (known < names->count) {
        JS_FreeAtom(ctx, name);
        names->last = known;
        return HEAP_SNAPSHOT_KINDS + rt->class_count + 1 + known;
    }
    for (int i = 0; i < rt->class_count; i++) {
        if (rt->class_array[i].class_name != name)
            continue;
        JS_FreeAtom(ctx, name);
        return HEAP_SNAPSHOT_KINDS + i;
    }
    if (names->count == names->capacity) {
        names->capacity = names->capacity ? names->capacity * 2 : 64;
        names->atoms = realloc(names->atoms, names->capacity * sizeof(*names->atoms));
        if (!names->atoms)
            abort();
    }
    names->last = names->count;
    names->atoms[names->count] = name;
    return HEAP_SNAPSHOT_KINDS + rt->class_count + 1 + names->count++;
}

/// The classes that share a name share the number of the first. The kinds of cells that are no object come before them,
/// with `<root>` at the place of the objects, and the names of constructors after them: an ordinary object goes by its own.
static uint32_t heap_snapshot_class(JSContext *ctx, HeapSnapshotNames *names, const JSGCObjectHeader *cell)
{
    JSRuntime *rt = ctx->rt;
    if (JS_GC_TYPE(cell) != JS_GC_OBJ_TYPE_JS_OBJECT)
        return JS_GC_TYPE(cell);
    const JSObject *object = (const JSObject *)cell;
    if (js_class_of(object) == JS_CLASS_OBJECT) {
        JSAtom name = heap_snapshot_constructor(ctx, object);
        if (name != JS_ATOM_NULL)
            return heap_snapshot_named(ctx, names, name);
    }
    uint32_t first = 0;
    while (rt->class_array[first].class_name != rt->class_array[js_class_of(object)].class_name)
        first++;
    return HEAP_SNAPSHOT_KINDS + first;
}

static void *heap_snapshot_native(LkRuntime *runtime, const JSGCObjectHeader *cell)
{
    if (JS_GC_TYPE(cell) != JS_GC_OBJ_TYPE_JS_OBJECT)
        return NULL;
    const JSObject *object = (const JSObject *)cell;
    for (const LkClass *known = runtime->classes; known; known = known->next)
        if (known->id == js_class_of(object))
            return js_fields(object, opaque) ? ((LkInstance *)js_fields(object, opaque))->native : NULL;
    return NULL;
}

/// The name of a function, read without running anything.
static JSValueConst heap_snapshot_label(JSContext *ctx, JSGCObjectHeader *cell)
{
    if (JS_GC_TYPE(cell) != JS_GC_OBJ_TYPE_JS_OBJECT || !JS_IsFunction(ctx, JS_MKPTR(JS_TAG_OBJECT, cell)))
        return JS_UNDEFINED;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, (JSObject *)cell, JS_ATOM_name);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !JS_IsString(property->u.value))
        return JS_UNDEFINED;
    return property->u.value;
}

typedef struct HeapSnapshotList {
    JSValue *values;
    size_t count;
} HeapSnapshotList;

static HeapSnapshotList heap_snapshot_list(size_t capacity)
{
    return (HeapSnapshotList){ .values = heap_snapshot_allocate(capacity + 1, sizeof(JSValue)) };
}

static void heap_snapshot_push(HeapSnapshotList *list, JSValue value)
{
    list->values[list->count++] = value;
}

static bool heap_snapshot_put(JSContext *ctx, JSValueConst snapshot, const char *name, HeapSnapshotList *list)
{
    bool succeeded = true;
    for (size_t i = 0; i < list->count; i++)
        succeeded = succeeded && !JS_IsException(list->values[i]);
    JSValue array = JS_NewArrayFrom(ctx, list->count, list->values);
    free(list->values);
    if (!succeeded) {
        JS_FreeValue(ctx, array);
        return false;
    }
    return !JS_IsException(array) && JS_DefinePropertyValueStr(ctx, snapshot, name, array, JS_PROP_C_W_E) >= 0;
}

static JSValue heap_snapshot_address(JSContext *ctx, const void *pointer)
{
    char text[24];
    snprintf(text, sizeof(text), "0x%" PRIxPTR, (uintptr_t)pointer);
    return JS_NewString(ctx, text);
}

enum {
    HEAP_SNAPSHOT_LABEL_NONE,
    HEAP_SNAPSHOT_LABEL_STRONG,
    HEAP_SNAPSHOT_LABEL_NATIVE,
    HEAP_SNAPSHOT_LABEL_PROTECTED,
    HEAP_SNAPSHOT_LABEL_COUNT,
};

/// Whether something outside of the heap holds the cell.
static bool heap_snapshot_is_held(const HeapSnapshotNode *node)
{
    return JS_REF_COUNT(node->cell) > node->inner_references + (node->is_strong ? 0 : node->stack_references);
}

static bool heap_snapshot_describe(JSContext *ctx, const HeapSnapshot *heap, JSValueConst snapshot)
{
    static const char *const kinds[HEAP_SNAPSHOT_KINDS] = {
        [JS_GC_OBJ_TYPE_JS_OBJECT] = "<root>",
        [JS_GC_OBJ_TYPE_FUNCTION_BYTECODE] = "FunctionBytecode",
        [JS_GC_OBJ_TYPE_SHAPE] = "Shape",
        [JS_GC_OBJ_TYPE_VAR_REF] = "VarRef",
        [JS_GC_OBJ_TYPE_ASYNC_FUNCTION] = "AsyncFunctionState",
        [JS_GC_OBJ_TYPE_JS_CONTEXT] = "Context",
        [JS_GC_OBJ_TYPE_KEY_SYMBOL] = "Symbol",
    };
    static const char *const reasons[HEAP_SNAPSHOT_LABEL_COUNT] = { "", "StrongHandles", "NativeReferences", "ProtectedValues" };
    JSRuntime *rt = ctx->rt;
    uint32_t class_count = rt->class_count;
    size_t node_count = (size_t)heap->count + heap->string_count;
    HeapSnapshotList nodes = heap_snapshot_list(node_count * 7), labels = heap_snapshot_list(heap->count + HEAP_SNAPSHOT_LABEL_COUNT);
    HeapSnapshotList roots = heap_snapshot_list(heap->count * (size_t)3), edges = heap_snapshot_list((heap->edge_count + heap->count + heap->string_edge_count) * 4);
    HeapSnapshotNames constructors = { 0 };
    HeapSnapshotList edge_types = heap_snapshot_list(2), edge_names = heap_snapshot_list(heap->string_edge_count);
    for (int i = 0; i < HEAP_SNAPSHOT_LABEL_COUNT; i++)
        heap_snapshot_push(&labels, JS_NewString(ctx, reasons[i]));
    for (int i = 0; i < 5; i++)
        heap_snapshot_push(&nodes, js_int32(0));
    heap_snapshot_push(&nodes, heap_snapshot_address(ctx, NULL));
    heap_snapshot_push(&nodes, heap_snapshot_address(ctx, NULL));
    for (uint32_t i = 1; i < heap->count; i++) {
        const HeapSnapshotNode *node = &heap->nodes[i];
        uint32_t class_index = node->context ? HEAP_SNAPSHOT_KINDS + class_count : heap_snapshot_class(ctx, &constructors, node->cell);
        bool is_protected = node->context && heap_snapshot_is_held(&heap->nodes[node->context]);
        JSValueConst label = heap_snapshot_label(ctx, node->cell);
        bool is_object = class_index >= HEAP_SNAPSHOT_KINDS;
        bool is_plain = is_object && ((const JSObject *)node->cell)->class_id == JS_CLASS_OBJECT;
        heap_snapshot_push(&nodes, js_int32(i));
        heap_snapshot_push(&nodes, JS_NewInt64(ctx, heap_snapshot_size(node->cell)));
        heap_snapshot_push(&nodes, js_int32(class_index));
        heap_snapshot_push(&nodes, js_int32(!is_object ? HEAP_SNAPSHOT_IS_INTERNAL : !is_plain ? HEAP_SNAPSHOT_IS_OBJECT_SUBTYPE : 0));
        heap_snapshot_push(&nodes, js_int32(JS_IsUndefined(label) ? HEAP_SNAPSHOT_LABEL_NONE : labels.count));
        heap_snapshot_push(&nodes, heap_snapshot_address(ctx, node->cell));
        heap_snapshot_push(&nodes, heap_snapshot_address(ctx, heap_snapshot_native(lk_runtime(ctx), node->cell)));
        if (!JS_IsUndefined(label))
            heap_snapshot_push(&labels, js_dup(label));
        if (!is_protected && !heap_snapshot_is_held(node))
            continue;
        heap_snapshot_push(&roots, js_int32(i));
        heap_snapshot_push(&roots, js_int32(is_protected ? HEAP_SNAPSHOT_LABEL_PROTECTED : node->is_strong ? HEAP_SNAPSHOT_LABEL_STRONG : HEAP_SNAPSHOT_LABEL_NATIVE));
        heap_snapshot_push(&roots, js_int32(HEAP_SNAPSHOT_LABEL_NONE));
        heap_snapshot_push(&edges, js_int32(0));
        heap_snapshot_push(&edges, js_int32(i));
        heap_snapshot_push(&edges, js_int32(0));
        heap_snapshot_push(&edges, js_int32(0));
    }
    for (size_t i = 0; i < heap->edge_count; i++) {
        heap_snapshot_push(&edges, js_int32(heap->edges[i].from));
        heap_snapshot_push(&edges, js_int32(heap->edges[i].to));
        heap_snapshot_push(&edges, js_int32(0));
        heap_snapshot_push(&edges, js_int32(0));
    }
    HeapSnapshotList classes = heap_snapshot_list(HEAP_SNAPSHOT_KINDS + (size_t)class_count + constructors.count + 2);
    for (uint32_t i = 0; i < heap->string_edge_count; i++) {
        const HeapSnapshotString *property = &heap->strings[i];
        if (!i || property->string != heap->strings[i - 1].string) {
            heap_snapshot_push(&nodes, js_int32(property->to));
            heap_snapshot_push(&nodes, JS_NewInt64(ctx, property->size));
            heap_snapshot_push(&nodes, js_int32(HEAP_SNAPSHOT_KINDS + class_count + 1 + constructors.count));
            heap_snapshot_push(&nodes, js_int32(0));
            heap_snapshot_push(&nodes, js_int32(HEAP_SNAPSHOT_LABEL_NONE));
            heap_snapshot_push(&nodes, heap_snapshot_address(ctx, property->string));
            heap_snapshot_push(&nodes, heap_snapshot_address(ctx, NULL));
        }
        heap_snapshot_push(&edges, js_int32(property->from));
        heap_snapshot_push(&edges, js_int32(property->to));
        heap_snapshot_push(&edges, js_int32(1));
        heap_snapshot_push(&edges, js_int32(i));
        heap_snapshot_push(&edge_names, JS_AtomToString(ctx, property->name));
    }
    for (int i = 0; i < HEAP_SNAPSHOT_KINDS; i++)
        heap_snapshot_push(&classes, JS_NewString(ctx, kinds[i]));
    for (uint32_t i = 0; i < class_count; i++)
        heap_snapshot_push(&classes, JS_AtomToString(ctx, rt->class_array[i].class_name));
    heap_snapshot_push(&classes, JS_NewString(ctx, "GlobalObject"));
    for (uint32_t i = 0; i < constructors.count; i++) {
        heap_snapshot_push(&classes, JS_AtomToString(ctx, constructors.atoms[i]));
        JS_FreeAtom(ctx, constructors.atoms[i]);
    }
    free(constructors.atoms);
    heap_snapshot_push(&classes, JS_NewString(ctx, "string"));
    heap_snapshot_push(&edge_types, JS_NewString(ctx, "Internal"));
    heap_snapshot_push(&edge_types, JS_NewString(ctx, "Property"));
    HeapSnapshotList *lists[] = { &nodes, &classes, &edges, &edge_types, &edge_names, &roots, &labels };
    static const char *const names[] = { "nodes", "nodeClassNames", "edges", "edgeTypes", "edgeNames", "roots", "labels" };
    bool succeeded = JS_DefinePropertyValueStr(ctx, snapshot, "version", js_int32(3), JS_PROP_C_W_E) >= 0;
    JSValue type = succeeded ? JS_NewString(ctx, "GCDebugging") : JS_EXCEPTION;
    succeeded = !JS_IsException(type) && JS_DefinePropertyValueStr(ctx, snapshot, "type", type, JS_PROP_C_W_E) >= 0;
    for (size_t i = 0; i < countof(lists); i++)
        succeeded = heap_snapshot_put(ctx, snapshot, names[i], lists[i]) && succeeded;
    return succeeded;
}

/// The heap in the form of JavaScriptCore's `GCDebugging` snapshot: `nodes` has <number, size, class, flags, label, cell,
/// native object>, `edges` <from, to, type, data>, `roots` <number, reason, 0>. A cell is a root when it has more
/// references than the heap holds, as for the collector: a `Strong`, a field of native code or a running function has the
/// others. The global object of a realm that native code holds is a protected value, as in JavaScriptCore. The numbers count
/// for one snapshot. The only edges with a name go from an object to a string that one of its properties holds.
LkValue lk_heap_snapshot(JSContext *ctx, LkCallFrame *frame)
{
    Bun__Feature__heap_snapshot += 1;
    JSC__VM__runGC(ctx->rt, true);
    LkValue snapshot = lk_own(ctx, JS_NewObject(ctx));
    if (snapshot == LK_EMPTY)
        return LK_EMPTY;
    HeapSnapshot heap;
    heap_snapshot_walk(ctx->rt, &heap);
    bool succeeded = heap_snapshot_describe(ctx, &heap, lk_decode(snapshot));
    heap_snapshot_free(ctx->rt, &heap);
    return succeeded ? snapshot : LK_EMPTY;
}
