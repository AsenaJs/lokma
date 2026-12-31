/// The watchdog of a runtime: a limit of time for what runs, and the timer that fires NeedWatchdogCheck from another thread when it is over. After runtime/Watchdog.h (two-clause BSD).
/// JS_SetInterruptHandler() is a watchdog whose callback asks the host.
#ifndef LOKMA_WATCHDOG_H
#define LOKMA_WATCHDOG_H
#include "VMTraps.h"

/// True: the script ends. It runs no script. It may call Watchdog_setTimeLimit(); if it does not, the same limit begins again.
typedef bool (*ShouldTerminateCallback)(JSGlobalObject *ctx, void *data);
/// A time is in nanoseconds; Watchdog_noTimeLimit is "never".
#define Watchdog_noTimeLimit UINT64_MAX
/// How often a host is asked that has only JS_SetInterruptHandler(), in time of the processor.
#define Watchdog_timeBetweenQuestions UINT64_C(10000000)

typedef struct Watchdog {
    /// A timer that waits holds the watchdog too: it may outlive the runtime.
    _Atomic uint32_t refCount;
    /// Guards `vm`, which is NULL when the runtime is gone.
    Lock lock;
    VM *vm;
    bool hasEnteredVM;
    uint64_t timeLimit, cpuDeadline, deadline;
    /// Set by any thread: the next check asks the callback whatever the time is.
    _Atomic bool isAsked;
    ShouldTerminateCallback callback;
    void *callbackData;
} Watchdog;

/// VMTraps::queue(): one thread for the whole process, which begins with the first piece of work and goes on in a child of fork().
void VMTraps_dispatchAfter(uint64_t nanoseconds, void (*work)(void *opaque), void *opaque);
/// VM::watchdog(), VM::ensureWatchdog(). NULL: nobody has asked for one.
Watchdog *VM_watchdog(VM *vm), *VM_ensureWatchdog(VM *vm);
/// Bodies with the runtime (VM.c): where the watchdog stands, and whether a script runs.
Watchdog **VM_watchdogSlot(VM *vm);
bool VM_isEntered(VM *vm);
/// On the thread of the runtime. A callback of NULL ends the script when the time is over.
void Watchdog_setTimeLimit(Watchdog *w, uint64_t limit, ShouldTerminateCallback callback, void *data);
bool Watchdog_shouldTerminate(void *watchdog, JSGlobalObject *ctx);
/// Any thread, but no handler of a signal: it takes a lock. Whoever has set a flag that the callback reads calls it.
void Watchdog_askNow(VM *vm);
/// The host has the stop that it wanted, and nothing of the script runs any more: a question that waits is over with it.
static inline void Watchdog_hostHasStopped(Watchdog *w) { atomic_store_explicit(&w->isAsked, false, memory_order_relaxed); }
static inline bool Watchdog_hasTimeLimit(const Watchdog *w) { return w->timeLimit != Watchdog_noTimeLimit; }
/// The outermost entry of the runtime and its end.
void Watchdog_enteredVM(Watchdog *w), Watchdog_exitedVM(Watchdog *w);
/// The runtime lets go of it.
void Watchdog_willDestroyVM(Watchdog *w);
#endif
