/// A cell with memory of its own. After heap/PreciseAllocation.cpp (BSD).
#include "MarkedSpace.h"
#include "options.h"

enum { dataCacheLineSize = 64, spaceAround = PreciseAllocation_headerSize + halfAlignment + cacheLineAdjustment };
_Static_assert(PreciseAllocation_headerSize % atomSize == 0 && _Alignof(PreciseAllocation) <= halfAlignment, "the cell lies at 8 modulo 16 if the struct does");

/// How far the struct lies behind `base`: at 8 modulo 16, and the first 16 bytes of the cell in one line of the cache.
static uint8_t adjustmentFor(uintptr_t base)
{
    ASSERT(!(base % halfAlignment));
    uint8_t adjustment = base % atomSize ? 0 : halfAlignment;
    uintptr_t cell = base + adjustment + PreciseAllocation_headerSize;
    if (dataCacheLineSize - cell % dataCacheLineSize < cacheLineAdjustment)
        adjustment += cacheLineAdjustment;
    return adjustment;
}
static void *basePointer(const PreciseAllocation *p) { return (char *)p - p->adjustment; }

PreciseAllocation *PreciseAllocation_tryCreate(Subspace *subspace, size_t size, uint32_t indexInSpace)
{
    char *base = subspace->alignedMemoryAllocator->tryAllocateMemory(size + spaceAround);
    if (!base)
        return NULL;
    uint8_t adjustment = adjustmentFor((uintptr_t)base);
    PreciseAllocation *p = (PreciseAllocation *)(base + adjustment);
    memset(p, 0, sizeof *p);
    p->cellSize = size;
    p->indexInSpace = indexInSpace;
    p->isNewlyAllocated = p->hasValidCell = true;
    p->adjustment = adjustment;
    p->subspace = subspace;
    p->weakSet.vm = subspace->space->vm;
    uint32_t *cell = PreciseAllocation_cell(p);
    if (ASSERT_ENABLED || Options.useZombieMode)
        for (size_t i = 0; i < size / sizeof *cell; i++)
            cell[i] = 0xbadbeef0;
    return p;
}

PreciseAllocation *PreciseAllocation_tryReallocate(PreciseAllocation *p, size_t size)
{
    size_t oldSize = p->cellSize;
    uint8_t oldAdjustment = p->adjustment;
    char *base = p->subspace->alignedMemoryAllocator->tryReallocateMemory(basePointer(p), size + spaceAround);
    if (!base)
        return NULL;
    uint8_t adjustment = adjustmentFor((uintptr_t)base);
    if (adjustment != oldAdjustment)
        memmove(base + adjustment, base + oldAdjustment, PreciseAllocation_headerSize + (oldSize < size ? oldSize : size));
    p = (PreciseAllocation *)(base + adjustment);
    p->cellSize = size;
    p->adjustment = adjustment;
    return p;
}

/// At the beginning of a full collection. What was marked last time counts as newly born until the end of this one, so that isLive() says yes that long.
void PreciseAllocation_flip(PreciseAllocation *p)
{
    p->isNewlyAllocated |= PreciseAllocation_isMarked(p);
    atomic_store_explicit(&p->isMarked, false, memory_order_relaxed);
}

bool PreciseAllocation_isEmpty(const PreciseAllocation *p) { return !PreciseAllocation_isLive(p) && WeakSet_isEmpty(&p->weakSet); }

void PreciseAllocation_sweep(PreciseAllocation *p)
{
    MarkedSpace *space = p->subspace->space;
    bool wasSweeping = space->isSweeping;
    space->isSweeping = true;
    if (p->weakSet.head)
        WeakSet_sweep(&p->weakSet);
    if (p->hasValidCell && !PreciseAllocation_isLive(p)) {
#ifdef HEAP_POISON
        if (Poison_seed && __asan_address_is_poisoned(PreciseAllocation_cell(p))) {
            p->hasValidCell = false;
            space->isSweeping = wasSweeping;
            return;
        }
#endif
        if (p->subspace->heapCellType->destruction != DoesNotNeedDestruction && !HeapCell_isZapped(PreciseAllocation_cell(p)))
            p->subspace->heapCellType->destroy(space->vm, PreciseAllocation_cell(p));
        p->hasValidCell = false;
    }
    space->isSweeping = wasSweeping;
}

void PreciseAllocation_lastChanceToFinalize(PreciseAllocation *p)
{
    WeakSet_lastChanceToFinalize(&p->weakSet);
    atomic_store(&p->isMarked, false);
    p->isNewlyAllocated = false;
    PreciseAllocation_sweep(p);
}

void PreciseAllocation_destroy(PreciseAllocation *p)
{
    RELEASE_ASSERT(!p->weakSet.head);
    if (ListNode_isOnList(&p->weakSet.node))
        ListNode_remove(&p->weakSet.node);
    if (ListNode_isOnList(&p->node))
        ListNode_remove(&p->node);
#ifdef HEAP_POISON
    Poison_open(PreciseAllocation_cell(p), p->cellSize);
#endif
    p->subspace->alignedMemoryAllocator->freeMemory(basePointer(p));
}
