/// All blocks of one size of one Subspace, and their ten bits. After heap/BlockDirectory.cpp and wtf/VersionedField.h (BSD).
#include "BlockReservation.h"
#include <sched.h>

void MutateGrowLock_mutateLockSlow(MutateGrowLock *l)
{
    for (;;) {
        int32_t state = atomic_load_explicit(&l->state, memory_order_relaxed);
        if (state >= 0 && atomic_compare_exchange_weak_explicit(&l->state, &state, state + 1, memory_order_acquire, memory_order_relaxed))
            return;
        if (state < 0)
            sched_yield();
    }
}
void MutateGrowLock_growLock(MutateGrowLock *l)
{
    int32_t state = 0;
    while (!atomic_compare_exchange_weak_explicit(&l->state, &state, -1, memory_order_acquire, memory_order_relaxed)) {
        state = 0;
        sched_yield();
    }
}
void MutateGrowLock_growUnlock(MutateGrowLock *l) { atomic_store_explicit(&l->state, 0, memory_order_release); }

enum { isWatchedBit = 1, softVersionStep = 2 };
static uint64_t packSnapshot(VersionedSnapshot s) { return (uint64_t)s.version << 32 | s.value; }
static VersionedSnapshot unpackSnapshot(uint64_t bits) { return (VersionedSnapshot){ (uint32_t)bits, (uint32_t)(bits >> 32) }; }
VersionedSnapshot VersionedField_watch(VersionedField *f)
{
    const uint64_t watched = (uint64_t)isWatchedBit << 32;
    uint64_t bits = atomic_load_explicit(&f->field, memory_order_acquire);
    if (bits & watched)
        return unpackSnapshot(bits);
    return unpackSnapshot(atomic_fetch_or(&f->field, watched) | watched);
}
bool VersionedField_tryUpdateWatched(VersionedField *f, VersionedSnapshot expected, uint32_t value)
{
    ASSERT(expected.version & isWatchedBit);
    uint64_t bits = packSnapshot(expected);
    return atomic_compare_exchange_strong_explicit(&f->field, &bits, packSnapshot((VersionedSnapshot){ value, expected.version + softVersionStep }), memory_order_relaxed, memory_order_relaxed);
}
void VersionedField_minimize(VersionedField *f, uint32_t value)
{
    uint64_t bits = atomic_load_explicit(&f->field, memory_order_relaxed);
    for (;;) {
        VersionedSnapshot now = unpackSnapshot(bits);
        bool isWatched = now.version & isWatchedBit;
        if (!isWatched && now.value <= value)
            return;
        VersionedSnapshot next = { now.value < value ? now.value : value, now.version + isWatched };
        if (atomic_compare_exchange_weak_explicit(&f->field, &bits, packSnapshot(next), memory_order_relaxed, memory_order_relaxed))
            return;
    }
}
void VersionedField_set(VersionedField *f, uint32_t value)
{
    uint64_t bits = atomic_load_explicit(&f->field, memory_order_relaxed);
    while (!atomic_compare_exchange_weak_explicit(&f->field, &bits, packSnapshot((VersionedSnapshot){ value, (unpackSnapshot(bits).version | isWatchedBit) + 1 }), memory_order_relaxed,
        memory_order_relaxed)) {
    }
}

BlockDirectory *BlockDirectory_create(size_t cellSize, Subspace *subspace)
{
    BlockDirectory *d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    d->cellSize = (uint32_t)cellSize;
    d->subspace = subspace;
    d->destruction = subspace->heapCellType->destruction;
    d->cellKind = subspace->heapCellType->cellKind;
    return d;
}
void BlockDirectory_destroy(BlockDirectory *d)
{
    free(d->blocks);
    free(d->freeBlockIndices);
    free(d->segments);
    free(d);
}

typedef enum BitSet { BitSet_canAllocate, BitSet_stealable, BitSet_unswept } BitSet;
static inline uint32_t wordOf(const BlockDirectorySegment *s, BlockDirectoryBit bit) { return __atomic_load_n(&s->data[bit], __ATOMIC_RELAXED); }
/// A block that is empty but may still owe its owner a round of destructors is not for others.
static inline uint32_t stealableWord(const BlockDirectorySegment *s) { return wordOf(s, Block_empty) & ~wordOf(s, Block_destructible); }
static inline __attribute__((always_inline)) uint32_t findNotInUse(const BlockDirectory *d, BitSet set, uint32_t from)
{
    for (uint32_t i = from / 32, end = (d->blockCapacity + 31) / 32; i < end; i++) {
        const BlockDirectorySegment *s = &d->segments[i];
        uint32_t word = 0;
        switch (set) {
        case BitSet_canAllocate: word = wordOf(s, Block_canAllocate); break;
        case BitSet_stealable: word = stealableWord(s); break;
        case BitSet_unswept: word = wordOf(s, Block_unswept); break;
        }
        word &= ~wordOf(s, Block_inUse);
        if (i == from / 32)
            word &= ~UINT32_C(0) << from % 32;
        if (word)
            return i * 32 + (uint32_t)__builtin_ctz(word);
    }
    return UINT32_MAX;
}
uint32_t BlockDirectory_findBit(const BlockDirectory *d, BlockDirectoryBit bit, uint32_t from)
{
    for (uint32_t i = from / 32, end = (d->blockCapacity + 31) / 32; i < end; i++) {
        uint32_t word = wordOf(&d->segments[i], bit);
        if (i == from / 32)
            word &= ~UINT32_C(0) << from % 32;
        if (word)
            return i * 32 + (uint32_t)__builtin_ctz(word);
    }
    return UINT32_MAX;
}
static bool isStealable(const BlockDirectory *d, uint32_t index) { return stealableWord(&d->segments[index / 32]) >> index % 32 & 1; }
static void releaseInUse(BlockDirectory *d, uint32_t index)
{
    __atomic_fetch_and(&d->segments[index / 32].data[Block_inUse], ~(UINT32_C(1) << index % 32), __ATOMIC_RELEASE);
}
static void releaseAndNoteIfStealable(BlockDirectory *d, uint32_t index)
{
    bool stealable = isStealable(d, index);
    releaseInUse(d, index);
    if (!stealable)
        return;
    atomic_thread_fence(memory_order_seq_cst);
    VersionedField_minimize(&d->emptyCursor, index);
    AlignedMemoryAllocator_addDirectoryWithEmptyBlocks(d->subspace->alignedMemoryAllocator, d);
}

MarkedBlockHandle *BlockDirectory_findEmptyBlockToSteal(BlockDirectory *d)
{
    MarkedBlockHandle *result = NULL;
    MutateGrowLock_mutateLock(&d->bitvectorLock);
    VersionedSnapshot watched = VersionedField_watch(&d->emptyCursor);
    for (uint32_t cursor = watched.value;; cursor++) {
        cursor = findNotInUse(d, BitSet_stealable, cursor);
        if (cursor >= d->blockCount) {
            VersionedField_tryUpdateWatched(&d->emptyCursor, watched, d->blockCount);
            break;
        }
        if (!BlockDirectory_claimInUse(d, cursor))
            continue;
        if (isStealable(d, cursor)) {
            VersionedField_tryUpdateWatched(&d->emptyCursor, watched, cursor);
            result = d->blocks[cursor].handle;
            break;
        }
        releaseInUse(d, cursor);
    }
    MutateGrowLock_mutateUnlock(&d->bitvectorLock);
    return result;
}

MarkedBlockHandle *BlockDirectory_findBlockForAllocation(BlockDirectory *d, LocalAllocator *allocator)
{
    MarkedBlockHandle *result = NULL;
    MutateGrowLock_mutateLock(&d->bitvectorLock);
    for (;;) {
        uint32_t index = findNotInUse(d, BitSet_canAllocate, allocator->allocationCursor);
        if (index >= d->blockCount) {
            allocator->allocationCursor = d->blockCount;
            break;
        }
        allocator->allocationCursor = index + 1;
        if (!BlockDirectory_claimInUse(d, index))
            continue;
        if (!BlockDirectory_is(d, Block_canAllocate, index)) {
            releaseInUse(d, index);
            continue;
        }
        __builtin_prefetch(d->blocks[index].block);
        BlockDirectory_setIs(d, Block_canAllocate, index, false);
        result = d->blocks[index].handle;
        break;
    }
    MutateGrowLock_mutateUnlock(&d->bitvectorLock);
    return result;
}

MarkedBlockHandle *BlockDirectory_tryAllocateBlock(BlockDirectory *d)
{
    MarkedSpace *space = d->subspace->space;
    if (!BlockDirectory_tryReserveBlock(d) || !MarkedBlockSet_tryReserveBlock(&space->blocks))
        return NULL;
    MarkedBlockHandle *h = MarkedBlock_tryCreate(space->vm, d->subspace->alignedMemoryAllocator);
    if (!h)
        return NULL;
    space->capacity += blockSize;
    MarkedBlockSet_add(&space->blocks, h->block);
    return h;
}

static bool reserveBlockLocked(BlockDirectory *d)
{
    if (d->freeBlockIndexCount || d->blockCount < d->blockCapacity)
        return true;
    uint32_t capacity = d->blockCount + d->blockCount / 4 + 1;
    if (capacity <= d->blockCount || capacity > UINT32_MAX - 31)
        return false;
    if (capacity < 16)
        capacity = 16;
    uint32_t oldSegments = (d->blockCapacity + 31) / 32, segments = (capacity + 31) / 32;
    BlockOfDirectory *blocks = realloc(d->blocks, capacity * sizeof *blocks);
    if (!blocks)
        return false;
    d->blocks = blocks;
    uint32_t *indices = realloc(d->freeBlockIndices, capacity * sizeof *indices);
    if (!indices)
        return false;
    d->freeBlockIndices = indices;
    d->freeBlockIndexCapacity = capacity;
    if (segments > oldSegments) {
        BlockDirectorySegment *bits = realloc(d->segments, segments * sizeof *bits);
        if (!bits)
            return false;
        d->segments = bits;
        memset(bits + oldSegments, 0, (segments - oldSegments) * sizeof *bits);
    }
    d->blockCapacity = capacity;
    return true;
}

bool BlockDirectory_tryReserveBlock(BlockDirectory *d)
{
    MutateGrowLock_growLock(&d->bitvectorLock);
    bool result = reserveBlockLocked(d);
    MutateGrowLock_growUnlock(&d->bitvectorLock);
    return result;
}

void BlockDirectory_addBlock(BlockDirectory *d, MarkedBlockHandle *block)
{
    MutateGrowLock_growLock(&d->bitvectorLock);
    if (!reserveBlockLocked(d))
        crashBecauseMemoryIsExhausted("a directory of blocks");
    uint32_t index = d->freeBlockIndexCount ? d->freeBlockIndices[--d->freeBlockIndexCount] : d->blockCount++;
    d->blocks[index] = (BlockOfDirectory){ block, block->block };
    for (uint32_t bit = 0; bit < numberOfBlockDirectoryBits; bit++)
        ASSERT(!BlockDirectory_is(d, bit, index));
    MarkedBlockHandle_didAddToDirectory(block, d, index);
    BlockDirectory_setIs(d, Block_inUse, index, true);
    BlockDirectory_setIs(d, Block_live, index, true);
    BlockDirectory_setIs(d, Block_empty, index, true);
    MutateGrowLock_growUnlock(&d->bitvectorLock);
}

void BlockDirectory_removeBlock(BlockDirectory *d, MarkedBlockHandle *block, bool willDeleteBlock)
{
    uint32_t index = block->index;
    MutateGrowLock_growLock(&d->bitvectorLock);
    ASSERT(block->directory == d && d->blocks[index].handle == block && BlockDirectory_is(d, Block_inUse, index));
    d->blocks[index] = (BlockOfDirectory){ 0 };
    ASSERT(d->freeBlockIndexCount < d->freeBlockIndexCapacity);
    d->freeBlockIndices[d->freeBlockIndexCount++] = index;
    for (uint32_t bit = 0; bit < numberOfBlockDirectoryBits; bit++)
        BlockDirectory_setIs(d, bit, index, false);
    if (!willDeleteBlock)
        MarkedBlockHandle_didRemoveFromDirectory(block);
    MutateGrowLock_growUnlock(&d->bitvectorLock);
}

void BlockDirectory_didFinishUsingBlockLocked(BlockDirectory *d, MarkedBlockHandle *block)
{
    RELEASE_ASSERT(BlockDirectory_is(d, Block_inUse, block->index));
    releaseAndNoteIfStealable(d, block->index);
}
void BlockDirectory_didFinishUsingBlock(BlockDirectory *d, MarkedBlockHandle *block)
{
    MutateGrowLock_mutateLock(&d->bitvectorLock);
    BlockDirectory_didFinishUsingBlockLocked(d, block);
    MutateGrowLock_mutateUnlock(&d->bitvectorLock);
}

static void assertNothingInUse(const BlockDirectory *d)
{
    if (ASSERT_ENABLED && BlockDirectory_findBit(d, Block_inUse, 0) != UINT32_MAX) {
        BlockDirectory_dumpBits(d, stderr);
        Heap_crash(__FILE__, __LINE__, "a block is in use");
    }
}

void BlockDirectory_stopAllocating(BlockDirectory *d)
{
    for (LocalAllocator *a = d->localAllocators; a; a = a->next)
        LocalAllocator_stopAllocating(a);
    assertNothingInUse(d);
}
void BlockDirectory_resumeAllocating(BlockDirectory *d)
{
    for (LocalAllocator *a = d->localAllocators; a; a = a->next)
        LocalAllocator_resumeAllocating(a);
}
void BlockDirectory_stopAllocatingForGood(BlockDirectory *d)
{
    for (LocalAllocator *a = d->localAllocators; a; a = a->next)
        LocalAllocator_stopAllocatingForGood(a);
    Lock_lock(&d->localAllocatorsLock);
    d->localAllocators = NULL;
    Lock_unlock(&d->localAllocatorsLock);
}

static uint32_t segmentCount(const BlockDirectory *d) { return (d->blockCapacity + 31) / 32; }
void BlockDirectory_prepareForAllocation(BlockDirectory *d)
{
    for (LocalAllocator *a = d->localAllocators; a; a = a->next)
        LocalAllocator_prepareForAllocation(a);
    VersionedField_set(&d->unsweptCursor, 0);
    VersionedField_set(&d->emptyCursor, 0);
    assertNothingInUse(d);
    bool hasStealable = false;
    for (uint32_t i = 0; i < segmentCount(d); i++) {
        hasStealable |= stealableWord(&d->segments[i]) != 0;
        d->segments[i].data[Block_eden] = 0;
    }
    if (hasStealable)
        AlignedMemoryAllocator_addDirectoryWithEmptyBlocks(d->subspace->alignedMemoryAllocator, d);
}
void BlockDirectory_lastChanceToFinalize(BlockDirectory *d)
{
    for (uint32_t i = 0; (i = BlockDirectory_findBit(d, Block_live, i)) < d->blockCount; i++)
        MarkedBlockHandle_lastChanceToFinalize(d->blocks[i].handle);
}

/// Marks stay after an eden collection, and so does what they say of a block.
void BlockDirectory_beginMarkingForFullCollection(BlockDirectory *d)
{
    for (uint32_t i = 0; i < segmentCount(d); i++)
        d->segments[i].data[Block_markingNotEmpty] = d->segments[i].data[Block_markingRetired] = 0;
}
void BlockDirectory_endMarking(BlockDirectory *d)
{
    assertNothingInUse(d);
    for (uint32_t i = 0; i < segmentCount(d); i++) {
        uint32_t *data = d->segments[i].data;
        data[Block_allocated] = 0;
        data[Block_empty] = data[Block_live] & ~data[Block_markingNotEmpty];
        data[Block_canAllocate] = data[Block_live] & ~data[Block_markingRetired];
        data[Block_unswept] |= d->subspace->space->collectionScope == CollectionScope_Eden ? data[Block_eden] : data[Block_live];
        if (d->destruction == NeedsDestruction)
            data[Block_destructible] = data[Block_live];
    }
}
void BlockDirectory_snapshotUnswept(BlockDirectory *d, CollectionScope scope)
{
    for (uint32_t i = 0; i < segmentCount(d); i++) {
        uint32_t *data = d->segments[i].data;
        data[Block_unswept] = scope == CollectionScope_Eden ? data[Block_unswept] | data[Block_eden] : data[Block_live];
    }
}

static MarkedBlockHandle *findBlockToSweepFrom(BlockDirectory *d, uint32_t *cursor)
{
    MarkedBlockHandle *result = NULL;
    MutateGrowLock_mutateLock(&d->bitvectorLock);
    for (;; ++*cursor) {
        *cursor = findNotInUse(d, BitSet_unswept, *cursor);
        if (*cursor >= d->blockCount) {
            *cursor = d->blockCount;
            break;
        }
        if (!BlockDirectory_claimInUse(d, *cursor))
            continue;
        if (BlockDirectory_is(d, Block_unswept, *cursor)) {
            result = d->blocks[*cursor].handle;
            break;
        }
        releaseAndNoteIfStealable(d, *cursor);
    }
    MutateGrowLock_mutateUnlock(&d->bitvectorLock);
    return result;
}
MarkedBlockHandle *BlockDirectory_findBlockToSweep(BlockDirectory *d)
{
    VersionedSnapshot watched = VersionedField_watch(&d->unsweptCursor);
    uint32_t cursor = watched.value;
    MarkedBlockHandle *block = findBlockToSweepFrom(d, &cursor);
    VersionedField_tryUpdateWatched(&d->unsweptCursor, watched, cursor);
    return block;
}
void BlockDirectory_sweepAll(BlockDirectory *d)
{
    uint32_t cursor = 0;
    for (MarkedBlockHandle *block; (block = findBlockToSweepFrom(d, &cursor)); cursor++) {
        MarkedBlockHandle_sweep(block, NULL);
        BlockDirectory_didFinishUsingBlock(d, block);
    }
}
void BlockDirectory_shrink(BlockDirectory *d)
{
    for (uint32_t index = 0; (index = findNotInUse(d, BitSet_stealable, index)) < d->blockCount; index++) {
        if (!BlockDirectory_claimInUse(d, index))
            continue;
        if (!isStealable(d, index) || BlockDirectory_is(d, Block_unswept, index) || d->blocks[index].handle->weakSet.head) {
            releaseInUse(d, index);
            continue;
        }
        MarkedSpace_freeBlock(d->subspace->space, d->blocks[index].handle);
    }
}

bool BlockDirectory_isFreeListedCell(BlockDirectory *d, const void *cell)
{
    bool result = false;
    Lock_lock(&d->localAllocatorsLock);
    for (LocalAllocator *a = d->localAllocators; a && !result; a = a->next)
        if (a->currentBlock) {
            const FreeList *list = &a->freeList;
#ifdef HEAP_POISON
            if (a->isHidden)
                list = &a->hidden;
#endif
            for (FreeListIterator i = { 0 }; FreeList_nextInterval(list, &i);)
                result |= (const char *)cell >= i.start && (const char *)cell < i.end && !((size_t)((const char *)cell - i.start) % list->cellSize);
        }
    Lock_unlock(&d->localAllocatorsLock);
    return result;
}

void BlockDirectory_dumpBits(const BlockDirectory *d, FILE *out)
{
    static const char *const names[numberOfBlockDirectoryBits] = {
        "live", "empty", "allocated", "canAllocate", "destructible", "eden", "unswept", "inUse", "markingNotEmpty", "markingRetired",
    };
    fprintf(out, "%s, cells of %u bytes, %u blocks\n", d->subspace->name, d->cellSize, d->blockCount);
    for (uint32_t bit = 0; bit < numberOfBlockDirectoryBits; bit++) {
        fprintf(out, "    %-16s", names[bit]);
        for (uint32_t i = 0; i < d->blockCount; i++)
            fputc(BlockDirectory_is(d, bit, i) ? '1' : '-', out);
        fputc('\n', out);
    }
}
