/// Reference-counted implementation of the JavaScriptCore WriteBarrier concept.
/// Use it for value fields visited by an owner's mark function.
///
/// `vm` is the runtime, `owner` the object, or other cell, whose mark function goes through the field. Today only the count does anything; on the new heap the
/// same calls become barriers and protections.
///
/// How the fields of a class are written down, `library/promise.c` being the first:
///   a field          `WriteBarrier promise_result;`
///   at the birth     WriteBarrier_initialize, and Heap_writeBarrierOwner if anything was allocated between the birth of `owner` and the store
///   its first store  later on, when the field is known to hold no cell: WriteBarrier_initialize, then Heap_writeBarrierOwner. It asks nothing of the old value
///   a store          WriteBarrier_set, or WriteBarrier_setOwned if the value is the caller's to give away
///   a move inside    WriteBarrier_move, within one owner; the source has to be written or forgotten
///   a read           WriteBarrier_get; WriteBarrier_values where a call wants `JSValue *`
///   the mark function    WriteBarrier_mark
///   the finalizer        WriteBarrier_destroy
///
#ifndef LOKMA_WRITE_BARRIER_H
#define LOKMA_WRITE_BARRIER_H

static JSValue js_dup(JSValueConst v);

typedef struct WriteBarrier { JSValue value; } WriteBarrier;

static inline JSValue WriteBarrier_get(const WriteBarrier *slot)
{
    return slot->value;
}

/// Borrows one value for a call. For an array of arguments use WriteBarrier_callJob, since each slot is a separate struct.
static inline JSValue *WriteBarrier_values(const WriteBarrier *slot)
{
    _Static_assert(sizeof(WriteBarrier) == sizeof(JSValue), "a row of fields is a row of values");
    return (JSValue *)&slot->value;
}

enum { WriteBarrier_localJobArguments = 8 };

static inline size_t WriteBarrier_jobBytes(int argc)
{
    return (size_t)argc * (sizeof(WriteBarrier) + (argc > WriteBarrier_localJobArguments ? sizeof(JSValue) : 0));
}

static inline JSValue WriteBarrier_callJob(JSContext *ctx, JSJobFunc *func, int argc, WriteBarrier *slots)
{
    JSValue local[WriteBarrier_localJobArguments];
    JSValue *args = argc <= WriteBarrier_localJobArguments ? local : (JSValue *)(void *)(slots + argc);
    for (int i = 0; i < argc; i++)
        args[i] = WriteBarrier_get(&slots[i]);
    return func(ctx, argc, (JSValueConst *)args);
}

static inline void WriteBarrier_initialize(WriteBarrier *slot, JSValueConst v)
{
    slot->value = js_dup(v);
}

static inline void WriteBarrier_setOwned(JSRuntime *vm, WriteBarrier *slot, const void *owner, JSValue v)
{
    JSValue old = slot->value;
    slot->value = v;
    JS_FreeValueRT(vm, old);
}

static inline void WriteBarrier_set(JSRuntime *vm, WriteBarrier *slot, const void *owner, JSValueConst v)
{
    WriteBarrier_setOwned(vm, slot, owner, js_dup(v));
}

static inline void WriteBarrier_clear(JSRuntime *vm, WriteBarrier *slot)
{
    WriteBarrier_setOwned(vm, slot, NULL, JS_UNINITIALIZED);
}

static inline void WriteBarrier_destroy(JSRuntime *vm, WriteBarrier *slot)
{
    JS_FreeValueRT(vm, slot->value);
}

/// What the field holds, for the caller to let go of with JS_FreeValue(). The field is left empty.
static inline JSValue WriteBarrier_take(JSRuntime *vm, WriteBarrier *slot)
{
    JSValue v = slot->value;
    slot->value = JS_UNINITIALIZED;
    return v;
}

/// Within one owner: `to` has what `from` had, and `from` is written again before anything looks at it.
static inline void WriteBarrier_move(WriteBarrier *to, const WriteBarrier *from)
{
    to->value = from->value;
}

static inline void WriteBarrier_mark(JSRuntime *vm, const WriteBarrier *slot, JS_MarkFunc *mark_func)
{
    JS_MarkValue(vm, slot->value, mark_func);
}

/// A field that is about to be read from memory that nobody goes through any more, as the arguments of a job that has left its queue. WriteBarrier_release()
/// ends it and lets go of the value.
static inline void WriteBarrier_protect(JSRuntime *vm, const WriteBarrier *slot)
{
    (void)vm;
    (void)slot;
}

static inline void WriteBarrier_release(JSRuntime *vm, WriteBarrier *slot)
{
    JS_FreeValueRT(vm, slot->value);
}

/// One more owner goes through a field that another one has initialized, as the second resolving function of a promise. Each owner destroys it once.
static inline void WriteBarrier_shared(JSRuntime *vm, const WriteBarrier *slot, const void *owner)
{
    js_dup(slot->value);
}

/// For a value taken out of a shared field: what each further owner had of it.
static inline void WriteBarrier_unshared(JSRuntime *vm, JSValue v)
{
    JS_FreeValueRT(vm, v);
}

/// Heap::writeBarrier(from): `owner` got a value by another way than a store, or a list of fields that it goes through.
static inline void Heap_writeBarrierOwner(JSRuntime *vm, const void *owner)
{
    (void)vm;
    (void)owner;
}

/// The queue of jobs got an entry whose fields were written while it lay somewhere else.
static inline void js_job_queued(JSRuntime *vm, const void *job)
{
    (void)vm;
    (void)job;
}

#endif
