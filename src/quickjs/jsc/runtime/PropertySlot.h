/// Static built-in property tables and PropertySlot initialization follow the Lokma object and inline cache designs.
/// The WebKit PropertySlot.h and Lookup sources were not read.
#ifndef LOKMA_PROPERTY_SLOT_H
#define LOKMA_PROPERTY_SLOT_H
typedef struct JSCFunctionListEntry JSCFunctionListEntry;
#include "inline_cache.h"

/// ClassInfo.staticPropHashTable. The rows are the lists of quickjs-ng as they stand (JSCFunctionListEntry): constant memory, the same for all runtimes. Of a name that stands twice the last one counts.
typedef struct HashTable { const JSCFunctionListEntry *values; uint32_t numberOfValues; uint8_t seenPropertyAttributes; } HashTable;
/// The class of a built-in object: `parent` with the rows of one list more, as each prototype and each constructor of JavaScriptCore has a ClassInfo of its own. The same question gets the same answer; it
/// lives as long as the runtime. The thread of the runtime.
const ClassInfo *ClassInfo_withStaticTable(VM *vm, const ClassInfo *parent, const JSCFunctionListEntry *values, uint32_t numberOfValues);
/// The name of a text that stays as long as the runtime, borrowed.
JSAtom VM_heldStaticName(VM *vm, const char *text);
/// A copy until the next call, for JSObject_calculatedClassName().
const char *VM_holdText(VM *vm, const char *text, size_t length);
/// A structure without a history that an object of `s` can take instead: the same properties at the same offsets, the same prototype, but another class and type.
Structure *Structure_withClass(VM *vm, Structure *s, TypeInfo typeInfo, const ClassInfo *classInfo, struct DeferredWatchpointFire *deferred);
/// The table of `s`, made if there is none and `s` has properties. As long as nobody changes an object of `s`.
const PropertyTable *Structure_propertyTableForWalk(VM *vm, Structure *s);
/// Entry `at` of a table, from 0 to before PropertyTable_end(). The key of one that was deleted is 0.
uint32_t PropertyTable_end(const PropertyTable *t);
PropertyTableEntry PropertyTable_entryAt(const PropertyTable *t, uint32_t at);
/// The row of a name in the tables of the class and its parents, or NULL. Any thread.
const JSCFunctionListEntry *Structure_staticEntry(const Structure *s, JSAtom name);
/// All names in the order of the rows, those of the parents first: a list that an object got later stands behind. A name comes once.
void Structure_forEachStaticEntry(const Structure *s, void (*functor)(void *opaque, JSAtom name, const JSCFunctionListEntry *entry), void *opaque_);
/// Gives back what the runtime worked out about its tables. Behind Heap_destroy(), before VMStructures_end().
void StaticTables_end(VM *vm);
static inline bool Structure_hasNonReifiedStaticProperties(const Structure *s)
{
    return Structure_typeInfo(s).flags & HasStaticPropertyTable && !Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified);
}
/// `name` is that of the row: a function called Symbol.toPrimitive or Symbol.hasInstance has attributes of its own, whatever the row says.
uint32_t attributesOfStaticEntry(const JSCFunctionListEntry *entry, JSAtom name);
/// Whoever holds the names (the texts): the atom of a text, `[Symbol.iterator]` for a symbol of the engine; counted.
JSAtom VM_atomForStaticName(VM *vm, const char *name);

void PropertySlot_init(PropertySlot *slot);
/// A property that lies at `offset` in `base`: its kind follows from the attributes.
void PropertySlot_setSlot(PropertySlot *slot, JSObject *base, uint32_t attributes, JSValue value, PropertyOffset offset);
static inline bool PropertySlot_isCacheableUnset(const PropertySlot *slot) { return slot->isCacheable && slot->propertyType == PropertySlot_Unset; }
/// An object that answers by itself stood on the way: nothing that comes behind it may be kept.
static inline void PropertySlot_disableCaching(PropertySlot *slot) { slot->isCacheable = false; }
#endif
