/// Properties of objects as `glue/json.c` and `glue/property.c` ask for them on the new core (part 4.G25). In the unit of the engine. The contract is in `host_g25.h`.
#include "host.h"
#include "JSObjectElements.h"
#include "LateProperties.h"
#include "maps.h"

JSValue js_new_list_of(JSGlobalObject *ctx, size_t count, const JSValue *values)
{
    JSObject *list = JSArray_tryCreateWithValues(ctx, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | UndecidedShape), values, 1, (uint32_t)count);
    return list ? js_dup(JSValue_fromCell(list)) : JS_ThrowOutOfMemory(ctx);
}
bool js_put_all(JSGlobalObject *ctx, JSObject *p, size_t count, const JSAtom *names, const JSValue *values)
{
    for (size_t i = 0; i < count; i++) {
        uint32_t index;
        if (!JS_AtomIsArrayIndex(ctx, &index, names[i]))
            JSObject_putDirect(ctx->rt, p, names[i], values[i], 0, NULL);
        else if (JSObject_putDirectIndex(ctx, p, index, values[i], 0) != PropertyRefusal_None)
            return false;
    }
    return true;
}
bool js_has_indices(const JSObject *p) { return p->cell.indexingTypeAndMisc & IndexingShapeMask; }
bool js_is_unread_library(JSGlobalObject *ctx, JSObject *p, JSAtom name)
{
    const JSValue value = JSObject_getDirect(ctx->rt, p, name, NULL);
    return value == ValueEmpty || LateValue_is(value);
}

/// Slots by their number, offsetForPropertyNumber().
static uint32_t slotCountOf(const Structure *s) { return numberOfSlotsForMaxOffset(Structure_maxOffset(s), s->inlineCapacity); }
uint32_t js_slot_count(const JSObject *p) { return slotCountOf(JSCell_structure(&p->cell)); }
uint32_t js_own_walk_slot(const JSOwnWalk *walk, int at)
{
    const PropertyOffset offset = PropertyTable_entryAt(walk->table, (uint32_t)at).offset;
    return offset < firstOutOfLineOffset ? (uint32_t)offset : (uint32_t)(offset - firstOutOfLineOffset) + walk->structure->inlineCapacity;
}
/// `length` of a list is no slot, `var` of a script lies in a symbol table, and a function makes its names when somebody asks. The elements of a typed array are no names here.
bool js_own_walk_is_whole(const JSObject *p)
{
    return is_typed_array(js_class_of(p)) || !(Structure_typeInfo(JSCell_structure(&p->cell)).flags & (OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames | OverridesGetOwnSpecialPropertyNames));
}
static JSValue *plainSlot(const JSObject *p, uint32_t slot)
{
    if (slot >= js_slot_count(p))
        return NULL;
    JSValue *at = JSObject_locationForOffset((JSObject *)(uintptr_t)p, offsetForPropertyNumber(slot, JSCell_structure(&p->cell)->inlineCapacity));
    const JSValue v = *at;
    if (v == ValueEmpty || LateValue_is(v) || (JSValue_isCell(v) && (JSValue_asCell(v)->type == GetterSetterType || JSValue_asCell(v)->type == CustomGetterSetterType)))
        return NULL;
    return at;
}
bool js_slot_get(const JSObject *p, uint32_t slot, JSValue *value)
{
    const JSValue *at = plainSlot(p, slot);
    if (at)
        *value = *at;
    return at;
}
bool js_slot_set(JSGlobalObject *ctx, JSObject *p, uint32_t slot, JSValue owned)
{
    JSValue *at = plainSlot(p, slot);
    if (!at) {
        Heap_unprotect(ctx->rt, owned);
        return false;
    }
    Structure *s = JSCell_structure(&p->cell);
    Structure_didReplaceProperty(ctx->rt, s, offsetForPropertyNumber(slot, s->inlineCapacity));
    WriteBarrier_setSlotOwned(ctx->rt, at, &p->cell, owned);
    return true;
}
JSValue js_place_value(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace place)
{
    return place.offset == invalidOffset ? js_own_data(p, name) : js_place_get(p, place);
}

/// A dictionary belongs to one object and changes in place. A structure with holes is listed anew each time, as on today's core.
bool js_may_share_slots(const JSObject *p) { return !Structure_isDictionary(JSCell_structure(&p->cell)); }
bool js_shares_slots(const JSObject *p)
{
    Structure *s = JSCell_structure(&p->cell);
    if (Structure_isDictionary(s))
        return false;
    const PropertyTable *table = Structure_propertyTableForWalk(HeapCell_vm(p), s);
    return slotCountOf(s) == (table ? PropertyTable_size(table) : 0);
}
void js_share_slots(JSGlobalObject *ctx, JSObject *p) { (void)ctx, (void)p; }

/// JSC__JSFinalObject__createBlank, copyObjectWithButterfly. Accessors and values that are late come from `like`, also into an object without values: their slots hold no plain value.
static JSValue newOfStructure(JSGlobalObject *ctx, Structure *s, const JSObject *like, const JSObject *values)
{
    VM *vm = ctx->rt;
    if (Structure_isDictionary(s))
        s = Structure_toCacheableDictionaryTransition(vm, s, NULL);
    const JSValue made = JS_NewObjectFromShape(ctx, (JSShape *)(void *)s, JS_CLASS_OBJECT, NULL);
    if (JS_IsException(made))
        return made;
    JSObject *o = (JSObject *)JSValue_asCell(made);
    const uint32_t count = js_slot_count(like);
    const uint32_t capacity = s->inlineCapacity, from = JSCell_structure(&like->cell)->inlineCapacity;
    for (uint32_t i = 0; i < count; i++) {
        const JSObject *source = values ? values : plainSlot(like, i) ? NULL : like;
        if (source)
            WriteBarrier_setSlot(vm, JSObject_locationForOffset(o, offsetForPropertyNumber(i, capacity)), &o->cell,
                *JSObject_locationForOffset((JSObject *)(uintptr_t)source, offsetForPropertyNumber(i, source == like ? from : JSCell_structure(&source->cell)->inlineCapacity)));
    }
    return made;
}
JSValue js_new_same(JSGlobalObject *ctx, const JSObject *like, const JSObject *values) { return newOfStructure(ctx, JSCell_structure(&like->cell), like, values); }
JSValue js_new_same_and(JSGlobalObject *ctx, const JSObject *like, JSAtom name)
{
    Structure *s = JSCell_structure(&like->cell);
    PropertyOffset offset;
    Structure *next = Structure_isDictionary(s) ? NULL : Structure_addPropertyTransitionToExistingStructureConcurrently(s, name, 0, &offset);
    if (!next || offset != offsetForPropertyNumber(slotCountOf(s), s->inlineCapacity))
        return ValueUndefined;
    return newOfStructure(ctx, next, like, NULL);
}

/// emptyStructure() of JSFinalObjectBinding.cpp: the same structure as that of an object literal with so many names, so that both find each other's transitions.
JSValue js_new_with_room(JSGlobalObject *ctx, size_t count)
{
    VM *vm = ctx->rt;
    uint32_t capacity = count >= maxInlineCapacity ? maxInlineCapacity : ((uint32_t)count + 1) & ~1u;
    if (!capacity)
        return JS_NewObject(ctx);
    const size_t bytes = MarkedSpace_sizeClassFor(sizeof(JSObject) + capacity * sizeof(JSValue));
    if (bytes)
        capacity = (uint32_t)((bytes - sizeof(JSObject)) / sizeof(JSValue));
    if (capacity > maxInlineCapacity)
        capacity = maxInlineCapacity;
    JSObject *prototype = (JSObject *)JSValue_asCell(ctx->class_proto[JS_CLASS_OBJECT]);
    return JS_NewObjectFromShape(ctx, (JSShape *)(void *)StructureCache_emptyObjectStructureForPrototype(ctx, prototype, capacity, false, NULL), JS_CLASS_OBJECT, NULL);
}

int js_put_direct(JSGlobalObject *ctx, JSValue object, JSAtom name, JSValue value, int flags)
{
    if (!JS_IsObject(object)) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    JSObject *p = (JSObject *)JSValue_asCell(object);
    const JSClassID classID = js_class_of(p);
    if (classID == JS_CLASS_ARRAY && name == JS_ATOM_length)
        return 0;
    uint32_t index;
    const bool isIndex = JS_AtomIsArrayIndex(ctx, &index, name);
    const bool answersItself = classID == JS_CLASS_PROXY || is_typed_array(classID) || classID == JS_CLASS_ARGUMENTS || classID == JS_CLASS_MAPPED_ARGUMENTS || js_class_exotic(ctx->rt, classID);
    if (answersItself || (isIndex && classID != JS_CLASS_ARRAY && classID != JS_CLASS_OBJECT)) {
        const int all = JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE;
        return JS_DefineProperty(ctx, object, name, value, ValueUndefined, ValueUndefined, flags | all) < 0 ? -1 : 0;
    }
    if (isIndex) {
        const uint32_t attributes = (flags & JS_PROP_WRITABLE ? 0 : ReadOnly) | (flags & JS_PROP_ENUMERABLE ? 0 : DontEnum) | (flags & JS_PROP_CONFIGURABLE ? 0 : DontDelete);
        return JSObject_putDirectIndex(ctx, p, index, value, attributes) == PropertyRefusal_None && !JS_HasException(ctx) ? 0 : -1;
    }
    JSPlace place;
    js_find_own(ctx, p, name, &place);
    return js_add_own(ctx, p, name, flags & JS_PROP_C_W_E, js_dup(value));
}
void js_forget_own(JSGlobalObject *ctx, JSObject *p, JSAtom name)
{
    if (js_remove_own(ctx, p, name) < 0)
        VM_clearException(ctx->rt);
}
uint32_t js_collection_size(const JSObject *p)
{
    return js_class_of(p) == JS_CLASS_WEAKMAP ? ((const WeakMapImpl *)(const void *)p)->keyCount : js_map_size((JSObject *)(uintptr_t)p);
}
