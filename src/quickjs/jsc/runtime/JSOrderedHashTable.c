/// The ordered hash table behind Map and Set. After runtime/JSOrderedHashTableHelper.h, JSOrderedHashTable.h, HashMapHelper.h, JSMapIterator.h, and JSBigInt::computeHash (BSD, two clauses).
#include "JSOrderedHashTable.h"
#include "JSBigInt.h"
#include "JSCell.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include <math.h>
#include <string.h>

#define at(storage, index) ((storage)->values[index])
typedef JSCellButterfly Storage;
enum { InvalidIndex = JSOrderedHashTable_InvalidTableIndex, MemcpyCopyMinimumCapacity = 1024, maximumLength = 0x10000000 };

static inline bool isMapTable(const JSOrderedHashTable *t) { return t->object.cell.type == JSMapType; }
static inline uint32_t entrySizeOf(bool isMap) { return isMap ? JSMap_EntrySize : JSSet_EntrySize; }
static inline uint32_t number(const Storage *s, uint32_t index) { return (uint32_t)JSValue_asInt32(at(s, index)); }
static inline void setPlain(Storage *s, uint32_t index, JSValue v) { __atomic_store_n(&at(s, index), v, __ATOMIC_RELAXED); }
static inline void setNumber(Storage *s, uint32_t index, uint32_t n) { setPlain(s, index, JSValue_fromInt32((int32_t)n)); }
static inline uint32_t aliveCount(const Storage *s) { return number(s, JSOrderedHashTable_aliveEntryCountIndex); }
static inline uint32_t deletedCount(const Storage *s) { return number(s, JSOrderedHashTable_deletedEntryCountIndex); }
static inline uint32_t capacityOf(const Storage *s) { return number(s, JSOrderedHashTable_capacityIndex); }
static inline bool isDeleted(VM *vm, JSValue key) { return key == JSValue_fromCell(VM_orderedHashTableDeletedValue(vm)); }
static inline Storage *nextTable(const Storage *s)
{
    JSValue v = at(s, JSOrderedHashTable_nextTableIndex);
    return JSValue_isInt32(v) ? NULL : (Storage *)(void *)JSValue_asCell(v);
}
static inline uint32_t bucketFor(uint32_t capacity, uint32_t hash) { return JSOrderedHashTable_hashTableStartIndex + (hash & (capacity - 1)); }

JSValue normalizeMapKey(JSGlobalObject *ctx, JSValue key)
{
    (void)ctx;
    if (!JSValue_isDouble(key))
        return key;
    double d = JSValue_asDouble(key);
    if (isnan(d))
        return JSValue_fromDouble(NAN);
    if (d >= INT32_MIN && d <= INT32_MAX && d == (int32_t)d)
        return JSValue_fromInt32((int32_t)d);
    return key;
}

static uint32_t hashOfBigInt(JSBigInt *x)
{
    uint32_t cached = __atomic_load_n(&x->hash, __ATOMIC_RELAXED);
    if (cached)
        return cached;
    uint32_t hash = rapidHashMix64(JSBigInt_sign(x));
    for (uint32_t i = 0; i < x->length; i++)
        hash = rapidHashMix64(((uint64_t)hash << 32 | hash) ^ x->data[i]);
    __atomic_store_n(&x->hash, hash, __ATOMIC_RELAXED);
    return hash;
}
/// False: no memory to make a rope plain.
static inline bool hashOf(JSGlobalObject *ctx, JSValue key, uint32_t *hash)
{
    if (JSValue_isCell(key)) {
        JSCell *cell = JSValue_asCell(key);
        if (cell->type == StringType) {
            StringImpl *letters = JSString_value(ctx, (JSString *)(void *)cell);
            if (!letters)
                return false;
            *hash = StringImpl_hash(letters);
            return true;
        }
        if (cell->type == HeapBigIntType) {
            *hash = hashOfBigInt((JSBigInt *)(void *)cell);
            return true;
        }
    }
    *hash = rapidHashMix64(key);
    return true;
}
uint32_t jsMapHash(JSGlobalObject *ctx, JSValue normalizedKey)
{
    uint32_t hash;
    return hashOf(ctx, normalizedKey, &hash) ? hash : UINT32_MAX;
}
/// Numbers have one form each, so only texts and big numbers of the same type are read.
static inline bool areKeysEqual(JSValue a, JSValue b)
{
    if (a == b)
        return true;
    if (!JSValue_isCell(a) || !JSValue_isCell(b))
        return false;
    const JSCell *x = JSValue_asCell(a), *y = JSValue_asCell(b);
    if (x->type != y->type)
        return false;
    if (x->type == StringType)
        return JSCell_sameText(x, y);
    return x->type == HeapBigIntType && JSBigInt_equals((const JSBigInt *)(const void *)x, (const JSBigInt *)(const void *)y);
}

static Storage *tryCreateWithLength(VM *vm, uint32_t length)
{
    Storage *s = Heap_allocate(vm, sizeof *s + length * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCellWithIndexingHeader }, AllocationFailureMode_ReturnNull);
    if (!s)
        return NULL;
    s->header.publicLength = s->header.vectorLength = length;
    memset(s->values, 0, length * sizeof(JSValue));
    JSCell_initialize(&s->cell, VM_arrays(vm)->cellButterflyStructures[(ContiguousShape - Int32Shape) / 2]);
    return JSCell_finishCreation(vm, s);
}
static Storage *tryCreate(JSGlobalObject *ctx, uint32_t alive, uint32_t capacity, bool isMap)
{
    ASSERT(capacity && !(capacity & (capacity - 1)));
    uint64_t length = 5 + (uint64_t)capacity + (uint64_t)JSOrderedHashTable_dataCapacity(capacity) * entrySizeOf(isMap);
    Storage *s = length <= maximumLength ? tryCreateWithLength(JS_GetRuntime(ctx), (uint32_t)length) : NULL;
    if (!s) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    setNumber(s, JSOrderedHashTable_aliveEntryCountIndex, alive);
    setNumber(s, JSOrderedHashTable_deletedEntryCountIndex, 0);
    setNumber(s, JSOrderedHashTable_capacityIndex, capacity);
    return s;
}
JSCell *JSOrderedHashTable_createSentinel(VM *vm)
{
    Storage *s = tryCreateWithLength(vm, 0);
    if (!s)
        crashBecauseMemoryIsExhausted("the sentinel of maps");
    return &s->cell;
}
JSCell *JSOrderedHashTable_createDeletedValue(JSGlobalObject *ctx) { return (JSCell *)(void *)Symbol_create(ctx, NULL); }

static inline void addToChain(Storage *s, uint32_t bucket, uint32_t keyIndex, uint32_t entrySize)
{
    setPlain(s, keyIndex + entrySize - 1, at(s, bucket));
    setNumber(s, bucket, keyIndex);
}

/// `isRehash`: the numbers of the deleted entries go into the old storage, over its buckets and its capacity; from then on it has to be made obsolete.
static Storage *copyInto(JSGlobalObject *ctx, Storage *base, uint32_t capacity, bool isMap, bool isRehash)
{
    VM *vm = JS_GetRuntime(ctx);
    uint32_t entrySize = entrySizeOf(isMap), from = JSOrderedHashTable_dataTableStartIndex(capacityOf(base)), deletedEntries = JSOrderedHashTable_deletedEntriesStartIndex;
    ASSERT(!nextTable(base) && aliveCount(base) <= JSOrderedHashTable_dataCapacity(capacity));
    Storage *copy = tryCreate(ctx, aliveCount(base), capacity, isMap);
    if (!copy)
        return NULL;
    uint32_t to = JSOrderedHashTable_dataTableStartIndex(capacity);
    for (uint32_t entry = 0;; entry++, from += entrySize) {
        JSValue key = at(base, from);
        if (key == ValueEmpty)
            break;
        if (isDeleted(vm, key)) {
            if (isRehash)
                setNumber(base, deletedEntries++, entry);
            continue;
        }
        uint32_t hash;
        if (!hashOf(ctx, key, &hash))
            return NULL;
        WriteBarrier_setSlot(vm, &at(copy, to), &copy->cell, key);
        if (isMap)
            WriteBarrier_setSlot(vm, &at(copy, to + 1), &copy->cell, at(base, from + 1));
        addToChain(copy, bucketFor(capacity, hash), to, entrySize);
        to += entrySize;
    }
    return copy;
}
static void commit(VM *vm, JSOrderedHashTable *t, Storage *old, Storage *next)
{
    WriteBarrier_setSlot(vm, &at(old, JSOrderedHashTable_nextTableIndex), &old->cell, JSValue_fromCell(&next->cell));
    __atomic_store_n(&t->storage, next, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &t->object.cell);
}

JSOrderedHashTable *JSOrderedHashTable_create(VM *vm, Structure *structure)
{
    JSOrderedHashTable *t = Heap_allocate(vm, sizeof *t, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    t->object.butterfly = NULL;
    t->storage = NULL;
    JSCell_initialize(&t->object.cell, structure);
    return JSCell_finishCreation(vm, t);
}
JSOrderedHashTable *JSOrderedHashTable_clone(JSGlobalObject *ctx, JSOrderedHashTable *from, Structure *structure)
{
    VM *vm = JS_GetRuntime(ctx);
    JSOrderedHashTable *t = JSOrderedHashTable_create(vm, structure);
    Storage *base = from->storage, *copy;
    if (!base)
        return t;
    bool isMap = isMapTable(from);
    uint32_t capacity = capacityOf(base);
    if (!deletedCount(base) && capacity >= MemcpyCopyMinimumCapacity) {
        copy = tryCreate(ctx, 0, capacity, isMap);
        if (copy) {
            memcpy(copy->values, base->values, (JSOrderedHashTable_dataTableStartIndex(capacity) + (size_t)aliveCount(base) * entrySizeOf(isMap)) * sizeof(JSValue));
            Heap_writeBarrierOwner(vm, &copy->cell);
        }
    } else
        copy = copyInto(ctx, base, capacity, isMap, false);
    if (!copy)
        return NULL;
    t->storage = copy;
    Heap_writeBarrierOwner(vm, &t->object.cell);
    return t;
}
JSCellButterfly *JSOrderedHashTable_materialize(JSGlobalObject *ctx, JSOrderedHashTable *t)
{
    if (t->storage)
        return t->storage;
    Storage *s = tryCreate(ctx, 0, JSOrderedHashTable_InitialCapacity, isMapTable(t));
    if (!s)
        return NULL;
    __atomic_store_n(&t->storage, s, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(JS_GetRuntime(ctx), &t->object.cell);
    return s;
}
uint32_t JSOrderedHashTable_size(const JSOrderedHashTable *t) { return t->storage ? aliveCount(t->storage) : 0; }

static inline uint32_t find(VM *vm, const Storage *s, uint32_t entrySize, JSValue key, uint32_t hash)
{
    ASSERT(!nextTable(s));
    JSValue index = at(s, bucketFor(capacityOf(s), hash));
    while (index != ValueEmpty) {
        uint32_t keyIndex = (uint32_t)JSValue_asInt32(index);
        JSValue there = at(s, keyIndex);
        if (!isDeleted(vm, there) && areKeysEqual(key, there))
            return keyIndex;
        index = at(s, keyIndex + entrySize - 1);
    }
    return (uint32_t)InvalidIndex;
}
uint32_t JSOrderedHashTable_findNormalized(VM *vm, JSCellButterfly *storage, bool isMap, JSValue normalizedKey, uint32_t hash) { return find(vm, storage, entrySizeOf(isMap), normalizedKey, hash); }

/// An empty table asks for no hash. False after an exception.
static inline bool findKey(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, uint32_t *index)
{
    uint32_t hash;
    *index = (uint32_t)InvalidIndex;
    if (!t->storage || !aliveCount(t->storage))
        return true;
    key = normalizeMapKey(ctx, key);
    if (!hashOf(ctx, key, &hash))
        return false;
    *index = find(JS_GetRuntime(ctx), t->storage, entrySizeOf(isMapTable(t)), key, hash);
    return true;
}
bool JSOrderedHashTable_has(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, bool *has)
{
    uint32_t index;
    bool ok = findKey(ctx, t, key, &index);
    *has = ok && index != (uint32_t)InvalidIndex;
    return ok;
}
JSValue JSMap_get(JSGlobalObject *ctx, JSMap *map, JSValue key)
{
    uint32_t index;
    ASSERT(isMapTable(map));
    if (!findKey(ctx, map, key, &index))
        return ValueEmpty;
    return index == (uint32_t)InvalidIndex ? ValueUndefined : at(map->storage, index + 1);
}

/// `*next` stays NULL if there is room.
static bool expandIfNeeded(JSGlobalObject *ctx, Storage *base, bool isMap, Storage **next)
{
    uint32_t capacity = capacityOf(base), room = JSOrderedHashTable_dataCapacity(capacity), deleted = deletedCount(base);
    *next = NULL;
    if (aliveCount(base) + deleted < room)
        return true;
    uint64_t wanted = (uint64_t)capacity * (capacity < JSOrderedHashTable_LargeCapacity ? 4 : 2);
    if (deleted >= room / 2)
        wanted = capacity;
    if (wanted > maximumLength) {
        JS_ThrowOutOfMemory(ctx);
        return false;
    }
    return *next = copyInto(ctx, base, (uint32_t)wanted, isMap, true);
}
bool JSOrderedHashTable_addNormalized(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, JSValue value, uint32_t hash)
{
    VM *vm = JS_GetRuntime(ctx);
    bool isMap = isMapTable(t);
    uint32_t entrySize = entrySizeOf(isMap);
    Storage *base = JSOrderedHashTable_materialize(ctx, t), *next;
    if (!base)
        return false;
    uint32_t index = find(vm, base, entrySize, key, hash);
    if (index != (uint32_t)InvalidIndex) {
        if (isMap)
            WriteBarrier_setSlot(vm, &at(base, index + 1), &base->cell, value);
        return true;
    }
    if (!expandIfNeeded(ctx, base, isMap, &next))
        return false;
    Storage *s = next ? next : base;
    uint32_t capacity = capacityOf(s), alive = aliveCount(s), keyIndex = JSOrderedHashTable_dataTableStartIndex(capacity) + (alive + deletedCount(s)) * entrySize;
    setNumber(s, JSOrderedHashTable_aliveEntryCountIndex, alive + 1);
    addToChain(s, bucketFor(capacity, hash), keyIndex, entrySize);
    WriteBarrier_setSlot(vm, &at(s, keyIndex), &s->cell, key);
    if (isMap)
        WriteBarrier_setSlot(vm, &at(s, keyIndex + 1), &s->cell, value);
    if (next)
        commit(vm, t, base, next);
    return true;
}
bool JSOrderedHashTable_add(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, JSValue value)
{
    uint32_t hash;
    key = normalizeMapKey(ctx, key);
    return hashOf(ctx, key, &hash) && JSOrderedHashTable_addNormalized(ctx, t, key, value, hash);
}

static bool removeAt(JSGlobalObject *ctx, JSOrderedHashTable *t, uint32_t index)
{
    VM *vm = JS_GetRuntime(ctx);
    Storage *s = t->storage, *next;
    bool isMap = isMapTable(t);
    JSValue deleted = JSValue_fromCell(VM_orderedHashTableDeletedValue(vm));
    uint32_t alive = aliveCount(s) - 1, capacity = capacityOf(s);
    setPlain(s, index, deleted);
    if (isMap)
        setPlain(s, index + 1, deleted);
    setNumber(s, JSOrderedHashTable_deletedEntryCountIndex, deletedCount(s) + 1);
    setNumber(s, JSOrderedHashTable_aliveEntryCountIndex, alive);
    if (alive >= capacity >> 3 || capacity == JSOrderedHashTable_InitialCapacity)
        return true;
    next = copyInto(ctx, s, capacity / 2, isMap, true);
    if (!next)
        return false;
    commit(vm, t, s, next);
    return true;
}
bool JSOrderedHashTable_removeNormalized(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, uint32_t hash, bool *removed)
{
    uint32_t index = t->storage ? find(JS_GetRuntime(ctx), t->storage, entrySizeOf(isMapTable(t)), key, hash) : (uint32_t)InvalidIndex;
    *removed = index != (uint32_t)InvalidIndex;
    return !*removed || removeAt(ctx, t, index);
}
bool JSOrderedHashTable_remove(JSGlobalObject *ctx, JSOrderedHashTable *t, JSValue key, bool *removed)
{
    uint32_t index;
    bool ok = findKey(ctx, t, key, &index);
    *removed = ok && index != (uint32_t)InvalidIndex;
    return *removed ? removeAt(ctx, t, index) : ok;
}
bool JSOrderedHashTable_clear(JSGlobalObject *ctx, JSOrderedHashTable *t)
{
    Storage *base = t->storage, *next;
    if (!base)
        return true;
    next = tryCreate(ctx, 0, JSOrderedHashTable_InitialCapacity, isMapTable(t));
    if (!next)
        return false;
    setNumber(base, JSOrderedHashTable_deletedEntryCountIndex, (uint32_t)JSOrderedHashTable_ClearedTableSentinel);
    commit(JS_GetRuntime(ctx), t, base, next);
    return true;
}

OrderedHashTableStep JSOrderedHashTable_transitAndNext(VM *vm, JSCellButterfly *s, bool isMap, uint32_t entry)
{
    uint32_t entrySize = entrySizeOf(isMap);
    for (Storage *next; (next = nextTable(s)); s = next) {
        uint32_t deleted = deletedCount(s), before = entry;
        if (!entry)
            continue;
        if (deleted == (uint32_t)JSOrderedHashTable_ClearedTableSentinel) {
            entry = 0;
            continue;
        }
        for (uint32_t i = 0; i < deleted && number(s, JSOrderedHashTable_deletedEntriesStartIndex + i) < before; i++)
            entry--;
    }
    ASSERT(entry <= JSOrderedHashTable_dataCapacity(capacityOf(s)));
    for (uint32_t index = JSOrderedHashTable_dataTableStartIndex(capacityOf(s)) + entry * entrySize;; entry++, index += entrySize) {
        JSValue key = at(s, index);
        if (key == ValueEmpty)
            return (OrderedHashTableStep){ 0 };
        if (!isDeleted(vm, key))
            return (OrderedHashTableStep){ s, entry, key, isMap ? at(s, index + 1) : key };
    }
}
JSCell *JSOrderedHashTable_nextAndUpdateIterationEntry(VM *vm, JSCellButterfly *storage, bool isMap, uint32_t entry)
{
    OrderedHashTableStep step = JSOrderedHashTable_transitAndNext(vm, storage, isMap, entry);
    if (!step.storage)
        return VM_orderedHashTableSentinel(vm);
    setNumber(step.storage, JSOrderedHashTable_iterationEntryIndex, step.entry);
    return &step.storage->cell;
}
static uint32_t iterationKeyIndex(const Storage *s, bool isMap) { return JSOrderedHashTable_dataTableStartIndex(capacityOf(s)) + number(s, JSOrderedHashTable_iterationEntryIndex) * entrySizeOf(isMap); }
JSValue JSOrderedHashTable_iterationEntryKey(JSCellButterfly *storage, bool isMap) { return at(storage, iterationKeyIndex(storage, isMap)); }
JSValue JSMap_iterationEntryValue(JSCellButterfly *storage) { return at(storage, iterationKeyIndex(storage, true) + 1); }

_Static_assert((int)JSMapIterator_Entry == (int)JSSetIterator_Entry && (int)JSMapIterator_IteratedObject == (int)JSSetIterator_IteratedObject && (int)JSMapIterator_Storage == (int)JSSetIterator_Storage, "both iterators have the same fields");
void JSMapIterator_close(VM *vm, JSObject *iterator)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)(void *)iterator;
    WriteBarrier_setSlot(vm, &o->internalFields[JSMapIterator_Storage], &iterator->cell, JSValue_fromCell(VM_orderedHashTableSentinel(vm)));
}
bool JSMapIterator_nextKeyValue(VM *vm, JSObject *iterator, JSValue *key, JSValue *value)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)(void *)iterator;
    JSValue storage = o->internalFields[JSMapIterator_Storage];
    if (storage == JSValue_fromCell(VM_orderedHashTableSentinel(vm)))
        return false;
    if (storage == ValueEmpty) {
        const JSOrderedHashTable *t = (const JSOrderedHashTable *)(const void *)JSValue_asCell(o->internalFields[JSMapIterator_IteratedObject]);
        if (!t->storage) {
            JSMapIterator_close(vm, iterator);
            return false;
        }
        storage = JSValue_fromCell(&t->storage->cell);
    }
    OrderedHashTableStep step = JSOrderedHashTable_transitAndNext(vm, (Storage *)(void *)JSValue_asCell(storage), iterator->cell.type == JSMapIteratorType, (uint32_t)JSValue_asInt32(o->internalFields[JSMapIterator_Entry]));
    if (!step.storage) {
        JSMapIterator_close(vm, iterator);
        return false;
    }
    o->internalFields[JSMapIterator_Entry] = JSValue_fromInt32((int32_t)step.entry + 1);
    if (JSValue_fromCell(&step.storage->cell) != o->internalFields[JSMapIterator_Storage])
        WriteBarrier_setSlot(vm, &o->internalFields[JSMapIterator_Storage], &iterator->cell, JSValue_fromCell(&step.storage->cell));
    *key = step.key;
    *value = step.value;
    return true;
}

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
/// The storage is a cell of its own and marks what lies in it; an old one that an iterator still has leads to the newer ones.
void JSOrderedHashTable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSObject_visitChildren(cell, v);
    JSCellButterfly *storage = __atomic_load_n(&((JSOrderedHashTable *)(void *)cell)->storage, __ATOMIC_ACQUIRE);
    if (storage)
        SlotVisitor_appendCell(v, storage);
}
/// For compiler threads (ValuesForCode.c).
uint32_t JSMap_hashOfBits(JSValue key) { return rapidHashMix64(key); }
