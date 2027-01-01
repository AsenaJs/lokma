/// After dfg/DFGGraph.cpp, DFGBasicBlock.cpp, DFGBasicBlock.h, DFGInsertionSet.cpp, DFGBlockInsertionSet.cpp, DFGCFG.h, DFGDominators.h, DFGNaturalLoops.h, DFGBackwardsCFG.h, DFGControlEquivalenceAnalysis.h and DFGVariableAccessData.cpp, DFGFlushFormat.h, b3/B3SparseCollection.h and wtf/Insertion.h of JavaScriptCore (two-clause BSD).
#include "dfg_abstract.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

typedef DFGBasicBlock *__attribute__((may_alias)) BlockSlot;
typedef Vector(DFGBasicBlock *) BlockList;

typedef Vector(NodeList) ListPerBlock;
/// What DFGGraph.ssaCFG points at: the graph, and for each block a list that every question fills again.
typedef struct LiveCFG { DFGGraph *graph; ListPerBlock successors, predecessors; } LiveCFG;

static uint32_t LiveCFG_numNodes(const void *graph) { return ((const LiveCFG *)graph)->graph->blocks.size; }
static bool LiveCFG_isThere(const void *graph, uint32_t node) { return ((const LiveCFG *)graph)->graph->blocks.data[node]; }

static NodeList *emptyListFor(DFGGraph *g, ListPerBlock *lists, uint32_t node)
{
    if (lists->size < g->blocks.size)
        Vector_resize(g->arena, lists, g->blocks.size);
    lists->data[node].size = 0;
    return &lists->data[node];
}

static uint32_t LiveCFG_successors(const void *graph, uint32_t node, const uint32_t **list)
{
    LiveCFG *cfg = (LiveCFG *)graph;
    DFGGraph *g = cfg->graph;
    DFGBasicBlock *block = g->blocks.data[node];
    NodeList *result = emptyListFor(g, &cfg->successors, node);
    uint32_t count = DFGBasicBlock_numSuccessors(block);
    for (uint32_t i = 0; i < count; i++)
        Vector_append(g->arena, result, (*DFGBasicBlock_successor(block, i))->index);
    *list = result->data;
    return result->size;
}

static uint32_t LiveCFG_predecessors(const void *graph, uint32_t node, const uint32_t **list)
{
    LiveCFG *cfg = (LiveCFG *)graph;
    DFGGraph *g = cfg->graph;
    const DFGBasicBlock *block = g->blocks.data[node];
    NodeList *result = emptyListFor(g, &cfg->predecessors, node);
    Vector_for(&block->predecessors, i)
        Vector_append(g->arena, result, block->predecessors.data[i]->index);
    *list = result->data;
    return result->size;
}

void DFGGraph_init(DFGGraph *g, Arena *arena)
{
    *g = (DFGGraph){ .arena = arena, .form = DFG_LoadStore, .unificationState = DFG_LocallyUnified, .refCountState = DFG_EverythingIsLive, .fixpointState = DFG_BeforeFixpoint };
    LiveCFG *cfg = Arena_allocate(arena, sizeof *cfg);
    cfg->graph = g;
    g->ssaCFG = (CFG){ cfg, LiveCFG_numNodes, LiveCFG_isThere, LiveCFG_successors, LiveCFG_predecessors };
}

static DFGNode *addToNodes(DFGGraph *g, DFGNode *node)
{
    if (g->freeNodeIndices.size) {
        node->index = Vector_takeLast(&g->freeNodeIndices);
        assert(!g->nodes.data[node->index]);
        g->nodes.data[node->index] = node;
    } else {
        node->index = g->nodes.size;
        Vector_append(g->arena, &g->nodes, node);
    }
    return node;
}

static void allocateTupleSlots(DFGGraph *g, DFGNode *node, const DFGNode *copyFrom)
{
    uint32_t tupleSize = DFGNode_tupleSize(node), offset = g->tupleData.size;
    Vector_resize(g->arena, &g->tupleData, offset + tupleSize);
    for (uint32_t i = 0; i < tupleSize; i++) {
        if (copyFrom)
            g->tupleData.data[offset + i] = g->tupleData.data[DFGNode_tupleOffset(copyFrom) + i];
        else
            g->tupleData.data[offset + i].virtualRegister = InvalidVirtualRegister;
    }
    node->virtualRegister = -1 - (VirtualRegister)offset;
}

static DFGNode *newNode(DFGGraph *g, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2)
{
    DFGNode *node = Arena_allocate(g->arena, sizeof *node);
    node->origin = origin;
    node->opInfo = opInfo;
    node->opInfo2 = opInfo2;
    node->virtualRegister = InvalidVirtualRegister;
    node->refCount = 1;
    DFGNode_setOpAndDefaultFlags(node, op);
    addToNodes(g, node);
    if (DFGNode_isTuple(node))
        allocateTupleSlots(g, node, NULL);
    return node;
}

DFGNode *DFGGraph_cloneAndAdd(DFGGraph *g, const DFGNode *node)
{
    DFGNode *clone = Arena_allocate(g->arena, sizeof *clone);
    *clone = *node;
    addToNodes(g, clone);
    if (clone->flags & NodeHasVarArgs) {
        uint32_t source = node->children.list.first, count = (uint32_t)node->children.list.count, first = g->varArgChildren.size;
        for (uint32_t i = 0; i < count; i++) {
            DFGEdge edge = g->varArgChildren.data[source + i];
            Vector_append(g->arena, &g->varArgChildren, edge);
        }
        clone->children.list.first = first;
    }
    if (DFGNode_isTuple(clone))
        allocateTupleSlots(g, clone, node);
    return clone;
}

DFGNode *DFGGraph_addNode(DFGGraph *g, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge b, DFGEdge c)
{
    DFGNode *node = newNode(g, op, origin, opInfo, opInfo2);
    node->children = (DFGAdjacencyList){ { a, b, c } };
    return node;
}

DFGNode *DFGGraph_addVarArgNode(DFGGraph *g, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, uint32_t firstChild, uint32_t count)
{
    DFGNode *node = newNode(g, op, origin, opInfo, opInfo2);
    assert(node->flags & NodeHasVarArgs);
    node->children = (DFGAdjacencyList){ .list = { firstChild, count } };
    return node;
}

void DFGGraph_deleteNode(DFGGraph *g, DFGNode *node)
{
    assert(g->nodes.data[node->index] == node);
    g->nodes.data[node->index] = NULL;
    Vector_append(g->arena, &g->freeNodeIndices, node->index);
}

void DFGGraph_packNodeIndices(DFGGraph *g)
{
    if (!g->freeNodeIndices.size)
        return;
    uint32_t hole = 0, end = g->nodes.size;
    for (;;) {
        while (hole < end && g->nodes.data[hole])
            hole++;
        if (hole == end)
            break;
        do
            end--;
        while (!g->nodes.data[end] && end > hole);
        if (hole == end)
            break;
        g->nodes.data[hole] = g->nodes.data[end];
        g->nodes.data[hole]->index = hole;
        hole++;
    }
    g->freeNodeIndices.size = 0;
    g->nodes.size = end;
}

DFGEdge *DFGGraph_children(DFGGraph *g, DFGNode *node, uint32_t *count)
{
    if (node->flags & NodeHasVarArgs) {
        *count = (uint32_t)node->children.list.count;
        return *count ? g->varArgChildren.data + node->children.list.first : NULL;
    }
    *count = 3;
    return node->children.child;
}

StructureSet *DFGGraph_addStructureSet(DFGGraph *g, uint32_t capacity)
{
    StructureSet *set = Arena_allocate(g->arena, sizeof *set);
    set->capacity = capacity;
    set->list = Arena_allocate(g->arena, capacity * sizeof *set->list);
    return set;
}

void DFGGraph_convertToConstant(DFGGraph *g, DFGNode *node, DFGFrozenValue *value)
{
    if (value->structure)
        DFGGraph_assertIsRegistered(g, value->structure);
    DFGNode_convertToConstant(node, value);
}

DFGBasicBlock *DFGBasicBlock_new(DFGGraph *g, BytecodeIndex bytecodeBegin, float executionCount)
{
    DFGBasicBlock *block = Arena_allocate(g->arena, sizeof *block);
    block->bytecodeBegin = bytecodeBegin;
    block->index = UINT32_MAX;
    block->cfaStructureClobberStateAtHead = DFG_StructuresAreWatched;
    block->cfaStructureClobberStateAtTail = DFG_StructuresAreWatched;
    block->cfaBranchDirection = DFG_InvalidBranchDirection;
    block->cfaDidFinish = true;
    block->intersectionOfCFAHasVisited = true;
    block->executionCount = executionCount;
    uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    block->variablesAtHead = Arena_allocate(g->arena, operands * sizeof *block->variablesAtHead);
    block->variablesAtTail = Arena_allocate(g->arena, operands * sizeof *block->variablesAtTail);
    block->valuesAtHead = Arena_allocate(g->arena, operands * sizeof *block->valuesAtHead);
    block->valuesAtTail = Arena_allocate(g->arena, operands * sizeof *block->valuesAtTail);
    if (g->form == DFG_SSA)
        block->ssa = Arena_allocate(g->arena, sizeof *block->ssa);
    return block;
}

DFGNode *DFGBasicBlock_terminal(const DFGBasicBlock *b, uint32_t *index)
{
    for (uint32_t i = b->nodes.size; i--;) {
        DFGNode *node = b->nodes.data[i];
        if (DFGNode_isTerminal(node)) {
            if (index)
                *index = i;
            return node;
        }
        if (node->op != DFG_Check && node->op != DFG_CheckVarargs && node->op != DFG_Phantom && node->op != DFG_PhantomLocal && node->op != DFG_Flush)
            break;
    }
    return NULL;
}

uint32_t DFGBasicBlock_numSuccessors(const DFGBasicBlock *b)
{
    const DFGNode *terminal = DFGBasicBlock_terminal(b, NULL);
    if (!terminal)
        return 0;
    switch ((uint32_t)terminal->op) {
    case DFG_Jump:
        return 1;
    case DFG_Branch:
        return 2;
    case DFG_Switch:
        return ((const DFGSwitchData *)(uintptr_t)terminal->opInfo)->cases.size + 1;
    case DFG_EntrySwitch:
        return ((const DFGEntrySwitchData *)(uintptr_t)terminal->opInfo)->cases.size;
    }
    return 0;
}

DFGBasicBlock **DFGBasicBlock_successor(DFGBasicBlock *b, uint32_t number)
{
    DFGNode *terminal = DFGBasicBlock_terminal(b, NULL);
    assert(terminal && number < DFGBasicBlock_numSuccessors(b));
    if (terminal->op == DFG_Switch) {
        DFGSwitchData *data = (DFGSwitchData *)(uintptr_t)terminal->opInfo;
        return number < data->cases.size ? &data->cases.data[number].target.block : &data->fallThrough.block;
    }
    if (terminal->op == DFG_EntrySwitch)
        return &((DFGEntrySwitchData *)(uintptr_t)terminal->opInfo)->cases.data[number];
    if (terminal->op == DFG_Jump)
        return (BlockSlot *)(void *)&terminal->opInfo;
    DFGBranchData *data = (DFGBranchData *)(uintptr_t)terminal->opInfo;
    return number ? &data->notTaken.block : &data->taken.block;
}

static void insertNodeAt(DFGGraph *g, DFGBasicBlock *b, uint32_t at, DFGNode *node)
{
    uint32_t behind = b->nodes.size - at;
    Vector_resize(g->arena, &b->nodes, b->nodes.size + 1);
    memmove(b->nodes.data + at + 1, b->nodes.data + at, behind * sizeof *b->nodes.data);
    b->nodes.data[at] = node;
}

void DFGBasicBlock_append(DFGGraph *g, DFGBasicBlock *b, DFGNode *node) { Vector_append(g->arena, &b->nodes, node); }

void DFGBasicBlock_insertBeforeTerminal(DFGGraph *g, DFGBasicBlock *b, DFGNode *node)
{
    uint32_t at = b->nodes.size;
    DFGBasicBlock_terminal(b, &at);
    insertNodeAt(g, b, at, node);
}

DFGNode *DFGBasicBlock_cloneAndAppend(DFGGraph *g, DFGBasicBlock *b, const DFGNode *node)
{
    DFGNode *clone = DFGGraph_cloneAndAdd(g, node);
    DFGBasicBlock_append(g, b, clone);
    return clone;
}

bool DFGBasicBlock_isInPhis(const DFGBasicBlock *b, const DFGNode *node)
{
    Vector_for(&b->phis, i) {
        if (b->phis.data[i] == node)
            return true;
    }
    return false;
}

bool DFGBasicBlock_isInBlock(const DFGBasicBlock *b, const DFGNode *node)
{
    Vector_for(&b->nodes, i) {
        if (b->nodes.data[i] == node)
            return true;
    }
    return false;
}

void DFGBasicBlock_removePredecessor(DFGBasicBlock *b, const DFGBasicBlock *gone)
{
    Vector_for(&b->predecessors, i) {
        if (b->predecessors.data[i] != gone)
            continue;
        b->predecessors.data[i] = Vector_last(&b->predecessors);
        Vector_removeLast(&b->predecessors);
        return;
    }
    abort();
}

void DFGBasicBlock_replacePredecessor(DFGBasicBlock *b, const DFGBasicBlock *from, DFGBasicBlock *to)
{
    for (uint32_t i = b->predecessors.size; i--;) {
        if (b->predecessors.data[i] != from)
            continue;
        b->predecessors.data[i] = to;
        return;
    }
    abort();
}

DFGNode *DFGBasicBlock_appendNode(DFGGraph *g, DFGBasicBlock *b, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge c, DFGEdge d)
{
    DFGNode *node = DFGGraph_addNode(g, op, origin, opInfo, opInfo2, a, c, d);
    Vector_append(g->arena, &b->nodes, node);
    return node;
}

DFGNode *DFGBasicBlock_replaceTerminal(DFGGraph *g, DFGBasicBlock *b, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo)
{
    DFGNode *node = DFGGraph_addNode(g, op, origin, opInfo, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    uint32_t at = 0;
    DFGNode *old = DFGBasicBlock_terminal(b, &at);
    if (!old)
        Vector_append(g->arena, &b->nodes, node);
    else {
        insertNodeAt(g, b, at + 1, node);
        DFGNode_remove(g, old);
    }
    assert(DFGBasicBlock_terminal(b, NULL));
    return node;
}

void DFGInsertionSet_insert(DFGInsertionSet *s, uint32_t index, DFGNode *node)
{
    if (s->insertions.size && Vector_last(&s->insertions).index > index) {
        DFGInsertionSet_insertOutOfOrder(s, index, node);
        return;
    }
    Vector_append(s->graph->arena, &s->insertions, (__typeof__(*s->insertions.data)){ index, node });
}

void DFGInsertionSet_insertOutOfOrder(DFGInsertionSet *s, uint32_t index, DFGNode *node)
{
    uint32_t at = s->insertions.size;
    while (at && s->insertions.data[at - 1].index > index)
        at--;
    uint32_t behind = s->insertions.size - at;
    Vector_resize(s->graph->arena, &s->insertions, s->insertions.size + 1);
    memmove(s->insertions.data + at + 1, s->insertions.data + at, behind * sizeof *s->insertions.data);
    s->insertions.data[at] = (__typeof__(*s->insertions.data)){ index, node };
}

DFGNode *DFGInsertionSet_insertNode(DFGInsertionSet *s, uint32_t index, SpeculatedType type, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, uint64_t opInfo2, DFGEdge a, DFGEdge b, DFGEdge c)
{
    DFGNode *node = DFGGraph_addNode(s->graph, op, origin, opInfo, opInfo2, a, b, c);
    node->prediction |= type;
    DFGInsertionSet_insert(s, index, node);
    return node;
}

DFGNode *DFGInsertionSet_insertFrozenConstant(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, const DFGFrozenValue *value, DFGNodeType op)
{
    return DFGInsertionSet_insertNode(s, index, speculationFromValue(value->value), op, origin, (uint64_t)(uintptr_t)value, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}

DFGNode *DFGInsertionSet_insertConstant(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, JSValue value, DFGNodeType op)
{
    return DFGInsertionSet_insertFrozenConstant(s, index, origin, DFGGraph_freeze(s->graph, value), op);
}

DFGEdge DFGInsertionSet_insertConstantForUse(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGFrozenValue *value, DFGUseKind use)
{
    DFGNodeType op = DFG_isDouble(use) ? DFG_DoubleConstant : use == Int52RepUse ? DFG_Int52Constant : DFG_JSConstant;
    return DFGEdge_make(DFGInsertionSet_insertFrozenConstant(s, index, origin, value, op), use);
}

DFGEdge DFGInsertionSet_insertBottomConstantForUse(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGUseKind use)
{
    JSValue bottom = DFG_isDouble(use) ? PNaN_BITS + DoubleEncodeOffset : use == Int52RepUse ? JSValue_fromInt32(0) : ValueUndefined;
    return DFGInsertionSet_insertConstantForUse(s, index, origin, DFGGraph_freeze(s->graph, bottom), use);
}

DFGNode *DFGInsertionSet_insertCheckOfEdge(DFGInsertionSet *s, uint32_t index, DFGNodeOrigin origin, DFGEdge edge)
{
    if (!DFGEdge_willHaveCheck(edge))
        return NULL;
    return DFGInsertionSet_insertNode(s, index, SpecNone, DFG_Check, origin, 0, 0, edge, DFG_NO_EDGE, DFG_NO_EDGE);
}

DFGNode *DFGInsertionSet_insertCheckOfNode(DFGInsertionSet *s, uint32_t index, const DFGNode *node)
{
    DFGGraph *g = s->graph;
    if (!(node->flags & NodeHasVarArgs)) {
        DFGAdjacencyList checks = DFGAdjacencyList_justChecks(&node->children);
        if (!checks.child[0].word)
            return NULL;
        return DFGInsertionSet_insertNode(s, index, SpecNone, DFG_Check, node->origin, 0, 0, checks.child[0], checks.child[1], checks.child[2]);
    }
    uint32_t first = g->varArgChildren.size;
    for (uint32_t i = 0; i < node->children.list.count; i++) {
        DFGEdge edge = *DFGGraph_varArgChild(g, node, i);
        if (edge.word && DFGEdge_willHaveCheck(edge))
            Vector_append(g->arena, &g->varArgChildren, edge);
    }
    uint32_t count = g->varArgChildren.size - first;
    if (!count)
        return NULL;
    DFGNode *check = DFGGraph_addVarArgNode(g, DFG_CheckVarargs, node->origin, 0, 0, first, count);
    DFGInsertionSet_insert(s, index, check);
    return check;
}

uint32_t DFGInsertionSet_execute(DFGInsertionSet *s, DFGBasicBlock *b)
{
    uint32_t count = s->insertions.size;
    if (!count)
        return 0;
    uint32_t original = b->nodes.size;
    Vector_resize(s->graph->arena, &b->nodes, original + count);
    uint32_t last = b->nodes.size;
    for (uint32_t k = count; k--;) {
        assert(s->insertions.data[k].index <= original);
        uint32_t first = s->insertions.data[k].index + k;
        for (uint32_t i = last; --i > first;)
            b->nodes.data[i] = b->nodes.data[i - (k + 1)];
        b->nodes.data[first] = s->insertions.data[k].node;
        last = first;
    }
    s->insertions.size = 0;
    return count;
}

DFGBasicBlock *DFGBlockInsertionSet_insertBefore(DFGBlockInsertionSet *s, uint32_t index, float executionCount)
{
    DFGBasicBlock *block = DFGBasicBlock_new(s->graph, invalidBytecodeIndex, executionCount);
    block->isReachable = true;
    Vector_append(s->graph->arena, &s->insertions, (__typeof__(*s->insertions.data)){ index, block });
    return block;
}

bool DFGBlockInsertionSet_execute(DFGBlockInsertionSet *s)
{
    DFGGraph *g = s->graph;
    uint32_t count = s->insertions.size;
    if (!count)
        return false;
    for (uint32_t i = 1; i < count; i++) {
        __typeof__(*s->insertions.data) moving = s->insertions.data[i];
        uint32_t at = i;
        for (; at && s->insertions.data[at - 1].index > moving.index; at--)
            s->insertions.data[at] = s->insertions.data[at - 1];
        s->insertions.data[at] = moving;
    }
    uint32_t original = g->blocks.size;
    Vector_resize(g->arena, &g->blocks, original + count);
    uint32_t last = g->blocks.size;
    for (uint32_t k = count; k--;) {
        uint32_t first = s->insertions.data[k].index + k;
        for (uint32_t i = last; --i > first;)
            g->blocks.data[i] = g->blocks.data[i - (k + 1)];
        g->blocks.data[first] = s->insertions.data[k].block;
        last = first;
    }
    s->insertions.size = 0;
    uint32_t target = 0;
    Vector_for(&g->blocks, i) {
        if (g->blocks.data[i])
            g->blocks.data[target++] = g->blocks.data[i];
    }
    g->blocks.size = target;
    Vector_for(&g->blocks, i)
        g->blocks.data[i]->index = i;
    DFGGraph_invalidateCFG(g);
    DFGGraph_dethread(g);
    return true;
}

void DFGGraph_invalidateCFG(DFGGraph *g)
{
    g->cpsDominators = NULL;
    g->ssaDominators = NULL;
    g->cpsNaturalLoops = NULL;
    g->ssaNaturalLoops = NULL;
    g->controlEquivalenceAnalysis = NULL;
    g->backwardsDominators = NULL;
    g->cpsCFG = (CFG){ 0 };
}

void DFGGraph_clearCPSCFGData(DFGGraph *g)
{
    g->cpsNaturalLoops = NULL;
    g->cpsDominators = NULL;
    g->cpsCFG = (CFG){ 0 };
}

static void require(bool holds, const char *rule)
{
    if (holds)
        return;
    fprintf(stderr, "lokma: DFGGraph.c: %s\n", rule);
    abort();
}

static void handleSuccessor(DFGGraph *g, BlockList *worklist, DFGBasicBlock *block, DFGBasicBlock *successor)
{
    if (!successor->isReachable) {
        successor->isReachable = true;
        Vector_append(g->arena, worklist, successor);
    }
    if (!successor->predecessors.size || Vector_last(&successor->predecessors) != block)
        Vector_append(g->arena, &successor->predecessors, block);
}

void DFGGraph_determineReachability(DFGGraph *g)
{
    BlockList worklist = { 0 };
    Vector_for(&g->roots, i) {
        DFGBasicBlock *entrypoint = g->roots.data[i];
        if (entrypoint->isReachable)
            continue;
        entrypoint->isReachable = true;
        Vector_append(g->arena, &worklist, entrypoint);
    }
    while (worklist.size) {
        DFGBasicBlock *block = Vector_takeLast(&worklist);
        for (uint32_t i = DFGBasicBlock_numSuccessors(block); i--;)
            handleSuccessor(g, &worklist, block, *DFGBasicBlock_successor(block, i));
    }
}

void DFGGraph_resetReachability(DFGGraph *g)
{
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        block->isReachable = false;
        block->predecessors.size = 0;
    }
    DFGGraph_determineReachability(g);
}

static void invalidateSSAData(struct DFGSSAData *ssa)
{
    ssa->liveAtTail.size = 0;
    ssa->liveAtHead.size = 0;
    ssa->valuesAtHead = NULL;
    ssa->valuesAtTail = NULL;
}

void DFGGraph_invalidateNodeLiveness(DFGGraph *g)
{
    if (g->form != DFG_SSA)
        return;
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            invalidateSSAData(g->blocks.data[b]->ssa);
    }
}

void DFGGraph_killBlockAndItsContents(DFGGraph *g, DFGBasicBlock *b)
{
    if (b->ssa)
        invalidateSSAData(b->ssa);
    for (uint32_t i = b->phis.size; i--;)
        DFGGraph_deleteNode(g, b->phis.data[i]);
    Vector_for(&b->nodes, i)
        DFGGraph_deleteNode(g, b->nodes.data[i]);
    g->blocks.data[b->index] = NULL;
}

void DFGGraph_killUnreachableBlocks(DFGGraph *g)
{
    DFGGraph_invalidateNodeLiveness(g);
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (block && !block->isReachable)
            DFGGraph_killBlockAndItsContents(g, block);
    }
}

typedef struct RefCountCalculator { DFGGraph *graph; Vector(DFGNode *) worklist; } RefCountCalculator;

static void RefCountCalculator_countNode(RefCountCalculator *c, DFGNode *node)
{
    if (!node->refCount++)
        Vector_append(c->graph->arena, &c->worklist, node);
}

static void RefCountCalculator_countEdge(RefCountCalculator *c, const DFGNode *node, DFGEdge edge)
{
    if (DFGEdge_willHaveCheck(edge))
        return;
    if (node->op == DFG_ExtractFromTuple)
        c->graph->tupleData.data[DFGNode_tupleOffset(DFGEdge_node(node->children.child[0])) + (uint32_t)node->opInfo].refCount++;
    RefCountCalculator_countNode(c, DFGEdge_node(edge));
}

static void RefCountCalculator_findRoots(RefCountCalculator *c)
{
    DFGGraph *g = c->graph;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->nodes.size; i--;) {
            DFGNode *node = block->nodes.data[i];
            DFG_DO_TO_CHILDREN(g, node, edge) {
                if (DFGEdge_willHaveCheck(*edge))
                    RefCountCalculator_countNode(c, DFGEdge_node(*edge));
            }
            if (node->flags & NodeMustGenerate)
                RefCountCalculator_countNode(c, node);
        }
    }
}

static void RefCountCalculator_countUpsilonsOfLivePhis(RefCountCalculator *c)
{
    DFGGraph *g = c->graph;
    for (uint32_t b = g->blocks.size; b--;) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->nodes.size; i--;) {
            DFGNode *node = block->nodes.data[i];
            if (node->op == DFG_Upsilon && !node->refCount && DFGNode_phi(node)->refCount)
                RefCountCalculator_countNode(c, node);
        }
    }
}

void DFGGraph_computeRefCounts(DFGGraph *g)
{
    RefCountCalculator c = { .graph = g };
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->nodes.size; i--;)
            block->nodes.data[i]->refCount = 0;
        for (uint32_t i = block->phis.size; i--;)
            block->phis.data[i]->refCount = 0;
    }
    Vector_for(&g->tupleData, i)
        g->tupleData.data[i].refCount = 0;
    RefCountCalculator_findRoots(&c);
    while (c.worklist.size) {
        while (c.worklist.size) {
            DFGNode *node = Vector_takeLast(&c.worklist);
            assert(node->refCount);
            DFG_DO_TO_CHILDREN(g, node, edge)
                RefCountCalculator_countEdge(&c, node, *edge);
        }
        if (g->form == DFG_SSA)
            RefCountCalculator_countUpsilonsOfLivePhis(&c);
    }
    g->refCountState = DFG_ExactRefCount;
}

static bool isInSSA(const DFGGraph *g) { return g->form == DFG_SSA || g->isInSSAConversion; }

static NodeList rootsOf(DFGGraph *g)
{
    NodeList roots = { 0 };
    Vector_for(&g->roots, i) {
        if (g->roots.data[i])
            Vector_append(g->arena, &roots, g->roots.data[i]->index);
    }
    return roots;
}

CFG *DFGGraph_ensureCPSCFG(DFGGraph *g)
{
    require(!isInSSA(g), "the CFG of CPS was asked for in SSA");
    if (!g->cpsCFG.graph) {
        NodeList roots = rootsOf(g);
        assert(roots.size);
        g->cpsCFG = SingleRootGraph_new(g->arena, &g->ssaCFG, &roots);
    }
    return &g->cpsCFG;
}

Dominators *DFGGraph_ensureCPSDominators(DFGGraph *g)
{
    require(!isInSSA(g), "the dominators of CPS were asked for in SSA");
    if (!g->cpsDominators)
        g->cpsDominators = Dominators_new(g->arena, DFGGraph_ensureCPSCFG(g));
    return g->cpsDominators;
}

Dominators *DFGGraph_ensureSSADominators(DFGGraph *g)
{
    require(isInSSA(g), "the dominators of SSA were asked for in CPS");
    if (!g->ssaDominators)
        g->ssaDominators = Dominators_new(g->arena, &g->ssaCFG);
    return g->ssaDominators;
}

NaturalLoops *DFGGraph_ensureCPSNaturalLoops(DFGGraph *g)
{
    Dominators *dominators = DFGGraph_ensureCPSDominators(g);
    if (!g->cpsNaturalLoops)
        g->cpsNaturalLoops = NaturalLoops_new(g->arena, DFGGraph_ensureCPSCFG(g), dominators);
    return g->cpsNaturalLoops;
}

NaturalLoops *DFGGraph_ensureSSANaturalLoops(DFGGraph *g)
{
    require(g->form == DFG_SSA, "the loops of SSA were asked for in CPS");
    Dominators *dominators = DFGGraph_ensureSSADominators(g);
    if (!g->ssaNaturalLoops)
        g->ssaNaturalLoops = NaturalLoops_new(g->arena, &g->ssaCFG, dominators);
    return g->ssaNaturalLoops;
}

Dominators *DFGGraph_ensureBackwardsDominators(DFGGraph *g)
{
    require(g->form == DFG_SSA, "the backwards dominators were asked for in CPS");
    if (!g->backwardsDominators) {
        CFG backwards = BackwardsGraph_new(g->arena, &g->ssaCFG);
        g->backwardsDominators = Dominators_new(g->arena, &backwards);
    }
    return g->backwardsDominators;
}

DFGControlEquivalenceAnalysis *DFGGraph_ensureControlEquivalenceAnalysis(DFGGraph *g)
{
    require(g->form == DFG_SSA, "the control equivalence was asked for in CPS");
    if (!g->controlEquivalenceAnalysis) {
        DFGControlEquivalenceAnalysis *c = Arena_allocate(g->arena, sizeof *c);
        c->dominators = DFGGraph_ensureSSADominators(g);
        c->backwardsDominators = DFGGraph_ensureBackwardsDominators(g);
        g->controlEquivalenceAnalysis = c;
    }
    return g->controlEquivalenceAnalysis;
}

bool DFGControlEquivalenceAnalysis_dominatesEquivalently(const DFGControlEquivalenceAnalysis *c, const DFGBasicBlock *a, const DFGBasicBlock *b)
{
    return Dominators_dominates(c->dominators, a->index, b->index) && Dominators_dominates(c->backwardsDominators, SingleRootGraph_node(b->index), SingleRootGraph_node(a->index));
}

bool DFGControlEquivalenceAnalysis_areEquivalent(const DFGControlEquivalenceAnalysis *c, const DFGBasicBlock *a, const DFGBasicBlock *b)
{
    return DFGControlEquivalenceAnalysis_dominatesEquivalently(c, a, b) || DFGControlEquivalenceAnalysis_dominatesEquivalently(c, b, a);
}

/// `dominatorsFirst`: a block comes before all that it dominates; else behind them. Only with Options.validateGraph or validateGraphAtEachPhase.
static void validateOrder(DFGGraph *g, const NodeList *order, bool dominatorsFirst)
{
    if (!Options.validateGraph && !Options.validateGraphAtEachPhase)
        return;
    bool ssa = isInSSA(g);
    const Dominators *dominators = ssa ? DFGGraph_ensureSSADominators(g) : DFGGraph_ensureCPSDominators(g);
    uint32_t shift = ssa ? 0 : 1;
    Vector_for(order, i) {
        Vector_for(order, j) {
            if (i != j && Dominators_dominates(dominators, order->data[i] + shift, order->data[j] + shift))
                require(dominatorsFirst == (i < j), "an order of blocks breaks the order of dominators");
        }
    }
}

void DFGGraph_blocksInPreOrder(DFGGraph *g, NodeList *o)
{
    NodeList roots = rootsOf(g);
    o->size = 0;
    CFG_blocksInPreOrderFrom(g->arena, &g->ssaCFG, &roots, o);
    validateOrder(g, o, true);
}

void DFGGraph_blocksInPostOrder(DFGGraph *g, NodeList *o)
{
    NodeList roots = rootsOf(g);
    o->size = 0;
    CFG_blocksInPostOrderFrom(g->arena, &g->ssaCFG, &roots, o);
    validateOrder(g, o, false);
}

void DFGGraph_dethread(DFGGraph *g)
{
    if (g->form == DFG_LoadStore || g->form == DFG_SSA)
        return;
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->phis.size; i--;)
            block->phis.data[i]->children = (DFGAdjacencyList){ { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE } };
    }
    g->form = DFG_LoadStore;
}

static void forEachNode(DFGGraph *g, void (*each)(DFGNode *))
{
    Vector_for(&g->nodes, i) {
        if (g->nodes.data[i])
            each(g->nodes.data[i]);
    }
}

static void clearReplacement(DFGNode *node) { node->replacement = NULL; }
static void clearEpoch(DFGNode *node) { node->epoch = 0; }

void DFGGraph_clearReplacements(DFGGraph *g) { forEachNode(g, clearReplacement); }
void DFGGraph_clearEpochs(DFGGraph *g) { forEachNode(g, clearEpoch); }

void DFGGraph_initializeNodeOwners(DFGGraph *g)
{
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->phis, i)
            block->phis.data[i]->owner = block;
        Vector_for(&block->nodes, i)
            block->nodes.data[i]->owner = block;
    }
}

void DFGGraph_performSubstitution(DFGGraph *g, DFGNode *node)
{
    uint32_t count;
    DFGEdge *edges = DFGGraph_children(g, node, &count);
    for (uint32_t i = 0; i < count; i++) {
        if (!edges[i].word)
            continue;
        DFGNode *child = DFGEdge_node(edges[i]);
        if (child->replacement)
            edges[i] = DFGEdge_withNode(edges[i], child->replacement);
    }
}

static void compareAndSwap(DFGEdge *edge, const DFGNode *from, DFGNode *to)
{
    if (DFGEdge_node(*edge) == from)
        *edge = DFGEdge_withNode(*edge, to);
}

static void substitute(DFGGraph *g, DFGBasicBlock *b, uint32_t from, const DFGNode *old, DFGNode *by)
{
    for (uint32_t i = from; i < b->nodes.size; i++) {
        DFGNode *node = b->nodes.data[i];
        if (node->flags & NodeHasVarArgs) {
            for (uint32_t c = 0; c < node->children.list.count; c++) {
                DFGEdge *edge = DFGGraph_varArgChild(g, node, c);
                if (edge->word)
                    compareAndSwap(edge, old, by);
            }
            continue;
        }
        for (uint32_t c = 0; c < 3 && node->children.child[c].word; c++)
            compareAndSwap(&node->children.child[c], old, by);
    }
}

void DFGGraph_substituteGetLocal(DFGGraph *g, DFGBasicBlock *b, uint32_t from, DFGVariableAccessData *variable, DFGNode *by)
{
    uint64_t operand = DFGOperand_asBits(variable->operand);
    for (uint32_t i = from; i < b->nodes.size; i++) {
        DFGNode *node = b->nodes.data[i];
        if (node->op == DFG_SetLocal && DFGOperand_asBits(DFGNode_variableAccessData(node)->operand) == operand)
            return;
        if (node->op != DFG_GetLocal || DFGNode_variableAccessData(node) != variable)
            continue;
        substitute(g, b, i, node, by);
        DFGNode **tail = &b->variablesAtTail[DFGOperandCounts_operandIndex(g->operands, variable->operand)];
        if (*tail == node)
            *tail = by;
        return;
    }
}

static void *withRoomForOperands(DFGGraph *g, const void *old, DFGOperandCounts from, DFGOperandCounts to, size_t item)
{
    char *result = Arena_allocate(g->arena, DFGOperandCounts_numberOfOperands(to) * item);
    size_t untilTmps = (from.arguments + from.locals) * item;
    memcpy(result, old, untilTmps);
    memcpy(result + (to.arguments + to.locals) * item, (const char *)old + untilTmps, from.tmps * item);
    return result;
}

static void setOperandCounts(DFGGraph *g, DFGOperandCounts to)
{
    DFGOperandCounts from = g->operands;
    Vector_for(&g->blocks, i) {
        DFGBasicBlock *b = g->blocks.data[i];
        if (!b)
            continue;
        b->variablesAtHead = withRoomForOperands(g, b->variablesAtHead, from, to, sizeof *b->variablesAtHead);
        b->variablesAtTail = withRoomForOperands(g, b->variablesAtTail, from, to, sizeof *b->variablesAtTail);
        b->valuesAtHead = withRoomForOperands(g, b->valuesAtHead, from, to, sizeof *b->valuesAtHead);
        b->valuesAtTail = withRoomForOperands(g, b->valuesAtTail, from, to, sizeof *b->valuesAtTail);
        if (!b->intersectionOfPastValuesAtHead)
            continue;
        b->intersectionOfPastValuesAtHead = withRoomForOperands(g, b->intersectionOfPastValuesAtHead, from, to, sizeof *b->intersectionOfPastValuesAtHead);
        for (uint32_t local = from.locals; local < to.locals; local++)
            DFGAbstractValue_makeFullTop(&b->intersectionOfPastValuesAtHead[to.arguments + local]);
        for (uint32_t tmp = from.tmps; tmp < to.tmps; tmp++)
            DFGAbstractValue_makeFullTop(&b->intersectionOfPastValuesAtHead[to.arguments + to.locals + tmp]);
    }
    g->operands = to;
}

void DFGGraph_ensureLocals(DFGGraph *g, uint32_t locals)
{
    if (locals > g->operands.locals)
        setOperandCounts(g, (DFGOperandCounts){ g->operands.arguments, locals, g->operands.tmps });
}

void DFGGraph_ensureTmps(DFGGraph *g, uint32_t tmps)
{
    if (tmps > g->operands.tmps)
        setOperandCounts(g, (DFGOperandCounts){ g->operands.arguments, g->operands.locals, tmps });
}

DFGVariableAccessData *DFGGraph_addVariableAccessData(DFGGraph *g, DFGOperand operand)
{
    DFGVariableAccessData *v = Arena_allocate(g->arena, sizeof *v);
    v->operand = operand;
    v->machineLocal = InvalidVirtualRegister;
    v->doubleFormatState = EmptyDoubleFormatState;
    Vector_append(g->arena, &g->variableAccessData, v);
    return v;
}

DFGVariableAccessData *DFGVariableAccessData_find(DFGVariableAccessData *v)
{
    DFGVariableAccessData *root = v;
    while (root->parent)
        root = root->parent;
    if (root != v)
        v->parent = root;
    return root;
}

void DFGVariableAccessData_unify(DFGVariableAccessData *a, DFGVariableAccessData *b)
{
    a = DFGVariableAccessData_find(a);
    b = DFGVariableAccessData_find(b);
    if (a != b)
        a->parent = b;
}

bool DFGVariableAccessData_predict(DFGVariableAccessData *v, SpeculatedType more)
{
    v = DFGVariableAccessData_find(v);
    bool changed = mergeSpeculation(&v->prediction, more);
    if (changed)
        mergeSpeculation(&v->argumentAwarePrediction, v->prediction);
    return changed;
}

bool DFGVariableAccessData_mergeArgumentAwarePrediction(DFGVariableAccessData *v, SpeculatedType more)
{
    return mergeSpeculation(&DFGVariableAccessData_find(v)->argumentAwarePrediction, more);
}

bool DFGVariableAccessData_shouldUnboxIfPossible(DFGVariableAccessData *v) { return !v->shouldNeverUnbox && v->isProfitableToUnbox; }

bool DFGVariableAccessData_shouldUseDoubleFormat(DFGVariableAccessData *v)
{
    assert(!v->parent);
    bool doubleState = v->doubleFormatState == UsingDoubleFormat;
    assert(!(doubleState && v->shouldNeverUnbox));
    return doubleState && v->isProfitableToUnbox;
}

bool DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(DFGVariableAccessData *v)
{
    if (v->operand.kind == DFG_OPERAND_ARGUMENT)
        return false;
    SpeculatedType prediction = DFGVariableAccessData_find(v)->prediction;
    if (!isSubtypeSpeculation(prediction, SpecFullNumber))
        return false;
    if (isSubtypeSpeculation(prediction, SpecFullDouble))
        return true;
    if (v->flags & NodeBytecodeUsesAsInt)
        return false;
    return (double)v->votes[1] / (double)v->votes[0] >= Options.doubleVoteRatioForDoubleFormat;
}

static bool mergeDoubleFormatState(uint8_t *into, DFGDoubleFormatState state)
{
    DFGDoubleFormatState merged = *into == EmptyDoubleFormatState || *into == state ? state : state == EmptyDoubleFormatState ? (DFGDoubleFormatState)*into : CantUseDoubleFormat;
    if (merged == *into)
        return false;
    *into = merged;
    return true;
}

bool DFGVariableAccessData_mergeDoubleFormatState(DFGVariableAccessData *v, DFGDoubleFormatState state)
{
    return mergeDoubleFormatState(&DFGVariableAccessData_find(v)->doubleFormatState, state);
}

bool DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(DFGVariableAccessData *v)
{
    assert(!v->parent);
    if (v->operand.kind == DFG_OPERAND_ARGUMENT || v->shouldNeverUnbox || (v->flags & NodeBytecodePrefersArrayIndex))
        return mergeDoubleFormatState(&v->doubleFormatState, NotUsingDoubleFormat);
    if (v->doubleFormatState == CantUseDoubleFormat)
        return false;
    if (!DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(v))
        return mergeDoubleFormatState(&v->doubleFormatState, NotUsingDoubleFormat);
    return mergeDoubleFormatState(&v->doubleFormatState, UsingDoubleFormat);
}

bool DFGVariableAccessData_makePredictionForDoubleFormat(DFGVariableAccessData *v)
{
    assert(!v->parent);
    if (v->doubleFormatState != UsingDoubleFormat)
        return false;
    SpeculatedType type = v->prediction;
    if (type & ~SpecBytecodeNumber)
        type |= SpecDoublePureNaN;
    if (type & (SpecInt32Only | SpecInt52Any))
        type |= SpecAnyIntAsDouble;
    if (type == v->prediction)
        return false;
    v->prediction = type;
    return true;
}

static bool couldRepresentInt52(DFGVariableAccessData *v)
{
    return v->operand.kind != DFG_OPERAND_ARGUMENT && isSubtypeSpeculation(DFGVariableAccessData_find(v)->argumentAwarePrediction, SpecInt32Only | SpecInt52Any);
}

bool DFGVariableAccessData_couldRepresentInt52(DFGVariableAccessData *v) { return !v->shouldNeverUnbox && couldRepresentInt52(v); }

DFGFlushFormat DFGVariableAccessData_flushFormat(DFGVariableAccessData *v)
{
    assert(!v->parent);
    if (!DFGVariableAccessData_shouldUnboxIfPossible(v))
        return FlushedJSValue;
    if (DFGVariableAccessData_shouldUseDoubleFormat(v))
        return FlushedDouble;
    SpeculatedType prediction = v->argumentAwarePrediction;
    if (!prediction)
        return FlushedJSValue;
    if (isSubtypeSpeculation(prediction, SpecInt32Only))
        return FlushedInt32;
    if (couldRepresentInt52(v))
        return FlushedInt52;
    if (isSubtypeSpeculation(prediction, SpecCell))
        return FlushedCell;
    if (prediction == SpecBoolean)
        return FlushedBoolean;
    return FlushedJSValue;
}

DFGNodeFlags DFG_resultFor(DFGFlushFormat f)
{
    switch (f) {
    case DeadFlush: case FlushedJSValue: case FlushedCell: case ConflictingFlush: return NodeResultJS;
    case FlushedInt32: return NodeResultInt32;
    case FlushedInt52: return NodeResultInt52;
    case FlushedDouble: return NodeResultDouble;
    case FlushedBoolean: return NodeResultBoolean;
    }
    abort();
}

DFGUseKind DFG_useKindFor(DFGFlushFormat f)
{
    switch (f) {
    case DeadFlush: case FlushedJSValue: case ConflictingFlush: return UntypedUse;
    case FlushedCell: return CellUse;
    case FlushedInt32: return Int32Use;
    case FlushedInt52: return Int52RepUse;
    case FlushedDouble: return DoubleRepUse;
    case FlushedBoolean: return BooleanUse;
    }
    abort();
}

DFGUseKind DFG_uncheckedUseKindFor(DFGFlushFormat f)
{
    switch (f) {
    case DeadFlush: case FlushedJSValue: case ConflictingFlush: return UntypedUse;
    case FlushedCell: return KnownCellUse;
    case FlushedInt32: return KnownInt32Use;
    case FlushedInt52: return Int52RepUse;
    case FlushedDouble: return DoubleRepUse;
    case FlushedBoolean: return KnownBooleanUse;
    }
    abort();
}

SpeculatedType DFG_typeFilterForFlushFormat(DFGFlushFormat f) { return DFG_typeFilterFor(DFG_useKindFor(f)); }
