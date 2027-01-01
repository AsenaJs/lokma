/// After dfg/DFGUnificationPhase.cpp of JavaScriptCore (two-clause BSD): the pieces of a variable that meet in a Phi become one class, and its root learns what each piece knew.
#include "DFGPhase.h"

static void unifyWithChildren(DFGNode *phi)
{
    for (uint32_t i = 0; i < 3 && phi->children.child[i].word; i++)
        DFGVariableAccessData_unify(DFGNode_variableAccessData(phi), DFGNode_variableAccessData(DFGNode_child(phi, i)));
}

static void mergeIntoRoot(DFGVariableAccessData *data)
{
    DFGVariableAccessData *root = DFGVariableAccessData_find(data);
    DFGVariableAccessData_predict(root, data->prediction);
    root->structureCheckHoistingFailed |= data->structureCheckHoistingFailed;
    root->checkArrayHoistingFailed |= data->checkArrayHoistingFailed;
    root->shouldNeverUnbox |= data->shouldNeverUnbox;
    root->isLoadedFrom |= data->isLoadedFrom;
    root->isProfitableToUnbox |= data->isProfitableToUnbox;
    root->flags |= data->flags;
}

bool DFG_performUnification(DFGGraph *g)
{
    assert(g->form == DFG_ThreadedCPS);
    assert(g->unificationState == DFG_LocallyUnified);
    for (uint32_t b = g->blocks.size; b--;) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        assert(block->isReachable);
        for (uint32_t i = block->phis.size; i--;)
            unifyWithChildren(block->phis.data[i]);
    }
    Vector_for(&g->variableAccessData, i)
        mergeIntoRoot(g->variableAccessData.data[i]);
    g->unificationState = DFG_GloballyUnified;
    return true;
}
