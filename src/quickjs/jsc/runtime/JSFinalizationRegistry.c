/// FinalizationRegistry. After runtime/JSFinalizationRegistry.cpp and DeferredWorkTimer.cpp (BSD, two clauses).
#include "WeakClasses.h"
#include "quickjs.h"

static void append(FinalizationRegistrations *to, FinalizationRegistration r)
{
    if (to->size == to->capacity) {
        uint32_t capacity = to->capacity ? to->capacity * 2 : 1;
        FinalizationRegistration *data = realloc(to->data, capacity * sizeof *data);
        if (!data)
            crashBecauseMemoryIsExhausted("a FinalizationRegistry");
        to->data = data;
        to->capacity = capacity;
    }
    to->data[to->size++] = r;
}
static RegistrationsForToken *find(const RegistrationsByToken *t, const JSCell *token)
{
    struct AddressEntry *at = AddressMap_find(&t->index, (uintptr_t)token);
    return at ? &t->entries[at->count] : NULL;
}
static FinalizationRegistrations *ensure(RegistrationsByToken *t, JSCell *token)
{
    RegistrationsForToken *entry = find(t, token);
    if (entry)
        return &entry->registrations;
    if (t->size == t->capacity) {
        uint32_t capacity = t->capacity ? t->capacity * 2 : 4;
        RegistrationsForToken *entries = realloc(t->entries, capacity * sizeof *entries);
        if (!entries)
            crashBecauseMemoryIsExhausted("a FinalizationRegistry");
        t->entries = entries;
        t->capacity = capacity;
    }
    AddressMap_add(&t->index, (uintptr_t)token)->count = t->size;
    t->entries[t->size] = (RegistrationsForToken){ .token = token };
    return &t->entries[t->size++].registrations;
}
/// The last entry comes to the place of the one that goes.
static void removeAt(RegistrationsByToken *t, uint32_t at)
{
    free(t->entries[at].registrations.data);
    AddressMap_remove(&t->index, AddressMap_find(&t->index, (uintptr_t)t->entries[at].token));
    if (at != --t->size) {
        t->entries[at] = t->entries[t->size];
        AddressMap_find(&t->index, (uintptr_t)t->entries[at].token)->count = at;
    }
}
static void destroyTable(RegistrationsByToken *t)
{
    while (t->size)
        removeAt(t, t->size - 1);
    free(t->entries);
    AddressMap_clear(&t->index);
}

JSFinalizationRegistry *JSFinalizationRegistry_create(VM *vm, Structure *s, JSObject *callback)
{
    IsoSubspace *space = &VM_weakClasses(vm)->finalizationRegistrySpace;
    JSFinalizationRegistry *r = LocalAllocator_allocate(vm, &space->localAllocator, space->localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    memset((char *)r + sizeof(JSCell), 0, sizeof *r - sizeof(JSCell));
    WriteBarrier_initialize(&r->callback, JSValue_fromCell(callback));
    JSCell_initialize(&r->object.cell, s);
    return JSCell_finishCreation(vm, r);
}

void JSFinalizationRegistry_registerTarget(VM *vm, JSFinalizationRegistry *r, JSCell *target, JSValue holdings, JSValue token)
{
    append(token == ValueUndefined ? &r->noUnregistrationLive : ensure(&r->liveRegistrations, JSValue_asCell(token)), (FinalizationRegistration){ target, holdings });
    Heap_didAllocate(vm, sizeof(FinalizationRegistration));
    Heap_writeBarrierOwner(vm, &r->object.cell);
    ensureStillAlive(target);
}
bool JSFinalizationRegistry_unregister(JSFinalizationRegistry *r, JSCell *token)
{
    RegistrationsByToken *tables[2] = { &r->liveRegistrations, &r->deadRegistrations };
    bool result = false;
    for (int i = 0; i < 2; i++) {
        RegistrationsForToken *entry = find(tables[i], token);
        if (entry)
            removeAt(tables[i], (uint32_t)(entry - tables[i]->entries));
        result |= entry != NULL;
    }
    return result;
}

static size_t countOf(const RegistrationsByToken *t)
{
    size_t n = 0;
    for (uint32_t i = 0; i < t->size; i++)
        n += t->entries[i].registrations.size;
    return n;
}
size_t JSFinalizationRegistry_liveCount(const JSFinalizationRegistry *r) { return r->noUnregistrationLive.size + countOf(&r->liveRegistrations); }
size_t JSFinalizationRegistry_deadCount(const JSFinalizationRegistry *r) { return r->noUnregistrationDead.size + countOf(&r->deadRegistrations); }

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
static size_t visitList(const FinalizationRegistrations *list, SlotVisitor *v)
{
    for (uint32_t i = 0; i < list->size; i++)
        SlotVisitor_appendBarrier(v, &list->data[i].holdings);
    return list->capacity * sizeof *list->data;
}
static size_t visitTable(const RegistrationsByToken *t, SlotVisitor *v)
{
    size_t bytes = t->capacity * sizeof *t->entries + t->index.capacity * sizeof *t->index.table;
    for (uint32_t i = 0; i < t->size; i++)
        bytes += visitList(&t->entries[i].registrations, v);
    return bytes;
}
void JSFinalizationRegistry_visitChildren(JSCell *cell, SlotVisitor *v)
{
    const JSFinalizationRegistry *r = (const JSFinalizationRegistry *)(const void *)cell;
    JSObject_visitChildren(cell, v);
    SlotVisitor_appendBarrier(v, &r->callback);
    size_t bytes = visitTable(&r->liveRegistrations, v) + visitList(&r->noUnregistrationLive, v) + visitTable(&r->deadRegistrations, v) + visitList(&r->noUnregistrationDead, v);
    SlotVisitor_reportExtraMemoryVisited(v, bytes);
}
void JSFinalizationRegistry_destroy(VM *vm, JSCell *cell)
{
    JSFinalizationRegistry *r = (JSFinalizationRegistry *)(void *)cell;
    (void)vm;
    destroyTable(&r->liveRegistrations);
    destroyTable(&r->deadRegistrations);
    free(r->noUnregistrationLive.data);
    free(r->noUnregistrationDead.data);
}

static void schedule(VM *vm, JSFinalizationRegistry *r)
{
    WeakClasses *w = VM_weakClasses(vm);
    if (w->scheduledCount == w->scheduledCapacity) {
        uint32_t capacity = w->scheduledCapacity ? w->scheduledCapacity * 2 : 4;
        JSFinalizationRegistry **scheduled = realloc(w->scheduled, capacity * sizeof *scheduled);
        if (!scheduled)
            crashBecauseMemoryIsExhausted("the work of a FinalizationRegistry");
        w->scheduled = scheduled;
        w->scheduledCapacity = capacity;
    }
    w->scheduled[w->scheduledCount++] = r;
    r->hasAlreadyScheduledWork = true;
}
static JSGlobalObject *realmOf(const JSFinalizationRegistry *r) { return JSCell_structure(&r->object.cell)->realm; }
static bool isDead(const FinalizationRegistration *r)
{
    ASSERT(!JSValue_isCell(WriteBarrier_get(&r->holdings)) || Heap_isMarked(JSValue_asCell(WriteBarrier_get(&r->holdings))));
    return !Heap_isMarked(r->target);
}

static bool reconcile(void *opaque, void *cell, uint8_t kind)
{
    VM *vm = opaque;
    JSFinalizationRegistry *r = cell;
    (void)kind;
    FinalizationRegistrations *live = &r->noUnregistrationLive;
    uint32_t left = 0;
    for (uint32_t i = 0; i < live->size; i++) {
        if (isDead(&live->data[i]))
            append(&r->noUnregistrationDead, (FinalizationRegistration){ NULL, live->data[i].holdings });
        else
            live->data[left++] = live->data[i];
    }
    live->size = left;

    for (uint32_t i = r->deadRegistrations.size; i--;) {
        const RegistrationsForToken *entry = &r->deadRegistrations.entries[i];
        if (Heap_isMarked(entry->token))
            continue;
        for (uint32_t k = 0; k < entry->registrations.size; k++)
            append(&r->noUnregistrationDead, entry->registrations.data[k]);
        removeAt(&r->deadRegistrations, i);
    }

    for (uint32_t i = r->liveRegistrations.size; i--;) {
        RegistrationsForToken *entry = &r->liveRegistrations.entries[i];
        FinalizationRegistrations *list = &entry->registrations;
        bool keyIsDead = !Heap_isMarked(entry->token);
        left = 0;
        for (uint32_t k = 0; k < list->size; k++) {
            if (isDead(&list->data[k]))
                append(keyIsDead ? &r->noUnregistrationDead : ensure(&r->deadRegistrations, entry->token), (FinalizationRegistration){ NULL, list->data[k].holdings });
            else if (keyIsDead)
                append(&r->noUnregistrationLive, list->data[k]);
            else
                list->data[left++] = list->data[k];
        }
        list->size = left;
        if (!left)
            removeAt(&r->liveRegistrations, i);
    }

    if (!r->hasAlreadyScheduledWork && JSFinalizationRegistry_deadCount(r))
        schedule(vm, r);
    return false;
}
void JSFinalizationRegistry_reconcileAll(VM *vm, CollectionScope scope)
{
    WeakClasses *w = VM_weakClasses(vm);
    uint32_t before = w->scheduledCount;
    (void)scope;
    Subspace_forEachMarkedCell(&w->finalizationRegistrySpace.base, reconcile, vm);
    if (w->scheduledCount != before && w->scheduleWorkSoon)
        w->scheduleWorkSoon(vm);
}

/// JSGlobalObject::m_weakTickets: the realm holds the registries whose job waits.
void JSFinalizationRegistry_visitScheduled(void *vm, SlotVisitor *v)
{
    const WeakClasses *w = VM_weakClasses(vm);
    for (uint32_t i = 0; i < w->scheduledCount; i++)
        if (SlotVisitor_isMarked(v, realmOf(w->scheduled[i])))
            SlotVisitor_appendCell(v, w->scheduled[i]);
}
/// DeferredWorkTimer::cancelPendingWork
void JSFinalizationRegistry_cancelPendingWork(VM *vm, CollectionScope scope)
{
    WeakClasses *w = VM_weakClasses(vm);
    uint32_t left = 0;
    (void)scope;
    for (uint32_t i = 0; i < w->scheduledCount; i++)
        if (Heap_isMarked(w->scheduled[i]))
            w->scheduled[left++] = w->scheduled[i];
    w->scheduledCount = left;
}

JSValue JSFinalizationRegistry_takeDeadHoldingsValue(JSFinalizationRegistry *r)
{
    if (r->noUnregistrationDead.size)
        return WriteBarrier_get(&r->noUnregistrationDead.data[--r->noUnregistrationDead.size].holdings);
    if (!r->deadRegistrations.size)
        return ValueEmpty;
    FinalizationRegistrations *list = &r->deadRegistrations.entries[r->deadRegistrations.size - 1].registrations;
    JSValue result = WriteBarrier_get(&list->data[--list->size].holdings);
    if (!list->size)
        removeAt(&r->deadRegistrations, r->deadRegistrations.size - 1);
    return result;
}
bool JSFinalizationRegistry_runFinalizationCleanup(JSGlobalObject *ctx, JSFinalizationRegistry *r)
{
    JSValue holdings;
    while ((holdings = JSFinalizationRegistry_takeDeadHoldingsValue(r)) != ValueEmpty) {
        JSValue result = JS_Call(ctx, WriteBarrier_get(&r->callback), ValueUndefined, 1, &holdings);
        if (JS_IsException(result))
            return false;
        JS_FreeValue(ctx, result);
    }
    ensureStillAlive(r);
    return true;
}

bool WeakClasses_hasScheduledWork(VM *vm) { return VM_weakClasses(vm)->scheduledCount; }
bool WeakClasses_runFinalizationRegistries(VM *vm, JSGlobalObject **realm)
{
    WeakClasses *w = VM_weakClasses(vm);
    uint32_t suspended = 0;
    *realm = NULL;
    for (uint32_t wanted = w->scheduledCount; wanted && suspended < w->scheduledCount; wanted--) {
        JSFinalizationRegistry *r = w->scheduled[suspended];
        JSGlobalObject *ctx = realmOf(r);
        ScriptExecutionStatus status = w->scriptExecutionStatus ? w->scriptExecutionStatus(ctx) : ScriptExecutionStatus_Running;
        if (status == ScriptExecutionStatus_Suspended) {
            suspended++;
            continue;
        }
        w->scheduledCount--;
        memmove(&w->scheduled[suspended], &w->scheduled[suspended + 1], (w->scheduledCount - suspended) * sizeof *w->scheduled);
        if (status == ScriptExecutionStatus_Stopped)
            continue;
        r->hasAlreadyScheduledWork = false;
        *realm = ctx;
        if (!JSFinalizationRegistry_runFinalizationCleanup(ctx, r))
            return false;
    }
    return true;
}
