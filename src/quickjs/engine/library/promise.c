/* Promise */

static JSPromiseData *js_promise_of2(JSContext *ctx, JSValueConst v)
{
    JSPromiseData *s = js_promise_of(v);
    if (unlikely(!s))
        JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_PROMISE);
    return s;
}

JSPromiseStateEnum JS_PromiseState(JSContext *ctx, JSValueConst promise)
{
    JSPromiseData *s = js_promise_of(promise);
    if (!s)
        return JS_PROMISE_NOT_A_PROMISE;
    return s->promise_state;
}

JSValue JS_PromiseResult(JSContext *ctx, JSValueConst promise)
{
    JSPromiseData *s = js_promise_of(promise);
    if (!s)
        return JS_UNDEFINED;
    return js_dup(s->promise_result);
}

// Notify the host tracker of an unreported rejection's state
static void call_promise_rejection_tracker(JSContext *ctx, JSValueConst promise,
                                         bool is_handled)
{
    JSPromiseData *s = js_promise_of(promise);
    JSRuntime *rt = ctx->rt;
    if (s && s->promise_state == JS_PROMISE_REJECTED && !s->is_handled &&
        rt->host_promise_rejection_tracker) {
        rt->host_promise_rejection_tracker(ctx, promise, s->promise_result,
                                           is_handled, rt->host_promise_rejection_tracker_opaque);
    }
}

// Mark rejected promise as handled by the engine itself and let the host know that the promise is handled
static void js_promise_set_handled(JSContext *ctx, JSValueConst promise)
{
    JSPromiseData *s = js_promise_of(promise);
    if (!s)
        return;
    call_promise_rejection_tracker(ctx, promise, true);
    s->is_handled = true;
}

/// Whether `v` is a promise that asks Promise.prototype of `ctx` for `name`, which nobody has given to the promise itself.
static inline bool js_promise_inherits(JSContext *ctx, JSValueConst v, JSAtom name)
{
    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return false;
    JSObject *p = JS_VALUE_GET_OBJ(v);
    return js_class_of(p) == JS_CLASS_PROMISE && p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_PROMISE]) &&
        (p->shape->prop_count == 0 || !find_own_property1(p, name));
}

/// Whether `then()` of the promise `v` would neither run script nor make anything but a promise of `ctx`.
static inline bool js_promise_follows_std(JSContext *ctx, JSValueConst v)
{
    return ctx->std_promise_species && js_promise_inherits(ctx, v, JS_ATOM_constructor);
}

/// Whether `then` of `v` is the function that promises of `ctx` have at the start. Runs no script.
static inline bool js_promise_has_std_then(JSContext *ctx, JSValueConst v)
{
    return ctx->std_promise_then && js_promise_inherits(ctx, v, JS_ATOM_then);
}

/// Whether `then` is the function that Promise.prototype of `ctx` has at the start.
static inline bool js_is_std_then(JSContext *ctx, JSValueConst then)
{
    if (JS_VALUE_GET_TAG(then) != JS_TAG_OBJECT)
        return false;
    JSObject *f = JS_VALUE_GET_OBJ(then);
    return js_class_of(f) == JS_CLASS_C_FUNCTION && js_fields(f, cfunc).c_function.generic == js_promise_then && js_fields(f, cfunc).realm == ctx;
}

bool JS_IsPromise(JSValueConst val)
{
    if (JS_VALUE_GET_TAG(val) != JS_TAG_OBJECT)
        return false;
    return js_class_of(JS_VALUE_GET_OBJ(val)) == JS_CLASS_PROMISE;
}

void JS_PromiseMarkAsHandled(JSContext *ctx, JSValueConst promise)
{
    js_promise_set_handled(ctx, promise);
}

JSValue JS_NewSettledPromise(JSContext *ctx, bool is_reject, JSValueConst value)
{
    return js_promise_resolve(ctx, ctx->promise_ctor, 1, &value, is_reject);
}

static int js_create_resolving_functions(JSContext *ctx, JSValue *args,
                                         JSValueConst promise);

/// A reaction that waits is the job that it becomes: [0] and [1] resolve and reject, [2] what is called when the promise is
/// fulfilled, [4] when it is rejected. js_promise_react() turns it into what promise_reaction_job() takes. JS_UNINITIALIZED in place
/// of a function hands the outcome on to a promise that somebody else holds, as its resolving functions would: no script has that value.
#ifdef ENABLE_DUMPS // JS_DUMP_PROMISE
#define promise_trace(ctx, ...) \
   do { \
     if (check_dump_flag(ctx->rt, JS_DUMP_PROMISE)) \
       printf(__VA_ARGS__); \
   } while (0)
#else
#define promise_trace(...)
#endif

/// For the rest of a job in which no function of a script runs. What it rejects or passes on belongs to nobody's async context: the job
/// goes on in that of whoever runs the jobs, as in Bun. The jobs that a context holds back keep theirs.
static void js_leave_async_context(JSContext *ctx)
{
    if (!ctx->holds_jobs)
        JS_SetAsyncContext(ctx->rt, js_dup(ctx->rt->async_context_of_jobs));
}

/// Whether a promise was rejected with a stop, as that of a module whose body was stopped. It goes on as a stop then: no function of a script hears
/// of it, nor through `bind()` or a proxy. What the engine or the host has waiting is told, a module behind another one would wait for ever.
static bool js_is_reaction_to_stop(JSValueConst handler, JSValueConst error)
{
    if (likely(!JS_IsUncatchableError(error)) || !JS_IsObject(handler))
        return false;
    JSClassID class_id = js_class_of(JS_VALUE_GET_OBJ(handler));
    return js_class_has_bytecode(class_id) || class_id == JS_CLASS_BOUND_FUNCTION || class_id == JS_CLASS_PROXY;
}

static JSValue promise_reaction_job(JSContext *ctx, int argc,
                                    JSValueConst *argv)
{
    JSValueConst handler, func;
    JSValue res, res2;
    JSValueConst arg;
    bool is_reject;

    assert(argc == 5);
    handler = argv[2];
    is_reject = JS_ToBool(ctx, argv[3]);
    arg = argv[4];

    promise_trace(ctx, "promise_reaction_job: is_reject=%d\n", is_reject);

    if (JS_IsUninitialized(handler) || JS_IsUndefined(handler) || JS_IsNull(argv[0]))
        js_leave_async_context(ctx);
    if (JS_IsUninitialized(handler))
        return js_promise_settle(ctx, argv[0], arg, is_reject);

    if (JS_IsUndefined(handler) || (is_reject && js_is_reaction_to_stop(handler, arg))) {
        if (is_reject) {
            res = JS_Throw(ctx, js_dup(arg));
        } else {
            res = js_dup(arg);
        }
    } else {
        res = JS_Call(ctx, handler, JS_UNDEFINED, 1, &arg);
    }
    is_reject = JS_IsException(res);
    func = argv[is_reject];
    if (is_reject) {
        if (unlikely(JS_IsUncatchableError(ctx->rt->current_exception)) || (!JS_IsObject(func) && !JS_IsUndefined(handler)))
            return JS_EXCEPTION;
        res = JS_GetException(ctx);
    }
    if (JS_IsUninitialized(res))
        return JS_UNDEFINED;
    /* as an extension, we support undefined as value to avoid
       creating a dummy promise in the 'await' implementation of async
       functions */
    if (js_promise_of(func)) {
        res2 = js_promise_settle(ctx, func, res, is_reject);
    } else if (JS_IsObject(func)) {
        res2 = JS_Call(ctx, func, JS_UNDEFINED, 1, vc(&res));
    } else {
        res2 = JS_UNDEFINED;
    }
    JS_FreeValue(ctx, res);

    return res2;
}

void JS_SetPromiseHook(JSRuntime *rt, JSPromiseHook promise_hook, void *opaque)
{
    rt->promise_hook = promise_hook;
    rt->promise_hook_opaque = opaque;
}

void JS_SetHostPromiseRejectionTracker(JSRuntime *rt,
                                       JSHostPromiseRejectionTracker *cb,
                                       void *opaque)
{
    rt->host_promise_rejection_tracker = cb;
    rt->host_promise_rejection_tracker_opaque = opaque;
}

void JS_SetDynamicCodeHooks(JSRuntime *rt, const JSDynamicCodeHooks *hooks,
                            void *opaque)
{
    memset(&rt->dynamic_code_hooks, 0, sizeof(rt->dynamic_code_hooks));
    rt->dynamic_code_hooks_opaque = NULL;
    if (hooks) {
        rt->dynamic_code_hooks = *hooks;
        rt->dynamic_code_hooks_opaque = opaque;
    }
}

/// The context whose queue a job that calls `func` belongs to. It is another than `ctx` only if
/// one of the two holds its jobs back. Looks behind proxies, bound functions and what an `await`
/// leaves as its handler, in a loop: a program can bind a function any number of times.
static no_inline JSContext *js_job_context_of_many(JSContext *ctx, JSValueConst func)
{
    JSAsyncFunctionData *waiting = js_async_handler(func);
    if (waiting) {
        if (!waiting->is_active)
            return ctx;
        func = waiting->func_state.frame.cur_func;
    }
    while (JS_VALUE_GET_TAG(func) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(func);
        switch(js_class_of(p)) {
        case JS_CLASS_PROXY:
            {
                JSProxyData *s = js_fields(p, opaque);
                if (!s || s->is_revoked)
                    return ctx;
                func = WriteBarrier_get(&s->target);
            }
            break;
        case JS_CLASS_BOUND_FUNCTION:
            func = js_fields(p, bound_function)->func_obj;
            break;
        case JS_CLASS_ASYNC_FUNCTION_RESOLVE:
        case JS_CLASS_ASYNC_FUNCTION_REJECT:
            {
                JSAsyncFunctionData *s = js_fields(p, async_function_data);
                if (!s->is_active)
                    return ctx;
                func = s->func_state.frame.cur_func;
            }
            break;
        case JS_CLASS_C_FUNCTION_DATA:
            {
                JSCFunctionDataRecord *f = js_fields(p, opaque);
                JSAsyncGeneratorData *s;
                if (f->func != js_async_generator_resolve_function)
                    return ctx;
                s = JS_GetOpaque(f->data[0], JS_CLASS_ASYNC_GENERATOR);
                if (s->state == JS_ASYNC_GENERATOR_STATE_COMPLETED ||
                    s->state == JS_ASYNC_GENERATOR_STATE_AWAITING_RETURN)
                    return ctx;
                func = s->func_state.frame.cur_func;
            }
            break;
        default:
            {
                JSContext *realm = JS_GetFunctionRealm(ctx, func);
                return realm->holds_jobs || ctx->holds_jobs ? realm : ctx;
            }
        }
    }
    return ctx;
}

static inline JSContext *js_job_context(JSContext *ctx, JSValueConst func)
{
    return likely(!ctx->rt->has_held_jobs) ? ctx : js_job_context_of_many(ctx, func);
}

/// The job of a suspended async function gets into the queue of the context that it belongs to. Takes over `value` and the reference
/// that the ring of a promise had to the function.
static inline void js_async_queue(JSContext *ctx, JSAsyncFunctionData *s, JSValue value, bool is_reject)
{
    JSContext *owner = js_job_context(ctx, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, s));

    s->func_state.throw_flag = is_reject;
    s->job.argv[0] = value;
    if (unlikely(owner->holds_jobs)) {
        s->job.ctx = owner;
        list_add_tail(&s->job.link, &owner->held_jobs);
    } else {
        s->job.ctx = JS_DupContext(owner);
        list_add_tail(&s->job.link, &ctx->rt->job_list);
    }
}

/// Turns the ring of reactions into jobs. A handler that the outcome does not need can be the last reference to a function, and its
/// death can queue the job of a FinalizationRegistry: that job has to come after all of these, so such handlers end after the loop.
static no_inline void js_promise_react(JSContext *ctx, JSJobEntry *first, JSValueConst value, bool is_reject)
{
    JSRuntime *rt = ctx->rt;
    JSValue few[4], *dying = few;
    int count = 0, room = countof(few);
    JSJobEntry *rd = first, *next;

    if (likely(first->link.next == &first->link) && !js_async_handler_of(first)) {
        JSValue unused = first->argv[is_reject ? 2 : 4];
        JSContext *owner;
        if (is_reject)
            first->argv[2] = first->argv[4];
        first->argv[3] = js_bool(is_reject);
        first->argv[4] = js_dup(value);
        owner = js_job_context(ctx, first->argv[2]);
        first->ctx = owner;
        if (likely(!owner->holds_jobs)) {
            JS_DupContext(owner);
            list_add_tail(&first->link, &rt->job_list);
        } else {
            list_add_tail(&first->link, &owner->held_jobs);
        }
        JS_FreeValueRT(rt, unused);
        return;
    }
    do {
        JSAsyncFunctionData *waiting = js_async_handler_of(rd);
        JSValue unused;
        JSContext *owner;
        next = list_entry(rd->link.next, JSJobEntry, link);
        if (waiting) {
            js_async_queue(ctx, waiting, js_dup(value), is_reject);
            rd = next;
            continue;
        }
        unused = rd->argv[is_reject ? 2 : 4];
        if (is_reject)
            rd->argv[2] = rd->argv[4];
        rd->argv[3] = js_bool(is_reject);
        rd->argv[4] = js_dup(value);
        owner = js_job_context(ctx, rd->argv[2]);
        if (unlikely(owner->holds_jobs)) {
            rd->ctx = owner;
            list_add_tail(&rd->link, &owner->held_jobs);
        } else {
            rd->ctx = JS_DupContext(owner);
            list_add_tail(&rd->link, &rt->job_list);
        }
        if (JS_VALUE_HAS_REF_COUNT(unused) && JS_REF_COUNT(JS_VALUE_GET_PTR(unused)) == 1) {
            if (unlikely(count == room)) {
                JSValue *more = js_malloc_rt(rt, sizeof(*more) * room * 2);
                if (more) {
                    memcpy(more, dying, sizeof(*more) * count);
                    if (dying != few)
                        js_free_rt(rt, dying);
                    dying = more;
                    room *= 2;
                }
            }
            if (count < room) {
                dying[count++] = unused;
                unused = JS_UNDEFINED;
            }
        }
        JS_FreeValueRT(rt, unused);
        rd = next;
    } while (rd != first);
    for (int i = 0; i < count; i++)
        JS_FreeValueRT(rt, dying[i]);
    if (dying != few)
        js_free_rt(rt, dying);
}

/// What is asked only now and then: the hook of a host, and who is told of a rejection.
static no_inline void js_promise_tell_of_end(JSContext *ctx, JSValueConst promise, bool is_reject)
{
    JSRuntime *rt = ctx->rt;
    if (!is_reject && rt->promise_hook)
        rt->promise_hook(ctx, JS_PROMISE_HOOK_RESOLVE, promise, JS_UNDEFINED, rt->promise_hook_opaque);
    call_promise_rejection_tracker(ctx, promise, false);
}

static void fulfill_or_reject_promise(JSContext *ctx, JSValueConst promise,
                                      JSValueConst value, bool is_reject)
{
    JSPromiseData *s = js_promise_of(promise);
    JSAsyncFunctionData *waiting;
    JSJobEntry *first;

    if (!s || s->promise_state != JS_PROMISE_PENDING)
        return; /* should never happen */
    assert(!JS_VALUE_HAS_REF_COUNT(s->promise_result));
    s->promise_result = js_dup(value);
    s->promise_state = JS_PROMISE_FULFILLED + is_reject;
    if (unlikely(is_reject || ctx->rt->promise_hook))
        js_promise_tell_of_end(ctx, promise, is_reject);
    first = js_promise_first(s);
    if (!first)
        return;
    s->reactions = 0;
    if (likely(first->link.next == &first->link) && (waiting = js_async_handler_of(first)))
        js_async_queue(ctx, waiting, js_dup(value), is_reject);
    else
        js_promise_react(ctx, first, value, is_reject);
}

static JSValue js_promise_resolve_thenable_job(JSContext *ctx,
                                               int argc, JSValueConst *argv)
{
    JSValueConst promise, thenable, then;
    JSValue args[2], res;
    JSRuntime *rt;
    bool is_std;

    promise_trace(ctx, "js_promise_resolve_thenable_job\n");

    assert(argc == 3);
    promise = argv[0];
    thenable = argv[1];
    then = argv[2];
    rt = ctx->rt;
    is_std = !rt->promise_hook && js_is_std_then(ctx, then) && js_promise_has_std_then(ctx, thenable);
    if (is_std)
        js_leave_async_context(ctx);
    if (is_std && js_promise_follows_std(ctx, thenable)) {
        JSValueConst pass_on[2] = { JS_UNINITIALIZED, JS_UNINITIALIZED }, settles[2] = { promise, promise };
        if (perform_promise_then(ctx, thenable, pass_on, settles)) {
            JSValue error = JS_GetException(ctx);
            fulfill_or_reject_promise(ctx, promise, error, true);
            JS_FreeValue(ctx, error);
        }
        return JS_UNDEFINED;
    }
    if (js_create_resolving_functions(ctx, args, promise) < 0) {
        JSValue error = JS_GetException(ctx);
        fulfill_or_reject_promise(ctx, promise, error, true);
        JS_FreeValue(ctx, error);
        return JS_UNDEFINED;
    }
    if (rt->promise_hook) {
        rt->promise_hook(ctx, JS_PROMISE_HOOK_BEFORE, promise, JS_UNDEFINED,
                         rt->promise_hook_opaque);
    }
    res = JS_Call(ctx, then, thenable, 2, vc(args));
    if (rt->promise_hook) {
        rt->promise_hook(ctx, JS_PROMISE_HOOK_AFTER, promise, JS_UNDEFINED,
                         rt->promise_hook_opaque);
    }
    if (JS_IsException(res) && !js_is_stopped(ctx)) {
        JSValue error = JS_GetException(ctx);
        res = JS_Call(ctx, args[1], JS_UNDEFINED, 1, vc(&error));
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    return res;
}

static int js_create_resolving_functions(JSContext *ctx,
                                         JSValue *resolving_funcs,
                                         JSValueConst promise)

{
    JSValue obj;
    JSPromiseFunctionData *s;
    int i;

    resolving_funcs[0] = JS_UNDEFINED;
    resolving_funcs[1] = JS_UNDEFINED;
    s = js_malloc(ctx, sizeof(*s));
    if (!s)
        return -1;
    s->promise = unsafe_unconst(promise);
    s->ref_count = 0;
    s->already_resolved = false; /* must be shared between the two functions */
    for(i = 0; i < 2; i++) {
        JSProperty props[2];
        props[0].u.value = js_int32(1);
        props[1].u.value = JS_AtomToString(ctx, JS_ATOM_empty_string);
        obj = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->function_shape), JS_CLASS_PROMISE_RESOLVE_FUNCTION + i, props);
        if (JS_IsException(obj)) {
            if (i == 0)
                js_free(ctx, s);
            JS_FreeValue(ctx, resolving_funcs[0]);
            resolving_funcs[0] = JS_UNDEFINED;
            return -1;
        }
        s->ref_count++;
        js_dup(promise);
        JS_SetOpaqueInternal(obj, s);
        resolving_funcs[i] = obj;
    }
    return 0;
}

static void js_promise_resolve_function_finalizer(JSRuntime *rt,
                                                  JSValueConst val)
{
    JSPromiseFunctionData *s = js_fields(JS_VALUE_GET_OBJ(val), promise_function_data);
    if (s) {
        JSValue promise = s->promise;
        if (--s->ref_count == 0)
            js_free_rt(rt, s);
        JS_FreeValueRT(rt, promise);
    }
}

static void js_promise_resolve_function_mark(JSRuntime *rt, JSValueConst val,
                                             JS_MarkFunc *mark_func)
{
    JSPromiseFunctionData *s = js_fields(JS_VALUE_GET_OBJ(val), promise_function_data);
    if (s) {
        JS_MarkValue(rt, s->promise, mark_func);
    }
}

/// Resolves or rejects a promise, as the first call of one of its two resolving functions does.
static JSValue js_promise_settle(JSContext *ctx, JSValueConst promise, JSValueConst resolution, bool is_reject)
{
    JSValueConst args[3];
    JSValue then;

    if (is_reject || !JS_IsObject(resolution)) {
        goto done;
    } else if (JS_VALUE_GET_PTR(resolution) == JS_VALUE_GET_PTR(promise)) {
        JS_ThrowTypeError(ctx, "Cannot resolve a promise with itself");
        goto fail_reject;
    }
    then = t2_get_named(ctx, resolution, JS_ATOM_then);
    if (JS_IsException(then)) {
        JSValue error;
    fail_reject:
        if (js_is_stopped(ctx))
            return JS_EXCEPTION;
        error = JS_GetException(ctx);
        fulfill_or_reject_promise(ctx, promise, error, true);
        JS_FreeValue(ctx, error);
    } else if (!JS_IsFunction(ctx, then)) {
        JS_FreeValue(ctx, then);
    done:
        fulfill_or_reject_promise(ctx, promise, resolution, is_reject);
    } else {
        args[0] = promise;
        args[1] = resolution;
        args[2] = then;
        int ret = JS_EnqueueJob(js_job_context(ctx, then), js_promise_resolve_thenable_job,
                                3, args);
        JS_FreeValue(ctx, then);
        if (unlikely(ret))
            goto fail_reject;
    }
    return JS_UNDEFINED;
}

/// The first call of either function takes over the references of both to the promise and gives them back when it is settled. Until then
/// a script can run, the getter of a `then`, and let go of everything else that holds the promise.
static JSValue js_promise_settle_by(JSContext *ctx, JSPromiseFunctionData *s, JSValueConst resolution, bool is_reject)
{
    JSValue promise, ret;
    int held;

    s->already_resolved = true;
    promise = s->promise;
    held = s->ref_count;
    s->promise = JS_UNDEFINED;
    ret = js_promise_settle(ctx, promise, resolution, is_reject);
    while (held-- > 0)
        JS_FreeValue(ctx, promise);
    return ret;
}

static JSValue js_promise_resolve_function_call(JSContext *ctx,
                                                JSValueConst func_obj,
                                                JSValueConst this_val,
                                                int argc, JSValueConst *argv,
                                                int flags)
{
    JSObject *p = JS_VALUE_GET_OBJ(func_obj);
    JSPromiseFunctionData *s;
    JSValueConst resolution;
    bool is_reject;

    s = js_fields(p, promise_function_data);
    if (!s || s->already_resolved)
        return JS_UNDEFINED;
    is_reject = js_class_of(p) - JS_CLASS_PROMISE_RESOLVE_FUNCTION;
    if (argc > 0)
        resolution = argv[0];
    else
        resolution = JS_UNDEFINED;
#ifdef ENABLE_DUMPS // JS_DUMP_PROMISE
    if (check_dump_flag(ctx->rt, JS_DUMP_PROMISE)) {
        printf("js_promise_resolving_function_call: is_reject=%d resolution=", is_reject);
        JS_DumpValue(ctx->rt, resolution);
        printf("\n");
    }
#endif
    return js_promise_settle_by(ctx, s, resolution, is_reject);
}

static void js_promise_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSPromiseData *s = &js_fields(JS_VALUE_GET_OBJ(val), promise);
    JSJobEntry *first = js_promise_first(s);

    if (unlikely(first)) {
        JSJobEntry *rd = first;
        s->reactions = 0;
        for (;;) {
            JSJobEntry *next = list_entry(rd->link.next, JSJobEntry, link);
            js_free_job(rt, rd);
            if (next == first)
                break;
            rd = next;
        }
    }
    JS_FreeValueRT(rt, s->promise_result);
}

static void js_promise_mark(JSRuntime *rt, JSValueConst val,
                            JS_MarkFunc *mark_func)
{
    JSPromiseData *s = &js_fields(JS_VALUE_GET_OBJ(val), promise);
    JSJobEntry *first = js_promise_first(s);

    if (first) {
        JSJobEntry *rd = first;
        do {
            js_mark_job(rt, rd, mark_func);
            rd = list_entry(rd->link.next, JSJobEntry, link);
        } while (rd != first);
    }
    JS_MarkValue(rt, s->promise_result, mark_func);
}

/// A promise that looks for its shape, and leaves it for the next ones if they can be born with it. If not, none is kept.
static no_inline JSValue js_promise_born_slowly(JSContext *ctx)
{
    JSValue obj = js_create_from_ctor(ctx, JS_UNDEFINED, JS_CLASS_PROMISE);
    if (!JS_IsException(obj)) {
        JSShape *sh = JS_VALUE_GET_OBJ(obj)->shape;
        if (sh != ctx->promise_shape) {
            js_free_shape_null(ctx->rt, ctx->promise_shape);
            ctx->promise_shape = sh->is_hashed && sh->prop_size <= JS_PROPS_INSIDE_MAX ? js_dup_shape(sh) : NULL;
        }
    }
    return obj;
}

/// A promise of the class itself. Its shape counts the births as JS_NewObjectProtoClass() does, and is asked for anew at each 64th.
static inline JSValue js_promise_birth(JSContext *ctx)
{
    JSShape *sh = ctx->promise_shape;
    JSObject *p;

    if (unlikely(!sh || sh->births.left <= 1))
        return js_promise_born_slowly(ctx);
    sh->births.left--;
    p = js_birth(ctx, sh, (JSObject){ .extensible = true, .class_id = JS_CLASS_PROMISE }, 0);
    if (unlikely(!p))
        return JS_EXCEPTION;
    p->u.promise = (JSPromiseData){ .promise_result = JS_UNDEFINED };
    return JS_MKPTR(JS_TAG_OBJECT, p);
}

// resolving_funcs[0] is resolve, resolving_funcs[1] is reject
static JSValue js_promise_new(JSContext *ctx, JSValueConst new_target,
                               JSValue *resolving_funcs)
{
    JSValue obj;
    JSRuntime *rt;

    if (JS_IsUndefined(new_target) || (JS_IsObject(new_target) && JS_VALUE_GET_PTR(new_target) == JS_VALUE_GET_PTR(ctx->promise_ctor)))
        obj = js_promise_birth(ctx);
    else
        obj = js_create_from_ctor(ctx, new_target, JS_CLASS_PROMISE);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (resolving_funcs && js_create_resolving_functions(ctx, resolving_funcs, obj)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    rt = ctx->rt;
    if (rt->promise_hook) {
        JSValueConst parent_promise = JS_UNDEFINED;
        if (rt->parent_promise)
            parent_promise = rt->parent_promise->value;
        rt->promise_hook(ctx, JS_PROMISE_HOOK_INIT, obj, parent_promise,
                         rt->promise_hook_opaque);
    }
    return obj;
}

/// A promise that only the engine settles, with js_promise_settle(): it has no resolving functions.
static JSValue js_promise_new_plain(JSContext *ctx)
{
    return js_promise_new(ctx, JS_UNDEFINED, NULL);
}

static JSValue js_promise_constructor(JSContext *ctx, JSValueConst new_target,
                                      int argc, JSValueConst *argv)
{
    JSValueConst executor;
    JSValue obj;
    JSValue args[2], ret;

    executor = argv[0];
    if (!JS_IsFunction(ctx, executor))
        return JS_ThrowTypeError(ctx, "Promise constructor takes a function argument");
    obj = js_promise_new(ctx, new_target, args);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    ret = JS_Call(ctx, executor, JS_UNDEFINED, 2, vc(args));
    if (JS_IsException(ret)) {
        JSValue ret2, error;
        if (js_is_stopped(ctx))
            goto fail;
        error = JS_GetException(ctx);
        ret2 = JS_Call(ctx, args[1], JS_UNDEFINED, 1, vc(&error));
        JS_FreeValue(ctx, error);
        if (JS_IsException(ret2))
            goto fail;
        JS_FreeValue(ctx, ret2);
    }
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    return obj;
 fail:
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue js_promise_executor(JSContext *ctx,
                                   JSValueConst this_val,
                                   int argc, JSValueConst *argv,
                                   int magic, JSValueConst *func_data)
{
    int i;

    for(i = 0; i < 2; i++) {
        if (!JS_IsUndefined(func_data[i]))
            return JS_ThrowTypeError(ctx, "resolving function already set");
        func_data[i] = js_dup(argv[i]);
    }
    return JS_UNDEFINED;
}

static JSValue js_promise_executor_new(JSContext *ctx)
{
    JSValueConst func_data[2];

    func_data[0] = JS_UNDEFINED;
    func_data[1] = JS_UNDEFINED;
    return JS_NewCFunctionData(ctx, js_promise_executor, 2,
                               0, 2, func_data);
}

static JSValue js_new_promise_capability(JSContext *ctx,
                                         JSValue *resolving_funcs,
                                         JSValueConst ctor)
{
    JSValue executor, result_promise;
    JSCFunctionDataRecord *s;
    int i;

    if (JS_IsUndefined(ctor) || js_same_value(ctx, ctor, ctx->promise_ctor))
        return js_promise_new(ctx, JS_UNDEFINED, resolving_funcs);
    executor = js_promise_executor_new(ctx);
    if (JS_IsException(executor))
        return JS_EXCEPTION;
    if (!JS_IsConstructor(ctx, ctor)) {
        JS_FreeValue(ctx, executor);
        return JS_ThrowTypeError(ctx, "argument is not a constructor");
    }
    result_promise = JS_CallConstructor(ctx, ctor, 1, vc(&executor));
    if (JS_IsException(result_promise))
        goto fail;
    s = JS_GetOpaque(executor, JS_CLASS_C_FUNCTION_DATA);
    for(i = 0; i < 2; i++) {
        if (!JS_IsFunction(ctx, s->data[i])) {
            JS_ThrowTypeError(ctx, "executor did not take a %s function", i ? "reject" : "resolve");
            goto fail;
        }
    }
    for(i = 0; i < 2; i++)
        resolving_funcs[i] = js_dup(s->data[i]);
    JS_FreeValue(ctx, executor);
    return result_promise;
 fail:
    JS_FreeValue(ctx, executor);
    JS_FreeValue(ctx, result_promise);
    return JS_EXCEPTION;
}

JSValue JS_NewPromiseCapability(JSContext *ctx, JSValue *resolving_funcs)
{
    return js_new_promise_capability(ctx, resolving_funcs, JS_UNDEFINED);
}

JSValue JS_PromiseThen(JSContext *ctx, JSValueConst promise,
                       JSValueConst on_fulfilled,
                       JSValueConst on_rejected)
{
    JSValue result_promise, resolving_funcs[2];
    JSValueConst handlers[2] = { on_fulfilled, on_rejected };
    JSRuntime *rt = ctx->rt;
    JSValueLink link;
    bool have_promise_hook;
    int i, ret;

    if (!js_promise_of2(ctx, promise))
        return JS_EXCEPTION;

    // doesn't look up Promise.prototype.then or Symbol.species
    have_promise_hook = (rt->promise_hook != NULL);
    if (have_promise_hook) {
        link = (JSValueLink){rt->parent_promise, promise};
        rt->parent_promise = &link;
    }
    result_promise = JS_NewPromiseCapability(ctx, resolving_funcs);
    if (have_promise_hook)
        rt->parent_promise = link.next;
    if (JS_IsException(result_promise))
        return result_promise;

    ret = perform_promise_then(ctx, promise, handlers, vc(resolving_funcs));
    for (i = 0; i < 2; i++)
        JS_FreeValue(ctx, resolving_funcs[i]);
    if (ret) {
        JS_FreeValue(ctx, result_promise);
        return JS_EXCEPTION;
    }
    return result_promise;
}

static JSValue js_promise_resolve(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv, int magic)
{
    JSValue result_promise, resolving_funcs[2], ret;
    bool is_reject = magic;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    if (!is_reject && js_promise_follows_std(ctx, argv[0]) &&
        JS_VALUE_GET_OBJ(this_val) == JS_VALUE_GET_OBJ(ctx->promise_ctor))
        return js_dup(argv[0]);
    if (!is_reject && js_promise_of(argv[0])) {
        JSValue ctor;
        bool is_same;
        ctor = JS_GetProperty(ctx, argv[0], JS_ATOM_constructor);
        if (JS_IsException(ctor))
            return ctor;
        is_same = js_same_value(ctx, ctor, this_val);
        JS_FreeValue(ctx, ctor);
        if (is_same)
            return js_dup(argv[0]);
    }
    if (js_same_value(ctx, this_val, ctx->promise_ctor)) {
        result_promise = js_promise_new_plain(ctx);
        if (JS_IsException(result_promise))
            return result_promise;
        ret = js_promise_settle(ctx, result_promise, argv[0], is_reject);
        if (JS_IsException(ret)) {
            JS_FreeValue(ctx, result_promise);
            return ret;
        }
        return result_promise;
    }
    result_promise = js_new_promise_capability(ctx, resolving_funcs, this_val);
    if (JS_IsException(result_promise))
        return result_promise;
    ret = JS_Call(ctx, resolving_funcs[is_reject], JS_UNDEFINED, 1, argv);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    if (JS_IsException(ret)) {
        JS_FreeValue(ctx, result_promise);
        return ret;
    }
    JS_FreeValue(ctx, ret);
    return result_promise;
}

static JSValue js_promise_withResolvers(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    static const JSAtom atoms[] = {JS_ATOM_resolve, JS_ATOM_reject, JS_ATOM_promise};
    JSValue values[3], obj, *pval;
    int i, ret;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "argument is not a constructor");
    values[2] = js_new_promise_capability(ctx, &values[0], this_val);
    if (JS_IsException(values[2]))
        return JS_EXCEPTION;
    obj = JS_NewObject(ctx);
    if (JS_IsException(obj))
        goto exception;
    for (i = 0; i < (int)countof(values); i++) {
        pval = &values[i];
        ret = JS_DefinePropertyValue(ctx, obj, atoms[i], *pval, JS_PROP_C_W_E);
        *pval = JS_UNDEFINED; // consumed by JS_DefinePropertyValue
        if (ret < 0)
            goto exception;
    }
    return obj;
exception:
    for (i = 0; i < (int)countof(values); i++)
        JS_FreeValue(ctx, values[i]);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue js_promise_try(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValue ret, result_promise;
    bool is_reject = 0;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    ret = JS_Call(ctx, argv[0], JS_UNDEFINED, argc - 1, argv + 1);
    if (JS_IsException(ret)) {
        if (js_is_stopped(ctx))
            return ret;
        is_reject = 1;
        ret = JS_GetException(ctx);
    }
    result_promise = js_promise_resolve(ctx, this_val, 1, vc(&ret), is_reject);
    JS_FreeValue(ctx, ret);
    return result_promise;
}

static __exception int remainingElementsCount_add(JSContext *ctx,
                                                  JSValueConst resolve_element_env,
                                                  int addend)
{
    JSValue val;
    int32_t remainingElementsCount;

    val = JS_GetPropertyUint32(ctx, resolve_element_env, 0);
    if (JS_IsException(val))
        return -1;
    if (JS_ToInt32Free(ctx, &remainingElementsCount, val))
        return -1;
    remainingElementsCount += addend;
    if (JS_SetPropertyUint32(ctx, resolve_element_env, 0,
                             js_int32(remainingElementsCount)) < 0)
        return -1;
    return (remainingElementsCount == 0);
}

#define PROMISE_MAGIC_all        0
#define PROMISE_MAGIC_allSettled 1
#define PROMISE_MAGIC_any        2

static JSValue js_promise_all_take_element(JSContext *ctx,
                                              JSValueConst this_val,
                                              int argc, JSValueConst *argv,
                                              int magic,
                                              JSValueConst *func_data)
{
    int resolve_type = magic & 3;
    int is_reject = magic & 4;
    bool alreadyCalled = JS_ToBool(ctx, func_data[0]);
    JSValueConst values = func_data[2];
    JSValueConst resolve = func_data[3];
    JSValueConst resolve_element_env = func_data[4];
    JSValue ret, obj;
    int is_zero;
    int32_t index;

    if (JS_ToInt32(ctx, &index, func_data[1]))
        return JS_EXCEPTION;
    if (alreadyCalled)
        return JS_UNDEFINED;
    func_data[0] = JS_TRUE;

    if (resolve_type == PROMISE_MAGIC_allSettled) {
        JSValue str;
        JSPropertyDescriptor element;
        int found = JS_GetOwnProperty(ctx, &element, values, __JS_AtomFromUInt32(index));

        if (found < 0)
            return JS_EXCEPTION;
        if (found) {
            bool is_settled = JS_IsObject(element.value);
            js_free_desc(ctx, &element);
            if (is_settled)
                return JS_UNDEFINED;
        }

        obj = JS_NewObject(ctx);
        if (JS_IsException(obj))
            return JS_EXCEPTION;
        str = js_new_string8(ctx, is_reject ? "rejected" : "fulfilled");
        if (JS_IsException(str))
            goto fail1;
        if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_status,
                                   str,
                                   JS_PROP_C_W_E) < 0)
            goto fail1;
        if (JS_DefinePropertyValue(ctx, obj,
                                   is_reject ? JS_ATOM_reason : JS_ATOM_value,
                                   js_dup(argv[0]),
                                   JS_PROP_C_W_E) < 0) {
        fail1:
            JS_FreeValue(ctx, obj);
            return JS_EXCEPTION;
        }
    } else {
        obj = js_dup(argv[0]);
    }
    if (JS_DefinePropertyValueUint32(ctx, values, index,
                                     obj, JS_PROP_C_W_E) < 0)
        return JS_EXCEPTION;

    is_zero = remainingElementsCount_add(ctx, resolve_element_env, -1);
    if (is_zero < 0)
        return JS_EXCEPTION;
    if (is_zero) {
        if (resolve_type == PROMISE_MAGIC_any) {
            JSValue error;
            error = js_aggregate_error_constructor(ctx, values);
            if (JS_IsException(error))
                return JS_EXCEPTION;
            ret = JS_Call(ctx, resolve, JS_UNDEFINED, 1, vc(&error));
            JS_FreeValue(ctx, error);
        } else {
            ret = JS_Call(ctx, resolve, JS_UNDEFINED, 1, &values);
        }
        if (JS_IsException(ret))
            return ret;
        JS_FreeValue(ctx, ret);
    }
    return JS_UNDEFINED;
}

/// Nobody sees an error of taking a member, so it rejects the promise of all of them, which would never settle otherwise.
static JSValue js_promise_all_resolve_element(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *func_data)
{
    JSValue ret = js_promise_all_take_element(ctx, this_val, argc, argv, magic, func_data);
    JSObject *p = JS_IsObject(func_data[3]) ? JS_VALUE_GET_OBJ(func_data[3]) : NULL;

    if (unlikely(JS_IsException(ret)) && !js_is_stopped(ctx) && p &&
        (js_class_of(p) == JS_CLASS_PROMISE_RESOLVE_FUNCTION || js_class_of(p) == JS_CLASS_PROMISE_REJECT_FUNCTION) &&
        js_fields(p, promise_function_data) && !js_fields(p, promise_function_data)->already_resolved) {
        JSValue error = JS_GetException(ctx);
        ret = js_promise_settle_by(ctx, js_fields(p, promise_function_data), error, true);
        JS_FreeValue(ctx, error);
    }
    return ret;
}

/// `promise`, which is freed, is a member of `Promise.all()`, `allSettled()`, `any()` or `race()`: calls its `then()`. The promise
/// that a `then()` of the engine would make is seen by nobody, so it is not made, as in Bun. That holds for the constructor `ctor_of_all`
/// of the engine with its own `resolve()`: another one brings functions of the script. `was_given` says that the script gave the promise
/// itself. Then its species is asked for, unless it is known, and another one gets its `then()`. `null` in place of the functions that
/// take the result tells promise_reaction_job() that the handlers are of the engine.
static JSValue js_promise_follow_member(JSContext *ctx, JSValueConst ctor_of_all, JSValue promise, bool was_given, JSValueConst *handlers)
{
    JSValueConst nowhere[2] = { JS_NULL, JS_NULL };
    bool is_direct = !ctx->rt->promise_hook && ctx->std_promise_resolve &&
        JS_VALUE_GET_OBJ(ctor_of_all) == JS_VALUE_GET_OBJ(ctx->promise_ctor) && js_promise_has_std_then(ctx, promise);
    int ret;

    if (is_direct && !js_promise_follows_std(ctx, promise) &&
        (was_given || js_promise_of(promise)->promise_state != JS_PROMISE_FULFILLED)) {
        JSValue ctor = JS_SpeciesConstructor(ctx, promise, ctx->promise_ctor);
        if (JS_IsException(ctor)) {
            JS_FreeValue(ctx, promise);
            return ctor;
        }
        is_direct = js_same_value(ctx, ctor, ctx->promise_ctor);
        JS_FreeValue(ctx, ctor);
    }
    if (!is_direct)
        return JS_InvokeFree(ctx, promise, JS_ATOM_then, 2, handlers);
    ret = perform_promise_then(ctx, promise, handlers, nowhere);
    JS_FreeValue(ctx, promise);
    return ret ? JS_EXCEPTION : JS_UNDEFINED;
}

/* magic = 0: Promise.all 1: Promise.allSettled */
static JSValue js_promise_all(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv, int magic)
{
    JSValue result_promise, resolving_funcs[2], item, next_promise, ret;
    JSValue next_method = JS_UNDEFINED, values = JS_UNDEFINED;
    JSValue resolve_element_env = JS_UNDEFINED, resolve_element, reject_element;
    JSValue promise_resolve = JS_UNDEFINED, iter = JS_UNDEFINED;
    JSValueConst then_args[2], resolve_element_data[5];
    int done, index, is_zero, is_promise_any = (magic == PROMISE_MAGIC_any);
    bool was_given;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    result_promise = js_new_promise_capability(ctx, resolving_funcs, this_val);
    if (JS_IsException(result_promise))
        return result_promise;
    promise_resolve = JS_GetProperty(ctx, this_val, JS_ATOM_resolve);
    if (JS_IsException(promise_resolve) ||
        (!JS_IsFunction(ctx, promise_resolve) &&
         (JS_ThrowTypeError(ctx, "Promise resolve is not a function"), true)))
        goto fail_reject;
    iter = JS_GetIterator(ctx, argv[0], false);
    if (JS_IsException(iter)) {
        JSValue error;
    fail_reject:
        if (js_is_stopped(ctx))
            goto fail;
        error = JS_GetException(ctx);
        ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, vc(&error));
        JS_FreeValue(ctx, error);
        if (JS_IsException(ret))
            goto fail;
        JS_FreeValue(ctx, ret);
    } else {
        next_method = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next_method))
            goto fail_reject;
        values = JS_NewArray(ctx);
        if (JS_IsException(values))
            goto fail_reject;
        resolve_element_env = JS_NewArray(ctx);
        if (JS_IsException(resolve_element_env))
            goto fail_reject;
        /* remainingElementsCount field */
        if (JS_DefinePropertyValueUint32(ctx, resolve_element_env, 0,
                                         js_int32(1),
                                         JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE | JS_PROP_WRITABLE) < 0)
            goto fail_reject;

        index = 0;
        for(;;) {
            /* XXX: conformance: should close the iterator if error on 'done'
               access, but not on 'value' access */
            item = JS_IteratorNext(ctx, iter, next_method, 0, NULL, &done);
            if (JS_IsException(item))
                goto fail_reject;
            if (done)
                break;
            was_given = JS_IsPromise(item);
            next_promise = JS_Call(ctx, promise_resolve,
                                   this_val, 1, vc(&item));
            JS_FreeValue(ctx, item);
            if (JS_IsException(next_promise)) {
            fail_reject1:
                JS_IteratorClose(ctx, iter, true);
                goto fail_reject;
            }
            resolve_element_data[0] = JS_FALSE;
            resolve_element_data[1] = js_int32(index);
            resolve_element_data[2] = values;
            resolve_element_data[3] = resolving_funcs[is_promise_any];
            resolve_element_data[4] = resolve_element_env;
            resolve_element =
                JS_NewCFunctionData(ctx, js_promise_all_resolve_element, 1,
                                    magic, 5, resolve_element_data);
            if (JS_IsException(resolve_element)) {
                JS_FreeValue(ctx, next_promise);
                goto fail_reject1;
            }

            if (magic == PROMISE_MAGIC_allSettled) {
                reject_element =
                    JS_NewCFunctionData(ctx, js_promise_all_resolve_element, 1,
                                        magic | 4, 5, resolve_element_data);
                if (JS_IsException(reject_element)) {
                    JS_FreeValue(ctx, resolve_element);
                    JS_FreeValue(ctx, next_promise);
                    goto fail_reject1;
                }
            } else if (magic == PROMISE_MAGIC_any) {
                if (JS_DefinePropertyValueUint32(ctx, values, index,
                                                 JS_UNDEFINED, JS_PROP_C_W_E) < 0) {
                    JS_FreeValue(ctx, resolve_element);
                    JS_FreeValue(ctx, next_promise);
                    goto fail_reject1;
                }
                reject_element = resolve_element;
                resolve_element = js_dup(resolving_funcs[0]);
            } else {
                reject_element = js_dup(resolving_funcs[1]);
            }

            if (remainingElementsCount_add(ctx, resolve_element_env, 1) < 0) {
                JS_FreeValue(ctx, next_promise);
                JS_FreeValue(ctx, resolve_element);
                JS_FreeValue(ctx, reject_element);
                goto fail_reject1;
            }

            then_args[0] = resolve_element;
            then_args[1] = reject_element;
            ret = js_promise_follow_member(ctx, this_val, next_promise, was_given, then_args);
            JS_FreeValue(ctx, resolve_element);
            JS_FreeValue(ctx, reject_element);
            if (check_exception_free(ctx, ret))
                goto fail_reject1;
            index++;
        }

        is_zero = remainingElementsCount_add(ctx, resolve_element_env, -1);
        if (is_zero < 0)
            goto fail_reject;
        if (is_zero) {
            if (magic == PROMISE_MAGIC_any) {
                JSValue error;
                error = js_aggregate_error_constructor(ctx, values);
                if (JS_IsException(error))
                    goto fail_reject;
                JS_FreeValue(ctx, values);
                values = error;
            }
            ret = JS_Call(ctx, resolving_funcs[is_promise_any], JS_UNDEFINED,
                          1, vc(&values));
            if (check_exception_free(ctx, ret))
                goto fail_reject;
        }
    }
 done:
    JS_FreeValue(ctx, promise_resolve);
    JS_FreeValue(ctx, resolve_element_env);
    JS_FreeValue(ctx, values);
    JS_FreeValue(ctx, next_method);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    return result_promise;
 fail:
    JS_FreeValue(ctx, result_promise);
    result_promise = JS_EXCEPTION;
    goto done;
}

static JSValue js_promise_race(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    JSValue result_promise, resolving_funcs[2], item, next_promise, ret;
    JSValue next_method = JS_UNDEFINED, iter = JS_UNDEFINED;
    JSValue promise_resolve = JS_UNDEFINED;
    int done;
    bool was_given;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    result_promise = js_new_promise_capability(ctx, resolving_funcs, this_val);
    if (JS_IsException(result_promise))
        return result_promise;
    promise_resolve = JS_GetProperty(ctx, this_val, JS_ATOM_resolve);
    if (JS_IsException(promise_resolve) ||
        (!JS_IsFunction(ctx, promise_resolve) &&
         (JS_ThrowTypeError(ctx, "Promise resolve is not a function"), true)))
        goto fail_reject;
    iter = JS_GetIterator(ctx, argv[0], false);
    if (JS_IsException(iter)) {
        JSValue error;
    fail_reject:
        if (js_is_stopped(ctx))
            goto fail;
        error = JS_GetException(ctx);
        ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, vc(&error));
        JS_FreeValue(ctx, error);
        if (JS_IsException(ret))
            goto fail;
        JS_FreeValue(ctx, ret);
    } else {
        next_method = JS_GetProperty(ctx, iter, JS_ATOM_next);
        if (JS_IsException(next_method))
            goto fail_reject;

        for(;;) {
            /* XXX: conformance: should close the iterator if error on 'done'
               access, but not on 'value' access */
            item = JS_IteratorNext(ctx, iter, next_method, 0, NULL, &done);
            if (JS_IsException(item))
                goto fail_reject;
            if (done)
                break;
            was_given = JS_IsPromise(item);
            next_promise = JS_Call(ctx, promise_resolve,
                                   this_val, 1, vc(&item));
            JS_FreeValue(ctx, item);
            if (JS_IsException(next_promise)) {
            fail_reject1:
                JS_IteratorClose(ctx, iter, true);
                goto fail_reject;
            }
            ret = js_promise_follow_member(ctx, this_val, next_promise, was_given, vc(resolving_funcs));
            if (check_exception_free(ctx, ret))
                goto fail_reject1;
        }
    }
 done:
    JS_FreeValue(ctx, promise_resolve);
    JS_FreeValue(ctx, next_method);
    JS_FreeValue(ctx, iter);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    return result_promise;
 fail:
    //JS_FreeValue(ctx, next_method); // why not???
    JS_FreeValue(ctx, result_promise);
    result_promise = JS_EXCEPTION;
    goto done;
}

static __exception int perform_promise_then(JSContext *ctx,
                                            JSValueConst promise,
                                            JSValueConst *resolve_reject,
                                            JSValueConst *cap_resolving_funcs)
{
    JSPromiseData *s = js_promise_of(promise);
    JSJobEntry *rd, *first;
    int i;

    if (s->promise_state != JS_PROMISE_PENDING) {
        JSValueConst args[5];
        call_promise_rejection_tracker(ctx, promise, true);
        i = s->promise_state - JS_PROMISE_FULFILLED;
        args[0] = cap_resolving_funcs[0];
        args[1] = cap_resolving_funcs[1];
        args[2] = resolve_reject[i];
        if (!JS_IsFunction(ctx, args[2]) && !JS_IsUninitialized(args[2]))
            args[2] = JS_UNDEFINED;
        args[3] = js_bool(i);
        args[4] = s->promise_result;
        if (js_enqueue_job(js_job_context(ctx, args[2]), promise_reaction_job,
                           5, args, ctx->rt->async_context))
            return -1;
        s->is_handled = true;
        return 0;
    }

    rd = js_malloc(ctx, sizeof(*rd) + 5 * sizeof(JSValue));
    if (!rd)
        return -1;
    rd->ctx = NULL;
    rd->job_func = promise_reaction_job;
    rd->async_context = js_dup(ctx->rt->async_context);
    rd->argc = 5;
    rd->argv[0] = js_dup(cap_resolving_funcs[0]);
    rd->argv[1] = js_dup(cap_resolving_funcs[1]);
    rd->argv[3] = JS_UNDEFINED;
    for(i = 0; i < 2; i++) {
        JSValueConst handler = resolve_reject[i];
        if (!JS_IsFunction(ctx, handler) && !JS_IsUninitialized(handler))
            handler = JS_UNDEFINED;
        rd->argv[2 + 2 * i] = js_dup(handler);
    }
    first = js_promise_first(s);
    if (first) {
        list_add_tail(&rd->link, &first->link);
    } else {
        init_list_head(&rd->link);
        s->reactions = (uint64_t)(uintptr_t)rd >> 3;
    }
    s->is_handled = true;
    return 0;
}

/// As `then()`, for the engine itself: makes no promise and asks no property that script can see.
static int js_promise_wait_for(JSContext *ctx, JSValueConst promise, JSValueConst *handlers)
{
    JSValueConst nowhere[2] = { JS_UNDEFINED, JS_UNDEFINED };
    return perform_promise_then(ctx, promise, handlers, nowhere);
}

/// Lets the async function go on when `value`, which is freed, has settled.
static int js_promise_await(JSContext *ctx, JSAsyncFunctionData *s, JSValue value)
{
    JSPromiseData *of;
    JSJobEntry *job = (JSJobEntry *)&s->job, *first;

    assert(!s->job.link.next);
    if (!JS_IsObject(value) && !ctx->rt->promise_hook) {
        JS_REF_COUNT_INC(s);
        s->job.async_context = js_dup(ctx->rt->async_context);
        js_async_queue(ctx, s, value, false);
        return 0;
    }
    if (!js_promise_follows_std(ctx, value)) {
        JSValue promise = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&value), 0);
        JS_FreeValue(ctx, value);
        if (JS_IsException(promise))
            return -1;
        value = promise;
    }
    of = js_promise_of(value);
    JS_REF_COUNT_INC(s);
    s->job.async_context = js_dup(ctx->rt->async_context);
    if (of->promise_state != JS_PROMISE_PENDING) {
        call_promise_rejection_tracker(ctx, value, true);
        js_async_queue(ctx, s, js_dup(of->promise_result), of->promise_state == JS_PROMISE_REJECTED);
    } else {
        first = js_promise_first(of);
        if (first) {
            list_add_tail(&job->link, &first->link);
        } else {
            init_list_head(&job->link);
            of->reactions = (uint64_t)(uintptr_t)job >> 3;
        }
    }
    of->is_handled = true;
    JS_FreeValue(ctx, value);
    return 0;
}

static JSValue js_promise_then(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    JSValue ctor, result_promise, resolving_funcs[2];
    bool have_promise_hook, is_derived;
    JSValueLink link;
    JSPromiseData *s;
    JSRuntime *rt;
    int i, ret;

    s = js_promise_of2(ctx, this_val);
    if (!s)
        return JS_EXCEPTION;

    is_derived = js_promise_follows_std(ctx, this_val);
    ctor = is_derived ? JS_UNDEFINED : JS_SpeciesConstructor(ctx, this_val, JS_UNDEFINED);
    if (JS_IsException(ctor))
        return ctor;
    rt = ctx->rt;
    // always restore, even if js_new_promise_capability callee removes hook
    have_promise_hook = (rt->promise_hook != NULL);
    if (have_promise_hook) {
        link = (JSValueLink){rt->parent_promise, this_val};
        rt->parent_promise = &link;
    }
    if (JS_IsUndefined(ctor) || js_same_value(ctx, ctor, ctx->promise_ctor)) {
        result_promise = js_promise_new_plain(ctx);
        if (!JS_IsException(result_promise)) {
            js_promise_of(result_promise)->is_derived = is_derived;
            resolving_funcs[0] = js_dup(result_promise);
            resolving_funcs[1] = js_dup(result_promise);
        }
    } else {
        result_promise = js_new_promise_capability(ctx, resolving_funcs, ctor);
    }
    if (have_promise_hook)
        rt->parent_promise = link.next;
    JS_FreeValue(ctx, ctor);
    if (JS_IsException(result_promise))
        return result_promise;
    ret = perform_promise_then(ctx, this_val, argv, vc(resolving_funcs));
    for(i = 0; i < 2; i++)
        JS_FreeValue(ctx, resolving_funcs[i]);
    if (ret) {
        JS_FreeValue(ctx, result_promise);
        return JS_EXCEPTION;
    }
    return result_promise;
}

static JSValue js_promise_invoke_then(JSContext *ctx, JSValueConst this_val,
                                      JSValueConst *args)
{
    JSValue then = JS_GetProperty(ctx, this_val, JS_ATOM_then);
    if (JS_IsException(then))
        return then;
    if (!JS_IsFunction(ctx, then)) {
        JS_FreeValue(ctx, then);
        return JS_ThrowTypeError(ctx, "|this|.then is not a function");
    }
    return JS_CallFree(ctx, then, this_val, 2, args);
}

static JSValue js_promise_catch(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    JSValueConst args[2];
    args[0] = JS_UNDEFINED;
    args[1] = argv[0];
    return js_promise_invoke_then(ctx, this_val, args);
}

static JSValue js_promise_finally_value_thunk(JSContext *ctx, JSValueConst this_val,
                                              int argc, JSValueConst *argv,
                                              int magic, JSValueConst *func_data)
{
    if (magic)
        js_leave_async_context(ctx);
    return js_dup(func_data[0]);
}

static JSValue js_promise_finally_thrower(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv,
                                          int magic, JSValueConst *func_data)
{
    if (magic)
        js_leave_async_context(ctx);
    return JS_Throw(ctx, js_dup(func_data[0]));
}

static JSValue js_promise_then_finally_func(JSContext *ctx, JSValueConst this_val,
                                            int argc, JSValueConst *argv,
                                            int magic, JSValueConst *func_data)
{
    JSValueConst ctor = func_data[0];
    JSValueConst onFinally = func_data[1];
    JSValue res, promise, ret, then_func;

    res = JS_Call(ctx, onFinally, JS_UNDEFINED, 0, NULL);
    if (JS_IsException(res))
        return res;
    promise = js_promise_resolve(ctx, ctor, 1, vc(&res), 0);
    JS_FreeValue(ctx, res);
    if (JS_IsException(promise))
        return promise;
    if (magic == 0) {
        then_func = JS_NewCFunctionData(ctx, js_promise_finally_value_thunk, 0,
                                        0, 1, argv);
    } else {
        then_func = JS_NewCFunctionData(ctx, js_promise_finally_thrower, 0,
                                        0, 1, argv);
    }
    if (JS_IsException(then_func)) {
        JS_FreeValue(ctx, promise);
        return then_func;
    }
    ret = JS_InvokeFree(ctx, promise, JS_ATOM_then, 1, vc(&then_func));
    JS_FreeValue(ctx, then_func);
    return ret;
}

/// The handler of a `finally()` that nobody can tell from its promise: calls the function and settles the promise in the
/// same job, as Bun does. The specification has two more promises there, and three more jobs. `func_data` is the
/// function and the promise. Gives JS_UNINITIALIZED when the promise has to wait for what the function returned.
static JSValue js_promise_finally_job(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv,
                                      int magic, JSValueConst *func_data)
{
    JSValueConst handlers[2], results[2] = { func_data[1], func_data[1] };
    JSValue res, then = JS_UNDEFINED, waited = JS_UNDEFINED, thunk, funcs[2];
    int ret;

    res = JS_Call(ctx, func_data[0], JS_UNDEFINED, 0, NULL);
    if (JS_IsException(res))
        return res;
    if (JS_IsObject(res)) {
        if (js_promise_has_std_then(ctx, res)) {
            waited = js_dup(res);
        } else {
            then = JS_GetProperty(ctx, res, JS_ATOM_then);
            if (JS_IsException(then)) {
                JS_FreeValue(ctx, res);
                return JS_EXCEPTION;
            }
            if (JS_IsFunction(ctx, then)) {
                waited = js_promise_new_plain(ctx);
                if (JS_IsException(waited))
                    goto fail;
            }
        }
    }
    if (JS_IsUndefined(waited)) {
        JS_FreeValue(ctx, then);
        JS_FreeValue(ctx, res);
        return magic ? JS_Throw(ctx, js_dup(argv[0])) : js_dup(argv[0]);
    }
    thunk = JS_NewCFunctionData(ctx, magic ? js_promise_finally_thrower : js_promise_finally_value_thunk, 0, 1, 1, argv);
    if (JS_IsException(thunk))
        goto fail;
    handlers[0] = thunk;
    handlers[1] = JS_UNDEFINED;
    ret = perform_promise_then(ctx, waited, handlers, results);
    JS_FreeValue(ctx, thunk);
    if (ret)
        goto fail;
    if (JS_IsFunction(ctx, then)) {
        JSValue called;
        if (js_create_resolving_functions(ctx, funcs, waited) < 0)
            goto fail;
        called = JS_Call(ctx, then, res, 2, vc(funcs));
        if (JS_IsException(called) && !js_is_stopped(ctx)) {
            JSValue error = JS_GetException(ctx);
            called = JS_Call(ctx, funcs[1], JS_UNDEFINED, 1, vc(&error));
            JS_FreeValue(ctx, error);
        }
        JS_FreeValue(ctx, funcs[0]);
        JS_FreeValue(ctx, funcs[1]);
        if (JS_IsException(called))
            goto fail;
        JS_FreeValue(ctx, called);
    }
    JS_FreeValue(ctx, then);
    JS_FreeValue(ctx, waited);
    JS_FreeValue(ctx, res);
    return JS_UNINITIALIZED;
 fail:
    JS_FreeValue(ctx, then);
    JS_FreeValue(ctx, waited);
    JS_FreeValue(ctx, res);
    return JS_EXCEPTION;
}

static JSValue js_promise_finally_directly(JSContext *ctx, JSValueConst promise, JSValueConst on_finally)
{
    JSValueConst data[2], results[2];
    JSValue result = js_promise_new_plain(ctx), handlers[2] = { JS_UNDEFINED, JS_UNDEFINED };
    int i, ret = -1;

    if (JS_IsException(result))
        return result;
    js_promise_of(result)->is_derived = true;
    data[0] = on_finally;
    data[1] = results[0] = results[1] = result;
    for(i = 0; i < 2; i++) {
        handlers[i] = JS_NewCFunctionData(ctx, js_promise_finally_job, 1, i, 2, data);
        if (JS_IsException(handlers[i]))
            goto done;
    }
    ret = perform_promise_then(ctx, promise, vc(handlers), results);
 done:
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    if (ret == 0)
        return result;
    JS_FreeValue(ctx, result);
    return JS_EXCEPTION;
}

static JSValue js_promise_finally(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSValueConst onFinally = argv[0];
    JSValue ctor, ret;
    JSValue then_funcs[2];
    JSValueConst func_data[2];
    int i;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    if (!ctx->rt->promise_hook && js_promise_has_std_then(ctx, this_val)) {
        if (!JS_IsFunction(ctx, onFinally))
            return js_promise_then(ctx, this_val, 2, (JSValueConst[]){ onFinally, onFinally });
        if (js_promise_follows_std(ctx, this_val))
            return js_promise_finally_directly(ctx, this_val, onFinally);
    }
    ctor = JS_SpeciesConstructor(ctx, this_val, ctx->promise_ctor);
    if (JS_IsException(ctor))
        return ctor;
    if (!JS_IsFunction(ctx, onFinally)) {
        then_funcs[0] = js_dup(onFinally);
        then_funcs[1] = js_dup(onFinally);
    } else {
        func_data[0] = ctor;
        func_data[1] = onFinally;
        for(i = 0; i < 2; i++) {
            then_funcs[i] = JS_NewCFunctionData(ctx, js_promise_then_finally_func, 1, i, 2, func_data);
            if (JS_IsException(then_funcs[i])) {
                if (i == 1)
                    JS_FreeValue(ctx, then_funcs[0]);
                JS_FreeValue(ctx, ctor);
                return JS_EXCEPTION;
            }
        }
    }
    JS_FreeValue(ctx, ctor);
    ret = js_promise_invoke_then(ctx, this_val, vc(then_funcs));
    JS_FreeValue(ctx, then_funcs[0]);
    JS_FreeValue(ctx, then_funcs[1]);
    return ret;
}

static const JSCFunctionListEntry js_promise_funcs[] = {
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_resolve], 1, js_promise_resolve, 0 ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_reject], 1, js_promise_resolve, 1 ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_race], 1, js_promise_race ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_all], 1, js_promise_all, PROMISE_MAGIC_all ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_allSettled], 1, js_promise_all, PROMISE_MAGIC_allSettled ),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_any], 1, js_promise_all, PROMISE_MAGIC_any ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_withResolvers], 0, js_promise_withResolvers ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_Symbol_species], js_get_this, NULL),
};

static const JSCFunctionListEntry js_promise_late_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_try], 1, js_promise_try ),
};

static const JSCFunctionListEntry js_promise_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_then], 2, js_promise_then ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_catch], 1, js_promise_catch ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_finally], 1, js_promise_finally ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "Promise", JS_PROP_CONFIGURABLE ),
};

