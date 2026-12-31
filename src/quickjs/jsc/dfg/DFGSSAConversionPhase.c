/// After dfg/DFGSSAConversionPhase.cpp of JavaScriptCore (two-clause BSD): from CPS to SSA. Afterwards no node reads or writes a local. What a block needs from another it names, and where two values meet stands a
/// Phi, whose shadow an Upsilon at the end of each predecessor writes. MovHint, PutStack and KillStack say what an exit finds.
///
/// | CPS | SSA |
/// |---|---|
/// | SetArgumentDefinitely | GetStack |
/// | GetLocal | the value itself |
/// | SetLocal | PutStack if somebody flushes it, else a Check |
/// | MovHint | KillStack in front of it |
/// | Flush, PhantomLocal, SetArgumentMaybe | nothing |
#include "DFGPhase.h"

static const char phaseName[] = "SSA conversion";

typedef struct SSAConversion {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
    SSACalculator *calculator;
    /// Variable of the calculator by the address of a root DFGVariableAccessData, and back.
    HashMap ssaVariableForVariable;
    Vector(DFGVariableAccessData *) variableForSSAIndex;
    /// SetArgumentDefinitely to its GetStack.
    HashMap argumentMapping;
    DFGBasicBlock **argumentsBlocks;
    /// By operand, while a block is walked.
    DFGNode **valueForOperand;
} SSAConversion;

static uint64_t bitsOf(const void *p) { return (uint64_t)(uintptr_t)p; }
static uint32_t placeOf(const SSAConversion *c, const DFGVariableAccessData *variable) { return DFGOperandCounts_operandIndex(c->graph->operands, variable->operand); }
static DFGVariableAccessData *variableOf(const SSAConversion *c, const SSACalculatorDef *def) { return c->variableForSSAIndex.data[def->variable]; }
static uint32_t ssaVariableFor(const SSAConversion *c, const DFGVariableAccessData *variable)
{
    const uint64_t *found = HashMap_find(&c->ssaVariableForVariable, bitsOf(variable));
    DFGPhase_require(found, phaseName, "a variable is not in the graph's list");
    return (uint32_t)*found;
}
static DFGStackAccessData *addStackAccessData(DFGGraph *g, const DFGVariableAccessData *variable, DFGFlushFormat format)
{
    DFGStackAccessData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGStackAccessData){ .operand = variable->operand, .machineLocal = InvalidVirtualRegister, .format = (uint8_t)format };
    Vector_append(g->arena, &g->stackAccessData, data);
    return data;
}
static DFGNode *insert(SSAConversion *c, uint32_t index, SpeculatedType type, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, DFGEdge a)
{
    return DFGInsertionSet_insertNode(&c->insertionSet, index, type, op, origin, info, 0, a, DFG_NO_EDGE, DFG_NO_EDGE);
}

static void initializeEntrypoints(SSAConversion *c)
{
    DFGGraph *g = c->graph;
    g->numberOfEntrypoints = g->roots.size;
    c->argumentsBlocks = Arena_allocate(g->arena, g->numberOfEntrypoints * sizeof *c->argumentsBlocks);
    Vector_for(&g->roots, entrypoint) {
        DFGBasicBlock *oldRoot = c->argumentsBlocks[entrypoint] = g->roots.data[entrypoint];
        const DFGNodeOrigin origin = oldRoot->nodes.data[0]->origin;
        insert(c, 0, SpecNone, DFG_InitializeEntrypointArguments, origin, entrypoint, DFG_NO_EDGE);
        insert(c, 0, SpecNone, DFG_ExitOK, origin, 0, DFG_NO_EDGE);
        DFGInsertionSet_execute(&c->insertionSet, oldRoot);
    }
}

/// SSA has one root. The entrances of `catch` hang below an EntrySwitch, whose first case is the call.
static void makeSingleRoot(SSAConversion *c)
{
    DFGGraph *g = c->graph;
    if (g->numberOfEntrypoints <= 1)
        return;
    DFGBlockInsertionSet blockInsertionSet = { .graph = g };
    DFGBasicBlock *newRoot = DFGBlockInsertionSet_insertBefore(&blockInsertionSet, 0, 1);
    DFGEntrySwitchData *entrySwitchData = Arena_allocate(g->arena, sizeof *entrySwitchData);
    Vector_for(&g->roots, entrypoint) {
        DFGBasicBlock *oldRoot = g->roots.data[entrypoint];
        Vector_append(g->arena, &entrySwitchData->cases, oldRoot);
        assert(!oldRoot->predecessors.size);
        Vector_append(g->arena, &oldRoot->predecessors, newRoot);
        if (oldRoot->isCatchEntrypoint) {
            assert(entrypoint);
            HashMap_add(g->arena, &g->entrypointIndexToCatchBytecodeIndex, entrypoint, oldRoot->bytecodeBegin, NULL);
        }
    }
    DFGPhase_require(entrySwitchData->cases.data[0] == g->blocks.data[0], phaseName, "the first root is not the call of the function");
    const CodeOrigin begin = { .bytecodeIndex = BytecodeIndex_make(0, 0) };
    DFGBasicBlock_appendNode(g, newRoot, DFG_EntrySwitch, (DFGNodeOrigin){ .semantic = begin, .forExit = begin, .exitOK = false }, bitsOf(entrySwitchData), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    g->roots.size = 0;
    Vector_append(g->arena, &g->roots, newRoot);
    DFGBlockInsertionSet_execute(&blockInsertionSet);
}

static void createVariables(SSAConversion *c)
{
    Vector_for(&c->graph->variableAccessData, i) {
        DFGVariableAccessData *variable = c->graph->variableAccessData.data[i];
        if (DFGVariableAccessData_find(variable) != variable)
            continue;
        const uint32_t ssaVariable = SSACalculator_newVariable(c->calculator);
        assert(ssaVariable == c->variableForSSAIndex.size);
        Vector_append(c->graph->arena, &c->variableForSSAIndex, variable);
        HashMap_add(c->graph->arena, &c->ssaVariableForVariable, bitsOf(variable), ssaVariable, NULL);
    }
}

/// Forwards, because the last assignment in a block is the one that counts.
static void createDefs(SSAConversion *c, DFGBasicBlock *block)
{
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        if (node->op != DFG_SetLocal && node->op != DFG_SetArgumentDefinitely)
            continue;
        const DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
        DFGNode *childNode;
        if (node->op == DFG_SetLocal)
            childNode = DFGNode_child(node, 0);
        else {
            const DFGStackAccessData *data = addStackAccessData(c->graph, variable, DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(node)));
            childNode = insert(c, i, variable->prediction, DFG_GetStack, node->origin, bitsOf(data), DFG_NO_EDGE);
            HashMap_add(c->graph->arena, &c->argumentMapping, bitsOf(node), bitsOf(childNode), NULL);
        }
        SSACalculator_newDef(c->calculator, ssaVariableFor(c, variable), block->index, childNode);
    }
    DFGInsertionSet_execute(&c->insertionSet, block);
}

/// Only where the variable lives, and only if this very piece of it lives there: another piece of the same local may have been born since.
static void *makePhi(void *data, uint32_t ssaVariable, uint32_t blockIndex)
{
    SSAConversion *c = data;
    DFGVariableAccessData *variable = c->variableForSSAIndex.data[ssaVariable];
    const DFGBasicBlock *block = c->graph->blocks.data[blockIndex];
    const DFGNode *headNode = block->variablesAtHead[placeOf(c, variable)];
    if (!headNode || DFGNode_variableAccessData(headNode) != variable)
        return NULL;
    DFGNode *phi = DFGGraph_addNode(c->graph, DFG_Phi, DFGNodeOrigin_withExitOK(block->nodes.data[0]->origin, false), 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    phi->prediction |= variable->prediction;
    DFGNode_mergeFlags(phi, DFG_resultFor(DFGVariableAccessData_flushFormat(variable)));
    return phi;
}

/// A SetLocal whose source was a GetLocal has as its value what that GetLocal was replaced with.
static void findValuesAtHead(SSAConversion *c, const DFGBasicBlock *block)
{
    for (uint32_t i = DFGOperandCounts_numberOfOperands(c->graph->operands); i--;) {
        const DFGNode *nodeAtHead = block->variablesAtHead[i];
        if (!nodeAtHead)
            continue;
        const SSACalculatorDef *def = SSACalculator_reachingDefAtHead(c->calculator, block->index, ssaVariableFor(c, DFGNode_variableAccessData(nodeAtHead)));
        if (!def)
            continue;
        DFGNode *node = def->value;
        if (node->replacement) {
            node = node->replacement;
            assert(!node->replacement);
        }
        c->valueForOperand[i] = node;
    }
}

/// Behind each Phi a MovHint and a PutStack, for the exits and for PutStackSinking.
static void insertPhis(SSAConversion *c, const DFGBasicBlock *block)
{
    const DFGNodeOrigin origin = block->nodes.data[0]->origin, invalidExit = DFGNodeOrigin_withExitOK(origin, false);
    uint32_t count;
    SSACalculatorDef *const *phis = SSACalculator_phisForBlock(c->calculator, block->index, &count);
    for (uint32_t i = 0; i < count; i++) {
        DFGVariableAccessData *variable = variableOf(c, phis[i]);
        const DFGFlushFormat format = DFGVariableAccessData_flushFormat(variable);
        DFGNode *phi = phis[i]->value;
        DFGInsertionSet_insert(&c->insertionSet, 0, phi);
        c->valueForOperand[placeOf(c, variable)] = phi;
        insert(c, 0, SpecNone, DFG_MovHint, invalidExit, DFGOperand_asBits(variable->operand), DFGNode_defaultEdge(phi));
        insert(c, 0, SpecNone, DFG_PutStack, invalidExit, bitsOf(addStackAccessData(c->graph, variable, format)), DFGEdge_make(phi, DFG_uncheckedUseKindFor(format)));
    }
    if (origin.exitOK)
        insert(c, 0, SpecNone, DFG_ExitOK, origin, 0, DFG_NO_EDGE);
}

static void clearChildren(DFGNode *node) { node->children = (DFGAdjacencyList){ { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE } }; }

static void convertNode(SSAConversion *c, uint32_t nodeIndex, DFGNode *node)
{
    DFGGraph *g = c->graph;
    DFGGraph_performSubstitution(g, node);
    switch ((uint32_t)node->op) {
    case DFG_MovHint:
        insert(c, nodeIndex, SpecNone, DFG_KillStack, node->origin, DFGOperand_asBits(DFGNode_unlinkedOperand(node)), DFG_NO_EDGE);
        node->origin.exitOK = false;
        break;
    case DFG_SetLocal: {
        DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
        DFGNode *child = DFGNode_child(node, 0);
        if (node->flags & NodeIsFlushed)
            DFGNode_convertToPutStack(node, addStackAccessData(g, variable, DFGVariableAccessData_flushFormat(variable)));
        else
            DFGNode_remove(g, node);
        c->valueForOperand[placeOf(c, variable)] = child;
        break;
    }
    case DFG_GetStack:
        c->valueForOperand[DFGOperandCounts_operandIndex(g->operands, DFGNode_stackAccessData(node)->operand)] = node;
        break;
    case DFG_GetLocal: {
        const DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
        clearChildren(node);
        DFGNode_remove(g, node);
        node->replacement = c->valueForOperand[placeOf(c, variable)];
        break;
    }
    case DFG_Flush:
        clearChildren(node);
        DFGNode_remove(g, node);
        break;
    case DFG_PhantomLocal:
        assert(DFGEdge_useKind(node->children.child[0]) == UntypedUse);
        node->children.child[0] = DFGNode_defaultEdge(c->valueForOperand[placeOf(c, DFGNode_variableAccessData(node))]);
        DFGNode_remove(g, node);
        break;
    case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe:
        DFGNode_remove(g, node);
        break;
    }
}

/// In front of the end. The use does not ask again: the check stands where the SetLocal was, and an end is not always a place to leave from.
static void insertUpsilons(SSAConversion *c, DFGBasicBlock *block)
{
    uint32_t insertionPoint;
    const DFGNodeOrigin origin = DFGBasicBlock_terminal(block, &insertionPoint)->origin;
    for (uint32_t s = DFGBasicBlock_numSuccessors(block); s--;) {
        uint32_t count;
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(c->calculator, (*DFGBasicBlock_successor(block, s))->index, &count);
        for (uint32_t i = 0; i < count; i++) {
            DFGVariableAccessData *variable = variableOf(c, phis[i]);
            DFGNode *incoming = c->valueForOperand[placeOf(c, variable)];
            DFGPhase_require(incoming, phaseName, "nothing reaches a Phi");
            const bool isStorage = (incoming->flags & NodeResultMask) == NodeResultStorage;
            const DFGUseKind useKind = isStorage ? KnownStorageUse : DFG_uncheckedUseKindFor(DFGVariableAccessData_flushFormat(variable));
            insert(c, insertionPoint, SpecNone, DFG_Upsilon, origin, bitsOf(phis[i]->value), DFGEdge_make(incoming, useKind));
        }
    }
}

static void convertBlock(SSAConversion *c, DFGBasicBlock *block)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(c->graph->operands);
    for (uint32_t i = 0; i < operands; i++)
        c->valueForOperand[i] = NULL;
    if (block != c->graph->blocks.data[0])
        findValuesAtHead(c, block);
    insertPhis(c, block);
    Vector_for(&block->nodes, i)
        convertNode(c, i, block->nodes.data[i]);
    insertUpsilons(c, block);
    DFGInsertionSet_execute(&c->insertionSet, block);
}

static DFGAvailability *emptyAvailabilities(DFGGraph *g)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    DFGAvailability *result = Arena_allocate(g->arena, operands * sizeof *result);
    for (uint32_t i = 0; i < operands; i++)
        result[i].flushedAt = (DFGFlushedAt){ .format = DeadFlush, .virtualRegister = InvalidVirtualRegister };
    return result;
}

static void leaveCPS(DFGGraph *g, DFGBasicBlock *block)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    for (uint32_t i = block->phis.size; i--;)
        DFGGraph_deleteNode(g, block->phis.data[i]);
    Vector_shrink(&block->phis, 0);
    for (uint32_t i = 0; i < operands; i++) {
        block->variablesAtHead[i] = NULL;
        block->variablesAtTail[i] = NULL;
        block->valuesAtHead[i] = (DFGAbstractValue){ 0 };
    }
    block->ssa = Arena_allocate(g->arena, sizeof *block->ssa);
    block->ssa->availabilityAtHead.locals = emptyAvailabilities(g);
    block->ssa->availabilityAtTail.locals = emptyAvailabilities(g);
}

/// How the arguments of each entrance lie on the stack: what the entrance itself checks.
static void noteArgumentFormats(SSAConversion *c)
{
    DFGGraph *g = c->graph;
    Vector_resize(g->arena, &g->argumentFormats, g->numberOfEntrypoints);
    for (uint32_t entrypoint = 0; entrypoint < g->numberOfEntrypoints; entrypoint++) {
        uint32_t r = 0;
        while (r < g->rootToArguments.size && g->rootToArguments.data[r].root != c->argumentsBlocks[entrypoint])
            r++;
        DFGPhase_require(r < g->rootToArguments.size, phaseName, "an entrance has no arguments");
        DFGFlushFormat *formats = Arena_allocate(g->arena, g->operands.arguments * sizeof *formats);
        for (uint32_t i = 0; i < g->operands.arguments; i++) {
            const uint64_t *getStack = HashMap_find(&c->argumentMapping, bitsOf(g->rootToArguments.data[r].arguments[i]));
            DFGPhase_require(getStack, phaseName, "an argument has no GetStack");
            formats[i] = (DFGFlushFormat)DFGNode_stackAccessData((const DFGNode *)(uintptr_t)*getStack)->format;
        }
        g->argumentFormats.data[entrypoint] = formats;
    }
    g->rootToArguments.size = 0;
}

bool DFG_performSSAConversion(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_ThreadedCPS || g->form == DFG_LoadStore, phaseName, "the graph is in SSA already");
    DFGPhase_require(!g->isInSSAConversion, phaseName, "it runs already");
    g->isInSSAConversion = true;
    DFGGraph_clearReplacements(g);
    DFGGraph_clearCPSCFGData(g);
    SSAConversion c = { .graph = g, .insertionSet = { .graph = g } };
    initializeEntrypoints(&c);
    makeSingleRoot(&c);
    c.calculator = SSACalculator_new(g->arena, &g->ssaCFG, DFGGraph_ensureSSADominators(g));
    createVariables(&c);
    for (uint32_t b = g->blocks.size; b--;) {
        if (g->blocks.data[b])
            createDefs(&c, g->blocks.data[b]);
    }
    SSACalculator_computePhis(c.calculator, makePhi, &c);
    c.valueForOperand = Arena_allocate(g->arena, DFGOperandCounts_numberOfOperands(g->operands) * sizeof *c.valueForOperand);
    NodeList order = { 0 };
    DFGGraph_blocksInPreOrder(g, &order);
    Vector_for(&order, i)
        convertBlock(&c, g->blocks.data[order.data[i]]);
    for (uint32_t b = g->blocks.size; b--;) {
        if (g->blocks.data[b])
            leaveCPS(g, g->blocks.data[b]);
    }
    noteArgumentFormats(&c);
    g->isInSSAConversion = false;
    g->form = DFG_SSA;
    return true;
}
