/// Exceptions, stops and the limit of a runtime. After runtime/VMTraps.h, Exception.h, VM.cpp (throwException, termination), ExceptionHelpers.h and runtime/OwedOutOfMemoryError.h (all
/// two-clause and three-clause BSD). The driver puts a VMTraps into the runtime and gives VM_traps().
#ifndef LOKMA_VM_TRAPS_H
#define LOKMA_VM_TRAPS_H
#include "code_block.h"
#include "MarkedSpace.h"

/// StackFrame: one line of a stack trace. `codeBlock` is NULL for a function in C. Line and column are worked out when somebody asks.
typedef struct StackFrame { CodeBlock *codeBlock; JSCell *callee; uint32_t bytecodeIndex; } StackFrame;
/// What is on its way. `value` is what the script threw and stands right behind the head: `catch` reads it there.
typedef struct Exception {
    JSCell cell;
    WriteBarrier value;
    StackFrame *stack;
    uint32_t stackSize;
} Exception;
_Static_assert(offsetof(Exception, value) == sizeof(JSCell), "LLInt_exceptionValueOffset");
typedef enum StackCaptureAction { StackCaptureAction_CaptureStack, StackCaptureAction_DoNotCaptureStack } StackCaptureAction;
Exception *Exception_create(VM *vm, JSValue thrownValue, StackCaptureAction action);

typedef enum TerminationReason { Termination_None, Termination_Requested, Termination_Watchdog, Termination_OutOfMemory } TerminationReason;
/// VMTraps, and of VM.h what belongs to a termination. `lock` guards the bits and the limit that prologues compare with; any thread takes it.
typedef struct VMTraps {
    Lock lock;
    /// SignalSender, under the lock: work for it stands in the queue. `isAskedOften`: a host wants to be asked again and again, so its optimized code polls.
    bool isSenderScheduled;
    Condition senderIsDone;
    _Atomic bool hasInstalledBreakpoints, isAskedOften;
    bool isShuttingDown, trapsDeferred, hasTerminationRequest, suspendedTerminationException;
    _Atomic uint8_t terminationReason;
    uint32_t deferTerminationCount;
    /// Made with the runtime, so that a stop needs no memory. Roots, with `exceptionStructure`: VMTraps_visit().
    Exception *terminationException;
    Structure *exceptionStructure;
    IsoSubspace exceptionSpace;
    /// Watchdog::shouldTerminate. NULL: nobody watches, the bit is let go.
    bool (*shouldTerminate)(void *opaque, JSGlobalObject *ctx);
    void *shouldTerminateOpaque;
    HeapLimit limit;
    /// The bookkeeping of HeapLimit.c.
    uint64_t edenCollectionsWhenLastFull;
    bool isThrowingOutOfMemoryError, hasCollectedAtPoll;
} VMTraps;
VMTraps *VM_traps(VM *vm);
/// VMTrapsSignals.c. The first with each runtime: takes SIGPWR (not on macOS), SIGSEGV and SIGBUS unless Options.usePollingTraps is set; a host that forbids signals sets that before its first runtime.
void VMTraps_initializeSignals(void);
bool VMTraps_usesSignals(void);
#ifdef LOKMA_DFG
void VMTraps_notifySender(VM *vm), VMTraps_jettisonCodeWithBreakpoints(VM *vm);
#endif

/// Behind VMStructures_initialize(). `terminationValue` is what a host reads out of a termination.
void VMTraps_initialize(VM *vm, JSValue terminationValue);
void VMTraps_visit(VM *vm, SlotVisitor *v);
void VMTraps_willDestroyVM(VM *vm);
/// VM::updateStackLimits: the only one who writes the two limits of VMFields.
void VMTraps_setSoftStackLimit(VM *vm, void *limit);
void VMTraps_clearTrap(VM *vm, uint32_t trap);
static inline bool VMTraps_needHandling(VM *vm, uint32_t mask) { return atomic_load_explicit(&VM_fields(vm)->trapBits, memory_order_relaxed) & mask; }
/// Any thread. The script ends at its next question; no handler of a script sees it.
void VM_notifyNeedTermination(VM *vm, TerminationReason reason);
/// DeferTermination: the host finishes its work. `forAWhile`: a termination waits for the next question, else it is thrown at once when the last one ends.
void VMTraps_deferTermination(VM *vm), VMTraps_undoDeferTermination(VM *vm, bool forAWhile);

/// The one way in: `value` may be an Exception, which goes on with the stack that it has. A termination on its way stays.
Exception *VM_throwException(JSGlobalObject *ctx, JSValue value);
void VM_throwTerminationException(VM *vm);
/// Ends the script here, on the thread of the runtime and with no exception on its way.
void VM_terminate(JSGlobalObject *ctx, TerminationReason reason);
/// The outermost end of a script (VM::executeEntryScopeServicesOnExit): a termination that nobody has served yet stays.
void VMTraps_exitedVM(VM *vm);
/// What JS_GetException() gives for a termination: an error with the mark "uncatchable", undefined without memory. Body: doors/stops.c.
JSValue VM_makeTerminationValue(JSGlobalObject *ctx);
/// RETURN_IF_EXCEPTION, for loops in C: whether an exception is on its way, and a trap that somebody has fired is served first. It may collect.
bool VM_hasExceptionsAfterHandlingTraps(JSGlobalObject *ctx);
bool VM_isTerminationException(VM *vm, const JSCell *exception);
bool VM_hasPendingTerminationException(VM *vm);
void VM_clearException(VM *vm);
/// False, and it stays: a termination.
bool VM_tryClearException(VM *vm);
/// The host has taken the stop: the runtime may be entered again.
void VM_clearTerminationRequest(VM *vm);
JSValue VM_takeExceptionForHost(JSGlobalObject *ctx);

void throwStackOverflowError(JSGlobalObject *ctx), throwOutOfMemoryError(JSGlobalObject *ctx);

/// JS_SetMemoryLimit, 0 for none; and what Heap_updateAllocationLimits() may let the heap grow to.
void Heap_setLimit(VM *vm, size_t limit);
size_t Heap_limitedHeapSize(VM *vm, size_t size, size_t wanted);
#endif
