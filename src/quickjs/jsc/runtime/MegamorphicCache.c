/// The table that all places with too many structures ask. After runtime/MegamorphicCache.h and .cpp of JavaScriptCore (two-clause BSD).
#include "MegamorphicCache.h"
#include <stdio.h>
#include <stdlib.h>

_Static_assert(offsetof(MegamorphicLoadEntry, uid) == 0 && offsetof(MegamorphicStoreEntry, uid) == 0 && offsetof(MegamorphicHasEntry, uid) == 0, "a name comes first in every entry");
_Static_assert(firstOutOfLineOffset - 2 - MegamorphicCache_maxOffset == INT16_MIN, "the last offset is the last that 16 bits hold");

/// JS_ATOM_NULL.
enum { noName = 0 };
/// The eight tables.
#define FOR_EACH_TABLE(V) \
    V(loadCachePrimaryEntries) V(loadCacheSecondaryEntries) V(storeCachePrimaryEntries) V(storeCacheSecondaryEntries) V(hasCachePrimaryEntries) V(hasCacheSecondaryEntries) \
    V(getterCachePrimaryEntries) V(getterCacheSecondaryEntries)
#define LENGTH(table) (sizeof(table) / sizeof((table)[0]))

static void letGo(VM *vm, JSAtom *uid)
{
    JSAtom old = *uid;
    *uid = noName;
    if (old != noName)
        JS_FreeAtomRT(vm, old);
}

/// The first place for a new entry. What stands there moves to its second place, together with its count, if it still counts; else its name is given back.
#define DEFINE_MAKE_ROOM(name, Entry, primary, secondary, id, primaryHash, secondaryHash) \
    static Entry *name(VM *vm, MegamorphicCache *c, StructureID structureID, JSAtom uid) \
    { \
        Entry *entry = &c->primary[primaryHash(structureID, uid) & (LENGTH(c->primary) - 1)]; \
        if (entry->epoch == c->epoch) { \
            Entry *second = &c->secondary[secondaryHash(entry->id, entry->uid) & (LENGTH(c->secondary) - 1)]; \
            letGo(vm, &second->uid); \
            *second = *entry; \
            entry->uid = noName; \
        } \
        letGo(vm, &entry->uid); \
        entry->uid = JS_DupAtomRT(vm, uid); \
        entry->id = structureID; \
        entry->epoch = c->epoch; \
        return entry; \
    }
DEFINE_MAKE_ROOM(makeRoomForLoad, MegamorphicLoadEntry, loadCachePrimaryEntries, loadCacheSecondaryEntries, structureID, MegamorphicCache_primaryHash, MegamorphicCache_secondaryHash)
DEFINE_MAKE_ROOM(makeRoomForGetter, MegamorphicGetterEntry, getterCachePrimaryEntries, getterCacheSecondaryEntries, structureID, MegamorphicCache_primaryHash, MegamorphicCache_secondaryHash)
DEFINE_MAKE_ROOM(makeRoomForStore, MegamorphicStoreEntry, storeCachePrimaryEntries, storeCacheSecondaryEntries, oldStructureID, MegamorphicCache_storeCachePrimaryHash, MegamorphicCache_storeCacheSecondaryHash)
DEFINE_MAKE_ROOM(makeRoomForHas, MegamorphicHasEntry, hasCachePrimaryEntries, hasCacheSecondaryEntries, structureID, MegamorphicCache_hasCachePrimaryHash, MegamorphicCache_hasCacheSecondaryHash)
#undef DEFINE_MAKE_ROOM

#define DEFINE_FIND(name, Entry, primary, secondary, id, primaryHash, secondaryHash) \
    const Entry *name(const MegamorphicCache *c, StructureID structureID, JSAtom uid) \
    { \
        const Entry *entry = &c->primary[primaryHash(structureID, uid) & (LENGTH(c->primary) - 1)]; \
        if (entry->id != structureID || entry->uid != uid) \
            entry = &c->secondary[secondaryHash(structureID, uid) & (LENGTH(c->secondary) - 1)]; \
        return entry->id == structureID && entry->uid == uid && entry->epoch == c->epoch ? entry : NULL; \
    }
DEFINE_FIND(MegamorphicCache_findLoad, MegamorphicLoadEntry, loadCachePrimaryEntries, loadCacheSecondaryEntries, structureID, MegamorphicCache_primaryHash, MegamorphicCache_secondaryHash)
DEFINE_FIND(MegamorphicCache_findGetter, MegamorphicGetterEntry, getterCachePrimaryEntries, getterCacheSecondaryEntries, structureID, MegamorphicCache_primaryHash, MegamorphicCache_secondaryHash)
DEFINE_FIND(MegamorphicCache_findStore, MegamorphicStoreEntry, storeCachePrimaryEntries, storeCacheSecondaryEntries, oldStructureID, MegamorphicCache_storeCachePrimaryHash, MegamorphicCache_storeCacheSecondaryHash)
DEFINE_FIND(MegamorphicCache_findHas, MegamorphicHasEntry, hasCachePrimaryEntries, hasCacheSecondaryEntries, structureID, MegamorphicCache_hasCachePrimaryHash, MegamorphicCache_hasCacheSecondaryHash)
#undef DEFINE_FIND

static int16_t encoded(PropertyOffset offset)
{
    ASSERT(offset >= 0 && offset <= MegamorphicCache_maxOffset);
    return (int16_t)MegamorphicCache_encodeOffset(offset);
}
static JSCell *holderOf(JSCell *holder, bool ownProperty) { return ownProperty ? JSCell_seenMultipleCalleeObjects : holder; }

void MegamorphicCache_initAsMiss(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid)
{
    MegamorphicLoadEntry *entry = makeRoomForLoad(vm, c, id, uid);
    entry->encodedOffset = 0;
    entry->holder = NULL;
}
void MegamorphicCache_initAsHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, JSCell *holder, PropertyOffset offset, bool ownProperty)
{
    if (holder->type == DerivedStringObjectType)
        ownProperty = false;
    MegamorphicLoadEntry *entry = makeRoomForLoad(vm, c, id, uid);
    entry->encodedOffset = encoded(offset);
    entry->holder = holderOf(holder, ownProperty);
}
void MegamorphicCache_initAsGetterHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, JSCell *holder, PropertyOffset offset, bool ownProperty)
{
    MegamorphicGetterEntry *entry = makeRoomForGetter(vm, c, id, uid);
    entry->encodedOffset = encoded(offset);
    entry->holder = holderOf(holder, ownProperty);
}
void MegamorphicCache_initAsTransition(VM *vm, MegamorphicCache *c, StructureID oldID, StructureID newID, JSAtom uid, PropertyOffset offset, bool reallocating)
{
    MegamorphicStoreEntry *entry = makeRoomForStore(vm, c, oldID, uid);
    entry->newStructureID = newID;
    entry->encodedOffset = encoded(offset);
    entry->reallocating = reallocating;
}
void MegamorphicCache_initAsReplace(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid, PropertyOffset offset) { MegamorphicCache_initAsTransition(vm, c, id, id, uid, offset, false); }
void MegamorphicCache_initAsHasHit(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid) { makeRoomForHas(vm, c, id, uid)->result = true; }
void MegamorphicCache_initAsHasMiss(VM *vm, MegamorphicCache *c, StructureID id, JSAtom uid) { makeRoomForHas(vm, c, id, uid)->result = false; }

/// The names stay counted: this runs where no runtime is at hand. The next entry in the place, a full collection or the end gives them back.
static void clearEntries(MegamorphicCache *c)
{
#define CLEAR(table) \
    for (size_t i = 0; i < LENGTH(c->table); ++i) \
        c->table[i].epoch = MegamorphicCache_invalidEpoch;
    FOR_EACH_TABLE(CLEAR)
#undef CLEAR
    c->epoch = 1;
}
void MegamorphicCache_bumpEpoch(MegamorphicCache *c)
{
    if (++c->epoch == MegamorphicCache_invalidEpoch)
        clearEntries(c);
}
static void forgetNames(VM *vm, MegamorphicCache *c)
{
#define FORGET(table) \
    for (size_t i = 0; i < LENGTH(c->table); ++i) { \
        letGo(vm, &c->table[i].uid); \
        c->table[i].epoch = MegamorphicCache_invalidEpoch; \
    }
    FOR_EACH_TABLE(FORGET)
#undef FORGET
}
void MegamorphicCache_age(VM *vm, MegamorphicCache *c, CollectionScope scope)
{
    ++c->epoch;
    if (scope != CollectionScope_Full && c->epoch != MegamorphicCache_invalidEpoch)
        return;
    forgetNames(vm, c);
    if (c->epoch == MegamorphicCache_invalidEpoch)
        c->epoch = 1;
}
void MegamorphicCache_destroy(VM *vm, MegamorphicCache *c)
{
    if (!c)
        return;
    forgetNames(vm, c);
    free(c);
}

MegamorphicCache *VM_ensureMegamorphicCache(VM *vm)
{
    MegamorphicCache **slot = VM_megamorphicCacheSlot(vm);
    if (!*slot) {
        MegamorphicCache *c = calloc(1, sizeof *c);
        if (!c) {
            fputs("MegamorphicCache: no memory\n", stderr);
            abort();
        }
        c->epoch = 1;
        *slot = c;
    }
    return *slot;
}
void VM_ageMegamorphicCache(VM *vm, CollectionScope scope)
{
    MegamorphicCache *c = *VM_megamorphicCacheSlot(vm);
    if (c)
        MegamorphicCache_age(vm, c, scope);
}
void MegamorphicCache_registerWithHeap(void) { Heap_registerEndOfCollectionPass(End_vm, VM_ageMegamorphicCache); }
void VM_invalidateStructureChainIntegrity(VM *vm)
{
    MegamorphicCache *c = *VM_megamorphicCacheSlot(vm);
    if (c)
        MegamorphicCache_bumpEpoch(c);
}
