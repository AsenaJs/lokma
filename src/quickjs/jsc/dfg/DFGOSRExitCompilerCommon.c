/// What every exit of DFG and FTL does behind the values: counts, makes the frames of the merged functions, jumps into Baseline or the interpreter. After dfg/DFGOSRExitCompilerCommon.cpp,
/// DFGOSRExitBase.cpp, bytecode/ExitKind.cpp and operationTriggerReoptimizationNow, operationMaterializeOSRExitSideState of JavaScriptCore (two-clause BSD).
#include "DFGOSRExitCompilerCommon.h"
#include "baseline.h"
#include "dfg_codegen.h"
#include "executable.h"
#include "ftl.h"
#include "operations.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define I(value) TrustedImm(value)
#define P(pointer) TrustedImm((int64_t)(uintptr_t)(pointer))
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define IMM(v) ((EmitArg){ .kind = Arg_BigImm, .value = (v) })
#define POINTER(p) IMM((int64_t)(uintptr_t)(p))
#define RELEASE_ASSERT(x) ((x) ? (void)0 : abort())
#define COUNT(a) (uint32_t)(sizeof(a) / sizeof *(a))
#define CALL(jit, vm, operation, ...) \
    do { \
        const EmitArg arguments_[] = { __VA_ARGS__ }; \
        setupArguments(jit, COUNT(arguments_), arguments_); \
        prepareCallOperation(jit, vm); \
        MacroAssembler_callOperation(jit, (const void *)(uintptr_t)operation); \
    } while (0)

bool exitKindMayJettison(ExitKind kind) { return kind != ExitKind_ExceptionCheck && kind != ExitKind_GenericUnwind; }
const char *exitKindToString(ExitKind kind)
{
    switch (kind) {
#define NAME(kind) case ExitKind_##kind: return #kind;
        NAME(Unset) NAME(BadType) NAME(BadConstantValue) NAME(BadIdent) NAME(BadExecutable) NAME(BadRealm) NAME(BadCache) NAME(BadConstantCache) NAME(BadIndexingType) NAME(BadTypeInfoFlags)
        NAME(BadStringType) NAME(Overflow) NAME(NegativeZero) NAME(NegativeIndex) NAME(Int52Overflow) NAME(StoreToHole) NAME(LoadFromHole) NAME(OutOfBounds) NAME(InadequateCoverage)
        NAME(ArgumentsEscaped) NAME(ExoticObjectMode) NAME(VarargsOverflow) NAME(TDZFailure) NAME(HoistingFailed) NAME(Uncountable) NAME(SparseIndex) NAME(UncountableInvalidation) NAME(WatchdogTimerFired)
        NAME(DebuggerEvent) NAME(ExceptionCheck) NAME(WillThrowOutOfMemoryError) NAME(GenericUnwind) NAME(UnexpectedResizableArrayBufferView)
#undef NAME
    }
    abort();
}

void OSRExitBase_considerAddingAsFrequentExitSite(const OSRExitBase *exit, CodeBlock *profiledCodeBlock, ExitingJITType jitType)
{
    if (!exitKindMayJettison((ExitKind)exit->kind))
        return;
    CodeBlock *source = baselineCodeBlockForOriginAndBaselineCodeBlock(exit->codeOriginForExitProfile, profiledCodeBlock);
    if (!source)
        return;
    FrequentExitSite site = { .bytecodeIndex = exit->codeOriginForExitProfile.bytecodeIndex, .kind = exit->kind, .jitType = (uint8_t)jitType,
        .inlineKind = exit->codeOriginForExitProfile.inlineCallFrame ? ExitFromInlined : ExitFromNotInlined };
    if (exit->wasHoisted)
        site.bytecodeIndex = 0, site.kind = ExitKind_HoistingFailed;
    UnlinkedCodeBlock_addExitSite(source->unlinkedCode, site);
}

void prepareCodeOriginForOSRExit(CallFrame *frame, CodeOrigin origin)
{
    (void)frame;
    for (; origin.inlineCallFrame; origin = origin.inlineCallFrame->directCaller)
        assert(JITCode_isBaselineCode(CodeBlock_jitType(origin.inlineCallFrame->baselineCodeBlock)));
}

JIT_OPERATION_ATTRIBUTES void operationTriggerReoptimizationNow(CodeBlock *codeBlock, CodeBlock *optimizedCodeBlock, InlineCallFrame *exitInlineCallFrame)
{
    VM *vm = codeBlock->vm;
    Heap_incrementDeferralDepth(vm);
    assert(JITCode_isBaselineCode(CodeBlock_jitType(codeBlock)));
    CodeBlock *replacement = CodeBlock_replacement(codeBlock);
    if (replacement && replacement != codeBlock) {
        assert(CodeBlock_hasOptimizedReplacement(codeBlock) && JITCode_isOptimizingJIT(CodeBlock_jitType(optimizedCodeBlock)));
        bool didTryToEnterIntoInlinedLoops = false;
        for (const InlineCallFrame *f = exitInlineCallFrame; f && !didTryToEnterIntoInlinedLoops; f = f->directCaller.inlineCallFrame)
            didTryToEnterIntoInlinedLoops = f->baselineCodeBlock->ownerExecutable->didTryToEnterInLoop;
        bool didExitABunch = CodeBlock_shouldReoptimizeNow(optimizedCodeBlock);
        bool didGetStuckInLoop = (CodeBlock_checkIfOptimizationThresholdReached(codeBlock) || didTryToEnterIntoInlinedLoops) && CodeBlock_shouldReoptimizeFromLoopNow(optimizedCodeBlock);
        if (didExitABunch || didGetStuckInLoop)
            CodeBlock_jettison(optimizedCodeBlock, JettisonDueToOSRExit, CountReoptimization, NULL);
        else
            CodeBlock_optimizeAfterLongWarmUp(codeBlock);
    }
    Heap_decrementDeferralDepth(vm);
}

#if defined(__x86_64__) || defined(_M_X64)
enum { pushToSaveByteOffset = 8 };
#define pushToSave_r push_r
#define popToRestore_r pop_r
#else
enum { pushToSaveByteOffset = 16 };
#endif

static CallFrame *frameOf(CallFrame *machineFrame, const InlineCallFrame *f) { return (CallFrame *)(void *)CallFrame_r(machineFrame, f->stackOffset); }

/// The outermost frame is pushed first, so that the innermost is the first to be popped.
JIT_OPERATION_ATTRIBUTES void operationMaterializeOSRExitSideState(VM *vm, InlineCallFrame *exitInlineCallFrame, uint32_t exitBytecodeIndexBits, EncodedJSValue *tmpScratch)
{
    CallFrame *machineFrame = (CallFrame *)__builtin_frame_address(1);
    CodeOrigin exitOrigin = { exitInlineCallFrame, exitBytecodeIndexBits };
    uint32_t depth = 1;
    for (const CodeOrigin *o = &exitOrigin; o && o->inlineCallFrame; o = InlineCallFrame_getCallerSkippingTailCalls(o->inlineCallFrame, NULL))
        depth++;
    CheckpointOSRExitSideState states[depth];
    uint32_t count = 0;
    for (const CodeOrigin *o = &exitOrigin; o; o = o->inlineCallFrame ? InlineCallFrame_getCallerSkippingTailCalls(o->inlineCallFrame, NULL) : NULL) {
        if (!BytecodeIndex_checkpoint(o->bytecodeIndex))
            continue;
        CheckpointOSRExitSideState *state = &states[count++];
        state->associatedCallFrame = o->inlineCallFrame ? frameOf(machineFrame, o->inlineCallFrame) : machineFrame;
        state->bytecodeIndex = o->bytecodeIndex;
        const EncodedJSValue *tmps = tmpScratch + (o->inlineCallFrame ? o->inlineCallFrame->tmpOffset : 0);
        for (uint32_t i = 0; i < maxNumCheckpointTmps; i++)
            state->tmps[i] = tmps[i];
    }
    while (count)
        VM_pushCheckpointOSRSideState(vm, &states[--count]);
}
void emitMaterializeOSRExitSideState(MacroAssembler *jit, VM *vm, const OSRExitBase *exit, EncodedJSValue *tmpScratch)
{
    CALL(jit, vm, operationMaterializeOSRExitSideState, POINTER(vm), POINTER(exit->codeOrigin.inlineCallFrame), IMM(exit->codeOrigin.bytecodeIndex), POINTER(tmpScratch));
}

void handleExitCounts(MacroAssembler *jit, VM *vm, CodeBlock *codeBlock, const OSRExitBase *exit)
{
    if (!exitKindMayJettison((ExitKind)exit->kind))
        return;
    CodeBlock *baseline = CodeBlock_baselineAlternative(codeBlock);
    Address counter = { regT5, offsetof(BaselineJITData, executeCounter.counter) }, activeThresholdOfBaseline = { regT5, offsetof(BaselineJITData, executeCounter.activeThreshold) },
        totalCount = { regT5, offsetof(BaselineJITData, executeCounter.totalCount) };
    JumpList doneAdjusting = { 0 }, loopThreshold = { 0 };

    move_ir(jit, P(codeBlock), regT3);
    load32_mr(jit, (Address){ regT3, offsetof(CodeBlock, osrExitCounter) }, regT2);
    add32_ir(jit, I(1), regT2);
    store32_rm(jit, regT2, (Address){ regT3, offsetof(CodeBlock, osrExitCounter) });

    move_ir(jit, P(baseline), regT0);
    loadPtr_mr(jit, (Address){ regT0, offsetof(CodeBlock, jitData) }, regT5);
    Jump isLLIntCodeBlock = branchTest64_crr(jit, Zero, regT5, regT5);
    Jump reoptimizeNow = branch32_cmi(jit, GreaterThanOrEqual, counter, I(0));
    Jump_link(jit, isLLIntCodeBlock);

    for (const InlineCallFrame *f = exit->codeOrigin.inlineCallFrame; f; f = f->directCaller.inlineCallFrame) {
        move_ir(jit, P(&f->baselineCodeBlock->ownerExecutable->didTryToEnterInLoop), regT1);
        JumpList_append(jit, &loopThreshold, branchTest8_cmi(jit, NonZero, (Address){ regT1, 0 }, I(0xff)));
    }
    move_ir(jit, I(CodeBlock_exitCountThresholdForReoptimization(codeBlock)), regT1);
    if (loopThreshold.size) {
        Jump done = MacroAssembler_jump(jit);
        JumpList_link(jit, &loopThreshold);
        move_ir(jit, I(CodeBlock_exitCountThresholdForReoptimizationFromLoop(codeBlock)), regT1);
        Jump_link(jit, done);
    }
    Jump tooFewFails = branch32_crr(jit, BelowOrEqual, regT2, regT1);

    Jump_link(jit, reoptimizeNow);
    CALL(jit, vm, operationTriggerReoptimizationNow, REG(regT0), REG(regT3), POINTER(exit->codeOrigin.inlineCallFrame));
    JumpList_append(jit, &doneAdjusting, MacroAssembler_jump(jit));

    Jump_link(jit, tooFewFails);
    JumpList_append(jit, &doneAdjusting, branchTest64_crr(jit, Zero, regT5, regT5));

    JITType type = CodeBlock_jitType(codeBlock);
    assert(JITCode_isOptimizingJIT(type));
    int32_t activeThreshold = CodeBlock_adjustedCounterValue(baseline, Options.thresholdForOptimizeAfterLongWarmUp);
    int32_t targetValue = applyMemoryUsageHeuristicsAndConvertToInt(activeThreshold, baseline);
    int32_t clippedValue = ExecutionCounter_clippedThreshold(type == JITType_DFGJIT ? CountingForBaseline : CountingForUpperTiers, codeBlock, targetValue);
    if (type == JITType_DFGJIT)
        JumpList_append(jit, &doneAdjusting, branch32_cmi(jit, Equal, activeThresholdOfBaseline, I(activeThreshold)));
    float total = (float)clippedValue;
    int32_t totalBits;
    memcpy(&totalBits, &total, sizeof totalBits);
    store32_im(jit, I(-clippedValue), counter);
    store32_im(jit, I(activeThreshold), activeThresholdOfBaseline);
    store32_im(jit, I(totalBits), totalCount);
    JumpList_link(jit, &doneAdjusting);
}

static bool goesToLLInt(const CodeBlock *code) { return Options.forceOSRExitToLLInt || CodeBlock_jitType(code) == JITType_InterpreterThunk; }

const void *callerReturnPC(CodeBlock *caller, BytecodeIndex callBytecodeIndex, InlineCallFrameKind trueCallerCallKind, bool *callerIsLLInt)
{
    *callerIsLLInt = goesToLLInt(caller);
    if (BytecodeIndex_checkpoint(callBytecodeIndex))
        return LLInt_thunk(LLIntThunk_checkpointOSRExitFromInlinedCallTrampoline);
    if (trueCallerCallKind == InlineCallFrame_ArraySortComparatorCall)
        return LLInt_thunk(LLIntThunk_arraySortComparatorReturnTrampoline);

    JSInstruction call = JSInstructionStream_at(caller->instructionsRawPointer, BytecodeIndex_offset(callBytecodeIndex));
    OpcodeID op = (OpcodeID)call.opcodeID;
    const BaselineJITCode *code = (const BaselineJITCode *)(const void *)caller->jitCode;
    const void *target = NULL;
    bool fits = false;
    switch (trueCallerCallKind) {
    case InlineCallFrame_Call:
        fits = op == op_call || op == op_call_ignore_result || op == op_iterator_open || op == op_iterator_next || op == op_async_iterator_open || op == op_async_iterator_next;
        break;
    case InlineCallFrame_Construct:
        fits = op == op_construct || op == op_super_construct;
        break;
    case InlineCallFrame_CallVarargs:
        fits = op == op_call_varargs || op == op_call_varargs_with_spread;
        break;
    case InlineCallFrame_ConstructVarargs:
        fits = op == op_construct_varargs || op == op_super_construct_varargs;
        break;
    case InlineCallFrame_GetterCall:
    case InlineCallFrame_ProxyObjectLoadCall:
        fits = op == op_get_by_id || op == op_get_length || op == op_get_by_id_direct || op == op_get_by_val || op == op_enumerator_get_by_val || op == op_instanceof;
        break;
    case InlineCallFrame_SetterCall:
    case InlineCallFrame_ProxyObjectStoreCall:
        fits = op == op_put_by_id || op == op_put_by_val || op == op_put_by_val_direct || op == op_enumerator_put_by_val;
        break;
    case InlineCallFrame_ProxyObjectInCall:
        fits = op == op_in_by_id || op == op_in_by_val || op == op_enumerator_in_by_val;
        break;
    case InlineCallFrame_TailCall:
    case InlineCallFrame_TailCallVarargs:
    case InlineCallFrame_ArraySortComparatorCall:
        break;
    }
    if (*callerIsLLInt)
        target = fits ? LLInt_returnLocation(op, call.width) : NULL;
    else if (trueCallerCallKind == InlineCallFrame_Call || trueCallerCallKind == InlineCallFrame_Construct || trueCallerCallKind == InlineCallFrame_CallVarargs || trueCallerCallKind == InlineCallFrame_ConstructVarargs)
        target = BaselineJITCode_getCallLinkDoneLocationForBytecodeIndex(code, callBytecodeIndex);
    else if (fits)
        target = BaselineJITCode_getPropertyInlineCacheDoneLocationForBytecodeIndex(code, callBytecodeIndex);
    RELEASE_ASSERT(target);
    return target;
}

Address calleeSaveSlot(const InlineCallFrame *inlineCallFrame, GPRReg calleeSave)
{
    const RegisterAtOffset *entry = RegisterAtOffsetList_find(RegisterAtOffsetList_llintBaselineCalleeSaveRegisters(), calleeSave);
    RELEASE_ASSERT(entry);
    return addressForByteOffset(inlineCallFrame->stackOffset * (int32_t)sizeof(JSValue) + entry->offset);
}

/// `useExisting`: the registers of now, which are those of Baseline and the interpreter. Else what the outermost frame has saved of its caller, for a merged tail call that returns to that caller.
static void emitSaveOrCopyLLIntBaselineCalleeSavesFor(MacroAssembler *jit, const InlineCallFrame *inlineCallFrame, bool useExisting, GPRReg temp)
{
    const RegisterAtOffsetList *list = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters();
    for (uint32_t i = 0; i < list->count; i++) {
        const RegisterAtOffset *entry = &list->registers[i];
        if (RegisterSet_contains(RegisterSet_stackRegisters(), entry->reg))
            continue;
        Address slot = addressForByteOffset(inlineCallFrame->stackOffset * (int32_t)sizeof(JSValue) + entry->offset);
        if (useExisting) {
            store64_rm(jit, entry->reg, slot);
            continue;
        }
        load64_mr(jit, addressForByteOffset(entry->offset), temp);
        store64_rm(jit, temp, slot);
    }
}

void reifyInlinedCallFrames(MacroAssembler *jit, CodeBlock *codeBlock, const OSRExitBase *exit)
{
    CodeBlock *outermost = CodeBlock_baselineAlternative(codeBlock);
    assert(JITCode_isBaselineCode(CodeBlock_jitType(outermost)));
    storePtr_im(jit, P(outermost), addressFor(CallFrameSlot_codeBlock));

    const CodeOrigin *codeOrigin = &exit->codeOrigin;
    while (codeOrigin && codeOrigin->inlineCallFrame) {
        InlineCallFrame *f = codeOrigin->inlineCallFrame;
        const int32_t at = f->stackOffset * (int32_t)sizeof(JSValue);
#define SLOT(field) addressForByteOffset(at + (int32_t)offsetof(CallFrame, field))
        InlineCallFrameKind trueCallerCallKind = InlineCallFrame_Call;
        const CodeOrigin *trueCaller = InlineCallFrame_getCallerSkippingTailCalls(f, &trueCallerCallKind);
        GPRReg callerFrameGPR = callFrameRegister;
        CodeBlock *caller = NULL;
        bool callerIsLLInt = false;
        if (!trueCaller) {
            assert(InlineCallFrame_isTail(f));
            loadPtr_mr(jit, addressForByteOffset(offsetof(CallFrame, returnPC)), regT5);
            storePtr_rm(jit, regT5, SLOT(returnPC));
            loadPtr_mr(jit, addressForByteOffset(offsetof(CallFrame, callerFrame)), regT3);
            callerFrameGPR = regT3;
        } else {
            caller = baselineCodeBlockForOriginAndBaselineCodeBlock(*trueCaller, outermost);
            const void *returnPC = callerReturnPC(caller, trueCaller->bytecodeIndex, trueCallerCallKind, &callerIsLLInt);
            if (trueCaller->inlineCallFrame) {
                addPtr_irr(jit, I(trueCaller->inlineCallFrame->stackOffset * (int64_t)sizeof(JSValue)), callFrameRegister, regT3);
                callerFrameGPR = regT3;
            }
            storePtr_im(jit, P(returnPC), SLOT(returnPC));
        }
        storePtr_im(jit, P(f->baselineCodeBlock), SLOT(codeBlock));

        emitSaveOrCopyLLIntBaselineCalleeSavesFor(jit, f, trueCaller != NULL, regT2);
        if (trueCaller) {
            storePtr_im(jit, P(caller->metadata), calleeSaveSlot(f, metadataTableRegister));
            storePtr_im(jit, P(callerIsLLInt ? (const void *)caller->instructionsRawPointer : caller->jitData), calleeSaveSlot(f, jitDataRegister));
        }
        if (!InlineCallFrame_isVarargs(f))
            store32_im(jit, I(f->argumentCountIncludingThis), SLOT(argumentCountIncludingThis));
        storePtr_rm(jit, callerFrameGPR, SLOT(callerFrame));
        store32_im(jit, I(BytecodeIndex_offset(codeOrigin->bytecodeIndex)), SLOT(callSiteIndex));
        if (!f->isClosureCall)
            store64_im(jit, I((int64_t)f->calleeRecovery->source.constant), SLOT(callee));
#undef SLOT
        codeOrigin = trueCaller;
    }
    if (codeOrigin)
        store32_im(jit, I(BytecodeIndex_offset(codeOrigin->bytecodeIndex)), addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
}

static void osrWriteBarrier(MacroAssembler *jit, VM *vm, CodeBlock *owner)
{
    move_ir(jit, P(owner), argumentGPR1);
    Jump ownerIsRememberedOrInEden = barrierBranchWithoutFence(jit, argumentGPR1, false);
    CALL(jit, vm, operationOSRWriteBarrier, POINTER(vm), REG(argumentGPR1));
    Jump_link(jit, ownerIsRememberedOrInEden);
}
static const DFGCommonData *dfgCommonOf(const CodeBlock *codeBlock)
{
    return CodeBlock_jitType(codeBlock) == JITType_DFGJIT ? &((const DFGJITCode *)(const void *)codeBlock->jitCode)->common : ((const FTLJITCode *)(const void *)codeBlock->jitCode)->dfgCommon;
}

void adjustAndJumpToTarget(MacroAssembler *jit, VM *vm, CodeBlock *codeBlock, const OSRExitBase *exit)
{
    CodeBlock *outermost = CodeBlock_baselineAlternative(codeBlock);
    memoryFence(jit);
    osrWriteBarrier(jit, vm, outermost);
    const DFGCommonData *common = dfgCommonOf(codeBlock);
    for (uint32_t i = 0; i < common->inlineCallFrameCount; i++)
        osrWriteBarrier(jit, vm, common->inlineCallFrames[i]->baselineCodeBlock);

    if (exit->codeOrigin.inlineCallFrame)
        addPtr_ir(jit, I(exit->codeOrigin.inlineCallFrame->stackOffset * (int64_t)sizeof(JSValue)), callFrameRegister);

    CodeBlock *target = baselineCodeBlockForOriginAndBaselineCodeBlock(exit->codeOrigin, outermost);
    assert(JITCode_isBaselineCode(CodeBlock_jitType(target)));
    BytecodeIndex index = exit->codeOrigin.bytecodeIndex;
    uint32_t checkpoint = BytecodeIndex_checkpoint(index), offset = BytecodeIndex_offset(index);
    const void *destination = checkpoint ? LLInt_thunk(LLIntThunk_checkpointOSRExitTrampoline) : LLInt_thunk(LLIntThunk_normalOSRExitTrampoline);
    move_ir(jit, P(target->metadata), metadataTableRegister);
    if (goesToLLInt(target)) {
        if (OSRExitBase_isExceptionHandler(exit)) {
            move_ir(jit, P(target->instructionsRawPointer + offset), regT2);
            storePtr_ra(jit, regT2, (AbsoluteAddress){ &VM_fields(vm)->targetInterpreterPCForThrow });
        }
        move_ir(jit, P(target->instructionsRawPointer), jitDataRegister);
        move_ir(jit, I(offset), regT4);
    } else {
        move_ir(jit, P(target->jitData), jitDataRegister);
        if (!checkpoint) {
            const BaselineJITCode *code = (const BaselineJITCode *)(const void *)target->jitCode;
            destination = JITCodeMap_find(&code->jitCodeMap, (const uint8_t *)code->base.code->start, index);
            RELEASE_ASSERT(destination);
        }
    }
    if (OSRExitBase_isExceptionHandler(exit)) {
        copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(jit, vm, regT0);
        storePtr_ra(jit, callFrameRegister, (AbsoluteAddress){ &VM_fields(vm)->callFrameForCatch });
    }
    addPtr_irr(jit, I(stackPointerOffsetFor(target->unlinkedCode) * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
    move_ir(jit, P(destination), regT2);
    farJump_r(jit, regT2);
}

void adjustFrameAndStackInOSRExitCompilerThunk(MacroAssembler *jit, VM *vm, JITType jitType)
{
    assert(JITCode_isOptimizingJIT(jitType));
    const bool isFTLOSRExit = jitType == JITType_FTLJIT;
    RegisterSet preserved = { 0 };
    RegisterSet_add(&preserved, regT0);
    if (isFTLOSRExit)
        preserved = RegisterSet_merge(preserved, RegisterSet_macroClobberedGPRs());
    const int32_t returnAddress = (int32_t)(RegisterSet_numberOfSetRegisters(preserved) * sizeof(void *));
    EncodedJSValue *buffer = VM_scratchBufferForSize(vm, (size_t)returnAddress + sizeof(void *))->values;

    pushToSave_r(jit, regT1);
    move_ir(jit, P(buffer), regT1);
    int32_t offset = 0;
    for (Reg reg = 0; reg < firstFPRIndex; reg++) {
        if (!RegisterSet_contains(preserved, reg))
            continue;
        storePtr_rm(jit, reg, (Address){ regT1, offset });
        offset += (int32_t)sizeof(void *);
    }
    if (isFTLOSRExit) {
        loadPtr_mr(jit, (Address){ stackPointerRegister, pushToSaveByteOffset }, regT0);
        storePtr_rm(jit, regT0, (Address){ regT1, returnAddress });
    }
    popToRestore_r(jit, regT1);

    loadPtr_ar(jit, (AbsoluteAddress){ &VM_fields(vm)->callFrameForCatch }, regT0);
    Jump didNotHaveException = branchTest64_crr(jit, Zero, regT0, regT0);
    move_rr(jit, regT0, callFrameRegister);
    Jump_link(jit, didNotHaveException);
    loadPtr_mr(jit, addressFor(CallFrameSlot_codeBlock), regT0);
    loadPtr_mr(jit, (Address){ regT0, offsetof(CodeBlock, jitCode) }, regT0);
    load32_mr(jit, (Address){ regT0, isFTLOSRExit ? (int32_t)offsetof(FTLJITCode, frameRegisterCount) : (int32_t)offsetof(DFGJITCode, common.frameRegisterCount) }, regT0);
    neg32_r(jit, regT0);
    mul32_irr(jit, I(sizeof(JSValue)), regT0, regT0);
    signExtend32To64_rr(jit, regT0, regT0);
    add64_rr(jit, callFrameRegister, regT0);
    move_rr(jit, regT0, stackPointerRegister);

    if (isFTLOSRExit)
        sub64_ir(jit, I(pushToSaveByteOffset), stackPointerRegister);
    pushToSave_r(jit, regT1);
    move_ir(jit, P(buffer), regT1);
    if (isFTLOSRExit) {
        loadPtr_mr(jit, (Address){ regT1, returnAddress }, regT0);
        storePtr_rm(jit, regT0, (Address){ stackPointerRegister, pushToSaveByteOffset });
    }
    offset = 0;
    for (Reg reg = 0; reg < firstFPRIndex; reg++) {
        if (!RegisterSet_contains(preserved, reg))
            continue;
        loadPtr_mr(jit, (Address){ regT1, offset }, reg);
        offset += (int32_t)sizeof(void *);
    }
    popToRestore_r(jit, regT1);
}
