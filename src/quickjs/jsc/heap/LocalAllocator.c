/// Births from the free cells of one block after the other. After heap/LocalAllocator.cpp (BSD).
#include "BlockReservation.h"
#include "options.h"

void LocalAllocator_initialize(LocalAllocator *a, BlockDirectory *directory)
{
    *a = (LocalAllocator){ .directory = directory, .freeList.cellSize = directory->cellSize };
    FreeList_clear(&a->freeList);
    Lock_lock(&directory->localAllocatorsLock);
    a->next = directory->localAllocators;
    directory->localAllocators = a;
    Lock_unlock(&directory->localAllocatorsLock);
}

void LocalAllocator_prepareForAllocation(LocalAllocator *a)
{
    FreeList_clear(&a->freeList);
    a->currentBlock = a->lastActiveBlock = NULL;
    a->allocationCursor = 0;
#ifdef HEAP_POISON
    a->isHidden = false;
#endif
}

static void stopAllocating(LocalAllocator *a, bool forGood)
{
#ifdef HEAP_POISON
    Poison_show(a);
#endif
    ASSERT(!a->lastActiveBlock);
    if (!a->currentBlock) {
        ASSERT(FreeList_allocationWillFail(&a->freeList));
        return;
    }
    MarkedBlockHandle_stopAllocating(a->currentBlock, &a->freeList, forGood);
    a->lastActiveBlock = a->currentBlock;
    a->currentBlock = NULL;
    FreeList_clear(&a->freeList);
}
void LocalAllocator_stopAllocating(LocalAllocator *a) { stopAllocating(a, false); }
void LocalAllocator_stopAllocatingForGood(LocalAllocator *a)
{
    stopAllocating(a, true);
    LocalAllocator_prepareForAllocation(a);
}
void LocalAllocator_resumeAllocating(LocalAllocator *a)
{
    if (!a->lastActiveBlock)
        return;
    MarkedBlockHandle_resumeAllocating(a->lastActiveBlock, &a->freeList);
#ifdef HEAP_POISON
    Poison_hide(a);
#endif
    a->currentBlock = a->lastActiveBlock;
    a->lastActiveBlock = NULL;
}

static void didConsumeFreeList(LocalAllocator *a)
{
    if (a->currentBlock)
        MarkedBlockHandle_didConsumeFreeList(a->currentBlock);
    FreeList_clear(&a->freeList);
    a->currentBlock = NULL;
}

/// NULL: the block is full. Marking tries to find such blocks and may miss one.
static void *tryAllocateIn(LocalAllocator *a, MarkedBlockHandle *block)
{
    ASSERT(!block->isFreeListed);
    MarkedBlockHandle_sweep(block, &a->freeList);
    if (FreeList_allocationWillFail(&a->freeList)) {
        MarkedBlockHandle_didConsumeFreeList(block);
        return NULL;
    }
    a->currentBlock = block;
    void *result = FreeList_allocateWithCellSize(&a->freeList, a->freeList.cellSize);
    MarkedSpace_didAllocateInBlock(a->directory->subspace->space, block);
    return result;
}

static void *tryAllocateWithoutCollecting(LocalAllocator *a)
{
    BlockDirectory *d = a->directory;
    ASSERT(!a->currentBlock && FreeList_allocationWillFail(&a->freeList));
    for (MarkedBlockHandle *block; (block = BlockDirectory_findBlockForAllocation(d, a));) {
        void *result = tryAllocateIn(a, block);
        if (result)
            return result;
    }
    if (!Options.stealEmptyBlocksFromOtherAllocators)
        return NULL;
    MarkedBlockHandle *block = AlignedMemoryAllocator_findEmptyBlockToSteal(d->subspace->alignedMemoryAllocator);
    if (!block)
        return NULL;
    if (!BlockDirectory_tryReserveBlock(d)) {
        BlockDirectory_didFinishUsingBlock(block->directory, block);
        return NULL;
    }
    MarkedBlockHandle_sweep(block, NULL);
    RELEASE_ASSERT(!block->weakSet.head);
    ASSERT(!ListNode_isOnList(&block->weakSet.node));
    BlockDirectory_removeBlock(block->directory, block, false);
    BlockDirectory_addBlock(d, block);
    void *result = tryAllocateIn(a, block);
    RELEASE_ASSERT(result);
    return result;
}

static void doTestCollectionsIfNeeded(VM *vm)
{
    static _Thread_local uint32_t allocationCount;
    if (!Options.slowPathAllocsBetweenGCs)
        return;
    if (!allocationCount && !Heap_isDeferred(vm))
        Heap_collectNow(vm, CollectionScope_Full);
    if (++allocationCount >= Options.slowPathAllocsBetweenGCs)
        allocationCount = 0;
}

#ifdef HEAP_POISON
static void *allocateSlowCase(VM *vm, LocalAllocator *a, AllocationFailureMode mode)
#else
void *LocalAllocator_allocateSlowCase(VM *vm, LocalAllocator *a, AllocationFailureMode mode)
#endif
{
    BlockDirectory *d = a->directory;
    MarkedSpace *space = d->subspace->space;
    RELEASE_ASSERT(!space->isSweeping);
    doTestCollectionsIfNeeded(vm);
    ASSERT(!space->isIterating);
    Heap_didAllocate(vm, a->freeList.originalSize);
    didConsumeFreeList(a);
    Heap_collectIfNecessaryOrDefer(vm);
    if (a->currentBlock)
        return LocalAllocator_allocate(vm, a, a->freeList.cellSize, mode);
    for (bool hasCollected = false;; hasCollected = true) {
        void *result = tryAllocateWithoutCollecting(a);
        if (result)
            return result;
        HeapGrowth growth = Heap_mayGrow(vm, blockSize, mode, hasCollected);
        if (growth == HeapGrowth_Yes)
            break;
        if (growth == HeapGrowth_No) {
            RELEASE_ASSERT(mode == AllocationFailureMode_ReturnNull);
            return NULL;
        }
        RELEASE_ASSERT(!hasCollected);
        if (a->currentBlock)
            return LocalAllocator_allocate(vm, a, a->freeList.cellSize, mode);
    }
    MarkedBlockHandle *block = BlockDirectory_tryAllocateBlock(d);
    if (!block) {
        if (mode == AllocationFailureMode_Assert)
            crashBecauseMemoryIsExhausted("a block of the heap");
        return NULL;
    }
    BlockDirectory_addBlock(d, block);
    void *result = tryAllocateIn(a, block);
    RELEASE_ASSERT(result);
    return result;
}

#ifdef HEAP_POISON
void *LocalAllocator_allocateSlowCase(VM *vm, LocalAllocator *a, AllocationFailureMode mode)
{
    Poison_show(a);
    void *result = FreeList_allocateWithCellSize(&a->freeList, a->freeList.cellSize);
    if (!result)
        result = allocateSlowCase(vm, a, mode);
    Poison_hide(a);
    return Poison_born(a, result);
}
#endif
