/// After runtime/Watchdog.cpp (two-clause BSD). VMTraps::queue() is one thread for the whole process, which begins with the first timer.
#include "Watchdog.h"
#include "../wtf/Threading.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>

static uint64_t now(clockid_t clock)
{
    struct timespec t;
    RELEASE_ASSERT(!clock_gettime(clock, &t));
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
static uint64_t later(uint64_t from, uint64_t by) { return from > UINT64_MAX - by ? UINT64_MAX : from + by; }

static void deref(Watchdog *w)
{
    if (atomic_fetch_sub_explicit(&w->refCount, 1, memory_order_acq_rel) == 1)
        free(w);
}

typedef struct Timer { struct Timer *next; uint64_t at; void (*work)(void *opaque); void *opaque; } Timer;
/// `working` is held while a piece of work runs, so that fork() waits for its end.
static struct { pthread_mutex_t mutex, working; pthread_cond_t changed; Timer *first; bool isReady, hasThread; } queue = { .mutex = PTHREAD_MUTEX_INITIALIZER, .working = PTHREAD_MUTEX_INITIALIZER };

static void sleepUntilChanged(uint64_t at)
{
#ifdef __APPLE__
    uint64_t start = now(CLOCK_MONOTONIC), left = at > start ? at - start : 0;
    struct timespec t = { .tv_sec = (time_t)(left / 1000000000), .tv_nsec = (long)(left % 1000000000) };
    int failed = pthread_cond_timedwait_relative_np(&queue.changed, &queue.mutex, &t);
#else
    struct timespec t = { .tv_sec = (time_t)(at / 1000000000), .tv_nsec = (long)(at % 1000000000) };
    int failed = pthread_cond_timedwait(&queue.changed, &queue.mutex, &t);
#endif
    RELEASE_ASSERT(!failed || failed == ETIMEDOUT);
}

static void fire(void *watchdog)
{
    Watchdog *w = watchdog;
    Lock_lock(&w->lock);
    if (w->vm)
        VMTraps_fireTrap(w->vm, NeedWatchdogCheck);
    Lock_unlock(&w->lock);
    deref(w);
}

/// The first piece of work if its time has come. Under both locks.
static Timer *takeDue(void)
{
    Timer *timer = queue.first;
    if (!timer || now(CLOCK_MONOTONIC) < timer->at)
        return NULL;
    queue.first = timer->next;
    return timer;
}
static void *serveQueue(void *unused)
{
    for (;;) {
        pthread_mutex_lock(&queue.mutex);
        while (!queue.first || now(CLOCK_MONOTONIC) < queue.first->at) {
            if (queue.first)
                sleepUntilChanged(queue.first->at);
            else
                pthread_cond_wait(&queue.changed, &queue.mutex);
        }
        pthread_mutex_unlock(&queue.mutex);
        pthread_mutex_lock(&queue.working);
        pthread_mutex_lock(&queue.mutex);
        Timer *timer = takeDue();
        pthread_mutex_unlock(&queue.mutex);
        if (timer)
            timer->work(timer->opaque);
        free(timer);
        pthread_mutex_unlock(&queue.working);
    }
    return unused;
}

static void renewChanged(void)
{
#ifdef __APPLE__
    bool isReady = !pthread_cond_init(&queue.changed, NULL);
#else
    pthread_condattr_t attributes;
    bool isReady = !pthread_condattr_init(&attributes) && !pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) && !pthread_cond_init(&queue.changed, &attributes);
#endif
    RELEASE_ASSERT(isReady);
}
/// The thread takes no signals: a Ctrl-C belongs to the threads of the program. Under the lock.
static void startThread(void)
{
    sigset_t all, before;
    pthread_t thread;
    if (queue.hasThread)
        return;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    RELEASE_ASSERT(!pthread_create(&thread, NULL, serveQueue, NULL));
    pthread_sigmask(SIG_SETMASK, &before, NULL);
    pthread_detach(thread);
    queue.hasThread = true;
}

static uint64_t processorTimeAtFork;
/// Between two pieces of work, and no thread is stopped at that moment.
static void prepareFork(void)
{
    pthread_mutex_lock(&queue.working);
    pthread_mutex_lock(&queue.mutex);
    Thread_prepareFork();
    processorTimeAtFork = now(CLOCK_THREAD_CPUTIME_ID);
}
static void parentAfterFork(void)
{
    Thread_parentAfterFork();
    pthread_mutex_unlock(&queue.mutex);
    pthread_mutex_unlock(&queue.working);
}
static bool hasEarlierTimer(const Timer *timer)
{
    for (const Timer *t = queue.first; t != timer; t = t->next) {
        if (t->opaque == timer->opaque)
            return true;
    }
    return false;
}
/// The child has the timers and no thread for them. The clock of its processor time begins at 0 again, so what is left of a limit is worked out anew.
static void childAfterFork(void)
{
    Thread_childAfterFork();
    pthread_mutex_init(&queue.working, NULL);
    pthread_mutex_init(&queue.mutex, NULL);
    renewChanged();
    queue.hasThread = false;
    for (const Timer *timer = queue.first; timer; timer = timer->next) {
        Watchdog *w = timer->work == fire && !hasEarlierTimer(timer) ? timer->opaque : NULL;
        if (w && w->cpuDeadline != Watchdog_noTimeLimit)
            w->cpuDeadline = w->cpuDeadline > processorTimeAtFork ? w->cpuDeadline - processorTimeAtFork : 0;
    }
    if (queue.first)
        startThread();
}

void VMTraps_dispatchAfter(uint64_t nanoseconds, void (*work)(void *opaque), void *opaque)
{
    Timer *timer = malloc(sizeof *timer), **place = &queue.first;
    if (!timer)
        crashBecauseMemoryIsExhausted("a timer");
    *timer = (Timer){ .at = later(now(CLOCK_MONOTONIC), nanoseconds), .work = work, .opaque = opaque };
    pthread_mutex_lock(&queue.mutex);
    if (!queue.isReady) {
        renewChanged();
        RELEASE_ASSERT(!pthread_atfork(prepareFork, parentAfterFork, childAfterFork));
        queue.isReady = true;
    }
    startThread();
    while (*place && (*place)->at <= timer->at)
        place = &(*place)->next;
    timer->next = *place;
    *place = timer;
    pthread_cond_signal(&queue.changed);
    pthread_mutex_unlock(&queue.mutex);
}

Watchdog *VM_watchdog(VM *vm) { return *VM_watchdogSlot(vm); }
Watchdog *VM_ensureWatchdog(VM *vm)
{
    Watchdog **slot = VM_watchdogSlot(vm);
    if (*slot)
        return *slot;
    Watchdog *w = calloc(1, sizeof *w);
    if (!w)
        crashBecauseMemoryIsExhausted("the watchdog");
    atomic_init(&w->refCount, 1);
    w->vm = vm;
    w->timeLimit = w->cpuDeadline = w->deadline = Watchdog_noTimeLimit;
    w->hasEnteredVM = VM_isEntered(vm);
    VMTraps *traps = VM_traps(vm);
    traps->shouldTerminate = Watchdog_shouldTerminate;
    traps->shouldTerminateOpaque = w;
    return *slot = w;
}

static void startTimer(Watchdog *w, uint64_t limit)
{
    ASSERT(w->hasEnteredVM && Watchdog_hasTimeLimit(w) && limit <= w->timeLimit);
    w->cpuDeadline = later(now(CLOCK_THREAD_CPUTIME_ID), limit);
    uint64_t start = now(CLOCK_MONOTONIC), deadline = later(start, limit);
    if (start < w->deadline && w->deadline <= deadline)
        return;
    w->deadline = deadline;
    atomic_fetch_add_explicit(&w->refCount, 1, memory_order_relaxed);
    VMTraps_dispatchAfter(limit, fire, w);
}

void Watchdog_setTimeLimit(Watchdog *w, uint64_t limit, ShouldTerminateCallback callback, void *data)
{
    w->timeLimit = limit;
    w->callback = callback;
    w->callbackData = data;
    if (!Watchdog_hasTimeLimit(w))
        w->cpuDeadline = Watchdog_noTimeLimit;
    if (w->hasEnteredVM && Watchdog_hasTimeLimit(w))
        startTimer(w, limit);
}

bool Watchdog_shouldTerminate(void *watchdog, JSGlobalObject *ctx)
{
    Watchdog *w = watchdog;
    if (atomic_exchange_explicit(&w->isAsked, false, memory_order_acq_rel) && w->callback && w->callback(ctx, w->callbackData))
        return true;
    if (!w->hasEnteredVM || now(CLOCK_MONOTONIC) < w->deadline)
        return false;
    w->deadline = Watchdog_noTimeLimit;
    uint64_t cpuTime = now(CLOCK_THREAD_CPUTIME_ID);
    if (cpuTime < w->cpuDeadline) {
        if (w->cpuDeadline != Watchdog_noTimeLimit)
            startTimer(w, w->cpuDeadline - cpuTime);
        return false;
    }
    w->cpuDeadline = Watchdog_noTimeLimit;
    if (!w->callback || w->callback(ctx, w->callbackData))
        return true;
    if (Watchdog_hasTimeLimit(w) && w->cpuDeadline == Watchdog_noTimeLimit)
        startTimer(w, w->timeLimit);
    return false;
}

void Watchdog_askNow(VM *vm)
{
    Watchdog *w = VM_watchdog(vm);
    if (w)
        atomic_store_explicit(&w->isAsked, true, memory_order_release);
    VMTraps_fireTrap(vm, NeedWatchdogCheck);
}

void Watchdog_enteredVM(Watchdog *w)
{
    w->hasEnteredVM = true;
    if (Watchdog_hasTimeLimit(w))
        startTimer(w, w->timeLimit);
}
void Watchdog_exitedVM(Watchdog *w)
{
    ASSERT(w->hasEnteredVM);
    w->cpuDeadline = Watchdog_noTimeLimit;
    w->hasEnteredVM = false;
}
void Watchdog_willDestroyVM(Watchdog *w)
{
    Lock_lock(&w->lock);
    w->vm = NULL;
    Lock_unlock(&w->lock);
    deref(w);
}
