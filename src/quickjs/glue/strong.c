typedef struct StrongSlot {
    LkValue value;
    LkRuntime *runtime;
    struct list_head link;
} StrongSlot;

typedef struct StrongProtection {
    LkValue value;
    size_t count;
} StrongProtection;

typedef struct StrongState {
    struct list_head slots;
    StrongProtection *table;
    size_t used;
    size_t capacity;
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
    for (size_t i = 0; i < state->capacity; i++) {
        size_t count = state->table[i].count;
        state->table[i].count = 0;
        while (count--)
            JS_FreeValueRT(rt, lk_decode(state->table[i].value));
    }
    state->used = 0;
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
    free(state->table);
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

static size_t strong_home(const StrongState *state, LkValue value)
{
    return ((value >> 3) * 0x9e3779b97f4a7c15ull >> 32) & (state->capacity - 1);
}

static StrongProtection *strong_find(const StrongState *state, LkValue value)
{
    size_t i = strong_home(state, value);
    while (state->table[i].count && state->table[i].value != value)
        i = (i + 1) & (state->capacity - 1);
    return &state->table[i];
}

static void strong_grow(StrongState *state)
{
    StrongState next = { .capacity = state->capacity ? state->capacity * 2 : 16 };
    next.table = calloc(next.capacity, sizeof(*next.table));
    if (!next.table)
        abort();
    for (size_t i = 0; i < state->capacity; i++)
        if (state->table[i].count)
            *strong_find(&next, state->table[i].value) = state->table[i];
    free(state->table);
    state->table = next.table;
    state->capacity = next.capacity;
}

static void strong_remove(StrongState *state, StrongProtection *entry)
{
    size_t hole = entry - state->table;
    size_t mask = state->capacity - 1;
    state->used--;
    for (size_t i = (hole + 1) & mask; state->table[i].count; i = (i + 1) & mask) {
        size_t home = strong_home(state, state->table[i].value);
        if (((i - home) & mask) < ((i - hole) & mask))
            continue;
        state->table[hole] = state->table[i];
        hole = i;
    }
    state->table[hole].count = 0;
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
    if (state->used * 2 >= state->capacity)
        strong_grow(state);
    StrongProtection *entry = strong_find(state, value);
    if (!entry->count)
        state->used++;
    entry->value = lk_peek(lk_dup(value));
    entry->count++;
}

void Bun__JSValue__unprotect(LkValue value)
{
    if (!lk_is_heap(value))
        return;
    StrongState *state = strong_state(lk_thread_runtime->rt);
    if (!state->capacity)
        return;
    StrongProtection *entry = strong_find(state, value);
    if (!entry->count)
        return;
    if (--entry->count == 0)
        strong_remove(state, entry);
    lk_release(lk_thread_runtime, value);
}
