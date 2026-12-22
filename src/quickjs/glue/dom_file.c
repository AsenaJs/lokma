#include "../realm.h"
#include "../bindgen.h"

/// The global `File`: a constructor of its own whose instances are `Blob`s with a name, as
/// JSDOMFile.cpp makes it for JavaScriptCore.

extern const BindgenClass bindgen_class_Blob;
LK_JS_CALL void *JSDOMFile__construct(JSContext *ctx, LkValue bits, LkValue name, LkValue options);
LK_JS_CALL bool JSDOMFile__hasInstance(LkValue constructor, JSContext *ctx, LkValue value);

static LkValue dom_file_construct(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->new_target == LK_UNDEFINED)
        return lk_own(ctx, JS_ThrowTypeError(ctx, "Class constructor File cannot be invoked without 'new'"));
    LkValue prototype = bindgen_prototype_for_new_target(ctx, frame, &bindgen_class_Blob);
    if (prototype == LK_EMPTY)
        return LK_EMPTY;
    if (frame->argc < 2) {
        JSValue error = lk_error_with_code(ctx, "ERR_INVALID_ARG_TYPE", "new File(bits, name) expects at least 2 arguments");
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
        return LK_EMPTY;
    }
    void *blob = JSDOMFile__construct(ctx, frame->argv[0], frame->argv[1], frame->argc > 2 ? frame->argv[2] : LK_UNDEFINED);
    return blob ? bindgen_create(ctx, &bindgen_class_Blob, prototype, blob) : LK_EMPTY;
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
    LkValue prototype = bindgen_prototype(ctx, &bindgen_class_Blob);
    JSValue has_instance = lk_new_host_function(ctx, "[Symbol.hasInstance]", 1, dom_file_has_instance, false);
    if (!JS_IsException(has_instance)
        && JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, lk_dup(prototype), 0) >= 0
        && JS_DefinePropertyValue(ctx, constructor, JS_ATOM_Symbol_hasInstance, js_dup(has_instance), 0) >= 0) {
        JS_FreeValue(ctx, has_instance);
        return lk_own(ctx, constructor);
    }
    JS_FreeValue(ctx, has_instance);
    JS_FreeValue(ctx, constructor);
    return LK_EMPTY;
}

LkValue Bun__JSDOMFile__constructor(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_FILE));
}
