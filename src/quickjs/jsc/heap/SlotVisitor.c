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
/// Behind the head there are only full segments.
static size_t MarkStack_fullSegmentsOf(const MarkStack *s) { return (s->size - s->top) / cellsPerMarkStackSegment; }
static void MarkStack_moveFullSegment(MarkStack *from, MarkStack *to)
{
    MarkStackSegment *segment = from->head->next;
    from->head->next = segment->next;
    from->size -= cellsPerMarkStackSegment;
    if (!to->head)
        expand(to);
    segment->next = to->head->next;
    to->head->next = segment;
    to->size += cellsPerMarkStackSegment;
}
static void MarkStack_moveCells(MarkStack *from, MarkStack *to, size_t count)
{
    while (count--)
        MarkStack_append(to, MarkStack_popAndPrefetch(from));
}
void MarkStack_transferTo(MarkStack *from, MarkStack *to)
{
    for (size_t n = MarkStack_fullSegmentsOf(from); n; n--)
        MarkStack_moveFullSegment(from, to);
    MarkStack_moveCells(from, to, from->size);
}
static void MarkStack_donateSomeCellsTo(MarkStack *from, MarkStack *to)
{
    size_t segments = (MarkStack_fullSegmentsOf(from) + 1) / 2;
    if (!segments)
        MarkStack_moveCells(from, to, from->top / 2);
    while (segments--)
        MarkStack_moveFullSegment(from, to);
}
static void MarkStack_stealSomeCellsFrom(MarkStack *to, MarkStack *from, uint32_t idleMarkers)
{
    if (MarkStack_fullSegmentsOf(from))
        MarkStack_moveFullSegment(from, to);
    else
        MarkStack_moveCells(from, to, (from->size + idleMarkers - 1) / idleMarkers);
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
    if (root && ConcurrentPtrHashSet_add(v->opaqueRoots, root))
        v->visitCount++;
}
bool SlotVisitor_containsOpaqueRoot(SlotVisitor *v, void *root) { return root && ConcurrentPtrHashSet_contains(v->opaqueRoots, root); }

/// Only from a cell that is marked for the first time: an old one that was written to has been counted.
void SlotVisitor_reportExtraMemoryVisited(SlotVisitor *v, size_t bytes)
{
    if (v->isFirstVisit && !v->verifier && __builtin_add_overflow(v->extraMemory, bytes, &v->extraMemory))
        v->extraMemory = SIZE_MAX;
}
void SlotVisitor_flushExtraMemoryVisited(SlotVisitor *v)
{
    if (!v->extraMemory)
        return;
    size_t sum, before = __atomic_load_n(&v->heap->extraMemorySize, __ATOMIC_RELAXED);
    do {
        if (__builtin_add_overflow(before, v->extraMemory, &sum))
            sum = SIZE_MAX;
    } while (!__atomic_compare_exchange_n(&v->heap->extraMemorySize, &before, sum, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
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
/// A marker that finds others at work already, or cells that wait in the shared stack, goes on alone.
static void SlotVisitor_donateKnownParallel(ParallelMarkers *m, MarkStack *from, MarkStack *to, _Atomic bool *hasWork)
{
    if (from->size < 2 || atomic_load_explicit(hasWork, memory_order_relaxed) || !Lock_tryLock(&m->markingMutex))
        return;
    if (!to->size) {
        MarkStack_donateSomeCellsTo(from, to);
        atomic_store_explicit(hasWork, true, memory_order_relaxed);
        Condition_notifyAll(&m->markingConditionVariable);
    }
    Lock_unlock(&m->markingMutex);
}
static void SlotVisitor_donate(SlotVisitor *v)
{
    ParallelMarkers *m = &v->heap->markers;
    if (v->verifier || !m->visitorCount)
        return;
    SlotVisitor_donateKnownParallel(m, &v->collectorStack, &m->sharedCollectorMarkStack, &m->hasSharedCollectorWork);
    SlotVisitor_donateKnownParallel(m, &v->mutatorStack, &m->sharedMutatorMarkStack, &m->hasSharedMutatorWork);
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
        SlotVisitor_donate(v);
    }
    v->isFirstVisit = false;
}

static bool SlotVisitor_hasWork(const ParallelMarkers *m, const SlotVisitor *v) { return !SlotVisitor_isEmpty(v) || m->sharedCollectorMarkStack.size || m->sharedMutatorMarkStack.size; }
static bool SlotVisitor_didReachTermination(const ParallelMarkers *m, const SlotVisitor *v) { return !m->numberOfActiveParallelMarkers && !SlotVisitor_hasWork(m, v); }
/// drainFromShared: takes a share of what others gave, works until it is used up, comes back for more. The first marker leaves when nobody has work, the others when the first one says so.
static void SlotVisitor_drainFromShared(ParallelMarkers *m, SlotVisitor *v, bool isMain)
{
    for (bool isActive = false;; isActive = true) {
        MarkingTask *bonusTask = NULL;
        Lock_lock(&m->markingMutex);
        m->numberOfActiveParallelMarkers -= isActive;
        m->numberOfWaitingParallelMarkers++;
        if (!isMain && SlotVisitor_didReachTermination(m, v))
            Condition_notifyAll(&m->markingConditionVariable);
        for (;;) {
            if (isMain ? SlotVisitor_didReachTermination(m, v) : m->parallelMarkersShouldExit) {
                m->numberOfWaitingParallelMarkers--;
                Lock_unlock(&m->markingMutex);
                return;
            }
            if (SlotVisitor_hasWork(m, v) || (!isMain && m->bonusVisitorTask))
                break;
            Condition_wait(&m->markingConditionVariable, &m->markingMutex);
        }
        if (!SlotVisitor_hasWork(m, v)) {
            bonusTask = m->bonusVisitorTask;
            m->bonusVisitorTaskUsers++;
        } else if (SlotVisitor_isEmpty(v)) {
            MarkStack_stealSomeCellsFrom(&v->collectorStack, &m->sharedCollectorMarkStack, m->numberOfWaitingParallelMarkers);
            if (!m->sharedCollectorMarkStack.size)
                atomic_store_explicit(&m->hasSharedCollectorWork, false, memory_order_relaxed);
            MarkStack_stealSomeCellsFrom(&v->mutatorStack, &m->sharedMutatorMarkStack, m->numberOfWaitingParallelMarkers);
            if (!m->sharedMutatorMarkStack.size)
                atomic_store_explicit(&m->hasSharedMutatorWork, false, memory_order_relaxed);
        }
        m->numberOfWaitingParallelMarkers--;
        m->numberOfActiveParallelMarkers++;
        Lock_unlock(&m->markingMutex);
        if (!bonusTask) {
            RELEASE_ASSERT(!SlotVisitor_isEmpty(v));
            SlotVisitor_drain(v);
            continue;
        }
        bonusTask->run(bonusTask, v);
        SlotVisitor_flushExtraMemoryVisited(v);
        Lock_lock(&m->markingMutex);
        if (m->bonusVisitorTask == bonusTask)
            m->bonusVisitorTask = NULL;
        m->bonusVisitorTaskUsers--;
        Condition_notifyOne(&m->bonusVisitorTaskConditionVariable);
        Lock_unlock(&m->markingMutex);
    }
}
void SlotVisitor_drainInParallel(SlotVisitor *v)
{
    ParallelMarkers *m = &v->heap->markers;
    if (!m->visitorCount) {
        SlotVisitor_drain(v);
        return;
    }
    SlotVisitor_donate(v);
    SlotVisitor_drain(v);
    SlotVisitor_drainFromShared(m, v, true);
}
void SlotVisitor_drainAsHelper(SlotVisitor *v) { SlotVisitor_drainFromShared(&v->heap->markers, v, false); }
