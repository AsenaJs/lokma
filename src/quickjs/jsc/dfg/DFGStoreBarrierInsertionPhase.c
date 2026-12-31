/// Which stores need a barrier for the collector: after dfg/DFGStoreBarrierInsertionPhase.cpp of JavaScriptCore (two-clause BSD).
///
/// Time is cut into epochs: each node that may collect begins a new one. An object that was born in this epoch, or that had a barrier in it, needs none for a store; all others do, unless the stored
/// value is surely no cell. An object that some store has put into the heap is reachable for a collector that runs beside the program, so it counts as old from then on. One that lies on the stack
/// alone counts as old once somebody reads the stack.
///
/// Fast, in CPS: each block for itself, what comes from outside is old. Global, in SSA behind CFA: over all blocks until nothing changes, and the abstract interpreter says what is surely no cell.
#include "DFGPhase.h"
#include "DFGPhiChildren.h"

enum { primordialEpoch, firstEpoch };
#define KEY(p) ((uint64_t)(uintptr_t)(p))
static const char *const phaseName = "store barrier insertion";

typedef struct StackEscape { DFGAbstractHeap heap; DFGNode *node; } StackEscape;
typedef struct Phase {
    DFGGraph *graph;
    bool isGlobal, isConverged;
    DFGInsertionSet insertionSet;
    uint32_t currentEpoch, nodeIndex;
    DFGNode *node;
    /// What the node that is looked at writes.
    bool wroteHeapOrStack;
    uint32_t numberOfPreciseStackWrites;
    DFGAbstractHeap preciseStackWrite;
    /// Objects of this epoch that lie in a place of the stack and nowhere else.
    Vector(StackEscape) potentialStackEscapes;
    /// Global only.
    Arena arena;
    DFGInPlaceAbstractState state;
    DFGPhiChildren phiChildren;
    /// By the number of the block: the nodes that may need a barrier there.
    HashSet *stateAtHead, *stateAtTail;
} Phase;

static bool reallyInsertBarriers(const Phase *p) { return !p->isGlobal || p->isConverged; }

static void insertBarrier(Phase *p, uint32_t nodeIndex, DFGEdge base)
{
    DFGEdge_node(base)->epoch = primordialEpoch;
    if (!reallyInsertBarriers(p))
        return;
    if (!DFG_isCell(DFGEdge_useKind(base)))
        DFGPhase_crash(phaseName, p->node, "a barrier for something that is no cell");
    DFGNodeOrigin origin = p->node->origin;
    if (DFG_clobbersExitState(p->graph, p->node))
        origin = DFGNodeOrigin_withExitOK(origin, false);
    DFGInsertionSet_insertNode(&p->insertionSet, nodeIndex, SpecNone, DFG_FencedStoreBarrier, origin, 0, 0, DFGEdge_withUseKind(base, KnownCellUse), DFG_NO_EDGE, DFG_NO_EDGE);
}

static void considerBarrier(Phase *p, DFGEdge base)
{
    if (DFGEdge_node(base)->epoch != p->currentEpoch)
        insertBarrier(p, p->nodeIndex + 1, base);
}

/// The empty value counts as a cell, as JSValue::isCell() has it in JavaScriptCore: a delete that writes it into the place gets its barrier.
static bool isSurelyNoCell(Phase *p, DFGEdge child)
{
    if (p->isGlobal)
        return !DFGAbstractInterpreter_needsTypeCheck(&p->state, child, ~SpecCell);
    const DFGNode *node = DFGEdge_node(child);
    if (DFGNode_hasConstant(node))
        return !JSValue_isCellOrEmpty(DFGNode_constant(node)->value);
    const DFGNodeFlags result = node->flags & NodeResultMask;
    return result == NodeResultNumber || result == NodeResultDouble || result == NodeResultInt32 || result == NodeResultInt52 || result == NodeResultBoolean;
}

static void considerBarrierFor(Phase *p, DFGEdge base, DFGEdge child)
{
    if (!isSurelyNoCell(p, child))
        considerBarrier(p, base);
}

static bool isKnownSlowPut(const Phase *p, const DFGNode *node) { return HashMap_find(&p->graph->slowPutByVal, KEY(node)); }
static bool isCellOrKnownCell(DFGEdge e) { return DFGEdge_useKind(e) == CellUse || DFGEdge_useKind(e) == KnownCellUse; }

static bool reallocatesStorage(const DFGMultiPutByOffsetData *data)
{
    Vector_for(&data->cases, i) {
        if (data->cases.data[i].reallocates)
            return true;
    }
    return false;
}

/// The barriers of one node. An operation in C has its own; these are for what the code does by itself.
static void considerNode(Phase *p)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    const DFGEdge *child = node->children.child;
    switch ((uint32_t)node->op) {
    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: {
        const uint8_t type = DFGArrayMode_modeForPut(DFGNode_arrayMode(node)).type;
        const DFGEdge base = *DFGGraph_varArgChild(g, node, 0);
        if (type == Array_Generic || type == Array_Float16Array || type == Array_BigInt64Array || type == Array_BigUint64Array) {
            if (!isKnownSlowPut(p, node) && isCellOrKnownCell(base))
                considerBarrier(p, base);
        } else if (type == Array_Contiguous || type == Array_ArrayStorage || type == Array_SlowPutArrayStorage)
            considerBarrierFor(p, base, *DFGGraph_varArgChild(g, node, 2));
        break;
    }
    case DFG_ArrayPush: {
        const uint8_t type = DFGNode_arrayMode(node).type;
        if (type != Array_Contiguous && type != Array_ArrayStorage && type != Array_SlowPutArrayStorage && type != Array_ForceExit)
            break;
        for (uint32_t i = 2; i < node->children.list.count; i++)
            considerBarrierFor(p, *DFGGraph_varArgChild(g, node, 1), *DFGGraph_varArgChild(g, node, i));
        break;
    }
    case DFG_ArrayUnshift:
        if (node->children.list.count == 3 && DFGNode_arrayMode(node).type == Array_Contiguous)
            considerBarrier(p, *DFGGraph_varArgChild(g, node, 1));
        break;
    case DFG_ArraySortCompact:
        considerBarrier(p, DFGEdge_make(node, KnownCellUse));
        break;
    case DFG_PutPrivateName:
        if (!isKnownSlowPut(p, node) && isCellOrKnownCell(child[0]))
            considerBarrier(p, child[0]);
        break;
    case DFG_ArraySortCommit: case DFG_PutPrivateNameById: case DFG_SetPrivateBrand: case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutStructure: case DFG_PutByIdMegamorphic:
    case DFG_RegExpTestInline: case DFG_MultiDeleteByOffset: case DFG_NukeStructureAndSetButterfly:
        considerBarrier(p, child[0]);
        break;
    case DFG_DeleteById: case DFG_DeleteByVal:
        if (DFG_isCell(DFGEdge_useKind(child[0])))
            considerBarrier(p, child[0]);
        break;
    case DFG_RecordRegExpCachedResult: case DFG_EnumeratorPutByVal: case DFG_PutByValMegamorphic:
        considerBarrier(p, *DFGGraph_varArgChild(g, node, 0));
        break;
    case DFG_PutClosureVar: case DFG_PutToArguments: case DFG_SetRegExpObjectLastIndex: case DFG_PutInternalField: case DFG_PutGlobalVariable: case DFG_SetFunctionName:
        considerBarrierFor(p, child[0], child[1]);
        break;
    case DFG_PerformPromiseThenOneHandler:
        considerBarrierFor(p, child[0], child[1]);
        considerBarrierFor(p, child[0], child[2]);
        break;
    case DFG_PutCellButterflySlot:
        considerBarrierFor(p, child[0], child[2]);
        break;
    case DFG_MultiPutByOffset:
        if (reallocatesStorage(DFGNode_multiPutByOffsetData(node)))
            p->currentEpoch++;
        considerBarrier(p, child[0]);
        break;
    case DFG_PutByOffset:
        considerBarrierFor(p, child[1], child[2]);
        break;
    }
}

/// True for a node whose result is an object that nobody but the code has seen: no collection can begin between its birth and the next node that may collect. NewTypedArray and NewTypedArrayBuffer are
/// not among them: they can collect when the cell is there already.
static bool givesNewObject(const DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSize: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer:
    case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewRegExp: case DFG_NewRegExpUntyped: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_NewSymbol: case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly: case DFG_MaterializeCreateActivation: case DFG_MakeRope:
    case DFG_MakeAtomString: case DFG_CreateActivation: case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_NewFunction:
    case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage:
        return true;
    }
    return false;
}

static void setEpochOfResult(Phase *p)
{
    DFGNode *node = p->node;
    if (node->op == DFG_Upsilon)
        DFGNode_phi(node)->epoch = primordialEpoch;
    node->epoch = givesNewObject(node) ? p->currentEpoch : primordialEpoch;
}

static void makePrimordial(void *data, DFGNode *node)
{
    (void)data;
    node->epoch = primordialEpoch;
}
static void escape(Phase *p, DFGNode *node)
{
    if (p->isGlobal)
        DFGPhiChildren_forAllTransitiveIncomingValues(&p->phiChildren, node, makePrimordial, NULL);
    else
        node->epoch = primordialEpoch;
}
static void escapeChild(Phase *p, DFGEdge e)
{
    if (e.word)
        escape(p, DFGEdge_node(e));
}
static void escapeAllChildren(Phase *p)
{
    DFG_DO_TO_CHILDREN(p->graph, p->node, edge)
        escape(p, DFGEdge_node(*edge));
}

/// Whoever reads the stack may be a function that puts what it finds into the heap.
static void noteRead(void *data, DFGAbstractHeap heap)
{
    Phase *p = data;
    if (!DFGAbstractHeap_overlaps(heap, (DFGAbstractHeap){ .kind = AbstractHeap_Stack, .isTop = true }))
        return;
    uint32_t to = 0;
    Vector_for(&p->potentialStackEscapes, i) {
        const StackEscape entry = p->potentialStackEscapes.data[i];
        if (DFGAbstractHeap_overlaps(entry.heap, heap))
            escape(p, entry.node);
        else
            p->potentialStackEscapes.data[to++] = entry;
    }
    Vector_shrink(&p->potentialStackEscapes, to);
}

static void noteWrite(void *data, DFGAbstractHeap heap)
{
    Phase *p = data;
    p->wroteHeapOrStack |= DFGAbstractHeap_overlaps(heap, (DFGAbstractHeap){ .kind = AbstractHeap_Heap, .isTop = true })
        || DFGAbstractHeap_overlaps(heap, (DFGAbstractHeap){ .kind = AbstractHeap_Stack, .isTop = true });
    if (heap.kind == AbstractHeap_Stack && !heap.isTop) {
        p->numberOfPreciseStackWrites++;
        p->preciseStackWrite = heap;
    }
}

static void escapeToTheStack(Phase *p, DFGNode *node)
{
    if (node->epoch != p->currentEpoch)
        return;
    DFGPhase_require(p->numberOfPreciseStackWrites == 1, phaseName, "a store into a variable writes one place of the stack");
    Vector_for(&p->potentialStackEscapes, i) {
        StackEscape *entry = &p->potentialStackEscapes.data[i];
        if (entry->heap.payload == p->preciseStackWrite.payload) {
            entry->node = node;
            return;
        }
    }
    Vector_append(p->graph->arena, &p->potentialStackEscapes, (StackEscape){ p->preciseStackWrite, node });
}

/// An object that a store has put into the heap can be found and marked by the collector at any moment, so from here on its own stores need barriers, although it was born in this epoch.
static void noteEscapes(Phase *p)
{
    DFGNode *node = p->node;
    const DFGEdge *child = node->children.child;
    p->wroteHeapOrStack = false;
    p->numberOfPreciseStackWrites = 0;
    const DFGClobberizeVisitor visitor = { .data = p, .read = noteRead, .write = noteWrite };
    DFG_clobberize(p->graph, node, &visitor);
    if (!p->wroteHeapOrStack)
        return;
    switch ((uint32_t)node->op) {
    case DFG_PutStructure: case DFG_MultiDeleteByOffset:
        return;
    case DFG_PutInternalField: case DFG_MultiPutByOffset: case DFG_PutClosureVar: case DFG_NukeStructureAndSetButterfly:
        escapeChild(p, child[1]);
        return;
    case DFG_PutByOffset:
        escapeChild(p, child[2]);
        return;
    case DFG_PutByValDirectResolved:
        if (!DFGArrayMode_isSpecific(DFGNode_arrayMode(node)))
            break;
        escapeChild(p, *DFGGraph_varArgChild(p->graph, node, 2));
        return;
    case DFG_PerformPromiseThenOneHandler:
        escapeChild(p, child[1]);
        escapeChild(p, child[2]);
        return;
    case DFG_SetLocal: case DFG_PutStack:
        escapeToTheStack(p, DFGEdge_node(child[0]));
        return;
    }
    escapeAllChildren(p);
}

/// False if the end of the block is not reached.
static bool handleBlock(Phase *p, DFGBasicBlock *block)
{
    p->currentEpoch = firstEpoch;
    if (p->isGlobal) {
        if (!block->cfaHasVisited)
            return false;
        DFGInPlaceAbstractState_beginBasicBlock(&p->state, block);
        Vector_for(&block->ssa->liveAtHead, i) {
            const DFGNodeFlowProjection live = block->ssa->liveAtHead.data[i];
            if (DFGNodeFlowProjection_isShadow(live))
                continue;
            DFGNode *node = DFGNodeFlowProjection_node(live);
            node->epoch = HashSet_contains(&p->stateAtHead[block->index], KEY(node)) ? primordialEpoch : p->currentEpoch;
        }
    }
    bool result = true;
    Vector_shrink(&p->potentialStackEscapes, 0);
    for (p->nodeIndex = 0; p->nodeIndex < block->nodes.size; p->nodeIndex++) {
        p->node = block->nodes.data[p->nodeIndex];
        if (p->isGlobal) {
            DFGAbstractInterpreter_startExecuting(&p->state);
            DFGAbstractInterpreter_executeEdges(&p->state, p->node);
        }
        considerNode(p);
        if (DFG_doesGC(p->graph, p->node)) {
            p->currentEpoch++;
            Vector_shrink(&p->potentialStackEscapes, 0);
        }
        setEpochOfResult(p);
        noteEscapes(p);
        if (p->isGlobal && !DFGAbstractInterpreter_executeEffects(&p->state, p->nodeIndex, p->node)) {
            result = false;
            break;
        }
    }
    Vector_for(&p->potentialStackEscapes, i)
        escape(p, p->potentialStackEscapes.data[i].node);
    Vector_shrink(&p->potentialStackEscapes, 0);
    if (p->isGlobal)
        DFGInPlaceAbstractState_reset(&p->state);
    if (reallyInsertBarriers(p))
        DFGInsertionSet_execute(&p->insertionSet, block);
    return result;
}

bool DFG_performFastStoreBarrierInsertion(DFGGraph *g)
{
    DFGPhase_require(g->form != DFG_SSA, phaseName, "the fast one is for CPS");
    Phase p = { .graph = g, .insertionSet = { .graph = g } };
    DFGGraph_clearEpochs(g);
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            handleBlock(&p, g->blocks.data[b]);
    }
    return true;
}

/// What lives at the end and is older than the epoch there may need a barrier in the blocks behind. The sets only grow. True if this one did.
static bool growStateAtTail(Phase *p, const DFGBasicBlock *block)
{
    bool changed = false;
    Vector_for(&block->ssa->liveAtTail, i) {
        const DFGNodeFlowProjection live = block->ssa->liveAtTail.data[i];
        if (!DFGNodeFlowProjection_isShadow(live) && DFGNodeFlowProjection_node(live)->epoch != p->currentEpoch)
            changed |= HashSet_add(&p->arena, &p->stateAtTail[block->index], KEY(DFGNodeFlowProjection_node(live)));
    }
    return changed;
}

bool DFG_performGlobalStoreBarrierInsertion(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "the global one is for SSA");
    Phase p = { .graph = g, .isGlobal = true, .insertionSet = { .graph = g } };
    Arena_begin(&p.arena);
    DFGInPlaceAbstractState_init(&p.state, g);
    DFGPhiChildren_init(&p.phiChildren, &p.arena, g);
    p.stateAtHead = Arena_allocate(&p.arena, g->blocks.size * sizeof *p.stateAtHead);
    p.stateAtTail = Arena_allocate(&p.arena, g->blocks.size * sizeof *p.stateAtTail);
    NodeList postOrder = { 0 };
    DFGGraph_blocksInPostOrder(g, &postOrder);
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t i = postOrder.size; i--;) {
            DFGBasicBlock *block = g->blocks.data[postOrder.data[i]];
            if (!handleBlock(&p, block) || !growStateAtTail(&p, block))
                continue;
            changed = true;
            const HashSet *tail = &p.stateAtTail[block->index];
            for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(block); s++) {
                for (uint32_t k = 0; k < tail->size; k++)
                    HashSet_add(&p.arena, &p.stateAtHead[(*DFGBasicBlock_successor(block, s))->index], tail->entries[k].key);
            }
        }
    }
    p.isConverged = true;
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            handleBlock(&p, g->blocks.data[b]);
    }
    DFGInPlaceAbstractState_end(&p.state);
    Arena_end(&p.arena);
    return true;
}
