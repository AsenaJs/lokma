/// The interpreter holds nothing that it runs: whoever calls it from C comes here. An object whose class can be called, as a function of the
/// host, needs no interpreter: it would only ask for an interrupt and go to the class.
static no_inline JSValue js_call_held(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    JSValue held = js_dup(func_obj), ret;
    JSClassCall *call = NULL;
    if (JS_VALUE_GET_TAG(func_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(func_obj)->class_id != JS_CLASS_BYTECODE_FUNCTION)
        call = ctx->rt->class_array[JS_VALUE_GET_OBJ(func_obj)->class_id].call;
    if (likely(call != NULL) && likely(--ctx->interrupt_counter > 0))
        ret = call(ctx, func_obj, this_obj, argc, argv, JS_CALL_FLAG_COPY_ARGV);
    else
        ret = JS_CallInternal(ctx, func_obj, this_obj, JS_UNDEFINED, argc, argv, JS_CALL_FLAG_COPY_ARGV);
    JS_FreeValue(ctx, held);
    return ret;
}

/// JS_Call for those who call again and again.
///
/// The function is held while it runs: a script can let go of the last reference to it in the middle. t2_call_copy() and t2_call() count it, and
/// so do js_call_held() and the two constructors below. They are the only ways into a function where neither the stack of the caller nor the
/// frame counts it. A generator, whose frame lies in its own data, holds itself while it runs.
static inline __attribute__((always_inline)) JSValue js_call_directly(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj,
                                                                      int argc, JSValueConst *argv)
{
    assert(!ctx->rt->host_is_asked);
    if (likely(JS_VALUE_GET_TAG(func_obj) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(func_obj);
        if (T2_IS_BUILT && p->class_id == JS_CLASS_BYTECODE_FUNCTION) {
            T2Code *code = p->u.func.function_bytecode->t2;
            if (likely(code != NULL) && likely(--ctx->interrupt_counter > 0))
                return code->small_frame ? t2_call_copy(ctx, p, this_obj, argc, (JSValue *)argv)
                                         : t2_call(ctx, p, this_obj, JS_UNDEFINED, argc, (JSValue *)argv, 0, false);
        } else if (p->class_id == JS_CLASS_C_FUNCTION && likely(--ctx->interrupt_counter > 0)) {
            return js_call_c_function(ctx, func_obj, this_obj, argc, argv, JS_CALL_FLAG_COPY_ARGV);
        }
    }
    return js_call_held(ctx, func_obj, this_obj, argc, argv);
}

JSValue JS_Call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj,
                int argc, JSValueConst *argv)
{
    return js_call_directly(ctx, func_obj, this_obj, argc, argv);
}

static JSValue JS_CallFree(JSContext *ctx, JSValue func_obj, JSValueConst this_obj,
                           int argc, JSValueConst *argv)
{
    JSValue res = JS_Call(ctx, func_obj, this_obj, argc, argv);
    JS_FreeValue(ctx, func_obj);
    return res;
}

/* warning: the refcount of the context is not incremented. Return
   NULL in case of exception (case of revoked proxy only) */
static JSContext *JS_GetFunctionRealm(JSContext *ctx, JSValueConst func_obj)
{
    JSObject *p;

    for(;;) {
        if (JS_VALUE_GET_TAG(func_obj) != JS_TAG_OBJECT)
            return ctx;
        p = JS_VALUE_GET_OBJ(func_obj);
        switch(p->class_id) {
        case JS_CLASS_C_FUNCTION:
            return p->u.cfunc.realm;
        case JS_CLASS_BYTECODE_FUNCTION:
        case JS_CLASS_GENERATOR_FUNCTION:
        case JS_CLASS_ASYNC_FUNCTION:
        case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
            return p->u.func.function_bytecode->realm;
        case JS_CLASS_PROXY:
            {
                JSProxyData *s = p->u.opaque;
                if (!s)
                    return ctx;
                if (s->is_revoked) {
                    JS_ThrowTypeErrorRevokedProxy(ctx);
                    return NULL;
                }
                func_obj = WriteBarrier_get(&s->target);
            }
            break;
        case JS_CLASS_BOUND_FUNCTION:
            func_obj = WriteBarrier_get(&p->u.bound_function->func_obj);
            break;
        default:
            return ctx;
        }
    }
}

static JSValue js_create_from_ctor(JSContext *ctx, JSValueConst ctor,
                                   int class_id)
{
    JSValue proto, obj;
    JSContext *realm;

    if (JS_IsUndefined(ctor)) {
        proto = js_dup(ctx->class_proto[class_id]);
    } else {
        if (likely(JS_VALUE_GET_TAG(ctor) == JS_TAG_OBJECT)) {
            JSObject *p = JS_VALUE_GET_OBJ(ctor);
            if (likely(!p->is_exotic)) {
                JSProperty *pr;
                JSShapeProperty *prs = find_own_property(&pr, p, JS_ATOM_prototype);
                if (likely(prs != NULL && !(prs->flags & JS_PROP_TMASK) && JS_IsObject(pr->u.value)))
                    return JS_NewObjectProtoClass(ctx, pr->u.value, class_id);
            }
        }
        proto = JS_GetProperty(ctx, ctor, JS_ATOM_prototype);
        if (JS_IsException(proto))
            return proto;
        if (!JS_IsObject(proto)) {
            JS_FreeValue(ctx, proto);
            realm = JS_GetFunctionRealm(ctx, ctor);
            if (!realm)
                return JS_EXCEPTION;
            proto = js_dup(realm->class_proto[class_id]);
        }
    }
    obj = JS_NewObjectProtoClass(ctx, proto, class_id);
    JS_FreeValue(ctx, proto);
    return obj;
}

/* argv[] is modified if (flags & JS_CALL_FLAG_COPY_ARGV) = 0. */
static JSValue JS_CallConstructorInternal(JSContext *ctx,
                                          JSValueConst func_obj,
                                          JSValueConst new_target,
                                          int argc, JSValueConst *argv,
                                          int flags)
{
    JSObject *p;
    JSFunctionBytecode *b;

    if (js_poll_interrupts(ctx))
        return JS_EXCEPTION;
    flags |= JS_CALL_FLAG_CONSTRUCTOR;
    if (unlikely(JS_VALUE_GET_TAG(func_obj) != JS_TAG_OBJECT))
        return JS_ThrowTypeErrorNotAConstructor(ctx, func_obj);
    p = JS_VALUE_GET_OBJ(func_obj);
    if (unlikely(!p->is_constructor))
        return JS_ThrowTypeErrorNotAConstructor(ctx, func_obj);
    if (unlikely(p->class_id != JS_CLASS_BYTECODE_FUNCTION)) {
        JSClassCall *call_func;
        call_func = ctx->rt->class_array[p->class_id].call;
        if (!call_func) {
            return JS_ThrowTypeErrorNotAFunction(ctx, func_obj);
        }
        return call_func(ctx, func_obj, new_target, argc,
                         argv, flags);
    }

    b = p->u.func.function_bytecode;
    if (b->is_derived_class_constructor) {
        return JS_CallInternal(ctx, func_obj, JS_UNDEFINED, new_target, argc, argv, flags);
    } else {
        JSValue obj, ret;
        /* legacy constructor behavior */
        obj = js_create_from_ctor(ctx, new_target, JS_CLASS_OBJECT);
        if (JS_IsException(obj))
            return JS_EXCEPTION;
        ret = JS_CallInternal(ctx, func_obj, obj, new_target, argc, argv, flags);
        if (JS_VALUE_GET_TAG(ret) == JS_TAG_OBJECT ||
            JS_IsException(ret)) {
            JS_FreeValue(ctx, obj);
            return ret;
        } else {
            JS_FreeValue(ctx, ret);
            return obj;
        }
    }
}

JSValue JS_CallConstructor2(JSContext *ctx, JSValueConst func_obj,
                            JSValueConst new_target,
                            int argc, JSValueConst *argv)
{
    JSValue held = js_dup(func_obj);
    JSValue ret = JS_CallConstructorInternal(ctx, func_obj, new_target,
                                             argc, argv,
                                             JS_CALL_FLAG_COPY_ARGV);
    JS_FreeValue(ctx, held);
    return ret;
}

JSValue JS_CallConstructor(JSContext *ctx, JSValueConst func_obj,
                           int argc, JSValueConst *argv)
{
    return JS_CallConstructor2(ctx, func_obj, func_obj, argc, argv);
}

JSValue JS_Invoke(JSContext *ctx, JSValueConst this_val, JSAtom atom,
                  int argc, JSValueConst *argv)
{
    JSValue func_obj;
    func_obj = JS_GetProperty(ctx, this_val, atom);
    if (JS_IsException(func_obj))
        return func_obj;
    return JS_CallFree(ctx, func_obj, this_val, argc, argv);
}

static JSValue JS_InvokeFree(JSContext *ctx, JSValue this_val, JSAtom atom,
                             int argc, JSValueConst *argv)
{
    JSValue res = JS_Invoke(ctx, this_val, atom, argc, argv);
    JS_FreeValue(ctx, this_val);
    return res;
}

