/* Function class */

static JSValue js_function_proto(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    return JS_UNDEFINED;
}

// CreateDynamicFunction from the spec
/* XXX: add a specific eval mode so that Function("}), ({") is rejected */
static JSValue js_function_constructor(JSContext *ctx, JSValueConst new_target,
                                       int argc, JSValueConst *argv, int magic)
{
    JSFunctionKindEnum func_kind = magic;
    int i, n, ret, count;
    JSValue s, code, proto, obj = JS_UNDEFINED;
    JSValue *strs;
    JSValueConst body_arg;
    StringBuffer b_s, *b = &b_s;
    JSCompileInfo info;
    JSString *p;

    // the last element is the body, the others are the parameters
    n = max_int(argc, 1);
    strs = js_malloc(ctx, n * sizeof(*strs));
    if (!strs)
        return JS_EXCEPTION;
    for(count = 0; count < argc; count++) {
        code = js_get_code_for_eval(ctx, argv[count]);
        if (JS_IsUndefined(code))
            code = JS_ToString(ctx, argv[count]);
        if (JS_IsException(code))
            goto fail2;
        strs[count] = code;
    }
    if (argc == 0)
        strs[count++] = JS_AtomToString(ctx, JS_ATOM_empty_string);
    n = count - 1; // number of parameters
    body_arg = argc > 0 ? argv[n] : vc(strs)[n];

    string_buffer_init(ctx, b, 0);
    string_buffer_putc8(b, '(');

    if (func_kind == JS_FUNC_ASYNC || func_kind == JS_FUNC_ASYNC_GENERATOR) {
        string_buffer_puts8(b, "async ");
    }
    string_buffer_puts8(b, "function");

    if (func_kind == JS_FUNC_GENERATOR || func_kind == JS_FUNC_ASYNC_GENERATOR) {
        string_buffer_putc8(b, '*');
    }
    string_buffer_puts8(b, " anonymous(");

    for(i = 0; i < n; i++) {
        if (i != 0) {
            string_buffer_putc8(b, ',');
        }
        if (string_buffer_concat_value(b, strs[i]))
            goto fail;
    }
    string_buffer_puts8(b, "\n) {\n");
    if (string_buffer_concat_value(b, strs[n]))
        goto fail;
    string_buffer_puts8(b, "\n})");
    s = string_buffer_end(b);
    if (JS_IsException(s))
        goto fail2;

    if (ctx->rt->dynamic_code_hooks.ensure_can_compile) {
        // the hook sees the source text without the parentheses
        p = JS_VALUE_GET_STRING(s);
        code = js_sub_string(ctx, p, 1, js_text_length(p) - 1);
        if (JS_IsException(code)) {
            JS_FreeValue(ctx, s);
            goto fail2;
        }
        info = (JSCompileInfo){
            .type = JS_COMPILE_FUNCTION,
            .code_string = code,
            .body_string = strs[n],
            .body_arg = body_arg,
            .param_count = n,
            .param_strings = vc(strs),
            .param_args = argv,
        };
        ret = js_ensure_can_compile(ctx, &info);
        JS_FreeValue(ctx, code);
        if (ret) {
            JS_FreeValue(ctx, s);
            goto fail2;
        }
    }

    obj = js_eval_string(ctx, ctx->global_obj, s, JS_EVAL_TYPE_INDIRECT, -1);
    JS_FreeValue(ctx, s);
    for(i = 0; i < count; i++)
        JS_FreeValue(ctx, strs[i]);
    js_free(ctx, strs);
    if (JS_IsException(obj))
        goto fail1;
    if (!JS_IsUndefined(new_target)) {
        /* set the prototype */
        proto = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
        if (JS_IsException(proto))
            goto fail1;
        if (!JS_IsObject(proto)) {
            JSContext *realm;
            JS_FreeValue(ctx, proto);
            realm = JS_GetFunctionRealm(ctx, new_target);
            if (!realm)
                goto fail1;
            proto = js_dup(realm->class_proto[func_kind_to_class_id[func_kind]]);
        }
        ret = JS_SetPrototypeInternal(ctx, obj, proto, true);
        JS_FreeValue(ctx, proto);
        if (ret < 0)
            goto fail1;
    }
    return obj;

 fail:
    string_buffer_free(b);
 fail2:
    for(i = 0; i < count; i++)
        JS_FreeValue(ctx, strs[i]);
    js_free(ctx, strs);
    return JS_EXCEPTION;
 fail1:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue js_to_object_receiver(JSContext *ctx, JSValueConst val)
{
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return js_throw_in_builtin(ctx, "Array.prototype", "requires that |this| not be null or undefined");
    return JS_ToObject(ctx, val);
}

/// The length of a list or of an object like one, for those who count with 32 bits: what is longer than they can count is as long as they can.
static __exception int js_get_length32(JSContext *ctx, uint32_t *pres,
                                       JSValueConst obj)
{
    int64_t len;
    int ret = js_get_length64(ctx, &len, obj);

    *pres = min_int64(len, UINT32_MAX);
    return ret;
}

/// The length of an array is always its first property, and always a value.
static __exception int js_get_length64(JSContext *ctx, int64_t *pres,
                                       JSValueConst obj)
{
    JSValue len_val;
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT && js_class_of(JS_VALUE_GET_OBJ(obj)) == JS_CLASS_ARRAY
        && JS_VALUE_GET_TAG(JS_VALUE_GET_OBJ(obj)->prop[0].u.value) == JS_TAG_INT) {
        *pres = JS_VALUE_GET_INT(JS_VALUE_GET_OBJ(obj)->prop[0].u.value);
        return 0;
    }
    len_val = JS_GetProperty(ctx, obj, JS_ATOM_length);
    if (JS_IsException(len_val)) {
        *pres = 0;
        return -1;
    }
    return JS_ToLengthFree(ctx, pres, len_val);
}

/// Where no element of an array has to go, its new length only has to be written down.
static __exception int js_set_length64(JSContext *ctx, JSValueConst obj,
                                       int64_t len)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);

    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT && js_class_of(p) == JS_CLASS_ARRAY && js_has_fast_elements(p) && len >= js_elements_length(p)
        && len <= INT32_MAX && (get_shape_prop(p->shape)->flags & JS_PROP_WRITABLE)) {
        set_value(ctx, &p->prop[0].u.value, js_int32(len));
        return true;
    }
    return JS_SetProperty(ctx, obj, JS_ATOM_length, js_int64(len));
}

static void free_arg_list(JSContext *ctx, JSValue *tab, uint32_t len)
{
    uint32_t i;
    for(i = 0; i < len; i++) {
        JS_FreeValue(ctx, tab[i]);
    }
    js_free(ctx, tab);
}

/* XXX: should use ValueArray */
static JSValue *build_arg_list(JSContext *ctx, uint32_t *plen,
                               JSValueConst array_arg)
{
    uint32_t len, i;
    JSValue *tab, ret;
    JSObject *p;

    if (JS_VALUE_GET_TAG(array_arg) != JS_TAG_OBJECT) {
        js_throw_evaluating(ctx, "second argument to Function.prototype.apply must be an Array-like object");
        return NULL;
    }
    if (js_get_length32(ctx, &len, array_arg))
        return NULL;
    if (len > JS_MAX_CALL_ARGUMENTS) {
        JS_ThrowStackOverflow(ctx);
        return NULL;
    }
    /* avoid allocating 0 bytes */
    tab = js_mallocz(ctx, sizeof(tab[0]) * max_uint32(1, len));
    if (!tab)
        return NULL;
    p = JS_VALUE_GET_OBJ(array_arg);
    if ((js_class_of(p) == JS_CLASS_ARRAY || js_class_of(p) == JS_CLASS_ARGUMENTS) &&
        js_has_fast_elements(p) &&
        len == js_elements_length(p)) {
        for(i = 0; i < len; i++) {
            tab[i] = js_dup(js_elements_as_values(p)[i]);
        }
    } else {
        for(i = 0; i < len; i++) {
            ret = js_poll_round(ctx, i) ? JS_EXCEPTION : JS_GetPropertyUint32(ctx, array_arg, i);
            if (JS_IsException(ret)) {
                free_arg_list(ctx, tab, i);
                return NULL;
            }
            tab[i] = ret;
        }
    }
    *plen = len;
    return tab;
}

/* magic value: 0 = normal apply, 1 = apply for constructor, 2 =
   Reflect.apply */
static JSValue js_function_apply(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv, int magic)
{
    JSValueConst this_arg, array_arg;
    uint32_t len;
    JSValue *tab, ret;

    if (magic == 1 && !JS_IsFunction(ctx, this_val))
        return JS_ThrowTypeErrorNotAConstructor(ctx, this_val);
    if (check_function(ctx, this_val))
        return JS_EXCEPTION;
    this_arg = argv[0];
    array_arg = argv[1];
    if ((JS_VALUE_GET_TAG(array_arg) == JS_TAG_UNDEFINED ||
         JS_VALUE_GET_TAG(array_arg) == JS_TAG_NULL) && magic != 2) {
        return JS_Call(ctx, this_val, this_arg, 0, NULL);
    }
    tab = build_arg_list(ctx, &len, array_arg);
    if (!tab)
        return JS_EXCEPTION;
    if (magic & 1) {
        ret = JS_CallConstructor2(ctx, this_val, this_arg, len, vc(tab));
    } else {
        ret = JS_Call(ctx, this_val, this_arg, len, vc(tab));
    }
    free_arg_list(ctx, tab, len);
    return ret;
}

static JSValue js_function_call(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    if (argc <= 0) {
        return JS_Call(ctx, this_val, JS_UNDEFINED, 0, NULL);
    } else {
        return JS_Call(ctx, this_val, argv[0], argc - 1, argv + 1);
    }
}

static JSValue js_function_bind(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSBoundFunction *bf;
    JSValue func_obj, name1, len_val;
    JSObject *p;
    int arg_count, i, ret;

    if (!JS_IsFunction(ctx, this_val))
        return JS_ThrowTypeError(ctx, "|this| is not a function inside Function.prototype.bind");

    JSValue prototype = JS_GetPrototype(ctx, this_val);

    if (JS_IsException(prototype))
        return JS_EXCEPTION;
    
    bool is_plain = JS_IsObject(prototype) && JS_VALUE_GET_OBJ(prototype) == JS_VALUE_GET_OBJ(ctx->function_proto);
    if (is_plain) {
        JSProperty props[2];
        props[0].u.value = js_int32(0);
        props[1].u.value = JS_UNDEFINED;
        func_obj = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->function_shape), JS_CLASS_BOUND_FUNCTION, props);
    } else {
        func_obj = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_BOUND_FUNCTION);
    }

    JS_FreeValue(ctx, prototype);

    if (JS_IsException(func_obj))
        return JS_EXCEPTION;
    p = JS_VALUE_GET_OBJ(func_obj);
    p->is_constructor = JS_IsConstructor(ctx, this_val);
    arg_count = max_int(0, argc - 1);
    bf = js_malloc(ctx, sizeof(*bf) + arg_count * sizeof(JSValue));
    if (!bf)
        goto exception;
    bf->func_obj = js_dup(this_val);
    bf->this_val = js_dup(argv[0]);
    bf->argc = arg_count;
    for(i = 0; i < arg_count; i++) {
        bf->argv[i] = js_dup(argv[i + 1]);
    }
    p->u.bound_function = bf;

    /* XXX: the spec could be simpler by only using GetOwnProperty */
    ret = JS_GetOwnProperty(ctx, NULL, this_val, JS_ATOM_length);
    if (ret < 0)
        goto exception;
    if (!ret) {
        len_val = js_int32(0);
    } else {
        len_val = JS_GetProperty(ctx, this_val, JS_ATOM_length);
        if (JS_IsException(len_val))
            goto exception;
        if (JS_VALUE_GET_TAG(len_val) == JS_TAG_INT) {
            /* most common case */
            int len1 = JS_VALUE_GET_INT(len_val);
            if (len1 <= arg_count)
                len1 = 0;
            else
                len1 -= arg_count;
            len_val = js_int32(len1);
        } else if (JS_VALUE_GET_NORM_TAG(len_val) == JS_TAG_FLOAT64) {
            double d = JS_VALUE_GET_FLOAT64(len_val);
            if (isnan(d)) {
                d = 0.0;
            } else {
                d = trunc(d);
                if (d <= (double)arg_count)
                    d = 0.0;
                else
                    d -= (double)arg_count; /* also converts -0 to +0 */
            }
            len_val = js_number(d);
        } else {
            JS_FreeValue(ctx, len_val);
            len_val = js_int32(0);
        }
    }
    if (is_plain)
        p->prop[0].u.value = len_val;
    else if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_length, len_val, JS_PROP_CONFIGURABLE) < 0)
        goto exception;

    name1 = JS_GetProperty(ctx, this_val, JS_ATOM_name);
    if (JS_IsException(name1))
        goto exception;
    if (!JS_IsString(name1)) {
        JS_FreeValue(ctx, name1);
        name1 = js_empty_string(ctx->rt);
    }
    name1 = JS_ConcatString3(ctx, "bound ", name1, "");
    if (JS_IsException(name1))
        goto exception;
    if (is_plain)
        p->prop[1].u.value = name1;
    else if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_name, name1, JS_PROP_CONFIGURABLE) < 0)
        goto exception;
    return func_obj;
 exception:
    JS_FreeValue(ctx, func_obj);
    return JS_EXCEPTION;
}

/// Bun prints a bound function with the name of the function that was bound.
static JSValue js_name_without_bound(JSContext *ctx, JSValue name)
{
    static const char prefix[] = "bound ";
    uint32_t i, len = sizeof(prefix) - 1;
    JSString *text;
    JSValue rest;

    if (JS_VALUE_GET_TAG(name) == JS_TAG_STRING_ROPE)
        name = JS_ToStringFree(ctx, name);
    if (JS_VALUE_GET_TAG(name) != JS_TAG_STRING)
        return name;
    text = JS_VALUE_GET_STRING(name);
    if (js_text_length(text) < len)
        return name;
    for (i = 0; i < len; i++)
        if (string_get(text, i) != prefix[i])
            return name;
    rest = js_sub_string(ctx, text, len, js_text_length(text));
    JS_FreeValue(ctx, name);
    return rest;
}

static JSValue js_function_toString(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    JSObject *p;
    JSFunctionKindEnum func_kind = JS_FUNC_NORMAL;
    const char *suff = "() { [native code] }";
    JSValue name = JS_UNDEFINED;

    if (!JS_IsFunction(ctx, this_val))
        return JS_ThrowTypeError(ctx, "Type error");

    p = JS_VALUE_GET_OBJ(this_val);
    if (js_class_has_bytecode(js_class_of(p))) {
        JSFunctionBytecode *b = p->u.func.function_bytecode;
        /* `b->source` must be pure ASCII or UTF-8 encoded */
        JSProperty *pr;
        JSShapeProperty *prs;
        if (b->source && !b->is_builtin)
            return JS_NewStringLen(ctx, b->source, b->source_len);
        if (b->has_place)
            return js_sub_string(ctx, b->program, b->source_pos,
                                 b->source_pos + b->source_len);
        prs = find_own_property(&pr, p, JS_ATOM_name);
        if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL &&
            JS_IsString(pr->u.value))
            name = js_dup(pr->u.value);
        else
            name = js_empty_string(ctx->rt);
        if (!b->is_builtin) {
            if (b->super_allowed && p->is_constructor) {
                bool is_anonymous = JS_VALUE_GET_TAG(name) == JS_TAG_STRING &&
                                    js_text_length(JS_VALUE_GET_STRING(name)) == 0;
                suff = is_anonymous ? "{ [bytecode] }" : " { [bytecode] }";
                return JS_ConcatString3(ctx, "class ", name, suff);
            }
            func_kind = b->func_kind;
            suff = "() { [bytecode] }";
        }
    }
    {
        const char *pref;

        switch(func_kind) {
        default:
        case JS_FUNC_NORMAL:
            pref = "function ";
            break;
        case JS_FUNC_GENERATOR:
            pref = "function *";
            break;
        case JS_FUNC_ASYNC:
            pref = "async function ";
            break;
        case JS_FUNC_ASYNC_GENERATOR:
            pref = "async function *";
            break;
        }
        // A proxy is callable even after it is revoked, so don't read
        // "name" through it: that throws for a revoked proxy and calls
        // the get trap otherwise.
        if (JS_IsUndefined(name) && js_class_of(p) != JS_CLASS_PROXY)
            name = JS_GetProperty(ctx, this_val, JS_ATOM_name);
        if (JS_IsUndefined(name))
            name = js_class_of(p) == JS_CLASS_PROXY ? JS_NewString(ctx, "ProxyObject") : js_empty_string(ctx->rt);
        if (!js_class_has_bytecode(js_class_of(p)))
            name = js_name_without_bound(ctx, name);
        return JS_ConcatString3(ctx, pref, name, suff);
    }
}

static JSValue js_function_hasInstance(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    int ret;
    ret = JS_OrdinaryIsInstanceOf(ctx, argv[0], this_val);
    if (ret < 0)
        return JS_EXCEPTION;
    else
        return js_bool(ret);
}

static const JSCFunctionListEntry js_function_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_call], 1, js_function_call ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_apply], 2, js_function_apply, 0 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_bind], 1, js_function_bind ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toString], 0, js_function_toString ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_hasInstance], 1, js_function_hasInstance ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_fileName], js_function_proto_fileName, NULL ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_lineNumber], js_function_proto_int32, NULL,
                         offsetof(JSFunctionBytecode, line_num)),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_columnNumber], js_function_proto_int32, NULL,
                         offsetof(JSFunctionBytecode, col_num)),
};

