/// After dfg/DFGVirtualRegisterAllocationPhase.cpp and dfg/DFGScoreBoard.h of JavaScriptCore (two-clause BSD): each node with a result gets a slot of the frame. Behind the last use of a node its slot is
/// free for the next one.
#include "DFGPhase.h"

/// `used`: how often the node in this slot was used so far; `preserved` for the slots of locals. `free`: slots that were used and are empty now.
typedef struct ScoreBoard { Arena *arena; uint32_t highWatermark; Vector(uint32_t) used; Vector(uint32_t) free; } ScoreBoard;
static const uint32_t preserved = UINT32_MAX;

static void ScoreBoard_begin(ScoreBoard *s, Arena *arena, uint32_t nextMachineLocal)
{
    *s = (ScoreBoard){ .arena = arena, .highWatermark = nextMachineLocal + 1 };
    Vector_resize(arena, &s->used, nextMachineLocal);
    Vector_reserve(arena, &s->free, nextMachineLocal);
    Vector_for(&s->used, i)
        s->used.data[i] = preserved;
}

#ifndef NDEBUG
static int byNumber(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
#endif

/// With assertions the highest slots go out first, so that a frame that is too small is found out.
static void ScoreBoard_sortFree(ScoreBoard *s)
{
#ifndef NDEBUG
    if (s->free.size)
        qsort(s->free.data, s->free.size, sizeof *s->free.data, byNumber);
#else
    (void)s;
#endif
}

/// Between two blocks no node lives: every slot is empty or a local's, and no slot is free twice.
static void ScoreBoard_assertClear(const ScoreBoard *s)
{
#ifndef NDEBUG
    BitVector seen = { 0 };
    BitVector_ensure(s->arena, &seen, s->used.size);
    Vector_for(&s->used, i)
        assert(!s->used.data[i] || s->used.data[i] == preserved);
    Vector_for(&s->free, i) {
        assert(!s->used.data[s->free.data[i]]);
        assert(!BitVector_get(&seen, s->free.data[i]));
        BitVector_set(s->arena, &seen, s->free.data[i]);
    }
#else
    (void)s;
#endif
}

static VirtualRegister ScoreBoard_allocate(ScoreBoard *s)
{
    uint32_t index = s->used.size;
    if (s->free.size) {
        index = Vector_takeLast(&s->free);
        assert(!s->used.data[index]);
    } else
        Vector_append(s->arena, &s->used, 0);
    if (s->highWatermark < index + 1)
        s->highWatermark = index + 1;
    return virtualRegisterForLocal(index);
}

static void ScoreBoard_use(ScoreBoard *s, const DFGNode *child)
{
    assert(!DFGNode_isTuple(child));
    uint32_t index = VirtualRegister_toLocal(child->virtualRegister);
    assert(s->used.data[index] != preserved);
    if (child->refCount != ++s->used.data[index])
        return;
    s->used.data[index] = 0;
    Vector_append(s->arena, &s->free, index);
}

static void allocateForTuple(ScoreBoard *s, DFGGraph *g, const DFGNode *node)
{
    assert(node->refCount <= DFGNode_tupleSize(node));
    assert(!DFGNode_hasResult(node));
    for (uint32_t i = 0; i < DFGNode_tupleSize(node); i++) {
        struct DFGTupleData *data = &g->tupleData.data[DFGNode_tupleOffset(node) + i];
        if (data->refCount)
            data->virtualRegister = ScoreBoard_allocate(s);
    }
}

/// The children come first, so that a node can take the slot of a child that it is the last to use.
static void allocateForNode(ScoreBoard *s, DFGGraph *g, DFGNode *node)
{
    if (!DFGNode_shouldGenerate(node) || node->op == DFG_Phi || node->op == DFG_Flush || node->op == DFG_PhantomLocal)
        return;
    if (node->op == DFG_ExtractFromTuple) {
        const struct DFGTupleData *data = &g->tupleData.data[DFGNode_tupleOffset(DFGNode_child(node, 0)) + (uint32_t)node->opInfo];
        assert(data->refCount == 1);
        assert(!DFGNode_mustGenerate(node));
        node->virtualRegister = data->virtualRegister;
        return;
    }
    assert(node->op != DFG_GetLocal || !DFGNode_hasResult(DFGNode_child(node, 0)));
    DFG_DO_TO_CHILDREN(g, node, edge) {
        if (DFGNode_hasResult(DFGEdge_node(*edge)))
            ScoreBoard_use(s, DFGEdge_node(*edge));
    }
    if (DFGNode_isTuple(node)) {
        allocateForTuple(s, g, node);
        return;
    }
    if (!DFGNode_hasResult(node))
        return;
    node->virtualRegister = ScoreBoard_allocate(s);
    if (DFGNode_mustGenerate(node))
        ScoreBoard_use(s, node);
}

/// `nextMachineLocal` is the size of the frame afterwards: calls put their arguments behind it.
bool DFG_performVirtualRegisterAllocation(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_ThreadedCPS, "virtual register allocation", "the graph is not in ThreadedCPS");
    ScoreBoard s;
    ScoreBoard_begin(&s, g->arena, g->nextMachineLocal);
    ScoreBoard_assertClear(&s);
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block || !block->isReachable)
            continue;
        ScoreBoard_sortFree(&s);
        Vector_for(&block->nodes, i)
            allocateForNode(&s, g, block->nodes.data[i]);
        ScoreBoard_assertClear(&s);
    }
    g->nextMachineLocal = s.highWatermark;
    return true;
}
