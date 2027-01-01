/// GetterSetter: the pair of an accessor, a cell that a slot holds. Written from our own description. runtime/GetterSetter.cpp (LGPL) was not opened.
#include "JSObjectProperties.h"
#include "StructureInternals.h"
#include "JSCell.h"
#include "frame.h"

void GetterSetter_visitChildren(JSCell *cell, SlotVisitor *v);
/// The frames, Interpreter.h. The result is protected.
JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args);

GetterSetter *GetterSetter_create(VM *vm, JSGlobalObject *ctx, JSValue getter, JSValue setter)
{
    const RealmNullFunctions *none = JSValue_isCell(getter) && JSValue_isCell(setter) ? NULL : JSGlobalObject_nullFunctions(ctx);
    VMStructures *structures = VM_structures(vm);
    if (!structures->getterSetterStructure)
        structures->getterSetterStructure = Structure_create(vm, NULL, ValueNull, GetterSetter_typeInfo, &GetterSetter_info, 0, 0);
    GetterSetter *pair = Heap_allocate(vm, sizeof *pair, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    pair->getter = JSValue_isCell(getter) ? (JSObject *)JSValue_asCell(getter) : &none->getter->object;
    pair->setter = JSValue_isCell(setter) ? (JSObject *)JSValue_asCell(setter) : &none->setter->object;
    JSCell_initialize(&pair->cell, structures->getterSetterStructure);
    return JSCell_finishCreation(vm, pair);
}
void GetterSetter_visitChildren(JSCell *cell, SlotVisitor *v)
{
    GetterSetter *pair = (GetterSetter *)(void *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    SlotVisitor_appendCell(v, pair->getter);
    SlotVisitor_appendCell(v, pair->setter);
}

JSValue GetterSetter_callGetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue)
{
    JSValue result = JSC_call(ctx, JSValue_fromCell(pair->getter), thisValue, 0, NULL);
    Heap_unprotect(MarkedBlock_blockFor(pair)->vm, result);
    return result;
}
bool GetterSetter_callSetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue, JSValue value)
{
    VM *vm = MarkedBlock_blockFor(pair)->vm;
    JSValue result = JSC_call(ctx, JSValue_fromCell(pair->setter), thisValue, 1, &value);
    Heap_unprotect(vm, result);
    return !VM_fields(vm)->exception;
}
