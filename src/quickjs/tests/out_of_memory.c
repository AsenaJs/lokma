#include "harness.h"

#include <errno.h>
#include <execinfo.h>
#include <limits.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
extern char __executable_start __asm("__mh_execute_header");
#else
extern char __executable_start;
#endif

/// Runs small programs again and again while one allocation fails, each time a later one, and compares what comes out: the right result or an
/// error that says out of memory, nothing else. Then memory is there again, and the same program in the same runtime has to give the right result
/// and leave nothing behind.
///
/// `LOKMA_OOM=all` tries every allocation, each in a runtime of its own, without it a part of them. `LOKMA_OOM_ONLY=<program>:<way>:<number>` runs one case in this process and
/// prints the stack of the allocation that fails. `LOKMA_OOM_PROGRAM=<name>` takes one program. `LOKMA_OOM_STACKS=<file>` writes the addresses of
/// each finding.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char programs[] = {
#embed "out_of_memory/programs.js"
    , 0
};

/// Which places the short form takes in this build, and how many for a program.
#ifdef FORCE_GC_AT_MALLOC
#define SHARE 2
#define PLACES 5
#elif defined(LOKMA_JIT)
#define SHARE 1
#define PLACES 24
#else
#define SHARE 0
#define PLACES 24
#endif

typedef enum Way {
    COLD_ONE,
    COLD_REST,
    WARM_ONE,
    WARM_REST,
    COLD_LIMIT,
    WARM_LIMIT,
    BIRTH_ONE,
    BIRTH_REST,
    WAYS,
} Way;

static const char *const way_names[WAYS] = { "cold-one", "cold-rest", "warm-one", "warm-rest", "cold-limit", "warm-limit", "birth-one", "birth-rest" };

#define MAX_TASKS 1024
#define MAX_FINDINGS 40000
#define MAX_WORKERS 16
#define STACK_DEPTH 28

typedef struct Finding {
    int program, way, number;
    int depth;
    char text[200];
    void *stack[STACK_DEPTH];
} Finding;

typedef struct Shared {
    _Atomic int next_task;
    _Atomic int finding_count;
    _Atomic long runs;
    struct {
        _Atomic int task, number, stage;
        int depth;
        void *stack[STACK_DEPTH];
    } workers[MAX_WORKERS];
    int reached[MAX_TASKS];
    long time[MAX_TASKS];
    Finding findings[MAX_FINDINGS];
} Shared;

typedef struct Program {
    char *name, *source, *expected;
} Program;

static Shared *shared;
static Program listed[256];
static int program_count;
static bool keeps_stacks, shows_stack;

static struct {
    long count;
    long fails_at;
    bool rest, on, hit, is_early;
    long outstanding;
    int depth;
    void *stack[STACK_DEPTH];
} faults;

extern void __sanitizer_print_stack_trace(void) __attribute__((weak));

/// Each worker frees all that it takes, again and again. What the sanitizer keeps of that stays small, for all of them together.
const char *__asan_default_options(void)
{
    return "quarantine_size_mb=8:malloc_context_size=4:detect_leaks=0:abort_on_error=0";
}

static bool refused(void)
{
    if (!faults.on || faults.is_early)
        return false;
    long number = faults.count++;
    if (number < faults.fails_at || (number > faults.fails_at && !faults.rest))
        return false;
    if (!faults.hit) {
        faults.hit = true;
        if (keeps_stacks)
            faults.depth = backtrace(faults.stack, STACK_DEPTH);
        if (shows_stack && __sanitizer_print_stack_trace) {
            printf("the allocation that fails:\n");
            fflush(stdout);
            __sanitizer_print_stack_trace();
        }
    }
    return true;
}

static void *test_calloc(void *opaque, size_t count, size_t size)
{
    void *ptr = refused() ? NULL : calloc(count, size);
    faults.outstanding += ptr != NULL;
    return ptr;
}

static void *test_malloc(void *opaque, size_t size)
{
    void *ptr = refused() ? NULL : malloc(size);
    faults.outstanding += ptr != NULL;
    return ptr;
}

static void test_free(void *opaque, void *ptr)
{
    faults.outstanding -= ptr != NULL;
    free(ptr);
}

static void *test_realloc(void *opaque, void *ptr, size_t size)
{
    return refused() ? NULL : realloc(ptr, size);
}

static size_t test_usable_size(const void *ptr)
{
    return js__malloc_usable_size(ptr);
}

static const JSMallocFunctions test_functions = { test_calloc, test_malloc, test_free, test_realloc, test_usable_size };

/// Modules that import each other in a ring, over one that waits. `late` counts the allocations only from the last step of the lowest one on.
static const struct { const char *name, *source; } graph[] = {
    { "graph-top", "import { sum, d, fromA } from 'graph-a'; import c from 'graph-c'; export default [sum(), d, fromA, c()].join()" },
    { "graph-a", "import { b } from 'graph-b'; import * as c from 'graph-c'; export let a = 1; export function sum() { return b + c.c } export * from 'graph-c'; export { d } from 'graph-d'" },
    { "graph-b", "import { sum } from 'graph-a'; export const b = 2, later = () => sum(); export { d } from 'graph-d'" },
    { "graph-c", "export { a as fromA } from 'graph-a'; export const c = 3; export default function () { return c }" },
    { "graph-d", "import { t } from 'graph-wait'; export const d = t + 1; export * as inner from 'graph-b'" },
    { "graph-side", "import { t } from 'graph-wait'; import { d } from 'graph-d'; export default t + d" },
    { "graph-wait", "await null; export let t = 10; await Promise.resolve(); late(); t++" },
};

static JSModuleDef *load_module(JSContext *c, const char *name, void *opaque)
{
    char source[600];
    for (size_t i = 0; i < countof(graph); i++)
        if (!strcmp(name, graph[i].name)) {
            JSValue known = JS_Eval(c, graph[i].source, strlen(graph[i].source), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
            if (JS_IsException(known))
                return NULL;
            JSModuleDef *m = JS_VALUE_GET_PTR(known);
            JS_FreeValue(c, known);
            return m;
        }
    if (!strncmp(name, "top", 3))
        snprintf(source, sizeof(source), "import * as below from 'two%s'; import Other from 'two%s'; export const name = '%s'; export let value = 7; export function up() { return below.up() ? ++value : 0 } export { value as other }; export default class { x = new Other().x }", name + 3, name + 3, name);
    else if (!strncmp(name, "two", 3))
        snprintf(source, sizeof(source), "import { up as next, name as under } from 'under%s'; export * from 'last%s'; import * as all from 'last%s'; export const name = '%s'; export let value = 7; export function up() { return next() ? ++value : 0 } export { value as other }; const later = await Promise.resolve(3); export default class { x = under === 'under%s' && all.up ? later : 0 }", name + 3, name + 3, name + 3, name, name + 3);
    else
        snprintf(source, sizeof(source), "import { value as again } from '%s'; export const name = import.meta ? '%s' : ''; export let value = 7; export function up() { return ++value + (again ? 0 : 1) } export { value as other }; export default class Made { #x = 3; get x() { return this.#x } }", name, name);
    JSValue made = JS_Eval(c, source, strlen(source), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(made))
        return NULL;
    JSModuleDef *m = JS_VALUE_GET_PTR(made);
    JS_FreeValue(c, made);
    return m;
}

/// The planted mistake: without memory it gives another number and says nothing.
static JSValue careless(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    int n = 0;
    JS_ToInt32(c, &n, argv[0]);
    void *block = js_malloc_rt(JS_GetRuntime(c), 5000);
    js_free_rt(JS_GetRuntime(c), block);
    return JS_NewInt32(c, block ? n : n + 1);
}

/// For a program whose name ends with `late`: from here on allocations count and fail, what comes before has all the memory it wants. A program
/// that has run before has its modules and does not come here again, so everything counts then.
static JSValue late(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    faults.is_early = false;
    return JS_UNDEFINED;
}

static bool begins_late(const Program *program)
{
    size_t length = strlen(program->name);
    return length > 4 && !strcmp(program->name + length - 4, "late");
}

static const JSCFunctionListEntry host_functions[] = {
    JS_CFUNC_DEF("late", 0, late),
    JS_CFUNC_DEF("careless", 1, careless),
};

/// The text of a value, while memory is there.
static void text_of(JSContext *c, JSValueConst value, char *text, size_t size)
{
    const char *s = JS_ToCString(c, value);
    snprintf(text, size, "%s", s ? s : "(no text)");
    if (s)
        JS_FreeCString(c, s);
    else
        JS_FreeValue(c, JS_GetException(c));
}

typedef struct Outcome {
    bool is_error;
    char text[4096];
} Outcome;

/// Takes the pending exception. An error is right when it is one of out of memory, or the null that is thrown when no error can be made.
static void take_error(JSContext *c, JSValue error, Outcome *outcome)
{
    if (outcome->is_error) {
        JS_FreeValue(c, error);
        return;
    }
    outcome->is_error = true;
    bool before = faults.on;
    size_t limit = c->rt->malloc_state.malloc_limit;
    faults.on = false;
    JS_SetMemoryLimit(c->rt, 0);
    text_of(c, error, outcome->text, sizeof(outcome->text));
    if (JS_IsUninitialized(error))
        snprintf(outcome->text, sizeof(outcome->text), "(an exception without a value)");
    JS_FreeValue(c, error);
    c->rt->malloc_state.malloc_limit = limit;
    faults.on = before;
}

static bool is_out_of_memory(const Outcome *outcome)
{
    return outcome->is_error && (!strcmp(outcome->text, "RangeError: Out of memory") || !strcmp(outcome->text, "null"));
}

/// Runs the program with its jobs. The text is that of the value, of the settled promise, or of the first error.
static void run_program(JSContext *c, const Program *program, JSValueConst function, Outcome *outcome)
{
    JSRuntime *r = JS_GetRuntime(c);
    outcome->is_error = false;
    outcome->text[0] = 0;
    JSValue value;
    if (JS_IsUndefined(function)) {
        JSValue made = JS_Eval(c, program->source, strlen(program->source), "program.js", JS_EVAL_TYPE_GLOBAL);
        value = JS_IsException(made) ? made : JS_Call(c, made, JS_UNDEFINED, 0, NULL);
        if (!JS_IsException(made))
            JS_FreeValue(c, made);
    } else {
        value = JS_Call(c, function, JS_UNDEFINED, 0, NULL);
    }
    if (JS_IsException(value))
        take_error(c, JS_GetException(c), outcome);
    bool pending = JS_HasException(c);
    JSContext *job;
    int done;
    while (!pending && (done = JS_ExecutePendingJob(r, &job)) != 0) {
        if (done < 0)
            take_error(c, JS_GetException(c), outcome);
        pending = JS_HasException(c);
    }
    bool on = faults.on;
    size_t limit = r->malloc_state.malloc_limit;
    faults.on = false;
    JS_SetMemoryLimit(r, 0);
    if (pending) {
        char left[1000], given[1000];
        JSValue error = JS_GetException(c);
        text_of(c, error, left, sizeof(left));
        JS_FreeValue(c, error);
        text_of(c, value, given, sizeof(given));
        outcome->is_error = false;
        snprintf(outcome->text, sizeof(outcome->text), "(left behind: %s) %s", left, given);
        while (JS_ExecutePendingJob(r, &job) != 0)
            if (JS_HasException(c))
                JS_FreeValue(c, JS_GetException(c));
    } else if (!outcome->is_error) {
        if (JS_IsPromise(value)) {
            JSValue result = JS_PromiseResult(c, value);
            switch (JS_PromiseState(c, value)) {
            case JS_PROMISE_PENDING:
                snprintf(outcome->text, sizeof(outcome->text), "(a promise that never settles)");
                break;
            case JS_PROMISE_REJECTED:
                take_error(c, js_dup(result), outcome);
                break;
            default:
                text_of(c, result, outcome->text, sizeof(outcome->text));
            }
            JS_FreeValue(c, result);
        } else {
            text_of(c, value, outcome->text, sizeof(outcome->text));
        }
    }
    JS_FreeValue(c, value);
    r->malloc_state.malloc_limit = limit;
    faults.on = on;
}

static void find(int program, Way way, int number, int depth, void *const *stack, const char *format, ...)
{
    int index = atomic_fetch_add(&shared->finding_count, 1);
    if (index >= MAX_FINDINGS)
        return;
    Finding *f = &shared->findings[index];
    f->program = program;
    f->way = way;
    f->number = number;
    f->depth = depth;
    memcpy(f->stack, stack, sizeof(f->stack));
    va_list ap;
    va_start(ap, format);
    vsnprintf(f->text, sizeof(f->text), format, ap);
    va_end(ap);
}

static int worker_index;

static void stage(int number)
{
    if (shared)
        atomic_store(&shared->workers[worker_index].stage, number);
}

static void add_host_functions(JSContext *c)
{
    JSValue global = JS_GetGlobalObject(c);
    JS_SetPropertyFunctionList(c, global, host_functions, countof(host_functions));
    JS_FreeValue(c, global);
}

/// `fails_at` is the allocation that fails while the runtime and its context are made, or -1.
static JSRuntime *new_runtime(JSContext **c, int fails_at, bool rest)
{
    faults = (typeof(faults)){ .on = fails_at >= 0, .fails_at = fails_at, .rest = rest };
    JSRuntime *r = JS_NewRuntime2(&test_functions, NULL);
    *c = NULL;
    if (r) {
        JS_SetMaxStackSize(r, 1024 * 1024);
        JS_SetModuleLoaderFunc(r, NULL, load_module, NULL);
        *c = JS_NewContext(r);
    }
    faults.on = false;
    if (*c)
        add_host_functions(*c);
    return r;
}

/// The end of a runtime: nothing may be left of it.
static void end_runtime(JSRuntime *r, JSContext *c, int index, Way way, int number)
{
    void *none[STACK_DEPTH] = {};
    stage(3);
    JS_RunGC(r);
    JS_FreeContext(c);
    JS_RunGC(r);
    if (!list_empty(&r->gc_obj_list)) {
        find(index, way, number, 0, none, "LEAK objects are left");
        return;
    }
    stage(4);
    JS_FreeRuntime(r);
    if (faults.outstanding)
        find(index, way, number, 0, none, "LEAK %ld blocks are left", faults.outstanding);
}

/// A module that could not be evaluated keeps its error, as the language has it.
static bool may_stay_out_of_memory(const Program *program, const Outcome *outcome)
{
    return !strncmp(program->name, "modules-kept", 12) && is_out_of_memory(outcome);
}

/// One run of a program with a fault, and what comes after it. Whether the fault was reached.
static bool try_case(int index, Way way, int number)
{
    const Program *program = &listed[index];
    static Outcome outcome;
    JSContext *c;
    bool birth = way == BIRTH_ONE || way == BIRTH_REST;
    stage(birth ? 1 : 0);
    JSRuntime *r = new_runtime(&c, birth ? number : -1, way == BIRTH_REST);
    JSValue function = JS_UNDEFINED;
    bool warm = way == WARM_ONE || way == WARM_REST || way == WARM_LIMIT;
    bool limit = way == COLD_LIMIT || way == WARM_LIMIT;
    bool born = faults.hit;

    if (birth && c && JS_HasException(c)) {
        find(index, way, number, faults.depth, faults.stack, "WRONG a context and an exception");
        JS_FreeValue(c, JS_GetException(c));
    }
    if (birth && !c) {
        if (r && !(c = JS_NewContext(r))) {
            find(index, way, number, faults.depth, faults.stack, "AFTER no context");
            return born;
        }
        if (c)
            add_host_functions(c);
        if (!r) {
            if (faults.outstanding)
                find(index, way, number, faults.depth, faults.stack, "LEAK %ld blocks are left", faults.outstanding);
            return born;
        }
    }
    if (warm) {
        function = JS_Eval(c, program->source, strlen(program->source), "program.js", JS_EVAL_TYPE_GLOBAL);
        for (int i = 0; i < 3; i++)
            run_program(c, program, function, &outcome);
    }
    if (limit) {
        JSMemoryUsage usage;
        JS_ComputeMemoryUsage(r, &usage);
        JS_SetMemoryLimit(r, usage.malloc_size + (size_t)number * 517);
    } else if (!birth) {
        faults.fails_at = number;
        faults.rest = way == COLD_REST || way == WARM_REST;
        faults.is_early = begins_late(program) && !warm;
        faults.on = true;
    }
    stage(1);
    run_program(c, program, function, &outcome);
    faults.on = false;
    JS_SetMemoryLimit(r, 0);
    bool hit = limit ? outcome.is_error : faults.hit;
    int depth = faults.depth;
    void *stack[STACK_DEPTH];
    memcpy(stack, faults.stack, sizeof(stack));
    if (shared) {
        shared->workers[worker_index].depth = depth;
        memcpy(shared->workers[worker_index].stack, stack, sizeof(stack));
    }
    if (outcome.is_error ? !is_out_of_memory(&outcome) : strcmp(outcome.text, program->expected))
        find(index, way, number, depth, stack, "%s %.90s in place of %.60s", outcome.is_error ? "ERROR" : "WRONG", outcome.text, program->expected);

    stage(2);
    for (int i = 0; i < 2; i++) {
        run_program(c, program, function, &outcome);
        if ((outcome.is_error || strcmp(outcome.text, program->expected)) && !may_stay_out_of_memory(program, &outcome)) {
            find(index, way, number, depth, stack, "AFTER %.90s in place of %.60s", outcome.text, program->expected);
            break;
        }
    }
    JS_FreeValue(c, function);
    run_program(c, program, JS_UNDEFINED, &outcome);
    if ((outcome.is_error || strcmp(outcome.text, program->expected)) && !may_stay_out_of_memory(program, &outcome))
        find(index, way, number, depth, stack, "ANEW %.90s in place of %.60s", outcome.text, program->expected);
    end_runtime(r, c, index, way, number);
    return hit;
}

static int only_program = -1;
static bool tries_all;
static int seconds = 30;

static bool next_task(int *task)
{
    for (;;) {
        *task = atomic_fetch_add(&shared->next_task, 1);
        if (*task >= program_count * WAYS)
            return false;
        bool birth = *task % WAYS == BIRTH_ONE || *task % WAYS == BIRTH_REST;
        bool realm = !strcmp(listed[*task / WAYS].name, "realm");
        if (birth ? !realm : realm && (*task % WAYS != COLD_ONE || (SHARE == 2 && !tries_all)))
            continue;
        if (only_program < 0 || *task / WAYS == only_program)
            return true;
    }
}

/// The short form: one runtime for a program in one way, in which allocations fail at places that lie apart as far as `PLACES` makes them, and
/// after each the program has to give the right result. A program with more allocations is covered more thinly. The builds take other places.
static void try_places(int task, int first)
{
    int index = task / WAYS, way = task % WAYS;
    const Program *program = &listed[index];
    static Outcome outcome;
    JSContext *c;
    bool warm = way == WARM_ONE || way == WARM_REST || way == WARM_LIMIT, limit = way == COLD_LIMIT || way == WARM_LIMIT;

    stage(0);
    JSRuntime *r = new_runtime(&c, -1, false);
    JSValue function = warm ? JS_Eval(c, program->source, strlen(program->source), "program.js", JS_EVAL_TYPE_GLOBAL) : JS_UNDEFINED;
    for (int i = 0; i < 2; i++)
        run_program(c, program, function, &outcome);
    faults.count = 0;
    faults.fails_at = LONG_MAX;
    faults.on = true;
    run_program(c, program, function, &outcome);
    faults.on = false;
    int length = limit ? 1 << 12 : faults.count;
    int step = limit ? 1 : max_int(length / PLACES, 1);
    for (int number = limit ? 0 : (step * SHARE / 3 + task) % step; number < length; number += limit ? 1 + number * (2 + SHARE) / 5 : step) {
        if (number < first)
            continue;
        shared->workers[worker_index].number = number;
        shared->runs++;
        faults.hit = false;
        faults.depth = 0;
        faults.count = 0;
        faults.fails_at = number;
        faults.rest = way == COLD_REST || way == WARM_REST;
        faults.on = !limit;
        if (limit)
            JS_SetMemoryLimit(r, r->malloc_state.malloc_size + (size_t)number * 517 + 1);
        stage(1);
        run_program(c, program, function, &outcome);
        faults.on = false;
        JS_SetMemoryLimit(r, 0);
        bool ran_out = outcome.is_error;
        if (outcome.is_error ? !is_out_of_memory(&outcome) : strcmp(outcome.text, program->expected))
            find(index, way, number, faults.depth, faults.stack, "%s %.90s in place of %.60s", outcome.is_error ? "ERROR" : "WRONG", outcome.text, program->expected);
        stage(2);
        run_program(c, program, function, &outcome);
        if ((outcome.is_error || strcmp(outcome.text, program->expected)) && !may_stay_out_of_memory(program, &outcome)) {
            find(index, way, number, faults.depth, faults.stack, "AFTER %.90s in place of %.60s", outcome.text, program->expected);
            break;
        }
        if (limit && !ran_out)
            break;
    }
    JS_FreeValue(c, function);
    end_runtime(r, c, index, way, -1);
}

/// Every allocation, or for the making of a context in the short form some of them.
static int next_number(int task, int number)
{
    return tries_all || begins_late(&listed[task / WAYS]) ? number + 1 : number + 1 + (task + number * 7) % (4000 / PLACES);
}

/// Ends a program that never ends. The time of the processor counts, for a busy machine is no fault.
static void start_clock(void)
{
    setitimer(ITIMER_VIRTUAL, &(struct itimerval){ .it_value.tv_sec = seconds }, NULL);
}

static void work(int index, int task, int number)
{
    worker_index = index;
    if (task < 0) {
        if (!next_task(&task))
            _exit(0);
        number = 0;
    }
    do {
        atomic_store(&shared->workers[index].task, task);
        bool birth = task % WAYS == BIRTH_ONE || task % WAYS == BIRTH_REST;
        bool alone = !strncmp(listed[task / WAYS].name, "modules-kept", 12);
        if (!tries_all && !birth && !alone) {
            start_clock();
            try_places(task, number);
            number = 0;
            continue;
        }
        for (;; number = next_number(task, number)) {
            atomic_store(&shared->workers[index].number, number);
            atomic_fetch_add(&shared->runs, 1);
            shared->reached[task] = number;
            start_clock();
            struct timespec from, to;
            clock_gettime(CLOCK_MONOTONIC, &from);
            bool reached = try_case(task / WAYS, task % WAYS, number);
            clock_gettime(CLOCK_MONOTONIC, &to);
            shared->time[task] += (to.tv_sec - from.tv_sec) * 1000000 + (to.tv_nsec - from.tv_nsec) / 1000;
            if (!reached)
                break;
        }
        number = 0;
    } while (next_task(&task));
    fflush(stdout);
    _exit(0);
}

static void start(pid_t *workers, int index, int task, int number)
{
    fflush(stdout);
    workers[index] = fork();
    if (workers[index] < 0) {
        printf("FAIL a process cannot be started: %s\n", strerror(errno));
        exit(1);
    }
    if (workers[index] == 0) {
        if (!getenv("LOKMA_OOM_LOUD")) {
            int nowhere = open("/dev/null", O_WRONLY);
            dup2(nowhere, 2);
            dup2(nowhere, 1);
        }
        work(index, task, number);
    }
}

static void run_all(int count)
{
    static const char *const stages[] = { "before", "during", "after", "while the context ends", "while the runtime ends" };
    pid_t workers[MAX_WORKERS];
    static int hangs[MAX_TASKS];
    int running = count, crashes = 0;
    for (int i = 0; i < count; i++)
        start(workers, i, -1, 0);
    while (running > 0) {
        int status;
        pid_t done = wait(&status);
        if (done < 0 && errno == EINTR)
            continue;
        if (done < 0) {
            printf("FAIL the processes are lost: %s\n", strerror(errno));
            exit(1);
        }
        int index = 0;
        while (index < count && workers[index] != done)
            index++;
        if (index == count)
            continue;
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            running--;
            continue;
        }
        int task = shared->workers[index].task, number = shared->workers[index].number, at = shared->workers[index].stage;
        find(task / WAYS, task % WAYS, number, at >= 2 ? shared->workers[index].depth : 0, shared->workers[index].stack, "CRASH %s it, %s %d", stages[at], WIFSIGNALED(status) ? "signal" : "code", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        bool gives_up = ++crashes > 20000 || (WIFSIGNALED(status) && WTERMSIG(status) == SIGVTALRM && ++hangs[task] >= 3);
        start(workers, index, gives_up ? -1 : task, next_number(task, number));
    }
}

static void read_programs(void)
{
    JSContext *c;
    JSRuntime *r = new_runtime(&c, -1, false);
    JSValue all = JS_Eval(c, programs, strlen(programs), "programs.js", JS_EVAL_TYPE_GLOBAL);
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_IsException(all) || JS_GetOwnPropertyNames(c, &names, &count, all, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY)) {
        char text[300];
        JSValue error = JS_GetException(c);
        text_of(c, error, text, sizeof(text));
        printf("FAIL the programs cannot be read: %s\n", text);
        exit(1);
    }
    for (uint32_t i = 0; i < count && i < countof(listed); i++) {
        static Outcome outcome;
        Program *program = &listed[program_count++];
        const char *name = JS_AtomToCString(c, names[i].atom);
        JSValue function = JS_GetProperty(c, all, names[i].atom);
        const char *source = JS_ToCString(c, function);
        program->name = strdup(name);
        size_t size = strlen(source) + 3;
        program->source = malloc(size);
        snprintf(program->source, size, "(%s)", source);
        for (int k = 0; k < 4; k++) {
            run_program(c, program, k < 2 ? function : JS_UNDEFINED, &outcome);
            if (outcome.is_error || (k && strcmp(outcome.text, program->expected))) {
                printf("FAIL %s gives %s without a fault\n", name, outcome.text);
                failures++;
            }
            if (!k)
                program->expected = strdup(outcome.text);
        }
        checks++;
        if (strlen(program->expected) > 4000) {
            printf("FAIL %s gives too long a text\n", name);
            failures++;
        }
        JS_FreeCString(c, name);
        JS_FreeCString(c, source);
        JS_FreeValue(c, function);
    }
    JS_FreePropertyEnum(c, names, count);
    JS_FreeValue(c, all);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

static JSValue fails(JSContext *c, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    return JS_ThrowOutOfMemory(c);
}

/// An inner handler that waits for a promise with nobody behind it to reject: its error is the one of the job. No program reaches this today,
/// since the handlers of the modules tell those who wait themselves.
static void a_job_tells_of_its_handler(void)
{
    JSContext *c, *job;
    JSRuntime *r = new_runtime(&c, -1, false);
    JSValue promise = JS_Eval(c, "Promise.resolve(1)", 18, "p.js", JS_EVAL_TYPE_GLOBAL);
    JSValue handler = JS_NewCFunctionData(c, fails, 1, 0, 0, NULL);
    JSValueConst handlers[2] = { handler, handler };
    CHECK(js_promise_wait_for(c, promise, handlers) == 0);
    CHECK(JS_ExecutePendingJob(r, &job) == -1);
    Outcome *outcome = calloc(1, sizeof(*outcome));
    take_error(c, JS_GetException(c), outcome);
    CHECK(is_out_of_memory(outcome));
    CHECK(JS_ExecutePendingJob(r, &job) == 0);
    free(outcome);
    JS_FreeValue(c, handler);
    JS_FreeValue(c, promise);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

static int by_place(const void *a, const void *b)
{
    const Finding *x = a, *y = b;
    return x->program != y->program ? x->program - y->program : x->way != y->way ? x->way - y->way : x->number - y->number;
}


int main(void)
{
    const char *only = getenv("LOKMA_OOM_ONLY"), *named = getenv("LOKMA_OOM_PROGRAM"), *stacks = getenv("LOKMA_OOM_STACKS"), *amount = getenv("LOKMA_OOM");
    void *first[2];
    backtrace(first, 2);
    tries_all = amount && !strcmp(amount, "all");
    keeps_stacks = stacks != NULL;
    shared = mmap(NULL, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (shared == MAP_FAILED) {
        printf("FAIL no shared memory\n");
        return 1;
    }
    read_programs();
    a_job_tells_of_its_handler();
    if (getenv("LOKMA_OOM_SECONDS"))
        seconds = atoi(getenv("LOKMA_OOM_SECONDS"));
    if (only) {
        char name[100], way[20];
        int number = 0, found = 0;
        if (sscanf(only, "%99[^:]:%19[^:]:%d", name, way, &number) != 3 || number < 0) {
            printf("FAIL LOKMA_OOM_ONLY is <program>:<way>:<number>\n");
            return 1;
        }
        shows_stack = true;
        for (int i = 0; i < program_count; i++)
            for (int k = 0; k < WAYS; k++)
                if (!strcmp(listed[i].name, name) && !strcmp(way_names[k], way)) {
                    found++;
                    printf("reached: %d\n", try_case(i, k, number));
                }
        if (!found) {
            printf("FAIL there is no %s\n", only);
            return 1;
        }
    } else {
        for (int i = 0; named && i < program_count; i++)
            if (!strcmp(listed[i].name, named))
                only_program = i;
        if (named && only_program < 0) {
            printf("FAIL there is no program %s\n", named);
            return 1;
        }
        int workers = getenv("LOKMA_OOM_WORKERS") ? atoi(getenv("LOKMA_OOM_WORKERS")) : 8;
        run_all(max_int(1, min_int(workers, MAX_WORKERS)));
    }
    if (getenv("LOKMA_OOM_REACH"))
        for (int i = 0; i < program_count * WAYS; i++)
            printf("%s:%s %d %ld ms\n", listed[i / WAYS].name, way_names[i % WAYS], shared->reached[i], shared->time[i] / 1000);
    int count = min_int(shared->finding_count, MAX_FINDINGS), shown = 0, planted = 0;
    qsort(shared->findings, count, sizeof(Finding), by_place);
    FILE *file = stacks ? fopen(stacks, "w") : NULL;
    for (int i = 0; i < count; i++) {
        Finding *f = &shared->findings[i];
        if (!strcmp(listed[f->program].name, "planted") && !strcmp(f->text, "WRONG 2 in place of 1")) {
            planted++;
            continue;
        }
        if (shown++ < 60)
            printf("FAIL %s:%s:%d %s\n", listed[f->program].name, way_names[f->way], f->number, f->text);
        if (file) {
            fprintf(file, "%s:%s:%d\t%s\t", listed[f->program].name, way_names[f->way], f->number, f->text);
            for (int k = 0; k < f->depth; k++)
                fprintf(file, "%lx ", (long)((char *)f->stack[k] - (char *)&__executable_start));
            fprintf(file, "\n");
        }
    }
    if (file)
        fclose(file);
    failures += shown;
    if (!planted && !only && !named) {
        printf("FAIL the search does not see the planted mistake\n");
        failures++;
    }
    printf("%d programs, %ld runs, %d failures\n", program_count, (long)shared->runs, failures);
    return failures != 0;
}
