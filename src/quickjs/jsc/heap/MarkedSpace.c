/// All blocks, directories and large cells of a runtime, and the steps of a collection that concern them. MarkedSpace is written from our own description; the subspaces follow
/// heap/Subspace.cpp, CompleteSubspace.cpp, IsoSubspace.cpp, HeapCellType.cpp and MarkedBlockSet.h (BSD).
#include "BlockReservation.h"
#include "options.h"

static uint16_t sizeClassForSizeStep[numSizeClasses];
static _Atomic bool areSizeClassesReady;
static Lock sizeClassesLock;

/// Every 16 bytes up to preciseCutoff. Then each is the one before times Options.sizeClassProgression, rounded up, and moved to the largest size of which as many cells go into a block. 256 by hand.
static void initializeSizeClasses(void)
{
    if (atomic_load_explicit(&areSizeClassesReady, memory_order_acquire))
        return;
    Lock_lock(&sizeClassesLock);
    if (!areSizeClassesReady) {
        bool isClass[numSizeClasses] = { [256 / atomSize] = true };
        for (uint32_t size = atomSize; size <= preciseCutoff; size += atomSize)
            isClass[size / atomSize] = true;
        for (double size = preciseCutoff; size < largeCutoff + 1.0;) {
            uint32_t rounded = sizeClassToIndex((size_t)size) * atomSize;
            isClass[payloadSize / (payloadSize / rounded) / atomSize] = true;
            double nextSize = size * Options.sizeClassProgression;
            size = nextSize > size + 1 ? nextSize : size + 1;
        }
        uint32_t next = 0;
        for (uint32_t i = numSizeClasses; i--;) {
            if (isClass[i])
                next = i * atomSize;
            sizeClassForSizeStep[i] = (uint16_t)next;
        }
        atomic_store_explicit(&areSizeClassesReady, true, memory_order_release);
    }
    Lock_unlock(&sizeClassesLock);
}
size_t MarkedSpace_sizeClassFor(size_t size)
{
    initializeSizeClasses();
    return size > largeCutoff ? 0 : sizeClassForSizeStep[sizeClassToIndex(size)];
}

static uint32_t hashBlock(uintptr_t block, uint32_t capacity) { return (uint32_t)((block / blockSize * UINT64_C(0x9e3779b97f4a7c15)) >> 32) & (capacity - 1); }
static MarkedBlockHeader *const removedBlock = (MarkedBlockHeader *)(uintptr_t)1;
bool MarkedBlockSet_contains(const MarkedBlockSet *s, const void *block)
{
    if (!s->capacity)
        return false;
    for (uint32_t i = hashBlock((uintptr_t)block, s->capacity); s->table[i]; i = (i + 1) & (s->capacity - 1))
        if (s->table[i] == block)
            return true;
    return false;
}
static bool rehash(MarkedBlockSet *s, uint32_t capacity)
{
    MarkedBlockHeader **old = s->table, **table = calloc(capacity, sizeof *table);
    if (!table)
        return false;
    s->filter = 0;
    for (uint32_t i = 0; i < s->capacity; i++) {
        if (!old[i] || old[i] == removedBlock)
            continue;
        uint32_t at = hashBlock((uintptr_t)old[i], capacity);
        while (table[at])
            at = (at + 1) & (capacity - 1);
        table[at] = old[i];
        s->filter |= (uintptr_t)old[i];
    }
    free(old);
    s->table = table;
    s->capacity = capacity;
    s->removed = 0;
    return true;
}
bool MarkedBlockSet_tryReserveBlock(MarkedBlockSet *s)
{
    if (s->size + s->removed < s->capacity / 2)
        return true;
    if (s->capacity < 16)
        return rehash(s, 16);
    if (s->size <= s->capacity / 4)
        return rehash(s, s->capacity);
    return s->capacity <= UINT32_MAX / 2 && rehash(s, s->capacity * 2);
}
void MarkedBlockSet_add(MarkedBlockSet *s, MarkedBlockHeader *block)
{
    if (!MarkedBlockSet_tryReserveBlock(s))
        crashBecauseMemoryIsExhausted("the set of blocks");
    uint32_t at = hashBlock((uintptr_t)block, s->capacity);
    while (s->table[at] && s->table[at] != removedBlock)
        at = (at + 1) & (s->capacity - 1);
    s->removed -= s->table[at] == removedBlock;
    s->table[at] = block;
    s->size++;
    s->filter |= (uintptr_t)block;
}
void MarkedBlockSet_remove(MarkedBlockSet *s, MarkedBlockHeader *block)
{
    RELEASE_ASSERT(MarkedBlockSet_contains(s, block));
    uint32_t at = hashBlock((uintptr_t)block, s->capacity);
    while (s->table[at] != block)
        at = (at + 1) & (s->capacity - 1);
    s->table[at] = removedBlock;
    s->removed++;
    if (--s->size * 6 < s->capacity && s->capacity > 16)
        rehash(s, s->capacity / 2);
}

static void destroyDestructibleObject(VM *vm, JSCell *cell)
{
    const ClassInfo *info = ((JSDestructibleObject *)cell)->classInfo;
    if (info->methodTable.destroy)
        info->methodTable.destroy(vm, cell);
}

void MarkedSpace_initialize(MarkedSpace *s, VM *vm)
{
    static const char *const names[5] = { "cell", "destructibleCell", "cellWithIndexingHeader", "destructibleCellWithIndexingHeader", "auxiliary" };
    initializeSizeClasses();
    memset(s, 0, sizeof *s);
    s->vm = vm;
    s->markingVersion = s->newlyAllocatedVersion = initialVersion;
    s->random[0] = (uintptr_t)s * UINT64_C(0x9e3779b97f4a7c15);
    s->random[1] = ((uintptr_t)vm ^ UINT64_C(0xbf58476d1ce4e5b9)) | 1;
    List_initialize(&s->activeWeakSets);
    List_initialize(&s->newActiveWeakSets);
    AlignedMemoryAllocator_initialize(&s->defaultAllocator);
    for (uint32_t i = 0; i < 5; i++) {
        s->cellTypes[i] = (HeapCellType){ .destruction = i % 2 ? NeedsDestruction : DoesNotNeedDestruction, .cellKind = (uint8_t)(i / 2), .destroy = destroyDestructibleObject };
        CompleteSubspace_initialize(&s->subspaces[i], s, names[i], &s->cellTypes[i], &s->defaultAllocator);
    }
}

/// xorshift128+, as WeakRandom.
uint64_t MarkedSpace_nextRandom(MarkedSpace *s)
{
    uint64_t x = s->random[0], y = s->random[1];
    s->random[0] = y;
    x ^= x << 23;
    x ^= x >> 17;
    x ^= y ^ y >> 26;
    s->random[1] = x;
    return x + y;
}

void MarkedSpace_addBlockDirectory(MarkedSpace *s, BlockDirectory *d)
{
    BlockDirectory **link = s->lastDirectory ? &s->lastDirectory->nextDirectory : &s->firstDirectory;
    if (d->subspace->heapCellType->isSweptLast) {
        while (*link)
            link = &(*link)->nextDirectory;
        if (!s->firstDirectorySweptLast)
            s->firstDirectorySweptLast = d;
    } else {
        d->nextDirectory = s->firstDirectorySweptLast;
        s->lastDirectory = d;
    }
    __atomic_store_n(link, d, __ATOMIC_RELEASE);
}

static void initializeSubspace(Subspace *s, MarkedSpace *space, const char *name, SubspaceKind kind, const HeapCellType *type, AlignedMemoryAllocator *allocator)
{
    *s = (Subspace){ .space = space, .heapCellType = type, .alignedMemoryAllocator = allocator ? allocator : &space->defaultAllocator, .name = name, .kind = kind };
    List_initialize(&s->preciseAllocations);
    s->nextSubspace = space->firstSubspace;
    space->firstSubspace = s;
}
void CompleteSubspace_initialize(CompleteSubspace *s, MarkedSpace *space, const char *name, const HeapCellType *type, AlignedMemoryAllocator *allocator)
{
    memset(s->allocatorForSizeStep, 0, sizeof s->allocatorForSizeStep);
    initializeSubspace(&s->base, space, name, SubspaceKind_CompleteSubspace, type, allocator);
}
void IsoSubspace_initialize(IsoSubspace *s, MarkedSpace *space, const char *name, const HeapCellType *type, size_t cellSize, AlignedMemoryAllocator *allocator)
{
    RELEASE_ASSERT(cellSize && cellSize <= largeCutoff);
    initializeSubspace(&s->base, space, name, SubspaceKind_IsoSubspace, type, allocator);
    s->directory = BlockDirectory_create(sizeClassToIndex(cellSize) * atomSize, &s->base);
    if (!s->directory)
        crashBecauseMemoryIsExhausted("an iso directory");
    LocalAllocator_initialize(&s->localAllocator, s->directory);
    Lock_lock(&space->directoryLock);
    MarkedSpace_addBlockDirectory(space, s->directory);
    s->base.firstDirectory = s->directory;
    Lock_unlock(&space->directoryLock);
}

static LocalAllocator *allocatorFor(CompleteSubspace *s, size_t size, bool mayCreate, AllocationFailureMode mode)
{
    size_t sizeClass = MarkedSpace_sizeClassFor(size);
    if (!sizeClass)
        return NULL;
    uint32_t index = sizeClassToIndex(size);
    LocalAllocator *allocator = __atomic_load_n(&s->allocatorForSizeStep[index], __ATOMIC_ACQUIRE);
    if (allocator || !mayCreate)
        return allocator;
    MarkedSpace *space = s->base.space;
    Lock_lock(&space->directoryLock);
    allocator = s->allocatorForSizeStep[index];
    if (!allocator) {
        BlockDirectory *directory = BlockDirectory_create(sizeClass, &s->base);
        allocator = directory ? malloc(sizeof *allocator) : NULL;
        if (!allocator) {
            free(directory);
            Lock_unlock(&space->directoryLock);
            if (mode == AllocationFailureMode_Assert)
                crashBecauseMemoryIsExhausted("an allocator");
            return NULL;
        }
        LocalAllocator_initialize(allocator, directory);
        MarkedSpace_addBlockDirectory(space, directory);
        for (uint32_t i = sizeClassToIndex(sizeClass); sizeClassForSizeStep[i] == sizeClass; i--) {
            __atomic_store_n(&s->allocatorForSizeStep[i], allocator, __ATOMIC_RELEASE);
            if (!i)
                break;
        }
        directory->nextDirectoryInSubspace = s->base.firstDirectory;
        __atomic_store_n(&s->base.firstDirectory, directory, __ATOMIC_RELEASE);
    }
    Lock_unlock(&space->directoryLock);
    return allocator;
}

LocalAllocator *CompleteSubspace_allocatorFor(CompleteSubspace *s, size_t size, bool mayCreate)
{
    return allocatorFor(s, size, mayCreate, AllocationFailureMode_Assert);
}

static void *preciseAllocationFailed(AllocationFailureMode mode)
{
    if (mode == AllocationFailureMode_Assert)
        crashBecauseMemoryIsExhausted("a large cell");
    return NULL;
}
static bool mayGrowBy(VM *vm, size_t bytes, AllocationFailureMode mode)
{
    HeapGrowth growth = Heap_mayGrow(vm, bytes, mode, false);
    if (growth == HeapGrowth_Collected)
        growth = Heap_mayGrow(vm, bytes, mode, true);
    RELEASE_ASSERT(growth != HeapGrowth_Collected && (growth == HeapGrowth_Yes || mode == AllocationFailureMode_ReturnNull));
    return growth == HeapGrowth_Yes;
}
enum { mostBytesOfACell = PTRDIFF_MAX - blockSize };
static bool reservePreciseAllocation(MarkedSpace *s)
{
    if (s->preciseAllocationCount < s->preciseAllocationCapacity)
        return true;
    if (s->preciseAllocationCapacity > UINT32_MAX / 2)
        return false;
    uint32_t capacity = s->preciseAllocationCapacity ? s->preciseAllocationCapacity * 2 : 16;
    PreciseAllocation **entries = realloc(s->preciseAllocations, capacity * sizeof *entries);
    if (!entries)
        return false;
    s->preciseAllocations = entries;
    s->preciseAllocationCapacity = capacity;
    return true;
}

static void *allocatePrecise(CompleteSubspace *s, size_t size, AllocationFailureMode mode)
{
    MarkedSpace *space = s->base.space;
    RELEASE_ASSERT(!space->isSweeping);
    ASSERT(!space->isIterating);
    if (size > mostBytesOfACell)
        return preciseAllocationFailed(mode);
    Heap_collectIfNecessaryOrDefer(space->vm);
    size = (size + atomSize - 1) / atomSize * atomSize;
    if (!mayGrowBy(space->vm, size, mode))
        return NULL;
    if (!reservePreciseAllocation(space))
        return preciseAllocationFailed(mode);
    PreciseAllocation *p = PreciseAllocation_tryCreate(&s->base, size, space->preciseAllocationCount);
    if (!p)
        return preciseAllocationFailed(mode);
    List_append(&s->base.preciseAllocations, &p->node);
    MarkedSpace_registerPreciseAllocation(space, p);
    return PreciseAllocation_cell(p);
}
void *CompleteSubspace_allocateSlow(CompleteSubspace *s, size_t size, AllocationFailureMode mode)
{
    LocalAllocator *allocator = allocatorFor(s, size, true, mode);
    if (allocator)
        return LocalAllocator_allocate(s->base.space->vm, allocator, allocator->freeList.cellSize, mode);
    if (MarkedSpace_sizeClassFor(size))
        return NULL;
    return allocatePrecise(s, size, mode);
}
void *CompleteSubspace_reallocatePreciseAllocation(CompleteSubspace *s, void *oldCell, size_t size, AllocationFailureMode mode)
{
    MarkedSpace *space = s->base.space;
    PreciseAllocation *old = PreciseAllocation_fromCell(oldCell);
    RELEASE_ASSERT(HeapCell_isPreciseAllocation(oldCell) && old->subspace == &s->base && s->base.heapCellType->cellKind == HeapCell_Auxiliary);
    RELEASE_ASSERT(!old->weakSet.head && old->cellSize <= size && size > largeCutoff);
    if (size > mostBytesOfACell)
        return preciseAllocationFailed(mode);
    Heap_collectIfNecessaryOrDefer(space->vm);
    size = (size + atomSize - 1) / atomSize * atomSize;
    size_t difference = size - old->cellSize;
    bool canGrow = mayGrowBy(space->vm, difference, mode);
    ensureStillAlive(oldCell);
    if (!canGrow)
        return NULL;
    ListNode_remove(&old->node);
    PreciseAllocation *p = PreciseAllocation_tryReallocate(old, size);
    if (!p) {
        List_append(&s->base.preciseAllocations, &old->node);
        return preciseAllocationFailed(mode);
    }
    space->preciseAllocations[p->indexInSpace] = p;
    Heap_didAllocate(space->vm, difference);
    space->capacity += difference;
    List_append(&s->base.preciseAllocations, &p->node);
    return PreciseAllocation_cell(p);
}

void MarkedSpace_registerPreciseAllocation(MarkedSpace *s, PreciseAllocation *p)
{
    if (!reservePreciseAllocation(s))
        crashBecauseMemoryIsExhausted("the list of large cells");
    p->indexInSpace = s->preciseAllocationCount;
    s->preciseAllocations[s->preciseAllocationCount++] = p;
    s->capacity += p->cellSize;
    Heap_didAllocate(s->vm, p->cellSize);
}

/// A handle in an old block may be new: the weak sets of blocks with births are looked at in an eden collection too.
void MarkedSpace_didAllocateInBlock(MarkedSpace *s, MarkedBlockHandle *block)
{
    if (!ListNode_isOnList(&block->weakSet.node))
        return;
    ListNode_remove(&block->weakSet.node);
    List_append(&s->newActiveWeakSets, &block->weakSet.node);
}
void MarkedSpace_addActiveWeakSet(MarkedSpace *s, WeakSet *set)
{
    ASSERT(!ListNode_isOnList(&set->node));
    List_append(&s->newActiveWeakSets, &set->node);
}

#define FOR_EACH_DIRECTORY(s, d) for (BlockDirectory *d = __atomic_load_n(&(s)->firstDirectory, __ATOMIC_ACQUIRE); d; d = __atomic_load_n(&d->nextDirectory, __ATOMIC_ACQUIRE))

void MarkedSpace_stopAllocating(MarkedSpace *s)
{
    ASSERT(!s->isIterating);
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_stopAllocating(d);
}
void MarkedSpace_resumeAllocating(MarkedSpace *s)
{
    ASSERT(!s->isIterating);
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_resumeAllocating(d);
}
void MarkedSpace_stopAllocatingForGood(MarkedSpace *s)
{
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_stopAllocatingForGood(d);
}
void MarkedSpace_willStartIterating(MarkedSpace *s)
{
    ASSERT(!s->isIterating);
    MarkedSpace_stopAllocating(s);
    s->isIterating = true;
}
void MarkedSpace_didFinishIterating(MarkedSpace *s)
{
    ASSERT(s->isIterating);
    s->isIterating = false;
    MarkedSpace_resumeAllocating(s);
}

static int compareAddresses(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
    return (x > y) - (x < y);
}
/// An eden collection asks only for large cells that are younger than the last collection: an older one is marked already or dead.
void MarkedSpace_prepareForConservativeScan(MarkedSpace *s, CollectionScope scope)
{
    uint32_t offset = scope == CollectionScope_Full ? 0 : s->preciseAllocationsNurseryOffset;
    s->preciseAllocationsOffsetForThisCollection = offset;
    if (offset == s->preciseAllocationCount)
        return;
    qsort(s->preciseAllocations + offset, s->preciseAllocationCount - offset, sizeof *s->preciseAllocations, compareAddresses);
    for (uint32_t i = offset; i < s->preciseAllocationCount; i++)
        s->preciseAllocations[i]->indexInSpace = i;
    s->preciseAllocationsOffsetForSweep = s->preciseAllocationsOffsetForSweep < offset ? s->preciseAllocationsOffsetForSweep : offset;
}

static void forEachBlock(MarkedSpace *s, void (*f)(MarkedBlockHeader *block))
{
    for (uint32_t i = 0; i < s->blocks.capacity; i++)
        if (s->blocks.table[i] && s->blocks.table[i] != removedBlock)
            f(s->blocks.table[i]);
}

void MarkedSpace_beginMarking(MarkedSpace *s, CollectionScope scope)
{
    ASSERT(!s->isMarking && !s->isIterating);
    s->collectionScope = scope;
    if (scope == CollectionScope_Full) {
        FOR_EACH_DIRECTORY(s, d)
            BlockDirectory_beginMarkingForFullCollection(d);
        HeapVersion next = MarkedSpace_nextVersion(s->markingVersion);
        if (next == initialVersion)
            forEachBlock(s, MarkedBlock_resetMarksForVersionWrap);
        s->markingVersion = next;
        for (uint32_t i = 0; i < s->preciseAllocationCount; i++)
            PreciseAllocation_flip(s->preciseAllocations[i]);
    }
    s->isMarking = true;
}
void MarkedSpace_endMarking(MarkedSpace *s)
{
    ASSERT(s->isMarking);
    HeapVersion next = MarkedSpace_nextVersion(s->newlyAllocatedVersion);
    if (next == initialVersion)
        forEachBlock(s, MarkedBlock_resetNewlyAllocatedForVersionWrap);
    s->newlyAllocatedVersion = next;
    for (uint32_t i = s->preciseAllocationsOffsetForThisCollection; i < s->preciseAllocationCount; i++)
        s->preciseAllocations[i]->isNewlyAllocated = false;
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_endMarking(d);
    s->isMarking = false;
}
void MarkedSpace_snapshotUnswept(MarkedSpace *s)
{
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_snapshotUnswept(d, s->collectionScope);
}
void MarkedSpace_prepareForAllocation(MarkedSpace *s)
{
    ASSERT(!s->isIterating);
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_prepareForAllocation(d);
    while (s->newActiveWeakSets.next != &s->newActiveWeakSets) {
        ListNode *node = s->newActiveWeakSets.next;
        ListNode_remove(node);
        List_append(&s->activeWeakSets, node);
    }
    s->preciseAllocationsNurseryOffset = s->preciseAllocationCount;
    s->directoryToSweep = s->firstDirectory;
}

void MarkedSpace_freeBlock(MarkedSpace *s, MarkedBlockHandle *block)
{
    s->capacity -= blockSize;
    MarkedBlockSet_remove(&s->blocks, block->block);
    MarkedBlockHandle_destroy(block);
}
void MarkedSpace_sweepBlocks(MarkedSpace *s)
{
    s->directoryToSweep = NULL;
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_sweepAll(d);
}
bool MarkedSpace_sweepNextBlock(MarkedSpace *s, bool mayFree)
{
    MarkedBlockHandle *block = NULL;
    for (; s->directoryToSweep; s->directoryToSweep = s->directoryToSweep->nextDirectory)
        if ((block = BlockDirectory_findBlockToSweep(s->directoryToSweep)))
            break;
    if (!block)
        return false;
    MarkedBlockHandle_sweep(block, NULL);
    if (mayFree && BlockDirectory_is(block->directory, Block_empty, block->index)) {
        MarkedSpace_freeBlock(s, block);
        return true;
    }
    if (mayFree && block->weakSet.head)
        WeakSet_shrink(&block->weakSet);
    BlockDirectory_didFinishUsingBlock(block->directory, block);
    return true;
}

/// A large cell that is dead goes at once, unless a weak handle of its own still waits for its owner. The list closes up; what was born since prepareForAllocation stays the nursery.
void MarkedSpace_sweepPreciseAllocations(MarkedSpace *s)
{
    uint32_t to = s->preciseAllocationsOffsetForSweep, count = s->preciseAllocationCount, nursery = s->preciseAllocationsNurseryOffset, newNursery = nursery;
    for (uint32_t from = to; from < count; from++) {
        PreciseAllocation *p = s->preciseAllocations[from];
        if (from == nursery)
            newNursery = to;
        PreciseAllocation_sweep(p);
        if (PreciseAllocation_isEmpty(p)) {
            s->capacity -= p->cellSize;
            PreciseAllocation_destroy(p);
            continue;
        }
        p->indexInSpace = to;
        s->preciseAllocations[to++] = p;
    }
    s->preciseAllocationsNurseryOffset = nursery >= count ? to : newNursery;
    s->preciseAllocationsOffsetForThisCollection = s->preciseAllocationsOffsetForSweep = s->preciseAllocationCount = to;
}
void MarkedSpace_shrink(MarkedSpace *s)
{
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_shrink(d);
}

void MarkedSpace_lastChanceToFinalize(MarkedSpace *s)
{
    MarkedSpace_stopAllocatingForGood(s);
#ifdef HEAP_POISON
    Poison_destroyDead(s, true);
#endif
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++)
        PreciseAllocation_lastChanceToFinalize(s->preciseAllocations[i]);
    FOR_EACH_DIRECTORY(s, d)
        BlockDirectory_lastChanceToFinalize(d);
}
void MarkedSpace_freeMemory(MarkedSpace *s)
{
    for (uint32_t i = 0; i < s->blocks.capacity; i++) {
        MarkedBlockHeader *block = s->blocks.table[i];
        if (block && block != removedBlock)
            MarkedBlockHandle_destroy(block->handle);
    }
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++)
        PreciseAllocation_destroy(s->preciseAllocations[i]);
#ifdef HEAP_POISON
    Poison_destroySpace(s);
#endif
    for (Subspace *subspace = s->firstSubspace; subspace; subspace = subspace->nextSubspace) {
        if (subspace->kind != SubspaceKind_CompleteSubspace)
            continue;
        LocalAllocator **table = ((CompleteSubspace *)subspace)->allocatorForSizeStep;
        for (uint32_t i = 0; i < numSizeClasses; i++)
            if (table[i] && (i + 1 == numSizeClasses || table[i + 1] != table[i]))
                free(table[i]);
        memset(table, 0, sizeof *table * numSizeClasses);
    }
    for (BlockDirectory *d = s->firstDirectory, *next; d; d = next) {
        next = d->nextDirectory;
        BlockDirectory_destroy(d);
    }
    free(s->blocks.table);
    free(s->preciseAllocations);
    s->blocks = (MarkedBlockSet){ 0 };
    s->preciseAllocations = NULL;
    s->preciseAllocationCount = s->preciseAllocationCapacity = 0;
    s->firstDirectory = s->lastDirectory = s->firstDirectorySweptLast = s->directoryToSweep = NULL;
    s->capacity = 0;
}

static void forEachCell(MarkedSpace *s, bool live, HeapCellFunctor *f, void *opaque)
{
    for (uint32_t i = 0; i < s->blocks.capacity; i++) {
        MarkedBlockHeader *block = s->blocks.table[i];
        if (!block || block == removedBlock)
            continue;
        MarkedBlockHandle *h = block->handle;
        for (uint32_t atom = h->startAtom; atom < endAtom; atom += h->atomsPerCell) {
            void *cell = (char *)block + atom * atomSize;
            if (MarkedBlockHandle_isLive(h, cell) == live && f(opaque, cell, h->cellKind))
                return;
        }
    }
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++) {
        PreciseAllocation *p = s->preciseAllocations[i];
        if (PreciseAllocation_isLive(p) == live && f(opaque, PreciseAllocation_cell(p), p->subspace->heapCellType->cellKind))
            return;
    }
}
void MarkedSpace_forEachLiveCell(MarkedSpace *s, HeapCellFunctor *f, void *opaque)
{
    ASSERT(s->isIterating || s->isMarking);
    forEachCell(s, true, f, opaque);
}
void MarkedSpace_forEachDeadCell(MarkedSpace *s, HeapCellFunctor *f, void *opaque)
{
    ASSERT(s->isIterating || s->isMarking);
    forEachCell(s, false, f, opaque);
}
void Subspace_forEachMarkedCell(Subspace *s, HeapCellFunctor *f, void *opaque)
{
    uint8_t kind = s->heapCellType->cellKind;
    for (BlockDirectory *d = s->firstDirectory; d; d = d->nextDirectoryInSubspace) {
        for (uint32_t i = 0; (i = BlockDirectory_findBit(d, Block_markingNotEmpty, i)) < d->blockCount; i++) {
            MarkedBlockHeader *block = d->blocks[i].block;
            if (MarkedBlock_areMarksStale(block, s->space->markingVersion))
                continue;
            for (uint32_t w = 0; w < atomsPerBlock / 64; w++)
                for (uint64_t word = __atomic_load_n(&block->marks[w], __ATOMIC_RELAXED); word; word &= word - 1)
                    if (f(opaque, (char *)block + (w * 64 + (uint32_t)__builtin_ctzll(word)) * atomSize, kind))
                        return;
        }
    }
    for (ListNode *node = s->preciseAllocations.next; node != &s->preciseAllocations; node = node->next) {
        PreciseAllocation *p = (PreciseAllocation *)node;
        if (PreciseAllocation_isMarked(p) && f(opaque, PreciseAllocation_cell(p), kind))
            return;
    }
}

static size_t sumOfMarked(MarkedSpace *s, bool inBytes)
{
    size_t result = 0;
    FOR_EACH_DIRECTORY(s, d)
        for (uint32_t i = 0; (i = BlockDirectory_findBit(d, Block_markingNotEmpty, i)) < d->blockCount; i++)
            result += MarkedBlock_markCount(d->blocks[i].block) * (inBytes ? (size_t)d->cellSize : 1);
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++)
        if (PreciseAllocation_isMarked(s->preciseAllocations[i]))
            result += inBytes ? s->preciseAllocations[i]->cellSize : 1;
    return result;
}
size_t MarkedSpace_size(MarkedSpace *s) { return sumOfMarked(s, true); }
size_t MarkedSpace_objectCount(MarkedSpace *s) { return sumOfMarked(s, false); }

CompleteSubspace *MarkedSpace_subspaceFor(MarkedSpace *s, CellAttributes attributes)
{
    uint32_t i = attributes.cellKind * 2u + attributes.needsDestruction;
    RELEASE_ASSERT(attributes.needsDestruction <= NeedsDestruction && i < 5);
    return &s->subspaces[i];
}
LocalAllocator *Heap_allocatorFor(VM *vm, size_t size, CellAttributes attributes, bool mayCreate)
{
    return CompleteSubspace_allocatorFor(MarkedSpace_subspaceFor(Heap_objectSpace(vm), attributes), size, mayCreate);
}
LocalAllocator *const *Heap_allocatorTable(VM *vm, CellAttributes attributes) { return MarkedSpace_subspaceFor(Heap_objectSpace(vm), attributes)->allocatorForSizeStep; }
void *Heap_allocate(VM *vm, size_t size, CellAttributes attributes, AllocationFailureMode mode)
{
    return CompleteSubspace_allocate(MarkedSpace_subspaceFor(Heap_objectSpace(vm), attributes), size, mode);
}
