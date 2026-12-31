/// Promise and microtask interfaces follow Source/JavaScriptCore/runtime in Bun's WebKit fork at 2835cb4ec388.
/// BSD-2-Clause notices in ../borders/LICENSE-JavaScriptCore.md apply as follows.
/// JSPromise.h (Text 3) Copyright (C) 2013-2022 Apple Inc. All rights reserved.
/// Microtask.h (Text 3) Copyright (C) 2014 Apple Inc. All rights reserved.
/// JSFunctionWithFields.h (Text 3) Copyright (C) 2025 Apple Inc. All rights reserved.
/// JSPromiseReaction.h and MicrotaskQueue.h (Text 1) Copyright (C) 2025 Apple Inc. All rights reserved.
/// The layouts are those of borders/layout.h. A promise has no field for its realm: its structure knows it.
#ifndef LOKMA_JS_PROMISE_H
#define LOKMA_JS_PROMISE_H
#include "JSObjectProperties.h"
#include "executable.h"
#include "watch.h"

/// The built-in steps; the order is JavaScriptCore's, without those of WebAssembly and of its compiler ahead of time. A promise has 8 bits for the number.
#define FOR_EACH_INTERNAL_MICROTASK(V) \
    V(None) V(PromiseResolveThenableJobFast) V(PromiseResolveThenableJobWithInternalMicrotaskFast) V(PromiseResolveThenableJob) V(PromiseResolveThenableJobWithInternalMicrotask) \
    V(PromiseResolveWithoutHandlerJob) V(PromiseFulfillWithoutHandlerJob) V(PromiseRaceResolveJob) V(PromiseAllResolveJob) V(PromiseAllSettledResolveJob) V(PromiseAnyResolveJob) \
    V(PromiseFinallyReactionJob) V(PromiseFinallyAwaitJob) V(PromiseReactionJob) V(AsyncFunctionResume) V(AsyncFromSyncIteratorContinue) V(AsyncFromSyncIteratorDone) \
    V(AsyncGeneratorYieldAwaited) V(AsyncGeneratorBodyCallNormal) V(AsyncGeneratorBodyCallReturn) V(AsyncGeneratorAwaitReturn) V(AsyncGeneratorDriverResume) V(InvokeFunctionJob) \
    V(AsyncModuleExecutionResume) V(AsyncModuleExecutionDone) V(Opaque)
typedef enum InternalMicrotask {
#define ONE(name) InternalMicrotask_##name,
    FOR_EACH_INTERNAL_MICROTASK(ONE)
#undef ONE
} InternalMicrotask;
/// In the payload of a PromiseReactionJob, beside the status: the fourth argument is the async context of the handler.
enum { promiseReactionJobAsyncContextFlag = 0x80, maxMicrotaskArguments = 4 };

/// JSFunctionWithFields: a function in C with two values of its own.
typedef struct JSFunctionWithFields { JSFunction function; JSValue internalFields[2]; } JSFunctionWithFields;
enum { FunctionField_ResolvingPromise, FunctionField_ResolvingOther, FunctionField_FirstResolvingPromise = 0, FunctionField_ResolvingWithInternalMicrotaskContext = 0, FunctionField_ResolvingWithInternalMicrotaskOther = 1 };
_Static_assert(sizeof(JSFunctionWithFields) == 48, "as in JavaScriptCore");

/// One job. `realm` is the one of the promise that was settled, or of the thenable; the queue holds it.
/// The task Opaque is a job of the host or of the library, a function in C with any number of values: `job` belongs to the queue until it runs.
typedef struct OpaqueJob OpaqueJob;
typedef JSValue OpaqueJobFunction(JSGlobalObject *ctx, int argc, JSValue *argv);
struct OpaqueJob { OpaqueJobFunction *function; JSValue asyncContext; int argc; JSValue argv[]; };
typedef struct QueuedTask { JSGlobalObject *realm; uint8_t task, payload; union { JSValue arguments[maxMicrotaskArguments]; OpaqueJob *job; }; } QueuedTask;
/// First in, first out, a ring of a power of two. It is a root: MicrotaskQueue_visit() belongs to a constraint that is asked again until nothing new is found, so a store needs no barrier.
typedef struct MicrotaskQueue { QueuedTask *tasks; uint32_t capacity, head, count; } MicrotaskQueue;

/// What the runtime has for promises. All zero, then VMPromises_initialize(). The six functions are made at the first question, by JSPromise_resolvingFunctionExecutable().
typedef enum ResolvingFunctionKind { ResolvingFunction_Resolve, ResolvingFunction_Reject, ResolvingFunction_FirstResolve, ResolvingFunction_FirstReject,
    ResolvingFunction_ResolveWithInternalMicrotask, ResolvingFunction_RejectWithInternalMicrotask, numberOfResolvingFunctions } ResolvingFunctionKind;
typedef struct VMPromises { Structure *slimReactionStructure, *fullReactionStructure; JSCell *resolvingFunctionExecutables[numberOfResolvingFunctions]; MicrotaskQueue queue; } VMPromises;
void VMPromises_initialize(VM *vm), VMPromises_visit(VM *vm, SlotVisitor *v), VMPromises_end(VM *vm);

JSPromise *JSPromise_create(VM *vm, Structure *structure);
static inline JSPromiseStatus JSPromise_status(const JSPromise *p) { return (JSPromiseStatus)(JSPromise_flags(p) & JSPromise_stateMask); }
static inline bool JSPromise_isHandled(const JSPromise *p) { return JSPromise_flags(p) & JSPromise_isHandledFlag; }
/// The value or the reason; undefined for a promise that waits.
static inline JSValue JSPromise_result(const JSPromise *p) { return JSPromise_status(p) == JSPromise_Pending ? ValueUndefined : p->slot; }
void JSPromise_markAsHandled(JSPromise *p);

/// These three ask nobody whether the promise is resolved already: `resolve` is for whoever owns the promise alone.
void JSPromise_fulfillPromise(VM *vm, JSPromise *p, JSValue value), JSPromise_rejectPromise(VM *vm, JSPromise *p, JSValue reason);
void JSPromise_resolvePromise(JSGlobalObject *ctx, JSPromise *p, JSValue resolution);
/// For the host: nothing happens if somebody has resolved the promise before.
void JSPromise_resolve(JSGlobalObject *ctx, JSPromise *p, JSValue value), JSPromise_reject(VM *vm, JSPromise *p, JSValue reason), JSPromise_rejectAsHandled(VM *vm, JSPromise *p, JSValue reason);
void JSPromise_fulfill(VM *vm, JSPromise *p, JSValue value);
/// `promiseOrCapability`: a promise, an object with `resolve` and `reject`, or undefined if nobody wants the result.
void JSPromise_performPromiseThen(JSGlobalObject *ctx, JSPromise *p, JSValue onFulfilled, JSValue onRejected, JSValue promiseOrCapability);
/// `cell` or `asyncContext`, never both; ValueEmpty and undefined are none.
void JSPromise_performPromiseThenWithInternalMicrotask(VM *vm, JSPromise *p, InternalMicrotask task, JSCell *cell, JSValue context, JSValue asyncContext);
/// `await`: a promise of this realm needs no job of its own.
void JSPromise_resolveWithInternalMicrotaskForAsyncAwait(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context);
void JSPromise_resolveWithInternalMicrotask(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context, JSValue asyncContext);
bool JSPromise_isThenFastAndNonObservable(JSPromise *p), isDefinitelyNonThenable(JSObject *o, JSGlobalObject *ctx);
/// promiseSpeciesWatchpointIsValid.
bool promiseSpeciesConstructor_isUntouched(JSPromise *p);
/// NULL: it threw.
JSObject *promiseSpeciesConstructor(JSGlobalObject *ctx, JSObject *o);

JSFunctionWithFields *JSFunctionWithFields_create(VM *vm, JSGlobalObject *ctx, JSCell *nativeExecutable);
typedef struct ResolvingFunctions { JSFunctionWithFields *resolve, *reject; } ResolvingFunctions;
/// The first two know each other: whoever is called first turns both off. The others ask the flag of the promise, for a promise that has no other pair.
ResolvingFunctions JSPromise_createResolvingFunctions(JSGlobalObject *ctx, JSPromise *p), JSPromise_createFirstResolvingFunctions(JSGlobalObject *ctx, JSPromise *p);
/// A pair for a thenable that is awaited: there is no promise, the first field is a slim reaction with the step and its context.
ResolvingFunctions JSPromise_createResolvingFunctionsWithInternalMicrotask(VM *vm, JSGlobalObject *ctx, InternalMicrotask task, JSValue context, JSValue asyncContext);
/// The body of all six.
void JSPromise_callResolvingFunction(JSGlobalObject *ctx, JSFunctionWithFields *callee, ResolvingFunctionKind kind, JSValue argument);

void JSGlobalObject_queueMicrotask(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, JSValue a0, JSValue a1, JSValue a2, JSValue a3);
/// Behind all that wait, with the values as they are. False without memory.
bool JSGlobalObject_queueOpaqueJob(JSGlobalObject *ctx, OpaqueJobFunction *function, int argc, const JSValue *argv, JSValue asyncContext);
/// A realm that keeps its jobs (node:vm, microtaskMode) has a queue of its own. This puts the oldest of it in front of all that wait in the common one; false if there is none.
bool JSGlobalObject_releaseHeldJob(JSGlobalObject *ctx);
void MicrotaskQueue_visit(MicrotaskQueue *q, SlotVisitor *v), MicrotaskQueue_end(MicrotaskQueue *q);
static inline bool MicrotaskQueue_isEmpty(const MicrotaskQueue *q) { return !q->count; }
/// Runs the oldest job. False: there was none. `*realm`: whose job it was. An exception that nobody caught stays in the VM: a handler without a promise, a capability that throws.
bool VM_runOneMicrotask(VM *vm, JSGlobalObject **realm);

/// Asked of others.
/// NULL unless the realm keeps its jobs; VM_hasHeldJobs() is false until the first realm does.
MicrotaskQueue *JSGlobalObject_heldJobs(JSGlobalObject *ctx);
bool VM_hasHeldJobs(VM *vm);
/// The reason is a stop and the handler a function of a script, which must not hear of it.
bool isReactionToStop(JSValue handler, JSValue reason);
/// The driver: VMPromises lies in the runtime; the async context that is active; three of the realm; and JSRuntime.host_promise_rejection_tracker.
VMPromises *VM_promises(VM *vm);
JSValue *VM_asyncContext(VM *vm);
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx), *JSGlobalObject_functionWithFieldsStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx), *JSGlobalObject_promisePrototype(JSGlobalObject *ctx), *JSGlobalObject_objectPrototype(JSGlobalObject *ctx);
void JSGlobalObject_promiseRejectionTracker(JSGlobalObject *ctx, JSPromise *p, bool isHandled);
JSCell *JSPromise_resolvingFunctionExecutable(JSGlobalObject *ctx, ResolvingFunctionKind kind);
/// The names `then`, `constructor`, `resolve`, `reject` and Symbol.species.
typedef enum PromiseName { PromiseName_then, PromiseName_constructor, PromiseName_resolve, PromiseName_reject, PromiseName_species } PromiseName;
JSAtom VM_promiseName(VM *vm, PromiseName name);
/// The frames: the result is protected.
JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args);
/// The exceptions: takes the exception away and gives its value; false, and it stays, if the program is being stopped.
bool VM_catchException(VM *vm, JSValue *value);
JSValue JSGlobalObject_createTypeError(JSGlobalObject *ctx, const char *message);
void JSGlobalObject_throwTypeError(JSGlobalObject *ctx, const char *message);
/// The library: { promise, resolve, reject }, or ValueException.
JSValue JSPromise_createNewPromiseCapability(JSGlobalObject *ctx, JSValue constructor);
/// The steps of async functions, generators, modules and combinators: the generators, the modules and the library.
void runInternalMicrotaskOfOthers(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, const JSValue *arguments);
#endif
