/// The doors of arguments/arguments.c and core/objects.c that nobody else has on the new core: iterators, copies of properties, plain lists, the function that runs. Texts and behaviour are those of
/// today's bodies. Read behind the shared half, in one unit with it.
///
/// js_autoinit_get_id() and js_autoinit_get_realm() have no body and need none: on this core no property waits in its place for its value (JSC: a static table, and reifyStaticProperty), so
/// nobody can hold a JSProperty that they could be asked about.

static JSValueConst JS_GetActiveFunction(JSContext *ctx) { return js_frame_function(js_top_frame(ctx->rt)); }

/// The JSCode of a function of a script, NULL for every other value.
static JSFunctionBytecode *JS_GetFunctionBytecode(JSValueConst v)
{
    if (!js_is_object(v) || JSValue_asCell(v)->type != JSFunctionType)
        return NULL;
    JSCell *executable = JSFunction_executable((const JSFunction *)(const void *)JSValue_asCell(v));
    return executable->type == FunctionExecutableType ? (JSFunctionBytecode *)(void *)executable : NULL;
}

/// Whether the text can be an index: it only sends the caller to the question itself.
static bool js_may_be_number(JSString *name) { return js_text_length(name) && (uint32_t)string_get(name, 0) - '0' <= 9; }

/// A list whose next element can be put without a question to a script. Accessors among the elements and a list that is closed to more, also an empty one, have ArrayStorage.
static bool js_is_fast_array(JSContext *ctx, JSValue v)
{
    (void)ctx;
    if (!js_is_object(v) || !JSObject_isJSArray((const JSObject *)JSValue_asCell(v)))
        return false;
    uint8_t shape = Structure_indexingType(JSCell_structure(JSValue_asCell(v))) & IndexingShapeMask;
    return shape != ArrayStorageShape && shape != SlowPutArrayStorageShape;
}
/// The elements as values, if they lie there as values and none is missing. Borrowed: until something is written to the list, or a script runs.
static bool js_get_fast_array(JSContext *ctx, JSValue v, JSValue **elements, uint32_t *count)
{
    static JSValue none[1];
    if (!js_is_fast_array(ctx, v))
        return false;
    JSObject *list = (JSObject *)JSValue_asCell(v);
    uint8_t shape = Structure_indexingType(JSCell_structure(&list->cell)) & IndexingShapeMask;
    uint32_t length = JSArray_length(list);
    if (shape != Int32Shape && shape != ContiguousShape) {
        *elements = none;
        *count = 0;
        return !length;
    }
    JSValue *values = (JSValue *)(void *)list->butterfly;
    for (uint32_t i = 0; i < length; i++)
        if (values[i] == ValueEmpty)
            return false;
    *elements = values;
    *count = length;
    return true;
}

static JSValue JS_IteratorNext2(JSContext *ctx, JSValueConst enum_obj, JSValueConst method, int argc, JSValueConst *argv, int *pdone)
{
    if (js_is_object(method) && JSValue_asCell(method)->type == JSFunctionType) {
        const JSFunction *f = (const JSFunction *)(const void *)JSValue_asCell(method);
        const NativeExecutable *e = (const NativeExecutable *)(const void *)JSFunction_executable(f);
        if (e->cell.type == NativeExecutableType && e->cproto == JS_CFUNC_iterator_next) {
            JSValueConst nothing[1] = { JS_UNDEFINED };
            JSCFunctionType function = { .generic = (JSCFunction *)e->target.any };
            return function.iterator_next((JSContext *)(void *)f->scopeChain, enum_obj, argc, argc ? argv : nothing, pdone, e->magic);
        }
    }
    *pdone = false;
    JSValue made = JS_Call(ctx, method, enum_obj, argc, argv);
    if (JS_IsException(made))
        return JS_EXCEPTION;
    if (!JS_IsObject(made)) {
        JS_FreeValue(ctx, made);
        return JS_ThrowTypeError(ctx, "iterator must return an object");
    }
    *pdone = 2;
    return made;
}

/// The exception that is on its way comes back as the same cell, with the stack of its throw, whatever `return` does. A stop is not kept back by anything.
static int JS_IteratorClose(JSContext *ctx, JSValueConst enum_obj, bool is_exception_pending)
{
    JSCell *pending = is_exception_pending ? ctx->rt->fields.exception : NULL;
    if (is_exception_pending && js_is_stopped(ctx))
        return -1;
    JSValue context = is_exception_pending ? JS_GetExceptionAsyncContext(ctx->rt) : JS_UNDEFINED;
    if (pending) {
        Heap_protectCell(ctx->rt, pending);
        VM_clearException(ctx->rt);
    }
    int result = is_exception_pending ? -1 : 0;
    JSValue method = JS_GetProperty(ctx, enum_obj, JS_ATOM_return);
    if (JS_IsException(method))
        result = -1;
    else if (!JS_IsUndefined(method) && !JS_IsNull(method)) {
        JSValue answer = JS_CallFree(ctx, method, enum_obj, 0, NULL);
        if (JS_IsException(answer))
            result = -1;
        else if (!is_exception_pending && !JS_IsObject(answer)) {
            JS_ThrowTypeError(ctx, "Iterator result interface is not an object.");
            result = -1;
        }
        JS_FreeValue(ctx, answer);
    }
    if (pending) {
        if (!js_is_stopped(ctx)) {
            VM_clearException(ctx->rt);
            VM_throwException(ctx, JSValue_fromCell(pending));
            set_value(ctx, &ctx->rt->exception_async_context, js_dup(context));
        }
        Heap_unprotectCell(ctx->rt, pending);
    }
    JS_FreeValue(ctx, context);
    return result;
}

/// The attributes are asked one by one, for an accessor runs a script. 1: done. 0: not a plain copy, nothing has been written. No script can run on this way, so the names of `source` stay as they are while it goes over them.
static int js_copy_plain(JSContext *ctx, JSValueConst target, JSObject *source)
{
    if (JSValue_asCell(target)->type != FinalObjectType || source->cell.type != FinalObjectType || &source->cell == JSValue_asCell(target)
        || (Structure_indexingType(JSCell_structure(&source->cell)) & IndexingShapeMask) || !js_is_extensible((JSObject *)JSValue_asCell(target)))
        return 0;
    JSOwnWalk walk = js_own_walk(source);
    int end = js_own_walk_end(&walk);
    for (int at = 0; at < end; at++) {
        JSAtom name = js_own_walk_name(&walk, at);
        if (name != JS_ATOM_NULL && (JS_AtomGetKind(ctx, name) == JS_ATOM_KIND_PRIVATE || (js_own_walk_attributes(&walk, at) & JS_PROP_TMASK) != JS_PROP_NORMAL))
            return 0;
    }
    for (int at = 0; at < end; at++) {
        JSAtom name = js_own_walk_name(&walk, at);
        if (js_poll_round(ctx, at))
            return -1;
        if (name != JS_ATOM_NULL && (js_own_walk_attributes(&walk, at) & JS_PROP_ENUMERABLE) && JS_DefinePropertyValue(ctx, target, name, js_dup(js_own_walk_value(&walk, at)), JS_PROP_C_W_E) < 0)
            return -1;
    }
    ensureStillAlive(walk.table);
    return 1;
}
static int JS_CopyDataProperties(JSContext *ctx, JSValue target, JSValue source, JSValue excluded, bool setprop)
{
    if (!JS_IsObject(source)) {
        if (!JS_IsString(source))
            return 0;
        source = JS_ToObject(ctx, source);
        if (JS_IsException(source))
            return -1;
        int result = JS_CopyDataProperties(ctx, target, source, excluded, setprop);
        JS_FreeValue(ctx, source);
        return result;
    }
    JSObject *from = (JSObject *)JSValue_asCell(source), *without = JS_IsObject(excluded) ? (JSObject *)JSValue_asCell(excluded) : NULL;
    if (!setprop && !without && JS_IsObject(target)) {
        int result = js_copy_plain(ctx, target, from);
        if (result)
            return result < 0 ? -1 : 0;
    }
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNamesInternal(ctx, &names, &count, from, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK))
        return -1;
    int result = 0;
    for (uint32_t i = 0; i < count && result >= 0; i++) {
        JSAtom name = names[i].atom;
        int flags;
        if (js_poll_round(ctx, i)) {
            result = -1;
            break;
        }
        int isLeftOut = without ? JS_GetOwnPropertyInternal(ctx, NULL, without, name) : 0;
        if (isLeftOut > 0)
            continue;
        int isThere = isLeftOut < 0 ? -1 : JS_GetOwnPropertyFlagsInternal(ctx, &flags, from, name);
        if (isThere < 0)
            result = -1;
        else if (isThere && (flags & JS_PROP_ENUMERABLE)) {
            JSValue value = JS_GetProperty(ctx, source, name);
            if (JS_IsException(value) || (setprop ? JS_SetProperty(ctx, target, name, value) : JS_DefinePropertyValue(ctx, target, name, value, JS_PROP_C_W_E)) < 0)
                result = -1;
        }
    }
    js_free_prop_enum(ctx, names, count);
    return result;
}
