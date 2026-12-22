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
