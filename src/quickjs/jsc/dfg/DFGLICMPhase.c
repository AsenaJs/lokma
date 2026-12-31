/// After dfg/DFGLICMPhase.cpp of JavaScriptCore (two-clause BSD), with dfg/DFGEdgeDominates.h and the questions of dfg/DFGClobberSet.cpp: a node whose answer is the same in every round of a loop goes in front of it.
///
/// Needs SSA behind CFA with fresh liveness, no critical edges and pre-headers. A node goes to the outermost loop that allows it: its children come from in front of the pre-header, it writes nothing, nothing in the
/// loop writes what it reads, and what CFA knows at the end of the pre-header makes it safe there. If it cannot go, those of its checks that can go do. Where the node stood stays a Check of its children, which holds
/// them for the exits. A node that can leave, and stood where not every way through the pre-header comes, speculates blindly: it is marked wasHoisted, its exit is told as HoistingFailed, and no node of an
/// instruction where that has happened does so again.
#include "DFGEffects.h"
#include "DFGPhase.h"
#include "options.h"
#include "osr.h"

typedef struct LoopData {
    DFGClobberSet writes, arrayifyWrites;
    HashSet arrayifiedCells;
    DFGBasicBlock *preHeader;
} LoopData;
typedef struct LICM {
    DFGGraph *graph;
    DFGInPlaceAbstractState state;
    Dominators *dominators;
    NaturalLoops *loops;
    DFGControlEquivalenceAnalysis *controlEquivalence;
    LoopData *data;
} LICM;
/// attemptHoist() for one node and one loop.
typedef struct Hoist {
    LICM *phase;
    const NaturalLoop *loop;
    LoopData *data;
    DFGNode *node;
    DFGNodeOrigin originalOrigin, terminalOrigin;
    bool canSpeculateBlindly, isControlEquivalent, addsBlindSpeculation;
    /// In the order in which they stand in the pre-header.
    Vector(DFGNode *) hoisted;
} Hoist;
static const char phaseName[] = "LICM";

static bool dominates(const LICM *l, const DFGBasicBlock *a, const DFGBasicBlock *b) { return Dominators_dominates(l->dominators, a->index, b->index); }
static DFGAbstractValue *valueOf(LICM *l, DFGEdge e) { return DFGInPlaceAbstractState_forNode(&l->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }

typedef struct Overlap { const DFGClobberSet *set; bool result; } Overlap;
static void noteOverlap(void *data, DFGAbstractHeap h) { ((Overlap *)data)->result |= DFGClobberSet_overlaps(((Overlap *)data)->set, h); }
static void noteWrite(void *data, DFGAbstractHeap h) { (void)h, *(bool *)data = true; }
static bool readsOverlap(DFGGraph *g, DFGNode *node, const DFGClobberSet *set)
{
    Overlap o = { set, false };
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &o, .read = noteOverlap });
    return o.result;
}
static bool doesWrites(DFGGraph *g, DFGNode *node)
{
    bool result = false;
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &result, .write = noteWrite });
    return result;
}
static bool edgesDominate(const LICM *l, DFGNode *node, const DFGBasicBlock *block)
{
    DFG_DO_TO_CHILDREN(l->graph, node, edge) {
        if (!dominates(l, DFGEdge_node(*edge)->owner, block))
            return false;
    }
    return true;
}

typedef struct Writes { Arena *arena; LoopData *data; } Writes;
static void addWrite(void *data, DFGAbstractHeap h) { DFGClobberSet_add(((Writes *)data)->arena, &((Writes *)data)->data->writes, h); }
static void addArrayifyWrite(void *data, DFGAbstractHeap h)
{
    const Writes *w = data;
    const bool isOfArrayify = h.kind == AbstractHeap_JSCell_structureID || h.kind == AbstractHeap_JSCell_indexingType || h.kind == AbstractHeap_JSObject_butterfly;
    DFGClobberSet_add(w->arena, isOfArrayify ? &w->data->arrayifyWrites : &w->data->writes, h);
}
/// What each loop writes, without the blocks of the loops in it.
static void collectWrites(LICM *l)
{
    DFGGraph *g = l->graph;
    for (uint32_t b = g->blocks.size; b--;) {
        const DFGBasicBlock *block = g->blocks.data[b];
        const NaturalLoop *loop = block && block->cfaHasVisited ? NaturalLoops_innerMostLoopOf(l->loops, block->index) : NULL;
        if (!loop)
            continue;
        Writes w = { g->arena, &l->data[loop->index] };
        Vector_for(&block->nodes, i) {
            DFGNode *node = block->nodes.data[i];
            if (node->op == DFG_ForceOSRExit)
                break;
            const bool isArrayify = node->op == DFG_ArrayifyToStructure;
            DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &w, .write = isArrayify ? addArrayifyWrite : addWrite });
            if (isArrayify)
                HashSet_add(g->arena, &w.data->arrayifiedCells, (uintptr_t)DFGNode_child(node, 0));
        }
    }
}

/// The one block that comes to the header from outside; NULL if there are more, or if nobody may leave at its end.
static DFGBasicBlock *findPreHeader(const LICM *l, const NaturalLoop *loop)
{
    DFGBasicBlock *header = l->graph->blocks.data[loop->header], *preHeader = NULL;
    uint32_t numberOfPreHeaders = 0;
    DFGPhase_require(header->predecessors.size > 1, phaseName, "the head of a loop has more than one predecessor");
    for (uint32_t i = header->predecessors.size; i--;) {
        if (dominates(l, header, header->predecessors.data[i]))
            continue;
        preHeader = header->predecessors.data[i];
        numberOfPreHeaders++;
    }
    if (numberOfPreHeaders != 1)
        return NULL;
    const DFGNode *terminal = DFGBasicBlock_terminal(preHeader, NULL);
    DFGPhase_require(terminal->op == DFG_Jump, phaseName, "a pre-header ends in a Jump");
    return terminal->origin.exitOK ? preHeader : NULL;
}

static bool isButterflyUnaffectedByArrayify(Hoist *h)
{
    DFGNode *node = h->node;
    if (!h->isControlEquivalent || node->op != DFG_GetButterfly || HashSet_contains(&h->data->arrayifiedCells, (uintptr_t)DFGNode_child(node, 0)))
        return false;
    const DFGStructureAbstractValue *structures = &valueOf(h->phase, node->children.child[0])->structure;
    if (!DFGStructureAbstractValue_isFinite(structures))
        return false;
    bool result = true;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(structures); i++)
        result &= DFGGraph_isWatched(h->phase->graph, DFGStructureAbstractValue_at(structures, i));
    return result;
}

static void insertHoistedNode(Hoist *h, DFGNode *node)
{
    DFGGraph *g = h->phase->graph;
    DFGBasicBlock_insertBeforeTerminal(g, h->data->preHeader, node);
    node->owner = h->data->preHeader;
    node->origin = DFGNodeOrigin_withSemantic(h->terminalOrigin, node->origin.semantic);
    node->origin.wasHoisted |= h->addsBlindSpeculation;
    Vector_append(g->arena, &h->hoisted, node);
}
static void insertCheckNotEmpty(Hoist *h, DFGNode *of) { insertHoistedNode(h, DFGGraph_addNode(h->phase->graph, DFG_CheckNotEmpty, h->originalOrigin, 0, 0, DFG_untypedEdge(of), DFG_NO_EDGE, DFG_NO_EDGE)); }

/// The end of the pre-header, and with it the loop, is not reached any more.
static void invalidate(LICM *l, const NaturalLoop *loop)
{
    DFGBasicBlock *preHeader = l->data[loop->index].preHeader;
    preHeader->cfaDidFinish = false;
    for (uint32_t i = loop->body.size; i--;) {
        DFGBasicBlock *block = l->graph->blocks.data[loop->body.data[i]];
        if (block != preHeader)
            block->cfaHasVisited = false;
        block->cfaDidFinish = false;
    }
}
/// False: one of the nodes always leaves.
static bool executeHoisted(Hoist *h)
{
    DFGInPlaceAbstractState *s = &h->phase->state;
    Vector_for(&h->hoisted, i) {
        DFGAbstractInterpreter_startExecuting(s);
        DFGAbstractInterpreter_executeEdges(s, h->hoisted.data[i]);
        if (!DFGAbstractInterpreter_executeEffects(s, UINT32_MAX, h->hoisted.data[i]))
            return false;
    }
    return true;
}
/// So that the next node can lean on the moved ones: at the end of this pre-header and of those of all loops inside. Only in the first may a question count as answered; further in it can be answered by a node that
/// does not stand in front of the place where the moved one is now.
static void updateAbstractState(Hoist *h)
{
    LICM *l = h->phase;
    l->state.trustEdgeProofs = true;
    if (!executeHoisted(h)) {
        invalidate(l, h->loop);
        return;
    }
    l->state.trustEdgeProofs = false;
    for (uint32_t i = h->loop->body.size; i--;) {
        const NaturalLoop *subLoop = NaturalLoops_headerOf(l->loops, h->loop->body.data[i]);
        DFGBasicBlock *subPreHeader = subLoop ? l->data[subLoop->index].preHeader : NULL;
        if (!subPreHeader || !subPreHeader->cfaDidFinish || subPreHeader == h->data->preHeader)
            continue;
        DFGAtTailAbstractState_initializeTo(&l->state, subPreHeader);
        if (!executeHoisted(h))
            invalidate(l, subLoop);
    }
}

static DFGNode *addCheck(DFGGraph *g, DFGNodeOrigin origin, const DFGEdge *checks, uint32_t count, bool isVarargs)
{
    if (!isVarargs)
        return DFGGraph_addNode(g, DFG_Check, origin, 0, 0, count > 0 ? checks[0] : DFG_NO_EDGE, count > 1 ? checks[1] : DFG_NO_EDGE, count > 2 ? checks[2] : DFG_NO_EDGE);
    const uint32_t first = g->varArgChildren.size;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(g->arena, &g->varArgChildren, checks[i]);
    return DFGGraph_addVarArgNode(g, DFG_CheckVarargs, origin, 0, 0, first, count);
}

static bool tryHoistChecks(Hoist *h)
{
    LICM *l = h->phase;
    DFGGraph *g = l->graph;
    Vector(DFGEdge) checks = { 0 };
    if (h->addsBlindSpeculation && !h->canSpeculateBlindly)
        return false;
    DFG_DO_TO_CHILDREN(g, h->node, edge) {
        if (!dominates(l, DFGEdge_node(*edge)->owner, h->data->preHeader) || !DFGEdge_willHaveCheck(*edge))
            continue;
        if (valueOf(l, *edge)->type & SpecEmpty && DFG_checkMayCrashIfInputIsEmpty(DFGEdge_useKind(*edge))) {
            if (!h->canSpeculateBlindly)
                continue;
            insertCheckNotEmpty(h, DFGEdge_node(*edge));
        }
        Vector_append(g->arena, &checks, *edge);
    }
    if (!checks.size)
        return false;
    insertHoistedNode(h, addCheck(g, h->originalOrigin, checks.data, checks.size, checks.size > 3));
    updateAbstractState(h);
    return true;
}

static bool attemptHoist(LICM *l, const DFGBasicBlock *fromBlock, DFGNode **nodeRef, const NaturalLoop *loop)
{
    DFGGraph *g = l->graph;
    DFGNode *node = *nodeRef;
    LoopData *data = &l->data[loop->index];
    if (!data->preHeader || !data->preHeader->cfaDidFinish)
        return false;
    DFGAtTailAbstractState_initializeTo(&l->state, data->preHeader);
    Hoist h = { .phase = l, .loop = loop, .data = data, .node = node, .originalOrigin = node->origin, .terminalOrigin = DFGBasicBlock_terminal(data->preHeader, NULL)->origin };
    h.canSpeculateBlindly = !DFGGraph_hasGlobalExitSite(g, h.originalOrigin.semantic, ExitKind_HoistingFailed);
    h.isControlEquivalent = DFGControlEquivalenceAnalysis_dominatesEquivalently(l->controlEquivalence, data->preHeader, fromBlock);
    h.addsBlindSpeculation = !h.isControlEquivalent;

    if (!edgesDominate(l, node, data->preHeader) || doesWrites(g, node))
        return tryHoistChecks(&h);
    h.addsBlindSpeculation = DFG_mayExitAtState(g, node, &l->state) != DFG_DoesNotExit && !h.isControlEquivalent;
    if (readsOverlap(g, node, &data->writes))
        return tryHoistChecks(&h);
    if (readsOverlap(g, node, &data->arrayifyWrites) && !isButterflyUnaffectedByArrayify(&h))
        return tryHoistChecks(&h);
    if (h.addsBlindSpeculation && !h.canSpeculateBlindly)
        return tryHoistChecks(&h);
    if (!DFG_safeToExecute(&l->state, g, node, false)) {
        if (!h.canSpeculateBlindly || !DFG_safeToExecute(&l->state, g, node, true))
            return tryHoistChecks(&h);
        DFG_DO_TO_CHILDREN(g, node, edge) {
            if (valueOf(l, *edge)->type & SpecEmpty)
                insertCheckNotEmpty(&h, DFGEdge_node(*edge));
        }
    }
    insertHoistedNode(&h, node);
    updateAbstractState(&h);

    Vector(DFGEdge) children = { 0 };
    DFG_DO_TO_CHILDREN(g, node, edge)
        Vector_append(g->arena, &children, *edge);
    *nodeRef = addCheck(g, h.originalOrigin, children.data, children.size, node->flags & NodeHasVarArgs);
    return true;
}

/// WeakRandom of WTF.
static uint32_t nextRandom(WeakRandom *r)
{
    uint64_t x = r->low;
    const uint64_t y = r->high;
    r->low = y;
    x ^= x << 23;
    x ^= x >> 17;
    r->high = x ^ y ^ (y >> 26);
    return (uint32_t)(r->high + r->low);
}
static bool returnTrueWithProbability(WeakRandom *r, double probability) { return probability && nextRandom(r) <= (double)UINT32_MAX * probability; }

bool DFG_performLICM(DFGGraph *g)
{
    LICM l = { .graph = g };
    Vector(const NaturalLoop *) loopStack = { 0 };
    NodeList order = { 0 };
    bool changed = false;
    DFGPhase_require(g->planStage <= DFG_LICMAndLater, phaseName, "it runs in front of StackLayout");
    DFGPhase_require(g->form == DFG_SSA, phaseName, "the graph is in SSA");
    g->planStage = DFG_LICMAndLater;
    l.dominators = DFGGraph_ensureSSADominators(g);
    l.loops = DFGGraph_ensureSSANaturalLoops(g);
    l.controlEquivalence = DFGGraph_ensureControlEquivalenceAnalysis(g);
    l.data = Arena_allocate(g->arena, l.loops->loops.size * sizeof *l.data);
    DFGAtTailAbstractState_init(&l.state, g);
    collectWrites(&l);
    for (uint32_t i = l.loops->loops.size; i--;) {
        const NaturalLoop *loop = &l.loops->loops.data[i];
        LoopData *data = &l.data[loop->index];
        for (const NaturalLoop *outer = NaturalLoops_innerMostOuterLoop(l.loops, loop); outer; outer = NaturalLoops_innerMostOuterLoop(l.loops, outer)) {
            LoopData *outerData = &l.data[outer->index];
            DFGClobberSet_addAll(g->arena, &outerData->writes, &data->writes);
            DFGClobberSet_addAll(g->arena, &outerData->arrayifyWrites, &data->arrayifyWrites);
            for (uint32_t k = 0; k < data->arrayifiedCells.size; k++)
                HashSet_add(g->arena, &outerData->arrayifiedCells, data->arrayifiedCells.entries[k].key);
        }
        data->preHeader = findPreHeader(&l, loop);
    }
    DFGGraph_initializeNodeOwners(g);

    WeakRandom random = { .seed = Options.seedForLICMFuzzer, .low = Options.seedForLICMFuzzer ? Options.seedForLICMFuzzer : 1, .high = Options.seedForLICMFuzzer ? Options.seedForLICMFuzzer : 1 };
    nextRandom(&random);
    DFGGraph_blocksInPreOrder(g, &order);
    Vector_for(&order, b) {
        DFGBasicBlock *block = g->blocks.data[order.data[b]];
        if (!block->cfaHasVisited)
            continue;
        Vector_shrink(&loopStack, 0);
        for (const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(l.loops, block->index); loop; loop = NaturalLoops_innerMostOuterLoop(l.loops, loop))
            Vector_append(g->arena, &loopStack, loop);
        for (uint32_t i = 0; loopStack.size && i < block->nodes.size && block->nodes.data[i]->op != DFG_ForceOSRExit; i++) {
            for (uint32_t s = loopStack.size; s--;) {
                DFGNode **nodeRef = &block->nodes.data[i];
                if (Options.useLICMFuzzing && !returnTrueWithProbability(&random, Options.allowHoistingLICMProbability) && !DFGNode_isCheckNode(*nodeRef))
                    continue;
                changed |= attemptHoist(&l, block, nodeRef, loopStack.data[s]);
            }
        }
    }
    return changed;
}
