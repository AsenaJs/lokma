/// The functions in C behind the frame of the interpreter, after llint/LLIntSlowPaths.cpp (two-clause BSD). Those of the other instructions lie in LLIntSlowPaths1.c to 6.c, the exits at a checkpoint
/// in CheckpointOSRExit.c.
#include "LLIntSlowPaths.h"
#include "speculation.h"

#define SLOW_PATH(name) JIT_OPERATION_ATTRIBUTES UGPRPair name(CallFrame *callFrame, const uint8_t *pc)
#define BEGIN_NO_SET_PC() \
    CodeBlock *codeBlock = callFrame->codeBlock; \
    VM *vm = codeBlock->vm; \
    VM_fields(vm)->topCallFrame = callFrame
#define BEGIN() \
    BEGIN_NO_SET_PC(); \
    callFrame->callSiteIndex = (uint32_t)(pc - codeBlock->instructionsRawPointer)
static inline UGPRPair encodeResult(const void *first, const void *second) { return (UGPRPair){ (uintptr_t)first, (uintptr_t)second }; }
static inline UGPRPair end(VM *vm, const uint8_t *pc) { return (UGPRPair){ (uintptr_t)pc, VM_fields(vm)->exception ? LLInt_exceptionSignal : 0 }; }

static bool shouldJIT(CodeBlock *codeBlock)
{
    (void)codeBlock;
    return Options.useBaselineJIT;
}

static bool installSharedBaselineCode(CodeBlock *codeBlock)
{
    BaselineJITCode *baseline = codeBlock->unlinkedCode->unlinkedBaselineCode;
    if (!baseline)
        return false;
    CodeBlock_setupWithUnlinkedBaselineCode(codeBlock, baseline);
    ScriptExecutable_installCode(codeBlock);
    CodeBlock_jitNextInvocation(codeBlock);
    return true;
}

static bool compileAndSetHeuristics(VM *vm, CodeBlock *codeBlock, bool countedAtLoop)
{
    if (CodeBlock_jitType(codeBlock) != JITType_BaselineJIT && installSharedBaselineCode(codeBlock))
        return true;
    if (!CodeBlock_checkIfJITThresholdReached(codeBlock))
        return false;
    JITCompilationKey key = { &codeBlock->unlinkedCode->cell, JITCompilationMode_Baseline };
    if (!countedAtLoop && CodeBlock_bytecodeCost(codeBlock) >= Options.minimumBytecodeCostToScaleBaselineThresholdForCalls) {
        const ExecutionCounter *counter = &codeBlock->unlinkedCode->llintExecuteCounter;
        double threshold = UnlinkedCodeBlock_thresholdForJIT(codeBlock->unlinkedCode, Options.thresholdForJITAfterWarmUp) * CodeBlock_optimizationThresholdScalingFactor(codeBlock);
        if (JITWorklist_compilationState(vm, key) == JITWorklist_NotKnown && (double)counter->totalCount + counter->counter < threshold)
            return false;
    }
    CodeBlock_jitSoon(codeBlock);
    JITWorklistState state = JITWorklist_completeAllReadyPlansForVM(vm, key);
    if (CodeBlock_jitType(codeBlock) == JITType_BaselineJIT) {
        CodeBlock_jitNextInvocation(codeBlock);
        return true;
    }
    switch (state) {
    case JITWorklist_NotKnown:
        JITWorklist_enqueue(BaselineJITPlan_new(codeBlock));
        return CodeBlock_jitType(codeBlock) == JITType_BaselineJIT;
    case JITWorklist_Compiled:
        return installSharedBaselineCode(codeBlock);
    case JITWorklist_Compiling:
        return false;
    }
    __builtin_trap();
}

bool LLInt_jitCompileAndSetHeuristics(VM *vm, CodeBlock *codeBlock, bool countedAtLoop)
{
    Heap_incrementDeferralDepth(vm);
    bool result = compileAndSetHeuristics(vm, codeBlock, countedAtLoop);
    Heap_decrementDeferralDepth(vm);
    return result;
}

static UGPRPair entryOSR(CodeBlock *codeBlock, bool mustCheckArity)
{
    if (!shouldJIT(codeBlock)) {
        CodeBlock_dontJITAnytimeSoon(codeBlock);
        return encodeResult(NULL, NULL);
    }
    if (!LLInt_jitCompileAndSetHeuristics(codeBlock->vm, codeBlock, false))
        return encodeResult(NULL, NULL);
    const JITEntryPoints *entry = &codeBlock->jitCode->entry;
    return encodeResult(mustCheckArity ? entry->addressForCallWithArityCheck : entry->addressForCall, NULL);
}
static CodeBlock *codeBlockOfCallee(const CallFrame *callFrame, CodeSpecializationKind kind)
{
    return FunctionExecutable_codeBlockFor((const FunctionExecutable *)(const void *)JSFunction_executable((const JSFunction *)(uintptr_t)callFrame->callee), kind);
}
SLOW_PATH(llint_entry_osr) { (void)pc; return entryOSR(callFrame->codeBlock, false); }
SLOW_PATH(llint_entry_osr_function_for_call) { (void)pc; return entryOSR(codeBlockOfCallee(callFrame, CodeForCall), false); }
SLOW_PATH(llint_entry_osr_function_for_construct) { (void)pc; return entryOSR(codeBlockOfCallee(callFrame, CodeForConstruct), false); }
SLOW_PATH(llint_entry_osr_function_for_call_arityCheck) { (void)pc; return entryOSR(codeBlockOfCallee(callFrame, CodeForCall), true); }
SLOW_PATH(llint_entry_osr_function_for_construct_arityCheck) { (void)pc; return entryOSR(codeBlockOfCallee(callFrame, CodeForConstruct), true); }

SLOW_PATH(llint_loop_osr)
{
    BEGIN_NO_SET_PC();
    if (!shouldJIT(codeBlock)) {
        CodeBlock_dontJITAnytimeSoon(codeBlock);
        return encodeResult(NULL, NULL);
    }
    if (!LLInt_jitCompileAndSetHeuristics(vm, codeBlock, true))
        return encodeResult(NULL, NULL);
    if (CodeBlock_jitType(codeBlock) != JITType_BaselineJIT)
        __builtin_trap();
    const BaselineJITCode *code = (const BaselineJITCode *)(const void *)codeBlock->jitCode;
    const void *target = JITCodeMap_find(&code->jitCodeMap, code->base.code->start, BytecodeIndex_make((uint32_t)(pc - codeBlock->instructionsRawPointer), 0));
    if (!target)
        __builtin_trap();
    return encodeResult(target, CallFrame_r(callFrame, stackPointerOffsetFor(codeBlock->unlinkedCode)));
}

SLOW_PATH(llint_replace)
{
    BEGIN_NO_SET_PC();
    if (shouldJIT(codeBlock))
        LLInt_jitCompileAndSetHeuristics(vm, codeBlock, false);
    else
        CodeBlock_dontJITAnytimeSoon(codeBlock);
    return encodeResult(pc, NULL);
}

UGPRPair llint_check_stack_and_vm_traps(CallFrame *callFrame, const uint8_t *pc, void *newTopOfStack)
{
    BEGIN();
    VMFields *fields = VM_fields(vm);
    if (atomic_load_explicit(&fields->trapBits, memory_order_relaxed) & VMTraps_AsyncEvents) {
        VMTraps_handleTraps(codeBlock->globalObject, callFrame);
        if (fields->exception) {
            CallFrame_convertToZombieFrame(callFrame, vm, codeBlock);
            return encodeResult(pc, callFrame);
        }
    }
    if ((uintptr_t)newTopOfStack >= (uintptr_t)fields->softStackLimit)
        return encodeResult(pc, NULL);
    CallFrame_convertToZombieFrame(callFrame, vm, codeBlock);
    throwStackOverflowError(codeBlock->globalObject);
    return encodeResult(pc, callFrame);
}

/// The word that `enter` stores is a cell, so the barrier on the CodeBlock comes first.
SLOW_PATH(llint_slow_path_enter)
{
    BEGIN();
    Heap_writeBarrierSlowPath(vm, &codeBlock->cell);
    CallFrame_r(callFrame, codeBlock->unlinkedCode->scopeRegister)[0] = (EncodedJSValue)(uintptr_t)((const JSCallee *)(uintptr_t)callFrame->callee)->scopeChain;
    return end(vm, pc);
}

SLOW_PATH(llint_slow_path_handle_traps)
{
    BEGIN_NO_SET_PC();
    VMTraps_handleTraps(codeBlock->globalObject, callFrame);
    return end(vm, pc);
}

/// The frame may be that of a function in C: then its callee says which runtime it is.
SLOW_PATH(llint_slow_path_handle_exception)
{
    VM *vm = callFrame->codeBlock ? callFrame->codeBlock->vm : MarkedBlock_blockFor((const void *)(uintptr_t)callFrame->callee)->vm;
    VM_fields(vm)->topCallFrame = callFrame;
    genericUnwind(vm, callFrame);
    return encodeResult(pc, NULL);
}

/// The exception, or 0 if it ends the script and may not be caught. It stays in VM.exception then, so the second word is no signal here.
SLOW_PATH(llint_slow_path_retrieve_and_clear_exception_if_catchable)
{
    BEGIN();
    JSCell *exception = VM_fields(vm)->exception;
    if (!exception)
        __builtin_trap();
    if (!VM_tryClearException(vm))
        return encodeResult(pc, NULL);
    return encodeResult(pc, exception);
}

SLOW_PATH(llint_slow_path_profile_catch)
{
    BEGIN();
    CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(codeBlock, BytecodeIndex_make(callFrame->callSiteIndex, 0));
    uint32_t width = *pc == op_wide16 ? 2 : *pc == op_wide32 ? 4 : 1;
    const OpCatch_Metadata *metadata = LLInt_metadata(codeBlock->metadata, op_catch, LLInt_getu(pc, 0, width, op_catch_length - 1), sizeof(OpCatch_Metadata), _Alignof(OpCatch_Metadata));
    struct ValueProfileAndVirtualRegisterBuffer *buffer = atomic_load_explicit(&metadata->buffer, memory_order_acquire);
    if (buffer) {
        for (uint32_t i = 0; i < buffer->size; i++) {
            const JSValue value = *CallFrame_r(callFrame, buffer->data[i].operand);
            if (value == ValueEmpty)
                buffer->data[i].profile.prediction |= SpecEmpty;
            else
                buffer->data[i].profile.buckets[0] = value;
        }
    }
    return end(vm, pc);
}

SLOW_PATH(llint_slow_path_out_of_line_jump_target)
{
    const CodeBlock *codeBlock = callFrame->codeBlock;
    uint32_t offset = (uint32_t)(pc - codeBlock->instructionsRawPointer);
    JSInstruction instruction = JSInstructionStream_at(codeBlock->instructionsRawPointer, offset);
    return encodeResult(pc + UnlinkedCodeBlock_jumpOffset(codeBlock->unlinkedCode, offset, &instruction), NULL);
}

static uint32_t numberOfExtraSlots(uint32_t argumentCountIncludingThis) { return (argumentCountIncludingThis + CallFrame_headerSizeInRegisters) & 1; }
UGPRPair llint_slow_path_arityCheck(CallFrame *callFrame, const uint8_t *pc)
{
    BEGIN();
    uint32_t parameters = codeBlock->numParameters, slotsToAdd = parameters + numberOfExtraSlots(parameters) - callFrame->argumentCountIncludingThis;
    uintptr_t newStackPointer = (uintptr_t)callFrame - ((slotsToAdd + 1) & ~1u) * sizeof(EncodedJSValue) - codeBlock->numCalleeLocals * sizeof(EncodedJSValue);
    if (newStackPointer >= (uintptr_t)VM_fields(vm)->softStackLimit)
        return (UGPRPair){ 0, slotsToAdd };
    CallFrame_convertToZombieFrame(callFrame, vm, codeBlock);
    VM_fields(vm)->topCallFrame = callFrame;
    throwStackOverflowError(codeBlock->globalObject);
    return (UGPRPair){ 1, (uintptr_t)callFrame };
}

void llint_throw_stack_overflow_error(VM *vm, const ProtoCallFrame *protoCallFrame)
{
    const CallFrame *top = VM_fields(vm)->topCallFrame;
    EncodedJSValue callee = top ? top->callee : protoCallFrame->callee;
    throwStackOverflowError(JSCell_structure((const JSCell *)(uintptr_t)callee)->realm);
}

/// CallLinkInfo::ownerForSlowPath: a link in a handler that several places share has no owner of its own.
static VM *beginLink(CallFrame *calleeFrame, const CallLinkInfo *info)
{
    const JSCell *owner = info->owner ? info->owner : &calleeFrame->callerFrame->codeBlock->cell;
    VM *vm = MarkedBlock_blockFor(owner)->vm;
    VM_fields(vm)->topCallFrame = calleeFrame;
    calleeFrame->codeBlock = NULL;
    return vm;
}
static UGPRPair endLink(VM *vm, const void *target) { return encodeResult(target, VM_fields(vm)->exception ? vm : NULL); }

UGPRPair llint_default_call(CallFrame *calleeFrame, CallLinkInfo *info)
{
    VM *vm = beginLink(calleeFrame, info);
    return endLink(vm, linkFor(calleeFrame, info));
}

UGPRPair llint_virtual_call(CallFrame *calleeFrame, CallLinkInfo *info)
{
    VM *vm = beginLink(calleeFrame, info);
    return endLink(vm, virtualForWithFunction(calleeFrame, info));
}

/// Whoever is no JSFunction may have run a script in virtualForWithFunction, and the link may be gone: nothing is linked then.
UGPRPair llint_polymorphic_call(CallFrame *calleeFrame, CallLinkInfo *info)
{
    VM *vm = beginLink(calleeFrame, info);
    JSCell *callee = calleeFrame->callee & NotCellMask ? NULL : (JSCell *)(uintptr_t)calleeFrame->callee;
    bool isFunction = callee && callee->type == JSFunctionType;
    const void *target = virtualForWithFunction(calleeFrame, info);
    if (isFunction && !VM_fields(vm)->exception)
        linkPolymorphicCall(calleeFrame, info, (CallVariant){ callee });
    return endLink(vm, target);
}
