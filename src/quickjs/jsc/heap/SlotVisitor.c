/// Marking: the stacks, a cell that is seen for the first time, draining. After heap/SlotVisitor.cpp, SlotVisitorInlines.h, MarkStack.h and GCSegmentedArrayInlines.h (BSD).
#include "HeapInternals.h"

enum { minimumNumberOfScansBetweenRebalance = 100 };

static void expand(MarkStack *s)
{
    MarkStackSegment *segment = s->spare;
    s->spare = NULL;
    if (!segment && !(segment = malloc(sizeof *segment)))
        crashBecauseMemoryIsExhausted("the mark stack");
    segment->next = s->head;
    s->head = segment;
    s->top = 0;
}
void MarkStack_append(MarkStack *s, const JSCell *cell)
{
    if (!s->head || s->top == cellsPerMarkStackSegment)
        expand(s);
    s->head->cells[s->top++] = cell;
    s->size++;
}
const JSCell *MarkStack_popAndPrefetch(MarkStack *s)
{
    if (!s->size)
        return NULL;
    if (!s->top) {
        MarkStackSegment *empty = s->head;
        s->head = empty->next;
        s->top = cellsPerMarkStackSegment;
        free(s->spare);
        s->spare = empty;
    }
    s->size--;
    const JSCell *cell = s->head->cells[--s->top];
    if (s->top)
        __builtin_prefetch(s->head->cells[s->top - 1]);
    return cell;
}
void MarkStack_transferTo(MarkStack *from, MarkStack *to)
{
    for (const JSCell *cell; (cell = MarkStack_popAndPrefetch(from));)
        MarkStack_append(to, cell);
}
void MarkStack_clear(MarkStack *s)
{
    for (MarkStackSegment *segment = s->head, *next; segment; segment = next) {
        next = segment->next;
        free(segment);
    }
    free(s->spare);
    *s = (MarkStack){ 0 };
}

void SlotVisitor_didStartMarking(SlotVisitor *v, CollectionScope scope, HeapVersion version)
{
    RELEASE_ASSERT(!v->bytesMarked && !v->extraMemory && !v->currentCell && SlotVisitor_isEmpty(v));
    v->scope = scope;
    v->markingVersion = version;
    v->visitCount = 0;
    if (scope == CollectionScope_Full)
        AddressMap_clear(&v->opaqueRoots);
}
void SlotVisitor_reset(SlotVisitor *v)
{
    RELEASE_ASSERT(!v->extraMemory && !v->currentCell && SlotVisitor_isEmpty(v));
    v->bytesMarked = v->visitCount = 0;
}
CollectionScope SlotVisitor_collectionScope(const SlotVisitor *v) { return v->scope; }

bool SlotVisitor_isMarked(const SlotVisitor *v, const void *cell)
{
    return v->verifier ? AddressMap_find(v->verifier, (uintptr_t)cell) != NULL : Heap_isMarked(cell);
}
static bool testAndSetMarked(SlotVisitor *v, const void *cell)
{
    if (v->verifier)
        return AddressMap_add(v->verifier, (uintptr_t)cell)->count++;
    if (!Heap_testAndSetMarkedCell(v->markingVersion, cell))
        return true;
    v->bytesMarked += HeapCell_cellSize(cell);
    return false;
}

void SlotVisitor_appendCell(SlotVisitor *v, const void *cell)
{
    if (!cell)
        return;
    ASSERT(HeapCell_vm(cell) == v->heap->vm);
    if (testAndSetMarked(v, cell))
        return;
    if (__builtin_expect(HeapCell_isZapped(cell), 0))
        Heap_crash(__FILE__, __LINE__, "a cell that was destroyed, or never finished, is still referred to");
    if (!v->verifier)
        __atomic_store_n(&((JSCell *)cell)->cellState, PossiblyGrey, __ATOMIC_RELAXED);
    v->visitCount++;
    MarkStack_append(&v->collectorStack, cell);
}
void SlotVisitor_append(SlotVisitor *v, JSValue value)
{
    if (JSValue_isCell(value))
        SlotVisitor_appendCell(v, JSValue_asCell(value));
}
void SlotVisitor_appendBarrier(SlotVisitor *v, const WriteBarrier *slot) { SlotVisitor_append(v, WriteBarrier_get(slot)); }
void SlotVisitor_markAuxiliary(SlotVisitor *v, const void *base)
{
    ASSERT(HeapCell_vm(base) == v->heap->vm && HeapCell_subspace(base)->heapCellType->cellKind == HeapCell_Auxiliary);
    if (!testAndSetMarked(v, base))
        v->visitCount++;
}
void SlotVisitor_appendJSCellOrAuxiliary(SlotVisitor *v, const void *cell)
{
    if (HeapCell_subspace(cell)->heapCellType->cellKind == HeapCell_Auxiliary)
        SlotVisitor_markAuxiliary(v, cell);
    else
        SlotVisitor_appendCell(v, cell);
}

void SlotVisitor_addOpaqueRoot(SlotVisitor *v, void *root)
{
    if (root && !AddressMap_add(&v->opaqueRoots, (uintptr_t)root)->count++)
        v->visitCount++;
}
bool SlotVisitor_containsOpaqueRoot(SlotVisitor *v, void *root) { return root && AddressMap_find(&v->opaqueRoots, (uintptr_t)root); }

/// Only from a cell that is marked for the first time: an old one that was written to has been counted.
void SlotVisitor_reportExtraMemoryVisited(SlotVisitor *v, size_t bytes)
{
    if (v->isFirstVisit && !v->verifier && __builtin_add_overflow(v->extraMemory, bytes, &v->extraMemory))
        v->extraMemory = SIZE_MAX;
}
void SlotVisitor_flushExtraMemoryVisited(SlotVisitor *v)
{
    if (__builtin_add_overflow(v->heap->extraMemorySize, v->extraMemory, &v->heap->extraMemorySize))
        v->heap->extraMemorySize = SIZE_MAX / 4;
    v->extraMemory = 0;
}

static void visitChildren(SlotVisitor *v, const JSCell *cell)
{
    ASSERT(SlotVisitor_isMarked(v, cell) && !v->currentCell);
    v->currentCell = cell;
    if (!v->verifier) {
        __atomic_store_n(&((JSCell *)cell)->cellState, PossiblyBlack, __ATOMIC_RELAXED);
        atomic_thread_fence(memory_order_seq_cst);
    }
    JSCell_classInfo(cell)->methodTable.visitChildren((JSCell *)cell, v);
    v->currentCell = NULL;
}
void SlotVisitor_drain(SlotVisitor *v)
{
    while (!SlotVisitor_isEmpty(v)) {
        MarkStack *stack = v->collectorStack.size ? &v->collectorStack : &v->mutatorStack;
        v->isFirstVisit = stack == &v->collectorStack;
        for (uint32_t countdown = minimumNumberOfScansBetweenRebalance; countdown; countdown--) {
            const JSCell *cell = MarkStack_popAndPrefetch(stack);
            if (!cell)
                break;
            visitChildren(v, cell);
        }
        SlotVisitor_flushExtraMemoryVisited(v);
    }
    v->isFirstVisit = false;
}
