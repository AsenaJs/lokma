/// The memory of buffers and views for the host: the bodies of the new core, over runtime/ArrayBuffer.h and runtime/JSArrayBufferView.h. The contract is in host_bytes.h.
#include "host.h"

static ArrayBuffer *bufferOf(const JSObject *p) { return ((const JSArrayBuffer *)(const void *)p)->impl; }
static const JSArrayBufferView *viewOf(const JSObject *p) { return (const JSArrayBufferView *)(const void *)p; }
bool js_is_buffer(const JSObject *p) { return p->cell.type == ArrayBufferType; }
bool js_is_view(const JSObject *p) { return isTypedView(p->cell.type); }
static void describeBuffer(JSBytes *out, const ArrayBuffer *b)
{
    out->buffer_length = ArrayBuffer_byteLength(b);
    out->max_length = ArrayBuffer_isResizableOrGrowableShared(b) ? b->maxByteLength : out->buffer_length;
    out->is_detached = ArrayBuffer_isDetached(b);
    out->is_shared = ArrayBuffer_isShared(b);
    out->is_resizable = ArrayBuffer_isResizableOrGrowableShared(b);
    out->is_wasm = b->isWasmMemory;
}
bool js_bytes_of(const JSObject *p, JSBytes *out)
{
    *out = (JSBytes){ 0 };
    if (!p)
        return false;
    out->object = p;
    if (js_is_buffer(p)) {
        const ArrayBuffer *b = bufferOf(p);
        describeBuffer(out, b);
        out->data = b->data;
        out->length = out->buffer_length;
        return true;
    }
    if (!js_is_view(p)) {
        out->object = NULL;
        return false;
    }
    const JSArrayBufferView *a = viewOf(p);
    const ArrayBuffer *b = JSArrayBufferView_existingBuffer(a);
    out->is_view = true;
    out->offset = a->byteOffset;
    out->follows = JSArrayBufferView_isAutoLength(a);
    out->fixed_length = out->follows ? 0 : a->length << logElementSize(p->cell.type);
    if (b) {
        describeBuffer(out, b);
    } else {
        out->buffer_length = out->max_length = out->fixed_length;
    }
    out->is_out_of_bounds = JSArrayBufferView_isOutOfBounds(a);
    if (!out->is_out_of_bounds)
        out->length = JSArrayBufferView_byteLength(a);
    out->data = !b ? a->vector : out->is_detached ? NULL : (uint8_t *)b->data + (out->offset < out->buffer_length ? out->offset : out->buffer_length);
    return true;
}
bool js_view_has_buffer(const JSObject *view) { return JSArrayBufferView_hasArrayBuffer(viewOf(view)); }
JSObject *js_buffer_of_view(JSContext *ctx, JSObject *view) { return &JSArrayBufferView_possiblySharedJSBuffer(ctx, (JSArrayBufferView *)(void *)view)->object; }
JSObject *js_living_buffer(const JSObject *view)
{
    const ArrayBuffer *b = JSArrayBufferView_existingBuffer(viewOf(view));
    return b && b->wrapper ? (JSObject *)(void *)Weak_get(b->wrapper) : NULL;
}

/// A pin counts the buffer, so its struct outlives the cells. `rests` is what a detached buffer had while somebody held it, one list for all pins of the buffer.
typedef struct Rest { struct Rest *next; ArrayBuffer *of, *memory; } Rest;
struct JSBytesPin { ArrayBuffer *buffer; };
static _Thread_local Rest *rests;
static void keepRest(VM *vm, ArrayBuffer *of, ArrayBuffer *memory)
{
    Rest *rest = js_malloc_rt(vm, sizeof *rest);
    RELEASE_ASSERT(rest && memory);
    *rest = (Rest){ rests, of, memory };
    rests = rest;
}
JSBytesPin *js_bytes_pin(JSRuntime *rt, JSObject *p)
{
    ArrayBuffer *b = js_is_view(p) ? JSArrayBufferView_possiblySharedBuffer(JSCell_structure(&p->cell)->realm, (JSArrayBufferView *)(void *)p) : bufferOf(p);
    if (!b || ArrayBuffer_isDetached(b))
        return NULL;
    JSBytesPin *pin = js_malloc_rt(rt, sizeof *pin);
    if (!pin)
        return NULL;
    pin->buffer = b;
    ArrayBuffer_ref(b);
    b->pinCount++;
    return pin;
}
void js_bytes_let_go(JSRuntime *rt, ArrayBuffer *b)
{
    for (Rest **at = &rests; *at;) {
        Rest *rest = *at;
        if (rest->of != b) {
            at = &rest->next;
            continue;
        }
        *at = rest->next;
        ArrayBuffer_deref(rest->memory);
        js_free_rt(rt, rest);
    }
}
/// The memory of a buffer never moves here.
void js_bytes_pin_again(JSBytesPin *pin) { (void)pin; }
void js_bytes_unpin(JSRuntime *rt, JSBytesPin *pin)
{
    ArrayBuffer *b = pin->buffer;
    js_free_rt(rt, pin);
    RELEASE_ASSERT(b->pinCount);
    if (!--b->pinCount)
        js_bytes_let_go(rt, b);
    ArrayBuffer_deref(b);
}
bool js_bytes_is_pinned(const JSObject *buffer) { return bufferOf(buffer)->pinCount; }

/// The transfer of JavaScriptCore copies what is pinned. The host moves it: the address stays the same for those who hold it.
static ArrayBuffer *moveContents(VM *vm, ArrayBuffer *b)
{
    const uint32_t pins = b->pinCount;
    const bool isWasm = b->isWasmMemory;
    b->pinCount = 0;
    b->isWasmMemory = false;
    ArrayBuffer *to = ArrayBuffer_tryTransfer(vm, b, b->sizeInBytes, true);
    b->pinCount = pins;
    b->isWasmMemory = isWasm;
    return to;
}
void js_bytes_detach(JSContext *ctx, JSObject *buffer)
{
    ArrayBuffer *b = bufferOf(buffer);
    if (ArrayBuffer_isDetached(b))
        return;
    if (!b->pinCount) {
        ArrayBuffer_detach(ctx->rt, b);
        return;
    }
    keepRest(ctx->rt, b, moveContents(ctx->rt, b));
}
JSValue js_bytes_move(JSContext *ctx, JSObject *buffer)
{
    ArrayBuffer *b = bufferOf(buffer);
    ArrayBuffer *to = moveContents(ctx->rt, b);
    if (!to)
        return JS_ThrowOutOfMemory(ctx);
    if (b->pinCount) {
        keepRest(ctx->rt, b, to);
        ArrayBuffer_ref(to);
    }
    JSValue made = js_buffer_object(ctx, JS_UNDEFINED, to);
    ArrayBuffer_deref(to);
    return made;
}
void *js_bytes_owner(const JSObject *buffer, JSReallocArrayBufferDataFunc *func)
{
    const ArrayBuffer *b = bufferOf(buffer);
    const HostMemory *h = !b->shared && b->data && b->destructor == js_host_memory_free ? b->opaque_ : NULL;
    return h && h->realloc_func == func ? h->opaque : NULL;
}
void js_bytes_disown(JSRuntime *rt, JSObject *buffer)
{
    ArrayBuffer *b = bufferOf(buffer);
    HostMemory *h = b->opaque_;
    b->destructor = js_leave_memory;
    b->opaque_ = NULL;
    js_free_rt(rt, h);
}
JSValue js_view_new_beyond(JSContext *ctx, JSValueConst proto, int class_id, JSValueConst buffer, size_t offset, const size_t *length)
{
    ArrayBuffer *b = js_buffer_of(buffer);
    if (!ArrayBuffer_isResizableOrGrowableShared(b))
        return js_view_new(ctx, proto, class_id, buffer, offset, length);
    JSArrayBufferView *a = JSArrayBufferView_createUpTo(ctx, js_view_structure(ctx, proto, class_id, true), b, offset, length, b->maxByteLength);
    return a ? js_dup(JSValue_fromCell(a)) : JS_EXCEPTION;
}
size_t js_buffers_size(JSRuntime *rt) { return VM_arrayBuffers(rt)->bytes; }
void js_buffer_set_wasm(JSRuntime *rt, JSObject *buffer, struct WasmMemory *memory, JSForgetWasm *forget) { ArrayBuffer_setWasmMemory(rt, bufferOf(buffer), memory, (void (*)(VM *, void *))forget); }
struct WasmMemory *js_buffer_wasm(const JSObject *p)
{
    const ArrayBuffer *b = js_is_buffer(p) ? bufferOf(p) : js_is_view(p) ? JSArrayBufferView_existingBuffer(viewOf(p)) : NULL;
    return b ? ArrayBuffer_wasmMemory(b) : NULL;
}
void js_buffer_has_moved(JSObject *buffer, void *data) { bufferOf(buffer)->data = data; }
