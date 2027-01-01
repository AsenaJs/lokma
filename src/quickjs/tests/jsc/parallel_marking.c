#include "HeapInternals.h"

enum { roots = 8192, cells = roots * 2 };
typedef struct MarkingTestCell {
    JSCell head;
    JSCell *child, *shared;
    unsigned index;
} MarkingTestCell;

static Heap *markingTestHeap;
static MarkingTestCell *markingTestCells[cells];
static _Atomic unsigned markingTestVisits[cells];
static _Atomic bool markingTestHelperVisited;
static Condition markingTestStarted;

Heap *VM_heap(VM *vm) { return *(Heap **)vm; }

static void markingTestVisit(JSCell *cell, SlotVisitor *v)
{
    MarkingTestCell *node = (MarkingTestCell *)cell;
    if (!v->verifier) {
        atomic_fetch_add(&markingTestVisits[node->index], 1);
        ParallelMarkers *m = &v->heap->markers;
        if (!node->index)
            RELEASE_ASSERT(HelperThreadPool_statistics().classes[HelperThreadClass_GC].demand == m->visitorCount);
        if (m->visitorCount && !atomic_load(&markingTestHelperVisited)) {
            Lock_lock(&m->markingMutex);
            if (v != &v->heap->visitor) {
                atomic_store(&markingTestHelperVisited, true);
                Condition_notifyOne(&markingTestStarted);
            } else if ((m->sharedCollectorMarkStack.size || m->numberOfActiveParallelMarkers) && HelperThreadPool_hasThread()) {
                while (!atomic_load(&markingTestHelperVisited))
                    RELEASE_ASSERT(Condition_waitFor(&markingTestStarted, &m->markingMutex, 5));
            }
            Lock_unlock(&m->markingMutex);
        }
    }
    SlotVisitor_appendCell(v, node->child);
    SlotVisitor_appendCell(v, node->shared);
    SlotVisitor_addOpaqueRoot(v, &markingTestCells[node->index % roots]);
    SlotVisitor_reportExtraMemoryVisited(v, 3);
}

const ClassInfo *JSCell_classInfo(const JSCell *cell)
{
    static const ClassInfo info = { .className = "Marker", .methodTable = { .visitChildren = markingTestVisit } };
    RELEASE_ASSERT(cell->structureID == 1);
    return &info;
}

static void markingTestRun(unsigned markers, unsigned capacity)
{
    VM *vm = (VM *)&markingTestHeap;
    Options.numberOfGCMarkers = markers;
    HelperThreadPool_setHost(&(HelperThreadPoolHost){ .maxConcurrency = capacity });
    unsigned helpers = markers - 1 < capacity ? markers - 1 : capacity;
    Heap *h = markingTestHeap = Heap_create(vm, HeapType_Small);
    Heap_setStackOrigin(vm, NULL);
    h->maxEdenSize = SIZE_MAX / 2;
    size_t bytes = 0;
    markingTestHelperVisited = false;
    for (unsigned i = 0; i < cells; i++) {
        MarkingTestCell *node = Heap_allocate(vm, i % 257 ? sizeof *node : 9000,
            (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
        *node = (MarkingTestCell){ .head = { .structureID = 1, .cellState = DefinitelyWhite }, .index = i };
        markingTestCells[i] = node;
        bytes += HeapCell_cellSize(node);
        if (i < roots)
            Heap_protectCell(vm, &node->head);
    }
    for (unsigned i = 0; i < roots; i++) {
        markingTestCells[i]->child = &markingTestCells[i + roots]->head;
        markingTestCells[i]->shared = &markingTestCells[roots + i % 17]->head;
        markingTestCells[i + roots]->child = &markingTestCells[i]->head;
    }
    for (unsigned round = 0; round < 3; round++) {
        Options.numberOfGCMarkers = round == 1 ? 1 : markers;
        Heap_collectNow(vm, CollectionScope_Full);
        RELEASE_ASSERT(h->markers.visitorCount == (round == 1 ? 0 : helpers));
        RELEASE_ASSERT(h->totalBytesVisited == bytes && h->extraMemorySize == 3 * cells);
        for (unsigned i = 0; i < cells; i++) {
            RELEASE_ASSERT(Heap_isMarked(markingTestCells[i]));
            RELEASE_ASSERT(atomic_exchange(&markingTestVisits[i], 0) == 1);
            RELEASE_ASSERT(SlotVisitor_containsOpaqueRoot(&h->visitor, &markingTestCells[i % roots]));
        }
        for (unsigned i = 0; i < roots; i++)
            Heap_writeBarrierOwner(vm, &markingTestCells[i]->head);
        RELEASE_ASSERT(h->mutatorMarkStack.size == roots);
        Heap_collectNow(vm, CollectionScope_Eden);
        for (unsigned i = 0; i < cells; i++)
            RELEASE_ASSERT(atomic_exchange(&markingTestVisits[i], 0) == (i < roots));
        RELEASE_ASSERT(h->totalBytesVisited == bytes && h->extraMemorySize == 3 * cells);
        RELEASE_ASSERT(SlotVisitor_containsOpaqueRoot(&h->visitor, markingTestCells));
    }
    if (helpers && !markingTestHelperVisited)
        RELEASE_ASSERT(!HelperThreadPool_hasThread());
    if (!helpers)
        RELEASE_ASSERT(!markingTestHelperVisited);
    for (unsigned i = 0; i < roots; i++)
        Heap_unprotectCell(vm, &markingTestCells[i]->head);
    Heap_collectNow(vm, CollectionScope_Full);
    RELEASE_ASSERT(!h->totalBytesVisited && !h->extraMemorySize);
    RELEASE_ASSERT(!SlotVisitor_containsOpaqueRoot(&h->visitor, markingTestCells));
    Heap_destroy(h);
}

int main(void)
{
    Options.verifyGC = Options.verifyHeap = true;
    markingTestRun(1, 3);
    markingTestRun(4, 0);
    markingTestRun(4, 1);
    markingTestRun(4, 3);
    HelperThreadPool_setHost(NULL);
}
