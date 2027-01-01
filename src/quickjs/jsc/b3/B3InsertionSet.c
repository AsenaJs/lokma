/// JavaScriptCore: b3/B3InsertionSet.cpp, B3BlockInsertionSet.cpp, B3GenericBlockInsertionSet.h (BSD, two clauses). Many insertions in one move, written anew in C.
#include "B3Internal.h"

void B3InsertionSet_init(B3InsertionSet *s, B3Procedure *p)
{
    *s = (B3InsertionSet){ .proc = p };
}

B3Value *B3InsertionSet_insertValue(B3InsertionSet *s, uint32_t index, B3Value *v)
{
    typeof(*s->insertions.data) entry = { index, v };
    Vector_append(s->proc->arena, &s->insertions, entry);
    return v;
}

B3Value *B3InsertionSet_insertBottom(B3InsertionSet *s, uint32_t index, B3Origin origin, B3Type type)
{
    if (B3Type_isTuple(type))
        return B3InsertionSet_insertValue(s, index, B3Procedure_addBottom(s->proc, origin, type));
    if (!s->bottomForType[type])
        s->bottomForType[type] = B3InsertionSet_insertValue(s, index, B3Procedure_addBottom(s->proc, origin, type));
    else {
        Vector_for(&s->insertions, i) {
            if (s->insertions.data[i].value == s->bottomForType[type]) {
                if (index < s->insertions.data[i].index)
                    s->insertions.data[i].index = index;
                break;
            }
        }
    }
    return s->bottomForType[type];
}

uint32_t B3InsertionSet_execute(B3InsertionSet *s, B3BasicBlock *block)
{
    uint32_t count = s->insertions.size;
    if (!count)
        return 0;
    Vector_for(&s->insertions, i)
        s->insertions.data[i].value->owner = block;
    for (uint32_t i = 1; i < count; i++) {
        typeof(*s->insertions.data) entry = s->insertions.data[i];
        uint32_t at = i;
        for (; at && s->insertions.data[at - 1].index > entry.index; at--)
            s->insertions.data[at] = s->insertions.data[at - 1];
        s->insertions.data[at] = entry;
    }
    uint32_t old = block->values.size;
    B3_check(s->insertions.data[count - 1].index <= old, "insertion behind the end");
    Vector_reserve(s->proc->arena, &block->values, old + count);
    block->values.size = old + count;
    uint32_t from = old, to = old + count;
    for (uint32_t i = count; i--;) {
        uint32_t index = s->insertions.data[i].index;
        while (from > index)
            block->values.data[--to] = block->values.data[--from];
        block->values.data[--to] = s->insertions.data[i].value;
    }
    s->insertions.size = 0;
    memset(s->bottomForType, 0, sizeof s->bottomForType);
    return count;
}

B3BasicBlock *B3BlockInsertionSet_splitForward(B3BlockInsertionSet *s, B3BasicBlock *block, uint32_t *at, B3InsertionSet *values, double frequency)
{
    uint32_t valueIndex = *at;
    B3Value *value = block->values.data[valueIndex];
    B3Procedure *p = s->proc;

    B3BasicBlock *result = Arena_allocate(p->arena, sizeof *result);
    result->arena = p->arena;
    result->index = UINT32_MAX;
    result->frequency = frequency == frequency ? frequency : block->frequency;
    typeof(*s->insertions.data) entry = { block->index, result };
    Vector_append(p->arena, &s->insertions, entry);

    Vector_reserve(p->arena, &result->values, valueIndex + 1);
    for (uint32_t i = 0; i < valueIndex; i++)
        B3BasicBlock_append(p, result, block->values.data[i]);
    B3BasicBlock_append(p, result, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, value->origin, 0, NULL));
    B3BasicBlock_setSuccessor(result, (B3FrequentedBlock){ block, FrequencyClass_Normal });
    if (values)
        B3InsertionSet_execute(values, result);

    block->values.size -= valueIndex;
    memmove(block->values.data, block->values.data + valueIndex, block->values.size * sizeof *block->values.data);
    *at = 0;

    result->predecessors = block->predecessors;
    block->predecessors = (typeof(block->predecessors)){ 0 };
    B3BasicBlock_addPredecessor(block, result);
    Vector_for(&result->predecessors, i)
        B3BasicBlock_replaceSuccessor(result->predecessors.data[i], block, result);
    return result;
}

bool B3BlockInsertionSet_execute(B3BlockInsertionSet *s)
{
    uint32_t count = s->insertions.size;
    if (!count)
        return false;
    for (uint32_t i = 1; i < count; i++) {
        typeof(*s->insertions.data) entry = s->insertions.data[i];
        uint32_t at = i;
        for (; at && s->insertions.data[at - 1].index > entry.index; at--)
            s->insertions.data[at] = s->insertions.data[at - 1];
        s->insertions.data[at] = entry;
    }
    B3Procedure *p = s->proc;
    uint32_t old = p->blocks.size;
    Vector_reserve(p->arena, &p->blocks, old + count);
    p->blocks.size = old + count;
    uint32_t from = old, to = old + count;
    for (uint32_t i = count; i--;) {
        uint32_t index = s->insertions.data[i].index;
        while (from > index)
            p->blocks.data[--to] = p->blocks.data[--from];
        p->blocks.data[--to] = s->insertions.data[i].block;
    }
    uint32_t live = 0;
    Vector_for(&p->blocks, i) {
        if (p->blocks.data[i])
            p->blocks.data[live++] = p->blocks.data[i];
    }
    p->blocks.size = live;
    Vector_for(&p->blocks, i)
        p->blocks.data[i]->index = i;
    s->insertions.size = 0;
    B3Procedure_invalidateCFG(p);
    return true;
}
