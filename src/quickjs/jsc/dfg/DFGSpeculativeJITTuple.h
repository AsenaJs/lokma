/// Nodes with two results: strictInt32TupleResultWithoutUsingChildren() and its kin of dfg/DFGSpeculativeJIT.h (two-clause BSD). For the generator's core to take over; the generator of the library's nodes of Map and Set need them too.
#pragma once
#include "dfg_codegen.h"

/// Call useChildren() first. A result that nobody reads leaves its register free. Between this and the nodes ExtractFromTuple, which come next, nothing is spilled.
void DFGSpeculativeJIT_tupleResultWithoutUsingChildren(DFGSpeculativeJIT *j, Reg r, DFGNode *node, uint32_t index, DataFormat format, DFGSpillOrder order);
static inline struct DFGTupleData *DFGSpeculativeJIT_tupleData(DFGSpeculativeJIT *j, const DFGNode *node, uint32_t index) { return &j->graph->tupleData.data[DFGNode_tupleOffset(node) + index]; }
static inline void DFGSpeculativeJIT_strictInt32TupleResultWithoutUsingChildren(DFGSpeculativeJIT *j, Reg r, DFGNode *node, uint32_t index)
{
    DFGSpeculativeJIT_tupleResultWithoutUsingChildren(j, r, node, index, DataFormatInt32, SpillOrderInteger);
}
