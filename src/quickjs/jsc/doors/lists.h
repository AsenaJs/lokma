#ifndef LOKMA_JSC_LISTS_H
#define LOKMA_JSC_LISTS_H

#include "quickjs.h"
#include "ArrayPrototype.h"

static inline JSValue js_call_array_method(JSContext *ctx, ArrayFunction *method, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JSValue object = JS_ToObject(ctx, receiver);
    if (object == ValueException)
        return object;
    JSValue value = method(ctx, (JSObject *)JSValue_asCell(object), (uint32_t)argc, argv);
    if (value == object)
        return object;
    if (JSValue_isCell(value))
        value = JS_DupValue(ctx, value);
    JS_FreeValue(ctx, object);
    return value;
}

#endif
