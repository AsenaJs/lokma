/// Structure: what objects of one history have in common. After runtime/Structure.cpp, Structure.h, StructureInlines.h, StructureTransitionTable.h, StructureRareData.cpp, StructureChain.cpp,
/// BrandedStructure.cpp and PropertyOffset.h (two-clause BSD).
#include "StructureInternals.h"

enum { IndexingShapeAndWritabilityMask = IndexingShapeMask | CopyOnWrite, AccessorOrCustomAccessorOrValue = Accessor | CustomAccessor | CustomValue };

static inline void setBits(Structure *s, uint32_t bits, bool value)
{
    uint32_t old = Structure_loadBitField(s);
    __atomic_store_n(&s->bitField, value ? old | bits : old & ~bits, __ATOMIC_RELAXED);
}

static inline void setBitField(Structure *s, uint32_t shift, uint32_t mask, uint32_t value)
{
    __atomic_store_n(&s->bitField, (Structure_loadBitField(s) & ~(mask << shift)) | (value & mask) << shift, __ATOMIC_RELAXED);
}

static inline void setTransitionKind(Structure *s, TransitionKind kind) { setBitField(s, Structure_transitionKindShift, Structure_transitionKindMask, kind); }
static inline void setIndexingModeIncludingHistory(Structure *s, uint8_t mode) { __atomic_store_n(&s->typeInfoBlob, (s->typeInfoBlob & ~UINT32_C(0xff)) | mode, __ATOMIC_RELAXED); }
static inline bool Structure_hasIndexedProperties(uint8_t type) { return type & IndexingShapeMask; }
static inline bool hasAnyArrayStorage(uint8_t type) { return (type & IndexingShapeMask) >= ArrayStorageShape; }
static inline bool isTypedView(uint8_t type) { return type >= FirstTypedArrayType && type <= LastTypedArrayType; }

static inline void setCell(VM *vm, void *slot, const JSCell *owner, const void *cell)
{
    __atomic_store_n((const void **)slot, cell, __ATOMIC_RELEASE);
    if (cell)
        Heap_writeBarrier(vm, owner, JSValue_fromCell(cell));
}

static inline void lockForMutation(VM *vm, Structure *s)
{
    Heap_incrementDeferralDepth(vm);
    Lock_lock(&s->lock);
}

static inline void unlockForMutation(VM *vm, Structure *s)
{
    Lock_unlock(&s->lock);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}

static inline void initializeCell(JSCell *cell, const Structure *structure)
{
    uint64_t head = StructureID_encode(structure) | (uint64_t)structure->typeInfoBlob << 32;
    memcpy(cell, &head, sizeof head);
}

const ClassInfo *JSCell_classInfo(const JSCell *cell) { return JSCell_structure(cell)->classInfo; }

static inline bool isRareData(const JSCell *cell) { return cell && cell->type != StructureType; }

StructureRareData *Structure_tryRareData(const Structure *s)
{
    JSCell *cell = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    return isRareData(cell) ? (StructureRareData *)cell : NULL;
}

Structure *Structure_previousID(const Structure *s)
{
    JSCell *cell = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    if (!isRareData(cell))
        return (Structure *)cell;
    StructureID id = __atomic_load_n(&((StructureRareData *)cell)->previousID, __ATOMIC_ACQUIRE);
    return id ? StructureID_decode(id) : NULL;
}

StructureRareData *Structure_ensureRareData(VM *vm, Structure *s)
{
    JSCell *existing = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    if (isRareData(existing))
        return (StructureRareData *)existing;
    StructureRareData *rareData = VM_allocateStructureRareData(vm);
    memset(rareData, 0, sizeof *rareData);
    initializeCell(&rareData->cell, VM_structures(vm)->structureRareDataStructure);
    rareData->maxOffset = rareData->transitionOffset = invalidOffset;
    rareData->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    JSCell_finishCreation(vm, rareData);
    for (;;) {
        if (isRareData(existing))
            return (StructureRareData *)existing;
        __atomic_store_n(&rareData->previousID, existing ? StructureID_encode((Structure *)existing) : 0, __ATOMIC_RELAXED);
        if (__atomic_compare_exchange_n(&s->previousOrRareData, &existing, &rareData->cell, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
            Heap_writeBarrier(vm, &s->cell, JSValue_fromCell(rareData));
            return rareData;
        }
    }
}

static void clearPreviousID(Structure *s)
{
    JSCell *existing = __atomic_load_n(&s->previousOrRareData, __ATOMIC_ACQUIRE);
    for (;;) {
        if (isRareData(existing)) {
            __atomic_store_n(&((StructureRareData *)existing)->previousID, 0, __ATOMIC_RELEASE);
            return;
        }
        if (!existing)
            return;
        if (__atomic_compare_exchange_n(&s->previousOrRareData, &existing, NULL, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE))
            return;
    }
}

static PropertyOffset loadOffset(const Structure *s, const uint16_t *field, size_t placeInRareData)
{
    uint16_t offset = __atomic_load_n(field, __ATOMIC_ACQUIRE);
    if (offset == shortInvalidOffset)
        return invalidOffset;
    if (offset != useRareDataFlag)
        return offset;
    return __atomic_load_n((const PropertyOffset *)(const void *)((const char *)Structure_tryRareData(s) + placeInRareData), __ATOMIC_RELAXED);
}

static void storeOffset(VM *vm, Structure *s, uint16_t *field, size_t placeInRareData, PropertyOffset offset)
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

PropertyOffset Structure_maxOffset(const Structure *s) { return loadOffset(s, &s->maxOffset, offsetof(StructureRareData, maxOffset)); }
PropertyOffset Structure_transitionOffset(const Structure *s) { return loadOffset(s, &s->transitionOffset, offsetof(StructureRareData, transitionOffset)); }
void Structure_setMaxOffset(VM *vm, Structure *s, PropertyOffset offset) { storeOffset(vm, s, &s->maxOffset, offsetof(StructureRareData, maxOffset), offset); }
static void setTransitionOffset(VM *vm, Structure *s, PropertyOffset offset) { storeOffset(vm, s, &s->transitionOffset, offsetof(StructureRareData, transitionOffset), offset); }

uint32_t Structure_outOfLineCapacity(PropertyOffset maxOffset)
{
    uint32_t size = numberOfOutOfLineSlotsForMaxOffset(maxOffset);
    if (!size)
        return 0;
    if (size <= initialOutOfLineCapacity)
        return initialOutOfLineCapacity;
    return UINT32_C(1) << (32 - __builtin_clz(size - 1));
}

static inline int32_t transitionCountEstimate(const Structure *s) { return (int32_t)numberOfSlotsForMaxOffset(Structure_maxOffset(s), s->inlineCapacity); }
static inline PropertyTable *propertyTableOrNull(const Structure *s) { return __atomic_load_n(&s->propertyTableUnsafe, __ATOMIC_ACQUIRE); }
static inline void setPropertyTable(VM *vm, Structure *s, PropertyTable *table) { setCell(vm, &s->propertyTableUnsafe, &s->cell, table); }

static void checkTableAgainstOffset(const Structure *s, const PropertyTable *table)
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

static void checkOffsetConsistencyLocked(const Structure *s)
{
#if ASSERT_ENABLED
    const PropertyTable *table = propertyTableOrNull(s);
    if (table)
        checkTableAgainstOffset(s, table);
    else
        ASSERT(!Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable));
#else
    (void)s;
#endif
}

static void checkOffsetConsistency(Structure *s)
{
#if ASSERT_ENABLED
    Lock_lock(&s->lock);
    checkOffsetConsistencyLocked(s);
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

static inline uint64_t createKey(uint64_t pointer, uint32_t attributes, TransitionKind kind)
{
    ASSERT(!(pointer >> 48) && attributes <= UINT8_MAX && kind != Transition_Unknown);
    return pointer | (uint64_t)attributes << 48 | (uint64_t)kind << 56;
}

static uint64_t createKeyFromStructureWithKind(const Structure *s, TransitionKind kind)
{
    uint64_t pointer = kind != ChangePrototype ? __atomic_load_n(&s->transitionPropertyName, __ATOMIC_ACQUIRE) : s->prototype == ValueNull ? 0 : s->prototype;
    return createKey(pointer, s->transitionPropertyAttributes, kind);
}

static uint64_t createKeyFromStructure(const Structure *s)
{
    return createKeyFromStructureWithKind(s, Structure_transitionKind(s));
}

static inline uint32_t hashOfKey(uint64_t key)
{
    key *= UINT64_C(0x9e3779b97f4a7c15);
    return (uint32_t)(key >> 32);
}

static Structure *trySingleTransition(const Structure *s)
{
    return s->transitionTable & usingSingleSlotFlag ? (Structure *)(s->transitionTable & ~(uintptr_t)usingSingleSlotFlag) : NULL;
}

static bool isValidTransitionFrom(const Structure *parent, const Structure *child, TransitionKind *kindOut)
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

static Structure *getTransition(const Structure *s, uint64_t pointer, uint32_t attributes, TransitionKind kind)
{
    uint64_t key = createKey(pointer, attributes, kind);
    if (s->transitionTable & usingSingleSlotFlag) {
        Structure *transition = trySingleTransition(s);
        TransitionKind childKind = Transition_Unknown;
        return isValidTransitionFrom(s, transition, &childKind) && createKeyFromStructureWithKind(transition, childKind) == key ? transition : NULL;
    }
    const TransitionMap *map = (const TransitionMap *)s->transitionTable;
    for (uint32_t i = hashOfKey(key) & map->mask;; i = (i + 1) & map->mask) {
        if (map->places[i].key == key) {
            Structure *transition = map->places[i].structure;
            return isValidTransitionFrom(s, transition, NULL) ? transition : NULL;
        }
        if (!map->places[i].key)
            return NULL;
    }
}

static void setInMap(TransitionMap *map, uint64_t key, Structure *structure)
{
    if (map->used * 2 >= map->mask + 1) {
        struct TransitionMapPlace *old = map->places;
        uint32_t oldSize = map->mask + 1, newSize = map->size * 4 >= oldSize ? oldSize * 2 : oldSize;
        map->places = fastZeroedMalloc(newSize * sizeof *map->places);
        map->mask = newSize - 1;
        map->size = map->used = 0;
        for (uint32_t i = 0; i < oldSize; i++) {
            if (old[i].structure)
                setInMap(map, old[i].key, old[i].structure);
        }
        free(old);
    }
    uint32_t i = hashOfKey(key) & map->mask;
    while (map->places[i].key && map->places[i].key != key)
        i = (i + 1) & map->mask;
    if (!map->places[i].key) {
        map->size++;
        map->used++;
    }
    map->places[i].key = key;
    map->places[i].structure = structure;
}

static void reconcileMap(VM *vm, WeakGCHashTable *table)
{
    (void)vm;
    TransitionMap *map = (TransitionMap *)table;
    for (uint32_t i = 0; i <= map->mask; i++) {
        if (map->places[i].structure && !Heap_isMarked(map->places[i].structure)) {
            map->places[i] = (struct TransitionMapPlace){ deletedTransitionKey, NULL };
            map->size--;
        }
    }
}

static void clearTransitionTable(VM *vm, Structure *s)
{
    if (!(s->transitionTable & usingSingleSlotFlag)) {
        TransitionMap *map = (TransitionMap *)s->transitionTable;
        Heap_unregisterWeakGCHashTable(vm, &map->weak);
        free(map->places);
        free(map);
    }
    s->transitionTable = usingSingleSlotFlag;
}

static void addTransition(VM *vm, Structure *s, Structure *transition)
{
    if (s->transitionTable & usingSingleSlotFlag) {
        Structure *existing = trySingleTransition(s);
        TransitionKind existingKind = Transition_Unknown;
        if (!isValidTransitionFrom(s, existing, &existingKind)) {
            s->transitionTable = (uintptr_t)transition | usingSingleSlotFlag;
            Heap_writeBarrier(vm, &s->cell, JSValue_fromCell(transition));
            return;
        }
        TransitionMap *map = fastZeroedMalloc(sizeof *map);
        map->mask = 7;
        map->places = fastZeroedMalloc(8 * sizeof *map->places);
        map->weak.reconcile = reconcileMap;
        Heap_registerWeakGCHashTable(vm, &map->weak);
        setInMap(map, createKeyFromStructureWithKind(existing, existingKind), existing);
        s->transitionTable = (uintptr_t)map;
    }
    setInMap((TransitionMap *)s->transitionTable, createKeyFromStructure(transition), transition);
}

static void addTransitionLocked(VM *vm, Structure *s, Structure *transition)
{
    lockForMutation(vm, s);
    addTransition(vm, s, transition);
    unlockForMutation(vm, s);
}

static void transitionFireDetail(FireDetail *detail, const Structure *s) { *detail = (FireDetail){ "Structure transition", s, false, NULL }; }

static void fireStructureTransitionWatchpoint(VM *vm, Structure *s, DeferredWatchpointFire *deferred)
{
    if (InlineWatchpointSet_state(&s->transitionWatchpointSet) != IsWatched)
        return;
    uintptr_t data = atomic_load_explicit(&s->transitionWatchpointSet.data, memory_order_relaxed);
    if (deferred && !(data & 1)) {
        DeferredWatchpointFire_takeWatchpointsToFire(deferred, (WatchpointSet *)data);
        return;
    }
    FireDetail detail;
    transitionFireDetail(&detail, s);
    InlineWatchpointSet_fireAll(vm, &s->transitionWatchpointSet, &detail);
}

void Structure_fireDeferred(VM *vm, const Structure *s, DeferredWatchpointFire *deferred)
{
    if (WatchpointSet_state(&deferred->watchpointsToFire) != IsWatched)
        return;
    FireDetail detail;
    transitionFireDetail(&detail, s);
    DeferredWatchpointFire_fire(vm, deferred, &detail);
}

static void didTransitionFromThisStructureWithoutFiringWatchpoint(Structure *s)
{
    uintptr_t data = atomic_load_explicit(&s->transitionWatchpointSet.data, memory_order_relaxed);
    if (!(data & 1) && ((WatchpointSet *)data)->setIsNotEmpty)
        setBits(s, Structure_transitionWatchpointIsLikelyToBeFired, true);
}

static void initializeStructure(VM *vm, Structure *s, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    bool overridesGetOwnPropertySlot = typeInfo.flags & OverridesGetOwnPropertySlot, isArrayStorage = hasAnyArrayStorage(indexingMode);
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
    setBits(s, Structure_hasAnyKindOfGetterSetterProperties, statics.attributes & AccessorOrCustomAccessorOrValue);
    setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, statics.attributesExcludingProto & (ReadOnly | AccessorOrCustomAccessorOrValue));
    setBits(s, Structure_hasSpecialProperties, statics.hasThen);
    setBits(s, Structure_hasUnderscoreProtoPropertyExcludingOriginalProto, statics.hasUnderscoreProto);
    setBits(s, Structure_hasNonEnumerableProperties, nonEnumerable || overridesGetOwnPropertySlot || isArrayStorage);
    setBits(s, Structure_hasNonConfigurableProperties, nonConfigurable || overridesGetOwnPropertySlot || isArrayStorage);
    setBits(s, Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties, nonConfigurable || (overridesGetOwnPropertySlot && typeInfo.type != ArrayType) || isArrayStorage);
    setBits(s, Structure_didPreventExtensions, typeInfo.flags & OverridesIsExtensible);
    atomic_init(&s->transitionWatchpointSet.data, IsWatched << 1 | 1);
    setTransitionOffset(vm, s, invalidOffset);
    Structure_setMaxOffset(vm, s, invalidOffset);
}

static Structure *allocateStructure(VM *vm, size_t size)
{
    Structure *s = Heap_allocateStructure(vm, size);
    memset(s, 0, size);
    Structure *structure = VM_structures(vm)->structureStructure;
    if (structure)
        initializeCell(&s->cell, structure);
    return s;
}

__attribute__((unused)) static bool isValidPrototype(JSValue prototype)
{
    return prototype == ValueNull || (JSValue_isCell(prototype) && Structure_hasAnyOfBitFieldFlags(JSCell_structure(JSValue_asCell(prototype)), Structure_mayBePrototype));
}

Structure *Structure_create(VM *vm, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    if (typeInfo.flags & HasStaticPropertyTable)
        ClassInfo_prepareStaticTables(vm, classInfo);
    if (JSValue_isCell(prototype))
        JSObject_didBecomePrototype(vm, (JSObject *)JSValue_asCell(prototype));
    ASSERT(isValidPrototype(prototype));
    Structure *s = allocateStructure(vm, sizeof *s);
    initializeStructure(vm, s, realm, prototype, typeInfo, classInfo, indexingMode, inlineCapacity);
    return JSCell_finishCreation(vm, s);
}

static void becomePolyProto(void *opaque_, VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset)
{
    (void)opaque_;
    RELEASE_ASSERT(offset == knownPolyProtoOffset && !Structure_outOfLineCapacity(newMaxOffset));
    s->prototype = ValueEmpty;
    Structure_setMaxOffset(vm, s, newMaxOffset);
}

Structure *Structure_createPolyProto(VM *vm, JSGlobalObject *realm, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingMode, uint32_t inlineCapacity)
{
    RELEASE_ASSERT(inlineCapacity);
    Structure *s = Structure_create(vm, realm, prototype ? JSValue_fromCell(prototype) : ValueNull, typeInfo, classInfo, indexingMode, inlineCapacity);
    Structure_addPropertyWithoutTransition(vm, s, VM_propertyNames(vm)->polyProtoPrivateName, DontEnum, becomePolyProto, NULL);
    return s;
}

static Structure *createFromPrevious(VM *vm, Structure *previous, JSAtom newBrand, DeferredWatchpointFire *deferred)
{
    bool branded = newBrand || Structure_isBrandedStructure(previous);
    ASSERT(!(Structure_typeInfo(previous).flags & StructureIsImmortal));
    Structure *s = allocateStructure(vm, branded ? sizeof(BrandedStructure) : sizeof(Structure));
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
    setTransitionOffset(vm, s, invalidOffset);
    Structure_setMaxOffset(vm, s, invalidOffset);
    didTransitionFromThisStructureWithoutFiringWatchpoint(previous);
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
    fireStructureTransitionWatchpoint(vm, previous, deferred);
    return JSCell_finishCreation(vm, s);
}

SharedPolyProtoWatchpoint *SharedPolyProtoWatchpoint_create(void)
{
    SharedPolyProtoWatchpoint *w = fastZeroedMalloc(sizeof *w);
    atomic_init(&w->set.data, ClearWatchpoint << 1 | 1);
    w->refCount = 1;
    return w;
}

static void destroyInlineWatchpointSet(InlineWatchpointSet *set)
{
    uintptr_t data = atomic_load_explicit(&set->data, memory_order_relaxed);
    if (!(data & 1))
        WatchpointSet_deref((WatchpointSet *)data);
}

void SharedPolyProtoWatchpoint_deref(SharedPolyProtoWatchpoint *w)
{
    if (--w->refCount)
        return;
    destroyInlineWatchpointSet(&w->set);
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

static void appendSnapshot(TransitionSnapshots *v, TransitionSnapshot snapshot)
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

static void endSnapshots(TransitionSnapshots *v)
{
    if (v->data != v->inlineData)
        free(v->data);
}

/// Gives back the structure with the table, locked, or NULL.
static Structure *findStructuresAndMapForMaterialization(Structure *s, TransitionSnapshots *transitions, PropertyTable **table)
{
    transitions->data = transitions->inlineData;
    transitions->size = 0;
    transitions->capacity = 8;
    while (s) {
        Lock_lock(&s->lock);
        *table = propertyTableOrNull(s);
        if (*table)
            return s;
        if (s->transitionPropertyName)
            appendSnapshot(transitions, (TransitionSnapshot){ s, s->transitionPropertyName, Structure_transitionOffset(s), s->transitionPropertyAttributes, (uint8_t)Structure_transitionKind(s) });
        Structure *previous = Structure_previousID(s);
        Lock_unlock(&s->lock);
        s = previous;
    }
    return NULL;
}

static PropertyTable *materializePropertyTable(VM *vm, Structure *s, bool setTable)
{
    ASSERT(!Structure_hasAnyOfBitFieldFlags(s, Structure_protectPropertyTableWhileTransitioning));
    Heap_incrementDeferralDepth(vm);
    TransitionSnapshots transitions;
    PropertyTable *table = NULL;
    Structure *tableStructure = findStructuresAndMapForMaterialization(s, &transitions, &table);
    uint32_t capacity = numberOfSlotsForMaxOffset(Structure_maxOffset(s), s->inlineCapacity);
    if (tableStructure) {
        table = PropertyTable_copy(vm, table, capacity > PropertyTable_size(table) ? capacity : PropertyTable_size(table));
        Lock_unlock(&tableStructure->lock);
    } else
        table = PropertyTable_create(vm, capacity);

    Lock_lock(&s->lock);
    if (setTable)
        setPropertyTable(vm, s, table);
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
            PropertyTable_addDeletedOffset(table, offset);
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
    checkTableAgainstOffset(s, table);
    Lock_unlock(&s->lock);
    endSnapshots(&transitions);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return table;
}

static PropertyTable *propertyTableLocked(Structure *s)
{
    Lock_lock(&s->lock);
    PropertyTable *table = propertyTableOrNull(s);
    Lock_unlock(&s->lock);
    return table;
}

static PropertyTable *ensurePropertyTable(VM *vm, Structure *s)
{
    PropertyTable *table = propertyTableLocked(s);
    return table ? table : materializePropertyTable(vm, s, true);
}

static PropertyTable *ensurePropertyTableIfNotEmpty(VM *vm, Structure *s)
{
    PropertyTable *table = propertyTableLocked(s);
    return table || !Structure_previousID(s) ? table : materializePropertyTable(vm, s, true);
}

static PropertyTable *takePropertyTableOrCloneIfPinned(VM *vm, Structure *s)
{
    Lock_lock(&s->lock);
    PropertyTable *table = propertyTableOrNull(s);
    bool pinned = Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable);
    if (table && !pinned)
        setPropertyTable(vm, s, NULL);
    Lock_unlock(&s->lock);
    if (!table)
        return materializePropertyTable(vm, s, false);
    if (pinned)
        return PropertyTable_copy(vm, table, PropertyTable_size(table) + 1);
    return table;
}

static PropertyTable *copyPropertyTableForPinning(VM *vm, Structure *s)
{
    PropertyTable *table = propertyTableLocked(s);
    return table ? PropertyTable_clone(vm, table) : materializePropertyTable(vm, s, false);
}

static void setTransitionPropertyName(VM *vm, Structure *s, JSAtom name)
{
    JSAtom old = s->transitionPropertyName;
    __atomic_store_n(&s->transitionPropertyName, name ? JS_DupAtomRT(vm, name) : 0, __ATOMIC_RELEASE);
    if (old)
        JS_FreeAtomRT(vm, old);
}

static void pinForCaching(VM *vm, Structure *s, PropertyTable *table)
{
    setBits(s, Structure_isPinnedPropertyTable, true);
    setPropertyTable(vm, s, table);
    setTransitionPropertyName(vm, s, 0);
}

__attribute__((weak)) void StructureRareData_clearCachedPropertyNameEnumerator(StructureRareData *rareData);
__attribute__((weak)) void StructureRareData_clearSpecialPropertyCache(StructureRareData *rareData);

static void invalidateRareDataCaches(Structure *s)
{
    StructureRareData *rareData = Structure_tryRareData(s);
    if (!rareData)
        return;
    if (StructureRareData_clearCachedPropertyNameEnumerator)
        StructureRareData_clearCachedPropertyNameEnumerator(rareData);
    else
        __atomic_store_n(&rareData->cachedPropertyNameEnumeratorAndFlag, 0, __ATOMIC_RELEASE);
    for (uint32_t i = 0; i < numberOfCachedPropertyNames; i++)
        __atomic_store_n(&rareData->cachedPropertyNames[i], NULL, __ATOMIC_RELEASE);
    if (StructureRareData_clearSpecialPropertyCache)
        StructureRareData_clearSpecialPropertyCache(rareData);
    else
        rareData->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
}

static void pin(VM *vm, Structure *s, PropertyTable *table)
{
    setBits(s, Structure_isPinnedPropertyTable, true);
    setPropertyTable(vm, s, table);
    clearTransitionTable(vm, s);
    setTransitionKind(s, Transition_Unknown);
    clearPreviousID(s);
    setTransitionPropertyName(vm, s, 0);
}

static void pinLocked(VM *vm, Structure *s, PropertyTable *table)
{
    lockForMutation(vm, s);
    pin(vm, s, table);
    unlockForMutation(vm, s);
}

Structure *Structure_withClass(VM *vm, Structure *old, TypeInfo typeInfo, const ClassInfo *classInfo, DeferredWatchpointFire *deferred)
{
    RELEASE_ASSERT(!Structure_isBrandedStructure(old) && !Structure_hasPolyProto(old));
    Heap_incrementDeferralDepth(vm);
    Structure *s = Structure_create(vm, old->realm, old->prototype, typeInfo, classInfo, Structure_indexingModeIncludingHistory(old), old->inlineCapacity);
    const uint32_t kept = Structure_hasAnyKindOfGetterSetterProperties | Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_hasNonEnumerableProperties | Structure_hasNonConfigurableProperties
        | Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties | Structure_didPreventExtensions | Structure_mayBePrototype | Structure_hasBeenDictionary
        | Structure_hasSpecialProperties | Structure_hasUnderscoreProtoPropertyExcludingOriginalProto;
    s->bitField |= Structure_loadBitField(old) & kept;
    if (!Structure_hasAnyOfBitFieldFlags(old, Structure_isQuickPropertyAccessAllowedForEnumeration))
        setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    setBitField(s, 0, Structure_dictionaryKindMask, Structure_dictionaryKind(old));
    s->propertyHash = old->propertyHash;
    s->seenProperties = old->seenProperties;
    PropertyTable *table = copyPropertyTableForPinning(vm, old);
    if (table) {
        pinLocked(vm, s, table);
        Structure_setMaxOffset(vm, s, Structure_maxOffset(old));
    }
    checkOffsetConsistency(s);
    fireStructureTransitionWatchpoint(vm, old, deferred);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return s;
}
const PropertyTable *Structure_propertyTableForWalk(VM *vm, Structure *s) { return Structure_maxOffset(s) == invalidOffset ? NULL : ensurePropertyTableIfNotEmpty(vm, s); }

PropertyOffset Structure_get(VM *vm, Structure *s, JSAtom name, uint32_t *attributes)
{
    uint64_t bits = JSAtom_hash(name);
    if ((bits & s->seenProperties) != bits)
        return invalidOffset;
    PropertyTable *table = ensurePropertyTableIfNotEmpty(vm, s);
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
    while (s) {
        Lock_lock(&s->lock);
        PropertyTable *table = propertyTableOrNull(s);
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
        Lock_unlock(&s->lock);
        s = previous;
    }
    if (result != invalidOffset && attributes)
        *attributes = found;
    return result;
}

void Structure_forEachProperty(VM *vm, Structure *s, StructurePropertyFunctor *functor, void *opaque_)
{
    PropertyTable *table = ensurePropertyTableIfNotEmpty(vm, s);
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

static SeenPropertySlot *seenPropertySlotFor(SeenPropertySlot *slots, uint32_t mask, JSAtom key)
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
    Structure *tableStructure = findStructuresAndMapForMaterialization(s, &transitions, &table);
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
        SeenPropertySlot *slot = seenPropertySlotFor(seen, seenMask, t->propertyName);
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
                const SeenPropertySlot *slot = seenPropertySlotFor(seen, seenMask, entry.key);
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
    endSnapshots(&transitions);
}

bool Structure_isSealed(VM *vm, Structure *s)
{
    if (Structure_isStructureExtensible(s))
        return false;
    PropertyTable *table = ensurePropertyTableIfNotEmpty(vm, s);
    return !table || PropertyTable_isSealed(vm, table);
}

bool Structure_isFrozen(VM *vm, Structure *s)
{
    if (Structure_isStructureExtensible(s))
        return false;
    PropertyTable *table = ensurePropertyTableIfNotEmpty(vm, s);
    return !table || PropertyTable_isFrozen(vm, table);
}

/// Structure::setHasAnyKindOfGetterSetterPropertiesWithProtoCheck. The accessor `__proto__` alone keeps the second bit off, else no store below Object.prototype were fast.
static void noteAccessor(VM *vm, Structure *s, JSAtom name, uint32_t attributes)
{
    const bool holdsAccessor = attributes & AccessorOrCustomAccessorOrValue;
    if (holdsAccessor)
        setBits(s, Structure_hasAnyKindOfGetterSetterProperties, true);
    if (holdsAccessor && name != VM_propertyNames(vm)->underscoreProto)
        setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
}
static void noteAttributes(Structure *s, uint32_t attributes)
{
    if (attributes & DontEnum) {
        setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
        setBits(s, Structure_hasNonEnumerableProperties, true);
    }
    if (attributes & ReadOnly)
        setBits(s, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
    if (attributes & DontDelete) {
        setBits(s, Structure_hasNonConfigurableProperties, true);
        if (attributes & (ReadOnly | AccessorOrCustomAccessorOrValue))
            setBits(s, Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties, true);
    }
}

static PropertyTable *beginChange(VM *vm, Structure *s, bool shouldPin)
{
    PropertyTable *table = ensurePropertyTable(vm, s);
    lockForMutation(vm, s);
    if (shouldPin)
        pin(vm, s, table);
    else
        setPropertyTable(vm, s, table);
    invalidateRareDataCaches(s);
    checkOffsetConsistencyLocked(s);
    return table;
}

static void endChange(VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset, StructureChangeFunc *func, void *opaque_)
{
    if (func)
        func(opaque_, vm, s, offset, newMaxOffset);
    else
        Structure_setMaxOffset(vm, s, newMaxOffset);
    ASSERT(Structure_maxOffset(s) == newMaxOffset);
    checkOffsetConsistencyLocked(s);
    unlockForMutation(vm, s);
}

static PropertyOffset Structure_add(VM *vm, Structure *s, JSAtom name, uint32_t attributes, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    ASSERT(Structure_get(vm, s, name, NULL) == invalidOffset);
    PropertyTable *table = beginChange(vm, s, shouldPin);
    noteAttributes(s, attributes);
    noteAccessor(vm, s, name, attributes);
    if (JSAtom_isSymbol(vm, name))
        setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    const CommonIdentifiers *names = VM_propertyNames(vm);
    if (name == names->underscoreProto)
        setBits(s, Structure_hasUnderscoreProtoPropertyExcludingOriginalProto, true);
    else if (name == names->then)
        setBits(s, Structure_hasSpecialProperties, true);
    PropertyOffset offset = PropertyTable_nextOffset(table, s->inlineCapacity), maxOffset = Structure_maxOffset(s);
    s->propertyHash ^= JSAtom_hash(name);
    s->seenProperties |= JSAtom_hash(name);
    PropertyTable_add(vm, table, (PropertyTableEntry){ name, offset, (uint8_t)attributes });
    endChange(vm, s, offset, offset > maxOffset ? offset : maxOffset, func, opaque_);
    return offset;
}

static PropertyOffset removeProperty(VM *vm, Structure *s, JSAtom name, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    PropertyTable *table = beginChange(vm, s, shouldPin);
    PropertyOffset offset = PropertyTable_take(vm, table, name);
    if (offset == invalidOffset) {
        unlockForMutation(vm, s);
        return invalidOffset;
    }
    s->propertyHash ^= JSAtom_hash(name);
    setBits(s, Structure_isQuickPropertyAccessAllowedForEnumeration, false);
    PropertyTable_addDeletedOffset(table, offset);
    endChange(vm, s, offset, Structure_maxOffset(s), func, opaque_);
    return offset;
}

static PropertyOffset attributeChange(VM *vm, Structure *s, JSAtom name, uint32_t attributes, bool shouldPin, StructureChangeFunc *func, void *opaque_)
{
    PropertyTable *table = beginChange(vm, s, shouldPin);
    PropertyOffset offset = PropertyTable_updateAttributeIfExists(table, name, (uint8_t)attributes);
    if (offset == invalidOffset) {
        unlockForMutation(vm, s);
        return invalidOffset;
    }
    noteAttributes(s, attributes);
    noteAccessor(vm, s, name, attributes);
    endChange(vm, s, offset, Structure_maxOffset(s), func, opaque_);
    return offset;
}

PropertyOffset Structure_addPropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_)
{
    return Structure_add(vm, s, name, attributes, true, func, opaque_);
}

PropertyOffset Structure_removePropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, StructureChangeFunc *func, void *opaque_)
{
    ASSERT(Structure_isUncacheableDictionary(s) && Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable));
    return removeProperty(vm, s, name, true, func, opaque_);
}

PropertyOffset Structure_attributeChangeWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_)
{
    return attributeChange(vm, s, name, attributes, true, func, opaque_);
}

static bool transitionCountHasOverflowed(const Structure *s)
{
    int32_t count = 0;
    for (s = Structure_previousID(s); s; s = Structure_previousID(s)) {
        if (++count > maxTransitionLength)
            return true;
    }
    return false;
}

static bool shouldDoCacheableDictionaryTransitionForAdd(const Structure *s, PutContext context)
{
    int32_t count = transitionCountEstimate(s);
    bool goesOn = Structure_hasAnyOfBitFieldFlags(s, Structure_grewPastTransitionLimitThroughPutById) && s->keyedAddsPastTransitionLimit < UINT8_MAX
        && 4 * (int32_t)s->keyedAddsPastTransitionLimit < count;
    return count > (context == PutContext_PutById || goesOn ? maxTransitionLengthForNonEvalPutById : maxTransitionLength);
}

static bool shouldDoCacheableDictionaryTransitionForRemoveAndAttributeChange(const Structure *s)
{
    return transitionCountEstimate(s) > maxTransitionLengthForRemove || transitionCountHasOverflowed(s);
}

static Structure *toDictionaryTransition(VM *vm, Structure *s, DictionaryKind kind, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isUncacheableDictionary(s));
    Heap_incrementDeferralDepth(vm);
    Structure *transition = createFromPrevious(vm, s, 0, deferred);
    pinLocked(vm, transition, copyPropertyTableForPinning(vm, s));
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    setBitField(transition, 0, Structure_dictionaryKindMask, kind);
    setBits(transition, Structure_hasBeenDictionary, true);
    storeStoreFence();
    checkOffsetConsistency(transition);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

Structure *Structure_toCacheableDictionaryTransition(VM *vm, Structure *s, DeferredWatchpointFire *deferred) { return toDictionaryTransition(vm, s, CachedDictionaryKind, deferred); }
Structure *Structure_toUncacheableDictionaryTransition(VM *vm, Structure *s, DeferredWatchpointFire *deferred) { return toDictionaryTransition(vm, s, UncachedDictionaryKind, deferred); }

static Structure *findPropertyTransition(const Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, PropertyOffset *offset)
{
    *offset = invalidOffset;
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        return NULL;
    Structure *existing = getTransition(s, name, attributes, kind);
    if (existing)
        *offset = Structure_transitionOffset(existing);
    return existing;
}

static Structure *findPropertyTransitionConcurrently(Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, PropertyOffset *offset)
{
    Lock_lock(&s->lock);
    Structure *existing = findPropertyTransition(s, name, attributes, kind, offset);
    Lock_unlock(&s->lock);
    return existing;
}

Structure *Structure_addPropertyTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset)
{
    return findPropertyTransitionConcurrently(s, name, attributes, PropertyAddition, offset);
}

Structure *Structure_removePropertyTransitionFromExistingStructureConcurrently(Structure *s, JSAtom name, PropertyOffset *offset)
{
    return findPropertyTransitionConcurrently(s, name, 0, PropertyDeletion, offset);
}

Structure *Structure_attributeChangeTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset)
{
    return findPropertyTransitionConcurrently(s, name, attributes, PropertyAttributeChange, offset);
}

static Structure *beginPropertyTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, TransitionKind kind, DeferredWatchpointFire *deferred)
{
    Structure *transition = createFromPrevious(vm, s, 0, deferred);
    setCell(vm, &transition->cachedPrototypeChain, &transition->cell, __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE));
    Lock_lock(&transition->lock);
    setBits(transition, Structure_protectPropertyTableWhileTransitioning, true);
    Lock_unlock(&transition->lock);
    setIndexingModeIncludingHistory(transition, Structure_indexingModeIncludingHistory(s) & ~CopyOnWrite);
    setTransitionPropertyName(vm, transition, name);
    transition->transitionPropertyAttributes = (uint8_t)attributes;
    setTransitionKind(transition, kind);
    setPropertyTable(vm, transition, takePropertyTableOrCloneIfPinned(vm, s));
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    return transition;
}

static void endPropertyTransition(VM *vm, Structure *s, Structure *transition, PropertyOffset offset)
{
    setTransitionOffset(vm, transition, offset);
    storeStoreFence();
    setBits(transition, Structure_protectPropertyTableWhileTransitioning, false);
    if (!Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        addTransitionLocked(vm, s, transition);
    checkOffsetConsistency(transition);
    checkOffsetConsistency(s);
}

Structure *Structure_addPropertyTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset, PutContext context, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isDictionary(s) && Structure_isObject(s));
    Structure *existing = findPropertyTransition(s, name, attributes, PropertyAddition, offset);
    if (existing)
        return existing;
    if (shouldDoCacheableDictionaryTransitionForAdd(s, context)) {
        Structure *transition = Structure_toCacheableDictionaryTransition(vm, s, deferred);
        *offset = Structure_add(vm, transition, name, attributes, false, NULL, NULL);
        return transition;
    }
    Structure *transition = beginPropertyTransition(vm, s, name, attributes, PropertyAddition, deferred);
    if (transitionCountEstimate(s) >= maxTransitionLength) {
        if (context == PutContext_PutById)
            setBits(transition, Structure_grewPastTransitionLimitThroughPutById, true);
        else if (Structure_hasAnyOfBitFieldFlags(s, Structure_grewPastTransitionLimitThroughPutById))
            transition->keyedAddsPastTransitionLimit++;
    }
    *offset = Structure_add(vm, transition, name, attributes, false, NULL, NULL);
    endPropertyTransition(vm, s, transition, *offset);
    return transition;
}

Structure *Structure_removePropertyTransition(VM *vm, Structure *s, JSAtom name, PropertyOffset *offset, DeferredWatchpointFire *deferred)
{
    ASSERT(!Structure_isUncacheableDictionary(s) && Structure_isObject(s));
    Structure *existing = findPropertyTransition(s, name, 0, PropertyDeletion, offset);
    if (existing)
        return existing;
    if (shouldDoCacheableDictionaryTransitionForRemoveAndAttributeChange(s)) {
        Structure *transition = Structure_toUncacheableDictionaryTransition(vm, s, deferred);
        *offset = removeProperty(vm, transition, name, false, NULL, NULL);
        return transition;
    }
    Structure *transition = beginPropertyTransition(vm, s, name, 0, PropertyDeletion, deferred);
    *offset = removeProperty(vm, transition, name, false, NULL, NULL);
    ASSERT(*offset != invalidOffset);
    endPropertyTransition(vm, s, transition, *offset);
    return transition;
}

Structure *Structure_attributeChangeTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, DeferredWatchpointFire *deferred)
{
    if (Structure_isUncacheableDictionary(s)) {
        attributeChange(vm, s, name, attributes, true, NULL, NULL);
        return s;
    }
    PropertyOffset offset;
    Structure *existing = findPropertyTransition(s, name, attributes, PropertyAttributeChange, &offset);
    if (existing)
        return existing;
    if (shouldDoCacheableDictionaryTransitionForRemoveAndAttributeChange(s)) {
        Structure *transition = Structure_toUncacheableDictionaryTransition(vm, s, deferred);
        attributeChange(vm, transition, name, attributes, false, NULL, NULL);
        return transition;
    }
    Structure *transition = beginPropertyTransition(vm, s, name, attributes, PropertyAttributeChange, deferred);
    offset = attributeChange(vm, transition, name, attributes, false, NULL, NULL);
    endPropertyTransition(vm, s, transition, offset);
    return transition;
}

Structure *Structure_changePrototypeTransition(VM *vm, Structure *s, JSValue prototype, DeferredWatchpointFire *deferred)
{
    ASSERT(isValidPrototype(prototype));
    bool shouldChain = !Structure_hasPolyProto(s) && Structure_type(s) != GlobalObjectType && !Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary);
    if (shouldChain) {
        Structure *existing = getTransition(s, prototype == ValueNull ? 0 : prototype, 0, ChangePrototype);
        if (existing)
            return existing;
    }
    Heap_incrementDeferralDepth(vm);
    Structure *transition = createFromPrevious(vm, s, 0, deferred);
    PropertyTable *table = copyPropertyTableForPinning(vm, s);
    if (shouldChain) {
        Lock_lock(&transition->lock);
        pinForCaching(vm, transition, table);
        Lock_unlock(&transition->lock);
    } else
        pinLocked(vm, transition, table);
    WriteBarrier_setSlot(vm, &transition->prototype, &transition->cell, prototype);
    setTransitionKind(transition, ChangePrototype);
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    if (shouldChain)
        addTransitionLocked(vm, s, transition);
    storeStoreFence();
    checkOffsetConsistency(transition);
    checkOffsetConsistency(s);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

static uint8_t newIndexingType(uint8_t old, TransitionKind kind)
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

static bool changesIndexingType(TransitionKind kind) { return kind >= AllocateUndecided && kind <= AddIndexedAccessors; }

static bool canFreezeToCopyOnWrite(const Structure *s)
{
    uint8_t type = Structure_indexingModeIncludingHistory(s);
    return type & IsArray && !(type & MayHaveIndexedAccessors) && Structure_maxOffset(s) == invalidOffset && !hasAnyArrayStorage(type);
}

static uint8_t copyOnWriteIndexingModeForFrozenArray(uint8_t type)
{
    uint8_t shape = type & IndexingShapeMask;
    if (shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape)
        return type | CopyOnWrite;
    return (type & ~IndexingShapeAndWritabilityMask) | CopyOnWrite | ContiguousShape;
}

static Structure *tryOriginalArrayStructure(const Structure *s, TransitionKind kind)
{
    if (!changesIndexingType(kind) || !s->realm || !JSGlobalObject_isOriginalArrayStructure(s->realm, s))
        return NULL;
    uint8_t mode = newIndexingType(Structure_indexingModeIncludingHistory(s), kind);
    Structure *result = JSGlobalObject_originalArrayStructureForIndexingType(s->realm, mode);
    return Structure_indexingModeIncludingHistory(result) == mode ? result : NULL;
}

Structure *Structure_nonPropertyTransition(VM *vm, Structure *s, TransitionKind kind, DeferredWatchpointFire *deferred)
{
    RELEASE_ASSERT(kind >= AllocateUndecided && kind <= BecomePrototype);
    Structure *original = tryOriginalArrayStructure(s, kind);
    if (original) {
        didTransitionFromThisStructureWithoutFiringWatchpoint(s);
        fireStructureTransitionWatchpoint(vm, s, deferred);
        return original;
    }
    uint8_t mode = newIndexingType(Structure_indexingModeIncludingHistory(s), kind);
    if (kind == Freeze && canFreezeToCopyOnWrite(s))
        mode = copyOnWriteIndexingModeForFrozenArray(mode);
    if (!Structure_isDictionary(s)) {
        Structure *existing = getTransition(s, 0, 0, kind);
        if (existing)
            return existing;
    }
    Heap_incrementDeferralDepth(vm);
    Structure *transition = createFromPrevious(vm, s, 0, deferred);
    setTransitionKind(transition, kind);
    setIndexingModeIncludingHistory(transition, mode);
    const uint32_t wholesale = Structure_hasNonEnumerableProperties | Structure_hasNonConfigurableProperties | Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties;
    if (changesIndexingType(kind) && hasAnyArrayStorage(mode))
        setBits(transition, wholesale, true);
    if (kind == PreventExtensions || kind == Seal || kind == Freeze)
        setBits(transition, Structure_didPreventExtensions, true);
    if (kind == BecomePrototype) {
        setBits(transition, Structure_mayBePrototype, true);
        setBits(transition, Structure_hasBeenFlattenedBefore, false);
    }
    if (kind == Seal || kind == Freeze) {
        PropertyTable *table = copyPropertyTableForPinning(vm, s);
        Lock_lock(&transition->lock);
        pinForCaching(vm, transition, table);
        Lock_unlock(&transition->lock);
        Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
        if (kind == Seal)
            PropertyTable_seal(vm, table);
        else
            PropertyTable_freeze(vm, table);
        setBits(transition, wholesale, true);
        if (kind == Freeze && !PropertyTable_isEmpty(table))
            setBits(transition, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto, true);
    } else {
        setPropertyTable(vm, transition, takePropertyTableOrCloneIfPinned(vm, s));
        Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    }
    if (Structure_isDictionary(s))
        pinLocked(vm, transition, ensurePropertyTable(vm, transition));
    else if (!Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        addTransitionLocked(vm, s, transition);
    storeStoreFence();
    checkOffsetConsistency(transition);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return transition;
}

Structure *Structure_nonPropertyTransitionConcurrently(Structure *s, TransitionKind kind)
{
    Structure *original = tryOriginalArrayStructure(s, kind);
    if (original)
        return original;
    Lock_lock(&s->lock);
    Structure *existing = Structure_isDictionary(s) ? NULL : getTransition(s, 0, 0, kind);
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
    return findPropertyTransitionConcurrently(s, brand, 0, SetBrand, &offset);
}

Structure *Structure_setBrandTransition(VM *vm, Structure *s, JSAtom brand, DeferredWatchpointFire *deferred)
{
    PropertyOffset offset;
    Structure *existing = findPropertyTransition(s, brand, 0, SetBrand, &offset);
    if (existing)
        return existing;
    Heap_incrementDeferralDepth(vm);
    Structure *transition = createFromPrevious(vm, s, brand, deferred);
    setTransitionKind(transition, SetBrand);
    setCell(vm, &transition->cachedPrototypeChain, &transition->cell, __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE));
    setTransitionPropertyName(vm, transition, brand);
    setPropertyTable(vm, transition, takePropertyTableOrCloneIfPinned(vm, s));
    Structure_setMaxOffset(vm, transition, Structure_maxOffset(s));
    if (Structure_isDictionary(s))
        pinLocked(vm, transition, ensurePropertyTable(vm, transition));
    else if (!Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenDictionary))
        addTransitionLocked(vm, s, transition);
    storeStoreFence();
    checkOffsetConsistency(transition);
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
    return isTypedView(Structure_type(s)) && ((const JSArrayBufferView *)cell)->mode & isWastefulTypedArrayMode;
}

Structure *Structure_flattenDictionaryStructure(VM *vm, Structure *s, JSObject *object)
{
    ASSERT(Structure_isDictionary(s) && JSCell_structure(&object->cell) == s);
    checkOffsetConsistency(s);
    Heap_incrementDeferralDepth(vm);
    PropertyTable *table = propertyTableLocked(s);
    uint32_t before = Structure_outOfLineCapacity(Structure_maxOffset(s)), after = before, count = 0;
    bool uncacheable = Structure_isUncacheableDictionary(s);
    PropertyOffset maxOffset = Structure_maxOffset(s);
    if (uncacheable) {
        count = PropertyTable_size(table);
        after = Structure_outOfLineCapacity(count ? offsetForPropertyNumber(count - 1, s->inlineCapacity) : invalidOffset);
    }
    bool shrinks = before != after;
    if (shrinks)
        JSCell_lock(&object->cell);
    Lock_lock(&s->lock);
    __atomic_store_n(&object->cell.structureID, StructureID_nuke(StructureID_encode(s)), __ATOMIC_RELAXED);
    storeStoreFence();
    if (uncacheable) {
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
    checkOffsetConsistencyLocked(s);
    storeStoreFence();
    setBitField(s, 0, Structure_dictionaryKindMask, NoneDictionaryKind);
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenFlattenedBefore) && Structure_prototypeReflattenCount(s) < 3)
        setBitField(s, Structure_prototypeReflattenCountShift, 3, Structure_prototypeReflattenCount(s) + 1);
    setBits(s, Structure_hasBeenFlattenedBefore, true);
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

static ReplacementWatchpointSets *newReplacementSets(uint32_t size)
{
    ReplacementWatchpointSets *sets = fastZeroedMalloc(sizeof *sets + size * sizeof sets->places[0]);
    sets->mask = size - 1;
    return sets;
}

static uint32_t placeOfOffset(const ReplacementWatchpointSets *sets, PropertyOffset offset)
{
    uint32_t i = JSAtom_hash((uint32_t)offset + 1) & sets->mask;
    while (sets->places[i].set && sets->places[i].offset != offset)
        i = (i + 1) & sets->mask;
    return i;
}

static void addReplacementSet(ReplacementWatchpointSets *sets, PropertyOffset offset, WatchpointSet *set)
{
    uint32_t i = placeOfOffset(sets, offset);
    sets->places[i].offset = offset;
    sets->places[i].set = set;
    sets->size++;
}

WatchpointSet *Structure_propertyReplacementWatchpointSet(Structure *s, PropertyOffset offset)
{
    Lock_lock(&s->lock);
    StructureRareData *rareData = Structure_tryRareData(s);
    ReplacementWatchpointSets *sets = rareData ? rareData->replacementWatchpointSets : NULL;
    WatchpointSet *result = sets ? sets->places[placeOfOffset(sets, offset)].set : NULL;
    Lock_unlock(&s->lock);
    return result;
}

WatchpointSet *Structure_ensurePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset)
{
    ASSERT(!Structure_isUncacheableDictionary(s));
    if (offset == invalidOffset)
        return NULL;
    StructureRareData *rareData = Structure_ensureRareData(vm, s);
    Lock_lock(&s->lock);
    ReplacementWatchpointSets *sets = rareData->replacementWatchpointSets;
    if (!sets)
        sets = rareData->replacementWatchpointSets = newReplacementSets(4);
    WatchpointSet *set = sets->places[placeOfOffset(sets, offset)].set;
    if (!set) {
        if ((sets->size + 1) * 2 > sets->mask + 1) {
            ReplacementWatchpointSets *grown = newReplacementSets((sets->mask + 1) * 2);
            for (uint32_t i = 0; i <= sets->mask; i++) {
                if (sets->places[i].set)
                    addReplacementSet(grown, sets->places[i].offset, sets->places[i].set);
            }
            free(sets);
            rareData->replacementWatchpointSets = sets = grown;
        }
        set = WatchpointSet_create(IsWatched);
        addReplacementSet(sets, offset, set);
        rareData->activeReplacementWatchpointSet++;
        setBits(s, Structure_isWatchingReplacement, true);
    }
    Lock_unlock(&s->lock);
    return set;
}

WatchpointSet *Structure_firePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset, const char *reason)
{
    WatchpointSet *set = Structure_propertyReplacementWatchpointSet(s, offset);
    if (set && WatchpointSet_state(set) == IsWatched) {
        StructureRareData *rareData = Structure_tryRareData(s);
        WatchpointSet_fireAll(vm, set, &(FireDetail){ reason, s, false, NULL });
        if (!--rareData->activeReplacementWatchpointSet)
            setBits(s, Structure_isWatchingReplacement, false);
    }
    return set;
}

void Structure_startWatchingInternalPropertiesIfNecessary(VM *vm, Structure *s)
{
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_didWatchInternalProperties))
        return;
    if (!Structure_isUncacheableDictionary(s)) {
        const CommonIdentifiers *names = VM_propertyNames(vm);
        Structure_ensurePropertyReplacementWatchpointSet(vm, s, Structure_get(vm, s, names->toString, NULL));
        Structure_ensurePropertyReplacementWatchpointSet(vm, s, Structure_get(vm, s, names->valueOf, NULL));
    }
    setBits(s, Structure_didWatchInternalProperties, true);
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

static JSObject *storedPrototypeObject(const Structure *s, const JSObject *object)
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
    JSObject *prototype = Structure_hasPolyProto(s) ? NULL : storedPrototypeObject(s, NULL);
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

static bool collectProperty(void *opaque_, const PropertyTableEntry *entry)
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

static void endCollectedProperties(CollectedProperties *p)
{
    if (p->data != p->inlineData)
        free(p->data);
}

static bool haveSameBrands(const Structure *a, const Structure *b)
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

static bool haveSameProperties(const Structure *a, const Structure *b)
{
    CollectedProperties aProps, bProps;
    aProps.data = aProps.inlineData;
    aProps.size = 0;
    aProps.capacity = 16;
    bProps.data = bProps.inlineData;
    bProps.size = 0;
    bProps.capacity = 16;
    Structure_forEachPropertyConcurrently((Structure *)a, collectProperty, &aProps);
    Structure_forEachPropertyConcurrently((Structure *)b, collectProperty, &bProps);
    bool same = aProps.size == bProps.size;
    for (uint32_t i = 0; same && i < aProps.size; i++) {
        if (aProps.data[i].key != bProps.data[i].key || aProps.data[i].offset != bProps.data[i].offset || aProps.data[i].attributes != bProps.data[i].attributes)
            same = false;
    }
    endCollectedProperties(&aProps);
    endCollectedProperties(&bProps);
    return same;
}

static bool haveSameLayout(const Structure *a, const Structure *b)
{
    if (a == b)
        return true;
    if (a->propertyHash != b->propertyHash || a->typeInfoBlob != b->typeInfoBlob || a->outOfLineTypeFlags != b->outOfLineTypeFlags
        || a->inlineCapacity != b->inlineCapacity || Structure_maxOffset(a) != Structure_maxOffset(b) || a->classInfo != b->classInfo
        || Structure_dictionaryKind(a) != Structure_dictionaryKind(b) || Structure_isStructureExtensible(a) != Structure_isStructureExtensible(b)
        || Structure_hasPolyProto(a) != Structure_hasPolyProto(b) || !haveSameBrands(a, b))
        return false;
    return haveSameProperties(a, b);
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
    if (!haveSameLayout(a, b))
        return false;
    JSObject *aObject = storedPrototypeObject(a, NULL), *bObject = storedPrototypeObject(b, NULL);
    while (aObject && bObject) {
        a = JSCell_structure(&aObject->cell);
        b = JSCell_structure(&bObject->cell);
        if (!haveSameLayout(a, b))
            return false;
        aObject = storedPrototypeObject(a, aObject);
        bObject = storedPrototypeObject(b, bObject);
    }
    return !aObject && !bObject;
}

static bool chainIsValid(const Structure *s, const StructureChain *chain, const JSObject *base)
{
    if (!chain)
        return false;
    const StructureID *cached = chain->vector;
    JSObject *object = storedPrototypeObject(s, base);
    for (; *cached && object; cached++) {
        if (object->cell.structureID != *cached)
            return false;
        object = storedPrototypeObject(JSCell_structure(&object->cell), object);
    }
    return !object && !*cached;
}

StructureChain *Structure_prototypeChain(VM *vm, Structure *s, JSObject *base)
{
    ASSERT(JSCell_structure(&base->cell) == s);
    StructureChain *existing = __atomic_load_n(&s->cachedPrototypeChain, __ATOMIC_ACQUIRE);
    if (chainIsValid(s, existing, base))
        return existing;
    setCell(vm, &s->cachedPrototypeChain, &s->cell, NULL);
    StructureRareData *rareData = Structure_tryRareData(s);
    if (rareData)
        __atomic_store_n(&rareData->cachedPropertyNameEnumeratorAndFlag, 0, __ATOMIC_RELEASE);
    size_t size = 1;
    for (JSObject *o = storedPrototypeObject(s, base); o; o = storedPrototypeObject(JSCell_structure(&o->cell), o))
        size++;
    StructureID *vector = Heap_allocate(vm, size * sizeof *vector, (CellAttributes){ false, HeapCell_Auxiliary }, AllocationFailureMode_Assert);
    memset(vector, 0, size * sizeof *vector);
    StructureChain *chain = Heap_allocate(vm, sizeof *chain, (CellAttributes){ false, HeapCell_JSCell }, AllocationFailureMode_Assert);
    initializeCell(&chain->cell, VM_structures(vm)->structureChainStructure);
    chain->vector = vector;
    size_t i = 0;
    for (JSObject *o = storedPrototypeObject(s, base); o; o = storedPrototypeObject(JSCell_structure(&o->cell), o))
        vector[i++] = o->cell.structureID;
    Heap_writeBarrierOwner(vm, &chain->cell);
    JSCell_finishCreation(vm, chain);
    setCell(vm, &s->cachedPrototypeChain, &s->cell, chain);
    return chain;
}

static void visitStructure(JSCell *cell, SlotVisitor *v)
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
    PropertyTable *table = propertyTableOrNull(s);
    if (table && Structure_hasAnyOfBitFieldFlags(s, Structure_isPinnedPropertyTable | Structure_protectPropertyTableWhileTransitioning))
        SlotVisitor_appendCell(v, table);
    else if (table)
        __atomic_store_n(&s->propertyTableUnsafe, NULL, __ATOMIC_RELAXED);
    if (Structure_isBrandedStructure(s) && ((BrandedStructure *)s)->parentBrand)
        SlotVisitor_appendCell(v, StructureID_decode(((BrandedStructure *)s)->parentBrand));
    if (SlotVisitor_collectionScope(v) != CollectionScope_Full && trySingleTransition(s))
        SlotVisitor_appendCell(v, trySingleTransition(s));
    Lock_unlock(&s->lock);
}

void Structure_destroy(VM *vm, JSCell *cell)
{
    Structure *s = (Structure *)cell;
    setTransitionPropertyName(vm, s, 0);
    if (Structure_isBrandedStructure(s))
        JS_FreeAtomRT(vm, ((BrandedStructure *)s)->brand);
    clearTransitionTable(vm, s);
    destroyInlineWatchpointSet(&s->transitionWatchpointSet);
}

void Structure_reconcileWeakReferencesAtGCEnd(VM *vm, Structure *s)
{
    (void)vm;
    Structure *transition = trySingleTransition(s);
    if (transition && !Heap_isMarked(transition))
        s->transitionTable = usingSingleSlotFlag;
}

static void visitRareData(JSCell *cell, SlotVisitor *v)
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

static void visitChain(JSCell *cell, SlotVisitor *v)
{
    StructureChain *chain = (StructureChain *)cell;
    SlotVisitor_markAuxiliary(v, chain->vector);
    for (const StructureID *id = chain->vector; *id; id++)
        SlotVisitor_appendCell(v, StructureID_decode(*id));
}

const ClassInfo Structure_info = {
    .className = "Structure", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(Structure), .methodTable = { .visitChildren = visitStructure, .destroy = Structure_destroy },
};
const ClassInfo StructureRareData_info = {
    .className = "StructureRareData", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(StructureRareData), .methodTable = { .visitChildren = visitRareData, .destroy = StructureRareData_destroy },
};
const ClassInfo StructureChain_info = {
    .className = "StructureChain", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(StructureChain), .methodTable = { .visitChildren = visitChain },
};

static void reconcileStructuresIfFull(VM *vm, CollectionScope scope)
{
    if (scope == CollectionScope_Full)
        Heap_forEachMarkedStructure(vm, Structure_reconcileWeakReferencesAtGCEnd);
}

static void registerPasses(void)
{
    Heap_registerEndOfCollectionPass(End_structuresIfFull, reconcileStructuresIfFull);
    if (StructureRareData_reconcileWeakReferencesAtGCEnd)
        Heap_registerEndOfCollectionPass(End_structureRareData, StructureRareData_reconcileWeakReferencesAtGCEnd);
}
void VMStructures_initialize(VM *vm)
{
    registerPasses();
    Heap_incrementDeferralDepth(vm);
    VMStructures *structures = VM_structures(vm);
    ASSERT(!structures->structureStructure);
    Structure *s = allocateStructure(vm, sizeof *s);
    initializeStructure(vm, s, NULL, ValueNull, (TypeInfo){ StructureType, StructureIsImmortal }, &Structure_info, 0, 0);
    initializeCell(&s->cell, s);
    structures->structureStructure = JSCell_finishCreation(vm, s);
    const TypeInfo cell = { CellType, StructureIsImmortal };
    structures->propertyTableStructure = Structure_create(vm, NULL, ValueNull, cell, &PropertyTable_info, 0, 0);
    structures->structureRareDataStructure = Structure_create(vm, NULL, ValueNull, cell, &StructureRareData_info, 0, 0);
    structures->structureChainStructure = Structure_create(vm, NULL, ValueNull, cell, &StructureChain_info, 0, 0);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}
