/// The state at the end of any block, for LICM: what CFA has proved there. JavaScriptCore: dfg/DFGAtTailAbstractState.cpp (two-clause BSD).
#include "DFGAbstractState.h"

static void add(State *s, uint32_t block, DFGNodeFlowProjection node, const Value *value)
{
    Arena *a = s->graph->arena;
    if (HashMap_find(&s->valuesAtTail[block], node.word))
        return;
    Value *v = Arena_allocate(a, sizeof *v);
    if (value)
        *v = *value;
    HashMap_add(a, &s->valuesAtTail[block], node.word, (uintptr_t)v, NULL);
}

void DFGAtTailAbstractState_init(State *s, DFGGraph *g)
{
    *s = (State){ .graph = g, .kind = DFG_AtTail };
    s->valuesAtTail = Arena_allocate(g->arena, g->blocks.size * sizeof *s->valuesAtTail);
    s->tupleValuesAtTail = Arena_allocate(g->arena, g->blocks.size * sizeof *s->tupleValuesAtTail);
    Vector_for(&g->blocks, n) {
        const DFGBasicBlock *b = g->blocks.data[n];
        if (!b)
            continue;
        for (uint32_t i = 0; i < b->ssa->valuesAtTailCount; i++)
            add(s, n, b->ssa->valuesAtTail[i].node, &b->ssa->valuesAtTail[i].value);
        s->tupleValuesAtTail[n] = Arena_allocate(g->arena, g->tupleData.size * sizeof(Value));
    }
}
void DFGAtTailAbstractState_initializeTo(State *s, DFGBasicBlock *b)
{
    s->block = b;
    s->isValid = b->cfaDidFinish;
    s->structureClobberState = b->cfaStructureClobberStateAtTail;
}
void DFGAtTailAbstractState_createValueForNode(State *s, DFGNodeFlowProjection node) { add(s, s->block->index, node, NULL); }
