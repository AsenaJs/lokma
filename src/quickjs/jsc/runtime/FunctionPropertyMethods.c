/// Functions, `arguments` and scopes: the tables that lead the questions of PropertyMethods.h to the bodies of the scopes (jsc/runtime/JSFunction.h). From our own description; JSFunction.* (LGPL) was not read.
#include "PropertyMethods.h"
#include "JSFunction.h"
#include "StructureInternals.h"
#include <stdlib.h>
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

static bool threw(const JSObject *o) { return VM_fields(MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm)->exception; }
static bool isReceiver(const JSObject *o, JSValue receiver) { return receiver == JSValue_fromCell(o); }
static bool refuseDeletion(DeletePropertySlot *slot)
{
    if (slot)
        *slot = (DeletePropertySlot){ invalidOffset, DeletePropertySlot_Nonconfigurable, false };
    return false;
}

/// Functions: length, name and prototype are made when somebody asks. A store to one of them is never cached: the next one has to come through JSFunction_put() as well, or `new` goes on with the
/// old prototype.
static bool functionGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    return JSFunction_getOwnPropertySlot(ctx, (JSFunction *)o, name) >= 0 && JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
static PropertyRefusal functionPut(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    if (isReceiver(o, receiver) && JSFunction_put(ctx, (JSFunction *)o, name) < 0)
        return PropertyRefusal_Threw;
    PropertyRefusal refusal = JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
    if (slot && (name == JS_ATOM_prototype || name == JS_ATOM_length || name == JS_ATOM_name))
        slot->type = PutPropertySlot_Uncachable;
    return refusal;
}
static PropertyRefusal functionDefineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    return JSFunction_defineOwnProperty(ctx, (JSFunction *)o, name) < 0 ? PropertyRefusal_Threw : JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
static bool functionDeleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    JSFunction *f = (JSFunction *)o;
    if (!JSFunction_reifyLazyProperty(ctx, f, name) || !JSObject_deletePropertyOrdinary(ctx, o, name, slot))
        return false;
    JSFunction_didDeleteProperty(f, name);
    return true;
}
static bool functionGetOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    JSObject_forEachOwnIndex(o, names->index, names->opaque);
    if (!Structure_hasNonReifiedStaticProperties(JSCell_structure(&o->cell)))
        return JSFunction_forEachOwnName(ctx, (JSFunction *)o, names->name, names->opaque);
    if (!JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_length) || !JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_name) || !JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_prototype))
        return false;
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return true;
}
/// The late names have to be there before the structure says that no name may come.
static bool functionPreventExtensions(JSGlobalObject *ctx, JSObject *o)
{
    if (!JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_length) || !JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_name) || !JSFunction_reifyLazyProperty(ctx, (JSFunction *)o, JS_ATOM_prototype))
        return false;
    JSObject_preventExtensionsOrdinary(ctx, o);
    return true;
}
const PropertyMethods JSFunction_propertyMethods = {
    .getOwnPropertySlot = functionGetOwnPropertySlot, .put = functionPut, .defineOwnProperty = functionDefineOwnProperty, .deleteProperty = functionDeleteProperty,
    .getOwnPropertyNames = functionGetOwnPropertyNames, .preventExtensions = functionPreventExtensions,
};

/// `arguments`.
static bool argumentsGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    int done = Arguments_getOwnPropertySlot(ctx, o, name, slot);
    return done ? done > 0 : JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
static bool argumentsGetOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    int done = Arguments_getOwnPropertySlotByIndex(ctx, o, index, slot);
    return done ? done > 0 : JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, slot);
}
static PropertyRefusal argumentsPut(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    StructureID before = o->cell.structureID;
    if (isReceiver(o, receiver) && Arguments_put(ctx, o, name) < 0)
        return PropertyRefusal_Threw;
    PutPropertySlot shadow = *slot;
    return JSObject_putOrdinary(ctx, o, name, value, receiver, o->cell.structureID == before ? slot : &shadow);
}
static PropertyRefusal argumentsPutByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    int done = Arguments_putByIndex(ctx, o, index, value, receiver);
    return done ? done > 0 ? PropertyRefusal_None : PropertyRefusal_Threw : JSObject_putByIndexWithReceiverOrdinary(ctx, o, index, value, receiver, isStrictMode);
}
static PropertyRefusal argumentsDefineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    return Arguments_defineOwnProperty(ctx, o, name) < 0 ? PropertyRefusal_Threw : JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
static bool argumentsDeleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    return Arguments_deleteProperty(ctx, o, name) >= 0 && JSObject_deletePropertyOrdinary(ctx, o, name, slot);
}
static bool argumentsDeletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { return Arguments_deletePropertyByIndex(ctx, o, index) > 0; }
typedef struct Indexes { uint32_t *data, size, capacity; } Indexes;
static void addMapped(void *opaque, uint32_t index)
{
    Indexes *list = opaque;
    if (list->size == list->capacity) {
        list->capacity = list->capacity ? list->capacity * 2 : 16;
        list->data = realloc(list->data, list->capacity * sizeof *list->data);
        if (!list->data)
            crashBecauseMemoryIsExhausted("the names of arguments");
    }
    list->data[list->size++] = index;
}
static void emitMapped(void *opaque, uint32_t index)
{
    const OwnPropertyNames *names = opaque;
    names->index(names->opaque, index, 0);
}
static void addOwn(void *opaque, uint32_t index, uint32_t attributes) { (void)attributes, addMapped(opaque, index); }
static int rising(const void *a, const void *b) { return *(const uint32_t *)a < *(const uint32_t *)b ? -1 : *(const uint32_t *)a > *(const uint32_t *)b; }
static bool argumentsGetOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    if (!Arguments_materializeSpecialsForNames(ctx, o))
        return false;
    Indexes list = { 0 };
    JSObject_forEachOwnIndex(o, addOwn, &list);
    if (!list.size) {
        OwnPropertyNames callbacks = *names;
        Arguments_forEachMappedIndex(o, emitMapped, &callbacks);
    } else {
        Arguments_forEachMappedIndex(o, addMapped, &list);
        qsort(list.data, list.size, sizeof *list.data, rising);
    }
    for (uint32_t i = 0; i < list.size; i++) {
        PropertySlot slot;
        PropertySlot_init(&slot);
        if ((!i || list.data[i] != list.data[i - 1]) && argumentsGetOwnPropertySlotByIndex(ctx, o, list.data[i], &slot))
            names->index(names->opaque, list.data[i], slot.attributes);
    }
    free(list.data);
    Arguments_forEachSpecialName(o, names->name, names->opaque);
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return !threw(o);
}
const PropertyMethods Arguments_propertyMethods = {
    .getOwnPropertySlot = argumentsGetOwnPropertySlot, .getOwnPropertySlotByIndex = argumentsGetOwnPropertySlotByIndex, .put = argumentsPut, .putByIndex = argumentsPutByIndex,
    .defineOwnProperty = argumentsDefineOwnProperty, .defineOwnIndexedProperty = Arguments_defineOwnIndexedProperty, .deleteProperty = argumentsDeleteProperty,
    .deletePropertyByIndex = argumentsDeletePropertyByIndex, .getOwnPropertyNames = argumentsGetOwnPropertyNames,
};

/// Scopes, for direct eval and `with`.
static bool environmentGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    int done = JSLexicalEnvironment_getOwnPropertySlot(ctx, (JSLexicalEnvironment *)o, name, slot);
    return done ? done > 0 : JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
static PropertyRefusal environmentPut(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    PropertyRefusal refusal = PropertyRefusal_None;
    int done = JSLexicalEnvironment_put(ctx, (JSLexicalEnvironment *)o, name, value, &refusal);
    return done ? done > 0 ? refusal : PropertyRefusal_Threw : JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
}
static bool environmentDeleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    return JSLexicalEnvironment_mayDelete(ctx, (JSLexicalEnvironment *)o, name) ? JSObject_deletePropertyOrdinary(ctx, o, name, slot) : refuseDeletion(slot);
}
static bool environmentGetOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    JSObject_forEachOwnIndex(o, names->index, names->opaque);
    JSLexicalEnvironment_forEachName((JSLexicalEnvironment *)o, names->name, names->opaque);
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return true;
}
const PropertyMethods JSLexicalEnvironment_propertyMethods = {
    .getOwnPropertySlot = environmentGetOwnPropertySlot, .put = environmentPut, .deleteProperty = environmentDeleteProperty, .getOwnPropertyNames = environmentGetOwnPropertyNames,
};
