#ifndef LOKMA_MARKED_SPACE_H
#define LOKMA_MARKED_SPACE_H

#include "layout.h"
#ifdef HEAP_POISON
#include "Poison.h"
#include <sanitizer/asan_interface.h>
#endif
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MarkedSpace MarkedSpace;
typedef struct WeakBlock WeakBlock;
typedef struct BlockRegion BlockRegion;
typedef struct AlignedMemoryAllocator AlignedMemoryAllocator;

enum {
    firstPayloadRegionAtom = headerSize / atomSize,
    payloadSize = blockSize - headerSize,
    numberOfPayloadAtoms = payloadSize / atomSize,
    numSizeClasses = largeCutoff / atomSize + 1,
    halfAlignment = atomSize / 2,
    cacheLineAdjustment = atomSize
};

static inline size_t sizeClassToIndex(size_t size)
{
    return size / atomSize + (size % atomSize != 0);
}

static inline HeapVersion MarkedSpace_nextVersion(HeapVersion version)
{
    return version == UINT32_MAX ? initialVersion : version + 1;
}

typedef struct ListNode {
    struct ListNode *next, *prev;
} ListNode;

static inline void List_initialize(ListNode *list)
{
    list->next = list->prev = list;
}

static inline bool ListNode_isOnList(const ListNode *node)
{
    return node->next != NULL;
}

static inline void ListNode_remove(ListNode *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->next = node->prev = NULL;
}

static inline void List_append(ListNode *list, ListNode *node)
{
    node->prev = list->prev;
    node->next = list;
    list->prev->next = node;
    list->prev = node;
}

typedef struct WeakSet {
    ListNode node;
    VM *vm;
    WeakBlock *head, *tail, *currentBlock, *nextAllocator;
} WeakSet;

typedef struct PreciseAllocation {
    ListNode node;
    WeakSet weakSet;
    Subspace *subspace;
    size_t cellSize;
    uint32_t indexInSpace;
    uint8_t adjustment;
    bool hasValidCell, isNewlyAllocated;
    _Atomic bool isMarked;
} PreciseAllocation;

enum { PreciseAllocation_headerSize = (sizeof(PreciseAllocation) + atomSize - 1) / atomSize * atomSize };

static inline void *PreciseAllocation_cell(const PreciseAllocation *allocation)
{
    return (char *)allocation + PreciseAllocation_headerSize;
}

static inline PreciseAllocation *PreciseAllocation_fromCell(const void *cell)
{
    return (PreciseAllocation *)((char *)cell - PreciseAllocation_headerSize);
}

static inline bool PreciseAllocation_isMarked(const PreciseAllocation *allocation)
{
    return atomic_load_explicit(&allocation->isMarked, memory_order_relaxed);
}

static inline bool PreciseAllocation_isLive(const PreciseAllocation *allocation)
{
    return allocation->isNewlyAllocated || PreciseAllocation_isMarked(allocation);
}

typedef struct JSDestructibleObject {
    JSObject object;
    const ClassInfo *classInfo;
} JSDestructibleObject;

typedef struct HeapCellType {
    uint8_t destruction, cellKind;
    bool isSweptLast;
    void (*destroy)(VM *, JSCell *);
} HeapCellType;

typedef bool HeapCellFunctor(void *, void *, uint8_t);
typedef enum HeapGrowth { HeapGrowth_No, HeapGrowth_Yes, HeapGrowth_Collected } HeapGrowth;
typedef enum SubspaceKind { SubspaceKind_CompleteSubspace, SubspaceKind_IsoSubspace } SubspaceKind;

struct AlignedMemoryAllocator {
    void *(*tryAllocateBlock)(AlignedMemoryAllocator *, void **);
    void (*freeBlock)(AlignedMemoryAllocator *, char *, void *);
    void *(*tryAllocateMemory)(size_t);
    void *(*tryReallocateMemory)(void *, size_t);
    void (*freeMemory)(void *);
    BlockRegion *regionsWithRoom, *fullRegions;
    BlockDirectory *firstDirectoryWithEmptyBlocks;
    Lock directoriesWithEmptyBlocksLock;
};

struct Subspace {
    MarkedSpace *space;
    const HeapCellType *heapCellType;
    AlignedMemoryAllocator *alignedMemoryAllocator;
    const char *name;
    SubspaceKind kind;
    ListNode preciseAllocations;
    Subspace *nextSubspace;
    BlockDirectory *firstDirectory;
};

typedef struct CompleteSubspace {
    Subspace base;
    LocalAllocator *allocatorForSizeStep[numSizeClasses];
} CompleteSubspace;

typedef struct IsoSubspace {
    Subspace base;
    BlockDirectory *directory;
    LocalAllocator localAllocator;
} IsoSubspace;

typedef struct MarkedBlockSet {
    MarkedBlockHeader **table;
    uintptr_t filter;
    uint32_t size, capacity, removed;
} MarkedBlockSet;

struct MarkedSpace {
    VM *vm;
    HeapVersion markingVersion, newlyAllocatedVersion;
    CollectionScope collectionScope;
    bool isIterating, isSweeping, isMarking;
    Lock directoryLock;
    BlockDirectory *firstDirectory, *lastDirectory, *firstDirectorySweptLast, *directoryToSweep;
    Subspace *firstSubspace;
    MarkedBlockSet blocks;
    size_t capacity;
    PreciseAllocation **preciseAllocations;
    uint32_t preciseAllocationCount, preciseAllocationCapacity;
    uint32_t preciseAllocationsNurseryOffset, preciseAllocationsOffsetForThisCollection, preciseAllocationsOffsetForSweep;
    ListNode activeWeakSets, newActiveWeakSets;
    uint64_t random[2];
    AlignedMemoryAllocator defaultAllocator;
    HeapCellType cellTypes[5];
    CompleteSubspace subspaces[5];
#ifdef HEAP_POISON
    PoisonState *poison;
#endif
};

enum { noBlockIndex = UINT32_MAX, endAtom = atomsPerBlock };

struct MarkedBlockHandle {
    MarkedBlockHeader *block;
    BlockDirectory *directory;
    AlignedMemoryAllocator *alignedMemoryAllocator;
    void *memoryOwner;
    WeakSet weakSet;
    uint32_t index, startAtom, atomsPerCell;
    uint8_t destruction, cellKind;
    bool isFreeListed;
};

typedef struct MutateGrowLock { _Atomic int32_t state; } MutateGrowLock;
typedef struct VersionedField { _Atomic uint64_t field; } VersionedField;
typedef struct VersionedSnapshot { uint32_t value, version; } VersionedSnapshot;
typedef struct BlockOfDirectory { MarkedBlockHandle *handle; MarkedBlockHeader *block; } BlockOfDirectory;
typedef enum BlockDirectoryBit {
    Block_live, Block_empty, Block_allocated, Block_canAllocate, Block_destructible,
    Block_eden, Block_unswept, Block_inUse, Block_markingNotEmpty, Block_markingRetired,
    numberOfBlockDirectoryBits
} BlockDirectoryBit;
typedef struct BlockDirectorySegment { uint32_t data[numberOfBlockDirectoryBits]; } BlockDirectorySegment;

struct BlockDirectory {
    Subspace *subspace;
    BlockDirectory *nextDirectory, *nextDirectoryInSubspace, *nextDirectoryWithEmptyBlocks;
    _Atomic bool isOnEmptyBlocksList;
    uint8_t destruction, cellKind;
    Lock localAllocatorsLock;
    LocalAllocator *localAllocators;
    MutateGrowLock bitvectorLock;
    uint32_t cellSize, blockCount, blockCapacity;
    BlockOfDirectory *blocks;
    BlockDirectorySegment *segments;
    uint32_t *freeBlockIndices;
    uint32_t freeBlockIndexCount, freeBlockIndexCapacity;
    VersionedField emptyCursor, unsweptCursor;
};

#ifndef ASSERT_ENABLED
#ifdef NDEBUG
#define ASSERT_ENABLED 0
#else
#define ASSERT_ENABLED 1
#endif
#endif
#ifndef RELEASE_ASSERT
#define RELEASE_ASSERT(condition) ((condition) ? (void)0 : Heap_crash(__FILE__, __LINE__, #condition))
#endif
#ifndef ASSERT
#define ASSERT(condition) RELEASE_ASSERT(!ASSERT_ENABLED || (condition))
#endif

MarkedSpace *Heap_objectSpace(VM *vm);
void Heap_didAllocate(VM *vm, size_t bytes);
void Heap_didAllocateBlock(VM *vm, size_t bytes);
void Heap_didFreeBlock(VM *vm, size_t bytes);
bool Heap_isDeferred(VM *vm);
HeapGrowth Heap_mayGrow(VM *vm, size_t bytes, AllocationFailureMode mode, bool hasCollected);
void WeakSet_sweep(WeakSet *set);
void WeakSet_shrink(WeakSet *set);
void WeakSet_lastChanceToFinalize(WeakSet *set);
bool WeakSet_isEmpty(const WeakSet *set);

void AlignedMemoryAllocator_initialize(AlignedMemoryAllocator *a);
void AlignedMemoryAllocator_addDirectoryWithEmptyBlocks(AlignedMemoryAllocator *a, BlockDirectory *d);
MarkedBlockHandle *AlignedMemoryAllocator_findEmptyBlockToSteal(AlignedMemoryAllocator *a);

void MutateGrowLock_mutateLockSlow(MutateGrowLock *l);
void MutateGrowLock_growLock(MutateGrowLock *l);
void MutateGrowLock_growUnlock(MutateGrowLock *l);
VersionedSnapshot VersionedField_watch(VersionedField *f);
bool VersionedField_tryUpdateWatched(VersionedField *f, VersionedSnapshot expected, uint32_t value);
void VersionedField_minimize(VersionedField *f, uint32_t value);
void VersionedField_set(VersionedField *f, uint32_t value);
BlockDirectory *BlockDirectory_create(size_t cellSize, Subspace *subspace);
void BlockDirectory_destroy(BlockDirectory *d);
uint32_t BlockDirectory_findBit(const BlockDirectory *d, BlockDirectoryBit bit, uint32_t from);
MarkedBlockHandle *BlockDirectory_findEmptyBlockToSteal(BlockDirectory *d);
MarkedBlockHandle *BlockDirectory_findBlockForAllocation(BlockDirectory *d, LocalAllocator *allocator);
MarkedBlockHandle *BlockDirectory_tryAllocateBlock(BlockDirectory *d);
void BlockDirectory_addBlock(BlockDirectory *d, MarkedBlockHandle *block);
void BlockDirectory_removeBlock(BlockDirectory *d, MarkedBlockHandle *block, bool willDeleteBlock);
void BlockDirectory_didFinishUsingBlockLocked(BlockDirectory *d, MarkedBlockHandle *block);
void BlockDirectory_didFinishUsingBlock(BlockDirectory *d, MarkedBlockHandle *block);
void BlockDirectory_stopAllocating(BlockDirectory *d);
void BlockDirectory_resumeAllocating(BlockDirectory *d);
void BlockDirectory_stopAllocatingForGood(BlockDirectory *d);
void BlockDirectory_prepareForAllocation(BlockDirectory *d);
void BlockDirectory_lastChanceToFinalize(BlockDirectory *d);
void BlockDirectory_beginMarkingForFullCollection(BlockDirectory *d);
void BlockDirectory_endMarking(BlockDirectory *d);
void BlockDirectory_snapshotUnswept(BlockDirectory *d, CollectionScope scope);
MarkedBlockHandle *BlockDirectory_findBlockToSweep(BlockDirectory *d);
void BlockDirectory_sweepAll(BlockDirectory *d);
void BlockDirectory_shrink(BlockDirectory *d);
bool BlockDirectory_isFreeListedCell(BlockDirectory *d, const void *cell);
void BlockDirectory_dumpBits(const BlockDirectory *d, FILE *out);

void LocalAllocator_initialize(LocalAllocator *a, BlockDirectory *directory);
void LocalAllocator_prepareForAllocation(LocalAllocator *a);
void LocalAllocator_stopAllocating(LocalAllocator *a);
void LocalAllocator_stopAllocatingForGood(LocalAllocator *a);
void LocalAllocator_resumeAllocating(LocalAllocator *a);

_Noreturn void Heap_crash(const char *file, int line, const char *what);
MarkedBlockHandle *MarkedBlock_tryCreate(VM *vm, AlignedMemoryAllocator *allocator);
void MarkedBlockHandle_destroy(MarkedBlockHandle *h);
void MarkedBlockHandle_didAddToDirectory(MarkedBlockHandle *h, BlockDirectory *directory, uint32_t index);
void MarkedBlockHandle_didRemoveFromDirectory(MarkedBlockHandle *h);
void MarkedBlockHandle_unsweepWithNoNewlyAllocated(MarkedBlockHandle *h);
void MarkedBlockHandle_didConsumeFreeList(MarkedBlockHandle *h);
void MarkedBlockHandle_stopAllocating(MarkedBlockHandle *h, const FreeList *freeList, bool forGood);
void MarkedBlockHandle_resumeAllocating(MarkedBlockHandle *h, FreeList *freeList);
void MarkedBlockHandle_lastChanceToFinalize(MarkedBlockHandle *h);
void MarkedBlock_resetStaleMarks(MarkedBlockHeader *block, HeapVersion markingVersion);
void MarkedBlock_resetNewlyAllocatedForVersionWrap(MarkedBlockHeader *block);
void MarkedBlock_resetMarksForVersionWrap(MarkedBlockHeader *block);
void MarkedBlock_noteMarkedSlow(MarkedBlockHeader *block);
uint32_t MarkedBlock_markCount(MarkedBlockHeader *block);
bool MarkedBlockHandle_isLive(MarkedBlockHandle *h, const void *cell);
void *MarkedBlockHandle_cellAlign(const MarkedBlockHandle *h, const void *p);
bool MarkedBlockHandle_isLiveCell(MarkedBlockHandle *h, const void *p);
void MarkedBlockHandle_sweep(MarkedBlockHandle *h, FreeList *freeList);
size_t HeapCell_cellSize(const void *cell);
Subspace *HeapCell_subspace(const void *cell);
VM *HeapCell_vm(const void *cell);
void HeapCell_notifyNeedsDestruction(const void *cell);

PreciseAllocation *PreciseAllocation_tryCreate(Subspace *subspace, size_t size, uint32_t indexInSpace);
PreciseAllocation *PreciseAllocation_tryReallocate(PreciseAllocation *p, size_t size);
void PreciseAllocation_flip(PreciseAllocation *p);
bool PreciseAllocation_isEmpty(const PreciseAllocation *p);
void PreciseAllocation_sweep(PreciseAllocation *p);
void PreciseAllocation_lastChanceToFinalize(PreciseAllocation *p);
void PreciseAllocation_destroy(PreciseAllocation *p);

size_t MarkedSpace_sizeClassFor(size_t size);
bool MarkedBlockSet_contains(const MarkedBlockSet *s, const void *block);
void MarkedBlockSet_add(MarkedBlockSet *s, MarkedBlockHeader *block);
void MarkedBlockSet_remove(MarkedBlockSet *s, MarkedBlockHeader *block);
void MarkedSpace_initialize(MarkedSpace *s, VM *vm);
uint64_t MarkedSpace_nextRandom(MarkedSpace *s);
void MarkedSpace_addBlockDirectory(MarkedSpace *s, BlockDirectory *d);
void CompleteSubspace_initialize(CompleteSubspace *s, MarkedSpace *space, const char *name, const HeapCellType *type, AlignedMemoryAllocator *allocator);
void IsoSubspace_initialize(IsoSubspace *s, MarkedSpace *space, const char *name, const HeapCellType *type, size_t cellSize, AlignedMemoryAllocator *allocator);
LocalAllocator *CompleteSubspace_allocatorFor(CompleteSubspace *s, size_t size, bool mayCreate);
void *CompleteSubspace_allocateSlow(CompleteSubspace *s, size_t size, AllocationFailureMode mode);
void *CompleteSubspace_reallocatePreciseAllocation(CompleteSubspace *s, void *oldCell, size_t size, AllocationFailureMode mode);
void MarkedSpace_registerPreciseAllocation(MarkedSpace *s, PreciseAllocation *p);
void MarkedSpace_didAllocateInBlock(MarkedSpace *s, MarkedBlockHandle *block);
void MarkedSpace_addActiveWeakSet(MarkedSpace *s, WeakSet *set);
void MarkedSpace_stopAllocating(MarkedSpace *s);
void MarkedSpace_resumeAllocating(MarkedSpace *s);
void MarkedSpace_stopAllocatingForGood(MarkedSpace *s);
void MarkedSpace_willStartIterating(MarkedSpace *s);
void MarkedSpace_didFinishIterating(MarkedSpace *s);
void MarkedSpace_prepareForConservativeScan(MarkedSpace *s, CollectionScope scope);
void MarkedSpace_beginMarking(MarkedSpace *s, CollectionScope scope);
void MarkedSpace_endMarking(MarkedSpace *s);
void MarkedSpace_snapshotUnswept(MarkedSpace *s);
void MarkedSpace_prepareForAllocation(MarkedSpace *s);
void MarkedSpace_freeBlock(MarkedSpace *s, MarkedBlockHandle *block);
void MarkedSpace_sweepBlocks(MarkedSpace *s);
bool MarkedSpace_sweepNextBlock(MarkedSpace *s, bool mayFree);
void MarkedSpace_sweepPreciseAllocations(MarkedSpace *s);
void MarkedSpace_shrink(MarkedSpace *s);
void MarkedSpace_lastChanceToFinalize(MarkedSpace *s);
void MarkedSpace_freeMemory(MarkedSpace *s);
void MarkedSpace_forEachLiveCell(MarkedSpace *s, HeapCellFunctor *f, void *opaque);
void MarkedSpace_forEachDeadCell(MarkedSpace *s, HeapCellFunctor *f, void *opaque);
void Subspace_forEachMarkedCell(Subspace *s, HeapCellFunctor *f, void *opaque);
size_t MarkedSpace_size(MarkedSpace *s);
size_t MarkedSpace_objectCount(MarkedSpace *s);
CompleteSubspace *MarkedSpace_subspaceFor(MarkedSpace *s, CellAttributes attributes);

static inline void MutateGrowLock_mutateLock(MutateGrowLock *lock)
{
    int32_t state = atomic_load_explicit(&lock->state, memory_order_relaxed);
    if (state < 0 || !atomic_compare_exchange_weak_explicit(&lock->state, &state, state + 1, memory_order_acquire, memory_order_relaxed))
        MutateGrowLock_mutateLockSlow(lock);
}

static inline void MutateGrowLock_mutateUnlock(MutateGrowLock *lock)
{
    atomic_fetch_sub_explicit(&lock->state, 1, memory_order_release);
}

static inline bool BlockDirectory_is(const BlockDirectory *d, BlockDirectoryBit bit, uint32_t index)
{
    uint32_t word = __atomic_load_n(&d->segments[index / 32].data[bit], __ATOMIC_RELAXED);
    return word & (UINT32_C(1) << (index % 32));
}

static inline bool BlockDirectory_testAndClearIs(BlockDirectory *d, BlockDirectoryBit bit, uint32_t index)
{
    uint32_t mask = UINT32_C(1) << (index % 32);
    int order = bit == Block_inUse ? __ATOMIC_RELEASE : __ATOMIC_RELAXED;
    return __atomic_fetch_and(&d->segments[index / 32].data[bit], ~mask, order) & mask;
}

static inline void BlockDirectory_setIs(BlockDirectory *d, BlockDirectoryBit bit, uint32_t index, bool value)
{
    if (value)
        __atomic_fetch_or(&d->segments[index / 32].data[bit], UINT32_C(1) << (index % 32), __ATOMIC_RELAXED);
    else
        BlockDirectory_testAndClearIs(d, bit, index);
}

static inline bool BlockDirectory_claimInUse(BlockDirectory *d, uint32_t index)
{
    uint32_t mask = UINT32_C(1) << (index % 32);
    return !(__atomic_fetch_or(&d->segments[index / 32].data[Block_inUse], mask, __ATOMIC_ACQUIRE) & mask);
}

static inline bool isJSCellKind(uint8_t kind)
{
    return kind != HeapCell_Auxiliary;
}

static inline bool mayHaveIndexingHeader(uint8_t kind)
{
    return kind != HeapCell_JSCell;
}

static inline bool PreciseAllocation_aboveLowerBound(const PreciseAllocation *p, const void *address)
{
    return (uintptr_t)address >= (uintptr_t)PreciseAllocation_cell(p);
}

static inline bool PreciseAllocation_belowUpperBound(const PreciseAllocation *p, const void *address)
{
    uintptr_t end = (uintptr_t)PreciseAllocation_cell(p) + p->cellSize;
    return (uintptr_t)address < end || (mayHaveIndexingHeader(p->subspace->heapCellType->cellKind) && (uintptr_t)address <= end + sizeof(IndexingHeader));
}

static inline bool TinyBloomFilter_ruleOut(uintptr_t filter, uintptr_t address)
{
    return (address & ~filter) != 0;
}

typedef enum ZapReason { Zap_StopAllocating, Zap_Destruction } ZapReason;

static inline void HeapCell_zap(void *cell, ZapReason reason)
{
    (void)reason;
    memset(cell, 0, sizeof(JSCell));
}

static inline bool HeapCell_isZapped(const void *cell)
{
    uint64_t head;
    memcpy(&head, cell, sizeof head);
    return !head;
}

static inline MarkedSpace *MarkedBlock_space(const MarkedBlockHeader *block)
{
    return block->subspace->space;
}

static inline bool Bits_get(const uint64_t *bits, uint32_t atom)
{
    return __atomic_load_n(&bits[atom / 64], __ATOMIC_RELAXED) & (UINT64_C(1) << (atom % 64));
}

static inline bool MarkedBlock_areMarksStale(const MarkedBlockHeader *block, HeapVersion version)
{
    return __atomic_load_n(&block->markingVersion, __ATOMIC_ACQUIRE) != version;
}

static inline bool MarkedBlock_isMarked(const MarkedBlockHeader *block, HeapVersion version, const void *cell)
{
    return !MarkedBlock_areMarksStale(block, version) && Bits_get(block->marks, MarkedBlock_atomNumber(cell));
}

static inline bool Heap_testAndSetMarkedCell(HeapVersion version, const void *cell)
{
    if (HeapCell_isPreciseAllocation(cell))
        return !atomic_exchange_explicit(&PreciseAllocation_fromCell(cell)->isMarked, true, memory_order_relaxed);
    MarkedBlockHeader *block = MarkedBlock_blockFor(cell);
    if (MarkedBlock_areMarksStale(block, version))
        MarkedBlock_resetStaleMarks(block, version);
    uint32_t atom = MarkedBlock_atomNumber(cell);
    uint64_t mask = UINT64_C(1) << (atom % 64);
    if (__atomic_fetch_or(&block->marks[atom / 64], mask, __ATOMIC_RELAXED) & mask)
        return false;
    if (!__atomic_add_fetch(&block->biasedMarkCount, 1, __ATOMIC_RELAXED))
        MarkedBlock_noteMarkedSlow(block);
    return true;
}

#ifdef HEAP_POISON
__attribute__((no_sanitize("address")))
#endif
static inline void FreeCell_setNext(FreeCell *cell, FreeCell *next, uint32_t bytes, uint64_t secret)
{
    uint32_t offset = (uint32_t)((uintptr_t)next - (uintptr_t)cell);
    cell->scrambledBits = (((uint64_t)bytes << 32) | offset) ^ secret;
}

#ifdef HEAP_POISON
__attribute__((no_sanitize("address")))
#endif
static inline void FreeCell_makeLast(FreeCell *cell, uint32_t bytes, uint64_t secret)
{
    cell->scrambledBits = (((uint64_t)bytes << 32) | 1) ^ secret;
}

static inline void FreeList_initialize(FreeList *list, FreeCell *head, uint64_t secret, uint32_t bytes)
{
    list->intervalStart = list->intervalEnd = NULL;
    list->nextInterval = head ? head : (FreeCell *)(uintptr_t)1;
    list->secret = secret;
    list->originalSize = bytes;
}

static inline void FreeList_clear(FreeList *list)
{
    FreeList_initialize(list, NULL, 0, 0);
}

static inline bool FreeList_allocationWillFail(const FreeList *list)
{
    return list->intervalStart == list->intervalEnd && ((uintptr_t)list->nextInterval & 1);
}

#ifdef HEAP_POISON
__attribute__((no_sanitize("address")))
#endif
static inline FreeCell *FreeCell_decode(FreeCell *cell, uint64_t secret, char **start, char **end)
{
    uint64_t bits = cell->scrambledBits ^ secret;
    *start = (char *)cell;
    *end = *start + (bits >> 32);
    return (FreeCell *)((uintptr_t)cell + (intptr_t)(int32_t)bits);
}

typedef struct FreeListIterator {
    char *start, *end;
    FreeCell *next;
} FreeListIterator;

static inline bool FreeList_nextInterval(const FreeList *list, FreeListIterator *it)
{
    if (!it->next) {
        it->next = list->nextInterval;
        it->start = list->intervalStart;
        it->end = list->intervalEnd;
        if (it->start != it->end)
            return true;
    }
    if ((uintptr_t)it->next & 1)
        return false;
    it->next = FreeCell_decode(it->next, list->secret, &it->start, &it->end);
    return true;
}

static inline void *FreeList_allocateWithCellSize(FreeList *list, size_t size)
{
    ASSERT(size == list->cellSize);
    if (list->intervalStart == list->intervalEnd) {
        if ((uintptr_t)list->nextInterval & 1)
            return NULL;
        list->nextInterval = FreeCell_decode(list->nextInterval, list->secret, &list->intervalStart, &list->intervalEnd);
    }
    char *cell = list->intervalStart;
    list->intervalStart += size;
    return cell;
}

static inline void *LocalAllocator_allocate(VM *vm, LocalAllocator *allocator, size_t size, AllocationFailureMode mode)
{
#ifdef HEAP_POISON
    Poison_show(allocator);
#endif
    void *cell = FreeList_allocateWithCellSize(&allocator->freeList, size);
#ifdef HEAP_POISON
    if (cell) {
        Poison_hide(allocator);
        return Poison_born(allocator, cell);
    }
#endif
    return cell ? cell : LocalAllocator_allocateSlowCase(vm, allocator, mode);
}

static inline void *CompleteSubspace_allocate(CompleteSubspace *s, size_t size, AllocationFailureMode mode)
{
    if (size <= largeCutoff) {
        LocalAllocator *allocator = __atomic_load_n(&s->allocatorForSizeStep[sizeClassToIndex(size)], __ATOMIC_ACQUIRE);
        if (allocator)
            return LocalAllocator_allocate(s->base.space->vm, allocator, allocator->freeList.cellSize, mode);
    }
    return CompleteSubspace_allocateSlow(s, size, mode);
}

#endif
