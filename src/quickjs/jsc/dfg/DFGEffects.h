/// Shared declarations and inline helpers for DFG effect analysis and common subexpression elimination.
#ifndef DFG_EFFECTS_H
#define DFG_EFFECTS_H
#include "dfg_abstract.h"
#include "plan.h"
#include "watch.h"

/// Plan::isFTL. A graph without a plan, in a test, is one of the DFG.
static inline bool DFG_isFTL(const DFGGraph *g) { return g->plan && (g->plan->mode == JITCompilationMode_FTL || g->plan->mode == JITCompilationMode_FTLForOSREntry); }
/// The realm of the function that a node comes from, NULL in a graph without code.
static inline JSGlobalObject *DFG_globalObjectFor(const DFGGraph *g, const DFGNode *node)
{
    const CodeBlock *code = DFGGraph_baselineCodeBlockFor(g, node->origin.semantic.inlineCallFrame);
    return code ? code->globalObject : NULL;
}
static inline DFGUseKind DFG_childUseKind(const DFGNode *node, int i) { return DFGEdge_useKind(node->children.child[i]); }
static inline bool DFG_isBinaryUseKind(const DFGNode *node, DFGUseKind left, DFGUseKind right) { return DFG_childUseKind(node, 0) == left && DFG_childUseKind(node, 1) == right; }
static inline bool DFG_isSymmetricBinaryUseKind(const DFGNode *node, DFGUseKind a, DFGUseKind b) { return DFG_isBinaryUseKind(node, a, b) || DFG_isBinaryUseKind(node, b, a); }
static inline bool DFG_isOutOfBounds(DFGArrayMode m) { return m.speculation == Array_OutOfBounds || m.speculation == Array_OutOfBoundsSaneChain; }
/// ArrayMode::modeForPut.
static inline DFGArrayMode DFG_modeForPut(DFGArrayMode m)
{
    if (m.type == Array_String || m.type == Array_DirectArguments || m.type == Array_ScopedArguments)
        return (DFGArrayMode){ .type = Array_Generic, .arrayClass = Array_NonArray, .speculation = Array_InBounds, .conversion = Array_AsIs, .action = Array_Write };
    return m;
}
bool DFG_reallocatesStorage(const DFGMultiPutByOffsetData *data);
/// The node itself, not its shadow.
static inline DFGNodeFlowProjection DFG_flowProjection(DFGNode *node) { return (DFGNodeFlowProjection){ (uintptr_t)node }; }
/// mayExit(graph, node, AtTailAbstractState): would it leave at the place that the state describes. For LICM; belongs beside DFG_mayExit() in dfg_abstract.h.
DFGExitMode DFG_mayExitAtState(DFGGraph *g, DFGNode *node, DFGInPlaceAbstractState *state);
/// LazyNode(Node *), the hash and the equality of PureValue and HeapLocation.
DFGLazyNode DFGLazyNode_make(DFGNode *node);
uint64_t DFGPureValue_hash(const DFGPureValue *v), DFGHeapLocation_hash(const DFGHeapLocation *l);
bool DFGPureValue_equal(const DFGPureValue *a, const DFGPureValue *b), DFGHeapLocation_equal(const DFGHeapLocation *a, const DFGHeapLocation *b);
#endif
