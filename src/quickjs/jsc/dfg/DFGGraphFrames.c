/// Graph: how large the frame of the code is and how large that of the lower tier may be behind an exit; whose profile was wrong when a check fails. After dfg/DFGGraph.cpp and jit/JIT.cpp of JavaScriptCore
/// (two-clause BSD).
#include "code_block.h"
#include "dfg_codegen.h"
#include "bytecode.h"
#include "DFGPhase.h"

enum { stackAlignmentRegisters = 2, callerFrameAndPCSizeInRegisters = 2, maxFrameExtentForSlowPathCallInRegisters = 0 };
static uint32_t roundLocalRegisterCountForFramePointerOffset(uint32_t count)
{
    return ((count + callerFrameAndPCSizeInRegisters + stackAlignmentRegisters - 1) & ~(uint32_t)(stackAlignmentRegisters - 1)) - callerFrameAndPCSizeInRegisters;
}
static uint32_t frameRegisterCountForBaseline(const CodeBlock *code)
{
    return roundLocalRegisterCountForFramePointerOffset(code->unlinkedCode->numCalleeLocals + maxFrameExtentForSlowPathCallInRegisters);
}

uint32_t DFGGraph_frameRegisterCount(DFGGraph *g)
{
    const uint32_t extent = maxFrameExtentForSlowPathCallInRegisters;
    return roundLocalRegisterCountForFramePointerOffset(g->nextMachineLocal + (g->parameterSlots > extent ? g->parameterSlots : extent));
}
uint32_t DFGGraph_requiredRegisterCountForExit(DFGGraph *g)
{
    uint32_t count = frameRegisterCountForBaseline(g->profiledBlock);
    const DFGPlan *plan = (const DFGPlan *)(const void *)g->plan;
    for (uint32_t i = 0; i < plan->inlineCallFrames.size; i++) {
        const InlineCallFrame *frame = plan->inlineCallFrames.data[i];
        const uint32_t required = (uint32_t)(-1 - frame->stackOffset) + 1 + frameRegisterCountForBaseline(frame->baselineCodeBlock);
        if (required > count)
            count = required;
    }
    return count;
}

const ArithProfile *CodeBlock_binaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex at), *CodeBlock_unaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex at);
typedef MethodOfGettingAValueProfile Method;
static bool sameOrigin(CodeOrigin a, CodeOrigin b) { return a.bytecodeIndex == b.bytecodeIndex && a.inlineCallFrame == b.inlineCallFrame; }
static CodeBlock *profiledBlockFor(const DFGGraph *g, CodeOrigin origin) { return DFGGraph_baselineCodeBlockFor(g, origin.inlineCallFrame); }

/// A place that has a prediction of the heap: its own profile, or for a tail call that of the call which the result goes back to.
static Method heapPrediction(const DFGGraph *g, CodeOrigin origin)
{
    CodeBlock *code = profiledBlockFor(g, origin);
    switch ((int)JSInstructionStream_at(code->unlinkedCode->instructions, BytecodeIndex_offset(origin.bytecodeIndex)).opcodeID) {
    case op_tail_call:
    case op_tail_call_varargs: {
        if (!origin.inlineCallFrame)
            return (Method){ 0 };
        InlineCallFrameKind kind;
        const CodeOrigin *caller = InlineCallFrame_getCallerSkippingTailCalls(origin.inlineCallFrame, &kind);
        if (!caller || kind == InlineCallFrame_SetterCall || kind == InlineCallFrame_ProxyObjectStoreCall || kind == InlineCallFrame_ProxyObjectInCall || kind == InlineCallFrame_ArraySortComparatorCall)
            return (Method){ 0 };
        origin = *caller;
        code = profiledBlockFor(g, origin);
        break;
    }
    case op_call_ignore_result:
        return (Method){ 0 };
    case op_restore_generator_locals:
        return (Method){ .kind = MethodOfGettingAValueProfile_GeneratorLocalValueProfiles, .codeOrigin = origin };
    default:
        break;
    }
    if (!CodeBlock_valueProfileForBytecodeIndex(code, origin.bytecodeIndex))
        return (Method){ 0 };
    return (Method){ .kind = MethodOfGettingAValueProfile_BytecodeValueProfile, .codeOrigin = origin };
}
static const DFGNode *rootArgument(const DFGGraph *g, uint32_t argument)
{
    const DFGBasicBlock *root = g->blocks.data[0];
    for (uint32_t i = 0; i < g->rootToArguments.size; i++)
        if (g->rootToArguments.data[i].root == root)
            return g->rootToArguments.data[i].arguments[argument];
    return NULL;
}
Method DFGGraph_methodOfGettingAValueProfileFor(DFGGraph *g, DFGNode *currentNode, DFGNode *operandNode)
{
    for (DFGNode *node = operandNode; node;) {
        const CodeOrigin origin = node->origin.semantic;
        const bool accessesStack = DFGNode_hasVariableAccessData(node, g);
        if (accessesStack && g->form != DFG_SSA && DFGNode_operand(node).kind == DFG_OPERAND_ARGUMENT) {
            const DFGNode *argument = rootArgument(g, (uint32_t)DFGNode_operand(node).value);
            if (argument && DFGNode_variableAccessData(node) == DFGNode_variableAccessData(argument))
                return (Method){ .kind = MethodOfGettingAValueProfile_ArgumentValueProfile, .codeOrigin = origin, .rawOperand = DFGOperand_virtualRegister(DFGNode_operand(node)) };
        }
        if (!currentNode || !sameOrigin(origin, currentNode->origin.semantic) || !DFGNode_hasResult(currentNode)) {
            CodeBlock *profiled = profiledBlockFor(g, origin);
            if (accessesStack && node->op == DFG_GetLocal)
                return (Method){ .kind = MethodOfGettingAValueProfile_LazyOperandValueProfile, .codeOrigin = origin, .rawOperand = DFGOperand_profileKey(DFGNode_operand(node)) };
            if (DFGNode_hasHeapPrediction(node))
                return heapPrediction(g, origin);
            if (CodeBlock_jitType(profiled) == JITType_BaselineJIT) {
                if (CodeBlock_binaryArithProfileForBytecodeIndex(profiled, origin.bytecodeIndex))
                    return (Method){ .kind = MethodOfGettingAValueProfile_BinaryArithProfile, .codeOrigin = origin };
                if (CodeBlock_unaryArithProfileForBytecodeIndex(profiled, origin.bytecodeIndex))
                    return (Method){ .kind = MethodOfGettingAValueProfile_UnaryArithProfile, .codeOrigin = origin };
            }
        }
        const bool passesOn = node->op == DFG_BooleanToNumber || node->op == DFG_Identity || node->op == DFG_ValueRep || node->op == DFG_DoubleRep || node->op == DFG_Int52Rep || node->op == DFG_PurifyNaN;
        node = passesOn ? DFGEdge_node(node->children.child[0]) : NULL;
    }
    return (Method){ 0 };
}
