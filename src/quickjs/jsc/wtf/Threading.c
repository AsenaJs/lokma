/// See Threading.h for the sources in Bun's fork. wtf/Threading.h and wtf/posix/ThreadingPOSIX.cpp use three-clause BSD. wtf/ThreadMessage.h and wtf/PlatformRegisters.h use two-clause BSD.
#include "Threading.h"
#include "wtf.h"
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/thread_act.h>
#else
#include <sys/syscall.h>
#include <ucontext.h>
#endif

static _Noreturn void Threading_crash(const char *what)
{
    static const char head[] = "lokma: ";
    ssize_t ignored = write(2, head, sizeof head - 1);
    ignored = write(2, what, strlen(what));
    ignored = write(2, "\n", 1);
    (void)ignored;
    abort();
}

struct Thread {
    _Atomic uint32_t refCount;
    /// Guards hasExited against a message: a thread that ends waits until the message is over.
    pthread_mutex_t mutex;
    bool hasExited;
    _Atomic bool signalsUnblocked;
    pthread_t handle;
    unsigned generation;
    StackBounds stack;
#ifndef __APPLE__
    PlatformRegisters registers;
    bool hasRegisters;
#endif
};

static unsigned generation;
static pthread_key_t key;
static pthread_once_t keyOnce = PTHREAD_ONCE_INIT;
static _Thread_local Thread *current;

void Thread_ref(Thread *t) { atomic_fetch_add_explicit(&t->refCount, 1, memory_order_relaxed); }
void Thread_deref(Thread *t)
{
    if (atomic_fetch_sub_explicit(&t->refCount, 1, memory_order_acq_rel) != 1)
        return;
    pthread_mutex_destroy(&t->mutex);
    free(t);
}
StackBounds Thread_stack(const Thread *t) { return t->stack; }

static void didExit(void *thread)
{
    Thread *t = thread;
    pthread_mutex_lock(&t->mutex);
    t->hasExited = true;
    pthread_mutex_unlock(&t->mutex);
    current = NULL;
    Thread_deref(t);
}
static void makeKey(void)
{
    if (pthread_key_create(&key, didExit))
        crashBecauseMemoryIsExhausted("the key of the threads");
}

static StackBounds currentStackBounds(void)
{
#ifdef __APPLE__
    uintptr_t origin = (uintptr_t)pthread_get_stackaddr_np(pthread_self());
    return (StackBounds){ origin, origin - pthread_get_stacksize_np(pthread_self()) };
#else
    pthread_attr_t attributes;
    void *low = NULL;
    size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &attributes))
        return (StackBounds){ 0 };
    pthread_attr_getstack(&attributes, &low, &size);
    pthread_attr_destroy(&attributes);
    return (StackBounds){ (uintptr_t)low + size, (uintptr_t)low };
#endif
}

static _Atomic bool isInitialized;
static void letSignalsThrough(Thread *t);
Thread *Thread_currentSingleton(void)
{
    if (__builtin_expect(current != NULL, 1)) {
        if (__builtin_expect(!atomic_load_explicit(&current->signalsUnblocked, memory_order_relaxed) && atomic_load_explicit(&isInitialized, memory_order_acquire), 0))
            letSignalsThrough(current);
        return current;
    }
    pthread_once(&keyOnce, makeKey);
    Thread *t = calloc(1, sizeof *t);
    if (!t || pthread_mutex_init(&t->mutex, NULL))
        crashBecauseMemoryIsExhausted("a thread");
    atomic_init(&t->refCount, 1);
    atomic_init(&t->signalsUnblocked, false);
    t->handle = pthread_self();
    t->generation = generation;
    t->stack = currentStackBounds();
    if (pthread_setspecific(key, t))
        crashBecauseMemoryIsExhausted("a thread");
    letSignalsThrough(t);
    return current = t;
}

/// ThreadSuspendLocker: one message at a time in the whole process.
static pthread_mutex_t suspendMutex = PTHREAD_MUTEX_INITIALIZER;

#ifdef __APPLE__

static const int sigThreadSuspendResume = SIGSEGV;
bool Thread_initializeSuspension(void)
{
    atomic_store_explicit(&isInitialized, true, memory_order_release);
    if (current)
        letSignalsThrough(current);
    return true;
}

static bool readRegisters(mach_port_t port, PlatformRegisters *registers)
{
#if defined(__aarch64__)
    arm_thread_state64_t state;
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(port, ARM_THREAD_STATE64, (thread_state_t)&state, &count) != KERN_SUCCESS)
        return false;
    *registers = (PlatformRegisters){ (void *)arm_thread_state64_get_pc(state), (void *)arm_thread_state64_get_sp(state), (void *)arm_thread_state64_get_fp(state) };
#else
    x86_thread_state64_t state;
    mach_msg_type_number_t count = x86_THREAD_STATE64_COUNT;
    if (thread_get_state(port, x86_THREAD_STATE64, (thread_state_t)&state, &count) != KERN_SUCCESS)
        return false;
    *registers = (PlatformRegisters){ (void *)state.__rip, (void *)state.__rsp, (void *)state.__rbp };
#endif
    return true;
}
static bool suspendAndTell(Thread *t, ThreadMessage *message, void *opaque)
{
    mach_port_t port = pthread_mach_thread_np(t->handle);
    PlatformRegisters registers;
    if (thread_suspend(port) != KERN_SUCCESS)
        return false;
    bool isThere = readRegisters(port, &registers) && StackBounds_contains(t->stack, registers.stackPointer);
    if (isThere)
        message(opaque, &registers);
    if (thread_resume(port) != KERN_SUCCESS)
        Threading_crash("thread_resume failed while resuming suspended thread");
    return isThere;
}

#else

static const int sigThreadSuspendResume = SIGPWR;
static sem_t globalSemaphoreForSuspendResume;
typedef enum SuspendResumeRequest { Request_None, Request_Suspend, Request_Resume, requestMask } SuspendResumeRequest;
static _Atomic(pthread_t) requestedThreadHandle;
static _Atomic(Thread *) targetThread;
/// generation << 2 | SuspendResumeRequest. The generation keeps the two words that the handler reads together.
static _Atomic uintptr_t pendingRequest;
_Static_assert(ATOMIC_POINTER_LOCK_FREE == 2 && ATOMIC_LONG_LOCK_FREE == 2, "a handler of signals may use them");

static void publishRequest(pthread_t handle, SuspendResumeRequest request)
{
    atomic_store(&requestedThreadHandle, handle);
    atomic_store(&pendingRequest, ((atomic_load(&pendingRequest) >> 2) + 1) << 2 | (uintptr_t)request);
}
static void clearRequest(void) { atomic_store(&pendingRequest, atomic_load(&pendingRequest) & ~(uintptr_t)requestMask); }
static SuspendResumeRequest requestForCurrentThread(void)
{
    for (;;) {
        uintptr_t snapshot = atomic_load(&pendingRequest);
        SuspendResumeRequest request = (SuspendResumeRequest)(snapshot & requestMask);
        if (request == Request_None)
            return request;
        pthread_t handle = atomic_load(&requestedThreadHandle);
        if (atomic_load(&pendingRequest) != snapshot)
            continue;
        if (!pthread_equal(pthread_self(), handle))
            return Request_None;
        if (request == Request_Suspend && !atomic_compare_exchange_strong(&pendingRequest, &snapshot, snapshot & ~(uintptr_t)requestMask))
            continue;
        return request;
    }
}

static PlatformRegisters Threading_registersFromUContext(const ucontext_t *context)
{
#if defined(__x86_64__)
    const greg_t *r = context->uc_mcontext.gregs;
    return (PlatformRegisters){ (void *)r[REG_RIP], (void *)r[REG_RSP], (void *)r[REG_RBP] };
#elif defined(__aarch64__)
    return (PlatformRegisters){ (void *)context->uc_mcontext.pc, (void *)context->uc_mcontext.sp, (void *)context->uc_mcontext.regs[29] };
#else
#error "where does the kernel leave the registers of this processor?"
#endif
}

static void signalHandlerSuspendResume(int signal, siginfo_t *info, void *context)
{
    int savedErrno = errno;
    (void)signal, (void)info;
    if (requestForCurrentThread() != Request_Suspend)
        return;
    Thread *t = atomic_load(&targetThread);
    t->registers = Threading_registersFromUContext(context);
    t->hasRegisters = StackBounds_contains(t->stack, t->registers.stackPointer);
    if (!t->hasRegisters) {
        sem_post(&globalSemaphoreForSuspendResume);
        errno = savedErrno;
        return;
    }
    sem_post(&globalSemaphoreForSuspendResume);
    sigset_t blocked;
    sigfillset(&blocked);
    sigdelset(&blocked, sigThreadSuspendResume);
    while (requestForCurrentThread() != Request_Resume)
        syscall(SYS_rt_sigsuspend, &blocked, (size_t)(_NSIG / 8));
    clearRequest();
    sem_post(&globalSemaphoreForSuspendResume);
    errno = savedErrno;
}

bool Thread_initializeSuspension(void)
{
    if (atomic_load_explicit(&isInitialized, memory_order_acquire)) {
        if (current && !atomic_load_explicit(&current->signalsUnblocked, memory_order_relaxed))
            letSignalsThrough(current);
        return true;
    }
    pthread_mutex_lock(&suspendMutex);
    if (atomic_load_explicit(&isInitialized, memory_order_acquire)) {
        pthread_mutex_unlock(&suspendMutex);
        if (current && !atomic_load_explicit(&current->signalsUnblocked, memory_order_relaxed))
            letSignalsThrough(current);
        return true;
    }
    struct sigaction before, action = { .sa_sigaction = signalHandlerSuspendResume, .sa_flags = SA_RESTART | SA_SIGINFO };
    if (sigaction(sigThreadSuspendResume, NULL, &before) || before.sa_flags & SA_SIGINFO || before.sa_handler != SIG_DFL) {
        pthread_mutex_unlock(&suspendMutex);
        return false;
    }
    if (sem_init(&globalSemaphoreForSuspendResume, 0, 0))
        Threading_crash("sem_init failed for thread suspension");
    sigfillset(&action.sa_mask);
    if (sigaction(sigThreadSuspendResume, &action, NULL)) {
        sem_destroy(&globalSemaphoreForSuspendResume);
        pthread_mutex_unlock(&suspendMutex);
        return false;
    }
    atomic_store_explicit(&isInitialized, true, memory_order_release);
    pthread_mutex_unlock(&suspendMutex);
    if (current)
        letSignalsThrough(current);
    return true;
}

static void waitForSemaphore(void)
{
    while (sem_wait(&globalSemaphoreForSuspendResume)) {
        if (errno != EINTR)
            Threading_crash("sem_wait failed during thread suspension");
    }
}
static void renewSemaphore(void)
{
    if (atomic_load_explicit(&isInitialized, memory_order_acquire)) {
        sem_destroy(&globalSemaphoreForSuspendResume);
        if (sem_init(&globalSemaphoreForSuspendResume, 0, 0))
            Threading_crash("sem_init failed after fork");
    }
    clearRequest();
}
static bool suspendAndTell(Thread *t, ThreadMessage *message, void *opaque)
{
    atomic_store(&targetThread, t);
    publishRequest(t->handle, Request_Suspend);
    if (pthread_kill(t->handle, sigThreadSuspendResume)) {
        clearRequest();
        return false;
    }
    struct timespec deadline;
    if (clock_gettime(CLOCK_REALTIME, &deadline))
        Threading_crash("clock_gettime failed during thread suspension");
    deadline.tv_sec++;
    while (sem_timedwait(&globalSemaphoreForSuspendResume, &deadline)) {
        if (errno == EINTR)
            continue;
        uintptr_t request = atomic_load(&pendingRequest);
        if ((request & requestMask) == Request_Suspend && atomic_compare_exchange_strong(&pendingRequest, &request, request & ~(uintptr_t)requestMask))
            return false;
        waitForSemaphore();
        break;
    }
    if (!t->hasRegisters)
        return false;
    message(opaque, &t->registers);
    publishRequest(t->handle, Request_Resume);
    if (pthread_kill(t->handle, sigThreadSuspendResume))
        Threading_crash("pthread_kill failed while resuming suspended thread");
    waitForSemaphore();
    return true;
}

#endif

/// A host may have blocked every signal of its threads. A fault whose signal is blocked ends the process, and a halt is a fault.
static void letSignalsThrough(Thread *t)
{
    sigset_t mask;
    if (!atomic_load_explicit(&isInitialized, memory_order_acquire))
        return;
    sigemptyset(&mask);
    sigaddset(&mask, sigThreadSuspendResume);
    sigaddset(&mask, SIGSEGV);
    sigaddset(&mask, SIGBUS);
    if (!pthread_sigmask(SIG_UNBLOCK, &mask, NULL))
        atomic_store_explicit(&t->signalsUnblocked, true, memory_order_release);
}

bool Thread_sendMessage(Thread *t, ThreadMessage *message, void *opaque)
{
    if (t == current)
        Threading_crash("Thread_sendMessage called on current thread");
    if (t->generation != generation || !atomic_load_explicit(&isInitialized, memory_order_acquire) || !atomic_load_explicit(&t->signalsUnblocked, memory_order_acquire))
        return false;
    int previous;
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &previous);
    pthread_mutex_lock(&suspendMutex);
    pthread_mutex_lock(&t->mutex);
    bool didRun = !t->hasExited && suspendAndTell(t, message, opaque);
    pthread_mutex_unlock(&t->mutex);
    pthread_mutex_unlock(&suspendMutex);
    pthread_setcancelstate(previous, NULL);
    return didRun;
}

void Thread_prepareFork(void) { pthread_mutex_lock(&suspendMutex); }
void Thread_parentAfterFork(void) { pthread_mutex_unlock(&suspendMutex); }
/// The handle of the only thread that is left stays the same.
void Thread_childAfterFork(void)
{
    ++generation;
    if (current)
        current->generation = generation;
#ifndef __APPLE__
    renewSemaphore();
#endif
    pthread_mutex_unlock(&suspendMutex);
}
