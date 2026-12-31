/// Border of block 1: compiling beside the program. From the behaviour of jit/JITPlan.h, JITPlanStage.h, JITWorklist.h, JITCompilationKey.h, JITCompilationMode.h,
/// DeferredCompilationCallback.h, BaselineJITPlan.h, runtime/HelperThreadPool.h, dfg/DFGPlan.h (two-clause BSD). Safepoint is in heap.h.
#ifndef LOKMA_PLAN_H
#define LOKMA_PLAN_H
#include "osr.h"

typedef enum JITCompilationMode { InvalidCompilation, JITCompilationMode_Baseline, JITCompilationMode_DFG, JITCompilationMode_UnlinkedDFG, JITCompilationMode_FTL, JITCompilationMode_FTLForOSREntry } JITCompilationMode;
typedef enum JITPlanTier { JITPlanTier_Baseline, JITPlanTier_DFG, JITPlanTier_FTL, numberOfJITPlanTiers } JITPlanTier;
typedef enum JITPlanStage { JITPlanStage_Preparing, JITPlanStage_Compiling, JITPlanStage_Ready, JITPlanStage_Canceled } JITPlanStage;
typedef enum CompilationPath { FailPath, BaselinePath, DFGPath, FTLPath, CancelPath } CompilationPath;
/// UnlinkedCodeBlock for Baseline, the CodeBlock of Baseline for the others.
typedef struct JITCompilationKey { JSCell *codeBlock; uint8_t mode; } JITCompilationKey;

/// compileInThreadImpl, finalize and codeSize have to be there. NULL in any other place is the method of JITPlan itself, JITPlan_<name> below; a method that adds to it calls it.
///
/// `cancel` runs with the lock of the worklist, on the thread of the runtime or of the collector. `destroy` lets go of what the plan holds outside of its arena; JITPlan_deref() then gives back the arena and the
/// plan. It may run on a compiler thread, without the right to run, for a plan that was cancelled at a Safepoint, also after its runtime has ended: it touches no cell, no VM and no memory of the runtime for code.
typedef struct JITPlanMethods {
    /// On a compiler thread, with the right to run. Everything it allocates comes from plan->arena. CancelPath only behind a Safepoint that says so.
    CompilationPath (*compileInThreadImpl)(JITPlan *plan);
    /// On the thread of the runtime, with DeferGC: is all that was desired still true, code into its memory, CodeBlock installed, callback.
    CompilationResult (*finalize)(JITPlan *plan);
    /// Cells of the plan beside codeBlock: at a safepoint, and while the plan waits.
    bool (*checkLivenessAndVisitChildren)(JITPlan *plan, SlotVisitor *visitor);
    bool (*isKnownToBeLiveAfterGC)(JITPlan *plan);
    void (*cancel)(JITPlan *plan), (*destroy)(JITPlan *plan);
    size_t (*codeSize)(const JITPlan *plan);
    /// On the compiler thread, with the right to run and under the lock of the worklist: calls JITPlan_notifyReady(), then forces the counter that waits. It asks nothing of the worklist.
    void (*notifyReady)(JITPlan *plan);
    bool (*isKnownToBeLiveDuringGC)(JITPlan *plan, SlotVisitor *visitor);
    /// Names every CodeBlock that the plan writes to without a barrier. False: the plan is dead.
    bool (*iterateCodeBlocksForGC)(JITPlan *plan, SlotVisitor *visitor, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque);
    /// At the end of a collection that the plan survives, before anything is swept.
    void (*reconcileWeakReferencesAtGCEnd)(JITPlan *plan);
} JITPlanMethods;
extern const JITPlanMethods baselineJITPlanMethods;
/// First in BaselineJITPlan, in DFG::Plan and in the plans of WebAssembly. Made by JITPlan_create() with the size of the whole, zeroed. What stands behind `arena` belongs to the worklist.
struct JITPlan {
    const JITPlanMethods *vtable;
    _Atomic uint32_t refCount;
    uint8_t mode, stage;
    VM *vm;
    CodeBlock *codeBlock;
    struct JITWorkerSlot *workerSlot;
    Arena arena;
    /// When FTL began behind the phases of DFG, by the clock of JITPlan_now(): for reportCompileTimes.
    double timeBeforeFTL;
    struct JITPlanFinalizationTask *mainThreadFinalizationTasks, *lastMainThreadFinalizationTask;
    JITPlan *nextInQueue, *nextInMap;
    uint64_t key;
    uint32_t load;
    const void *thread;
};
/// With one count, which JITWorklist_enqueue() takes over. The CodeBlock has to be known to the collector until then.
JITPlan *JITPlan_create(size_t size, const JITPlanMethods *vtable, JITCompilationMode mode, CodeBlock *codeBlock);
void JITPlan_ref(JITPlan *p), JITPlan_deref(JITPlan *p);
/// What the worklist does with a plan, for tests and for compileSync(): without a slot when it runs on the thread of the runtime.
void JITPlan_compileInThread(JITPlan *p, struct JITWorkerSlot *slot);
/// Runs on the thread of the runtime in runMainThreadFinalizationTasks(), which finalize() calls once the code has its memory. `data` lies on the arena.
void JITPlan_addMainThreadFinalizationTask(JITPlan *p, void (*run)(void *data), void *data);
void JITPlan_runMainThreadFinalizationTasks(JITPlan *p);
void JITPlan_notifyReady(JITPlan *p), JITPlan_cancel(JITPlan *p);
bool JITPlan_isKnownToBeLiveAfterGC(JITPlan *p), JITPlan_isKnownToBeLiveDuringGC(JITPlan *p, SlotVisitor *v), JITPlan_checkLivenessAndVisitChildren(JITPlan *p, SlotVisitor *v);
bool JITPlan_iterateCodeBlocksForGC(JITPlan *p, SlotVisitor *v, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque);
/// True while the plan stands at a Safepoint: then it may not freeze a value or ask a cell.
bool JITPlan_isInSafepoint(const JITPlan *p), JITPlan_safepointKeepsDependenciesLive(const JITPlan *p);
bool JITPlan_computeCompileTimes(const JITPlan *p), JITPlan_reportCompileTimes(const JITPlan *p);
double JITPlan_now(void);
/// How many plans of a runtime live, and how many of them wait for finalize(). Whoever lays out the VM gives the place, zeroed, as with VM_heap().
/// `numberOfReadingPlans`: plans of DFG and FTL that a compiler thread may be working on. Only the thread of the runtime counts, up before the plan is in the queue, down when it is taken back or cancelled. While there is one,
/// HeapBarrierState.mutatorShouldBeFenced is on where the processor reorders stores: births and new butterflies are fenced, since a compiler thread may read through any slot of the program.
typedef struct VMPlans { _Atomic int64_t numberOfActiveJITPlans, numberOfReadyJITPlans; uint32_t numberOfReadingPlans; } VMPlans;
VMPlans *VM_plans(VM *vm);
JITPlanTier JITPlan_tier(const JITPlan *p);
JITCompilationKey JITPlan_key(const JITPlan *p);

/// The first one on the compiler thread: it only forces the counter of `profiledCodeBlock` to trip. The second on the thread of the runtime.
typedef struct DeferredCompilationCallback {
    void (*compilationDidBecomeReadyAsynchronously)(CodeBlock *codeBlock, CodeBlock *profiledDFGCodeBlock, void *context);
    void (*compilationDidComplete)(CodeBlock *codeBlock, CodeBlock *profiledDFGCodeBlock, CompilationResult result, ReoptimizationMode mode, void *context);
} DeferredCompilationCallback;
extern const DeferredCompilationCallback JITToDFGDeferredCompilationCallback;
/// DFG to FTL, part F2.2. General: if the CodeBlock of DFG is no longer its own replacement(), the result is dropped; else install, didInstallFTLCode(), and the counter of the code of DFG by
/// the result. For an entry in a loop, `context` is the trigger of that loop: ready sets it to CompilationDone; success hangs the CodeBlock into the code of DFG (setOSREntryBlock) and sets
/// the trigger of its bytecode index, installs nothing; failure gives up entry in loops for this code (abandonOSREntry) and sets the counter; invalidated only empties osrEntryRetry.
extern const DeferredCompilationCallback ToFTLDeferredCompilationCallback, ToFTLForOSREntryDeferredCompilationCallback;

/// JITWorklist: one for the process, made with the first plan; its threads end when nothing was to do for some time.
typedef enum JITWorklistState { JITWorklist_NotKnown, JITWorklist_Compiling, JITWorklist_Compiled } JITWorklistState;
typedef struct JITWorkerSlot { Lock rightToRun; JITPlan *plan; uint32_t planLoad; Safepoint *safepoint; bool isInUse; } JITWorkerSlot;
/// Takes the count of the caller over. The plan runs on a thread of the pool, and the thread of the runtime only finalizes. Without Options.useConcurrentJIT, or when the host allows no thread, it runs here
/// and now, and the result is that of finalize(). No plan with the same key may be known.
CompilationResult JITWorklist_enqueue(JITPlan *plan);
JITWorklistState JITWorklist_compilationState(VM *vm, JITCompilationKey key);
/// compilationState() == Compiled, and no lock as long as the runtime has nothing ready: for counters that ask often.
bool JITWorklist_isCompiled(VM *vm, JITCompilationKey key);
/// finalize() of everything that is ready, on the thread of the runtime, with the collector deferred and without a lock: it may put new plans in. A key of zeros asks for nothing.
JITWorklistState JITWorklist_completeAllReadyPlansForVM(VM *vm, JITCompilationKey requestedKey);
/// The end of a runtime calls cancelAllPlansForVM() before anything else of it goes: behind it no compiler thread knows the runtime.
void JITWorklist_waitUntilAllPlansForVMAreReady(VM *vm), JITWorklist_completeAllPlansForVM(VM *vm), JITWorklist_cancelAllPlansForVM(VM *vm);
/// Called by Heap, in this order: suspend; mark with visitWeakReferences and iterateCodeBlocksForGC; removeDeadPlans; resume.
void JITWorklist_suspendAllThreads(void), JITWorklist_resumeAllThreads(void);
void JITWorklist_visitWeakReferences(VM *vm, SlotVisitor *visitor);
void JITWorklist_iterateCodeBlocksForGC(VM *vm, SlotVisitor *visitor, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque);
void JITWorklist_removeDeadPlans(VM *vm);
/// Once for a runtime, behind Heap_create(): the constraint "Jw" and the pass End_deadCompilerPlans. The collector itself suspends and resumes (Heap_collect).
void JITWorklist_addToHeap(VM *vm);
uint32_t JITWorklist_setMaximumNumberOfConcurrentDFGCompilations(uint32_t n), JITWorklist_setMaximumNumberOfConcurrentFTLCompilations(uint32_t n);
size_t JITWorklist_queueLength(void), JITWorklist_totalOngoingCompilations(void);

/// HelperThreadPool (its inside: jsc/runtime/HelperThreadPool.h). A host of lokma-core sets the limit for the whole process, 0 for none, or lends threads: then requestThread() has to bring `run(worker)` onto a
/// thread of its own, never onto that of a runtime and never at once, and `run` returns when nothing is left to do. Without requestThread the threads are our own, at most as many. Before the first plan;
/// NULL is the usual way again.
typedef struct HelperThreadPoolHost { uint32_t maxConcurrency; void *context; void (*requestThread)(void *context, void (*run)(void *worker), void *worker); } HelperThreadPoolHost;
void HelperThreadPool_setHost(const HelperThreadPoolHost *host);
/// The outermost entry into a runtime and its end: while several run, each compiler thread takes a core from one of them.
void HelperThreadPool_didEnterVM(void), HelperThreadPool_didExitVM(void);
/// Registered with pthread_atfork at the first plan. Before fork() all compilers stand at a Safepoint or have no work, as for a collection. The child has no thread: plans that ran are cancelled and their memory
/// stays with the child, as does that of plans of runtimes on other threads; plans of the runtime that forked wait, and threads begin when it next asks the worklist.
void JITWorklist_prepareFork(void), JITWorklist_parentAfterFork(void), JITWorklist_childAfterFork(void);

/// The way from each tier up. The interpreter calls this one, Baseline operationOptimize and operationTryOSREnterAtCatchAndValueProfile (operations.h), DFG its own (block 3).
bool LLInt_jitCompileAndSetHeuristics(VM *vm, CodeBlock *codeBlock, bool countedAtLoop);
/// std::optional<JSValue>. ValueEmpty is a value too: a `let` that has none yet. Nothing known is `hasValue` false.
typedef struct OptionalJSValue { JSValue value; bool hasValue; } OptionalJSValue;
/// Block 3 gives these, DFG::compile, for DFG and FTL alike. `mustHandleValues`: arguments with `this`, then locals. operationOptimize copies the frame without asking what lives, only locals 0 to 3 (saved
/// registers) have no value. Dead ones may be any word: Plan::cleanMustHandleValuesIfNecessary takes them out by the liveness of `codeBlock->alternative` at the entry, once, under a lock of
/// its own, before the first reader: the collector that visits the plan, or the injection of predictions on the compiler thread.
CompilationResult DFG_compile(VM *vm, CodeBlock *codeBlock, CodeBlock *profiledDFGCodeBlock, JITCompilationMode mode, BytecodeIndex osrEntryBytecodeIndex, const OptionalJSValue *mustHandleValues, uint32_t mustHandleValueCount, const DeferredCompilationCallback *callback, void *callbackContext);
typedef enum CapabilityLevel { CannotCompile, CanCompile, CanCompileAndInline, CapabilityLevelNotSet } CapabilityLevel;
CapabilityLevel DFG_capabilityLevel(CodeBlock *codeBlock);
#endif
