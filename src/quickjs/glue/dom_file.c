#include "../realm.h"

/// The global `File`: a constructor of its own whose instances are `Blob`s with a name, as
/// JSDOMFile.cpp makes it for JavaScriptCore.

LkValue getBlobConstructor(JSContext *ctx);
LkValue Bun__Bindgen__Blob__create(JSContext *ctx, void *blob);
LK_JS_CALL void *JSDOMFile__construct(JSContext *ctx, LkValue bits, LkValue name, LkValue options);
LK_JS_CALL bool JSDOMFile__hasInstance(LkValue constructor, JSContext *ctx, LkValue value);

static JSValue dom_file_blob_prototype(JSContext *ctx)
{
    LkValue constructor = getBlobConstructor(ctx);
    return constructor == LK_EMPTY ? JS_EXCEPTION : JS_GetProperty(ctx, lk_decode(constructor), JS_ATOM_prototype);
}

/// The prototype that `new.target` asks for, undefined when it is that of `Blob`.
static JSValue dom_file_prototype_for_new_target(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->new_target == frame->callee)
        return JS_UNDEFINED;
    JSValue prototype = JS_GetProperty(ctx, lk_decode(frame->new_target), JS_ATOM_prototype);
    if (JS_IsException(prototype) || JS_IsObject(prototype))
        return prototype;
    JS_FreeValue(ctx, prototype);
    return JS_UNDEFINED;
}

static LkValue dom_file_construct(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->new_target == LK_UNDEFINED)
        return lk_own(ctx, JS_ThrowTypeError(ctx, "Class constructor File cannot be invoked without 'new'"));
    JSValue prototype = dom_file_prototype_for_new_target(ctx, frame);
    if (JS_IsException(prototype))
        return LK_EMPTY;
    LkValue file = LK_EMPTY;
    if (frame->argc < 2) {
        JSValue error = lk_error_with_code(ctx, "ERR_INVALID_ARG_TYPE", "new File(bits, name) expects at least 2 arguments");
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
    } else {
        void *blob = JSDOMFile__construct(ctx, frame->argv[0], frame->argv[1], frame->argc > 2 ? frame->argv[2] : LK_UNDEFINED);
        if (blob)
            file = Bun__Bindgen__Blob__create(ctx, blob);
    }
    if (file != LK_EMPTY && !JS_IsUndefined(prototype) && JS_SetPrototype(ctx, lk_decode(file), prototype) < 0)
        file = LK_EMPTY;
    JS_FreeValue(ctx, prototype);
    return file;
}

/// `value instanceof File` is true of a `Blob` that was made as a file, although `File.prototype` is
/// `Blob.prototype`. A subclass inherits this function and is asked in the usual way.
static LkValue dom_file_has_instance(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    LkValue constructor = lk_own(ctx, lk_realm_object(ctx, LK_REALM_FILE));
    if (constructor == LK_EMPTY)
        return LK_EMPTY;
    if (frame->this_value != constructor) {
        int is_instance = JS_OrdinaryIsInstanceOf(ctx, lk_decode(value), lk_decode(frame->this_value));
        return is_instance < 0 ? LK_EMPTY : lk_bool(is_instance);
    }
    return lk_bool(JS_IsObject(lk_decode(value)) && JSDOMFile__hasInstance(constructor, ctx, value));
}

LkValue createJSDOMFileConstructor(JSContext *ctx)
{
    JSValue constructor = lk_new_host_function(ctx, "File", 2, dom_file_construct, true);
    if (JS_IsException(constructor))
        return LK_EMPTY;
    JSValue prototype = dom_file_blob_prototype(ctx);
    JSValue has_instance = JS_IsException(prototype) ? JS_EXCEPTION : lk_new_host_function(ctx, "[Symbol.hasInstance]", 1, dom_file_has_instance, false);
    if (!JS_IsException(has_instance)
        && JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, js_dup(prototype), 0) >= 0
        && JS_DefinePropertyValue(ctx, constructor, JS_ATOM_Symbol_hasInstance, js_dup(has_instance), 0) >= 0) {
        JS_FreeValue(ctx, has_instance);
        JS_FreeValue(ctx, prototype);
        return lk_own(ctx, constructor);
    }
    JS_FreeValue(ctx, has_instance);
    JS_FreeValue(ctx, prototype);
    JS_FreeValue(ctx, constructor);
    return LK_EMPTY;
}

LkValue Bun__JSDOMFile__constructor(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_FILE));
}
