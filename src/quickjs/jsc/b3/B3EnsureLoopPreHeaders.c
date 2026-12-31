/// JavaScriptCore: b3/B3EnsureLoopPreHeaders.cpp (BSD, two clauses). One block in front of every loop, written anew in C.
#include "B3Phases.h"

void B3_ensureLoopPreHeaders(B3Procedure *p)
{
    const NaturalLoops *loops = B3Procedure_naturalLoops(p);
    B3BlockInsertionSet insertionSet = { .proc = p };
    for (uint32_t loopIndex = loops->loops.size; loopIndex--;) {
        const NaturalLoop *loop = &loops->loops.data[loopIndex];
        B3BasicBlock *header = p->blocks.data[loop->header];
        Vector(B3BasicBlock *) outOfBodyPredecessors = { 0 };
        double totalFrequency = 0;
        Vector_for(&header->predecessors, i) {
            B3BasicBlock *predecessor = header->predecessors.data[i];
            if (NaturalLoops_belongsTo(loops, predecessor->index, loop))
                continue;
            Vector_append(p->arena, &outOfBodyPredecessors, predecessor);
            totalFrequency += predecessor->frequency;
        }
        bool endsInPatchpoint = outOfBodyPredecessors.size == 1 && Vector_last(&outOfBodyPredecessors.data[0]->values)->kind.opcode == B3_Patchpoint;
        if (outOfBodyPredecessors.size <= 1 && !endsInPatchpoint)
            continue;
        B3BasicBlock *preHeader = B3BlockInsertionSet_insertBefore(&insertionSet, header, totalFrequency);
        B3BasicBlock_append(p, preHeader, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, header->values.data[0]->origin, 0, NULL));
        B3BasicBlock_setSuccessor(preHeader, (B3FrequentedBlock){ header, FrequencyClass_Normal });
        Vector_for(&outOfBodyPredecessors, i) {
            B3BasicBlock *predecessor = outOfBodyPredecessors.data[i];
            B3BasicBlock_replaceSuccessor(predecessor, header, preHeader);
            B3BasicBlock_addPredecessor(preHeader, predecessor);
            B3BasicBlock_removePredecessor(header, predecessor);
        }
        B3BasicBlock_addPredecessor(header, preHeader);
    }
    if (B3BlockInsertionSet_execute(&insertionSet))
        B3Procedure_invalidateCFG(p);
}
