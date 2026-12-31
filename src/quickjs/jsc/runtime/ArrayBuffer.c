/// Memory of buffers: birth, growth, transfer, detaching, and the end of those that no marked cell names. After runtime/ArrayBuffer.cpp, runtime/JSArrayBuffer.cpp,
/// runtime/SimpleTypedArrayController.cpp and heap/GCIncomingRefCounted*.h (BSD, two clauses).
#include "JSArrayBufferView.h"
#include "HeapInternals.h"
#include "JSCell.h"
#include <sys/mman.h>

/// PageCount::pageSize: the memory of a buffer that can change its size is opened and closed in these steps.
enum { bufferPageSize = 64 << 10 };

/// `committed` and `mapped` are 0 for memory that does not lie in a reserved range. `reported` is what the set of the VM counts for it.
typedef struct Record { ArrayBuffer base; size_t committed, mapped, reported; bool needsFiltering; } Record;
typedef struct SharedRecord { SharedArrayBufferContents base; CountingLock lock; size_t committed, mapped; } SharedRecord;

static Record *recordOf(ArrayBuffer *b) { return (Record *)b; }
static size_t toPages(size_t bytes) { return bytes ? (bytes + bufferPageSize - 1) / bufferPageSize * bufferPageSize : bufferPageSize; }
static void freeMalloced(void *opaque, void *data) { (void)opaque, free(data); }

static bool mayTake(VM *vm, size_t bytes)
{
    if (!vm)
        return true;
    size_t since = VM_arrayBuffers(vm)->bytesSinceLastCollection;
    HeapGrowth growth = Heap_mayGrow(vm, bytes + since, AllocationFailureMode_ReturnNull, false);
    if (growth == HeapGrowth_Collected)
        growth = Heap_mayGrow(vm, bytes + VM_arrayBuffers(vm)->bytesSinceLastCollection, AllocationFailureMode_ReturnNull, true);
    return growth == HeapGrowth_Yes;
}
static void reclaim(VM *vm)
{
    if (vm && !Heap_isDeferred(vm))
        Heap_collectNow(vm, CollectionScope_Full);
}
void *ArrayBuffer_tryAllocateMemory(VM *vm, size_t bytes, bool zeroFill)
{
    if (bytes > ArrayBuffer_maximumByteLength || !mayTake(vm, bytes))
        return NULL;
    size_t size = bytes ? bytes : 1;
    void *data = zeroFill ? calloc(1, size) : malloc(size);
    if (!data) {
        reclaim(vm);
        data = zeroFill ? calloc(1, size) : malloc(size);
    }
    return data;
}
static void *tryReserve(VM *vm, size_t committed, size_t mapped)
{
    if (!mayTake(vm, committed))
        return NULL;
    for (int i = 0; i < 2; i++) {
        void *data = mmap(NULL, mapped, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (data != MAP_FAILED) {
            if (!mprotect(data, committed, PROT_READ | PROT_WRITE))
                return data;
            munmap(data, mapped);
        }
        if (!i)
            reclaim(vm);
    }
    return NULL;
}

static ArrayBuffer *newBuffer(void *data, size_t byteLength, ArrayBufferDestructor destructor, void *opaque)
{
    Record *r = calloc(1, sizeof *r);
    if (!r)
        return NULL;
    r->base = (ArrayBuffer){ .refCount = 1, .data = data, .sizeInBytes = byteLength, .maxByteLength = byteLength, .destructor = destructor, .opaque_ = opaque };
    InlineWatchpointSet_init(&r->base.detachingWatchpointSet, IsWatched);
    return &r->base;
}
static void freeContents(ArrayBuffer *b)
{
    Record *r = recordOf(b);
    if (b->shared)
        SharedArrayBufferContents_deref(b->shared);
    else if (r->mapped)
        munmap(b->data, r->mapped);
    else if (b->data && b->destructor)
        b->destructor(b->opaque_, b->data);
    b->shared = NULL;
    b->data = b->opaque_ = NULL;
    b->destructor = NULL;
    b->sizeInBytes = b->maxByteLength = r->committed = r->mapped = 0;
}
static void destroy(ArrayBuffer *b)
{
    freeContents(b);
    if (b->wrapper)
        Weak_clear(b->wrapper);
    InlineWatchpointSet_destroy(&b->detachingWatchpointSet);
    free(b->incomingReferences.cells);
    free(b);
}
void ArrayBuffer_ref(ArrayBuffer *b) { b->refCount++; }
void ArrayBuffer_deref(ArrayBuffer *b)
{
    RELEASE_ASSERT(b->refCount);
    if (!--b->refCount)
        destroy(b);
}

ArrayBuffer *ArrayBuffer_tryCreateFromBytes(void *data, size_t byteLength, ArrayBufferDestructor destructor, void *opaque)
{
    RELEASE_ASSERT(data);
    return byteLength > ArrayBuffer_maximumByteLength ? NULL : newBuffer(data, byteLength, destructor ? destructor : freeMalloced, opaque);
}
ArrayBuffer *ArrayBuffer_tryCreate(VM *vm, size_t byteLength, const size_t *maxByteLength, bool zeroFill)
{
    if (byteLength > ArrayBuffer_maximumByteLength || (maxByteLength && (*maxByteLength < byteLength || *maxByteLength > ArrayBuffer_maximumByteLength)))
        return NULL;
    size_t committed = toPages(byteLength), mapped = maxByteLength ? toPages(*maxByteLength) : 0;
    void *data = maxByteLength ? tryReserve(vm, committed, mapped) : ArrayBuffer_tryAllocateMemory(vm, byteLength, zeroFill);
    if (!data)
        return NULL;
    ArrayBuffer *b = newBuffer(data, byteLength, maxByteLength ? NULL : freeMalloced, NULL);
    if (!b) {
        if (maxByteLength)
            munmap(data, mapped);
        else
            free(data);
        return NULL;
    }
    if (maxByteLength) {
        b->hasMaxByteLength = true;
        b->maxByteLength = *maxByteLength;
        recordOf(b)->committed = committed;
        recordOf(b)->mapped = mapped;
    }
    return b;
}

void SharedArrayBufferContents_ref(SharedArrayBufferContents *s) { atomic_fetch_add_explicit(&s->refCount, 1, memory_order_relaxed); }
void SharedArrayBufferContents_deref(SharedArrayBufferContents *s)
{
    if (atomic_fetch_sub_explicit(&s->refCount, 1, memory_order_acq_rel) != 1)
        return;
    if (((SharedRecord *)s)->mapped)
        munmap(s->data, ((SharedRecord *)s)->mapped);
    else
        s->destructor(s->opaque_, s->data);
    free(s);
}
ArrayBuffer *ArrayBuffer_tryCreateFromShared(SharedArrayBufferContents *s)
{
    ArrayBuffer *b = newBuffer(s->data, atomic_load(&s->sizeInBytes), NULL, NULL);
    if (!b)
        return NULL;
    SharedArrayBufferContents_ref(s);
    b->shared = s;
    b->hasMaxByteLength = s->hasMaxByteLength;
    b->maxByteLength = s->maxByteLength;
    return b;
}
ArrayBuffer *ArrayBuffer_tryCreateShared(VM *vm, size_t byteLength, const size_t *maxByteLength)
{
    ArrayBuffer *own = ArrayBuffer_tryCreate(vm, byteLength, maxByteLength, true);
    SharedRecord *s = own ? calloc(1, sizeof *s) : NULL;
    if (!s) {
        if (own)
            ArrayBuffer_deref(own);
        return NULL;
    }
    s->base = (SharedArrayBufferContents){ .data = own->data, .maxByteLength = own->maxByteLength, .hasMaxByteLength = own->hasMaxByteLength, .destructor = own->destructor, .opaque_ = own->opaque_ };
    atomic_init(&s->base.refCount, 1);
    atomic_init(&s->base.sizeInBytes, byteLength);
    s->committed = recordOf(own)->committed;
    s->mapped = recordOf(own)->mapped;
    own->shared = &s->base;
    own->destructor = NULL;
    recordOf(own)->committed = recordOf(own)->mapped = 0;
    return own;
}

ArrayBuffer *ArrayBuffer_tryCreateSharedFromBytes(void *data, size_t byteLength, const size_t *maxByteLength, ArrayBufferDestructor destructor, void *opaque)
{
    ArrayBuffer *b = ArrayBuffer_tryCreateFromBytes(data, byteLength, NULL, NULL);
    SharedRecord *s = b ? calloc(1, sizeof *s) : NULL;
    if (!s) {
        if (b)
            free(b);
        return NULL;
    }
    const size_t most = maxByteLength ? *maxByteLength : byteLength;
    s->base = (SharedArrayBufferContents){ .data = data, .maxByteLength = most, .hasMaxByteLength = maxByteLength != NULL, .destructor = destructor ? destructor : freeMalloced, .opaque_ = opaque };
    atomic_init(&s->base.refCount, 1);
    atomic_init(&s->base.sizeInBytes, byteLength);
    s->committed = SIZE_MAX;
    b->shared = &s->base;
    b->hasMaxByteLength = s->base.hasMaxByteLength;
    b->maxByteLength = most;
    b->destructor = NULL;
    return b;
}

static bool open(VM *vm, char *data, size_t from, size_t to)
{
    if (!mayTake(vm, to - from))
        return false;
    if (!mprotect(data + from, to - from, PROT_READ | PROT_WRITE))
        return true;
    reclaim(vm);
    return !mprotect(data + from, to - from, PROT_READ | PROT_WRITE);
}
/// What the set counts for a buffer follows its size.
static void updateReported(VM *vm, ArrayBuffer *b)
{
    Record *r = recordOf(b);
    size_t now = ArrayBuffer_byteLength(b), before = r->reported;
    if (!b->incomingReferences.count || now == before)
        return;
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    r->reported = now;
    set->bytes = set->bytes - before + now;
    if (now > before)
        VMArrayBuffers_didAllocate(vm, now - before);
    else
        VMArrayBuffers_didFree(vm, before - now);
}
GrowFailReason ArrayBuffer_resize(VM *vm, ArrayBuffer *b, size_t size)
{
    Record *r = recordOf(b);
    if (!r->mapped || b->shared)
        return GrowFailReason_GrowSharedUnavailable;
    if (size > b->maxByteLength)
        return GrowFailReason_InvalidGrowSize;
    size_t pages = toPages(size), old = b->sizeInBytes;
    if (pages > r->committed && !open(vm, b->data, r->committed, pages))
        return GrowFailReason_OutOfMemory;
    if (pages < r->committed)
        RELEASE_ASSERT(!mprotect((char *)b->data + pages, r->committed - pages, PROT_NONE));
    r->committed = pages;
    if (size > old)
        memset((char *)b->data + old, 0, size - old);
    b->sizeInBytes = size;
    updateReported(vm, b);
    return GrowFailReason_None;
}
GrowFailReason ArrayBuffer_grow(VM *vm, ArrayBuffer *b, size_t size)
{
    SharedRecord *s = (SharedRecord *)b->shared;
    if (!s || !s->base.hasMaxByteLength)
        return GrowFailReason_GrowSharedUnavailable;
    GrowFailReason reason = GrowFailReason_None;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt)
            reclaim(vm);
        reason = GrowFailReason_None;
        CountingLock_lock(&s->lock);
        size_t old = atomic_load(&s->base.sizeInBytes), pages = toPages(size);
        if (size < old || size > s->base.maxByteLength)
            reason = GrowFailReason_InvalidGrowSize;
        else if (pages > s->committed && mprotect((char *)s->base.data + s->committed, pages - s->committed, PROT_READ | PROT_WRITE))
            reason = GrowFailReason_OutOfMemory;
        else {
            if (pages > s->committed)
                s->committed = pages;
            memset((char *)s->base.data + old, 0, size - old);
            atomic_store(&s->base.sizeInBytes, size);
        }
        CountingLock_unlock(&s->lock);
        if (reason != GrowFailReason_OutOfMemory)
            break;
    }
    if (reason == GrowFailReason_None)
        updateReported(vm, b);
    return reason;
}

static void notifyDetaching(VM *vm, ArrayBuffer *b)
{
    for (uint32_t i = b->incomingReferences.count; i--;) {
        JSCell *cell = b->incomingReferences.cells[i];
        if (isTypedView(cell->type))
            JSArrayBufferView_detachFromArrayBuffer(vm, (JSArrayBufferView *)(void *)cell);
    }
    InlineWatchpointSet_fireAll(vm, &b->detachingWatchpointSet, &(FireDetail){ .what = "Array buffer was detached" });
}
void ArrayBuffer_notifyDetaching(VM *vm, ArrayBuffer *b) { notifyDetaching(vm, b); }
void ArrayBuffer_detach(VM *vm, ArrayBuffer *b)
{
    if (ArrayBuffer_isDetached(b))
        return;
    RELEASE_ASSERT(!b->shared);
    freeContents(b);
    updateReported(vm, b);
    notifyDetaching(vm, b);
}
ArrayBuffer *ArrayBuffer_tryTransfer(VM *vm, ArrayBuffer *b, size_t size, bool preservesResizability)
{
    RELEASE_ASSERT(!b->shared && b->data);
    Record *r = recordOf(b);
    const bool staysResizable = preservesResizability && b->hasMaxByteLength, moves = ArrayBuffer_isDetachable(b) && (r->mapped ? staysResizable : size == b->sizeInBytes);
    if (size > (staysResizable ? b->maxByteLength : ArrayBuffer_maximumByteLength))
        return NULL;
    ArrayBuffer_ref(b);
    ArrayBuffer *result;
    if (moves) {
        result = newBuffer(b->data, b->sizeInBytes, b->destructor, b->opaque_);
        if (result && size > b->sizeInBytes && ArrayBuffer_resize(vm, b, size) != GrowFailReason_None) {
            free(result);
            result = NULL;
        }
        if (result) {
            Record *to = recordOf(result);
            result->sizeInBytes = b->sizeInBytes;
            result->hasMaxByteLength = b->hasMaxByteLength;
            result->maxByteLength = b->maxByteLength;
            to->committed = r->committed;
            to->mapped = r->mapped;
            b->data = b->opaque_ = NULL;
            b->destructor = NULL;
            b->sizeInBytes = b->maxByteLength = r->committed = r->mapped = 0;
            if (size < result->sizeInBytes)
                RELEASE_ASSERT(ArrayBuffer_resize(vm, result, size) == GrowFailReason_None);
            updateReported(vm, b);
            notifyDetaching(vm, b);
        }
    } else {
        result = ArrayBuffer_tryCreate(vm, size, staysResizable ? &b->maxByteLength : NULL, true);
        if (result) {
            memcpy(result->data, b->data, size < b->sizeInBytes ? size : b->sizeInBytes);
            if (ArrayBuffer_isDetachable(b))
                ArrayBuffer_detach(vm, b);
        }
    }
    ArrayBuffer_deref(b);
    return result;
}
void ArrayBuffer_refreshAfterWasmMemoryGrow(ArrayBuffer *b, void *data, size_t size)
{
    RELEASE_ASSERT(b->isWasmMemory && !b->shared);
    const bool moved = b->data != data;
    b->data = data;
    b->sizeInBytes = size;
    for (uint32_t i = moved ? b->incomingReferences.count : 0; i--;) {
        JSArrayBufferView *view = (JSArrayBufferView *)(void *)b->incomingReferences.cells[i];
        if (isTypedView(view->object.cell.type) && view->vector)
            __atomic_store_n(&view->vector, (char *)data + view->byteOffset, __ATOMIC_RELAXED);
    }
}

/// Lists of the set and of a buffer grow without a script that could be told; JavaScriptCore ends the process there too.
static void *grown(void *list, uint32_t *capacity, uint32_t needed, size_t size)
{
    if (needed <= *capacity)
        return list;
    *capacity = needed < 3 ? 2 : needed * 2;
    list = realloc(list, *capacity * size);
    RELEASE_ASSERT(list);
    return list;
}
void ArrayBuffer_addReference(VM *vm, ArrayBuffer *b, JSCell *cell)
{
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    Record *r = recordOf(b);
    const bool isFirst = !b->incomingReferences.count;
    b->incomingReferences.cells = grown(b->incomingReferences.cells, &b->incomingReferences.capacity, b->incomingReferences.count + 1, sizeof(JSCell *));
    b->incomingReferences.cells[b->incomingReferences.count++] = cell;
    if (!isFirst) {
        if (!r->needsFiltering) {
            r->needsFiltering = true;
            set->markedWithNewReferences = grown(set->markedWithNewReferences, &set->newReferenceCapacity, set->newReferenceCount + 1, sizeof b);
            set->markedWithNewReferences[set->newReferenceCount++] = b;
        }
        return;
    }
    ArrayBuffer_ref(b);
    r->needsFiltering = true;
    r->reported = ArrayBuffer_byteLength(b);
    set->vector = grown(set->vector, &set->capacity, set->count + 1, sizeof b);
    set->vector[set->count++] = b;
    set->bytes += r->reported;
    VMArrayBuffers_didAllocate(vm, r->reported);
    ensureStillAlive(cell);
}
void VMArrayBuffers_didAllocate(VM *vm, size_t bytes)
{
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    Heap *h = VM_heap(vm);
    set->liveBytes += bytes;
    set->bytesSinceLastCollection += bytes;
    Heap_reportExtraMemoryAllocated(vm, NULL, bytes);
    if (set->bytesSinceLastCollection <= minimumBytesOfBufferStep || set->bytesSinceLastCollection <= set->liveBytesAfterLastCollection / divisorOfBufferStep)
        return;
    if (h->bytesAllocatedThisCycle <= h->maxEdenSize)
        h->bytesAllocatedThisCycle = h->maxEdenSize + 1;
    Heap_collectIfNecessaryOrDefer(vm);
}
void VMArrayBuffers_didFree(VM *vm, size_t bytes)
{
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    RELEASE_ASSERT(set->liveBytes >= bytes);
    set->liveBytes -= bytes;
}

/// Whether no marked cell names it any more; then the count of the cells has ended.
static bool filter(VM *vm, ArrayBuffer *b, bool all)
{
    Record *r = recordOf(b);
    uint32_t kept = 0;
    r->needsFiltering = false;
    for (uint32_t i = 0; i < b->incomingReferences.count; i++)
        if (!all && Heap_isMarked(b->incomingReferences.cells[i]))
            b->incomingReferences.cells[kept++] = b->incomingReferences.cells[i];
    b->incomingReferences.count = kept;
    if (kept)
        return false;
    VMArrayBuffers_didFree(vm, r->reported);
    r->reported = 0;
    ArrayBuffer_deref(b);
    return true;
}
static void sweep(VM *vm, CollectionScope scope)
{
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    Heap *h = VM_heap(vm);
    const bool isFull = scope == CollectionScope_Full;
    uint32_t kept = 0;
    size_t surviving = 0;
    if (!isFull) {
        kept = set->oldCount;
        for (uint32_t i = 0; i < set->newReferenceCount; i++)
            RELEASE_ASSERT(!filter(vm, set->markedWithNewReferences[i], false));
    }
    set->newReferenceCount = 0;
    for (uint32_t i = kept; i < set->count; i++) {
        ArrayBuffer *b = set->vector[i];
        if (filter(vm, b, false))
            continue;
        surviving += recordOf(b)->reported;
        set->vector[kept++] = b;
    }
    set->count = set->oldCount = kept;
    if (isFull) {
        set->bytes = surviving;
        set->bytesInHeapSize = 0;
    }
    h->extraMemorySize += set->bytes - set->bytesInHeapSize;
    set->bytesInHeapSize = set->bytes;
    set->bytesSinceLastCollection = 0;
    set->liveBytesAfterLastCollection = set->liveBytes;
}
void VMArrayBuffers_initialize(VM *vm)
{
    *VM_arrayBuffers(vm) = (ArrayBufferSet){ 0 };
    Heap_registerEndOfCollectionPass(End_sweepArrayBuffers, sweep);
}
void VMArrayBuffers_end(VM *vm)
{
    ArrayBufferSet *set = VM_arrayBuffers(vm);
    while (set->count)
        filter(vm, set->vector[--set->count], true);
    set->oldCount = set->newReferenceCount = 0;
    free(set->vector);
    free(set->markedWithNewReferences);
    set->vector = set->markedWithNewReferences = NULL;
    set->capacity = set->newReferenceCapacity = 0;
}

static bool isWrapperReachable(JSCell *cell, void *context, SlotVisitor *v) { return (void)context, SlotVisitor_containsOpaqueRoot(v, ((JSArrayBuffer *)(void *)cell)->impl); }
static const WeakHandleOwner ownerOfWrapper = { .isReachableFromOpaqueRoots = isWrapperReachable };
JSArrayBuffer *JSArrayBuffer_create(VM *vm, Structure *s, ArrayBuffer *b)
{
    RELEASE_ASSERT(!Weak_get(b->wrapper));
    JSArrayBuffer *o = Heap_allocate(vm, sizeof *o, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    *o = (JSArrayBuffer){ .impl = b };
    JSCell_initialize(&o->object.cell, s);
    if (b->wrapper)
        Weak_clear(b->wrapper);
    b->wrapper = Weak_new(s->realm, &o->object.cell, &ownerOfWrapper, NULL);
    ArrayBuffer_addReference(vm, b, &o->object.cell);
    return JSCell_finishCreation(vm, o);
}
JSArrayBuffer *ArrayBuffer_toJS(JSGlobalObject *ctx, ArrayBuffer *b)
{
    JSCell *known = Weak_get(b->wrapper);
    if (known)
        return (JSArrayBuffer *)(void *)known;
    GlobalTypedArrays *g = JSGlobalObject_typedArrays(ctx);
    Structure *s = ArrayBuffer_isShared(b) ? g->sharedArrayBufferStructure : g->arrayBufferStructure;
    return JSArrayBuffer_create(MarkedBlock_blockFor(s)->vm, s, b);
}
void JSArrayBuffer_visitChildren(JSCell *cell, SlotVisitor *v) { JSObject_visitChildren(cell, v); }
