/// After dfg/DFGByteCodeParser.cpp of JavaScriptCore (two-clause BSD), its half for calls: InliningPlan, handleCall, handleVarargsCall, handleInlining, inlineCall and handleRecursiveTailCall.
///
/// A call goes three ways: its body is merged into the caller, it becomes a DirectCall because only one text is known here, or it stays a call that finds its callee when it runs. The parser has asked for no more
/// than the link of the place (CallLinkStatus); what it takes for granted is checked in the graph by insertCalleeChecks(), and an exit there is what the next compilation reads.
#include "dfg_parser.h"
#include "executable.h"
#include "osr.h"
#include "thunks.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>

#define NONE DFG_NO_EDGE
#define U(node) DFG_untyped(node)
#define PTR(pointer) ((uint64_t)(uintptr_t)(pointer))
#define CELL(cell) ((JSValue)(uintptr_t)(cell))
enum { StackAlignmentRegisters = 2, CallerFrameAndPCSizeInRegisters = 2, VarargsMakeCallCheckpoint = 1, VarargsArgumentCountTmp = 0 };

static bool isFTL(const DFGByteCodeParser *p) { return p->plan->base.mode == JITCompilationMode_FTL || p->plan->base.mode == JITCompilationMode_FTLForOSREntry; }
static bool isUnlinked(const DFGByteCodeParser *p) { return p->plan->base.mode == JITCompilationMode_UnlinkedDFG; }
static uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t larger(uint32_t a, uint32_t b) { return a > b ? a : b; }
static uint32_t aligned(uint32_t registers) { return (registers + StackAlignmentRegisters - 1) / StackAlignmentRegisters * StackAlignmentRegisters; }
static uint32_t parameterSlotsForArgCount(uint32_t argumentCount) { return aligned(CallFrame_headerSizeInRegisters + argumentCount) - CallerFrameAndPCSizeInRegisters; }
static VirtualRegister argumentIncludingThis(uint32_t argument, int32_t registerOffset) { return registerOffset + CallFrameSlot_thisArgument + (int32_t)argument; }
static uint32_t localOf(VirtualRegister r) { return VirtualRegister_toLocal(r); }
static VirtualRegister registerOf(DFGOperand o) { return o.kind == DFG_OPERAND_ARGUMENT ? argumentIncludingThis((uint32_t)o.value, 0) : -1 - o.value; }

static CallMode callModeFor(InlineCallFrameKind kind)
{
    switch (kind) {
    case InlineCallFrame_Call: case InlineCallFrame_CallVarargs: case InlineCallFrame_GetterCall: case InlineCallFrame_SetterCall: case InlineCallFrame_ProxyObjectLoadCall: case InlineCallFrame_ProxyObjectStoreCall:
    case InlineCallFrame_ProxyObjectInCall: case InlineCallFrame_ArraySortComparatorCall:
        return CallMode_Regular;
    case InlineCallFrame_TailCall: case InlineCallFrame_TailCallVarargs:
        return CallMode_Tail;
    case InlineCallFrame_Construct: case InlineCallFrame_ConstructVarargs:
        return CallMode_Construct;
    }
    abort();
}
static CodeSpecializationKind specializationKindFor(InlineCallFrameKind kind) { return callModeFor(kind) == CallMode_Construct ? CodeForConstruct : CodeForCall; }
static InlineCallFrameKind kindFor(CallMode mode) { return mode == CallMode_Construct ? InlineCallFrame_Construct : mode == CallMode_Tail ? InlineCallFrame_TailCall : InlineCallFrame_Call; }
static InlineCallFrameKind varargsKindFor(CallMode mode) { return mode == CallMode_Construct ? InlineCallFrame_ConstructVarargs : mode == CallMode_Tail ? InlineCallFrame_TailCallVarargs : InlineCallFrame_CallVarargs; }

static DFGNode *add0(DFGByteCodeParser *p, DFGNodeType op) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, NONE, NONE, NONE); }
static DFGNode *add1(DFGByteCodeParser *p, DFGNodeType op, DFGNode *a) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, U(a), NONE, NONE); }

static CodeBlock *baselineCodeBlockFor(const FunctionExecutable *e, CodeSpecializationKind kind)
{
    CodeBlock *code = FunctionExecutable_codeBlockFor(e, kind);
    return code ? CodeBlock_baselineAlternative(code) : NULL;
}

/// inlineFunctionForCapabilityLevel and canInline.
static bool canInline(CodeBlock *code, CodeSpecializationKind kind, bool isClosureCall, bool forFTL)
{
    if (isClosureCall)
        return kind == CodeForCall && DFG_mightInlineFunctionForClosureCall(code, forFTL);
    return kind == CodeForCall ? DFG_mightInlineFunctionForCall(code, forFTL) : DFG_mightInlineFunctionForConstruct(code, forFTL);
}
static bool isSmallEnoughToInlineCodeInto(const CodeBlock *code) { return CodeBlock_bytecodeCost(code) <= Options.maximumInliningCallerBytecodeCost; }

/// InliningPlan: which calls are worth their bytecode, asked once for the whole function and all that it calls. Else those that stand first would get everything.
typedef struct InliningPlan { DFGByteCodeParser *parser; CodeBlock *root; bool forFTL; uint32_t siteCount; } InliningPlan;

static uint32_t priceCandidate(const InliningPlan *plan, CallVariant callee, CodeSpecializationKind kind, uint32_t depth, const DFGInliningPlanSite *parent)
{
    if (depth >= Options.maximumInliningDepth)
        return UINT32_MAX;
    FunctionExecutable *executable = CallVariant_functionExecutable(callee);
    CodeBlock *baseline = executable ? baselineCodeBlockFor(executable, kind) : NULL;
    if (!baseline)
        return UINT32_MAX;
    CodeBlock *target = plan->forFTL ? FunctionExecutable_codeBlockFor(executable, kind) : baseline;
    if (!canInline(target, kind, CallVariant_isClosureCall(callee), plan->forFTL) || !isSmallEnoughToInlineCodeInto(plan->root))
        return UINT32_MAX;
    uint32_t recursion = 0;
    for (const DFGInliningPlanSite *ancestor = parent; ancestor; ancestor = ancestor->parent) {
        if (ancestor->callee->ownerExecutable == executable && ++recursion >= Options.maximumInliningRecursion)
            return UINT32_MAX;
    }
    return plan->forFTL ? CodeBlock_bytecodeCostForFTLInlining(target) : CodeBlock_bytecodeCost(target);
}

/// Only places with several callees count their calls. So the tier of the callee says how hot it is, and how surely its code stays.
static double calleeTierBonus(const FunctionExecutable *executable, CodeSpecializationKind kind)
{
    double power = 0;
    CodeBlock *code = FunctionExecutable_codeBlockFor(executable, kind);
    switch (code ? CodeBlock_jitType(code) : JITType_None) {
    case JITType_FTLJIT: power = Options.inliningPlanTierBonusPowerForFTL; break;
    case JITType_DFGJIT: power = Options.inliningPlanTierBonusPowerForDFG; break;
    case JITType_BaselineJIT: power = Options.inliningPlanTierBonusPowerForBaseline; break;
    case JITType_None: case JITType_HostCallThunk: case JITType_InterpreterThunk: break;
    }
    return pow(Options.inliningPlanTierBonusBase, power);
}

typedef struct SurveyedCallSite { BytecodeIndex index; CodeSpecializationKind kind; CallLinkStatus status; } SurveyedCallSite;
typedef struct Survey { Arena *arena; CodeBlock *code; Vector(SurveyedCallSite) sites; } Survey;
static void surveyCallLinkInfo(void *opaque, CallLinkInfo *info, BytecodeIndex index)
{
    Survey *s = opaque;
    CallLinkStatus status = CallLinkStatus_computeForCallLinkInfo(s->code, info, (ExitSiteData){ 0 }, ExitFromAnyInlineKind);
    if (CallLinkStatus_canOptimize(&status))
        Vector_append(s->arena, &s->sites, (SurveyedCallSite){ index, CallLinkInfo_specializationKindFor((CallType)info->callType), status });
}

static void surveyCallSites(InliningPlan *plan, DFGInliningPlanSite *parent, CodeBlock *code, uint32_t depth)
{
    if (depth >= Options.maximumInliningDepth || plan->siteCount >= Options.maximumGlobalInliningPlanSites || !JITCode_isBaselineCode(CodeBlock_jitType(code)))
        return;
    Arena *arena = plan->parser->graph->arena;
    Survey survey = { .arena = arena, .code = code };
    Lock_lock(&code->lock);
    CodeBlock_forEachLLIntOrBaselineCallLinkInfo(code, surveyCallLinkInfo, &survey);
    Lock_unlock(&code->lock);
    Vector_for(&survey.sites, i) {
        const SurveyedCallSite *at = &survey.sites.data[i];
        uint32_t cost = 0;
        FunctionExecutable *first = NULL;
        for (uint32_t k = 0; k < at->status.variantCount; k++) {
            uint32_t price = priceCandidate(plan, at->status.variants[k], at->kind, depth, parent);
            if (price == UINT32_MAX)
                continue;
            cost += price;
            if (!first)
                first = CallVariant_functionExecutable(at->status.variants[k]);
        }
        if (!first)
            continue;
        DFGInliningPlanSite *site = Arena_allocate(arena, sizeof *site);
        *site = (DFGInliningPlanSite){ .parent = parent, .callIndex = at->index, .callee = baselineCodeBlockFor(first, at->kind), .cost = cost, .depth = depth, .surveyIndex = plan->siteCount++ };
        site->score = calleeTierBonus(first, at->kind) / (pow(Options.inliningPlanDepthPenalty, depth) * log2(4.0 + cost));
        Vector_append(arena, &parent->children, site);
        surveyCallSites(plan, site, site->callee, depth + 1);
    }
}

typedef Vector(DFGInliningPlanSite *) SiteQueue;
static bool comesBefore(const DFGInliningPlanSite *a, const DFGInliningPlanSite *b) { return a->score != b->score ? a->score > b->score : a->surveyIndex < b->surveyIndex; }

static void enqueueChildren(Arena *arena, SiteQueue *queue, const DFGInliningPlanSite *parent)
{
    Vector_for(&parent->children, i) {
        DFGInliningPlanSite *site = parent->children.data[i];
        uint32_t at = queue->size;
        Vector_append(arena, queue, site);
        for (; at && comesBefore(site, queue->data[(at - 1) / 2]); at = (at - 1) / 2)
            queue->data[at] = queue->data[(at - 1) / 2];
        queue->data[at] = site;
    }
}

static DFGInliningPlanSite *dequeue(SiteQueue *queue)
{
    DFGInliningPlanSite *best = queue->data[0], *last = Vector_takeLast(queue);
    for (uint32_t at = 0; queue->size;) {
        uint32_t child = 2 * at + 1;
        if (child + 1 < queue->size && comesBefore(queue->data[child + 1], queue->data[child]))
            child++;
        if (child >= queue->size || !comesBefore(queue->data[child], last)) {
            queue->data[at] = last;
            break;
        }
        queue->data[at] = queue->data[child];
        at = child;
    }
    return best;
}

void DFG_planInlining(DFGByteCodeParser *p)
{
    if (!Options.useGlobalInliningPlanner || isUnlinked(p))
        return;
    Arena *arena = p->graph->arena;
    InliningPlan plan = { .parser = p, .root = p->graph->profiledBlock, .forFTL = isFTL(p) };
    DFGInliningPlanSite *root = p->planRoot = Arena_allocate(arena, sizeof *root);
    *root = (DFGInliningPlanSite){ .callee = plan.root, .isPlanned = true };
    surveyCallSites(&plan, root, plan.root, 1);
    uint32_t budget = plan.forFTL ? Options.globalInliningPlanBudgetForFTL : Options.globalInliningPlanBudgetForDFG;
    SiteQueue queue = { 0 };
    enqueueChildren(arena, &queue, root);
    while (queue.size) {
        DFGInliningPlanSite *site = dequeue(&queue);
        if (site->cost > budget)
            continue;
        site->isPlanned = true;
        budget -= site->cost;
        enqueueChildren(arena, &queue, site);
    }
}

static DFGInliningPlanSite *planSiteNow(const DFGByteCodeParser *p)
{
    const DFGInliningPlanSite *parent = p->inlineStackTop->planSite;
    for (uint32_t i = 0; parent && i < parent->children.size; i++) {
        if (BytecodeIndex_offset(parent->children.data[i]->callIndex) == BytecodeIndex_offset(p->currentIndex))
            return parent->children.data[i];
    }
    return NULL;
}

/// A place that the survey has not met is not forbidden: the parser knows callees that no link says.
bool DFGByteCodeParser_planPermitsInlining(DFGByteCodeParser *p)
{
    const DFGInliningPlanSite *site = planSiteNow(p);
    return !site || site->isPlanned;
}

/// getCallerSkippingTailCalls() finds nobody: whatever is called at the end of this frame returns to the caller of the code.
static bool allInlineFramesAreTailCalls(const DFGByteCodeParser *p)
{
    InlineCallFrame *frame = p->inlineStackTop->inlineCallFrame;
    return !frame || !InlineCallFrame_getCallerSkippingTailCalls(frame, NULL);
}

static DFGNode *callNode(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, DFGNode *callee, uint32_t argumentCountIncludingThis, int32_t registerOffset, SpeculatedType prediction, DFGNode *thisForEval, DFGNode *scopeForEval)
{
    uint32_t first = p->graph->varArgChildren.size;
    DFGByteCodeParser_addVarArgChild(p, U(callee));
    p->parameterSlots = larger(p->parameterSlots, parameterSlotsForArgCount(argumentCountIncludingThis));
    for (uint32_t i = 0; i < argumentCountIncludingThis; i++)
        DFGByteCodeParser_addVarArgChild(p, U(DFGByteCodeParser_get(p, argumentIncludingThis(i, registerOffset))));
    if (op == DFG_CallDirectEval) {
        DFGByteCodeParser_addVarArgChild(p, U(thisForEval));
        DFGByteCodeParser_addVarArgChild(p, DFGEdge_make(scopeForEval, KnownCellUse));
    }
    return DFGByteCodeParser_addToGraphVarArg(p, op, info, prediction, first);
}

DFGNode *DFGByteCodeParser_addCallWithoutSettingResult(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, DFGNode *callee, uint32_t argumentCountIncludingThis, int32_t registerOffset, SpeculatedType prediction)
{
    return callNode(p, op, info, callee, argumentCountIncludingThis, registerOffset, prediction, NULL, NULL);
}

static void setIfWanted(DFGByteCodeParser *p, VirtualRegister result, DFGNode *value)
{
    if (result != InvalidVirtualRegister)
        DFGByteCodeParser_set(p, result, value, NormalSet);
}

DFGNode *DFGByteCodeParser_addCall(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, uint64_t info, DFGNode *callee, uint32_t argumentCountIncludingThis, int32_t registerOffset, SpeculatedType prediction)
{
    if (op == DFG_TailCall) {
        if (allInlineFramesAreTailCalls(p))
            return DFGByteCodeParser_addCallWithoutSettingResult(p, op, info, callee, argumentCountIncludingThis, registerOffset, SpecNone);
        op = DFG_TailCallInlinedCaller;
    }
    DFGNode *call = DFGByteCodeParser_addCallWithoutSettingResult(p, op, info, callee, argumentCountIncludingThis, registerOffset, prediction);
    setIfWanted(p, result, call);
    return call;
}

CallLinkStatus DFGByteCodeParser_callLinkStatus(DFGByteCodeParser *p)
{
    const DFGInlineStackEntry *top = p->inlineStackTop;
    return CallLinkStatus_computeFor(top->profiledBlock, DFGByteCodeParser_currentCodeOrigin(p), &top->baselineMap, &p->icContextStack);
}

static JSCell *cellConstant(const DFGNode *node)
{
    if (!DFGNode_isConstant(node))
        return NULL;
    JSValue value = DFGNode_constant(node)->value;
    return value != ValueEmpty && JSValue_isCell(value) ? JSValue_asCell(value) : NULL;
}

/// What the graph itself says of the callee. A function that is made here has a known text; but as long as the link has seen nobody, or several, that says nothing about the call.
static void refineStatically(const DFGByteCodeParser *p, CallLinkStatus *status, const DFGNode *callTarget)
{
    if (isUnlinked(p) || !CallLinkStatus_canOptimize(status))
        return;
    JSCell *cell = cellConstant(callTarget);
    if (cell)
        CallLinkStatus_setProvenConstantCallee(status, (CallVariant){ cell });
    else if (DFGNode_isFunctionAllocation(callTarget) && status->variantCount == 1)
        CallLinkStatus_makeClosureCall(status);
}

static CallLinkStatus *recordStatus(DFGByteCodeParser *p, const CallLinkStatus *status)
{
    return RecordedStatuses_addCallLinkStatus(p->graph->arena, &p->plan->recordedStatuses, DFGByteCodeParser_currentCodeOrigin(p), status);
}

static void filterCallLinkStatus(DFGByteCodeParser *p, const CallLinkStatus *status, DFGNode *callTarget)
{
    DFGByteCodeParser_addToGraph(p, DFG_FilterCallLinkStatus, PTR(recordStatus(p, status)), 0, U(callTarget), NONE, NONE);
}

void DFGByteCodeParser_emitFunctionChecks(DFGByteCodeParser *p, CallVariant callee, DFGNode *callTarget, VirtualRegister thisArgument)
{
    DFGNode *thisNode = thisArgument != InvalidVirtualRegister ? DFGByteCodeParser_get(p, thisArgument) : NULL;
    if (CallVariant_isClosureCall(callee)) {
        JSCell *constant = cellConstant(callTarget);
        bool isKnown = DFGNode_isFunctionAllocation(callTarget) ? DFGNode_cellOperand(callTarget)->value == CELL(callee.callee)
            : constant && constant->type == JSFunctionType && JSFunction_executable((JSFunction *)(void *)constant) == callee.callee;
        if (!isKnown)
            DFGByteCodeParser_addCheckIsConstant(p, CELL(callee.callee), add1(p, DFG_GetExecutable, callTarget));
    } else
        DFGByteCodeParser_addCheckIsConstant(p, CELL(callee.callee), callTarget);
    if (thisNode)
        add1(p, DFG_Phantom, thisNode);
}

void DFGByteCodeParser_insertCalleeChecks(DFGByteCodeParser *p, DFGCalleeChecks *checks, bool willDoInliningInsideIntrinsic)
{
    if (checks->isNeeded)
        DFGByteCodeParser_emitFunctionChecks(p, checks->callee, checks->callTarget, checks->thisArgument);
    checks->didInsertChecks = true;
    checks->didDoInliningInsideIntrinsic = willDoInliningInsideIntrinsic;
}

void DFGByteCodeParser_emitArgumentPhantoms(DFGByteCodeParser *p, int32_t registerOffset, uint32_t argumentCountIncludingThis)
{
    for (uint32_t i = 0; i < argumentCountIncludingThis; i++)
        add1(p, DFG_Phantom, DFGByteCodeParser_get(p, argumentIncludingThis(i, registerOffset)));
}

/// One call with all that is said about it, on its way through handleInlining and handleCallVariant.
typedef struct CallHere {
    VirtualRegister result, thisArgument;
    int32_t registerOffset;
    uint32_t argumentCountIncludingThis;
    BytecodeIndex osrExitIndex;
    DFGNodeType op;
    InlineCallFrameKind kind;
    SpeculatedType prediction;
} CallHere;

/// The frame of a direct call is as large as its callee wants, so that the callee need not move it. False: too large, or a class is called with `new` that cannot be.
static bool makeRoomForDirectCall(DFGByteCodeParser *p, const FunctionExecutable *executable, DFGNodeType op, uint32_t argumentCountIncludingThis)
{
    if (op == DFG_Construct && executable->unlinkedExecutable->constructAbility == ConstructAbility_CannotConstruct)
        return false;
    uint32_t allocated = larger(executable->unlinkedExecutable->parameterCount + 1, argumentCountIncludingThis);
    if (allocated > Options.maximumDirectCallStackSize)
        return false;
    p->parameterSlots = larger(p->parameterSlots, parameterSlotsForArgCount(allocated));
    return true;
}

/// The frame that a recursive tail call can use again: its number of arguments and its callee are written into the graph as constants, so both have to be the same.
static bool canLoopBackTo(const DFGByteCodeParser *p, const DFGInlineStackEntry *e, CallVariant callee, uint32_t argumentCountIncludingThis, bool *stopsHere)
{
    const InlineCallFrame *frame = e->inlineCallFrame;
    if (CallVariant_executable(callee) != (JSCell *)(void *)e->codeBlock->ownerExecutable)
        return false;
    if (!frame) {
        *stopsHere = argumentCountIncludingThis > p->graph->codeBlock->numParameters;
        return !*stopsHere;
    }
    return argumentCountIncludingThis == frame->argumentCountIncludingThis && !InlineCallFrame_isVarargs(frame)
        && (frame->isClosureCall || frame->calleeRecovery->source.constant == CELL(CallVariant_function(callee)));
}

static void jumpBackTo(DFGByteCodeParser *p, DFGInlineStackEntry *target, DFGNode *callTarget, int32_t registerOffset, uint32_t argumentCountIncludingThis)
{
    DFGByteCodeParser_flushForTerminal(p);
    if (!target->inlineCallFrame) {
        add1(p, DFG_SetCallee, callTarget);
        DFGByteCodeParser_addToGraph(p, DFG_SetArgumentCountIncludingThis, argumentCountIncludingThis, 0, NONE, NONE, NONE);
    } else if (target->inlineCallFrame->isClosureCall)
        DFGByteCodeParser_setDirect(p, DFGByteCodeParser_remapRegister(target, CallFrameSlot_callee), callTarget, NormalSet);
    uint32_t argument = 0;
    for (; argument < argumentCountIncludingThis; argument++)
        DFGByteCodeParser_setDirect(p, DFGByteCodeParser_remapRegister(target, argumentIncludingThis(argument, 0)), DFGByteCodeParser_get(p, argumentIncludingThis(argument, registerOffset)), NormalSet);
    DFGNode *undefined = DFGByteCodeParser_jsConstant(p, ValueUndefined);
    for (; argument < target->codeBlock->numParameters; argument++)
        DFGByteCodeParser_setDirect(p, DFGByteCodeParser_remapRegister(target, argumentIncludingThis(argument, 0)), undefined, NormalSet);
    for (uint32_t local = 0; local < target->codeBlock->numVars; local++)
        DFGByteCodeParser_setDirect(p, DFGByteCodeParser_remapRegister(target, -1 - (int32_t)local), undefined, NormalSet);
    BytecodeIndex index = p->currentIndex;
    DFGInlineStackEntry *top = p->inlineStackTop;
    p->inlineStackTop = target;
    p->currentIndex = BytecodeIndex_make(JSInstructionStream_at(target->codeBlock->unlinkedCode->instructions, 0).size, 0);
    p->exitOK = true;
    DFGByteCodeParser_processSetLocalQueue(p);
    p->currentIndex = index;
    p->inlineStackTop = top;
    p->exitOK = false;
    if (!target->entryBlockForRecursiveTailCall)
        abort();
    DFGByteCodeParser_addJumpTo(p, target->entryBlockForRecursiveTailCall);
}

/// Reusing the machine frame overwrites argumentCountIncludingThis in place, which is only sound when the frame carries no extra arguments beyond numParameters; otherwise a real tail call reclaims the extra stack slots.
static void jumpBackOrTailCallRoot(DFGByteCodeParser *p, const CallHere *c, DFGInlineStackEntry *root, DFGNode *callTarget, CallVariant callee)
{
    DFGOperand calleeSlot = DFGByteCodeParser_remapRegister(p->inlineStackTop, c->registerOffset + CallFrameSlot_callee);
    DFGByteCodeParser_setDirect(p, calleeSlot, callTarget, ImmediateSetWithFlush);
    DFGByteCodeParser_emitExitOK(p);
    DFGNode *count = DFGByteCodeParser_addToGraph(p, DFG_GetArgumentCountIncludingThis, 0, SpecInt32Only, NONE, NONE, NONE);
    DFGNode *limit = DFGByteCodeParser_jsConstant(p, JSValue_fromInt32((int32_t)p->graph->codeBlock->numParameters));
    DFGNode *fits = DFGByteCodeParser_addToGraph(p, DFG_CompareBelowEq, 0, 0, U(count), U(limit), NONE);
    DFGBasicBlock *loopBlock = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGBasicBlock *callBlock = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGBranchData *branch = Arena_allocate(p->graph->arena, sizeof *branch);
    branch->taken.block = loopBlock;
    branch->notTaken.block = callBlock;
    DFGByteCodeParser_addToGraph(p, DFG_Branch, PTR(branch), 0, U(fits), NONE, NONE);
    p->currentBlock->isLinked = true;

    p->currentBlock = loopBlock;
    DFGByteCodeParser_prepareToParseBlock(p);
    p->exitOK = true;
    jumpBackTo(p, root, DFGByteCodeParser_getDirect(p, calleeSlot), c->registerOffset, c->argumentCountIncludingThis);

    p->currentBlock = callBlock;
    DFGByteCodeParser_prepareToParseBlock(p);
    p->exitOK = true;
    DFGNode *target = DFGByteCodeParser_getDirect(p, calleeSlot);
    DFGNode *call = DFGByteCodeParser_addCall(p, c->result, c->op, 0, target, c->argumentCountIncludingThis, c->registerOffset, c->prediction);
    FunctionExecutable *executable = CallVariant_functionExecutable(callee);
    if (executable && makeRoomForDirectCall(p, executable, c->op, c->argumentCountIncludingThis))
        DFGNode_convertToDirectCall(call, DFGGraph_freeze(p->graph, CELL(executable)));
    p->currentBlock->isLinked = true;
}

/// A tail call of oneself, or of a function that has come here through tail calls only, is a loop. In DFG it stays a call: a loop there would keep the counter of the callee from FTL.
static bool handleRecursiveTailCall(DFGByteCodeParser *p, const CallHere *c, DFGNode *callTarget, CallVariant callee, DFGCalleeChecks *checks)
{
    if (!Options.optimizeRecursiveTailCalls || !isFTL(p))
        return false;
    for (DFGInlineStackEntry *e = p->inlineStackTop;; e = e->caller) {
        bool stopsHere = false;
        if (canLoopBackTo(p, e, callee, c->argumentCountIncludingThis, &stopsHere)) {
            DFGByteCodeParser_insertCalleeChecks(p, checks, false);
            if (!e->inlineCallFrame)
                jumpBackOrTailCallRoot(p, c, e, callTarget, callee);
            else
                jumpBackTo(p, e, callTarget, c->registerOffset, c->argumentCountIncludingThis);
            return true;
        }
        if (stopsHere || !e->inlineCallFrame || e->inlineCallFrame->kind != InlineCallFrame_TailCall)
            return false;
    }
}

/// InlineAttribute::Always, the word @alwaysInline of a library in JavaScript.
static bool isAlwaysInline(const FunctionExecutable *executable) { return executable->unlinkedExecutable && executable->unlinkedExecutable->isAlwaysInline; }

DFGInliningCost DFGByteCodeParser_inliningCost(DFGByteCodeParser *p, CallVariant callee, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind)
{
    const DFGInliningCost never = { UINT32_MAX, false };
    CodeSpecializationKind specialization = specializationKindFor(kind);
    FunctionExecutable *executable = CallVariant_functionExecutable(callee);
    CodeBlock *baseline = p->hasDebuggerEnabled || isUnlinked(p) || !executable ? NULL : baselineCodeBlockFor(executable, specialization);
    if (!baseline || (!Options.useArityFixupInlining && baseline->numParameters > argumentCountIncludingThis))
        return never;
    CodeBlock *target = isFTL(p) ? FunctionExecutable_codeBlockFor(executable, specialization) : baseline;
    if (!canInline(target, specialization, CallVariant_isClosureCall(callee), isFTL(p)) || !isSmallEnoughToInlineCodeInto(p->graph->codeBlock))
        return never;
    uint32_t depth = 0, recursion = 0;
    for (const DFGInlineStackEntry *e = p->inlineStackTop; e; e = e->caller) {
        if (++depth >= Options.maximumInliningDepth)
            return never;
        if (e->codeBlock->ownerExecutable == executable && ++recursion >= Options.maximumInliningRecursion)
            return never;
    }
    return (DFGInliningCost){ isFTL(p) ? CodeBlock_bytecodeCostForFTLInlining(target) : CodeBlock_bytecodeCost(target), isAlwaysInline(executable) };
}

static uint32_t numberOfStackPaddingSlots(const CodeBlock *code, uint32_t argumentCountIncludingThis)
{
    if (argumentCountIncludingThis >= code->numParameters)
        return 0;
    return aligned(code->numParameters + CallFrame_headerSizeInRegisters) - aligned(argumentCountIncludingThis + CallFrame_headerSizeInRegisters);
}

/// MovHint now, SetLocal when the whole frame stands: an exit between two of them would find half of each frame.
static void hintAndSetLater(DFGByteCodeParser *p, DFGOperand to, DFGNode *value)
{
    DFGByteCodeParser_addToGraph(p, DFG_MovHint, DFGOperand_asBits(to), 0, U(value), NONE, NONE);
    Vector_append(p->graph->arena, &p->setLocalQueue, (DFGDelayedSetLocal){ DFGByteCodeParser_currentCodeOrigin(p), to, value, ImmediateNakedSet });
}

/// Varargs: LoadVarargs writes the arguments onto the stack, and the callee's registers get their variables here.
typedef struct VarargsLoad {
    CallVariant callee;
    DFGNode *callTarget;
    VirtualRegister thisArgument, arguments, firstOperand;
    int32_t registerOffset;
    uint32_t argumentsOffset, maxArgumentCountIncludingThis, mandatoryMinimum, operandCount;
    const BitVector *spread;
} VarargsLoad;
static void loadVarargs(DFGByteCodeParser *p, const VarargsLoad *v, CodeBlock *callee);

static void inlineBody(DFGByteCodeParser *p, DFGNode *callTarget, const DFGOperand *result, CallVariant callee, int32_t registerOffset, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind, DFGBasicBlock *continuation, DFGCalleeChecks *checks, const VarargsLoad *varargs)
{
    DFGGraph *g = p->graph;
    JSInstruction instruction = p->currentInstruction;
    CodeBlock *codeBlock = baselineCodeBlockFor(CallVariant_functionExecutable(callee), specializationKindFor(kind));
    if (checks)
        DFGByteCodeParser_insertCalleeChecks(p, checks, false);
    if (varargs)
        loadVarargs(p, varargs, codeBlock);

    DFGInlineStackEntry *caller = p->inlineStackTop, entry;
    uint32_t missing = codeBlock->numParameters > argumentCountIncludingThis ? codeBlock->numParameters - argumentCountIncludingThis : 0;
    int32_t registerOffsetAfterFixup = registerOffset - (int32_t)numberOfStackPaddingSlots(codeBlock, argumentCountIncludingThis);
    VirtualRegister start = registerOf(DFGByteCodeParser_remapRegister(caller, registerOffsetAfterFixup)) + CallFrame_headerSizeInRegisters;
    DFGByteCodeParser_ensureLocals(p, localOf(start) + 1 + CallFrame_headerSizeInRegisters + codeBlock->numCalleeLocals);
    DFGByteCodeParser_ensureTmps(p, (caller->inlineCallFrame ? caller->inlineCallFrame->tmpOffset : 0) + caller->codeBlock->unlinkedCode->numTmps + caller->numPrivateTmps + codeBlock->unlinkedCode->numTmps);
    uint32_t argumentPositionStart = g->argumentPositions.size;

    DFGVariableAccessData *calleeVariable = NULL;
    if (CallVariant_isClosureCall(callee)) {
        calleeVariable = DFGNode_variableAccessData(DFGByteCodeParser_set(p, registerOffsetAfterFixup + CallFrameSlot_callee, callTarget, ImmediateNakedSet));
        calleeVariable->shouldNeverUnbox = true;
    }

    CodeOrigin oldExitOrigin = p->currentExitOrigin;
    p->currentExitOrigin = DFGByteCodeParser_currentCodeOrigin(p);
    DFGInliningPlanSite *site = planSiteNow(p);
    DFGByteCodeParser_pushInlineStackEntry(p, &entry, codeBlock, (JSCell *)(void *)CallVariant_function(callee), result, start, argumentCountIncludingThis, kind, continuation);
    entry.planSite = site;
    BytecodeIndex oldIndex = p->currentIndex;
    p->currentIndex = 0;
    p->exitOK = false;

    switch (kind) {
    case InlineCallFrame_GetterCall: case InlineCallFrame_SetterCall: case InlineCallFrame_ProxyObjectLoadCall: case InlineCallFrame_ProxyObjectStoreCall: case InlineCallFrame_ProxyObjectInCall:
        for (uint32_t i = 0; i < argumentCountIncludingThis; i++) {
            DFGOperand argument = DFGByteCodeParser_remapRegister(caller, argumentIncludingThis(i, registerOffset));
            hintAndSetLater(p, argument, DFGByteCodeParser_getDirect(p, argument));
        }
        break;
    case InlineCallFrame_Call: case InlineCallFrame_Construct: case InlineCallFrame_TailCall: case InlineCallFrame_CallVarargs: case InlineCallFrame_ConstructVarargs: case InlineCallFrame_TailCallVarargs:
    case InlineCallFrame_ArraySortComparatorCall:
        break;
    }
    if (missing) {
        DFGNode *undefined = DFGByteCodeParser_jsConstant(p, ValueUndefined);
        for (uint32_t i = 0; registerOffsetAfterFixup != registerOffset && i < argumentCountIncludingThis; i++) {
            DFGNode *value = DFGByteCodeParser_getDirect(p, DFGByteCodeParser_remapRegister(caller, argumentIncludingThis(i, registerOffset)));
            hintAndSetLater(p, DFGByteCodeParser_remapRegister(&entry, argumentIncludingThis(i, 0)), value);
        }
        for (uint32_t i = 0; i < missing; i++)
            hintAndSetLater(p, DFGByteCodeParser_remapRegister(&entry, argumentIncludingThis(argumentCountIncludingThis + i, 0)), undefined);
    }
    p->currentExitOrigin = oldExitOrigin;
    DFGByteCodeParser_emitExitOK(p);
    DFGByteCodeParser_processSetLocalQueue(p);
    Vector_append(g->arena, &g->inlineVariableData, (struct DFGInlineVariableData){ entry.inlineCallFrame, argumentPositionStart, calleeVariable });

    DFGByteCodeParser_parseCodeBlock(p);
    DFGByteCodeParser_clearCaches(p);
    p->currentIndex = oldIndex;
    p->exitOK = false;
    DFGByteCodeParser_linkBlocks(p, &entry);
    p->currentBlock = entry.continuationBlock ? entry.continuationBlock : DFGByteCodeParser_allocateUntargetableBlock(p);
    assert(!DFGBasicBlock_terminal(p->currentBlock, NULL));
    DFGByteCodeParser_prepareToParseBlock(p);
    p->currentInstruction = instruction;
    DFGByteCodeParser_popInlineStackEntry(p);
}

void DFGByteCodeParser_inlineCall(DFGByteCodeParser *p, DFGNode *callTarget, const DFGOperand *result, CallVariant callee, int32_t registerOffset, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind, DFGBasicBlock *continuation, DFGCalleeChecks *checks)
{
    inlineBody(p, callTarget, result, callee, registerOffset, argumentCountIncludingThis, kind, continuation, checks, NULL);
}

static const DFGOperand *machineOperandOf(const DFGByteCodeParser *p, VirtualRegister result, DFGOperand *place)
{
    if (result == InvalidVirtualRegister)
        return NULL;
    *place = DFGByteCodeParser_remapRegister(p->inlineStackTop, result);
    return place;
}

/// The current block goes on in the block behind the call, where Baseline would be at the next instruction.
static void joinAt(DFGByteCodeParser *p, DFGBasicBlock *continuation, BytecodeIndex osrExitIndex)
{
    p->currentIndex = osrExitIndex;
    p->exitOK = true;
    DFGByteCodeParser_processSetLocalQueue(p);
    if (DFGBasicBlock_terminal(p->currentBlock, NULL))
        p->currentBlock->isLinked = true;
    else
        DFGByteCodeParser_addJumpTo(p, continuation);
}

/// handleDOMJITCall.
static bool handleDOMJITCall(DFGByteCodeParser *p, const CallHere *c, DFGCalleeChecks *checks)
{
    JSCell *executable = CallVariant_executable(checks->callee);
    const DOMJITSignature *signature = executable && executable->type == NativeExecutableType && specializationKindFor(c->kind) == CodeForCall ? ((NativeExecutable *)(void *)executable)->signature : NULL;
    if (!signature || c->argumentCountIncludingThis != 1 + signature->argumentCount || DFGByteCodeParser_hasExitSite(p, ExitKind_BadType))
        return false;
    DFGByteCodeParser_insertCalleeChecks(p, checks, false);
    DFGByteCodeParser_addCall(p, c->result, DFG_Call, PTR(signature), checks->callTarget, c->argumentCountIncludingThis, c->registerOffset, c->prediction);
    return true;
}

static DFGCallOptimizationResult handleWithoutBody(DFGByteCodeParser *p, const CallHere *c, DFGCalleeChecks *checks)
{
    CallVariant callee = checks->callee;
    CodeSpecializationKind specialization = specializationKindFor(c->kind);
    JSFunction *function = CallVariant_function(callee);
    if (function && DFGByteCodeParser_handleConstantFunction(p, checks->callTarget, c->result, &function->object, c->registerOffset, c->argumentCountIncludingThis, specialization, c->prediction, checks))
        return CallOptimizationResult_Inlined;
    uint32_t intrinsic = CallVariant_intrinsicFor(callee, specialization);
    if (intrinsic != NoIntrinsic) {
        DFGCallOptimizationResult result = DFGByteCodeParser_handleIntrinsicCall(p, checks->callTarget, c->result, callee, intrinsic, c->registerOffset, c->argumentCountIncludingThis, c->osrExitIndex, c->op, c->kind, c->prediction, checks);
        if (result != CallOptimizationResult_DidNothing)
            return result;
    }
    return handleDOMJITCall(p, c, checks) ? CallOptimizationResult_Inlined : CallOptimizationResult_DidNothing;
}

static DFGCallOptimizationResult handleCallVariant(DFGByteCodeParser *p, const CallHere *c, DFGNode *callTarget, CallVariant callee, uint32_t *balance, DFGBasicBlock *continuation, bool needsToCheckCallee)
{
    DFGCalleeChecks checks = { .callee = callee, .callTarget = callTarget, .thisArgument = c->thisArgument, .isNeeded = needsToCheckCallee };
    if (c->kind == InlineCallFrame_TailCall && handleRecursiveTailCall(p, c, callTarget, callee, &checks))
        return CallOptimizationResult_OptimizedToJump;
    if (!*balance)
        return CallOptimizationResult_DidNothing;
    DFGCallOptimizationResult special = handleWithoutBody(p, c, &checks);
    if (checks.didInsertChecks != (special != CallOptimizationResult_DidNothing))
        abort();
    if (special != CallOptimizationResult_DidNothing) {
        if (!checks.didDoInliningInsideIntrinsic) {
            add1(p, DFG_Phantom, callTarget);
            DFGByteCodeParser_emitArgumentPhantoms(p, c->registerOffset, c->argumentCountIncludingThis);
        }
        --*balance;
        if (continuation)
            joinAt(p, continuation, c->osrExitIndex);
        return special;
    }
    DFGInliningCost price = DFGByteCodeParser_inliningCost(p, callee, c->argumentCountIncludingThis, c->kind);
    if (!price.isAlways && (!DFGByteCodeParser_planPermitsInlining(p) || price.cost > *balance))
        return CallOptimizationResult_DidNothing;
    DFGOperand place;
    DFGByteCodeParser_inlineCall(p, callTarget, machineOperandOf(p, c->result, &place), callee, c->registerOffset, c->argumentCountIncludingThis, c->kind, continuation, &checks);
    *balance -= smaller(*balance, price.cost);
    return CallOptimizationResult_Inlined;
}

static bool callsOnlyGeneratorBodies(const CallLinkStatus *status)
{
    for (uint32_t i = 0; i < status->variantCount; i++) {
        const FunctionExecutable *executable = CallVariant_functionExecutable(status->variants[i]);
        if (!executable || !executable->unlinkedExecutable || executable->unlinkedExecutable->parseMode != SourceParseMode_GeneratorBodyMode)
            return false;
    }
    return status->variantCount;
}

static uint32_t getInliningBalance(const DFGByteCodeParser *p, const CallLinkStatus *status, CodeSpecializationKind specialization)
{
    bool ftl = isFTL(p);
    uint32_t balance = ftl ? Options.maximumFunctionForCallInlineCandidateBytecodeCostForFTL : Options.maximumFunctionForCallInlineCandidateBytecodeCostForDFG;
    if (specialization == CodeForConstruct)
        balance = smaller(balance, ftl ? Options.maximumFunctionForConstructInlineCandidateBytecodeCostForFTL : Options.maximumFunctionForConstructInlineCandidateBytecodeCostForDFG);
    if (CallLinkStatus_isClosureCall(status))
        balance = smaller(balance, ftl ? Options.maximumFunctionForClosureCallInlineCandidateBytecodeCostForFTL : Options.maximumFunctionForClosureCallInlineCandidateBytecodeCostForDFG);
    return balance;
}

/// One callee whose body stays where it is.
static DFGCallOptimizationResult emitDirectCall(DFGByteCodeParser *p, const CallHere *c, DFGNode *callTarget, CallVariant callee)
{
    JSCell *executable = CallVariant_executable(callee);
    if (DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue) || DFGByteCodeParser_hasExitSite(p, ExitKind_BadType) || !executable || (c->op != DFG_Call && c->op != DFG_TailCall && c->op != DFG_Construct))
        return CallOptimizationResult_DidNothing;
    uint32_t intrinsic = executable->type == NativeExecutableType ? ((NativeExecutable *)(void *)executable)->intrinsic : ((FunctionExecutable *)(void *)executable)->intrinsic;
    if ((intrinsic == WasmFunctionIntrinsic && !Options.forceICFailure) || intrinsic == BoundFunctionCallIntrinsic)
        return CallOptimizationResult_DidNothing;
    const FunctionExecutable *functionExecutable = CallVariant_functionExecutable(callee);
    if (functionExecutable && !makeRoomForDirectCall(p, functionExecutable, c->op, c->argumentCountIncludingThis))
        return CallOptimizationResult_DidNothing;
    CallLinkStatus only = CallLinkStatus_forVariant(callee);
    recordStatus(p, &only);
    DFGByteCodeParser_emitFunctionChecks(p, callee, callTarget, c->thisArgument);
    DFGNode *call = DFGByteCodeParser_addCall(p, c->result, c->op, 0, callTarget, c->argumentCountIncludingThis, c->registerOffset, c->prediction);
    bool isTerminal = call->op == DFG_TailCall;
    DFGNode_convertToDirectCall(call, DFGGraph_freeze(p->graph, CELL(executable)));
    return isTerminal ? CallOptimizationResult_InlinedTerminal : CallOptimizationResult_Inlined;
}

static bool emitDirectCallForPolymorphicCallVariant(DFGByteCodeParser *p, const CallHere *c, CallVariant callee)
{
    if ((c->op != DFG_Call && c->op != DFG_Construct) || (c->kind != InlineCallFrame_Call && c->kind != InlineCallFrame_Construct))
        return false;
    JSFunction *function = CallVariant_function(callee);
    FunctionExecutable *executable = CallVariant_functionExecutable(callee);
    if (!function || !executable || !makeRoomForDirectCall(p, executable, c->op, c->argumentCountIncludingThis))
        return false;
    DFGNode *call = DFGByteCodeParser_addCall(p, c->result, c->op, 0, DFGByteCodeParser_weakJSConstant(p, &function->object.cell), c->argumentCountIncludingThis, c->registerOffset, c->prediction);
    DFGNode_convertToDirectCall(call, DFGGraph_freeze(p->graph, CELL(executable)));
    return true;
}

/// Several callees, only in FTL: a Switch over the function or its text, a block for each, one for all others. The first callee for which nothing can be done ends the list: those behind it come less often.
static DFGCallOptimizationResult inlineSeveral(DFGByteCodeParser *p, const CallHere *c, DFGNode *callTarget, const CallLinkStatus *status, uint32_t balance)
{
    DFGGraph *g = p->graph;
    if (callsOnlyGeneratorBodies(status) && (g->codeBlock->unlinkedCode->parseMode == SourceParseMode_GeneratorBodyMode || g->codeBlock->unlinkedCode->isBuiltinFunction))
        return CallOptimizationResult_DidNothing;
    if (!Options.usePolymorphicCallInliningForNonStubStatus && !status->isBasedOnStub)
        return CallOptimizationResult_DidNothing;
    uint32_t extraBalance = (uint32_t)(balance * (sqrt(status->variantCount) - 1.0)), closureCalls = 0;
    for (uint32_t i = 0; i < status->variantCount; i++)
        closureCalls += CallVariant_isClosureCall(status->variants[i]);
    if (closureCalls && closureCalls != status->variantCount)
        return CallOptimizationResult_DidNothing;
    DFGNode *switchedOn = closureCalls ? add1(p, DFG_GetExecutable, callTarget) : callTarget;

    DFGOperand callee = DFGByteCodeParser_remapRegister(p->inlineStackTop, c->registerOffset + CallFrameSlot_callee);
    DFGByteCodeParser_setDirect(p, callee, callTarget, ImmediateSetWithFlush);
    DFGByteCodeParser_emitExitOK(p);
    DFGSwitchData *data = Arena_allocate(g->arena, sizeof *data);
    data->kind = DFG_SwitchCell;
    DFGByteCodeParser_addToGraph(p, DFG_Switch, PTR(data), 0, U(switchedOn), NONE, NONE);
    p->currentBlock->isLinked = true;
    DFGBasicBlock *continuation = DFGByteCodeParser_allocateUntargetableBlock(p);

    bool couldTakeSlowPath = status->couldTakeSlowPath;
    uint32_t originalBalance = balance;
    BytecodeIndex index = p->currentIndex;
    for (uint32_t i = 0; i < status->variantCount; i++) {
        CallVariant variant = status->variants[i];
        DFGBasicBlock *entry = p->currentBlock = DFGByteCodeParser_allocateUntargetableBlock(p);
        p->currentIndex = index;
        DFGByteCodeParser_prepareToParseBlock(p);
        p->exitOK = true;
        DFGNode *target = DFGByteCodeParser_getDirect(p, callee);
        if (handleCallVariant(p, c, target, variant, &balance, continuation, false) == CallOptimizationResult_DidNothing) {
            if (closureCalls || !emitDirectCallForPolymorphicCallVariant(p, c, variant)) {
                assert(Vector_last(&g->blocks) == p->currentBlock);
                DFGGraph_killBlockAndItsContents(g, p->currentBlock);
                Vector_removeLast(&g->blocks);
                couldTakeSlowPath = true;
                break;
            }
            joinAt(p, continuation, c->osrExitIndex);
        }
        DFGSwitchCase one = { .value = { .kind = DFG_KnownValue, .value = DFGGraph_freeze(g, CELL(variant.callee)) }, .target.block = entry };
        Vector_append(g->arena, &data->cases, one);
        uint32_t refill = smaller(originalBalance - balance, extraBalance);
        balance += refill;
        extraBalance -= refill;
    }

    p->currentBlock = DFGByteCodeParser_allocateUntargetableBlock(p);
    p->currentIndex = index;
    p->exitOK = true;
    data->fallThrough.block = p->currentBlock;
    DFGByteCodeParser_prepareToParseBlock(p);
    DFGNode *target = DFGByteCodeParser_getDirect(p, callee);
    if (couldTakeSlowPath)
        DFGByteCodeParser_addCall(p, c->result, c->op, 0, target, c->argumentCountIncludingThis, c->registerOffset, c->prediction);
    else {
        add0(p, DFG_CheckBadValue);
        add1(p, DFG_Phantom, target);
        DFGByteCodeParser_emitArgumentPhantoms(p, c->registerOffset, c->argumentCountIncludingThis);
        if (c->result != InvalidVirtualRegister)
            DFGByteCodeParser_set(p, c->result, add0(p, DFG_BottomValue), NormalSet);
    }
    joinAt(p, continuation, c->osrExitIndex);
    DFGByteCodeParser_prepareToParseBlock(p);
    p->currentIndex = index;
    p->currentBlock = continuation;
    p->exitOK = true;
    return CallOptimizationResult_Inlined;
}

static DFGCallOptimizationResult handleInlining(DFGByteCodeParser *p, const CallHere *c, DFGNode *callTarget, const CallLinkStatus *status)
{
    uint32_t balance = getInliningBalance(p, status, specializationKindFor(c->kind));
    if (!status->couldTakeSlowPath && status->variantCount == 1) {
        DFGCallOptimizationResult result = handleCallVariant(p, c, callTarget, status->variants[0], &balance, NULL, true);
        return result == CallOptimizationResult_DidNothing ? emitDirectCall(p, c, callTarget, status->variants[0]) : result;
    }
    if (!isFTL(p) || !Options.usePolymorphicCallInlining)
        return CallOptimizationResult_DidNothing;
    return inlineSeveral(p, c, callTarget, status, balance);
}

DFGTerminality DFGByteCodeParser_handleCall(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, InlineCallFrameKind kind, BytecodeIndex osrExitIndex, DFGNode *callTarget, uint32_t argumentCountIncludingThis, int32_t registerOffset, CallLinkStatus status, SpeculatedType prediction)
{
    assert(registerOffset <= 0);
    refineStatically(p, &status, callTarget);
    if (CallLinkStatus_canOptimize(&status)) {
        filterCallLinkStatus(p, &status, callTarget);
        CallHere here = { result, argumentIncludingThis(0, registerOffset), registerOffset, argumentCountIncludingThis, osrExitIndex, op, kind, prediction };
        switch (handleInlining(p, &here, callTarget, &status)) {
        case CallOptimizationResult_OptimizedToJump: case CallOptimizationResult_InlinedTerminal:
            return DFG_Terminal;
        case CallOptimizationResult_Inlined:
            return DFG_NonTerminal;
        case CallOptimizationResult_DidNothing:
            break;
        }
    }
    DFGNode *call = DFGByteCodeParser_addCall(p, result, op, 0, callTarget, argumentCountIncludingThis, registerOffset, prediction);
    return call->op == DFG_TailCall ? DFG_Terminal : DFG_NonTerminal;
}

DFGTerminality DFGByteCodeParser_handleCallInstruction(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, CallMode mode, BytecodeIndex osrExitIndex, VirtualRegister callee, uint32_t argumentCountIncludingThis, int32_t registerOffset)
{
    DFGNode *callTarget = DFGByteCodeParser_get(p, callee);
    CallLinkStatus status = DFGByteCodeParser_callLinkStatus(p);
    refineStatically(p, &status, callTarget);
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    bool hasOnlyThrown = false;
    if (prediction == SpecNone) {
        hasOnlyThrown = status.variantCount;
        for (uint32_t i = 0; i < status.variantCount; i++)
            hasOnlyThrown &= CallVariant_functionExecutable(status.variants[i]) != NULL;
        if (!hasOnlyThrown)
            add0(p, DFG_ForceOSRExit);
    }
    DFGTerminality terminality = DFGByteCodeParser_handleCall(p, result, op, kindFor(mode), osrExitIndex, callTarget, argumentCountIncludingThis, registerOffset, status, prediction);
    if (hasOnlyThrown && terminality == DFG_NonTerminal && !DFGBasicBlock_terminal(p->currentBlock, NULL)) {
        BytecodeIndex index = p->currentIndex;
        p->currentIndex = osrExitIndex;
        p->exitOK = true;
        DFGByteCodeParser_processSetLocalQueue(p);
        add0(p, DFG_ForceOSRExit);
        p->currentIndex = index;
    }
    return terminality;
}

static void addSpreadOperands(DFGByteCodeParser *p, VirtualRegister first, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++)
        DFGByteCodeParser_addVarArgChild(p, U(DFGByteCodeParser_get(p, first - (int32_t)i)));
}
static BitVector *copyBitVector(DFGGraph *g, const BitVector *from)
{
    BitVector *copy = Arena_allocate(g->arena, sizeof *copy);
    BitVector_ensure(g->arena, copy, from->bits);
    BitVector_merge(g->arena, copy, from);
    return copy;
}

/// The two steps of the instruction: the number of the arguments, kept in its temporary, then the arguments themselves. An exit in between goes on at the second one, so nobody asks the list twice for its length.
static void emitLoadArguments(DFGByteCodeParser *p, const VarargsLoad *v, DFGLoadVarargsData *data)
{
    DFGOperand countTmp = DFGByteCodeParser_remapTmp(p->inlineStackTop, VarargsArgumentCountTmp);
    if (v->spread) {
        data->bitVector = copyBitVector(p->graph, v->spread);
        uint32_t first = p->graph->varArgChildren.size;
        addSpreadOperands(p, v->firstOperand, v->operandCount);
        DFGByteCodeParser_setDirect(p, countTmp, DFGByteCodeParser_addToGraphVarArg(p, DFG_VarargsLengthWithSpread, PTR(data), 0, first), NormalSet);
        DFGByteCodeParser_progressToNextCheckpoint(p);
        first = p->graph->varArgChildren.size;
        DFGByteCodeParser_addVarArgChild(p, U(DFGByteCodeParser_getDirect(p, countTmp)));
        addSpreadOperands(p, v->firstOperand, v->operandCount);
        DFGByteCodeParser_addToGraphVarArg(p, DFG_LoadVarargsWithSpread, PTR(data), 0, first);
        return;
    }
    DFGNode *arguments = DFGByteCodeParser_get(p, v->arguments);
    DFGByteCodeParser_setDirect(p, countTmp, DFGByteCodeParser_addToGraph(p, DFG_VarargsLength, PTR(data), 0, U(arguments), NONE, NONE), NormalSet);
    DFGByteCodeParser_progressToNextCheckpoint(p);
    DFGByteCodeParser_addToGraph(p, DFG_LoadVarargs, PTR(data), 0, U(DFGByteCodeParser_getDirect(p, countTmp)), U(arguments), NONE);
}

static void setArgument(DFGByteCodeParser *p, DFGNodeType op, DFGVariableAccessData *variable)
{
    DFGNode *node = DFGByteCodeParser_addToGraph(p, op, PTR(variable), 0, NONE, NONE, NONE);
    p->currentBlock->variablesAtTail[DFGOperandCounts_operandIndex(p->graph->operands, variable->operand)] = node;
}

static void loadVarargs(DFGByteCodeParser *p, const VarargsLoad *v, CodeBlock *callee)
{
    DFGGraph *g = p->graph;
    DFGByteCodeParser_emitFunctionChecks(p, v->callee, v->callTarget, v->thisArgument);
    VirtualRegister frame = registerOf(DFGByteCodeParser_remapRegister(p->inlineStackTop, v->registerOffset)), first = frame + CallFrame_headerSizeInRegisters;
    DFGByteCodeParser_ensureLocals(p, localOf(frame));
    DFGLoadVarargsData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGLoadVarargsData){ .start = first + 1, .count = frame + CallFrameSlot_argumentCountIncludingThis, .machineStart = InvalidVirtualRegister, .machineCount = InvalidVirtualRegister, .offset = v->argumentsOffset,
        .mandatoryMinimum = v->mandatoryMinimum, .limit = v->maxArgumentCountIncludingThis };
    emitLoadArguments(p, v, data);
    add1(p, DFG_Phantom, v->callTarget);
    DFGVariableAccessData *count = DFGGraph_addVariableAccessData(g, (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)localOf(data->count) });
    DFGVariableAccessData_predict(count, SpecInt32Only);
    count->isProfitableToUnbox = true;
    setArgument(p, DFG_SetArgumentDefinitely, count);
    DFGByteCodeParser_set(p, v->registerOffset + CallFrame_headerSizeInRegisters, DFGByteCodeParser_get(p, v->thisArgument), ImmediateNakedSet);
    for (uint32_t argument = 1; argument < v->maxArgumentCountIncludingThis; argument++) {
        DFGVariableAccessData *variable = DFGGraph_addVariableAccessData(g, (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)localOf(first + (int32_t)argument) });
        variable->shouldNeverUnbox = true;
        if (argument < callee->numParameters && callee->argumentValueProfiles)
            DFGVariableAccessData_predict(variable, ArgumentValueProfile_computeUpdatedPrediction(&callee->argumentValueProfiles[argument]));
        setArgument(p, argument - 1 >= v->mandatoryMinimum ? DFG_SetArgumentMaybe : DFG_SetArgumentDefinitely, variable);
    }
}

static bool hasVarargsOverflowExit(DFGByteCodeParser *p)
{
    BytecodeIndex index = p->currentIndex;
    bool answer = false;
    for (uint32_t checkpoint = 0; checkpoint < 1u << numberOfCheckpointBits; checkpoint++) {
        p->currentIndex = BytecodeIndex_make(BytecodeIndex_offset(index), checkpoint);
        answer |= DFGByteCodeParser_hasExitSite(p, ExitKind_VarargsOverflow);
    }
    p->currentIndex = index;
    return answer;
}

/// Only a body is merged, no function in C: LoadVarargs has effects, so no check behind it could leave, and nobody has seen the kinds of the arguments of a function in C.
static bool handleVarargsInlining(DFGByteCodeParser *p, VirtualRegister result, const CallLinkStatus *status, VirtualRegister firstFree, InlineCallFrameKind kind, VarargsLoad *v)
{
    if (status->maxArgumentCountIncludingThisForVarargs > Options.maximumVarargsForInlining || hasVarargsOverflowExit(p) || status->couldTakeSlowPath || status->variantCount != 1)
        return false;
    v->callee = status->variants[0];
    const FunctionExecutable *executable = CallVariant_functionExecutable(v->callee);
    v->mandatoryMinimum = executable ? executable->unlinkedExecutable->parameterCount : 0;
    v->maxArgumentCountIncludingThis = larger(status->maxArgumentCountIncludingThisForVarargs, v->mandatoryMinimum + 1);
    DFGInliningCost price = DFGByteCodeParser_inliningCost(p, v->callee, v->maxArgumentCountIncludingThis, kind);
    if (!price.isAlways && (price.cost > getInliningBalance(p, status, specializationKindFor(kind)) || !DFGByteCodeParser_planPermitsInlining(p)))
        return false;
    v->registerOffset = -(int32_t)aligned((uint32_t)-firstFree + v->maxArgumentCountIncludingThis + CallFrame_headerSizeInRegisters);
    DFGOperand place;
    inlineBody(p, v->callTarget, machineOperandOf(p, result, &place), v->callee, v->registerOffset, v->maxArgumentCountIncludingThis, kind, NULL, NULL, v);
    return true;
}

/// Operands of the five: result, callee, `this`, the list, the first free register, how many of the list to leave out.
DFGTerminality DFGByteCodeParser_handleVarargsCall(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, CallMode mode)
{
    const int32_t *o = i->operands;
    SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
    VarargsLoad v = { .callTarget = DFGByteCodeParser_get(p, o[1]), .thisArgument = o[2], .arguments = o[3], .argumentsOffset = (uint32_t)o[5] };
    CallLinkStatus status = DFGByteCodeParser_callLinkStatus(p);
    refineStatically(p, &status, v.callTarget);
    if (CallLinkStatus_canOptimize(&status)) {
        filterCallLinkStatus(p, &status, v.callTarget);
        if (handleVarargsInlining(p, o[0], &status, o[4], varargsKindFor(mode), &v))
            return DFG_NonTerminal;
    }
    DFGCallVarargsData *data = Arena_allocate(p->graph->arena, sizeof *data);
    data->firstVarArgOffset = o[5];
    DFGNode *thisChild = DFGByteCodeParser_get(p, o[2]), *argumentsChild = DFGByteCodeParser_get(p, o[3]);
    bool isTerminal = op == DFG_TailCallVarargs && allInlineFramesAreTailCalls(p);
    if (op == DFG_TailCallVarargs && !isTerminal)
        op = DFG_TailCallVarargsInlinedCaller;
    DFGNode *call = DFGByteCodeParser_addToGraph(p, op, PTR(data), isTerminal ? SpecNone : prediction, U(v.callTarget), U(thisChild), U(argumentsChild));
    if (isTerminal)
        return DFG_Terminal;
    setIfWanted(p, o[0], call);
    return DFG_NonTerminal;
}

/// Operands: result, callee, `this`, the first free register, the first of the arguments, the number of the arguments, which of them are lists.
static void handleCallVarargsWithSpread(DFGByteCodeParser *p, const JSInstruction *i)
{
    const int32_t *o = i->operands;
    SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
    const BitVector *spread = &p->inlineStackTop->profiledBlock->unlinkedCode->bitVectors[o[6]];
    VarargsLoad v = { .callTarget = DFGByteCodeParser_get(p, o[1]), .thisArgument = o[2], .firstOperand = o[4], .operandCount = (uint32_t)o[5], .spread = spread };
    DFGNode *thisNode = DFGByteCodeParser_get(p, o[2]);
    CallLinkStatus status = DFGByteCodeParser_callLinkStatus(p);
    refineStatically(p, &status, v.callTarget);
    if (CallLinkStatus_canOptimize(&status)) {
        filterCallLinkStatus(p, &status, v.callTarget);
        if (handleVarargsInlining(p, o[0], &status, o[3], InlineCallFrame_CallVarargs, &v))
            return;
    }
    uint32_t first = p->graph->varArgChildren.size;
    DFGByteCodeParser_addVarArgChild(p, U(v.callTarget));
    DFGByteCodeParser_addVarArgChild(p, U(thisNode));
    addSpreadOperands(p, v.firstOperand, v.operandCount);
    DFGCallVarargsData *data = Arena_allocate(p->graph->arena, sizeof *data);
    data->bitVector = copyBitVector(p->graph, spread);
    setIfWanted(p, o[0], DFGByteCodeParser_addToGraphVarArg(p, DFG_CallVarargsWithSpread, PTR(data), prediction, first));
}

/// `super(...)`: the class above has mostly been the same one, and the link knows no more than that.
static void checkCachedCallee(DFGByteCodeParser *p, const JSInstruction *i, DFGNode *callee)
{
    JSCell *constant = cellConstant(callee);
    if (constant && constant->type == JSFunctionType)
        return;
    JSCell *cached = __atomic_load_n(&((OpSuperConstruct_Metadata *)DFGByteCodeParser_metadata(p, i))->cachedCallee, __ATOMIC_ACQUIRE);
    if (cached && cached != JSCell_seenMultipleCalleeObjects && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue))
        DFGByteCodeParser_addCheckIsConstant(p, CELL(cached), callee);
}

/// Operands of a plain call: result, callee, number of the arguments, place of the new frame. call_ignore_result has no result.
bool DFGByteCodeParser_parseCallInstruction(DFGByteCodeParser *p, const JSInstruction *i, bool *blockIsFinished)
{
    const int32_t *o = i->operands;
    BytecodeIndex next = BytecodeIndex_make(BytecodeIndex_offset(p->currentIndex) + i->size, 0);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wswitch"
    switch (i->opcodeID) {
    case op_call:
        DFGByteCodeParser_handleCallInstruction(p, o[0], DFG_Call, CallMode_Regular, next, o[1], (uint32_t)o[2], -o[3]);
        return true;
    case op_call_ignore_result:
        DFGByteCodeParser_handleCallInstruction(p, InvalidVirtualRegister, DFG_Call, CallMode_Regular, next, o[0], (uint32_t)o[1], -o[2]);
        return true;
    case op_tail_call:
        DFGByteCodeParser_flushForReturn(p);
        *blockIsFinished = DFGByteCodeParser_handleCallInstruction(p, o[0], DFG_TailCall, CallMode_Tail, next, o[1], (uint32_t)o[2], -o[3]) == DFG_Terminal;
        return true;
    case op_super_construct:
        checkCachedCallee(p, i, DFGByteCodeParser_get(p, argumentIncludingThis(0, -o[3])));
        DFGByteCodeParser_handleCallInstruction(p, o[0], DFG_Construct, CallMode_Construct, next, o[1], (uint32_t)o[2], -o[3]);
        return true;
    case op_construct:
        DFGByteCodeParser_handleCallInstruction(p, o[0], DFG_Construct, CallMode_Construct, next, o[1], (uint32_t)o[2], -o[3]);
        return true;
    case op_call_varargs:
        DFGByteCodeParser_handleVarargsCall(p, i, DFG_CallVarargs, CallMode_Regular);
        return true;
    case op_call_varargs_with_spread:
        handleCallVarargsWithSpread(p, i);
        return true;
    case op_tail_call_varargs:
        DFGByteCodeParser_flushForReturn(p);
        *blockIsFinished = DFGByteCodeParser_handleVarargsCall(p, i, DFG_TailCallVarargs, CallMode_Tail) == DFG_Terminal;
        return true;
    case op_super_construct_varargs:
        checkCachedCallee(p, i, DFGByteCodeParser_get(p, o[2]));
        DFGByteCodeParser_handleVarargsCall(p, i, DFG_ConstructVarargs, CallMode_Construct);
        return true;
    case op_construct_varargs:
        DFGByteCodeParser_handleVarargsCall(p, i, DFG_ConstructVarargs, CallMode_Construct);
        return true;
    case op_call_direct_eval: {
        DFGNode *callee = DFGByteCodeParser_get(p, o[1]);
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGNode *thisNode = DFGByteCodeParser_get(p, o[4]), *scope = DFGByteCodeParser_get(p, o[5]);
        setIfWanted(p, o[0], callNode(p, DFG_CallDirectEval, (uint32_t)o[6], callee, (uint32_t)o[2], -o[3], prediction, thisNode, scope));
        return true;
    }
    }
#pragma clang diagnostic pop
    return false;
}
