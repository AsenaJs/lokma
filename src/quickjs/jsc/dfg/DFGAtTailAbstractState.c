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
        s->tupleValuesAtTail[n] = Arena_allocate(g->arena, g->tupleData.size * sizeof(Value));
        for (uint32_t i = 0; i < b->ssa->valuesAtTailCount; i++) {
            const DFGNodeAbstractValuePair *entry = &b->ssa->valuesAtTail[i];
            if (entry->tuple) {
                DFGNode *node = DFGNodeFlowProjection_node(entry->node);
                for (uint32_t j = 0; j < DFGNode_tupleSize(node); j++)
                    s->tupleValuesAtTail[n][DFGNode_tupleOffset(node) + j] = entry->tuple[j];
            } else
                add(s, n, entry->node, &entry->value);
        }
    }
}
void DFGAtTailAbstractState_initializeTo(State *s, DFGBasicBlock *b)
{
    s->block = b;
    s->isValid = b->cfaHasVisited && b->cfaDidFinish;
    s->structureClobberState = b->cfaStructureClobberStateAtTail;
}
void DFGAtTailAbstractState_createValueForNode(State *s, DFGNodeFlowProjection node) { add(s, s->block->index, node, NULL); }
