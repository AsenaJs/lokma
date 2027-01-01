/// JavaScriptCore: b3/B3OptimizeAssociativeExpressionTrees.cpp (BSD, two clauses). A tree of one operation on whole numbers becomes a list, the list becomes short, the list becomes a
/// balanced tree. Written anew in C.
#include "B3Lowering.h"

typedef Vector(B3Value *) Leaves;
typedef struct AssociativeTrees { Arena scratch; B3InsertionSet insertionSet; uint32_t *useCounts; } AssociativeTrees;

static bool isAssociative(B3Opcode o) { return o == B3_Add || o == B3_Mul || o == B3_BitAnd || o == B3_BitOr || o == B3_BitXor; }

static int64_t neutralElement(B3Opcode o) { return o == B3_Mul ? 1 : o == B3_BitAnd ? -1 : 0; }

static bool isAbsorbingElement(B3Opcode o, int64_t constant)
{
    if (o == B3_Mul || o == B3_BitAnd)
        return !constant;
    return o == B3_BitOr && constant == -1;
}

static int64_t combineConstants(B3Opcode o, int64_t a, int64_t b)
{
    if (o == B3_Add)
        return (int64_t)((uint64_t)a + (uint64_t)b);
    if (o == B3_Mul)
        return (int64_t)((uint64_t)a * (uint64_t)b);
    return o == B3_BitAnd ? a & b : o == B3_BitOr ? a | b : a ^ b;
}

static B3Value *insertConstant(AssociativeTrees *t, uint32_t index, B3Origin origin, B3Type type, int64_t value)
{
    return B3InsertionSet_insertIntConstant(&t->insertionSet, index, origin, type, value);
}

static void emitValue(AssociativeTrees *t, B3Opcode o, B3Value *v, uint32_t numSeen, uint32_t index, Leaves *results)
{
    if (o == B3_Add && numSeen > 1) {
        B3Value *times = insertConstant(t, index, v->origin, v->type, numSeen);
        Vector_append(&t->scratch, results, B3InsertionSet_insertNew(&t->insertionSet, index, B3Kind_make(B3_Mul), v->origin, v, times, NULL));
        return;
    }
    uint32_t times = o == B3_Mul ? numSeen : o == B3_BitXor ? numSeen % 2 : 1;
    while (times--)
        Vector_append(&t->scratch, results, v);
}

typedef struct Shift {
    uint32_t base, amount, slot;
    bool left;
} Shift;

static int byShift(const void *a, const void *b)
{
    const Shift *x = a, *y = b;
    if (x->base != y->base)
        return x->base < y->base ? -1 : 1;
    if (x->amount != y->amount)
        return x->amount < y->amount ? -1 : 1;
    if (x->left != y->left)
        return x->left ? -1 : 1;
    return (x->slot > y->slot) - (x->slot < y->slot);
}

/// BitOr or BitXor of Shl(value, N) and ZShr(value, M) with N + M = width is RotR(value, M).
static bool foldRotates(AssociativeTrees *t, const B3Value *root, uint32_t index, Leaves *leaves)
{
    if ((root->kind.opcode != B3_BitXor && root->kind.opcode != B3_BitOr) || leaves->size < 2)
        return false;
    uint32_t width = root->type == B3_Int32 ? 32 : 64;
    Vector(Shift) shifts = { 0 };
    uint32_t leftCount = 0;
    Vector_for(leaves, i) {
        B3Value *v = leaves->data[i];
        bool left = v->kind.opcode == B3_Shl;
        if ((!left && v->kind.opcode != B3_ZShr) || !B3Value_hasInt32(v->child[1]))
            continue;
        uint32_t amount = (uint32_t)B3Value_asInt32(v->child[1]) & (width - 1);
        if (!amount)
            continue;
        Shift shift = { v->child[0]->index, left ? width - amount : amount, i, left };
        Vector_append(&t->scratch, &shifts, shift);
        leftCount += left;
    }
    if (!leftCount || leftCount == shifts.size)
        return false;
    qsort(shifts.data, shifts.size, sizeof *shifts.data, byShift);
    bool folded = false;
    for (uint32_t first = 0; first < shifts.size;) {
        Shift group = shifts.data[first];
        uint32_t end = first + 1;
        while (end < shifts.size && shifts.data[end].base == group.base && shifts.data[end].amount == group.amount)
            end++;
        uint32_t right = first;
        while (right < end && shifts.data[right].left)
            right++;
        for (uint32_t left = first; right < end && shifts.data[left].left; left++, right++) {
            uint32_t slot = shifts.data[left].slot;
            B3Value *base = leaves->data[slot]->child[0];
            B3Value *amount = insertConstant(t, index, root->origin, B3_Int32, group.amount);
            leaves->data[slot] = B3InsertionSet_insertNew(&t->insertionSet, index, B3Kind_make(B3_RotR), root->origin, base, amount, NULL);
            leaves->data[shifts.data[right].slot] = NULL;
            folded = true;
        }
        first = end;
    }
    uint32_t size = 0;
    Vector_for(leaves, i) {
        if (leaves->data[i])
            leaves->data[size++] = leaves->data[i];
    }
    Vector_shrink(leaves, size);
    return folded;
}

static int byIndex(const void *a, const void *b)
{
    uint32_t x = (*(B3Value *const *)a)->index, y = (*(B3Value *const *)b)->index;
    return (x > y) - (x < y);
}

static bool optimizeRootedTree(AssociativeTrees *t, B3Value *root, uint32_t index)
{
    B3Opcode o = root->kind.opcode;
    const uint32_t *useCounts = t->useCounts;
    if ((root->child[0]->kind.opcode != o || useCounts[root->child[0]->index] > 1) && (root->child[1]->kind.opcode != o || useCounts[root->child[1]->index] > 1))
        return false;

    Leaves leaves = { 0 }, worklist = { 0 }, optLeaves = { 0 };
    Vector_append(&t->scratch, &worklist, root->child[0]);
    Vector_append(&t->scratch, &worklist, root->child[1]);
    int64_t constant = neutralElement(o);
    uint32_t numVisited = 0;
    while (worklist.size) {
        B3Value *v = Vector_takeLast(&worklist);
        if (v->kind.opcode == o && useCounts[v->index] < 2) {
            Vector_append(&t->scratch, &worklist, v->child[0]);
            Vector_append(&t->scratch, &worklist, v->child[1]);
            continue;
        }
        numVisited++;
        if (B3Value_hasInt(v))
            constant = combineConstants(o, constant, B3Value_asInt(v));
        else
            Vector_append(&t->scratch, &leaves, v);
    }
    if (root->type == B3_Int32)
        constant = (int32_t)constant;
    if (isAbsorbingElement(o, constant)) {
        B3Value_replaceWithIdentity(root, insertConstant(t, index, root->origin, root->type, constant));
        return true;
    }
    bool foldedRotate = foldRotates(t, root, index, &leaves);
    if (numVisited < 4 && !foldedRotate)
        return false;

    if (leaves.size)
        qsort(leaves.data, leaves.size, sizeof *leaves.data, byIndex);
    for (uint32_t i = 0; i < leaves.size;) {
        uint32_t end = i + 1;
        while (end < leaves.size && leaves.data[end] == leaves.data[i])
            end++;
        emitValue(t, o, leaves.data[i], end - i, index, &optLeaves);
        i = end;
    }
    if (constant != neutralElement(o) || !optLeaves.size)
        Vector_append(&t->scratch, &optLeaves, insertConstant(t, index, root->origin, root->type, constant));

    uint32_t leaf = 0;
    for (; leaf + 1 < optLeaves.size; leaf += 2) {
        B3Value *pair = B3InsertionSet_insertNew(&t->insertionSet, index, B3Kind_make(o), root->origin, optLeaves.data[leaf], optLeaves.data[leaf + 1], NULL);
        Vector_append(&t->scratch, &optLeaves, pair);
    }
    B3Value_replaceWithIdentity(root, optLeaves.data[leaf]);
    return true;
}

bool B3_optimizeAssociativeExpressionTrees(B3Procedure *p)
{
    B3PhaseScope_begin(p, "optimizeAssociativeExpressionTrees");
    AssociativeTrees t = { 0 };
    Arena_begin(&t.scratch);
    B3InsertionSet_init(&t.insertionSet, p);
    B3Procedure_resetValueOwners(p);
    uint32_t numValues = p->values.size;
    t.useCounts = Arena_allocate(&t.scratch, (numValues + 1) * sizeof *t.useCounts);
    BitVector expressionTreeRoots = { 0 }, rootOwners = { 0 };
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i], **children = B3Value_children(v);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                const B3Value *child = children[c];
                if (!B3Value_isInteger(child) || !isAssociative(child->kind.opcode))
                    continue;
                if (++t.useCounts[child->index] > 1 || child->kind.opcode != v->kind.opcode) {
                    BitVector_set(&t.scratch, &expressionTreeRoots, child->index);
                    BitVector_set(&t.scratch, &rootOwners, child->owner->index);
                }
            }
        }
    }
    bool changed = false;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block || !BitVector_get(&rootOwners, block->index))
            continue;
        Vector_for(&block->values, i) {
            if (BitVector_get(&expressionTreeRoots, block->values.data[i]->index))
                changed |= optimizeRootedTree(&t, block->values.data[i], i);
        }
        B3InsertionSet_execute(&t.insertionSet, block);
    }
    Arena_end(&t.scratch);
    B3PhaseScope_end(p);
    return changed;
}
