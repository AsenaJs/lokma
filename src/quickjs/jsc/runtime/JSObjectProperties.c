/// Properties of an object by name. From our own description and 4.4, and our own description (E4); JSObject.* and PropertySlot.h (LGPL) were not read.
#include "quickjs.h"
#include "PropertyMethods.h"
#include "StringImpl.h"
#include "frame.h"
#include "StructureInternals.h"
#include <math.h>
#include <string.h>

enum { ReadOnlyOrAccessor = ReadOnly | Accessor | CustomAccessor, AnyAccessor = Accessor | CustomAccessor | CustomValue };

static inline Structure *structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static inline uint32_t outOfLineCapacityOf(const Structure *s) { return Structure_outOfLineCapacity(Structure_maxOffset(s)); }

/// MegamorphicCache.h. An entry stands for a place that was found through a chain of objects, and nobody asks their structures again. So every change of an object that is somebody's prototype ends all entries:
/// a name more, a name less, other attributes, another prototype. A new value in the same place is none. A program without that file has no such entries.
__attribute__((weak)) void VM_invalidateStructureChainIntegrity(VM *vm);
void JSObject_didChangeChain(VM *vm, const JSObject *o)
{
    if (Structure_hasAnyOfBitFieldFlags(structureOf(o), Structure_mayBePrototype) && VM_invalidateStructureChainIntegrity)
        VM_invalidateStructureChainIntegrity(vm);
}

static bool threw(const JSObject *o) { return VM_fields(MarkedBlock_blockFor(structureOf(o))->vm)->exception; }
static void putDirectOffset(VM *vm, JSObject *o, PropertyOffset offset, JSValue value) { WriteBarrier_setSlot(vm, JSObject_locationForOffset(o, offset), &o->cell, value); }

/// What stands before the properties of a butterfly and behind its header.
static void sizesOfElements(const JSObject *o, size_t *preCapacity, size_t *payload)
{
    *preCapacity = *payload = 0;
    uint8_t shape = o->cell.indexingTypeAndMisc & IndexingShapeMask;
    if (!o->butterfly || !shape)
        return;
    size_t vector = (size_t)Butterfly_indexingHeader(o->butterfly)->vectorLength * sizeof(JSValue);
    if (shape >= ArrayStorageShape) {
        *preCapacity = ((ArrayStorage *)(void *)o->butterfly)->indexBias;
        *payload = sizeof(ArrayStorage) + vector;
    } else
        *payload = vector;
}

Butterfly *JSObject_allocateMoreOutOfLineStorage(JSGlobalObject *ctx, JSObject *o, size_t oldCapacity, size_t newCapacity)
{
    (void)ctx;
    VM *vm = MarkedBlock_blockFor(structureOf(o))->vm;
    size_t preCapacity, payload;
    sizesOfElements(o, &preCapacity, &payload);
    size_t bytes = (preCapacity + newCapacity) * sizeof(JSValue) + sizeof(IndexingHeader) + payload;
    JSValue *base = Heap_allocate(vm, bytes, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_Assert);
    Butterfly *b = (Butterfly *)(void *)(base + preCapacity + newCapacity + 1);
    gcSafeZeroMemory(base, (preCapacity + newCapacity - oldCapacity) * sizeof(JSValue) + (o->butterfly ? 0 : sizeof(IndexingHeader)));
    if (o->butterfly)
        gcSafeMemcpy(Butterfly_propertyStorage(b) - oldCapacity, Butterfly_propertyStorage(o->butterfly) - oldCapacity, oldCapacity * sizeof(JSValue) + sizeof(IndexingHeader) + payload);
    return b;
}

void JSObject_nukeStructureAndSetButterfly(VM *vm, JSObject *o, StructureID old, Butterfly *b)
{
    __atomic_store_n(&o->cell.structureID, StructureID_nuke(old), __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&o->butterfly, b, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &o->cell);
}

void JSObject_shiftButterflyAfterFlattening(VM *vm, JSObject *o, Structure *s, size_t oldCapacity, size_t newCapacity)
{
    size_t preCapacity, payload;
    sizesOfElements(o, &preCapacity, &payload);
    if (!newCapacity && !preCapacity && !payload && !Structure_hasIndexingHeader(s, &o->cell)) {
        JSObject_nukeStructureAndSetButterfly(vm, o, o->cell.structureID, NULL);
        return;
    }
    JSValue *base = Butterfly_base(o->butterfly, preCapacity, oldCapacity);
    Butterfly *b = (Butterfly *)(void *)(base + preCapacity + newCapacity + 1);
    gcSafeMemmove(Butterfly_propertyStorage(b) - newCapacity, Butterfly_propertyStorage(o->butterfly) - newCapacity, newCapacity * sizeof(JSValue) + sizeof(IndexingHeader) + payload);
    JSObject_nukeStructureAndSetButterfly(vm, o, o->cell.structureID, b);
}

/// The new value goes in before the new structure, so that whoever has the structure finds the value.
static void addSlot(VM *vm, JSObject *o, Structure *old, Structure *s, PropertyOffset offset, JSValue value)
{
    uint32_t before = outOfLineCapacityOf(old), after = outOfLineCapacityOf(s);
    if (before != after) {
        Butterfly *b = JSObject_allocateMoreOutOfLineStorage(NULL, o, before, after);
        JSObject_nukeStructureAndSetButterfly(vm, o, StructureID_encode(old), b);
    }
    putDirectOffset(vm, o, offset, value);
    JSObject_setStructure(vm, o, s);
}

/// JSCell::setStructure for an object. Two bits of the byte with the shape are the lock of the cell, which compiler threads take, so that byte is only exchanged, and only if the shape differs.
void JSObject_setStructure(VM *vm, JSObject *o, Structure *s)
{
    enum { lock = IndexingTypeLockIsHeld | IndexingTypeLockHasParked };
    const uint32_t blob = s->typeInfoBlob;
    __atomic_store_n(&o->cell.type, (uint8_t)(blob >> 8), __ATOMIC_RELAXED);
    __atomic_store_n(&o->cell.flags, TypeInfo_mergeInlineTypeFlags((uint8_t)(blob >> 16), o->cell.flags), __ATOMIC_RELAXED);
    const uint8_t mode = (uint8_t)blob & (uint8_t)~lock;
    uint8_t old = __atomic_load_n(&o->cell.indexingTypeAndMisc, __ATOMIC_RELAXED);
    while ((old & (uint8_t)~lock) != mode && !__atomic_compare_exchange_n(&o->cell.indexingTypeAndMisc, &old, mode | (old & lock), true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        ;
    __atomic_store_n(&o->cell.structureID, StructureID_encode(s), __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, &o->cell, JSValue_fromCell(s));
}

typedef struct InPlace { JSObject *object; JSValue value; } InPlace;
static void growInPlace(void *opaque_, VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset)
{
    InPlace *in = opaque_;
    uint32_t before = outOfLineCapacityOf(s), after = Structure_outOfLineCapacity(newMaxOffset);
    if (before != after) {
        Butterfly *b = JSObject_allocateMoreOutOfLineStorage(NULL, in->object, before, after);
        JSObject_nukeStructureAndSetButterfly(vm, in->object, StructureID_encode(s), b);
        Structure_setMaxOffset(vm, s, newMaxOffset);
        __atomic_store_n(&in->object->cell.structureID, StructureID_encode(s), __ATOMIC_RELEASE);
    } else
        Structure_setMaxOffset(vm, s, newMaxOffset);
    putDirectOffset(vm, in->object, offset, in->value);
}

static void noteSlot(PutPropertySlot *slot, PutPropertySlotType type, JSObject *base, PropertyOffset offset)
{
    if (!slot)
        return;
    slot->type = (uint8_t)type;
    slot->base = base;
    slot->offset = offset;
}

typedef enum PutMode { PutMode_Put, PutMode_Define } PutMode;
static PropertyRefusal NamedProperties_cachedAddition(Structure *s, JSAtom name, uint32_t attributes, PutMode mode, Structure **next, PropertyOffset *offset)
{
    *next = Structure_addPropertyTransitionToExistingStructureConcurrently(s, name, attributes, offset);
    if (*next && mode == PutMode_Put && !Structure_isStructureExtensible(s)) {
        *next = NULL;
        *offset = invalidOffset;
        return PropertyRefusal_NotExtensible;
    }
    return PropertyRefusal_None;
}

/// Put keeps the attributes of a property that is there and minds ReadOnly and extensibility. Define does neither.
static PropertyRefusal putDirectInternal(VM *vm, JSObject *o, JSAtom name, JSValue value, uint32_t attributes, PutMode mode, PutPropertySlot *slot)
{
    Structure *s = structureOf(o);
    PropertyOffset offset;
    if (!Structure_isDictionary(s)) {
        Structure *next;
        PropertyRefusal refusal = NamedProperties_cachedAddition(s, name, attributes, mode, &next, &offset);
        if (refusal != PropertyRefusal_None)
            return refusal;
        if (next) {
            addSlot(vm, o, s, next, offset, value);
            JSObject_didChangeChain(vm, o);
            noteSlot(slot, PutPropertySlot_NewProperty, o, offset);
            return PropertyRefusal_None;
        }
    }
    uint32_t current = 0;
    offset = Structure_get(vm, s, name, &current);
    if (offset != invalidOffset) {
        if (mode == PutMode_Put && current & ReadOnlyOrAccessor)
            return PropertyRefusal_ReadOnly;
        Structure_didReplaceProperty(vm, s, offset);
        putDirectOffset(vm, o, offset, value);
        if (mode == PutMode_Define && current != attributes) {
            DeferredWatchpointFire deferred;
            DeferredWatchpointFire_init(&deferred);
            JSObject_setStructure(vm, o, Structure_attributeChangeTransition(vm, s, name, attributes, &deferred));
            JSObject_didChangeChain(vm, o);
            Structure_fireDeferred(vm, s, &deferred);
            noteSlot(slot, PutPropertySlot_Uncachable, o, invalidOffset);
        } else
            noteSlot(slot, PutPropertySlot_ExistingProperty, o, offset);
        return PropertyRefusal_None;
    }
    if (mode == PutMode_Put && !Structure_isStructureExtensible(s))
        return PropertyRefusal_NotExtensible;
    if (Structure_isDictionary(s)) {
        InPlace in = { o, value };
        offset = Structure_addPropertyWithoutTransition(vm, s, name, attributes, growInPlace, &in);
        JSObject_didChangeChain(vm, o);
        noteSlot(slot, PutPropertySlot_NewProperty, o, offset);
        return PropertyRefusal_None;
    }
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    Structure *next = Structure_addPropertyTransition(vm, s, name, attributes, &offset, PutContext_PutById, &deferred);
    addSlot(vm, o, s, next, offset, value);
    JSObject_didChangeChain(vm, o);
    Structure_fireDeferred(vm, s, &deferred);
    noteSlot(slot, Structure_isDictionary(next) ? PutPropertySlot_Uncachable : PutPropertySlot_NewProperty, o, offset);
    return PropertyRefusal_None;
}

JSValue JSObject_getDirect(VM *vm, JSObject *o, JSAtom name, uint32_t *attributes)
{
    PropertyOffset offset = Structure_get(vm, structureOf(o), name, attributes);
    return offset == invalidOffset ? ValueEmpty : *JSObject_locationForOffset(o, offset);
}

void JSObject_putDirect(VM *vm, JSObject *o, JSAtom name, JSValue value, uint32_t attributes, PutPropertySlot *slot)
{
    (void)putDirectInternal(vm, o, name, value, attributes, PutMode_Define, slot);
}

static bool makeStaticProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const JSCFunctionListEntry *entry)
{
    JSValue value;
    switch (entry->def_type) {
    case JS_DEF_PROP_INT32: value = JSValue_fromInt32(entry->u.i32); break;
    case JS_DEF_PROP_BOOL: value = entry->u.i32 ? ValueTrue : ValueFalse; break;
    case JS_DEF_PROP_UNDEFINED: value = ValueUndefined; break;
    default: value = JSGlobalObject_valueOfStaticEntry(ctx, o, name, entry); break;
    }
    if (value == ValueEmpty)
        return false;
    VM *vm = MarkedBlock_blockFor(structureOf(o))->vm;
    if (Structure_get(vm, structureOf(o), name, NULL) == invalidOffset)
        JSObject_putDirect(vm, o, name, value, attributesOfStaticEntry(entry, name), NULL);
    return true;
}

typedef struct Reify { JSGlobalObject *ctx; JSObject *object; VM *vm; bool failed; } Reify;
static void reifyOne(void *opaque_, JSAtom name, const JSCFunctionListEntry *entry)
{
    Reify *r = opaque_;
    if (!r->failed && Structure_get(r->vm, structureOf(r->object), name, NULL) == invalidOffset)
        r->failed = !makeStaticProperty(r->ctx, r->object, name, entry);
}

typedef struct StaticOrder { VM *vm; const PropertyTable *source; PropertyTable *ordered; } StaticOrder;

static void NamedProperties_appendStaticKey(void *opaque_, JSAtom name, const JSCFunctionListEntry *entry)
{
    (void)entry;
    StaticOrder *order = opaque_;
    uint8_t attributes;
    PropertyOffset offset = PropertyTable_get(order->source, name, &attributes);
    if (offset != invalidOffset)
        PropertyTable_add(order->vm, order->ordered, (PropertyTableEntry){ name, offset, attributes });
}

static void NamedProperties_appendRemainingKeys(StaticOrder *order)
{
    PropertyTableEntry entry;
    uint8_t attributes;
    for (uint32_t cursor = 0; PropertyTable_next(order->source, &cursor, &entry);) {
        if (PropertyTable_get(order->ordered, entry.key, &attributes) == invalidOffset)
            PropertyTable_add(order->vm, order->ordered, entry);
    }
    for (uint32_t i = 0; i < order->source->deletedOffsetCount; i++)
        PropertyTable_addDeletedOffset(order->vm, order->ordered, order->source->deletedOffsets[i]);
}

static void NamedProperties_finishReification(VM *vm, Structure *s)
{
    Heap_incrementDeferralDepth(vm);
    const PropertyTable *source = Structure_propertyTableForWalk(vm, s);
    if (source && source->keyCount > 1) {
        StaticOrder order = { vm, source, PropertyTable_create(vm, source->keyCount) };
        Structure_forEachStaticEntry(s, NamedProperties_appendStaticKey, &order);
        NamedProperties_appendRemainingKeys(&order);
        Lock_lock(&s->lock);
        __atomic_store_n(&s->propertyTableUnsafe, order.ordered, __ATOMIC_RELEASE);
        Heap_writeBarrier(vm, &s->cell, JSValue_fromCell(order.ordered));
        Lock_unlock(&s->lock);
    }
    __atomic_fetch_or(&s->bitField, Structure_staticPropertiesReified, __ATOMIC_RELEASE);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}

void JSObject_reifyAllStaticProperties(JSGlobalObject *ctx, JSObject *o)
{
    Structure *s = structureOf(o);
    if (!Structure_hasNonReifiedStaticProperties(s))
        return;
    Reify r = { ctx, o, MarkedBlock_blockFor(s)->vm, false };
    if (!Structure_isDictionary(s)) {
        DeferredWatchpointFire deferred;
        DeferredWatchpointFire_init(&deferred);
        JSObject_setStructure(r.vm, o, Structure_toCacheableDictionaryTransition(r.vm, s, &deferred));
        Structure_fireDeferred(r.vm, s, &deferred);
    }
    Structure_forEachStaticEntry(structureOf(o), reifyOne, &r);
    if (!r.failed && !threw(o))
        NamedProperties_finishReification(r.vm, structureOf(o));
}

bool JSObject_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    if (Structure_typeInfo(structureOf(o)).flags & OverridesGetOwnPropertySlot) {
        const PropertyMethods *methods = JSObject_propertyMethods(o);
        RELEASE_ASSERT(methods);
        if (methods->getOwnPropertySlot)
            return methods->getOwnPropertySlot(ctx, o, name, slot);
    }
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
/// LateProperties.h. A program without that file has no such property.
__attribute__((weak)) bool JSObject_makeLateProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name);
bool JSObject_getOwnPropertySlotOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    Structure *s = structureOf(o);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    uint32_t attributes = 0;
    PropertyOffset offset = Structure_get(vm, s, name, &attributes);
    if (offset == invalidOffset && Structure_hasNonReifiedStaticProperties(s)) {
        const JSCFunctionListEntry *entry = Structure_staticEntry(s, name);
        if (!entry || !makeStaticProperty(ctx, o, name, entry))
            return false;
        s = structureOf(o);
        offset = Structure_get(vm, s, name, &attributes);
    }
    if (offset == invalidOffset)
        return false;
    if (attributes & CustomValue && JSObject_makeLateProperty && slot->internalMethodType != InternalMethodType_VMInquiry && slot->internalMethodType != InternalMethodType_HasProperty) {
        if (!JSObject_makeLateProperty(ctx, o, name))
            return false;
        s = structureOf(o);
        offset = Structure_get(vm, s, name, &attributes);
        if (offset == invalidOffset)
            return false;
    }
    PropertySlot_setSlot(slot, o, attributes, *JSObject_locationForOffset(o, offset), offset);
    if (Structure_isUncacheableDictionary(s))
        PropertySlot_disableCaching(slot);
    return true;
}

static JSObject *storedPrototypeObject(const JSObject *o)
{
    JSValue prototype = Structure_storedPrototype(structureOf(o), o);
    return JSValue_isCell(prototype) ? (JSObject *)JSValue_asCell(prototype) : NULL;
}

static bool answersForTheNumber(const JSObject *o, JSAtom name)
{
    return o->cell.type >= FirstTypedArrayType && o->cell.type <= LastTypedArrayTypeExcludingDataView && JSAtom_isCanonicalNumericIndexString(MarkedBlock_blockFor(structureOf(o))->vm, name);
}
bool JSObject_getPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    if (slot->thisValue == ValueEmpty)
        slot->thisValue = JSValue_fromCell(o);
    for (; o; o = storedPrototypeObject(o)) {
        if (JSObject_getOwnPropertySlot(ctx, o, name, slot))
            return true;
        if (slot->isTaintedByOpaqueObject || threw(o))
            return false;
        if (answersForTheNumber(o, name)) {
            PropertySlot_disableCaching(slot);
            return false;
        }
        if (Structure_typeInfo(structureOf(o)).flags & OverridesGetPrototype) {
            PropertySlot_disableCaching(slot);
            slot->isTaintedByOpaqueObject = true;
            return false;
        }
        if (Structure_isUncacheableDictionary(structureOf(o)))
            PropertySlot_disableCaching(slot);
    }
    return false;
}

JSValue PropertySlot_getValue(JSGlobalObject *ctx, const PropertySlot *slot, JSAtom name, JSValue thisValue)
{
    switch ((PropertySlotType)slot->propertyType) {
    case PropertySlot_Unset: return ValueUndefined;
    case PropertySlot_Value:
    case PropertySlot_ModuleNamespace:
    case PropertySlot_ProxyObject: return slot->value;
    case PropertySlot_Getter: {
        GetterSetter *pair = (GetterSetter *)JSValue_asCell(slot->value);
        return GetterSetter_isGetterNull(pair) ? ValueUndefined : GetterSetter_callGetter(ctx, pair, thisValue);
    }
    case PropertySlot_CustomValue: return ((GetValueFunc *)slot->customGetter)(ctx, JSValue_fromCell(slot->slotBase), name);
    case PropertySlot_CustomAccessor: return ((GetValueFunc *)slot->customGetter)(ctx, thisValue, name);
    }
    RELEASE_ASSERT(false);
}

/// The last step of a write whose receiver is not the object that the search began with (OrdinarySetWithOwnDescriptor).
static PropertyRefusal putToReceiver(JSGlobalObject *ctx, JSObject *receiver, JSAtom name, JSValue value, PutPropertySlot *slot)
{
    PropertySlot own;
    PropertySlot_init(&own);
    noteSlot(slot, PutPropertySlot_Uncachable, receiver, invalidOffset);
    own.internalMethodType = InternalMethodType_GetOwnProperty;
    if (JSObject_getOwnPropertySlot(ctx, receiver, name, &own)) {
        if (own.attributes & (ReadOnly | Accessor | CustomAccessor))
            return own.attributes & ReadOnly ? PropertyRefusal_ReadOnly : PropertyRefusal_NotConfigurable;
        PropertyDescriptor d = { .value = value, .getter = ValueUndefined, .setter = ValueUndefined, .present = Descriptor_hasValue };
        return JSObject_defineOwnProperty(ctx, receiver, name, &d);
    }
    if (threw(receiver))
        return PropertyRefusal_Threw;
    PropertyDescriptor d = { value, ValueUndefined, ValueUndefined, 0, Descriptor_hasValue | Descriptor_hasWritable | Descriptor_hasEnumerable | Descriptor_hasConfigurable };
    return JSObject_defineOwnProperty(ctx, receiver, name, &d);
}

/// Classes whose [[Set]] is another one than the ordinary also when they are only met as a prototype. The others say with their own property all there is to say.
static bool interceptsPutOfHeirs(const JSObject *o)
{
    uint8_t type = o->cell.type;
    return type == ProxyObjectType || type == ModuleNamespaceObjectType || type == HostObjectType || (type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView);
}
PropertyRefusal JSObject_put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    if (Structure_typeInfo(structureOf(o)).flags & OverridesPut) {
        const PropertyMethods *methods = JSObject_propertyMethods(o);
        RELEASE_ASSERT(methods);
        if (methods->put)
            return methods->put(ctx, o, name, value, receiver, slot);
    }
    return JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
}
/// The search makes static and late properties: then the object has not got the structure any more that the caller saw, and the store is not one to keep.
PropertyRefusal JSObject_putOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    VM *vm = MarkedBlock_blockFor(structureOf(o))->vm;
    bool isOrdinary = receiver == JSValue_fromCell(o) && !JSObject_isDefinedByHost(o);
    const Structure *before = structureOf(o);
    for (JSObject *at = o; at; at = storedPrototypeObject(at)) {
        if (at != o && Structure_typeInfo(structureOf(at)).flags & OverridesPut && interceptsPutOfHeirs(at)) {
            noteSlot(slot, PutPropertySlot_Uncachable, at, invalidOffset);
            return JSObject_put(ctx, at, name, value, receiver, slot);
        }
        PropertySlot own;
        PropertySlot_init(&own);
        own.internalMethodType = InternalMethodType_GetOwnProperty;
        if (!JSObject_getOwnPropertySlot(ctx, at, name, &own)) {
            if (threw(at))
                return PropertyRefusal_Threw;
            continue;
        }
        if (own.propertyType == PropertySlot_Getter) {
            GetterSetter *pair = (GetterSetter *)JSValue_asCell(own.value);
            if (GetterSetter_ignoresAssignment(pair) && GetterSetter_isSetterNull(pair))
                return PropertyRefusal_Ignored;
            noteSlot(slot, own.isCacheable ? PutPropertySlot_Setter : PutPropertySlot_Uncachable, at, own.cachedOffset);
            if (GetterSetter_isSetterNull(pair))
                return PropertyRefusal_NoSetter;
            return GetterSetter_callSetter(ctx, pair, receiver, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
        }
        if (own.attributes & ReadOnly)
            return PropertyRefusal_ReadOnly;
        if (own.attributes & (CustomAccessor | CustomValue)) {
            PutValueFunc *setter = ((CustomGetterSetter *)JSValue_asCell(own.value))->setter;
            if (!setter)
                return PropertyRefusal_NoSetter;
            bool isAccessor = own.attributes & CustomAccessor;
            noteSlot(slot, !own.isCacheable ? PutPropertySlot_Uncachable : isAccessor ? PutPropertySlot_CustomAccessor : PutPropertySlot_CustomValue, at, own.cachedOffset);
            if (slot)
                slot->customSetter = (const void *)setter;
            return setter(ctx, isAccessor ? receiver : JSValue_fromCell(at), value, name) ? PropertyRefusal_None : PropertyRefusal_Threw;
        }
        if (isOrdinary && at == o && structureOf(o) == before && !(Structure_typeInfo(before).flags & OverridesGetOwnPropertySlot)
            && own.propertyType == PropertySlot_Value && own.isCacheable && own.cachedOffset != invalidOffset) {
            Structure_didReplaceProperty(vm, structureOf(o), own.cachedOffset);
            putDirectOffset(vm, o, own.cachedOffset, value);
            noteSlot(slot, PutPropertySlot_ExistingProperty, o, own.cachedOffset);
            return PropertyRefusal_None;
        }
        break;
    }
    if (isOrdinary) {
        const bool wasMadeOnTheWay = structureOf(o) != before;
        const PropertyRefusal refusal = putDirectInternal(vm, o, name, value, 0, PutMode_Put, slot);
        if (wasMadeOnTheWay && slot)
            slot->type = PutPropertySlot_Uncachable;
        return refusal;
    }
    if (!JSValue_isCell(receiver) || JSValue_asCell(receiver)->type < ObjectType)
        return PropertyRefusal_ReadOnly;
    return putToReceiver(ctx, (JSObject *)JSValue_asCell(receiver), name, value, slot);
}

static bool sameValue(JSValue a, JSValue b);
static void accessorsOf(const PropertySlot *own, JSValue *getter, JSValue *setter)
{
    const GetterSetter *pair = own && own->attributes & Accessor ? (GetterSetter *)JSValue_asCell(own->value) : NULL;
    *getter = pair ? GetterSetter_getterOrUndefined(pair) : ValueUndefined;
    *setter = pair ? GetterSetter_setterOrUndefined(pair) : ValueUndefined;
}
PropertyRefusal PropertyDescriptor_validate(const PropertyDescriptor *d, const PropertySlot *own, bool isExtensible)
{
    if (!own)
        return isExtensible ? PropertyRefusal_None : PropertyRefusal_NotExtensible;
    if (!(own->attributes & DontDelete))
        return PropertyRefusal_None;
    bool wantsAccessor = d->present & (Descriptor_hasGet | Descriptor_hasSet), wantsData = d->present & (Descriptor_hasValue | Descriptor_hasWritable), wasAccessor = own->attributes & AnyAccessor;
    JSValue getter, setter;
    accessorsOf(own, &getter, &setter);
    if (d->present & Descriptor_hasConfigurable && !(d->attributes & DontDelete))
        return PropertyRefusal_ChangeConfigurable;
    if (d->present & Descriptor_hasEnumerable && (d->attributes ^ own->attributes) & DontEnum)
        return PropertyRefusal_ChangeEnumerable;
    if (wasAccessor ? wantsData : wantsAccessor)
        return PropertyRefusal_ChangeAccessMechanism;
    if (wasAccessor && d->present & Descriptor_hasSet && d->setter != setter)
        return PropertyRefusal_ChangeSetter;
    if (wasAccessor && d->present & Descriptor_hasGet && d->getter != getter)
        return PropertyRefusal_ChangeGetter;
    if (wasAccessor || !(own->attributes & ReadOnly))
        return PropertyRefusal_None;
    if (d->present & Descriptor_hasWritable && !(d->attributes & ReadOnly))
        return PropertyRefusal_ChangeWritable;
    return d->present & Descriptor_hasValue && !sameValue(d->value, own->value) ? PropertyRefusal_ChangeReadOnlyValue : PropertyRefusal_None;
}
void PropertyDescriptor_apply(VM *vm, JSGlobalObject *ctx, const PropertyDescriptor *d, const PropertySlot *own, JSValue *value, uint32_t *attributes)
{
    bool wantsAccessor = d->present & (Descriptor_hasGet | Descriptor_hasSet), wantsData = d->present & (Descriptor_hasValue | Descriptor_hasWritable), wasAccessor = own && own->attributes & AnyAccessor;
    uint32_t a = own ? own->attributes & (ReadOnly | DontEnum | DontDelete) : ReadOnly | DontEnum | DontDelete;
    if (d->present & Descriptor_hasEnumerable)
        a = (a & ~DontEnum) | (d->attributes & DontEnum);
    if (d->present & Descriptor_hasConfigurable)
        a = (a & ~DontDelete) | (d->attributes & DontDelete);
    if (wantsAccessor) {
        JSValue getter, setter;
        accessorsOf(own, &getter, &setter);
        *value = JSValue_fromCell(GetterSetter_create(vm, ctx, d->present & Descriptor_hasGet ? d->getter : getter, d->present & Descriptor_hasSet ? d->setter : setter));
        *attributes = (a & ~ReadOnly) | Accessor;
        return;
    }
    if (wasAccessor && !wantsData) {
        const GetterSetter *pair = own->attributes & Accessor ? (GetterSetter *)JSValue_asCell(own->value) : NULL;
        *value = pair && GetterSetter_ignoresAssignment(pair) ? JSValue_fromCell(GetterSetter_create(vm, ctx, GetterSetter_getterOrUndefined(pair), ValueUndefined)) : own->value;
        *attributes = (a & ~ReadOnly) | (own->attributes & AnyAccessor);
        return;
    }
    if (wasAccessor)
        a |= ReadOnly;
    if (d->present & Descriptor_hasWritable)
        a = (a & ~ReadOnly) | (d->attributes & ReadOnly);
    *value = d->present & Descriptor_hasValue ? d->value : own && !wasAccessor ? own->value : ValueUndefined;
    *attributes = a;
}
PropertyRefusal JSObject_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->defineOwnProperty ? methods->defineOwnProperty(ctx, o, name, d) : JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
PropertyRefusal JSObject_defineOwnPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    VM *vm = MarkedBlock_blockFor(structureOf(o))->vm;
    PropertySlot slot, *own = &slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    if (!JSObject_getOwnPropertySlotOrdinary(ctx, o, name, &slot)) {
        if (threw(o))
            return PropertyRefusal_Threw;
        own = NULL;
    }
    PropertyRefusal refusal = PropertyDescriptor_validate(d, own, Structure_isStructureExtensible(structureOf(o)));
    if (refusal != PropertyRefusal_None)
        return refusal;
    JSValue value;
    uint32_t attributes;
    PropertyDescriptor_apply(vm, ctx, d, own, &value, &attributes);
    JSObject_putDirect(vm, o, name, value, attributes, NULL);
    return PropertyRefusal_None;
}

static double NamedProperties_numberOf(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
static bool sameValue(JSValue a, JSValue b)
{
    if (a == b)
        return true;
    if (JSValue_isNumber(a) && JSValue_isNumber(b)) {
        double x = NamedProperties_numberOf(a), y = NamedProperties_numberOf(b);
        return x != x ? y != y : x == y && signbit(x) == signbit(y);
    }
    return JSValue_isCell(a) && JSValue_isCell(b) && JSCell_sameText(JSValue_asCell(a), JSValue_asCell(b));
}

static void shrinkInPlace(void *opaque_, VM *vm, Structure *s, PropertyOffset offset, PropertyOffset newMaxOffset)
{
    (void)opaque_, (void)offset;
    Structure_setMaxOffset(vm, s, newMaxOffset);
}

bool JSObject_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->deleteProperty ? methods->deleteProperty(ctx, o, name, slot) : JSObject_deletePropertyOrdinary(ctx, o, name, slot);
}
bool JSObject_deletePropertyOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    Structure *s = structureOf(o);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    DeletePropertySlot answer = { invalidOffset, DeletePropertySlot_ConfigurableMiss, !Structure_isUncacheableDictionary(s) };
    uint32_t attributes = 0;
    if (Structure_hasNonReifiedStaticProperties(s) && Structure_findPropertyHashEntry(s, name, &attributes)) {
        JSObject_reifyAllStaticProperties(ctx, o);
        if (threw(o))
            return false;
        s = structureOf(o);
        answer.isCacheable = false;
    }
    PropertyOffset offset = Structure_get(vm, s, name, &attributes);
    if (offset == invalidOffset) {
        if (slot)
            *slot = answer;
        return true;
    }
    answer.cachedOffset = offset;
    answer.type = attributes & DontDelete ? DeletePropertySlot_Nonconfigurable : DeletePropertySlot_DeleteHit;
    if (answer.type == DeletePropertySlot_DeleteHit) {
        if (Structure_isUncacheableDictionary(s)) {
            answer.isCacheable = false;
            Structure_removePropertyWithoutTransition(vm, s, name, shrinkInPlace, NULL);
            putDirectOffset(vm, o, offset, ValueEmpty);
            JSObject_didChangeChain(vm, o);
        } else {
            DeferredWatchpointFire deferred;
            DeferredWatchpointFire_init(&deferred);
            Structure *next = Structure_removePropertyTransition(vm, s, name, &offset, &deferred);
            RELEASE_ASSERT(outOfLineCapacityOf(next) == outOfLineCapacityOf(s));
            if (Structure_isDictionary(next))
                answer.isCacheable = false;
            JSObject_setStructure(vm, o, next);
            putDirectOffset(vm, o, offset, ValueEmpty);
            JSObject_didChangeChain(vm, o);
            Structure_fireDeferred(vm, s, &deferred);
        }
    }
    if (slot)
        *slot = answer;
    return answer.type != DeletePropertySlot_Nonconfigurable;
}

typedef struct Names { VM *vm; Structure *structure; void (*functor)(void *opaque, JSAtom name, uint32_t attributes); void *opaque_; bool statics; } Names;
static void nameOfStatic(void *opaque_, JSAtom name, const JSCFunctionListEntry *entry)
{
    Names *n = opaque_;
    uint32_t attributes = attributesOfStaticEntry(entry, name);
    Structure_get(n->vm, n->structure, name, &attributes);
    n->functor(n->opaque_, name, attributes);
}
static bool nameOfSlot(void *opaque_, const PropertyTableEntry *entry)
{
    Names *n = opaque_;
    if (!n->statics || !Structure_staticEntry(n->structure, entry->key))
        n->functor(n->opaque_, entry->key, entry->attributes);
    return true;
}
void JSObject_forEachOwnProperty(JSGlobalObject *ctx, JSObject *o, void (*functor)(void *opaque, JSAtom name, uint32_t attributes), void *opaque_)
{
    (void)ctx;
    Structure *s = structureOf(o);
    Names n = { MarkedBlock_blockFor(s)->vm, s, functor, opaque_, Structure_hasNonReifiedStaticProperties(s) };
    if (n.statics)
        Structure_forEachStaticEntry(s, nameOfStatic, &n);
    Structure_forEachProperty(n.vm, s, nameOfSlot, &n);
}

bool JSObject_getOwnPropertyNamesOrdinary(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    JSObject_forEachOwnIndex(o, names->index, names->opaque);
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return true;
}
bool JSObject_getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    if (methods && methods->getOwnPropertyNames)
        return methods->getOwnPropertyNames(ctx, o, names);
    return JSObject_getOwnPropertyNamesOrdinary(ctx, o, names);
}

static void changeAll(JSGlobalObject *ctx, JSObject *o, TransitionKind kind)
{
    JSObject_reifyAllStaticProperties(ctx, o);
    if (threw(o))
        return;
    JSObject_prepareElementsFor(ctx, o, kind);
    if (threw(o))
        return;
    Structure *s = structureOf(o);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    if (kind == Freeze ? Structure_isFrozen(vm, s) : kind == Seal ? Structure_isSealed(vm, s) : !Structure_isStructureExtensible(s))
        return;
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    JSObject_setStructure(vm, o, Structure_nonPropertyTransition(vm, s, kind, &deferred));
    if (kind == Freeze)
        JSObject_didChangeChain(vm, o);
    Structure_fireDeferred(vm, s, &deferred);
}
bool JSObject_preventExtensions(JSGlobalObject *ctx, JSObject *o)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    if (methods && methods->preventExtensions)
        return methods->preventExtensions(ctx, o);
    JSObject_preventExtensionsOrdinary(ctx, o);
    return !threw(o);
}
bool JSObject_isExtensible(JSGlobalObject *ctx, JSObject *o)
{
    if (Structure_typeInfo(structureOf(o)).flags & OverridesIsExtensible && JSObject_propertyMethods(o)->isExtensible)
        return JSObject_propertyMethods(o)->isExtensible(ctx, o);
    return Structure_isStructureExtensible(structureOf(o));
}
JSValue JSObject_getPrototype(JSGlobalObject *ctx, JSObject *o)
{
    if (Structure_typeInfo(structureOf(o)).flags & OverridesGetPrototype)
        return JSObject_propertyMethods(o)->getPrototype(ctx, o);
    return Structure_storedPrototype(structureOf(o), o);
}
void JSObject_preventExtensionsOrdinary(JSGlobalObject *ctx, JSObject *o) { changeAll(ctx, o, PreventExtensions); }
void JSObject_seal(JSGlobalObject *ctx, JSObject *o) { changeAll(ctx, o, Seal); }
void JSObject_freeze(JSGlobalObject *ctx, JSObject *o) { changeAll(ctx, o, Freeze); }

bool JSObject_setPrototype(JSGlobalObject *ctx, JSObject *o, JSValue prototype)
{
    const PropertyMethods *methods = JSObject_propertyMethods(o);
    return methods && methods->setPrototype ? methods->setPrototype(ctx, o, prototype) : JSObject_setPrototypeOrdinary(ctx, o, prototype);
}
bool JSObject_setPrototypeOrdinary(JSGlobalObject *ctx, JSObject *o, JSValue prototype)
{
    (void)ctx;
    Structure *s = structureOf(o);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    if (Structure_storedPrototype(s, o) == prototype)
        return true;
    if (!Structure_isStructureExtensible(s) || Structure_typeInfo(s).flags & IsImmutablePrototypeExoticObject)
        return false;
    for (JSObject *at = JSValue_isCell(prototype) ? (JSObject *)JSValue_asCell(prototype) : NULL; at; at = storedPrototypeObject(at)) {
        if (at == o)
            return false;
        if (Structure_typeInfo(structureOf(at)).flags & OverridesGetPrototype)
            break;
    }
    if (JSValue_isCell(prototype))
        JSObject_didBecomePrototype(vm, (JSObject *)JSValue_asCell(prototype));
    if (Structure_hasPolyProto(s)) {
        putDirectOffset(vm, o, knownPolyProtoOffset, prototype);
        JSObject_didChangeChain(vm, o);
        JSObject_didChangePrototype(vm, o);
        return true;
    }
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    JSObject_setStructure(vm, o, Structure_changePrototypeTransition(vm, s, prototype, &deferred));
    JSObject_didChangeChain(vm, o);
    Structure_fireDeferred(vm, s, &deferred);
    JSObject_didChangePrototype(vm, o);
    return true;
}
