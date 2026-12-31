/// A set of addresses that several threads ask and add to at the same time; nothing is taken out. After wtf/ConcurrentPtrHashSet.h (two-clause BSD). Zeroed it is empty.
#ifndef LOKMA_CONCURRENT_PTR_HASH_SET_H
#define LOKMA_CONCURRENT_PTR_HASH_SET_H
#include "wtf.h"

/// `size` is a power of two. A table that became too small stays until clear() or deleteOldTables(): somebody may be reading it.
typedef struct ConcurrentPtrTable { struct ConcurrentPtrTable *older; uint32_t size, mask; _Atomic uint32_t load; void *_Atomic entries[]; } ConcurrentPtrTable;
typedef struct ConcurrentPtrHashSet { ConcurrentPtrTable *_Atomic table; ConcurrentPtrTable *newest; Lock lock; } ConcurrentPtrHashSet;

/// True: it was not there. NULL is not allowed.
bool ConcurrentPtrHashSet_add(ConcurrentPtrHashSet *s, void *ptr);
bool ConcurrentPtrHashSet_contains(ConcurrentPtrHashSet *s, const void *ptr);
/// Only while nobody else has the set.
void ConcurrentPtrHashSet_deleteOldTables(ConcurrentPtrHashSet *s), ConcurrentPtrHashSet_clear(ConcurrentPtrHashSet *s);
#endif
