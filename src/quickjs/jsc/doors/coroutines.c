/// The doors of calls/coroutines.c on the new core. The library's functions of generators and async generators lead to runtime/JSCoroutine.c. Read behind the shared half, in one unit with it.
///
/// js_async_function_call1(), js_async_function_free(), js_async_step() and js_async_step_job() have no body here: only modules and today's list of jobs ask for them. A module that waits is its own
/// generator (InternalMicrotask_AsyncModuleExecutionResume, the modules), and the queue holds steps, not frames.
#include "JSCoroutine.h"

_Static_assert(GEN_MAGIC_NEXT == JSGenerator_NormalMode && GEN_MAGIC_RETURN == JSGenerator_ReturnMode && GEN_MAGIC_THROW == JSGenerator_ThrowMode, "the library's numbers are the modes");

static JSValue js_generator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int *pdone, int magic)
{
    bool isDone;
    (void)argc;
    JSValue value = JSGenerator_resume(ctx, this_val, argv[0], magic, &isDone);
    *pdone = isDone;
    return value;
}
static JSValue js_async_generator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    (void)argc;
    return magic == GEN_MAGIC_NEXT ? asyncGeneratorNext(ctx, this_val, argv[0]) : magic == GEN_MAGIC_RETURN ? asyncGeneratorReturn(ctx, this_val, argv[0]) : asyncGeneratorThrow(ctx, this_val, argv[0]);
}

/// Functions of a script are called by their executable, whatever their class; the class table only wants to know that they can be called.
static JSValue js_call_generator_function(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags) { return (void)flags, JSC_call(ctx, func_obj, this_obj, (uint32_t)argc, argv); }
static JSValue js_async_function_call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags) { return (void)flags, JSC_call(ctx, func_obj, this_obj, (uint32_t)argc, argv); }
static JSValue js_async_generator_function_call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags) { return (void)flags, JSC_call(ctx, func_obj, this_obj, (uint32_t)argc, argv); }

/// Of the two classes of functions that go on with an `async` function, and of the function that goes on with an async generator, nothing is ever born here: a reaction holds the step itself.
static JSValue js_async_function_resolve_call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags) { (void)ctx, (void)func_obj, (void)this_obj, (void)argc, (void)argv, (void)flags, abort(); }
static void js_async_function_resolve_finalizer(JSRuntime *rt, JSValueConst val) { (void)rt, (void)val, abort(); }
static void js_async_function_resolve_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func) { (void)rt, (void)val, (void)mark_func, abort(); }
static JSValue js_async_generator_resolve_function(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv, int magic, JSValueConst *func_data) { (void)ctx, (void)this_obj, (void)argc, (void)argv, (void)magic, (void)func_data, abort(); }
