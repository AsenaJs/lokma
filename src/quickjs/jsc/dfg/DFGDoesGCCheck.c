/// The validators that ask while the code runs; DFGDoesGCCheck.h has the description and the files of JavaScriptCore (two-clause BSD).
#include "DFGDoesGCCheck.h"
#include "options.h"
#include <stdio.h>
#include <stdlib.h>

uint64_t DFG_doesGCWordFor(DFGGraph *g, DFGNode *node) { return DoesGCCheck_encodeNode(DFG_doesGC(g, node), node->index, node->op); }

static const char *DoesGCCheck_nameOfSpecial(DoesGCCheckSpecial special)
{
    switch (special) {
    case DoesGCCheck_Uninitialized:
        return "";
    case DoesGCCheck_DFGOSRExit:
        return " @ DFG osr exit";
    case DoesGCCheck_FTLOSRExit:
        return " @ FTL osr exit";
    case DoesGCCheck_Termination:
        return " @ termination";
    case DoesGCCheck_NumberOfSpecials:
        break;
    }
    return " @ a word that nobody has written";
}

void DoesGCCheck_verifyCanGC(DoesGCCheck c)
{
    if (!Options.validateDoesGC || DoesGCCheck_expectDoesGC(c))
        return;
    if (DoesGCCheck_isSpecial(c))
        fprintf(stderr, "Error: DoesGC failed%s\n", DoesGCCheck_nameOfSpecial(DoesGCCheck_special(c)));
    else
        fprintf(stderr, "Error: DoesGC failed @ D@%u %s\n", c.nodeIndex, DoesGCCheck_nodeOp(c) < DFG_NODE_TYPE_COUNT ? DFG_nodeNames[DoesGCCheck_nodeOp(c)] : "?");
    abort();
}

static void DoesGCCheck_noteTop(void *data) { *(bool *)data = true; }

bool DFG_clobbersTop(DFGGraph *g, DFGNode *node)
{
    bool result = false;
    const DFGClobberizeVisitor visitor = { .data = &result, .clobberTop = DoesGCCheck_noteTop };
    DFG_clobberize(g, node, &visitor);
    return result;
}

bool DFG_mayHaveEnteredVMAtHead(DFGGraph *g, const DFGBasicBlock *block)
{
    if (!block->predecessors.size || block->isOSRTarget || block->isCatchEntrypoint)
        return true;
    Vector_for(&block->predecessors, i) {
        DFGNode *terminal = DFGBasicBlock_terminal(block->predecessors.data[i], NULL);
        if (terminal && terminal->op == DFG_Branch)
            terminal = DFGEdge_node(terminal->children.child[0]);
        if (!terminal || DFG_clobbersTop(g, terminal))
            return true;
    }
    return false;
}

void DFG_validateMayExit(DFGGraph *g, DFGNode *node)
{
    if (!Options.validateDFGMayExit || !node || DFG_mayExit(g, node) != DFG_DoesNotExit)
        return;
    fprintf(stderr, "Error: an exit is written for D@%u %s, which never exits\n", node->index, DFG_nodeNames[node->op]);
#ifdef LOKMA_JIT_TESTS
    DFGGraph_dump(g, "validateDFGMayExit");
#endif
    abort();
}
