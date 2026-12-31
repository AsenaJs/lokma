/// Barriers between which nothing collects and nothing exits go to one place, behind the last of them: one fence for all, and one barrier for each object. After
/// dfg/DFGStoreBarrierClusteringPhase.h and .cpp of JavaScriptCore (two-clause BSD).
///
/// The barriers of a group are sorted by the number of the node, there by its address: so two compiles of one function are the same. Of two for one object the first gives the origin.
#include "DFGPhase.h"

static const char *const phaseName = "store barrier clustering";
typedef struct ChildAndOrigin { DFGNode *child; CodeOrigin semanticOrigin; uint32_t order; } ChildAndOrigin;
typedef struct Phase { DFGGraph *graph; DFGInsertionSet insertionSet; BitVector barrierPoints; Vector(ChildAndOrigin) neededBarriers; } Phase;

static bool isStoreBarrier(const DFGNode *node) { return node->op == DFG_StoreBarrier || node->op == DFG_FencedStoreBarrier; }

static int byChild(const void *a, const void *b)
{
    const ChildAndOrigin *x = a, *y = b;
    if (x->child != y->child)
        return x->child->index < y->child->index ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

/// Backwards: the last barrier in front of a node that may collect is the place for all in front of it. An exit counts as a collection: behind it nobody runs the barriers that were put off.
static void findBarrierPoints(Phase *p, const DFGBasicBlock *block)
{
    bool futureGC = true;
    for (uint32_t i = block->nodes.size; i--;) {
        DFGNode *node = block->nodes.data[i];
        if (futureGC && !isStoreBarrier(node))
            continue;
        if (DFG_doesGC(p->graph, node) || DFG_mayExit(p->graph, node) != DFG_DoesNotExit) {
            futureGC = true;
            continue;
        }
        if (futureGC) {
            BitVector_set(p->graph->arena, &p->barrierPoints, i);
            futureGC = false;
        }
    }
}

static void insertGroup(Phase *p, uint32_t nodeIndex, DFGNodeOrigin origin)
{
    qsort(p->neededBarriers.data, p->neededBarriers.size, sizeof *p->neededBarriers.data, byChild);
    Vector_for(&p->neededBarriers, i) {
        const ChildAndOrigin *needed = &p->neededBarriers.data[i];
        if (i && needed[-1].child == needed->child)
            continue;
        DFGInsertionSet_insertNode(&p->insertionSet, nodeIndex, SpecNone, i ? DFG_StoreBarrier : DFG_FencedStoreBarrier, DFGNodeOrigin_withSemantic(origin, needed->semanticOrigin), 0, 0,
            DFGEdge_make(needed->child, KnownCellUse), DFG_NO_EDGE, DFG_NO_EDGE);
    }
    Vector_shrink(&p->neededBarriers, 0);
}

static void doBlock(Phase *p, DFGBasicBlock *block)
{
    findBarrierPoints(p, block);
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        if (!isStoreBarrier(node))
            continue;
        if (node->origin.wasHoisted || DFGEdge_useKind(node->children.child[0]) != KnownCellUse)
            DFGPhase_crash(phaseName, node, "a barrier of StoreBarrierInsertion is not hoisted and is of a known cell");
        const DFGNodeOrigin origin = node->origin;
        Vector_append(p->graph->arena, &p->neededBarriers, (ChildAndOrigin){ DFGNode_child(node, 0), origin.semantic, p->neededBarriers.size });
        DFGNode_remove(p->graph, node);
        if (BitVector_clear(&p->barrierPoints, i))
            insertGroup(p, i, origin);
    }
    DFGInsertionSet_execute(&p->insertionSet, block);
}

bool DFG_performStoreBarrierClustering(DFGGraph *g)
{
    Phase p = { .graph = g, .insertionSet = { .graph = g } };
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            doBlock(&p, g->blocks.data[b]);
    }
    return true;
}
