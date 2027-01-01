/// What the library, the image and `glue/` ask about buffers and views on the new core, over runtime/ArrayBuffer.h and runtime/JSArrayBufferView.h. The functions of quickjs.h and those that
/// library/typed_array.c has under the same name have their bodies in buffers.c.
#ifndef LOKMA_DOORS_BUFFERS_H
#define LOKMA_DOORS_BUFFERS_H
#include "JSArrayBufferView.h"
#include "StructureCache.h"
#include "ClassTable.h"

/// NULL if `v` is no ArrayBuffer and no SharedArrayBuffer. Its fields are those of ArrayBuffer in borders/layout.h: `data` (NULL when detached), ArrayBuffer_byteLength(), `shared`, `pinCount`, `isWasmMemory`.
ArrayBuffer *js_buffer_of(JSValueConst v);
/// NULL if `v` is no typed array and no DataView.
JSArrayBufferView *js_view_cell(JSValueConst v);
/// The buffer of a view, made if the view has none yet: then its elements move, so a pointer to them taken before is stale. NULL: an exception.
ArrayBuffer *js_view_buffer(JSContext *ctx, JSArrayBufferView *a);
/// The object of a buffer; the count of the caller stays the caller's. With `proto` JS_UNDEFINED the one of the realm.
JSValue js_buffer_object(JSContext *ctx, JSValueConst proto, ArrayBuffer *b);
/// A view of the class `class_id` over the buffer object `buffer`. `length` counts elements, of a DataView bytes; NULL follows the length of a buffer that can change its size. `proto` as above.
JSValue js_view_new(JSContext *ctx, JSValueConst proto, int class_id, JSValueConst buffer, size_t offset, const size_t *length);
/// A typed array with memory of its own, without a buffer until somebody asks for it. With `is_filled` false the caller writes every element before anything else happens.
JSValue js_view_new_own(JSContext *ctx, JSValueConst proto, int class_id, size_t length, bool is_filled);
/// Shared memory between runtimes: the contents with one count for the receiver, who gives it to js_shared_buffer_new() of the other runtime or ends it with SharedArrayBufferContents_deref().
/// All of them see grow(). NULL if `v` is no SharedArrayBuffer.
SharedArrayBufferContents *js_shared_contents_take(JSValueConst v);
JSValue js_shared_buffer_new(JSContext *ctx, SharedArrayBufferContents *owned);
#endif
