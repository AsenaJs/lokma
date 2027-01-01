/// See JSCoroutine.h for the sources in Bun's fork of JavaScriptCore (two-clause BSD), including builtins/GeneratorPrototype.js and runtime/JSMicrotask.cpp.
#include "ScopeInternals.h"
#include "JSCoroutine.h"
#include "IteratorOperations.h"
#include "JSInternalFieldObject.h"
#include "Interpreter.h"
#include "MicrotaskCall.h"
#include "VMTraps.h"

int JSValue_toBoolean(JSGlobalObject *ctx, JSValue v);

static JSInternalFieldObject *fieldsOf(JSObject *o) { return (JSInternalFieldObject *)(void *)o; }
static JSValue get(JSObject *o, uint32_t field) { return JSInternalFieldObject_get(fieldsOf(o), field); }
static void put(VM *vm, JSObject *o, uint32_t field, JSValue v) { JSInternalFieldObject_put(vm, fieldsOf(o), field, v); }
static void setState(JSObject *o, int32_t state) { __atomic_store_n(&fieldsOf(o)->internalFields[JSGenerator_State], JSValue_fromInt32(state), __ATOMIC_RELAXED); }
static JSGlobalObject *realmOf(const JSObject *o) { return JSCell_structure(&o->cell)->realm; }
static bool hasType(JSValue v, JSType type) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == type; }
static bool isObjectValue(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= FirstObjectType; }
static JSValue owned(VM *vm, void *cell) { return Heap_protectCell(vm, cell), JSValue_fromCell(cell); }
static bool hasException(VM *vm) { return VM_fields(vm)->exception; }
static JSPromise *newPromise(VM *vm, JSGlobalObject *ctx) { return JSPromise_create(vm, JSGlobalObject_promiseStructure(ctx)); }

void throwTypeErrorWithText(JSGlobalObject *ctx, const char *text) { JSGlobalObject_throwTypeError(ctx, text); }

/// Runs the body from `state` on. ValueException, or a value that is protected.
static JSValue callBody(VM *vm, JSObject *generator, int32_t state, JSValue value, int32_t mode)
{
    const JSValue arguments[] = { JSValue_fromCell(generator), JSValue_fromInt32(state), value, JSValue_fromInt32(mode) };
    JSValue result = MicrotaskCallCache_call(VM_microtaskCallCache(vm), realmOf(generator), get(generator, JSGenerator_Next), get(generator, JSGenerator_This), &generator->cell, 4, arguments);
    ensureStillAlive(generator);
    return result;
}

extern const ClassInfo JSFinalObject_info;
extern const TypeInfo JSFinalObject_typeInfo;
enum { iteratorResultObjectValuePropertyOffset, iteratorResultObjectDonePropertyOffset };
static Structure *iteratorResultStructure(VM *vm, JSGlobalObject *ctx)
{
    RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    if (r->iteratorResult)
        return r->iteratorResult;
    Structure *s = Structure_create(vm, ctx, JSValue_fromCell(JSGlobalObject_objectPrototype(ctx)), JSFinalObject_typeInfo, &JSFinalObject_info, 0, 2);
    PropertyOffset valueOffset = Structure_addPropertyWithoutTransition(vm, s, ScopeAtom_value, 0, NULL, NULL);
    PropertyOffset doneOffset = Structure_addPropertyWithoutTransition(vm, s, ScopeAtom_done, 0, NULL, NULL);
    assert(valueOffset == iteratorResultObjectValuePropertyOffset && doneOffset == iteratorResultObjectDonePropertyOffset);
    (void)valueOffset;
    (void)doneOffset;
    r->iteratorResult = s;
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
    return s;
}
JSObject *createIteratorResultObject(JSGlobalObject *ctx, JSValue value, bool done)
{
    VM *vm = HeapCell_vm(JSGlobalObject_cell(ctx));
    Structure *s = iteratorResultStructure(vm, ctx);
    JSObject *o = Cell_allocate(vm, sizeof *o + 2 * sizeof(JSValue));
    Cell_initialize(&o->cell, s);
    o->butterfly = NULL;
    JSValue *slots = JSObject_inlineStorage(o);
    slots[iteratorResultObjectValuePropertyOffset] = value;
    slots[iteratorResultObjectDonePropertyOffset] = done ? ValueTrue : ValueFalse;
    ensureStillAlive(s);
    return JSCell_finishCreation(vm, o);
}

JSValue JSGenerator_resume(JSGlobalObject *ctx, JSValue thisValue, JSValue value, int32_t mode, bool *done)
{
    *done = true;
    if (!hasType(thisValue, JSGeneratorType)) {
        throwTypeErrorWithText(ctx, "|this| should be a generator");
        return ValueException;
    }
    JSObject *generator = (JSObject *)JSValue_asCell(thisValue);
    VM *vm = VM_ofCell(generator);
    int32_t state = JSGenerator_state(generator);
    if (state == JSGenerator_Executing) {
        throwTypeErrorWithText(ctx, "Generator is executing");
        return ValueException;
    }
    if (state == JSGenerator_Init && mode != JSGenerator_NormalMode) {
        state = JSGenerator_Completed;
        setState(generator, state);
    }
    if (state == JSGenerator_Completed) {
        if (mode == JSGenerator_ThrowMode) {
            VM_throwException(ctx, value);
            return ValueException;
        }
        value = mode == JSGenerator_NormalMode ? ValueUndefined : value;
        Heap_protect(vm, value);
        return value;
    }
    setState(generator, JSGenerator_Executing);
    JSValue result = callBody(vm, generator, state, value, mode);
    if (result == ValueException) {
        if (!VM_hasPendingTerminationException(vm))
            setState(generator, JSGenerator_Completed);
        return result;
    }
    *done = JSGenerator_state(generator) == JSGenerator_Executing;
    if (*done)
        setState(generator, JSGenerator_Completed);
    return result;
}

/// fulfillWithInternalMicrotask and rejectWithInternalMicrotask.
static void queueStep(VM *vm, JSGlobalObject *ctx, JSPromiseStatus status, JSValue argument, InternalMicrotask task, JSValue context)
{
    JSGlobalObject_queueMicrotask(ctx, task, (uint8_t)status, ValueUndefined, argument, context, *VM_asyncContext(vm));
}

/// Functions with `async`.
static void asyncFunctionArrangeAwaitResume(VM *vm, JSGlobalObject *ctx, JSObject *generator, JSValue value)
{
    if (value == JSValue_fromCell(VM_fastSentinel(vm, fastAsyncGeneratorSentinel)))
        return;
    JSPromise_resolveWithInternalMicrotaskForAsyncAwait(ctx, value, InternalMicrotask_AsyncFunctionResume, JSValue_fromCell(generator));
}
void asyncFunctionDrive(JSGlobalObject *ctx, JSObject *generator, JSValue value) { asyncFunctionArrangeAwaitResume(VM_ofCell(generator), ctx, generator, value); }
static void asyncFunctionGeneratorBodyCall(VM *vm, JSObject *generator, JSValue resolution, int32_t mode)
{
    JSGlobalObject *ctx = realmOf(generator);
    int32_t state = JSGenerator_state(generator);
    setState(generator, JSGenerator_Executing);
    JSValue value = callBody(vm, generator, state, resolution, mode);
    if (value == ValueException) {
        JSValue error;
        if (VM_catchException(vm, &error))
            JSPromise_reject(vm, (JSPromise *)(void *)JSValue_asCell(get(generator, JSAsyncFunctionGenerator_Context)), error);
        return;
    }
    if (JSGenerator_state(generator) == JSGenerator_Executing)
        JSPromise_resolve(ctx, (JSPromise *)(void *)JSValue_asCell(get(generator, JSAsyncFunctionGenerator_Context)), value);
    else
        asyncFunctionArrangeAwaitResume(vm, ctx, generator, value);
    Heap_unprotect(vm, value);
}
static int32_t modeForStatus(uint8_t status) { return status == JSPromise_Rejected ? JSGenerator_ThrowMode : JSGenerator_NormalMode; }

/// The queue of an async generator.
static const uint64_t pointerMask = (UINT64_C(1) << JSPromise_flagsShift) - 1;
static JSSlimPromiseReaction *nextRequest(const JSSlimPromiseReaction *r) { return (JSSlimPromiseReaction *)(uintptr_t)(r->base.next & pointerMask); }
static void setNextRequest(VM *vm, JSSlimPromiseReaction *r, JSSlimPromiseReaction *next)
{
    __atomic_store_n(&r->base.next, (r->base.next & ~pointerMask) | (uintptr_t)next, __ATOMIC_RELAXED);
    Heap_writeBarrierOwner(vm, &r->base.cell);
}
void JSAsyncGenerator_enqueue(VM *vm, JSObject *generator, JSValue value, int32_t mode, JSObject *target)
{
    if (JSAsyncGenerator_isQueueEmpty(generator)) {
        put(vm, generator, JSAsyncGenerator_ResumeValue, value);
        put(vm, generator, JSAsyncGenerator_ResumeMode, JSValue_fromInt32(mode));
        put(vm, generator, JSAsyncGenerator_ResumePromise, JSValue_fromCell(target));
        return;
    }
    JSSlimPromiseReaction *item = Cell_allocate(vm, sizeof *item);
    Cell_initialize(&item->base.cell, VM_promises(vm)->slimReactionStructure);
    item->base.promise = JSValue_fromCell(target);
    item->handlerOrContext = value;
    JSValue last = get(generator, JSAsyncGenerator_Queue);
    JSSlimPromiseReaction *tail = last == ValueNull ? item : (JSSlimPromiseReaction *)(void *)JSValue_asCell(last);
    item->base.next = (uint64_t)(uintptr_t)(last == ValueNull ? item : nextRequest(tail)) | (uint64_t)(uint8_t)mode << JSPromise_flagsShift;
    JSCell_finishCreation(vm, item);
    if (tail != item)
        setNextRequest(vm, tail, item);
    put(vm, generator, JSAsyncGenerator_Queue, JSValue_fromCell(item));
}
JSObject *JSAsyncGenerator_dequeue(VM *vm, JSObject *generator)
{
    JSObject *target = (JSObject *)JSValue_asCell(get(generator, JSAsyncGenerator_ResumePromise));
    JSValue last = get(generator, JSAsyncGenerator_Queue);
    if (last == ValueNull) {
        put(vm, generator, JSAsyncGenerator_ResumeMode, JSValue_fromInt32(JSAsyncGenerator_EmptyMode));
        put(vm, generator, JSAsyncGenerator_ResumeValue, ValueUndefined);
        put(vm, generator, JSAsyncGenerator_ResumePromise, ValueUndefined);
        return target;
    }
    JSSlimPromiseReaction *tail = (JSSlimPromiseReaction *)(void *)JSValue_asCell(last), *head = nextRequest(tail);
    put(vm, generator, JSAsyncGenerator_ResumePromise, head->base.promise);
    put(vm, generator, JSAsyncGenerator_ResumeValue, head->handlerOrContext);
    put(vm, generator, JSAsyncGenerator_ResumeMode, JSValue_fromInt32((int32_t)(uint8_t)(head->base.next >> JSPromise_flagsShift)));
    if (head == tail)
        put(vm, generator, JSAsyncGenerator_Queue, ValueNull);
    else
        setNextRequest(vm, tail, nextRequest(head));
    return target;
}
static int32_t resumeModeOf(JSObject *generator) { return JSValue_asInt32(get(generator, JSAsyncGenerator_ResumeMode)); }

/// Gives a step to a `for await`. While nobody can see `then` the object of the last step serves again, if it went to the same function: that one has read it by now.
static void settleDriverWithIteratorResult(VM *vm, JSObject *producer, JSValue value, bool done, JSObject *driver)
{
    JSGlobalObject *realm = realmOf(producer);
    if (!WatchpointSet_isStillValid(&JSGlobalObject_watchpoints(realm)->promiseThenWatchpointSet) || !isDefinitelyNonThenable(JSGlobalObject_objectPrototype(realm), realm)) {
        JSPromise_resolveWithInternalMicrotask(realm, JSValue_fromCell(createIteratorResultObject(realm, value, done)), InternalMicrotask_AsyncGeneratorDriverResume, JSValue_fromCell(driver), *VM_asyncContext(vm));
        return;
    }
    bool isGenerator = producer->cell.type == JSAsyncGeneratorType;
    JSValue *cachedSlot = isGenerator ? &fieldsOf(producer)->internalFields[JSAsyncGenerator_CachedDriverResult] : &((JSAsyncFromSyncIterator *)(void *)producer)->cachedResult;
    JSObject *result;
    if (isObjectValue(*cachedSlot) && (!isGenerator || get(producer, JSAsyncGenerator_CachedDriverResultTarget) == JSValue_fromCell(driver))) {
        result = (JSObject *)JSValue_asCell(*cachedSlot);
        WriteBarrier_setSlot(vm, JSObject_locationForOffset(result, iteratorResultObjectValuePropertyOffset), &result->cell, value);
        WriteBarrier_setSlot(vm, JSObject_locationForOffset(result, iteratorResultObjectDonePropertyOffset), &result->cell, done ? ValueTrue : ValueFalse);
    } else {
        result = createIteratorResultObject(realm, value, done);
        WriteBarrier_setSlot(vm, cachedSlot, &producer->cell, JSValue_fromCell(result));
        if (isGenerator)
            put(vm, producer, JSAsyncGenerator_CachedDriverResultTarget, JSValue_fromCell(driver));
    }
    queueStep(vm, realm, JSPromise_Fulfilled, JSValue_fromCell(result), InternalMicrotask_AsyncGeneratorDriverResume, JSValue_fromCell(driver));
}

static void asyncGeneratorDrainQueue(VM *vm, JSObject *generator);

static void asyncGeneratorCompleteStep(VM *vm, JSObject *generator, JSValue value, bool isThrow, bool done)
{
    JSGlobalObject *ctx = realmOf(generator);
    JSObject *target = JSAsyncGenerator_dequeue(vm, generator);
    if (target->cell.type != JSPromiseType) {
        if (isThrow)
            queueStep(vm, ctx, JSPromise_Rejected, value, InternalMicrotask_AsyncGeneratorDriverResume, JSValue_fromCell(target));
        else
            settleDriverWithIteratorResult(vm, generator, value, done, target);
    } else if (isThrow)
        JSPromise_reject(vm, (JSPromise *)(void *)target, value);
    else
        JSPromise_resolve(ctx, (JSPromise *)(void *)target, JSValue_fromCell(createIteratorResultObject(ctx, value, done)));
}
static void asyncGeneratorAwaitReturn(JSObject *generator)
{
    JSPromise_resolveWithInternalMicrotaskForAsyncAwait(realmOf(generator), get(generator, JSAsyncGenerator_ResumeValue), InternalMicrotask_AsyncGeneratorAwaitReturn, JSValue_fromCell(generator));
}
static void asyncGeneratorDrainQueue(VM *vm, JSObject *generator)
{
    while (!JSAsyncGenerator_isQueueEmpty(generator)) {
        int32_t mode = resumeModeOf(generator);
        if (mode == JSGenerator_ReturnMode) {
            asyncGeneratorAwaitReturn(generator);
            return;
        }
        bool isThrow = mode == JSGenerator_ThrowMode;
        asyncGeneratorCompleteStep(vm, generator, isThrow ? get(generator, JSAsyncGenerator_ResumeValue) : ValueUndefined, isThrow, true);
        if (hasException(vm))
            return;
    }
    setState(generator, JSGenerator_Completed);
}
static void setReason(JSObject *generator, int32_t reason) { setState(generator, (JSGenerator_state(generator) & ~JSAsyncGenerator_reasonMask) | reason); }
static void asyncGeneratorBodyCall(VM *vm, JSObject *generator, JSValue resumeValue, int32_t mode)
{
    while (true) {
        int32_t state = JSGenerator_state(generator);
        setState(generator, JSGenerator_Executing);
        JSValue value = callBody(vm, generator, state >> JSAsyncGenerator_reasonShift, resumeValue, mode), error = ValueEmpty;
        bool isThrow = value == ValueException;
        if (isThrow && !VM_catchException(vm, &error))
            return;
        if (JSGenerator_state(generator) <= 0 || isThrow) {
            setState(generator, JSAsyncGenerator_DrainingQueue);
            asyncGeneratorCompleteStep(vm, generator, isThrow ? error : value, isThrow, true);
            if (!isThrow)
                Heap_unprotect(vm, value);
            if (!hasException(vm))
                asyncGeneratorDrainQueue(vm, generator);
            return;
        }
        if (value == JSValue_fromCell(VM_fastSentinel(vm, fastAsyncGeneratorSentinel))) {
            Heap_unprotect(vm, value);
            return;
        }
        int32_t reason = JSGenerator_state(generator) & JSAsyncGenerator_reasonMask;
        if (reason != JSAsyncGenerator_YieldNoAwait) {
            InternalMicrotask task = InternalMicrotask_AsyncGeneratorBodyCallNormal;
            if (reason == JSAsyncGenerator_Yield) {
                setReason(generator, JSAsyncGenerator_Await);
                task = InternalMicrotask_AsyncGeneratorYieldAwaited;
            }
            JSPromise_resolveWithInternalMicrotaskForAsyncAwait(realmOf(generator), value, task, JSValue_fromCell(generator));
            Heap_unprotect(vm, value);
            return;
        }
        setReason(generator, JSAsyncGenerator_Await);
        asyncGeneratorCompleteStep(vm, generator, value, false, false);
        Heap_unprotect(vm, value);
        if (hasException(vm))
            return;
        if (JSAsyncGenerator_isQueueEmpty(generator)) {
            setReason(generator, JSAsyncGenerator_Yield);
            return;
        }
        resumeValue = get(generator, JSAsyncGenerator_ResumeValue);
        mode = resumeModeOf(generator);
        if (mode == JSGenerator_ReturnMode) {
            JSPromise_resolveWithInternalMicrotaskForAsyncAwait(realmOf(generator), resumeValue, InternalMicrotask_AsyncGeneratorBodyCallReturn, JSValue_fromCell(generator));
            return;
        }
    }
}
static void asyncGeneratorUnwrapYieldResumption(VM *vm, JSObject *generator, JSValue value, int32_t mode)
{
    if (mode != JSGenerator_ReturnMode) {
        asyncGeneratorBodyCall(vm, generator, value, mode);
        return;
    }
    setReason(generator, JSAsyncGenerator_Await);
    JSPromise_resolveWithInternalMicrotaskForAsyncAwait(realmOf(generator), value, InternalMicrotask_AsyncGeneratorBodyCallReturn, JSValue_fromCell(generator));
}
static void asyncGeneratorResume(VM *vm, JSObject *generator) { asyncGeneratorUnwrapYieldResumption(vm, generator, get(generator, JSAsyncGenerator_ResumeValue), resumeModeOf(generator)); }
/// The state is Await while the request is answered: whoever comes in between only stands in the queue.
static void asyncGeneratorYield(VM *vm, JSObject *generator, JSValue value)
{
    setReason(generator, JSAsyncGenerator_Await);
    asyncGeneratorCompleteStep(vm, generator, value, false, false);
    if (hasException(vm))
        return;
    if (!JSAsyncGenerator_isQueueEmpty(generator))
        asyncGeneratorResume(vm, generator);
    else
        setReason(generator, JSAsyncGenerator_Yield);
}

static bool isReady(int32_t state) { return state == JSGenerator_Init || JSAsyncGenerator_isSuspendedYieldState(state); }
static JSObject *validated(JSGlobalObject *ctx, VM *vm, JSValue thisValue, JSPromise *promise)
{
    if (hasType(thisValue, JSAsyncGeneratorType))
        return (JSObject *)JSValue_asCell(thisValue);
    JSPromise_reject(vm, promise, JSGlobalObject_createTypeError(ctx, "|this| should be an async generator"));
    return NULL;
}
JSValue asyncGeneratorNext(JSGlobalObject *ctx, JSValue thisValue, JSValue value)
{
    VM *vm = VM_ofCell(JSGlobalObject_promiseStructure(ctx));
    JSPromise *promise = newPromise(vm, ctx);
    JSValue result = owned(vm, promise);
    JSObject *generator = validated(ctx, vm, thisValue, promise);
    if (!generator)
        return result;
    int32_t state = JSGenerator_state(generator);
    if (state == JSGenerator_Completed) {
        JSPromise_resolve(ctx, promise, JSValue_fromCell(createIteratorResultObject(realmOf(generator), ValueUndefined, true)));
        return result;
    }
    JSAsyncGenerator_enqueue(vm, generator, value, JSGenerator_NormalMode, &promise->object);
    if (isReady(state))
        asyncGeneratorResume(vm, generator);
    return result;
}
JSValue asyncGeneratorReturn(JSGlobalObject *ctx, JSValue thisValue, JSValue value)
{
    VM *vm = VM_ofCell(JSGlobalObject_promiseStructure(ctx));
    JSPromise *promise = newPromise(vm, ctx);
    JSValue result = owned(vm, promise);
    JSObject *generator = validated(ctx, vm, thisValue, promise);
    if (!generator)
        return result;
    JSAsyncGenerator_enqueue(vm, generator, value, JSGenerator_ReturnMode, &promise->object);
    int32_t state = JSGenerator_state(generator);
    if (state == JSGenerator_Init || state == JSGenerator_Completed) {
        setState(generator, JSAsyncGenerator_DrainingQueue);
        asyncGeneratorAwaitReturn(generator);
    } else if (JSAsyncGenerator_isSuspendedYieldState(state))
        asyncGeneratorResume(vm, generator);
    return result;
}
JSValue asyncGeneratorThrow(JSGlobalObject *ctx, JSValue thisValue, JSValue exception)
{
    VM *vm = VM_ofCell(JSGlobalObject_promiseStructure(ctx));
    JSPromise *promise = newPromise(vm, ctx);
    JSValue result = owned(vm, promise);
    JSObject *generator = validated(ctx, vm, thisValue, promise);
    if (!generator)
        return result;
    int32_t state = JSGenerator_state(generator);
    if (state == JSGenerator_Init)
        setState(generator, state = JSGenerator_Completed);
    if (state == JSGenerator_Completed) {
        JSPromise_reject(vm, promise, exception);
        return result;
    }
    JSAsyncGenerator_enqueue(vm, generator, exception, JSGenerator_ThrowMode, &promise->object);
    if (JSAsyncGenerator_isSuspendedYieldState(state))
        asyncGeneratorResume(vm, generator);
    return result;
}

/// A synchronous iterator behind an asynchronous face.
static JSObject *syncIteratorOf(const JSAsyncFromSyncIterator *i) { return (JSObject *)(uintptr_t)(i->syncIteratorAndMode & pointerMask); }
static JSValue getNamed(JSGlobalObject *ctx, JSValue base, JSAtom name) { return JSValue_get(ctx, base, name, base, NULL); }
static void awaitAndContinue(VM *vm, JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSObject *target, bool closeOnRejection, JSValue value, bool done)
{
    JSValue context;
    if (!__atomic_load_n(&iterator->targetAndCloseOnRejection, __ATOMIC_RELAXED)) {
        JSAsyncFromSyncIterator_setTarget(vm, iterator, &target->cell, closeOnRejection);
        context = JSValue_fromCell(iterator);
    } else {
        JSSlimPromiseReaction *item = Cell_allocate(vm, sizeof *item);
        Cell_initialize(&item->base.cell, VM_promises(vm)->slimReactionStructure);
        item->base.promise = JSValue_fromCell(target);
        item->handlerOrContext = JSValue_fromCell(iterator);
        item->base.next = (uint64_t)(closeOnRejection ? 1 : 0) << JSPromise_flagsShift;
        JSCell_finishCreation(vm, item);
        context = JSValue_fromCell(item);
    }
    JSPromise_resolveWithInternalMicrotaskForAsyncAwait(ctx, value, done ? InternalMicrotask_AsyncFromSyncIteratorDone : InternalMicrotask_AsyncFromSyncIteratorContinue, context);
}
/// The value is not protected. After an exception the VM has one.
static bool callSyncIteratorMethodAndExtract(VM *vm, JSGlobalObject *ctx, JSValue method, JSObject *syncIterator, JSValue argument, JSValue *value)
{
    if (getCallData(method).type == CallData_None) {
        throwTypeErrorWithText(ctx, "Iterator method is not callable.");
        return false;
    }
    JSValue result = JSC_call(ctx, method, JSValue_fromCell(syncIterator), argument == ValueEmpty ? 0 : 1, &argument);
    if (result == ValueException)
        return false;
    if (!isObjectValue(result)) {
        Heap_unprotect(vm, result);
        throwTypeErrorWithText(ctx, "Iterator result interface is not an object.");
        return false;
    }
    bool done = false;
    JSValue asked = getNamed(ctx, result, ScopeAtom_done);
    if (!hasException(vm)) {
        done = JSValue_toBoolean(ctx, asked);
        *value = getNamed(ctx, result, ScopeAtom_value);
    }
    Heap_unprotect(vm, result);
    return done;
}
static bool driveSyncIterator(VM *vm, JSGlobalObject *ctx, const JSAsyncFromSyncIterator *iterator, JSValue argument, JSValue *value)
{
    uint16_t mode = (uint16_t)(iterator->syncIteratorAndMode >> JSPromise_flagsShift);
    if (mode != IterationMode_Generic)
        return driveFastSyncIterator(ctx, syncIteratorOf(iterator), mode, value);
    return callSyncIteratorMethodAndExtract(vm, ctx, iterator->nextMethod, syncIteratorOf(iterator), argument, value);
}
static JSValue rejectWithCaughtException(VM *vm, JSPromise *promise)
{
    JSValue error;
    if (VM_catchException(vm, &error))
        JSPromise_reject(vm, promise, error);
    return JSValue_fromCell(promise);
}
JSValue asyncFromSyncIteratorNext(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue argument)
{
    VM *vm = VM_ofCell(iterator);
    JSPromise *promise = newPromise(vm, ctx);
    JSValue value = ValueUndefined, result = owned(vm, promise);
    bool done = driveSyncIterator(vm, ctx, iterator, argument, &value);
    if (hasException(vm))
        return rejectWithCaughtException(vm, promise);
    awaitAndContinue(vm, ctx, iterator, &promise->object, true, value, done);
    return result;
}
static bool isUndefinedOrNull(JSValue v) { return v == ValueUndefined || v == ValueNull; }
JSValue asyncFromSyncIteratorReturn(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue argument)
{
    VM *vm = VM_ofCell(iterator);
    JSPromise *promise = newPromise(vm, ctx);
    JSValue value = ValueUndefined, result = owned(vm, promise), method = getNamed(ctx, JSValue_fromCell(syncIteratorOf(iterator)), ScopeAtom_return);
    if (hasException(vm))
        return rejectWithCaughtException(vm, promise);
    if (isUndefinedOrNull(method)) {
        JSPromise_resolve(ctx, promise, JSValue_fromCell(createIteratorResultObject(ctx, argument == ValueEmpty ? ValueUndefined : argument, true)));
        return result;
    }
    bool done = callSyncIteratorMethodAndExtract(vm, ctx, method, syncIteratorOf(iterator), argument, &value);
    if (hasException(vm))
        return rejectWithCaughtException(vm, promise);
    awaitAndContinue(vm, ctx, iterator, &promise->object, false, value, done);
    return result;
}
/// There is no `throw`: the iterator is closed, and the caller hears of it.
static void closeForMissingThrow(VM *vm, JSGlobalObject *ctx, JSObject *syncIterator)
{
    JSValue method = getNamed(ctx, JSValue_fromCell(syncIterator), ScopeAtom_return);
    if (hasException(vm))
        return;
    if (!isUndefinedOrNull(method)) {
        if (getCallData(method).type == CallData_None) {
            throwTypeErrorWithText(ctx, "Iterator return method is not callable.");
            return;
        }
        JSValue result = JSC_call(ctx, method, JSValue_fromCell(syncIterator), 0, NULL);
        if (result == ValueException)
            return;
        bool isObject = isObjectValue(result);
        Heap_unprotect(vm, result);
        if (!isObject) {
            throwTypeErrorWithText(ctx, "Iterator result interface is not an object.");
            return;
        }
    }
    throwTypeErrorWithText(ctx, "Iterator does not provide a throw method.");
}
JSValue asyncFromSyncIteratorThrow(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue argument)
{
    VM *vm = VM_ofCell(iterator);
    JSPromise *promise = newPromise(vm, ctx);
    JSValue value = ValueUndefined, result = owned(vm, promise), method = getNamed(ctx, JSValue_fromCell(syncIteratorOf(iterator)), ScopeAtom_throw);
    bool done = false;
    if (!hasException(vm) && isUndefinedOrNull(method))
        closeForMissingThrow(vm, ctx, syncIteratorOf(iterator));
    else if (!hasException(vm))
        done = callSyncIteratorMethodAndExtract(vm, ctx, method, syncIteratorOf(iterator), argument, &value);
    if (hasException(vm))
        return rejectWithCaughtException(vm, promise);
    awaitAndContinue(vm, ctx, iterator, &promise->object, true, value, done);
    return result;
}
static void asyncFromSyncIteratorContinueOrDone(VM *vm, JSCell *contextCell, JSValue result, uint8_t status, bool done)
{
    JSAsyncFromSyncIterator *iterator;
    JSObject *target;
    bool closeOnRejection;
    if (contextCell->type == JSSlimPromiseReactionType) {
        JSSlimPromiseReaction *item = (JSSlimPromiseReaction *)(void *)contextCell;
        if (!hasType(item->handlerOrContext, JSAsyncFromSyncIteratorType) || !isObjectValue(item->base.promise))
            return;
        iterator = (JSAsyncFromSyncIterator *)(void *)JSValue_asCell(item->handlerOrContext);
        target = (JSObject *)JSValue_asCell(item->base.promise);
        closeOnRejection = (item->base.next >> JSPromise_flagsShift) != 0;
    } else {
        iterator = (JSAsyncFromSyncIterator *)(void *)contextCell;
        uint64_t packed = __atomic_load_n(&iterator->targetAndCloseOnRejection, __ATOMIC_RELAXED);
        target = (JSObject *)(uintptr_t)(packed & pointerMask);
        closeOnRejection = (packed >> JSPromise_flagsShift) != 0;
        __atomic_store_n(&iterator->targetAndCloseOnRejection, 0, __ATOMIC_RELAXED);
        if (!target)
            return;
    }
    JSGlobalObject *ctx = realmOf(&iterator->object);
    if (status == JSPromise_Rejected) {
        if (!done && closeOnRejection) {
            JSValue self = JSValue_fromCell(syncIteratorOf(iterator)), method = getNamed(ctx, self, ScopeAtom_return), ignored;
            if (!hasException(vm) && getCallData(method).type != CallData_None)
                Heap_unprotect(vm, JSC_call(ctx, method, self, 0, NULL));
            if (hasException(vm) && !VM_catchException(vm, &ignored))
                return;
        }
        if (target->cell.type == JSPromiseType)
            JSPromise_reject(vm, (JSPromise *)(void *)target, result);
        else
            queueStep(vm, ctx, JSPromise_Rejected, result, InternalMicrotask_AsyncGeneratorDriverResume, JSValue_fromCell(target));
    } else if (target->cell.type == JSPromiseType)
        JSPromise_resolve(ctx, (JSPromise *)(void *)target, JSValue_fromCell(createIteratorResultObject(ctx, result, done)));
    else
        settleDriverWithIteratorResult(vm, &iterator->object, result, done, target);
}

static void enqueueAsyncGeneratorDriver(VM *vm, JSObject *generator, JSObject *driver, JSValue value)
{
    int32_t state = JSGenerator_state(generator);
    if (state == JSGenerator_Completed) {
        settleDriverWithIteratorResult(vm, generator, ValueUndefined, true, driver);
        return;
    }
    JSAsyncGenerator_enqueue(vm, generator, value, JSGenerator_NormalMode, driver);
    if (isReady(state))
        asyncGeneratorResume(vm, generator);
}
JSValue asyncIteratorNextWithDriver(JSGlobalObject *ctx, JSObject *iterator, JSObject *driver, JSValue value)
{
    VM *vm = VM_ofCell(iterator);
    bool isGenerator = iterator->cell.type == JSAsyncGeneratorType;
    JSValue given = isGenerator && value == ValueEmpty ? ValueUndefined : value;
    if (WatchpointSet_state(&JSGlobalObject_watchpoints(ctx)->promiseSpeciesWatchpointSet) != IsWatched) {
        JSValue promise = isGenerator ? asyncGeneratorNext(ctx, JSValue_fromCell(iterator), given) : asyncFromSyncIteratorNext(ctx, (JSAsyncFromSyncIterator *)(void *)iterator, given);
        Heap_unprotect(vm, promise);
        return promise;
    }
    if (isGenerator)
        enqueueAsyncGeneratorDriver(vm, iterator, driver, given);
    else {
        JSAsyncFromSyncIterator *i = (JSAsyncFromSyncIterator *)(void *)iterator;
        JSValue step = ValueUndefined, error;
        bool done = driveSyncIterator(vm, ctx, i, given, &step);
        if (!hasException(vm))
            awaitAndContinue(vm, ctx, i, driver, true, step, done);
        else if (VM_catchException(vm, &error))
            queueStep(vm, ctx, JSPromise_Rejected, error, InternalMicrotask_AsyncGeneratorDriverResume, JSValue_fromCell(driver));
    }
    return JSValue_fromCell(VM_fastSentinel(vm, fastAsyncGeneratorSentinel));
}

/// A stop between the request and the place where the function waits leaves a state that names no place; the body would begin anew.
static void runDriverResume(VM *vm, JSObject *driver, JSValue resolution, uint8_t status)
{
    if (JSGenerator_state(driver) <= 0)
        return;
    if (driver->cell.type == JSAsyncFunctionGeneratorType)
        asyncFunctionGeneratorBodyCall(vm, driver, resolution, modeForStatus(status));
    else
        asyncGeneratorBodyCall(vm, driver, resolution, modeForStatus(status));
}
static void runAwaitReturn(VM *vm, JSObject *generator, JSValue result, uint8_t status)
{
    asyncGeneratorCompleteStep(vm, generator, result, status == JSPromise_Rejected, true);
    if (!hasException(vm))
        asyncGeneratorDrainQueue(vm, generator);
}
bool runInternalMicrotaskOfCoroutines(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, const JSValue *a)
{
    if (!JSValue_isCell(a[2]) || a[2] == ValueEmpty)
        return false;
    if (task < InternalMicrotask_AsyncFunctionResume || task > InternalMicrotask_AsyncGeneratorDriverResume)
        return false;
    JSCell *cell = JSValue_asCell(a[2]);
    if (task == InternalMicrotask_AsyncFromSyncIteratorContinue || task == InternalMicrotask_AsyncFromSyncIteratorDone) {
        if (cell->type != JSAsyncFromSyncIteratorType && cell->type != JSSlimPromiseReactionType)
            return false;
    } else if (task == InternalMicrotask_AsyncFunctionResume) {
        if (cell->type != JSAsyncFunctionGeneratorType)
            return false;
    } else if (task == InternalMicrotask_AsyncGeneratorDriverResume) {
        if (cell->type != JSAsyncGeneratorType && cell->type != JSAsyncFunctionGeneratorType)
            return false;
    } else if (cell->type != JSAsyncGeneratorType)
        return false;
    VM *vm = VM_ofCell(JSGlobalObject_promiseStructure(ctx));
    JSValue before = *VM_asyncContext(vm);
    Heap_protect(vm, before);
    *VM_asyncContext(vm) = a[3] == ValueEmpty ? ValueUndefined : a[3];
    if (task == InternalMicrotask_AsyncFunctionResume)
        asyncFunctionGeneratorBodyCall(vm, (JSObject *)cell, a[1], modeForStatus(payload));
    else if (task == InternalMicrotask_AsyncFromSyncIteratorContinue || task == InternalMicrotask_AsyncFromSyncIteratorDone)
        asyncFromSyncIteratorContinueOrDone(vm, cell, a[1], payload, task == InternalMicrotask_AsyncFromSyncIteratorDone);
    else if (task == InternalMicrotask_AsyncGeneratorYieldAwaited && payload == JSPromise_Fulfilled)
        asyncGeneratorYield(vm, (JSObject *)cell, a[1]);
    else if (task == InternalMicrotask_AsyncGeneratorBodyCallReturn && payload == JSPromise_Fulfilled)
        asyncGeneratorBodyCall(vm, (JSObject *)cell, a[1], JSGenerator_ReturnMode);
    else if (task == InternalMicrotask_AsyncGeneratorAwaitReturn)
        runAwaitReturn(vm, (JSObject *)cell, a[1], payload);
    else if (task == InternalMicrotask_AsyncGeneratorDriverResume)
        runDriverResume(vm, (JSObject *)cell, a[1], payload);
    else
        asyncGeneratorBodyCall(vm, (JSObject *)cell, a[1], modeForStatus(payload));
    *VM_asyncContext(vm) = before;
    Heap_unprotect(vm, before);
    return true;
}
