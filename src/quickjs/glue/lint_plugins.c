typedef struct LintPluginsSpan {
    const uint8_t *ptr;
    size_t len;
} LintPluginsSpan;

LintPluginsSpan Bun__Lint__ask(JSContext *ctx, uint32_t kind, const uint8_t *details, size_t details_length);

typedef struct LintPluginsState {
    JSValue compute;
} LintPluginsState;

static void lint_plugins_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    LintPluginsState *state = opaque;
    JS_MarkValue(rt, state->compute, mark);
}

static void lint_plugins_release(JSRuntime *rt, void *opaque)
{
    LintPluginsState *state = opaque;
    JSValue compute = state->compute;
    state->compute = JS_UNDEFINED;
    JS_FreeValueRT(rt, compute);
}

static const LkStateOps lint_plugins_state_ops = {
    sizeof(LintPluginsState),
    lint_plugins_mark,
    lint_plugins_release,
    NULL,
};

static LintPluginsState *lint_plugins_state(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_LINT_PLUGINS, &lint_plugins_state_ops);
}

static int lint_plugins_materialize(JSContext *ctx, JSValueConst object, JSAtom atom);

static void lint_plugins_leave_lazy(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    JSObject *native = JS_VALUE_GET_OBJ(object);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, native, atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !JS_IsUndefined(property->u.value) || js_shape_prepare_update(ctx, native, &shape) < 0)
        return;
    property = &native->prop[shape - get_shape_prop(native->shape)];
    shape->flags = (shape->flags & ~JS_PROP_TMASK) | JS_PROP_AUTOINIT;
    property->u.init.realm_and_id = (uintptr_t)JS_DupContext(ctx) | JS_AUTOINIT_ID_HOST;
    property->u.init.opaque = (void *)lint_plugins_materialize;
}

static int lint_plugins_materialize(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state || !JS_IsFunction(ctx, state->compute))
        return 0;
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key))
        return -1;
    JSValueConst arguments[2] = { object, key };
    JSValue compute = js_dup(state->compute);
    JSValue value = JS_Call(ctx, compute, JS_UNDEFINED, 2, arguments);
    JS_FreeValue(ctx, compute);
    JS_FreeValue(ctx, key);
    if (JS_IsException(value)) {
        lint_plugins_leave_lazy(ctx, object, atom);
        return -1;
    }
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL) {
        JS_FreeValue(ctx, value);
        return 0;
    }
    set_value(ctx, &property->u.value, value);
    return 0;
}

static JSValue lint_plugins_set_compute(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state)
        return JS_EXCEPTION;
    set_value(ctx, &state->compute, js_dup(argv[0]));
    return JS_UNDEFINED;
}

static JSValue lint_plugins_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "Expected an object");
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSProperty *property;
    int result = 0;
    if (!find_own_property(&property, JS_VALUE_GET_OBJ(argv[0]), atom))
        result = JS_DefineAutoInitProperty(ctx, argv[0], atom, JS_AUTOINIT_ID_HOST, (void *)lint_plugins_materialize,
            JS_ToBool(ctx, argv[2]) ? JS_PROP_ENUMERABLE : JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/// The answer to `argv[0]` with the details `argv[1]`, a string, a typed array or `undefined`. Its bytes are Rust's
/// memory, which stays until the call into the program is over, so the callers copy what they keep. `answer->ptr` is
/// null if nothing is being handled. False with an exception pending if the arguments are not as expected.
static bool lint_plugins_ask(JSContext *ctx, JSValueConst *argv, LintPluginsSpan *answer)
{
    uint32_t kind;
    if (!JS_IsNumber(argv[0]) || JS_ToUint32(ctx, &kind, argv[0])) {
        JS_ThrowTypeError(ctx, "Expected a number and a string");
        return false;
    }
    if (JS_IsUndefined(argv[1])) {
        *answer = Bun__Lint__ask(ctx, kind, NULL, 0);
        return true;
    }
    if (JS_IsString(argv[1])) {
        size_t length;
        const char *details = JS_ToCStringLen(ctx, &length, argv[1]);
        if (!details)
            return false;
        *answer = Bun__Lint__ask(ctx, kind, length ? (const uint8_t *)details : NULL, length);
        JS_FreeCString(ctx, details);
        return true;
    }
    size_t offset, length, unit, size;
    JSValue buffer = JS_GetTypedArrayBuffer(ctx, argv[1], &offset, &length, &unit);
    if (JS_IsException(buffer))
        return false;
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, buffer);
    JS_FreeValue(ctx, buffer);
    if (!bytes)
        return false;
    *answer = Bun__Lint__ask(ctx, kind, length ? bytes + offset : NULL, length);
    return true;
}

static bool lint_plugins_answer(JSContext *ctx, JSValueConst *argv, LintPluginsSpan *answer)
{
    if (!lint_plugins_ask(ctx, argv, answer))
        return false;
    if (answer->ptr)
        return true;
    JS_ThrowTypeError(ctx, "Nothing is being handled");
    return false;
}

static JSValue lint_plugins_ask_bytes(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_ask(ctx, argv, &answer))
        return JS_EXCEPTION;
    if (!answer.ptr)
        return JS_NULL;
    return JS_NewArrayBufferCopy(ctx, answer.ptr, answer.len);
}

static bool lint_plugins_index(JSContext *ctx, JSValueConst value, size_t limit, size_t *index)
{
    if (!JS_IsNumber(value))
        return true;
    uint32_t number;
    if (JS_ToUint32(ctx, &number, value))
        return false;
    *index = number < limit ? number : limit;
    return true;
}

static JSValue lint_plugins_ask_text(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_answer(ctx, argv, &answer))
        return JS_EXCEPTION;
    size_t start = 0, end = answer.len;
    if (!lint_plugins_index(ctx, argv[3], answer.len, &end) || !lint_plugins_index(ctx, argv[2], answer.len, &start))
        return JS_EXCEPTION;
    if (start > end)
        start = end;
    return JS_NewStringLen(ctx, (const char *)answer.ptr + start, end - start);
}

static JSValue lint_plugins_ask_words(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_answer(ctx, argv, &answer))
        return JS_EXCEPTION;
    size_t count = 0;
    if (!lint_plugins_index(ctx, argv[2], answer.len / 4, &count))
        return JS_EXCEPTION;
    JSValue buffer = JS_NewArrayBufferCopy(ctx, answer.ptr, count * 4);
    if (JS_IsException(buffer))
        return buffer;
    JSValueConst arguments[3] = { buffer, JS_UNDEFINED, JS_UNDEFINED };
    JSValue words = JS_NewTypedArray(ctx, 3, arguments, JS_TYPED_ARRAY_UINT32);
    JS_FreeValue(ctx, buffer);
    return words;
}

static const JSCFunctionListEntry lint_plugins_functions[] = {
    JS_CFUNC_DEF("ask", 2, lint_plugins_ask_bytes),
    JS_CFUNC_DEF("askText", 4, lint_plugins_ask_text),
    JS_CFUNC_DEF("askWords", 3, lint_plugins_ask_words),
    JS_CFUNC_DEF("setCompute", 1, lint_plugins_set_compute),
    JS_CFUNC_DEF("lazy", 3, lint_plugins_lazy),
};

LkValue Bun__Lint__nodeFunctions(JSContext *ctx)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    if (JS_SetPropertyFunctionList(ctx, object, lint_plugins_functions, countof(lint_plugins_functions))) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}
