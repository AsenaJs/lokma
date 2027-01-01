/// After dfg/DFGPutStackSinkingPhase.cpp of JavaScriptCore (two-clause BSD): a store to the stack moves down to whoever reads the stack, or goes away. Exits need none, they find the value in its node.
///
/// Backwards, which operands somebody still reads. Then forwards, which store is owed:
///
/// | | |
/// |---|---|
/// | DeadFlush | all stores are done |
/// | a format | a store of this format is owed |
/// | ConflictingFlush | nobody can rely on what lies there: at the beginning, behind a KillStack, and where two formats meet |
///
/// In front of a reader the store that is owed is made. Where two values meet and somebody reads below, stands a Phi. A GetStack with a store owed takes the value itself.
#include "DFGPutStackSinkingPhase.h"
#include "DFGPhase.h"
#include <string.h>

static const char phaseName[] = "PutStack sinking";

typedef struct OperandAndValue { uint32_t operand; DFGNode *value; } OperandAndValue;
typedef struct Sinking {
    DFGGraph *graph;
    Arena temporary;
    DFGInsertionSet insertionSet;
    SSACalculator *calculator;
    uint32_t operands;
    /// By block, then by operand. The number of a variable of the calculator is that of its operand.
    bool *liveAtHead, *liveAtTail;
    uint8_t *deferredAtHead, *deferredAtTail;
    /// While a block is walked, by operand.
    uint8_t *deferred;
    bool *live;
    DFGNode **mapping, **reachingDefs;
    Vector(uint32_t) reads;
    Vector(uint32_t) writes;
    /// The node that is walked, and its place.
    DFGNode *node;
    uint32_t nodeIndex;
    bool *didIntroduceValueNodes;
} Sinking;

static bool isConcrete(uint8_t format) { return format != DeadFlush && format != ConflictingFlush; }
static bool isHeader(DFGOperand o) { return o.kind == DFG_OPERAND_ARGUMENT && o.value < 0; }
static uint32_t indexOf(const Sinking *s, DFGOperand o) { return DFGOperandCounts_operandIndex(s->graph->operands, o); }
static uint32_t stackOperandOf(const Sinking *s, const DFGNode *node) { return indexOf(s, DFGNode_stackAccessData(node)->operand); }
static void require(bool holds, const DFGNode *node, const char *rule)
{
    if (!holds)
        DFGPhase_crash(phaseName, node, rule);
}
static void tellOfNewValue(Sinking *s)
{
    if (s->didIntroduceValueNodes)
        *s->didIntroduceValueNodes = true;
}
/// ConflictingFlush is the top, DeadFlush gives way to all.
static uint8_t mergeFormats(uint8_t a, uint8_t b)
{
    if (a == DeadFlush)
        return b;
    return b == DeadFlush || a == b ? a : ConflictingFlush;
}
static DFGNode *insertNode(Sinking *s, uint32_t index, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, DFGEdge a) { return DFGInsertionSet_insertNode(&s->insertionSet, index, SpecNone, op, origin, info, 0, a, DFG_NO_EDGE, DFG_NO_EDGE); }
static uint64_t newStackAccess(Sinking *s, uint32_t operand, uint8_t format)
{
    DFGStackAccessData *data = Arena_allocate(s->graph->arena, sizeof *data);
    *data = (DFGStackAccessData){ .operand = DFGOperandCounts_operandForIndex(s->graph->operands, operand), .machineLocal = InvalidVirtualRegister, .format = format };
    Vector_append(s->graph->arena, &s->graph->stackAccessData, data);
    return (uint64_t)(uintptr_t)data;
}

static bool hasPutStack(const DFGGraph *g)
{
    Vector_for(&g->blocks, b) {
        for (uint32_t i = 0; g->blocks.data[b] && i < g->blocks.data[b]->nodes.size; i++) {
            if (g->blocks.data[b]->nodes.data[i]->op == DFG_PutStack)
                return true;
        }
    }
    return false;
}

static void noteRead(void *data, DFGOperand o)
{
    Sinking *s = data;
    if (!isHeader(o))
        Vector_append(&s->temporary, &s->reads, indexOf(s, o));
}
static void noteWrite(void *data, DFGOperand o)
{
    Sinking *s = data;
    if (isHeader(o))
        return;
    const uint32_t op = s->node->op;
    require(op == DFG_PutStack || op == DFG_LoadVarargs || op == DFG_LoadVarargsWithSpread || op == DFG_ForwardVarargs || op == DFG_KillStack, s->node, "a node writes to the stack that this phase does not know");
    Vector_append(&s->temporary, &s->writes, indexOf(s, o));
}
static void computeLiveness(Sinking *s, const NodeList *postOrder)
{
    DFGGraph *g = s->graph;
    const DFGLocalClobberizeVisitor visitor = { .data = s, .read = noteRead, .unconditionalWrite = noteWrite };
    bool *isCurrent = Arena_allocate(&s->temporary, g->blocks.size);
    for (bool changed = true; changed;) {
        changed = false;
        Vector_for(postOrder, n) {
            const uint32_t b = postOrder->data[n];
            const DFGBasicBlock *block = g->blocks.data[b];
            if (isCurrent[b])
                continue;
            isCurrent[b] = true;
            memcpy(s->live, &s->liveAtTail[(size_t)b * s->operands], s->operands);
            for (uint32_t i = block->nodes.size; i--;) {
                s->node = block->nodes.data[i];
                Vector_shrink(&s->reads, 0);
                Vector_shrink(&s->writes, 0);
                DFG_preciseLocalClobberize(g, s->node, &visitor);
                Vector_for(&s->writes, k)
                    s->live[s->writes.data[k]] = false;
                Vector_for(&s->reads, k)
                    s->live[s->reads.data[k]] = true;
            }
            bool *atHead = &s->liveAtHead[(size_t)b * s->operands];
            if (!memcmp(s->live, atHead, s->operands))
                continue;
            memcpy(atHead, s->live, s->operands);
            changed = true;
            Vector_for(&block->predecessors, p) {
                const uint32_t predecessor = block->predecessors.data[p]->index;
                isCurrent[predecessor] = false;
                for (uint32_t o = 0; o < s->operands; o++)
                    s->liveAtTail[(size_t)predecessor * s->operands + o] |= s->live[o];
            }
        }
    }
}

static bool mayWriteBetweenStores(const DFGNode *node)
{
    return node->op == DFG_VarargsLength || node->op == DFG_VarargsLengthWithSpread || node->op == DFG_LoadVarargs || node->op == DFG_LoadVarargsWithSpread || node->op == DFG_ForwardVarargs;
}
/// The store is made just in front of the reader.
static void deferEscape(void *data, DFGOperand o)
{
    Sinking *s = data;
    if (!isHeader(o))
        s->deferred[indexOf(s, o)] = DeadFlush;
}
/// What is written over is dead in front of the write: no store moves to here.
static void deferWrite(void *data, DFGOperand o)
{
    Sinking *s = data;
    if (isHeader(o))
        return;
    require(mayWriteBetweenStores(s->node), s->node, "a node writes to the stack that this phase does not know");
    s->deferred[indexOf(s, o)] = DeadFlush;
}
/// False: a GetStack reads what nobody can rely on. That is a mistake of others, and harmless if this phase leaves the graph alone.
static bool computeDeferrals(Sinking *s, const NodeList *postOrder)
{
    DFGGraph *g = s->graph;
    const DFGLocalClobberizeVisitor visitor = { .data = s, .read = deferEscape, .unconditionalWrite = deferWrite };
    bool *isCurrent = Arena_allocate(&s->temporary, g->blocks.size);
    for (uint32_t o = g->operands.arguments; o < g->operands.arguments + g->operands.locals; o++)
        s->deferredAtHead[o] = ConflictingFlush;
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t n = postOrder->size; n--;) {
            const uint32_t b = postOrder->data[n];
            DFGBasicBlock *block = g->blocks.data[b];
            if (isCurrent[b])
                continue;
            isCurrent[b] = true;
            memcpy(s->deferred, &s->deferredAtHead[(size_t)b * s->operands], s->operands);
            Vector_for(&block->nodes, i) {
                DFGNode *node = s->node = block->nodes.data[i];
                if (node->op == DFG_GetStack) {
                    const bool isConflicting = s->deferred[stackOperandOf(s, node)] == ConflictingFlush;
                    require(!isConflicting || !(Options.validateGraph || Options.validateGraphAtEachPhase), node, "reads a place of the stack on which nobody can rely");
                    if (isConflicting)
                        return false;
                } else if (node->op == DFG_PutStack)
                    s->deferred[stackOperandOf(s, node)] = DFGNode_stackAccessData(node)->format;
                else if (node->op == DFG_KillStack)
                    s->deferred[indexOf(s, DFGNode_unlinkedOperand(node))] = ConflictingFlush;
                else
                    DFG_preciseLocalClobberize(g, node, &visitor);
            }
            uint8_t *atTail = &s->deferredAtTail[(size_t)b * s->operands];
            if (!memcmp(s->deferred, atTail, s->operands))
                continue;
            memcpy(atTail, s->deferred, s->operands);
            changed = true;
            for (uint32_t k = 0; k < DFGBasicBlock_numSuccessors(block); k++) {
                const uint32_t successor = (*DFGBasicBlock_successor(block, k))->index;
                uint8_t *atHead = &s->deferredAtHead[(size_t)successor * s->operands];
                isCurrent[successor] = false;
                for (uint32_t o = 0; o < s->operands; o++)
                    atHead[o] = mergeFormats(atHead[o], s->deferred[o]);
            }
        }
    }
    return true;
}

static void *makePhi(void *data, uint32_t operand, uint32_t block)
{
    Sinking *s = data;
    const size_t at = (size_t)block * s->operands + operand;
    if (!s->liveAtHead[at] || !isConcrete(s->deferredAtHead[at]))
        return NULL;
    DFGNode *phi = DFGGraph_addNode(s->graph, DFG_Phi, DFGNodeOrigin_withExitOK(s->graph->blocks.data[block]->nodes.data[0]->origin, false), 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    phi->prediction |= SpecHeapTop;
    DFGNode_mergeFlags(phi, DFG_resultFor((DFGFlushFormat)s->deferredAtHead[at]));
    tellOfNewValue(s);
    return phi;
}

/// A store sunk to in front of an ExitOK stands where nobody may leave, as all in front of an ExitOK.
static void storeAtReader(void *data, DFGOperand o)
{
    Sinking *s = data;
    if (isHeader(o))
        return;
    const uint32_t operand = indexOf(s, o);
    const uint8_t format = s->deferred[operand];
    s->deferred[operand] = DeadFlush;
    if (!isConcrete(format))
        return;
    DFGNode *incoming = s->mapping[operand];
    require(incoming, s->node, "a store is owed and its value is not known");
    require((incoming->flags & NodeResultMask) != NodeResultStorage, s->node, "the value that is owed is a butterfly");
    const DFGNodeOrigin origin = s->node->op == DFG_ExitOK ? DFGNodeOrigin_withExitOK(s->node->origin, false) : s->node->origin;
    insertNode(s, s->nodeIndex, DFG_PutStack, origin, newStackAccess(s, operand, format), DFGEdge_make(incoming, DFG_uncheckedUseKindFor((DFGFlushFormat)format)));
}

static void sinkAtNode(Sinking *s, DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_PutStack: {
        const uint32_t operand = stackOperandOf(s, node);
        s->deferred[operand] = DFGNode_stackAccessData(node)->format;
        s->mapping[operand] = DFGNode_child(node, 0);
        break;
    }
    case DFG_GetStack: {
        const uint32_t operand = stackOperandOf(s, node);
        const uint8_t format = s->deferred[operand];
        if (!isConcrete(format)) {
            require(format != ConflictingFlush, node, "reads a place of the stack on which nobody can rely");
            s->mapping[operand] = node;
            break;
        }
        require(format == DFGNode_stackAccessData(node)->format, node, "the store that is owed has another format");
        node->children.child[0] = DFGNode_defaultEdge(s->mapping[operand]);
        DFGNode_convertToIdentity(node);
        tellOfNewValue(s);
        break;
    }
    case DFG_KillStack:
        s->deferred[indexOf(s, DFGNode_unlinkedOperand(node))] = ConflictingFlush;
        break;
    default:
        DFG_preciseLocalClobberize(s->graph, node, &(DFGLocalClobberizeVisitor){ .data = s, .read = storeAtReader, .unconditionalWrite = deferWrite });
        break;
    }
}

/// Without a store that is owed the value lies on the stack, or was read from there: a GetStack may be one too many, and GlobalCSE takes it out.
static void insertUpsilons(Sinking *s, DFGBasicBlock *block)
{
    uint32_t insertionPoint;
    const DFGNodeOrigin origin = DFGBasicBlock_terminal(block, &insertionPoint)->origin;
    for (uint32_t k = 0; k < DFGBasicBlock_numSuccessors(block); k++) {
        const uint32_t successor = (*DFGBasicBlock_successor(block, k))->index;
        uint32_t count;
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(s->calculator, successor, &count);
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t operand = phis[i]->variable;
            const uint8_t format = s->deferredAtHead[(size_t)successor * s->operands + operand];
            require(isConcrete(format), phis[i]->value, "a Phi has no format");
            DFGNode *incoming;
            if (isConcrete(s->deferred[operand])) {
                incoming = s->mapping[operand];
                require(incoming, phis[i]->value, "nothing reaches a Phi");
            } else {
                incoming = insertNode(s, insertionPoint, DFG_GetStack, origin, newStackAccess(s, operand, format), DFG_NO_EDGE);
                DFGNode_setResult(incoming, DFG_resultFor((DFGFlushFormat)format));
                tellOfNewValue(s);
            }
            insertNode(s, insertionPoint, DFG_Upsilon, origin, (uint64_t)(uintptr_t)phis[i]->value, DFGEdge_make(incoming, DFG_uncheckedUseKindFor((DFGFlushFormat)format)));
        }
    }
}

static void sinkInBlock(Sinking *s, DFGBasicBlock *block)
{
    uint32_t count;
    SSACalculatorDef *const *phis = SSACalculator_phisForBlock(s->calculator, block->index, &count);
    memcpy(s->mapping, s->reachingDefs, s->operands * sizeof *s->mapping);
    for (uint32_t i = 0; i < count; i++) {
        DFGInsertionSet_insert(&s->insertionSet, 0, phis[i]->value);
        s->mapping[phis[i]->variable] = phis[i]->value;
    }
    memcpy(s->deferred, &s->deferredAtHead[(size_t)block->index * s->operands], s->operands);
    Vector_for(&block->nodes, i) {
        s->node = block->nodes.data[i];
        s->nodeIndex = i;
        sinkAtNode(s, s->node);
    }
    insertUpsilons(s, block);
    DFGInsertionSet_execute(&s->insertionSet, block);
}

static bool sink(Sinking *s)
{
    DFGGraph *g = s->graph;
    const Dominators *dominators = DFGGraph_ensureSSADominators(g);
    const size_t size = (size_t)g->blocks.size * s->operands + 1;
    NodeList postOrder = { 0 };
    s->liveAtHead = Arena_allocate(&s->temporary, size), s->liveAtTail = Arena_allocate(&s->temporary, size);
    s->deferredAtHead = Arena_allocate(&s->temporary, size), s->deferredAtTail = Arena_allocate(&s->temporary, size);
    s->deferred = Arena_allocate(&s->temporary, s->operands + 1), s->live = Arena_allocate(&s->temporary, s->operands + 1);
    s->mapping = Arena_allocate(&s->temporary, (s->operands + 1) * sizeof *s->mapping), s->reachingDefs = Arena_allocate(&s->temporary, (s->operands + 1) * sizeof *s->reachingDefs);
    DFGGraph_blocksInPostOrder(g, &postOrder);
    computeLiveness(s, &postOrder);
    for (uint32_t a = 0; a < g->operands.arguments; a++)
        require(s->liveAtHead[a], NULL, "an argument does not live at the beginning");
    if (!computeDeferrals(s, &postOrder))
        return false;

    s->calculator = SSACalculator_new(&s->temporary, &g->ssaCFG, dominators);
    for (uint32_t o = 0; o < s->operands; o++)
        SSACalculator_newVariable(s->calculator);
    Vector(DFGNode *) stores = { 0 };
    Vector(OperandAndValue) *defsInBlock = Arena_allocate(&s->temporary, g->blocks.size * sizeof *defsInBlock);
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->nodes.size; i++) {
            DFGNode *node = block->nodes.data[i];
            if (node->op != DFG_PutStack && node->op != DFG_GetStack)
                continue;
            DFGNode *value = node->op == DFG_PutStack ? DFGNode_child(node, 0) : node;
            const uint32_t operand = stackOperandOf(s, node);
            if (node->op == DFG_PutStack)
                Vector_append(&s->temporary, &stores, node);
            SSACalculator_newDef(s->calculator, operand, b, value);
            Vector_append(&s->temporary, &defsInBlock[b], (OperandAndValue){ operand, value });
        }
    }
    SSACalculator_computePhis(s->calculator, makePhi, s);

    GraphVisitList visits = { 0 };
    Dominators_blocksInDominatorTreePreOrder(&s->temporary, dominators, DominatorTreeChildOrder_Any, &visits);
    Vector(OperandAndValue) undoLog = { 0 };
    Vector(uint32_t) undoLogSizeAtEntry = { 0 };
    Vector_for(&visits, v) {
        const uint32_t b = visits.data[v].node;
        if (visits.data[v].order == GraphVisitOrder_Post) {
            const uint32_t undoLogSize = Vector_takeLast(&undoLogSizeAtEntry);
            while (undoLog.size > undoLogSize) {
                const OperandAndValue previous = Vector_takeLast(&undoLog);
                s->reachingDefs[previous.operand] = previous.value;
            }
            continue;
        }
        sinkInBlock(s, g->blocks.data[b]);
        Vector_append(&s->temporary, &undoLogSizeAtEntry, undoLog.size);
        uint32_t count;
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(s->calculator, b, &count);
        for (uint32_t i = 0; i < count + defsInBlock[b].size; i++) {
            const OperandAndValue def = i < count ? (OperandAndValue){ phis[i]->variable, phis[i]->value } : defsInBlock[b].data[i - count];
            Vector_append(&s->temporary, &undoLog, (OperandAndValue){ def.operand, s->reachingDefs[def.operand] });
            s->reachingDefs[def.operand] = def.value;
        }
    }
    Vector_for(&stores, i)
        DFGNode_remove(g, stores.data[i]);
    return true;
}

bool DFG_performPutStackSinkingAndTell(DFGGraph *g, bool *didIntroduceValueNodes)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "the graph is not in SSA");
    if (!hasPutStack(g))
        return false;
    Sinking s = { .graph = g, .insertionSet = { .graph = g }, .operands = DFGOperandCounts_numberOfOperands(g->operands), .didIntroduceValueNodes = didIntroduceValueNodes };
    Arena_begin(&s.temporary);
    const bool changed = sink(&s);
    Arena_end(&s.temporary);
    return changed;
}
bool DFG_performPutStackSinking(DFGGraph *g) { return DFG_performPutStackSinkingAndTell(g, NULL); }
