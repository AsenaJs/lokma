/// What the DFG hears of a place that reads a property. After bytecode/GetByStatus.cpp (two-clause BSD).
#include "ICStatuses.h"
#include "InlineCacheWanted.h"
#include "StructureInternals.h"
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};
/// The checkpoints of BytecodeList.rb.
enum { OpIteratorOpen_getNext = 1, OpAsyncIteratorOpen_getNext = 1, OpIteratorNext_getDone = 1, OpIteratorNext_getValue = 2, OpInstanceof_getHasInstance = 0, OpInstanceof_getPrototype = 1 };

static GetByStatus seenInJIT(ICStatusState state) { return (GetByStatus){ .state = (uint8_t)state, .wasSeenInJIT = true }; }
static bool append(Arena *a, GetByStatus *s, const ICVariant *v) { return appendICStatusVariant(a, s, v, GetByVariant_attemptToMerge); }

/// The metadata of the interpreter that belong to `index`, and the name; NULL for an instruction that keeps nothing which can be used here.
static const GetByIdModeMetadata *modeMetadataFor(CodeBlock *code, const JSInstruction *i, uint32_t checkpoint, void *record, JSAtom *uid)
{
    switch (i->opcodeID) {
    case op_get_by_id:
        *uid = code->unlinkedCode->identifiers[i->operands[2]];
        return record;
    case op_get_length:
        *uid = JS_ATOM_length;
        return &((OpGetLength_Metadata *)record)->modeMetadata;
    case op_iterator_open:
        ASSERT(checkpoint == OpIteratorOpen_getNext);
        *uid = JS_ATOM_next;
        return &((OpIteratorOpen_Metadata *)record)->modeMetadata;
    case op_async_iterator_open:
        ASSERT(checkpoint == OpAsyncIteratorOpen_getNext);
        *uid = JS_ATOM_next;
        return &((OpAsyncIteratorOpen_Metadata *)record)->modeMetadata;
    case op_iterator_next: {
        const bool isDone = checkpoint == OpIteratorNext_getDone;
        ASSERT(isDone || checkpoint == OpIteratorNext_getValue);
        *uid = isDone ? JS_ATOM_done : JS_ATOM_value;
        return isDone ? &((OpIteratorNext_Metadata *)record)->doneModeMetadata : &((OpIteratorNext_Metadata *)record)->valueModeMetadata;
    }
    case op_instanceof: {
        const bool isHasInstance = checkpoint == OpInstanceof_getHasInstance;
        RELEASE_ASSERT(isHasInstance || checkpoint == OpInstanceof_getPrototype);
        *uid = isHasInstance ? JS_ATOM_Symbol_hasInstance : JS_ATOM_prototype;
        return isHasInstance ? &((OpInstanceof_Metadata *)record)->hasInstanceModeMetadata : &((OpInstanceof_Metadata *)record)->prototypeModeMetadata;
    }
    }
    return NULL;
}
static GetByStatus computeFromLLInt(Arena *a, CodeBlock *profiledBlock, BytecodeIndex index)
{
    const GetByStatus noInformation = ICStatusOfAccess_of(ICStatus_NoInformation);
    const JSInstruction i = JSInstructionStream_at(profiledBlock->instructionsRawPointer, BytecodeIndex_offset(index));
    JSAtom uid = 0;
    StructureID structureID;
    switch (i.opcodeID) {
    case op_get_by_val: case op_get_by_val_with_this: case op_get_by_id_with_this: case op_enumerator_get_by_val: case op_get_private_name:
        return noInformation;
    }
    void *record = MetadataTable_get(profiledBlock->metadata, (OpcodeID)i.opcodeID, (uint32_t)i.metadataID);
    if (i.opcodeID == op_get_by_id_direct) {
        uid = profiledBlock->unlinkedCode->identifiers[i.operands[2]];
        structureID = __atomic_load_n(&((OpGetByIdDirect_Metadata *)record)->structureID, __ATOMIC_RELAXED);
    } else {
        const GetByIdModeMetadata *mode = modeMetadataFor(profiledBlock, &i, BytecodeIndex_checkpoint(index), record, &uid);
        ASSERT(mode);
        if (!mode || __atomic_load_n(&mode->mode, __ATOMIC_RELAXED) != GetByIdMode_Default)
            return noInformation;
        structureID = __atomic_load_n(&mode->defaultMode.structureID, __ATOMIC_RELAXED);
    }
    if (!structureID)
        return noInformation;
    Structure *structure = StructureID_decode(structureID);
    if (Structure_takesSlowPathInDFGForImpureProperty(structure))
        return noInformation;
    uint32_t attributes = 0;
    ICVariant variant = { .structureSet = StructureSet_of(a, structure), .offset = Structure_getConcurrently(structure, uid, &attributes) };
    if (variant.offset == invalidOffset || attributes & (Accessor | CustomAccessor | CustomValue))
        return noInformation;
    GetByStatus result = ICStatusOfAccess_of(ICStatus_Simple);
    append(a, &result, &variant);
    return result;
}

/// The place that the structures describe has to be of the kind that the case was made for.
static bool isOfKind(const AccessCase *access, const ComplexGetStatus *status)
{
    const bool isMiss = access->type == AccessCase_Miss, expectsAccessor = !isMiss && access->type != AccessCase_Load;
    return isMiss == (status->offset == invalidOffset) && expectsAccessor == !!(status->attributes & Accessor) && !(status->attributes & (CustomAccessor | CustomValue));
}
static GetByStatus computeForPropertyInlineCacheWithoutExitSiteFeedback(Arena *a, CodeBlock *profiledBlock, PropertyInlineCache *cache, ExitSiteData exits)
{
    VM *vm = profiledBlock->vm;
    const PropertyInlineCacheSummary summary = PropertyInlineCache_summary(cache);
    if (summary == PropertyInlineCacheSummary_NoInformation)
        return seenInJIT(ICStatus_NoInformation);
    const GetByStatus slow = seenInJIT(ICStatusState_slowVersion(summary, cache));
    if (!isInlineable(summary))
        return slow;
    GetByStatus result = seenInJIT(ICStatus_Simple);
    switch ((CacheType)cache->cacheType) {
    case CacheType_Unset:
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    case CacheType_GetByIdSelf: {
        Structure *structure = StructureID_decode(cache->inlineAccessBaseStructureID);
        if (Structure_takesSlowPathInDFGForImpureProperty(structure))
            return slow;
        uint32_t attributes = 0;
        ICVariant variant = { .identifier = cache->identifier, .structureSet = StructureSet_of(a, structure), .offset = Structure_getConcurrently(structure, CacheableIdentifier_uid(cache->identifier), &attributes) };
        if (variant.offset == invalidOffset || attributes & (Accessor | CustomAccessor | CustomValue))
            return slow;
        append(a, &result, &variant);
        return result;
    }
    case CacheType_Stub:
        break;
    case CacheType_GetByIdPrototype: case CacheType_PutByIdReplace: case CacheType_InByIdSelf: case CacheType_ArrayLength: case CacheType_StringLength:
        return slow;
    }
    AccessCaseList list;
    AccessCaseList_init(&list);
    PropertyInlineCache_listedAccessCases(cache, &list);
    if (list.size == 1) {
        const AccessCase *access = list.data[0];
        if (access->type == AccessCase_ModuleNamespaceLoad) {
            result = seenInJIT(ICStatus_ModuleNamespace);
            result.moduleNamespaceData.moduleNamespaceObject = access->moduleNamespaceObject, result.moduleNamespaceData.moduleEnvironment = access->moduleEnvironment;
            result.moduleNamespaceData.scopeOffset = access->scopeOffset, result.moduleNamespaceData.identifier = access->identifier;
            goto done;
        }
        if (access->type == AccessCase_ProxyObjectLoad || access->type == AccessCase_IndexedProxyObjectLoad) {
            result = seenInJIT(ICStatus_ProxyObject);
            append(a, &result, &(ICVariant){ .identifier = access->identifier, .offset = invalidOffset, .callLinkStatus = ICStatus_callLinkStatusAt(a, profiledBlock, cache, 0, access, exits) });
            goto done;
        }
        if (!cache->tookSlowPath && (access->type == AccessCase_LoadMegamorphic || access->type == AccessCase_IndexedMegamorphicLoad)) {
            result = seenInJIT(ICStatus_Megamorphic);
            goto done;
        }
        if (!cache->tookSlowPath && access->type == AccessCase_LoadMegamorphicGetter) {
            result = seenInJIT(ICStatus_MakesCalls);
            goto done;
        }
    }
    for (uint32_t i = 0; i < list.size; ++i) {
        const AccessCase *access = list.data[i];
        Structure *structure = access->structure;
        if (access->polyProtoAccessChain || !AccessCase_requiresIdentifierNameMatch(access) || !structure)
            goto takesSlowPath;
        ICVariant variant = { .identifier = access->identifier, .structureSet = StructureSet_of(a, structure), .viaGlobalProxy = access->viaGlobalProxy, .offset = invalidOffset };
        if (access->type == AccessCase_CustomAccessorGetter) {
            if (!ObjectPropertyConditionSet_isStillValid(vm, access->conditionSet))
                continue;
            const JSObject *alternateBase = AccessCase_tryGetAlternateBase(access);
            const Structure *current = alternateBase ? JSCell_structure(&alternateBase->cell) : structure;
            if (current->realm != profiledBlock->globalObject)
                goto takesSlowPath;
            variant.conditionSet = ICStatus_keepConditions(a, access->conditionSet), variant.customAccessor = access->customAccessor;
            if (!append(a, &result, &variant))
                goto takesSlowPath;
            result.state = ICStatus_CustomAccessor;
            continue;
        }
        const bool isPrivate = cache->accessType == AccessType_GetPrivateName || cache->accessType == AccessType_GetPrivateNameById;
        const ComplexGetStatus complexGetStatus = ComplexGetStatus_computeFor(a, vm, structure, access->conditionSet, CacheableIdentifier_uid(access->identifier), isPrivate);
        if (complexGetStatus.kind == ComplexGetStatus_ShouldSkip)
            continue;
        if (complexGetStatus.kind == ComplexGetStatus_TakesSlowPath)
            goto takesSlowPath;
        if (!isOfKind(access, &complexGetStatus))
            goto takesSlowPath;
        if (access->type == AccessCase_IntrinsicGetter)
            variant.intrinsicFunction = access->intrinsicFunction;
        else if (access->type == AccessCase_Getter)
            variant.callLinkStatus = ICStatus_callLinkStatusAt(a, profiledBlock, cache, i, access, exits);
        else if (access->type != AccessCase_Load && access->type != AccessCase_GetGetter && access->type != AccessCase_Miss)
            goto takesSlowPath;
        ASSERT(!isPrivate || complexGetStatus.offset != invalidOffset);
        variant.offset = complexGetStatus.offset, variant.conditionSet = complexGetStatus.conditionSet;
        if (!append(a, &result, &variant) || result.state == ICStatus_CustomAccessor)
            goto takesSlowPath;
    }
    goto done;
takesSlowPath:
    result = slow;
done:
    AccessCaseList_destroy(&list);
    return result;
}

bool GetByStatus_takesSlowPath(const GetByStatus *s)
{
    switch ((ICStatusState)s->state) {
    case ICStatus_NoInformation: case ICStatus_Simple: case ICStatus_ProxyObject:
        return false;
    case ICStatus_CustomAccessor: case ICStatus_Megamorphic: case ICStatus_ModuleNamespace: case ICStatus_LikelyTakesSlowPath: case ICStatus_ObservedTakesSlowPath: case ICStatus_MakesCalls:
    case ICStatus_ObservedSlowPathAndMakesCalls:
        return true;
    }
    abort();
}
bool GetByStatus_makesCalls(const GetByStatus *s)
{
    switch ((ICStatusState)s->state) {
    case ICStatus_NoInformation: case ICStatus_LikelyTakesSlowPath: case ICStatus_ObservedTakesSlowPath: case ICStatus_CustomAccessor: case ICStatus_ModuleNamespace:
        return false;
    case ICStatus_Simple:
        for (uint32_t i = 0; i < s->variantCount; ++i) {
            if (s->variants[i].callLinkStatus)
                return true;
        }
        return false;
    case ICStatus_ProxyObject: case ICStatus_MakesCalls: case ICStatus_ObservedSlowPathAndMakesCalls: case ICStatus_Megamorphic:
        return true;
    }
    abort();
}
static GetByStatus slowVersion(const GetByStatus *s)
{
    const bool calls = GetByStatus_makesCalls(s);
    GetByStatus result = ICStatusOfAccess_of(ICStatusOfAccess_observedSlowPath(s) ? calls ? ICStatus_ObservedSlowPathAndMakesCalls : ICStatus_ObservedTakesSlowPath : calls ? ICStatus_MakesCalls : ICStatus_LikelyTakesSlowPath);
    result.wasSeenInJIT = s->wasSeenInJIT;
    return result;
}
static GetByStatus computeForBaseline(Arena *a, CodeBlock *baselineBlock, PropertyInlineCache *cache, ExitFlag didExit, ExitSiteData exits, BytecodeIndex index)
{
    Lock_lock(&baselineBlock->lock);
    GetByStatus result = computeForPropertyInlineCacheWithoutExitSiteFeedback(a, baselineBlock, cache, exits);
    if (didExit)
        result = slowVersion(&result);
    else if (!ICStatusOfAccess_isSet(&result))
        result = computeFromLLInt(a, baselineBlock, index);
    Lock_unlock(&baselineBlock->lock);
    return result;
}
static const ICStatusOfAccess *recorded(const ICStatus *s) { return s->getStatus; }
static const ICStatusKind kind = { GetByVariant_attemptToMerge, computeForPropertyInlineCacheWithoutExitSiteFeedback, computeForBaseline, slowVersion, GetByStatus_makesCalls, recorded, .megamorphicYieldsToCustomAccessor = true };
GetByStatus GetByStatus_computeFor(Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *dfgContextStack, CodeOrigin origin)
{
    return ICStatusOfAccess_computeFor(&kind, a, baselineBlock, baselineMap, dfgContextStack, origin);
}
void GetByStatus_filter(Arena *a, GetByStatus *s, const StructureSet *set) { ICStatusOfAccess_filter(a, s, set); }
void GetByStatus_filterById(GetByStatus *s, JSAtom uid)
{
    uint32_t matching = 0;
    for (uint32_t i = 0; i < s->variantCount; ++i)
        matching += CacheableIdentifier_uid(s->variants[i].identifier) == uid;
    if (s->state != ICStatus_Simple || !matching)
        return;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        if (CacheableIdentifier_uid(s->variants[i].identifier) == uid)
            s->variants[kept++] = s->variants[i];
    }
    s->variantCount = (uint8_t)kept;
}
CacheType GetByStatus_preferredCacheType(const GetByStatus *s)
{
    if (s->state != ICStatus_Simple)
        return CacheType_GetByIdSelf;
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        if (ObjectPropertyConditionSet_isEmpty(s->variants[i].conditionSet))
            return CacheType_GetByIdSelf;
    }
    return CacheType_GetByIdPrototype;
}

static bool answersByItself(const Structure *s) { return Structure_typeInfo(s).flags & OverridesGetOwnPropertySlot; }
/// Whether the conditions are "not here" for each object on the way and "here, a plain value" for the last one, and nothing on the way answers by itself.
static bool sayWhereThePlainValueIs(const ObjectPropertyConditionSet *conditions)
{
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(conditions); ++i) {
        const ObjectPropertyCondition *condition = &conditions->conditions[i];
        const Structure *current = JSCell_structure(&condition->object->cell);
        if (answersByItself(current) || !Structure_propertyAccessesAreCacheable(current))
            return false;
        if (i + 1 == conditions->size)
            return condition->kind == PropertyCondition_Presence && !(condition->attributes & (Accessor | CustomAccessor | CustomValue));
        if (Structure_hasPolyProto(current) || condition->kind != PropertyCondition_Absence)
            return false;
    }
    return false;
}
/// One structure whose prototypes have the name.
static bool attemptToFold(Arena *a, VM *vm, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier identifier, GetByStatus *result)
{
    enum { maxPrototypeWalkDepth = 8 };
    const JSAtom uid = CacheableIdentifier_uid(identifier);
    Structure *structure = StructureSet_onlyStructure(set);
    if (!structure || Structure_isDictionary(structure))
        return false;
    JSObject *prototype = NULL;
    Structure *current = structure;
    for (int depth = 0; depth < maxPrototypeWalkDepth; ++depth) {
        if (answersByItself(current) || !Structure_propertyAccessesAreCacheable(current))
            return false;
        uint32_t attributes = 0;
        if (Structure_getConcurrently(current, uid, &attributes) != invalidOffset) {
            if (!prototype || attributes & (Accessor | CustomAccessor | CustomValue))
                return false;
            ObjectPropertyConditionSet *conditions = ICStatus_takeConditions(a, generateConditionsForPrototypePropertyHitConcurrently(vm, ctx, structure, prototype, uid));
            if (!ObjectPropertyConditionSet_isValid(conditions) || !sayWhereThePlainValueIs(conditions))
                return false;
            *result = ICStatusOfAccess_of(ICStatus_Simple);
            return append(a, result, &(ICVariant){ .identifier = identifier, .structureSet = StructureSet_of(a, structure), .offset = conditions->conditions[conditions->size - 1].offset, .conditionSet = conditions });
        }
        if (Structure_hasPolyProto(current) || Structure_hasNonReifiedStaticProperty(current, uid))
            return false;
        if (Structure_isObject(current))
            prototype = JSValue_isCell(current->prototype) ? (JSObject *)JSValue_asCell(current->prototype) : NULL;
        else
            prototype = JSGlobalObject_prototypeForPrimitive(ctx, Structure_type(current));
        if (!prototype)
            return false;
        current = JSCell_structure(&prototype->cell);
    }
    return false;
}
GetByStatus GetByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier identifier, bool isDirect)
{
    if (!set->size)
        return ICStatusOfAccess_of(ICStatus_NoInformation);
    const JSAtom uid = CacheableIdentifier_uid(identifier);
    const GetByStatus slow = ICStatusOfAccess_of(ICStatus_LikelyTakesSlowPath);
    if (JSAtom_isTaggedIndex(uid))
        return slow;
    GetByStatus result;
    if (!isDirect && attemptToFold(a, HeapCell_vm(set->list[0]), ctx, set, identifier, &result))
        return result;
    result = ICStatusOfAccess_of(ICStatus_Simple);
    for (uint32_t i = 0; i < set->size; ++i) {
        Structure *structure = set->list[i];
        if ((answersByItself(structure) && Structure_type(structure) != GlobalObjectType) || !Structure_propertyAccessesAreCacheable(structure))
            return slow;
        uint32_t attributes = 0;
        const ICVariant variant = { .structureSet = StructureSet_of(a, structure), .offset = Structure_getConcurrently(structure, uid, &attributes) };
        if (variant.offset == invalidOffset)
            return slow;
        if (attributes & Accessor)
            return ICStatusOfAccess_of(ICStatus_MakesCalls);
        if (attributes & (CustomAccessor | CustomValue) || !append(a, &result, &variant))
            return slow;
    }
    return result;
}
