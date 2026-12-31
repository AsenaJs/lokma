/// What Repatch.c, PropertyInlineCache.c, AccessCase.c and the compiler of handlers share. From the behaviour of bytecode/AccessCase.h, InlineCacheCompiler.h, PropertyInlineCacheSummary.h and Repatch.h
/// of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_INLINE_CACHE_INTERNALS_H
#define LOKMA_INLINE_CACHE_INTERNALS_H
#include "inline_cache.h"
#include "options.h"
#include "code_block.h"

/// A CacheableIdentifier is empty (0), an atom (number * 2 + 1) or the address of a JSString or a Symbol.
static inline CacheableIdentifier CacheableIdentifier_fromAtom(JSAtom uid) { return (CacheableIdentifier){ (uintptr_t)uid << 1 | 1 }; }
static inline CacheableIdentifier CacheableIdentifier_fromCell(const void *cell) { return (CacheableIdentifier){ (uintptr_t)cell }; }
static inline bool CacheableIdentifier_isEmpty(CacheableIdentifier i) { return !i.bits; }
static inline JSCell *CacheableIdentifier_cell(CacheableIdentifier i) { return CacheableIdentifier_isCell(i) ? (JSCell *)i.bits : NULL; }
/// By name: an atom and a text with the same name are equal.
bool CacheableIdentifier_equals(CacheableIdentifier a, CacheableIdentifier b);

typedef enum AccessGenerationResultKind { MadeNoChanges, GaveUp, Buffered, GeneratedNewCode, GeneratedFinalCode, GeneratedMegamorphicCode, ResetStubAndFireWatchpoints } AccessGenerationResultKind;
/// `handler` carries a count for the receiver. `watchpointToFire` belongs to ResetStubAndFireWatchpoints: fire it, then reset the place.
typedef struct AccessGenerationResult { uint8_t kind; InlineCacheHandler *handler; InlineWatchpointSet *watchpointToFire; } AccessGenerationResult;
static inline bool AccessGenerationResult_generatedSomeCode(AccessGenerationResult r) { return r.kind == GeneratedNewCode || r.kind == GeneratedFinalCode || r.kind == GeneratedMegamorphicCode; }
static inline bool AccessGenerationResult_shouldGiveUpNow(AccessGenerationResult r) { return r.kind == GaveUp || r.kind == GeneratedFinalCode; }

/// The list of cases of a place, newest handler first. The cases are borrowed.
typedef struct AccessCaseList { uint32_t size, capacity; AccessCase **data; AccessCase *fixed[16]; } AccessCaseList;
void AccessCaseList_init(AccessCaseList *l), AccessCaseList_append(AccessCaseList *l, AccessCase *c), AccessCaseList_destroy(AccessCaseList *l);

/// The fields that not every kind has are set behind the birth and before anybody else sees the case. Takes over the counts of `conditionSet` and `chain`.
AccessCase *AccessCase_create(AccessCaseType type, CacheableIdentifier identifier, PropertyOffset offset, Structure *structure, ObjectPropertyConditionSet *conditionSet, PolyProtoAccessChain *chain);
/// `structure` is the old one. NULL when the processor has too few registers for a storage that grows.
AccessCase *AccessCase_createTransition(CacheableIdentifier identifier, PropertyOffset offset, Structure *oldStructure, Structure *newStructure, ObjectPropertyConditionSet *conditionSet, PolyProtoAccessChain *chain, const PropertyInlineCache *cache);
AccessCase *AccessCase_createDelete(CacheableIdentifier identifier, PropertyOffset offset, Structure *oldStructure, Structure *newStructure);
AccessCase *AccessCase_createCheckPrivateBrand(CacheableIdentifier identifier, Structure *structure);
AccessCase *AccessCase_createSetPrivateBrand(CacheableIdentifier identifier, Structure *oldStructure, Structure *newStructure);
AccessCase *AccessCase_createReplace(CacheableIdentifier identifier, PropertyOffset offset, Structure *structure, bool viaGlobalProxy);
/// The case that the inline access of a place of FTL stands for, or NULL.
AccessCase *AccessCase_fromPropertyInlineCache(CacheableIdentifier identifier, const PropertyInlineCache *cache);
void AccessCase_ref(AccessCase *c), AccessCase_deref(AccessCase *c);
/// From Load, Miss, Replace, Transition to the forms for the keys undefined, null, true and false; the case then has no name.
void AccessCase_convertToNonStringPrimitiveKeyAccessType(AccessCase *c, AccessCaseType type);
bool AccessCase_requiresIdentifierNameMatch(const AccessCase *c), AccessCase_requiresInt32PropertyCheck(const AccessCase *c), AccessCase_isMegamorphic(const AccessCase *c);
bool AccessCase_doesCalls(const AccessCase *c), AccessCase_isStillLive(const AccessCase *c);
bool AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(const AccessCase *c);
JSObject *AccessCase_tryGetAlternateBase(const AccessCase *c);
void AccessCase_forEachDependentCell(const AccessCase *c, void (*functor)(void *opaque, JSCell *cell), void *opaque);
void AccessCase_visitAggregate(const AccessCase *c, SlotVisitor *v), AccessCase_propagateTransitions(const AccessCase *c, SlotVisitor *v);

typedef enum PropertyInlineCacheSummary { PropertyInlineCacheSummary_NoInformation, PropertyInlineCacheSummary_Simple, PropertyInlineCacheSummary_Megamorphic, PropertyInlineCacheSummary_MakesCalls,
    PropertyInlineCacheSummary_TakesSlowPath, PropertyInlineCacheSummary_TakesSlowPathAndMakesCalls } PropertyInlineCacheSummary;
/// Under CodeBlock.lock, any thread.
PropertyInlineCacheSummary PropertyInlineCache_summary(const PropertyInlineCache *cache);
void PropertyInlineCache_listedAccessCases(const PropertyInlineCache *cache, AccessCaseList *result);
bool PropertyInlineCache_hasConstantIdentifier(AccessType type);
bool PropertyInlineCache_considerRepatchingCacheGeneric(VM *vm, CodeBlock *code, Structure *structure, PropertyInlineCache *cache);
bool PropertyInlineCache_considerRepatchingCacheMegamorphic(VM *vm, PropertyInlineCache *cache);
void RepatchingPropertyInlineCache_clearBufferedStructures(RepatchingPropertyInlineCache *cache);
void HandlerPropertyInlineCache_setInlinedHandler(CodeBlock *code, HandlerPropertyInlineCache *cache, InlineCacheHandler *handler), HandlerPropertyInlineCache_clearInlinedHandler(CodeBlock *code, HandlerPropertyInlineCache *cache);
/// Takes over the count of `handler`.
void PropertyInlineCache_prependHandler(CodeBlock *code, PropertyInlineCache *cache, InlineCacheHandler *handler, bool isMegamorphic);
/// Under CodeBlock.lock, with the collector put off. Takes over the count of `accessCase`; NULL is GaveUp.
AccessGenerationResult PropertyInlineCache_addAccessCase(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, CacheableIdentifier identifier, AccessCase *accessCase, bool isStrict);
void PropertyInlineCache_resetStubAsJumpInAccess(CodeBlock *code, PropertyInlineCache *cache), PropertyInlineCache_aboutToDie(PropertyInlineCache *cache);
/// Under CodeBlock.lock, when the code is thrown away: a place of FTL lets go of its stub. Nothing for a place of Baseline and DFG, whose handlers stay with the code.
void PropertyInlineCache_deref(PropertyInlineCache *cache);
void PropertyInlineCache_visitAggregate(PropertyInlineCache *cache, SlotVisitor *v), PropertyInlineCache_propagateTransitions(PropertyInlineCache *cache, SlotVisitor *v);
void PropertyInlineCache_reconcileWeakReferencesAtGCEnd(CodeBlock *code, PropertyInlineCache *cache);
/// The megamorphic case that takes the place of `cases` (with a count for the caller), or NULL.
AccessCase *InlineCacheCompiler_tryFoldToMegamorphic(VM *vm, const PropertyInlineCache *cache, const AccessCaseList *cases);
bool canUseMegamorphicGetById(JSAtom uid), canUseMegamorphicInById(JSAtom uid), canUseMegamorphicPutById(JSAtom uid), canUseMegamorphicPutFastPath(const Structure *structure);
/// The watchpoints of a handler or a stub. The first resets the place; it lies in the handler, which only the list of its place holds, so it ends with the list. The other two fire the set of a stub that
/// several places may share, and ask first whether the stub has an owner that lives.
typedef struct PropertyInlineCacheClearingWatchpoint { Watchpoint base; CodeBlock *owner; PropertyInlineCache *cache; } PropertyInlineCacheClearingWatchpoint;
typedef struct StructureTransitionPropertyInlineCacheClearingWatchpoint { Watchpoint base; PolymorphicAccessJITStubRoutine *owner; ObjectPropertyCondition key; WatchpointSet *watchpointSet; } StructureTransitionPropertyInlineCacheClearingWatchpoint;
typedef struct AdaptiveValuePropertyInlineCacheClearingWatchpoint { AdaptiveInferredPropertyValueWatchpointBase base; PolymorphicAccessJITStubRoutine *owner; WatchpointSet *watchpointSet; } AdaptiveValuePropertyInlineCacheClearingWatchpoint;
void PropertyInlineCacheClearingWatchpoint_initialize(PropertyInlineCacheClearingWatchpoint *w, CodeBlock *owner, PropertyInlineCache *cache);
void StructureTransitionPropertyInlineCacheClearingWatchpoint_initialize(StructureTransitionPropertyInlineCacheClearingWatchpoint *w, const ObjectPropertyCondition *key, PolymorphicAccessJITStubRoutine *owner, WatchpointSet *set);
void AdaptiveValuePropertyInlineCacheClearingWatchpoint_initialize(AdaptiveValuePropertyInlineCacheClearingWatchpoint *w, const ObjectPropertyCondition *key, PolymorphicAccessJITStubRoutine *owner, WatchpointSet *set);

/// The structures behind the base up to `target`, or to the end when it is NULL. NULL if one of them must not be relied on. A count for the caller.
PolyProtoAccessChain *PolyProtoAccessChain_tryCreate(VM *vm, JSGlobalObject *ctx, JSCell *base, JSAtom uid, const JSObject *target);
static inline Structure *PolyProtoAccessChain_slotBaseStructure(const PolyProtoAccessChain *c, Structure *baseStructure) { return c->size ? StructureID_decode(c->chain[c->size - 1]) : baseStructure; }
/// The name that `subscript` stands for when it is undefined, null, true or false; empty for anything else.
CacheableIdentifier nonStringPrimitiveKeyForSubscript(JSValue subscript);
/// The place is reset and will not be cached again.
void repatchGetBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind), repatchPutBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind);
void repatchInBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind);
#endif
