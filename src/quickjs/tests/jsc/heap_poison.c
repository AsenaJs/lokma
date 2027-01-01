#include "HeapInternals.h"
#include <pthread.h>
#include <sanitizer/asan_interface.h>

#define DEFAULT_OF(type, name, value) .name = value,
OptionsStorage Options = { FOR_EACH_JSC_OPTION(DEFAULT_OF) };

typedef struct TestCell {
    JSDestructibleObject base;
    struct TestCell *child;
    unsigned id;
} TestCell;

typedef struct OptionalCell {
    JSDestructibleObject base;
    unsigned *destroyedFlags;
    unsigned id;
} OptionalCell;

typedef struct WorkerCell {
    JSDestructibleObject base;
    struct WorkerCell *child;
    unsigned *finalized;
    unsigned *count;
    unsigned id;
} WorkerCell;

static Heap *heap;
static VM *vm = (VM *)&heap;
static unsigned finalized[32], count;

Heap *VM_heap(VM *owner) { return *(Heap **)owner; }

static void visitTest(JSCell *cell, SlotVisitor *visitor)
{
    SlotVisitor_appendCell(visitor, ((TestCell *)cell)->child);
}

static void destroyTest(VM *owner, JSCell *cell)
{
    TestCell *node = (TestCell *)cell;
    RELEASE_ASSERT(owner == vm && count < 32);
    finalized[count++] = node->id;
}

static void visitOptional(JSCell *cell, SlotVisitor *visitor)
{
    (void)cell, (void)visitor;
}

static void destroyOptional(VM *owner, JSCell *cell)
{
    (void)owner;
    OptionalCell *node = (OptionalCell *)cell;
    RELEASE_ASSERT(node->id < 5);
    node->destroyedFlags[node->id]++;
}

static void visitWorker(JSCell *cell, SlotVisitor *visitor)
{
    SlotVisitor_appendCell(visitor, ((WorkerCell *)cell)->child);
}

static void destroyWorker(VM *owner, JSCell *cell)
{
    (void)owner;
    WorkerCell *node = (WorkerCell *)cell;
    RELEASE_ASSERT(*node->count < 32);
    node->finalized[(*node->count)++] = node->id;
}

static const ClassInfo testInfo = { .className = "TestCell", .methodTable = { .visitChildren = visitTest, .destroy = destroyTest } };
static const ClassInfo optionalInfo = { .className = "OptionalCell", .methodTable = { .visitChildren = visitOptional, .destroy = destroyOptional } };
static const ClassInfo workerInfo = { .className = "WorkerCell", .methodTable = { .visitChildren = visitWorker, .destroy = destroyWorker } };

const ClassInfo *JSCell_classInfo(const JSCell *cell)
{
    if (cell->structureID == 1)
        return &testInfo;
    if (cell->structureID == 2)
        return &optionalInfo;
    if (cell->structureID == 3)
        return &workerInfo;
    RELEASE_ASSERT(false);
}

static TestCell *makeCell(unsigned id, size_t size)
{
    TestCell *node = Heap_allocate(vm, size, (CellAttributes){ NeedsDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    RELEASE_ASSERT(!__asan_region_is_poisoned(node, size));
    memset(node, 0, size);
    node->base.object.cell.structureID = 1;
    node->base.object.cell.cellState = DefinitelyWhite;
    node->base.classInfo = &testInfo;
    node->id = id;
    return node;
}

static void *allocateFromSubspace(VM *owner, CompleteSubspace *subspace, size_t size)
{
    LocalAllocator *allocator = CompleteSubspace_allocatorFor(subspace, size, true);
    void *cell = allocator ? LocalAllocator_allocate(owner, allocator, MarkedSpace_sizeClassFor(size), AllocationFailureMode_Assert)
                           : CompleteSubspace_allocateSlow(subspace, size, AllocationFailureMode_Assert);
    RELEASE_ASSERT(cell && !__asan_region_is_poisoned(cell, size));
    return cell;
}

static OptionalCell *makeOptionalCell(VM *owner, CompleteSubspace *subspace, unsigned id, size_t size, unsigned *destroyedFlags)
{
    OptionalCell *node = allocateFromSubspace(owner, subspace, size);
    memset(node, 0, size);
    node->base.object.cell.structureID = 2;
    node->base.object.cell.cellState = DefinitelyWhite;
    node->base.classInfo = &optionalInfo;
    node->destroyedFlags = destroyedFlags;
    node->id = id;
    return node;
}

static void testMayNeedDestruction(void)
{
    Heap *localHeap = NULL;
    VM *localVm = (VM *)&localHeap;
    localHeap = Heap_create(localVm, HeapType_Small);
    Heap_setStackOrigin(localVm, NULL);
    HeapCellType optionalType = { .destruction = MayNeedDestruction, .cellKind = HeapCell_JSCell, .destroy = destroyOptional };
    CompleteSubspace silentSpace, notifiedSpace;
    CompleteSubspace_initialize(&silentSpace, &localHeap->objectSpace, "optionalSilent", &optionalType, &localHeap->objectSpace.defaultAllocator);
    CompleteSubspace_initialize(&notifiedSpace, &localHeap->objectSpace, "optionalNotified", &optionalType, &localHeap->objectSpace.defaultAllocator);
    unsigned destroyedFlags[5] = { 0 };

    OptionalCell *skipped = makeOptionalCell(localVm, &silentSpace, 0, sizeof(OptionalCell), destroyedFlags);
    OptionalCell *keptLive = makeOptionalCell(localVm, &silentSpace, 1, sizeof(OptionalCell), destroyedFlags);
    Heap_protectCell(localVm, (JSCell *)keptLive);

    OptionalCell *notified = makeOptionalCell(localVm, &notifiedSpace, 2, sizeof(OptionalCell), destroyedFlags);
    OptionalCell *notifiedLive = makeOptionalCell(localVm, &notifiedSpace, 4, sizeof(OptionalCell), destroyedFlags);
    Heap_protectCell(localVm, (JSCell *)notifiedLive);
    HeapCell_notifyNeedsDestruction(notified);

    OptionalCell *precise = makeOptionalCell(localVm, &silentSpace, 3, 12000, destroyedFlags);
    (void)precise;

    Heap_collectNow(localVm, CollectionScope_Full);
    RELEASE_ASSERT(destroyedFlags[0] == 0 && destroyedFlags[1] == 0 && destroyedFlags[2] == 1 && destroyedFlags[3] == 1 && destroyedFlags[4] == 0);
    RELEASE_ASSERT(Heap_isMarked(keptLive) && Heap_isMarked(notifiedLive));
    if (Poison_seed) {
        RELEASE_ASSERT(__asan_address_is_poisoned(skipped));
        RELEASE_ASSERT(__asan_address_is_poisoned(notified));
        RELEASE_ASSERT(!HeapCell_isPendingDestruction(skipped));
        RELEASE_ASSERT(!HeapCell_isPendingDestruction(notified));
    }

    Heap_unprotectCell(localVm, (JSCell *)keptLive);
    Heap_unprotectCell(localVm, (JSCell *)notifiedLive);
    Heap_destroy(localHeap);
    RELEASE_ASSERT(destroyedFlags[1] == 1 && destroyedFlags[2] == 1 && destroyedFlags[3] == 1 && destroyedFlags[4] == 1);
    if (Poison_seed)
        RELEASE_ASSERT(destroyedFlags[0] == 0);
}

static WorkerCell *makeWorkerCell(VM *owner, unsigned id, size_t size, unsigned *finalizedOut, unsigned *countOut)
{
    WorkerCell *node = Heap_allocate(owner, size, (CellAttributes){ NeedsDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    RELEASE_ASSERT(!__asan_region_is_poisoned(node, size));
    memset(node, 0, size);
    node->base.object.cell.structureID = 3;
    node->base.object.cell.cellState = DefinitelyWhite;
    node->base.classInfo = &workerInfo;
    node->finalized = finalizedOut;
    node->count = countOut;
    node->id = id;
    return node;
}

static void *runWorkerHeap(void *arg)
{
    (void)arg;
    for (unsigned round = 0; round < 3; round++) {
        Heap *localHeap = NULL;
        VM *localVm = (VM *)&localHeap;
        unsigned localFinalized[32], localCount = 0;
        localHeap = Heap_create(localVm, HeapType_Small);
        Heap_setStackOrigin(localVm, NULL);
        WorkerCell *root = makeWorkerCell(localVm, 0, sizeof(WorkerCell), localFinalized, &localCount);
        root->child = makeWorkerCell(localVm, 1, sizeof(WorkerCell), localFinalized, &localCount);
        Heap_protectCell(localVm, (JSCell *)root);
        WorkerCell *parent = makeWorkerCell(localVm, 2, sizeof(WorkerCell), localFinalized, &localCount);
        parent->child = makeWorkerCell(localVm, 3, 12000, localFinalized, &localCount);
        parent->child->child = makeWorkerCell(localVm, 4, sizeof(WorkerCell), localFinalized, &localCount);
        Heap_collectNow(localVm, CollectionScope_Full);
        RELEASE_ASSERT(localCount == 3 && Heap_isMarked(root) && Heap_isMarked(root->child));
        if (Poison_seed % 3 == 1)
            RELEASE_ASSERT(localFinalized[0] == 4 && localFinalized[1] == 3 && localFinalized[2] == 2);
        if (Poison_seed % 3 == 2)
            RELEASE_ASSERT(localFinalized[0] == 2 && localFinalized[1] == 3 && localFinalized[2] == 4);
        for (unsigned i = 5; i < 12; i++)
            makeWorkerCell(localVm, i, sizeof(WorkerCell), localFinalized, &localCount);
        Heap_collectNow(localVm, CollectionScope_Eden);
        RELEASE_ASSERT(localCount == 10);
        Heap_unprotectCell(localVm, (JSCell *)root);
        Heap_destroy(localHeap);
        RELEASE_ASSERT(localCount == 12);
        unsigned seen = 0;
        for (unsigned i = 0; i < localCount; i++) {
            RELEASE_ASSERT(localFinalized[i] < localCount);
            seen |= 1u << localFinalized[i];
        }
        RELEASE_ASSERT(seen == (1u << localCount) - 1);
    }
    return NULL;
}

static void testConcurrentHeaps(void)
{
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; i++)
        RELEASE_ASSERT(!pthread_create(&threads[i], NULL, runWorkerHeap, NULL));
    for (unsigned i = 0; i < 4; i++)
        RELEASE_ASSERT(!pthread_join(threads[i], NULL));
}

int main(void)
{
    heap = Heap_create(vm, HeapType_Small);
    Heap_setStackOrigin(vm, NULL);
    TestCell *root = makeCell(0, sizeof(TestCell));
    root->child = makeCell(1, sizeof(TestCell));
    Heap_protectCell(vm, (JSCell *)root);
    TestCell *parent = makeCell(2, sizeof(TestCell));
    parent->child = makeCell(3, 12000);
    parent->child->child = makeCell(4, sizeof(TestCell));
    Heap_collectNow(vm, CollectionScope_Full);
    RELEASE_ASSERT(count == 3 && Heap_isMarked(root) && Heap_isMarked(root->child));
    RELEASE_ASSERT(root->child->id == 1);
    if (Poison_seed) {
        RELEASE_ASSERT(__asan_address_is_poisoned(parent));
        if (Poison_seed % 3 == 1)
            RELEASE_ASSERT(finalized[0] == 4 && finalized[1] == 3 && finalized[2] == 2);
        if (Poison_seed % 3 == 2)
            RELEASE_ASSERT(finalized[0] == 2 && finalized[1] == 3 && finalized[2] == 4);
    }
    TestCell *cycle = makeCell(5, sizeof(TestCell));
    cycle->child = makeCell(6, sizeof(TestCell));
    cycle->child->child = cycle;
    bool reused = cycle == parent || cycle->child == parent;
    for (unsigned i = 7; i < 17; i++)
        reused |= makeCell(i, sizeof(TestCell)) == parent;
    RELEASE_ASSERT(reused);
    Heap_collectNow(vm, CollectionScope_Eden);
    RELEASE_ASSERT(count == 15 && root->child->id == 1);
    Heap_unprotectCell(vm, (JSCell *)root);
    Heap_destroy(heap);
    RELEASE_ASSERT(count == 17);
    unsigned seen = 0;
    for (unsigned i = 0; i < count; i++) {
        RELEASE_ASSERT(finalized[i] < count);
        seen |= 1u << finalized[i];
        printf("%u ", finalized[i]);
    }
    RELEASE_ASSERT(seen == (1u << count) - 1);
    puts("");
    testMayNeedDestruction();
    testConcurrentHeaps();
}
