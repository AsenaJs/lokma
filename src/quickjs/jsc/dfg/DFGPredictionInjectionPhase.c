/// After dfg/DFGPredictionInjectionPhase.cpp of JavaScriptCore (two-clause BSD): variables learn what is known from outside, the profiles of the arguments and, where an entrance into a loop is wanted, the
/// values that stood in the frame.
///
/// The values of the plan are clean by then: DFGPlan_compileInThreadImpl() calls DFGPlan_cleanMustHandleValuesIfNecessary() before its first phase.
#include "DFGGraphSpeculation.h"
#include "dfg_phases.h"
#include "executable.h"

static DFGNode **argumentsOfRoot(const DFGGraph *g, const DFGBasicBlock *root)
{
    Vector_for(&g->rootToArguments, i) {
        if (g->rootToArguments.data[i].root == root)
            return g->rootToArguments.data[i].arguments;
    }
    return NULL;
}

/// The arguments of the other entrances have their predictions already. The first call of a body that waits has no value to go on with, and its profile often holds only what later calls gave, so that
/// argument may always be undefined too.
static void injectArgumentProfiles(DFGGraph *g)
{
    const uint32_t numParameters = g->codeBlock->numParameters;
    DFGNode **arguments = argumentsOfRoot(g, g->blocks.data[0]);
    assert(numParameters >= 1 && arguments);
    const bool isGeneratorBody = isGeneratorOrAsyncFunctionBodyParseMode(g->codeBlock->unlinkedCode->parseMode);
    for (uint32_t arg = 0; arg < numParameters; arg++) {
        SpeculatedType prediction = ArgumentValueProfile_computeUpdatedPrediction(&g->profiledBlock->argumentValueProfiles[arg]);
        if (isGeneratorBody && arg == JSGeneratorArgument_Value)
            prediction |= SpecOther;
        DFGVariableAccessData_predict(DFGNode_variableAccessData(arguments[arg]), prediction);
    }
}

static void injectMustHandleValues(DFGGraph *g, const DFGPlan *plan, const DFGBasicBlock *block)
{
    for (uint32_t i = 0; i < plan->mustHandleArguments + plan->mustHandleLocals; i++) {
        if (!plan->mustHandleValues[i].hasValue)
            continue;
        const bool isArgument = i < plan->mustHandleArguments;
        const DFGOperand operand = { isArgument ? DFG_OPERAND_ARGUMENT : DFG_OPERAND_LOCAL, (int32_t)(isArgument ? i : i - plan->mustHandleArguments) };
        const DFGNode *node = block->variablesAtHead[DFGOperandCounts_operandIndex(g->operands, operand)];
        if (!node)
            continue;
        assert(DFGNode_hasVariableAccessData(node, g));
        DFGVariableAccessData_predict(DFGNode_variableAccessData(node), speculationFromValue(plan->mustHandleValues[i].value));
    }
}

bool DFG_performPredictionInjection(DFGGraph *g)
{
    assert(g->form == DFG_ThreadedCPS);
    assert(g->unificationState == DFG_GloballyUnified);
    const DFGPlan *plan = (const DFGPlan *)g->plan;
    injectArgumentProfiles(g);
    Vector_for(&g->blocks, i) {
        const DFGBasicBlock *block = g->blocks.data[i];
        if (block && block->isOSRTarget && block->bytecodeBegin == plan->osrEntryBytecodeIndex)
            injectMustHandleValues(g, plan, block);
    }
    return true;
}
