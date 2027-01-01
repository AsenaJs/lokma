/// After dfg/DFGLoopUnrollingPhase.cpp of JavaScriptCore (two-clause BSD): copies the body of small innermost loops. A loop is only taken if it has one way in, one tail that is also its only way out, and a variable
/// that starts in front of it and goes by a constant step in the tail.
///
/// - Whole, if both ends are constants: one copy for each turn, in a row, without conditions.
/// - In parts otherwise: `maxPartialLoopUnrollingIterationCount` bodies, each with its condition, and the last goes back to the first.
///
/// The names of a loop: `for (i = initialValue; condition(i, operand); i = update(i, updateValue))`. Blocks that only stand on an edge (jump pads) do not count when its shape is looked at.
#include "DFGCloneHelper.h"
#include "options.h"

static const char phaseName[] = "loop unrolling";
/// The row maxNumericHotLoopSize of OptionsList.h, which options.h has not got yet.
enum { maxNumericHotLoopSize = 225 };

typedef Vector(DFGBasicBlock *) PredecessorList;
typedef struct Int32OrNode { bool isConstant; int32_t constant; } Int32OrNode;
typedef struct LoopData {
    DFGGraph *graph;
    const NaturalLoop *loop;
    DFGBasicBlock *header, *preHeader, *tail, *next;
    const DFGNode *inductionVariable, *update;
    Int32OrNode initialValue, operand;
    int32_t updateValue;
    uint32_t iterationCount;
    bool shouldInvertCondition;
    uint32_t nonJumpPadBlockCount, materialNodeCount, putByValCount, getByValCount, numericComputationCount, localAccessCount;
} LoopData;
typedef struct LoopUnrolling { DFGGraph *graph; DFGCloneHelper cloneHelper; HashSet unrolledLoopHeaders; } LoopUnrolling;
typedef struct LoopWithDepth { const NaturalLoop *loop; int32_t depth; } LoopWithDepth;

static DFGBasicBlock *loopBody(const LoopData *d, uint32_t i) { return d->graph->blocks.data[SingleRootGraph_block(d->loop->body.data[i])]; }
static bool contains(const LoopData *d, const DFGBasicBlock *b) { return NaturalLoop_contains(d->loop, SingleRootGraph_node(b->index)); }
static bool dominates(const DFGGraph *g, const DFGBasicBlock *a, const DFGBasicBlock *b) { return Dominators_dominates(g->cpsDominators, SingleRootGraph_node(a->index), SingleRootGraph_node(b->index)); }
static bool shouldFullyUnroll(const LoopData *d) { return d->operand.isConstant && d->initialValue.isConstant; }
static DFGBasicBlock **loopTarget(const LoopData *d, DFGBasicBlock *tail) { return DFGBasicBlock_successor(tail, d->shouldInvertCondition); }
static DFGBasicBlock **exitTarget(const LoopData *d, DFGBasicBlock *tail) { return DFGBasicBlock_successor(tail, !d->shouldInvertCondition); }
static bool isInductionVariable(const LoopData *d, const DFGNode *node) { return DFGOperand_isEqual(DFGNode_operand(node), DFGNode_operand(d->inductionVariable)); }
static double ratio(const LoopData *d, uint32_t count) { return d->materialNodeCount ? (double)count / d->materialNodeCount : 0; }
static uint32_t generalUnrollSizeLimit(const LoopData *d) { return shouldFullyUnroll(d) ? Options.maxLoopUnrollingBodyNodeSize : Options.maxPartialLoopUnrollingBodyNodeSize; }
static uint32_t maxAllowedUnrollSize(const LoopData *d) { return generalUnrollSizeLimit(d) > maxNumericHotLoopSize ? generalUnrollSizeLimit(d) : maxNumericHotLoopSize; }

static bool isInt32Constant(const DFGNode *node, int32_t *value)
{
    if (!DFGNode_isConstant(node) || !JSValue_isInt32(DFGNode_constant(node)->value))
        return false;
    *value = JSValue_asInt32(DFGNode_constant(node)->value);
    return true;
}

static PredecessorList loopAnalysisPredecessors(DFGGraph *g, const DFGBasicBlock *block)
{
    PredecessorList result = { 0 }, queue = { 0 };
    Vector_for(&block->predecessors, i)
        Vector_append(g->arena, &queue, block->predecessors.data[i]);
    Vector_for(&queue, at) {
        DFGBasicBlock *current = queue.data[at];
        if (!DFGBasicBlock_isJumpPad(current)) {
            Vector_append(g->arena, &result, current);
            continue;
        }
        Vector_for(&current->predecessors, i)
            Vector_append(g->arena, &queue, current->predecessors.data[i]);
    }
    return result;
}

static DFGBasicBlock *loopAnalysisSuccessor(DFGBasicBlock *successor)
{
    while (DFGBasicBlock_isJumpPad(successor))
        successor = *DFGBasicBlock_successor(successor, 0);
    return successor;
}

static bool locatePreHeader(LoopData *d)
{
    const PredecessorList predecessors = loopAnalysisPredecessors(d->graph, d->header);
    if (predecessors.size <= 1)
        DFGPhase_crash(phaseName, d->header->nodes.data[0], "nobody enters a loop");
    uint32_t preHeaderCount = 0;
    for (uint32_t i = predecessors.size; i--;) {
        if (dominates(d->graph, d->header, predecessors.data[i]))
            continue;
        d->preHeader = predecessors.data[i];
        preHeaderCount++;
    }
    return preHeaderCount == 1;
}

static bool locateTail(LoopData *d)
{
    DFGBasicBlock *tail = NULL, *exit = NULL;
    const PredecessorList predecessors = loopAnalysisPredecessors(d->graph, d->header);
    Vector_for(&predecessors, i) {
        if (!dominates(d->graph, d->header, predecessors.data[i]))
            continue;
        if (tail)
            return false;
        tail = predecessors.data[i];
    }
    if (!tail)
        return false;
    Vector_for(&d->loop->body, i) {
        DFGBasicBlock *body = loopBody(d, i);
        for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(body); s++) {
            if (contains(d, *DFGBasicBlock_successor(body, s)))
                continue;
            if (exit)
                return false;
            exit = body;
        }
    }
    if (tail != exit || DFGBasicBlock_terminal(tail, NULL)->op != DFG_Branch)
        return false;
    for (uint32_t s = 0; s < 2; s++) {
        DFGBasicBlock *successor = *DFGBasicBlock_successor(tail, s);
        if (!contains(d, successor))
            d->next = loopAnalysisSuccessor(successor);
    }
    d->tail = tail;
    d->shouldInvertCondition = contains(d, *DFGBasicBlock_successor(tail, 1));
    assert(contains(d, *DFGBasicBlock_successor(tail, 0)) == !d->shouldInvertCondition);
    assert(DFGBasicBlock_isJumpPad(*loopTarget(d, tail)));
    return true;
}

static bool isSupportedConditionOp(uint32_t op)
{
    return op == DFG_CompareLess || op == DFG_CompareLessEq || op == DFG_CompareGreater || op == DFG_CompareGreaterEq || op == DFG_CompareEq || op == DFG_CompareStrictEq;
}
static bool isSupportedUpdateOp(uint32_t op) { return op == DFG_ArithAdd || op == DFG_ArithSub || op == DFG_ArithMul || op == DFG_ArithDiv; }

static bool compare(const DFGNode *condition, bool inverse, int32_t a, int32_t b)
{
    bool result = false;
    switch ((uint32_t)condition->op) {
    case DFG_CompareLess:
        result = a < b;
        break;
    case DFG_CompareLessEq:
        result = a <= b;
        break;
    case DFG_CompareGreater:
        result = a > b;
        break;
    case DFG_CompareGreaterEq:
        result = a >= b;
        break;
    case DFG_CompareEq:
    case DFG_CompareStrictEq:
        result = a == b;
        break;
    }
    return result != inverse;
}

/// CheckedInt32: false if the result is no int32 any more.
static bool updateInduction(const DFGNode *update, int32_t *i, int32_t by)
{
    switch ((uint32_t)update->op) {
    case DFG_ArithAdd:
        return !__builtin_add_overflow(*i, by, i);
    case DFG_ArithSub:
        return !__builtin_sub_overflow(*i, by, i);
    case DFG_ArithMul:
        return !__builtin_mul_overflow(*i, by, i);
    case DFG_ArithDiv:
        if (!by || (*i == INT32_MIN && by == -1))
            return false;
        *i /= by;
        return true;
    }
    return false;
}

static bool isConditionValid(LoopData *d, const DFGNode *condition)
{
    if (!isSupportedConditionOp(condition->op))
        return false;
    const DFGEdge updateEdge = condition->children.child[0], operand = condition->children.child[1];
    const DFGNode *update = DFGEdge_node(updateEdge);
    if (!isSupportedUpdateOp(update->op) || DFGEdge_useKind(updateEdge) != Int32Use)
        return false;
    if (DFGNode_child(update, 0)->op != DFG_GetLocal || !isInt32Constant(DFGNode_child(update, 1), &d->updateValue))
        return false;
    d->operand.isConstant = isInt32Constant(DFGEdge_node(operand), &d->operand.constant) && DFGEdge_useKind(operand) == Int32Use;
    d->update = update;
    d->inductionVariable = DFGNode_child(update, 0);
    return true;
}

static bool isInitialValueValid(LoopData *d)
{
    const DFGNode *initialization = NULL;
    Vector_for(&d->preHeader->nodes, i) {
        const DFGNode *node = d->preHeader->nodes.data[i];
        if (node->op == DFG_SetLocal && isInductionVariable(d, node))
            initialization = node;
    }
    if (!initialization)
        return false;
    d->initialValue.isConstant = isInt32Constant(DFGNode_child(initialization, 0), &d->initialValue.constant);
    return true;
}

/// Written once in the loop, in the tail, and with the value that the condition compares. JavaScriptCore does not ask the last one, and then counts the turns of another loop.
static bool isInductionVariableValid(const LoopData *d)
{
    uint32_t updateCount = 0;
    Vector_for(&d->loop->body, b) {
        const DFGBasicBlock *body = loopBody(d, b);
        Vector_for(&body->nodes, i) {
            const DFGNode *node = body->nodes.data[i];
            if (node->op != DFG_SetLocal || !isInductionVariable(d, node))
                continue;
            if (++updateCount != 1 || DFGNode_child(node, 0) != d->update || !dominates(d->graph, d->tail, body))
                return false;
        }
    }
    return true;
}

/// The limit is asked in front of a turn, so a loop of one turn more than maxLoopUnrollingIterationCount is still taken.
static bool countIterations(LoopData *d, const DFGNode *condition)
{
    for (int32_t i = d->initialValue.constant; compare(condition, d->shouldInvertCondition, i, d->operand.constant); d->iterationCount++) {
        if (d->iterationCount > Options.maxLoopUnrollingIterationCount || !updateInduction(d->update, &i, d->updateValue))
            return false;
    }
    return d->iterationCount;
}

static bool identifyInductionVariable(LoopData *d)
{
    const DFGNode *condition = DFGNode_child(DFGBasicBlock_terminal(d->tail, NULL), 0);
    return isConditionValid(d, condition) && isInitialValueValid(d) && isInductionVariableValid(d) && (!shouldFullyUnroll(d) || countIterations(d, condition));
}

/// Whether FTL would write code for it, as DCE and the lowering see it.
static bool isMaterialNode(DFGGraph *g, DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_Check:
    case DFG_Phantom:
    case DFG_CheckVarargs:
        return !DFG_hasNoChildren(g, node);
    case DFG_PhantomLocal:
    case DFG_MovHint:
    case DFG_ZombieHint:
    case DFG_ExitOK:
    case DFG_PhantomNewObject:
    case DFG_PhantomNewArrayWithButterfly:
    case DFG_PhantomNewButterflyWithSize:
    case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncGeneratorFunction:
    case DFG_PhantomNewAsyncFunction:
    case DFG_PhantomNewInternalFieldObject:
    case DFG_PhantomNewPromise:
    case DFG_PhantomCreateActivation:
    case DFG_PhantomDirectArguments:
    case DFG_PhantomCreateRest:
    case DFG_PhantomSpread:
    case DFG_PhantomNewArrayWithSpread:
    case DFG_PhantomNewArrayBuffer:
    case DFG_PhantomClonedArguments:
    case DFG_PhantomNewRegExp:
    case DFG_PutHint:
    case DFG_BottomValue:
    case DFG_KillStack:
    case DFG_InitializeEntrypointArguments:
        return false;
    }
    return true;
}

static bool isNumericComputationNode(const DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_ArithBitNot:
    case DFG_ArithBitAnd:
    case DFG_ArithBitOr:
    case DFG_ArithBitXor:
    case DFG_ArithBitLShift:
    case DFG_ArithBitRShift:
    case DFG_ArithAdd:
    case DFG_ArithClz32:
    case DFG_ArithSub:
    case DFG_ArithNegate:
    case DFG_ArithMul:
    case DFG_ArithIMul:
    case DFG_ArithDiv:
    case DFG_ArithMod:
    case DFG_ArithAbs:
    case DFG_ArithSign:
    case DFG_ArithMin:
    case DFG_ArithMax:
    case DFG_ArithFRound:
    case DFG_ArithF16Round:
    case DFG_ArithPow:
    case DFG_ArithRandom:
    case DFG_DateNow:
    case DFG_ArithRound:
    case DFG_ArithFloor:
    case DFG_ArithCeil:
    case DFG_ArithTrunc:
    case DFG_ArithSqrt:
    case DFG_ArithUnary:
    case DFG_DoubleRep:
    case DFG_Int52Rep:
    case DFG_ValueRep:
    case DFG_DoubleConstant:
    case DFG_Int52Constant:
        return true;
    case DFG_JSConstant:
        return JSValue_isNumber(DFGNode_constant(node)->value);
    }
    return false;
}

static void analyzeLoopNode(LoopData *d, DFGNode *node)
{
    d->materialNodeCount += isMaterialNode(d->graph, node);
    d->putByValCount += node->op == DFG_PutByVal;
    d->getByValCount += node->op == DFG_GetByVal;
    d->numericComputationCount += isNumericComputationNode(node);
    d->localAccessCount += node->op == DFG_GetLocal || node->op == DFG_SetLocal;
}

/// A loop that only stores waits for the memory: copies make it longer, not faster.
static bool isProfitableToUnroll(const LoopData *d)
{
    if (d->nonJumpPadBlockCount == 1 && ratio(d, d->numericComputationCount) > 0.3 && ratio(d, d->localAccessCount) > 0.4 && d->materialNodeCount > 160 && d->materialNodeCount < maxNumericHotLoopSize)
        return true;
    if (d->materialNodeCount > generalUnrollSizeLimit(d))
        return false;
    return !d->putByValCount || d->getByValCount;
}

static bool isLoopBodyUnrollable(LoopData *d)
{
    const uint32_t exitEarlyLimit = maxAllowedUnrollSize(d);
    Vector_for(&d->loop->body, b) {
        const DFGBasicBlock *body = loopBody(d, b);
        if (!body->isReachable)
            return false;
        HashSet cloneableCache = { 0 };
        Vector_for(&body->nodes, i) {
            DFGNode *node = body->nodes.data[i];
            if (d->materialNodeCount > exitEarlyLimit)
                return false;
            if (node->op == DFG_StringFromCharCode || node->op == DFG_StringFromCodePoint)
                return false;
            if (!DFGCloneHelper_isNodeCloneable(d->graph, &cloneableCache, node))
                return false;
            analyzeLoopNode(d, node);
        }
    }
    return isProfitableToUnroll(d);
}

/// The copies are made from the last to the first, so the first copy that is made goes back to the header.
static void updateTailBranch(const LoopData *d, DFGBasicBlock *tail, DFGBasicBlock *taken)
{
    if (shouldFullyUnroll(d)) {
        DFGNode *terminal = DFGBasicBlock_terminal(tail, NULL);
        const DFGNodeOrigin origin = terminal->origin;
        DFGNode_removeWithoutChecks(terminal);
        DFGBasicBlock_appendNode(d->graph, tail, DFG_Jump, origin, (uint64_t)(uintptr_t)taken, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        return;
    }
    *loopTarget(d, tail) = taken == d->next ? d->header : taken;
    *exitTarget(d, tail) = d->next;
}

typedef struct TailCustomizer { const LoopData *data; DFGBasicBlock *taken; } TailCustomizer;
static bool customizeSuccessors(void *data, DFGBasicBlock *block, DFGBasicBlock *clone)
{
    const TailCustomizer *t = data;
    if (block != t->data->tail)
        return false;
    updateTailBranch(t->data, clone, t->taken);
    return true;
}

static void unrollLoop(LoopUnrolling *u, const LoopData *d)
{
    DFGBasicBlock *taken = d->next;
    for (uint32_t cloneCount = (shouldFullyUnroll(d) ? d->iterationCount : Options.maxPartialLoopUnrollingIterationCount) - 1; cloneCount--;) {
        DFGCloneHelper_clear(&u->cloneHelper);
        TailCustomizer customizer = { d, taken };
        taken = DFGCloneHelper_cloneBlock(&u->cloneHelper, d->header, customizeSuccessors, &customizer);
    }
    updateTailBranch(d, d->tail, taken);
    DFGCloneHelper_finalize(&u->cloneHelper);
    assert(u->graph->form == DFG_LoadStore);
    HashSet_add(u->graph->arena, &u->unrolledLoopHeaders, (uint64_t)(uintptr_t)d->header);
}

static bool tryUnroll(LoopUnrolling *u, const NaturalLoop *loop)
{
    LoopData d = { .graph = u->graph, .loop = loop, .header = u->graph->blocks.data[SingleRootGraph_block(loop->header)], .updateValue = INT32_MIN };
    Vector_for(&loop->body, i)
        d.nonJumpPadBlockCount += !DFGBasicBlock_isJumpPad(loopBody(&d, i));
    if (Options.disallowLoopUnrollingForNonInnermost && !NaturalLoop_isInnerMostLoop(loop))
        return false;
    if (!locatePreHeader(&d) || !locateTail(&d) || !identifyInductionVariable(&d) || !isLoopBodyUnrollable(&d))
        return false;
    if (!Options.usePartialLoopUnrolling && !shouldFullyUnroll(&d))
        return false;
    unrollLoop(u, &d);
    return true;
}

/// The innermost first. JavaScriptCore's sort says nothing about loops of the same depth; ours keeps their order.
static LoopWithDepth *populateCandidateLoops(DFGGraph *g, uint32_t *count)
{
    const NaturalLoops *loops = DFGGraph_ensureCPSNaturalLoops(g);
    LoopWithDepth *result = Arena_allocate(g->arena, loops->loops.size * sizeof *result);
    *count = loops->loops.size;
    for (uint32_t i = 0; i < *count; i++) {
        LoopWithDepth candidate = { .loop = &loops->loops.data[i] };
        for (const NaturalLoop *current = candidate.loop; current; current = NaturalLoops_innerMostOuterLoop(loops, current))
            candidate.depth++;
        uint32_t at = i;
        for (; at && result[at - 1].depth < candidate.depth; at--)
            result[at] = result[at - 1];
        result[at] = candidate;
    }
    return result;
}

static bool unrollOne(LoopUnrolling *u)
{
    uint32_t count;
    const LoopWithDepth *loops = populateCandidateLoops(u->graph, &count);
    for (uint32_t i = 0; i < count; i++) {
        const DFGBasicBlock *header = u->graph->blocks.data[SingleRootGraph_block(loops[i].loop->header)];
        if (!HashSet_contains(&u->unrolledLoopHeaders, (uint64_t)(uintptr_t)header) && tryUnroll(u, loops[i].loop))
            return true;
    }
    return false;
}

bool DFG_performLoopUnrolling(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_ThreadedCPS, phaseName, "it wants ThreadedCPS");
    DFGPhase_require(!Options.loopUnrollingAllowlist, phaseName, "nobody has written FunctionAllowlist yet, for loopUnrollingAllowlist");
    LoopUnrolling u = { .graph = g, .cloneHelper = { .graph = g, .blockInsertionSet = { .graph = g } } };
    uint32_t unrolledCount = 0;
    while (unrolledCount < Options.maxLoopUnrollingCount && unrollOne(&u))
        unrolledCount++;
    return unrolledCount;
}
