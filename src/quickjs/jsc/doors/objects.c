/// The doors of borders/doors.h for values, objects, properties and ready structures on the new core. In the unit of the engine, behind the shared half. From our own description and 4.4, and the bodies
/// of today in engine/doors_today.h and doors_objects_today.h.
#include "JSGlobalObject.h"
#include "JSHostObject.h"
#include "StructureCache.h"
#include "StructureInternals.h"
#include "StructureRareDataCaches.h"
#include "LateProperties.h"
#include "JSObjectElements.h"
#include "Interpreter.h"
#include "NativeExecutable.h"

static bool isCellOfType(JSValue v, JSType type) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == type; }
bool js_is_string(JSValue v) { return isCellOfType(v, StringType); }
bool js_is_symbol(JSValue v) { return isCellOfType(v, SymbolType); }
bool js_is_big_int(JSValue v) { return isCellOfType(v, HeapBigIntType); }
bool js_is_object(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= FirstObjectType; }
bool js_is_exception(JSValue v) { return v == ValueException; }
bool js_is_uninitialized(JSValue v) { return v == ValueEmpty; }

static VM *vmOfObject(const JSObject *p) { return MarkedBlock_blockFor(JSCell_structure(&p->cell))->vm; }
static JSGlobalObject *realmOfObject(const JSObject *p) { return p->cell.type == GlobalObjectType ? (JSGlobalObject *)(uintptr_t)p : JSCell_structure(&p->cell)->realm; }
int js_class_of(const JSObject *p) { return JSCell_classID(&p->cell); }
JSObject *js_proto_of(const JSObject *p)
{
    JSValue prototype = Structure_storedPrototype(JSCell_structure(&p->cell), p);
    return JSValue_isCell(prototype) ? (JSObject *)JSValue_asCell(prototype) : NULL;
}
bool js_is_extensible(const JSObject *p) { return Structure_isStructureExtensible(JSCell_structure(&p->cell)); }
/// More than names in slots: elements, a class that answers for itself, or static properties that nobody asked for yet.
bool js_is_exotic(const JSObject *p)
{
    uint32_t flags = Structure_typeInfo(JSCell_structure(&p->cell)).flags;
    return Structure_hasNonReifiedStaticProperties(JSCell_structure(&p->cell)) || p->cell.indexingTypeAndMisc & IndexingShapeMask || flags & (OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames | OverridesGetOwnSpecialPropertyNames | OverridesPut | OverridesGetPrototype);
}
void *js_fields_of(JSObject *p)
{
    if (p->cell.type == HostObjectType)
        return &((JSHostObject *)(void *)p)->opaque;
    switch (JSCell_classID(&p->cell)) {
    case JS_CLASS_NUMBER: case JS_CLASS_STRING: case JS_CLASS_BOOLEAN: case JS_CLASS_SYMBOL: case JS_CLASS_BIG_INT:
        return &((JSInternalFieldObject *)(void *)p)->internalFields[JSWrapperObject_WrappedValue];
    }
    fprintf(stderr, "the fields of a %s: ", JSCell_classInfo(&p->cell)->className);
    core_door("js_fields_of: a class that is a cell of its own kind");
}

/// Asked of the library, the mark in an ErrorInstance.
bool ErrorInstance_isUncatchable(const JSObject *error);
void ErrorInstance_setUncatchable(JSObject *error, bool on);
bool js_has_flag(const JSObject *p, JSObjectFlag flag)
{
    const Structure *s = JSCell_structure(&p->cell);
    switch (flag) {
    case JSObjectFlag_extensible: return Structure_isStructureExtensible(s);
    case JSObjectFlag_constructor:
        if (p->cell.type == HostObjectType)
            return ((const JSHostObject *)(const void *)p)->isConstructor;
        if (p->cell.type == ProxyObjectType) {
            const JSObject *target = (const JSObject *)JSValue_asCell(((const ProxyObject *)(const void *)p)->internalFields[ProxyObject_Target]);
            return JSValue_isCell(((const ProxyObject *)(const void *)p)->internalFields[ProxyObject_Target]) && js_has_flag(target, flag);
        }
        return p->cell.type == JSFunctionType && getConstructData(JSValue_fromCell(p)).type != CallData_None;
    case JSObjectFlag_prototype: return Structure_hasAnyOfBitFieldFlags(s, Structure_mayBePrototype);
    case JSObjectFlag_uncatchableError: return p->cell.type == ErrorInstanceType && ErrorInstance_isUncatchable(p);
    case JSObjectFlag_masqueradesAsUndefined: return Structure_typeInfo(s).flags & MasqueradesAsUndefined;
    case JSObjectFlag_immutablePrototype: return Structure_typeInfo(s).flags & IsImmutablePrototypeExoticObject;
    }
    abort();
}
/// A flag of the type is one of the structure: the object gets a structure of its own that has it.
static void addTypeFlag(JSObject *p, uint32_t flag)
{
    VM *vm = vmOfObject(p);
    Structure *s = JSCell_structure(&p->cell);
    TypeInfo type = Structure_typeInfo(s);
    if (type.flags & flag)
        return;
    type.flags |= flag;
    if (flag == MasqueradesAsUndefined && type.type == FinalObjectType)
        type.type = ObjectType;
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    JSObject_setStructure(vm, p, Structure_withClass(vm, s, type, s->classInfo, &deferred));
    Structure_fireDeferred(vm, s, &deferred);
}
void js_set_flag(JSObject *p, JSObjectFlag flag, bool on)
{
    if (js_has_flag(p, flag) == on)
        return;
    switch (flag) {
    case JSObjectFlag_extensible:
        RELEASE_ASSERT(!on);
        JSObject_preventExtensionsOrdinary(realmOfObject(p), p);
        return;
    case JSObjectFlag_constructor:
        if (p->cell.type == HostObjectType)
            ((JSHostObject *)(void *)p)->isConstructor = on;
        else {
            RELEASE_ASSERT(p->cell.type == JSFunctionType);
            JSFunction_setNativeConstructor(realmOfObject(p), (JSFunction *)(void *)p, on);
        }
        return;
    case JSObjectFlag_prototype:
        RELEASE_ASSERT(on);
        JSObject_didBecomePrototype(vmOfObject(p), p);
        return;
    case JSObjectFlag_uncatchableError: ErrorInstance_setUncatchable(p, on); return;
    case JSObjectFlag_masqueradesAsUndefined:
        RELEASE_ASSERT(on);
        addTypeFlag(p, MasqueradesAsUndefined);
        WatchpointSet_fireAll(vmOfObject(p), &JSGlobalObject_watchpoints(realmOfObject(p))->masqueradesAsUndefinedWatchpointSet, &(FireDetail){ .what = "An object that masquerades as undefined was made" });
        return;
    case JSObjectFlag_immutablePrototype:
        RELEASE_ASSERT(on);
        addTypeFlag(p, IsImmutablePrototypeExoticObject);
        return;
    }
    abort();
}

/// Properties. No name stays late behind a place: what a static table or a function would make at the first question is made here.
static uint32_t flagsOfAttributes(uint32_t a)
{
    return (a & (ReadOnly | Accessor) ? 0 : JS_PROP_WRITABLE) | (a & DontEnum ? 0 : JS_PROP_ENUMERABLE) | (a & DontDelete ? 0 : JS_PROP_CONFIGURABLE) | (a & Accessor ? JS_PROP_GETSET : a & CustomValue ? JS_PROP_AUTOINIT : JS_PROP_NORMAL);
}
static uint32_t attributesOfPlaceFlags(uint32_t flags)
{
    uint32_t accessor = (flags & JS_PROP_TMASK) == JS_PROP_GETSET ? Accessor : 0;
    return accessor | (accessor || flags & JS_PROP_WRITABLE ? 0 : ReadOnly) | (flags & JS_PROP_ENUMERABLE ? 0 : DontEnum) | (flags & JS_PROP_CONFIGURABLE ? 0 : DontDelete);
}
bool js_find_own(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace *place)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_VMInquiry;
    bool isOfHost = p->cell.type == HostObjectType || p->cell.type == ProxyObjectType;
    if (!(isOfHost ? JSObject_getOwnPropertySlotOrdinary : JSObject_getOwnPropertySlot)(ctx, p, name, &slot))
        return false;
    *place = (JSPlace){ JSCell_structure(&p->cell), slot.cachedOffset, flagsOfAttributes(slot.attributes) };
    return true;
}
/// Not for the names that a class keeps elsewhere, `length` of a list: their place has no offset.
static JSValue *slotOfPlace(JSObject *p, JSPlace place)
{
    RELEASE_ASSERT(place.offset != invalidOffset && place.structure == JSCell_structure(&p->cell));
    return JSObject_locationForOffset(p, place.offset);
}
JSValue js_place_get(JSObject *p, JSPlace place) { return *slotOfPlace(p, place); }
void js_place_set(JSGlobalObject *ctx, JSObject *p, JSPlace place, JSValue owned)
{
    JSValue *slot = slotOfPlace(p, place);
    Structure_didReplaceProperty(ctx->rt, place.structure, place.offset);
    WriteBarrier_setSlotOwned(ctx->rt, slot, &p->cell, owned);
}
void js_place_get_accessor(JSObject *p, JSPlace place, JSObject **getter, JSObject **setter)
{
    const GetterSetter *pair = (const GetterSetter *)(const void *)JSValue_asCell(*slotOfPlace(p, place));
    *getter = GetterSetter_isGetterNull(pair) ? NULL : pair->getter;
    *setter = GetterSetter_isSetterNull(pair) ? NULL : pair->setter;
}
int js_add_own(JSGlobalObject *ctx, JSObject *p, JSAtom name, uint32_t attributes, JSValue owned)
{
    JSObject_putDirect(ctx->rt, p, name, owned, attributesOfPlaceFlags(attributes), NULL);
    Heap_unprotect(ctx->rt, owned);
    return 0;
}
int js_remove_own(JSGlobalObject *ctx, JSObject *p, JSAtom name)
{
    bool isGone = JSObject_deletePropertyOrdinary(ctx, p, name, NULL);
    return VM_fields(ctx->rt)->exception ? -1 : isGone;
}
int js_change_attributes(JSGlobalObject *ctx, JSObject *p, JSPlace place, uint32_t attributes)
{
    PropertyTableEntry entry;
    const PropertyTable *table = Structure_propertyTableForWalk(ctx->rt, place.structure);
    for (uint32_t cursor = 0; table && PropertyTable_next(table, &cursor, &entry);) {
        if (entry.offset != place.offset)
            continue;
        JSObject_putDirect(ctx->rt, p, entry.key, *slotOfPlace(p, place), attributesOfPlaceFlags(attributes), NULL);
        return 0;
    }
    abort();
}

/// The names in slots, all of them made. A function has its late ones as an ordinary object only behind js_find_own().
static const PropertyTable *tableOf(const JSObject *object)
{
    JSObject *p = (JSObject *)(uintptr_t)object;
    JSObject_reifyAllStaticProperties(realmOfObject(p), p);
    return Structure_propertyTableForWalk(vmOfObject(p), JSCell_structure(&p->cell));
}
uint32_t js_count_own(const JSObject *p)
{
    const PropertyTable *table = tableOf(p);
    return table ? PropertyTable_size(table) : 0;
}
bool js_next_own(const JSObject *p, uint32_t *cursor, JSAtom *name, JSPlace *place)
{
    PropertyTableEntry entry;
    const PropertyTable *table = tableOf(p);
    if (!table || !PropertyTable_next(table, cursor, &entry))
        return false;
    *name = entry.key;
    *place = (JSPlace){ JSCell_structure(&p->cell), entry.offset, flagsOfAttributes(entry.attributes) };
    return true;
}
JSOwnWalk js_own_walk(const JSObject *p)
{
    const PropertyTable *table = tableOf(p);
    return (JSOwnWalk){ p, JSCell_structure(&p->cell), table };
}
int js_own_walk_end(const JSOwnWalk *walk) { return walk->table ? (int)PropertyTable_end(walk->table) : 0; }
JSAtom js_own_walk_name(const JSOwnWalk *walk, int at) { return PropertyTable_entryAt(walk->table, (uint32_t)at).key; }
uint32_t js_own_walk_attributes(const JSOwnWalk *walk, int at) { return flagsOfAttributes(PropertyTable_entryAt(walk->table, (uint32_t)at).attributes); }
JSValue js_own_walk_value(const JSOwnWalk *walk, int at) { return *JSObject_locationForOffset((JSObject *)(uintptr_t)walk->object, PropertyTable_entryAt(walk->table, (uint32_t)at).offset); }
bool js_has_only_values(const JSObject *p) { return !Structure_hasAnyOfBitFieldFlags(JSCell_structure(&p->cell), Structure_hasAnyKindOfGetterSetterProperties); }
/// js_find_own() and the walks have made the static properties that they show; those of js_define_late() they leave as they are.
bool js_place_is_of_host(JSPlace place) { return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT; }
int js_place_fill_in(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace place) { return (void)place, JSObject_makeLateProperty(ctx, p, name) ? 0 : -1; }
int js_define_late(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSLateFunc *make, int flags) { return JSObject_putLate(ctx->rt, p, name, make, attributesOfPlaceFlags(flags & JS_PROP_C_W_E)), 0; }
bool js_is_late(const JSObject *p, JSAtom name)
{
    JSObject *o = (JSObject *)(uintptr_t)p;
    uint32_t attributes = 0;
    JSObject_getDirect(vmOfObject(p), o, name, &attributes);
    return attributes & CustomValue;
}
int JS_SetIgnoresAssignment(JSContext *ctx, JSValue obj, JSAtom prop)
{
    uint32_t attributes = 0;
    JSValue pair = JSObject_getDirect(ctx->rt, js_cell_object(obj), prop, &attributes);
    RELEASE_ASSERT(attributes & Accessor && GetterSetter_isSetterNull((GetterSetter *)JSValue_asCell(pair)));
    JSValue_asCell(pair)->flags |= TypeInfoPerCellBit;
    return 0;
}
bool js_ignores_assignment(JSContext *ctx, const JSObject *p, JSAtom name)
{
    uint32_t attributes = 0;
    JSValue pair = JSObject_getDirect(ctx->rt, (JSObject *)(uintptr_t)p, name, &attributes);
    return attributes & Accessor && GetterSetter_ignoresAssignment((GetterSetter *)JSValue_asCell(pair));
}

/// The structure is the one that an object gets which is given these names one after another, so that both meet in one cache.
Structure *js_structure_from_names(JSGlobalObject *ctx, JSObject *prototype, int classID, const JSAtom *names, const uint32_t *attributes, uint32_t count)
{
    VM *vm = ctx->rt;
    const ClassTableEntry *entry = ClassTable_entry(&vm->classes, (JSClassID)classID);
    RELEASE_ASSERT(entry);
    Structure *s = StructureCache_structureFor(vm, ctx, prototype, entry->typeInfo, entry->info, classID == JS_CLASS_ARRAY ? IsArray : 0, entry->typeInfo.type == FinalObjectType ? defaultInlineCapacity : 0, NULL);
    for (uint32_t i = 0; i < count; i++) {
        PropertyOffset offset;
        uint32_t a = attributesOfPlaceFlags(attributes[i]);
        Structure *next = Structure_addPropertyTransitionToExistingStructureConcurrently(s, names[i], a, &offset);
        s = next ? next : Structure_addPropertyTransition(vm, s, names[i], a, &offset, PutContext_PutById, NULL);
    }
    Heap_protectCell(vm, &s->cell);
    return s;
}
void js_structure_free(VM *vm, Structure *structure)
{
    if (structure)
        Heap_unprotectCell(vm, &structure->cell);
}
JSObject *js_new_with(JSGlobalObject *ctx, Structure *structure, int classID, const JSValue *owned, uint32_t count)
{
    RELEASE_ASSERT(count == numberOfSlotsForMaxOffset(Structure_maxOffset(structure), structure->inlineCapacity));
    JSValue made = JS_NewObjectFromShape(ctx, (JSShape *)(void *)structure, (JSClassID)classID, (JSProperty *)(uintptr_t)owned);
    return JS_IsException(made) ? NULL : (JSObject *)JSValue_asCell(made);
}
void js_new_with_late(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSValue owned)
{
    WriteBarrier_setSlotOwned(ctx->rt, JSObject_locationForOffset(p, offsetForPropertyNumber(index, JSCell_structure(&p->cell)->inlineCapacity)), &p->cell, owned);
}

_Static_assert(Ready_mappedArguments + 1 == numberOfReadyStructures, "JSReadyStructure");
Structure *js_ready_structure(JSGlobalObject *ctx, JSReadyStructure which) { return JSGlobalObject_intrinsics(ctx)->ready[which]; }
static void keepReady(JSGlobalObject *ctx, JSReadyStructure which, Structure *s)
{
    JSGlobalObject_intrinsics(ctx)->ready[which] = s;
    Heap_writeBarrier(ctx->rt, JSGlobalObject_cell(ctx), JSValue_fromCell(s));
}
/// `length` of a list and the names of `arguments` are no slots here (the lists, the scopes): their structures are the ones that the realm has for these births.
int js_ready_make(JSGlobalObject *ctx, JSReadyStructure which, JSValue prototype, int classID, const JSAtom *names, const uint32_t *attributes, uint32_t count)
{
    if (which == Ready_array || which == Ready_arguments || which == Ready_mappedArguments)
        count = 0;
    Structure *s = js_structure_from_names(ctx, (JSObject *)JSValue_asCell(prototype), classID, names, attributes, count);
    keepReady(ctx, which, s);
    js_structure_free(ctx->rt, s);
    return 0;
}
void js_ready_object_from(JSGlobalObject *ctx, const JSObject *sample) { keepReady(ctx, Ready_object, JSCell_structure(&sample->cell)); }

/// The function that runs is the owner; `value` stays with the caller.
void js_own_data_set(JSGlobalObject *ctx, JSValue *data, int index, JSValue value)
{
    WriteBarrier_setSlot(ctx->rt, &data[index], JSValue_asCell(VM_fields(ctx->rt)->topCallFrame->callee), value);
}
bool js_is_only_mine(const void *cell) { return (void)cell, false; }
JSAtom js_class_name(const VM *vm, int classID)
{ return VM_heldStaticName((VM *)(uintptr_t)vm, ClassTable_entry(&vm->classes, (JSClassID)classID)->info->className); }

void js_seen_begin(JSSeenObjects *seen)
{
    *seen = (JSSeenObjects){ 0 };
    Arena_begin(&seen->arena);
}
void js_seen_end(JSSeenObjects *seen) { Arena_end(&seen->arena); }
bool js_seen_add(JSSeenObjects *seen, const JSObject *p) { return HashSet_add(&seen->arena, &seen->map, (uintptr_t)p); }
bool js_seen_remove(JSSeenObjects *seen, const JSObject *p) { return HashSet_remove(&seen->map, (uintptr_t)p); }

/// The questions to the sets of the realm. `object` must not have the name itself, nor another prototype than the one that the set speaks of.
static bool isPlainHeir(const JSObject *p, const JSObject *prototype, JSAtom name)
{
    Structure *s = JSCell_structure(&p->cell);
    return js_proto_of(p) == prototype && (Structure_maxOffset(s) == invalidOffset || Structure_get(vmOfObject(p), s, name, NULL) == invalidOffset);
}
/// regExpPrimordialProperties, and nothing of its own beside lastIndex.
static bool isPlainRegExp(const JSObject *p, const RealmIntrinsics *in) { return p->cell.type == RegExpObjectType && js_proto_of(p) == in->regExpPrototype && Structure_maxOffset(JSCell_structure(&p->cell)) == invalidOffset; }
bool js_is_untouched(JSGlobalObject *ctx, const JSObject *p, JSUntouched what)
{
    const RealmIntrinsics *in = JSGlobalObject_intrinsics(ctx);
    const RealmWatchpointSets *sets = JSGlobalObject_watchpoints(ctx);
    if (!in->isComplete)
        return false;
#define HOLDS(name) (WatchpointSet_state(&sets->name##WatchpointSet) == IsWatched)
    switch (what) {
    case Untouched_arrayIteratorProtocol: return HOLDS(arrayIteratorProtocol);
    case Untouched_arrayPrototype: return HOLDS(arrayPrototypeChainIsSane) && js_proto_of(in->arrayPrototype) == in->objectPrototype;
    case Untouched_arraySpecies: return HOLDS(arraySpecies) && p->cell.type == ArrayType && isPlainHeir(p, in->arrayPrototype, JS_ATOM_constructor);
    case Untouched_promiseThen: return HOLDS(promiseThen) && (!p || (p->cell.type == JSPromiseType && isPlainHeir(p, in->promisePrototype, JS_ATOM_then)));
    case Untouched_promiseSpecies: return HOLDS(promiseSpecies) && (!p || (p->cell.type == JSPromiseType && isPlainHeir(p, in->promisePrototype, JS_ATOM_constructor)));
    case Untouched_promiseResolve: return HOLDS(promiseResolve);
    case Untouched_regExpPrimordialProperties: case Untouched_regExpReplace: case Untouched_regExpMatch: return HOLDS(regExpPrimordialProperties) && isPlainRegExp(p, in);
    case Untouched_regExpSplit: return HOLDS(regExpPrimordialProperties) && HOLDS(regExpSpecies) && isPlainRegExp(p, in);
    case numberOfUntouched: break;
    }
#undef HOLDS
    abort();
}
/// All sets begin together, in JSGlobalObject_finishCreation().
void js_begin_untouched(JSGlobalObject *ctx, JSUntouched what) { (void)ctx, (void)what; }

static JSObject *objectOrNull(JSValue v) { return js_is_object(v) ? (JSObject *)JSValue_asCell(v) : NULL; }
static JSObject *constructorOf(JSContext *ctx, JSObject *prototype)
{
    JSValue constructor = prototype ? JSObject_getDirect(ctx->rt, prototype, JS_ATOM_constructor, NULL) : ValueEmpty;
    return constructor == ValueEmpty ? NULL : objectOrNull(constructor);
}
static GetterSetter *speciesOf(JSContext *ctx, JSObject *constructor)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    return constructor && JSObject_getOwnPropertySlot(ctx, constructor, JS_ATOM_Symbol_species, &slot) && slot.attributes & Accessor ? (GetterSetter *)JSValue_asCell(slot.value) : NULL;
}
static JSObject *functionOf(JSContext *ctx, JSObject *owner, JSAtom name)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    return owner && JSObject_getOwnPropertySlot(ctx, owner, name, &slot) ? objectOrNull(slot.value) : NULL;
}
/// JSGlobalObject::init, its end: behind all JS_AddIntrinsic..., before the first script. A realm without all of the library stays without watchpoints, and every question about it is answered with no.
void JSGlobalObject_finishCreation(JSContext *ctx)
{
    RealmIntrinsics *in = JSGlobalObject_intrinsics(ctx);
    if (in->isComplete)
        return;
    static const struct { uint16_t classID, at; } rows[] = {
#define ROW(id, name) { JS_CLASS_##id, offsetof(RealmIntrinsics, name) }
        ROW(OBJECT, objectPrototype), ROW(ARRAY, arrayPrototype), ROW(ITERATOR, iteratorPrototype), ROW(ARRAY_ITERATOR, arrayIteratorPrototype), ROW(MAP, mapPrototype), ROW(MAP_ITERATOR, mapIteratorPrototype),
        ROW(SET, setPrototype), ROW(SET_ITERATOR, setIteratorPrototype), ROW(STRING, stringPrototype), ROW(STRING_ITERATOR, stringIteratorPrototype), ROW(NUMBER, numberPrototype),
        ROW(BOOLEAN, booleanPrototype), ROW(SYMBOL, symbolPrototype), ROW(BIG_INT, bigIntPrototype), ROW(PROMISE, promisePrototype), ROW(REGEXP, regExpPrototype),
#undef ROW
    };
    for (size_t i = 0; i < countof(rows); i++)
        *(JSObject **)(void *)((char *)in + rows[i].at) = objectOrNull(ctx->class_proto[rows[i].classID]);
    in->arrayConstructor = constructorOf(ctx, in->arrayPrototype);
    in->promiseConstructor = constructorOf(ctx, in->promisePrototype);
    in->regExpConstructor = constructorOf(ctx, in->regExpPrototype);
    in->arraySpeciesGetterSetter = speciesOf(ctx, in->arrayConstructor);
    in->promiseSpeciesGetterSetter = speciesOf(ctx, in->promiseConstructor);
    in->objectProtoToStringFunction = functionOf(ctx, in->objectPrototype, JS_ATOM_toString);
    in->objectProtoValueOfFunction = functionOf(ctx, in->objectPrototype, JS_ATOM_valueOf);
    in->objectConstructor = constructorOf(ctx, in->objectPrototype);
    in->numberProtoToStringFunction = functionOf(ctx, in->numberPrototype, JS_ATOM_toString);
    in->functionProtoHasInstanceSymbolFunction = functionOf(ctx, objectOrNull(ctx->function_proto), JS_ATOM_Symbol_hasInstance);
    JSGlobalObject_nullFunctions(ctx);
    Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
#define MISSING(name) || !in->name
    if (false FOR_EACH_REALM_INTRINSIC(MISSING))
        return;
#undef MISSING
    Structure *JSGlobalObject_proxyObjectStructure(JSGlobalObject *ctx), *JSGlobalObject_callableProxyObjectStructure(JSGlobalObject *ctx), *JSGlobalObject_functionWithFieldsStructure(JSGlobalObject *ctx), *JSGlobalObject_arrayIteratorStructure(JSGlobalObject *ctx), *JSGlobalObject_promiseStructure(JSGlobalObject *ctx);
    Structure *JSGlobalObject_stringIteratorStructure(JSGlobalObject *ctx), *JSGlobalObject_wrapForValidIteratorStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFromSyncIteratorStructure(JSGlobalObject *ctx);
    JSGlobalObject_promiseStructure(ctx);
    JSGlobalObject_functionWithFieldsStructure(ctx);
    JSGlobalObject_proxyObjectStructure(ctx);
    JSGlobalObject_callableProxyObjectStructure(ctx);
    JSGlobalObject_arrayIteratorStructure(ctx);
    JSGlobalObject_stringIteratorStructure(ctx);
    JSGlobalObject_wrapForValidIteratorStructure(ctx);
    JSGlobalObject_asyncFromSyncIteratorStructure(ctx);
    RealmIteration_initialize(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(ctx->function_proto));
    JSGlobalObject_installWatchpoints(ctx->rt, ctx);
    in->isComplete = true;
}

/// Asked by the lists in haveABadTime(): the other structures with elements. The matches of a regular expression join it with the listing of names.
void JSGlobalObject_makeSpecialArrayStructuresSlowPut(VM *vm, JSGlobalObject *ctx)
{
    if (JSGlobalObject_scopeStructures(ctx)->clonedArguments)
        RealmScopeStructures_haveABadTime(vm, ctx);
}

/// What structures remember for the library (StructureRareDataCaches.h).
JSValue js_special_property(JSContext *ctx, JSValue object, JSAtom name) { return js_own_of_c(ctx, JSObject_getSpecialProperty(ctx, js_cell_object(object), CachedSpecialPropertyKey_of(ctx->rt, name))); }
static JSValue textOrNothing(JSCell *text) { return text ? js_dup(JSValue_fromCell(text)) : ValueEmpty; }
JSValue js_ready_primitive(JSContext *ctx, JSValue object) { return textOrNothing(Structure_defaultToPrimitiveFastAndNonObservable(ctx->rt, JSCell_structure(JSValue_asCell(object)))); }
JSValue js_ready_object_text(JSContext *ctx, JSValue object)
{
    (void)ctx;
    JSValue text = Structure_cachedSpecialProperty(JSCell_structure(JSValue_asCell(object)), ToStringTag);
    return text == ValueEmpty ? text : js_dup(text);
}
JSValue js_object_text(JSContext *ctx, JSValue object, JSAtom otherwise)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.thisValue = object;
    JSObject *o = js_cell_object(object);
    JSObject_getPropertySlot(ctx, o, JS_ATOM_Symbol_toStringTag, &slot);
    JSValue tag = JS_HasException(ctx) ? ValueException : js_own_of_c(ctx, PropertySlot_getValue(ctx, &slot, JS_ATOM_Symbol_toStringTag, object));
    if (tag == ValueException)
        return tag;
    if (!js_is_string(tag)) {
        JS_FreeValue(ctx, tag);
        tag = JS_AtomToString(ctx, otherwise);
    }
    JSValue text = JS_ConcatString3(ctx, "[object ", tag, "]");
    if (text != ValueException)
        Structure_cacheSpecialProperty(ctx->rt, ctx, JSCell_structure(&o->cell), text, ToStringTag, &slot);
    return text;
}
static CachedPropertyNamesKind kindOfNames(int flags)
{
    return flags & JS_GPN_ENUM_ONLY ? EnumerableStrings : !(flags & JS_GPN_SYMBOL_MASK) ? Strings : flags & JS_GPN_STRING_MASK ? StringsAndSymbols : Symbols;
}
JSValue js_ready_names(JSContext *ctx, JSObject *p, int flags)
{
    JSCellButterfly *names = Structure_cachedPropertyNames(JSCell_structure(&p->cell), kindOfNames(flags));
    if (!names)
        return ValueEmpty;
    return js_dup(JSValue_fromCell(JSArray_createWithCellButterfly(ctx->rt, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | CopyOnWrite | ContiguousShape), names)));
}
void js_keep_names(JSContext *ctx, JSObject *p, int flags, JSValue list)
{
    const JSObject *a = js_cell_object(list);
    if (a->butterfly && (a->cell.indexingTypeAndMisc & IndexingShapeMask) == ContiguousShape)
        JSObject_noteOwnPropertyNames(ctx->rt, p, kindOfNames(flags), a->butterfly->contiguous, Butterfly_indexingHeader(a->butterfly)->publicLength);
}
