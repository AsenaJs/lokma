/// The doors of library/iterator.c for iterators over lists and texts, over JSInternalFieldObject.c. In the unit of the engine. Texts are those of today's bodies. NOT here: Iterator.concat and the helpers.
#include "RealmPromises.h"
#include "JSInternalFieldObject.h"
static JSValue js_create_array_iterator(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    (void)argc, (void)argv;
    JSValue over = magic & 4 ? JS_ToStringCheckObject(ctx, this_val) : JS_ToObject(ctx, this_val);
    if (JS_IsException(over))
        return over;
    JSObject *it = magic & 4 ? JSStringIterator_create(ctx->rt, JSGlobalObject_stringIteratorStructure(ctx), (JSString *)(void *)JSValue_asCell(over))
        : JSArrayIterator_create(ctx->rt, JSGlobalObject_arrayIteratorStructure(ctx), (JSObject *)(void *)JSValue_asCell(over),
            (magic & 3) == JS_ITERATOR_KIND_KEY ? IterationKind_Keys : (magic & 3) == JS_ITERATOR_KIND_VALUE ? IterationKind_Values : IterationKind_Entries);
    JSValue made = js_dup(JSValue_fromCell(it));
    JS_FreeValue(ctx, over);
    return made;
}
static JSValue js_array_iterator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int *pdone, int magic)
{
    (void)argc, (void)argv, (void)magic;
    *pdone = false;
    if (!js_is_object(this_val) || JSValue_asCell(this_val)->type != JSArrayIteratorType)
        return JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_ARRAY_ITERATOR);
    JSObject *it = (JSObject *)(void *)JSValue_asCell(this_val);
    const JSInternalFieldObject *fields = (const JSInternalFieldObject *)(const void *)it;
    JSValue at = JSInternalFieldObject_get(fields, JSArrayIterator_Index), list = JSInternalFieldObject_get(fields, JSArrayIterator_IteratedObject);
    uint32_t length;
    if (JSValue_isInt32(at) && JSValue_asInt32(at) < 0) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    JSObject *p = (JSObject *)(void *)JSValue_asCell(list);
    if (is_typed_array(js_class_of(p))) {
        if (typed_array_is_oob(p))
            return JS_ThrowTypeErrorArrayBufferOOB(ctx);
        length = js_elements_length(p);
    } else if (js_get_length32(ctx, &length, list))
        return JS_EXCEPTION;
    uint64_t index;
    if (!JSArrayIterator_step(ctx->rt, it, length, &index)) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    if (index >= 0x10000 && js_poll_round(ctx, (uint32_t)index))
        return JS_EXCEPTION;
    int32_t kind = JSValue_asInt32(JSInternalFieldObject_get(fields, JSArrayIterator_Kind));
    if (kind == IterationKind_Keys)
        return js_uint32((uint32_t)index);
    JSValue value = JS_GetPropertyUint32(ctx, list, (uint32_t)index);
    if (JS_IsException(value) || kind == IterationKind_Values)
        return value;
    return JS_NewArrayFrom(ctx, 2, (JSValue[]){ js_uint32((uint32_t)index), value });
}
static uint16_t iterators_unitAt(JSString *s, uint32_t index) { return (uint16_t)string_get(s, (int)index); }
static JSValue js_string_iterator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int *pdone, int magic)
{
    (void)argc, (void)argv, (void)magic;
    *pdone = false;
    if (!js_is_object(this_val) || JSValue_asCell(this_val)->type != JSStringIteratorType)
        return JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_STRING_ITERATOR);
    JSObject *it = (JSObject *)(void *)JSValue_asCell(this_val);
    JSValue over = JSInternalFieldObject_get((const JSInternalFieldObject *)(const void *)it, JSStringIterator_IteratedString);
    JSString *s = JS_VALUE_GET_STRING(over);
    uint32_t first, units;
    if (!js_text_letters(ctx, s))
        return JS_EXCEPTION;
    if (!JSStringIterator_step(ctx->rt, it, js_text_length(s), iterators_unitAt, &first, &units)) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    if (first >= 0x10000 && js_poll_round(ctx, first / 2))
        return JS_EXCEPTION;
    return js_sub_string(ctx, s, (int)first, (int)(first + units));
}
