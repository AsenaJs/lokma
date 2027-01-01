/// What the DFG hears of `in`, `delete`, `instanceof` and private brands. After bytecode/InByStatus.cpp, DeleteByStatus.cpp, InstanceOfStatus.cpp, CheckPrivateBrandStatus.cpp and
/// SetPrivateBrandStatus.cpp (two-clause BSD). The interpreter remembers nothing of these.
#include "ICStatuses.h"
#include "StructureInternals.h"

static const ICStatusOfAccess takesSlowPath = { .state = ICStatus_LikelyTakesSlowPath };
static ICStatusOfAccess slowVersionOfOneState(const ICStatusOfAccess *s) { return (void)s, takesSlowPath; }
static ICStatusOfAccess slowVersion(const ICStatusOfAccess *s) { return ICStatusOfAccess_of(ICStatusOfAccess_observedSlowPath(s) ? ICStatus_ObservedTakesSlowPath : ICStatus_LikelyTakesSlowPath); }
static ICStatusOfAccess ofCacheUnderLock(const ICStatusKind *kind, Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitSiteData exits)
{
    Lock_lock(&baselineBlock->lock);
    ICStatusOfAccess result = kind->computeForPropertyInlineCache(a, baselineBlock, cache, exits);
    Lock_unlock(&baselineBlock->lock);
    return result;
}

static InByStatus inOfCases(Arena *a, CodeBlock *profiledBlock, const PropertyInlineCache *cache, const AccessCaseList *list, ExitSiteData exits)
{
    if (list->size == 1) {
        const AccessCase *access = list->data[0];
        if (!cache->tookSlowPath && (access->type == AccessCase_InMegamorphic || access->type == AccessCase_IndexedMegamorphicIn))
            return ICStatusOfAccess_of(ICStatus_Megamorphic);
        if (access->type == AccessCase_ProxyObjectIn || access->type == AccessCase_IndexedProxyObjectIn) {
            InByStatus result = ICStatusOfAccess_of(ICStatus_ProxyObject);
            appendICStatusVariant(a, &result, &(ICVariant){ .identifier = access->identifier, .offset = invalidOffset, .callLinkStatus = ICStatus_callLinkStatusAt(a, profiledBlock, cache, 0, access, exits) }, InByVariant_attemptToMerge);
            return result;
        }
    }
    InByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
    const bool isPrivate = cache->accessType == AccessType_HasPrivateName;
    for (uint32_t i = 0; i < list->size; ++i) {
        const AccessCase *access = list->data[i];
        if (access->viaGlobalProxy || access->polyProtoAccessChain || !AccessCase_requiresIdentifierNameMatch(access) || !access->structure)
            return takesSlowPath;
        const ComplexGetStatus complexGetStatus = ComplexGetStatus_computeFor(a, profiledBlock->vm, access->structure, access->conditionSet, CacheableIdentifier_uid(access->identifier), isPrivate);
        if (complexGetStatus.kind == ComplexGetStatus_ShouldSkip)
            continue;
        if (complexGetStatus.kind == ComplexGetStatus_TakesSlowPath || (access->type != AccessCase_InHit && access->type != AccessCase_InMiss))
            return takesSlowPath;
        if ((complexGetStatus.offset != invalidOffset) != (access->type == AccessCase_InHit))
            return takesSlowPath;
        const ICVariant variant = { .identifier = access->identifier, .structureSet = StructureSet_of(a, access->structure), .offset = complexGetStatus.offset, .conditionSet = complexGetStatus.conditionSet };
        if (!appendICStatusVariant(a, &result, &variant, InByVariant_attemptToMerge))
            return takesSlowPath;
    }
    return result;
}
static InByStatus inForPropertyInlineCache(Arena *a, CodeBlock *profiledBlock, PropertyInlineCache *cache, ExitSiteData exits)
{
    const PropertyInlineCacheSummary summary = PropertyInlineCache_summary(cache);
    if (summary == PropertyInlineCacheSummary_NoInformation)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    if (!isInlineable(summary))
        return takesSlowPath;
    switch ((CacheType)cache->cacheType) {
    case CacheType_Unset:
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    case CacheType_InByIdSelf: {
        Structure *structure = StructureID_decode(cache->inlineAccessBaseStructureID);
        if (Structure_takesSlowPathInDFGForImpureProperty(structure))
            return takesSlowPath;
        uint32_t attributes = 0;
        const ICVariant variant = { .identifier = cache->identifier, .structureSet = StructureSet_of(a, structure), .offset = Structure_getConcurrently(structure, CacheableIdentifier_uid(cache->identifier), &attributes) };
        if (variant.offset == invalidOffset || attributes & (CustomAccessor | CustomValue))
            return takesSlowPath;
        InByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
        appendICStatusVariant(a, &result, &variant, InByVariant_attemptToMerge);
        return result;
    }
    case CacheType_Stub: {
        AccessCaseList list;
        AccessCaseList_init(&list);
        PropertyInlineCache_listedAccessCases(cache, &list);
        const InByStatus result = inOfCases(a, profiledBlock, cache, &list, exits);
        AccessCaseList_destroy(&list);
        return result;
    }
    case CacheType_GetByIdSelf: case CacheType_GetByIdPrototype: case CacheType_PutByIdReplace: case CacheType_ArrayLength: case CacheType_StringLength:
        break;
    }
    return takesSlowPath;
}
bool InByStatus_takesSlowPath(const InByStatus *s) { return s->state == ICStatus_Megamorphic || s->state == ICStatus_LikelyTakesSlowPath; }
static InByStatus inForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index);
static const ICStatusOfAccess *recordedIn(const ICStatus *s) { return s->inStatus; }
static const ICStatusKind inKind = { InByVariant_attemptToMerge, inForPropertyInlineCache, inForBaseline, slowVersionOfOneState, NULL, recordedIn, .hasOneSlowState = true };
static InByStatus inForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index)
{
    (void)index;
    const InByStatus result = ofCacheUnderLock(&inKind, a, baselineBlock, cache, exits);
    return didExit && !InByStatus_takesSlowPath(&result) ? takesSlowPath : result;
}
InByStatus InByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&inKind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
void InByStatus_filter(Arena *a, InByStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }

/// `delete` and the brands: a list of cases, each about one structure. variantOf() is false for a case that ends in the slow way.
typedef bool VariantOfCase(Arena *a, const AccessCase *access, ICVariant *variant);
static ICStatusOfAccess computeFromCases(Arena *a, const PropertyInlineCache *cache, VariantOfCase *variantOf, AttemptToMerge *attemptToMerge)
{
    const PropertyInlineCacheSummary summary = PropertyInlineCache_summary(cache);
    if (summary == PropertyInlineCacheSummary_NoInformation)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    const ICStatusOfAccess slow = ICStatusOfAccess_of(cache->tookSlowPath ? ICStatus_ObservedTakesSlowPath : ICStatus_LikelyTakesSlowPath);
    if (!isInlineable(summary))
        return slow;
    if (cache->cacheType == CacheType_Unset)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    if (cache->cacheType != CacheType_Stub)
        return slow;
    ICStatusOfAccess result = ICStatusOfAccess_of(ICStatus_Simple);
    AccessCaseList list;
    AccessCaseList_init(&list);
    PropertyInlineCache_listedAccessCases(cache, &list);
    for (uint32_t i = 0; i < list.size; ++i) {
        ICVariant variant = { .identifier = list.data[i]->identifier, .offset = invalidOffset };
        if (list.data[i]->structure)
            variant.structureSet = StructureSet_of(a, list.data[i]->structure);
        if (!variantOf(a, list.data[i], &variant) || !appendICStatusVariant(a, &result, &variant, attemptToMerge)) {
            result = slow;
            break;
        }
    }
    AccessCaseList_destroy(&list);
    return result;
}
static bool deleteVariantOf(Arena *a, const AccessCase *access, ICVariant *v)
{
    (void)a;
    if (access->type == AccessCase_DeleteMiss || access->type == AccessCase_DeleteNonConfigurable) {
        v->isHit = access->type == AccessCase_DeleteMiss;
        return true;
    }
    ASSERT(access->type == AccessCase_Delete || access->type == AccessCase_IndexedInt32Delete || access->type == AccessCase_IndexedDoubleDelete || access->type == AccessCase_IndexedContiguousDelete);
    if (access->type != AccessCase_Delete)
        return false;
    PropertyOffset offset = invalidOffset;
    v->newStructure = Structure_removePropertyTransitionFromExistingStructureConcurrently(access->structure, CacheableIdentifier_uid(access->identifier), &offset);
    ASSERT(!v->newStructure || offset == access->offset);
    v->isHit = true, v->offset = access->offset;
    return v->newStructure;
}
static bool checkBrandVariantOf(Arena *a, const AccessCase *access, ICVariant *v)
{
    (void)a, (void)v;
    ASSERT(access->type == AccessCase_CheckPrivateBrand && access->structure);
    return true;
}
static bool setBrandVariantOf(Arena *a, const AccessCase *access, ICVariant *v)
{
    (void)a;
    ASSERT(access->type == AccessCase_SetPrivateBrand && access->structure);
    v->newStructure = Structure_setBrandTransitionFromExistingStructureConcurrently(access->structure, CacheableIdentifier_uid(access->identifier));
    return v->newStructure;
}
static const ICStatusOfAccess *recordedDelete(const ICStatus *s) { return s->deleteStatus; }
#define LOKMA_KIND(name, Variant, variantOf, recorded) \
    static ICStatusOfAccess name##ForPropertyInlineCache(Arena *a, CodeBlock *block, PropertyInlineCache *cache, ExitSiteData exits) { return (void)block, (void)exits, computeFromCases(a, cache, variantOf, Variant##_attemptToMerge); } \
    static ICStatusOfAccess name##ForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index); \
    static const ICStatusKind name##Kind = { Variant##_attemptToMerge, name##ForPropertyInlineCache, name##ForBaseline, slowVersion, NULL, recorded }; \
    static ICStatusOfAccess name##ForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index) \
    { \
        (void)index; \
        const ICStatusOfAccess result = ofCacheUnderLock(&name##Kind, a, baselineBlock, cache, exits); \
        return didExit ? slowVersion(&result) : result; \
    }
LOKMA_KIND(delete, DeleteByVariant, deleteVariantOf, recordedDelete)
LOKMA_KIND(checkBrand, CheckPrivateBrandVariant, checkBrandVariantOf, NULL)
LOKMA_KIND(setBrand, SetPrivateBrandVariant, setBrandVariantOf, NULL)
#undef LOKMA_KIND
DeleteByStatus DeleteByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&deleteKind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
CheckPrivateBrandStatus CheckPrivateBrandStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&checkBrandKind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
SetPrivateBrandStatus SetPrivateBrandStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&setBrandKind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
void DeleteByStatus_filter(Arena *a, DeleteByStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }
void CheckPrivateBrandStatus_filter(Arena *a, CheckPrivateBrandStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }
void SetPrivateBrandStatus_filter(Arena *a, SetPrivateBrandStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }

/// As in JavaScriptCore the variants of a list come with the state NoInformation, and one that overlaps another is left out: whoever uses a variant asks for its prototype first.
static InstanceOfStatus instanceOfForPropertyInlineCache(Arena *a, VM *vm, const PropertyInlineCache *cache)
{
    const PropertyInlineCacheSummary summary = PropertyInlineCache_summary(cache);
    if (summary == PropertyInlineCacheSummary_NoInformation)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    if (!isInlineable(summary) || cache->cacheType != CacheType_Stub)
        return takesSlowPath;
    InstanceOfStatus result = ICStatusOfAccess_of(ICStatus_NoInformation);
    AccessCaseList list;
    AccessCaseList_init(&list);
    PropertyInlineCache_listedAccessCases(cache, &list);
    for (uint32_t i = 0; i < list.size; ++i) {
        const AccessCase *access = list.data[i];
        if (access->type == AccessCase_InstanceOfMegamorphic) {
            result = ICStatusOfAccess_of(ICStatus_Megamorphic);
            break;
        }
        if (!ObjectPropertyConditionSet_structuresEnsureValidity(vm, access->conditionSet)) {
            result = takesSlowPath;
            break;
        }
        const ICVariant variant = { .structureSet = StructureSet_of(a, access->structure), .conditionSet = ICStatus_keepConditions(a, access->conditionSet), .prototype = access->prototype, .isHit = access->type == AccessCase_InstanceOfHit, .offset = invalidOffset };
        appendICStatusVariant(a, &result, &variant, InstanceOfVariant_attemptToMerge);
    }
    AccessCaseList_destroy(&list);
    return result;
}
InstanceOfStatus InstanceOfStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, BytecodeIndex index)
{
    const ICStatus *status = ICStatusMap_get(baselineMap, (CodeOrigin){ NULL, index });
    Lock_lock(&baselineBlock->lock);
    const InstanceOfStatus result = instanceOfForPropertyInlineCache(a, baselineBlock->vm, status ? status->propertyCache : NULL);
    Lock_unlock(&baselineBlock->lock);
    return result.state != ICStatus_LikelyTakesSlowPath && hasBadCacheExitSite(baselineBlock, index) ? takesSlowPath : result;
}
JSObject *InstanceOfStatus_commonPrototype(const InstanceOfStatus *s)
{
    for (uint32_t i = 1; i < s->variantCount; ++i) {
        if (s->variants[i].prototype != s->variants[0].prototype)
            return NULL;
    }
    return s->variantCount ? s->variants[0].prototype : NULL;
}
void InstanceOfStatus_filter(Arena *a, InstanceOfStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }
