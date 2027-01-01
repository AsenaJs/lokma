/// What a structure remembers for its objects beside their layout: the values of five special properties found on the prototypes, and the lists of own names. After runtime/StructureRareData.{h,cpp},
/// StructureRareDataInlines.h, CachedSpecialPropertyAdaptiveStructureWatchpoint.{h,cpp} and Structure::defaultToPrimitiveFastAndNonObservable (two-clause BSD). JSObject.* and ObjectConstructor.*
/// (LGPL) were not read. The enumerator of `for in` lies in the same cell and belongs to JSPropertyNameEnumerator.h.
#ifndef LOKMA_STRUCTURE_RARE_DATA_CACHES_H
#define LOKMA_STRUCTURE_RARE_DATA_CACHES_H
#include "JSObjectProperties.h"

/// The value that every object of this structure finds, or ValueEmpty. For ToStringTag it is the whole answer of Object.prototype.toString, for the others the property itself; ValueUndefined: no
/// object on the chain has it. Never an own property of the object.
JSValue Structure_cachedSpecialProperty(const Structure *s, CachedSpecialPropertyKey key);
/// `slot`: what the search for the property found, from the object on. Nothing is kept for an accessor, an own property, or a chain that somebody answers for by himself; a structure for which that
/// will never change is not asked again.
void Structure_cacheSpecialProperty(VM *vm, JSGlobalObject *ctx, Structure *own, JSValue value, CachedSpecialPropertyKey key, const PropertySlot *slot);
/// [[Get]] of one of the five names, from the cache or into it. ToStringTag gives the property and fills nothing. ValueException: a getter or a trap threw.
JSValue JSObject_getSpecialProperty(JSGlobalObject *ctx, JSObject *o, CachedSpecialPropertyKey key);
/// The key of a name, or numberOfCachedSpecialPropertyKeys.
CachedSpecialPropertyKey CachedSpecialPropertyKey_of(VM *vm, JSAtom name);
/// The text that a plain object becomes when neither it nor a prototype has changed anything about that ("[object Object]"), else NULL. NULL also as long as the four values are not all kept.
JSCell *Structure_defaultToPrimitiveFastAndNonObservable(VM *vm, Structure *s);

/// The names in the order of the object, texts and symbols, shared by every list made of them. NULL: not kept. Any thread with `Concurrently`.
JSCellButterfly *Structure_cachedPropertyNames(const Structure *s, CachedPropertyNamesKind kind);
/// To be called with each list of own names that was worked out for `o`: the first time the structure only learns that somebody asks, the second time it keeps them.
void JSObject_noteOwnPropertyNames(VM *vm, JSObject *o, CachedPropertyNamesKind kind, const JSValue *names, uint32_t count);

/// For StructureRareData_destroy(), in-place structure mutations, and for the pass End_structureRareData in every collection.
void StructureRareData_clearSpecialPropertyCache(StructureRareData *r);
void StructureRareData_destroySpecialPropertyCache(StructureRareData *r);
void StructureRareData_reconcileWeakReferencesAtGCEnd(VM *vm, CollectionScope scope);
/// StructureSpaces.c.
void VMStructures_forEachMarkedRareData(VM *vm, void (*functor)(VM *vm, StructureRareData *r));
#endif
