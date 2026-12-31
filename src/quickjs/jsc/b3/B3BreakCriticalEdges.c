/// JavaScriptCore: b3/B3BreakCriticalEdges.cpp, B3GenericBlockInsertionSet.h (BSD, two clauses). A block of its own on every edge between a block with several successors and one with
/// several predecessors, written anew in C.
#include "B3Phases.h"

B3BasicBlock *B3BlockInsertionSet_insertBefore(B3BlockInsertionSet *s, B3BasicBlock *before, double frequency)
{
    B3Procedure *p = s->proc;
    B3BasicBlock *result = Arena_allocate(p->arena, sizeof *result);
    result->arena = p->arena;
    result->index = UINT32_MAX;
    result->frequency = frequency == frequency ? frequency : before->frequency;
    typeof(*s->insertions.data) entry = { before->index, result };
    Vector_append(p->arena, &s->insertions, entry);
    return result;
}

void B3_breakCriticalEdges(B3Procedure *p)
{
    B3BlockInsertionSet insertionSet = { .proc = p };
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block || (block->successors.size <= 1 && Vector_last(&block->values)->type == B3_Void))
            continue;
        Vector_for(&block->successors, i) {
            B3BasicBlock *successor = block->successors.data[i].block;
            if (successor->predecessors.size <= 1)
                continue;
            B3BasicBlock *pad = B3BlockInsertionSet_insertBefore(&insertionSet, successor, successor->frequency);
            B3BasicBlock_append(p, pad, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, successor->values.data[0]->origin, 0, NULL));
            B3BasicBlock_setSuccessor(pad, (B3FrequentedBlock){ successor, FrequencyClass_Normal });
            B3BasicBlock_addPredecessor(pad, block);
            B3BasicBlock_replacePredecessor(successor, block, pad);
            block->successors.data[i].block = pad;
        }
    }
    if (B3BlockInsertionSet_execute(&insertionSet))
        B3Procedure_invalidateCFG(p);
}
