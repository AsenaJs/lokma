/// wtf/GraphOrdering.h (two-clause BSD): the nodes of a graph before or after all that is reached from them, without recursion.
#include <stdio.h>
#include <stdlib.h>

#include "GraphInternal.h"

typedef enum GraphOrder : uint8_t { GraphOrder_PreOrder, GraphOrder_PostOrder } GraphOrder;

_Noreturn void Graph_crash(const char *file, int line, const char *what)
{
    fprintf(stderr, "lokma: %s:%d: %s\n", file, line, what);
    abort();
}

static void appendNodeOrderFromRoots(Arena *arena, const CFG *g, const uint32_t *roots, uint32_t numRoots, GraphOrder order, NodeList *output)
{
    const uint32_t revisitFlag = 1u << 31;
    uint32_t numNodes = g->numNodes(g->graph);
    if (!numNodes)
        return;
    RELEASE_ASSERT(numNodes < revisitFlag);
    Arena scratch;
    Arena_begin(&scratch);
    BitVector visited = newBitVector(&scratch, numNodes);
    NodeList stack = { 0 };
    for (uint32_t i = 0; i < numRoots; i++)
        Vector_append(&scratch, &stack, roots[i]);
    while (stack.size) {
        uint32_t entry = Vector_takeLast(&stack);
        if (entry & revisitFlag) {
            Vector_append(arena, output, entry & ~revisitFlag);
            continue;
        }
        if (!addNode(&visited, entry))
            continue;
        if (order == GraphOrder_PreOrder)
            Vector_append(arena, output, entry);
        else
            Vector_append(&scratch, &stack, entry | revisitFlag);
        Neighbours successors = successorsOf(g, entry);
        for (uint32_t i = 0; i < successors.size; i++) {
            if (!BitVector_get(&visited, successors.list[i]))
                Vector_append(&scratch, &stack, successors.list[i]);
        }
    }
    Arena_end(&scratch);
}

static const uint32_t rootOnly[1] = { 0 };

void CFG_blocksInPreOrder(Arena *arena, const CFG *g, NodeList *order)
{
    appendNodeOrderFromRoots(arena, g, rootOnly, 1, GraphOrder_PreOrder, order);
}

void CFG_blocksInPostOrder(Arena *arena, const CFG *g, NodeList *order)
{
    appendNodeOrderFromRoots(arena, g, rootOnly, 1, GraphOrder_PostOrder, order);
}

void CFG_blocksInPreOrderFrom(Arena *arena, const CFG *g, const NodeList *roots, NodeList *order)
{
    appendNodeOrderFromRoots(arena, g, roots->data, roots->size, GraphOrder_PreOrder, order);
}

void CFG_blocksInPostOrderFrom(Arena *arena, const CFG *g, const NodeList *roots, NodeList *order)
{
    appendNodeOrderFromRoots(arena, g, roots->data, roots->size, GraphOrder_PostOrder, order);
}
