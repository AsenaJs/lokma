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
} JITPlanMethods;
extern const JITPlanMethods baselineJITPlanMethods;
/// First in BaselineJITPlan, in DFG::Plan and in the plans of WebAssembly.
struct JITPlan {
    const JITPlanMethods *vtable;
    _Atomic uint32_t refCount;
    uint8_t mode, stage;
    VM *vm;
    CodeBlock *codeBlock;
    struct JITWorkerSlot *workerSlot;
    Arena arena;
    JITPlan *nextInQueue;
};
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
/// Without Options.useConcurrentJIT the plan runs here and now, and the result is that of finalize().
CompilationResult JITWorklist_enqueue(JITPlan *plan);
JITWorklistState JITWorklist_compilationState(VM *vm, JITCompilationKey key);
JITWorklistState JITWorklist_completeAllReadyPlansForVM(VM *vm, JITCompilationKey requestedKey);
void JITWorklist_waitUntilAllPlansForVMAreReady(VM *vm), JITWorklist_completeAllPlansForVM(VM *vm), JITWorklist_cancelAllPlansForVM(VM *vm);
/// Called by Heap, in this order: suspend; mark with visitWeakReferences and iterateCodeBlocksForGC; removeDeadPlans; resume.
void JITWorklist_suspendAllThreads(void), JITWorklist_resumeAllThreads(void);
void JITWorklist_visitWeakReferences(SlotVisitor *visitor), JITWorklist_iterateCodeBlocksForGC(SlotVisitor *visitor, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque);
void JITWorklist_removeDeadPlans(VM *vm);

/// HelperThreadPool. A host of lokma-core sets the limit, 0 for none, or lends threads: then `run` is called on one of its own and returns when the queue is empty.
typedef struct HelperThreadPoolHost { uint32_t maxConcurrency; void *context; void (*requestThread)(void *context, void (*run)(void *pool), void *pool); } HelperThreadPoolHost;
void HelperThreadPool_setHost(const HelperThreadPoolHost *host);
/// pthread_atfork: before fork() all workers stand at a point without locks; in the child there are none, waiting plans stay, running ones are cancelled.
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
