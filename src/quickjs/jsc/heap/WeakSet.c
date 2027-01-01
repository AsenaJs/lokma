/// Weak handles: born in blocks that belong to the block of their cell, dead at the end of marking, finalized in the sweep. After heap/WeakSet.cpp, WeakBlock.cpp, WeakImpl.h (BSD). Without
/// JavaScriptCore's pool of empty blocks: what is empty goes back to malloc.
#include "HeapInternals.h"

static uint64_t allAtoms(void) { return (UINT64_C(1) << weakImplsPerBlock) - 1; }
static WeakBlock *blockFor(const WeakImpl *w) { return (WeakBlock *)((uintptr_t)w & ~(uintptr_t)(weakBlockSize - 1)); }
static WeakImplState stateOf(const WeakImpl *w) { return atomic_load_explicit(&w->weakHandleOwner, memory_order_relaxed) & WeakImpl_StateMask; }
static const WeakHandleOwner *ownerOf(const WeakImpl *w)
{
    return (const WeakHandleOwner *)(atomic_load_explicit(&w->weakHandleOwner, memory_order_relaxed) & ~(uintptr_t)WeakImpl_StateMask);
}
static void setState(WeakImpl *w, WeakImplState state) { atomic_store_explicit(&w->weakHandleOwner, (uintptr_t)ownerOf(w) | state, memory_order_release); }
static JSCell *cellOf(const WeakImpl *w) { return JSValue_asCell(atomic_load_explicit(&w->jsValue, memory_order_relaxed)); }
static bool isEmpty(const WeakBlock *b) { return b->freeAtoms == allAtoms(); }
static bool hasHandlesIn(const WeakBlock *b, WeakImplState first, WeakImplState last)
{
    for (uint32_t i = 0; i < weakImplsPerBlock; i++)
        if (stateOf(&b->impls[i]) >= first && stateOf(&b->impls[i]) <= last)
            return true;
    return false;
}

static void linkBlock(WeakBlock **head, WeakBlock **tail, WeakBlock *b)
{
    b->next = NULL;
    b->prev = *tail;
    *(*tail ? &(*tail)->next : head) = b;
    *tail = b;
}
static void unlinkBlock(WeakBlock **head, WeakBlock **tail, WeakBlock *b)
{
    *(b->prev ? &b->prev->next : head) = b->next;
    if (b->next)
        b->next->prev = b->prev;
    else if (tail)
        *tail = b->prev;
    b->prev = b->next = NULL;
}
static void freeBlock(WeakBlock *b)
{
    Heap_didFreeBlock(b->heap->vm, weakBlockSize);
    free(b);
}

/// A block goes when it is empty, and is let go of when all handles in it are finalized: their owners have not cleared them yet, but the cell and its block may.
static void tryReleaseBlock(WeakSet *set, WeakBlock *b)
{
    if (b->isIterationTarget || b == set->currentBlock)
        return;
    bool empty = isEmpty(b);
    if (!empty && hasHandlesIn(b, WeakImpl_Live, WeakImpl_Dead))
        return;
    if (b == set->nextAllocator)
        set->nextAllocator = b->next;
    unlinkBlock(&set->head, &set->tail, b);
    if (empty)
        freeBlock(b);
    else {
        b->set = NULL;
        b->next = b->heap->detachedWeakBlocks;
        if (b->next)
            b->next->prev = b;
        b->heap->detachedWeakBlocks = b;
    }
    if (!set->head && ListNode_isOnList(&set->node))
        ListNode_remove(&set->node);
}
static void releaseBlocks(WeakSet *set, bool onlyEmpty)
{
    set->currentBlock = NULL;
    for (WeakBlock *b = set->head, *next; b; b = next) {
        next = b->next;
        if (!onlyEmpty || isEmpty(b))
            tryReleaseBlock(set, b);
    }
    set->nextAllocator = set->head;
}

static WeakBlock *findAllocator(WeakSet *set)
{
    while (set->nextAllocator) {
        WeakBlock *b = set->nextAllocator;
        set->nextAllocator = b->next;
        if (b->freeAtoms)
            return set->currentBlock = b;
    }
    if (!ListNode_isOnList(&set->node))
        MarkedSpace_addActiveWeakSet(Heap_objectSpace(set->vm), set);
    WeakBlock *b;
    if (posix_memalign((void **)&b, weakBlockSize, weakBlockSize))
        crashBecauseMemoryIsExhausted("a weak handle");
    *b = (WeakBlock){ .set = set, .heap = VM_heap(set->vm), .freeAtoms = allAtoms() };
    for (uint32_t i = 0; i < weakImplsPerBlock; i++)
        b->impls[i] = (WeakImpl){ .weakHandleOwner = WeakImpl_Deallocated };
    Heap_didAllocateBlock(set->vm, weakBlockSize);
    Heap_didAllocate(set->vm, weakBlockSize);
    linkBlock(&set->head, &set->tail, b);
    return set->currentBlock = b;
}
/// By the cell and not by the realm: the new handle has to be in the set of the block that the cell lies in.
WeakImpl *Weak_new(JSGlobalObject *ctx, JSCell *cell, const WeakHandleOwner *owner, void *context)
{
    (void)ctx;
    RELEASE_ASSERT(cell && !((uintptr_t)owner & WeakImpl_StateMask));
    ASSERT(!HeapCell_isZapped(cell) && !Heap_objectSpace(HeapCell_vm(cell))->isMarking);
    WeakSet *set = HeapCell_isPreciseAllocation(cell) ? &PreciseAllocation_fromCell(cell)->weakSet : &MarkedBlock_blockFor(cell)->handle->weakSet;
    WeakBlock *b = set->currentBlock && set->currentBlock->freeAtoms ? set->currentBlock : findAllocator(set);
    WeakImpl *w = &b->impls[__builtin_ctzll(b->freeAtoms)];
    b->freeAtoms &= b->freeAtoms - 1;
    atomic_store_explicit(&w->jsValue, JSValue_fromCell(cell), memory_order_relaxed);
    atomic_store_explicit(&w->context, context, memory_order_relaxed);
    atomic_store_explicit(&w->weakHandleOwner, (uintptr_t)owner | WeakImpl_Live, memory_order_release);
    return w;
}
JSCell *Weak_get(const WeakImpl *w) { return w && stateOf(w) == WeakImpl_Live ? cellOf(w) : NULL; }
void Weak_clear(WeakImpl *w)
{
    if (!w)
        return;
    WeakBlock *b = blockFor(w);
    RELEASE_ASSERT(stateOf(w) != WeakImpl_Deallocated);
    setState(w, WeakImpl_Deallocated);
    b->freeAtoms |= UINT64_C(1) << (w - b->impls);
    if (!isEmpty(b))
        return;
    if (b->set)
        tryReleaseBlock(b->set, b);
    else {
        unlinkBlock(&b->heap->detachedWeakBlocks, NULL, b);
        freeBlock(b);
    }
}

/// The constraint Ws: a cell that nobody marked lives on if its owner knows it from an opaque root.
void WeakSet_visit(WeakSet *set, SlotVisitor *v)
{
    for (WeakBlock *b = set->head; b; b = b->next)
        for (uint32_t i = 0; i < weakImplsPerBlock; i++) {
            WeakImpl *w = &b->impls[i];
            const WeakHandleOwner *owner = ownerOf(w);
            if (stateOf(w) != WeakImpl_Live || !owner || !owner->isReachableFromOpaqueRoots || SlotVisitor_isMarked(v, cellOf(w)))
                continue;
            if (owner->isReachableFromOpaqueRoots(cellOf(w), atomic_load_explicit(&w->context, memory_order_relaxed), v))
                SlotVisitor_appendCell(v, cellOf(w));
        }
}
void WeakSet_reap(WeakSet *set)
{
    for (WeakBlock *b = set->head; b; b = b->next)
        for (uint32_t i = 0; i < weakImplsPerBlock; i++)
            if (stateOf(&b->impls[i]) == WeakImpl_Live && !Heap_isMarked(cellOf(&b->impls[i])))
                setState(&b->impls[i], WeakImpl_Dead);
}

/// An owner may make and clear handles meanwhile: the block that is looked at stays, one that is added is reached.
void WeakSet_sweep(WeakSet *set)
{
    for (WeakBlock *b = set->head, *next; b; b = next) {
        b->isIterationTarget = true;
        for (uint32_t i = 0; i < weakImplsPerBlock; i++) {
            WeakImpl *w = &b->impls[i];
            if (stateOf(w) != WeakImpl_Dead)
                continue;
            const WeakHandleOwner *owner = ownerOf(w);
            JSCell *cell = cellOf(w);
            void *context = atomic_load_explicit(&w->context, memory_order_relaxed);
            setState(w, WeakImpl_Finalized);
            if (owner && owner->finalize)
                owner->finalize(set->vm, cell, context);
        }
        b->isIterationTarget = false;
        next = b->next;
    }
    releaseBlocks(set, false);
}
void WeakSet_shrink(WeakSet *set) { releaseBlocks(set, true); }
void WeakSet_lastChanceToFinalize(WeakSet *set)
{
    bool again;
    do {
        for (WeakBlock *b = set->head; b; b = b->next)
            for (uint32_t i = 0; i < weakImplsPerBlock; i++)
                if (stateOf(&b->impls[i]) == WeakImpl_Live)
                    setState(&b->impls[i], WeakImpl_Dead);
        WeakSet_sweep(set);
        again = false;
        for (WeakBlock *b = set->head; b; b = b->next)
            again |= hasHandlesIn(b, WeakImpl_Live, WeakImpl_Live);
    } while (again);
}
bool WeakSet_isEmpty(const WeakSet *set)
{
    for (WeakBlock *b = set->head; b; b = b->next)
        if (!isEmpty(b))
            return false;
    return true;
}
