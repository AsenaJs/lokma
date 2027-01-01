/* Atomics */
#ifdef CONFIG_ATOMICS

typedef enum AtomicsOpEnum {
    ATOMICS_OP_ADD,
    ATOMICS_OP_AND,
    ATOMICS_OP_OR,
    ATOMICS_OP_SUB,
    ATOMICS_OP_XOR,
    ATOMICS_OP_EXCHANGE,
    ATOMICS_OP_COMPARE_EXCHANGE,
    ATOMICS_OP_LOAD,
} AtomicsOpEnum;

static JSObject *js_atomics_get_buf(JSContext *ctx,
                                    JSValueConst obj, JSValueConst idx_val,
#ifndef LOKMA_CORE
                                    JSArrayBuffer **pabuf,
#else
                                    bool *is_shared,
#endif
                                    uint64_t *pindex, int is_waitable)
{
    JSObject *p;
#ifndef LOKMA_CORE
    JSTypedArray *ta;
    JSArrayBuffer *abuf;
#else
    JSViewSpan view;
#endif
    uint64_t idx;
    bool err;

    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        goto fail;
    p = JS_VALUE_GET_OBJ(obj);
    if (is_waitable)
        err = (js_class_of(p) != JS_CLASS_INT32_ARRAY &&
               js_class_of(p) != JS_CLASS_BIG_INT64_ARRAY);
    else
        err = !(js_class_of(p) >= JS_CLASS_INT8_ARRAY &&
                js_class_of(p) <= JS_CLASS_BIG_UINT64_ARRAY);
    if (err) {
    fail:
        JS_ThrowTypeError(ctx, "%s",
                          !JS_IsObject(obj) || !is_typed_array(js_class_of(JS_VALUE_GET_OBJ(obj))) ? "Argument needs to be a typed array." :
                          is_waitable ? "Typed array argument must be an Int32Array or BigInt64Array." :
                          "Typed array argument must be an Int8Array, Int16Array, Int32Array, Uint8Array, Uint16Array, Uint32Array, BigInt64Array, or BigUint64Array.");
        return NULL;
    }
#ifndef LOKMA_CORE
    ta = js_fields(p, typed_array);
    abuf = js_fields(ta->buffer, array_buffer);
    if (!abuf->shared) {
#else
    bool in_bounds = js_view_of(p, &view);
    if (!view.isShared) {
#endif
        if (is_waitable == 2) {
            JS_ThrowTypeError(ctx, "not a SharedArrayBuffer TypedArray");
            return NULL;
        }
#ifndef LOKMA_CORE
        if (abuf->detached) {
#else
        if (!in_bounds) {
#endif
            JS_ThrowTypeErrorArrayBufferOOB(ctx);
            return NULL;
        }
    }
    if (js_to_index(ctx, &idx, idx_val, "accessIndex")) {
        return NULL;
    }
#ifndef LOKMA_CORE
    /* if the array buffer is detached, p->u.array.count = 0 */
    if (idx >= js_elements_length(p)) {
#else
    if (idx >= view.length) {
#endif
        JS_ThrowRangeError(ctx, "out-of-bounds access");
        return NULL;
    }
#ifndef LOKMA_CORE
    if (pabuf)
        *pabuf = abuf;
#else
    if (is_shared)
        *is_shared = view.isShared;
#endif
    *pindex = idx;
    return p;
}

static JSValue js_atomics_op(JSContext *ctx,
                             JSValueConst this_obj,
                             int argc, JSValueConst *argv, int op)
{
    int size_log2;
    uint64_t v, a, rep_val, idx;
    void *ptr;
    JSObject *p;
    JSValue ret;

    p = js_atomics_get_buf(ctx, argv[0], argv[1], NULL, &idx, 0);
    if (!p)
        return JS_EXCEPTION;
    size_log2 = typed_array_size_log2(js_class_of(p));
    rep_val = 0;
    if (op == ATOMICS_OP_LOAD) {
        v = 0;
    } else {
        if (size_log2 == 3) {
            int64_t v64;
            if (JS_ToBigInt64(ctx, &v64, argv[2]))
                return JS_EXCEPTION;
            v = v64;
            if (op == ATOMICS_OP_COMPARE_EXCHANGE) {
                if (JS_ToBigInt64(ctx, &v64, argv[3]))
                    return JS_EXCEPTION;
                rep_val = v64;
            }
        } else {
			uint32_t v32;
			if (JS_ToUint32(ctx, &v32, argv[2]))
				return JS_EXCEPTION;
			v = v32;
			if (op == ATOMICS_OP_COMPARE_EXCHANGE) {
				if (JS_ToUint32(ctx, &v32, argv[3]))
					return JS_EXCEPTION;
				rep_val = v32;
			}
        }
   }

    /* check if an evil .valueOf has resized or detached the array */
    if (idx >= js_elements_length(p))
        return JS_ThrowRangeError(ctx, "out-of-bounds access");

    ptr = ((uint8_t *)js_view_memory(p)) + ((uintptr_t)idx << size_log2);

   switch(op | (size_log2 << 3)) {

#define OP(op_name, func_name)                          \
    case ATOMICS_OP_ ## op_name | (0 << 3):             \
       a = func_name((_Atomic uint8_t *)ptr, v);        \
       break;                                           \
    case ATOMICS_OP_ ## op_name | (1 << 3):             \
        a = func_name((_Atomic uint16_t *)ptr, v);      \
        break;                                          \
    case ATOMICS_OP_ ## op_name | (2 << 3):             \
        a = func_name((_Atomic uint32_t *)ptr, v);      \
        break;                                          \
    case ATOMICS_OP_ ## op_name | (3 << 3):             \
        a = func_name((_Atomic uint64_t *)ptr, v);      \
        break;
        OP(ADD, atomic_fetch_add)
        OP(AND, atomic_fetch_and)
        OP(OR, atomic_fetch_or)
        OP(SUB, atomic_fetch_sub)
        OP(XOR, atomic_fetch_xor)
        OP(EXCHANGE, atomic_exchange)
#undef OP

    case ATOMICS_OP_LOAD | (0 << 3):
        a = atomic_load((_Atomic uint8_t *)ptr);
        break;
    case ATOMICS_OP_LOAD | (1 << 3):
        a = atomic_load((_Atomic uint16_t *)ptr);
        break;
    case ATOMICS_OP_LOAD | (2 << 3):
        a = atomic_load((_Atomic uint32_t *)ptr);
        break;
    case ATOMICS_OP_LOAD | (3 << 3):
        a = atomic_load((_Atomic uint64_t *)ptr);
        break;
    case ATOMICS_OP_COMPARE_EXCHANGE | (0 << 3):
        {
            uint8_t v1 = v;
            atomic_compare_exchange_strong((_Atomic uint8_t *)ptr, &v1, rep_val);
            a = v1;
        }
        break;
    case ATOMICS_OP_COMPARE_EXCHANGE | (1 << 3):
        {
            uint16_t v1 = v;
            atomic_compare_exchange_strong((_Atomic uint16_t *)ptr, &v1, rep_val);
            a = v1;
        }
        break;
    case ATOMICS_OP_COMPARE_EXCHANGE | (2 << 3):
        {
            uint32_t v1 = v;
            atomic_compare_exchange_strong((_Atomic uint32_t *)ptr, &v1, rep_val);
            a = v1;
        }
        break;
    case ATOMICS_OP_COMPARE_EXCHANGE | (3 << 3):
        {
            uint64_t v1 = v;
            atomic_compare_exchange_strong((_Atomic uint64_t *)ptr, &v1, rep_val);
            a = v1;
        }
        break;
    default:
        abort();
    }

    switch(js_class_of(p)) {
    case JS_CLASS_INT8_ARRAY:
        a = (int8_t)a;
        goto done;
    case JS_CLASS_UINT8_ARRAY:
        a = (uint8_t)a;
        goto done;
    case JS_CLASS_INT16_ARRAY:
        a = (int16_t)a;
        goto done;
    case JS_CLASS_UINT16_ARRAY:
        a = (uint16_t)a;
        goto done;
    case JS_CLASS_INT32_ARRAY:
    done:
        ret = js_int32(a);
        break;
    case JS_CLASS_UINT32_ARRAY:
        ret = js_uint32(a);
        break;
    case JS_CLASS_BIG_INT64_ARRAY:
        ret = JS_NewBigInt64(ctx, a);
        break;
    case JS_CLASS_BIG_UINT64_ARRAY:
        ret = JS_NewBigUint64(ctx, a);
        break;
    default:
        abort();
    }
    return ret;
}

static JSValue js_atomics_store(JSContext *ctx,
                                JSValueConst this_obj,
                                int argc, JSValueConst *argv)
{
    int size_log2;
    uint64_t idx;
    void *ptr;
    JSObject *p;
    JSValue ret;

    p = js_atomics_get_buf(ctx, argv[0], argv[1], NULL, &idx, 0);
    if (!p)
        return JS_EXCEPTION;
    size_log2 = typed_array_size_log2(js_class_of(p));
    if (size_log2 == 3) {
        int64_t v64;
        ret = JS_ToBigIntFree(ctx, js_dup(argv[2]));
        if (JS_IsException(ret))
            return ret;
        if (JS_ToBigInt64(ctx, &v64, ret)) {
            JS_FreeValue(ctx, ret);
            return JS_EXCEPTION;
        }
        /* check if an evil .valueOf has resized or detached the array */
        if (idx >= js_elements_length(p)) {
            JS_FreeValue(ctx, ret);
            return JS_ThrowRangeError(ctx, "out-of-bounds access");
        }
        ptr = ((uint8_t *)js_view_memory(p)) + ((uintptr_t)idx << size_log2);
        atomic_store((_Atomic uint64_t *)ptr, v64);
    } else {
        uint32_t v;
        /* XXX: spec, would be simpler to return the written value */
        ret = JS_ToIntegerFree(ctx, js_dup(argv[2]));
        if (JS_IsException(ret))
            return ret;
        if (JS_ToUint32(ctx, &v, ret)) {
            JS_FreeValue(ctx, ret);
            return JS_EXCEPTION;
        }
        /* check if an evil .valueOf has resized or detached the array */
        if (idx >= js_elements_length(p)) {
            JS_FreeValue(ctx, ret);
            return JS_ThrowRangeError(ctx, "out-of-bounds access");
        }
        ptr = ((uint8_t *)js_view_memory(p)) + ((uintptr_t)idx << size_log2);
        switch(size_log2) {
        case 0:
            atomic_store((_Atomic uint8_t *)ptr, v);
            break;
        case 1:
            atomic_store((_Atomic uint16_t *)ptr, v);
            break;
        case 2:
            atomic_store((_Atomic uint32_t *)ptr, v);
            break;
        default:
            abort();
        }
    }
    return ret;
}

static JSValue js_atomics_isLockFree(JSContext *ctx,
                                     JSValueConst this_obj,
                                     int argc, JSValueConst *argv)
{
    int v, ret;
    if (JS_ToInt32Sat(ctx, &v, argv[0]))
        return JS_EXCEPTION;
    ret = (v == 1 || v == 2 || v == 4 || v == 8);
    return js_bool(ret);
}

typedef struct JSAtomicsWaiter {
    struct list_head link;
    bool linked;
    js_cond_t cond;
    int32_t *ptr;
    void (*wake)(struct JSAtomicsWaiter *waiter);
} JSAtomicsWaiter;

static js_once_t js_atomics_once = JS_ONCE_INIT;
static js_mutex_t js_atomics_mutex;
static struct list_head js_atomics_waiter_list =
    LIST_HEAD_INIT(js_atomics_waiter_list);

// no-op: Atomics.pause() is not allowed to block or yield to another
// thread, only to hint the CPU that it should back off for a bit;
// the amount of work we do here is a good enough substitute
static JSValue js_atomics_pause(JSContext *ctx, JSValueConst this_obj,
                                int argc, JSValueConst *argv)
{
    double d;

    if (argc > 0) {
        switch (JS_VALUE_GET_NORM_TAG(argv[0])) {
        case JS_TAG_FLOAT64: // accepted if and only if fraction == 0.0
            d = JS_VALUE_GET_FLOAT64(argv[0]);
            if (isfinite(d))
                if (0 == modf(d, &d))
                    break;
            // fallthru
        default:
            return JS_ThrowTypeError(ctx, "Atomics.pause argument needs to be either undefined or integer number");
        case JS_TAG_UNDEFINED:
        case JS_TAG_INT:
            break;
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_atomics_wait(JSContext *ctx,
                               JSValueConst this_obj,
                               int argc, JSValueConst *argv)
{
    int64_t v;
    int32_t v32;
    void *ptr;
    int64_t timeout;
    uint64_t idx, now, deadline, wake_at;
    JSObject *p;
    JSAtomicsWaiter waiter_s, *waiter;
    int ret, size_log2, res;
    bool interrupted;
    double d;

    p = js_atomics_get_buf(ctx, argv[0], argv[1], NULL, &idx, 2);
    if (!p)
        return JS_EXCEPTION;
    size_log2 = typed_array_size_log2(js_class_of(p));
    if (size_log2 == 3) {
        if (JS_ToBigInt64(ctx, &v, argv[2]))
            return JS_EXCEPTION;
    } else {
        if (JS_ToInt32(ctx, &v32, argv[2]))
            return JS_EXCEPTION;
        v = v32;
    }
    if (JS_ToFloat64(ctx, &d, argv[3]))
        return JS_EXCEPTION;
    if (isnan(d) || d >= 0x1p63)
        timeout = INT64_MAX;
    else if (d < 0)
        timeout = 0;
    else
        timeout = (int64_t)d;
    if (!ctx->rt->can_block)
        return JS_ThrowTypeError(ctx, "cannot block in this thread");

    /* check if an evil .valueOf has resized or detached the array */
    if (idx >= js_elements_length(p))
        return JS_ThrowRangeError(ctx, "out-of-bounds access");

    ptr = ((uint8_t *)js_view_memory(p)) + ((uintptr_t)idx << size_log2);

    /* XXX: inefficient if large number of waiters, should hash on
       'ptr' value */
    js_mutex_lock(&js_atomics_mutex);
    if (size_log2 == 3) {
        res = *(int64_t *)ptr != v;
    } else {
        res = *(int32_t *)ptr != v;
    }
    if (res) {
        js_mutex_unlock(&js_atomics_mutex);
        return JS_AtomToString(ctx, JS_ATOM_not_equal);
    }

    waiter = &waiter_s;
    waiter->ptr = ptr;
    waiter->wake = NULL;
    js_cond_init(&waiter->cond);
    waiter->linked = true;
    list_add_tail(&waiter->link, &js_atomics_waiter_list);
    ctx->rt->atomics_waiter = waiter;

    deadline = UINT64_MAX;
    if (timeout < INT64_MAX / 2000000)
        deadline = js__hrtime_ns() + timeout * 1000000;
    ret = 0;
    interrupted = false;
    wake_at = ctx->rt->atomics_wake_at ? ctx->rt->atomics_wake_at : UINT64_MAX;
    for (;;) {
        if (ctx->rt->atomics_interrupted) {
            ctx->rt->atomics_interrupted = false;
            js_mutex_unlock(&js_atomics_mutex);
            interrupted = __js_poll_interrupts(ctx);
            js_mutex_lock(&js_atomics_mutex);
            if (interrupted)
                break;
            continue;
        }
        if (!waiter->linked)
            break;
        if (deadline == UINT64_MAX && wake_at == UINT64_MAX) {
            bool parked = ctx->rt->atomics_park && ctx->rt->atomics_park();
            js_cond_wait(&waiter->cond, &js_atomics_mutex);
            if (parked)
                ctx->rt->atomics_unpark();
            continue;
        }
        now = js__hrtime_ns();
        if (now >= deadline) {
            ret = -1;
            break;
        }
        if (now >= wake_at) {
            wake_at = UINT64_MAX;
            ctx->rt->atomics_interrupted = true;
            continue;
        }
        bool parked = ctx->rt->atomics_park && ctx->rt->atomics_park();
        uint64_t until = deadline < wake_at ? deadline : wake_at;
        now = js__hrtime_ns();
        if (now < until)
            js_cond_timedwait(&waiter->cond, &js_atomics_mutex, until - now);
        if (parked)
            ctx->rt->atomics_unpark();
    }
    ctx->rt->atomics_waiter = NULL;
    if (waiter->linked)
        list_del(&waiter->link);
    js_mutex_unlock(&js_atomics_mutex);
    js_cond_destroy(&waiter->cond);
    if (interrupted) {
        return JS_EXCEPTION;
    } else if (ret == -1) {
        return JS_AtomToString(ctx, JS_ATOM_timed_out);
    } else {
        return JS_AtomToString(ctx, JS_ATOM_ok);
    }
}

static JSValue js_atomics_waitAsync(JSContext *ctx,
                                    JSValueConst this_obj,
                                    int argc, JSValueConst *argv)
{
    if (!ctx->rt->atomics_wait_async)
        return JS_ThrowTypeError(ctx, "Atomics.waitAsync is not supported");
    return ctx->rt->atomics_wait_async(ctx, this_obj, argc, argv);
}

static JSValue js_atomics_notify(JSContext *ctx,
                                 JSValueConst this_obj,
                                 int argc, JSValueConst *argv)
{
    struct list_head *el, *el1, waiter_list;
    int size_log2;
    int count;
    int32_t n;
    void *ptr;
    uint64_t idx;
    JSObject *p;
#ifndef LOKMA_CORE
    JSArrayBuffer *abuf;
    JSAtomicsWaiter *waiter;

    p = js_atomics_get_buf(ctx, argv[0], argv[1], &abuf, &idx, 1);
#else
    bool is_shared;
    JSAtomicsWaiter *waiter;

    p = js_atomics_get_buf(ctx, argv[0], argv[1], &is_shared, &idx, 1);
#endif
    if (!p)
        return JS_EXCEPTION;
    size_log2 = typed_array_size_log2(js_class_of(p));

    if (JS_IsUndefined(argv[2])) {
        count = INT32_MAX;
    } else {
        if (JS_ToInt32Clamp(ctx, &count, argv[2], 0, INT32_MAX, 0))
            return JS_EXCEPTION;
    }

#ifndef LOKMA_CORE
    /* check if an evil .valueOf has resized or detached the array */
    if (idx >= js_elements_length(p))
        return JS_ThrowRangeError(ctx, "out-of-bounds access");

    n = 0;
    if (abuf->shared && count > 0) {
#else
    n = 0;
    if (is_shared && count > 0) {
#endif
        ptr = ((uint8_t *)js_view_memory(p)) + ((uintptr_t)idx << size_log2);

        js_mutex_lock(&js_atomics_mutex);
        init_list_head(&waiter_list);
        list_for_each_safe(el, el1, &js_atomics_waiter_list) {
            waiter = list_entry(el, JSAtomicsWaiter, link);
            if (waiter->ptr == ptr) {
                list_del(&waiter->link);
                waiter->linked = false;
                list_add_tail(&waiter->link, &waiter_list);
                n++;
                if (n >= count)
                    break;
            }
        }
        list_for_each_safe(el, el1, &waiter_list) {
            waiter = list_entry(el, JSAtomicsWaiter, link);
            if (waiter->wake)
                waiter->wake(waiter);
            else
                js_cond_signal(&waiter->cond);
        }
        js_mutex_unlock(&js_atomics_mutex);
    }
    return js_int32(n);
}

static const JSCFunctionListEntry js_atomics_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_add], 3, js_atomics_op, ATOMICS_OP_ADD ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_and], 3, js_atomics_op, ATOMICS_OP_AND ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_or], 3, js_atomics_op, ATOMICS_OP_OR ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_sub], 3, js_atomics_op, ATOMICS_OP_SUB ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_xor], 3, js_atomics_op, ATOMICS_OP_XOR ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_exchange], 3, js_atomics_op, ATOMICS_OP_EXCHANGE ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_compareExchange], 4, js_atomics_op, ATOMICS_OP_COMPARE_EXCHANGE ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_load], 2, js_atomics_op, ATOMICS_OP_LOAD ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_store], 3, js_atomics_store ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isLockFree], 1, js_atomics_isLockFree ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_pause], 0, js_atomics_pause ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_wait], 4, js_atomics_wait ),
    JS_CFUNC_DEF("waitAsync", 4, js_atomics_waitAsync ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_notify], 3, js_atomics_notify ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Atomics", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_atomics_obj[] = {
    JS_OBJECT_DEF(&builtin[JS_ATOM_Atomics], js_atomics_funcs, countof(js_atomics_funcs), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE ),
};

static void js__atomics_init(void) {
    js_mutex_init(&js_atomics_mutex);
}

/* TODO(saghul) make this public and not dependent on typed arrays? */
static int JS_AddIntrinsicAtomics(JSContext *ctx)
{
    js_once(&js_atomics_once, js__atomics_init);

    /* add Atomics as autoinit object */
    return JS_SetPropertyFunctionList(ctx, ctx->global_obj, js_atomics_obj, countof(js_atomics_obj));
}

#endif /* CONFIG_ATOMICS */

