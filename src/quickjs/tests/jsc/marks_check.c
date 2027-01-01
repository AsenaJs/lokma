#include "marks_check.h"

#define DEFAULT_OF(type, name, value) .name = value,
OptionsStorage Options = { FOR_EACH_JSC_OPTION(DEFAULT_OF) };

typedef struct TestCell {
    JSDestructibleObject base;
    struct TestCell *child, *missing, *other;
    struct TestCell **external;
    unsigned id;
} TestCell;

static Heap *heap;
static VM *vm = (VM *)&heap;
static unsigned finalized[32], count;

Heap *VM_heap(VM *owner) { return *(Heap **)owner; }

static void visit(JSCell *cell, SlotVisitor *visitor)
{
    TestCell *node = (TestCell *)cell;
    if (node->child)
        SlotVisitor_appendCell(visitor, node->child);
}

static void destroy(VM *owner, JSCell *cell)
{
    TestCell *node = (TestCell *)cell;
    RELEASE_ASSERT(owner == vm && count < 32);
    finalized[count++] = node->id;
    free(node->external);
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
    memset(node, 0, size);
    node->base.object.cell.structureID = 1;
    node->base.object.cell.cellState = DefinitelyWhite;
    node->base.classInfo = &info;
    node->id = id;
    return node;
}

static void check(VM *owner, CollectionScope scope)
{
    if (scope == CollectionScope_Full)
        marksCheck(VM_heap(owner));
}

const ClassInfo JSFunctionWithFields_info = { .className = "Function" };

static void checkClassIdentity(void)
{
    ClassInfo heir = { .className = "Function", .parentClass = &JSFunctionWithFields_info };
    RELEASE_ASSERT(!strcmp(marksClass(&JSFunctionWithFields_info), "JSFunctionWithFields"));
    RELEASE_ASSERT(!strcmp(marksClass(&heir), "JS_CLASS_C_FUNCTION_DATA"));
    heir.methodTable.destroy = destroy;
    RELEASE_ASSERT(!strcmp(marksClass(&heir), "JS_CLASS_C_CLOSURE"));
}

int main(int argc, char **argv)
{
    RELEASE_ASSERT(argc == 2);
    checkClassIdentity();
    heap = Heap_create(vm, HeapType_Small);
    Heap_setStackOrigin(vm, NULL);
    Heap_registerEndOfCollectionPass(End_updateAllocationLimits, check);
    TestCell *root = makeCell(1, sizeof(TestCell));
    root->child = makeCell(2, 12000);
    root->missing = makeCell(3, sizeof(TestCell));
    root->other = makeCell(4, sizeof(TestCell));
    root->external = malloc(sizeof *root->external);
    *root->external = root->missing;
    root->child->missing = root->missing;
    memcpy((char *)root->child + 8192, &root->missing, sizeof root->missing);
    void *interior = (char *)root->child + 160;
    memcpy((char *)root->child + 8200, &interior, sizeof interior);
    Heap_protectCell(vm, (JSCell *)root);
    Heap_protectCell(vm, (JSCell *)root->other);
    Heap_collectNow(vm, CollectionScope_Full);
    RELEASE_ASSERT(count == 1 && finalized[0] == 3);
    RELEASE_ASSERT(Heap_isMarked(root) && Heap_isMarked(root->child) && Heap_isMarked(root->other));
    RELEASE_ASSERT(marksCells == 3 && marksRowCount == 6);
    unsigned missing = 0, other = 0, external = 0;
    for (uint32_t i = 0; i < marksRowCount; i++) {
        MarksRow *r = &marksRows[i];
        if (!r->depth && r->dead && r->place[0] == offsetof(TestCell, missing))
            missing += r->count;
        if (!r->depth && !r->dead && r->place[0] == offsetof(TestCell, other))
            other += r->count;
        if (r->depth == 1 && r->dead && r->place[0] == offsetof(TestCell, external) && !r->place[1])
            external += r->count;
    }
    RELEASE_ASSERT(missing == 2 && other == 1 && external == 1);

    marksSay(argv[1]);
    Heap_unprotectCell(vm, (JSCell *)root->other);
    Heap_unprotectCell(vm, (JSCell *)root);
    Heap_destroy(heap);
    RELEASE_ASSERT(count == 4);
}
