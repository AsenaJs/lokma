/// The spaces of PropertyTable and StructureRareData, as VM.cpp (three-clause BSD) has one for each. A cell in the general space for destruction is a class of the host with its ClassInfo inside;
/// these two are not.
#include "StructureInternals.h"
#include "MarkedSpace.h"
#include "StructureRareDataCaches.h"

struct StructureSpaces { IsoSubspace propertyTables, rareData; };
static const HeapCellType propertyTableType = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = PropertyTable_destroy };
static const HeapCellType rareDataType = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = StructureRareData_destroy };

static struct StructureSpaces *spacesOf(VM *vm)
{
    VMStructures *structures = VM_structures(vm);
    if (structures->spaces)
        return structures->spaces;
    struct StructureSpaces *s = fastZeroedMalloc(sizeof *s);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&s->propertyTables, space, "PropertyTable", &propertyTableType, sizeof(PropertyTable), &space->defaultAllocator);
    IsoSubspace_initialize(&s->rareData, space, "StructureRareData", &rareDataType, sizeof(StructureRareData), &space->defaultAllocator);
    return structures->spaces = s;
}

static void *allocate(VM *vm, IsoSubspace *s) { return LocalAllocator_allocate(vm, &s->localAllocator, s->localAllocator.freeList.cellSize, AllocationFailureMode_Assert); }
void *VM_allocatePropertyTable(VM *vm) { return allocate(vm, &spacesOf(vm)->propertyTables); }
void *VM_allocateStructureRareData(VM *vm) { return allocate(vm, &spacesOf(vm)->rareData); }

typedef struct RareDataFunctor { VM *vm; void (*functor)(VM *vm, StructureRareData *r); } RareDataFunctor;
static bool callRareDataFunctor(void *opaque_, void *cell, uint8_t kind)
{
    const RareDataFunctor *f = opaque_;
    (void)kind;
    f->functor(f->vm, cell);
    return false;
}
void VMStructures_forEachMarkedRareData(VM *vm, void (*functor)(VM *vm, StructureRareData *r))
{
    if (VM_structures(vm)->spaces)
        Subspace_forEachMarkedCell(&VM_structures(vm)->spaces->rareData.base, callRareDataFunctor, &(RareDataFunctor){ vm, functor });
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
