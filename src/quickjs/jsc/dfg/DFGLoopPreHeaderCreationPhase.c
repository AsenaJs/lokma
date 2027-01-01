/// After dfg/DFGLoopPreHeaderCreationPhase.cpp of JavaScriptCore (two-clause BSD): each loop gets one block in front of it that all come through who enter it, for what is moved out of the loop.
#include "DFGPhase.h"

static const char phaseName[] = "loop pre-header creation";

static bool isBackEdge(const DFGGraph *g, const DFGBasicBlock *header, const DFGBasicBlock *predecessor)
{
    return Dominators_dominates(g->cpsDominators, SingleRootGraph_node(header->index), SingleRootGraph_node(predecessor->index));
}

DFGBasicBlock *DFG_createPreHeader(DFGGraph *g, DFGBlockInsertionSet *s, DFGBasicBlock *block)
{
    Vector_for(&g->roots, i)
        DFGPhase_require(g->roots.data[i] != block, phaseName, "a root of the graph is in a loop");
    DFGPhase_require(g->form != DFG_SSA, phaseName, "it does not run in SSA");
    float frequency = 0;
    Vector_for(&block->predecessors, i) {
        const DFGBasicBlock *predecessor = block->predecessors.data[i];
        if (!isBackEdge(g, block, predecessor) && predecessor->executionCount > frequency)
            frequency = predecessor->executionCount;
    }
    DFGBasicBlock *preHeader = DFGBlockInsertionSet_insertBefore(s, block->index, frequency);
    DFGBasicBlock_appendNode(g, preHeader, DFG_Jump, block->nodes.data[0]->origin, (uint64_t)(uintptr_t)block, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    for (uint32_t i = 0; i < block->predecessors.size;) {
        DFGBasicBlock *predecessor = block->predecessors.data[i];
        if (isBackEdge(g, block, predecessor)) {
            i++;
            continue;
        }
        block->predecessors.data[i] = Vector_last(&block->predecessors);
        Vector_removeLast(&block->predecessors);
        for (uint32_t k = DFGBasicBlock_numSuccessors(predecessor); k--;) {
            DFGBasicBlock **successor = DFGBasicBlock_successor(predecessor, k);
            if (*successor != block)
                continue;
            *successor = preHeader;
            Vector_append(g->arena, &preHeader->predecessors, predecessor);
        }
    }
    Vector_append(g->arena, &block->predecessors, preHeader);
    return preHeader;
}

static void handleLoop(DFGGraph *g, DFGBlockInsertionSet *insertionSet, DFGBasicBlock *header)
{
    DFGBasicBlock *existingPreHeader = NULL;
    bool needsNewPreHeader = false;
    for (uint32_t i = header->predecessors.size; i--;) {
        DFGBasicBlock *predecessor = header->predecessors.data[i];
        if (isBackEdge(g, header, predecessor))
            continue;
        if (!existingPreHeader) {
            existingPreHeader = predecessor;
            continue;
        }
        DFGPhase_require(existingPreHeader != predecessor, phaseName, "a predecessor stands in the list twice");
        needsNewPreHeader = true;
        break;
    }
    DFGPhase_require(existingPreHeader, phaseName, "nobody enters a loop");
    const DFGNode *terminal = DFGBasicBlock_terminal(existingPreHeader, NULL);
    if (terminal->op != DFG_Jump)
        DFGPhase_crash(phaseName, terminal, "an edge into a loop is critical");
    if (!needsNewPreHeader && header->nodes.data[0]->origin.exitOK && !terminal->origin.exitOK)
        needsNewPreHeader = true;
    if (needsNewPreHeader)
        DFG_createPreHeader(g, insertionSet, header);
}

bool DFG_performLoopPreHeaderCreation(DFGGraph *g)
{
    DFGBlockInsertionSet insertionSet = { .graph = g };
    DFGGraph_ensureCPSDominators(g);
    const NaturalLoops *loops = DFGGraph_ensureCPSNaturalLoops(g);
    for (uint32_t i = loops->loops.size; i--;)
        handleLoop(g, &insertionSet, g->blocks.data[SingleRootGraph_block(loops->loops.data[i].header)]);
    return DFGBlockInsertionSet_execute(&insertionSet);
}
