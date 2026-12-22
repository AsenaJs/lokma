int32_t lk_builtin_module_id(const char *name, size_t length);
LkValue lk_builtin_module(JSContext *ctx, uint32_t id);
void lk_error_give_empty_stack(JSContext *ctx, JSValueConst error);

void Bun__JSValue__putPermanent(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    JSValue key = lk_from_slice(ctx, *name);
    if (JS_IsException(key))
        return;
    JSAtom atom = JS_ValueToAtom(ctx, key);
    JS_FreeValue(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JS_DefinePropertyValue(ctx, lk_decode(object), atom, lk_dup(value), JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, atom);
}

/// `error_class` is `SQLErrorClass` in src/sql_jsc/jsc.rs. The caller puts the other fields.
LkValue Bun__SQLError__create(JSContext *ctx, uint8_t error_class, const uint8_t *message, size_t length)
{
    static const char module[] = "internal:sql/errors";
    const char *name = error_class ? "MySQLError" : "PostgresError";
    int32_t id = lk_builtin_module_id(module, sizeof(module) - 1);
    if (id < 0) {
        JS_ThrowInternalError(ctx, "%s is not built in", module);
        return LK_EMPTY;
    }
    LkValue exports = lk_builtin_module(ctx, id);
    if (exports == LK_EMPTY)
        return LK_EMPTY;
    JSValue constructor = JS_GetPropertyStr(ctx, lk_decode(exports), name);
    if (JS_IsException(constructor))
        return LK_EMPTY;
    JSValue prototype = JS_GetPropertyStr(ctx, constructor, "prototype");
    JS_FreeValue(ctx, constructor);
    if (JS_IsException(prototype))
        return LK_EMPTY;
    JSValue error = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_ERROR);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(error))
        return LK_EMPTY;
    JSValue text = lk_new_utf8(ctx, (const char *)message, length);
    if (JS_IsException(text) || JS_DefinePropertyValue(ctx, error, JS_ATOM_message, text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    lk_error_give_empty_stack(ctx, error);
    JSValue shown_name = JS_NewString(ctx, name);
    if (JS_IsException(shown_name) || JS_DefinePropertyValueStr(ctx, error, "name", shown_name, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, error);
}
