/// How optimized code is stopped that asks nobody. After the SignalSender, tryInstallTrapBreakpoints and the fault handler of runtime/VMTraps.cpp and installVMTrapBreakpoints of
/// dfg/DFGCommonData.cpp (two-clause BSD). A halt goes over every invalidation point of the code that runs; the handler of its fault throws the code away, which turns the halts into jumps to the exits,
/// and the thread goes on in Baseline, which asks. Interpreter and Baseline are never touched.
#include "VMTraps.h"
#include <pthread.h>

static bool usesSignals;
static pthread_once_t signalsOnce = PTHREAD_ONCE_INIT;
bool VMTraps_usesSignals(void) { return usesSignals && !Options.usePollingTraps; }

#ifdef LOKMA_DFG
#include "Watchdog.h"
#include "CodeLife.h"
#include "DFGPlan.h"
#include "ExecutableAllocator.h"
#include "../wtf/Signals.h"

void MacroAssembler_replaceWithVMHalt(void *label);
Thread *VM_ownerThread(VM *vm);

#ifdef LOKMA_JIT_TESTS
/// Evidence for the tests: how often halts were written, and how often a thread met one.
_Atomic uint32_t VMTraps_haltsWritten, VMTraps_haltsMet;
#define EVIDENCE(counter) atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed)
#else
#define EVIDENCE(counter) ((void)0)
#endif

static Lock pcCodeBlockMapLock;
/// JavaScriptCore has a map from each place to its CodeBlock. Few codes have halts at a time, so here is the list of these codes, and a fault looks through their places.
static CodeBlockList codesWithHalts;

void DFGCommonData_installVMTrapBreakpoints(DFGCommonData *d, CodeBlock *owner)
{
    Lock_lock(&pcCodeBlockMapLock);
    if (d->isStillValid && !d->hasVMTrapsBreakpointsInstalled) {
        codesWithHalts.data = CodeLife_grown(codesWithHalts.data, &codesWithHalts.capacity, codesWithHalts.count, sizeof *codesWithHalts.data);
        codesWithHalts.data[codesWithHalts.count++] = owner;
        d->hasVMTrapsBreakpointsInstalled = true;
        EVIDENCE(VMTraps_haltsWritten);
        for (uint32_t i = 0; i < d->jumpReplacementCount; i++)
            MacroAssembler_replaceWithVMHalt(d->jumpReplacements[i].source);
    }
    Lock_unlock(&pcCodeBlockMapLock);
}
void DFGCommonData_forgetVMTrapBreakpoints(DFGCommonData *d)
{
    if (!d->hasVMTrapsBreakpointsInstalled)
        return;
    Lock_lock(&pcCodeBlockMapLock);
    for (uint32_t i = 0; i < codesWithHalts.count; i++) {
        if (JITCode_dfgCommon(codesWithHalts.data[i]->jitCode) != d)
            continue;
        codesWithHalts.data[i] = codesWithHalts.data[--codesWithHalts.count];
        break;
    }
    d->hasVMTrapsBreakpointsInstalled = false;
    Lock_unlock(&pcCodeBlockMapLock);
}
static CodeBlock *codeBlockForVMTrapPC(const void *pc)
{
    CodeBlock *found = NULL;
    Lock_lock(&pcCodeBlockMapLock);
    for (uint32_t i = 0; i < codesWithHalts.count && !found; i++) {
        const DFGCommonData *d = JITCode_dfgCommon(codesWithHalts.data[i]->jitCode);
        for (uint32_t k = 0; k < d->jumpReplacementCount && !found; k++)
            found = d->jumpReplacements[k].source == pc ? codesWithHalts.data[i] : NULL;
    }
    Lock_unlock(&pcCodeBlockMapLock);
    return found;
}

/// Code that polls has no need of it: here also what JavaScriptCore calls unlinked.
static bool canInstallVMTrapBreakpoints(CodeBlock *code)
{
    return JITCode_isOptimizingJIT(CodeBlock_jitType(code)) && !JITCode_dfgCommon(code->jitCode)->isUnlinked && !JITCode_dfgCommon(code->jitCode)->usesPollingTraps;
}
static bool hasInstalledVMTrapsBreakpoints(CodeBlock *code)
{
    if (!canInstallVMTrapBreakpoints(code))
        return false;
    const DFGCommonData *d = JITCode_dfgCommon(code->jitCode);
    return d->isStillValid && d->hasVMTrapsBreakpointsInstalled;
}

static bool jettisonCodeWithBreakpoints(VM *vm, const CodeBlock *current)
{
    CodeLife *life = *VM_codeLife(vm);
    bool sawCurrent = false;
    Lock_lock(&life->codeBlocksLock);
    for (uint32_t i = 0; i < life->codeBlocks.count; i++) {
        CodeBlock *code = life->codeBlocks.data[i];
        if (!hasInstalledVMTrapsBreakpoints(code))
            continue;
        sawCurrent |= code == current;
        CodeBlock_jettison(code, JettisonDueToVMTraps, DontCountReoptimization, NULL);
    }
    atomic_store_explicit(&VM_traps(vm)->hasInstalledBreakpoints, false, memory_order_relaxed);
    Lock_unlock(&life->codeBlocksLock);
    return sawCurrent;
}
void VMTraps_jettisonCodeWithBreakpoints(VM *vm)
{
    if (atomic_load_explicit(&VM_traps(vm)->hasInstalledBreakpoints, memory_order_relaxed))
        jettisonCodeWithBreakpoints(vm, NULL);
}

/// On the thread of the runtime, which stands in compiled code and so holds no lock and is in no malloc().
static bool handleAccessFault(const PlatformRegisters *registers)
{
    if (!isJITPC(registers->instructionPointer))
        return false;
    CodeBlock *current = codeBlockForVMTrapPC(registers->instructionPointer);
    if (!current)
        return false;
    bool sawCurrent = jettisonCodeWithBreakpoints(current->vm, current);
    RELEASE_ASSERT(sawCurrent);
    EVIDENCE(VMTraps_haltsMet);
    return true;
}
static bool isSaneFrame(const CallFrame *frame, const CallFrame *calleeFrame, const void *entryFrame, StackBounds bounds)
{
    return (const void *)frame < entryFrame && calleeFrame < frame && !((uintptr_t)frame % sizeof(void *)) && StackBounds_contains(bounds, frame);
}
typedef struct TrapMessage { VM *vm; Thread *thread; } TrapMessage;
/// Runs while the thread of the runtime stands. Unless that one is in compiled code it may hold any lock, also the one of malloc(): then nothing is done, and the sender comes again.
static void tryInstallTrapBreakpoints(void *opaque, const PlatformRegisters *registers)
{
    const TrapMessage *m = opaque;
    VM *vm = m->vm;
    if (!isJITPC(registers->instructionPointer) || VM_ownerThread(vm) != m->thread || !VM_isEntered(vm))
        return;
    CodeLife *life = *VM_codeLife(vm);
    if (!life || !Lock_tryLock(&life->codeBlocksLock))
        return;
    StackBounds bounds = Thread_stack(m->thread);
    struct EntryFrame *entryFrame = VM_fields(vm)->topEntryFrame;
    CallFrame *callFrame = registers->framePointer, *calleeFrame = (CallFrame *)bounds.end;
    CodeBlock *found = NULL;
    while (callFrame && entryFrame && isSaneFrame(callFrame, calleeFrame, entryFrame, bounds)) {
        if (CodeBlockSet_contains(life, callFrame->codeBlock)) {
            found = callFrame->codeBlock;
            break;
        }
        calleeFrame = callFrame;
        callFrame = CallFrame_callerFrame(callFrame, &entryFrame);
    }
    VMTraps *traps = VM_traps(vm);
    if (found && canInstallVMTrapBreakpoints(found) && Lock_tryLock(&traps->lock)) {
        if (VMTraps_needHandling(vm, VMTraps_AsyncEvents) && !hasInstalledVMTrapsBreakpoints(found)) {
            DFGCommonData_installVMTrapBreakpoints(JITCode_dfgCommon(found->jitCode), found);
            atomic_store_explicit(&traps->hasInstalledBreakpoints, true, memory_order_relaxed);
        }
        Lock_unlock(&traps->lock);
    }
    Lock_unlock(&life->codeBlocksLock);
}

enum { timeBetweenSignals = 1000000 };
static void sendSignal(void *opaque)
{
    VM *vm = opaque;
    VMTraps *traps = VM_traps(vm);
    TrapMessage message = { .vm = vm };
    Lock_lock(&traps->lock);
    if (!traps->isShuttingDown && VMTraps_needHandling(vm, VMTraps_AsyncEvents) && VM_isEntered(vm))
        message.thread = VM_ownerThread(vm);
    if (message.thread)
        Thread_ref(message.thread);
    else {
        traps->isSenderScheduled = false;
        Condition_notifyAll(&traps->senderIsDone);
    }
    Lock_unlock(&traps->lock);
    if (!message.thread)
        return;
    Thread_sendMessage(message.thread, tryInstallTrapBreakpoints, &message);
    Thread_deref(message.thread);
    VMTraps_dispatchAfter(timeBetweenSignals, sendSignal, vm);
}
void VMTraps_notifySender(VM *vm)
{
    VMTraps *traps = VM_traps(vm);
    if (!VMTraps_usesSignals() || traps->isSenderScheduled)
        return;
    traps->isSenderScheduled = true;
    VMTraps_dispatchAfter(0, sendSignal, vm);
}
#endif

static void initializeSignals(void)
{
#ifdef LOKMA_DFG
    if (Thread_initializeSuspension() && activateAccessFaultHandler(handleAccessFault)) {
        usesSignals = true;
        return;
    }
#endif
    Options.usePollingTraps = true;
}
void VMTraps_initializeSignals(void)
{
#ifdef LOKMA_DFG
    if (Options.usePollingTraps || !Options.useJIT)
        return;
#endif
    pthread_once(&signalsOnce, initializeSignals);
}
