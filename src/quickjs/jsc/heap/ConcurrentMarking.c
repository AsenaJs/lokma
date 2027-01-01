/// The markers beside the first one: threads of the pool for as long as marking lasts, each with a SlotVisitor of its own. The work itself is in SlotVisitor.c. After what heap/SlotVisitor.cpp and
/// heap/MarkingConstraintSolver.cpp (two-clause BSD) say of the collector's fields; Heap.cpp and Collector.cpp (LGPL) were not read.
#include "HeapInternals.h"

static TaskResult ParallelMarkers_runMarker(HelperThreadClient *client)
{
    ParallelMarkers *m = (ParallelMarkers *)client;
    SlotVisitor *v = NULL;
    Lock_lock(&m->markingMutex);
    if (!m->parallelMarkersShouldExit && m->availableVisitorCount)
        v = m->availableVisitors[--m->availableVisitorCount];
    Lock_unlock(&m->markingMutex);
    if (!v)
        return TaskResult_NoWork;
    SlotVisitor_drainAsHelper(v);
    RELEASE_ASSERT(SlotVisitor_isEmpty(v));
    Lock_lock(&m->markingMutex);
    m->availableVisitors[m->availableVisitorCount++] = v;
    Lock_unlock(&m->markingMutex);
    return TaskResult_Ran;
}

static void ParallelMarkers_createVisitors(Heap *h, uint32_t count)
{
    ParallelMarkers *m = &h->markers;
    m->visitors = calloc(count, sizeof *m->visitors);
    m->availableVisitors = calloc(count, sizeof *m->availableVisitors);
    if (!m->visitors || !m->availableVisitors)
        crashBecauseMemoryIsExhausted("the markers");
    for (uint32_t i = 0; i < count; i++) {
        m->visitors[i].heap = h;
        m->visitors[i].opaqueRoots = &h->opaqueRoots;
        m->availableVisitors[i] = &m->visitors[i];
    }
    m->visitorCount = m->availableVisitorCount = count;
}
static void ParallelMarkers_destroyVisitors(ParallelMarkers *m)
{
    for (uint32_t i = 0; i < m->visitorCount; i++) {
        MarkStack_clear(&m->visitors[i].collectorStack);
        MarkStack_clear(&m->visitors[i].mutatorStack);
    }
    free(m->visitors);
    free(m->availableVisitors);
    m->visitors = NULL;
    m->availableVisitors = NULL;
    m->visitorCount = m->availableVisitorCount = 0;
}
void ParallelMarkers_begin(Heap *h)
{
    ParallelMarkers *m = &h->markers;
    uint32_t count = Options.numberOfGCMarkers > 1 ? HelperThreadPool_maxConcurrency(HelperThreadClass_GC) : 0;
    if (count && count >= Options.numberOfGCMarkers)
        count = Options.numberOfGCMarkers - 1;
    if (count != m->visitorCount) {
        ParallelMarkers_destroy(h);
        if (count)
            ParallelMarkers_createVisitors(h, count);
    }
    if (count && !m->isRegistered) {
        m->client.runOneTask = ParallelMarkers_runMarker;
        HelperThreadPool_registerClient(&m->client, HelperThreadClass_GC, count);
        m->isRegistered = true;
    }
    for (uint32_t i = 0; i < count; i++)
        SlotVisitor_didStartMarking(&m->visitors[i], h->visitor.scope, h->visitor.markingVersion);
    m->parallelMarkersShouldExit = false;
    if (count)
        HelperThreadPool_setDemand(&m->client, count);
}
void ParallelMarkers_end(Heap *h)
{
    ParallelMarkers *m = &h->markers;
    if (!m->visitorCount)
        return;
    Lock_lock(&m->markingMutex);
    m->parallelMarkersShouldExit = true;
    Condition_notifyAll(&m->markingConditionVariable);
    Lock_unlock(&m->markingMutex);
    HelperThreadPool_setDemand(&m->client, 0);
    HelperThreadPool_waitUntilIdle(&m->client);
    for (uint32_t i = 0; i < m->visitorCount; i++) {
        SlotVisitor *visitor = &m->visitors[i];
        h->visitor.bytesMarked += visitor->bytesMarked;
        SlotVisitor_reset(visitor);
    }
    RELEASE_ASSERT(m->availableVisitorCount == m->visitorCount && !m->sharedCollectorMarkStack.size && !m->sharedMutatorMarkStack.size);
    RELEASE_ASSERT(!m->numberOfActiveParallelMarkers && !m->numberOfWaitingParallelMarkers && !m->bonusVisitorTask);
}
void ParallelMarkers_destroy(Heap *h)
{
    ParallelMarkers *m = &h->markers;
    if (m->isRegistered)
        HelperThreadPool_unregisterClient(&m->client);
    m->isRegistered = false;
    ParallelMarkers_destroyVisitors(m);
    MarkStack_clear(&m->sharedCollectorMarkStack);
    MarkStack_clear(&m->sharedMutatorMarkStack);
}

void Heap_runTaskInParallel(Heap *h, MarkingTask *task)
{
    ParallelMarkers *m = &h->markers;
    if (!m->visitorCount) {
        task->run(task, &h->visitor);
        return;
    }
    Lock_lock(&m->markingMutex);
    RELEASE_ASSERT(!m->bonusVisitorTask && !m->bonusVisitorTaskUsers);
    m->bonusVisitorTask = task;
    Condition_notifyAll(&m->markingConditionVariable);
    Lock_unlock(&m->markingMutex);
    task->run(task, &h->visitor);
    Lock_lock(&m->markingMutex);
    m->bonusVisitorTask = NULL;
    while (m->bonusVisitorTaskUsers)
        Condition_wait(&m->bonusVisitorTaskConditionVariable, &m->markingMutex);
    Lock_unlock(&m->markingMutex);
}
