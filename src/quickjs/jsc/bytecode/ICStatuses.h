/// What the files of the statuses share. From the behaviour of bytecode/ICStatusUtils.h, ComplexGetStatus.h, StructureSet.h and the private halves of the ...Status.h and ...Variant.h of JavaScriptCore
/// (two-clause BSD).
///
/// Everything that a status points at lies in the Arena and is written once. So a copy of the struct is a copy of the status, and merge and filter make new lists instead of changing one.
#ifndef LOKMA_IC_STATUSES_H
#define LOKMA_IC_STATUSES_H
#include "InlineCacheInternals.h"
#include "InlineCacheWanted.h"
#include "osr.h"

static inline Structure *StructureSet_onlyStructure(const StructureSet *s) { return s->size == 1 ? s->list[0] : NULL; }
StructureSet StructureSet_of(Arena *a, Structure *structure);
bool StructureSet_has(const StructureSet *s, const Structure *structure), StructureSet_equals(const StructureSet *a, const StructureSet *b);
StructureSet StructureSet_mergedWith(Arena *a, const StructureSet *s, const StructureSet *other), StructureSet_filteredBy(Arena *a, const StructureSet *s, const StructureSet *by);
/// The Arena holds the only count, so nobody frees it before the Arena ends. `take` also gives back the count that the caller has.
ObjectPropertyConditionSet *ICStatus_keepConditions(Arena *a, const ObjectPropertyConditionSet *s), *ICStatus_takeConditions(Arena *a, ObjectPropertyConditionSet *s);

typedef enum ComplexGetStatusKind { ComplexGetStatus_ShouldSkip, ComplexGetStatus_TakesSlowPath, ComplexGetStatus_Inlineable } ComplexGetStatusKind;
/// `conditionSet` lies in the Arena. invalidOffset: the name is not there.
typedef struct ComplexGetStatus { uint8_t kind; uint32_t attributes; PropertyOffset offset; ObjectPropertyConditionSet *conditionSet; } ComplexGetStatus;
/// A private name never asks a prototype, nor an object that answers by itself.
ComplexGetStatus ComplexGetStatus_computeFor(Arena *a, VM *vm, Structure *headStructure, const ObjectPropertyConditionSet *conditionSet, JSAtom uid, bool isPrivate);

/// attemptToMerge of each kind of variant: `into` stands for both, or false.
typedef bool AttemptToMerge(Arena *a, ICVariant *into, const ICVariant *other);
AttemptToMerge GetByVariant_attemptToMerge, PutByVariant_attemptToMerge, InByVariant_attemptToMerge, DeleteByVariant_attemptToMerge, InstanceOfVariant_attemptToMerge, CheckPrivateBrandVariant_attemptToMerge,
    SetPrivateBrandVariant_attemptToMerge;
/// False: two variants would name one structure, or there is no room. The status is worth nothing then, but for InstanceOf.
bool appendICStatusVariant(Arena *a, ICStatusOfAccess *s, const ICVariant *variant, AttemptToMerge *attemptToMerge);
/// filterICStatusVariants, and NoInformation when none is left. Only a Simple status.
void ICStatusOfAccess_filter(Arena *a, ICStatusOfAccess *s, const StructureSet *set);

static inline bool isInlineable(PropertyInlineCacheSummary s) { return s == PropertyInlineCacheSummary_Simple || s == PropertyInlineCacheSummary_Megamorphic || s == PropertyInlineCacheSummary_MakesCalls; }
/// slowVersion(summary) as a state, or what a summary says that is not inlineable.
ICStatusState ICStatusState_slowVersion(PropertyInlineCacheSummary summary, const PropertyInlineCache *cache);
static inline ICStatusOfAccess ICStatusOfAccess_of(ICStatusState state) { return (ICStatusOfAccess){ .state = (uint8_t)state }; }
/// The link of the call that `access` makes, as `callLinkInfoAt`, and what is known of it. Under the lock of the CodeBlock of the cache.
CallLinkStatus *ICStatus_callLinkStatusAt(Arena *a, CodeBlock *profiledBlock, const PropertyInlineCache *cache, uint32_t index, const AccessCase *access, ExitSiteData exits);

/// What one kind of status does its own way; the way through the contexts and merge() are the same for all.
typedef struct ICStatusKind {
    AttemptToMerge *attemptToMerge;
    /// Under the lock of `profiledBlock`. Without looking at exits.
    ICStatusOfAccess (*computeForPropertyInlineCache)(Arena *a, CodeBlock *profiledBlock, PropertyInlineCache *cache, ExitSiteData exits);
    /// Takes the lock itself.
    ICStatusOfAccess (*computeForBaseline)(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index);
    ICStatusOfAccess (*slowVersion)(const ICStatusOfAccess *s);
    /// NULL: never.
    bool (*makesCalls)(const ICStatusOfAccess *s);
    /// The one that a compile has left behind, or NULL.
    const ICStatusOfAccess *(*recorded)(const ICStatus *status);
    bool megamorphicYieldsToCustomAccessor, hasOneSlowState;
} ICStatusKind;
ICStatusOfAccess ICStatusOfAccess_computeFor(const ICStatusKind *kind, Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *contextStack, CodeOrigin origin);
void ICStatusOfAccess_merge(const ICStatusKind *kind, Arena *a, ICStatusOfAccess *into, const ICStatusOfAccess *other);

static inline bool Structure_takesSlowPathInDFGForImpureProperty(const Structure *s) { return Structure_typeInfo(s).flags & GetOwnPropertySlotIsImpure; }
static inline bool Structure_hasNonReifiedStaticProperty(const Structure *s, JSAtom name)
{
    return Structure_typeInfo(s).flags & HasStaticPropertyTable && !Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified) && Structure_findPropertyHashEntry(s, name, NULL);
}
/// parseIndex: a name that is a number below 2^31. One above has no offset in any structure.
static inline bool JSAtom_isTaggedIndex(JSAtom name) { return name >> 31; }

/// What other parts owe. The phases of CPS, Air: DFGCommonData.recordedStatuses of optimized code, or NULL.
RecordedStatuses *JITCode_recordedStatuses(JITCode *code);
ICStatusOfAccess ICStatusOfAccess_copyIntoArena(Arena *a, const ICStatusOfAccess *from);
#endif
