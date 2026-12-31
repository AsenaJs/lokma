/// A place where a plan lets the collector in. After jit/JITSafepoint.cpp (two-clause BSD). Between begin and end the plan has no right to run: it computes on its arena and reads no cell. It holds no lock
/// there but those of an allocator, which knows fork() itself.
#include "JITWorklist.h"

void Safepoint_begin(Safepoint *s, bool keepDependenciesLive)
{
    JIT_RELEASE_ASSERT(!s->didCallBegin && s->plan->stage != JITPlanStage_Canceled);
    s->vm = s->plan->vm;
    s->didCallBegin = true;
    s->didGetCancelled = false;
    s->keepDependenciesLive = keepDependenciesLive;
    JITWorkerSlot *slot = s->plan->workerSlot;
    if (slot) {
        JIT_RELEASE_ASSERT(!slot->safepoint);
        slot->safepoint = s;
        Lock_unlockFairly(&slot->rightToRun);
    }
}
bool Safepoint_end(Safepoint *s)
{
    JIT_RELEASE_ASSERT(s->didCallBegin);
    JITWorkerSlot *slot = s->plan->workerSlot;
    if (slot) {
        JITWorklist_lockRightToRun(slot);
        JIT_RELEASE_ASSERT(slot->safepoint == s);
        slot->safepoint = NULL;
    }
    s->didCallBegin = false;
    return !s->didGetCancelled;
}

/// One that an earlier collection cancelled is left alone: it counts as alive and holds nothing.
void Safepoint_checkLivenessAndVisitChildren(Safepoint *s, SlotVisitor *v)
{
    JIT_RELEASE_ASSERT(s->didCallBegin);
    JITPlan *plan = s->plan;
    if (s->didGetCancelled || !(plan->vtable->isKnownToBeLiveDuringGC ? plan->vtable->isKnownToBeLiveDuringGC : JITPlan_isKnownToBeLiveDuringGC)(plan, v))
        return;
    for (uint32_t i = s->scannableCount; i--;)
        s->scannables[i]->visitChildren(s->scannables[i], v);
}
bool Safepoint_isKnownToBeLiveAfterGC(Safepoint *s)
{
    JIT_RELEASE_ASSERT(s->didCallBegin);
    JITPlan *plan = s->plan;
    return s->didGetCancelled || (plan->vtable->isKnownToBeLiveAfterGC ? plan->vtable->isKnownToBeLiveAfterGC : JITPlan_isKnownToBeLiveAfterGC)(plan);
}
void Safepoint_cancel(Safepoint *s)
{
    JIT_RELEASE_ASSERT(s->didCallBegin && !s->didGetCancelled && s->plan->stage == JITPlanStage_Canceled);
    s->didGetCancelled = true;
    s->vm = NULL;
}
