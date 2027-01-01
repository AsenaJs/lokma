/// What the DFG hears of a place that writes a property. After bytecode/PutByStatus.cpp (two-clause BSD).
#include "ICStatuses.h"
#include "InlineCacheWanted.h"
#include "StructureInternals.h"

static bool append(Arena *a, PutByStatus *s, const ICVariant *v) { return appendICStatusVariant(a, s, v, PutByVariant_attemptToMerge); }
static PutByStatus simple(const ICVariant *v)
{
    PutByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
    result.variants[result.variantCount++] = *v;
    return result;
}
static ICVariant variantOf(Arena *a, PutByVariantKind kind, CacheableIdentifier identifier, Structure *structure, PropertyOffset offset)
{
    return (ICVariant){ .kind = (uint8_t)kind, .identifier = identifier, .structureSet = StructureSet_of(a, structure), .offset = offset };
}

static PutByStatus computeFromLLInt(Arena *a, CodeBlock *profiledBlock, BytecodeIndex index)
{
    const PutByStatus noInformation = ICStatusOfAccess_of(ICStatus_NoInformation);
    const CacheableIdentifier none = { 0 };
    const JSInstruction i = JSInstructionStream_at(profiledBlock->instructionsRawPointer, BytecodeIndex_offset(index));
    switch (i.opcodeID) {
    case op_put_by_id:
        break;
    case op_enumerator_put_by_val: case op_put_by_val: case op_put_by_val_direct: case op_put_private_name:
        return noInformation;
    default:
        RELEASE_ASSERT(!"an instruction that writes");
    }
    const OpPutById_Metadata *metadata = MetadataTable_get(profiledBlock->metadata, op_put_by_id, (uint32_t)i.metadataID);
    const JSAtom uid = profiledBlock->unlinkedCode->identifiers[i.operands[1]];
    const StructureID structureID = __atomic_load_n(&metadata->oldStructureID, __ATOMIC_RELAXED), newStructureID = __atomic_load_n(&metadata->newStructureID, __ATOMIC_RELAXED);
    if (!structureID)
        return ICStatusOfAccess_of(__atomic_load_n(&metadata->sawReplace, __ATOMIC_RELAXED) ? ICStatus_LikelyTakesSlowPath : ICStatus_NoInformation);
    Structure *structure = StructureID_decode(structureID);
    if (!newStructureID) {
        const PropertyOffset offset = Structure_getConcurrently(structure, uid, NULL);
        if (offset == invalidOffset)
            return noInformation;
        const ICVariant replace = variantOf(a, PutByVariant_Replace, none, structure, offset);
        return simple(&replace);
    }
    Structure *newStructure = StructureID_decode(newStructureID);
    ASSERT(InlineWatchpointSet_hasBeenInvalidated(&structure->transitionWatchpointSet));
    ICVariant transition = variantOf(a, PutByVariant_Transition, none, structure, Structure_getConcurrently(newStructure, uid, NULL));
    transition.newStructure = newStructure;
    if (transition.offset == invalidOffset)
        return noInformation;
    const bool isDirect = i.operands[3] & 1;
    if (!isDirect) {
        transition.conditionSet = ICStatus_takeConditions(a, generateConditionsForPropertySetterMissConcurrently(profiledBlock->vm, profiledBlock->globalObject, structure, uid));
        if (!ObjectPropertyConditionSet_isValid(transition.conditionSet))
            return noInformation;
    }
    return simple(&transition);
}

static PutByStatus computeForPropertyInlineCache(Arena *a, CodeBlock *profiledBlock, PropertyInlineCache *cache, ExitSiteData exits)
{
    VM *vm = profiledBlock->vm;
    const PropertyInlineCacheSummary summary = PropertyInlineCache_summary(cache);
    if (summary == PropertyInlineCacheSummary_NoInformation)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    const PutByStatus slow = ICStatusOfAccess_of(ICStatusState_slowVersion(summary, cache));
    if (!isInlineable(summary))
        return slow;
    switch ((CacheType)cache->cacheType) {
    case CacheType_PutByIdReplace: {
        Structure *structure = StructureID_decode(cache->inlineAccessBaseStructureID);
        const ICVariant replace = variantOf(a, PutByVariant_Replace, cache->identifier, structure, Structure_getConcurrently(structure, CacheableIdentifier_uid(cache->identifier), NULL));
        return replace.offset == invalidOffset ? slow : simple(&replace);
    }
    case CacheType_Stub:
        break;
    case CacheType_Unset: case CacheType_GetByIdSelf: case CacheType_GetByIdPrototype: case CacheType_InByIdSelf: case CacheType_ArrayLength: case CacheType_StringLength:
        return slow;
    }
    PutByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
    AccessCaseList list;
    AccessCaseList_init(&list);
    PropertyInlineCache_listedAccessCases(cache, &list);
    if (list.size == 1) {
        const AccessCase *access = list.data[0];
        if (!cache->tookSlowPath && (access->type == AccessCase_StoreMegamorphic || access->type == AccessCase_IndexedMegamorphicStore)) {
            result = ICStatusOfAccess_of(ICStatus_Megamorphic);
            goto done;
        }
        if (access->type == AccessCase_ProxyObjectStore || access->type == AccessCase_IndexedProxyObjectStore) {
            ICVariant proxy = { .kind = PutByVariant_Proxy, .identifier = access->identifier, .offset = invalidOffset, .callLinkStatus = ICStatus_callLinkStatusAt(a, profiledBlock, cache, 0, access, exits) };
            if (access->structure)
                proxy.structureSet = StructureSet_of(a, access->structure);
            result = ICStatusOfAccess_of(ICStatus_ProxyObject);
            append(a, &result, &proxy);
            goto done;
        }
    }
    for (uint32_t i = 0; i < list.size; ++i) {
        const AccessCase *access = list.data[i];
        if (access->polyProtoAccessChain)
            goto takesSlowPath;
        ICVariant variant = { .identifier = access->identifier, .viaGlobalProxy = access->viaGlobalProxy, .offset = invalidOffset };
        if (access->structure)
            variant.structureSet = StructureSet_of(a, access->structure);
        switch (access->type) {
        case AccessCase_Replace:
            variant.kind = PutByVariant_Replace, variant.offset = Structure_getConcurrently(access->structure, CacheableIdentifier_uid(access->identifier), NULL);
            if (variant.offset == invalidOffset)
                goto takesSlowPath;
            break;
        case AccessCase_Transition:
            variant.kind = PutByVariant_Transition, variant.newStructure = access->newStructure, variant.viaGlobalProxy = false;
            variant.offset = Structure_getConcurrently(access->newStructure, CacheableIdentifier_uid(access->identifier), NULL);
            if (variant.offset == invalidOffset || !ObjectPropertyConditionSet_structuresEnsureValidity(vm, access->conditionSet))
                goto takesSlowPath;
            variant.conditionSet = ICStatus_keepConditions(a, access->conditionSet);
            break;
        case AccessCase_CustomAccessorSetter: {
            if (!ObjectPropertyConditionSet_isStillValid(vm, access->conditionSet))
                continue;
            const JSObject *alternateBase = AccessCase_tryGetAlternateBase(access);
            const Structure *current = alternateBase ? JSCell_structure(&alternateBase->cell) : access->structure;
            if (current->realm != profiledBlock->globalObject)
                goto takesSlowPath;
            variant.kind = PutByVariant_CustomAccessorSetter, variant.conditionSet = ICStatus_keepConditions(a, access->conditionSet), variant.customAccessor = access->customAccessor;
            result.state = ICStatus_CustomAccessor;
            break;
        }
        case AccessCase_Setter: {
            const ComplexGetStatus complexGetStatus = ComplexGetStatus_computeFor(a, vm, access->structure, access->conditionSet, CacheableIdentifier_uid(access->identifier), false);
            if (complexGetStatus.kind == ComplexGetStatus_ShouldSkip)
                continue;
            if (complexGetStatus.kind == ComplexGetStatus_TakesSlowPath || !(complexGetStatus.attributes & Accessor))
                goto takesSlowPath;
            variant.kind = PutByVariant_Setter, variant.offset = complexGetStatus.offset, variant.conditionSet = complexGetStatus.conditionSet;
            variant.callLinkStatus = ICStatus_callLinkStatusAt(a, profiledBlock, cache, i, access, exits);
            break;
        }
        case AccessCase_CustomValueSetter:
            result = ICStatusOfAccess_of(ICStatus_MakesCalls);
            goto done;
        default:
            goto takesSlowPath;
        }
        if (!append(a, &result, &variant))
            goto takesSlowPath;
    }
    goto done;
takesSlowPath:
    result = slow;
done:
    AccessCaseList_destroy(&list);
    return result;
}

bool PutByStatus_takesSlowPath(const PutByStatus *s)
{
    return s->state == ICStatus_CustomAccessor || s->state == ICStatus_Megamorphic || s->state == ICStatus_LikelyTakesSlowPath || s->state == ICStatus_ObservedTakesSlowPath;
}
bool PutByStatus_makesCalls(const PutByStatus *s)
{
    switch ((ICStatusState)s->state) {
    case ICStatus_NoInformation: case ICStatus_LikelyTakesSlowPath: case ICStatus_ObservedTakesSlowPath: case ICStatus_ModuleNamespace:
        return false;
    case ICStatus_MakesCalls: case ICStatus_ObservedSlowPathAndMakesCalls: case ICStatus_Megamorphic: case ICStatus_CustomAccessor: case ICStatus_ProxyObject:
        return true;
    case ICStatus_Simple:
        for (uint32_t i = 0; i < s->variantCount; ++i) {
            if (PutByVariant_makesCalls(&s->variants[i]))
                return true;
        }
        return false;
    }
    abort();
}
static PutByStatus slowVersion(const PutByStatus *s)
{
    const bool calls = PutByStatus_makesCalls(s);
    return ICStatusOfAccess_of(ICStatusOfAccess_observedSlowPath(s) ? calls ? ICStatus_ObservedSlowPathAndMakesCalls : ICStatus_ObservedTakesSlowPath : calls ? ICStatus_MakesCalls : ICStatus_LikelyTakesSlowPath);
}
static PutByStatus computeForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index)
{
    if (didExit)
        return ICStatusOfAccess_of(ICStatus_LikelyTakesSlowPath);
    Lock_lock(&baselineBlock->lock);
    PutByStatus result = computeForPropertyInlineCache(a, baselineBlock, cache, exits);
    if (!ICStatusOfAccess_isSet(&result))
        result = computeFromLLInt(a, baselineBlock, index);
    Lock_unlock(&baselineBlock->lock);
    return result;
}
static const ICStatusOfAccess *recorded(const ICStatus *s) { return s->putStatus; }
static const ICStatusKind kind = { PutByVariant_attemptToMerge, computeForPropertyInlineCache, computeForBaseline, slowVersion, PutByStatus_makesCalls, recorded };
PutByStatus PutByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&kind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
/// A transition of which only the new structure is left is a replacement.
void PutByStatus_filter(Arena *a, PutByStatus *s, const StructureSet *set)
{
    if (s->state != ICStatus_Simple)
        return;
    ICStatusOfAccess_filter(a, s, set);
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        ICVariant *v = &s->variants[i];
        if (v->kind == PutByVariant_Transition && StructureSet_onlyStructure(&v->structureSet) == v->newStructure)
            v->kind = PutByVariant_Replace, v->newStructure = NULL, v->conditionSet = NULL;
    }
}

PutByStatus PutByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier identifier, bool isDirect, uint8_t privateFieldPutKind)
{
    enum { None, Set, Define };
    const JSAtom uid = CacheableIdentifier_uid(identifier);
    const PutByStatus slow = ICStatusOfAccess_of(ICStatus_LikelyTakesSlowPath);
    if (JSAtom_isTaggedIndex(uid))
        return slow;
    if (!set->size)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    VM *vm = HeapCell_vm(set->list[0]);
    PutByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
    for (uint32_t i = 0; i < set->size; ++i) {
        Structure *structure = set->list[i];
        if ((Structure_typeInfo(structure).flags & OverridesGetOwnPropertySlot && Structure_type(structure) != GlobalObjectType) || !Structure_propertyAccessesAreCacheable(structure))
            return slow;
        uint32_t attributes = 0;
        PropertyOffset offset = Structure_getConcurrently(structure, uid, &attributes);
        if (offset != invalidOffset) {
            if (privateFieldPutKind == Define)
                return slow;
            if (attributes & (CustomAccessor | CustomValue))
                return ICStatusOfAccess_of(ICStatus_MakesCalls);
            if (attributes & (Accessor | ReadOnly))
                return slow;
            ICVariant variant = variantOf(a, PutByVariant_Replace, identifier, structure, offset);
            if (isDirect && attributes) {
                variant.kind = PutByVariant_Transition, variant.newStructure = Structure_attributeChangeTransitionToExistingStructureConcurrently(structure, uid, 0, &variant.offset);
                if (!variant.newStructure)
                    return slow;
            } else {
                const WatchpointSet *replaceSet = Structure_propertyReplacementWatchpointSet(structure, offset);
                if (!replaceSet || WatchpointSet_isStillValid(replaceSet))
                    return slow;
            }
            if (!append(a, &result, &variant))
                return slow;
            continue;
        }
        if (privateFieldPutKind == Set || Structure_hasNonReifiedStaticProperty(structure, uid) || Structure_isDictionary(structure) || !Structure_isObject(structure))
            return slow;
        if (Structure_hasAnyOfBitFieldFlags(structure, Structure_mayBePrototype))
            return slow;
        if (privateFieldPutKind == Define && !Structure_isStructureExtensible(structure))
            return slow;
        ObjectPropertyConditionSet *conditionSet = NULL;
        if (!isDirect) {
            ASSERT(privateFieldPutKind == None);
            conditionSet = ICStatus_takeConditions(a, generateConditionsForPropertySetterMissConcurrently(vm, ctx, structure, uid));
            if (!ObjectPropertyConditionSet_isValid(conditionSet))
                return slow;
        }
        Structure *transition = Structure_addPropertyTransitionToExistingStructureConcurrently(structure, uid, 0, &offset);
        if (!transition)
            return slow;
        ICVariant variant = variantOf(a, PutByVariant_Transition, identifier, structure, offset);
        variant.newStructure = transition, variant.conditionSet = conditionSet;
        if (!append(a, &result, &variant))
            return slow;
    }
    return result;
}
