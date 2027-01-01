/// Structure: what objects of one history have in common. After runtime/Structure.cpp, Structure.h, StructureInlines.h, StructureTransitionTable.h, StructureRareData.cpp, StructureChain.cpp,
/// BrandedStructure.cpp and PropertyOffset.h (two-clause BSD).
#include "StructureInternals.h"

enum { IndexingShapeAndWritabilityMask = IndexingShapeMask | CopyOnWrite, AccessorOrCustomAccessorOrValue = Accessor | CustomAccessor | CustomValue };

static inline void Structure_setBits(Structure *s, uint32_t bits, bool value)
{
    uint32_t old = Structure_loadBitField(s);
    __atomic_store_n(&s->bitField, value ? old | bits : old & ~bits, __ATOMIC_RELAXED);
}

static inline void Structure_setBitField(Structure *s, uint32_t shift, uint32_t mask, uint32_t value)
{
    __atomic_store_n(&s->bitField, (Structure_loadBitField(s) & ~(mask << shift)) | (value & mask) << shift, __ATOMIC_RELAXED);
}

static inline void Structure_setTransitionKind(Structure *s, TransitionKind kind) { Structure_setBitField(s, Structure_transitionKindShift, Structure_transitionKindMask, kind); }
static inline void Structure_setIndexingModeIncludingHistory(Structure *s, uint8_t mode) { __atomic_store_n(&s->typeInfoBlob, (s->typeInfoBlob & ~UINT32_C(0xff)) | mode, __ATOMIC_RELAXED); }
static inline bool Structure_hasIndexedProperties(uint8_t type) { return type & IndexingShapeMask; }
static inline bool Structure_hasAnyArrayStorage(uint8_t type) { return (type & IndexingShapeMask) >= ArrayStorageShape; }
static inline bool Structure_isTypedView(uint8_t type) { return type >= FirstTypedArrayType && type <= LastTypedArrayType; }

static inline void Structure_setCell(VM *vm, void *slot, const JSCell *owner, const void *cell)
{
    __atomic_store_n((const void **)slot, cell, __ATOMIC_RELEASE);
    if (cell)
        Heap_writeBarrier(vm, owner, JSValue_fromCell(cell));
}

static inline void Structure_lockForMutation(VM *vm, Structure *s)
{
    Heap_incrementDeferralDepth(vm);
    Lock_lock(&s->lock);
}

static inline void Structure_unlockForMutation(VM *vm, Structure *s)
{
    Lock_unlock(&s->lock);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}

static inline void Structure_initializeCell(JSCell *cell, const Structure *structure)
{
    uint64_t head = StructureID_encode(structure) | (uint64_t)structure->typeInfoBlob << 32;
    memcpy(cell, &head, sizeof head);
}

const ClassInfo *JSCell_classInfo(const JSCell *cell) { return JSCell_structure(cell)->classInfo; }

static inline bool Structure_isRareData(const JSCell *cell) { return cell && cell->type != StructureType; }

StructureRareData *Structure_tryRareData(const Structure *s)
{
    JSCell *cell = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    return Structure_isRareData(cell) ? (StructureRareData *)cell : NULL;
}

Structure *Structure_previousID(const Structure *s)
{
    JSCell *cell = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    if (!Structure_isRareData(cell))
        return (Structure *)cell;
    StructureID id = __atomic_load_n(&((StructureRareData *)cell)->previousID, __ATOMIC_ACQUIRE);
    return id ? StructureID_decode(id) : NULL;
}

StructureRareData *Structure_ensureRareData(VM *vm, Structure *s)
{
    JSCell *existing = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    if (Structure_isRareData(existing))
        return (StructureRareData *)existing;
    StructureRareData *rareData = VM_allocateStructureRareData(vm);
    memset(rareData, 0, sizeof *rareData);
    Structure_initializeCell(&rareData->cell, VM_structures(vm)->structureRareDataStructure);
    rareData->maxOffset = rareData->transitionOffset = invalidOffset;
    rareData->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    JSCell_finishCreation(vm, rareData);
    for (;;) {
        if (Structure_isRareData(existing))
            return (StructureRareData *)existing;
        __atomic_store_n(&rareData->previousID, existing ? StructureID_encode((Structure *)existing) : 0, __ATOMIC_RELAXED);
        if (__atomic_compare_exchange_n(&s->previousOrRareData, &existing, &rareData->cell, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
            Heap_writeBarrier(vm, &s->cell, JSValue_fromCell(rareData));
            return rareData;
        }
    }
}

static void Structure_clearPreviousID(Structure *s)
{
    JSCell *existing = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    for (;;) {
        if (Structure_isRareData(existing)) {
            __atomic_store_n(&((StructureRareData *)existing)->previousID, 0, __ATOMIC_RELEASE);
            return;
        }
        if (!existing)
            return;
        if (__atomic_compare_exchange_n(&s->previousOrRareData, &existing, NULL, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE))
            return;
    }
}

static PropertyOffset Structure_loadOffset(const Structure *s, const uint16_t *field, size_t placeInRareData)
{
    uint16_t offset = __atomic_load_n(field, __ATOMIC_ACQUIRE);
    if (offset == shortInvalidOffset)
        return invalidOffset;
    if (offset != useRareDataFlag)
        return offset;
    return __atomic_load_n((const PropertyOffset *)(const void *)((const char *)Structure_tryRareData(s) + placeInRareData), __ATOMIC_RELAXED);
}

static void Structure_storeOffset(VM *vm, Structure *s, uint16_t *field, size_t placeInRareData, PropertyOffset offset)
{
    if (offset == invalidOffset)
        __atomic_store_n(field, (uint16_t)shortInvalidOffset, __ATOMIC_RELAXED);
    else if (offset < shortInvalidOffset)
        __atomic_store_n(field, (uint16_t)offset, __ATOMIC_RELAXED);
    else {
        RELEASE_ASSERT(offset <= maxPropertyOffset);
        __atomic_store_n((PropertyOffset *)(void *)((char *)Structure_ensureRareData(vm, s) + placeInRareData), offset, __ATOMIC_RELAXED);
        __atomic_store_n(field, (uint16_t)useRareDataFlag, __ATOMIC_RELEASE);
    }
}

PropertyOffset Structure_maxOffset(const Structure *s) { return Structure_loadOffset(s, &s->maxOffset, offsetof(StructureRareData, maxOffset)); }
PropertyOffset Structure_transitionOffset(const Structure *s) { return Structure_loadOffset(s, &s->transitionOffset, offsetof(StructureRareData, transitionOffset)); }
void Structure_setMaxOffset(VM *vm, Structure *s, PropertyOffset offset) { Structure_storeOffset(vm, s, &s->maxOffset, offsetof(StructureRareData, maxOffset), offset); }
static void Structure_setTransitionOffset(VM *vm, Structure *s, PropertyOffset offset) { Structure_storeOffset(vm, s, &s->transitionOffset, offsetof(StructureRareData, transitionOffset), offset); }

uint32_t Structure_outOfLineCapacity(PropertyOffset maxOffset)
{
    uint32_t size = numberOfOutOfLineSlotsForMaxOffset(maxOffset);
    if (!size)
        return 0;
    if (size <= initialOutOfLineCapacity)
        return initialOutOfLineCapacity;
    return UINT32_C(1) << (32 - __builtin_clz(size - 1));
}

static inline int32_t Structure_transitionCountEstimate(const Structure *s) { return (int32_t)numberOfSlotsForMaxOffset(Structure_maxOffset(s), s->inlineCapacity); }
static inline PropertyTable *Structure_propertyTableOrNull(const Structure *s) { return __atomic_load_n(&s->propertyTableUnsafe, __ATOMIC_ACQUIRE); }
static inline void Structure_setPropertyTable(VM *vm, Structure *s, PropertyTable *table) { Structure_setCell(vm, &s->propertyTableUnsafe, &s->cell, table); }

static void Structure_checkTableAgainstOffset(const Structure *s, const PropertyTable *table)
{
#if ASSERT_ENABLED
    uint32_t totalSize = PropertyTable_propertyStorageSize(table);
    PropertyOffset maxOffset = Structure_maxOffset(s);
    ASSERT(numberOfSlotsForMaxOffset(maxOffset, s->inlineCapacity) == totalSize);
    ASSERT((totalSize < s->inlineCapacity ? 0 : totalSize - s->inlineCapacity) == numberOfOutOfLineSlotsForMaxOffset(maxOffset));
#else
    (void)s, (void)table;
#endif
}

static void Structure_checkOffsetConsistencyLocked(const Structure *s)
{
#if ASSERT_ENABLED
    const PropertyTable *table = Structure_propertyTableOrNull(s);
    if (table)
        Structure_checkTableAgainstOffset(s, table);
    else
        ASSERT(!Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable));
#else
    (void)s;
#endif
}

static void Structure_checkOffsetConsistency(Structure *s)
{
#if ASSERT_ENABLED
    Lock_lock(&s->lock);
    Structure_checkOffsetConsistencyLocked(s);
    Lock_unlock(&s->lock);
#else
    (void)s;
#endif
}

/// StructureTransitionTable. A map belongs to one structure, holds its structures weakly, and hangs in the list of the heap.
typedef struct TransitionMap {
    WeakGCHashTable weak;
    uint32_t mask, size, used;
    struct TransitionMapPlace { uint64_t key; Structure *structure; } *places;
} TransitionMap;
enum { usingSingleSlotFlag = 1, deletedTransitionKey = 2 };

static inline uint64_t Structure_createKey(uint64_t pointer, uint32_t attributes, TransitionKind kind)
{
    ASSERT(!(pointer >> 48) && attributes <= UINT8_MAX && kind != Transition_Unknown);
    return pointer | (uint64_t)attributes << 48 | (uint64_t)kind << 56;
}

static uint64_t Structure_createKeyFromStructureWithKind(const Structure *s, TransitionKind kind)
{
    uint64_t pointer = kind != ChangePrototype ? __atomic_load_n(&s->transitionPropertyName, __ATOMIC_ACQUIRE) : s->prototype == ValueNull ? 0 : s->prototype;
    return Structure_createKey(pointer, s->transitionPropertyAttributes, kind);
}

static uint64_t Structure_createKeyFromStructure(const Structure *s)
{
    return Structure_createKeyFromStructureWithKind(s, Structure_transitionKind(s));
}

static inline uint32_t Structure_hashOfKey(uint64_t key)
{
    key *= UINT64_C(0x9e3779b97f4a7c15);
    return (uint32_t)(key >> 32);
}

static Structure *Structure_trySingleTransition(const Structure *s)
{
    return s->transitionTable & usingSingleSlotFlag ? (Structure *)(s->transitionTable & ~(uintptr_t)usingSingleSlotFlag) : NULL;
}

static bool Structure_isValidTransitionFrom(const Structure *parent, const Structure *child, TransitionKind *kindOut)
{
    if (!child || Structure_previousID(child) != parent)
        return false;
    TransitionKind kind = Structure_transitionKind(child);
    if (kind == Transition_Unknown)
        return false;
    if (kindOut)
        *kindOut = kind;
    return true;
}

static Structure *Structure_getTransition(const Structure *s, uint64_t pointer, uint32_t attributes, TransitionKind kind)
{
    uint64_t key = Structure_createKey(pointer, attributes, kind);
    if (s->transitionTable & usingSingleSlotFlag) {
        Structure *transition = Structure_trySingleTransition(s);
        TransitionKind childKind = Transition_Unknown;
        return Structure_isValidTransitionFrom(s, transition, &childKind) && Structure_createKeyFromStructureWithKind(transition, childKind) == key ? transition : NULL;
    }
    const TransitionMap *map = (const TransitionMap *)s->transitionTable;
    for (uint32_t i = Structure_hashOfKey(key) & map->mask;; i = (i + 1) & map->mask) {
        if (map->places[i].key == key) {
            Structure *transition = map->places[i].structure;
            return Structure_isValidTransitionFrom(s, transition, NULL) ? transition : NULL;
        }
        if (!map->places[i].key)
            return NULL;
    }
}

static void Structure_setInMap(TransitionMap *map, uint64_t key, Structure *structure)
{
    if (map->used * 2 >= map->mask + 1) {
        struct TransitionMapPlace *old = map->places;
        uint32_t oldSize = map->mask + 1, newSize = map->size * 4 >= oldSize ? oldSize * 2 : oldSize;
        map->places = fastZeroedMalloc(newSize * sizeof *map->places);
        map->mask = newSize - 1;
        map->size = map->used = 0;
        for (uint32_t i = 0; i < oldSize; i++) {
            if (old[i].structure)
                Structure_setInMap(map, old[i].key, old[i].structure);
        }
        free(old);
    }
    uint32_t i = Structure_hashOfKey(key) & map->mask;
    while (map->places[i].key && map->places[i].key != key)
        i = (i + 1) & map->mask;
    if (!map->places[i].key) {
        map->size++;
        map->used++;
    }
    map->places[i].key = key;
    map->places[i].structure = structure;
}

static void Structure_reconcileMap(VM *vm, WeakGCHashTable *table)
{
    (void)vm;
    TransitionMap *map = (TransitionMap *)table;
    for (uint32_t i = 0; i <= map->mask; i++) {
        if (map->places[i].structure && !Heap_isMarked(map->places[i].structure)) {
            map->places[i] = (struct TransitionMapPlace){ deletedTransitionKey, NULL };
            map->size--;
        }
    }
    uint32_t oldSize = map->mask + 1;
    if (oldSize > 8 && map->size * 4 < oldSize) {
        uint32_t newSize = 8;
        while (newSize < map->size * 4)
            newSize *= 2;
        if (newSize < oldSize || map->used != map->size) {
            struct TransitionMapPlace *old = map->places;
            map->places = fastZeroedMalloc(newSize * sizeof *map->places);
            map->mask = newSize - 1;
            map->size = map->used = 0;
            for (uint32_t i = 0; i < oldSize; i++) {
                if (old[i].structure)
                    Structure_setInMap(map, old[i].key, old[i].structure);
            }
            free(old);
        }
    }
}

static void Structure_clearTransitionTable(VM *vm, Structure *s)
{
    if (!(s->transitionTable & usingSingleSlotFlag)) {
        TransitionMap *map = (TransitionMap *)s->transitionTable;
        Heap_unregisterWeakGCHashTable(vm, &map->weak);
        free(map->places);
        free(map);
    }
    s->transitionTable = usingSingleSlotFlag;
}

static void Structure_addTransition(VM *vm, Structure *s, Structure *transition)
{
    if (s->transitionTable & usingSingleSlotFlag) {
        Structure *existing = Structure_trySingleTransition(s);
        TransitionKind existingKind = Transition_Unknown;
        if (!Structure_isValidTransitionFrom(s, existing, &existingKind)) {
            s->transitionTable = (uintptr_t)transition | usingSingleSlotFlag;
            Heap_writeBarrier(vm, &s->cell, JSValue_fromCell(transition));
            return;
        }
        TransitionMap *map = fastZeroedMalloc(sizeof *map);
        map->mask = 7;
        map->places = fastZeroedMalloc(8 * sizeof *map->places);
        map->weak.reconcile = Structure_reconcileMap;
        Heap_registerWeakGCHashTable(vm, &map->weak);
        Structure_setInMap(map, Structure_createKeyFromStructureWithKind(existing, existingKind), existing);
        s->transitionTable = (uintptr_t)map;
    }
    Structure_setInMap((TransitionMap *)s->transitionTable, Structure_createKeyFromStructure(transition), transition);
}

static void Structure_addTransitionLocked(VM *vm, Structure *s, Structure *transition)
{
    Structure_lockForMutation(vm, s);
    Structure_addTransition(vm, s, transition);
    Structure_unlockForMutation(vm, s);
}

static void Structure_transitionFireDetail(FireDetail *detail, const Structure *s) { *detail = (FireDetail){ "Structure transition", s, false, NULL }; }

static void Structure_fireStructureTransitionWatchpoint(VM *vm, Structure *s, DeferredWatchpointFire *deferred)
{
    if (InlineWatchpointSet_state(&s->transitionWatchpointSet) != IsWatched)
        return;
    uintptr_t data = atomic_load_explicit(&s->transitionWatchpointSet.data, memory_order_relaxed);
    if (deferred && !(data & 1)) {
        DeferredWatchpointFire_takeWatchpointsToFire(deferred, (WatchpointSet *)data);
        return;
    }
    FireDetail detail;
    Structure_transitionFireDetail(&detail, s);
    InlineWatchpointSet_fireAll(vm, &s->transitionWatchpointSet, &detail);
}

void Structure_fireDeferred(VM *vm, const Structure *s, DeferredWatchpointFire *deferred)
{
    if (WatchpointSet_state(&deferred->watchpointsToFire) != IsWatched)
        return;
    FireDetail detail;
    Structure_transitionFireDetail(&detail, s);
    DeferredWatchpointFire_fire(vm, deferred, &detail);
}

static void Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(Structure *s)
{
    uintptr_t data = atomic_load_explicit(&s->transitionWatchpointSet.data, memory_order_relaxed);
    if (!(data & 1) && ((WatchpointSet *)data)->setIsNotEmpty)
        Structure_setBits(s, Structure_transitionWatchpointIsLikelyToBeFired, true);
}

static void Structure_initializeStructure(VM *vm, Structure *s, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    bool overridesGetOwnPropertySlot = typeInfo.flags & OverridesGetOwnPropertySlot, isArrayStorage = Structure_hasAnyArrayStorage(indexingMode);
    RELEASE_ASSERT(inlineCapacity <= maxInlineCapacity);
    s->typeInfoBlob = TypeInfoBlob_make(indexingMode, typeInfo.type, (uint8_t)typeInfo.flags);
    s->outOfLineTypeFlags = (uint16_t)(typeInfo.flags >> numberOfInlineBits);
    s->inlineCapacity = (uint8_t)inlineCapacity;
    s->realm = realm;
    s->prototype = prototype;
    s->classInfo = classInfo;
    s->transitionTable = usingSingleSlotFlag;
    s->bitField = Structure_isQuickPropertyAccessAllowedForEnumeration;
    const StaticPropertyBits statics = typeInfo.flags & HasStaticPropertyTable ? Structure_staticPropertyBits(s) : (StaticPropertyBits){ 0 };
    bool nonEnumerable = statics.attributes & DontEnum, nonConfigurable = statics.attributes & DontDelete;
    Structure_setBits(s, Structure_hasAnyKindOfGetterSetterProperties, statics.attributes & AccessorOrCustomAccessorOrValue);
    Structure_setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, statics.attributesExcludingProto & (ReadOnly | AccessorOrCustomAccessorOrValue));
    Structure_setBits(s, Structure_hasSpecialProperties, statics.hasThen);
    Structure_setBits(s, Structure_hasUnderscoreProtoPropertyExcludingOriginalProto, statics.hasUnderscoreProto);
    Structure_setBits(s, Structure_hasNonEnumerableProperties, nonEnumerable || overridesGetOwnPropertySlot || isArrayStorage);
    Structure_setBits(s, Structure_hasNonConfigurableProperties, nonConfigurable || overridesGetOwnPropertySlot || isArrayStorage);
    Structure_setBits(s, Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties, nonConfigurable || (overridesGetOwnPropertySlot && typeInfo.type != ArrayType) || isArrayStorage);
    Structure_setBits(s, Structure_didPreventExtensions, typeInfo.flags & OverridesIsExtensible);
    atomic_init(&s->transitionWatchpointSet.data, IsWatched << 1 | 1);
    Structure_setTransitionOffset(vm, s, invalidOffset);
    Structure_setMaxOffset(vm, s, invalidOffset);
}

static Structure *Structure_allocateStructure(VM *vm, size_t size)
{
    Structure *s = Heap_allocateStructure(vm, size);
    memset(s, 0, size);
    Structure *structure = VM_structures(vm)->structureStructure;
    if (structure)
        Structure_initializeCell(&s->cell, structure);
    return s;
}

__attribute__((unused)) static bool Structure_isValidPrototype(JSValue prototype)
{
    return prototype == ValueNull || (JSValue_isCell(prototype) && Structure_hasAnyOfBitFieldFlags(JSCell_structure(JSValue_asCell(prototype)), Structure_mayBePrototype));
}

Structure *Structure_create(VM *vm, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    if (typeInfo.flags & HasStaticPropertyTable)
        ClassInfo_prepareStaticTables(vm, classInfo);
    if (JSValue_isCell(prototype))
        JSObject_didBecomePrototype(vm, (JSObject *)JSValue_asCell(prototype));
    ASSERT(Structure_isValidPrototype(prototype));
    Structure *s = Structure_allocateStructure(vm, sizeof *s);
    Structure_initializeStructure(vm, s, realm, prototype, typeInfo, classInfo, indexingMode, inlineCapacity);
    return JSCell_finishCreation(vm, s);
}

static void Structure_becomePolyProto(void *opaque_, VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset)
{
    (void)opaque_;
    RELEASE_ASSERT(offset == knownPolyProtoOffset && !Structure_outOfLineCapacity(newMaxOffset));
    s->prototype = ValueEmpty;
    Structure_setMaxOffset(vm, s, newMaxOffset);
}

static PropertyOffset Structure_add(VM *vm, Structure *s, JSAtom name, uint32_t attributes, bool shouldPin, StructureChangeFunc *func, void *opaque_);

Structure *Structure_createPolyProto(VM *vm, JSGlobalObject *realm, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    RELEASE_ASSERT(inlineCapacity);
    Structure *s = Structure_create(vm, realm, prototype ? JSValue_fromCell(prototype) : ValueNull, typeInfo, classInfo, indexingMode, inlineCapacity);
    Structure_add(vm, s, VM_propertyNames(vm)->polyProtoPrivateName, DontEnum, true, Structure_becomePolyProto, NULL);
    return s;
}

static Structure *Structure_createFromPrevious(VM *vm, Structure *previous, JSAtom newBrand, DeferredWatchpointFire *deferred)
{
    bool branded = newBrand || Structure_isBrandedStructure(previous);
    ASSERT(!(Structure_typeInfo(previous).flags & StructureIsImmortal));
    Structure *s = Structure_allocateStructure(vm, branded ? sizeof(BrandedStructure) : sizeof(Structure));
    s->typeInfoBlob = previous->typeInfoBlob;
    s->outOfLineTypeFlags = previous->outOfLineTypeFlags;
    s->inlineCapacity = previous->inlineCapacity;
    s->structureVariant = branded ? StructureVariant_Branded : StructureVariant_Normal;
    s->propertyHash = previous->propertyHash;
    s->seenProperties = previous->seenProperties;
    s->keyedAddsPastTransitionLimit = previous->keyedAddsPastTransitionLimit;
    s->realm = previous->realm;
    s->prototype = previous->prototype;
    s->classInfo = previous->classInfo;
    s->transitionTable = usingSingleSlotFlag;
    atomic_init(&s->transitionWatchpointSet.data, IsWatched << 1 | 1);
    Structure_setTransitionOffset(vm, s, invalidOffset);
    Structure_setMaxOffset(vm, s, invalidOffset);
    Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(previous);
    const uint32_t notTakenOver = Structure_isPinnedPropertyTable | Structure_isWatchingReplacement | UINT32_C(3) << Structure_definitelyNonThenableStateShift
        | (uint32_t)Structure_transitionKindMask << Structure_transitionKindShift | Structure_didWatchInternalProperties | Structure_protectPropertyTableWhileTransitioning;
    s->bitField = (Structure_loadBitField(previous) & ~notTakenOver) | Structure_didTransition;
    s->previousOrRareData = &previous->cell;
    if (branded) {
        BrandedStructure *b = (BrandedStructure *)s, *p = Structure_isBrandedStructure(previous) ? (BrandedStructure *)previous : NULL;
        b->brand = JS_DupAtomRT(vm, newBrand ? newBrand : p->brand);
        b->parentBrand = !newBrand ? p->parentBrand : p ? StructureID_encode(previous) : 0;
    }
    StructureRareData *previousRareData = Structure_tryRareData(previous);
    if (previousRareData && previousRareData->polyProtoWatchpoint)
        Structure_setSharedPolyProtoWatchpoint(vm, s, previousRareData->polyProtoWatchpoint);
    Structure_fireStructureTransitionWatchpoint(vm, previous, deferred);
    return JSCell_finishCreation(vm, s);
}

SharedPolyProtoWatchpoint *SharedPolyProtoWatchpoint_create(void)
{
    SharedPolyProtoWatchpoint *w = fastZeroedMalloc(sizeof *w);
    atomic_init(&w->set.data, ClearWatchpoint << 1 | 1);
    w->refCount = 1;
    return w;
}

static void Structure_destroyInlineWatchpointSet(InlineWatchpointSet *set)
{
    uintptr_t data = atomic_load_explicit(&set->data, memory_order_relaxed);
    if (!(data & 1))
        WatchpointSet_deref((WatchpointSet *)data);
}

void SharedPolyProtoWatchpoint_deref(SharedPolyProtoWatchpoint *w)
{
    if (--w->refCount)
        return;
    Structure_destroyInlineWatchpointSet(&w->set);
    free(w);
}

void Structure_setSharedPolyProtoWatchpoint(VM *vm, Structure *s, SharedPolyProtoWatchpoint *w)
{
    StructureRareData *rareData = Structure_ensureRareData(vm, s);
    w->refCount++;
    if (rareData->polyProtoWatchpoint)
        SharedPolyProtoWatchpoint_deref(rareData->polyProtoWatchpoint);
    rareData->polyProtoWatchpoint = w;
}

/// The names that were added, removed or changed since the structure that has a table, the latest first. Copied under the lock of each structure, because pin() erases them.
typedef struct TransitionSnapshot { Structure *structure; JSAtom propertyName; PropertyOffset offset; uint8_t attributes, kind; } TransitionSnapshot;
typedef struct TransitionSnapshots { TransitionSnapshot *data, inlineData[8]; uint32_t size, capacity; } TransitionSnapshots;

static void Structure_appendSnapshot(TransitionSnapshots *v, TransitionSnapshot snapshot)
{
    if (v->size == v->capacity) {
        TransitionSnapshot *grown = fastZeroedMalloc(v->capacity * 2 * sizeof *grown);
        memcpy(grown, v->data, v->size * sizeof *grown);
        if (v->data != v->inlineData)
            free(v->data);
        v->data = grown;
        v->capacity *= 2;
    }
    v->data[v->size++] = snapshot;
}

static void Structure_endSnapshots(TransitionSnapshots *v)
{
    if (v->data != v->inlineData)
        free(v->data);
}

/// Gives back the structure with the table, locked, or NULL.
static Structure *Structure_findStructuresAndMapForMaterialization(Structure *s, TransitionSnapshots *transitions, PropertyTable **table)
{
    transitions->data = transitions->inlineData;
    transitions->size = 0;
    transitions->capacity = 8;
    if (s)
        Lock_lock(&s->lock);
    while (s) {
        *table = Structure_propertyTableOrNull(s);
        if (*table)
            return s;
        if (s->transitionPropertyName)
            Structure_appendSnapshot(transitions, (TransitionSnapshot){ s, s->transitionPropertyName, Structure_transitionOffset(s), s->transitionPropertyAttributes, (uint8_t)Structure_transitionKind(s) });
        Structure *previous = Structure_previousID(s);
        if (previous)
            Lock_lock(&previous->lock);
        Lock_unlock(&s->lock);
        s = previous;
    }
    return NULL;
}

static PropertyTable *Structure_materializePropertyTable(VM *vm, Structure *s, bool setTable)
{
    ASSERT(!Structure_hasAnyOfBitFieldFlags(s, Structure_protectPropertyTableWhileTransitioning));
    Heap_incrementDeferralDepth(vm);
    TransitionSnapshots transitions;
    PropertyTable *table = NULL;
    Structure *tableStructure = Structure_findStructuresAndMapForMaterialization(s, &transitions, &table);
    PropertyOffset maxOffset = Structure_maxOffset(s);
    uint32_t capacity = numberOfSlotsForMaxOffset(maxOffset, s->inlineCapacity);
    if (tableStructure) {
        table = PropertyTable_copyWithMaxOffset(vm, table, capacity > PropertyTable_size(table) ? capacity : PropertyTable_size(table), maxOffset);
        Lock_unlock(&tableStructure->lock);
    } else
        table = PropertyTable_createWithMaxOffset(vm, capacity, maxOffset);

    Lock_lock(&s->lock);
    if (setTable)
        Structure_setPropertyTable(vm, s, table);
    for (uint32_t i = transitions.size; i--;) {
        const TransitionSnapshot *t = &transitions.data[i];
        switch ((TransitionKind)t->kind) {
        case PropertyAddition:
            ASSERT(PropertyTable_nextOffset(table, t->structure->inlineCapacity) == t->offset);
            PropertyTable_add(vm, table, (PropertyTableEntry){ t->propertyName, t->offset, t->attributes });
            break;
        case PropertyDeletion: {
            PropertyOffset offset = PropertyTable_take(vm, table, t->propertyName);
            ASSERT(offset == t->offset);
            PropertyTable_addDeletedOffset(vm, table, offset);
            break;
        }
        case PropertyAttributeChange: {
            PropertyOffset offset = PropertyTable_updateAttributeIfExists(table, t->propertyName, t->attributes);
            ASSERT(offset == t->offset);
            (void)offset;
            break;
        }
        case SetBrand:
            break;
        case Transition_Unknown: case AllocateUndecided: case AllocateInt32: case AllocateDouble: case AllocateContiguous: case AllocateArrayStorage: case AllocateSlowPutArrayStorage:
        case SwitchToSlowPutArrayStorage: case AddIndexedAccessors: case PreventExtensions: case Seal: case Freeze: case BecomePrototype: case ChangePrototype:
            RELEASE_ASSERT(!"a transition without a name");
        }
    }
    Structure_checkTableAgainstOffset(s, table);
    Lock_unlock(&s->lock);
    Structure_endSnapshots(&transitions);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return table;
}

static PropertyTable *Structure_propertyTableLocked(Structure *s)
{
    Lock_lock(&s->lock);
    PropertyTable *table = Structure_propertyTableOrNull(s);
    Lock_unlock(&s->lock);
    return table;
}

static PropertyTable *Structure_ensurePropertyTable(VM *vm, Structure *s)
{
    PropertyTable *table = Structure_propertyTableLocked(s);
    return table ? table : Structure_materializePropertyTable(vm, s, true);
}

static PropertyTable *Structure_ensurePropertyTableIfNotEmpty(VM *vm, Structure *s)
{
    PropertyTable *table = Structure_propertyTableLocked(s);
    return table || !Structure_previousID(s) ? table : Structure_materializePropertyTable(vm, s, true);
}

static PropertyTable *Structure_takePropertyTableOrCloneIfPinned(VM *vm, Structure *s, bool willAdd)
{
    PropertyOffset targetMaxOffset = Structure_maxOffset(s);
    Lock_lock(&s->lock);
    PropertyTable *table = Structure_propertyTableOrNull(s);
    bool pinned = Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable);
    if (table && !pinned)
        Structure_setPropertyTable(vm, s, NULL);
    else if (table && willAdd) {
        PropertyOffset next = PropertyTable_nextOffset(table, s->inlineCapacity);
        if (next > targetMaxOffset)
            targetMaxOffset = next;
    }
    Lock_unlock(&s->lock);
    if (!table)
        return Structure_materializePropertyTable(vm, s, false);
    if (pinned)
        return PropertyTable_copyWithMaxOffset(vm, table, PropertyTable_size(table) + (willAdd ? 1 : 0), targetMaxOffset);
    return table;
}

static PropertyTable *Structure_takePropertyTableIfUnpinned(VM *vm, Structure *s)
{
    Lock_lock(&s->lock);
    PropertyTable *table = Structure_propertyTableOrNull(s);
    bool pinned = Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable);
    if (table && !pinned)
        Structure_setPropertyTable(vm, s, NULL);
    else
        table = NULL;
    Lock_unlock(&s->lock);
    return table;
}

static PropertyTable *Structure_copyPropertyTableForPinning(VM *vm, Structure *s)
{
    PropertyTable *table = Structure_propertyTableLocked(s);
    return table ? PropertyTable_clone(vm, table) : Structure_materializePropertyTable(vm, s, false);
}

static void Structure_setTransitionPropertyName(VM *vm, Structure *s, JSAtom name)
{
    JSAtom old = s->transitionPropertyName;
    __atomic_store_n(&s->transitionPropertyName, name ? JS_DupAtomRT(vm, name) : 0, __ATOMIC_RELEASE);
    if (old)
        JS_FreeAtomRT(vm, old);
}

static void Structure_pinForCaching(VM *vm, Structure *s, PropertyTable *table)
{
    Structure_setBits(s, Structure_isPinnedPropertyTable, true);
    Structure_setPropertyTable(vm, s, table);
    Structure_setTransitionPropertyName(vm, s, 0);
}

__attribute__((weak)) void StructureRareData_clearCachedPropertyNameEnumerator(StructureRareData *rareData);
__attribute__((weak)) void StructureRareData_clearSpecialPropertyCache(StructureRareData *rareData);

static void Structure_invalidateRareDataCaches(Structure *s)
{
    StructureRareData *rareData = Structure_tryRareData(s);
    if (!rareData)
        return;
    if (StructureRareData_clearCachedPropertyNameEnumerator)
        StructureRareData_clearCachedPropertyNameEnumerator(rareData);
    else
        __atomic_store_n(&rareData->cachedPropertyNameEnumeratorAndFlag, 0, __ATOMIC_RELEASE);
    rareData->cachedPropertyNamesEpoch++;
    for (uint32_t i = 0; i < numberOfCachedPropertyNames; i++)
        __atomic_store_n(&rareData->cachedPropertyNames[i], NULL, __ATOMIC_RELEASE);
    if (StructureRareData_clearSpecialPropertyCache)
        StructureRareData_clearSpecialPropertyCache(rareData);
    else
        rareData->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
}

static void Structure_pin(VM *vm, Structure *s, PropertyTable *table)
{
    Structure_setBits(s, Structure_isPinnedPropertyTable, true);
    Structure_setPropertyTable(vm, s, table);
    Structure_clearTransitionTable(vm, s);
    Structure_setTransitionKind(s, Transition_Unknown);
    Structure_clearPreviousID(s);
    Structure_setTransitionPropertyName(vm, s, 0);
}

static void Structure_pinLocked(VM *vm, Structure *s, PropertyTable *table)
{
    Structure_lockForMutation(vm, s);
    Structure_pin(vm, s, table);
    Structure_unlockForMutation(vm, s);
}

static bool Structure_hasNoNewStaticTables(const ClassInfo *oldInfo, const ClassInfo *newInfo)
{
    for (const ClassInfo *c = newInfo; c; c = c->parentClass) {
        if (!c->staticPropHashTable)
            continue;
        bool found = false;
        for (const ClassInfo *o = oldInfo; o; o = o->parentClass) {
            if (o->staticPropHashTable == c->staticPropHashTable) {
                found = true;
                break;
            }
        }
        if (!found)
            return false;
    }
    return true;
}

Structure *Structure_withClass(VM *vm, Structure *old, TypeInfo typeInfo, const ClassInfo *classInfo, DeferredWatchpointFire *deferred)
{
    bool branded = Structure_isBrandedStructure(old), polyProto = Structure_hasPolyProto(old);
    Heap_incrementDeferralDepth(vm);
    if (typeInfo.flags & HasStaticPropertyTable)
        ClassInfo_prepareStaticTables(vm, classInfo);
    if (!polyProto && JSValue_isCell(old->prototype))
        JSObject_didBecomePrototype(vm, (JSObject *)JSValue_asCell(old->prototype));
    ASSERT(polyProto || Structure_isValidPrototype(old->prototype));
    Structure *s = Structure_allocateStructure(vm, branded ? sizeof(BrandedStructure) : sizeof(Structure));
    Structure_initializeStructure(vm, s, old->realm, old->prototype, typeInfo, classInfo, Structure_indexingModeIncludingHistory(old), old->inlineCapacity);
    s->structureVariant = branded ? StructureVariant_Branded : StructureVariant_Normal;
    if (branded) {
        BrandedStructure *b = (BrandedStructure *)s, *p = (BrandedStructure *)old;
        b->brand = JS_DupAtomRT(vm, p->brand);
        b->parentBrand = p->parentBrand;
    }
    JSCell_finishCreation(vm, s);
    StructureRareData *oldRareData = Structure_tryRareData(old);
    if (oldRareData && oldRareData->polyProtoWatchpoint)
        Structure_setSharedPolyProtoWatchpoint(vm, s, oldRareData->polyProtoWatchpoint);
    const uint32_t kept = Structure_hasAnyKindOfGetterSetterProperties | Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_hasNonEnumerableProperties | Structure_hasNonConfigurableProperties
        | Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties | Structure_didPreventExtensions | Structure_mayBePrototype | Structure_hasBeenDictionary
        | Structure_hasSpecialProperties | Structure_hasUnderscoreProtoPropertyExcludingOriginalProto;
    s->bitField |= Structure_loadBitField(old) & kept;
    if (Structure_hasAnyOfBitFieldFlags(old, Structure_staticPropertiesReified) && Structure_hasNoNewStaticTables(old->classInfo, classInfo))
        Structure_setBits(s, Structure_staticPropertiesReified, true);
    if (!Structure_hasAnyOfBitFieldFlags(old, Structure_isQuickPropertyAccessAllowedForEnumeration))
        Structure_setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    Structure_setBitField(s, 0, Structure_dictionaryKindMask, Structure_dictionaryKind(old));
    s->propertyHash = old->propertyHash;
    s->seenProperties = old->seenProperties;
    PropertyTable *table = Structure_copyPropertyTableForPinning(vm, old);
    if (table) {
        Structure_pinLocked(vm, s, table);
        Structure_setMaxOffset(vm, s, Structure_maxOffset(old));
    }
    Structure_checkOffsetConsistency(s);
    Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(old);
    Structure_fireStructureTransitionWatchpoint(vm, old, deferred);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return s;
}
const PropertyTable *Structure_propertyTableForWalk(VM *vm, Structure *s) { return Structure_maxOffset(s) == invalidOffset ? NULL : Structure_ensurePropertyTableIfNotEmpty(vm, s); }

static inline uint64_t Structure_seenPropertyMask(JSAtom name)
{
    uint32_t hash = JSAtom_hash(name);
    return UINT64_C(1) << (hash & 63) | UINT64_C(1) << (hash >> 6 & 63);
}

PropertyOffset Structure_get(VM *vm, Structure *s, JSAtom name, uint32_t *attributes)
{
    uint64_t bits = Structure_seenPropertyMask(name);
    if ((bits & s->seenProperties) != bits)
        return invalidOffset;
    PropertyTable *table = Structure_ensurePropertyTableIfNotEmpty(vm, s);
    if (!table)
        return invalidOffset;
    uint8_t found = 0;
    PropertyOffset offset = PropertyTable_get(table, name, &found);
    if (offset != invalidOffset && attributes)
        *attributes = found;
    opaque((uintptr_t)table);
    return offset;
}

PropertyOffset Structure_getConcurrently(Structure *s, JSAtom name, uint32_t *attributes)
{
    PropertyOffset result = invalidOffset;
    uint8_t found = 0;
    if (s)
        Lock_lock(&s->lock);
    while (s) {
        PropertyTable *table = Structure_propertyTableOrNull(s);
        if (table) {
            result = PropertyTable_get(table, name, &found);
            Lock_unlock(&s->lock);
            break;
        }
        if (s->transitionPropertyName == name) {
            TransitionKind kind = Structure_transitionKind(s);
            if (kind != SetBrand) {
                ASSERT(kind == PropertyAddition || kind == PropertyAttributeChange || kind == PropertyDeletion);
                if (kind != PropertyDeletion) {
                    result = Structure_transitionOffset(s);
                    found = s->transitionPropertyAttributes;
                }
                Lock_unlock(&s->lock);
                break;
            }
        }
        Structure *previous = Structure_previousID(s);
        if (previous)
            Lock_lock(&previous->lock);
        Lock_unlock(&s->lock);
        s = previous;
    }
    if (result != invalidOffset && attributes)
        *attributes = found;
    return result;
}

void Structure_forEachProperty(VM *vm, Structure *s, StructurePropertyFunctor *functor, void *opaque_)
{
    PropertyTable *table = Structure_ensurePropertyTableIfNotEmpty(vm, s);
    if (!table)
        return;
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(table, &cursor, &entry);) {
        if (!functor(opaque_, &entry))
            break;
    }
    opaque((uintptr_t)table);
}

enum { seenPropertyEmpty = 0, seenPropertyDone = 1, seenPropertyAttributeOverride = 2 };
typedef struct SeenPropertySlot { JSAtom key; uint8_t state, attributes; } SeenPropertySlot;

static SeenPropertySlot *Structure_seenPropertySlotFor(SeenPropertySlot *slots, uint32_t mask, JSAtom key)
{
    uint32_t i = JSAtom_hash(key) & mask;
    while (slots[i].state && slots[i].key != key)
        i = (i + 1) & mask;
    return &slots[i];
}

void Structure_forEachPropertyConcurrently(Structure *s, StructurePropertyFunctor *functor, void *opaque_)
{
    TransitionSnapshots transitions;
    PropertyTable *table = NULL;
    Structure *tableStructure = Structure_findStructuresAndMapForMaterialization(s, &transitions, &table);
    SeenPropertySlot inlineSeen[32];
    SeenPropertySlot *seen = NULL;
    uint32_t seenMask = 0;
    if (transitions.size) {
        uint32_t capacity = 32;
        while (capacity / 2 < transitions.size)
            capacity *= 2;
        if (capacity == 32) {
            memset(inlineSeen, 0, sizeof inlineSeen);
            seen = inlineSeen;
        } else
            seen = fastZeroedMalloc(capacity * sizeof *seen);
        seenMask = capacity - 1;
    }
    bool goesOn = true;
    for (uint32_t i = 0; i < transitions.size && goesOn; i++) {
        const TransitionSnapshot *t = &transitions.data[i];
        if (t->kind == SetBrand)
            continue;
        SeenPropertySlot *slot = Structure_seenPropertySlotFor(seen, seenMask, t->propertyName);
        if (slot->state == seenPropertyDone)
            continue;
        if (t->kind == PropertyDeletion) {
            slot->key = t->propertyName;
            slot->state = seenPropertyDone;
            continue;
        }
        if (t->kind == PropertyAttributeChange) {
            if (!slot->state) {
                slot->key = t->propertyName;
                slot->state = seenPropertyAttributeOverride;
                slot->attributes = t->attributes;
            }
            continue;
        }
        uint8_t attributes = slot->state == seenPropertyAttributeOverride ? slot->attributes : t->attributes;
        slot->key = t->propertyName;
        slot->state = seenPropertyDone;
        goesOn = functor(opaque_, &(PropertyTableEntry){ t->propertyName, t->offset, attributes });
    }
    if (tableStructure) {
        for (uint32_t i = PropertyTable_end(table); goesOn && i--;) {
            PropertyTableEntry entry = PropertyTable_entryAt(table, i);
            if (!entry.key)
                continue;
            if (seen) {
                const SeenPropertySlot *slot = Structure_seenPropertySlotFor(seen, seenMask, entry.key);
                if (slot->state == seenPropertyDone)
                    continue;
                if (slot->state == seenPropertyAttributeOverride)
                    entry.attributes = slot->attributes;
            }
            goesOn = functor(opaque_, &entry);
        }
        Lock_unlock(&tableStructure->lock);
    }
    if (seen && seen != inlineSeen)
        free(seen);
    Structure_endSnapshots(&transitions);
}

bool Structure_isSealed(VM *vm, Structure *s)
{
    if (Structure_isStructureExtensible(s))
        return false;
    PropertyTable *table = Structure_ensurePropertyTableIfNotEmpty(vm, s);
    return !table || PropertyTable_isSealed(vm, table);
}

bool Structure_isFrozen(VM *vm, Structure *s)
{
    if (Structure_isStructureExtensible(s))
        return false;
    PropertyTable *table = Structure_ensurePropertyTableIfNotEmpty(vm, s);
    return !table || PropertyTable_isFrozen(vm, table);
}

/// Structure::setHasAnyKindOfGetterSetterPropertiesWithProtoCheck. The accessor `__proto__` alone keeps the second bit off, else no store below Object.prototype were fast.
static void Structure_noteAccessor(VM *vm, Structure *s, JSAtom name, uint32_t attributes)
{
    const bool holdsAccessor = attributes & AccessorOrCustomAccessorOrValue;
    if (holdsAccessor)
        Structure_setBits(s, Structure_hasAnyKindOfGetterSetterProperties, true);
    if (holdsAccessor && name != VM_propertyNames(vm)->underscoreProto)
        Structure_setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
}
static void Structure_noteAttributes(Structure *s, uint32_t attributes)
{
    if (attributes & DontEnum) {
        Structure_setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
        Structure_setBits(s, Structure_hasNonEnumerableProperties, true);
    }
    if (attributes & ReadOnly)
        Structure_setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
    if (attributes & DontDelete) {
        Structure_setBits(s, Structure_hasNonConfigurableProperties, true);
        if (attributes & (ReadOnly | AccessorOrCustomAccessorOrValue))
            Structure_setBits(s, Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties, true);
    }
}

static void Structure_detachChildForParentMutation(VM *vm, Structure *child)
{
    PropertyTable *childTable = Structure_maxOffset(child) == invalidOffset ? NULL : Structure_ensurePropertyTable(vm, child);
    Structure_lockForMutation(vm, child);
    if (childTable) {
        Structure_setBits(child, Structure_isPinnedPropertyTable, true);
        Structure_setPropertyTable(vm, child, childTable);
    }
    Structure_setTransitionKind(child, Transition_Unknown);
    Structure_clearPreviousID(child);
    Structure_setTransitionPropertyName(vm, child, 0);
    Structure_unlockForMutation(vm, child);
}

static void Structure_detachOutgoingTransitions(VM *vm, Structure *s)
{
    if (s->transitionTable == usingSingleSlotFlag)
        return;
    Heap_incrementDeferralDepth(vm);
    if (s->transitionTable & usingSingleSlotFlag) {
        Structure *child = Structure_trySingleTransition(s);
        if (Structure_isValidTransitionFrom(s, child, NULL))
            Structure_detachChildForParentMutation(vm, child);
    } else {
        TransitionMap *map = (TransitionMap *)s->transitionTable;
        for (uint32_t i = 0; i <= map->mask; i++) {
            Structure *child = map->places[i].structure;
            if (Structure_isValidTransitionFrom(s, child, NULL))
                Structure_detachChildForParentMutation(vm, child);
        }
    }
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}

static PropertyTable *Structure_beginChange(VM *vm, Structure *s, bool shouldPin)
{
    PropertyTable *table;
    if (shouldPin) {
        table = Structure_ensurePropertyTable(vm, s);
        Structure_detachOutgoingTransitions(vm, s);
        Structure_lockForMutation(vm, s);
        Structure_pin(vm, s, table);
    } else {
        Structure_lockForMutation(vm, s);
        table = Structure_propertyTableOrNull(s);
        if (!table) {
            Structure_unlockForMutation(vm, s);
            table = Structure_ensurePropertyTable(vm, s);
            Structure_lockForMutation(vm, s);
            if (Structure_propertyTableOrNull(s) != table)
                Structure_setPropertyTable(vm, s, table);
        }
    }
    Structure_setBitField(s, Structure_definitelyNonThenableStateShift, 3, 0);
    Structure_invalidateRareDataCaches(s);
    Structure_checkOffsetConsistencyLocked(s);
    return table;
}

static void Structure_endChange(VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset, StructureChangeFunc *func, void *opaque_)
{
    if (func)
        func(opaque_, vm, s, offset, newMaxOffset);
    else
        Structure_setMaxOffset(vm, s, newMaxOffset);
    ASSERT(Structure_maxOffset(s) == newMaxOffset);
    Structure_checkOffsetConsistencyLocked(s);
    Structure_unlockForMutation(vm, s);
}

static PropertyOffset Structure_add(VM *vm, Structure *s, JSAtom name, uint32_t attributes, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    ASSERT(Structure_get(vm, s, name, NULL) == invalidOffset);
    PropertyTable *table = Structure_beginChange(vm, s, shouldPin);
    Structure_noteAttributes(s, attributes);
    Structure_noteAccessor(vm, s, name, attributes);
    if (JSAtom_isSymbol(vm, name))
        Structure_setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    const CommonIdentifiers *names = VM_propertyNames(vm);
    if (name == names->underscoreProto)
        Structure_setBits(s, Structure_hasUnderscoreProtoPropertyExcludingOriginalProto, true);
    else if (name == names->then)
        Structure_setBits(s, Structure_hasSpecialProperties, true);
    if (name == names->toString || name == names->valueOf)
        Structure_setBits(s, Structure_didWatchInternalProperties, false);
    PropertyOffset offset = PropertyTable_nextOffset(table, s->inlineCapacity), maxOffset = Structure_maxOffset(s);
    s->propertyHash ^= JSAtom_hash(name);
    s->seenProperties |= Structure_seenPropertyMask(name);
    PropertyTable_add(vm, table, (PropertyTableEntry){ name, offset, (uint8_t)attributes });
    Structure_endChange(vm, s, offset, offset > maxOffset ? offset : maxOffset, func, opaque_);
    return offset;
}

static PropertyOffset Structure_removeProperty(VM *vm, Structure *s, JSAtom name, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    PropertyTable *table = Structure_beginChange(vm, s, shouldPin);
    PropertyOffset offset = PropertyTable_take(vm, table, name);
    if (offset == invalidOffset) {
        Structure_unlockForMutation(vm, s);
        return invalidOffset;
    }
    s->propertyHash ^= JSAtom_hash(name);
    Structure_setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    PropertyTable_addDeletedOffset(vm, table, offset);
    Structure_endChange(vm, s, offset, Structure_maxOffset(s), func, opaque_);
    return offset;
}

static PropertyOffset Structure_attributeChange(VM *vm, Structure *s, JSAtom name, uint32_t attributes, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    PropertyTable *table = Structure_beginChange(vm, s, shouldPin);
    PropertyOffset offset = PropertyTable_updateAttributeIfExists(table, name, (uint8_t)attributes);
    if (offset == invalidOffset) {
        Structure_unlockForMutation(vm, s);
        return invalidOffset;
    }
    Structure_noteAttributes(s, attributes);
    Structure_noteAccessor(vm, s, name, attributes);
    Structure_endChange(vm, s, offset, Structure_maxOffset(s), func, opaque_);
    return offset;
}

PropertyOffset Structure_addPropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_)
{
    PropertyOffset offset = Structure_add(vm, s, name, attributes, true, func, opaque_);
    Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(s);
    Structure_fireStructureTransitionWatchpoint(vm, s, NULL);
    return offset;
}

PropertyOffset Structure_removePropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, StructureChangeFunc *func, void *opaque_)
{
    ASSERT(Structure_isUncacheableDictionary(s) && Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable));
    PropertyOffset offset = Structure_removeProperty(vm, s, name, true, func, opaque_);
    if (offset != invalidOffset) {
        Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(s);
        Structure_fireStructureTransitionWatchpoint(vm, s, NULL);
    }
    return offset;
}

PropertyOffset Structure_attributeChangeWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_)
{
    PropertyOffset offset = Structure_attributeChange(vm, s, name, attributes, true, func, opaque_);
    if (offset != invalidOffset) {
        Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(s);
        Structure_fireStructureTransitionWatchpoint(vm, s, NULL);
    }
    return offset;
}

static bool Structure_transitionCountHasOverflowed(const Structure *s)
{
    int32_t count = 0;
    for (s = Structure_previousID(s); s; s = Structure_previousID(s)) {
        if (++count > maxTransitionLength)
            return true;
    }
    return false;
}

static bool Structure_shouldDoCacheableDictionaryTransitionForAdd(const Structure *s, PutContext context)
{
    int32_t count = Structure_transitionCountEstimate(s);
    bool goesOn = Structure_hasAnyOfBitFieldFlags(s, Structure_grewPastTransitionLimitThroughPutById) && s->keyedAddsPastTransitionLimit < UINT8_MAX
        && 4 * (int32_t)s->keyedAddsPastTransitionLimit < count;
    return count > (context == PutContext_PutById || goesOn ? maxTransitionLengthForNonEvalPutById : maxTransitionLength);
}

static bool Structure_shouldDoUncacheableDictionaryTransitionForRemoveAndAttributeChange(const Structure *s)
{
    return Structure_isDictionary(s) || Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary)
        || Structure_transitionCountEstimate(s) > maxTransitionLengthForRemove || Structure_transitionCountHasOverflowed(s);
}

static Structure *Structure_toDictionaryTransition(VM *vm, Structure *s, DictionaryKind kind, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isUncacheableDictionary(s));
    Heap_incrementDeferralDepth(vm);
    Structure *transition = Structure_createFromPrevious(vm, s, 0, deferred);
    Structure_pinLocked(vm, transition, Structure_copyPropertyTableForPinning(vm, s));
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    Structure_setBitField(transition, 0, Structure_dictionaryKindMask, kind);
    Structure_setBits(transition, Structure_hasBeenDictionary, true);
    storeStoreFence();
    Structure_checkOffsetConsistency(transition);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

Structure *Structure_toCacheableDictionaryTransition(VM *vm, Structure *s, DeferredWatchpointFire *deferred) { return Structure_toDictionaryTransition(vm, s, CachedDictionaryKind, deferred); }
Structure *Structure_toUncacheableDictionaryTransition(VM *vm, Structure *s, DeferredWatchpointFire *deferred) { return Structure_toDictionaryTransition(vm, s, UncachedDictionaryKind, deferred); }

static Structure *Structure_findPropertyTransition(const Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, PropertyOffset *offset)
{
    *offset = invalidOffset;
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        return NULL;
    Structure *existing = Structure_getTransition(s, name, attributes, kind);
    if (existing)
        *offset = Structure_transitionOffset(existing);
    return existing;
}

static Structure *Structure_findPropertyTransitionConcurrently(Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, PropertyOffset *offset)
{
    Lock_lock(&s->lock);
    Structure *existing = Structure_findPropertyTransition(s, name, attributes, kind, offset);
    Lock_unlock(&s->lock);
    return existing;
}

Structure *Structure_addPropertyTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset)
{
    return Structure_findPropertyTransitionConcurrently(s, name, attributes, PropertyAddition, offset);
}

Structure *Structure_removePropertyTransitionFromExistingStructureConcurrently(Structure *s, JSAtom name, PropertyOffset *offset)
{
    return Structure_findPropertyTransitionConcurrently(s, name, 0, PropertyDeletion, offset);
}

Structure *Structure_attributeChangeTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset)
{
    return Structure_findPropertyTransitionConcurrently(s, name, attributes, PropertyAttributeChange, offset);
}

static Structure *Structure_beginPropertyTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, DeferredWatchpointFire *deferred)
{
    Structure *transition = Structure_createFromPrevious(vm, s, 0, deferred);
    Structure_setCell(vm, &transition->cachedPrototypeChain, &transition->cell, __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE));
    Lock_lock(&transition->lock);
    Structure_setBits(transition, Structure_protectPropertyTableWhileTransitioning, true);
    Lock_unlock(&transition->lock);
    Structure_setIndexingModeIncludingHistory(transition, Structure_indexingModeIncludingHistory(s) & ~CopyOnWrite);
    Structure_setTransitionPropertyName(vm, transition, name);
    transition->transitionPropertyAttributes = (uint8_t)attributes;
    Structure_setTransitionKind(transition, kind);
    Structure_setPropertyTable(vm, transition, Structure_takePropertyTableOrCloneIfPinned(vm, s, kind == PropertyAddition));
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    return transition;
}

static void Structure_detachNewTransitionFromDictionary(VM *vm, Structure *transition)
{
    PropertyTable *table = (Structure_isDictionary(transition) || Structure_maxOffset(transition) != invalidOffset) ? Structure_ensurePropertyTable(vm, transition) : NULL;
    if (table) {
        Structure_pinLocked(vm, transition, table);
        return;
    }
    Structure_lockForMutation(vm, transition);
    Structure_setTransitionKind(transition, Transition_Unknown);
    Structure_clearPreviousID(transition);
    Structure_setTransitionPropertyName(vm, transition, 0);
    Structure_unlockForMutation(vm, transition);
}

static void Structure_endPropertyTransition(VM *vm, Structure *s, Structure *transition, PropertyOffset offset)
{
    Structure_setTransitionOffset(vm, transition, offset);
    storeStoreFence();
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary)) {
        Structure_detachNewTransitionFromDictionary(vm, transition);
        Structure_setBits(transition, Structure_protectPropertyTableWhileTransitioning, false);
    } else {
        Structure_setBits(transition, Structure_protectPropertyTableWhileTransitioning, false);
        Structure_addTransitionLocked(vm, s, transition);
    }
    Structure_checkOffsetConsistency(transition);
    Structure_checkOffsetConsistency(s);
}

Structure *Structure_addPropertyTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset, PutContext context, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isDictionary(s) && Structure_isObject(s));
    Structure *existing = Structure_findPropertyTransition(s, name, attributes, PropertyAddition, offset);
    if (existing)
        return existing;
    if (Structure_shouldDoCacheableDictionaryTransitionForAdd(s, context)) {
        Structure *transition = Structure_toCacheableDictionaryTransition(vm, s, deferred);
        *offset = Structure_add(vm, transition, name, attributes, false, NULL, NULL);
        return transition;
    }
    Structure *transition = Structure_beginPropertyTransition(vm, s, name, attributes, PropertyAddition, deferred);
    if (Structure_transitionCountEstimate(s) >= maxTransitionLength) {
        if (context == PutContext_PutById)
            Structure_setBits(transition, Structure_grewPastTransitionLimitThroughPutById, true);
        else if (Structure_hasAnyOfBitFieldFlags(s, Structure_grewPastTransitionLimitThroughPutById))
            transition->keyedAddsPastTransitionLimit++;
    }
    *offset = Structure_add(vm, transition, name, attributes, false, NULL, NULL);
    Structure_endPropertyTransition(vm, s, transition, *offset);
    return transition;
}

Structure *Structure_removePropertyTransition(VM *vm, Structure *s, JSAtom name, PropertyOffset *offset, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isUncacheableDictionary(s) && Structure_isObject(s));
    Structure *existing = Structure_findPropertyTransition(s, name, 0, PropertyDeletion, offset);
    if (existing)
        return existing;
    if (Structure_shouldDoUncacheableDictionaryTransitionForRemoveAndAttributeChange(s)) {
        Structure *transition = Structure_toUncacheableDictionaryTransition(vm, s, deferred);
        *offset = Structure_removeProperty(vm, transition, name, false, NULL, NULL);
        return transition;
    }
    Structure *transition = Structure_beginPropertyTransition(vm, s, name, 0, PropertyDeletion, deferred);
    *offset = Structure_removeProperty(vm, transition, name, false, NULL, NULL);
    ASSERT(*offset != invalidOffset);
    Structure_endPropertyTransition(vm, s, transition, *offset);
    return transition;
}

Structure *Structure_attributeChangeTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, DeferredWatchpointFire *deferred)
{
    if (Structure_isUncacheableDictionary(s)) {
        if (Structure_attributeChange(vm, s, name, attributes, true, NULL, NULL) != invalidOffset) {
            Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(s);
            Structure_fireStructureTransitionWatchpoint(vm, s, deferred);
        }
        return s;
    }
    PropertyOffset offset;
    Structure *existing = Structure_findPropertyTransition(s, name, attributes, PropertyAttributeChange, &offset);
    if (existing)
        return existing;
    if (Structure_shouldDoUncacheableDictionaryTransitionForRemoveAndAttributeChange(s)) {
        Structure *transition = Structure_toUncacheableDictionaryTransition(vm, s, deferred);
        Structure_attributeChange(vm, transition, name, attributes, false, NULL, NULL);
        return transition;
    }
    Structure *transition = Structure_beginPropertyTransition(vm, s, name, attributes, PropertyAttributeChange, deferred);
    offset = Structure_attributeChange(vm, transition, name, attributes, false, NULL, NULL);
    Structure_endPropertyTransition(vm, s, transition, offset);
    return transition;
}

Structure *Structure_changePrototypeTransition(VM *vm, Structure *s, JSValue prototype, DeferredWatchpointFire *deferred)
{
    ASSERT(Structure_isValidPrototype(prototype));
    bool shouldChain = !Structure_hasPolyProto(s) && Structure_type(s) != GlobalObjectType
        && !Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary) && !Structure_transitionCountHasOverflowed(s);
    if (shouldChain) {
        Structure *existing = Structure_getTransition(s, prototype == ValueNull ? 0 : prototype, 0, ChangePrototype);
        if (existing)
            return existing;
    }
    Heap_incrementDeferralDepth(vm);
    Structure *transition = Structure_createFromPrevious(vm, s, 0, deferred);
    PropertyTable *table = Structure_copyPropertyTableForPinning(vm, s);
    if (shouldChain) {
        Lock_lock(&transition->lock);
        Structure_pinForCaching(vm, transition, table);
        Lock_unlock(&transition->lock);
    } else
        Structure_pinLocked(vm, transition, table);
    WriteBarrier_setSlot(vm, &transition->prototype, &transition->cell, prototype);
    Structure_setTransitionKind(transition, ChangePrototype);
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    if (shouldChain)
        Structure_addTransitionLocked(vm, s, transition);
    storeStoreFence();
    Structure_checkOffsetConsistency(transition);
    Structure_checkOffsetConsistency(s);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

static uint8_t Structure_newIndexingType(uint8_t old, TransitionKind kind)
{
    switch (kind) {
    case AllocateUndecided: return old | UndecidedShape;
    case AllocateInt32: return (old & ~IndexingShapeAndWritabilityMask) | Int32Shape;
    case AllocateDouble: return (old & ~IndexingShapeAndWritabilityMask) | DoubleShape;
    case AllocateContiguous: return (old & ~IndexingShapeAndWritabilityMask) | ContiguousShape;
    case AllocateArrayStorage: return (old & ~IndexingShapeAndWritabilityMask) | ArrayStorageShape;
    case AllocateSlowPutArrayStorage:
    case SwitchToSlowPutArrayStorage: return (old & ~IndexingShapeAndWritabilityMask) | SlowPutArrayStorageShape;
    case AddIndexedAccessors: return old | MayHaveIndexedAccessors;
    case Transition_Unknown: case PropertyAddition: case PropertyDeletion: case PropertyAttributeChange: case PreventExtensions: case Seal: case Freeze: case BecomePrototype:
    case ChangePrototype: case SetBrand:
        return old;
    }
    return old;
}

static bool Structure_changesIndexingType(TransitionKind kind) { return kind >= AllocateUndecided && kind <= AddIndexedAccessors; }

static bool Structure_canFreezeToCopyOnWrite(const Structure *s)
{
    uint8_t type = Structure_indexingModeIncludingHistory(s);
    return type & IsArray && !(type & MayHaveIndexedAccessors) && Structure_maxOffset(s) == invalidOffset && !Structure_hasAnyArrayStorage(type);
}

static uint8_t Structure_copyOnWriteIndexingModeForFrozenArray(uint8_t type)
{
    uint8_t shape = type & IndexingShapeMask;
    if (shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape)
        return type | CopyOnWrite;
    return (type & ~IndexingShapeAndWritabilityMask) | CopyOnWrite | ContiguousShape;
}

static Structure *Structure_tryOriginalArrayStructure(const Structure *s, TransitionKind kind)
{
    if (!Structure_changesIndexingType(kind) || !s->realm || !JSGlobalObject_isOriginalArrayStructure(s->realm, s))
        return NULL;
    uint8_t mode = Structure_newIndexingType(Structure_indexingModeIncludingHistory(s), kind);
    if (mode & ~IndexingModeMask)
        return NULL;
    Structure *result = JSGlobalObject_originalArrayStructureForIndexingType(s->realm, mode);
    return result && Structure_indexingModeIncludingHistory(result) == mode ? result : NULL;
}

Structure *Structure_nonPropertyTransition(VM *vm, Structure *s, TransitionKind kind, DeferredWatchpointFire *deferred)
{
    RELEASE_ASSERT(kind >= AllocateUndecided && kind <= BecomePrototype);
    Structure *original = Structure_tryOriginalArrayStructure(s, kind);
    if (original) {
        Structure_didTransitionFromThisStructureWithoutFiringWatchpoint(s);
        Structure_fireStructureTransitionWatchpoint(vm, s, deferred);
        return original;
    }
    uint8_t mode = Structure_newIndexingType(Structure_indexingModeIncludingHistory(s), kind);
    if (kind == Freeze && Structure_canFreezeToCopyOnWrite(s))
        mode = Structure_copyOnWriteIndexingModeForFrozenArray(mode);
    if (!Structure_isDictionary(s)) {
        Structure *existing = Structure_getTransition(s, 0, 0, kind);
        if (existing)
            return existing;
    }
    Heap_incrementDeferralDepth(vm);
    Structure *transition = Structure_createFromPrevious(vm, s, 0, deferred);
    Structure_setTransitionKind(transition, kind);
    Structure_setIndexingModeIncludingHistory(transition, mode);
    const uint32_t wholesale = Structure_hasNonEnumerableProperties | Structure_hasNonConfigurableProperties | Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties;
    if (Structure_changesIndexingType(kind) && Structure_hasAnyArrayStorage(mode))
        Structure_setBits(transition, wholesale, true);
    if (kind == PreventExtensions || kind == Seal || kind == Freeze)
        Structure_setBits(transition, Structure_didPreventExtensions, true);
    if (kind == BecomePrototype) {
        Structure_setBits(transition, Structure_mayBePrototype, true);
        Structure_setBits(transition, Structure_hasBeenFlattenedBefore, false);
    }
    if (kind == Seal || kind == Freeze) {
        PropertyTable *table = Structure_copyPropertyTableForPinning(vm, s);
        Lock_lock(&transition->lock);
        Structure_pinForCaching(vm, transition, table);
        Lock_unlock(&transition->lock);
        Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
        if (kind == Seal)
            PropertyTable_seal(vm, table);
        else
            PropertyTable_freeze(vm, table);
        Structure_setBits(transition, wholesale, true);
        if (kind == Freeze && !PropertyTable_isEmpty(table))
            Structure_setBits(transition, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
    } else {
        PropertyTable *table = Structure_takePropertyTableIfUnpinned(vm, s);
        if (table)
            Structure_setPropertyTable(vm, transition, table);
        Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    }
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        Structure_detachNewTransitionFromDictionary(vm, transition);
    else
        Structure_addTransitionLocked(vm, s, transition);
    storeStoreFence();
    Structure_checkOffsetConsistency(transition);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

Structure *Structure_nonPropertyTransitionConcurrently(Structure *s, TransitionKind kind)
{
    Structure *original = Structure_tryOriginalArrayStructure(s, kind);
    if (original)
        return original;
    Lock_lock(&s->lock);
    Structure *existing = Structure_isDictionary(s) ? NULL : Structure_getTransition(s, 0, 0, kind);
    Lock_unlock(&s->lock);
    return existing;
}

Structure *Structure_becomePrototypeTransition(VM *vm, Structure *s, DeferredWatchpointFire *deferred) { return Structure_nonPropertyTransition(vm, s, BecomePrototype, deferred); }

void JSObject_didBecomePrototype(VM *vm, JSObject *object)
{
    Structure *old = JSCell_structure(&object->cell);
    if (Structure_hasAnyOfBitFieldFlags(old, Structure_mayBePrototype))
        return;
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    JSObject_setStructure(vm, object, Structure_becomePrototypeTransition(vm, old, &deferred));
    Structure_fireDeferred(vm, old, &deferred);
}

Structure *Structure_setBrandTransitionFromExistingStructureConcurrently(Structure *s, JSAtom brand)
{
    PropertyOffset offset;
    return Structure_findPropertyTransitionConcurrently(s, brand, 0, SetBrand, &offset);
}

Structure *Structure_setBrandTransition(VM *vm, Structure *s, JSAtom brand, DeferredWatchpointFire *deferred)
{
    PropertyOffset offset;
    Structure *existing = Structure_findPropertyTransition(s, brand, 0, SetBrand, &offset);
    if (existing)
        return existing;
    Heap_incrementDeferralDepth(vm);
    Structure *transition = Structure_createFromPrevious(vm, s, brand, deferred);
    Structure_setTransitionKind(transition, SetBrand);
    Structure_setCell(vm, &transition->cachedPrototypeChain, &transition->cell, __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE));
    Structure_setTransitionPropertyName(vm, transition, brand);
    PropertyTable *table = Structure_takePropertyTableIfUnpinned(vm, s);
    if (table)
        Structure_setPropertyTable(vm, transition, table);
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        Structure_detachNewTransitionFromDictionary(vm, transition);
    else
        Structure_addTransitionLocked(vm, s, transition);
    storeStoreFence();
    Structure_checkOffsetConsistency(transition);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

bool BrandedStructure_checkBrand(const BrandedStructure *s, JSAtom brand)
{
    for (;; s = (const BrandedStructure *)StructureID_decode(s->parentBrand)) {
        if (s->brand == brand)
            return true;
        if (!s->parentBrand)
            return false;
    }
}

bool Structure_canFlattenForCaching(const Structure *s)
{
    if (!Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenFlattenedBefore))
        return true;
    return Structure_hasAnyOfBitFieldFlags(s, Structure_mayBePrototype) && !Structure_isUncacheableDictionary(s) && Structure_prototypeReflattenCount(s) < 3;
}

bool Structure_hasIndexingHeader(const Structure *s, const JSCell *cell)
{
    if (Structure_hasIndexedProperties(Structure_indexingType(s)))
        return true;
    return Structure_isTypedView(Structure_type(s)) && ((const JSArrayBufferView *)cell)->mode & isWastefulTypedArrayMode;
}

Structure *Structure_flattenDictionaryStructure(VM *vm, Structure *s, JSObject *object)
{
    ASSERT(Structure_isDictionary(s) && JSCell_structure(&object->cell) == s);
    Structure_checkOffsetConsistency(s);
    Heap_incrementDeferralDepth(vm);
    PropertyTable *table = Structure_propertyTableLocked(s);
    uint32_t before = Structure_outOfLineCapacity(Structure_maxOffset(s)), after = before, count = 0;
    bool pack = Structure_isUncacheableDictionary(s);
    PropertyOffset maxOffset = Structure_maxOffset(s);
    if (pack) {
        count = PropertyTable_size(table);
        after = Structure_outOfLineCapacity(count ? offsetForPropertyNumber(count - 1, s->inlineCapacity) : invalidOffset);
    }
    bool shrinks = before != after;
    if (shrinks)
        JSCell_lock(&object->cell);
    Lock_lock(&s->lock);
    __atomic_store_n(&object->cell.structureID, StructureID_nuke(StructureID_encode(s)), __ATOMIC_RELAXED);
    storeStoreFence();
    if (pack) {
        JSValue *values = fastZeroedMalloc((count + 1) * sizeof *values);
        maxOffset = PropertyTable_renumberPropertyOffsets(table, object, s->inlineCapacity, values);
        for (uint32_t i = 0; i < count; i++)
            __atomic_store_n(JSObject_locationForOffset(object, offsetForPropertyNumber(i, s->inlineCapacity)), values[i], __ATOMIC_RELAXED);
        free(values);
        uint32_t inlineSize = count < s->inlineCapacity ? count : s->inlineCapacity;
        gcSafeZeroMemory(JSObject_inlineStorage(object) + inlineSize, (s->inlineCapacity - inlineSize) * sizeof(JSValue));
        if (object->butterfly)
            gcSafeZeroMemory(Butterfly_propertyStorage(object->butterfly) - before, (before - numberOfOutOfLineSlotsForMaxOffset(maxOffset)) * sizeof(JSValue));
    }
    if (object->butterfly && shrinks) {
        if (!after && !Structure_hasIndexingHeader(s, &object->cell))
            __atomic_store_n(&object->butterfly, NULL, __ATOMIC_RELAXED);
        else
            JSObject_shiftButterflyAfterFlattening(vm, object, s, before, after);
    }
    Structure_setMaxOffset(vm, s, maxOffset);
    Structure_checkOffsetConsistencyLocked(s);
    storeStoreFence();
    Structure_setBitField(s, 0, Structure_dictionaryKindMask, NoneDictionaryKind);
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenFlattenedBefore) && Structure_prototypeReflattenCount(s) < 3)
        Structure_setBitField(s, Structure_prototypeReflattenCountShift, 3, Structure_prototypeReflattenCount(s) + 1);
    Structure_setBits(s, Structure_hasBeenFlattenedBefore, true);
    storeStoreFence();
    __atomic_store_n(&object->cell.structureID, StructureID_encode(s), __ATOMIC_RELAXED);
    Heap_writeBarrierOwner(vm, &object->cell);
    Lock_unlock(&s->lock);
    if (shrinks)
        JSCell_unlock(&object->cell);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return s;
}

/// StructureRareData.replacementWatchpointSets. A place without a set is free.
typedef struct ReplacementWatchpointSets { uint32_t mask, size; struct { PropertyOffset offset; WatchpointSet *set; } places[]; } ReplacementWatchpointSets;

static ReplacementWatchpointSets *Structure_newReplacementSets(uint32_t size)
{
    ReplacementWatchpointSets *sets = fastZeroedMalloc(sizeof *sets + size * sizeof sets->places[0]);
    sets->mask = size - 1;
    return sets;
}

static uint32_t Structure_placeOfOffset(const ReplacementWatchpointSets *sets, PropertyOffset offset)
{
    uint32_t i = JSAtom_hash((uint32_t)offset + 1) & sets->mask;
    while (sets->places[i].set && sets->places[i].offset != offset)
        i = (i + 1) & sets->mask;
    return i;
}

static void Structure_addReplacementSet(ReplacementWatchpointSets *sets, PropertyOffset offset, WatchpointSet *set)
{
    uint32_t i = Structure_placeOfOffset(sets, offset);
    sets->places[i].offset = offset;
    sets->places[i].set = set;
    sets->size++;
}

WatchpointSet *Structure_propertyReplacementWatchpointSet(Structure *s, PropertyOffset offset)
{
    Lock_lock(&s->lock);
    StructureRareData *rareData = Structure_tryRareData(s);
    ReplacementWatchpointSets *sets = rareData ? rareData->replacementWatchpointSets : NULL;
    WatchpointSet *result = sets ? sets->places[Structure_placeOfOffset(sets, offset)].set : NULL;
    Lock_unlock(&s->lock);
    return result;
}

static WatchpointSet *Structure_ensureReplacementSet(VM *vm, Structure *s, PropertyOffset offset, WatchpointState initialState)
{
    ASSERT(!Structure_isUncacheableDictionary(s));
    if (offset == invalidOffset)
        return NULL;
    StructureRareData *rareData = Structure_ensureRareData(vm, s);
    Lock_lock(&s->lock);
    ReplacementWatchpointSets *sets = rareData->replacementWatchpointSets;
    if (!sets)
        sets = rareData->replacementWatchpointSets = Structure_newReplacementSets(4);
    WatchpointSet *set = sets->places[Structure_placeOfOffset(sets, offset)].set;
    if (!set) {
        if ((sets->size + 1) * 2 > sets->mask + 1) {
            ReplacementWatchpointSets *grown = Structure_newReplacementSets((sets->mask + 1) * 2);
            for (uint32_t i = 0; i <= sets->mask; i++) {
                if (sets->places[i].set)
                    Structure_addReplacementSet(grown, sets->places[i].offset, sets->places[i].set);
            }
            free(sets);
            rareData->replacementWatchpointSets = sets = grown;
        }
        set = WatchpointSet_create(initialState);
        Structure_addReplacementSet(sets, offset, set);
        if (initialState == IsWatched) {
            rareData->activeReplacementWatchpointSet++;
            Structure_setBits(s, Structure_isWatchingReplacement, true);
        }
    }
    Lock_unlock(&s->lock);
    return set;
}

WatchpointSet *Structure_ensurePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset)
{
    return Structure_ensureReplacementSet(vm, s, offset, IsWatched);
}

static void Structure_fireExistingReplacementSet(VM *vm, Structure *s, WatchpointSet *set, const char *reason)
{
    if (!set || WatchpointSet_state(set) != IsWatched)
        return;
    WatchpointSet_fireAll(vm, set, &(FireDetail){ reason, s, false, NULL });
    Lock_lock(&s->lock);
    StructureRareData *rareData = Structure_tryRareData(s);
    if (rareData && rareData->activeReplacementWatchpointSet && !--rareData->activeReplacementWatchpointSet)
        Structure_setBits(s, Structure_isWatchingReplacement, false);
    Lock_unlock(&s->lock);
}

WatchpointSet *Structure_firePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset, const char *reason)
{
    WatchpointSet *set = Structure_ensureReplacementSet(vm, s, offset, IsInvalidated);
    Structure_fireExistingReplacementSet(vm, s, set, reason);
    return set;
}

void Structure_didReplacePropertySlow(VM *vm, Structure *s, PropertyOffset offset)
{
    WatchpointSet *set = Structure_propertyReplacementWatchpointSet(s, offset);
    Structure_fireExistingReplacementSet(vm, s, set, "Property did get replaced");
}

void Structure_startWatchingInternalPropertiesIfNecessary(VM *vm, Structure *s)
{
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_didWatchInternalProperties) || Structure_isUncacheableDictionary(s))
        return;
    const CommonIdentifiers *names = VM_propertyNames(vm);
    Structure_ensurePropertyReplacementWatchpointSet(vm, s, Structure_get(vm, s, names->toString, NULL));
    Structure_ensurePropertyReplacementWatchpointSet(vm, s, Structure_get(vm, s, names->valueOf, NULL));
    Structure_setBits(s, Structure_didWatchInternalProperties, true);
}

bool Structure_dfgMayWatch(const Structure *s)
{
    return !Structure_hasAnyOfBitFieldFlags(s, Structure_transitionWatchpointIsLikelyToBeFired | Structure_hasBeenDictionary)
        && InlineWatchpointSet_state(&s->transitionWatchpointSet) != IsInvalidated;
}

bool Structure_prototypeQueriesAreCacheable(const Structure *s) { return !(Structure_typeInfo(s).flags & ProhibitsPropertyCaching); }

bool Structure_propertyAccessesAreCacheable(const Structure *s)
{
    uint32_t flags = Structure_typeInfo(s).flags;
    return !Structure_isUncacheableDictionary(s) && Structure_prototypeQueriesAreCacheable(s) && !(flags & GetOwnPropertySlotIsImpure && !(flags & NewImpurePropertyFiresWatchpoints));
}

bool Structure_propertyAccessesAreCacheableForAbsence(const Structure *s) { return !(Structure_typeInfo(s).flags & GetOwnPropertySlotIsImpureForPropertyAbsence); }

static JSObject *Structure_storedPrototypeObject(const Structure *s, const JSObject *object)
{
    JSValue prototype = Structure_storedPrototype(s, object);
    return prototype == ValueNull ? NULL : (JSObject *)JSValue_asCell(prototype);
}

bool Structure_canAllocatePropertyStorageInJIT(const Structure *s)
{
    uint8_t type = Structure_type(s), shape = Structure_indexingType(s) & IndexingShapeMask;
    return !(type >= FirstTypedArrayType && type <= LastTypedArrayType) && shape != ArrayStorageShape && shape != SlowPutArrayStorageShape;
}

bool Structure_markIfCheap(Structure *s, SlotVisitor *v)
{
    JSObject *prototype = Structure_hasPolyProto(s) ? NULL : Structure_storedPrototypeObject(s, NULL);
    if ((s->realm && !Heap_isMarked(JSGlobalObject_cell(s->realm))) || (prototype && !Heap_isMarked(prototype)))
        return Heap_isMarked(s);
    SlotVisitor_appendCell(v, (JSCell *)s);
    return true;
}

InlineWatchpointSet *Structure_sharedPolyProtoWatchpoint(const Structure *s)
{
    const StructureRareData *rareData = Structure_tryRareData(s);
    return rareData && rareData->polyProtoWatchpoint ? &rareData->polyProtoWatchpoint->set : NULL;
}

typedef struct CollectedProperties { PropertyTableEntry *data, inlineData[16]; uint32_t size, capacity; } CollectedProperties;

static bool Structure_collectProperty(void *opaque_, const PropertyTableEntry *entry)
{
    CollectedProperties *p = opaque_;
    if (p->size == p->capacity) {
        PropertyTableEntry *grown = fastZeroedMalloc(p->capacity * 2 * sizeof *grown);
        memcpy(grown, p->data, p->size * sizeof *grown);
        if (p->data != p->inlineData)
            free(p->data);
        p->data = grown;
        p->capacity *= 2;
    }
    p->data[p->size++] = *entry;
    return true;
}

static void Structure_endCollectedProperties(CollectedProperties *p)
{
    if (p->data != p->inlineData)
        free(p->data);
}

static bool Structure_haveSameBrands(const Structure *a, const Structure *b)
{
    if (a->structureVariant != b->structureVariant)
        return false;
    if (!Structure_isBrandedStructure(a))
        return true;
    const BrandedStructure *ba = (const BrandedStructure *)a, *bb = (const BrandedStructure *)b;
    for (;;) {
        if (ba->brand != bb->brand)
            return false;
        if (!ba->parentBrand || !bb->parentBrand)
            return !ba->parentBrand && !bb->parentBrand;
        ba = (const BrandedStructure *)StructureID_decode(ba->parentBrand);
        bb = (const BrandedStructure *)StructureID_decode(bb->parentBrand);
    }
}

static bool Structure_haveSameProperties(const Structure *a, const Structure *b)
{
    CollectedProperties aProps, bProps;
    aProps.data = aProps.inlineData;
    aProps.size = 0;
    aProps.capacity = 16;
    bProps.data = bProps.inlineData;
    bProps.size = 0;
    bProps.capacity = 16;
    Structure_forEachPropertyConcurrently((Structure *)a, Structure_collectProperty, &aProps);
    Structure_forEachPropertyConcurrently((Structure *)b, Structure_collectProperty, &bProps);
    bool same = aProps.size == bProps.size;
    for (uint32_t i = 0; same && i < aProps.size; i++) {
        if (aProps.data[i].key != bProps.data[i].key || aProps.data[i].offset != bProps.data[i].offset || aProps.data[i].attributes != bProps.data[i].attributes)
            same = false;
    }
    Structure_endCollectedProperties(&aProps);
    Structure_endCollectedProperties(&bProps);
    return same;
}

static bool Structure_haveSameLayout(const Structure *a, const Structure *b)
{
    if (a == b)
        return true;
    if (a->propertyHash != b->propertyHash || a->typeInfoBlob != b->typeInfoBlob || a->outOfLineTypeFlags != b->outOfLineTypeFlags
        || a->inlineCapacity != b->inlineCapacity || Structure_maxOffset(a) != Structure_maxOffset(b) || a->classInfo != b->classInfo
        || a->realm != b->realm || Structure_dictionaryKind(a) != Structure_dictionaryKind(b)
        || Structure_isStructureExtensible(a) != Structure_isStructureExtensible(b)
        || Structure_hasAnyOfBitFieldFlags(a, Structure_mayBePrototype) != Structure_hasAnyOfBitFieldFlags(b, Structure_mayBePrototype)
        || Structure_hasAnyOfBitFieldFlags(a, Structure_staticPropertiesReified) != Structure_hasAnyOfBitFieldFlags(b, Structure_staticPropertiesReified)
        || Structure_hasPolyProto(a) != Structure_hasPolyProto(b) || !Structure_haveSameBrands(a, b))
        return false;
    return Structure_haveSameProperties(a, b);
}

bool Structure_shouldConvertToPolyProto(const Structure *a, const Structure *b)
{
    if (!a || !b || a == b || a->propertyHash != b->propertyHash)
        return false;
    const StructureRareData *aRareData = Structure_tryRareData(a), *bRareData = Structure_tryRareData(b);
    if (!aRareData || !bRareData || !aRareData->polyProtoWatchpoint || aRareData->polyProtoWatchpoint != bRareData->polyProtoWatchpoint)
        return false;
    if (Structure_hasPolyProto(a) || Structure_hasPolyProto(b) || a->prototype == b->prototype)
        return false;
    if (!Structure_haveSameLayout(a, b))
        return false;
    JSObject *aObject = Structure_storedPrototypeObject(a, NULL), *bObject = Structure_storedPrototypeObject(b, NULL);
    while (aObject && bObject) {
        a = JSCell_structure(&aObject->cell);
        b = JSCell_structure(&bObject->cell);
        if (!Structure_haveSameLayout(a, b))
            return false;
        aObject = Structure_storedPrototypeObject(a, aObject);
        bObject = Structure_storedPrototypeObject(b, bObject);
    }
    return !aObject && !bObject;
}

static bool Structure_chainIsValid(const Structure *s, const StructureChain *chain, const JSObject *base)
{
    if (!chain)
        return false;
    const StructureID *cached = chain->vector;
    JSObject *object = Structure_storedPrototypeObject(s, base);
    for (; *cached && object; cached++) {
        if (object->cell.structureID != *cached)
            return false;
        object = Structure_storedPrototypeObject(JSCell_structure(&object->cell), object);
    }
    return !object && !*cached;
}

StructureChain *Structure_prototypeChain(VM *vm, Structure *s, JSObject *base)
{
    ASSERT(JSCell_structure(&base->cell) == s);
    StructureChain *existing = __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE);
    if (Structure_chainIsValid(s, existing, base))
        return existing;
    Structure_setCell(vm, &s->cachedPrototypeChain, &s->cell, NULL);
    StructureRareData *rareData = Structure_tryRareData(s);
    if (rareData)
        __atomic_store_n(&rareData->cachedPropertyNameEnumeratorAndFlag, 0, __ATOMIC_RELEASE);
    size_t size = 1;
    for (JSObject *o = Structure_storedPrototypeObject(s, base); o; o = Structure_storedPrototypeObject(JSCell_structure(&o->cell), o))
        size++;
    StructureID *vector = Heap_allocate(vm, size * sizeof *vector, (CellAttributes){ false, HeapCell_Auxiliary }, AllocationFailureMode_Assert);
    memset(vector, 0, size * sizeof *vector);
    StructureChain *chain = Heap_allocate(vm, sizeof *chain, (CellAttributes){ false, HeapCell_JSCell }, AllocationFailureMode_Assert);
    Structure_initializeCell(&chain->cell, VM_structures(vm)->structureChainStructure);
    chain->vector = vector;
    size_t i = 0;
    for (JSObject *o = Structure_storedPrototypeObject(s, base); o; o = Structure_storedPrototypeObject(JSCell_structure(&o->cell), o))
        vector[i++] = o->cell.structureID;
    Heap_writeBarrierOwner(vm, &chain->cell);
    JSCell_finishCreation(vm, chain);
    Structure_setCell(vm, &s->cachedPrototypeChain, &s->cell, chain);
    return chain;
}

static void Structure_visitStructure(JSCell *cell, SlotVisitor *v)
{
    Structure *s = (Structure *)cell;
    Lock_lock(&s->lock);
    if (s->realm)
        SlotVisitor_appendCell(v, JSGlobalObject_cell(s->realm));
    if (!Structure_isObject(s))
        __atomic_store_n(&s->cachedPrototypeChain, NULL, __ATOMIC_RELAXED);
    else {
        SlotVisitor_append(v, s->prototype);
        StructureChain *chain = __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE);
        if (chain)
            SlotVisitor_appendCell(v, chain);
    }
    JSCell *previousOrRareData = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    if (previousOrRareData)
        SlotVisitor_appendCell(v, previousOrRareData);
    PropertyTable *table = Structure_propertyTableOrNull(s);
    if (table && Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable | Structure_protectPropertyTableWhileTransitioning))
        SlotVisitor_appendCell(v, table);
    else if (table)
        __atomic_store_n(&s->propertyTableUnsafe, NULL, __ATOMIC_RELAXED);
    if (Structure_isBrandedStructure(s) && ((BrandedStructure *)s)->parentBrand)
        SlotVisitor_appendCell(v, StructureID_decode(((BrandedStructure *)s)->parentBrand));
    if (SlotVisitor_collectionScope(v) != CollectionScope_Full && Structure_trySingleTransition(s))
        SlotVisitor_appendCell(v, Structure_trySingleTransition(s));
    Lock_unlock(&s->lock);
}

void Structure_destroy(VM *vm, JSCell *cell)
{
    Structure *s = (Structure *)cell;
    Structure_setTransitionPropertyName(vm, s, 0);
    if (Structure_isBrandedStructure(s))
        JS_FreeAtomRT(vm, ((BrandedStructure *)s)->brand);
    Structure_clearTransitionTable(vm, s);
    Structure_destroyInlineWatchpointSet(&s->transitionWatchpointSet);
}

void Structure_reconcileWeakReferencesAtGCEnd(VM *vm, Structure *s)
{
    (void)vm;
    Structure *transition = Structure_trySingleTransition(s);
    if (transition && !Heap_isMarked(transition))
        s->transitionTable = usingSingleSlotFlag;
}

static void Structure_visitRareData(JSCell *cell, SlotVisitor *v)
{
    StructureRareData *rareData = (StructureRareData *)cell;
    StructureID previous = __atomic_load_n(&rareData->previousID, __ATOMIC_ACQUIRE);
    if (previous)
        SlotVisitor_appendCell(v, StructureID_decode(previous));
    SpecialPropertyCache *cache = __atomic_load_n(&rareData->specialPropertyCache, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; cache && i < numberOfCachedSpecialPropertyKeys; i++) {
        const JSValue value = __atomic_load_n(&cache->cache[i].value, __ATOMIC_RELAXED);
        if (value != (JSValue)(uintptr_t)1)
            SlotVisitor_append(v, value);
    }
    uintptr_t enumerator = __atomic_load_n(&rareData->cachedPropertyNameEnumeratorAndFlag, __ATOMIC_ACQUIRE) & ~(uintptr_t)1;
    if (enumerator)
        SlotVisitor_appendCell(v, (void *)enumerator);
    for (uint32_t i = 0; i < numberOfCachedPropertyNames; i++) {
        JSCellButterfly *names = __atomic_load_n(&rareData->cachedPropertyNames[i], __ATOMIC_ACQUIRE);
        if ((uintptr_t)names > 1)
            SlotVisitor_appendCell(v, names);
    }
}

/// Of StructureRareDataCaches.c. A program without that file keeps no special properties.
__attribute__((weak)) void StructureRareData_destroySpecialPropertyCache(StructureRareData *rareData);
__attribute__((weak)) void StructureRareData_reconcileWeakReferencesAtGCEnd(VM *vm, CollectionScope scope);
void StructureRareData_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    StructureRareData *rareData = (StructureRareData *)cell;
    if (StructureRareData_clearCachedPropertyNameEnumerator)
        StructureRareData_clearCachedPropertyNameEnumerator(rareData);
    if (StructureRareData_destroySpecialPropertyCache)
        StructureRareData_destroySpecialPropertyCache(rareData);
    ReplacementWatchpointSets *sets = rareData->replacementWatchpointSets;
    for (uint32_t i = 0; sets && i <= sets->mask; i++) {
        if (sets->places[i].set)
            WatchpointSet_deref(sets->places[i].set);
    }
    free(sets);
    if (rareData->polyProtoWatchpoint)
        SharedPolyProtoWatchpoint_deref(rareData->polyProtoWatchpoint);
}

static void Structure_visitChain(JSCell *cell, SlotVisitor *v)
{
    StructureChain *chain = (StructureChain *)cell;
    SlotVisitor_markAuxiliary(v, chain->vector);
    for (const StructureID *id = chain->vector; *id; id++)
        SlotVisitor_appendCell(v, StructureID_decode(*id));
}

const ClassInfo Structure_info = {
    .className = "Structure", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(Structure), .methodTable = { .visitChildren = Structure_visitStructure, .destroy = Structure_destroy },
};
const ClassInfo StructureRareData_info = {
    .className = "StructureRareData", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(StructureRareData), .methodTable = { .visitChildren = Structure_visitRareData, .destroy = StructureRareData_destroy },
};
const ClassInfo StructureChain_info = {
    .className = "StructureChain", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(StructureChain), .methodTable = { .visitChildren = Structure_visitChain },
};

static void Structure_reconcileStructuresIfFull(VM *vm, CollectionScope scope)
{
    if (scope == CollectionScope_Full)
        Heap_forEachMarkedStructure(vm, Structure_reconcileWeakReferencesAtGCEnd);
}

static void Structure_registerPasses(void)
{
    Heap_registerEndOfCollectionPass(End_structuresIfFull, Structure_reconcileStructuresIfFull);
    if (StructureRareData_reconcileWeakReferencesAtGCEnd)
        Heap_registerEndOfCollectionPass(End_structureRareData, StructureRareData_reconcileWeakReferencesAtGCEnd);
}
__attribute__((weak)) void VMStructures_initializeSpaces(VM *vm);
void VMStructures_initialize(VM *vm)
{
    if (VMStructures_initializeSpaces)
        VMStructures_initializeSpaces(vm);
    Structure_registerPasses();
    Heap_incrementDeferralDepth(vm);
    VMStructures *structures = VM_structures(vm);
    ASSERT(!structures->structureStructure);
    Structure *s = Structure_allocateStructure(vm, sizeof *s);
    Structure_initializeStructure(vm, s, NULL, ValueNull, (TypeInfo){ StructureType, StructureIsImmortal }, &Structure_info, 0, 0);
    Structure_initializeCell(&s->cell, s);
    structures->structureStructure = JSCell_finishCreation(vm, s);
    const TypeInfo cell = { CellType, StructureIsImmortal };
    structures->propertyTableStructure = Structure_create(vm, NULL, ValueNull, cell, &PropertyTable_info, 0, 0);
    structures->structureRareDataStructure = Structure_create(vm, NULL, ValueNull, cell, &StructureRareData_info, 0, 0);
    structures->structureChainStructure = Structure_create(vm, NULL, ValueNull, cell, &StructureChain_info, 0, 0);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}
