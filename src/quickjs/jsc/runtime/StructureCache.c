/// StructureCache: the structures of empty objects, one for a prototype, a room, a class and a text with polymorphic prototypes. After runtime/StructureCache.cpp and PrototypeKey.h (two-clause BSD).
/// One table for the runtime, the realm is a part of the key. Its structures are weak.
#include "ScopeInternals.h"
#include "StructureCache.h"

enum { minimumStructureCacheCapacity = 64 };
typedef struct StructureCacheEntry { JSGlobalObject *realm; JSObject *prototype; const ClassInfo *classInfo; FunctionExecutable *executable; Structure *structure; uint32_t inlineCapacity; TypeInfo typeInfo; uint8_t indexingType; bool isPolyProto; } StructureCacheEntry;
struct StructureCache { WeakGCHashTable table; uint32_t size, capacity; StructureCacheEntry *entries; Lock lock; };

static uint32_t StructureCache_hashOf(const StructureCacheEntry *e)
{
    uint64_t h = ((uintptr_t)e->prototype >> 3) * UINT64_C(0x9e3779b97f4a7c15)
        ^ ((uintptr_t)e->classInfo >> 3) * UINT64_C(0xc2b2ae3d27d4eb4f)
        ^ ((uintptr_t)e->realm >> 4) * UINT64_C(0x165667b19e3779f9)
        ^ ((uintptr_t)e->executable >> 4) * UINT64_C(0x85ebca77c2b2ae63)
        ^ (((uint64_t)e->typeInfo.flags << 8 | e->typeInfo.type) * UINT64_C(0x27d4eb2f165667c5))
        ^ ((uint64_t)e->inlineCapacity * UINT64_C(0x94d049bb133111eb))
        ^ (((uint64_t)e->indexingType | ((uint64_t)e->isPolyProto << 8)) * UINT64_C(0xbf58476d1ce4e5b9));
    h ^= h >> 30;
    h *= UINT64_C(0xbf58476d1ce4e5b9);
    h ^= h >> 27;
    return (uint32_t)(h ^ (h >> 31));
}
static bool StructureCache_isSameKey(const StructureCacheEntry *a, const StructureCacheEntry *b)
{
    return a->prototype == b->prototype && a->classInfo == b->classInfo && a->realm == b->realm && a->executable == b->executable && a->inlineCapacity == b->inlineCapacity
        && a->typeInfo.type == b->typeInfo.type && a->typeInfo.flags == b->typeInfo.flags && a->indexingType == b->indexingType && a->isPolyProto == b->isPolyProto;
}
static StructureCacheEntry *StructureCache_placeFor(const StructureCache *c, const StructureCacheEntry *key)
{
    uint32_t i = StructureCache_hashOf(key) & (c->capacity - 1);
    while (c->entries[i].structure && !StructureCache_isSameKey(&c->entries[i], key))
        i = (i + 1) & (c->capacity - 1);
    return &c->entries[i];
}
static void StructureCache_rebuild(StructureCache *c, uint32_t capacity, bool (*isKept)(const StructureCacheEntry *e, const void *opaque), const void *opaque)
{
    Lock_lock(&c->lock);
    StructureCacheEntry *old = c->entries;
    uint32_t oldCapacity = c->capacity;
    c->entries = zeroedMalloc(capacity * sizeof *c->entries);
    c->capacity = capacity;
    c->size = 0;
    for (uint32_t i = 0; i < oldCapacity; i++) {
        if (old[i].structure && isKept(&old[i], opaque))
            *StructureCache_placeFor(c, &old[i]) = old[i], c->size++;
    }
    Lock_unlock(&c->lock);
    free(old);
}
static bool StructureCache_keepAll(const StructureCacheEntry *e, const void *opaque) { return (void)e, (void)opaque, true; }
static bool StructureCache_isAlive(const StructureCacheEntry *e, const void *opaque)
{
    (void)opaque;
    return Heap_isMarked(e->structure) && (!e->prototype || Heap_isMarked(e->prototype)) && (!e->executable || Heap_isMarked(e->executable)) && (!e->realm || Heap_isMarked(JSGlobalObject_cell(e->realm)));
}
static bool StructureCache_isOfAnotherRealm(const StructureCacheEntry *e, const void *realm) { return e->realm != realm; }
static void StructureCache_removeAt(StructureCache *c, uint32_t hole)
{
    uint32_t mask = c->capacity - 1;
    for (uint32_t next = (hole + 1) & mask; c->entries[next].structure; next = (next + 1) & mask) {
        uint32_t ideal = StructureCache_hashOf(&c->entries[next]) & mask;
        if (((next - ideal) & mask) >= ((next - hole) & mask)) {
            c->entries[hole] = c->entries[next];
            hole = next;
        }
    }
    c->entries[hole] = (StructureCacheEntry){ 0 };
    c->size--;
}
static void StructureCache_reconcile(VM *vm, WeakGCHashTable *table)
{
    (void)vm;
    StructureCache *c = (StructureCache *)table;
    if (!c->size && c->capacity == minimumStructureCacheCapacity)
        return;
    uint32_t live = 0, dead = 0;
    for (uint32_t i = 0; i < c->capacity; i++) {
        if (!c->entries[i].structure)
            continue;
        if (StructureCache_isAlive(&c->entries[i], NULL))
            live++;
        else
            dead++;
    }
    uint32_t newCapacity = c->capacity;
    while (newCapacity > minimumStructureCacheCapacity && 4 * (uint64_t)live < newCapacity)
        newCapacity /= 2;
    if (!dead && newCapacity == c->capacity)
        return;
    if (newCapacity != c->capacity) {
        StructureCache_rebuild(c, newCapacity, StructureCache_isAlive, NULL);
        return;
    }
    Lock_lock(&c->lock);
    for (uint32_t i = 0; i < c->capacity;) {
        if (c->entries[i].structure && !StructureCache_isAlive(&c->entries[i], NULL))
            StructureCache_removeAt(c, i);
        else
            i++;
    }
    Lock_unlock(&c->lock);
}
static StructureCache *StructureCache_cacheOf(VM *vm)
{
    StructureCache **at = VM_structureCache(vm);
    StructureCache *c = *at;
    if (!c) {
        c = zeroedMalloc(sizeof *c);
        StructureCache_rebuild(c, minimumStructureCacheCapacity, StructureCache_keepAll, NULL);
        c->table.reconcile = StructureCache_reconcile;
        Heap_registerWeakGCHashTable(vm, &c->table);
        __atomic_store_n(at, c, __ATOMIC_RELEASE);
    }
    return c;
}
void StructureCache_end(VM *vm)
{
    StructureCache **at = VM_structureCache(vm);
    StructureCache *c = *at;
    if (c) {
        free(c->entries);
        free(c);
    }
    __atomic_store_n(at, NULL, __ATOMIC_RELEASE);
}
static Structure *StructureCache_lookupOrCreate(VM *vm, JSGlobalObject *ctx, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingType, uint32_t inlineCapacity, bool makePolyProto, FunctionExecutable *executable)
{
    StructureCache *c = StructureCache_cacheOf(vm);
    StructureCacheEntry key = { .realm = ctx, .prototype = prototype, .classInfo = classInfo, .executable = executable, .inlineCapacity = inlineCapacity, .typeInfo = typeInfo, .indexingType = indexingType, .isPolyProto = makePolyProto };
    StructureCacheEntry *found = StructureCache_placeFor(c, &key);
    if (found->structure)
        return found->structure;
    key.structure = makePolyProto ? Structure_createPolyProto(vm, ctx, prototype, typeInfo, classInfo, indexingType, inlineCapacity)
        : Structure_create(vm, ctx, prototype ? JSValue_fromCell(prototype) : ValueNull, typeInfo, classInfo, indexingType, inlineCapacity);
    if (4 * (uint64_t)(c->size + 1) > 3 * (uint64_t)c->capacity)
        StructureCache_rebuild(c, 2 * c->capacity, StructureCache_keepAll, NULL);
    Lock_lock(&c->lock);
    StructureCacheEntry *slot = StructureCache_placeFor(c, &key);
    if (!slot->structure) {
        *slot = key;
        c->size++;
    }
    Structure *result = slot->structure;
    Lock_unlock(&c->lock);
    return result;
}
Structure *StructureCache_structureFor(VM *vm, JSGlobalObject *ctx, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingType, uint32_t inlineCapacity, FunctionExecutable *polyProtoExecutable)
{
    return StructureCache_lookupOrCreate(vm, ctx, prototype, typeInfo, classInfo, indexingType, inlineCapacity, polyProtoExecutable != NULL, polyProtoExecutable);
}
extern const ClassInfo JSFinalObject_info;
extern const TypeInfo JSFinalObject_typeInfo;
Structure *StructureCache_emptyObjectStructureForPrototype(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity, bool makePolyProto, FunctionExecutable *executable)
{
    return StructureCache_lookupOrCreate(HeapCell_vm(JSGlobalObject_cell(ctx)), ctx, prototype, JSFinalObject_typeInfo, &JSFinalObject_info, 0, inlineCapacity, makePolyProto, executable);
}
Structure *StructureCache_emptyObjectStructureConcurrently(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity)
{
    StructureCache *c = __atomic_load_n(VM_structureCache(HeapCell_vm(JSGlobalObject_cell(ctx))), __ATOMIC_ACQUIRE);
    if (!c)
        return NULL;
    const StructureCacheEntry key = { .realm = ctx, .prototype = prototype, .classInfo = &JSFinalObject_info, .inlineCapacity = inlineCapacity, .typeInfo = JSFinalObject_typeInfo };
    Lock_lock(&c->lock);
    Structure *found = StructureCache_placeFor(c, &key)->structure;
    Lock_unlock(&c->lock);
    return found;
}
Structure *StructureCache_emptyStructureForPrototypeFromBaseStructure(JSGlobalObject *ctx, JSObject *prototype, Structure *base, bool shouldCacheStructure)
{
    VM *vm = HeapCell_vm(base);
    uint8_t indexingMode = Structure_indexingModeIncludingHistory(base);
    if (!shouldCacheStructure)
        return Structure_create(vm, ctx, prototype ? JSValue_fromCell(prototype) : ValueNull, Structure_typeInfo(base), base->classInfo, indexingMode, base->inlineCapacity);
    return StructureCache_structureFor(vm, ctx, prototype, Structure_typeInfo(base), base->classInfo, indexingMode, base->inlineCapacity, NULL);
}
void JSGlobalObject_clearStructureCache(VM *vm, JSGlobalObject *ctx)
{
    StructureCache *c = *VM_structureCache(vm);
    if (c)
        StructureCache_rebuild(c, c->capacity, StructureCache_isOfAnotherRealm, ctx);
    WatchpointSet_fireAll(vm, &JSGlobalObject_watchpoints(ctx)->structureCacheClearedWatchpointSet, &(FireDetail){ "The structure cache was cleared", ctx, false, NULL });
}
Structure *JSGlobalObject_nextCachedStructure(JSGlobalObject *ctx, uint32_t *cursor)
{
    StructureCache *c = *VM_structureCache(HeapCell_vm(JSGlobalObject_cell(ctx)));
    if (!c)
        return NULL;
    while (*cursor < c->capacity) {
        const StructureCacheEntry *e = &c->entries[(*cursor)++];
        if (e->structure && e->realm == ctx)
            return e->structure;
    }
    return NULL;
}
