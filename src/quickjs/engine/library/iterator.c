#ifndef LOKMA_CORE
static void js_array_iterator_set_idx(JSValue iter, uint32_t idx)
{
    js_fields(JS_VALUE_GET_OBJ(iter), array_iterator_data)->idx = idx;
}

static void js_array_iterator_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSArrayIteratorData *it = js_fields(p, array_iterator_data);
    if (it) {
        WriteBarrier_destroy(rt, &it->obj);
        js_free_rt(rt, it);
    }
}

static void js_array_iterator_mark(JSRuntime *rt, JSValueConst val,
                                   JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSArrayIteratorData *it = js_fields(p, array_iterator_data);
    if (it) {
        WriteBarrier_mark(rt, &it->obj, mark_func);
    }
}
#else
#include <doors/states.h>
#include <JSInternalFieldObject.h>

static void js_array_iterator_set_idx(JSValue iter, uint32_t idx)
{
    JSInternalFieldObject *object = (JSInternalFieldObject *)(void *)JSValue_asCell(iter);
    VM *vm = MarkedBlock_blockFor(JSCell_structure(&object->object.cell))->vm;
    JSInternalFieldObject_put(vm, object, JSArrayIterator_Index, js_uint32(idx));
}
#endif

static JSValue js_create_array(JSContext *ctx, int len, JSValueConst *tab)
{
    JSValue obj = JS_NewArray(ctx);

    if (len > 0 && !JS_IsException(obj) && !js_elements_append_copies(ctx, JS_VALUE_GET_OBJ(obj), tab, len)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue js_create_array_iterator(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv, int magic)
{
    JSValue enum_obj, arr;
    JSArrayIteratorData *it;
    JSIteratorKindEnum kind;
    int class_id;

    kind = magic & 3;
    if (magic & 4) {
        /* string iterator case */
        arr = JS_ToStringCheckObject(ctx, this_val);
        class_id = JS_CLASS_STRING_ITERATOR;
    } else {
        arr = JS_ToObject(ctx, this_val);
        class_id = JS_CLASS_ARRAY_ITERATOR;
    }
    if (JS_IsException(arr))
        goto fail;
    enum_obj = JS_NewObjectClass(ctx, class_id);
    if (JS_IsException(enum_obj))
        goto fail;
    it = js_malloc(ctx, sizeof(*it));
    if (!it)
        goto fail1;
    WriteBarrier_initialize(&it->obj, JS_UNDEFINED);
    it->kind = kind;
    it->idx = 0;
    JS_SetOpaqueInternal(enum_obj, it);
    WriteBarrier_setOwned(ctx->rt, &it->obj, JS_VALUE_GET_OBJ(enum_obj), arr);
    return enum_obj;
 fail1:
    JS_FreeValue(ctx, enum_obj);
 fail:
    JS_FreeValue(ctx, arr);
    return JS_EXCEPTION;
}

static JSValue js_array_iterator_next(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv,
                                      int *pdone, int magic)
{
    JSArrayIteratorData *it;
    uint32_t len, idx;
    JSValue val, held;
    JSObject *p;

    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_ARRAY_ITERATOR);
    if (!it)
        goto fail1;
    if (JS_IsUndefined(WriteBarrier_get(&it->obj)))
        goto done;
    held = js_dup(WriteBarrier_get(&it->obj));
    idx = it->idx;
    p = JS_VALUE_GET_OBJ(held);
    if (is_typed_array(js_class_of(p))) {
        if (typed_array_is_oob(p)) {
            JS_ThrowTypeErrorArrayBufferOOB(ctx);
            goto fail2;
        }
        len = js_elements_length(p);
    } else {
        if (js_get_length32(ctx, &len, held)) {
        fail2:
            JS_FreeValue(ctx, held);
        fail1:
            *pdone = false;
            return JS_EXCEPTION;
        }
    }
    if (unlikely(idx >= 0x10000) && js_poll_round(ctx, idx))
        goto fail2;
    if (idx >= len) {
        js_count_quietly(ctx, idx);
        JS_FreeValue(ctx, held);
        WriteBarrier_set(ctx->rt, &it->obj, JS_VALUE_GET_OBJ(this_val), JS_UNDEFINED);
    done:
        *pdone = true;
        return JS_UNDEFINED;
    }
    it->idx = idx + 1;
    *pdone = false;
    if (it->kind == JS_ITERATOR_KIND_KEY) {
        JS_FreeValue(ctx, held);
        return js_uint32(idx);
    } else {
        val = JS_GetPropertyUint32(ctx, held, idx);
        JS_FreeValue(ctx, held);
        if (JS_IsException(val))
            return JS_EXCEPTION;
        if (it->kind == JS_ITERATOR_KIND_VALUE) {
            return val;
        } else {
            JSValue pair[2] = { js_uint32(idx), val };
            return JS_NewArrayFrom(ctx, 2, pair);
        }
    }
}

typedef struct JSIteratorWrapData {
    WriteBarrier wrapped_iter;
    WriteBarrier wrapped_next;
} JSIteratorWrapData;

#ifndef LOKMA_CORE
static void js_iterator_wrap_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorWrapData *it = js_fields(p, iterator_wrap_data);
    if (it) {
        WriteBarrier_destroy(rt, &it->wrapped_iter);
        WriteBarrier_destroy(rt, &it->wrapped_next);
        js_free_rt(rt, it);
    }
}

static void js_iterator_wrap_mark(JSRuntime *rt, JSValueConst val,
                                  JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorWrapData *it = js_fields(p, iterator_wrap_data);
    if (it) {
        WriteBarrier_mark(rt, &it->wrapped_iter, mark_func);
        WriteBarrier_mark(rt, &it->wrapped_next, mark_func);
    }
}

#endif
static JSValue js_iterator_wrap_next(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv,
                                     int *pdone, int magic)
{
    JSIteratorWrapData *it;
    JSValue method, ret;
    if (js_check_native_recursion(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx);
#ifndef LOKMA_CORE
    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_ITERATOR_WRAP);
#else
    it = js_state_of(ctx, this_val, JS_CLASS_ITERATOR_WRAP);
#endif
    if (!it)
        return JS_EXCEPTION;
    if (magic == GEN_MAGIC_NEXT)
#ifndef LOKMA_CORE
        return JS_IteratorNext(ctx, WriteBarrier_get(&it->wrapped_iter), WriteBarrier_get(&it->wrapped_next), argc, argv, pdone);
#else
        return JS_IteratorNext(ctx, WriteBarrier_get(&it->wrapped_iter), WriteBarrier_get(&it->wrapped_next), 0, NULL, pdone);
#endif
    method = JS_GetProperty(ctx, WriteBarrier_get(&it->wrapped_iter), JS_ATOM_return);
    if (JS_IsException(method))
        return JS_EXCEPTION;
    if (JS_IsNull(method) || JS_IsUndefined(method)) {
        *pdone = true;
        return JS_UNDEFINED;
    }
#ifndef LOKMA_CORE
    ret = JS_IteratorNext2(ctx, WriteBarrier_get(&it->wrapped_iter), method, argc, argv, pdone);
#else
    ret = JS_IteratorNext2(ctx, WriteBarrier_get(&it->wrapped_iter), method, 0, NULL, pdone);
#endif
    JS_FreeValue(ctx, method);
    return ret;
}

static const JSCFunctionListEntry js_iterator_wrap_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_iterator_wrap_next, GEN_MAGIC_NEXT ),
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_return], 0, js_iterator_wrap_next, GEN_MAGIC_RETURN ),
};

static int check_iterator(JSContext *ctx, JSValueConst obj);

static JSValue js_iterator_constructor_getset(JSContext *ctx,
                                              JSValueConst this_val,
                                              int argc, JSValueConst *argv,
                                              int magic,
                                              JSValueConst *func_data)
{
    int ret;

    if (magic) { // setter (the getter is registered with magic == 0)
        // SetterThatIgnoresPrototypeProperties(%Iterator.prototype%, "constructor", v)
        // argv[0] is the assigned value; it defaults to undefined because the
        // setter is registered with length 1 (see JS_AddIntrinsicBaseObjects).
        if (check_iterator(ctx, this_val) < 0)
            return JS_EXCEPTION;
        if (js_same_value(ctx, this_val, ctx->class_proto[JS_CLASS_ITERATOR]))
            return JS_ThrowTypeError(ctx, "Cannot assign to read-only property");
        ret = JS_GetOwnProperty(ctx, NULL, this_val, JS_ATOM_constructor);
        if (ret < 0)
            return JS_EXCEPTION;
        if (ret) {
            if (JS_SetProperty(ctx, this_val, JS_ATOM_constructor, js_dup(argv[0])) < 0)
                return JS_EXCEPTION;
        } else {
            if (JS_DefinePropertyValue(ctx, this_val, JS_ATOM_constructor,
                                       js_dup(argv[0]),
                                       JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                return JS_EXCEPTION;
        }
        return JS_UNDEFINED;
    }
    return js_dup(func_data[0]);
}

static JSValue js_iterator_constructor(JSContext *ctx, JSValueConst new_target,
                                       int argc, JSValueConst *argv)
{
    if (JS_TAG_OBJECT != JS_VALUE_GET_TAG(new_target))
        return js_throw_without_new(ctx);
#ifndef LOKMA_CORE
    JSObject *p = JS_VALUE_GET_OBJ(new_target);
    if (js_class_of(p) == JS_CLASS_C_FUNCTION)
        if (js_fields(p, cfunc).c_function.generic == js_iterator_constructor)
            return JS_ThrowTypeError(ctx, "abstract class not constructable");
#else
    if (JS_IsCFunction(ctx, new_target, js_iterator_constructor, 0))
        return JS_ThrowTypeError(ctx, "abstract class not constructable");
#endif
    return js_create_from_ctor(ctx, new_target, JS_CLASS_ITERATOR);
}

typedef struct JSIteratorConcatData {
    uint32_t index : 31; // elements (not pairs!) in values[] array
    uint32_t done : 1;
    uint32_t count : 31;
    uint32_t running : 1;
    WriteBarrier iter, next, values[];
} JSIteratorConcatData;

#ifndef LOKMA_CORE
static void js_iterator_concat_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorConcatData *it = js_fields(p, iterator_concat_data);
    if (it) {
        WriteBarrier_destroy(rt, &it->iter);
        WriteBarrier_destroy(rt, &it->next);
        for (uint32_t i = it->index; i < it->count; i++)
            WriteBarrier_destroy(rt, &it->values[i]);
        js_free_rt(rt, it);
    }
}

static void js_iterator_concat_mark(JSRuntime *rt, JSValueConst val,
                                    JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorConcatData *it = js_fields(p, iterator_concat_data);
    if (it) {
        WriteBarrier_mark(rt, &it->iter, mark_func);
        WriteBarrier_mark(rt, &it->next, mark_func);
        for (uint32_t i = it->index; i < it->count; i++)
            WriteBarrier_mark(rt, &it->values[i], mark_func);
    }
}

#endif
static JSValue js_iterator_concat_next(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv,
                                       int *pdone, int magic)
{
    JSValue iter, item, next, val;
    WriteBarrier *obj, *meth;
    JSIteratorConcatData *it;
    JSObject *owner;
    int done;

#ifndef LOKMA_CORE
    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_ITERATOR_CONCAT);
#else
    it = js_state_of(ctx, this_val, JS_CLASS_ITERATOR_CONCAT);
#endif
    if (!it)
        return JS_EXCEPTION;
    if (it->running)
        return JS_ThrowTypeError(ctx, "already running");
    if (it->done) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    owner = JS_VALUE_GET_OBJ(this_val);
    it->running = true;
next:
    if (it->index >= it->count) {
        *pdone = true;
        val = JS_UNDEFINED;
        goto done;
    }
    obj = &it->values[it->index + 0];
    meth = &it->values[it->index + 1];
    iter = WriteBarrier_get(&it->iter);
    if (JS_IsUndefined(iter)) {
        iter = JS_GetIterator2(ctx, WriteBarrier_get(obj), WriteBarrier_get(meth));
        if (JS_IsException(iter))
            goto fail;
        WriteBarrier_setOwned(ctx->rt, &it->iter, owner, iter);
    }
    next = WriteBarrier_get(&it->next);
    if (JS_IsUndefined(next)) {
        next = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next))
            goto fail;
        WriteBarrier_setOwned(ctx->rt, &it->next, owner, next);
    }
    item = JS_IteratorNext2(ctx, iter, next, 0, NULL, &done);
    if (JS_IsException(item))
        goto fail;
    if (!done) {
        *pdone = false;
        val = item;
        goto done;
    }
    // done==1 means really done, done==2 means "unknown, inspect object"
    if (done == 2) {
        val = JS_GetProperty(ctx, item, JS_ATOM_done);
        if (JS_IsException(val)) {
            JS_FreeValue(ctx, item);
            goto fail;
        }
        done = JS_ToBoolFree(ctx, val);
    }
    if (done) {
        JS_FreeValue(ctx, item);
        WriteBarrier_set(ctx->rt, &it->iter, owner, JS_UNDEFINED);
        WriteBarrier_set(ctx->rt, &it->next, owner, JS_UNDEFINED);
        WriteBarrier_set(ctx->rt, meth, owner, JS_UNDEFINED);
        WriteBarrier_set(ctx->rt, obj, owner, JS_UNDEFINED);
        it->index += 2;
        goto next;
    }
    val = JS_GetProperty(ctx, item, JS_ATOM_value);
    JS_FreeValue(ctx, item);
    if (JS_IsException(val))
        goto fail;
    *pdone = false;
done:
    it->running = false;
    return val;
fail:
    /* an abrupt completion finishes the iterator */
    it->done = true;
    val = JS_EXCEPTION;
    goto done;
}

static JSValue js_iterator_concat_return(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv,
                                         int *pdone, int magic)
{
    JSIteratorConcatData *it;
    JSObject *owner;
    int res;

#ifndef LOKMA_CORE
    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_ITERATOR_CONCAT);
#else
    it = js_state_of(ctx, this_val, JS_CLASS_ITERATOR_CONCAT);
#endif
    if (!it)
        return JS_EXCEPTION;
    if (it->running)
        return JS_ThrowTypeError(ctx, "already running");
    if (it->done) {
        /* a completed generator does not run IteratorClose */
        *pdone = true;
        return JS_UNDEFINED;
    }
    owner = JS_VALUE_GET_OBJ(this_val);
    res = 0;
    if (!JS_IsUndefined(WriteBarrier_get(&it->iter))) {
        it->running = true;
        res = JS_IteratorClose(ctx, WriteBarrier_get(&it->iter), false);
        it->running = false;
    }
    // the remaining iterables are never opened
    while (it->index < it->count) {
        WriteBarrier_set(ctx->rt, &it->values[it->index], owner, JS_UNDEFINED);
        it->index++;
    }
    WriteBarrier_set(ctx->rt, &it->iter, owner, JS_UNDEFINED);
    WriteBarrier_set(ctx->rt, &it->next, owner, JS_UNDEFINED);
    it->done = true;
    *pdone = true;
    if (res < 0)
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

static JSValue js_iterator_concat(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSIteratorConcatData *it;
    JSValue made, method;

#ifndef LOKMA_CORE
    made = JS_NewObjectClass(ctx, JS_CLASS_ITERATOR_CONCAT);
    if (JS_IsException(made))
        return JS_EXCEPTION;
    it = js_malloc(ctx, sizeof(*it) + 2*argc * sizeof(it->values[0]));
    if (!it)
        goto fail;
#else
    void *state;
    made = js_new_with_state(ctx, JS_CLASS_ITERATOR_CONCAT, sizeof(*it) + 2 * (size_t)argc * sizeof(it->values[0]), &state);
    if (JS_IsException(made))
        return JS_EXCEPTION;
    it = state;
#endif
    it->running = false;
    it->done = false;
    it->index = 0;
    it->count = 0;
    WriteBarrier_initialize(&it->iter, JS_UNDEFINED);
    WriteBarrier_initialize(&it->next, JS_UNDEFINED);
#ifndef LOKMA_CORE
    JS_SetOpaqueInternal(made, it);
#else
    js_state_ready(made, it);
#endif
    for (int i = 0; i < argc; i++) {
        JSValueConst obj = argv[i];
        if (!JS_IsObject(obj)) {
            JS_ThrowTypeError(ctx, "Iterator.concat expects all arguments to be objects");
            goto fail;
        }
        method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_iterator);
        if (JS_IsException(method))
            goto fail;
        if (!JS_IsFunction(ctx, method)) {
            JS_ThrowTypeError(ctx, "Iterator.concat expects all arguments to be iterable");
            JS_FreeValue(ctx, method);
            goto fail;
        }
        WriteBarrier_initialize(&it->values[it->count], JS_UNDEFINED);
        WriteBarrier_set(ctx->rt, &it->values[it->count++], JS_VALUE_GET_OBJ(made), obj);
        WriteBarrier_initialize(&it->values[it->count], JS_UNDEFINED);
        WriteBarrier_setOwned(ctx->rt, &it->values[it->count++], JS_VALUE_GET_OBJ(made), method);
    }
    return made;
fail:
    JS_FreeValue(ctx, made);
    return JS_EXCEPTION;
}

static JSValue js_iterator_from(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSValue method, iter, next, wrapper;
    JSIteratorWrapData *it;
    int ret;

    JSValueConst obj = argv[0];
    if (!JS_IsObject(obj) && !JS_IsString(obj))
        return JS_ThrowTypeError(ctx, "Iterator.from called on non-object");
    method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_iterator);
    if (JS_IsException(method))
        return JS_EXCEPTION;
    if (JS_IsNull(method) || JS_IsUndefined(method)) {
        iter = js_dup(obj);
    } else {
        iter = JS_Call(ctx, method, obj, 0, NULL);
    }
    JS_FreeValue(ctx, method);
    if (JS_IsException(iter))
        return JS_EXCEPTION;
    if (!JS_IsObject(iter)) {
        JS_FreeValue(ctx, iter);
        return JS_ThrowTypeError(ctx, "Iterator is not an object");
    }

    /* GetIteratorDirect */
    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next)) {
        JS_FreeValue(ctx, iter);
        return JS_EXCEPTION;
    }
    ret = JS_OrdinaryIsInstanceOf(ctx, iter, ctx->iterator_ctor);
    if (ret < 0)
        goto fail;
    if (ret) {
        JS_FreeValue(ctx, next);
        return iter;
    }

#ifndef LOKMA_CORE
    wrapper = JS_NewObjectClass(ctx, JS_CLASS_ITERATOR_WRAP);
    if (JS_IsException(wrapper))
        goto fail;
    it = js_malloc(ctx, sizeof(*it));
    if (!it) {
        JS_FreeValue(ctx, wrapper);
        goto fail;
    }
    WriteBarrier_initialize(&it->wrapped_iter, JS_UNDEFINED);
    WriteBarrier_initialize(&it->wrapped_next, JS_UNDEFINED);
    JS_SetOpaqueInternal(wrapper, it);
#else
    void *state;
    wrapper = js_new_with_state(ctx, JS_CLASS_ITERATOR_WRAP, sizeof(*it), &state);
    if (JS_IsException(wrapper))
        goto fail;
    it = state;
    js_state_ready(wrapper, it);
#endif
    WriteBarrier_setOwned(ctx->rt, &it->wrapped_iter, JS_VALUE_GET_OBJ(wrapper), iter);
    WriteBarrier_setOwned(ctx->rt, &it->wrapped_next, JS_VALUE_GET_OBJ(wrapper), next);
    return wrapper;
fail:
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return JS_EXCEPTION;
}

static int check_iterator(JSContext *ctx, JSValueConst obj)
{
    if (!JS_IsObject(obj)) {
        js_throw_in_builtin(ctx, "Iterator.prototype", "requires that |this| be an Object.");
        return -1;
    }
    return 0;
}

typedef struct JSIteratorHelperData {
    WriteBarrier obj;
    WriteBarrier next;
    WriteBarrier func;
    WriteBarrier inner;
    WriteBarrier *buf;
    int64_t count; // limit (drop, take), counter (filter, map, flatMap) or
                   // chunk/window size (chunks, windows)
    int buf_count; // number of values in |buf|
    int buf_size; // allocated size of |buf|
    JSIteratorHelperKindEnum kind : 8;
    uint8_t executing : 1;
    uint8_t done : 1;
    uint8_t allow_partial : 1; // yield a partial final window (windows)
} JSIteratorHelperData;

static JSValue js_create_iterator_helper(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv, int magic)
{
    JSValueConst func;
    JSValue obj, method;
    int64_t count;
    bool allow_partial;
    JSIteratorHelperData *it;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    func = JS_UNDEFINED;
    count = 0;
    allow_partial = false;

    switch(magic) {
    case JS_ITERATOR_HELPER_KIND_CHUNKS:
    case JS_ITERATOR_HELPER_KIND_WINDOWS:
        {
            const char *name;
            double d;
            bool ok;

            name = magic == JS_ITERATOR_HELPER_KIND_CHUNKS ? "chunkSize"
                                                           : "windowSize";
            // note: no coercion, the argument must be an integral number
            d = NAN;
            if (JS_IsNumber(argv[0]) && JS_ToFloat64(ctx, &d, argv[0]))
                goto fail;
            if (!isfinite(d) || trunc(d) != d) {
                JS_ThrowTypeError(ctx, "%s is not an integral number", name);
                goto fail;
            }
            if (d < 1 || d > UINT32_MAX) {
                JS_ThrowRangeError(ctx, "%s out of range", name);
                goto fail;
            }
            count = (int64_t)d;
            if (magic == JS_ITERATOR_HELPER_KIND_WINDOWS && argc > 1 &&
                !JS_IsUndefined(argv[1])) {
                ok = false;
                if (JS_IsString(argv[1])) {
                    const char *str = JS_ToCString(ctx, argv[1]);
                    if (!str)
                        goto fail;
                    allow_partial = !strcmp(str, "allow-partial");
                    ok = allow_partial || !strcmp(str, "only-full");
                    JS_FreeCString(ctx, str);
                }
                if (!ok) {
                    JS_ThrowTypeError(ctx, "undersized option must be 'allow-partial' or 'only-full'");
                    goto fail;
                }
            }
        }
        break;
    case JS_ITERATOR_HELPER_KIND_DROP:
    case JS_ITERATOR_HELPER_KIND_TAKE:
        {
            JSValue v;
            double dlimit;
            v = JS_ToNumber(ctx, argv[0]);
            if (JS_IsException(v))
                goto fail;
            JS_ToFloat64Free(ctx, &dlimit, v);
            if (isnan(dlimit)) {
                JS_ThrowRangeError(ctx, "Iterator.prototype.%s argument must not be NaN.",
                                   magic == JS_ITERATOR_HELPER_KIND_TAKE ? "take" : "drop");
                goto fail;
            }
            if (isfinite(dlimit) && dlimit > MAX_SAFE_INTEGER)
                goto range_error;
            dlimit = trunc(dlimit);
            if (dlimit < 0)
                goto range_error;
            // +Infinity means "no limit"; use MAX_SAFE_INTEGER
            count = isfinite(dlimit) ? (int64_t)dlimit : MAX_SAFE_INTEGER;
        }
        break;
    case JS_ITERATOR_HELPER_KIND_FILTER:
    case JS_ITERATOR_HELPER_KIND_FLAT_MAP:
    case JS_ITERATOR_HELPER_KIND_MAP:
        {
            func = argv[0];
            if (js_check_callback(ctx, func, "Iterator.prototype", "callback must be a function."))
                goto fail;
        }
        break;
    default:
        abort();
        break;
    }

    // exceptions from GetIteratorDirect don't close the iterator
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method))
        return JS_EXCEPTION;
#ifndef LOKMA_CORE
    obj = JS_NewObjectClass(ctx, JS_CLASS_ITERATOR_HELPER);
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, method);
        goto fail;
    }
    it = js_malloc(ctx, sizeof(*it));
    if (!it) {
        JS_FreeValue(ctx, obj);
        JS_FreeValue(ctx, method);
        goto fail;
    }
#else
    void *state;
    obj = js_new_with_state(ctx, JS_CLASS_ITERATOR_HELPER, sizeof(*it), &state);
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, method);
        goto fail;
    }
    it = state;
#endif
    it->kind = magic;
    WriteBarrier_initialize(&it->obj, this_val);
    WriteBarrier_initialize(&it->func, func);
    WriteBarrier_initialize(&it->next, JS_UNDEFINED);
    WriteBarrier_initialize(&it->inner, JS_UNDEFINED);
    it->buf = NULL;
    it->count = count;
    it->buf_count = 0;
    it->buf_size = 0;
    it->executing = 0;
    it->done = 0;
    it->allow_partial = allow_partial;
#ifndef LOKMA_CORE
    JS_SetOpaqueInternal(obj, it);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_OBJ(obj));
#else
    js_state_ready(obj, it);
#endif
    WriteBarrier_setOwned(ctx->rt, &it->next, JS_VALUE_GET_OBJ(obj), method);
    return obj;
range_error:
    JS_ThrowRangeError(ctx, "Iterator.prototype.%s argument must be non-negative safe integer or +Infinity",
                       magic == JS_ITERATOR_HELPER_KIND_TAKE ? "take" : "drop");
fail:
    JS_IteratorClose(ctx, this_val, true);
    return JS_EXCEPTION;
}

static JSValue js_iterator_proto_func(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv, int magic)
{
    JSValue item, method, ret, func, index_val, r;
    JSValueConst args[2];
    int64_t idx;
    int done;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    func = JS_UNDEFINED;
    method = JS_UNDEFINED;
    if (js_check_callback(ctx, argv[0], "Iterator.prototype",
                          magic == JS_ITERATOR_HELPER_KIND_FOR_EACH ? "requires the callback argument to be callable."
                                                                    : "callback must be a function."))
        goto fail;
    func = js_dup(argv[0]);
    /* GetIteratorDirect: propagates as is, no IteratorClose */
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method))
        goto step_fail;

    r = JS_UNDEFINED;

    switch(magic) {
    case JS_ITERATOR_HELPER_KIND_EVERY:
        {
            r = JS_TRUE;
            for (idx = 0; /*empty*/; idx++) {
                item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
                if (JS_IsException(item))
                    goto step_fail;
                if (done)
                    break;
                index_val = js_int64(idx);
                args[0] = item;
                args[1] = index_val;
                ret = JS_Call(ctx, func, JS_UNDEFINED, countof(args), args);
                JS_FreeValue(ctx, item);
                JS_FreeValue(ctx, index_val);
                if (JS_IsException(ret))
                    goto fail;
                if (!JS_ToBoolFree(ctx, ret)) {
                    if (JS_IteratorClose(ctx, this_val, false) < 0)
                        r = JS_EXCEPTION;
                    else
                        r = JS_FALSE;
                    break;
                }
                index_val = JS_UNDEFINED;
                ret = JS_UNDEFINED;
                item = JS_UNDEFINED;
            }
        }
        break;
    case JS_ITERATOR_HELPER_KIND_FIND:
        {
            for (idx = 0; /*empty*/; idx++) {
                item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
                if (JS_IsException(item))
                    goto step_fail;
                if (done)
                    break;
                index_val = js_int64(idx);
                args[0] = item;
                args[1] = index_val;
                ret = JS_Call(ctx, func, JS_UNDEFINED, countof(args), args);
                JS_FreeValue(ctx, index_val);
                if (JS_IsException(ret)) {
                    JS_FreeValue(ctx, item);
                    goto fail;
                }
                if (JS_ToBoolFree(ctx, ret)) {
                    if (JS_IteratorClose(ctx, this_val, false) < 0) {
                        JS_FreeValue(ctx, item);
                        r = JS_EXCEPTION;
                    } else {
                        r = item;
                    }
                    break;
                }
                JS_FreeValue(ctx, item);
                index_val = JS_UNDEFINED;
                ret = JS_UNDEFINED;
                item = JS_UNDEFINED;
            }
        }
        break;
    case JS_ITERATOR_HELPER_KIND_FOR_EACH:
        {
            for (idx = 0; /*empty*/; idx++) {
                item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
                if (JS_IsException(item))
                    goto step_fail;
                if (done)
                    break;
                index_val = js_int64(idx);
                args[0] = item;
                args[1] = index_val;
                ret = JS_Call(ctx, func, JS_UNDEFINED, countof(args), args);
                JS_FreeValue(ctx, item);
                JS_FreeValue(ctx, index_val);
                if (JS_IsException(ret))
                    goto fail;
                JS_FreeValue(ctx, ret);
                index_val = JS_UNDEFINED;
                ret = JS_UNDEFINED;
                item = JS_UNDEFINED;
            }
        }
        break;
    case JS_ITERATOR_HELPER_KIND_SOME:
        {
            r = JS_FALSE;
            for (idx = 0; /*empty*/; idx++) {
                item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
                if (JS_IsException(item))
                    goto step_fail;
                if (done)
                    break;
                index_val = js_int64(idx);
                args[0] = item;
                args[1] = index_val;
                ret = JS_Call(ctx, func, JS_UNDEFINED, countof(args), args);
                JS_FreeValue(ctx, item);
                JS_FreeValue(ctx, index_val);
                if (JS_IsException(ret))
                    goto fail;
                if (JS_ToBoolFree(ctx, ret)) {
                    if (JS_IteratorClose(ctx, this_val, false) < 0)
                        r = JS_EXCEPTION;
                    else
                        r = JS_TRUE;
                    break;
                }
                index_val = JS_UNDEFINED;
                ret = JS_UNDEFINED;
                item = JS_UNDEFINED;
            }
        }
        break;
    default:
        abort();
        break;
    }

    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, method);
    return r;
fail:
    // IfAbruptCloseIterator
    JS_IteratorClose(ctx, this_val, true);
step_fail:
    /* GetIteratorDirect and IteratorStepValue leave the iterator alone */
    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, method);
    return JS_EXCEPTION;
}

static JSValue js_iterator_proto_includes(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv)
{
    JSValue item, method;
    int64_t to_skip, skipped;
    double d;
    int done;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;

    // skippedElements is deliberately not coerced: anything that isn't an
    // integral Number (or +/-Infinity) is a TypeError, and the underlying
    // iterator is closed before the error propagates.
    to_skip = 0;
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (!JS_IsNumber(argv[1])) {
            JS_ThrowTypeError(ctx, "not a number");
            goto fail;
        }
        JS_ToFloat64(ctx, &d, argv[1]); // cannot fail
        if (isnan(d) || (isfinite(d) && trunc(d) != d)) {
            JS_ThrowTypeError(ctx, "not an integral number");
            goto fail;
        }
        if (d < 0 || (isfinite(d) && d > MAX_SAFE_INTEGER)) {
            JS_ThrowRangeError(ctx, "must be positive");
            goto fail;
        }
        // +Infinity means "skip everything"; use MAX_SAFE_INTEGER
        to_skip = isfinite(d) ? (int64_t)d : MAX_SAFE_INTEGER;
    }

    // Note: a failure here propagates without closing the iterator.
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method))
        return JS_EXCEPTION;

    for (skipped = 0; /*empty*/; /*empty*/) {
        item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
        if (JS_IsException(item)) {
            // IteratorStepValue marks the iterator done, it does not close it.
            JS_FreeValue(ctx, method);
            return JS_EXCEPTION;
        }
        if (done) {
            JS_FreeValue(ctx, method);
            return JS_FALSE;
        }
        if (skipped < to_skip) {
            skipped++;
        } else if (js_same_value_zero(ctx, item, argv[0])) {
            JS_FreeValue(ctx, item);
            JS_FreeValue(ctx, method);
            if (JS_IteratorClose(ctx, this_val, false) < 0)
                return JS_EXCEPTION;
            return JS_TRUE;
        }
        JS_FreeValue(ctx, item);
    }
fail:
    JS_IteratorClose(ctx, this_val, true);
    return JS_EXCEPTION;
}

static JSValue js_iterator_proto_reduce(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    JSValue item, method, ret, func, index_val, acc;
    JSValueConst args[3];
    int64_t idx;
    int done;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    acc = JS_UNDEFINED;
    func = JS_UNDEFINED;
    method = JS_UNDEFINED;
    if (js_check_callback(ctx, argv[0], "Iterator.prototype", "reducer argument must be a function."))
        goto exception;
    func = js_dup(argv[0]);
    /* GetIteratorDirect: propagates as is, no IteratorClose */
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method))
        goto step_exception;
    if (argc > 1) {
        acc = js_dup(argv[1]);
        idx = 0;
    } else {
        acc = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
        if (JS_IsException(acc))
            goto step_exception;
        if (done) {
            /* the iterator is already done, don't close it */
            JS_ThrowTypeError(ctx, "empty iterator");
            goto step_exception;
        }
        idx = 1;
    }
    for (/* empty */; /*empty*/; idx++) {
        item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
        if (JS_IsException(item))
            goto step_exception;
        if (done)
            break;
        index_val = js_int64(idx);
        args[0] = acc;
        args[1] = item;
        args[2] = index_val;
        ret = JS_Call(ctx, func, JS_UNDEFINED, countof(args), args);
        JS_FreeValue(ctx, item);
        JS_FreeValue(ctx, index_val);
        if (JS_IsException(ret))
            goto exception;
        JS_FreeValue(ctx, acc);
        acc = ret;
        index_val = JS_UNDEFINED;
        ret = JS_UNDEFINED;
        item = JS_UNDEFINED;
    }
    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, method);
    return acc;
exception:
    // IfAbruptCloseIterator
    JS_IteratorClose(ctx, this_val, true);
step_exception:
    /* GetIteratorDirect and IteratorStepValue leave the iterator alone */
    JS_FreeValue(ctx, acc);
    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, method);
    return JS_EXCEPTION;
}

static JSValue js_iterator_proto_toArray(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv)
{
    JSValue item, method, result;
    int64_t idx;
    int done;

    result = JS_UNDEFINED;
    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method))
        return JS_EXCEPTION;
    result = JS_NewArray(ctx);
    if (JS_IsException(result))
        goto exception;
    for (idx = 0; /*empty*/; idx++) {
        item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
        if (JS_IsException(item))
            goto exception;
        if (done)
            break;
        if (JS_DefinePropertyValueInt64(ctx, result, idx, item,
                                        JS_PROP_C_W_E | JS_PROP_THROW) < 0)
            goto exception;
    }
    if (JS_SetProperty(ctx, result, JS_ATOM_length, js_uint32(idx)) < 0)
        goto exception;
    JS_FreeValue(ctx, method);
    return result;
exception:
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, method);
    return JS_EXCEPTION;
}

static JSValue js_iterator_proto_join(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    JSValue item, method, sep = JS_UNDEFINED;
    StringBuffer b_s, *b = &b_s;
    JSString *p = NULL;
    bool first;
    int c, done;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    c = ',';    /* default separator */
    if (!JS_IsUndefined(argv[0])) {
        sep = JS_ToString(ctx, argv[0]);
        if (JS_IsException(sep)) {
            JS_IteratorClose(ctx, this_val, /*is_exception_pending*/true);
            return JS_EXCEPTION;
        }
        p = JS_VALUE_GET_STRING(sep);
        if (js_text_length(p) == 1 && !js_text_is_wide(p))
            c = str8(p)[0];
        else
            c = -1;
    }
    method = JS_GetProperty(ctx, this_val, JS_ATOM_next);
    if (JS_IsException(method)) {
        JS_FreeValue(ctx, sep);
        return JS_EXCEPTION;
    }
    string_buffer_init(ctx, b, 0);
    for (first = true; /*empty*/; first = false) {
        item = JS_IteratorNext(ctx, this_val, method, 0, NULL, &done);
        if (JS_IsException(item))
            goto fail;
        if (done)
            break;
        if (!first) {
            if (c >= 0)
                string_buffer_putc8(b, c);
            else
                string_buffer_concat(b, p, 0, js_text_length(p));
        }
        /* nullish values contribute the empty string */
        if (JS_IsNull(item) || JS_IsUndefined(item)) {
            JS_FreeValue(ctx, item);
            continue;
        }
        if (string_buffer_concat_value_free(b, item))
            goto close;
    }
    JS_FreeValue(ctx, method);
    JS_FreeValue(ctx, sep);
    return string_buffer_end(b);

close:
    JS_IteratorClose(ctx, this_val, /*is_exception_pending*/true);
fail:
    string_buffer_free(b);
    JS_FreeValue(ctx, method);
    JS_FreeValue(ctx, sep);
    return JS_EXCEPTION;
}

static JSValue js_async_dispose_to_undef(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv,
                                         int magic, JSValueConst *func_data);

static JSValue js_iterator_proto_dispose(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv)
{
    JSValue method;

    method = JS_GetProperty(ctx, this_val, JS_ATOM_return);
    if (JS_IsException(method))
        return JS_EXCEPTION;
    if (JS_IsUndefined(method))
        return JS_UNDEFINED;
    return JS_CallFree(ctx, method, this_val, 0, NULL);
}

static JSValue js_async_iterator_proto_dispose(JSContext *ctx,
                                               JSValueConst this_val,
                                               int argc, JSValueConst *argv)
{
    JSValue method, ret, promise, undef_fn, then_args[1], result;
    JSValue undef = JS_UNDEFINED;

    method = JS_GetProperty(ctx, this_val, JS_ATOM_return);
    if (JS_IsException(method)) {
        if (js_is_stopped(ctx))
            return JS_EXCEPTION;
        JSValue exc = JS_GetException(ctx);
        JSValue p = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&exc), 1);
        JS_FreeValue(ctx, exc);
        return p;
    }
    if (JS_IsUndefined(method)) {
        return js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&undef), 0);
    }
    ret = JS_Call(ctx, method, this_val, 0, NULL);
    JS_FreeValue(ctx, method);
    if (JS_IsException(ret)) {
        if (js_is_stopped(ctx))
            return JS_EXCEPTION;
        JSValue exc = JS_GetException(ctx);
        JSValue p = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&exc), 1);
        JS_FreeValue(ctx, exc);
        return p;
    }
    /* Wrap in Promise.resolve(ret).then(() => undefined) */
    promise = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&ret), 0);
    JS_FreeValue(ctx, ret);
    if (JS_IsException(promise))
        return promise;
    undef_fn = JS_NewCFunctionData(ctx, js_async_dispose_to_undef, 0, 0, 0,
                                   NULL);
    if (JS_IsException(undef_fn)) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    then_args[0] = undef_fn;
    result = JS_Invoke(ctx, promise, JS_ATOM_then, 1, vc(then_args));
    JS_FreeValue(ctx, undef_fn);
    JS_FreeValue(ctx, promise);
    return result;
}

static JSValue js_iterator_proto_iterator(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv)
{
    return js_dup(this_val);
}

static JSValue js_iterator_proto_get_toStringTag(JSContext *ctx, JSValueConst this_val)
{
    return JS_AtomToString(ctx, JS_ATOM_Iterator);
}

static JSValue js_iterator_proto_set_toStringTag(JSContext *ctx, JSValueConst this_val, JSValueConst val)
{
    int res;

    if (check_iterator(ctx, this_val) < 0)
        return JS_EXCEPTION;
    if (js_same_value(ctx, this_val, ctx->class_proto[JS_CLASS_ITERATOR]))
        return JS_ThrowTypeError(ctx, "Cannot assign to read-only property");
    res = JS_GetOwnProperty(ctx, NULL, this_val, JS_ATOM_Symbol_toStringTag);
    if (res < 0)
        return JS_EXCEPTION;
    if (res) {
        if (JS_SetProperty(ctx, this_val, JS_ATOM_Symbol_toStringTag, js_dup(val)) < 0)
            return JS_EXCEPTION;
    } else {
        if (JS_DefinePropertyValueConst(ctx, this_val, JS_ATOM_Symbol_toStringTag, val, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
            return JS_EXCEPTION;
    }
    return JS_UNDEFINED;
}

#ifndef LOKMA_CORE
static void js_iterator_helper_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorHelperData *it = js_fields(p, iterator_helper_data);
    if (it) {
        WriteBarrier_destroy(rt, &it->obj);
        WriteBarrier_destroy(rt, &it->func);
        WriteBarrier_destroy(rt, &it->next);
        WriteBarrier_destroy(rt, &it->inner);
        while (it->buf_count > 0)
            WriteBarrier_destroy(rt, &it->buf[--it->buf_count]);
        js_free_rt(rt, it->buf);
        js_free_rt(rt, it);
    }
}

static void js_iterator_helper_mark(JSRuntime *rt, JSValueConst val,
                                   JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSIteratorHelperData *it = js_fields(p, iterator_helper_data);
    if (it) {
        WriteBarrier_mark(rt, &it->obj, mark_func);
        WriteBarrier_mark(rt, &it->func, mark_func);
        WriteBarrier_mark(rt, &it->next, mark_func);
        WriteBarrier_mark(rt, &it->inner, mark_func);
        for (int i = 0; i < it->buf_count; i++)
            WriteBarrier_mark(rt, &it->buf[i], mark_func);
    }
}

#endif

static JSValue js_iterator_helper_array(JSContext *ctx, JSIteratorHelperData *it, bool windows)
{
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array))
        return array;
    JSObject *p = JS_VALUE_GET_OBJ(array);
    if (!js_elements_reserve(ctx, p, it->buf_count)) {
        JS_FreeValue(ctx, array);
        return JS_EXCEPTION;
    }
    for (int i = 0; i < it->buf_count; i++) {
        JSValue value = windows ? js_dup(WriteBarrier_get(&it->buf[i])) : WriteBarrier_take(ctx->rt, &it->buf[i]);
        js_elements_fill(p, i, value);
    }
    js_array_note_length(p, it->buf_count);
    if (!windows)
        it->buf_count = 0;
    return array;
}

/// Lets go of the values that `chunks` and `windows` have collected.
static void js_iterator_helper_forget(JSRuntime *rt, JSIteratorHelperData *it)
{
    while (it->buf_count > 0)
        WriteBarrier_clear(rt, &it->buf[--it->buf_count]);
}

static JSValue js_iterator_helper_next(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv,
                                      int *pdone, int magic)
{
    JSIteratorHelperData *it;
    JSObject *owner;
    bool finished;
    JSValue ret;

    if (js_check_native_recursion(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx);
    *pdone = false;
    finished = false;

    // Iterator.concat() objects are Iterator Helpers too
    if (JS_VALUE_GET_TAG(this_val) == JS_TAG_OBJECT &&
        js_class_of(JS_VALUE_GET_OBJ(this_val)) == JS_CLASS_ITERATOR_CONCAT) {
        if (magic == GEN_MAGIC_RETURN)
            return js_iterator_concat_return(ctx, this_val, argc, argv, pdone,
                                             magic);
        return js_iterator_concat_next(ctx, this_val, argc, argv, pdone, magic);
    }

#ifndef LOKMA_CORE
    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_ITERATOR_HELPER);
#else
    it = js_state_of(ctx, this_val, JS_CLASS_ITERATOR_HELPER);
#endif
    if (!it)
        return JS_EXCEPTION;
    if (it->executing)
        return JS_ThrowTypeError(ctx, "cannot invoke a running iterator");
    if (it->done) {
        *pdone = true;
        return JS_UNDEFINED;
    }

    owner = JS_VALUE_GET_OBJ(this_val);
    it->executing = 1;

    switch (it->kind) {
    case JS_ITERATOR_HELPER_KIND_CHUNKS:
    case JS_ITERATOR_HELPER_KIND_WINDOWS:
        {
            bool windows = it->kind == JS_ITERATOR_HELPER_KIND_WINDOWS;
            JSValue item;

            if (magic == GEN_MAGIC_RETURN)
                goto close;
            for (;;) {
                item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
                if (JS_IsException(item))
                    goto step_fail;
                if (*pdone) {
                    JS_FreeValue(ctx, item);
                    // flush the buffer, then stop
                    finished = true;
                    ret = JS_UNDEFINED;
                    if (it->buf_count < 1)
                        goto done;
                    if (windows) {
                        /* a full window was already yielded */
                        if (!it->allow_partial || it->buf_count >= it->count)
                            goto done;
                    }
                    ret = js_iterator_helper_array(ctx, it, windows);
                    if (JS_IsException(ret))
                        goto step_fail;
                    *pdone = false;
                    goto done;
                }
                if (windows && it->buf_count == it->count) {
                    /* slide the window */
                    WriteBarrier_clear(ctx->rt, &it->buf[0]);
                    it->buf_count--;
#ifndef LOKMA_CORE
                    memmove(it->buf, &it->buf[1],
                            it->buf_count * sizeof(*it->buf));
#else
                    js_state_move(it->buf, &it->buf[1], it->buf_count);
#endif
                    Heap_writeBarrierOwner(ctx->rt, owner);
                    js_count_quietly(ctx, js_steps_of_bytes(it->buf_count * sizeof(*it->buf)));
                }
#ifndef LOKMA_CORE
                if (js_resize_array(ctx, (void **)&it->buf, sizeof(*it->buf),
                                    &it->buf_size, it->buf_count + 1)) {
#else
                if (js_state_reserve(ctx, owner, &it->buf, &it->buf_size, it->buf_count + 1)) {
#endif
                    JS_FreeValue(ctx, item);
                    goto step_fail;
                }
                WriteBarrier_initialize(&it->buf[it->buf_count], JS_UNDEFINED);
                WriteBarrier_setOwned(ctx->rt, &it->buf[it->buf_count++], owner, item);
                if (it->buf_count == it->count) {
                    ret = js_iterator_helper_array(ctx, it, windows);
                    if (JS_IsException(ret))
                        goto step_fail;
                    goto done;
                }
            }
        }
        break;
    case JS_ITERATOR_HELPER_KIND_DROP:
        {
            JSValue item;
            if (magic == GEN_MAGIC_RETURN)
                goto close;
            while (it->count > 0) {
                if (js_poll_interrupts(ctx))
                    goto step_fail;
                it->count--;
                item = JS_IteratorNext1(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone,
                                        JS_ITERATOR_NEXT_DROP_VALUE);
                if (JS_IsException(item))
                    goto step_fail;
                if (*pdone) {
                    ret = JS_UNDEFINED;
                    goto done;
                }
                JS_FreeValue(ctx, item);
            }
            item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
            if (JS_IsException(item))
                goto step_fail;
            ret = item;
            goto done;
        }
        break;
    case JS_ITERATOR_HELPER_KIND_FILTER:
        {
            JSValue item, selected, index_val;
            JSValueConst args[2];
            if (magic == GEN_MAGIC_RETURN)
                goto close;
        filter_again:
            item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
            if (JS_IsException(item))
                goto step_fail;
            if (*pdone) {
                ret = item;
                goto done;
            }
            index_val = js_int64(it->count++);
            args[0] = item;
            args[1] = index_val;
            selected = JS_Call(ctx, WriteBarrier_get(&it->func), JS_UNDEFINED, countof(args), args);
            JS_FreeValue(ctx, index_val);
            if (JS_IsException(selected)) {
                JS_FreeValue(ctx, item);
                goto fail;
            }
            if (JS_ToBoolFree(ctx, selected)) {
                ret = item;
                goto done;
            }
            JS_FreeValue(ctx, item);
            goto filter_again;
        }
        break;
    case JS_ITERATOR_HELPER_KIND_FLAT_MAP:
        {
            JSValue item, method, index_val, iter;
            JSValueConst args[2];
            if (magic == GEN_MAGIC_RETURN)
                goto close;
        flat_map_again:
            if (JS_IsUndefined(WriteBarrier_get(&it->inner))) {
                item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
                if (JS_IsException(item))
                    goto step_fail;
                if (*pdone) {
                    ret = item;
                    goto done;
                }
                index_val = js_int64(it->count++);
                args[0] = item;
                args[1] = index_val;
                ret = JS_Call(ctx, WriteBarrier_get(&it->func), JS_UNDEFINED, countof(args), args);
                JS_FreeValue(ctx, item);
                JS_FreeValue(ctx, index_val);
                if (JS_IsException(ret))
                    goto fail;
                if (!JS_IsObject(ret)) {
                    JS_FreeValue(ctx, ret);
                    JS_ThrowTypeError(ctx, "GetIteratorFlattenable expects its first argument to be an object");
                    goto fail;
                }
                method = JS_GetProperty(ctx, ret, JS_ATOM_Symbol_iterator);
                if (JS_IsException(method)) {
                    JS_FreeValue(ctx, ret);
                    goto fail;
                }
                if (JS_IsNull(method) || JS_IsUndefined(method)) {
                    JS_FreeValue(ctx, method);
                    iter = ret;
                } else {
                    iter = JS_GetIterator2(ctx, ret, method);
                    JS_FreeValue(ctx, method);
                    JS_FreeValue(ctx, ret);
                    if (JS_IsException(iter))
                        goto fail;
                }

                WriteBarrier_setOwned(ctx->rt, &it->inner, owner, iter);
            }

            method = JS_GetProperty(ctx, WriteBarrier_get(&it->inner), JS_ATOM_next);
            if (JS_IsException(method)) {
            inner_fail:
                // the outer iterator is closed at |fail|
                WriteBarrier_set(ctx->rt, &it->inner, owner, JS_UNDEFINED);
                goto fail;
            }
            item = JS_IteratorNext(ctx, WriteBarrier_get(&it->inner), method, 0, NULL, pdone);
            JS_FreeValue(ctx, method);
            if (JS_IsException(item))
                goto inner_fail;
            if (*pdone) {
                *pdone = false; // The outer iterator must continue.
                WriteBarrier_set(ctx->rt, &it->inner, owner, JS_UNDEFINED);
                goto flat_map_again;
            }
            ret = item;
            goto done;
        }
        break;
    case JS_ITERATOR_HELPER_KIND_MAP:
        {
            JSValue item, index_val;
            JSValueConst args[2];
            if (magic == GEN_MAGIC_RETURN)
                goto close;
            item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
            if (JS_IsException(item))
                goto step_fail;
            if (*pdone) {
                ret = item;
                goto done;
            }
            index_val = js_int64(it->count++);
            args[0] = item;
            args[1] = index_val;
            ret = JS_Call(ctx, WriteBarrier_get(&it->func), JS_UNDEFINED, countof(args), args);
            JS_FreeValue(ctx, index_val);
            JS_FreeValue(ctx, item);
            if (JS_IsException(ret))
                goto fail;
            goto done;
        }
        break;
    case JS_ITERATOR_HELPER_KIND_TAKE:
        {
            JSValue item;
            if (magic == GEN_MAGIC_RETURN || it->count == 0)
                goto close;
            it->count--;
            item = JS_IteratorNext(ctx, WriteBarrier_get(&it->obj), WriteBarrier_get(&it->next), 0, NULL, pdone);
            if (JS_IsException(item))
                goto step_fail;
            ret = item;
            goto done;
        }
        break;
    default:
        abort();
    }

close:
    *pdone = true;
    ret = JS_UNDEFINED;
    if (!JS_IsUndefined(WriteBarrier_get(&it->inner))) {
        if (JS_IteratorClose(ctx, WriteBarrier_get(&it->inner), false))
            ret = JS_EXCEPTION;
        WriteBarrier_set(ctx->rt, &it->inner, owner, JS_UNDEFINED);
    }
    if (JS_IteratorClose(ctx, WriteBarrier_get(&it->obj), JS_IsException(ret)))
        ret = JS_EXCEPTION;

done:
    it->done = finished || (magic == GEN_MAGIC_NEXT ? *pdone : 1);
    it->executing = 0;
    if (it->done && it->buf) {
        js_iterator_helper_forget(ctx->rt, it);
#ifndef LOKMA_CORE
        js_free(ctx, it->buf);
        it->buf = NULL;
#else
        js_state_forget(ctx, &it->buf);
#endif
        it->buf_size = 0;
    }
    return ret;
step_fail:
    // IteratorStepValue doesn't close the iterator
    finished = true;
    ret = JS_EXCEPTION;
    goto done;
fail:
    // IfAbruptCloseIterator
    finished = true;
    JS_IteratorClose(ctx, WriteBarrier_get(&it->obj), true);
    ret = JS_EXCEPTION;
    goto done;
}

static const JSCFunctionListEntry js_iterator_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_concat], 0, js_iterator_concat ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_from], 1, js_iterator_from ),
};

static const JSCFunctionListEntry js_iterator_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_toArray], 0, js_iterator_proto_toArray ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_forEach], 1, js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_FOR_EACH ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_some], 1, js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_SOME ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_every], 1, js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_EVERY ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_find], 1, js_iterator_proto_func, JS_ITERATOR_HELPER_KIND_FIND),
    JS_CFUNC_DEF(&builtin[JS_ATOM_reduce], 1, js_iterator_proto_reduce ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_map], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_MAP ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_filter], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_FILTER ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_take], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_TAKE ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_drop], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_DROP ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_flatMap], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_FLAT_MAP ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_chunks], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_CHUNKS ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_windows], 1, js_create_iterator_helper, JS_ITERATOR_HELPER_KIND_WINDOWS ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_includes], 1, js_iterator_proto_includes ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_join], 1, js_iterator_proto_join ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_iterator], 0, js_iterator_proto_iterator ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_Symbol_toStringTag], js_iterator_proto_get_toStringTag, js_iterator_proto_set_toStringTag),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_dispose], 0, js_iterator_proto_dispose ),
};

static const JSCFunctionListEntry js_iterator_helper_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_iterator_helper_next, GEN_MAGIC_NEXT ),
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_return], 0, js_iterator_helper_next, GEN_MAGIC_RETURN ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Iterator Helper", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_array_unscopables_funcs[] = {
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_at], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_copyWithin], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_entries], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_fill], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_find], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_findIndex], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_findLast], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_findLastIndex], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_flat], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_flatMap], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_includes], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_keys], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_toReversed], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_toSorted], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_toSpliced], 1, JS_PROP_C_W_E),
    JS_PROP_BOOL_DEF(&builtin[JS_ATOM_values], 1, JS_PROP_C_W_E),
};

static const JSCFunctionListEntry js_array_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_at], 1, js_array_at ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_with], 2, js_array_with ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_concat], 1, js_array_concat ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_every], 1, js_array_every, special_every ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_some], 1, js_array_every, special_some ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_forEach], 1, js_array_every, special_forEach ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_map], 1, js_array_map ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_filter], 1, js_array_every, special_filter ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_reduce], 1, js_array_reduce, special_reduce ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_reduceRight], 1, js_array_reduce, special_reduceRight ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_fill], 1, js_array_fill ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_find], 1, js_array_find, ArrayFind ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_findIndex], 1, js_array_find, ArrayFindIndex ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_findLast], 1, js_array_find, ArrayFindLast ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_findLastIndex], 1, js_array_find, ArrayFindLastIndex ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_indexOf], 1, js_array_indexOf ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_lastIndexOf], 1, js_array_lastIndexOf ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_includes], 1, js_array_includes ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_join], 1, js_array_join, 0 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toString], 0, js_array_toString ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_toLocaleString], 0, js_array_join, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_pop], 0, js_array_pop, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_push], 1, js_array_push, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_shift], 0, js_array_pop, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_unshift], 1, js_array_push, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_reverse], 0, js_array_reverse ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toReversed], 0, js_array_toReversed ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_sort], 1, js_array_sort ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toSorted], 1, js_array_toSorted ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_slice], 2, js_array_slice, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_splice], 2, js_array_slice, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toSpliced], 2, js_array_toSpliced ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_copyWithin], 2, js_array_copyWithin ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_flatMap], 1, js_array_flatten, 1 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_flat], 0, js_array_flatten, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_values], 0, js_create_array_iterator, JS_ITERATOR_KIND_VALUE ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_Symbol_iterator], &builtin[JS_ATOM_values] ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_keys], 0, js_create_array_iterator, JS_ITERATOR_KIND_KEY ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_entries], 0, js_create_array_iterator, JS_ITERATOR_KIND_KEY_AND_VALUE ),
    JS_OBJECT_DEF(&builtin[JS_ATOM_Symbol_unscopables], js_array_unscopables_funcs, countof(js_array_unscopables_funcs), JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_array_iterator_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_array_iterator_next, 0 ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Array Iterator", JS_PROP_CONFIGURABLE ),
};

