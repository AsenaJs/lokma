/// After dfg/DFGCombinedLiveness.cpp of JavaScriptCore (two-clause BSD).
#include "DFGCombinedLiveness.h"
#include "DFGPhase.h"

typedef struct Closing { DFGGraph *graph; const DFGAvailabilityMap *availabilityMap; DFGNodeSet *seen; } Closing;

static bool has(void *data, DFGNode *node) { return HashSet_contains(((const Closing *)data)->seen, (uint64_t)(uintptr_t)node); }
static bool add(void *data, DFGNode *node)
{
    const Closing *c = data;
    return HashSet_add(c->graph->arena, c->seen, (uint64_t)(uintptr_t)node);
}
static void closeOverOperand(void *data, DFGOperand o)
{
    const Closing *c = data;
    DFGAvailabilityMap_closeStartingWithLocal(c->availabilityMap, c->graph->operands, o, has, add, data);
}

static void addBytecodeLiveness(DFGGraph *g, const DFGAvailabilityMap *availabilityMap, DFGNodeSet *seen, const DFGNode *node)
{
    Closing c = { g, availabilityMap, seen };
    DFGGraph_forAllLiveInBytecode(g, node->origin.forExit, closeOverOperand, &c);
}

DFGNodeSet DFG_liveNodesAtHead(DFGGraph *g, DFGBasicBlock *block)
{
    DFGNodeSet seen = { 0 };
    Vector_for(&block->ssa->liveAtHead, i) {
        const DFGNodeFlowProjection node = block->ssa->liveAtHead.data[i];
        if (!DFGNodeFlowProjection_isShadow(node))
            HashSet_add(g->arena, &seen, (uint64_t)(uintptr_t)DFGNodeFlowProjection_node(node));
    }
    addBytecodeLiveness(g, &block->ssa->availabilityAtHead, &seen, block->nodes.data[0]);
    return seen;
}

DFGNodeSet DFG_bytecodeLivenessAtTerminal(DFGGraph *g, DFGBasicBlock *block)
{
    DFGNodeSet seen = { 0 };
    addBytecodeLiveness(g, &block->ssa->availabilityAtTail, &seen, Vector_last(&block->nodes));
    return seen;
}

DFGCombinedLiveness DFGCombinedLiveness_make(DFGGraph *g)
{
    DFGCombinedLiveness result = { Arena_allocate(g->arena, g->blocks.size * sizeof *result.liveAtHead), Arena_allocate(g->arena, g->blocks.size * sizeof *result.liveAtTail) };
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        result.liveAtHead[b] = DFG_liveNodesAtHead(g, block);
        if (!DFGBasicBlock_numSuccessors(block))
            result.liveAtTail[b] = DFG_bytecodeLivenessAtTerminal(g, block);
    }
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t s = 0; block && s < DFGBasicBlock_numSuccessors(block); s++) {
            const DFGNodeSet *from = &result.liveAtHead[(*DFGBasicBlock_successor(block, s))->index];
            Vector_for(from, i)
                HashSet_add(g->arena, &result.liveAtTail[b], from->entries[i].key);
        }
    }
    return result;
}
