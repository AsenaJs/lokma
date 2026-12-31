/// The functions of quickjs.h about the runtime, the realm and memory, and what the shared half asks for beside them. engine.c includes this file behind the shared half, so it may call its functions.
/// Behaviour from today's core/runtime.c, core/contexts.c and core/memory.c.
#include "JSGlobalObject.h"
#include "JSOrderedHashTable.h"

static bool withinMemoryLimit(JSRuntime *rt, size_t more)
{
    const JSMallocState *s = &rt->malloc_state;
    return !s->malloc_limit || more <= s->malloc_limit && s->malloc_size <= s->malloc_limit - more;
}

static void countMemory(JSRuntime *rt, const void *memory)
{
    rt->malloc_state.malloc_count++;
    rt->malloc_state.malloc_size += rt->mf.js_malloc_usable_size(memory);
}

void *js_malloc_rt(JSRuntime *rt, size_t size)
{
    void *memory = withinMemoryLimit(rt, size) ? rt->mf.js_malloc(rt->malloc_state.opaque, size ? size : 1) : NULL;
    if (memory)
        countMemory(rt, memory);
    return memory;
}

void *js_calloc_rt(JSRuntime *rt, size_t count, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes) || !withinMemoryLimit(rt, bytes))
        return NULL;
    void *memory = rt->mf.js_calloc(rt->malloc_state.opaque, 1, bytes ? bytes : 1);
    if (memory)
        countMemory(rt, memory);
    return memory;
}

void js_free_rt(JSRuntime *rt, void *memory)
{
    if (!memory)
        return;
    if (rt->free_hook)
        rt->free_hook(rt, memory);
    rt->malloc_state.malloc_count--;
    rt->malloc_state.malloc_size -= rt->mf.js_malloc_usable_size(memory);
    rt->mf.js_free(rt->malloc_state.opaque, memory);
}

void *js_realloc_rt(JSRuntime *rt, void *memory, size_t size)
{
    if (!memory)
        return size ? js_malloc_rt(rt, size) : NULL;
    if (!size) {
        js_free_rt(rt, memory);
        return NULL;
    }
    size_t old = rt->mf.js_malloc_usable_size(memory);
    if (size > old && !withinMemoryLimit(rt, size - old))
        return NULL;
    void *moved = rt->mf.js_realloc(rt->malloc_state.opaque, memory, size);
    if (moved)
        rt->malloc_state.malloc_size += rt->mf.js_malloc_usable_size(moved) - old;
    return moved;
}

static void js_free_block(JSRuntime *rt, void *memory) { js_free_rt(rt, memory); }

size_t js_malloc_usable_size_rt(JSRuntime *rt, const void *memory) { return memory ? rt->mf.js_malloc_usable_size(memory) : 0; }

void Heap_setLimit(VM *vm, size_t limit);
/// The heap and the memory of malloc have the limit each for itself. 0 and SIZE_MAX: none.
void JS_SetMemoryLimit(JSRuntime *rt, size_t limit)
{
    rt->malloc_state.malloc_limit = limit;
    Heap_setLimit(rt, limit == SIZE_MAX ? 0 : limit);
}

/// A count is a protection: a value that C holds is a root as often as C holds it.
static JSValue js_dup(JSValueConst v)
{
    if (JSValue_isCell(v))
        Heap_protectCell(HeapCell_vm(JSValue_asCell(v)), JSValue_asCell(v));
    return v;
}
void JS_FreeValueRT(JSRuntime *rt, JSValue v) { Heap_unprotect(rt, v); }

static void setStackLimit(JSRuntime *rt, uintptr_t top)
{
    uintptr_t limit = rt->maxStackSize && rt->maxStackSize < top ? top - rt->maxStackSize : 0;
    rt->fields.stackLimit = (void *)limit;
    VMTraps_setSoftStackLimit(rt, (void *)limit);
}
void JS_UpdateStackTop(JSRuntime *rt)
{
    rt->stackTop = (uintptr_t)__builtin_frame_address(0);
    setStackLimit(rt, rt->stackTop);
}
void JS_SetMaxStackSize(JSRuntime *rt, size_t size)
{
    rt->maxStackSize = size;
    setStackLimit(rt, rt->stackTop);
}
/// VM::isSafeToRecurse, turned round.
static bool js_check_stack_overflow(JSRuntime *rt, size_t more) { return (uintptr_t)__builtin_frame_address(0) - more < (uintptr_t)rt->fields.softStackLimit; }
static bool js_check_native_recursion(JSRuntime *rt, size_t more)
{
    return (uintptr_t)__builtin_frame_address(0) - more + JS_STACK_KEPT_FOR_THE_HOST < (uintptr_t)rt->fields.softStackLimit;
}

JSRuntime *JS_NewRuntime3(const JSRuntimeOptions *options)
{
    if (options && options->version != JS_RUNTIME_OPTIONS_VERSION)
        return NULL;
    JSRuntime *rt = VM_create(HeapType_Small);
    rt->mf = options && options->malloc_functions ? *options->malloc_functions : def_malloc_funcs;
    if (!rt->mf.js_malloc_usable_size)
        rt->mf.js_malloc_usable_size = js_malloc_usable_size_unknown;
    if (options) {
        rt->malloc_state.opaque = options->malloc_opaque;
        rt->random_bytes = options->random_bytes;
        rt->random_opaque = options->random_opaque;
        rt->realtime_clock = options->realtime_clock;
        rt->monotonic_clock = options->monotonic_clock;
        rt->timezone_offset = options->timezone_offset;
        rt->clock_opaque = options->clock_opaque;
    }
    rt->js_class_id_alloc = JS_CLASS_INIT_COUNT;
    rt->maxStackSize = JS_DEFAULT_STACK_SIZE;
    JS_UpdateStackTop(rt);
    if (js_random_bytes(rt, rt->hash_key, sizeof rt->hash_key) || JS_InitAtoms(rt)) {
        JS_FreeRuntime(rt);
        return NULL;
    }
    if (Options.useJIT)
        JITThunks_initialize(rt);
    VMTraps_initializeSignals();
    return rt;
}

void JS_FreeRuntime(JSRuntime *rt)
{
    struct list_head *each, *next;
    JITWorklist_cancelAllPlansForVM(rt);
    for (int i = 0; i < rt->counted_count; i++)
        js_free_counted_script(rt, rt->counted[i]);
    js_free_rt(rt, rt->counted);
    rt->in_free = true;
    list_for_each_safe(each, next, &rt->job_list) {
        JSJobEntry *job = list_entry(each, JSJobEntry, link);
        JSContext *ctx = job->ctx;
        list_del(&job->link);
        js_free_job(rt, job);
        JS_FreeContext(ctx);
    }
    while (rt->finalizers) {
        JSRuntimeFinalizerState *f = rt->finalizers;
        rt->finalizers = f->next;
        if (f->finalizer)
            f->finalizer(rt, f->arg);
        js_free_rt(rt, f);
    }
    VM_destroy(rt);
}

JSContext *JS_NewContextRaw(JSRuntime *rt)
{
    uint32_t count = rt->out_of_memory_count;
    JSContext *ctx = JSGlobalObject_create(rt);
    if (!rt->orderedHashTableDeletedValue)
        rt->orderedHashTableDeletedValue = JSOrderedHashTable_createDeletedValue(ctx);
    uint32_t seed;
    if (js_random_bytes(rt, &seed, sizeof seed)) {
        JS_FreeContext(ctx);
        return NULL;
    }
    js_random_set_seed(ctx, seed);
    ctx->error_stack_trace_limit = js_int32(10);
    if (JS_AddIntrinsicBasicObjects(ctx) || js_made_all(ctx, count))
        return js_abandon_context(ctx, count);
    Structure *StructureCache_emptyObjectStructureForPrototype(JSGlobalObject *, JSObject *, uint32_t, bool, FunctionExecutable *);
    ctx->nullPrototypeObjectStructure = StructureCache_emptyObjectStructureForPrototype(ctx, NULL, defaultInlineCapacity, false, NULL);
    JSGlobalObject_initializeArrayStructures(rt, ctx, (JSObject *)JSValue_asCell(ctx->class_proto[JS_CLASS_ARRAY]), JSArray_typeInfo, &JSArray_info);
    return ctx;
}
JSContext *JS_DupContext(JSContext *ctx)
{
    Heap_protectCell(ctx->rt, &ctx->object.cell);
    return ctx;
}
void JS_FreeContext(JSContext *ctx) { Heap_unprotectCell(ctx->rt, &ctx->object.cell); }

JSValue JS_GetClassProto(JSContext *ctx, JSClassID id) { return js_dup(ctx->class_proto[id]); }
void JS_SetClassProto(JSContext *ctx, JSClassID id, JSValue proto)
{
    ctx->class_proto[id] = proto;
    Heap_unprotect(ctx->rt, proto);
}

bool JS_HasException(JSContext *ctx) { return ctx->rt->fields.exception; }

bool JS_IsRegisteredClass(JSRuntime *rt, JSClassID id) { return ClassTable_entry(&rt->classes, id); }

/// The class keeps the text of its definition, or that of its name if the library gives only an atom; the name as an atom is made by whoever asks for one. Every realm gets a place for the prototype.
static int JS_NewClass1(JSRuntime *rt, JSClassID id, const JSClassDef *definition, JSAtom name)
{
    uint32_t before = rt->classes.size;
    char text[64];
    JSClassDef named = *definition;
    if (!named.class_name) {
        StringView letters = StringImpl_view(JSAtom_impl(rt, name));
        RELEASE_ASSERT(letters.is8Bit && letters.length < sizeof text);
        memcpy(text, letters.data, letters.length);
        text[letters.length] = 0;
        named.class_name = text;
        definition = &named;
    }
    if (ClassTable_newClass(&rt->classes, id, definition) < 0)
        return -1;
    if (rt->classes.size == before)
        return 0;
    JSGlobalObject_growClassPrototypes(rt);
    return 0;
}
