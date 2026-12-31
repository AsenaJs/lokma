/* Uses code from LLVM project. */
static inline uintptr_t js_get_stack_pointer(void)
{
#if defined(__clang__) || defined(__GNUC__)
    return (uintptr_t)__builtin_frame_address(0);
#elif defined(_MSC_VER)
    return (uintptr_t)_AddressOfReturnAddress();
#else
    char CharOnStack = 0;
    // The volatile store here is intended to escape the local variable, to
    // prevent the compiler from optimizing CharOnStack into anything other
    // than a char on the stack.
    //
    // Tested on: MSVC 2015 - 2019, GCC 4.9 - 9, Clang 3.2 - 9, ICC 13 - 19.
    char *volatile Ptr = &CharOnStack;
    return (uintptr_t) Ptr;
#endif
}

static inline bool js_check_stack_overflow(JSRuntime *rt, size_t alloca_size)
{
    uintptr_t sp;
    sp = js_get_stack_pointer() - alloca_size;
    return unlikely(sp < rt->stack_limit);
}

enum { JS_STACK_KEPT_FOR_THE_HOST = 32 * 1024 };

/// The question of a C function that may call itself. It is refused only this far below the limit of JavaScript, so that
/// what the host does at the depth where a script overflowed (reporting the error, making something for the first time,
/// settling, finalizing) is not refused too.
static inline bool js_check_native_recursion(JSRuntime *rt, size_t alloca_size)
{
    uintptr_t sp;
    sp = js_get_stack_pointer() - alloca_size;
    return unlikely(sp + JS_STACK_KEPT_FOR_THE_HOST < rt->stack_limit);
}

static int js_random_bytes(JSRuntime *rt, void *buf, size_t len)
{
    if (!rt->random_bytes)
        return js__random_bytes(buf, len);
    if (rt->random_bytes(rt->random_opaque, buf, len))
        return -1;
    return 0;
}

static const JSMallocFunctions def_malloc_funcs;

#ifdef LOKMA_SHARES_NAMES
static JSRuntime *js_new_runtime(const JSRuntimeOptions *options, bool shares_names)
#else
JSRuntime *JS_NewRuntime3(const JSRuntimeOptions *options)
#endif
{
    const JSMallocFunctions *mf;
    JSRandomBytesFunc *random_bytes;
    void *opaque, *random_opaque;
    uint64_t random[3 + WYHASH_KEY_WORDS];
    JSRuntime *rt;
    JSMallocState ms;

    mf = &def_malloc_funcs;
    opaque = NULL;
    random_bytes = NULL;
    random_opaque = NULL;
    if (options) {
        if (options->version != JS_RUNTIME_OPTIONS_VERSION)
            return NULL;
        if (options->malloc_functions)
            mf = options->malloc_functions;
        opaque = options->malloc_opaque;
        random_bytes = options->random_bytes;
        random_opaque = options->random_opaque;
    }

    memset(&ms, 0, sizeof(ms));
    ms.opaque = opaque;
    ms.malloc_limit = 0;

    rt = mf->js_calloc(opaque, 1, sizeof(JSRuntime));
    if (!rt)
        return NULL;
    rt->mf = *mf;
    if (!rt->mf.js_malloc_usable_size) {
        /* use dummy function if none provided */
        rt->mf.js_malloc_usable_size = js_malloc_usable_size_unknown;
    }
    /* Inline what js_malloc_rt does since we cannot use it here. */
    ms.malloc_count++;
    ms.malloc_size += rt->mf.js_malloc_usable_size(rt) + MALLOC_OVERHEAD;
    rt->malloc_state = ms;
    js_arena_init(rt);
    rt->malloc_gc_threshold = 256 * 1024;
    rt->young_threshold = SIZE_MAX;
    rt->young_step = JS_YOUNG_STEP;

    init_list_head(&rt->context_list);
    init_list_head(&rt->gc_obj_list);
    init_list_head(&rt->gc_zero_ref_count_list);
    init_list_head(&rt->left_by_young);
    init_list_head(&rt->self_held);
    rt->gc_phase = JS_GC_PHASE_NONE;
    rt->keeps_shapes = JS_KEEPS_SHAPES;

#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    init_list_head(&rt->string_list);
#endif
    init_list_head(&rt->job_list);
    init_list_head(&rt->t2_codes);
    rt->t2_code_size = SIZE_MAX;
#ifdef LOKMA_PLANS
    p_read_switch();
#endif
    t2_read_switches();
    rt->run_kind = t2_run_kind;
    rt->async_context = JS_UNDEFINED;
    rt->async_context_of_jobs = JS_UNDEFINED;

    rt->random_bytes = random_bytes;
    rt->random_opaque = random_opaque;
    if (options) {
        rt->realtime_clock = options->realtime_clock;
        rt->monotonic_clock = options->monotonic_clock;
        rt->timezone_offset = options->timezone_offset;
        rt->clock_opaque = options->clock_opaque;
    }
    if (js_random_bytes(rt, random, sizeof(random)))
        goto fail;
    // the constants make for good multipliers when the bytes are not random
    rt->shape_hash_mul[0] = (random[0] ^ 0x9E3779B97F4A7C15) | 1;
    rt->shape_hash_mul[1] = (random[1] ^ 0xC2B2AE3D27D4EB4F) | 1;
    rt->prop_hash_seed = random[2] & 0x7FFFFFFF;
    memcpy(rt->hash_key, &random[3], sizeof(rt->hash_key));

#ifdef LOKMA_SHARES_NAMES
    if (shares_names) {
        js_once(&js_shared_names_once, js_make_shared_names);
        rt->shared_names = js_shared_names;
    }
#endif
    if (JS_InitAtoms(rt))
        goto fail;

    /* create the object, array and function classes */
    if (init_class_range(rt, js_std_class_def, JS_CLASS_OBJECT,
                         countof(js_std_class_def)) < 0)
        goto fail;
    rt->class_array[JS_CLASS_ARGUMENTS].exotic = &js_arguments_exotic_methods;
    rt->class_array[JS_CLASS_MAPPED_ARGUMENTS].exotic = &js_arguments_exotic_methods;
    rt->class_array[JS_CLASS_STRING].exotic = &js_string_exotic_methods;
    rt->class_array[JS_CLASS_MODULE_NS].exotic = &js_module_ns_exotic_methods;
    rt->class_array[JS_CLASS_DEFERRED_MODULE_NS].exotic = &js_deferred_module_ns_exotic_methods;

    rt->class_array[JS_CLASS_C_FUNCTION].call = js_call_c_function;
    rt->class_array[JS_CLASS_C_FUNCTION_DATA].call = js_call_c_function_data;
    rt->class_array[JS_CLASS_C_CLOSURE].call = js_call_c_closure;
    rt->class_array[JS_CLASS_BOUND_FUNCTION].call = js_call_bound_function;
    rt->class_array[JS_CLASS_GENERATOR_FUNCTION].call = js_call_generator_function;
    if (init_shape_hash(rt))
        goto fail;

    rt->js_class_id_alloc = JS_CLASS_INIT_COUNT;

    rt->stack_size = JS_DEFAULT_STACK_SIZE;

    JS_UpdateStackTop(rt);

    rt->current_exception = JS_UNINITIALIZED;
    rt->exception_async_context = JS_UNDEFINED;

    return rt;
 fail:
    JS_FreeRuntime(rt);
    return NULL;
}

void *JS_GetRuntimeOpaque(JSRuntime *rt)
{
    return rt->user_opaque;
}

void JS_SetRuntimeOpaque(JSRuntime *rt, void *opaque)
{
    rt->user_opaque = opaque;
}

void JS_SetLocaleSupport(JSRuntime *rt, JSTimeZoneNameFunc *func)
{
    rt->time_zone_name = func;
}

int JS_AddRuntimeFinalizer(JSRuntime *rt, JSRuntimeFinalizer *finalizer,
                           void *arg)
{
    JSRuntimeFinalizerState *fs = js_malloc_rt(rt, sizeof(*fs));
    if (!fs)
        return -1;
    fs->next       = rt->finalizers;
    fs->finalizer  = finalizer;
    fs->arg        = arg;
    rt->finalizers = fs;
    return 0;
}

#ifdef QJS_FREERTOS
// pvPortMalloc has no realloc or usable size function so record the size
// in front of the allocation. If the application has enabled
// configUSE_MALLOC_FAILED_HOOK, its hook runs when JS runs out of memory.
typedef union JSPortHeader {
    size_t size;
    max_align_t align;
} JSPortHeader;

static void *js_def_malloc(void *opaque, size_t size)
{
    JSPortHeader *h;

    if (!size)
        return NULL;
    if (size > SIZE_MAX - sizeof(*h))
        return NULL;
    h = pvPortMalloc(sizeof(*h) + size);
    if (!h)
        return NULL;
    h->size = size;
    return &h[1];
}

static void *js_def_calloc(void *opaque, size_t count, size_t size)
{
    size_t len;
    void *ptr;

    if (!count || !size)
        return NULL;
    if (count > SIZE_MAX/size)
        return NULL;
    len = count * size;
    ptr = js_def_malloc(opaque, len);
    if (ptr)
        memset(ptr, 0, len);
    return ptr;
}

static void js_def_free(void *opaque, void *ptr)
{
    JSPortHeader *h = ptr;

    if (h)
        vPortFree(&h[-1]);
}

static size_t js_def_malloc_usable_size(const void *ptr)
{
    const JSPortHeader *h = ptr;
    return h ? h[-1].size : 0;
}

static void *js_def_realloc(void *opaque, void *ptr, size_t size)
{
    size_t old_size;
    void *new_ptr;

    if (!ptr)
        return js_def_malloc(opaque, size);
    if (size == 0) {
        js_def_free(opaque, ptr);
        return NULL;
    }
    old_size = js_def_malloc_usable_size(ptr);
    if (size == old_size)
        return ptr;
    new_ptr = js_def_malloc(opaque, size);
    if (!new_ptr)
        return size < old_size ? ptr : NULL; // keep the block when shrinking
    memcpy(new_ptr, ptr, size < old_size ? size : old_size);
    js_def_free(opaque, ptr);
    return new_ptr;
}

static const JSMallocFunctions def_malloc_funcs = {
    js_def_calloc,
    js_def_malloc,
    js_def_free,
    js_def_realloc,
    js_def_malloc_usable_size
};
#else
static void *js_def_calloc(void *opaque, size_t count, size_t size)
{
    return calloc(count, size);
}

static void *js_def_malloc(void *opaque, size_t size)
{
    return malloc(size);
}

static void js_def_free(void *opaque, void *ptr)
{
    free(ptr);
}

static void *js_def_realloc(void *opaque, void *ptr, size_t size)
{
    return realloc(ptr, size);
}

static const JSMallocFunctions def_malloc_funcs = {
    js_def_calloc,
    js_def_malloc,
    js_def_free,
    js_def_realloc,
    js__malloc_usable_size
};
#endif // QJS_FREERTOS

JSRuntime *JS_NewRuntime(void)
{
    return JS_NewRuntime3(NULL);
}

JSRuntime *JS_NewRuntime2(const JSMallocFunctions *mf, void *opaque)
{
    JSRuntimeOptions options = {
        .version = JS_RUNTIME_OPTIONS_VERSION,
        .malloc_functions = mf,
        .malloc_opaque = opaque,
    };
    return JS_NewRuntime3(&options);
}

#ifdef LOKMA_SHARES_NAMES
JSRuntime *JS_NewRuntime3(const JSRuntimeOptions *options)
{
    return js_new_runtime(options, JS_SHARES_NAMES);
}

size_t JS_GetHeldBackBytes(JSRuntime *rt)
{
    return rt->shared_names ? rt->shared_names->held_back : 0;
}

JSRuntime *JS_NewRuntimeWithSharedNames(const JSMallocFunctions *mf, void *opaque)
{
    JSRuntimeOptions options = {
        .version = JS_RUNTIME_OPTIONS_VERSION,
        .malloc_functions = mf,
        .malloc_opaque = opaque,
    };
    return js_new_runtime(&options, true);
}
#endif

void JS_SetMemoryLimit(JSRuntime *rt, size_t limit)
{
    rt->malloc_state.malloc_limit = limit;
}

void JS_SetDumpFlags(JSRuntime *rt, uint64_t flags)
{
#ifdef ENABLE_DUMPS
    rt->dump_flags = flags;
#endif
}

uint64_t JS_GetDumpFlags(JSRuntime *rt)
{
#ifdef ENABLE_DUMPS
    return rt->dump_flags;
#else
    return 0;
#endif
}

size_t JS_GetGCThreshold(JSRuntime *rt) {
    return rt->malloc_gc_threshold;
}

/* use -1 to disable automatic GC */
void JS_SetGCThreshold(JSRuntime *rt, size_t gc_threshold)
{
    rt->malloc_gc_threshold = gc_threshold;
    if (gc_threshold == SIZE_MAX && !rt->collection_waits)
        rt->young_threshold = SIZE_MAX;
}

#define malloc(s) malloc_is_forbidden(s)
#define free(p) free_is_forbidden(p)
#define realloc(p,s) realloc_is_forbidden(p,s)

void JS_SetInterruptHandler(JSRuntime *rt, JSInterruptHandler *cb, void *opaque)
{
    rt->interrupt_handler = cb;
    rt->interrupt_opaque = opaque;
}

void JS_SetCanBlock(JSRuntime *rt, bool can_block)
{
    rt->can_block = can_block;
}

void JS_SetSharedArrayBufferFunctions(JSRuntime *rt,
                                      const JSSharedArrayBufferFunctions *sf)
{
    rt->sab_funcs = *sf;
}

/// The suspended async function that goes on with this job, NULL if it is another kind of job.
static inline JSAsyncFunctionData *js_async_handler_of(const JSJobEntry *e)
{
    return e->job_func == js_async_step_job ? container_of((JSAsyncJob *)(uintptr_t)e, JSAsyncFunctionData, job) : NULL;
}

/// Takes out what a job of an async function goes on with. From here on the function may wait again. Whoever runs the job holds the value
/// until the step is over and the function is let go of: if it dies with that, the job of a FinalizationRegistry comes after all that
/// the step has queued.
static inline JSValue js_async_take_value(JSRuntime *rt, JSAsyncFunctionData *s)
{
    return WriteBarrier_take(rt, &s->job.argv[0]);
}

/// The end of a job that is in no list any more and does not run: all that it holds but its context. A job inside of an async function
/// is read to the end first, because the function can go with the reference that the job had.
static void js_free_job(JSRuntime *rt, JSJobEntry *e)
{
    JSAsyncFunctionData *waiting = js_async_handler_of(e);
    WriteBarrier async_context, value;

    WriteBarrier_move(&async_context, &e->async_context);
    if (waiting) {
        WriteBarrier_move(&value, &e->argv[0]);
        WriteBarrier_initialize(&e->argv[0], JS_UNDEFINED);
        WriteBarrier_initialize(&e->async_context, JS_UNDEFINED);
        e->link.prev = e->link.next = NULL;
        WriteBarrier_destroy(rt, &value);
        WriteBarrier_destroy(rt, &async_context);
        js_async_function_free(rt, waiting);
        return;
    }
    for (int i = 0; i < e->argc; i++)
        WriteBarrier_destroy(rt, &e->argv[i]);
    WriteBarrier_destroy(rt, &async_context);
    js_free_rt(rt, e);
}

static void js_mark_job(JSRuntime *rt, JSJobEntry *e, JS_MarkFunc *mark_func)
{
    JSAsyncFunctionData *waiting = js_async_handler_of(e);

    if (waiting)
        mark_func(rt, &waiting->header);
    for (int i = 0; i < e->argc; i++)
        WriteBarrier_mark(rt, &e->argv[i], mark_func);
    WriteBarrier_mark(rt, &e->async_context, mark_func);
}

/* return 0 if OK, < 0 if exception */
/// Without memory the answer is -1, and nothing is thrown.
static int js_try_enqueue_job(JSContext *ctx, JSJobFunc *job_func,
                              int argc, JSValueConst *argv,
                              JSValueConst async_context)
{
    JSRuntime *rt = ctx->rt;
    JSJobEntry *e;
    int i;

    assert(!rt->in_free);

    if (unlikely(argc < 0))
        return -1;
    e = js_malloc_rt(rt, sizeof(*e) + WriteBarrier_jobBytes(argc));
    if (!e)
        return -1;
    e->job_func = job_func;
    WriteBarrier_initialize(&e->async_context, async_context);
    e->argc = argc;
    for(i = 0; i < argc; i++) {
        WriteBarrier_initialize(&e->argv[i], argv[i]);
    }
    if (ctx->holds_jobs) {
        e->ctx = ctx;
        list_add_tail(&e->link, &ctx->held_jobs);
    } else {
        e->ctx = JS_DupContext(ctx);
        list_add_tail(&e->link, &rt->job_list);
    }
    js_job_queued(rt, e);
    return 0;
}

static int js_enqueue_job(JSContext *ctx, JSJobFunc *job_func,
                          int argc, JSValueConst *argv,
                          JSValueConst async_context)
{
    if (likely(js_try_enqueue_job(ctx, job_func, argc, argv, async_context) == 0))
        return 0;
    JS_ThrowOutOfMemory(ctx);
    return -1;
}

/// Puts the oldest job that `ctx` holds in front of all that wait. False if it holds none.
static bool js_release_held_job(JSContext *ctx)
{
    JSJobEntry *e;

    if (list_empty(&ctx->held_jobs))
        return false;
    e = list_entry(ctx->held_jobs.next, JSJobEntry, link);
    list_del(&e->link);
    JS_DupContext(ctx);
    list_add(&e->link, &ctx->rt->job_list);
    return true;
}

/// `ctx` keeps its jobs until js_release_held_job(). Said before a script of it runs. Its promises take the way of the specification,
/// as in Bun, where only the jobs of the common queue have a shorter one.
static inline void js_hold_jobs(JSContext *ctx)
{
    ctx->holds_jobs = true;
    ctx->std_promise_then = false;
    ctx->std_promise_species = false;
    ctx->std_promise_resolve = false;
    ctx->rt->has_held_jobs = true;
}

int JS_EnqueueJob(JSContext *ctx, JSJobFunc *job_func,
                  int argc, JSValueConst *argv)
{
    return js_enqueue_job(ctx, job_func, argc, argv, ctx->rt->async_context);
}

JSValue JS_GetAsyncContext(JSRuntime *rt)
{
    return js_dup(rt->async_context);
}

void JS_SetAsyncContext(JSRuntime *rt, JSValue async_context)
{
    JSValue previous = rt->async_context;
    rt->async_context = async_context;
    JS_FreeValueRT(rt, previous);
}

bool JS_IsJobPending(JSRuntime *rt)
{
    return !list_empty(&rt->job_list);
}

JSContext *JS_GetPendingJobContext(JSRuntime *rt)
{
    if (JS_IsJobPending(rt)) {
        return list_entry(rt->job_list.next, JSJobEntry, link)->ctx;
    }
    return NULL;
}

/// Ends the hold that a job had of its realm. Gives the realm if it is still there, else NULL. On the new core a Weak of the realm answers that: made
/// before the protection ends, asked after it, and true until a marking has found nobody who holds the realm.
static JSContext *js_realm_let_go(JSContext *ctx)
{
    bool is_kept = JS_REF_COUNT(ctx) > 1;
    JS_FreeContext(ctx);
    return is_kept ? ctx : NULL;
}

/* return < 0 if exception, 0 if no job pending, 1 if a job was
   executed successfully. the context of the job is stored in '*pctx',
   or NULL if the job held the last reference to it */
int JS_ExecutePendingJob(JSRuntime *rt, JSContext **pctx)
{
    JSContext *ctx;
    JSJobEntry *e;
    JSAsyncFunctionData *waiting;
    JSValue res, previous;
    int i, ret;

    if (list_empty(&rt->job_list)) {
        *pctx = NULL;
        return 0;
    }

    /* get the first pending job and execute it */
    e = list_entry(rt->job_list.next, JSJobEntry, link);
    list_del(&e->link);
    ctx = e->ctx;
    previous = rt->async_context;
    rt->async_context = WriteBarrier_take(rt, &e->async_context);
    waiting = js_async_handler_of(e);
    if (waiting) {
        JSValue value = js_async_take_value(rt, waiting);
        ret = js_async_step(ctx, waiting, js_dup(value)) ? 1 : -1;
        JS_SetAsyncContext(rt, previous);
        js_async_function_free(rt, waiting);
        JS_FreeValueRT(rt, value);
    } else {
        for(i = 0; i < e->argc; i++)
            WriteBarrier_protect(rt, &e->argv[i]);
        res = WriteBarrier_callJob(ctx, e->job_func, e->argc, e->argv);
        JS_SetAsyncContext(rt, previous);
        for(i = 0; i < e->argc; i++)
            WriteBarrier_release(rt, &e->argv[i]);
        if (JS_IsException(res))
            ret = -1;
        else
            ret = 1;
        JS_FreeValue(ctx, res);
        js_free(ctx, e);
    }
    if (unlikely(JS_HasException(ctx)))
        ret = -1;
    *pctx = js_realm_let_go(ctx);
    return ret;
}

