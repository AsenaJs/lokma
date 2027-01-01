static void js_parse_init(JSContext *ctx, JSParseState *s,
                          const char *input, size_t input_len,
                          const char *filename, int line)
{
    memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    s->filename = filename;
    s->line_num = line;
    s->col_num = 1;
    s->buf_start = s->buf_ptr = (const uint8_t *)input;
    s->buf_end = s->buf_ptr + input_len;
    s->line_start = s->buf_ptr;
    s->mark = s->buf_ptr;
    s->asks_at = (uintptr_t)s->buf_ptr + 0x10000;
    s->eol = s->buf_ptr;
    s->token.val = ' ';
    s->token.line_num = 1;
    s->token.col_num = 1;
}

static JSValue JS_EvalFunctionInternal(JSContext *ctx, JSValue fun_obj,
                                       JSValueConst this_obj,
                                       CallFrame *caller)
{
    JSValue ret_val;
    uint32_t tag;

    tag = JS_VALUE_GET_TAG(fun_obj);
    if (tag == JS_TAG_FUNCTION_BYTECODE) {
        fun_obj = js_closure_in_caller(ctx, fun_obj, caller);
        if (JS_IsException(fun_obj))
            return JS_EXCEPTION;
        ret_val = JS_CallFree(ctx, fun_obj, this_obj, 0, NULL);
    } else if (tag == JS_TAG_MODULE) {
        JSModuleDef *m;
        m = JS_VALUE_GET_PTR(fun_obj);
        /* the module refcount should be >= 2 */
        JS_FreeValue(ctx, fun_obj);
        if (js_create_module_function(ctx, m) < 0)
            goto fail;
        if (js_link_module(ctx, m) < 0)
            goto fail;
        ret_val = js_evaluate_module(ctx, m);
        if (JS_IsException(ret_val)) {
        fail:
            return JS_EXCEPTION;
        }
    } else {
        JS_FreeValue(ctx, fun_obj);
        ret_val = JS_ThrowTypeError(ctx, "bytecode function expected");
    }
    return ret_val;
}

JSValue JS_EvalFunction(JSContext *ctx, JSValue fun_obj)
{
    return JS_EvalFunctionInternal(ctx, fun_obj, ctx->global_obj, NULL);
}

#ifndef QJS_DISABLE_PARSER

static JSFunctionDef *js_new_program_def(JSParseState *s)
{
    JSFunctionDef *fd;

    fd = js_new_function_def(s->ctx, NULL, true, false, s->filename,
                             s->line_num, 1);
    if (!fd)
        return NULL;
    fd->text = js_new_source_text(s->ctx, (const char *)s->buf_start,
                                  s->buf_end - s->buf_start);
    if (!fd->text) {
        js_free_function_def(s->ctx, fd);
        return NULL;
    }
    s->cur_func = fd;
    return fd;
}

/* 'input' must be zero terminated i.e. input[input_len] = '\0'. */
/* `export_name` and `input` may be pure ASCII or UTF-8 encoded */
static JSValue __JS_EvalInternal(JSContext *ctx, JSValueConst this_obj,
                                 const char *input, size_t input_len,
                                 const char *filename, int line, int flags, int scope_idx)
{
    JSParseState s1, *s = &s1;
    int err, eval_type;
    JSValue fun_obj, ret_val;
    CallFrame *sf;
    JSCode *b;
    JSFunctionDef *fd;
    JSModuleDef *m;
    bool is_strict_mode;

    js_parse_init(ctx, s, input, input_len, filename, line);
    skip_shebang(&s->buf_ptr, s->buf_end);

    eval_type = flags & JS_EVAL_TYPE_MASK;
    s->columns_at_callee_end = eval_type == JS_EVAL_TYPE_DIRECT || eval_type == JS_EVAL_TYPE_INDIRECT
        || (flags & JS_EVAL_FLAG_COLUMNS_AT_CALLEE_END);
    m = NULL;
    if (eval_type == JS_EVAL_TYPE_DIRECT) {
        JSObject *p;
        sf = js_top_frame(ctx->rt);
        assert(sf != NULL);
        JSValueConst function = js_frame_function(sf);

        assert(JS_IsObject(function));
        p = JS_VALUE_GET_OBJ(function);
        assert(js_class_has_bytecode(js_class_of(p)));
        b = js_object_code(p);
        is_strict_mode = js_code_is(b, JSCodeFlag_strict);
    } else {
        sf = NULL;
        b = NULL;
        is_strict_mode = (flags & JS_EVAL_FLAG_STRICT) != 0;
        if (eval_type == JS_EVAL_TYPE_MODULE) {
            JSAtom module_name = JS_NewAtom(ctx, filename);
            if (module_name == JS_ATOM_NULL)
                return JS_EXCEPTION;
            m = js_new_module_def(ctx, module_name);
            if (!m)
                return JS_EXCEPTION;
            is_strict_mode = true;
        }
    }
    fd = js_new_program_def(s);
    if (!fd)
        goto fail1;
    if (flags & JS_EVAL_FLAG_OF_SCRIPT)
        fd->text->script = js_running_script(ctx);
    fd->eval_type = eval_type;
    fd->has_this_binding = (eval_type != JS_EVAL_TYPE_DIRECT);
    fd->backtrace_barrier = ((flags & JS_EVAL_FLAG_BACKTRACE_BARRIER) != 0);
    if (eval_type == JS_EVAL_TYPE_DIRECT) {
        fd->new_target_allowed = js_code_is(b, JSCodeFlag_mayUseNewTarget);
        fd->super_call_allowed = js_code_is(b, JSCodeFlag_mayUseSuperCall);
        fd->super_allowed = js_code_is(b, JSCodeFlag_mayUseSuperProperty);
        fd->arguments_allowed = js_code_is(b, JSCodeFlag_mayUseArguments);
    } else {
        fd->new_target_allowed = false;
        fd->super_call_allowed = false;
        fd->super_allowed = false;
        fd->arguments_allowed = true;
    }
    fd->is_strict_mode = is_strict_mode;
    fd->func_name = JS_DupAtom(ctx, JS_ATOM__eval_);
    if (b) {
        if (add_closure_variables(ctx, fd, b, scope_idx))
            goto fail;
    }
    fd->module = m;
    if (m != NULL || (flags & JS_EVAL_FLAG_ASYNC)) {
        fd->in_function_body = true;
        fd->func_kind = JS_FUNC_ASYNC;
    }
    s->is_module = (m != NULL);
    s->keeps_completion = (flags & JS_EVAL_FLAG_COMPLETION) != 0;
    s->allow_html_comments = !s->is_module;

    push_scope(s); /* body scope */
    fd->body_scope = fd->scope_level;

#ifdef LOKMA_SHARES_NAMES
    ctx->rt->compiles++;
#endif
    err = js_parse_program(s);
#ifdef LOKMA_SHARES_NAMES
    ctx->rt->compiles--;
#endif
    if (err) {
    fail:
        free_token(s, &s->token);
        js_free_function_def(ctx, fd);
        goto fail1;
    }

    if (m != NULL)
        m->has_tla = fd->has_await;

    /* create the function object and all the enclosed functions */
    fun_obj = js_create_function(ctx, fd);
    if (JS_IsException(fun_obj))
        goto fail1;
    /* Could add a flag to avoid resolution if necessary */
    if (m) {
        WriteBarrier_setOwned(ctx->rt, &m->func_obj, m, fun_obj);

        if (js_resolve_module(ctx, m) < 0)
            goto fail1;
        fun_obj = JS_NewModuleValue(ctx, m);
    }
    if (flags & JS_EVAL_FLAG_COMPILE_ONLY) {
        ret_val = fun_obj;
    } else {
        ret_val = JS_EvalFunctionInternal(ctx, fun_obj, this_obj, sf);
    }
    return ret_val;
 fail1:
    if (m) {
        // modules that were resolved while this one was being resolved
        // (import cycles) may point to it
        js_unresolve_modules(ctx, m);
        js_free_module_def(ctx, m);
    }
    return JS_EXCEPTION;
}

#endif // QJS_DISABLE_PARSER

/* the indirection is needed to make 'eval' optional */
static JSValue JS_EvalInternal(JSContext *ctx, JSValueConst this_obj,
                               const char *input, size_t input_len,
                               const char *filename, int line, int flags, int scope_idx)
{
    JSRuntime *rt = ctx->rt;

    if (unlikely(!ctx->eval_internal)) {
        return JS_ThrowTypeError(ctx, "eval is not supported");
    }
    if (!js_top_frame(rt)) {
        JS_FreeValueRT(rt, ctx->error_back_trace);
        ctx->error_back_trace = JS_UNDEFINED;
    }
    return ctx->eval_internal(ctx, this_obj, input, input_len, filename, line,
                              flags, scope_idx);
}

// returns a string, JS_UNDEFINED if |obj| has no code, or JS_EXCEPTION
static JSValue js_get_code_for_eval(JSContext *ctx, JSValueConst obj)
{
    JSRuntime *rt = ctx->rt;
    JSValue code;

    if (!JS_IsObject(obj) || !rt->dynamic_code_hooks.get_code_for_eval)
        return JS_UNDEFINED;
    code = rt->dynamic_code_hooks.get_code_for_eval(ctx, obj,
                                                    rt->dynamic_code_hooks_opaque);
    if (JS_IsException(code) || JS_IsString(code) || JS_IsUndefined(code))
        return code;
    JS_FreeValue(ctx, code);
    return JS_ThrowTypeError(ctx, "get_code_for_eval returned a non-string");
}

static void JS_PRINTF_FORMAT_ATTR(2, 3)
js_throw_eval_error(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    JS_ThrowError(ctx, JS_EVAL_ERROR, fmt, ap);
    va_end(ap);
}

static int js_ensure_can_compile(JSContext *ctx, const JSCompileInfo *info)
{
    JSRuntime *rt = ctx->rt;

    if (!rt->dynamic_code_hooks.ensure_can_compile)
        return 0;
    if (!rt->dynamic_code_hooks.ensure_can_compile(ctx, info,
                                                   rt->dynamic_code_hooks_opaque))
        return 0;
    // the hook should have thrown, throw an EvalError like browsers do
    if (!JS_HasException(ctx))
        js_throw_eval_error(ctx, "code generation from strings disallowed");
    return -1;
}

static JSValue js_eval_string(JSContext *ctx, JSValueConst this_obj,
                              JSValueConst val, int flags, int scope_idx)
{
    JSValue ret;
    const char *str;
    size_t len;

    str = JS_ToCStringLen(ctx, &len, val);
    if (!str)
        return JS_EXCEPTION;
    ret = JS_EvalInternal(ctx, this_obj, str, len, "<input>", 1, flags | JS_EVAL_FLAG_OF_SCRIPT, scope_idx);
    JS_FreeCString(ctx, str);
    return ret;
}

// PerformEval from the spec
static JSValue JS_EvalObject(JSContext *ctx, JSValueConst this_obj,
                             JSValueConst val, int flags, int scope_idx)
{
    JSCompileInfo info;
    JSValue code, ret;

    code = JS_UNDEFINED;
    if (!JS_IsString(val)) {
        code = js_get_code_for_eval(ctx, val);
        if (JS_IsException(code))
            return JS_EXCEPTION;
        if (JS_IsUndefined(code))
            return js_dup(val);
    }
    info = (JSCompileInfo){
        .type = JS_COMPILE_INDIRECT_EVAL,
        .code_string = JS_IsUndefined(code) ? val : code,
        .body_string = JS_IsUndefined(code) ? val : code,
        .body_arg = val,
    };
    if ((flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_DIRECT)
        info.type = JS_COMPILE_DIRECT_EVAL;
    if (js_ensure_can_compile(ctx, &info)) {
        JS_FreeValue(ctx, code);
        return JS_EXCEPTION;
    }
    ret = js_eval_string(ctx, this_obj, info.code_string, flags, scope_idx);
    JS_FreeValue(ctx, code);
    return ret;
}

JSValue JS_EvalThis(JSContext *ctx, JSValueConst this_obj,
                    const char *input, size_t input_len,
                    const char *filename, int eval_flags)
{
    JSEvalOptions options = {
        .version = JS_EVAL_OPTIONS_VERSION,
        .filename = filename,
        .line_num = 1,
        .eval_flags = eval_flags
    };
    return JS_EvalThis2(ctx, this_obj, input, input_len, &options);
}

JSValue JS_EvalThis2(JSContext *ctx, JSValueConst this_obj,
                     const char *input, size_t input_len,
                     JSEvalOptions *options)
{
    const char *filename = "<unnamed>";
    int line = 1;
    int eval_flags = 0;
    if (options) {
        if (options->version != JS_EVAL_OPTIONS_VERSION)
            return JS_ThrowInternalError(ctx, "bad JSEvalOptions version");
        if (options->filename)
            filename = options->filename;
        if (options->line_num != 0)
            line = options->line_num;
        eval_flags = options->eval_flags;
    }
    JSValue ret;

    assert((eval_flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_GLOBAL ||
           (eval_flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_MODULE);
    ret = JS_EvalInternal(ctx, this_obj, input, input_len, filename, line,
                          eval_flags, -1);
    return ret;
}

JSValue JS_Eval(JSContext *ctx, const char *input, size_t input_len,
                const char *filename, int eval_flags)
{
    JSEvalOptions options = {
        .version = JS_EVAL_OPTIONS_VERSION,
        .filename = filename,
        .line_num = 1,
        .eval_flags = eval_flags
    };
    return JS_EvalThis2(ctx, ctx->global_obj, input, input_len, &options);
}

JSValue JS_Eval2(JSContext *ctx, const char *input, size_t input_len, JSEvalOptions *options)
{
    return JS_EvalThis2(ctx, ctx->global_obj, input, input_len, options);
}

int JS_ResolveModule(JSContext *ctx, JSValueConst obj)
{
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_MODULE) {
        JSModuleDef *m = JS_VALUE_GET_PTR(obj);
        if (js_resolve_module(ctx, m) < 0) {
            js_free_modules(ctx, JS_FREE_MODULE_NOT_RESOLVED);
            return -1;
        }
    }
    return 0;
}

