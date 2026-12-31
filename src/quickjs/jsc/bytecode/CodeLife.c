#include "CodeLife.h"

typedef struct CodeLifeStorage {
    CodeLife life;
    void (*nextWord)(void *, uintptr_t);
    void *nextWordOpaque;
} CodeLifeStorage;

static void codeLifeFoundWord(void *opaque, uintptr_t word)
{
    CodeLifeStorage *storage = opaque;
    JITStubRoutineSet_mark(&storage->life.stubRoutines, word);
    if (storage->nextWord)
        storage->nextWord(storage->nextWordOpaque, word);
}

static void codeLifeFoundCell(void *opaque, JSCell *cell)
{
    VM *vm = opaque;
    CodeLife *life = *VM_codeLife(vm);
    CodeBlockSet_mark(vm, cell);
    if (life->nextFoundCell)
        life->nextFoundCell(life->nextOpaque, cell);
}

static void codeLifeTraceStubs(void *opaque, SlotVisitor *visitor)
{
    CodeLife *life = opaque;
    JITStubRoutineSet_traceMarkedStubRoutines(&life->stubRoutines, visitor);
}

static void codeLifeDeleteStubs(VM *vm, CollectionScope scope)
{
    (void)scope;
    if (*VM_codeLife(vm))
        JITStubRoutineSet_deleteUnmarkedJettisonedStubRoutines(vm);
}

void CodeLife_initialize(VM *vm)
{
    CodeLife **slot = VM_codeLife(vm);
    if (*slot)
        return;
    Heap *heap = VM_heap(vm);
    CodeLifeStorage *storage = calloc(1, sizeof *storage);
    if (!storage)
        crashBecauseMemoryIsExhausted("code lifetime storage");
    CodeLife *life = &storage->life;
    storage->nextWord = heap->wordHook;
    storage->nextWordOpaque = heap->wordHookOpaque;
    life->nextFoundCell = heap->conservativeRoots.foundCell;
    life->nextOpaque = heap->conservativeRoots.opaque;
    life->constraint = (MarkingConstraint){
        .abbreviatedName = "Jsr",
        .name = "JIT stub roots",
        .execute = codeLifeTraceStubs,
        .opaque_ = life,
        .volatility = GreyedByExecution,
        .concurrency = ConstraintConcurrency_Sequential,
    };
    Heap_addMarkingConstraint(vm, &life->constraint);
    Heap_registerEndOfCollectionPass(End_deleteUnmarkedCode, codeLifeDeleteStubs);
    *slot = life;
    heap->wordHook = codeLifeFoundWord;
    heap->wordHookOpaque = storage;
    heap->conservativeRoots.foundCell = codeLifeFoundCell;
    heap->conservativeRoots.opaque = vm;
}

void CodeLife_destroy(VM *vm)
{
    CodeLife **slot = VM_codeLife(vm);
    CodeLife *life = *slot;
    if (!life)
        return;
    JITStubRoutineSet_destroy(vm, &life->stubRoutines);
    free(life->codeBlocks.data);
    free(life->currentlyExecuting.data);
    free(life->visited.data);
    *slot = NULL;
    free(life);
}
