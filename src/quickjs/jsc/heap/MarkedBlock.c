/// Blocks of 16 KB: which cells live, sweeping, the first mark of a collection. After heap/MarkedBlock.cpp and MarkedBlockInlines.h (BSD).
#include "MarkedSpace.h"
#include <sched.h>
#include "options.h"

_Noreturn void Heap_crash(const char *file, int line, const char *what)
{
    fprintf(stderr, "heap: %s:%d: %s\n", file, line, what);
    abort();
}

static bool scribbleFreeCells(void) { return ASSERT_ENABLED || Options.useZombieMode || Options.scribbleFreeCells; }
static void scribble(void *memory, size_t size)
{
    uint32_t *word = memory;
    for (size_t i = 0; i < size / sizeof *word; i++)
        word[i] = 0xbadbeef0;
}

/// wtf/CountingLock.h, but whoever finds it held gives the processor away instead of sleeping in a queue: it is held for the time of one block at most.
void CountingLock_lock(CountingLock *l)
{
    for (;;) {
        uint32_t word = atomic_load_explicit(&l->word, memory_order_relaxed);
        if (!(word & 1) && atomic_compare_exchange_weak_explicit(&l->word, &word, word + 1, memory_order_acquire, memory_order_relaxed)) {
            atomic_thread_fence(memory_order_release);
            return;
        }
        sched_yield();
    }
}
void CountingLock_unlock(CountingLock *l)
{
    ASSERT(atomic_load_explicit(&l->word, memory_order_relaxed) & 1);
    atomic_fetch_add_explicit(&l->word, 1, memory_order_release);
}

static void clearBits(uint64_t bits[atomsPerBlock / 64])
{
    for (uint32_t i = 0; i < atomsPerBlock / 64; i++)
        __atomic_store_n(&bits[i], 0, __ATOMIC_RELAXED);
}
static bool areBitsEmpty(const uint64_t bits[atomsPerBlock / 64])
{
    uint64_t any = 0;
    for (uint32_t i = 0; i < atomsPerBlock / 64; i++)
        any |= bits[i];
    return !any;
}

MarkedBlockHandle *MarkedBlock_tryCreate(VM *vm, AlignedMemoryAllocator *allocator)
{
    void *memoryOwner = NULL;
    MarkedBlockHeader *block = allocator->tryAllocateBlock(allocator, &memoryOwner);
    if (!block)
        return NULL;
    MarkedBlockHandle *h = calloc(1, sizeof *h);
    if (!h) {
        allocator->freeBlock(allocator, (char *)block, memoryOwner);
        return NULL;
    }
    if (scribbleFreeCells())
        scribble(block, blockSize);
    memset(block, 0, sizeof *block);
#ifdef HEAP_POISON
    Poison_close((char *)block + headerSize, payloadSize);
#endif
    block->handle = h;
    block->vm = vm;
    block->markingVersion = block->newlyAllocatedVersion = nullVersion;
    h->index = noBlockIndex;
    h->alignedMemoryAllocator = allocator;
    h->memoryOwner = memoryOwner;
    h->weakSet.vm = vm;
    h->block = block;
    Heap_didAllocateBlock(vm, blockSize);
    return h;
}

void MarkedBlockHandle_destroy(MarkedBlockHandle *h)
{
    VM *vm = h->weakSet.vm;
    RELEASE_ASSERT(!h->weakSet.head);
    if (ListNode_isOnList(&h->weakSet.node))
        ListNode_remove(&h->weakSet.node);
    BlockDirectory_removeBlock(h->directory, h, true);
#ifdef HEAP_POISON
    Poison_open(h->block, blockSize);
#endif
    h->alignedMemoryAllocator->freeBlock(h->alignedMemoryAllocator, (char *)h->block, h->memoryOwner);
    free(h);
    Heap_didFreeBlock(vm, blockSize);
}

void MarkedBlockHandle_didAddToDirectory(MarkedBlockHandle *h, BlockDirectory *directory, uint32_t index)
{
    ASSERT(h->index == noBlockIndex && !h->directory);
    RELEASE_ASSERT(directory->subspace->alignedMemoryAllocator == h->alignedMemoryAllocator);
    h->index = index;
    h->directory = directory;
    h->block->subspace = directory->subspace;
    h->atomsPerCell = directory->cellSize / atomSize;
    h->startAtom = firstPayloadRegionAtom + numberOfPayloadAtoms % h->atomsPerCell;
    h->destruction = directory->destruction;
    h->cellKind = directory->cellKind;
    RELEASE_ASSERT(isJSCellKind(h->cellKind) || h->destruction == DoesNotNeedDestruction);
    double markCountBias = -(Options.minMarkedBlockUtilization * (payloadSize / directory->cellSize));
    RELEASE_ASSERT(markCountBias > INT16_MIN && markCountBias <= -1);
    h->block->biasedMarkCount = h->block->markCountBias = (int16_t)markCountBias;
}

void MarkedBlockHandle_didRemoveFromDirectory(MarkedBlockHandle *h)
{
    ASSERT(h->index != noBlockIndex && h->directory);
    h->index = noBlockIndex;
    h->directory = NULL;
    h->block->subspace = NULL;
}

void MarkedBlockHandle_unsweepWithNoNewlyAllocated(MarkedBlockHandle *h)
{
    RELEASE_ASSERT(h->isFreeListed);
    h->isFreeListed = false;
    BlockDirectory_didFinishUsingBlock(h->directory, h);
}

void MarkedBlockHandle_didConsumeFreeList(MarkedBlockHandle *h)
{
    BlockDirectory *directory = h->directory;
    CountingLock_lock(&h->block->lock);
    ASSERT(h->isFreeListed);
    h->isFreeListed = false;
    MutateGrowLock_mutateLock(&directory->bitvectorLock);
    BlockDirectory_setIs(directory, Block_allocated, h->index, true);
    BlockDirectory_didFinishUsingBlockLocked(directory, h);
    MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
    CountingLock_unlock(&h->block->lock);
}

/// Cells that were born from the list have no mark, so newlyAllocated says from here on which cells of the block live: all but those that are still on the list.
void MarkedBlockHandle_stopAllocating(MarkedBlockHandle *h, const FreeList *freeList, bool forGood)
{
    MarkedBlockHeader *block = h->block;
    CountingLock_lock(&block->lock);
    ASSERT(!BlockDirectory_is(h->directory, Block_allocated, h->index));
    if (!h->isFreeListed) {
        ASSERT(FreeList_allocationWillFail(freeList));
        CountingLock_unlock(&block->lock);
        return;
    }
    bool needsZapping = h->destruction != DoesNotNeedDestruction;
#ifdef HEAP_POISON
    needsZapping &= !Poison_seed;
#endif
    uint32_t cellSize = freeList->cellSize;
    ASSERT(cellSize == h->atomsPerCell * atomSize);
    if (!forGood) {
        clearBits(block->newlyAllocated);
        for (uint32_t i = h->startAtom; i < endAtom; i += h->atomsPerCell)
            block->newlyAllocated[i / 64] |= UINT64_C(1) << i % 64;
        block->newlyAllocatedVersion = MarkedBlock_space(block)->newlyAllocatedVersion;
    }
    for (FreeListIterator i = { 0 }; FreeList_nextInterval(freeList, &i);) {
        for (char *cell = i.start; cell < i.end; cell += cellSize) {
            if (needsZapping)
                HeapCell_zap(cell, Zap_StopAllocating);
            uint32_t atom = MarkedBlock_atomNumber(cell);
            if (!forGood)
                block->newlyAllocated[atom / 64] &= ~(UINT64_C(1) << atom % 64);
        }
    }
    h->isFreeListed = false;
    BlockDirectory_didFinishUsingBlock(h->directory, h);
    CountingLock_unlock(&block->lock);
}

void MarkedBlockHandle_resumeAllocating(MarkedBlockHandle *h, FreeList *freeList)
{
    ASSERT(!h->isFreeListed && !BlockDirectory_is(h->directory, Block_allocated, h->index));
    if (h->block->newlyAllocatedVersion != MarkedBlock_space(h->block)->newlyAllocatedVersion) {
        FreeList_clear(freeList);
        return;
    }
    RELEASE_ASSERT(BlockDirectory_claimInUse(h->directory, h->index));
    MarkedBlockHandle_sweep(h, freeList);
}

static void clearHasAnyMarked(MarkedBlockHeader *block) { __atomic_store_n(&block->biasedMarkCount, block->markCountBias, __ATOMIC_RELAXED); }

void MarkedBlockHandle_lastChanceToFinalize(MarkedBlockHandle *h)
{
    BlockDirectory *directory = h->directory;
    MarkedBlockHeader *block = h->block;
    MarkedSpace *space = MarkedBlock_space(block);
    RELEASE_ASSERT(BlockDirectory_claimInUse(directory, h->index));
    BlockDirectory_setIs(directory, Block_allocated, h->index, false);
    BlockDirectory_setIs(directory, Block_destructible, h->index, true);
    BlockDirectory_setIs(directory, Block_unswept, h->index, true);
    clearBits(block->marks);
    clearHasAnyMarked(block);
    block->markingVersion = space->markingVersion;
    WeakSet_lastChanceToFinalize(&h->weakSet);
    clearBits(block->newlyAllocated);
    block->newlyAllocatedVersion = space->newlyAllocatedVersion;
    MarkedBlockHandle_sweep(h, NULL);
}

/// Do the marks of an older version still say who survived the last collection? Only in a full collection, which made them old, and only if they are one version behind. In an eden collection
/// the version does not move, so old marks are from before the last full one, which marked nothing in this block.
static bool staleMarksStillRecordSurvivors(const MarkedSpace *space, HeapVersion blockVersion, HeapVersion markingVersion)
{
    ASSERT(space->isMarking);
    return space->collectionScope == CollectionScope_Full && MarkedSpace_nextVersion(blockVersion) == markingVersion;
}

void MarkedBlock_resetStaleMarks(MarkedBlockHeader *block, HeapVersion markingVersion)
{
    MarkedSpace *space = MarkedBlock_space(block);
    ASSERT(space->isMarking);
    CountingLock_lock(&block->lock);
    if (!MarkedBlock_areMarksStale(block, markingVersion)) {
        CountingLock_unlock(&block->lock);
        return;
    }
    MarkedBlockHandle *h = block->handle;
    RELEASE_ASSERT(h);
    BlockDirectory *directory = h->directory;
    MutateGrowLock_mutateLock(&directory->bitvectorLock);
    bool isAllocated = BlockDirectory_is(directory, Block_allocated, h->index);
    MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
    if (!isAllocated && staleMarksStillRecordSurvivors(space, block->markingVersion, markingVersion) && block->newlyAllocatedVersion != space->newlyAllocatedVersion) {
        for (uint32_t i = 0; i < atomsPerBlock / 64; i++)
            __atomic_store_n(&block->newlyAllocated[i], __atomic_load_n(&block->marks[i], __ATOMIC_RELAXED), __ATOMIC_RELAXED);
        __atomic_store_n(&block->newlyAllocatedVersion, space->newlyAllocatedVersion, __ATOMIC_RELAXED);
    }
    clearBits(block->marks);
    clearHasAnyMarked(block);
    __atomic_store_n(&block->markingVersion, markingVersion, __ATOMIC_RELEASE);
    MutateGrowLock_mutateLock(&directory->bitvectorLock);
    BlockDirectory_setIs(directory, Block_markingNotEmpty, h->index, true);
    MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
    CountingLock_unlock(&block->lock);
}

void MarkedBlock_resetNewlyAllocatedForVersionWrap(MarkedBlockHeader *block)
{
    clearBits(block->newlyAllocated);
    block->newlyAllocatedVersion = nullVersion;
}

/// Keeps the marks of the survivors: nullVersion is one behind initialVersion, to which this collection goes on.
void MarkedBlock_resetMarksForVersionWrap(MarkedBlockHeader *block)
{
    if (MarkedBlock_areMarksStale(block, MarkedBlock_space(block)->markingVersion))
        clearBits(block->marks);
    block->markingVersion = nullVersion;
}

void MarkedBlock_noteMarkedSlow(MarkedBlockHeader *block)
{
    BlockDirectory *directory = block->handle->directory;
    MutateGrowLock_mutateLock(&directory->bitvectorLock);
    BlockDirectory_setIs(directory, Block_markingRetired, block->handle->index, true);
    MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
}

uint32_t MarkedBlock_markCount(MarkedBlockHeader *block)
{
    if (MarkedBlock_areMarksStale(block, MarkedBlock_space(block)->markingVersion))
        return 0;
    uint32_t count = 0;
    for (uint32_t i = 0; i < atomsPerBlock / 64; i++)
        count += (uint32_t)__builtin_popcountll(block->marks[i]);
    return count;
}

static bool isLiveByBits(MarkedSpace *space, MarkedBlockHeader *block, const void *cell)
{
    uint32_t atom = MarkedBlock_atomNumber(cell);
    if (__atomic_load_n(&block->newlyAllocatedVersion, __ATOMIC_RELAXED) == space->newlyAllocatedVersion)
        return Bits_get(block->newlyAllocated, atom);
    HeapVersion version = __atomic_load_n(&block->markingVersion, __ATOMIC_ACQUIRE);
    if (version != space->markingVersion && (!space->isMarking || !staleMarksStillRecordSurvivors(space, version, space->markingVersion)))
        return false;
    return Bits_get(block->marks, atom);
}

bool MarkedBlockHandle_isLive(MarkedBlockHandle *h, const void *cell)
{
    if (BlockDirectory_is(h->directory, Block_allocated, h->index))
        return true;
    MarkedSpace *space = MarkedBlock_space(h->block);
    ASSERT(!h->isFreeListed);
    if (!space->isMarking)
        return isLiveByBits(space, h->block, cell);
    CountingLock_lock(&h->block->lock);
    bool result = isLiveByBits(space, h->block, cell);
    CountingLock_unlock(&h->block->lock);
    return result;
}

void *MarkedBlockHandle_cellAlign(const MarkedBlockHandle *h, const void *p)
{
    uint32_t offset = (uint32_t)((uintptr_t)p & (blockSize - 1)), start = h->startAtom * atomSize;
    if (offset < start)
        return h->block;
    return (char *)h->block + offset - (offset - start) % (h->atomsPerCell * atomSize);
}

bool MarkedBlockHandle_isLiveCell(MarkedBlockHandle *h, const void *p)
{
    uint32_t atom = MarkedBlock_atomNumber(p);
    if ((uintptr_t)p % atomSize || atom < h->startAtom || (atom - h->startAtom) % h->atomsPerCell)
        return false;
    return MarkedBlockHandle_isLive(h, p);
}

typedef void DestroyFunction(VM *vm, JSCell *cell);
static inline void destroyCell(VM *vm, void *cell, DestroyFunction *destroy)
{
#ifdef HEAP_POISON
    if (Poison_seed && __asan_address_is_poisoned(cell))
        return;
#endif
    if (HeapCell_isZapped(cell))
        return;
    destroy(vm, cell);
    HeapCell_zap(cell, Zap_Destruction);
}

static bool setBitsOfSweep(MarkedBlockHandle *h, bool toFreeList, bool hasDestructors, bool isEmpty)
{
    BlockDirectory *directory = h->directory;
    MutateGrowLock_mutateLock(&directory->bitvectorLock);
    ASSERT(BlockDirectory_is(directory, Block_inUse, h->index));
    BlockDirectory_setIs(directory, Block_empty, h->index, !toFreeList && isEmpty);
    if (hasDestructors && !(h->destruction == MayNeedDestruction && !isEmpty))
        BlockDirectory_setIs(directory, Block_destructible, h->index, false);
    bool wasUnswept = BlockDirectory_testAndClearIs(directory, Block_unswept, h->index);
    if (toFreeList) {
        h->isFreeListed = true;
        BlockDirectory_setIs(directory, Block_eden, h->index, true);
    }
    MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
    return wasUnswept;
}

typedef struct IntervalList { FreeCell *head, *cursor; uint32_t cursorBytes, freedBytes; } IntervalList;
static inline __attribute__((always_inline)) void pushInterval(MarkedBlockHandle *h, IntervalList *list, uint32_t from, uint32_t to, uint64_t secret, bool toFreeList, bool scribbles,
    DestroyFunction *destroy)
{
    char *start = (char *)h->block + from * atomSize;
    uint32_t bytes = (to - from) * atomSize;
    if (destroy) {
        VM *vm = h->weakSet.vm;
        for (char *cell = start; cell < start + bytes; cell += h->atomsPerCell * atomSize)
            destroyCell(vm, cell, destroy);
    }
    if (!toFreeList)
        return;
#ifdef HEAP_POISON
    scribbles = scribbles && !Poison_seed;
#endif
    if (scribbles)
        scribble(start, bytes);
    FreeCell *cell = (FreeCell *)start;
    if (list->cursor)
        FreeCell_setNext(list->cursor, cell, list->cursorBytes, secret);
    else
        list->head = cell;
    list->cursor = cell;
    list->cursorBytes = bytes;
    list->freedBytes += bytes;
}

/// The block is ours by its bit inUse, and its lock is held if marking runs. With constants for the modes this is what JavaScriptCore's templates make of it.
static inline __attribute__((always_inline)) void specializedSweep(MarkedBlockHandle *h, FreeList *freeList, bool isEmpty, bool toFreeList, DestroyFunction *destroy, bool scribbles,
    bool hasNewlyAllocated, bool marksNotStale)
{
    MarkedBlockHeader *block = h->block;
    MarkedSpace *space = MarkedBlock_space(block);
    bool isMarking = space->isMarking;
    uint64_t secret = toFreeList ? MarkedSpace_nextRandom(space) : 0;
    if (isEmpty || (!marksNotStale && !hasNewlyAllocated)) {
        RELEASE_ASSERT(!(isEmpty && marksNotStale) || areBitsEmpty(block->marks));
        if (toFreeList && hasNewlyAllocated)
            block->newlyAllocatedVersion = nullVersion;
        bool wasUnswept = setBitsOfSweep(h, toFreeList, destroy != NULL, true);
        if (isMarking)
            CountingLock_unlock(&block->lock);
        IntervalList list = { 0 };
        pushInterval(h, &list, h->startAtom, endAtom, secret, toFreeList, scribbles, wasUnswept ? destroy : NULL);
        if (toFreeList) {
            FreeCell_makeLast(list.cursor, list.cursorBytes, secret);
            FreeList_initialize(freeList, list.head, secret, list.freedBytes);
        }
        return;
    }
    uint64_t live[atomsPerBlock / 64];
    for (uint32_t i = 0; i < atomsPerBlock / 64; i++)
        live[i] = (marksNotStale ? __atomic_load_n(&block->marks[i], __ATOMIC_RELAXED) : 0) | (hasNewlyAllocated ? block->newlyAllocated[i] : 0);
    if (toFreeList && hasNewlyAllocated)
        block->newlyAllocatedVersion = nullVersion;
    if (!setBitsOfSweep(h, toFreeList, destroy != NULL, false))
        destroy = NULL;
    if (isMarking)
        CountingLock_unlock(&block->lock);
    IntervalList list = { 0 };
    uint32_t potentiallyFreeCell = h->startAtom;
    for (uint32_t i = 0; i < atomsPerBlock / 64; i++) {
        for (uint64_t word = live[i]; word; word &= word - 1) {
            uint32_t atom = i * 64 + (uint32_t)__builtin_ctzll(word);
            if (potentiallyFreeCell != atom)
                pushInterval(h, &list, potentiallyFreeCell, atom, secret, toFreeList, scribbles, destroy);
            potentiallyFreeCell = atom + h->atomsPerCell;
        }
    }
    if (potentiallyFreeCell != endAtom)
        pushInterval(h, &list, potentiallyFreeCell, endAtom, secret, toFreeList, scribbles, destroy);
    if (toFreeList) {
        if (list.cursor)
            FreeCell_makeLast(list.cursor, list.cursorBytes, secret);
        FreeList_initialize(freeList, list.head, secret, list.freedBytes);
    }
}

void MarkedBlockHandle_sweep(MarkedBlockHandle *h, FreeList *freeList)
{
    BlockDirectory *directory = h->directory;
    MarkedBlockHeader *block = h->block;
    bool toFreeList = freeList != NULL, needsDestruction = false, isUnswept = false;
    if (!toFreeList || h->destruction != DoesNotNeedDestruction) {
        MutateGrowLock_mutateLock(&directory->bitvectorLock);
        ASSERT(BlockDirectory_is(directory, Block_inUse, h->index));
        needsDestruction = h->destruction != DoesNotNeedDestruction && BlockDirectory_is(directory, Block_destructible, h->index);
        isUnswept = BlockDirectory_is(directory, Block_unswept, h->index);
        MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
    }
    if (!toFreeList && !needsDestruction && !isUnswept)
        return;
    MarkedSpace *space = MarkedBlock_space(block);
    bool wasSweeping = space->isSweeping;
    space->isSweeping = true;
    if (h->weakSet.head)
        WeakSet_sweep(&h->weakSet);
    if (!toFreeList && !needsDestruction) {
        MutateGrowLock_mutateLock(&directory->bitvectorLock);
        BlockDirectory_setIs(directory, Block_unswept, h->index, false);
        MutateGrowLock_mutateUnlock(&directory->bitvectorLock);
        space->isSweeping = wasSweeping;
        return;
    }
    RELEASE_ASSERT(!h->isFreeListed);
    RELEASE_ASSERT(!BlockDirectory_is(directory, Block_allocated, h->index));
    if (space->isMarking)
        CountingLock_lock(&block->lock);
    bool isEmpty = BlockDirectory_is(directory, Block_empty, h->index);
    bool hasNewlyAllocated = block->newlyAllocatedVersion == space->newlyAllocatedVersion;
    bool marksNotStale = !MarkedBlock_areMarksStale(block, space->markingVersion)
        || (space->isMarking && staleMarksStillRecordSurvivors(space, block->markingVersion, space->markingVersion));
    if (needsDestruction)
        specializedSweep(h, freeList, isEmpty, toFreeList, directory->subspace->heapCellType->destroy, scribbleFreeCells(), hasNewlyAllocated, marksNotStale);
    else if (scribbleFreeCells() || hasNewlyAllocated)
        specializedSweep(h, freeList, isEmpty, true, NULL, scribbleFreeCells(), hasNewlyAllocated, marksNotStale);
    else if (isEmpty)
        specializedSweep(h, freeList, true, true, NULL, false, false, marksNotStale);
    else if (marksNotStale)
        specializedSweep(h, freeList, false, true, NULL, false, false, true);
    else
        specializedSweep(h, freeList, false, true, NULL, false, false, false);
    space->isSweeping = wasSweeping;
}

bool Heap_isMarked(const void *cell)
{
    if (HeapCell_isPreciseAllocation(cell))
        return PreciseAllocation_isMarked(PreciseAllocation_fromCell(cell));
    MarkedBlockHeader *block = MarkedBlock_blockFor(cell);
    return MarkedBlock_isMarked(block, MarkedBlock_space(block)->markingVersion, cell);
}

bool HeapCell_isLive(const void *cell)
{
    if (HeapCell_isPreciseAllocation(cell))
        return PreciseAllocation_isLive(PreciseAllocation_fromCell(cell));
    MarkedBlockHandle *h = MarkedBlock_blockFor(cell)->handle;
    return h->isFreeListed || MarkedBlockHandle_isLiveCell(h, cell);
}
/// A block with a FreeList has been swept: what is not on the list lives.
bool HeapCell_isPendingDestruction(const void *cell)
{
#ifdef HEAP_POISON
    if (Poison_seed && __asan_address_is_poisoned(cell))
        return false;
#endif
    if (HeapCell_isPreciseAllocation(cell)) {
        PreciseAllocation *p = PreciseAllocation_fromCell(cell);
        return p->hasValidCell && !PreciseAllocation_isLive(p);
    }
    MarkedBlockHandle *h = MarkedBlock_blockFor(cell)->handle;
    return !h->isFreeListed && BlockDirectory_is(h->directory, Block_unswept, h->index) && !MarkedBlockHandle_isLive(h, cell)
        && (h->destruction == DoesNotNeedDestruction || !HeapCell_isZapped(cell));
}
size_t HeapCell_cellSize(const void *cell)
{
    return HeapCell_isPreciseAllocation(cell) ? PreciseAllocation_fromCell(cell)->cellSize : MarkedBlock_blockFor(cell)->handle->atomsPerCell * (size_t)atomSize;
}
Subspace *HeapCell_subspace(const void *cell)
{
    return HeapCell_isPreciseAllocation(cell) ? PreciseAllocation_fromCell(cell)->subspace : MarkedBlock_blockFor(cell)->subspace;
}
VM *HeapCell_vm(const void *cell) { return HeapCell_isPreciseAllocation(cell) ? PreciseAllocation_fromCell(cell)->weakSet.vm : MarkedBlock_blockFor(cell)->vm; }

void HeapCell_notifyNeedsDestruction(const void *cell)
{
    ASSERT(!HeapCell_isPreciseAllocation(cell));
    MarkedBlockHandle *h = MarkedBlock_blockFor(cell)->handle;
    ASSERT(h->destruction == MayNeedDestruction);
    MutateGrowLock_mutateLock(&h->directory->bitvectorLock);
    BlockDirectory_setIs(h->directory, Block_destructible, h->index, true);
    MutateGrowLock_mutateUnlock(&h->directory->bitvectorLock);
}
