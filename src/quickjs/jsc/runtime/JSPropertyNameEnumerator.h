/// The names for `for (name in object)`, kept for each structure, and the cache of hasOwnProperty. After runtime/JSPropertyNameEnumerator.{h,cpp}, JSPropertyNameEnumeratorInlines.h, the half of
/// StructureRareDataInlines.h and Structure.cpp that keeps an enumerator, and HasOwnPropertyCache.h (two-clause BSD). JSObject.* is LGPL and was not read.
#ifndef LOKMA_JS_PROPERTY_NAME_ENUMERATOR_H
#define LOKMA_JS_PROPERTY_NAME_ENUMERATOR_H
#include "PropertyMethods.h"

/// `structure` may be NULL. `names` are texts of the caller, held by the stack or another cell. NULL: no memory.
JSPropertyNameEnumerator *JSPropertyNameEnumerator_tryCreate(VM *vm, Structure *structure, uint32_t indexedLength, uint32_t numberStructureProperties, JSString *const *names, uint32_t count);
/// For get_property_enumerator. From the structure of `base` if it knows them. NULL: an exception.
JSPropertyNameEnumerator *propertyNameEnumerator(JSGlobalObject *ctx, JSObject *base);
/// For undefined and null, and for whoever has no name. A compiler asks for its address.
JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm);
static inline JSString *JSPropertyNameEnumerator_propertyNameAtIndex(const JSPropertyNameEnumerator *e, uint32_t index) { return index < e->endGenericPropertyIndex ? e->cachedPropertyNamesVector[index] : NULL; }
/// The step of enumerator_next: `*index` and `*mode` go on to the next name that is still there. NULL: the end, or an exception; so ask. In IndexedMode with `shouldAllocateIndexedNameString` false it
/// is NULL too, and `*index` below indexedLength.
JSString *JSPropertyNameEnumerator_computeNext(JSGlobalObject *ctx, JSPropertyNameEnumerator *e, JSObject *base, uint32_t *index, uint32_t *mode, bool shouldAllocateIndexedNameString);
/// JSObject::hasEnumerableProperty: [[GetOwnProperty]] of the object and of each prototype until one has it. False: ask for an exception.
bool JSObject_hasEnumerableProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name), JSObject_hasEnumerablePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index);
/// How many elements stand without a hole from 0 on, up to the end; 0 if there is a hole or the class answers by itself.
uint32_t JSObject_getEnumerableLength(const JSObject *o);
bool Structure_canAccessPropertiesQuicklyForEnumeration(const Structure *s), Structure_canCacheOwnPropertyNames(const Structure *s);
/// The enumerator that lies in the structure, or NULL. Any thread.
JSPropertyNameEnumerator *Structure_cachedPropertyNameEnumerator(const Structure *s);
/// For StructureRareData_destroy(): lets go of the watchpoints.
void StructureRareData_clearCachedPropertyNameEnumerator(StructureRareData *rareData);

/// HasOwnPropertyCache: 2,048 places, by structure and name. The names are counted. hash: what compiled code computes too.
static inline uint32_t HasOwnPropertyCache_hash(StructureID structureID, uint32_t hashOfName) { return structureID + hashOfName; }
/// 1 or 0: the answer; -1: not known.
int HasOwnPropertyCache_get(VM *vm, const Structure *structure, JSAtom name);
/// `slot` is what the question about the own property left behind.
void HasOwnPropertyCache_tryAdd(VM *vm, const PropertySlot *slot, JSObject *o, JSAtom name, bool result);
/// Behind every collection and at the end of the runtime.
void HasOwnPropertyCache_clear(VM *vm, HasOwnPropertyCache_Entry *cache);
/// Object.prototype.hasOwnProperty behind its conversions, with the cache. -1: an exception.
int objectPrototypeHasOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name);
#endif
