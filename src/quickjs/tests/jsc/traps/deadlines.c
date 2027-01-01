/// Deadlines at random moments: `deadlines <count> <seed>`, BASELINE=0 compiles every function at its first call. Three ways to want a stop: a limit of the watchdog, a handler for interrupts, and
/// another thread. Each script would run for ever; it has to end in time and not before it, with an exception that no script sees, and the runtime goes on to work.
#define main mainOfPrograms
#include "main.c"
#undef main
#include "ready.h"
#include "Watchdog.h"
#include "libregexp.h"
#include <signal.h>
#include <sys/time.h>
#include <sys/resource.h>

extern _Atomic uint32_t VMTraps_haltsWritten, VMTraps_haltsMet;

static const char *const scripts[] = {
    "for(;;);",
    "function f(){for(;;);} f()",
    "function f(){var x=0;for(;;)x=x*3+1|0} f()",
    "function f(){var x=0.5;for(;;)x=x*0.999+0.1} f()",
    "function f(){var x=0;for(;;)for(var i=0;i<9;i++)for(var k=0;k<3;k++)x=x+i^k} f()",
    "function f(a){var x=0;for(;;)for(var i=0;i<a.length;i++)x=x+a[i]|0} f([1,2,3,4])",
    "function f(m){var x=0,n=0;do{n=n+1|0;for(var i=0;i<9||n>m;i=i+1|0)x=x+i|0}while(true)} f(3000)",
    "function f(m){var x=0;for(var k=0;k<3;k++)x=x+k|0;for(var i=0;i<m;i=i+1|0)x=x*3+i|0;return x} for(var j=0;j<300;j++)f(9);f(Infinity)",
    "function f(o){for(;;)o.x=o.x+1|0} f({x:0})",
    "function g(){for(;;);} function f(){g()} f()",
    "function g(x){return x+1|0} function f(){var x=0;for(;;)x=g(g(g(x)))} f()",
    "function g(a){for(var i=0;i<5;i++)a=a+i|0;return a} function f(){var x=0;for(;;)x=g(x)} f()",
    "function g(){try{for(;;);}finally{seen=1}} function f(){try{g()}catch(e){see(e);seen=1}} f()",
    "function f(n){for(;;)if(n)f(n-1)} f(20)",
    "function* g(){var x=0;for(;;){for(var i=0;i<99;i++)x=x+i|0;yield x}} for(var x of g());",
    "function f(){var i=0;while(true)i=i+1} f()",
    "function f(){return 1} for(;;)f()",
    "function f(){return 1} function g(){for(;;)f()} g()",
    "function f(n){return n?f(n-1)+f(n-1):1} f(60)",
    "function f(n){try{return f(n+1)}catch(e){see(e);return f(n+1)}} for(;;)f(0)",
    "function f(n){return f(n+1)+1} for(;;)try{f(0)}catch(e){see(e)}",
    "for(;;)try{for(;;);}catch(e){see(e)}",
    "for(;;)try{for(;;);}finally{seen=1;continue}",
    "function f(){try{for(;;);}finally{seen=1}} for(;;)try{f()}catch(e){see(e)}",
    "function f(){try{return 1}finally{for(;;);}} f()",
    "function f(){try{throw 1}finally{for(;;);}} try{f()}catch(e){see(e);seen=1}",
    "for(;;)try{throw 1}catch(e){see(e)}",
    "function f(a){for(;;){try{throw a}catch(e){see(e)}finally{a=a+1}}} f(1)",
    "function f(n){if(n)f(n-1);else throw 1} for(;;)try{f(50)}catch(e){see(e)}",
    "function* g(){for(;;)yield 1} for(var x of g());",
    "function* g(){try{for(;;);}finally{seen=1}} try{g().next()}catch(e){see(e);seen=1}",
    "function* g(){try{for(;;)yield 1}finally{seen=1}} try{for(var x of g())for(;;);}finally{seen=1}",
    "for(;;)[1,2,3].map(x=>x+1)",
    "[1,2,3].map(x=>{for(;;);})",
    "for(;;)[3,1,2,5,4].sort((a,b)=>a-b)",
    "[3,1,2].sort((a,b)=>{try{for(;;);}catch(e){see(e)}})",
    "for(;;)[1,2,3].reduce((a,b)=>a+b,0)",
    "JSON.stringify({toJSON(){for(;;);}})",
    "for(;;)JSON.stringify({a:1,b:[1,2,{c:3}]})",
    "for(;;)Array.from([1,2,3],x=>x)",
    "callBack(()=>{for(;;);})",
    "for(;;)callBack(()=>1)",
    "for(;;)callBack(()=>{throw 1})",
    "for(;;)callBack(()=>{try{throw 1}catch(e){see(e)}})",
    "new Promise(()=>{for(;;);})",
    "for(;;)new Promise(()=>{throw 1}).catch(see)",
    "for(;;)({})",
    "for(;;)[1,2,3].concat([4,5])",
    "var o={get x(){for(;;);}};try{o.x}catch(e){see(e);seen=1}",
    "var o={valueOf(){for(;;);}};try{o+1}catch(e){see(e);seen=1}",
    "var p=new Proxy({},{get(){for(;;);}});try{p.x}catch(e){see(e);seen=1}",
    "{class A{constructor(){for(;;);}} new A}",
    "for(;;)match()",
    "try{match()}catch(e){see(e);seen=1}",
    "Array.prototype.indexOf.call({length:9007199254740991},1)",
    "for(;;)'abcabc'.split('b').join('c')",
    "/(a|a)*b/.test('a'.repeat(48)+'c')",
    "try{'a'.repeat(48).replace(/(?:a|a)*b/,()=>1)}catch(e){see(e);seen=1}finally{seen=1}",
    "for(;;)/a+b/.exec('aab')",
    "'a'.repeat(99).replace(/a/g,()=>{for(;;);})",
};
/// The last four need regular expressions in the core: PATTERNS=1.
static int numberOfScripts = sizeof scripts / sizeof *scripts;

static double clockOf(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}
static double wall(void) { return clockOf(CLOCK_MONOTONIC); }
static uint64_t state;
static uint64_t next(void)
{
    state ^= state << 13;
    state ^= state >> 7;
    return state ^= state << 17;
}

static JSValue callBack(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc;
    JSValue v = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
    if (JS_IsException(v) && !JS_IsUncatchableError(js_exception_get(JS_GetRuntime(ctx)))) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_UNDEFINED;
    }
    return v;
}
static JSValue match(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    static uint8_t *code;
    static char message[64], text[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaac";
    int size;
    uint8_t *capture[8];
    (void)self, (void)argc, (void)argv;
    if (!code)
        code = lre_compile(&size, message, sizeof message, "(a|a)*b", 7, 0, ctx);
    int result = lre_exec(capture, code, (const uint8_t *)text, 0, (int)strlen(text), 0, ctx);
    if (JS_HasException(ctx))
        return JS_EXCEPTION;
    if (result != 0 && result != 1)
        return JS_ThrowInternalError(ctx, "the match gave %d and no exception", result);
    return JS_NewInt32(ctx, result);
}

static double wanted;
/// The clock of the processor of the runtime's thread when another thread asked: what the machine does beside us is not in it.
static _Atomic double firedAt;
static clockid_t clockOfRuntime;
static int isOver(JSContext *ctx, void *opaque)
{
    (void)ctx, (void)opaque;
    return wall() >= wanted;
}
static void *endFromOutside(void *vm)
{
    double left = wanted - wall();
    if (left > 0)
        usleep((useconds_t)(left * 1000));
    while (wall() < wanted)
        ;
    VM_notifyNeedTermination(vm, Termination_Requested);
    atomic_store(&firedAt, clockOf(clockOfRuntime));
    return NULL;
}

/// A script that nobody stops: its name, and the end, 3 seconds behind its deadline.
static const char *volatile running;
static volatile int runningWay;
static JSRuntime *runningIn;
static void sayWhatHangs(int signal)
{
    char line[400];
    (void)signal;
    int size = snprintf(line, sizeof line, "NOBODY STOPS IT, way %d, halts written %u, met %u: %s\n", runningWay, atomic_load(&VMTraps_haltsWritten), atomic_load(&VMTraps_haltsMet), running);
    write(1, line, (size_t)size);
    const VMTraps *traps = VM_traps(runningIn);
    const VMFields *fields = VM_fields(runningIn);
    const Watchdog *w = VM_watchdog(runningIn);
    size = snprintf(line, sizeof line, "bits %x, limits %p %p, exception %d, request %d, deferred %d %u, sender %d, halts %d, watchdog: entered %d, limit %.3f, deadline in %.3f ms, processor %.3f of %.3f\n", fields->trapBits, fields->softStackLimit,
        (void *)fields->trapAwareSoftStackLimit, fields->exception != NULL, traps->hasTerminationRequest, traps->trapsDeferred, traps->deferTerminationCount, traps->isSenderScheduled, traps->hasInstalledBreakpoints, w ? w->hasEnteredVM : -1,
        w ? (double)w->timeLimit * 1e-6 : -1, w ? (double)w->deadline * 1e-6 - clockOf(CLOCK_MONOTONIC) : -1, clockOf(CLOCK_THREAD_CPUTIME_ID), w ? (double)w->cpuDeadline * 1e-6 : -1);
    write(1, line, (size_t)size);
    if (getenv("ABORT"))
        abort();
    _exit(3);
}

static JSValue evaluate(JSContext *ctx, const char *script) { return JS_Eval(ctx, script, strlen(script), "deadline.js", JS_EVAL_TYPE_GLOBAL); }
static int number(JSContext *ctx, const char *script)
{
    int32_t n = -1;
    JSValue v = evaluate(ctx, script);
    if (JS_IsException(v) || JS_ToInt32(ctx, &n, v))
        return -1;
    return n;
}
static JSContext *begin(JSRuntime **rt)
{
    const uint32_t every = collectEvery;
    collectEvery = 0;
    *rt = runningIn = JS_NewRuntime();
    collectEvery = every;
    if (getenv("BASELINE"))
        readyJIT(*rt);
    JSContext *ctx = newRealm(*rt, kindOfRealm());
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "callBack", JS_NewCFunction(ctx, callBack, "callBack", 1));
    JS_SetPropertyStr(ctx, global, "match", JS_NewCFunction(ctx, match, "match", 0));
    JS_FreeValue(ctx, global);
    CHECK(number(ctx, "var seen=0;function see(e){if(e!==1&&!(e instanceof RangeError)&&typeof e!=='number')seen=2} 1") == 1);
    return ctx;
}

int main(int argc, char **argv)
{
    int count = argc > 1 ? atoi(argv[1]) : 100, wrong = 0, from = argc > 3 ? atoi(argv[3]) : 0;
    double slowestStop = 0;
    const char *slowest = "";
    double latest[3] = { 0 }, sum[3] = { 0 };
    int runs[3] = { 0 };
    signal(SIGALRM, sayWhatHangs);
    const int milliseconds = getenv("HANG") ? atoi(getenv("HANG")) : 3000;
    const struct itimerval patience = { .it_value = { milliseconds / 1000, milliseconds % 1000 * 1000 } };
    state = argc > 2 ? strtoull(argv[2], NULL, 10) * 2654435761 + 1 : 88172645463325252;
    if (!getenv("PATTERNS"))
        numberOfScripts -= 4;
    Options_initialize();
    Options.useJIT = Options.useBaselineJIT = getenv("BASELINE");
    Options.useDFGJIT = getenv("DFG"), Options.useFTLJIT = getenv("FTL"), Options.useConcurrentJIT = getenv("THREADS");
    if (getenv("DFG"))
        Options.thresholdForOptimizeAfterWarmUp = Options.thresholdForOptimizeSoon = Options.thresholdForOptimizeAfterLongWarmUp = atoi(getenv("DFG"));
    if (getenv("FTL"))
        Options.thresholdForFTLOptimizeAfterWarmUp = Options.thresholdForFTLOptimizeSoon = atoi(getenv("FTL"));
    Options.usePollingTraps = !getenv("SIGNALS");
    if (getenv("BASELINE"))
        Options.thresholdForJITAfterWarmUp = Options.thresholdForJITSoon = atoi(getenv("BASELINE"));
    pthread_getcpuclockid(pthread_self(), &clockOfRuntime);
    JSRuntime *rt;
    JSContext *ctx = begin(&rt);
    collectEvery = getenv("EVERY") ? (uint32_t)atoi(getenv("EVERY")) : 0;
    for (int i = from; i < from + count; i++) {
        const char *script = scripts[getenv("ONLY") ? atoi(getenv("ONLY")) : i % numberOfScripts], *fault = NULL;
        int way = (int)(next() % 3);
        double limit = 1 + (double)(next() % 14000) / 1000;
        pthread_t thread;
        evaluate(ctx, "seen=0");
        running = script, runningWay = way;
        setitimer(ITIMER_REAL, &patience, NULL);
        double start = wall();
        wanted = start + limit;
        if (!way)
            Watchdog_setTimeLimit(VM_ensureWatchdog(rt), (uint64_t)(limit * 1e6), NULL, NULL);
        else if (way == 1)
            JS_SetInterruptHandler(rt, isOver, NULL);
        else
            pthread_create(&thread, NULL, endFromOutside, rt);
        JSValue v = evaluate(ctx, script);
        double end = wall(), cpuEnd = clockOf(CLOCK_THREAD_CPUTIME_ID);
        if (way == 2) {
            pthread_join(thread, NULL);
            if (cpuEnd - firedAt > slowestStop)
                slowestStop = cpuEnd - firedAt, slowest = script;
        }
        else if (way == 1)
            JS_SetInterruptHandler(rt, NULL, NULL);
        else
            Watchdog_setTimeLimit(VM_watchdog(rt), Watchdog_noTimeLimit, NULL, NULL);
        bool isTermination = VM_hasPendingTerminationException(rt);
        char text[160] = "no exception";
        if (JS_IsException(v)) {
            JSValue error = JS_GetException(ctx);
            bool isUncatchable = JS_IsUncatchableError(error);
            const char *letters = JS_ToCString(ctx, error);
            snprintf(text, sizeof text, "%s", letters ? letters : "?");
            JS_FreeCString(ctx, letters);
            JS_FreeValue(ctx, error);
            if (!isTermination || !isUncatchable || strcmp(text, "InternalError: interrupted"))
                fault = "another exception";
        } else
            fault = "it came back";
        if (!fault && end < wanted)
            fault = "too early";
        int seen = number(ctx, "seen");
        if (!fault && seen)
            fault = seen == 2 ? "a script saw it" : "a script went on behind it";
        if (!fault && number(ctx, "(function(){var n=0;for(var i=0;i<100;i++)n+=[i,1].map(x=>x*2)[1];return n})()") != 200)
            fault = "the runtime does not go on";
        double late = end - wanted;
        latest[way] = late > latest[way] ? late : latest[way];
        sum[way] += late;
        runs[way]++;
        if (!fault && late > (getenv("LATE") ? atof(getenv("LATE")) : 200))
            fault = "too late";
        if (fault) {
            if (wrong++ < 12)
                printf("%d, way %d, %.2f ms, %.2f late: %s: %s [%s]\n", i, way, limit, late, fault, script, text);
        }
        if (i % 200 == 199) {
            struct rusage use;
            getrusage(RUSAGE_SELF, &use);
            printf("%d: at most %ld MB\n", i + 1, use.ru_maxrss / 1024);
            fflush(stdout);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
            ctx = begin(&rt);
        }
    }
    static const char *const names[] = { "watchdog", "handler", "another thread" };
    for (int way = 0; way < 3; way++)
        printf("%s: %d, %.2f ms late on average, %.2f at most\n", names[way], runs[way], sum[way] / (runs[way] ? runs[way] : 1), latest[way]);
    printf("from the trap to the end at most %.2f ms of the processor: %s\n", slowestStop, slowest);
    printf("halts written %u times, met %u times\n", atomic_load(&VMTraps_haltsWritten), atomic_load(&VMTraps_haltsMet));
    printf("%d deadlines, %d wrong\n", count, wrong);
    if (getenv("SAY"))
        Baseline_say(stdout);
    return wrong != 0;
}
