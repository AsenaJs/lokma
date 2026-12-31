/// What a miss teaches a place: from the finished lookup to a case, or to the reason why there is none. From the behaviour of bytecode/Repatch.cpp, PolyProtoAccessChain.cpp and
/// PropertyInlineCacheClearingWatchpoint.cpp of JavaScriptCore (two-clause BSD). Left out: everything about GlobalProxyType and DOMAttribute, which quickjs-ng does not have. The linking of calls
/// (linkFor and its kin, in the same file there) belongs to the part of CallLinkInfo.
#include "ICStatuses.h"
#include "InlineAccess.h"
#include "InlineCacheWanted.h"
#include "JSObjectProperties.h"
#include "JSValueProperties.h"
#include "PropertySlot.h"
#include "StringImpl.h"
#include "operations.h"
#include "thunks.h"
#include <stdlib.h>
#include <string.h>

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

/// The operations of a place, by its AccessType. No megamorphic one: that place never gets there.
typedef struct SlowOperations { const void *optimize, *gaveUp, *megamorphic; } SlowOperations;
#define TWO(type, name) [AccessType_##type] = { (const void *)operation##name##Optimize, (const void *)operation##name##GaveUp, NULL }
#define THREE(type, name) [AccessType_##type] = { (const void *)operation##name##Optimize, (const void *)operation##name##GaveUp, (const void *)operation##name##Megamorphic }
static const SlowOperations slowOperations[numberOfAccessTypes] = {
    THREE(GetById, GetById), THREE(GetByIdWithThis, GetByIdWithThis), TWO(GetByIdDirect, GetByIdDirect), THREE(GetByVal, GetByVal), THREE(GetByValWithThis, GetByValWithThis),
    THREE(GetPrivateName, GetPrivateName), THREE(GetPrivateNameById, GetPrivateNameById),
    THREE(PutByIdStrict, PutByIdStrict), THREE(PutByIdSloppy, PutByIdSloppy), TWO(PutByIdDirectStrict, PutByIdDirectStrict), TWO(PutByIdDirectSloppy, PutByIdDirectSloppy),
    THREE(PutByValStrict, PutByValStrict), THREE(PutByValSloppy, PutByValSloppy), TWO(PutByValDirectStrict, DirectPutByValStrict), TWO(PutByValDirectSloppy, DirectPutByValSloppy),
    TWO(DefinePrivateNameById, PutByIdDefinePrivateFieldStrict), TWO(DefinePrivateNameByVal, PutByValDefinePrivateField),
    TWO(SetPrivateNameById, PutByIdSetPrivateFieldStrict), TWO(SetPrivateNameByVal, PutByValSetPrivateField),
    THREE(InById, InById), THREE(InByVal, InByVal), THREE(HasPrivateName, HasPrivateName), TWO(HasPrivateBrand, HasPrivateBrand), TWO(InstanceOf, InstanceOf),
    TWO(DeleteByIdStrict, DeleteByIdStrict), TWO(DeleteByIdSloppy, DeleteByIdSloppy), TWO(DeleteByValStrict, DeleteByValStrict), TWO(DeleteByValSloppy, DeleteByValSloppy),
    TWO(CheckPrivateBrand, CheckPrivateBrand), TWO(SetPrivateBrand, SetPrivateBrand),
};

/// `call` is the label behind the address that the call loads, for all three tiers: no near call, whose distance would be written into that number.
void ftlThunkAwareRepatchCall(CodeBlock *code, void *call, const void *target)
{
    if (CodeBlock_jitType(code) == JITType_FTLJIT) {
        SlowPathCallKey key = FTLThunks_keyForSlowPathCallThunk(code->vm, readCallTarget(call));
        key.callTarget = target;
        target = FTLThunks_getSlowPathCallThunk(code->vm, &key);
    }
    MacroAssembler_repatchPointer(call, (uint64_t)(uintptr_t)target);
}

static void repatchSlowPathCall(CodeBlock *code, PropertyInlineCache *cache, const void *operation)
{
    if (!operation)
        abort();
    if (!cache->isRepatching) {
        ((HandlerPropertyInlineCache *)cache)->slowOperation = operation;
        return;
    }
    RepatchingPropertyInlineCache *repatching = (RepatchingPropertyInlineCache *)cache;
    repatching->slowOperation = operation;
    ftlThunkAwareRepatchCall(code, repatching->slowPathCallLocation, operation);
}
void repatchSlowPathCallToOptimize(CodeBlock *code, PropertyInlineCache *cache) { repatchSlowPathCall(code, cache, slowOperations[cache->accessType].optimize); }

static void lock(CodeBlock *code)
{
    Heap_incrementDeferralDepth(code->vm);
    Lock_lock(&code->lock);
}
static void unlock(CodeBlock *code)
{
    Lock_unlock(&code->lock);
    Heap_decrementDeferralDepthAndGCIfNeeded(code->vm);
}

/// The end of every try...: `action` is AttemptToCache when `result` says how it went.
static InlineCacheAction settle(CodeBlock *code, PropertyInlineCache *cache, InlineCacheAction action, AccessGenerationResult result)
{
    if (action != AttemptToCache)
        return action;
    if (result.kind == ResetStubAndFireWatchpoints) {
        const FireDetail detail = { .what = "Detected poly proto optimization opportunity." };
        InlineWatchpointSet_fireAll(code->vm, result.watchpointToFire, &detail);
        lock(code);
        PropertyInlineCache_reset(code, cache);
        unlock(code);
    }
    if (result.kind == GeneratedMegamorphicCode)
        return PromoteToMegamorphic;
    return AccessGenerationResult_shouldGiveUpNow(result) ? GiveUpOnCache : RetryCacheLater;
}
static void follow(CodeBlock *code, PropertyInlineCache *cache, InlineCacheAction action, AccessType kind)
{
    switch (action) {
    case PromoteToMegamorphic:
        repatchSlowPathCall(code, cache, slowOperations[kind].megamorphic);
        return;
    case GiveUpOnCache:
        repatchSlowPathCall(code, cache, slowOperations[kind].gaveUp);
        return;
    case RetryCacheLater: case AttemptToCache:
        return;
    }
    abort();
}

static JSObject *objectOf(JSCell *cell) { return (JSObject *)(void *)cell; }
static bool isObjectCell(const JSCell *cell) { return cell->type >= FirstObjectType; }
static bool prohibitsPropertyCaching(const Structure *s) { return Structure_typeInfo(s).flags & ProhibitsPropertyCaching; }
static bool isProxyStructure(const Structure *s) { return Structure_type(s) == GlobalProxyType || Structure_type(s) == ProxyObjectType; }
static bool needImpurePropertyWatchpoint(const Structure *s)
{
    uint32_t flags = Structure_typeInfo(s).flags;
    return Structure_propertyAccessesAreCacheable(s) && flags & GetOwnPropertySlotIsImpure && flags & NewImpurePropertyFiresWatchpoints;
}
static bool isPrivateKind(AccessType kind)
{
    return kind == AccessType_GetPrivateName || kind == AccessType_GetPrivateNameById || kind == AccessType_HasPrivateName || kind == AccessType_DefinePrivateNameById
        || kind == AccessType_DefinePrivateNameByVal || kind == AccessType_SetPrivateNameById || kind == AccessType_SetPrivateNameByVal;
}

static InlineCacheAction actionForCell(VM *vm, JSCell *cell, bool isPrivateName)
{
    Structure *s = JSCell_structure(cell);
    if (!isPrivateName && prohibitsPropertyCaching(s))
        return GiveUpOnCache;
    if (Structure_isUncacheableDictionary(s)) {
        if (Structure_hasAnyOfBitFieldFlags(s, Structure_hasBeenFlattenedBefore))
            return GiveUpOnCache;
        Structure_flattenDictionaryStructure(vm, s, objectOf(cell));
        return RetryCacheLater;
    }
    return isPrivateName || Structure_propertyAccessesAreCacheable(s) ? AttemptToCache : GiveUpOnCache;
}

PolyProtoAccessChain *PolyProtoAccessChain_tryCreate(VM *vm, JSGlobalObject *ctx, JSCell *base, JSAtom uid, const JSObject *target)
{
    uint32_t size = 0, capacity = 4;
    PolyProtoAccessChain *result = malloc(sizeof *result + capacity * sizeof *result->chain);
    if (!result)
        abort();
    bool found = false;
    for (JSCell *current = base;;) {
        Structure *s = JSCell_structure(current);
        if (Structure_isDictionary(s) || !Structure_propertyAccessesAreCacheable(s) || isProxyStructure(s)) {
            free(result);
            return NULL;
        }
        if (current != base) {
            if (size == capacity && !(result = realloc(result, sizeof *result + (capacity *= 2) * sizeof *result->chain)))
                abort();
            result->chain[size++] = StructureID_encode(s);
        }
        if ((const void *)current == target) {
            found = true;
            break;
        }
        uint8_t type = Structure_type(s);
        if (!target && type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView && JSAtom_isCanonicalNumericIndexString(vm, uid)) {
            found = true;
            break;
        }
        JSValue prototype = Structure_isObject(s) ? Structure_storedPrototype(s, objectOf(current)) : JSValue_fromCell(JSGlobalObject_prototypeForPrimitive(ctx, type));
        if (prototype == ValueNull)
            break;
        current = JSValue_asCell(prototype);
    }
    if (!found && target) {
        free(result);
        return NULL;
    }
    atomic_init(&result->refCount, 1);
    result->size = size;
    return result;
}

void PropertyInlineCacheClearingWatchpoint_initialize(PropertyInlineCacheClearingWatchpoint *w, CodeBlock *owner, PropertyInlineCache *cache)
{
    *w = (PropertyInlineCacheClearingWatchpoint){ .base.type = Watchpoint_PropertyInlineCacheClearing, .owner = owner, .cache = cache };
}
void StructureTransitionPropertyInlineCacheClearingWatchpoint_initialize(StructureTransitionPropertyInlineCacheClearingWatchpoint *w, const ObjectPropertyCondition *key, PolymorphicAccessJITStubRoutine *owner, WatchpointSet *set)
{
    *w = (StructureTransitionPropertyInlineCacheClearingWatchpoint){ .base.type = Watchpoint_StructureTransitionPropertyInlineCacheClearing, .owner = owner, .watchpointSet = set };
    if (key)
        w->key = *key;
}
void PropertyInlineCacheClearingWatchpoint_fireInternal(VM *vm, PropertyInlineCacheClearingWatchpoint *w, const FireDetail *detail)
{
    (void)vm, (void)detail;
    CodeBlock *owner = w->owner;
    if (HeapCell_isPendingDestruction(owner))
        return;
    Lock_lock(&owner->lock);
    PropertyInlineCache_reset(owner, w->cache);
    Lock_unlock(&owner->lock);
}
static void fireKeptSet(VM *vm, WatchpointSet *set)
{
    const FireDetail detail = { .what = "IC has been invalidated" };
    WatchpointSet_ref(set);
    WatchpointSet_fireAll(vm, set, &detail);
    WatchpointSet_deref(set);
}
void StructureTransitionPropertyInlineCacheClearingWatchpoint_fireInternal(VM *vm, StructureTransitionPropertyInlineCacheClearingWatchpoint *w, const FireDetail *detail)
{
    (void)detail;
    if (w->owner->base.ownerIsDead)
        return;
    if (!ObjectPropertyCondition_isSet(&w->key) || !ObjectPropertyCondition_isWatchable(vm, &w->key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)) {
        fireKeptSet(vm, w->watchpointSet);
        return;
    }
    if (w->key.kind == PropertyCondition_Presence)
        Structure_ensurePropertyReplacementWatchpointSet(vm, JSCell_structure((const JSCell *)w->key.object), w->key.offset);
    ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base);
}
static void AdaptiveValue_handleFire(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *base, const FireDetail *detail)
{
    (void)detail;
    AdaptiveValuePropertyInlineCacheClearingWatchpoint *w = (AdaptiveValuePropertyInlineCacheClearingWatchpoint *)base;
    if (!w->owner->base.ownerIsDead)
        fireKeptSet(vm, w->watchpointSet);
}
static const AdaptiveInferredPropertyValueWatchpointMethods adaptiveValueMethods = { .handleFire = AdaptiveValue_handleFire };
void AdaptiveValuePropertyInlineCacheClearingWatchpoint_initialize(AdaptiveValuePropertyInlineCacheClearingWatchpoint *w, const ObjectPropertyCondition *key, PolymorphicAccessJITStubRoutine *owner, WatchpointSet *set)
{
    AdaptiveInferredPropertyValueWatchpointBase_initialize(&w->base, key, &adaptiveValueMethods);
    w->owner = owner, w->watchpointSet = set;
}

bool canUseMegamorphicGetById(JSAtom uid) { return !JSAtom_isInt(uid) && uid != JS_ATOM_length && uid != JS_ATOM_name && uid != JS_ATOM_prototype && uid != JS_ATOM___proto__; }
bool canUseMegamorphicInById(JSAtom uid) { return canUseMegamorphicGetById(uid); }
bool canUseMegamorphicPutById(JSAtom uid) { return !JSAtom_isInt(uid) && uid != JS_ATOM___proto__; }

CacheableIdentifier nonStringPrimitiveKeyForSubscript(JSValue subscript)
{
    JSAtom uid = subscript == ValueUndefined ? JS_ATOM_undefined : subscript == ValueNull ? JS_ATOM_null : subscript == ValueTrue ? JS_ATOM_true : subscript == ValueFalse ? JS_ATOM_false : 0;
    return uid ? CacheableIdentifier_fromAtom(uid) : (CacheableIdentifier){ 0 };
}
/// The form of `c` for such a key, in place of a name. False: there is none.
static bool convertToKey(AccessCase *c, JSAtom uid)
{
    unsigned column;
    switch (uid) {
    case JS_ATOM_undefined: column = 0; break;
    case JS_ATOM_null: column = 1; break;
    case JS_ATOM_true: column = 2; break;
    case JS_ATOM_false: column = 3; break;
    default: abort();
    }
    static const uint8_t loads[] = { AccessCase_IndexedUndefinedKeyLoad, AccessCase_IndexedNullKeyLoad, AccessCase_IndexedTrueKeyLoad, AccessCase_IndexedFalseKeyLoad },
        misses[] = { AccessCase_IndexedUndefinedKeyMiss, AccessCase_IndexedNullKeyMiss, AccessCase_IndexedTrueKeyMiss, AccessCase_IndexedFalseKeyMiss },
        replaces[] = { AccessCase_IndexedUndefinedKeyReplace, AccessCase_IndexedNullKeyReplace, AccessCase_IndexedTrueKeyReplace, AccessCase_IndexedFalseKeyReplace },
        transitions[] = { AccessCase_IndexedUndefinedKeyTransition, AccessCase_IndexedNullKeyTransition, AccessCase_IndexedTrueKeyTransition, AccessCase_IndexedFalseKeyTransition };
    const uint8_t *row = c->type == AccessCase_Load ? loads : c->type == AccessCase_Miss ? misses : c->type == AccessCase_Replace ? replaces : c->type == AccessCase_Transition ? transitions : NULL;
    if (!row)
        return false;
    AccessCase_convertToNonStringPrimitiveKeyAccessType(c, row[column]);
    return true;
}

static AccessCase *byName(AccessCaseType type, CacheableIdentifier i) { return AccessCase_create(type, i, invalidOffset, NULL, NULL, NULL); }
static AccessCase *byKey(AccessCaseType type) { return byName(type, (CacheableIdentifier){ 0 }); }
static bool isCustom(const PropertySlot *slot) { return slot->propertyType == PropertySlot_CustomValue || slot->propertyType == PropertySlot_CustomAccessor; }

static void initSelf(CodeBlock *code, PropertyInlineCache *cache, CacheType type, Structure *structure, PropertyOffset offset)
{
    cache->byIdSelfEncodedOffset = offset < firstOutOfLineOffset ? offset + (int32_t)(sizeof(JSObject) / sizeof(JSValue)) : firstOutOfLineOffset - 2 - offset;
    cache->inlineAccessBaseStructureID = StructureID_encode(structure);
    Heap_writeBarrierOwner(code->vm, (const JSCell *)code);
    cache->cacheType = type;
}

/// The way from `base` to `target` (NULL: to the end), as conditions or as a chain. RetryCacheLater: a dictionary on the way has become plain, so offsets may have moved.
typedef enum ChainFor { ChainFor_Miss, ChainFor_Hit, ChainFor_Custom, ChainFor_SetterMiss } ChainFor;
static bool passesTo(VM *vm, const Structure *s, JSAtom uid, bool isHead)
{
    if (Structure_getConcurrently((Structure *)s, uid, NULL) != invalidOffset || Structure_hasNonReifiedStaticProperty(s, uid))
        return false;
    return isHead || !(Structure_typeInfo(s).flags & OverridesPut) || !JSObject_mightBeSpecialProperty(vm, Structure_type(s), uid);
}
/// putReachesSlotBase, for reads too. The setter, or what makes a late property, has run already and may have changed the way to itself: a dictionary takes a property without a new structure and can be flattened behind it, and a chain knows only which structures stand on the way now.
static bool stillReaches(VM *vm, const Structure *oldStructure, JSAtom uid, const PolyProtoAccessChain *chain, const JSObject *target)
{
    if (!passesTo(vm, oldStructure, uid, true))
        return false;
    for (uint32_t i = 0; i + !!target < chain->size; i++) {
        if (!passesTo(vm, StructureID_decode(chain->chain[i]), uid, false))
            return false;
    }
    return true;
}
/// No object on the chain takes a new property away from the one that it was given to.
static bool noneHasSetEffect(JSAtom uid, const PolyProtoAccessChain *chain)
{
    for (uint32_t i = 0; i < chain->size; i++) {
        uint32_t attributes = 0;
        if (Structure_getConcurrently(StructureID_decode(chain->chain[i]), uid, &attributes) != invalidOffset && attributes & (ReadOnly | Accessor | CustomAccessor | CustomValue))
            return false;
    }
    return true;
}
static InlineCacheAction chainFor(CodeBlock *code, JSGlobalObject *ctx, JSCell *base, Structure *head, JSAtom uid, JSObject *target, ChainFor what, uint32_t attributes, bool retryIfFlattened,
    ObjectPropertyConditionSet **conditionSet, PolyProtoAccessChain **chain)
{
    VM *vm = code->vm;
    PrototypeChainCachingStatus status;
    if (!prepareChainForCaching(vm, ctx, base, uid, target, &status))
        return GiveUpOnCache;
    if (status.flattenedDictionary && retryIfFlattened)
        return RetryCacheLater;
    if (status.usesPolyProto) {
        *chain = PolyProtoAccessChain_tryCreate(vm, ctx, base, uid, target);
        if (*chain && (what == ChainFor_SetterMiss ? noneHasSetEffect(uid, *chain) : stillReaches(vm, head, uid, *chain, target)))
            return AttemptToCache;
        free(*chain);
        *chain = NULL;
        return GiveUpOnCache;
    }
    switch (what) {
    case ChainFor_Miss: *conditionSet = generateConditionsForPropertyMiss(vm, &code->cell, ctx, head, uid); break;
    case ChainFor_Hit: *conditionSet = generateConditionsForPrototypePropertyHit(vm, &code->cell, ctx, head, target, uid); break;
    case ChainFor_Custom: *conditionSet = generateConditionsForPrototypePropertyHitCustom(vm, &code->cell, ctx, head, target, uid, attributes); break;
    case ChainFor_SetterMiss: *conditionSet = generateConditionsForPropertySetterMiss(vm, &code->cell, ctx, head, uid); break;
    }
    return ObjectPropertyConditionSet_isValid(*conditionSet) ? AttemptToCache : GiveUpOnCache;
}

static InlineCacheAction add(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, CacheableIdentifier identifier, AccessCase *newCase, bool isStrict, AccessGenerationResult *result)
{
    *result = PropertyInlineCache_addAccessCase(ctx, code, cache, identifier, newCase, isStrict);
    return AttemptToCache;
}

static InlineCacheAction cacheProxy(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, AccessType kind, CacheableIdentifier name, AccessGenerationResult *result)
{
    if (cache->isRepatching || cache->throwsIfAbsent || kind != cache->accessType)
        return GiveUpOnCache;
    JSAtom uid = CacheableIdentifier_uid(name);
    if (uid && JSAtom_isPrivateName(code->vm, uid))
        return GiveUpOnCache;
    AccessCaseType type;
    switch ((int)kind) {
    case AccessType_GetById: case AccessType_GetByIdWithThis: type = AccessCase_ProxyObjectLoad; break;
    case AccessType_GetByVal: case AccessType_GetByValWithThis: type = AccessCase_IndexedProxyObjectLoad; break;
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: type = AccessCase_ProxyObjectStore; break;
    case AccessType_PutByValStrict: case AccessType_PutByValSloppy: type = AccessCase_IndexedProxyObjectStore; break;
    case AccessType_InById: type = AccessCase_ProxyObjectIn; break;
    case AccessType_InByVal: type = AccessCase_IndexedProxyObjectIn; break;
    default: return GiveUpOnCache;
    }
    if (!PropertyInlineCache_hasConstantIdentifier(kind))
        name = (CacheableIdentifier){ 0 };
    else if (!CacheableIdentifier_cell(name)) {
        if (!uid || JSAtom_isSymbol(code->vm, uid))
            return GiveUpOnCache;
        name = CacheableIdentifier_fromCell(JSAtom_toJSString(ctx, uid));
        if (!CacheableIdentifier_cell(name))
            return GiveUpOnCache;
    }
    return add(ctx, code, cache, name, byName(type, name), kind != AccessType_PutByIdSloppy && kind != AccessType_PutByValSloppy, result);
}

static AccessCase *lengthCase(JSCell *cell)
{
    CacheableIdentifier length = CacheableIdentifier_fromAtom(JS_ATOM_length);
    if (cell->type == ArrayType || cell->type == DerivedArrayType)
        return byName(AccessCase_ArrayLength, length);
    if (cell->type == StringType)
        return byName(AccessCase_StringLength, length);
    if (cell->type == DirectArgumentsType && !((DirectArguments *)cell)->mappedArguments)
        return byName(AccessCase_DirectArgumentsLength, length);
    if (cell->type == ScopedArgumentsType && !((ScopedArguments *)cell)->overrodeThings)
        return byName(AccessCase_ScopedArgumentsLength, length);
    return NULL;
}
static bool lengthInline(CodeBlock *code, PropertyInlineCache *cache, JSCell *cell, const PropertySlot *slot)
{
    if (cache->cacheType != CacheType_Unset)
        return false;
    if (cell->type == StringType ? !InlineAccess_isCacheableStringLength(cache) || !InlineAccess_generateStringLength(cache)
                                 : (cell->type != ArrayType && cell->type != DerivedArrayType) || slot->slotBase != objectOf(cell) || !InlineAccess_isCacheableArrayLength(cache, objectOf(cell))
                || !InlineAccess_generateArrayLength(cache, objectOf(cell)))
        return false;
    repatchSlowPathCallToOptimize(code, cache);
    cache->cacheType = cell->type == StringType ? CacheType_StringLength : CacheType_ArrayLength;
    return true;
}

static InlineCacheAction tryCacheGetByLocked(JSGlobalObject *ctx, CodeBlock *code, JSValue base, CacheableIdentifier name, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isKey, AccessGenerationResult *result)
{
    VM *vm = code->vm;
    if (Options.forceICFailure || !JSValue_isCell(base))
        return GiveUpOnCache;
    JSCell *cell = JSValue_asCell(base);
    if (cell->type == ProxyObjectType)
        return cacheProxy(ctx, code, cache, kind, name, result);
    JSAtom uid = CacheableIdentifier_uid(name);
    const bool isPrivate = isPrivateKind(kind), isUnset = slot->propertyType == PropertySlot_Unset, custom = isCustom(slot);
    AccessCase *newCase = NULL;
    if (uid == JS_ATOM_length) {
        if (lengthInline(code, cache, cell, slot))
            return RetryCacheLater;
        newCase = lengthCase(cell);
    }
    if (!newCase && uid == JS_ATOM_lastIndex && cell->type == RegExpObjectType)
        newCase = byName(AccessCase_RegExpLastIndexLoad, CacheableIdentifier_fromAtom(JS_ATOM_lastIndex));
    if (!JSAtom_isSymbol(vm, uid) && cell->type == ModuleNamespaceObjectType && slot->propertyType == PropertySlot_ModuleNamespace) {
        newCase = byName(AccessCase_ModuleNamespaceLoad, name);
        newCase->moduleNamespaceObject = objectOf(cell), newCase->moduleEnvironment = slot->moduleEnvironment, newCase->scopeOffset = slot->moduleScopeOffset;
    }
    if (!newCase) {
        if (!slot->isCacheable && !isUnset)
            return GiveUpOnCache;
        Structure *structure = JSCell_structure(cell);
        InlineCacheAction action = actionForCell(vm, cell, isPrivate);
        if (action != AttemptToCache)
            return action;
        const bool isOwn = !isUnset && slot->slotBase == objectOf(cell);
        if (cache->cacheType == CacheType_Unset && slot->isCacheable && slot->propertyType == PropertySlot_Value && isOwn && !slot->watchpointSet && !needImpurePropertyWatchpoint(structure)
            && InlineAccess_generateSelfPropertyAccess(cache, structure, slot->cachedOffset)) {
            Structure_ensurePropertyReplacementWatchpointSet(vm, structure, slot->cachedOffset);
            repatchSlowPathCallToOptimize(code, cache);
            initSelf(code, cache, CacheType_GetByIdSelf, structure, slot->cachedOffset);
            return RetryCacheLater;
        }
        ObjectPropertyConditionSet *conditionSet = NULL;
        PolyProtoAccessChain *chain = NULL;
        PropertyOffset offset = isUnset || custom ? invalidOffset : slot->cachedOffset;
        PrototypeChainCachingStatus ignored;
        if (custom && isOwn && !prepareChainForCaching(vm, ctx, cell, uid, slot->slotBase, &ignored))
            return GiveUpOnCache;
        if (!isOwn) {
            if (prohibitsPropertyCaching(structure))
                return GiveUpOnCache;
            if (Structure_isDictionary(structure)) {
                if (!Structure_canFlattenForCaching(structure))
                    return GiveUpOnCache;
                Structure_flattenDictionaryStructure(vm, structure, objectOf(cell));
                return RetryCacheLater;
            }
            if (isUnset && Structure_typeInfo(structure).flags & GetOwnPropertySlotIsImpureForPropertyAbsence)
                return GiveUpOnCache;
            if (kind != AccessType_GetByIdDirect && !isPrivate) {
                action = chainFor(code, ctx, cell, structure, uid, isUnset ? NULL : slot->slotBase, isUnset ? ChainFor_Miss : custom ? ChainFor_Custom : ChainFor_Hit, slot->attributes, true, &conditionSet, &chain);
                if (action != AttemptToCache)
                    return action;
                if (conditionSet && !isUnset && !custom && ObjectPropertyConditionSet_slotBaseCondition(conditionSet)->offset != offset)
                    abort();
            }
        }
        if (custom && Structure_isDictionary(JSCell_structure((const JSCell *)slot->slotBase)) && slot->cachedOffset == invalidOffset) {
            ObjectPropertyConditionSet_deref(conditionSet);
            free(chain);
            return GiveUpOnCache;
        }
        JSFunction *getter = NULL;
        if (slot->propertyType == PropertySlot_Getter) {
            JSObject *function = ((const GetterSetter *)JSValue_asCell(slot->value))->getter;
            getter = function && function->cell.type == JSFunctionType ? (JSFunction *)function : NULL;
        }
        AccessCaseType type = isUnset ? AccessCase_Miss : slot->propertyType == PropertySlot_Value ? AccessCase_Load : slot->propertyType == PropertySlot_Getter ? AccessCase_Getter
            : slot->propertyType == PropertySlot_CustomAccessor ? AccessCase_CustomAccessorGetter : AccessCase_CustomValueGetter;
        if (isPrivate && (isUnset || conditionSet))
            abort();
        if (getter && InlineCacheCompiler_canEmitIntrinsicGetter(cache, getter, structure))
            type = AccessCase_IntrinsicGetter;
        else if (isPrivate)
            type = AccessCase_Load;
        newCase = AccessCase_create(type, name, type == AccessCase_IntrinsicGetter ? slot->cachedOffset : offset, structure, conditionSet, chain);
        newCase->additionalSet = type == AccessCase_IntrinsicGetter ? NULL : slot->watchpointSet;
        if (type == AccessCase_IntrinsicGetter)
            newCase->intrinsicFunction = getter;
        else if (custom)
            newCase->customAccessor = slot->customGetter, newCase->holder = isOwn ? NULL : slot->slotBase;
    }
    if (isKey && !convertToKey(newCase, uid)) {
        AccessCase_deref(newCase);
        return GiveUpOnCache;
    }
    return add(ctx, code, cache, isKey ? (CacheableIdentifier){ 0 } : name, newCase, true, result);
}
void repatchGetBy(JSGlobalObject *ctx, CodeBlock *code, JSValue base, CacheableIdentifier identifier, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isNonStringPrimitiveKey)
{
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCacheGetByLocked(ctx, code, base, identifier, slot, cache, kind, isNonStringPrimitiveKey, &result);
    unlock(code);
    follow(code, cache, settle(code, cache, action, result), kind);
}

static void repatchBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind)
{
    Lock_lock(&code->lock);
    repatchSlowPathCall(code, cache, slowOperations[kind].optimize);
    PropertyInlineCache_resetStubAsJumpInAccess(code, cache);
    repatchSlowPathCall(code, cache, slowOperations[kind].gaveUp);
    Lock_unlock(&code->lock);
}
void repatchGetBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind) { repatchBySlowPathCall(code, cache, kind); }
void repatchPutBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind) { repatchBySlowPathCall(code, cache, kind); }
void repatchInBySlowPathCall(CodeBlock *code, PropertyInlineCache *cache, AccessType kind) { repatchBySlowPathCall(code, cache, kind); }

static bool isOrdinaryPut(AccessType kind) { return kind == AccessType_PutByIdStrict || kind == AccessType_PutByIdSloppy || kind == AccessType_PutByValStrict || kind == AccessType_PutByValSloppy; }
static bool isStrictPut(AccessType kind) { return kind != AccessType_PutByIdSloppy && kind != AccessType_PutByValSloppy && kind != AccessType_PutByIdDirectSloppy && kind != AccessType_PutByValDirectSloppy; }

/// The place still holds what the slot found: a custom property that can be written, with a place or in the table of the class.
static bool isStillCustom(Structure *holder, JSAtom uid)
{
    uint32_t attributes = 0;
    if (Structure_getConcurrently(holder, uid, &attributes) == invalidOffset)
        return Structure_hasNonReifiedStaticProperty(holder, uid);
    return attributes & (CustomAccessor | CustomValue) && !(attributes & ReadOnly);
}
static bool isStillSetter(Structure *oldStructure, JSAtom uid, PropertyOffset offset)
{
    uint32_t attributes = 0;
    return Structure_getConcurrently(oldStructure, uid, &attributes) == offset && (attributes & Accessor);
}

static InlineCacheAction tryCachePutByLocked(JSGlobalObject *ctx, CodeBlock *code, JSValue base, Structure *oldStructure, CacheableIdentifier name, const PutPropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isKey, AccessGenerationResult *result)
{
    VM *vm = code->vm;
    if (Options.forceICFailure || !JSValue_isCell(base))
        return GiveUpOnCache;
    JSCell *cell = JSValue_asCell(base);
    if (cell->type == ProxyObjectType)
        return cacheProxy(ctx, code, cache, kind, name, result);
    JSAtom uid = CacheableIdentifier_uid(name);
    AccessCase *newCase = NULL;
    if (uid == JS_ATOM_length && cell->type == ArrayType)
        newCase = byName(AccessCase_ArrayLengthStore, name);
    else if (uid == JS_ATOM_lastIndex && cell->type == RegExpObjectType)
        newCase = byName(AccessCase_RegExpLastIndexStore, name);
    const bool isOwn = slot->base == objectOf(cell), custom = slot->type == PutPropertySlot_CustomValue || slot->type == PutPropertySlot_CustomAccessor;
    if (!newCase && (slot->type == PutPropertySlot_Uncachable || oldStructure->typeInfoBlob & CopyOnWrite || !Structure_propertyAccessesAreCacheable(oldStructure)))
        return GiveUpOnCache;
    ObjectPropertyConditionSet *conditionSet = NULL;
    PolyProtoAccessChain *chain = NULL;
    InlineCacheAction action;
    if (!newCase && isOwn && slot->type == PutPropertySlot_ExistingProperty) {
        if (JSCell_structure(cell) != oldStructure)
            abort();
        Structure_firePropertyReplacementWatchpointSet(vm, oldStructure, slot->offset, "Did cache property replacement");
        if (cache->cacheType == CacheType_Unset && InlineAccess_canGenerateSelfPropertyReplace(cache, slot->offset) && !needImpurePropertyWatchpoint(oldStructure)
            && InlineAccess_generateSelfPropertyReplace(cache, oldStructure, slot->offset)) {
            repatchSlowPathCallToOptimize(code, cache);
            initSelf(code, cache, CacheType_PutByIdReplace, oldStructure, slot->offset);
            return RetryCacheLater;
        }
        newCase = AccessCase_createReplace(name, slot->offset, oldStructure, false);
    } else if (!newCase && isOwn && slot->type == PutPropertySlot_NewProperty) {
        if (!Structure_isObject(oldStructure) || Structure_hasAnyOfBitFieldFlags(oldStructure, Structure_mayBePrototype))
            return GiveUpOnCache;
        if (Structure_isDictionary(oldStructure))
            return RetryCacheLater;
        PropertyOffset offset;
        Structure *newStructure = Structure_addPropertyTransitionToExistingStructureConcurrently(oldStructure, uid, 0, &offset);
        if (!newStructure || !Structure_propertyAccessesAreCacheable(newStructure) || JSCell_structure(cell) != newStructure)
            return GiveUpOnCache;
        if (isOrdinaryPut(kind)) {
            action = chainFor(code, ctx, cell, newStructure, uid, NULL, ChainFor_SetterMiss, 0, false, &conditionSet, &chain);
            if (action != AttemptToCache)
                return action;
        } else if ((kind == AccessType_DefinePrivateNameById || kind == AccessType_DefinePrivateNameByVal) && !Structure_isStructureExtensible(oldStructure))
            return RetryCacheLater;
        newCase = AccessCase_createTransition(name, offset, oldStructure, newStructure, conditionSet, chain, cache);
    } else if (!newCase && custom) {
        PrototypeChainCachingStatus status;
        if (!prepareChainForCaching(vm, ctx, cell, uid, slot->base, &status))
            return GiveUpOnCache;
        if (slot->offset == invalidOffset && Structure_isDictionary(JSCell_structure((const JSCell *)slot->base)))
            return GiveUpOnCache;
        if (!isStillCustom(isOwn ? oldStructure : JSCell_structure((const JSCell *)slot->base), uid))
            return GiveUpOnCache;
        if (!isOwn && (action = chainFor(code, ctx, cell, oldStructure, uid, slot->base, ChainFor_Custom, 0, false, &conditionSet, &chain)) != AttemptToCache)
            return action;
        newCase = AccessCase_create(slot->type == PutPropertySlot_CustomAccessor ? AccessCase_CustomAccessorSetter : AccessCase_CustomValueSetter, name, invalidOffset, oldStructure, conditionSet, chain);
        newCase->customAccessor = slot->customSetter, newCase->holder = isOwn ? NULL : slot->base;
    } else if (!newCase && slot->type == PutPropertySlot_Setter) {
        PropertyOffset offset = slot->offset;
        if (!isOwn) {
            action = chainFor(code, ctx, cell, oldStructure, uid, slot->base, ChainFor_Hit, 0, true, &conditionSet, &chain);
            if (action != AttemptToCache)
                return action;
            uint32_t attributes = 0;
            if (chain) {
                offset = Structure_get(vm, PolyProtoAccessChain_slotBaseStructure(chain, JSCell_structure(cell)), uid, &attributes);
                if (offset == invalidOffset || !(attributes & Accessor)) {
                    free(chain);
                    return RetryCacheLater;
                }
            } else {
                const ObjectPropertyCondition *holder = ObjectPropertyConditionSet_slotBaseCondition(conditionSet);
                offset = holder->offset;
                if (!(holder->attributes & Accessor)) {
                    ObjectPropertyConditionSet_deref(conditionSet);
                    return GiveUpOnCache;
                }
            }
        } else if (!isStillSetter(oldStructure, uid, offset))
            return GiveUpOnCache;
        newCase = AccessCase_create(AccessCase_Setter, name, offset, oldStructure, conditionSet, chain);
    }
    if (isKey && (!newCase || !convertToKey(newCase, uid))) {
        AccessCase_deref(newCase);
        return GiveUpOnCache;
    }
    return add(ctx, code, cache, isKey ? (CacheableIdentifier){ 0 } : name, newCase, slot->isStrictMode, result);
}
void repatchPutBy(JSGlobalObject *ctx, CodeBlock *code, JSValue base, Structure *oldStructure, CacheableIdentifier identifier, const PutPropertySlot *slot, PropertyInlineCache *cache, AccessType kind, bool isNonStringPrimitiveKey)
{
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCachePutByLocked(ctx, code, base, oldStructure, identifier, slot, cache, kind, isNonStringPrimitiveKey, &result);
    unlock(code);
    follow(code, cache, settle(code, cache, action, result), kind);
}

static InlineCacheAction tryCacheDeleteByLocked(JSGlobalObject *ctx, CodeBlock *code, const DeletePropertySlot *slot, JSValue base, Structure *oldStructure, CacheableIdentifier name, PropertyInlineCache *cache, bool isStrict, AccessGenerationResult *result)
{
    if (Options.forceICFailure || !JSValue_isCell(base) || !isObjectCell(JSValue_asCell(base)) || !Structure_propertyAccessesAreCacheable(oldStructure) || isProxyStructure(oldStructure) || !slot->isCacheable)
        return GiveUpOnCache;
    Structure *now = JSCell_structure(JSValue_asCell(base));
    if (Structure_isDictionary(now)) {
        if (Structure_hasAnyOfBitFieldFlags(now, Structure_hasBeenFlattenedBefore))
            return GiveUpOnCache;
        Structure_flattenDictionaryStructure(code->vm, now, objectOf(JSValue_asCell(base)));
        return RetryCacheLater;
    }
    if (Structure_isDictionary(oldStructure))
        return RetryCacheLater;
    AccessCase *newCase;
    if (slot->type == DeletePropertySlot_DeleteHit) {
        PropertyOffset offset = invalidOffset;
        Structure *newStructure = Structure_removePropertyTransitionFromExistingStructureConcurrently(oldStructure, CacheableIdentifier_uid(name), &offset);
        if (!newStructure)
            return RetryCacheLater;
        if (!Structure_propertyAccessesAreCacheable(newStructure) || Structure_isDictionary(newStructure) || Structure_hasAnyOfBitFieldFlags(oldStructure, Structure_mayBePrototype))
            return GiveUpOnCache;
        newCase = AccessCase_createDelete(name, offset, oldStructure, newStructure);
    } else if (slot->type == DeletePropertySlot_Nonconfigurable) {
        if (isStrict || Structure_hasAnyOfBitFieldFlags(oldStructure, Structure_mayBePrototype))
            return GiveUpOnCache;
        newCase = AccessCase_create(AccessCase_DeleteNonConfigurable, name, invalidOffset, oldStructure, NULL, NULL);
    } else
        newCase = AccessCase_create(AccessCase_DeleteMiss, name, invalidOffset, oldStructure, NULL, NULL);
    return add(ctx, code, cache, name, newCase, isStrict, result);
}
static bool isStrictDelete(AccessType kind) { return kind == AccessType_DeleteByIdStrict || kind == AccessType_DeleteByValStrict; }
void repatchDeleteBy(JSGlobalObject *ctx, CodeBlock *code, const DeletePropertySlot *slot, JSValue base, Structure *oldStructure, CacheableIdentifier identifier, PropertyInlineCache *cache, AccessType kind)
{
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCacheDeleteByLocked(ctx, code, slot, base, oldStructure, identifier, cache, isStrictDelete(kind), &result);
    unlock(code);
    if (settle(code, cache, action, result) == GiveUpOnCache)
        follow(code, cache, GiveUpOnCache, kind);
}

static InlineCacheAction tryCacheInByLocked(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier name, bool wasFound, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind, AccessGenerationResult *result)
{
    VM *vm = code->vm;
    if (Options.forceICFailure)
        return GiveUpOnCache;
    Structure *structure = JSCell_structure(&base->cell);
    JSAtom uid = CacheableIdentifier_uid(name);
    const bool isPrivate = isPrivateKind(kind);
    ObjectPropertyConditionSet *conditionSet = NULL;
    PolyProtoAccessChain *chain = NULL;
    InlineCacheAction action = AttemptToCache;
    if (base->cell.type == ProxyObjectType)
        return cacheProxy(ctx, code, cache, kind, name, result);
    if (wasFound) {
        if ((!isPrivate && !Structure_propertyAccessesAreCacheable(structure)) || !slot->isCacheable)
            return GiveUpOnCache;
        action = actionForCell(vm, &base->cell, isPrivate);
        if (action != AttemptToCache)
            return action;
        if (cache->cacheType == CacheType_Unset && slot->propertyType == PropertySlot_Value && slot->slotBase == base && !slot->watchpointSet && !needImpurePropertyWatchpoint(structure)
            && InlineAccess_generateSelfInAccess(cache, structure)) {
            Structure_ensurePropertyReplacementWatchpointSet(vm, structure, slot->cachedOffset);
            repatchSlowPathCallToOptimize(code, cache);
            initSelf(code, cache, CacheType_InByIdSelf, structure, slot->cachedOffset);
            return RetryCacheLater;
        }
        if (slot->slotBase != base)
            action = chainFor(code, ctx, &base->cell, structure, uid, slot->slotBase, ChainFor_Hit, 0, true, &conditionSet, &chain);
    } else if (isPrivate) {
        if (Structure_isDictionary(structure)) {
            if (!Structure_canFlattenForCaching(structure))
                return GiveUpOnCache;
            Structure_flattenDictionaryStructure(vm, structure, base);
            return RetryCacheLater;
        }
    } else {
        if (!Structure_propertyAccessesAreCacheable(structure) || !Structure_propertyAccessesAreCacheableForAbsence(structure))
            return GiveUpOnCache;
        action = chainFor(code, ctx, &base->cell, structure, uid, NULL, ChainFor_Miss, 0, false, &conditionSet, &chain);
    }
    if (action != AttemptToCache)
        return action;
    AccessCase *newCase = AccessCase_create(wasFound ? AccessCase_InHit : AccessCase_InMiss, name, wasFound ? slot->cachedOffset : invalidOffset, structure, conditionSet, chain);
    return add(ctx, code, cache, name, newCase, true, result);
}
void repatchInBy(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier identifier, bool wasFound, const PropertySlot *slot, PropertyInlineCache *cache, AccessType kind)
{
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCacheInByLocked(ctx, code, base, identifier, wasFound, slot, cache, kind, &result);
    unlock(code);
    follow(code, cache, settle(code, cache, action, result), kind);
}

typedef enum BrandUse { Brand_Has, Brand_HasNot, Brand_Check, Brand_Set } BrandUse;
static InlineCacheAction tryCacheBrandLocked(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, Structure *oldStructure, CacheableIdentifier brand, BrandUse use, PropertyInlineCache *cache, AccessGenerationResult *result)
{
    if (Options.forceICFailure)
        return GiveUpOnCache;
    if (use == Brand_Set && (Structure_isDictionary(oldStructure) || !Structure_isStructureExtensible(oldStructure)))
        return RetryCacheLater;
    Structure *structure = JSCell_structure(&base->cell);
    InlineCacheAction action = actionForCell(code->vm, &base->cell, false);
    if (action != AttemptToCache)
        return action;
    AccessCase *newCase;
    if (use == Brand_Set) {
        Structure *newStructure = Structure_setBrandTransitionFromExistingStructureConcurrently(oldStructure, CacheableIdentifier_uid(brand));
        if (!newStructure)
            return RetryCacheLater;
        if (Structure_isDictionary(newStructure) || structure != newStructure)
            return GiveUpOnCache;
        newCase = AccessCase_createSetPrivateBrand(brand, oldStructure, newStructure);
    } else
        newCase = use == Brand_Check ? AccessCase_createCheckPrivateBrand(brand, structure) : AccessCase_create(use == Brand_Has ? AccessCase_InHit : AccessCase_InMiss, brand, invalidOffset, structure, NULL, NULL);
    return add(ctx, code, cache, brand, newCase, true, result);
}
static void repatchBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, Structure *oldStructure, CacheableIdentifier brand, BrandUse use, PropertyInlineCache *cache, AccessType kind)
{
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCacheBrandLocked(ctx, code, base, oldStructure, brand, use, cache, &result);
    unlock(code);
    if (settle(code, cache, action, result) == GiveUpOnCache)
        follow(code, cache, GiveUpOnCache, kind);
}
void repatchHasPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier brand, bool wasFound, PropertyInlineCache *cache) { repatchBrand(ctx, code, base, NULL, brand, wasFound ? Brand_Has : Brand_HasNot, cache, AccessType_HasPrivateBrand); }
void repatchCheckPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, CacheableIdentifier brand, PropertyInlineCache *cache) { repatchBrand(ctx, code, base, NULL, brand, Brand_Check, cache, AccessType_CheckPrivateBrand); }
void repatchSetPrivateBrand(JSGlobalObject *ctx, CodeBlock *code, JSObject *base, Structure *oldStructure, CacheableIdentifier brand, PropertyInlineCache *cache) { repatchBrand(ctx, code, base, oldStructure, brand, Brand_Set, cache, AccessType_SetPrivateBrand); }

static InlineCacheAction tryCacheInstanceOfLocked(JSGlobalObject *ctx, CodeBlock *code, JSCell *value, JSValue prototypeValue, PropertyInlineCache *cache, bool wasFound, AccessGenerationResult *result)
{
    VM *vm = code->vm;
    if (Options.forceICFailure)
        return GiveUpOnCache;
    Structure *structure = JSCell_structure(value);
    JSObject *prototype = JSValue_isCell(prototypeValue) && isObjectCell(JSValue_asCell(prototypeValue)) ? objectOf(JSValue_asCell(prototypeValue)) : NULL;
    AccessCase *newCase = NULL;
    if (prototype && !isObjectCell(value))
        newCase = AccessCase_create(AccessCase_InstanceOfMiss, (CacheableIdentifier){ 0 }, invalidOffset, structure, NULL, NULL);
    else if (prototype && Structure_prototypeQueriesAreCacheable(structure)) {
        PrototypeChainCachingStatus ignored;
        prepareChainForCaching(vm, ctx, value, 0, wasFound ? prototype : NULL, &ignored);
        ObjectPropertyConditionSet *conditionSet = generateConditionsForInstanceOf(vm, &code->cell, ctx, structure, prototype, wasFound);
        if (ObjectPropertyConditionSet_isValid(conditionSet))
            newCase = AccessCase_create(wasFound ? AccessCase_InstanceOfHit : AccessCase_InstanceOfMiss, (CacheableIdentifier){ 0 }, invalidOffset, structure, conditionSet, NULL);
    }
    if (newCase)
        newCase->prototype = prototype;
    else
        newCase = byKey(AccessCase_InstanceOfMegamorphic);
    return add(ctx, code, cache, (CacheableIdentifier){ 0 }, newCase, true, result);
}
void repatchInstanceOf(JSGlobalObject *ctx, CodeBlock *code, JSValue value, JSValue prototype, PropertyInlineCache *cache, bool wasFound)
{
    if (!JSValue_isCell(value))
        abort();
    AccessGenerationResult result = { 0 };
    lock(code);
    InlineCacheAction action = tryCacheInstanceOfLocked(ctx, code, JSValue_asCell(value), prototype, cache, wasFound, &result);
    unlock(code);
    action = settle(code, cache, action, result);
    follow(code, cache, action == PromoteToMegamorphic ? GiveUpOnCache : action, AccessType_InstanceOf);
}

/// What is asked of an element; the order in which the cases of one kind of typed array stand.
typedef enum ElementUse { Element_Load, Element_Store, Element_In } ElementUse;
_Static_assert(AccessCase_IndexedTypedArrayInt8Store == AccessCase_IndexedTypedArrayInt8Load + Element_Store && AccessCase_IndexedTypedArrayInt8In == AccessCase_IndexedTypedArrayInt8Load + Element_In
    && AccessCase_IndexedResizableTypedArrayInt8Load == AccessCase_IndexedTypedArrayInt8Load + 3 && AccessCase_IndexedResizableTypedArrayInt8In == AccessCase_IndexedResizableTypedArrayInt8Load + Element_In, "order");
enum { noElementCase = numberOfAccessCaseTypes };
static AccessCaseType typedArrayCase(const JSCell *cell, ElementUse use)
{
    unsigned step = use + ((((const JSArrayBufferView *)(const void *)cell)->mode & isResizableOrGrowableSharedMode) ? 3 : 0);
    switch (cell->type) {
#define LOKMA_ONE(name) case name##ArrayType: return name##ArrayType == Float16ArrayType && !MacroAssembler_supportsFloat16() ? noElementCase : (AccessCaseType)(AccessCase_IndexedTypedArray##name##Load + step);
    FOR_EACH_IC_TYPED_ARRAY(LOKMA_ONE)
#undef LOKMA_ONE
    case BigInt64ArrayType: case BigUint64ArrayType: return noElementCase;
    default: abort();
    }
}
static bool isTypedView(const JSCell *cell) { return cell->type >= FirstTypedArrayType && cell->type <= LastTypedArrayTypeExcludingDataView; }
static AccessCaseType shapeCase(uint8_t indexingMode, AccessCaseType int32Case, AccessCaseType doubleCase, AccessCaseType contiguousCase, AccessCaseType storageCase)
{
    switch (indexingMode & IndexingShapeMask) {
    case Int32Shape: return int32Case;
    case DoubleShape: return doubleCase;
    case ContiguousShape: return contiguousCase;
    case ArrayStorageShape: return storageCase;
    default: return noElementCase;
    }
}

/// An object without elements: nobody in front of it has one either, and nobody answers by itself.
static AccessCase *noIndexingCase(JSGlobalObject *ctx, CodeBlock *code, JSCell *cell, AccessCaseType type)
{
    if (!isObjectCell(cell))
        return NULL;
    Structure *head = JSCell_structure(cell);
    if (head->typeInfoBlob & MayHaveIndexedAccessors || (head->realm && WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(head->realm)->havingABadTimeWatchpointSet))
        || Structure_typeInfo(head).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero)
        return NULL;
    PrototypeChainCachingStatus status;
    if (!prepareChainForCaching(code->vm, ctx, cell, 0, NULL, &status) || status.usesPolyProto)
        return NULL;
    head = JSCell_structure(cell);
    ObjectPropertyConditionSet *conditionSet = generateConditionsForIndexedMiss(code->vm, &code->cell, ctx, head);
    return ObjectPropertyConditionSet_isValid(conditionSet) ? AccessCase_create(type, (CacheableIdentifier){ 0 }, invalidOffset, head, conditionSet, NULL) : NULL;
}

static InlineCacheAction tryCacheElementLocked(JSGlobalObject *ctx, CodeBlock *code, JSCell *cell, ElementUse use, PropertyInlineCache *cache, AccessType kind, AccessGenerationResult *result)
{
    const bool isStore = use == Element_Store, isLoad = use == Element_Load;
    uint8_t mode = cell->indexingTypeAndMisc;
    AccessCaseType type;
    AccessCase *newCase = NULL;
    if (!isStore && cell->type == DirectArgumentsType)
        type = isLoad ? AccessCase_IndexedDirectArgumentsLoad : AccessCase_IndexedDirectArgumentsInHit;
    else if (!isStore && cell->type == ScopedArgumentsType)
        type = isLoad ? AccessCase_IndexedScopedArgumentsLoad : AccessCase_IndexedScopedArgumentsInHit;
    else if (!isStore && cell->type == StringType)
        type = isLoad ? AccessCase_IndexedStringLoad : AccessCase_IndexedStringInHit;
    else if (cell->type == ProxyObjectType)
        return cacheProxy(ctx, code, cache, kind, (CacheableIdentifier){ 0 }, result);
    else if (isTypedView(cell))
        type = typedArrayCase(cell, use);
    else if (isStore)
        type = shapeCase(mode, AccessCase_IndexedInt32Store, AccessCase_IndexedDoubleStore, AccessCase_IndexedContiguousStore, AccessCase_IndexedArrayStorageStore);
    else if (!(mode & IndexingShapeMask)) {
        type = isLoad ? AccessCase_IndexedNoIndexingMiss : AccessCase_IndexedNoIndexingInMiss;
        if (!(newCase = noIndexingCase(ctx, code, cell, type)))
            return GiveUpOnCache;
    } else if (isLoad)
        type = shapeCase(mode, AccessCase_IndexedInt32Load, AccessCase_IndexedDoubleLoad, AccessCase_IndexedContiguousLoad, AccessCase_IndexedArrayStorageLoad);
    else
        type = shapeCase(mode, AccessCase_IndexedInt32InHit, AccessCase_IndexedDoubleInHit, AccessCase_IndexedContiguousInHit, AccessCase_IndexedArrayStorageInHit);
    if (type == noElementCase)
        return GiveUpOnCache;
    return add(ctx, code, cache, (CacheableIdentifier){ 0 }, newCase ? newCase : byKey(type), !isStore || isStrictPut(kind), result);
}
static void repatchElement(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, ElementUse use, PropertyInlineCache *cache, AccessType kind)
{
    InlineCacheAction action = GiveUpOnCache;
    AccessGenerationResult result = { 0 };
    if (JSValue_isCell(base) && !Options.forceICFailure) {
        action = RetryCacheLater;
        if (JSValue_isInt32(index)) {
            lock(code);
            action = tryCacheElementLocked(ctx, code, JSValue_asCell(base), use, cache, kind, &result);
            unlock(code);
        }
    }
    follow(code, cache, settle(code, cache, action, result), kind);
}
void repatchArrayGetByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind) { repatchElement(ctx, code, base, index, Element_Load, cache, kind); }
void repatchArrayPutByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind) { repatchElement(ctx, code, base, index, Element_Store, cache, kind); }
void repatchArrayInByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind) { repatchElement(ctx, code, base, index, Element_In, cache, kind); }

void repatchArrayDeleteByVal(JSGlobalObject *ctx, CodeBlock *code, JSValue base, JSValue index, PropertyInlineCache *cache, AccessType kind)
{
    if (Options.forceICFailure) {
        follow(code, cache, GiveUpOnCache, kind);
        return;
    }
    JSCell *cell = JSValue_asCell(base);
    if (!JSValue_isInt32(index) || (cell->type != FinalObjectType && cell->type != ArrayType) || cell->indexingTypeAndMisc & CopyOnWrite)
        return;
    AccessCaseType type = shapeCase(cell->indexingTypeAndMisc, AccessCase_IndexedInt32Delete, AccessCase_IndexedDoubleDelete, AccessCase_IndexedContiguousDelete, noElementCase);
    if (type == noElementCase)
        return;
    AccessGenerationResult result = { 0 };
    lock(code);
    add(ctx, code, cache, (CacheableIdentifier){ 0 }, byKey(type), isStrictDelete(kind), &result);
    unlock(code);
    if (settle(code, cache, AttemptToCache, result) == GiveUpOnCache)
        follow(code, cache, GiveUpOnCache, kind);
}
