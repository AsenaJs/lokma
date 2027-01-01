/// After dfg/DFGCPSRethreadingPhase.cpp of JavaScriptCore (two-clause BSD): from LoadStore to ThreadedCPS. Afterwards each block knows for each operand what lives at its head and what happened to it last.
///
/// - Head: a Phi, or in a root one of the arguments of the function (SetArgumentDefinitely, SetArgumentMaybe).
/// - Tail: the last SetLocal, SetArgument... or GetLocal; a Flush or PhantomLocal only if nothing else touched the variable, a Phi if the block does not name it at all.
/// - Child of GetLocal: a Phi of this block or a SetArgumentDefinitely. Of PhantomLocal the same. Of Flush also a SetLocal or a SetArgumentMaybe.
/// - Children of a Phi: Phis of the same block, or from the blocks in front of it a SetLocal, a Phi or a SetArgument....
#include "DFGPhase.h"

static const char phaseName[] = "CPS rethreading";

typedef struct PhiStackEntry { DFGBasicBlock *block; uint32_t index; DFGNode *phi; } PhiStackEntry;
typedef Vector(PhiStackEntry) PhiStack;
typedef struct Rethreading {
    DFGGraph *graph;
    DFGBasicBlock *block;
    /// By DFGOperandKind.
    PhiStack phiStacks[3];
    Vector(DFGNode *) flushedLocalOpWorklist;
} Rethreading;

static void clearIsLoadedFrom(DFGGraph *g)
{
    Vector_for(&g->variableAccessData, i)
        g->variableAccessData.data[i]->isLoadedFrom = false;
}

/// False: the node is gone. The children of all that reads a variable are found anew.
static bool freeUnnecessaryNode(DFGGraph *g, DFGNode *node)
{
    if (node->op == DFG_GetLocal || node->op == DFG_Flush || node->op == DFG_PhantomLocal) {
        node->children.child[0] = DFG_NO_EDGE;
        return true;
    }
    if (node->op != DFG_Phantom)
        return true;
    if (!node->children.child[0].word) {
        DFGGraph_deleteNode(g, node);
        return false;
    }
    const DFGNode *child = DFGNode_child(node, 0);
    if (child->op == DFG_SetArgumentMaybe)
        DFGPhase_crash(phaseName, node, "a Phantom of a SetArgumentMaybe");
    if (child->op == DFG_Phi || child->op == DFG_SetArgumentDefinitely || child->op == DFG_SetLocal)
        DFGNode_convertPhantomToPhantomLocal(node);
    else
        assert(DFGNode_hasResult(child));
    return true;
}

static void freeUnnecessaryNodes(DFGGraph *g)
{
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        assert(block->isReachable);
        uint32_t to = 0;
        Vector_for(&block->nodes, from) {
            DFGNode *node = block->nodes.data[from];
            if (freeUnnecessaryNode(g, node))
                block->nodes.data[to++] = node;
        }
        Vector_shrink(&block->nodes, to);
        for (uint32_t i = block->phis.size; i--;)
            DFGGraph_deleteNode(g, block->phis.data[i]);
        Vector_shrink(&block->phis, 0);
    }
}

static DFGNode *addPhiSilently(DFGGraph *g, DFGBasicBlock *block, DFGNodeOrigin origin, DFGVariableAccessData *variable)
{
    DFGNode *phi = DFGGraph_addNode(g, DFG_Phi, origin, (uint64_t)(uintptr_t)variable, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    Vector_append(g->arena, &block->phis, phi);
    return phi;
}

/// A Phi whose children propagatePhis() still has to find.
static DFGNode *addPhi(Rethreading *r, DFGBasicBlock *block, DFGNodeOrigin origin, DFGVariableAccessData *variable, uint32_t index)
{
    DFGNode *phi = addPhiSilently(r->graph, block, origin, variable);
    Vector_append(r->graph->arena, &r->phiStacks[variable->operand.kind], (PhiStackEntry){ block, index, phi });
    return phi;
}

/// The first one in the block that asks for the variable.
static void beginWithPhi(Rethreading *r, DFGNode *node, DFGVariableAccessData *variable, uint32_t index)
{
    variable->isLoadedFrom = true;
    DFGNode *phi = addPhi(r, r->block, node->origin, variable, index);
    node->children.child[0] = DFG_untypedEdge(phi);
    r->block->variablesAtHead[index] = phi;
    r->block->variablesAtTail[index] = node;
}

static void canonicalizeGetLocal(Rethreading *r, DFGNode *node)
{
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    uint32_t index = DFGOperandCounts_operandIndex(r->graph->operands, variable->operand);
    assert(!node->children.child[0].word);
    DFGNode *other = r->block->variablesAtTail[index];
    if (!other) {
        beginWithPhi(r, node, variable, index);
        return;
    }
    assert(DFGNode_variableAccessData(other) == variable);
    if (other->op == DFG_Flush || other->op == DFG_PhantomLocal) {
        other = DFGNode_child(other, 0);
        if (other->op == DFG_Phi) {
            node->children.child[0] = DFG_untypedEdge(other);
            r->block->variablesAtTail[index] = node;
            return;
        }
        assert(other->op == DFG_SetLocal || other->op == DFG_SetArgumentDefinitely);
    }
    assert(DFGNode_variableAccessData(other) == variable);
    if (other->op == DFG_SetArgumentDefinitely) {
        variable->isLoadedFrom = true;
        node->children.child[0] = DFG_untypedEdge(other);
        r->block->variablesAtTail[index] = node;
        return;
    }
    if (other->op == DFG_GetLocal) {
        DFGNode_replaceWith(r->graph, node, other);
        return;
    }
    assert(other->op == DFG_SetLocal);
    DFGNode_replaceWith(r->graph, node, DFGNode_child(other, 0));
}

/// The tail stays what it is if somebody touched the variable before: CFA would be led astray by a Flush there that stands behind a GetLocal.
static void canonicalizeFlushOrPhantomLocal(Rethreading *r, DFGNode *node)
{
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    uint32_t index = DFGOperandCounts_operandIndex(r->graph->operands, variable->operand);
    assert(!node->children.child[0].word);
    DFGNode *other = r->block->variablesAtTail[index];
    if (!other) {
        beginWithPhi(r, node, variable, index);
        return;
    }
    assert(DFGNode_variableAccessData(other) == variable);
    if (other->op == DFG_Flush || other->op == DFG_PhantomLocal || other->op == DFG_GetLocal) {
        assert(other->children.child[0].word);
        other = DFGNode_child(other, 0);
    }
    assert(other->op == DFG_Phi || other->op == DFG_SetLocal || other->op == DFG_SetArgumentDefinitely || other->op == DFG_SetArgumentMaybe);
    if (node->op == DFG_PhantomLocal && other->op == DFG_SetLocal) {
        DFGNode_remove(r->graph, node);
        return;
    }
    variable->isLoadedFrom = true;
    node->children.child[0] = DFG_untypedEdge(other);
}

static void canonicalizeSet(Rethreading *r, DFGNode *node) { r->block->variablesAtTail[DFGOperandCounts_operandIndex(r->graph->operands, DFGNode_operand(node))] = node; }

static void canonicalizeLocalsInBlock(Rethreading *r)
{
    DFGBasicBlock *block = r->block;
    assert(block->isReachable);
    size_t bytes = DFGOperandCounts_numberOfOperands(r->graph->operands) * sizeof *block->variablesAtHead;
    if (bytes) {
        memset(block->variablesAtHead, 0, bytes);
        memset(block->variablesAtTail, 0, bytes);
    }
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        DFGGraph_performSubstitution(r->graph, node);
        if (node->op == DFG_GetLocal)
            canonicalizeGetLocal(r, node);
        else if (node->op == DFG_Flush || node->op == DFG_PhantomLocal)
            canonicalizeFlushOrPhantomLocal(r, node);
        else if (node->op == DFG_SetLocal || node->op == DFG_SetArgumentDefinitely || node->op == DFG_SetArgumentMaybe)
            canonicalizeSet(r, node);
    }
}

static void canonicalizeLocalsInBlocks(Rethreading *r)
{
    for (uint32_t b = r->graph->blocks.size; b--;) {
        r->block = r->graph->blocks.data[b];
        if (r->block)
            canonicalizeLocalsInBlock(r);
    }
    r->block = NULL;
}

/// A SetArgumentDefinitely begins the life of a value on the stack. Those of the function itself live from the head of the root on.
static void specialCaseArguments(DFGGraph *g)
{
    Vector_for(&g->rootToArguments, r) {
        DFGBasicBlock *entrypoint = g->rootToArguments.data[r].root;
        for (uint32_t i = g->operands.arguments; i--;) {
            assert(!entrypoint->variablesAtHead[i]);
            entrypoint->variablesAtHead[i] = g->rootToArguments.data[r].arguments[i];
        }
    }
}

/// What the block leaves behind for the variable. A block that does not name it gets a Phi of its own, which is worked on later.
static DFGNode *variableAtTailOf(Rethreading *r, DFGBasicBlock *predecessor, const DFGNode *phi, DFGVariableAccessData *variable, uint32_t index)
{
    DFGNode *result = predecessor->variablesAtTail[index];
    if (!result) {
        result = addPhi(r, predecessor, phi->origin, variable, index);
        predecessor->variablesAtTail[index] = result;
        predecessor->variablesAtHead[index] = result;
    } else if (result->op == DFG_GetLocal || result->op == DFG_PhantomLocal || result->op == DFG_Flush) {
        assert(DFGNode_variableAccessData(result) == DFGNode_variableAccessData(DFGNode_child(result, 0)));
        result = DFGNode_child(result, 0);
    }
    assert(result->op == DFG_SetLocal || result->op == DFG_Phi || result->op == DFG_SetArgumentDefinitely || result->op == DFG_SetArgumentMaybe);
    return result;
}

/// More than three: a new Phi in the same block takes over the three that are there, so the children are a tree.
static void addChildToPhi(DFGGraph *g, DFGBasicBlock *block, DFGNode *phi, DFGVariableAccessData *variable, DFGNode *child)
{
    for (uint32_t i = 0; i < 3; i++) {
        if (!phi->children.child[i].word) {
            phi->children.child[i] = DFG_untypedEdge(child);
            return;
        }
    }
    DFGNode *more = addPhiSilently(g, block, phi->origin, variable);
    more->children = phi->children;
    phi->children = DFGAdjacencyList_make(DFG_untypedEdge(more), DFG_untypedEdge(child), DFG_NO_EDGE);
}

static void propagatePhis(Rethreading *r, DFGOperandKind kind)
{
    PhiStack *stack = &r->phiStacks[kind];
    while (stack->size) {
        PhiStackEntry entry = Vector_takeLast(stack);
        DFGVariableAccessData *variable = DFGNode_variableAccessData(entry.phi);
        for (uint32_t i = entry.block->predecessors.size; i--;)
            addChildToPhi(r->graph, entry.block, entry.phi, variable, variableAtTailOf(r, entry.block->predecessors.data[i], entry.phi, variable, entry.index));
    }
}

static void addFlushedLocalOp(Rethreading *r, DFGNode *node)
{
    if (DFGNode_mergeFlags(node, NodeIsFlushed))
        Vector_append(r->graph->arena, &r->flushedLocalOpWorklist, node);
}

/// NodeIsFlushed on all that a Flush can get its value from.
static void computeIsFlushed(Rethreading *r)
{
    DFGGraph *g = r->graph;
    Vector_for(&g->nodes, i) {
        if (g->nodes.data[i])
            DFGNode_clearFlags(g->nodes.data[i], NodeIsFlushed);
    }
    for (uint32_t b = g->blocks.size; b--;) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->nodes.size; i--;) {
            if (block->nodes.data[i]->op == DFG_Flush)
                addFlushedLocalOp(r, block->nodes.data[i]);
        }
    }
    while (r->flushedLocalOpWorklist.size) {
        DFGNode *node = Vector_takeLast(&r->flushedLocalOpWorklist);
        if (node->op == DFG_SetLocal || node->op == DFG_SetArgumentDefinitely || node->op == DFG_SetArgumentMaybe)
            continue;
        if (node->op != DFG_Flush && node->op != DFG_Phi)
            DFGPhase_crash(phaseName, node, "it cannot stand in the graph of what is flushed");
        assert(node->flags & NodeIsFlushed);
        DFG_DO_TO_CHILDREN(g, node, edge)
            addFlushedLocalOp(r, DFGEdge_node(*edge));
    }
}

bool DFG_performCPSRethreading(DFGGraph *g)
{
    DFGPhase_require(g->refCountState == DFG_EverythingIsLive, phaseName, "the uses were counted already");
    if (g->form == DFG_ThreadedCPS)
        return false;
    Rethreading r = { .graph = g };
    clearIsLoadedFrom(g);
    freeUnnecessaryNodes(g);
    DFGGraph_clearReplacements(g);
    canonicalizeLocalsInBlocks(&r);
    specialCaseArguments(g);
    propagatePhis(&r, DFG_OPERAND_LOCAL);
    propagatePhis(&r, DFG_OPERAND_ARGUMENT);
    propagatePhis(&r, DFG_OPERAND_TMP);
    computeIsFlushed(&r);
    g->form = DFG_ThreadedCPS;
    return true;
}
