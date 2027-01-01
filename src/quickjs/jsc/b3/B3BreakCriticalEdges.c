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

static bool needsPad(const B3BasicBlock *block)
{
    return block->successors.size > 1 || Vector_last(&block->values)->type != B3_Void;
}

void B3_breakCriticalEdges(B3Procedure *p)
{
    typedef struct Edge { B3BasicBlock *from; B3FrequentedBlock *slot; } Edge;
    Arena scratch;
    Arena_begin(&scratch);
    Vector(Edge) *incoming = NULL;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block || !needsPad(block))
            continue;
        Vector_for(&block->successors, i) {
            B3FrequentedBlock *slot = &block->successors.data[i];
            if (slot->block->predecessors.size <= 1)
                continue;
            if (!incoming)
                incoming = Arena_allocate(&scratch, p->blocks.size * sizeof *incoming);
            Vector_append(&scratch, &incoming[slot->block->index], ((Edge){ block, slot }));
        }
    }
    B3BlockInsertionSet insertionSet = { .proc = p };
    if (incoming) {
        Vector_for(&p->blocks, b) {
            if (!incoming[b].size)
                continue;
            B3BasicBlock *target = p->blocks.data[b];
            uint32_t kept = 0;
            Vector_for(&target->predecessors, i) {
                B3BasicBlock *from = target->predecessors.data[i];
                if (!needsPad(from))
                    target->predecessors.data[kept++] = from;
            }
            target->predecessors.size = kept;
            Vector_for(&incoming[b], i) {
                Edge edge = incoming[b].data[i];
                B3BasicBlock *pad = B3BlockInsertionSet_insertBefore(&insertionSet, target, target->frequency);
                B3BasicBlock_append(p, pad, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, target->values.data[0]->origin, 0, NULL));
                B3BasicBlock_setSuccessor(pad, (B3FrequentedBlock){ target, FrequencyClass_Normal });
                B3BasicBlock_addPredecessor(pad, edge.from);
                Vector_append(p->arena, &target->predecessors, pad);
                edge.slot->block = pad;
            }
        }
    }
    Arena_end(&scratch);
    B3BlockInsertionSet_execute(&insertionSet);
}
