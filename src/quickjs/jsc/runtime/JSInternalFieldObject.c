/// Objects with internal fields: births, marks, steps. After runtime/JSInternalFieldObjectImplInlines.h, JSArrayIterator.cpp, ArrayIteratorPrototype.cpp, JSStringIterator.cpp,
/// StringIteratorPrototype.cpp, JSMapIterator.h, JSWrapForValidIterator.cpp, JSRegExpStringIterator.cpp, JSIteratorHelper.cpp, JSAsyncFromSyncIterator.cpp (two-clause BSD).
#include "JSInternalFieldObject.h"
#include "frame.h"

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void JSInternalFieldObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)(void *)cell;
    JSObject_visitChildren(cell, v);
    for (uint32_t i = 0, n = JSInternalFieldObject_numberOfFields(cell); i < n; i++)
        SlotVisitor_append(v, JSInternalFieldObject_get(o, i));
}
static void *allocate(VM *vm, Structure *s, size_t size)
{
    JSCell *cell = Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __builtin_memset(cell, 0, size);
    __builtin_memcpy(cell, &head, sizeof head);
    return cell;
}
JSInternalFieldObject *JSInternalFieldObject_create(VM *vm, Structure *structure, uint32_t count, const JSValue *fields)
{
    size_t size = sizeof(JSObject) + count * sizeof(JSValue);
    if (Structure_type(structure) == JSIteratorHelperType)
        size += sizeof(void *);
    JSInternalFieldObject *o = allocate(vm, structure, size);
    __builtin_memcpy(o->internalFields, fields, count * sizeof(JSValue));
    return JSCell_finishCreation(vm, o);
}
#define CREATE(...) &JSInternalFieldObject_create(vm, structure, sizeof((JSValue[]){ __VA_ARGS__ }) / sizeof(JSValue), (JSValue[]){ __VA_ARGS__ })->object
JSObject *JSWrapperObject_create(VM *vm, Structure *structure, JSValue value) { return CREATE(value); }
JSObject *JSArrayIterator_create(VM *vm, Structure *structure, JSObject *iterated, IterationKind kind) { return CREATE(JSValue_fromInt32(0), JSValue_fromCell(iterated), JSValue_fromInt32(kind)); }
JSObject *JSStringIterator_create(VM *vm, Structure *structure, JSString *iterated) { return CREATE(JSValue_fromInt32(0), JSValue_fromCell(iterated)); }
JSObject *JSMapIterator_create(VM *vm, Structure *structure, JSObject *map, JSValue storage, IterationKind kind) { return CREATE(JSValue_fromInt32(0), JSValue_fromCell(map), storage, JSValue_fromInt32(kind)); }
JSObject *JSSetIterator_create(VM *vm, Structure *structure, JSObject *set, JSValue storage, IterationKind kind) { return CREATE(JSValue_fromInt32(0), JSValue_fromCell(set), storage, JSValue_fromInt32(kind)); }
JSObject *JSRegExpStringIterator_create(VM *vm, Structure *structure, JSObject *regExp, JSString *string, bool global, bool fullUnicode)
{
    return CREATE(JSValue_fromCell(regExp), JSValue_fromCell(string), JSValue_fromInt32((global ? JSRegExpStringIterator_Global : 0) | (fullUnicode ? JSRegExpStringIterator_FullUnicode : 0)));
}
JSObject *JSWrapForValidIterator_create(VM *vm, Structure *structure, JSObject *iterator, JSValue nextMethod) { return CREATE(JSValue_fromCell(iterator), nextMethod); }
JSObject *JSIteratorHelper_create(VM *vm, Structure *structure, JSObject *generator, JSValue underlyingIterator) { return CREATE(JSValue_fromCell(generator), underlyingIterator); }

enum { upperShift = 48 };
static JSCell *lower(uint64_t word) { return (JSCell *)(uintptr_t)(word & ((UINT64_C(1) << upperShift) - 1)); }
JSAsyncFromSyncIterator *JSAsyncFromSyncIterator_create(VM *vm, Structure *structure, JSObject *syncIterator, JSValue nextMethod, uint16_t mode)
{
    JSAsyncFromSyncIterator *o = allocate(vm, structure, sizeof *o);
    o->syncIteratorAndMode = (uint64_t)(uintptr_t)syncIterator | (uint64_t)mode << upperShift;
    o->nextMethod = nextMethod;
    o->cachedResult = ValueEmpty;
    return JSCell_finishCreation(vm, o);
}
void JSAsyncFromSyncIterator_setTarget(VM *vm, JSAsyncFromSyncIterator *o, JSCell *target, bool closeOnRejection)
{
    __atomic_store_n(&o->targetAndCloseOnRejection, (uint64_t)(uintptr_t)target | (uint64_t)closeOnRejection << upperShift, __ATOMIC_RELEASE);
    if (target)
        Heap_writeBarrierOwner(vm, &o->object.cell);
}
void JSAsyncFromSyncIterator_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSAsyncFromSyncIterator *o = (JSAsyncFromSyncIterator *)(void *)cell;
    JSObject_visitChildren(cell, v);
    JSCell *iterator = lower(o->syncIteratorAndMode), *target = lower(__atomic_load_n(&o->targetAndCloseOnRejection, __ATOMIC_ACQUIRE));
    if (iterator)
        SlotVisitor_appendCell(v, iterator);
    if (target)
        SlotVisitor_appendCell(v, target);
    SlotVisitor_append(v, o->nextMethod);
    SlotVisitor_append(v, o->cachedResult);
}

bool JSArrayIterator_step(VM *vm, JSObject *iterator, uint64_t length, uint64_t *index)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)(void *)iterator;
    JSValue at = JSInternalFieldObject_get(o, JSArrayIterator_Index);
    int64_t now = JSValue_isInt32(at) ? JSValue_asInt32(at) : (int64_t)JSValue_asDouble(at);
    if (now < 0 || (uint64_t)now >= length) {
        JSInternalFieldObject_put(vm, o, JSArrayIterator_Index, JSValue_fromInt32(-1));
        return false;
    }
    *index = (uint64_t)now;
    JSInternalFieldObject_put(vm, o, JSArrayIterator_Index, now < INT32_MAX ? JSValue_fromInt32((int32_t)now + 1) : JSValue_fromDouble((double)now + 1));
    return true;
}
bool JSStringIterator_step(VM *vm, JSObject *iterator, uint32_t length, uint16_t (*unitAt)(JSString *s, uint32_t index), uint32_t *first, uint32_t *units)
{
    JSInternalFieldObject *o = (JSInternalFieldObject *)(void *)iterator;
    JSString *s = (JSString *)(void *)JSValue_asCell(JSInternalFieldObject_get(o, JSStringIterator_IteratedString));
    int32_t now = JSValue_asInt32(JSInternalFieldObject_get(o, JSStringIterator_Index));
    if (now < 0 || (uint32_t)now >= length) {
        JSInternalFieldObject_put(vm, o, JSStringIterator_Index, JSValue_fromInt32(-1));
        return false;
    }
    *first = (uint32_t)now;
    *units = (unitAt(s, *first) & 0xfc00) == 0xd800 && *first + 1 < length && (unitAt(s, *first + 1) & 0xfc00) == 0xdc00 ? 2 : 1;
    JSInternalFieldObject_put(vm, o, JSStringIterator_Index, JSValue_fromInt32(now + (int32_t)*units));
    return true;
}
