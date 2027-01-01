/// Exceptions and stops. After runtime/VMTraps.cpp, Exception.cpp and the part of VM.cpp that throws (two-clause and three-clause BSD). The signals are in VMTrapsSignals.c. The
/// debugger is left out.
#include "ExceptionsWanted.h"
#include "Watchdog.h"
#include "HeapInternals.h"
#include "JSCell.h"
#include "doors.h"

extern const ClassInfo Exception_info;
extern const TypeInfo Exception_typeInfo;
extern const HeapCellType Exception_heapCellType;
/// Options::exceptionStackTraceLimit.
enum { exceptionStackTraceLimit = 100 };

void Exception_visitChildren(JSCell *cell, SlotVisitor *v)
{
    const Exception *e = (const Exception *)(const void *)cell;
    SlotVisitor_appendBarrier(v, &e->value);
    for (uint32_t i = 0; i < e->stackSize; i++) {
        SlotVisitor_appendCell(v, e->stack[i].codeBlock);
        SlotVisitor_appendCell(v, e->stack[i].callee);
    }
    SlotVisitor_reportExtraMemoryVisited(v, e->stackSize * sizeof(StackFrame));
}
void Exception_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    free(((Exception *)(void *)cell)->stack);
}

static StackFrame *captureStack(VM *vm, uint32_t *size)
{
    StackFrame frames[exceptionStackTraceLimit];
    uint32_t count = 0;
    CallFrame *top = VM_fields(vm)->topCallFrame;
    *size = 0;
    if (!top)
        return NULL;
    StackVisitor visitor;
    StackVisitor_begin(&visitor, vm, top);
    for (bool isThere = visitor.callFrame != NULL; isThere && count < exceptionStackTraceLimit; isThere = StackVisitor_next(&visitor)) {
        if (CallFrame_isZombieFrame(visitor.callFrame, vm))
            continue;
        frames[count++] = (StackFrame){ visitor.codeBlock, visitor.callee & NotCellMask ? NULL : (JSCell *)(uintptr_t)visitor.callee, visitor.bytecodeIndex };
    }
    if (!count)
        return NULL;
    StackFrame *stack = malloc(count * sizeof *stack);
    if (!stack)
        crashBecauseMemoryIsExhausted("a stack trace");
    memcpy(stack, frames, count * sizeof *stack);
    *size = count;
    return stack;
}

/// The frames are captured first: they lie on the machine stack until this function returns, so the birth of the cell does not lose them, and behind it nothing allocates.
Exception *Exception_create(VM *vm, JSValue thrownValue, StackCaptureAction action)
{
    VMTraps *traps = VM_traps(vm);
    uint32_t size = 0;
    StackFrame *stack = action == StackCaptureAction_CaptureStack ? captureStack(vm, &size) : NULL;
    LocalAllocator *allocator = &traps->exceptionSpace.localAllocator;
    Exception *e = LocalAllocator_allocate(vm, allocator, allocator->freeList.cellSize, AllocationFailureMode_Assert);
    JSCell_initialize(&e->cell, traps->exceptionStructure);
    WriteBarrier_initialize(&e->value, thrownValue);
    e->stack = stack;
    e->stackSize = size;
    if (size)
        Heap_reportExtraMemoryAllocated(vm, &e->cell, size * sizeof *stack);
    ensureStillAlive(JSValue_isCell(thrownValue) ? JSValue_asCell(thrownValue) : NULL);
    ensureStillAlive(e);
    return JSCell_finishCreation(vm, e);
}

void VMTraps_initialize(VM *vm, JSValue terminationValue)
{
    VMTraps *traps = VM_traps(vm);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&traps->exceptionSpace, space, "Exception", &Exception_heapCellType, sizeof(Exception), &space->defaultAllocator);
    traps->exceptionStructure = Structure_create(vm, NULL, ValueNull, Exception_typeInfo, &Exception_info, 0, 0);
    traps->terminationException = Exception_create(vm, terminationValue, StackCaptureAction_DoNotCaptureStack);
}
void VMTraps_visit(VM *vm, SlotVisitor *v)
{
    const VMTraps *traps = VM_traps(vm);
    SlotVisitor_appendCell(v, traps->exceptionStructure);
    SlotVisitor_appendCell(v, traps->terminationException);
}
void VMTraps_willDestroyVM(VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    Lock_lock(&traps->lock);
    traps->isShuttingDown = true;
    while (traps->isSenderScheduled)
        Condition_wait(&traps->senderIsDone, &traps->lock);
    Lock_unlock(&traps->lock);
}

/// requestThreadStopIfNeeded, cancelThreadStopIfNeeded: with a bit set every prologue takes its slow way. Under the lock.
static void updateThreadStopRequest(VM *vm)
{
    VMFields *fields = VM_fields(vm);
    void *limit = VMTraps_needHandling(vm, VMTraps_AsyncEvents) ? (void *)UINTPTR_MAX : fields->softStackLimit;
    atomic_store_explicit(&fields->trapAwareSoftStackLimit, limit, memory_order_relaxed);
}
void VMTraps_setSoftStackLimit(VM *vm, void *limit)
{
    VMTraps *traps = VM_traps(vm);
    Lock_lock(&traps->lock);
    VM_fields(vm)->softStackLimit = limit;
    updateThreadStopRequest(vm);
    Lock_unlock(&traps->lock);
}
static void fireTrapLocked(VM *vm, uint32_t trap)
{
    atomic_fetch_or_explicit(&VM_fields(vm)->trapBits, trap, memory_order_release);
    updateThreadStopRequest(vm);
#ifdef LOKMA_DFG
    VMTraps_notifySender(vm);
#endif
}

void VMTraps_fireTrap(VM *vm, uint32_t trap)
{
    VMTraps *traps = VM_traps(vm);
    RELEASE_ASSERT(trap && !(trap & ~VMTraps_AsyncEvents));
    Lock_lock(&traps->lock);
    if (!traps->isShuttingDown)
        fireTrapLocked(vm, trap);
    Lock_unlock(&traps->lock);
}
static void clearTrapLocked(VM *vm, uint32_t trap)
{
    atomic_fetch_and_explicit(&VM_fields(vm)->trapBits, ~trap, memory_order_relaxed);
    updateThreadStopRequest(vm);
}
void VMTraps_clearTrap(VM *vm, uint32_t trap)
{
    VMTraps *traps = VM_traps(vm);
    Lock_lock(&traps->lock);
    clearTrapLocked(vm, trap);
    Lock_unlock(&traps->lock);
}
void VM_notifyNeedTermination(VM *vm, TerminationReason reason)
{
    VMTraps *traps = VM_traps(vm);
    Lock_lock(&traps->lock);
    if (!traps->isShuttingDown) {
        uint8_t none = Termination_None;
        atomic_compare_exchange_strong_explicit(&traps->terminationReason, &none, reason, memory_order_relaxed, memory_order_relaxed);
        fireTrapLocked(vm, NeedTermination);
    }
    Lock_unlock(&traps->lock);
}

static uint32_t takeTopPriorityTrap(VM *vm, uint32_t mask)
{
    VMTraps *traps = VM_traps(vm);
    _Atomic uint32_t *bits = &VM_fields(vm)->trapBits;
    Lock_lock(&traps->lock);
    uint32_t wanted = atomic_load_explicit(bits, memory_order_acquire) & mask, event = wanted & -wanted;
    atomic_fetch_and_explicit(bits, ~event, memory_order_relaxed);
    Lock_unlock(&traps->lock);
    return event;
}
static void setTerminationValue(VM *vm, JSValue value)
{
    Exception *e = VM_traps(vm)->terminationException;
    WriteBarrier_set(vm, &e->value, e, value);
}
void VM_terminate(JSGlobalObject *ctx, TerminationReason reason)
{
    VM *vm = JSGlobalObject_vm(ctx);
    VMTraps *traps = VM_traps(vm);
    uint8_t none = Termination_None;
    atomic_compare_exchange_strong_explicit(&traps->terminationReason, &none, reason, memory_order_relaxed, memory_order_relaxed);
    traps->hasTerminationRequest = true;
    if (traps->suspendedTerminationException)
        return;
    JSValue value = VM_makeTerminationValue(ctx);
    setTerminationValue(vm, value);
    Heap_unprotect(vm, value);
    if (!traps->deferTerminationCount)
        VM_throwTerminationException(vm);
}
/// NeedMemoryError, an owed error for memory, is served last, behind a termination. While the heap is deferred it stays.
static bool serveTraps(JSGlobalObject *ctx, VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    uint32_t mask = VMTraps_AsyncEvents & ~(traps->deferTerminationCount ? (uint32_t)NeedTermination : 0);
    for (;;) {
        uint32_t event = takeTopPriorityTrap(vm, mask);
        switch (event) {
        case 0:
            return true;
        case NeedTermination:
            VM_terminate(ctx, Termination_Requested);
            return true;
        case NeedWatchdogCheck:
            if (traps->shouldTerminate && traps->shouldTerminate(traps->shouldTerminateOpaque, ctx)) {
                VM_terminate(ctx, Termination_Watchdog);
                return true;
            }
            if (VM_fields(vm)->exception)
                return true;
            break;
        case NeedMemoryError:
            if (!traps->limit.needsOutOfMemoryError)
                break;
            if (Heap_isDeferred(vm))
                return false;
            if (Heap_throwOwedOutOfMemoryError(ctx))
                return true;
            break;
        case NeedStopTheWorld:
            Heap_collectNow(vm, CollectionScope_Full);
            break;
        case NeedShellTimeoutCheck:
        case NeedDebuggerBreak:
            break;
        }
    }
}
void VMTraps_handleTraps(JSGlobalObject *ctx, CallFrame *frame)
{
    VM *vm = JSGlobalObject_vm(ctx);
    VMTraps *traps = VM_traps(vm);
    VM_fields(vm)->topCallFrame = frame;
    if (traps->trapsDeferred || VM_fields(vm)->exception)
        return;
#ifdef LOKMA_DFG
    VMTraps_jettisonCodeWithBreakpoints(vm);
#endif
    bool isServed = serveTraps(ctx, vm);
    Lock_lock(&traps->lock);
    if (!isServed)
        atomic_fetch_or_explicit(&VM_fields(vm)->trapBits, NeedMemoryError, memory_order_relaxed);
    updateThreadStopRequest(vm);
    Lock_unlock(&traps->lock);
}

void VMTraps_deferTermination(VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    if (traps->deferTerminationCount++ || !VM_hasPendingTerminationException(vm))
        return;
    VM_clearException(vm);
    traps->suspendedTerminationException = true;
}
void VMTraps_undoDeferTermination(VM *vm, bool forAWhile)
{
    VMTraps *traps = VM_traps(vm);
    RELEASE_ASSERT(traps->deferTerminationCount);
    if (--traps->deferTerminationCount)
        return;
    if (!forAWhile) {
        Lock_lock(&traps->lock);
        if (VMTraps_needHandling(vm, NeedTermination)) {
            clearTrapLocked(vm, NeedTermination);
            traps->hasTerminationRequest = true;
        }
        Lock_unlock(&traps->lock);
    }
    if (!traps->hasTerminationRequest)
        return;
    if (traps->suspendedTerminationException || !forAWhile) {
        traps->suspendedTerminationException = false;
        VM_throwTerminationException(vm);
    } else
        VMTraps_fireTrap(vm, NeedTermination);
}

static void setException(VM *vm, Exception *e)
{
    VMFields *fields = VM_fields(vm);
    fields->exception = fields->lastException = &e->cell;
    atomic_fetch_or_explicit(&fields->trapBits, NeedExceptionHandling, memory_order_relaxed);
}
bool VM_isTerminationException(VM *vm, const JSCell *exception) { return exception && exception == &VM_traps(vm)->terminationException->cell; }
bool VM_hasPendingTerminationException(VM *vm) { return VM_isTerminationException(vm, VM_fields(vm)->exception); }
void VM_throwTerminationException(VM *vm)
{
    RELEASE_ASSERT(VM_traps(vm)->hasTerminationRequest);
    setException(vm, VM_traps(vm)->terminationException);
}
Exception *VM_throwException(JSGlobalObject *ctx, JSValue value)
{
    VM *vm = JSGlobalObject_vm(ctx);
    if (VM_hasPendingTerminationException(vm))
        return VM_traps(vm)->terminationException;
    Exception *e = JSValue_isCell(value) && JSCell_classInfo(JSValue_asCell(value)) == &Exception_info ? (Exception *)(void *)JSValue_asCell(value) : NULL;
    if (!e && JS_IsUncatchableError(value)) {
        VM_traps(vm)->hasTerminationRequest = true;
        setTerminationValue(vm, value);
        VM_throwTerminationException(vm);
        return VM_traps(vm)->terminationException;
    }
    if (!e)
        e = Exception_create(vm, value, StackCaptureAction_CaptureStack);
    setException(vm, e);
    return e;
}
void VM_clearException(VM *vm)
{
    VM_fields(vm)->exception = NULL;
    atomic_fetch_and_explicit(&VM_fields(vm)->trapBits, ~(uint32_t)NeedExceptionHandling, memory_order_relaxed);
}
bool VM_tryClearException(VM *vm)
{
    if (VM_hasPendingTerminationException(vm))
        return false;
    VM_clearException(vm);
    return true;
}
static TerminationReason clearTerminationRequest(VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    if (VM_hasPendingTerminationException(vm))
        VM_clearException(vm);
    setTerminationValue(vm, ValueUndefined);
    traps->hasTerminationRequest = traps->suspendedTerminationException = false;
    Lock_lock(&traps->lock);
    TerminationReason reason = atomic_exchange_explicit(&traps->terminationReason, Termination_None, memory_order_relaxed);
    clearTrapLocked(vm, NeedTermination);
    Lock_unlock(&traps->lock);
    return reason;
}
void VM_clearTerminationRequest(VM *vm)
{
    clearTerminationRequest(vm);
}

bool VM_hasExceptionsAfterHandlingTraps(JSGlobalObject *ctx)
{
    VM *vm = JSGlobalObject_vm(ctx);
    if (!VMTraps_needHandling(vm, VMTraps_AllEvents))
        return false;
    if (VMTraps_needHandling(vm, VMTraps_AsyncEvents))
        VMTraps_handleTraps(ctx, VM_fields(vm)->topCallFrame);
    return VM_fields(vm)->exception;
}
/// RETURN_IF_EXCEPTION of an operation: compiled code that asks nobody hears of a stop behind each call to C.
bool VM_hasExceptionsInOperation(VM *vm);
bool VM_hasExceptionsInOperation(VM *vm)
{
    VMFields *fields = VM_fields(vm);
    if (!fields->exception && fields->topCallFrame && VMTraps_needHandling(vm, VMTraps_AsyncEvents)) {
        JSGlobalObject *ctx = CallFrame_globalObjectOfClosestCodeBlock(vm, fields->topCallFrame, NULL);
        if (ctx)
            VMTraps_handleTraps(ctx, fields->topCallFrame);
    }
    return fields->exception;
}
/// Behind a function in C, with a trap or an exception. `owned` is given back when an exception is on its way.
JSValue VM_nativeFunctionReturned(VM *vm, JSValue owned);
JSValue VM_nativeFunctionReturned(VM *vm, JSValue owned)
{
    if (VM_fields(vm)->exception)
        return ValueEmpty;
    if (!VM_hasExceptionsInOperation(vm))
        return owned;
    Heap_unprotect(vm, owned);
    return ValueEmpty;
}
void VMTraps_exitedVM(VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    if (VMTraps_needHandling(vm, NeedTermination))
        return;
    traps->hasTerminationRequest = traps->suspendedTerminationException = false;
}

static void throwRangeError(JSGlobalObject *ctx, const char *message) { VM_throwException(ctx, JSValue_fromCell(ErrorInstance_create(ctx, ErrorType_RangeError, message, strlen(message)))); }
void throwStackOverflowError(JSGlobalObject *ctx) { throwRangeError(ctx, "Maximum call stack size exceeded."); }
void throwOutOfMemoryError(JSGlobalObject *ctx) { throwRangeError(ctx, "Out of memory"); }

bool js_has_exception(const VM *vm) { return VM_fields((VM *)(uintptr_t)vm)->exception; }
JSValue js_exception_get(const VM *vm)
{
    const JSCell *e = VM_fields((VM *)(uintptr_t)vm)->exception;
    return e ? WriteBarrier_get(&((const Exception *)(const void *)e)->value) : ValueEmpty;
}
JSValue js_exception_take(VM *vm)
{
    JSValue value = js_exception_get(vm);
    Heap_protect(vm, value);
    VM_clearException(vm);
    return value;
}
JSValue VM_takeExceptionForHost(JSGlobalObject *ctx)
{
    VM *vm = JSGlobalObject_vm(ctx);
    bool termination = VM_hasPendingTerminationException(vm);
    JSValue value = js_exception_take(vm);
    if (!termination)
        return value;
    TerminationReason reason = clearTerminationRequest(vm);
    if (value == ValueUndefined)
        value = VM_makeTerminationValue(ctx);
    if (!VM_isEntered(vm)) {
        if (VM_watchdog(vm))
            Watchdog_hostHasStopped(VM_watchdog(vm));
        return value;
    }
    if (reason == Termination_Watchdog)
        Watchdog_askNow(vm);
    else
        VM_notifyNeedTermination(vm, Termination_Requested);
    return value;
}
void js_exception_set(JSGlobalObject *ctx, JSValue owned)
{
    VM_throwException(ctx, owned);
    Heap_unprotect(JSGlobalObject_vm(ctx), owned);
}
