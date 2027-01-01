/// After wtf/ConcurrentPtrHashSet.cpp (two-clause BSD). Readers keep their table while writers publish a larger one.
#include "ConcurrentPtrHashSet.h"
#include <stdlib.h>

static bool ConcurrentPtrHashSet_find(const ConcurrentPtrTable *t, const void *ptr, uint32_t *index)
{
    if (!t)
        return false;
    uint32_t hash = (uint32_t)((uint64_t)(uintptr_t)ptr * UINT64_C(0x9e3779b97f4a7c15) >> 32);
    for (uint32_t i = hash & t->mask;; i = (i + 1) & t->mask) {
        void *entry = atomic_load_explicit(&t->entries[i], memory_order_acquire);
        if (!entry || entry == ptr) {
            *index = i;
            return entry != NULL;
        }
    }
}

static ConcurrentPtrTable *ConcurrentPtrHashSet_grow(ConcurrentPtrTable *old)
{
    if (old && old->size > UINT32_MAX / 2)
        crashBecauseMemoryIsExhausted("a set of addresses");
    uint32_t size = old ? old->size * 2 : 32;
    ConcurrentPtrTable *t = calloc(1, sizeof *t + size * sizeof *t->entries);
    if (!t)
        crashBecauseMemoryIsExhausted("a set of addresses");
    t->size = size;
    t->mask = size - 1;
    t->older = old;
    if (old) {
        for (uint32_t i = 0; i < old->size; i++) {
            void *entry = atomic_load_explicit(&old->entries[i], memory_order_relaxed);
            if (entry) {
                uint32_t index;
                ConcurrentPtrHashSet_find(t, entry, &index);
                atomic_store_explicit(&t->entries[index], entry, memory_order_relaxed);
            }
        }
        t->load = old->load;
    }
    return t;
}

bool ConcurrentPtrHashSet_contains(ConcurrentPtrHashSet *s, const void *ptr)
{
    ConcurrentPtrTable *t = atomic_load_explicit(&s->table, memory_order_acquire);
    uint32_t index;
    return ConcurrentPtrHashSet_find(t, ptr, &index);
}

bool ConcurrentPtrHashSet_add(ConcurrentPtrHashSet *s, void *ptr)
{
    if (!ptr || ConcurrentPtrHashSet_contains(s, ptr))
        return false;
    Lock_lock(&s->lock);
    ConcurrentPtrTable *t = atomic_load_explicit(&s->table, memory_order_relaxed);
    uint32_t i;
    if (ConcurrentPtrHashSet_find(t, ptr, &i)) {
        Lock_unlock(&s->lock);
        return false;
    }
    if (!t || t->load == t->size / 2) {
        t = ConcurrentPtrHashSet_grow(t);
        ConcurrentPtrHashSet_find(t, ptr, &i);
        atomic_store_explicit(&s->table, t, memory_order_release);
    }
    atomic_store_explicit(&t->entries[i], ptr, memory_order_release);
    t->load++;
    Lock_unlock(&s->lock);
    return true;
}

void ConcurrentPtrHashSet_deleteOldTables(ConcurrentPtrHashSet *s)
{
    ConcurrentPtrTable *current = atomic_load_explicit(&s->table, memory_order_relaxed);
    while (current && current->older) {
        ConcurrentPtrTable *old = current->older;
        current->older = old->older;
        free(old);
    }
}

void ConcurrentPtrHashSet_clear(ConcurrentPtrHashSet *s)
{
    ConcurrentPtrHashSet_deleteOldTables(s);
    free(atomic_exchange_explicit(&s->table, NULL, memory_order_relaxed));
}
