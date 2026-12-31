/// The common base of the statuses and their variants: sets of structures, merging, filtering, the way from optimized code to Baseline. After bytecode/GetByVariant.cpp, PutByVariant.cpp, InByVariant.cpp,
/// DeleteByVariant.cpp, InstanceOfVariant.cpp, CheckPrivateBrandVariant.cpp, SetPrivateBrandVariant.cpp, ICStatusUtils.*, ComplexGetStatus.* and StructureSet.* (two-clause BSD).
#include "ICStatuses.h"
#include "StructureInternals.h"
#include "executable.h"
#include "thunks.h"

bool StructureSet_has(const StructureSet *s, const Structure *structure)
{
    for (uint32_t i = 0; i < s->size; ++i) {
        if (s->list[i] == structure)
            return true;
    }
    return false;
}
bool StructureSet_equals(const StructureSet *a, const StructureSet *b)
{
    bool result = a->size == b->size;
    for (uint32_t i = 0; result && i < a->size; ++i)
        result = StructureSet_has(b, a->list[i]);
    return result;
}
static StructureSet makeSet(Arena *a, uint32_t capacity) { return (StructureSet){ .capacity = capacity, .list = capacity ? Arena_allocate(a, capacity * sizeof(Structure *)) : NULL }; }
StructureSet StructureSet_of(Arena *a, Structure *structure)
{
    StructureSet result = makeSet(a, 1);
    result.list[result.size++] = structure;
    return result;
}
StructureSet StructureSet_mergedWith(Arena *a, const StructureSet *s, const StructureSet *other)
{
    StructureSet result = makeSet(a, s->size + other->size);
    for (uint32_t i = 0; i < s->size; ++i)
        result.list[result.size++] = s->list[i];
    for (uint32_t i = 0; i < other->size; ++i) {
        if (!StructureSet_has(&result, other->list[i]))
            result.list[result.size++] = other->list[i];
    }
    return result;
}
StructureSet StructureSet_filteredBy(Arena *a, const StructureSet *s, const StructureSet *by)
{
    StructureSet result = makeSet(a, s->size);
    for (uint32_t i = 0; i < s->size; ++i) {
        if (StructureSet_has(by, s->list[i]))
            result.list[result.size++] = s->list[i];
    }
    return result;
}
static bool overlap(const StructureSet *a, const StructureSet *b)
{
    for (uint32_t i = 0; i < a->size; ++i) {
        if (StructureSet_has(b, a->list[i]))
            return true;
    }
    return false;
}

ObjectPropertyConditionSet *ICStatus_keepConditions(Arena *a, const ObjectPropertyConditionSet *s)
{
    if (!ObjectPropertyConditionSet_size(s))
        return (ObjectPropertyConditionSet *)(uintptr_t)s;
    ObjectPropertyConditionSet *result = Arena_allocate(a, sizeof *s + s->size * sizeof *s->conditions);
    atomic_init(&result->refCount, 1);
    result->size = s->size;
    memcpy(result->conditions, s->conditions, s->size * sizeof *s->conditions);
    return result;
}
ObjectPropertyConditionSet *ICStatus_takeConditions(Arena *a, ObjectPropertyConditionSet *s)
{
    ObjectPropertyConditionSet *result = ICStatus_keepConditions(a, s);
    ObjectPropertyConditionSet_deref(s);
    return result;
}

ComplexGetStatus ComplexGetStatus_computeFor(Arena *a, VM *vm, Structure *headStructure, const ObjectPropertyConditionSet *conditionSet, JSAtom uid, bool isPrivate)
{
    ASSERT(ObjectPropertyConditionSet_isValid(conditionSet) && (!isPrivate || ObjectPropertyConditionSet_isEmpty(conditionSet)));
    const ComplexGetStatus takesSlowPath = { .kind = ComplexGetStatus_TakesSlowPath, .offset = invalidOffset };
    if (!isPrivate && Structure_takesSlowPathInDFGForImpureProperty(headStructure))
        return takesSlowPath;
    ComplexGetStatus result = { .kind = ComplexGetStatus_Inlineable, .offset = invalidOffset };
    if (!ObjectPropertyConditionSet_isEmpty(conditionSet)) {
        if (!ObjectPropertyConditionSet_structuresEnsureValidity(vm, conditionSet))
            return (ComplexGetStatus){ .kind = ComplexGetStatus_ShouldSkip, .offset = invalidOffset };
        result.conditionSet = ICStatus_keepConditions(a, conditionSet);
        uint32_t numberOfSlotBases = ObjectPropertyConditionSet_numberOfConditionsWithKind(conditionSet, PropertyCondition_Presence);
        RELEASE_ASSERT(numberOfSlotBases <= 1);
        if (!numberOfSlotBases)
            return result;
        const ObjectPropertyCondition *base = ObjectPropertyConditionSet_slotBaseCondition(conditionSet);
        result.offset = base->offset, result.attributes = base->attributes;
    } else
        result.offset = Structure_getConcurrently(headStructure, uid, &result.attributes);
    return isPrivate || result.offset != invalidOffset ? result : takesSlowPath;
}

/// Two that both have a name have to have the same one; one with and one without never go together.
static bool sameIdentifier(const ICVariant *a, const ICVariant *b)
{
    if (CacheableIdentifier_isEmpty(a->identifier) != CacheableIdentifier_isEmpty(b->identifier))
        return false;
    return CacheableIdentifier_isEmpty(a->identifier) || CacheableIdentifier_equals(a->identifier, b->identifier);
}
static bool overlaps(const ICVariant *a, const ICVariant *b)
{
    if (a->viaGlobalProxy != b->viaGlobalProxy || CacheableIdentifier_isEmpty(a->identifier) != CacheableIdentifier_isEmpty(b->identifier))
        return true;
    return sameIdentifier(a, b) && overlap(&a->structureSet, &b->structureSet);
}
static bool isEmpty(const ICVariant *v) { return ObjectPropertyConditionSet_isEmpty(v->conditionSet); }
/// `needsSlotBase`: exactly one condition has to say where the property lies.
static bool mergeConditions(Arena *a, ICVariant *into, const ICVariant *other, bool needsSlotBase)
{
    if (isEmpty(into) != isEmpty(other))
        return false;
    if (isEmpty(into))
        return true;
    ObjectPropertyConditionSet *merged = ICStatus_takeConditions(a, ObjectPropertyConditionSet_mergedWith(into->conditionSet, other->conditionSet));
    if (!ObjectPropertyConditionSet_isValid(merged) || (needsSlotBase && !ObjectPropertyConditionSet_hasOneSlotBaseCondition(merged)))
        return false;
    into->conditionSet = merged;
    return true;
}
static void mergeCalls(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (!into->callLinkStatus)
        return;
    CallLinkStatus *merged = Arena_allocate(a, sizeof *merged);
    *merged = *into->callLinkStatus;
    CallLinkStatus_merge(merged, other->callLinkStatus);
    into->callLinkStatus = merged;
}
static void mergeStructures(Arena *a, ICVariant *into, const ICVariant *other) { into->structureSet = StructureSet_mergedWith(a, &into->structureSet, &other->structureSet); }

static Intrinsic intrinsicOf(const JSFunction *f)
{
    const JSCell *executable = JSFunction_executable(f);
    return executable->type == NativeExecutableType ? NativeExecutable_intrinsic((const NativeExecutable *)(const void *)executable) : NoIntrinsic;
}
static uint32_t logElementSize(uint8_t type)
{
    switch (type) {
    case Int8ArrayType: case Uint8ArrayType: case Uint8ClampedArrayType: return 0;
    case Int16ArrayType: case Uint16ArrayType: case Float16ArrayType: return 1;
    case Int32ArrayType: case Uint32ArrayType: case Float32ArrayType: return 2;
    case Float64ArrayType: case BigInt64ArrayType: case BigUint64ArrayType: return 3;
    }
    RELEASE_ASSERT(!"a view with elements");
    return 0;
}
static bool canMergeIntrinsicStructures(const ICVariant *a, const ICVariant *b)
{
    if (a->intrinsicFunction != b->intrinsicFunction)
        return false;
    if (!a->intrinsicFunction || intrinsicOf(a->intrinsicFunction) != TypedArrayByteLengthIntrinsic)
        return true;
    return logElementSize(Structure_type(a->structureSet.list[0])) == logElementSize(Structure_type(b->structureSet.list[0]));
}
bool GetByVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (!sameIdentifier(into, other) || into->viaGlobalProxy != other->viaGlobalProxy || into->offset != other->offset || !into->callLinkStatus != !other->callLinkStatus)
        return false;
    if (!canMergeIntrinsicStructures(into, other) || into->customAccessor != other->customAccessor || !mergeConditions(a, into, other, into->offset != invalidOffset))
        return false;
    mergeStructures(a, into, other);
    mergeCalls(a, into, other);
    return true;
}
bool InByVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (!sameIdentifier(into, other) || into->offset != other->offset || !into->callLinkStatus != !other->callLinkStatus || !mergeConditions(a, into, other, into->offset != invalidOffset))
        return false;
    mergeStructures(a, into, other);
    mergeCalls(a, into, other);
    return true;
}

Structure *PutByVariant_oldStructureForTransition(const ICVariant *v)
{
    RELEASE_ASSERT(v->kind == PutByVariant_Transition && v->structureSet.size <= 2);
    for (uint32_t i = v->structureSet.size; i--;) {
        if (v->structureSet.list[i] != v->newStructure)
            return v->structureSet.list[i];
    }
    RELEASE_ASSERT(!"an old structure");
    return NULL;
}
bool PutByVariant_makesCalls(const ICVariant *v) { return v->kind == PutByVariant_Setter || v->kind == PutByVariant_CustomAccessorSetter || v->kind == PutByVariant_Proxy; }
bool PutByVariant_writesStructures(const ICVariant *v) { return v->kind == PutByVariant_Transition || PutByVariant_makesCalls(v); }
bool PutByVariant_reallocatesStorage(const ICVariant *v)
{
    if (v->kind != PutByVariant_Transition)
        return PutByVariant_makesCalls(v);
    return Structure_outOfLineCapacity(Structure_maxOffset(PutByVariant_oldStructureForTransition(v))) != Structure_outOfLineCapacity(Structure_maxOffset(v->newStructure));
}
/// One way adds the field and comes to structure S, the other was at S already: one store for both. Not if the storage has to grow, nor for more than one structure of the replacement.
static bool attemptToMergeTransitionWithReplace(Arena *a, ICVariant *transition, const ICVariant *replace)
{
    ASSERT(transition->offset == replace->offset && !replace->viaGlobalProxy && isEmpty(replace));
    if (PutByVariant_reallocatesStorage(transition) || StructureSet_onlyStructure(&replace->structureSet) != transition->newStructure)
        return false;
    mergeStructures(a, transition, replace);
    return true;
}
bool PutByVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (!sameIdentifier(into, other) || into->offset != other->offset || into->viaGlobalProxy != other->viaGlobalProxy)
        return false;
    switch ((PutByVariantKind)into->kind) {
    case PutByVariant_NotSet:
        break;
    case PutByVariant_Replace:
        if (other->kind == PutByVariant_Replace) {
            mergeStructures(a, into, other);
            return true;
        }
        if (other->kind == PutByVariant_Transition) {
            ICVariant transition = *other;
            if (!attemptToMergeTransitionWithReplace(a, &transition, into))
                return false;
            *into = transition;
            return true;
        }
        return false;
    case PutByVariant_Transition:
        if (other->kind == PutByVariant_Replace)
            return attemptToMergeTransitionWithReplace(a, into, other);
        return other->kind == PutByVariant_Transition && StructureSet_equals(&into->structureSet, &other->structureSet) && into->newStructure == other->newStructure && mergeConditions(a, into, other, false);
    case PutByVariant_Setter:
    case PutByVariant_CustomAccessorSetter:
    case PutByVariant_Proxy:
        if (other->kind != into->kind || into->customAccessor != other->customAccessor || !into->callLinkStatus != !other->callLinkStatus || !mergeConditions(a, into, other, true))
            return false;
        mergeCalls(a, into, other);
        mergeStructures(a, into, other);
        return true;
    }
    RELEASE_ASSERT(!"a kind of put");
    return false;
}
bool DeleteByVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    (void)a;
    if (!sameIdentifier(into, other) || into->isHit != other->isHit || into->offset != other->offset || into->structureSet.list[0] != other->structureSet.list[0])
        return false;
    ASSERT(into->newStructure == other->newStructure);
    return true;
}
bool InstanceOfVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (into->prototype != other->prototype || into->isHit != other->isHit)
        return false;
    ObjectPropertyConditionSet *merged = ICStatus_takeConditions(a, ObjectPropertyConditionSet_mergedWith(into->conditionSet, other->conditionSet));
    if (!ObjectPropertyConditionSet_isValid(merged))
        return false;
    into->conditionSet = merged;
    mergeStructures(a, into, other);
    return true;
}
bool CheckPrivateBrandVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    if (!sameIdentifier(into, other))
        return false;
    mergeStructures(a, into, other);
    return true;
}
bool SetPrivateBrandVariant_attemptToMerge(Arena *a, ICVariant *into, const ICVariant *other)
{
    (void)a;
    if (!sameIdentifier(into, other) || into->structureSet.list[0] != other->structureSet.list[0])
        return false;
    ASSERT(into->newStructure == other->newStructure);
    return true;
}

bool appendICStatusVariant(Arena *a, ICStatusOfAccess *s, const ICVariant *variant, AttemptToMerge *attemptToMerge)
{
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        if (!attemptToMerge(a, &s->variants[i], variant))
            continue;
        for (uint32_t j = 0; j < s->variantCount; ++j) {
            if (i != j && overlaps(&s->variants[j], &s->variants[i]))
                return false;
        }
        return true;
    }
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        if (overlaps(&s->variants[i], variant))
            return false;
    }
    if (s->variantCount == maxAccessVariantListSize)
        return false;
    s->variants[s->variantCount++] = *variant;
    return true;
}
void ICStatusOfAccess_filter(Arena *a, ICStatusOfAccess *s, const StructureSet *set)
{
    if (s->state != ICStatus_Simple)
        return;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        ICVariant v = s->variants[i];
        v.structureSet = StructureSet_filteredBy(a, &v.structureSet, set);
        if (v.structureSet.size)
            s->variants[kept++] = v;
    }
    s->variantCount = (uint8_t)kept;
    if (!kept)
        s->state = ICStatus_NoInformation;
}
CacheableIdentifier ICStatusOfAccess_singleIdentifier(const ICStatusOfAccess *s)
{
    if (s->state == ICStatus_ModuleNamespace)
        return s->moduleNamespaceData.identifier;
    const CacheableIdentifier none = { 0 };
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        if (CacheableIdentifier_isEmpty(s->variants[i].identifier) || !sameIdentifier(&s->variants[0], &s->variants[i]))
            return none;
    }
    return s->variantCount ? s->variants[0].identifier : none;
}

ExitFlag hasBadCacheExitSite(CodeBlock *profiledBlock, BytecodeIndex index)
{
    static const uint8_t exitKinds[] = { ExitKind_BadCache, ExitKind_BadConstantCache, ExitKind_BadType };
    ExitFlag result = 0;
    for (int i = 0; i < 3; ++i) {
        FrequentExitSite site = { .bytecodeIndex = index, .kind = exitKinds[i], .jitType = ExitFromAnything, .inlineKind = ExitFromNotInlined };
        if (UnlinkedCodeBlock_hasExitSite(profiledBlock->unlinkedCode, site))
            result |= ExitFlag_trueNotInlined;
        site.inlineKind = ExitFromInlined;
        if (UnlinkedCodeBlock_hasExitSite(profiledBlock->unlinkedCode, site))
            result |= ExitFlag_trueInlined;
    }
    return result;
}
ICStatusState ICStatusState_slowVersion(PropertyInlineCacheSummary summary, const PropertyInlineCache *cache)
{
    switch (summary) {
    case PropertyInlineCacheSummary_NoInformation:
        return ICStatus_NoInformation;
    case PropertyInlineCacheSummary_Simple: case PropertyInlineCacheSummary_Megamorphic: case PropertyInlineCacheSummary_TakesSlowPath:
        return cache->tookSlowPath ? ICStatus_ObservedTakesSlowPath : ICStatus_LikelyTakesSlowPath;
    case PropertyInlineCacheSummary_MakesCalls: case PropertyInlineCacheSummary_TakesSlowPathAndMakesCalls:
        return cache->tookSlowPath ? ICStatus_ObservedSlowPathAndMakesCalls : ICStatus_MakesCalls;
    }
    RELEASE_ASSERT(!"a summary");
    return ICStatus_NoInformation;
}

static CallLinkInfo *callLinkInfoAt(const PropertyInlineCache *cache, uint32_t index, const AccessCase *access)
{
    if (cache->isRepatching) {
        const PolymorphicAccess *stub = ((const RepatchingPropertyInlineCache *)cache)->stub;
        return stub && stub->stubRoutine ? JITStubRoutine_callLinkInfoAt((const GCAwareJITStubRoutine *)stub->stubRoutine, index) : NULL;
    }
    InlineCacheHandler *inlined = ((const HandlerPropertyInlineCache *)cache)->inlinedHandler;
    if (!inlined || inlined->accessCase != access) {
        for (inlined = cache->handler; inlined && inlined->accessCase != access;)
            inlined = inlined->next;
    }
    return inlined && inlined->makesJSCalls ? &((InlineCacheHandlerWithJSCall *)inlined)->callLinkInfo : NULL;
}
CallLinkStatus *ICStatus_callLinkStatusAt(Arena *a, CodeBlock *profiledBlock, const PropertyInlineCache *cache, uint32_t index, const AccessCase *access, ExitSiteData exits)
{
    CallLinkStatus *result = Arena_allocate(a, sizeof *result);
    CallLinkInfo *info = callLinkInfoAt(cache, index, access);
    if (info)
        *result = CallLinkStatus_computeForCallLinkInfo(profiledBlock, info, exits, ExitFromAnyInlineKind);
    return result;
}

void ICStatusOfAccess_merge(const ICStatusKind *kind, Arena *a, ICStatusOfAccess *into, const ICStatusOfAccess *other)
{
    if (other->state == ICStatus_NoInformation)
        return;
    const bool observed = !kind->hasOneSlowState && (ICStatusOfAccess_observedSlowPath(into) || ICStatusOfAccess_observedSlowPath(other));
    const bool calls = kind->makesCalls && !kind->hasOneSlowState && (kind->makesCalls(into) || kind->makesCalls(other));
    const ICStatusOfAccess slow = ICStatusOfAccess_of(observed ? calls ? ICStatus_ObservedSlowPathAndMakesCalls : ICStatus_ObservedTakesSlowPath : calls ? ICStatus_MakesCalls : ICStatus_LikelyTakesSlowPath);
    switch ((ICStatusState)into->state) {
    case ICStatus_NoInformation:
        *into = *other;
        return;
    case ICStatus_Megamorphic:
        if (other->state == ICStatus_Megamorphic)
            return;
        *into = other->state == ICStatus_Simple || (kind->megamorphicYieldsToCustomAccessor && other->state == ICStatus_CustomAccessor) ? *other : slow;
        return;
    case ICStatus_Simple: case ICStatus_CustomAccessor: case ICStatus_ProxyObject:
        if (into->state != other->state) {
            *into = slow;
            return;
        }
        for (uint32_t i = 0; i < other->variantCount; ++i) {
            if (!appendICStatusVariant(a, into, &other->variants[i], kind->attemptToMerge)) {
                *into = slow;
                return;
            }
        }
        return;
    case ICStatus_ModuleNamespace:
        if (other->state != ICStatus_ModuleNamespace || into->moduleNamespaceData.moduleNamespaceObject != other->moduleNamespaceData.moduleNamespaceObject
            || into->moduleNamespaceData.moduleEnvironment != other->moduleNamespaceData.moduleEnvironment || into->moduleNamespaceData.scopeOffset != other->moduleNamespaceData.scopeOffset)
            *into = slow;
        return;
    case ICStatus_LikelyTakesSlowPath: case ICStatus_ObservedTakesSlowPath: case ICStatus_MakesCalls: case ICStatus_ObservedSlowPathAndMakesCalls:
        *into = slow;
        return;
    }
    RELEASE_ASSERT(!"a state");
}

ICStatusOfAccess ICStatusOfAccess_computeFor(const ICStatusKind *kind, Arena *a, CodeBlock *baselineBlock, const ICStatusMap *baselineMap, const ICStatusContextStack *contextStack, CodeOrigin origin)
{
    const BytecodeIndex index = origin.bytecodeIndex;
    const ExitSiteData exits = CallLinkStatus_computeExitSiteData(baselineBlock, index);
    const ExitFlag didExit = hasBadCacheExitSite(baselineBlock, index);
    const ICStatus *inBaseline = ICStatusMap_get(baselineMap, (CodeOrigin){ NULL, index });
    PropertyInlineCache *baselineCache = inBaseline ? inBaseline->propertyCache : NULL;
    for (uint32_t i = 0; contextStack && i < contextStack->size; ++i) {
        const ICStatusContext *context = contextStack->contexts[i];
        const ICStatus *status = ICStatusContext_get(context, origin);
        if (!status)
            continue;
        ICStatusOfAccess result = { 0 };
        bool isKnown = false;
        if (status->propertyCache) {
            Lock_lock(&context->optimizedCodeBlock->lock);
            result = kind->computeForPropertyInlineCache(a, context->optimizedCodeBlock, status->propertyCache, exits);
            Lock_unlock(&context->optimizedCodeBlock->lock);
            isKnown = ICStatusOfAccess_isSet(&result);
        }
        const ICStatusOfAccess *recorded = !isKnown && kind->recorded ? kind->recorded(status) : NULL;
        if (recorded)
            result = ICStatusOfAccess_copyIntoArena(a, recorded), isKnown = true;
        if (!isKnown)
            continue;
        if (!ICStatusContext_isInlined(context, origin)) {
            ICStatusOfAccess ofBaseline = kind->computeForBaseline(a, baselineBlock, baselineCache, didExit, exits, index);
            ICStatusOfAccess_merge(kind, a, &ofBaseline, &result);
            return ofBaseline;
        }
        return ExitFlag_isSet(didExit, ExitFromInlined) ? kind->slowVersion(&result) : result;
    }
    return kind->computeForBaseline(a, baselineBlock, baselineCache, didExit, exits, index);
}
