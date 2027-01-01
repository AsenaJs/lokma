/// Our own declarations for the port.
/// What Structure.c and PropertyTable.c share, and what they ask of the heap beyond heap.h. Nobody else includes it.
#ifndef LOKMA_STRUCTURE_INTERNALS_H
#define LOKMA_STRUCTURE_INTERNALS_H
#include "watch.h"
#include <stdlib.h>

#if defined(LOKMA_JSC_ASSERTS)
#include <stdio.h>
#ifndef ASSERT
#define ASSERT(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: ASSERT(%s)\n", __FILE__, __LINE__, #x), abort()))
#endif
#ifndef ASSERT_ENABLED
#define ASSERT_ENABLED 1
#endif
#else
#ifndef ASSERT
#define ASSERT(x) ((void)sizeof(x))
#endif
#ifndef ASSERT_ENABLED
#define ASSERT_ENABLED 0
#endif
#endif
#ifndef RELEASE_ASSERT
#define RELEASE_ASSERT(x) ((x) ? (void)0 : abort())
#endif

static inline void *StructureInternals_fastMalloc(size_t bytes)
{
    void *result = malloc(bytes ? bytes : 1);
    if (!result)
        crashBecauseMemoryIsExhausted("a structure");
    return result;
}

static inline void *fastZeroedMalloc(size_t bytes)
{
    void *result = calloc(1, bytes);
    if (!result)
        crashBecauseMemoryIsExhausted("a structure");
    return result;
}

/// The two kinds of cells that own memory of malloc: a space for each (StructureSpaces.c), because `destroy` is found through the kind of the block.
void *VM_allocatePropertyTable(VM *vm), *VM_allocateStructureRareData(VM *vm);
VM *HeapCell_vm(const void *cell);
Lock *VM_propertyTableMetadataLock(VM *vm, const PropertyTable *t);
void PropertyTable_destroy(VM *vm, JSCell *cell), StructureRareData_destroy(VM *vm, JSCell *cell);

/// The hash of a name is one of its number, so that every thread can work it out.
static inline uint32_t JSAtom_hash(JSAtom name)
{
    uint32_t hash = name * UINT32_C(0x9e3779b1);
    return hash ^ hash >> 15;
}

/// What a structure has to know about the static tables of its class before anybody asks for one of their properties. `excludingProto`: without the accessor `__proto__`.
typedef struct StaticPropertyBits { uint8_t attributes, attributesExcludingProto; bool hasThen, hasUnderscoreProto; } StaticPropertyBits;
StaticPropertyBits Structure_staticPropertyBits(const Structure *s);

PropertyTable *PropertyTable_create(VM *vm, uint32_t initialCapacity);
PropertyTable *PropertyTable_createWithMaxOffset(VM *vm, uint32_t initialCapacity, PropertyOffset maxOffset);
PropertyTable *PropertyTable_clone(VM *vm, const PropertyTable *other);
/// The same with room for `newCapacity` names.
PropertyTable *PropertyTable_copy(VM *vm, const PropertyTable *other, uint32_t newCapacity);
PropertyTable *PropertyTable_copyWithMaxOffset(VM *vm, const PropertyTable *other, uint32_t newCapacity, PropertyOffset maxOffset);
static inline bool PropertyTable_isCompact(const PropertyTable *t) { return t->indexVector & 1; }
static inline uint32_t PropertyTable_size(const PropertyTable *t) { return t->keyCount; }
static inline bool PropertyTable_isEmpty(const PropertyTable *t) { return !t->keyCount; }
static inline uint32_t PropertyTable_propertyStorageSize(const PropertyTable *t) { return t->keyCount + t->deletedOffsetCount; }
/// invalidOffset if the name is not there.
PropertyOffset PropertyTable_get(const PropertyTable *t, JSAtom key, uint8_t *attributes);
PropertyOffset PropertyTable_nextOffset(const PropertyTable *t, uint32_t inlineCapacity);
/// The name is not there. Its offset is nextOffset().
void PropertyTable_add(VM *vm, PropertyTable *t, PropertyTableEntry entry);
PropertyOffset PropertyTable_take(VM *vm, PropertyTable *t, JSAtom key);
void PropertyTable_addDeletedOffset(VM *vm, PropertyTable *t, PropertyOffset offset);
PropertyOffset PropertyTable_updateAttributeIfExists(PropertyTable *t, JSAtom key, uint8_t attributes);
/// The entries in the order of birth. `*cursor` is 0 at first; false behind the last one.
uint32_t PropertyTable_end(const PropertyTable *t);
PropertyTableEntry PropertyTable_entryAt(const PropertyTable *t, uint32_t at);
bool PropertyTable_next(const PropertyTable *t, uint32_t *cursor, PropertyTableEntry *entry);
void PropertyTable_seal(VM *vm, PropertyTable *t), PropertyTable_freeze(VM *vm, PropertyTable *t);
bool PropertyTable_isSealed(VM *vm, const PropertyTable *t), PropertyTable_isFrozen(VM *vm, const PropertyTable *t);
/// The values of `object` in the order of birth, and the offsets 0, 1, 2 and so on in the table. Gives back the last one.
PropertyOffset PropertyTable_renumberPropertyOffsets(PropertyTable *t, JSObject *object, uint32_t inlineCapacity, JSValue *values);
/// For inline caches (the caches). The storage of properties can grow in compiled code: nothing else lies in front of it whose size that code does not know (typed arrays, ArrayStorage).
bool Structure_canAllocatePropertyStorageInJIT(const Structure *s);
/// While marking: marks `s` if that keeps no realm and no prototype alive that is not marked yet. Says whether `s` is marked now.
bool Structure_markIfCheap(Structure *s, SlotVisitor *v);
/// The set that fires when the objects of one constructor get poly proto; NULL if there is none.
InlineWatchpointSet *Structure_sharedPolyProtoWatchpoint(const Structure *s);
#endif
