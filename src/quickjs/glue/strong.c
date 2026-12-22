typedef struct StrongSlot {
    LkValue value;
    LkRuntime *runtime;
    struct list_head link;
} StrongSlot;

typedef struct StrongState {
    struct list_head slots;
    LkValue *protected_values;
    size_t protected_length;
    size_t protected_capacity;
} StrongState;

static void strong_state_release(JSRuntime *rt, void *opaque)
{
    StrongState *state = opaque;
    struct list_head *el;
    if (state->slots.next) {
        list_for_each(el, &state->slots) {
            StrongSlot *slot = list_entry(el, StrongSlot, link);
            LkValue value = slot->value;
            slot->value = LK_EMPTY;
            JS_FreeValueRT(rt, lk_decode(value));
        }
    }
    while (state->protected_length)
        JS_FreeValueRT(rt, lk_decode(state->protected_values[--state->protected_length]));
}

static void strong_state_destroy(JSRuntime *rt, void *opaque)
{
    StrongState *state = opaque;
    if (state->slots.next) {
        while (!list_empty(&state->slots)) {
            StrongSlot *slot = list_entry(state->slots.next, StrongSlot, link);
            list_del(&slot->link);
            free(slot);
        }
    }
    free(state->protected_values);
}

static const LkStateOps strong_state_ops = {
    .size = sizeof(StrongState),
    .release = strong_state_release,
    .destroy = strong_state_destroy,
};

static StrongState *strong_state(JSRuntime *rt)
{
    StrongState *state = lk_runtime_state(rt, LK_UNIT_STRONG, &strong_state_ops);
    if (!state->slots.next)
        init_list_head(&state->slots);
    return state;
}

LkValue *Bun__StrongRef__new(JSContext *ctx, LkValue value)
{
    StrongSlot *slot = malloc(sizeof(*slot));
    if (!slot)
        abort();
    slot->value = lk_peek(lk_dup(value));
    slot->runtime = lk_runtime(ctx);
    list_add_tail(&slot->link, &strong_state(slot->runtime->rt)->slots);
    return &slot->value;
}

void Bun__StrongRef__set(LkValue *handle, JSContext *ctx, LkValue value)
{
    StrongSlot *slot = (StrongSlot *)handle;
    LkValue previous = slot->value;
    slot->value = lk_peek(lk_dup(value));
    lk_release(slot->runtime, previous);
}

LkValue Bun__StrongRef__get(LkValue *handle)
{
    StrongSlot *slot = (StrongSlot *)handle;
    return lk_own_runtime(slot->runtime, lk_dup(slot->value));
}

void Bun__StrongRef__clear(LkValue *handle)
{
    StrongSlot *slot = (StrongSlot *)handle;
    LkValue previous = slot->value;
    slot->value = LK_EMPTY;
    lk_release(slot->runtime, previous);
}

void Bun__StrongRef__delete(LkValue *handle)
{
    StrongSlot *slot = (StrongSlot *)handle;
    list_del(&slot->link);
    lk_release(slot->runtime, slot->value);
    free(slot);
}

void Bun__JSValue__protect(LkValue value)
{
    if (!lk_is_heap(value))
        return;
    StrongState *state = strong_state(lk_thread_runtime->rt);
    if (state->protected_length == state->protected_capacity) {
        state->protected_capacity = state->protected_capacity ? state->protected_capacity * 2 : 16;
        state->protected_values = realloc(state->protected_values, state->protected_capacity * sizeof(LkValue));
        if (!state->protected_values)
            abort();
    }
    state->protected_values[state->protected_length++] = lk_peek(lk_dup(value));
}

void Bun__JSValue__unprotect(LkValue value)
{
    if (!lk_is_heap(value))
        return;
    StrongState *state = strong_state(lk_thread_runtime->rt);
    for (size_t i = state->protected_length; i-- > 0;) {
        if (state->protected_values[i] != value)
            continue;
        state->protected_values[i] = state->protected_values[--state->protected_length];
        lk_release(lk_thread_runtime, value);
        return;
    }
}
