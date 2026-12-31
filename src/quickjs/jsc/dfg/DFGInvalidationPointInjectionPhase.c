/// After dfg/DFGInvalidationPointInjectionPhase.cpp of JavaScriptCore (two-clause BSD): behind each instruction that can fire a watchpoint an InvalidationPoint, the place where code that relied on it is left.
#include "DFGPhase.h"

typedef struct InvalidationPointInjection { DFGInsertionSet insertionSet; CodeOrigin originThatHadFire; } InvalidationPointInjection;
static const CodeOrigin noOrigin = { NULL, invalidBytecodeIndex };

static void insertInvalidationCheck(InvalidationPointInjection *p, uint32_t index, const DFGNode *node)
{
    DFGInsertionSet_insertNode(&p->insertionSet, index, SpecNone, DFG_InvalidationPoint, node->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}

static void handle(InvalidationPointInjection *p, uint32_t index, DFGNode *node)
{
    if (CodeOrigin_isSet(p->originThatHadFire) && !CodeOrigin_isEqual(p->originThatHadFire, node->origin.forExit)) {
        insertInvalidationCheck(p, index, node);
        p->originThatHadFire = noOrigin;
    }
    if (DFG_writesOverlap(p->insertionSet.graph, node, (DFGAbstractHeap){ .kind = AbstractHeap_Watchpoint_fire, .isTop = true }))
        p->originThatHadFire = node->origin.forExit;
}

/// An instruction that ends with its block: the point stands at the head of all that follow. That rests on every block beginning with a new instruction.
bool DFG_performInvalidationPointInjection(DFGGraph *g)
{
    assert(g->form != DFG_SSA);
    InvalidationPointInjection p = { .insertionSet = { .graph = g } };
    BitVector blocksThatNeedInvalidationPoints = { 0 };
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        p.originThatHadFire = noOrigin;
        Vector_for(&block->nodes, i)
            handle(&p, i, block->nodes.data[i]);
        if (CodeOrigin_isSet(p.originThatHadFire)) {
            for (uint32_t i = DFGBasicBlock_numSuccessors(block); i--;)
                BitVector_set(g->arena, &blocksThatNeedInvalidationPoints, (*DFGBasicBlock_successor(block, i))->index);
        }
        DFGInsertionSet_execute(&p.insertionSet, block);
    }
    Vector_for(&g->blocks, b) {
        if (!BitVector_get(&blocksThatNeedInvalidationPoints, b))
            continue;
        insertInvalidationCheck(&p, 0, g->blocks.data[b]->nodes.data[0]);
        DFGInsertionSet_execute(&p.insertionSet, g->blocks.data[b]);
    }
    return true;
}
