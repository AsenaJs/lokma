/// After dfg/DFGPhiChildren.cpp of JavaScriptCore (two-clause BSD).
#include "DFGPhiChildren.h"

#define KEY(p) ((uint64_t)(uintptr_t)(p))

void DFGPhiChildren_init(DFGPhiChildren *c, Arena *arena, const DFGGraph *g)
{
    *c = (DFGPhiChildren){ .arena = arena };
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->nodes.size; i++) {
            DFGNode *node = block->nodes.data[i];
            if (node->op != DFG_Upsilon)
                continue;
            uint64_t *place = HashMap_add(arena, &c->children, KEY(DFGNode_phi(node)), 0, NULL);
            if (!*place)
                *place = KEY(Arena_allocate(arena, sizeof(DFGUpsilonList)));
            Vector_append(arena, (DFGUpsilonList *)(uintptr_t)*place, node);
        }
    }
}

const DFGUpsilonList *DFGPhiChildren_upsilonsOf(const DFGPhiChildren *c, const DFGNode *phi)
{
    const uint64_t *place = HashMap_find(&c->children, KEY(phi));
    return place ? (const DFGUpsilonList *)(uintptr_t)*place : NULL;
}

void DFGPhiChildren_forAllTransitiveIncomingValues(DFGPhiChildren *c, DFGNode *node, void (*each)(void *data, DFGNode *incoming), void *data)
{
    if (node->op != DFG_Phi) {
        each(data, node);
        return;
    }
    HashSet seen = { 0 };
    Vector(DFGNode *) worklist = { 0 };
    HashSet_add(c->arena, &seen, KEY(node));
    Vector_append(c->arena, &worklist, node);
    while (worklist.size) {
        const DFGUpsilonList *upsilons = DFGPhiChildren_upsilonsOf(c, Vector_takeLast(&worklist));
        for (uint32_t i = 0; upsilons && i < upsilons->size; i++) {
            DFGNode *incoming = DFGEdge_node(upsilons->data[i]->children.child[0]);
            if (incoming->op != DFG_Phi)
                each(data, incoming);
            else if (HashSet_add(c->arena, &seen, KEY(incoming)))
                Vector_append(c->arena, &worklist, incoming);
        }
    }
}
