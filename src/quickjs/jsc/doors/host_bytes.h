/// The memory of buffers and views as `glue/` and `wasm/` ask for it, the same names on both cores: part 4.K9. Today's bodies are in `engine/doors_bytes_today.h`, those of the new core in
/// `host_bytes.c`.
///
/// What js_bytes_of() fills is true until a script runs, a buffer changes or something is born. Whoever needs the memory longer pins the object first and asks for the bytes afterwards: on the new
/// core a small view has its elements in the heap, and pinning gives it a buffer, which moves them. A pinned memory stays where it is and stays readable for as many bytes as it had, also when the
/// buffer is detached, made smaller or its object dies. What a script sees of the buffer changes nevertheless, so a length that was asked for before the pin is stale.
#ifndef LOKMA_DOORS_HOST_BYTES_H
#define LOKMA_DOORS_HOST_BYTES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct JSObject JSObject;
typedef struct JSBytes {
    /// The object that was asked about.
    const JSObject *object;
    /// The first byte. NULL if the buffer is detached. With a length of 0 it is not to be read.
    uint8_t *data;
    /// Bytes that may be read now; 0 for a view that is out of bounds.
    size_t length;
    /// Of a view: where it was made to begin, in bounds or not, and the bytes that it was made with, 0 if it follows the buffer. 0 for a buffer.
    size_t offset, fixed_length;
    /// Of the buffer; without a limit of its own `max_length` is `buffer_length`.
    size_t buffer_length, max_length;
    bool is_view, is_detached, is_out_of_bounds, is_shared, is_resizable, is_immutable, is_wasm, follows;
} JSBytes;
typedef struct JSBytesPin JSBytesPin;
struct WasmMemory;
typedef void JSForgetWasm(JSRuntime *rt, struct WasmMemory *memory);

#ifdef LOKMA_CORE
#include "buffers.h"
bool js_is_buffer(const JSObject *p), js_is_view(const JSObject *p);
/// False if `p` is NULL, no buffer and no view; then all is 0.
bool js_bytes_of(const JSObject *p, JSBytes *out);
/// A view of the new core has no buffer until somebody asks for one.
bool js_view_has_buffer(const JSObject *view);
/// The object of the buffer, borrowed. It may be made here: the elements move, and all that was read before is stale. NULL: an exception.
JSObject *js_buffer_of_view(JSContext *ctx, JSObject *view);
/// The same, borrowed, without making anything: NULL if the view has no buffer, or if nobody has asked for its object or that has died.
JSObject *js_living_buffer(const JSObject *view);
/// Detaches also what is pinned: the memory goes on for those who hold it. Not for shared buffers.
void js_bytes_detach(JSContext *ctx, JSObject *buffer);
/// What was given with the memory, if `func` frees it; else NULL.
void *js_bytes_owner(const JSObject *buffer, JSReallocArrayBufferDataFunc *func);
/// The buffer does not free its memory any more. For one that is not pinned and has an owner, and before js_bytes_detach().
void js_bytes_disown(JSRuntime *rt, JSObject *buffer);
/// The same memory in a new buffer, the old one is detached. For buffers that are not shared, detached, immutable or of WebAssembly. An exception leaves the old one as it was.
JSValue js_bytes_move(JSContext *ctx, JSObject *buffer);
/// Holds the memory under a buffer or a view. NULL without an exception: it is detached, or there is no memory. The holder keeps `p` alive until the pin is given back, or until the runtime ends.
JSBytesPin *js_bytes_pin(JSRuntime *rt, JSObject *p);
/// Somebody else reads the bytes as they are now, under the same pin, which still ends once.
void js_bytes_pin_again(JSBytesPin *pin);
void js_bytes_unpin(JSRuntime *rt, JSBytesPin *pin);
/// The last pin has gone: what a detached buffer had is given back. For js_bytes_unpin() and JS_PinArrayBuffer().
void js_bytes_let_go(JSRuntime *rt, ArrayBuffer *b);
bool js_bytes_is_pinned(const JSObject *buffer);
/// How much memory all buffers of the runtime have.
size_t js_buffers_size(JSRuntime *rt);
/// The buffer shows a WebAssembly.Memory and answers so for good, detached or not. `forget` is called with it when the buffer ends.
void js_buffer_set_wasm(JSRuntime *rt, JSObject *buffer, struct WasmMemory *memory, JSForgetWasm *forget);
/// Of a buffer or of a view, NULL for any other object.
struct WasmMemory *js_buffer_wasm(const JSObject *p);
/// The bytes have moved, and nobody holds the old ones: only so that whoever frees them is told of the new ones. js_bytes_detach() comes next.
void js_buffer_has_moved(JSObject *buffer, void *data);
/// As js_view_new(), but the view may lie behind the end of a buffer that can grow so far. It is out of bounds until then.
JSValue js_view_new_beyond(JSContext *ctx, JSValueConst proto, int class_id, JSValueConst buffer, size_t offset, const size_t *length);
#endif
#endif
