/// After dfg/DFGLiveCatchVariablePreservationPhase.cpp of JavaScriptCore (two-clause BSD): within a `try`, all that its `catch` still reads has to lie in the frame wherever something can throw. So each such
/// variable gets a Flush in front of each new value and where the `try` ends. Runs once, right behind the parser.
#include "DFGPhase.h"
#include "code_block.h"

/// `inlineCallFrame`: the frame whose function owns the handler. A function merged into itself is several frames with one handler.
typedef struct CatchHandler { const HandlerInfo *info; InlineCallFrame *inlineCallFrame; } CatchHandler;

typedef struct LiveCatchVariablePreservation {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
    DFGBasicBlock *block;
    CatchHandler currentExceptionHandler, cachedHandlerResult;
    CodeOrigin cachedCodeOrigin;
    /// Both by operand. The variables are those that the block has named last.
    bool *liveAtCatchHead;
    DFGVariableAccessData **currentBlockAccessData;
} LiveCatchVariablePreservation;

static uint32_t indexOf(const LiveCatchVariablePreservation *p, DFGOperand o) { return DFGOperandCounts_operandIndex(p->graph->operands, o); }

#ifndef NDEBUG
/// Only for an assertion, and slow. False: on some way from the entrance to here nobody has written the operand, so a Flush would make it live at the head of a root.
static bool isValidFlushLocation(DFGGraph *g, DFGBasicBlock *block, uint32_t index, DFGOperand operand)
{
    Vector(DFGBasicBlock *) worklist = { 0 };
    BitVector seen = { 0 };
    for (;;) {
        bool isNamed = false;
        for (uint32_t i = index; i-- && !isNamed;)
            isNamed = DFGNode_hasVariableAccessData(block->nodes.data[i], g) && DFGOperand_isEqual(DFGNode_operand(block->nodes.data[i]), operand);
        if (!isNamed && !block->predecessors.size)
            return false;
        for (uint32_t i = isNamed ? 0 : block->predecessors.size; i--;) {
            DFGBasicBlock *predecessor = block->predecessors.data[i];
            if (BitVector_get(&seen, predecessor->index))
                continue;
            BitVector_set(g->arena, &seen, predecessor->index);
            Vector_append(g->arena, &worklist, predecessor);
        }
        if (!worklist.size)
            return true;
        block = Vector_takeLast(&worklist);
        index = block->nodes.size;
    }
}
#endif

static void noteLiveAtCatchHead(void *data, DFGOperand operand)
{
    LiveCatchVariablePreservation *p = data;
    p->liveAtCatchHead[indexOf(p, operand)] = true;
}

/// The handler that catches what is thrown at `origin`: in the function that it belongs to, or in one that this was merged into.
static CatchHandler catchHandler(LiveCatchVariablePreservation *p, CodeOrigin origin)
{
    assert(CodeOrigin_isSet(origin));
    if (CodeOrigin_isEqual(origin, p->cachedCodeOrigin))
        return p->cachedHandlerResult;
    p->cachedCodeOrigin = origin;
    p->cachedHandlerResult = (CatchHandler){ 0 };
    for (;; origin = origin.inlineCallFrame->directCaller) {
        const HandlerInfo *handler = CodeBlock_handlerForIndex(DFGGraph_baselineCodeBlockFor(p->graph, origin.inlineCallFrame), BytecodeIndex_offset(origin.bytecodeIndex));
        if (handler) {
            p->cachedHandlerResult = (CatchHandler){ handler, origin.inlineCallFrame };
            break;
        }
        if (!origin.inlineCallFrame)
            break;
    }
    return p->cachedHandlerResult;
}

static DFGVariableAccessData *accessDataFor(const LiveCatchVariablePreservation *p, DFGOperand operand)
{
    DFGVariableAccessData *current = p->currentBlockAccessData[indexOf(p, operand)];
    return current ? current : DFGGraph_addVariableAccessData(p->graph, operand);
}

static bool isWantedByCatch(const LiveCatchVariablePreservation *p, DFGOperand operand) { return operand.kind == DFG_OPERAND_ARGUMENT || p->liveAtCatchHead[indexOf(p, operand)]; }

static void insertFlush(LiveCatchVariablePreservation *p, uint32_t index, DFGNodeOrigin origin, DFGVariableAccessData *variable)
{
    assert(isValidFlushLocation(p->graph, p->block, index, variable->operand));
    DFGInsertionSet_insertNode(&p->insertionSet, index, SpecNone, DFG_Flush, origin, (uint64_t)(uintptr_t)variable, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}

static void flushOperand(LiveCatchVariablePreservation *p, DFGNodeOrigin origin, uint32_t index, DFGOperand operand)
{
    if (!isWantedByCatch(p, operand))
        return;
    DFGVariableAccessData *variable = accessDataFor(p, operand);
    p->currentBlockAccessData[indexOf(p, operand)] = variable;
    insertFlush(p, index, origin, variable);
}

/// Of the arguments only `this`: the parser flushes the others itself.
static void flushEverything(LiveCatchVariablePreservation *p, DFGNodeOrigin origin, uint32_t index)
{
    for (uint32_t local = 0; local < p->graph->operands.locals; local++)
        flushOperand(p, origin, index, (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)local });
    for (uint32_t tmp = 0; tmp < p->graph->operands.tmps; tmp++)
        flushOperand(p, origin, index, (DFGOperand){ DFG_OPERAND_TMP, (int32_t)tmp });
    flushOperand(p, origin, index, (DFGOperand){ DFG_OPERAND_ARGUMENT, 0 });
}

/// Only after the flush for the handler that is left: two ranges of try can lie side by side.
static void enterHandler(LiveCatchVariablePreservation *p, CatchHandler handler)
{
    const CatchHandler current = p->currentExceptionHandler;
    p->currentExceptionHandler = handler;
    if (!handler.info || (handler.info == current.info && handler.inlineCallFrame == current.inlineCallFrame))
        return;
    memset(p->liveAtCatchHead, 0, DFGOperandCounts_numberOfOperands(p->graph->operands) * sizeof *p->liveAtCatchHead);
    DFGGraph_forAllLocalsAndTmpsLiveInBytecode(p->graph, (CodeOrigin){ handler.inlineCallFrame, BytecodeIndex_make(handler.info->target, 0) }, noteLiveAtCatchHead, p);
}

static void handleBlockForTryCatch(LiveCatchVariablePreservation *p)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(p->graph->operands);
    memset(p->currentBlockAccessData, 0, operands * sizeof *p->currentBlockAccessData);
    memset(p->liveAtCatchHead, 0, operands * sizeof *p->liveAtCatchHead);
    p->currentExceptionHandler = p->cachedHandlerResult = (CatchHandler){ 0 };
    p->cachedCodeOrigin = (CodeOrigin){ NULL, invalidBytecodeIndex };
    Vector_for(&p->block->nodes, i) {
        const DFGNode *node = p->block->nodes.data[i];
        const CatchHandler handler = catchHandler(p, node->origin.semantic);
        if (p->currentExceptionHandler.info && handler.info != p->currentExceptionHandler.info)
            flushEverything(p, node->origin, i);
        enterHandler(p, handler);
        if (handler.info && (node->op == DFG_SetLocal || node->op == DFG_SetArgumentDefinitely || node->op == DFG_SetArgumentMaybe)) {
            DFGOperand operand = DFGNode_operand(node);
            if (isWantedByCatch(p, operand))
                insertFlush(p, i, node->origin, accessDataFor(p, operand));
        }
        if (DFGNode_hasVariableAccessData(node, p->graph))
            p->currentBlockAccessData[indexOf(p, DFGNode_operand(node))] = DFGNode_variableAccessData(node);
    }
    if (p->currentExceptionHandler.info)
        flushEverything(p, Vector_last(&p->block->nodes)->origin, p->block->nodes.size);
}

bool DFG_performLiveCatchVariablePreservation(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_LoadStore, "live catch variable preservation", "the graph is not in LoadStore");
    if (!g->hasExceptionHandlers)
        return false;
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    LiveCatchVariablePreservation p = { .graph = g, .insertionSet = { .graph = g } };
    p.liveAtCatchHead = Arena_allocate(g->arena, operands * sizeof *p.liveAtCatchHead);
    p.currentBlockAccessData = Arena_allocate(g->arena, operands * sizeof *p.currentBlockAccessData);
    Vector_for(&g->blocks, b) {
        p.block = g->blocks.data[b];
        if (!p.block || !p.block->isReachable)
            continue;
        handleBlockForTryCatch(&p);
        DFGInsertionSet_execute(&p.insertionSet, p.block);
    }
    return true;
}
