/// The Upsilons of each Phi in SSA, after dfg/DFGPhiChildren.h and .cpp of JavaScriptCore (two-clause BSD). Made once from a graph; good as long as nobody adds or removes an Upsilon.
#ifndef DFG_PHI_CHILDREN_H
#define DFG_PHI_CHILDREN_H
#include "dfg_graph.h"

typedef Vector(DFGNode *) DFGUpsilonList;
/// From a Phi to its DFGUpsilonList.
typedef struct DFGPhiChildren { Arena *arena; HashMap children; } DFGPhiChildren;
void DFGPhiChildren_init(DFGPhiChildren *c, Arena *arena, const DFGGraph *g);
/// NULL for a Phi without an Upsilon.
const DFGUpsilonList *DFGPhiChildren_upsilonsOf(const DFGPhiChildren *c, const DFGNode *phi);
/// Every value that can reach `node` through phis; `node` itself if it is no Phi. A value that comes by two ways may be named twice.
void DFGPhiChildren_forAllTransitiveIncomingValues(DFGPhiChildren *c, DFGNode *node, void (*each)(void *data, DFGNode *incoming), void *data);
#endif
