/// Map, Set and their iterators: one cell of storage for each table, in the order of insertion. After runtime/JSOrderedHashTable.h, JSOrderedHashTableHelper.h, HashMapHelper.h, JSMapIterator.h and
/// JSSetIterator.h (BSD, two clauses). The places of the storage are in borders/layout.h, because compiled code reads them.
///
/// Whatever can throw takes the realm and says false or gives ValueEmpty with the exception set. Values that come out are borrowed: the map holds them until the next change.
/// A question makes no cell, but it makes a rope plain, and so do all that take a key: they may collect.
#ifndef LOKMA_JS_ORDERED_HASH_TABLE_H
#define LOKMA_JS_ORDERED_HASH_TABLE_H
#include "heap.h"
#include "layout.h"

/// For the VM, behind its structures and its names. Both are roots of the VM (visitRoots).
JSCell *JSOrderedHashTable_createSentinel(VM *vm), *JSOrderedHashTable_createDeletedValue(JSGlobalObject *ctx);

/// intHash(): the hash of the bits of every key that is neither text nor BigInt. Compiled code has the same steps (AssemblyHelpers).
static inline uint32_t rapidHashMix64(uint64_t key)
{
    unsigned __int128 product = (unsigned __int128)(key ^ UINT64_C(0x2d358dccaa6c78a5)) * (key ^ UINT64_C(0x8bb84b93962eacc9));
    return (uint32_t)((uint64_t)product ^ (uint64_t)(product >> 64));
}

/// `structure` is the one of a Map or of a Set: its type decides. No storage until the first entry.
JSOrderedHashTable *JSOrderedHashTable_create(VM *vm, Structure *structure);
/// JSMap::clone, JSSet::clone: the same entries in the same order. NULL after an exception.
JSOrderedHashTable *JSOrderedHashTable_clone(JSGlobalObject *ctx, JSOrderedHashTable *from, Structure *structure);
uint32_t JSOrderedHashTable_size(const JSOrderedHashTable *t);
bool JSOrderedHashTable_has(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, bool *has);
/// `value` is for a map alone. An entry that is there keeps its place and its key.
bool JSOrderedHashTable_add(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, JSValue value);
bool JSOrderedHashTable_remove(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, bool *removed);
bool JSOrderedHashTable_clear(JSGlobalObject *ctx, JSOrderedHashTable *t);
/// tryGetStorage(): makes the storage if there is none. NULL after an exception.
JSCellButterfly *JSOrderedHashTable_materialize(JSGlobalObject *ctx, JSOrderedHashTable *t);
/// ValueUndefined if there is no such key, ValueEmpty after an exception.
JSValue JSMap_get(JSGlobalObject *ctx, JSMap *map, JSValue key);

/// The same with a key that normalizeMapKey() has made and its jsMapHash(): for compiled code, which has worked out both. No exception but for want of memory.
uint32_t JSOrderedHashTable_findNormalized(VM *vm, JSCellButterfly *storage, bool isMap, JSValue normalizedKey, uint32_t hash);
bool JSOrderedHashTable_addNormalized(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue normalizedKey, JSValue value, uint32_t hash);
bool JSOrderedHashTable_removeNormalized(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue normalizedKey, uint32_t hash, bool *removed);

/// transitAndNext(): the first living entry from `entry` on, over all newer storages. `storage` is NULL at the end. Makes nothing, so C may walk with it too.
typedef struct OrderedHashTableStep { JSCellButterfly *storage; uint32_t entry; JSValue key, value; } OrderedHashTableStep;
OrderedHashTableStep JSOrderedHashTable_transitAndNext(VM *vm, JSCellButterfly *storage, bool isMap, uint32_t entry);
/// nextAndUpdateIterationEntry(): the storage in which the next entry lies, with its number in place JSOrderedHashTable_iterationEntryIndex, or the sentinel.
JSCell *JSOrderedHashTable_nextAndUpdateIterationEntry(VM *vm, JSCellButterfly *storage, bool isMap, uint32_t entry);
JSValue JSOrderedHashTable_iterationEntryKey(JSCellButterfly *storage, bool isMap), JSMap_iterationEntryValue(JSCellButterfly *storage);

/// One step of a Map Iterator or a Set Iterator. False at the end, and from then on for good, even if the map grows. A set gives its key as the value.
bool JSMapIterator_nextKeyValue(VM *vm, JSObject *iterator, JSValue *key, JSValue *value);
void JSMapIterator_close(VM *vm, JSObject *iterator);
#endif
