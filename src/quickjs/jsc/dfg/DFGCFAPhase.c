/// CFA: runs the abstract interpreter over all blocks until nothing changes. JavaScriptCore: dfg/DFGCFAPhase.cpp (two-clause BSD).
///
/// The blocks are walked in the order of the bytecode, and only those whose head has changed. The values with which a loop is really entered come in when its block is seen for the first time.
#include "DFGAbstractState.h"
#include "dfg_phases.h"
#include <stdio.h>

typedef struct CFA { DFGGraph *graph; State state; BitVector blocksWithOSR; bool changed, verbose; uint32_t count; } CFA;

#ifdef LOKMA_JIT_TESTS
static void writeToLog(void *out, const char *text, size_t length)
{
    (void)out;
    fwrite(text, 1, length, stderr);
}
static PrintStream logStream = { .write = writeToLog };
#endif

static bool injectOSR(CFA *c, DFGBasicBlock *b)
{
    DFGGraph *g = c->graph;
    const DFGPlan *plan = (const DFGPlan *)g->plan;
    bool changed = false;
    for (uint32_t i = plan->mustHandleArguments + plan->mustHandleLocals; i--;) {
        const OptionalJSValue *value = &plan->mustHandleValues[i];
        if (!value->hasValue)
            continue;
        DFGOperand operand = i < plan->mustHandleArguments ? (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)i } : (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)(i - plan->mustHandleArguments) };
        uint32_t index = DFGOperandCounts_operandIndex(g->operands, operand);
        DFGNode *node = b->variablesAtHead[index];
        if (node)
            changed |= DFGAbstractValue_mergeOSREntryValue(&b->valuesAtHead[index], g, value->value, DFGNode_variableAccessData(node), node);
    }
    if (changed || !b->cfaHasVisited) {
        b->cfaShouldRevisit = true;
        return true;
    }
    return false;
}

static void performBlockCFA(CFA *c, DFGBasicBlock *b)
{
    State *s = &c->state;
    if (!b || !b->cfaShouldRevisit)
        return;
    if (BitVector_clear(&c->blocksWithOSR, b->index))
        injectOSR(c, b);
    DFGInPlaceAbstractState_beginBasicBlock(s, b);
#ifdef LOKMA_JIT_TESTS
    if (c->verbose) {
        PrintStream_printf(&logStream, "   Block #%u:\n      head vars: ", b->index);
        DFGGraph_dumpAbstractValues(c->graph, b->valuesAtHead, &logStream);
        PrintStream_printf(&logStream, "\n");
    }
#endif
    for (uint32_t i = 0; i < b->nodes.size; i++) {
#ifdef LOKMA_JIT_TESTS
        [[maybe_unused]] DFGNode *node = b->nodes.data[i];
        if (c->verbose) {
            PrintStream_printf(&logStream, "      %s @%u: ", DFG_nodeNames[node->op], node->index);
            DFGGraph_dumpAbstractValues(c->graph, DFGInPlaceAbstractState_variables(s), &logStream);
            PrintStream_printf(&logStream, "\n");
        }
#endif
        if (!DFGAbstractInterpreter_execute(s, i)) {
#ifdef LOKMA_JIT_TESTS
            if (c->verbose)
                PrintStream_printf(&logStream, "         Expect OSR exit.\n");
#endif
            break;
        }
#ifdef LOKMA_JIT_TESTS
        if (DFGInPlaceAbstractState_didClobberOrFolded(s) != DFG_writesOverlap(c->graph, node, (DFGAbstractHeap){ .kind = AbstractHeap_JSCell_structureID, .isTop = true }))
            DFG_crash(c->graph, node, "AI-clobberize disagreement");
#endif
    }
    c->changed |= DFGInPlaceAbstractState_endBasicBlock(s);
#ifdef LOKMA_JIT_TESTS
    if (c->verbose) {
        PrintStream_printf(&logStream, "      tail vars: ");
        DFGGraph_dumpAbstractValues(c->graph, b->valuesAtTail, &logStream);
        PrintStream_printf(&logStream, "\n");
    }
#endif
}

static void performForwardCFA(CFA *c)
{
    c->count++;
#ifdef LOKMA_JIT_TESTS
    if (c->verbose)
        PrintStream_printf(&logStream, "CFA [%u]\n", c->count);
#endif
    Vector_for(&c->graph->blocks, i)
        performBlockCFA(c, c->graph->blocks.data[i]);
}

static void rememberProofsForOSREntry(DFGGraph *g)
{
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    for (uint32_t n = g->blocks.size; n--;) {
        DFGBasicBlock *b = g->blocks.data[n];
        if (!b)
            continue;
        b->intersectionOfCFAHasVisited &= b->cfaHasVisited;
        if (!b->isOSRTarget || !b->intersectionOfCFAHasVisited)
            continue;
        if (!b->intersectionOfPastValuesAtHead) {
            b->intersectionOfPastValuesAtHead = Arena_allocate(g->arena, operands * sizeof(Value));
            for (uint32_t i = 0; i < operands; i++)
                DFGAbstractValue_makeFullTop(&b->intersectionOfPastValuesAtHead[i]);
        }
        for (uint32_t i = operands; i--;) {
            Value value = b->valuesAtHead[i];
            DFGStructureAbstractValue_observeInvalidationPoint(&value.structure);
            DFGAbstractValue_filter(&b->intersectionOfPastValuesAtHead[i], g, &value);
        }
    }
}

bool DFG_performCFA(DFGGraph *g)
{
    CFA c = { .graph = g, .verbose = Options.verboseCFA };
    if (g->form == DFG_LoadStore || g->unificationState != DFG_GloballyUnified)
        DFG_crash(g, NULL, "CFA wants a graph in ThreadedCPS or SSA, globally unified");
    DFGInPlaceAbstractState_init(&c.state, g);
    DFGInPlaceAbstractState_initializeCFA(&c.state);
    if (g->form != DFG_SSA && g->plan) {
        BytecodeIndex entry = ((const DFGPlan *)g->plan)->osrEntryBytecodeIndex;
        for (uint32_t n = g->blocks.size; n--;) {
            const DFGBasicBlock *b = g->blocks.data[n];
            if (b && b->isOSRTarget && b->bytecodeBegin == entry)
                BitVector_set(g->arena, &c.blocksWithOSR, n);
        }
    }
    do {
        c.changed = false;
        performForwardCFA(&c);
    } while (c.changed);
    if (g->form != DFG_SSA) {
        for (uint32_t n = g->blocks.size; n--;) {
            DFGBasicBlock *b = g->blocks.data[n];
            if (b && BitVector_clear(&c.blocksWithOSR, n))
                c.changed |= injectOSR(&c, b);
        }
        while (c.changed) {
            c.changed = false;
            performForwardCFA(&c);
        }
        rememberProofsForOSREntry(g);
    }
    DFGInPlaceAbstractState_end(&c.state);
    return true;
}
