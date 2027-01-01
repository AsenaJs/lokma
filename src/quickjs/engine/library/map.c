/* Set/Map/WeakSet/WeakMap */

#define MAGIC_SET (1 << 0)
#define MAGIC_WEAK (1 << 1)

#ifdef LOKMA_CORE
#include <doors/maps.h>
#endif

static JSValue js_map_constructor(JSContext *ctx, JSValueConst new_target,
                                  int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s;
#endif
    JSValue obj, adder = JS_UNDEFINED, iter = JS_UNDEFINED, next_method = JS_UNDEFINED;
    JSValueConst arr;
    bool is_set, is_weak;

    is_set = magic & MAGIC_SET;
    is_weak = ((magic & MAGIC_WEAK) != 0);
#ifndef LOKMA_CORE
    obj = js_create_from_ctor(ctx, new_target, JS_CLASS_MAP + magic);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    s = js_mallocz(ctx, sizeof(*s));
    if (!s)
        goto fail;
    init_list_head(&s->records);
    s->is_weak = is_weak;
    JS_SetOpaqueInternal(obj, s);
    s->hash_size = 1;
    s->hash_table = js_malloc(ctx, sizeof(s->hash_table[0]) * s->hash_size);
    if (!s->hash_table)
        goto fail;
    s->hash_table[0] = NULL;
    s->record_count_threshold = 2;
#else
    obj = js_map_new(ctx, new_target, JS_CLASS_MAP + magic);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
#endif

    arr = JS_UNDEFINED;
    if (argc > 0)
        arr = argv[0];
    if (!JS_IsUndefined(arr) && !JS_IsNull(arr)) {
        JSValue item, ret;
        int done;

        adder = JS_GetProperty(ctx, obj, is_set ? JS_ATOM_add : JS_ATOM_set);
        if (JS_IsException(adder))
            goto fail;
        if (!JS_IsFunction(ctx, adder)) {
            JS_ThrowTypeError(ctx, "'%s' property of a %s%s should be callable.", is_set ? "add" : "set",
                              is_weak ? "Weak" : "", is_set ? "Set" : "Map");
            goto fail;
        }

        iter = JS_GetIterator(ctx, arr, false);
        if (JS_IsException(iter))
            goto fail;
        next_method = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next_method))
            goto step_fail;

        for(;;) {
            item = JS_IteratorNext(ctx, iter, next_method, 0, NULL, &done);
            if (JS_IsException(item))
                goto step_fail;
            if (done)
                break;
            if (is_set) {
                ret = JS_Call(ctx, adder, obj, 1, vc(&item));
                if (JS_IsException(ret)) {
                    JS_FreeValue(ctx, item);
                    goto fail;
                }
            } else {
                JSValue key, value;
                JSValueConst args[2];
                key = JS_UNDEFINED;
                value = JS_UNDEFINED;
                if (!JS_IsObject(item)) {
                    JS_ThrowTypeError(ctx, "%s", is_weak ? "WeakMap requires that an entry be an Object." : "Type error");
                    goto fail1;
                }
                key = JS_GetPropertyUint32(ctx, item, 0);
                if (JS_IsException(key))
                    goto fail1;
                value = JS_GetPropertyUint32(ctx, item, 1);
                if (JS_IsException(value))
                    goto fail1;
                args[0] = key;
                args[1] = value;
                ret = JS_Call(ctx, adder, obj, 2, args);
                if (JS_IsException(ret)) {
                fail1:
                    JS_FreeValue(ctx, item);
                    JS_FreeValue(ctx, key);
                    JS_FreeValue(ctx, value);
                    goto fail;
                }
                JS_FreeValue(ctx, key);
                JS_FreeValue(ctx, value);
            }
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, item);
        }
        JS_FreeValue(ctx, next_method);
        JS_FreeValue(ctx, iter);
        JS_FreeValue(ctx, adder);
    }
    return obj;
 fail:
    if (JS_IsObject(iter)) {
        /* close the iterator object, preserving pending exception */
        JS_IteratorClose(ctx, iter, true);
    }
 step_fail:
    JS_FreeValue(ctx, next_method);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, adder);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

#ifndef LOKMA_CORE
/* XXX: could normalize strings to speed up comparison */
static JSValue map_normalize_key(JSContext *ctx, JSValue key)
{
    uint32_t tag = JS_VALUE_GET_TAG(key);
    // convert -0.0 to +0.0
    // not a leak; |key| and return value are not heap-allocated
    if (JS_TAG_IS_FLOAT64(tag) && JS_VALUE_GET_FLOAT64(key) == 0.0)
        return js_int32(0);
    return key;
}

static JSValueConst map_normalize_key_const(JSContext *ctx, JSValueConst key)
{
    return safe_const(map_normalize_key(ctx, unsafe_unconst(key)));
}

// Scripts choose the keys, so the hash must not let them choose the bucket:
// every kind of key goes through the keyed hash.
static uint32_t map_hash_key(JSContext *ctx, JSValueConst key)
{
    uint32_t tag = JS_VALUE_GET_NORM_TAG(key);
    JSRuntime *rt = ctx->rt;
    JSFloat64Union u;
    JSBigInt *r;

    switch(tag) {
    case JS_TAG_STRING:
        // A string has the hash that it has in the atom table. Literals
        // and property names are atoms and carry their hash, other
        // strings remember it; they are not hashed again.
        return js_string_hash(rt, JS_VALUE_GET_STRING(key));
    case JS_TAG_STRING_ROPE:
        // a rope is the same key as the string that it stands for
        return hash_string_rope(rt, key, JS_ATOM_TYPE_STRING) &
            JS_ATOM_HASH_MASK;
    case JS_TAG_BIG_INT:
        r = JS_VALUE_GET_PTR(key);
        return hash_string8(rt, (void *)r->tab,
                            r->len * sizeof(*r->tab), tag);
    case JS_TAG_OBJECT:
    case JS_TAG_SYMBOL:
        u.u64 = (uintptr_t)JS_VALUE_GET_PTR(key);
        break;
    case JS_TAG_BOOL:
        u.u64 = JS_VALUE_GET_INT_LIKE(key);
        break;
    case JS_TAG_SHORT_BIG_INT:
        u.u64 = (uint32_t)JS_VALUE_GET_SHORT_BIG_INT(key);
        break;
    case JS_TAG_INT:
        // same hash as the float64 that is equal to it
        u.d = JS_VALUE_GET_INT(key);
        tag = JS_TAG_FLOAT64;
        break;
    case JS_TAG_FLOAT64:
        u.d = JS_VALUE_GET_FLOAT64(key);
        /* normalize the NaN */
        if (isnan(u.d))
            u.d = NAN;
        break;
    default:
        u.u64 = 0;
        break;
    }
    return wyhash_u64(rt->hash_key, tag, u.u64);
}

// |h| is the hash of |key|. A record keeps the hash of its key, so that it
// is computed once when a lookup is followed by an insertion, and not at
// all when the table grows.
static JSMapRecord *map_find_record_hash(JSContext *ctx, JSMapState *s,
                                         JSValueConst key, uint32_t h)
{
    JSMapRecord *mr;
    bool by_content;
    uint32_t tag;

    // Comparing strings or big integers means reading them: skip the
    // records with another hash. Not for keys that are compared by value
    // or by address: the check made lookups in big tables slower.
    tag = JS_VALUE_GET_TAG(key);
    by_content = (tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE ||
                  tag == JS_TAG_BIG_INT);
    mr = s->hash_table[h & (s->hash_size - 1)];
    for(; mr != NULL; mr = mr->hash_next) {
        if (by_content && mr->hash != h)
            continue;
        if (js_same_value_zero(ctx, WriteBarrier_get(&mr->key), key))
            return mr;
    }
    return NULL;
}

static JSMapRecord *map_find_record(JSContext *ctx, JSMapState *s,
                                    JSValueConst key)
{
    return map_find_record_hash(ctx, s, key, map_hash_key(ctx, key));
}

// The table has at least as many buckets as there are records, so that a
// bucket holds one record on average and often none.
/// Without memory the table stays as small as it is, and its lists get longer.
static void map_hash_resize(JSContext *ctx, JSMapState *s)
{
    uint32_t new_hash_size, h;
    JSMapRecord **new_hash_table, *mr;
    struct list_head *el;

    if (s->hash_size == 1)
        new_hash_size = 4;
    else
        new_hash_size = s->hash_size * 2;
    new_hash_table = js_realloc_rt(ctx->rt, s->hash_table,
                                   sizeof(new_hash_table[0]) * new_hash_size);
    if (!new_hash_table)
        return;

    memset(new_hash_table, 0, sizeof(new_hash_table[0]) * new_hash_size);

    list_for_each(el, &s->records) {
        mr = list_entry(el, JSMapRecord, link);
        if (!mr->empty) {
            h = mr->hash & (new_hash_size - 1);
            mr->hash_next = new_hash_table[h];
            new_hash_table[h] = mr;
        }
    }
    s->hash_table = new_hash_table;
    s->hash_size = new_hash_size;
    s->record_count_threshold = new_hash_size;
}

// take |mr| out of its bucket
static void map_unlink_record(JSMapState *s, JSMapRecord *mr)
{
    JSMapRecord **pmr;

    pmr = &s->hash_table[mr->hash & (s->hash_size - 1)];
    while (*pmr != mr)
        pmr = &(*pmr)->hash_next;
    *pmr = mr->hash_next;
}

/// `h` is the hash of `key`, and `s` what `owner` has, which is a map or a set. The value is undefined until the caller stores one.
static JSMapRecord *map_add_record(JSContext *ctx, JSObject *owner, JSMapState *s,
                                   JSValueConst key, uint32_t h)
{
    JSMapRecord *mr;

    js_note_change(ctx->rt);
    mr = js_malloc(ctx, s->is_weak ? sizeof(JSWeakMapRecord) : sizeof(*mr));
    if (!mr)
        return NULL;
    mr->ref_count = 1;
    mr->map = s;
    mr->empty = false;
    mr->hash = h;
    if (s->is_weak) {
        js_weak_key_set(mr, key);
        if (!js_enter_key(ctx->rt, mr)) {
            js_free(ctx, mr);
            JS_ThrowOutOfMemory(ctx);
            return NULL;
        }
    } else {
        WriteBarrier_initialize(&mr->key, key);
    }
    WriteBarrier_initialize(&mr->value, JS_UNDEFINED);
    h &= s->hash_size - 1;
    mr->hash_next = s->hash_table[h];
    s->hash_table[h] = mr;
    if (s->is_weak && unlikely(js_is_lasting_key(key)))
        list_add(&mr->link, &s->records);
    else
        list_add_tail(&mr->link, &s->records);
    Heap_writeBarrierOwner(ctx->rt, owner);
    s->record_count++;
    if (s->record_count >= s->record_count_threshold) {
        map_hash_resize(ctx, s);
    }
    return mr;
}

static void map_delete_record(JSRuntime *rt, JSMapState *s, JSMapRecord *mr)
{
    if (mr->empty)
        return;
    js_note_change(rt);
    map_unlink_record(s, mr);
    if (s->is_weak) {
        js_leave_key(rt, mr);
    } else {
        WriteBarrier_destroy(rt, &mr->key);
    }
    WriteBarrier_destroy(rt, &mr->value);
    if (--mr->ref_count == 0) {
        list_del(&mr->link);
        js_free_rt(rt, mr);
    } else {
        /* keep a zombie record for iterators */
        mr->empty = true;
        WriteBarrier_initialize(&mr->key, JS_UNDEFINED);
        WriteBarrier_initialize(&mr->value, JS_UNDEFINED);
    }
    s->record_count--;
}

static void map_decref_record(JSRuntime *rt, JSMapRecord *mr)
{
    if (--mr->ref_count == 0) {
        /* the record can be safely removed */
        assert(mr->empty);
        list_del(&mr->link);
        js_free_rt(rt, mr);
    }
}

#endif
static JSValue js_map_set(JSContext *ctx, JSValueConst this_val,
                          int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapRecord *mr;
    JSValueConst key;
    uint32_t h;
    int is_set;

    if (!s)
        return JS_EXCEPTION;
    js_note_change(ctx->rt);
    is_set = (magic & MAGIC_SET);
    key = map_normalize_key_const(ctx, argv[0]);
    if (s->is_weak && !is_valid_weakref_target(key))
        return JS_ThrowTypeError(ctx, "%s must be objects or non-registered symbols", is_set ? "WeakSet values" : "WeakMap keys");
    h = map_hash_key(ctx, key);
    mr = map_find_record_hash(ctx, s, key, h);
    if (!mr) {
        mr = map_add_record(ctx, JS_VALUE_GET_OBJ(this_val), s, key, h);
        if (!mr)
            return JS_EXCEPTION;
    }
    if (!is_set)
        WriteBarrier_set(ctx->rt, &mr->value, JS_VALUE_GET_OBJ(this_val), argv[1]);
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapKey key;
    int is_set;

    if (!p)
        return JS_EXCEPTION;
    is_set = (magic & MAGIC_SET);
    if (!js_map_key(ctx, p, argv[0], &key))
        return JS_EXCEPTION;
    if ((magic & MAGIC_WEAK) && key.value == ValueEmpty)
        return JS_ThrowTypeError(ctx, "%s must be objects or non-registered symbols", is_set ? "WeakSet values" : "WeakMap keys");
    if (!js_map_put(ctx, p, &key, is_set ? JS_UNDEFINED : argv[1]))
        return JS_EXCEPTION;
#endif
    return js_dup(this_val);
}

static JSValue js_map_get(JSContext *ctx, JSValueConst this_val,
                          int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapRecord *mr;
    JSValueConst key;

    if (!s)
        return JS_EXCEPTION;
    key = map_normalize_key_const(ctx, argv[0]);
    mr = map_find_record(ctx, s, key);
    if (!mr)
        return JS_UNDEFINED;
    else
        return js_dup(WriteBarrier_get(&mr->value));
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapKey key;
    JSValueConst value;

    if (!p || !js_map_key(ctx, p, argv[0], &key))
        return JS_EXCEPTION;
    if (magic & MAGIC_WEAK)
        return js_dup(js_weak_map_get(p, &key));
    if (!js_map_find(ctx, p, &key, &value))
        return JS_UNDEFINED;
    return js_dup(value);
#endif
}

static JSValue js_map_getOrInsert(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv, int magic)
{
    bool computed = magic & 1;
    JSClassID class_id = magic >> 1;
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, class_id);
    JSMapRecord *mr;
    JSValueConst key;
    JSValue value;
    uint32_t h;

    if (!s)
        return JS_EXCEPTION;
    if (computed && js_check_callback(ctx, argv[1], s->is_weak ? "WeakMap.prototype" : "Map.prototype",
                                      "requires the callback argument to be callable."))
        return JS_EXCEPTION;
    key = map_normalize_key_const(ctx, argv[0]);
    if (s->is_weak && !is_valid_weakref_target(key))
        return JS_ThrowTypeError(ctx, "WeakMap keys must be objects or non-registered symbols");
    h = map_hash_key(ctx, key);
    mr = map_find_record_hash(ctx, s, key, h);
    if (!mr) {
        if (computed) {
            value = JS_Call(ctx, argv[1], JS_UNDEFINED, 1, &key);
            if (JS_IsException(value))
                return JS_EXCEPTION;
            mr = map_find_record_hash(ctx, s, key, h);
            if (mr)
                map_delete_record(ctx->rt, s, mr);
        } else {
            value = js_dup(argv[1]);
        }
        mr = map_add_record(ctx, JS_VALUE_GET_OBJ(this_val), s, key, h);
        if (!mr) {
            JS_FreeValue(ctx, value);
            return JS_EXCEPTION;
        }
        WriteBarrier_setOwned(ctx->rt, &mr->value, JS_VALUE_GET_OBJ(this_val), value);
    }
    return js_dup(WriteBarrier_get(&mr->value));
#else
    bool is_weak = class_id == JS_CLASS_WEAKMAP;
    JSObject *p = js_map_this(ctx, this_val, class_id);
    JSMapKey key;
    JSValueConst found;
    JSValue value;
    bool put;

    if (!p)
        return JS_EXCEPTION;
    if (computed && js_check_callback(ctx, argv[1], is_weak ? "WeakMap.prototype" : "Map.prototype",
                                      "requires the callback argument to be callable."))
        return JS_EXCEPTION;
    if (!js_map_key(ctx, p, argv[0], &key))
        return JS_EXCEPTION;
    if (is_weak && key.value == ValueEmpty)
        return JS_ThrowTypeError(ctx, "WeakMap keys must be objects or non-registered symbols");
    if (js_map_find(ctx, p, &key, &found))
        return js_dup(found);
    if (!computed)
        return js_map_put(ctx, p, &key, argv[1]) ? js_dup(argv[1]) : JS_EXCEPTION;
    value = JS_Call(ctx, argv[1], JS_UNDEFINED, 1, &key.value);
    if (JS_IsException(value))
        return JS_EXCEPTION;
    put = js_map_remove(ctx, p, &key) >= 0 && js_map_put(ctx, p, &key, value);
    if (!put) {
        JS_FreeValue(ctx, value);
        return JS_EXCEPTION;
    }
    return value;
#endif
}

static JSValue js_map_has(JSContext *ctx, JSValueConst this_val,
                          int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapRecord *mr;
    JSValueConst key;

    if (!s)
        return JS_EXCEPTION;
    key = map_normalize_key_const(ctx, argv[0]);
    mr = map_find_record(ctx, s, key);
    return js_bool(mr != NULL);
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapKey key;

    if (!p || !js_map_key(ctx, p, argv[0], &key))
        return JS_EXCEPTION;
    return js_bool(js_map_find(ctx, p, &key, NULL));
#endif
}

static JSValue js_map_delete(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapRecord *mr;
    JSValueConst key;

    if (!s)
        return JS_EXCEPTION;
    key = map_normalize_key_const(ctx, argv[0]);
    mr = map_find_record(ctx, s, key);
    if (!mr)
        return JS_FALSE;
    map_delete_record(ctx->rt, s, mr);
    return JS_TRUE;
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    JSMapKey key;
    int removed;

    if (!p || !js_map_key(ctx, p, argv[0], &key))
        return JS_EXCEPTION;
    removed = js_map_remove(ctx, p, &key);
    return removed < 0 ? JS_EXCEPTION : js_bool(removed);
#endif
}

static JSValue js_map_clear(JSContext *ctx, JSValueConst this_val,
                            int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    struct list_head *el;
    JSMapRecord *mr;

    if (!s)
        return JS_EXCEPTION;
    el = s->records.next;
    while (el != &s->records) {
        mr = list_entry(el, JSMapRecord, link);
        // Freeing the key or the value can free other records: a map
        // iterator may be the last holder of an already deleted record.
        // Keep 'mr' alive and read its successor only afterwards.
        mr->ref_count++;
        map_delete_record(ctx->rt, s, mr);
        el = el->next;
        map_decref_record(ctx->rt, mr);
    }
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);

    if (!p || !js_map_make_empty(ctx, p))
        return JS_EXCEPTION;
#endif
    return JS_UNDEFINED;
}

static JSValue js_map_get_size(JSContext *ctx, JSValueConst this_val, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    if (!s)
        return JS_EXCEPTION;
    return js_uint32(s->record_count);
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    if (!p)
        return JS_EXCEPTION;
    return js_uint32(js_map_size(p));
#endif
}

static JSValue js_map_forEach(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv, int magic)
{
#ifndef LOKMA_CORE
    JSMapState *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    JSValueConst func, this_arg;
    JSValue ret, args[3];
    struct list_head *el;
    JSMapRecord *mr;

    if (!s)
#else
    JSObject *p = js_map_this(ctx, this_val, JS_CLASS_MAP + magic);
    JSValueConst func, this_arg, key, value;
    JSValue ret, args[3];
    JSMapWalk walk;

    if (!p)
#endif
        return JS_EXCEPTION;
    func = argv[0];
    if (argc > 1)
        this_arg = argv[1];
    else
        this_arg = JS_UNDEFINED;
    if (js_check_callback(ctx, func, (magic & MAGIC_SET) ? "Set.prototype" : "Map.prototype", "callback must be a function"))
        return JS_EXCEPTION;
#ifndef LOKMA_CORE
    /* Note: the list can be modified while traversing it, but the
       current element is locked */
    el = s->records.next;
    while (el != &s->records) {
        mr = list_entry(el, JSMapRecord, link);
        if (!mr->empty) {
            mr->ref_count++;
            /* must duplicate in case the record is deleted */
            args[1] = js_dup(WriteBarrier_get(&mr->key));
            if (magic)
                args[0] = args[1];
            else
                args[0] = js_dup(WriteBarrier_get(&mr->value));
            args[2] = unsafe_unconst(this_val);
            ret = JS_Call(ctx, func, this_arg, 3, vc(args));
            JS_FreeValue(ctx, args[0]);
            if (!magic)
                JS_FreeValue(ctx, args[1]);
            el = el->next;
            map_decref_record(ctx->rt, mr);
            if (JS_IsException(ret))
                return ret;
            JS_FreeValue(ctx, ret);
        } else {
            el = el->next;
        }
#else
    js_map_walk_begin(&walk, p);
    while (js_map_walk_next(ctx, &walk, &key, &value)) {
        args[1] = js_dup(key);
        if (magic)
            args[0] = args[1];
        else
            args[0] = js_dup(value);
        args[2] = unsafe_unconst(this_val);
        ret = JS_Call(ctx, func, this_arg, 3, vc(args));
        JS_FreeValue(ctx, args[0]);
        if (!magic)
            JS_FreeValue(ctx, args[1]);
        if (JS_IsException(ret))
            return ret;
        JS_FreeValue(ctx, ret);
#endif
    }
    return JS_UNDEFINED;
}

static JSValue js_map_groupBy(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValue res, iter, next, groups, k, v, prop;
    JSValueConst cb, args[2];
    int64_t idx;
    int done;

    // "is function?" check must be observed before argv[0] is accessed
    cb = argv[1];
    if (JS_IsUndefined(argv[0]) || JS_IsNull(argv[0]))
        return JS_ThrowTypeError(ctx, "Map.groupBy requires that the first argument not be null or undefined");
    if (js_check_callback(ctx, cb, "Map", "requires that the second argument must be a function"))
        return JS_EXCEPTION;

    iter = JS_GetIterator(ctx, argv[0], /*is_async*/false);
    if (JS_IsException(iter))
        return JS_EXCEPTION;

    k = JS_UNDEFINED;
    v = JS_UNDEFINED;
    prop = JS_UNDEFINED;
    groups = JS_UNDEFINED;

    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next))
        goto exception;

    groups = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, 0);
    if (JS_IsException(groups))
        goto exception;

    for (idx = 0; ; idx++) {
        v = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
        if (JS_IsException(v))
            goto exception;
        if (done)
            break; // v is JS_UNDEFINED

        args[0] = v;
        args[1] = js_int64(idx);
        k = JS_Call(ctx, cb, ctx->global_obj, 2, args);
        if (JS_IsException(k))
            goto exception_close;

        prop = js_map_get(ctx, groups, 1, vc(&k), 0);
        if (JS_IsException(prop))
            goto exception_close;

        if (JS_IsUndefined(prop)) {
            prop = JS_NewArray(ctx);
            if (JS_IsException(prop))
                goto exception_close;
            args[0] = k;
            args[1] = prop;
            res = js_map_set(ctx, groups, 2, args, 0);
            if (JS_IsException(res))
                goto exception_close;
            JS_FreeValue(ctx, res);
        }

        uint32_t length;
        if (js_get_length32(ctx, &length, prop)
        ||  JS_CreateDataPropertyUint32Const(ctx, prop, length, v, JS_PROP_THROW) < 0)
            goto exception_close;

        JS_FreeValue(ctx, prop);
        JS_FreeValue(ctx, k);
        JS_FreeValue(ctx, v);
        prop = JS_UNDEFINED;
        k = JS_UNDEFINED;
        v = JS_UNDEFINED;
    }

    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return groups;

exception_close:
    JS_IteratorClose(ctx, iter, true);
exception:
    JS_FreeValue(ctx, prop);
    JS_FreeValue(ctx, k);
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, groups);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return JS_EXCEPTION;
}

#ifndef LOKMA_CORE
static void js_map_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p;
    JSMapState *s;
    struct list_head *el, *el1;
    JSMapRecord *mr;

    p = JS_VALUE_GET_OBJ(val);
    s = js_fields(p, map_state);
    if (s) {
        /* if the object is deleted we are sure that no iterator is
           using it */
        if (s->is_weak) {
            // remove the weak references first; freeing a value can free
            // records that haven't been visited yet
            list_for_each(el, &s->records) {
                mr = list_entry(el, JSMapRecord, link);
                if (!mr->empty)
                    js_leave_key(rt, mr);
            }
        }
        list_for_each_safe(el, el1, &s->records) {
            mr = list_entry(el, JSMapRecord, link);
            if (!mr->empty) {
                if (!s->is_weak)
                    WriteBarrier_destroy(rt, &mr->key);
                WriteBarrier_destroy(rt, &mr->value);
            }
            js_free_rt(rt, mr);
        }
        js_free_rt(rt, s->hash_table);
        js_free_rt(rt, s);
    }
}

/// Of a weak map only the values whose keys last. They stand in front of all others.
static void js_map_mark(JSRuntime *rt, JSValueConst val,
                        JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSMapState *s;
    struct list_head *el;
    JSMapRecord *mr;

    s = js_fields(p, map_state);
    if (s) {
        list_for_each(el, &s->records) {
            mr = list_entry(el, JSMapRecord, link);
            if (s->is_weak) {
                if (!js_is_lasting_key(WriteBarrier_get(&mr->key)))
                    break;
                WriteBarrier_mark(rt, &mr->value, mark_func);
                continue;
            }
            WriteBarrier_mark(rt, &mr->key, mark_func);
            WriteBarrier_mark(rt, &mr->value, mark_func);
        }
    }
}

/* Map Iterator */

typedef struct JSMapIteratorData {
    WriteBarrier obj;
    JSIteratorKindEnum kind;
    JSMapRecord *cur_record;
} JSMapIteratorData;

static void js_map_iterator_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p;
    JSMapIteratorData *it;

    p = JS_VALUE_GET_OBJ(val);
    it = js_fields(p, map_iterator_data);
    if (it) {
        /* During the GC sweep phase the Map finalizer may be
           called before the Map iterator finalizer */
        if (JS_IsLiveObject(rt, WriteBarrier_get(&it->obj)) && it->cur_record) {
            map_decref_record(rt, it->cur_record);
        }
        WriteBarrier_destroy(rt, &it->obj);
        js_free_rt(rt, it);
    }
}

static void js_map_iterator_mark(JSRuntime *rt, JSValueConst val,
                                 JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSMapIteratorData *it;
    it = js_fields(p, map_iterator_data);
    if (it) {
        /* the record is already marked by the object */
        WriteBarrier_mark(rt, &it->obj, mark_func);
    }
}
#else
#endif

static JSValue js_create_map_iterator(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv, int magic)
{
    JSIteratorKindEnum kind;
#ifndef LOKMA_CORE
    JSMapState *s;
    JSMapIteratorData *it;
    JSValue enum_obj;
#endif

    kind = magic >> 2;
    magic &= 3;
#ifndef LOKMA_CORE
    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP + magic);
    if (!s)
        return JS_EXCEPTION;
    enum_obj = JS_NewObjectClass(ctx, JS_CLASS_MAP_ITERATOR + magic);
    if (JS_IsException(enum_obj))
        goto fail;
    it = js_malloc(ctx, sizeof(*it));
    if (!it) {
        JS_FreeValue(ctx, enum_obj);
        goto fail;
    }
    WriteBarrier_initialize(&it->obj, this_val);
    it->kind = kind;
    it->cur_record = NULL;
    JS_SetOpaqueInternal(enum_obj, it);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_OBJ(enum_obj));
    return enum_obj;
 fail:
    return JS_EXCEPTION;
#else
    if (!js_map_this(ctx, this_val, JS_CLASS_MAP + magic))
        return JS_EXCEPTION;
    return js_map_iterator_new(ctx, this_val, kind, magic);
#endif
}

static JSValue js_map_iterator_next(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv,
                                    int *pdone, int magic)
{
#ifndef LOKMA_CORE
    JSMapIteratorData *it;
    JSMapState *s;
    JSMapRecord *mr;
    struct list_head *el;

    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_MAP_ITERATOR + magic);
    if (!it) {
        *pdone = false;
        return JS_EXCEPTION;
    }
    if (JS_IsUndefined(WriteBarrier_get(&it->obj)))
        goto done;
    s = JS_GetOpaque(WriteBarrier_get(&it->obj), JS_CLASS_MAP + magic);
    assert(s != NULL);
    if (unlikely(s->record_count >= 0x10000) && js_poll_interrupts(ctx)) {
        *pdone = false;
        return JS_EXCEPTION;
    }
    if (!it->cur_record) {
        el = s->records.next;
    } else {
        mr = it->cur_record;
        el = mr->link.next;
        map_decref_record(ctx->rt, mr); /* the record can be freed here */
    }
    for(;;) {
        if (el == &s->records) {
            /* no more record  */
            js_count_quietly(ctx, s->record_count);
            it->cur_record = NULL;
            WriteBarrier_setOwned(ctx->rt, &it->obj, JS_VALUE_GET_OBJ(this_val), JS_UNDEFINED);
        done:
            /* end of enumeration */
            *pdone = true;
            return JS_UNDEFINED;
        }
        mr = list_entry(el, JSMapRecord, link);
        if (!mr->empty)
            break;
        /* get the next record */
        el = mr->link.next;
    }

    /* lock the record so that it won't be freed */
    mr->ref_count++;
    it->cur_record = mr;
    *pdone = false;

    if (it->kind == JS_ITERATOR_KIND_KEY) {
        return js_dup(WriteBarrier_get(&mr->key));
    } else {
        JSValueConst args[2];
        args[0] = WriteBarrier_get(&mr->key);
        if (magic)
            args[1] = WriteBarrier_get(&mr->key);
        else
            args[1] = WriteBarrier_get(&mr->value);
        if (it->kind == JS_ITERATOR_KIND_VALUE) {
            return js_dup(args[1]);
        } else {
            return js_create_array(ctx, 2, args);
        }
    }
#else
    JSIteratorKindEnum kind;
    JSValueConst args[2];
    int step;

    step = js_map_iterator_step(ctx, this_val, magic, &kind, &args[0], &args[1]);
    *pdone = step == 0;
    if (step <= 0)
        return step < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    if (kind == JS_ITERATOR_KIND_KEY)
        return js_dup(args[0]);
    if (kind == JS_ITERATOR_KIND_VALUE)
        return js_dup(args[1]);
    return js_create_array(ctx, 2, args);
#endif
}

static JSValue js_map_read(BCReaderState *s, int magic)
{
    JSContext *ctx = s->ctx;
    JSValue obj, rv, argv[2];
    uint32_t i, prop_count;

    argv[0] = JS_UNDEFINED;
    argv[1] = JS_UNDEFINED;
    obj = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, magic);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (BC_add_object_ref(s, obj))
        goto fail;
    if (bc_get_leb128(s, &prop_count))
        goto fail;
    for(i = 0; i < prop_count; i++) {
        argv[0] = JS_ReadObjectRec(s);
        if (JS_IsException(argv[0]))
            goto fail;
        if (!(magic & MAGIC_SET)) {
            argv[1] = JS_ReadObjectRec(s);
            if (JS_IsException(argv[1]))
                goto fail;
        }
        rv = js_map_set(ctx, obj, countof(argv), vc(argv), magic);
        if (JS_IsException(rv))
            goto fail;
        JS_FreeValue(ctx, rv);
        JS_FreeValue(ctx, argv[0]);
        JS_FreeValue(ctx, argv[1]);
        argv[0] = JS_UNDEFINED;
        argv[1] = JS_UNDEFINED;
    }
    return obj;
 fail:
    JS_FreeValue(ctx, obj);
    JS_FreeValue(ctx, argv[0]);
    JS_FreeValue(ctx, argv[1]);
    return JS_EXCEPTION;
}

#ifndef LOKMA_CORE
static int js_map_write(BCWriterState *s, struct JSMapState *map_state,
                        int magic)
{
    struct list_head *el;
    JSMapRecord *mr;
    int base = s->held_count, end, i;

    if (map_state) {
        list_for_each(el, &map_state->records) {
            mr = list_entry(el, JSMapRecord, link);
            if (mr->empty)
                continue;
            if (bc_hold(s, JS_ATOM_NULL, js_dup(WriteBarrier_get(&mr->key))))
                return -1;
            // mr->value is always JS_UNDEFINED for sets
            if (!(magic & MAGIC_SET))
                if (bc_hold(s, JS_ATOM_NULL, js_dup(WriteBarrier_get(&mr->value))))
                    return -1;
#else
static int js_map_write(BCWriterState *s, JSObject *map,
                        int magic)
{
    JSMapWalk walk;
    JSValueConst key, value;
    int base = s->held_count, end, i;

    js_map_walk_begin(&walk, map);
    while (js_map_walk_next(s->ctx, &walk, &key, &value)) {
        if (bc_hold(s, JS_ATOM_NULL, js_dup(key))
            || (!(magic & MAGIC_SET) && bc_hold(s, JS_ATOM_NULL, js_dup(value)))) {
            return -1;
#endif
        }
    }
    end = s->held_count;
    bc_put_leb128(s, (end - base) / (magic & MAGIC_SET ? 1 : 2));
    for(i = base; i < end; i++) {
        JSValue value = s->held[i].value;
        if (JS_WriteObjectRec(s, value))
            return -1;
    }
    bc_drop_held(s, base);

    return 0;
}

static JSValue JS_ReadMap(BCReaderState *s)
{
    return js_map_read(s, 0);
}

static JSValue JS_ReadSet(BCReaderState *s)
{
    return js_map_read(s, MAGIC_SET);
}

#ifndef LOKMA_CORE
static int JS_WriteMap(BCWriterState *s, struct JSMapState *map_state)
{
    return js_map_write(s, map_state, 0);
}

static int JS_WriteSet(BCWriterState *s, struct JSMapState *map_state)
{
    return js_map_write(s, map_state, MAGIC_SET);
#else
static int JS_WriteMap(BCWriterState *s, JSObject *map)
{
    return js_map_write(s, map, 0);
}

static int JS_WriteSet(BCWriterState *s, JSObject *map)
{
    return js_map_write(s, map, MAGIC_SET);
}

static int js_set_holds(JSContext *ctx, JSObject *set, JSValueConst item)
{
    JSMapKey key;

    if (!js_map_key(ctx, set, item, &key))
        return -1;
    return js_map_find(ctx, set, &key, NULL);
}

static bool js_set_put(JSContext *ctx, JSObject *set, JSValueConst item)
{
    JSMapKey key;

    return js_map_key(ctx, set, item, &key) && js_map_put(ctx, set, &key, JS_UNDEFINED);
#endif
}

static int js_setlike_get_props(JSContext *ctx, JSValueConst setlike,
                                uint64_t *psize, JSValue *phas, JSValue *pkeys)
{
    JSValue has, keys, v;
#ifndef LOKMA_CORE
    JSMapState *s;
#endif
    uint64_t size;
    double d;

    if (!JS_IsObject(setlike)) {
        JS_ThrowTypeError(ctx, "Set operation expects first argument to be an object");
        return -1;
    }
    keys = JS_UNDEFINED;
    has = JS_UNDEFINED;
#ifndef LOKMA_CORE
    s = JS_GetOpaque(setlike, JS_CLASS_SET);
    if (s) {
        size = s->record_count;
#else
    if (js_class_of(JS_VALUE_GET_OBJ(setlike)) == JS_CLASS_SET) {
        size = js_map_size(JS_VALUE_GET_OBJ(setlike));
#endif
    } else {
        v = JS_GetProperty(ctx, setlike, JS_ATOM_size);
        if (JS_IsException(v))
            return -1;
        if (JS_IsUndefined(v)) {
            JS_ThrowTypeError(ctx, ".size is undefined");
            return -1;
        }
        if (JS_ToFloat64Free(ctx, &d, v) < 0)
            return -1;
        if (d < 0) {
            JS_ThrowRangeError(ctx, "Set operation expects first argument to have non-negative 'size' property");
            return -1;
        }
        if (isnan(d)) {
            JS_ThrowTypeError(ctx, "Set operation expects first argument to have non-NaN 'size' property");
            return -1;
        }
        if (isinf(d) || d > (double)MAX_SAFE_INTEGER) {
            size = UINT64_MAX;
        } else {
            size = (uint64_t)d; // cast for expository reasons
        }
    }
    has = JS_GetProperty(ctx, setlike, JS_ATOM_has);
    if (JS_IsException(has))
        return -1;
    if (!JS_IsFunction(ctx, has)) {
        js_throw_in_builtin(ctx, "Set.prototype", "expects other.has to be callable");
        goto fail;
    }
    keys = JS_GetProperty(ctx, setlike, JS_ATOM_keys);
    if (JS_IsException(keys))
        goto fail;
    if (!JS_IsFunction(ctx, keys)) {
        js_throw_in_builtin(ctx, "Set.prototype", "expects other.keys to be callable");
        goto fail;
    }
    *psize = size;
    *phas = has;
    *pkeys = keys;
    return 0;
fail:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    return -1;
}

static JSValue js_set_isDisjointFrom(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, next, rv, rval;
    JSValueConst setlike;
    int done;
    bool found;
#ifndef LOKMA_CORE
    JSMapState *s;
#else
    JSObject *s;
#endif
    uint64_t size;
    int ok;

#ifndef LOKMA_CORE
    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
    rval = JS_EXCEPTION;
#ifndef LOKMA_CORE
    if (s->record_count > size) {
#else
    if (js_map_size(s) > size) {
#endif
        iter = JS_Call(ctx, keys, setlike, 0, NULL);
        if (JS_IsException(iter))
            goto exception;
        next = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next))
            goto exception;
        found = false;
        for (;;) {
            item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
#ifndef LOKMA_CORE
            item = map_normalize_key(ctx, item);
            found = (NULL != map_find_record(ctx, s, item));
            JS_FreeValue(ctx, item);
#else
            ok = js_set_holds(ctx, s, item);
            JS_FreeValue(ctx, item);
            if (ok < 0)
                goto exception;
            found = (ok > 0);
#endif
            if (!found)
                continue;
            if (JS_IteratorClose(ctx, iter, /*is_exception_pending*/false) < 0)
                goto exception;
            break;
        }
    } else {
        iter = js_create_map_iterator(ctx, this_val, 0, NULL, MAGIC_SET);
        if (JS_IsException(iter))
            goto exception;
        found = false;
        do {
            item = js_poll_interrupts(ctx) ? JS_EXCEPTION : js_map_iterator_next(ctx, iter, 0, NULL, &done, MAGIC_SET);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
            rv = JS_Call(ctx, has, setlike, 1, vc(&item));
            JS_FreeValue(ctx, item);
            ok = JS_ToBoolFree(ctx, rv); // returns -1 if rv is JS_EXCEPTION
            if (ok < 0)
                goto exception;
            found = (ok > 0);
        } while (!found);
    }
    rval = !found ? JS_TRUE : JS_FALSE;
exception:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return rval;
}

static JSValue js_set_isSubsetOf(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, next, rv, rval;
    JSValueConst setlike;
    bool found;
#ifndef LOKMA_CORE
    JSMapState *s;
#else
    JSObject *s;
#endif
    uint64_t size;
    int done, ok;

#ifndef LOKMA_CORE
    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
    rval = JS_EXCEPTION;
    found = false;
#ifndef LOKMA_CORE
    if (s->record_count > size)
#else
    if (js_map_size(s) > size)
#endif
        goto fini;
    iter = js_create_map_iterator(ctx, this_val, 0, NULL, MAGIC_SET);
    if (JS_IsException(iter))
        goto exception;
    found = true;
    do {
        item = js_poll_interrupts(ctx) ? JS_EXCEPTION : js_map_iterator_next(ctx, iter, 0, NULL, &done, MAGIC_SET);
        if (JS_IsException(item))
            goto exception;
        if (done) // item is JS_UNDEFINED
            break;
        rv = JS_Call(ctx, has, setlike, 1, vc(&item));
        JS_FreeValue(ctx, item);
        ok = JS_ToBoolFree(ctx, rv); // returns -1 if rv is JS_EXCEPTION
        if (ok < 0)
            goto exception;
        found = (ok > 0);
    } while (found);
fini:
    rval = found ? JS_TRUE : JS_FALSE;
exception:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return rval;
}

static JSValue js_set_isSupersetOf(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, next, rval;
    JSValueConst setlike;
#ifndef LOKMA_CORE
    int done;
    bool found;
    JSMapState *s;
    uint64_t size;

    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    int done, ok;
    bool found;
    JSObject *s;
    uint64_t size;

    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
    rval = JS_EXCEPTION;
    found = false;
#ifndef LOKMA_CORE
    if (s->record_count < size)
#else
    if (js_map_size(s) < size)
#endif
        goto fini;
    iter = JS_Call(ctx, keys, setlike, 0, NULL);
    if (JS_IsException(iter))
        goto exception;
    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next))
        goto exception;
    found = true;
    for (;;) {
        item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
        if (JS_IsException(item))
            goto exception;
        if (done) // item is JS_UNDEFINED
            break;
#ifndef LOKMA_CORE
        item = map_normalize_key(ctx, item);
        found = (NULL != map_find_record(ctx, s, item));
        JS_FreeValue(ctx, item);
#else
        ok = js_set_holds(ctx, s, item);
        JS_FreeValue(ctx, item);
        if (ok < 0)
            goto exception;
        found = (ok > 0);
#endif
        if (found)
            continue;
        if (JS_IteratorClose(ctx, iter, /*is_exception_pending*/false) < 0)
            goto exception;
        break;
    }
fini:
    rval = found ? JS_TRUE : JS_FALSE;
exception:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return rval;
}

static JSValue js_set_intersection(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, newset, next, rv;
    JSValueConst setlike;
#ifndef LOKMA_CORE
    JSMapState *s, *t;
    uint64_t size;
    uint32_t h;
    int done, ok;

    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    JSObject *s, *t;
    uint64_t size;
    int done, ok;
    bool put;

    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
    newset = JS_UNDEFINED;
#ifndef LOKMA_CORE
    if (s->record_count > size) {
#else
    if (js_map_size(s) > size) {
#endif
        iter = JS_Call(ctx, keys, setlike, 0, NULL);
        if (JS_IsException(iter))
            goto exception;
        next = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next))
            goto exception;
        newset = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
        if (JS_IsException(newset))
            goto exception;
#ifndef LOKMA_CORE
        t = JS_GetOpaque(newset, JS_CLASS_SET);
#else
        t = JS_VALUE_GET_OBJ(newset);
#endif
        for (;;) {
            item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
#ifndef LOKMA_CORE
            item = map_normalize_key(ctx, item);
            h = map_hash_key(ctx, item);
            if (!map_find_record_hash(ctx, s, item, h)) {
                JS_FreeValue(ctx, item);
            } else if (map_find_record_hash(ctx, t, item, h)) {
                JS_FreeValue(ctx, item); // no duplicates
            } else if (map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, item, h)) {
                JS_FreeValue(ctx, item);
            } else {
                JS_FreeValue(ctx, item);
                goto exception;
            }
#else
            JSMapKey key;
            put = js_map_key(ctx, s, item, &key)
                && (!js_map_find(ctx, s, &key, NULL) || js_map_put(ctx, t, &key, JS_UNDEFINED));
            JS_FreeValue(ctx, item);
            if (!put)
                goto exception;
#endif
        }
    } else {
        iter = js_create_map_iterator(ctx, this_val, 0, NULL, MAGIC_SET);
        if (JS_IsException(iter))
            goto exception;
        newset = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
        if (JS_IsException(newset))
            goto exception;
#ifndef LOKMA_CORE
        t = JS_GetOpaque(newset, JS_CLASS_SET);
#else
        t = JS_VALUE_GET_OBJ(newset);
#endif
        for (;;) {
            item = js_poll_interrupts(ctx) ? JS_EXCEPTION : js_map_iterator_next(ctx, iter, 0, NULL, &done, MAGIC_SET);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
            rv = JS_Call(ctx, has, setlike, 1, vc(&item));
            ok = JS_ToBoolFree(ctx, rv); // returns -1 if rv is JS_EXCEPTION
            if (ok > 0) {
#ifndef LOKMA_CORE
                item = map_normalize_key(ctx, item);
                h = map_hash_key(ctx, item);
                if (map_find_record_hash(ctx, t, item, h)) {
                    JS_FreeValue(ctx, item); // no duplicates
                } else if (map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, item, h)) {
                    JS_FreeValue(ctx, item);
                } else {
                    JS_FreeValue(ctx, item);
                    goto exception;
                }
#else
                put = js_set_put(ctx, t, item);
                JS_FreeValue(ctx, item);
                if (!put)
                    goto exception;
#endif
            } else {
                JS_FreeValue(ctx, item);
                if (ok < 0)
                    goto exception;
            }
        }
    }
    goto fini;
exception:
    JS_FreeValue(ctx, newset);
    newset = JS_EXCEPTION;
fini:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return newset;
}

static JSValue js_set_difference(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, newset, next, rv;
    JSValueConst setlike;
#ifndef LOKMA_CORE
    JSMapState *s, *t;
    JSMapRecord *mr;
    uint64_t size;
    uint32_t h;
    int done;
    int ok;

    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    JSObject *s, *t;
    JSMapKey key;
    uint64_t size;
    int done;
    int ok;
    bool removed;

    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
    newset = JS_UNDEFINED;
#ifndef LOKMA_CORE
    if (s->record_count > size) {
#else
    newset = js_set_copy(ctx, s);
    if (JS_IsException(newset))
        goto exception;
    t = JS_VALUE_GET_OBJ(newset);
    if (js_map_size(t) > size) {
#endif
        iter = JS_Call(ctx, keys, setlike, 0, NULL);
        if (JS_IsException(iter))
            goto exception;
        next = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next))
            goto exception;
#ifndef LOKMA_CORE
        newset = js_map_constructor(ctx, JS_UNDEFINED, 1, &this_val, MAGIC_SET);
        if (JS_IsException(newset))
            goto exception;
        t = JS_GetOpaque(newset, JS_CLASS_SET);
#endif
        for (;;) {
            item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
#ifndef LOKMA_CORE
            item = map_normalize_key(ctx, item);
            mr = map_find_record(ctx, t, item);
            if (mr)
                map_delete_record(ctx->rt, t, mr);
            JS_FreeValue(ctx, item);
        }
    } else {
        iter = js_create_map_iterator(ctx, this_val, 0, NULL, MAGIC_SET);
        if (JS_IsException(iter))
            goto exception;
        newset = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
        if (JS_IsException(newset))
            goto exception;
        t = JS_GetOpaque(newset, JS_CLASS_SET);
#else
            removed = js_map_key(ctx, t, item, &key) && js_map_remove(ctx, t, &key) >= 0;
            JS_FreeValue(ctx, item);
            if (!removed)
                goto exception;
        }
    } else {
        iter = js_create_map_iterator(ctx, newset, 0, NULL, MAGIC_SET);
        if (JS_IsException(iter))
            goto exception;
#endif
        for (;;) {
            item = js_poll_interrupts(ctx) ? JS_EXCEPTION : js_map_iterator_next(ctx, iter, 0, NULL, &done, MAGIC_SET);
            if (JS_IsException(item))
                goto exception;
            if (done) // item is JS_UNDEFINED
                break;
            rv = JS_Call(ctx, has, setlike, 1, vc(&item));
            ok = JS_ToBoolFree(ctx, rv); // returns -1 if rv is JS_EXCEPTION
#ifndef LOKMA_CORE
            if (ok == 0) {
                item = map_normalize_key(ctx, item);
                h = map_hash_key(ctx, item);
                if (map_find_record_hash(ctx, t, item, h)) {
                    JS_FreeValue(ctx, item); // no duplicates
                } else if (map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, item, h)) {
                    JS_FreeValue(ctx, item);
                } else {
                    JS_FreeValue(ctx, item);
                    goto exception;
                }
            } else {
                JS_FreeValue(ctx, item);
                if (ok < 0)
                    goto exception;
            }
#else
            removed = ok >= 0 && (!ok || (js_map_key(ctx, t, item, &key) && js_map_remove(ctx, t, &key) >= 0));
            JS_FreeValue(ctx, item);
            if (!removed)
                goto exception;
#endif
        }
    }
    goto fini;
exception:
    JS_FreeValue(ctx, newset);
    newset = JS_EXCEPTION;
fini:
    JS_FreeValue(ctx, has);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, next);
    return newset;
}

static JSValue js_set_symmetricDifference(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, newset, next;
    JSValueConst setlike;
#ifndef LOKMA_CORE
    struct list_head *el;
    uint32_t round = 0;
    JSMapState *s, *t;
    JSMapRecord *mr;
    uint64_t size;
    uint32_t h;
    int done;
    bool present;

    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    JSObject *s, *t;
    uint64_t size;
    JSMapKey key;
    int done;
    bool ok;

    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    JS_FreeValue(ctx, has);
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
#ifndef LOKMA_CORE
    newset = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
    if (JS_IsException(newset))
        goto exception;
    t = JS_GetOpaque(newset, JS_CLASS_SET);
    // can't clone this_val using js_map_constructor(),
    // test262 mandates we don't call the .add method
    list_for_each(el, &s->records) {
        if (js_poll_round(ctx, round++))
            goto exception;
        mr = list_entry(el, JSMapRecord, link);
        if (mr->empty)
            continue;
        if (!map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, WriteBarrier_get(&mr->key), mr->hash))
            goto exception;
    }
#else
    newset = JS_UNDEFINED;
#endif
    iter = JS_Call(ctx, keys, setlike, 0, NULL);
    if (JS_IsException(iter))
        goto exception;
    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next))
        goto exception;
#ifdef LOKMA_CORE
    newset = js_set_copy(ctx, s);
    if (JS_IsException(newset))
        goto exception;
    t = JS_VALUE_GET_OBJ(newset);
#endif
    for (;;) {
        item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
        if (JS_IsException(item))
            goto exception;
        if (done) // item is JS_UNDEFINED
            break;
        // note the subtlety here: due to mutating iterators, it's
        // possible for keys to disappear during iteration; test262
        // still expects us to maintain insertion order though, so
        // we first check |this|, then |new|; |new| is a copy of |this|
        // - if item exists in |this|, delete (if it exists) from |new|
        // - if item misses in |this| and |new|, add to |new|
        // - if item exists in |new| but misses in |this|, *don't* add it,
        //   mutating iterator erased it
#ifndef LOKMA_CORE
        item = map_normalize_key(ctx, item);
        h = map_hash_key(ctx, item);
        present = (NULL != map_find_record_hash(ctx, s, item, h));
        mr = map_find_record_hash(ctx, t, item, h);
        if (present) {
            if (mr)
                map_delete_record(ctx->rt, t, mr);
            JS_FreeValue(ctx, item);
        } else if (mr) {
            JS_FreeValue(ctx, item);
        } else {
            mr = map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, item, h);
            JS_FreeValue(ctx, item);
            if (!mr)
                goto exception;
        }
#else
        ok = js_map_key(ctx, s, item, &key)
            && (js_map_find(ctx, s, &key, NULL) ? js_map_remove(ctx, t, &key) >= 0 : js_map_put(ctx, t, &key, JS_UNDEFINED));
        JS_FreeValue(ctx, item);
        if (!ok)
            goto exception;
#endif
    }
    goto fini;
exception:
    JS_FreeValue(ctx, newset);
    newset = JS_EXCEPTION;
fini:
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, next);
    JS_FreeValue(ctx, iter);
    return newset;
}

static JSValue js_set_union(JSContext *ctx, JSValueConst this_val,
                            int argc, JSValueConst *argv)
{
    JSValue has, item, iter, keys, newset, next, rv;
    JSValueConst setlike;
#ifndef LOKMA_CORE
    struct list_head *el;
    uint32_t round = 0;
    JSMapState *s, *t;
    JSMapRecord *mr;
#else
    JSObject *s;
#endif
    uint64_t size;
    int done;

    iter = JS_UNDEFINED;
#ifndef LOKMA_CORE
    s = JS_GetOpaque2(ctx, this_val, JS_CLASS_SET);
#else
    s = js_map_this(ctx, this_val, JS_CLASS_SET);
#endif
    if (!s)
        return JS_EXCEPTION;
    setlike = argv[0];
    if (js_setlike_get_props(ctx, setlike, &size, &has, &keys) < 0)
        return JS_EXCEPTION;
    JS_FreeValue(ctx, has);
    iter = JS_UNDEFINED;
    next = JS_UNDEFINED;
#ifndef LOKMA_CORE
    newset = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
    if (JS_IsException(newset))
        goto exception;
    t = JS_GetOpaque(newset, JS_CLASS_SET);
    list_for_each(el, &s->records) {
        if (js_poll_round(ctx, round++))
            goto exception;
        mr = list_entry(el, JSMapRecord, link);
        if (mr->empty)
            continue;
        if (!map_add_record(ctx, JS_VALUE_GET_OBJ(newset), t, WriteBarrier_get(&mr->key), mr->hash))
            goto exception;
    }
#else
    newset = JS_UNDEFINED;
#endif
    iter = JS_Call(ctx, keys, setlike, 0, NULL);
    if (JS_IsException(iter))
        goto exception;
    next = JS_GetProperty(ctx, iter, JS_ATOM_next);
    if (JS_IsException(next))
#ifdef LOKMA_CORE
        goto exception;
    newset = js_set_copy(ctx, s);
    if (JS_IsException(newset))
#endif
        goto exception;
    for (;;) {
        item = JS_IteratorNext(ctx, iter, next, 0, NULL, &done);
        if (JS_IsException(item))
            goto exception;
        if (done) // item is JS_UNDEFINED
            break;
        rv = js_map_set(ctx, newset, 1, vc(&item), MAGIC_SET);
        JS_FreeValue(ctx, item);
        if (JS_IsException(rv))
            goto exception;
        JS_FreeValue(ctx, rv);
    }
    goto fini;
exception:
    JS_FreeValue(ctx, newset);
    newset = JS_EXCEPTION;
fini:
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, next);
    JS_FreeValue(ctx, iter);
    return newset;
}

static const JSCFunctionListEntry js_map_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_groupBy], 2, js_map_groupBy ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_Symbol_species], js_get_this, NULL ),
};

static const JSCFunctionListEntry js_set_funcs[] = {
    JS_CGETSET_DEF(&builtin[JS_ATOM_Symbol_species], js_get_this, NULL ),
};

static const JSCFunctionListEntry js_map_proto_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_set], 2, js_map_set, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_get], 1, js_map_get, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getOrInsert], 2, js_map_getOrInsert,
                       JS_CLASS_MAP<<1 | /*computed*/false ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getOrInsertComputed], 2, js_map_getOrInsert,
                       JS_CLASS_MAP<<1 | /*computed*/true ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_has], 1, js_map_has, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_delete], 1, js_map_delete, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_clear], 0, js_map_clear, 0 ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_size], js_map_get_size, NULL, 0),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_forEach], 1, js_map_forEach, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_values], 0, js_create_map_iterator, (JS_ITERATOR_KIND_VALUE << 2) | 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_keys], 0, js_create_map_iterator, (JS_ITERATOR_KIND_KEY << 2) | 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_entries], 0, js_create_map_iterator, (JS_ITERATOR_KIND_KEY_AND_VALUE << 2) | 0 ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_Symbol_iterator], &builtin[JS_ATOM_entries] ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Map", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_map_iterator_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_map_iterator_next, 0 ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Map Iterator", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_set_proto_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_add], 1, js_map_set, MAGIC_SET ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_has], 1, js_map_has, MAGIC_SET ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_delete], 1, js_map_delete, MAGIC_SET ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_clear], 0, js_map_clear, MAGIC_SET ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_size], js_map_get_size, NULL, MAGIC_SET ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_forEach], 1, js_map_forEach, MAGIC_SET ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isDisjointFrom], 1, js_set_isDisjointFrom ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isSubsetOf], 1, js_set_isSubsetOf ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isSupersetOf], 1, js_set_isSupersetOf ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_intersection], 1, js_set_intersection ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_difference], 1, js_set_difference ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_symmetricDifference], 1, js_set_symmetricDifference ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_union], 1, js_set_union ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_values], 0, js_create_map_iterator, (JS_ITERATOR_KIND_KEY << 2) | MAGIC_SET ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_keys], &builtin[JS_ATOM_values] ),
    JS_ALIAS_DEF(&builtin[JS_ATOM_Symbol_iterator], &builtin[JS_ATOM_values] ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_entries], 0, js_create_map_iterator, (JS_ITERATOR_KIND_KEY_AND_VALUE << 2) | MAGIC_SET ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Set", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_set_iterator_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_map_iterator_next, MAGIC_SET ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Set Iterator", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_weak_map_proto_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_set], 2, js_map_set, MAGIC_WEAK ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_get], 1, js_map_get, MAGIC_WEAK ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getOrInsert], 2, js_map_getOrInsert,
                       JS_CLASS_WEAKMAP<<1 | /*computed*/false ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getOrInsertComputed], 2, js_map_getOrInsert,
                       JS_CLASS_WEAKMAP<<1 | /*computed*/true ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_has], 1, js_map_has, MAGIC_WEAK ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_delete], 1, js_map_delete, MAGIC_WEAK ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "WeakMap", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry js_weak_set_proto_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_add], 1, js_map_set, MAGIC_SET | MAGIC_WEAK ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_has], 1, js_map_has, MAGIC_SET | MAGIC_WEAK ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_delete], 1, js_map_delete, MAGIC_SET | MAGIC_WEAK ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "WeakSet", JS_PROP_CONFIGURABLE ),
};

static const JSCFunctionListEntry * const js_map_proto_funcs_ptr[6] = {
    js_map_proto_funcs,
    js_set_proto_funcs,
    js_weak_map_proto_funcs,
    js_weak_set_proto_funcs,
    js_map_iterator_proto_funcs,
    js_set_iterator_proto_funcs,
};

static const uint8_t js_map_proto_funcs_count[6] = {
    countof(js_map_proto_funcs),
    countof(js_set_proto_funcs),
    countof(js_weak_map_proto_funcs),
    countof(js_weak_set_proto_funcs),
    countof(js_map_iterator_proto_funcs),
    countof(js_set_iterator_proto_funcs),
};

int JS_AddIntrinsicMapSet(JSContext *ctx)
{
    int i;
    JSValue obj1;
    char buf[ATOM_GET_STR_BUF_SIZE];
    /* Used to squelch a -Wcast-function-type warning. */
    JSCFunctionType ft = { .constructor_magic = js_map_constructor };

    for(i = 0; i < 4; i++) {
        const char *name = JS_AtomGetStr(ctx, buf, sizeof(buf),
                                         JS_ATOM_Map + i);
        int class_id = JS_CLASS_MAP + i;
        const JSCFunctionListEntry *ctor_funcs;
        int n_ctor_funcs;
        if (class_id == JS_CLASS_MAP) {
            ctor_funcs = js_map_funcs;
            n_ctor_funcs = countof(js_map_funcs);
        } else if (class_id == JS_CLASS_SET) {
            ctor_funcs = js_set_funcs;
            n_ctor_funcs = countof(js_set_funcs);
        } else {
            ctor_funcs = NULL;
            n_ctor_funcs = 0;
        }
        obj1 = JS_NewCConstructor(ctx, class_id, name,
                                  ft.generic, 0, JS_CFUNC_constructor_magic, i,
                                  JS_UNDEFINED,
                                  ctor_funcs, n_ctor_funcs,
                                  js_map_proto_funcs_ptr[i], js_map_proto_funcs_count[i],
                                  0);
        if (JS_IsException(obj1))
            return -1;
        JS_FreeValue(ctx, obj1);
    }

    for(i = 0; i < 2; i++) {
        ctx->class_proto[JS_CLASS_MAP_ITERATOR + i] =
            JS_NewObjectProtoList(ctx, ctx->class_proto[JS_CLASS_ITERATOR],
                                  js_map_proto_funcs_ptr[i + 4],
                                  js_map_proto_funcs_count[i + 4]);
        if (JS_IsException(ctx->class_proto[JS_CLASS_MAP_ITERATOR + i]))
            return -1;
    }
    return 0;
}

