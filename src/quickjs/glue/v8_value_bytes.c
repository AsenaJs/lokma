/// The C++ interface of V8 for addons, beyond what Bun has: the rest of `ArrayBuffer`, `BackingStore` and the views, and
/// `node::Buffer`.

#include "v8.h"

static bool v8_is_class_between(V8Local this, JSClassID first, JSClassID last)
{
    JSClassID id = JS_GetClassID(v8_get(this));
    return id >= first && id <= last;
}

/// `v8::Value::IsTypedArray() const`.
V8_EXPORT bool _ZNK2v85Value12IsTypedArrayEv(V8Local this)
{
    return v8_is_class_between(this, JS_CLASS_UINT8C_ARRAY, JS_CLASS_DATAVIEW - 1);
}

/// `v8::Value::IsArrayBufferView() const`.
V8_EXPORT bool _ZNK2v85Value17IsArrayBufferViewEv(V8Local this)
{
    return v8_is_class_between(this, JS_CLASS_UINT8C_ARRAY, JS_CLASS_DATAVIEW);
}

typedef void V8Deleter(void *data, size_t length, void *hint);

/// Memory of an addon behind a buffer, and how it is given back: `deleter` for a backing store, `release` for a
/// `node::Buffer`.
typedef struct V8Lent {
    V8Deleter *deleter;
    void (*release)(char *data, void *hint);
    size_t length;
    void *hint;
} V8Lent;

static void v8_lent_return(napi_env env, void *data, void *opaque)
{
    V8Lent *lent = opaque;
    if (lent->deleter)
        lent->deleter(data, lent->length, lent->hint);
    else if (lent->release)
        lent->release(data, lent->hint);
    free(lent);
}

static V8Lent *v8_lent_new(V8Lent content)
{
    V8Lent *lent = malloc(sizeof(*lent));
    if (!lent)
        abort();
    *lent = content;
    return lent;
}

/// The caller frees it with `operator delete`.
static V8Store *v8_store_new(const V8Isolate *isolate, JSValue buffer)
{
    v8_store_mark(isolate, v8_realm(isolate), buffer);
    V8Store *store = isolate->allocate(sizeof(*store));
    if (!store)
        abort();
    *store = (V8Store){ .runtime = lk_thread_runtime, .buffer = buffer };
    return store;
}

/// `v8::ArrayBuffer::NewBackingStore(v8::Isolate*, unsigned long, v8::BackingStoreInitializationMode,
/// v8::BackingStoreOnFailureMode)`: a `std::unique_ptr`. With `on_failure` the program ends if there is no
/// memory, otherwise the pointer is null.
V8_EXPORT_INTO(V8Store **, _ZN2v811ArrayBuffer15NewBackingStoreEPNS_7IsolateEmNS_30BackingStoreInitializationModeENS_25BackingStoreOnFailureModeE, V8_BEHIND_4,
    V8Store **result, V8Isolate *isolate, size_t length, int initialization, int on_failure)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    uint8_t *bytes;
    JSValue buffer = napi_array_buffer(ctx, length, JS_CLASS_ARRAY_BUFFER, &bytes);
    if (JS_IsException(buffer)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        if (on_failure)
            v8_fatal("v8::ArrayBuffer::NewBackingStore Out of memory");
        *result = NULL;
        return result;
    }
    *result = v8_store_new(isolate, buffer);
    return result;
}

/// `v8::ArrayBuffer::NewBackingStore(void*, unsigned long, void (*)(void*, unsigned long, void*), void*)`.
V8_EXPORT_INTO(V8Store **, _ZN2v811ArrayBuffer15NewBackingStoreEPvmPFvS1_mS1_ES1_, V8_BEHIND_4, V8Store **result, void *data, size_t length, V8Deleter *deleter,
    void *hint)
{
    V8Isolate *isolate = v8_current();
    V8_UNGATED(v8_realm(isolate));
    napi_value buffer = NULL;
    V8Lent *lent = v8_lent_new((V8Lent){ .deleter = deleter, .length = length, .hint = hint });
    if (napi_create_external_arraybuffer(isolate->env, data, length, v8_lent_return, lent, &buffer) != napi_ok)
        v8_fatal("v8::ArrayBuffer::NewBackingStore failed");
    *result = v8_store_new(isolate, lk_dup((LkValue)(uintptr_t)buffer));
    return result;
}

/// `v8::BackingStore::~BackingStore()`. The memory of the object belongs to the caller.
V8_EXPORT V8Store *_ZN2v812BackingStoreD1Ev(V8Store *this)
{
    if (this->runtime && lk_thread_runtime == this->runtime)
        JS_FreeValueRT(lk_thread_runtime->rt, this->buffer);
    return this;
}

/// `v8::BackingStore::ByteLength() const`.
V8_EXPORT size_t _ZNK2v812BackingStore10ByteLengthEv(const V8Store *this)
{
    const JSArrayBuffer *buffer = napi_array_buffer_of(v8_store_buffer(this));
    return buffer ? buffer->byte_length : 0;
}

/// `v8::ArrayBuffer::New(v8::Isolate*, std::shared_ptr<v8::BackingStore>)`: the buffer that has the bytes of the store,
/// so two calls with one store give the same object while it is not detached.
V8_EXPORT V8Local _ZN2v811ArrayBuffer3NewEPNS_7IsolateESt10shared_ptrINS_12BackingStoreEE(V8Isolate *isolate, const V8SharedStore *store)
{
    return v8_local(isolate, js_dup(v8_store_buffer(store->store)));
}

/// `v8::ArrayBuffer::ByteLength() const`.
V8_EXPORT size_t _ZNK2v811ArrayBuffer10ByteLengthEv(V8Local this)
{
    const JSArrayBuffer *buffer = napi_array_buffer_of(v8_get(this));
    return buffer ? buffer->byte_length : 0;
}

/// `v8::ArrayBuffer::Data() const`.
V8_EXPORT void *_ZNK2v811ArrayBuffer4DataEv(V8Local this)
{
    const JSArrayBuffer *buffer = napi_array_buffer_of(v8_get(this));
    return buffer ? buffer->data : NULL;
}

/// `v8::ArrayBuffer::WasDetached() const`.
V8_EXPORT bool _ZNK2v811ArrayBuffer11WasDetachedEv(V8Local this)
{
    const JSArrayBuffer *buffer = napi_array_buffer_of(v8_get(this));
    return buffer && buffer->detached;
}

/// `v8::ArrayBuffer::IsDetachable() const`.
V8_EXPORT bool _ZNK2v811ArrayBuffer12IsDetachableEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_ARRAY_BUFFER) && !napi_array_buffer_of(v8_get(this))->wasm_memory;
}

/// Moves the bytes of a buffer that a store keeps to a new one, which takes over the memory and whoever frees it, and
/// leaves the new one in the old. `transfer` of the engine would not do: it frees the memory of an empty buffer at once,
/// and copies what is pinned.
static void v8_store_move(const V8Isolate *isolate, JSContext *ctx, JSValueConst buffer)
{
    JSArrayBuffer *from = napi_array_buffer_of(buffer);
    JSProperty *property;
    if (!from || from->detached || from->shared || from->immutable || from->wasm_memory
        || !find_own_property(&property, JS_VALUE_GET_OBJ(buffer), isolate->store_key))
        return;
    V8_UNGATED(ctx);
    uint64_t most = from->max_byte_length;
    JSValue to = js_array_buffer_constructor3(ctx, JS_UNDEFINED, from->byte_length, array_buffer_is_resizable(from) ? &most : NULL,
        JS_CLASS_ARRAY_BUFFER, from->data, from->realloc_func, from->opaque, false);
    if (JS_IsException(to)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    if (from->realloc_func == napi_bytes_realloc)
        JSC__JSObject__markAsUntransferable(lk_peek(to), ctx);
    from->realloc_func = NULL;
    from->opaque = NULL;
    v8_store_mark(isolate, ctx, to);
    napi_hidden_set(ctx, buffer, isolate->store_key, to);
}

/// `v8::ArrayBuffer::Detach(v8::Local<v8::Value>)`. A key is for memory of WebAssembly.
V8_EXPORT V8MaybeBool _ZN2v811ArrayBuffer6DetachENS_5LocalINS_5ValueEEE(V8Local this, V8Local key)
{
    const V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    const JSArrayBuffer *bytes = napi_array_buffer_of(v8_get(this));
    if (bytes && bytes->wasm_memory)
        return (V8MaybeBool){ true, false };
    v8_store_move(isolate, ctx, v8_get(this));
    JS_DetachArrayBuffer(ctx, v8_get(this));
    return (V8MaybeBool){ true, true };
}

/// The memory that a view shows. Null for any other value, and for a view that reaches out of its buffer.
static uint8_t *v8_view_bytes(V8Local this, size_t *length)
{
    *length = 0;
    if (!_ZNK2v85Value17IsArrayBufferViewEv(this))
        return NULL;
    size_t offset;
    v8_view_range(this, &offset, length);
    uint8_t *data = js_fields(js_fields(v8_array_view(this), typed_array)->buffer, array_buffer)->data;
    return data ? data + offset : NULL;
}

/// `v8::ArrayBufferView::CopyContents(void*, unsigned long)`.
V8_EXPORT size_t _ZN2v815ArrayBufferView12CopyContentsEPvm(V8Local this, void *to, size_t room)
{
    size_t length;
    const uint8_t *bytes = v8_view_bytes(this, &length);
    if (length > room)
        length = room;
    if (length)
        memcpy(to, bytes, length);
    return length;
}

/// `v8::ArrayBufferView::HasBuffer() const`: every view of the engine has one.
V8_EXPORT bool _ZNK2v815ArrayBufferView9HasBufferEv(V8Local this)
{
    return true;
}

/// `v8::TypedArray::Length()`.
V8_EXPORT size_t _ZN2v810TypedArray6LengthEv(V8Local this)
{
    size_t offset, length;
    v8_view_range(this, &offset, &length);
    return length >> typed_array_size_log2(js_class_of(v8_array_view(this)));
}

#define V8_TYPED_ARRAY(name, type)                                                                                           \
    V8_EXPORT V8Local _ZN2v8##name##3NewENS_5LocalINS_11ArrayBufferEEEmm(V8Local buffer, size_t offset, size_t length)     \
    {                                                                                                                       \
        return v8_typed_array_new(buffer, offset, length, JS_TYPED_ARRAY_##type);                                          \
    }

/// `v8::Int8Array::New(v8::Local<v8::ArrayBuffer>, unsigned long, unsigned long)` and the other views.
V8_TYPED_ARRAY(9Int8Array, INT8)
V8_TYPED_ARRAY(17Uint8ClampedArray, UINT8C)
V8_TYPED_ARRAY(10Int16Array, INT16)
V8_TYPED_ARRAY(11Uint16Array, UINT16)
V8_TYPED_ARRAY(10Int32Array, INT32)
V8_TYPED_ARRAY(12Float16Array, FLOAT16)
V8_TYPED_ARRAY(12Float32Array, FLOAT32)
V8_TYPED_ARRAY(12Float64Array, FLOAT64)
V8_TYPED_ARRAY(13BigInt64Array, BIG_INT64)
V8_TYPED_ARRAY(14BigUint64Array, BIG_UINT64)

/// `v8::DataView::New(v8::Local<v8::ArrayBuffer>, unsigned long, unsigned long)`.
V8_EXPORT V8Local _ZN2v88DataView3NewENS_5LocalINS_11ArrayBufferEEEmm(V8Local buffer, size_t offset, size_t length)
{
    V8Isolate *isolate = v8_current();
    V8_UNGATED(v8_realm(isolate));
    napi_value view = NULL;
    napi_create_dataview(isolate->env, length, v8_to_napi(buffer), offset, &view);
    return v8_from_napi(isolate, view);
}

/// `node::Buffer::HasInstance(v8::Local<v8::Value>)`: any view, as in Node.
V8_EXPORT bool _ZN4node6Buffer11HasInstanceEN2v85LocalINS1_5ValueEEE(V8Local value)
{
    return _ZNK2v85Value17IsArrayBufferViewEv(value);
}

/// `node::Buffer::HasInstance(v8::Local<v8::Object>)`.
V8_EXPORT bool _ZN4node6Buffer11HasInstanceEN2v85LocalINS1_6ObjectEEE(V8Local value)
{
    return _ZNK2v85Value17IsArrayBufferViewEv(value);
}

/// `node::Buffer::Data(v8::Local<v8::Value>)`.
V8_EXPORT char *_ZN4node6Buffer4DataEN2v85LocalINS1_5ValueEEE(V8Local value)
{
    size_t length;
    return (char *)v8_view_bytes(value, &length);
}

/// `node::Buffer::Data(v8::Local<v8::Object>)`.
V8_EXPORT char *_ZN4node6Buffer4DataEN2v85LocalINS1_6ObjectEEE(V8Local value)
{
    return _ZN4node6Buffer4DataEN2v85LocalINS1_5ValueEEE(value);
}

/// `node::Buffer::Length(v8::Local<v8::Value>)`.
V8_EXPORT size_t _ZN4node6Buffer6LengthEN2v85LocalINS1_5ValueEEE(V8Local value)
{
    size_t length;
    v8_view_bytes(value, &length);
    return length;
}

/// `node::Buffer::Length(v8::Local<v8::Object>)`.
V8_EXPORT size_t _ZN4node6Buffer6LengthEN2v85LocalINS1_6ObjectEEE(V8Local value)
{
    return _ZN4node6Buffer6LengthEN2v85LocalINS1_5ValueEEE(value);
}

/// `node::Buffer::New(v8::Isolate*, unsigned long)`.
V8_EXPORT V8Local _ZN4node6Buffer3NewEPN2v87IsolateEm(V8Isolate *isolate, size_t length)
{
    V8_UNGATED(v8_realm(isolate));
    napi_value buffer = NULL;
    napi_create_buffer(isolate->env, length, NULL, &buffer);
    return v8_from_napi(isolate, buffer);
}

/// `node::Buffer::Copy(v8::Isolate*, char const*, unsigned long)`.
V8_EXPORT V8Local _ZN4node6Buffer4CopyEPN2v87IsolateEPKcm(V8Isolate *isolate, const char *data, size_t length)
{
    V8_UNGATED(v8_realm(isolate));
    napi_value buffer = NULL;
    napi_create_buffer_copy(isolate->env, length, data, NULL, &buffer);
    return v8_from_napi(isolate, buffer);
}

/// `node::Buffer::New(v8::Isolate*, char*, unsigned long, void (*)(char*, void*), void*)`: over the memory of the addon.
V8_EXPORT V8Local _ZN4node6Buffer3NewEPN2v87IsolateEPcmPFvS4_PvES5_(V8Isolate *isolate, char *data, size_t length,
    void (*release)(char *data, void *hint), void *hint)
{
    V8_UNGATED(v8_realm(isolate));
    napi_value buffer = NULL;
    V8Lent *lent = v8_lent_new((V8Lent){ .release = release, .length = length, .hint = hint });
    if (napi_create_external_buffer(isolate->env, length, data, v8_lent_return, lent, &buffer) != napi_ok)
        v8_lent_return(isolate->env, data, lent);
    return v8_from_napi(isolate, buffer);
}

static void v8_free_bytes(char *data, void *hint)
{
    ((void (*)(void *))hint)(data);
}

/// `node::Buffer::New(v8::Isolate*, char*, unsigned long)`: takes memory of `malloc`.
V8_EXPORT V8Local _ZN4node6Buffer3NewEPN2v87IsolateEPcm(V8Isolate *isolate, char *data, size_t length)
{
    return _ZN4node6Buffer3NewEPN2v87IsolateEPcmPFvS4_PvES5_(isolate, data, length, v8_free_bytes, (void *)isolate->deallocate);
}
