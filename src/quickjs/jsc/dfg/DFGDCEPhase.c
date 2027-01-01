/// After dfg/DFGDCEPhase.cpp of JavaScriptCore (two-clause BSD): counts the uses of each node exactly and takes out what nobody uses. The checks of a dead node stay, as a Check in its place.
#include "DFGPhase.h"

static void cleanVariables(DFGNode **variables, uint32_t count)
{
    for (uint32_t i = count; i--;) {
        const DFGNode *node = variables[i];
        if (node && (node->op == DFG_Check || !DFGNode_shouldGenerate(node)))
            variables[i] = NULL;
    }
}

static void removeDeadPhis(DFGGraph *g, DFGBasicBlock *block)
{
    for (uint32_t i = 0; i < block->phis.size;) {
        DFGNode *phi = block->phis.data[i];
        if (DFGNode_shouldGenerate(phi)) {
            i++;
            continue;
        }
        DFGGraph_deleteNode(g, phi);
        block->phis.data[i] = Vector_last(&block->phis);
        Vector_removeLast(&block->phis);
    }
}

static void removeDeadNode(DFGInsertionSet *insertionSet, uint32_t index, DFGNode *node)
{
    DFGGraph *g = insertionSet->graph;
    if (node->flags & NodeHasVarArgs) {
        for (uint32_t i = 0; i < node->children.list.count; i++) {
            DFGEdge edge = *DFGGraph_varArgChild(g, node, i);
            if (edge.word && DFGEdge_willHaveCheck(edge))
                DFGInsertionSet_insertNode(insertionSet, index, SpecNone, DFG_Check, node->origin, 0, 0, edge, DFG_NO_EDGE, DFG_NO_EDGE);
        }
        DFGNode_setOpAndDefaultFlags(node, DFG_Check);
        node->children = DFGAdjacencyList_make(DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    } else
        DFGNode_remove(g, node);
    node->refCount = 1;
}

static void fixupBlock(DFGInsertionSet *insertionSet, DFGBasicBlock *block)
{
    DFGGraph *g = insertionSet->graph;
    if (g->form == DFG_ThreadedCPS) {
        removeDeadPhis(g, block);
        cleanVariables(block->variablesAtHead, DFGOperandCounts_numberOfOperands(g->operands));
        cleanVariables(block->variablesAtTail, DFGOperandCounts_numberOfOperands(g->operands));
    }
    Vector_for(&block->nodes, i) {
        if (!DFGNode_shouldGenerate(block->nodes.data[i]))
            removeDeadNode(insertionSet, i, block->nodes.data[i]);
    }
    DFGInsertionSet_execute(insertionSet, block);
}

static void dropEmptyChecks(DFGGraph *g, DFGBasicBlock *block)
{
    uint32_t target = 0;
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        if ((node->op != DFG_Check && node->op != DFG_Phantom && node->op != DFG_CheckVarargs) || !DFG_hasNoChildren(g, node))
            block->nodes.data[target++] = node;
    }
    Vector_shrink(&block->nodes, target);
}

bool DFG_performDCE(DFGGraph *g)
{
    assert(g->form == DFG_ThreadedCPS || g->form == DFG_SSA);
    DFGInsertionSet insertionSet = { .graph = g };
    NodeList preOrder = { 0 };
    DFGGraph_computeRefCounts(g);
    DFGGraph_blocksInPreOrder(g, &preOrder);
    Vector_for(&preOrder, i)
        fixupBlock(&insertionSet, g->blocks.data[preOrder.data[i]]);
    Vector_for(&g->rootToArguments, r)
        cleanVariables(g->rootToArguments.data[r].arguments, g->operands.arguments);
    for (uint32_t b = g->blocks.size; b--;) {
        if (g->blocks.data[b])
            dropEmptyChecks(g, g->blocks.data[b]);
    }
    g->refCountState = DFG_ExactRefCount;
    return true;
}
