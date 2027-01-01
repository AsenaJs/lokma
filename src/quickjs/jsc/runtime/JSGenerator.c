/// See JSGenerator.h (after runtime/JSGenerator, JSAsyncGenerator, JSAsyncFunctionGenerator and JSInternalFieldObjectImpl.h, two-clause BSD; InternalFunction.* is LGPL and was not read).
#include "ScopeInternals.h"
#include "JSGenerator.h"
#include "JSBoundFunction.h"

void JSInternalFieldObjectWithFrameSlots_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)cell;
    uint32_t fields = JSGenerator_numberOfFieldsOf(cell), slots = (uint32_t)__atomic_load_n(&o->internalFields[fields], __ATOMIC_RELAXED);
    JSObject_visitChildren(cell, v);
    for (uint32_t i = 0; i < fields + 1 + slots; i++) {
        if (i != fields)
            SlotVisitor_append(v, __atomic_load_n(&o->internalFields[i], __ATOMIC_RELAXED));
    }
}
static JSObject *create(VM *vm, Structure *structure, const JSValue *initialValues, uint32_t fields, uint32_t slots)
{
    JSInternalFieldObject *o = Cell_allocate(vm, sizeof *o + (fields + 1 + (size_t)slots) * sizeof(JSValue));
    Cell_initialize(&o->object.cell, structure);
    o->object.butterfly = NULL;
    memcpy(o->internalFields, initialValues, fields * sizeof(JSValue));
    o->internalFields[fields] = slots;
    for (uint32_t i = 0; i < slots; i++)
        o->internalFields[fields + 1 + i] = ValueUndefined;
    ensureStillAlive(structure);
    return JSCell_finishCreation(vm, &o->object);
}
JSObject *JSGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots)
{
    const JSValue values[JSGenerator_numberOfInternalFields] = { JSValue_fromInt32(JSGenerator_Init), ValueUndefined, ValueUndefined };
    return create(vm, structure, values, JSGenerator_numberOfInternalFields, numberOfFrameSlots);
}
JSObject *JSAsyncFunctionGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots)
{
    const JSValue values[JSAsyncFunctionGenerator_numberOfInternalFields] = { JSValue_fromInt32(JSGenerator_Init), ValueUndefined, ValueUndefined, ValueUndefined };
    return create(vm, structure, values, JSAsyncFunctionGenerator_numberOfInternalFields, numberOfFrameSlots);
}
JSObject *JSAsyncGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots)
{
    const JSValue values[JSAsyncGenerator_numberOfInternalFields] = {
        JSValue_fromInt32(JSGenerator_Init), ValueUndefined, ValueUndefined, ValueNull, ValueUndefined, JSValue_fromInt32(JSAsyncGenerator_EmptyMode), ValueUndefined, ValueUndefined, ValueUndefined,
    };
    return create(vm, structure, values, JSAsyncGenerator_numberOfInternalFields, numberOfFrameSlots);
}
Structure *JSGlobalObject_generatorStructure(JSGlobalObject *ctx) { return JSGlobalObject_scopeStructures(ctx)->generator; }
Structure *JSGlobalObject_asyncGeneratorStructure(JSGlobalObject *ctx) { return JSGlobalObject_scopeStructures(ctx)->asyncGenerator; }
Structure *JSGlobalObject_asyncFunctionGeneratorStructure(JSGlobalObject *ctx) { return JSGlobalObject_scopeStructures(ctx)->asyncFunctionGenerator; }

static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= FirstObjectType; }
Structure *InternalFunction_createSubclassStructure(JSGlobalObject *ctx, JSObject *newTarget, Structure *base)
{
    VM *vm = VM_ofCell(newTarget);
    JSGlobalObject *baseRealm = base->realm;
    JSFunction *f = newTarget->cell.type == JSFunctionType ? (JSFunction *)newTarget : NULL;
    if (f && JSFunction_hasLazyPrototype(f)) {
        FunctionRareData *r = JSFunction_rareData(f);
        Structure *known = r && r->internalFunctionAllocationProfile.structureID ? StructureID_decode(r->internalFunctionAllocationProfile.structureID) : NULL;
        if (known && known->classInfo == base->classInfo && known->realm == baseRealm && known->typeInfoBlob == base->typeInfoBlob && known->inlineCapacity == base->inlineCapacity)
            return known;
        if (!JSFunction_reifyLazyProperty(ctx, f, ScopeAtom_prototype))
            return NULL;
        JSValue prototype = JSObject_getDirect(vm, newTarget, ScopeAtom_prototype, NULL);
        return isObject(prototype) ? FunctionRareData_internalFunctionAllocationStructure(vm, baseRealm, JSFunction_ensureRareData(vm, f), (JSObject *)JSValue_asCell(prototype), base) : base;
    }
    JSValue prototype = JSValue_get(ctx, JSValue_fromCell(newTarget), ScopeAtom_prototype, JSValue_fromCell(newTarget), NULL);
    if (prototype == ValueException)
        return NULL;
    if (!isObject(prototype) || base->prototype == prototype)
        return base;
    return StructureCache_emptyStructureForPrototypeFromBaseStructure(baseRealm, (JSObject *)JSValue_asCell(prototype), base, true);
}
JSGlobalObject *getFunctionRealm(JSGlobalObject *ctx, JSObject *object)
{
    while (true) {
        if (JSBoundFunction_is(&object->cell))
            object = ((JSBoundFunction *)object)->targetFunction;
        else if (object->cell.type == ProxyObjectType) {
            const ProxyObject *proxy = (const ProxyObject *)object;
            if (proxy->internalFields[ProxyObject_Handler] == ValueNull) {
                throwTypeErrorWithText(ctx, "Cannot get function realm from revoked Proxy");
                return NULL;
            }
            object = (JSObject *)JSValue_asCell(proxy->internalFields[ProxyObject_Target]);
        } else {
            JSGlobalObject *realm = JSCell_structure(&object->cell)->realm;
            return realm ? realm : ctx;
        }
    }
}
