/// After dfg/DFGStaticExecutionCountEstimationPhase.cpp of JavaScriptCore (two-clause BSD): how often each block runs, ten times for each loop around it, and how often each way out of it is taken, as if the
/// block behind it had no other way in.
#include "DFGGraphSpeculation.h"
#include "dfg_phases.h"
#include <math.h>

static void applyCounts(DFGBranchTarget *target) { target->count = target->block->executionCount; }

bool DFG_performStaticExecutionCountEstimation(DFGGraph *g)
{
    const NaturalLoops *loops = DFGGraph_ensureCPSNaturalLoops(g);
    for (uint32_t i = g->blocks.size; i--;) {
        DFGBasicBlock *block = g->blocks.data[i];
        if (block)
            block->executionCount = (float)pow(10, NaturalLoops_loopDepth(loops, SingleRootGraph_node(i)));
    }
    for (uint32_t i = g->blocks.size; i--;) {
        const DFGBasicBlock *block = g->blocks.data[i];
        if (!block)
            continue;
        DFGNode *terminal = DFGBasicBlock_terminal(block, NULL);
        if (terminal->op == DFG_Branch) {
            applyCounts(&DFGNode_branchData(terminal)->taken);
            applyCounts(&DFGNode_branchData(terminal)->notTaken);
        } else if (terminal->op == DFG_Switch) {
            DFGSwitchData *data = DFGNode_switchData(terminal);
            for (uint32_t c = data->cases.size; c--;)
                applyCounts(&data->cases.data[c].target);
            applyCounts(&data->fallThrough);
        } else if (terminal->op == DFG_EntrySwitch)
            DFG_crash(g, terminal, "Unexpected EntrySwitch in CPS form.");
    }
    return true;
}
