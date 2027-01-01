#ifndef LOKMA_HEAP_INTERNALS_H
#define LOKMA_HEAP_INTERNALS_H

#include "MarkedSpace.h"
#include "options.h"
#include "wtf.h"
#include "../runtime/HelperThreadPool.h"
#include "../wtf/ConcurrentPtrHashSet.h"

struct AddressEntry {
    uintptr_t key;
    uint32_t count;
};

typedef struct AddressMap {
    struct AddressEntry *table;
    uint32_t capacity, size;
} AddressMap;

struct AddressEntry *AddressMap_find(const AddressMap *map, uintptr_t key);
struct AddressEntry *AddressMap_add(AddressMap *map, uintptr_t key);
void AddressMap_remove(AddressMap *map, struct AddressEntry *entry);
void AddressMap_clear(AddressMap *map);

enum { cellsPerMarkStackSegment = 4096 / sizeof(const JSCell *) - 1 };

typedef struct MarkStackSegment {
    struct MarkStackSegment *next;
    const JSCell *cells[cellsPerMarkStackSegment];
} MarkStackSegment;

typedef struct MarkStack {
    MarkStackSegment *head, *spare;
    size_t top, size;
} MarkStack;

void MarkStack_append(MarkStack *stack, const JSCell *cell);
const JSCell *MarkStack_popAndPrefetch(MarkStack *stack);
void MarkStack_transferTo(MarkStack *from, MarkStack *to);
void MarkStack_clear(MarkStack *stack);

typedef struct MarkingTask {
    void (*run)(struct MarkingTask *task, SlotVisitor *v);
    void (*destroy)(struct MarkingTask *task);
} MarkingTask;

struct SlotVisitor {
    Heap *heap;
    MarkStack collectorStack, mutatorStack;
    ConcurrentPtrHashSet *opaqueRoots;
    AddressMap *verifier;
    const JSCell *currentCell;
    size_t bytesMarked, extraMemory, visitCount;
    HeapVersion markingVersion;
    CollectionScope scope;
    bool isFirstVisit;
};

static inline bool SlotVisitor_isEmpty(const SlotVisitor *visitor)
{
    return !visitor->collectorStack.size && !visitor->mutatorStack.size;
}

void SlotVisitor_didStartMarking(SlotVisitor *visitor, CollectionScope scope, HeapVersion version);
bool SlotVisitor_isMarked(const SlotVisitor *visitor, const void *cell);
void SlotVisitor_appendJSCellOrAuxiliary(SlotVisitor *visitor, const void *cell);
void SlotVisitor_flushExtraMemoryVisited(SlotVisitor *visitor);
void SlotVisitor_drain(SlotVisitor *visitor);
void SlotVisitor_drainInParallel(SlotVisitor *visitor);
void SlotVisitor_drainAsHelper(SlotVisitor *visitor);
void SlotVisitor_reset(SlotVisitor *visitor);

typedef struct MarkingConstraintSet {
    MarkingConstraint **set, **ordered;
    bool *executed;
    uint32_t count, capacity, iteration;
} MarkingConstraintSet;

void MarkingConstraintSet_add(MarkingConstraintSet *set, const MarkingConstraint *constraint);
void MarkingConstraintSet_destroy(MarkingConstraintSet *set);
void MarkingConstraintSet_didStartMarking(MarkingConstraintSet *set);
bool MarkingConstraintSet_executeConvergence(MarkingConstraintSet *set, SlotVisitor *visitor);
void MarkingConstraintSet_executeAllSynchronously(MarkingConstraintSet *set, SlotVisitor *visitor);

typedef struct StrongBlock StrongBlock;
typedef struct StrongList {
    StrongBlock *head, *tail;
} StrongList;

typedef struct StrongSet {
    StrongList blocks, available;
    StrongBlock *current, *spare;
    size_t blockCount;
} StrongSet;

void StrongSet_visit(StrongSet *set, SlotVisitor *visitor);
void StrongSet_destroy(StrongSet *set);

enum { weakBlockSize = 1024, weakImplsPerBlock = 40 };

struct WeakBlock {
    WeakBlock *prev, *next;
    WeakSet *set;
    Heap *heap;
    uint64_t freeAtoms;
    bool isIterationTarget;
    WeakImpl impls[weakImplsPerBlock];
};

_Static_assert(!(weakBlockSize & (weakBlockSize - 1)), "Weak handle lookup masks the block address");
_Static_assert(sizeof(WeakBlock) <= weakBlockSize, "Weak handles must fit in their aligned allocation");
_Static_assert(weakImplsPerBlock < 64, "The free mask needs a representable end bit");
_Static_assert(offsetof(WeakSet, node) == 0, "Active list nodes are WeakSet addresses");

void WeakSet_visit(WeakSet *set, SlotVisitor *visitor);
void WeakSet_reap(WeakSet *set);

typedef struct ScratchEntry {
    struct ScratchEntry *next;
    size_t bytes;
    ScratchBuffer buffer;
} ScratchEntry;

_Static_assert(offsetof(ScratchEntry, buffer.values) == sizeof(ScratchEntry), "Scratch values follow the entry");

struct ConservativeRoots {
    MarkedSpace *space;
    void **roots;
    size_t size, capacity;
    void (*foundCell)(void *opaque, JSCell *cell);
    void *opaque;
};

#define endOfThreadStack ((const void *)UINTPTR_MAX)
const void *Thread_stackOrigin(void);
void ConservativeRoots_addCurrentThread(ConservativeRoots *roots, const void *origin, void (*hook)(void *, uintptr_t), void *opaque);

typedef struct ParallelMarkers {
    HelperThreadClient client;
    Lock markingMutex;
    Condition markingConditionVariable, bonusVisitorTaskConditionVariable;
    MarkStack sharedCollectorMarkStack, sharedMutatorMarkStack;
    _Atomic bool hasSharedCollectorWork, hasSharedMutatorWork;
    uint32_t numberOfActiveParallelMarkers, numberOfWaitingParallelMarkers;
    bool parallelMarkersShouldExit, isRegistered;
    MarkingTask *bonusVisitorTask;
    uint32_t bonusVisitorTaskUsers;
    SlotVisitor *visitors, **availableVisitors;
    uint32_t visitorCount, availableVisitorCount;
} ParallelMarkers;
void ParallelMarkers_begin(Heap *h), ParallelMarkers_end(Heap *h), ParallelMarkers_destroy(Heap *h);
void Heap_runTaskInParallel(Heap *h, MarkingTask *task);

struct Heap {
    VM *vm;
    HeapBarrierState barrier;
    MarkedSpace objectSpace;
    AlignedMemoryAllocator structureAllocator;
    HeapCellType structureType;
    IsoSubspace structureSpaces[2];

    SlotVisitor visitor;
    ParallelMarkers markers;
    ConcurrentPtrHashSet opaqueRoots;
    MarkStack mutatorMarkStack;
    MarkingConstraintSet constraints;
    Subspace *outputConstraintSpaces[8];
    uint32_t outputConstraintSpaceCount;

    ConservativeRoots conservativeRoots;
    const void *stackOrigin;
    void (*wordHook)(void *opaque, uintptr_t word);
    void *wordHookOpaque;
    Lock scratchBufferLock;
    ScratchEntry *scratchBuffers;
    MarkedVector *markListSet;
    AddressMap protectedValues;
    StrongSet strongSet;
    WeakBlock *detachedWeakBlocks;
    WeakGCHashTable *weakGCHashTables;

    size_t blockBytes, bytesAllocatedThisCycle, totalBytesVisited, extraMemorySize;
    size_t minBytesPerCycle, maxHeapSize, maxEdenSize;
    size_t sizeAfterLastCollect, sizeAfterLastFullCollect, sizeAfterLastEdenCollect;
    size_t fullCollections, edenCollections;
    uint32_t deferralDepth;
    bool didDeferGCWork, deferredCollectNow, deferredFullCollection, hasScannedConservativeRoots, worldIsStopped, shouldDoFullCollection, isCollecting, isShuttingDown, wantsSweep;
};

static inline size_t Heap_size(const Heap *heap)
{
    size_t size;
    return __builtin_add_overflow(heap->totalBytesVisited, heap->extraMemorySize, &size) ? SIZE_MAX : size;
}

typedef void EndPassFunction(VM *vm, CollectionScope scope);
enum { mostFunctionsOfAPass = 4 };

void Heap_addEngineConstraints(Heap *heap);
void Heap_addOutputConstraintSpace(Heap *heap, Subspace *space);
void Heap_visitSmallRoots(Heap *heap, SlotVisitor *visitor);
void Heap_collect(Heap *heap, CollectionScope scope);
void Heap_collectAndSweep(Heap *heap, CollectionScope scope);
void Heap_suspendCompilerThreads(Heap *heap);
void Heap_resumeCompilerThreads(Heap *heap);
void Heap_updateAllocationLimits(Heap *heap, CollectionScope scope);
size_t Heap_limitedHeapSize(VM *vm, size_t size, size_t wanted);

#endif
