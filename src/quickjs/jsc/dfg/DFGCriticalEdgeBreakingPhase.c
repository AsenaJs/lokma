/// After dfg/DFGCriticalEdgeBreakingPhase.cpp of JavaScriptCore (two-clause BSD): an edge from a block with several ways out to one with several ways in gets a block of its own, with only a Jump in it.
#include "DFGCloneHelper.h"

static const char phaseName[] = "critical edge breaking";

typedef Vector(DFGBasicBlock *) JumpPads;

/// All edges from one block to the same successor share one pad.
static void breakEdgesOf(DFGGraph *g, DFGBlockInsertionSet *insertionSet, DFGBasicBlock *block, JumpPads *newJumpPads)
{
    HashMap successorPads = { 0 };
    for (uint32_t i = DFGBasicBlock_numSuccessors(block); i--;) {
        DFGBasicBlock **slot = DFGBasicBlock_successor(block, i), *successor = *slot;
        if (successor->predecessors.size <= 1)
            continue;
        const uint64_t *known = HashMap_find(&successorPads, (uint64_t)(uintptr_t)successor);
        if (known) {
            *slot = (DFGBasicBlock *)(uintptr_t)*known;
            continue;
        }
        DFGBasicBlock *pad = DFGBlockInsertionSet_insertBefore(insertionSet, successor->index, successor->executionCount);
        DFGBasicBlock_appendNode(g, pad, DFG_Jump, successor->nodes.data[0]->origin, (uint64_t)(uintptr_t)successor, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        Vector_append(g->arena, &pad->predecessors, block);
        DFGBasicBlock_replacePredecessor(successor, block, pad);
        HashMap_add(g->arena, &successorPads, (uint64_t)(uintptr_t)successor, (uint64_t)(uintptr_t)pad, NULL);
        Vector_append(g->arena, newJumpPads, pad);
        *slot = pad;
    }
}

/// Behind the unrolling of loops nobody makes the phis anew before the conversion to SSA, so each pad gets its own for all that lives at the head of its successor.
static void fixJumpPadAvailability(DFGGraph *g, const JumpPads *pads)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    Vector_for(pads, p) {
        DFGBasicBlock *pad = pads->data[p];
        if (!DFGBasicBlock_isJumpPad(pad))
            DFGPhase_crash(phaseName, NULL, "a new block is more than a Jump");
        const DFGBasicBlock *successor = *DFGBasicBlock_successor(pad, 0);
        for (uint32_t i = operands; i--;) {
            const DFGNode *node = successor->variablesAtHead[i];
            if (!node)
                continue;
            DFGNode *phi = DFGGraph_addNode(g, DFG_Phi, node->origin, (uint64_t)(uintptr_t)DFGNode_variableAccessData(node), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            Vector_append(g->arena, &pad->phis, phi);
            pad->variablesAtHead[i] = phi;
            pad->variablesAtTail[i] = phi;
        }
        pad->isExcludedFromFTLCodeSizeEstimation = true;
    }
}

bool DFG_performCriticalEdgeBreaking(DFGGraph *g)
{
    DFGBlockInsertionSet insertionSet = { .graph = g };
    JumpPads newJumpPads = { 0 };
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (block && DFGBasicBlock_numSuccessors(block) > 1)
            breakEdgesOf(g, &insertionSet, block, &newJumpPads);
    }
    const bool changed = DFGBlockInsertionSet_execute(&insertionSet);
    if (changed && g->shouldFixAvailability)
        fixJumpPadAvailability(g, &newJumpPads);
    return changed;
}
