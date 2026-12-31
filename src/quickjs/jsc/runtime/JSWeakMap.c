/// WeakMapImpl, the table behind WeakMap and WeakSet. After runtime/WeakMapImpl.h, WeakMapImplInlines.h, WeakMapImpl.cpp and HashMapHelper.h (BSD, two clauses). A place has one word, the key, or
/// two with the value.
#include "WeakClasses.h"

_Static_assert(offsetof(JSWeakMap, buffer) == offsetof(WeakMapImpl, buffer) && offsetof(JSWeakSet, deleteCount) == offsetof(WeakMapImpl, deleteCount), "both begin as WeakMapImpl");
const uint64_t emptyWeakMapBuffer[2] = { 0, 0 };

static bool isWeakMap(const WeakMapImpl *m) { return m->object.cell.type == JSWeakMapType; }
static uint32_t wordsPerBucket(const WeakMapImpl *m) { return isWeakMap(m) ? 2 : 1; }
static JSValue *inlineBuffer(WeakMapImpl *m) { return (JSValue *)(void *)((char *)m + offsetof(JSWeakMap, inlineStorage)); }
_Static_assert(offsetof(JSWeakMap, inlineStorage) == offsetof(JSWeakSet, inlineStorage), "the first places of both lie at the same offset");
static bool hasOutOfLineBuffer(WeakMapImpl *m) { return m->buffer != emptyWeakMapBuffer && m->buffer != inlineBuffer(m); }
static bool isUsed(JSValue key) { return key && key != WeakMapBucket_deletedKey; }

uint32_t jsWeakMapHash(const JSCell *key)
{
    uint64_t bits = JSValue_fromCell(key);
    unsigned __int128 product = (unsigned __int128)(bits ^ UINT64_C(0x2d358dccaa6c78a5)) * (bits ^ UINT64_C(0x8bb84b93962eacc9));
    return (uint32_t)((uint64_t)product ^ (uint64_t)(product >> 64));
}

static bool shouldShrink(uint32_t capacity, uint32_t keyCount) { return 8 * (uint64_t)keyCount <= capacity && capacity > WeakMapImpl_initialCapacity; }
static bool shouldRehash(uint32_t capacity, uint32_t keyCount, uint32_t deleteCount) { return 2 * ((uint64_t)keyCount + deleteCount) >= capacity; }
static uint32_t nextCapacity(uint32_t capacity, uint32_t keyCount)
{
    if (shouldShrink(capacity, keyCount))
        return capacity / 2;
    if (3 * (uint64_t)keyCount <= capacity && capacity > 64)
        return capacity;
    if (capacity > UINT32_MAX / 2)
        crashBecauseMemoryIsExhausted("a WeakMap");
    return capacity * 2;
}

static void makeAndSetNewBuffer(VM *vm, WeakMapImpl *m, uint32_t capacity)
{
    size_t bytes = (size_t)capacity * wordsPerBucket(m) * sizeof(JSValue);
    if (capacity == WeakMapImpl_initialCapacity) {
        ASSERT(m->buffer != inlineBuffer(m));
        m->buffer = memset(inlineBuffer(m), 0, bytes);
    } else {
        void *buffer = calloc(1, bytes);
        if (!buffer)
            crashBecauseMemoryIsExhausted("a WeakMap");
        Heap_didAllocate(vm, bytes);
        m->buffer = buffer;
    }
    m->capacity = capacity;
}

/// At the end of a collection too: so nothing of the heap is allocated.
static void rehash(VM *vm, WeakMapImpl *m, bool isBatch)
{
    uint32_t words = wordsPerBucket(m), oldCapacity = m->capacity, capacity = nextCapacity(oldCapacity, m->keyCount);
    while (isBatch && shouldShrink(capacity, m->keyCount))
        capacity = nextCapacity(capacity, m->keyCount);
    JSValue *old = m->buffer;
    ASSERT(old != (const void *)emptyWeakMapBuffer);
    makeAndSetNewBuffer(vm, m, capacity);
    JSValue *buffer = m->buffer;
    uint32_t mask = capacity - 1;
    for (uint32_t i = 0; i < oldCapacity; i++) {
        JSValue key = old[i * words];
        if (!isUsed(key))
            continue;
        uint32_t index = jsWeakMapHash(JSValue_asCell(key)) & mask;
        while (buffer[index * words])
            index = (index + 1) & mask;
        memcpy(&buffer[index * words], &old[i * words], words * sizeof *old);
    }
    m->deleteCount = 0;
    if (old != inlineBuffer(m))
        free(old);
}

static JSValue *findBucket(WeakMapImpl *m, const JSCell *key, uint32_t hash)
{
    uint32_t words = wordsPerBucket(m), mask = m->capacity - 1;
    JSValue *buffer = m->buffer, wanted = JSValue_fromCell(key);
    for (uint32_t index = hash & mask; buffer[index * words]; index = (index + 1) & mask)
        if (buffer[index * words] == wanted)
            return &buffer[index * words];
    return NULL;
}
static void makeDeleted(WeakMapImpl *m, JSValue *bucket)
{
    bucket[0] = WeakMapBucket_deletedKey;
    if (isWeakMap(m))
        bucket[1] = ValueEmpty;
    m->deleteCount++;
    RELEASE_ASSERT(m->keyCount);
    m->keyCount--;
}

static WeakMapImpl *create(VM *vm, IsoSubspace *space, size_t size, Structure *s)
{
    WeakMapImpl *m = LocalAllocator_allocate(vm, &space->localAllocator, space->localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    ASSERT(space->localAllocator.freeList.cellSize >= size), (void)size;
    m->object.butterfly = NULL;
    m->buffer = (void *)(uintptr_t)emptyWeakMapBuffer;
    m->capacity = WeakMapImpl_emptyCapacity;
    m->keyCount = m->deleteCount = 0;
    JSCell_initialize(&m->object.cell, s);
    return JSCell_finishCreation(vm, m);
}
JSWeakMap *JSWeakMap_create(VM *vm, Structure *s) { return (JSWeakMap *)create(vm, &VM_weakClasses(vm)->weakMapSpace, sizeof(JSWeakMap), s); }
JSWeakSet *JSWeakSet_create(VM *vm, Structure *s) { return (JSWeakSet *)create(vm, &VM_weakClasses(vm)->weakSetSpace, sizeof(JSWeakSet), s); }

JSValue JSWeakMap_get(JSWeakMap *map, const JSCell *key)
{
    JSValue *bucket = findBucket((WeakMapImpl *)map, key, jsWeakMapHash(key));
    return bucket ? bucket[1] : ValueUndefined;
}
bool WeakMapImpl_has(WeakMapImpl *m, const JSCell *key) { return findBucket(m, key, jsWeakMapHash(key)); }

void WeakMapImpl_add(VM *vm, WeakMapImpl *m, JSCell *key, JSValue value, uint32_t hash)
{
    ASSERT(hash == jsWeakMapHash(key));
    if (m->buffer == emptyWeakMapBuffer)
        makeAndSetNewBuffer(vm, m, WeakMapImpl_initialCapacity);
    uint32_t words = wordsPerBucket(m), mask = m->capacity - 1, index = hash & mask;
    JSValue *buffer = m->buffer, wanted = JSValue_fromCell(key);
    while (buffer[index * words] && buffer[index * words] != wanted)
        index = (index + 1) & mask;
    JSValue *bucket = &buffer[index * words];
    bool isNew = !bucket[0];
    if (isNew) {
        WriteBarrier_setSlot(vm, bucket, &m->object.cell, wanted);
        m->keyCount++;
    }
    if (words == 2)
        WriteBarrier_setSlot(vm, bucket + 1, &m->object.cell, value);
    if (isNew && shouldRehash(m->capacity, m->keyCount, m->deleteCount))
        rehash(vm, m, false);
}

bool WeakMapImpl_remove(VM *vm, WeakMapImpl *m, const JSCell *key)
{
    JSValue *bucket = findBucket(m, key, jsWeakMapHash(key));
    if (!bucket)
        return false;
    makeDeleted(m, bucket);
    if (shouldShrink(m->capacity, m->keyCount))
        rehash(vm, m, false);
    return true;
}

void WeakMapImpl_takeSnapshot(VM *vm, WeakMapImpl *m, MarkedVector *to, uint32_t limit)
{
    uint32_t words = wordsPerBucket(m), taken = 0;
    const JSValue *buffer = m->buffer;
    for (uint32_t i = 0; i < m->capacity && (!limit || taken < limit); i++) {
        if (!isUsed(buffer[i * words]))
            continue;
        for (uint32_t k = 0; k < words; k++)
            MarkedVector_append(vm, to, buffer[i * words + k]);
        taken++;
    }
}

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void WeakMapImpl_visitChildren(JSCell *cell, SlotVisitor *v)
{
    WeakMapImpl *m = (WeakMapImpl *)(void *)cell;
    JSObject_visitChildren(cell, v);
    if (hasOutOfLineBuffer(m))
        SlotVisitor_reportExtraMemoryVisited(v, (size_t)m->capacity * wordsPerBucket(m) * sizeof(JSValue));
}
/// Of each map that is marked: the values whose key is marked too. So a map that nobody has keeps nothing, however long its keys live.
void WeakMapImpl_visitOutputConstraints(JSCell *cell, SlotVisitor *v)
{
    WeakMapImpl *m = (WeakMapImpl *)(void *)cell;
    if (!isWeakMap(m))
        return;
    const JSValue *buffer = m->buffer;
    for (uint32_t i = 0; i < m->capacity; i++)
        if (isUsed(buffer[2 * i]) && SlotVisitor_isMarked(v, JSValue_asCell(buffer[2 * i])))
            SlotVisitor_append(v, buffer[2 * i + 1]);
}
void WeakMapImpl_destroy(VM *vm, JSCell *cell)
{
    WeakMapImpl *m = (WeakMapImpl *)(void *)cell;
    (void)vm;
    if (hasOutOfLineBuffer(m))
        free(m->buffer);
}

static bool reconcile(void *vm, void *cell, uint8_t kind)
{
    WeakMapImpl *m = cell;
    uint32_t words = wordsPerBucket(m);
    JSValue *buffer = m->buffer;
    (void)kind;
    for (uint32_t i = 0; i < m->capacity; i++)
        if (isUsed(buffer[i * words]) && !Heap_isMarked(JSValue_asCell(buffer[i * words])))
            makeDeleted(m, &buffer[i * words]);
    if (shouldShrink(m->capacity, m->keyCount))
        rehash(vm, m, true);
    return false;
}
void JSWeakSet_reconcileAll(VM *vm, CollectionScope scope) { (void)scope, Subspace_forEachMarkedCell(&VM_weakClasses(vm)->weakSetSpace.base, reconcile, vm); }
void JSWeakMap_reconcileAll(VM *vm, CollectionScope scope) { (void)scope, Subspace_forEachMarkedCell(&VM_weakClasses(vm)->weakMapSpace.base, reconcile, vm); }
