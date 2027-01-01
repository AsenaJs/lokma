/// Questions about a property whose name is a number: they go to the class first, then to the elements of the lists. From our own description, and quickjs-ng; JSObject.* (LGPL) was not read.
/// The way through the prototypes is always walked here, so the answers are right with and without "a bad time"; compiled code relies on the sets instead.
#include "quickjs.h"
#include "PropertyMethods.h"
#include "StructureInternals.h"
#include "frame.h"

static inline Structure *IndexedProperties_structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static VM *IndexedProperties_vmOf(const JSObject *o) { return MarkedBlock_blockFor(IndexedProperties_structureOf(o))->vm; }
static bool IndexedProperties_threw(const JSObject *o) { return VM_fields(IndexedProperties_vmOf(o))->exception; }
static JSObject *prototypeOf(const JSObject *o)
{
    JSValue prototype = Structure_storedPrototype(IndexedProperties_structureOf(o), o);
    return JSValue_isCell(prototype) ? (JSObject *)JSValue_asCell(prototype) : NULL;
}

bool JSObject_getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    if (Structure_typeInfo(IndexedProperties_structureOf(o)).flags & OverridesGetOwnPropertySlot) {
        const PropertyMethods *methods = JSObject_propertyMethods(o);
        RELEASE_ASSERT(methods);
        if (methods->getOwnPropertySlotByIndex)
            return methods->getOwnPropertySlotByIndex(ctx, o, index, slot);
    }
    return JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, slot);
}
static bool answersForAllNumbers(const JSObject *o) { return o->cell.type >= FirstTypedArrayType && o->cell.type <= LastTypedArrayTypeExcludingDataView; }
bool JSObject_getPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    if (slot->thisValue == ValueEmpty)
        slot->thisValue = JSValue_fromCell(o);
    for (; o; o = prototypeOf(o)) {
        if (JSObject_getOwnPropertySlotByIndex(ctx, o, index, slot))
            return true;
        if (slot->isTaintedByOpaqueObject || IndexedProperties_threw(o) || answersForAllNumbers(o))
            return false;
        if (Structure_typeInfo(IndexedProperties_structureOf(o)).flags & OverridesGetPrototype) {
            slot->isTaintedByOpaqueObject = true;
            return false;
        }
    }
    return false;
}
JSValue JSObject_getIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    if (!JSObject_getPropertySlotByIndex(ctx, o, index, &slot))
        return IndexedProperties_threw(o) ? ValueException : ValueUndefined;
    if (slot.propertyType != PropertySlot_CustomAccessor && slot.propertyType != PropertySlot_CustomValue)
        return PropertySlot_getValue(ctx, &slot, 0, JSValue_fromCell(o));
    JSAtom name = JSAtom_fromIndex(ctx, index);
    if (!name)
        return ValueException;
    JSValue result = PropertySlot_getValue(ctx, &slot, name, JSValue_fromCell(o));
    JS_FreeAtom(ctx, name);
    return result;
}

static PropertyRefusal IndexedProperties_putToReceiver(JSGlobalObject *ctx, JSObject *receiver, uint32_t index, JSValue value)
{
    PropertySlot own;
    PropertySlot_init(&own);
    own.internalMethodType = InternalMethodType_GetOwnProperty;
    PropertyDescriptor d = { value, ValueUndefined, ValueUndefined, 0, Descriptor_hasValue };
    if (!JSObject_getOwnPropertySlotByIndex(ctx, receiver, index, &own)) {
        if (IndexedProperties_threw(receiver))
            return PropertyRefusal_Threw;
        d.present |= Descriptor_hasWritable | Descriptor_hasEnumerable | Descriptor_hasConfigurable;
    } else if (own.attributes & (ReadOnly | Accessor | CustomAccessor))
        return own.attributes & ReadOnly ? PropertyRefusal_ReadOnly : PropertyRefusal_NotConfigurable;
    return JSObject_defineOwnIndexedProperty(ctx, receiver, index, &d);
}

PropertyRefusal JSObject_putByIndexWithReceiver(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->putByIndex ? methods->putByIndex(ctx, o, index, value, receiver, isStrictMode) : JSObject_putByIndexWithReceiverOrdinary(ctx, o, index, value, receiver, isStrictMode);
}
PropertyRefusal JSObject_putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value) { return JSObject_putByIndexWithReceiver(ctx, o, index, value, JSValue_fromCell(o), false); }

/// Classes whose [[Set]] is not the ordinary one also when they are met as a prototype. Below the namespace of a module the stock bun writes a number as if the namespace were not there.
static bool IndexedProperties_interceptsPutOfHeirs(const JSObject *o)
{
    uint8_t type = o->cell.type;
    return type == ProxyObjectType || type == HostObjectType || (type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView);
}
PropertyRefusal JSObject_putByIndexWithReceiverOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    bool isOrdinary = receiver == JSValue_fromCell(o) && !JSObject_isDefinedByHost(o);
    for (JSObject *at = o; at; at = prototypeOf(at)) {
        TypeInfo type = Structure_typeInfo(IndexedProperties_structureOf(at));
        if (at != o && type.flags & OverridesPut && IndexedProperties_interceptsPutOfHeirs(at))
            return JSObject_putByIndexWithReceiver(ctx, at, index, value, receiver, isStrictMode);
        if (!(type.flags & OverridesGetOwnPropertySlot) && !JSObject_indexingShape(at))
            continue;
        PropertySlot own;
        PropertySlot_init(&own);
        own.internalMethodType = InternalMethodType_GetOwnProperty;
        if (!JSObject_getOwnPropertySlotByIndex(ctx, at, index, &own)) {
            if (IndexedProperties_threw(at))
                return PropertyRefusal_Threw;
            continue;
        }
        if (own.attributes & Accessor) {
            GetterSetter *pair = (GetterSetter *)JSValue_asCell(own.value);
            if (GetterSetter_isSetterNull(pair))
                return GetterSetter_ignoresAssignment(pair) ? PropertyRefusal_Ignored : PropertyRefusal_NoSetter;
            return GetterSetter_callSetter(ctx, pair, receiver, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
        }
        if (own.attributes & ReadOnly)
            return PropertyRefusal_ReadOnly;
        if (own.attributes & (CustomAccessor | CustomValue)) {
            PutValueFunc *setter = ((CustomGetterSetter *)JSValue_asCell(own.value))->setter;
            if (!setter)
                return PropertyRefusal_NoSetter;
            JSAtom name = JSAtom_fromIndex(ctx, index);
            if (!name)
                return PropertyRefusal_Threw;
            bool ok = setter(ctx, own.attributes & CustomAccessor ? receiver : JSValue_fromCell(at), value, name);
            JS_FreeAtom(ctx, name);
            return ok ? PropertyRefusal_None : PropertyRefusal_Threw;
        }
        break;
    }
    if (isOrdinary)
        return JSObject_putByIndexOrdinary(ctx, o, index, value);
    if (!JSValue_isCell(receiver) || JSValue_asCell(receiver)->type < ObjectType)
        return PropertyRefusal_ReadOnly;
    return IndexedProperties_putToReceiver(ctx, (JSObject *)JSValue_asCell(receiver), index, value);
}

PropertyRefusal JSObject_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->defineOwnIndexedProperty ? methods->defineOwnIndexedProperty(ctx, o, index, d) : JSObject_defineOwnIndexedPropertyOrdinary(ctx, o, index, d);
}

bool JSObject_deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->deletePropertyByIndex ? methods->deletePropertyByIndex(ctx, o, index) : JSObject_deletePropertyByIndexOrdinary(ctx, o, index);
}
