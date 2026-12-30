/// The checker in a whole program, for a run of Bun's test suite (checked.h). This part stands in front of the JIT: while a function is looked at it runs in the interpreter.
#ifndef PLANS_CHECKED_EARLY_H
#define PLANS_CHECKED_EARLY_H
enum { CHECKED_REST, CHECKED_COMPARES, CHECKED_RUNS };
static _Thread_local int checked_phase __attribute__((tls_model("initial-exec")));
static void checked_answer(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, const void *answer);
static void checked_plan(JSContext *ctx, JSObject *f, JSValueConst this_obj, int argc, JSValueConst *argv, void *plan);
static _Noreturn void checked_ends(JSContext *ctx, const JSFunctionBytecode *b, const char *what);
#define T2_IS_BUILT (checked_phase == CHECKED_REST)
#define T2_ANSWER_MADE(ctx, f, argc, argv, a) checked_answer(ctx, f, argc, argv, a)
#define P_PLAN_MADE(ctx, f, this_obj, argc, argv, plan) checked_plan(ctx, f, this_obj, argc, argv, plan)
#endif
