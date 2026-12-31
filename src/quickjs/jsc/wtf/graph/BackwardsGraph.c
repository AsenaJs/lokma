/// wtf/BackwardsGraph.h, SingleRootGraph.h and SpanningTree.h (two-clause BSD): graphs with an artificial root as node 0; node n + 1 is block n. The edges are copied when the graph
/// is made.
#include "GraphInternal.h"

typedef struct RootedGraph { uint32_t numNodes; bool *isThere; Neighbours *successors, *predecessors; } RootedGraph;

static uint32_t RootedGraph_numNodes(const void *graph) { return ((const RootedGraph *)graph)->numNodes; }
static bool RootedGraph_isThere(const void *graph, uint32_t node) { return ((const RootedGraph *)graph)->isThere[node]; }

static uint32_t RootedGraph_successors(const void *graph, uint32_t node, const uint32_t **list)
{
    Neighbours result = ((const RootedGraph *)graph)->successors[node];
    *list = result.list;
    return result.size;
}

static uint32_t RootedGraph_predecessors(const void *graph, uint32_t node, const uint32_t **list)
{
    Neighbours result = ((const RootedGraph *)graph)->predecessors[node];
    *list = result.list;
    return result.size;
}

/// `from` as nodes behind the root; with `rootFirst` the root stands in front of them.
static Neighbours copyList(Arena *arena, Neighbours from, bool rootFirst)
{
    uint32_t size = from.size + rootFirst;
    if (!size)
        return (Neighbours){ 0 };
    uint32_t *list = newArray(arena, size, sizeof *list);
    for (uint32_t i = 0; i < from.size; i++)
        list[i + rootFirst] = SingleRootGraph_node(from.list[i]);
    return (Neighbours){ list, size };
}

static RootedGraph *RootedGraph_new(Arena *arena, const CFG *g, const NodeList *rootSuccessorList)
{
    RootedGraph *r = Arena_allocate(arena, sizeof *r);
    uint32_t numNodes = g->numNodes(g->graph);
    r->numNodes = numNodes + 1;
    r->isThere = newArray(arena, r->numNodes, sizeof *r->isThere);
    r->successors = newArray(arena, r->numNodes, sizeof *r->successors);
    r->predecessors = newArray(arena, r->numNodes, sizeof *r->predecessors);
    r->isThere[0] = true;
    for (uint32_t i = 0; i < numNodes; i++)
        r->isThere[i + 1] = g->isThere(g->graph, i);
    r->successors[0] = copyList(arena, (Neighbours){ rootSuccessorList->data, rootSuccessorList->size }, false);
    return r;
}

static CFG RootedGraph_cfg(RootedGraph *r)
{
    return (CFG){ r, RootedGraph_numNodes, RootedGraph_isThere, RootedGraph_successors, RootedGraph_predecessors };
}

/// Numbers from one count for the way in and the way out. What cannot be reached keeps two zeros.
typedef struct SpanningTreeData { uint32_t pre, post; } SpanningTreeData;

static SpanningTreeData *SpanningTree_new(Arena *arena, const CFG *g, uint32_t numNodes)
{
    SpanningTreeData *data = newArray(arena, numNodes, sizeof *data);
    BitVector seen = newBitVector(arena, numNodes);
    Vector(struct { uint32_t block, successorIndex; }) worklist = { 0 };
    uint32_t number = 1;
    addNode(&seen, 0);
    Vector_append(arena, &worklist, { 0, 0 });
    while (worklist.size) {
        __typeof__(*worklist.data) item = Vector_takeLast(&worklist);
        if (!item.successorIndex)
            data[item.block].pre = number++;
        Neighbours successors = successorsOf(g, item.block);
        if (item.successorIndex >= successors.size) {
            data[item.block].post = number++;
            continue;
        }
        Vector_append(arena, &worklist, { item.block, item.successorIndex + 1 });
        uint32_t successor = successors.list[item.successorIndex];
        if (addNode(&seen, successor))
            Vector_append(arena, &worklist, { successor, 0 });
    }
    return data;
}

static bool SpanningTree_isDescendent(const SpanningTreeData *data, uint32_t a, uint32_t b)
{
    return data[a].pre && data[b].pre && data[b].pre <= data[a].pre && data[b].post >= data[a].post;
}

typedef struct RootSuccessors { Arena *arena; const CFG *g; NodeList list, stack; BitVector set, saw; } RootSuccessors;

static void RootSuccessors_push(RootSuccessors *r, uint32_t node)
{
    if (addNode(&r->saw, node))
        Vector_append(r->arena, &r->stack, node);
}

static void RootSuccessors_add(RootSuccessors *r, uint32_t node)
{
    if (addNode(&r->set, node))
        Vector_append(r->arena, &r->list, node);
    RootSuccessors_push(r, node);
    while (r->stack.size) {
        Neighbours predecessors = predecessorsOf(r->g, Vector_takeLast(&r->stack));
        for (uint32_t i = 0; i < predecessors.size; i++)
            RootSuccessors_push(r, predecessors.list[i]);
    }
}

CFG BackwardsGraph_new(Arena *arena, const CFG *g)
{
    uint32_t numNodes = g->numNodes(g->graph);
    Arena scratch;
    Arena_begin(&scratch);
    RootSuccessors root = { .arena = &scratch, .g = g, .set = newBitVector(&scratch, numNodes), .saw = newBitVector(&scratch, numNodes) };

    const SpanningTreeData *spanningTree = SpanningTree_new(&scratch, g, numNodes);
    for (uint32_t node = 0; node < numNodes; node++) {
        if (!g->isThere(g->graph, node))
            continue;
        Neighbours successors = successorsOf(g, node);
        for (uint32_t i = 0; i < successors.size; i++) {
            if (SpanningTree_isDescendent(spanningTree, node, successors.list[i])) {
                RootSuccessors_add(&root, node);
                break;
            }
        }
    }
    for (uint32_t node = 0; node < numNodes; node++) {
        if (g->isThere(g->graph, node) && !successorsOf(g, node).size)
            RootSuccessors_add(&root, node);
    }
    for (uint32_t node = numNodes; node--;) {
        if (g->isThere(g->graph, node) && !BitVector_get(&root.saw, node))
            RootSuccessors_add(&root, node);
    }

    RootedGraph *r = RootedGraph_new(arena, g, &root.list);
    for (uint32_t node = 0; node < numNodes; node++) {
        if (!r->isThere[node + 1])
            continue;
        r->successors[node + 1] = copyList(arena, predecessorsOf(g, node), false);
        r->predecessors[node + 1] = copyList(arena, successorsOf(g, node), BitVector_get(&root.set, node));
    }
    Arena_end(&scratch);
    return RootedGraph_cfg(r);
}

CFG SingleRootGraph_new(Arena *arena, const CFG *g, const NodeList *roots)
{
    RELEASE_ASSERT(roots->size);
    RootedGraph *r = RootedGraph_new(arena, g, roots);
    for (uint32_t node = 0; node < r->numNodes - 1; node++) {
        if (!r->isThere[node + 1])
            continue;
        r->successors[node + 1] = copyList(arena, successorsOf(g, node), false);
        r->predecessors[node + 1] = copyList(arena, predecessorsOf(g, node), false);
    }
    for (uint32_t i = 0; i < roots->size; i++) {
        RELEASE_ASSERT(!r->predecessors[SingleRootGraph_node(roots->data[i])].size);
        r->predecessors[SingleRootGraph_node(roots->data[i])] = copyList(arena, (Neighbours){ 0 }, true);
    }
    return RootedGraph_cfg(r);
}
