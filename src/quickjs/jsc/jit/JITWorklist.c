/// Which plan runs when, on how many threads, and how the collector, the end of a runtime and fork() stop them. After jit/JITWorklist.cpp and jit/JITWorklistInlines.h (two-clause BSD).
///
/// Two locks. `lock` guards queues, stages and counts, for a few instructions each time; no method of a plan but cancel, notifyReady and those of the collector runs under it. `rightToRun` of a slot is held by
/// its compile, but for the time at a Safepoint: whoever has all of them stops all compilers. Nothing is allocated here: a plan is linked through itself. It has one count for `plans` and one for
/// the slot that compiles it.
#include <stdlib.h>
#include "JITWorklist.h"
#include "ExecutableAllocator.h"
#include "../runtime/HelperThreadPool.h"
#include <pthread.h>

enum { mostSlots = 6, mapSize = 256 };
typedef struct PlanList { JITPlan *first, *last; uint32_t size; } PlanList;

static struct JITWorklist {
    HelperThreadClient client;
    Lock lock, suspensionLock;
    Condition planCompiledOrCancelled;
    JITWorkerSlot slots[mostSlots];
    /// By key, chained through nextInMap.
    JITPlan *plans[mapSize];
    uint32_t planCount;
    PlanList queues[numberOfJITPlanTiers], readyPlans;
    uint32_t numberOfActiveThreads, totalLoad;
    uint32_t ongoingCompilationsPerTier[numberOfJITPlanTiers], maximumNumberOfConcurrentCompilationsPerTier[numberOfJITPlanTiers], loadWeightsPerTier[numberOfJITPlanTiers];
    /// `isBehindFork`: the child has told the pool nothing yet.
    bool isInitialized, isSuspended, isBehindFork;
} worklist;
static _Thread_local bool isThreadOfPool;

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t most(uint32_t a, uint32_t b) { return a > b ? a : b; }
static VMPlans *plansOf(VM *vm) { return VM_plans(vm); }
/// Heap::ConcurrentReaderScope of Bun's fork, from the queue to the end instead of within the phases: the thread of the runtime alone changes the flag that it asks. Baseline reads no cell of the program.
static void changeNumberOfReadingPlans(const JITPlan *plan, int32_t by)
{
    if (JITPlan_tier(plan) == JITPlanTier_Baseline)
        return;
    VMPlans *plans = plansOf(plan->vm);
    plans->numberOfReadingPlans += (uint32_t)by;
#if !defined(__x86_64__) && !defined(_M_X64)
    Heap_barrierState(plan->vm)->mutatorShouldBeFenced = plans->numberOfReadingPlans;
#endif
}
static bool hasActivePlans(VM *vm) { return atomic_load_explicit(&plansOf(vm)->numberOfActiveJITPlans, memory_order_relaxed); }
static bool hasReadyPlans(VM *vm) { return atomic_load_explicit(&plansOf(vm)->numberOfReadyJITPlans, memory_order_relaxed); }
static void changeNumberOfReadyPlans(VM *vm, int64_t by)
{
    int64_t before = atomic_fetch_add_explicit(&plansOf(vm)->numberOfReadyJITPlans, by, memory_order_relaxed);
    JIT_RELEASE_ASSERT(before + by >= 0);
}

static void PlanList_append(PlanList *list, JITPlan *plan)
{
    plan->nextInQueue = NULL;
    if (list->last)
        list->last->nextInQueue = plan;
    else
        list->first = plan;
    list->last = plan;
    list->size++;
}
static JITPlan *PlanList_takeFirst(PlanList *list)
{
    JITPlan *plan = list->first;
    if (!plan)
        return NULL;
    list->first = plan->nextInQueue;
    if (!list->first)
        list->last = NULL;
    list->size--;
    plan->nextInQueue = NULL;
    return plan;
}

/// A cell lies at a multiple of 8, and there are fewer than 8 modes.
static uint64_t bitsOf(JITCompilationKey key) { return (uint64_t)(uintptr_t)key.codeBlock | key.mode; }
static JITPlan **bucketOf(uint64_t key) { return &worklist.plans[(key * 0x9e3779b97f4a7c15u) >> 56]; }
static JITPlan *findPlan(uint64_t key)
{
    JITPlan *plan = *bucketOf(key);
    while (plan && plan->key != key)
        plan = plan->nextInMap;
    return plan;
}
static void removeFromMap(JITPlan *plan)
{
    JITPlan **link = bucketOf(plan->key);
    while (*link != plan) {
        JIT_RELEASE_ASSERT(*link);
        link = &(*link)->nextInMap;
    }
    *link = plan->nextInMap;
    worklist.planCount--;
}
#define FOR_EACH_PLAN(plan) \
    for (uint32_t bucket_ = 0; bucket_ < mapSize && worklist.planCount; bucket_++) \
        for (JITPlan *plan = worklist.plans[bucket_], *next_ = NULL; plan && (next_ = plan->nextInMap, true); plan = next_)

static uint32_t queueLength(void)
{
    uint32_t length = 0;
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++)
        length += worklist.queues[i].size;
    return length;
}
static uint32_t totalOngoingCompilations(void)
{
    uint32_t total = 0;
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++)
        total += worklist.ongoingCompilationsPerTier[i];
    return total;
}
static uint32_t slotCount(void) { return least(mostSlots, HelperThreadPool_maxConcurrency(HelperThreadClass_JIT)); }

/// A very large text takes longer than is usual for its tier and weighs as one of the tiers above.
static uint32_t planLoad(const JITPlan *plan)
{
    uint32_t tier = JITPlan_tier(plan), size = plan->codeBlock->unlinkedCode->instructionsSize;
    tier += size >= 12000 ? 2 : size >= 2000;
    return worklist.loadWeightsPerTier[least(tier, numberOfJITPlanTiers - 1)];
}
static uint32_t numberOfRunnablePlans(void)
{
    uint32_t plans = 0;
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++)
        plans += least(worklist.ongoingCompilationsPerTier[i] + worklist.queues[i].size, worklist.maximumNumberOfConcurrentCompilationsPerTier[i]);
    return plans;
}
static bool canDequeueFromTier(uint32_t tier) { return worklist.queues[tier].size && worklist.ongoingCompilationsPerTier[tier] < worklist.maximumNumberOfConcurrentCompilationsPerTier[tier]; }
static bool hasDequeueablePlan(void)
{
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++) {
        if (canDequeueFromTier(i))
            return true;
    }
    return false;
}

/// numberOfActiveThreads is raised by wakeThreads() and falls to the number of compiles as soon as nothing is left to begin.
static void publishDemand(void)
{
    if (!worklist.isInitialized)
        return;
    worklist.isBehindFork = false;
    if (!hasDequeueablePlan())
        worklist.numberOfActiveThreads = least(worklist.numberOfActiveThreads, totalOngoingCompilations());
    uint32_t runnable = least(numberOfRunnablePlans(), slotCount());
    HelperThreadPool_setDemand(&worklist.client, worklist.isSuspended ? 0 : least(runnable, most(worklist.numberOfActiveThreads, Options.minNumberOfWorklistThreads)));
}
/// A short queue for each thread is better than a thread for each plan: beyond the first few a thread is woken only when the load is more than those that are awake should carry.
static void wakeThreads(uint32_t enqueuedTier)
{
    uint32_t target;
    if (worklist.numberOfActiveThreads < Options.minNumberOfWorklistThreads && worklist.ongoingCompilationsPerTier[enqueuedTier] < worklist.maximumNumberOfConcurrentCompilationsPerTier[enqueuedTier])
        target = worklist.numberOfActiveThreads + 1;
    else {
        uint32_t threadsForCurrentLoad = (worklist.totalLoad + Options.worklistLoadFactor - 1) / Options.worklistLoadFactor;
        target = least(threadsForCurrentLoad, least(numberOfRunnablePlans(), slotCount()));
    }
    worklist.numberOfActiveThreads = most(worklist.numberOfActiveThreads, target);
    publishDemand();
}

static bool dequeuePlan(JITWorkerSlot *slot)
{
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++) {
        if (!canDequeueFromTier(i))
            continue;
        slot->plan = PlanList_takeFirst(&worklist.queues[i]);
        JIT_RELEASE_ASSERT(slot->plan->stage == JITPlanStage_Preparing);
        JITPlan_ref(slot->plan);
        slot->planLoad = slot->plan->load;
        worklist.ongoingCompilationsPerTier[i]++;
        return true;
    }
    return false;
}
void JITWorklist_lockRightToRun(JITWorkerSlot *slot)
{
    if (Lock_tryLock(&slot->rightToRun))
        return;
    if (isThreadOfPool)
        HelperThreadPool_willBlock(&worklist.client);
    Lock_lock(&slot->rightToRun);
    if (isThreadOfPool)
        HelperThreadPool_didUnblock(&worklist.client);
}
static void compileWithRightToRun(JITWorkerSlot *slot)
{
    JITPlan *plan = slot->plan;
    Lock_lock(&worklist.lock);
    bool isCancelled = plan->stage == JITPlanStage_Canceled;
    if (!isCancelled)
        JITPlan_notifyCompiling(plan);
    Lock_unlock(&worklist.lock);
    if (isCancelled)
        return;
    JIT_RELEASE_ASSERT(!Heap_worldIsStopped(plan->vm));
    JITPlan_compileInThread(plan, slot);
    Lock_lock(&worklist.lock);
    if (plan->stage != JITPlanStage_Canceled) {
        JIT_RELEASE_ASSERT(!Heap_worldIsStopped(plan->vm));
        changeNumberOfReadyPlans(plan->vm, 1);
        (plan->vtable->notifyReady ? plan->vtable->notifyReady : JITPlan_notifyReady)(plan);
        JIT_RELEASE_ASSERT(plan->stage == JITPlanStage_Ready);
        PlanList_append(&worklist.readyPlans, plan);
        slot->plan = NULL;
        JITPlan_deref(plan);
        Condition_notifyAll(&worklist.planCompiledOrCancelled);
    }
    Lock_unlock(&worklist.lock);
}
static TaskResult runOneTask(void)
{
    JITWorkerSlot *slot = NULL;
    Lock_lock(&worklist.lock);
    for (uint32_t i = 0; !worklist.isSuspended && !slot && i < slotCount(); i++) {
        if (!worklist.slots[i].isInUse)
            slot = &worklist.slots[i];
    }
    if (!slot || !dequeuePlan(slot)) {
        publishDemand();
        Lock_unlock(&worklist.lock);
        return TaskResult_NoWork;
    }
    slot->isInUse = true;
    JITPlanTier tier = JITPlan_tier(slot->plan);
    Lock_unlock(&worklist.lock);

    JITWorklist_lockRightToRun(slot);
    compileWithRightToRun(slot);
    Lock_unlock(&slot->rightToRun);

    Lock_lock(&worklist.lock);
    JITPlan *cancelled = slot->plan;
    slot->plan = NULL;
    slot->isInUse = false;
    worklist.ongoingCompilationsPerTier[tier]--;
    JIT_RELEASE_ASSERT(slot->planLoad && worklist.totalLoad >= slot->planLoad);
    worklist.totalLoad -= slot->planLoad;
    slot->planLoad = 0;
    JIT_RELEASE_ASSERT(!worklist.totalLoad == (!queueLength() && !totalOngoingCompilations()));
    publishDemand();
    Lock_unlock(&worklist.lock);
    if (cancelled)
        JITPlan_deref(cancelled);
    return TaskResult_Ran;
}
static TaskResult runOneTaskOfClient(HelperThreadClient *client)
{
    (void)client;
    isThreadOfPool = true;
    TaskResult result = runOneTask();
    isThreadOfPool = false;
    return result;
}

/// The memory for code registers its own handlers for fork() first. The last that came runs first before a fork, so compilers stand still before the locks of that memory are taken: the other way round
/// a compile would wait for them while fork() waits for the compile.
static void initialize(VM *firstVM)
{
    ExecutableAllocator_isValid(firstVM);
    HelperThreadPool_registerClient(&worklist.client, HelperThreadClass_JIT, mostSlots);
    if (pthread_atfork(JITWorklist_prepareFork, JITWorklist_parentAfterFork, JITWorklist_childAfterFork))
        crashBecauseMemoryIsExhausted("pthread_atfork");
    Lock_lock(&worklist.lock);
    worklist.client.runOneTask = runOneTaskOfClient;
    const uint32_t maximum[] = { Options.numberOfBaselineCompilerThreads, Options.numberOfDFGCompilerThreads, Options.numberOfFTLCompilerThreads };
    const uint32_t weight[] = { Options.worklistBaselineLoadWeight, Options.worklistDFGLoadWeight, Options.worklistFTLLoadWeight };
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++) {
        worklist.maximumNumberOfConcurrentCompilationsPerTier[i] = maximum[i];
        worklist.loadWeightsPerTier[i] = most(weight[i], 1);
    }
    worklist.isInitialized = true;
    Lock_unlock(&worklist.lock);
}
static void ensureWorklist(VM *vm)
{
    static Lock once;
    static _Atomic bool isThere;
    if (atomic_load_explicit(&isThere, memory_order_acquire))
        return;
    Lock_lock(&once);
    if (!atomic_load_explicit(&isThere, memory_order_relaxed)) {
        initialize(vm);
        atomic_store_explicit(&isThere, true, memory_order_release);
    }
    Lock_unlock(&once);
}

CompilationResult JITWorklist_enqueue(JITPlan *plan)
{
    JIT_RELEASE_ASSERT(plan->stage == JITPlanStage_Preparing);
    if (!Options.useConcurrentJIT || !slotCount()) {
        JITPlan_compileInThread(plan, NULL);
        CompilationResult result = plan->vtable->finalize(plan);
        JITPlan_deref(plan);
        return result;
    }
    ensureWorklist(plan->vm);
    plan->key = bitsOf(JITPlan_key(plan));
    changeNumberOfReadingPlans(plan, 1);
    Lock_lock(&worklist.lock);
    JIT_RELEASE_ASSERT(!findPlan(plan->key));
    JITPlan **bucket = bucketOf(plan->key);
    plan->nextInMap = *bucket;
    *bucket = plan;
    worklist.planCount++;
    plan->load = planLoad(plan);
    worklist.totalLoad += plan->load;
    uint32_t tier = JITPlan_tier(plan);
    PlanList_append(&worklist.queues[tier], plan);
    wakeThreads(tier);
    VM *vm = plan->vm;
    Lock_unlock(&worklist.lock);
    const char *seed = getenv("WAIT");
    static _Thread_local uint32_t turn;
    if (seed && ((turn++ + (uint32_t)atoi(seed)) * 2654435761u >> 30))
        JITWorklist_waitUntilAllPlansForVMAreReady(vm);
    return CompilationDeferred;
}

void JITWorklist_suspendAllThreads(void)
{
    Lock_lock(&worklist.suspensionLock);
    Lock_lock(&worklist.lock);
    worklist.isSuspended = true;
    publishDemand();
    Lock_unlock(&worklist.lock);
    JITWorkerSlot *busySlots[mostSlots];
    uint32_t count = 0;
    for (uint32_t i = 0; i < mostSlots; i++) {
        if (!Lock_tryLock(&worklist.slots[i].rightToRun))
            busySlots[count++] = &worklist.slots[i];
    }
    while (count)
        Lock_lock(&busySlots[--count]->rightToRun);
}
void JITWorklist_resumeAllThreads(void)
{
    for (uint32_t i = 0; i < mostSlots; i++)
        Lock_unlock(&worklist.slots[i].rightToRun);
    Lock_lock(&worklist.lock);
    worklist.isSuspended = false;
    publishDemand();
    Lock_unlock(&worklist.lock);
    Lock_unlock(&worklist.suspensionLock);
}

JITWorklistState JITWorklist_compilationState(VM *vm, JITCompilationKey key)
{
    if (!hasActivePlans(vm))
        return JITWorklist_NotKnown;
    Lock_lock(&worklist.lock);
    const JITPlan *plan = findPlan(bitsOf(key));
    JITWorklistState state = !plan ? JITWorklist_NotKnown : plan->stage == JITPlanStage_Ready ? JITWorklist_Compiled : JITWorklist_Compiling;
    Lock_unlock(&worklist.lock);
    return state;
}
bool JITWorklist_isCompiled(VM *vm, JITCompilationKey key) { return hasReadyPlans(vm) && JITWorklist_compilationState(vm, key) == JITWorklist_Compiled; }

static JITWorklistState removeAllReadyPlansForVM(VM *vm, PlanList *mine, JITCompilationKey requestedKey)
{
    uint64_t requested = bitsOf(requestedKey);
    bool isCompiled = false;
    Lock_lock(&worklist.lock);
    if (worklist.isBehindFork)
        publishDemand();
    if (hasReadyPlans(vm)) {
        PlanList others = { 0 };
        for (JITPlan *plan; (plan = PlanList_takeFirst(&worklist.readyPlans));) {
            if (plan->vm != vm) {
                PlanList_append(&others, plan);
                continue;
            }
            isCompiled |= plan->key == requested;
            removeFromMap(plan);
            PlanList_append(mine, plan);
        }
        worklist.readyPlans = others;
        changeNumberOfReadyPlans(vm, -(int64_t)mine->size);
        JIT_RELEASE_ASSERT(!hasReadyPlans(vm));
    }
    JITWorklistState state = isCompiled ? JITWorklist_Compiled : requested && findPlan(requested) ? JITWorklist_Compiling : JITWorklist_NotKnown;
    Lock_unlock(&worklist.lock);
    return state;
}
JITWorklistState JITWorklist_completeAllReadyPlansForVM(VM *vm, JITCompilationKey requestedKey)
{
    if (!hasActivePlans(vm))
        return JITWorklist_NotKnown;
    Heap_incrementDeferralDepth(vm);
    PlanList mine = { 0 };
    JITWorklistState state = removeAllReadyPlansForVM(vm, &mine, requestedKey);
    for (JITPlan *plan; (plan = PlanList_takeFirst(&mine));) {
        JIT_RELEASE_ASSERT(plan->stage == JITPlanStage_Ready);
        changeNumberOfReadingPlans(plan, -1);
        plan->vtable->finalize(plan);
        JITPlan_deref(plan);
    }
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return state;
}

/// If no thread comes, the one that waits compiles: it would wait for ever.
static bool allPlansAreReady(VM *vm)
{
    FOR_EACH_PLAN(plan) {
        if (plan->vm == vm && plan->stage != JITPlanStage_Ready)
            return false;
    }
    return true;
}
void JITWorklist_waitUntilAllPlansForVMAreReady(VM *vm)
{
    Heap_incrementDeferralDepth(vm);
    Lock_lock(&worklist.lock);
    while (!allPlansAreReady(vm)) {
        if (worklist.isBehindFork)
            publishDemand();
        bool hasThread = HelperThreadPool_hasThread();
        if (!hasThread) {
            Lock_unlock(&worklist.lock);
            TaskResult result = runOneTask();
            Lock_lock(&worklist.lock);
            if (result == TaskResult_Ran)
                continue;
        }
        if (!allPlansAreReady(vm))
            Condition_waitFor(&worklist.planCompiledOrCancelled, &worklist.lock, hasThread ? 0.25 : 0.001);
    }
    Lock_unlock(&worklist.lock);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}
void JITWorklist_completeAllPlansForVM(VM *vm)
{
    if (!hasActivePlans(vm))
        return;
    Heap_incrementDeferralDepth(vm);
    JITWorklist_waitUntilAllPlansForVMAreReady(vm);
    JITWorklist_completeAllReadyPlansForVM(vm, (JITCompilationKey){ 0 });
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}

/// Takes the plans that were cancelled out of a list. Gives back how many went.
static uint32_t removeCancelled(PlanList *list, uint32_t *load)
{
    PlanList rest = { 0 };
    uint32_t before = list->size;
    for (JITPlan *plan; (plan = PlanList_takeFirst(list));) {
        if (plan->stage == JITPlanStage_Canceled)
            *load += plan->load;
        else
            PlanList_append(&rest, plan);
    }
    *list = rest;
    return before - rest.size;
}
static void removeCancelledFromLists(void)
{
    uint32_t load = 0, loadOfReady = 0;
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++)
        removeCancelled(&worklist.queues[i], &load);
    removeCancelled(&worklist.readyPlans, &loadOfReady);
    JIT_RELEASE_ASSERT(worklist.totalLoad >= load);
    worklist.totalLoad -= load;
}
/// Matches go out of the map, the queues and the list, and are cancelled, under one lock. Their memory goes back behind it, but for one that a compiler still holds.
static void removeMatchingPlansForVM(VM *vm, bool (*matches)(JITPlan *plan))
{
    JITPlan *dead = NULL;
    int64_t removedReadyPlans = 0;
    Lock_lock(&worklist.lock);
    FOR_EACH_PLAN(plan) {
        if (plan->vm != vm || !matches(plan))
            continue;
        JIT_RELEASE_ASSERT(plan->stage != JITPlanStage_Canceled);
        removedReadyPlans += plan->stage == JITPlanStage_Ready;
        removeFromMap(plan);
        plan->nextInMap = dead;
        dead = plan;
        changeNumberOfReadingPlans(plan, -1);
        (plan->vtable->cancel ? plan->vtable->cancel : JITPlan_cancel)(plan);
        JIT_RELEASE_ASSERT(plan->stage == JITPlanStage_Canceled);
    }
    if (dead) {
        removeCancelledFromLists();
        changeNumberOfReadyPlans(vm, -removedReadyPlans);
        JIT_RELEASE_ASSERT(!worklist.totalLoad == (!queueLength() && !totalOngoingCompilations()));
        publishDemand();
        Condition_notifyAll(&worklist.planCompiledOrCancelled);
    }
    Lock_unlock(&worklist.lock);
    while (dead) {
        JITPlan *plan = dead;
        dead = plan->nextInMap;
        JITPlan_deref(plan);
    }
}
static bool isNotCompiling(JITPlan *plan) { return plan->stage != JITPlanStage_Compiling; }
void JITWorklist_cancelAllPlansForVM(VM *vm)
{
    if (!hasActivePlans(vm))
        return;
    removeMatchingPlansForVM(vm, isNotCompiling);
    JITWorklist_waitUntilAllPlansForVMAreReady(vm);
    PlanList mine = { 0 };
    removeAllReadyPlansForVM(vm, &mine, (JITCompilationKey){ 0 });
    for (JITPlan *plan; (plan = PlanList_takeFirst(&mine));) {
        changeNumberOfReadingPlans(plan, -1);
        (plan->vtable->cancel ? plan->vtable->cancel : JITPlan_cancel)(plan);
        JITPlan_deref(plan);
    }
}

static bool diesInThisCollection(JITPlan *plan)
{
    if (!(plan->vtable->isKnownToBeLiveAfterGC ? plan->vtable->isKnownToBeLiveAfterGC : JITPlan_isKnownToBeLiveAfterGC)(plan))
        return true;
    if (plan->vtable->reconcileWeakReferencesAtGCEnd)
        plan->vtable->reconcileWeakReferencesAtGCEnd(plan);
    return false;
}
void JITWorklist_removeDeadPlans(VM *vm)
{
    if (!hasActivePlans(vm))
        return;
    removeMatchingPlansForVM(vm, diesInThisCollection);
    for (uint32_t i = 0; i < mostSlots; i++) {
        JIT_RELEASE_ASSERT(Lock_isHeld(&worklist.slots[i].rightToRun));
        Safepoint *safepoint = worklist.slots[i].safepoint;
        if (safepoint && safepoint->vm == vm && !Safepoint_isKnownToBeLiveAfterGC(safepoint))
            Safepoint_cancel(safepoint);
    }
}
/// The slots need no lock: whoever asks has every right to run, and a Safepoint is only set and taken away by one who has it.
void JITWorklist_visitWeakReferences(VM *vm, SlotVisitor *visitor)
{
    if (!hasActivePlans(vm))
        return;
    Lock_lock(&worklist.lock);
    FOR_EACH_PLAN(plan) {
        if (plan->vm == vm)
            (plan->vtable->checkLivenessAndVisitChildren ? plan->vtable->checkLivenessAndVisitChildren : JITPlan_checkLivenessAndVisitChildren)(plan, visitor);
    }
    Lock_unlock(&worklist.lock);
    for (uint32_t i = 0; i < mostSlots; i++) {
        JIT_RELEASE_ASSERT(Lock_isHeld(&worklist.slots[i].rightToRun));
        Safepoint *safepoint = worklist.slots[i].safepoint;
        if (safepoint && safepoint->vm == vm)
            Safepoint_checkLivenessAndVisitChildren(safepoint, visitor);
    }
}
void JITWorklist_iterateCodeBlocksForGC(VM *vm, SlotVisitor *visitor, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque)
{
    if (!hasActivePlans(vm))
        return;
    Lock_lock(&worklist.lock);
    FOR_EACH_PLAN(plan) {
        if (plan->vm == vm)
            (plan->vtable->iterateCodeBlocksForGC ? plan->vtable->iterateCodeBlocksForGC : JITPlan_iterateCodeBlocksForGC)(plan, visitor, each, opaque);
    }
    Lock_unlock(&worklist.lock);
}
static void executeConstraint(void *vm, SlotVisitor *visitor) { JITWorklist_visitWeakReferences(vm, visitor); }
static void removeDeadPlans(VM *vm, CollectionScope scope) { (void)scope, JITWorklist_removeDeadPlans(vm); }
static void barrier(void *vm, CodeBlock *codeBlock) { Heap_writeBarrierOwner(vm, &codeBlock->cell); }
/// A compile writes into its CodeBlock without a barrier: the next collection has to look at it again.
static void barrierForCompilingCodeBlocks(VM *vm, CollectionScope scope) { (void)scope, JITWorklist_iterateCodeBlocksForGC(vm, NULL, barrier, vm); }
void JITWorklist_addToHeap(VM *vm)
{
    Heap_addMarkingConstraint(vm, &(MarkingConstraint){ .abbreviatedName = "Jw", .name = "JIT Worklist", .execute = executeConstraint, .opaque_ = vm, .volatility = GreyedByMarking });
    Heap_registerEndOfCollectionPass(End_deadCompilerPlans, removeDeadPlans);
    Heap_registerEndOfCollectionPass(End_barrierForExecutingCodeBlocks, barrierForCompilingCodeBlocks);
}

static uint32_t setMaximum(JITPlanTier tier, uint32_t n)
{
    Lock_lock(&worklist.lock);
    uint32_t before = worklist.maximumNumberOfConcurrentCompilationsPerTier[tier];
    worklist.maximumNumberOfConcurrentCompilationsPerTier[tier] = n;
    publishDemand();
    Lock_unlock(&worklist.lock);
    return before;
}
uint32_t JITWorklist_setMaximumNumberOfConcurrentDFGCompilations(uint32_t n) { return setMaximum(JITPlanTier_DFG, n); }
uint32_t JITWorklist_setMaximumNumberOfConcurrentFTLCompilations(uint32_t n) { return setMaximum(JITPlanTier_FTL, n); }
size_t JITWorklist_queueLength(void)
{
    Lock_lock(&worklist.lock);
    size_t length = queueLength();
    Lock_unlock(&worklist.lock);
    return length;
}
size_t JITWorklist_totalOngoingCompilations(void)
{
    Lock_lock(&worklist.lock);
    size_t total = totalOngoingCompilations();
    Lock_unlock(&worklist.lock);
    return total;
}
void JITWorklist_dump(FILE *out)
{
    Lock_lock(&worklist.lock);
    fprintf(out, "JITWorklist[Queue Length = %u, Map Size = %u, Num Ready = %u, Num Active Threads = %u/%u, Load = %u]\n", queueLength(), worklist.planCount, worklist.readyPlans.size, worklist.numberOfActiveThreads, slotCount(), worklist.totalLoad);
    Lock_unlock(&worklist.lock);
}

void JITWorklist_prepareFork(void)
{
    JITWorklist_suspendAllThreads();
    Lock_lock(&worklist.lock);
    HelperThreadPool_prepareFork();
}
void JITWorklist_parentAfterFork(void)
{
    HelperThreadPool_parentAfterFork();
    Lock_unlock(&worklist.lock);
    JITWorklist_resumeAllThreads();
}
/// Its arena may be half changed by a thread that is gone: nobody gives it back.
static void forgetPlan(JITPlan *plan)
{
    VMPlans *plans = plansOf(plan->vm);
    changeNumberOfReadingPlans(plan, -1);
    removeFromMap(plan);
    if (plan->stage == JITPlanStage_Ready)
        changeNumberOfReadyPlans(plan->vm, -1);
    atomic_fetch_sub_explicit(&plans->numberOfActiveJITPlans, 1, memory_order_relaxed);
    plan->stage = JITPlanStage_Canceled;
    plan->vm = NULL;
}
void JITWorklist_childAfterFork(void)
{
    const void *self = JITPlan_currentThread();
    for (uint32_t i = 0; i < mostSlots; i++) {
        JITWorkerSlot *slot = &worklist.slots[i];
        if (slot->plan && slot->plan->stage != JITPlanStage_Canceled)
            forgetPlan(slot->plan);
        worklist.totalLoad -= slot->planLoad;
        slot->plan = NULL;
        slot->safepoint = NULL;
        slot->planLoad = 0;
        slot->isInUse = false;
    }
    for (uint32_t i = 0; i < numberOfJITPlanTiers; i++)
        worklist.ongoingCompilationsPerTier[i] = 0;
    FOR_EACH_PLAN(plan) {
        if (plan->thread != self)
            forgetPlan(plan);
    }
    removeCancelledFromLists();
    worklist.numberOfActiveThreads = 0;
    worklist.isSuspended = false;
    worklist.isBehindFork = true;
    HelperThreadPool_childAfterFork();
    Lock_unlock(&worklist.lock);
    for (uint32_t i = 0; i < mostSlots; i++)
        Lock_unlock(&worklist.slots[i].rightToRun);
    Lock_unlock(&worklist.suspensionLock);
}
