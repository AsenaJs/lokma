#include "../../../jsc/b3/B3Lowering.h"
#include <assert.h>

static void blocks(B3Procedure *p)
{
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *tail = B3Procedure_addBlock(p, 0.5);
    B3BlockInsertionSet set = { .proc = p };
    B3BasicBlock *end = B3BlockInsertionSet_insertAfter(&set, tail, 0.25);
    B3BasicBlock *left = B3BlockInsertionSet_insertAfter(&set, entry, 1);
    B3BasicBlock *right = B3BlockInsertionSet_newBefore(&set, tail);
    assert(B3BlockInsertionSet_execute(&set));
    assert(!B3BlockInsertionSet_execute(&set));
    B3BasicBlock *order[] = { entry, left, right, tail, end };
    assert(p->blocks.size == 5 && end->frequency == 0.25 && right->frequency == tail->frequency);
    Vector_for(&p->blocks, i)
        assert(p->blocks.data[i] == order[i] && order[i]->index == i);
    B3BasicBlock_setSuccessors(entry, B3FrequentedBlock_normal(left), B3FrequentedBlock_rare(right));
    B3BasicBlock_setSuccessor(left, B3FrequentedBlock_normal(tail));
    B3BasicBlock_setSuccessor(right, B3FrequentedBlock_normal(tail));
    B3BasicBlock_setSuccessors(tail, B3FrequentedBlock_normal(left), B3FrequentedBlock_normal(end));
    B3BasicBlock_updatePredecessorsAfter(entry);
    B3BasicBlock_updatePredecessorsAfter(entry);
    assert(!entry->predecessors.size && left->predecessors.size == 2 && right->predecessors.size == 1);
    assert(tail->predecessors.size == 2 && end->predecessors.size == 1 && end->predecessors.data[0] == tail);

    B3Value *x = B3BasicBlock_appendIntConstant(p, entry, NULL, B3_Int64, 42);
    B3Value *sum = B3BasicBlock_appendNew(p, entry, B3Kind_make(B3_Add), NULL, x, x, NULL);
    assert(B3Value_isFree(x) && !B3Value_isFree(sum) && sum->type == B3_Int64);
    B3InsertionSet values;
    B3InsertionSet_init(&values, p);
    B3Value *copy = B3InsertionSet_insertClone(&values, 1, x);
    B3InsertionSet_execute(&values, entry);
    assert(copy != x && entry->values.data[1] == copy && B3Value_asInt64(copy) == 42);
    B3Value *zero = B3Procedure_addPureCall(p, NULL, B3_Int64, x, NULL, NULL);
    assert(B3Value_numChildren(zero) == 1 && B3Value_children(zero)[0] == x);
    B3Value *one = B3Procedure_addPureCall(p, NULL, B3_Int64, x, sum, NULL);
    assert(B3Value_numChildren(one) == 2 && B3Value_children(one)[1] == sum);
    B3Value *call = B3Procedure_addPureCall(p, NULL, B3_Int64, x, sum, copy);
    assert(B3Value_numChildren(call) == 3 && B3Value_children(call)[2] == copy);
    B3BasicBlock_appendNew(p, entry, B3Kind_make(B3_Jump), NULL, NULL, NULL, NULL);
    B3Value *branch = B3BasicBlock_replaceLastWithNew(p, entry, B3Kind_make(B3_Branch), NULL, sum);
    assert(entry->values.size == 4 && Vector_last(&entry->values) == branch && branch->child[0] == sum);
}

static void tables(B3Procedure *p)
{
    assert(!B3Procedure_addDataSection(p, 0) && !p->dataSections.size);
    uint8_t *bytes = B3Procedure_addDataSection(p, 37);
    assert(!((uintptr_t)bytes % 16) && B3DataSection_size(bytes) == 37);
    for (unsigned i = 0; i < 37; i++)
        assert(!bytes[i]);
    void **table = B3Procedure_addDataSection(p, 7 * sizeof(void *));
    B3JumpTable jump = { table, 7, 3, (uint32_t[]){ 6, 0, 4 } };
    void *locations[] = { bytes, bytes + 1, bytes + 2, bytes + 3 };
    B3JumpTable_fill(&jump, locations);
    unsigned expected[] = { 1, 3, 3, 3, 2, 3, 0 };
    for (unsigned i = 0; i < 7; i++)
        assert(table[i] == locations[expected[i]]);
    assert(p->dataSections.size == 2);
    B3Procedure_destroyDataSections(p);
    assert(!p->dataSections.size);
    B3Procedure_destroyDataSections(p);
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    blocks(p);
    tables(p);
    Arena_end(&arena);
    return 0;
}
