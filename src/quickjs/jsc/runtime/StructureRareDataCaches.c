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
typedef struct NameKey { JSAtom name; CachedSpecialPropertyKey key; } NameKey;

static const JSValue gaveUp = (JSValue)(uintptr_t)1;
static JSCellButterfly *const askedOnce = (JSCellButterfly *)(uintptr_t)1;

static JSAtom nameOfKey(VM *vm, CachedSpecialPropertyKey key)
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
    while (key < numberOfCachedSpecialPropertyKeys && nameOfKey(vm, key) != name)
        key++;
    return key;
}

JSValue Structure_cachedSpecialProperty(const Structure *s, CachedSpecialPropertyKey key)
{
    const StructureRareData *r = Structure_tryRareData(s);
    const SpecialPropertyCache *cache = r ? r->specialPropertyCache : NULL;
    return cache && cache->cache[key].value != gaveUp ? cache->cache[key].value : ValueEmpty;
}
static SpecialPropertyCacheEntry *ensureEntry(StructureRareData *r, CachedSpecialPropertyKey key)
{
    if (!r->specialPropertyCache) {
        SpecialPropertyCache *cache = fastZeroedMalloc(sizeof *cache);
        for (uint32_t i = 0; i < numberOfCachedSpecialPropertyKeys; i++)
            cache->cache[i].value = ValueEmpty;
        __atomic_store_n(&r->specialPropertyCache, cache, __ATOMIC_RELEASE);
    }
    return &r->specialPropertyCache->cache[key];
}
static void giveUp(StructureRareData *r, CachedSpecialPropertyKey key)
{
    r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    __atomic_store_n(&ensureEntry(r, key)->value, gaveUp, __ATOMIC_RELAXED);
}

static void destroyWatchpoints(SpecialPropertyCacheEntry *e)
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
static void clearCachedSpecialProperty(StructureRareData *r, CachedSpecialPropertyKey key)
{
    if (key != ToJSON)
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_Indeterminate;
    if (!r->specialPropertyCache)
        return;
    SpecialPropertyCacheEntry *e = &r->specialPropertyCache->cache[key];
    destroyWatchpoints(e);
    if (e->value != gaveUp)
        __atomic_store_n(&e->value, ValueEmpty, __ATOMIC_RELAXED);
}
void StructureRareData_destroySpecialPropertyCache(StructureRareData *r)
{
    for (uint32_t i = 0; r->specialPropertyCache && i < numberOfCachedSpecialPropertyKeys; i++)
        destroyWatchpoints(&r->specialPropertyCache->cache[i]);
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
    clearCachedSpecialProperty(w->structureRareData, CachedSpecialPropertyKey_of(vm, w->key.uid));
}
static bool ownerLives(const AdaptiveInferredPropertyValueWatchpointBase *w) { return !HeapCell_isPendingDestruction(((const CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *)w)->structureRareData); }
static void valueChanged(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail)
{
    (void)detail;
    clearCachedSpecialProperty(((CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *)w)->structureRareData, CachedSpecialPropertyKey_of(vm, w->key.uid));
}
static const AdaptiveInferredPropertyValueWatchpointMethods valueMethods = { .handleFire = valueChanged, .isValid = ownerLives };

/// Each condition as something that can be watched, the Presence as an Equivalence. False: not all can.
static bool makeWatchable(VM *vm, ObjectPropertyConditionSet *set, ObjectPropertyCondition *equivalence)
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
static void install(VM *vm, StructureRareData *r, SpecialPropertyCacheEntry *e, const ObjectPropertyConditionSet *set, const ObjectPropertyCondition *equivalence)
{
    const uint32_t size = ObjectPropertyConditionSet_size(set);
    destroyWatchpoints(e);
    MissWatchpoints *misses = size ? fastZeroedMalloc(sizeof *misses + size * sizeof *misses->watchpoints) : NULL;
    e->missWatchpoints = misses;
    for (uint32_t i = 0; i < size; i++) {
        const ObjectPropertyCondition *c = &set->conditions[i];
        if (c->kind == PropertyCondition_Presence) {
            CachedSpecialPropertyAdaptiveInferredPropertyValueWatchpoint *w = fastZeroedMalloc(sizeof *w);
            w->structureRareData = r;
            AdaptiveInferredPropertyValueWatchpointBase_initialize(&w->base, equivalence, &valueMethods);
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
    if (before && before->specialPropertyCache && before->specialPropertyCache->cache[key].value == gaveUp)
        return;
    const bool isValue = slot->propertyType == PropertySlot_Value, isUnset = slot->propertyType == PropertySlot_Unset;
    if (isValue ? !slot->isCacheable || !slot->slotBase || JSCell_structure((const JSCell *)slot->slotBase) == own : !isUnset || slot->isTaintedByOpaqueObject)
        return;
    const JSAtom uid = nameOfKey(vm, key);
    JSObject *base = isValue ? (JSObject *)slot->slotBase : NULL;
    StructureRareData *r = Structure_ensureRareData(vm, own);
    PrototypeChainCachingStatus status;
    if (!Structure_propertyAccessesAreCacheable(own) || (Structure_typeInfo(own).flags & GetOwnPropertySlotIsImpure) || Structure_type(own) == ProxyObjectType || (isUnset && !Structure_propertyAccessesAreCacheableForAbsence(own))
        || !prepareChainForCachingWithStructure(vm, ctx, own, uid, base, &status)) {
        giveUp(r, key);
        return;
    }
    Heap_protectCell(vm, &r->cell);
    ObjectPropertyConditionSet *set = isValue ? generateConditionsForPrototypePropertyHit(vm, &r->cell, ctx, own, base, uid) : generateConditionsForPropertyMiss(vm, &r->cell, ctx, own, uid);
    ObjectPropertyCondition equivalence = { 0 };
    if (!ObjectPropertyConditionSet_isValid(set) || (isValue && !ObjectPropertyConditionSet_hasOneSlotBaseCondition(set)) || !makeWatchable(vm, set, &equivalence))
        giveUp(r, key);
    else {
        SpecialPropertyCacheEntry *e = ensureEntry(r, key);
        install(vm, r, e, set, &equivalence);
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
    const JSAtom uid = nameOfKey(vm, key);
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

static void clearDeadConditions(VM *vm, StructureRareData *r)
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
            clearCachedSpecialProperty(r, (CachedSpecialPropertyKey)key);
    }
}
void StructureRareData_reconcileWeakReferencesAtGCEnd(VM *vm, CollectionScope scope)
{
    (void)scope;
    VMStructures_forEachMarkedRareData(vm, clearDeadConditions);
}

JSCell *Structure_defaultToPrimitiveFastAndNonObservable(VM *vm, Structure *s)
{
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
    if ((toPrimitive != ValueEmpty && toPrimitive != ValueUndefined) || (valueOf != ValueEmpty && valueOf != JSValue_fromCell(in->objectProtoValueOfFunction))
        || (toString != ValueEmpty && toString != JSValue_fromCell(in->objectProtoToStringFunction))) {
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_False;
        return NULL;
    }
    if (toPrimitive != ValueEmpty && valueOf != ValueEmpty && toString != ValueEmpty && JSValue_isCell(text)) {
        r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_True;
        return JSValue_asCell(text);
    }
    for (CachedSpecialPropertyKey key = ToStringTag; key < ToJSON; key++) {
        if (Structure_get(vm, s, nameOfKey(vm, key), NULL) != invalidOffset)
            r->cachedHasDefaultToPrimitiveFastAndNonObservable = TriState_False;
    }
    return NULL;
}

JSCellButterfly *Structure_cachedPropertyNames(const Structure *s, CachedPropertyNamesKind kind)
{
    const StructureRareData *r = Structure_tryRareData(s);
    JSCellButterfly *names = r ? __atomic_load_n(&r->cachedPropertyNames[kind], __ATOMIC_ACQUIRE) : NULL;
    return names == askedOnce ? NULL : names;
}
void JSObject_noteOwnPropertyNames(VM *vm, JSObject *o, CachedPropertyNamesKind kind, const JSValue *names, uint32_t count)
{
    Structure *s = JSCell_structure(&o->cell);
    if (!count || !Structure_canCacheOwnPropertyNames(s))
        return;
    StructureRareData *r = Structure_ensureRareData(vm, s);
    JSCellButterfly *existing = __atomic_load_n(&r->cachedPropertyNames[kind], __ATOMIC_ACQUIRE);
    if (!existing) {
        __atomic_store_n(&r->cachedPropertyNames[kind], askedOnce, __ATOMIC_RELEASE);
        return;
    }
    if (existing != askedOnce)
        return;
    JSCellButterfly *kept = JSCellButterfly_tryCreate(vm, names, count);
    if (!kept)
        return;
    __atomic_store_n(&r->cachedPropertyNames[kind], kept, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &r->cell);
}
