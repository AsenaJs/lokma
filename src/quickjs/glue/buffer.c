#include "../bindgen.h"
#include "../webassembly_memory.h"

#ifndef _WIN32
#include <sys/mman.h>
#endif

LkValue JSBuffer__prototype(JSContext *ctx);
bool JSC__JSValue__canBeFreedWhilePinned(LkValue value);
void EncodedSlice__freeGlobal(const unsigned char *bytes, size_t length);
extern size_t Bun__stringSyntheticAllocationLimit;
JSValue json_parse(JSContext *ctx, JSValueConst value);

typedef void BufferRelease(void *bytes, void *context);

typedef struct BufferDescription {
    char *ptr;
    size_t len;
    size_t byte_len;
    int64_t _value;
    uint8_t cell_type;
    bool shared;
    bool resizable;
    bool pinned;
} BufferDescription;

typedef struct BufferSpan {
    const uint8_t *ptr;
    size_t len;
} BufferSpan;

typedef struct BufferRange {
    uint8_t *data;
    size_t length;
    bool out_of_bounds;
} BufferRange;

typedef struct BufferBacking {
    BufferRelease *release;
    void *context;
    void *bytes;
    size_t size;
} BufferBacking;

typedef struct BufferContents {
    BufferBacking *backing;
    uint8_t *shared;
    size_t length;
    int64_t max_length;
} BufferContents;

typedef struct BufferRetired {
    struct BufferRetired *next;
    JSReallocArrayBufferDataFunc *realloc_func;
    void *opaque;
    void *bytes;
} BufferRetired;

typedef struct BufferGuard {
    struct list_head link;
    JSReallocArrayBufferDataFunc *realloc_func;
    void *opaque;
    size_t size;
    size_t pins;
    bool orphaned;
    bool lent;
    BufferRetired *retired;
} BufferGuard;

typedef struct BufferPin {
    LkValue value;
    BufferGuard *guard;
    size_t count;
} BufferPin;

typedef struct BufferBlock {
    _Atomic(size_t) ref_count;
    size_t length;
    _Alignas(16) uint8_t bytes[];
} BufferBlock;

typedef struct BufferNative {
    struct list_head link;
    size_t ref_count;
    LkRuntime *runtime;
    LkValue wrapper;
    BufferBlock *block;
} BufferNative;

typedef struct BufferMapping {
    void *base;
    size_t length;
} BufferMapping;

typedef struct BufferState {
    BufferPin *pins;
    size_t pin_count;
    size_t pin_capacity;
    struct list_head guards;
    struct list_head natives;
    bool released;
} BufferState;

enum {
    BUFFER_TYPE_ARRAY_BUFFER = 50,
    BUFFER_TYPE_INT8 = 51,
    BUFFER_TYPE_UINT8 = 52,
    BUFFER_TYPE_DATA_VIEW = 63,
};

static const JSClassID buffer_class_of_type[] = {
    JS_CLASS_INT8_ARRAY,
    JS_CLASS_UINT8_ARRAY,
    JS_CLASS_UINT8C_ARRAY,
    JS_CLASS_INT16_ARRAY,
    JS_CLASS_UINT16_ARRAY,
    JS_CLASS_INT32_ARRAY,
    JS_CLASS_UINT32_ARRAY,
    JS_CLASS_FLOAT16_ARRAY,
    JS_CLASS_FLOAT32_ARRAY,
    JS_CLASS_FLOAT64_ARRAY,
    JS_CLASS_BIG_INT64_ARRAY,
    JS_CLASS_BIG_UINT64_ARRAY,
    JS_CLASS_DATAVIEW,
};

static const uint8_t buffer_type_of_class[] = {
    53, 51, 52, 54, 55, 56, 57, 61, 62, 58, 59, 60, 63,
};

static const uint8_t buffer_empty_byte[1];

static JSClassID buffer_class(uint8_t type)
{
    if (type < BUFFER_TYPE_INT8 || type > BUFFER_TYPE_DATA_VIEW)
        abort();
    return buffer_class_of_type[type - BUFFER_TYPE_INT8];
}

static size_t buffer_element_size(JSClassID class_id)
{
    return class_id == JS_CLASS_DATAVIEW ? 1 : (size_t)1 << typed_array_size_log2(class_id);
}

static JSValue buffer_throw_out_of_memory(JSContext *ctx)
{
    return JS_ThrowRangeError(ctx, "Out of memory");
}

static JSValue buffer_throw_coded(JSContext *ctx, bool range, const char *code, const char *message)
{
    JSValue error = range ? JS_NewRangeError(ctx, "%s", message) : JS_NewPlainError(ctx, "%s", message);
    if (JS_IsException(error))
        return error;
    JSValue name = JS_NewString(ctx, code);
    if (JS_IsException(name) || JS_DefinePropertyValueStr(ctx, error, "code", name, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

static JSValue buffer_throw_allocation_failed(JSContext *ctx)
{
    return buffer_throw_coded(ctx, true, "ERR_MEMORY_ALLOCATION_FAILED", "Failed to allocate memory");
}

static JSObject *buffer_object(LkValue value)
{
    JSValue decoded = lk_decode(value);
    return JS_VALUE_GET_TAG(decoded) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(decoded) : NULL;
}

static bool buffer_is_view(const JSObject *object)
{
    return is_typed_array(js_class_of(object)) || js_class_of(object) == JS_CLASS_DATAVIEW;
}

static JSObject *buffer_view_of(LkValue value)
{
    JSObject *object = buffer_object(value);
    return object && buffer_is_view(object) ? object : NULL;
}

static JSObject *buffer_array_buffer_of(LkValue value)
{
    JSObject *object = buffer_object(value);
    if (!object || (js_class_of(object) != JS_CLASS_ARRAY_BUFFER && js_class_of(object) != JS_CLASS_SHARED_ARRAY_BUFFER))
        return NULL;
    return object;
}

static JSArrayBuffer *buffer_storage(LkValue value)
{
    JSObject *object = buffer_array_buffer_of(value);
    return object ? js_fields(object, array_buffer) : NULL;
}

static JSArrayBuffer *buffer_view_storage(const JSObject *view)
{
    return js_fields(js_fields(view, typed_array)->buffer, array_buffer);
}

static BufferRange buffer_view_range(JSObject *view)
{
    JSTypedArray *array = js_fields(view, typed_array);
    JSArrayBuffer *storage = js_fields(array->buffer, array_buffer);
    if (storage->detached)
        return (BufferRange){ NULL, 0, true };
    size_t available = storage->byte_length;
    size_t offset = array->offset;
    size_t length = 0;
    bool out_of_bounds;
    if (js_class_of(view) == JS_CLASS_DATAVIEW) {
        out_of_bounds = offset > available || (!array->track_rab && offset + array->length > available);
        if (!out_of_bounds)
            length = array->track_rab ? available - offset : array->length;
    } else {
        out_of_bounds = typed_array_is_oob(view);
        if (!out_of_bounds)
            length = array->track_rab ? (size_t)js_elements_length(view) << typed_array_size_log2(js_class_of(view)) : array->length;
    }
    return (BufferRange){ storage->data + (offset < available ? offset : available), length, out_of_bounds };
}

static BufferSpan buffer_contents_of(LkValue value)
{
    JSObject *view = buffer_view_of(value);
    if (view) {
        BufferRange range = buffer_view_range(view);
        return (BufferSpan){ range.data, range.length };
    }
    JSArrayBuffer *storage = buffer_storage(value);
    if (!storage)
        return (BufferSpan){ NULL, 0 };
    return (BufferSpan){ storage->data, (size_t)storage->byte_length };
}

static void *buffer_allocate(size_t size)
{
    void *memory = calloc(1, size);
    if (!memory)
        abort();
    return memory;
}

static void buffer_release_owned(void *bytes, void *context)
{
    free(bytes);
}

static void buffer_release_default(void *bytes, void *context)
{
    EncodedSlice__freeGlobal(bytes, 0);
}

static void buffer_release_block_ref(BufferBlock *block)
{
    if (atomic_fetch_sub_explicit(&block->ref_count, 1, memory_order_acq_rel) == 1)
        free(block);
}

static void buffer_release_block(void *bytes, void *context)
{
    buffer_release_block_ref(context);
}

static void buffer_release_mapping(void *bytes, void *context)
{
    BufferMapping *mapping = context;
#ifndef _WIN32
    munmap(mapping->base, mapping->length);
#endif
    free(mapping);
}

static BufferBacking *buffer_backing_new(void *bytes, size_t size, BufferRelease *release, void *context)
{
    BufferBacking *backing = buffer_allocate(sizeof(*backing));
    *backing = (BufferBacking){ .release = release, .context = context, .bytes = bytes, .size = size };
    return backing;
}

static BufferBacking *buffer_backing_copy(const void *from, size_t available, size_t size)
{
    uint8_t *bytes = malloc(size ? size : 1);
    if (!bytes)
        return NULL;
    size_t copied = available < size ? available : size;
    if (copied)
        memcpy(bytes, from, copied);
    return buffer_backing_new(bytes, size, buffer_release_owned, NULL);
}

static uint8_t *buffer_backing_data(const BufferBacking *backing)
{
    return backing->bytes ? backing->bytes : (uint8_t *)buffer_empty_byte;
}

static void buffer_backing_release(BufferBacking *backing)
{
    if (backing->release)
        backing->release(backing->bytes, backing->context);
    free(backing);
}

static void *buffer_backing_realloc(JSRuntime *rt, void *opaque, void *bytes, size_t size)
{
    BufferBacking *backing = opaque;
    if (!size) {
        buffer_backing_release(backing);
        return NULL;
    }
    uint8_t *moved = malloc(size);
    if (!moved)
        return NULL;
    size_t copied = backing->size < size ? backing->size : size;
    if (copied)
        memcpy(moved, bytes, copied);
    if (backing->release)
        backing->release(backing->bytes, backing->context);
    *backing = (BufferBacking){ .release = buffer_release_owned, .bytes = moved, .size = size };
    return moved;
}

static void buffer_guard_retire(BufferGuard *guard, void *bytes)
{
    BufferRetired *retired = buffer_allocate(sizeof(*retired));
    *retired = (BufferRetired){ guard->retired, guard->realloc_func, guard->opaque, bytes };
    guard->retired = retired;
}

static void buffer_guard_flush(JSRuntime *rt, BufferGuard *guard)
{
    while (guard->retired) {
        BufferRetired *retired = guard->retired;
        guard->retired = retired->next;
        if (retired->realloc_func)
            retired->realloc_func(rt, retired->opaque, retired->bytes, 0);
        free(retired);
    }
}

static void buffer_guard_free(BufferGuard *guard)
{
    list_del(&guard->link);
    free(guard);
}

static void *buffer_guard_realloc(JSRuntime *rt, void *opaque, void *bytes, size_t size)
{
    BufferGuard *guard = opaque;
    if (!size) {
        if (guard->pins) {
            buffer_guard_retire(guard, bytes);
            guard->orphaned = true;
            return NULL;
        }
        if (guard->realloc_func)
            guard->realloc_func(rt, guard->opaque, bytes, 0);
        buffer_guard_free(guard);
        return NULL;
    }
    bool lent = guard->pins && guard->lent;
    if (!lent && guard->realloc_func) {
        void *moved = guard->realloc_func(rt, guard->opaque, bytes, size);
        if (moved)
            guard->size = size;
        return moved;
    }
    BufferBacking *backing = buffer_backing_copy(bytes, guard->size, size);
    if (!backing)
        return NULL;
    if (lent)
        buffer_guard_retire(guard, bytes);
    guard->lent = false;
    guard->realloc_func = buffer_backing_realloc;
    guard->opaque = backing;
    guard->size = size;
    return backing->bytes;
}

static void buffer_state_release(JSRuntime *rt, void *opaque)
{
    BufferState *state = opaque;
    state->released = true;
    for (size_t i = 0; i < state->pin_capacity; i++) {
        LkValue held = state->pins[i].value;
        state->pins[i].value = LK_EMPTY;
        JS_FreeValueRT(rt, lk_decode(held));
    }
    struct list_head *el;
    if (!state->natives.next)
        return;
    list_for_each(el, &state->natives) {
        BufferNative *native = list_entry(el, BufferNative, link);
        LkValue wrapper = native->wrapper;
        native->wrapper = LK_EMPTY;
        JS_FreeValueRT(rt, lk_decode(wrapper));
    }
}

static void buffer_state_destroy(JSRuntime *rt, void *opaque)
{
    BufferState *state = opaque;
    free(state->pins);
    if (!state->guards.next)
        return;
    while (!list_empty(&state->guards)) {
        BufferGuard *guard = list_entry(state->guards.next, BufferGuard, link);
        list_del(&guard->link);
        init_list_head(&guard->link);
        guard->pins = 0;
        buffer_guard_flush(rt, guard);
        if (guard->orphaned)
            free(guard);
    }
    while (!list_empty(&state->natives)) {
        BufferNative *native = list_entry(state->natives.next, BufferNative, link);
        list_del(&native->link);
        init_list_head(&native->link);
        native->runtime = NULL;
    }
}

static const LkStateOps buffer_state_ops = {
    .size = sizeof(BufferState),
    .release = buffer_state_release,
    .destroy = buffer_state_destroy,
};

static BufferState *buffer_state(JSRuntime *rt)
{
    BufferState *state = lk_runtime_state(rt, LK_UNIT_BUFFER, &buffer_state_ops);
    if (!state->guards.next) {
        init_list_head(&state->guards);
        init_list_head(&state->natives);
    }
    return state;
}

static JSValue buffer_wrap_memory(JSContext *ctx, uint8_t *bytes, size_t length, int64_t max_length, JSClassID class_id, JSReallocArrayBufferDataFunc *realloc_func, void *opaque)
{
    uint64_t max = max_length;
    return js_array_buffer_constructor3(ctx, JS_UNDEFINED, length, max_length < 0 ? NULL : &max, class_id, bytes, realloc_func, opaque, false);
}

static JSValue buffer_new_engine(JSContext *ctx, size_t length, const void *from, bool zeroed, uint8_t **bytes)
{
    if (length > INT32_MAX)
        return buffer_throw_out_of_memory(ctx);
    JSRuntime *rt = JS_GetRuntime(ctx);
    uint8_t *memory = js_malloc_rt(rt, length ? length : 1);
    if (!memory)
        return buffer_throw_out_of_memory(ctx);
    if (from && length)
        memcpy(memory, from, length);
    else if (zeroed && length)
        memset(memory, 0, length);
    JSValue buffer = buffer_wrap_memory(ctx, memory, length, -1, JS_CLASS_ARRAY_BUFFER, js_array_buffer_realloc, NULL);
    if (JS_IsException(buffer))
        js_free_rt(rt, memory);
    else if (bytes)
        *bytes = memory;
    return buffer;
}

static JSValue buffer_new_from_backing(JSContext *ctx, BufferBacking *backing, size_t length, int64_t max_length)
{
    JSValue buffer = buffer_wrap_memory(ctx, buffer_backing_data(backing), length, max_length, JS_CLASS_ARRAY_BUFFER, buffer_backing_realloc, backing);
    if (JS_IsException(buffer))
        buffer_backing_release(backing);
    return buffer;
}

static JSValue buffer_new_view(JSContext *ctx, JSClassID class_id, JSValue buffer, uint64_t offset, uint64_t length, bool track, JSValueConst prototype)
{
    if (JS_IsException(buffer))
        return buffer;
    JSValue object = JS_IsUndefined(prototype) ? js_create_from_ctor(ctx, JS_UNDEFINED, class_id) : JS_NewObjectProtoClass(ctx, prototype, class_id);
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, buffer);
        return object;
    }
    JSTypedArray *array = js_malloc(ctx, sizeof(*array));
    if (!array) {
        JS_FreeValue(ctx, buffer);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JSObject *view = JS_VALUE_GET_OBJ(object);
    JSArrayBuffer *storage = js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer);
    size_t available = storage->byte_length;
    size_t bytes = length * buffer_element_size(class_id);
    array->obj = view;
    array->buffer = JS_VALUE_GET_OBJ(buffer);
    array->offset = offset;
    array->length = bytes;
    array->track_rab = track;
    list_add_tail(&array->link, &storage->array_list);
    js_fields(view, typed_array) = array;
    if (class_id != JS_CLASS_DATAVIEW) {
        bool within = offset <= available && bytes <= available - offset;
        js_view_set(view, within ? storage->data + offset : NULL, within ? length : 0);
    }
    return object;
}

static JSValue buffer_new_uint8(JSContext *ctx, JSValue buffer, size_t length, bool node_buffer)
{
    if (JS_IsException(buffer))
        return buffer;
    JSValueConst prototype = JS_UNDEFINED;
    if (node_buffer) {
        LkValue found = JSBuffer__prototype(ctx);
        if (found == LK_EMPTY) {
            JS_FreeValue(ctx, buffer);
            return JS_EXCEPTION;
        }
        prototype = lk_decode(found);
    }
    return buffer_new_view(ctx, JS_CLASS_UINT8_ARRAY, buffer, 0, length, false, prototype);
}

static JSValue buffer_allocate_uint8(JSContext *ctx, size_t length, bool node_buffer, const void *from, uint8_t **bytes)
{
    JSValue buffer = buffer_new_engine(ctx, length, from, false, bytes);
    return buffer_new_uint8(ctx, buffer, length, node_buffer);
}

uint64_t JSC__elementSize(uint8_t type)
{
    if (type < BUFFER_TYPE_INT8 || type > BUFFER_TYPE_DATA_VIEW)
        return 0;
    return buffer_element_size(buffer_class(type));
}

uint64_t JSC__JSArrayBuffer__byteLength(LkValue buffer)
{
    return buffer_storage(buffer)->byte_length;
}

uint64_t JSC__JSArrayBuffer__maxByteLength(LkValue buffer)
{
    JSArrayBuffer *storage = buffer_storage(buffer);
    return array_buffer_is_resizable(storage) ? storage->max_byte_length : 0;
}

bool JSC__JSArrayBuffer__isDetached(LkValue buffer)
{
    return buffer_storage(buffer)->detached;
}

bool JSC__JSArrayBuffer__isShared(LkValue buffer)
{
    return buffer_storage(buffer)->shared;
}

bool JSC__JSArrayBuffer__isResizableOrGrowableShared(LkValue buffer)
{
    return array_buffer_is_resizable(buffer_storage(buffer));
}

uint64_t JSC__JSArrayBufferView__byteOffsetRaw(LkValue view)
{
    JSObject *object = buffer_view_of(view);
    return buffer_view_storage(object)->detached ? 0 : js_fields(object, typed_array)->offset;
}

uint64_t JSC__JSArrayBufferView__byteLengthRaw(LkValue view)
{
    JSObject *object = buffer_view_of(view);
    JSTypedArray *array = js_fields(object, typed_array);
    return buffer_view_storage(object)->detached || array->track_rab ? 0 : array->length;
}

bool JSC__JSArrayBufferView__isDetached(LkValue view)
{
    return buffer_view_storage(buffer_view_of(view))->detached;
}

bool JSC__JSArrayBufferView__isShared(LkValue view)
{
    return buffer_view_storage(buffer_view_of(view))->shared;
}

bool JSC__JSArrayBufferView__isResizableOrGrowableShared(LkValue view)
{
    return array_buffer_is_resizable(buffer_view_storage(buffer_view_of(view)));
}

bool JSC__JSArrayBufferView__isOutOfBounds(LkValue view)
{
    return buffer_view_range(buffer_view_of(view)).out_of_bounds;
}

bool JSC__JSArrayBufferView__isAutoLength(LkValue view)
{
    return js_fields(buffer_view_of(view), typed_array)->track_rab;
}

bool JSC__JSArrayBufferView__hasArrayBuffer(LkValue view)
{
    return js_fields(buffer_view_of(view), typed_array)->buffer != NULL;
}

LkValue JSC__JSArrayBufferView__buffer(LkValue view, JSContext *ctx)
{
    JSValue buffer = JS_MKPTR(JS_TAG_OBJECT, js_fields(buffer_view_of(view), typed_array)->buffer);
    return lk_own(ctx, JS_DupValue(ctx, buffer));
}

void JSC__BufferSource__contents(LkValue source, BufferSpan *contents)
{
    *contents = buffer_contents_of(source);
}

void *JSC__JSArrayBufferView__bytes(LkValue view, size_t *length)
{
    BufferRange range = buffer_view_range(buffer_view_of(view));
    *length = range.length;
    return range.data;
}

size_t JSC__BufferSource__copyBytes(LkValue source, uint8_t *destination, size_t capacity)
{
    BufferSpan contents = buffer_contents_of(source);
    size_t length = contents.len < capacity ? contents.len : capacity;
    if (length)
        memmove(destination, contents.ptr, length);
    return length;
}

static BufferContents *buffer_contents_owned(const void *from, size_t length, int64_t max_length)
{
    BufferBacking *backing = buffer_backing_copy(from, length, length);
    if (!backing)
        return NULL;
    BufferContents *contents = buffer_allocate(sizeof(*contents));
    *contents = (BufferContents){ .backing = backing, .length = length, .max_length = max_length };
    return contents;
}

static BufferContents *buffer_contents_shared(uint8_t *bytes, size_t length, int64_t max_length)
{
    BufferContents *contents = buffer_allocate(sizeof(*contents));
    lk_shared_retain(bytes);
    *contents = (BufferContents){ .shared = bytes, .length = length, .max_length = max_length };
    return contents;
}

BufferContents *JSC__BufferSource__tryCopyContents(LkValue source)
{
    BufferSpan contents = buffer_contents_of(source);
    return buffer_contents_owned(contents.ptr, contents.len, -1);
}

BufferContents *JSC__JSArrayBuffer__tryShareContents(LkValue buffer)
{
    JSArrayBuffer *storage = buffer_storage(buffer);
    if (!storage->shared)
        return NULL;
    return buffer_contents_shared(storage->data, storage->byte_length, storage->max_byte_length);
}

size_t JSC__ArrayBufferContents__byteLength(const BufferContents *contents)
{
    return contents->length;
}

void JSC__ArrayBufferContents__delete(BufferContents *contents)
{
    if (contents->shared)
        lk_shared_release(contents->shared);
    else
        buffer_backing_release(contents->backing);
    free(contents);
}

BufferContents *JSC__ArrayBufferContents__tryClone(const BufferContents *source)
{
    if (source->shared)
        return buffer_contents_shared(source->shared, source->length, source->max_length);
    return buffer_contents_owned(buffer_backing_data(source->backing), source->length, -1);
}

static BufferGuard *buffer_guard_of(const JSArrayBuffer *storage)
{
    return storage->realloc_func == buffer_guard_realloc ? storage->opaque : NULL;
}

static void buffer_guard_remove(JSArrayBuffer *storage)
{
    BufferGuard *guard = buffer_guard_of(storage);
    if (!guard || guard->pins || guard->retired)
        return;
    storage->realloc_func = guard->realloc_func;
    storage->opaque = guard->opaque;
    buffer_guard_free(guard);
}

BufferContents *JSC__JSArrayBuffer__tryTransferContents(LkValue buffer, JSContext *ctx)
{
    JSArrayBuffer *storage = buffer_storage(buffer);
    if (storage->shared || storage->detached)
        return NULL;
    BufferGuard *guard = buffer_guard_of(storage);
    JSReallocArrayBufferDataFunc *realloc_func = guard ? guard->realloc_func : storage->realloc_func;
    BufferBacking *backing = realloc_func == buffer_backing_realloc ? (guard ? guard->opaque : storage->opaque) : NULL;
    if ((guard && guard->pins) || storage->immutable || storage->wasm_memory || (backing && backing->release == buffer_release_block))
        return buffer_contents_owned(storage->data, storage->byte_length, -1);
    buffer_guard_remove(storage);
    BufferContents *contents;
    if (storage->realloc_func == buffer_backing_realloc && backing->release && buffer_backing_data(backing) == storage->data) {
        contents = buffer_allocate(sizeof(*contents));
        *contents = (BufferContents){ .backing = backing, .length = storage->byte_length, .max_length = storage->max_byte_length };
        storage->realloc_func = NULL;
        storage->opaque = NULL;
    } else {
        contents = buffer_contents_owned(storage->data, storage->byte_length, storage->max_byte_length);
        if (!contents)
            return NULL;
    }
    JS_DetachArrayBuffer(ctx, lk_decode(buffer));
    return contents;
}

static JSValue buffer_adopt(JSContext *ctx, BufferContents *contents)
{
    JSValue buffer;
    if (contents->shared) {
        buffer = buffer_wrap_memory(ctx, contents->shared, contents->length, contents->max_length, JS_CLASS_SHARED_ARRAY_BUFFER, NULL, NULL);
        lk_shared_release(contents->shared);
    } else {
        buffer = buffer_new_from_backing(ctx, contents->backing, contents->length, contents->max_length);
    }
    free(contents);
    return buffer;
}

static LkValue buffer_try_result(JSContext *ctx, JSValue value)
{
    if (JS_IsException(value))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return lk_own(ctx, value);
}

LkValue JSC__JSArrayBuffer__tryCreate(JSContext *ctx, const BufferSpan *contents)
{
    return buffer_try_result(ctx, buffer_new_engine(ctx, contents->len, contents->ptr, false, NULL));
}

LkValue JSC__JSArrayBuffer__tryCopy(LkValue source, JSContext *ctx)
{
    JSArrayBuffer *storage = buffer_storage(source);
    return buffer_try_result(ctx, buffer_new_engine(ctx, storage->byte_length, storage->data, false, NULL));
}

LkValue JSC__JSArrayBuffer__tryAdopt(JSContext *ctx, BufferContents *contents)
{
    return buffer_try_result(ctx, buffer_adopt(ctx, contents));
}

LkValue JSC__JSArrayBuffer__tryCreateResizable(JSContext *ctx, const BufferSpan *contents, uint64_t max_length)
{
    uint64_t max = max_length;
    if (contents->len > max_length || max_length > INT32_MAX)
        return LK_EMPTY;
    JSValue buffer = js_array_buffer_constructor2(ctx, JS_UNDEFINED, contents->len, &max, JS_CLASS_ARRAY_BUFFER);
    if (!JS_IsException(buffer) && contents->len)
        memcpy(js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer)->data, contents->ptr, contents->len);
    return buffer_try_result(ctx, buffer);
}

LkValue JSC__JSArrayBuffer__adoptAsShared(JSContext *ctx, const BufferSpan *bytes, bool as_node_buffer)
{
    size_t length = bytes->len;
    uint8_t *memory = length <= INT32_MAX ? lk_shared_alloc(length) : NULL;
    if (memory)
        memcpy(memory, bytes->ptr, length);
    EncodedSlice__freeGlobal(bytes->ptr, length);
    if (!memory)
        return lk_own(ctx, buffer_throw_out_of_memory(ctx));
    JSValue buffer = buffer_wrap_memory(ctx, memory, length, -1, JS_CLASS_SHARED_ARRAY_BUFFER, NULL, NULL);
    lk_shared_release(memory);
    if (as_node_buffer)
        buffer = buffer_new_uint8(ctx, buffer, length, true);
    return lk_own(ctx, buffer);
}

static JSValue buffer_create_view(JSContext *ctx, uint8_t type, JSValueConst buffer, uint64_t offset, const uint64_t *length)
{
    JSClassID class_id = buffer_class(type);
    JSArrayBuffer *storage = js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer);
    bool resizable = array_buffer_is_resizable(storage);
    if (!length && !resizable)
        abort();
    uint64_t element = buffer_element_size(class_id);
    uint64_t available = storage->byte_length;
    uint64_t limit = resizable && !storage->shared ? (uint64_t)storage->max_byte_length : available;
    if (storage->detached || offset > limit || offset % element || (length && *length > (limit - offset) / element))
        return JS_NULL;
    uint64_t count = length ? *length : offset < available ? (available - offset) / element : 0;
    return buffer_new_view(ctx, class_id, JS_DupValue(ctx, buffer), offset, count, !length, JS_UNDEFINED);
}

LkValue JSC__JSArrayBufferView__create(JSContext *ctx, uint8_t type, LkValue buffer, uint64_t offset, const uint64_t *length)
{
    return lk_own(ctx, buffer_create_view(ctx, type, lk_decode(buffer), offset, length));
}

LkValue JSC__JSArrayBufferView__createOfContents(JSContext *ctx, uint8_t type, BufferContents *contents, uint64_t offset, uint64_t length)
{
    JSValue buffer = buffer_adopt(ctx, contents);
    if (JS_IsException(buffer)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return lk_own(ctx, buffer_throw_out_of_memory(ctx));
    }
    JSValue view = buffer_create_view(ctx, type, buffer, offset, &length);
    JS_FreeValue(ctx, buffer);
    return lk_own(ctx, view);
}

static JSValue buffer_create_typed_array(JSContext *ctx, JSClassID class_id, const void *bytes, size_t byte_length)
{
    if (!is_typed_array(class_id))
        abort();
    size_t element = buffer_element_size(class_id);
    size_t length = byte_length / element;
    JSValue buffer = buffer_new_engine(ctx, length * element, bytes, true, NULL);
    return buffer_new_view(ctx, class_id, buffer, 0, length, false, JS_UNDEFINED);
}

LkValue JSC__JSTypedArray__createFromBytes(JSContext *ctx, uint8_t type, const BufferSpan *contents)
{
    return lk_own(ctx, buffer_create_typed_array(ctx, buffer_class(type), contents->ptr, contents->len));
}

LkValue JSC__JSTypedArray__copy(LkValue source, JSContext *ctx)
{
    JSObject *view = buffer_view_of(source);
    if (array_buffer_is_resizable(buffer_view_storage(view)))
        abort();
    BufferRange range = buffer_view_range(view);
    return lk_own(ctx, buffer_create_typed_array(ctx, js_class_of(view), range.data, range.length));
}

BufferNative *JSC__ArrayBuffer__createUndetachable(JSContext *ctx, size_t length)
{
    BufferBlock *block = length <= INT32_MAX ? calloc(1, sizeof(*block) + (length ? length : 1)) : NULL;
    if (!block) {
        buffer_throw_out_of_memory(ctx);
        return NULL;
    }
    atomic_init(&block->ref_count, 1);
    block->length = length;
    BufferNative *native = buffer_allocate(sizeof(*native));
    *native = (BufferNative){ .ref_count = 1, .runtime = lk_runtime(ctx), .wrapper = LK_EMPTY, .block = block };
    list_add_tail(&native->link, &buffer_state(JS_GetRuntime(ctx))->natives);
    return native;
}

BufferNative *lk_array_buffer_ref(JSContext *ctx, LkValue array_buffer)
{
    BufferNative *native = buffer_allocate(sizeof(*native));
    *native = (BufferNative){ .ref_count = 1, .runtime = lk_runtime(ctx), .wrapper = lk_peek(lk_dup(array_buffer)) };
    list_add_tail(&native->link, &buffer_state(JS_GetRuntime(ctx))->natives);
    return native;
}

/// It belongs to no runtime until `JSC__ArrayBuffer__toJS` makes its object. NULL if there is no memory.
BufferNative *JSC__ArrayBuffer__tryCreateUninitialized(size_t length, void **start)
{
    BufferBlock *block = length <= INT32_MAX ? malloc(sizeof(*block) + (length ? length : 1)) : NULL;
    if (!block)
        return NULL;
    atomic_init(&block->ref_count, 1);
    block->length = length;
    BufferNative *native = buffer_allocate(sizeof(*native));
    *native = (BufferNative){ .ref_count = 1, .wrapper = LK_EMPTY, .block = block };
    init_list_head(&native->link);
    *start = block->bytes;
    return native;
}

LkValue JSC__ArrayBuffer__toJS(BufferNative *native, JSContext *ctx)
{
    if (!native->runtime) {
        native->runtime = lk_runtime(ctx);
        list_del(&native->link);
        list_add_tail(&native->link, &buffer_state(JS_GetRuntime(ctx))->natives);
    }
    JSArrayBuffer *existing = buffer_storage(native->wrapper);
    if (existing && (!native->block || !existing->detached))
        return lk_own(ctx, lk_dup(native->wrapper));
    if (!native->block)
        return lk_own(ctx, buffer_new_engine(ctx, 0, NULL, false, NULL));
    BufferBlock *block = native->block;
    atomic_fetch_add_explicit(&block->ref_count, 1, memory_order_relaxed);
    BufferBacking *backing = buffer_backing_new(block->bytes, block->length, buffer_release_block, block);
    JSValue buffer = buffer_new_from_backing(ctx, backing, block->length, -1);
    if (JS_IsException(buffer))
        return lk_own(ctx, buffer);
    LkValue previous = native->wrapper;
    native->wrapper = lk_peek(JS_DupValue(ctx, buffer));
    lk_release(lk_runtime(ctx), previous);
    return lk_own(ctx, buffer);
}

void JSC__ArrayBuffer__ref(BufferNative *native)
{
    native->ref_count++;
}

void JSC__ArrayBuffer__deref(BufferNative *native)
{
    if (--native->ref_count)
        return;
    if (native->runtime && native->wrapper != LK_EMPTY)
        lk_release(native->runtime, native->wrapper);
    list_del(&native->link);
    if (native->block)
        buffer_release_block_ref(native->block);
    free(native);
}

void JSC__ArrayBuffer__asBunArrayBuffer(BufferNative *native, BufferDescription *out)
{
    *out = (BufferDescription){ .cell_type = BUFFER_TYPE_ARRAY_BUFFER };
    const uint8_t *bytes = buffer_empty_byte;
    size_t length = 0;
    if (native->block) {
        bytes = native->block->bytes;
        length = native->block->length;
    } else {
        JSArrayBuffer *storage = buffer_storage(native->wrapper);
        if (storage) {
            out->shared = storage->shared;
            out->resizable = array_buffer_is_resizable(storage);
            if (!storage->detached) {
                bytes = storage->data;
                length = storage->byte_length;
            }
        }
    }
    out->ptr = (char *)bytes;
    out->len = length;
    out->byte_len = length;
}

bool JSC__JSValue__asArrayBuffer(LkValue value, JSContext *ctx, BufferDescription *out)
{
    JSObject *view = buffer_view_of(value);
    JSArrayBuffer *storage;
    if (view) {
        storage = buffer_view_storage(view);
        BufferRange range = buffer_view_range(view);
        out->ptr = (char *)range.data;
        out->len = range.length / buffer_element_size(js_class_of(view));
        out->byte_len = range.length;
        out->cell_type = buffer_type_of_class[js_class_of(view) - JS_CLASS_UINT8C_ARRAY];
    } else {
        storage = buffer_storage(value);
        if (!storage)
            return false;
        out->ptr = (char *)storage->data;
        out->len = storage->byte_length;
        out->byte_len = storage->byte_length;
        out->cell_type = BUFFER_TYPE_ARRAY_BUFFER;
    }
    out->shared = storage->shared;
    out->resizable = array_buffer_is_resizable(storage);
    out->_value = value;
    out->pinned = false;
    return true;
}

static JSObject *buffer_underlying(LkValue value)
{
    JSObject *view = buffer_view_of(value);
    return view ? js_fields(view, typed_array)->buffer : buffer_array_buffer_of(value);
}

static size_t buffer_pin_home(LkValue value, size_t capacity)
{
    return (size_t)(((value >> 3) * 0x9e3779b97f4a7c15ull) >> 32) & (capacity - 1);
}

static BufferPin *buffer_pin_slot(BufferPin *pins, size_t capacity, LkValue value)
{
    size_t i = buffer_pin_home(value, capacity);
    while (pins[i].value != LK_EMPTY && pins[i].value != value)
        i = (i + 1) & (capacity - 1);
    return &pins[i];
}

static BufferPin *buffer_find_pin(BufferState *state, LkValue value)
{
    if (!state->pin_count)
        return NULL;
    BufferPin *pin = buffer_pin_slot(state->pins, state->pin_capacity, value);
    return pin->value == value ? pin : NULL;
}

static BufferPin *buffer_add_pin(BufferState *state, LkValue value)
{
    if (state->pin_count * 2 >= state->pin_capacity) {
        size_t capacity = state->pin_capacity ? state->pin_capacity * 2 : 16;
        BufferPin *pins = buffer_allocate(capacity * sizeof(*pins));
        for (size_t i = 0; i < state->pin_capacity; i++)
            if (state->pins[i].value != LK_EMPTY)
                *buffer_pin_slot(pins, capacity, state->pins[i].value) = state->pins[i];
        free(state->pins);
        state->pins = pins;
        state->pin_capacity = capacity;
    }
    BufferPin *pin = buffer_pin_slot(state->pins, state->pin_capacity, value);
    pin->value = value;
    state->pin_count++;
    return pin;
}

static void buffer_remove_pin(BufferState *state, BufferPin *pin)
{
    size_t mask = state->pin_capacity - 1;
    size_t hole = pin - state->pins;
    for (size_t i = (hole + 1) & mask; state->pins[i].value != LK_EMPTY; i = (i + 1) & mask) {
        size_t home = buffer_pin_home(state->pins[i].value, state->pin_capacity);
        if (((i - home) & mask) >= ((i - hole) & mask)) {
            state->pins[hole] = state->pins[i];
            hole = i;
        }
    }
    state->pins[hole] = (BufferPin){ 0 };
    state->pin_count--;
}

/// Whether a guard stands in front of memory that is still the engine's. It is moved away when the buffer changes its size while somebody holds it.
static bool buffer_holds_engine_memory(JSReallocArrayBufferDataFunc *realloc_func, void *opaque)
{
    return realloc_func == buffer_guard_realloc && ((BufferGuard *)opaque)->realloc_func == js_array_buffer_realloc;
}

static BufferGuard *buffer_guard_install(BufferState *state, JSArrayBuffer *storage)
{
    BufferGuard *guard = buffer_guard_of(storage);
    if (guard)
        return guard;
    guard = buffer_allocate(sizeof(*guard));
    guard->realloc_func = storage->realloc_func;
    guard->opaque = storage->opaque;
    guard->size = storage->byte_length;
    list_add_tail(&guard->link, &state->guards);
    storage->realloc_func = buffer_guard_realloc;
    lk_thread_runtime->rt->holds_engine_memory = buffer_holds_engine_memory;
    storage->opaque = guard;
    return guard;
}

bool JSC__JSValue__pinArrayBuffer(LkValue value)
{
    JSObject *buffer = buffer_underlying(value);
    if (!buffer || js_fields(buffer, array_buffer)->detached)
        return false;
    JSArrayBuffer *storage = js_fields(buffer, array_buffer);
    BufferState *state = buffer_state(lk_thread_runtime->rt);
    BufferPin *pin = buffer_find_pin(state, value);
    if (!pin) {
        BufferGuard *guard = storage->shared ? NULL : buffer_guard_install(state, storage);
        pin = buffer_add_pin(state, lk_peek(lk_dup(value)));
        pin->guard = guard;
    }
    pin->count++;
    JS_PinArrayBuffer(JS_MKPTR(JS_TAG_OBJECT, buffer), 1);
    if (pin->guard) {
        pin->guard->pins++;
        pin->guard->lent = true;
    }
    return true;
}

void JSC__JSValue__unpinArrayBuffer(LkValue value)
{
    LkRuntime *runtime = lk_thread_runtime;
    if (!runtime)
        return;
    BufferState *state = runtime->states[LK_UNIT_BUFFER].state;
    if (!state || state->released)
        return;
    BufferPin *pin = buffer_find_pin(state, value);
    if (!pin)
        return;
    JS_PinArrayBuffer(JS_MKPTR(JS_TAG_OBJECT, buffer_underlying(value)), -1);
    BufferGuard *guard = pin->guard;
    if (guard && !--guard->pins) {
        buffer_guard_flush(runtime->rt, guard);
        if (guard->orphaned)
            buffer_guard_free(guard);
    }
    if (!--pin->count) {
        buffer_remove_pin(state, pin);
        lk_release(runtime, value);
    }
}

void JSC__JSValue__arrayBufferExtent(LkValue value, uint8_t **out_bytes, size_t *out_length)
{
    if (lk_wasm_memory_extent(value, out_bytes, out_length))
        return;
    JSObject *view = buffer_view_of(value);
    if (view) {
        BufferRange range = buffer_view_range(view);
        if (!range.out_of_bounds) {
            *out_bytes = range.data;
            *out_length = range.length;
            return;
        }
    } else {
        JSArrayBuffer *storage = buffer_storage(value);
        if (storage && !storage->detached) {
            *out_bytes = storage->data;
            *out_length = storage->byte_length;
            return;
        }
    }
    *out_bytes = NULL;
    *out_length = 0;
}

int32_t JSC__JSValue__borrowBytesForOffThread(LkValue value, const uint8_t **out_bytes, size_t *out_length)
{
    JSObject *buffer = buffer_underlying(value);
    if (!buffer || js_fields(buffer, array_buffer)->detached)
        return 0;
    BufferSpan contents = buffer_contents_of(value);
    *out_bytes = contents.ptr;
    *out_length = contents.len;
    if (JSC__JSValue__canBeFreedWhilePinned(value))
        return 1;
    return JSC__JSValue__pinArrayBuffer(value) ? 2 : 0;
}

LkValue JSC__JSValue__createUninitializedUint8Array(JSContext *ctx, size_t length)
{
    return lk_own(ctx, buffer_allocate_uint8(ctx, length, false, NULL, NULL));
}

LkValue Bun__JSValue__getArrayBufferViewBuffer(LkValue value, JSContext *ctx)
{
    return buffer_view_of(value) ? JSC__JSArrayBufferView__buffer(value, ctx) : LK_EMPTY;
}

bool Bun__JSValue__materializeArrayBufferViewBuffer(LkValue value)
{
    return !buffer_view_of(value) || JSC__JSArrayBufferView__hasArrayBuffer(value);
}

size_t Bun__JSValue__getArrayBufferViewByteOffset(LkValue value)
{
    JSObject *view = buffer_view_of(value);
    if (!view || buffer_view_range(view).out_of_bounds)
        return 0;
    return js_fields(view, typed_array)->offset;
}

LkValue ArrayBuffer__fromSharedMemfd(int64_t fd, JSContext *ctx, size_t offset, size_t length, size_t total_length, uint8_t type)
{
#ifndef _WIN32
    if (length > INT32_MAX)
        return LK_EMPTY;
    void *base = mmap(NULL, total_length, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if (base == MAP_FAILED)
        return LK_EMPTY;
    if (type != BUFFER_TYPE_UINT8 && type != BUFFER_TYPE_ARRAY_BUFFER)
        abort();
    BufferMapping *mapping = buffer_allocate(sizeof(*mapping));
    *mapping = (BufferMapping){ base, total_length };
    BufferBacking *backing = buffer_backing_new((uint8_t *)base + offset, length, buffer_release_mapping, mapping);
    JSValue buffer = buffer_new_from_backing(ctx, backing, length, -1);
    if (type == BUFFER_TYPE_UINT8)
        buffer = buffer_new_uint8(ctx, buffer, length, false);
    return lk_own(ctx, buffer);
#else
    return LK_EMPTY;
#endif
}

LkValue Bun__createArrayBufferForCopy(JSContext *ctx, const void *bytes, size_t length)
{
    return lk_own(ctx, buffer_new_engine(ctx, length, bytes, false, NULL));
}

LkValue Bun__allocUint8ArrayForCopy(JSContext *ctx, size_t length, void **bytes)
{
    return lk_own(ctx, buffer_allocate_uint8(ctx, length, false, NULL, (uint8_t **)bytes));
}

LkValue Bun__allocArrayBufferForCopy(JSContext *ctx, size_t length, void **bytes)
{
    return lk_own(ctx, buffer_allocate_uint8(ctx, length, true, NULL, (uint8_t **)bytes));
}

LkValue Bun__createUint8ArrayForCopy(JSContext *ctx, const void *bytes, size_t length, bool is_buffer)
{
    return lk_own(ctx, buffer_allocate_uint8(ctx, length, is_buffer, bytes, NULL));
}

static JSValue buffer_adopt_bytes(JSContext *ctx, const void *bytes, size_t length, BufferRelease *release, void *context)
{
    if (length > INT32_MAX) {
        if (release)
            release((void *)bytes, context);
        return buffer_throw_out_of_memory(ctx);
    }
    return buffer_new_from_backing(ctx, buffer_backing_new((void *)bytes, length, release, context), length, -1);
}

LkValue Bun__makeArrayBufferWithBytesNoCopy(JSContext *ctx, const void *bytes, size_t length, BufferRelease *release, void *context)
{
    return lk_own(ctx, buffer_adopt_bytes(ctx, bytes, length, release, context));
}

LkValue Bun__makeTypedArrayWithBytesNoCopy(JSContext *ctx, uint8_t type, const void *bytes, size_t length, BufferRelease *release, void *context)
{
    JSClassID class_id = buffer_class(BUFFER_TYPE_ARRAY_BUFFER + type);
    if (!is_typed_array(class_id))
        abort();
    JSValue buffer = buffer_adopt_bytes(ctx, bytes, length, release, context);
    return lk_own(ctx, buffer_new_view(ctx, class_id, buffer, 0, length / buffer_element_size(class_id), false, JS_UNDEFINED));
}

LkValue Bun__createTypedArrayForCopy(JSContext *ctx, uint8_t type, const void *bytes, size_t length)
{
    JSClassID class_id = buffer_class(BUFFER_TYPE_ARRAY_BUFFER + type);
    if (!is_typed_array(class_id))
        abort();
    JSValue buffer = buffer_new_engine(ctx, length, bytes, true, NULL);
    return lk_own(ctx, buffer_new_view(ctx, class_id, buffer, 0, length / buffer_element_size(class_id), false, JS_UNDEFINED));
}

LkValue JSUint8Array__fromDefaultAllocator(JSContext *ctx, uint8_t *bytes, size_t length)
{
    if (!length)
        return lk_own(ctx, buffer_allocate_uint8(ctx, 0, false, NULL, NULL));
    JSValue buffer = buffer_adopt_bytes(ctx, bytes, length, buffer_release_default, NULL);
    return lk_own(ctx, buffer_new_uint8(ctx, buffer, length, false));
}

LkValue JSArrayBuffer__fromDefaultAllocator(JSContext *ctx, uint8_t *bytes, size_t length)
{
    if (!length)
        return lk_own(ctx, buffer_new_engine(ctx, 0, NULL, false, NULL));
    return lk_own(ctx, buffer_adopt_bytes(ctx, bytes, length, buffer_release_default, NULL));
}

static size_t buffer_decode_utf8(const uint8_t *bytes, size_t length, uint16_t *units, bool *valid)
{
    size_t written = 0;
    *valid = true;
    for (size_t i = 0; i < length;) {
        uint32_t code = bytes[i++];
        if (code >= 0x80) {
            uint8_t low = 0x80, high = 0xbf;
            int needed = 0;
            if (code >= 0xc2 && code <= 0xdf) {
                needed = 1;
                code &= 0x1f;
            } else if (code >= 0xe0 && code <= 0xef) {
                needed = 2;
                if (code == 0xe0)
                    low = 0xa0;
                else if (code == 0xed)
                    high = 0x9f;
                code &= 0x0f;
            } else if (code >= 0xf0 && code <= 0xf4) {
                needed = 3;
                if (code == 0xf0)
                    low = 0x90;
                else if (code == 0xf4)
                    high = 0x8f;
                code &= 0x07;
            } else {
                code = 0xfffd;
                *valid = false;
            }
            for (; needed; needed--) {
                if (i == length || bytes[i] < low || bytes[i] > high) {
                    code = 0xfffd;
                    *valid = false;
                    break;
                }
                code = (code << 6) | (bytes[i++] & 0x3f);
                low = 0x80;
                high = 0xbf;
            }
        }
        if (code > 0xffff) {
            if (units) {
                units[written] = get_hi_surrogate(code);
                units[written + 1] = get_lo_surrogate(code);
            }
            written += 2;
        } else {
            if (units)
                units[written] = code;
            written++;
        }
    }
    return written;
}

static bool buffer_is_ascii(const uint8_t *bytes, size_t length)
{
    uint8_t bits = 0;
    for (size_t i = 0; i < length; i++)
        bits |= bytes[i];
    return bits < 0x80;
}

static JSValue buffer_string_of(JSContext *ctx, EncodedSlice slice, size_t limit, bool *too_long)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const uint8_t *characters = (const uint8_t *)(bits & LK_SLICE_POINTER);
    *too_long = false;
    if (!slice.len || !characters)
        return lk_new_latin1(ctx, buffer_empty_byte, 0);
    bool utf8 = bits & LK_SLICE_UTF8;
    if (!utf8 || buffer_is_ascii(characters, slice.len)) {
        if (slice.len > limit) {
            *too_long = true;
            return JS_EXCEPTION;
        }
        return utf8 ? lk_new_latin1(ctx, characters, slice.len) : lk_from_slice(ctx, slice);
    }
    uint16_t *units = js_malloc_rt(JS_GetRuntime(ctx), slice.len * sizeof(*units));
    if (!units)
        return buffer_throw_allocation_failed(ctx);
    bool valid;
    size_t length = buffer_decode_utf8(characters, slice.len, units, &valid);
    JSValue string = JS_EXCEPTION;
    if (length > limit)
        *too_long = true;
    else
        string = lk_new_utf16(ctx, units, length);
    js_free(ctx, units);
    return string;
}

static size_t buffer_string_limit(void)
{
    size_t limit = __atomic_load_n(&Bun__stringSyntheticAllocationLimit, __ATOMIC_RELAXED);
    return limit < JS_STRING_LEN_MAX ? limit : JS_STRING_LEN_MAX;
}

LkValue EncodedSlice__toValueGC(const EncodedSlice *slice, JSContext *ctx)
{
    size_t limit = (uintptr_t)slice->ptr & LK_SLICE_UTF8 ? buffer_string_limit() : JS_STRING_LEN_MAX;
    bool too_long;
    JSValue string = buffer_string_of(ctx, *slice, limit, &too_long);
    if (JS_IsException(string)) {
        if (!too_long)
            JS_FreeValue(ctx, JS_GetException(ctx));
        string = lk_new_latin1(ctx, buffer_empty_byte, 0);
    }
    return lk_own(ctx, string);
}

static JSValue buffer_copy_slice(JSContext *ctx, EncodedSlice slice)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const void *characters = (const void *)(bits & LK_SLICE_POINTER);
    if (bits & LK_SLICE_UTF16)
        return lk_new_utf16(ctx, characters, slice.len);
    return lk_new_latin1(ctx, characters, slice.len);
}

LkValue EncodedSlice__toExternalValue(const EncodedSlice *slice, JSContext *ctx)
{
    if (!slice->len)
        return lk_own(ctx, lk_new_latin1(ctx, buffer_empty_byte, 0));
    JSValue string = buffer_copy_slice(ctx, *slice);
    EncodedSlice__freeGlobal((const unsigned char *)((uintptr_t)slice->ptr & LK_SLICE_POINTER), slice->len);
    return lk_own(ctx, string);
}

LkValue EncodedSlice__external(const EncodedSlice *slice, JSContext *ctx, void *context, void (*release)(void *context, void *bytes, size_t length))
{
    JSValue string = buffer_copy_slice(ctx, *slice);
    release(context, (void *)((uintptr_t)slice->ptr & LK_SLICE_POINTER), slice->len);
    return lk_own(ctx, string);
}

static size_t buffer_utf8_write(char *text, size_t size, const void *characters, size_t count, bool wide)
{
    memset(text, 0xff, size + 1);
    if (wide)
        utf8_encode_buf16(text, size + 1, characters, count);
    else
        utf8_encode_buf8(text, size + 1, characters, count);
    const char *end = memchr(text, 0xff, size + 1);
    return (end ? (size_t)(end - text) : size + 1) - 1;
}

static char *buffer_utf8_of(JSContext *ctx, EncodedSlice slice, size_t limit, size_t *length, bool *too_long)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const uint8_t *characters = (const uint8_t *)(bits & LK_SLICE_POINTER);
    const uint16_t *wide = (const uint16_t *)characters;
    size_t available = characters ? slice.len : 0;
    uint16_t *decoded = NULL;
    size_t units = available;
    bool valid = false;
    *too_long = false;
    if (bits & LK_SLICE_UTF8)
        units = buffer_decode_utf8(characters, available, NULL, &valid);
    if (units > limit) {
        *too_long = true;
        return NULL;
    }
    size_t size = available;
    if (bits & LK_SLICE_UTF16) {
        size = utf8_encode_buf16(NULL, 0, wide, available);
    } else if (!(bits & LK_SLICE_UTF8)) {
        size = utf8_encode_buf8(NULL, 0, characters, available);
    } else if (!valid) {
        decoded = js_malloc_rt(JS_GetRuntime(ctx), available * sizeof(*decoded));
        if (!decoded)
            return NULL;
        units = buffer_decode_utf8(characters, available, decoded, &valid);
        if (units > limit) {
            *too_long = true;
            js_free(ctx, decoded);
            return NULL;
        }
        wide = decoded;
        size = utf8_encode_buf16(NULL, 0, wide, units);
    }
    char *text = js_malloc_rt(JS_GetRuntime(ctx), size + 1);
    if (text) {
        if (bits & LK_SLICE_UTF16 || decoded) {
            *length = buffer_utf8_write(text, size, wide, units, true);
        } else if (!(bits & LK_SLICE_UTF8)) {
            *length = buffer_utf8_write(text, size, characters, available, false);
        } else {
            if (size)
                memcpy(text, characters, size);
            text[size] = 0;
            *length = size;
        }
    }
    js_free(ctx, decoded);
    return text;
}

LkValue EncodedSlice__toJSONObject(const EncodedSlice *slice, JSContext *ctx)
{
    size_t length;
    bool too_long;
    char *text = buffer_utf8_of(ctx, *slice, buffer_string_limit(), &length, &too_long);
    if (too_long)
        return lk_own(ctx, buffer_throw_coded(ctx, false, "ERR_STRING_TOO_LONG", "Cannot parse a JSON string longer than 1073741823 characters"));
    if (!text)
        return lk_own(ctx, buffer_throw_allocation_failed(ctx));
    JSValue string = JS_NewStringLen(ctx, text, length);
    uintptr_t bits = (uintptr_t)slice->ptr;
    bool wide = bits & LK_SLICE_UTF16;
    for (size_t i = 0; !wide && (bits & LK_SLICE_UTF8) && i < length; i++)
        wide = (uint8_t)text[i] >= 0x80;
    js_free(ctx, text);
    if (wide && !JS_IsException(string))
        string = lk_widen(ctx, string);
    JSValue result = JS_IsException(string) ? JS_EXCEPTION : json_parse(ctx, string);
    JS_FreeValue(ctx, string);
    return lk_own(ctx, result);
}
