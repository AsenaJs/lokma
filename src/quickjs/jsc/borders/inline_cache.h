/// Border of block 1: inline caches. From the behaviour of bytecode/PropertyInlineCache.h (StructureStubInfo.h until 2025), InlineCacheHandler.h, InlineCacheCompiler.h, AccessCase.h,
/// Repatch.h, PropertyInlineCacheSummary.h, PropertyInlineCacheClearingWatchpoint.h, GetByStatus.h, GetByVariant.h, PutByStatus.h, PutByVariant.h, InByStatus.h, DeleteByStatus.h,
/// InstanceOfStatus.h, CheckPrivateBrandStatus.h, SetPrivateBrandStatus.h, ICStatusMap.h, RecordedStatuses.h, StructureSet.h, runtime/CacheableIdentifier.h, MegamorphicCache.h
/// (two-clause BSD).
///
/// HandlerPropertyInlineCache, for Baseline and DFG: the code of the place never changes, it walks a list of handlers. RepatchingPropertyInlineCache, for FTL: the first bytes of the
/// place are written anew, and behind them one stub holds all cases.
#ifndef LOKMA_INLINE_CACHE_H
#define LOKMA_INLINE_CACHE_H
#include "assembler.h"
#include "profile.h"

#define FOR_EACH_PROPERTY_INLINE_CACHE_ACCESS_TYPE(V) \
    V(GetById) V(GetByIdWithThis) V(GetByIdDirect) V(GetByVal) V(GetByValWithThis) V(PutByIdStrict) V(PutByIdSloppy) V(PutByIdDirectStrict) V(PutByIdDirectSloppy) \
    V(PutByValStrict) V(PutByValSloppy) V(PutByValDirectStrict) V(PutByValDirectSloppy) V(DefinePrivateNameByVal) V(DefinePrivateNameById) V(SetPrivateNameByVal) V(SetPrivateNameById) \
    V(InById) V(InByVal) V(HasPrivateName) V(HasPrivateBrand) V(InstanceOf) V(DeleteByIdStrict) V(DeleteByIdSloppy) V(DeleteByValStrict) V(DeleteByValSloppy) V(GetPrivateName) \
    V(GetPrivateNameById) V(CheckPrivateBrand) V(SetPrivateBrand)
typedef enum AccessType {
#define LOKMA_ONE(name) AccessType_##name,
    FOR_EACH_PROPERTY_INLINE_CACHE_ACCESS_TYPE(LOKMA_ONE)
#undef LOKMA_ONE
    numberOfAccessTypes
} AccessType;
typedef enum CacheType { CacheType_Unset, CacheType_GetByIdSelf, CacheType_GetByIdPrototype, CacheType_PutByIdReplace, CacheType_InByIdSelf, CacheType_Stub, CacheType_ArrayLength, CacheType_StringLength } CacheType;

#define FOR_EACH_IC_TYPED_ARRAY(V) V(Int8) V(Uint8) V(Uint8Clamped) V(Int16) V(Uint16) V(Int32) V(Uint32) V(Float16) V(Float32) V(Float64)
#define FOR_EACH_ACCESS_CASE_TYPE(V) \
    V(Load) V(LoadMegamorphic) V(LoadMegamorphicGetter) V(Transition) V(StoreMegamorphic) V(Delete) V(DeleteNonConfigurable) V(DeleteMiss) V(Replace) V(Miss) V(GetGetter) V(Getter) V(Setter) \
    V(CustomValueGetter) V(CustomAccessorGetter) V(CustomValueSetter) V(CustomAccessorSetter) V(IntrinsicGetter) V(InHit) V(InMiss) V(InMegamorphic) V(ArrayLength) V(StringLength) \
    V(DirectArgumentsLength) V(ScopedArgumentsLength) V(RegExpLastIndexLoad) V(RegExpLastIndexStore) V(ArrayLengthStore) V(ModuleNamespaceLoad) V(ProxyObjectIn) V(ProxyObjectLoad) \
    V(ProxyObjectStore) V(InstanceOfHit) V(InstanceOfMiss) V(InstanceOfMegamorphic) V(CheckPrivateBrand) V(SetPrivateBrand) V(IndexedProxyObjectLoad) V(IndexedMegamorphicLoad) \
    V(IndexedInt32Load) V(IndexedDoubleLoad) V(IndexedContiguousLoad) V(IndexedArrayStorageLoad) V(IndexedScopedArgumentsLoad) V(IndexedDirectArgumentsLoad) V(IndexedStringLoad) \
    V(IndexedNoIndexingMiss) V(IndexedUndefinedKeyLoad) V(IndexedUndefinedKeyMiss) V(IndexedNullKeyLoad) V(IndexedNullKeyMiss) V(IndexedTrueKeyLoad) V(IndexedTrueKeyMiss) \
    V(IndexedFalseKeyLoad) V(IndexedFalseKeyMiss) V(IndexedUndefinedKeyReplace) V(IndexedUndefinedKeyTransition) V(IndexedNullKeyReplace) V(IndexedNullKeyTransition) \
    V(IndexedTrueKeyReplace) V(IndexedTrueKeyTransition) V(IndexedFalseKeyReplace) V(IndexedFalseKeyTransition) V(IndexedProxyObjectStore) V(IndexedMegamorphicStore) V(IndexedInt32Store) \
    V(IndexedDoubleStore) V(IndexedContiguousStore) V(IndexedArrayStorageStore) V(IndexedInt32Delete) V(IndexedDoubleDelete) V(IndexedContiguousDelete) V(IndexedInt32InHit) \
    V(IndexedDoubleInHit) V(IndexedContiguousInHit) V(IndexedArrayStorageInHit) V(IndexedScopedArgumentsInHit) V(IndexedDirectArgumentsInHit) V(IndexedStringInHit) \
    V(IndexedNoIndexingInMiss) V(IndexedProxyObjectIn) V(IndexedMegamorphicIn)
typedef enum AccessCaseType {
#define LOKMA_ONE(name) AccessCase_##name,
    FOR_EACH_ACCESS_CASE_TYPE(LOKMA_ONE)
#undef LOKMA_ONE
#define LOKMA_ONE(name) \
    AccessCase_IndexedTypedArray##name##Load, AccessCase_IndexedTypedArray##name##Store, AccessCase_IndexedTypedArray##name##In, AccessCase_IndexedResizableTypedArray##name##Load, \
        AccessCase_IndexedResizableTypedArray##name##Store, AccessCase_IndexedResizableTypedArray##name##In,
    FOR_EACH_IC_TYPED_ARRAY(LOKMA_ONE)
#undef LOKMA_ONE
    numberOfAccessCaseTypes
} AccessCaseType;

/// An atom from the bytecode, or an atom or symbol that came as a value: then the cell is visited by the owner of the cache.
typedef struct CacheableIdentifier { uintptr_t bits; } CacheableIdentifier;
JSAtom CacheableIdentifier_uid(CacheableIdentifier i);
static inline bool CacheableIdentifier_isCell(CacheableIdentifier i) { return !(i.bits & 1); }

struct PropertyInlineCache;
/// Several prototypes for one structure: the structures from the base to the holder, or to the end for a miss.
typedef struct PolyProtoAccessChain { _Atomic uint32_t refCount; uint32_t size; StructureID chain[]; } PolyProtoAccessChain;
/// Structures, holders and functions in it are weak: a case with a dead one is thrown away at the end of the collection.
typedef struct AccessCase {
    _Atomic uint32_t refCount;
    uint8_t type;
    bool viaGlobalProxy;
    PropertyOffset offset;
    Structure *structure, *newStructure;
    CacheableIdentifier identifier;
    ObjectPropertyConditionSet *conditionSet;
    PolyProtoAccessChain *polyProtoAccessChain;
    /// ProxyableAccessCase, GetterSetterAccessCase, IntrinsicGetterAccessCase, ModuleNamespaceAccessCase, InstanceOfAccessCase.
    WatchpointSet *additionalSet;
    JSObject *holder;
    /// A module: environment and ScopeOffset, not an address, because DFG asks for them (ModuleNamespaceData). The address is worked out when the handler is made.
    union { struct { const void *customAccessor, *domAttribute; }; JSFunction *intrinsicFunction; JSObject *prototype; struct { JSObject *moduleNamespaceObject; JSCell *moduleEnvironment; uint32_t scopeOffset; }; };
} AccessCase;
bool AccessCase_guardedByStructureCheck(const AccessCase *c, const struct PropertyInlineCache *cache);
bool AccessCase_canReplace(const AccessCase *c, const AccessCase *other), AccessCase_couldStillSucceed(const AccessCase *c);

/// A link of the list. Behind the comparison it does its access and returns, or it jumps to `next->jumpTarget`. The fields up to `uid` lie in the first 48 bytes.
typedef struct InlineCacheHandler {
    _Atomic uint32_t refCount;
    StructureID structureID;
    struct InlineCacheHandler *next;
    const void *callTarget, *jumpTarget;
    /// Index from the object (not negative) or from the butterfly (negative), in words. 0: nothing.
    int32_t encodedOffset;
    int8_t cacheType;
    bool makesJSCalls;
    JSAtom uid;
    union {
        /// polyProtoAccessChainEnd: behind the last one, the handler counts upwards from -length.
        struct { StructureID newStructureID; uint32_t newSize, oldSize, polyProtoAccessChainLength; const StructureID *polyProtoAccessChainEnd; } s2;
        struct { JSCell *holder; JSGlobalObject *globalObject; const void *customAccessor; } s1;
        struct { JSObject *moduleNamespaceObject; JSValue *moduleVariableSlot; } s3;
        struct { JSCell *holder; JSFunction *intrinsicFunction; union { JSGlobalObject *globalObject; uintptr_t intrinsicData; EncodedJSValue intrinsicValue; }; } s4;
        struct { JSCell *name; JSObject *callee; } proxy;
    } u;
    struct PolymorphicAccessJITStubRoutine *stubRoutine;
    AccessCase *accessCase;
    struct PropertyInlineCacheClearingWatchpoint *watchpoint;
} __attribute__((aligned(64))) InlineCacheHandler;
/// Only a handler with `makesJSCalls`: getters, setters, Proxy.
typedef struct InlineCacheHandlerWithJSCall { InlineCacheHandler base; CallLinkInfo callLinkInfo; } InlineCacheHandlerWithJSCall;
void InlineCacheHandler_ref(InlineCacheHandler *h), InlineCacheHandler_deref(InlineCacheHandler *h);

/// The fields of both kinds.
typedef struct PropertyInlineCache {
    CodeOrigin codeOrigin;
    int32_t byIdSelfEncodedOffset;
    StructureID inlineAccessBaseStructureID;
    JSCell *inlineHolder;
    CacheableIdentifier identifier;
    JSGlobalObject *globalObject;
    InlineCacheHandler *handler;
    CallSiteIndex callSiteIndex;
    uint8_t accessType, cacheType, preconfiguredCacheType;
    /// countdown 1: the first miss is looked at. After more than Options.repatchCountForCoolDown of them the place rests, initialCoolDownCount << numberOfCoolDowns misses long, 254 at most.
    uint8_t countdown, repatchCount, numberOfCoolDowns;
    bool resetByGC : 1, tookSlowPath : 1, everConsidered : 1, prototypeIsKnownObject : 1, sawNonCell : 1, propertyIsString : 1, propertyIsInt32 : 1, propertyIsSymbol : 1, canBeMegamorphic : 1, throwsIfAbsent : 1;
    bool isRepatching : 1;
} PropertyInlineCache;
/// `inlinedHandler`: the case that the place asks for by itself, before it goes to `handler`.
typedef struct HandlerPropertyInlineCache { PropertyInlineCache base; const void *slowOperation; InlineCacheHandler *inlinedHandler; } HandlerPropertyInlineCache;
typedef struct PolymorphicAccess { uint32_t size, capacity; AccessCase **list; struct PolymorphicAccessJITStubRoutine *stubRoutine; } PolymorphicAccess;
/// The registers of a place (PropertyInlineCache::Registers).
typedef struct PropertyInlineCacheRegisters { GPRReg baseGPR, valueGPR, extraGPR, extra2GPR, propertyCacheGPR, arrayProfileGPR; } PropertyInlineCacheRegisters;
typedef struct RepatchingPropertyInlineCache {
    PropertyInlineCache base;
    uint8_t *startLocation, *doneLocation, *slowPathStartLocation, *slowPathCallLocation;
    /// The target of slowPathCallLocation, so that a stub can call it after a miss.
    const void *slowOperation;
    PolymorphicAccess *stub;
    struct { StructureID structure; CacheableIdentifier identifier; } *bufferedStructures;
    uint32_t bufferedStructureCount;
    uint8_t bufferingCountdown;
    Lock bufferedStructuresLock;
    RegisterSet usedRegisters;
    PropertyInlineCacheRegisters registers;
} RepatchingPropertyInlineCache;
/// Where Baseline has the values of each kind of place: in the registers of its operation, so that a miss moves nothing (BaselineJITRegisters.h).
typedef struct BaselineICRegisters { PropertyInlineCacheRegisters cache; GPRReg resultGPR, scratch[5]; } BaselineICRegisters;
extern const BaselineICRegisters baselineICRegisters[numberOfAccessTypes];

/// PropertySlot and PutPropertySlot: what a lookup of the engine has found, as far as a cache can use it.
typedef enum PropertySlotType { PropertySlot_Unset, PropertySlot_Value, PropertySlot_Getter, PropertySlot_CustomValue, PropertySlot_CustomAccessor, PropertySlot_ModuleNamespace, PropertySlot_ProxyObject } PropertySlotType;
/// `value`: what the slot holds, not what a getter answers: the value, a GetterSetter or a CustomGetterSetter. A PropertySlot lies on the stack, where the collector finds it.
/// `internalMethodType`: what the lookup is for; a proxy has a trap for each. `thisValue`: whom a trap `get` sees as receiver, ValueEmpty for the object that was asked.
typedef enum InternalMethodType { InternalMethodType_Get, InternalMethodType_HasProperty, InternalMethodType_GetOwnProperty, InternalMethodType_VMInquiry } InternalMethodType;
typedef struct PropertySlot { JSObject *slotBase; PropertyOffset cachedOffset; uint32_t attributes; uint8_t propertyType; bool isCacheable, isTaintedByOpaqueObject; uint8_t internalMethodType; WatchpointSet *watchpointSet; JSCell *moduleEnvironment; uint32_t moduleScopeOffset; const void *customGetter; JSValue value, thisValue; } PropertySlot;
typedef enum PutPropertySlotType { PutPropertySlot_Uncachable, PutPropertySlot_ExistingProperty, PutPropertySlot_NewProperty, PutPropertySlot_Setter, PutPropertySlot_CustomValue, PutPropertySlot_CustomAccessor } PutPropertySlotType;
typedef struct PutPropertySlot { JSObject *base; PropertyOffset offset; uint8_t type; bool isStrictMode, isInitialization; const void *customSetter; } PutPropertySlot;
/// JS_GetPropertyInternal and JS_SetPropertyInternal of quickjs-ng with a slot. ValueException and an exception, or the value.
JSValue JSValue_get(JSGlobalObject *ctx, JSValue base, JSAtom uid, JSValue thisValue, PropertySlot *slot);
bool JSValue_put(JSGlobalObject *ctx, JSValue base, JSAtom uid, JSValue value, JSValue thisValue, PutPropertySlot *slot);

typedef enum InlineCacheAction { GiveUpOnCache, RetryCacheLater, AttemptToCache, PromoteToMegamorphic } InlineCacheAction;
/// Called by the "Optimize" operations behind their lookup. No script runs between the lookup and these.
bool PropertyInlineCache_considerRepatchingCacheBy(VM *vm, CodeBlock *code, Structure *structure, PropertyInlineCache *cache, CacheableIdentifier identifier);
/// `isNonStringPrimitiveKey`: `identifier` came from nonStringPrimitiveKeyForSubscript().
void repatchGetBy(JSGlobalObject *ctx, CodeBlock *code, JSValue base, CacheableIdentifier identifier, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isNonStringPrimitiveKey);
void repatchPutBy(JSGlobalObject *ctx, CodeBlock *code, JSValue base, Structure *oldStructure, CacheableIdentifier identifier, const PutPropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isNonStringPrimitiveKey);
struct DeletePropertySlot;
void repatchDeleteBy(JSGlobalObject *ctx, CodeBlock *code, const struct DeletePropertySlot *slot, JSValue base, Structure *oldStructure, CacheableIdentifier identifier, PropertyInlineCache *cache, AccessType kind);
void repatchArrayDeleteByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind);
void repatchInBy(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier identifier, bool wasFound, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind);
void repatchHasPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier brand, bool wasFound, PropertyInlineCache *cache);
void repatchCheckPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier brand, PropertyInlineCache *cache);
void repatchSetPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, Structure *oldStructure, CacheableIdentifier brand, PropertyInlineCache *cache);
void repatchInstanceOf(JSGlobalObject *ctx, CodeBlock *code, JSValue value, JSValue prototype, PropertyInlineCache *cache, bool wasFound);
void repatchArrayGetByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind);
void repatchArrayPutByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind);
void repatchArrayInByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind);
void PropertyInlineCache_reset(CodeBlock *code, PropertyInlineCache *cache);

/// InlineCacheCompiler.
InlineCacheHandler *InlineCacheCompiler_compileHandler(JSGlobalObject *ctx, CodeBlock *code, HandlerPropertyInlineCache *cache, AccessCase *accessCase);
struct PolymorphicAccessJITStubRoutine *InlineCacheCompiler_compile(JSGlobalObject *ctx, CodeBlock *code, RepatchingPropertyInlineCache *cache, PolymorphicAccess *access);
/// Only megamorphic and indexed handlers. The compiler selects own and prototype loads from the full case.
const void *JITThunks_handlerThunk(VM *vm, AccessCaseType type, AccessType access);

enum {
    MegamorphicCache_loadCachePrimarySize = 2048, MegamorphicCache_loadCacheSecondarySize = 512, MegamorphicCache_storeCachePrimarySize = 2048, MegamorphicCache_storeCacheSecondarySize = 512,
    MegamorphicCache_hasCachePrimarySize = 512, MegamorphicCache_hasCacheSecondarySize = 128, MegamorphicCache_getterCachePrimarySize = 256, MegamorphicCache_getterCacheSecondarySize = 64,
};
typedef struct MegamorphicLoadEntry { JSAtom uid; StructureID structureID; uint16_t epoch; int16_t encodedOffset; JSCell *holder; } MegamorphicLoadEntry;
typedef struct MegamorphicStoreEntry { JSAtom uid; StructureID oldStructureID, newStructureID; uint16_t epoch; int16_t encodedOffset; uint8_t reallocating; } MegamorphicStoreEntry;
typedef struct MegamorphicHasEntry { JSAtom uid; StructureID structureID; uint16_t epoch, result; } MegamorphicHasEntry;
/// `holder` and `encodedOffset` lead to the GetterSetter, not to the getter: another one may be put there without a new structure.
typedef MegamorphicLoadEntry MegamorphicGetterEntry;
/// An entry holds a count on its `uid`, for a miss too: a number of an atom that has died may be given to another name. It lets go of it when the entry is overwritten, moves down from the
/// first table to the second or is thrown away there, when the epochs start again, and with the VM.
/// A miss: `encodedOffset` 0 and `holder` NULL. An own property: `holder` is JSCell_seenMultipleCalleeObjects (1). An offset that does not fit into 16 bits is not entered.
/// One for a VM, made when a cache needs it for the first time. `epoch` goes up when an object that is a prototype changes, and at every collection. 0 is no epoch.
typedef struct MegamorphicCache {
    MegamorphicLoadEntry loadCachePrimaryEntries[MegamorphicCache_loadCachePrimarySize], loadCacheSecondaryEntries[MegamorphicCache_loadCacheSecondarySize];
    MegamorphicStoreEntry storeCachePrimaryEntries[MegamorphicCache_storeCachePrimarySize], storeCacheSecondaryEntries[MegamorphicCache_storeCacheSecondarySize];
    MegamorphicHasEntry hasCachePrimaryEntries[MegamorphicCache_hasCachePrimarySize], hasCacheSecondaryEntries[MegamorphicCache_hasCacheSecondarySize];
    MegamorphicGetterEntry getterCachePrimaryEntries[MegamorphicCache_getterCachePrimarySize], getterCacheSecondaryEntries[MegamorphicCache_getterCacheSecondarySize];
    uint16_t epoch;
} MegamorphicCache;
MegamorphicCache *VM_ensureMegamorphicCache(VM *vm);
void MegamorphicCache_bumpEpoch(MegamorphicCache *c);

/// What DFG's parser gets.
enum { maxAccessVariantListSize = 8 };
typedef struct StructureSet { uint32_t size, capacity; Structure **list; } StructureSet;
typedef enum PutByVariantKind { PutByVariant_NotSet, PutByVariant_Replace, PutByVariant_Transition, PutByVariant_Setter, PutByVariant_CustomAccessorSetter, PutByVariant_Proxy } PutByVariantKind;
/// GetByVariant, PutByVariant, InByVariant, DeleteByVariant, InstanceOfVariant, CheckPrivateBrandVariant and SetPrivateBrandVariant in one struct; the status says which it is.
/// `structureSet`: for PutBy, DeleteBy and SetPrivateBrand the old structures. `isHit`: InstanceOf, and the result of a DeleteBy. `kind`: only PutBy.
/// Everything that a variant points at lies in the Arena and is never changed there: a copy of the struct is a copy. `conditionSet` is not counted by its holder.
typedef struct ICVariant {
    uint8_t kind;
    bool viaGlobalProxy, isHit;
    PropertyOffset offset;
    StructureSet structureSet;
    Structure *newStructure;
    ObjectPropertyConditionSet *conditionSet;
    CallLinkStatus *callLinkStatus;
    JSFunction *intrinsicFunction;
    JSObject *prototype;
    const void *customAccessor;
    CacheableIdentifier identifier;
} ICVariant;
typedef enum ICStatusState {
    ICStatus_NoInformation, ICStatus_Simple, ICStatus_CustomAccessor, ICStatus_Megamorphic, ICStatus_ModuleNamespace, ICStatus_ProxyObject, ICStatus_LikelyTakesSlowPath,
    ICStatus_ObservedTakesSlowPath, ICStatus_MakesCalls, ICStatus_ObservedSlowPathAndMakesCalls
} ICStatusState;
/// InBy and InstanceOf know one slow way only (TakesSlowPath): ICStatus_LikelyTakesSlowPath. More than maxAccessVariantListSize variants, which only merge() could make, are the slow way.
typedef struct ICStatusOfAccess {
    uint8_t state, variantCount;
    bool wasSeenInJIT;
    struct { JSObject *moduleNamespaceObject; JSCell *moduleEnvironment; uint32_t scopeOffset; CacheableIdentifier identifier; } moduleNamespaceData;
    /// Last, because the statuses that code keeps have room for `variantCount` only: ICStatusOfAccess_copy() reads them.
    ICVariant variants[maxAccessVariantListSize];
} ICStatusOfAccess;
typedef ICStatusOfAccess GetByStatus, PutByStatus, InByStatus, DeleteByStatus, InstanceOfStatus, CheckPrivateBrandStatus, SetPrivateBrandStatus;

typedef struct ICStatus { PropertyInlineCache *propertyCache; CallLinkInfo *callLinkInfo; GetByStatus *getStatus; PutByStatus *putStatus; InByStatus *inStatus; DeleteByStatus *deleteStatus; CallLinkStatus *callStatus; ArithProfile *arithProfile; } ICStatus;
/// `byCodeOrigin`: from CodeOrigin::approximateHash to the number of the first entry, from 1 on; `next` goes on.
typedef struct ICStatusMapEntry { CodeOrigin origin; ICStatus status; uint32_t next; } ICStatusMapEntry;
typedef struct ICStatusMap { HashMap byCodeOrigin; Vector(ICStatusMapEntry) statuses; } ICStatusMap;
typedef struct ICStatusContext { InlineCallFrame *inlineCallFrame; CodeBlock *optimizedCodeBlock; ICStatusMap map; } ICStatusContext;
typedef struct ICStatusContextStack { uint32_t size; ICStatusContext *contexts[8]; } ICStatusContextStack;
/// The entry of `origin`, made if there is none. An address is good until the next add.
ICStatus *ICStatusMap_add(Arena *arena, ICStatusMap *map, CodeOrigin origin);
/// NULL: nothing is known of this place. ICStatusContext_get puts the merged function in front of `origin` (TerminatedCodeOrigin).
const ICStatus *ICStatusMap_get(const ICStatusMap *map, CodeOrigin origin), *ICStatusContext_get(const ICStatusContext *context, CodeOrigin origin);
bool ICStatusContext_isInlined(const ICStatusContext *context, CodeOrigin origin);
/// On a compiler thread. Takes CodeBlock.lock.
void CodeBlock_getICStatusMap(Arena *arena, CodeBlock *code, ICStatusMap *result);
GetByStatus GetByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
PutByStatus PutByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
InByStatus InByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
DeleteByStatus DeleteByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
InstanceOfStatus InstanceOfStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, BytecodeIndex index);
CheckPrivateBrandStatus CheckPrivateBrandStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
SetPrivateBrandStatus SetPrivateBrandStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin);
/// For structures that a compiler has proved.
GetByStatus GetByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier identifier, bool isDirect);
PutByStatus PutByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier identifier, bool isDirect, uint8_t privateFieldPutKind);
/// BadCache, BadConstantCache or BadType left code at this place before: then the caller takes LikelyTakesSlowPath and asks neither of the two above (computeFor with a profiledBlock).
ExitFlag hasBadCacheExitSite(CodeBlock *profiledBlock, BytecodeIndex index);

static inline bool ICStatusOfAccess_isSet(const ICStatusOfAccess *s) { return s->state != ICStatus_NoInformation; }
static inline bool ICStatusOfAccess_isSimple(const ICStatusOfAccess *s) { return s->state == ICStatus_Simple; }
static inline bool ICStatusOfAccess_observedSlowPath(const ICStatusOfAccess *s) { return s->state == ICStatus_ObservedTakesSlowPath || s->state == ICStatus_ObservedSlowPathAndMakesCalls; }
bool GetByStatus_takesSlowPath(const GetByStatus *s), PutByStatus_takesSlowPath(const PutByStatus *s), InByStatus_takesSlowPath(const InByStatus *s);
bool GetByStatus_makesCalls(const GetByStatus *s), PutByStatus_makesCalls(const PutByStatus *s);
/// Only what holds for structures of `set` stays: a Simple status without a variant left becomes NoInformation, every other state stays as it is. May leave too much, never too little.
void GetByStatus_filter(Arena *a, GetByStatus *s, const StructureSet *set), PutByStatus_filter(Arena *a, PutByStatus *s, const StructureSet *set), InByStatus_filter(Arena *a, InByStatus *s, const StructureSet *set);
void DeleteByStatus_filter(Arena *a, DeleteByStatus *s, const StructureSet *set), InstanceOfStatus_filter(Arena *a, InstanceOfStatus *s, const StructureSet *set);
void CheckPrivateBrandStatus_filter(Arena *a, CheckPrivateBrandStatus *s, const StructureSet *set), SetPrivateBrandStatus_filter(Arena *a, SetPrivateBrandStatus *s, const StructureSet *set);
/// The variants for this name, if there are any; else nothing changes.
void GetByStatus_filterById(GetByStatus *s, JSAtom uid);
/// Empty if the variants do not agree.
CacheableIdentifier ICStatusOfAccess_singleIdentifier(const ICStatusOfAccess *s);
static inline bool ICStatusOfAccess_viaGlobalProxy(const ICStatusOfAccess *s) { return s->variantCount && s->variants[0].viaGlobalProxy; }
JSObject *InstanceOfStatus_commonPrototype(const InstanceOfStatus *s);
CacheType GetByStatus_preferredCacheType(const GetByStatus *s);
Structure *PutByVariant_oldStructureForTransition(const ICVariant *v);
bool PutByVariant_writesStructures(const ICVariant *v), PutByVariant_reallocatesStorage(const ICVariant *v), PutByVariant_makesCalls(const ICVariant *v);
/// `from` may be one that code keeps.
ICStatusOfAccess ICStatusOfAccess_copy(const ICStatusOfAccess *from);

/// What a compile relied on, by place. The collector takes what is dead out of it: CodeBlock_getICStatusMap gives the rest to the next compile.
typedef struct RecordedStatusList { Vector(struct { CodeOrigin origin; ICStatusOfAccess *status; }) list; } RecordedStatusList;
typedef struct RecordedStatuses {
    Vector(struct { CodeOrigin origin; CallLinkStatus *status; }) calls;
    RecordedStatusList gets, puts, ins, deletes, checkPrivateBrands, setPrivateBrands;
} RecordedStatuses;
/// A copy for a Filter...Status node.
CallLinkStatus *RecordedStatuses_addCallLinkStatus(Arena *a, RecordedStatuses *r, CodeOrigin origin, const CallLinkStatus *status);
ICStatusOfAccess *RecordedStatusList_add(Arena *a, RecordedStatusList *l, CodeOrigin origin, const ICStatusOfAccess *status);
/// For DFGCommonData.recordedStatuses, one block of malloc, on the thread of the runtime when the plan is finished; free() ends it. The InlineCallFrames have to live as long as the code.
RecordedStatuses *RecordedStatuses_createForCode(const RecordedStatuses *ofPlan);
/// Names that came as a value, and the structures that keep nothing else alive.
void RecordedStatuses_visitAggregate(const RecordedStatuses *r, SlotVisitor *v), RecordedStatuses_markIfCheap(const RecordedStatuses *r, SlotVisitor *v);
/// At the end of marking. The first is for a plan at a Safepoint, whose nodes point at the statuses: a dead one becomes NoInformation. The second, for code, takes it out.
void RecordedStatuses_reconcileWeakReferencesWithoutDeleting(RecordedStatuses *r), RecordedStatuses_reconcileWeakReferences(RecordedStatuses *r);
bool RecordedStatuses_hasStatusToRemove(const RecordedStatuses *r);
#endif
