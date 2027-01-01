/// How a host stops a script on the new core: JS_SetInterruptHandler(), the questions of long loops in C and of libregexp, and the error that a stopped host sees. Behaviour from today's core/errors.c.
/// A handler for interrupts runs no script. In the unit of the engine.
#include "Watchdog.h"

static int js_ask_host(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    bool was_asked = rt->host_is_asked;
    rt->host_is_asked = true;
    bool stops = rt->interrupt_handler && rt->interrupt_handler(ctx, rt->interrupt_opaque);
    rt->host_is_asked = was_asked;
    return stops;
}
static bool askHost(JSGlobalObject *ctx, void *unused)
{
    (void)unused;
    return js_ask_host(ctx);
}

void JS_SetInterruptHandler(JSRuntime *rt, JSInterruptHandler *handler, void *opaque)
{
    rt->interrupt_handler = handler;
    rt->interrupt_opaque = opaque;
    atomic_store_explicit(&VM_traps(rt)->isAskedOften, handler != NULL, memory_order_relaxed);
    if (handler)
        Watchdog_setTimeLimit(VM_ensureWatchdog(rt), Watchdog_timeBetweenQuestions, askHost, NULL);
    else if (VM_watchdog(rt) && VM_watchdog(rt)->callback == askHost)
        Watchdog_setTimeLimit(VM_watchdog(rt), Watchdog_noTimeLimit, NULL, NULL);
}

/// VMTraps asks for it when a script ends: what JS_GetException() gives then.
JSValue VM_makeTerminationValue(JSGlobalObject *ctx)
{
    JSValue error = JS_MakeError2(ctx, JS_INTERNAL_ERROR, false, "interrupted");
    if (JS_IsException(error)) {
        VM_clearException(ctx->rt);
        return JS_UNDEFINED;
    }
    js_set_uncatchable_error(error, true);
    return error;
}

bool js_is_stopped(JSContext *ctx) { return VM_hasPendingTerminationException(ctx->rt); }
static void JS_ThrowInterrupted(JSContext *ctx)
{
    if (js_is_stopped(ctx))
        return;
    VM_clearException(ctx->rt);
    VM_terminate(ctx, Termination_Watchdog);
}

/// The counter of a long loop in C is out: whether somebody wants the program to stop. -1 with an exception.
static no_inline int js_counter_is_out(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
    if (VMTraps_needHandling(rt, VMTraps_AsyncEvents))
        VMTraps_handleTraps(ctx, rt->fields.topCallFrame);
    if (!JS_HasException(ctx) && js_ask_host(ctx))
        JS_ThrowInterrupted(ctx);
    return JS_HasException(ctx) ? -1 : 0;
}
static no_inline int __js_poll_interrupts(JSContext *ctx) { return js_counter_is_out(ctx); }

int lre_check_timeout(void *opaque) { return js_counter_is_out(opaque) != 0; }

void js_count_runs_out(JSContext *ctx) { Watchdog_askNow(ctx->rt); }
void js_force_poll(JSContext *ctx) { Watchdog_askNow(ctx->rt); }
