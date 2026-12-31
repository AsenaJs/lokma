#include "lists.h"

static JSValue js_array_concat(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    if (JSValue_isUndefinedOrNull(receiver))
        return JS_ThrowTypeError(ctx, "Array.prototype.concat requires that |this| not be null or undefined");
    return js_call_array_method(ctx, ArrayPrototype_concat, receiver, argc, argv);
}

static JSValue js_array_fill(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    if (JSValue_isUndefinedOrNull(receiver))
        return JS_ThrowTypeError(ctx, "Array.prototype.fill requires that |this| not be null or undefined");
    return js_call_array_method(ctx, ArrayPrototype_fill, receiver, argc, argv);
}

static JSValue js_array_includes(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    if (JSValue_isUndefinedOrNull(receiver))
        return JS_ThrowTypeError(ctx, "Array.prototype.includes requires that |this| not be null or undefined");
    return js_call_array_method(ctx, ArrayPrototype_includes, receiver, argc, argv);
}

static JSValue js_array_indexOf(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return js_call_array_method(ctx, ArrayPrototype_indexOf, receiver, argc, argv);
}

static JSValue js_array_lastIndexOf(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return js_call_array_method(ctx, ArrayPrototype_lastIndexOf, receiver, argc, argv);
}

static JSValue js_array_join(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int locale)
{
    if (!locale)
        return js_call_array_method(ctx, ArrayPrototype_join, receiver, argc, argv);
    if (!JSValue_isCell(receiver) || JSValue_asCell(receiver)->type < FirstObjectType)
        return js_array_join_elements(ctx, receiver, argc, argv, locale);
    StringRecursionChecker checker;
    if (!StringRecursionChecker_begin(&checker, (JSObject *)JSValue_asCell(receiver)))
        return JS_NewString(ctx, "");
    JSValue result = js_array_join_elements(ctx, receiver, argc, argv, locale);
    StringRecursionChecker_end(&checker);
    return result;
}

static JSValue js_array_pop(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int shift)
{
    return js_call_array_method(ctx, shift ? ArrayPrototype_shift : ArrayPrototype_pop, receiver, argc, argv);
}

static JSValue js_array_push(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int unshift)
{
    return js_call_array_method(ctx, unshift ? ArrayPrototype_unshift : ArrayPrototype_push, receiver, argc, argv);
}

static JSValue js_array_reverse(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return js_call_array_method(ctx, ArrayPrototype_reverse, receiver, argc, argv);
}

static JSValue js_array_slice(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int splice)
{
    return js_call_array_method(ctx, splice ? ArrayPrototype_splice : ArrayPrototype_slice, receiver, argc, argv);
}

static JSValue js_array_sort(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    if (argc && !ArrayPrototype_checkComparator(ctx, argv[0]))
        return ValueException;
    return js_call_array_method(ctx, ArrayPrototype_sort, receiver, argc, argv);
}
