/// What a host sees of a stop: JS_SetInterruptHandler(), JS_SetMaxStackSize(), JS_GetException(), VM_notifyNeedTermination() and the watchdog, one case after the other in one runtime.
#define main mainOfPrograms
#include "main.c"
#undef main
#include "ready.h"
#include "Watchdog.h"

static JSRuntime *rt;
static JSContext *ctx;
static JSValue evaluate(const char *script) { return JS_Eval(ctx, script, strlen(script), "stops.js", JS_EVAL_TYPE_GLOBAL); }
static double wall(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}
/// The letters of the value, "stopped" for a stop, "throws ..." for another exception.
static const char *say(const char *script)
{
    static char text[200];
    JSValue v = evaluate(script);
    bool isStop = VM_hasPendingTerminationException(rt), threw = JS_IsException(v);
    if (threw)
        v = JS_GetException(ctx);
    if (isStop) {
        CHECK(JS_IsUncatchableError(v));
        CHECK(!JS_HasException(ctx));
    }
    const char *letters = JS_ToCString(ctx, v);
    snprintf(text, sizeof text, "%s%s", isStop ? "stopped " : threw ? "throws " : "", letters ? letters : "?");
    JS_FreeCString(ctx, letters);
    JS_FreeValue(ctx, v);
    return text;
}
static int failed, checks;
static void expect(int line, const char *script, const char *wanted)
{
    const char *got = say(script);
    checks++;
    if (strcmp(got, wanted) && ++failed)
        printf("stops.c:%d: %s: \"%s\", wanted \"%s\"\n", line, script, got, wanted);
}
#define EXPECT(script, wanted) expect(__LINE__, script, wanted)
#define STOPPED "stopped InternalError: interrupted"

static int questions, stopsFrom, stopsUntil;
static int countsQuestions(JSContext *c, void *opaque)
{
    CHECK(c && opaque == &questions && JS_GetRuntime(c) == rt);
    questions++;
    return questions >= stopsFrom && questions < stopsUntil;
}
static void ask(int from, int until)
{
    questions = 0;
    stopsFrom = from;
    stopsUntil = until;
    JS_SetInterruptHandler(rt, countsQuestions, &questions);
}

static JSValue notify(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc, (void)argv;
    VM_notifyNeedTermination(JS_GetRuntime(c), Termination_Requested);
    return JS_UNDEFINED;
}
/// A function of the host that swallows whatever its argument throws.
static JSValue swallow(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc;
    JSValue v = JS_Call(c, argv[0], JS_UNDEFINED, 0, NULL);
    if (JS_IsException(v))
        JS_FreeValue(c, JS_GetException(c));
    JS_FreeValue(c, v);
    return JS_UNDEFINED;
}
/// Takes the exception and throws the same value again.
static JSValue passOn(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc;
    JSValue v = JS_Call(c, argv[0], JS_UNDEFINED, 0, NULL);
    return JS_IsException(v) ? JS_Throw(c, JS_GetException(c)) : v;
}
static JSValue setStack(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t size;
    (void)self, (void)argc;
    CHECK(!JS_ToInt32(c, &size, argv[0]));
    JS_SetMaxStackSize(JS_GetRuntime(c), (size_t)size);
    return JS_UNDEFINED;
}
static JSValue forcePoll(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc, (void)argv;
    js_force_poll(c);
    return JS_UNDEFINED;
}
static JSValue nap(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)c, (void)self, (void)argc, (void)argv;
    usleep(60000);
    return JS_UNDEFINED;
}
static JSValue handlerOff(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self, (void)argc, (void)argv;
    JS_SetInterruptHandler(JS_GetRuntime(c), NULL, NULL);
    return JS_UNDEFINED;
}
static int asked, refusals;
static bool refusesSomeTimes(JSGlobalObject *c, void *data)
{
    (void)c;
    CHECK(data == &asked);
    return asked++ >= refusals;
}
static bool takesMoreTime(JSGlobalObject *c, void *data)
{
    CHECK(data == &asked && !asked++);
    Watchdog_setTimeLimit(VM_watchdog(JSGlobalObject_vm(c)), 30000000, NULL, NULL);
    return false;
}
static bool switchesItOff(JSGlobalObject *c, void *data)
{
    (void)data;
    asked++;
    Watchdog_setTimeLimit(VM_watchdog(JSGlobalObject_vm(c)), Watchdog_noTimeLimit, NULL, NULL);
    return false;
}

static void give(const char *name, JSCFunction *function)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, name, JS_NewCFunction(ctx, function, name, 1));
    JS_FreeValue(ctx, global);
}
static void begin(void)
{
    rt = JS_NewRuntime();
    if (getenv("BASELINE"))
        readyJIT(rt);
    ctx = newRealm(rt, kindOfRealm());
    give("notify", notify), give("swallow", swallow), give("passOn", passOn), give("setStack", setStack), give("poll", forcePoll), give("nap", nap), give("handlerOff", handlerOff);
}
static void end(void)
{
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

int main(void)
{
    enum { never = 1 << 30 };
    Options_initialize();
    Options.useJIT = Options.useBaselineJIT = getenv("BASELINE");
    Options.useDFGJIT = Options.useFTLJIT = Options.useConcurrentJIT = false;
    if (getenv("BASELINE"))
        Options.thresholdForJITAfterWarmUp = Options.thresholdForJITSoon = 0;
    begin();
    EXPECT("var i=0,n=0;for(;i<1e5;i++);i", "100000");

    ask(never, never);
    EXPECT("i=0;for(;i<100;i++);i", "100");
    CHECK(!questions);
    ask(3, never);
    EXPECT("i=0;for(;;)i++", STOPPED);
    CHECK(questions == 3);
    EXPECT("i>100", "true");
    questions = 0;
    ask(1, 2);
    EXPECT("function f(){for(;;);} try{f()}catch(e){n=1}finally{n=2}", STOPPED);
    EXPECT("n", "0");
    CHECK(questions == 1);
    ask(1, 2);
    double start = wall();
    EXPECT("i=0;while(i<1e7)i++;poll();for(var j=0;j<9;j++);n=3", STOPPED);
    CHECK(wall() - start < 20000);
    EXPECT("n", "0");
    JS_SetInterruptHandler(rt, NULL, NULL);
    questions = 0;
    EXPECT("poll();for(i=0;i<1e6;i++);i", "1000000");
    CHECK(!questions);

    ask(1, never);
    EXPECT("swallow(f);n=4;for(;;);", STOPPED);
    ask(1, 2);
    EXPECT("swallow(f);for(i=0;i<10;i++);n=5", "5");
    CHECK(questions >= 2);
    ask(1, never);
    EXPECT("try{passOn(f)}catch(e){n=6}", STOPPED);
    EXPECT("n", "5");
    JS_SetInterruptHandler(rt, NULL, NULL);

    EXPECT("notify();for(;;);", STOPPED);
    EXPECT("try{notify();for(;;);}catch(e){n=7}", STOPPED);
    EXPECT("swallow(()=>{notify();for(;;);});n=8;for(;;);", STOPPED);
    EXPECT("n", "8");
    EXPECT("1+1", "2");
    VM_notifyNeedTermination(rt, Termination_Requested);
    EXPECT("n=9;for(;;);", STOPPED);
    EXPECT("n", "8");
    EXPECT("i=0;for(;i<100;i++);i", "100");
    EXPECT("function a(){notify();return b()} function b(){return 1} try{a()}catch(e){n=e instanceof RangeError?10:11}", STOPPED);
    EXPECT("n", "8");

    EXPECT("function r(x){return r(x+1)+1} try{r(0)}catch(e){e.name}", "RangeError");
    EXPECT("var depth=0;function d(){depth++;d()} try{d()}catch(e){} depth>100", "true");
    EXPECT("var whole=depth;setStack(1<<17);depth=0;try{d()}catch(e){} depth>0&&depth<whole", "true");
    EXPECT("notify();setStack(1<<20);d()", STOPPED);
    EXPECT("depth=0;try{d()}catch(e){} depth>whole/2", "true");
    EXPECT("setStack(0);for(i=0;i<10;i++);i", "10");
    EXPECT("setStack(1<<18);notify();r(0)", STOPPED);
    EXPECT("try{r(0)}catch(e){e.name}", "RangeError");
    JS_SetMaxStackSize(rt, 1 << 20);

    ask(never, never);
    EXPECT("handlerOff();nap();for(i=0;i<5e6;i++);i", "5000000");
    CHECK(!questions);
    Watchdog_setTimeLimit(VM_watchdog(rt), UINT64_C(3000000000), NULL, NULL);
    EXPECT("1", "1");
    Watchdog_setTimeLimit(VM_watchdog(rt), 5000000, NULL, NULL);
    double begun = wall();
    EXPECT("for(;;);", STOPPED);
    CHECK(wall() - begun < 2000);
    refusals = 4;
    Watchdog_setTimeLimit(VM_ensureWatchdog(rt), 3000000, refusesSomeTimes, &asked);
    start = wall();
    EXPECT("for(;;);", STOPPED);
    CHECK(asked == 5 && wall() - start >= 15);
    asked = 0;
    Watchdog_setTimeLimit(VM_watchdog(rt), 2000000, takesMoreTime, &asked);
    start = wall();
    EXPECT("for(;;);", STOPPED);
    CHECK(asked == 1 && wall() - start >= 32);
    asked = 0;
    Watchdog_setTimeLimit(VM_watchdog(rt), 1000000, switchesItOff, &asked);
    EXPECT("for(i=0;i<3e6;i++);i", "3000000");
    CHECK(asked == 1);
    Watchdog_setTimeLimit(VM_watchdog(rt), 2000000, NULL, NULL);
    usleep(5000);
    EXPECT("for(i=0;i<100;i++);i", "100");
    EXPECT("for(;;);", STOPPED);
    Watchdog_setTimeLimit(VM_watchdog(rt), 30000000, NULL, NULL);
    EXPECT("nap();for(i=0;i<100;i++);i", "100");
    VMTraps_fireTrap(rt, NeedDebuggerBreak | NeedStopTheWorld | NeedShellTimeoutCheck);
    Watchdog_setTimeLimit(VM_watchdog(rt), Watchdog_noTimeLimit, NULL, NULL);
    EXPECT("for(i=0;i<100;i++);i", "100");
    VMTraps_deferTermination(rt);
    EXPECT("notify();for(i=0;i<100;i++);i", "100");
    VMTraps_undoDeferTermination(rt, true);
    EXPECT("for(;;);", STOPPED);

    for (int i = 0; i < 20; i++) {
        end();
        begin();
        Watchdog_setTimeLimit(VM_ensureWatchdog(rt), 2000000 + (uint64_t)i * 100000, NULL, NULL);
        EXPECT("1", "1");
    }
    end();
    usleep(10000);
    printf("%d checks, %d wrong\n", checks, failed);
    return failed != 0;
}
