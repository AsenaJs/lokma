/// See DFGArgumentsUtilities.h; after dfg/DFGArgumentsUtilities.cpp of JavaScriptCore (two-clause BSD).
#include "DFGPhase.h"
#include "DFGArgumentsUtilities.h"

bool DFG_argumentsOfFrameInvolveStackSlot(const InlineCallFrame *frame, DFGOperand operand)
{
    if (operand.kind == DFG_OPERAND_TMP)
        return false;
    const VirtualRegister r = DFGOperand_virtualRegister(operand);
    if (!frame)
        return VirtualRegister_isArgument(r) ? r != CallFrameSlot_thisArgument : r >= 0 && r < CallFrameSlot_thisArgument;
    if (frame->isClosureCall && r == frame->stackOffset + CallFrameSlot_callee)
        return true;
    if (InlineCallFrame_isVarargs(frame) && r == frame->stackOffset + CallFrameSlot_argumentCountIncludingThis)
        return true;
    const VirtualRegister start = frame->stackOffset + CallFrameSlot_firstArgument;
    return r >= start && r < start + (VirtualRegister)frame->argumentCountIncludingThis - 1;
}
bool DFG_argumentsInvolveStackSlot(const DFGNode *candidate, DFGOperand operand) { return DFG_argumentsOfFrameInvolveStackSlot(candidate->origin.semantic.inlineCallFrame, operand); }

static DFGNode *insertInt32(DFGInsertionSet *set, uint32_t at, DFGNodeOrigin origin, uint32_t value) { return DFGInsertionSet_insertConstant(set, at, origin, JSValue_fromInt32((int32_t)value), DFG_JSConstant); }
static DFGNode *insertSum(DFGInsertionSet *set, uint32_t at, DFGNodeOrigin origin, DFGNode *a, DFGNode *b)
{
    return DFGInsertionSet_insertNode(set, at, SpecInt32Only, DFG_ArithAdd, origin, ArithMode_CheckOverflow, 0, DFGEdge_make(a, Int32Use), DFGEdge_make(b, Int32Use), DFG_NO_EDGE);
}
DFGNode *DFG_emitCodeToGetArgumentsArrayLength(DFGInsertionSet *set, DFGNode *arguments, uint32_t at, DFGNodeOrigin origin, bool addThis)
{
    DFGGraph *g = set->graph;
    uint32_t skipped = 0;
    switch (arguments->op) {
    case DFG_PhantomSpread:
        return DFG_emitCodeToGetArgumentsArrayLength(set, DFGNode_child(arguments, 0), at, origin, addThis);
    case DFG_PhantomNewArrayWithSpread: {
        uint32_t single = addThis;
        DFGNode *sum = NULL;
        for (uint32_t i = 0; i < arguments->children.list.count; i++) {
            if (!BitVector_get((const BitVector *)(uintptr_t)arguments->opInfo, i)) {
                single++;
                continue;
            }
            const DFGNode *spread = DFGEdge_node(*DFGGraph_varArgChild(g, arguments, i));
            DFGNode *source = DFGNode_child(spread, 0);
            DFGPhase_require(spread->op == DFG_PhantomSpread && (source->op == DFG_PhantomCreateRest || source->op == DFG_PhantomNewArrayBuffer), "arguments", "what is spread is not made either");
            DFGNode *length = DFG_emitCodeToGetArgumentsArrayLength(set, source, at, origin, false);
            sum = sum ? insertSum(set, at, origin, sum, length) : length;
        }
        if (sum && !single)
            return sum;
        DFGNode *rest = insertInt32(set, at, origin, single);
        return sum ? insertSum(set, at, origin, sum, rest) : rest;
    }
    case DFG_NewArrayBuffer: case DFG_PhantomNewArrayBuffer:
        return insertInt32(set, at, origin, ((const JSCellButterfly *)JSValue_asCell(DFGNode_cellOperand(arguments)->value))->header.publicLength + addThis);
    case DFG_CreateRest: case DFG_PhantomCreateRest:
        skipped = (uint32_t)arguments->opInfo;
        break;
    case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_PhantomDirectArguments: case DFG_PhantomClonedArguments:
        break;
    }
    InlineCallFrame *frame = arguments->origin.semantic.inlineCallFrame;
    if (frame && !InlineCallFrame_isVarargs(frame)) {
        const uint32_t size = frame->argumentCountIncludingThis - !addThis;
        return insertInt32(set, at, origin, size >= skipped ? size - skipped : 0);
    }
    DFGNode *count = DFGInsertionSet_insertNode(set, at, SpecInt32Only, DFG_GetArgumentCountIncludingThis, origin, (uintptr_t)frame, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    DFGNode *less = insertInt32(set, at, origin, skipped + !addThis);
    DFGNode *result = DFGInsertionSet_insertNode(set, at, SpecInt32Only, DFG_ArithSub, origin, ArithMode_Unchecked, 0, DFGEdge_make(count, Int32Use), DFGEdge_make(less, Int32Use), DFG_NO_EDGE);
    if (!skipped)
        return result;
    const DFGEdge zero = DFGEdge_make(insertInt32(set, at, origin, addThis), Int32Use);
    const uint32_t first = g->varArgChildren.size;
    Vector_append(g->arena, &g->varArgChildren, DFGEdge_make(result, Int32Use));
    Vector_append(g->arena, &g->varArgChildren, zero);
    result = DFGGraph_addVarArgNode(g, DFG_ArithMax, origin, 0, 0, first, 2);
    result->prediction = SpecInt32Only;
    DFGNode_setResult(result, NodeResultInt32);
    DFGInsertionSet_insert(set, at, result);
    return result;
}
