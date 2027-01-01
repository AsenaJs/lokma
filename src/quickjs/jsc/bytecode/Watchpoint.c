/// Sets of watchpoints: "I rely on this", and a call at the moment before it stops being true. After bytecode/Watchpoint.cpp, bytecode/Watchpoint.h, runtime/InferredValue.h,
/// runtime/InferredValueInlines.h and wtf/SentinelLinkedList.h (two-clause BSD).
#include "WatchpointInternals.h"

void SentinelLinkedList_push(SentinelNode *list, SentinelNode *node)
{
    ASSERT(!node->prev && !node->next);
    SentinelNode *next = list->next;
    node->prev = list;
    node->next = next;
    list->next = node;
    next->prev = node;
}

void SentinelLinkedList_append(SentinelNode *list, SentinelNode *node)
{
    ASSERT(!node->prev && !node->next);
    SentinelNode *prev = list->prev;
    node->prev = prev;
    node->next = list;
    prev->next = node;
    list->prev = node;
}

void SentinelNode_remove(SentinelNode *node)
{
    ASSERT(node->prev && node->next);
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->prev = node->next = NULL;
}

void SentinelLinkedList_takeFrom(SentinelNode *list, SentinelNode *other)
{
    if (SentinelLinkedList_isEmpty(other))
        return;
    list->prev->next = other->next;
    other->next->prev = list->prev;
    list->prev = other->prev;
    list->prev->next = list;
    SentinelNode_init(other);
}

void Watchpoint_destroy(Watchpoint *w)
{
    if (Watchpoint_isOnList(w))
        SentinelNode_remove(&w->node);
}

static void Watchpoint_fire(VM *vm, Watchpoint *w, const FireDetail *detail)
{
    RELEASE_ASSERT(!Watchpoint_isOnList(w));
    switch ((WatchpointType)w->type) {
#define DISPATCH(name, Struct) \
    case Watchpoint_##name: \
        Struct##_fireInternal(vm, (struct Struct *)(void *)w, detail); \
        return;
        FOR_EACH_WATCHPOINT_TYPE(DISPATCH)
#undef DISPATCH
    }
    abort();
}

static void storeStateWithStoreFence(WatchpointSet *s, WatchpointState state)
{
    atomic_store_explicit(&s->state, state, memory_order_release);
    storeStoreFence();
}

void WatchpointSet_init(WatchpointSet *s, WatchpointState state)
{
    atomic_init(&s->refCount, 1);
    atomic_init(&s->state, state);
    atomic_init(&s->setIsNotEmpty, false);
    SentinelNode_init(&s->set);
}

WatchpointSet *WatchpointSet_create(WatchpointState state)
{
    WatchpointSet *s = fastZeroedMalloc(sizeof *s);
    WatchpointSet_init(s, state);
    return s;
}

void WatchpointSet_destroy(WatchpointSet *s)
{
    while (!SentinelLinkedList_isEmpty(&s->set))
        SentinelNode_remove(s->set.next);
}

void WatchpointSet_ref(WatchpointSet *s) { atomic_fetch_add_explicit(&s->refCount, 1, memory_order_relaxed); }

void WatchpointSet_deref(WatchpointSet *s)
{
    if (atomic_fetch_sub_explicit(&s->refCount, 1, memory_order_acq_rel) != 1)
        return;
    WatchpointSet_destroy(s);
    free(s);
}

bool WatchpointSet_isStillValid(const WatchpointSet *s) { return WatchpointSet_state(s) != IsInvalidated; }

void WatchpointSet_add(WatchpointSet *s, Watchpoint *w)
{
    ASSERT(WatchpointSet_state(s) != IsInvalidated);
    if (!w)
        return;
    SentinelLinkedList_push(&s->set, &w->node);
    atomic_store_explicit(&s->setIsNotEmpty, true, memory_order_relaxed);
    atomic_store_explicit(&s->state, IsWatched, memory_order_relaxed);
}

void WatchpointSet_startWatching(WatchpointSet *s)
{
    ASSERT(WatchpointSet_state(s) != IsInvalidated);
    if (WatchpointSet_state(s) != IsWatched)
        storeStateWithStoreFence(s, IsWatched);
}

static void fireAllWatchpoints(VM *vm, WatchpointSet *s, const FireDetail *detail)
{
    RELEASE_ASSERT(WatchpointSet_hasBeenInvalidated(s));
    Heap_incrementDeferralDepth(vm);
    while (!SentinelLinkedList_isEmpty(&s->set)) {
        Watchpoint *w = (Watchpoint *)(void *)s->set.next;
        SentinelNode_remove(&w->node);
        Watchpoint_fire(vm, w, detail);
    }
    Heap_decrementDeferralDepth(vm);
}

void WatchpointSet_fireAll(VM *vm, WatchpointSet *s, const FireDetail *detail)
{
    if (WatchpointSet_state(s) != IsWatched)
        return;
    storeStateWithStoreFence(s, IsInvalidated);
    fireAllWatchpoints(vm, s, detail);
}

void WatchpointSet_touch(VM *vm, WatchpointSet *s, const FireDetail *detail)
{
    if (WatchpointSet_state(s) == ClearWatchpoint)
        WatchpointSet_startWatching(s);
    else
        WatchpointSet_fireAll(vm, s, detail);
}

void WatchpointSet_invalidate(VM *vm, WatchpointSet *s, const FireDetail *detail)
{
    if (WatchpointSet_state(s) == IsWatched)
        WatchpointSet_fireAll(vm, s, detail);
    else if (WatchpointSet_state(s) != IsInvalidated)
        storeStateWithStoreFence(s, IsInvalidated);
}

void DeferredWatchpointFire_takeWatchpointsToFire(DeferredWatchpointFire *d, WatchpointSet *from)
{
    WatchpointSet *to = &d->watchpointsToFire;
    ASSERT(WatchpointSet_state(to) == ClearWatchpoint);
    ASSERT(WatchpointSet_state(from) == IsWatched);
    SentinelLinkedList_takeFrom(&to->set, &from->set);
    atomic_store_explicit(&to->setIsNotEmpty, WatchpointSet_isBeingWatched(from), memory_order_relaxed);
    atomic_store_explicit(&to->state, WatchpointSet_state(from), memory_order_relaxed);
    atomic_store_explicit(&from->setIsNotEmpty, false, memory_order_relaxed);
    storeStateWithStoreFence(from, IsInvalidated);
}

void DeferredWatchpointFire_fire(VM *vm, DeferredWatchpointFire *d, const FireDetail *detail) { WatchpointSet_fireAll(vm, &d->watchpointsToFire, detail); }

static bool isThin(uintptr_t data) { return data & 1; }
static WatchpointState decodeState(uintptr_t data) { return (WatchpointState)(data >> 1 & 3); }
static uintptr_t loadData(const InlineWatchpointSet *s) { return atomic_load_explicit(&s->data, memory_order_relaxed); }

static WatchpointSet *fat(uintptr_t data)
{
    ASSERT(data && !isThin(data));
    return (WatchpointSet *)data;
}

static void storeThinWithStoreFence(InlineWatchpointSet *s, WatchpointState state)
{
    atomic_store_explicit(&s->data, InlineWatchpointSet_encodeState(state), memory_order_release);
    storeStoreFence();
}

static void fireProtected(VM *vm, WatchpointSet *s, const FireDetail *detail)
{
    WatchpointSet_ref(s);
    WatchpointSet_fireAll(vm, s, detail);
    WatchpointSet_deref(s);
}

void InlineWatchpointSet_destroy(InlineWatchpointSet *s)
{
    uintptr_t data = loadData(s);
    if (!isThin(data))
        WatchpointSet_deref(fat(data));
}

WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *s)
{
    uintptr_t data = atomic_load_explicit(&s->data, memory_order_acquire);
    return isThin(data) ? decodeState(data) : WatchpointSet_state(fat(data));
}

WatchpointSet *InlineWatchpointSet_inflatedSetConcurrently(const InlineWatchpointSet *s)
{
    uintptr_t data = atomic_load_explicit(&s->data, memory_order_acquire);
    return isThin(data) ? NULL : fat(data);
}

bool InlineWatchpointSet_isBeingWatched(const InlineWatchpointSet *s)
{
    uintptr_t data = atomic_load_explicit(&s->data, memory_order_acquire);
    return !isThin(data) && WatchpointSet_isBeingWatched(fat(data));
}

WatchpointSet *InlineWatchpointSet_inflate(InlineWatchpointSet *s)
{
    uintptr_t data = loadData(s);
    if (!isThin(data))
        return fat(data);
    WatchpointSet *result = WatchpointSet_create(decodeState(data));
    atomic_store_explicit(&s->data, (uintptr_t)result, memory_order_release);
    return result;
}

void InlineWatchpointSet_add(InlineWatchpointSet *s, Watchpoint *w) { WatchpointSet_add(InlineWatchpointSet_inflate(s), w); }

void InlineWatchpointSet_startWatching(InlineWatchpointSet *s)
{
    uintptr_t data = loadData(s);
    if (!isThin(data)) {
        WatchpointSet_startWatching(fat(data));
        return;
    }
    ASSERT(decodeState(data) != IsInvalidated);
    atomic_store_explicit(&s->data, InlineWatchpointSet_encodeState(IsWatched), memory_order_relaxed);
}

void InlineWatchpointSet_fireAll(VM *vm, InlineWatchpointSet *s, const FireDetail *detail)
{
    uintptr_t data = loadData(s);
    if (!isThin(data)) {
        if (WatchpointSet_state(fat(data)) == IsWatched)
            fireProtected(vm, fat(data), detail);
        return;
    }
    if (decodeState(data) != ClearWatchpoint)
        storeThinWithStoreFence(s, IsInvalidated);
}

void InlineWatchpointSet_invalidate(VM *vm, InlineWatchpointSet *s, const FireDetail *detail)
{
    uintptr_t data = loadData(s);
    if (!isThin(data)) {
        if (WatchpointSet_state(fat(data)) == IsWatched)
            fireProtected(vm, fat(data), detail);
        else
            WatchpointSet_invalidate(vm, fat(data), detail);
        return;
    }
    if (decodeState(data) != IsInvalidated)
        storeThinWithStoreFence(s, IsInvalidated);
}

void InlineWatchpointSet_touch(VM *vm, InlineWatchpointSet *s, const FireDetail *detail)
{
    uintptr_t data = loadData(s);
    switch (InlineWatchpointSet_state(s)) {
    case IsInvalidated:
        return;
    case ClearWatchpoint:
        if (isThin(data))
            storeThinWithStoreFence(s, IsWatched);
        else
            WatchpointSet_startWatching(fat(data));
        return;
    case IsWatched:
        InlineWatchpointSet_fireAll(vm, s, detail);
        return;
    }
    abort();
}

enum { InferredValue_tagMask = 7 };
static void *thinValue(uintptr_t data) { return (void *)(data & ~(uintptr_t)InferredValue_tagMask); }
static InferredValueWatchpointSet *fatValue(uintptr_t data) { return (InferredValueWatchpointSet *)(void *)fat(data); }

void InferredValue_destroy(InferredValue *v)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_relaxed);
    if (!isThin(data))
        WatchpointSet_deref(&fatValue(data)->base);
}

WatchpointState InferredValue_state(const InferredValue *v)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_acquire);
    return isThin(data) ? decodeState(data) : WatchpointSet_state(&fatValue(data)->base);
}

void *InferredValue_inferredValue(const InferredValue *v)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_acquire);
    return isThin(data) ? thinValue(data) : atomic_load_explicit(&fatValue(data)->value, memory_order_acquire);
}

bool InferredValue_isBeingWatched(const InferredValue *v)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_acquire);
    return !isThin(data) && WatchpointSet_isBeingWatched(&fatValue(data)->base);
}

void InferredValue_add(InferredValue *v, Watchpoint *w)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_relaxed);
    if (isThin(data)) {
        InferredValueWatchpointSet *set = fastZeroedMalloc(sizeof *set);
        WatchpointSet_init(&set->base, decodeState(data));
        atomic_init(&set->value, thinValue(data));
        data = (uintptr_t)set;
        atomic_store_explicit(&v->data, data, memory_order_release);
    }
    WatchpointSet_add(&fatValue(data)->base, w);
}

void InferredValue_invalidate(VM *vm, InferredValue *v, const FireDetail *detail)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_relaxed);
    if (isThin(data)) {
        atomic_store_explicit(&v->data, InlineWatchpointSet_encodeState(IsInvalidated), memory_order_relaxed);
        return;
    }
    InferredValueWatchpointSet *set = fatValue(data);
    atomic_store_explicit(&set->value, NULL, memory_order_relaxed);
    WatchpointSet_invalidate(vm, &set->base, detail);
}

void InferredValue_notifyWrite(VM *vm, JSCell *owner, InferredValue *v, void *value, const FireDetail *detail)
{
    uintptr_t data = atomic_load_explicit(&v->data, memory_order_relaxed);
    WatchpointState state = InferredValue_state(v);
    if (state == IsWatched && !isThin(data) && !InferredValue_inferredValue(v))
        state = ClearWatchpoint;
    switch (state) {
    case IsInvalidated:
        return;
    case ClearWatchpoint:
        ASSERT(value && !((uintptr_t)value & InferredValue_tagMask));
        if (isThin(data))
            atomic_store_explicit(&v->data, (uintptr_t)value | InlineWatchpointSet_encodeState(IsWatched), memory_order_release);
        else
            atomic_store_explicit(&fatValue(data)->value, value, memory_order_release);
        Heap_writeBarrier(vm, owner, JSValue_fromCell(value));
        if (!isThin(data))
            WatchpointSet_startWatching(&fatValue(data)->base);
        return;
    case IsWatched:
        if (InferredValue_inferredValue(v) != value)
            InferredValue_invalidate(vm, v, detail);
        return;
    }
    abort();
}

bool InferredValue_hasDeadWeakReferenceAtGCEnd(const InferredValue *v)
{
    void *value = InferredValue_inferredValue(v);
    return value && !Heap_isMarked(value);
}

void InferredValue_reconcileWeakReferencesAtGCEnd(VM *vm, InferredValue *v)
{
    if (InferredValue_hasDeadWeakReferenceAtGCEnd(v))
        InferredValue_invalidate(vm, v, &(FireDetail){ .what = "InferredValue clean-up during GC" });
}
