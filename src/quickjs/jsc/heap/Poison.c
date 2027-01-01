/// 5.Q8: see Poison.h. The order of death, the overwriting, and a report that names the kind of the dead cell.
#ifdef HEAP_POISON
#include "Poison.h"
#include "HeapInternals.h"
#include "CodeLife.h"
#include <errno.h>
#include <sanitizer/asan_interface.h>
#include <stdio.h>
#include <stdlib.h>

uint32_t Poison_seed;
/// POISON=<seed> in front of any program that is linked with this file.
__attribute__((constructor)) static void readSeed(void)
{
    const char *seed = getenv("POISON");
    if (seed) {
        char *end;
        errno = 0;
        unsigned long value = strtoul(seed, &end, 10);
        RELEASE_ASSERT(!errno && end != seed && !*end && value <= UINT32_MAX);
        if (value) {
            uint64_t probe = 0;
            __asan_poison_memory_region(&probe, sizeof probe);
            bool works = __asan_address_is_poisoned(&probe);
            __asan_unpoison_memory_region(&probe, sizeof probe);
            if (!works) {
                fprintf(stderr, "POISON: AddressSanitizer user poisoning is disabled (check ASAN_OPTIONS=allow_user_poisoning)\n");
                abort();
            }
        }
        Poison_seed = (uint32_t)value;
    }
}

typedef struct Death { uintptr_t cell; const char *name; uint32_t size, collection; uint64_t sequence; } Death;
struct PoisonState {
    struct PoisonState *next;
    Death *deaths;
    uint32_t deathCapacity, deathCount, collectionNumber;
    uint64_t randomState, destroyed;
    bool planted;
};

static Lock registryLock;
static PoisonState *poisonStates;
static uint64_t nextDeathSequence;
static Lock marksLock;
static _Thread_local const char *dyingName;
static _Thread_local uintptr_t dyingCell;
static _Thread_local bool inRegistry;

static PoisonState *stateFor(MarkedSpace *space)
{
    PoisonState *state = space->poison;
    if (state)
        return state;
    state = calloc(1, sizeof *state);
    if (!state)
        crashBecauseMemoryIsExhausted("poison state");
    state->randomState = Poison_seed * UINT64_C(0x9e3779b97f4a7c15);
    inRegistry = true;
    Lock_lock(&registryLock);
    state->next = poisonStates;
    poisonStates = state;
    Lock_unlock(&registryLock);
    inRegistry = false;
    space->poison = state;
    return state;
}

void Poison_destroySpace(MarkedSpace *space)
{
    PoisonState *state = space->poison;
    if (!state)
        return;
    space->poison = NULL;
    inRegistry = true;
    Lock_lock(&registryLock);
    for (PoisonState **cursor = &poisonStates; *cursor; cursor = &(*cursor)->next)
        if (*cursor == state) {
            *cursor = state->next;
            break;
        }
    Lock_unlock(&registryLock);
    inRegistry = false;
    free(state->deaths);
    free(state);
}

static uint32_t randomBelow(PoisonState *state, uint32_t n)
{
    state->randomState ^= state->randomState << 13;
    state->randomState ^= state->randomState >> 7;
    state->randomState ^= state->randomState << 17;
    return (uint32_t)((state->randomState >> 16) % n);
}

void Poison_close(void *start, size_t bytes)
{
    if (Poison_seed)
        __asan_poison_memory_region(start, bytes);
}
void Poison_open(void *start, size_t bytes)
{
    if (Poison_seed)
        __asan_unpoison_memory_region(start, bytes);
}

static Death *placeOf(Death *table, uint32_t capacity, uintptr_t cell)
{
    uint32_t i = (uint32_t)((cell >> 3) * UINT64_C(0x9e3779b97f4a7c15) >> 32) & (capacity - 1);
    while (table[i].cell && table[i].cell != cell)
        i = (i + 1) & (capacity - 1);
    return &table[i];
}
static void remember(PoisonState *state, uintptr_t cell, const char *name, size_t size)
{
    Death *larger = NULL, *oldDeaths = NULL;
    uint32_t newCapacity = state->deathCapacity;
    if (state->deathCount * 2 >= state->deathCapacity) {
        if (state->deathCapacity >= (1u << 30))
            crashBecauseMemoryIsExhausted("cell death table");
        newCapacity = state->deathCapacity ? state->deathCapacity * 2 : 1 << 14;
        larger = calloc(newCapacity, sizeof *larger);
        if (!larger)
            crashBecauseMemoryIsExhausted("cell death table");
        for (uint32_t i = 0; i < state->deathCapacity; i++)
            if (state->deaths[i].cell)
                *placeOf(larger, newCapacity, state->deaths[i].cell) = state->deaths[i];
    }
    inRegistry = true;
    Lock_lock(&registryLock);
    if (larger) {
        oldDeaths = state->deaths;
        state->deaths = larger;
        state->deathCapacity = newCapacity;
    }
    Death *d = placeOf(state->deaths, state->deathCapacity, cell);
    state->deathCount += !d->cell;
    *d = (Death){ cell, name, (uint32_t)size, state->collectionNumber, ++nextDeathSequence };
    Lock_unlock(&registryLock);
    inRegistry = false;
    free(oldDeaths);
}

/// The sanitizer calls it in front of its report.
void __asan_on_error(void)
{
    uintptr_t address = (uintptr_t)__asan_get_report_address();
    if (dyingName)
        fprintf(stderr, "POISON: while the finalizer of a %s (%#lx) ran\n", dyingName, (unsigned long)dyingCell);
    if (inRegistry)
        return;
    Death best = { 0 };
    uint32_t totalCollections = 0;
    inRegistry = true;
    Lock_lock(&registryLock);
    for (const PoisonState *state = poisonStates; state; state = state->next) {
        for (uint32_t i = 0; i < state->deathCapacity; i++) {
            const Death *d = &state->deaths[i];
            if (d->cell && address >= d->cell && address < d->cell + d->size && (!best.cell || d->sequence > best.sequence)) {
                best = *d;
                totalCollections = state->collectionNumber;
            }
        }
    }
    Lock_unlock(&registryLock);
    inRegistry = false;
    if (best.cell)
        fprintf(stderr, "POISON: byte %lu of a dead %s of %u bytes, destroyed at the end of collection %u of %u (seed %u)\n", (unsigned long)(address - best.cell), best.name, best.size, best.collection,
            totalCollections, Poison_seed);
}

__attribute__((no_sanitize("address"))) static void overwrite(void *cell, size_t bytes)
{
    volatile uint32_t *word = cell;
    word[0] = 0;
    for (size_t i = 1; i < bytes / sizeof *word; i++)
        word[i] = 0xbadbeef0;
}

static bool isBorn(const void *cell) { return *(const uint32_t *)cell && *(const uint32_t *)cell != 0xbadbeef0; }

typedef struct Doomed { void *cell; const char *name; uint8_t kind; bool visited; uint32_t firstChild, childCount; } Doomed;
typedef struct DoomedList { Doomed *all; uint32_t count, capacity; bool wantsAll; } DoomedList;

static void addIfDoomed(DoomedList *l, void *cell, uint8_t kind, bool isLive)
{
    if ((isLive && !l->wantsAll) || __asan_address_is_poisoned(cell))
        return;
    if (l->count == l->capacity)
        l->all = realloc(l->all, (l->capacity = l->capacity ? l->capacity * 2 : 1024) * sizeof *l->all);
    if (!l->all)
        crashBecauseMemoryIsExhausted("dead cells");
    const char *name = !isJSCellKind(kind) ? "storage" : !isBorn(cell) ? "cell that was never finished" : JSCell_classInfo(cell)->className;
    l->all[l->count++] = (Doomed){ .cell = cell, .name = name, .kind = kind };
}

static void gather(MarkedSpace *s, DoomedList *l)
{
    for (BlockDirectory *d = s->firstDirectory; d; d = d->nextDirectory)
        for (uint32_t i = 0; i < d->blockCount; i++) {
            MarkedBlockHandle *h = d->blocks[i].handle;
            if (!h)
                continue;
            for (uint32_t atom = h->startAtom; atom < endAtom; atom += h->atomsPerCell) {
                void *cell = (char *)h->block + atom * atomSize;
                addIfDoomed(l, cell, h->cellKind, MarkedBlockHandle_isLive(h, cell));
            }
        }
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++) {
        PreciseAllocation *p = s->preciseAllocations[i];
        if (p->hasValidCell)
            addIfDoomed(l, PreciseAllocation_cell(p), p->subspace->heapCellType->cellKind, PreciseAllocation_isLive(p));
    }
}

/// The mark function of a CodeBlock enters it into the list of the blocks that this collection visited. A dead one leaves it again, or the next collection reads it there.
static void forgetVisitedCode(VM *vm)
{
    __attribute__((weak)) CodeLife **VM_codeLife(VM *);
    CodeLife *life = VM_codeLife ? *VM_codeLife(vm) : NULL;
    if (!life)
        return;
    for (uint32_t i = 0; i < life->visited.count; i++)
        life->visited.data[i]->isInCodeBlockSpaceSet = false;
    life->visited.count = 0;
}

#include "marks_check.h"

/// Children before parents: the order in which a walk in depth leaves the cells. A ring is cut where the walk came in.
static void orderByEdges(Heap *h, DoomedList *l, uint32_t *order)
{
    AddressMap numbers = { 0 };
    for (uint32_t i = 0; i < l->count; i++)
        AddressMap_add(&numbers, (uintptr_t)l->all[i].cell)->count = i + 1;
    uint32_t *children = NULL, childCount = 0, childCapacity = 0;
    for (uint32_t i = 0; i < l->count; i++) {
        Doomed *d = &l->all[i];
        d->firstChild = childCount;
        if (!isJSCellKind(d->kind) || !isBorn(d->cell))
            continue;
        AddressMap seen = { 0 };
        SlotVisitor v = { .heap = h, .opaqueRoots = &(ConcurrentPtrHashSet){ 0 }, .verifier = &seen, .scope = CollectionScope_Full, .markingVersion = h->visitor.markingVersion, .currentCell = d->cell };
        JSCell_classInfo(d->cell)->methodTable.visitChildren(d->cell, &v);
        for (uint32_t k = 0; k < seen.capacity; k++) {
            struct AddressEntry *child = seen.table[k].key ? AddressMap_find(&numbers, seen.table[k].key) : NULL;
            if (!child)
                continue;
            if (childCount == childCapacity)
                children = realloc(children, (childCapacity = childCapacity ? childCapacity * 2 : 4096) * sizeof *children);
            if (!children)
                crashBecauseMemoryIsExhausted("dead cell edges");
            children[childCount++] = child->count - 1;
        }
        d->childCount = childCount - d->firstChild;
        AddressMap_clear(&seen);
        ConcurrentPtrHashSet_clear(v.opaqueRoots);
        MarkStack_clear(&v.collectorStack);
        MarkStack_clear(&v.mutatorStack);
    }
    forgetVisitedCode(h->vm);
    uint32_t *roots = malloc((l->count + 1) * sizeof *roots), *path = malloc((l->count + 1) * sizeof *path), done = 0;
    if (!roots || !path)
        crashBecauseMemoryIsExhausted("dead cell walk");
    memcpy(roots, order, l->count * sizeof *roots);
    for (uint32_t i = 0; i < l->count; i++) {
        uint32_t depth = 0;
        if (l->all[roots[i]].visited)
            continue;
        l->all[roots[i]].visited = true;
        path[depth++] = roots[i];
        while (depth) {
            Doomed *d = &l->all[path[depth - 1]];
            if (!d->childCount) {
                order[done++] = path[--depth];
                continue;
            }
            uint32_t child = children[d->firstChild + --d->childCount];
            if (!l->all[child].visited) {
                l->all[child].visited = true;
                path[depth++] = child;
            }
        }
    }
    RELEASE_ASSERT(done == l->count);
    if (Poison_seed % 3 == 2)
        for (uint32_t i = 0; i < done / 2; i++) {
            uint32_t other = order[i];
            order[i] = order[done - 1 - i];
            order[done - 1 - i] = other;
        }
    free(roots), free(path), free(children);
    AddressMap_clear(&numbers);
}

static bool shouldDestroyCell(void *cell, uint8_t kind, const HeapCellType *type, bool all)
{
    if (type->destruction == DoesNotNeedDestruction || HeapCell_isZapped(cell))
        return false;
    if (isJSCellKind(kind) && !isBorn(cell))
        return false;
    if (all || HeapCell_isPreciseAllocation(cell))
        return true;
    MarkedBlockHandle *h = MarkedBlock_blockFor(cell)->handle;
    return BlockDirectory_is(h->directory, Block_destructible, h->index);
}

static void finalizeHandlesBeside(void *cell, bool all)
{
    WeakSet *set = HeapCell_isPreciseAllocation(cell) ? &PreciseAllocation_fromCell(cell)->weakSet : &MarkedBlock_blockFor(cell)->handle->weakSet;
    if (!set->head)
        return;
    dyingName = "weak handle", dyingCell = (uintptr_t)cell;
    if (all)
        WeakSet_lastChanceToFinalize(set);
    else
        WeakSet_sweep(set);
    dyingName = NULL;
}

void Poison_destroyDead(MarkedSpace *space, bool all)
{
    if (!Poison_seed)
        return;
    Heap *h = VM_heap(space->vm);
    PoisonState *state = stateFor(space);
    inRegistry = true;
    Lock_lock(&registryLock);
    state->collectionNumber++;
    Lock_unlock(&registryLock);
    inRegistry = false;
    const char *marks = getenv("MARKS");
    if (marks && !all && space->collectionScope == CollectionScope_Full) {
        Lock_lock(&marksLock);
        marksCheck(h);
        Lock_unlock(&marksLock);
        forgetVisitedCode(h->vm);
    }
    if (marks && all) {
        Lock_lock(&marksLock);
        marksSay(marks);
        Lock_unlock(&marksLock);
    }
    DoomedList l = { .wantsAll = all };
    gather(space, &l);
    uint32_t *order = malloc((l.count + 1) * sizeof *order);
    if (!order)
        crashBecauseMemoryIsExhausted("dead cell order");
    for (uint32_t i = 0; i < l.count; i++) {
        uint32_t j = randomBelow(state, i + 1);
        if (i != j)
            order[i] = order[j];
        order[j] = i;
    }
    if (Poison_seed % 3)
        orderByEdges(h, &l, order);
    bool wasSweeping = space->isSweeping;
    space->isSweeping = true;
    for (uint32_t i = 0; i < l.count; i++) {
        void *cell = l.all[order[i]].cell;
        uint8_t kind = l.all[order[i]].kind;
        size_t size = HeapCell_cellSize(cell);
        const HeapCellType *type = HeapCell_subspace(cell)->heapCellType;
        const char *name = l.all[order[i]].name;
        finalizeHandlesBeside(cell, all);
        if (shouldDestroyCell(cell, kind, type, all)) {
            dyingName = name, dyingCell = (uintptr_t)cell;
            type->destroy(space->vm, cell);
            dyingName = NULL;
        }
        overwrite(cell, size);
        remember(state, (uintptr_t)cell, name, size);
        __asan_poison_memory_region(cell, size);
    }
    space->isSweeping = wasSweeping;
    state->destroyed += l.count;
    if (getenv("PLANT") && l.count > 9 && !state->planted && (state->planted = true))
        fprintf(stderr, "planted read: %u\n", *(volatile uint32_t *)l.all[order[0]].cell);
    if (all && getenv("POISON_SAY"))
        fprintf(stderr, "POISON: %lu cells destroyed in %u collections, seed %u\n", (unsigned long)state->destroyed, state->collectionNumber, Poison_seed);
    free(order), free(l.all);
}

void Poison_show(LocalAllocator *a)
{
    if (!a->isHidden)
        return;
    a->isHidden = false;
    a->freeList = a->hidden;
}
void Poison_hide(LocalAllocator *a)
{
    if (!Poison_seed || a->isHidden)
        return;
    a->isHidden = true;
    a->hidden = a->freeList;
    FreeList_clear(&a->freeList);
}
void *Poison_born(LocalAllocator *a, void *cell)
{
    if (Poison_seed && cell)
        __asan_unpoison_memory_region(cell, a->freeList.cellSize);
    return cell;
}
#endif
