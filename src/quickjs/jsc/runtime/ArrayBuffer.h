/// The memory of ArrayBuffer and SharedArrayBuffer, counted and outside of the heap, and what the collector knows of it. After runtime/ArrayBuffer.h and .cpp, heap/GCIncomingRefCounted*.h and
/// runtime/SimpleTypedArrayController.cpp (BSD, two clauses). The struct is in borders/layout.h.
///
/// Who keeps a buffer: the views and the JSArrayBuffer that name it, all together with one count, which ends when a marking has found none of them; and whoever counts by itself with ArrayBuffer_ref().
/// Who keeps the JSArrayBuffer: a script, or any marked view of the same buffer (an opaque root), so `view.buffer` is the same object as long as somebody could tell.
/// The memory of a buffer that can change its size lies in a reserved range of addresses and never moves. A resize touches no view: those whose raw fields do not count ask the buffer each time.
#ifndef LOKMA_ARRAY_BUFFER_H
#define LOKMA_ARRAY_BUFFER_H
#include "layout.h"
#include "watch.h"

/// As in today's Lokma. No index from 2^31 on is one of an element while this holds.
#define ArrayBuffer_maximumByteLength ((size_t)INT32_MAX)
static inline bool isTypedView(uint8_t type) { return type >= FirstTypedArrayType && type <= LastTypedArrayType; }
typedef void (*ArrayBufferDestructor)(void *opaque_, void *data);

/// GCIncomingRefCountedSet, a part of the VM behind VM_arrayBuffers(); all zero at first. `bytes` is JavaScriptCore's number: an eden collection adds what was born and leaves what has died to
/// the next full one. `liveBytes` is exact and counts the memory of large views too; the step of its own needs it.
typedef struct ArrayBufferSet {
    ArrayBuffer **vector, **markedWithNewReferences;
    uint32_t count, capacity, oldCount, newReferenceCount, newReferenceCapacity;
    size_t bytes, bytesInHeapSize, liveBytes, liveBytesAfterLastCollection, bytesSinceLastCollection;
} ArrayBufferSet;
ArrayBufferSet *VM_arrayBuffers(VM *vm);
/// Once for each runtime, before the first birth; and behind the last script, before Heap_destroy(): every buffer that only cells name goes.
void VMArrayBuffers_initialize(VM *vm), VMArrayBuffers_end(VM *vm);
/// Buffers have a step of their own (our own description): a collection when what was born since the last one is more than 8 MB and more than a quarter of what was left then. To be told of every birth
/// of native memory of a view or a buffer, when its cell is whole.
enum { minimumBytesOfBufferStep = 8 << 20, divisorOfBufferStep = 4 };
void VMArrayBuffers_didAllocate(VM *vm, size_t bytes), VMArrayBuffers_didFree(VM *vm, size_t bytes);

/// Memory for elements, never of 0 bytes. NULL: over the limit of the runtime or refused by the system, also behind a full collection. May collect.
void *ArrayBuffer_tryAllocateMemory(VM *vm, size_t bytes, bool zeroFill);

/// All births give one count to the caller, who ends it when a cell names the buffer. NULL: too large, or no memory. `maxByteLength` NULL: of one size for good.
ArrayBuffer *ArrayBuffer_tryCreate(VM *vm, size_t byteLength, const size_t *maxByteLength, bool zeroFill);
ArrayBuffer *ArrayBuffer_tryCreateShared(VM *vm, size_t byteLength, const size_t *maxByteLength);
/// Shared memory of a host, which has room for `maxByteLength` from the start and zeros behind `byteLength`. NULL as in tryCreateFromBytes().
ArrayBuffer *ArrayBuffer_tryCreateSharedFromBytes(void *data, size_t byteLength, const size_t *maxByteLength, ArrayBufferDestructor destructor, void *opaque_);
/// Memory of somebody else, or of ArrayBuffer_tryAllocateMemory() with `destructor` NULL. NULL if there is no room for the struct; then the memory is still the caller's.
ArrayBuffer *ArrayBuffer_tryCreateFromBytes(void *data, size_t byteLength, ArrayBufferDestructor destructor, void *opaque_);
/// A buffer of this runtime over memory that another one shares. Takes a count of its own.
ArrayBuffer *ArrayBuffer_tryCreateFromShared(SharedArrayBufferContents *shared);
void SharedArrayBufferContents_ref(SharedArrayBufferContents *shared), SharedArrayBufferContents_deref(SharedArrayBufferContents *shared);
void ArrayBuffer_ref(ArrayBuffer *b), ArrayBuffer_deref(ArrayBuffer *b);

static inline size_t ArrayBuffer_byteLength(const ArrayBuffer *b) { return b->shared ? atomic_load_explicit(&b->shared->sizeInBytes, memory_order_seq_cst) : b->sizeInBytes; }
static inline bool ArrayBuffer_isDetached(const ArrayBuffer *b) { return !b->data; }
static inline bool ArrayBuffer_isShared(const ArrayBuffer *b) { return b->shared; }
static inline bool ArrayBuffer_isGrowableShared(const ArrayBuffer *b) { return b->shared && b->hasMaxByteLength; }
static inline bool ArrayBuffer_isResizableOrGrowableShared(const ArrayBuffer *b) { return b->hasMaxByteLength; }
static inline bool ArrayBuffer_isDetachable(const ArrayBuffer *b) { return !b->pinCount && !b->shared && !b->isWasmMemory; }

typedef enum GrowFailReason { GrowFailReason_None, GrowFailReason_InvalidGrowSize, GrowFailReason_GrowSharedUnavailable, GrowFailReason_OutOfMemory } GrowFailReason;
/// ArrayBuffer.prototype.resize and SharedArrayBuffer.prototype.grow. After a failure nothing has changed. May collect.
GrowFailReason ArrayBuffer_resize(VM *vm, ArrayBuffer *b, size_t newByteLength), ArrayBuffer_grow(VM *vm, ArrayBuffer *b, size_t newByteLength);
/// ArrayBufferCopyAndDetach: a new buffer with the contents, the old one detached; one that is pinned is copied. NULL: no memory, and the old one is as it was. Not for shared ones.
ArrayBuffer *ArrayBuffer_tryTransfer(VM *vm, ArrayBuffer *b, size_t newByteLength, bool preservesResizability);
void ArrayBuffer_detach(VM *vm, ArrayBuffer *b);
/// The memory of a WebAssembly.Memory has moved or grown while its buffer stays: ArrayBuffer::refreshAfterWasmMemoryGrow.
void ArrayBuffer_refreshAfterWasmMemoryGrow(ArrayBuffer *b, void *newData, size_t newByteLength);

/// Heap::addReference: `cell` names `b` from now on. The cell is whole. May collect.
void ArrayBuffer_addReference(VM *vm, ArrayBuffer *b, JSCell *cell);

/// The object of a script. `impl` stands from the birth on.
typedef struct JSArrayBuffer { JSObject object; ArrayBuffer *impl; } JSArrayBuffer;
/// SimpleTypedArrayController::toJS: the one object of a buffer, made if there is none. NULL never comes back. May collect.
JSArrayBuffer *ArrayBuffer_toJS(JSGlobalObject *ctx, ArrayBuffer *b);
/// The first object of a buffer with a structure of its own, for `new` with another prototype.
JSArrayBuffer *JSArrayBuffer_create(VM *vm, Structure *structure, ArrayBuffer *b);
/// The objects's.
void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void JSArrayBuffer_visitChildren(JSCell *cell, SlotVisitor *v);
#endif
