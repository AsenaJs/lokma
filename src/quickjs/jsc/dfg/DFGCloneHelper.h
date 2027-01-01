/// After dfg/DFGCloneHelper.h of JavaScriptCore (two-clause BSD): copies blocks with their nodes, for the unrolling of loops. Not in SSA.
#ifndef DFG_CLONE_HELPER_H
#define DFG_CLONE_HELPER_H
#include "DFGPhase.h"

/// Old to new, by address. The copies go in at the end of the graph, all at once in `_finalize`.
typedef struct DFGCloneHelper { DFGGraph *graph; DFGBlockInsertionSet blockInsertionSet; HashMap nodeClones, blockClones; } DFGCloneHelper;
/// Gives the copy of a block its successors. False: they are to be copied too.
typedef bool (*DFGCustomizeSuccessors)(void *data, DFGBasicBlock *block, DFGBasicBlock *clone);

/// Whether the node and all that it reads can be copied. `cloneableCache` is that of one block.
bool DFGCloneHelper_isNodeCloneable(DFGGraph *g, HashSet *cloneableCache, DFGNode *node);
/// The copy of a block, and of all that can be reached from it until `customizeSuccessors` says yes.
DFGBasicBlock *DFGCloneHelper_cloneBlock(DFGCloneHelper *h, DFGBasicBlock *block, DFGCustomizeSuccessors customizeSuccessors, void *data);
DFGBasicBlock *DFGCloneHelper_blockClone(const DFGCloneHelper *h, const DFGBasicBlock *block);
/// Forgets which copy belongs to what, for the next round.
void DFGCloneHelper_clear(DFGCloneHelper *h);
/// Afterwards the graph is LoadStore and its edges are right again.
void DFGCloneHelper_finalize(DFGCloneHelper *h);

/// BasicBlock::isJumpPad: a block that only stands on an edge.
static inline bool DFGBasicBlock_isJumpPad(const DFGBasicBlock *b) { return b->nodes.size == 1 && b->nodes.data[0]->op == DFG_Jump; }
#endif
