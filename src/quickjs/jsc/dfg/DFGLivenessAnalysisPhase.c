/// After dfg/DFGLivenessAnalysisPhase.cpp and DFGFlowIndexing.cpp of JavaScriptCore (two-clause BSD): packs the numbers of the nodes, then finds which nodes and which shadows of phis live at the head and at the
/// tail of each block, and marks the last use of each node (`kills`).
#include "DFGPhase.h"

/// FlowIndexing: a node has its own number, the shadow of a phi one behind all nodes.
typedef struct FlowIndexing {
    const DFGGraph *graph;
    uint32_t numNodes, *nodeIndexToShadowIndex;
    Vector(uint32_t) shadowIndexToNodeIndex;
} FlowIndexing;

typedef struct LivenessAnalysis {
    DFGGraph *graph;
    FlowIndexing indexing;
    BitVector dirtyBlocks;
    NodeList *liveAtHead, worklist;
    /// Rows of one matrix of bits, or pieces that hold only what lives.
    LiveSet *liveAtTail;
    IndexSparseSet workset;
} LivenessAnalysis;

/// 4 MB for the matrix. A build for tests takes the other form for every second function, so that both are tried.
static const uint64_t denseMatrixBitBudget = 32 * 1024 * 1024;

static void FlowIndexing_recompute(FlowIndexing *x, DFGGraph *g)
{
    x->graph = g;
    x->numNodes = g->nodes.size;
    x->nodeIndexToShadowIndex = Arena_allocate(g->arena, (size_t)x->numNodes * sizeof *x->nodeIndexToShadowIndex);
    for (uint32_t i = 0; i < x->numNodes; i++)
        x->nodeIndexToShadowIndex[i] = UINT32_MAX;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->nodes.size; i++) {
            const DFGNode *node = block->nodes.data[i];
            if (node->op != DFG_Phi)
                continue;
            x->nodeIndexToShadowIndex[node->index] = x->numNodes + x->shadowIndexToNodeIndex.size;
            Vector_append(g->arena, &x->shadowIndexToNodeIndex, node->index);
        }
    }
}
static uint32_t FlowIndexing_numIndices(const FlowIndexing *x) { return x->numNodes + x->shadowIndexToNodeIndex.size; }
static uint32_t FlowIndexing_shadowIndex(const FlowIndexing *x, const DFGNode *phi)
{
    if (phi->op != DFG_Phi || x->nodeIndexToShadowIndex[phi->index] == UINT32_MAX)
        DFGPhase_crash("liveness analysis", phi, "it has no shadow");
    return x->nodeIndexToShadowIndex[phi->index];
}
static DFGNodeFlowProjection FlowIndexing_nodeProjection(const FlowIndexing *x, uint32_t index)
{
    if (index < x->numNodes)
        return DFGNodeFlowProjection_of(x->graph->nodes.data[index]);
    return DFGNodeFlowProjection_shadowOf(x->graph->nodes.data[x->shadowIndexToNodeIndex.data[index - x->numNodes]]);
}

static void handleEdge(LivenessAnalysis *a, DFGEdge *edge)
{
    const bool newEntry = IndexSparseSet_add(&a->workset, DFGEdge_node(*edge)->index, 0);
    *edge = DFGEdge_withKillStatus(*edge, newEntry);
}

static void handleNode(LivenessAnalysis *a, DFGNode *node)
{
    if (node->op == DFG_Upsilon) {
        assert(!IndexSparseSet_contains(&a->workset, node->index));
        IndexSparseSet_remove(&a->workset, FlowIndexing_shadowIndex(&a->indexing, DFGNode_phi(node)));
        handleEdge(a, &node->children.child[0]);
        return;
    }
    IndexSparseSet_remove(&a->workset, node->index);
    if (node->op == DFG_Phi) {
        IndexSparseSet_add(&a->workset, FlowIndexing_shadowIndex(&a->indexing, node), 0);
        return;
    }
    DFG_DO_TO_CHILDREN(a->graph, node, edge)
        handleEdge(a, edge);
}

static void markDirty(LivenessAnalysis *a, uint32_t block)
{
    if (BitVector_get(&a->dirtyBlocks, block))
        return;
    BitVector_set(a->graph->arena, &a->dirtyBlocks, block);
    Vector_append(a->graph->arena, &a->worklist, block);
}

static void processBlock(LivenessAnalysis *a, uint32_t blockIndex)
{
    Arena *arena = a->graph->arena;
    const DFGBasicBlock *block = a->graph->blocks.data[blockIndex];
    IndexSparseSet_clear(&a->workset);
    for (uint32_t i = LiveSet_next(&a->liveAtTail[blockIndex], 0); i != NoNode; i = LiveSet_next(&a->liveAtTail[blockIndex], i + 1))
        IndexSparseSet_add(&a->workset, i, 0);
    for (uint32_t i = block->nodes.size; i--;)
        handleNode(a, block->nodes.data[i]);
    NodeList *liveAtHead = &a->liveAtHead[blockIndex];
    if (a->workset.size == liveAtHead->size)
        return;
    Vector_for(liveAtHead, i)
        IndexSparseSet_remove(&a->workset, liveAtHead->data[i]);
    assert(a->workset.size);
    for (uint32_t i = 0; i < a->workset.size; i++)
        Vector_append(arena, liveAtHead, a->workset.member[i]);
    Vector_for(&block->predecessors, p) {
        const uint32_t predecessor = block->predecessors.data[p]->index;
        bool hasNew = false;
        for (uint32_t i = 0; i < a->workset.size; i++)
            hasNew |= LiveSet_add(arena, &a->liveAtTail[predecessor], a->workset.member[i]);
        if (hasNew)
            markDirty(a, predecessor);
    }
}

static void makeTailStorage(LivenessAnalysis *a)
{
    Arena *arena = a->graph->arena;
    const uint32_t numBlocks = a->graph->blocks.size, wordsPerSet = (FlowIndexing_numIndices(&a->indexing) + 63) / 64;
    bool useSparse = (uint64_t)numBlocks * FlowIndexing_numIndices(&a->indexing) > denseMatrixBitBudget;
#ifdef LOKMA_JIT_TESTS
    if (numBlocks & 1)
        useSparse = true;
#endif
    uint64_t *dense = useSparse ? NULL : Arena_allocate(arena, (size_t)numBlocks * wordsPerSet * sizeof *dense);
    SparseBitVector *sparse = useSparse ? Arena_allocate(arena, numBlocks * sizeof *sparse) : NULL;
    a->liveAtTail = Arena_allocate(arena, numBlocks * sizeof *a->liveAtTail);
    for (uint32_t b = 0; b < numBlocks; b++)
        a->liveAtTail[b] = (LiveSet){ .dense = dense ? dense + (size_t)b * wordsPerSet : NULL, .sparse = sparse ? &sparse[b] : NULL, .wordsPerSet = wordsPerSet };
}

bool DFG_performGraphPackingAndLivenessAnalysis(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, "liveness analysis", "it runs in SSA only");
    DFGGraph_packNodeIndices(g);
    LivenessAnalysis a = { .graph = g };
    FlowIndexing_recompute(&a.indexing, g);
    makeTailStorage(&a);
    a.liveAtHead = Arena_allocate(g->arena, g->blocks.size * sizeof *a.liveAtHead);
    IndexSparseSet_init(g->arena, &a.workset, FlowIndexing_numIndices(&a.indexing));
    BitVector_ensure(g->arena, &a.dirtyBlocks, g->blocks.size);
    Vector_reserve(g->arena, &a.worklist, g->blocks.size);
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            markDirty(&a, b);
    }
    while (a.worklist.size) {
        const uint32_t block = Vector_takeLast(&a.worklist);
        BitVector_clear(&a.dirtyBlocks, block);
        processBlock(&a, block);
    }
    for (uint32_t b = g->blocks.size; b--;) {
        if (!g->blocks.data[b])
            continue;
        struct DFGSSAData *ssa = g->blocks.data[b]->ssa;
        Vector_shrink(&ssa->liveAtHead, 0);
        Vector_for(&a.liveAtHead[b], i)
            Vector_append(g->arena, &ssa->liveAtHead, FlowIndexing_nodeProjection(&a.indexing, a.liveAtHead[b].data[i]));
        Vector_shrink(&ssa->liveAtTail, 0);
        for (uint32_t i = LiveSet_next(&a.liveAtTail[b], 0); i != NoNode; i = LiveSet_next(&a.liveAtTail[b], i + 1))
            Vector_append(g->arena, &ssa->liveAtTail, FlowIndexing_nodeProjection(&a.indexing, i));
    }
    return true;
}
