#include "harness.h"

#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

/// Runs every built-in function whose work a script can make as long as it likes, each in a process of its own, against a deadline that the host
/// gives in the handler for interrupts. It has to stop soon after it. `LOKMA_DEADLINE_ONLY=<name>` runs one, `LOKMA_DEADLINE_TIMES=1` prints how
/// long each took to stop.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char programs[] = {
#embed "deadline/programs.js"
    , 0
};

enum {
    /// When the host wants a stop, in milliseconds of the processor.
    DEADLINE = 60,
    /// How much later the script may stop at most, and when it counts as one that never stops. The sanitizers make everything up to twenty times
    /// slower, and a collection at every allocation makes it slower still.
#ifdef FORCE_GC_AT_MALLOC
    LATE = 9000,
    NEVER = 20000,
#else
    LATE = 700,
    NEVER = 6000,
#endif
    WORKERS = 3,
};

typedef struct Outcome {
    char name[60];
    char error[120];
    int late;
    bool has_ended, was_stopped;
} Outcome;

static Outcome *outcomes;
static double wanted;

static double processor_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now);
    return now.tv_sec * 1e3 + now.tv_nsec / 1e6;
}

static int is_late(JSContext *c, void *opaque)
{
    return processor_time() > wanted;
}

static void run_one(int index)
{
    Outcome *outcome = &outcomes[index];
    JSRuntime *r = JS_NewRuntime();
    JSContext *c = JS_NewContext(r);
    JS_SetMaxStackSize(r, 1024 * 1024);
    JS_SetMemoryLimit(r, (size_t)200 << 20);
    JS_SetInterruptHandler(r, is_late, NULL);
    wanted = 1e18;
    JSValue all = JS_Eval(c, programs, strlen(programs), "programs.js", JS_EVAL_TYPE_GLOBAL);
    JSValue function = JS_GetPropertyStr(c, all, outcome->name);
    double begun = processor_time();
    wanted = begun + DEADLINE;
    JSValue result = JS_Call(c, function, JS_UNDEFINED, 0, NULL);
    outcome->late = processor_time() - wanted;
    wanted = 1e18;
    if (JS_IsException(result)) {
        JSValue error = JS_GetException(c);
        const char *text = JS_ToCString(c, error);
        snprintf(outcome->error, sizeof(outcome->error), "%s", text ? text : "?");
        outcome->was_stopped = JS_IsUncatchableError(error);
        JS_FreeCString(c, text);
        JS_FreeValue(c, error);
    }
    JS_FreeValue(c, result);
    JSValue after = JS_Eval(c, "[3, 1, 2].sort().concat([4]).join()", 35, "after.js", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_ToCString(c, after);
    if (!text || strcmp(text, "1,2,3,4"))
        snprintf(outcome->error, sizeof(outcome->error), "afterwards: %s", text ? text : "?");
    else
        outcome->has_ended = true;
    JS_FreeCString(c, text);
    JS_FreeValue(c, after);
    JS_FreeValue(c, function);
    JS_FreeValue(c, all);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

static int read_names(void)
{
    int fits = 0;
    JSRuntime *r = JS_NewRuntime();
    JSContext *c = JS_NewContext(r);
    JSValue all = JS_Eval(c, programs, strlen(programs), "programs.js", JS_EVAL_TYPE_GLOBAL);
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    if (JS_IsException(all) || JS_GetOwnPropertyNames(c, &names, &count, all, JS_GPN_STRING_MASK)) {
        JSValue error = JS_GetException(c);
        printf("FAIL the programs cannot be read: %s\n", JS_ToCString(c, error));
        exit(1);
    }
    const char *only = getenv("LOKMA_DEADLINE_ONLY");
    for (uint32_t i = 0; i < count; i++) {
        const char *name = JS_AtomToCString(c, names[i].atom);
        if (!only || !strcmp(only, name))
            snprintf(outcomes[fits++].name, sizeof(outcomes[0].name), "%s", name);
        JS_FreeCString(c, name);
    }
    JS_FreePropertyEnum(c, names, count);
    JS_FreeValue(c, all);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
    return fits;
}

int main(void)
{
    outcomes = mmap(NULL, sizeof(Outcome) * 512, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    int count = read_names(), next = 0, running = 0;
    while (next < count || running) {
        while (running < WORKERS && next < count) {
            fflush(stdout);
            if (fork() == 0) {
                setitimer(ITIMER_VIRTUAL, &(struct itimerval){ .it_value.tv_sec = NEVER / 1000 }, NULL);
                run_one(next);
                _exit(0);
            }
            next++;
            running++;
        }
        int status;
        if (wait(&status) < 0)
            break;
        running--;
    }
    for (int i = 0; i < count; i++) {
        Outcome *o = &outcomes[i];
        bool fine = o->has_ended && o->late < LATE;
        checks++;
        if (!fine) {
            failures++;
            printf("FAIL %s: %s, %d ms after the deadline %s\n", o->name, o->has_ended ? "stops late" : "never stops, or not well", o->late, o->error);
        } else if (getenv("LOKMA_DEADLINE_TIMES")) {
            printf("     %4d ms  %s%s%s\n", o->late, o->name, o->was_stopped ? "" : ": ended by itself ", o->was_stopped ? "" : o->error);
        }
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
