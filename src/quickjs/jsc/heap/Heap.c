/// The heap of a runtime but for its collections: roots, the barrier, deferral, the limit of the next collection, the steps of the sweeper. Written from our own description; the sweeper after
/// heap/IncrementalSweeper.cpp (BSD), copying after heap/GCMemoryOperations.h (BSD).
#include "HeapInternals.h"
#include <string.h>
#include <time.h>

static size_t heapSaturatingAdd(size_t left, size_t right)
{
    size_t sum;
    return __builtin_add_overflow(left, right, &sum) ? SIZE_MAX : sum;
}
enum { minExtraMemory = 256, sweepTimeSliceInMilliseconds = 10 };
#define sweepTimeMultiplier 10

static uint32_t hashAddress(uintptr_t key, uint32_t capacity) { return (uint32_t)((uint64_t)key * UINT64_C(0x9e3779b97f4a7c15) >> 32) & (capacity - 1); }
struct AddressEntry *AddressMap_find(const AddressMap *m, uintptr_t key)
{
    if (!m->capacity)
        return NULL;
    for (uint32_t i = hashAddress(key, m->capacity); m->table[i].key; i = (i + 1) & (m->capacity - 1))
        if (m->table[i].key == key)
            return &m->table[i];
    return NULL;
}
struct AddressEntry *AddressMap_add(AddressMap *m, uintptr_t key)
{
    struct AddressEntry *entry = AddressMap_find(m, key);
    if (entry)
        return entry;
    if ((m->size + 1) * 2 > m->capacity) {
        AddressMap old = *m;
        m->capacity = old.capacity ? old.capacity * 2 : 16;
        m->table = calloc(m->capacity, sizeof *m->table);
        if (!m->table)
            crashBecauseMemoryIsExhausted("a table of addresses");
        for (uint32_t i = 0; i < old.capacity; i++) {
            if (!old.table[i].key)
                continue;
            uint32_t at = hashAddress(old.table[i].key, m->capacity);
            while (m->table[at].key)
                at = (at + 1) & (m->capacity - 1);
            m->table[at] = old.table[i];
        }
        free(old.table);
    }
    uint32_t at = hashAddress(key, m->capacity);
    while (m->table[at].key)
        at = (at + 1) & (m->capacity - 1);
    m->size++;
    m->table[at] = (struct AddressEntry){ key, 0 };
    return &m->table[at];
}
void AddressMap_remove(AddressMap *m, struct AddressEntry *entry)
{
    uint32_t mask = m->capacity - 1, hole = (uint32_t)(entry - m->table);
    for (uint32_t i = (hole + 1) & mask; m->table[i].key; i = (i + 1) & mask) {
        uint32_t home = hashAddress(m->table[i].key, m->capacity);
        if (((i - home) & mask) < ((i - hole) & mask))
            continue;
        m->table[hole] = m->table[i];
        hole = i;
    }
    m->table[hole].key = 0;
    m->size--;
}
void AddressMap_clear(AddressMap *m)
{
    free(m->table);
    *m = (AddressMap){ 0 };
}

MarkedSpace *Heap_objectSpace(VM *vm) { return &VM_heap(vm)->objectSpace; }
__attribute__((weak)) HeapBarrierState *Heap_barrierState(VM *vm) { return &VM_heap(vm)->barrier; }

__attribute__((weak)) void *StructureMemoryManager_tryMallocStructureBlock(void);
__attribute__((weak)) void StructureMemoryManager_freeStructureBlock(void *block);
static void *tryAllocateStructureBlock(AlignedMemoryAllocator *a, void **owner)
{
    (void)a, (void)owner;
    return StructureMemoryManager_tryMallocStructureBlock();
}
static void freeStructureBlock(AlignedMemoryAllocator *a, char *block, void *owner)
{
    (void)a, (void)owner;
    StructureMemoryManager_freeStructureBlock(block);
}
/// Not by the class of the cell: the structure of all structures may be swept already.
__attribute__((weak)) void Structure_destroy(VM *vm, JSCell *cell);
static void destroyStructure(VM *vm, JSCell *cell)
{
    RELEASE_ASSERT(Structure_destroy);
    Structure_destroy(vm, cell);
}
enum { structureSizes = 2 };
static const uint8_t sizeOfStructures[structureSizes] = { 112, 128 };

Heap *Heap_create(VM *vm, HeapType type)
{
    Heap *h = calloc(1, sizeof *h);
    if (!h)
        crashBecauseMemoryIsExhausted("the heap");
    h->vm = vm;
    MarkedSpace_initialize(&h->objectSpace, vm);
    if (StructureMemoryManager_tryMallocStructureBlock) {
        AlignedMemoryAllocator_initialize(&h->structureAllocator);
        h->structureAllocator.tryAllocateBlock = tryAllocateStructureBlock;
        h->structureAllocator.freeBlock = freeStructureBlock;
        h->structureType = (HeapCellType){ .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .destroy = destroyStructure, .isSweptLast = true };
        for (uint32_t i = 0; i < structureSizes; i++)
            IsoSubspace_initialize(&h->structureSpaces[i], &h->objectSpace, "structure", &h->structureType, sizeOfStructures[i], &h->structureAllocator);
    }
    h->visitor.heap = h;
    h->visitor.opaqueRoots = &h->opaqueRoots;
    h->conservativeRoots.space = &h->objectSpace;
    h->stackOrigin = endOfThreadStack;
    h->barrier = (HeapBarrierState){ blackThreshold, false };
    h->minBytesPerCycle = type == HeapType_Large ? 32 << 20 : type == HeapType_Medium ? 4 << 20 : 1 << 20;
    h->maxHeapSize = h->maxEdenSize = h->minBytesPerCycle;
    Heap_addEngineConstraints(h);
    return h;
}
void Heap_destroy(Heap *h)
{
    RELEASE_ASSERT(!h->isCollecting && !h->deferralDepth);
    h->isShuttingDown = true;
    MarkedSpace_lastChanceToFinalize(&h->objectSpace);
    MarkedSpace_freeMemory(&h->objectSpace);
    for (WeakBlock *b = h->detachedWeakBlocks, *next; b; b = next) {
        next = b->next;
        free(b);
    }
    for (ScratchEntry *e = h->scratchBuffers, *next; e; e = next) {
        next = e->next;
        free(e);
    }
    StrongSet_destroy(&h->strongSet);
    AddressMap_clear(&h->protectedValues);
    MarkingConstraintSet_destroy(&h->constraints);
    MarkStack_clear(&h->mutatorMarkStack);
    MarkStack_clear(&h->visitor.collectorStack);
    MarkStack_clear(&h->visitor.mutatorStack);
    ParallelMarkers_destroy(h);
    ConcurrentPtrHashSet_clear(&h->opaqueRoots);
    free(h->conservativeRoots.roots);
    free(h);
}

void *Heap_allocateStructure(VM *vm, size_t size)
{
    Heap *h = VM_heap(vm);
    RELEASE_ASSERT(size <= sizeOfStructures[1] && h->structureSpaces[0].directory);
    IsoSubspace *s = &h->structureSpaces[size > sizeOfStructures[0]];
    return LocalAllocator_allocate(vm, &s->localAllocator, s->directory->cellSize, AllocationFailureMode_Assert);
}
typedef struct StructureFunctor { VM *vm; void (*functor)(VM *vm, Structure *s); } StructureFunctor;
static bool callStructureFunctor(void *opaque, void *cell, uint8_t kind)
{
    (void)kind;
    ((StructureFunctor *)opaque)->functor(((StructureFunctor *)opaque)->vm, cell);
    return false;
}
void Heap_forEachMarkedStructure(VM *vm, void (*functor)(VM *vm, Structure *s))
{
    for (uint32_t i = 0; i < structureSizes && VM_heap(vm)->structureSpaces[i].directory; i++)
        Subspace_forEachMarkedCell(&VM_heap(vm)->structureSpaces[i].base, callStructureFunctor, &(StructureFunctor){ vm, functor });
}

void Heap_protectCell(VM *vm, JSCell *cell)
{
    struct AddressEntry *entry = AddressMap_add(&VM_heap(vm)->protectedValues, (uintptr_t)cell);
    RELEASE_ASSERT(entry->count != UINT32_MAX);
    entry->count++;
}
void Heap_unprotectCell(VM *vm, JSCell *cell)
{
    AddressMap *m = &VM_heap(vm)->protectedValues;
    struct AddressEntry *entry = AddressMap_find(m, (uintptr_t)cell);
    ASSERT(entry);
    if (entry && !--entry->count)
        AddressMap_remove(m, entry);
}
void MarkedVector_append(VM *vm, MarkedVector *list, JSValue value)
{
    if (!list->registeredWith) {
        MarkedVector **head = &VM_heap(vm)->markListSet;
        list->registeredWith = vm;
        list->buffer = list->inlineBuffer;
        list->capacity = 8;
        list->size = 0;
        list->next = *head;
        list->prev = head;
        if (*head)
            (*head)->prev = &list->next;
        *head = list;
    }
    if (list->size == list->capacity) {
        if (list->capacity > UINT32_MAX / 2 || (size_t)list->capacity * 2 > SIZE_MAX / sizeof *list->buffer)
            crashBecauseMemoryIsExhausted("a list of values");
        bool wasInline = list->buffer == list->inlineBuffer;
        EncodedJSValue *buffer = realloc(wasInline ? NULL : list->buffer, (size_t)list->capacity * 2 * sizeof *buffer);
        if (!buffer)
            crashBecauseMemoryIsExhausted("a list of values");
        if (wasInline)
            memcpy(buffer, list->inlineBuffer, sizeof list->inlineBuffer);
        list->buffer = buffer;
        list->capacity *= 2;
    }
    list->buffer[list->size++] = value;
}
void MarkedVector_end(MarkedVector *list)
{
    if (!list->registeredWith)
        return;
    *list->prev = list->next;
    if (list->next)
        list->next->prev = list->prev;
    if (list->buffer != list->inlineBuffer)
        free(list->buffer);
    list->registeredWith = NULL;
    list->size = 0;
}
void Heap_visitSmallRoots(Heap *h, SlotVisitor *v)
{
    for (uint32_t i = 0; i < h->protectedValues.capacity; i++)
        SlotVisitor_appendCell(v, (void *)h->protectedValues.table[i].key);
    for (MarkedVector *list = h->markListSet; list; list = list->next)
        for (uint32_t i = 0; i < list->size; i++)
            SlotVisitor_append(v, list->buffer[i]);
}
/// VM::scratchBufferForSize: the last one is the largest, and each new one is twice as large as asked, so there are few.
ScratchBuffer *VM_scratchBufferForSize(VM *vm, size_t bytes)
{
    Heap *h = VM_heap(vm);
    if (!bytes)
        return NULL;
    Lock_lock(&h->scratchBufferLock);
    if (!h->scratchBuffers || h->scratchBuffers->bytes < bytes) {
        if (bytes > (SIZE_MAX - sizeof(ScratchEntry)) / 2)
            crashBecauseMemoryIsExhausted("a scratch buffer");
        ScratchEntry *e = calloc(1, sizeof *e + bytes * 2);
        if (!e)
            crashBecauseMemoryIsExhausted("a scratch buffer");
        e->bytes = bytes * 2;
        e->next = h->scratchBuffers;
        h->scratchBuffers = e;
    }
    ScratchBuffer *result = &h->scratchBuffers->buffer;
    Lock_unlock(&h->scratchBufferLock);
    return result;
}
const void *Heap_setStackOrigin(VM *vm, const void *origin)
{
    const void *old = VM_heap(vm)->stackOrigin;
    VM_heap(vm)->stackOrigin = origin;
    return old;
}
void Heap_registerWeakGCHashTable(VM *vm, WeakGCHashTable *table)
{
    WeakGCHashTable **head = &VM_heap(vm)->weakGCHashTables;
    table->next = *head;
    table->prev = head;
    if (*head)
        (*head)->prev = &table->next;
    *head = table;
}
void Heap_unregisterWeakGCHashTable(VM *vm, WeakGCHashTable *table)
{
    (void)vm;
    *table->prev = table->next;
    if (table->next)
        table->next->prev = table->prev;
    table->next = NULL;
    table->prev = NULL;
}
void Heap_addMarkingConstraint(VM *vm, const MarkingConstraint *constraint)
{
    RELEASE_ASSERT(!VM_heap(vm)->isCollecting);
    MarkingConstraintSet_add(&VM_heap(vm)->constraints, constraint);
}
void Heap_addOutputConstraintSpace(Heap *h, Subspace *space)
{
    RELEASE_ASSERT(h->outputConstraintSpaceCount < sizeof h->outputConstraintSpaces / sizeof *h->outputConstraintSpaces);
    h->outputConstraintSpaces[h->outputConstraintSpaceCount++] = space;
}

/// Black cells come here, and while marking runs beside the program white and grey ones too. Then the fence orders the store in front of the question, and only a black one goes on. A white one that
/// was seen as black for a moment is not marked yet: whoever marks it will read the new value.
void Heap_writeBarrierSlowPath(VM *vm, const JSCell *from)
{
    Heap *h = VM_heap(vm);
    if (Heap_barrierState(h->vm)->mutatorShouldBeFenced) {
        atomic_thread_fence(memory_order_seq_cst);
        if (__atomic_load_n(&from->cellState, __ATOMIC_RELAXED) != PossiblyBlack)
            return;
        if (!Heap_isMarked(from)) {
            uint8_t black = PossiblyBlack;
            __atomic_compare_exchange_n(&((JSCell *)from)->cellState, &black, DefinitelyWhite, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);
            return;
        }
    }
    ASSERT(!HeapCell_isZapped(from) && Heap_isMarked(from));
    __atomic_store_n(&((JSCell *)from)->cellState, PossiblyGrey, __ATOMIC_RELAXED);
    MarkStack_append(&h->mutatorMarkStack, from);
}

void gcSafeMemcpy(JSValue *dst, const JSValue *src, size_t bytes)
{
    for (size_t i = 0; i < bytes / sizeof *dst; i++)
        __atomic_store_n(&dst[i], __atomic_load_n(&src[i], __ATOMIC_RELAXED), __ATOMIC_RELAXED);
}
void gcSafeMemmove(JSValue *dst, const JSValue *src, size_t bytes)
{
    if ((uintptr_t)dst <= (uintptr_t)src || (uintptr_t)dst >= (uintptr_t)src + bytes) {
        gcSafeMemcpy(dst, src, bytes);
        return;
    }
    for (size_t i = bytes / sizeof *dst; i--;)
        __atomic_store_n(&dst[i], __atomic_load_n(&src[i], __ATOMIC_RELAXED), __ATOMIC_RELAXED);
}
void gcSafeZeroMemory(JSValue *dst, size_t bytes)
{
    for (size_t i = 0; i < bytes / sizeof *dst; i++)
        __atomic_store_n(&dst[i], 0, __ATOMIC_RELAXED);
}

void Heap_didAllocate(VM *vm, size_t bytes)
{
    Heap *h = VM_heap(vm);
    h->bytesAllocatedThisCycle = heapSaturatingAdd(h->bytesAllocatedThisCycle, bytes);
}
void Heap_didAllocateBlock(VM *vm, size_t bytes) { VM_heap(vm)->blockBytes += bytes; }
void Heap_didFreeBlock(VM *vm, size_t bytes) { VM_heap(vm)->blockBytes -= bytes; }
bool Heap_isDeferred(VM *vm) { return VM_heap(vm)->deferralDepth || VM_heap(vm)->isCollecting || VM_heap(vm)->objectSpace.isSweeping || VM_heap(vm)->isShuttingDown; }
__attribute__((weak)) HeapGrowth Heap_mayGrow(VM *vm, size_t bytes, AllocationFailureMode mode, bool hasCollected)
{
    (void)vm, (void)bytes, (void)mode, (void)hasCollected;
    return HeapGrowth_Yes;
}
/// The owner is marked already if it is old: then the next eden collection does not see its extra memory again, so it counts at once.
void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes)
{
    Heap *h = VM_heap(vm);
    if (bytes < minExtraMemory)
        return;
    if (owner && Heap_isMarked(owner))
        h->extraMemorySize = heapSaturatingAdd(h->extraMemorySize, bytes);
    h->bytesAllocatedThisCycle = heapSaturatingAdd(h->bytesAllocatedThisCycle, bytes);
    Heap_collectIfNecessaryOrDefer(vm);
}
void Heap_collectIfNecessaryOrDefer(VM *vm)
{
    Heap *h = VM_heap(vm);
    bool explicitRequest = h->deferredCollectNow;
    if (!explicitRequest && h->bytesAllocatedThisCycle <= h->maxEdenSize)
        return;
    if (Heap_isDeferred(vm)) {
        if (!h->isShuttingDown)
            h->didDeferGCWork = true;
        return;
    }
    bool wantsFull = h->deferredFullCollection || h->shouldDoFullCollection || !Options.useGenerationalGC;
    h->deferredCollectNow = false;
    h->deferredFullCollection = false;
    if (explicitRequest)
        Heap_collectAndSweep(h, wantsFull ? CollectionScope_Full : CollectionScope_Eden);
    else
        Heap_collect(h, wantsFull ? CollectionScope_Full : CollectionScope_Eden);
}
void Heap_incrementDeferralDepth(VM *vm) { VM_heap(vm)->deferralDepth++; }
void Heap_decrementDeferralDepth(VM *vm)
{
    RELEASE_ASSERT(VM_heap(vm)->deferralDepth);
    VM_heap(vm)->deferralDepth--;
}
void Heap_decrementDeferralDepthAndGCIfNeeded(VM *vm)
{
    Heap *h = VM_heap(vm);
    RELEASE_ASSERT(h->deferralDepth);
    if (--h->deferralDepth || !h->didDeferGCWork)
        return;
    h->didDeferGCWork = false;
    Heap_collectIfNecessaryOrDefer(vm);
}

/// heap/HeapLimit.c (the exceptions) has the body for a runtime with a limit.
__attribute__((weak)) size_t Heap_limitedHeapSize(VM *vm, size_t size, size_t wanted) { return (void)vm, (void)size, wanted; }
/// The size is what was marked and never what is still unswept. Trial T9 decides whether the 1.5x growth becomes JavaScriptCore's 2, 1.5 and 1.24 by the share of the memory. Less than a third left for births: the next collection is a full one.
void Heap_updateAllocationLimits(Heap *h, CollectionScope scope)
{
    size_t size = Heap_size(h);
    if (scope == CollectionScope_Full) {
        size_t wanted = heapSaturatingAdd(size, size / 2);
        h->maxHeapSize = wanted > h->minBytesPerCycle ? wanted : h->minBytesPerCycle;
        h->maxHeapSize = Heap_limitedHeapSize(h->vm, size, h->maxHeapSize);
        h->maxEdenSize = h->maxHeapSize > size ? h->maxHeapSize - size : 0;
        h->sizeAfterLastFullCollect = size;
        h->shouldDoFullCollection = false;
    } else {
        h->maxEdenSize = size < h->maxHeapSize ? h->maxHeapSize - size : 0;
        h->sizeAfterLastEdenCollect = size;
        if ((double)h->maxEdenSize < (double)h->maxHeapSize / 3)
            h->shouldDoFullCollection = true;
        if (size > h->sizeAfterLastCollect)
            h->maxHeapSize = heapSaturatingAdd(h->maxHeapSize, size - h->sizeAfterLastCollect);
        h->maxHeapSize = Heap_limitedHeapSize(h->vm, size, h->maxHeapSize);
        h->maxEdenSize = h->maxHeapSize > size ? h->maxHeapSize - size : 0;
    }
    h->sizeAfterLastCollect = size;
    h->bytesAllocatedThisCycle = 0;
}

static double milliseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}
bool Heap_wantsSweep(VM *vm) { return VM_heap(vm)->wantsSweep; }
double Heap_sweepStep(VM *vm)
{
    Heap *h = VM_heap(vm);
    if (!h->wantsSweep)
        return -1;
    RELEASE_ASSERT(!h->isCollecting && !h->objectSpace.isSweeping && !h->objectSpace.isIterating && !h->isShuttingDown);
    double deadline = milliseconds() + sweepTimeSliceInMilliseconds;
    h->deferralDepth++;
    Heap_suspendCompilerThreads(h);
    bool isLeft;
    while ((isLeft = MarkedSpace_sweepNextBlock(&h->objectSpace, true)) && milliseconds() < deadline) { }
    h->wantsSweep = isLeft;
    Heap_resumeCompilerThreads(h);
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return h->wantsSweep ? sweepTimeSliceInMilliseconds * sweepTimeMultiplier / 1e3 : -1;
}
