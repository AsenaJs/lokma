/// From a case to its handler: which shared code it takes, its data, its watchpoints. After compileHandler and compileOneAccessCaseHandler of bytecode/InlineCacheCompiler.cpp and after
/// bytecode/InlineCacheHandler.cpp (two-clause BSD).
///
/// Conditions are parted by collectConditions. Those that can be watched get a watchpoint each, which fires the set of the stub routine, and that resets the place. The others are asked by the code: then
/// it is made for this case, with the structures it relies on in `weakStructures`.
#include "InlineCacheHandlers.h"
#include "SharedJITStubSet.h"
#include "InlineCacheCompilerWanted.h"
#include "StructureInternals.h"

void InlineCacheHandler_ref(InlineCacheHandler *h) { ++h->refCount; }
void InlineCacheHandler_aboutToDie(InlineCacheHandler *h)
{
    if (!h->watchpoint)
        return;
    Watchpoint_destroy(&h->watchpoint->base);
    free(h->watchpoint);
    h->watchpoint = NULL;
}
static VM *vmOf(const InlineCacheHandler *h) { return h->stubRoutine ? h->stubRoutine->vm : HeapCell_vm(((const InlineCacheHandlerWithJSCall *)h)->callLinkInfo.owner); }
void InlineCacheHandler_deref(InlineCacheHandler *h)
{
    while (h && !--h->refCount) {
        InlineCacheHandler *next = h->next;
        InlineCacheHandler_aboutToDie(h);
        if (h->makesJSCalls)
            CallLinkInfo_destroy(vmOf(h), &((InlineCacheHandlerWithJSCall *)h)->callLinkInfo);
        if (h->stubRoutine)
            GCAwareJITStubRoutine_deref(vmOf(h), &h->stubRoutine->base);
        if (h->accessCase)
            AccessCase_deref(h->accessCase);
        free(h);
        h = next;
    }
}
void InlineCacheHandler_addOwner(InlineCacheHandler *h, CodeBlock *code)
{
    if (h->stubRoutine)
        PolymorphicAccessJITStubRoutine_addOwner(h->stubRoutine, code);
}
void InlineCacheHandler_removeOwner(InlineCacheHandler *h, CodeBlock *code)
{
    if (h->stubRoutine)
        PolymorphicAccessJITStubRoutine_removeOwner(h->stubRoutine, code);
}
void InlineCacheHandler_visitAggregate(InlineCacheHandler *h, SlotVisitor *v)
{
    if (h->accessCase)
        AccessCase_visitAggregate(h->accessCase, v);
}
bool InlineCacheHandler_reconcileWeakReferencesAtGCEnd(VM *vm, InlineCacheHandler *h)
{
    if (h->makesJSCalls)
        CallLinkInfo_reconcileWeakReferencesAtGCEnd(vm, &((InlineCacheHandlerWithJSCall *)h)->callLinkInfo);
    bool isValid = !h->accessCase || AccessCase_isStillLive(h->accessCase);
    if (h->stubRoutine)
        isValid &= JITStubRoutine_reconcileWeakReferencesAtGCEnd(vm, &h->stubRoutine->base);
    return isValid;
}

static InlineCacheHandler *allocateHandler(bool makesJSCalls)
{
    size_t size = makesJSCalls ? sizeof(InlineCacheHandlerWithJSCall) : sizeof(InlineCacheHandler);
    InlineCacheHandler *h = aligned_alloc(64, (size + 63) & ~(size_t)63);
    RELEASE_ASSERT(h);
    memset(h, 0, size);
    h->refCount = 1, h->makesJSCalls = makesJSCalls;
    return h;
}
static void setCode(InlineCacheHandler *h, const void *callTarget)
{
    h->callTarget = callTarget, h->jumpTarget = (const uint8_t *)callTarget + prologueSizeInBytesICStub;
}
InlineCacheHandler *InlineCacheHandler_createSlowPath(VM *vm, AccessType type)
{
    InlineCacheHandler *h = allocateHandler(false);
    setCode(h, JITThunks_getByGenerator(vm, InlineCacheCompiler_slowPathGenerator(type)));
    return h;
}

/// indexRelativeToBase: in words, from the object (not negative) or from the butterfly.
static int32_t encodedOffsetOf(PropertyOffset offset)
{
    if (offset == invalidOffset)
        return 0;
    return offset < firstOutOfLineOffset ? offset + (int32_t)(sizeof(JSObject) / sizeof(JSValue)) : firstOutOfLineOffset - 2 - offset;
}
/// A case whose key is undefined, null, true or false is one of four by name with another question: `plain` says which, the result what is asked.
static HandlerKey fixedKeyOf(AccessCaseType type, AccessCaseType *plain)
{
    switch ((int)type) {
#define FIXED_KEY(name) \
    case AccessCase_Indexed##name##KeyLoad: *plain = AccessCase_Load; return HandlerKey_##name; \
    case AccessCase_Indexed##name##KeyMiss: *plain = AccessCase_Miss; return HandlerKey_##name; \
    case AccessCase_Indexed##name##KeyReplace: *plain = AccessCase_Replace; return HandlerKey_##name; \
    case AccessCase_Indexed##name##KeyTransition: *plain = AccessCase_Transition; return HandlerKey_##name;
    FIXED_KEY(Undefined) FIXED_KEY(Null) FIXED_KEY(True) FIXED_KEY(False)
#undef FIXED_KEY
    }
    *plain = type;
    return HandlerKey_Constant;
}
/// InlineCacheHandler::createPreCompiled, the data of the cases by name. The count of `stub` and `accessCase` goes to the handler; `next` is set by whoever puts it in front of the
/// list; a megamorphic one is the whole list and brings its slow handler along.
static InlineCacheHandler *createHandler(VM *vm, CodeBlock *code, PropertyInlineCache *cache, const void *callTarget, PolymorphicAccessJITStubRoutine *stub, AccessCase *c, CacheType cacheType)
{
    InlineCacheHandler *h = allocateHandler(isProxyAccess(c->type) || c->type == AccessCase_Getter || c->type == AccessCase_Setter || c->type == AccessCase_LoadMegamorphicGetter);
    if (h->makesJSCalls)
        CallLinkInfo_initialize(&((InlineCacheHandlerWithJSCall *)h)->callLinkInfo, vm, code, CallType_Call, cache->codeOrigin);
    setCode(h, callTarget);
    h->structureID = StructureID_encode(c->structure);
    h->encodedOffset = encodedOffsetOf(c->offset);
    h->cacheType = (int8_t)cacheType;
    h->uid = CacheableIdentifier_uid(cache->identifier);
    if (!h->uid)
        h->uid = CacheableIdentifier_uid(c->identifier);
    JSObject *holder = AccessCase_tryGetAlternateBase(c);
    AccessCaseType plain;
    fixedKeyOf(c->type, &plain);
    switch ((int)plain) {
    case AccessCase_Load: case AccessCase_GetGetter: case AccessCase_Getter: case AccessCase_Setter: case AccessCase_IntrinsicGetter:
        if (!c->polyProtoAccessChain && holder)
            h->u.s1.holder = &holder->cell;
        break;
    case AccessCase_Transition:
        h->u.s2.newSize = (uint32_t)(Structure_outOfLineCapacity(Structure_maxOffset(c->newStructure)) * sizeof(JSValue));
        h->u.s2.oldSize = (uint32_t)(Structure_outOfLineCapacity(Structure_maxOffset(c->structure)) * sizeof(JSValue));
        [[fallthrough]];
    case AccessCase_Delete: case AccessCase_SetPrivateBrand:
        h->u.s2.newStructureID = StructureID_encode(c->newStructure);
        break;
    case AccessCase_CustomAccessorGetter: case AccessCase_CustomAccessorSetter: case AccessCase_CustomValueGetter: case AccessCase_CustomValueSetter:
        if (holder)
            h->u.s1.holder = &holder->cell;
        h->u.s1.globalObject = (holder ? JSCell_structure(&holder->cell) : c->structure)->realm;
        h->u.s1.customAccessor = c->customAccessor;
        break;
    case AccessCase_InstanceOfHit: case AccessCase_InstanceOfMiss:
        h->u.s1.holder = &c->prototype->cell;
        break;
    }
    if (c->polyProtoAccessChain) {
        h->u.s2.polyProtoAccessChainLength = c->polyProtoAccessChain->size;
        h->u.s2.polyProtoAccessChainEnd = c->polyProtoAccessChain->chain + c->polyProtoAccessChain->size;
    }
    if (isProxyAccess(c->type)) {
        AccessType access = cache->accessType;
        bool byVal = !PropertyInlineCache_hasConstantIdentifier(access);
        PerformProxyObject what = access == AccessType_InById || access == AccessType_InByVal ? PerformProxyObject_Has
            : access == AccessType_PutByIdStrict || access == AccessType_PutByValStrict ? PerformProxyObject_SetStrict
            : access == AccessType_PutByIdSloppy || access == AccessType_PutByValSloppy ? PerformProxyObject_SetSloppy : PerformProxyObject_Get;
        h->u.proxy.name = CacheableIdentifier_cell(c->identifier);
        RELEASE_ASSERT(byVal || h->u.proxy.name);
        h->u.proxy.callee = JSGlobalObject_performProxyObjectFunction(cache->globalObject ? cache->globalObject : code->globalObject, what, byVal);
    }
    h->accessCase = c;
    if (stub) {
        h->stubRoutine = stub;
        InlineCacheHandler_watchStub(h, code, cache);
    }
    return h;
}

/// Structure::couldHaveIndexingHeader: with elements the copy has to take the header and what stands behind it.
static bool couldHaveIndexingHeader(const Structure *s) { return Structure_indexingType(s) & IndexingShapeMask || !Structure_canAllocatePropertyStorageInJIT(s); }
static HandlerTransition transitionOf(const AccessCase *c)
{
    size_t before = Structure_outOfLineCapacity(Structure_maxOffset(c->structure)), after = Structure_outOfLineCapacity(Structure_maxOffset(c->newStructure));
    if (before == after)
        return HandlerTransition_NonAllocating;
    if (couldHaveIndexingHeader(c->structure))
        return HandlerTransition_ReallocatingOutOfLine;
    return before ? HandlerTransition_Reallocating : HandlerTransition_NewlyAllocating;
}
enum { noThunk = -1 };
#define PICK(constant, string, symbol) (key == HandlerKey_Constant ? ThunkID_##constant : key == HandlerKey_String ? ThunkID_##string : ThunkID_##symbol)
#define BY_NAME(byId, byVal, name) PICK(byId##name, byVal##WithString##name, byVal##WithSymbol##name)
#define POLY(byId, byVal, name) (poly ? BY_NAME(byId, byVal, name##PolyProtoHandler) : BY_NAME(byId, byVal, name##Handler))
static int getThunk(const HandlerShape *s)
{
    const HandlerKey key = s->key;
    const bool poly = s->usesPolyProto;
    const bool withThis = s->accessType == AccessType_GetByIdWithThis || s->accessType == AccessType_GetByValWithThis;
    if (withThis && ((poly && key != HandlerKey_Constant) || s->type == AccessCase_CustomAccessorGetter || s->type == AccessCase_CustomValueGetter))
        return noThunk;
    switch ((int)s->type) {
    case AccessCase_Load:
        if (withThis)
            return poly ? ThunkID_GetByIdWithThisLoadPolyProtoHandler : s->ownProperty ? BY_NAME(GetByIdWithThis, GetByValWithThis, LoadOwnPropertyHandler) : BY_NAME(GetByIdWithThis, GetByValWithThis, LoadPrototypePropertyHandler);
        return poly ? BY_NAME(GetById, GetByVal, LoadPolyProtoHandler) : s->ownProperty ? BY_NAME(GetById, GetByVal, LoadOwnPropertyHandler) : BY_NAME(GetById, GetByVal, LoadPrototypePropertyHandler);
    case AccessCase_Miss:
        if (withThis)
            return poly ? ThunkID_GetByIdWithThisMissPolyProtoHandler : BY_NAME(GetByIdWithThis, GetByValWithThis, MissHandler);
        return POLY(GetById, GetByVal, Miss);
    case AccessCase_Getter:
        if (withThis)
            return poly ? ThunkID_GetByIdWithThisGetterPolyProtoHandler : BY_NAME(GetByIdWithThis, GetByValWithThis, GetterHandler);
        return POLY(GetById, GetByVal, Getter);
    case AccessCase_CustomAccessorGetter: return poly ? noThunk : BY_NAME(GetById, GetByVal, CustomAccessorHandler);
    case AccessCase_CustomValueGetter: return poly ? noThunk : BY_NAME(GetById, GetByVal, CustomValueHandler);
    }
    return noThunk;
}
static int putThunk(const HandlerShape *s, bool isStrict)
{
    const HandlerKey key = s->key;
    const bool poly = s->usesPolyProto;
    switch ((int)s->type) {
    case AccessCase_Replace: return poly ? noThunk : BY_NAME(PutById, PutByVal, ReplaceHandler);
    case AccessCase_Setter:
        if (poly)
            return key != HandlerKey_Constant ? noThunk : isStrict ? ThunkID_PutByIdStrictSetterPolyProtoHandler : ThunkID_PutByIdSloppySetterPolyProtoHandler;
        return isStrict ? BY_NAME(PutById, PutByVal, StrictSetterHandler) : BY_NAME(PutById, PutByVal, SloppySetterHandler);
    case AccessCase_CustomAccessorSetter: return poly ? noThunk : BY_NAME(PutById, PutByVal, CustomAccessorHandler);
    case AccessCase_CustomValueSetter: return poly ? noThunk : BY_NAME(PutById, PutByVal, CustomValueHandler);
    case AccessCase_Transition:
        switch (s->transition) {
        case HandlerTransition_NonAllocating: return POLY(PutById, PutByVal, TransitionNonAllocating);
        case HandlerTransition_NewlyAllocating: return POLY(PutById, PutByVal, TransitionNewlyAllocating);
        case HandlerTransition_Reallocating: return POLY(PutById, PutByVal, TransitionReallocating);
        case HandlerTransition_ReallocatingOutOfLine: return POLY(PutById, PutByVal, TransitionReallocatingOutOfLine);
        }
    }
    return noThunk;
}
static int fixedKeyThunk(const HandlerShape *s)
{
    static const int thunks[4][8] = {
#define ROW(name) \
    { ThunkID_GetByValWith##name##KeyLoadOwnPropertyHandler, ThunkID_GetByValWith##name##KeyLoadPrototypePropertyHandler, ThunkID_GetByValWith##name##KeyMissHandler, ThunkID_PutByValWith##name##KeyReplaceHandler, \
        ThunkID_PutByValWith##name##KeyTransitionNonAllocatingHandler, ThunkID_PutByValWith##name##KeyTransitionNewlyAllocatingHandler, ThunkID_PutByValWith##name##KeyTransitionReallocatingHandler, \
        ThunkID_PutByValWith##name##KeyTransitionReallocatingOutOfLineHandler },
        ROW(Undefined) ROW(Null) ROW(True) ROW(False)
#undef ROW
    };
    const int *row = thunks[s->key - HandlerKey_Undefined];
    const bool isPut = s->accessType == AccessType_PutByValStrict || s->accessType == AccessType_PutByValSloppy || s->accessType == AccessType_PutByValDirectStrict || s->accessType == AccessType_PutByValDirectSloppy;
    if (s->usesPolyProto || (!isPut && s->accessType != AccessType_GetByVal))
        return noThunk;
    return s->type == AccessCase_Load ? row[s->ownProperty ? 0 : 1] : s->type == AccessCase_Miss ? row[2] : s->type == AccessCase_Replace ? row[3] : row[4 + s->transition];
}
static int thunkFor(const HandlerShape *s, bool isStrict)
{
    if (s->key >= HandlerKey_Undefined)
        return fixedKeyThunk(s);
    const HandlerKey key = s->key;
    const bool poly = s->usesPolyProto;
    switch (s->accessType) {
    case AccessType_GetById: case AccessType_GetByIdDirect: case AccessType_GetPrivateNameById: case AccessType_GetByIdWithThis: case AccessType_GetByVal: case AccessType_GetPrivateName:
    case AccessType_GetByValWithThis:
        return getThunk(s);
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy: case AccessType_DefinePrivateNameById:
    case AccessType_SetPrivateNameById: case AccessType_PutByValStrict: case AccessType_PutByValSloppy: case AccessType_PutByValDirectStrict: case AccessType_PutByValDirectSloppy:
    case AccessType_DefinePrivateNameByVal: case AccessType_SetPrivateNameByVal:
        return putThunk(s, isStrict);
    case AccessType_InById: case AccessType_InByVal: case AccessType_HasPrivateName: case AccessType_HasPrivateBrand:
        return s->type == AccessCase_InHit ? POLY(InById, InByVal, Hit) : s->type == AccessCase_InMiss ? POLY(InById, InByVal, Miss) : noThunk;
    case AccessType_DeleteByIdStrict: case AccessType_DeleteByIdSloppy: case AccessType_DeleteByValStrict: case AccessType_DeleteByValSloppy:
        return s->type == AccessCase_Delete ? BY_NAME(DeleteById, DeleteByVal, DeleteHandler) : s->type == AccessCase_DeleteNonConfigurable ? BY_NAME(DeleteById, DeleteByVal, DeleteNonConfigurableHandler)
            : s->type == AccessCase_DeleteMiss ? BY_NAME(DeleteById, DeleteByVal, DeleteMissHandler) : noThunk;
    case AccessType_InstanceOf: return s->type == AccessCase_InstanceOfHit ? ThunkID_InstanceOfHitHandler : s->type == AccessCase_InstanceOfMiss ? ThunkID_InstanceOfMissHandler : noThunk;
    case AccessType_CheckPrivateBrand: return s->type == AccessCase_CheckPrivateBrand ? ThunkID_CheckPrivateBrandHandler : noThunk;
    case AccessType_SetPrivateBrand: return s->type == AccessCase_SetPrivateBrand ? ThunkID_SetPrivateBrandHandler : noThunk;
    case numberOfAccessTypes: break;
    }
    return noThunk;
}
static bool isSymbolName(VM *vm, CacheableIdentifier i)
{
    const JSCell *cell = CacheableIdentifier_cell(i);
    return cell ? cell->type == SymbolType : JSAtom_isSymbol(vm, CacheableIdentifier_uid(i));
}
static CacheType cacheTypeOf(AccessType access, const HandlerShape *s)
{
    if (s->key != HandlerKey_Constant || s->usesPolyProto || s->accessType == AccessType_GetByIdWithThis)
        return CacheType_Unset;
    if (s->type == AccessCase_Load)
        return s->ownProperty ? CacheType_GetByIdSelf : CacheType_GetByIdPrototype;
    return s->type == AccessCase_Replace ? CacheType_PutByIdReplace : s->type == AccessCase_InHit && s->ownProperty && access == AccessType_InById ? CacheType_InByIdSelf : CacheType_Unset;
}

/// Whether InlineCacheHandlers_generate can write this shape for its place alone, where JavaScriptCore has no shared handler and compiles the one case. Accessors in C with a `this` of their own are not among them.
static bool canGenerateAlone(const HandlerShape *s)
{
    return isProxyAccess(s->type) || s->type == AccessCase_Load || s->type == AccessCase_Miss || s->type == AccessCase_Getter || s->type == AccessCase_Replace || s->type == AccessCase_Setter || s->type == AccessCase_Transition || s->type == AccessCase_IntrinsicGetter;
}
typedef struct CellList { uint32_t size, capacity; JSCell **data; } CellList;
static void addCell(void *opaque, JSCell *cell)
{
    CellList *l = opaque;
    if (l->size == l->capacity)
        RELEASE_ASSERT((l->data = realloc(l->data, (l->capacity = l->capacity * 2 + 8) * sizeof *l->data)));
    l->data[l->size++] = cell;
}
/// NULL: no memory for code. It has no owner yet.
static PolymorphicAccessJITStubRoutine *createSharedStub(VM *vm, const HandlerShape *shape, AccessCase *c, const ObjectPropertyCondition *checks, uint32_t checkCount)
{
    ExecutableMemoryHandle *code = InlineCacheHandlers_generate(vm, *shape, checks, checkCount, JITCompilationCanFail);
    if (!code)
        return NULL;
    StructureID *weak = checkCount ? malloc(checkCount * sizeof *weak) : NULL;
    RELEASE_ASSERT(!checkCount || weak);
    for (uint32_t i = 0; i < checkCount; ++i)
        weak[i] = checks[i].object->cell.structureID;
    CellList cells = { 0 };
    const bool doesCalls = AccessCase_doesCalls(c);
    if (doesCalls)
        AccessCase_forEachDependentCell(c, addCell, &cells);
    AccessCase_ref(c);
    const ICJITStubRoutineParts parts = { .code = code, .cases = &c, .caseCount = 1, .weakStructures = weak, .weakStructureCount = checkCount, .cells = cells.data, .cellCount = cells.size, .makesCalls = doesCalls };
    PolymorphicAccessJITStubRoutine *stub = createICJITStubRoutine(vm, &parts);
    free(weak), free(cells.data);
    return stub;
}
/// The case that takes the place of the listed ones, or `c`. `count` is the number of cases with it. Takes over the count of `c`.
static AccessGenerationResult compileOneAccessCaseHandler(CodeBlock *code, PropertyInlineCache *cache, AccessCase *c, uint32_t count, WatchpointSet **additional, uint32_t additionalCount, bool isStrict)
{
    VM *vm = code->vm;
    const AccessType access = cache->accessType;
    if (AccessCase_isMegamorphic(c)) {
        const void *target = JITThunks_handlerThunk(vm, c->type, access);
        if (!target)
            return AccessCase_deref(c), (AccessGenerationResult){ .kind = GaveUp };
        InlineCacheHandler *h = createHandler(vm, code, cache, target, NULL, c, CacheType_Unset);
        h->next = InlineCacheCompiler_generateSlowPathHandler(vm, access);
        return (AccessGenerationResult){ .kind = GeneratedMegamorphicCode, .handler = h };
    }
    AccessCaseType plain;
    const HandlerKey fixedKey = fixedKeyOf(c->type, &plain);
    HandlerShape shape = { .type = plain == AccessCase_GetGetter ? AccessCase_Load : plain, .key = fixedKey, .accessType = access, .usesPolyProto = c->polyProtoAccessChain != NULL };
    shape.ownProperty = !AccessCase_tryGetAlternateBase(c);
    shape.intrinsicGetter = c->type == AccessCase_IntrinsicGetter ? c : NULL;
    if (fixedKey == HandlerKey_Constant && !PropertyInlineCache_hasConstantIdentifier(access) && access != AccessType_InstanceOf)
        shape.key = isSymbolName(vm, c->identifier) ? HandlerKey_Symbol : HandlerKey_String;
    if (plain == AccessCase_Transition)
        shape.transition = transitionOf(c);
    const int thunk = thunkFor(&shape, isStrict);
    if (thunk == noThunk && !canGenerateAlone(&shape)) {
        const void *target = JITThunks_handlerThunk(vm, c->type, access);
        if (!target || !ObjectPropertyConditionSet_isEmpty(c->conditionSet))
            return AccessCase_deref(c), (AccessGenerationResult){ .kind = GaveUp };
        return (AccessGenerationResult){ .kind = count >= Options.maxAccessVariantListSize ? GeneratedFinalCode : GeneratedNewCode, .handler = createHandler(vm, code, cache, target, NULL, c, CacheType_Unset) };
    }

    const uint32_t conditions = ObjectPropertyConditionSet_size(c->conditionSet);
    ASSERT(!conditions || !c->polyProtoAccessChain);
    ObjectPropertyCondition *checks = conditions ? malloc(conditions * 2 * sizeof *checks) : NULL, *watched = checks + conditions;
    RELEASE_ASSERT(!conditions || checks);
    uint32_t checkCount = 0, watchedCount = 0;
    for (uint32_t i = 0; i < conditions; ++i) {
        const ObjectPropertyCondition *key = &c->conditionSet->conditions[i];
        if (ObjectPropertyCondition_isWatchableAssumingImpurePropertyWatchpoint(vm, key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)) {
            watched[watchedCount++] = *key;
            continue;
        }
        RELEASE_ASSERT(key->kind != PropertyCondition_Equivalence && ObjectPropertyCondition_structureEnsuresValidityAssumingImpurePropertyWatchpoint(vm, key, Concurrency_MainThread, NULL));
        checks[checkCount++] = *key;
    }
    const bool readsSlot = plain == AccessCase_Load || c->type == AccessCase_GetGetter || c->type == AccessCase_Getter || c->type == AccessCase_Setter || c->type == AccessCase_IntrinsicGetter;
    if (c->offset != invalidOffset && readsSlot) {
        const JSObject *holder = AccessCase_tryGetAlternateBase(c);
        Structure *slotBase = c->polyProtoAccessChain ? PolyProtoAccessChain_slotBaseStructure(c->polyProtoAccessChain, c->structure) : holder ? JSCell_structure(&holder->cell) : c->structure;
        Structure_ensurePropertyReplacementWatchpointSet(vm, slotBase, c->offset);
    }
    AccessGenerationResult result = { .kind = count >= Options.maxAccessVariantListSize ? GeneratedFinalCode : GeneratedNewCode };
    PolymorphicAccessJITStubRoutine *stub = NULL;
    if (checkCount || thunk == noThunk) {
        const PropertyInlineCacheKey key = SharedJITStubSet_propertyCacheKey(cache);
        if ((stub = SharedJITStubSet_find(vm, key, c)))
            GCAwareJITStubRoutine_ref(&stub->base);
        else {
            shape.accessType = access;
            stub = createSharedStub(vm, &shape, c, checks, checkCount);
            if (stub) {
                PolymorphicAccessJITStubRoutine_connectWatchpointSets(vm, stub, watched, watchedCount, additional, additionalCount);
                SharedJITStubSet_add(vm, key, stub);
            }
        }
        if (stub) {
            AccessCase_ref(stub->cases[0]);
            result.handler = createHandler(vm, code, cache, stub->base.code->start, stub, stub->cases[0], CacheType_Unset);
        } else
            result.kind = GaveUp;
        AccessCase_deref(c);
    } else {
        if (watchedCount || additionalCount) {
            stub = createPreCompiledICJITStubRoutine(vm, NULL, &code->cell);
            PolymorphicAccessJITStubRoutine_addGCAwareWatchpoint(stub);
            PolymorphicAccessJITStubRoutine_connectWatchpointSets(vm, stub, watched, watchedCount, additional, additionalCount);
        }
        result.handler = createHandler(vm, code, cache, JITThunks_get(vm, (CommonJITThunkID)thunk), stub, c, cacheTypeOf(access, &shape));
    }
    free(checks);
    return result;
}

AccessGenerationResult InlineCacheCompiler_compileHandlerFor(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, const AccessCaseList *listed, AccessCase *c, bool isStrict)
{
    (void)ctx;
    VM *vm = code->vm;
    if (!AccessCase_couldStillSucceed(c))
        return (AccessGenerationResult){ .kind = MadeNoChanges };
    WatchpointSet *additional[2];
    uint32_t additionalCount = 0;
    if (c->additionalSet)
        additional[additionalCount++] = c->additionalSet;
    InlineWatchpointSet *shared = c->structure ? Structure_sharedPolyProtoWatchpoint(c->structure) : NULL;
    if (shared && InlineWatchpointSet_isStillValid(shared))
        additional[additionalCount++] = InlineWatchpointSet_inflate(shared);
    for (uint32_t i = 0; i < additionalCount; ++i) {
        if (!WatchpointSet_isStillValid(additional[i]))
            return (AccessGenerationResult){ .kind = MadeNoChanges };
    }
    AccessCaseList cases;
    AccessCaseList_init(&cases);
    bool isKnown = false;
    for (uint32_t i = 0; i < listed->size; ++i) {
        isKnown |= listed->data[i] != c && AccessCase_canReplace(listed->data[i], c);
        AccessCaseList_append(&cases, listed->data[i]);
    }
    AccessCaseList_append(&cases, c);
    AccessCase *folded = isKnown ? NULL : InlineCacheCompiler_tryFoldToMegamorphic(vm, cache, &cases);
    const uint32_t count = cases.size;
    AccessCaseList_destroy(&cases);
    if (isKnown)
        return (AccessGenerationResult){ .kind = MadeNoChanges };
    if (folded)
        return compileOneAccessCaseHandler(code, cache, folded, count, NULL, 0, isStrict);
    AccessCase_ref(c);
    return compileOneAccessCaseHandler(code, cache, c, count, additional, additionalCount, isStrict);
}
