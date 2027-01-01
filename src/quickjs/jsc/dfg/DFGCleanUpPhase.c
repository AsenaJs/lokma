/// After dfg/DFGCleanUpPhase.cpp of JavaScriptCore (two-clause BSD): takes out each Phantom, Check and CheckVarargs that has nothing left to do, and of a Check the children that need no check any more.
#include "DFGPhase.h"

static bool shouldKill(DFGGraph *g, DFGNode *node)
{
    if (node->op == DFG_Check)
        node->children = DFGAdjacencyList_justChecks(&node->children);
    return (node->op == DFG_Phantom || node->op == DFG_Check || node->op == DFG_CheckVarargs) && DFG_hasNoChildren(g, node);
}

/// Always false, as in JavaScriptCore: nobody runs again because of it.
bool DFG_performCleanUp(DFGGraph *g)
{
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        uint32_t target = 0;
        Vector_for(&block->nodes, i) {
            DFGNode *node = block->nodes.data[i];
            if (shouldKill(g, node))
                DFGGraph_deleteNode(g, node);
            else
                block->nodes.data[target++] = node;
        }
        Vector_shrink(&block->nodes, target);
    }
    return false;
}
