/// The spaces of PropertyTable and StructureRareData, as VM.cpp (three-clause BSD) has one for each. A cell in the general space for destruction is a class of the host with its ClassInfo inside;
/// these two are not.
#include "StructureInternals.h"
#include "MarkedSpace.h"
#include "StructureRareDataCaches.h"

enum { StructureSpaces_propertyTableLockCount = 64 };
struct StructureSpaces { IsoSubspace propertyTables, rareData; Lock rareDataAllocLock; Lock propertyTableLocks[StructureSpaces_propertyTableLockCount]; };
static const HeapCellType StructureSpaces_propertyTableType = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = PropertyTable_destroy };
static const HeapCellType StructureSpaces_rareDataType = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = StructureRareData_destroy };

static struct StructureSpaces *StructureSpaces_spacesOf(VM *vm)
{
    VMStructures *structures = VM_structures(vm);
    struct StructureSpaces *existing = __atomic_load_n(&structures->spaces, __ATOMIC_ACQUIRE);
    if (existing)
        return existing;
    struct StructureSpaces *s = fastZeroedMalloc(sizeof *s);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&s->propertyTables, space, "PropertyTable", &StructureSpaces_propertyTableType, sizeof(PropertyTable), &space->defaultAllocator);
    IsoSubspace_initialize(&s->rareData, space, "StructureRareData", &StructureSpaces_rareDataType, sizeof(StructureRareData), &space->defaultAllocator);
    __atomic_store_n(&structures->spaces, s, __ATOMIC_RELEASE);
    return s;
}

void VMStructures_initializeSpaces(VM *vm) { (void)StructureSpaces_spacesOf(vm); }

Lock *VM_propertyTableMetadataLock(VM *vm, const PropertyTable *t)
{
    return &StructureSpaces_spacesOf(vm)->propertyTableLocks[((uintptr_t)t >> 6) & (StructureSpaces_propertyTableLockCount - 1)];
}

static void *StructureSpaces_allocate(VM *vm, IsoSubspace *s) { return LocalAllocator_allocate(vm, &s->localAllocator, s->localAllocator.freeList.cellSize, AllocationFailureMode_Assert); }
void *VM_allocatePropertyTable(VM *vm) { return StructureSpaces_allocate(vm, &StructureSpaces_spacesOf(vm)->propertyTables); }
void *VM_allocateStructureRareData(VM *vm)
{
    struct StructureSpaces *spaces = StructureSpaces_spacesOf(vm);
    Lock_lock(&spaces->rareDataAllocLock);
    void *cell = StructureSpaces_allocate(vm, &spaces->rareData);
    Lock_unlock(&spaces->rareDataAllocLock);
    return cell;
}

typedef struct StructureSpaces_RareDataFunctor { VM *vm; void (*functor)(VM *vm, StructureRareData *r); } StructureSpaces_RareDataFunctor;
static bool StructureSpaces_callRareDataFunctor(void *opaque_, void *cell, uint8_t kind)
{
    const StructureSpaces_RareDataFunctor *f = opaque_;
    (void)kind;
    f->functor(f->vm, cell);
    return false;
}
void VMStructures_forEachMarkedRareData(VM *vm, void (*functor)(VM *vm, StructureRareData *r))
{
    struct StructureSpaces *spaces = __atomic_load_n(&VM_structures(vm)->spaces, __ATOMIC_ACQUIRE);
    if (spaces)
        Subspace_forEachMarkedCell(&spaces->rareData.base, StructureSpaces_callRareDataFunctor, &(StructureSpaces_RareDataFunctor){ vm, functor });
}

void VMStructures_visit(VM *vm, SlotVisitor *v)
{
    const VMStructures *s = VM_structures(vm);
    if (s->structureStructure)
        SlotVisitor_appendCell(v, s->structureStructure);
    if (s->propertyTableStructure)
        SlotVisitor_appendCell(v, s->propertyTableStructure);
    if (s->structureRareDataStructure)
        SlotVisitor_appendCell(v, s->structureRareDataStructure);
    if (s->structureChainStructure)
        SlotVisitor_appendCell(v, s->structureChainStructure);
    if (s->getterSetterStructure)
        SlotVisitor_appendCell(v, s->getterSetterStructure);
    if (s->customGetterSetterStructure)
        SlotVisitor_appendCell(v, s->customGetterSetterStructure);
}

void VMStructures_end(VM *vm)
{
    VMStructures *s = VM_structures(vm);
    free(s->spaces);
    *s = (VMStructures){ 0 };
}
