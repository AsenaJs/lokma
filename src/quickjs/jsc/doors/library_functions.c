/// The functions of the library that are scripts, as in JavaScriptCore (builtins/BuiltinExecutables.cpp, two-clause BSD): a property that names a function in C gets the script in its place, when somebody
/// reads it for the first time. The texts are ours, from ECMA-262: jsc/builtins/*.js. In the unit of the engine.
#include "jsc/builtins/builtin_texts.h"
#include "jsc/bytecode/BytecodeIntrinsicRegistry.h"
#include "Births.h"
#include "JSOrderedHashTable.h"

/// For tests: LOKMA_LIBRARY=c keeps the functions in C.
static bool js_library_is_scripts(void)
{
    static int8_t known;
    if (!known) {
        const char *set = getenv("LOKMA_LIBRARY");
        known = set && !strcmp(set, "c") ? -1 : 1;
    }
    return known > 0;
}

/// The function of a text, in the realm `ctx`. Its text is compiled now; the bytecode of the program around it dies with the next collection.
static JSValue js_library_compile(JSContext *ctx, const BuiltinText *b)
{
    JSValue made = __JS_EvalInternal(ctx, JS_UNDEFINED, b->text, b->size, "native", 1, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT | JS_EVAL_FLAG_LIBRARY | JS_EVAL_FLAG_COMPLETION, -1);
    if (!JS_IsException(made)) {
        JSCode *code = js_object_code(JS_VALUE_GET_OBJ(made));
        js_code_become_builtin(code);
        code->unlinkedExecutable->isAlwaysInline = b->flags & BuiltinText_alwaysInline;
        code->unlinkedExecutable->isPrivate = (b->flags & BuiltinText_isLinkTimeConstant) || b == &builtinTexts[BuiltinText_FunctionPrototype_apply]
            || b == &builtinTexts[BuiltinText_FunctionPrototype_call] || b == &builtinTexts[BuiltinText_ReflectObject_apply];
    }
    return made;
}

/// ValueEmpty without an exception: this function stays in C.
JSValue js_library_function(JSContext *ctx, JSAtom name, const JSCFunctionListEntry *e)
{
    static const struct { const void *function; int16_t magic; uint8_t text; } scripts[] = {
        { js_function_apply, 0, BuiltinText_FunctionPrototype_apply },
        { js_function_call, 0, BuiltinText_FunctionPrototype_call },
        { js_reflect_apply, 0, BuiltinText_ReflectObject_apply },
        { js_array_every, special_every, BuiltinText_ArrayPrototype_every },
        { js_array_every, special_some, BuiltinText_ArrayPrototype_some },
        { js_array_every, special_forEach, BuiltinText_ArrayPrototype_forEach },
        { js_array_map, 0, BuiltinText_ArrayPrototype_map },
        { js_array_flatten, 1, BuiltinText_ArrayPrototype_flatMap },
        { js_array_at, 0, BuiltinText_ArrayPrototype_at },
        { js_array_from, 0, BuiltinText_ArrayConstructor_from },
        { js_array_iterator_next, 0, BuiltinText_ArrayIteratorPrototype_next },
        { js_object_fromEntries, 0, BuiltinText_ObjectConstructor_fromEntries },
        { js_map_forEach, 0, BuiltinText_MapPrototype_forEach },
        { js_map_forEach, MAGIC_SET, BuiltinText_SetPrototype_forEach },
        { js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_SOME, BuiltinText_JSIteratorPrototype_some },
        { js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_EVERY, BuiltinText_JSIteratorPrototype_every },
        { js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_FIND, BuiltinText_JSIteratorPrototype_find },
        { js_iterator_proto_reduce, 0, BuiltinText_JSIteratorPrototype_reduce },
        { js_array_every, special_filter, BuiltinText_ArrayPrototype_filter },
        { js_array_reduce, special_reduce, BuiltinText_ArrayPrototype_reduce },
        { js_array_reduce, special_reduceRight, BuiltinText_ArrayPrototype_reduceRight },
        { js_array_find, ArrayFind, BuiltinText_ArrayPrototype_find },
        { js_array_find, ArrayFindIndex, BuiltinText_ArrayPrototype_findIndex },
        { js_array_find, ArrayFindLast, BuiltinText_ArrayPrototype_findLast },
        { js_array_find, ArrayFindLastIndex, BuiltinText_ArrayPrototype_findLastIndex },
    };
    if ((e->u.func.cproto != JS_CFUNC_generic_magic && e->u.func.cproto != JS_CFUNC_generic && e->u.func.cproto != JS_CFUNC_iterator_next) || !js_library_is_scripts())
        return ValueEmpty;
    for (size_t i = 0; i < countof(scripts); i++)
        if (scripts[i].function == (const void *)e->u.func.cfunc.generic && scripts[i].magic == e->magic) {
            JSValue made = js_library_compile(ctx, &builtinTexts[scripts[i].text]);
            return JS_IsException(made) ? ValueEmpty : made;
        }
    return ValueEmpty;
}

static JSValue library_toLength(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int64_t length;
    return JS_ToLengthFree(ctx, &length, js_dup(argv[0])) ? JS_EXCEPTION : js_int64(length);
}
static JSValue library_toIntegerOrInfinity(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    double number;
    if (JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT)
        return argv[0];
    if (JS_ToFloat64(ctx, &number, argv[0]))
        return JS_EXCEPTION;
    return js_number(isnan(number) ? 0 : trunc(number) + 0.0);
}
static JSValue library_isArray(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int answer = js_is_array(ctx, argv[0]);
    return answer < 0 ? JS_EXCEPTION : js_bool(answer);
}

/// A list with everything that iterating over the second argument gives, if no program can see the difference and the first argument is Array of this realm. `undefined`: not so.
static JSValue library_arrayFromFastWithoutMapFn(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (argv[0] != ctx->array_ctor)
        return JS_UNDEFINED;
    JSCellButterfly *values = trySpreadFast(ctx, JSValue_asCell(argv[1]));
    if (!values)
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
    return js_dup(JSValue_fromCell(JSArray_createWithCellButterfly(ctx->rt, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, CopyOnWrite | ContiguousShape | IsArray), values)));
}
static JSValue library_isTypedArrayView(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_bool(js_is_object(argv[0]) && is_typed_array(js_class_of(JS_VALUE_GET_OBJ(argv[0]))));
}
static JSValue library_isDetached(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_bool(typed_array_is_oob(JS_VALUE_GET_OBJ(argv[0])));
}
static JSValue library_typedArrayLength(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSObject *view = JS_VALUE_GET_OBJ(argv[0]);
    return typed_array_is_oob(view) ? JS_ThrowTypeErrorArrayBufferOOB(ctx) : js_uint32(js_elements_length(view));
}
#define TABLE(kind, isMap) \
static JSValue library_##kind##Storage(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) \
{ \
    JSCellButterfly *storage = JSOrderedHashTable_materialize(ctx, (JSOrderedHashTable *)(void *)JSValue_asCell(argv[0])); \
    return storage ? js_dup(JSValue_fromCell(storage)) : JS_EXCEPTION; \
} \
static JSValue library_##kind##IterationNext(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) \
{ \
    return js_dup(JSValue_fromCell(JSOrderedHashTable_nextAndUpdateIterationEntry(ctx->rt, (JSCellButterfly *)(void *)JSValue_asCell(argv[0]), isMap, (uint32_t)JSValue_asInt32(argv[1])))); \
} \
static JSValue library_##kind##IterationEntry(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) \
{ \
    return ((JSCellButterfly *)(void *)JSValue_asCell(argv[0]))->values[JSOrderedHashTable_iterationEntryIndex]; \
} \
static JSValue library_##kind##IterationEntryKey(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) \
{ \
    return js_dup(JSOrderedHashTable_iterationEntryKey((JSCellButterfly *)(void *)JSValue_asCell(argv[0]), isMap)); \
}
TABLE(map, true)
TABLE(set, false)
#undef TABLE
static JSValue library_mapIterationEntryValue(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_dup(JSMap_iterationEntryValue((JSCellButterfly *)(void *)JSValue_asCell(argv[0])));
}

/// What a text of the library names with `@` and the realm holds. Without a name, so that no stack trace shows one. No program reaches one of them, and none reads a property that a program can change. ValueEmpty: nobody has written it.
JSValue js_library_linkTimeConstant(JSContext *ctx, LinkTimeConstant which)
{
    for (uint32_t i = 0; i < numberOfBuiltinTexts; i++)
        if ((builtinTexts[i].flags & BuiltinText_isLinkTimeConstant) && !strcmp(builtinTexts[i].name, LinkTimeConstant_name(which)))
            return js_library_compile(ctx, &builtinTexts[i]);
#define FUNCTION(name, length) case LinkTimeConstant_##name: return JS_NewCFunction(ctx, library_##name, "", length);
    switch ((int)which) {
    FUNCTION(toLength, 1)
    FUNCTION(toIntegerOrInfinity, 1)
    FUNCTION(isArray, 1)
    FUNCTION(arrayFromFastWithoutMapFn, 2)
    FUNCTION(isTypedArrayView, 1)
    FUNCTION(isDetached, 1)
    FUNCTION(typedArrayLength, 1)
    FUNCTION(mapStorage, 1)
    FUNCTION(mapIterationNext, 2)
    FUNCTION(mapIterationEntry, 1)
    FUNCTION(mapIterationEntryKey, 1)
    FUNCTION(mapIterationEntryValue, 1)
    FUNCTION(setStorage, 1)
    FUNCTION(setIterationNext, 2)
    FUNCTION(setIterationEntry, 1)
    FUNCTION(setIterationEntryKey, 1)
    case LinkTimeConstant_Array: return js_dup(ctx->array_ctor);
    }
#undef FUNCTION
    return ValueEmpty;
}
