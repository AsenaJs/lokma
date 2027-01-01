/// DisposableStack and AsyncDisposableStack: what library/generator.c asks of a stack. In the unit of the engine. After runtime/JSDisposableStack.{h,cpp} and JSAsyncDisposableStack.{h,cpp} of
/// JavaScriptCore (two-clause BSD): two internal fields, the state and the capability, a list. The steps are builtins/DisposableStackPrototype.js there and C here, so a resource is no object but
/// three elements of the list, the value, the method and how it is called.
#include "disposable.h"
#include "JSInternalFieldObject.h"
#include "JSObjectElements.h"

enum { elementsOfAResource = 3 };
enum { JSDisposableStack_Pending, JSDisposableStack_Disposed };
_Static_assert(JSAsyncDisposableStack_numberOfInternalFields == JSDisposableStack_numberOfInternalFields, "both stacks have the same internal fields");

static JSInternalFieldObject *fieldsOfStack(JSValueConst stack) { return (JSInternalFieldObject *)(void *)JSValue_asCell(stack); }
static bool isDisposableStackCell(JSValueConst val)
{
    if (!JSValue_isCell(val))
        return false;
    const uint8_t type = JSValue_asCell(val)->type;
    return type == DisposableStackType || type == AsyncDisposableStackType;
}
static JSValue resourcesOf(JSValueConst stack) { return JSInternalFieldObject_get(fieldsOfStack(stack), JSDisposableStack_Capability); }
static bool hasResourceList(JSValueConst stack)
{
    const JSValue list = resourcesOf(stack);
    return JSValue_isCell(list) && JSValue_asCell(list)->type == ArrayType;
}
static JSObject *listOfStack(JSValueConst stack) { return (JSObject *)(void *)JSValue_asCell(resourcesOf(stack)); }
static void setStackField(JSContext *ctx, JSValueConst stack, uint32_t field, JSValue value) { WriteBarrier_setSlot(ctx->rt, &fieldsOfStack(stack)->internalFields[field], JSValue_asCell(stack), value); }

int js_disposable_begin(JSContext *ctx, JSValueConst stack)
{
    setStackField(ctx, stack, JSDisposableStack_State, JSValue_fromInt32(JSDisposableStack_Disposed));
    setStackField(ctx, stack, JSDisposableStack_Capability, JS_UNDEFINED);
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list))
        return -1;
    setStackField(ctx, stack, JSDisposableStack_Capability, list);
    setStackField(ctx, stack, JSDisposableStack_State, JSValue_fromInt32(JSDisposableStack_Pending));
    JS_FreeValue(ctx, list);
    return 0;
}
bool js_disposable_is_disposed(JSValueConst stack) { return JSInternalFieldObject_get(fieldsOfStack(stack), JSDisposableStack_State) == JSValue_fromInt32(JSDisposableStack_Disposed); }
void js_disposable_end(JSContext *ctx, JSValueConst stack) { setStackField(ctx, stack, JSDisposableStack_State, JSValue_fromInt32(JSDisposableStack_Disposed)); }
uint32_t js_disposable_count(JSContext *ctx, JSValueConst stack)
{
    (void)ctx;
    return hasResourceList(stack) ? JSArray_length(listOfStack(stack)) / elementsOfAResource : 0;
}
int js_disposable_push(JSContext *ctx, JSValueConst stack, JSValueConst value, JSValueConst method, int hint)
{
    if (!hasResourceList(stack))
        return 0;
    const uint32_t at = js_disposable_count(ctx, stack) * elementsOfAResource;
    const JSValue list = resourcesOf(stack);
    const JSValue resource[elementsOfAResource] = { value, method, JSValue_fromInt32(hint) };
    for (uint32_t i = 0; i < elementsOfAResource; i++) {
        if (JS_DefinePropertyValueUint32(ctx, list, at + i, js_dup(resource[i]), JS_PROP_C_W_E) >= 0)
            continue;
        JSArray_setLength(ctx, (JSObject *)(void *)JSValue_asCell(list), at);
        return -1;
    }
    return 0;
}
void js_disposable_pop(JSContext *ctx, JSValueConst stack, JSValue *value, JSValue *method, int *hint)
{
    const uint32_t count = js_disposable_count(ctx, stack);
    if (!count) {
        *value = JS_UNDEFINED;
        *method = JS_UNDEFINED;
        *hint = 0;
        return;
    }
    const uint32_t at = (count - 1) * elementsOfAResource;
    const JSValue list = resourcesOf(stack);
    *value = JS_GetPropertyUint32(ctx, list, at);
    *method = JS_GetPropertyUint32(ctx, list, at + 1);
    *hint = JSValue_asInt32(JS_GetPropertyUint32(ctx, list, at + 2));
    JSArray_setLength(ctx, (JSObject *)(void *)JSValue_asCell(list), at);
}
/// `to` takes the list of `from`, which gets the empty one of `to`.
void js_disposable_move(JSContext *ctx, JSValueConst from, JSValueConst to)
{
    JSValue empty = resourcesOf(to);
    setStackField(ctx, to, JSDisposableStack_Capability, resourcesOf(from));
    setStackField(ctx, from, JSDisposableStack_Capability, empty);
    js_disposable_end(ctx, from);
}
/// Teardown of a DisposableStack or AsyncDisposableStack when invoked through the class table or directly.
/// All state lives in GC-managed internal fields with no native allocation, and the specification forbids running disposers during GC:
/// mark the stack disposed and detach its capability without dereferencing Structure or other cells, keeping teardown sweep-safe, idempotent, leak-free, and free of double disposal.
void js_disposable_stack_finalizer(JSRuntime *rt, JSValueConst val)
{
    (void)rt;
    if (!isDisposableStackCell(val))
        return;
    JSInternalFieldObject *fields = fieldsOfStack(val);
    __atomic_store_n(&fields->internalFields[JSDisposableStack_State], JSValue_fromInt32(JSDisposableStack_Disposed), __ATOMIC_RELAXED);
    __atomic_store_n(&fields->internalFields[JSDisposableStack_Capability], JS_UNDEFINED, __ATOMIC_RELAXED);
}
/// Tracing of a DisposableStack or AsyncDisposableStack when invoked through the class table or directly.
/// Calls `mark_func` directly on each cell-valued internal field so it works both inside visitHostObject and with any caller-supplied JS_MarkFunc.
void js_disposable_stack_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    if (!mark_func || !isDisposableStackCell(val))
        return;
    const JSInternalFieldObject *fields = fieldsOfStack(val);
    for (uint32_t i = 0; i < JSDisposableStack_numberOfInternalFields; i++) {
        const JSValue field = JSInternalFieldObject_get(fields, i);
        if (JSValue_isCell(field))
            mark_func(rt, (JSGCObjectHeader *)(void *)JSValue_asCell(field));
    }
}
