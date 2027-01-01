/// The life of an inline cache: when a miss is worth a look, the list of cases, the way to the megamorphic one, and back to nothing. From the behaviour of bytecode/PropertyInlineCache.h, .cpp,
/// PropertyInlineCacheSummary.cpp and of tryFoldToMegamorphic and PolymorphicAccess::addCases in bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
#include "InlineCacheWanted.h"
#include <stdlib.h>
#include <string.h>

void AccessCaseList_init(AccessCaseList *l) { l->size = 0; l->capacity = 16; l->data = l->fixed; }
void AccessCaseList_destroy(AccessCaseList *l) { if (l->data != l->fixed) free(l->data); }
void AccessCaseList_append(AccessCaseList *l, AccessCase *c)
{
    if (l->size == l->capacity) {
        bool wasFixed = l->data == l->fixed;
        AccessCase **data = realloc(wasFixed ? NULL : l->data, (l->capacity *= 2) * sizeof *data);
        if (!data)
            abort();
        if (wasFixed)
            memcpy(data, l->fixed, sizeof l->fixed);
        l->data = data;
    }
    l->data[l->size++] = c;
}

bool PropertyInlineCache_hasConstantIdentifier(AccessType type)
{
    switch (type) {
    case AccessType_DeleteByIdStrict: case AccessType_DeleteByIdSloppy: case AccessType_InById: case AccessType_GetByIdDirect: case AccessType_GetById: case AccessType_GetPrivateNameById:
    case AccessType_GetByIdWithThis: case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy:
    case AccessType_DefinePrivateNameById: case AccessType_SetPrivateNameById:
        return true;
    case AccessType_DeleteByValStrict: case AccessType_DeleteByValSloppy: case AccessType_GetByVal: case AccessType_GetPrivateName: case AccessType_InstanceOf: case AccessType_InByVal:
    case AccessType_HasPrivateName: case AccessType_HasPrivateBrand: case AccessType_GetByValWithThis: case AccessType_PutByValStrict: case AccessType_PutByValSloppy:
    case AccessType_PutByValDirectStrict: case AccessType_PutByValDirectSloppy: case AccessType_DefinePrivateNameByVal: case AccessType_SetPrivateNameByVal: case AccessType_SetPrivateBrand:
    case AccessType_CheckPrivateBrand:
        return false;
    case numberOfAccessTypes:
        break;
    }
    abort();
}

static bool considerBufferingStructure(VM *vm, CodeBlock *code, Structure *structure, RepatchingPropertyInlineCache *cache, CacheableIdentifier identifier)
{
    if (!cache->bufferingCountdown)
        return true;
    cache->bufferingCountdown--;
    if (!structure)
        return true;
    StructureID id = StructureID_encode(structure);
    bool byStructureAlone = !CacheableIdentifier_isEmpty(cache->base.identifier), known = false;
    Lock_lock(&cache->bufferedStructuresLock);
    for (uint32_t i = 0; i < cache->bufferedStructureCount && !known; ++i)
        known = cache->bufferedStructures[i].structure == id && (byStructureAlone || CacheableIdentifier_equals(cache->bufferedStructures[i].identifier, identifier));
    if (!known) {
        void *grown = realloc(cache->bufferedStructures, (cache->bufferedStructureCount + 1) * sizeof *cache->bufferedStructures);
        if (!grown)
            abort();
        cache->bufferedStructures = grown;
        cache->bufferedStructures[cache->bufferedStructureCount].structure = id;
        cache->bufferedStructures[cache->bufferedStructureCount++].identifier = byStructureAlone ? (CacheableIdentifier){ 0 } : identifier;
    }
    Lock_unlock(&cache->bufferedStructuresLock);
    if (!known)
        Heap_writeBarrierOwner(vm, (const JSCell *)code);
    return !known;
}

static bool considerRepatchingCacheImpl(VM *vm, CodeBlock *code, Structure *structure, PropertyInlineCache *cache, CacheableIdentifier identifier)
{
    cache->everConsidered = true;
    if (cache->countdown) {
        cache->countdown--;
        return false;
    }
    RepatchingPropertyInlineCache *repatching = cache->isRepatching ? (RepatchingPropertyInlineCache *)cache : NULL;
    if (cache->repatchCount != UINT8_MAX)
        cache->repatchCount++;
    if (cache->repatchCount > Options.repatchCountForCoolDown) {
        cache->repatchCount = 0;
        uint32_t most = UINT8_MAX - 1, start = (uint8_t)Options.initialCoolDownCount;
        cache->countdown = start && (cache->numberOfCoolDowns >= 8 || start << cache->numberOfCoolDowns > most) ? most : start << cache->numberOfCoolDowns;
        if (cache->numberOfCoolDowns != UINT8_MAX)
            cache->numberOfCoolDowns++;
        if (repatching)
            repatching->bufferingCountdown = 0;
        return true;
    }
    return !repatching || considerBufferingStructure(vm, code, structure, repatching, identifier);
}

bool PropertyInlineCache_considerRepatchingCacheBy(VM *vm, CodeBlock *code, Structure *structure, PropertyInlineCache *cache, CacheableIdentifier identifier)
{
    if (!structure) {
        cache->sawNonCell = true;
        return false;
    }
    return considerRepatchingCacheImpl(vm, code, structure, cache, identifier);
}
bool PropertyInlineCache_considerRepatchingCacheGeneric(VM *vm, CodeBlock *code, Structure *structure, PropertyInlineCache *cache) { return PropertyInlineCache_considerRepatchingCacheBy(vm, code, structure, cache, (CacheableIdentifier){ 0 }); }
bool PropertyInlineCache_considerRepatchingCacheMegamorphic(VM *vm, PropertyInlineCache *cache) { return considerRepatchingCacheImpl(vm, NULL, NULL, cache, (CacheableIdentifier){ 0 }); }

void RepatchingPropertyInlineCache_clearBufferedStructures(RepatchingPropertyInlineCache *cache)
{
    Lock_lock(&cache->bufferedStructuresLock);
    cache->bufferedStructureCount = 0;
    Lock_unlock(&cache->bufferedStructuresLock);
}

static InlineCacheHandler *inlinedHandlerOf(const PropertyInlineCache *cache) { return cache->isRepatching ? NULL : ((const HandlerPropertyInlineCache *)cache)->inlinedHandler; }
static PolymorphicAccess *stubOf(const PropertyInlineCache *cache) { return cache->isRepatching ? ((const RepatchingPropertyInlineCache *)cache)->stub : NULL; }

void PropertyInlineCache_listedAccessCases(const PropertyInlineCache *cache, AccessCaseList *result)
{
    PolymorphicAccess *stub = stubOf(cache);
    if (stub) {
        for (uint32_t i = 0; i < stub->size; ++i)
            AccessCaseList_append(result, stub->list[i]);
        return;
    }
    InlineCacheHandler *inlined = inlinedHandlerOf(cache);
    if (inlined && inlined->accessCase)
        AccessCaseList_append(result, inlined->accessCase);
    for (InlineCacheHandler *h = cache->handler; h; h = h->next) {
        if (h->accessCase)
            AccessCaseList_append(result, h->accessCase);
    }
}

PropertyInlineCacheSummary PropertyInlineCache_summary(const PropertyInlineCache *cache)
{
    if (!cache)
        return PropertyInlineCacheSummary_NoInformation;
    AccessCaseList list;
    AccessCaseList_init(&list);
    PropertyInlineCache_listedAccessCases(cache, &list);
    bool makesCalls = false;
    for (uint32_t i = 0; i < list.size; ++i)
        makesCalls |= AccessCase_doesCalls(list.data[i]);
    bool megamorphic = list.size == 1 && AccessCase_isMegamorphic(list.data[0]) && list.data[0]->type != AccessCase_LoadMegamorphicGetter && list.data[0]->type != AccessCase_InstanceOfMegamorphic;
    AccessCaseList_destroy(&list);
    if (megamorphic)
        return PropertyInlineCacheSummary_Megamorphic;
    if (cache->tookSlowPath || cache->sawNonCell)
        return makesCalls ? PropertyInlineCacheSummary_TakesSlowPathAndMakesCalls : PropertyInlineCacheSummary_TakesSlowPath;
    if (!cache->everConsidered)
        return PropertyInlineCacheSummary_NoInformation;
    return makesCalls ? PropertyInlineCacheSummary_MakesCalls : PropertyInlineCacheSummary_Simple;
}

void HandlerPropertyInlineCache_setInlinedHandler(CodeBlock *code, HandlerPropertyInlineCache *cache, InlineCacheHandler *handler)
{
    if (cache->inlinedHandler)
        abort();
    cache->inlinedHandler = handler;
    InlineCacheHandler_addOwner(handler, code);
    switch ((CacheType)handler->cacheType) {
    case CacheType_GetByIdPrototype:
        cache->base.inlineHolder = handler->u.s1.holder;
        [[fallthrough]];
    case CacheType_GetByIdSelf: case CacheType_PutByIdReplace: case CacheType_InByIdSelf:
        cache->base.byIdSelfEncodedOffset = handler->encodedOffset;
        cache->base.inlineAccessBaseStructureID = handler->structureID;
        Heap_writeBarrierOwner(code->vm, (const JSCell *)code);
        return;
    case CacheType_ArrayLength: case CacheType_StringLength: case CacheType_Unset: case CacheType_Stub:
        break;
    }
    abort();
}

void HandlerPropertyInlineCache_clearInlinedHandler(CodeBlock *code, HandlerPropertyInlineCache *cache)
{
    InlineCacheHandler *handler = cache->inlinedHandler;
    InlineCacheHandler_removeOwner(handler, code);
    cache->inlinedHandler = NULL;
    cache->base.inlineAccessBaseStructureID = 0;
    InlineCacheHandler_deref(handler);
}

static void initializeWithUnitHandler(CodeBlock *code, PropertyInlineCache *cache, InlineCacheHandler *handler)
{
    if (inlinedHandlerOf(cache))
        HandlerPropertyInlineCache_clearInlinedHandler(code, (HandlerPropertyInlineCache *)cache);
    InlineCacheHandler *old = cache->handler;
    if (!cache->isRepatching) {
        if (old)
            InlineCacheHandler_removeOwner(old, code);
        InlineCacheHandler_addOwner(handler, code);
    }
    cache->handler = handler;
    if (old)
        InlineCacheHandler_deref(old);
}

void PropertyInlineCache_prependHandler(CodeBlock *code, PropertyInlineCache *cache, InlineCacheHandler *handler, bool isMegamorphic)
{
    if (isMegamorphic) {
        initializeWithUnitHandler(code, cache, handler);
        return;
    }
    if (!inlinedHandlerOf(cache) && cache->preconfiguredCacheType != CacheType_Unset && cache->preconfiguredCacheType == handler->cacheType) {
        HandlerPropertyInlineCache_setInlinedHandler(code, (HandlerPropertyInlineCache *)cache, handler);
        return;
    }
    handler->next = cache->handler;
    cache->handler = handler;
    InlineCacheHandler_addOwner(handler, code);
}

static void considerPolyProtoReset(const Structure *a, const Structure *b, AccessGenerationResult *result)
{
    if (!a || !b || !Structure_shouldConvertToPolyProto(a, b))
        return;
    InlineWatchpointSet *shared = Structure_sharedPolyProtoWatchpoint(a);
    if (InlineWatchpointSet_isStillValid(shared))
        *result = (AccessGenerationResult){ .kind = ResetStubAndFireWatchpoints, .watchpointToFire = shared };
}
static const Structure *structureForPolyProto(const AccessCase *c) { return c->structure; }

static AccessGenerationResult PolymorphicAccess_addCases(PolymorphicAccess *access, const PropertyInlineCache *cache, AccessCase *previous, AccessCase *added)
{
    AccessCase *cases[2];
    uint32_t count = 0;
    if (previous)
        cases[count++] = previous;
    if (!previous || !AccessCase_canReplace(previous, added))
        cases[count++] = added;
    else
        AccessCase_deref(added);
    AccessGenerationResult result = { .kind = Buffered };
    if (cache->accessType != AccessType_InstanceOf) {
        for (uint32_t i = 0; i < count; ++i) {
            for (uint32_t j = 0; j < access->size; ++j)
                considerPolyProtoReset(structureForPolyProto(cases[i]), structureForPolyProto(access->list[j]), &result);
        }
        if (count == 2)
            considerPolyProtoReset(structureForPolyProto(cases[0]), structureForPolyProto(cases[1]), &result);
    }
    if (result.kind != Buffered) {
        for (uint32_t i = 0; i < count; ++i)
            AccessCase_deref(cases[i]);
        return result;
    }
    if (access->size + count > access->capacity) {
        access->capacity = access->capacity ? access->capacity * 2 : 4;
        AccessCase **list = realloc(access->list, access->capacity * sizeof *list);
        if (!list)
            abort();
        access->list = list;
    }
    for (uint32_t i = 0; i < count; ++i)
        access->list[access->size++] = cases[i];
    return result;
}

static void PolymorphicAccess_destroy(PolymorphicAccess *access)
{
    for (uint32_t i = 0; i < access->size; ++i)
        AccessCase_deref(access->list[i]);
    free(access->list);
    free(access);
}

static AccessGenerationResult addToRepatching(JSGlobalObject *ctx, CodeBlock *code, RepatchingPropertyInlineCache *cache, CacheableIdentifier identifier, AccessCase *added, bool isStrict)
{
    PolymorphicAccess *access = cache->stub;
    AccessCase *previous = NULL;
    if (!access) {
        access = calloc(1, sizeof *access);
        if (!access)
            abort();
        previous = AccessCase_fromPropertyInlineCache(identifier, &cache->base);
    }
    AccessGenerationResult result = PolymorphicAccess_addCases(access, &cache->base, previous, added);
    if (result.kind != Buffered) {
        if (!cache->stub)
            PolymorphicAccess_destroy(access);
        return result;
    }
    cache->base.cacheType = CacheType_Stub;
    cache->stub = access;
    if (cache->bufferingCountdown)
        return result;
    RepatchingPropertyInlineCache_clearBufferedStructures(cache);
    result = InlineCacheCompiler_compileStub(ctx, code, cache, isStrict);
    if (AccessGenerationResult_generatedSomeCode(result)) {
        cache->base.inlineAccessBaseStructureID = 0;
        cache->bufferingCountdown = Options.repatchBufferingCountdown;
    }
    return result;
}

AccessGenerationResult PropertyInlineCache_addAccessCase(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, CacheableIdentifier identifier, AccessCase *accessCase, bool isStrict)
{
    if (!accessCase)
        return (AccessGenerationResult){ .kind = GaveUp };
    AccessGenerationResult result = { .kind = Buffered };
    if (cache->isRepatching) {
        result = addToRepatching(ctx, code, (RepatchingPropertyInlineCache *)cache, identifier, accessCase, isStrict);
        if (AccessGenerationResult_generatedSomeCode(result))
            RepatchingPropertyInlineCache_rewireStubAsCallInAccess(code, (RepatchingPropertyInlineCache *)cache, result.handler);
    } else {
        AccessCaseList list;
        AccessCaseList_init(&list);
        PropertyInlineCache_listedAccessCases(cache, &list);
        for (uint32_t i = 0; i < list.size && cache->accessType != AccessType_InstanceOf; ++i)
            considerPolyProtoReset(structureForPolyProto(accessCase), structureForPolyProto(list.data[i]), &result);
        if (result.kind == Buffered) {
            cache->cacheType = CacheType_Stub;
            result = InlineCacheCompiler_compileHandlerFor(ctx, code, cache, &list, accessCase, isStrict);
        }
        AccessCaseList_destroy(&list);
        AccessCase_deref(accessCase);
        if (AccessGenerationResult_generatedSomeCode(result))
            PropertyInlineCache_prependHandler(code, cache, result.handler, result.kind == GeneratedMegamorphicCode);
    }
    Heap_writeBarrierOwner(code->vm, (const JSCell *)code);
    return result;
}

void PropertyInlineCache_resetStubAsJumpInAccess(CodeBlock *code, PropertyInlineCache *cache)
{
    if (cache->isRepatching) {
        RepatchingPropertyInlineCache_rewireStubAsJumpInAccess(code, (RepatchingPropertyInlineCache *)cache);
        return;
    }
    for (InlineCacheHandler *h = cache->handler ? cache->handler->next : NULL; h; h = h->next)
        InlineCacheHandler_removeOwner(h, code);
    initializeWithUnitHandler(code, cache, InlineCacheCompiler_generateSlowPathHandler(code->vm, cache->accessType));
}

void PropertyInlineCache_reset(CodeBlock *code, PropertyInlineCache *cache)
{
    cache->inlineAccessBaseStructureID = 0;
    if (inlinedHandlerOf(cache))
        HandlerPropertyInlineCache_clearInlinedHandler(code, (HandlerPropertyInlineCache *)cache);
    if (cache->isRepatching)
        RepatchingPropertyInlineCache_clearBufferedStructures((RepatchingPropertyInlineCache *)cache);
    if (cache->cacheType == CacheType_Unset)
        return;
    repatchSlowPathCallToOptimize(code, cache);
    PropertyInlineCache_resetStubAsJumpInAccess(code, cache);
    if (stubOf(cache)) {
        PolymorphicAccess_destroy(stubOf(cache));
        ((RepatchingPropertyInlineCache *)cache)->stub = NULL;
    }
    cache->cacheType = CacheType_Unset;
}

void PropertyInlineCache_deref(PropertyInlineCache *cache)
{
    if (!cache->isRepatching)
        return;
    RepatchingPropertyInlineCache *repatching = (RepatchingPropertyInlineCache *)cache;
    if (!repatching->stub)
        return;
    PolymorphicAccess_destroy(repatching->stub);
    repatching->stub = NULL;
}
void PropertyInlineCache_aboutToDie(PropertyInlineCache *cache)
{
    if (inlinedHandlerOf(cache))
        InlineCacheHandler_aboutToDie(inlinedHandlerOf(cache));
    for (InlineCacheHandler *h = cache->handler; h; h = h->next)
        InlineCacheHandler_aboutToDie(h);
}

void PropertyInlineCache_visitAggregate(PropertyInlineCache *cache, SlotVisitor *v)
{
    if (CacheableIdentifier_cell(cache->identifier))
        SlotVisitor_appendCell(v, CacheableIdentifier_cell(cache->identifier));
    if (inlinedHandlerOf(cache))
        InlineCacheHandler_visitAggregate(inlinedHandlerOf(cache), v);
    for (InlineCacheHandler *h = cache->handler; h; h = h->next)
        InlineCacheHandler_visitAggregate(h, v);
    if (!cache->isRepatching)
        return;
    RepatchingPropertyInlineCache *repatching = (RepatchingPropertyInlineCache *)cache;
    Lock_lock(&repatching->bufferedStructuresLock);
    for (uint32_t i = 0; i < repatching->bufferedStructureCount; ++i) {
        if (CacheableIdentifier_cell(repatching->bufferedStructures[i].identifier))
            SlotVisitor_appendCell(v, CacheableIdentifier_cell(repatching->bufferedStructures[i].identifier));
    }
    Lock_unlock(&repatching->bufferedStructuresLock);
    for (uint32_t i = 0; repatching->stub && i < repatching->stub->size; ++i)
        AccessCase_visitAggregate(repatching->stub->list[i], v);
}

void PropertyInlineCache_propagateTransitions(PropertyInlineCache *cache, SlotVisitor *v)
{
    if (cache->inlineAccessBaseStructureID)
        Structure_markIfCheap(StructureID_decode(cache->inlineAccessBaseStructureID), v);
    AccessCaseList list;
    AccessCaseList_init(&list);
    if (!cache->isRepatching || stubOf(cache))
        PropertyInlineCache_listedAccessCases(cache, &list);
    for (uint32_t i = 0; i < list.size; ++i)
        AccessCase_propagateTransitions(list.data[i], v);
    AccessCaseList_destroy(&list);
}

void PropertyInlineCache_reconcileWeakReferencesAtGCEnd(CodeBlock *code, PropertyInlineCache *cache)
{
    VM *vm = code->vm;
    bool valid = !cache->inlineAccessBaseStructureID || Heap_isMarked(StructureID_decode(cache->inlineAccessBaseStructureID));
    if (inlinedHandlerOf(cache))
        valid &= InlineCacheHandler_reconcileWeakReferencesAtGCEnd(vm, inlinedHandlerOf(cache));
    for (InlineCacheHandler *h = cache->handler; h; h = h->next)
        valid &= InlineCacheHandler_reconcileWeakReferencesAtGCEnd(vm, h);
    if (cache->isRepatching) {
        RepatchingPropertyInlineCache *repatching = (RepatchingPropertyInlineCache *)cache;
        Lock_lock(&repatching->bufferedStructuresLock);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < repatching->bufferedStructureCount; ++i) {
            if (Heap_isMarked(StructureID_decode(repatching->bufferedStructures[i].structure)))
                repatching->bufferedStructures[kept++] = repatching->bufferedStructures[i];
        }
        repatching->bufferedStructureCount = kept;
        Lock_unlock(&repatching->bufferedStructuresLock);
        for (uint32_t i = 0; repatching->stub && i < repatching->stub->size; ++i)
            valid &= AccessCase_isStillLive(repatching->stub->list[i]);
    }
    if (valid)
        return;
    PropertyInlineCache_reset(code, cache);
    cache->resetByGC = true;
}

bool canUseMegamorphicPutFastPath(const Structure *s)
{
    for (;;) {
        if (Structure_typeInfo(s).flags & (OverridesGetPrototype | OverridesPut) || Structure_hasPolyProto(s))
            return false;
        if (s->prototype == ValueNull)
            return true;
        s = JSCell_structure((const JSCell *)JSValue_asCell(s->prototype));
    }
}

static bool tooManyPolyProto(uint32_t count, uint32_t size) { return count && (double)count / size >= Options.thresholdForUndesiredMegamorphicAccessVariantListSize; }

/// Every case has one of the two types and does not go through a global proxy; `polyProto` counts those with a chain.
static bool allAre(const AccessCaseList *cases, AccessCaseType one, AccessCaseType other, uint32_t *polyProto)
{
    for (uint32_t i = 0; i < cases->size; ++i) {
        const AccessCase *c = cases->data[i];
        if ((c->type != one && c->type != other) || c->viaGlobalProxy)
            return false;
        *polyProto += !!c->polyProtoAccessChain;
    }
    return true;
}
static bool allAreSimpleReplaceOrTransition(const AccessCaseList *cases)
{
    uint32_t polyProto = 0;
    if (!allAre(cases, AccessCase_Replace, AccessCase_Transition, &polyProto) || polyProto)
        return false;
    for (uint32_t i = 0; i < cases->size; ++i) {
        if (!canUseMegamorphicPutFastPath(cases->data[i]->structure))
            return false;
    }
    return true;
}

AccessCase *InlineCacheCompiler_tryFoldToMegamorphic(VM *vm, const PropertyInlineCache *cache, const AccessCaseList *cases)
{
    (void)vm;
    for (uint32_t i = 0; i < cases->size; ++i) {
        if (AccessCase_isMegamorphic(cases->data[i])) {
            AccessCase_ref(cases->data[i]);
            return cases->data[i];
        }
    }
    if (cases->size < Options.maxAccessVariantListSize && !cache->canBeMegamorphic)
        return NULL;
    JSAtom uid = CacheableIdentifier_uid(cache->identifier);
    CacheableIdentifier none = { 0 }, name = cache->isRepatching ? cache->identifier : none;
    uint32_t polyProto = 0;
    switch ((AccessType)cache->accessType) {
    case AccessType_InstanceOf:
        return AccessCase_create(AccessCase_InstanceOfMegamorphic, none, invalidOffset, NULL, NULL, NULL);
    case AccessType_GetById: case AccessType_GetByIdWithThis: case AccessType_GetPrivateNameById:
        if (!canUseMegamorphicGetById(uid) || cache->throwsIfAbsent)
            return NULL;
        if (cache->accessType == AccessType_GetById && cases->size && allAre(cases, AccessCase_Getter, AccessCase_Getter, &polyProto) && !polyProto)
            return AccessCase_create(AccessCase_LoadMegamorphicGetter, cache->identifier, invalidOffset, NULL, NULL, NULL);
        polyProto = 0;
        if (!allAre(cases, AccessCase_Load, AccessCase_Miss, &polyProto) || tooManyPolyProto(polyProto, cases->size))
            return NULL;
        return AccessCase_create(AccessCase_LoadMegamorphic, name, invalidOffset, NULL, NULL, NULL);
    case AccessType_GetByVal: case AccessType_GetByValWithThis: case AccessType_GetPrivateName:
        if (!allAre(cases, AccessCase_Load, AccessCase_Miss, &polyProto) || tooManyPolyProto(polyProto, cases->size))
            return NULL;
        return AccessCase_create(AccessCase_IndexedMegamorphicLoad, none, invalidOffset, NULL, NULL, NULL);
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy:
        if (!allAreSimpleReplaceOrTransition(cases) || !canUseMegamorphicPutById(uid))
            return NULL;
        return AccessCase_create(AccessCase_StoreMegamorphic, name, invalidOffset, NULL, NULL, NULL);
    case AccessType_PutByValStrict: case AccessType_PutByValSloppy:
        return allAreSimpleReplaceOrTransition(cases) ? AccessCase_create(AccessCase_IndexedMegamorphicStore, none, invalidOffset, NULL, NULL, NULL) : NULL;
    case AccessType_InById:
        if (!allAre(cases, AccessCase_InHit, AccessCase_InMiss, &polyProto) || !canUseMegamorphicInById(uid) || tooManyPolyProto(polyProto, cases->size))
            return NULL;
        return AccessCase_create(AccessCase_InMegamorphic, name, invalidOffset, NULL, NULL, NULL);
    case AccessType_InByVal: case AccessType_HasPrivateName:
        if (!allAre(cases, AccessCase_InHit, AccessCase_InMiss, &polyProto) || (cache->accessType == AccessType_InByVal && tooManyPolyProto(polyProto, cases->size)))
            return NULL;
        return AccessCase_create(AccessCase_IndexedMegamorphicIn, none, invalidOffset, NULL, NULL, NULL);
    case AccessType_GetByIdDirect: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy: case AccessType_PutByValDirectStrict: case AccessType_PutByValDirectSloppy:
    case AccessType_DefinePrivateNameByVal: case AccessType_DefinePrivateNameById: case AccessType_SetPrivateNameByVal: case AccessType_SetPrivateNameById: case AccessType_HasPrivateBrand:
    case AccessType_DeleteByIdStrict: case AccessType_DeleteByIdSloppy: case AccessType_DeleteByValStrict: case AccessType_DeleteByValSloppy: case AccessType_CheckPrivateBrand:
    case AccessType_SetPrivateBrand:
        return NULL;
    case numberOfAccessTypes:
        break;
    }
    abort();
}
