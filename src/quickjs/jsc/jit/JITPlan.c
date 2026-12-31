/// One compile, from the counter that asked for it to its end on the thread of the runtime. After jit/JITPlan.cpp and jit/JITCompilationKey.cpp (two-clause BSD).
#include "JITWorklist.h"
#include "ExecutableAllocator.h"
#include "executable.h"
#include <stdlib.h>
#include <time.h>

typedef struct JITPlanFinalizationTask { struct JITPlanFinalizationTask *next; void (*run)(void *data); void *data; } FinalizationTask;

static Lock totalsLock;
static JITPlanCompileTimes totals;

_Noreturn void JITPlan_crash(const char *file, int line, const char *what)
{
    fprintf(stderr, "lokma: compiler threads: %s:%d: %s\n", file, line, what);
    abort();
}
const void *JITPlan_currentThread(void)
{
    static _Thread_local char self;
    return &self;
}
double JITPlan_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static bool isFTL(const JITPlan *p) { return p->mode == JITCompilationMode_FTL || p->mode == JITCompilationMode_FTLForOSREntry; }
static bool isDFG(const JITPlan *p) { return p->mode == JITCompilationMode_DFG || p->mode == JITCompilationMode_UnlinkedDFG; }
static const char *modeName(JITCompilationMode mode)
{
    switch (mode) {
    case InvalidCompilation: return "InvalidCompilation";
    case JITCompilationMode_Baseline: return "Baseline";
    case JITCompilationMode_DFG: return "DFG";
    case JITCompilationMode_UnlinkedDFG: return "UnlinkedDFG";
    case JITCompilationMode_FTL: return "FTL";
    case JITCompilationMode_FTLForOSREntry: return "FTLForOSREntry";
    }
    JITPlan_crash(__FILE_NAME__, __LINE__, "a mode that nobody knows");
}
static const char *pathName(CompilationPath path)
{
    switch (path) {
    case FailPath: return "N/A (fail)";
    case BaselinePath: return "Baseline";
    case DFGPath: return "DFG";
    case FTLPath: return "FTL";
    case CancelPath: return "Canceled";
    }
    JITPlan_crash(__FILE_NAME__, __LINE__, "a path that nobody knows");
}

JITPlan *JITPlan_create(size_t size, const JITPlanMethods *vtable, JITCompilationMode mode, CodeBlock *codeBlock)
{
    JIT_RELEASE_ASSERT(size >= sizeof(JITPlan) && mode != InvalidCompilation);
    JITPlan *p = calloc(1, size);
    if (!p)
        crashBecauseMemoryIsExhausted("a plan");
    p->vtable = vtable;
    p->mode = (uint8_t)mode;
    p->vm = codeBlock->vm;
    p->codeBlock = codeBlock;
    p->thread = JITPlan_currentThread();
    atomic_store_explicit(&p->refCount, 1, memory_order_relaxed);
    Arena_begin(&p->arena);
    atomic_fetch_add_explicit(&VM_plans(p->vm)->numberOfActiveJITPlans, 1, memory_order_relaxed);
    return p;
}
void JITPlan_ref(JITPlan *p) { atomic_fetch_add_explicit(&p->refCount, 1, memory_order_relaxed); }
void JITPlan_deref(JITPlan *p)
{
    uint32_t before = atomic_fetch_sub_explicit(&p->refCount, 1, memory_order_acq_rel);
    JIT_RELEASE_ASSERT(before);
    if (before > 1)
        return;
    if (p->vm)
        atomic_fetch_sub_explicit(&VM_plans(p->vm)->numberOfActiveJITPlans, 1, memory_order_relaxed);
    if (p->vtable->destroy)
        p->vtable->destroy(p);
    Arena_end(&p->arena);
    free(p);
}

void JITPlan_cancel(JITPlan *p)
{
    JIT_RELEASE_ASSERT(p->stage != JITPlanStage_Canceled && !JITPlan_safepointKeepsDependenciesLive(p));
    atomic_fetch_sub_explicit(&VM_plans(p->vm)->numberOfActiveJITPlans, 1, memory_order_relaxed);
    p->stage = JITPlanStage_Canceled;
    p->vm = NULL;
    p->codeBlock = NULL;
}
void JITPlan_notifyCompiling(JITPlan *p)
{
    JIT_RELEASE_ASSERT(p->stage == JITPlanStage_Preparing);
    p->stage = JITPlanStage_Compiling;
}
void JITPlan_notifyReady(JITPlan *p)
{
    JIT_RELEASE_ASSERT(p->stage == JITPlanStage_Compiling);
    p->stage = JITPlanStage_Ready;
}

JITPlanTier JITPlan_tier(const JITPlan *p)
{
    switch ((JITCompilationMode)p->mode) {
    case InvalidCompilation: break;
    case JITCompilationMode_Baseline: return JITPlanTier_Baseline;
    case JITCompilationMode_DFG:
    case JITCompilationMode_UnlinkedDFG: return JITPlanTier_DFG;
    case JITCompilationMode_FTL:
    case JITCompilationMode_FTLForOSREntry: return JITPlanTier_FTL;
    }
    JITPlan_crash(__FILE_NAME__, __LINE__, "a plan without a mode");
}
JITCompilationKey JITPlan_key(const JITPlan *p)
{
    bool isBaseline = p->mode == JITCompilationMode_Baseline;
    return (JITCompilationKey){ isBaseline ? &p->codeBlock->unlinkedCode->cell : &CodeBlock_baselineAlternative(p->codeBlock)->cell, p->mode };
}

bool JITPlan_isKnownToBeLiveAfterGC(JITPlan *p) { return p->stage != JITPlanStage_Canceled && Heap_isMarked(&p->codeBlock->ownerExecutable->cell); }
bool JITPlan_isKnownToBeLiveDuringGC(JITPlan *p, SlotVisitor *v) { return (void)v, JITPlan_isKnownToBeLiveAfterGC(p); }
static bool isLiveDuringGC(JITPlan *p, SlotVisitor *v) { return (p->vtable->isKnownToBeLiveDuringGC ? p->vtable->isKnownToBeLiveDuringGC : JITPlan_isKnownToBeLiveDuringGC)(p, v); }
bool JITPlan_iterateCodeBlocksForGC(JITPlan *p, SlotVisitor *v, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque)
{
    if (!isLiveDuringGC(p, v))
        return false;
    each(opaque, p->codeBlock);
    return true;
}
bool JITPlan_checkLivenessAndVisitChildren(JITPlan *p, SlotVisitor *v)
{
    if (!isLiveDuringGC(p, v))
        return false;
    SlotVisitor_appendCell(v, p->codeBlock);
    return true;
}
bool JITPlan_isInSafepoint(const JITPlan *p) { return p->workerSlot && p->workerSlot->safepoint; }
bool JITPlan_safepointKeepsDependenciesLive(const JITPlan *p) { return JITPlan_isInSafepoint(p) && p->workerSlot->safepoint->keepDependenciesLive; }

bool JITPlan_reportCompileTimes(const JITPlan *p)
{
    return Options.reportCompileTimes || (Options.reportBaselineCompileTimes && p->mode == JITCompilationMode_Baseline) || (Options.reportDFGCompileTimes && isDFG(p)) || (Options.reportFTLCompileTimes && isFTL(p));
}
bool JITPlan_computeCompileTimes(const JITPlan *p) { return JITPlan_reportCompileTimes(p) || Options.reportTotalCompileTimes; }
JITPlanCompileTimes JITPlan_totalCompileTimes(void)
{
    Lock_lock(&totalsLock);
    JITPlanCompileTimes result = totals;
    Lock_unlock(&totalsLock);
    return result;
}
static void addToTotals(const JITPlan *p, double before, double after)
{
    Lock_lock(&totalsLock);
    if (isFTL(p)) {
        totals.ftl += after - before;
        totals.ftlDFG += p->timeBeforeFTL - before;
        totals.ftlB3 += after - p->timeBeforeFTL;
    } else
        *(p->mode == JITCompilationMode_Baseline ? &totals.baseline : &totals.dfg) += after - before;
    Lock_unlock(&totalsLock);
}
void JITPlan_compileInThread(JITPlan *p, JITWorkerSlot *slot)
{
    JITWorkerSlot *outerSlot = p->workerSlot;
    p->workerSlot = slot;
    bool computes = JITPlan_computeCompileTimes(p), reports = JITPlan_reportCompileTimes(p);
    const void *codeBlock = p->codeBlock;
    double before = computes ? JITPlan_now() : 0;
    p->timeBeforeFTL = before;
    bool outer = exchangeIsCompilationThread(true);
    CompilationPath path = p->vtable->compileInThreadImpl(p);
    exchangeIsCompilationThread(outer);
    p->workerSlot = outerSlot;
    JIT_RELEASE_ASSERT((path == CancelPath) == (p->stage == JITPlanStage_Canceled));
    if (!computes)
        return;
    double after = JITPlan_now();
    if (Options.reportTotalCompileTimes)
        addToTotals(p, before, after);
    if (!reports)
        return;
    char parts[96] = "";
    if (path == FTLPath)
        snprintf(parts, sizeof parts, " (DFG: %.6f, B3: %.6f)", (p->timeBeforeFTL - before) * 1e3, (after - p->timeBeforeFTL) * 1e3);
    fprintf(stderr, "Optimized %p using %s with %s into %zu bytes in %.6f ms%s.\n", codeBlock, modeName(p->mode), pathName(path), p->vtable->codeSize(p), (after - before) * 1e3, parts);
}

void JITPlan_addMainThreadFinalizationTask(JITPlan *p, void (*run)(void *data), void *data)
{
    FinalizationTask *task = Arena_allocate(&p->arena, sizeof *task);
    *task = (FinalizationTask){ NULL, run, data };
    if (p->lastMainThreadFinalizationTask)
        p->lastMainThreadFinalizationTask->next = task;
    else
        p->mainThreadFinalizationTasks = task;
    p->lastMainThreadFinalizationTask = task;
}
void JITPlan_runMainThreadFinalizationTasks(JITPlan *p)
{
    FinalizationTask *task = p->mainThreadFinalizationTasks;
    p->mainThreadFinalizationTasks = p->lastMainThreadFinalizationTask = NULL;
    for (; task; task = task->next)
        task->run(task->data);
}
