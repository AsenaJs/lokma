/// The queue of jobs, and the jobs of promises. After runtime/MicrotaskQueue.cpp and JSMicrotask.cpp of JavaScriptCore in Bun's version (two-clause BSD).
#include "JSPromise.h"
#include "frame.h"
#include <stdlib.h>

static VM *vmOf(JSGlobalObject *ctx) { return MarkedBlock_blockFor(JSGlobalObject_promiseStructure(ctx))->vm; }
static JSPromise *asPromise(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == JSPromiseType ? (JSPromise *)(void *)JSValue_asCell(v) : NULL; }
static bool hasException(VM *vm) { return VM_fields(vm)->exception; }

static JSGlobalObject *realmForThenableJob(JSGlobalObject *jobRealm, JSValue then);
static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= FirstObjectType; }
/// Whose queue the job belongs to: that of the function that it calls, or of the function that goes on.
static JSGlobalObject *ownerOfJob(JSGlobalObject *ctx, InternalMicrotask task, const JSValue *a)
{
    JSValue decides = task == InternalMicrotask_PromiseReactionJob || task == InternalMicrotask_PromiseResolveThenableJob || task == InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotask ? a[1]
        : task == InternalMicrotask_InvokeFunctionJob ? a[0] : task >= InternalMicrotask_AsyncFunctionResume && task <= InternalMicrotask_AsyncGeneratorDriverResume ? a[2] : ValueUndefined;
    if (!isObject(decides))
        return ctx;
    JSGlobalObject *owner = task >= InternalMicrotask_AsyncFunctionResume ? JSCell_structure(JSValue_asCell(decides))->realm : realmForThenableJob(ctx, decides);
    return owner && (JSGlobalObject_heldJobs(owner) || JSGlobalObject_heldJobs(ctx)) ? owner : ctx;
}
static MicrotaskQueue *queueOf(VM *vm, JSGlobalObject *ctx)
{
    MicrotaskQueue *held = VM_hasHeldJobs(vm) ? JSGlobalObject_heldJobs(ctx) : NULL;
    return held ? held : &VM_promises(vm)->queue;
}
static bool grow(MicrotaskQueue *q)
{
    if (q->count < q->capacity)
        return true;
    uint32_t capacity = q->capacity ? q->capacity * 2 : 16;
    QueuedTask *tasks = malloc(capacity * sizeof *tasks);
    if (!tasks)
        return false;
    for (uint32_t i = 0; i < q->count; i++)
        tasks[i] = q->tasks[(q->head + i) & (q->capacity - 1)];
    free(q->tasks);
    *q = (MicrotaskQueue){ tasks, capacity, 0, q->count };
    return true;
}
static QueuedTask take(MicrotaskQueue *q)
{
    QueuedTask t = q->tasks[q->head];
    q->head = (q->head + 1) & (q->capacity - 1);
    q->count--;
    return t;
}
void JSGlobalObject_queueMicrotask(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, JSValue a0, JSValue a1, JSValue a2, JSValue a3)
{
    VM *vm = vmOf(ctx);
    if (VM_hasHeldJobs(vm))
        ctx = ownerOfJob(ctx, task, (JSValue[]){ a0, a1, a2, a3 });
    MicrotaskQueue *q = queueOf(vm, ctx);
    if (!grow(q))
        abort();
    q->tasks[(q->head + q->count++) & (q->capacity - 1)] = (QueuedTask){ .realm = ctx, .task = (uint8_t)task, .payload = payload, .arguments = { a0, a1, a2, a3 } };
}
bool JSGlobalObject_queueOpaqueJob(JSGlobalObject *ctx, OpaqueJobFunction *function, int argc, const JSValue *argv, JSValue asyncContext)
{
    MicrotaskQueue *q = queueOf(vmOf(ctx), ctx);
    OpaqueJob *job = grow(q) ? malloc(sizeof *job + (size_t)argc * sizeof *argv) : NULL;
    if (!job)
        return false;
    *job = (OpaqueJob){ function, asyncContext, argc };
    for (int i = 0; i < argc; i++)
        job->argv[i] = argv[i];
    q->tasks[(q->head + q->count++) & (q->capacity - 1)] = (QueuedTask){ .realm = ctx, .task = InternalMicrotask_Opaque, .job = job };
    return true;
}
bool JSGlobalObject_releaseHeldJob(JSGlobalObject *ctx)
{
    MicrotaskQueue *held = JSGlobalObject_heldJobs(ctx), *q = &VM_promises(vmOf(ctx))->queue;
    if (!held || !held->count)
        return false;
    if (!grow(q))
        abort();
    q->head = (q->head - 1) & (q->capacity - 1);
    q->count++;
    q->tasks[q->head] = take(held);
    return true;
}
void MicrotaskQueue_visit(MicrotaskQueue *q, SlotVisitor *v)
{
    for (uint32_t i = 0; i < q->count; i++) {
        QueuedTask *t = &q->tasks[(q->head + i) & (q->capacity - 1)];
        SlotVisitor_appendCell(v, t->realm);
        if (t->task != InternalMicrotask_Opaque) {
            for (uint32_t k = 0; k < maxMicrotaskArguments; k++)
                SlotVisitor_append(v, t->arguments[k]);
            continue;
        }
        SlotVisitor_append(v, t->job->asyncContext);
        for (int k = 0; k < t->job->argc; k++)
            SlotVisitor_append(v, t->job->argv[k]);
    }
}
void MicrotaskQueue_end(MicrotaskQueue *q)
{
    while (q->count) {
        QueuedTask t = take(q);
        if (t.task == InternalMicrotask_Opaque)
            free(t.job);
    }
    free(q->tasks);
    *q = (MicrotaskQueue){ 0 };
}
void VMPromises_visit(VM *vm, SlotVisitor *v)
{
    VMPromises *all = VM_promises(vm);
    if (all->slimReactionStructure)
        SlotVisitor_appendCell(v, all->slimReactionStructure);
    if (all->fullReactionStructure)
        SlotVisitor_appendCell(v, all->fullReactionStructure);
    for (uint32_t i = 0; i < numberOfResolvingFunctions; i++) {
        if (all->resolvingFunctionExecutables[i])
            SlotVisitor_appendCell(v, all->resolvingFunctionExecutables[i]);
    }
    MicrotaskQueue_visit(&all->queue, v);
}
void VMPromises_end(VM *vm)
{
    MicrotaskQueue_end(&VM_promises(vm)->queue);
}

/// AsyncContextSwapScope: the context of the job, and the one before it again on every way out.
static JSValue swapContext(VM *vm, JSValue to)
{
    JSValue before = *VM_asyncContext(vm);
    *VM_asyncContext(vm) = to == ValueEmpty ? ValueUndefined : to;
    return before;
}
static void callAndForget(JSGlobalObject *ctx, JSValue function, JSValue argument) { Heap_unprotect(vmOf(ctx), JSC_call(ctx, function, ValueUndefined, 1, &argument)); }
static JSValue nameOf(JSGlobalObject *ctx, JSValue base, PromiseName name) { return JSValue_get(ctx, base, VM_promiseName(vmOf(ctx), name), base, NULL); }
static void settleCapability(JSGlobalObject *ctx, JSValue capability, JSValue value, JSPromiseStatus status)
{
    JSValue function = nameOf(ctx, capability, status == JSPromise_Rejected ? PromiseName_reject : PromiseName_resolve);
    if (!hasException(vmOf(ctx)))
        callAndForget(ctx, function, value);
}

static void resolveWithoutHandler(JSGlobalObject *ctx, JSPromiseStatus status, JSValue promiseOrCapability, JSValue resolution)
{
    JSPromise *p = asPromise(promiseOrCapability);
    if (!p) {
        if (promiseOrCapability != ValueUndefined)
            settleCapability(ctx, promiseOrCapability, resolution, status);
    } else if (status == JSPromise_Rejected)
        JSPromise_rejectPromise(vmOf(ctx), p, resolution);
    else
        JSPromise_resolvePromise(JSCell_structure(&p->object.cell)->realm, p, resolution);
}
static void reactionJob(JSGlobalObject *ctx, uint8_t payload, const JSValue *a)
{
    VM *vm = vmOf(ctx);
    if ((payload & JSPromise_stateMask) == JSPromise_Rejected && isReactionToStop(a[1], a[2])) {
        resolveWithoutHandler(ctx, JSPromise_Rejected, a[0], a[2]);
        return;
    }
    JSValue before = swapContext(vm, payload & promiseReactionJobAsyncContextFlag ? a[3] : ValueUndefined);
    Heap_protect(vm, before);
    JSValue result = JSC_call(ctx, a[1], ValueUndefined, 1, &a[2]), error = ValueEmpty;
    JSPromise *p = asPromise(a[0]);
    if (a[0] == ValueUndefined || a[0] == ValueNull)
        Heap_unprotect(vm, result);
    else if (hasException(vm)) {
        if (VM_catchException(vm, &error)) {
            if (p)
                JSPromise_rejectPromise(vm, p, error);
            else
                settleCapability(ctx, a[0], error, JSPromise_Rejected);
        }
    } else if (result != ValueEmpty) {
        if (p)
            JSPromise_resolvePromise(JSCell_structure(&p->object.cell)->realm, p, result);
        else
            settleCapability(ctx, a[0], result, JSPromise_Fulfilled);
        Heap_unprotect(vm, result);
    }
    *VM_asyncContext(vm) = before;
    Heap_unprotect(vm, before);
}
static void rejectWithException(JSGlobalObject *ctx, JSFunctionWithFields *reject)
{
    JSValue error;
    if (VM_catchException(vmOf(ctx), &error))
        callAndForget(ctx, JSValue_fromCell(reject), error);
}
extern const ClassInfo JSBoundFunction_info;
/// Through bound functions and proxies to the function behind them. A proxy that was revoked: the realm so far, and nothing is thrown.
static JSGlobalObject *realmForThenableJob(JSGlobalObject *jobRealm, JSValue then)
{
    for (JSCell *f = JSValue_asCell(then);;) {
        Structure *s = JSCell_structure(f);
        if (s->classInfo == &JSBoundFunction_info)
            f = &((JSBoundFunction *)(void *)f)->targetFunction->cell;
        else if (f->type != ProxyObjectType)
            return s->realm;
        else {
            ProxyObject *p = (ProxyObject *)(void *)f;
            if (!JSValue_isCell(p->internalFields[ProxyObject_Handler]))
                return jobRealm;
            jobRealm = s->realm;
            f = JSValue_asCell(p->internalFields[ProxyObject_Target]);
        }
    }
}
static void thenableJob(JSGlobalObject *realm, JSValue thenable, JSValue then, ResolvingFunctions both)
{
    VM *vm = vmOf(realm);
    Heap_unprotect(vm, JSC_call(realm, then, thenable, 2, (JSValue[]){ JSValue_fromCell(both.resolve), JSValue_fromCell(both.reject) }));
    if (hasException(vm))
        rejectWithException(realm, both.reject);
}
/// The steps of the specification for a promise whose `constructor` or species somebody has changed: a capability that nobody reads is made all the same.
static void thenableJobFastSlow(JSGlobalObject *ctx, JSPromise *p, ResolvingFunctions both)
{
    VM *vm = vmOf(ctx);
    JSObject *constructor = promiseSpeciesConstructor(ctx, &p->object);
    if (constructor) {
        JSValue capability = constructor == JSGlobalObject_promiseConstructor(ctx) ? JSValue_fromCell(JSPromise_create(vm, JSGlobalObject_promiseStructure(ctx))) : JSPromise_createNewPromiseCapability(ctx, JSValue_fromCell(constructor));
        if (!hasException(vm)) {
            JSPromise_performPromiseThen(ctx, p, JSValue_fromCell(both.resolve), JSValue_fromCell(both.reject), capability);
            return;
        }
    }
    rejectWithException(ctx, both.reject);
}
static bool isUntouched(JSGlobalObject *ctx, JSPromise *p) { return JSCell_structure(&p->object.cell)->realm == ctx && promiseSpeciesConstructor_isUntouched(p); }

static void run(VM *vm, JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, const JSValue *a)
{
    switch (task) {
    case InternalMicrotask_None:
        abort();
    case InternalMicrotask_PromiseReactionJob:
        reactionJob(ctx, payload, a);
        return;
    case InternalMicrotask_PromiseResolveWithoutHandlerJob:
        resolveWithoutHandler(ctx, (JSPromiseStatus)payload, a[0], a[1]);
        return;
    case InternalMicrotask_PromiseFulfillWithoutHandlerJob: {
        JSPromise *p = asPromise(a[0]);
        if (JSPromise_status(p) != JSPromise_Pending)
            return;
        if (payload == JSPromise_Fulfilled)
            JSPromise_fulfillPromise(vm, p, a[1]);
        else
            JSPromise_rejectPromise(vm, p, a[1]);
        return;
    }
    case InternalMicrotask_PromiseResolveThenableJobFast: {
        JSPromise *p = asPromise(a[0]), *promiseToResolve = asPromise(a[1]);
        if (!isUntouched(ctx, p)) {
            thenableJobFastSlow(ctx, p, JSPromise_createResolvingFunctions(ctx, promiseToResolve));
            return;
        }
        JSValue before = swapContext(vm, a[2]);
        JSPromise_performPromiseThenWithInternalMicrotask(vm, p, InternalMicrotask_PromiseResolveWithoutHandlerJob, &promiseToResolve->object.cell, ValueUndefined, ValueEmpty);
        *VM_asyncContext(vm) = before;
        return;
    }
    case InternalMicrotask_PromiseResolveThenableJob: {
        JSValue before = swapContext(vm, a[3]);
        Heap_protect(vm, before);
        JSGlobalObject *realm = realmForThenableJob(ctx, a[1]);
        thenableJob(realm, a[0], a[1], JSPromise_createResolvingFunctions(realm, asPromise(a[2])));
        *VM_asyncContext(vm) = before;
        Heap_unprotect(vm, before);
        return;
    }
    case InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotaskFast:
    case InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotask: {
        bool isFast = task == InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotaskFast;
        JSValue context = a[isFast ? 1 : 2], asyncContext = a[isFast ? 2 : 3];
        if (isFast && isUntouched(ctx, asPromise(a[0]))) {
            JSPromise_performPromiseThenWithInternalMicrotask(vm, asPromise(a[0]), (InternalMicrotask)payload, NULL, context, asyncContext);
            return;
        }
        JSValue before = swapContext(vm, asyncContext);
        Heap_protect(vm, before);
        JSGlobalObject *realm = isFast ? ctx : realmForThenableJob(ctx, a[1]);
        ResolvingFunctions both;
        if (realm == ctx)
            both = JSPromise_createResolvingFunctionsWithInternalMicrotask(vm, ctx, (InternalMicrotask)payload, context, asyncContext);
        else {
            JSPromise *p = JSPromise_create(vm, JSGlobalObject_promiseStructure(ctx));
            JSPromise_performPromiseThenWithInternalMicrotask(vm, p, (InternalMicrotask)payload, NULL, context, asyncContext);
            both = JSPromise_createResolvingFunctions(realm, p);
        }
        if (isFast)
            thenableJobFastSlow(ctx, asPromise(a[0]), both);
        else
            thenableJob(realm, a[0], a[1], both);
        *VM_asyncContext(vm) = before;
        Heap_unprotect(vm, before);
        return;
    }
    case InternalMicrotask_Opaque:
        abort();
    case InternalMicrotask_InvokeFunctionJob:
        Heap_unprotect(vm, JSC_call(ctx, a[0], ValueUndefined, 0, NULL));
        return;
    case InternalMicrotask_PromiseRaceResolveJob:
    case InternalMicrotask_PromiseAllResolveJob:
    case InternalMicrotask_PromiseAllSettledResolveJob:
    case InternalMicrotask_PromiseAnyResolveJob:
    case InternalMicrotask_PromiseFinallyReactionJob:
    case InternalMicrotask_PromiseFinallyAwaitJob:
    case InternalMicrotask_AsyncFunctionResume:
    case InternalMicrotask_AsyncFromSyncIteratorContinue:
    case InternalMicrotask_AsyncFromSyncIteratorDone:
    case InternalMicrotask_AsyncGeneratorYieldAwaited:
    case InternalMicrotask_AsyncGeneratorBodyCallNormal:
    case InternalMicrotask_AsyncGeneratorBodyCallReturn:
    case InternalMicrotask_AsyncGeneratorAwaitReturn:
    case InternalMicrotask_AsyncGeneratorDriverResume:
    case InternalMicrotask_AsyncModuleExecutionResume:
    case InternalMicrotask_AsyncModuleExecutionDone:
        runInternalMicrotaskOfOthers(ctx, task, payload, a);
        return;
    }
}
bool VM_runOneMicrotask(VM *vm, JSGlobalObject **realm)
{
    MicrotaskQueue *q = &VM_promises(vm)->queue;
    if (!q->count)
        return false;
    QueuedTask t = take(q);
    *realm = t.realm;
    if (t.task == InternalMicrotask_Opaque) {
        JSValue before = swapContext(vm, t.job->asyncContext);
        Heap_protect(vm, before);
        for (int i = 0; i < t.job->argc; i++)
            Heap_protect(vm, t.job->argv[i]);
        Heap_unprotect(vm, t.job->function(t.realm, t.job->argc, t.job->argv));
        *VM_asyncContext(vm) = before;
        Heap_unprotect(vm, before);
        for (int i = 0; i < t.job->argc; i++)
            Heap_unprotect(vm, t.job->argv[i]);
        free(t.job);
        return true;
    }
    run(vm, t.realm, (InternalMicrotask)t.task, t.payload, t.arguments);
    __asm__ volatile("" : : "r"(&t) : "memory");
    return true;
}
