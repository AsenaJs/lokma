#include "../builtins.h"

/// A writable own data property that cannot be deleted or redefined. The arguments are borrowed.
/// False means that an exception is pending or the object refused.
bool Bun__JSObject__putNonConfigurable(JSContext *ctx, LkValue object, const EncodedSlice *name, LkValue value, bool enumerable)
{
    JSValue text = lk_from_slice(ctx, *name);
    if (JS_IsException(text))
        return false;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    if (atom == JS_ATOM_NULL)
        return false;
    int flags = JS_PROP_WRITABLE | (enumerable ? JS_PROP_ENUMERABLE : 0);
    bool defined = JS_DefinePropertyValue(ctx, lk_decode(object), atom, lk_dup(value), flags) > 0;
    JS_FreeAtom(ctx, atom);
    return defined;
}

/// Calls a function of src/js/builtins/Ipc.ts.
static LkValue small_apis_call_builtin(JSContext *ctx, const char *name, int count, const LkValue *arguments)
{
    LkValue function = lk_builtin_function(ctx, name);
    if (function == LK_EMPTY)
        return LK_EMPTY;
    JSValue decoded[3];
    for (int i = 0; i < count; i++)
        decoded[i] = lk_decode(arguments[i]);
    return lk_own(ctx, JS_Call(ctx, lk_decode(function), JS_UNDEFINED, count, decoded));
}

LkValue IPCSerialize(JSContext *ctx, LkValue message, LkValue handle, LkValue options)
{
    LkValue arguments[] = { message, handle, options };
    return small_apis_call_builtin(ctx, "serialize", 3, arguments);
}

LkValue IPCParse(JSContext *ctx, LkValue target, LkValue serialized, LkValue fd)
{
    LkValue arguments[] = { target, serialized, fd };
    return small_apis_call_builtin(ctx, "parseHandle", 3, arguments);
}

LkValue IPCTagAdvancedBuffers(JSContext *ctx, LkValue message)
{
    return small_apis_call_builtin(ctx, "tagAdvancedBuffers", 1, &message);
}

LkValue IPCRestoreAdvancedBuffers(JSContext *ctx, LkValue envelope)
{
    return small_apis_call_builtin(ctx, "restoreAdvancedBuffers", 1, &envelope);
}
