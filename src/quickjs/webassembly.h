#ifndef LOKMA_WEBASSEMBLY_H
#define LOKMA_WEBASSEMBLY_H

#include "lokma.h"

/// What the rest of Lokma asks about the engine's WebAssembly. The questions about memory are answered here, out of the
/// engine's own records. Everything that would keep its code in an executable is in `glue/webassembly.c`, which only a
/// realm that reads `WebAssembly` reaches, so that `--sealed` can leave it out of a program that never names it.

/// `Bun__WebAssembly__object` of src/runtime/webcore/web_assembly.rs: asks whether the executable has WebAssembly and
/// gives the object of the realm of `ctx`.
LkValue Bun__WebAssembly__object(JSContext *ctx);
/// Its second half, which makes the object. Behind the check of `--trim`.
LkValue lk_web_assembly_create(JSContext *ctx);
/// Whether `BUN_JSC_useWasm=0` was given.
bool lk_wasm_is_off(void);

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
    return js_is_wasm_memory(object->u.array_buffer->realloc_func) ? object : NULL;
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
