/// After dfg/DFGCombinedLiveness.h of JavaScriptCore (two-clause BSD): what lives because a node reads it or because an exit would.
#ifndef DFG_COMBINED_LIVENESS_H
#define DFG_COMBINED_LIVENESS_H
#include "dfg_abstract.h"

/// NodeSet: the members are the addresses of the nodes.
typedef HashSet DFGNodeSet;
/// Of a block, by its number. It says nothing about the shadows of phis: who asks has to take an Upsilon for a place where a value escapes.
typedef struct DFGCombinedLiveness { DFGNodeSet *liveAtHead, *liveAtTail; } DFGCombinedLiveness;
/// Needs what GraphPackingAndLivenessAnalysis and OSRAvailabilityAnalysis leave.
DFGCombinedLiveness DFGCombinedLiveness_make(DFGGraph *g);
DFGNodeSet DFG_liveNodesAtHead(DFGGraph *g, DFGBasicBlock *block), DFG_bytecodeLivenessAtTerminal(DFGGraph *g, DFGBasicBlock *block);

/// AvailabilityMap::closeStartingWithLocal, body in DFGAvailabilityMap.c of the SSA phases: the node in which an exit finds this operand, and from there on all nodes that the fields of objects that were not made hold.
/// `add` says whether the node is new, `has` whether it is there.
void DFGAvailabilityMap_closeStartingWithLocal(const DFGAvailabilityMap *m, DFGOperandCounts operands, DFGOperand o, bool (*has)(void *data, DFGNode *node), bool (*add)(void *data, DFGNode *node), void *data);
#endif
