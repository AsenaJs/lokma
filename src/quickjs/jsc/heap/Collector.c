/// One collection from its beginning to its end, with the program standing still: the constraints of the engine, the fixpoint, the passes of "The end". Written from our own description.
#include "HeapInternals.h"
#include <string.h>

static void visitConservativeRoots(void *opaque, SlotVisitor *v)
{
    Heap *h = opaque;
    ConservativeRoots *r = &h->conservativeRoots;
    if (!v->verifier) {
        if (h->hasScannedConservativeRoots)
            return;
        h->hasScannedConservativeRoots = true;
        r->size = 0;
        if (h->stackOrigin)
            ConservativeRoots_addCurrentThread(r, h->stackOrigin == endOfThreadStack ? Thread_stackOrigin() : h->stackOrigin, h->wordHook, h->wordHookOpaque);
        for (ScratchEntry *e = h->scratchBuffers; e; e = e->next)
            if (e->buffer.activeLength)
                ConservativeRoots_add(r, e->buffer.values, (char *)e->buffer.values + e->buffer.activeLength, NULL, NULL);
    }
    for (size_t i = 0; i < r->size; i++)
        SlotVisitor_appendJSCellOrAuxiliary(v, r->roots[i]);
}
static void visitSmallRoots(void *opaque, SlotVisitor *v) { Heap_visitSmallRoots(opaque, v); }
static void visitStrongHandles(void *opaque, SlotVisitor *v) { StrongSet_visit(&((Heap *)opaque)->strongSet, v); }
static void forEachWeakSet(Heap *h, CollectionScope scope, void (*f)(WeakSet *set, SlotVisitor *v), SlotVisitor *v)
{
    ListNode *lists[2] = { &h->objectSpace.newActiveWeakSets, &h->objectSpace.activeWeakSets };
    for (uint32_t i = 0; i < (scope == CollectionScope_Full ? 2 : 1); i++)
        for (ListNode *node = lists[i]->next; node != lists[i]; node = node->next)
            f((WeakSet *)node, v);
}
static void visitWeakSets(void *opaque, SlotVisitor *v) { forEachWeakSet(opaque, v->scope, WeakSet_visit, v); }
static void reapSet(WeakSet *set, SlotVisitor *v) { (void)v, WeakSet_reap(set); }
static bool visitOutputConstraintsOf(void *opaque, void *cell, uint8_t kind)
{
    (void)kind;
    if (SlotVisitor_isMarked(opaque, cell))
        JSCell_classInfo(cell)->methodTable.visitOutputConstraints(cell, opaque);
    return false;
}
static void visitOutputConstraints(void *opaque, SlotVisitor *v)
{
    Heap *h = opaque;
    for (uint32_t i = 0; i < h->outputConstraintSpaceCount; i++)
        Subspace_forEachMarkedCell(h->outputConstraintSpaces[i], visitOutputConstraintsOf, v);
}
static void mergeMarkStacks(void *opaque, SlotVisitor *v)
{
    if (!v->verifier)
        MarkStack_transferTo(&((Heap *)opaque)->mutatorMarkStack, &v->mutatorStack);
}
void Heap_addEngineConstraints(Heap *h)
{
    const MarkingConstraint all[] = {
        { .abbreviatedName = "Cs", .name = "Conservative Scan", .execute = visitConservativeRoots, .volatility = GreyedByExecution, .concurrency = ConstraintConcurrency_Sequential },
        { .abbreviatedName = "Msr", .name = "Misc Small Roots", .execute = visitSmallRoots, .volatility = GreyedByExecution, .concurrency = ConstraintConcurrency_Concurrent },
        { .abbreviatedName = "Sh", .name = "Strong Handles", .execute = visitStrongHandles, .volatility = GreyedByExecution, .concurrency = ConstraintConcurrency_Concurrent },
        { .abbreviatedName = "Ws", .name = "Weak Sets", .execute = visitWeakSets, .volatility = GreyedByMarking, .concurrency = ConstraintConcurrency_Concurrent },
        { .abbreviatedName = "O", .name = "Output", .execute = visitOutputConstraints, .volatility = GreyedByMarking, .concurrency = ConstraintConcurrency_Concurrent },
        { .abbreviatedName = "Mm", .name = "Merge Mark Stacks", .execute = mergeMarkStacks, .volatility = GreyedByExecution, .concurrency = ConstraintConcurrency_Concurrent },
    };
    for (uint32_t i = 0; i < sizeof all / sizeof *all; i++) {
        MarkingConstraint c = all[i];
        c.opaque_ = h;
        MarkingConstraintSet_add(&h->constraints, &c);
    }
}

static void runFixpoint(Heap *h)
{
    SlotVisitor *v = &h->visitor;
    MarkingConstraintSet_didStartMarking(&h->constraints);
    for (;;) {
        bool converged = MarkingConstraintSet_executeConvergence(&h->constraints, v);
        if (converged && SlotVisitor_isEmpty(v) && !h->mutatorMarkStack.size)
            return;
        SlotVisitor_drainInParallel(v);
    }
}

/// verifyGC: a second mark from the same roots over the whole heap, also behind old cells, with a list of its own. What it reaches and the first did not is an edge without a barrier, or a constraint
/// that was asked too seldom.
static void verify(Heap *h)
{
    AddressMap seen = { 0 };
    ConcurrentPtrHashSet opaqueRoots = { 0 };
    SlotVisitor v = { .heap = h, .opaqueRoots = &opaqueRoots, .verifier = &seen, .scope = CollectionScope_Full, .markingVersion = h->visitor.markingVersion };
    size_t before;
    do {
        before = v.visitCount;
        MarkingConstraintSet_executeAllSynchronously(&h->constraints, &v);
        SlotVisitor_drain(&v);
    } while (v.visitCount != before);
    for (uint32_t i = 0; i < seen.capacity; i++)
        if (seen.table[i].key && !Heap_isMarked((void *)seen.table[i].key)) {
            fprintf(stderr, "heap: verifyGC: %p is reached, but not marked\n", (void *)seen.table[i].key);
            Heap_crash(__FILE__, __LINE__, "verifyGC");
        }
    AddressMap_clear(&seen);
    ConcurrentPtrHashSet_clear(&opaqueRoots);
    MarkStack_clear(&v.collectorStack);
}
static bool verifyMarkedCell(void *opaque, void *cell, uint8_t kind)
{
    (void)opaque;
    if (isJSCellKind(kind) && Heap_isMarked(cell) && (HeapCell_isZapped(cell) || ((JSCell *)cell)->cellState != PossiblyBlack))
        Heap_crash(__FILE__, __LINE__, "verifyHeap: a marked cell is destroyed or was never visited");
    return false;
}

/// For a program without compilers: JITWorklist.c supplies both when linked.
__attribute__((weak)) void JITWorklist_suspendAllThreads(void);
__attribute__((weak)) void JITWorklist_resumeAllThreads(void);
void Heap_suspendCompilerThreads(Heap *h)
{
    if (JITWorklist_suspendAllThreads)
        JITWorklist_suspendAllThreads();
    __atomic_store_n(&h->worldIsStopped, true, __ATOMIC_RELEASE);
}
void Heap_resumeCompilerThreads(Heap *h)
{
    __atomic_store_n(&h->worldIsStopped, false, __ATOMIC_RELEASE);
    if (JITWorklist_resumeAllThreads)
        JITWorklist_resumeAllThreads();
}

static Lock endPassesLock;
static EndPassFunction *_Atomic endPasses[numberOfEndPasses][mostFunctionsOfAPass];
/// For all runtimes of the process; the same function a second time changes nothing.
void Heap_registerEndOfCollectionPass(EndOfCollectionPass pass, void (*run)(VM *vm, CollectionScope scope))
{
    Lock_lock(&endPassesLock);
    uint32_t i = 0;
    while (i < mostFunctionsOfAPass && endPasses[pass][i] && endPasses[pass][i] != run)
        i++;
    RELEASE_ASSERT(i < mostFunctionsOfAPass);
    endPasses[pass][i] = run;
    Lock_unlock(&endPassesLock);
}
static void runPass(Heap *h, EndOfCollectionPass pass, CollectionScope scope)
{
    EndPassFunction *run;
    for (uint32_t i = 0; i < mostFunctionsOfAPass && (run = endPasses[pass][i]); i++)
        run(h->vm, scope);
}
/// The passes that are the collector's own run here; all others were registered.
void Heap_finalizeUnconditionally(VM *vm, CollectionScope scope)
{
    Heap *h = VM_heap(vm);
    for (EndOfCollectionPass pass = 0; pass < numberOfEndPasses; pass++) {
        if (pass == End_reapWeakHandles)
            forEachWeakSet(h, scope, reapSet, NULL);
        else if (pass == End_reconcileWeakGCHashTables) {
            for (WeakGCHashTable *table = h->weakGCHashTables, *next; table; table = next) {
                next = table->next;
                table->reconcile(vm, table);
            }
        } else if (pass == End_snapshotUnswept)
            MarkedSpace_snapshotUnswept(&h->objectSpace);
        else if (pass == End_prepareForAllocation)
            MarkedSpace_prepareForAllocation(&h->objectSpace);
        else if (pass == End_updateAllocationLimits)
            Heap_updateAllocationLimits(h, scope);
        runPass(h, pass, scope);
    }
}

static bool scribbleDeadCell(void *opaque, void *cell, uint8_t kind)
{
    (void)opaque, (void)kind;
    for (size_t i = 2; i < HeapCell_cellSize(cell) / 8; i++)
        ((uint64_t *)cell)[i] = UINT64_C(0xbadbeef0badbeef0);
    return false;
}
static void sweepSynchronously(Heap *h)
{
    if (!h->wantsSweep)
        return;
    MarkedSpace_sweepBlocks(&h->objectSpace);
    MarkedSpace_shrink(&h->objectSpace);
    h->wantsSweep = false;
}

static void collect(Heap *h, CollectionScope scope, bool sweepNow)
{
    MarkedSpace *space = &h->objectSpace;
    SlotVisitor *v = &h->visitor;
    RELEASE_ASSERT(!h->isCollecting && !space->isSweeping && !space->isIterating && !h->isShuttingDown);
    Heap_suspendCompilerThreads(h);
    h->isCollecting = true;
    h->didDeferGCWork = false;
    h->hasScannedConservativeRoots = false;

    MarkedSpace_stopAllocating(space);
    MarkedSpace_prepareForConservativeScan(space, scope);
    if (scope == CollectionScope_Full) {
        ConcurrentPtrHashSet_clear(&h->opaqueRoots);
        MarkStack_clear(&h->mutatorMarkStack);
        h->totalBytesVisited = h->extraMemorySize = 0;
    }
    MarkedSpace_beginMarking(space, scope);
    SlotVisitor_didStartMarking(v, scope, space->markingVersion);
    ParallelMarkers_begin(h);
    runFixpoint(h);
    ParallelMarkers_end(h);
    ConcurrentPtrHashSet_deleteOldTables(&h->opaqueRoots);
    if (Options.verifyGC)
        verify(h);
    if (Options.verifyHeap)
        MarkedSpace_forEachLiveCell(space, verifyMarkedCell, h);
    h->totalBytesVisited += v->bytesMarked;
    SlotVisitor_reset(v);
    h->conservativeRoots.size = 0;
    h->hasScannedConservativeRoots = false;
    MarkedSpace_endMarking(space);
    *(scope == CollectionScope_Full ? &h->fullCollections : &h->edenCollections) += 1;

    Heap_finalizeUnconditionally(h->vm, scope);
    h->wantsSweep = true;
#ifdef HEAP_POISON
    Poison_destroyDead(space, false);
#endif
    MarkedSpace_sweepPreciseAllocations(space);
    if (sweepNow || Options.sweepSynchronously || Options.useZombieMode)
        sweepSynchronously(h);
#ifdef HEAP_POISON
    if (Options.useZombieMode && !Poison_seed) {
#else
    if (Options.useZombieMode) {
#endif
        MarkedSpace_willStartIterating(space);
        MarkedSpace_forEachDeadCell(space, scribbleDeadCell, h);
        MarkedSpace_didFinishIterating(space);
    }
    h->isCollecting = false;
    Heap_resumeCompilerThreads(h);
}
void Heap_collect(Heap *h, CollectionScope scope) { collect(h, scope, false); }
void Heap_collectAndSweep(Heap *h, CollectionScope scope) { collect(h, scope, true); }
bool Heap_worldIsStopped(VM *vm) { return __atomic_load_n(&VM_heap(vm)->worldIsStopped, __ATOMIC_ACQUIRE); }
void Heap_collectNow(VM *vm, CollectionScope scope)
{
    Heap *h = VM_heap(vm);
    if (Heap_isDeferred(vm)) {
        if (!h->isShuttingDown) {
            h->didDeferGCWork = true;
            h->deferredCollectNow = true;
            if (scope == CollectionScope_Full)
                h->deferredFullCollection = true;
        }
        return;
    }
    if (h->deferredFullCollection)
        scope = CollectionScope_Full;
    h->deferredCollectNow = false;
    h->deferredFullCollection = false;
    Heap_collectAndSweep(h, scope);
}
