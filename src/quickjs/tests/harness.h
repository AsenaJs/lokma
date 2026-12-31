#ifndef LOKMA_TEST_HARNESS_H
#define LOKMA_TEST_HARNESS_H

#include "../core.c"

static JSRuntime *rt;
static JSContext *ctx;
static LkRuntime *runtime;
static int failures;
static int checks;

#define CHECK(condition)                                               \
    do {                                                               \
        checks++;                                                      \
        if (!(condition)) {                                            \
            failures++;                                                \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                              \
    } while (0)

static LkValue js(const char *source)
{
    return lk_own(ctx, JS_Eval(ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL));
}

static void give(const char *name, LkValue v)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, name, lk_dup(v));
    JS_FreeValue(ctx, global);
}

static bool holds(const char *expression)
{
    LkValue result = js(expression);
    if (result == LK_EMPTY) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    return result == LK_TRUE;
}

/// Whether a property waits for a function to be bound, as machine code leaves it. True where there is none, so that a test can ask for it first.
static bool waits_if_translated(const char *source, const char *name)
{
#ifdef LOKMA_JIT
    JSAtom atom = JS_NewAtom(ctx, name);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(lk_decode(js(source))), atom);
    JS_FreeAtom(ctx, atom);
    return !t2_enabled || (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(property) == JS_AUTOINIT_ID_BOUND);
#else
    return true;
#endif
}

static bool threw(const char *name)
{
    if (!JS_HasException(ctx))
        return false;
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    give("expected", lk_own(ctx, JS_NewString(ctx, name)));
    return holds("thrown.name === expected");
}

#ifdef LOKMA_CORE
enum { CANARIES = 32 };

static __attribute__((noinline)) void make_canaries(WeakImpl **canaries)
{
    for (int i = 0; i < CANARIES; i++) {
        JSValue made = JS_NewObject(ctx);
        canaries[i] = Weak_new(ctx, JSValue_asCell(made), NULL, NULL);
        JS_FreeValue(ctx, made);
    }
}

static __attribute__((noinline)) void overwrite_the_stack_below(void)
{
    volatile char below[64 * 1024];
    for (size_t i = 0; i < sizeof(below); i++)
        below[i] = 0;
}

static const void *origin_of_the_stack;

/// Around a collection that somebody else begins: see collect().
static void the_stack_holds_nothing(void)
{
    overwrite_the_stack_below();
    VM_finalizeSynchronousJSExecution(rt);
    struct EntryFrame *outermost = VM_fields(rt)->topEntryFrame;
    while (outermost && vmEntryRecord(outermost)->prevTopEntryFrame)
        outermost = vmEntryRecord(outermost)->prevTopEntryFrame;
    origin_of_the_stack = Heap_setStackOrigin(rt, outermost);
}

static void the_stack_holds_again(void)
{
    Heap_setStackOrigin(rt, origin_of_the_stack);
}
#else
#define the_stack_holds_nothing() ((void)0)
#define the_stack_holds_again() ((void)0)
#endif

/// Everything that nobody holds dies here. For a core with a collector: the job ends, so no WeakRef keeps its object, and a full collection sweeps before it comes back. Outside of a script it looks
/// at no stack, so only what is held by a scope, a protection or another object lives, as if it were counted; within one it looks at the stack of the script and not at the test's own above it, and
/// what C left below is overwritten first.
/// Objects made for this alone show each time that it did its work.
static void collect(void)
{
#ifdef LOKMA_CORE
    WeakImpl *canaries[CANARIES];
    int alive = 0;
    bool is_outside = !VM_fields(rt)->topEntryFrame;
    make_canaries(canaries);
    the_stack_holds_nothing();
    JS_RunGC(rt);
    the_stack_holds_again();
    for (int i = 0; i < CANARIES; i++) {
        alive += Weak_get(canaries[i]) != NULL;
        Weak_clear(canaries[i]);
    }
    if (alive > (is_outside ? 0 : CANARIES / 8)) {
        failures++;
        printf("FAIL %d of %d objects that nobody holds outlive a collection\n", alive, CANARIES);
    }
#else
    JS_RunGC(rt);
#endif
}

/// What js_collect_young() is on a core that counts: the young that nobody holds die.
#ifdef LOKMA_CORE
static bool collect_young(void)
{
    the_stack_holds_nothing();
    Heap_collectNow(rt, CollectionScope_Eden);
    the_stack_holds_again();
    return true;
}
#else
#define collect_young() js_collect_young(rt)
#endif

/// In front of a question whether something has died. Where the last holder ends an object this does nothing, so there the question still asks for a death at once.
#ifdef LOKMA_CORE
/// LEAK=<line> in the environment: nothing dies at this place, as if everything had leaked. The question behind it has to notice.
static void let_the_unheld_die_at(int line)
{
    const char *leak = getenv("LEAK");
    if (leak && atoi(leak) == line)
        printf("     nothing dies at line %d\n", line);
    else
        collect();
}
#define let_the_unheld_die() let_the_unheld_die_at(__LINE__)
/// The same, and the native parts of what died are destroyed at once: for a question behind a scope that has done that already where objects are counted.
#define let_the_unheld_die_and_settle() (let_the_unheld_die_at(__LINE__), lk_settle(runtime, runtime->length))
#else
#define let_the_unheld_die() ((void)0)
#define let_the_unheld_die_and_settle() ((void)0)
#endif

static void jobs(void)
{
    JSContext *job;
    while (JS_ExecutePendingJob(rt, &job) != 0)
        ;
}

/// Runs a script as a module. Whatever it throws is an answer of the promise that it gives, so that has to be asked, or a script that stops in the middle says nothing. False if it did
/// not run to its end.
static bool ran_to_its_end(JSContext *of, const char *source, const char *name)
{
    JSValue ran = JS_Eval(of, source, strlen(source), name, JS_EVAL_TYPE_MODULE), error = JS_UNDEFINED;
    jobs();
    bool is_done = !JS_IsException(ran) && JS_PromiseState(of, ran) == JS_PROMISE_FULFILLED;
    if (!is_done)
        error = JS_IsException(ran) ? JS_GetException(of) : JS_PromiseState(of, ran) == JS_PROMISE_REJECTED ? JS_PromiseResult(of, ran) : JS_NewString(of, "it still waits");
    if (!is_done) {
        const char *text = JS_ToCString(of, error);
        printf("     %s threw %s\n", name, text ? text : "?");
        JS_FreeCString(of, text);
    }
    JS_FreeValue(of, error);
    JS_FreeValue(of, ran);
    return is_done;
}

typedef struct LkTest {
    const char *name;
    void (*run)(void);
} LkTest;

static int run_tests(const LkTest *tests, size_t count, void *bun_vm)
{
    rt = lk_runtime_create(bun_vm);
    runtime = lk_runtime_of(rt);
    ctx = lk_context_create(rt, bun_vm);
    for (size_t i = 0; i < count; i++) {
        int before = failures;
        size_t mark = lk_scope_open(runtime);
        tests[i].run();
        if (JS_HasException(ctx)) {
            printf("FAIL %s left an exception pending\n", tests[i].name);
            failures++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        lk_scope_close(runtime, mark);
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
        fflush(stdout);
    }
    lk_context_destroy(ctx);
    int64_t left = lk_runtime_destroy(rt);
    if (left) {
        printf("FAIL %lld objects are left at exit\n", (long long)left);
        failures++;
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

#define RUN_TESTS(...)                                                                          \
    int main(void)                                                                              \
    {                                                                                           \
        LkTest tests[] = { __VA_ARGS__ };                                                       \
        return run_tests(tests, sizeof(tests) / sizeof(tests[0]), (void *)0x1234567890ull);      \
    }

#endif
