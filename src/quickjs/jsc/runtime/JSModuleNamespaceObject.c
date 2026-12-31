/// See JSModuleNamespaceObject.h (after runtime/JSModuleNamespaceObject.{h,cpp} and JSModuleEnvironment.{h,cpp}, two-clause and three-clause BSD).
#include "JSGlobalObject.h"
#include "JSModuleNamespaceObject.h"
#include "ScopeInternals.h"
#include "SymbolTable.h"
#include "PropertyMethods.h"
#include "Interpreter.h"
#include "Births.h"
#include "ExceptionHelpers.h"

extern const ClassInfo JSModuleRecord_info, JSModuleNamespaceObject_info;
extern const TypeInfo JSModuleRecord_typeInfo, JSModuleNamespaceObject_typeInfo;
void JSModuleRecord_destroy(VM *vm, JSCell *cell), JSModuleNamespaceObject_destroy(VM *vm, JSCell *cell);

struct ModuleSpaces { IsoSubspace records, namespaces; };
static HeapCellType recordType = { NeedsDestruction, HeapCell_JSCell, NULL, false }, namespaceType = { NeedsDestruction, HeapCell_JSCell, NULL, false };

static ModuleSpaces *spacesOf(VM *vm, size_t recordSize)
{
    if (vm->moduleSpaces)
        return vm->moduleSpaces;
    ModuleSpaces *s = zeroedMalloc(sizeof *s);
    MarkedSpace *space = Heap_objectSpace(vm);
    recordType.destroy = JSModuleRecord_destroy;
    namespaceType.destroy = JSModuleNamespaceObject_destroy;
    IsoSubspace_initialize(&s->records, space, "JSModuleRecord", &recordType, recordSize, &space->defaultAllocator);
    IsoSubspace_initialize(&s->namespaces, space, "JSModuleNamespaceObject", &namespaceType, sizeof(JSModuleNamespaceObject), &space->defaultAllocator);
    return vm->moduleSpaces = s;
}
void ModuleSpaces_end(VM *vm)
{
    free(vm->moduleSpaces);
    vm->moduleSpaces = NULL;
}
static bool countRecord(void *opaque, void *cell, uint8_t cellKind) { (void)cell, (void)cellKind; ++*(size_t *)opaque; return false; }
size_t ModuleSpaces_markedRecords(VM *vm)
{
    size_t count = 0;
    if (vm->moduleSpaces)
        Subspace_forEachMarkedCell(&vm->moduleSpaces->records.base, countRecord, &count);
    return count;
}
static Structure *structureOf(JSGlobalObject *ctx, Structure **place, const ClassInfo *info, TypeInfo type)
{
    if (!*place) {
        Structure *s = Structure_create(ctx->rt, ctx, ValueNull, type, info, 0, 0);
        *place = s;
        Heap_writeBarrierOwner(ctx->rt, &ctx->object.cell);
    }
    return *place;
}
JSCell *ModuleSpaces_allocateRecord(JSGlobalObject *ctx, size_t size)
{
    Structure *s = structureOf(ctx, &ctx->moduleRecordStructure, &JSModuleRecord_info, JSModuleRecord_typeInfo);
    LocalAllocator *a = &spacesOf(ctx->rt, size)->records.localAllocator;
    JSCell *cell = LocalAllocator_allocate(ctx->rt, a, a->freeList.cellSize, AllocationFailureMode_Assert);
    memset((void *)cell, 0, size);
    Cell_initialize(cell, s);
    return cell;
}

static size_t bytesOf(const ModuleExportMap *m) { return sizeof *m + m->count * sizeof *m->entries + (m->mask + 1) * sizeof *m->places; }
JSModuleNamespaceObject *JSModuleNamespaceObject_create(JSGlobalObject *ctx, JSCell *moduleRecord, ModuleExport *entries, uint32_t count, bool isDeferred)
{
    VM *vm = ctx->rt;
    ModuleExportMap *map = zeroedMalloc(sizeof *map);
    uint32_t room = 4;
    while (room < 2 * count)
        room *= 2;
    *map = (ModuleExportMap){ count, room - 1, entries, zeroedMalloc(room * sizeof *map->places) };
    for (uint32_t i = 0; i < count; i++) {
        uint32_t at = entries[i].name * 0x9e3779b1u >> 7 & map->mask;
        while (map->places[at])
            at = (at + 1) & map->mask;
        map->places[at] = i + 1;
    }
    Structure *s = structureOf(ctx, &ctx->moduleNamespaceStructure, &JSModuleNamespaceObject_info, JSModuleNamespaceObject_typeInfo);
    LocalAllocator *a = &vm->moduleSpaces->namespaces.localAllocator;
    JSModuleNamespaceObject *o = LocalAllocator_allocate(vm, a, a->freeList.cellSize, AllocationFailureMode_Assert);
    memset((void *)o, 0, sizeof *o);
    o->exports = map;
    o->moduleRecord = moduleRecord;
    o->isDeferred = isDeferred;
    InlineWatchpointSet_init(&o->bindingsWatchpointSet, IsWatched);
    Cell_initialize(&o->object.cell, s);
    Heap_reportExtraMemoryAllocated(vm, &o->object.cell, bytesOf(map));
    return JSCell_finishCreation(vm, o);
}
ModuleExport *JSModuleNamespaceObject_find(const JSModuleNamespaceObject *o, JSAtom name)
{
    const ModuleExportMap *m = o->exports;
    for (uint32_t at = name * 0x9e3779b1u >> 7 & m->mask; m->places[at]; at = (at + 1) & m->mask) {
        if (m->entries[m->places[at] - 1].name == name)
            return &m->entries[m->places[at] - 1];
    }
    return NULL;
}
void JSModuleNamespaceObject_rebind(JSGlobalObject *ctx, JSModuleNamespaceObject *o, JSAtom name, JSModuleEnvironment *environment, uint32_t scopeOffset)
{
    static const FireDetail moved = { "An export leads to another variable", NULL, false, NULL };
    ModuleExport *e = JSModuleNamespaceObject_find(o, name);
    RELEASE_ASSERT(e);
    JSCell_lock(&o->object.cell);
    e->environment = environment;
    e->scopeOffset = scopeOffset;
    e->module = NULL;
    JSCell_unlock(&o->object.cell);
    Heap_writeBarrierOwner(ctx->rt, &o->object.cell);
    InlineWatchpointSet_invalidate(ctx->rt, &o->bindingsWatchpointSet, &moved);
}
bool JSModuleNamespaceObject_resolve(JSModuleNamespaceObject *o, JSAtom name, JSModuleEnvironment **environment, uint32_t *scopeOffset)
{
    const ModuleExport *e = o->isDeferred ? NULL : JSModuleNamespaceObject_find(o, name);
    if (!e || !e->environment)
        return false;
    *environment = e->environment;
    *scopeOffset = e->scopeOffset;
    return true;
}
void JSModuleNamespaceObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSModuleNamespaceObject *o = (JSModuleNamespaceObject *)(void *)cell;
    JSObject_visitChildren(cell, v);
    SlotVisitor_appendCell(v, o->moduleRecord);
    JSCell_lock(cell);
    for (uint32_t i = 0; i < o->exports->count; i++) {
        const ModuleExport *e = &o->exports->entries[i];
        if (e->environment)
            SlotVisitor_appendCell(v, e->environment);
        if (e->module)
            SlotVisitor_appendCell(v, e->module);
    }
    JSCell_unlock(cell);
    SlotVisitor_reportExtraMemoryVisited(v, bytesOf(o->exports));
}
void JSModuleNamespaceObject_destroy(VM *vm, JSCell *cell)
{
    JSModuleNamespaceObject *o = (JSModuleNamespaceObject *)(void *)cell;
    for (uint32_t i = 0; i < o->exports->count; i++)
        JS_FreeAtomRT(vm, o->exports->entries[i].name);
    free(o->exports->entries);
    free(o->exports->places);
    free(o->exports);
    InlineWatchpointSet_destroy(&o->bindingsWatchpointSet);
}

JSModuleEnvironment *JSModuleEnvironment_createLate(JSGlobalObject *ctx, JSCell *moduleRecord, JSAtom name, JSValue value, bool isLive)
{
    VM *vm = ctx->rt;
    SymbolTable *t = SymbolTable_create(vm, SymbolTable_LexicalScope, false);
    if (!t || !SymbolTable_set(t, name, VarKind_Scope, SymbolTable_takeNextScopeOffset(t), isLive ? SymbolTableEntry_DontEnum : 0))
        crashBecauseMemoryIsExhausted("an export");
    JSModuleEnvironment *e = JSModuleEnvironment_create(vm, ctx, JSGlobalObject_globalScope(ctx), t, value, moduleRecord);
    SymbolTable_release(vm, t);
    return e;
}
bool JSModuleEnvironment_isLive(const JSModuleEnvironment *e)
{
    const SymbolTable *t = e->environment.symbolTable;
    return t->size == 1 && t->entries[0].attributes & SymbolTableEntry_DontEnum;
}
JSValue JSModuleEnvironment_read(JSGlobalObject *ctx, JSModuleEnvironment *e, uint32_t scopeOffset)
{
    JSValue value = *JSLexicalEnvironment_variableAt(&e->environment, scopeOffset);
    if (!JSModuleEnvironment_isLive(e))
        return value;
    value = JSC_call(ctx, value, ValueUndefined, 0, NULL);
    if (value != ValueException)
        Heap_unprotect(ctx->rt, value);
    return value;
}
void JSModuleEnvironment_write(VM *vm, JSModuleEnvironment *e, uint32_t scopeOffset, JSValue value)
{
    static const FireDetail write = { "A variable of a module was replaced", NULL, false, NULL };
    SymbolTable *t = e->environment.symbolTable;
    WriteBarrier_setSlot(vm, JSLexicalEnvironment_variableAt(&e->environment, scopeOffset), &e->environment.scope.object.cell, value);
    for (uint32_t i = 0; i < t->size; i++) {
        if (t->entries[i].varKind == VarKind_Scope && t->entries[i].offset == scopeOffset && t->entries[i].watchpointSet)
            InlineWatchpointSet_invalidate(vm, t->entries[i].watchpointSet, &write);
    }
}

static JSModuleNamespaceObject *namespaceOf(JSObject *o) { return (JSModuleNamespaceObject *)(void *)o; }
static bool isSymbol(JSGlobalObject *ctx, JSAtom name) { return JSAtom_isSymbol(ctx->rt, name); }
/// The object with the exports. A deferred one runs its module for any name but a symbol and `then`. NULL with an exception.
static JSModuleNamespaceObject *evaluated(JSGlobalObject *ctx, JSModuleNamespaceObject *o) { return o->isDeferred ? JSModuleRecord_evaluatedNamespace(ctx, o->moduleRecord) : o; }
static bool isLikeSymbol(JSGlobalObject *ctx, const JSModuleNamespaceObject *o, JSAtom name) { return isSymbol(ctx, name) || (o->isDeferred && name == ScopeAtom_then); }
static bool isESModuleMarker(JSGlobalObject *ctx, JSAtom name)
{
    JSAtom marker = VM_atomForStaticName(ctx->rt, "__esModule");
    JS_FreeAtom(ctx, marker);
    return name == marker;
}
static bool hasException(JSGlobalObject *ctx) { return VM_fields(ctx->rt)->exception; }

static bool readExport(JSGlobalObject *ctx, JSObject *self, const ModuleExport *e, PropertySlot *slot)
{
    JSValue value;
    if (e->module) {
        JSModuleNamespaceObject *o = JSModuleRecord_namespace(ctx, e->module);
        if (!o)
            return false;
        value = JSValue_fromCell(o);
    } else {
        value = slot->internalMethodType == InternalMethodType_HasProperty ? ValueUndefined : JSModuleEnvironment_read(ctx, e->environment, e->scopeOffset);
        if (value == ValueException)
            return false;
        if (value == ValueEmpty) {
            if (slot->internalMethodType != InternalMethodType_VMInquiry)
                return throwTDZErrorForAtom(ctx, e->name), false;
            value = ValueUndefined;
        }
    }
    PropertySlot_setSlot(slot, self, DontDelete, value, invalidOffset);
    PropertySlot_disableCaching(slot);
    if (e->environment && !JSModuleEnvironment_isLive(e->environment)) {
        slot->moduleEnvironment = &e->environment->environment.scope.object.cell;
        slot->moduleScopeOffset = e->scopeOffset;
    }
    return true;
}
static bool getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    if (isLikeSymbol(ctx, namespaceOf(o), name)) {
        bool found = JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
        PropertySlot_disableCaching(slot);
        return found;
    }
    PropertySlot_disableCaching(slot);
    slot->isTaintedByOpaqueObject = true;
    JSModuleNamespaceObject *from = evaluated(ctx, namespaceOf(o));
    if (!from)
        return false;
    const ModuleExport *e = JSModuleNamespaceObject_find(from, name);
    if (e)
        return readExport(ctx, o, e, slot);
    bool isGet = slot->internalMethodType == InternalMethodType_Get;
    if ((!isGet && slot->internalMethodType != InternalMethodType_HasProperty) || !isESModuleMarker(ctx, name) || (isGet && !from->hasESModuleMarker))
        return false;
    PropertySlot_setSlot(slot, o, DontEnum | DontDelete, ValueTrue, invalidOffset);
    PropertySlot_disableCaching(slot);
    return true;
}
static JSAtom atomOf(JSGlobalObject *ctx, uint32_t index) { return JS_NewAtomUInt32(ctx, index); }
static bool getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    JSAtom name = atomOf(ctx, index);
    bool found = getOwnPropertySlot(ctx, o, name, slot);
    JS_FreeAtom(ctx, name);
    return found;
}
static PropertyRefusal put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    (void)slot;
    if (receiver == JSValue_fromCell(o) && isESModuleMarker(ctx, name) && !JSModuleNamespaceObject_find(namespaceOf(o), name)) {
        namespaceOf(o)->hasESModuleMarker = JS_ToBool(ctx, value) > 0;
        return PropertyRefusal_None;
    }
    return PropertyRefusal_ReadOnly;
}
static PropertyRefusal putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    (void)ctx, (void)o, (void)index, (void)value, (void)receiver, (void)isStrictMode;
    return PropertyRefusal_ReadOnly;
}
static PropertyRefusal define(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    if (isLikeSymbol(ctx, namespaceOf(o), name))
        return JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    bool found = getOwnPropertySlot(ctx, o, name, &slot);
    if (hasException(ctx))
        return PropertyRefusal_Threw;
    if (!found)
        return PropertyRefusal_NotExtensible;
    if (d->present & (Descriptor_hasGet | Descriptor_hasSet))
        return PropertyRefusal_ChangeAccessMechanism;
    if (d->present & Descriptor_hasConfigurable && !(d->attributes & DontDelete))
        return PropertyRefusal_ChangeConfigurable;
    if (d->present & Descriptor_hasEnumerable && d->attributes & DontEnum)
        return PropertyRefusal_ChangeEnumerable;
    if (d->present & Descriptor_hasWritable && d->attributes & ReadOnly)
        return PropertyRefusal_ChangeWritable;
    return d->present & Descriptor_hasValue && !JS_IsSameValue(ctx, d->value, slot.value) ? PropertyRefusal_ChangeReadOnlyValue : PropertyRefusal_None;
}
static PropertyRefusal defineByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    JSAtom name = atomOf(ctx, index);
    PropertyRefusal refusal = define(ctx, o, name, d);
    JS_FreeAtom(ctx, name);
    return refusal;
}
static bool deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    if (isLikeSymbol(ctx, namespaceOf(o), name))
        return JSObject_deletePropertyOrdinary(ctx, o, name, slot);
    JSModuleNamespaceObject *from = evaluated(ctx, namespaceOf(o));
    return from && !JSModuleNamespaceObject_find(from, name);
}
static bool deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    DeletePropertySlot slot = { 0 };
    JSAtom name = atomOf(ctx, index);
    bool isGone = deleteProperty(ctx, o, name, &slot);
    JS_FreeAtom(ctx, name);
    return isGone;
}
static bool getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    JSModuleNamespaceObject *from = evaluated(ctx, namespaceOf(o));
    if (!from)
        return false;
    for (uint32_t i = 0; i < from->exports->count; i++) {
        const ModuleExport *e = &from->exports->entries[i];
        bool isDead = e->environment && *JSLexicalEnvironment_variableAt(&e->environment->environment, e->scopeOffset) == ValueEmpty;
        names->name(names->opaque, e->name, isDead ? OwnPropertyNames_attributesUnknown : DontDelete);
    }
    return JSObject_getOwnPropertyNamesOrdinary(ctx, o, names);
}
const PropertyMethods JSModuleNamespaceObject_propertyMethods = {
    .getOwnPropertySlot = getOwnPropertySlot, .getOwnPropertySlotByIndex = getOwnPropertySlotByIndex, .put = put, .putByIndex = putByIndex, .defineOwnProperty = define,
    .defineOwnIndexedProperty = defineByIndex, .deleteProperty = deleteProperty, .deletePropertyByIndex = deletePropertyByIndex, .getOwnPropertyNames = getOwnPropertyNames,
};
