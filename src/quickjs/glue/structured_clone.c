typedef enum StructuredCloneMark {
    STRUCTURED_CLONE_UNCLONEABLE,
    STRUCTURED_CLONE_UNTRANSFERABLE,
    STRUCTURED_CLONE_MARK_COUNT,
} StructuredCloneMark;

typedef struct StructuredCloneState {
    JSAtom marks[STRUCTURED_CLONE_MARK_COUNT];
} StructuredCloneState;

static const char *const structured_clone_mark_names[STRUCTURED_CLONE_MARK_COUNT] = { "isUncloneable", "isUntransferable" };

static void structured_clone_state_release(JSRuntime *rt, void *opaque)
{
    StructuredCloneState *state = opaque;
    for (int i = 0; i < STRUCTURED_CLONE_MARK_COUNT; i++) {
        JSAtom mark = state->marks[i];
        state->marks[i] = JS_ATOM_NULL;
        if (mark != JS_ATOM_NULL)
            JS_FreeAtomRT(rt, mark);
    }
}

static const LkStateOps structured_clone_state_ops = {
    .size = sizeof(StructuredCloneState),
    .release = structured_clone_state_release,
    .destroy = structured_clone_state_release,
};

static JSAtom *structured_clone_mark(JSContext *ctx, StructuredCloneMark mark)
{
    StructuredCloneState *state = lk_runtime_state(JS_GetRuntime(ctx), LK_UNIT_STRUCTURED_CLONE, &structured_clone_state_ops);
    return &state->marks[mark];
}

static bool structured_clone_is_marked(JSContext *ctx, LkValue object, StructuredCloneMark mark)
{
    JSAtom key = *structured_clone_mark(ctx, mark);
    JSProperty *property;
    return key != JS_ATOM_NULL && find_own_property(&property, JS_VALUE_GET_OBJ(lk_decode(object)), key);
}

/// The mark is a property of the object itself under a private symbol, in its shape: that is where the unit
/// `property` looks before it copies an object by its shape. It is added without asking the object, because a
/// proxy would see it in its traps and an object that is frozen would refuse it.
static void structured_clone_set_mark(JSContext *ctx, LkValue object, StructuredCloneMark mark)
{
    if (structured_clone_is_marked(ctx, object, mark))
        return;
    JSAtom *key = structured_clone_mark(ctx, mark);
    if (*key == JS_ATOM_NULL) {
        JSValue symbol = JS_NewPrivateSymbol(ctx, structured_clone_mark_names[mark]);
        if (JS_IsException(symbol))
            abort();
        *key = JS_ValueToAtom(ctx, symbol);
        JS_FreeValue(ctx, symbol);
        if (*key == JS_ATOM_NULL)
            abort();
    }
    JSProperty *property = add_property(ctx, JS_VALUE_GET_OBJ(lk_decode(object)), *key, 0);
    if (!property)
        abort();
    property->u.value = JS_TRUE;
}

void JSC__JSObject__markAsUncloneable(LkValue object, JSContext *ctx)
{
    structured_clone_set_mark(ctx, object, STRUCTURED_CLONE_UNCLONEABLE);
}

void JSC__JSObject__markAsUntransferable(LkValue object, JSContext *ctx)
{
    structured_clone_set_mark(ctx, object, STRUCTURED_CLONE_UNTRANSFERABLE);
}

bool JSC__JSObject__isMarkedAsUncloneable(LkValue object, JSContext *ctx)
{
    return structured_clone_is_marked(ctx, object, STRUCTURED_CLONE_UNCLONEABLE);
}

bool JSC__JSObject__isMarkedAsUntransferable(LkValue object, JSContext *ctx)
{
    return structured_clone_is_marked(ctx, object, STRUCTURED_CLONE_UNTRANSFERABLE);
}
