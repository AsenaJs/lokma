/// After wtf/ConcurrentPtrHashSet.cpp (two-clause BSD). While a table grows, `table` leads to one of size 0 that is always full: who added to the old one behind the copying sees that it was
/// replaced and adds again, and waits for the lock there. An empty set has that table too, so that a heap without such addresses has no memory for them.
#include "ConcurrentPtrHashSet.h"
#include <stdlib.h>

enum { initialSize = 32 };
static ConcurrentPtrTable *newTable(uint32_t size)
{
    ConcurrentPtrTable *t = calloc(1, sizeof *t + size * sizeof *t->entries);
    if (!t)
        crashBecauseMemoryIsExhausted("a set of addresses");
    t->size = size;
    t->mask = size - 1;
    return t;
}
static uint32_t hash(const void *ptr) { return (uint32_t)((uint64_t)(uintptr_t)ptr * UINT64_C(0x9e3779b97f4a7c15) >> 32); }

/// The place of `ptr`, or the empty one where it would stand.
static uint32_t placeOf(ConcurrentPtrTable *t, const void *ptr)
{
    uint32_t i = hash(ptr) & t->mask;
    for (void *entry; (entry = atomic_load_explicit(&t->entries[i], memory_order_relaxed)) && entry != ptr;)
        i = (i + 1) & t->mask;
    return i;
}
static void resizeIfNecessary(ConcurrentPtrHashSet *s)
{
    Lock_lock(&s->lock);
    ConcurrentPtrTable *old = s->newest;
    if (old && atomic_load_explicit(&old->load, memory_order_relaxed) < old->size / 2) {
        Lock_unlock(&s->lock);
        return;
    }
    atomic_store(&s->table, NULL);
    ConcurrentPtrTable *t = newTable(old ? old->size * 2 : initialSize);
    uint32_t load = 0;
    for (uint32_t i = 0; old && i < old->size; i++) {
        void *entry = atomic_load(&old->entries[i]);
        if (!entry)
            continue;
        atomic_store_explicit(&t->entries[placeOf(t, entry)], entry, memory_order_relaxed);
        load++;
    }
    atomic_store_explicit(&t->load, load, memory_order_relaxed);
    t->older = old;
    s->newest = t;
    atomic_store(&s->table, t);
    Lock_unlock(&s->lock);
}
/// One that was added to a table that was being copied is added again, and may find itself there: it is new all the same. JavaScriptCore says "not new" then, and a round of constraints could miss it.
bool ConcurrentPtrHashSet_add(ConcurrentPtrHashSet *s, void *ptr)
{
    bool didAdd = false;
    for (;;) {
        ConcurrentPtrTable *t = atomic_load_explicit(&s->table, memory_order_acquire);
        uint32_t i = t ? placeOf(t, ptr) : 0;
        if (t && atomic_load_explicit(&t->entries[i], memory_order_relaxed))
            return didAdd;
        if (!t || atomic_fetch_add(&t->load, 1) >= t->size / 2) {
            resizeIfNecessary(s);
            continue;
        }
        for (;; i = (i + 1) & t->mask) {
            void *entry = NULL;
            if (atomic_compare_exchange_strong(&t->entries[i], &entry, ptr))
                break;
            if (entry == ptr)
                return didAdd;
        }
        didAdd = true;
        if (atomic_load(&s->table) == t)
            return true;
    }
}
bool ConcurrentPtrHashSet_contains(ConcurrentPtrHashSet *s, const void *ptr)
{
    ConcurrentPtrTable *t = atomic_load_explicit(&s->table, memory_order_acquire);
    if (!t) {
        Lock_lock(&s->lock);
        t = s->newest;
        Lock_unlock(&s->lock);
    }
    return t && atomic_load_explicit(&t->entries[placeOf(t, ptr)], memory_order_relaxed);
}
void ConcurrentPtrHashSet_deleteOldTables(ConcurrentPtrHashSet *s)
{
    for (ConcurrentPtrTable *t = s->newest ? s->newest->older : NULL, *older; t; t = older) {
        older = t->older;
        free(t);
    }
    if (s->newest)
        s->newest->older = NULL;
}
void ConcurrentPtrHashSet_clear(ConcurrentPtrHashSet *s)
{
    ConcurrentPtrHashSet_deleteOldTables(s);
    free(s->newest);
    s->newest = NULL;
    atomic_store_explicit(&s->table, NULL, memory_order_relaxed);
}
