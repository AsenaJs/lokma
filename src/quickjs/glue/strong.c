void Bun__FetchResponse_finalize(void *context);

enum {
    STRONG_WEAK_FETCH_RESPONSE = 1,
};

typedef struct StrongSlot {
    LkValue value;
    LkRuntime *runtime;
    struct list_head link;
} StrongSlot;

typedef struct StrongProtection {
    LkValue value;
    size_t count;
} StrongProtection;

typedef struct StrongWeak {
    struct list_head link;
    LkRuntime *runtime;
    LkValue value;
    union {
        /// While `is_watching`.
        JSWeakRefRecord direct;
        /// With a `record`, whose value is the notice.
        JSMapState map;
    };
    JSMapRecord *record;
    bool is_watching;
    LkInstance *notice;
    void *context;
    bool holds;
    bool ends_with_engine;
} StrongWeak;

typedef struct StrongState {
    struct list_head slots;
    struct list_head weaks;
    const LkClass *notice_class;
    StrongProtection *table;
    size_t used;
    size_t capacity;
} StrongState;

static void strong_weak_clear(StrongWeak *weak)
{
    if (weak->notice) {
        weak->notice->native = NULL;
        weak->notice = NULL;
    }
    if (weak->is_watching)
        js_unwatch_target(lk_decode(weak->value), &weak->direct);
    if (weak->record)
        map_delete_record(weak->runtime->rt, &weak->map, weak->record);
    if (weak->holds) {
        weak->holds = false;
        lk_release(weak->runtime, weak->value);
    }
}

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
        list_for_each(el, &state->weaks) {
            StrongWeak *weak = list_entry(el, StrongWeak, link);
            if (weak->holds) {
                weak->holds = false;
                JS_FreeValueRT(rt, lk_decode(weak->value));
            }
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
        while (!list_empty(&state->weaks)) {
            StrongWeak *weak = list_entry(state->weaks.next, StrongWeak, link);
            list_del(&weak->link);
            strong_weak_clear(weak);
            weak->runtime = NULL;
            if (weak->ends_with_engine)
                free(weak);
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
    if (!state->slots.next) {
        init_list_head(&state->slots);
        init_list_head(&state->weaks);
    }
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

/// The heap values that `Strong` handles and `Bun__JSValue__protect` keep alive. The list belongs to the caller, who frees
/// it, the references in it do not.
LkValue *lk_strong_values(JSRuntime *rt, size_t *count)
{
    StrongState *state = strong_state(rt);
    size_t capacity = state->used;
    struct list_head *el;
    list_for_each(el, &state->slots)
        capacity++;
    LkValue *values = malloc(sizeof(*values) * (capacity + 1));
    if (!values)
        abort();
    *count = 0;
    list_for_each(el, &state->slots) {
        LkValue value = list_entry(el, StrongSlot, link)->value;
        if (lk_is_heap(value))
            values[(*count)++] = value;
    }
    for (size_t i = 0; i < state->capacity; i++)
        if (state->table[i].count)
            values[(*count)++] = state->table[i].value;
    return values;
}

static void strong_weak_watch(StrongWeak *weak, JSValueConst target)
{
    JSRuntime *rt = weak->runtime->rt;
    JSMapRecord *record = js_mallocz_rt(rt, sizeof(*record));
    JSWeakRefRecord *reference = js_malloc_rt(rt, sizeof(*reference));
    if (!record || !reference)
        abort();
    weak->map.is_weak = true;
    weak->map.is_reached = true;
    weak->map.hash_table = &weak->record;
    weak->map.hash_size = 1;
    weak->map.record_count = 1;
    init_list_head(&weak->map.records);
    record->ref_count = 1;
    record->map = &weak->map;
    record->key = unsafe_unconst(target);
    record->value = JS_UNDEFINED;
    list_add_tail(&record->link, &weak->map.records);
    weak->record = record;
    reference->kind = JS_WEAK_REF_KIND_MAP;
    reference->u.map_record = record;
    record->weak = reference;
    insert_weakref_record(target, reference);
}

static StrongWeak *strong_weak_new(LkRuntime *runtime, LkValue value, bool has_notice)
{
    StrongWeak *weak = calloc(1, sizeof(*weak));
    if (!weak)
        abort();
    weak->runtime = runtime;
    weak->value = value;
    list_add_tail(&weak->link, &strong_state(runtime->rt)->weaks);
    JSValueConst target = lk_decode(value);
    if (is_valid_weakref_target(target)) {
        if (has_notice)
            strong_weak_watch(weak, target);
        else
            js_watch_target(target, &weak->direct, &weak->is_watching);
    } else {
        weak->holds = true;
        lk_dup(value);
    }
    return weak;
}

static void strong_weak_notify(void *native)
{
    StrongWeak *weak = native;
    if (!weak)
        return;
    weak->notice = NULL;
    Bun__FetchResponse_finalize(weak->context);
}

static void strong_weak_expect_notice(StrongWeak *weak, JSContext *ctx, void *context)
{
    StrongState *state = strong_state(weak->runtime->rt);
    if (!state->notice_class)
        state->notice_class = lk_class_register(weak->runtime->rt, "WeakNotice", 0, strong_weak_notify);
    JSValue notice = lk_instance_create(ctx, state->notice_class, JS_NULL, weak);
    if (JS_IsException(notice))
        abort();
    weak->notice = lk_instance_of(notice, state->notice_class);
    weak->context = context;
    weak->record->value = notice;
}

static LkValue strong_weak_read(const StrongWeak *weak)
{
    LkValue v = weak->value;
    if (!weak->holds) {
        if (!weak->is_watching && !weak->record)
            return LK_EMPTY;
        JSRuntime *rt = weak->runtime->rt;
        void *pointer = (void *)(uintptr_t)(v & ~LK_KIND_MASK);
        if (unlikely(JS_REF_COUNT(pointer) == 0))
            return LK_EMPTY;
        if (unlikely(rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES) &&
            (v & LK_KIND_MASK) == LK_KIND_OBJECT && JS_GC_MARK(pointer))
            return LK_EMPTY;
        JS_REF_COUNT_INC(pointer);
        assert(weak->runtime->depth > 0 && "a value was made with no open scope");
        lk_pool_push(weak->runtime, v);
        return v;
    }
    return lk_own_again(weak->runtime, v);
}

static void strong_weak_delete(StrongWeak *weak)
{
    strong_weak_clear(weak);
    if (weak->runtime)
        list_del(&weak->link);
    free(weak);
}

StrongWeak *Bun__WeakRef__new(JSContext *ctx, LkValue value, uint32_t kind, void *context)
{
    bool has_notice = kind == STRONG_WEAK_FETCH_RESPONSE && context;
    StrongWeak *weak = strong_weak_new(lk_runtime(ctx), value, has_notice);
    if (has_notice && weak->record)
        strong_weak_expect_notice(weak, ctx, context);
    return weak;
}

LkValue Bun__WeakRef__get(StrongWeak *weak)
{
    return strong_weak_read(weak);
}

void Bun__WeakRef__clear(StrongWeak *weak)
{
    strong_weak_clear(weak);
}

void Bun__WeakRef__delete(StrongWeak *weak)
{
    strong_weak_delete(weak);
}

StrongWeak *JSC__WeakImpl__allocate(LkValue cell)
{
    StrongWeak *weak = strong_weak_new(lk_thread_runtime, cell, false);
    weak->ends_with_engine = true;
    return weak;
}

LkValue JSC__WeakImpl__get(StrongWeak *weak)
{
    return strong_weak_read(weak);
}

void JSC__WeakImpl__deallocate(StrongWeak *weak)
{
    strong_weak_delete(weak);
}

typedef struct StrongList {
    LkRuntime *runtime;
    LkValue *items;
    size_t length;
    size_t capacity;
    LkValue inline_items[16];
} StrongList;

_Static_assert(sizeof(StrongList) <= 21 * sizeof(void *), "Storage in src/jsc/MarkedList.rs");

static void strong_list_init(StrongList *list, LkRuntime *runtime)
{
    list->runtime = runtime;
    list->items = list->inline_items;
    list->length = 0;
    list->capacity = sizeof(list->inline_items) / sizeof(list->inline_items[0]);
}

static bool strong_list_reserve(StrongList *list, size_t additional)
{
    if (additional <= list->capacity - list->length)
        return true;
    if (additional > SIZE_MAX / sizeof(LkValue) - list->length)
        return false;
    size_t needed = list->length + additional;
    size_t capacity = needed > list->capacity * 2 ? needed : list->capacity * 2;
    bool is_inline = list->items == list->inline_items;
    LkValue *items = realloc(is_inline ? NULL : list->items, capacity * sizeof(LkValue));
    if (!items)
        return false;
    if (is_inline)
        memcpy(items, list->inline_items, list->length * sizeof(LkValue));
    list->items = items;
    list->capacity = capacity;
    return true;
}

static bool strong_list_try_push(StrongList *list, LkValue value)
{
    if (!strong_list_reserve(list, 1))
        return false;
    lk_dup(value);
    list->items[list->length++] = value;
    return true;
}

static void strong_list_truncate(StrongList *list, size_t length)
{
    while (list->length > length)
        lk_release(list->runtime, list->items[--list->length]);
}

static void strong_list_destroy(StrongList *list)
{
    strong_list_truncate(list, 0);
    if (list->items != list->inline_items)
        free(list->items);
}

void Bun__MarkedList__construct(StrongList *list, JSRuntime *rt)
{
    strong_list_init(list, lk_runtime_of(rt));
}

void Bun__MarkedList__destroy(StrongList *list)
{
    strong_list_destroy(list);
}

void Bun__MarkedList__push(StrongList *list, LkValue value)
{
    if (!strong_list_try_push(list, value))
        abort();
}

bool Bun__MarkedList__tryPush(StrongList *list, LkValue value)
{
    return strong_list_try_push(list, value);
}

void Bun__MarkedList__pushEmpty(StrongList *list, size_t count)
{
    if (!strong_list_reserve(list, count))
        abort();
    memset(list->items + list->length, 0, count * sizeof(LkValue));
    list->length += count;
}

size_t Bun__MarkedList__size(const StrongList *list)
{
    return list->length;
}

LkValue *Bun__MarkedList__data(StrongList *list)
{
    return list->items;
}

void Bun__MarkedList__truncate(StrongList *list, size_t length)
{
    strong_list_truncate(list, length);
}

typedef struct StrongArguments {
    StrongList list;
    bool overflowed;
} StrongArguments;

void MarkedArgumentBuffer__run(void *context, void (*callback)(void *context, void *arguments))
{
    StrongArguments arguments = { .overflowed = false };
    strong_list_init(&arguments.list, lk_thread_runtime);
    callback(context, &arguments);
    strong_list_destroy(&arguments.list);
}

void MarkedArgumentBuffer__append(StrongArguments *arguments, LkValue value)
{
    if (!strong_list_try_push(&arguments->list, value))
        arguments->overflowed = true;
}

size_t MarkedArgumentBuffer__size(const StrongArguments *arguments)
{
    return arguments->list.length;
}

static LkValue strong_array_of(JSContext *ctx, const LkValue *items, size_t count)
{
    if (count > INT32_MAX) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    JSValue *values = js_malloc(ctx, count ? count * sizeof(*values) : 1);
    if (!values)
        return LK_EMPTY;
    for (size_t i = 0; i < count; i++)
        values[i] = items[i] == LK_EMPTY ? JS_UNDEFINED : lk_dup(items[i]);
    JSValue array = JS_NewArrayFrom(ctx, count, values);
    js_free(ctx, values);
    return lk_own(ctx, array);
}

LkValue MarkedArgumentBuffer__constructArray(const StrongArguments *arguments, JSContext *ctx)
{
    if (arguments->overflowed) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    return strong_array_of(ctx, arguments->list.items, arguments->list.length);
}

LkValue MarkedArgumentBuffer__constructArrayOfRange(const StrongArguments *arguments, JSContext *ctx, size_t start, size_t end)
{
    if (start > end || end > arguments->list.length)
        abort();
    return strong_array_of(ctx, arguments->list.items + start, end - start);
}
