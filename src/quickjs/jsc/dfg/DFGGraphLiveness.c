/// After dfg/DFGGraph.cpp and DFGGraph.h (livenessFor, isLiveInBytecode, forAllLiveInBytecode, willCatchExceptionInMachineFrame) and DFGForAllKills.h (forAllKilledOperands) of JavaScriptCore (two-clause BSD): which
/// registers the interpreter would still read at a place, through all merged functions. The analysis of one text is block 1's, BytecodeLivenessAnalysis.c.
#include "dfg_graph.h"
#include "osr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

typedef void OperandFunctor(void *data, DFGOperand o);

static DFGOperand operandOf(VirtualRegister r) { return r < 0 ? (DFGOperand){ DFG_OPERAND_LOCAL, -1 - r } : (DFGOperand){ DFG_OPERAND_ARGUMENT, r - CallFrame_thisArgumentOffset }; }
static VirtualRegister virtualRegisterOf(DFGOperand o) { return o.kind == DFG_OPERAND_ARGUMENT ? virtualRegisterForArgumentIncludingThis((uint32_t)o.value) : virtualRegisterForLocal((uint32_t)o.value); }
static int32_t stackOffsetOf(const InlineCallFrame *frame) { return frame ? frame->stackOffset : 0; }
static uint32_t tmpOffsetOf(const InlineCallFrame *frame) { return frame ? frame->tmpOffset : 0; }
static DFGOperand tmpOf(const InlineCallFrame *frame, uint32_t tmp) { return (DFGOperand){ DFG_OPERAND_TMP, (int32_t)(tmp + tmpOffsetOf(frame)) }; }
static bool isSameOperand(DFGOperand a, DFGOperand b) { return a.kind == b.kind && a.value == b.value; }
static bool isSameOrigin(CodeOrigin a, CodeOrigin b) { return a.bytecodeIndex == b.bytecodeIndex && a.inlineCallFrame == b.inlineCallFrame; }

const FullBytecodeLiveness *DFGGraph_livenessFor(DFGGraph *g, const CodeBlock *codeBlock)
{
    uint64_t *found = HashMap_find(&g->bytecodeLiveness, (uint64_t)(uintptr_t)codeBlock);
    if (found)
        return (const FullBytecodeLiveness *)(uintptr_t)*found;
    UnlinkedCodeBlock *unlinked = codeBlock->unlinkedCode;
    FullBytecodeLiveness *liveness = BytecodeLivenessAnalysis_computeFullLiveness(UnlinkedCodeBlock_livenessAnalysis(unlinked), g->arena, unlinked);
    HashMap_add(g->arena, &g->bytecodeLiveness, (uint64_t)(uintptr_t)codeBlock, (uint64_t)(uintptr_t)liveness, NULL);
    return liveness;
}

static bool isLocalLive(const uint64_t *bits, uint32_t local) { return bits[local / 64] >> local % 64 & 1; }

LivenessCalculationPoint DFGGraph_appropriateLivenessCalculationPoint(DFGGraph *g, CodeOrigin origin, bool isCallerOrigin)
{
    if (!isCallerOrigin)
        return LivenessCalculationPoint_BeforeUse;
    const CodeBlock *codeBlock = DFGGraph_baselineCodeBlockFor(g, origin.inlineCallFrame);
    switch ((uint32_t)JSInstructionStream_at(codeBlock->unlinkedCode->instructions, BytecodeIndex_offset(origin.bytecodeIndex)).opcodeID) {
    case op_call_varargs:
    case op_call_varargs_with_spread:
    case op_tail_call_varargs:
    case op_construct_varargs:
    case op_super_construct_varargs:
        return LivenessCalculationPoint_AfterUse;
    }
    return LivenessCalculationPoint_BeforeUse;
}

static uint32_t liveTmps(DFGGraph *g, CodeOrigin at) { return tmpLivenessForCheckpoint(DFGGraph_baselineCodeBlockFor(g, at.inlineCallFrame)->unlinkedCode, at.bytecodeIndex); }

static void forEachTmp(const InlineCallFrame *frame, uint32_t tmps, OperandFunctor *each, void *data)
{
    for (; tmps; tmps &= tmps - 1)
        each(data, tmpOf(frame, (uint32_t)__builtin_ctz(tmps)));
}

void DFGGraph_forAllLocalsAndTmpsLiveInBytecode(DFGGraph *g, CodeOrigin at, OperandFunctor *each, void *data)
{
    VirtualRegister exclusionStart = InvalidVirtualRegister, exclusionEnd = InvalidVirtualRegister;
    for (bool isCallerOrigin = false;; isCallerOrigin = true) {
        const InlineCallFrame *frame = at.inlineCallFrame;
        int32_t stackOffset = stackOffsetOf(frame);
        if (frame) {
            if (frame->isClosureCall)
                each(data, operandOf(stackOffset + CallFrameSlot_callee));
            if (InlineCallFrame_isVarargs(frame))
                each(data, operandOf(stackOffset + CallFrameSlot_argumentCountIncludingThis));
        }
        const CodeBlock *codeBlock = DFGGraph_baselineCodeBlockFor(g, frame);
        const uint64_t *live = FullBytecodeLiveness_getLiveness(DFGGraph_livenessFor(g, codeBlock), at.bytecodeIndex, DFGGraph_appropriateLivenessCalculationPoint(g, at, isCallerOrigin));
        for (uint32_t local = codeBlock->numCalleeLocals; local--;) {
            VirtualRegister r = stackOffset + virtualRegisterForLocal(local);
            if (r >= exclusionStart && r < exclusionEnd)
                continue;
            if (isLocalLive(live, local))
                each(data, operandOf(r));
        }
        if (BytecodeIndex_checkpoint(at.bytecodeIndex))
            forEachTmp(frame, liveTmps(g, at), each, data);
        if (!frame)
            return;
        exclusionStart = stackOffset + CallFrame_thisArgumentOffset;
        exclusionEnd = exclusionStart + (int32_t)frame->argumentsWithFixupCount;
        assert(exclusionStart < exclusionEnd);
        for (VirtualRegister r = exclusionStart; r < exclusionEnd; r++)
            each(data, operandOf(r));
        at = frame->directCaller;
    }
}

void DFGGraph_forAllLiveInBytecode(DFGGraph *g, CodeOrigin at, OperandFunctor *each, void *data)
{
    DFGGraph_forAllLocalsAndTmpsLiveInBytecode(g, at, each, data);
    for (uint32_t argument = g->operands.arguments; argument--;)
        each(data, (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)argument });
}

static bool isTmpLive(DFGGraph *g, uint32_t tmp, CodeOrigin at)
{
    for (;; at = at.inlineCallFrame->directCaller) {
        uint32_t offset = tmpOffsetOf(at.inlineCallFrame);
        if (tmp > offset + maxNumCheckpointTmps)
            return false;
        if (DFGGraph_baselineCodeBlockFor(g, at.inlineCallFrame)->unlinkedCode->numTmps && tmp >= offset) {
            uint32_t place = tmp - offset;
            return place < maxNumCheckpointTmps && liveTmps(g, at) >> place & 1;
        }
        if (!at.inlineCallFrame)
            return false;
    }
}

bool DFGGraph_isLiveInBytecode(DFGGraph *g, DFGOperand o, CodeOrigin at)
{
    if (o.kind == DFG_OPERAND_TMP)
        return isTmpLive(g, (uint32_t)o.value, at);
    VirtualRegister wanted = virtualRegisterOf(o);
    for (bool isCallerOrigin = false;; isCallerOrigin = true) {
        const InlineCallFrame *frame = at.inlineCallFrame;
        VirtualRegister r = wanted - stackOffsetOf(frame);
        if (r < CallFrame_headerSizeInRegisters) {
            if (r >= 0)
                return (frame->isClosureCall && r == CallFrameSlot_callee) || (InlineCallFrame_isVarargs(frame) && r == CallFrameSlot_argumentCountIncludingThis);
            const FullBytecodeLiveness *liveness = DFGGraph_livenessFor(g, DFGGraph_baselineCodeBlockFor(g, frame));
            return FullBytecodeLiveness_virtualRegisterIsLive(liveness, r, at.bytecodeIndex, DFGGraph_appropriateLivenessCalculationPoint(g, at, isCallerOrigin));
        }
        if (!frame || (uint32_t)(r - CallFrame_thisArgumentOffset) < frame->argumentsWithFixupCount)
            return true;
        at = frame->directCaller;
    }
}

typedef struct KillWalk { DFGGraph *graph; BitVector liveAfter; bool hasNoted; DFGOperand alreadyNoted; OperandFunctor *each; void *data; } KillWalk;

static uint32_t placeInLiveAfter(const DFGGraph *g, DFGOperand o) { return (o.kind == DFG_OPERAND_TMP ? g->operands.locals : 0) + (uint32_t)o.value; }

static void noteLiveAfter(void *data, DFGOperand o)
{
    KillWalk *w = data;
    BitVector_set(w->graph->arena, &w->liveAfter, placeInLiveAfter(w->graph, o));
}

static void killUnlessLiveAfter(void *data, DFGOperand o)
{
    KillWalk *w = data;
    if ((w->hasNoted && isSameOperand(o, w->alreadyNoted)) || BitVector_get(&w->liveAfter, placeInLiveAfter(w->graph, o)))
        return;
    w->each(w->data, o);
}

static void forAllKilledInOneFrame(DFGGraph *g, CodeOrigin before, CodeOrigin after, OperandFunctor *each, void *data)
{
    const InlineCallFrame *frame = before.inlineCallFrame;
    const CodeBlock *codeBlock = DFGGraph_baselineCodeBlockFor(g, frame);
    const FullBytecodeLiveness *liveness = DFGGraph_livenessFor(g, codeBlock);
    if (BytecodeIndex_checkpoint(after.bytecodeIndex))
        forEachTmp(frame, liveTmps(g, before) & ~liveTmps(g, after), each, data);
    else if (BytecodeIndex_checkpoint(before.bytecodeIndex))
        forEachTmp(frame, liveTmps(g, before), each, data);
    const uint64_t *liveBefore = FullBytecodeLiveness_getLiveness(liveness, before.bytecodeIndex, LivenessCalculationPoint_BeforeUse);
    const uint64_t *liveAfter = FullBytecodeLiveness_getLiveness(liveness, after.bytecodeIndex, LivenessCalculationPoint_BeforeUse);
    for (uint32_t local = 0; local < codeBlock->numCalleeLocals; local++) {
        if (isLocalLive(liveBefore, local) && !isLocalLive(liveAfter, local))
            each(data, operandOf(virtualRegisterForLocal(local) + stackOffsetOf(frame)));
    }
}

void DFG_forAllKilledOperands(DFGGraph *g, const DFGNode *nodeBefore, const DFGNode *nodeAfter, OperandFunctor *each, void *data)
{
    CodeOrigin before = nodeBefore->origin.forExit;
    if (!nodeAfter) {
        DFGGraph_forAllLiveInBytecode(g, before, each, data);
        return;
    }
    CodeOrigin after = nodeAfter->origin.forExit;
    KillWalk w = { .graph = g, .each = each, .data = data };
    if (nodeAfter->op == DFG_MovHint || nodeAfter->op == DFG_ZombieHint) {
        DFGOperand operand = DFGNode_unlinkedOperand(nodeAfter);
        if (DFGGraph_isLiveInBytecode(g, operand, after)) {
            each(data, operand);
            w.hasNoted = true;
            w.alreadyNoted = operand;
        }
    }
    if (isSameOrigin(before, after))
        return;
    if (before.inlineCallFrame == after.inlineCallFrame) {
        forAllKilledInOneFrame(g, before, after, each, data);
        return;
    }
    DFGGraph_forAllLocalsAndTmpsLiveInBytecode(g, after, noteLiveAfter, &w);
    DFGGraph_forAllLocalsAndTmpsLiveInBytecode(g, before, killUnlessLiveAfter, &w);
}

bool DFGGraph_willCatchExceptionInMachineFrame(DFGGraph *g, CodeOrigin at, CodeOrigin *catchOrigin, const UnlinkedHandlerInfo **handler)
{
    if (!g->hasExceptionHandlers)
        return false;
    for (;; at = at.inlineCallFrame->directCaller) {
        const UnlinkedHandlerInfo *found = UnlinkedCodeBlock_handlerForBytecodeIndex(DFGGraph_baselineCodeBlockFor(g, at.inlineCallFrame)->unlinkedCode, at.bytecodeIndex);
        if (found) {
            *catchOrigin = (CodeOrigin){ at.inlineCallFrame, BytecodeIndex_make(found->target, 0) };
            *handler = found;
            return true;
        }
        if (!at.inlineCallFrame)
            return false;
    }
}
