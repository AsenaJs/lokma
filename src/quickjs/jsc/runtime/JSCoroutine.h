/// How the bodies of generators, `async` functions and async generators go on and stop. After builtins/GeneratorPrototype.js, runtime/JSMicrotask.cpp, JSAsyncGeneratorInlines.h,
/// AsyncGeneratorPrototype.cpp and AsyncFromSyncIteratorPrototype.cpp of JavaScriptCore in Bun's version (two-clause BSD), without what Bun's compiler ahead of time adds there.
///
/// A body is a function of a script that performGeneratorification() has worked on: it is called with the generator, the place to go on at, a value and a mode, and gives back what it waits for or
/// its result. The state of the generator says which: a number above 0 is a place, Executing means that it came to its end.
#ifndef LOKMA_JS_COROUTINE_H
#define LOKMA_JS_COROUTINE_H
#include "JSGenerator.h"
#include "JSPromise.h"

/// next, return and throw of a generator. `mode`: JSGenerator_NormalMode and so on. ValueException: it threw; else the result is protected and `*done` says whether the generator has ended.
JSValue JSGenerator_resume(JSGlobalObject *ctx, JSValue thisValue, JSValue value, int32_t mode, bool *done);

/// asyncFunctionDrive, for the function around the body: the first run has stopped at an `await` of `value`.
void asyncFunctionDrive(JSGlobalObject *ctx, JSObject *generator, JSValue value);

/// The three of AsyncGenerator.prototype. They always give a promise, protected, also for a `this` that is no async generator.
JSValue asyncGeneratorNext(JSGlobalObject *ctx, JSValue thisValue, JSValue value), asyncGeneratorReturn(JSGlobalObject *ctx, JSValue thisValue, JSValue value);
JSValue asyncGeneratorThrow(JSGlobalObject *ctx, JSValue thisValue, JSValue exception);
/// The queue: the first request in the generator itself, the others in a ring behind its last one. `target` is the promise of a request, or the function of a `for await` that waits.
void JSAsyncGenerator_enqueue(VM *vm, JSObject *generator, JSValue value, int32_t mode, JSObject *target);
JSObject *JSAsyncGenerator_dequeue(VM *vm, JSObject *generator);

/// op_async_iterator_next: `iterator` is an async generator or a JSAsyncFromSyncIterator, `driver` the generator object of the function that waits. fastAsyncGeneratorSentinel: the request is on its
/// way and the driver goes on by itself. Else a promise, not protected. `value`: ValueEmpty is none.
JSValue asyncIteratorNextWithDriver(JSGlobalObject *ctx, JSObject *iterator, JSObject *driver, JSValue value);
/// The three of the iterator that makes a synchronous one asynchronous. Protected promises. `value`: ValueEmpty is none.
JSValue asyncFromSyncIteratorNext(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue value), asyncFromSyncIteratorReturn(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue value);
JSValue asyncFromSyncIteratorThrow(JSGlobalObject *ctx, JSAsyncFromSyncIterator *iterator, JSValue value);

/// { value, done } with the structure of an iterator's result in this realm. Not protected.
JSObject *createIteratorResultObject(JSGlobalObject *ctx, JSValue value, bool done);

/// The steps of the queue of jobs that belong to this file. False: the step is another's.
bool runInternalMicrotaskOfCoroutines(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, const JSValue *arguments);

/// Asked of others. The interpreter (Births.c).
JSObject *constructEmptyObject(JSGlobalObject *ctx, JSObject *prototype);
/// The driver: the names `value`, `done`, `return` and `throw` are those of quickjs-atom.h.
JSValue *VM_asyncContext(VM *vm);
#endif
