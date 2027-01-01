/* CallSite */

/// The fields of a CallSite. JSCallSiteData is what one is made from: its values lie on the stack and belong to whoever fills it.
typedef struct JSCallSite {
    WriteBarrier filename;
    WriteBarrier func;
    WriteBarrier func_name;
    bool native;
    bool constructor;
    int line_num;
    int col_num;
} JSCallSite;

static void js_callsite_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSCallSite *csd = JS_GetOpaque(val, JS_CLASS_CALL_SITE);
    if (csd) {
        WriteBarrier_destroy(rt, &csd->filename);
        WriteBarrier_destroy(rt, &csd->func);
        WriteBarrier_destroy(rt, &csd->func_name);
        js_free_rt(rt, csd);
    }
}

static void js_callsite_mark(JSRuntime *rt, JSValueConst val,
                             JS_MarkFunc *mark_func)
{
    JSCallSite *csd = JS_GetOpaque(val, JS_CLASS_CALL_SITE);
    if (csd) {
        WriteBarrier_mark(rt, &csd->filename, mark_func);
        WriteBarrier_mark(rt, &csd->func, mark_func);
        WriteBarrier_mark(rt, &csd->func_name, mark_func);
    }
}

static JSValue js_new_callsite(JSContext *ctx, JSCallSiteData *csd) {
    JSValue obj = js_create_from_ctor(ctx, JS_UNDEFINED, JS_CLASS_CALL_SITE);
    if (JS_IsException(obj))
        return JS_EXCEPTION;

    JSCallSite *made = js_malloc(ctx, sizeof(*made));
    if (!made) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }

    *made = (JSCallSite){ .native = csd->native, .constructor = csd->constructor, .line_num = csd->line_num, .col_num = csd->col_num };
    WriteBarrier_initialize(&made->filename, JS_UNDEFINED);
    WriteBarrier_initialize(&made->func, JS_UNDEFINED);
    WriteBarrier_initialize(&made->func_name, JS_UNDEFINED);
    JS_SetOpaqueInternal(obj, made);

    WriteBarrier_setOwned(ctx->rt, &made->filename, JS_VALUE_GET_OBJ(obj), csd->filename);
    WriteBarrier_setOwned(ctx->rt, &made->func, JS_VALUE_GET_OBJ(obj), csd->func);
    WriteBarrier_setOwned(ctx->rt, &made->func_name, JS_VALUE_GET_OBJ(obj), csd->func_name);
    csd->filename = JS_UNDEFINED;
    csd->func = JS_UNDEFINED;
    csd->func_name = JS_UNDEFINED;

    return obj;
}

static void js_new_callsite_data(JSContext *ctx, JSCallSiteData *csd, const JSWalk *walk)
{
    const char *func_name_str;
    JSObject *p;

    csd->constructor = walk->is_constructor;
    p = JS_IsUndefined(walk->function) ? NULL : JS_VALUE_GET_OBJ(walk->function);
    // Do not hand out functions that script cannot obtain otherwise and
    // that are not meant to be called by it: the engine's own closures
    // (promise reactions, async generator continuations, ...) and the
    // body of a module, which is async bytecode in a plain function
    // object and only runs correctly through js_async_function_call().
    if (!p || js_class_of(p) == JS_CLASS_C_FUNCTION_DATA ||
        (js_class_of(p) == JS_CLASS_BYTECODE_FUNCTION &&
         p->u.func.function_bytecode->func_kind != JS_FUNC_NORMAL)) {
        csd->func = JS_UNDEFINED;
    } else {
        csd->func = js_dup(walk->function);
    }
    /* func_name_str is UTF-8 encoded if needed */
    func_name_str = js_name_of_running(ctx, walk);
    if (!func_name_str || func_name_str[0] == '\0')
        csd->func_name = JS_NULL;
    else
        csd->func_name = JS_NewString(ctx, func_name_str);
    JS_FreeCString(ctx, func_name_str);
    if (JS_IsException(csd->func_name))
        csd->func_name = JS_NULL;

    if (!p || js_class_has_bytecode(js_class_of(p))) {
        JSFunctionBytecode *b = walk->code;
        int line_num1, col_num1;
        line_num1 = find_line_num(ctx, b, js_walk_position(walk), &col_num1);
        csd->native = false;
        csd->line_num = line_num1;
        csd->col_num = col_num1;
        csd->filename = JS_AtomToString(ctx, b->filename);
        if (JS_IsException(csd->filename)) {
            csd->filename = JS_NULL;
            if (!js_is_stopped(ctx))
                JS_FreeValue(ctx, JS_GetException(ctx)); // Clear exception.
        }
    } else {
        csd->native = true;
        csd->line_num = -1;
        csd->col_num = -1;
        csd->filename = JS_NULL;
    }
}

static void js_new_callsite_data2(JSContext *ctx, JSCallSiteData *csd, const char *filename, int line_num, int col_num)
{
    csd->func = JS_NULL;
    csd->func_name = JS_NULL;
    csd->native = false;
    csd->constructor = false;
    csd->line_num = line_num;
    csd->col_num = col_num;
    /* filename is UTF-8 encoded if needed (original argument to __JS_EvalInternal()) */
    csd->filename = JS_NewString(ctx, filename);
    if (JS_IsException(csd->filename)) {
        csd->filename = JS_NULL;
        if (!js_is_stopped(ctx))
            JS_FreeValue(ctx, JS_GetException(ctx)); // Clear exception.
    }
}

static JSValue js_callsite_getfield(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSCallSite *csd = JS_GetOpaque2(ctx, this_val, JS_CLASS_CALL_SITE);
    if (!csd)
        return JS_EXCEPTION;
    const WriteBarrier *field = (void *)((char *)csd + magic);
    return js_dup(WriteBarrier_get(field));
}

static JSValue js_callsite_isnative(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSCallSite *csd = JS_GetOpaque2(ctx, this_val, JS_CLASS_CALL_SITE);
    if (!csd)
        return JS_EXCEPTION;
    return js_bool(csd->native);
}

static JSValue js_callsite_isconstructor(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSCallSite *csd = JS_GetOpaque2(ctx, this_val, JS_CLASS_CALL_SITE);
    if (!csd)
        return JS_EXCEPTION;
    return js_bool(csd->constructor);
}

static JSValue js_callsite_getnumber(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSCallSite *csd = JS_GetOpaque2(ctx, this_val, JS_CLASS_CALL_SITE);
    if (!csd)
        return JS_EXCEPTION;
    int *field = (void *)((char *)csd + magic);
    /* V8 returns null when the frame has no source position (native frames) */
    if (*field < 0)
        return JS_NULL;
    return js_int32(*field);
}

static const JSCFunctionListEntry js_callsite_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_isNative], 0, js_callsite_isnative),
    JS_CFUNC_DEF(&builtin[JS_ATOM_isConstructor], 0, js_callsite_isconstructor),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getFileName], 0, js_callsite_getfield, offsetof(JSCallSite, filename)),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getFunction], 0, js_callsite_getfield, offsetof(JSCallSite, func)),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getFunctionName], 0, js_callsite_getfield, offsetof(JSCallSite, func_name)),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getColumnNumber], 0, js_callsite_getnumber, offsetof(JSCallSite, col_num)),
    JS_CFUNC_MAGIC_DEF(&builtin[JS_ATOM_getLineNumber], 0, js_callsite_getnumber, offsetof(JSCallSite, line_num)),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "CallSite", JS_PROP_CONFIGURABLE ),
};

static const JSClassShortDef js_callsite_class_def[] = {
    { JS_ATOM_CallSite, js_callsite_finalizer, js_callsite_mark }, /* JS_CLASS_CALL_SITE */
};

static int _JS_AddIntrinsicCallSite(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;

    if (!JS_IsRegisteredClass(rt, JS_CLASS_CALL_SITE)) {
        if (init_class_range(rt, js_callsite_class_def, JS_CLASS_CALL_SITE,
                             countof(js_callsite_class_def)))
            return -1;
    }
    ctx->class_proto[JS_CLASS_CALL_SITE] = JS_NewObject(ctx);
    return JS_SetPropertyFunctionList(ctx, ctx->class_proto[JS_CLASS_CALL_SITE],
                                      js_callsite_proto_funcs,
                                      countof(js_callsite_proto_funcs));
}

