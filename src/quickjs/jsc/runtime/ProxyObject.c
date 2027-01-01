/// Proxies. After runtime/ProxyObject.cpp of JavaScriptCore in Bun's version (two-clause BSD); its texts of errors are those of today's Lokma as well, the reading and making of descriptors is from the standard.
/// A name that is an index comes as a number and gets an atom, for a trap wants a text. A private name never meets the handler: the field lies in the proxy itself.
#include "ProxyObject.h"
#include "StructureInternals.h"
#include "frame.h"
#include "wtf.h"
#include "JSString.h"

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};
static VM *vmOf(const JSObject *o) { return MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm; }
static bool hasException(VM *vm) { return VM_fields(vm)->exception; }
static bool isObject(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType; }
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static ProxyObject *asProxy(JSObject *o) { return (ProxyObject *)(void *)o; }
/// The value was given to us with a count; from here on the stack holds it.
static JSValue taken(VM *vm, JSValue v)
{
    if (v != ValueException)
        Heap_unprotect(vm, v);
    return v;
}

/// A name in both its forms.
typedef struct Key { JSAtom name; uint32_t index; bool isIndex; } Key;
static Key keyOf(JSAtom name) { return JSAtom_isInt(name) ? (Key){ name, name & ~JSAtom_tagInt, true } : (Key){ name, 0, false }; }
static bool getOwnProperty(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot) { return k.isIndex ? JSObject_getOwnPropertySlotByIndex(ctx, o, k.index, slot) : JSObject_getOwnPropertySlot(ctx, o, k.name, slot); }
static bool getProperty(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot) { return k.isIndex ? JSObject_getPropertySlotByIndex(ctx, o, k.index, slot) : JSObject_getPropertySlot(ctx, o, k.name, slot); }
/// getOwnPropertyDescriptor: what the target itself says. Whoever calls asks for an exception.
static bool describe(JSGlobalObject *ctx, JSObject *target, Key k, PropertySlot *slot)
{
    PropertySlot_init(slot);
    slot->internalMethodType = InternalMethodType_GetOwnProperty;
    return getOwnProperty(ctx, target, k, slot);
}
static bool isConfigurable(const PropertySlot *own) { return !(own->attributes & DontDelete); }
static GetterSetter *pairOf(const PropertySlot *own) { return own->attributes & Accessor ? (GetterSetter *)(void *)JSValue_asCell(own->value) : NULL; }

static void throwRevoked(JSGlobalObject *ctx) { JS_ThrowTypeError(ctx, "Proxy has already been revoked. No more operations are allowed to be performed on it"); }
static void throwWithName(JSGlobalObject *ctx, const char *format, JSAtom name)
{
    const char *text = JS_AtomToCString(ctx, name);
    if (!text)
        return;
    JS_ThrowTypeError(ctx, format, text);
    JS_FreeCString(ctx, text);
}
/// isSafeToRecurseSoft. False: it threw.
static bool canRecurse(JSGlobalObject *ctx, VM *vm)
{
    if ((uintptr_t)__builtin_frame_address(0) >= (uintptr_t)VM_fields(vm)->softStackLimit)
        return true;
    throwStackOverflowError(ctx);
    return false;
}

static bool isHandlerTrapsCacheValid(const ProxyObject *p, const JSObject *handler)
{
    if (handler->cell.structureID != p->handlerStructureID)
        return false;
    return JSValue_asCell(Structure_storedPrototype(JSCell_structure(&handler->cell), handler))->structureID == p->handlerPrototypeStructureID;
}
static JSObject *callableTrap(JSGlobalObject *ctx, JSValue value, JSAtom name)
{
    if (value == ValueUndefined || value == ValueNull)
        return NULL;
    if (JSValue_isCallable(value))
        return asObject(value);
    throwWithName(ctx, "'%s' property of a Proxy's handler should be callable", name);
    return NULL;
}
static bool isObjectPrototype(JSValue v)
{
    if (!isObject(v))
        return false;
    JSGlobalObject *realm = JSCell_structure(JSValue_asCell(v))->realm;
    return realm && asObject(v) == JSGlobalObject_objectPrototype(realm);
}
/// NULL: no trap, or an exception.
static JSObject *getHandlerTrap(JSGlobalObject *ctx, ProxyObject *p, JSObject *handler, JSAtom name, HandlerTrap trap)
{
    VM *vm = vmOf(&p->object);
    const bool isCacheValid = p->handlerStructureID && isHandlerTrapsCacheValid(p, handler);
    if (isCacheValid) {
        uint8_t offset = p->handlerTrapsOffsetsCache[trap];
        if (offset == ProxyHandlerOffset_hasNoTrap)
            return NULL;
        if (offset != ProxyHandlerOffset_needsFullLookup)
            return callableTrap(ctx, *JSObject_locationForOffset(handler, offset), name);
    } else if (p->handlerStructureID)
        __builtin_memset(p->handlerTrapsOffsetsCache, ProxyHandlerOffset_needsFullLookup, sizeof p->handlerTrapsOffsetsCache);
    Structure *s = JSCell_structure(&handler->cell);
    JSValue prototype = Structure_storedPrototype(s, handler);
    const bool isChainCacheable = handler->cell.type == FinalObjectType && Structure_hasMonoProto(s) && !Structure_isDictionary(s) && isObjectPrototype(prototype)
        && !Structure_isDictionary(JSCell_structure(JSValue_asCell(prototype)));
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.thisValue = JSValue_fromCell(handler);
    bool hasProperty = JSObject_getPropertySlot(ctx, handler, name, &slot);
    if (hasException(vm))
        return NULL;
    const bool isUnset = slot.propertyType == PropertySlot_Unset;
    if (isChainCacheable && (isUnset || (slot.isCacheable && slot.propertyType == PropertySlot_Value && slot.slotBase == handler))) {
        p->handlerTrapsOffsetsCache[trap] = isUnset ? ProxyHandlerOffset_hasNoTrap : slot.cachedOffset >= ProxyHandlerOffset_hasNoTrap ? ProxyHandlerOffset_needsFullLookup : (uint8_t)slot.cachedOffset;
        if (!isCacheValid) {
            p->handlerStructureID = handler->cell.structureID;
            p->handlerPrototypeStructureID = JSValue_asCell(prototype)->structureID;
            Heap_writeBarrierOwner(vm, &p->object.cell);
        }
    }
    if (!hasProperty)
        return NULL;
    JSValue value = PropertySlot_getValue(ctx, &slot, name, JSValue_fromCell(handler));
    return value == ValueException ? NULL : callableTrap(ctx, value, name);
}
static bool hasNone(const ProxyObject *p, HandlerTrap a, HandlerTrap b)
{
    JSValue handler = ProxyObject_handler(p);
    return handler != ValueNull && p->handlerStructureID && isHandlerTrapsCacheValid(p, asObject(handler)) && p->handlerTrapsOffsetsCache[a] == ProxyHandlerOffset_hasNoTrap && p->handlerTrapsOffsetsCache[b] == ProxyHandlerOffset_hasNoTrap;
}
bool ProxyObject_forwardsGetOwnPropertyNamesToTarget(const ProxyObject *p, bool withDontEnum) { return hasNone(p, HandlerTrap_OwnKeys, withDontEnum ? HandlerTrap_OwnKeys : HandlerTrap_GetOwnPropertyDescriptor); }
bool ProxyObject_forwardsOwnPropertyDefinitionToTarget(const ProxyObject *p) { return hasNone(p, HandlerTrap_GetOwnPropertyDescriptor, HandlerTrap_DefineProperty); }
JSObject *ProxyObject_callTargetIfKnownToHaveNoApplyTrap(const ProxyObject *p) { return ProxyObject_isCallableProxy(p) && hasNone(p, HandlerTrap_Apply, HandlerTrap_Apply) ? ProxyObject_target(p) : NULL; }

/// What stands in front of every trap. Default_: ask the target; Threw_: an exception is there.
typedef enum Way { Way_Trap, Way_Default, Way_Threw } Way;
typedef struct Trap { VM *vm; JSObject *target, *function; JSValue handler; } Trap;
static Way enter(JSGlobalObject *ctx, JSObject *o, JSAtom name, HandlerTrap trap, Trap *t)
{
    ProxyObject *p = asProxy(o);
    *t = (Trap){ .vm = vmOf(o), .handler = ProxyObject_handler(p) };
    if (!canRecurse(ctx, t->vm))
        return Way_Threw;
    if (t->handler == ValueNull)
        return throwRevoked(ctx), Way_Threw;
    t->target = ProxyObject_target(p);
    t->function = getHandlerTrap(ctx, p, asObject(t->handler), name, trap);
    return t->function ? Way_Trap : hasException(t->vm) ? Way_Threw : Way_Default;
}
/// ValueException: it threw.
static JSValue callTrap(JSGlobalObject *ctx, const Trap *t, uint32_t argc, const JSValue *args) { return taken(t->vm, JSC_call(ctx, JSValue_fromCell(t->function), t->handler, argc, args)); }
static JSValue nameAsValue(JSGlobalObject *ctx, VM *vm, Key k) { return taken(vm, JS_AtomToValue(ctx, k.name)); }
static bool toBoolean(JSGlobalObject *ctx, JSValue v) { return JS_ToBool(ctx, v) > 0; }
static bool mayBindGetTrapResult(const JSObject *target) { return Structure_hasAnyOfBitFieldFlags(JSCell_structure(&target->cell), Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties); }
static bool isClosedOrHasFixedProperties(const JSObject *target) { return Structure_hasAnyOfBitFieldFlags(JSCell_structure(&target->cell), Structure_didPreventExtensions | Structure_hasNonConfigurableProperties); }
static bool isPrivate(JSObject *o, Key k) { return !k.isIndex && JSAtom_isPrivateName(vmOf(o), k.name); }

static bool performGet(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot)
{
    Trap t;
    JSValue receiver = slot->thisValue == ValueEmpty ? JSValue_fromCell(o) : slot->thisValue, result;
    switch (enter(ctx, o, JS_ATOM_get, HandlerTrap_Get, &t)) {
    case Way_Threw:
        return false;
    case Way_Default: {
        PropertySlot own;
        PropertySlot_init(&own);
        own.thisValue = receiver;
        result = getProperty(ctx, t.target, k, &own) ? PropertySlot_getValue(ctx, &own, k.name, receiver) : ValueUndefined;
        if (hasException(t.vm))
            return false;
        break;
    }
    case Way_Trap: {
        JSValue name = nameAsValue(ctx, t.vm, k);
        if (name == ValueException)
            return false;
        result = callTrap(ctx, &t, 3, (JSValue[]){ JSValue_fromCell(t.target), name, receiver });
        if (result == ValueException)
            return false;
        PropertySlot own;
        if (mayBindGetTrapResult(t.target) && describe(ctx, t.target, k, &own) && !isConfigurable(&own)) {
            GetterSetter *pair = pairOf(&own);
            if (!pair && own.attributes & ReadOnly && !JS_IsSameValue(ctx, own.value, result))
                JS_ThrowTypeError(ctx, "Proxy handler's 'get' result of a non-configurable and non-writable property should be the same value as the target's property");
            else if (pair && GetterSetter_isGetterNull(pair) && result != ValueUndefined)
                JS_ThrowTypeError(ctx, "Proxy handler's 'get' result of a non-configurable accessor property without a getter should be undefined");
        }
        if (hasException(t.vm))
            return false;
        break;
    }
    }
    PropertySlot_setSlot(slot, o, 0, result, invalidOffset);
    slot->propertyType = PropertySlot_ProxyObject;
    return true;
}

static void completePropertyDescriptor(PropertyDescriptor *d)
{
    if (!(d->present & (Descriptor_hasGet | Descriptor_hasSet)) && !(d->present & Descriptor_hasWritable))
        d->attributes |= ReadOnly;
    if (!(d->present & Descriptor_hasEnumerable))
        d->attributes |= DontEnum;
    if (!(d->present & Descriptor_hasConfigurable))
        d->attributes |= DontDelete;
    d->present |= Descriptor_hasEnumerable | Descriptor_hasConfigurable | (d->present & (Descriptor_hasGet | Descriptor_hasSet) ? Descriptor_hasGet | Descriptor_hasSet : Descriptor_hasValue | Descriptor_hasWritable);
}
static bool finishGetOwnProperty(JSGlobalObject *ctx, JSObject *slotBase, JSObject *target, Key k, JSValue trapResult, PropertySlot *slot)
{
    VM *vm = vmOf(target);
    if (trapResult == ValueUndefined && !isClosedOrHasFixedProperties(target))
        return false;
    if (trapResult != ValueUndefined && !isObject(trapResult))
        return JS_ThrowTypeError(ctx, "result of 'getOwnPropertyDescriptor' call should either be an Object or undefined"), false;
    PropertySlot own;
    bool isDefined = describe(ctx, target, k, &own);
    if (hasException(vm))
        return false;
    if (trapResult == ValueUndefined) {
        if (!isDefined)
            return false;
        if (!isConfigurable(&own))
            return JS_ThrowTypeError(ctx, "When the result of 'getOwnPropertyDescriptor' is undefined the target must be configurable"), false;
        if (!JSObject_isExtensible(ctx, target) && !hasException(vm))
            JS_ThrowTypeError(ctx, "When 'getOwnPropertyDescriptor' returns undefined, the 'target' of a Proxy should be extensible");
        return false;
    }
    bool isExtensible = JSObject_isExtensible(ctx, target);
    if (hasException(vm))
        return false;
    PropertyDescriptor d;
    if (!toPropertyDescriptor(ctx, trapResult, &d))
        return false;
    completePropertyDescriptor(&d);
    if (PropertyDescriptor_validate(&d, isDefined ? &own : NULL, isExtensible) != PropertyRefusal_None)
        return hasException(vm) ? false : (JS_ThrowTypeError(ctx, "Result from 'getOwnPropertyDescriptor' fails the IsCompatiblePropertyDescriptor test"), false);
    if (d.attributes & DontDelete) {
        if (!isDefined || isConfigurable(&own))
            return JS_ThrowTypeError(ctx, "Result from 'getOwnPropertyDescriptor' can't be non-configurable when the 'target' doesn't have it as an own property or if it is a configurable own property on 'target'"), false;
        if (d.present & Descriptor_hasWritable && d.attributes & ReadOnly && !(own.attributes & (ReadOnly | Accessor)))
            return JS_ThrowTypeError(ctx, "Result from 'getOwnPropertyDescriptor' can't be non-configurable and non-writable when the target's property is writable"), false;
    }
    if (d.present & (Descriptor_hasGet | Descriptor_hasSet))
        PropertySlot_setSlot(slot, slotBase, (d.attributes & ~ReadOnly) | Accessor, JSValue_fromCell(GetterSetter_create(vm, ctx, d.getter, d.setter)), invalidOffset);
    else
        PropertySlot_setSlot(slot, slotBase, d.attributes, d.value, invalidOffset);
    return true;
}
static bool performInternalMethodGetOwnProperty(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_getOwnPropertyDescriptor, HandlerTrap_GetOwnPropertyDescriptor, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return getOwnProperty(ctx, t.target, k, slot);
    case Way_Trap:
        break;
    }
    JSValue name = nameAsValue(ctx, t.vm, k);
    if (name == ValueException)
        return false;
    JSValue result = callTrap(ctx, &t, 2, (JSValue[]){ JSValue_fromCell(t.target), name });
    return result != ValueException && finishGetOwnProperty(ctx, o, t.target, k, result, slot);
}
static bool performHasProperty(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_has, HandlerTrap_Has, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return getProperty(ctx, t.target, k, slot);
    case Way_Trap:
        break;
    }
    JSValue name = nameAsValue(ctx, t.vm, k);
    if (name == ValueException)
        return false;
    JSValue result = callTrap(ctx, &t, 2, (JSValue[]){ JSValue_fromCell(t.target), name });
    if (result == ValueException)
        return false;
    if (toBoolean(ctx, result)) {
        PropertySlot_setSlot(slot, o, 0, ValueUndefined, invalidOffset);
        return true;
    }
    PropertySlot own;
    if (isClosedOrHasFixedProperties(t.target) && describe(ctx, t.target, k, &own)) {
        if (!isConfigurable(&own))
            JS_ThrowTypeError(ctx, "Proxy 'has' must return 'true' for non-configurable properties");
        else if (!JSObject_isExtensible(ctx, t.target) && !hasException(t.vm))
            JS_ThrowTypeError(ctx, "Proxy 'has' must return 'true' for a non-extensible 'target' object with a configurable property");
    }
    return false;
}
static bool getOwnPropertySlotCommon(JSGlobalObject *ctx, JSObject *o, Key k, PropertySlot *slot)
{
    bool found = false;
    if (isPrivate(o, k))
        found = JSObject_getOwnPropertySlotOrdinary(ctx, o, k.name, slot);
    else {
        switch ((InternalMethodType)slot->internalMethodType) {
        case InternalMethodType_Get:
            found = performGet(ctx, o, k, slot);
            break;
        case InternalMethodType_HasProperty:
            found = performHasProperty(ctx, o, k, slot);
            break;
        case InternalMethodType_GetOwnProperty:
            found = performInternalMethodGetOwnProperty(ctx, o, k, slot);
            break;
        case InternalMethodType_VMInquiry:
            break;
        }
    }
    PropertySlot_disableCaching(slot);
    slot->isTaintedByOpaqueObject = true;
    return found;
}
static bool getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot) { return getOwnPropertySlotCommon(ctx, o, keyOf(name), slot); }
#define WITH_KEY(type, call) Key k = { JSAtom_fromIndex(ctx, index), index, true }; type answer = call; JS_FreeAtomRT(vmOf(o), k.name); return answer
static bool getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot) { WITH_KEY(bool, getOwnPropertySlotCommon(ctx, o, k, slot)); }

static PropertyRefusal performPut(JSGlobalObject *ctx, JSObject *o, Key k, JSValue value, JSValue receiver, PutPropertySlot *slot, bool isStrictMode)
{
    Trap t;
    if (isPrivate(o, k))
        return JSObject_putOrdinary(ctx, o, k.name, value, receiver, slot);
    switch (enter(ctx, o, JS_ATOM_set, HandlerTrap_Set, &t)) {
    case Way_Threw:
        return PropertyRefusal_Threw;
    case Way_Default:
        return k.isIndex ? JSObject_putByIndexWithReceiver(ctx, t.target, k.index, value, receiver, isStrictMode) : JSObject_put(ctx, t.target, k.name, value, receiver, slot);
    case Way_Trap:
        break;
    }
    JSValue name = nameAsValue(ctx, t.vm, k);
    if (name == ValueException)
        return PropertyRefusal_Threw;
    JSValue result = callTrap(ctx, &t, 4, (JSValue[]){ JSValue_fromCell(t.target), name, value, receiver });
    if (result == ValueException)
        return PropertyRefusal_Threw;
    if (!toBoolean(ctx, result)) {
        if (!isStrictMode)
            return PropertyRefusal_ReadOnly;
        throwWithName(ctx, "Proxy object's 'set' trap returned falsy value for property '%s'", k.name);
        return PropertyRefusal_Threw;
    }
    PropertySlot own;
    if (mayBindGetTrapResult(t.target) && describe(ctx, t.target, k, &own) && !isConfigurable(&own)) {
        GetterSetter *pair = pairOf(&own);
        if (!pair && own.attributes & ReadOnly && !JS_IsSameValue(ctx, own.value, value))
            JS_ThrowTypeError(ctx, "Proxy handler's 'set' on a non-configurable and non-writable property on 'target' should either return false or be the same value already on the 'target'");
        else if (pair && GetterSetter_isSetterNull(pair))
            JS_ThrowTypeError(ctx, "Proxy handler's 'set' method on a non-configurable accessor property without a setter should return false");
    }
    return hasException(t.vm) ? PropertyRefusal_Threw : PropertyRefusal_None;
}
static PropertyRefusal put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    PropertyRefusal refusal = performPut(ctx, o, keyOf(name), value, receiver, slot, slot && slot->isStrictMode);
    if (slot)
        slot->type = PutPropertySlot_Uncachable;
    return refusal;
}
static PropertyRefusal putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode) { WITH_KEY(PropertyRefusal, performPut(ctx, o, k, value, receiver, NULL, isStrictMode)); }

static bool performDelete(JSGlobalObject *ctx, JSObject *o, Key k, DeletePropertySlot *slot)
{
    Trap t;
    if (isPrivate(o, k))
        return JSObject_deletePropertyOrdinary(ctx, o, k.name, slot);
    switch (enter(ctx, o, JS_ATOM_deleteProperty, HandlerTrap_DeleteProperty, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return k.isIndex ? JSObject_deletePropertyByIndex(ctx, t.target, k.index) : JSObject_deleteProperty(ctx, t.target, k.name, slot);
    case Way_Trap:
        break;
    }
    JSValue name = nameAsValue(ctx, t.vm, k);
    if (name == ValueException)
        return false;
    JSValue result = callTrap(ctx, &t, 2, (JSValue[]){ JSValue_fromCell(t.target), name });
    if (result == ValueException || !toBoolean(ctx, result))
        return false;
    PropertySlot own;
    if (isClosedOrHasFixedProperties(t.target) && describe(ctx, t.target, k, &own)) {
        if (!isConfigurable(&own))
            JS_ThrowTypeError(ctx, "Proxy handler's 'deleteProperty' method should return false when the target's property is not configurable");
        else if (!JSObject_isExtensible(ctx, t.target) && !hasException(t.vm))
            JS_ThrowTypeError(ctx, "Proxy handler's 'deleteProperty' method should return false when the target has property and is not extensible");
    }
    return !hasException(t.vm);
}
static bool deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    bool isGone = performDelete(ctx, o, keyOf(name), slot);
    if (slot)
        *slot = (DeletePropertySlot){ invalidOffset, isGone ? DeletePropertySlot_ConfigurableMiss : DeletePropertySlot_Nonconfigurable, false };
    return isGone;
}
static bool deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { WITH_KEY(bool, performDelete(ctx, o, k, NULL)); }

static PropertyRefusal performDefineOwnProperty(JSGlobalObject *ctx, JSObject *o, Key k, const PropertyDescriptor *d)
{
    Trap t;
    if (isPrivate(o, k))
        return JSObject_defineOwnPropertyOrdinary(ctx, o, k.name, d);
    switch (enter(ctx, o, JS_ATOM_defineProperty, HandlerTrap_DefineProperty, &t)) {
    case Way_Threw:
        return PropertyRefusal_Threw;
    case Way_Default:
        return k.isIndex ? JSObject_defineOwnIndexedProperty(ctx, t.target, k.index, d) : JSObject_defineOwnProperty(ctx, t.target, k.name, d);
    case Way_Trap:
        break;
    }
    JSObject *descriptor = constructObjectFromPropertyDescriptor(ctx, d);
    JSValue name = nameAsValue(ctx, t.vm, k);
    if (name == ValueException)
        return PropertyRefusal_Threw;
    JSValue result = callTrap(ctx, &t, 3, (JSValue[]){ JSValue_fromCell(t.target), name, JSValue_fromCell(descriptor) });
    if (result == ValueException)
        return PropertyRefusal_Threw;
    if (!toBoolean(ctx, result))
        return PropertyRefusal_TrapReturnedFalse;
    bool settingConfigurableToFalse = d->present & Descriptor_hasConfigurable && d->attributes & DontDelete;
    if (!settingConfigurableToFalse && !isClosedOrHasFixedProperties(t.target))
        return PropertyRefusal_None;
    PropertySlot own;
    bool isDefined = describe(ctx, t.target, k, &own);
    if (hasException(t.vm))
        return PropertyRefusal_Threw;
    bool isExtensible = JSObject_isExtensible(ctx, t.target);
    if (hasException(t.vm))
        return PropertyRefusal_Threw;
    if (!isDefined) {
        if (!isExtensible)
            JS_ThrowTypeError(ctx, "Proxy's 'defineProperty' trap returned true even though getOwnPropertyDescriptor of the Proxy's target returned undefined and the target is non-extensible");
        else if (settingConfigurableToFalse)
            JS_ThrowTypeError(ctx, "Proxy's 'defineProperty' trap returned true for a non-configurable field even though getOwnPropertyDescriptor of the Proxy's target returned undefined");
    } else if (PropertyDescriptor_validate(d, &own, isExtensible) != PropertyRefusal_None) {
        if (!hasException(t.vm))
            JS_ThrowTypeError(ctx, "Proxy's 'defineProperty' trap did not define a property on its target that is compatible with the trap's input descriptor");
    } else if (settingConfigurableToFalse && isConfigurable(&own))
        JS_ThrowTypeError(ctx, "Proxy's 'defineProperty' trap did not define a non-configurable property on its target even though the input descriptor to the trap said it must do so");
    else if (!(own.attributes & (Accessor | ReadOnly)) && own.attributes & DontDelete && d->present & Descriptor_hasWritable && d->attributes & ReadOnly)
        JS_ThrowTypeError(ctx, "Proxy's 'defineProperty' trap returned true for a non-writable input descriptor when the target's property is non-configurable and writable");
    return hasException(t.vm) ? PropertyRefusal_Threw : PropertyRefusal_None;
}
static PropertyRefusal defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d) { return performDefineOwnProperty(ctx, o, keyOf(name), d); }
static PropertyRefusal defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d) { WITH_KEY(PropertyRefusal, performDefineOwnProperty(ctx, o, k, d)); }

static bool preventExtensions(JSGlobalObject *ctx, JSObject *o)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_preventExtensions, HandlerTrap_PreventExtensions, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return JSObject_preventExtensions(ctx, t.target);
    case Way_Trap:
        break;
    }
    JSValue result = callTrap(ctx, &t, 1, (JSValue[]){ JSValue_fromCell(t.target) });
    if (result == ValueException || !toBoolean(ctx, result))
        return false;
    if (JSObject_isExtensible(ctx, t.target))
        JS_ThrowTypeError(ctx, "Proxy's 'preventExtensions' trap returned true even though its target is extensible. It should have returned false");
    return !hasException(t.vm);
}
static bool isExtensible(JSGlobalObject *ctx, JSObject *o)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_isExtensible, HandlerTrap_IsExtensible, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return JSObject_isExtensible(ctx, t.target);
    case Way_Trap:
        break;
    }
    JSValue result = callTrap(ctx, &t, 1, (JSValue[]){ JSValue_fromCell(t.target) });
    if (result == ValueException)
        return false;
    bool said = toBoolean(ctx, result), is = JSObject_isExtensible(ctx, t.target);
    if (hasException(t.vm))
        return false;
    if (said != is)
        JS_ThrowTypeError(ctx, "Proxy object's 'isExtensible' trap returned %s when the target is %sextensible. It should have returned %s", is ? "false" : "true", is ? "" : "non-", is ? "true" : "false");
    return said && is;
}
static bool setPrototype(JSGlobalObject *ctx, JSObject *o, JSValue prototype)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_setPrototypeOf, HandlerTrap_SetPrototypeOf, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return JSObject_setPrototype(ctx, t.target, prototype);
    case Way_Trap:
        break;
    }
    JSValue result = callTrap(ctx, &t, 2, (JSValue[]){ JSValue_fromCell(t.target), prototype });
    if (result == ValueException || !toBoolean(ctx, result))
        return false;
    bool is = JSObject_isExtensible(ctx, t.target);
    if (is || hasException(t.vm))
        return is;
    JSValue targetPrototype = JSObject_getPrototype(ctx, t.target);
    if (targetPrototype != ValueException && targetPrototype != prototype)
        JS_ThrowTypeError(ctx, "Proxy 'setPrototypeOf' trap returned true when its target is non-extensible and the new prototype value is not the same as the current prototype value. It should have returned false");
    return !hasException(t.vm);
}
static JSValue getPrototype(JSGlobalObject *ctx, JSObject *o)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_getPrototypeOf, HandlerTrap_GetPrototypeOf, &t)) {
    case Way_Threw:
        return ValueException;
    case Way_Default:
        return JSObject_getPrototype(ctx, t.target);
    case Way_Trap:
        break;
    }
    JSValue result = callTrap(ctx, &t, 1, (JSValue[]){ JSValue_fromCell(t.target) });
    if (result == ValueException)
        return result;
    if (!isObject(result) && result != ValueNull)
        return JS_ThrowTypeError(ctx, "Proxy handler's 'getPrototypeOf' trap should either return an object or null");
    if (JSObject_isExtensible(ctx, t.target))
        return result;
    JSValue targetPrototype = hasException(t.vm) ? ValueException : JSObject_getPrototype(ctx, t.target);
    if (targetPrototype == ValueException)
        return targetPrototype;
    return targetPrototype == result ? result : JS_ThrowTypeError(ctx, "Proxy's 'getPrototypeOf' trap for a non-extensible target should return the same value as the target's prototype");
}

/// A list of counted names, with a set beside it.
typedef struct Names { VM *vm; Arena *arena; JSAtom *atoms; uint32_t count, capacity; HashSet set; } Names;
/// False: the name is there already, and this count is given back.
static bool Names_add(Names *n, JSAtom counted)
{
    if (!HashSet_add(n->arena, &n->set, counted)) {
        JS_FreeAtomRT(n->vm, counted);
        return false;
    }
    if (n->count == n->capacity) {
        JSAtom *more = Arena_allocate(n->arena, (n->capacity = n->capacity ? n->capacity * 2 : 16) * sizeof *more);
        if (n->count)
            __builtin_memcpy(more, n->atoms, n->count * sizeof *more);
        n->atoms = more;
    }
    n->atoms[n->count++] = counted;
    return true;
}
static void Names_free(Names *n)
{
    for (uint32_t i = 0; i < n->count; i++)
        JS_FreeAtomRT(n->vm, n->atoms[i]);
}
static void addName(void *opaque, JSAtom name, uint32_t attributes)
{
    Names *n = opaque;
    (void)attributes;
    if (!JSAtom_isPrivateName(n->vm, name))
        Names_add(n, JS_DupAtomRT(n->vm, name));
}
/// The objects's lists give a number without an atom; the smaller ones are their own.
typedef struct TargetNames { Names names; JSGlobalObject *ctx; } TargetNames;
static void addIndex(void *opaque, uint32_t index, uint32_t attributes)
{
    TargetNames *n = opaque;
    (void)attributes;
    Names_add(&n->names, JSAtom_fromIndex(n->ctx, index));
}
static bool readNames(JSGlobalObject *ctx, JSValue list, Names *into)
{
    int64_t length;
    if (JS_GetLength(ctx, list, &length) < 0)
        return false;
    for (int64_t i = 0; i < length; i++) {
        JSValue value = taken(into->vm, JS_GetPropertyInt64(ctx, list, i));
        if (value == ValueException)
            return false;
        if (!JSValue_isCell(value) || (JSValue_asCell(value)->type != StringType && JSValue_asCell(value)->type != SymbolType))
            return JS_ThrowTypeError(ctx, "Proxy handler's 'ownKeys' method must return an array-like object containing only Strings and Symbols"), false;
        JSAtom name = JS_ValueToAtom(ctx, value);
        if (name == JS_ATOM_NULL)
            return false;
        if (!Names_add(into, name))
            return JS_ThrowTypeError(ctx, "Proxy handler's 'ownKeys' trap result must not contain any duplicate names"), false;
    }
    return true;
}
static bool checkNames(JSGlobalObject *ctx, JSObject *target, Names *result, TargetNames *keys)
{
    VM *vm = result->vm;
    const OwnPropertyNames to = { addIndex, addName, keys };
    if (!isClosedOrHasFixedProperties(target))
        return true;
    bool isExtensible = JSObject_isExtensible(ctx, target);
    if (hasException(vm) || !JSObject_getOwnPropertyNames(ctx, target, &to))
        return false;
    uint32_t count = keys->names.count, fixed = 0;
    JSAtom *atoms = Arena_allocate(result->arena, (count + 1) * sizeof *atoms);
    uint32_t end = count;
    for (uint32_t i = 0; i < count; i++) {
        PropertySlot own;
        JSAtom name = keys->names.atoms[i];
        bool isDefined = describe(ctx, target, keyOf(name), &own);
        if (hasException(vm))
            return false;
        if (isDefined && !isConfigurable(&own))
            atoms[fixed++] = name;
        else if (!isExtensible)
            atoms[--end] = name;
    }
    uint32_t left = result->count;
    for (uint32_t i = 0; i < fixed; i++) {
        if (!HashSet_remove(&result->set, atoms[i]))
            return throwWithName(ctx, "Proxy object's 'target' has the non-configurable property '%s' that was not in the result from the 'ownKeys' trap", atoms[i]), false;
        left--;
    }
    if (isExtensible)
        return true;
    for (uint32_t i = count; i-- > end; left--) {
        if (!HashSet_remove(&result->set, atoms[i]))
            return throwWithName(ctx, "Proxy object's non-extensible 'target' has configurable property '%s' that was not in the result from the 'ownKeys' trap", atoms[i]), false;
    }
    if (left)
        return JS_ThrowTypeError(ctx, "Proxy handler's 'ownKeys' method returned a key that was not present in its non-extensible target"), false;
    return true;
}
static bool getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    Trap t;
    switch (enter(ctx, o, JS_ATOM_ownKeys, HandlerTrap_OwnKeys, &t)) {
    case Way_Threw:
        return false;
    case Way_Default:
        return JSObject_getOwnPropertyNames(ctx, t.target, names);
    case Way_Trap:
        break;
    }
    JSValue result = callTrap(ctx, &t, 1, (JSValue[]){ JSValue_fromCell(t.target) });
    if (result == ValueException)
        return false;
    if (!isObject(result))
        return JS_ThrowTypeError(ctx, "Proxy handler's 'ownKeys' method must return an object"), false;
    Arena arena;
    Arena_begin(&arena);
    Names all = { .vm = t.vm, .arena = &arena };
    TargetNames keys = { .names = { .vm = t.vm, .arena = &arena }, .ctx = ctx };
    bool isRight = readNames(ctx, result, &all) && checkNames(ctx, t.target, &all, &keys);
    for (uint32_t i = 0; isRight && i < all.count; i++)
        names->name(names->opaque, all.atoms[i], OwnPropertyNames_attributesUnknown);
    Names_free(&all);
    Names_free(&keys.names);
    Arena_end(&arena);
    return isRight;
}
const PropertyMethods ProxyObject_propertyMethods = {
    getOwnPropertySlot, getOwnPropertySlotByIndex, put, putByIndex, defineOwnProperty, defineOwnIndexedProperty, deleteProperty, deletePropertyByIndex, getOwnPropertyNames, getPrototype, setPrototype, isExtensible, preventExtensions,
};

static JSValue protectedCopy(VM *vm, JSValue v) { return Heap_protect(vm, v), v; }
JSValue ProxyObject_call(JSGlobalObject *ctx, JSValue proxy, JSValue thisValue, int argc, JSValue *args, int flags)
{
    JSObject *o = asObject(proxy);
    const bool isConstruct = flags & JS_CALL_FLAG_CONSTRUCTOR;
    Trap t;
    JSGlobalObject *asking = CallFrame_globalObjectOfClosestCodeBlock(vmOf(o), VM_fields(vmOf(o))->topCallFrame, ctx);
    switch (enter(asking, o, isConstruct ? JS_ATOM_construct : JS_ATOM_apply, isConstruct ? HandlerTrap_Construct : HandlerTrap_Apply, &t)) {
    case Way_Threw:
        return ValueException;
    case Way_Default:
        return isConstruct ? JSC_construct(ctx, JSValue_fromCell(t.target), (uint32_t)argc, args, thisValue) : JSC_call(ctx, JSValue_fromCell(t.target), thisValue, (uint32_t)argc, args);
    case Way_Trap:
        break;
    }
    for (int i = 0; i < argc; i++)
        protectedCopy(t.vm, args[i]);
    JSValue list = taken(t.vm, JS_NewArrayFrom(ctx, argc, args));
    if (list == ValueException)
        return list;
    if (!isConstruct)
        return JSC_call(ctx, JSValue_fromCell(t.function), t.handler, 3, (JSValue[]){ JSValue_fromCell(t.target), thisValue, list });
    JSValue result = JSC_call(ctx, JSValue_fromCell(t.function), t.handler, 3, (JSValue[]){ JSValue_fromCell(t.target), list, thisValue });
    if (result == ValueException || isObject(result))
        return result;
    Heap_unprotect(t.vm, result);
    return JS_ThrowTypeError(asking, "Result from Proxy handler's 'construct' method should be an object");
}

ProxyObject *ProxyObject_create(JSGlobalObject *ctx, JSValue target, JSValue handler)
{
    if (!isObject(target) || !isObject(handler)) {
        JS_ThrowTypeError(ctx, "A Proxy's '%s' should be an Object", isObject(target) ? "handler" : "target");
        return NULL;
    }
    Structure *s = JSValue_isCallable(target) ? JSGlobalObject_callableProxyObjectStructure(ctx) : JSGlobalObject_proxyObjectStructure(ctx);
    ProxyObject *p = Heap_allocate(MarkedBlock_blockFor(s)->vm, sizeof *p, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __builtin_memset(p, 0, sizeof *p);
    __builtin_memcpy(p, &head, sizeof head);
    if (JSValue_isConstructor(target))
        p->object.cell.flags |= TypeInfoPerCellBit;
    p->internalFields[ProxyObject_Target] = target;
    p->internalFields[ProxyObject_Handler] = handler;
    __builtin_memset(p->handlerTrapsOffsetsCache, ProxyHandlerOffset_needsFullLookup, sizeof p->handlerTrapsOffsetsCache);
    return JSCell_finishCreation(MarkedBlock_blockFor(s)->vm, p);
}
void ProxyObject_revoke(VM *vm, ProxyObject *p) { WriteBarrier_setSlot(vm, &p->internalFields[ProxyObject_Handler], &p->object.cell, ValueNull); }
void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void ProxyObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    ProxyObject *p = (ProxyObject *)(void *)cell;
    StructureID handler = p->handlerStructureID, prototype = p->handlerPrototypeStructureID;
    JSObject_visitChildren(cell, v);
    SlotVisitor_append(v, p->internalFields[ProxyObject_Target]);
    SlotVisitor_append(v, p->internalFields[ProxyObject_Handler]);
    if (handler)
        SlotVisitor_appendCell(v, StructureID_decode(handler));
    if (prototype)
        SlotVisitor_appendCell(v, StructureID_decode(prototype));
}

/// ValueEmpty: not there; ValueException: it threw.
static JSValue fieldOf(JSGlobalObject *ctx, JSObject *o, JSAtom name)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_HasProperty;
    slot.thisValue = JSValue_fromCell(o);
    bool found = JSObject_getPropertySlot(ctx, o, name, &slot);
    if (hasException(vmOf(o)))
        return ValueException;
    return found ? JSValue_get(ctx, JSValue_fromCell(o), name, JSValue_fromCell(o), NULL) : ValueEmpty;
}
bool toPropertyDescriptor(JSGlobalObject *ctx, JSValue in, PropertyDescriptor *d)
{
    static const struct { JSAtom name; uint8_t present; uint32_t off; } flags[] = {
        { JS_ATOM_enumerable, Descriptor_hasEnumerable, DontEnum }, { JS_ATOM_configurable, Descriptor_hasConfigurable, DontDelete }, { JS_ATOM_writable, Descriptor_hasWritable, ReadOnly },
    };
    *d = (PropertyDescriptor){ ValueUndefined, ValueUndefined, ValueUndefined, 0, 0 };
    if (!isObject(in))
        return JS_ThrowTypeError(ctx, "Property description must be an object."), false;
    JSObject *o = asObject(in);
    for (int i = 0; i < 3; i++) {
        if (i == 2) {
            JSValue value = fieldOf(ctx, o, JS_ATOM_value);
            if (value == ValueException)
                return false;
            if (value != ValueEmpty)
                d->value = value, d->present |= Descriptor_hasValue;
        }
        JSValue v = fieldOf(ctx, o, flags[i].name);
        if (v == ValueException)
            return false;
        if (v != ValueEmpty)
            d->present |= flags[i].present, d->attributes |= toBoolean(ctx, v) ? 0 : flags[i].off;
    }
    for (int i = 0; i < 2; i++) {
        JSValue v = fieldOf(ctx, o, i ? JS_ATOM_set : JS_ATOM_get);
        if (v == ValueException)
            return false;
        if (v == ValueEmpty)
            continue;
        if (v != ValueUndefined && !JSValue_isCallable(v))
            return JS_ThrowTypeError(ctx, i ? "Setter must be a function." : "Getter must be a function."), false;
        *(i ? &d->setter : &d->getter) = v;
        d->present |= i ? Descriptor_hasSet : Descriptor_hasGet;
    }
    if (d->present & (Descriptor_hasGet | Descriptor_hasSet) && d->present & (Descriptor_hasValue | Descriptor_hasWritable))
        return JS_ThrowTypeError(ctx, "Invalid property.  'value' present on property with getter or setter."), false;
    return true;
}
static JSValue booleanValue(bool b) { return b ? ValueTrue : ValueFalse; }
JSObject *constructObjectFromPropertyDescriptor(JSGlobalObject *ctx, const PropertyDescriptor *d)
{
    Structure *s = JSGlobalObject_objectStructureForObjectConstructor(ctx);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    JSObject *o = Heap_allocate(vm, sizeof *o + s->inlineCapacity * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __builtin_memset(o, 0, sizeof *o + s->inlineCapacity * sizeof(JSValue));
    __builtin_memcpy(o, &head, sizeof head);
    const struct { uint8_t present; JSAtom name; JSValue value; } rows[] = {
        { Descriptor_hasValue, JS_ATOM_value, d->value }, { Descriptor_hasWritable, JS_ATOM_writable, booleanValue(!(d->attributes & ReadOnly)) },
        { Descriptor_hasGet, JS_ATOM_get, d->getter }, { Descriptor_hasSet, JS_ATOM_set, d->setter },
        { Descriptor_hasEnumerable, JS_ATOM_enumerable, booleanValue(!(d->attributes & DontEnum)) }, { Descriptor_hasConfigurable, JS_ATOM_configurable, booleanValue(!(d->attributes & DontDelete)) },
    };
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        if (d->present & rows[i].present)
            JSObject_putDirect(vm, o, rows[i].name, rows[i].value, 0, NULL);
    }
    return JSCell_finishCreation(vm, o);
}
