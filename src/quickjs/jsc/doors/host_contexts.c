/// The global object of a context of `node:vm` on the new core (part 4.G25), as NodeVMGlobalObject of Bun: the realm is the global object, and its methods for properties ask somebody else first. In
/// the unit of the engine. The contract is in `engine/doors_realms_today.h`.
///
/// Three objects: the realm, whose methods lead to the front (scopes and compiled code know nothing but the realm); the front, an object of the host with JSClassExoticMethods, which a script sees as
/// `globalThis`; and one that the front keeps, whose methods are those that the realm would have without a front (`Base::` in NodeVM.cpp).
#include "host.h"
#include "Births.h"
#include "JSSegmentedVariableObject.h"
#include "PropertyMethods.h"

static JSObject *frontOf(const JSObject *realm) { return (JSObject *)(void *)JSValue_asCell(((const JSGlobalObject *)(const void *)realm)->global_obj); }
static JSValue shownAs(const JSObject *realm, JSValue receiver) { return receiver == JSValue_fromCell(realm) ? JSValue_fromCell(frontOf(realm)) : receiver; }
static void show(const JSObject *realm, PropertySlot *slot)
{
    if (slot->thisValue != ValueEmpty)
        slot->thisValue = shownAs(realm, slot->thisValue);
}
static bool frontGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot) { return show(o, slot), JSObject_getOwnPropertySlot(ctx, frontOf(o), name, slot); }
static bool frontGetOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot) { return show(o, slot), JSObject_getOwnPropertySlotByIndex(ctx, frontOf(o), index, slot); }
static PropertyRefusal frontPut(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot) { return JSObject_put(ctx, frontOf(o), name, value, shownAs(o, receiver), slot); }
static PropertyRefusal frontPutByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    return JSObject_putByIndexWithReceiver(ctx, frontOf(o), index, value, shownAs(o, receiver), isStrictMode);
}
static PropertyRefusal frontDefine(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d) { return JSObject_defineOwnProperty(ctx, frontOf(o), name, d); }
static PropertyRefusal frontDefineIndexed(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d) { return JSObject_defineOwnIndexedProperty(ctx, frontOf(o), index, d); }
static bool frontDelete(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot) { return JSObject_deleteProperty(ctx, frontOf(o), name, slot); }
static bool frontDeleteByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { return JSObject_deletePropertyByIndex(ctx, frontOf(o), index); }
static bool frontNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names) { return JSObject_getOwnPropertyNames(ctx, frontOf(o), names); }
static const PropertyMethods NodeVMGlobalObject_propertyMethods = {
    frontGetOwnPropertySlot, frontGetOwnPropertySlotByIndex, frontPut, frontPutByIndex, frontDefine, frontDefineIndexed, frontDelete, frontDeleteByIndex, frontNames, NULL, NULL, NULL, NULL,
};

static JSObject *realmOf(const JSObject *base) { return &JSCell_structure(&base->cell)->realm->object; }
/// Nothing for who may not ask: the slot would be one of the realm and not of `o`.
static bool baseGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    PropertySlot_disableCaching(slot);
    slot->isTaintedByOpaqueObject |= slot->internalMethodType == InternalMethodType_VMInquiry;
    if (slot->internalMethodType == InternalMethodType_VMInquiry)
        return false;
    const bool isThere = JSGlobalObject_propertyMethods.getOwnPropertySlot(ctx, realmOf(o), name, slot);
    PropertySlot_disableCaching(slot);
    return isThere;
}
static bool baseGetOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot) { return JSObject_getOwnPropertySlotByIndexOrdinary(ctx, realmOf(o), index, slot); }
static PropertyRefusal baseDefine(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d) { return JSGlobalObject_propertyMethods.defineOwnProperty(ctx, realmOf(o), name, d); }
static PropertyRefusal baseDefineIndexed(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d) { return JSObject_defineOwnIndexedPropertyOrdinary(ctx, realmOf(o), index, d); }
/// OrdinarySetWithOwnDescriptor. JSObject_putOrdinary() of the realm would ask the front.
static PropertyRefusal basePut(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    JSObject *realm = realmOf(o);
    PropertySlot own;
    PropertySlot_init(&own);
    own.internalMethodType = InternalMethodType_GetOwnProperty;
    if (slot)
        slot->type = PutPropertySlot_Uncachable;
    const bool isThere = baseGetOwnPropertySlot(ctx, o, name, &own);
    if (VM_fields(ctx->rt)->exception)
        return PropertyRefusal_Threw;
    if (!isThere) {
        const JSValue next = Structure_storedPrototype(JSCell_structure(&realm->cell), realm);
        if (js_is_object(next))
            return JSObject_put(ctx, (JSObject *)(void *)JSValue_asCell(next), name, value, receiver, slot);
    } else if (own.propertyType == PropertySlot_Getter) {
        GetterSetter *pair = (GetterSetter *)(void *)JSValue_asCell(own.value);
        if (GetterSetter_isSetterNull(pair))
            return PropertyRefusal_NoSetter;
        return GetterSetter_callSetter(ctx, pair, receiver, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
    } else if (own.attributes & ReadOnly)
        return PropertyRefusal_ReadOnly;
    if (!js_is_object(receiver))
        return PropertyRefusal_ReadOnly;
    JSObject *to = (JSObject *)(void *)JSValue_asCell(receiver);
    PropertySlot there = own;
    bool isThereToo = isThere;
    if (to != o) {
        PropertySlot_init(&there);
        there.internalMethodType = InternalMethodType_GetOwnProperty;
        isThereToo = JSObject_getOwnPropertySlot(ctx, to, name, &there);
        if (VM_fields(ctx->rt)->exception)
            return PropertyRefusal_Threw;
        if (isThereToo && there.attributes & (Accessor | CustomAccessor | ReadOnly))
            return PropertyRefusal_ReadOnly;
    }
    PropertyDescriptor d = { .value = value, .getter = ValueUndefined, .setter = ValueUndefined, .present = Descriptor_hasValue };
    if (!isThereToo)
        d.present |= Descriptor_hasWritable | Descriptor_hasEnumerable | Descriptor_hasConfigurable;
    return JSObject_defineOwnProperty(ctx, to, name, &d);
}
static PropertyRefusal basePutByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    return JSObject_putByIndexWithReceiverOrdinary(ctx, realmOf(o), index, value, receiver == JSValue_fromCell(o) ? JSValue_fromCell(realmOf(o)) : receiver, isStrictMode);
}
static bool baseDelete(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot) { return JSGlobalObject_propertyMethods.deleteProperty(ctx, realmOf(o), name, slot); }
static bool baseDeleteByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { return JSObject_deletePropertyByIndexOrdinary(ctx, realmOf(o), index); }
static bool baseNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names) { return JSGlobalObject_propertyMethods.getOwnPropertyNames(ctx, realmOf(o), names); }
static const PropertyMethods NodeVMGlobalObjectBase_propertyMethods = {
    baseGetOwnPropertySlot, baseGetOwnPropertySlotByIndex, basePut, basePutByIndex, baseDefine, baseDefineIndexed, baseDelete, baseDeleteByIndex, baseNames, NULL, NULL, NULL, NULL,
};

enum { asksItsMethods = OverridesGetOwnPropertySlot | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero | ProhibitsPropertyCaching | OverridesGetOwnPropertyNames | OverridesPut };

JSValue js_global_put_front(JSGlobalObject *ctx, JSValue front)
{
    static ClassInfo ofRealm, ofBase;
    static _Atomic int areReady;
    if (atomic_load_explicit(&areReady, memory_order_acquire) != 2) {
        int before = 0;
        if (atomic_compare_exchange_strong(&areReady, &before, 1)) {
            memcpy(&ofRealm, &JSGlobalObject_info, sizeof ofRealm);
            memcpy(&ofBase, &JSFinalObject_info, sizeof ofBase);
            ofRealm.methodTable.properties = &NodeVMGlobalObject_propertyMethods;
            ofBase.methodTable.properties = &NodeVMGlobalObjectBase_propertyMethods;
            atomic_store_explicit(&areReady, 2, memory_order_release);
        }
        while (atomic_load_explicit(&areReady, memory_order_acquire) != 2)
            sched_yield();
    }
    VM *vm = ctx->rt;
    TypeInfo type = JSFinalObject_typeInfo;
    type.flags |= asksItsMethods;
    Structure *s = Structure_create(vm, ctx, ValueNull, type, &ofBase, 0, 0);
    Heap_protectCell(vm, &s->cell);
    JSObject *base = JSFinalObject_createWithStructure(vm, s);
    Heap_protectCell(vm, &base->cell);
    Heap_unprotectCell(vm, &s->cell);
    ctx->global_obj = front;
    ctx->variables.hasFront = true;
    Heap_writeBarrierOwner(vm, &ctx->object.cell);
    Structure *old = JSCell_structure(&ctx->object.cell);
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    type = Structure_typeInfo(old);
    type.flags |= asksItsMethods;
    JSObject_setStructure(vm, &ctx->object, Structure_withClass(vm, old, type, &ofRealm, &deferred));
    Structure_fireDeferred(vm, old, &deferred);
    return JSValue_fromCell(base);
}
bool js_answers_itself(const JSObject *p)
{
    const uint32_t flags = Structure_typeInfo(JSCell_structure(&p->cell)).flags;
    return p->cell.type == ProxyObjectType || (p->cell.type == HostObjectType && flags & (OverridesGetOwnPropertySlot | OverridesPut));
}
bool js_is_declaring(JSGlobalObject *ctx) { return ctx->variables.declaresGlobals; }
