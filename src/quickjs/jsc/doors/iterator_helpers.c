/// Iterator.from, Iterator.concat and the helpers of Iterator.prototype: where library/iterator.c has their state. In the unit of the engine. After runtime/JSIteratorHelper.cpp and
/// JSWrapForValidIterator.cpp (two-clause BSD). The steps of the helpers are generators of builtins/ in JavaScriptCore and C here, so the struct of the C steps stands in the place of the frame of the
/// generator: a block of the heap without a head that belongs to the object alone. JSIteratorHelper_Generator and _UnderlyingIterator stay undefined.
#include "states.h"
#include "JSInternalFieldObject.h"
#include "RealmPromises.h"
#include "StructureCache.h"

typedef struct JSIteratorHelper { JSObject object; JSValue internalFields[JSIteratorHelper_numberOfInternalFields]; void *state; } JSIteratorHelper;
_Static_assert(sizeof(JSIteratorHelper) == sizeof(JSObject) + 3 * sizeof(JSValue), "classes.def has this size");

JSValue js_new_with_state(JSContext *ctx, int class_id, size_t size, void **state)
{
    VM *vm = ctx->rt;
    if (class_id == JS_CLASS_ITERATOR_WRAP) {
        RELEASE_ASSERT(size == JSWrapForValidIterator_numberOfInternalFields * sizeof(JSValue));
        JSInternalFieldObject *o = JSInternalFieldObject_create(vm, JSGlobalObject_wrapForValidIteratorStructure(ctx), JSWrapForValidIterator_numberOfInternalFields, (JSValue[]){ JS_UNDEFINED, JS_UNDEFINED });
        *state = o->internalFields;
        return js_dup(JSValue_fromCell(o));
    }
    RELEASE_ASSERT(class_id == JS_CLASS_ITERATOR_HELPER || class_id == JS_CLASS_ITERATOR_CONCAT);
    const ClassTableEntry *entry = ClassTable_entry(&vm->classes, (JSClassID)class_id);
    Structure *s = StructureCache_structureFor(vm, ctx, (JSObject *)(void *)JSValue_asCell(ctx->class_proto[class_id]), entry->typeInfo, entry->info, 0, 0, NULL);
    void *memory = Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
    if (!memory)
        return JS_ThrowOutOfMemory(ctx);
    memset(memory, 0, size);
    JSIteratorHelper *o = Heap_allocate(vm, sizeof *o, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    *o = (JSIteratorHelper){ .internalFields = { JS_UNDEFINED, JS_UNDEFINED }, .state = memory };
    JSCell_initialize(&o->object.cell, s);
    ensureStillAlive(memory);
    JSCell_finishCreation(vm, o);
    *state = memory;
    return js_dup(JSValue_fromCell(o));
}
void js_state_ready(JSValueConst object, void *state)
{
    (void)state;
    Heap_writeBarrierOwner(MarkedBlock_blockFor(JSCell_structure(JSValue_asCell(object)))->vm, JSValue_asCell(object));
}
void *js_state_of(JSContext *ctx, JSValueConst object, int class_id)
{
    if (!js_is_object(object) || js_class_of(JS_VALUE_GET_OBJ(object)) != class_id) {
        JS_ThrowTypeErrorInvalidClass(ctx, class_id);
        return NULL;
    }
    if (class_id == JS_CLASS_ITERATOR_WRAP)
        return ((JSInternalFieldObject *)(void *)JSValue_asCell(object))->internalFields;
    return ((JSIteratorHelper *)(void *)JSValue_asCell(object))->state;
}
int js_state_reserve(JSContext *ctx, JSObject *owner, WriteBarrier **row, int *size, int count)
{
    if (count <= *size)
        return 0;
    const size_t room = (size_t)max_int(count, *size + *size / 2 + 4);
    WriteBarrier *more = Heap_allocate(ctx->rt, room * sizeof *more, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
    if (!more) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    for (size_t i = 0; i < room; i++)
        WriteBarrier_initialize(&more[i], i < (size_t)*size ? WriteBarrier_get(&(*row)[i]) : ValueEmpty);
    __atomic_store_n(row, more, __ATOMIC_RELEASE);
    *size = (int)room;
    Heap_writeBarrierOwner(ctx->rt, &owner->cell);
    return 0;
}
void js_state_move(WriteBarrier *to, const WriteBarrier *from, size_t count) { gcSafeMemmove(to, from, count * sizeof *to); }
void js_state_forget(JSContext *ctx, WriteBarrier **row) { (void)ctx, __atomic_store_n(row, NULL, __ATOMIC_RELEASE); }

static void iterator_helpers_visitRow(const WriteBarrier *row, uint32_t from, uint32_t to, SlotVisitor *v)
{
    for (uint32_t i = from; i < to; i++)
        SlotVisitor_append(v, WriteBarrier_get(&row[i]));
}
void JSIteratorHelper_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSIteratorHelperData *it = ((JSIteratorHelper *)(void *)cell)->state;
    JSObject_visitChildren(cell, v);
    SlotVisitor_markAuxiliary(v, it);
    SlotVisitor_append(v, WriteBarrier_get(&it->obj));
    SlotVisitor_append(v, WriteBarrier_get(&it->next));
    SlotVisitor_append(v, WriteBarrier_get(&it->func));
    SlotVisitor_append(v, WriteBarrier_get(&it->inner));
    const int count = __atomic_load_n(&it->buf_count, __ATOMIC_RELAXED);
    WriteBarrier *row = __atomic_load_n(&it->buf, __ATOMIC_ACQUIRE);
    if (row) {
        SlotVisitor_markAuxiliary(v, row);
        iterator_helpers_visitRow(row, 0, (uint32_t)count, v);
    }
}
void JSIteratorConcat_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSIteratorConcatData *it = ((JSIteratorHelper *)(void *)cell)->state;
    JSObject_visitChildren(cell, v);
    SlotVisitor_markAuxiliary(v, it);
    SlotVisitor_append(v, WriteBarrier_get(&it->iter));
    SlotVisitor_append(v, WriteBarrier_get(&it->next));
    iterator_helpers_visitRow(it->values, it->index, it->count, v);
}
