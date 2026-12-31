/// Liveness against a search for a way from the place to a use that meets no def, and SSACalculator against walks through the graph that remember the last def.
#include "wtf_graph_random.h"

typedef struct Program {
    TestGraph *graph;
    uint32_t numThings;
    uint32_t *blockSize;
    NodeList **use, **def;
} Program;

static uint32_t numThings(const void *graph) { return ((const Program *)graph)->numThings; }
static uint32_t blockSize(const void *graph, uint32_t block) { return ((const Program *)graph)->blockSize[block]; }

static void actionsAt(void *graph, uint32_t block, uint32_t boundary, LivenessActionGroup *group)
{
    const Program *p = graph;
    const NodeList *use = &p->use[block][boundary], *def = &p->def[block][boundary];
    group->use = use->data;
    group->numUse = use->size;
    group->def = def->data;
    group->numDef = def->size;
}

/// Leaves out what is empty, and hands over lists that are gone after the call.
static void stream(void *graph, uint32_t block, void (*f)(void *data, const LivenessActionGroup *group), void *data)
{
    for (uint32_t boundary = blockSize(graph, block) + 1; boundary--;) {
        LivenessActionGroup group = { .boundary = boundary };
        actionsAt(graph, block, boundary, &group);
        if (!group.numUse && !group.numDef)
            continue;
        uint32_t *use = malloc(4 * (group.numUse + 1)), *def = malloc(4 * (group.numDef + 1));
        if (group.numUse)
            memcpy(use, group.use, 4 * group.numUse);
        if (group.numDef)
            memcpy(def, group.def, 4 * group.numDef);
        group.use = use;
        group.def = def;
        f(data, &group);
        free(use);
        free(def);
    }
}

static Program *randomProgram(Arena *arena, TestGraph *g)
{
    Program *p = Arena_allocate(arena, sizeof *p);
    uint32_t n = g->numNodes;
    p->graph = g;
    p->numThings = below(5) ? 1 + below(300) : below(3) * 64;
    p->blockSize = Arena_allocate(arena, n * 4);
    p->use = Arena_allocate(arena, n * sizeof *p->use);
    p->def = Arena_allocate(arena, n * sizeof *p->def);
    for (uint32_t block = 0; block < n; block++) {
        uint32_t size = p->blockSize[block] = below(6);
        p->use[block] = Arena_allocate(arena, (size + 1) * sizeof(NodeList));
        p->def[block] = Arena_allocate(arena, (size + 1) * sizeof(NodeList));
        for (uint32_t i = 0; i <= size && p->numThings; i++) {
            uint32_t range = below(2) ? p->numThings : 1 + below(p->numThings);
            for (uint32_t j = below(4); j--;)
                Vector_append(arena, &p->use[block][i], below(range));
            for (uint32_t j = below(4); j--;)
                Vector_append(arena, &p->def[block][i], below(range));
        }
    }
    return p;
}

static bool in(const NodeList *list, uint32_t thing)
{
    for (uint32_t i = 0; i < list->size; i++) {
        if (list->data[i] == thing)
            return true;
    }
    return false;
}

/// Is there a way from the place in front of instruction `at` (the tail, if it is the size of the block) to a use?
static bool slowIsLive(const Program *p, uint32_t block, uint32_t at, uint32_t thing, bool *entered)
{
    for (; !in(&p->use[block][at], thing); at++) {
        if (at == p->blockSize[block]) {
            const NodeList *successors = &p->graph->successors[block];
            for (uint32_t i = 0; i < successors->size; i++) {
                uint32_t next = successors->data[i];
                if (entered[next] || in(&p->def[next][0], thing))
                    continue;
                entered[next] = true;
                if (slowIsLive(p, next, 0, thing, entered))
                    return true;
            }
            return false;
        }
        if (in(&p->def[block][at + 1], thing))
            return false;
    }
    return true;
}

static uint64_t lives, places;

static void compare(const Program *p, const LiveSet *set, uint32_t block, uint32_t at, bool head)
{
    uint32_t n = p->graph->numNodes, next = LiveSet_next(set, 0);
    bool *entered = malloc(n);
    for (uint32_t thing = 0; thing < p->numThings; thing++) {
        memset(entered, 0, n);
        bool expected = !(head && in(&p->def[block][0], thing)) && slowIsLive(p, block, at, thing, entered);
        check(LiveSet_contains(set, thing) == expected);
        check((next == thing) == expected);
        if (next == thing)
            next = LiveSet_next(set, thing + 1);
        lives += expected;
        places++;
    }
    check(next == NoNode);
    free(entered);
}

static void liveness(Arena *arena, TestGraph *g, bool streams)
{
    Program *p = randomProgram(arena, g);
    CFG cfg = TestGraph_cfg(g);
    LivenessAdapter adapter = { p, numThings, blockSize, streams ? stream : NULL, actionsAt };
    Liveness *l = Liveness_new(arena, &cfg, adapter);
    memset(&cfg, 0, sizeof cfg);
    adapter.forEachActionGroupDescending = stream;
    adapter.actionsAt = NULL;
    cfg = TestGraph_cfg(g);
    Liveness *streamed = Liveness_new(arena, &cfg, adapter);
    LiveSet own = Liveness_makeWorkset(l);
    for (uint32_t block = 0; block < g->numNodes; block++) {
        if (!g->isThere[block])
            continue;
        uint32_t size = p->blockSize[block];
        LiveSet head = Liveness_liveAtHead(l, block), tail = Liveness_liveAtTail(l, block);
        compare(p, &head, block, 0, true);
        compare(p, &tail, block, size, false);
        head = Liveness_liveAtHead(streamed, block);
        compare(p, &head, block, 0, true);
        tail = Liveness_liveAtTail(streamed, block);
        compare(p, &tail, block, size, false);
        LivenessLocalCalc_begin(l, block);
        Liveness_copyLiveAtTailInto(l, &own, block);
        for (uint32_t i = size; i--;) {
            LivenessLocalCalc_execute(l, block, i);
            compare(p, &l->workset, block, i, false);
            for (uint32_t j = 0; j < p->def[block][i + 1].size; j++) {
                uint32_t thing = p->def[block][i + 1].data[j];
                bool was = LiveSet_contains(&own, thing);
                check(LiveSet_remove(&own, thing) == was && !LiveSet_contains(&own, thing));
            }
            for (uint32_t j = 0; j < p->use[block][i].size; j++) {
                uint32_t thing = p->use[block][i].data[j];
                bool was = LiveSet_contains(&own, thing);
                check(LiveSet_add(arena, &own, thing) == !was && LiveSet_contains(&own, thing));
            }
            compare(p, &own, block, i, false);
        }
    }
}

typedef struct Phis { uint32_t numVariables, modulus; bool *asked; char *phis; } Phis;
static void *makePhi(void *data, uint32_t variable, uint32_t block)
{
    Phis *p = data;
    check(!p->asked[block * p->numVariables + variable]);
    p->asked[block * p->numVariables + variable] = true;
    return block % p->modulus ? NULL : &p->phis[block * p->numVariables + variable];
}

typedef struct ExpectedPhis { bool *asked; uint32_t modulus; } ExpectedPhis;

static bool expectPhi(void *data, uint32_t block)
{
    ExpectedPhis *expected = data;
    expected->asked[block] = true;
    return !(block % expected->modulus);
}

static uint64_t phisSeen;

static void ssa(Arena *arena, TestGraph *g)
{
    uint32_t n = g->numNodes, numVariables = 1 + below(6), numDefs = below(3 * numVariables);
    CFG cfg = TestGraph_cfg(g);
    Dominators *d = Dominators_new(arena, &cfg);
    SSACalculator *s = SSACalculator_new(arena, &cfg, d), *pruned = SSACalculator_new(arena, &cfg, d);
    memset(&cfg, 0, sizeof cfg);
    if (below(2)) {
        SSACalculator_newVariable(s);
        SSACalculator_newDef(s, 0, 0, s);
        Phis none = { 1, 1, calloc(n, 1), Arena_allocate(arena, n) };
        SSACalculator_computePhis(s, makePhi, &none);
        SSACalculator_reset(s);
        free(none.asked);
    }
    for (uint32_t v = 0; v < numVariables; v++)
        check(SSACalculator_newVariable(s) == v && SSACalculator_newVariable(pruned) == v);
    size_t cells = (size_t)n * numVariables;
    SSACalculatorDef **last = Arena_allocate(arena, cells * sizeof *last), **phi = Arena_allocate(arena, cells * sizeof *phi);
    NodeList *defBlocks = Arena_allocate(arena, numVariables * sizeof *defBlocks);
    for (uint32_t i = 0; i < numDefs; i++) {
        uint32_t v = below(numVariables), block = below(n);
        if (!g->isThere[block])
            continue;
        SSACalculatorDef *def = SSACalculator_newDef(s, v, block, &defBlocks[v]);
        check(def->variable == v && def->block == block && def->value == &defBlocks[v]);
        last[block * numVariables + v] = def;
        SSACalculator_newDefBlock(pruned, v, block);
        Vector_append(arena, &defBlocks[v], block);
    }
    Phis every = { numVariables, 1, calloc(cells, 1), Arena_allocate(arena, cells) }, some = { numVariables, 1 + below(3), calloc(cells, 1), Arena_allocate(arena, cells) };
    bool *expectedPruned = Arena_allocate(arena, cells);
    SSACalculator_computePhis(s, makePhi, &every);
    SSACalculator_computePhis(pruned, makePhi, &some);
    for (uint32_t v = 0; v < numVariables; v++) {
        NodeList frontier = { 0 };
        Dominators_iteratedDominanceFrontier(arena, d, &defBlocks[v], &frontier);
        ExpectedPhis expected = { expectedPruned + v * n, some.modulus };
        Dominators_prunedIteratedDominanceFrontier(d, &defBlocks[v], expectPhi, &expected);
        uint32_t asked = 0;
        for (uint32_t block = 0; block < n; block++) {
            asked += every.asked[block * numVariables + v];
            check(some.asked[block * numVariables + v] == expected.asked[block]);
        }
        check(asked == frontier.size);
        for (uint32_t i = 0; i < frontier.size; i++)
            check(every.asked[frontier.data[i] * numVariables + v]);
    }
    for (uint32_t block = 0; block < n; block++) {
        uint32_t count, expected = 0;
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(s, block, &count);
        for (uint32_t v = 0; v < numVariables; v++)
            expected += every.asked[block * numVariables + v];
        check(count == expected);
        phisSeen += count;
        for (uint32_t i = 0; i < count; i++) {
            check(phis[i]->block == block && phis[i]->value == &every.phis[block * numVariables + phis[i]->variable]);
            phi[block * numVariables + phis[i]->variable] = phis[i];
        }
        phis = SSACalculator_phisForBlock(pruned, block, &count);
        expected = 0;
        for (uint32_t v = 0; v < numVariables; v++) {
            if (!expectedPruned[v * n + block] || block % some.modulus)
                continue;
            check(expected < count && phis[expected]->variable == v);
            check(phis[expected]->block == block && phis[expected]->value == &some.phis[block * numVariables + v]);
            expected++;
        }
        check(count == expected);
    }
    SSACalculatorDef **current = calloc(numVariables, sizeof *current);
    for (uint32_t walk = 0; walk < 10; walk++) {
        memset(current, 0, numVariables * sizeof *current);
        for (uint32_t block = 0, steps = 0; steps < 3 * n + 3; steps++) {
            for (uint32_t v = 0; v < numVariables; v++) {
                uint32_t cell = block * numVariables + v;
                if (phi[cell])
                    current[v] = phi[cell];
                else
                    check(SSACalculator_reachingDefAtHead(s, block, v) == current[v]);
                if (last[cell])
                    current[v] = last[cell];
                check(SSACalculator_reachingDefAtTail(s, block, v) == current[v]);
            }
            if (!g->successors[block].size)
                break;
            block = g->successors[block].data[below(g->successors[block].size)];
        }
    }
    free(current);
    free(every.asked);
    free(some.asked);
}

void testLiveness(uint64_t rounds)
{
    for (uint64_t s = 1; s <= rounds; s++) {
        seedWith(s + 1000000);
        Arena arena;
        Arena_begin(&arena);
        uint32_t n = 1 + below(s % 8 ? 14 : 40);
        TestGraph *g = s % 2 ? TestGraph_random(&arena, n, 1) : TestGraph_program(&arena, n);
        if (s % 4 < 2)
            liveness(&arena, g, s % 3);
        ssa(&arena, g);
        Arena_end(&arena);
    }
    printf("liveness: %llu questions, %llu live; ssa: %llu phis\n", (unsigned long long)places, (unsigned long long)lives, (unsigned long long)phisSeen);
}
