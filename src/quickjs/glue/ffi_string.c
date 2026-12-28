#include "../lokma.h"

LkValue Bun__FFI__CString__transcode(JSContext *ctx, LkValue pointer, LkValue offset, LkValue length);
LkValue Bun__FFI__CStringConstructor(JSContext *ctx);
bool Lokma__throwIfFfiIsRemoved(JSContext *ctx);

/// A length that is no safe integer counts as none: the text ends at its NUL.
static bool ffi_string_is_length(JSValueConst value)
{
    if (JS_VALUE_GET_TAG(value) == JS_TAG_INT)
        return true;
    if (!JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(value)))
        return false;
    double number = JS_VALUE_GET_FLOAT64(value);
    return trunc(number) == number && fabs(number) <= MAX_SAFE_INTEGER;
}

/// `CString(pointer, offset, length)` of `bun:ffi`. It gives a string, with `new` as well.
static LkValue ffi_string_read(JSContext *ctx, LkCallFrame *frame)
{
    LkValue pointer = frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED;
    LkValue offset = frame->argc > 1 ? frame->argv[1] : LK_UNDEFINED;
    LkValue length = frame->argc > 2 ? frame->argv[2] : LK_UNDEFINED;
    if (!JS_ToBool(ctx, lk_decode(pointer)))
        return Lokma__throwIfFfiIsRemoved(ctx) ? LK_EMPTY : lk_own(ctx, JS_NewString(ctx, ""));
    return Bun__FFI__CString__transcode(ctx, pointer, JS_ToBool(ctx, lk_decode(offset)) ? offset : lk_peek(js_int32(0)),
        ffi_string_is_length(lk_decode(length)) ? length : LK_UNDEFINED);
}

/// The `ffi` object of a realm asks for it once.
LkValue Bun__FFI__CStringConstructor(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "CString", 3, ffi_string_read, true));
}
