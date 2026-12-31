/// After dfg/DFGMovHintRemovalPhase.cpp of JavaScriptCore (two-clause BSD): a MovHint that no exit can see becomes a ZombieHint, so that its value need not live until then. Backwards over all blocks, to a fixpoint.
///
/// A register is Observed where a node behind may leave and the bytecode there still reads it; for a node that leaves only by an exception, what the `catch` reads. It is Anchored where it lives at the end of a block: that
/// is where OSRAvailabilityAnalysis throws away the fields of objects that no living register leads to, so the hint of an object that was not made stays, although no exit sees this register.
#include "DFGPhase.h"
#include <string.h>

typedef enum HintLiveness : uint8_t { Liveness_Dead, Liveness_Anchored, Liveness_Observed } HintLiveness;
typedef struct Removal {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
    /// By use kind: the constant that a ZombieHint gets.
    HashMap constants;
    uint8_t *live;
    bool changed;
} Removal;
static const char phaseName[] = "MovHint removal";

static uint8_t *liveOperand(const Removal *r, DFGOperand o) { return &r->live[DFGOperandCounts_operandIndex(r->graph->operands, o)]; }
static void anchor(void *data, DFGOperand o)
{
    uint8_t *live = liveOperand(data, o);
    *live = *live < Liveness_Anchored ? Liveness_Anchored : *live;
}
static void observe(void *data, DFGOperand o) { *liveOperand(data, o) = Liveness_Observed; }

static void useTerminalOperands(Removal *r, const DFGBasicBlock *block) { DFGGraph_forAllLiveInBytecode(r->graph, DFGBasicBlock_terminal(block, NULL)->origin.forExit, anchor, r); }
static void useExitOperands(Removal *r, DFGNode *node)
{
    switch (DFG_mayExit(r->graph, node)) {
    case DFG_DoesNotExit:
        return;
    case DFG_Exits:
        DFGGraph_forAllLiveInBytecode(r->graph, node->origin.forExit, observe, r);
        return;
    case DFG_ExitsForExceptions: {
        CodeOrigin catchOrigin;
        const UnlinkedHandlerInfo *handler = NULL;
        if (DFGGraph_willCatchExceptionInMachineFrame(r->graph, node->origin.forExit, &catchOrigin, &handler))
            DFGGraph_forAllLiveInBytecode(r->graph, catchOrigin, observe, r);
        return;
    }
    }
}

static void makeZombie(Removal *r, DFGNode *node)
{
    DFGNode_setOpAndDefaultFlags(node, DFG_ZombieHint);
    const DFGUseKind useKind = DFGEdge_useKind(node->children.child[0]);
    bool isNew;
    uint64_t *constant = HashMap_add(r->graph->arena, &r->constants, useKind, 0, &isNew);
    if (isNew)
        *constant = (uint64_t)(uintptr_t)DFGEdge_node(DFGInsertionSet_insertBottomConstantForUse(&r->insertionSet, 0, r->graph->blocks.data[0]->nodes.data[0]->origin, useKind));
    node->children.child[0] = DFGEdge_make((DFGNode *)(uintptr_t)*constant, useKind);
    r->changed = true;
}

/// `removes`: the fixpoint is there, and hints that nobody sees go.
static void walkBlock(Removal *r, const DFGBasicBlock *block, bool removes)
{
    useTerminalOperands(r, block);
    for (uint32_t i = block->nodes.size; i--;) {
        DFGNode *node = block->nodes.data[i];
        if (node->op == DFG_MovHint) {
            uint8_t *live = liveOperand(r, DFGNode_unlinkedOperand(node));
            const HintLiveness required = DFGNode_isPhantomAllocation(DFGNode_child(node, 0)) ? Liveness_Anchored : Liveness_Observed;
            if (removes && *live < required)
                makeZombie(r, node);
            *live = Liveness_Dead;
        }
        useExitOperands(r, node);
    }
}

bool DFG_performMovHintRemoval(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "the graph is not in SSA");
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    const size_t size = (size_t)g->blocks.size * operands + 1;
    Arena temporary;
    Arena_begin(&temporary);
    Removal r = { .graph = g, .insertionSet = { .graph = g }, .live = Arena_allocate(&temporary, operands + 1) };
    uint8_t *liveAtHead = Arena_allocate(&temporary, size), *liveAtTail = Arena_allocate(&temporary, size);
    bool *isUpToDate = Arena_allocate(&temporary, g->blocks.size + 1);
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t b = g->blocks.size; b--;) {
            const DFGBasicBlock *block = g->blocks.data[b];
            if (!block || isUpToDate[b])
                continue;
            isUpToDate[b] = true;
            memcpy(r.live, &liveAtTail[b * (size_t)operands], operands);
            walkBlock(&r, block, false);
            if (!memcmp(r.live, &liveAtHead[b * (size_t)operands], operands))
                continue;
            memcpy(&liveAtHead[b * (size_t)operands], r.live, operands);
            changed = true;
            Vector_for(&block->predecessors, p) {
                const uint32_t predecessor = block->predecessors.data[p]->index;
                uint8_t *atTail = &liveAtTail[predecessor * (size_t)operands];
                isUpToDate[predecessor] = false;
                for (uint32_t o = 0; o < operands; o++)
                    atTail[o] = r.live[o] > atTail[o] ? r.live[o] : atTail[o];
            }
        }
    }
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b])
            continue;
        memcpy(r.live, &liveAtTail[b * (size_t)operands], operands);
        walkBlock(&r, g->blocks.data[b], true);
    }
    DFGInsertionSet_execute(&r.insertionSet, g->blocks.data[0]);
    Arena_end(&temporary);
    return r.changed;
}
