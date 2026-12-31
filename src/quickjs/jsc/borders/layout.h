/// Border 3: Structure, PropertyTable, objects, butterflies, functions, scopes, texts, views, arguments. From the behaviour of Structure*, StructureID.h,
/// StructureTransitionTable.h, StructureRareData, IndexingType.h, PropertyOffset.h, Butterfly*, IndexingHeader.h, ArrayStorage.h, FunctionRareData.h, JSLexicalEnvironment.h,
/// SymbolTable, ScopedArgumentsTable.h, SparseArrayValueMap, JSCellButterfly.h (BSD) and of JSObject, JSArray, ArrayConventions.h, PropertyTable.h, JSString, JSFunction, GetterSetter.h
/// (LGPL: write from this description).
#ifndef LOKMA_LAYOUT_H
#define LOKMA_LAYOUT_H
#include "heap.h"

typedef uint32_t JSAtom;
typedef struct JSObject JSObject;
typedef struct Structure Structure;
typedef struct WatchpointSet WatchpointSet;
struct DeferredWatchpointFire;
typedef struct StructureRareData StructureRareData;
typedef struct CodeBlock CodeBlock;
/// InlineWatchpointSet: thin (bit 0 set, the state in the bits above it) or the address of a WatchpointSet. Belongs to block 1; here only its room.
typedef struct InlineWatchpointSet { _Atomic uintptr_t data; } InlineWatchpointSet;

/// All structures of the process lie in one reservation of a power of two, 4 GB or, if the system refuses, half of it, up to seven times, aligned to its own size. So the upper halves of all
/// addresses are the same, but the reservation need not begin at a multiple of 4 GB: three numbers, not one. An id is the lower half of an address, and `structureIDBase` is
/// `startOfStructureHeap` without its lower half. Compiled code adds `structureIDBase`. The first block is never given out: 0 is no id.
enum { nukedStructureIDBit = 1 };
extern uintptr_t startOfStructureHeap, structureIDBase;
extern size_t sizeOfStructureHeap;
static inline StructureID StructureID_nuke(StructureID id) { return id | nukedStructureIDBit; }
static inline bool StructureID_isNuked(StructureID id) { return id & nukedStructureIDBit; }
static inline StructureID StructureID_decontaminate(StructureID id) { return id & ~(StructureID)nukedStructureIDBit; }
static inline Structure *StructureID_decode(StructureID id) { return (Structure *)(structureIDBase + StructureID_decontaminate(id)); }
/// For a number that may be rubbish (a look at a dead cell, a torn read): NULL outside of the reservation and in its first block.
static inline Structure *StructureID_tryDecode(StructureID id)
{
    uintptr_t offset = structureIDBase + StructureID_decontaminate(id) - startOfStructureHeap;
    return offset < blockSize || offset >= sizeOfStructureHeap ? NULL : (Structure *)(startOfStructureHeap + offset);
}
static inline StructureID StructureID_encode(const Structure *s) { return (StructureID)(uintptr_t)s; }
static inline Structure *JSCell_structure(const JSCell *c) { return StructureID_decode(c->structureID); }

/// IndexingType.h, bit by bit.
enum {
    IsArray = 0x01,
    NoIndexingShape = 0x00, UndecidedShape = 0x02, Int32Shape = 0x04, DoubleShape = 0x06, ContiguousShape = 0x08, ArrayStorageShape = 0x0a, SlowPutArrayStorageShape = 0x0c,
    IndexingShapeMask = 0x0e, CopyOnWrite = 0x10, IndexingModeMask = 0x1f, MayHaveIndexedAccessors = 0x20, IndexingTypeLockIsHeld = 0x40, IndexingTypeLockHasParked = 0x80,
};

typedef int32_t PropertyOffset;
enum { invalidOffset = -1, firstOutOfLineOffset = 64, maxPropertyOffset = (1 << 27) - 1, knownPolyProtoOffset = 0, defaultInlineCapacity = 6, maxInlineCapacity = 62, initialOutOfLineCapacity = 4, outOfLineGrowthFactor = 2 };

/// PropertyAttribute: bits 1 to 6, bit 0 is free. The upper ones say what the slot holds.
enum {
    ReadOnly = 1 << 1, DontEnum = 1 << 2, DontDelete = 1 << 3,
    /// The slot holds a GetterSetter.
    Accessor = 1 << 4,
    /// The slot holds a CustomGetterSetter: getters in C, and what quickjs-ng has as JS_PROP_VARREF.
    CustomAccessor = 1 << 5, CustomValue = 1 << 6,
};

/// The two lengths; or, for a view of the kind WastefulTypedArray, the address of its ArrayBuffer in the same 8 bytes.
typedef struct ArrayBuffer ArrayBuffer;
typedef union IndexingHeader { struct { uint32_t publicLength, vectorLength; }; ArrayBuffer *arrayBuffer; } IndexingHeader;
enum { IndexingHeader_maximumLength = 0x10000000 };
/// The address in JSObject.butterfly: elements behind it, IndexingHeader in front, in front of that the properties that do not fit into the object, downwards.
typedef union Butterfly { JSValue contiguous[1]; double contiguousDouble[1]; } Butterfly;
static inline IndexingHeader *Butterfly_indexingHeader(Butterfly *b) { return (IndexingHeader *)(void *)b - 1; }
static inline JSValue *Butterfly_propertyStorage(Butterfly *b) { return (JSValue *)(void *)b - 1; }
/// The block of the heap: `preCapacity` + `propertyCapacity` values in front of the header.
static inline void *Butterfly_base(Butterfly *b, size_t preCapacity, size_t propertyCapacity) { return Butterfly_propertyStorage(b) - propertyCapacity - preCapacity; }
typedef struct SparseArrayValueMap SparseArrayValueMap;
typedef struct ArrayStorage { SparseArrayValueMap *sparseMap; uint32_t indexBias, numValuesInVector; JSValue vector[]; } ArrayStorage;
typedef struct JSCellButterfly { JSCell cell; IndexingHeader header; JSValue values[]; } JSCellButterfly;

/// JSObjectWithButterfly. A JSFinalObject has its inline properties behind it, every other class its own fields.
struct JSObject { JSCell cell; Butterfly *butterfly; };
_Static_assert(sizeof(JSObject) == 16, "as in JavaScriptCore");
static inline JSValue *JSObject_inlineStorage(JSObject *o) { return (JSValue *)(o + 1); }
static inline JSValue *JSObject_locationForOffset(JSObject *o, PropertyOffset offset)
{
    return offset < firstOutOfLineOffset ? JSObject_inlineStorage(o) + offset : Butterfly_propertyStorage(o->butterfly) - (offset - firstOutOfLineOffset) - 1;
}

/// PropertyTable: a cell with one block of its own (`indexVector`): an index of 8 or 32 bits a place, open addressing, and behind it the entries in the order of birth. Compact (the lowest bit of
/// `indexVector`) while names and offsets fit into 255; then the entries are the small ones. A place of the index is 0 or the number of an entry, from 1 on; a removed entry stays with the name 0
/// until the table is made anew. The table holds a count of each name. Offsets that were removed are given out again, the last one first.
typedef struct PropertyTableEntry { JSAtom key; PropertyOffset offset; uint8_t attributes; } PropertyTableEntry;
typedef struct CompactPropertyTableEntry { JSAtom key; uint8_t offset, attributes; } CompactPropertyTableEntry;
typedef struct PropertyTable {
    JSCell cell;
    uint32_t indexSize, indexMask;
    uintptr_t indexVector;
    uint32_t keyCount, deletedCount;
    PropertyOffset *deletedOffsets;
    uint32_t deletedOffsetCount, deletedOffsetCapacity;
} PropertyTable;

typedef enum TransitionKind {
    Transition_Unknown, PropertyAddition, PropertyDeletion, PropertyAttributeChange, AllocateUndecided, AllocateInt32, AllocateDouble, AllocateContiguous, AllocateArrayStorage,
    AllocateSlowPutArrayStorage, SwitchToSlowPutArrayStorage, AddIndexedAccessors, PreventExtensions, Seal, Freeze, BecomePrototype, ChangePrototype, SetBrand
} TransitionKind;
enum { maxTransitionLength = 128, maxTransitionLengthForNonEvalPutById = 512, maxTransitionLengthForRemove = 4096 };
/// What a change past the limits makes of a structure:
///   add, by a fixed name (PutById)       beyond 512 a cached dictionary
///   add, by any other way                beyond 128 a cached dictionary; but a structure that grew past 128 by fixed names goes on up to 512 as long as `keyedAddsPastTransitionLimit`
///                                        is below 255 and less than a quarter of its properties
///   remove, change of attributes         beyond 4,096, or when more than 128 structures lie behind this one, an *uncached* dictionary
/// "Beyond" counts slots (numberOfSlotsForMaxOffset), not structures.
typedef enum DictionaryKind { NoneDictionaryKind, CachedDictionaryKind, UncachedDictionaryKind } DictionaryKind;
typedef enum PutContext { PutContext_Unknown, PutContext_PutById, PutContext_PutByIdEval } PutContext;
typedef enum StructureVariant { StructureVariant_Normal, StructureVariant_Branded, StructureVariant_WebAssemblyGC } StructureVariant;

/// Structure.bitField, bits 0 to 30 as in Structure.h. Compiled code tests bits 4 and 5 together.
enum {
    Structure_dictionaryKindMask = 3, Structure_isPinnedPropertyTable = 1 << 2, Structure_hasAnyKindOfGetterSetterProperties = 1 << 3,
    Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto = 1 << 4, Structure_isWatchingReplacement = 1 << 5, Structure_hasNonEnumerableProperties = 1 << 6,
    Structure_hasSpecialProperties = 1 << 7,
    /// Two bits: not computed, not thenable (as long as the set of the realm for `then` holds), maybe, never cached. The thread of the runtime may change them at any time.
    Structure_definitelyNonThenableStateShift = 8,
    /// Two bits: how often a prototype was made plain again.
    Structure_prototypeReflattenCountShift = 10,
    Structure_grewPastTransitionLimitThroughPutById = 1 << 12, Structure_transitionKindShift = 13, Structure_transitionKindMask = 31,
    Structure_isQuickPropertyAccessAllowedForEnumeration = 1 << 18, Structure_mayBePrototype = 1 << 19, Structure_didPreventExtensions = 1 << 20,
    Structure_didTransition = 1 << 21, Structure_staticPropertiesReified = 1 << 22, Structure_hasBeenFlattenedBefore = 1 << 23, Structure_didWatchInternalProperties = 1 << 24,
    Structure_transitionWatchpointIsLikelyToBeFired = 1 << 25, Structure_hasBeenDictionary = 1 << 26, Structure_protectPropertyTableWhileTransitioning = 1 << 27,
    Structure_hasUnderscoreProtoPropertyExcludingOriginalProto = 1 << 28, Structure_hasNonConfigurableProperties = 1 << 29, Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties = 1 << 30,
};

struct Structure {
    JSCell cell;
    /// What the cells with this structure have in their second word: indexing kind, JSType, flags, DefinitelyWhite.
    uint32_t typeInfoBlob;
    /// TypeInfo::OutOfLineTypeFlags, bits 8 to 23 of the flags.
    uint16_t outOfLineTypeFlags;
    uint8_t inlineCapacity;
    Lock lock;
    uint8_t keyedAddsPastTransitionLimit;
    uint8_t transitionPropertyAttributes;
    uint32_t bitField;
    /// StructureVariant.
    uint8_t structureVariant;
    uint16_t transitionOffset, maxOffset;
    uint32_t propertyHash;
    JSAtom transitionPropertyName;
    uint64_t seenProperties;
    JSGlobalObject *realm;
    /// ValueNull, an object, or ValueEmpty for poly proto (then it lies at knownPolyProtoOffset of each object).
    JSValue prototype;
    struct StructureChain *cachedPrototypeChain;
    /// The structure that this one came from, or its StructureRareData, which then knows it.
    JSCell *previousOrRareData;
    /// StructureTransitionTable: bit 0 set and one weak structure, or the address of a map with weak values.
    uintptr_t transitionTable;
    /// Read by the owner of the lock only; materialized from the transitions, taken over by the next structure.
    PropertyTable *propertyTableUnsafe;
    InlineWatchpointSet transitionWatchpointSet;
    /// Who the cells are. The class id of quickjs-ng is classInfo->classID.
    const ClassInfo *classInfo;
};
/// BrandedStructure: a structure that Transition SetBrand made, and every one that comes from it by any transition. `brand` is the private name of a class, `parentBrand` the branded structure
/// before it (a WriteBarrier, visited), so a derived class has a chain. A check of a brand compares the name with that of each link; the spelling says nothing.
typedef struct BrandedStructure { Structure structure; JSAtom brand; StructureID parentBrand; } BrandedStructure;
bool BrandedStructure_checkBrand(const BrandedStructure *s, JSAtom brand);
enum { shortInvalidOffset = UINT16_MAX - 1, useRareDataFlag = UINT16_MAX };

/// Names. Who keeps a number holds a count of it; the thread of the runtime alone counts. The two are those of quickjs.h.
JSAtom JS_DupAtomRT(VM *vm, JSAtom name);
void JS_FreeAtomRT(VM *vm, JSAtom name);
/// A symbol, a private name among them; a private name (JS_ATOM_TYPE_PRIVATE): `seal` and `freeze` leave it alone.
bool JSAtom_isSymbol(VM *vm, JSAtom name), JSAtom_isPrivateName(VM *vm, JSAtom name);
/// The names that a structure looks at. polyProtoPrivateName is that of the slot knownPolyProtoOffset.
typedef struct CommonIdentifiers { JSAtom underscoreProto, then, toString, valueOf, toStringTagSymbol, toPrimitiveSymbol, toJSON, polyProtoPrivateName; } CommonIdentifiers;
const CommonIdentifiers *VM_propertyNames(VM *vm);
/// The structures of the cells of this file. structureStructure is its own structure and is made first (Structure::createStructure), the two last at the first accessor (GetterSetter.c). VMStructures_visit() names all.
typedef struct VMStructures { Structure *structureStructure, *propertyTableStructure, *structureRareDataStructure, *structureChainStructure; struct StructureSpaces *spaces; struct StaticTables *_Atomic staticTables; Structure *getterSetterStructure, *customGetterSetterStructure; } VMStructures;
VMStructures *VM_structures(VM *vm);
void VMStructures_initialize(VM *vm);
/// For the constraint of the VM that names its own structures; and behind Heap_destroy().
void VMStructures_visit(VM *vm, SlotVisitor *v), VMStructures_end(VM *vm);
/// The realm as the collector sees it.
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx);
/// HashTable::seenPropertyAttributes of a ClassInfo.staticPropHashTable: all attributes that occur in it.
uint8_t HashTable_seenPropertyAttributes(const void *staticPropHashTable);
/// Properties of a built-in that no slot has yet: its ClassInfo names a table (HasStaticPropertyTable), and the structure does not say Structure_staticPropertiesReified. A lookup that meets such a
/// name makes the property first, so no cache and no node ever sees a value that is not there.
/// Structure::findPropertyHashEntry: whether a table of the class or of its parents has the name. Any thread. It does not ask whether the properties are reified.
bool Structure_findPropertyHashEntry(const Structure *s, JSAtom name, uint32_t *attributes);
/// Structure_create() calls it for a class with tables, so whoever sees a structure finds the names of its tables worked out.
void ClassInfo_prepareStaticTables(VM *vm, const ClassInfo *info);

/// TypeInfo: the type, and the number of 24 bits of value.h.
typedef struct TypeInfo { uint8_t type; uint32_t flags; } TypeInfo;
static inline uint8_t Structure_type(const Structure *s) { return (uint8_t)(s->typeInfoBlob >> 8); }
static inline TypeInfo Structure_typeInfo(const Structure *s) { return (TypeInfo){ Structure_type(s), (s->typeInfoBlob >> 16 & 0xff) | (uint32_t)s->outOfLineTypeFlags << numberOfInlineBits }; }
static inline bool Structure_isObject(const Structure *s) { return Structure_type(s) >= ObjectType; }
/// With its history (MayHaveIndexedAccessors); indexingMode without it; indexingType also without CopyOnWrite.
static inline uint8_t Structure_indexingModeIncludingHistory(const Structure *s) { return (uint8_t)s->typeInfoBlob; }
static inline uint8_t Structure_indexingMode(const Structure *s) { return (uint8_t)s->typeInfoBlob & IndexingModeMask; }
static inline uint8_t Structure_indexingType(const Structure *s) { return (uint8_t)s->typeInfoBlob & (IsArray | IndexingShapeMask); }
static inline uint32_t Structure_loadBitField(const Structure *s) { return __atomic_load_n(&s->bitField, __ATOMIC_RELAXED); }
static inline bool Structure_hasAnyOfBitFieldFlags(const Structure *s, uint32_t flags) { return Structure_loadBitField(s) & flags; }
static inline DictionaryKind Structure_dictionaryKind(const Structure *s) { return (DictionaryKind)(Structure_loadBitField(s) & Structure_dictionaryKindMask); }
static inline bool Structure_isDictionary(const Structure *s) { return Structure_dictionaryKind(s) != NoneDictionaryKind; }
static inline bool Structure_isUncacheableDictionary(const Structure *s) { return Structure_dictionaryKind(s) == UncachedDictionaryKind; }
static inline bool Structure_isCacheableDictionary(const Structure *s) { return Structure_dictionaryKind(s) == CachedDictionaryKind; }
static inline TransitionKind Structure_transitionKind(const Structure *s) { return (TransitionKind)(Structure_loadBitField(s) >> Structure_transitionKindShift & Structure_transitionKindMask); }
static inline uint32_t Structure_prototypeReflattenCount(const Structure *s) { return Structure_loadBitField(s) >> Structure_prototypeReflattenCountShift & 3; }
static inline bool Structure_isStructureExtensible(const Structure *s) { return !Structure_hasAnyOfBitFieldFlags(s, Structure_didPreventExtensions); }
static inline bool Structure_isBrandedStructure(const Structure *s) { return s->structureVariant == StructureVariant_Branded; }
static inline bool Structure_hasMonoProto(const Structure *s) { return s->prototype != ValueEmpty; }
static inline bool Structure_hasPolyProto(const Structure *s) { return s->prototype == ValueEmpty; }
/// The prototype of an object with this structure: ValueNull or an object.
static inline JSValue Structure_storedPrototype(const Structure *s, const JSObject *object)
{
    return Structure_hasMonoProto(s) ? s->prototype : JSObject_inlineStorage((JSObject *)object)[knownPolyProtoOffset];
}

/// numberOfSlotsForMaxOffset, offsetForPropertyNumber (PropertyOffset.h).
static inline uint32_t numberOfOutOfLineSlotsForMaxOffset(PropertyOffset offset) { return offset < firstOutOfLineOffset ? 0 : (uint32_t)(offset - firstOutOfLineOffset + 1); }
static inline uint32_t numberOfSlotsForMaxOffset(PropertyOffset offset, uint32_t inlineCapacity)
{
    return offset < (PropertyOffset)inlineCapacity ? (uint32_t)(offset + 1) : inlineCapacity + numberOfOutOfLineSlotsForMaxOffset(offset);
}
static inline PropertyOffset offsetForPropertyNumber(uint32_t number, uint32_t inlineCapacity)
{
    return (PropertyOffset)(number < inlineCapacity ? number : number + firstOutOfLineOffset - inlineCapacity);
}
PropertyOffset Structure_maxOffset(const Structure *s), Structure_transitionOffset(const Structure *s);
void Structure_setMaxOffset(VM *vm, Structure *s, PropertyOffset offset);
uint32_t Structure_outOfLineCapacity(PropertyOffset maxOffset);

/// Any thread. previousID: the structure that this one came from, or NULL (none, or pinned).
Structure *Structure_previousID(const Structure *s);
StructureRareData *Structure_tryRareData(const Structure *s);
StructureRareData *Structure_ensureRareData(VM *vm, Structure *s);

/// A structure without a history. `prototype` is ValueNull or an object, which becomes a prototype. createPolyProto: the prototype lies at knownPolyProtoOffset of each object.
Structure *Structure_create(VM *vm, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingModeIncludingHistory, uint32_t inlineCapacity);
Structure *Structure_createPolyProto(VM *vm, JSGlobalObject *realm, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingModeIncludingHistory, uint32_t inlineCapacity);
/// prototype.structure becomes one that may be a prototype (JSObject::didBecomePrototype).
void JSObject_didBecomePrototype(VM *vm, JSObject *object);

/// Lookups. The first makes the table if needed and may allocate; the second runs on any thread, takes locks, changes nothing. `attributes` may be NULL and is written only when the name is there.
PropertyOffset Structure_get(VM *vm, Structure *s, JSAtom name, uint32_t *attributes);
PropertyOffset Structure_getConcurrently(Structure *s, JSAtom name, uint32_t *attributes);
/// All properties in the order of birth, until `functor` says false. The second: any thread, the names added last come first, and the lock of a structure may be held in the call.
typedef bool StructurePropertyFunctor(void *opaque, const PropertyTableEntry *entry);
void Structure_forEachProperty(VM *vm, Structure *s, StructurePropertyFunctor *functor, void *opaque_);
void Structure_forEachPropertyConcurrently(Structure *s, StructurePropertyFunctor *functor, void *opaque_);
bool Structure_isSealed(VM *vm, Structure *s), Structure_isFrozen(VM *vm, Structure *s);

/// Transitions. Never NULL (births with AllocationFailureMode_Assert). `offset` is where the property lies. The `...Concurrently` make nothing, give NULL if there is none, and run on any thread.
/// A transition fires transitionWatchpointSet of `s`. With `deferred` it only takes the watchpoints, and Structure_fireDeferred() fires them once the object is whole again; NULL: at once.
Structure *Structure_addPropertyTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset, PutContext context, struct DeferredWatchpointFire *deferred);
Structure *Structure_addPropertyTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset);
Structure *Structure_removePropertyTransition(VM *vm, Structure *s, JSAtom name, PropertyOffset *offset, struct DeferredWatchpointFire *deferred);
Structure *Structure_removePropertyTransitionFromExistingStructureConcurrently(Structure *s, JSAtom name, PropertyOffset *offset);
Structure *Structure_attributeChangeTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, struct DeferredWatchpointFire *deferred);
Structure *Structure_attributeChangeTransitionToExistingStructureConcurrently(Structure *s, JSAtom name, uint32_t attributes, PropertyOffset *offset);
Structure *Structure_changePrototypeTransition(VM *vm, Structure *s, JSValue prototype, struct DeferredWatchpointFire *deferred);
Structure *Structure_nonPropertyTransition(VM *vm, Structure *s, TransitionKind kind, struct DeferredWatchpointFire *deferred);
Structure *Structure_nonPropertyTransitionConcurrently(Structure *s, TransitionKind kind);
Structure *Structure_toCacheableDictionaryTransition(VM *vm, Structure *s, struct DeferredWatchpointFire *deferred);
Structure *Structure_toUncacheableDictionaryTransition(VM *vm, Structure *s, struct DeferredWatchpointFire *deferred);
Structure *Structure_becomePrototypeTransition(VM *vm, Structure *s, struct DeferredWatchpointFire *deferred);
Structure *Structure_setBrandTransition(VM *vm, Structure *s, JSAtom brand, struct DeferredWatchpointFire *deferred);
Structure *Structure_setBrandTransitionFromExistingStructureConcurrently(Structure *s, JSAtom brand);
void Structure_fireDeferred(VM *vm, const Structure *s, struct DeferredWatchpointFire *deferred);

/// Changes in place, for dictionaries (and for whoever knows that nobody else has the structure). `func` runs under the lock: it makes room in the object if it must and calls
/// Structure_setMaxOffset(newMaxOffset); NULL does only that. add: the name is not there yet.
typedef void StructureChangeFunc(void *opaque, VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset);
PropertyOffset Structure_addPropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_);
PropertyOffset Structure_removePropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, StructureChangeFunc *func, void *opaque_);
PropertyOffset Structure_attributeChangeWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_);
bool Structure_canFlattenForCaching(const Structure *s);
/// The only object with this dictionary gets its values packed, and the structure is an ordinary one again, the same one.
Structure *Structure_flattenDictionaryStructure(VM *vm, Structure *s, JSObject *object);

/// Watching a value: for every offset at most one set, made here, fired by didReplaceProperty. NULL for invalidOffset.
WatchpointSet *Structure_ensurePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset);
WatchpointSet *Structure_propertyReplacementWatchpointSet(Structure *s, PropertyOffset offset);
WatchpointSet *Structure_firePropertyReplacementWatchpointSet(VM *vm, Structure *s, PropertyOffset offset, const char *reason);
static inline void Structure_didReplaceProperty(VM *vm, Structure *s, PropertyOffset offset)
{
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_isWatchingReplacement))
        Structure_firePropertyReplacementWatchpointSet(vm, s, offset, "Property did get replaced");
}
/// `toString` and `valueOf`, for whoever keeps what they lead to.
void Structure_startWatchingInternalPropertiesIfNecessary(VM *vm, Structure *s);
bool Structure_dfgMayWatch(const Structure *s);
bool Structure_propertyAccessesAreCacheable(const Structure *s), Structure_propertyAccessesAreCacheableForAbsence(const Structure *s), Structure_prototypeQueriesAreCacheable(const Structure *s);
typedef struct SharedPolyProtoWatchpoint { InlineWatchpointSet set; uint32_t refCount; } SharedPolyProtoWatchpoint;
/// The first count belongs to who asked. setSharedPolyProtoWatchpoint takes one of its own; every later transition takes it over.
SharedPolyProtoWatchpoint *SharedPolyProtoWatchpoint_create(void);
void SharedPolyProtoWatchpoint_deref(SharedPolyProtoWatchpoint *w), Structure_setSharedPolyProtoWatchpoint(VM *vm, Structure *s, SharedPolyProtoWatchpoint *w);
/// Two structures that differ in the prototype alone and came from constructors of one executable.
bool Structure_shouldConvertToPolyProto(const Structure *a, const Structure *b);
bool Structure_hasIndexingHeader(const Structure *s, const JSCell *cell);

/// The structures of the prototypes of `base`, up to a 0. It is kept in `cachedPrototypeChain` and made anew when it no longer holds.
typedef struct StructureChain { JSCell cell; StructureID *vector; } StructureChain;
StructureChain *Structure_prototypeChain(VM *vm, Structure *s, JSObject *base);

/// The reservation for structures. tryMallocStructureBlock: blockSize bytes at a multiple of blockSize, zeroed, or NULL. Any thread. `forcedStart`, for tests: where it has to begin, 0 for anywhere.
void StructureMemoryManager_initialize(size_t preferredSize, uintptr_t forcedStart);
void *StructureMemoryManager_tryMallocStructureBlock(void);
void StructureMemoryManager_freeStructureBlock(void *block);

/// What the collector needs of this file. The marker calls the four visitChildren through ClassInfo; the passes are 9 and 10 of "The end".
extern const ClassInfo Structure_info, PropertyTable_info, StructureRareData_info, StructureChain_info;
void Structure_reconcileWeakReferencesAtGCEnd(VM *vm, Structure *s);

/// Changing an object. nukeStructureAndSetButterfly: nuked id, fence, butterfly, fence, new id.
Butterfly *JSObject_allocateMoreOutOfLineStorage(JSGlobalObject *ctx, JSObject *o, size_t oldCapacity, size_t newCapacity);
void JSObject_nukeStructureAndSetButterfly(VM *vm, JSObject *o, StructureID old, Butterfly *b);
void JSObject_setStructure(VM *vm, JSObject *o, Structure *s);
bool JSObject_convertToIndexingType(JSGlobalObject *ctx, JSObject *o, uint8_t indexingType);
bool JSObject_ensureLength(JSGlobalObject *ctx, JSObject *o, uint32_t length);
bool JSObject_convertFromCopyOnWrite(JSGlobalObject *ctx, JSObject *o);
/// The structure of a plain array of this realm for a kind of elements; after "having a bad time" always SlowPutArrayStorage.
/// The untouched structures of lists of this realm; `isOriginalArrayStructure`: `s` is the one that the realm has for its kind now.
Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingType);
bool JSGlobalObject_isOriginalArrayStructure(JSGlobalObject *ctx, const Structure *s);
/// Behind the flattening of a dictionary: the butterfly gets a smaller room for properties. The cell lock is held.
void JSObject_shiftButterflyAfterFlattening(VM *vm, JSObject *o, Structure *s, size_t oldOutOfLineCapacity, size_t newOutOfLineCapacity);
/// JSCellLock: the two highest bits of indexingTypeAndMisc.
void JSCell_lock(JSCell *cell), JSCell_unlock(JSCell *cell);
Structure *JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(JSGlobalObject *ctx, uint8_t indexingType);
Structure *JSGlobalObject_objectStructureForInlineCapacity(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity);

typedef struct GetterSetter { JSCell cell; JSObject *getter, *setter; } GetterSetter;
typedef JSValue GetValueFunc(JSGlobalObject *ctx, JSValue thisValue, JSAtom name);
typedef bool PutValueFunc(JSGlobalObject *ctx, JSValue thisValue, JSValue value, JSAtom name);
typedef struct CustomGetterSetter { JSCell cell; GetValueFunc *getter; PutValueFunc *setter; } CustomGetterSetter;

/// JSScope, JSSymbolTableObject, JSLexicalEnvironment. The variables lie behind the fields.
typedef struct SymbolTable SymbolTable;
typedef struct JSScope { JSObject object; struct JSScope *next; } JSScope;
typedef struct JSSymbolTableObject { JSScope scope; SymbolTable *symbolTable; } JSSymbolTableObject;
typedef struct JSLexicalEnvironment { JSScope scope; SymbolTable *symbolTable; JSValue variables[]; } JSLexicalEnvironment;
/// JSWithScope: `object` is visited. JSModuleEnvironment: a lexical environment with one more slot behind its variables, the record of the module.
typedef struct JSWithScope { JSScope scope; JSObject *object; } JSWithScope;
typedef struct JSModuleEnvironment { JSLexicalEnvironment environment; } JSModuleEnvironment;
JSCell **JSModuleEnvironment_moduleRecordSlot(JSModuleEnvironment *e);
/// JSModuleNamespaceObject. An export is not a slot of this object: `exports` leads from its name to the record of the module that has it and the local name there. A cache or a node that reads one
/// holds that module's JSModuleEnvironment (weakly) and the ScopeOffset of the variable, and reads through both each time; ValueEmpty there is a variable before its declaration and throws.
/// `mock.module` for a module that others have already imported writes into the slot of that environment. If it changes which environment a name leads to, it fires `bindingsWatchpointSet`, the one
/// field that JavaScriptCore has not got: there a binding never moves.
typedef struct JSModuleNamespaceObject { JSObject object; struct ModuleExportMap *exports; JSCell *moduleRecord; bool isDeferred; InlineWatchpointSet bindingsWatchpointSet; } JSModuleNamespaceObject;
/// AbstractModuleRecord, JSModuleRecord: cells. A variable of a module is always (environment, ScopeOffset): the environment of the module that declares it, and the place that the SymbolTable of that
/// environment has for its local name. An import has no slot of its own and shares none: resolveImport() walks to the record that declares it, and what is kept is that pair. So today's
/// JSVarRef that two modules and a namespace object hold together goes away.
typedef enum ModuleResolutionType { Resolution_Resolved, Resolution_NotFound, Resolution_Ambiguous, Resolution_Error } ModuleResolutionType;
typedef struct ModuleResolution { ModuleResolutionType type; struct AbstractModuleRecord *moduleRecord; JSAtom localName; } ModuleResolution;
typedef enum ExportEntryType { ExportEntry_Local, ExportEntry_Indirect, ExportEntry_Namespace } ExportEntryType;
typedef struct ExportEntry { uint8_t type; uint32_t requestedModule; JSAtom exportName, localName, importName; } ExportEntry;
typedef enum ImportEntryType { ImportEntry_Single, ImportEntry_Namespace } ImportEntryType;
typedef struct ImportEntry { uint8_t type, phase; uint32_t requestedModule; JSAtom importName, localName; } ImportEntry;
typedef struct ModuleRequest { JSAtom specifier; void *attributes; WriteBarrier module; } ModuleRequest;
typedef struct AbstractModuleRecord {
    JSObject object;
    JSAtom moduleKey;
    struct { ExportEntry *entries; uint32_t count; } exportEntries;
    struct { ImportEntry *entries; uint32_t count; } importEntries;
    struct { uint32_t *requestedModules; uint32_t count; } starExportEntries;
    struct { ModuleRequest *requests; uint32_t count; } requestedModules;
    /// JSModuleNamespaceObject, made at the first question; the second for `import defer`.
    WriteBarrier moduleNamespaceObject, deferredNamespaceObject;
    /// JSModuleEnvironment, from linking on.
    WriteBarrier moduleEnvironment;
    /// What is found stays found; emptied when `mock.module` changes a binding.
    struct ModuleResolutionCache *resolutionCache;
} AbstractModuleRecord;
typedef struct JSModuleRecord { AbstractModuleRecord record; WriteBarrier moduleProgramExecutable; bool hasTLA; } JSModuleRecord;
ModuleResolution AbstractModuleRecord_resolveExport(JSGlobalObject *ctx, AbstractModuleRecord *m, JSAtom exportName), AbstractModuleRecord_resolveImport(JSGlobalObject *ctx, AbstractModuleRecord *m, JSAtom localName);
JSModuleNamespaceObject *AbstractModuleRecord_getModuleNamespace(JSGlobalObject *ctx, AbstractModuleRecord *m);
/// The environment with a slot for each declared name (functions are made, `let` and the like are ValueEmpty), and a check that every import resolves. No instruction runs yet.
bool JSModuleRecord_instantiateDeclarations(JSGlobalObject *ctx, JSModuleRecord *m);
/// The pair behind a resolution. False if the environment has not got the name, which is a mistake after linking.
bool JSModuleEnvironment_lookup(JSModuleEnvironment *e, JSAtom localName, uint32_t *scopeOffset);
JSValue *JSLexicalEnvironment_variableAt(JSLexicalEnvironment *e, uint32_t scopeOffset);
bool JSModuleNamespaceObject_resolve(JSModuleNamespaceObject *o, JSAtom name, JSModuleEnvironment **environment, uint32_t *scopeOffset);
/// The template object of a tagged template is one for each place in the source and each executable: ScriptExecutable::ensureTemplateObjectMap, visited by the executable, so it survives the
/// CodeBlock. JSTemplateObjectDescriptor is the constant that the bytecode has.
JSObject *ScriptExecutable_templateObject(JSGlobalObject *ctx, JSCell *executable, JSCell *descriptor, int32_t endOffset);
/// JSGlobalLexicalEnvironment and JSGlobalObject keep theirs in segments that never move, so code holds the address of a slot.
JSValue *JSSegmentedVariableObject_variableAt(JSScope *scope, uint32_t scopeOffset);

/// JSCallee, JSFunction. Bit 0 of `executableOrRareData` says that it is a FunctionRareData.
typedef struct JSCallee { JSObject object; JSScope *scopeChain; } JSCallee;
typedef struct JSFunction { JSObject object; JSScope *scopeChain; uintptr_t executableOrRareData; } JSFunction;
_Static_assert(sizeof(JSFunction) == 32, "as in JavaScriptCore");
typedef struct FunctionRareData {
    JSCell cell;
    /// ObjectAllocationProfileWithPrototype: what `new` of this function makes.
    struct { LocalAllocator *allocator; Structure *structure; JSObject *prototype; } objectAllocationProfile;
    InlineWatchpointSet allocationProfileWatchpointSet;
    struct { StructureID structureID; } internalFunctionAllocationProfile;
    StructureID boundFunctionStructureID;
    JSCell *executable;
    JSFunction *generatorBodyFunction;
    struct AllocationProfileClearingWatchpoint *allocationProfileClearingWatchpoint;
    uint8_t reifiedBits;
} FunctionRareData;

/// The letters: StringImpl. Counted by itself, only on the thread of the runtime; a compiler thread reads letters of an atom that its plan holds.
typedef struct StringImpl { uint32_t refCount, length; const void *data; uint32_t hashAndFlags; JSAtom atom; void *owner; } StringImpl;
/// hashAndFlags: who owns the letters in bits 0 and 1 (one of four numbers, not two flags), then the flags, the hash from bit 8 on. refCount goes in steps of 2; its bit 0 says that the
/// letters are static and are never counted down to nothing.
enum {
    StringImpl_BufferInternal = 0, StringImpl_BufferOwned = 1, StringImpl_BufferSubstring = 2, StringImpl_BufferExternal = 3, StringImpl_bufferOwnershipMask = 3,
    StringImpl_flagIs8Bit = 1 << 2, StringImpl_flagDidReportCost = 1 << 3, StringImpl_flagIsAtom = 1 << 4, StringImpl_flagIsSymbol = 1 << 5, StringImpl_flagCount = 8,
    StringImpl_refCountFlagIsStatic = 1, StringImpl_refCountIncrement = 2,
};
typedef struct JSString { JSCell cell; uintptr_t fiber; } JSString;
enum { isRopeInPointer = 1, isSubstringInPointer = 2, is8BitInPointer = 4, maxLengthForOnStackResolve = 2048, s_maxInternalRopeLength = 3 };
/// The length and two addresses of 48 bits in 16 bytes. The first fiber stands in JSString.fiber beside the three bits.
typedef struct JSRopeString { JSString string; uint32_t length, fiber1Lower; uint16_t fiber1Upper, fiber2Lower; uint32_t fiber2Upper; } JSRopeString;
_Static_assert(sizeof(JSString) == 16 && sizeof(JSRopeString) == 32, "as in JavaScriptCore");
/// The rope becomes a plain text in place. NULL without memory, an exception is thrown.
StringImpl *JSString_resolveRope(JSGlobalObject *ctx, JSString *s);
/// The atom if the letters are one already, else 0 (tryGetValueImpl on any thread).
JSAtom JSString_tryGetAtomConcurrently(const JSString *s);

/// JSArrayBufferView: `vector` and `length` are what compiled code reads. The mode is a set of bits, and compiled code tests the bits, so the numbers are a contract. A detached view has a buffer
/// and no vector. Raw `length` and `byteOffset` hold only if (mode & resizabilityAndAutoLengthMask) <= isGrowableSharedMode; for the others both are worked out from the buffer at each question.
enum {
    isAutoLengthMode = 0x01, isGrowableSharedMode = 0x02, isResizableNonSharedMode = 0x04, isHavingArrayBufferMode = 0x08, isTypedArrayMode = 0x10, isWastefulTypedArrayMode = 0x40,
    isDataViewMode = 0x80, isResizableOrGrowableSharedMode = 0x06, resizabilityAndAutoLengthMask = 0x07,
};
typedef enum TypedArrayMode {
    /// Letters of its own in an Auxiliary cell, up to fastSizeLimit bytes; the view keeps them alive.
    FastTypedArray = 0x10,
    /// A malloc of its own, freed by the view's finalizer.
    OversizeTypedArray = 0x30,
    /// The memory is that of an ArrayBuffer, whose address lies in the IndexingHeader of the butterfly.
    WastefulTypedArray = 0x58, GrowableSharedWastefulTypedArray = 0x5a, GrowableSharedAutoLengthWastefulTypedArray = 0x5b, ResizableNonSharedWastefulTypedArray = 0x5c,
    ResizableNonSharedAutoLengthWastefulTypedArray = 0x5d,
    /// JSDataView: the ArrayBuffer in a field.
    DataViewMode = 0x88, GrowableSharedDataViewMode = 0x8a, GrowableSharedAutoLengthDataViewMode = 0x8b, ResizableNonSharedDataViewMode = 0x8c, ResizableNonSharedAutoLengthDataViewMode = 0x8d,
} TypedArrayMode;
enum { JSArrayBufferView_fastSizeLimit = 1000 };
static inline bool canUseArrayBufferViewRawFieldsDirectly(uint8_t mode) { return (mode & resizabilityAndAutoLengthMask) <= isGrowableSharedMode; }
typedef struct JSArrayBufferView { JSObject object; void *vector; size_t length, byteOffset; uint8_t mode; } JSArrayBufferView;
typedef struct JSDataView { JSArrayBufferView view; ArrayBuffer *buffer; } JSDataView;
/// The buffer of a view that has none yet is made here (slowDownAndWasteMemory): the mode becomes WastefulTypedArray.
ArrayBuffer *JSArrayBufferView_possiblySharedBuffer(JSGlobalObject *ctx, JSArrayBufferView *view);

/// GenericArgumentsImpl is the base of both: `modifiedArgumentsDescriptor` comes first, one byte for each index, NULL until defineProperty or delete touches one.
typedef struct DirectArguments { JSObject object; void *modifiedArgumentsDescriptor; JSFunction *callee; uint32_t length, minCapacity; void *mappedArguments; JSValue storage[]; } DirectArguments;
typedef struct ScopedArguments { JSObject object; void *modifiedArgumentsDescriptor; bool overrodeThings, hasUnmappedArgument; uint32_t totalLength; JSFunction *callee; struct ScopedArgumentsTable *table; JSLexicalEnvironment *scope; JSValue *storage; } ScopedArguments;

/// `callee` is NULL once the special properties are real ones. `length` is an ordinary property, always at this offset.
typedef struct ClonedArguments { JSObject object; JSFunction *callee; } ClonedArguments;
enum { clonedArgumentsLengthPropertyOffset = firstOutOfLineOffset };
typedef struct ScopedArgumentsTable { JSCell cell; uint32_t length; bool locked; uint32_t *arguments; InlineWatchpointSet **watchpointSets; } ScopedArgumentsTable;

/// ArrayBuffer: counted, not a cell; its JSArrayBuffer is `wrapper`, held weakly. Views read `vector`, not `data`. The size of a shared buffer that grows lies in `shared`, which several runtimes have.
/// `incomingReferences` are the views, held weakly (GCIncomingRefCounted): detaching and resizing go through all of them, set their `vector`, `length` and `byteOffset`, and then fire
/// `detachingWatchpointSet`, which compiled code relies on when it does not ask. A pinned or locked buffer is copied by `transfer` instead of detached.
typedef struct SharedArrayBufferContents { _Atomic uint32_t refCount; void *data; _Atomic size_t sizeInBytes; size_t maxByteLength; bool hasMaxByteLength; void (*destructor)(void *opaque_, void *data); void *opaque_; } SharedArrayBufferContents;
struct ArrayBuffer {
    uint32_t refCount, pinCount;
    void *data;
    size_t sizeInBytes, maxByteLength;
    SharedArrayBufferContents *shared;
    bool hasMaxByteLength, isWasmMemory;
    InlineWatchpointSet detachingWatchpointSet;
    WeakImpl *wrapper;
    void (*destructor)(void *opaque_, void *data);
    void *opaque_;
    struct { JSCell **cells; uint32_t count, capacity; } incomingReferences;
};
void ArrayBuffer_notifyDetaching(VM *vm, ArrayBuffer *buffer);

/// StructureRareData. `previousOrRareData` of a structure leads here, and the structure behind it is `previousID` then.
typedef enum CachedPropertyNamesKind { EnumerableStrings, Strings, Symbols, StringsAndSymbols, numberOfCachedPropertyNames } CachedPropertyNamesKind;
/// ToStringProperty is JavaScriptCore's CachedSpecialPropertyKey::ToString.
typedef enum CachedSpecialPropertyKey { ToStringTag, ToStringProperty, ValueOf, ToPrimitive, ToJSON, numberOfCachedSpecialPropertyKeys } CachedSpecialPropertyKey;
/// `value` holds as long as neither has fired: `missWatchpoints`, a list with one CachedSpecialPropertyAdaptiveStructureWatchpoint for each structure on the chain that has not got the name, and
/// `equivalenceWatchpoint`, for the value where it was found. A watchpoint whose structure made a harmless transition moves on to the new one; any other clears `value`.
typedef struct SpecialPropertyCacheEntry { void *missWatchpoints, *equivalenceWatchpoint; JSValue value; } SpecialPropertyCacheEntry;
typedef struct SpecialPropertyCache { SpecialPropertyCacheEntry cache[numberOfCachedSpecialPropertyKeys]; } SpecialPropertyCache;
struct StructureRareData {
    JSCell cell;
    /// Bit 0: valid only if the chain of prototypes is walked and compared.
    uintptr_t cachedPropertyNameEnumeratorAndFlag;
    void *cachedPropertyNameEnumeratorWatchpoints;
    /// NULL, the sentinel "asked once", or the names.
    JSCellButterfly *cachedPropertyNames[numberOfCachedPropertyNames];
    /// PropertyOffset to WatchpointSet.
    void *replacementWatchpointSets;
    SpecialPropertyCache *specialPropertyCache;
    /// One for all structures that came from constructors of one executable; each holds a count.
    struct SharedPolyProtoWatchpoint *polyProtoWatchpoint;
    StructureID previousID;
    PropertyOffset maxOffset, transitionOffset;
    /// The second is a TriState, TriState_Indeterminate at first.
    uint32_t activeReplacementWatchpointSet : 30, cachedHasDefaultToPrimitiveFastAndNonObservable : 2;
};

/// JSInternalFieldObjectImpl: generators, iterators, proxies, wrappers. DFG reads and writes a field by its number, with a barrier. JSPromise and DateInstance are not of this kind.
typedef struct JSInternalFieldObject { JSObject object; JSValue internalFields[]; } JSInternalFieldObject;
/// JSWrapperObject (Number, String, Boolean, Symbol, BigInt objects), JSArrayIterator, JSStringIterator (its index is -1 once it is done), JSMapIterator, JSSetIterator, JSIteratorHelper.
/// A field that is written by nobody at the birth has the value of `initialValues` of its class: numbers 0, null, or ValueEmpty for `Storage`.
enum { JSWrapperObject_WrappedValue, JSWrapperObject_numberOfInternalFields };
enum { JSArrayIterator_Index, JSArrayIterator_IteratedObject, JSArrayIterator_Kind, JSArrayIterator_numberOfInternalFields };
enum { JSStringIterator_Index, JSStringIterator_IteratedString, JSStringIterator_numberOfInternalFields };
enum { JSMapIterator_Entry, JSMapIterator_IteratedObject, JSMapIterator_Storage, JSMapIterator_Kind, JSMapIterator_numberOfInternalFields };
enum { JSSetIterator_Entry, JSSetIterator_IteratedObject, JSSetIterator_Storage, JSSetIterator_Kind, JSSetIterator_numberOfInternalFields };
enum { JSIteratorHelper_Generator, JSIteratorHelper_UnderlyingIterator, JSIteratorHelper_numberOfInternalFields };
enum { JSRegExpStringIterator_RegExp, JSRegExpStringIterator_String, JSRegExpStringIterator_Flags, JSRegExpStringIterator_numberOfInternalFields };
enum { JSRegExpStringIterator_Global = 1 << 0, JSRegExpStringIterator_FullUnicode = 1 << 1, JSRegExpStringIterator_Done = 1 << 2 };
enum { JSWrapForValidIterator_IteratedIterator, JSWrapForValidIterator_IteratedNextMethod, JSWrapForValidIterator_numberOfInternalFields };
typedef enum IterationKind { IterationKind_Keys, IterationKind_Values, IterationKind_Entries } IterationKind;
/// JSGenerator, JSAsyncGenerator: behind the fields lie the places that live across a `yield` or `await`. A state of 0 or more is the number of the place to go on at.
enum { JSGenerator_State, JSGenerator_Next, JSGenerator_This, JSGenerator_numberOfInternalFields };
enum { JSGenerator_Completed = -1, JSGenerator_Executing = -2, JSGenerator_Init = 0 };
enum { JSGenerator_NormalMode, JSGenerator_ReturnMode, JSGenerator_ThrowMode };
/// JSAsyncFunctionGenerator, the state of an `async` function: a type of its own with one field more, the promise or context that it settles.
enum { JSAsyncFunctionGenerator_State, JSAsyncFunctionGenerator_Next, JSAsyncFunctionGenerator_This, JSAsyncFunctionGenerator_Context, JSAsyncFunctionGenerator_numberOfInternalFields };
/// The body is called with these, `this` first: four arguments and `this`. The frame is not one of them.
enum { JSGeneratorArgument_ThisValue, JSGeneratorArgument_Generator, JSGeneratorArgument_State, JSGeneratorArgument_Value, JSGeneratorArgument_ResumeMode };
enum {
    JSAsyncGenerator_State, JSAsyncGenerator_Next, JSAsyncGenerator_This, JSAsyncGenerator_Queue, JSAsyncGenerator_ResumeValue, JSAsyncGenerator_ResumeMode, JSAsyncGenerator_ResumePromise,
    JSAsyncGenerator_CachedDriverResult, JSAsyncGenerator_CachedDriverResultTarget, JSAsyncGenerator_numberOfInternalFields
};
/// AsyncGeneratorState: those of JSGenerator, and DrainingQueue. A suspended one keeps why in the lower two bits of its state (reasonMask, reasonShift) and the place above them.
enum { JSAsyncGenerator_DrainingQueue = -3, JSAsyncGenerator_reasonMask = 3, JSAsyncGenerator_reasonShift = 2 };
enum { JSAsyncGenerator_Await, JSAsyncGenerator_Yield, JSAsyncGenerator_YieldNoAwait };
enum { JSAsyncGenerator_EmptyMode = -1 };
/// JSAsyncFromSyncIterator has fields of its own: `syncIterator` with the IterationMode (profile.h) in its upper 16 bits, `target` with a bool there: close the iterator if it is rejected.
typedef struct JSAsyncFromSyncIterator { JSObject object; uint64_t syncIteratorAndMode; JSValue nextMethod; uint64_t targetAndCloseOnRejection; JSValue cachedResult; } JSAsyncFromSyncIterator;
/// JSSentinel, type SentinelType: what stands in the place of an iterator while a loop goes over a list, a map, a set or an async generator by itself. The loop knows by the identity of the cell
/// what to do for the next step, in every tier, so an exit between next, done and value finds the same one. They live as long as the runtime.
typedef enum FastSentinel {
    fastArrayValuesSentinel, fastArrayKeysSentinel, fastArrayEntriesSentinel, fastMapKeysSentinel, fastMapValuesSentinel, fastMapEntriesSentinel, fastSetValuesSentinel, fastSetEntriesSentinel,
    fastAsyncGeneratorSentinel, numberOfFastSentinels
} FastSentinel;
JSCell *VM_fastSentinel(VM *vm, FastSentinel which);
/// ProxyObject: the fields Target and Handler, then where the handler keeps each trap, one byte: an offset, ProxyHandlerOffset_hasNoTrap or ..._needsFullLookup.
enum { ProxyObject_Target, ProxyObject_Handler, ProxyObject_numberOfInternalFields };
typedef enum HandlerTrap {
    HandlerTrap_Has, HandlerTrap_Get, HandlerTrap_GetOwnPropertyDescriptor, HandlerTrap_OwnKeys, HandlerTrap_Set, HandlerTrap_Apply, HandlerTrap_DefineProperty, HandlerTrap_DeleteProperty,
    HandlerTrap_PreventExtensions, HandlerTrap_IsExtensible, HandlerTrap_SetPrototypeOf, HandlerTrap_GetPrototypeOf, HandlerTrap_Construct, numberOfCachedHandlerTrapsOffsets
} HandlerTrap;
enum { ProxyHandlerOffset_hasNoTrap = 254, ProxyHandlerOffset_needsFullLookup = 255 };
typedef struct ProxyObject { JSObject object; JSValue internalFields[ProxyObject_numberOfInternalFields]; StructureID handlerStructureID, handlerPrototypeStructureID; uint8_t handlerTrapsOffsetsCache[numberOfCachedHandlerTrapsOffsets]; } ProxyObject;

/// JSPromise. `packed` has an address in its lower 48 bits and the flags in its upper 16; what both words mean depends on the flags:
///   settled                       `slot` is the value or the reason
///   pending, InlineReaction_None  the address is the newest JSPromiseReaction, or NULL
///   pending, another kind         one reaction lies in the promise itself: the address is the promise that it settles, or NULL, and `slot` the handler or the context
typedef struct JSPromise { JSObject object; uint64_t packed; JSValue slot; } JSPromise;
typedef enum JSPromiseStatus { JSPromise_Pending, JSPromise_Fulfilled, JSPromise_Rejected } JSPromiseStatus;
typedef enum InlineReactionKind { InlineReaction_None, InlineReaction_InternalMicrotask, InlineReaction_FulfillHandler, InlineReaction_RejectHandler } InlineReactionKind;
enum {
    JSPromise_flagsShift = 48, JSPromise_stateMask = 0x3, JSPromise_isHandledFlag = 0x4, JSPromise_isFirstResolvingFunctionCalledFlag = 0x8, JSPromise_inlineReactionKindMask = 0x30,
    JSPromise_inlineReactionKindShift = 4, JSPromise_inlineReactionMicrotaskMask = 0x3fc0, JSPromise_inlineReactionMicrotaskShift = 6,
    /// Bun's JavaScriptCore: the reaction in the promise itself is an InternalMicrotask that needs no cell for its argument, and the address is its async context.
    JSPromise_inlineReactionAsyncContextFlag = 0x4000,
};
static inline uint16_t JSPromise_flags(const JSPromise *p) { return (uint16_t)(p->packed >> JSPromise_flagsShift); }
static inline JSCell *JSPromise_pointer(const JSPromise *p) { return (JSCell *)(uintptr_t)(p->packed & ((UINT64_C(1) << JSPromise_flagsShift) - 1)); }
/// JSPromiseReaction. `next` is packed as in a promise, with a number of 8 bits above: which built-in step runs. The slim one has a handler or a context, the full one all three.
/// The async context (patch 0001) takes no field of its own; it lies where Bun's JavaScriptCore puts it, and TypeInfoPerCellBit says so:
///   slim, a built-in step (the number in `next` is not 0)   the bit: `promise` is the async context, there is no promise
///   slim, a handler (the number is 0)                       the bit: the handler is for the fulfilled case. With a context there is no slim one of this kind
///   full                                                    the bit: `context` is the async context
/// Whoever runs a reaction puts the context in, and takes it out again whether the step returns or throws. When an inline reaction becomes one of a list, the context moves with it.
typedef struct JSPromiseReaction { JSCell cell; JSValue promise; uint64_t next; } JSPromiseReaction;
typedef struct JSSlimPromiseReaction { JSPromiseReaction base; JSValue handlerOrContext; } JSSlimPromiseReaction;
typedef struct JSFullPromiseReaction { JSPromiseReaction base; JSValue onFulfilled, onRejected, context; } JSFullPromiseReaction;

/// JSMap, JSSet (JSOrderedHashTable). `storage` is NULL until the first entry. It is a JSCellButterfly whose places hold numbers as int32 values, but for keys and values:
///
///     0 alive entries   1 deleted entries   2 capacity, a power of two   3 the entry that an iterator is at, for the length of one step
///     4 ...             one place for each bucket (as many as the capacity): the index of the newest key in its chain, or ValueEmpty
///     behind them       entries in the order of insertion: key, value (a map only), index of the next key in the chain
///     the last place    ValueEmpty, so that a walk may read one behind the last entry
///
/// A deleted key is VM_orderedHashTableDeletedValue(). There is room for half the capacity in entries, from 65,536 on for three quarters; then a new storage takes its place.
/// The old one stays for iterators: place 0 becomes the address of the new one, place 1 the number of deleted entries, and from place 2 on their numbers in order. After clear()
/// place 1 is JSOrderedHashTable_ClearedTableSentinel. An iterator that meets an old storage goes on in the new one, less the deleted entries in front of it.
typedef struct JSOrderedHashTable { JSObject object; JSCellButterfly *storage; } JSOrderedHashTable, JSMap, JSSet;
enum {
    JSOrderedHashTable_aliveEntryCountIndex = 0, JSOrderedHashTable_nextTableIndex = 0, JSOrderedHashTable_deletedEntryCountIndex = 1, JSOrderedHashTable_capacityIndex = 2,
    JSOrderedHashTable_deletedEntriesStartIndex = 2, JSOrderedHashTable_iterationEntryIndex = 3, JSOrderedHashTable_hashTableStartIndex = 4, JSOrderedHashTable_ClearedTableSentinel = -1,
    JSOrderedHashTable_InvalidTableIndex = -1, JSOrderedHashTable_InitialCapacity = 8, JSOrderedHashTable_LargeCapacity = 65536, JSMap_EntrySize = 3, JSSet_EntrySize = 2,
};
static inline uint32_t JSOrderedHashTable_dataCapacity(uint32_t capacity) { return capacity < JSOrderedHashTable_LargeCapacity ? capacity / 2 : capacity / 4 * 3; }
static inline uint32_t JSOrderedHashTable_dataTableStartIndex(uint32_t capacity) { return JSOrderedHashTable_hashTableStartIndex + capacity; }
static inline uint32_t JSOrderedHashTable_tableSize(uint32_t capacity, uint32_t entrySize) { return JSOrderedHashTable_dataTableStartIndex(capacity) + JSOrderedHashTable_dataCapacity(capacity) * entrySize + 1; }
/// The sentinel is an empty storage: an iterator that has it is done, and nodes that ask a map without storage get it.
JSCell *VM_orderedHashTableDeletedValue(VM *vm), *VM_orderedHashTableSentinel(VM *vm);
/// The key as it is stored (-0 as 0, whole doubles as int32, a rope made plain), and its hash. An exception without memory.
JSValue normalizeMapKey(JSGlobalObject *ctx, JSValue key);
uint32_t jsMapHash(JSGlobalObject *ctx, JSValue normalizedKey);

/// JSWeakMap, JSWeakSet (WeakMapImpl): open places, a power of two. Empty is 0; a key that was removed or has died is WeakMapBucket_deletedKey, and its value ValueEmpty.
/// A new one points to an empty buffer that all share, with capacity 1, never to NULL. Its first four places lie in the object itself and are not cleared at the birth; a buffer behind that is malloc'd.
/// Values are marked by an output constraint, only while both the map and the key are marked: the map asks, never the key.
#define WeakMapBucket_deletedKey ((JSValue)-3)
typedef struct WeakMapBucket { JSValue key, value; } WeakMapBucket;
typedef struct WeakSetBucket { JSValue key; } WeakSetBucket;
enum { WeakMapImpl_initialCapacity = 4, WeakMapImpl_emptyCapacity = 1 };
extern const uint64_t emptyWeakMapBuffer[2];
typedef struct JSWeakMap { JSObject object; WeakMapBucket *buffer; uint32_t capacity, keyCount, deleteCount; _Alignas(8) WeakMapBucket inlineStorage[WeakMapImpl_initialCapacity]; } JSWeakMap;
typedef struct JSWeakSet { JSObject object; WeakSetBucket *buffer; uint32_t capacity, keyCount, deleteCount; _Alignas(8) WeakSetBucket inlineStorage[WeakMapImpl_initialCapacity]; } JSWeakSet;
/// What both have in common.
typedef struct WeakMapImpl { JSObject object; void *buffer; uint32_t capacity, keyCount, deleteCount; } WeakMapImpl;
/// JSWeakObjectRef: `lastAccessVersion` is the number of the job in which it was made or last read. As long as the VM is in that job the value is marked as if it were strong; the end of a collection
/// clears it if it is not marked.
typedef struct JSWeakObjectRef { JSObject object; uintptr_t lastAccessVersion; JSCell *value; } JSWeakObjectRef;

/// PlainGregorianDateTime: a broken-down time in one word. 0: never worked out. PlainGregorianDateTime_staleMarker: of another time value. A day of 0 says both.
typedef uint64_t PlainGregorianDateTime;
enum {
    PlainGregorianDateTime_yearOffset = 43, PlainGregorianDateTime_monthOffset = 39, PlainGregorianDateTime_monthDayOffset = 34, PlainGregorianDateTime_weekDayOffset = 31,
    PlainGregorianDateTime_hourOffset = 26, PlainGregorianDateTime_minuteOffset = 20, PlainGregorianDateTime_secondOffset = 14, PlainGregorianDateTime_utcOffsetInMinuteOffset = 1,
    PlainGregorianDateTime_isDSTOffset = 0, PlainGregorianDateTime_yearWidth = 21, PlainGregorianDateTime_monthWidth = 4, PlainGregorianDateTime_monthDayWidth = 5,
    PlainGregorianDateTime_weekDayWidth = 3, PlainGregorianDateTime_hourWidth = 5, PlainGregorianDateTime_minuteWidth = 6, PlainGregorianDateTime_secondWidth = 6,
    PlainGregorianDateTime_utcOffsetInMinuteWidth = 13, PlainGregorianDateTime_staleMarker = 1,
};
/// DateInstance: the time value (a NaN for an invalid date), and its parts in local time and in UTC. The year (at the top) and the offset are signed.
typedef struct DateInstance { JSObject object; double internalNumber; PlainGregorianDateTime cachedGregorianDateTime, cachedGregorianDateTimeUTC; } DateInstance;

/// JSBoundFunction: a JSFunction whose executable is the thunk of bound calls. More than three bound arguments lie in a JSCellButterfly in boundArgs[0].
enum { JSBoundFunction_maxEmbeddedArgs = 3 };
typedef struct JSBoundFunction {
    JSFunction function;
    JSObject *targetFunction;
    JSValue boundThis, boundArgs[JSBoundFunction_maxEmbeddedArgs];
    JSString *nameMayBeNull;
    /// A NaN until somebody asks for it.
    double length;
    uint32_t boundArgsLength;
    uint8_t canConstruct;
    bool isTainted;
} JSBoundFunction;

/// JSPropertyNameEnumerator, the names for `for (name in object)`, never changed once it is made: first the indices up to `indexedLength`, then the names of the object itself, which hold
/// for every object with `cachedStructureIDForNames`, then those of its prototypes. With `cachedStructureIDForNamesAndOffsets` the name i lies at the place i as well.
typedef struct JSPropertyNameEnumerator {
    JSCell cell;
    JSString **cachedPropertyNamesVector;
    StructureID cachedStructureIDForNames, cachedStructureIDForNamesAndOffsets;
    uint32_t indexedLength, endStructurePropertyIndex, endGenericPropertyIndex, cachedInlineCapacity, flags;
} JSPropertyNameEnumerator;
enum {
    JSPropertyNameEnumerator_InitMode = 0, JSPropertyNameEnumerator_IndexedMode = 1 << 0, JSPropertyNameEnumerator_GenericMode = 1 << 1, JSPropertyNameEnumerator_OwnStructureMode = 1 << 2,
    JSPropertyNameEnumerator_HasSeenOwnStructureModeStructureMismatch = 1 << 3,
};

/// Symbol. JSBigInt: sign and size, digits of 64 bits, the lowest first, no zero at the top; zero has no digits. TypeInfoPerCellBit says that it is negative.
typedef struct Symbol { JSCell cell; StringImpl *symbolImpl; JSString *description, *string; } Symbol;
typedef struct JSBigInt { JSCell cell; uint32_t length, hash; uint64_t data[]; } JSBigInt;

/// WeakRandom, for Math.random: compiled code does the step by itself. x = low, y = high: low = y; x ^= x << 23; x ^= x >> 17; high = x ^ y ^ (y >> 26). The number is the lower 53 bits of
/// high + low (the new ones), divided by 2^53.
typedef struct WeakRandom { uint32_t seed; uint64_t low, high; } WeakRandom;
WeakRandom *JSGlobalObject_weakRandom(JSGlobalObject *ctx);

/// Caches of the VM that nodes read. HasOwnPropertyCache is emptied behind every collection; NumericStrings loses its cells behind a full one, but for those of 0 to 9, and keeps the letters.
typedef struct NumericStrings_StringWithJSString { StringImpl *value; JSString *jsString; } NumericStrings_StringWithJSString;
typedef struct NumericStrings_IntCacheEntry { int32_t key; StringImpl *value; JSString *jsString; } NumericStrings_IntCacheEntry;
typedef struct NumericStrings_DoubleCacheEntry { double key; StringImpl *value; JSString *jsString; } NumericStrings_DoubleCacheEntry;
typedef struct NumericStrings_UnsignedCacheEntry { uint32_t key; StringImpl *value; } NumericStrings_UnsignedCacheEntry;
enum { NumericStrings_cacheSize = 1024, NumericStrings_doubleCacheSize = 4096 };
typedef struct NumericStrings {
    /// By the number itself below 1,024, else by its hash.
    NumericStrings_StringWithJSString smallIntCache[NumericStrings_cacheSize];
    NumericStrings_IntCacheEntry intCache[NumericStrings_cacheSize];
    NumericStrings_UnsignedCacheEntry unsignedCache[NumericStrings_cacheSize];
    /// The 4,096 places are made with the first number that is not whole. Place: the lower half of its bits ^ the upper one.
    NumericStrings_DoubleCacheEntry *doubleCache;
} NumericStrings;
/// The place is (structureID + hash of the name) & (HasOwnPropertyCache_size - 1).
enum { HasOwnPropertyCache_size = 2048 };
typedef struct HasOwnPropertyCache_Entry { StringImpl *impl; StructureID structureID; bool result; } HasOwnPropertyCache_Entry;
/// One for each place that joins a name out of a constant and a key (`"on" + key`). Belongs to a CodeBlock.
typedef struct ConcatKeyAtomStringCache { CodeBlock *owner; struct { JSString *key, *value; } quickCache0, quickCache1; HashMap *cache; uint8_t mode; Lock lock; } ConcatKeyAtomStringCache;
enum { ConcatKeyAtomStringCache_Variable0, ConcatKeyAtomStringCache_Variable1, ConcatKeyAtomStringCache_Variable2, ConcatKeyAtomStringCache_Megamorphic, ConcatKeyAtomStringCache_maxCapacity = 64, ConcatKeyAtomStringCache_maxStringLengthForCache = 64 };
NumericStrings *VM_numericStrings(VM *vm);
HasOwnPropertyCache_Entry *VM_ensureHasOwnPropertyCache(VM *vm);
/// SmallStrings: the 256 texts of one letter. They live as long as the runtime.
JSString *const *VM_singleCharacterStrings(VM *vm);
#endif
