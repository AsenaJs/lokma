/// Memory for blocks and large cells, and which directories have blocks to give away. The lists follow heap/AlignedMemoryAllocator.cpp (BSD).
///
/// The malloc of WebKit has a heap of its own for blocks, where one lies beside the other. That of glibc does not: 64 MB of blocks from posix_memalign() take 98 MB [M]. So blocks are cut here from
/// regions of 1 MB. A free one gives its pages back at once, and a region goes when all of it is free.
#include "MarkedSpace.h"
#include <sys/mman.h>

enum { blocksPerRegion = 64, regionSize = blocksPerRegion * blockSize };
struct BlockRegion {
    BlockRegion *next, *prev;
    char *memory;
    uint64_t freeBlocks;
};

static BlockRegion **listOfRegions(AlignedMemoryAllocator *a, bool hasRoom) { return hasRoom ? &a->regionsWithRoom : &a->fullRegions; }
static void linkRegion(AlignedMemoryAllocator *a, BlockRegion *r)
{
    BlockRegion **first = listOfRegions(a, r->freeBlocks != 0);
    r->prev = NULL;
    r->next = *first;
    if (r->next)
        r->next->prev = r;
    *first = r;
}
static void unlinkRegion(AlignedMemoryAllocator *a, BlockRegion *r, bool hadRoom)
{
    if (r->prev)
        r->prev->next = r->next;
    else
        *listOfRegions(a, hadRoom) = r->next;
    if (r->next)
        r->next->prev = r->prev;
}

static void *tryAllocateBlock(AlignedMemoryAllocator *a, void **owner)
{
    BlockRegion *r = a->regionsWithRoom;
    if (!r) {
        void *memory;
        r = malloc(sizeof *r);
        if (!r)
            return NULL;
        if (posix_memalign(&memory, blockSize, regionSize)) {
            free(r);
            return NULL;
        }
        *r = (BlockRegion){ .memory = memory, .freeBlocks = ~UINT64_C(0) };
        linkRegion(a, r);
    }
    uint32_t index = (uint32_t)__builtin_ctzll(r->freeBlocks);
    r->freeBlocks &= r->freeBlocks - 1;
    if (!r->freeBlocks) {
        unlinkRegion(a, r, true);
        linkRegion(a, r);
    }
    *owner = r;
    return r->memory + index * blockSize;
}
static void freeBlock(AlignedMemoryAllocator *a, char *block, void *owner)
{
    BlockRegion *r = owner;
    bool hadRoom = r->freeBlocks != 0;
    uint64_t bit = UINT64_C(1) << (size_t)(block - r->memory) / blockSize;
    RELEASE_ASSERT(!(r->freeBlocks & bit));
    r->freeBlocks |= bit;
    if (r->freeBlocks == ~UINT64_C(0)) {
        unlinkRegion(a, r, hadRoom);
        free(r->memory);
        free(r);
        return;
    }
    madvise(block, blockSize, MADV_DONTNEED);
    if (!hadRoom) {
        unlinkRegion(a, r, false);
        linkRegion(a, r);
    }
}

void AlignedMemoryAllocator_initialize(AlignedMemoryAllocator *a)
{
    *a = (AlignedMemoryAllocator){ .tryAllocateBlock = tryAllocateBlock, .freeBlock = freeBlock, .tryAllocateMemory = malloc, .tryReallocateMemory = realloc, .freeMemory = free };
}

void AlignedMemoryAllocator_addDirectoryWithEmptyBlocks(AlignedMemoryAllocator *a, BlockDirectory *d)
{
    ASSERT(d->subspace->alignedMemoryAllocator == a);
    if (atomic_load_explicit(&d->isOnEmptyBlocksList, memory_order_relaxed))
        return;
    Lock_lock(&a->directoriesWithEmptyBlocksLock);
    if (!atomic_load_explicit(&d->isOnEmptyBlocksList, memory_order_relaxed)) {
        atomic_store_explicit(&d->isOnEmptyBlocksList, true, memory_order_relaxed);
        d->nextDirectoryWithEmptyBlocks = a->firstDirectoryWithEmptyBlocks;
        a->firstDirectoryWithEmptyBlocks = d;
    }
    Lock_unlock(&a->directoriesWithEmptyBlocksLock);
}
static BlockDirectory *takeDirectoryWithEmptyBlocks(AlignedMemoryAllocator *a)
{
    Lock_lock(&a->directoriesWithEmptyBlocksLock);
    BlockDirectory *d = a->firstDirectoryWithEmptyBlocks;
    if (d) {
        a->firstDirectoryWithEmptyBlocks = d->nextDirectoryWithEmptyBlocks;
        d->nextDirectoryWithEmptyBlocks = NULL;
        atomic_store_explicit(&d->isOnEmptyBlocksList, false, memory_order_relaxed);
    }
    Lock_unlock(&a->directoriesWithEmptyBlocksLock);
    return d;
}
/// A directory leaves the list before it is searched, so that it can come back on its own when it gets a block meanwhile.
MarkedBlockHandle *AlignedMemoryAllocator_findEmptyBlockToSteal(AlignedMemoryAllocator *a)
{
    for (BlockDirectory *d; (d = takeDirectoryWithEmptyBlocks(a));) {
        MarkedBlockHandle *block = BlockDirectory_findEmptyBlockToSteal(d);
        if (block) {
            AlignedMemoryAllocator_addDirectoryWithEmptyBlocks(a, d);
            return block;
        }
    }
    return NULL;
}
