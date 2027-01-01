static int js_arguments_define_own_property(JSContext *ctx,
                                            JSValueConst this_obj,
                                            JSAtom prop, JSValueConst val,
                                            JSValueConst getter,
                                            JSValueConst setter, int flags)
{
    JSObject *p;
    uint32_t idx;
    p = JS_VALUE_GET_OBJ(this_obj);
    /* convert to normal array when redefining an existing numeric field */
    if (p->fast_array && JS_AtomIsArrayIndex(ctx, &idx, prop) &&
        idx < p->u.array.count) {
        if (convert_fast_array_to_array(ctx, p))
            return -1;
    }
    /* run the default define own property */
    return JS_DefineProperty(ctx, this_obj, prop, val, getter, setter,
                             flags | JS_PROP_NO_EXOTIC);
}

static const JSClassExoticMethods js_arguments_exotic_methods = {
    .define_own_property = js_arguments_define_own_property,
};

static JSValue js_build_arguments(JSContext *ctx, int argc, JSValueConst *argv)
{
    JSValue val, *tab;
    JSProperty props[3];
    JSObject *p;
    int i;

    props[0].u.value = js_int32(argc); /* length */
    props[1].u.value = js_dup(ctx->array_proto_values); /* Symbol.iterator */
    props[2].u.getset.getter = JS_VALUE_GET_OBJ(js_dup(ctx->throw_type_error)); /* callee */
    props[2].u.getset.setter = JS_VALUE_GET_OBJ(js_dup(ctx->throw_type_error)); /* callee */

    val = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->arguments_shape),
                                JS_CLASS_ARGUMENTS, props);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_OBJ(val);

    /* initialize the fast array part */
    tab = NULL;
    if (argc > 0) {
        tab = js_malloc(ctx, sizeof(tab[0]) * argc);
        if (!tab)
            goto fail;
        for(i = 0; i < argc; i++) {
            tab[i] = js_dup(argv[i]);
        }
    }
    p->u.array.u.values = tab;
    p->u.array.count = argc;

    return val;
 fail:
    JS_FreeValue(ctx, val);
    return JS_EXCEPTION;
}

#define GLOBAL_VAR_OFFSET 0x40000000
#define ARGUMENT_VAR_OFFSET 0x20000000

static void js_mapped_arguments_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    if (p->fast_array) {
        JSVarRef **var_refs = p->u.array.u.var_refs;
        int i;
        if (var_refs) {
            for(i = 0; i < p->u.array.count; i++) {
                if (var_refs[i])
                    free_var_ref(rt, var_refs[i]);
            }
            js_free_rt(rt, var_refs);
        }
    }
}

static void js_mapped_arguments_mark(JSRuntime *rt, JSValueConst val,
                                     JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    if (p->fast_array) {
        JSVarRef **var_refs = p->u.array.u.var_refs;
        int i;
        if (var_refs) {
            for(i = 0; i < p->u.array.count; i++) {
                // only detached and coroutine var_refs are GC objects
                JSVarRef *vr = var_refs[i];
                if (vr && (vr->is_detached || vr->is_coro))
                    mark_func(rt, &vr->header);
            }
        }
    }
}

/* legacy arguments object: add references to the function arguments */
static JSValue js_build_mapped_arguments(JSContext *ctx, int argc,
                                         JSValueConst *argv,
                                         JSStackFrame *sf, int arg_count)
{
    JSValue val;
    JSProperty props[3];
    JSVarRef **tab, *var_ref;
    JSObject *p;
    int i, j;

    props[0].u.value = js_int32(argc); /* length */
    props[1].u.value = js_dup(ctx->array_proto_values); /* Symbol.iterator */
    props[2].u.value = js_dup(ctx->rt->current_stack_frame->cur_func); /* callee */

    val = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->mapped_arguments_shape),
                                JS_CLASS_MAPPED_ARGUMENTS, props);
    if (JS_IsException(val))
        return val;
    p = JS_VALUE_GET_OBJ(val);

    /* initialize the fast array part */
    tab = NULL;
    if (argc > 0) {
        tab = js_malloc(ctx, sizeof(tab[0]) * argc);
        if (!tab)
            goto fail;
        for(i = 0; i < arg_count; i++) {
            var_ref = get_var_ref(ctx, sf, i, true);
            if (!var_ref)
                goto fail1;
            tab[i] = var_ref;
        }
        for(i = arg_count; i < argc; i++) {
            var_ref = js_create_var_ref(ctx, true);
            if (!var_ref) {
            fail1:
                for(j = 0; j < i; j++)
                    free_var_ref(ctx->rt, tab[j]);
                js_free(ctx, tab);
                goto fail;
            }
            var_ref->value = js_dup(argv[i]);
            tab[i] = var_ref;
        }
    }
    p->u.array.u.var_refs = tab;
    p->u.array.count = argc;
    return val;
 fail:
    JS_FreeValue(ctx, val);
    return JS_EXCEPTION;
}

static JSValue build_for_in_iterator(JSContext *ctx, JSValue obj)
{
    JSObject *p;
    JSPropertyEnum *tab_atom;
    int i;
    JSValue enum_obj, obj1;
    JSForInIterator *it;
    uint32_t tag, tab_atom_count;

    tag = JS_VALUE_GET_TAG(obj);
    if (tag != JS_TAG_OBJECT && tag != JS_TAG_NULL && tag != JS_TAG_UNDEFINED) {
        obj = JS_ToObjectFree(ctx, obj);
        if (JS_IsException(obj))
            return JS_EXCEPTION;
    }

    it = js_malloc(ctx, sizeof(*it));
    if (!it) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    enum_obj = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_FOR_IN_ITERATOR);
    if (JS_IsException(enum_obj)) {
        js_free(ctx, it);
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    it->is_array = false;
    it->obj = obj;
    it->idx = 0;
    it->walked = NULL;
    p = JS_VALUE_GET_OBJ(enum_obj);
    p->u.for_in_iterator = it;

    if (tag == JS_TAG_NULL || tag == JS_TAG_UNDEFINED)
        return enum_obj;

    /* fast path: assume no enumerable properties in the prototype chain */
    obj1 = js_dup(obj);
    for(;;) {
        obj1 = JS_GetPrototypeFree(ctx, obj1);
        if (JS_IsNull(obj1))
            break;
        if (JS_IsException(obj1))
            goto fail;
        if (JS_GetOwnPropertyNamesInternal(ctx, &tab_atom, &tab_atom_count,
                                           JS_VALUE_GET_OBJ(obj1),
                                           JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY)) {
            JS_FreeValue(ctx, obj1);
            goto fail;
        }
        js_free_prop_enum(ctx, tab_atom, tab_atom_count);
        if (tab_atom_count != 0) {
            JS_FreeValue(ctx, obj1);
            goto slow_path;
        }
        /* must check for timeout to avoid infinite loop */
        if (js_poll_interrupts(ctx)) {
            JS_FreeValue(ctx, obj1);
            goto fail;
        }
    }

    p = JS_VALUE_GET_OBJ(obj);

    if (p->fast_array) {
        JSShape *sh;
        JSShapeProperty *prs;
        /* check that there are no enumerable normal fields */
        sh = p->shape;
        for(i = 0, prs = get_shape_prop(sh); i < sh->prop_count; i++, prs++) {
            if (prs->flags & JS_PROP_ENUMERABLE)
                goto normal_case;
        }
        /* for fast arrays, we only store the number of elements */
        it->is_array = true;
        it->array_length = p->u.array.count;
    } else {
    normal_case:
        if (JS_GetOwnPropertyNamesInternal(ctx, &tab_atom, &tab_atom_count, p,
                                   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY))
            goto fail;
        for(i = 0; i < tab_atom_count; i++) {
            if (JS_SetPropertyInternal(ctx, enum_obj, tab_atom[i].atom, JS_NULL, 0) < 0) {
                js_free_prop_enum(ctx, tab_atom, tab_atom_count);
                goto fail;
            }
        }
        js_free_prop_enum(ctx, tab_atom, tab_atom_count);
    }
    return enum_obj;

 slow_path:
    /* non enumerable properties hide the enumerables ones in the
       prototype chain */
    obj1 = js_dup(obj);
    for(;;) {
        if (JS_GetOwnPropertyNamesInternal(ctx, &tab_atom, &tab_atom_count,
                                           JS_VALUE_GET_OBJ(obj1),
                                           JS_GPN_STRING_MASK | JS_GPN_SET_ENUM)) {
            JS_FreeValue(ctx, obj1);
            goto fail;
        }
        for(i = 0; i < tab_atom_count; i++) {
            if (JS_DefinePropertyValue(ctx, enum_obj, tab_atom[i].atom, JS_NULL,
                                       (tab_atom[i].is_enumerable ?
                                        JS_PROP_ENUMERABLE : 0)) < 0) {
                js_free_prop_enum(ctx, tab_atom, tab_atom_count);
                JS_FreeValue(ctx, obj1);
                goto fail;
            }
        }
        js_free_prop_enum(ctx, tab_atom, tab_atom_count);
        obj1 = JS_GetPrototypeFree(ctx, obj1);
        if (JS_IsNull(obj1))
            break;
        if (JS_IsException(obj1))
            goto fail;
        /* must check for timeout to avoid infinite loop */
        if (js_poll_interrupts(ctx)) {
            JS_FreeValue(ctx, obj1);
            goto fail;
        }
    }
    return enum_obj;

 fail:
    JS_FreeValue(ctx, enum_obj);
    return JS_EXCEPTION;
}

/* obj -> enum_obj */
static __exception int js_for_in_start(JSContext *ctx, JSValue *sp)
{
    sp[-1] = build_for_in_iterator(ctx, sp[-1]);
    if (JS_IsException(sp[-1]))
        return -1;
    return 0;
}

/* enum_obj -> enum_obj value done */
static __exception int js_for_in_next(JSContext *ctx, JSValue *sp)
{
    JSValue enum_obj;
    JSObject *p;
    JSAtom prop;
    JSForInIterator *it;
    int ret;

    enum_obj = sp[-1];
    /* fail safe */
    if (JS_VALUE_GET_TAG(enum_obj) != JS_TAG_OBJECT)
        goto done;
    p = JS_VALUE_GET_OBJ(enum_obj);
    if (p->class_id != JS_CLASS_FOR_IN_ITERATOR)
        goto done;
    it = p->u.for_in_iterator;

    for(;;) {
        if (it->is_array) {
            if (it->idx >= it->array_length)
                goto done;
            prop = __JS_AtomFromUInt32(it->idx);
            it->idx++;
        } else {
            JSShape *sh = it->walked ? it->walked : p->shape;
            JSShapeProperty *prs;
            if (it->idx >= sh->prop_count)
                goto done;
            prs = &get_shape_prop(sh)[it->idx];
            prop = prs->atom;
            it->idx++;
            if (prop == JS_ATOM_NULL || !(prs->flags & JS_PROP_ENUMERABLE))
                continue;
        }
        // check if the property was deleted unless we're dealing with a proxy
        JSValue obj = it->obj;
        if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
            JSObject *p = JS_VALUE_GET_OBJ(obj);
            if (p->class_id == JS_CLASS_PROXY)
                break;
        }
        ret = JS_HasProperty(ctx, obj, prop);
        if (ret < 0)
            return ret;
        if (ret)
            break;
    }
    /* return the property */
    sp[0] = JS_AtomToValue(ctx, prop);
    if (JS_IsException(sp[0]))
        return -1;
    sp[1] = JS_FALSE;
    return 0;
 done:
    /* return the end */
    sp[0] = JS_UNDEFINED;
    sp[1] = JS_TRUE;
    return 0;
}

static JSValue JS_GetIterator2(JSContext *ctx, JSValueConst obj,
                               JSValueConst method)
{
    JSValue enum_obj;

    enum_obj = JS_Call(ctx, method, obj, 0, NULL);
    if (JS_IsException(enum_obj))
        return enum_obj;
    if (!JS_IsObject(enum_obj)) {
        JS_FreeValue(ctx, enum_obj);
        return JS_ThrowTypeError(ctx, "Iterator result interface is not an object.");
    }
    return enum_obj;
}

static JSValue JS_GetIterator(JSContext *ctx, JSValueConst obj, bool is_async)
{
    JSValue method, ret, sync_iter;

    if (is_async) {
        method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_asyncIterator);
        if (JS_IsException(method))
            return method;
        if (JS_IsUndefined(method) || JS_IsNull(method)) {
            method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_iterator);
            if (JS_IsException(method))
                return method;
            sync_iter = JS_GetIterator2(ctx, obj, method);
            JS_FreeValue(ctx, method);
            if (JS_IsException(sync_iter))
                return sync_iter;
            ret = JS_CreateAsyncFromSyncIterator(ctx, sync_iter);
            JS_FreeValue(ctx, sync_iter);
            return ret;
        }
    } else {
        method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_iterator);
        if (JS_IsException(method))
            return method;
    }
    if (!JS_IsFunction(ctx, method)) {
        JS_FreeValue(ctx, method);
        return js_throw_not_iterable(ctx, obj);
    }
    ret = JS_GetIterator2(ctx, obj, method);
    JS_FreeValue(ctx, method);
    return ret;
}

/* return *pdone = 2 if the iterator object is not parsed */
static JSValue JS_IteratorNext2(JSContext *ctx, JSValueConst enum_obj,
                                JSValueConst method,
                                int argc, JSValueConst *argv, int *pdone)
{
    JSValue obj;

    /* fast path for the built-in iterators (avoid creating the
       intermediate result object) */
    if (JS_IsObject(method)) {
        JSObject *p = JS_VALUE_GET_OBJ(method);
        if (p->class_id == JS_CLASS_C_FUNCTION &&
            p->u.cfunc.cproto == JS_CFUNC_iterator_next) {
            JSCFunctionType func;
            JSValueConst args[1];

            /* in case the function expects one argument */
            if (argc == 0) {
                args[0] = JS_UNDEFINED;
                argv = args;
            }
            func = p->u.cfunc.c_function;
            return func.iterator_next(p->u.cfunc.realm, enum_obj, argc, argv,
                                      pdone, p->u.cfunc.magic);
        }
    }
    obj = JS_Call(ctx, method, enum_obj, argc, argv);
    if (JS_IsException(obj))
        goto fail;
    if (!JS_IsObject(obj)) {
        JS_FreeValue(ctx, obj);
        JS_ThrowTypeError(ctx, "iterator must return an object");
        goto fail;
    }
    *pdone = 2;
    return obj;
 fail:
    *pdone = false;
    return JS_EXCEPTION;
}

enum { JS_ITERATOR_NEXT_DROP_VALUE = 1 };

static JSValue JS_IteratorNext1(JSContext *ctx, JSValueConst enum_obj,
                                JSValueConst method,
                                int argc, JSValueConst *argv,
                                int *pdone, int flags)
{
    JSValue obj, value, done_val;
    int done;

    obj = JS_IteratorNext2(ctx, enum_obj, method, argc, argv, &done);
    if (JS_IsException(obj))
        goto fail;
    if (likely(done == 0)) {
        *pdone = false;
        return obj;
    } else if (done != 2) {
        JS_FreeValue(ctx, obj);
        *pdone = true;
        return JS_UNDEFINED;
    } else {
        done_val = JS_GetProperty(ctx, obj, JS_ATOM_done);
        if (JS_IsException(done_val))
            goto fail;
        *pdone = JS_ToBoolFree(ctx, done_val);
        value = JS_UNDEFINED;
        if (!*pdone && !(flags & JS_ITERATOR_NEXT_DROP_VALUE)) {
            value = JS_GetProperty(ctx, obj, JS_ATOM_value);
        }
        JS_FreeValue(ctx, obj);
        return value;
    }
 fail:
    JS_FreeValue(ctx, obj);
    *pdone = false;
    return JS_EXCEPTION;
}

/// A loop of a built-in function over an iterator asks nothing itself. The function of a script counts as a call, and an iterator of the engine
/// lets itself be stopped (js_array_iterator_next) or counts its steps at its end.
static JSValue JS_IteratorNext(JSContext *ctx, JSValueConst enum_obj,
                               JSValueConst method,
                               int argc, JSValueConst *argv, int *pdone)
{
    return JS_IteratorNext1(ctx, enum_obj, method, argc, argv, pdone, 0);
}

/// Whether a stop is on its way out. It is thrown once, so who takes the exception to reject a promise with it asks this first:
/// what is left of the jobs would run on otherwise, and nothing would stop it again.
static bool js_is_stopped(JSContext *ctx)
{
    return JS_IsUncatchableError(ctx->rt->current_exception);
}

/// A stop came while an iterator was closed because of an error. The interpreter goes on to look for a `catch` on the stack of its function, and none
/// may get the stop, so there is none any more. That is done here, because each further test in the loop of the interpreter costs all programs a
/// percent or more: the compiler gives its registers to other values then.
static no_inline __attribute__((cold)) void js_forget_catches(JSRuntime *rt)
{
    JSStackFrame *sf = rt->current_stack_frame;
    JSFunctionBytecode *b = sf ? JS_GetFunctionBytecode(sf->cur_func) : NULL;
    int i;

    for (i = 0; b && i < b->stack_size; i++) {
        JSValue *value = &sf->var_buf[b->var_count + i];
        if (JS_VALUE_GET_TAG(*value) == JS_TAG_CATCH_OFFSET)
            *value = JS_UNDEFINED;
    }
}

/* return < 0 in case of exception */
static int JS_IteratorClose(JSContext *ctx, JSValueConst enum_obj,
                            bool is_exception_pending)
{
    JSValue method, ret, ex_obj, ex_context = JS_UNDEFINED;
    int res;

    if (is_exception_pending && js_is_stopped(ctx))
        return -1;
    if (is_exception_pending) {
        ex_context = JS_GetExceptionAsyncContext(ctx->rt);
        ex_obj = ctx->rt->current_exception;
        ctx->rt->current_exception = JS_UNINITIALIZED;
        res = -1;
    } else {
        ex_obj = JS_UNDEFINED;
        res = 0;
    }
    method = JS_GetProperty(ctx, enum_obj, JS_ATOM_return);
    if (JS_IsException(method)) {
        res = -1;
        goto done;
    }
    if (JS_IsUndefined(method) || JS_IsNull(method)) {
        goto done;
    }
    ret = JS_CallFree(ctx, method, enum_obj, 0, NULL);
    if (!is_exception_pending) {
        if (JS_IsException(ret)) {
            res = -1;
        } else if (!JS_IsObject(ret)) {
            JS_ThrowTypeError(ctx, "Iterator result interface is not an object.");
            res = -1;
        }
    }
    JS_FreeValue(ctx, ret);
 done:
    if (is_exception_pending && js_is_stopped(ctx)) {
        js_forget_catches(ctx->rt);
        JS_FreeValue(ctx, ex_obj);
        JS_FreeValue(ctx, ex_context);
    } else if (is_exception_pending) {
        js_throw_from(ctx, ex_obj, ex_context);
    }
    return res;
}

static JSValue js_create_array_iterator(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv, int magic);
static void js_array_iterator_set_idx(JSValue iter, uint32_t idx);

static no_inline __attribute__((cold)) __exception int js_for_of_materialize(JSContext *ctx, JSValue *rec)
{
    JSValue arr = rec[0];
    uint32_t idx = (uint32_t)JS_VALUE_GET_PAYLOAD(rec[1]);
    JSValue iter = js_create_array_iterator(ctx, arr, 0, NULL, JS_ITERATOR_KIND_VALUE);
    if (JS_IsException(iter))
        return -1;
    js_array_iterator_set_idx(iter, idx);
    JS_FreeValue(ctx, arr);
    rec[0] = iter;
    rec[1] = js_dup(ctx->array_iterator_next);
    return 0;
}

static no_inline __attribute__((cold)) int js_for_of_close_uninit(JSContext *ctx, JSValue *rec, JSValue next)
{
    if (likely(ctx->std_array_iterator)) {
        JS_FreeValue(ctx, *rec);
        return 0;
    }
    JSValue pair[2] = { *rec, next };
    if (js_for_of_materialize(ctx, pair)) {
        *rec = pair[0];
        JS_FreeValue(ctx, pair[1]);
        return -1;
    }
    JS_FreeValue(ctx, pair[1]);
    *rec = pair[0];
    if (JS_IteratorClose(ctx, *rec, false))
        return -1;
    JS_FreeValue(ctx, *rec);
    return 0;
}

static no_inline __attribute__((cold)) void js_for_of_close_uninit_throw(JSContext *ctx, JSValue obj, JSValue next)
{
    if (likely(ctx->std_array_iterator))
        return;
    JSRuntime *rt = ctx->rt;
    JSValue ex_context = JS_GetExceptionAsyncContext(rt);
    JSValue ex_obj = rt->current_exception;
    rt->current_exception = JS_UNINITIALIZED;
    JSValue iter = js_create_array_iterator(ctx, obj, 0, NULL, JS_ITERATOR_KIND_VALUE);
    js_throw_from(ctx, ex_obj, ex_context);
    if (!JS_IsException(iter)) {
        js_array_iterator_set_idx(iter, (uint32_t)JS_VALUE_GET_PAYLOAD(next));
        JS_IteratorClose(ctx, iter, true);
        JS_FreeValue(ctx, iter);
    }
}

/* obj -> enum_rec (3 slots) */
static __exception int js_for_of_start(JSContext *ctx, JSValue *sp,
                                       bool is_async)
{
    JSValue op1, obj, method;
    op1 = sp[-1];
    obj = JS_GetIterator(ctx, op1, is_async);
    if (JS_IsException(obj))
        return -1;
    JS_FreeValue(ctx, op1);
    sp[-1] = obj;
    method = JS_GetProperty(ctx, obj, JS_ATOM_next);
    if (JS_IsException(method))
        return -1;
    sp[0] = method;
    return 0;
}

/// The start of a loop over anything but an ordinary array. The iterator that `entries()`, `keys()` and `values()` of a list give is its own
/// iterator and has the `next` of the engine while `std_array_iterator` holds, so nobody is asked. A function of its own, because the start for
/// ordinary arrays is part of its callers.
static no_inline __exception int js_for_of_start_iterator(JSContext *ctx, JSValue *sp)
{
    if (ctx->std_array_iterator && JS_VALUE_GET_TAG(sp[-1]) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(sp[-1]);
        if (p->class_id == JS_CLASS_ARRAY_ITERATOR && p->shape->prop_count == 0 &&
            p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY_ITERATOR])) {
            sp[0] = js_dup(ctx->array_iterator_next);
            return 0;
        }
    }
    return js_for_of_start(ctx, sp, false);
}

static __exception int js_for_of_start_lazy(JSContext *ctx, JSValue *sp)
{
    JSValue op1 = sp[-1];
    if (ctx->std_array_iterator && JS_VALUE_GET_TAG(op1) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(op1);
        if (p->class_id == JS_CLASS_ARRAY && p->fast_array &&
            p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) &&
            JS_VALUE_GET_TAG(p->prop[0].u.value) == JS_TAG_INT &&
            (p->shape == ctx->array_shape || !find_own_property1(p, JS_ATOM_Symbol_iterator))) {
            sp[0] = JS_MKVAL(JS_TAG_UNINITIALIZED, 0);
            return 0;
        }
    }
    return js_for_of_start_iterator(ctx, sp);
}

/* enum_rec [objs] -> enum_rec [objs] value done. There are 'offset'
   objs. If 'done' is true or in case of exception, 'enum_rec' is set
   to undefined. If 'done' is true, 'value' is always set to
   undefined. */
static __exception int js_for_of_next(JSContext *ctx, JSValue *sp, int offset)
{
    JSValue value = JS_UNDEFINED;
    int done = 1;
    JSValue *rec = sp + offset;

    if (likely(JS_VALUE_GET_TAG(rec[1]) == JS_TAG_UNINITIALIZED)) {
        JSObject *list = JS_VALUE_GET_OBJ(rec[0]);
        uint32_t idx = (uint32_t)JS_VALUE_GET_PAYLOAD(rec[1]);
        if (likely(list->fast_array && JS_VALUE_GET_TAG(list->prop[0].u.value) == JS_TAG_INT)) {
            uint32_t len = (uint32_t)JS_VALUE_GET_INT(list->prop[0].u.value);
            if (idx < list->u.array.count && idx < len) {
                rec[1] = JS_MKVAL(JS_TAG_UNINITIALIZED, idx + 1);
                sp[0] = js_dup(list->u.array.u.values[idx]);
                sp[1] = JS_FALSE;
                return 0;
            }
            if (idx >= len) {
                JS_FreeValue(ctx, rec[0]);
                rec[0] = JS_UNDEFINED;
                rec[1] = JS_UNDEFINED;
                sp[0] = JS_UNDEFINED;
                sp[1] = JS_TRUE;
                return 0;
            }
        }
        if (js_for_of_materialize(ctx, rec))
            return -1;
    }

    if (likely(!JS_IsUndefined(sp[offset]))) {
        value = JS_IteratorNext(ctx, sp[offset], sp[offset + 1], 0, NULL, &done);
        if (JS_IsException(value))
            done = -1;
        if (done) {
            /* value is JS_UNDEFINED or JS_EXCEPTION */
            /* replace the iteration object with undefined */
            JS_FreeValue(ctx, sp[offset]);
            sp[offset] = JS_UNDEFINED;
            if (done < 0) {
                return -1;
            } else {
                JS_FreeValue(ctx, value);
                value = JS_UNDEFINED;
            }
        }
    }
    sp[0] = value;
    sp[1] = js_bool(done);
    return 0;
}

static JSValue JS_IteratorGetCompleteValue(JSContext *ctx, JSValue obj,
                                           int *pdone)
{
    JSValue done_val, value;
    int done;
    done_val = JS_GetProperty(ctx, obj, JS_ATOM_done);
    if (JS_IsException(done_val))
        goto fail;
    done = JS_ToBoolFree(ctx, done_val);
    value = JS_GetProperty(ctx, obj, JS_ATOM_value);
    if (JS_IsException(value))
        goto fail;
    *pdone = done;
    return value;
 fail:
    *pdone = false;
    return JS_EXCEPTION;
}

static JSValue js_sync_dispose_wrapper(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv,
                                       int magic, JSValueConst *func_data);

static __exception int js_op_using_check(JSContext *ctx, JSValueConst val,
                                         int hint, JSValue *pmethod)
{
    JSValue method;
    bool is_sync_fallback = false;

    *pmethod = JS_UNDEFINED;
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return 0;
    if (!JS_IsObject(val)) {
        JS_ThrowTypeError(ctx, "Disposable value must be an object");
        return -1;
    }
    if (hint == 1) {
        method = JS_GetProperty(ctx, val, JS_ATOM_Symbol_asyncDispose);
        if (JS_IsException(method))
            return -1;
        if (JS_IsUndefined(method) || JS_IsNull(method)) {
            JS_FreeValue(ctx, method);
            method = JS_GetProperty(ctx, val, JS_ATOM_Symbol_dispose);
            if (JS_IsException(method))
                return -1;
            is_sync_fallback = true;
        }
    } else {
        method = JS_GetProperty(ctx, val, JS_ATOM_Symbol_dispose);
        if (JS_IsException(method))
            return -1;
    }
    if (JS_IsUndefined(method) || JS_IsNull(method)) {
        JS_ThrowTypeError(ctx, "value is not disposable");
        return -1;
    }
    if (!JS_IsFunction(ctx, method)) {
        JS_FreeValue(ctx, method);
        JS_ThrowTypeError(ctx, "dispose method is not a function");
        return -1;
    }
    if (is_sync_fallback) {
        JSValueConst data[1];
        JSValue wrapped;
        data[0] = method;
        wrapped = JS_NewCFunctionData(ctx, js_sync_dispose_wrapper, 0, 0,
                                      1, data);
        JS_FreeValue(ctx, method);
        if (JS_IsException(wrapped))
            return -1;
        method = wrapped;
    }
    *pmethod = method;
    return 0;
}

static __exception int js_iterator_get_value_done(JSContext *ctx, JSValue *sp)
{
    JSValue obj, value;
    int done;
    obj = sp[-1];
    if (!JS_IsObject(obj)) {
        JS_ThrowTypeError(ctx, "iterator must return an object");
        return -1;
    }
    value = JS_IteratorGetCompleteValue(ctx, obj, &done);
    if (JS_IsException(value))
        return -1;
    JS_FreeValue(ctx, obj);
    sp[-1] = value;
    sp[0] = js_bool(done);
    if (done) {
        // stack: iter_obj next catch_offset result. Clear iter_obj so
        // OP_iterator_close doesn't call return() on normal completion.
        JS_FreeValue(ctx, sp[-4]);
        sp[-4] = JS_UNDEFINED;
    }
    return 0;
}

static JSValue js_create_iterator_result(JSContext *ctx,
                                         JSValue val,
                                         bool done)
{
    JSValue obj;
    obj = JS_NewObject(ctx);
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, val);
        return obj;
    }
    if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_value,
                               val, JS_PROP_C_W_E) < 0) {
        goto fail;
    }
    if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_done,
                               js_bool(done), JS_PROP_C_W_E) < 0) {
    fail:
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue js_array_iterator_next(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv,
                                      int *pdone, int magic);

static JSValue js_create_array_iterator(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv, int magic);

static bool js_is_fast_array(JSContext *ctx, JSValue obj)
{
    /* Try and handle fast arrays explicitly */
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(obj);
        if (p->class_id == JS_CLASS_ARRAY && p->fast_array) {
            return true;
        }
    }
    return false;
}

/* Access an Array's internal JSValue array if available */
static bool js_get_fast_array(JSContext *ctx, JSValue obj,
                              JSValue **arrpp, uint32_t *countp)
{
    /* Try and handle fast arrays explicitly */
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(obj);
        if (p->class_id == JS_CLASS_ARRAY && p->fast_array) {
            *countp = p->u.array.count;
            *arrpp = p->u.array.u.values;
            return true;
        }
    }
    return false;
}

static __exception int js_append_enumerate(JSContext *ctx, JSValue *sp)
{
    JSValue iterator, enumobj, method, value;
    int is_array_iterator;
    JSValue *arrp;
    uint32_t i, count32, pos;

    if (JS_VALUE_GET_TAG(sp[-2]) != JS_TAG_INT) {
        JS_ThrowInternalError(ctx, "invalid index for append");
        return -1;
    }

    pos = JS_VALUE_GET_INT(sp[-2]);

    if (likely(ctx->std_array_iterator && JS_VALUE_GET_TAG(sp[-1]) == JS_TAG_OBJECT)) {
        JSObject *src = JS_VALUE_GET_OBJ(sp[-1]);
        if (likely(src->class_id == JS_CLASS_ARRAY && src->fast_array &&
                   src->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) &&
                   JS_VALUE_GET_TAG(src->prop[0].u.value) == JS_TAG_INT &&
                   (src->shape == ctx->array_shape || !find_own_property1(src, JS_ATOM_Symbol_iterator)))) {
            uint32_t count32 = src->u.array.count;
            uint32_t len = (uint32_t)JS_VALUE_GET_INT(src->prop[0].u.value);
            if (likely(len == count32 && JS_VALUE_GET_TAG(sp[-3]) == JS_TAG_OBJECT)) {
                JSObject *dst = JS_VALUE_GET_OBJ(sp[-3]);
                if (likely(dst->class_id == JS_CLASS_ARRAY && dst->fast_array &&
                           dst->extensible && pos == dst->u.array.count &&
                           JS_VALUE_GET_TAG(dst->prop[0].u.value) == JS_TAG_INT &&
                           (get_shape_prop(dst->shape)->flags & JS_PROP_WRITABLE) &&
                           count32 <= (uint32_t)INT32_MAX - pos)) {
                    uint32_t new_len = pos + count32;
                    if (count32 > 0) {
                        if (new_len > dst->u.array.u1.size && expand_fast_array(ctx, dst, new_len))
                            return -1;
                        JSValue *sv = src->u.array.u.values;
                        JSValue *dv = dst->u.array.u.values + pos;
                        for (i = 0; i < count32; i++)
                            dv[i] = js_dup(sv[i]);
                        dst->u.array.count = new_len;
                        if (new_len > (uint32_t)JS_VALUE_GET_INT(dst->prop[0].u.value))
                            dst->prop[0].u.value = js_int32(new_len);
                    }
                    sp[-2] = js_int32(new_len);
                    return 0;
                }
            }
        }
    }

    /* XXX: further optimisations:
       - use ctx->array_proto_values?
       - check if array_iterator_prototype next method is built-in and
         avoid constructing actual iterator object?
       - build this into js_for_of_start and use in all `for (x of o)` loops
     */
    if (JS_IsNull(sp[-1]) || JS_IsUndefined(sp[-1])) {
        JS_ThrowTypeError(ctx, "Spread syntax requires ...iterable not be null or undefined");
        return -1;
    }
    iterator = JS_GetProperty(ctx, sp[-1], JS_ATOM_Symbol_iterator);
    if (JS_IsException(iterator))
        return -1;
    /* Used to squelch a -Wcast-function-type warning. */
    JSCFunctionType ft = { .generic_magic = js_create_array_iterator };
    is_array_iterator = JS_IsCFunction(ctx, iterator,
                                       ft.generic,
                                       JS_ITERATOR_KIND_VALUE);
    JS_FreeValue(ctx, iterator);

    enumobj = JS_GetIterator(ctx, sp[-1], false);
    if (JS_IsException(enumobj))
        return -1;
    method = JS_GetProperty(ctx, enumobj, JS_ATOM_next);
    if (JS_IsException(method)) {
        JS_FreeValue(ctx, enumobj);
        return -1;
    }
    /* Used to squelch a -Wcast-function-type warning. */
    JSCFunctionType ft2 = { .iterator_next = js_array_iterator_next };
    if (is_array_iterator
            &&  JS_IsCFunction(ctx, method, ft2.generic, 0)
            &&  js_get_fast_array(ctx, sp[-1], &arrp, &count32)) {
        uint32_t len;
        if (js_get_length32(ctx, &len, sp[-1]))
            goto exception;
        /* if len > count32, the elements >= count32 might be read in
           the prototypes and might have side effects */
        if (len != count32)
            goto general_case;
        /* Handle fast arrays explicitly */
        for (i = 0; i < count32; i++) {
            if (JS_DefinePropertyValueUint32(ctx, sp[-3], pos++,
                                             js_dup(arrp[i]), JS_PROP_C_W_E) < 0)
                goto exception;
        }
    } else {
    general_case:
        for (;;) {
            int done;
            value = JS_IteratorNext(ctx, enumobj, method, 0, NULL, &done);
            if (JS_IsException(value))
                goto step_exception;
            if (done) {
                /* value is JS_UNDEFINED */
                break;
            }
            if (JS_DefinePropertyValueUint32(ctx, sp[-3], pos++, value, JS_PROP_C_W_E) < 0)
                goto exception;
        }
    }
    /* Note: could raise an error if too many elements */
    sp[-2] = js_int32(pos);
    JS_FreeValue(ctx, enumobj);
    JS_FreeValue(ctx, method);
    return 0;

exception:
    JS_IteratorClose(ctx, enumobj, true);
step_exception:
    JS_FreeValue(ctx, enumobj);
    JS_FreeValue(ctx, method);
    return -1;
}

/// Whether an object or one of its prototypes has a property, or answers for names that it has no property for.
static bool js_chain_knows(JSObject *p, JSAtom atom)
{
    for (; p; p = p->shape->proto)
        if (p->is_exotic || find_own_property1(p, atom))
            return true;
    return false;
}

/// `t[atom] = value` for an extensible object that is neither exotic nor a prototype, as long as no setter, no read-only property and
/// no exotic object has a say in it. Then a script cannot tell it from the general way. Returns 1 without a change if one has.
static int js_assign_plain(JSContext *ctx, JSObject *t, JSAtom atom, JSValueConst value)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, t, atom);

    if (prs) {
        if ((prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) != JS_PROP_WRITABLE)
            return 1;
        js_write_value(ctx, t, pr, js_dup(value));
        return 0;
    }
    if (js_chain_knows(t->shape->proto, atom))
        return 1;
    pr = add_property(ctx, t, atom, JS_PROP_C_W_E);
    if (unlikely(!pr))
        return -1;
    pr->u.value = js_dup(value);
    return 0;
}

/// Puts the shape of an object into the table under the hash of its names, so that its copies can share it. If an equal one is there already the object
/// takes that. Whoever has read `p->shape` before has to read it again.
static void js_shape_comes_back(JSRuntime *rt, JSObject *p)
{
    JSShape *sh = p->shape, *other;
    const JSShapeProperty *mine = get_shape_prop(sh);
    uint32_t h = shape_initial_hash(sh->proto);
    int i;

    assert(!sh->is_hashed && !sh->is_watched && sh->deleted_prop_count == 0);
    for (i = 0; i < sh->prop_count; i++)
        h = shape_hash(rt, h, mine[i].atom, mine[i].flags);
    for (other = rt->shape_hash[get_shape_hash(h, rt->shape_hash_bits)]; other; other = other->shape_hash_next) {
        const JSShapeProperty *theirs = get_shape_prop(other);
        if (other->hash != h || other->proto != sh->proto || other->answers_names != sh->answers_names || other->room != sh->room
            || other->prop_size != sh->prop_size || other->prop_count != sh->prop_count)
            continue;
        for (i = 0; i < sh->prop_count && theirs[i].atom == mine[i].atom && theirs[i].flags == mine[i].flags; i++)
            ;
        if (i == sh->prop_count) {
            p->shape = js_dup_shape(other);
            js_free_shape(rt, sh);
            return;
        }
    }
    sh->hash = h;
    sh->is_hashed = true;
    js_shape_hash_link(rt, sh);
}

static __exception int JS_CopyDataProperties(JSContext *ctx,
                                             JSValue target,
                                             JSValue source,
                                             JSValue excluded,
                                             bool setprop)
{
    JSPropertyEnum *tab_atom;
    JSValue val;
    uint32_t i, tab_atom_count;
    JSObject *p;
    JSObject *pexcl = NULL;
    int ret, gpn_flags;
    int desc_flags;
    bool is_enumerable;

    if (JS_VALUE_GET_TAG(source) != JS_TAG_OBJECT) {
        if (!JS_IsString(source))
            return 0;
        source = JS_ToObject(ctx, source);
        if (JS_IsException(source))
            return -1;
        ret = JS_CopyDataProperties(ctx, target, source, excluded, setprop);
        JS_FreeValue(ctx, source);
        return ret;
    }

    if (JS_VALUE_GET_TAG(excluded) == JS_TAG_OBJECT)
        pexcl = JS_VALUE_GET_OBJ(excluded);

    p = JS_VALUE_GET_OBJ(source);
    if (unlikely(p->shape->prop_count >= 256) && js_poll_work(ctx, p->shape->prop_count))
        return -1;

    if (likely(!p->is_exotic && !pexcl &&
               p->class_id == JS_CLASS_OBJECT &&
               JS_VALUE_GET_TAG(target) == JS_TAG_OBJECT)) {
        JSObject *t = JS_VALUE_GET_OBJ(target);
        if (likely(t != p && t->class_id == JS_CLASS_OBJECT &&
                   !t->is_exotic && t->extensible && !t->is_prototype)) {
            JSShape *sh = p->shape;
            uint32_t count = sh->prop_count;
            JSShapeProperty *prs = get_shape_prop(sh);
            JSRuntime *rt = ctx->rt;
            bool plain_order = true;
            bool exact_cwe = (t->shape->prop_count == 0 && sh->deleted_prop_count == 0 && !t->shape->is_watched &&
                              t->shape->proto == sh->proto && count > 0 &&
                              (sh->is_hashed || (count > JS_SHAPE_PROPERTIES_FOR_EACH && !sh->is_watched)));
            bool is_known = exact_cwe && sh->is_hashed && t2_copies_whole(rt, sh, t->shape, setprop);
            for (i = 0; !is_known && i < count; i++) {
                JSAtom atom = prs[i].atom;
                if (atom == JS_ATOM_NULL) {
                    exact_cwe = false;
                    continue;
                }
                if (__JS_AtomIsTaggedInt(atom)) {
                    plain_order = false;
                    break;
                }
                JSString *as = rt->atom_array[atom];
                if (as->atom_type != JS_ATOM_TYPE_STRING ||
                    js_may_be_number(as)) {
                    plain_order = false;
                    break;
                }
                uint8_t fl = prs[i].flags;
                if ((fl & JS_PROP_TMASK) != JS_PROP_NORMAL) {
                    plain_order = false;
                    break;
                }
                if ((fl & (JS_PROP_C_W_E | JS_PROP_LENGTH)) != JS_PROP_C_W_E)
                    exact_cwe = false;
            }
            if (likely(plain_order)) {
                for (i = 0; setprop && exact_cwe && !is_known && i < count; i++)
                    if (js_chain_knows(sh->proto, prs[i].atom))
                        goto general;
                if (exact_cwe) {
                    if (unlikely(!sh->is_hashed)) {
                        js_shape_comes_back(rt, p);
                        sh = p->shape;
                    }
                    if (!is_known)
                        t2_learn_copy(rt, sh, t->shape, setprop);
                    if (t->shape->prop_size < sh->prop_size) {
                        JSProperty *new_prop = js_resize_props(ctx, t, t->shape->prop_size, sh->prop_size);
                        if (unlikely(!new_prop))
                            return -1;
                        t->prop = new_prop;
                    }
                    for (i = 0; i < count; i++)
                        t->prop[i].u.value = js_dup(p->prop[i].u.value);
                    JSShape *old_sh = t->shape;
                    t->shape = js_dup_shape(sh);
                    js_free_shape(rt, old_sh);
                    return 0;
                }
                for (i = 0; i < count; i++) {
                    JSAtom atom = prs[i].atom;
                    if (js_poll_round(ctx, i))
                        return -1;
                    if (atom != JS_ATOM_NULL && (prs[i].flags & JS_PROP_ENUMERABLE)) {
                        ret = setprop ? js_assign_plain(ctx, t, atom, p->prop[i].u.value)
                                      : JS_DefinePropertyValue(ctx, target, atom, js_dup(p->prop[i].u.value), JS_PROP_C_W_E);
                        if (ret < 0)
                            return -1;
                        if (setprop && ret)
                            goto general;
                    }
                }
                return 0;
            }
        }
    }

general:
    gpn_flags = JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK;
    if (JS_GetOwnPropertyNamesInternal(ctx, &tab_atom, &tab_atom_count, p,
                                       gpn_flags))
        return -1;

    for (i = 0; i < tab_atom_count; i++) {
        if (js_poll_round(ctx, i))
            goto exception;
        if (pexcl) {
            ret = JS_GetOwnPropertyInternal(ctx, NULL, pexcl, tab_atom[i].atom);
            if (ret) {
                if (ret < 0)
                    goto exception;
                continue;
            }
        }
        /* test if the property is still there and enumerable */
        ret = JS_GetOwnPropertyFlagsInternal(ctx, &desc_flags, p, tab_atom[i].atom);
        if (ret < 0)
            goto exception;
        if (!ret)
            continue;
        is_enumerable = (desc_flags & JS_PROP_ENUMERABLE) != 0;
        if (!is_enumerable)
            continue;
        val = JS_GetProperty(ctx, source, tab_atom[i].atom);
        if (JS_IsException(val))
            goto exception;
        if (setprop)
            ret = JS_SetProperty(ctx, target, tab_atom[i].atom, val);
        else
            ret = JS_DefinePropertyValue(ctx, target, tab_atom[i].atom, val,
                                         JS_PROP_C_W_E);
        if (ret < 0)
            goto exception;
    }
    js_free_prop_enum(ctx, tab_atom, tab_atom_count);
    return 0;
 exception:
    js_free_prop_enum(ctx, tab_atom, tab_atom_count);
    return -1;
}

/* only valid inside C functions */
static JSValueConst JS_GetActiveFunction(JSContext *ctx)
{
    return ctx->rt->current_stack_frame->cur_func;
}

/* create a detached var ref */
static JSVarRef *js_create_var_ref(JSContext *ctx, bool is_gc_object)
{
    JSVarRef *var_ref;
    var_ref = js_malloc(ctx, sizeof(JSVarRef));
    if (!var_ref)
        return NULL;
    JS_REF_COUNT(var_ref) = 1;
    var_ref->is_detached = true;
    var_ref->is_coro = false;
    var_ref->value = JS_UNDEFINED;
    var_ref->pvalue = &var_ref->value;
    if (is_gc_object)
        add_gc_object(ctx->rt, &var_ref->header, JS_GC_OBJ_TYPE_VAR_REF);
    return var_ref;
}

/// The captured variable at `pvalue` in the frame, with a count for the caller.
static inline JSVarRef *js_open_var_ref(JSContext *ctx, JSStackFrame *sf, int var_ref_idx, JSValue *pvalue)
{
    JSVarRef *var_ref = js_malloc(ctx, sizeof(JSVarRef));

    if (!var_ref)
        return NULL;
    var_ref->is_detached = false;
    var_ref->is_lexical = false;
    var_ref->is_const = false;
    var_ref->var_ref_idx = var_ref_idx;
    var_ref->stack_frame = sf;
    var_ref->pvalue = pvalue;
    sf->var_refs[var_ref_idx] = var_ref;
    // keep the coroutine alive while a closure references its local
    var_ref->is_coro = (sf->cur_gc_obj != NULL);
    if (sf->cur_gc_obj) {
        JS_REF_COUNT(var_ref) = 1;
        JS_REF_COUNT_INC(sf->cur_gc_obj);
        add_gc_object(ctx->rt, &var_ref->header, JS_GC_OBJ_TYPE_VAR_REF);
    } else {
        JS_REF_COUNT(var_ref) = 2;
#ifndef NDEBUG
        ctx->rt->var_refs_held++;
#endif
    }
    return var_ref;
}

static JSVarRef *get_var_ref(JSContext *ctx, JSStackFrame *sf, int var_idx,
                             bool is_arg)
{
    JSObject *p;
    JSFunctionBytecode *b;
    JSVarRef *var_ref;
    JSValue *pvalue;
    int var_ref_idx;
    JSVarDef *vd;

    p = JS_VALUE_GET_OBJ(sf->cur_func);
    b = p->u.func.function_bytecode;

    if (is_arg) {
        vd = &b->vardefs[var_idx];
        pvalue = &sf->arg_buf[var_idx];
    } else {
        vd = &b->vardefs[b->arg_count + var_idx];
        pvalue = &sf->var_buf[var_idx];
    }

    /* If the variable is captured, use the pre-computed index for O(1) lookup */
    if (vd->is_captured) {
        var_ref_idx = vd->var_ref_idx;
        var_ref = sf->var_refs[var_ref_idx];
        if (var_ref) {
            /* reference to the already created local variable */
            JS_REF_COUNT_INC(var_ref);
            return var_ref;
        }

        return js_open_var_ref(ctx, sf, var_ref_idx, pvalue);
    } else {
        // not captured, e.g. from eval; copy the value
        var_ref = js_malloc(ctx, sizeof(JSVarRef));
        if (!var_ref)
            return NULL;
        JS_REF_COUNT(var_ref) = 1;
        var_ref->is_detached = true;
        var_ref->is_coro = false;
        var_ref->value = js_dup(*pvalue);
        var_ref->pvalue = &var_ref->value;
        add_gc_object(ctx->rt, &var_ref->header, JS_GC_OBJ_TYPE_VAR_REF);
        return var_ref;
    }
}

/// Up to so many captured variables of a function stand in its own block, behind the two properties that it is born with.
#define JS_VAR_REFS_INSIDE_MAX 40

static inline JSVarRef **js_var_refs_inside(JSObject *p)
{
    return (JSVarRef **)((uint8_t *)p + JS_PROPS_AT + 2 * sizeof(JSProperty));
}

static void js_set_variable_kind(JSClosureVar *cv, uint32_t flags)
{
    cv->closure_type = flags & 7;
    cv->is_const = flags >> 3 & 1;
    cv->is_lexical = flags >> 4 & 1;
    cv->var_kind = flags >> 5 & 15;
}

/// Steps over a number in an image.
static uint32_t js_next_number(const uint8_t **at)
{
    uint32_t number = 0;
    *at += get_leb128(&number, *at, *at + 5);
    return number;
}

/// The variable that a new closure of the running function captures, with a count for the caller.
static inline __attribute__((always_inline)) JSVarRef *js_capture(JSContext *ctx, const JSClosureVar *cv, const JSFunctionBytecode *outer,
                                                                  JSVarRef **cur_var_refs, JSStackFrame *sf)
{
    JSVarRef *var_ref;

    switch(cv->closure_type) {
    case JS_CLOSURE_LOCAL:
    case JS_CLOSURE_ARG: {
        bool is_arg = cv->closure_type == JS_CLOSURE_ARG;
        JSVarDef *vd = &outer->vardefs[is_arg ? cv->var_idx : outer->arg_count + cv->var_idx];
        if (unlikely(!vd->is_captured))
            return get_var_ref(ctx, sf, cv->var_idx, is_arg);
        var_ref = sf->var_refs[vd->var_ref_idx];
        if (!var_ref)
            return js_open_var_ref(ctx, sf, vd->var_ref_idx, is_arg ? &sf->arg_buf[cv->var_idx] : &sf->var_buf[cv->var_idx]);
        /* reuse the existing variable reference if it already exists */
        break;
    }
    case JS_CLOSURE_REF:
    case JS_CLOSURE_GLOBAL_REF:
        var_ref = cur_var_refs[cv->var_idx];
        break;
    default:
        abort();
    }
    JS_REF_COUNT_INC(var_ref);
    return var_ref;
}

/// What an unread function captures stands in its image, behind three sizes. The names there are passed over.
static no_inline __attribute__((minsize)) int js_capture_for_unread(JSContext *ctx, const JSFunctionBytecode *b, JSVarRef **var_refs, const JSFunctionBytecode *outer,
                                                                  JSVarRef **cur_var_refs, JSStackFrame *sf)
{
    const uint8_t *at = b->unread;

    for (int i = 0; i < 3; i++)
        js_next_number(&at);
    for (int i = 0; i < b->closure_var_count; i++) {
        JSClosureVar cv;
        js_next_number(&at);
        cv.var_idx = js_next_number(&at);
        js_set_variable_kind(&cv, js_next_number(&at));
        var_refs[i] = js_capture(ctx, &cv, outer, cur_var_refs, sf);
        if (!var_refs[i])
            return -1;
    }
    return 0;
}

static JSValue js_closure2(JSContext *ctx, JSValue func_obj,
                           JSFunctionBytecode *b,
                           JSVarRef **cur_var_refs,
                           JSStackFrame *sf)
{
    JSObject *p;
    JSVarRef **var_refs;
    int i;

    p = JS_VALUE_GET_OBJ(func_obj);
    p->u.func.function_bytecode = b;
    p->u.func.home_object = NULL;
    p->u.func.var_refs = NULL;
    if (b->closure_var_count) {
        JSFunctionBytecode *outer = sf ? JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode : NULL;
        if (p->var_refs_inside) {
            var_refs = js_var_refs_inside(p);
            memset(var_refs, 0, sizeof(var_refs[0]) * b->closure_var_count);
        } else {
            var_refs = js_mallocz(ctx, sizeof(var_refs[0]) * b->closure_var_count);
            if (!var_refs)
                goto fail;
        }
        p->u.func.var_refs = var_refs;
        if (unlikely(!b->closure_var)) {
            if (js_capture_for_unread(ctx, b, var_refs, outer, cur_var_refs, sf))
                goto fail;
            return func_obj;
        }
        for(i = 0; i < b->closure_var_count; i++) {
            JSVarRef *var_ref = js_capture(ctx, &b->closure_var[i], outer, cur_var_refs, sf);
            if (!var_ref)
                goto fail;
            var_refs[i] = var_ref;
        }
    }
    return func_obj;
 fail:
    /* bfunc is freed when func_obj is freed */
    JS_FreeValue(ctx, func_obj);
    return JS_EXCEPTION;
}

static JSValue js_instantiate_prototype(JSContext *ctx, JSObject *p, JSAtom atom, void *opaque)
{
    JSValue obj, this_val;
    int ret;

    this_val = JS_MKPTR(JS_TAG_OBJECT, p);
    obj = JS_NewObject(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    ret = JS_DefinePropertyValue(ctx, obj, JS_ATOM_constructor,
                                 js_dup(this_val),
                                 JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    if (ret < 0) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static const uint16_t func_kind_to_class_id[] = {
    [JS_FUNC_NORMAL] = JS_CLASS_BYTECODE_FUNCTION,
    [JS_FUNC_GENERATOR] = JS_CLASS_GENERATOR_FUNCTION,
    [JS_FUNC_ASYNC] = JS_CLASS_ASYNC_FUNCTION,
    [JS_FUNC_ASYNC_GENERATOR] = JS_CLASS_ASYNC_GENERATOR_FUNCTION,
};

static JSValue js_closure(JSContext *ctx, JSValue bfunc,
                          JSVarRef **cur_var_refs,
                          JSStackFrame *sf)
{
    JSFunctionBytecode *b;
    JSValue func_obj;
    JSAtom name_atom;

    b = JS_VALUE_GET_PTR(bfunc);
    name_atom = b->func_name;
    if (name_atom == JS_ATOM_NULL)
        name_atom = JS_ATOM_empty_string;
    if (likely(b->func_kind == JS_FUNC_NORMAL && ctx->function_shape)) {
        bool is_inside = b->closure_var_count <= JS_VAR_REFS_INSIDE_MAX && ctx->function_shape->prop_size == 2;
        JSValue name = JS_AtomToString(ctx, name_atom);
        JSObject *p = NULL;
        if (likely(!JS_IsException(name)))
            p = js_birth(ctx, ctx->function_shape, (JSObject){ .extensible = true, .var_refs_inside = is_inside, .class_id = JS_CLASS_BYTECODE_FUNCTION },
                         is_inside ? b->closure_var_count * sizeof(JSVarRef *) : 0);
        if (unlikely(!p)) {
            JS_FreeValue(ctx, name);
            JS_FreeValue(ctx, bfunc);
            return JS_EXCEPTION;
        }
        js_props_inside(p)[0].u.value = js_int32(b->defined_arg_count);
        js_props_inside(p)[1].u.value = name;
        func_obj = JS_MKPTR(JS_TAG_OBJECT, p);
        func_obj = js_closure2(ctx, func_obj, b, cur_var_refs, sf);
        if (unlikely(JS_IsException(func_obj)))
            goto fail;
    } else {
        func_obj = JS_NewObjectClass(ctx, func_kind_to_class_id[b->func_kind]);
        if (JS_IsException(func_obj)) {
            JS_FreeValue(ctx, bfunc);
            return JS_EXCEPTION;
        }
        func_obj = js_closure2(ctx, func_obj, b, cur_var_refs, sf);
        if (JS_IsException(func_obj)) {
            goto fail;
        }
        if (js_function_set_properties(ctx, func_obj, name_atom,
                                       b->defined_arg_count) < 0)
            goto fail;
    }

    if (b->func_kind & JS_FUNC_GENERATOR) {
        JSValue proto;
        int proto_class_id;
        /* generators have a prototype field which is used as
           prototype for the generator object */
        if (b->func_kind == JS_FUNC_ASYNC_GENERATOR)
            proto_class_id = JS_CLASS_ASYNC_GENERATOR;
        else
            proto_class_id = JS_CLASS_GENERATOR;
        proto = JS_NewObjectProto(ctx, ctx->class_proto[proto_class_id]);
        if (JS_IsException(proto))
            goto fail;
        if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_prototype, proto,
                                   JS_PROP_WRITABLE) < 0)
            goto fail;
    } else if (b->has_prototype) {
        /* add the 'prototype' property: delay instantiation to avoid
           creating cycles for every javascript function. The prototype
           object is created on the fly when first accessed */
        JS_SetConstructorBit(ctx, func_obj, true);
        if (JS_DefineAutoInitProperty(ctx, func_obj, JS_ATOM_prototype,
                                      JS_AUTOINIT_ID_PROTOTYPE, NULL,
                                      JS_PROP_WRITABLE) < 0)
            goto fail;
    }
    return func_obj;
 fail:
    /* bfunc is freed when func_obj is freed */
    JS_FreeValue(ctx, func_obj);
    return JS_EXCEPTION;
}

#define JS_DEFINE_CLASS_HAS_HERITAGE     (1 << 0)

static int js_op_define_class(JSContext *ctx, JSValue *sp,
                              JSAtom class_name, int class_flags,
                              JSVarRef **cur_var_refs,
                              JSStackFrame *sf, bool is_computed_name)
{
    JSValue bfunc, parent_class, proto = JS_UNDEFINED;
    JSValue ctor = JS_UNDEFINED, parent_proto = JS_UNDEFINED;
    JSFunctionBytecode *b;

    parent_class = sp[-2];
    bfunc = sp[-1];

    if (class_flags & JS_DEFINE_CLASS_HAS_HERITAGE) {
        if (JS_IsNull(parent_class)) {
            parent_proto = JS_NULL;
            parent_class = js_dup(ctx->function_proto);
        } else {
            if (!JS_IsConstructor(ctx, parent_class)) {
                JS_ThrowTypeError(ctx, "parent class must be a constructor");
                goto fail;
            }
            parent_proto = JS_GetProperty(ctx, parent_class, JS_ATOM_prototype);
            if (JS_IsException(parent_proto))
                goto fail;
            if (!JS_IsNull(parent_proto) && !JS_IsObject(parent_proto)) {
                JS_ThrowTypeError(ctx, "parent prototype must be an object or null");
                goto fail;
            }
        }
    } else {
        /* parent_class is JS_UNDEFINED in this case */
        parent_proto = js_dup(ctx->class_proto[JS_CLASS_OBJECT]);
        parent_class = js_dup(ctx->function_proto);
    }
    proto = JS_NewObjectProto(ctx, parent_proto);
    if (JS_IsException(proto))
        goto fail;

    b = JS_VALUE_GET_PTR(bfunc);
    assert(b->func_kind == JS_FUNC_NORMAL);
    ctor = JS_NewObjectProtoClass(ctx, parent_class,
                                  JS_CLASS_BYTECODE_FUNCTION);
    if (JS_IsException(ctor))
        goto fail;
    ctor = js_closure2(ctx, ctor, b, cur_var_refs, sf);
    bfunc = JS_UNDEFINED;
    if (JS_IsException(ctor))
        goto fail;
    js_method_set_home_object(ctx, ctor, proto);
    JS_SetConstructorBit(ctx, ctor, true);

    if (JS_DefinePropertyValue(ctx, ctor, JS_ATOM_length,
                               js_int32(b->defined_arg_count),
                               JS_PROP_CONFIGURABLE) < 0)
        goto fail;

    if (is_computed_name) {
        if (JS_DefineObjectNameComputed(ctx, ctor, sp[-3],
                                        JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    } else {
        if (JS_DefineObjectName(ctx, ctor, class_name, JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    }

    /* the constructor property must be first. It can be overriden by
       computed property names */
    if (JS_DefinePropertyValue(ctx, proto, JS_ATOM_constructor,
                               js_dup(ctor),
                               JS_PROP_CONFIGURABLE |
                               JS_PROP_WRITABLE | JS_PROP_THROW) < 0)
        goto fail;
    /* set the prototype property */
    if (JS_DefinePropertyValue(ctx, ctor, JS_ATOM_prototype,
                               js_dup(proto), JS_PROP_THROW) < 0)
        goto fail;

    JS_FreeValue(ctx, parent_proto);
    JS_FreeValue(ctx, parent_class);

    sp[-2] = ctor;
    sp[-1] = proto;
    return 0;
 fail:
    JS_FreeValue(ctx, parent_class);
    JS_FreeValue(ctx, parent_proto);
    JS_FreeValue(ctx, bfunc);
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, ctor);
    sp[-2] = JS_UNDEFINED;
    sp[-1] = JS_UNDEFINED;
    return -1;
}

