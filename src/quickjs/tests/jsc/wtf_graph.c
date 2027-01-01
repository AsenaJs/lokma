/// Dominators, loops, orders and rooted graphs of jsc/wtf/graph (the graph algorithms) against slow versions that are written down from the definitions: a block dominates another if the root
/// does not reach that one without it; a loop is all that reaches its end without its header.
#include "wtf_graph_random.h"

uint64_t seed;
static uint64_t state;

void seedWith(uint64_t s)
{
    seed = s;
    state = s * 0x9e3779b97f4a7c15u + 1;
}

uint32_t below(uint32_t n)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 20) % n;
}

static uint32_t numNodes(const void *graph) { return ((const TestGraph *)graph)->numNodes; }
static bool isThere(const void *graph, uint32_t node) { return ((const TestGraph *)graph)->isThere[node]; }
static uint32_t successors(const void *graph, uint32_t node, const uint32_t **list)
{
    const NodeList *l = &((const TestGraph *)graph)->successors[node];
    *list = l->data;
    return l->size;
}
static uint32_t predecessors(const void *graph, uint32_t node, const uint32_t **list)
{
    const NodeList *l = &((const TestGraph *)graph)->predecessors[node];
    *list = l->data;
    return l->size;
}
CFG TestGraph_cfg(TestGraph *g) { return (CFG){ g, numNodes, isThere, successors, predecessors }; }

static bool contains(const uint32_t *list, uint32_t size, uint32_t node)
{
    for (uint32_t i = 0; i < size; i++) {
        if (list[i] == node)
            return true;
    }
    return false;
}

static TestGraph *newGraph(Arena *arena, uint32_t n, uint32_t numRoots)
{
    TestGraph *g = Arena_allocate(arena, sizeof *g);
    g->numNodes = n;
    g->numRoots = numRoots;
    g->isThere = Arena_allocate(arena, n);
    g->successors = Arena_allocate(arena, n * sizeof *g->successors);
    g->predecessors = Arena_allocate(arena, n * sizeof *g->predecessors);
    return g;
}

static void addEdge(Arena *arena, TestGraph *g, uint32_t from, uint32_t to)
{
    if (to >= g->numNodes || to < g->numRoots || !g->isThere[from] || !g->isThere[to])
        return;
    Vector_append(arena, &g->successors[from], to);
    if (!contains(g->predecessors[to].data, g->predecessors[to].size, from))
        Vector_append(arena, &g->predecessors[to], from);
}

TestGraph *TestGraph_random(Arena *arena, uint32_t n, uint32_t numRoots)
{
    TestGraph *g = newGraph(arena, n, numRoots);
    uint32_t missing = 4 + below(30), most = 1 + below(4);
    for (uint32_t i = 0; i < n; i++)
        g->isThere[i] = i < numRoots || below(missing);
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t j = below(most + 1); j--;)
            addEdge(arena, g, i, below(n));
    }
    return g;
}

TestGraph *TestGraph_program(Arena *arena, uint32_t n)
{
    TestGraph *g = newGraph(arena, n, 1);
    uint32_t missing = 10 + below(30), backwards = 3 + below(12), ends = 5 + below(30);
    for (uint32_t i = 0; i < n; i++)
        g->isThere[i] = !i || below(missing);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t next = i + 1;
        while (next < n && !g->isThere[next])
            next++;
        if (!below(ends) && next < n && (g->predecessors[next].size || (n < 100 && !below(200))))
            continue;
        addEdge(arena, g, i, next);
        if (!below(3))
            addEdge(arena, g, i, i + 2 + below(6));
        if (!below(backwards))
            addEdge(arena, g, i, i - below(i < 12 ? i + 1 : 12));
    }
    return g;
}

void slowReach(const CFG *g, uint32_t from, uint32_t without, bool *reached)
{
    uint32_t n = g->numNodes(g->graph), size = 0;
    uint32_t *stack = malloc(n * sizeof *stack);
    memset(reached, 0, n);
    if (from != without) {
        reached[from] = true;
        stack[size++] = from;
    }
    while (size) {
        const uint32_t *list;
        uint32_t node = stack[--size];
        for (uint32_t i = g->successors(g->graph, node, &list); i--;) {
            if (list[i] == without || reached[list[i]])
                continue;
            reached[list[i]] = true;
            stack[size++] = list[i];
        }
    }
    free(stack);
}

bool *slowDominators(const CFG *g)
{
    uint32_t n = g->numNodes(g->graph);
    bool *result = calloc(n, n), *all = malloc(n), *reached = malloc(n);
    slowReach(g, 0, NoNode, all);
    for (uint32_t from = 0; from < n; from++) {
        slowReach(g, 0, from, reached);
        for (uint32_t to = 0; to < n; to++)
            result[from * n + to] = from == to || (all[to] && !reached[to]);
    }
    free(all);
    free(reached);
    return result;
}

typedef struct Recursion { const CFG *g; bool *seen; uint32_t *pre, *post, numPre, numPost, *in, *out, clock; } Recursion;

static void visit(Recursion *r, uint32_t node, bool lastFirst)
{
    const uint32_t *list;
    uint32_t size = r->g->successors(r->g->graph, node, &list);
    r->seen[node] = true;
    r->pre[r->numPre++] = node;
    r->in[node] = r->clock++;
    for (uint32_t i = 0; i < size; i++) {
        uint32_t next = list[lastFirst ? size - 1 - i : i];
        if (!r->seen[next])
            visit(r, next, lastFirst);
    }
    r->post[r->numPost++] = node;
    r->out[node] = r->clock++;
}

static Recursion newRecursion(const CFG *g)
{
    uint32_t n = g->numNodes(g->graph);
    return (Recursion){ g, calloc(n, 1), calloc(n, 4), calloc(n, 4), 0, 0, calloc(n, 4), calloc(n, 4), 0 };
}

static void endRecursion(Recursion *r)
{
    free(r->seen);
    free(r->pre);
    free(r->post);
    free(r->in);
    free(r->out);
}

static void orders(const CFG *g)
{
    Arena arena;
    Arena_begin(&arena);
    Recursion r = newRecursion(g);
    visit(&r, 0, true);
    NodeList pre = { 0 }, post = { 0 };
    CFG_blocksInPreOrder(&arena, g, &pre);
    CFG_blocksInPostOrder(&arena, g, &post);
    check(pre.size == r.numPre && !memcmp(pre.data, r.pre, pre.size * 4));
    check(post.size == r.numPost && !memcmp(post.data, r.post, post.size * 4));
    endRecursion(&r);
    Arena_end(&arena);
}

static void ordersFrom(const CFG *g, const NodeList *roots)
{
    Arena arena;
    Arena_begin(&arena);
    Recursion r = newRecursion(g);
    for (uint32_t i = roots->size; i--;) {
        if (!r.seen[roots->data[i]])
            visit(&r, roots->data[i], true);
    }
    NodeList pre = { 0 }, post = { 0 };
    CFG_blocksInPreOrderFrom(&arena, g, roots, &pre);
    CFG_blocksInPostOrderFrom(&arena, g, roots, &post);
    check(pre.size == r.numPre && !memcmp(pre.data, r.pre, pre.size * 4));
    check(post.size == r.numPost && !memcmp(post.data, r.post, post.size * 4));
    endRecursion(&r);
    Arena_end(&arena);
}

static void sameSetAt(int line, const NodeList *list, const bool *expected, uint32_t n)
{
    uint32_t size = 0;
    for (uint32_t i = 0; i < n; i++)
        size += expected[i];
    if (list->size != size)
        fprintf(stderr, "from line %d: %u and not %u\n", line, list->size, size);
    check(list->size == size);
    for (uint32_t i = 0; i < list->size; i++)
        check(expected[list->data[i]] && !contains(list->data + i + 1, list->size - i - 1, list->data[i]));
}

#define sameSet(...) sameSetAt(__LINE__, __VA_ARGS__)

static void slowFrontier(const CFG *g, const bool *dominates, uint32_t from, bool *into)
{
    uint32_t n = g->numNodes(g->graph);
    for (uint32_t p = 0; p < n; p++) {
        const uint32_t *list;
        if (!dominates[from * n + p])
            continue;
        for (uint32_t i = g->successors(g->graph, p, &list); i--;) {
            if (from == list[i] || !dominates[from * n + list[i]])
                into[list[i]] = true;
        }
    }
}

typedef struct Pruning { uint32_t modulus, asked; bool *seen; } Pruning;
static bool prune(void *data, uint32_t block)
{
    Pruning *p = data;
    check(!p->seen[block]);
    p->seen[block] = true;
    p->asked++;
    return block % p->modulus;
}

static void frontiers(const CFG *g, const Dominators *d, const bool *dominates)
{
    uint32_t n = g->numNodes(g->graph);
    Arena arena;
    Arena_begin(&arena);
    bool *expected = malloc(n);
    for (uint32_t from = 0; from < n; from++) {
        if (!g->isThere(g->graph, from))
            continue;
        NodeList frontier = { 0 };
        Dominators_dominanceFrontierOf(&arena, d, from, &frontier);
        memset(expected, 0, n);
        slowFrontier(g, dominates, from, expected);
        sameSet(&frontier, expected, n);
    }
    NodeList from = { 0 };
    for (uint32_t i = below(4); i--;) {
        uint32_t node = below(n);
        if (g->isThere(g->graph, node))
            Vector_append(&arena, &from, node);
    }
    Pruning pruning = { 1 + below(4), 0, calloc(n, 1) };
    for (uint32_t pruned = 0; pruned < 2; pruned++) {
        memset(expected, 0, n);
        for (uint32_t i = 0; i < from.size; i++)
            slowFrontier(g, dominates, from.data[i], expected);
        for (bool changed = true; changed;) {
            uint32_t before = 0, after = 0;
            for (uint32_t i = 0; i < n; i++)
                before += expected[i];
            for (uint32_t i = 0; i < n; i++) {
                if (expected[i] && (!pruned || i % pruning.modulus))
                    slowFrontier(g, dominates, i, expected);
            }
            for (uint32_t i = 0; i < n; i++)
                after += expected[i];
            changed = before != after;
        }
        if (pruned) {
            Dominators_prunedIteratedDominanceFrontier(d, &from, prune, &pruning);
            check(!memcmp(pruning.seen, expected, n));
        } else {
            NodeList iterated = { 0 };
            Dominators_iteratedDominanceFrontier(&arena, d, &from, &iterated);
            sameSet(&iterated, expected, n);
        }
    }
    free(pruning.seen);
    free(expected);
    Arena_end(&arena);
}

static void tree(const CFG *g, const Dominators *d, const bool *dominates, const bool *reachable)
{
    uint32_t n = g->numNodes(g->graph);
    Arena arena;
    Arena_begin(&arena);
    for (uint32_t node = 0; node < n; node++) {
        uint32_t numDominators = 0, idom = Dominators_idom(d, node), numKids;
        for (uint32_t from = 0; from < n; from++)
            numDominators += from != node && dominates[from * n + node];
        check((idom == NoNode) == !numDominators);
        if (idom != NoNode) {
            check(idom != node && dominates[idom * n + node]);
            for (uint32_t from = 0; from < n; from++)
                check(from == node || !dominates[from * n + node] || dominates[from * n + idom]);
        }
        const uint32_t *kids = Dominators_idomKids(d, node, &numKids);
        for (uint32_t i = 0; i < numKids; i++)
            check(Dominators_idom(d, kids[i]) == node && (!i || kids[i - 1] > kids[i]));
        NodeList dominated = { 0 }, strictly = { 0 };
        Dominators_blocksDominatedBy(&arena, d, node, &dominated);
        sameSet(&dominated, dominates + node * n, n);
        check(dominated.data[0] == node);
        Dominators_blocksStrictlyDominatedBy(&arena, d, node, &strictly);
        check(strictly.size == dominated.size - 1 && !contains(strictly.data, strictly.size, node));
        for (uint32_t i = 0; i < strictly.size; i++)
            check(dominates[node * n + strictly.data[i]]);
    }

    Recursion r = newRecursion(g);
    visit(&r, 0, true);
    for (uint32_t order = 0; order < 2; order++) {
        GraphVisitList visits = { 0 };
        Dominators_blocksInDominatorTreePreOrder(&arena, d, (DominatorTreeChildOrder)order, &visits);
        uint32_t *enter = calloc(n, 4), *leave = calloc(n, 4);
        for (uint32_t i = 0; i < visits.size; i++) {
            uint32_t *place = visits.data[i].order == GraphVisitOrder_Pre ? enter : leave;
            check(!place[visits.data[i].node]);
            place[visits.data[i].node] = i + 1;
        }
        for (uint32_t a = 0; a < n; a++) {
            check(!enter[a] == !reachable[a] && !leave[a] == !reachable[a] && enter[a] <= leave[a]);
            for (uint32_t b = 0; b < n; b++) {
                if (a == b || !reachable[a] || !reachable[b])
                    continue;
                check(dominates[a * n + b] == (enter[a] < enter[b] && leave[b] < leave[a]));
            }
            const uint32_t *list;
            for (uint32_t i = reachable[a] && order ? g->successors(g->graph, a, &list) : 0; i--;)
                check(r.out[a] <= r.out[list[i]] || enter[a] < enter[list[i]]);
        }
        free(enter);
        free(leave);
    }
    endRecursion(&r);
    Arena_end(&arena);
}

static uint64_t loopsSeen, deepest;

static void loops(const CFG *g, const Dominators *d, const bool *dominates)
{
    uint32_t n = g->numNodes(g->graph), numLoops = 0;
    Arena arena;
    Arena_begin(&arena);
    NaturalLoops copy = *NaturalLoops_new(&arena, g, d);
    NaturalLoops *l = &copy;
    bool *bodies = calloc(n, n), *reached = malloc(n);
    uint32_t *sizes = calloc(n, 4);
    for (uint32_t header = 0; header < n; header++) {
        const uint32_t *list;
        uint32_t size = g->isThere(g->graph, header) ? g->predecessors(g->graph, header, &list) : 0;
        bool isHeader = false;
        for (uint32_t i = 0; i < size; i++)
            isHeader |= dominates[header * n + list[i]];
        if (!isHeader)
            continue;
        numLoops++;
        for (uint32_t node = 0; node < n; node++) {
            if (node != header)
                slowReach(g, node, header, reached);
            for (uint32_t i = 0; i < size; i++)
                bodies[header * n + node] |= node == header || (dominates[header * n + list[i]] && reached[list[i]]);
            sizes[header] += bodies[header * n + node];
        }
    }
    check(l->loops.size == numLoops);
    loopsSeen += numLoops;
    for (uint32_t i = 0; i < numLoops; i++) {
        const NaturalLoop *loop = &l->loops.data[i];
        check(loop->index == i && sizes[loop->header] && NaturalLoops_headerOf(l, loop->header) == loop);
        sameSet(&loop->body, bodies + loop->header * n, n);
        bool hasInner = false;
        for (uint32_t header = 0; header < n; header++)
            hasInner |= header != loop->header && sizes[header] && bodies[loop->header * n + header];
        check(NaturalLoop_isInnerMostLoop(loop) == !hasInner);
        check((NaturalLoops_innerMostOuterLoop(l, loop) == NULL) == NaturalLoop_isOuterMostLoop(loop));
    }
    for (uint32_t node = 0; node < n; node++) {
        uint32_t depth = 0, smallest = NoNode;
        for (uint32_t header = 0; header < n; header++) {
            if (!bodies[header * n + node])
                continue;
            depth++;
            if (smallest == NoNode || sizes[header] < sizes[smallest])
                smallest = header;
        }
        check(NaturalLoops_loopDepth(l, node) == depth);
        if (depth > deepest)
            deepest = depth;
        const NaturalLoop *inner = NaturalLoops_innerMostLoopOf(l, node);
        check(inner ? inner->header == smallest : smallest == NoNode);
        check(!NaturalLoops_headerOf(l, node) == !sizes[node]);
        for (uint32_t i = 0; i < numLoops; i++) {
            check(NaturalLoops_belongsTo(l, node, &l->loops.data[i]) == bodies[l->loops.data[i].header * n + node]);
            check(NaturalLoop_contains(&l->loops.data[i], node) == bodies[l->loops.data[i].header * n + node]);
        }
    }
    free(bodies);
    free(reached);
    free(sizes);
    Arena_end(&arena);
}

/// No loops over a backwards graph: two branches of one block to the same successor are a predecessor there that stands twice.
static void all(const CFG *given, bool withLoops)
{
    uint32_t n = given->numNodes(given->graph);
    Arena arena;
    Arena_begin(&arena);
    CFG gone = *given;
    Dominators *d = Dominators_new(&arena, &gone);
    memset(&gone, 0, sizeof gone);
    bool *dominates = slowDominators(given), *reachable = malloc(n);
    slowReach(given, 0, NoNode, reachable);
    for (uint32_t from = 0; from < n; from++) {
        for (uint32_t to = 0; to < n; to++) {
            check(Dominators_dominates(d, from, to) == dominates[from * n + to]);
            check(Dominators_strictlyDominates(d, from, to) == (from != to && dominates[from * n + to]));
        }
    }
    tree(given, d, dominates, reachable);
    frontiers(given, d, dominates);
    if (withLoops)
        loops(given, d, dominates);
    orders(given);
    free(dominates);
    free(reachable);
    Arena_end(&arena);
}

static void sameEdges(const CFG *g)
{
    uint32_t n = g->numNodes(g->graph);
    const uint32_t *list, *back;
    check(!g->predecessors(g->graph, 0, &list));
    for (uint32_t from = 0; from < n; from++) {
        for (uint32_t i = g->successors(g->graph, from, &list); i--;) {
            uint32_t size = g->predecessors(g->graph, list[i], &back);
            check(g->isThere(g->graph, list[i]) && contains(back, size, from));
        }
        for (uint32_t i = g->predecessors(g->graph, from, &list); i--;) {
            uint32_t size = g->successors(g->graph, list[i], &back);
            check(g->isThere(g->graph, list[i]) && contains(back, size, from));
        }
    }
}

static void backwards(TestGraph *t)
{
    Arena arena;
    Arena_begin(&arena);
    CFG g = TestGraph_cfg(t), b = BackwardsGraph_new(&arena, &g);
    uint32_t n = t->numNodes;
    check(b.numNodes(b.graph) == n + 1 && b.isThere(b.graph, 0));
    sameEdges(&b);
    Recursion r = newRecursion(&g);
    visit(&r, 0, false);
    bool *expected = calloc(n, 1), *saw = calloc(n, 1), *reached = malloc(n), *known = malloc(n * n);
    for (uint32_t i = 0; i < n; i++)
        slowReach(&g, i, NoNode, known + i * n);
    for (uint32_t phase = 0; phase < 3; phase++) {
        for (uint32_t i = 0; i < n; i++) {
            uint32_t node = phase == 2 ? n - 1 - i : i;
            bool add = false;
            if (!t->isThere[node])
                continue;
            for (uint32_t j = 0; !phase && j < t->successors[node].size; j++) {
                uint32_t to = t->successors[node].data[j];
                add |= r.seen[node] && r.in[to] <= r.in[node] && r.out[to] >= r.out[node];
            }
            if (phase == 1)
                add = !t->successors[node].size;
            if (phase == 2)
                add = !saw[node];
            if (!add)
                continue;
            expected[node] = true;
            for (uint32_t from = 0; from < n; from++)
                saw[from] |= known[from * n + node];
        }
    }
    const uint32_t *list;
    NodeList first = { 0 };
    for (uint32_t size = b.successors(b.graph, 0, &list), i = 0; i < size; i++)
        Vector_append(&arena, &first, SingleRootGraph_block(list[i]));
    sameSet(&first, expected, n);
    slowReach(&b, 0, NoNode, reached = realloc(reached, n + 1));
    for (uint32_t i = 0; i < n; i++) {
        check(b.isThere(b.graph, i + 1) == t->isThere[i] && reached[i + 1] == t->isThere[i]);
        uint32_t size = b.successors(b.graph, i + 1, &list);
        check(size == t->predecessors[i].size);
        for (uint32_t j = 0; j < size; j++)
            check(list[j] == t->predecessors[i].data[j] + 1);
    }
    endRecursion(&r);
    free(expected);
    free(saw);
    free(reached);
    free(known);
    all(&b, false);
    Arena_end(&arena);
}

static void severalRoots(uint32_t n)
{
    Arena arena;
    Arena_begin(&arena);
    TestGraph *t = TestGraph_random(&arena, n, 1 + below(n < 5 ? n : 5));
    CFG g = TestGraph_cfg(t);
    NodeList roots = { 0 };
    for (uint32_t i = 0; i < t->numRoots; i++)
        Vector_append(&arena, &roots, i);
    ordersFrom(&g, &roots);
    CFG s = SingleRootGraph_new(&arena, &g, &roots);
    const uint32_t *entries;
    check(s.successors(s.graph, 0, &entries) == roots.size);
    for (uint32_t i = 0; i < roots.size; i++)
        check(contains(entries, roots.size, SingleRootGraph_node(roots.data[i])));
    sameEdges(&s);
    all(&s, true);
    Arena_end(&arena);
}

static void large(uint32_t n)
{
    Arena arena;
    Arena_begin(&arena);
    TestGraph *t = TestGraph_program(&arena, n);
    CFG g = TestGraph_cfg(t);
    Dominators *d = Dominators_new(&arena, &g);
    bool *reachable = malloc(n), *reached = malloc(n);
    slowReach(&g, 0, NoNode, reachable);
    uint32_t numReachable = 0;
    for (uint32_t i = 0; i < n; i++)
        numReachable += reachable[i];
    check(numReachable > n / 2);
    for (uint32_t i = 0; i < 300; i++) {
        uint32_t from = below(n);
        slowReach(&g, 0, from, reached);
        for (uint32_t to = 0; to < n; to++)
            check(Dominators_dominates(d, from, to) == (from == to || (reachable[to] && !reached[to])));
    }
    free(reachable);
    free(reached);
    Arena_end(&arena);
}

static double nanoseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static void measure(void)
{
    static const uint32_t sizes[] = { 10, 100, 1000, 10000, 40000 };
    for (uint32_t i = 0; i < 5; i++) {
        double best[3] = { 1e30, 1e30, 1e30 };
        uint32_t n = sizes[i];
        size_t bytes = 0;
        for (uint32_t round = 0; round < 30; round++) {
            seedWith(round / 10 + 1);
            Arena arena, own;
            Arena_begin(&arena);
            Arena_begin(&own);
            TestGraph *t = TestGraph_program(&arena, n);
            CFG g = TestGraph_cfg(t);
            uint32_t repeat = 1 + 20000 / n;
            double times[4];
            times[0] = nanoseconds();
            Dominators *d = NULL;
            for (uint32_t j = 0; j < repeat; j++)
                d = Dominators_new(&own, &g);
            times[1] = nanoseconds();
            for (uint32_t j = 0; j < repeat; j++)
                NaturalLoops_new(&own, &g, d);
            times[2] = nanoseconds();
            for (uint32_t j = 0; j < repeat; j++)
                BackwardsGraph_new(&own, &g);
            times[3] = nanoseconds();
            for (uint32_t j = 0; j < 3; j++) {
                double each = (times[j + 1] - times[j]) / repeat / n;
                if (each < best[j])
                    best[j] = each;
            }
            bytes = own.bytes / repeat;
            Arena_end(&own);
            Arena_end(&arena);
        }
        printf("%6u blocks: dominators %5.1f ns a block, loops %7.1f, backwards graph %5.1f; %zu bytes a block for all three\n", n, best[0], best[1], best[2], bytes / n);
    }
    measureRest();
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "measure")) {
        measure();
        return 0;
    }
    Arena disconnected;
    Arena_begin(&disconnected);
    TestGraph *t = newGraph(&disconnected, 7, 1);
    memset(t->isThere, 1, 7);
    addEdge(&disconnected, t, 5, 6);
    backwards(t);
    for (uint32_t header = 1; header <= 3; header += 2) {
        addEdge(&disconnected, t, 0, header);
        addEdge(&disconnected, t, header, header + 1);
        addEdge(&disconnected, t, header + 1, header);
        addEdge(&disconnected, t, 6, header + 1);
    }
    CFG cfg = TestGraph_cfg(t);
    all(&cfg, true);
    Arena_end(&disconnected);
    uint64_t rounds = argc > 1 ? strtoull(argv[1], NULL, 10) : 4000;
    for (uint64_t s = 1; s <= rounds; s++) {
        seedWith(s);
        Arena arena;
        Arena_begin(&arena);
        uint32_t n = 1 + below(s % 8 ? 24 : 70);
        TestGraph *t = s % 2 ? TestGraph_random(&arena, n, 1) : TestGraph_program(&arena, n);
        CFG g = TestGraph_cfg(t);
        all(&g, true);
        backwards(t);
        severalRoots(n);
        Arena_end(&arena);
    }
    printf("graphs: %llu rounds, %llu loops, the deepest %llu\n", (unsigned long long)rounds, (unsigned long long)loopsSeen, (unsigned long long)deepest);
    seedWith(1);
    large(3000);
    large(20001);
    printf("large graphs: ok\n");
    testLiveness(rounds);
    testRest(rounds);
    return 0;
}
