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

static void collect(void)
{
    JS_RunGC(rt);
}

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
