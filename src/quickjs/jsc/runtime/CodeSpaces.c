/// See CodeSpaces.h. The end of a collection for executables is Heap::finalizeMarkedUnconditionalFinalizers over the spaces of executables, as our own description, has it.
#include "CodeSpaces.h"
#include "HeapInternals.h"
#include "JSCell.h"
#include "JSSegmentedVariableObject.h"
#include <stdlib.h>

#define FOR_EACH_CODE_SPACE(X) \
    X(FunctionExecutable, FunctionExecutable) X(ProgramExecutable, FunctionExecutable) X(EvalExecutable, FunctionExecutable) X(ModuleProgramExecutable, FunctionExecutable) \
    X(UnlinkedFunctionExecutable, UnlinkedFunctionExecutable) X(UnlinkedProgramCodeBlock, UnlinkedCodeBlock) X(UnlinkedEvalCodeBlock, UnlinkedCodeBlock) \
    X(UnlinkedModuleProgramCodeBlock, UnlinkedCodeBlock) X(UnlinkedFunctionCodeBlock, UnlinkedCodeBlock) X(CodeBlock, CodeBlock)
enum {
#define ONE(name, cell) Space_##name,
    FOR_EACH_CODE_SPACE(ONE)
#undef ONE
    numberOfCodeSpaces, numberOfExecutableSpaces = Space_ModuleProgramExecutable + 1
};
struct CodeSpaces { IsoSubspace spaces[numberOfCodeSpaces], globalLexicalEnvironments; Structure *structures[numberOfCodeSpaces]; };

static uint32_t spaceFor(JSType type)
{
    switch ((int)type) {
#define ONE(name, cell) case name##Type: return Space_##name;
    FOR_EACH_CODE_SPACE(ONE)
#undef ONE
    }
    __builtin_trap();
}

static bool reconcileExecutable(void *opaque, void *cell, uint8_t cellKind)
{
    (void)cellKind;
    FunctionExecutable_reconcileWeakReferencesAtGCEnd(opaque, cell);
    return false;
}
static void reconcileExecutables(VM *vm, CollectionScope scope)
{
    (void)scope;
    CodeSpaces *s = *VM_codeSpaces(vm);
    for (uint32_t i = 0; s && i < numberOfExecutableSpaces; i++)
        Subspace_forEachMarkedCell(&s->spaces[i].base, reconcileExecutable, vm);
}

static CodeSpaces *spacesOf(VM *vm)
{
    static atomic_flag isRegistered = ATOMIC_FLAG_INIT;
    CodeSpaces **at = VM_codeSpaces(vm);
    if (*at)
        return *at;
    CodeSpaces *s = calloc(1, sizeof *s);
    if (!s)
        crashBecauseMemoryIsExhausted("the spaces of code");
    MarkedSpace *space = Heap_objectSpace(vm);
#define ONE(name, cell) IsoSubspace_initialize(&s->spaces[Space_##name], space, #name, &name##_heapCellType, sizeof(cell), &space->defaultAllocator);
    FOR_EACH_CODE_SPACE(ONE)
#undef ONE
    IsoSubspace_initialize(&s->globalLexicalEnvironments, space, "JSGlobalLexicalEnvironment", &JSGlobalLexicalEnvironment_heapCellType, sizeof(JSGlobalLexicalEnvironment), &space->defaultAllocator);
    for (uint32_t i = 0; i < numberOfExecutableSpaces; i++)
        Heap_addOutputConstraintSpace(VM_heap(vm), &s->spaces[i].base);
    *at = s;
    CodeLife_initialize(vm);
    if (!atomic_flag_test_and_set(&isRegistered))
        Heap_registerEndOfCollectionPass(End_executables, reconcileExecutables);
#define ONE(name, cell) s->structures[Space_##name] = Structure_create(vm, NULL, ValueNull, name##_typeInfo, &name##_info, 0, 0);
    FOR_EACH_CODE_SPACE(ONE)
#undef ONE
    return s;
}

static void *allocate(VM *vm, IsoSubspace *s) { return LocalAllocator_allocate(vm, &s->localAllocator, s->localAllocator.freeList.cellSize, AllocationFailureMode_Assert); }
void *VM_allocateCellFor(VM *vm, const Structure *structure) { return allocate(vm, &spacesOf(vm)->spaces[spaceFor(Structure_type(structure))]); }
JSGlobalLexicalEnvironment *VM_allocateGlobalLexicalEnvironment(VM *vm) { return allocate(vm, &spacesOf(vm)->globalLexicalEnvironments); }

Structure *VM_structureForCellType(VM *vm, JSType type) { return spacesOf(vm)->structures[spaceFor(type)]; }

IsoSubspace *CodeSpaces_codeBlocks(VM *vm) { return &spacesOf(vm)->spaces[Space_CodeBlock]; }
void CodeSpaces_visit(VM *vm, SlotVisitor *v)
{
    const CodeSpaces *s = *VM_codeSpaces(vm);
    for (uint32_t i = 0; s && i < numberOfCodeSpaces; i++) {
        if (s->structures[i])
            SlotVisitor_appendCell(v, s->structures[i]);
    }
}
void CodeSpaces_end(VM *vm)
{
    CodeLife_destroy(vm);
    free(*VM_codeSpaces(vm));
    *VM_codeSpaces(vm) = NULL;
}

typedef struct EachCodeBlock { void (*each)(void *opaque, CodeBlock *code); void *opaque; } EachCodeBlock;
static bool callEach(void *opaque, void *cell, uint8_t cellKind)
{
    if (cellKind == HeapCell_JSCell && ((const JSCell *)cell)->type == CodeBlockType)
        ((EachCodeBlock *)opaque)->each(((EachCodeBlock *)opaque)->opaque, cell);
    return false;
}
void VM_forEachCodeBlock(VM *vm, void (*each)(void *opaque, CodeBlock *code), void *opaque_)
{
    MarkedSpace_forEachLiveCell(Heap_objectSpace(vm), callEach, &(EachCodeBlock){ each, opaque_ });
}
