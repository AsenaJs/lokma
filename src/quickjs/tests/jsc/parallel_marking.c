#include "HeapInternals.h"

enum { roots = 8192, cells = roots * 2 };
typedef struct MarkingTestCell {
    JSCell head;
    JSCell *child, *shared;
    unsigned index;
} MarkingTestCell;

static Heap *markingTestHeap;
static MarkingTestCell *markingTestCells[cells];
static _Atomic unsigned markingTestVisits[cells], markingTestHelperVisits;

Heap *VM_heap(VM *vm) { return *(Heap **)vm; }

static void markingTestVisit(JSCell *cell, SlotVisitor *v)
{
    MarkingTestCell *node = (MarkingTestCell *)cell;
    if (!v->verifier) {
        atomic_fetch_add(&markingTestVisits[node->index], 1);
        if (v != &v->heap->visitor)
            atomic_fetch_add(&markingTestHelperVisits, 1);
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

static void markingTestRun(unsigned markers)
{
    VM *vm = (VM *)&markingTestHeap;
    Options.numberOfGCMarkers = markers;
    Heap *h = markingTestHeap = Heap_create(vm, HeapType_Small);
    Heap_setStackOrigin(vm, NULL);
    h->maxEdenSize = SIZE_MAX / 2;
    size_t bytes = 0;
    markingTestHelperVisits = 0;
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
        RELEASE_ASSERT(h->markers.visitorCount == Options.numberOfGCMarkers - 1);
        RELEASE_ASSERT(h->totalBytesVisited == bytes && h->extraMemorySize == 3 * cells);
        for (unsigned i = 0; i < cells; i++) {
            RELEASE_ASSERT(Heap_isMarked(markingTestCells[i]));
            RELEASE_ASSERT(atomic_exchange(&markingTestVisits[i], 0) == 1);
            RELEASE_ASSERT(SlotVisitor_containsOpaqueRoot(&h->visitor, &markingTestCells[i % roots]));
        }
        Heap_collectNow(vm, CollectionScope_Eden);
        RELEASE_ASSERT(h->totalBytesVisited == bytes && h->extraMemorySize == 3 * cells);
        RELEASE_ASSERT(SlotVisitor_containsOpaqueRoot(&h->visitor, markingTestCells));
    }
    RELEASE_ASSERT((markingTestHelperVisits != 0) == (markers > 1));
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
    markingTestRun(1);
    markingTestRun(4);
}
