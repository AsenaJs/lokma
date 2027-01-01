void JS_SetRuntimeInfo(JSRuntime *rt, const char *s)
{
    if (rt)
        rt->rt_info = s;
}

void JS_FreeRuntime(JSRuntime *rt)
{
    for (int counted = 0; counted < rt->counted_count; counted++)
        js_free_counted_script(rt, rt->counted[counted]);
    js_free_rt(rt, rt->counted);
    rt->counted = NULL;
    rt->counted_count = rt->counted_size = 0;
    struct list_head *el, *el1;
    bool leak = false;
    int i;

    rt->in_free = true;
    js_forget_self_held(rt);
#ifdef LOKMA_PLANS
    p_close(rt);
#endif
    t2_forget(rt, false);
    js_free_rt(rt, rt->t2_lookups);
    rt->t2_lookups = NULL;
    js_free_rt(rt, rt->t2_look_state);
    rt->t2_look_state = NULL;
    JS_FreeValueRT(rt, rt->current_exception);
    JS_FreeValueRT(rt, rt->exception_async_context);
    rt->exception_async_context = JS_UNDEFINED;

    list_for_each_safe(el, el1, &rt->job_list) {
        JSJobEntry *e = list_entry(el, JSJobEntry, link);
        JSContext *of_job = e->ctx;
        list_del(&e->link);
        js_free_job(rt, e);
        JS_FreeContext(of_job);
    }
    init_list_head(&rt->job_list);
    JS_SetAsyncContext(rt, JS_UNDEFINED);

    JS_RunGC(rt);

#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    /* leaking objects */
    if (check_dump_flag(rt, JS_DUMP_LEAKS)) {
        bool header_done;
        JSGCObjectHeader *p;
        int count;

        /* remove the internal refcounts to display only the object
           referenced externally */
        list_for_each(el, &rt->gc_obj_list) {
            p = list_entry(el, JSGCObjectHeader, link);
            JS_GC_MARK(p) = 0;
        }
        gc_decref(rt);

        header_done = false;
        list_for_each(el, &rt->gc_obj_list) {
            p = list_entry(el, JSGCObjectHeader, link);
            if (JS_REF_COUNT(p) != 0) {
                if (!header_done) {
                    printf("Object leaks:\n");
                    JS_DumpObjectHeader(rt);
                    header_done = true;
                }
                JS_DumpGCObject(rt, p);
                leak = true;
            }
        }

        count = 0;
        list_for_each(el, &rt->gc_obj_list) {
            p = list_entry(el, JSGCObjectHeader, link);
            if (JS_REF_COUNT(p) == 0) {
                count++;
            }
        }
        if (count != 0)
            printf("Secondary object leaks: %d\n", count);
    }
#endif

    assert(list_empty(&rt->gc_obj_list));
#ifdef LOKMA_PLANS
    js_free_rt(rt, rt->plans);
#endif
    assert(rt->var_refs_held == 0);

    /* free the classes */
    for(i = 0; i < rt->class_count; i++) {
        JSClass *cl = &rt->class_array[i];
        if (cl->class_id != 0) {
            JS_FreeAtomRT(rt, cl->class_name);
        }
    }
    js_free_rt(rt, rt->class_array);
    js_free_rt(rt, rt->shape_history);
    while (rt->image_count > 0)
        JS_FreeCodeImage(rt->images[--rt->image_count]);
    js_free_rt(rt, rt->images);
    j2_close(rt);
    t2_close(rt);
#ifdef LOKMA_JSVALUE64
    if (rt->symbol_descriptions) {
        for (i = 0; i < JS_ATOM_END - JS_ATOM_Symbol_toPrimitive; i++) {
            if (rt->symbol_descriptions[i])
                js_free_string(rt, rt->symbol_descriptions[i]);
        }
        js_free_rt(rt, rt->symbol_descriptions);
    }
#endif

#ifdef ENABLE_DUMPS // JS_DUMP_ATOM_LEAKS
    /* only the atoms defined in JS_InitAtoms() should be left */
    if (check_dump_flag(rt, JS_DUMP_ATOM_LEAKS)) {
        bool header_done = false;

        for(i = 0; i < rt->atom_size; i++) {
            JSAtomStruct *p = rt->atom_array[i];
            if (!atom_is_free(p) /* && p->str*/) {
                if (i >= JS_ATOM_END || JS_REF_COUNT(p) != 1) {
                    if (!header_done) {
                        header_done = true;
                        if (rt->rt_info) {
                            printf("%s:1: atom leakage:", rt->rt_info);
                        } else {
                            printf("Atom leaks:\n"
                                   "    %6s %6s %s\n",
                                   "ID", "REFCNT", "NAME");
                        }
                    }
                    if (rt->rt_info) {
                        printf(" ");
                    } else {
                        printf("    %6u %6u ", i, JS_REF_COUNT(p));
                    }
                    switch (p->atom_type) {
                    case JS_ATOM_TYPE_STRING:
                        JS_DumpString(rt, p);
                        break;
                    case JS_ATOM_TYPE_GLOBAL_SYMBOL:
                        printf("Symbol.for(");
                        JS_DumpString(rt, p);
                        printf(")");
                        break;
                    case JS_ATOM_TYPE_SYMBOL:
                        if (p->hash == JS_ATOM_HASH_SYMBOL) {
                            printf("Symbol(");
                            JS_DumpString(rt, p);
                            printf(")");
                        } else {
                            printf("Private(");
                            JS_DumpString(rt, p);
                            printf(")");
                        }
                        break;
                    }
                    if (rt->rt_info) {
                        printf(":%u", JS_REF_COUNT(p));
                    } else {
                        printf("\n");
                    }
                    leak = true;
                }
            }
        }
        if (rt->rt_info && header_done)
            printf("\n");
    }
#endif

    /* free the atoms */
    for(i = 0; i < rt->atom_size; i++) {
        JSAtomStruct *p = rt->atom_array[i];
#ifdef LOKMA_SHARES_NAMES
        if (rt->shared_names && i && i < JS_ATOM_END) {
            if (!js_atom_is_shared(rt, i)) {
#ifdef ENABLE_DUMPS
                list_del(&p->link);
#endif
                rt->malloc_state.malloc_size -= js_own_name_excess(js_rc(p), p->len);
                (free)(js_rc(p));
            }
            continue;
        }
#endif
        if (!atom_is_free(p)) {
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
            list_del(&p->link);
#endif
            js_free_rt(rt, p);
        }
    }
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names)
        rt->malloc_state.malloc_size -= rt->shared_names->held_back;
#endif
    js_free_rt(rt, rt->atom_array);
    js_free_rt(rt, rt->atom_hash);
    js_free_rt(rt, rt->shape_hash);
#ifdef LOKMA_WASM
    js_free_wasm_state(rt);
#endif
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    if (check_dump_flag(rt, JS_DUMP_LEAKS) && !list_empty(&rt->string_list)) {
        if (rt->rt_info) {
            printf("%s:1: string leakage:", rt->rt_info);
        } else {
            printf("String leaks:\n"
                   "    %6s %s\n",
                   "REFCNT", "VALUE");
        }
        list_for_each_safe(el, el1, &rt->string_list) {
            JSString *str = list_entry(el, JSString, link);
            if (rt->rt_info) {
                printf(" ");
            } else {
                printf("    %6u ", JS_REF_COUNT(str));
            }
            JS_DumpString(rt, str);
            if (rt->rt_info) {
                printf(":%u", JS_REF_COUNT(str));
            } else {
                printf("\n");
            }
            list_del(&str->link);
            js_free_rt(rt, str);
        }
        if (rt->rt_info)
            printf("\n");
        leak = true;
    }
#endif

    while (rt->finalizers) {
        JSRuntimeFinalizerState *fs = rt->finalizers;
        rt->finalizers = fs->next;
        fs->finalizer(rt, fs->arg);
        js_free_rt(rt, fs);
    }

#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    if (check_dump_flag(rt, JS_DUMP_LEAKS)) {
        JSMallocState *s = &rt->malloc_state;
        if (s->malloc_count > 1) {
            if (rt->rt_info)
                printf("%s:1: ", rt->rt_info);
            printf("Memory leak: %zd bytes lost in %zd block%s\n",
                   s->malloc_size - sizeof(JSRuntime),
                   s->malloc_count - 1, &"s"[s->malloc_count == 2]);
            leak = true;
        }
    }
#endif

    leak &= check_dump_flag(rt, JS_ABORT_ON_LEAKS);

    js_arena_free_all(rt);

    {
        JSMallocState *ms = &rt->malloc_state;
        rt->mf.js_free(ms->opaque, rt);
    }

    if (leak)
        abort();
}

/// What the makers of the objects of a context answer at their end: -1 when memory ran out since `count` was read, so that something is missing.
static int js_made_all(JSContext *ctx, uint32_t count)
{
    return ctx->rt->out_of_memory_count == count ? 0 : -1;
}

/// Frees a context that could not be made as a whole, and the error of out of memory that came of it.
static JSContext *js_abandon_context(JSContext *ctx, uint32_t out_of_memory_count)
{
    if (ctx->rt->out_of_memory_count != out_of_memory_count)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeContext(ctx);
    return NULL;
}

JSContext *JS_NewContextRaw(JSRuntime *rt)
{
    uint32_t count = rt->out_of_memory_count;
    JSContext *ctx;
    int i;

    ctx = js_mallocz_rt(rt, sizeof(JSContext));
    if (!ctx)
        return NULL;
    JS_REF_COUNT(ctx) = 1;
    add_gc_object(rt, &ctx->header, JS_GC_OBJ_TYPE_JS_CONTEXT);

    ctx->class_proto = js_malloc_rt(rt, sizeof(ctx->class_proto[0]) *
                                    rt->class_count);
    if (!ctx->class_proto) {
        remove_gc_object(&ctx->header);
        js_free_rt(rt, ctx);
        return NULL;
    }
    ctx->rt = rt;
    list_add_tail(&ctx->link, &rt->context_list);
    for(i = 0; i < rt->class_count; i++)
        ctx->class_proto[i] = JS_NULL;
    ctx->array_ctor = JS_NULL;
    ctx->iterator_ctor = JS_NULL;
    ctx->iterator_ctor_getset = JS_NULL;
    ctx->regexp_ctor = JS_NULL;
    ctx->legacy_input = JS_UNDEFINED;
    ctx->legacy_bytecode = JS_UNDEFINED;
    ctx->legacy_assigned_input = JS_UNDEFINED;
    ctx->promise_ctor = JS_NULL;
    ctx->error_ctor = JS_NULL;
    ctx->error_back_trace = JS_UNDEFINED;
    ctx->error_prepare_stack = JS_UNDEFINED;
    ctx->error_stack_trace_limit = js_int32(10);
    init_list_head(&ctx->loaded_modules);
    init_list_head(&ctx->held_jobs);
    if (js_random_bytes(rt, &ctx->random_state, sizeof(ctx->random_state))) {
        JS_FreeContext(ctx);
        return NULL;
    }
    // the state must be non zero
    if (ctx->random_state == 0)
        ctx->random_state = 1;

    if (JS_AddIntrinsicBasicObjects(ctx) || js_made_all(ctx, count))
        return js_abandon_context(ctx, count);
    return ctx;
}

JSContext *JS_NewContext(JSRuntime *rt)
{
    uint32_t count = rt->out_of_memory_count;
    JSContext *ctx;
    ctx = JS_NewContextRaw(rt);
    if (!ctx)
        return NULL;

    if (JS_AddIntrinsicBaseObjects(ctx) ||
        JS_AddIntrinsicDate(ctx) ||
        JS_AddIntrinsicEval(ctx) ||
        JS_AddIntrinsicRegExp(ctx) ||
        JS_AddIntrinsicJSON(ctx) ||
        JS_AddIntrinsicProxy(ctx) ||
        JS_AddIntrinsicMapSet(ctx) ||
        JS_AddIntrinsicTypedArrays(ctx) ||
        JS_AddIntrinsicPromise(ctx) ||
        JS_AddIntrinsicWeakRef(ctx) ||
        JS_AddIntrinsicAToB(ctx) ||
#if defined(LOKMA_WASM) && !defined(LOKMA_WASM_HOSTED)
        JS_AddIntrinsicWebAssembly(ctx) ||
#endif
        JS_AddPerformance(ctx) ||
        js_made_all(ctx, count))
        return js_abandon_context(ctx, count);

    return ctx;
}

void *JS_GetContextOpaque(JSContext *ctx)
{
    return ctx->user_opaque;
}

void JS_SetContextOpaque(JSContext *ctx, void *opaque)
{
    ctx->user_opaque = opaque;
}

/* set the new value and free the old value after (freeing the value
   can reallocate the object data) */
static inline void set_value(JSContext *ctx, JSValue *pval, JSValue new_val)
{
    JSValue old_val;
    old_val = *pval;
    *pval = new_val;
    JS_FreeValue(ctx, old_val);
}

/// Something happens that a handler for interrupts must not do. js_ask_host looks at it behind the answer, with assertions only.
static inline void js_note_change(JSRuntime *rt)
{
#ifndef NDEBUG
    rt->host_has_changed = true;
#endif
}

/// Whether an object is one whose layout everybody takes for granted (JSRuntime.surroundings). `String.prototype` and its like are none before some object has them as
/// its prototype.
static inline bool js_is_surrounding(const JSObject *p) { return p->is_prototype || (p->class_id == JS_CLASS_C_FUNCTION && p->is_constructor); }

/// The layout of an object is about to change.
static inline void js_tell_layout(JSRuntime *rt, const JSObject *p)
{
#ifdef LOKMA_PLANS
    if (unlikely(js_is_surrounding(p)))
        rt->surroundings++;
#endif
}

/// Before a value of an object is written or its layout changes: if a remembered answer rests on it, no answer is taken without a look any more.
static inline void js_tell_change(JSRuntime *rt, JSObject *p)
{
    js_note_change(rt);
    if (unlikely(p->shape->is_watched))
        t2_tell(rt, p);
}

/// The way for everybody who writes a value that an object has already. Who goes another way is in `tests/writers.tsv`, with the reason.
static inline void js_write_value(JSContext *ctx, JSObject *p, JSProperty *pr, JSValue value)
{
    js_tell_change(ctx->rt, p);
    set_value(ctx, (JSValue *)&pr->u.value, value);
}

/// The layout of an object for somebody who holds it, to see whether it changes, or makes other objects with it. A watched one belongs to its
/// object alone, so the object is not watched any more.
static inline JSShape *js_shape_to_share(JSRuntime *rt, JSObject *p)
{
    if (unlikely(p->shape->is_watched))
        t2_let_go(rt, p);
    return p->shape;
}

void JS_SetClassProto(JSContext *ctx, JSClassID class_id, JSValue obj)
{
    assert(class_id < ctx->rt->class_count);
    set_value(ctx, &ctx->class_proto[class_id], obj);
}

JSValue JS_GetClassProto(JSContext *ctx, JSClassID class_id)
{
    assert(class_id < ctx->rt->class_count);
    return js_dup(ctx->class_proto[class_id]);
}

JSValue JS_GetFunctionProto(JSContext *ctx)
{
    return js_dup(ctx->function_proto);
}

typedef enum JSFreeModuleEnum {
    JS_FREE_MODULE_ALL,
    JS_FREE_MODULE_NOT_RESOLVED,
} JSFreeModuleEnum;

/* XXX: would be more efficient with separate module lists */
static void js_free_modules(JSContext *ctx, JSFreeModuleEnum flag)
{
    struct list_head *el, *el1;
    // a module that requests an unresolved module is not resolved either
    // and must go with it: it holds a pointer to it
    if (flag == JS_FREE_MODULE_NOT_RESOLVED)
        js_unresolve_modules(ctx, NULL);
    list_for_each_safe(el, el1, &ctx->loaded_modules) {
        JSModuleDef *m = list_entry(el, JSModuleDef, link);
        if (flag == JS_FREE_MODULE_ALL ||
            (flag == JS_FREE_MODULE_NOT_RESOLVED && !m->resolved)) {
            js_free_module_def(ctx, m);
        }
    }
}

JSContext *JS_DupContext(JSContext *ctx)
{
    JS_REF_COUNT_INC(ctx);
    return ctx;
}

/* used by the GC */
static void JS_MarkContext(JSRuntime *rt, JSContext *ctx,
                           JS_MarkFunc *mark_func)
{
    int i;
    struct list_head *el;

    /* modules are not seen by the GC, so we directly mark the objects
       referenced by each module */
    list_for_each(el, &ctx->loaded_modules) {
        JSModuleDef *m = list_entry(el, JSModuleDef, link);
        js_mark_module_def(rt, m, mark_func);
    }

    list_for_each(el, &ctx->held_jobs) {
        js_mark_job(rt, list_entry(el, JSJobEntry, link), mark_func);
    }

    JS_MarkValue(rt, ctx->global_obj, mark_func);
    JS_MarkValue(rt, ctx->global_var_obj, mark_func);

    JS_MarkValue(rt, ctx->throw_type_error, mark_func);
    JS_MarkValue(rt, ctx->eval_obj, mark_func);

    JS_MarkValue(rt, ctx->array_proto_values, mark_func);
    JS_MarkValue(rt, ctx->array_iterator_next, mark_func);
    for(i = 0; i < JS_NATIVE_ERROR_COUNT; i++) {
        JS_MarkValue(rt, ctx->native_error_proto[i], mark_func);
    }
    JS_MarkValue(rt, ctx->error_ctor, mark_func);
    JS_MarkValue(rt, ctx->error_back_trace, mark_func);
    JS_MarkValue(rt, ctx->error_prepare_stack, mark_func);
    JS_MarkValue(rt, ctx->error_stack_trace_limit, mark_func);
    for(i = 0; i < rt->class_count; i++) {
        JS_MarkValue(rt, ctx->class_proto[i], mark_func);
    }
    JS_MarkValue(rt, ctx->iterator_ctor, mark_func);
    JS_MarkValue(rt, ctx->iterator_ctor_getset, mark_func);
    JS_MarkValue(rt, ctx->async_iterator_proto, mark_func);
    JS_MarkValue(rt, ctx->promise_ctor, mark_func);
    JS_MarkValue(rt, ctx->array_ctor, mark_func);
    JS_MarkValue(rt, ctx->regexp_ctor, mark_func);
    JS_MarkValue(rt, ctx->function_ctor, mark_func);
    JS_MarkValue(rt, ctx->function_proto, mark_func);

    if (ctx->array_shape)
        mark_func(rt, &ctx->array_shape->header);
#ifdef LOKMA_JIT
    j2_mark_kept(rt, ctx, mark_func);
#endif

    if (ctx->object_shape)
        mark_func(rt, &ctx->object_shape->header);

    if (ctx->function_shape)
        mark_func(rt, &ctx->function_shape->header);

    if (ctx->arguments_shape)
        mark_func(rt, &ctx->arguments_shape->header);

    if (ctx->mapped_arguments_shape)
        mark_func(rt, &ctx->mapped_arguments_shape->header);

    if (ctx->regexp_shape)
        mark_func(rt, &ctx->regexp_shape->header);

    if (ctx->regexp_result_shape)
        mark_func(rt, &ctx->regexp_result_shape->header);

    if (ctx->regexp_proto_shape)
        mark_func(rt, &ctx->regexp_proto_shape->header);
    if (ctx->promise_shape)
        mark_func(rt, &ctx->promise_shape->header);
}

void JS_FreeContext(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    int i;

    if (JS_REF_COUNT_DEC(ctx) > 0)
        return;
    assert(JS_REF_COUNT(ctx) == 0);

#ifdef ENABLE_DUMPS // JS_DUMP_ATOMS
    if (check_dump_flag(rt, JS_DUMP_ATOMS))
        JS_DumpAtoms(ctx->rt);
#endif
#ifdef ENABLE_DUMPS // JS_DUMP_SHAPES
    if (check_dump_flag(rt, JS_DUMP_SHAPES))
        JS_DumpShapes(ctx->rt);
#endif
#ifdef ENABLE_DUMPS // JS_DUMP_OBJECTS
    if (check_dump_flag(rt, JS_DUMP_OBJECTS)) {
        struct list_head *el;
        JSGCObjectHeader *p;
        printf("JSObjects: {\n");
        JS_DumpObjectHeader(ctx->rt);
        list_for_each(el, &rt->gc_obj_list) {
            p = list_entry(el, JSGCObjectHeader, link);
            JS_DumpGCObject(rt, p);
        }
        printf("}\n");
    }
#endif
#ifdef ENABLE_DUMPS // JS_DUMP_MEM
    if (check_dump_flag(rt, JS_DUMP_MEM)) {
        JSMemoryUsage stats;
        JS_ComputeMemoryUsage(rt, &stats);
        JS_DumpMemoryUsage(stdout, &stats, rt);
    }
#endif

    js_free_modules(ctx, JS_FREE_MODULE_ALL);

    while (!list_empty(&ctx->held_jobs)) {
        JSJobEntry *e = list_entry(ctx->held_jobs.next, JSJobEntry, link);
        list_del(&e->link);
        js_free_job(rt, e);
    }

    JS_FreeValue(ctx, ctx->global_obj);
    JS_FreeValue(ctx, ctx->global_var_obj);

    JS_FreeValue(ctx, ctx->throw_type_error);
    JS_FreeValue(ctx, ctx->eval_obj);

    JS_FreeValue(ctx, ctx->array_proto_values);
    JS_FreeValue(ctx, ctx->array_iterator_next);
    for(i = 0; i < JS_NATIVE_ERROR_COUNT; i++) {
        JS_FreeValue(ctx, ctx->native_error_proto[i]);
    }
    JS_FreeValue(ctx, ctx->error_ctor);
    JS_FreeValue(ctx, ctx->error_back_trace);
    JS_FreeValue(ctx, ctx->error_prepare_stack);
    JS_FreeValue(ctx, ctx->error_stack_trace_limit);
    for(i = 0; i < rt->class_count; i++) {
        JS_FreeValue(ctx, ctx->class_proto[i]);
    }
    js_free_rt(rt, ctx->class_proto);
    JS_FreeValue(ctx, ctx->iterator_ctor);
    JS_FreeValue(ctx, ctx->iterator_ctor_getset);
    JS_FreeValue(ctx, ctx->async_iterator_proto);
    JS_FreeValue(ctx, ctx->promise_ctor);
    JS_FreeValue(ctx, ctx->array_ctor);
    JS_FreeValue(ctx, ctx->regexp_ctor);
    JS_FreeValue(ctx, ctx->legacy_input);
    JS_FreeValue(ctx, ctx->legacy_bytecode);
    JS_FreeValue(ctx, ctx->legacy_assigned_input);
    JS_FreeValue(ctx, ctx->function_ctor);
    JS_FreeValue(ctx, ctx->function_proto);

    js_free_shape_null(ctx->rt, ctx->array_shape);
#ifdef LOKMA_JIT
    j2_free_kept(ctx);
#endif
    js_free_shape_null(ctx->rt, ctx->object_shape);
    js_free_shape_null(ctx->rt, ctx->function_shape);
    js_free_shape_null(ctx->rt, ctx->arguments_shape);
    js_free_shape_null(ctx->rt, ctx->mapped_arguments_shape);
    js_free_shape_null(ctx->rt, ctx->regexp_shape);
    js_free_shape_null(ctx->rt, ctx->regexp_result_shape);
    js_free_shape_null(ctx->rt, ctx->promise_shape);
    js_free_shape_null(ctx->rt, ctx->regexp_proto_shape);

    list_del(&ctx->link);
    remove_gc_object(&ctx->header);
    js_free_rt(ctx->rt, ctx);
}

JSRuntime *JS_GetRuntime(JSContext *ctx)
{
    return ctx->rt;
}

static void update_stack_limit(JSRuntime *rt)
{
    if (rt->stack_size == 0 || rt->stack_top < rt->stack_size) {
        rt->stack_limit = 0; /* no limit */
    } else {
        rt->stack_limit = rt->stack_top - rt->stack_size;
    }
}

void JS_SetMaxStackSize(JSRuntime *rt, size_t stack_size)
{
    rt->stack_size = stack_size;
    update_stack_limit(rt);
}

void JS_SetJITCodeSize(JSRuntime *rt, size_t size)
{
    rt->t2_code_size = size;
}

void JS_SetJITProcessLimit(size_t bytes)
{
    __atomic_store_n(&js_jit_reserved_limit, bytes, __ATOMIC_RELAXED);
}

bool JS_UseTwoJITAddresses(void)
{
    int found = JS_JIT_UNDECIDED;
    return __atomic_compare_exchange_n(&js_jit_addresses, &found, JS_JIT_TWO_ADDRESSES, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
        || found == JS_JIT_TWO_ADDRESSES;
}

size_t JS_GetJITReservedBytes(void)
{
    return __atomic_load_n(&js_jit_reserved_bytes, __ATOMIC_RELAXED);
}

void JS_UpdateStackTop(JSRuntime *rt)
{
    rt->stack_top = js_get_stack_pointer();
    update_stack_limit(rt);
}

static inline bool is_strict_mode(JSContext *ctx)
{
    JSStackFrame *sf = ctx->rt->current_stack_frame;
    return sf && sf->is_strict_mode;
}

