/* Reflect */

static JSValue js_reflect_apply(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    if (!JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "Reflect.apply requires the first argument be a function");
    if (argc < 3 || !JS_IsObject(argv[2]))
        return JS_ThrowTypeError(ctx, "Reflect.apply requires the third argument be an object");
    return js_function_apply(ctx, argv[0], max_int(0, argc - 1), argv + 1, 2);
}

static JSValue js_reflect_construct(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    JSValueConst func, array_arg, new_target;
    JSValue *tab, ret;
    uint32_t len;

    func = argv[0];
    array_arg = argv[1];
    if (!JS_IsConstructor(ctx, func))
        return JS_ThrowTypeError(ctx, "Reflect.construct requires the first argument be a constructor");
    if (argc > 2) {
        new_target = argv[2];
        if (!JS_IsConstructor(ctx, new_target))
            return JS_ThrowTypeError(ctx, "Reflect.construct requires the third argument be a constructor if present");
    } else {
        new_target = func;
    }
    if (!JS_IsObject(array_arg))
        return JS_ThrowTypeError(ctx, "Reflect.construct requires the second argument be an object");
    tab = build_arg_list(ctx, &len, array_arg);
    if (!tab)
        return JS_EXCEPTION;
    ret = JS_CallConstructor2(ctx, func, new_target, len, vc(tab));
    free_arg_list(ctx, tab, len);
    return ret;
}

static JSValue js_reflect_deleteProperty(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv)
{
    JSValueConst obj;
    JSAtom atom;
    int ret;

    obj = argv[0];
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "Reflect.deleteProperty requires the first argument be an object");
    atom = JS_ValueToAtom(ctx, argv[1]);
    if (unlikely(atom == JS_ATOM_NULL))
        return JS_EXCEPTION;
    ret = JS_DeleteProperty(ctx, obj, atom, 0);
    JS_FreeAtom(ctx, atom);
    if (ret < 0)
        return JS_EXCEPTION;
    else
        return js_bool(ret);
}

static JSValue js_reflect_get(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValueConst obj, prop, receiver;
    JSAtom atom;
    JSValue ret;

    obj = argv[0];
    prop = argv[1];
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "Reflect.get requires the first argument be an object");
    if (argc > 2)
        receiver = argv[2];
    else
        receiver = obj;
    atom = JS_ValueToAtom(ctx, prop);
    if (unlikely(atom == JS_ATOM_NULL))
        return JS_EXCEPTION;
    ret = JS_GetPropertyInternal(ctx, obj, atom, receiver, false);
    JS_FreeAtom(ctx, atom);
    return ret;
}

static JSValue js_reflect_has(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValueConst obj, prop;
    JSAtom atom;
    int ret;

    obj = argv[0];
    prop = argv[1];
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "Reflect.has requires the first argument be an object");
    atom = JS_ValueToAtom(ctx, prop);
    if (unlikely(atom == JS_ATOM_NULL))
        return JS_EXCEPTION;
    ret = JS_HasProperty(ctx, obj, atom);
    JS_FreeAtom(ctx, atom);
    if (ret < 0)
        return JS_EXCEPTION;
    else
        return js_bool(ret);
}

static JSValue js_reflect_set(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValueConst obj, prop, val, receiver;
    int ret;
    JSAtom atom;

    obj = argv[0];
    prop = argv[1];
    val = argv[2];
    if (argc > 3)
        receiver = argv[3];
    else
        receiver = obj;
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "Reflect.set requires the first argument be an object");
    atom = JS_ValueToAtom(ctx, prop);
    if (unlikely(atom == JS_ATOM_NULL))
        return JS_EXCEPTION;
    ret = JS_SetPropertyInternal2(ctx, obj, atom, js_dup(val), receiver, 0);
    JS_FreeAtom(ctx, atom);
    if (ret < 0)
        return JS_EXCEPTION;
    else
        return js_bool(ret);
}

static JSValue js_reflect_setPrototypeOf(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv)
{
    int ret;
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "Reflect.setPrototypeOf requires the first argument be an object");
    if (!JS_IsObject(argv[1]) && !JS_IsNull(argv[1]))
        return JS_ThrowTypeError(ctx, "Reflect.setPrototypeOf requires the second argument be either an object or null");
    ret = JS_SetPrototypeInternal(ctx, argv[0], argv[1], false);
    if (ret < 0)
        return JS_EXCEPTION;
    else
        return js_bool(ret);
}

static JSValue js_reflect_ownKeys(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    if (JS_VALUE_GET_TAG(argv[0]) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "Reflect.ownKeys requires the first argument be an object");
    return JS_GetOwnPropertyNames2(ctx, argv[0],
                                   JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK,
                                   JS_ITERATOR_KIND_KEY);
}

static const JSCFunctionListEntry js_reflect_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_apply], 3, js_reflect_apply ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_construct], 2, js_reflect_construct ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_defineProperty], 3, js_object_defineProperty, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_deleteProperty], 2, js_reflect_deleteProperty ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_get], 2, js_reflect_get ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getOwnPropertyDescriptor], 2, js_object_getOwnPropertyDescriptor, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getPrototypeOf], 1, js_object_getPrototypeOf, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_has], 2, js_reflect_has ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_isExtensible], 1, js_object_isExtensible, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_ownKeys], 1, js_reflect_ownKeys ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_preventExtensions], 1, js_object_preventExtensions, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_set], 3, js_reflect_set ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_setPrototypeOf], 2, js_reflect_setPrototypeOf ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Reflect", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_reflect_obj[] = {
    JS_OBJECT_DEF(&builtin[JS_ATOM_Reflect], js_reflect_funcs, countof(js_reflect_funcs), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE ),
};

