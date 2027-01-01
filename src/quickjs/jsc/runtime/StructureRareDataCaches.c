/// See StructureRareDataCaches.h (after runtime/StructureRareData.{h,cpp}, StructureRareDataInlines.h, CachedSpecialPropertyAdaptiveStructureWatchpoint.{h,cpp}, two-clause BSD; JSObject.* and ObjectConstructor.* are LGPL and were not read).
#include "StructureRareDataCaches.h"
#include "StructureInternals.h"
#include "JSGlobalObjectWatch.h"
#include "JSObjectElements.h"
#include "frame.h"
#undef ASSERT
#undef RELEASE_ASSERT
#define RELEASE_ASSERT(x) ((x) ? (void)0 : abort())

/// Of JSPropertyNameEnumerator.h.
bool Structure_canCacheOwnPropertyNames(const Structure *s);
/// Of the marking: dead by the last marking and not swept yet.
bool HeapCell_isPendingDestruction(const void *cell);

typedef struct CachedSpecialPropertyAdaptiveStructureWatchpoint { Watchpoint base; StructureRareData *structureRareData; ObjectPropertyCondition key; } CachedSpecialPropertyAdaptiveStructureWatchpoint;
typedef struct CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint { AdaptiveInferredPropertyValueWatchpointBase base; StructureRareData *structureRareData; } CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint;
typedef struct MissWatchpoints { uint32_t count; CachedSpecialPropertyAdaptiveStructureWatchpoint watchpoints[]; } MissWatchpoints;

static const JSValue StructureRareDataCaches_gaveUp = (JSValue)(uintptr_t)1;
static JSCellButterfly *const StructureRareDataCaches_askedOnce = (JSCellButterfly *)(uintptr_t)1;

static JSAtom StructureRareDataCaches_nameOfKey(VM *vm, CachedSpecialPropertyKey key)
{
    const CommonIdentifiers *names = VM_propertyNames(vm);
    switch (key) {
    case ToStringTag: return names->toStringTagSymbol;
    case ToStringProperty: return names->toString;
    case ValueOf: return names->valueOf;
    case ToPrimitive: return names->toPrimitiveSymbol;
    case ToJSON: return names->toJSON;
    case numberOfCachedSpecialPropertyKeys: break;
    }
    abort();
}
CachedSpecialPropertyKey CachedSpecialPropertyKey_of(VM *vm, JSAtom name)
{
    CachedSpecialPropertyKey key = ToStringTag;
    while (key < numberOfCachedSpecialPropertyKeys && StructureRareDataCaches_nameOfKey(vm, key) != name)
        key++;
    return key;
}

JSValue Structure_cachedSpecialProperty(const Structure *s, CachedSpecialPropertyKey key)
{
    const StructureRareData *r = Structure_tryRareData(s);
    const SpecialPropertyCache *cache = r ? r->specialPropertyCache : NULL;
    return cache && cache->cache[key].value != StructureRareDataCaches_gaveUp ? cache->cache[key].value : ValueEmpty;
}
static SpecialPropertyCacheEntry *StructureRareDataCaches_ensureEntry(StructureRareData *r, CachedSpecialPropertyKey key)
{
    if (!r->specialPropertyCache) {
        SpecialPropertyCache *cache = fastZeroedMalloc(sizeof *cache);
        for (uint32_t i = 0; i < numberOfCachedSpecialPropertyKeys; i++)
            cache->cache[i].value = ValueEmpty;
        __atomic_store_n(&r->specialPropertyCache, cache, __ATOMIC_RELEASE);
    }
    return &r->specialPropertyCache->cache[key];
}
static void StructureRareDataCaches_giveUp(StructureRareData *r, CachedSpecialPropertyKey key)
{
    r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    __atomic_store_n(&StructureRareDataCaches_ensureEntry(r, key)->value, StructureRareDataCaches_gaveUp, __ATOMIC_RELAXED);
}

static void StructureRareDataCaches_destroyWatchpoints(SpecialPropertyCacheEntry *e)
{
    MissWatchpoints *misses = e->missWatchpoints;
    CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *equivalence = e->equivalenceWatchpoint;
    e->missWatchpoints = e->equivalenceWatchpoint = NULL;
    for (uint32_t i = 0; misses && i < misses->count; i++)
        Watchpoint_destroy(&misses->watchpoints[i].base);
    free(misses);
    if (equivalence)
        AdaptiveInferredPropertyValueWatchpointBase_destroy(&equivalence->base);
    free(equivalence);
}
static void StructureRareDataCaches_clearCachedSpecialProperty(StructureRareData *r, CachedSpecialPropertyKey key)
{
    if (key != ToJSON)
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    if (!r->specialPropertyCache)
        return;
    SpecialPropertyCacheEntry *e = &r->specialPropertyCache->cache[key];
    StructureRareDataCaches_destroyWatchpoints(e);
    if (e->value != StructureRareDataCaches_gaveUp)
        __atomic_store_n(&e->value, ValueEmpty, __ATOMIC_RELAXED);
}
void StructureRareData_clearSpecialPropertyCache(StructureRareData *r)
{
    for (uint32_t i = 0; i < numberOfCachedSpecialPropertyKeys; i++)
        StructureRareDataCaches_clearCachedSpecialProperty(r, i);
}
void StructureRareData_destroySpecialPropertyCache(StructureRareData *r)
{
    for (uint32_t i = 0; r->specialPropertyCache && i < numberOfCachedSpecialPropertyKeys; i++)
        StructureRareDataCaches_destroyWatchpoints(&r->specialPropertyCache->cache[i]);
    free(r->specialPropertyCache);
    r->specialPropertyCache = NULL;
}

void CachedSpecialPropertyAdaptiveStructureWatchpoint_fireInternal(VM *vm, CachedSpecialPropertyAdaptiveStructureWatchpoint *w, const FireDetail *detail)
{
    (void)detail;
    if (HeapCell_isPendingDestruction(w->structureRareData))
        return;
    if (ObjectPropertyCondition_isWatchable(vm, &w->key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)) {
        ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base);
        return;
    }
    StructureRareDataCaches_clearCachedSpecialProperty(w->structureRareData, CachedSpecialPropertyKey_of(vm, w->key.uid));
}
static bool StructureRareDataCaches_ownerLives(const AdaptiveInferredPropertyValueWatchpointBase *w) { return !HeapCell_isPendingDestruction(((const CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *)w)->structureRareData); }
static void StructureRareDataCaches_valueChanged(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail)
{
    (void)detail;
    StructureRareDataCaches_clearCachedSpecialProperty(((CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *)w)->structureRareData, CachedSpecialPropertyKey_of(vm, w->key.uid));
}
static const AdaptiveInferredPropertyValueWatchpointMethods StructureRareDataCaches_valueMethods = { .handleFire = StructureRareDataCaches_valueChanged, .isValid = StructureRareDataCaches_ownerLives };

/// Each condition as something that can be watched, the Presence as an Equivalence. False: not all can.
static bool StructureRareDataCaches_makeWatchable(VM *vm, ObjectPropertyConditionSet *set, ObjectPropertyCondition *equivalence)
{
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(set); i++) {
        const ObjectPropertyCondition *c = &set->conditions[i];
        if (c->kind == PropertyCondition_Presence) {
            Structure_ensurePropertyReplacementWatchpointSet(vm, JSCell_structure(&c->object->cell), c->offset);
            *equivalence = ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(c);
            c = equivalence;
        }
        if (!ObjectPropertyCondition_isWatchable(vm, c, NULL, PropertyCondition_MakeNoChanges, Concurrency_MainThread))
            return false;
    }
    return true;
}
static void StructureRareDataCaches_install(VM *vm, StructureRareData *r, SpecialPropertyCacheEntry *e, const ObjectPropertyConditionSet *set, const ObjectPropertyCondition *equivalence)
{
    const uint32_t size = ObjectPropertyConditionSet_size(set);
    StructureRareDataCaches_destroyWatchpoints(e);
    MissWatchpoints *misses = size ? fastZeroedMalloc(sizeof *misses + size * sizeof *misses->watchpoints) : NULL;
    e->missWatchpoints = misses;
    for (uint32_t i = 0; i < size; i++) {
        const ObjectPropertyCondition *c = &set->conditions[i];
        if (c->kind == PropertyCondition_Presence) {
            CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *w = fastZeroedMalloc(sizeof *w);
            w->structureRareData = r;
            AdaptiveInferredPropertyValueWatchpointBase_initialize(&w->base, equivalence, &StructureRareDataCaches_valueMethods);
            e->equivalenceWatchpoint = w;
            AdaptiveInferredPropertyValueWatchpointBase_install(vm, &w->base);
        } else {
            RELEASE_ASSERT(!ObjectPropertyCondition_watchingRequiresReplacementWatchpoint(c));
            CachedSpecialPropertyAdaptiveStructureWatchpoint *w = &misses->watchpoints[misses->count++];
            Watchpoint_init(&w->base, Watchpoint_CachedSpecialPropertyAdaptiveStructure);
            w->structureRareData = r;
            w->key = *c;
            ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base);
        }
    }
}
void Structure_cacheSpecialProperty(VM *vm, JSGlobalObject *ctx, Structure *own, JSValue value, CachedSpecialPropertyKey key, const PropertySlot *slot)
{
    const StructureRareData *before = Structure_tryRareData(own);
    if (before && before->specialPropertyCache && before->specialPropertyCache->cache[key].value == StructureRareDataCaches_gaveUp)
        return;
    const bool isValue = slot->propertyType == PropertySlot_Value, isUnset = PropertySlot_isCacheableUnset(slot);
    if (slot->isTaintedByOpaqueObject || (isValue ? !slot->isCacheable || !slot->slotBase || JSCell_structure((const JSCell *)slot->slotBase) == own : !isUnset))
        return;
    const JSAtom uid = StructureRareDataCaches_nameOfKey(vm, key);
    JSObject *base = isValue ? (JSObject *)slot->slotBase : NULL;
    StructureRareData *r = Structure_ensureRareData(vm, own);
    PrototypeChainCachingStatus status;
    if (!Structure_propertyAccessesAreCacheable(own) || (Structure_typeInfo(own).flags & GetOwnPropertySlotIsImpure) || Structure_type(own) == ProxyObjectType || !Structure_propertyAccessesAreCacheableForAbsence(own)
        || !prepareChainForCachingWithStructure(vm, ctx, own, uid, base, &status)) {
        StructureRareDataCaches_giveUp(r, key);
        return;
    }
    Heap_protectCell(vm, &r->cell);
    ObjectPropertyConditionSet *set = isValue ? generateConditionsForPrototypePropertyHit(vm, &r->cell, ctx, own, base, uid) : generateConditionsForPropertyMiss(vm, &r->cell, ctx, own, uid);
    ObjectPropertyCondition equivalence = { 0 };
    if (!ObjectPropertyConditionSet_isValid(set) || (isValue && !ObjectPropertyConditionSet_hasOneSlotBaseCondition(set)) || !StructureRareDataCaches_makeWatchable(vm, set, &equivalence))
        StructureRareDataCaches_giveUp(r, key);
    else {
        SpecialPropertyCacheEntry *e = StructureRareDataCaches_ensureEntry(r, key);
        if (key != ToJSON)
            r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
        StructureRareDataCaches_install(vm, r, e, set, &equivalence);
        __atomic_store_n(&e->value, value, __ATOMIC_RELAXED);
        Heap_writeBarrier(vm, &r->cell, value);
    }
    ObjectPropertyConditionSet_deref(set);
    Heap_unprotectCell(vm, &r->cell);
}
JSValue JSObject_getSpecialProperty(JSGlobalObject *ctx, JSObject *o, CachedSpecialPropertyKey key)
{
    VM *vm = MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm;
    JSValue value = key == ToStringTag ? ValueEmpty : Structure_cachedSpecialProperty(JSCell_structure(&o->cell), key);
    if (value != ValueEmpty)
        return value;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.thisValue = JSValue_fromCell(o);
    const JSAtom uid = StructureRareDataCaches_nameOfKey(vm, key);
    JSObject_getPropertySlot(ctx, o, uid, &slot);
    if (VM_fields(vm)->exception)
        return ValueException;
    value = PropertySlot_getValue(ctx, &slot, uid, JSValue_fromCell(o));
    if (VM_fields(vm)->exception)
        return ValueException;
    if (key != ToStringTag)
        Structure_cacheSpecialProperty(vm, ctx, JSCell_structure(&o->cell), value, key, &slot);
    return value;
}

static void StructureRareDataCaches_clearDeadConditions(VM *vm, StructureRareData *r)
{
    (void)vm;
    for (uint32_t key = 0; r->specialPropertyCache && key < numberOfCachedSpecialPropertyKeys; key++) {
        const SpecialPropertyCacheEntry *e = &r->specialPropertyCache->cache[key];
        const CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *equivalence = e->equivalenceWatchpoint;
        const MissWatchpoints *misses = e->missWatchpoints;
        bool lives = !equivalence || ObjectPropertyCondition_isStillLive(&equivalence->base.key);
        for (uint32_t i = 0; lives && misses && i < misses->count; i++)
            lives = ObjectPropertyCondition_isStillLive(&misses->watchpoints[i].key);
        if (!lives)
            StructureRareDataCaches_clearCachedSpecialProperty(r, (CachedSpecialPropertyKey)key);
    }
}
void StructureRareData_reconcileWeakReferencesAtGCEnd(VM *vm, CollectionScope scope)
{
    (void)scope;
    VMStructures_forEachMarkedRareData(vm, StructureRareDataCaches_clearDeadConditions);
}

JSCell *Structure_defaultToPrimitiveFastAndNonObservable(VM *vm, Structure *s)
{
    (void)vm;
    StructureRareData *r = Structure_type(s) == FinalObjectType && s->realm ? Structure_tryRareData(s) : NULL;
    if (!r || !WatchpointSet_isStillValid(&JSGlobalObject_watchpoints(s->realm)->objectPrototypeChainIsSaneWatchpointSet))
        return NULL;
    if (r->cachedHasDefaultToPrimitiveFastAndNonObservable != TriState_Indeterminate) {
        if (r->cachedHasDefaultToPrimitiveFastAndNonObservable != TriState_True)
            return NULL;
        const JSValue cached = Structure_cachedSpecialProperty(s, ToStringTag);
        return JSValue_isCell(cached) ? JSValue_asCell(cached) : NULL;
    }
    const RealmIntrinsics *in = JSGlobalObject_intrinsics(s->realm);
    const JSValue toPrimitive = Structure_cachedSpecialProperty(s, ToPrimitive), valueOf = Structure_cachedSpecialProperty(s, ValueOf);
    const JSValue toString = Structure_cachedSpecialProperty(s, ToStringProperty), text = Structure_cachedSpecialProperty(s, ToStringTag);
    const SpecialPropertyCacheEntry *tagEntry = r->specialPropertyCache ? &r->specialPropertyCache->cache[ToStringTag] : NULL;
    const bool hasInheritedCustomToStringTag = text != ValueEmpty && tagEntry && tagEntry->equivalenceWatchpoint != NULL;
    if ((toPrimitive != ValueEmpty && toPrimitive != ValueUndefined) || (valueOf != ValueEmpty && valueOf != JSValue_fromCell(in->objectProtoValueOfFunction))
        || (toString != ValueEmpty && toString != JSValue_fromCell(in->objectProtoToStringFunction)) || hasInheritedCustomToStringTag) {
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_False;
        return NULL;
    }
    if (toPrimitive != ValueEmpty && valueOf != ValueEmpty && toString != ValueEmpty && JSValue_isCell(text)) {
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_True;
        return JSValue_asCell(text);
    }
    return NULL;
}

JSCellButterfly *Structure_cachedPropertyNames(const Structure *s, CachedPropertyNamesKind kind)
{
    const StructureRareData *r = Structure_tryRareData(s);
    JSCellButterfly *names = r ? __atomic_load_n(&r->cachedPropertyNames[kind], __ATOMIC_ACQUIRE) : NULL;
    return names == StructureRareDataCaches_askedOnce ? NULL : names;
}
void JSObject_noteOwnPropertyNames(VM *vm, JSObject *o, CachedPropertyNamesKind kind, const JSValue *names, uint32_t count)
{
    Structure *s = JSCell_structure(&o->cell);
    if (!count || !Structure_canCacheOwnPropertyNames(s))
        return;
    StructureRareData *r = Structure_ensureRareData(vm, s);
    Lock_lock(&s->lock);
    JSCellButterfly *existing = __atomic_load_n(&r->cachedPropertyNames[kind], __ATOMIC_ACQUIRE);
    if (!existing) {
        __atomic_store_n(&r->cachedPropertyNames[kind], StructureRareDataCaches_askedOnce, __ATOMIC_RELEASE);
        Lock_unlock(&s->lock);
        return;
    }
    if (existing != StructureRareDataCaches_askedOnce) {
        Lock_unlock(&s->lock);
        return;
    }
    uint64_t epoch = r->cachedPropertyNamesEpoch;
    Lock_unlock(&s->lock);
    JSCellButterfly *kept = JSCellButterfly_tryCreate(vm, names, count);
    if (!kept)
        return;
    Lock_lock(&s->lock);
    bool published = r->cachedPropertyNamesEpoch == epoch
        && __atomic_load_n(&r->cachedPropertyNames[kind], __ATOMIC_ACQUIRE) == StructureRareDataCaches_askedOnce
        && Structure_canCacheOwnPropertyNames(s);
    if (published)
        __atomic_store_n(&r->cachedPropertyNames[kind], kept, __ATOMIC_RELEASE);
    Lock_unlock(&s->lock);
    if (published)
        Heap_writeBarrierOwner(vm, &r->cell);
}
