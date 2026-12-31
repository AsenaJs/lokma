/// Nodes with two results. Follows dfg/DFGSpeculativeJIT.h, DFGSpeculativeJIT.cpp (compileExtractFromTuple) and DFGGenerationInfo.h (initFromTupleResult), two-clause BSD.
#include "DFGSpeculativeJITTuple.h"

typedef DFGSpeculativeJIT J;

void DFGSpeculativeJIT_tupleResultWithoutUsingChildren(J *j, Reg r, DFGNode *node, uint32_t index, DataFormat format, DFGSpillOrder order)
{
    DFG_ASSERT(index < DFGNode_tupleSize(node));
    const struct DFGTupleData *data = DFGSpeculativeJIT_tupleData(j, node, index);
    if (!data->refCount)
        return;
    DFG_ASSERT(data->refCount == 1);
    DFGRegisterBank_retain(r >= firstFPRIndex ? &j->fprs : &j->gprs, r, data->virtualRegister, order);
    *DFGSpeculativeJIT_infoFor(j, data->virtualRegister) = (DFGGenerationInfo){ .node = node, .useCount = 1, .reg = r, .registerFormat = (uint8_t)format };
}

void DFGSpeculativeJIT_compileExtractFromTuple(J *j, DFGNode *node)
{
    const DFGEdge from = node->children.child[0];
    DFG_ASSERT(DFGEdge_useKind(from) == UntypedUse);
    const struct DFGTupleData *data = DFGSpeculativeJIT_tupleData(j, DFGEdge_node(from), (uint32_t)node->opInfo);
    DFG_ASSERT(data->virtualRegister == node->virtualRegister && data->resultFlags == (node->flags & NodeResultMask));
    DFGGenerationInfo *info = DFGSpeculativeJIT_infoFor(j, node->virtualRegister);
    DFG_ASSERT(info->useCount == 1 && info->node == DFGEdge_node(from) && info->registerFormat != DataFormatNone);
    info->node = node;
    info->useCount = node->refCount;
}
