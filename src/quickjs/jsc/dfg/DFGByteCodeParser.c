/// After dfg/DFGByteCodeParser.cpp of JavaScriptCore (two-clause BSD): from the bytecode of Baseline and its profiles to blocks in LoadStore form. This file has the walk, the registers, the frame that the
/// other three parts write in, and the instructions of part P1; calls, intrinsics and properties stand in DFGByteCodeParserCalls.c, ...Intrinsics.c and ...Access.c.
///
/// A register is written in two steps: MovHint at once, SetLocal in front of the next instruction. An exit in between runs the instruction again in Baseline and finds the old value.
#include "DFGPlan.h"
#include "dfg_parser.h"
#include "DFGPhase.h"
#include "DFGEffects.h"
#include "executable.h"
#include "../runtime/StringImpl.h"
#include "osr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

FunctionRareData *JSFunction_rareData(const JSFunction *f);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx);
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFunctionGeneratorStructure(JSGlobalObject *ctx);

#define NONE DFG_NO_EDGE
#define U(node) DFG_untyped(node)
#define PTR(pointer) ((uint64_t)(uintptr_t)(pointer))

static _Noreturn void stopAt(const JSInstruction *i, const char *why)
{
    DFGGate_leave("instruction of the parser", opcodeTraits[i->opcodeID].name, 0);
    fprintf(stderr, "DFGByteCodeParser: %s: %s\n", opcodeTraits[i->opcodeID].name, why);
    abort();
}

static InlineCallFrame *inlineCallFrame(const DFGByteCodeParser *p) { return p->inlineStackTop->inlineCallFrame; }
static const UnlinkedCodeBlock *text(const DFGByteCodeParser *p) { return p->inlineStackTop->codeBlock->unlinkedCode; }
static uint32_t offsetNow(const DFGByteCodeParser *p) { return BytecodeIndex_offset(p->currentIndex); }
static uint32_t offsetBehind(const DFGByteCodeParser *p, const JSInstruction *i) { return offsetNow(p) + i->size; }
static VirtualRegister registerForArgument(uint32_t argument) { return (VirtualRegister)(CallFrameSlot_thisArgument + (int32_t)argument); }
static VirtualRegister registerForLocal(uint32_t local) { return (VirtualRegister)(-1 - (int32_t)local); }

static DFGOperand operandForRegister(VirtualRegister r)
{
    assert(!VirtualRegister_isConstant(r));
    if (VirtualRegister_isLocal(r))
        return (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)VirtualRegister_toLocal(r) };
    assert(VirtualRegister_isArgument(r));
    return (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)VirtualRegister_toArgument(r) };
}
static DFGOperand remapRegisterIn(const InlineCallFrame *frame, VirtualRegister r) { return operandForRegister(frame ? r + frame->stackOffset : r); }
static DFGOperand remapTmpIn(const InlineCallFrame *frame, uint32_t tmp) { return (DFGOperand){ DFG_OPERAND_TMP, (int32_t)(tmp + (frame ? frame->tmpOffset : 0)) }; }
DFGOperand DFGByteCodeParser_remapRegister(const DFGInlineStackEntry *e, VirtualRegister r)
{
    return DFGByteCodeParser_isTmpRegister(r) ? DFGByteCodeParser_remapTmp(e, (uint32_t)(r - DFGByteCodeParser_firstTmpRegister)) : remapRegisterIn(e->inlineCallFrame, r);
}
DFGOperand DFGByteCodeParser_remapTmp(const DFGInlineStackEntry *e, uint32_t tmp) { return remapTmpIn(e->inlineCallFrame, tmp); }

void DFGByteCodeParser_ensureLocals(DFGByteCodeParser *p, uint32_t locals)
{
    if (locals <= p->numLocals)
        return;
    p->numLocals = locals;
    DFGGraph_ensureLocals(p->graph, locals);
}

void DFGByteCodeParser_ensureTmps(DFGByteCodeParser *p, uint32_t tmps)
{
    if (tmps <= p->numTmps)
        return;
    p->numTmps = tmps;
    DFGGraph_ensureTmps(p->graph, tmps);
}

static uint32_t tmpOffsetForInlineeOf(const DFGInlineStackEntry *caller)
{
    return (caller->inlineCallFrame ? caller->inlineCallFrame->tmpOffset : 0) + caller->codeBlock->unlinkedCode->numTmps + caller->numPrivateTmps;
}

uint32_t DFGByteCodeParser_allocatePrivateTmps(DFGByteCodeParser *p, uint32_t count)
{
    DFGInlineStackEntry *top = p->inlineStackTop;
    uint32_t base = top->codeBlock->unlinkedCode->numTmps + top->numPrivateTmps;
    DFGByteCodeParser_ensureTmps(p, tmpOffsetForInlineeOf(top) + count);
    top->numPrivateTmps += count;
    return base;
}

CodeOrigin DFGByteCodeParser_currentCodeOrigin(const DFGByteCodeParser *p) { return (CodeOrigin){ inlineCallFrame(p), p->currentIndex }; }

static DFGNodeOrigin currentNodeOrigin(const DFGByteCodeParser *p)
{
    CodeOrigin here = DFGByteCodeParser_currentCodeOrigin(p);
    return (DFGNodeOrigin){ .semantic = CodeOrigin_isSet(p->currentSemanticOrigin) ? p->currentSemanticOrigin : here,
        .forExit = CodeOrigin_isSet(p->currentExitOrigin) ? p->currentExitOrigin : here, .exitOK = p->exitOK };
}

static DFGNode *append(DFGByteCodeParser *p, DFGNode *node)
{
    p->hasAnyForceOSRExits |= node->op == DFG_ForceOSRExit;
    DFGBasicBlock_append(p->graph, p->currentBlock, node);
    if (DFG_clobbersExitState(p->graph, node))
        p->exitOK = false;
    return node;
}

DFGNode *DFGByteCodeParser_addToGraph(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, uint64_t info2, DFGEdge a, DFGEdge b, DFGEdge c)
{
    return append(p, DFGGraph_addNode(p->graph, op, currentNodeOrigin(p), info, info2, a, b, c));
}

DFGNode *DFGByteCodeParser_addToGraphVarArg(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, uint64_t info2, uint32_t firstChild)
{
    assert(firstChild + p->numPassedVarArgs == p->graph->varArgChildren.size);
    DFGNode *node = append(p, DFGGraph_addVarArgNode(p->graph, op, currentNodeOrigin(p), info, info2, firstChild, p->numPassedVarArgs));
    p->numPassedVarArgs = 0;
    return node;
}

void DFGByteCodeParser_addVarArgChild(DFGByteCodeParser *p, DFGEdge child)
{
    Vector_append(p->graph->arena, &p->graph->varArgChildren, child);
    p->numPassedVarArgs++;
}

static DFGNode *add0(DFGByteCodeParser *p, DFGNodeType op) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, NONE, NONE, NONE); }
static DFGNode *add1(DFGByteCodeParser *p, DFGNodeType op, DFGNode *a) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, U(a), NONE, NONE); }
static DFGNode *add2(DFGByteCodeParser *p, DFGNodeType op, DFGNode *a, DFGNode *b) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, U(a), U(b), NONE); }
static DFGNode *frozenConstant(DFGByteCodeParser *p, DFGFrozenValue *value) { return DFGByteCodeParser_addToGraph(p, DFG_JSConstant, PTR(value), 0, NONE, NONE, NONE); }
DFGNode *DFGByteCodeParser_jsConstant(DFGByteCodeParser *p, JSValue constant) { return frozenConstant(p, DFGGraph_freezeStrong(p->graph, constant)); }
DFGNode *DFGByteCodeParser_weakJSConstant(DFGByteCodeParser *p, JSCell *cell) { return frozenConstant(p, DFGGraph_freeze(p->graph, (JSValue)(uintptr_t)cell)); }

void DFGByteCodeParser_emitExitOK(DFGByteCodeParser *p)
{
    p->exitOK = true;
    add0(p, DFG_ExitOK);
}

static bool isThisConstant(const DFGNode *node, JSValue value) { return DFGNode_isConstant(node) && DFGNode_constant(node)->value == value; }

void DFGByteCodeParser_addCheckIsConstant(DFGByteCodeParser *p, JSValue value, DFGNode *node)
{
    if (!isThisConstant(node, value))
        DFGByteCodeParser_addToGraph(p, DFG_CheckIsConstant, PTR(DFGGraph_freeze(p->graph, value)), 0, U(node), NONE, NONE);
}

void DFGByteCodeParser_addCheckIsConstantStrong(DFGByteCodeParser *p, JSValue value, DFGNode *node)
{
    if (isThisConstant(node, value))
        DFGNode_constant(node)->isStrong = true;
    else
        DFGByteCodeParser_addToGraph(p, DFG_CheckIsConstant, PTR(DFGGraph_freezeStrong(p->graph, value)), 0, U(node), NONE, NONE);
}

bool DFGByteCodeParser_hasExitSite(DFGByteCodeParser *p, ExitKind kind)
{
    const DFGInlineStackEntry *e = p->inlineStackTop;
    for (uint32_t i = 0; i < e->exitProfileCount; i++) {
        if (e->exitProfile[i].bytecodeIndex == p->currentIndex && e->exitProfile[i].kind == kind)
            return true;
    }
    return false;
}

static bool hasExitSiteAt(DFGByteCodeParser *p, BytecodeIndex at, ExitKind kind)
{
    BytecodeIndex now = p->currentIndex;
    p->currentIndex = at;
    bool answer = DFGByteCodeParser_hasExitSite(p, kind);
    p->currentIndex = now;
    return answer;
}

static void mergeHoistingFailed(DFGByteCodeParser *p, DFGVariableAccessData *variable, BytecodeIndex at)
{
    variable->structureCheckHoistingFailed |= hasExitSiteAt(p, at, ExitKind_BadCache);
    variable->checkArrayHoistingFailed |= hasExitSiteAt(p, at, ExitKind_BadIndexingType) || hasExitSiteAt(p, at, ExitKind_UnexpectedResizableArrayBufferView);
}

static DFGNode **atTail(DFGByteCodeParser *p, DFGOperand o)
{
    uint32_t index = DFGOperandCounts_operandIndex(p->graph->operands, o);
    assert(index < DFGOperandCounts_numberOfOperands(p->graph->operands));
    return &p->currentBlock->variablesAtTail[index];
}

/// getArgument and getLocalOrTmp.
DFGNode *DFGByteCodeParser_getDirect(DFGByteCodeParser *p, DFGOperand o)
{
    DFGNode *node = *atTail(p, o);
    DFGVariableAccessData *variable;
    if (node) {
        variable = DFGNode_variableAccessData(node);
        if (node->op == DFG_GetLocal)
            return node;
        if (node->op == DFG_SetLocal)
            return DFGEdge_node(node->children.child[0]);
    } else
        variable = DFGGraph_addVariableAccessData(p->graph, o);
    node = DFGByteCodeParser_addToGraph(p, DFG_GetLocal, PTR(variable), 0, NONE, NONE, NONE);
    CodeBlock *profiled = p->inlineStackTop->profiledBlock;
    Lock_lock(&profiled->lock);
    SpeculatedType prediction = CodeBlock_lazyOperandValueProfilePrediction(profiled, (LazyValueProfileKey){ p->currentIndex, DFGOperand_profileKey(o) });
    Lock_unlock(&profiled->lock);
    DFGVariableAccessData_predict(DFGNode_variableAccessData(node), prediction);
    *atTail(p, o) = node;
    return node;
}

static DFGNode *getConstant(DFGByteCodeParser *p, VirtualRegister r)
{
    uint32_t number = VirtualRegister_toConstantIndex(r);
    uint64_t *known = HashMap_find(&p->constants, number + 1);
    if (known)
        return (DFGNode *)(uintptr_t)*known;
    const CodeBlock *code = p->inlineStackTop->codeBlock;
    assert(number < code->constantRegisterCount);
    JSValue value = code->constantRegisters[number];
    const uint8_t *representations = code->unlinkedCode->constantsSourceCodeRepresentation;
    DFGNode *node;
    if (representations && representations[number] == SourceCodeRepresentation_Double) {
        double number64 = JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value);
        node = DFGByteCodeParser_addToGraph(p, DFG_DoubleConstant, PTR(DFGGraph_freezeStrong(p->graph, JSValue_fromDouble(number64))), 0, NONE, NONE, NONE);
    } else
        node = DFGByteCodeParser_jsConstant(p, value);
    bool isNew;
    HashMap_add(p->graph->arena, &p->constants, number + 1, PTR(node), &isNew);
    return node;
}

static DFGNode *getCallee(DFGByteCodeParser *p)
{
    const InlineCallFrame *frame = inlineCallFrame(p);
    if (frame) {
        if (!frame->isClosureCall)
            return DFGByteCodeParser_weakJSConstant(p, (JSCell *)(uintptr_t)frame->calleeRecovery->source.constant);
        return DFGByteCodeParser_getDirect(p, remapRegisterIn(frame, CallFrameSlot_callee));
    }
    struct FunctionExecutable *executable = p->graph->codeBlock->ownerExecutable;
    if (executable && ((const JSCell *)executable)->type == FunctionExecutableType) {
        JSCell *function = InferredValue_inferredValue(&executable->singleton);
        if (function) {
            DFGGraph_watchFunctionExecutable(p->graph, executable);
            return DFGByteCodeParser_weakJSConstant(p, function);
        }
    }
    return add0(p, DFG_GetCallee);
}

DFGNode *DFGByteCodeParser_get(DFGByteCodeParser *p, VirtualRegister r)
{
    if (VirtualRegister_isConstant(r))
        return getConstant(p, r);
    if (r == CallFrameSlot_callee)
        return getCallee(p);
    return DFGByteCodeParser_getDirect(p, DFGByteCodeParser_remapRegister(p->inlineStackTop, r));
}

static DFGArgumentPosition *findArgumentPosition(const DFGByteCodeParser *p, DFGOperand o)
{
    if (o.kind == DFG_OPERAND_TMP)
        return NULL;
    const DFGInlineStackEntry *e = p->inlineStackTop;
    if (o.kind == DFG_OPERAND_ARGUMENT) {
        while (e->inlineCallFrame)
            e = e->caller;
        return e->argumentPositions[o.value];
    }
    VirtualRegister r = registerForLocal((uint32_t)o.value);
    for (; e->inlineCallFrame; e = e->caller) {
        int32_t first = e->inlineCallFrame->stackOffset + CallFrameSlot_thisArgument;
        if (r >= first && r < first + (int32_t)e->argumentPositionCount)
            return e->argumentPositions[r - first];
    }
    return NULL;
}

static void addFlushOrPhantomLocal(DFGByteCodeParser *p, DFGNodeType op, DFGOperand o)
{
    DFGArgumentPosition *position = findArgumentPosition(p, o);
    DFGNode *node = *atTail(p, o);
    DFGVariableAccessData *variable = node ? DFGNode_variableAccessData(node) : DFGGraph_addVariableAccessData(p->graph, o);
    *atTail(p, o) = DFGByteCodeParser_addToGraph(p, op, PTR(variable), 0, NONE, NONE, NONE);
    if (position)
        Vector_append(p->graph->arena, &position->variables, variable);
}
void DFGByteCodeParser_flushDirect(DFGByteCodeParser *p, DFGOperand o) { addFlushOrPhantomLocal(p, DFG_Flush, o); }
void DFGByteCodeParser_phantomLocalDirect(DFGByteCodeParser *p, DFGOperand o) { addFlushOrPhantomLocal(p, DFG_PhantomLocal, o); }

static bool needsScopeRegister(const DFGGraph *g) { return g->hasDebuggerEnabled || g->codeBlock->unlinkedCode->usesCallEval; }

/// setArgument and setLocalOrTmp: what waited in the queue, or an immediate write.
static DFGNode *executeSetLocal(DFGByteCodeParser *p, const DFGDelayedSetLocal *d)
{
    DFGGraph *g = p->graph;
    CodeOrigin before = p->currentSemanticOrigin;
    p->currentSemanticOrigin = d->origin;
    bool isThis = d->operand.kind == DFG_OPERAND_ARGUMENT && !d->operand.value;
    DFGVariableAccessData *variable = NULL;
    if (d->operand.kind == DFG_OPERAND_ARGUMENT)
        variable = DFGGraph_addVariableAccessData(g, d->operand);
    if (d->setMode != ImmediateNakedSet) {
        if (isThis)
            DFGByteCodeParser_phantomLocalDirect(p, d->operand);
        else if (d->operand.kind == DFG_OPERAND_ARGUMENT || findArgumentPosition(p, d->operand))
            DFGByteCodeParser_flushDirect(p, d->operand);
        else if (d->operand.kind == DFG_OPERAND_LOCAL && needsScopeRegister(g) && registerForLocal((uint32_t)d->operand.value) == g->codeBlock->unlinkedCode->scopeRegister)
            DFGByteCodeParser_flushDirect(p, d->operand);
    }
    if (!variable)
        variable = DFGGraph_addVariableAccessData(g, d->operand);
    if (isThis && g->codeBlock->specializationKind == CodeForConstruct)
        variable->shouldNeverUnbox = true;
    mergeHoistingFailed(p, variable, d->origin.bytecodeIndex);
    DFGNode *node = DFGByteCodeParser_addToGraph(p, DFG_SetLocal, PTR(variable), 0, U(d->value), NONE, NONE);
    *atTail(p, d->operand) = node;
    p->currentSemanticOrigin = before;
    return node;
}

DFGNode *DFGByteCodeParser_setDirect(DFGByteCodeParser *p, DFGOperand o, DFGNode *value, DFGSetMode mode)
{
    DFGByteCodeParser_addToGraph(p, DFG_MovHint, DFGOperand_asBits(o), 0, U(value), NONE, NONE);
    p->exitOK = false;
    DFGDelayedSetLocal delayed = { DFGByteCodeParser_currentCodeOrigin(p), o, value, mode };
    if (mode != NormalSet)
        return executeSetLocal(p, &delayed);
    Vector_append(p->graph->arena, &p->setLocalQueue, delayed);
    return NULL;
}

DFGNode *DFGByteCodeParser_set(DFGByteCodeParser *p, VirtualRegister r, DFGNode *value, DFGSetMode mode)
{
    return DFGByteCodeParser_setDirect(p, DFGByteCodeParser_remapRegister(p->inlineStackTop, r), value, mode);
}

void DFGByteCodeParser_processSetLocalQueue(DFGByteCodeParser *p)
{
    Vector_for(&p->setLocalQueue, i)
        executeSetLocal(p, &p->setLocalQueue.data[i]);
    Vector_shrink(&p->setLocalQueue, 0);
}

BytecodeIndex DFGByteCodeParser_progressToNextCheckpoint(DFGByteCodeParser *p)
{
    p->currentIndex = BytecodeIndex_make(offsetNow(p), BytecodeIndex_checkpoint(p->currentIndex) + 1);
    p->exitOK = true;
    DFGByteCodeParser_processSetLocalQueue(p);
    return p->currentIndex;
}

/// flushImpl and flushForTerminalImpl have two users: the parser, and the pruning that runs behind it on a finished graph.
typedef struct LivenessPreserver {
    DFGGraph *graph;
    void *context;
    void (*flush)(void *context, InlineCallFrame *frame, DFGOperand o), (*phantomLocal)(void *context, InlineCallFrame *frame, DFGOperand o);
} LivenessPreserver;

static void flushFrame(const LivenessPreserver *l, InlineCallFrame *frame)
{
    uint32_t arguments = frame ? frame->argumentsWithFixupCount : DFGGraph_baselineCodeBlockFor(l->graph, NULL)->unlinkedCode->numParameters;
    if (frame && frame->isClosureCall)
        l->flush(l->context, frame, remapRegisterIn(frame, CallFrameSlot_callee));
    if (frame && InlineCallFrame_isVarargs(frame))
        l->flush(l->context, frame, remapRegisterIn(frame, CallFrameSlot_argumentCountIncludingThis));
    while (arguments--)
        l->flush(l->context, frame, remapRegisterIn(frame, registerForArgument(arguments)));
    if (needsScopeRegister(l->graph))
        l->flush(l->context, NULL, remapRegisterIn(NULL, l->graph->codeBlock->unlinkedCode->scopeRegister));
}

static void flushAllForTerminal(const LivenessPreserver *l, CodeOrigin origin)
{
    for (bool isCallerOrigin = false;; isCallerOrigin = true) {
        InlineCallFrame *frame = origin.inlineCallFrame;
        flushFrame(l, frame);
        CodeBlock *codeBlock = DFGGraph_baselineCodeBlockFor(l->graph, frame);
        const uint64_t *live = FullBytecodeLiveness_getLiveness(DFGGraph_livenessFor(l->graph, codeBlock), origin.bytecodeIndex, DFGGraph_appropriateLivenessCalculationPoint(l->graph, origin, isCallerOrigin));
        for (uint32_t local = codeBlock->unlinkedCode->numCalleeLocals; local--;) {
            if (live[local / 64] >> local % 64 & 1)
                l->phantomLocal(l->context, frame, remapRegisterIn(frame, registerForLocal(local)));
        }
        if (BytecodeIndex_checkpoint(origin.bytecodeIndex)) {
            uint32_t tmps = tmpLivenessForCheckpoint(codeBlock->unlinkedCode, origin.bytecodeIndex);
            for (uint32_t tmp = 0; tmp < 32; tmp++) {
                if (tmps >> tmp & 1)
                    l->phantomLocal(l->context, frame, remapTmpIn(frame, tmp));
            }
        }
        if (!frame)
            return;
        origin = frame->directCaller;
    }
}

static void flushInParser(void *context, InlineCallFrame *frame, DFGOperand o) { (void)frame; DFGByteCodeParser_flushDirect(context, o); }
static void phantomLocalInParser(void *context, InlineCallFrame *frame, DFGOperand o) { (void)frame; DFGByteCodeParser_phantomLocalDirect(context, o); }
static void flushNothing(void *context, InlineCallFrame *frame, DFGOperand o) { (void)context, (void)frame, (void)o; }

void DFGByteCodeParser_flush(DFGByteCodeParser *p, DFGInlineStackEntry *from) { flushFrame(&(LivenessPreserver){ p->graph, p, flushInParser, phantomLocalInParser }, from->inlineCallFrame); }
void DFGByteCodeParser_flushForReturn(DFGByteCodeParser *p) { DFGByteCodeParser_flush(p, p->inlineStackTop); }
void DFGByteCodeParser_flushForTerminal(DFGByteCodeParser *p)
{
    flushAllForTerminal(&(LivenessPreserver){ p->graph, p, flushInParser, phantomLocalInParser }, DFGByteCodeParser_currentCodeOrigin(p));
}

void DFGByteCodeParser_flushIfTerminal(DFGByteCodeParser *p, const DFGSwitchData *data)
{
    if (data->fallThrough.bytecodeIndex > offsetNow(p))
        return;
    Vector_for(&data->cases, i) {
        if (data->cases.data[i].target.bytecodeIndex > offsetNow(p))
            return;
    }
    DFGByteCodeParser_flushForTerminal(p);
}

void DFGByteCodeParser_noticeArgumentsUse(DFGByteCodeParser *p)
{
    for (uint32_t i = 0; i < p->inlineStackTop->argumentPositionCount; i++)
        p->inlineStackTop->argumentPositions[i]->shouldNeverUnbox = true;
}

void *DFGByteCodeParser_metadata(DFGByteCodeParser *p, const JSInstruction *i) { return MetadataTable_get(p->inlineStackTop->codeBlock->metadata, i->opcodeID, (uint32_t)i->metadataID); }

static SpeculatedType predictionOf(const DFGInlineStackEntry *e, BytecodeIndex at)
{
    CodeBlock *profiled = e->profiledBlock;
    if (JSInstructionStream_at(profiled->unlinkedCode->instructions, BytecodeIndex_offset(at)).opcodeID == op_call_ignore_result)
        return SpecFullTop;
    Lock_lock(&profiled->lock);
    ValueProfile *profile = CodeBlock_valueProfileForBytecodeIndex(profiled, at);
    SpeculatedType prediction = SpecNone;
    if (profile) {
        for (LazyValueProfile *l = atomic_load_explicit(&profiled->lazyValueProfiles.speculationFailureValueProfiles, memory_order_acquire); l; l = l->next) {
            if (l->key.bytecodeIndex == at)
                ValueProfile_computeUpdatedPredictionForExtraValue(profile, &l->specFailBucket);
        }
        prediction = ValueProfile_computeUpdatedPrediction(profile);
    }
    Lock_unlock(&profiled->lock);
    return prediction;
}

SpeculatedType DFGByteCodeParser_getPredictionWithoutOSRExit(DFGByteCodeParser *p)
{
    SpeculatedType prediction = predictionOf(p->inlineStackTop, p->currentIndex);
    if (prediction != SpecNone || (p->currentInstruction.opcodeID != op_tail_call && p->currentInstruction.opcodeID != op_tail_call_varargs))
        return prediction;
    if (!inlineCallFrame(p))
        return SpecFullTop;
    InlineCallFrameKind kind;
    const CodeOrigin *caller = InlineCallFrame_getCallerSkippingTailCalls(inlineCallFrame(p), &kind);
    if (!caller || kind == InlineCallFrame_SetterCall || kind == InlineCallFrame_ProxyObjectStoreCall || kind == InlineCallFrame_ProxyObjectInCall || kind == InlineCallFrame_ArraySortComparatorCall)
        return SpecFullTop;
    const DFGInlineStackEntry *e = p->inlineStackTop;
    while (e->inlineCallFrame != caller->inlineCallFrame)
        e = e->caller;
    return predictionOf(e, caller->bytecodeIndex);
}

SpeculatedType DFGByteCodeParser_getPrediction(DFGByteCodeParser *p)
{
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    if (prediction == SpecNone)
        add0(p, DFG_ForceOSRExit);
    return prediction;
}

DFGArrayMode DFGByteCodeParser_getArrayMode(DFGByteCodeParser *p, ArrayProfile *profile, DFGArrayAction action)
{
    CodeBlock *profiled = p->inlineStackTop->profiledBlock;
    Lock_lock(&profiled->lock);
    ArrayProfile_computeUpdatedPrediction(profile, profiled);
    ArrayProfile copy = *profile;
    Lock_unlock(&profiled->lock);
    return DFGArrayMode_fromObserved(&copy, action, ArrayProfile_hasFlag(&copy, ArrayProfileFlag_OutOfBounds));
}

/// binaryArithProfileForBytecodeIndex and unaryArithProfileForBytecodeIndex: the two lists have numbers of their own.
static const ArithProfile *arithProfile(const DFGByteCodeParser *p, bool *isBinary)
{
    const JSInstruction *i = &p->currentInstruction;
    const char *letters = opcodeTraits[i->opcodeID].operands, *place = strchr(letters, 'p');
    if (!place)
        return NULL;
    *isBinary = !strncmp(letters, "wrr", 3);
    const UnlinkedCodeBlock *u = p->inlineStackTop->profiledBlock->unlinkedCode;
    return (*isBinary ? u->binaryArithProfiles : u->unaryArithProfiles) + i->operands[place - letters];
}

DFGNode *DFGByteCodeParser_makeSafe(DFGByteCodeParser *p, DFGNode *node)
{
    bool overflowed = DFGByteCodeParser_hasExitSite(p, ExitKind_Overflow), hadNegativeZero = DFGByteCodeParser_hasExitSite(p, ExitKind_NegativeZero), isBinary = false;
    DFGNodeFlags flags = (overflowed ? NodeMayOverflowInt32InDFG : 0) | (hadNegativeZero ? NodeMayNegZeroInDFG : 0);
    const ArithProfile *a = arithProfile(p, &isBinary);
    enum { None, Results, Shift, Mul, Unary, Unsigned } rule = None;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wswitch"
    switch ((DFGNodeType)node->op) {
    case DFG_ArithAdd: case DFG_ArithSub: case DFG_ValueSub: case DFG_ValueAdd: case DFG_ArithBitAnd: case DFG_ValueBitAnd: case DFG_ArithBitOr: case DFG_ValueBitOr: case DFG_ArithBitXor: case DFG_ValueBitXor:
    case DFG_ArithBitRShift: case DFG_ValueBitRShift: case DFG_ArithBitLShift: case DFG_ValueBitLShift:
        rule = Results;
        break;
    case DFG_ArithBitURShift: case DFG_ValueBitURShift:
        rule = Shift;
        break;
    case DFG_ValueMul: case DFG_ArithMul:
        rule = isBinary ? Mul : None;
        break;
    case DFG_ValueNegate: case DFG_ArithNegate: case DFG_ValueBitNot: case DFG_ArithBitNot: case DFG_Inc: case DFG_Dec: case DFG_ToNumber: case DFG_ToNumeric:
        rule = isBinary ? None : Unary;
        break;
    case DFG_UInt32ToNumber:
        rule = isBinary ? None : Unsigned;
        break;
    }
#pragma clang diagnostic pop
    if (a && rule != None) {
        uint32_t unary = ArithProfile_argObservedType(a);
        bool sawDouble = ArithProfile_didObserveDouble(a) || (rule == Unary && unary & ObservedType_TypeNumber);
        bool baselineOverflow = ArithProfile_didObserve(a, ObservedResults_Int32Overflow) || (rule != Results && overflowed);
        if (rule != Unsigned) {
            flags |= sawDouble ? NodeMayHaveDoubleResult : 0;
            flags |= ArithProfile_didObserve(a, ObservedResults_NonNumeric) ? NodeMayHaveNonNumericResult : 0;
        }
        if (rule != Shift)
            flags |= baselineOverflow ? NodeMayOverflowInt32InBaseline : 0;
        if (rule == Results || rule == Mul || rule == Unary)
            flags |= ArithProfile_didObserve(a, ObservedResults_HeapBigInt) ? NodeMayHaveHeapBigIntResult : 0;
        if (rule == Mul)
            flags |= ArithProfile_didObserve(a, ObservedResults_Int52Overflow) ? NodeMayOverflowInt52 : 0;
        if (rule == Mul || rule == Unary)
            flags |= ArithProfile_didObserve(a, ObservedResults_NegZeroDouble) || hadNegativeZero ? NodeMayNegZeroInBaseline : 0;
    }
    DFGNode_mergeFlags(node, flags);
    return node;
}

static DFGNode *makeDivSafe(DFGByteCodeParser *p, DFGNode *node)
{
    bool isBinary;
    DFGNodeFlags flags = (DFGByteCodeParser_hasExitSite(p, ExitKind_Overflow) ? NodeMayOverflowInt32InDFG : 0) | (DFGByteCodeParser_hasExitSite(p, ExitKind_NegativeZero) ? NodeMayNegZeroInDFG : 0);
    const ArithProfile *a = arithProfile(p, &isBinary);
    if (a && (ArithProfile_didObserve(a, ObservedResults_Int32Overflow) || ArithProfile_didObserveDouble(a)))
        flags |= NodeMayOverflowInt32InBaseline | NodeMayNegZeroInBaseline;
    if (a && ArithProfile_didObserve(a, ObservedResults_HeapBigInt))
        flags |= NodeMayHaveHeapBigIntResult;
    DFGNode_mergeFlags(node, flags);
    return node;
}

static void appendBlock(DFGByteCodeParser *p, DFGBasicBlock *b)
{
    b->index = p->graph->blocks.size;
    Vector_append(p->graph->arena, &p->graph->blocks, b);
}

DFGBasicBlock *DFGByteCodeParser_allocateUntargetableBlock(DFGByteCodeParser *p)
{
    DFGBasicBlock *b = DFGBasicBlock_new(p->graph, invalidBytecodeIndex, 1);
    appendBlock(p, b);
    return b;
}

void DFGByteCodeParser_makeBlockTargetable(DFGByteCodeParser *p, DFGBasicBlock *b, BytecodeIndex index)
{
    DFGInlineStackEntry *top = p->inlineStackTop;
    assert(b->bytecodeBegin == invalidBytecodeIndex);
    assert(!top->blockLinkingTargets.size || BytecodeIndex_offset(Vector_last(&top->blockLinkingTargets)->bytecodeBegin) < BytecodeIndex_offset(index));
    b->bytecodeBegin = index;
    Vector_append(p->graph->arena, &top->blockLinkingTargets, b);
}

DFGBasicBlock *DFGByteCodeParser_allocateTargetableBlock(DFGByteCodeParser *p, BytecodeIndex index)
{
    DFGBasicBlock *b = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGByteCodeParser_makeBlockTargetable(p, b, index);
    return b;
}

void DFGByteCodeParser_addJumpTo(DFGByteCodeParser *p, DFGBasicBlock *b)
{
    assert(!DFGBasicBlock_terminal(p->currentBlock, NULL));
    DFGByteCodeParser_addToGraph(p, DFG_Jump, PTR(b), 0, NONE, NONE, NONE);
    p->currentBlock->isLinked = true;
}

static void noteUnlinked(DFGByteCodeParser *p)
{
    assert(!p->currentBlock->isLinked);
    Vector_append(p->graph->arena, &p->inlineStackTop->unlinkedBlocks, p->currentBlock);
}

static DFGBasicBlock *blockForOffset(const DFGInlineStackEntry *e, uintptr_t offset)
{
    uint32_t low = 0, high = e->blockLinkingTargets.size;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        uint32_t begin = BytecodeIndex_offset(e->blockLinkingTargets.data[middle]->bytecodeBegin);
        if (begin == offset)
            return e->blockLinkingTargets.data[middle];
        if (begin < offset)
            low = middle + 1;
        else
            high = middle;
    }
    fprintf(stderr, "DFGByteCodeParser: no block begins at %u\n", (unsigned)offset);
    abort();
}

void DFGByteCodeParser_linkBlocks(DFGByteCodeParser *p, DFGInlineStackEntry *e)
{
    (void)p;
    Vector_for(&e->unlinkedBlocks, i) {
        DFGBasicBlock *b = e->unlinkedBlocks.data[i];
        DFGNode *terminal = DFGBasicBlock_terminal(b, NULL);
        assert(!b->isLinked && terminal);
        if (terminal->op == DFG_Jump)
            terminal->opInfo = PTR(blockForOffset(e, terminal->opInfo));
        else if (terminal->op == DFG_Branch) {
            DFGBranchData *data = DFGNode_branchData(terminal);
            data->taken.block = blockForOffset(e, data->taken.bytecodeIndex);
            data->notTaken.block = blockForOffset(e, data->notTaken.bytecodeIndex);
        } else {
            assert(terminal->op == DFG_Switch);
            DFGSwitchData *data = DFGNode_switchData(terminal);
            Vector_for(&data->cases, k)
                data->cases.data[k].target.block = blockForOffset(e, data->cases.data[k].target.bytecodeIndex);
            data->fallThrough.block = blockForOffset(e, data->fallThrough.bytecodeIndex);
        }
        b->isLinked = true;
    }
}

void DFGByteCodeParser_clearCaches(DFGByteCodeParser *p) { p->constants = (HashMap){ 0 }; }
void DFGByteCodeParser_prepareToParseBlock(DFGByteCodeParser *p)
{
    DFGByteCodeParser_clearCaches(p);
    assert(!p->setLocalQueue.size);
}

void DFGByteCodeParser_pushInlineStackEntry(DFGByteCodeParser *p, DFGInlineStackEntry *e, CodeBlock *codeBlock, JSCell *callee, const DFGOperand *returnValue, VirtualRegister inlineCallFrameStart, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind, DFGBasicBlock *continuationBlock)
{
    DFGGraph *g = p->graph;
    UnlinkedCodeBlock *u = codeBlock->unlinkedCode;
    *e = (DFGInlineStackEntry){ .caller = p->inlineStackTop, .codeBlock = codeBlock, .profiledBlock = codeBlock, .continuationBlock = continuationBlock, .hasReturnValue = returnValue };
    if (returnValue)
        e->returnValue = *returnValue;
    Lock_lock(&u->lock);
    FrequentExitSite *sites = Arena_allocate(g->arena, (u->exitProfileCount + 1) * sizeof *sites);
    if (u->exitProfileCount)
        memcpy(sites, u->exitProfile, u->exitProfileCount * sizeof *sites);
    e->exitProfile = sites;
    e->exitProfileCount = u->exitProfileCount;
    Lock_unlock(&u->lock);
    if (CodeBlock_jitType(e->profiledBlock) == JITType_BaselineJIT)
        CodeBlock_getICStatusMap(g->arena, e->profiledBlock, &e->baselineMap);
    e->optimizedContext = Arena_allocate(g->arena, sizeof *e->optimizedContext);
    CodeBlock *optimized = e->optimizedContext->optimizedCodeBlock = CodeBlock_replacement(e->profiledBlock);
    if (Options.usePolyvariantDevirtualization && optimized)
        CodeBlock_getICStatusMap(g->arena, optimized, &e->optimizedContext->map);
    if (p->icContextStack.size == sizeof p->icContextStack.contexts / sizeof *p->icContextStack.contexts)
        abort();
    p->icContextStack.contexts[p->icContextStack.size++] = e->optimizedContext;
    uint32_t withFixup = argumentCountIncludingThis > u->numParameters ? argumentCountIncludingThis : u->numParameters;
    e->identifierRemap = Arena_allocate(g->arena, (u->identifierCount + 1) * sizeof *e->identifierRemap);
    if (e->caller) {
        InlineCallFrame *frame = DFGPlan_newInlineCallFrame(g->arena, p->plan, withFixup);
        frame->baselineCodeBlock = codeBlock;
        frame->tmpOffset = tmpOffsetForInlineeOf(e->caller);
        frame->stackOffset = inlineCallFrameStart - CallFrameSlot_thisArgument;
        frame->argumentCountIncludingThis = argumentCountIncludingThis;
        frame->isClosureCall = !callee;
        if (callee)
            *frame->calleeRecovery = (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = (JSValue)(uintptr_t)callee };
        frame->directCaller = DFGByteCodeParser_currentCodeOrigin(p);
        frame->kind = kind;
        e->inlineCallFrame = e->optimizedContext->inlineCallFrame = frame;
        for (uint32_t i = 0; i < u->identifierCount; i++) {
            uint32_t number = 0;
            while (number < g->identifiers.size && g->identifiers.data[number] != u->identifiers[i])
                number++;
            if (number == g->identifiers.size)
                Vector_append(g->arena, &g->identifiers, u->identifiers[i]);
            e->identifierRemap[i] = number;
        }
    } else {
        for (uint32_t i = 0; i < u->identifierCount; i++) {
            Vector_append(g->arena, &g->identifiers, u->identifiers[i]);
            e->identifierRemap[i] = i;
        }
    }
    e->switchRemap = Arena_allocate(g->arena, (u->switchJumpTableCount + 1) * sizeof *e->switchRemap);
    for (uint32_t i = 0; i < u->switchJumpTableCount; i++) {
        e->switchRemap[i] = g->unlinkedSwitchJumpTables.size;
        Vector_append(g->arena, &g->unlinkedSwitchJumpTables, &u->unlinkedSwitchJumpTables[i]);
        Vector_append(g->arena, &g->switchJumpTables, NULL);
    }
    e->stringSwitchRemap = Arena_allocate(g->arena, (u->stringSwitchJumpTableCount + 1) * sizeof *e->stringSwitchRemap);
    for (uint32_t i = 0; i < u->stringSwitchJumpTableCount; i++) {
        e->stringSwitchRemap[i] = g->unlinkedStringSwitchJumpTables.size;
        Vector_append(g->arena, &g->unlinkedStringSwitchJumpTables, &u->unlinkedStringSwitchJumpTables[i]);
        Vector_append(g->arena, &g->stringSwitchJumpTables, NULL);
    }
    e->argumentPositionCount = withFixup;
    e->argumentPositions = Arena_allocate(g->arena, withFixup * sizeof *e->argumentPositions);
    for (uint32_t i = 0; i < withFixup; i++) {
        e->argumentPositions[i] = Arena_allocate(g->arena, sizeof **e->argumentPositions);
        Vector_append(g->arena, &g->argumentPositions, e->argumentPositions[i]);
    }
    p->inlineStackTop = e;
}

void DFGByteCodeParser_popInlineStackEntry(DFGByteCodeParser *p)
{
    assert(p->icContextStack.contexts[p->icContextStack.size - 1] == p->inlineStackTop->optimizedContext);
    p->icContextStack.size--;
    p->inlineStackTop = p->inlineStackTop->caller;
}

static bool hasTailCalls(const UnlinkedCodeBlock *u)
{
    for (uint32_t at = 0; at < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, at);
        if (i.opcodeID == op_tail_call || i.opcodeID == op_tail_call_varargs)
            return true;
        at += i.size;
    }
    return false;
}

static void branch(DFGByteCodeParser *p, DFGNode *condition, uint32_t taken, uint32_t notTaken)
{
    assert(taken > offsetNow(p) || notTaken > offsetNow(p));
    DFGBranchData *data = Arena_allocate(p->graph->arena, sizeof *data);
    data->taken.bytecodeIndex = taken;
    data->notTaken.bytecodeIndex = notTaken;
    DFGByteCodeParser_addToGraph(p, DFG_Branch, PTR(data), 0, U(condition), NONE, NONE);
}

/// `jumpsIfTrue` false: the jump is the way of a condition that does not hold.
static void branchOn(DFGByteCodeParser *p, const JSInstruction *i, DFGNode *condition, bool jumpsIfTrue)
{
    uint32_t target = offsetNow(p) + (uint32_t)UnlinkedCodeBlock_jumpOffset(text(p), offsetNow(p), i), next = offsetBehind(p, i);
    branch(p, condition, jumpsIfTrue ? target : next, jumpsIfTrue ? next : target);
}

static void compareAndBranch(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, bool jumpsIfTrue)
{
    DFGNode *left = DFGByteCodeParser_get(p, i->operands[0]), *right = DFGByteCodeParser_get(p, i->operands[1]);
    branchOn(p, i, add2(p, op, left, right), jumpsIfTrue);
}

static void compareNullAndBranch(DFGByteCodeParser *p, const JSInstruction *i, bool jumpsIfTrue)
{
    DFGNode *value = DFGByteCodeParser_get(p, i->operands[0]);
    branchOn(p, i, add2(p, DFG_CompareEq, value, DFGByteCodeParser_jsConstant(p, ValueNull)), jumpsIfTrue);
}

static void setResult(DFGByteCodeParser *p, const JSInstruction *i, DFGNode *value) { DFGByteCodeParser_set(p, i->operands[0], value, NormalSet); }
static void unary(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op) { setResult(p, i, add1(p, op, DFGByteCodeParser_get(p, i->operands[1]))); }
static void binary(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op)
{
    DFGNode *left = DFGByteCodeParser_get(p, i->operands[1]), *right = DFGByteCodeParser_get(p, i->operands[2]);
    setResult(p, i, add2(p, op, left, right));
}

static bool hasNumberResult(const DFGNode *n) { return (n->flags & NodeResultMask) == NodeResultNumber; }
static bool hasNumberOrAnyIntResult(const DFGNode *n) { return hasNumberResult(n) || (n->flags & NodeResultMask) == NodeResultInt32 || (n->flags & NodeResultMask) == NodeResultInt52; }

/// The node for numbers if both sides have said that they are some, else the one for any value.
static DFGNode *arithmetic(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType numbers, DFGNodeType values, bool (*isNumber)(const DFGNode *n))
{
    DFGNode *left = DFGByteCodeParser_get(p, i->operands[1]), *right = DFGByteCodeParser_get(p, i->operands[2]);
    return add2(p, isNumber(left) && isNumber(right) ? numbers : values, left, right);
}
static void safeArithmetic(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType numbers, DFGNodeType values, bool (*isNumber)(const DFGNode *n)) { setResult(p, i, DFGByteCodeParser_makeSafe(p, arithmetic(p, i, numbers, values, isNumber))); }

static void addCase(DFGByteCodeParser *p, DFGSwitchData *data, DFGLazyJSValue value, uint32_t target)
{
    if (target == data->fallThrough.bytecodeIndex)
        return;
    DFGSwitchCase one = { .value = value };
    one.target.bytecodeIndex = target;
    Vector_append(p->graph->arena, &data->cases, one);
}

/// LazyJSValue::knownStringImpl(graph, char): the graph holds the text until the plan ends.
static StringImpl *letterOfGraph(DFGGraph *g, uint16_t letter)
{
    StringImpl *s = StringImpl_create8BitIfPossible(&letter, 1);
    bool isNew;
    HashMap_add(g->arena, &g->localStrings, PTR(s), 0, &isNew);
    return s;
}

static void addSimpleCase(DFGByteCodeParser *p, DFGSwitchData *data, int32_t value, int32_t distance)
{
    DFGLazyJSValue v;
    if (data->kind == DFG_SwitchImm)
        v = (DFGLazyJSValue){ .kind = DFG_KnownValue, .value = DFGGraph_freeze(p->graph, JSValue_fromInt32(value)) };
    else
        v = (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = letterOfGraph(p->graph, (uint16_t)value) };
    addCase(p, data, v, offsetNow(p) + (uint32_t)distance);
}

static void parseSwitch(DFGByteCodeParser *p, const JSInstruction *i, DFGSwitchKind kind)
{
    DFGGraph *g = p->graph;
    DFGSwitchData *data = Arena_allocate(g->arena, sizeof *data);
    data->kind = (uint8_t)kind;
    if (kind == DFG_SwitchString) {
        data->switchTableIndex = p->inlineStackTop->stringSwitchRemap[i->operands[0]];
        const UnlinkedStringJumpTable *table = g->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
        data->fallThrough.bytecodeIndex = offsetNow(p) + (uint32_t)table->defaultOffset;
        for (uint32_t k = 0; k < table->size; k++)
            addCase(p, data, (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = table->offsetTable[k].key }, offsetNow(p) + (uint32_t)table->offsetTable[k].branchOffset);
        bool onlyLetters = data->cases.size;
        Vector_for(&data->cases, k)
            onlyLetters &= data->cases.data[k].value.letters->length == 1;
        if (onlyLetters) {
            data->kind = DFG_SwitchChar;
            data->switchTableIndex = UINT32_MAX;
        }
    } else {
        data->switchTableIndex = p->inlineStackTop->switchRemap[i->operands[0]];
        const UnlinkedSimpleJumpTable *table = g->unlinkedSwitchJumpTables.data[data->switchTableIndex];
        data->fallThrough.bytecodeIndex = offsetNow(p) + (uint32_t)table->defaultOffset;
        if (table->isList) {
            data->switchTableIndex = UINT32_MAX;
            for (uint32_t k = 0; k < table->size; k += 2)
                addSimpleCase(p, data, table->branchOffsets[k], table->branchOffsets[k + 1]);
        } else {
            for (uint32_t k = 0; k < table->size; k++) {
                if (table->branchOffsets[k])
                    addSimpleCase(p, data, (int32_t)((uint32_t)table->min + k), table->branchOffsets[k]);
            }
        }
    }
    DFGByteCodeParser_addToGraph(p, DFG_Switch, PTR(data), 0, U(DFGByteCodeParser_get(p, i->operands[1])), NONE, NONE);
    DFGByteCodeParser_flushIfTerminal(p, data);
}

static void parseEnter(DFGByteCodeParser *p)
{
    const UnlinkedCodeBlock *u = text(p);
    DFGNode *undefined = DFGByteCodeParser_jsConstant(p, ValueUndefined);
    for (uint32_t i = 0; i < u->numVars; i++)
        DFGByteCodeParser_set(p, registerForLocal(i), undefined, ImmediateNakedSet);
    if (hasTailCalls(u)) {
        DFGBasicBlock *entry = p->inlineStackTop->entryBlockForRecursiveTailCall = DFGByteCodeParser_allocateUntargetableBlock(p);
        DFGByteCodeParser_addJumpTo(p, entry);
        p->currentBlock = entry;
        DFGByteCodeParser_prepareToParseBlock(p);
    }
    DFGNode *callee = DFGByteCodeParser_get(p, CallFrameSlot_callee), *scope;
    if (u->codeType == EvalCode)
        scope = add1(p, DFG_GetEvalScope, callee);
    else if (DFGNode_isConstant(callee))
        scope = DFGByteCodeParser_weakJSConstant(p, (JSCell *)((JSFunction *)(uintptr_t)DFGNode_constant(callee)->value)->scopeChain);
    else
        scope = add1(p, DFG_GetScope, callee);
    DFGByteCodeParser_set(p, u->scopeRegister, scope, NormalSet);
    DFGByteCodeParser_emitExitOK(p);
}

/// Bun's fork: the InvalidationPoint that stands for op_check_traps carries 1, and CSE then leaves it in its loop (isVMTrapsBreakpointSite).
static void checkTraps(DFGByteCodeParser *p)
{
    if (p->plan->usePollingTraps || p->plan->base.mode == JITCompilationMode_UnlinkedDFG)
        add0(p, DFG_CheckTraps);
    else
        DFGByteCodeParser_addToGraph(p, DFG_InvalidationPoint, 1, 0, NONE, NONE, NONE);
}

static void parseReturn(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGInlineStackEntry *top = p->inlineStackTop;
    DFGNode *value = DFGByteCodeParser_get(p, i->operands[0]);
    if (!top->inlineCallFrame) {
        add1(p, DFG_Return, value);
        DFGByteCodeParser_flushForReturn(p);
        return;
    }
    DFGByteCodeParser_flushForReturn(p);
    if (top->hasReturnValue)
        DFGByteCodeParser_setDirect(p, top->returnValue, value, ImmediateSetWithFlush);
    if (!top->continuationBlock && offsetBehind(p, i) != text(p)->instructionsSize)
        top->continuationBlock = DFGByteCodeParser_allocateUntargetableBlock(p);
    if (top->continuationBlock)
        DFGByteCodeParser_addJumpTo(p, top->continuationBlock);
    else
        top->continuationBlock = p->currentBlock;
}

static void setArgumentsDefinitely(DFGByteCodeParser *p, BytecodeIndex exitAt, const SpeculatedType *predictions, bool movesExit)
{
    DFGGraph *g = p->graph;
    DFGNode **arguments = Arena_allocate(g->arena, p->numArguments * sizeof *arguments);
    for (uint32_t argument = 0; argument < p->numArguments; argument++) {
        DFGOperand o = { DFG_OPERAND_ARGUMENT, (int32_t)argument };
        DFGVariableAccessData *variable = DFGGraph_addVariableAccessData(g, o);
        if (predictions)
            DFGVariableAccessData_predict(variable, predictions[argument]);
        mergeHoistingFailed(p, variable, exitAt);
        DFGNode *node = DFGByteCodeParser_addToGraph(p, DFG_SetArgumentDefinitely, PTR(variable), 0, NONE, NONE, NONE);
        if (movesExit)
            node->origin.forExit.bytecodeIndex = exitAt;
        assert(!*atTail(p, o));
        *atTail(p, o) = arguments[argument] = node;
    }
    Vector_append(g->arena, &g->rootToArguments, { p->currentBlock, arguments });
}

/// No entry while one operand was never sampled: the interpreter may still be filling the buffer, and SpecNone means code that never ran.
static void parseCatch(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGGraph *g = p->graph;
    g->hasExceptionHandlers = true;
    if (inlineCallFrame(p) || p->plan->base.mode == JITCompilationMode_FTLForOSREntry)
        return;
    assert(!p->currentBlock->nodes.size);
    OpCatch_Metadata *metadata = DFGByteCodeParser_metadata(p, i);
    ValueProfileAndVirtualRegisterBuffer *buffer = atomic_load_explicit(&metadata->buffer, memory_order_acquire);
    if (!buffer)
        return;
    SpeculatedType *predictions = Arena_allocate(g->arena, buffer->size * sizeof *predictions);
    for (uint32_t k = 0; k < buffer->size; k++) {
        predictions[k] = ValueProfile_computeUpdatedPrediction(&buffer->data[k].profile);
        if (predictions[k] == SpecNone)
            return;
    }
    p->currentBlock->isCatchEntrypoint = true;
    Vector_append(g->arena, &g->roots, p->currentBlock);
    SpeculatedType *arguments = Arena_allocate(g->arena, p->numArguments * sizeof *arguments);
    p->exitOK = false;
    uint32_t locals = 0;
    for (uint32_t k = 0; k < buffer->size; k++) {
        VirtualRegister r = buffer->data[k].operand;
        SpeculatedType prediction = predictions[k];
        if (VirtualRegister_isArgument(r)) {
            assert(VirtualRegister_toArgument(r) < p->numArguments);
            arguments[VirtualRegister_toArgument(r)] = prediction;
            continue;
        }
        DFGOperand o = operandForRegister(r);
        DFGNode *value = DFGByteCodeParser_addToGraph(p, DFG_ExtractCatchLocal, locals++, prediction, NONE, NONE, NONE);
        DFGByteCodeParser_addToGraph(p, DFG_MovHint, DFGOperand_asBits(o), 0, U(value), NONE, NONE);
        Vector_append(g->arena, &p->setLocalQueue, (DFGDelayedSetLocal){ DFGByteCodeParser_currentCodeOrigin(p), o, value, ImmediateNakedSet });
    }
    if (locals)
        add0(p, DFG_ClearCatchLocals);
    if (!g->hasMaxLocalsForCatchOSREntry || g->maxLocalsForCatchOSREntry < locals)
        g->maxLocalsForCatchOSREntry = locals;
    g->hasMaxLocalsForCatchOSREntry = true;
    DFGByteCodeParser_emitExitOK(p);
    setArgumentsDefinitely(p, BytecodeIndex_make(offsetBehind(p, i), 0), arguments, true);
}

static void parseStrcat(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGNode *operands[3] = { 0 };
    uint32_t count = 0;
    for (int32_t k = 0; k < i->operands[2]; k++) {
        if (count == 3) {
            operands[0] = DFGByteCodeParser_addToGraph(p, DFG_StrCat, 0, 0, U(operands[0]), U(operands[1]), U(operands[2]));
            operands[1] = operands[2] = NULL;
            count = 1;
        }
        operands[count++] = DFGByteCodeParser_get(p, i->operands[1] - k);
    }
    setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_StrCat, 0, 0, U(operands[0]), U(operands[1]), U(operands[2])));
}

static bool parseJumpIfNotPointer(DFGByteCodeParser *p, const JSInstruction *i)
{
    JSValue constant = p->inlineStackTop->codeBlock->constantRegisters[VirtualRegister_toConstantIndex(i->operands[1])];
    DFGNode *child = DFGByteCodeParser_get(p, i->operands[0]);
    if (((OpJneqPtr_Metadata *)DFGByteCodeParser_metadata(p, i))->hasJumped) {
        branchOn(p, i, DFGByteCodeParser_addToGraph(p, DFG_CompareEqPtr, PTR(DFGGraph_freezeStrong(p->graph, constant)), 0, U(child), NONE, NONE), false);
        return true;
    }
    uint32_t target = offsetNow(p) + (uint32_t)UnlinkedCodeBlock_jumpOffset(text(p), offsetNow(p), i);
    flushAllForTerminal(&(LivenessPreserver){ p->graph, p, flushNothing, phantomLocalInParser }, (CodeOrigin){ inlineCallFrame(p), BytecodeIndex_make(target, 0) });
    DFGByteCodeParser_addCheckIsConstantStrong(p, constant, child);
    return false;
}

static JSFunction *functionOf(const DFGNode *n)
{
    if (!DFGNode_isConstant(n))
        return NULL;
    JSValue value = DFGNode_constant(n)->value;
    return JSValue_isCell(value) && JSValue_asCell(value)->type == JSFunctionType ? (JSFunction *)(uintptr_t)value : NULL;
}

/// The callee that Baseline has seen here, if it was always the same and an exit has not said otherwise.
static JSCell *cachedCallee(DFGByteCodeParser *p, const JSInstruction *i)
{
    JSCell *cached = __atomic_load_n((JSCell **)&((CachedCallee_Metadata *)DFGByteCodeParser_metadata(p, i))->cachedCallee, __ATOMIC_ACQUIRE);
    return cached && cached != JSCell_seenMultipleCalleeObjects && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue) ? cached : NULL;
}

static JSFunction *functionOfCallee(DFGByteCodeParser *p, const JSInstruction *i, DFGNode *callee)
{
    JSFunction *function = functionOf(callee);
    JSCell *cached = function ? NULL : cachedCallee(p, i);
    if (!cached)
        return function;
    assert(cached->type == JSFunctionType);
    DFGByteCodeParser_addCheckIsConstant(p, (JSValue)(uintptr_t)cached, callee);
    return (JSFunction *)(void *)cached;
}

/// What `new` of this function makes stays the same: its FunctionRareData, if the graph can build on it.
static FunctionRareData *validRareData(DFGByteCodeParser *p, const JSFunction *function)
{
    FunctionRareData *rareData = function ? JSFunction_rareData(function) : NULL;
    JSGlobalObject *realm = p->inlineStackTop->codeBlock->globalObject;
    return rareData && InlineWatchpointSet_isStillValid(&rareData->allocationProfileWatchpointSet) && WatchpointSet_isStillValid(&JSGlobalObject_watchpoints(realm)->structureCacheClearedWatchpointSet) ? rareData : NULL;
}

static void watchRareData(DFGByteCodeParser *p, FunctionRareData *rareData)
{
    DFGGraph *g = p->graph;
    JSGlobalObject *realm = p->inlineStackTop->codeBlock->globalObject;
    DFGGraph_freeze(g, (JSValue)(uintptr_t)rareData);
    DesiredWatchpoints_addLazilyInlineSet(g->arena, &p->plan->watchpoints, &rareData->allocationProfileWatchpointSet);
    DFGGraph_freeze(g, (JSValue)(uintptr_t)JSGlobalObject_cell(realm));
    DesiredWatchpoints_addLazilySet(g->arena, &p->plan->watchpoints, &JSGlobalObject_watchpoints(realm)->structureCacheClearedWatchpointSet);
}

static DFGNode *addWithStructure(DFGByteCodeParser *p, DFGNodeType op, Structure *structure, uint64_t info2) { return DFGByteCodeParser_addToGraph(p, op, PTR(DFGGraph_registerStructure(p->graph, structure)), info2, NONE, NONE, NONE); }

static void parseToThis(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGNode *value = DFGByteCodeParser_get(p, i->operands[0]);
    const OpToThis_Metadata *metadata = DFGByteCodeParser_metadata(p, i);
    StructureID id = __atomic_load_n(&metadata->cachedStructureID, __ATOMIC_ACQUIRE);
    Structure *structure = id ? StructureID_decode(id) : NULL;
    bool isScope = structure && Structure_type(structure) >= FirstScopeType && Structure_type(structure) <= LastScopeType;
    if (metadata->toThisStatus != ToThisOK || !structure || !Structure_isObject(structure) || isScope || DFGByteCodeParser_hasExitSite(p, ExitKind_BadCache)
        || (value->op == DFG_GetLocal && DFGNode_variableAccessData(value)->structureCheckHoistingFailed)) {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGByteCodeParser_set(p, i->operands[0], DFGByteCodeParser_addToGraph(p, DFG_ToThis, !i->operands[1], prediction, U(value), NONE, NONE), NormalSet);
        return;
    }
    StructureSet *set = DFGGraph_addStructureSet(p->graph, 1);
    set->list[set->size++] = DFGGraph_registerStructure(p->graph, structure);
    DFGByteCodeParser_addToGraph(p, DFG_CheckStructure, PTR(set), 0, U(value), NONE, NONE);
}

static uint32_t identifierNumberInGraph(DFGGraph *g, JSAtom name)
{
    uint32_t number = 0;
    while (number < g->identifiers.size && g->identifiers.data[number] != name)
        number++;
    if (number == g->identifiers.size)
        Vector_append(g->arena, &g->identifiers, name);
    return number;
}

static void parseCreateThis(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGGraph *g = p->graph;
    DFGNode *callee = DFGByteCodeParser_get(p, i->operands[1]);
    FunctionRareData *rareData = validRareData(p, functionOfCallee(p, i, callee));
    Structure *structure = rareData ? __atomic_load_n(&rareData->objectAllocationProfile.structure, __ATOMIC_ACQUIRE) : NULL;
    JSObject *prototype = rareData ? __atomic_load_n(&rareData->objectAllocationProfile.prototype, __ATOMIC_ACQUIRE) : NULL;
    if (!structure || (!Structure_hasMonoProto(structure) && !prototype)) {
        setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_CreateThis, (uint32_t)i->operands[2], 0, U(callee), NONE, NONE));
        return;
    }
    watchRareData(p, rareData);
    DFGNode *object = addWithStructure(p, DFG_NewObject, structure, 0);
    if (!Structure_hasMonoProto(structure)) {
        DFGStorageAccessData *data = Arena_allocate(g->arena, sizeof *data);
        *data = (DFGStorageAccessData){ knownPolyProtoOffset, identifierNumberInGraph(g, VM_propertyNames(p->vm)->polyProtoPrivateName) };
        DFGByteCodeParser_addToGraph(p, DFG_PutByOffset, PTR(data), 0, DFGEdge_make(object, KnownStorageUse), U(object), U(DFGByteCodeParser_weakJSConstant(p, &prototype->cell)));
    }
    setResult(p, i, object);
    add1(p, DFG_Phantom, callee);
}

static bool makeFromInternalFunction(DFGByteCodeParser *p, const JSInstruction *i, DFGNode *callee, DFGNodeType op, uint8_t type, uint64_t info2)
{
    FunctionRareData *rareData = validRareData(p, functionOfCallee(p, i, callee));
    StructureID id = rareData ? __atomic_load_n(&rareData->internalFunctionAllocationProfile.structureID, __ATOMIC_ACQUIRE) : 0;
    Structure *structure = id ? StructureID_decode(id) : NULL;
    if (!structure || Structure_type(structure) != type || structure->realm != p->inlineStackTop->codeBlock->globalObject)
        return false;
    watchRareData(p, rareData);
    setResult(p, i, addWithStructure(p, op, structure, info2));
    add1(p, DFG_Phantom, callee);
    return true;
}

static void parseCreatePromise(DFGByteCodeParser *p, const JSInstruction *i)
{
    JSGlobalObject *realm = p->inlineStackTop->codeBlock->globalObject;
    JSValue constructor = (JSValue)(uintptr_t)JSGlobalObject_promiseConstructor(realm);
    DFGNode *callee = DFGByteCodeParser_get(p, i->operands[1]);
    bool isPromise = isThisConstant(callee, constructor);
    if (!DFGNode_isConstant(callee) && (JSValue)(uintptr_t)cachedCallee(p, i) == constructor) {
        DFGByteCodeParser_addCheckIsConstant(p, constructor, callee);
        isPromise = true;
    }
    if (isPromise) {
        add1(p, DFG_Phantom, callee);
        setResult(p, i, addWithStructure(p, DFG_NewPromise, JSGlobalObject_promiseStructure(realm), 0));
    } else if (!makeFromInternalFunction(p, i, callee, DFG_NewPromise, JSPromiseType, 0))
        setResult(p, i, add1(p, DFG_CreatePromise, callee));
}

static void parseCreateGenerator(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, uint8_t type)
{
    DFGNode *callee = DFGByteCodeParser_get(p, i->operands[1]);
    if (!makeFromInternalFunction(p, i, callee, DFG_NewInternalFieldObject, type, (uint32_t)i->operands[2]))
        setResult(p, i, DFGByteCodeParser_addToGraph(p, op, (uint32_t)i->operands[2], 0, U(callee), NONE, NONE));
}

static void addVarArgRegisters(DFGByteCodeParser *p, const JSInstruction *i)
{
    for (int32_t k = 0; k < i->operands[2]; k++)
        DFGByteCodeParser_addVarArgChild(p, U(DFGByteCodeParser_get(p, i->operands[1] - k)));
}
static DFGNode *addNewArray(DFGByteCodeParser *p, uint8_t indexingType, uint32_t vectorLengthHint)
{
    return DFGByteCodeParser_addToGraphVarArg(p, DFG_NewArray, indexingType, vectorLengthHint, p->graph->varArgChildren.size - p->numPassedVarArgs);
}

static void parseNewArray(DFGByteCodeParser *p, const JSInstruction *i)
{
    const ArrayAllocationProfile *profile = DFGByteCodeParser_metadata(p, i);
    uint32_t count = (uint32_t)i->operands[2];
    addVarArgRegisters(p, i);
    uint32_t hint = ArrayAllocationProfile_vectorLengthHintConcurrently(profile);
    uint8_t type = ArrayAllocationProfile_selectIndexingTypeConcurrently(profile);
    hint = hint > count ? hint : count;
    if (!count && hint)
        type &= (uint8_t)~CopyOnWrite;
    setResult(p, i, addNewArray(p, type, hint));
}

static void parseNewArrayWithSpread(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGGraph *g = p->graph;
    const BitVector *from = &p->inlineStackTop->profiledBlock->unlinkedCode->bitVectors[i->operands[3]];
    addVarArgRegisters(p, i);
    BitVector *copy = Arena_allocate(g->arena, sizeof *copy);
    *copy = (BitVector){ 0 };
    BitVector_merge(g->arena, copy, from);
    setResult(p, i, DFGByteCodeParser_addToGraphVarArg(p, DFG_NewArrayWithSpread, PTR(copy), 0, g->varArgChildren.size - p->numPassedVarArgs));
}

static void parseNewArrayWithSpecies(DFGByteCodeParser *p, const JSInstruction *i)
{
    SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
    OpNewArrayWithSpecies_Metadata *metadata = DFGByteCodeParser_metadata(p, i);
    DFGNewArrayWithSpeciesData data = { .asQuadWord = 0 };
    data.arrayMode = DFGByteCodeParser_getArrayMode(p, &metadata->arrayProfile, Array_Read).word;
    data.indexingMode = ArrayAllocationProfile_selectIndexingTypeConcurrently(&metadata->arrayAllocationProfile);
    data.vectorLengthHint = (uint8_t)ArrayAllocationProfile_vectorLengthHintConcurrently(&metadata->arrayAllocationProfile);
    DFGNode *length = DFGByteCodeParser_get(p, i->operands[1]), *array = DFGByteCodeParser_get(p, i->operands[2]);
    setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_NewArrayWithSpecies, data.asQuadWord, prediction, U(length), DFGEdge_make(array, KnownCellUse), NONE));
}

static void parseNewArrayBuffer(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGFrozenValue *frozen = DFGNode_constant(DFGByteCodeParser_get(p, i->operands[1]));
    const JSCellButterfly *butterfly = (const JSCellButterfly *)(uintptr_t)frozen->value;
    assert(butterfly->cell.type == JSCellButterflyType);
    uint8_t mode = butterfly->cell.indexingTypeAndMisc & IndexingModeMask;
    uint32_t hint = butterfly->header.vectorLength;
    if (!butterfly->header.publicLength && hint) {
        assert(mode & CopyOnWrite);
        setResult(p, i, addNewArray(p, mode & (uint8_t)~CopyOnWrite, hint));
        return;
    }
    DFGNewArrayBufferData data = { .asQuadWord = 0 };
    data.indexingMode = mode;
    data.vectorLengthHint = hint;
    setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_NewArrayBuffer, PTR(frozen), data.asQuadWord, NONE, NONE, NONE));
}

/// tryGetCachedGeneratorBody: the inner function that the outer one keeps for this scope.
static JSFunction *cachedGeneratorBody(DFGByteCodeParser *p, const FunctionExecutable *executable, const DFGNode *scope)
{
    if (!isGeneratorOrAsyncFunctionBodyParseMode(executable->unlinkedExecutable->parseMode))
        return NULL;
    const JSFunction *wrapper = functionOf(DFGByteCodeParser_get(p, CallFrameSlot_callee));
    const FunctionRareData *rareData = wrapper && DFGNode_isConstant(scope) ? JSFunction_rareData(wrapper) : NULL;
    JSFunction *body = rareData ? __atomic_load_n(&rareData->generatorBodyFunction, __ATOMIC_ACQUIRE) : NULL;
    return body && (JSValue)(uintptr_t)body->scopeChain == DFGNode_constant(scope)->value && JSFunction_executable(body) == &executable->cell ? body : NULL;
}

static void parseNewFunction(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, bool isExpression)
{
    const CodeBlock *code = p->inlineStackTop->profiledBlock;
    FunctionExecutable *executable = (isExpression ? code->functionExprs : code->functionDecls)[i->operands[2]];
    DFGNode *scope = DFGByteCodeParser_get(p, i->operands[1]);
    JSFunction *body = isExpression && op == DFG_NewFunction ? cachedGeneratorBody(p, executable, scope) : NULL;
    setResult(p, i, body ? DFGByteCodeParser_weakJSConstant(p, &body->object.cell) : DFGByteCodeParser_addToGraph(p, op, PTR(DFGGraph_freezeStrong(p->graph, (JSValue)(uintptr_t)executable)), 0, U(scope), NONE, NONE));
    add1(p, DFG_Phantom, scope);
}

static bool hasKnownArgumentCount(const DFGByteCodeParser *p) { return inlineCallFrame(p) && !InlineCallFrame_isVarargs(inlineCallFrame(p)); }

static void parseArgumentCount(DFGByteCodeParser *p, const JSInstruction *i)
{
    DFGNode *count = hasKnownArgumentCount(p) ? DFGByteCodeParser_jsConstant(p, JSValue_fromInt32((int32_t)inlineCallFrame(p)->argumentCountIncludingThis))
                                              : DFGByteCodeParser_addToGraph(p, DFG_GetArgumentCountIncludingThis, PTR(inlineCallFrame(p)), SpecInt32Only, NONE, NONE, NONE);
    DFGNode *one = DFGByteCodeParser_jsConstant(p, JSValue_fromInt32(1));
    setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_ArithSub, ArithMode_Unchecked, SpecInt32Only, U(count), U(one), NONE));
}

static void parseGetArgument(DFGByteCodeParser *p, const JSInstruction *i)
{
    uint32_t index = (uint32_t)i->operands[1];
    DFGNode *argument;
    if (!hasKnownArgumentCount(p)) {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        argument = DFGByteCodeParser_addToGraph(p, DFG_GetArgument, index, prediction, NONE, NONE, NONE);
    } else if (index < inlineCallFrame(p)->argumentsWithFixupCount)
        argument = DFGByteCodeParser_get(p, registerForArgument(index));
    else
        argument = DFGByteCodeParser_jsConstant(p, ValueUndefined);
    setResult(p, i, argument);
}

static void parseArgumentsObject(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, uint64_t info, bool takesScope)
{
    DFGByteCodeParser_noticeArgumentsUse(p);
    DFGNode *scope = takesScope ? DFGByteCodeParser_get(p, i->operands[1]) : NULL;
    setResult(p, i, DFGByteCodeParser_addToGraph(p, op, info, 0, U(scope), NONE, NONE));
}

static void parsePart(DFGByteCodeParser *p, const JSInstruction *i, bool (*part)(DFGByteCodeParser *, const JSInstruction *, bool *), bool *blockIsFinished)
{
    if (!part(p, i, blockIsFinished))
        stopAt(i, "its part does not know it");
}

/// Up to `limit`, the next target of a jump, or to the end of the block.
static void parseBlock(DFGByteCodeParser *p, uint32_t limit)
{
    const UnlinkedCodeBlock *u = text(p);
    BytecodeIndex blockBegin = p->currentIndex;
    if (p->currentBlock == p->graph->blocks.data[0] && !inlineCallFrame(p) && !p->currentBlock->nodes.size) {
        p->exitOK = true;
        setArgumentsDefinitely(p, p->currentIndex, NULL, false);
    }
    for (;;) {
        p->exitOK = true;
        DFGByteCodeParser_processSetLocalQueue(p);
        if (offsetNow(p) == limit) {
            if (p->currentBlock->nodes.size) {
                DFGByteCodeParser_addToGraph(p, DFG_Jump, limit, 0, NONE, NONE, NONE);
                noteUnlinked(p);
            }
            return;
        }
        p->currentInstruction = JSInstructionStream_at(u->instructions, offsetNow(p));
        JSInstruction instruction = p->currentInstruction;
        const JSInstruction *i = &instruction;
        const int32_t *o = i->operands;
        bool isFinished = false;
        switch ((OpcodeID)i->opcodeID) {
        case op_enter: parseEnter(p); checkTraps(p); break;
        case op_mov: setResult(p, i, DFGByteCodeParser_get(p, o[1])); break;
        case op_nop: add0(p, DFG_Check); break;
        case op_check_traps: checkTraps(p); break;
        case op_loop_hint:
            assert(p->currentIndex == blockBegin);
            if (!p->inlineStackTop->caller)
                p->currentBlock->isOSRTarget = true;
            add0(p, DFG_LoopHint);
            break;
        case op_check_tdz: {
            DFGNode *target = DFGByteCodeParser_get(p, o[0]);
            if (!DFGNode_isConstant(target) || DFGNode_constant(target)->value == ValueEmpty)
                add1(p, DFG_CheckNotEmpty, target);
            break;
        }

        case op_bitnot: {
            DFGNode *value = DFGByteCodeParser_get(p, o[1]);
            setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, hasNumberOrAnyIntResult(value) ? DFG_ArithBitNot : DFG_ValueBitNot, value)));
            break;
        }
        case op_negate: {
            DFGNode *value = DFGByteCodeParser_get(p, o[1]);
            setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, hasNumberResult(value) ? DFG_ArithNegate : DFG_ValueNegate, value)));
            break;
        }
        case op_bitand: safeArithmetic(p, i, DFG_ArithBitAnd, DFG_ValueBitAnd, hasNumberOrAnyIntResult); break;
        case op_bitor: safeArithmetic(p, i, DFG_ArithBitOr, DFG_ValueBitOr, hasNumberOrAnyIntResult); break;
        case op_bitxor: safeArithmetic(p, i, DFG_ArithBitXor, DFG_ValueBitXor, hasNumberOrAnyIntResult); break;
        case op_rshift: safeArithmetic(p, i, DFG_ArithBitRShift, DFG_ValueBitRShift, hasNumberOrAnyIntResult); break;
        case op_lshift: safeArithmetic(p, i, DFG_ArithBitLShift, DFG_ValueBitLShift, hasNumberOrAnyIntResult); break;
        case op_urshift: safeArithmetic(p, i, DFG_ArithBitURShift, DFG_ValueBitURShift, hasNumberOrAnyIntResult); break;
        case op_add: safeArithmetic(p, i, DFG_ArithAdd, DFG_ValueAdd, hasNumberResult); break;
        case op_sub: safeArithmetic(p, i, DFG_ArithSub, DFG_ValueSub, hasNumberResult); break;
        case op_mul: safeArithmetic(p, i, DFG_ArithMul, DFG_ValueMul, hasNumberResult); break;
        case op_mod: safeArithmetic(p, i, DFG_ArithMod, DFG_ValueMod, hasNumberResult); break;
        case op_div: setResult(p, i, makeDivSafe(p, arithmetic(p, i, DFG_ArithDiv, DFG_ValueDiv, hasNumberResult))); break;
        case op_pow: setResult(p, i, arithmetic(p, i, DFG_ArithPow, DFG_ValuePow, hasNumberOrAnyIntResult)); break;
        case op_unsigned: setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, DFG_UInt32ToNumber, DFGByteCodeParser_get(p, o[1])))); break;
        case op_inc: setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, DFG_Inc, DFGByteCodeParser_get(p, o[0])))); break;
        case op_dec: setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, DFG_Dec, DFGByteCodeParser_get(p, o[0])))); break;
        case op_to_number: setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, DFG_ToNumber, DFGByteCodeParser_get(p, o[1])))); break;
        case op_to_numeric: setResult(p, i, DFGByteCodeParser_makeSafe(p, add1(p, DFG_ToNumeric, DFGByteCodeParser_get(p, o[1])))); break;
        case op_identity_with_profile: setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_IdentityWithProfile, (uint64_t)(uint32_t)o[1] << 32 | (uint32_t)o[2], 0, U(DFGByteCodeParser_get(p, o[0])), NONE, NONE)); break;

        case op_not: unary(p, i, DFG_LogicalNot); break;
        case op_is_empty: unary(p, i, DFG_IsEmpty); break;
        case op_typeof_is_undefined: unary(p, i, DFG_TypeOfIsUndefined); break;
        case op_typeof_is_object: unary(p, i, DFG_TypeOfIsObject); break;
        case op_typeof_is_function: unary(p, i, DFG_TypeOfIsFunction); break;
        case op_is_undefined_or_null: unary(p, i, DFG_IsUndefinedOrNull); break;
        case op_is_boolean: unary(p, i, DFG_IsBoolean); break;
        case op_is_number: unary(p, i, DFG_IsNumber); break;
        case op_is_object: unary(p, i, DFG_IsObject); break;
        case op_is_callable: unary(p, i, DFG_IsCallable); break;
        case op_is_constructor: unary(p, i, DFG_IsConstructor); break;
        case op_is_cell_with_type: setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_IsCellWithType, (uint32_t)o[2] | (uint32_t)o[2] << 8, 0, U(DFGByteCodeParser_get(p, o[1])), NONE, NONE)); break;
        case op_has_structure_with_flags: setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_HasStructureWithFlags, (uint32_t)o[2], 0, U(DFGByteCodeParser_get(p, o[1])), NONE, NONE)); break;
        case op_typeof: unary(p, i, DFG_TypeOf); break;
        case op_to_primitive: unary(p, i, DFG_ToPrimitive); break;
        case op_to_property_key: unary(p, i, DFG_ToPropertyKey); break;
        case op_to_property_key_or_number: unary(p, i, DFG_ToPropertyKeyOrNumber); break;
        case op_to_string: unary(p, i, DFG_ToString); break;
        case op_to_object: {
            SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
            DFGNode *value = DFGByteCodeParser_get(p, o[1]);
            setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_ToObject, p->inlineStackTop->identifierRemap[o[2]], prediction, U(value), NONE, NONE));
            break;
        }
        case op_strcat: parseStrcat(p, i); break;
        case op_spread: unary(p, i, DFG_Spread); break;

        case op_less: binary(p, i, DFG_CompareLess); break;
        case op_lesseq: binary(p, i, DFG_CompareLessEq); break;
        case op_greater: binary(p, i, DFG_CompareGreater); break;
        case op_greatereq: binary(p, i, DFG_CompareGreaterEq); break;
        case op_below: binary(p, i, DFG_CompareBelow); break;
        case op_beloweq: binary(p, i, DFG_CompareBelowEq); break;
        case op_eq: binary(p, i, DFG_CompareEq); break;
        case op_stricteq: binary(p, i, DFG_CompareStrictEq); break;
        case op_neq:
        case op_nstricteq: {
            DFGNode *left = DFGByteCodeParser_get(p, o[1]), *right = DFGByteCodeParser_get(p, o[2]);
            setResult(p, i, add1(p, DFG_LogicalNot, add2(p, i->opcodeID == op_neq ? DFG_CompareEq : DFG_CompareStrictEq, left, right)));
            break;
        }
        case op_eq_null:
        case op_neq_null: {
            DFGNode *value = DFGByteCodeParser_get(p, o[1]);
            DFGNode *isNull = add2(p, DFG_CompareEq, value, DFGByteCodeParser_jsConstant(p, ValueNull));
            setResult(p, i, i->opcodeID == op_eq_null ? isNull : add1(p, DFG_LogicalNot, isNull));
            break;
        }

        case op_jmp: {
            int32_t distance = UnlinkedCodeBlock_jumpOffset(u, offsetNow(p), i);
            DFGByteCodeParser_addToGraph(p, DFG_Jump, offsetNow(p) + (uint32_t)distance, 0, NONE, NONE, NONE);
            if (distance <= 0)
                DFGByteCodeParser_flushForTerminal(p);
            isFinished = true;
            break;
        }
        case op_jtrue: branchOn(p, i, DFGByteCodeParser_get(p, o[0]), true); isFinished = true; break;
        case op_jfalse: branchOn(p, i, DFGByteCodeParser_get(p, o[0]), false); isFinished = true; break;
        case op_jeq_null: compareNullAndBranch(p, i, true); isFinished = true; break;
        case op_jneq_null: compareNullAndBranch(p, i, false); isFinished = true; break;
        case op_jundefined_or_null: branchOn(p, i, add1(p, DFG_IsUndefinedOrNull, DFGByteCodeParser_get(p, o[0])), true); isFinished = true; break;
        case op_jnundefined_or_null: branchOn(p, i, add1(p, DFG_IsUndefinedOrNull, DFGByteCodeParser_get(p, o[0])), false); isFinished = true; break;
        case op_jeq_ptr: {
            JSValue constant = p->inlineStackTop->codeBlock->constantRegisters[VirtualRegister_toConstantIndex(o[1])];
            DFGNode *child = DFGByteCodeParser_get(p, o[0]);
            branchOn(p, i, DFGByteCodeParser_addToGraph(p, DFG_CompareEqPtr, PTR(DFGGraph_freezeStrong(p->graph, constant)), 0, U(child), NONE, NONE), true);
            isFinished = true;
            break;
        }
        case op_jneq_ptr: isFinished = parseJumpIfNotPointer(p, i); break;
        case op_jeq: compareAndBranch(p, i, DFG_CompareEq, true); isFinished = true; break;
        case op_jneq: compareAndBranch(p, i, DFG_CompareEq, false); isFinished = true; break;
        case op_jstricteq: compareAndBranch(p, i, DFG_CompareStrictEq, true); isFinished = true; break;
        case op_jnstricteq: compareAndBranch(p, i, DFG_CompareStrictEq, false); isFinished = true; break;
        case op_jless: compareAndBranch(p, i, DFG_CompareLess, true); isFinished = true; break;
        case op_jnless: compareAndBranch(p, i, DFG_CompareLess, false); isFinished = true; break;
        case op_jlesseq: compareAndBranch(p, i, DFG_CompareLessEq, true); isFinished = true; break;
        case op_jnlesseq: compareAndBranch(p, i, DFG_CompareLessEq, false); isFinished = true; break;
        case op_jgreater: compareAndBranch(p, i, DFG_CompareGreater, true); isFinished = true; break;
        case op_jngreater: compareAndBranch(p, i, DFG_CompareGreater, false); isFinished = true; break;
        case op_jgreatereq: compareAndBranch(p, i, DFG_CompareGreaterEq, true); isFinished = true; break;
        case op_jngreatereq: compareAndBranch(p, i, DFG_CompareGreaterEq, false); isFinished = true; break;
        case op_jbelow: compareAndBranch(p, i, DFG_CompareBelow, true); isFinished = true; break;
        case op_jbeloweq: compareAndBranch(p, i, DFG_CompareBelowEq, true); isFinished = true; break;
        case op_switch_imm: parseSwitch(p, i, DFG_SwitchImm); isFinished = true; break;
        case op_switch_char: parseSwitch(p, i, DFG_SwitchChar); isFinished = true; break;
        case op_switch_string: parseSwitch(p, i, DFG_SwitchString); isFinished = true; break;

        case op_ret: parseReturn(p, i); isFinished = true; break;
        case op_throw:
            add1(p, DFG_Throw, DFGByteCodeParser_get(p, o[0]));
            DFGByteCodeParser_flushForTerminal(p);
            isFinished = true;
            break;
        case op_throw_static_error:
            DFGByteCodeParser_addToGraph(p, DFG_ThrowStaticError, (uint32_t)o[1], 0, U(DFGByteCodeParser_get(p, o[0])), NONE, NONE);
            DFGByteCodeParser_flushForTerminal(p);
            isFinished = true;
            break;
        case op_unreachable:
            DFGByteCodeParser_flushForTerminal(p);
            add0(p, DFG_Unreachable);
            isFinished = true;
            break;
        case op_catch: parseCatch(p, i); break;

        case op_to_this: parseToThis(p, i); break;
        case op_create_this: parseCreateThis(p, i); break;
        case op_create_promise: parseCreatePromise(p, i); break;
        case op_create_generator: parseCreateGenerator(p, i, DFG_CreateGenerator, JSGeneratorType); break;
        case op_create_async_generator: parseCreateGenerator(p, i, DFG_CreateAsyncGenerator, JSAsyncGeneratorType); break;
        case op_new_object: setResult(p, i, addWithStructure(p, DFG_NewObject, ObjectAllocationProfile_structure(DFGByteCodeParser_metadata(p, i)), 0)); break;
        case op_new_promise: setResult(p, i, addWithStructure(p, DFG_NewPromise, JSGlobalObject_promiseStructure(p->inlineStackTop->codeBlock->globalObject), 0)); break;
        case op_new_async_function_generator:
            setResult(p, i, addWithStructure(p, DFG_NewInternalFieldObject, JSGlobalObject_asyncFunctionGeneratorStructure(p->inlineStackTop->codeBlock->globalObject), (uint32_t)o[1]));
            break;
        case op_new_array: parseNewArray(p, i); break;
        case op_new_array_with_spread: parseNewArrayWithSpread(p, i); break;
        case op_new_array_with_size: {
            const ArrayAllocationProfile *profile = DFGByteCodeParser_metadata(p, i);
            uint32_t type = ArrayAllocationProfile_selectIndexingTypeConcurrently(profile), hint = ArrayAllocationProfile_vectorLengthHintConcurrently(profile);
            setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_NewArrayWithSize, type, hint, U(DFGByteCodeParser_get(p, o[1])), NONE, NONE));
            break;
        }
        case op_new_array_with_species: parseNewArrayWithSpecies(p, i); break;
        case op_new_array_buffer: parseNewArrayBuffer(p, i); break;
        case op_new_reg_exp: {
            DFGFrozenValue *regExp = DFGGraph_freezeStrong(p->graph, p->inlineStackTop->codeBlock->constantRegisters[VirtualRegister_toConstantIndex(o[1])]);
            setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_NewRegExp, PTR(regExp), 0, U(DFGByteCodeParser_jsConstant(p, JSValue_fromInt32(0))), NONE, NONE));
            break;
        }

        case op_new_func: parseNewFunction(p, i, DFG_NewFunction, false); break;
        case op_new_generator_func: parseNewFunction(p, i, DFG_NewGeneratorFunction, false); break;
        case op_new_async_func: parseNewFunction(p, i, DFG_NewAsyncFunction, false); break;
        case op_new_async_generator_func: parseNewFunction(p, i, DFG_NewAsyncGeneratorFunction, false); break;
        case op_new_func_exp: parseNewFunction(p, i, DFG_NewFunction, true); break;
        case op_new_generator_func_exp: parseNewFunction(p, i, DFG_NewGeneratorFunction, true); break;
        case op_new_async_func_exp: parseNewFunction(p, i, DFG_NewAsyncFunction, true); break;
        case op_new_async_generator_func_exp: parseNewFunction(p, i, DFG_NewAsyncGeneratorFunction, true); break;
        case op_set_function_name: {
            DFGNode *function = DFGByteCodeParser_get(p, o[0]), *name = DFGByteCodeParser_get(p, o[1]);
            add2(p, DFG_SetFunctionName, function, name);
            break;
        }

        case op_argument_count: parseArgumentCount(p, i); break;
        case op_get_argument: parseGetArgument(p, i); break;
        case op_create_rest: parseArgumentsObject(p, i, DFG_CreateRest, (uint32_t)o[1], false); break;
        case op_create_direct_arguments: parseArgumentsObject(p, i, DFG_CreateDirectArguments, 0, false); break;
        case op_create_scoped_arguments: parseArgumentsObject(p, i, DFG_CreateScopedArguments, 0, true); break;
        case op_create_cloned_arguments: parseArgumentsObject(p, i, DFG_CreateClonedArguments, 0, false); break;
        case op_get_from_arguments: {
            SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
            setResult(p, i, DFGByteCodeParser_addToGraph(p, DFG_GetFromArguments, (uint32_t)o[2], prediction, U(DFGByteCodeParser_get(p, o[1])), NONE, NONE));
            break;
        }
        case op_put_to_arguments: {
            DFGNode *arguments = DFGByteCodeParser_get(p, o[0]), *value = DFGByteCodeParser_get(p, o[2]);
            DFGByteCodeParser_addToGraph(p, DFG_PutToArguments, (uint32_t)o[1], 0, U(arguments), U(value), NONE);
            break;
        }

        case op_call: case op_call_ignore_result: case op_tail_call: case op_construct: case op_super_construct: case op_call_varargs: case op_call_varargs_with_spread: case op_construct_varargs: case op_super_construct_varargs:
        case op_tail_call_varargs: case op_call_direct_eval:
            parsePart(p, i, DFGByteCodeParser_parseCallInstruction, &isFinished);
            break;

        case op_get_by_id: case op_get_by_id_direct: case op_get_by_id_with_this: case op_get_length: case op_get_by_val: case op_get_by_val_with_this: case op_get_prototype_of: case op_get_private_name: case op_get_internal_field:
        case op_put_by_id: case op_put_by_id_with_this: case op_put_by_val: case op_put_by_val_direct: case op_put_by_val_with_this: case op_put_private_name: case op_put_internal_field:
        case op_put_getter_by_id: case op_put_setter_by_id: case op_put_getter_setter_by_id: case op_put_getter_by_val: case op_put_setter_by_val: case op_define_data_property: case op_define_accessor_property:
        case op_del_by_id: case op_del_by_val: case op_in_by_id: case op_in_by_val: case op_has_private_name: case op_has_private_brand: case op_set_private_brand: case op_check_private_brand: case op_instanceof:
            parsePart(p, i, DFGByteCodeParser_parsePropertyInstruction, &isFinished);
            break;

        case op_resolve_scope: case op_resolve_scope_for_hoisting_func_decl_in_eval: case op_get_from_scope: case op_put_to_scope: case op_create_lexical_environment: case op_push_with_scope: case op_get_parent_scope: case op_get_scope:
        case op_save_generator_locals: case op_restore_generator_locals:
            parsePart(p, i, DFGByteCodeParser_parseScopeInstruction, &isFinished);
            break;

        case op_iterator_open: case op_iterator_next: case op_iterator_close_check: case op_async_iterator_open: case op_async_iterator_next: case op_get_property_enumerator: case op_enumerator_next: case op_enumerator_get_by_val:
        case op_enumerator_in_by_val: case op_enumerator_has_own_property: case op_enumerator_put_by_val:
            parsePart(p, i, DFGByteCodeParser_parseIterationInstruction, &isFinished);
            break;

        case op_yield: case op_wide16: case op_wide32: case numOpcodeIDs:
            stopAt(i, "never reaches the parser");
        }
        p->currentIndex = BytecodeIndex_make(offsetBehind(p, i), 0);
        if (isFinished) {
            const DFGNode *terminal = DFGBasicBlock_terminal(p->currentBlock, NULL);
            if (terminal && !p->currentBlock->isLinked && (terminal->op == DFG_Jump || terminal->op == DFG_Branch || terminal->op == DFG_Switch))
                noteUnlinked(p);
            p->exitOK = false;
            return;
        }
    }
}

/// A block can end empty: behind a merged call with early returns, and at a `catch` that has not run yet and has a target of a jump right behind it. It becomes the block of that target.
void DFGByteCodeParser_parseCodeBlock(DFGByteCodeParser *p)
{
    DFGByteCodeParser_clearCaches(p);
    const UnlinkedCodeBlock *u = text(p);
    uint32_t *targets, count;
    computePreciseJumpTargets(p->graph->arena, u, &targets, &count);
    for (uint32_t i = 0; i <= count; i++) {
        uint32_t limit = i < count ? targets[i] : u->instructionsSize;
        assert(offsetNow(p) < limit);
        do {
            if (!p->currentBlock) {
                p->currentBlock = DFGByteCodeParser_allocateTargetableBlock(p, p->currentIndex);
                if (p->graph->blocks.size == 1) {
                    p->currentBlock->isOSRTarget = true;
                    Vector_append(p->graph->arena, &p->graph->roots, p->currentBlock);
                }
                DFGByteCodeParser_prepareToParseBlock(p);
            }
            parseBlock(p, limit);
            assert(offsetNow(p) <= limit);
            if (p->currentBlock->nodes.size)
                p->currentBlock = NULL;
            else {
                Vector(DFGBasicBlock *) *targets = (void *)&p->inlineStackTop->blockLinkingTargets;
                if (p->currentBlock->bytecodeBegin != invalidBytecodeIndex) {
                    assert(Vector_last(targets) == p->currentBlock);
                    Vector_shrink(targets, targets->size - 1);
                    p->currentBlock->bytecodeBegin = invalidBytecodeIndex;
                }
                DFGByteCodeParser_makeBlockTargetable(p, p->currentBlock, p->currentIndex);
            }
        } while (offsetNow(p) < limit);
    }
}

typedef struct Pruning { DFGGraph *graph; DFGInsertionSet insertions; uint32_t index; DFGNodeOrigin origin; DFGVariableAccessData **variables; } Pruning;

static void keepAlive(Pruning *x, InlineCallFrame *frame, DFGNodeType op, DFGOperand o)
{
    DFGGraph *g = x->graph;
    DFGVariableAccessData **variable = &x->variables[DFGOperandCounts_operandIndex(g->operands, o)];
    if (!*variable)
        *variable = DFGGraph_addVariableAccessData(g, o);
    if (o.kind != DFG_OPERAND_TMP) {
        int32_t r = o.kind == DFG_OPERAND_ARGUMENT ? registerForArgument((uint32_t)o.value) : registerForLocal((uint32_t)o.value);
        int32_t argument = r - (frame ? frame->stackOffset : 0) - CallFrameSlot_thisArgument;
        uint32_t start = 0;
        Vector_for(&g->inlineVariableData, i) {
            if (frame && g->inlineVariableData.data[i].frame == frame)
                start = g->inlineVariableData.data[i].argumentPositionStart;
        }
        if (argument >= 0)
            Vector_append(g->arena, &g->argumentPositions.data[start + (uint32_t)argument]->variables, *variable);
    }
    DFGInsertionSet_insertNode(&x->insertions, x->index, SpecNone, op, x->origin, PTR(*variable), 0, NONE, NONE, NONE);
}
static void flushInPruning(void *x, InlineCallFrame *frame, DFGOperand o) { keepAlive(x, frame, DFG_Flush, o); }
static void phantomLocalInPruning(void *x, InlineCallFrame *frame, DFGOperand o) { keepAlive(x, frame, DFG_PhantomLocal, o); }

void DFGGraph_pruneUnreachableNodes(DFGGraph *g)
{
    HashSet ignored = { 0 };
    Vector(DFGBasicBlock *) worklist = { 0 };
    Vector_for(&g->blocks, i) {
        DFGBasicBlock *b = g->blocks.data[i];
        if (b && b->isReachable && b->isOSRTarget && b->bytecodeBegin == ((DFGPlan *)g->plan)->osrEntryBytecodeIndex) {
            HashSet_add(g->arena, &ignored, PTR(b));
            Vector_append(g->arena, &worklist, b);
            break;
        }
    }
    while (worklist.size) {
        DFGBasicBlock *b = Vector_takeLast(&worklist);
        Vector_for(&b->predecessors, i) {
            if (HashSet_add(g->arena, &ignored, PTR(b->predecessors.data[i])))
                Vector_append(g->arena, &worklist, b->predecessors.data[i]);
        }
    }
    Pruning x = { .graph = g, .insertions.graph = g };
    uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    x.variables = Arena_allocate(g->arena, operands * sizeof *x.variables);
    bool changed = false;
    Vector_for(&g->blocks, i) {
        DFGBasicBlock *b = g->blocks.data[i];
        if (!b || !b->isReachable || HashSet_contains(&ignored, PTR(b)))
            continue;
        memset(x.variables, 0, operands * sizeof *x.variables);
        for (uint32_t k = 0; k < b->nodes.size; k++) {
            DFGNode *node = b->nodes.data[k];
            if (DFGNode_hasVariableAccessData(node, g))
                x.variables[DFGOperandCounts_operandIndex(g->operands, DFGNode_variableAccessData(node)->operand)] = DFGNode_variableAccessData(node);
            if (node->op != DFG_ForceOSRExit)
                continue;
            assert(node->origin.exitOK);
            x.origin = node->origin;
            x.index = k + 1;
            Vector_shrink(&b->nodes, k + 1);
            flushAllForTerminal(&(LivenessPreserver){ g, &x, flushInPruning, phantomLocalInPruning }, x.origin.semantic);
            DFGInsertionSet_insertNode(&x.insertions, x.index, SpecNone, DFG_Unreachable, x.origin, 0, 0, NONE, NONE, NONE);
            DFGInsertionSet_execute(&x.insertions, b);
            changed = true;
            break;
        }
    }
    if (changed)
        DFGGraph_resetReachability(g);
}

bool DFG_parse(DFGGraph *g)
{
    const UnlinkedCodeBlock *u = g->codeBlock->unlinkedCode;
    CodeOrigin unset = { NULL, invalidBytecodeIndex };
    DFGByteCodeParser parser = { .vm = g->vm, .graph = g, .plan = (DFGPlan *)g->plan, .currentSemanticOrigin = unset, .currentExitOrigin = unset, .numArguments = u->numParameters,
        .numLocals = u->numCalleeLocals, .numTmps = u->numTmps, .hasDebuggerEnabled = g->hasDebuggerEnabled }, *p = &parser;
    g->operands = (DFGOperandCounts){ p->numArguments, p->numLocals, p->numTmps };
    DFG_planInlining(p);
    DFGInlineStackEntry entry;
    DFGByteCodeParser_pushInlineStackEntry(p, &entry, g->profiledBlock, NULL, NULL, InvalidVirtualRegister, u->numParameters, InlineCallFrame_Call, NULL);
    entry.planSite = p->planRoot;
    DFGByteCodeParser_parseCodeBlock(p);
    DFGByteCodeParser_linkBlocks(p, &entry);
    DFGGraph_determineReachability(g);
    bool changed = false;
    if (!DFG_runPhase(g, DFG_performLiveCatchVariablePreservation, "live catch variable preservation", &changed) || !DFG_runPhase(g, DFG_performBackwardsPropagation, "backwards propagation", &changed))
        return false;
    if (p->hasAnyForceOSRExits)
        DFGGraph_pruneUnreachableNodes(g);
    DFGGraph_killUnreachableBlocks(g);
    g->tmps = p->numTmps;
    g->localVars = p->numLocals;
    g->parameterSlots = p->parameterSlots;
    return true;
}
