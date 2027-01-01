/// Border of block 1: what compiled code takes for granted without a question, and how it hears that it no longer holds. From the behaviour of bytecode/Watchpoint.h,
/// AdaptiveInferredPropertyValueWatchpointBase.h, CodeBlockJettisoningWatchpoint.h, ObjectPropertyCondition.h, ObjectPropertyConditionSet.h, PropertyCondition.h,
/// runtime/InferredValue.h, dfg/DFGDesiredWatchpoints.h, DFGDesiredWeakReferences.h, DFGDesiredTransitions.h, DFGDesiredIdentifiers.h, DFGDesiredGlobalProperties.h (two-clause BSD).
#ifndef LOKMA_WATCH_H
#define LOKMA_WATCH_H
#include "bytecode.h"

/// BasicRawSentinelNode and SentinelLinkedList: a ring. A list is a node that SentinelNode_init() made; a node of zeros is in no list, and a removed one is zero again.
typedef struct SentinelNode { struct SentinelNode *prev, *next; } SentinelNode;
static inline void SentinelNode_init(SentinelNode *n) { n->prev = n->next = n; }
static inline bool SentinelNode_isOnList(const SentinelNode *n) { return n->next && n->next != n; }
static inline bool SentinelLinkedList_isEmpty(const SentinelNode *list) { return list->next == list; }
/// push: in front; append: at the end.
void SentinelLinkedList_push(SentinelNode *list, SentinelNode *node), SentinelLinkedList_append(SentinelNode *list, SentinelNode *node), SentinelNode_remove(SentinelNode *node);
/// All nodes of `other` go behind those of `list`.
void SentinelLinkedList_takeFrom(SentinelNode *list, SentinelNode *other);

/// ClearWatchpoint: nobody relies on it, a change costs nothing. IsWatched: the next change fires. IsInvalidated: for good.
typedef enum WatchpointState { ClearWatchpoint = 0, IsWatched = 1, IsInvalidated = 2 } WatchpointState;
typedef enum WatchpointType {
    Watchpoint_AdaptiveInferredPropertyValueStructure, Watchpoint_AdaptiveInferredPropertyValueProperty, Watchpoint_CodeBlockJettisoning, Watchpoint_LLIntPrototypeLoadAdaptiveStructure,
    Watchpoint_FunctionRareDataAllocationProfileClearing, Watchpoint_CachedSpecialPropertyAdaptiveStructure, Watchpoint_StructureChainInvalidation, Watchpoint_ObjectAdaptiveStructure,
    Watchpoint_Chained, Watchpoint_StructureTransitionPropertyInlineCacheClearing, Watchpoint_PropertyInlineCacheClearing, Watchpoint_AdaptiveStructure
} WatchpointType;
/// Why. `about`: the thing that `what` speaks of, or NULL. `isSingletonInvalidation` (SingletonInvalidationFireDetail): a value taken for the only one is not alone any more. That happens once for
/// each, so CodeBlock_jettison() does not count it. `cause`: the detail that an adaptive watchpoint was fired with (LazyFireDetail).
typedef struct FireDetail { const char *what; const void *about; bool isSingletonInvalidation; const struct FireDetail *cause; } FireDetail;
/// One of these stands first in a struct for its type; fire() is a switch over `type`. It never moves while it hangs in a set.
typedef struct Watchpoint { SentinelNode node; uint8_t type; } Watchpoint;
static inline void Watchpoint_init(Watchpoint *w, WatchpointType type) { *w = (Watchpoint){ .type = (uint8_t)type }; }
static inline bool Watchpoint_isOnList(const Watchpoint *w) { return SentinelNode_isOnList(&w->node); }
/// ~Watchpoint: takes it out of its set, if it is in one. Whoever gives back the memory of a watchpoint calls this first.
void Watchpoint_destroy(Watchpoint *w);
struct WatchpointSet { _Atomic uint32_t refCount; _Atomic uint8_t state; _Atomic uint8_t setIsNotEmpty; SentinelNode set; };

/// isStillValid, hasBeenInvalidated and state may be asked on any thread. Everything else on the thread of the runtime, and before the change that breaks the set.
WatchpointSet *WatchpointSet_create(WatchpointState state);
/// For a set that is a field: the owner's count is never given back, destroy() takes its place. A set that ends fires nothing, its watchpoints only hang free.
void WatchpointSet_init(WatchpointSet *s, WatchpointState state), WatchpointSet_destroy(WatchpointSet *s);
void WatchpointSet_ref(WatchpointSet *s), WatchpointSet_deref(WatchpointSet *s);
static inline WatchpointState WatchpointSet_state(const WatchpointSet *s) { return (WatchpointState)atomic_load_explicit(&s->state, memory_order_relaxed); }
bool WatchpointSet_isStillValid(const WatchpointSet *s);
static inline bool WatchpointSet_hasBeenInvalidated(const WatchpointSet *s) { return WatchpointSet_state(s) == IsInvalidated; }
/// Something hangs or hung in it. Never the condition for a fireAll(): a compiler thread may rely on a set that nobody hangs in yet.
static inline bool WatchpointSet_isBeingWatched(const WatchpointSet *s) { return atomic_load_explicit(&s->setIsNotEmpty, memory_order_relaxed); }
/// The set becomes watched. The last one that was added is fired first. NULL is ignored. Never on an invalidated set.
void WatchpointSet_add(WatchpointSet *s, Watchpoint *w);
void WatchpointSet_startWatching(WatchpointSet *s);
/// Only a watched set fires. The state is IsInvalidated before the first watchpoint hears of it, and each is out of the list when it is fired, so it may hang itself in another set. No collection
/// begins meanwhile, nor at the end of it (DeferGCForAWhile).
void WatchpointSet_fireAll(VM *vm, WatchpointSet *s, const FireDetail *detail);
/// Clear becomes watched, watched fires.
void WatchpointSet_touch(VM *vm, WatchpointSet *s, const FireDetail *detail);
void WatchpointSet_invalidate(VM *vm, WatchpointSet *s, const FireDetail *detail);
/// InlineWatchpointSet (layout.h): one word, `state << 1 | 1`, or the address of a WatchpointSet once somebody hangs in it. Zero is neither: init() before anything else.
static inline uintptr_t InlineWatchpointSet_encodeState(WatchpointState state) { return (uintptr_t)state << 1 | 1; }
static inline void InlineWatchpointSet_init(InlineWatchpointSet *s, WatchpointState state) { atomic_init(&s->data, InlineWatchpointSet_encodeState(state)); }
void InlineWatchpointSet_destroy(InlineWatchpointSet *s);
/// Any thread, as for a WatchpointSet. inflatedSetConcurrently: NULL while it is one word; once there, the set stays the same one.
WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *s);
static inline bool InlineWatchpointSet_hasBeenInvalidated(const InlineWatchpointSet *s) { return InlineWatchpointSet_state(s) == IsInvalidated; }
static inline bool InlineWatchpointSet_isStillValid(const InlineWatchpointSet *s) { return InlineWatchpointSet_state(s) != IsInvalidated; }
WatchpointSet *InlineWatchpointSet_inflatedSetConcurrently(const InlineWatchpointSet *s);
bool InlineWatchpointSet_isBeingWatched(const InlineWatchpointSet *s);
void InlineWatchpointSet_add(InlineWatchpointSet *s, Watchpoint *w), InlineWatchpointSet_startWatching(InlineWatchpointSet *s);
void InlineWatchpointSet_invalidate(VM *vm, InlineWatchpointSet *s, const FireDetail *detail);
WatchpointSet *InlineWatchpointSet_inflate(InlineWatchpointSet *s);
void InlineWatchpointSet_fireAll(VM *vm, InlineWatchpointSet *s, const FireDetail *detail), InlineWatchpointSet_touch(VM *vm, InlineWatchpointSet *s, const FireDetail *detail);
/// Collects what a transition would fire and fires it when the object is whole again.
typedef struct DeferredWatchpointFire { WatchpointSet watchpointsToFire; } DeferredWatchpointFire;
static inline void DeferredWatchpointFire_init(DeferredWatchpointFire *d) { WatchpointSet_init(&d->watchpointsToFire, ClearWatchpoint); }
/// WatchpointSet::fireAllSlow(VM&, DeferredWatchpointFire*): `from`, a watched set, is invalidated by this call; only the watchpoints wait. Once for each `d`.
void DeferredWatchpointFire_takeWatchpointsToFire(DeferredWatchpointFire *d, WatchpointSet *from);
void DeferredWatchpointFire_fire(VM *vm, DeferredWatchpointFire *d, const FireDetail *detail);

/// One closure of a text, one scope of a SymbolTable: none yet, one, or several.
/// One word. Thin: `value | state << 1 | 1`. Else the address of an InferredValueWatchpointSet. IsInvalidated means that `value` may be anything. Zero is neither: init() first.
typedef struct InferredValue { _Atomic uintptr_t data; } InferredValue;
typedef struct InferredValueWatchpointSet { WatchpointSet base; void *_Atomic value; } InferredValueWatchpointSet;
static inline void InferredValue_init(InferredValue *v) { atomic_init(&v->data, 1); }
void InferredValue_destroy(InferredValue *v);
/// Any thread: state, inferredValue and the questions made of them.
WatchpointState InferredValue_state(const InferredValue *v);
static inline bool InferredValue_hasBeenInvalidated(const InferredValue *v) { return InferredValue_state(v) == IsInvalidated; }
static inline bool InferredValue_isStillValid(const InferredValue *v) { return InferredValue_state(v) != IsInvalidated; }
bool InferredValue_isBeingWatched(const InferredValue *v);
void InferredValue_add(InferredValue *v, Watchpoint *w), InferredValue_invalidate(VM *vm, InferredValue *v, const FireDetail *detail);
/// Heap_isMarked has to be the answer of the last marking, so only in a pass of "The end".
bool InferredValue_hasDeadWeakReferenceAtGCEnd(const InferredValue *v);
/// At the end of a collection: a value that is dead invalidates the set, before the sweep.
void InferredValue_reconcileWeakReferencesAtGCEnd(VM *vm, InferredValue *v);
/// A first write is remembered, a second one with another value fires. `detail` says isSingletonInvalidation.
void InferredValue_notifyWrite(VM *vm, JSCell *owner, InferredValue *v, void *value, const FireDetail *detail);
void *InferredValue_inferredValue(const InferredValue *v);

/// The sets of JSGlobalObject, and what fires each.
#define FOR_EACH_REALM_WATCHPOINT_SET(V) \
    V(arrayIteratorProtocolWatchpointSet, "Array.prototype[Symbol.iterator], next of its iterator") \
    V(mapIteratorProtocolWatchpointSet, "the same of Map") \
    V(setIteratorProtocolWatchpointSet, "the same of Set") \
    V(stringIteratorProtocolWatchpointSet, "the same of String") \
    V(arraySpeciesWatchpointSet, "Array.prototype.constructor, Array[Symbol.species]") \
    V(arrayIsConcatSpreadableWatchpointSet, "Symbol.isConcatSpreadable on Array.prototype or Object.prototype") \
    V(arrayJoinWatchpointSet, "Array.prototype.join") \
    V(arrayPrototypeChainIsSaneWatchpointSet, "a number among the names of Array.prototype or Object.prototype") \
    V(objectPrototypeChainIsSaneWatchpointSet, "the same of Object.prototype") \
    V(stringPrototypeChainIsSaneWatchpointSet, "the same of String.prototype") \
    V(havingABadTimeWatchpointSet, "an accessor for a number in a prototype of arrays") \
    V(promiseThenWatchpointSet, "Promise.prototype.then") \
    V(promiseResolveWatchpointSet, "Promise.resolve") \
    V(promiseSpeciesWatchpointSet, "Promise.prototype.constructor, Promise[Symbol.species]") \
    V(regExpPrimordialPropertiesWatchpointSet, "exec, flags and their getters of RegExp.prototype") \
    V(regExpSpeciesWatchpointSet, "RegExp.prototype.constructor, RegExp[Symbol.species]") \
    V(regExpRecompiledWatchpointSet, "RegExp.prototype.compile was called") \
    V(regExpLastIndexWritableWatchpointSet, "lastIndex of an expression became read-only") \
    V(stringSymbolReplaceWatchpointSet, "Symbol.replace on String.prototype or Object.prototype") \
    V(stringSymbolMatchWatchpointSet, "Symbol.match") \
    V(stringSymbolSearchWatchpointSet, "Symbol.search") \
    V(stringSymbolSplitWatchpointSet, "Symbol.split") \
    V(stringSymbolToPrimitiveWatchpointSet, "Symbol.toPrimitive") \
    V(stringToStringWatchpointSet, "String.prototype.toString") \
    V(stringValueOfWatchpointSet, "String.prototype.valueOf") \
    V(numberToStringWatchpointSet, "Number.prototype.toString") \
    V(structureCacheClearedWatchpointSet, "the structures of literals were thrown away") \
    V(arrayBufferDetachWatchpointSet, "an ArrayBuffer was detached") \
    V(masqueradesAsUndefinedWatchpointSet, "an object that says it is undefined was made")
/// A field of JSContext, `watchpoints`. JSGlobalObject::init hangs the ObjectAdaptiveStructure watchpoints that fire them.
typedef struct RealmWatchpointSets {
#define LOKMA_ONE(name, what) WatchpointSet name;
    FOR_EACH_REALM_WATCHPOINT_SET(LOKMA_ONE)
#undef LOKMA_ONE
} RealmWatchpointSets;
RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx);

typedef enum PropertyConditionKind {
    PropertyCondition_Presence, PropertyCondition_Replacement, PropertyCondition_Absence, PropertyCondition_AbsenceOfSetEffect, PropertyCondition_AbsenceOfIndexedProperties,
    PropertyCondition_Equivalence, PropertyCondition_HasStaticProperty, PropertyCondition_HasPrototype
} PropertyConditionKind;
/// A statement about one name in one object. All zero: no statement, valid nowhere. The number of the name is not counted here: whoever keeps a condition keeps the name, and its cells
/// (forEachDependentCell).
typedef struct ObjectPropertyCondition {
    JSObject *object;
    JSAtom uid;
    uint8_t kind, attributes;
    PropertyOffset offset;
    /// Absence, AbsenceOfSetEffect, AbsenceOfIndexedProperties, HasPrototype: the stored one, or NULL for null.
    JSObject *prototype;
    /// Equivalence.
    JSValue requiredValue;
} ObjectPropertyCondition;
/// NULL is the empty set: nothing has to hold, everything is said. ObjectPropertyConditionSet_invalid(): no set of conditions says it, so the access must not be cached. A set never changes; any
/// thread may hold one. ref, deref and all questions take NULL and the invalid one too.
typedef struct ObjectPropertyConditionSet { _Atomic uint32_t refCount; uint32_t size; ObjectPropertyCondition conditions[]; } ObjectPropertyConditionSet;
ObjectPropertyConditionSet *ObjectPropertyConditionSet_invalid(void);
static inline bool ObjectPropertyConditionSet_isValid(const ObjectPropertyConditionSet *s) { return !s || s->size; }
static inline bool ObjectPropertyConditionSet_isEmpty(const ObjectPropertyConditionSet *s) { return !s; }
static inline uint32_t ObjectPropertyConditionSet_size(const ObjectPropertyConditionSet *s) { return s ? s->size : 0; }
/// A copy of `size` conditions; NULL for none.
ObjectPropertyConditionSet *ObjectPropertyConditionSet_create(const ObjectPropertyCondition *conditions, uint32_t size);
void ObjectPropertyConditionSet_ref(ObjectPropertyConditionSet *s), ObjectPropertyConditionSet_deref(ObjectPropertyConditionSet *s);
bool ObjectPropertyConditionSet_equals(const ObjectPropertyConditionSet *a, const ObjectPropertyConditionSet *b);
uint32_t ObjectPropertyConditionSet_hash(const ObjectPropertyConditionSet *s);
/// All conditions of both; the invalid one if two of them say different things about one name of one object.
ObjectPropertyConditionSet *ObjectPropertyConditionSet_mergedWith(const ObjectPropertyConditionSet *a, const ObjectPropertyConditionSet *b);
/// The first one for this object or of this kind, or NULL.
const ObjectPropertyCondition *ObjectPropertyConditionSet_forObject(const ObjectPropertyConditionSet *s, const JSObject *object);
const ObjectPropertyCondition *ObjectPropertyConditionSet_forConditionKind(const ObjectPropertyConditionSet *s, PropertyConditionKind kind);
uint32_t ObjectPropertyConditionSet_numberOfConditionsWithKind(const ObjectPropertyConditionSet *s, PropertyConditionKind kind);
/// The condition on the object that has the property. There has to be exactly one (RELEASE_ASSERT); hasOneSlotBaseCondition() asks.
bool ObjectPropertyConditionSet_hasOneSlotBaseCondition(const ObjectPropertyConditionSet *s);
const ObjectPropertyCondition *ObjectPropertyConditionSet_slotBaseCondition(const ObjectPropertyConditionSet *s);
/// Any thread. structuresEnsureValidity: a check of the structures alone is enough.
bool ObjectPropertyConditionSet_isStillValid(VM *vm, const ObjectPropertyConditionSet *s), ObjectPropertyConditionSet_structuresEnsureValidity(VM *vm, const ObjectPropertyConditionSet *s);
bool ObjectPropertyConditionSet_needImpurePropertyWatchpoint(const ObjectPropertyConditionSet *s);
/// In a pass of "The end".
bool ObjectPropertyConditionSet_areStillLive(const ObjectPropertyConditionSet *s);
void ObjectPropertyConditionSet_forEachDependentCell(const ObjectPropertyConditionSet *s, void (*functor)(void *opaque_, JSCell *cell), void *opaque_);

static inline bool ObjectPropertyCondition_isSet(const ObjectPropertyCondition *c) { return c->object; }
bool ObjectPropertyCondition_equals(const ObjectPropertyCondition *a, const ObjectPropertyCondition *b), ObjectPropertyCondition_isCompatibleWith(const ObjectPropertyCondition *a, const ObjectPropertyCondition *b);
uint32_t ObjectPropertyCondition_hash(const ObjectPropertyCondition *c);
static inline bool ObjectPropertyCondition_hasPrototype(const ObjectPropertyCondition *c)
{
    return c->object && (c->kind == PropertyCondition_Absence || c->kind == PropertyCondition_AbsenceOfSetEffect || c->kind == PropertyCondition_AbsenceOfIndexedProperties || c->kind == PropertyCondition_HasPrototype);
}
static inline bool ObjectPropertyCondition_watchingRequiresStructureTransitionWatchpoint(const ObjectPropertyCondition *c) { return c->object; }
static inline bool ObjectPropertyCondition_watchingRequiresReplacementWatchpoint(const ObjectPropertyCondition *c) { return c->object && c->kind == PropertyCondition_Equivalence; }
void ObjectPropertyCondition_forEachDependentCell(const ObjectPropertyCondition *c, void (*functor)(void *opaque_, JSCell *cell), void *opaque_);
bool ObjectPropertyCondition_isStillLive(const ObjectPropertyCondition *c);

typedef enum Concurrency { Concurrency_MainThread, Concurrency_ConcurrentThread } Concurrency;
typedef enum WatchabilityEffort { PropertyCondition_MakeNoChanges, PropertyCondition_EnsureWatchability } WatchabilityEffort;
/// The question of each kind, with this structure; `structure` NULL: with the one that the object has now.
///   isStillValid             it holds now
///   structureEnsuresValidity it holds for every object with this structure (never for an Equivalence)
///   isWatchable              it holds, and a watchpoint on the transitions of the structure (for an Equivalence and a Replacement also the set of the value) will tell when it ends. With
///                            EnsureWatchability the set of the value is made if it is missing: only on the thread of the runtime. JavaScriptCore's isWatchable(effort) takes
///                            Concurrency_ConcurrentThread for MakeNoChanges, on either thread
/// The forms ...AssumingImpurePropertyWatchpoint leave out that an object of the host may answer for a name without having it (GetOwnPropertySlotIsImpure).
/// Concurrency_ConcurrentThread changes nothing and takes the locks of the structure and of the cell; Concurrency_MainThread may allocate a table of names.
bool ObjectPropertyCondition_isStillValidAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure);
bool ObjectPropertyCondition_isStillValid(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure);
bool ObjectPropertyCondition_structureEnsuresValidityAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure);
bool ObjectPropertyCondition_structureEnsuresValidity(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure);
bool ObjectPropertyCondition_validityRequiresImpurePropertyWatchpoint(const ObjectPropertyCondition *c, const Structure *structure);
bool ObjectPropertyCondition_isWatchableAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Structure *structure, WatchabilityEffort effort, Concurrency where);
bool ObjectPropertyCondition_isWatchable(VM *vm, const ObjectPropertyCondition *c, Structure *structure, WatchabilityEffort effort, Concurrency where);
/// Whether a slot with these attributes can hold this value (an accessor holds a pair, a plain property none).
bool PropertyCondition_isValidValueForAttributes(JSValue value, uint32_t attributes);
/// A Presence as something stronger: the value that is there now, or "has been written more than once". All zero if it cannot be. No barrier.
ObjectPropertyCondition ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(const ObjectPropertyCondition *c);
ObjectPropertyCondition ObjectPropertyCondition_attemptToMakeReplacementWithoutBarrier(const ObjectPropertyCondition *c);

/// The conditions from the prototype of `headStructure` to the object that has the name, or to the end. ObjectPropertyConditionSet_invalid() if none say it. The caller owns one count. `owner`: the
/// cell that will keep the conditions, for its barrier. The `...Concurrently` run on any thread.
ObjectPropertyConditionSet *generateConditionsForPropertyMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForPropertySetterMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForIndexedMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure);
ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHit(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHitCustom(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid, uint32_t attributes);
ObjectPropertyConditionSet *generateConditionsForInstanceOf(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, bool shouldHit);
ObjectPropertyConditionSet *generateConditionsForPropertyMissConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForPropertySetterMissConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForPrototypeEquivalenceConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid);
ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHitConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid);
ObjectPropertyCondition generateConditionForSelfEquivalence(VM *vm, JSCell *owner, JSObject *object, JSAtom uid);

/// Whether an access that starts at `base` and ends at `target` (NULL: a miss) can be cached at all. Makes dictionaries on the way plain structures again, so it runs on the thread of the runtime.
/// The second form has no object to begin with.
typedef struct PrototypeChainCachingStatus { bool usesPolyProto, flattenedDictionary; } PrototypeChainCachingStatus;
bool prepareChainForCaching(VM *vm, JSGlobalObject *ctx, JSCell *base, JSAtom uid, JSObject *target, PrototypeChainCachingStatus *result);
bool prepareChainForCachingWithStructure(VM *vm, JSGlobalObject *ctx, Structure *baseStructure, JSAtom uid, JSObject *target, PrototypeChainCachingStatus *result);

/// The watchpoints with a condition. When the structure changes and the condition is still true with the new one, each hangs itself there and nobody hears of it. `install`: the condition has to be
/// watchable now, without a change (RELEASE_ASSERT). Whoever owns one calls Watchpoint_destroy() (AdaptiveInferredPropertyValueWatchpointBase_destroy()) before its memory goes.
/// Each function `<struct>_fireInternal` belongs to the part of its struct; until it is there a stand-in says its name and stops.
struct AdaptiveInferredPropertyValueWatchpointBase;
typedef struct AdaptiveInferredPropertyValueWatchpointMethods {
    /// The condition holds no longer.
    void (*handleFire)(VM *vm, struct AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail);
    /// False: the owner is dead and only waits for its sweep, so nothing happens. NULL: always true.
    bool (*isValid)(const struct AdaptiveInferredPropertyValueWatchpointBase *w);
} AdaptiveInferredPropertyValueWatchpointMethods;
/// For an Equivalence: one watchpoint on the structure and one on the replacement of the value.
typedef struct AdaptiveInferredPropertyValueWatchpointBase {
    ObjectPropertyCondition key;
    Watchpoint structureWatchpoint, propertyWatchpoint;
    const AdaptiveInferredPropertyValueWatchpointMethods *methods;
} AdaptiveInferredPropertyValueWatchpointBase;
void AdaptiveInferredPropertyValueWatchpointBase_initialize(AdaptiveInferredPropertyValueWatchpointBase *w, const ObjectPropertyCondition *key, const AdaptiveInferredPropertyValueWatchpointMethods *methods);
void AdaptiveInferredPropertyValueWatchpointBase_install(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w), AdaptiveInferredPropertyValueWatchpointBase_destroy(AdaptiveInferredPropertyValueWatchpointBase *w);
/// Hangs `w` in the set of the structure that `key->object` has now.
void ObjectPropertyCondition_installTransitionWatchpoint(VM *vm, const ObjectPropertyCondition *key, Watchpoint *w);

/// The watchpoints that code hangs up for itself. All of them end in CodeBlock_jettison().
typedef struct CodeBlockJettisoningWatchpoint { Watchpoint base; struct CodeBlock *codeBlock; } CodeBlockJettisoningWatchpoint;
typedef struct AdaptiveStructureWatchpoint { Watchpoint base; struct CodeBlock *codeBlock; ObjectPropertyCondition key; } AdaptiveStructureWatchpoint;
typedef struct AdaptiveInferredPropertyValueWatchpoint { AdaptiveInferredPropertyValueWatchpointBase base; struct CodeBlock *codeBlock; } AdaptiveInferredPropertyValueWatchpoint;
void CodeBlockJettisoningWatchpoint_initialize(CodeBlockJettisoningWatchpoint *w, struct CodeBlock *codeBlock);
void AdaptiveStructureWatchpoint_initialize(AdaptiveStructureWatchpoint *w, const ObjectPropertyCondition *key, struct CodeBlock *codeBlock);
void AdaptiveStructureWatchpoint_install(VM *vm, AdaptiveStructureWatchpoint *w);
void AdaptiveInferredPropertyValueWatchpoint_initialize(AdaptiveInferredPropertyValueWatchpoint *w, const ObjectPropertyCondition *key, struct CodeBlock *codeBlock);

/// Those that fire a set of the realm: 4.G8 hangs them up. `owner` is the cell whose memory they lie in. ObjectAdaptiveStructure for every kind but Equivalence, ObjectPropertyChange for that one,
/// Chained passes on what another set hears. The set has to be watched already.
typedef struct ObjectAdaptiveStructureWatchpoint { Watchpoint base; JSCell *owner; ObjectPropertyCondition key; WatchpointSet *watchpointSet; } ObjectAdaptiveStructureWatchpoint;
typedef struct ObjectPropertyChangeAdaptiveWatchpoint { AdaptiveInferredPropertyValueWatchpointBase base; JSCell *owner; WatchpointSet *watchpointSet; } ObjectPropertyChangeAdaptiveWatchpoint;
typedef struct ChainedWatchpoint { Watchpoint base; JSCell *owner; WatchpointSet *watchpointSet; } ChainedWatchpoint;
void ObjectAdaptiveStructureWatchpoint_initialize(ObjectAdaptiveStructureWatchpoint *w, JSCell *owner, const ObjectPropertyCondition *key, WatchpointSet *set);
void ObjectAdaptiveStructureWatchpoint_install(VM *vm, ObjectAdaptiveStructureWatchpoint *w);
void ObjectPropertyChangeAdaptiveWatchpoint_initialize(ObjectPropertyChangeAdaptiveWatchpoint *w, JSCell *owner, const ObjectPropertyCondition *key, WatchpointSet *set);
void ChainedWatchpoint_initialize(ChainedWatchpoint *w, JSCell *owner, WatchpointSet *set);

#define LOKMA_ONE(Struct) struct Struct; void Struct##_fireInternal(VM *vm, struct Struct *w, const FireDetail *detail);
LOKMA_ONE(AdaptiveInferredPropertyValueStructureWatchpoint) LOKMA_ONE(AdaptiveInferredPropertyValuePropertyWatchpoint) LOKMA_ONE(CodeBlockJettisoningWatchpoint)
LOKMA_ONE(AdaptiveStructureWatchpoint) LOKMA_ONE(ObjectAdaptiveStructureWatchpoint) LOKMA_ONE(ChainedWatchpoint)
/// 1.N10; 4.G10; 4.G7 (two); 1.N12 (two).
LOKMA_ONE(LLIntPrototypeLoadAdaptiveStructureWatchpoint) LOKMA_ONE(AllocationProfileClearingWatchpoint) LOKMA_ONE(CachedSpecialPropertyAdaptiveStructureWatchpoint)
LOKMA_ONE(StructureChainInvalidationWatchpoint) LOKMA_ONE(StructureTransitionPropertyInlineCacheClearingWatchpoint) LOKMA_ONE(PropertyInlineCacheClearingWatchpoint)
#undef LOKMA_ONE

/// What a compiler thread relies on. It only adds, in the Arena of its plan; a wish that is there already is not added again. DFG::Plan, in this order:
///   at the end of the thread   DesiredIdentifiers_finalize, DesiredWatchpoints_countWatchpoints, DesiredWeakReferences_finalize
///   on the thread of the runtime, with collections deferred, nothing else in between
///                              DesiredWatchpoints_areStillValidOnMainThread, DesiredIdentifiers_reallyAdd, DesiredWeakReferences_reallyAdd, DesiredTransitions_reallyAdd,
///                              DesiredWatchpoints_reallyAdd
/// If one says false the compile is worth nothing (CompilationInvalidated). Cells that must live as long as the code (symbol tables, executables, views) are frozen by the caller.
struct DFGCommonData; struct FunctionExecutable; struct CodeBlock;
typedef struct DesiredCondition { ObjectPropertyCondition key; uint32_t next; } DesiredCondition;
typedef struct DesiredGlobalProperty { JSGlobalObject *globalObject; JSAtom identifier; } DesiredGlobalProperty;
/// A property that a compile took for a constant, read beside the running program: read once more before the code is installed.
typedef struct DesiredLoadedProperty { struct JSObject *object; struct Structure *structure; JSValue value; PropertyOffset offset; } DesiredLoadedProperty;
typedef struct DesiredWatchpoints {
    /// Addresses.
    HashSet sets, inlineSets, symbolTables, functionExecutables, bufferViews;
    /// `first`: from the hash of a condition to its number in the list, from 1 on; `next` goes on.
    struct { Vector(DesiredCondition) list; HashMap first; } adaptiveStructureSets;
    Vector(DesiredGlobalProperty) globalProperties;
    Vector(DesiredLoadedProperty) loadedProperties;
    bool reallyAdded;
} DesiredWatchpoints;
void DesiredWatchpoints_addLazilySet(Arena *a, DesiredWatchpoints *d, WatchpointSet *set);
void DesiredWatchpoints_addLazilyInlineSet(Arena *a, DesiredWatchpoints *d, InlineWatchpointSet *set);
void DesiredWatchpoints_addLazilySymbolTable(Arena *a, DesiredWatchpoints *d, SymbolTable *table);
void DesiredWatchpoints_addLazilyExecutable(Arena *a, DesiredWatchpoints *d, struct FunctionExecutable *executable);
void DesiredWatchpoints_addLazilyView(Arena *a, DesiredWatchpoints *d, JSArrayBufferView *view);
void DesiredWatchpoints_addLazilyCondition(Arena *a, DesiredWatchpoints *d, const ObjectPropertyCondition *key);
void DesiredWatchpoints_addLazilyGlobalProperty(Arena *a, DesiredWatchpoints *d, JSGlobalObject *ctx, JSAtom identifier);
/// The caller keeps the object alive.
void DesiredWatchpoints_addLoadedProperty(Arena *a, DesiredWatchpoints *d, struct JSObject *object, struct Structure *structure, PropertyOffset offset, JSValue value);
/// isWatched: the wish is there.
static inline bool DesiredWatchpoints_isWatchedSet(const DesiredWatchpoints *d, const WatchpointSet *set) { return HashSet_contains(&d->sets, (uintptr_t)set); }
static inline bool DesiredWatchpoints_isWatchedInlineSet(const DesiredWatchpoints *d, const InlineWatchpointSet *set) { return HashSet_contains(&d->inlineSets, (uintptr_t)set); }
static inline bool DesiredWatchpoints_isWatchedSymbolTable(const DesiredWatchpoints *d, const SymbolTable *table) { return HashSet_contains(&d->symbolTables, (uintptr_t)table); }
static inline bool DesiredWatchpoints_isWatchedExecutable(const DesiredWatchpoints *d, const struct FunctionExecutable *executable) { return HashSet_contains(&d->functionExecutables, (uintptr_t)executable); }
static inline bool DesiredWatchpoints_isWatchedView(const DesiredWatchpoints *d, const JSArrayBufferView *view) { return HashSet_contains(&d->bufferViews, (uintptr_t)view); }
bool DesiredWatchpoints_isWatchedCondition(const DesiredWatchpoints *d, const ObjectPropertyCondition *key);
/// Makes the room for all watchpoints in `common`, so that nothing is allocated for them on the thread of the runtime.
void DesiredWatchpoints_countWatchpoints(const DesiredWatchpoints *d, struct DFGCommonData *common);
/// False: a name of the global object has been hidden by a `let`, `const` or `class` since; its set is fired, so the next compile does not ask for it again.
bool DesiredWatchpoints_areStillValidOnMainThread(VM *vm, const DesiredWatchpoints *d);
/// Asks for each once more and hangs it up. All or nothing: after false no watchpoint of `common` hangs anywhere.
bool DesiredWatchpoints_reallyAdd(VM *vm, struct CodeBlock *codeBlock, DesiredWatchpoints *d, struct DFGCommonData *common);
/// A compile that ended because of this is not counted as a reoptimization.
bool DesiredWatchpoints_hasInvalidatedSingleton(const DesiredWatchpoints *d);
/// CommonData::clearWatchpoints: hangs all of them off and gives back their memory.
void DFGCommonData_clearWatchpoints(struct DFGCommonData *common);

typedef struct DesiredWeakReferences {
    /// Addresses of cells, and StructureIDs.
    HashSet cells, structures;
    JSCell **finalizedCells;
    StructureID *finalizedStructures;
    uint32_t finalizedCellCount, finalizedStructureCount;
} DesiredWeakReferences;
/// NULL is ignored, a structure goes among the structures, a CodeBlock is a mistake (RELEASE_ASSERT).
void DesiredWeakReferences_addLazily(Arena *a, DesiredWeakReferences *d, JSCell *cell);
void DesiredWeakReferences_addLazilyValue(Arena *a, DesiredWeakReferences *d, JSValue value);
void DesiredWeakReferences_addLazilyStructure(Arena *a, DesiredWeakReferences *d, Structure *structure);
bool DesiredWeakReferences_contains(const DesiredWeakReferences *d, const JSCell *cell);
void DesiredWeakReferences_finalize(DesiredWeakReferences *d);
void DesiredWeakReferences_reallyAdd(VM *vm, struct CodeBlock *codeBlock, DesiredWeakReferences *d, struct DFGCommonData *common);
/// For a plan that ends without reallyAdd().
void DesiredWeakReferences_destroy(DesiredWeakReferences *d);
void DesiredWeakReferences_visitChildren(const DesiredWeakReferences *d, SlotVisitor *v);

typedef struct DesiredTransition { struct CodeBlock *codeOriginOwner; Structure *oldStructure, *newStructure; } DesiredTransition;
typedef struct DesiredTransitions { Vector(DesiredTransition) transitions; } DesiredTransitions;
/// `owner`: the CodeBlock of the inlined function, or NULL.
void DesiredTransitions_addLazily(Arena *a, DesiredTransitions *d, struct CodeBlock *owner, Structure *from, Structure *to);
void DesiredTransitions_reallyAdd(VM *vm, struct CodeBlock *codeBlock, const DesiredTransitions *d, struct DFGCommonData *common);
void DesiredTransitions_visitChildren(const DesiredTransitions *d, SlotVisitor *v);

/// The names of the CodeBlock have the numbers 0 to n - 1, those that the compiler adds follow. `codeBlock` is set by the plan. A compiler thread must not count a name: finalize() writes the numbers
/// down, reallyAdd() counts them on the thread of the runtime. Until then something that the plan holds has to keep each name (a structure, a constant).
typedef struct DesiredIdentifiers { struct CodeBlock *codeBlock; Vector(JSAtom) addedIdentifiers; HashMap identifierNumberForName; bool didProcessIdentifiers; } DesiredIdentifiers;
uint32_t DesiredIdentifiers_numberOfIdentifiers(const DesiredIdentifiers *d);
uint32_t DesiredIdentifiers_ensure(Arena *a, DesiredIdentifiers *d, JSAtom uid);
JSAtom DesiredIdentifiers_at(const DesiredIdentifiers *d, uint32_t index);
void DesiredIdentifiers_finalize(DesiredIdentifiers *d, struct DFGCommonData *common);
void DesiredIdentifiers_reallyAdd(VM *vm, const struct DFGCommonData *common);
#endif
