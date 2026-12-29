#ifndef LOKMA_WEBASSEMBLY_MEMORY_H
#define LOKMA_WEBASSEMBLY_MEMORY_H

#include "webassembly.h"

/// Questions about the memory of WebAssembly, answered out of the engine's own records: only for units that are compiled
/// as one piece with the engine.

/// The object of the buffer under `value`, if `value` is a buffer or a view over the memory of a `WebAssembly.Memory`,
/// else NULL.
static inline JSObject *lk_wasm_memory_buffer(LkValue value)
{
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return NULL;
    JSObject *object = JS_VALUE_GET_OBJ(lk_decode(value));
    if (is_typed_array(object->class_id) || object->class_id == JS_CLASS_DATAVIEW)
        object = object->u.typed_array->buffer;
    if (object->class_id != JS_CLASS_ARRAY_BUFFER || !object->u.array_buffer)
        return NULL;
    return object->u.array_buffer->wasm_memory ? object : NULL;
}

/// The bytes of a `WebAssembly.Memory`. False if `value` is none.
static inline bool lk_wasm_memory_extent(LkValue value, uint8_t **bytes, size_t *length)
{
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(lk_decode(value));
    if (object->class_id != JS_CLASS_WASM_MEMORY || !object->u.opaque)
        return false;
    const WasmMemory *memory = object->u.opaque;
    *bytes = memory->data;
    *length = memory->size;
    return true;
}

#endif
