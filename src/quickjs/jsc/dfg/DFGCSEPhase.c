/// After dfg/DFGCSEPhase.cpp of JavaScriptCore (two-clause BSD): two nodes that do the same become one. LocalCSE works within one block, in CPS, and has three stores for blocks of
/// different sizes; GlobalCSE works over the whole graph, in SSA. Both know of a node only what DFG_clobberize() says.
#include "DFGEffects.h"
#include "dfg_phases.h"
#include "options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Noreturn void stopAt(const DFGNode *node, const char *what)
{
    fprintf(stderr, "DFGCSEPhase: D@%u %s: %s\n", node->index, DFG_nodeNames[node->op], what);
    abort();
}

static bool LazyNode_isSet(DFGLazyNode n) { return n.node || n.constant; }

/// LazyNode::ensureIsNode.
static DFGNode *ensureIsNode(DFGLazyNode *n, DFGInsertionSet *s, DFGBasicBlock *block, uint32_t index)
{
    if (!n->node)
        n->node = DFGInsertionSet_insertFrozenConstant(s, index, block->nodes.data[index]->origin, n->constant, n->constantOp);
    return n->node;
}

/// PureMultiMap: from a value to all nodes that compute it. LocalCSE uses the first alone.
typedef struct PureEntry { DFGPureValue key; Vector(DFGNode *) nodes; struct PureEntry *next; } PureEntry;
typedef struct PureMap { HashMap table; } PureMap;

static PureEntry *PureMap_add(Arena *a, PureMap *m, const DFGPureValue *key, bool *isNew)
{
    uint64_t hash = DFGPureValue_hash(key) >> 2;
    uint64_t *slot = HashMap_add(a, &m->table, hash, 0, isNew);
    for (PureEntry *e = (PureEntry *)(uintptr_t)*slot; e; e = e->next) {
        if (DFGPureValue_equal(&e->key, key)) {
            *isNew = false;
            return e;
        }
    }
    PureEntry *e = Arena_allocate(a, sizeof *e);
    *e = (PureEntry){ .key = *key, .next = (PureEntry *)(uintptr_t)*slot };
    *slot = (uint64_t)(uintptr_t)e;
    *isNew = true;
    return e;
}

/// ImpureMap: what lies at which place in memory. Places on the stack lie apart from the others, because a write to one of them hits only that one.
typedef struct ImpureSlot { DFGHeapLocation key; DFGLazyNode value; struct ImpureSlot *next; } ImpureSlot;
typedef struct ImpureTable { HashMap table; } ImpureTable;
typedef struct ImpureMap { HashMap stack; ImpureTable fallbackStack, heap; } ImpureMap;

static ImpureSlot *ImpureTable_find(const ImpureTable *t, const DFGHeapLocation *at)
{
    uint64_t *slot = HashMap_find(&t->table, DFGHeapLocation_hash(at) >> 2);
    for (ImpureSlot *e = slot ? (ImpureSlot *)(uintptr_t)*slot : NULL; e; e = e->next) {
        if (DFGHeapLocation_equal(&e->key, at))
            return e;
    }
    return NULL;
}

static ImpureSlot *newSlot(Arena *a, const DFGHeapLocation *at, DFGLazyNode value, ImpureSlot *next)
{
    ImpureSlot *e = Arena_allocate(a, sizeof *e);
    *e = (ImpureSlot){ *at, value, next };
    return e;
}

/// What was there already, or NULL and the new one is in.
static ImpureSlot *ImpureTable_add(Arena *a, ImpureTable *t, const DFGHeapLocation *at, DFGLazyNode value)
{
    ImpureSlot *found = ImpureTable_find(t, at);
    if (found)
        return found;
    bool isNew;
    uint64_t *slot = HashMap_add(a, &t->table, DFGHeapLocation_hash(at) >> 2, 0, &isNew);
    *slot = (uint64_t)(uintptr_t)newSlot(a, at, value, (ImpureSlot *)(uintptr_t)*slot);
    return NULL;
}

static void HashMap_clear(HashMap *m)
{
    while (m->size)
        HashMap_remove(m, m->entries[m->size - 1].key);
}

static void ImpureTable_clobber(ImpureTable *t, DFGAbstractHeap heap)
{
    for (uint32_t i = t->table.size; i--;) {
        ImpureSlot *first = (ImpureSlot *)(uintptr_t)t->table.entries[i].value, **link = &first;
        while (*link) {
            if (DFGAbstractHeap_overlaps(heap, (*link)->key.heap))
                *link = (*link)->next;
            else
                link = &(*link)->next;
        }
        if (first)
            t->table.entries[i].value = (uint64_t)(uintptr_t)first;
        else
            HashMap_remove(&t->table, t->table.entries[i].key);
    }
}

static bool isOnStack(const DFGHeapLocation *at) { return at->heap.kind == AbstractHeap_Stack; }
static uint64_t stackKey(DFGAbstractHeap h) { return (uint64_t)h.payload; }

static ImpureSlot *ImpureMap_add(Arena *a, ImpureMap *m, const DFGHeapLocation *at, DFGLazyNode value)
{
    if (!isOnStack(at))
        return ImpureTable_add(a, &m->heap, at, value);
    if (at->heap.isTop)
        return ImpureTable_add(a, &m->fallbackStack, at, value);
    bool isNew;
    uint64_t *slot = HashMap_add(a, &m->stack, stackKey(at->heap), 0, &isNew);
    if (isNew) {
        *slot = (uint64_t)(uintptr_t)newSlot(a, at, value, NULL);
        return NULL;
    }
    ImpureSlot *there = (ImpureSlot *)(uintptr_t)*slot;
    return DFGHeapLocation_equal(&there->key, at) ? there : ImpureTable_add(a, &m->fallbackStack, at, value);
}

static DFGLazyNode ImpureMap_get(const ImpureMap *m, const DFGHeapLocation *at)
{
    const ImpureSlot *found = NULL;
    if (isOnStack(at)) {
        uint64_t *slot = HashMap_find(&m->stack, stackKey(at->heap));
        if (slot && DFGHeapLocation_equal(&((ImpureSlot *)(uintptr_t)*slot)->key, at))
            found = (ImpureSlot *)(uintptr_t)*slot;
    }
    if (!found)
        found = ImpureTable_find(isOnStack(at) ? &m->fallbackStack : &m->heap, at);
    return found ? found->value : (DFGLazyNode){ 0 };
}

static void ImpureMap_clear(ImpureMap *m)
{
    HashMap_clear(&m->stack);
    HashMap_clear(&m->fallbackStack.table);
    HashMap_clear(&m->heap.table);
}

/// `conservatively`: everything of the half goes at once, so that the time for a huge block does not grow with the square.
static void ImpureMap_clobber(ImpureMap *m, DFGAbstractHeap heap, bool conservatively)
{
    if (heap.kind == AbstractHeap_SideState)
        return;
    if (heap.kind == AbstractHeap_World) {
        ImpureMap_clear(m);
        return;
    }
    ImpureTable *half = &m->heap;
    if (heap.kind == AbstractHeap_Stack) {
        HashMap_remove(&m->stack, stackKey(heap));
        half = &m->fallbackStack;
    }
    if (conservatively)
        HashMap_clear(&half->table);
    else
        ImpureTable_clobber(half, heap);
}

/// SmallMaps: two arrays that are searched from the end, for blocks of up to 100 nodes. LargeMaps and HugeMaps: tables; Huge drops a whole half at each write.
enum { SmallMaps_capacity = 100 };
typedef enum MapsKind { SmallMaps, LargeMaps, HugeMaps } MapsKind;

typedef struct BlockCSE {
    DFGGraph *graph;
    DFGNode *node;
    DFGBasicBlock *block;
    MapsKind kind;
    bool changed;
    uint32_t pureLength, impureLength;
    struct { DFGPureValue key; DFGNode *value; } smallPure[SmallMaps_capacity];
    struct { DFGHeapLocation key; DFGLazyNode value; } smallImpure[SmallMaps_capacity];
    PureMap pure;
    ImpureMap impure;
    DFGInsertionSet insertionSet;
} BlockCSE;

static void BlockCSE_clear(BlockCSE *c)
{
    c->pureLength = c->impureLength = 0;
    HashMap_clear(&c->pure.table);
    ImpureMap_clear(&c->impure);
}

static void BlockCSE_write(void *data, DFGAbstractHeap heap)
{
    BlockCSE *c = data;
    if (c->kind != SmallMaps) {
        ImpureMap_clobber(&c->impure, heap, c->kind == HugeMaps);
        return;
    }
    if (heap.kind == AbstractHeap_SideState)
        return;
    for (uint32_t i = 0; i < c->impureLength;) {
        if (DFGAbstractHeap_overlaps(heap, c->smallImpure[i].key.heap))
            c->smallImpure[i] = c->smallImpure[--c->impureLength];
        else
            i++;
    }
}

static DFGNode *BlockCSE_addPure(BlockCSE *c, const DFGPureValue *value)
{
    if (c->kind != SmallMaps) {
        bool isNew;
        PureEntry *e = PureMap_add(c->graph->arena, &c->pure, value, &isNew);
        if (!isNew)
            return e->nodes.data[0];
        Vector_append(c->graph->arena, &e->nodes, c->node);
        return NULL;
    }
    for (uint32_t i = c->pureLength; i--;) {
        if (DFGPureValue_equal(&c->smallPure[i].key, value))
            return c->smallPure[i].value;
    }
    if (c->pureLength == SmallMaps_capacity)
        stopAt(c->node, "the small map of values is full");
    c->smallPure[c->pureLength].key = *value;
    c->smallPure[c->pureLength++].value = c->node;
    return NULL;
}

static DFGLazyNode BlockCSE_findReplacement(const BlockCSE *c, const DFGHeapLocation *at)
{
    if (c->kind != SmallMaps)
        return ImpureMap_get(&c->impure, at);
    for (uint32_t i = c->impureLength; i--;) {
        if (DFGHeapLocation_equal(&c->smallImpure[i].key, at))
            return c->smallImpure[i].value;
    }
    return (DFGLazyNode){ 0 };
}

/// The small arrays take no place whose index is a constant without a node: one NewArrayBuffer can define any number of those.
static DFGLazyNode BlockCSE_addImpure(BlockCSE *c, const DFGHeapLocation *at, DFGLazyNode value)
{
    if (c->kind != SmallMaps) {
        const ImpureSlot *slot = ImpureMap_add(c->graph->arena, &c->impure, at, value);
        return slot ? slot->value : (DFGLazyNode){ 0 };
    }
    if (at->index.constant && !at->index.node)
        return (DFGLazyNode){ 0 };
    DFGLazyNode found = BlockCSE_findReplacement(c, at);
    if (LazyNode_isSet(found))
        return found;
    if (c->impureLength == SmallMaps_capacity)
        return (DFGLazyNode){ 0 };
    c->smallImpure[c->impureLength].key = *at;
    c->smallImpure[c->impureLength++].value = value;
    return (DFGLazyNode){ 0 };
}

static void BlockCSE_defPure(void *data, const DFGPureValue *value)
{
    BlockCSE *c = data;
    DFGNode *match = BlockCSE_addPure(c, value);
    if (!match)
        return;
    DFGNode_replaceWith(c->graph, c->node, match);
    c->changed = true;
}

/// A GetLocal that goes makes the graph LoadStore, and loses its child first: a Phantom for it would keep the variable alive for nobody.
static void BlockCSE_defLocation(void *data, const DFGHeapLocation *at, const DFGLazyNode *value)
{
    BlockCSE *c = data;
    DFGLazyNode match = BlockCSE_addImpure(c, at, *value);
    if (!LazyNode_isSet(match))
        return;
    if (c->node->op == DFG_GetLocal) {
        c->node->children.child[0] = DFG_NO_EDGE;
        DFGGraph_dethread(c->graph);
    }
    if (value->node != c->node)
        return;
    DFGNode *by = ensureIsNode(&match, &c->insertionSet, c->block, 0);
    by->owner = c->block;
    DFGNode_replaceWith(c->graph, c->node, by);
    c->changed = true;
}

/// A store to a place that is known to hold an element needs no question any more: PutByValDirectResolved. Only here: in SSA the question is a node of its own.
static bool storesToKnownPlace(const BlockCSE *c)
{
    const DFGNode *node = c->node;
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (!DFGArrayMode_isInBounds(mode))
        return false;
    DFGHeapLocation at = { .kind = DFG_IndexedPropertyJSLoc, .heap = { .isTop = true } };
    if (mode.type == Array_Int32)
        at.heap.kind = AbstractHeap_IndexedInt32Properties;
    else if (mode.type == Array_Contiguous)
        at.heap.kind = AbstractHeap_IndexedContiguousProperties;
    else if (mode.type == Array_Double) {
        at.heap.kind = AbstractHeap_IndexedDoubleProperties;
        at.kind = mode.speculation == Array_InBoundsSaneChain ? DFG_IndexedPropertyDoubleSaneChainLoc : DFG_IndexedPropertyDoubleLoc;
    } else if (mode.type >= Array_Int8Array && mode.type <= Array_Float64Array)
        at.heap.kind = AbstractHeap_TypedArrayProperties;
    else
        return false;
    at.base = DFGEdge_node(*DFGGraph_varArgChild(c->graph, node, 0));
    at.index = DFGLazyNode_make(DFGEdge_node(*DFGGraph_varArgChild(c->graph, node, 1)));
    return LazyNode_isSet(BlockCSE_findReplacement(c, &at));
}

static bool isIdentity(const DFGNode *node) { return node->op == DFG_Identity || node->op == DFG_IdentityWithProfile; }

static bool BlockCSE_run(BlockCSE *c, DFGBasicBlock *block, MapsKind kind)
{
    c->kind = kind;
    BlockCSE_clear(c);
    c->changed = false;
    c->block = block;
    const DFGClobberizeVisitor visitor = { .data = c, .write = BlockCSE_write, .defPure = BlockCSE_defPure, .defLocation = BlockCSE_defLocation };
    Vector_for(&block->nodes, i) {
        c->node = block->nodes.data[i];
        DFGGraph_performSubstitution(c->graph, c->node);
        if (isIdentity(c->node)) {
            DFGNode_replaceWith(c->graph, c->node, DFGEdge_node(c->node->children.child[0]));
            c->changed = true;
            continue;
        }
        if ((c->node->op == DFG_PutByVal || c->node->op == DFG_PutByValDirect) && storesToKnownPlace(c)) {
            c->node->op = DFG_PutByValDirectResolved;
            c->changed = true;
        }
        DFG_clobberize(c->graph, c->node, &visitor);
    }
    DFGInsertionSet_execute(&c->insertionSet, block);
    return c->changed;
}

bool DFG_performLocalCSE(DFGGraph *g)
{
    BlockCSE *c = Arena_allocate(g->arena, sizeof *c);
    memset(c, 0, sizeof *c);
    c->graph = c->insertionSet.graph = g;
    bool changed = false;
    DFGGraph_clearReplacements(g);
    for (uint32_t i = g->blocks.size; i--;) {
        DFGBasicBlock *block = g->blocks.data[i];
        if (block)
            changed |= BlockCSE_run(c, block, block->nodes.size <= SmallMaps_capacity ? SmallMaps : block->nodes.size <= Options.maxDFGNodesInBasicBlockForPreciseAnalysis ? LargeMaps : HugeMaps);
    }
    return changed;
}

typedef struct ImpureBlockData { DFGClobberSet writes; ImpureMap availableAtTail; bool didVisit; } ImpureBlockData;

typedef Vector(DFGBasicBlock *) BlockList;

typedef struct GlobalCSE {
    BlockList worklist, seenList;
    BitVector seen;
    DFGGraph *graph;
    PureMap pureValues;
    ImpureBlockData *impureDataMap;
    DFGBasicBlock *block;
    DFGNode *node;
    uint32_t nodeIndex;
    ImpureBlockData *impureData;
    DFGClobberSet writesSoFar;
    DFGInsertionSet insertionSet;
    bool changed;
} GlobalCSE;

static void addWrite(void *data, DFGAbstractHeap heap)
{
    GlobalCSE *c = data;
    DFGClobberSet_add(c->graph->arena, &c->impureData->writes, heap);
}

static void GlobalCSE_write(void *data, DFGAbstractHeap heap)
{
    GlobalCSE *c = data;
    ImpureMap_clobber(&c->impureData->availableAtTail, heap, false);
    DFGClobberSet_add(c->graph->arena, &c->writesSoFar, heap);
}

static bool dominates(const GlobalCSE *c, const DFGBasicBlock *a, const DFGBasicBlock *b) { return Dominators_dominates(c->graph->ssaDominators, a->index, b->index); }

/// The youngest of them in a block above ours, NULL if there is none.
static DFGNode *findDominating(const GlobalCSE *c, const PureEntry *e)
{
    for (uint32_t i = e->nodes.size; i--;) {
        if (dominates(c, e->nodes.data[i]->owner, c->block))
            return e->nodes.data[i];
    }
    return NULL;
}

static void GlobalCSE_defPure(void *data, const DFGPureValue *value)
{
    GlobalCSE *c = data;
    bool isNew;
    PureEntry *e = PureMap_add(c->graph->arena, &c->pureValues, value, &isNew);
    DFGNode *candidate = findDominating(c, e);
    if (candidate) {
        DFGNode_replaceWith(c->graph, c->node, candidate);
        c->changed = true;
        return;
    }
    Vector_append(c->graph->arena, &e->nodes, c->node);
}

static void addPredecessors(const GlobalCSE *c, BlockList *worklist, BitVector *seen, const DFGBasicBlock *block)
{
    for (uint32_t i = block->predecessors.size; i--;) {
        DFGBasicBlock *predecessor = block->predecessors.data[i];
        if (BitVector_get(seen, predecessor->index))
            continue;
        Vector_append(c->graph->arena, worklist, predecessor);
        BitVector_set(c->graph->arena, seen, predecessor->index);
    }
}

/// Backwards over the predecessors: a block that dominates ours and has the place at its end is the match, and the search does not go beyond it. A write to the place that is met on
/// any way ends the search, in front of the match or behind it: a block that is neither above the match nor between it and us cannot be met.
static DFGLazyNode GlobalCSE_findReplacement(GlobalCSE *c, const DFGHeapLocation *at)
{
    DFGLazyNode match = ImpureMap_get(&c->impureData->availableAtTail, at);
    if (LazyNode_isSet(match) || DFGClobberSet_overlaps(&c->writesSoFar, at->heap))
        return match;
    Vector_for(&c->worklist, i)
        BitVector_clear(&c->seen, c->worklist.data[i]->index);
    Vector_for(&c->seenList, i)
        BitVector_clear(&c->seen, c->seenList.data[i]->index);
    c->worklist.size = c->seenList.size = 0;
    addPredecessors(c, &c->worklist, &c->seen, c->block);
    while (c->worklist.size) {
        DFGBasicBlock *block = Vector_takeLast(&c->worklist);
        Vector_append(c->graph->arena, &c->seenList, block);
        const ImpureBlockData *data = &c->impureDataMap[block->index];
        if (block != c->block && dominates(c, block, c->block)) {
            if (!data->didVisit || LazyNode_isSet(match))
                stopAt(c->node, "a dominator that was not walked yet, or two matches");
            match = ImpureMap_get(&data->availableAtTail, at);
            if (LazyNode_isSet(match))
                continue;
        }
        if (DFGClobberSet_overlaps(&data->writes, at->heap))
            return (DFGLazyNode){ 0 };
        addPredecessors(c, &c->worklist, &c->seen, block);
    }
    if (!LazyNode_isSet(match))
        return match;
    Vector_for(&c->seenList, i)
        ImpureMap_add(c->graph->arena, &c->impureDataMap[c->seenList.data[i]->index].availableAtTail, at, match);
    ImpureMap_add(c->graph->arena, &c->impureData->availableAtTail, at, match);
    return match;
}

/// A match that is a constant without a node gets one here, which counts as a value from now on: a constant above us that says the same takes its place.
static void makeMatchANode(GlobalCSE *c, DFGLazyNode *match)
{
    DFGNode *constant = ensureIsNode(match, &c->insertionSet, c->block, c->nodeIndex);
    constant->owner = c->block;
    DFGPureValue value = { .op = constant->op, .children = constant->children, .info = (uintptr_t)DFGNode_constant(constant) };
    bool isNew;
    PureEntry *e = PureMap_add(c->graph->arena, &c->pureValues, &value, &isNew);
    DFGNode *candidate = findDominating(c, e);
    if (candidate) {
        DFGNode_replaceWith(c->graph, constant, candidate);
        *match = DFGLazyNode_make(candidate);
        return;
    }
    Vector_append(c->graph->arena, &e->nodes, constant);
}

static void GlobalCSE_defLocation(void *data, const DFGHeapLocation *at, const DFGLazyNode *value)
{
    GlobalCSE *c = data;
    DFGLazyNode match = GlobalCSE_findReplacement(c, at);
    if (!LazyNode_isSet(match)) {
        ImpureMap_add(c->graph->arena, &c->impureData->availableAtTail, at, *value);
        return;
    }
    if (value->node != c->node)
        return;
    if (!match.node)
        makeMatchANode(c, &match);
    DFGNode_replaceWith(c->graph, c->node, match.node);
    c->changed = true;
}

bool DFG_performGlobalCSE(DFGGraph *g)
{
    GlobalCSE c = { .graph = g, .insertionSet = { .graph = g } };
    DFGGraph_initializeNodeOwners(g);
    DFGGraph_ensureSSADominators(g);
    NodeList preOrder = { 0 };
    DFGGraph_blocksInPreOrder(g, &preOrder);
    size_t bytes = (g->blocks.size ? g->blocks.size : 1) * sizeof *c.impureDataMap;
    c.impureDataMap = Arena_allocate(g->arena, bytes);
    memset(c.impureDataMap, 0, bytes);

    const DFGClobberizeVisitor writes = { .data = &c, .write = addWrite };
    Vector_for(&preOrder, i) {
        DFGBasicBlock *block = g->blocks.data[preOrder.data[i]];
        c.impureData = &c.impureDataMap[block->index];
        Vector_for(&block->nodes, k)
            DFG_clobberize(g, block->nodes.data[k], &writes);
    }

    DFGGraph_clearReplacements(g);
    const DFGClobberizeVisitor visitor = { .data = &c, .write = GlobalCSE_write, .defPure = GlobalCSE_defPure, .defLocation = GlobalCSE_defLocation };
    Vector_for(&preOrder, i) {
        c.block = g->blocks.data[preOrder.data[i]];
        c.impureData = &c.impureDataMap[c.block->index];
        c.writesSoFar = (DFGClobberSet){ 0 };
        for (c.nodeIndex = 0; c.nodeIndex < c.block->nodes.size; c.nodeIndex++) {
            c.node = c.block->nodes.data[c.nodeIndex];
            DFGGraph_performSubstitution(g, c.node);
            if (isIdentity(c.node)) {
                DFGNode_replaceWith(g, c.node, DFGEdge_node(c.node->children.child[0]));
                c.changed = true;
            } else
                DFG_clobberize(g, c.node, &visitor);
        }
        DFGInsertionSet_execute(&c.insertionSet, c.block);
        c.impureData->didVisit = true;
    }
    return c.changed;
}
