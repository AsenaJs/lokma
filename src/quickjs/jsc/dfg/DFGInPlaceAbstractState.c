/// The state of the abstract interpreter while it walks a block, and how blocks give their values to each other. JavaScriptCore: dfg/DFGInPlaceAbstractState.cpp and .h (two-clause BSD).
#include "DFGAbstractState.h"
#include <stdio.h>

_Noreturn void DFG_crash(DFGGraph *g, const DFGNode *node, const char *why)
{
    if (node)
        fprintf(stderr, "DFG: %s: D@%u %s\n", why, node->index, node->op < DFG_NODE_TYPE_COUNT ? DFG_nodeNames[node->op] : "?");
    else
        fprintf(stderr, "DFG: %s\n", why);
    (void)g;
#if defined(LOKMA_DFG_GATE_INTERCEPT_ABORT) && defined(DFG_GATE_H)
    char text[128];
    snprintf(text, sizeof text, "%s %s", why, node && node->op < DFG_NODE_TYPE_COUNT ? DFG_nodeNames[node->op] : "");
    DFGGate_leave("DFG:", text, 0);
#endif
    abort();
}

static void resize(State *s)
{
    DFGGraph *g = s->graph;
    if (g->nodes.size > s->nodeCapacity) {
        uint32_t capacity = g->nodes.size + g->nodes.size / 4;
        Value *larger = Arena_allocate(g->arena, capacity * 2 * sizeof *larger);
        if (s->nodes) {
            memcpy(larger, s->nodes, s->nodeCapacity * 2 * sizeof *larger);
            Arena_giveBack(g->arena, s->nodes, s->nodeCapacity * 2 * sizeof *larger);
        }
        s->nodes = larger;
        s->nodeCapacity = capacity;
    }
}

void DFGInPlaceAbstractState_init(State *s, DFGGraph *g)
{
    *s = (State){ .graph = g, .kind = DFG_InPlace };
    uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    s->variables = Arena_allocate(g->arena, operands * sizeof *s->variables);
    s->tupleValues = Arena_allocate(g->arena, g->tupleData.size * sizeof *s->tupleValues);
    BitVector_ensure(g->arena, &s->activeVariables, operands);
    resize(s);
}
void DFGInPlaceAbstractState_end(State *s)
{
    if (s->nodes)
        Arena_giveBack(s->graph->arena, s->nodes, s->nodeCapacity * 2 * sizeof *s->nodes);
    s->nodes = NULL;
    s->nodeCapacity = 0;
}

void DFGInPlaceAbstractState_beginBasicBlock(State *s, DFGBasicBlock *b)
{
    if (s->block)
        DFG_crash(s->graph, NULL, "a block begins inside of another");
    resize(s);
    DFGAbstractValueClobberEpoch epoch = DFGAbstractValueClobberEpoch_first(b->cfaStructureClobberStateAtHead);
    s->epochAtHead = s->effectEpoch = epoch;
    s->block = b;
    if (s->activeVariables.bits)
        memset(s->activeVariables.words, 0, (s->activeVariables.bits + 63) / 64 * sizeof *s->activeVariables.words);
    if (s->graph->form == DFG_SSA) {
        for (uint32_t i = 0; i < b->ssa->valuesAtHeadCount; i++) {
            const DFGNodeAbstractValuePair *entry = &b->ssa->valuesAtHead[i];
            if (!DFGNodeFlowProjection_isStillValid(entry->node))
                continue;
            if (entry->tuple) {
                DFGNode *node = DFGNodeFlowProjection_node(entry->node);
                for (uint32_t j = 0; j < DFGNode_tupleSize(node); j++) {
                    Value *component = State_tuplePlace(s, node, j);
                    *component = entry->tuple[j];
                    component->effectEpoch = epoch;
                }
                continue;
            }
            Value *v = State_place(s, entry->node);
            *v = entry->value;
            v->effectEpoch = epoch;
        }
    }
    b->cfaShouldRevisit = false;
    b->cfaHasVisited = true;
    s->isValid = true;
    s->branchDirection = DFG_InvalidBranchDirection;
    s->structureClobberState = b->cfaStructureClobberStateAtHead;
}

static DFGNodeAbstractValuePair *setLiveValues(DFGGraph *g, DFGNodeAbstractValuePair *values, const DFGNodeFlowProjection *live, uint32_t count)
{
    (void)values;
    DFGNodeAbstractValuePair *made = Arena_allocate(g->arena, count * sizeof *made);
    for (uint32_t i = 0; i < count; i++) {
        made[i].node = live[i];
        DFGNode *node = DFGNodeFlowProjection_node(live[i]);
        if (DFGNode_isTuple(node))
            made[i].tuple = Arena_allocate(g->arena, DFGNode_tupleSize(node) * sizeof(Value));
    }
    return made;
}

static void activate(State *s, uint32_t index)
{
    if (BitVector_get(&s->activeVariables, index))
        return;
    s->variables[index] = s->block->valuesAtHead[index];
    s->variables[index].effectEpoch = s->epochAtHead;
    BitVector_set(s->graph->arena, &s->activeVariables, index);
}
Value *DFGInPlaceAbstractState_atIndex(State *s, uint32_t index)
{
    if (s->kind == DFG_AtTail)
        return &s->block->valuesAtTail[index];
    activate(s, index);
    return State_fastForward(s, &s->variables[index]);
}
Value *DFGInPlaceAbstractState_operand(State *s, DFGOperand o) { return DFGInPlaceAbstractState_atIndex(s, DFGOperandCounts_operandIndex(s->graph->operands, o)); }
Value *DFGInPlaceAbstractState_variables(State *s)
{
    for (uint32_t i = DFGOperandCounts_numberOfOperands(s->graph->operands); i--;)
        DFGInPlaceAbstractState_atIndex(s, i);
    return s->kind == DFG_AtTail ? s->block->valuesAtTail : s->variables;
}
Value *DFGInPlaceAbstractState_forNode(State *s, DFGNodeFlowProjection node)
{
    if (DFGNode_isTuple(DFGNodeFlowProjection_node(node)))
        DFG_crash(s->graph, DFGNodeFlowProjection_node(node), "a tuple has more than one value");
    return State_fastForward(s, State_place(s, node));
}
Value *DFGInPlaceAbstractState_forTupleNode(State *s, DFGNode *node, uint32_t index) { return forTuple(s, node, index); }
bool DFGInPlaceAbstractState_hasClearedAbstractState(State *s, DFGNodeFlowProjection node)
{
    DFGNode *n = DFGNodeFlowProjection_node(node);
    if (DFGNode_isTuple(n)) {
        for (uint32_t i = 0; i < DFGNode_tupleSize(n); i++) {
            if (!DFGAbstractValue_isClear(State_tuplePlace(s, n, i)))
                return false;
        }
        return true;
    }
    const Value *v = State_tryPlace(s, node);
    if (v && !DFGAbstractValue_isClear(v))
        return false;
    if (n->op != DFG_Phi || DFGNodeFlowProjection_isShadow(node))
        return true;
    const Value *shadow = State_tryPlace(s, DFGNodeFlowProjection_shadowOf(n));
    return !shadow || DFGAbstractValue_isClear(shadow);
}

static DFGNode **argumentsOfRoot(DFGGraph *g, const DFGBasicBlock *root)
{
    Vector_for(&g->rootToArguments, i) {
        if (g->rootToArguments.data[i].root == root)
            return g->rootToArguments.data[i].arguments;
    }
    DFG_crash(g, NULL, "a root has no arguments");
}
static bool isRoot(const DFGGraph *g, const DFGBasicBlock *b)
{
    Vector_for(&g->roots, i) {
        if (g->roots.data[i] == b)
            return true;
    }
    return false;
}

static void setArgumentAtHead(DFGGraph *g, Value *v, DFGNode *node)
{
    DFGFlushFormat format = node ? DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(node)) : FlushedJSValue;
    switch (format) {
    case FlushedInt32:
        DFGAbstractValue_setNonCellType(v, SpecInt32Only);
        return;
    case FlushedBoolean:
        DFGAbstractValue_setNonCellType(v, SpecBoolean);
        return;
    case FlushedCell:
        DFGAbstractValue_setType(v, g, SpecCellCheck);
        return;
    case FlushedJSValue:
        DFGAbstractValue_makeBytecodeTop(v);
        return;
    case DeadFlush:
    case FlushedInt52:
    case FlushedDouble:
    case ConflictingFlush:
        break;
    }
    DFG_crash(g, node, "Bad flush format for argument");
}

void DFGInPlaceAbstractState_initializeCFA(State *s)
{
    DFGGraph *g = s->graph;
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    Vector_for(&g->blocks, n) {
        DFGBasicBlock *b = g->blocks.data[n];
        if (!b)
            continue;
        bool root = isRoot(g, b);
        b->cfaShouldRevisit = root;
        b->cfaHasVisited = b->cfaDidFinish = false;
        b->cfaStructureClobberStateAtHead = b->cfaStructureClobberStateAtTail = DFG_StructuresAreWatched;
        for (uint32_t i = 0; i < operands; i++) {
            DFGAbstractValue_clear(&b->valuesAtHead[i]);
            DFGAbstractValue_clear(&b->valuesAtTail[i]);
        }
        if (root && g->form != DFG_SSA) {
            DFGNode **arguments = argumentsOfRoot(g, b);
            for (uint32_t i = 0; i < g->operands.arguments; i++)
                setArgumentAtHead(g, &b->valuesAtHead[i], arguments[i]);
        }
        if (g->form == DFG_SSA) {
            b->ssa->valuesAtHead = setLiveValues(g, b->ssa->valuesAtHead, b->ssa->liveAtHead.data, b->ssa->liveAtHead.size);
            b->ssa->valuesAtHeadCount = b->ssa->liveAtHead.size, b->ssa->valuesAtTailCount = b->ssa->liveAtTail.size;
            b->ssa->valuesAtTail = setLiveValues(g, b->ssa->valuesAtTail, b->ssa->liveAtTail.data, b->ssa->liveAtTail.size);
        }
    }
}

void DFGInPlaceAbstractState_reset(State *s)
{
    s->block = NULL;
    s->isValid = false;
    s->branchDirection = DFG_InvalidBranchDirection;
    s->structureClobberState = DFG_StructuresAreWatched;
}

static bool merge(State *s, DFGBasicBlock *from, DFGBasicBlock *to, DFGNode *knownTruthy)
{
    DFGGraph *g = s->graph;
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    DFGStructureClobberState state = DFGStructureClobberState_merge(from->cfaStructureClobberStateAtTail, to->cfaStructureClobberStateAtHead);
    bool changed = state != to->cfaStructureClobberStateAtHead;
    to->cfaStructureClobberStateAtHead = state;

    switch ((DFGGraphForm)g->form) {
    case DFG_ThreadedCPS:
        for (uint32_t i = 0; i < operands; i++) {
            if (to->variablesAtHead[i])
                changed |= DFGAbstractValue_merge(&to->valuesAtHead[i], g, &from->valuesAtTail[i]);
        }
        break;
    case DFG_SSA:
        for (uint32_t i = operands; i--;)
            changed |= DFGAbstractValue_merge(&to->valuesAtHead[i], g, &from->valuesAtTail[i]);
        for (uint32_t i = 0; i < to->ssa->valuesAtHeadCount; i++) {
            DFGNodeAbstractValuePair *entry = &to->ssa->valuesAtHead[i];
            if (entry->tuple) {
                DFGNode *node = DFGNodeFlowProjection_node(entry->node);
                for (uint32_t j = 0; j < DFGNode_tupleSize(node); j++)
                    changed |= DFGAbstractValue_merge(&entry->tuple[j], g, forTuple(s, node, j));
                continue;
            }
            Value v = *DFGInPlaceAbstractState_forNode(s, entry->node);
            if (knownTruthy && entry->node.word == DFGNodeFlowProjection_of(knownTruthy).word)
                DFGAbstractValue_filterType(&v, g, ~(SpeculatedType)SpecOther);
            changed |= DFGAbstractValue_merge(&entry->value, g, &v);
        }
        break;
    case DFG_LoadStore:
        DFG_crash(g, NULL, "CFA wants a graph in ThreadedCPS or SSA");
    }
    if (!to->cfaHasVisited)
        changed = true;
    to->cfaShouldRevisit |= changed;
    return changed;
}

static bool mergeToSuccessors(State *s, DFGBasicBlock *b)
{
    DFGNode *terminal = DFGBasicBlock_terminal(b, NULL);
    bool changed = false;
    if ((terminal->op == DFG_Branch) != (b->cfaBranchDirection != DFG_InvalidBranchDirection))
        DFG_crash(s->graph, terminal, "only a branch has a direction");
    switch (terminal->op) {
    case DFG_Jump:
        return merge(s, b, DFGNode_targetBlock(terminal), NULL);
    case DFG_Branch: {
        DFGBranchData *data = DFGNode_branchData(terminal);
        if (b->cfaBranchDirection != DFG_TakeFalse) {
            DFGBasicBlock *taken = data->taken.block;
            changed |= merge(s, b, taken, taken->predecessors.size == 1 ? DFGEdge_node(terminal->children.child[0]) : NULL);
        }
        if (b->cfaBranchDirection != DFG_TakeTrue)
            changed |= merge(s, b, data->notTaken.block, NULL);
        return changed;
    }
    case DFG_Switch: {
        DFGSwitchData *data = DFGNode_switchData(terminal);
        changed = merge(s, b, data->fallThrough.block, NULL);
        for (uint32_t i = data->cases.size; i--;)
            changed |= merge(s, b, data->cases.data[i].target.block, NULL);
        return changed;
    }
    case DFG_EntrySwitch: {
        DFGEntrySwitchData *data = DFGNode_entrySwitchData(terminal);
        for (uint32_t i = data->cases.size; i--;)
            changed |= merge(s, b, data->cases.data[i], NULL);
        return changed;
    }
    case DFG_Return:
    case DFG_TailCall:
    case DFG_DirectTailCall:
    case DFG_TailCallVarargs:
    case DFG_TailCallForwardVarargs:
    case DFG_Unreachable:
    case DFG_Throw:
    case DFG_ThrowStaticError:
        return false;
    }
    DFG_crash(s->graph, terminal, "this node ends no block");
}

static void variableAtTail(State *s, uint32_t index, DFGNode *node, Value *destination)
{
    DFGGraph *g = s->graph;
    if (!BitVector_get(&s->activeVariables, index)) {
        *destination = s->block->valuesAtHead[index];
        DFGAbstractValue_fastForwardFromTo(destination, g, s->epochAtHead, s->effectEpoch);
        return;
    }
    if (g->form == DFG_SSA) {
        *destination = *DFGInPlaceAbstractState_atIndex(s, index);
        return;
    }
    switch (node->op) {
    case DFG_Phi:
    case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe:
    case DFG_PhantomLocal:
    case DFG_Flush:
        *destination = *DFGInPlaceAbstractState_atIndex(s, index);
        return;
    case DFG_GetLocal:
    case DFG_SetLocal:
        *destination = *(node->op == DFG_GetLocal ? forNode(s, node) : forEdge(s, node->children.child[0]));
        DFGAbstractValue_filterType(destination, g, DFG_typeFilterForFlushFormat(DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(node))));
        return;
    }
    DFG_crash(g, node, "this node is no variable at a tail");
}

bool DFGInPlaceAbstractState_endBasicBlock(State *s)
{
    DFGGraph *g = s->graph;
    DFGBasicBlock *b = s->block;
    b->cfaDidFinish = s->isValid;
    b->cfaBranchDirection = s->branchDirection;
    if (!s->isValid) {
        DFGInPlaceAbstractState_reset(s);
        return false;
    }
    b->cfaStructureClobberStateAtTail = s->structureClobberState;
    if (g->form == DFG_LoadStore)
        DFG_crash(g, NULL, "CFA wants a graph in ThreadedCPS or SSA");
    for (uint32_t i = DFGOperandCounts_numberOfOperands(g->operands); i--;) {
        DFGNode *node = b->variablesAtTail[i];
        if (node || g->form == DFG_SSA)
            variableAtTail(s, i, node, &b->valuesAtTail[i]);
    }
    if (g->form == DFG_SSA) {
        for (uint32_t i = 0; i < b->ssa->valuesAtTailCount; i++) {
            DFGNodeAbstractValuePair *entry = &b->ssa->valuesAtTail[i];
            if (entry->tuple) {
                DFGNode *node = DFGNodeFlowProjection_node(entry->node);
                for (uint32_t j = 0; j < DFGNode_tupleSize(node); j++)
                    entry->tuple[j] = *forTuple(s, node, j);
            } else
                entry->value = *DFGInPlaceAbstractState_forNode(s, entry->node);
        }
    }
    DFGInPlaceAbstractState_reset(s);
    return mergeToSuccessors(s, b);
}

#ifdef LOKMA_JIT_TESTS
void DFGGraph_dumpAbstractValues(DFGGraph *g, const Value *values, PrintStream *out)
{
    static const char *const names[] = { "arg", "loc", "tmp" };
    const uint32_t starts[] = { 0, g->operands.arguments, g->operands.arguments + g->operands.locals, DFGOperandCounts_numberOfOperands(g->operands) };
    const char *between = "";
    for (int kind = 0; kind < 3; kind++) {
        for (uint32_t i = starts[kind]; i < starts[kind + 1]; i++) {
            if (DFGAbstractValue_isClear(&values[i]))
                continue;
            PrintStream_printf(out, "%s%s%u:", between, names[kind], i - starts[kind]);
            DFGAbstractValue_dump(&values[i], out);
            between = " ";
        }
    }
}
#endif
