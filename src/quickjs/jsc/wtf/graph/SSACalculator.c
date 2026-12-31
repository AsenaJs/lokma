/// wtf/SSACalculator.h (two-clause BSD): Cytron, Ferrante, Rosen, Wegman and Zadeck, "Efficiently Computing Static Single Assignment Form and the Control Dependence Graph" (TOPLAS
/// 1991). The dominance frontiers are worked out once for all variables, by the way of Cooper, Harvey and Kennedy ("A Simple, Fast Dominance Algorithm", 2001).
#include "GraphInternal.h"

typedef struct SSACalculatorVariable { NodeList blocksWithDefs; bool hasDefsWithoutValues; } SSACalculatorVariable;
/// `defs`: variable to the def that counts at the tail.
typedef struct SSACalculatorBlockData { HashMap defs; Vector(SSACalculatorDef *) phis; } SSACalculatorBlockData;

struct SSACalculator {
    Arena *arena;
    CFG cfg;
    const Dominators *dominators;
    uint32_t numNodes;
    Vector(SSACalculatorVariable) variables;
    SSACalculatorBlockData *data;
    NodeList *dominanceFrontiers;
};

SSACalculator *SSACalculator_new(Arena *arena, const CFG *g, const Dominators *d)
{
    SSACalculator *s = Arena_allocate(arena, sizeof *s);
    s->arena = arena;
    s->cfg = *g;
    s->dominators = d;
    s->numNodes = g->numNodes(g->graph);
    s->data = newArray(arena, s->numNodes, sizeof *s->data);
    return s;
}

void SSACalculator_reset(SSACalculator *s)
{
    s->variables.size = 0;
    memset(s->data, 0, s->numNodes * sizeof *s->data);
}

uint32_t SSACalculator_newVariable(SSACalculator *s)
{
    Vector_append(s->arena, &s->variables, { 0 });
    return s->variables.size - 1;
}

static SSACalculatorDef *makeDef(SSACalculator *s, uint32_t variable, uint32_t block, void *value)
{
    SSACalculatorDef *def = Arena_allocate(s->arena, sizeof *def);
    *def = (SSACalculatorDef){ variable, block, value };
    return def;
}

SSACalculatorDef *SSACalculator_newDef(SSACalculator *s, uint32_t variable, uint32_t block, void *value)
{
    SSACalculatorDef *def = makeDef(s, variable, block, value);
    bool isNew;
    uint64_t *place = HashMap_add(s->arena, &s->data[block].defs, variable, (uintptr_t)def, &isNew);
    if (isNew)
        Vector_append(s->arena, &s->variables.data[variable].blocksWithDefs, block);
    else
        *place = (uintptr_t)def;
    return def;
}

void SSACalculator_newDefBlock(SSACalculator *s, uint32_t variable, uint32_t block)
{
    SSACalculatorVariable *v = &s->variables.data[variable];
    v->hasDefsWithoutValues = true;
    if (!v->blocksWithDefs.size || Vector_last(&v->blocksWithDefs) != block)
        Vector_append(s->arena, &v->blocksWithDefs, block);
}

static void ensureDominanceFrontiers(SSACalculator *s)
{
    if (s->dominanceFrontiers)
        return;
    const CFG *g = &s->cfg;
    s->dominanceFrontiers = newArray(s->arena, s->numNodes, sizeof *s->dominanceFrontiers);
    for (uint32_t block = 0; block < s->numNodes; block++) {
        if (!g->isThere(g->graph, block))
            continue;
        Neighbours predecessors = predecessorsOf(g, block);
        if (predecessors.size < 2)
            continue;
        uint32_t idom = Dominators_idom(s->dominators, block);
        for (uint32_t i = 0; i < predecessors.size; i++) {
            for (uint32_t runner = predecessors.list[i]; runner != NoNode && runner != idom; runner = Dominators_idom(s->dominators, runner)) {
                NodeList *frontier = &s->dominanceFrontiers[runner];
                if (!frontier->size || Vector_last(frontier) != block)
                    Vector_append(s->arena, frontier, block);
            }
        }
    }
}

void SSACalculator_computePhis(SSACalculator *s, void *(*make)(void *data, uint32_t variable, uint32_t block), void *data)
{
    ensureDominanceFrontiers(s);
    Arena scratch;
    Arena_begin(&scratch);
    uint32_t *visited = newArray(&scratch, s->numNodes, sizeof *visited);
    NodeList worklist = { 0 };
    for (uint32_t variable = 0; variable < s->variables.size; variable++) {
        uint32_t epoch = variable + 1;
        const NodeList *blocksWithDefs = &s->variables.data[variable].blocksWithDefs;
        worklist.size = 0;
        for (uint32_t i = 0; i < blocksWithDefs->size; i++)
            Vector_append(&scratch, &worklist, blocksWithDefs->data[i]);
        while (worklist.size) {
            const NodeList *frontier = &s->dominanceFrontiers[Vector_takeLast(&worklist)];
            for (uint32_t i = 0; i < frontier->size; i++) {
                uint32_t to = frontier->data[i];
                if (visited[to] == epoch)
                    continue;
                visited[to] = epoch;
                void *phi = make(data, variable, to);
                if (!phi)
                    continue;
                SSACalculatorDef *phiDef = makeDef(s, variable, to, phi);
                Vector_append(s->arena, &s->data[to].phis, phiDef);
                HashMap_add(s->arena, &s->data[to].defs, variable, (uintptr_t)phiDef, NULL);
                Vector_append(&scratch, &worklist, to);
            }
        }
    }
    Arena_end(&scratch);
}

SSACalculatorDef *const *SSACalculator_phisForBlock(const SSACalculator *s, uint32_t block, uint32_t *count)
{
    *count = s->data[block].phis.size;
    return s->data[block].phis.data;
}

SSACalculatorDef *SSACalculator_reachingDefAtTail(SSACalculator *s, uint32_t startingBlock, uint32_t variable)
{
    RELEASE_ASSERT(!s->variables.data[variable].hasDefsWithoutValues);
    for (uint32_t block = startingBlock; block != NoNode; block = Dominators_idom(s->dominators, block)) {
        const uint64_t *found = HashMap_find(&s->data[block].defs, variable);
        if (!found)
            continue;
        uint64_t def = *found;
        for (uint32_t other = startingBlock; other != block; other = Dominators_idom(s->dominators, other))
            HashMap_add(s->arena, &s->data[other].defs, variable, def, NULL);
        return (SSACalculatorDef *)(uintptr_t)def;
    }
    return NULL;
}

SSACalculatorDef *SSACalculator_reachingDefAtHead(SSACalculator *s, uint32_t block, uint32_t variable)
{
    return SSACalculator_reachingDefAtTail(s, Dominators_idom(s->dominators, block), variable);
}
