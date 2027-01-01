/// The table that all places with too many structures ask. From the behaviour of runtime/MegamorphicCache.h (two-clause BSD).
///
/// Four pairs of tables: reading, writing, `in` and getters. What a new entry pushes out of its first place moves to the second table, if it is of this epoch. Generated code
/// (AssemblyHelpers.c) looks into the same places, so the hashes below are its hashes too.
#ifndef LOKMA_MEGAMORPHIC_CACHE_H
#define LOKMA_MEGAMORPHIC_CACHE_H
#include "StructureInternals.h"
#include "heap.h"
#include "inline_cache.h"
#include "layout.h"

enum {
    MegamorphicCache_invalidEpoch = 0,
    MegamorphicCache_structureIDHashShift1 = 4,
    MegamorphicCache_structureIDHashShift2 = MegamorphicCache_structureIDHashShift1 + 11,
    MegamorphicCache_structureIDHashShift3 = MegamorphicCache_structureIDHashShift1 + 9,
    MegamorphicCache_structureIDHashShift4 = MegamorphicCache_structureIDHashShift1 + 11,
    MegamorphicCache_structureIDHashShift5 = MegamorphicCache_structureIDHashShift1 + 9,
    MegamorphicCache_structureIDHashShift6 = MegamorphicCache_structureIDHashShift1 + 9,
    MegamorphicCache_structureIDHashShift7 = MegamorphicCache_structureIDHashShift1 + 7,
    /// The last offset whose encoding fits into 16 bits. Who enters a property asks for it first.
    MegamorphicCache_maxOffset = firstOutOfLineOffset - 2 - INT16_MIN,
};

/// Index from the object (not negative) or from the butterfly (negative), in words: indexRelativeToBase().
static inline int32_t MegamorphicCache_encodeOffset(PropertyOffset offset)
{
    return offset < firstOutOfLineOffset ? offset + (int32_t)(sizeof(JSObject) / sizeof(JSValue)) : firstOutOfLineOffset - 2 - offset;
}
static inline PropertyOffset MegamorphicCache_decodeOffset(int32_t encoded)
{
    return encoded >= 0 ? encoded - (int32_t)(sizeof(JSObject) / sizeof(JSValue)) : firstOutOfLineOffset - 2 - encoded;
}

/// JavaScriptCore adds the hash that a name carries; here a name is a number and JSAtom_hash() is worked out of it. In the second places JavaScriptCore adds the address of the name: here its number.
static inline uint32_t MegamorphicCache_primaryHashWithShift(StructureID id, JSAtom uid, uint32_t shift)
{
    return ((id >> MegamorphicCache_structureIDHashShift1) ^ (id >> shift)) + JSAtom_hash(uid);
}
static inline uint32_t MegamorphicCache_secondaryHashWithShift(StructureID id, JSAtom uid, uint32_t shift)
{
    uint32_t key = id + uid;
    return key + (key >> shift);
}
static inline uint32_t MegamorphicCache_primaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_primaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift2); }
static inline uint32_t MegamorphicCache_secondaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_secondaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift3); }
static inline uint32_t MegamorphicCache_storeCachePrimaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_primaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift4); }
static inline uint32_t MegamorphicCache_storeCacheSecondaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_secondaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift5); }
static inline uint32_t MegamorphicCache_hasCachePrimaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_primaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift6); }
static inline uint32_t MegamorphicCache_hasCacheSecondaryHash(StructureID id, JSAtom uid) { return MegamorphicCache_secondaryHashWithShift(id, uid, MegamorphicCache_structureIDHashShift7); }

/// What a slow lookup has found. `vm` counts the names. The structures and holders are not held: every collection raises the epoch.
/// `holder` is the object that has the property, `ownProperty` whether it is the base itself. String.prototype always names itself, because a text asks with its structure.
void MegamorphicCache_initAsMiss(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid);
void MegamorphicCache_initAsHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, JSCell *holder, PropertyOffset offset, bool ownProperty);
void MegamorphicCache_initAsGetterHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, JSCell *holder, PropertyOffset offset, bool ownProperty);
/// `reallocating`: the storage outside of the object has to grow; then the code calls operationPutByMegamorphicReallocating.
void MegamorphicCache_initAsTransition(VM *vm, MegamorphicCache *c, StructureID oldID, StructureID newID, JSAtom uid, PropertyOffset offset, bool reallocating);
void MegamorphicCache_initAsReplace(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, PropertyOffset offset);
void MegamorphicCache_initAsHasHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid);
void MegamorphicCache_initAsHasMiss(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid);

/// The lookups of the generated code, in C: NULL if neither place has an entry of this epoch.
const MegamorphicLoadEntry *MegamorphicCache_findLoad(const MegamorphicCache *c, StructureID id, JSAtom uid);
const MegamorphicGetterEntry *MegamorphicCache_findGetter(const MegamorphicCache *c, StructureID id, JSAtom uid);
const MegamorphicStoreEntry *MegamorphicCache_findStore(const MegamorphicCache *c, StructureID oldID, JSAtom uid);
const MegamorphicHasEntry *MegamorphicCache_findHas(const MegamorphicCache *c, StructureID id, JSAtom uid);

/// At the end of a collection: nothing that was entered before it counts any more, and a full one gives the names back.
void MegamorphicCache_age(VM *vm, MegamorphicCache *c, CollectionScope scope);
/// Gives the names and the memory back.
void MegamorphicCache_destroy(VM *vm, MegamorphicCache *c);
/// Once for the process: VM_ageMegamorphicCache in the pass End_vm.
void MegamorphicCache_registerWithHeap(void);
void VM_ageMegamorphicCache(VM *vm, CollectionScope scope);
/// VM::invalidateStructureChainIntegrity: an object that is somebody's prototype has changed.
void VM_invalidateStructureChainIntegrity(VM *vm);

/// Where the runtime keeps its cache, NULL until somebody needs it (the driver).
MegamorphicCache **VM_megamorphicCacheSlot(VM *vm);
#endif
