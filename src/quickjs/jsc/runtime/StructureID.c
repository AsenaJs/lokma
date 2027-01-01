/// The reservation in which all structures of the process lie, so that 32 bits name one. After heap/StructureAlignedMemoryAllocator.cpp and runtime/StructureID.h (two-clause BSD).
#include "StructureInternals.h"
#include <pthread.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

uintptr_t startOfStructureHeap, structureIDBase;
size_t sizeOfStructureHeap;

static pthread_mutex_t StructureID_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t *StructureID_usedBlocks;
static size_t StructureID_blockCount, StructureID_firstWordWithRoom;

#if defined(_WIN32)
static void *StructureID_tryReserveUncommittedAligned(size_t size, uintptr_t forcedStart)
{
    if (forcedStart) {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        size_t granularity = info.dwAllocationGranularity ? info.dwAllocationGranularity : 65536;
        uintptr_t base = forcedStart & ~(uintptr_t)(granularity - 1);
        size_t total = (size_t)(forcedStart - base) + size;
        void *result = VirtualAlloc((void *)base, total, MEM_RESERVE, PAGE_READWRITE);
        if (result == (void *)base)
            return (void *)forcedStart;
        if (result)
            VirtualFree(result, 0, MEM_RELEASE);
        return NULL;
    }
    void *wide = VirtualAlloc(NULL, size * 2, MEM_RESERVE, PAGE_READWRITE);
    if (!wide)
        return NULL;
    uintptr_t start = ((uintptr_t)wide + size - 1) & ~(uintptr_t)(size - 1);
    VirtualFree(wide, 0, MEM_RELEASE);
    return VirtualAlloc((void *)start, size, MEM_RESERVE, PAGE_READWRITE);
}
static bool StructureID_commitBlock(void *block) { return VirtualAlloc(block, blockSize, MEM_COMMIT, PAGE_READWRITE) != NULL; }
static void StructureID_decommitBlock(void *block) { RELEASE_ASSERT(VirtualFree(block, blockSize, MEM_DECOMMIT)); }
#else
#if !defined(MAP_NORESERVE)
#define MAP_NORESERVE 0
#endif
static void *StructureID_tryReserveUncommittedAligned(size_t size, uintptr_t forcedStart)
{
    size_t wide = forcedStart ? size : size * 2;
    void *hint = (void *)forcedStart;
    char *result = mmap(hint, wide, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (result == MAP_FAILED)
        return NULL;
    if (forcedStart) {
        if (result == hint)
            return result;
        munmap(result, wide);
        return NULL;
    }
    char *start = (char *)(((uintptr_t)result + size - 1) & ~(uintptr_t)(size - 1));
    if (start != result)
        munmap(result, (size_t)(start - result));
    if (start + size != result + wide)
        munmap(start + size, (size_t)(result + wide - (start + size)));
    return start;
}
static bool StructureID_commitBlock(void *block) { return !mprotect(block, blockSize, PROT_READ | PROT_WRITE); }
static void StructureID_decommitBlock(void *block)
{
    RELEASE_ASSERT(mmap(block, blockSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) == block);
}
#endif

void StructureMemoryManager_initialize(size_t preferredSize, uintptr_t forcedStart)
{
    pthread_mutex_lock(&StructureID_lock);
    if (!startOfStructureHeap) {
        size_t size = preferredSize ? preferredSize : (size_t)4 << 30;
        RELEASE_ASSERT(size >= 2 * blockSize && !(size & (size - 1)) && size - 1 <= UINT32_MAX);
        if (forcedStart) {
            RELEASE_ASSERT(!(forcedStart & (blockSize - 1)));
            while (size > 2 * blockSize && (forcedStart & (size - 1)))
                size /= 2;
        }
        for (unsigned i = 0; i < 8 && size >= 2 * blockSize; i++, size /= 2) {
            if (forcedStart && (forcedStart & (size - 1)))
                continue;
            startOfStructureHeap = (uintptr_t)StructureID_tryReserveUncommittedAligned(size, forcedStart);
            if (startOfStructureHeap)
                break;
        }
        if (!startOfStructureHeap)
            crashBecauseMemoryIsExhausted("the addresses of structures");
        RELEASE_ASSERT(!(startOfStructureHeap & (size - 1)));
        sizeOfStructureHeap = size;
        structureIDBase = startOfStructureHeap & ~(uintptr_t)UINT32_MAX;
        StructureID_blockCount = size / blockSize;
        StructureID_usedBlocks = fastZeroedMalloc((StructureID_blockCount + 63) / 64 * sizeof *StructureID_usedBlocks);
        StructureID_usedBlocks[0] = 1;
        for (size_t i = StructureID_blockCount; i % 64; i++)
            StructureID_usedBlocks[i / 64] |= UINT64_C(1) << i % 64;
    }
    pthread_mutex_unlock(&StructureID_lock);
}

void *StructureMemoryManager_tryMallocStructureBlock(void)
{
    pthread_mutex_lock(&StructureID_lock);
    void *block = NULL;
    for (size_t words = (StructureID_blockCount + 63) / 64; StructureID_firstWordWithRoom < words; StructureID_firstWordWithRoom++) {
        uint64_t room = ~StructureID_usedBlocks[StructureID_firstWordWithRoom];
        if (!room)
            continue;
        size_t index = StructureID_firstWordWithRoom * 64 + (size_t)__builtin_ctzll(room);
        block = (void *)(startOfStructureHeap + index * blockSize);
        if (StructureID_commitBlock(block))
            StructureID_usedBlocks[index / 64] |= UINT64_C(1) << index % 64;
        else
            block = NULL;
        break;
    }
    pthread_mutex_unlock(&StructureID_lock);
    return block;
}

void StructureMemoryManager_freeStructureBlock(void *block)
{
    size_t index = ((uintptr_t)block - startOfStructureHeap) / blockSize;
    RELEASE_ASSERT((uintptr_t)block >= startOfStructureHeap && index && index < StructureID_blockCount && !((uintptr_t)block & (blockSize - 1)));
    pthread_mutex_lock(&StructureID_lock);
    RELEASE_ASSERT(StructureID_usedBlocks[index / 64] >> index % 64 & 1);
    StructureID_decommitBlock(block);
    StructureID_usedBlocks[index / 64] &= ~(UINT64_C(1) << index % 64);
    if (index / 64 < StructureID_firstWordWithRoom)
        StructureID_firstWordWithRoom = index / 64;
    pthread_mutex_unlock(&StructureID_lock);
}
