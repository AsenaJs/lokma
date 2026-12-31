/// Fault handling for compiled code; see Signals.h (after wtf/threads/Signals.h and .cpp, two-clause BSD).
#include "Signals.h"
#include "wtf.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#ifdef __APPLE__
#include <mach/machine/thread_status.h>
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#include <unistd.h>

static const int systemSignals[] = { SIGSEGV, SIGBUS };
enum { numberOfSystemSignals = sizeof systemSignals / sizeof *systemSignals };
static struct sigaction oldActions[numberOfSystemSignals];
static _Atomic(AccessFaultHandler *) accessFaultHandler;
static _Atomic bool consumed[numberOfSystemSignals];
static atomic_flag attempted = ATOMIC_FLAG_INIT;
_Static_assert(ATOMIC_POINTER_LOCK_FREE == 2 && ATOMIC_BOOL_LOCK_FREE == 2, "signal handler atomics");

static _Noreturn void Signals_crash(const char *what)
{
    static const char head[] = "lokma: ";
    ssize_t ignored = write(2, head, sizeof head - 1);
    ignored = write(2, what, strlen(what));
    ignored = write(2, "\n", 1);
    (void)ignored;
    abort();
}

static bool isSoftwareSignal(const siginfo_t *info)
{
#ifdef __APPLE__
    return info && (info->si_code <= 0 || info->si_code == SI_USER || info->si_code == SI_QUEUE || info->si_code == SI_ASYNCIO || info->si_code == SI_MESGQ);
#else
    return info && info->si_code <= 0;
#endif
}

static PlatformRegisters Signals_registersFromUContext(const ucontext_t *context)
{
#if defined(__APPLE__) && defined(__aarch64__)
    return (PlatformRegisters){ (void *)arm_thread_state64_get_pc(context->uc_mcontext->__ss), (void *)arm_thread_state64_get_sp(context->uc_mcontext->__ss), (void *)arm_thread_state64_get_fp(context->uc_mcontext->__ss) };
#elif defined(__APPLE__)
    return (PlatformRegisters){ (void *)context->uc_mcontext->__ss.__rip, (void *)context->uc_mcontext->__ss.__rsp, (void *)context->uc_mcontext->__ss.__rbp };
#elif defined(__x86_64__)
    const greg_t *r = context->uc_mcontext.gregs;
    return (PlatformRegisters){ (void *)r[REG_RIP], (void *)r[REG_RSP], (void *)r[REG_RBP] };
#elif defined(__aarch64__)
    return (PlatformRegisters){ (void *)context->uc_mcontext.pc, (void *)context->uc_mcontext.sp, (void *)context->uc_mcontext.regs[29] };
#else
#error "where does the kernel leave the registers of this processor?"
#endif
}

static bool isAsynchronous(int signal, const siginfo_t *info)
{
#ifdef BUS_MCEERR_AO
    if (signal == SIGBUS && info && info->si_code == BUS_MCEERR_AO)
        return true;
#else
    (void)signal;
#endif
    return isSoftwareSignal(info);
}

static void handOver(int signal, siginfo_t *info, void *context)
{
    int index = signal == SIGBUS;
    const struct sigaction *before = &oldActions[index];
    if (before->sa_handler == SIG_IGN) {
        if (isAsynchronous(signal, info))
            return;
    } else if (before->sa_handler != SIG_DFL && (!(before->sa_flags & SA_RESETHAND) || !atomic_exchange(&consumed[index], true))) {
        if (before->sa_flags & SA_SIGINFO)
            before->sa_sigaction(signal, info, context);
        else
            before->sa_handler(signal);
        return;
    }
    struct sigaction usual = { .sa_handler = SIG_DFL };
    sigfillset(&usual.sa_mask);
    sigaction(signal, &usual, NULL);
    if (isAsynchronous(signal, info)) {
        sigset_t only;
        sigemptyset(&only);
        sigaddset(&only, signal);
        pthread_sigmask(SIG_UNBLOCK, &only, NULL);
        raise(signal);
    }
}
static void jscSignalHandler(int signal, siginfo_t *info, void *context)
{
    int savedErrno = errno;
    PlatformRegisters registers = Signals_registersFromUContext(context);
    AccessFaultHandler *handler = atomic_load(&accessFaultHandler);
    bool handled = false;
    if (!isAsynchronous(signal, info)) {
        sigset_t blocked, previous;
        sigfillset(&blocked);
#ifdef SIGPWR
        sigdelset(&blocked, SIGPWR);
#endif
        if (pthread_sigmask(SIG_BLOCK, &blocked, &previous))
            Signals_crash("cannot block signals during fault handling");
        handled = handler(&registers);
        if (pthread_sigmask(SIG_SETMASK, &previous, NULL))
            Signals_crash("cannot restore signal mask after fault handling");
    }
    if (!handled)
        handOver(signal, info, context);
    errno = savedErrno;
}

bool activateAccessFaultHandler(AccessFaultHandler *handler)
{
    if (!handler)
        Signals_crash("accessFaultHandler is invalid");
    if (atomic_flag_test_and_set(&attempted))
        return false;
    for (int i = 0; i < numberOfSystemSignals; i++) {
        if (sigaction(systemSignals[i], NULL, &oldActions[i]))
            return false;
    }
    atomic_store(&accessFaultHandler, handler);
    for (int i = 0; i < numberOfSystemSignals; i++) {
        struct sigaction action = { .sa_sigaction = jscSignalHandler, .sa_flags = SA_SIGINFO | (oldActions[i].sa_flags & (SA_ONSTACK | SA_RESTART | SA_NODEFER)) };
        action.sa_mask = oldActions[i].sa_mask;
        if (sigaction(systemSignals[i], &action, NULL)) {
            for (int k = i - 1; k >= 0; k--)
                sigaction(systemSignals[k], &oldActions[k], NULL);
            return false;
        }
    }
    return true;
}
