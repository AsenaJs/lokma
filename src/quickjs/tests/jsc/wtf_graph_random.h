/// Random graphs for the tests of jsc/wtf/graph: blocks that are missing or cannot be reached, edges that stand twice, loops into the middle.
#ifndef LOKMA_WTF_GRAPH_RANDOM_H
#define LOKMA_WTF_GRAPH_RANDOM_H
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "wtf_graph.h"

#define check(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: seed %llu: %s\n", __FILE__, __LINE__, (unsigned long long)seed, #x), exit(1)))

extern uint64_t seed;
uint32_t below(uint32_t n);
void seedWith(uint64_t s);

typedef struct TestGraph {
    uint32_t numNodes, numRoots;
    bool *isThere;
    NodeList *successors, *predecessors;
} TestGraph;
/// `numRoots` blocks at the beginning have no predecessor.
TestGraph *TestGraph_random(Arena *arena, uint32_t numNodes, uint32_t numRoots);
/// Blocks in order with short jumps forwards and few edges back, as a program has them.
TestGraph *TestGraph_program(Arena *arena, uint32_t numNodes);
CFG TestGraph_cfg(TestGraph *g);

/// What a node reaches without entering `without` (NoNode: nothing is forbidden), itself included.
void slowReach(const CFG *g, uint32_t from, uint32_t without, bool *reached);
/// result[from * n + to]: every way from the root to `to` passes `from`. What cannot be reached is dominated by itself only.
bool *slowDominators(const CFG *g);

void testRest(uint64_t rounds);
void testLiveness(uint64_t rounds);
void measureRest(void);
#endif
