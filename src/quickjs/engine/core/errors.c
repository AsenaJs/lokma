JSValue JS_GetGlobalObject(JSContext *ctx)
{
    return js_dup(ctx->global_obj);
}

/* WARNING: obj is freed */
/// An error that could not be made is JS_EXCEPTION, and what is pending then stays: it says why, or it is a stop.
JSValue JS_Throw(JSContext *ctx, JSValue obj)
{
    JSRuntime *rt = ctx->rt;
    if (unlikely(JS_IsException(obj)))
        return JS_EXCEPTION;
    JS_FreeValue(ctx, rt->current_exception);
    rt->current_exception = obj;
    set_value(ctx, &rt->exception_async_context,
              JS_IsUninitialized(obj) ? JS_UNDEFINED : js_dup(rt->async_context));
    return JS_EXCEPTION;
}

JSValue JS_GetExceptionAsyncContext(JSRuntime *rt)
{
    return js_dup(rt->exception_async_context);
}

/// Throws on what was thrown in another async context, which stays the one of the error.
static JSValue js_throw_from(JSContext *ctx, JSValue obj, JSValue async_context)
{
    JS_Throw(ctx, obj);
    set_value(ctx, &ctx->rt->exception_async_context, async_context);
    return JS_EXCEPTION;
}

typedef struct JSThrown {
    WriteBarrier value;
    WriteBarrier async_context;
} JSThrown;

static void js_thrown_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSThrown *thrown = JS_VALUE_GET_OBJ(val)->u.opaque;
    if (thrown) {
        WriteBarrier_destroy(rt, &thrown->value);
        WriteBarrier_destroy(rt, &thrown->async_context);
        js_free_rt(rt, thrown);
    }
}

static void js_thrown_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSThrown *thrown = JS_VALUE_GET_OBJ(val)->u.opaque;
    if (thrown) {
        WriteBarrier_mark(rt, &thrown->value, mark_func);
        WriteBarrier_mark(rt, &thrown->async_context, mark_func);
    }
}

/// What a `finally` block keeps on the stack while it runs: the error with its async context, for the block may make another one current. No script sees the pair.
static JSValue js_keep_thrown(JSContext *ctx, JSValue value)
{
    JSRuntime *rt = ctx->rt;
    JSThrown *thrown;
    JSValue pair;

    pair = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_THROWN);
    if (JS_IsException(pair))
        goto fail;
    thrown = js_malloc(ctx, sizeof(*thrown));
    if (!thrown) {
        JS_FreeValue(ctx, pair);
        goto fail;
    }
    WriteBarrier_initialize(&thrown->value, JS_UNDEFINED);
    WriteBarrier_initialize(&thrown->async_context, JS_UNDEFINED);
    JS_VALUE_GET_OBJ(pair)->u.opaque = thrown;
    WriteBarrier_setOwned(rt, &thrown->value, JS_VALUE_GET_OBJ(pair), value);
    WriteBarrier_set(rt, &thrown->async_context, JS_VALUE_GET_OBJ(pair), rt->exception_async_context);
    return pair;
 fail:
    JS_FreeValue(ctx, JS_GetException(ctx));
    return value;
}

static JSValue js_throw_kept(JSContext *ctx, JSValue kept)
{
    JSThrown *thrown;
    JSValue value, async_context;

    if (!JS_IsObject(kept) || JS_VALUE_GET_OBJ(kept)->class_id != JS_CLASS_THROWN)
        return JS_Throw(ctx, kept);
    thrown = JS_VALUE_GET_OBJ(kept)->u.opaque;
    value = js_dup(WriteBarrier_get(&thrown->value));
    async_context = js_dup(WriteBarrier_get(&thrown->async_context));
    JS_FreeValue(ctx, kept);
    return js_throw_from(ctx, value, async_context);
}

/* return the pending exception (cannot be called twice). */
static void js_count_from(JSRuntime *rt, int counter);

/// If nothing of the script runs any more, the host has the stop that it wanted, and the counting begins anew.
static no_inline __attribute__((cold)) void js_stop_is_taken(JSRuntime *rt, JSValueConst taken)
{
    if (!rt->current_stack_frame && JS_IsUncatchableError(taken)) {
        rt->asks_again = false;
        rt->stopped_host = NULL;
        js_count_from(rt, JS_INTERRUPT_COUNTER_INIT);
    }
}

JSValue JS_GetException(JSContext *ctx)
{
    JSValue val;
    JSRuntime *rt = ctx->rt;
    val = rt->current_exception;
    rt->current_exception = JS_UNINITIALIZED;
    set_value(ctx, &rt->exception_async_context, JS_UNDEFINED);
    if (unlikely(rt->asks_again))
        js_stop_is_taken(rt, val);
    return val;
}

bool JS_HasException(JSContext *ctx)
{
    return !JS_IsUninitialized(ctx->rt->current_exception);
}

static void dbuf_put_leb128(DynBuf *s, uint32_t v)
{
    uint32_t a;
    for(;;) {
        a = v & 0x7f;
        v >>= 7;
        if (v != 0) {
            dbuf_putc(s, a | 0x80);
        } else {
            dbuf_putc(s, a);
            break;
        }
    }
}

static void dbuf_put_sleb128(DynBuf *s, int32_t v1)
{
    uint32_t v = v1;
    dbuf_put_leb128(s, (2 * v) ^ -(v >> 31));
}

static int get_leb128(uint32_t *pval, const uint8_t *buf,
                      const uint8_t *buf_end)
{
    const uint8_t *ptr = buf;
    uint32_t v, a, i;
    v = 0;
    for(i = 0; i < 5; i++) {
        if (unlikely(ptr >= buf_end))
            break;
        a = *ptr++;
        v |= (a & 0x7f) << (i * 7);
        if (!(a & 0x80)) {
            *pval = v;
            return ptr - buf;
        }
    }
    *pval = 0;
    return -1;
}

static int get_sleb128(int32_t *pval, const uint8_t *buf,
                       const uint8_t *buf_end)
{
    int ret;
    uint32_t val;
    ret = get_leb128(&val, buf, buf_end);
    if (ret < 0) {
        *pval = 0;
        return -1;
    }
    *pval = (val >> 1) ^ -(val & 1);
    return ret;
}

/// `is_lent`: the text is not copied. `buf` outlives the runtime's last function and has a zero behind the text.
static JSSourceText *js_new_source_text2(JSContext *ctx, const char *buf,
                                         size_t len, bool is_lent)
{
    JSSourceText *text;

    if (len > INT32_MAX) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    text = js_malloc(ctx, sizeof(*text) + (is_lent ? 0 : len + 1));
    if (!text)
        return NULL;
    text->ref_count = 1;
    text->len = len;
    text->script = JS_ATOM_NULL;
    text->buf = buf;
    if (!is_lent) {
        char *own = (char *)(text + 1);
        memcpy(own, buf, len);
        own[len] = '\0';
        text->buf = own;
    }
    return text;
}

static JSSourceText *js_new_source_text(JSContext *ctx, const char *buf,
                                        size_t len)
{
    return js_new_source_text2(ctx, buf, len, false);
}

static void js_free_source_text(JSRuntime *rt, JSSourceText *text)
{
    if (text && --text->ref_count == 0) {
        JS_FreeAtomRT(rt, text->script);
        js_free_rt(rt, text);
    }
}

/// The position of an instruction. What comes before the first position of a function has that one, as in JavaScriptCore.
static int find_line_num(JSContext *ctx, JSFunctionBytecode *b,
                         uint32_t pc_value, int *col)
{
    const uint8_t *p_end, *p;
    int new_line_num, new_col_num, line_num, col_num, pc, ret;
    int32_t v;
    unsigned int op;
    bool is_first = true;

    *col = b->col_num;
    p = b->pc2line_buf;
    if (!p)
        goto fail;
    p_end = p + js_pc2line_len(b);
    pc = 0;
    line_num = b->line_num;
    col_num = b->col_num;
    while (p < p_end) {
        op = *p++;
        if (op == 0) {
            uint32_t val;
            ret = get_leb128(&val, p, p_end);
            if (ret < 0)
                goto fail;
            pc += val;
            p += ret;
            ret = get_sleb128(&v, p, p_end);
            if (ret < 0)
                goto fail;
            p += ret;
            new_line_num = line_num + v;
        } else {
            op -= PC2LINE_OP_FIRST;
            pc += (op / PC2LINE_RANGE);
            new_line_num = line_num + (op % PC2LINE_RANGE) + PC2LINE_BASE;
        }
        ret = get_sleb128(&v, p, p_end);
        if (ret < 0)
            goto fail;
        p += ret;
        new_col_num = col_num + v;
        if (pc_value < pc && !is_first)
            break;
        line_num = new_line_num;
        col_num = new_col_num;
        if (pc_value < pc)
            break;
        is_first = false;
    }
    *col = col_num;
    return line_num;
fail:
    /* should never happen */
    return b->line_num;
}

/// Where a call begins that `pc` is in: `new` of a `new X()`, whose own position is the one of `X`.
static int js_find_call_start(JSContext *ctx, JSFunctionBytecode *b,
                              uint32_t pc, int *col)
{
    const uint8_t *code = b->byte_code_buf;

    if (pc + 2 < b->byte_code_len &&
        (code[pc] == OP_call_constructor ||
         (code[pc] == OP_apply && get_u16(code + pc + 1) == 1)))
        pc++;
    return find_line_num(ctx, b, pc, col);
}

/* in order to avoid executing arbitrary code during the stack trace
   generation, we only look at simple 'name' properties containing a
   string. */
static const char *get_func_name(JSContext *ctx, JSValueConst func)
{
    JSProperty *pr;
    JSShapeProperty *prs;
    JSValue val;

    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT)
        return NULL;
    prs = find_own_property(&pr, JS_VALUE_GET_OBJ(func), JS_ATOM_name);
    if (!prs)
        return NULL;
    if ((prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
        return NULL;
    val = pr->u.value;
    if (JS_VALUE_GET_TAG(val) != JS_TAG_STRING)
        return NULL;
    return JS_ToCString(ctx, val);
}

/// The name of a function that runs. A callback inside of a loop of the engine has code and no object.
static const char *js_name_of_running(JSContext *ctx, const JSWalk *walk)
{
    if (!walk->code || !JS_IsUndefined(walk->function))
        return get_func_name(ctx, walk->function);
    return walk->code->func_name ? JS_AtomToCString(ctx, walk->code->func_name) : NULL;
}

void JS_SetAtomicsWaitParking(JSRuntime *rt, bool (*park)(void), void (*unpark)(void))
{
    rt->atomics_park = park;
    rt->atomics_unpark = unpark;
}

void JS_SetAtomicsWaitAsync(JSRuntime *rt, JSCFunction *func)
{
    rt->atomics_wait_async = func;
}

void JS_SetHostBacktrace(JSRuntime *rt, JSHostBacktraceFunc *func)
{
    rt->host_backtrace = func;
}

/* Note: it is important that no exception is returned by this function */
static bool can_add_backtrace(JSValueConst obj)
{
    JSObject *p;
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return false;
    p = JS_VALUE_GET_OBJ(obj);
    if (p->class_id != JS_CLASS_DOM_EXCEPTION)
        return false;
    if (find_own_property1(p, JS_ATOM_stack))
        return false;
    return true;
}

/* Note: it is important that no exception is returned by this function */
static bool can_store_error_stack(JSValueConst obj)
{
    JSObject *p;
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return false;
    p = JS_VALUE_GET_OBJ(obj);
    if (p->class_id != JS_CLASS_ERROR)
        return false;
    if (!JS_IsUndefined(WriteBarrier_get(&p->u.object_data)))
        return false;
    if (find_own_property1(p, JS_ATOM_stack))
        return false;
    return true;
}

#define JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL (1 << 0)
/* only taken into account if filename is provided */
#define JS_BACKTRACE_FLAG_SINGLE_LEVEL     (1 << 1)
#define JS_BACKTRACE_FLAG_FILTER_FUNC      (1 << 2)

static bool js_is_async_function_frame(JSStackFrame *sf)
{
    JSObject *p;

    p = JS_VALUE_GET_OBJ(sf->cur_func);
    if (!js_class_has_bytecode(p->class_id))
        return false;
    if (!sf->cur_gc_obj)
        return false;
    return JS_GC_OBJ_TYPE_ASYNC_FUNCTION == JS_GC_TYPE(sf->cur_gc_obj);
}

static inline JSPromiseData *js_promise_of(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(v)->class_id != JS_CLASS_PROMISE)
        return NULL;
    return &JS_VALUE_GET_OBJ(v)->u.promise;
}

_Static_assert(JS_PROMISE_PENDING == 0 && sizeof(JSPromiseData) <= 24, "a promise begins with zeros and is no larger than a function");

static inline JSJobEntry *js_promise_first(const JSPromiseData *s)
{
    return (JSJobEntry *)(uintptr_t)((uint64_t)s->reactions << 3);
}

/// The suspended async function behind the handler of its job. Such a handler is no function: it is the state itself, under the tag of
/// the other value that no script ever sees.
static inline JSAsyncFunctionData *js_async_handler(JSValueConst handler)
{
    if (JS_VALUE_GET_TAG(handler) != JS_TAG_FUNCTION_BYTECODE || JS_GC_TYPE(JS_VALUE_GET_PTR(handler)) != JS_GC_OBJ_TYPE_ASYNC_FUNCTION)
        return NULL;
    return JS_VALUE_GET_PTR(handler);
}

// find the async function that's awaiting a promise from the
// async funtion in |sf|, or NULL if there is more than one awaiter
static JSStackFrame *js_async_caller_frame(JSStackFrame *sf)
{
    JSJobEntry *rd;
    JSAsyncFunctionData *s;
    JSPromiseData *pd;

    if (!js_is_async_function_frame(sf))
        return NULL;
    s = container_of(sf->cur_gc_obj, JSAsyncFunctionData, header);
    pd = js_promise_of(s->resolving_funcs[0]);
    if (!pd || pd->promise_state != JS_PROMISE_PENDING)
        return NULL;
    rd = js_promise_first(pd);
    if (!rd || rd->link.next != &rd->link) // exactly one awaiter
        return NULL;
    s = js_async_handler_of(rd);
    if (!s || !s->is_active)
        return NULL;
    return &s->func_state.frame;
}

/// Whether this is the error that JS_ThrowOutOfMemory() makes, or the null that it throws when there is no memory for one.
static bool js_is_out_of_memory_error(JSValueConst val)
{
    static const char text[] = "Out of memory";
    JSProperty *pr;
    JSShapeProperty *prs;
    JSString *message;

    if (JS_IsNull(val))
        return true;
    if (!JS_IsError(val))
        return false;
    prs = find_own_property(&pr, JS_VALUE_GET_OBJ(val), JS_ATOM_message);
    if (!prs || (prs->flags & JS_PROP_TMASK) || JS_VALUE_GET_TAG(pr->u.value) != JS_TAG_STRING)
        return false;
    message = JS_VALUE_GET_STRING(pr->u.value);
    return !message->is_wide_char && message->len == sizeof(text) - 1 && !memcmp(str8(message), text, sizeof(text) - 1);
}

static void js_make_backtrace(JSContext *ctx, JSValueConst error_val,
                              JSValueConst filter_func, const char *filename,
                              int line_num, int col_num, int backtrace_flags);

/// Whether the exception that is pending is one of these.
static bool js_ran_out_of_memory(JSContext *ctx)
{
    return JS_HasException(ctx) && js_is_out_of_memory_error(ctx->rt->current_exception);
}

/// Gives an error its stack. An error that says out of memory, and one that ends the script, do without it when there is no memory for it. In
/// place of any other error stands one of out of memory then, and the answer is -1. So it is when the host wants a stop meanwhile.
static int build_backtrace(JSContext *ctx, JSValueConst error_val,
                           JSValueConst filter_func, const char *filename,
                           int line_num, int col_num, int backtrace_flags)
{
    JSRuntime *rt = ctx->rt;
    uint32_t count = rt->out_of_memory_count;
    bool was_stopped = JS_IsUncatchableError(rt->current_exception);

    js_make_backtrace(ctx, error_val, filter_func, filename, line_num, col_num, backtrace_flags);
    if (unlikely(JS_IsUncatchableError(rt->current_exception)) && !was_stopped)
        return -1;
    if (likely(rt->out_of_memory_count == count) || JS_IsUncatchableError(rt->current_exception)
    ||  js_is_out_of_memory_error(rt->current_exception))
        return 0;
    JS_ThrowOutOfMemory(ctx);
    return -1;
}

static JSValue js_function_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);

/// `Function.prototype.call` and `apply` only hand on to the function that is meant. A stack never shows them, so machine code can leave them out.
static bool js_only_hands_on(JSValueConst function)
{
    const JSObject *p = JS_VALUE_GET_OBJ(function);
    return JS_VALUE_GET_TAG(function) == JS_TAG_OBJECT && p->class_id == JS_CLASS_C_FUNCTION
        && (p->u.cfunc.c_function.generic == js_function_call || (p->u.cfunc.c_function.generic_magic == js_function_apply && !p->u.cfunc.magic));
}

/* if filename != NULL, an additional level is added with the filename
   and line number information (used for parse error). */
static void js_make_backtrace(JSContext *ctx, JSValueConst error_val,
                              JSValueConst filter_func, const char *filename,
                              int line_num, int col_num, int backtrace_flags)
{
    JSStackFrame *sf_async;
    JSWalk walk, next;
    JSValue stack, prepare, saved_exception, saved_context, error_obj;
    DynBuf dbuf;
    const char *func_name_str;
    const char *str1;
    JSObject *p;
    JSFunctionBytecode *b;
    bool backtrace_barrier, has_prepare, has_filter_func, is_lost = false;
    bool is_async, in_async;
    JSRuntime *rt;
    JSCallSiteData csd[64];
    uint32_t i;
    double d;
    int stack_trace_limit;
    uint32_t count;

    rt = ctx->rt;
    count = rt->out_of_memory_count;
    if (rt->in_build_stack_trace)
        return;
    if (rt->host_backtrace) {
        rt->host_backtrace(ctx, error_val, filename, line_num, col_num,
                           backtrace_flags & JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL);
        return;
    }
    rt->in_build_stack_trace = true;
    error_obj = js_dup(error_val);

    // Save exception because conversion to double may fail.
    saved_context = JS_GetExceptionAsyncContext(rt);
    saved_exception = JS_GetException(ctx);

    // Extract stack trace limit.
    // Ignore error since it sets d to NAN anyway.
    // coverity[check_return]
    if (JS_IsUncatchableError(error_val) && !JS_IsNumber(ctx->error_stack_trace_limit))
        d = 10;
    else
        JS_ToFloat64(ctx, &d, ctx->error_stack_trace_limit);
    if (isnan(d) || d < 0.0)
        stack_trace_limit = 0;
    else if (d > INT32_MAX)
        stack_trace_limit = INT32_MAX;
    else
        stack_trace_limit = fabs(d);

    stack_trace_limit = min_int(stack_trace_limit, countof(csd));
    stack_trace_limit = max_int(stack_trace_limit, 0);
    has_prepare = false;
    has_filter_func = backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC;
    i = 0;

    if (!JS_IsNull(ctx->error_ctor) && !JS_IsUncatchableError(error_val)) {
        has_prepare = JS_IsFunction(ctx, ctx->error_prepare_stack);
        if (has_prepare)
            prepare = js_dup(ctx->error_prepare_stack);
    }

    if (has_prepare) {
        if (stack_trace_limit == 0)
            goto done;
        if (filename)
            js_new_callsite_data2(ctx, &csd[i++], filename, line_num, col_num);
    } else {
        js_dbuf_init(ctx, &dbuf);
        if (stack_trace_limit == 0)
            goto done;
        if (filename) {
            i++;
            dbuf_printf(&dbuf, "    at %s", filename);
            if (line_num != -1)
                dbuf_printf(&dbuf, ":%d:%d", line_num, col_num);
            dbuf_putc(&dbuf, '\n');
        }
    }

    if (filename && (backtrace_flags & JS_BACKTRACE_FLAG_SINGLE_LEVEL))
        goto done;

    walk = js_walk_begin(rt);

    /* Find the frame we want to start from. Note that when a filter is used the filter
       function will be the first, but we also specify we want to skip the first one. */
    if (has_filter_func) {
        for (JSWalk at = walk; at.frame && i < stack_trace_limit; js_walk_next(&at)) {
            if (js_same_value(ctx, at.function, filter_func) && !js_only_hands_on(filter_func)) {
                walk = at;
                break;
            }
        }
    }

    // find async functions that are awaiting the outermost async function's
    // promise; don't run JS code here, it can change the promise graph
    sf_async = NULL;
    in_async = false;
    for (; walk.frame && i < stack_trace_limit; walk = next) {
        is_async = in_async;
        next = walk;
        if (in_async) {
            js_walk_to(&next, js_async_caller_frame(walk.frame));
        } else {
            if (js_is_async_function_frame(walk.frame))
                sf_async = walk.frame;
            js_walk_next(&next);
            if (!next.frame && sf_async) {
                js_walk_to(&next, js_async_caller_frame(sf_async));
                in_async = true;
            }
        }

        if (backtrace_flags & JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL) {
            backtrace_flags &= ~JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL;
            continue;
        }
        if (js_only_hands_on(walk.function))
            continue;

        b = walk.code;
        backtrace_barrier = b && b->backtrace_barrier;

        if (has_prepare) {
            js_new_callsite_data(ctx, &csd[i], &walk);
        } else {
            /* func_name_str is UTF-8 encoded if needed */
            func_name_str = js_name_of_running(ctx, &walk);
            if (!func_name_str || func_name_str[0] == '\0')
                str1 = "<anonymous>";
            else
                str1 = func_name_str;
            dbuf_putstr(&dbuf, is_async ? "    at async " : "    at ");
            dbuf_putstr(&dbuf, str1);
            JS_FreeCString(ctx, func_name_str);

            if (b && walk.pc) {
                const char *atom_str;
                int line_num1, col_num1;

                line_num1 = find_line_num(ctx, b, js_walk_position(&walk), &col_num1);
                atom_str = b->filename ? JS_AtomToCString(ctx, b->filename) : NULL;
                dbuf_printf(&dbuf, " (%s", atom_str ? atom_str : "<null>");
                JS_FreeCString(ctx, atom_str);
                if (line_num1 != -1)
                    dbuf_printf(&dbuf, ":%d:%d", line_num1, col_num1);
                dbuf_putc(&dbuf, ')');
            } else if (b) {
                // FIXME(bnoordhuis) Missing `sf->cur_pc = pc` in bytecode
                // handler in JS_CallInternal. Almost never user observable
                // except with intercepting JS proxies that throw exceptions.
                dbuf_printf(&dbuf, " (missing)");
            } else {
                dbuf_printf(&dbuf, " (native)");
            }
            dbuf_putc(&dbuf, '\n');
        }
        i++;

        /* stop backtrace if JS_EVAL_FLAG_BACKTRACE_BARRIER was used */
        if (backtrace_barrier)
            break;
    }
 done:
    if (has_prepare) {
        int j = 0, k;
        stack = JS_NewArray(ctx);
        if (JS_IsException(stack)) {
            stack = JS_NULL;
        } else {
            for (; j < i; j++) {
                JSValue v = js_new_callsite(ctx, &csd[j]);
                if (JS_IsException(v))
                    break;
                if (JS_DefinePropertyValueUint32(ctx, stack, j, v, JS_PROP_C_W_E) < 0)
                    break;
            }
        }
        // Clear the csd's we didn't use in case of error.
        for (k = j; k < i; k++) {
            JS_FreeValue(ctx, csd[k].filename);
            JS_FreeValue(ctx, csd[k].func);
            JS_FreeValue(ctx, csd[k].func_name);
        }
        JSValueConst args[] = {
            error_obj,
            stack,
        };
        is_lost = rt->out_of_memory_count != count;
        JSValue stack2 = is_lost || js_is_stopped(ctx) ? JS_EXCEPTION : JS_Call(ctx, prepare, ctx->error_ctor, countof(args), args);
        is_lost = rt->out_of_memory_count != count;
        JS_FreeValue(ctx, stack);
        if (JS_IsException(stack2))
            stack = JS_NULL;
        else
            stack = stack2;
        JS_FreeValue(ctx, prepare);
    } else {
        stack = dbuf_error(&dbuf) ? JS_EXCEPTION : JS_NewStringLen(ctx, (char *)dbuf.buf, dbuf.size);
        dbuf_free(&dbuf);
        is_lost = JS_IsException(stack);
        if (is_lost)
            stack = JS_NULL;
    }

    if (JS_IsUndefined(ctx->error_back_trace) && !is_lost)
        ctx->error_back_trace = js_dup(stack);
    if (has_filter_func && !is_lost) {
        // Error.captureStackTrace(): own property, target need not be an Error
        JS_DefinePropertyValue(ctx, error_obj, JS_ATOM_stack, stack,
                               JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    } else if (!has_filter_func && can_store_error_stack(error_obj)) {
        /* genuine Error instance: store as the [[ErrorData]] stack value */
        p = JS_VALUE_GET_OBJ(error_obj);
        WriteBarrier_setOwned(ctx->rt, &p->u.object_data, p, stack);
    } else if (!is_lost && can_add_backtrace(error_obj)) {
        /* DOMException and the like keep an own "stack" data property */
        JS_DefinePropertyValue(ctx, error_obj, JS_ATOM_stack, stack,
                               JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    } else {
        JS_FreeValue(ctx, stack);
    }
    if (unlikely(JS_IsUncatchableError(rt->current_exception)) && !JS_IsUncatchableError(saved_exception)) {
        JS_FreeValue(ctx, saved_exception);
        JS_FreeValue(ctx, saved_context);
    } else {
        js_throw_from(ctx, saved_exception, saved_context);
    }

    JS_FreeValue(ctx, error_obj);
    rt->in_build_stack_trace = false;
}

JSValue JS_NewError(JSContext *ctx)
{
    JSValue obj = JS_NewObjectClass(ctx, JS_CLASS_ERROR);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, 0)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue js_make_error_len(JSContext *ctx, JSErrorEnum error_num,
                                 bool add_backtrace, const char *message,
                                 size_t len)
{
    JSValue obj, msg;

    if (error_num == JS_PLAIN_ERROR) {
        obj = JS_NewObjectClass(ctx, JS_CLASS_ERROR);
    } else {
        obj = JS_NewObjectProtoClass(ctx, ctx->native_error_proto[error_num],
                                     JS_CLASS_ERROR);
    }
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    msg = JS_NewStringLen(ctx, message, len);
    if (JS_IsException(msg)
    ||  JS_DefinePropertyValue(ctx, obj, JS_ATOM_message, msg,
                               JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
    ||  (add_backtrace && build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, 0))) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue JS_MakeError2(JSContext *ctx, JSErrorEnum error_num,
                             bool add_backtrace, const char *message)
{
    return js_make_error_len(ctx, error_num, add_backtrace, message,
                             strlen(message));
}

#include "../error-texts.h"

static JSValue JS_PRINTF_FORMAT_ATTR(4, 0)
JS_MakeError(JSContext *ctx, JSErrorEnum error_num, bool add_backtrace,
             JS_PRINTF_FORMAT const char *fmt, va_list ap)
{
    char buf[256];

    vsnprintf(buf, sizeof(buf), js_error_text(fmt), ap);
    return JS_MakeError2(ctx, error_num, add_backtrace, buf);
}

/// No error of the engine takes the place of a stop: whoever answers a failure with an error of his own need not ask why it failed.
/* fmt and arguments may be pure ASCII or UTF-8 encoded contents */
static JSValue JS_PRINTF_FORMAT_ATTR(4, 0)
JS_ThrowError2(JSContext *ctx, JSErrorEnum error_num, bool add_backtrace,
               JS_PRINTF_FORMAT const char *fmt, va_list ap)
{
    JSValue obj;

    if (unlikely(js_is_stopped(ctx)) || (!ctx->rt->in_out_of_memory && unlikely(js_ran_out_of_memory(ctx))))
        return JS_EXCEPTION;
    obj = JS_MakeError(ctx, error_num, add_backtrace, fmt, ap);
    if (unlikely(JS_IsException(obj))) {
        if (!ctx->rt->in_out_of_memory && JS_HasException(ctx))
            return JS_EXCEPTION;
        /* out of memory: throw JS_NULL to avoid recursing */
        obj = JS_NULL;
    }
    return JS_Throw(ctx, obj);
}

static JSValue JS_PRINTF_FORMAT_ATTR(3, 0)
JS_ThrowError(JSContext *ctx, JSErrorEnum error_num,
              JS_PRINTF_FORMAT const char *fmt, va_list ap)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf;
    bool add_backtrace;

    /* the backtrace is added later if called from a bytecode function */
    sf = rt->current_stack_frame;
    add_backtrace = !rt->in_out_of_memory &&
        (!sf || (JS_GetFunctionBytecode(sf->cur_func) == NULL));
    return JS_ThrowError2(ctx, error_num, add_backtrace, fmt, ap);
}

#define JS_ERROR_MAP(X)     \
    X(Internal, INTERNAL)   \
    X(Plain, PLAIN)         \
    X(Range, RANGE)         \
    X(Reference, REFERENCE) \
    X(Syntax, SYNTAX)       \
    X(Type, TYPE)           \

#define X(lc, uc)   \
    JSValue JS_PRINTF_FORMAT_ATTR(2, 3)                                 \
    JS_New##lc##Error(JSContext *ctx,                                   \
                      JS_PRINTF_FORMAT const char *fmt, ...)            \
    {                                                                   \
        JSValue val;                                                    \
        va_list ap;                                                     \
                                                                        \
        va_start(ap, fmt);                                              \
        val = JS_MakeError(ctx, JS_##uc##_ERROR,                        \
                           /*add_backtrace*/true, fmt, ap);             \
        va_end(ap);                                                     \
        if (JS_##uc##_ERROR == JS_INTERNAL_ERROR)                       \
            js_set_uncatchable_error(val, true);                        \
        return val;                                                     \
    }                                                                   \
    JSValue JS_PRINTF_FORMAT_ATTR(2, 3)                                 \
    JS_Throw##lc##Error(JSContext *ctx,                                 \
                        JS_PRINTF_FORMAT const char *fmt, ...)          \
    {                                                                   \
        JSValue val;                                                    \
        va_list ap;                                                     \
                                                                        \
        va_start(ap, fmt);                                              \
        val = JS_ThrowError(ctx, JS_##uc##_ERROR, fmt, ap);             \
        va_end(ap);                                                     \
        if (JS_##uc##_ERROR == JS_INTERNAL_ERROR)                       \
            js_set_uncatchable_error(ctx->rt->current_exception, true); \
        return val;                                                     \
    }                                                                   \

JS_ERROR_MAP(X)

#undef X
#undef JS_ERROR_MAP

static int JS_PRINTF_FORMAT_ATTR(3, 4) JS_ThrowTypeErrorOrFalse(JSContext *ctx, int flags, JS_PRINTF_FORMAT const char *fmt, ...)
{
    va_list ap;

    if ((flags & JS_PROP_THROW) ||
        ((flags & JS_PROP_THROW_STRICT) && is_strict_mode(ctx))) {
        va_start(ap, fmt);
        JS_ThrowError(ctx, JS_TYPE_ERROR, fmt, ap);
        va_end(ap);
        return -1;
    } else {
        return false;
    }
}

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#endif // __GNUC__
static JSValue JS_ThrowTypeErrorAtom(JSContext *ctx, const char *fmt, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JS_AtomGetStr(ctx, buf, sizeof(buf), atom);
    return JS_ThrowTypeError(ctx, fmt, buf);
}

static JSValue JS_ThrowSyntaxErrorAtom(JSContext *ctx, const char *fmt, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JS_AtomGetStr(ctx, buf, sizeof(buf), atom);
    return JS_ThrowSyntaxError(ctx, fmt, buf);
}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop // ignored "-Wformat-nonliteral"
#endif // __GNUC__

/// For the text of an error. Running out of memory stays pending, and JS_ThrowError2() keeps it.
static void js_copy_function_name(JSContext *ctx, JSValueConst func, char *buf, size_t size)
{
    JSProperty *pr;
    JSShapeProperty *prs;
    const char *str;

    buf[0] = '\0';
    if (!JS_IsObject(func))
        return;
    prs = find_own_property(&pr, JS_VALUE_GET_OBJ(func), JS_ATOM_name);
    if (!prs || (prs->flags & JS_PROP_TMASK) || !JS_IsString(pr->u.value))
        return;
    str = JS_ToCString(ctx, pr->u.value);
    if (!str)
        return;
    js__pstrcpy(buf, size, strncmp(str, "get ", 4) ? str : str + 4);
    JS_FreeCString(ctx, str);
}

static void js_get_builtin_name(JSContext *ctx, char *buf, size_t size)
{
    JSStackFrame *sf = ctx->rt->current_stack_frame;
    js_copy_function_name(ctx, sf ? sf->cur_func : JS_UNDEFINED, buf, size);
}

static JSValue js_throw_in_builtin(JSContext *ctx, const char *prefix,
                                   const char *text)
{
    char name[64];
    js_get_builtin_name(ctx, name, sizeof(name));
    return JS_ThrowTypeError(ctx, "%s.%s %s", prefix, name, text);
}

static JSValue js_throw_without_new(JSContext *ctx)
{
    char name[64];
    js_get_builtin_name(ctx, name, sizeof(name));
    if (!strcmp(name, "Promise"))
        return JS_ThrowTypeError(ctx, "Cannot call a constructor Promise without |new|");
    return JS_ThrowTypeError(ctx, "calling %s constructor without new is invalid",
                             strcmp(name, "SharedArrayBuffer") ? name : "ArrayBuffer");
}

static int JS_ThrowTypeErrorReadOnly(JSContext *ctx, int flags, JSAtom atom)
{
    if ((flags & JS_PROP_THROW) ||
        ((flags & JS_PROP_THROW_STRICT) && is_strict_mode(ctx))) {
        JS_ThrowTypeError(ctx, "Attempted to assign to readonly property.");
        return -1;
    } else {
        return false;
    }
}

JSValue JS_ThrowOutOfMemory(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    rt->out_of_memory_count++;
    if (!rt->in_out_of_memory) {
        rt->in_out_of_memory = true;
        JS_ThrowRangeError(ctx, "Out of memory");
        rt->in_out_of_memory = false;
    }
    return JS_EXCEPTION;
}

static JSValue JS_ThrowStringTooLong(JSContext *ctx)
{
    return JS_ThrowRangeError(ctx, "Out of memory");
}

static JSValue JS_ThrowStackOverflow(JSContext *ctx)
{
    return JS_ThrowRangeError(ctx, "Maximum call stack size exceeded");
}

static JSValue JS_ThrowTypeErrorNotAConstructor(JSContext *ctx,
                                                JSValueConst func_obj);
static JSValue JS_ThrowTypeErrorNotAFunction(JSContext *ctx, JSValueConst func);
static JSValue js_throw_evaluating(JSContext *ctx, const char *text);
static JSValue js_throw_not_an_object(JSContext *ctx, JSValueConst val,
                                      JSAtom prop);
static JSValue js_throw_not_an_object_text(JSContext *ctx, JSValueConst val,
                                           const char *text);
static JSValue js_throw_no_member(JSContext *ctx, JSValueConst val,
                                  JSValueConst key);
static JSValue js_throw_not_iterable(JSContext *ctx, JSValueConst val);
static JSValue js_throw_to_object(JSContext *ctx, JSValueConst val);
static JSValue js_throw_invalid_right_side(JSContext *ctx, JSValueConst val,
                                           const char *word, const char *text);

static JSValue JS_ThrowTypeErrorNotAnObject(JSContext *ctx)
{
    return JS_ThrowTypeError(ctx, "not an object");
}

static JSValue JS_ThrowTypeErrorNotASymbol(JSContext *ctx)
{
    return JS_ThrowTypeError(ctx, "not a symbol");
}

static JSValue JS_ThrowReferenceErrorNotDefined(JSContext *ctx, JSAtom name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    return JS_ThrowReferenceError(ctx, "%s is not defined",
                                  JS_AtomGetStr(ctx, buf, sizeof(buf), name));
}

static JSValue JS_ThrowReferenceErrorUninitialized(JSContext *ctx, JSAtom name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    if (name == JS_ATOM_this)
        return JS_ThrowReferenceError(ctx, "'super()' must be called in derived constructor before accessing |this| or returning non-object.");
    if (name == JS_ATOM_NULL)
        return JS_ThrowReferenceError(ctx, "Cannot access uninitialized variable.");
    return JS_ThrowReferenceError(ctx, "Cannot access '%s' before initialization.",
                                  JS_AtomGetStr(ctx, buf, sizeof(buf), name));
}

/// In a second listing the variable without a value can belong to a function that stands in place of its call. Names that function and its variable, and
/// gives the realm that has called it: for such a one it is the realm of the listing. The instruction ends at `cur_pc` of the frame that runs. The callback
/// of a loop reads the variables of the function around it where they lie, so one of those can be the one.
static no_inline JSContext *js_unborn_in_part(JSContext *ctx, JSFunctionBytecode **b, int *variable)
{
    const JSFunctionBytecode *listing = *b;
    uint32_t position;
    int number = js_part_of(listing->parts, ctx->rt->current_stack_frame->cur_pc - listing->byte_code_buf - 1, &position);

    *b = listing->parts->list[number].code;
    if (!number)
        return ctx;
    if (*variable < listing->var_count)
        *b = listing->parts->list[0].code;
    else
        *variable -= listing->var_count + listing->parts->list[number].variables_at;
    return listing->realm;
}

static JSValue JS_ThrowReferenceErrorUninitialized2(JSContext *ctx,
                                                    JSFunctionBytecode *b,
                                                    int idx, bool is_ref)
{
    JSAtom atom = JS_ATOM_NULL;
    if (b->parts && !is_ref)
        ctx = js_unborn_in_part(ctx, &b, &idx);
    if (is_ref) {
        atom = b->closure_var[idx].var_name;
    } else {
        /* not present if the function is stripped and contains no eval() */
        if (b->vardefs)
            atom = b->vardefs[b->arg_count + idx].var_name;
    }
    return JS_ThrowReferenceErrorUninitialized(ctx, atom);
}

static const JSValue js_live_binding = JS_UNINITIALIZED;

static bool js_is_live_binding(const JSVarRef *var_ref)
{
    return var_ref->pvalue == &js_live_binding;
}

/// A variable without a value. A live binding holds a function that is called for each read.
static no_inline JSValue js_read_uninitialized(JSContext *ctx, JSVarRef *var_ref, JSAtom name)
{
    if (js_is_live_binding(var_ref))
        return JS_CallFree(ctx, js_dup(var_ref->value), JS_UNDEFINED, 0, NULL);
    return JS_ThrowReferenceErrorUninitialized(ctx, name);
}

static JSValue JS_ThrowTypeErrorInvalidClass(JSContext *ctx, int class_id)
{
    JSRuntime *rt = ctx->rt;
    JSAtom name;
    switch(class_id) {
    case JS_CLASS_MAP:
        return JS_ThrowTypeError(ctx, "Map operation called on non-Map object");
    case JS_CLASS_SET:
        return JS_ThrowTypeError(ctx, "Set operation called on non-Set object");
    case JS_CLASS_WEAKMAP:
        return JS_ThrowTypeError(ctx, "Called WeakMap function on a non-WeakMap object");
    case JS_CLASS_WEAKSET:
        return JS_ThrowTypeError(ctx, "Called WeakSet function on a non-WeakSet object");
    case JS_CLASS_WEAK_REF:
        return JS_ThrowTypeError(ctx, "Called WeakRef function on a non-WeakRef object");
    case JS_CLASS_FINALIZATION_REGISTRY:
        return JS_ThrowTypeError(ctx, "Called FinalizationRegistry function on a non-FinalizationRegistry object");
    case JS_CLASS_PROMISE:
        return JS_ThrowTypeError(ctx, "|this| is not a Promise");
    case JS_CLASS_ARRAY_BUFFER:
        return JS_ThrowTypeError(ctx, "Receiver must be ArrayBuffer");
    case JS_CLASS_SHARED_ARRAY_BUFFER:
        return JS_ThrowTypeError(ctx, "Receiver must be SharedArrayBuffer");
    case JS_CLASS_DATAVIEW:
        return JS_ThrowTypeError(ctx, "Receiver of DataView method must be a DataView");
    case JS_CLASS_ARRAY_ITERATOR:
        return JS_ThrowTypeError(ctx, "%%ArrayIteratorPrototype%%.next requires that |this| be an Array Iterator instance");
    case JS_CLASS_MAP_ITERATOR:
        return JS_ThrowTypeError(ctx, "%%MapIteratorPrototype%%.next requires that |this| be a Map Iterator instance");
    case JS_CLASS_SET_ITERATOR:
        return JS_ThrowTypeError(ctx, "%%SetIteratorPrototype%%.next requires that |this| be a Set Iterator instance");
    case JS_CLASS_STRING_ITERATOR:
        return JS_ThrowTypeError(ctx, "%%StringIteratorPrototype%%.next requires that |this| be a String Iterator instance");
    case JS_CLASS_REGEXP_STRING_ITERATOR:
        return JS_ThrowTypeError(ctx, "%%RegExpStringIteratorPrototype%%.next requires |this| to be a RegExp String Iterator instance");
    case JS_CLASS_ITERATOR_HELPER:
        return JS_ThrowTypeError(ctx, "|this| should be an iterator helper");
    case JS_CLASS_ITERATOR_WRAP:
        return JS_ThrowTypeError(ctx, "%%WrapForValidIteratorPrototype%%.next requires that |this| be a WrapForValidIteratorPrototype object");
    case JS_CLASS_DISPOSABLE_STACK:
        return js_throw_in_builtin(ctx, "DisposableStack.prototype", "requires that |this| be a DisposableStack object");
    case JS_CLASS_ASYNC_DISPOSABLE_STACK:
        return js_throw_in_builtin(ctx, "AsyncDisposableStack.prototype", "requires that |this| be a AsyncDisposableStack object");
    default:
        break;
    }
    name = rt->class_array[class_id].class_name;
    return JS_ThrowTypeErrorAtom(ctx, "%s object expected", name);
}

static inline __maybe_unused bool js_is_stop_wanted(const JSContext *ctx) { return ctx->interrupt_counter <= JS_INTERRUPT_NOW + JS_INTERRUPT_COUNTER_INIT; }

/// Every context begins to count at `counter`, but nobody takes back a stop that somebody wants.
static void js_count_from(JSRuntime *rt, int counter)
{
    struct list_head *el;

    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (!js_is_stop_wanted(ctx))
            ctx->interrupt_counter = counter;
    }
}

static void t2_leave_watched_run(JSContext *ctx);

enum {
    /// How far the script may go for all functions of the host together that finish their work behind one stop (js_host_takes_stop).
    JS_STOPPED_HOSTS_MOST = 1000 * 1000,
    /// One step counts no more microseconds than this, so that a computer that stands still for a while takes nothing from the host.
    JS_STOPPED_HOSTS_STEP_MOST = 10 * 1000,
};

/// A stop was thrown. Until the host has taken it (js_stop_is_taken) each next call or jump asks again, and no run is watched any more.
static void js_ask_again(JSRuntime *rt)
{
    struct list_head *el;

    if (rt->t2_watch) {
        list_for_each(el, &rt->context_list)
            t2_leave_watched_run(list_entry(el, JSContext, link));
    }
    if (!rt->asks_again)
        rt->stopped_hosts_left = JS_STOPPED_HOSTS_MOST;
    rt->asks_again = true;
    rt->stopped_host = NULL;
    js_count_from(rt, 0);
}

/// The function of the host that runs has taken a stop, knows it, and has work left that calls the script: it closes what is open and tells the other
/// listeners. A stop that is still wanted would end each of these calls at its first step. So the script may go on for them, but only while this
/// function is on the stack, or one of the host's own in JavaScript that called it. The counters stay at 0, so behind it the next step asks again.
/// A script could bring one such function after the other, so there is one budget for all of them (JS_STOPPED_HOSTS_MOST): it is given when the host
/// begins to want a stop, and not again before the host says "go on" or has the stop with nothing of the script on the stack.
static __maybe_unused void js_host_takes_stop(JSRuntime *rt)
{
    if (!rt->asks_again || rt->stopped_hosts_left <= 0)
        return;
    rt->stopped_host = rt->current_stack_frame;
    rt->stopped_host_steps = JS_INTERRUPT_COUNTER_INIT;
    rt->stopped_hosts_time = js__hrtime_ns();
    for (JSStackFrame *sf = rt->current_stack_frame; sf; sf = sf->prev_frame) {
        JSFunctionBytecode *b = JS_GetFunctionBytecode(sf->cur_func);
        if (b && !b->is_builtin)
            return;
        if (b)
            rt->stopped_host = sf;
    }
}

/// Whether the script runs for a host that finishes its work (js_host_takes_stop). A deep stack counts more, because it is looked through.
static no_inline __attribute__((cold)) bool js_works_for_stopped_host(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf = rt->current_stack_frame;
    int depth = 0, steps;
    uint64_t microseconds;

    if (js_is_stop_wanted(ctx))
        return false;
    for (; sf && sf != rt->stopped_host; sf = sf->prev_frame)
        depth++;
    if (!sf) {
        rt->stopped_host = NULL;
        rt->stopped_hosts_left -= depth / 16;
        return false;
    }
    steps = max_int(1, -ctx->interrupt_counter) + depth / 16;
    rt->stopped_host_steps -= steps;
    microseconds = (js__hrtime_ns() - rt->stopped_hosts_time) / 1000;
    rt->stopped_hosts_left -= max_int(steps, microseconds < JS_STOPPED_HOSTS_STEP_MOST ? (int)microseconds : JS_STOPPED_HOSTS_STEP_MOST);
    rt->stopped_hosts_time = js__hrtime_ns();
    if (rt->stopped_host_steps <= 0 || rt->stopped_hosts_left <= 0)
        return false;
    ctx->interrupt_counter = 0;
    return true;
}

/// The error of a stop. It is made in the middle of a built-in function, which goes on for a while with what it holds, so no script runs for it: it
/// gets its stack in the function of the script that called. It takes the place of an error that is on its way: `throw()` of a generator and an
/// `await` whose promise was rejected go into their function with one, and that function has not run then, so its error says nothing true.
/// If a script gets hold of the stop somewhere, a host that still wants one has it at the next step (js_ask_again), and not after 10000 more of which
/// the script could take each.
static void JS_ThrowInterrupted(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    bool before = rt->in_build_stack_trace;

    if (js_is_stopped(ctx)) {
        js_ask_again(rt);
        return;
    }
    JS_FreeValue(ctx, JS_GetException(ctx));
    rt->in_build_stack_trace = true;
    JS_ThrowInternalError(ctx, "interrupted");
    rt->in_build_stack_trace = before;
    JS_SetUncatchableError(ctx, rt->current_exception);
    js_ask_again(rt);
}

static bool t2_is_only_watched(JSContext *ctx);
static void t2_leave_watched_run(JSContext *ctx);

/// Calls the handler for interrupts, and sees to it that it only answers (JSInterruptHandler).
static int js_ask_host(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
#ifndef NDEBUG
    const bool was_asked = rt->host_is_asked;
    rt->host_is_asked = true;
    rt->host_has_changed = false;
#endif
    const int stops = rt->interrupt_handler(ctx, rt->interrupt_opaque);
#ifndef NDEBUG
    rt->host_is_asked = was_asked;
    assert(stops || !rt->host_has_changed);
#endif
    return stops;
}

/// Asks the host whether the script has to stop. Whoever has a reason of his own to ask comes here, and a watched run is over then.
static no_inline __exception int __js_poll_interrupts(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    if (rt->t2_watch)
        t2_leave_watched_run(ctx);
    if (unlikely(rt->stopped_host) && js_works_for_stopped_host(ctx))
        return 0;
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
#ifdef LOKMA_PLANS
    p_wake(rt);
#endif
    if (rt->interrupt_handler) {
        if (js_ask_host(ctx)) {
            JS_ThrowInterrupted(ctx);
            return -1;
        }
    }
    rt->asks_again = false;
    return 0;
}

/// The counter of interrupts is at its end. In a watched run it always is, and that says nothing.
static no_inline __exception int js_counter_is_out(JSContext *ctx)
{
    return ctx->rt->t2_watch && t2_is_only_watched(ctx) ? 0 : __js_poll_interrupts(ctx);
}

static inline __exception int js_poll_interrupts(JSContext *ctx)
{
    if (unlikely(--ctx->interrupt_counter <= 0)) {
        return js_counter_is_out(ctx);
    } else {
        return 0;
    }
}

/// A watched run is not over for a little work.
static no_inline __exception int js_count_work(JSContext *ctx, uint64_t work)
{
    ctx->interrupt_counter -= work < JS_INTERRUPT_COUNTER_INIT ? (int)work : JS_INTERRUPT_COUNTER_INIT;
    if (likely(ctx->interrupt_counter > 0))
        return 0;
    return work < 1024 ? js_counter_is_out(ctx) : __js_poll_interrupts(ctx);
}

/// Counts work that is done, where no error can be given: the next place that asks does it sooner.
static inline void js_count_quietly(JSContext *ctx, uint32_t work)
{
    if (unlikely(work >= 16) && ctx->interrupt_counter > 1)
        ctx->interrupt_counter = max_int(0, ctx->interrupt_counter - min_int(work, JS_INTERRUPT_COUNTER_INIT));
}

static no_inline void js_count_steps_done(JSRuntime *rt, size_t steps)
{
    struct list_head *el;

    steps += rt->steps_done;
    if (steps < JS_INTERRUPT_COUNTER_INIT) {
        rt->steps_done = steps;
        return;
    }
    rt->steps_done = 0;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        ctx->interrupt_counter = min_int(ctx->interrupt_counter, JS_INTERRUPT_STEPS);
    }
}

/// A loop that has gone on for 65536 rounds asks also in a watched run, which would let it go on for ever.
static no_inline __exception int js_poll_rounds(JSContext *ctx, uint64_t round)
{
    return (round & 0xffff) == 0xffff ? __js_poll_interrupts(ctx) : js_count_work(ctx, 64);
}

/// The one means by which a loop in a built-in function lets itself be stopped, when a script says how long it is: `round` counts its rounds. If a
/// round was long, js_count_steps() has heard of it, and the next one asks.
static inline __exception int js_poll_round(JSContext *ctx, uint64_t round)
{
    return unlikely((round & 63) == 63 || ctx->interrupt_counter <= 0) ? js_poll_rounds(ctx, round) : 0;
}

/// The same for a loop over letters that does next to nothing with one: it asks after every 65536 of them. `letter` has to go up by one, like the round
/// of js_poll_round(): a place in a text, which can go up by two, may never be the one that asks.
static inline __exception int js_poll_letter(JSContext *ctx, size_t letter)
{
    return unlikely((letter & 0xffff) == 0xffff || ctx->interrupt_counter <= 0) ? js_count_work(ctx, js_steps_of_letters(0x10000)) : 0;
}

