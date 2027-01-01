/* Symbol */

static JSValue js_symbol_constructor(JSContext *ctx, JSValueConst new_target,
                                     int argc, JSValueConst *argv)
{
    JSValue str;
    JSString *p;

    if (!JS_IsUndefined(new_target))
        return JS_ThrowTypeErrorNotAConstructor(ctx, new_target);
    if (argc == 0 || JS_IsUndefined(argv[0])) {
        p = NULL;
    } else {
        str = JS_ToString(ctx, argv[0]);
        if (JS_IsException(str))
            return JS_EXCEPTION;
        p = JS_VALUE_GET_STRING(str);
    }
    return JS_NewSymbolInternal(ctx, p, JS_ATOM_TYPE_SYMBOL);
}

static JSValue js_thisSymbolValue(JSContext *ctx, JSValueConst this_val,
                                  const char *name)
{
    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_SYMBOL)
        return js_dup(this_val);

    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(this_val);
        if (js_class_of(p) == JS_CLASS_SYMBOL) {
            if (JS_VALUE_GET_TAG(WriteBarrier_get(&js_fields(p, object_data))) == JS_TAG_SYMBOL)
                return js_dup(WriteBarrier_get(&js_fields(p, object_data)));
        }
    }
    return JS_ThrowTypeError(ctx, "Symbol.prototype.%s requires that |this| be a symbol or a symbol object", name);
}

static JSValue js_symbol_toString(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSValue val, ret;
    val = js_thisSymbolValue(ctx, this_val, "toString");
    if (JS_IsException(val))
        return val;
    /* XXX: use JS_ToStringInternal() with a flags */
    ret = js_string_constructor(ctx, JS_UNDEFINED, 1, vc(&val));
    JS_FreeValue(ctx, val);
    return ret;
}

static JSValue js_symbol_valueOf(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    return js_thisSymbolValue(ctx, this_val, "valueOf");
}

static JSValue js_symbol_get_description(JSContext *ctx, JSValueConst this_val)
{
    JSValue val, ret;
    JSAtomStruct *p;

    val = js_thisSymbolValue(ctx, this_val, "description");
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_PTR(val);
    if (js_text_length(p) == 0 && js_text_is_wide(p) != 0) {
        ret = JS_UNDEFINED;
    } else {
        ret = JS_AtomToString(ctx, js_get_atom_index(ctx->rt, p));
    }
    JS_FreeValue(ctx, val);
    return ret;
}

static const JSCFunctionListEntry js_symbol_proto_funcs[] = {
    JS_CGETSET_DEF(&builtin[JS_ATOM_description], js_symbol_get_description, NULL ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toString], 0, js_symbol_toString ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_valueOf], 0, js_symbol_valueOf ),
    // XXX: should have writable: false
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_toPrimitive], 1, js_symbol_valueOf ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Symbol", JS_PROP_CONFIGURABLE ),
};

static JSValue js_symbol_for(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    JSValue str;

    str = JS_ToString(ctx, argv[0]);
    if (JS_IsException(str))
        return JS_EXCEPTION;
    return JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(str), JS_ATOM_TYPE_GLOBAL_SYMBOL);
}

static JSValue js_symbol_keyFor(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSAtomStruct *p;

    if (!JS_IsSymbol(argv[0]))
        return JS_ThrowTypeError(ctx, "Symbol.keyFor requires that the first argument be a symbol");
    p = JS_VALUE_GET_PTR(argv[0]);
    if (js_text_kind(p) != JS_ATOM_TYPE_GLOBAL_SYMBOL)
        return JS_UNDEFINED;
#ifdef LOKMA_CORE
    return js_copy_symbol_text(ctx, p);
#else
#ifdef LOKMA_JSVALUE64
    return js_symbol_text(ctx, p);
#else
    return js_dup(JS_MKPTR(JS_TAG_STRING, p));
#endif
#endif
}

static const JSCFunctionListEntry js_symbol_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_for], 1, js_symbol_for ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_keyFor], 1, js_symbol_keyFor ),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_toPrimitive], JS_ATOM_Symbol_toPrimitive, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_iterator], JS_ATOM_Symbol_iterator, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_match], JS_ATOM_Symbol_match, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_matchAll], JS_ATOM_Symbol_matchAll, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_replace], JS_ATOM_Symbol_replace, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_search], JS_ATOM_Symbol_search, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_split], JS_ATOM_Symbol_split, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_toStringTag], JS_ATOM_Symbol_toStringTag, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_isConcatSpreadable], JS_ATOM_Symbol_isConcatSpreadable, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_hasInstance], JS_ATOM_Symbol_hasInstance, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_species], JS_ATOM_Symbol_species, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_unscopables], JS_ATOM_Symbol_unscopables, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_asyncIterator], JS_ATOM_Symbol_asyncIterator, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_dispose], JS_ATOM_Symbol_dispose, 0),
    JS_PROP_SYMBOL_DEF(&builtin[JS_ATOM_asyncDispose], JS_ATOM_Symbol_asyncDispose, 0),
};

