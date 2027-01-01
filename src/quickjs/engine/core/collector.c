static void free_property(JSRuntime *rt, JSProperty *pr, int prop_flags)
{
    if (unlikely(prop_flags & JS_PROP_TMASK)) {
        if ((prop_flags & JS_PROP_TMASK) == JS_PROP_GETSET) {
            if (pr->u.getset.getter)
                JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, pr->u.getset.getter));
            if (pr->u.getset.setter)
                JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, pr->u.getset.setter));
        } else if ((prop_flags & JS_PROP_TMASK) == JS_PROP_VARREF) {
            free_var_ref(rt, pr->u.var_ref);
        } else if ((prop_flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
            js_autoinit_free(rt, pr);
        }
    } else {
        JS_FreeValueRT(rt, pr->u.value);
    }
}

static inline JSShapeProperty *find_own_property1(JSObject *p, JSAtom atom)
{
    JSShape *sh;
    JSShapeProperty *pr, *prop;
    intptr_t h;
    sh = p->shape;
    h = hash_atom(atom, sh->prop_hash_mask, sh->prop_hash_seed);
    h = prop_hash_end(sh)[-h - 1];
    prop = get_shape_prop(sh);
    while (h) {
        pr = &prop[h - 1];
        if (likely(pr->atom == atom)) {
            return pr;
        }
        h = pr->hash_next;
    }
    return NULL;
}

static inline JSShapeProperty *find_own_property(JSProperty **ppr,
                                                 JSObject *p,
                                                 JSAtom atom)
{
    JSShape *sh;
    JSShapeProperty *pr, *prop;
    intptr_t h;
    sh = p->shape;
    h = hash_atom(atom, sh->prop_hash_mask, sh->prop_hash_seed);
    h = prop_hash_end(sh)[-h - 1];
    prop = get_shape_prop(sh);
    while (h) {
        pr = &prop[h - 1];
        if (likely(pr->atom == atom)) {
            *ppr = &p->prop[h - 1];
            /* the compiler should be able to assume that pr != NULL here */
            return pr;
        }
        h = pr->hash_next;
    }
    *ppr = NULL;
    return NULL;
}

// releases the reference an open var_ref holds on its coroutine
static void js_release_coro(JSRuntime *rt, JSGCObjectHeader *coro)
{
    switch (JS_GC_TYPE(coro)) {
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        js_async_function_free(rt, (JSAsyncFunctionData *)coro);
        break;
    case JS_GC_OBJ_TYPE_JS_OBJECT: /* generator / async generator */
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, (JSObject *)coro));
        break;
    default:
        abort();
    }
}

/// Lets go of a count that the frame of an open variable holds. True if that was the last one, then the variable is gone.
static inline bool js_frame_lets_go(JSRuntime *rt, JSVarRef *var_ref)
{
#ifndef NDEBUG
    rt->var_refs_held--;
#endif
    assert(!var_ref->is_detached && !var_ref->is_coro);
    if (JS_REF_COUNT_DEC(var_ref) > 0)
        return false;
    js_free_rt(rt, var_ref);
    return true;
}

/// Nobody holds the variable any more. An open one belongs to a coroutine then, otherwise its frame would hold it.
static no_inline void js_var_ref_dies(JSRuntime *rt, JSVarRef *var_ref)
{
    if (var_ref->is_detached) {
        JS_FreeValueRT(rt, var_ref->value);
    } else {
        JSStackFrame *sf = var_ref->stack_frame;
        assert(var_ref->is_coro && sf->var_refs[var_ref->var_ref_idx] == var_ref);
        sf->var_refs[var_ref->var_ref_idx] = NULL;
        js_release_coro(rt, sf->cur_gc_obj);
    }
    remove_gc_object(&var_ref->header);
    js_free_rt(rt, var_ref);
}

static inline void free_var_ref(JSRuntime *rt, JSVarRef *var_ref)
{
    if (var_ref) {
        assert(JS_REF_COUNT(var_ref) > 0);
        if (JS_REF_COUNT_DEC(var_ref) == 0)
            js_var_ref_dies(rt, var_ref);
    }
}

static void js_array_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSValue *at = p->u.array.u.values, *end = at + p->u.array.count;

    for (; at != end; at++)
        JS_FreeValueRT(rt, *at);
    js_free_rt(rt, p->u.array.u.values);
}

static void js_array_mark(JSRuntime *rt, JSValueConst val,
                          JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    uint32_t i;

    for(i = 0; i < p->u.array.count; i++) {
        JS_MarkValue(rt, p->u.array.u.values[i], mark_func);
    }
}

static void js_object_data_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    WriteBarrier_destroy(rt, &p->u.object_data);
    WriteBarrier_initialize(&p->u.object_data, JS_UNDEFINED);
}

static void js_object_data_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    WriteBarrier_mark(rt, &p->u.object_data, mark_func);
}

static void js_c_function_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);

    if (p->u.cfunc.realm)
        JS_FreeContext(p->u.cfunc.realm);
}

static void js_c_function_mark(JSRuntime *rt, JSValueConst val,
                               JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);

    assert(p->u.cfunc.t2_answer == t2_answer_of(p->u.cfunc.c_function.generic, p->u.cfunc.magic));
    if (p->u.cfunc.realm)
        mark_func(rt, &p->u.cfunc.realm->header);
}

static void js_bytecode_function_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p1, *p = JS_VALUE_GET_OBJ(val);
    JSFunctionBytecode *b;
    JSVarRef **var_refs;
    int i;

    p1 = p->u.func.home_object;
    if (p1) {
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p1));
    }
    b = p->u.func.function_bytecode;
    if (b) {
        var_refs = p->u.func.var_refs;
        if (var_refs) {
            for(i = 0; i < b->closure_var_count; i++)
                free_var_ref(rt, var_refs[i]);
            if (!p->var_refs_inside)
                js_free_rt(rt, var_refs);
        }
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    }
}

static void js_bytecode_function_mark(JSRuntime *rt, JSValueConst val,
                                      JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSVarRef **var_refs = p->u.func.var_refs;
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    int i;

    if (p->u.func.home_object) {
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, p->u.func.home_object),
                     mark_func);
    }
    if (b) {
        if (var_refs) {
            for(i = 0; i < b->closure_var_count; i++) {
                JSVarRef *var_ref = var_refs[i];
                // open var_refs are only GC objects if is_coro is set
                if (var_ref && (var_ref->is_detached || var_ref->is_coro)) {
                    mark_func(rt, &var_ref->header);
                }
            }
        }
        /* must mark the function bytecode because template objects may be
           part of a cycle */
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b), mark_func);
    }
}

static void js_bound_function_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSBoundFunction *bf = p->u.bound_function;
    int i;

    if (!bf)
        return;
    WriteBarrier_destroy(rt, &bf->func_obj);
    WriteBarrier_destroy(rt, &bf->this_val);
    for(i = 0; i < bf->argc; i++) {
        WriteBarrier_destroy(rt, &bf->argv[i]);
    }
    js_free_rt(rt, bf);
}

static void js_bound_function_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSBoundFunction *bf = p->u.bound_function;
    int i;

    if (!bf)
        return;
    WriteBarrier_mark(rt, &bf->func_obj, mark_func);
    WriteBarrier_mark(rt, &bf->this_val, mark_func);
    for(i = 0; i < bf->argc; i++)
        WriteBarrier_mark(rt, &bf->argv[i], mark_func);
}

static void js_for_in_iterator_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSForInIterator *it = p->u.for_in_iterator;
    JS_FreeValueRT(rt, it->obj);
    js_free_shape_null(rt, it->walked);
    js_free_rt(rt, it);
}

static void js_for_in_iterator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSForInIterator *it = p->u.for_in_iterator;
    JS_MarkValue(rt, it->obj, mark_func);
    if (it->walked)
        mark_func(rt, &it->walked->header);
}

/// Takes an object that dies out of its list. list_del() would write into it as well.
static inline void js_leave_list(JSGCObjectHeader *h)
{
    struct list_head *before = h->link.prev, *after = h->link.next;

    before->next = after;
    after->prev = before;
#ifndef NDEBUG
    h->link.prev = h->link.next = NULL;
#endif
}

/// Ends an object that is in no list and that nobody holds. Whoever has a weak reference to it is told before its block goes, so nobody reads
/// it afterwards and its fields stay as they are. free_object() is for objects that a cycle still points to.
static inline __attribute__((always_inline)) void js_end_object(JSRuntime *rt, JSObject *p)
{
    JSShape *sh = p->shape;
    JSProperty *pr = p->prop, *end = pr + sh->prop_count;

    assert(JS_REF_COUNT(p) == 0 && rt->gc_phase == JS_GC_PHASE_DECREF);
    if (likely(!sh->has_other_kinds)) {
#ifndef NDEBUG
        for (int i = 0; i < sh->prop_count; i++)
            assert(!(get_shape_prop(sh)[i].flags & JS_PROP_TMASK));
#endif
        for (; pr != end; pr++)
            JS_FreeValueRT(rt, pr->u.value);
    } else {
        for (JSShapeProperty *prs = get_shape_prop(sh); pr != end; pr++, prs++) {
            if (likely(!(prs->flags & JS_PROP_TMASK)))
                JS_FreeValueRT(rt, pr->u.value);
            else
                free_property(rt, pr, prs->flags);
        }
    }
    if (unlikely(!js_props_are_inside(p)))
        js_free_rt(rt, p->prop);
    js_free_shape(rt, sh);
    if (unlikely(p->first_weak_ref))
        reset_weak_ref(rt, &p->first_weak_ref);
    if (p->class_id == JS_CLASS_ARRAY) {
        js_array_finalizer(rt, JS_MKPTR(JS_TAG_OBJECT, p));
    } else if (p->class_id != JS_CLASS_OBJECT) {
        JSClassFinalizer *finalizer = rt->class_array[p->class_id].finalizer;
        if (finalizer)
            finalizer(rt, JS_MKPTR(JS_TAG_OBJECT, p));
    }
#ifndef NDEBUG
    p->class_id = 0;
    p->shape = NULL;
    p->prop = NULL;
#endif
    js_free_block(rt, p);
}

static void free_object(JSRuntime *rt, JSObject *p)
{
    int i;
    JSClassFinalizer *finalizer;
    JSShape *sh;
    JSShapeProperty *pr;

    p->free_mark = 1; /* used to tell the object is invalid when
                         freeing cycles */
    /* free all the fields */
    sh = p->shape;
    pr = get_shape_prop(sh);
    for(i = 0; i < sh->prop_count; i++) {
        if (likely(!(pr->flags & JS_PROP_TMASK)))
            JS_FreeValueRT(rt, p->prop[i].u.value);
        else
            free_property(rt, &p->prop[i], pr->flags);
        pr++;
    }
    if (!js_props_are_inside(p))
        js_free_rt(rt, p->prop);
    /* as an optimization we destroy the shape immediately without
       putting it in gc_zero_ref_count_list */
    js_free_shape(rt, sh);

    /* fail safe */
    p->shape = NULL;
    p->prop = NULL;

    if (unlikely(p->first_weak_ref)) {
        reset_weak_ref(rt, &p->first_weak_ref);
    }

    finalizer = rt->class_array[p->class_id].finalizer;
    if (finalizer)
        (*finalizer)(rt, JS_MKPTR(JS_TAG_OBJECT, p));

    /* fail safe */
    p->class_id = 0;
    p->u.opaque = NULL;
    p->u.func.var_refs = NULL;
    p->u.func.home_object = NULL;

    remove_gc_object(&p->header);
    if (rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES && JS_REF_COUNT(p) != 0) {
        list_add_tail(&p->header.link, &rt->gc_zero_ref_count_list);
    } else {
        js_free_rt(rt, p);
    }
}

static void free_gc_object(JSRuntime *rt, JSGCObjectHeader *gp)
{
    switch(JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        free_object(rt, (JSObject *)gp);
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
        free_function_bytecode(rt, (JSFunctionBytecode *)gp);
        break;
    default:
        abort();
    }
}

static void free_zero_refcount(JSRuntime *rt)
{
    struct list_head *el;
    JSGCObjectHeader *p;

    rt->gc_phase = JS_GC_PHASE_DECREF;
    for(;;) {
        el = rt->gc_zero_ref_count_list.next;
        if (el == &rt->gc_zero_ref_count_list)
            break;
        p = list_entry(el, JSGCObjectHeader, link);
        assert(JS_REF_COUNT(p) == 0);
        if (likely(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)) {
            js_leave_list(p);
            js_end_object(rt, (JSObject *)p);
        } else {
            free_gc_object(rt, p);
        }
    }
    rt->gc_phase = JS_GC_PHASE_NONE;
}

/// The first of several objects that die together. Those that go with it wait in the list.
static no_inline void js_free_first(JSRuntime *rt, JSObject *p)
{
    assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT);
    js_leave_list(&p->header);
    rt->gc_phase = JS_GC_PHASE_DECREF;
    js_end_object(rt, p);
    if (list_empty(&rt->gc_zero_ref_count_list))
        rt->gc_phase = JS_GC_PHASE_NONE;
    else
        free_zero_refcount(rt);
}

/* called with the ref_count of 'v' reaches zero. */
static no_inline void js_free_value_slow(JSRuntime *rt, JSValue v)
{
    uint32_t tag = JS_VALUE_GET_TAG(v);

#ifdef ENABLE_DUMPS // JS_DUMP_FREE
    if (check_dump_flag(rt, JS_DUMP_FREE)) {
        /* Prevent invalid object access during GC */
        if ((rt->gc_phase != JS_GC_PHASE_REMOVE_CYCLES)
        ||  (tag != JS_TAG_OBJECT && tag != JS_TAG_FUNCTION_BYTECODE)) {
            printf("Freeing ");
            if (tag == JS_TAG_OBJECT) {
                JS_DumpObject(rt, JS_VALUE_GET_OBJ(v));
            } else {
                JS_DumpValue(rt, v);
                printf("\n");
            }
        }
    }
#endif

    switch(tag) {
    case JS_TAG_STRING:
        js_free_string0(rt, JS_VALUE_GET_STRING(v));
        break;
    case JS_TAG_STRING_ROPE:
        {
            JSStringRope *p = JS_VALUE_GET_STRING_ROPE(v);
            JS_FreeValueRT(rt, p->left);
            JS_FreeValueRT(rt, p->right);
            js_free_rt(rt, p);
        }
        break;
    case JS_TAG_OBJECT:
    case JS_TAG_FUNCTION_BYTECODE:
        {
            JSGCObjectHeader *p = JS_VALUE_GET_PTR(v);
            if (unlikely(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION)) {
                js_async_function_free0(rt, (JSAsyncFunctionData *)p);
                break;
            }
            if (likely(rt->gc_phase == JS_GC_PHASE_NONE) && likely(tag == JS_TAG_OBJECT)) {
                js_free_first(rt, (JSObject *)p);
            } else if (rt->gc_phase != JS_GC_PHASE_REMOVE_CYCLES) {
                list_del(&p->link);
                list_add(&p->link, &rt->gc_zero_ref_count_list);
                if (rt->gc_phase == JS_GC_PHASE_NONE) {
                    free_zero_refcount(rt);
                }
            } else if (rt->collects_young && !JS_GC_IN_SET(p)) {
                list_del(&p->link);
                list_add(&p->link, &rt->left_by_young);
            }
        }
        break;
    case JS_TAG_MODULE:
        {
            // The module list of the context holds a reference, so the
            // last one can only go away after js_free_module_def() has
            // released the contents and unlinked the definition.
            JSModuleDef *m = JS_VALUE_GET_PTR(v);
            if (m->link.next != NULL)
                abort();
            js_free_rt(rt, m);
        }
        break;
    case JS_TAG_BIG_INT:
        {
            JSBigInt *p = JS_VALUE_GET_PTR(v);
            js_free_rt(rt, p);
        }
        break;
    case JS_TAG_SYMBOL:
        {
            JSAtomStruct *p = JS_VALUE_GET_PTR(v);
            JS_FreeAtomStruct(rt, p);
        }
        break;
    default:
        printf("js_free_value_rt: unknown tag=%d\n", tag);
        abort();
    }
}

/// The last count of a value is gone.
static no_inline void js_free_value_rt(JSRuntime *rt, JSValue v)
{
#ifndef ENABLE_DUMPS
    if (likely(JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)) {
        JSGCObjectHeader *p = JS_VALUE_GET_PTR(v);
        if (likely(rt->gc_phase == JS_GC_PHASE_NONE)) {
            js_free_first(rt, (JSObject *)p);
            return;
        }
        if (likely(rt->gc_phase == JS_GC_PHASE_DECREF)) {
            js_leave_list(p);
            list_add(&p->link, &rt->gc_zero_ref_count_list);
            return;
        }
    } else if (likely(JS_VALUE_GET_TAG(v) == JS_TAG_STRING)) {
        js_free_string0(rt, JS_VALUE_GET_STRING(v));
        return;
    }
#endif
    js_free_value_slow(rt, v);
}

void JS_FreeValueRT(JSRuntime *rt, JSValue v)
{
    if (JS_VALUE_HAS_REF_COUNT(v)) {
        void *p = JS_VALUE_GET_PTR(v);
        if (JS_REF_COUNT_DEC(p) <= 0) {
            js_free_value_rt(rt, v);
        }
    }
}

void JS_FreeValue(JSContext *ctx, JSValue v)
{
    JS_FreeValueRT(ctx->rt, v);
}

/* garbage collection */

static void add_gc_object(JSRuntime *rt, JSGCObjectHeader *h,
                          JSGCObjectTypeEnum type)
{
    JS_GC_MARK(h) = 0;
    JS_GC_AGE(h) = 0;
    JS_GC_IN_SET(h) = 0;
    JS_GC_TYPE(h) = type;
    list_add_tail(&h->link, &rt->gc_obj_list);
}

static void remove_gc_object(JSGCObjectHeader *h)
{
    list_del(&h->link);
}

/// Tells the collector who holds a symbol, if it is a key of a weak map.
static no_inline __attribute__((cold)) void js_mark_symbol(JSRuntime *rt, const JSString *symbol, JS_MarkFunc *mark_func)
{
    JSKeySymbol *key = js_key_symbol_of(symbol);

    if (!key)
        return;
    if (key->counted_in != rt->collections) {
        key->counted_in = rt->collections;
        JS_REF_COUNT(key) = JS_REF_COUNT(symbol);
    }
    mark_func(rt, &key->header);
}

/// A layout holds the names of its properties.
static no_inline __attribute__((cold)) void js_mark_names(JSRuntime *rt, JSShape *sh, JS_MarkFunc *mark_func)
{
    JSShapeProperty *prs = get_shape_prop(sh);

    for (int i = 0; i < sh->prop_count; i++) {
        JSAtom name = prs[i].atom;
        if (!__JS_AtomIsTaggedInt(name) && !__JS_AtomIsConst(name) && rt->atom_array[name]->atom_type == JS_ATOM_TYPE_SYMBOL)
            js_mark_symbol(rt, rt->atom_array[name], mark_func);
    }
}

_Static_assert(JS_TAG_OBJECT == -1 && JS_TAG_FUNCTION_BYTECODE == -2, "the two kinds that the collector walks have the highest tags");

/// `asks_symbols` is a constant: a collection in a runtime without a JSKeySymbol does not look at symbols at all.
static inline __attribute__((always_inline)) void js_mark_value(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func, bool asks_symbols)
{
    uint32_t tag = JS_VALUE_GET_TAG(val);

    if (tag >= (uint32_t)JS_TAG_FUNCTION_BYTECODE)
        mark_func(rt, JS_VALUE_GET_PTR(val));
    else if (asks_symbols && unlikely(tag == (uint32_t)JS_TAG_SYMBOL))
        js_mark_symbol(rt, JS_VALUE_GET_PTR(val), mark_func);
}

void JS_MarkValue(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    js_mark_value(rt, val, mark_func, true);
}

static void mark_weak_map_value(JSRuntime *rt, JSWeakRefRecord *first_weak_ref, JS_MarkFunc *mark_func) {
    JSWeakRefRecord *wr;
    JSMapRecord *mr;
    JSMapState *s;

    for (wr = first_weak_ref; wr != NULL; wr = wr->next_weak_ref) {
        if (wr->kind == JS_WEAK_REF_KIND_MAP) {
            mr = wr->u.map_record;
            s = mr->map;
            assert(s->is_weak);
            assert(!mr->empty); /* no iterator on WeakMap/WeakSet */
            WriteBarrier_mark(rt, &mr->value, mark_func);
        }
    }
}

static inline __attribute__((always_inline)) void js_mark_children(JSRuntime *rt, JSGCObjectHeader *gp,
                                                                   JS_MarkFunc *mark_func, bool asks_symbols)
{
    switch(JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        {
            JSObject *p = (JSObject *)gp;
            JSShapeProperty *prs;
            JSShape *sh;
            int i;
            sh = p->shape;
            mark_func(rt, &sh->header);
            /* mark all the fields */
            prs = get_shape_prop(sh);
            for(i = 0; i < sh->prop_count; i++) {
                JSProperty *pr = &p->prop[i];
                if (prs->atom != JS_ATOM_NULL) {
                    if (prs->flags & JS_PROP_TMASK) {
                        if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET) {
                            if (pr->u.getset.getter)
                                mark_func(rt, &pr->u.getset.getter->header);
                            if (pr->u.getset.setter)
                                mark_func(rt, &pr->u.getset.setter->header);
                        } else if ((prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF) {
                            if (pr->u.var_ref->is_detached ||
                                pr->u.var_ref->is_coro) {
                                /* Note: the tag does not matter
                                   provided it is a GC object */
                                mark_func(rt, &pr->u.var_ref->header);
                            }
                        } else if ((prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
                            js_autoinit_mark(rt, pr, mark_func);
                        }
                    } else {
                        js_mark_value(rt, pr->u.value, mark_func, asks_symbols);
                    }
                }
                prs++;
            }

            if (unlikely(p->first_weak_ref)) {
                mark_weak_map_value(rt, p->first_weak_ref, mark_func);
            }

            if (p->class_id != JS_CLASS_OBJECT) {
                JSClassGCMark *gc_mark;
                gc_mark = rt->class_array[p->class_id].gc_mark;
                if (gc_mark)
                    gc_mark(rt, JS_MKPTR(JS_TAG_OBJECT, p), mark_func);
            }
        }
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
        /* the template objects can be part of a cycle */
        {
            JSFunctionBytecode *b = (JSFunctionBytecode *)gp;
            int i;
            if (b->parts) {
                for (i = 1; i < b->parts->count; i++)
                    if (b->parts->list[i].code)
                        mark_func(rt, &b->parts->list[i].code->header);
                break;
            }
            if (b->second)
                mark_func(rt, &b->second->header);
            for(i = 0; i < b->cpool_count; i++) {
                js_mark_value(rt, b->cpool[i], mark_func, asks_symbols);
            }
#ifdef LOKMA_PLANS
            if (b->plans)
                p_mark(rt, b->plans, mark_func);
#endif
            if (b->realm)
                mark_func(rt, &b->realm->header);
        }
        break;
    case JS_GC_OBJ_TYPE_VAR_REF:
        {
            JSVarRef *var_ref = (JSVarRef *)gp;
            if (var_ref->is_detached) {
                /* the var_ref owns its value */
                js_mark_value(rt, var_ref->value, mark_func, asks_symbols);
            } else {
                // the coroutine marks the value
                assert(var_ref->is_coro);
                mark_func(rt, var_ref->stack_frame->cur_gc_obj);
            }
        }
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        {
            JSAsyncFunctionData *s = (JSAsyncFunctionData *)gp;
            if (s->is_active)
                async_func_mark(rt, &s->func_state, mark_func);
            js_mark_value(rt, s->resolving_funcs[0], mark_func, asks_symbols);
            js_mark_value(rt, s->resolving_funcs[1], mark_func, asks_symbols);
        }
        break;
    case JS_GC_OBJ_TYPE_SHAPE:
        {
            JSShape *sh = (JSShape *)gp;
            if (sh->proto != NULL) {
                mark_func(rt, &sh->proto->header);
            }
            if (asks_symbols)
                js_mark_names(rt, sh, mark_func);
        }
        break;
    case JS_GC_OBJ_TYPE_KEY_SYMBOL:
        mark_weak_map_value(rt, ((JSKeySymbol *)gp)->weak.next_weak_ref, mark_func);
        break;
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        {
            JSContext *ctx = (JSContext *)gp;
            JS_MarkContext(rt, ctx, mark_func);
        }
        break;
    default:
        abort();
    }
}

static no_inline void mark_children(JSRuntime *rt, JSGCObjectHeader *gp,
                                    JS_MarkFunc *mark_func)
{
    js_mark_children(rt, gp, mark_func, true);
}

/// For the loops of a collection of everything, where a call for each object costs a quarter of the instructions.
static inline __attribute__((always_inline)) void js_mark_children_fast(JSRuntime *rt, JSGCObjectHeader *gp,
                                                                        JS_MarkFunc *mark_func)
{
    if (likely(!rt->key_symbol_count))
        js_mark_children(rt, gp, mark_func, false);
    else
        mark_children(rt, gp, mark_func);
}

static void gc_decref_child(JSRuntime *rt, JSGCObjectHeader *p)
{
    assert(JS_REF_COUNT(p) > 0);
    JS_REF_COUNT_DEC(p);
    if (JS_REF_COUNT(p) == 0 && JS_GC_MARK(p) == 1) {
        list_del(&p->link);
        list_add_tail(&p->link, &rt->tmp_obj_list);
    }
}

static void gc_decref(JSRuntime *rt)
{
    struct list_head *el, *el1;
    JSGCObjectHeader *p;

    init_list_head(&rt->tmp_obj_list);
    rt->collections++;

    /* decrement the refcount of all the children of all the GC
       objects and move the GC objects with zero refcount to
       tmp_obj_list */
    list_for_each_safe(el, el1, &rt->gc_obj_list) {
        p = list_entry(el, JSGCObjectHeader, link);
        assert(JS_GC_MARK(p) == 0);
        js_mark_children_fast(rt, p, gc_decref_child);
        JS_GC_MARK(p) = 1;
        if (JS_REF_COUNT(p) == 0) {
            list_del(&p->link);
            list_add_tail(&p->link, &rt->tmp_obj_list);
        }
    }
}

static void gc_scan_incref_child(JSRuntime *rt, JSGCObjectHeader *p)
{
    JS_REF_COUNT_INC(p);
    if (JS_REF_COUNT(p) == 1) {
        /* ref_count was 0: remove from tmp_obj_list and add at the
           end of gc_obj_list */
        list_del(&p->link);
        list_add_tail(&p->link, &rt->gc_obj_list);
        JS_GC_MARK(p) = 0; /* reset the mark for the next GC call */
    }
}

static void gc_scan_incref_child2(JSRuntime *rt, JSGCObjectHeader *p)
{
    JS_REF_COUNT_INC(p);
}

static void gc_scan(JSRuntime *rt)
{
    struct list_head *el;
    JSGCObjectHeader *p;

    /* keep the objects with a refcount > 0 and their children. */
    list_for_each(el, &rt->gc_obj_list) {
        p = list_entry(el, JSGCObjectHeader, link);
        assert(JS_REF_COUNT(p) > 0);
        JS_GC_MARK(p) = 0; /* reset the mark for the next GC call */
        js_mark_children_fast(rt, p, gc_scan_incref_child);
    }

    /* restore the refcount of the objects to be deleted. */
    list_for_each(el, &rt->tmp_obj_list) {
        p = list_entry(el, JSGCObjectHeader, link);
        js_mark_children_fast(rt, p, gc_scan_incref_child2);
    }
}

/// Puts all of `from` behind the last one of `to`.
static void list_move_all(struct list_head *from, struct list_head *to)
{
    if (list_empty(from))
        return;
    from->next->prev = to->prev;
    to->prev->next = from->next;
    from->prev->next = to;
    to->prev = from->prev;
    init_list_head(from);
}

static void gc_free_cycles(JSRuntime *rt)
{
    struct list_head *el, *el1;
    JSGCObjectHeader *p;
#ifdef ENABLE_DUMPS // JS_DUMP_GC_FREE
    bool header_done = false;
#endif

    rt->gc_phase = JS_GC_PHASE_REMOVE_CYCLES;

    for(;;) {
        el = rt->tmp_obj_list.next;
        if (el == &rt->tmp_obj_list)
            break;
        p = list_entry(el, JSGCObjectHeader, link);
        /* Only need to free the GC object associated with JS
           values. The rest will be automatically removed because they
           must be referenced by them. */
        switch(JS_GC_TYPE(p)) {
        case JS_GC_OBJ_TYPE_JS_OBJECT:
        case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
#ifdef ENABLE_DUMPS // JS_DUMP_GC_FREE
            if (check_dump_flag(rt, JS_DUMP_GC_FREE)) {
                if (!header_done) {
                    printf("Freeing cycles:\n");
                    JS_DumpObjectHeader(rt);
                    header_done = true;
                }
                JS_DumpGCObject(rt, p);
            }
#endif
            free_gc_object(rt, p);
            break;
        case JS_GC_OBJ_TYPE_KEY_SYMBOL:
            js_end_key_symbol(rt, (JSKeySymbol *)p);
            break;
        default:
            list_del(&p->link);
            list_add_tail(&p->link, &rt->gc_zero_ref_count_list);
            break;
        }
    }
    rt->gc_phase = JS_GC_PHASE_NONE;

    list_for_each_safe(el, el1, &rt->gc_zero_ref_count_list) {
        p = list_entry(el, JSGCObjectHeader, link);
        assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT ||
               JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
        js_free_rt(rt, p);
    }

    init_list_head(&rt->gc_zero_ref_count_list);
}

static void js_plan_young(JSRuntime *rt)
{
    if (rt->collection_waits)
        rt->young_threshold = 0;
    else
        rt->young_threshold = rt->malloc_gc_threshold == SIZE_MAX ? SIZE_MAX : rt->malloc_state.malloc_size + (rt->young_rest ? JS_YOUNG_STEP : rt->young_step);
}

static void young_decref_child(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_GC_IN_SET(p))
        gc_decref_child(rt, p);
}

static void young_incref_child(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_GC_IN_SET(p))
        gc_scan_incref_child(rt, p);
}

static void young_incref_child2(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_GC_IN_SET(p))
        gc_scan_incref_child2(rt, p);
}

/// Frees the cycles among the objects that were made lately, which are the end of `gc_obj_list`. The passes are those of
/// JS_RunGC(), but nobody asks older objects what they refer to: such a reference stays in the count, so what it leads to
/// counts as held from outside. `gc_age` is the number of small collections that an object has survived, up to JS_GC_OLD,
/// `gc_in_set` marks the objects that the running one looks at. At its end those that have become old stand before the others.
/// Says whether a quarter of them was garbage.
static no_inline bool js_collect_young(JSRuntime *rt)
{
    struct list_head *el, *el1, *first, set, younger;
    JSGCObjectHeader *p;
    size_t looked = 0, kept = 0;

    js_note_change(rt);
    if (rt->gc_phase != JS_GC_PHASE_NONE)
        return true;
    init_list_head(&set);
    init_list_head(&younger);
    init_list_head(&rt->tmp_obj_list);
    rt->collections++;
    for (el = rt->gc_obj_list.prev; el != &rt->gc_obj_list; el = el1) {
        el1 = el->prev;
        p = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_AGE(p) >= JS_GC_OLD)
            break;
        JS_GC_IN_SET(p) = 1;
        looked++;
        list_del(el);
        list_add(el, &set);
    }

    list_for_each_safe(el, el1, &set) {
        p = list_entry(el, JSGCObjectHeader, link);
        mark_children(rt, p, young_decref_child);
        JS_GC_MARK(p) = 1;
        if (JS_REF_COUNT(p) == 0) {
            list_del(&p->link);
            list_add_tail(&p->link, &rt->tmp_obj_list);
        }
    }

    first = list_empty(&set) ? &rt->gc_obj_list : set.next;
    list_move_all(&set, &rt->gc_obj_list);
    for (el = first; el != &rt->gc_obj_list; el = el->next) {
        p = list_entry(el, JSGCObjectHeader, link);
        JS_GC_MARK(p) = 0;
        mark_children(rt, p, young_incref_child);
    }
    list_for_each(el, &rt->tmp_obj_list) {
        p = list_entry(el, JSGCObjectHeader, link);
        mark_children(rt, p, young_incref_child2);
    }

    for (el = first; el != &rt->gc_obj_list; el = el1) {
        el1 = el->next;
        p = list_entry(el, JSGCObjectHeader, link);
        JS_GC_IN_SET(p) = 0;
        kept++;
        if (++JS_GC_AGE(p) < JS_GC_OLD) {
            list_del(el);
            list_add_tail(el, &younger);
        }
    }
    list_move_all(&younger, &rt->gc_obj_list);

    rt->collects_young = true;
    gc_free_cycles(rt);
    rt->collects_young = false;
    if (!list_empty(&rt->left_by_young)) {
        list_move_all(&rt->left_by_young, &rt->gc_zero_ref_count_list);
        free_zero_refcount(rt);
    }
    js_flush_block_caches(rt);
    js_plan_young(rt);
    return (looked - kept) * 4 >= looked;
}

/// While something is being freed, which is when a finalizer asks, whoever lets go of it may still point to it. Then the collection waits.
void JS_RunGC(JSRuntime *rt)
{
    js_note_change(rt);
    if (rt->gc_phase != JS_GC_PHASE_NONE) {
        rt->collection_waits = true;
        js_plan_young(rt);
        return;
    }
    rt->collection_waits = false;
    if (rt->young_rest)
        rt->young_rest--;
    rt->forgotten = 0;
    rt->forgets = true;
    js_drop_kept_shapes(rt);
    rt->forgets = false;
#ifdef LOKMA_PLANS
    p_forget_unused(rt);
#endif
    /* decrement the reference of the children of each object. mark =
       1 after this pass. */
    gc_decref(rt);

    /* keep the GC objects with a non zero refcount and their childs */
    gc_scan(rt);

    /* free the GC objects in a cycle */
    gc_free_cycles(rt);
    js_flush_block_caches(rt);
    js_plan_young(rt);
}

/* Return false if not an object or if the object has already been
   freed (zombie objects are visible in finalizers when freeing
   cycles). */
bool JS_IsLiveObject(JSRuntime *rt, JSValueConst obj)
{
    JSObject *p;
    if (!JS_IsObject(obj))
        return false;
    p = JS_VALUE_GET_OBJ(obj);
    return !p->free_mark;
}

/* Compute memory used by various object types */
/* XXX: poor man's approach to handling multiply referenced objects */
typedef struct JSMemoryUsage_helper {
    double memory_used_count;
    double str_count;
    double str_size;
    int64_t js_func_count;
    double js_func_size;
    int64_t js_func_code_size;
    int64_t js_func_pc2line_count;
    int64_t js_func_pc2line_size;
} JSMemoryUsage_helper;

static void compute_value_size(JSValue val, JSMemoryUsage_helper *hp);

static void compute_jsstring_size(JSString *str, JSMemoryUsage_helper *hp)
{
    if (!str->atom_type) {  /* atoms are handled separately */
        double s_ref_count = JS_REF_COUNT(str);
        hp->str_count += 1 / s_ref_count;
        hp->str_size += ((sizeof(*str) + (str->len << str->is_wide_char) +
                          1 - str->is_wide_char) / s_ref_count);
    }
}

static void compute_bytecode_size(JSFunctionBytecode *b, JSMemoryUsage_helper *hp)
{
    int memory_used_count, js_func_size, i;

    memory_used_count = 0;
    js_func_size = sizeof(*b);
    if (b->parts) {
        hp->js_func_code_size += b->byte_code_len;
        hp->js_func_size += js_func_size + b->cpool_count * sizeof(*b->cpool) + js_parts_size(b->parts);
        hp->memory_used_count += 2;
        return;
    }
    if (b->vardefs) {
        js_func_size += (b->arg_count + b->var_count) * sizeof(*b->vardefs);
    }
    if (b->cpool) {
        js_func_size += b->cpool_count * sizeof(*b->cpool);
        for (i = 0; i < b->cpool_count; i++) {
            JSValue val = b->cpool[i];
            compute_value_size(val, hp);
        }
    }
    if (b->closure_var) {
        js_func_size += b->closure_var_count * sizeof(*b->closure_var);
    }
    if (!b->read_only_bytecode && b->byte_code_buf && !js_is_unread(b)) {
        hp->js_func_code_size += b->byte_code_len;
    }
    memory_used_count += 1 + (b->in_image && !js_is_unread(b));
    if (b->text && !b->has_place && js_text_is_own(b->text))
        js_func_size += (b->text->len + 1) / b->text->ref_count;
    if (js_pc2line_len(b) && !b->in_image) {
        memory_used_count++;
        hp->js_func_pc2line_count += 1;
        hp->js_func_pc2line_size += js_pc2line_len(b) + b->ranges_len;
    }
    hp->js_func_size += js_func_size;
    hp->js_func_count += 1;
    hp->memory_used_count += memory_used_count;
}

static void compute_value_size(JSValue val, JSMemoryUsage_helper *hp)
{
    switch(JS_VALUE_GET_TAG(val)) {
    case JS_TAG_STRING:
        compute_jsstring_size(JS_VALUE_GET_STRING(val), hp);
        break;
    case JS_TAG_BIG_INT:
        /* should track JSBigInt usage */
        break;
    }
}

void JS_ComputeMemoryUsage(JSRuntime *rt, JSMemoryUsage *s)
{
    struct list_head *el, *el1;
    int i;
    JSMemoryUsage_helper mem = { 0 }, *hp = &mem;

    memset(s, 0, sizeof(*s));
    s->malloc_count = rt->malloc_state.malloc_count;
    s->malloc_size = rt->malloc_state.malloc_size;
    s->malloc_limit = rt->malloc_state.malloc_limit;

    s->memory_used_count = 2; /* rt + rt->class_array */
    s->memory_used_size = sizeof(JSRuntime) + sizeof(JSClass) * rt->class_count;

    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        JSShape *sh = ctx->array_shape;
        s->memory_used_count += 2; /* ctx + ctx->class_proto */
        s->memory_used_size += sizeof(JSContext) +
            sizeof(JSValue) * rt->class_count;
        s->binary_object_count += ctx->binary_object_count;
        s->binary_object_size += ctx->binary_object_size;

        /* the hashed shapes are counted separately */
        if (sh && !sh->is_hashed) {
            int hash_size = sh->prop_hash_mask + 1;
            s->shape_count++;
            s->shape_size += get_shape_size(hash_size, sh->prop_size);
        }
        list_for_each(el1, &ctx->loaded_modules) {
            JSModuleDef *m = list_entry(el1, JSModuleDef, link);
            s->memory_used_count += 1;
            s->memory_used_size += sizeof(*m);
            if (m->req_module_entries) {
                s->memory_used_count += 1;
                s->memory_used_size += m->req_module_entries_count * sizeof(*m->req_module_entries);
            }
            if (m->export_entries) {
                s->memory_used_count += 1;
                s->memory_used_size += m->export_entries_count * sizeof(*m->export_entries);
                for (i = 0; i < m->export_entries_count; i++) {
                    JSExportEntry *me = &m->export_entries[i];
                    if (me->export_type == JS_EXPORT_TYPE_LOCAL && me->u.local.var_ref) {
                        /* potential multiple count */
                        s->memory_used_count += 1;
                        compute_value_size(me->u.local.var_ref->value, hp);
                    }
                }
            }
            if (m->star_export_entries) {
                s->memory_used_count += 1;
                s->memory_used_size += m->star_export_entries_count * sizeof(*m->star_export_entries);
            }
            if (m->import_entries) {
                s->memory_used_count += 1;
                s->memory_used_size += m->import_entries_count * sizeof(*m->import_entries);
            }
            compute_value_size(WriteBarrier_get(&m->module_ns), hp);
            compute_value_size(WriteBarrier_get(&m->func_obj), hp);
        }
    }

    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
        JSObject *p;
        JSShape *sh;
        JSShapeProperty *prs;

        /* XXX: could count the other GC object types too */
        if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE) {
            compute_bytecode_size((JSFunctionBytecode *)gp, hp);
            continue;
        } else if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT) {
            continue;
        }
        p = (JSObject *)gp;
        sh = p->shape;
        s->obj_count++;
        if (p->prop) {
            s->memory_used_count += !js_props_are_inside(p);
            s->prop_size += sh->prop_size * sizeof(*p->prop);
            s->prop_count += sh->prop_count;
            prs = get_shape_prop(sh);
            for(i = 0; i < sh->prop_count; i++) {
                JSProperty *pr = &p->prop[i];
                if (prs->atom != JS_ATOM_NULL && !(prs->flags & JS_PROP_TMASK)) {
                    compute_value_size(pr->u.value, hp);
                }
                prs++;
            }
        }
        /* the hashed shapes are counted separately */
        if (!sh->is_hashed) {
            int hash_size = sh->prop_hash_mask + 1;
            s->shape_count++;
            s->shape_size += get_shape_size(hash_size, sh->prop_size);
        }

        switch(p->class_id) {
        case JS_CLASS_ARRAY:             /* u.array | length */
        case JS_CLASS_ARGUMENTS:         /* u.array | length */
            s->array_count++;
            if (p->fast_array) {
                s->fast_array_count++;
                if (p->u.array.u.values) {
                    s->memory_used_count++;
                    s->memory_used_size += p->u.array.count *
                        sizeof(*p->u.array.u.values);
                    s->fast_array_elements += p->u.array.count;
                    for (i = 0; i < p->u.array.count; i++) {
                        compute_value_size(p->u.array.u.values[i], hp);
                    }
                }
            }
            break;
        case JS_CLASS_ERROR:             /* u.object_data */
        case JS_CLASS_NUMBER:            /* u.object_data */
        case JS_CLASS_STRING:            /* u.object_data */
        case JS_CLASS_BOOLEAN:           /* u.object_data */
        case JS_CLASS_SYMBOL:            /* u.object_data */
        case JS_CLASS_DATE:              /* u.object_data */
        case JS_CLASS_BIG_INT:           /* u.object_data */
            compute_value_size(WriteBarrier_get(&p->u.object_data), hp);
            break;
        case JS_CLASS_C_FUNCTION:        /* u.cfunc */
            s->c_func_count++;
            break;
        case JS_CLASS_BYTECODE_FUNCTION: /* u.func */
            {
                JSFunctionBytecode *b = p->u.func.function_bytecode;
                JSVarRef **var_refs = p->u.func.var_refs;
                /* home_object: object will be accounted for in list scan */
                if (var_refs) {
                    s->memory_used_count += !p->var_refs_inside;
                    s->js_func_size += b->closure_var_count * sizeof(*var_refs);
                    for (i = 0; i < b->closure_var_count; i++) {
                        if (var_refs[i]) {
                            double ref_count = JS_REF_COUNT(var_refs[i]);
                            s->memory_used_count += 1 / ref_count;
                            s->js_func_size += sizeof(*var_refs[i]) / ref_count;
                            /* handle non object closed values */
                            if (var_refs[i]->pvalue == &var_refs[i]->value) {
                                /* potential multiple count */
                                compute_value_size(var_refs[i]->value, hp);
                            }
                        }
                    }
                }
            }
            break;
        case JS_CLASS_BOUND_FUNCTION:    /* u.bound_function */
            {
                JSBoundFunction *bf = p->u.bound_function;
                /* func_obj and this_val are objects */
                for (i = 0; i < bf->argc; i++) {
                    compute_value_size(WriteBarrier_get(&bf->argv[i]), hp);
                }
                s->memory_used_count += 1;
                s->memory_used_size += sizeof(*bf) + bf->argc * sizeof(*bf->argv);
            }
            break;
        case JS_CLASS_C_FUNCTION_DATA:   /* u.c_function_data_record */
            {
                JSCFunctionDataRecord *fd = p->u.c_function_data_record;
                if (fd) {
                    for (i = 0; i < fd->data_len; i++) {
                        compute_value_size(WriteBarrier_get(&fd->data[i]), hp);
                    }
                    s->memory_used_count += 1;
                    s->memory_used_size += sizeof(*fd) + fd->data_len * js_capture_stride(fd->data_len);
                }
            }
            break;
        case JS_CLASS_C_CLOSURE:   /* u.c_closure_record */
            {
                JSCClosureRecord *c = p->u.c_closure_record;
                if (c) {
                    s->memory_used_count += 1;
                    s->memory_used_size += sizeof(*c);
                }
            }
            break;
        case JS_CLASS_REGEXP:            /* u.regexp */
            compute_jsstring_size(p->u.regexp.pattern, hp);
            compute_jsstring_size(p->u.regexp.bytecode, hp);
            break;

        case JS_CLASS_FOR_IN_ITERATOR:   /* u.for_in_iterator */
            {
                JSForInIterator *it = p->u.for_in_iterator;
                if (it) {
                    compute_value_size(it->obj, hp);
                    s->memory_used_count += 1;
                    s->memory_used_size += sizeof(*it);
                }
            }
            break;
        case JS_CLASS_ARRAY_BUFFER:      /* u.array_buffer */
        case JS_CLASS_SHARED_ARRAY_BUFFER: /* u.array_buffer */
            {
                JSArrayBuffer *abuf = p->u.array_buffer;
                if (abuf) {
                    s->memory_used_count += 1;
                    s->memory_used_size += sizeof(*abuf);
                    if (abuf->data) {
                        s->memory_used_count += 1;
                        s->memory_used_size += abuf->byte_length;
                    }
                }
            }
            break;
        case JS_CLASS_PROMISE:
            break;
        case JS_CLASS_PROMISE_RESOLVE_FUNCTION:
        case JS_CLASS_PROMISE_REJECT_FUNCTION:
            {
                JSPromiseFunctionData *both = p->u.promise_function_data;
                if (both && (p->class_id == JS_CLASS_PROMISE_RESOLVE_FUNCTION || both->ref_count == 1)) {
                    s->memory_used_count += 1;
                    s->memory_used_size += sizeof(*both);
                }
            }
            break;
        case JS_CLASS_GENERATOR:         /* u.generator_data */
        case JS_CLASS_UINT8C_ARRAY:      /* u.typed_array / u.array */
        case JS_CLASS_INT8_ARRAY:        /* u.typed_array / u.array */
        case JS_CLASS_UINT8_ARRAY:       /* u.typed_array / u.array */
        case JS_CLASS_INT16_ARRAY:       /* u.typed_array / u.array */
        case JS_CLASS_UINT16_ARRAY:      /* u.typed_array / u.array */
        case JS_CLASS_INT32_ARRAY:       /* u.typed_array / u.array */
        case JS_CLASS_UINT32_ARRAY:      /* u.typed_array / u.array */
        case JS_CLASS_BIG_INT64_ARRAY:   /* u.typed_array / u.array */
        case JS_CLASS_BIG_UINT64_ARRAY:  /* u.typed_array / u.array */
        case JS_CLASS_FLOAT16_ARRAY:     /* u.typed_array / u.array */
        case JS_CLASS_FLOAT32_ARRAY:     /* u.typed_array / u.array */
        case JS_CLASS_FLOAT64_ARRAY:     /* u.typed_array / u.array */
        case JS_CLASS_DATAVIEW:          /* u.typed_array */
        case JS_CLASS_MAP:               /* u.map_state */
        case JS_CLASS_SET:               /* u.map_state */
        case JS_CLASS_WEAKMAP:           /* u.map_state */
        case JS_CLASS_WEAKSET:           /* u.map_state */
        case JS_CLASS_MAP_ITERATOR:      /* u.map_iterator_data */
        case JS_CLASS_SET_ITERATOR:      /* u.map_iterator_data */
        case JS_CLASS_ARRAY_ITERATOR:    /* u.array_iterator_data */
        case JS_CLASS_STRING_ITERATOR:   /* u.array_iterator_data */
        case JS_CLASS_PROXY:             /* u.proxy_data */
        case JS_CLASS_ASYNC_FUNCTION_RESOLVE:    /* u.async_function_data */
        case JS_CLASS_ASYNC_FUNCTION_REJECT:     /* u.async_function_data */
        case JS_CLASS_ASYNC_FROM_SYNC_ITERATOR:  /* u.async_from_sync_iterator_data */
        case JS_CLASS_ASYNC_GENERATOR:   /* u.async_generator_data */
            /* TODO */
        default:
            /* XXX: class definition should have an opaque block size */
            if (p->u.opaque) {
                s->memory_used_count += 1;
            }
            break;
        }
    }
    s->obj_size += s->obj_count * sizeof(JSObject);

    /* hashed shapes */
    s->memory_used_count++; /* rt->shape_hash */
    s->memory_used_size += sizeof(rt->shape_hash[0]) * rt->shape_hash_size;
    for(i = 0; i < rt->shape_hash_size; i++) {
        JSShape *sh;
        for(sh = rt->shape_hash[i]; sh != NULL; sh = sh->shape_hash_next) {
            int hash_size = sh->prop_hash_mask + 1;
            s->shape_count++;
            s->shape_size += get_shape_size(hash_size, sh->prop_size);
        }
    }

    /* atoms */
    s->memory_used_count += 2; /* rt->atom_array, rt->atom_hash */
    s->atom_count = rt->atom_count;
    s->atom_size = sizeof(rt->atom_array[0]) * rt->atom_size +
        sizeof(rt->atom_hash[0]) * rt->atom_hash_size;
    for(i = 0; i < rt->atom_size; i++) {
        JSAtomStruct *p = rt->atom_array[i];
#ifdef LOKMA_SHARES_NAMES
        if (js_atom_is_shared(rt, i))
            continue;
#endif
        if (!atom_is_free(p)) {
            s->atom_size += (sizeof(*p) + (p->len << p->is_wide_char) +
                             1 - p->is_wide_char);
        }
    }
    s->str_count = round(mem.str_count);
    s->str_size = round(mem.str_size);
    s->js_func_count = mem.js_func_count;
    s->js_func_size = round(mem.js_func_size);
    s->js_func_code_size = mem.js_func_code_size;
    s->js_func_pc2line_count = mem.js_func_pc2line_count;
    s->js_func_pc2line_size = mem.js_func_pc2line_size;
    s->memory_used_count += round(mem.memory_used_count) +
        s->atom_count + s->str_count +
        s->obj_count + s->shape_count +
        s->js_func_count + s->js_func_pc2line_count;
    s->memory_used_size += s->atom_size + s->str_size +
        s->obj_size + s->prop_size + s->shape_size +
        s->js_func_size + s->js_func_code_size + s->js_func_pc2line_size;
}

void JS_DumpMemoryUsage(FILE *fp, const JSMemoryUsage *s, JSRuntime *rt)
{
    fprintf(fp, "QuickJS-ng memory usage -- %s version, %d-bit, malloc limit: %"PRId64"\n\n",
        JS_GetVersion(), (int)sizeof(void *) * 8, s->malloc_limit);
    if (rt) {
        static const struct {
            const char *name;
            size_t size;
        } object_types[] = {
            { "JSRuntime", sizeof(JSRuntime) },
            { "JSContext", sizeof(JSContext) },
            { "JSObject", sizeof(JSObject) },
            { "JSString", sizeof(JSString) },
            { "JSFunctionBytecode", sizeof(JSFunctionBytecode) },
        };
        int i, usage_size_ok = 0;
        for(i = 0; i < countof(object_types); i++) {
            unsigned int size = object_types[i].size;
            void *p = js_malloc_rt(rt, size);
            if (p) {
                unsigned int size1 = js_malloc_usable_size_rt(rt, p);
                if (size1 >= size) {
                    usage_size_ok = 1;
                    fprintf(fp, "  %3u + %-2u  %s\n",
                            size, size1 - size, object_types[i].name);
                }
                js_free_rt(rt, p);
            }
        }
        if (!usage_size_ok) {
            fprintf(fp, "  malloc_usable_size unavailable\n");
        }
        {
            int obj_classes[JS_CLASS_INIT_COUNT + 1] = { 0 };
            int class_id;
            struct list_head *el;
            list_for_each(el, &rt->gc_obj_list) {
                JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
                JSObject *p;
                if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT) {
                    p = (JSObject *)gp;
                    obj_classes[min_uint32(p->class_id, JS_CLASS_INIT_COUNT)]++;
                }
            }
            fprintf(fp, "\n" "JSObject classes\n");
            if (obj_classes[0])
                fprintf(fp, "  %5d  %2.0d %s\n", obj_classes[0], 0, "none");
            for (class_id = 1; class_id < JS_CLASS_INIT_COUNT; class_id++) {
                if (obj_classes[class_id] && class_id < rt->class_count) {
                    char buf[ATOM_GET_STR_BUF_SIZE];
                    fprintf(fp, "  %5d  %2.0d %s\n", obj_classes[class_id], class_id,
                            JS_AtomGetStrRT(rt, buf, sizeof(buf), rt->class_array[class_id].class_name));
                }
            }
            if (obj_classes[JS_CLASS_INIT_COUNT])
                fprintf(fp, "  %5d  %2.0d %s\n", obj_classes[JS_CLASS_INIT_COUNT], 0, "other");
        }
        fprintf(fp, "\n");
    }
    fprintf(fp, "%-20s %8s %8s\n", "NAME", "COUNT", "SIZE");

    if (s->malloc_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per block)\n",
                "memory allocated", s->malloc_count, s->malloc_size,
                (double)s->malloc_size / s->malloc_count);
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%d overhead, %0.1f average slack)\n",
                "memory used", s->memory_used_count, s->memory_used_size,
                MALLOC_OVERHEAD, ((double)(s->malloc_size - s->memory_used_size) /
                                  s->memory_used_count));
    }
    if (s->atom_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per atom)\n",
                "atoms", s->atom_count, s->atom_size,
                (double)s->atom_size / s->atom_count);
    }
    if (s->str_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per string)\n",
                "strings", s->str_count, s->str_size,
                (double)s->str_size / s->str_count);
    }
    if (s->obj_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per object)\n",
                "objects", s->obj_count, s->obj_size,
                (double)s->obj_size / s->obj_count);
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per object)\n",
                "  properties", s->prop_count, s->prop_size,
                (double)s->prop_count / s->obj_count);
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per shape)\n",
                "  shapes", s->shape_count, s->shape_size,
                (double)s->shape_size / s->shape_count);
    }
    if (s->js_func_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"\n",
                "bytecode functions", s->js_func_count, s->js_func_size);
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per function)\n",
                "  bytecode", s->js_func_count, s->js_func_code_size,
                (double)s->js_func_code_size / s->js_func_count);
        if (s->js_func_pc2line_count) {
            fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per function)\n",
                    "  pc2line", s->js_func_pc2line_count,
                    s->js_func_pc2line_size,
                    (double)s->js_func_pc2line_size / s->js_func_pc2line_count);
        }
    }
    if (s->c_func_count) {
        fprintf(fp, "%-20s %8"PRId64"\n", "C functions", s->c_func_count);
    }
    if (s->array_count) {
        fprintf(fp, "%-20s %8"PRId64"\n", "arrays", s->array_count);
        if (s->fast_array_count) {
            fprintf(fp, "%-20s %8"PRId64"\n", "  fast arrays", s->fast_array_count);
            fprintf(fp, "%-20s %8"PRId64" %8"PRId64"  (%0.1f per fast array)\n",
                    "  elements", s->fast_array_elements,
                    s->fast_array_elements * (int)sizeof(JSValue),
                    (double)s->fast_array_elements / s->fast_array_count);
        }
    }
    if (s->binary_object_count) {
        fprintf(fp, "%-20s %8"PRId64" %8"PRId64"\n",
                "binary objects", s->binary_object_count, s->binary_object_size);
    }
}

