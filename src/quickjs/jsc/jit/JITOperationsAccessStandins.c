/// Stand-ins of the first runs of Baseline's access, for the operations of the operations of caches (JITOperationsCaches.c). All are weak: the real one takes the place when it is linked. They do the real lookup and call the
/// real repatch functions of the caches, in the order of jit/JITOperations.cpp of JavaScriptCore (two-clause BSD); an operation that gives up asks the functions of the interpreter. No array profile is predicted here.
#include "PropertiesForCode.h"
#include "ElementsForCode.h"
#include "InstanceOf.h"
#include "InlineCacheInternals.h"
#include "InlineAccess.h"
#include "InlineCacheWanted.h"
#include "InlineCacheHandlers.h"
#include "MegamorphicCache.h"
#include "JSObjectProperties.h"
#include "operations.h"
#include "LinkBuffer.h"
#include "JITThunks.h"
#include <assert.h>

uint32_t Access_optimizeCalls, Access_gaveUpCalls;

#define WEAK __attribute__((weak))
#define VALUE(name, ...) WEAK JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(__VA_ARGS__)
#define VOID(name, ...) WEAK JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(__VA_ARGS__)
#define ENTER() \
    JSGlobalObject *ctx = cache->globalObject; \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm); \
    CallFrame *frame = VM_fields(vm)->topCallFrame; \
    frame->callSiteIndex = cache->callSiteIndex; \
    CodeBlock *code = frame->codeBlock; \
    (void)code; \
    Access_optimizeCalls++
#define ENTER_GAVE_UP() ENTER(); cache->tookSlowPath = true; Access_optimizeCalls--, Access_gaveUpCalls++
#define THREW() (VM_fields(vm)->exception != NULL)
#define END_IF_THREW() do { if (THREW()) OPERATION_RETURN(vm, 0); } while (0)
#define END_VOID_IF_THREW() do { if (THREW()) OPERATION_RETURN_VOID(vm); } while (0)
#define END(x) do { JSValue answer = (x); OPERATION_RETURN(vm, THREW() ? ValueEmpty : answer); } while (0)
#define END_BOOLEAN(x) do { bool answer = (x); OPERATION_RETURN(vm, THREW() ? ValueEmpty : answer ? ValueTrue : ValueFalse); } while (0)
#define END_WORD(x) do { bool answer = (x); OPERATION_RETURN(vm, !THREW() && answer); } while (0)

static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType; }
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static Structure *structureOf(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty ? JSCell_structure(JSValue_asCell(v)) : NULL; }
static bool consider(CodeBlock *code, PropertyInlineCache *cache, Structure *structure, CacheableIdentifier identifier)
{
    return PropertyInlineCache_considerRepatchingCacheBy(code->vm, code, structure, cache, identifier);
}
/// CacheableIdentifier::getCacheableIdentifier and the question whether it is an index; empty if the subscript is no name.
static CacheableIdentifier nameOf(JSGlobalObject *ctx, JSValue subscript, bool *isPrimitive)
{
    VM *vm = JS_GetRuntime(ctx);
    *isPrimitive = false;
    if (!JSValue_isCell(subscript) || subscript == ValueEmpty) {
        CacheableIdentifier i = nonStringPrimitiveKeyForSubscript(subscript);
        *isPrimitive = i.bits != 0;
        return i;
    }
    JSCell *cell = JSValue_asCell(subscript);
    uint32_t index;
    if (cell->type == StringType) {
        JSAtom atom = JSString_tryGetAtomConcurrently((JSString *)(void *)cell);
        if (!atom || JSAtom_parseIndex(vm, atom, &index))
            return (CacheableIdentifier){ 0 };
    } else if (cell->type != SymbolType)
        return (CacheableIdentifier){ 0 };
    return CacheableIdentifier_fromCell(cell);
}

static JSValue getAndConsider(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, JSValue thisValue, CacheableIdentifier identifier, bool isPrimitive)
{
    VM *vm = code->vm;
    PropertySlot slot;
    PropertySlot_init(&slot);
    JSAtom uid = CacheableIdentifier_uid(identifier);
    slot.thisValue = thisValue;
    if (!isObject(base)) {
        JSValue value = JSValue_get(ctx, base, uid, thisValue, &slot);
        if (!THREW() && structureOf(base) && slot.propertyType == PropertySlot_Value && consider(code, cache, structureOf(base), identifier))
            repatchGetBy(ctx, code, base, identifier, &slot, cache, cache->accessType, isPrimitive);
        return value;
    }
    bool found = JSObject_getPropertySlot(ctx, asObject(base), uid, &slot);
    if (THREW())
        return ValueException;
    if (consider(code, cache, structureOf(base), identifier))
        repatchGetBy(ctx, code, base, identifier, &slot, cache, cache->accessType, isPrimitive);
    return found ? PropertySlot_getValue(ctx, &slot, uid, thisValue) : ValueUndefined;
}
VALUE(GetByIdOptimize, EncodedJSValue base, PropertyInlineCache *cache)
{
    ENTER();
    END(getAndConsider(ctx, code, cache, base, base, cache->identifier, false));
}
VALUE(GetByIdGaveUp, EncodedJSValue base, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), base, NULL));
}
VALUE(GetByIdMegamorphic, EncodedJSValue base, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), base, NULL));
}
VALUE(GetByIdWithThisOptimize, EncodedJSValue base, EncodedJSValue thisValue, PropertyInlineCache *cache)
{
    ENTER();
    END(getAndConsider(ctx, code, cache, base, thisValue, cache->identifier, false));
}
VALUE(GetByIdWithThisGaveUp, EncodedJSValue base, EncodedJSValue thisValue, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), thisValue, NULL));
}
VALUE(GetByIdWithThisMegamorphic, EncodedJSValue base, EncodedJSValue thisValue, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END(JSValue_get(ctx, base, CacheableIdentifier_uid(cache->identifier), thisValue, NULL));
}
static JSValue getDirect(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, bool considers)
{
    VM *vm = code->vm;
    JSAtom uid = CacheableIdentifier_uid(cache->identifier);
    JSValue object = isObject(base) ? base : JSValue_toObject(ctx, base);
    if (THREW())
        return ValueException;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty, slot.thisValue = base;
    bool found = JSObject_getOwnPropertySlot(ctx, asObject(object), uid, &slot);
    if (THREW())
        return ValueException;
    if (considers && consider(code, cache, structureOf(base), cache->identifier))
        repatchGetBy(ctx, code, base, cache->identifier, &slot, cache, cache->accessType, false);
    return found ? PropertySlot_getValue(ctx, &slot, uid, base) : ValueUndefined;
}
VALUE(GetByIdDirectOptimize, EncodedJSValue base, PropertyInlineCache *cache)
{
    ENTER();
    END(getDirect(ctx, code, cache, base, true));
}
VALUE(GetByIdDirectGaveUp, EncodedJSValue base, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END(getDirect(ctx, code, cache, base, false));
}

VALUE(GetByValOptimize, EncodedJSValue base, EncodedJSValue subscript, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER();
    if (isObject(base) && JSValue_isInt32(subscript) && PropertyInlineCache_considerRepatchingCacheGeneric(vm, code, structureOf(base), cache))
        repatchArrayGetByVal(ctx, code, base, subscript, cache, AccessType_GetByVal);
    bool isPrimitive;
    CacheableIdentifier name = isObject(base) ? nameOf(ctx, subscript, &isPrimitive) : (CacheableIdentifier){ 0 };
    if (name.bits)
        END(getAndConsider(ctx, code, cache, base, base, name, isPrimitive));
    END(getByVal(ctx, base, subscript, profile));
}
VALUE(GetByValGaveUp, EncodedJSValue base, EncodedJSValue subscript, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER_GAVE_UP();
    END(getByVal(ctx, base, subscript, profile));
}
VALUE(GetByValMegamorphic, EncodedJSValue base, EncodedJSValue subscript, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER_GAVE_UP();
    END(getByVal(ctx, base, subscript, profile));
}
VALUE(GetByValWithThisOptimize, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER();
    (void)profile;
    if (isObject(base) && JSValue_isInt32(subscript) && PropertyInlineCache_considerRepatchingCacheGeneric(vm, code, structureOf(base), cache))
        repatchArrayGetByVal(ctx, code, base, subscript, cache, AccessType_GetByValWithThis);
    bool isPrimitive;
    CacheableIdentifier name = isObject(base) ? nameOf(ctx, subscript, &isPrimitive) : (CacheableIdentifier){ 0 };
    if (name.bits)
        END(getAndConsider(ctx, code, cache, base, thisValue, name, isPrimitive));
    END(getByValWithThis(ctx, base, subscript, thisValue));
}
VALUE(GetByValWithThisGaveUp, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER_GAVE_UP();
    (void)profile;
    END(getByValWithThis(ctx, base, subscript, thisValue));
}
VALUE(GetByValWithThisMegamorphic, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue, PropertyInlineCache *cache, ArrayProfile *profile)
{
    ENTER_GAVE_UP();
    (void)profile;
    END(getByValWithThis(ctx, base, subscript, thisValue));
}

static JSValue getPrivate(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, CacheableIdentifier name, bool considers)
{
    VM *vm = code->vm;
    JSValue object = isObject(base) ? base : JSValue_toObject(ctx, base);
    if (THREW())
        return ValueException;
    PropertySlot slot;
    PropertySlot_init(&slot);
    JSValue value = JSObject_getPrivateField(ctx, asObject(object), CacheableIdentifier_uid(name), &slot);
    if (THREW())
        return ValueException;
    if (considers && isObject(base) && consider(code, cache, structureOf(base), name))
        repatchGetBy(ctx, code, base, name, &slot, cache, cache->accessType, false);
    return value;
}
#define NAME_CELL(v) CacheableIdentifier_fromCell(JSValue_asCell(v))
#define PRIVATE_GETS(kind, considers, enter) \
    VALUE(GetPrivateName##kind, EncodedJSValue base, EncodedJSValue name, PropertyInlineCache *cache) \
    { \
        enter(); \
        END(getPrivate(ctx, code, cache, base, NAME_CELL(name), considers)); \
    } \
    VALUE(GetPrivateNameById##kind, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        enter(); \
        END(getPrivate(ctx, code, cache, base, cache->identifier, considers)); \
    }
PRIVATE_GETS(Optimize, true, ENTER) PRIVATE_GETS(GaveUp, false, ENTER_GAVE_UP) PRIVATE_GETS(Megamorphic, false, ENTER_GAVE_UP)

static JSObject *inBase(JSGlobalObject *ctx, JSValue base)
{
    if (isObject(base))
        return asObject(base);
    throwInvalidInParameterError(ctx, base);
    return NULL;
}
static bool inAndConsider(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSObject *base, CacheableIdentifier name, bool considers)
{
    VM *vm = code->vm;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_HasProperty, slot.thisValue = JSValue_fromCell(base);
    bool found = JSObject_getPropertySlot(ctx, base, CacheableIdentifier_uid(name), &slot);
    if (THREW())
        return false;
    if (considers && consider(code, cache, JSCell_structure(&base->cell), name))
        repatchInBy(ctx, code, base, name, found, &slot, cache, cache->accessType);
    return found;
}
#define INS(kind, considers, enter) \
    VALUE(InById##kind, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        enter(); \
        JSObject *object = inBase(ctx, base); \
        END_IF_THREW(); \
        END_BOOLEAN(inAndConsider(ctx, code, cache, object, cache->identifier, considers)); \
    } \
    VALUE(InByVal##kind, EncodedJSValue base, EncodedJSValue key, PropertyInlineCache *cache, ArrayProfile *profile) \
    { \
        enter(); \
        JSObject *object = inBase(ctx, base); \
        END_IF_THREW(); \
        if (considers && JSValue_isInt32(key) && PropertyInlineCache_considerRepatchingCacheGeneric(vm, code, structureOf(base), cache)) \
            repatchArrayInByVal(ctx, code, base, key, cache, AccessType_InByVal); \
        bool isPrimitive; \
        CacheableIdentifier name = nameOf(ctx, key, &isPrimitive); \
        if (considers && name.bits && !isPrimitive) \
            END_BOOLEAN(inAndConsider(ctx, code, cache, object, name, true)); \
        END_BOOLEAN(opInByVal(ctx, base, key, profile)); \
    } \
    VALUE(HasPrivateName##kind, EncodedJSValue base, EncodedJSValue name, PropertyInlineCache *cache) \
    { \
        enter(); \
        JSObject *object = inBase(ctx, base); \
        END_IF_THREW(); \
        PropertySlot slot; \
        PropertySlot_init(&slot); \
        bool found = JSObject_hasPrivateField(ctx, object, Symbol_uid(name)); \
        if (found) \
            JSObject_getPrivateField(ctx, object, Symbol_uid(name), &slot); \
        END_IF_THREW(); \
        if (considers && consider(code, cache, structureOf(base), NAME_CELL(name))) \
            repatchInBy(ctx, code, object, NAME_CELL(name), found, &slot, cache, AccessType_HasPrivateName); \
        END_BOOLEAN(found); \
    }
INS(Optimize, true, ENTER) INS(GaveUp, false, ENTER_GAVE_UP) INS(Megamorphic, false, ENTER_GAVE_UP)
#define BRANDS(kind, considers, enter) \
    VALUE(HasPrivateBrand##kind, EncodedJSValue base, EncodedJSValue brand, PropertyInlineCache *cache) \
    { \
        enter(); \
        JSObject *object = inBase(ctx, base); \
        END_IF_THREW(); \
        bool found = JSObject_hasPrivateBrand(object, Symbol_uid(brand)); \
        if (considers && consider(code, cache, structureOf(base), NAME_CELL(brand))) \
            repatchHasPrivateBrand(ctx, code, object, NAME_CELL(brand), found, cache); \
        END_BOOLEAN(found); \
    } \
    VOID(CheckPrivateBrand##kind, EncodedJSValue base, EncodedJSValue brand, PropertyInlineCache *cache) \
    { \
        enter(); \
        JSValue object = isObject(base) ? base : JSValue_toObject(ctx, base); \
        END_VOID_IF_THREW(); \
        JSObject_checkPrivateBrand(ctx, asObject(object), Symbol_uid(brand)); \
        END_VOID_IF_THREW(); \
        if (considers && consider(code, cache, structureOf(object), NAME_CELL(brand))) \
            repatchCheckPrivateBrand(ctx, code, asObject(object), NAME_CELL(brand), cache); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID(SetPrivateBrand##kind, EncodedJSValue base, EncodedJSValue brand, PropertyInlineCache *cache) \
    { \
        enter(); \
        Structure *old = structureOf(base); \
        JSObject_setPrivateBrand(ctx, asObject(base), Symbol_uid(brand)); \
        END_VOID_IF_THREW(); \
        if (considers && consider(code, cache, structureOf(base), NAME_CELL(brand))) \
            repatchSetPrivateBrand(ctx, code, asObject(base), old, NAME_CELL(brand), cache); \
        OPERATION_RETURN_VOID(vm); \
    }
BRANDS(Optimize, true, ENTER) BRANDS(GaveUp, false, ENTER_GAVE_UP)

/// The put, and behind it the place if its kind is still the same.
static void putAndConsider(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, CacheableIdentifier name, JSValue value, bool isStrict, bool isDirect, bool considers, bool isPrimitive)
{
    VM *vm = code->vm;
    AccessType type = cache->accessType;
    PutPropertySlot slot = { .isStrictMode = isStrict };
    Structure *old = structureOf(base);
    if (isDirect)
        JSObject_putDirectWithReify(ctx, asObject(base), CacheableIdentifier_uid(name), value, &slot, &old);
    else
        JSValue_put(ctx, base, CacheableIdentifier_uid(name), value, base, &slot);
    if (THREW() || !considers || type != cache->accessType || !isObject(base))
        return;
    if (consider(code, cache, old, name))
        repatchPutBy(ctx, code, base, old, name, &slot, cache, type, isPrimitive);
}
#define PUT_BY_ID(name, kind, isStrict, isDirect, considers, enter) \
    VOID(name##kind, EncodedJSValue value, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        enter(); \
        putAndConsider(ctx, code, cache, base, cache->identifier, value, isStrict, isDirect, considers, false); \
        OPERATION_RETURN_VOID(vm); \
    }
#define PUTS_BY_ID(name, isStrict, isDirect) PUT_BY_ID(name, Optimize, isStrict, isDirect, true, ENTER) PUT_BY_ID(name, GaveUp, isStrict, isDirect, false, ENTER_GAVE_UP)
PUTS_BY_ID(PutByIdStrict, true, false) PUTS_BY_ID(PutByIdSloppy, false, false) PUTS_BY_ID(PutByIdDirectStrict, true, true) PUTS_BY_ID(PutByIdDirectSloppy, false, true)
PUT_BY_ID(PutByIdStrict, Megamorphic, true, false, false, ENTER_GAVE_UP) PUT_BY_ID(PutByIdSloppy, Megamorphic, false, false, false, ENTER_GAVE_UP)

static void putByValAndConsider(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, JSValue subscript, JSValue value, ArrayProfile *profile, bool isStrict, bool isDirect, bool considers)
{
    if (considers && isObject(base)) {
        if (JSValue_isInt32(subscript) && !(JSValue_asCell(base)->indexingTypeAndMisc & CopyOnWrite) && PropertyInlineCache_considerRepatchingCacheGeneric(code->vm, code, structureOf(base), cache))
            repatchArrayPutByVal(ctx, code, base, subscript, cache, cache->accessType);
        bool isPrimitive;
        CacheableIdentifier name = nameOf(ctx, subscript, &isPrimitive);
        if (name.bits) {
            putAndConsider(ctx, code, cache, base, name, value, isStrict, isDirect, true, isPrimitive);
            return;
        }
    }
    if (isDirect)
        directPutByVal(ctx, asObject(base), subscript, value, isStrict);
    else
        putByVal(ctx, base, subscript, value, isStrict, profile);
}
#define PUT_BY_VAL(name, kind, isStrict, isDirect, considers, enter) \
    VOID(name##kind, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, PropertyInlineCache *cache, ArrayProfile *profile) \
    { \
        enter(); \
        putByValAndConsider(ctx, code, cache, base, subscript, value, profile, isStrict, isDirect, considers); \
        OPERATION_RETURN_VOID(vm); \
    }
#define PUTS_BY_VAL(name, isStrict, isDirect) PUT_BY_VAL(name, Optimize, isStrict, isDirect, true, ENTER) PUT_BY_VAL(name, GaveUp, isStrict, isDirect, false, ENTER_GAVE_UP)
PUTS_BY_VAL(PutByValStrict, true, false) PUTS_BY_VAL(PutByValSloppy, false, false) PUTS_BY_VAL(DirectPutByValStrict, true, true) PUTS_BY_VAL(DirectPutByValSloppy, false, true)
PUT_BY_VAL(PutByValStrict, Megamorphic, true, false, false, ENTER_GAVE_UP) PUT_BY_VAL(PutByValSloppy, Megamorphic, false, false, false, ENTER_GAVE_UP)

typedef bool PutPrivate(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, PutPropertySlot *slot);
static void putPrivate(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, CacheableIdentifier name, JSValue value, PutPrivate *put, bool considers)
{
    VM *vm = code->vm;
    JSValue object = isObject(base) ? base : JSValue_toObject(ctx, base);
    if (THREW())
        return;
    Structure *old = structureOf(object);
    PutPropertySlot slot = { .isStrictMode = true };
    put(ctx, asObject(object), CacheableIdentifier_uid(name), value, &slot);
    if (!THREW() && considers && consider(code, cache, old, name))
        repatchPutBy(ctx, code, object, old, name, &slot, cache, cache->accessType, false);
}
#define PUT_PRIVATE(name, idName, kind, function, considers, enter) \
    VOID(name##kind, EncodedJSValue base, EncodedJSValue field, EncodedJSValue value, PropertyInlineCache *cache, ArrayProfile *profile) \
    { \
        enter(); \
        (void)profile; \
        putPrivate(ctx, code, cache, base, NAME_CELL(field), value, function, considers); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID(idName##kind, EncodedJSValue value, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        enter(); \
        putPrivate(ctx, code, cache, base, cache->identifier, value, function, considers); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_PRIVATE(PutByValDefinePrivateField, PutByIdDefinePrivateFieldStrict, Optimize, JSObject_definePrivateField, true, ENTER)
PUT_PRIVATE(PutByValDefinePrivateField, PutByIdDefinePrivateFieldStrict, GaveUp, JSObject_definePrivateField, false, ENTER_GAVE_UP)
PUT_PRIVATE(PutByValSetPrivateField, PutByIdSetPrivateFieldStrict, Optimize, JSObject_setPrivateField, true, ENTER)
PUT_PRIVATE(PutByValSetPrivateField, PutByIdSetPrivateFieldStrict, GaveUp, JSObject_setPrivateField, false, ENTER_GAVE_UP)

static bool deleteAndConsider(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, JSValue base, JSValue subscript, CacheableIdentifier name, bool isStrict, bool considers)
{
    VM *vm = code->vm;
    bool isPrimitive = false;
    if (!name.bits && considers && isObject(base)) {
        if (JSValue_isInt32(subscript) && PropertyInlineCache_considerRepatchingCacheGeneric(vm, code, structureOf(base), cache))
            repatchArrayDeleteByVal(ctx, code, base, subscript, cache, cache->accessType);
        name = nameOf(ctx, subscript, &isPrimitive);
    }
    if (!name.bits || isPrimitive)
        return deleteByVal(ctx, base, subscript, isStrict);
    JSValue object = isObject(base) ? base : JSValue_toObject(ctx, base);
    if (THREW())
        return false;
    uint32_t index;
    if (JSAtom_parseIndex(vm, CacheableIdentifier_uid(name), &index))
        return deleteByVal(ctx, object, JSValue_fromDouble(index), isStrict);
    Structure *old = structureOf(object);
    DeletePropertySlot slot;
    bool couldDelete = JSObject_deleteProperty(ctx, asObject(object), CacheableIdentifier_uid(name), &slot);
    if (THREW())
        return false;
    if (!couldDelete && isStrict) {
        JS_ThrowTypeError(ctx, "Unable to delete property.");
        return false;
    }
    if (considers && isObject(base) && consider(code, cache, old, name))
        repatchDeleteBy(ctx, code, &slot, base, old, name, cache, cache->accessType);
    return couldDelete;
}
#define DELETES(mode, isStrict, kind, considers, enter) \
    VALUE(DeleteById##mode##kind, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        enter(); \
        END_WORD(deleteAndConsider(ctx, code, cache, base, ValueEmpty, cache->identifier, isStrict, considers)); \
    } \
    VALUE(DeleteByVal##mode##kind, EncodedJSValue base, EncodedJSValue subscript, PropertyInlineCache *cache) \
    { \
        enter(); \
        END_WORD(deleteAndConsider(ctx, code, cache, base, subscript, (CacheableIdentifier){ 0 }, isStrict, considers)); \
    }
DELETES(Strict, true, Optimize, true, ENTER) DELETES(Sloppy, false, Optimize, true, ENTER) DELETES(Strict, true, GaveUp, false, ENTER_GAVE_UP) DELETES(Sloppy, false, GaveUp, false, ENTER_GAVE_UP)

VALUE(InstanceOfOptimize, EncodedJSValue value, EncodedJSValue prototype, PropertyInlineCache *cache)
{
    ENTER();
    bool found = defaultHasInstance(ctx, value, prototype) > 0;
    END_IF_THREW();
    if (PropertyInlineCache_considerRepatchingCacheGeneric(vm, code, structureOf(value), cache))
        repatchInstanceOf(ctx, code, value, prototype, cache, found);
    END_BOOLEAN(found);
}
VALUE(InstanceOfGaveUp, EncodedJSValue value, EncodedJSValue prototype, PropertyInlineCache *cache)
{
    ENTER_GAVE_UP();
    END_BOOLEAN(defaultHasInstance(ctx, value, prototype) > 0);
}

/// The operations of caches, called by a handler that adds a property and has no room for it.
WEAK JIT_OPERATION_ATTRIBUTES void operationReallocateButterflyAndTransition(VM *vm, JSObject *o, const InlineCacheHandler *handler, EncodedJSValue value)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_incrementDeferralDepth(vm);
    JSObject_nukeStructureAndSetButterfly(vm, o, handler->structureID, JSObject_allocateMoreOutOfLineStorage(NULL, o, handler->u.s2.oldSize / 8, handler->u.s2.newSize / 8));
    *JSObject_locationForOffset(o, handler->accessCase->offset) = value;
    JSObject_setStructure(vm, o, StructureID_decode(handler->u.s2.newStructureID));
    Heap_writeBarrierOwner(vm, &o->cell);
    Heap_decrementDeferralDepth(vm);
}

/// The handlers by index's thunk where there is one. A case that nobody has written goes on to the next handler, at last to the slow operation: right for every case, only slow.
uint32_t Access_handlersNobodyWrote;
WEAK int InlineCacheCompiler_indexedThunk(AccessCaseType type, AccessType access) { return (void)type, (void)access, -1; }
/// commonJITThunkIDForStatelessHandler, the cases of `length` and `lastIndex`.
static int lengthThunk(AccessCaseType type, AccessType access)
{
#define FOUR(prefix) \
    switch ((int)type) { \
    case AccessCase_ArrayLength: return ThunkID_##prefix##ArrayLengthHandler; \
    case AccessCase_StringLength: return ThunkID_##prefix##StringLengthHandler; \
    case AccessCase_DirectArgumentsLength: return ThunkID_##prefix##DirectArgumentsLengthHandler; \
    case AccessCase_ScopedArgumentsLength: return ThunkID_##prefix##ScopedArgumentsLengthHandler; \
    case AccessCase_RegExpLastIndexLoad: return ThunkID_##prefix##RegExpLastIndexLoadHandler; \
    } \
    return -1
    switch ((int)access) {
    case AccessType_GetByIdWithThis:
        if (type == AccessCase_ArrayLength || type == AccessCase_StringLength)
            return type == AccessCase_ArrayLength ? ThunkID_GetByIdWithThisArrayLengthHandler : ThunkID_GetByIdWithThisStringLengthHandler;
        [[fallthrough]];
    case AccessType_GetById: case AccessType_GetByIdDirect: FOUR(GetById);
    case AccessType_GetByVal: FOUR(GetByVal);
    case AccessType_GetByValWithThis: FOUR(GetByValWithThis);
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy:
        return type == AccessCase_ArrayLengthStore ? ThunkID_PutByIdArrayLengthStoreHandler : type == AccessCase_RegExpLastIndexStore ? ThunkID_PutByIdRegExpLastIndexStoreHandler : -1;
    }
#undef FOUR
    return -1;
}
WEAK const void *JITThunks_handlerThunk(VM *vm, AccessCaseType type, AccessType access)
{
    int indexed = lengthThunk(type, access);
    if (indexed < 0)
        indexed = InlineCacheCompiler_indexedThunk(type, access);
    if (indexed >= 0)
        return JITThunks_get(vm, (CommonJITThunkID)indexed);
    static ExecutableMemoryHandle *goesOn;
    Access_handlersNobodyWrote++;
    if (goesOn)
        return goesOn->start;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *masm = MacroAssembler_new(&arena);
    InlineCacheCompiler_emitICStubPrologue(masm);
    InlineCacheCompiler_emitDataICJumpNextHandler(masm);
    goesOn = LinkBuffer_finalizeCode(LinkBuffer_new(masm, vm, Profile_InlineCache, JITCompilationMustSucceed), "stand-in: goes on");
    Arena_end(&arena);
    return goesOn->start;
}

/// The caches's InlineAccess.c: what it says for a place of Baseline, where no code is written anew.
WEAK bool InlineAccess_generateSelfPropertyAccess(PropertyInlineCache *cache, Structure *structure, PropertyOffset offset) { return assert(!cache->isRepatching), (void)structure, (void)offset, false; }
WEAK bool InlineAccess_canGenerateSelfPropertyReplace(const PropertyInlineCache *cache, PropertyOffset offset) { return assert(!cache->isRepatching), (void)offset, false; }
WEAK bool InlineAccess_generateSelfPropertyReplace(PropertyInlineCache *cache, Structure *structure, PropertyOffset offset) { return assert(!cache->isRepatching), (void)structure, (void)offset, false; }
WEAK bool InlineAccess_isCacheableArrayLength(const PropertyInlineCache *cache, const JSObject *array) { return (void)array, cache->preconfiguredCacheType == CacheType_ArrayLength; }
WEAK bool InlineAccess_generateArrayLength(PropertyInlineCache *cache, const JSObject *array) { return assert(!cache->isRepatching), (void)array, false; }
WEAK bool InlineAccess_isCacheableStringLength(const PropertyInlineCache *cache) { return cache->preconfiguredCacheType == CacheType_StringLength; }
WEAK bool InlineAccess_generateStringLength(PropertyInlineCache *cache) { return assert(!cache->isRepatching), false; }
WEAK bool InlineAccess_generateSelfInAccess(PropertyInlineCache *cache, Structure *structure) { return assert(!cache->isRepatching), (void)structure, false; }
/// The stubs of the FTL: a getter that code could do by itself is called like any other.
WEAK bool InlineCacheCompiler_canEmitIntrinsicGetter(const PropertyInlineCache *cache, const JSFunction *getter, const Structure *structure) { return (void)cache, (void)getter, (void)structure, false; }

/// The driver has the place in the runtime. Here one for the process, and its pass at the end of a collection.
WEAK MegamorphicCache **VM_megamorphicCacheSlot(VM *vm)
{
    static MegamorphicCache *cache;
    (void)vm;
    return &cache;
}
void MegamorphicCache_registerWithHeap(void);
__attribute__((constructor)) static void registerMegamorphicCache(void) { MegamorphicCache_registerWithHeap(); }
