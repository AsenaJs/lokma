/// JavaScriptCore: b3/B3BasicBlock.cpp, B3BasicBlockUtils.h (BSD, two clauses). The lists of a block, written anew in C.
#include "B3Internal.h"

void B3BasicBlock_append(B3Procedure *p, B3BasicBlock *block, B3Value *v)
{
    Vector_append(p->arena, &block->values, v);
    v->owner = block;
}

void B3BasicBlock_appendNonTerminal(B3Procedure *p, B3BasicBlock *block, B3Value *v)
{
    B3_check(block->values.size, "appendNonTerminal on an empty block");
    B3Value *last = Vector_last(&block->values);
    Vector_append(p->arena, &block->values, last);
    block->values.data[block->values.size - 2] = v;
    v->owner = block;
}

void B3BasicBlock_appendSuccessor(B3BasicBlock *block, B3FrequentedBlock to)
{
    Vector_append(block->arena, &block->successors, to);
}

void B3BasicBlock_setSuccessor(B3BasicBlock *block, B3FrequentedBlock to)
{
    block->successors.size = 0;
    B3BasicBlock_appendSuccessor(block, to);
}

void B3BasicBlock_setSuccessors(B3BasicBlock *block, B3FrequentedBlock taken, B3FrequentedBlock notTaken)
{
    block->successors.size = 0;
    B3BasicBlock_appendSuccessor(block, taken);
    B3BasicBlock_appendSuccessor(block, notTaken);
}

void B3BasicBlock_clearSuccessors(B3BasicBlock *block)
{
    block->successors.size = 0;
}

bool B3BasicBlock_replaceSuccessor(B3BasicBlock *block, B3BasicBlock *from, B3BasicBlock *to)
{
    bool result = false;
    Vector_for(&block->successors, i) {
        if (block->successors.data[i].block == from) {
            block->successors.data[i].block = to;
            result = true;
        }
    }
    return result;
}

bool B3BasicBlock_addPredecessor(B3BasicBlock *block, B3BasicBlock *predecessor)
{
    Vector_for(&block->predecessors, i) {
        if (block->predecessors.data[i] == predecessor)
            return false;
    }
    Vector_append(block->arena, &block->predecessors, predecessor);
    return true;
}

bool B3BasicBlock_removePredecessor(B3BasicBlock *block, B3BasicBlock *predecessor)
{
    Vector_for(&block->predecessors, i) {
        if (block->predecessors.data[i] == predecessor) {
            block->predecessors.data[i] = Vector_last(&block->predecessors);
            block->predecessors.size--;
            return true;
        }
    }
    return false;
}

bool B3BasicBlock_replacePredecessor(B3BasicBlock *block, B3BasicBlock *from, B3BasicBlock *to)
{
    bool changed = B3BasicBlock_removePredecessor(block, from);
    changed |= B3BasicBlock_addPredecessor(block, to);
    return changed;
}
