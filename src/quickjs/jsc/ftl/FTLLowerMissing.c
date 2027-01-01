/// Our own stand-ins for missing compiler functions.
/// For each kind of node a body that says "not there": the compile fails and the function stays in the DFG. Weak: the group that writes the kind with FTL_NODE() in a file of its own takes its place, and this
/// file never changes.
#include "ftl.h"

#define DFG_NODE(name, flags) \
    __attribute__((weak)) const bool FTLLowerDFGToB3_isWritten##name = false; \
    __attribute__((weak)) void FTLLowerDFGToB3_compile##name(FTLLowerDFGToB3 *l, DFGNode *node) \
    { \
        (void)node; \
        FTLLowerDFGToB3_notThere(l, "no part has written FTLLowerDFGToB3_compile" #name " yet"); \
    }
#include "dfg_nodes.def"
#undef DFG_NODE

bool FTLLowerDFGToB3_hasFunctionFor(DFGNodeType op)
{
    static const bool *const isWritten[] = {
#define DFG_NODE(name, flags) &FTLLowerDFGToB3_isWritten##name,
#include "dfg_nodes.def"
#undef DFG_NODE
    };
    return *isWritten[op];
}
