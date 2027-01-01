/// Buffers, typed arrays and DataView for scripts and for quickjs.h, over runtime/ArrayBuffer.c and runtime/JSArrayBufferView.c. In the unit of the engine: these stand in the place of the functions
/// with the same names in library/typed_array.c and image/image.c. Order of the questions and texts are those of today's bodies where they are as in the stock bun.
/// Buffers cannot be immutable here: JavaScriptCore has none, and its compiled code would write into one.
#include "buffers.h"

ArrayBuffer *js_buffer_of(JSValueConst v) { return js_is_object(v) && JSValue_asCell(v)->type == ArrayBufferType ? ((JSArrayBuffer *)(void *)JSValue_asCell(v))->impl : NULL; }
JSArrayBufferView *js_view_cell(JSValueConst v) { return js_is_object(v) && isTypedView(JSValue_asCell(v)->type) ? (JSArrayBufferView *)(void *)JSValue_asCell(v) : NULL; }
static JSArrayBufferView *js_view_at(const JSObject *p) { return (JSArrayBufferView *)(uintptr_t)p; }
ArrayBuffer *js_view_buffer(JSContext *ctx, JSArrayBufferView *a)
{
    ArrayBuffer *b = JSArrayBufferView_possiblySharedBuffer(ctx, a);
    if (!b)
        JS_ThrowOutOfMemory(ctx);
    return b;
}
static uint8_t js_view_type(const JSContext *ctx, int class_id) { return ClassTable_entry(&ctx->rt->classes, (JSClassID)class_id)->typeInfo.type; }

/// The prototype for `new`, owned.
static JSValue js_proto_for(JSContext *ctx, JSValueConst new_target, int class_id)
{
    if (JS_IsUndefined(new_target))
        return js_dup(ctx->class_proto[class_id]);
    JSValue proto = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
    if (JS_IsException(proto) || JS_IsObject(proto))
        return proto;
    JS_FreeValue(ctx, proto);
    JSContext *realm = JS_GetFunctionRealm(ctx, new_target);
    return realm ? js_dup(realm->class_proto[class_id]) : JS_EXCEPTION;
}

/// Births of buffers.
JSValue js_buffer_object(JSContext *ctx, JSValueConst proto, ArrayBuffer *b)
{
    const int class_id = ArrayBuffer_isShared(b) ? JS_CLASS_SHARED_ARRAY_BUFFER : JS_CLASS_ARRAY_BUFFER;
    if (JS_IsUndefined(proto) || proto == ctx->class_proto[class_id])
        return js_dup(JSValue_fromCell(ArrayBuffer_toJS(ctx, b)));
    const ClassTableEntry *entry = ClassTable_entry(&ctx->rt->classes, (JSClassID)class_id);
    Structure *s = StructureCache_structureFor(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(proto), entry->typeInfo, entry->info, 0, 0, NULL);
    return js_dup(JSValue_fromCell(JSArrayBuffer_create(ctx->rt, s, b)));
}
/// Memory of a host: how it is let go.
typedef struct HostMemory { JSRuntime *rt; JSReallocArrayBufferDataFunc *realloc_func; void *opaque; } HostMemory;
static void js_host_memory_free(void *opaque, void *data)
{
    HostMemory *h = opaque;
    if (h->realloc_func)
        h->realloc_func(h->rt, h->opaque, data, 0);
    js_free_rt(h->rt, h);
}
static void js_leave_memory(void *opaque, void *data) { (void)opaque, (void)data; }
/// The hooks are those of the first runtime that had the memory: every runtime of a process has the same.
static ArrayBuffer *js_shared_from_host(JSRuntime *rt, void *data, size_t len, const size_t *max)
{
    return ArrayBuffer_tryCreateSharedFromBytes(data, len, max, rt->sab_funcs.sab_free ? rt->sab_funcs.sab_free : js_leave_memory, rt->sab_funcs.sab_opaque);
}
static ArrayBuffer *js_buffer_new(JSContext *ctx, size_t len, const size_t *max, bool is_shared, const uint8_t *from)
{
    JSRuntime *rt = ctx->rt;
    ArrayBuffer *b;
    if (is_shared && rt->sab_funcs.sab_alloc) {
        size_t room = max ? *max : len;
        void *data = rt->sab_funcs.sab_alloc(rt->sab_funcs.sab_opaque, room ? room : 1);
        if (data)
            memset(data, 0, room);
        b = data ? js_shared_from_host(rt, data, len, max) : NULL;
        if (data && !b && rt->sab_funcs.sab_free)
            rt->sab_funcs.sab_free(rt->sab_funcs.sab_opaque, data);
    } else {
        b = is_shared ? ArrayBuffer_tryCreateShared(rt, len, max) : ArrayBuffer_tryCreate(rt, len, max, !from);
    }
    if (b && from && len)
        memcpy(b->shared ? b->shared->data : b->data, from, len);
    return b;
}
/// Resizable buffers on this core live in a fixed virtual reservation (runtime/ArrayBuffer.h) and cannot relocate through a host reallocator, so adopting a resizable host block copies it into reserved
/// storage and releases the host block through `realloc_func(..., 0)`.
static ArrayBuffer *js_buffer_adopt(JSContext *ctx, uint8_t *data, size_t len, const size_t *max, bool is_shared, JSReallocArrayBufferDataFunc *realloc_func, void *opaque)
{
    JSRuntime *rt = ctx->rt;
    ArrayBuffer *b;
    if (is_shared) {
        b = js_shared_from_host(rt, data, len, max);
        if (b && rt->sab_funcs.sab_dup)
            rt->sab_funcs.sab_dup(rt->sab_funcs.sab_opaque, data);
        return b;
    }
    if (max) {
        b = js_buffer_new(ctx, len, max, false, data);
        if (b)
            realloc_func(rt, opaque, data, 0);
        return b;
    }
    HostMemory *h = js_malloc_rt(rt, sizeof *h);
    if (!h)
        return NULL;
    *h = (HostMemory){ rt, realloc_func, opaque };
    b = ArrayBuffer_tryCreateFromBytes(data, len, js_host_memory_free, h);
    if (!b)
        js_free_rt(rt, h);
    return b;
}
static JSValue js_array_buffer_constructor3(JSContext *ctx, JSValueConst new_target, uint64_t len, uint64_t *max_len, JSClassID class_id, uint8_t *buf, JSReallocArrayBufferDataFunc *realloc_func,
                                            void *opaque, bool alloc_flag)
{
    const bool is_shared = class_id == JS_CLASS_SHARED_ARRAY_BUFFER;
    if (!alloc_flag && buf && max_len && !realloc_func && !is_shared)
        return JS_ThrowInternalError(ctx, "resizable ArrayBuffers require a realloc function");
    JSValue proto = js_proto_for(ctx, new_target, (int)class_id);
    if (JS_IsException(proto))
        return proto;
    size_t max = max_len ? (size_t)*max_len : 0;
    ArrayBuffer *b = len > ArrayBuffer_maximumByteLength || (max_len && *max_len > ArrayBuffer_maximumByteLength) ? NULL
        : alloc_flag || !buf ? js_buffer_new(ctx, len, max_len ? &max : NULL, is_shared, buf) : js_buffer_adopt(ctx, buf, len, max_len ? &max : NULL, is_shared, realloc_func, opaque);
    JSValue made = JS_EXCEPTION;
    if (b) {
        made = js_buffer_object(ctx, proto, b);
        ArrayBuffer_deref(b);
    } else {
        JS_ThrowRangeError(ctx, "Out of memory");
    }
    JS_FreeValue(ctx, proto);
    return made;
}
SharedArrayBufferContents *js_shared_contents_take(JSValueConst v)
{
    ArrayBuffer *b = js_buffer_of(v);
    if (!b || !b->shared)
        return NULL;
    SharedArrayBufferContents_ref(b->shared);
    return b->shared;
}
JSValue js_shared_buffer_new(JSContext *ctx, SharedArrayBufferContents *owned)
{
    ArrayBuffer *b = ArrayBuffer_tryCreateFromShared(owned);
    SharedArrayBufferContents_deref(owned);
    if (!b)
        return JS_ThrowOutOfMemory(ctx);
    JSValue made = js_buffer_object(ctx, JS_UNDEFINED, b);
    ArrayBuffer_deref(b);
    return made;
}

/// Methods of buffers.
static ArrayBuffer *js_buffer_this(JSContext *ctx, JSValueConst v, int class_id)
{
    ArrayBuffer *b = js_buffer_of(v);
    if (b && js_class_of(JS_VALUE_GET_OBJ(v)) == class_id)
        return b;
    JS_ThrowTypeErrorInvalidClass(ctx, class_id);
    return NULL;
}
static JSArrayBuffer *js_get_array_buffer(JSContext *ctx, JSValueConst obj)
{
    if (js_buffer_of(obj))
        return (JSArrayBuffer *)(void *)JSValue_asCell(obj);
    JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_ARRAY_BUFFER);
    return NULL;
}
static bool array_buffer_is_resizable(const JSArrayBuffer *o) { return ArrayBuffer_isResizableOrGrowableShared(o->impl); }
static JSValue js_array_buffer_get_detached(JSContext *ctx, JSValueConst this_val)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, JS_CLASS_ARRAY_BUFFER);
    return b ? js_bool(ArrayBuffer_isDetached(b)) : JS_EXCEPTION;
}
static JSValue js_array_buffer_get_byteLength(JSContext *ctx, JSValueConst this_val, int class_id)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, class_id);
    return b ? js_uint32((uint32_t)ArrayBuffer_byteLength(b)) : JS_EXCEPTION;
}
static JSValue js_array_buffer_get_maxByteLength(JSContext *ctx, JSValueConst this_val, int class_id)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, class_id);
    if (!b)
        return JS_EXCEPTION;
    return js_uint32(ArrayBuffer_isDetached(b) ? 0 : (uint32_t)(ArrayBuffer_isResizableOrGrowableShared(b) ? b->maxByteLength : ArrayBuffer_byteLength(b)));
}
static JSValue js_array_buffer_get_resizable(JSContext *ctx, JSValueConst this_val, int class_id)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, class_id);
    return b ? js_bool(ArrayBuffer_isResizableOrGrowableShared(b)) : JS_EXCEPTION;
}
int JS_PinArrayBuffer(JSValueConst obj, int delta)
{
    ArrayBuffer *b = js_buffer_of(obj);
    if (!b || b->shared)
        return -1;
    b->pinCount += delta;
    return (int)b->pinCount;
}
void JS_DetachArrayBuffer(JSContext *ctx, JSValueConst obj)
{
    ArrayBuffer *b = js_buffer_of(obj);
    if (b && !b->shared)
        ArrayBuffer_detach(ctx->rt, b);
}
int JS_IsImmutableArrayBuffer(JSValueConst obj)
{
    ArrayBuffer *b = js_buffer_of(obj);
    return b && !b->shared ? 0 : -1;
}
/// Refused for `true`: there are none.
int JS_SetImmutableArrayBuffer(JSValueConst obj, bool immutable) { return immutable ? -1 : JS_IsImmutableArrayBuffer(obj); }
uint8_t *JS_GetArrayBuffer(JSContext *ctx, size_t *psize, JSValueConst obj)
{
    JSArrayBuffer *o = js_get_array_buffer(ctx, obj);
    *psize = 0;
    if (!o)
        return NULL;
    if (ArrayBuffer_isDetached(o->impl)) {
        JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
        return NULL;
    }
    *psize = ArrayBuffer_byteLength(o->impl);
    return o->impl->data;
}
static JSValue js_array_buffer_transfer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, JS_CLASS_ARRAY_BUFFER);
    uint64_t size;
    if (!b)
        return JS_EXCEPTION;
    if (argc < 1 || JS_IsUndefined(argv[0]))
        size = ArrayBuffer_byteLength(b);
    else if (js_to_index(ctx, &size, argv[0], "newLength"))
        return JS_EXCEPTION;
    if (ArrayBuffer_isDetached(b))
        return JS_ThrowTypeError(ctx, "Receiver is detached");
    if (b->isWasmMemory)
        return JS_ThrowTypeError(ctx, "Receiver cannot be detached because it is WebAssembly.Memory");
    const bool stays = magic == JS_ARRAY_BUFFER_TRANSFER && ArrayBuffer_isResizableOrGrowableShared(b);
    if (!stays && size > ArrayBuffer_maximumByteLength)
        return JS_ThrowRangeError(ctx, "Out of memory");
    if (stays && size > b->maxByteLength)
        return JS_ThrowRangeError(ctx, "ArrayBuffer transfer failed with new byte length %" PRIu64, size);
    ArrayBuffer *to = ArrayBuffer_tryTransfer(ctx->rt, b, size, stays);
    if (!to)
        return JS_ThrowOutOfMemory(ctx);
    JSValue made = js_buffer_object(ctx, JS_UNDEFINED, to);
    ArrayBuffer_deref(to);
    return made;
}
static JSValue js_array_buffer_resize(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int class_id)
{
    ArrayBuffer *b = js_buffer_this(ctx, this_val, class_id);
    uint64_t len;
    if (!b)
        return JS_EXCEPTION;
    if (!ArrayBuffer_isResizableOrGrowableShared(b))
        return JS_ThrowTypeError(ctx, "%s", b->shared ? "SharedArrayBuffer is not growable" : "ArrayBuffer is not resizable");
    if (js_to_index(ctx, &len, argc > 0 ? argv[0] : JS_UNDEFINED, "newLength"))
        return JS_EXCEPTION;
    if (ArrayBuffer_isDetached(b))
        return JS_ThrowTypeError(ctx, "Receiver is detached");
    const size_t old = ArrayBuffer_byteLength(b);
    GrowFailReason reason = len > b->maxByteLength ? GrowFailReason_InvalidGrowSize : b->shared ? ArrayBuffer_grow(ctx->rt, b, (size_t)len) : ArrayBuffer_resize(ctx->rt, b, (size_t)len);
    if (reason == GrowFailReason_InvalidGrowSize)
        return JS_ThrowRangeError(ctx, "%s failed with new byte length %" PRIu64, b->shared ? "grow" : "ArrayBuffer resize", len);
    if (reason != GrowFailReason_None)
        return JS_ThrowOutOfMemory(ctx);
    js_count_steps(ctx->rt, js_steps_of_bytes(max_int64((int64_t)len, (int64_t)old)));
    return JS_UNDEFINED;
}
static JSValue js_array_buffer_slice(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    const int class_id = magic >> 1;
    ArrayBuffer *b = js_buffer_this(ctx, this_val, class_id), *to;
    int64_t len, start, end;
    if (!b)
        return JS_EXCEPTION;
    if (ArrayBuffer_isDetached(b))
        return JS_ThrowTypeError(ctx, "Receiver is detached");
    len = end = (int64_t)ArrayBuffer_byteLength(b);
    if (JS_ToInt64Clamp(ctx, &start, argc > 0 ? argv[0] : JS_UNDEFINED, 0, len, len) || (argc > 1 && !JS_IsUndefined(argv[1]) && JS_ToInt64Clamp(ctx, &end, argv[1], 0, len, len)))
        return JS_EXCEPTION;
    const int64_t size = max_int64(end - start, 0);
    JSValue ctor = JS_SpeciesConstructor(ctx, this_val, JS_UNDEFINED), made;
    if (JS_IsException(ctor))
        return ctor;
    if (JS_IsUndefined(ctor)) {
        made = js_array_buffer_constructor2(ctx, JS_UNDEFINED, (uint64_t)size, NULL, class_id);
    } else {
        JSValue wanted = js_int64(size);
        made = JS_CallConstructor(ctx, ctor, 1, vc(&wanted));
        JS_FreeValue(ctx, ctor);
    }
    if (JS_IsException(made))
        return made;
    to = js_buffer_this(ctx, made, class_id);
    if (!to)
        goto fail;
    if (js_same_value(ctx, made, this_val)) {
        JS_ThrowTypeError(ctx, "cannot use identical ArrayBuffer");
        goto fail;
    }
    if (ArrayBuffer_isDetached(to)) {
        JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
        goto fail;
    }
    if ((int64_t)ArrayBuffer_byteLength(to) < size) {
        JS_ThrowTypeError(ctx, "new ArrayBuffer is too small");
        goto fail;
    }
    if (ArrayBuffer_isDetached(b)) {
        JS_ThrowTypeError(ctx, "Receiver is detached");
        goto fail;
    }
    const int64_t left = min_int64(size, max_int64((int64_t)ArrayBuffer_byteLength(b) - start, 0));
    if (left)
        memmove(to->data, (char *)b->data + start, (size_t)left);
    return made;
fail:
    JS_FreeValue(ctx, made);
    return JS_EXCEPTION;
}

/// Views: what the doors of borders/doors.h ask.
bool js_view_of(const JSObject *p, JSViewSpan *span)
{
    const JSArrayBufferView *a = js_view_at(p);
    ArrayBuffer *b = JSArrayBufferView_existingBuffer(a);
    *span = (JSViewSpan){ .type = (uint8_t)(js_class_of(p) - JS_CLASS_UINT8C_ARRAY), .isShared = b && b->shared };
    if (JSArrayBufferView_isOutOfBounds(a))
        return false;
    span->vector = a->vector;
    span->length = JSArrayBufferView_length(a);
    span->byteLength = JSArrayBufferView_byteLength(a);
    return true;
}
uint32_t js_view_length(const JSObject *p) { return (uint32_t)JSArrayBufferView_length(js_view_at(p)); }
void *js_view_memory(const JSObject *p) { return JSArrayBufferView_isOutOfBounds(js_view_at(p)) ? NULL : js_view_at(p)->vector; }
bool js_view_may_change_length(const JSObject *p) { return JSArrayBufferView_isResizableOrGrowableShared(js_view_at(p)) || JSArrayBufferView_isOutOfBounds(js_view_at(p)); }
static bool typed_array_is_immutable(JSObject *p) { return (void)p, false; }
static bool typed_array_is_oob(JSObject *p) { return JSArrayBufferView_isOutOfBounds(js_view_at(p)); }
static bool dataview_is_oob(JSObject *p) { return JSArrayBufferView_isOutOfBounds(js_view_at(p)); }
static uint32_t typed_array_length(JSObject *p) { return js_view_length(p); }

static JSValue js_view_buffer_object(JSContext *ctx, JSObject *p)
{
    JSArrayBuffer *o = JSArrayBufferView_possiblySharedJSBuffer(ctx, js_view_at(p));
    return o ? js_dup(JSValue_fromCell(o)) : JS_EXCEPTION;
}
static JSValue js_typed_array_get_buffer(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_typed_array(ctx, this_val);
    return p ? js_view_buffer_object(ctx, p) : JS_EXCEPTION;
}
static JSValue js_typed_array_get_byteLength(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_typed_array(ctx, this_val);
    return p ? js_uint32((uint32_t)JSArrayBufferView_byteLength(js_view_at(p))) : JS_EXCEPTION;
}
static JSValue js_typed_array_get_byteOffset(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_typed_array(ctx, this_val);
    return p ? js_uint32((uint32_t)JSArrayBufferView_byteOffset(js_view_at(p))) : JS_EXCEPTION;
}
JSValue JS_GetTypedArrayBuffer(JSContext *ctx, JSValueConst obj, size_t *pbyte_offset, size_t *pbyte_length, size_t *pbytes_per_element)
{
    JSObject *p = get_typed_array(ctx, obj);
    if (!p)
        return JS_EXCEPTION;
    if (typed_array_is_oob(p))
        return JS_ThrowTypeErrorArrayBufferOOB(ctx);
    JSValue buffer = js_view_buffer_object(ctx, p);
    if (pbyte_offset)
        *pbyte_offset = JSArrayBufferView_byteOffset(js_view_at(p));
    if (pbyte_length)
        *pbyte_length = JSArrayBufferView_byteLength(js_view_at(p));
    if (pbytes_per_element)
        *pbytes_per_element = (size_t)1 << logElementSize(p->cell.type);
    return buffer;
}
/// As JSObjectGetTypedArrayBytesPtr() of JavaScriptCore the view gets its buffer first: later on nothing but detaching moves the elements.
uint8_t *JS_GetUint8Array(JSContext *ctx, size_t *psize, JSValueConst obj)
{
    JSObject *p = get_typed_array(ctx, obj);
    *psize = 0;
    if (!p)
        return NULL;
    if (typed_array_is_oob(p)) {
        JS_ThrowTypeErrorArrayBufferOOB(ctx);
        return NULL;
    }
    if (p->cell.type != Uint8ArrayType && p->cell.type != Uint8ClampedArrayType) {
        JS_ThrowTypeError(ctx, "not a Uint8Array");
        return NULL;
    }
    if (!js_view_buffer(ctx, js_view_at(p)))
        return NULL;
    *psize = JSArrayBufferView_length(js_view_at(p));
    return js_view_at(p)->vector;
}

/// Births of views.
static Structure *js_view_structure(JSContext *ctx, JSValueConst proto, int class_id, bool is_resizable)
{
    const uint8_t type = js_view_type(ctx, class_id);
    if (JS_IsUndefined(proto) || proto == ctx->class_proto[class_id])
        return JSGlobalObject_typedArrayStructure(ctx, type, is_resizable);
    return JSArrayBufferView_structureFor(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(proto), type, is_resizable);
}
JSValue js_view_new(JSContext *ctx, JSValueConst proto, int class_id, JSValueConst buffer, size_t offset, const size_t *length)
{
    ArrayBuffer *b = js_buffer_of(buffer);
    const bool follows = !length && ArrayBuffer_isResizableOrGrowableShared(b);
    size_t rest = follows || ArrayBuffer_byteLength(b) < offset ? 0 : (ArrayBuffer_byteLength(b) - offset) >> logElementSize(js_view_type(ctx, class_id));
    JSArrayBufferView *a = JSArrayBufferView_createWithBuffer(ctx, js_view_structure(ctx, proto, class_id, ArrayBuffer_isResizableOrGrowableShared(b)), b, offset, follows ? NULL : length ? length : &rest);
    return a ? js_dup(JSValue_fromCell(a)) : JS_EXCEPTION;
}
JSValue js_view_new_own(JSContext *ctx, JSValueConst proto, int class_id, size_t length, bool is_filled)
{
    JSArrayBufferView *a = JSArrayBufferView_create(ctx, js_view_structure(ctx, proto, class_id, false), length, is_filled);
    return a ? js_dup(JSValue_fromCell(a)) : JS_EXCEPTION;
}
static JSValue js_new_uint8array(JSContext *ctx, JSValue buffer)
{
    if (JS_IsException(buffer))
        return JS_EXCEPTION;
    JSValue made = js_view_new(ctx, JS_UNDEFINED, JS_CLASS_UINT8_ARRAY, buffer, 0, &(size_t){ ArrayBuffer_byteLength(js_buffer_of(buffer)) });
    JS_FreeValue(ctx, buffer);
    return made;
}
static bool js_is_big(int class_id) { return class_id == JS_CLASS_BIG_INT64_ARRAY || class_id == JS_CLASS_BIG_UINT64_ARRAY; }
static bool js_view_fill_from_list(JSContext *ctx, JSArrayBufferView *dst, size_t offset, JSValueConst list, int64_t count)
{
    int64_t i = 0;
    const JSValue *values;
    uint32_t fast_len;
    if (js_elements_of(list, &values, &fast_len) && (int64_t)fast_len == count) {
        const bool is_big = isBigIntTypedArrayType(dst->object.cell.type);
        for (; i < count; i++) {
            if (js_poll_round(ctx, (uint32_t)i))
                return false;
            JSValue value = values[i];
            if (JSValue_isCell(value) && !(is_big && JSValue_asCell(value)->type == HeapBigIntType))
                break;
            if (!JSArrayBufferView_setIndex(ctx, dst, (uint64_t)(offset + (size_t)i), value))
                return false;
        }
    }
    for (; i < count; i++) {
        JSValue value = js_poll_round(ctx, (uint32_t)i) ? JS_EXCEPTION : JS_GetPropertyUint32(ctx, list, (uint32_t)i);
        if (JS_IsException(value))
            return false;
        bool stored = JSArrayBufferView_setIndex(ctx, dst, (uint64_t)(offset + (size_t)i), value);
        JS_FreeValue(ctx, value);
        if (!stored)
            return false;
    }
    return true;
}
static JSValue js_typed_array_constructor_obj(JSContext *ctx, JSValueConst new_target, JSValueConst obj, int classid)
{
    JSValue made = JS_UNDEFINED, list = JS_UNDEFINED, proto = js_proto_for(ctx, new_target, classid);
    int64_t len;
    if (JS_IsException(proto))
        return proto;
    JSValue iter = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_iterator);
    if (JS_IsException(iter))
        goto fail;
    if (!JS_IsUndefined(iter) && !JS_IsNull(iter)) {
        uint32_t count;
        list = js_array_from_iterator(ctx, &count, obj, iter);
        JS_FreeValue(ctx, iter);
        if (JS_IsException(list))
            goto fail;
        len = count;
    } else {
        if (js_get_length64(ctx, &len, obj))
            goto fail;
        list = js_dup(obj);
    }
    made = js_view_new_own(ctx, proto, classid, (size_t)len, true);
    if (JS_IsException(made) || !js_view_fill_from_list(ctx, js_view_cell(made), 0, list, len))
        goto fail;
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, list);
    return made;
fail:
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, list);
    JS_FreeValue(ctx, made);
    return JS_EXCEPTION;
}
static JSValue js_typed_array_from_ta(JSContext *ctx, JSValueConst new_target, JSValueConst src_obj, int classid, const uint32_t *explicit_len)
{
    JSArrayBufferView *from = js_view_cell(src_obj);
    JSValue made = JS_EXCEPTION, proto = js_proto_for(ctx, new_target, classid);
    if (JS_IsException(proto))
        return proto;
    if (JSArrayBufferView_isOutOfBounds(from)) {
        JS_ThrowTypeErrorArrayBufferOOB(ctx);
    } else if (js_is_big(js_class_of(&from->object)) != js_is_big(classid)) {
        JS_ThrowTypeError(ctx, "Content types of source and new typed array are different");
    } else {
        const uint32_t available = js_view_length(&from->object);
        const uint32_t len = explicit_len ? *explicit_len : available;
        if (len > available) {
            JS_ThrowRangeError(ctx, "length out of bounds");
        } else if (!js_poll_work(ctx, len / 64)) {
            made = js_view_new_own(ctx, proto, classid, len, false);
            if (!JS_IsException(made))
                RELEASE_ASSERT(JSArrayBufferView_setFromTypedArray(ctx, js_view_cell(made), 0, from, 0, len));
        }
    }
    JS_FreeValue(ctx, proto);
    return made;
}
static JSValue js_typed_array_constructor_ta(JSContext *ctx, JSValueConst new_target, JSValueConst src_obj, int classid, uint32_t len)
{
    return js_typed_array_from_ta(ctx, new_target, src_obj, classid, &len);
}
JSValue js_typed_array_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int classid)
{
    const unsigned log = logElementSize(js_view_type(ctx, classid));
    uint64_t len = 0, offset = 0;
    bool follows = false;
    if (argc < 1 || !JS_IsObject(argv[0])) {
        if (argc > 0 && JS_ToIndex(ctx, &len, argv[0]))
            return JS_EXCEPTION;
        JSValue proto = js_proto_for(ctx, new_target, classid);
        if (JS_IsException(proto))
            return proto;
        JSValue made = js_view_new_own(ctx, proto, classid, len, true);
        JS_FreeValue(ctx, proto);
        return made;
    }
    ArrayBuffer *b = js_buffer_of(argv[0]);
    if (!b)
        return js_view_cell(argv[0]) && js_view_cell(argv[0])->object.cell.type != DataViewType ? js_typed_array_from_ta(ctx, new_target, argv[0], classid, NULL)
            : js_typed_array_constructor_obj(ctx, new_target, argv[0], classid);
    if (argc > 1 && js_to_index(ctx, &offset, argv[1], "byteOffset"))
        return JS_EXCEPTION;
    if (offset & (((uint64_t)1 << log) - 1))
        return JS_ThrowRangeError(ctx, "byteOffset modulo TypedArray.BYTES_PER_ELEMENT must be 0");
    const bool has_length = argc > 2 && !JS_IsUndefined(argv[2]);
    if (has_length && JS_ToIndex(ctx, &len, argv[2]))
        return JS_EXCEPTION;
    if (ArrayBuffer_isDetached(b))
        return JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
    const uint64_t byte_length = ArrayBuffer_byteLength(b);
    if (!has_length) {
        follows = ArrayBuffer_isResizableOrGrowableShared(b);
        if (offset > byte_length)
            return JS_ThrowRangeError(ctx, follows ? "byteOffset exceeds source ArrayBuffer byteLength" : "Length out of range of buffer");
        const uint64_t rest = byte_length - offset;
        if (!follows && (rest & (((uint64_t)1 << log) - 1)))
            return JS_ThrowRangeError(ctx, "ArrayBuffer length minus the byteOffset is not a multiple of the element size");
        len = rest >> log;
    } else if (offset > byte_length || len > ((byte_length - offset) >> log)) {
        return JS_ThrowRangeError(ctx, "Length out of range of buffer");
    }
    JSValue proto = js_proto_for(ctx, new_target, classid);
    if (JS_IsException(proto))
        return proto;
    JSValue made;
    if (ArrayBuffer_isDetached(b))
        made = JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
    else if (offset > ArrayBuffer_byteLength(b) || (!follows && len > ((ArrayBuffer_byteLength(b) - offset) >> log)))
        made = JS_ThrowRangeError(ctx, "Length out of range of buffer");
    else
        made = js_view_new(ctx, proto, classid, argv[0], offset, follows ? NULL : &(size_t){ len });
    JS_FreeValue(ctx, proto);
    return made;
}

/// Methods of typed arrays that move elements.
static JSValue js_typed_array_set_internal(JSContext *ctx, JSValueConst dst, JSValueConst src, JSValueConst off)
{
    JSObject *p = get_typed_array(ctx, dst);
    int64_t offset, length, count;
    if (!p || JS_ToInt64Sat(ctx, &offset, off))
        return JS_EXCEPTION;
    if (offset < 0)
        return JS_ThrowRangeError(ctx, "Offset should not be negative");
    if (typed_array_is_oob(p))
        return JS_ThrowTypeErrorArrayBufferOOB(ctx);
    length = js_view_length(p);
    JSValue from = JS_ToObject(ctx, src);
    if (JS_IsException(from))
        return from;
    JSArrayBufferView *a = js_view_cell(from);
    if (a && a->object.cell.type != DataViewType) {
        count = js_view_length(&a->object);
        if (JSArrayBufferView_isOutOfBounds(a))
            JS_ThrowTypeErrorArrayBufferOOB(ctx);
        else if (offset > length - count)
            goto range;
        else if (js_is_big(js_class_of(&a->object)) != js_is_big(js_class_of(p)))
            JS_ThrowTypeError(ctx, "Content types of source and destination typed arrays are different");
        else if (!js_poll_work(ctx, count / 64) && JSArrayBufferView_setFromTypedArray(ctx, js_view_at(p), (size_t)offset, a, 0, (size_t)count))
            goto done;
        goto fail;
    }
    if (js_get_length64(ctx, &count, from))
        goto fail;
    if (offset > length - count) {
    range:
        JS_ThrowRangeError(ctx, "Range consisting of offset and length are out of bounds");
        goto fail;
    }
    if (!js_view_fill_from_list(ctx, js_view_at(p), (size_t)offset, from, count))
        goto fail;
done:
    JS_FreeValue(ctx, from);
    return JS_UNDEFINED;
fail:
    JS_FreeValue(ctx, from);
    return JS_EXCEPTION;
}
static JSValue js_typed_array_with(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSObject *p = get_typed_array(ctx, this_val);
    int64_t index;
    (void)argc;
    if (!p)
        return JS_EXCEPTION;
    if (typed_array_is_oob(p))
        return JS_ThrowTypeErrorArrayBufferOOB(ctx);
    const int64_t len = js_view_length(p);
    if (JS_ToInt64Sat(ctx, &index, argv[0]))
        return JS_EXCEPTION;
    if (index < 0)
        index += len;
    JSValue value = js_is_big(js_class_of(p)) ? JS_ToBigInt(ctx, argv[1]) : JS_ToNumber(ctx, argv[1]);
    if (JS_IsException(value))
        return value;
    const int64_t now = js_view_length(p);
    if (index < 0 || index >= now) {
        JS_FreeValue(ctx, value);
        return JS_ThrowRangeError(ctx, "invalid typed array index");
    }
    JSValue made = js_view_new_own(ctx, JS_UNDEFINED, js_class_of(p), (size_t)len, true);
    if (!JS_IsException(made)) {
        JSArrayBufferView *a = js_view_cell(made);
        bool right = JSArrayBufferView_setFromTypedArray(ctx, a, 0, js_view_at(p), 0, (size_t)min_int64(len, now));
        for (int64_t i = now; right && i < len; i++)
            right = !js_poll_round(ctx, (uint32_t)i) && JSArrayBufferView_setIndex(ctx, a, (uint64_t)i, JS_UNDEFINED);
        if (!right || !JSArrayBufferView_setIndex(ctx, a, (uint64_t)index, value)) {
            JS_FreeValue(ctx, made);
            made = JS_EXCEPTION;
        }
    }
    JS_FreeValue(ctx, value);
    return made;
}
static JSValue js_typed_array_subarray(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSObject *p = get_typed_array(ctx, this_val);
    int start, final;
    if (!p)
        return JS_EXCEPTION;
    const int len = (int)js_view_length(p);
    const int64_t offset = (int64_t)js_view_at(p)->byteOffset;
    final = len;
    if (JS_ToInt32Clamp(ctx, &start, argc > 0 ? argv[0] : JS_UNDEFINED, 0, len, len) || (argc > 1 && !JS_IsUndefined(argv[1]) && JS_ToInt32Clamp(ctx, &final, argv[1], 0, len, len)))
        return JS_EXCEPTION;
    JSValue buffer = js_view_buffer_object(ctx, p);
    if (JS_IsException(buffer))
        return buffer;
    const bool tracks = JSArrayBufferView_isAutoLength(js_view_at(p)) && (argc < 2 || JS_IsUndefined(argv[1]));
    JSValueConst args[4] = { this_val, buffer, js_int64(offset + ((int64_t)start << logElementSize(p->cell.type))), tracks ? JS_UNDEFINED : js_int32(max_int(final - start, 0)) };
    JSValue made = js_typed_array___speciesCreate(ctx, JS_UNDEFINED, tracks ? 3 : 4, args, false);
    JS_FreeValue(ctx, buffer);
    return made;
}

/// DataView.
static JSValue js_dataview_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    ArrayBuffer *b = argc < 1 ? NULL : js_buffer_of(argv[0]);
    uint64_t offset = 0, len;
    bool follows = false;
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "DataView constructor requires at least one argument.");
    if (!b)
        return JS_ThrowTypeError(ctx, "Expected ArrayBuffer for the first argument.");
    if (argc > 1 && js_to_index(ctx, &offset, argv[1], "byteOffset"))
        return JS_EXCEPTION;
    if (ArrayBuffer_isDetached(b))
        return JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
    if (offset > ArrayBuffer_byteLength(b))
        return JS_ThrowRangeError(ctx, "invalid byteOffset");
    const uint64_t rest = ArrayBuffer_byteLength(b) - offset;
    const bool has_length = argc > 2 && !JS_IsUndefined(argv[2]);
    len = rest;
    if (has_length) {
        if (js_to_index(ctx, &len, argv[2], "byteLength"))
            return JS_EXCEPTION;
        if (len > rest)
            return JS_ThrowRangeError(ctx, "invalid byteLength");
    } else {
        follows = ArrayBuffer_isResizableOrGrowableShared(b);
    }
    JSValue proto = js_proto_for(ctx, new_target, JS_CLASS_DATAVIEW), made;
    if (JS_IsException(proto))
        return proto;
    if (ArrayBuffer_isDetached(b))
        made = JS_ThrowTypeErrorDetachedArrayBuffer(ctx);
    else if (offset > ArrayBuffer_byteLength(b) || (has_length && len > ArrayBuffer_byteLength(b) - offset))
        made = JS_ThrowRangeError(ctx, "invalid byteOffset or byteLength");
    else
        made = js_view_new(ctx, proto, JS_CLASS_DATAVIEW, argv[0], offset, follows ? NULL : &(size_t){ len });
    JS_FreeValue(ctx, proto);
    return made;
}
static JSValue js_dataview_get_buffer(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_dataview(ctx, this_val);
    return p ? js_view_buffer_object(ctx, p) : JS_EXCEPTION;
}
static JSValue js_dataview_get_byteLength(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_dataview(ctx, this_val);
    if (!p)
        return JS_EXCEPTION;
    return dataview_is_oob(p) ? JS_ThrowTypeErrorArrayBufferOOB(ctx) : js_uint32((uint32_t)JSArrayBufferView_byteLength(js_view_at(p)));
}
static JSValue js_dataview_get_byteOffset(JSContext *ctx, JSValueConst this_val)
{
    JSObject *p = get_dataview(ctx, this_val);
    if (!p)
        return JS_EXCEPTION;
    return dataview_is_oob(p) ? JS_ThrowTypeErrorArrayBufferOOB(ctx) : js_uint32((uint32_t)JSArrayBufferView_byteOffset(js_view_at(p)));
}
static JSDataView *js_dataview_this(JSContext *ctx, JSValueConst v)
{
    JSArrayBufferView *a = js_view_cell(v);
    if (a && a->object.cell.type == DataViewType)
        return (JSDataView *)a;
    JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_DATAVIEW);
    return NULL;
}
static JSValue js_dataview_getValue(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv, int class_id)
{
    JSDataView *d = js_dataview_this(ctx, this_obj);
    uint64_t at;
    if (!d || js_to_index(ctx, &at, argv[0], "byteOffset"))
        return JS_EXCEPTION;
    JSValue got = JSDataView_getValue(ctx, d, at, js_view_type(ctx, class_id), argc > 1 && JS_ToBool(ctx, argv[1]));
    return js_is_big(class_id) && !JS_IsException(got) ? js_dup(got) : got;
}
static JSValue js_dataview_setValue(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv, int class_id)
{
    JSDataView *d = js_dataview_this(ctx, this_obj);
    uint64_t at;
    if (!d || js_to_index(ctx, &at, argv[0], "byteOffset"))
        return JS_EXCEPTION;
    return JSDataView_setValue(ctx, d, at, js_view_type(ctx, class_id), argv[1], argc > 2 && JS_ToBool(ctx, argv[2])) ? JS_UNDEFINED : JS_EXCEPTION;
}

/// The image of structured clones.
static int JS_WriteTypedArray(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    if (typed_array_is_oob(p)) {
        JS_ThrowTypeErrorArrayBufferOOB(s->ctx);
        return -1;
    }
    JSValue buffer = js_view_buffer_object(s->ctx, p);
    if (JS_IsException(buffer))
        return -1;
    bc_put_u8(s, BC_TAG_TYPED_ARRAY);
    bc_put_u8(s, js_class_of(p) - JS_CLASS_UINT8C_ARRAY);
    bc_put_leb128(s, js_view_length(p));
    bc_put_leb128(s, (uint32_t)js_view_at(p)->byteOffset);
    int written = JS_WriteObjectRec(s, buffer);
    JS_FreeValue(s->ctx, buffer);
    return written ? -1 : 0;
}
static uint32_t js_buffer_most(const ArrayBuffer *b) { return b->hasMaxByteLength ? (uint32_t)b->maxByteLength : UINT32_MAX; }
static int JS_WriteArrayBuffer(BCWriterState *s, JSValueConst obj)
{
    ArrayBuffer *b = js_buffer_of(obj);
    if (ArrayBuffer_isDetached(b)) {
        JS_ThrowTypeErrorDetachedArrayBuffer(s->ctx);
        return -1;
    }
    bc_put_u8(s, BC_TAG_ARRAY_BUFFER);
    bc_put_leb128(s, (uint32_t)ArrayBuffer_byteLength(b));
    bc_put_leb128(s, js_buffer_most(b));
    dbuf_put(&s->dbuf, b->data, ArrayBuffer_byteLength(b));
    return 0;
}
static int JS_WriteSharedArrayBuffer(BCWriterState *s, JSValueConst obj)
{
    ArrayBuffer *b = js_buffer_of(obj);
    bc_put_u8(s, BC_TAG_SHARED_ARRAY_BUFFER);
    bc_put_leb128(s, (uint32_t)ArrayBuffer_byteLength(b));
    bc_put_leb128(s, js_buffer_most(b));
    bc_put_u64(s, (uintptr_t)b->data);
    if (js_resize_array(s->ctx, (void **)&s->sab_tab, sizeof(s->sab_tab[0]), &s->sab_tab_size, s->sab_tab_len + 1))
        return -1;
    s->sab_tab[s->sab_tab_len++] = b->data;
    return 0;
}
