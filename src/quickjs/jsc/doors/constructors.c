/// Which constructor of the library a function in C is: JSObject_constantFunction(). In the unit of the engine, because these functions have no name outside of it.
#include "ConstantFunctions.h"
#include "executable.h"
#include "thunks.h"

ConstantFunction JSObject_constantFunction(const JSObject *function, uint8_t *typedArrayType)
{
    const JSCell *executable = function->cell.type == JSFunctionType ? JSFunction_executable((const JSFunction *)(const void *)function) : NULL;
    if (!executable || executable->type != NativeExecutableType)
        return ConstantFunction_None;
    const NativeExecutable *e = (const NativeExecutable *)(const void *)executable;
    static const struct { const void *target; int16_t magic; uint8_t which; } rows[] = {
        { js_array_constructor, 0, ConstantFunction_Array }, { js_number_constructor, 0, ConstantFunction_Number }, { js_boolean_constructor, 0, ConstantFunction_Boolean },
        { js_string_constructor, 0, ConstantFunction_String }, { js_regexp_constructor, 0, ConstantFunction_RegExp }, { js_map_constructor, 0, ConstantFunction_Map },
        { js_map_constructor, MAGIC_SET, ConstantFunction_Set }, { js_map_constructor, MAGIC_WEAK, ConstantFunction_WeakMap }, { js_map_constructor, MAGIC_SET | MAGIC_WEAK, ConstantFunction_WeakSet },
        { js_proxy_constructor, 0, ConstantFunction_Proxy }, { js_array_buffer_constructor, 0, ConstantFunction_ArrayBuffer }, { js_shared_array_buffer_constructor, 0, ConstantFunction_SharedArrayBuffer },
        { js_symbol_constructor, 0, ConstantFunction_Symbol }, { js_object_constructor, 0, ConstantFunction_Object },
    };
    for (size_t i = 0; i < countof(rows); i++)
        if (e->target.any == rows[i].target && e->magic == rows[i].magic)
            return rows[i].which;
    static const uint8_t views[][2] = {
        { JS_CLASS_INT8_ARRAY, Int8ArrayType }, { JS_CLASS_UINT8_ARRAY, Uint8ArrayType }, { JS_CLASS_UINT8C_ARRAY, Uint8ClampedArrayType }, { JS_CLASS_INT16_ARRAY, Int16ArrayType }, { JS_CLASS_UINT16_ARRAY, Uint16ArrayType },
        { JS_CLASS_INT32_ARRAY, Int32ArrayType }, { JS_CLASS_UINT32_ARRAY, Uint32ArrayType }, { JS_CLASS_FLOAT16_ARRAY, Float16ArrayType }, { JS_CLASS_FLOAT32_ARRAY, Float32ArrayType }, { JS_CLASS_FLOAT64_ARRAY, Float64ArrayType },
        { JS_CLASS_BIG_INT64_ARRAY, BigInt64ArrayType }, { JS_CLASS_BIG_UINT64_ARRAY, BigUint64ArrayType },
    };
    for (size_t i = 0; e->target.any == (const void *)js_typed_array_constructor && i < countof(views); i++) {
        if (e->magic == views[i][0])
            return *typedArrayType = views[i][1], ConstantFunction_TypedArray;
    }
    return ConstantFunction_None;
}
