/// Small functions of today's core/properties.c, core/objects.c and core/convert.c that look into an object, on the new core. Behaviour and texts are those of today's bodies.
#include "PropertyMethods.h"
#include "Interpreter.h"
#include "thunks.h"

/// The executables, JSSegmentedVariableObject.c. -1: an exception.
int JSObject_hasProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name);

static JSObject *js_object_of(JSValueConst v) { return (JSObject *)JSValue_asCell(v); }
static const NativeExecutable *js_native_of(JSValueConst v)
{
    if (!js_is_object(v) || JSValue_asCell(v)->type != JSFunctionType)
        return NULL;
    const JSCell *executable = JSFunction_executable((const JSFunction *)(const void *)JSValue_asCell(v));
    return executable->type == NativeExecutableType ? (const NativeExecutable *)(const void *)executable : NULL;
}

JSValue JS_NewObject(JSContext *ctx)
{
    Structure *s = js_ready_structure(ctx, Ready_object);
    if (s)
        return JS_NewObjectFromShape(ctx, (JSShape *)(void *)s, JS_CLASS_OBJECT, NULL);
    return JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_OBJECT], JS_CLASS_OBJECT);
}

static inline bool JS_IsHTMLDDA(JSContext *ctx, JSValueConst v) { (void)ctx; return js_is_object(v) && js_has_flag(js_object_of(v), JSObjectFlag_masqueradesAsUndefined); }

static int JS_ToBoolFree(JSContext *ctx, JSValue v)
{
    int result;
    if (v == ValueException || v == ValueEmpty)
        return -1;
    if (JSValue_isCell(v)) {
        const JSCell *cell = JSValue_asCell(v);
        if (JSCell_isString(cell))
            result = js_text_length((const JSString *)(const void *)cell) != 0;
        else if (JSCell_isHeapBigInt(cell))
            result = !JSBigInt_isZero((const JSBigInt *)(const void *)cell);
        else
            result = !JS_IsHTMLDDA(ctx, v);
        JS_FreeValue(ctx, v);
        return result;
    }
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v) != 0;
    if (JSValue_isDouble(v)) {
        double d = JSValue_asDouble(v);
        return !isnan(d) && d != 0;
    }
    return v == ValueTrue;
}

static int js_throw_not_extensible(JSContext *ctx, JSObject *p, JSAtom name, int flags)
{
    uint32_t index;
    if (JSObject_isJSArray(p) && JS_AtomIsArrayIndex(ctx, &index, name))
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to define property on object that is not extensible.");
}

static JSValue js_allocate_fast_array(JSContext *ctx, int64_t length)
{
    if (length > INT32_MAX)
        return JS_ThrowRangeError(ctx, "Invalid array length");
    if (js_poll_work(ctx, length / 8))
        return JS_EXCEPTION;
    JSObject *list = JSArray_tryCreate(ctx->rt, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | ContiguousShape), (uint32_t)length);
    if (!list)
        return JS_ThrowOutOfMemory(ctx);
    Heap_protectCell(ctx->rt, &list->cell);
    if (length && JSObject_indexingShape(list) == ContiguousShape) {
        JSValue *slots = (JSValue *)(void *)list->butterfly;
        for (int64_t i = 0; i < length; i++)
            slots[i] = ValueUndefined;
    } else {
        for (int64_t i = 0; i < length; i++)
            JSObject_putDirectIndex(ctx, list, (uint32_t)i, ValueUndefined, 0);
    }
    return JSValue_fromCell(list);
}


/// 1 if the property is gone or was never there, 0 if it may not go, -1 after an exception.
static int delete_property(JSContext *ctx, JSObject *p, JSAtom name)
{
    uint32_t index;
    DeletePropertySlot slot = { 0 };
    bool gone = js_is_index(ctx, name, &index) ? JSObject_deletePropertyByIndex(ctx, p, index) : JSObject_deleteProperty(ctx, p, name, &slot);
    return JS_HasException(ctx) ? -1 : gone;
}
