/// wtf/Dominators.h (two-clause BSD): who dominates whom. Immediate dominators by Semi-NCA (Georgiadis, "Linear-Time Algorithms for Dominators and Related Problems", 2005) or, in
/// very large graphs, by Lengauer and Tarjan ("A Fast Algorithm for Finding Dominators in a Flowgraph", TOPLAS 1979) with the simple LINK and EVAL; both without recursion. The tree
/// is then numbered on the way in and out, so that dominance is an inclusion of two ranges.
#include "GraphInternal.h"

/// A test builds this file with 0 here, so that every graph takes the second algorithm.
#ifndef LOKMA_MAX_NODES_FOR_SEMI_NCA
#define LOKMA_MAX_NODES_FOR_SEMI_NCA 20000
#endif
enum { maxNodesForSemiNCADominance = LOKMA_MAX_NODES_FOR_SEMI_NCA };

typedef struct DominatorsBlockData { uint32_t idomParent, firstKid, numKids, preNumber, postNumber; } DominatorsBlockData;

struct Dominators {
    CFG graph;
    uint32_t numNodes;
    DominatorsBlockData *data;
    uint32_t *idomKids;
};

/// All but `nodeIndex` are DFS numbers. They begin at 1; 0 is none.
typedef struct SemiNCABlockData { uint16_t nodeIndex, parent, semi, label, ancestor, idom; } SemiNCABlockData;
typedef Vector(uint16_t) DFSNumbers;
typedef struct SemiNCA { Arena *arena; SemiNCABlockData *data; DFSNumbers compressStack; } SemiNCA;

static uint16_t SemiNCA_eval(SemiNCA *s, uint16_t v)
{
    SemiNCABlockData *data = s->data;
    if (!data[v].ancestor)
        return data[v].label;
    s->compressStack.size = 0;
    for (uint16_t u = v; data[data[u].ancestor].ancestor; u = data[u].ancestor)
        Vector_append(s->arena, &s->compressStack, u);
    for (uint32_t i = s->compressStack.size; i--;) {
        SemiNCABlockData *block = &data[s->compressStack.data[i]];
        const SemiNCABlockData *ancestor = &data[block->ancestor];
        if (data[ancestor->label].semi < data[block->label].semi)
            block->label = ancestor->label;
        block->ancestor = ancestor->ancestor;
    }
    return data[v].label;
}

static void SemiNCA_compute(Arena *scratch, Dominators *d)
{
    const CFG *g = &d->graph;
    RELEASE_ASSERT(d->numNodes < UINT16_MAX);
    uint16_t *nodeToDFS = newArray(scratch, d->numNodes, sizeof *nodeToDFS);
    SemiNCABlockData *data = newArray(scratch, (size_t)d->numNodes + 1, sizeof *data);
    SemiNCA state = { .arena = scratch, .data = data };

    uint16_t count = 0;
    Vector(struct { uint16_t nodeIndex, parentDFS; }) worklist = { 0 };
    Vector_append(scratch, &worklist, { 0, 0 });
    while (worklist.size) {
        __typeof__(*worklist.data) item = Vector_takeLast(&worklist);
        if (nodeToDFS[item.nodeIndex])
            continue;
        uint16_t dfs = ++count;
        nodeToDFS[item.nodeIndex] = dfs;
        data[dfs] = (SemiNCABlockData){ .nodeIndex = item.nodeIndex, .parent = item.parentDFS, .semi = dfs, .label = dfs };
        Neighbours successors = successorsOf(g, item.nodeIndex);
        for (uint32_t i = 0; i < successors.size; i++) {
            uint16_t successor = (uint16_t)successors.list[i];
            if (!nodeToDFS[successor])
                Vector_append(scratch, &worklist, { successor, dfs });
        }
    }

    for (uint16_t w = count; w >= 2; w--) {
        Neighbours predecessors = predecessorsOf(g, data[w].nodeIndex);
        for (uint32_t i = 0; i < predecessors.size; i++) {
            uint16_t v = nodeToDFS[predecessors.list[i]];
            if (!v)
                continue;
            uint16_t semi = data[SemiNCA_eval(&state, v)].semi;
            if (semi < data[w].semi)
                data[w].semi = semi;
        }
        data[w].ancestor = data[w].parent;
    }

    data[1].idom = 1;
    for (uint32_t w = 2; w <= count; w++) {
        uint16_t idom = data[w].parent;
        while (idom > data[w].semi)
            idom = data[idom].idom;
        data[w].idom = idom;
        d->data[data[w].nodeIndex].idomParent = data[idom].nodeIndex;
    }
}

/// `nextInBucket` and `bucket` are a list through the blocks: a block lies in one bucket at a time.
typedef struct LengauerTarjanBlockData { uint32_t parent, semiNumber, ancestor, label, dom, bucket, nextInBucket; } LengauerTarjanBlockData;
typedef struct LengauerTarjan { Arena *arena; LengauerTarjanBlockData *data; NodeList stack; } LengauerTarjan;

static void LengauerTarjan_compress(LengauerTarjan *l, uint32_t initialBlock)
{
    LengauerTarjanBlockData *data = l->data;
    if (data[data[initialBlock].ancestor].ancestor == NoNode)
        return;
    l->stack.size = 0;
    for (uint32_t block = initialBlock; block != NoNode; block = data[block].ancestor)
        Vector_append(l->arena, &l->stack, block);
    for (uint32_t i = l->stack.size - 2; i--;) {
        LengauerTarjanBlockData *block = &data[l->stack.data[i]];
        const LengauerTarjanBlockData *ancestor = &data[block->ancestor];
        if (data[ancestor->label].semiNumber < data[block->label].semiNumber)
            block->label = ancestor->label;
        block->ancestor = ancestor->ancestor;
    }
}

static uint32_t LengauerTarjan_eval(LengauerTarjan *l, uint32_t block)
{
    if (l->data[block].ancestor == NoNode)
        return block;
    LengauerTarjan_compress(l, block);
    return l->data[block].label;
}

/// A successor is not looked at before all that hangs under the one in front of it is numbered: whoever sees a block first is its parent.
static void LengauerTarjan_computeDepthFirstPreNumbering(LengauerTarjan *l, const Dominators *d, NodeList *blockByPreNumber)
{
    BitVector seen = newBitVector(l->arena, d->numNodes);
    Vector(struct { uint32_t block, successorIndex; }) worklist = { 0 };
    addNode(&seen, 0);
    Vector_append(l->arena, &worklist, { 0, 0 });
    while (worklist.size) {
        __typeof__(*worklist.data) item = Vector_takeLast(&worklist);
        if (!item.successorIndex) {
            l->data[item.block].semiNumber = blockByPreNumber->size;
            Vector_append(l->arena, blockByPreNumber, item.block);
        }
        Neighbours successors = successorsOf(&d->graph, item.block);
        if (item.successorIndex >= successors.size)
            continue;
        if (item.successorIndex + 1 < successors.size)
            Vector_append(l->arena, &worklist, { item.block, item.successorIndex + 1 });
        uint32_t successor = successors.list[item.successorIndex];
        if (addNode(&seen, successor)) {
            Vector_append(l->arena, &worklist, { successor, 0 });
            l->data[successor].parent = item.block;
        }
    }
}

static void LengauerTarjan_compute(Arena *scratch, Dominators *d)
{
    LengauerTarjan state = { .arena = scratch, .data = newArray(scratch, d->numNodes, sizeof *state.data) };
    LengauerTarjanBlockData *data = state.data;
    for (uint32_t i = 0; i < d->numNodes; i++)
        data[i] = (LengauerTarjanBlockData){ NoNode, UINT32_MAX, NoNode, i, NoNode, NoNode, NoNode };
    NodeList blockByPreNumber = { 0 };
    LengauerTarjan_computeDepthFirstPreNumbering(&state, d, &blockByPreNumber);

    for (uint32_t currentPreNumber = blockByPreNumber.size; currentPreNumber-- > 1;) {
        uint32_t block = blockByPreNumber.data[currentPreNumber];
        Neighbours predecessors = predecessorsOf(&d->graph, block);
        for (uint32_t i = 0; i < predecessors.size; i++) {
            uint32_t semiNumber = data[LengauerTarjan_eval(&state, predecessors.list[i])].semiNumber;
            if (semiNumber < data[block].semiNumber)
                data[block].semiNumber = semiNumber;
        }
        LengauerTarjanBlockData *semiDominator = &data[blockByPreNumber.data[data[block].semiNumber]];
        data[block].nextInBucket = semiDominator->bucket;
        semiDominator->bucket = block;
        uint32_t parent = data[block].parent;
        data[block].ancestor = parent;
        for (uint32_t semiDominee = data[parent].bucket; semiDominee != NoNode; semiDominee = data[semiDominee].nextInBucket) {
            uint32_t possibleDominator = LengauerTarjan_eval(&state, semiDominee);
            data[semiDominee].dom = data[possibleDominator].semiNumber < data[semiDominee].semiNumber ? possibleDominator : parent;
        }
        data[parent].bucket = NoNode;
    }

    for (uint32_t currentPreNumber = 1; currentPreNumber < blockByPreNumber.size; currentPreNumber++) {
        uint32_t block = blockByPreNumber.data[currentPreNumber];
        if (data[block].dom != blockByPreNumber.data[data[block].semiNumber])
            data[block].dom = data[data[block].dom].dom;
        d->data[block].idomParent = data[block].dom;
    }
}

Dominators *Dominators_new(Arena *arena, const CFG *g)
{
    Dominators *d = Arena_allocate(arena, sizeof *d);
    d->graph = *g;
    d->numNodes = g->numNodes(g->graph);
    RELEASE_ASSERT(d->numNodes);
    d->data = newArray(arena, d->numNodes, sizeof *d->data);
    d->idomKids = newArray(arena, d->numNodes, sizeof *d->idomKids);
    DominatorsBlockData *data = d->data;
    for (uint32_t i = 0; i < d->numNodes; i++)
        data[i] = (DominatorsBlockData){ NoNode, 0, 0, UINT32_MAX, UINT32_MAX };

    Arena scratch;
    Arena_begin(&scratch);
    if (d->numNodes <= maxNodesForSemiNCADominance)
        SemiNCA_compute(&scratch, d);
    else
        LengauerTarjan_compute(&scratch, d);

    for (uint32_t i = 0; i < d->numNodes; i++) {
        if (data[i].idomParent != NoNode)
            data[data[i].idomParent].numKids++;
    }
    for (uint32_t i = 0, next = 0; i < d->numNodes; i++) {
        data[i].firstKid = next;
        next += data[i].numKids;
        data[i].numKids = 0;
    }
    for (uint32_t i = d->numNodes; i--;) {
        if (data[i].idomParent != NoNode) {
            DominatorsBlockData *parent = &data[data[i].idomParent];
            d->idomKids[parent->firstKid + parent->numKids++] = i;
        }
    }

    uint32_t nextPreNumber = 0, nextPostNumber = 0;
    GraphVisitList worklist = { 0 };
    Vector_append(&scratch, &worklist, { 0, GraphVisitOrder_Pre });
    while (worklist.size) {
        GraphNodeWithOrder item = Vector_takeLast(&worklist);
        switch (item.order) {
        case GraphVisitOrder_Pre:
            data[item.node].preNumber = nextPreNumber++;
            Vector_append(&scratch, &worklist, { item.node, GraphVisitOrder_Post });
            for (uint32_t i = 0; i < data[item.node].numKids; i++)
                Vector_append(&scratch, &worklist, { d->idomKids[data[item.node].firstKid + i], GraphVisitOrder_Pre });
            break;
        case GraphVisitOrder_Post:
            data[item.node].postNumber = nextPostNumber++;
            break;
        }
    }
    Arena_end(&scratch);
    return d;
}

bool Dominators_strictlyDominates(const Dominators *d, uint32_t from, uint32_t to)
{
    return d->data[to].preNumber > d->data[from].preNumber && d->data[to].postNumber < d->data[from].postNumber;
}

uint32_t Dominators_idom(const Dominators *d, uint32_t node)
{
    return d->data[node].idomParent;
}

const uint32_t *Dominators_idomKids(const Dominators *d, uint32_t node, uint32_t *count)
{
    *count = d->data[node].numKids;
    return d->idomKids + d->data[node].firstKid;
}

static void appendKids(Arena *arena, const Dominators *d, uint32_t node, NodeList *worklist)
{
    for (uint32_t i = 0; i < d->data[node].numKids; i++)
        Vector_append(arena, worklist, d->idomKids[d->data[node].firstKid + i]);
}

static void appendDominated(Arena *arena, const Dominators *d, uint32_t from, bool strictly, NodeList *into)
{
    Arena scratch;
    Arena_begin(&scratch);
    NodeList worklist = { 0 };
    if (strictly)
        appendKids(&scratch, d, from, &worklist);
    else
        Vector_append(&scratch, &worklist, from);
    while (worklist.size) {
        uint32_t block = Vector_takeLast(&worklist);
        Vector_append(arena, into, block);
        appendKids(&scratch, d, block, &worklist);
    }
    Arena_end(&scratch);
}

void Dominators_blocksDominatedBy(Arena *arena, const Dominators *d, uint32_t from, NodeList *into)
{
    appendDominated(arena, d, from, false, into);
}

void Dominators_blocksStrictlyDominatedBy(Arena *arena, const Dominators *d, uint32_t from, NodeList *into)
{
    appendDominated(arena, d, from, true, into);
}

typedef struct FrontierWalk {
    Arena scratch;
    const Dominators *d;
    BitVector set;
    NodeList dominated;
    bool (*visit)(void *data, uint32_t block);
    void *data;
} FrontierWalk;

static void FrontierWalk_begin(FrontierWalk *w, const Dominators *d, bool (*visit)(void *data, uint32_t block), void *data)
{
    *w = (FrontierWalk){ .d = d, .visit = visit, .data = data };
    Arena_begin(&w->scratch);
    w->set = newBitVector(&w->scratch, d->numNodes);
}

/// `into` gets each block that is new and that `visit` accepts. A block with an edge to itself lies in its own frontier.
static void FrontierWalk_frontierOf(FrontierWalk *w, uint32_t from, NodeList *into)
{
    const Dominators *d = w->d;
    w->dominated.size = 0;
    Vector_append(&w->scratch, &w->dominated, from);
    while (w->dominated.size) {
        uint32_t block = Vector_takeLast(&w->dominated);
        Neighbours successors = successorsOf(&d->graph, block);
        for (uint32_t i = 0; i < successors.size; i++) {
            uint32_t to = successors.list[i];
            if (Dominators_strictlyDominates(d, from, to) || !addNode(&w->set, to))
                continue;
            if (w->visit(w->data, to) && into)
                Vector_append(&w->scratch, into, to);
        }
        appendKids(&w->scratch, d, block, &w->dominated);
    }
}

typedef struct Collector { Arena *arena; NodeList *into; } Collector;

static bool collect(void *data, uint32_t block)
{
    Collector *c = data;
    Vector_append(c->arena, c->into, block);
    return true;
}

void Dominators_dominanceFrontierOf(Arena *arena, const Dominators *d, uint32_t node, NodeList *into)
{
    Collector collector = { arena, into };
    FrontierWalk walk;
    FrontierWalk_begin(&walk, d, collect, &collector);
    FrontierWalk_frontierOf(&walk, node, NULL);
    Arena_end(&walk.scratch);
}

void Dominators_prunedIteratedDominanceFrontier(const Dominators *d, const NodeList *from, bool (*visit)(void *data, uint32_t block), void *data)
{
    FrontierWalk walk;
    FrontierWalk_begin(&walk, d, visit, data);
    NodeList worklist = { 0 };
    for (uint32_t i = 0; i < from->size; i++)
        Vector_append(&walk.scratch, &worklist, from->data[i]);
    while (worklist.size) {
        uint32_t block = Vector_takeLast(&worklist);
        FrontierWalk_frontierOf(&walk, block, &worklist);
    }
    Arena_end(&walk.scratch);
}

void Dominators_iteratedDominanceFrontier(Arena *arena, const Dominators *d, const NodeList *from, NodeList *into)
{
    Collector collector = { arena, into };
    Dominators_prunedIteratedDominanceFrontier(d, from, collect, &collector);
}

void Dominators_blocksInDominatorTreePreOrder(Arena *arena, const Dominators *d, DominatorTreeChildOrder childOrder, GraphVisitList *into)
{
    Arena scratch;
    Arena_begin(&scratch);
    const uint32_t *kids = d->idomKids;
    switch (childOrder) {
    case DominatorTreeChildOrder_Any:
        break;
    case DominatorTreeChildOrder_ReversePostOrder: {
        NodeList postOrder = { 0 };
        CFG_blocksInPostOrder(&scratch, &d->graph, &postOrder);
        uint32_t *ordered = newArray(&scratch, d->numNodes, sizeof *ordered);
        uint32_t *numOrdered = newArray(&scratch, d->numNodes, sizeof *numOrdered);
        for (uint32_t i = postOrder.size; i--;) {
            uint32_t block = postOrder.data[i], parent = d->data[block].idomParent;
            if (parent != NoNode)
                ordered[d->data[parent].firstKid + numOrdered[parent]++] = block;
        }
        kids = ordered;
        break;
    }
    }
    GraphVisitList worklist = { 0 };
    Vector_append(&scratch, &worklist, { 0, GraphVisitOrder_Pre });
    while (worklist.size) {
        GraphNodeWithOrder item = Vector_takeLast(&worklist);
        Vector_append(arena, into, item);
        if (item.order == GraphVisitOrder_Post)
            continue;
        Vector_append(&scratch, &worklist, { item.node, GraphVisitOrder_Post });
        for (uint32_t i = d->data[item.node].numKids; i--;)
            Vector_append(&scratch, &worklist, { kids[d->data[item.node].firstKid + i], GraphVisitOrder_Pre });
    }
    Arena_end(&scratch);
}
