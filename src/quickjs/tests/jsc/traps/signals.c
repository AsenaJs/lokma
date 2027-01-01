/// Signals beside a host: `signals <case>`, each case in a process of its own. A script runs in optimized code that asks nobody, and somebody wants its end.
#define main mainOfPrograms
#define beforeBirth countOfMain
#include "main.c"
#undef main
#undef beforeBirth
#include "ready.h"
#include "Watchdog.h"
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <ucontext.h>
/// main.c counts births for one thread.
void beforeBirth(VM *vm) { (void)vm; }

extern _Atomic uint32_t VMTraps_haltsWritten, VMTraps_haltsMet;
static const char loop[] = "(function(){var x=0;for(;;)x=x*3+1|0})()";
static const char work[] = "(function(){var n=0;for(var i=0;i<1000;i++)n=n+i|0;return n})()";

/// The realm of the tests is made by one thread at a time, as in threads.c.
static pthread_mutex_t birth = PTHREAD_MUTEX_INITIALIZER;
static JSContext *begin(void)
{
    pthread_mutex_lock(&birth);
    JSRuntime *rt = JS_NewRuntime();
    readyJIT(rt);
    JSContext *ctx = newRealm(rt, kindOfRealm());
    pthread_mutex_unlock(&birth);
    return ctx;
}
static JSValue evaluate(JSContext *ctx, const char *script) { return JS_Eval(ctx, script, strlen(script), "signals.js", JS_EVAL_TYPE_GLOBAL); }
static bool works(JSContext *ctx)
{
    int32_t n = 0;
    JSValue v = evaluate(ctx, work);
    return !JS_IsException(v) && !JS_ToInt32(ctx, &n, v) && n == 499500;
}
static bool isStopped(JSContext *ctx, JSValue v)
{
    if (!JS_IsException(v))
        return false;
    JSValue error = JS_GetException(ctx);
    bool is = JS_IsUncatchableError(error);
    JS_FreeValue(ctx, error);
    return is;
}
/// The loop ends by a limit of 5 ms, and the runtime goes on.
static bool stopsAndGoesOn(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    Watchdog_setTimeLimit(VM_ensureWatchdog(rt), 5000000, NULL, NULL);
    bool is = isStopped(ctx, evaluate(ctx, loop));
    Watchdog_setTimeLimit(VM_watchdog(rt), Watchdog_noTimeLimit, NULL, NULL);
    return is && works(ctx);
}
static void end(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}
static bool haltsWereMet(void) { return atomic_load(&VMTraps_haltsMet) > 0; }

static bool plain(void)
{
    JSContext *ctx = begin();
    bool is = true;
    for (int i = 0; i < 30; i++)
        is = is && stopsAndGoesOn(ctx);
    end(ctx);
    return is && haltsWereMet();
}

/// The child has the runtime, no thread for the timers and a watchdog that waits.
static bool afterFork(void)
{
    JSContext *ctx = begin();
    bool is = stopsAndGoesOn(ctx);
    for (int i = 0; i < 20 && is; i++) {
        pid_t child = fork();
        if (!child) {
            alarm(5);
            atomic_store(&VMTraps_haltsMet, 0);
            _exit(stopsAndGoesOn(ctx) && stopsAndGoesOn(ctx) && haltsWereMet() ? 0 : 1);
        }
        int status = 0;
        is = stopsAndGoesOn(ctx) && waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status);
    }
    end(ctx);
    return is;
}
static JSValue forkInside(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx, (void)self, (void)argc, (void)argv;
    return JS_NewInt32(ctx, fork());
}
/// fork() in the middle of a script whose limit runs already: parent and child both end by it.
static bool forkInScript(void)
{
    JSContext *ctx = begin();
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "fork", JS_NewCFunction(ctx, forkInside, "fork", 0));
    JS_FreeValue(ctx, global);
    bool is = true;
    for (int i = 0; i < 20 && is; i++) {
        pid_t parent = getpid();
        Watchdog_setTimeLimit(VM_ensureWatchdog(rt), 20000000, NULL, NULL);
        is = isStopped(ctx, evaluate(ctx, "(function(){var x=0;fork();for(;;)x=x*3+1|0})()"));
        Watchdog_setTimeLimit(VM_watchdog(rt), Watchdog_noTimeLimit, NULL, NULL);
        is = is && works(ctx);
        if (getpid() != parent)
            _exit(is ? 0 : 1);
        int status = 0;
        is = is && wait(&status) > 0 && WIFEXITED(status) && !WEXITSTATUS(status);
    }
    end(ctx);
    return is;
}

static void *stopsInThread(void *result)
{
    sigset_t all;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    JSContext *ctx = begin();
    bool is = true;
    for (int i = 0; i < 40; i++)
        is = is && stopsAndGoesOn(ctx);
    end(ctx);
    *(bool *)result = is;
    return NULL;
}
/// Two runtimes on two threads that the host lends with every signal blocked.
static bool twoRuntimes(void)
{
    pthread_t threads[2];
    bool results[2] = { false, false };
    for (int i = 0; i < 2; i++)
        pthread_create(&threads[i], NULL, stopsInThread, &results[i]);
    for (int i = 0; i < 2; i++)
        pthread_join(threads[i], NULL);
    return results[0] && results[1] && haltsWereMet();
}

static JSContext *shared;
static void *turnOfThread(void *result)
{
    JS_UpdateStackTop(JS_GetRuntime(shared));
    *(bool *)result = stopsAndGoesOn(shared);
    return NULL;
}
/// One runtime that wanders from thread to thread; each of them is gone when the next one begins.
static bool wanderingRuntime(void)
{
    bool is = true;
    shared = begin();
    for (int i = 0; i < 40 && is; i++) {
        pthread_t thread;
        pthread_create(&thread, NULL, turnOfThread, &is);
        pthread_join(thread, NULL);
    }
    JS_UpdateStackTop(JS_GetRuntime(shared));
    end(shared);
    return is && haltsWereMet();
}

static volatile sig_atomic_t hostFaults;
static sigjmp_buf backToHost;
static void hostHandler(int signal, siginfo_t *info, void *context)
{
    (void)signal, (void)info, (void)context;
    hostFaults++;
    siglongjmp(backToHost, 1);
}
static bool faultReachesHost(void)
{
    char *nothing = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    int before = hostFaults;
    if (!sigsetjmp(backToHost, 1))
        *(volatile char *)nothing = 1;
    munmap(nothing, 4096);
    return hostFaults == before + 1;
}
/// The host's handler of faults, on a small stack of its own, was there first: faults of the host reach it, ours do not.
static bool hostHasHandler(void)
{
    static char stack[16384];
    stack_t alternate = { .ss_sp = stack, .ss_size = sizeof stack };
    struct sigaction action = { .sa_sigaction = hostHandler, .sa_flags = SA_SIGINFO | SA_ONSTACK };
    sigaltstack(&alternate, NULL);
    sigaction(SIGSEGV, &action, NULL);
    JSContext *ctx = begin();
    bool is = faultReachesHost();
    for (int i = 0; i < 20; i++)
        is = is && stopsAndGoesOn(ctx);
    is = is && faultReachesHost() && hostFaults == 2 && haltsWereMet();
    end(ctx);
    return is;
}
/// Without a handler of the host a fault ends the process as if we were not there.
static bool faultWithoutHost(void)
{
    signal(SIGSEGV, SIG_DFL);
    signal(SIGBUS, SIG_DFL);
    JSContext *ctx = begin();
    bool is = stopsAndGoesOn(ctx);
    pid_t child = fork();
    if (!child) {
        signal(SIGALRM, SIG_DFL);
        alarm(5);
        *(volatile char *)mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) = 1;
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    end(ctx);
    return is && WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV;
}

static volatile sig_atomic_t debuggerTraps;
static void onTrap(int signal) { (void)signal, debuggerTraps++; }
/// Breakpoints of a debugger are SIGTRAP: we take none and make none.
static bool debuggerTrap(void)
{
    signal(SIGTRAP, onTrap);
    JSContext *ctx = begin();
    bool is = true;
    for (int i = 0; i < 20; i++) {
        raise(SIGTRAP);
        is = is && stopsAndGoesOn(ctx);
    }
    end(ctx);
    return is && debuggerTraps == 20 && haltsWereMet();
}

static volatile sig_atomic_t powerSignals;
static void onPower(int signal) { (void)signal, powerSignals++; }
/// The host has the signal that we would take: it keeps it, and code polls.
static bool hostHasSignal(void)
{
    signal(SIGPWR, onPower);
    JSContext *ctx = begin();
    bool is = Options.usePollingTraps && stopsAndGoesOn(ctx);
    raise(SIGPWR);
    end(ctx);
    return is && powerSignals == 1 && !atomic_load(&VMTraps_haltsWritten);
}
/// The host forbids signals: not one handler changes.
static bool hostForbids(void)
{
    struct sigaction before[3], after[3];
    const int signals[] = { SIGPWR, SIGSEGV, SIGBUS };
    Options.usePollingTraps = true;
    for (int i = 0; i < 3; i++)
        sigaction(signals[i], NULL, &before[i]);
    JSContext *ctx = begin();
    bool is = stopsAndGoesOn(ctx) && !atomic_load(&VMTraps_haltsWritten);
    for (int i = 0; i < 3; i++) {
        sigaction(signals[i], NULL, &after[i]);
        is = is && before[i].sa_handler == after[i].sa_handler;
    }
    end(ctx);
    return is;
}
static void *strayingSignals(void *thread)
{
    for (int i = 0; i < 2000; i++) {
        pthread_kill(*(pthread_t *)thread, SIGPWR);
        usleep(50);
    }
    return NULL;
}
/// SIGPWR from somebody else, at any moment, also in the middle of a suspension.
static bool signalsOfOthers(void)
{
    JSContext *ctx = begin();
    pthread_t self = pthread_self(), other;
    pthread_create(&other, NULL, strayingSignals, &self);
    bool is = true;
    for (int i = 0; i < 40; i++)
        is = is && stopsAndGoesOn(ctx);
    pthread_join(other, NULL);
    end(ctx);
    return is && haltsWereMet();
}

static bool notYet(JSContext *ctx, void *count)
{
    (void)ctx;
    ++*(int *)count;
    return false;
}
/// A callback that always lets the script go on. The answer is right, whatever was thrown away on the way.
static bool goesOnAndIsRight(void)
{
    JSContext *ctx = begin();
    int asked = 0;
    Watchdog_setTimeLimit(VM_ensureWatchdog(JS_GetRuntime(ctx)), 2000000, notYet, &asked);
    static const char sum[] = "(function(){var s=0,t=0.5,o={n:0},a=[1,2,3,4];for(var i=0;i<8e6;i++){s=s+(i&7)|0;t=t*0.5+1;o.n=o.n+a[i&3]|0}return s===28000000&&o.n===20000000&&t===2})()";
    JSValue v = evaluate(ctx, sum);
    Watchdog_setTimeLimit(VM_watchdog(JS_GetRuntime(ctx)), Watchdog_noTimeLimit, NULL, NULL);
    bool is = !JS_IsException(v) && JS_ToBool(ctx, v) == 1 && asked > 3 && haltsWereMet();
    if (!is)
        printf("asked %d times, halts met %u times\n", asked, atomic_load(&VMTraps_haltsMet));
    end(ctx);
    return is;
}
static double asksUntil;
static int countsQuestions(JSContext *ctx, void *count)
{
    struct timespec t;
    (void)ctx;
    ++*(int *)count;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9 > asksUntil;
}
static JSValue nothing(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) { return (void)ctx, (void)self, (void)argc, (void)argv, JS_UNDEFINED; }
/// JS_SetInterruptHandler(): a host that is asked every 10 ms does not lose its optimized code each time. That code polls, and nobody writes halts into its invalidation points.
static bool hostAsksOften(void)
{
    JSContext *ctx = begin();
    struct timespec t;
    int asked = 0;
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "nothing", JS_NewCFunction(ctx, nothing, "nothing", 0));
    JS_FreeValue(ctx, global);
    clock_gettime(CLOCK_MONOTONIC, &t);
    asksUntil = (double)t.tv_sec + (double)t.tv_nsec * 1e-9 + 0.4;
    JS_SetInterruptHandler(JS_GetRuntime(ctx), countsQuestions, &asked);
    bool is = isStopped(ctx, evaluate(ctx, "(function(){var x=0;for(;;){nothing();for(var i=0;i<20000;i++)x=x*3+i|0}})()")) && asked > 5 && !atomic_load(&VMTraps_haltsWritten);
    JS_SetInterruptHandler(JS_GetRuntime(ctx), NULL, NULL);
    is = is && stopsAndGoesOn(ctx) && haltsWereMet();
    end(ctx);
    return is;
}
/// A runtime that ends right behind a stop, while the sender still has work for it.
static bool endAtOnce(void)
{
    bool is = true;
    for (int i = 0; i < 30 && is; i++) {
        JSContext *ctx = begin();
        JSRuntime *rt = JS_GetRuntime(ctx);
        is = stopsAndGoesOn(ctx);
        VM_notifyNeedTermination(rt, Termination_Requested);
        end(ctx);
    }
    return is;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; bool (*run)(void); } cases[] = {
        { "plain", plain }, { "afterFork", afterFork }, { "forkInScript", forkInScript }, { "twoRuntimes", twoRuntimes }, { "wanderingRuntime", wanderingRuntime }, { "hostHasHandler", hostHasHandler },
        { "faultWithoutHost", faultWithoutHost }, { "debuggerTrap", debuggerTrap }, { "hostHasSignal", hostHasSignal }, { "hostForbids", hostForbids }, { "signalsOfOthers", signalsOfOthers },
        { "goesOnAndIsRight", goesOnAndIsRight }, { "hostAsksOften", hostAsksOften }, { "endAtOnce", endAtOnce },
    };
    int wrong = 0;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        if (argc > 1 && strcmp(argv[1], cases[i].name))
            continue;
        fflush(stdout);
        pid_t child = fork();
        if (!child) {
            alarm(12);
            Options_initialize();
            Options.useJIT = Options.useBaselineJIT = Options.useDFGJIT = true;
            Options.useFTLJIT = getenv("FTL"), Options.useConcurrentJIT = getenv("THREADS");
            Options.thresholdForJITAfterWarmUp = Options.thresholdForJITSoon = 0;
            Options.thresholdForOptimizeAfterWarmUp = Options.thresholdForOptimizeSoon = Options.thresholdForOptimizeAfterLongWarmUp = 1;
            Options.thresholdForFTLOptimizeAfterWarmUp = Options.thresholdForFTLOptimizeSoon = 1;
            Options.usePollingTraps = getenv("POLL");
            bool is = cases[i].run();
            fflush(stdout);
            _exit(is ? 0 : 1);
        }
        int status = 0;
        waitpid(child, &status, 0);
        bool is = WIFEXITED(status) && !WEXITSTATUS(status);
        wrong += !is;
        printf("%s: %s", cases[i].name, is ? "right\n" : "WRONG");
        if (!is)
            printf(", %s %d\n", WIFSIGNALED(status) ? "signal" : "end", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
    }
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
