/// JavaScriptCore: b3/B3EnsureLoopPreHeaders.cpp (BSD, two clauses). One block in front of every loop, written anew in C.
#include "B3Phases.h"

static bool dedicatedPreHeader(B3BasicBlock *block, B3BasicBlock *header)
{
    if (Vector_last(&block->values)->kind.opcode == B3_Patchpoint)
        return false;
    Vector_for(&block->successors, i) {
        if (block->successors.data[i].block != header)
            return false;
    }
    return true;
}

void B3_ensureLoopPreHeaders(B3Procedure *p)
{
    const NaturalLoops *loops = B3Procedure_naturalLoops(p);
    B3BlockInsertionSet insertionSet = { .proc = p };
    Arena scratch;
    Arena_begin(&scratch);
    typedef struct Redirect {
        B3BasicBlock *preHeader;
        B3BasicBlock *source;
        bool external;
    } Redirect;
    Redirect *redirect = NULL;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *header = p->blocks.data[b];
        const NaturalLoop *loop = header ? NaturalLoops_headerOf(loops, b) : NULL;
        if (!loop)
            continue;
        B3BasicBlock *outside = NULL;
        uint32_t count = 0;
        double totalFrequency = b ? 0 : header->frequency;
        Vector_for(&header->predecessors, i) {
            B3BasicBlock *predecessor = header->predecessors.data[i];
            if (NaturalLoops_belongsTo(loops, predecessor->index, loop))
                continue;
            outside = predecessor;
            count++;
            totalFrequency += predecessor->frequency;
        }
        if (b && (!count || (count == 1 && dedicatedPreHeader(outside, header))))
            continue;
        B3BasicBlock *preHeader = B3BlockInsertionSet_insertBefore(&insertionSet, header, totalFrequency);
        B3BasicBlock_append(p, preHeader, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, header->values.data[0]->origin, 0, NULL));
        B3BasicBlock_setSuccessor(preHeader, (B3FrequentedBlock){ header, FrequencyClass_Normal });
        if (!redirect)
            redirect = Arena_allocate(&scratch, p->blocks.size * sizeof *redirect);
        redirect[b].preHeader = preHeader;
        uint32_t kept = 0;
        Vector_for(&header->predecessors, i) {
            B3BasicBlock *predecessor = header->predecessors.data[i];
            if (NaturalLoops_belongsTo(loops, predecessor->index, loop))
                header->predecessors.data[kept++] = predecessor;
            else
                Vector_append(p->arena, &preHeader->predecessors, predecessor);
        }
        header->predecessors.size = kept;
        Vector_append(p->arena, &header->predecessors, preHeader);
    }
    if (redirect) {
        Vector_for(&p->blocks, b) {
            B3BasicBlock *block = p->blocks.data[b];
            if (!block)
                continue;
            Vector_for(&block->successors, i) {
                B3FrequentedBlock *edge = &block->successors.data[i];
                uint32_t target = edge->block->index;
                Redirect *entry = &redirect[target];
                if (!entry->preHeader)
                    continue;
                if (entry->source != block) {
                    entry->source = block;
                    entry->external = !NaturalLoops_belongsTo(loops, b, NaturalLoops_headerOf(loops, target));
                }
                if (entry->external)
                    edge->block = entry->preHeader;
            }
        }
        B3BlockInsertionSet_execute(&insertionSet);
    }
    Arena_end(&scratch);
}
