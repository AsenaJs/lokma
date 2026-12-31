/// The jobs that wait, for the host (part 4.G25). In the unit of the engine. The contract and today's bodies are in `engine/doors_jobs_today.h`.
///
/// Two things differ from today's core. A step of the engine has no function in C; its number says where its function and its async context are (JSMicrotask.c). And a cleanup of a
/// FinalizationRegistry is no job of the queue but work that waits by itself (DeferredWorkTimer): it comes when the queue is empty, one job for all that one registry has to tell.
#include "host.h"

static JSWaitingJob describeTask(const QueuedTask *t)
{
    JSWaitingJob job = { .ctx = t->realm, .function = ValueUndefined, .async_context = ValueUndefined };
    const JSValue *a = t->arguments;
    switch ((InternalMicrotask)t->task) {
    case InternalMicrotask_Opaque:
        job.func = (JSJobFunc *)t->job->function;
        job.argc = t->job->argc;
        job.argv = t->job->argv;
        job.async_context = t->job->asyncContext;
        break;
    case InternalMicrotask_PromiseReactionJob:
        job.function = a[1];
        if (t->payload & promiseReactionJobAsyncContextFlag)
            job.async_context = a[3];
        break;
    case InternalMicrotask_PromiseResolveThenableJob:
    case InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotask:
        job.function = a[1];
        job.async_context = a[3];
        break;
    case InternalMicrotask_PromiseResolveThenableJobFast:
    case InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotaskFast:
        job.async_context = a[2];
        break;
    case InternalMicrotask_InvokeFunctionJob:
        job.function = a[0];
        break;
    case InternalMicrotask_AsyncFunctionResume:
    case InternalMicrotask_AsyncFromSyncIteratorContinue:
    case InternalMicrotask_AsyncFromSyncIteratorDone:
    case InternalMicrotask_AsyncGeneratorYieldAwaited:
    case InternalMicrotask_AsyncGeneratorBodyCallNormal:
    case InternalMicrotask_AsyncGeneratorBodyCallReturn:
    case InternalMicrotask_AsyncGeneratorAwaitReturn:
    case InternalMicrotask_AsyncGeneratorDriverResume:
        job.realm = js_is_object(a[2]) ? JSCell_structure(JSValue_asCell(a[2]))->realm : t->realm;
        job.async_context = a[3];
        break;
    case InternalMicrotask_None:
    case InternalMicrotask_PromiseResolveWithoutHandlerJob:
    case InternalMicrotask_PromiseFulfillWithoutHandlerJob:
    case InternalMicrotask_PromiseRaceResolveJob:
    case InternalMicrotask_PromiseAllResolveJob:
    case InternalMicrotask_PromiseAllSettledResolveJob:
    case InternalMicrotask_PromiseAnyResolveJob:
    case InternalMicrotask_PromiseFinallyReactionJob:
    case InternalMicrotask_PromiseFinallyAwaitJob:
    case InternalMicrotask_AsyncModuleExecutionResume:
    case InternalMicrotask_AsyncModuleExecutionDone:
        break;
    }
    if (job.async_context == ValueEmpty)
        job.async_context = ValueUndefined;
    return job;
}
static JSGlobalObject *realmOfRegistry(const JSFinalizationRegistry *r) { return JSCell_structure((const JSCell *)(const void *)r)->realm; }
bool js_look_at_job(VM *vm, const void **at, JSWaitingJob *job)
{
    const MicrotaskQueue *q = &vm->promises.queue;
    const WeakClasses *w = VM_weakClasses(vm);
    const uintptr_t i = (uintptr_t)*at;
    if (i >= (uintptr_t)q->count + w->scheduledCount)
        return false;
    *at = (const void *)(i + 1);
    if (i < q->count)
        *job = describeTask(&q->tasks[(q->head + i) & (q->capacity - 1)]);
    else
        *job = (JSWaitingJob){ .ctx = realmOfRegistry(w->scheduled[i - q->count]), .function = ValueUndefined, .async_context = ValueUndefined, .is_cleanup = true };
    return true;
}
static void unschedule(WeakClasses *w, uint32_t i)
{
    w->scheduled[i]->hasAlreadyScheduledWork = false;
    memmove(&w->scheduled[i], &w->scheduled[i + 1], (--w->scheduledCount - i) * sizeof *w->scheduled);
}
/// All that the registry has to tell when its turn begins; what dies meanwhile waits for the next one, and so does the rest when its function throws.
static bool runCleanup(VM *vm, JSGlobalObject *ctx)
{
    WeakClasses *w = VM_weakClasses(vm);
    JSFinalizationRegistry *r = w->scheduled[0];
    const JSValue previous = vm->async_context;
    Heap_protect(vm, previous);
    Heap_protectCell(vm, (JSCell *)(void *)r);
    VM_finalizeSynchronousJSExecution(vm);
    vm->async_context = ValueUndefined;
    bool isDone = true;
    for (size_t left = JSFinalizationRegistry_deadCount(r); left && isDone; left--) {
        JSValue holdings = JSFinalizationRegistry_takeDeadHoldingsValue(r);
        if (holdings == ValueEmpty)
            break;
        JSValue result = JS_Call(ctx, WriteBarrier_get(&r->callback), ValueUndefined, 1, &holdings);
        isDone = !JS_IsException(result);
        Heap_unprotect(vm, isDone ? result : ValueUndefined);
    }
    if (!JSFinalizationRegistry_deadCount(r))
        for (uint32_t i = 0; i < w->scheduledCount; i++)
            if (w->scheduled[i] == r) {
                unschedule(w, i);
                break;
            }
    Heap_unprotectCell(vm, (JSCell *)(void *)r);
    vm->async_context = previous;
    Heap_unprotect(vm, previous);
    return isDone;
}
bool js_run_waiting_job(VM *vm)
{
    JSWaitingJob job;
    const void *at = NULL;
    js_look_at_job(vm, &at, &job);
    JS_DupContext(job.ctx);
    if (job.is_cleanup)
        return runCleanup(vm, job.ctx);
    JSGlobalObject *realm;
    VM_runOneMicrotask(vm, &realm);
    return !JS_HasException(job.ctx);
}
static void forget(const QueuedTask *t)
{
    if (t->task == InternalMicrotask_Opaque)
        (free)(t->job);
}
void js_drop_waiting_job(VM *vm)
{
    MicrotaskQueue *q = &vm->promises.queue;
    WeakClasses *w = VM_weakClasses(vm);
    if (q->count) {
        forget(&q->tasks[q->head]);
        q->head = (q->head + 1) & (q->capacity - 1);
        q->count--;
    } else if (w->scheduledCount) {
        JSFinalizationRegistry *r = w->scheduled[0];
        unschedule(w, 0);
        while (JSFinalizationRegistry_takeDeadHoldingsValue(r) != ValueEmpty);
    }
}
void js_drop_jobs_of(VM *vm, const JSGlobalObject *ctx)
{
    MicrotaskQueue *q = &vm->promises.queue;
    WeakClasses *w = VM_weakClasses(vm);
    uint32_t left = 0;
    for (uint32_t i = 0; i < q->count; i++) {
        QueuedTask *t = &q->tasks[(q->head + i) & (q->capacity - 1)];
        if (ctx && t->realm != ctx)
            q->tasks[(q->head + left++) & (q->capacity - 1)] = *t;
        else
            forget(t);
    }
    q->count = left;
    for (uint32_t i = 0; i < w->scheduledCount;) {
        JSFinalizationRegistry *r = w->scheduled[i];
        if (ctx && realmOfRegistry(r) != ctx) {
            i++;
            continue;
        }
        unschedule(w, i);
        while (JSFinalizationRegistry_takeDeadHoldingsValue(r) != ValueEmpty);
    }
}
void js_turn_is_over(VM *vm) { VM_finalizeSynchronousJSExecution(vm); }
size_t js_count_cleanups(const VM *vm) { return VM_weakClasses((VM *)(uintptr_t)vm)->scheduledCount; }
bool js_cleanup_put_off(VM *vm, struct list_head *later) { return (void)vm, (void)later, false; }
void js_cleanups_return(VM *vm, struct list_head *later) { (void)vm, (void)later; }
void js_cleanups_drop(VM *vm, struct list_head *later) { (void)vm, (void)later; }

static JSPromise *hostPromise(JSValue v) { return js_is_object(v) && JSValue_asCell(v)->type == JSPromiseType ? (JSPromise *)(void *)JSValue_asCell(v) : NULL; }
static void changeFlag(JSPromise *p, uint16_t flag, bool isSet)
{
    const uint64_t bit = (uint64_t)flag << JSPromise_flagsShift;
    p->packed = isSet ? p->packed | bit : p->packed & ~bit;
}
JSPromiseStateEnum js_promise_state(JSValue promise) { return JS_PromiseState(NULL, promise); }
JSValue js_promise_result(JSValue promise) { return JSPromise_result(hostPromise(promise)); }
bool js_promise_is_handled(JSValue promise) { return JSPromise_isHandled(hostPromise(promise)); }
void js_promise_note_handled(JSValue promise, bool isHandled) { changeFlag(hostPromise(promise), JSPromise_isHandledFlag, isHandled); }
/// Whoever settles a promise through its functions, through the host or at the end of an async function sets this flag; the job behind `then()` owns its promise alone and does not.
bool js_promise_is_derived(JSValue promise) { return !(JSPromise_flags(hostPromise(promise)) & JSPromise_isFirstResolvingFunctionCalledFlag); }
bool js_promise_claim(JSValue promise)
{
    JSPromise *p = hostPromise(promise);
    if (!p || JSPromise_status(p) != JSPromise_Pending || JSPromise_flags(p) & JSPromise_isFirstResolvingFunctionCalledFlag)
        return false;
    changeFlag(p, JSPromise_isFirstResolvingFunctionCalledFlag, true);
    return true;
}
void js_promise_give_up(JSValue promise) { changeFlag(hostPromise(promise), JSPromise_isFirstResolvingFunctionCalledFlag, false); }

void js_promise_resolve_claimed(JSGlobalObject *ctx, JSValue promise, JSValue resolution) { JSPromise_resolvePromise(ctx, hostPromise(promise), resolution); }

JSGlobalObject *js_resolver_realm(JSGlobalObject *ctx, JSValue function)
{
    if (!js_is_object(function) || JSCell_classInfo(JSValue_asCell(function)) != &JSFunctionWithFields_info)
        return NULL;
    const JSValue field = ((const JSFunctionWithFields *)(void *)JSValue_asCell(function))->internalFields[FunctionField_ResolvingWithInternalMicrotaskContext];
    if (!JSValue_isCell(field) || JSCell_structure(JSValue_asCell(field)) != ctx->rt->promises.slimReactionStructure)
        return NULL;
    const JSValue waits = ((const JSSlimPromiseReaction *)(void *)JSValue_asCell(field))->handlerOrContext;
    return js_is_object(waits) ? JSCell_structure(JSValue_asCell(waits))->realm : ctx;
}
/// Objects that only their own functions hold die with the next collection.
bool js_has_self_held_to_ask(const VM *vm) { return (void)vm, false; }
