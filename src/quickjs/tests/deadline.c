#include "harness.h"

#include <errno.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

/// Runs every built-in function whose work a script can make as long as it likes, each in a process of its own, against a deadline that the host
/// gives in the handler for interrupts. The host says it once, the script has to stop soon after it, and none of its functions may run behind it.
/// A few others are stopped at one question after the other. `LOKMA_DEADLINE_ONLY=<name>` runs one, and
/// `LOKMA_DEADLINE_ONLY=questions` those few, `LOKMA_DEADLINE_TIMES=1` prints how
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
    if (processor_time() <= wanted)
        return false;
    wanted = 1e18;
    return true;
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
    outcome->late = processor_time() - begun - DEADLINE;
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
    static const char last[] = "globalThis.ran ? 'a function ran behind the stop' : [3, 1, 2].sort().concat([4]).join()";
    JSValue after = JS_Eval(c, last, strlen(last), "after.js", JS_EVAL_TYPE_GLOBAL);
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
    if (!fits) {
        printf("FAIL there is no program %s\n", only ? only : "at all");
        exit(1);
    }
    return fits;
}

static int questions, stop_at_question;

static int is_the_question(JSContext *c, void *opaque)
{
    return ++questions == stop_at_question;
}

/// Stops each of these at its first question, then at its second one, from the eighth on at every eighth, until it ends before. The stop has to come out as a stop, although the
/// script catches what it can. The functions that a script leaves for the stack of an error must not run for it: they take away the memory over
/// which the function that is being stopped still goes.
static void stop_at_the_questions(void)
{
    static const char prepare[] = "globalThis.ran = 0; globalThis.fill = [];"
                                  "globalThis.t = new Float64Array(1 << 14).map((_, i) => i * 7919 % 16411); globalThis.a = Array.from(t);"
                                  "globalThis.expression = '/' + 'b'.repeat(1 << 18) + \"'\\u0101\" + 'b'.repeat(5000) + '/';"
                                  "globalThis.marks = 'a' + '\\u0301\\u0316'.repeat(1 << 13);"
                                  "Error.prepareStackTrace = () => { ran++; if (!t.buffer.detached) t.buffer.transfer(16); a.length = 0;"
                                  "    for (let i = 0; i < 40; i++) fill.push(new Float64Array(2000).fill(i)); return 'x'; };"
                                  "Object.defineProperty(Error, 'stackTraceLimit', { get() { ran++; return 5; } });";
    static const struct { const char *name, *source; int least; } asked[] = {
        { "sort of a typed array", "t.sort()", 20 },
        { "toSorted of a typed array", "t.toSorted()", 20 },
        { "sort of an array", "a.sort((x, y) => x - y)", 20 },
        { "sort of an array as texts", "a.sort()", 20 },
        { "join of a typed array", "t.join()", 1 },
        { "set of a typed array", "new Int32Array(1 << 14).set(t)", 1 },
        { "normalize", "marks.normalize('NFC')", 5 },
        { "a class", "new RegExp('[' + '\\\\p{L}'.repeat(200) + ']', 'iv')", 20 },
        { "an expression behind a parenthesis", "(0, eval)('(' + expression + ')')", 2 },
        { "an expression in the head of an arrow", "(0, eval)('((x = ' + expression + ') => x)')", 2 },
    };
    for (int i = 0; i < countof(asked); i++) {
        char source[400];
        snprintf(source, sizeof(source), "try { %s; 'ended' } catch (error) { 'caught ' + error }", asked[i].source);
        bool has_ended = false;
        for (stop_at_question = 1; !has_ended && stop_at_question < 400; stop_at_question += stop_at_question < 8 ? 1 : 8) {
            JSRuntime *r = JS_NewRuntime();
            JSContext *c = JS_NewContext(r);
            JS_FreeValue(c, JS_Eval(c, prepare, strlen(prepare), "prepare.js", JS_EVAL_TYPE_GLOBAL));
            questions = 0;
            JS_SetInterruptHandler(r, is_the_question, NULL);
            JSValue result = JS_Eval(c, source, strlen(source), "asked.js", JS_EVAL_TYPE_GLOBAL);
            JS_SetInterruptHandler(r, NULL, NULL);
            has_ended = questions < stop_at_question;
            JSValue error = JS_GetException(c);
            static const char last[] = "ran || fill.length ? 'a function ran' : [3, 1, 2].sort().join()";
            JSValue after = JS_Eval(c, last, strlen(last), "after.js", JS_EVAL_TYPE_GLOBAL);
            const char *text = JS_ToCString(c, has_ended || JS_IsException(result) ? after : result);
            checks++;
            if (has_ended ? JS_IsException(result) : !JS_IsUncatchableError(error) || !text || strcmp(text, "1,2,3")) {
                failures++;
                printf("FAIL %s, stopped at question %d: %s\n", asked[i].name, stop_at_question, text ? text : "?");
            }
            JS_FreeCString(c, text);
            JS_FreeValue(c, after);
            JS_FreeValue(c, error);
            JS_FreeValue(c, result);
            JS_FreeContext(c);
            JS_FreeRuntime(r);
        }
        checks++;
        if (!has_ended || questions < asked[i].least) {
            failures++;
            printf("FAIL %s asks %d times\n", asked[i].name, questions);
        } else if (getenv("LOKMA_DEADLINE_TIMES")) {
            printf("     asks %3d times  %s\n", questions, asked[i].name);
        }
    }
}

int main(void)
{
    outcomes = mmap(NULL, sizeof(Outcome) * 512, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    const char *only = getenv("LOKMA_DEADLINE_ONLY");
    bool is_about_questions = only && !strcmp(only, "questions");
    int count = is_about_questions ? 0 : read_names(), next = 0, running = 0;
    pid_t processes[512];
    while (next < count || running) {
        while (running < WORKERS && next < count) {
            fflush(stdout);
            processes[next] = fork();
            if (processes[next] < 0) {
                printf("FAIL a process cannot be started: %s\n", strerror(errno));
                return 1;
            }
            if (processes[next] == 0) {
                setitimer(ITIMER_VIRTUAL, &(struct itimerval){ .it_value.tv_sec = NEVER / 1000 }, NULL);
                run_one(next);
                _exit(0);
            }
            next++;
            running++;
        }
        int status, index = 0;
        pid_t done = wait(&status);
        if (done < 0 && errno == EINTR)
            continue;
        if (done < 0) {
            printf("FAIL the processes are lost: %s\n", strerror(errno));
            return 1;
        }
        while (index < next && processes[index] != done)
            index++;
        if (index < next && status != 0) {
            outcomes[index].has_ended = false;
            snprintf(outcomes[index].error, sizeof(outcomes[index].error), WIFSIGNALED(status) ? "(signal %d)" : "(code %d)", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        }
        running--;
    }
    for (int i = 0; i < count; i++) {
        Outcome *o = &outcomes[i];
        bool fine = o->has_ended && o->was_stopped && o->late < LATE;
        checks++;
        if (!fine) {
            failures++;
            printf("FAIL %s: %s, %d ms after the deadline %s\n", o->name, !o->has_ended ? "never stops, or not well" : o->was_stopped ? "stops late" : "is not stopped", o->late, o->error);
        } else if (getenv("LOKMA_DEADLINE_TIMES")) {
            printf("     %4d ms  %s\n", o->late, o->name);
        }
    }
    if (!only || is_about_questions)
        stop_at_the_questions();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
