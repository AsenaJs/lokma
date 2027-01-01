/// WeakRef, and what the four weak classes have in common: their spaces, their passes at the end of a collection. After runtime/JSWeakObjectRef.cpp and VM.cpp (BSD, two and three clauses).
#include "WeakClasses.h"
#include "StringImpl.h"

bool canBeHeldWeakly(JSValue value)
{
    if (!JSValue_isCell(value))
        return false;
    const JSCell *cell = JSValue_asCell(value);
    return JSCell_isObject(cell) || (JSCell_isSymbol(cell) && !(((const Symbol *)(const void *)cell)->symbolImpl->hashAndFlags & StringImpl_flagIsRegistered));
}

JSWeakObjectRef *JSWeakObjectRef_create(VM *vm, Structure *s, JSCell *target)
{
    WeakClasses *w = VM_weakClasses(vm);
    JSWeakObjectRef *ref = LocalAllocator_allocate(vm, &w->weakObjectRefSpace.localAllocator, w->weakObjectRefSpace.localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    ref->object.butterfly = NULL;
    ref->lastAccessVersion = w->currentWeakRefVersion;
    ref->value = target;
    JSCell_initialize(&ref->object.cell, s);
    ensureStillAlive(target);
    return JSCell_finishCreation(vm, ref);
}
/// The barrier makes an old reference be visited again: only that visit holds the target.
JSCell *JSWeakObjectRef_deref(VM *vm, JSWeakObjectRef *ref)
{
    WeakClasses *w = VM_weakClasses(vm);
    if (ref->value && ref->lastAccessVersion != w->currentWeakRefVersion) {
        ref->lastAccessVersion = w->currentWeakRefVersion;
        Heap_writeBarrierOwner(vm, &ref->object.cell);
    }
    return ref->value;
}
void VM_finalizeSynchronousJSExecution(VM *vm) { VM_weakClasses(vm)->currentWeakRefVersion++; }

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void JSWeakObjectRef_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSWeakObjectRef *ref = (JSWeakObjectRef *)(void *)cell;
    JSObject_visitChildren(cell, v);
    if (ref->lastAccessVersion == VM_weakClasses(HeapCell_vm(cell))->currentWeakRefVersion)
        SlotVisitor_appendCell(v, ref->value);
}
static bool reconcile(void *vm, void *cell, uint8_t kind)
{
    JSWeakObjectRef *ref = cell;
    (void)vm, (void)kind;
    if (ref->value && !Heap_isMarked(ref->value))
        ref->value = NULL;
    return false;
}
static void reconcileAll(VM *vm, CollectionScope scope) { (void)scope, Subspace_forEachMarkedCell(&VM_weakClasses(vm)->weakObjectRefSpace.base, reconcile, vm); }

void JSWeakSet_reconcileAll(VM *vm, CollectionScope scope), JSWeakMap_reconcileAll(VM *vm, CollectionScope scope), JSFinalizationRegistry_reconcileAll(VM *vm, CollectionScope scope);
void JSFinalizationRegistry_cancelPendingWork(VM *vm, CollectionScope scope), JSFinalizationRegistry_visitScheduled(void *vm, SlotVisitor *v);

void WeakClasses_initialize(VM *vm)
{
    WeakClasses *w = VM_weakClasses(vm);
    MarkedSpace *space = Heap_objectSpace(vm);
    *w = (WeakClasses){ 0 };
    IsoSubspace_initialize(&w->weakMapSpace, space, "WeakMap", &JSWeakMap_heapCellType, sizeof(JSWeakMap), &space->defaultAllocator);
    IsoSubspace_initialize(&w->weakSetSpace, space, "WeakSet", &JSWeakSet_heapCellType, sizeof(JSWeakSet), &space->defaultAllocator);
    IsoSubspace_initialize(&w->weakObjectRefSpace, space, "WeakRef", &JSWeakObjectRef_heapCellType, sizeof(JSWeakObjectRef), &space->defaultAllocator);
    IsoSubspace_initialize(&w->finalizationRegistrySpace, space, "FinalizationRegistry", &JSFinalizationRegistry_heapCellType, sizeof(JSFinalizationRegistry), &space->defaultAllocator);
    Heap_addOutputConstraintSpace(VM_heap(vm), &w->weakMapSpace.base);
    Heap_addMarkingConstraint(vm, &(MarkingConstraint){ .abbreviatedName = "Dw", .name = "Deferred Work", .execute = JSFinalizationRegistry_visitScheduled, .opaque_ = vm, .volatility = GreyedByMarking });
    Heap_registerEndOfCollectionPass(End_cancelDeferredWork, JSFinalizationRegistry_cancelPendingWork);
    Heap_registerEndOfCollectionPass(End_weakSets, JSWeakSet_reconcileAll);
    Heap_registerEndOfCollectionPass(End_weakMaps, JSWeakMap_reconcileAll);
    Heap_registerEndOfCollectionPass(End_weakObjectRefs, reconcileAll);
    Heap_registerEndOfCollectionPass(End_finalizationRegistries, JSFinalizationRegistry_reconcileAll);
}
void WeakClasses_end(VM *vm)
{
    free(VM_weakClasses(vm)->scheduled);
    *VM_weakClasses(vm) = (WeakClasses){ 0 };
}
