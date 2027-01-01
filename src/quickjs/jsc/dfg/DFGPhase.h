/// What the phases on CPS share, after dfg/DFGPhase.h, DFGBranchDirection.h and bytecode/Operands.h of JavaScriptCore (two-clause BSD).
#ifndef DFG_PHASE_H
#define DFG_PHASE_H
#include "dfg_phases.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

/// DFG_CRASH and RELEASE_ASSERT of a phase: also in a release.
static inline _Noreturn void DFGPhase_crash(const char *phase, const DFGNode *node, const char *why)
{
    if (node)
        fprintf(stderr, "lokma: DFG %s: D@%u %s: %s\n", phase, node->index, DFG_nodeNames[node->op], why);
    else
        fprintf(stderr, "lokma: DFG %s: %s\n", phase, why);
    abort();
}
static inline void DFGPhase_require(bool holds, const char *phase, const char *rule)
{
    if (!holds)
        DFGPhase_crash(phase, NULL, rule);
}

static inline DFGNode *DFGNode_child(const DFGNode *node, uint32_t i) { return DFGEdge_node(node->children.child[i]); }
static inline bool DFGNode_shouldGenerate(const DFGNode *node) { return node->refCount; }
static inline bool DFGNode_mustGenerate(const DFGNode *node) { return node->flags & NodeMustGenerate; }
static inline bool DFGNode_hasResult(const DFGNode *node) { return node->flags & NodeResultMask; }
/// Only for a node with a DFGVariableAccessData: Node::operand().
static inline DFGOperand DFGNode_operand(const DFGNode *node) { return DFGNode_variableAccessData(node)->operand; }
static inline DFGAdjacencyList DFGAdjacencyList_make(DFGEdge a, DFGEdge b, DFGEdge c) { return (DFGAdjacencyList){ { a, b, c } }; }
static inline DFGEdge DFG_untypedEdge(DFGNode *node) { return DFGEdge_make(node, UntypedUse); }
/// Whether a node whose only work is to check has nothing left to check: a Phantom, a Check, or a CheckVarargs.
static inline bool DFG_hasNoChildren(DFGGraph *g, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(g, node, edge)
        return false;
    return true;
}

static inline bool DFGOperand_isEqual(DFGOperand a, DFGOperand b) { return a.kind == b.kind && a.value == b.value; }
/// Operands::operandForIndex.
static inline DFGOperand DFGOperandCounts_operandForIndex(DFGOperandCounts c, uint32_t i)
{
    if (i < c.arguments)
        return (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)i };
    i -= c.arguments;
    return i < c.locals ? (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)i } : (DFGOperand){ DFG_OPERAND_TMP, (int32_t)(i - c.locals) };
}
/// Operand(VirtualRegister) and back; a temporary has no register.
static inline DFGOperand DFGOperand_fromVirtualRegister(VirtualRegister r)
{
    return VirtualRegister_isLocal(r) ? (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)VirtualRegister_toLocal(r) } : (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)VirtualRegister_toArgument(r) };
}
static inline VirtualRegister DFGOperand_virtualRegister(DFGOperand o)
{
    assert(o.kind != DFG_OPERAND_TMP);
    return o.kind == DFG_OPERAND_ARGUMENT ? virtualRegisterForArgumentIncludingThis((uint32_t)o.value) : virtualRegisterForLocal((uint32_t)o.value);
}
/// The key of LazyOperandValueProfile: a register, or INT32_MIN and the number of a temporary.
static inline int32_t DFGOperand_profileKey(DFGOperand o) { return o.kind == DFG_OPERAND_TMP ? INT32_MIN + o.value : DFGOperand_virtualRegister(o); }
static inline bool CodeOrigin_isEqual(CodeOrigin a, CodeOrigin b) { return a.bytecodeIndex == b.bytecodeIndex && a.inlineCallFrame == b.inlineCallFrame; }
#endif
