/// After dfg/DFGPhantomInsertionPhase.cpp of JavaScriptCore (two-clause BSD): the generator frees a register at the last use of a node. If an exit behind that use can still ask for the node, because the
/// bytecode has it in a variable that lives, a Phantom behind the last such exit is one use more.
#include "DFGEffects.h"
#include "DFGPhase.h"

typedef struct PhantomInsertion {
    DFGInsertionSet insertionSet;
    /// By operand: the node that a MovHint of this block has put there.
    DFGNode **values;
    DFGBasicBlock *block;
    uint32_t currentEpoch, lastExitingIndex;
    bool hasAlreadyKilled;
    DFGOperand alreadyKilled;
} PhantomInsertion;

static DFGNode **valueOf(PhantomInsertion *p, DFGOperand o) { return &p->values[DFGOperandCounts_operandIndex(p->insertionSet.graph->operands, o)]; }

/// NodeOrigin::forInsertingAfter.
static DFGNodeOrigin originForInsertingAfter(DFGGraph *g, DFGNode *node)
{
    DFGNodeOrigin origin = node->origin;
    if (origin.exitOK && DFG_clobbersExitState(g, node))
        origin.exitOK = false;
    return origin;
}

/// Only a node that nobody has used since the last exit, and that was there before it, needs the Phantom. The uses are counted already, so the new one is counted by hand.
static void processKilledOperand(void *data, DFGOperand operand)
{
    PhantomInsertion *p = data;
    if (p->hasAlreadyKilled && DFGOperand_isEqual(operand, p->alreadyKilled))
        return;
    DFGNode **place = valueOf(p, operand), *killed = *place;
    if (!killed)
        return;
    *place = NULL;
    if (killed->epoch == p->currentEpoch)
        return;
    killed->refCount++;
    DFGNode *lastExiting = p->block->nodes.data[p->lastExitingIndex];
    DFGInsertionSet_insertNode(&p->insertionSet, p->lastExitingIndex + 1, SpecNone, DFG_Phantom, originForInsertingAfter(p->insertionSet.graph, lastExiting), 0, 0, DFGNode_defaultEdge(killed), DFG_NO_EDGE, DFG_NO_EDGE);
}

static void noteValue(PhantomInsertion *p, const DFGNode *node)
{
    if (node->op == DFG_MovHint || node->op == DFG_ZombieHint)
        *valueOf(p, DFGNode_unlinkedOperand(node)) = DFGNode_child(node, 0);
    else if (node->op == DFG_GetLocal || node->op == DFG_SetArgumentDefinitely || node->op == DFG_SetArgumentMaybe)
        *valueOf(p, DFGNode_operand(node)) = NULL;
}

static void handleNode(PhantomInsertion *p, uint32_t index)
{
    DFGGraph *g = p->insertionSet.graph;
    DFGNode *node = p->block->nodes.data[index];
    noteValue(p, node);
    bool nodeMayExit = DFG_mayExit(g, node) != DFG_DoesNotExit;
    if (nodeMayExit) {
        p->currentEpoch++;
        p->lastExitingIndex = index;
    }
    DFG_DO_TO_CHILDREN(g, node, edge)
        DFGEdge_node(*edge)->epoch = p->currentEpoch;
    node->epoch = p->currentEpoch;
    p->hasAlreadyKilled = false;
    if (node->op == DFG_SetLocal) {
        DFGOperand operand = DFGNode_operand(node);
        if (nodeMayExit) {
            processKilledOperand(p, operand);
            p->alreadyKilled = operand;
            p->hasAlreadyKilled = true;
        }
        *valueOf(p, operand) = NULL;
    }
    DFG_forAllKilledOperands(g, node, index + 1 < p->block->nodes.size ? p->block->nodes.data[index + 1] : NULL, processKilledOperand, p);
}

/// Behind DCE: before it every SetLocal seems to run, and there would be too few Phantoms.
bool DFG_performPhantomInsertion(DFGGraph *g)
{
    DFGPhase_require(g->refCountState == DFG_ExactRefCount, "phantom insertion", "the uses are not counted");
    size_t bytes = DFGOperandCounts_numberOfOperands(g->operands) * sizeof(DFGNode *);
    PhantomInsertion p = { .insertionSet = { .graph = g }, .values = Arena_allocate(g->arena, bytes ? bytes : 1) };
    DFGGraph_clearEpochs(g);
    Vector_for(&g->blocks, b) {
        p.block = g->blocks.data[b];
        if (!p.block)
            continue;
        memset(p.values, 0, bytes);
        p.currentEpoch = 1;
        p.lastExitingIndex = 0;
        Vector_for(&p.block->nodes, i)
            handleNode(&p, i);
        DFGInsertionSet_execute(&p.insertionSet, p.block);
    }
    return true;
}
