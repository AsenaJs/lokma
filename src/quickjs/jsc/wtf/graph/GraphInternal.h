/// Our own declarations for the port.
/// What the files of this folder share: the check that also stands in a release, and a short way to the lists of a graph.
#ifndef LOKMA_GRAPH_INTERNAL_H
#define LOKMA_GRAPH_INTERNAL_H
#include "wtf_graph.h"

#define RELEASE_ASSERT(x) ((x) ? (void)0 : Graph_crash(__FILE__, __LINE__, #x))
_Noreturn void Graph_crash(const char *file, int line, const char *what);

typedef struct Neighbours { const uint32_t *list; uint32_t size; } Neighbours;

static inline Neighbours successorsOf(const CFG *g, uint32_t node)
{
    Neighbours result = { 0 };
    result.size = g->successors(g->graph, node, &result.list);
    return result;
}

static inline Neighbours predecessorsOf(const CFG *g, uint32_t node)
{
    Neighbours result = { 0 };
    result.size = g->predecessors(g->graph, node, &result.list);
    return result;
}

static inline void *newArray(Arena *arena, size_t count, size_t item) { return Arena_allocate(arena, count * item); }

static inline BitVector newBitVector(Arena *arena, uint32_t bits)
{
    BitVector result = { 0 };
    BitVector_ensure(arena, &result, bits);
    return result;
}

/// Sets the bit of a node of the graph; true if it was not set before.
static inline bool addNode(BitVector *set, uint32_t node)
{
    uint64_t mask = (uint64_t)1 << node % 64;
    bool isNew = !(set->words[node / 64] & mask);
    set->words[node / 64] |= mask;
    return isNew;
}
#endif
