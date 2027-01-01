/// After dfg/DFGSSALoweringPhase.cpp of JavaScriptCore (two-clause BSD): takes the check of the bounds out of reads and writes of elements, as nodes of their own that GlobalCSE, LICM and the integer ranges can treat.
#include "DFGPhase.h"
#include "osr.h"

typedef struct SSALowering {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
    uint32_t nodeIndex;
    DFGNode *node;
    DFGArrayMode mode;
} SSALowering;

static DFGNode *insert(SSALowering *l, SpeculatedType type, DFGNodeType op, uint64_t info, DFGEdge a, DFGEdge b)
{
    return DFGInsertionSet_insertNode(&l->insertionSet, l->nodeIndex, type, op, l->node->origin, info, 0, a, b, DFG_NO_EDGE);
}
static DFGEdge child(const SSALowering *l, uint32_t i)
{
    return DFGNode_hasVarArgs(l->node) ? *DFGGraph_varArgChild(l->graph, l->node, i) : l->node->children.child[i];
}

/// The length of a buffer that can grow is read with a write to MiscFields, so nobody may leave behind it; the state for an exit is still whole, and this node says so.
static void insertExitOKBehindLength(SSALowering *l)
{
    if (l->mode.mayBeResizable)
        DFGInsertionSet_insertNode(&l->insertionSet, l->nodeIndex, SpecNone, DFG_ExitOK, DFGNodeOrigin_withExitOK(l->node->origin, true), 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}
static bool needsInt52Length(const SSALowering *l) { return l->mode.mayBeLargeTypedArray || DFGGraph_hasExitSite(l->graph, l->node->origin.semantic, ExitKind_Overflow); }

static DFGNode *insertLengthAsInt52(SSALowering *l, DFGEdge base, DFGEdge storage)
{
    DFGNode *length = insert(l, SpecInt52Any, DFG_GetTypedArrayLengthAsInt52, l->mode.word, base, storage);
    DFGNode_setResult(length, NodeResultInt52);
    insertExitOKBehindLength(l);
    return length;
}
static DFGNode *insertLength(SSALowering *l, DFGNodeType op, DFGEdge base, DFGEdge storage)
{
    DFGNode *length = insert(l, SpecInt32Only, op, l->mode.word, base, storage);
    insertExitOKBehindLength(l);
    return length;
}

/// Graph::copyVarargChildren leaves out the empty places, so the fifth child of a PutByVal is this check.
static void appendChild(SSALowering *l, DFGEdge last)
{
    DFGGraph *g = l->graph;
    const uint32_t first = g->varArgChildren.size;
    for (uint32_t i = 0; i < l->node->children.list.count; i++) {
        const DFGEdge edge = *DFGGraph_varArgChild(g, l->node, i);
        if (edge.word)
            Vector_append(g->arena, &g->varArgChildren, edge);
    }
    Vector_append(g->arena, &g->varArgChildren, last);
    l->node->children = (DFGAdjacencyList){ .list = { first, g->varArgChildren.size - first } };
}

static bool lowerBoundsCheck(SSALowering *l, DFGEdge base, DFGEdge index, DFGEdge storage)
{
    if (!DFGArrayMode_permitsBoundsCheckLowering(l->mode))
        return false;
    if (!DFGArrayMode_lengthNeedsStorage(l->mode))
        storage = DFG_NO_EDGE;
    if (l->mode.type == Array_String)
        DFGPhase_crash("SSA lowering", l->node, "the base of a text is a KnownStringUse");
    const DFGNodeType op = l->mode.type == Array_ArrayStorage || l->mode.type == Array_SlowPutArrayStorage ? DFG_GetVectorLength : DFG_GetArrayLength;
    const DFGEdge knownBase = DFGEdge_make(DFGEdge_node(base), KnownCellUse);
    DFGNode *checkInBounds;
    if (DFGArrayMode_isSomeTypedArrayView(l->mode) && needsInt52Length(l))
        checkInBounds = insert(l, SpecInt32Only, DFG_CheckInBoundsInt52, 0, index, DFGEdge_make(insertLengthAsInt52(l, knownBase, storage), Int52RepUse));
    else
        checkInBounds = insert(l, SpecInt32Only, DFG_CheckInBounds, 0, index, DFGEdge_make(insertLength(l, op, knownBase, storage), KnownInt32Use));
    appendChild(l, DFG_untypedEdge(checkInBounds));
    return true;
}

static void lowerStringBoundsCheck(SSALowering *l)
{
    if (!DFGArrayMode_isInBounds(l->mode))
        return;
    DFGNode *length = insert(l, SpecInt32Only, DFG_GetArrayLength, l->mode.word, DFGEdge_make(DFGNode_child(l->node, 0), KnownCellUse), DFG_NO_EDGE);
    DFGNode *checkInBounds = insert(l, SpecInt32Only, DFG_CheckInBounds, 0, l->node->children.child[1], DFGEdge_make(length, KnownInt32Use));
    l->node->children.child[2] = DFG_untypedEdge(checkInBounds);
}

/// A store out of bounds into a typed array does nothing: the generator compares by itself and only gets the length.
static void lowerPutByVal(SSALowering *l)
{
    const DFGEdge base = child(l, 0), storage = child(l, 3);
    if (lowerBoundsCheck(l, base, child(l, 1), storage))
        return;
    if (!DFGArrayMode_isSomeTypedArrayView(l->mode) || !DFGArrayMode_isOutOfBounds(l->mode))
        return;
    const DFGEdge length = needsInt52Length(l) ? DFGEdge_make(insertLengthAsInt52(l, base, storage), Int52RepUse) : DFGEdge_make(insertLength(l, DFG_GetArrayLength, base, storage), KnownInt32Use);
    *DFGGraph_varArgChild(l->graph, l->node, 4) = length;
}

/// numExtraAtomicsArgs: the operands between the index and the storage.
static uint32_t numExtraAtomicsArgs(const DFGNode *node) { return node->op == DFG_AtomicsLoad ? 0 : node->op == DFG_AtomicsCompareExchange ? 2 : 1; }

static void handleNode(SSALowering *l)
{
    switch ((uint32_t)l->node->op) {
    case DFG_AtomicsAdd:
    case DFG_AtomicsAnd:
    case DFG_AtomicsCompareExchange:
    case DFG_AtomicsExchange:
    case DFG_AtomicsLoad:
    case DFG_AtomicsOr:
    case DFG_AtomicsStore:
    case DFG_AtomicsSub:
    case DFG_AtomicsXor:
        l->mode = DFGNode_arrayMode(l->node);
        lowerBoundsCheck(l, child(l, 0), child(l, 1), child(l, 2 + numExtraAtomicsArgs(l->node)));
        break;
    case DFG_HasIndexedProperty:
    case DFG_EnumeratorGetByVal:
    case DFG_GetByVal:
        l->mode = DFGNode_arrayMode(l->node);
        lowerBoundsCheck(l, child(l, 0), child(l, 1), child(l, 2));
        break;
    case DFG_StringAt:
    case DFG_StringCharCodeAt:
    case DFG_StringCodePointAt:
        l->mode = DFGNode_arrayMode(l->node);
        lowerStringBoundsCheck(l);
        break;
    case DFG_PutByVal:
    case DFG_PutByValDirect:
        l->mode = DFGNode_arrayMode(l->node);
        lowerPutByVal(l);
        break;
    }
}

bool DFG_performSSALowering(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, "SSA lowering", "it runs in SSA only");
    SSALowering l = { .graph = g, .insertionSet = { .graph = g } };
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (l.nodeIndex = 0; l.nodeIndex < block->nodes.size; l.nodeIndex++) {
            l.node = block->nodes.data[l.nodeIndex];
            handleNode(&l);
        }
        DFGInsertionSet_execute(&l.insertionSet, block);
    }
    return true;
}
