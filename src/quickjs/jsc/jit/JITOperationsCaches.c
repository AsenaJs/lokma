/// The operations behind the inline caches (part C1 of borders/operations.tsv), after jit/JITOperations.cpp of JavaScriptCore (two-clause BSD): Optimize looks, asks the cache whether it wants to
/// learn, and hands it what the lookup found; GaveUp does the work alone; Megamorphic fills the cache that the whole VM shares, and gives the place up when that cannot help it.
/// MegamorphicGeneric is the same without a place. The work itself is done by the functions of ElementsForCode.h and PropertiesForCode.h, as in JITOperationsAccess.c.
///
/// Between a lookup and its repatch function no script runs: a getter is called behind it. The structure in front of a write is asked in front of the write.
/// Compiled with frame pointers: the prologue takes the frame that called from __builtin_frame_address(1).
#include "InlineCacheInternals.h"
#include "../runtime/Births.h"
#include "../runtime/InstanceOf.h"
#include "../runtime/MegamorphicCache.h"
#include "ElementsForCode.h"
#include "JSGlobalObjectWatch.h"
#include "JSString.h"
#include "code_block.h"
#include "executable.h"
#include "operations.h"
#include "profile.h"

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    CallFrame *callFrame = JIT_OPERATION_PROLOGUE(vm)
/// ICSlowPathCallFrameTracer.
#define IC_PROLOGUE() \
    JSGlobalObject *ctx = cache->globalObject; \
    PROLOGUE(); \
    callFrame->callSiteIndex = cache->callSiteIndex
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define RETURN_VALUE(x) \
    do { \
        JSValue operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define RETURN_WORD(x) \
    do { \
        bool operationAnswer = (x); \
        OPERATION_RETURN(vm, !HAS_EXCEPTION() && operationAnswer); \
    } while (0)
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(__VA_ARGS__)
#define VOID_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(__VA_ARGS__)

typedef PropertyInlineCache Cache;

static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType; }
static bool isText(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == StringType; }
static bool isSymbol(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == SymbolType; }
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static Structure *structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static Structure *structureOrNull(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty ? JSCell_structure(JSValue_asCell(v)) : NULL; }
static JSValue booleanValue(bool b) { return b ? ValueTrue : ValueFalse; }
static JSValue objectOf(JSGlobalObject *ctx, JSValue v) { return isObject(v) ? v : JSValue_toObject(ctx, v); }
static bool threw(VM *vm) { return VM_fields(vm)->exception; }

/// isCacheableIdentifierCell and getCacheableIdentifier: a symbol, or a text whose letters are a name already. 0: none.
static JSAtom cacheableName(JSValue subscript)
{
    if (isSymbol(subscript))
        return Symbol_uid(subscript);
    if (!isText(subscript))
        return 0;
    const StringImpl *impl = JSString_tryGetValueImpl((const JSString *)(const void *)JSValue_asCell(subscript));
    return impl && StringImpl_isAtom(impl) ? impl->atom : 0;
}
/// What a subscript is for a cache: a name that is no index, or undefined, null, true and false. Empty: neither.
static CacheableIdentifier identifierOf(VM *vm, JSValue subscript, bool *isNonStringPrimitiveKey)
{
    *isNonStringPrimitiveKey = false;
    JSAtom name = cacheableName(subscript);
    uint32_t index;
    if (name)
        return isSymbol(subscript) || !JSAtom_parseIndex(vm, name, &index) ? CacheableIdentifier_fromCell(JSValue_asCell(subscript)) : (CacheableIdentifier){ 0 };
    CacheableIdentifier identifier = nonStringPrimitiveKeyForSubscript(subscript);
    *isNonStringPrimitiveKey = !CacheableIdentifier_isEmpty(identifier);
    return identifier;
}

/// JSValue::getPropertySlot: a lookup in a base of any kind that runs no getter. False with an exception: undefined, null, or a trap that threw.
static bool getPropertySlot(JSGlobalObject *ctx, VM *vm, JSValue base, JSAtom uid, JSValue thisValue, PropertySlot *slot)
{
    PropertySlot_init(slot);
    slot->thisValue = thisValue;
    JSObject *o;
    if (isObject(base))
        o = asObject(base);
    else if (JSValue_isUndefinedOrNull(base)) {
        JSGlobalObject_throwNotAnObject(ctx, base, uid);
        return false;
    } else {
        if (isText(base)) {
            JSString *s = (JSString *)(void *)JSValue_asCell(base);
            uint32_t length = JSString_length(s), index;
            bool isIndex = JSAtom_parseIndex(vm, uid, &index);
            if (uid == JS_ATOM_length || (isIndex && index < length)) {
                PropertySlot_disableCaching(slot);
                slot->attributes = DontDelete | ReadOnly | (isIndex ? 0 : DontEnum);
                slot->propertyType = PropertySlot_Value;
                slot->value = isIndex ? JSString_getIndex(ctx, s, index) : JSValue_fromInt32((int32_t)length);
                return !HAS_EXCEPTION();
            }
        }
        o = JSGlobalObject_prototypeForPrimitive(ctx, JSValue_isCell(base) ? JSValue_asCell(base)->type : JSValue_isNumber(base) ? NumberObjectType : BooleanObjectType);
    }
    uint32_t index;
    return JSAtom_parseIndex(vm, uid, &index) ? JSObject_getPropertySlotByIndex(ctx, o, index, slot) : JSObject_getPropertySlot(ctx, o, uid, slot);
}
bool JSScope_getPropertySlotForRead(JSGlobalObject *ctx, JSObject *scope, JSAtom name, PropertySlot *slot);
static bool getGlobalSlot(JSGlobalObject *ctx, JSValue base, JSAtom uid, PropertySlot *slot)
{
    PropertySlot_init(slot);
    slot->thisValue = base;
    return JSScope_getPropertySlotForRead(ctx, asObject(base), uid, slot);
}

static bool hasPropertySlot(JSGlobalObject *ctx, VM *vm, JSObject *o, JSAtom uid, PropertySlot *slot)
{
    PropertySlot_init(slot);
    slot->internalMethodType = InternalMethodType_HasProperty;
    uint32_t index;
    return JSAtom_parseIndex(vm, uid, &index) ? JSObject_getPropertySlotByIndex(ctx, o, index, slot) : JSObject_getPropertySlot(ctx, o, uid, slot);
}
static JSValue valueOfSlot(JSGlobalObject *ctx, bool found, const PropertySlot *slot, JSAtom uid, JSValue thisValue) { return found ? PropertySlot_getValue(ctx, slot, uid, thisValue) : ValueUndefined; }

/// --- base.name
static JSValue getByOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, JSValue thisValue, CacheableIdentifier identifier, Cache *cache, AccessType kind, bool isNonStringPrimitiveKey)
{
    JSAtom uid = CacheableIdentifier_uid(identifier);
    PropertySlot slot;
    bool found = cache->throwsIfAbsent ? getGlobalSlot(ctx, base, uid, &slot) : getPropertySlot(ctx, vm, base, uid, thisValue, &slot);
    if (HAS_EXCEPTION())
        return ValueException;
    if (__builtin_expect(!found && cache->throwsIfAbsent, 0)) {
        throwUndefinedVariableErrorForAtom(ctx, uid);
        return ValueException;
    }
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, structureOrNull(base), cache, identifier))
        repatchGetBy(ctx, codeBlock, base, identifier, &slot, cache, kind, isNonStringPrimitiveKey);
    return valueOfSlot(ctx, found, &slot, uid, thisValue);
}
VALUE_OPERATION(GetByIdOptimize, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByOptimize(ctx, vm, callFrame, base, base, cache->identifier, cache, AccessType_GetById, false));
}
VALUE_OPERATION(GetByIdGaveUp, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    if (__builtin_expect(cache->throwsIfAbsent, 0)) {
        const JSAtom uid = CacheableIdentifier_uid(cache->identifier);
        PropertySlot slot;
        bool found = getGlobalSlot(ctx, base, uid, &slot);
        if (!found && !HAS_EXCEPTION())
            throwUndefinedVariableErrorForAtom(ctx, uid);
        RETURN_VALUE(HAS_EXCEPTION() ? ValueException : valueOfSlot(ctx, found, &slot, uid, base));
    }
    RETURN_VALUE(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), base, NULL));
}
VALUE_OPERATION(GetByIdWithThisOptimize, EncodedJSValue base, EncodedJSValue thisValue, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByOptimize(ctx, vm, callFrame, base, thisValue, cache->identifier, cache, AccessType_GetByIdWithThis, false));
}
VALUE_OPERATION(GetByIdWithThisGaveUp, EncodedJSValue base, EncodedJSValue thisValue, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), thisValue, NULL));
}

/// The own property alone. A base that is no object is looked at through an object made for this question, which no cache may keep.
static bool getOwnPropertySlot(JSGlobalObject *ctx, VM *vm, JSValue base, JSAtom uid, PropertySlot *slot)
{
    PropertySlot_init(slot);
    slot->internalMethodType = InternalMethodType_GetOwnProperty;
    slot->thisValue = base;
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION())
        return false;
    bool found = JSObject_getOwnPropertySlot(ctx, asObject(object), uid, slot);
    if (object != base)
        PropertySlot_disableCaching(slot);
    return found;
}
VALUE_OPERATION(GetByIdDirectOptimize, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    CacheableIdentifier identifier = cache->identifier;
    JSAtom uid = CacheableIdentifier_uid(identifier);
    PropertySlot slot;
    bool found = getOwnPropertySlot(ctx, vm, base, uid, &slot);
    if (HAS_EXCEPTION())
        OPERATION_RETURN(vm, 0);
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, structureOrNull(base), cache, identifier))
        repatchGetBy(ctx, codeBlock, base, identifier, &slot, cache, AccessType_GetByIdDirect, false);
    RETURN_VALUE(valueOfSlot(ctx, found, &slot, uid, base));
}
VALUE_OPERATION(GetByIdDirectGaveUp, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    JSAtom uid = CacheableIdentifier_uid(cache->identifier);
    PropertySlot slot;
    bool found = getOwnPropertySlot(ctx, vm, base, uid, &slot);
    if (HAS_EXCEPTION())
        OPERATION_RETURN(vm, 0);
    RETURN_VALUE(valueOfSlot(ctx, found, &slot, uid, base));
}

/// --- megamorphic reads
typedef void SlowPathCall(CodeBlock *code, Cache *cache, AccessType kind);
static void giveUp(VM *vm, CallFrame *callFrame, Cache *cache, SlowPathCall *repatch, AccessType kind)
{
    if (cache && PropertyInlineCache_considerRepatchingCacheMegamorphic(vm, cache))
        repatch(callFrame->codeBlock, cache, kind);
}
/// An object that answers for a name by itself, but for those kinds whose own names canUseMegamorphicGetById leaves out.
static bool answersByItself(const JSObject *o, const JSObject *arrayPrototype, bool isGet)
{
    uint8_t type = o->cell.type;
    return o->cell.flags & OverridesGetOwnPropertySlot && type != ArrayType && type != JSFunctionType && !(isGet && type == DerivedStringObjectType) && o != arrayPrototype;
}
/// getByIdMegamorphic and the second half of getByValMegamorphic. `uid` is one that canUseMegamorphicGetById allows. Only a place with a constant name keeps getters.
/// What makes a late property can run a script and change the way that was searched already: nothing is kept then, and the next lookup tries again.
static JSValue getMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSValue base, JSObject *baseObject, JSValue thisValue, JSAtom uid, AccessType kind)
{
    const JSObject *arrayPrototype = JSGlobalObject_intrinsics(ctx)->arrayPrototype;
    bool isByVal = kind == AccessType_GetByVal || kind == AccessType_GetByValWithThis, shouldGiveUp = false, cacheable = true;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.thisValue = thisValue;
    const Structure *firstStructure = structureOf(baseObject);
    const bool wasDictionary = Structure_isDictionary(firstStructure);
    const uint16_t epoch = VM_ensureMegamorphicCache(vm)->epoch;
    for (JSObject *object = baseObject;;) {
        if (__builtin_expect(answersByItself(object, arrayPrototype, true), 0)) {
            giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
            bool found = JSObject_getPropertySlot(ctx, object, uid, &slot);
            return threw(vm) ? ValueException : valueOfSlot(ctx, found, &slot, uid, thisValue);
        }
        bool hasProperty = JSObject_getOwnPropertySlotOrdinary(ctx, object, uid, &slot);
        if (HAS_EXCEPTION())
            return ValueException;
        const Structure *structure = structureOf(object), *baseStructure = structureOf(baseObject);
        if (!Structure_propertyAccessesAreCacheable(structure)) {
            shouldGiveUp = true;
            cacheable = false;
        }
        if (object != baseObject && (baseStructure != firstStructure || wasDictionary != Structure_isDictionary(baseStructure) || epoch != VM_ensureMegamorphicCache(vm)->epoch))
            cacheable = false;
        if (hasProperty) {
            bool isGetter = kind == AccessType_GetById && slot.propertyType == PropertySlot_Getter;
            if (__builtin_expect(cacheable && slot.isCacheable && (slot.propertyType == PropertySlot_Value || isGetter) && slot.cachedOffset <= MegamorphicCache_maxOffset, 1)) {
                if (slot.slotBase == baseObject || !Structure_isDictionary(baseStructure))
                    (isGetter ? MegamorphicCache_initAsGetterHit : MegamorphicCache_initAsHit)(vm, VM_ensureMegamorphicCache(vm), baseObject->cell.structureID, uid, &slot.slotBase->cell, slot.cachedOffset,
                        JSValue_fromCell(slot.slotBase) == base);
                else if (Structure_hasAnyOfBitFieldFlags(baseStructure, Structure_hasBeenFlattenedBefore) && (!isByVal || shouldGiveUp))
                    giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
            } else if (shouldGiveUp)
                giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
            return PropertySlot_getValue(ctx, &slot, uid, thisValue);
        }
        if (!Structure_propertyAccessesAreCacheableForAbsence(structure)) {
            shouldGiveUp = true;
            cacheable = false;
        }
        cacheable &= Structure_hasMonoProto(structure);
        JSValue prototype = Structure_storedPrototype(structure, object);
        if (!isObject(prototype)) {
            if (__builtin_expect(cacheable, 1)) {
                if (__builtin_expect(!Structure_isDictionary(baseStructure), 1)) {
                    MegamorphicCache_initAsMiss(vm, VM_ensureMegamorphicCache(vm), baseObject->cell.structureID, uid);
                    return ValueUndefined;
                }
                if (!Structure_hasAnyOfBitFieldFlags(baseStructure, Structure_hasBeenFlattenedBefore))
                    return ValueUndefined;
            }
            if (shouldGiveUp)
                giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
            return ValueUndefined;
        }
        object = asObject(prototype);
    }
}
static JSValue getByIdMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSValue base, JSValue thisValue, CacheableIdentifier identifier, AccessType kind)
{
    JSAtom uid = CacheableIdentifier_uid(identifier);
    if (!isObject(base) && !isText(base)) {
        giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
        return JSValue_get(ctx, base, uid, thisValue, NULL);
    }
    return getMegamorphic(ctx, vm, callFrame, cache, base, isObject(base) ? asObject(base) : JSGlobalObject_intrinsics(ctx)->stringPrototype, thisValue, uid, kind);
}
VALUE_OPERATION(GetByIdMegamorphic, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByIdMegamorphic(ctx, vm, callFrame, cache, base, base, cache->identifier, AccessType_GetById));
}
VALUE_OPERATION(GetByIdMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(getByIdMegamorphic(ctx, vm, callFrame, NULL, base, base, (CacheableIdentifier){ identifier }, AccessType_GetById));
}
VALUE_OPERATION(GetByIdWithThisMegamorphic, EncodedJSValue base, EncodedJSValue thisValue, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByIdMegamorphic(ctx, vm, callFrame, cache, base, thisValue, cache->identifier, AccessType_GetByIdWithThis));
}
VALUE_OPERATION(GetByIdWithThisMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, EncodedJSValue thisValue, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(getByIdMegamorphic(ctx, vm, callFrame, NULL, base, thisValue, (CacheableIdentifier){ identifier }, AccessType_GetByIdWithThis));
}

/// --- base[subscript], read
/// A list whose holes nobody answers for, and an argument that lies in its place: the two reads beyond the quick ones that are not out of bounds. As in CommonSlowPaths3.c.
static bool holesAreUndefined(const JSObject *o)
{
    const Structure *s = structureOf(o);
    return JSGlobalObject_isOriginalArrayStructure(s->realm, s) && WatchpointSet_state(&JSGlobalObject_watchpoints(s->realm)->arrayPrototypeChainIsSaneWatchpointSet) == IsWatched;
}
static bool canAccessArgumentIndexQuickly(const JSObject *o, uint32_t index)
{
    if (o->cell.type == DirectArgumentsType)
        return !((const DirectArguments *)o)->mappedArguments && index < ((const DirectArguments *)o)->length;
    if (o->cell.type != ScopedArgumentsType)
        return false;
    const ScopedArguments *a = (const ScopedArguments *)o;
    if (index >= a->totalLength)
        return false;
    uint32_t namedLength = a->table->length;
    return index < namedLength ? a->table->arguments[index] != invalidScopeOffset : a->storage[index - namedLength] != ValueEmpty;
}
/// getByValWithThis with what it tells the profile.
static JSValue getByValWithThisProfiled(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue, ArrayProfile *profile)
{
    uint32_t index;
    bool isOutOfBounds = false;
    if (JSValue_tryGetAsUint32Index(subscript, &index)) {
        if (isText(base))
            isOutOfBounds = index >= JSString_length((const JSString *)(const void *)JSValue_asCell(base));
        else if (isObject(base)) {
            JSObject *o = asObject(base);
            JSValue result = JSObject_tryGetIndexQuickly(ctx, o, index, profile);
            if (result != ValueEmpty)
                return result;
            bool isKnownHole = (o->cell.indexingTypeAndMisc & IndexingTypeMask) == ArrayWithContiguous && index < JSArray_length(o) && holesAreUndefined(o);
            isOutOfBounds = !isKnownHole && !canAccessArgumentIndexQuickly(o, index);
        }
    } else
        isOutOfBounds = JSValue_isNumber(subscript) && JSValue_isCell(base);
    if (profile && isOutOfBounds)
        ArrayProfile_setFlag(profile, ArrayProfileFlag_OutOfBounds);
    return getByValWithThis(ctx, base, subscript, thisValue);
}
static JSValue getByValOfKind(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue, ArrayProfile *profile, AccessType kind)
{
    return kind == AccessType_GetByVal ? getByVal(ctx, base, subscript, profile) : getByValWithThisProfiled(ctx, base, subscript, thisValue, profile);
}
/// considerRepatchingCacheGeneric with the profile that has to know the structure before the case is made.
static bool considerElements(VM *vm, CodeBlock *codeBlock, Structure *structure, Cache *cache, ArrayProfile *profile)
{
    if (!PropertyInlineCache_considerRepatchingCacheGeneric(vm, codeBlock, structure, cache))
        return false;
    if (profile) {
        ArrayProfile_observeStructureID(profile, StructureID_encode(structure));
        ArrayProfile_computeUpdatedPrediction(profile, codeBlock);
    }
    return true;
}
static JSValue getByValOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, JSValue subscript, JSValue thisValue, Cache *cache, ArrayProfile *profile, AccessType kind)
{
    if (JSValue_isCell(base)) {
        if (JSValue_isInt32(subscript)) {
            if (considerElements(vm, callFrame->codeBlock, structureOrNull(base), cache, profile))
                repatchArrayGetByVal(ctx, callFrame->codeBlock, base, subscript, cache, kind);
        } else {
            bool isNonStringPrimitiveKey;
            CacheableIdentifier identifier = identifierOf(vm, subscript, &isNonStringPrimitiveKey);
            if (!CacheableIdentifier_isEmpty(identifier))
                return getByOptimize(ctx, vm, callFrame, base, thisValue, identifier, cache, kind, isNonStringPrimitiveKey);
        }
    }
    return getByValOfKind(ctx, base, subscript, thisValue, profile, kind);
}
VALUE_OPERATION(GetByValOptimize, EncodedJSValue base, EncodedJSValue subscript, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByValOptimize(ctx, vm, callFrame, base, subscript, base, cache, profile, AccessType_GetByVal));
}
VALUE_OPERATION(GetByValGaveUp, EncodedJSValue base, EncodedJSValue subscript, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(getByVal(ctx, base, subscript, profile));
}
VALUE_OPERATION(GetByValWithThisOptimize, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByValOptimize(ctx, vm, callFrame, base, subscript, thisValue, cache, profile, AccessType_GetByValWithThis));
}
VALUE_OPERATION(GetByValWithThisGaveUp, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(getByValWithThisProfiled(ctx, base, subscript, thisValue, profile));
}
static JSValue getByValMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, ArrayProfile *profile, JSValue base, JSValue thisValue, JSValue subscript, AccessType kind)
{
    JSAtom uid = isObject(base) || isText(base) ? cacheableName(subscript) : 0;
    uint32_t index;
    bool isIndex = uid && !isSymbol(subscript) && JSAtom_parseIndex(vm, uid, &index);
    if (!uid || (!isIndex && !canUseMegamorphicGetById(uid))) {
        giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
        return getByValOfKind(ctx, base, subscript, thisValue, profile, kind);
    }
    if (isIndex) {
        if (!isObject(base) || !Structure_isCacheableDictionary(structureOf(asObject(base))) || index >= 100)
            giveUp(vm, callFrame, cache, repatchGetBySlowPathCall, kind);
        return getByValOfKind(ctx, base, subscript, thisValue, profile, kind);
    }
    return getMegamorphic(ctx, vm, callFrame, cache, base, isObject(base) ? asObject(base) : JSGlobalObject_intrinsics(ctx)->stringPrototype, thisValue, uid, kind);
}
VALUE_OPERATION(GetByValMegamorphic, EncodedJSValue base, EncodedJSValue subscript, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByValMegamorphic(ctx, vm, callFrame, cache, profile, base, base, subscript, AccessType_GetByVal));
}
VALUE_OPERATION(GetByValMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, EncodedJSValue subscript)
{
    PROLOGUE();
    RETURN_VALUE(getByValMegamorphic(ctx, vm, callFrame, NULL, NULL, base, base, subscript, AccessType_GetByVal));
}
VALUE_OPERATION(GetByValWithThisMegamorphic, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    RETURN_VALUE(getByValMegamorphic(ctx, vm, callFrame, cache, profile, base, thisValue, subscript, AccessType_GetByValWithThis));
}
VALUE_OPERATION(GetByValWithThisMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue)
{
    PROLOGUE();
    RETURN_VALUE(getByValMegamorphic(ctx, vm, callFrame, NULL, NULL, base, thisValue, subscript, AccessType_GetByValWithThis));
}

/// --- name in base
static JSValue inByOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSObject *base, CacheableIdentifier identifier, Cache *cache, AccessType kind)
{
    PropertySlot slot;
    bool found = hasPropertySlot(ctx, vm, base, CacheableIdentifier_uid(identifier), &slot);
    if (HAS_EXCEPTION())
        return ValueException;
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, structureOf(base), cache, identifier))
        repatchInBy(ctx, codeBlock, base, identifier, found, &slot, cache, kind);
    return booleanValue(found);
}
#define THROW_UNLESS_OBJECT(base) \
    do { \
        if (!isObject(base)) { \
            throwInvalidInParameterError(ctx, base); \
            OPERATION_RETURN(vm, 0); \
        } \
    } while (0)
VALUE_OPERATION(InByIdOptimize, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    THROW_UNLESS_OBJECT(base);
    RETURN_VALUE(inByOptimize(ctx, vm, callFrame, asObject(base), cache->identifier, cache, AccessType_InById));
}
VALUE_OPERATION(InByIdGaveUp, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    THROW_UNLESS_OBJECT(base);
    PropertySlot slot;
    RETURN_VALUE(booleanValue(hasPropertySlot(ctx, vm, asObject(base), CacheableIdentifier_uid(cache->identifier), &slot)));
}
VALUE_OPERATION(InByValOptimize, EncodedJSValue base, EncodedJSValue key, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    THROW_UNLESS_OBJECT(base);
    JSObject *o = asObject(base);
    uint32_t index;
    if (JSValue_tryGetAsUint32Index(key, &index)) {
        if (profile)
            ArrayProfile_observeIndexedRead(profile, &o->cell, index);
        if (considerElements(vm, callFrame->codeBlock, structureOf(o), cache, profile))
            repatchArrayInByVal(ctx, callFrame->codeBlock, base, key, cache, AccessType_InByVal);
    } else {
        JSAtom name = cacheableName(key);
        if (name && (isSymbol(key) || !JSAtom_parseIndex(vm, name, &index)))
            RETURN_VALUE(inByOptimize(ctx, vm, callFrame, o, CacheableIdentifier_fromCell(JSValue_asCell(key)), cache, AccessType_InByVal));
    }
    RETURN_VALUE(booleanValue(opInByVal(ctx, base, key, NULL)));
}
VALUE_OPERATION(InByValGaveUp, EncodedJSValue base, EncodedJSValue key, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(booleanValue(opInByVal(ctx, base, key, profile)));
}
/// inByIdMegamorphic and the second half of inByValMegamorphic.
static JSValue inMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSObject *baseObject, JSAtom uid, AccessType kind)
{
    const JSObject *arrayPrototype = JSGlobalObject_intrinsics(ctx)->arrayPrototype;
    bool shouldGiveUp = false, cacheable = true;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_HasProperty;
    for (JSObject *object = baseObject;;) {
        if (__builtin_expect(answersByItself(object, arrayPrototype, false), 0)) {
            giveUp(vm, callFrame, cache, repatchInBySlowPathCall, kind);
            return booleanValue(JSObject_getPropertySlot(ctx, object, uid, &slot));
        }
        bool hasProperty = JSObject_getOwnPropertySlotOrdinary(ctx, object, uid, &slot);
        if (HAS_EXCEPTION())
            return ValueException;
        const Structure *structure = structureOf(object), *baseStructure = structureOf(baseObject);
        if (!Structure_propertyAccessesAreCacheable(structure)) {
            shouldGiveUp = true;
            cacheable = false;
        }
        if (hasProperty) {
            if (cacheable && slot.isCacheable && (slot.slotBase == baseObject || !Structure_isDictionary(baseStructure)))
                MegamorphicCache_initAsHasHit(vm, VM_ensureMegamorphicCache(vm), baseObject->cell.structureID, uid);
            else if (shouldGiveUp)
                giveUp(vm, callFrame, cache, repatchInBySlowPathCall, kind);
            return ValueTrue;
        }
        if (!Structure_propertyAccessesAreCacheableForAbsence(structure)) {
            shouldGiveUp = true;
            cacheable = false;
        }
        cacheable &= Structure_hasMonoProto(structure);
        JSValue prototype = Structure_storedPrototype(structure, object);
        if (!isObject(prototype)) {
            if (cacheable && !Structure_isDictionary(baseStructure))
                MegamorphicCache_initAsHasMiss(vm, VM_ensureMegamorphicCache(vm), baseObject->cell.structureID, uid);
            else if (shouldGiveUp)
                giveUp(vm, callFrame, cache, repatchInBySlowPathCall, kind);
            return ValueFalse;
        }
        object = asObject(prototype);
    }
}
static JSValue inByIdMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSValue base, CacheableIdentifier identifier)
{
    if (!isObject(base)) {
        giveUp(vm, callFrame, cache, repatchInBySlowPathCall, AccessType_InById);
        throwInvalidInParameterError(ctx, base);
        return ValueException;
    }
    return inMegamorphic(ctx, vm, callFrame, cache, asObject(base), CacheableIdentifier_uid(identifier), AccessType_InById);
}
static JSValue inByValMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, ArrayProfile *profile, JSValue base, JSValue subscript)
{
    JSAtom uid = isObject(base) ? cacheableName(subscript) : 0;
    uint32_t index;
    if (!uid || JSAtom_parseIndex(vm, uid, &index) || !canUseMegamorphicInById(uid)) {
        giveUp(vm, callFrame, cache, repatchInBySlowPathCall, AccessType_InByVal);
        if (uid && profile)
            ArrayProfile_observeStructureID(profile, JSValue_asCell(base)->structureID);
        return booleanValue(opInByVal(ctx, base, subscript, uid ? NULL : profile));
    }
    return inMegamorphic(ctx, vm, callFrame, cache, asObject(base), uid, AccessType_InByVal);
}
VALUE_OPERATION(InByIdMegamorphic, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(inByIdMegamorphic(ctx, vm, callFrame, cache, base, cache->identifier));
}
VALUE_OPERATION(InByIdMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(inByIdMegamorphic(ctx, vm, callFrame, NULL, base, (CacheableIdentifier){ identifier }));
}
VALUE_OPERATION(InByValMegamorphic, EncodedJSValue base, EncodedJSValue subscript, Cache *cache, ArrayProfile *profile)
{
    IC_PROLOGUE();
    RETURN_VALUE(inByValMegamorphic(ctx, vm, callFrame, cache, profile, base, subscript));
}
VALUE_OPERATION(InByValMegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, EncodedJSValue subscript)
{
    PROLOGUE();
    RETURN_VALUE(inByValMegamorphic(ctx, vm, callFrame, NULL, NULL, base, subscript));
}

/// --- writes
/// CommonSlowPaths::originalStructureBeforePut is structureOrNull() in front of the write. A setter may have run and thrown the place away: then its kind is another one, and nothing is learned.
static void afterPut(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, Structure *oldStructure, CacheableIdentifier identifier, const PutPropertySlot *slot, Cache *cache, uint8_t accessType,
    AccessType kind, bool isNonStringPrimitiveKey)
{
    if (HAS_EXCEPTION() || accessType != cache->accessType)
        return;
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, oldStructure, cache, identifier))
        repatchPutBy(ctx, codeBlock, base, oldStructure, identifier, slot, cache, kind, isNonStringPrimitiveKey);
}
static void putByOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, JSValue value, CacheableIdentifier identifier, Cache *cache, AccessType kind, bool isDirect, bool isStrict,
    bool isNonStringPrimitiveKey)
{
    uint8_t accessType = cache->accessType;
    JSAtom uid = CacheableIdentifier_uid(identifier);
    PutPropertySlot slot = { .offset = invalidOffset, .isStrictMode = isStrict };
    Structure *structure = structureOrNull(base);
    if (isDirect)
        JSObject_putDirectWithReify(ctx, asObject(base), uid, value, &slot, &structure);
    else
        JSValue_put(ctx, base, uid, value, base, &slot);
    afterPut(ctx, vm, callFrame, base, structure, identifier, &slot, cache, accessType, kind, isNonStringPrimitiveKey);
}
#define PUT_BY_ID(mode, isStrict) \
    VOID_OPERATION(PutById##mode##Optimize, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        putByOptimize(ctx, vm, callFrame, base, value, cache->identifier, cache, AccessType_PutById##mode, false, isStrict, false); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutById##mode##GaveUp, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        PutPropertySlot slot = { .isStrictMode = isStrict }; \
        JSValue_put(ctx, base, CacheableIdentifier_uid(cache->identifier), value, base, &slot); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByIdDirect##mode##Optimize, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        putByOptimize(ctx, vm, callFrame, base, value, cache->identifier, cache, AccessType_PutByIdDirect##mode, true, isStrict, false); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByIdDirect##mode##GaveUp, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        PutPropertySlot slot = { .isStrictMode = isStrict }; \
        JSObject_putDirectWithReify(ctx, asObject(base), CacheableIdentifier_uid(cache->identifier), value, &slot, NULL); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_BY_ID(Strict, true)
PUT_BY_ID(Sloppy, false)
#undef PUT_BY_ID

/// directPutByVal with what it tells the profile.
static void directPutByValProfiled(JSGlobalObject *ctx, JSObject *o, JSValue subscript, JSValue value, bool isStrict, ArrayProfile *profile)
{
    uint32_t index;
    if (profile && JSValue_tryGetAsUint32Index(subscript, &index)) {
        uint8_t shape = JSObject_indexingShape(o);
        bool isInVector = false, isHole = false;
        if (shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape) {
            const IndexingHeader *header = Butterfly_indexingHeader(o->butterfly);
            isInVector = index < header->vectorLength;
            isHole = index >= header->publicLength;
        } else if (shape == ArrayStorageShape || shape == SlowPutArrayStorageShape) {
            isInVector = index < Butterfly_indexingHeader(o->butterfly)->vectorLength;
            isHole = isInVector && Butterfly_arrayStorage(o->butterfly)->vector[index] == ValueEmpty;
        }
        if (!isInVector)
            ArrayProfile_setFlag(profile, ArrayProfileFlag_OutOfBounds);
        else if (isHole)
            ArrayProfile_setFlag(profile, ArrayProfileFlag_MayStoreHole);
    }
    directPutByVal(ctx, o, subscript, value, isStrict);
}
static void putByValOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, JSValue subscript, JSValue value, Cache *cache, ArrayProfile *profile, AccessType kind, bool isDirect,
    bool isStrict)
{
    if (isObject(base)) {
        JSObject *o = asObject(base);
        if (!(o->cell.indexingTypeAndMisc & CopyOnWrite) && JSValue_isInt32(subscript) && considerElements(vm, callFrame->codeBlock, structureOf(o), cache, profile))
            repatchArrayPutByVal(ctx, callFrame->codeBlock, base, subscript, cache, kind);
        bool isNonStringPrimitiveKey;
        CacheableIdentifier identifier = identifierOf(vm, subscript, &isNonStringPrimitiveKey);
        if (!CacheableIdentifier_isEmpty(identifier)) {
            putByOptimize(ctx, vm, callFrame, base, value, identifier, cache, kind, isDirect, isStrict, isNonStringPrimitiveKey);
            return;
        }
    }
    if (isDirect)
        directPutByValProfiled(ctx, asObject(base), subscript, value, isStrict, profile);
    else
        putByVal(ctx, base, subscript, value, isStrict, profile);
}
#define PUT_BY_VAL(mode, isStrict) \
    VOID_OPERATION(PutByVal##mode##Optimize, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        IC_PROLOGUE(); \
        putByValOptimize(ctx, vm, callFrame, base, subscript, value, cache, profile, AccessType_PutByVal##mode, false, isStrict); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##mode##GaveUp, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        putByVal(ctx, base, subscript, value, isStrict, profile); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(DirectPutByVal##mode##Optimize, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        IC_PROLOGUE(); \
        RELEASE_ASSERT(isObject(base)); \
        putByValOptimize(ctx, vm, callFrame, base, subscript, value, cache, profile, AccessType_PutByValDirect##mode, true, isStrict); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(DirectPutByVal##mode##GaveUp, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        RELEASE_ASSERT(isObject(base)); \
        directPutByValProfiled(ctx, asObject(base), subscript, value, isStrict, profile); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_BY_VAL(Strict, true)
PUT_BY_VAL(Sloppy, false)
#undef PUT_BY_VAL

/// --- megamorphic writes. `uid` is one that canUseMegamorphicPutById allows.
static void putMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSObject *base, JSAtom uid, JSValue value, bool isStrict, AccessType kind)
{
    PutPropertySlot slot = { .offset = invalidOffset, .isStrictMode = isStrict };
    Structure *oldStructure = structureOf(base);
    JSValue_put(ctx, JSValue_fromCell(base), uid, value, JSValue_fromCell(base), &slot);
    if (HAS_EXCEPTION())
        return;
    bool isCacheablePut = slot.type == PutPropertySlot_ExistingProperty || slot.type == PutPropertySlot_NewProperty;
    if (!isCacheablePut || !Structure_propertyAccessesAreCacheable(oldStructure) || !canUseMegamorphicPutFastPath(oldStructure)) {
        giveUp(vm, callFrame, cache, repatchPutBySlowPathCall, kind);
        return;
    }
    ASSERT(slot.base == base);
    Structure *newStructure = structureOf(base);
    StructureID oldID = StructureID_encode(oldStructure), newID = StructureID_encode(newStructure);
    if (slot.type == PutPropertySlot_ExistingProperty) {
        if (oldStructure == newStructure && slot.offset <= MegamorphicCache_maxOffset) {
            Structure_firePropertyReplacementWatchpointSet(vm, oldStructure, slot.offset, "Did cache property replacement");
            MegamorphicCache_initAsReplace(vm, VM_ensureMegamorphicCache(vm), oldID, uid, slot.offset);
        }
        return;
    }
    if (Structure_isDictionary(oldStructure) || Structure_isDictionary(newStructure))
        return;
    if (Structure_hasAnyOfBitFieldFlags(oldStructure, Structure_mayBePrototype) || Structure_previousID(newStructure) != oldStructure || !Structure_propertyAccessesAreCacheable(newStructure)) {
        giveUp(vm, callFrame, cache, repatchPutBySlowPathCall, kind);
        return;
    }
    bool reallocating = Structure_outOfLineCapacity(Structure_maxOffset(newStructure)) != Structure_outOfLineCapacity(Structure_maxOffset(oldStructure));
    if (slot.offset <= MegamorphicCache_maxOffset)
        MegamorphicCache_initAsTransition(vm, VM_ensureMegamorphicCache(vm), oldID, newID, uid, slot.offset, reallocating);
}
static void putByIdMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, JSValue base, JSValue value, CacheableIdentifier identifier, bool isStrict, AccessType kind)
{
    JSAtom uid = CacheableIdentifier_uid(identifier);
    if (!isObject(base)) {
        giveUp(vm, callFrame, cache, repatchPutBySlowPathCall, kind);
        PutPropertySlot slot = { .isStrictMode = isStrict };
        JSValue_put(ctx, base, uid, value, base, &slot);
        return;
    }
    putMegamorphic(ctx, vm, callFrame, cache, asObject(base), uid, value, isStrict, kind);
}
static void putByValMegamorphic(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, Cache *cache, ArrayProfile *profile, JSValue base, JSValue subscript, JSValue value, bool isStrict, AccessType kind)
{
    JSAtom uid = isObject(base) ? cacheableName(subscript) : 0;
    uint32_t index;
    if (!uid || JSAtom_parseIndex(vm, uid, &index) || !canUseMegamorphicPutById(uid)) {
        giveUp(vm, callFrame, cache, repatchPutBySlowPathCall, kind);
        putByVal(ctx, base, subscript, value, isStrict, uid ? NULL : profile);
        return;
    }
    putMegamorphic(ctx, vm, callFrame, cache, asObject(base), uid, value, isStrict, kind);
}
#define PUT_MEGAMORPHIC(mode, isStrict) \
    VOID_OPERATION(PutById##mode##Megamorphic, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        putByIdMegamorphic(ctx, vm, callFrame, cache, base, value, cache->identifier, isStrict, AccessType_PutById##mode); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutById##mode##MegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue value, EncodedJSValue base, uintptr_t identifier) \
    { \
        PROLOGUE(); \
        putByIdMegamorphic(ctx, vm, callFrame, NULL, base, value, (CacheableIdentifier){ identifier }, isStrict, AccessType_PutById##mode); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##mode##Megamorphic, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        IC_PROLOGUE(); \
        putByValMegamorphic(ctx, vm, callFrame, cache, profile, base, subscript, value, isStrict, AccessType_PutByVal##mode); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##mode##MegamorphicGeneric, JSGlobalObject *ctx, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putByValMegamorphic(ctx, vm, callFrame, NULL, NULL, base, subscript, value, isStrict, AccessType_PutByVal##mode); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_MEGAMORPHIC(Strict, true)
PUT_MEGAMORPHIC(Sloppy, false)
#undef PUT_MEGAMORPHIC

/// The entry has said that the object has the old structure and that the new one needs more room beside the elements. A collection keeps no entry, so its numbers are read in front of the birth.
/// `volatile`: the address of the new structure has to lie on the stack, nobody else may hold it.
VOID_OPERATION(PutByMegamorphicReallocating, VM *vm, JSObject *base, EncodedJSValue value, const struct MegamorphicCacheStoreEntry *opaqueEntry)
{
    JIT_OPERATION_PROLOGUE(vm);
    const MegamorphicStoreEntry *entry = (const MegamorphicStoreEntry *)(const void *)opaqueEntry;
    Structure *oldStructure = structureOf(base), *volatile newStructure = StructureID_decode(entry->newStructureID);
    PropertyOffset offset = MegamorphicCache_decodeOffset(entry->encodedOffset);
    ASSERT(StructureID_encode(oldStructure) == entry->oldStructureID);
    Butterfly *b = JSObject_allocateMoreOutOfLineStorage(NULL, base, Structure_outOfLineCapacity(Structure_maxOffset(oldStructure)), Structure_outOfLineCapacity(Structure_maxOffset(newStructure)));
    JSObject_nukeStructureAndSetButterfly(vm, base, StructureID_encode(oldStructure), b);
    WriteBarrier_setSlot(vm, JSObject_locationForOffset(base, offset), &base->cell, value);
    JSObject_setStructure(vm, base, newStructure);
    OPERATION_RETURN_VOID(vm);
}

/// --- delete
static bool deleteById(JSGlobalObject *ctx, VM *vm, DeletePropertySlot *slot, JSValue base, JSAtom uid, bool isStrict)
{
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION())
        return false;
    uint32_t index;
    bool couldDelete = JSAtom_parseIndex(vm, uid, &index) ? JSObject_deletePropertyByIndex(ctx, asObject(object), index) : JSObject_deleteProperty(ctx, asObject(object), uid, slot);
    if (!couldDelete && isStrict && !HAS_EXCEPTION())
        JS_ThrowTypeError(ctx, "Unable to delete property.");
    return couldDelete;
}
static bool deleteByOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, CacheableIdentifier identifier, Cache *cache, bool isStrict, AccessType kind)
{
    JSAtom uid = CacheableIdentifier_uid(identifier);
    Structure *oldStructure = structureOrNull(base);
    DeletePropertySlot slot = { .cachedOffset = invalidOffset };
    bool result = deleteById(ctx, vm, &slot, base, uid, isStrict);
    uint32_t index;
    if (HAS_EXCEPTION() || !isObject(base) || JSAtom_parseIndex(vm, uid, &index))
        return result;
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, structureOrNull(base), cache, identifier))
        repatchDeleteBy(ctx, codeBlock, &slot, base, oldStructure, identifier, cache, kind);
    return result;
}
static bool deleteByValOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, JSValue subscript, Cache *cache, bool isStrict, AccessType kind)
{
    if (isObject(base)) {
        if (JSValue_isInt32(subscript) && !(asObject(base)->cell.indexingTypeAndMisc & CopyOnWrite) && considerElements(vm, callFrame->codeBlock, structureOrNull(base), cache, NULL))
            repatchArrayDeleteByVal(ctx, callFrame->codeBlock, base, subscript, cache, kind);
        JSAtom name = cacheableName(subscript);
        uint32_t index;
        if (name && (isSymbol(subscript) || !JSAtom_parseIndex(vm, name, &index)))
            return deleteByOptimize(ctx, vm, callFrame, base, CacheableIdentifier_fromCell(JSValue_asCell(subscript)), cache, isStrict, kind);
    }
    return deleteByVal(ctx, base, subscript, isStrict);
}
#define DELETE(mode, isStrict) \
    VALUE_OPERATION(DeleteById##mode##Optimize, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        RETURN_WORD(deleteByOptimize(ctx, vm, callFrame, base, cache->identifier, cache, isStrict, AccessType_DeleteById##mode)); \
    } \
    VALUE_OPERATION(DeleteById##mode##GaveUp, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        DeletePropertySlot slot; \
        RETURN_WORD(deleteById(ctx, vm, &slot, base, CacheableIdentifier_uid(cache->identifier), isStrict)); \
    } \
    VALUE_OPERATION(DeleteByVal##mode##Optimize, EncodedJSValue base, EncodedJSValue subscript, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        RETURN_WORD(deleteByValOptimize(ctx, vm, callFrame, base, subscript, cache, isStrict, AccessType_DeleteByVal##mode)); \
    } \
    VALUE_OPERATION(DeleteByVal##mode##GaveUp, EncodedJSValue base, EncodedJSValue subscript, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        RETURN_WORD(deleteByVal(ctx, base, subscript, isStrict)); \
    }
DELETE(Sloppy, false)
DELETE(Strict, true)
#undef DELETE

/// --- instanceof
VALUE_OPERATION(InstanceOfOptimize, EncodedJSValue value, EncodedJSValue prototype, Cache *cache)
{
    IC_PROLOGUE();
    bool result = defaultHasInstance(ctx, value, prototype) > 0;
    if (HAS_EXCEPTION())
        OPERATION_RETURN(vm, 0);
    if (PropertyInlineCache_considerRepatchingCacheGeneric(vm, callFrame->codeBlock, structureOrNull(value), cache))
        repatchInstanceOf(ctx, callFrame->codeBlock, value, prototype, cache, result);
    RETURN_VALUE(booleanValue(result));
}
VALUE_OPERATION(InstanceOfGaveUp, EncodedJSValue value, EncodedJSValue prototype, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(booleanValue(defaultHasInstance(ctx, value, prototype) > 0));
}

/// --- private names
static JSValue getPrivateName(JSGlobalObject *ctx, VM *vm, JSValue base, JSAtom name)
{
    JSValue object = objectOf(ctx, base);
    PropertySlot slot;
    return HAS_EXCEPTION() ? ValueException : JSObject_getPrivateField(ctx, asObject(object), name, &slot);
}
static JSValue getPrivateNameOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, CacheableIdentifier identifier, Cache *cache, AccessType kind)
{
    if (!isObject(base))
        return getPrivateName(ctx, vm, base, CacheableIdentifier_uid(identifier));
    PropertySlot slot;
    JSValue result = JSObject_getPrivateField(ctx, asObject(base), CacheableIdentifier_uid(identifier), &slot);
    if (HAS_EXCEPTION())
        return ValueException;
    CodeBlock *codeBlock = callFrame->codeBlock;
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, codeBlock, structureOrNull(base), cache, identifier))
        repatchGetBy(ctx, codeBlock, base, identifier, &slot, cache, kind, false);
    return result;
}
static JSValue getPrivateNameMegamorphic(JSGlobalObject *ctx, VM *vm, JSValue base, JSAtom uid)
{
    if (!isObject(base))
        return getPrivateName(ctx, vm, base, uid);
    JSObject *o = asObject(base);
    PropertySlot slot;
    JSValue result = JSObject_getPrivateField(ctx, o, uid, &slot);
    if (HAS_EXCEPTION())
        return ValueException;
    ASSERT(slot.slotBase == o);
    if (!Structure_isUncacheableDictionary(structureOf(o)) && slot.isCacheable && slot.propertyType == PropertySlot_Value && slot.cachedOffset <= MegamorphicCache_maxOffset)
        MegamorphicCache_initAsHit(vm, VM_ensureMegamorphicCache(vm), o->cell.structureID, uid, &o->cell, slot.cachedOffset, true);
    return result;
}
VALUE_OPERATION(GetPrivateNameOptimize, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getPrivateNameOptimize(ctx, vm, callFrame, base, CacheableIdentifier_fromCell(JSValue_asCell(fieldName)), cache, AccessType_GetPrivateName));
}
VALUE_OPERATION(GetPrivateNameGaveUp, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(getPrivateName(ctx, vm, base, Symbol_uid(fieldName)));
}
VALUE_OPERATION(GetPrivateNameMegamorphic, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getPrivateNameMegamorphic(ctx, vm, base, Symbol_uid(fieldName)));
}
VALUE_OPERATION(GetPrivateNameByIdOptimize, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getPrivateNameOptimize(ctx, vm, callFrame, base, cache->identifier, cache, AccessType_GetPrivateNameById));
}
VALUE_OPERATION(GetPrivateNameByIdGaveUp, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    RETURN_VALUE(getPrivateName(ctx, vm, base, CacheableIdentifier_uid(cache->identifier)));
}
VALUE_OPERATION(GetPrivateNameByIdMegamorphic, EncodedJSValue base, Cache *cache)
{
    IC_PROLOGUE();
    RETURN_VALUE(getPrivateNameMegamorphic(ctx, vm, base, CacheableIdentifier_uid(cache->identifier)));
}

typedef bool PutPrivate(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, PutPropertySlot *slot);
static void putPrivateName(JSGlobalObject *ctx, VM *vm, JSValue base, JSAtom uid, JSValue value, PutPrivate *put)
{
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION())
        return;
    PutPropertySlot slot = { .offset = invalidOffset, .isStrictMode = true };
    put(ctx, asObject(object), uid, value, &slot);
}
static void putPrivateNameOptimize(JSGlobalObject *ctx, VM *vm, CallFrame *callFrame, JSValue base, CacheableIdentifier identifier, JSValue value, Cache *cache, PutPrivate *put, AccessType kind)
{
    JSAtom uid = CacheableIdentifier_uid(identifier);
    if (!isObject(base)) {
        putPrivateName(ctx, vm, base, uid, value, put);
        return;
    }
    uint8_t accessType = cache->accessType;
    Structure *oldStructure = structureOrNull(base);
    PutPropertySlot slot = { .offset = invalidOffset, .isStrictMode = true };
    put(ctx, asObject(base), uid, value, &slot);
    afterPut(ctx, vm, callFrame, base, oldStructure, identifier, &slot, cache, accessType, kind, false);
}
#define PUT_PRIVATE(byId, byVal, put, kind) \
    VOID_OPERATION(byId##Optimize, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        putPrivateNameOptimize(ctx, vm, callFrame, base, cache->identifier, value, cache, put, AccessType_##kind##ById); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(byId##GaveUp, EncodedJSValue value, EncodedJSValue base, Cache *cache) \
    { \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        putPrivateName(ctx, vm, base, CacheableIdentifier_uid(cache->identifier), value, put); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(byVal##Optimize, EncodedJSValue base, EncodedJSValue fieldName, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        (void)profile; \
        IC_PROLOGUE(); \
        putPrivateNameOptimize(ctx, vm, callFrame, base, CacheableIdentifier_fromCell(JSValue_asCell(fieldName)), value, cache, put, AccessType_##kind##ByVal); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(byVal##GaveUp, EncodedJSValue base, EncodedJSValue fieldName, EncodedJSValue value, Cache *cache, ArrayProfile *profile) \
    { \
        (void)profile; \
        IC_PROLOGUE(); \
        cache->tookSlowPath = true; \
        putPrivateName(ctx, vm, base, Symbol_uid(fieldName), value, put); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_PRIVATE(PutByIdDefinePrivateFieldStrict, PutByValDefinePrivateField, JSObject_definePrivateField, DefinePrivateName)
PUT_PRIVATE(PutByIdSetPrivateFieldStrict, PutByValSetPrivateField, JSObject_setPrivateField, SetPrivateName)
#undef PUT_PRIVATE

/// --- #name in base, and brands
VALUE_OPERATION(HasPrivateNameOptimize, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    THROW_UNLESS_OBJECT(base);
    JSObject *o = asObject(base);
    CacheableIdentifier identifier = CacheableIdentifier_fromCell(JSValue_asCell(fieldName));
    PropertySlot slot;
    PropertySlot_init(&slot);
    uint32_t attributes = 0;
    Structure *structure = structureOf(o);
    PropertyOffset offset = Structure_get(vm, structure, CacheableIdentifier_uid(identifier), &attributes);
    bool found = offset != invalidOffset;
    if (found)
        PropertySlot_setSlot(&slot, o, attributes, *JSObject_locationForOffset(o, offset), offset);
    if (Structure_isUncacheableDictionary(structure))
        PropertySlot_disableCaching(&slot);
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, callFrame->codeBlock, structure, cache, identifier))
        repatchInBy(ctx, callFrame->codeBlock, o, identifier, found, &slot, cache, AccessType_HasPrivateName);
    RETURN_VALUE(booleanValue(found));
}
VALUE_OPERATION(HasPrivateNameGaveUp, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    THROW_UNLESS_OBJECT(base);
    RETURN_VALUE(booleanValue(JSObject_hasPrivateField(ctx, asObject(base), Symbol_uid(fieldName))));
}
VALUE_OPERATION(HasPrivateNameMegamorphic, EncodedJSValue base, EncodedJSValue fieldName, Cache *cache)
{
    IC_PROLOGUE();
    if (!isObject(base))
        giveUp(vm, callFrame, cache, repatchInBySlowPathCall, AccessType_HasPrivateName);
    THROW_UNLESS_OBJECT(base);
    JSAtom uid = Symbol_uid(fieldName);
    bool found = JSObject_hasPrivateField(ctx, asObject(base), uid);
    const Structure *structure = structureOf(asObject(base));
    if (found && !Structure_isUncacheableDictionary(structure))
        MegamorphicCache_initAsHasHit(vm, VM_ensureMegamorphicCache(vm), StructureID_encode(structure), uid);
    else if (!found && !Structure_isDictionary(structure))
        MegamorphicCache_initAsHasMiss(vm, VM_ensureMegamorphicCache(vm), StructureID_encode(structure), uid);
    RETURN_VALUE(booleanValue(found));
}
VALUE_OPERATION(HasPrivateBrandOptimize, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    THROW_UNLESS_OBJECT(base);
    JSObject *o = asObject(base);
    bool found = JSObject_hasPrivateBrand(o, Symbol_uid(brand));
    CacheableIdentifier identifier = CacheableIdentifier_fromCell(JSValue_asCell(brand));
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, callFrame->codeBlock, structureOf(o), cache, identifier))
        repatchHasPrivateBrand(ctx, callFrame->codeBlock, o, identifier, found, cache);
    RETURN_VALUE(booleanValue(found));
}
VALUE_OPERATION(HasPrivateBrandGaveUp, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    THROW_UNLESS_OBJECT(base);
    RETURN_VALUE(booleanValue(JSObject_hasPrivateBrand(asObject(base), Symbol_uid(brand))));
}
VOID_OPERATION(CheckPrivateBrandOptimize, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION() || !JSObject_checkPrivateBrand(ctx, asObject(object), Symbol_uid(brand)))
        OPERATION_RETURN_VOID(vm);
    CacheableIdentifier identifier = CacheableIdentifier_fromCell(JSValue_asCell(brand));
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, callFrame->codeBlock, structureOf(asObject(object)), cache, identifier))
        repatchCheckPrivateBrand(ctx, callFrame->codeBlock, asObject(object), identifier, cache);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(CheckPrivateBrandGaveUp, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    JSValue object = objectOf(ctx, base);
    if (!HAS_EXCEPTION())
        JSObject_checkPrivateBrand(ctx, asObject(object), Symbol_uid(brand));
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(SetPrivateBrandOptimize, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    ASSERT(isObject(base) && isSymbol(brand));
    JSObject *o = asObject(base);
    Structure *oldStructure = structureOf(o);
    if (!JSObject_setPrivateBrand(ctx, o, Symbol_uid(brand)))
        OPERATION_RETURN_VOID(vm);
    CacheableIdentifier identifier = CacheableIdentifier_fromCell(JSValue_asCell(brand));
    if (PropertyInlineCache_considerRepatchingCacheBy(vm, callFrame->codeBlock, structureOf(o), cache, identifier))
        repatchSetPrivateBrand(ctx, callFrame->codeBlock, o, oldStructure, identifier, cache);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(SetPrivateBrandGaveUp, EncodedJSValue base, EncodedJSValue brand, Cache *cache)
{
    IC_PROLOGUE();
    cache->tookSlowPath = true;
    ASSERT(isObject(base) && isSymbol(brand));
    JSObject_setPrivateBrand(ctx, asObject(base), Symbol_uid(brand));
    OPERATION_RETURN_VOID(vm);
}
