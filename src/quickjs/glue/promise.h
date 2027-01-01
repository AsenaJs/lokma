#ifndef LOKMA_PROMISE_H
#define LOKMA_PROMISE_H

#include "../lokma.h"

typedef struct LkModuleGraphHooks {
    LkValue (*current_frame)(JSContext *ctx);
    LkValue (*rejecting)(JSContext *ctx);
    LkValue (*without_graphs)(JSContext *ctx, LkValue async_context);
    LkValue (*context_at_event_loop)(JSContext *ctx);
    bool (*is_stopped)(JSContext *ctx, LkValue async_context);
    void (*entered)(JSContext *ctx, LkValue async_context);
    bool (*handle_uncaught_exception)(JSContext *ctx, LkValue error);
    bool (*handle_unhandled_rejection)(JSContext *ctx, LkValue reason, LkValue owner);
    LkValue (*of_context)(JSContext *ctx, LkValue async_context, LkValue *entered_with);
} LkModuleGraphHooks;

typedef struct LkEventLoopTask {
    void (*run)(JSContext *ctx, void *data);
    void (*destroy)(void *data);
    void *data;
} LkEventLoopTask;

void lk_promise_install(JSRuntime *rt);
void lk_promise_set_module_graph_hooks(JSRuntime *rt, const LkModuleGraphHooks *hooks);
const LkModuleGraphHooks *lk_promise_module_graph_hooks(JSRuntime *rt);

bool lk_run_jobs(JSRuntime *rt);
LkValue lk_run_jobs_function(JSContext *ctx, LkCallFrame *frame);
void lk_queue_microtask(JSContext *ctx, LkValue function, uint32_t argc, const LkValue *argv);
void lk_discard_jobs(JSContext *ctx);
/// Lets go of the realm that rejections were last reported in, if it is this one: a retired realm hears of nothing.
void lk_promise_forget_realm(JSContext *ctx);
/// Drops the cleanups that wait for a later drain. At the change of a test file they are those of a registry that registers
/// again, which would otherwise go on in the next file.
void lk_promise_drop_later_cleanups(JSContext *ctx);
bool lk_script_is_running(JSRuntime *rt);

LkValue lk_next_tick_queue(JSContext *ctx);

void lk_report_rejections(JSContext *ctx);
size_t lk_hold_rejections(JSRuntime *rt);
void lk_release_rejections(JSRuntime *rt, size_t mark);

enum { LK_FEW_ARGUMENTS = 4 };

/// A function written in a script that is neither `async` nor a generator. A frame of an async context is none.
static inline bool lk_is_plain_function(LkValue v)
{
    if (!lk_is_heap(v) || (v & LK_KIND_MASK) != LK_KIND_OBJECT)
        return false;
    return js_class_of(JS_VALUE_GET_OBJ(lk_decode(v))) == JS_CLASS_BYTECODE_FUNCTION;
}

LkValue lk_call_with_async_context(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv);
void lk_drop_async_context_at_event_loop(JSContext *ctx);

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *ctx, void *data), void (*destroy)(void *data), void *data);

#endif
