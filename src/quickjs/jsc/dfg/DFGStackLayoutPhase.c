/// After dfg/DFGStackLayoutPhase.cpp and dfg/DFGValueSource.h of JavaScriptCore (two-clause BSD): packs the locals that somebody still names to the beginning of the frame, behind the saved registers, and
/// writes down where the arguments, the callee and the count of each merged call lie.
#include "DFGPhase.h"

static const char phaseName[] = "stack layout";
/// Locals and temporaries in one row. `allocation` is the number of the local on the machine, or `unused`.
typedef struct StackLayout { DFGGraph *graph; uint32_t size, *allocation; } StackLayout;
static const uint32_t unused = UINT32_MAX;

static uint32_t operandIndex(const StackLayout *l, DFGOperand o) { return o.kind == DFG_OPERAND_TMP ? l->graph->localVars + (uint32_t)o.value : (uint32_t)o.value; }

static void setUsed(StackLayout *l, DFGOperand o)
{
    assert(o.kind != DFG_OPERAND_ARGUMENT);
    DFGPhase_require(operandIndex(l, o) < l->size, phaseName, "a node names a local that the graph has no room for");
    l->allocation[operandIndex(l, o)] = 0;
}
static void setRegisterUsed(StackLayout *l, VirtualRegister r) { setUsed(l, DFGOperand_fromVirtualRegister(r)); }

/// Arguments of the function itself stay where they are. InvalidVirtualRegister for a local that nobody names.
static VirtualRegister assign(const StackLayout *l, DFGOperand o)
{
    if (o.kind == DFG_OPERAND_ARGUMENT)
        return DFGOperand_virtualRegister(o);
    uint32_t place = l->allocation[operandIndex(l, o)];
    return place == unused ? InvalidVirtualRegister : virtualRegisterForLocal(place);
}
static VirtualRegister assignRegister(const StackLayout *l, VirtualRegister r) { return assign(l, DFGOperand_fromVirtualRegister(r)); }

static bool isVarargsLoad(const DFGNode *node) { return node->op == DFG_LoadVarargs || node->op == DFG_LoadVarargsWithSpread || node->op == DFG_ForwardVarargs; }

/// The slots for the arguments that a call with a list brings lie in one row, so all of them are taken: the packing keeps their order.
static void noteVarargs(StackLayout *l, const DFGLoadVarargsData *data)
{
    setRegisterUsed(l, data->count);
    if (!VirtualRegister_isLocal(data->start))
        return;
    assert(VirtualRegister_isLocal(data->start + (int32_t)data->limit - 1));
    for (uint32_t i = data->limit; i--;)
        setRegisterUsed(l, data->start + (int32_t)i);
}

/// True if the node has registers of its own that have to be translated.
static bool noteNode(StackLayout *l, const DFGNode *node)
{
    if (node->op == DFG_GetLocal || node->op == DFG_SetLocal || node->op == DFG_Flush || node->op == DFG_PhantomLocal) {
        DFGOperand operand = DFGNode_operand(node);
        if (operand.kind != DFG_OPERAND_ARGUMENT)
            setUsed(l, operand);
    } else if (node->op == DFG_PutStack || node->op == DFG_GetStack) {
        DFGOperand operand = DFGNode_stackAccessData(node)->operand;
        if (operand.kind != DFG_OPERAND_ARGUMENT)
            setUsed(l, operand);
    } else if (isVarargsLoad(node)) {
        noteVarargs(l, DFGNode_loadVarargsData(node));
        return true;
    }
    return false;
}

static bool noteNodes(StackLayout *l)
{
    bool hasNodesThatNeedFixup = false;
    for (uint32_t b = l->graph->blocks.size; b--;) {
        const DFGBasicBlock *block = l->graph->blocks.data[b];
        for (uint32_t i = block ? block->nodes.size : 0; i--;)
            hasNodesThatNeedFixup |= noteNode(l, block->nodes.data[i]);
    }
    return hasNodesThatNeedFixup;
}

static void noteInlineCallFrame(StackLayout *l, const InlineCallFrame *frame)
{
    if (InlineCallFrame_isVarargs(frame))
        setRegisterUsed(l, CallFrameSlot_argumentCountIncludingThis + frame->stackOffset);
    for (uint32_t argument = frame->argumentsWithFixupCount; argument--;)
        setRegisterUsed(l, virtualRegisterForArgumentIncludingThis(argument) + frame->stackOffset);
}

static void allocate(StackLayout *l)
{
    uint32_t next = (uint32_t)__builtin_popcountll(RegisterSet_dfgCalleeSaveRegisters().bits);
    for (uint32_t i = 0; i < l->size; i++) {
        if (l->allocation[i] != unused)
            l->allocation[i] = next++;
    }
    l->graph->nextMachineLocal = next;
}

static void assignVariable(const StackLayout *l, DFGVariableAccessData *variable)
{
    if (variable->parent)
        return;
    DFGOperand operand = variable->operand;
    if (operand.kind == DFG_OPERAND_ARGUMENT)
        variable->machineLocal = DFGOperand_virtualRegister(operand);
    else if (operandIndex(l, operand) < l->size && l->allocation[operandIndex(l, operand)] != unused)
        variable->machineLocal = assign(l, operand);
}

static void assignStackAccess(const StackLayout *l, DFGStackAccessData *data)
{
    DFGOperand operand = data->operand;
    if (operand.kind == DFG_OPERAND_LOCAL && ((uint32_t)operand.value >= l->size || l->allocation[operand.value] == unused))
        return;
    data->machineLocal = assign(l, operand);
}

/// ValueSource::forFlushFormat and valueRecovery.
static ValueRecovery recoveryFor(DFGVariableAccessData *variable)
{
    uint8_t technique = ValueRecovery_Constant;
    switch (variable ? DFGVariableAccessData_flushFormat(variable) : DeadFlush) {
    case DeadFlush:
    case ConflictingFlush:
        return (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = ValueUndefined };
    case FlushedInt32: technique = Int32DisplacedInJSStack; break;
    case FlushedInt52: technique = Int52DisplacedInJSStack; break;
    case FlushedDouble: technique = DoubleDisplacedInJSStack; break;
    case FlushedCell: technique = CellDisplacedInJSStack; break;
    case FlushedBoolean: technique = BooleanDisplacedInJSStack; break;
    case FlushedJSValue: technique = DisplacedInJSStack; break;
    }
    return (ValueRecovery){ .technique = technique, .source.virtualReg = variable->machineLocal };
}

static void recoverInlineCallFrame(const StackLayout *l, const struct DFGInlineVariableData *data)
{
    InlineCallFrame *frame = data->frame;
    if (InlineCallFrame_isVarargs(frame))
        frame->argumentCountRegister = assignRegister(l, frame->stackOffset + CallFrameSlot_argumentCountIncludingThis);
    for (uint32_t argument = frame->argumentsWithFixupCount; argument--;)
        frame->argumentsWithFixup[argument] = recoveryFor(DFGArgumentPosition_someVariable(l->graph->argumentPositions.data[data->argumentPositionStart + argument]));
    DFGPhase_require(frame->isClosureCall == !!data->calleeVariable, phaseName, "a call of a closure without a variable for the callee, or the other way round");
    DFGPhase_require(frame->calleeRecovery, phaseName, "a merged call has no place for its callee");
    if (frame->isClosureCall)
        *frame->calleeRecovery = recoveryFor(DFGVariableAccessData_find(data->calleeVariable));
    else
        DFGPhase_require(frame->calleeRecovery->technique == ValueRecovery_Constant, phaseName, "the callee of a merged call is not known");
}

static void fixVarargsNodes(const StackLayout *l)
{
    for (uint32_t b = l->graph->blocks.size; b--;) {
        const DFGBasicBlock *block = l->graph->blocks.data[b];
        for (uint32_t i = block ? block->nodes.size : 0; i--;) {
            if (!isVarargsLoad(block->nodes.data[i]))
                continue;
            DFGLoadVarargsData *data = DFGNode_loadVarargsData(block->nodes.data[i]);
            data->machineCount = assignRegister(l, data->count);
            data->machineStart = assignRegister(l, data->start);
        }
    }
}

/// The frames of all merged calls, also of those whose nodes are gone: an exit may still build them. A graph without a plan, in a test, has them itself.
static const InlineCallFrame *inlineCallFrameAt(const DFGGraph *g, uint32_t i)
{
    const DFGPlan *plan = (const DFGPlan *)g->plan;
    if (plan)
        return i < plan->inlineCallFrames.size ? plan->inlineCallFrames.data[i] : NULL;
    return i < g->inlineCallFrames.size ? g->inlineCallFrames.data[i] : NULL;
}

/// The register of the scope is only kept for a debugger (needsScopeRegister), and there is none.
bool DFG_performStackLayout(DFGGraph *g)
{
    DFGPhase_require(!g->hasDebuggerEnabled, phaseName, "a debugger wants the register of the scope, and CodeBlock has no field for it");
    StackLayout l = { .graph = g, .size = g->localVars + g->tmps };
    l.allocation = Arena_allocate(g->arena, (l.size ? l.size : 1) * sizeof *l.allocation);
    for (uint32_t i = 0; i < l.size; i++)
        l.allocation[i] = unused;
    bool hasNodesThatNeedFixup = noteNodes(&l);
    const InlineCallFrame *frame;
    for (uint32_t i = 0; (frame = inlineCallFrameAt(g, i)); i++)
        noteInlineCallFrame(&l, frame);
    allocate(&l);
    for (uint32_t i = g->variableAccessData.size; i--;)
        assignVariable(&l, g->variableAccessData.data[i]);
    Vector_for(&g->stackAccessData, i)
        assignStackAccess(&l, g->stackAccessData.data[i]);
    for (uint32_t i = g->inlineVariableData.size; i--;)
        recoverInlineCallFrame(&l, &g->inlineVariableData.data[i]);
    if (hasNodesThatNeedFixup)
        fixVarargsNodes(&l);
    assert(g->planStage < DFG_AfterStackLayout);
    g->planStage = DFG_AfterStackLayout;
    return true;
}
