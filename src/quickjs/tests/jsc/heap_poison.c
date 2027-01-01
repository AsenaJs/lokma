#include "HeapInternals.h"
#include <sanitizer/asan_interface.h>

#define DEFAULT_OF(type, name, value) .name = value,
OptionsStorage Options = { FOR_EACH_JSC_OPTION(DEFAULT_OF) };

typedef struct TestCell {
    JSDestructibleObject base;
    struct TestCell *child;
    unsigned id;
} TestCell;

static Heap *heap;
static VM *vm = (VM *)&heap;
static unsigned finalized[32], count;

Heap *VM_heap(VM *owner) { return *(Heap **)owner; }

static void visit(JSCell *cell, SlotVisitor *visitor)
{
    SlotVisitor_appendCell(visitor, ((TestCell *)cell)->child);
}

static void destroy(VM *owner, JSCell *cell)
{
    TestCell *node = (TestCell *)cell;
    RELEASE_ASSERT(owner == vm && count < 32);
    finalized[count++] = node->id;
}

static const ClassInfo info = { .className = "TestCell", .methodTable = { .visitChildren = visit, .destroy = destroy } };

const ClassInfo *JSCell_classInfo(const JSCell *cell)
{
    RELEASE_ASSERT(cell->structureID == 1);
    return &info;
}

static TestCell *makeCell(unsigned id, size_t size)
{
    TestCell *node = Heap_allocate(vm, size, (CellAttributes){ NeedsDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    RELEASE_ASSERT(!__asan_region_is_poisoned(node, size));
    memset(node, 0, size);
    node->base.object.cell.structureID = 1;
    node->base.object.cell.cellState = DefinitelyWhite;
    node->base.classInfo = &info;
    node->id = id;
    return node;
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
}
