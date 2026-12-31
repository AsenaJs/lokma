/// WebKit JavaScriptCore 84806acd06f6 counterparts: llint/LLIntCLoop.cpp and LLIntCLoop.h (BSD-2-Clause).
#ifdef LOKMA_CLOOP
#define LLINT_CLOOP_HELPERS_ONLY
#include "LowLevelInterpreter.c"
#undef LLINT_FILE
#include "LowLevelInterpreter1.c"
#undef LLINT_FILE
#include "LowLevelInterpreter2.c"
#undef LLINT_FILE
#include "LowLevelInterpreter3.c"
#undef LLINT_FILE
#include "LowLevelInterpreter4.c"
#undef LLINT_FILE
#include "LowLevelInterpreter5.c"
#undef LLINT_FILE
#include "LowLevelInterpreter6.c"
#undef LLINT_FILE
#undef LLINT_CLOOP_HELPERS_ONLY

#include "executable.h"
#include "thunks.h"
#include "JSFunction.h"
#include "jsc/bytecode/CodeBlockWanted.h"
#include <string.h>

#define cloop_op_wide16_wide16 cloop_invalid_opcode
#define cloop_op_wide16_wide32 cloop_invalid_opcode
#define cloop_op_wide32_wide16 cloop_invalid_opcode
#define cloop_op_wide32_wide32 cloop_invalid_opcode
#define NARROW(name, operands, metadata, checkpoints, tmps) cloop_op_##name##_narrow,
#define WIDE16(name, operands, metadata, checkpoints, tmps) cloop_op_##name##_wide16,
#define WIDE32(name, operands, metadata, checkpoints, tmps) cloop_op_##name##_wide32,
#define REST [numOpcodeIDs ... 255] = cloop_invalid_opcode
const CLoopOpcode LLInt_opcodeMap[3][256] = {
    { FOR_EACH_BYTECODE_ID(NARROW) REST },
    { FOR_EACH_BYTECODE_ID(WIDE16) REST },
    { FOR_EACH_BYTECODE_ID(WIDE32) REST },
};
#undef cloop_op_wide16_wide16
#undef cloop_op_wide16_wide32
#undef cloop_op_wide32_wide16
#undef cloop_op_wide32_wide32
#undef NARROW
#undef WIDE16
#undef WIDE32
#undef REST

const void *LLInt_defaultCallThunk = (const void *)(uintptr_t)cloop_default_call_trampoline;

const void *LLInt_returnLocation(OpcodeID call, uint8_t width)
{
#define LOCATIONS(name) [op_##name] = { cloop_op_##name##_return_location_narrow, cloop_op_##name##_return_location_wide16, cloop_op_##name##_return_location_wide32 },
    static const CLoopOpcode locations[numOpcodeIDs][3] = { FOR_EACH_LLINT_CALL(LOCATIONS) FOR_EACH_LLINT_ACCESSOR(LOCATIONS) };
#undef LOCATIONS
    CLoopOpcode location = locations[call][width >> 1];
    if (!location)
        __builtin_trap();
    return CLoop_opcodePtr(location);
}

const void *LLInt_thunk(LLIntThunk which)
{
    switch (which) {
    case LLIntThunk_defaultCall: return CLoop_opcodePtr(cloop_default_call_trampoline);
    case LLIntThunk_virtualCall: return CLoop_opcodePtr(cloop_virtual_call_trampoline);
    case LLIntThunk_virtualConstruct: return CLoop_opcodePtr(cloop_virtual_construct_trampoline);
    case LLIntThunk_virtualTailCall: return CLoop_opcodePtr(cloop_virtual_tail_call_trampoline);
    case LLIntThunk_polymorphicCall: return CLoop_opcodePtr(cloop_polymorphic_normal_call_trampoline);
    case LLIntThunk_polymorphicClosureCall: return CLoop_opcodePtr(cloop_polymorphic_closure_call_trampoline);
    case LLIntThunk_functionForCallEntry: return CLoop_opcodePtr(cloop_function_for_call_prologue);
    case LLIntThunk_functionForConstructEntry: return CLoop_opcodePtr(cloop_function_for_construct_prologue);
    case LLIntThunk_functionForCallArityCheck: return CLoop_opcodePtr(cloop_function_for_call_arity_check);
    case LLIntThunk_functionForConstructArityCheck: return CLoop_opcodePtr(cloop_function_for_construct_arity_check);
    case LLIntThunk_programEntry: return CLoop_opcodePtr(cloop_program_prologue);
    case LLIntThunk_evalEntry: return CLoop_opcodePtr(cloop_eval_prologue);
    case LLIntThunk_moduleProgramEntry: return CLoop_opcodePtr(cloop_module_program_prologue);
    case LLIntThunk_normalOSRExitTrampoline:
    case LLIntThunk_checkpointOSRExitTrampoline:
    case LLIntThunk_checkpointOSRExitFromInlinedCallTrampoline:
    case LLIntThunk_arraySortComparatorReturnTrampoline:
    case LLIntThunk_loopOSREntryGate:
    case numberOfLLIntThunks:
        break;
    }
    __builtin_trap();
}

static const JITCodeMethods noMethods;
#define CLOOP_ENTRY_CODE(name, call, arityCheck) \
    static JITCode name = { .vtable = &noMethods, .refCount = 1, .jitType = JITType_InterpreterThunk, .entry = { (void *)(uintptr_t)(call), (void *)(uintptr_t)(arityCheck) } };
CLOOP_ENTRY_CODE(programCode, cloop_program_prologue, cloop_program_prologue)
CLOOP_ENTRY_CODE(moduleProgramCode, cloop_module_program_prologue, cloop_module_program_prologue)
CLOOP_ENTRY_CODE(evalCode, cloop_eval_prologue, cloop_eval_prologue)
CLOOP_ENTRY_CODE(functionForCallCode, cloop_function_for_call_prologue, cloop_function_for_call_arity_check)
CLOOP_ENTRY_CODE(functionForConstructCode, cloop_function_for_construct_prologue, cloop_function_for_construct_arity_check)
#undef CLOOP_ENTRY_CODE

static JITCode *codeFor(const CodeBlock *code)
{
    switch ((CodeType)code->unlinkedCode->codeType) {
    case GlobalCode: return &programCode;
    case ModuleCode: return &moduleProgramCode;
    case EvalCode: return &evalCode;
    case FunctionCode: return code->specializationKind == CodeForCall ? &functionForCallCode : &functionForConstructCode;
    }
    __builtin_trap();
}

void LLInt_setEntrypoint(CodeBlock *code)
{
    JITCode *entry = codeFor(code);
    JITCode_ref(entry);
    code->jitCode = entry;
}

const void *LLInt_handleCatch(uint8_t width)
{
    return CLoop_opcodePtr(width == 1 ? cloop_op_catch_narrow : width == 2 ? cloop_op_catch_wide16 : cloop_op_catch_wide32);
}


static uint32_t frameLocals(const CodeBlock *codeBlock)
{
    return codeBlock->numCalleeLocals < 4 ? 4 : codeBlock->numCalleeLocals;
}

static VM *vmFromFrame(const CallFrame *frame)
{
    return frame->codeBlock ? frame->codeBlock->vm : MarkedBlock_blockFor((const void *)(uintptr_t)frame->callee)->vm;
}

static __attribute__((no_sanitize("function"))) JSValue invokeNativeFunction(NativeFunction *fn, JSGlobalObject *realm, JSValue thisArg, int argc, const JSValue *argv)
{
    return fn(realm, thisArg, argc, argv);
}

static const void *executableEntryForVirtualCall(const JSCell *exec, bool isConstruct, CodeBlock **outCodeBlock)
{
    if (exec->type == FunctionExecutableType) {
        const FunctionExecutable *fe = (const FunctionExecutable *)(const void *)exec;
        *outCodeBlock = isConstruct ? fe->codeBlockForConstruct : fe->codeBlockForCall;
        return isConstruct ? fe->jitCodeForConstructWithArityCheck : fe->jitCodeForCallWithArityCheck;
    }
    if (exec->type == NativeExecutableType) {
        const NativeExecutable *ne = (const NativeExecutable *)(const void *)exec;
        *outCodeBlock = NULL;
        return isConstruct ? ne->jitCodeForConstructWithArityCheck : ne->jitCodeForCallWithArityCheck;
    }
    *outCodeBlock = NULL;
    return NULL;
}

#define CLOOP_SYNC_FOR_C() \
    do { \
        CLoopStack_setCurrentStackPointer(cloopStack, sp); \
        savedState.registers[0] = (uintptr_t)cfr; \
        savedState.registers[1] = (uintptr_t)sp; \
        savedState.registers[2] = t0; \
        savedState.registers[3] = t1; \
        savedState.registers[4] = t2; \
        savedState.registers[5] = rCallee; \
        savedState.registers[6] = (uintptr_t)rNewFrame; \
        savedState.registers[7] = (uintptr_t)metadataTable; \
        savedState.registers[8] = (uintptr_t)PB; \
        savedState.registers[9] = (uintptr_t)rLink; \
        savedState.registers[10] = PC; \
        savedState.registers[11] = returnPC; \
    } while (0)

EncodedJSValue CLoop_execute(VM *vm, CLoopOpcode entryOpcode, CallFrame *initialFrame, CallFrame *entryFrame, CLoopOpcode returnOpcode)
{
    CLoopStack *cloopStack = VM_cloopStack(vm);
    CLoopSavedState savedState = { .prev = cloopStack->activeStates };
    cloopStack->activeStates = &savedState;

    CallFrame *cfr = entryFrame;
    EncodedJSValue *sp = (EncodedJSValue *)(void *)initialFrame;
    uint64_t PC = 0;
    uint64_t t0 = 0;
    uint64_t t1 = 0;
    uint64_t t2 = 0;
    const MetadataTable *metadataTable = NULL;
    const uint8_t *PB = NULL;
    const uint64_t numberTag = NumberTag;
    const uint64_t notCellMask = NotCellMask;
    uint64_t returnPC = (uint64_t)returnOpcode;
    uint64_t rCallee = initialFrame->callee;
    CallLinkInfo *rLink = NULL;
    CallFrame *rNewFrame = initialFrame;
    CLoopOpcode opcode = entryOpcode;

cloop_dispatch:
    switch (opcode) {
    case cloop_invalid_opcode:
    case cloop_op_wide16_wide16:
    case cloop_op_wide16_wide32:
    case cloop_op_wide32_wide16:
    case cloop_op_wide32_wide32:
        __builtin_trap();

    case cloop_vm_entry_return:
        cloopStack->activeStates = savedState.prev;
        return t0;

    case cloop_handle_uncaught_exception:
        VM_fields(vm)->callFrameForCatch = NULL;
        cloopStack->activeStates = savedState.prev;
        return ValueException;

    case cloop_do_return: {
        returnPC = (uint64_t)(uintptr_t)cfr->returnPC;
        cfr = cfr->callerFrame;
        sp = (EncodedJSValue *)(void *)cfr;
        opcode = (CLoopOpcode)returnPC;
        goto cloop_dispatch;
    }

    case cloop_program_prologue:
    case cloop_module_program_prologue:
    case cloop_eval_prologue:
    case cloop_function_for_call_prologue:
    case cloop_function_for_construct_prologue:
    case cloop_function_for_call_arity_check:
    case cloop_function_for_construct_arity_check: {
        bool doArityCheck = opcode == cloop_function_for_call_arity_check || opcode == cloop_function_for_construct_arity_check;
        int64_t skip = (opcode == cloop_program_prologue || opcode == cloop_module_program_prologue || opcode == cloop_eval_prologue) ? -1
            : (opcode == cloop_function_for_construct_prologue || opcode == cloop_function_for_construct_arity_check) ? 1 : 0;
        rNewFrame->callerFrame = cfr;
        rNewFrame->returnPC = (void *)(uintptr_t)returnPC;
        cfr = rNewFrame;
        sp = (EncodedJSValue *)(void *)cfr;
        CodeBlock *codeBlock = cfr->codeBlock;
        uint32_t locals = frameLocals(codeBlock);
        EncodedJSValue *newSP = (EncodedJSValue *)(void *)cfr - locals;
        void *trapLimit = atomic_load_explicit(&VM_fields(codeBlock->vm)->trapAwareSoftStackLimit, memory_order_relaxed);
        if (__builtin_expect((uintptr_t)newSP < (uintptr_t)trapLimit, 0)) {
            CLOOP_SYNC_FOR_C();
            UGPRPair res = llint_check_stack_and_vm_traps(cfr, codeBlock->instructionsRawPointer, newSP);
            if (res.second) {
                cfr = (CallFrame *)res.second;
                opcode = cloop_throw_from_slow_path_trampoline;
                goto cloop_dispatch;
            }
            codeBlock = cfr->codeBlock;
            locals = frameLocals(codeBlock);
            newSP = (EncodedJSValue *)(void *)cfr - locals;
        }
        sp = newSP;
        memset(sp, 0, (size_t)((char *)cfr - (char *)sp));
        if (doArityCheck) {
            uint32_t argc = cfr->argumentCountIncludingThis;
            uint32_t params = codeBlock->numParameters;
            if (argc < params) {
                uint32_t extra = (params + CallFrame_headerSizeInRegisters) & 1u;
                uint32_t slotsToAdd = params + extra - argc;
                uint32_t paddedShift = (slotsToAdd + 1u) & ~1u;
                EncodedJSValue *aritySP = sp - paddedShift;
                if (__builtin_expect((uintptr_t)aritySP < (uintptr_t)CLoopStack_lowAddress(cloopStack), 0)) {
                    CLOOP_SYNC_FOR_C();
                    UGPRPair res = llint_slow_path_arityCheck(cfr, codeBlock->instructionsRawPointer);
                    if (res.first) {
                        cfr = (CallFrame *)res.second;
                        opcode = cloop_throw_from_slow_path_trampoline;
                        goto cloop_dispatch;
                    }
                    slotsToAdd = (uint32_t)res.second;
                }
                if (slotsToAdd) {
                    uint32_t argIndex = argc + CallFrame_headerSizeInRegisters;
                    if (slotsToAdd & 1u) {
                        ((EncodedJSValue *)(void *)cfr)[argIndex++] = ValueUndefined;
                        slotsToAdd &= ~1u;
                    }
                    if (slotsToAdd) {
                        EncodedJSValue *oldFrame = (EncodedJSValue *)(void *)cfr;
                        EncodedJSValue *newFrame = oldFrame - slotsToAdd;
                        EncodedJSValue *newStack = sp - slotsToAdd;
                        memmove(newFrame - 4, oldFrame - 4, (size_t)(argIndex + 4) * sizeof(EncodedJSValue));
                        for (uint32_t i = 0; i < slotsToAdd; i++)
                            newFrame[argIndex + i] = ValueUndefined;
                        cfr = (CallFrame *)(void *)newFrame;
                        sp = newStack;
                        memset(sp, 0, (size_t)((char *)(newFrame - 4) - (char *)sp));
                    }
                }
            }
        }
        t0 = (uint64_t)skip;
        opcode = cloop_function_initialization;
        goto cloop_dispatch;
    }

    case cloop_function_initialization: {
        CodeBlock *codeBlock = cfr->codeBlock;
        int64_t skip = (int64_t)t0;
        if (skip >= 0 && codeBlock->argumentValueProfiles) {
            for (uint64_t i = codeBlock->numParameters; i-- > (uint64_t)skip;)
                codeBlock->argumentValueProfiles[i].buckets[0] = (&cfr->thisArgument)[i];
        }
        metadataTable = codeBlock->metadata;
        PB = codeBlock->instructionsRawPointer;
        PC = 0;
        opcode = LLInt_opcodeMap[0][PB[PC]];
        goto cloop_dispatch;
    }

    case cloop_call_slow_path: {
        SlowPathFunction *fn = (SlowPathFunction *)(uintptr_t)t0;
        uint64_t advance = t1;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = fn(cfr, PB + PC);
        if (res.second == LLInt_exceptionSignal) {
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        PC = (uint64_t)((const uint8_t *)res.first - PB) + advance;
        opcode = LLInt_opcodeMap[0][PB[PC]];
        goto cloop_dispatch;
    }

    case cloop_call_slow_path_then: {
        SlowPathFunction *fn = (SlowPathFunction *)(uintptr_t)t0;
        CLoopOpcode nextOp = (CLoopOpcode)t1;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = fn(cfr, PB + PC);
        if (res.second == LLInt_exceptionSignal) {
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        PC = (uint64_t)((const uint8_t *)res.first - PB);
        t0 = res.second;
        opcode = nextOp;
        goto cloop_dispatch;
    }

    case cloop_call_varargs_frame: {
        SlowPathFunction *sizeFn = (SlowPathFunction *)(uintptr_t)t0;
        SlowPathFunction *fillFn = (SlowPathFunction *)(uintptr_t)t1;
        CLoopOpcode nextOp = (CLoopOpcode)t2;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = sizeFn(cfr, PB + PC);
        if (res.second == LLInt_exceptionSignal) {
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        sp = (EncodedJSValue *)res.second;
        CLOOP_SYNC_FOR_C();
        res = fillFn(cfr, PB + cfr->callSiteIndex);
        if (res.second == LLInt_exceptionSignal) {
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        sp = (EncodedJSValue *)res.second;
        t0 = res.second;
        PC = cfr->callSiteIndex;
        opcode = nextOp;
        goto cloop_dispatch;
    }

    case cloop_throw_during_call_trampoline:
    case cloop_throw_from_slow_path_trampoline: {
        CLOOP_SYNC_FOR_C();
        const uint8_t *throwPC = cfr->codeBlock ? cfr->codeBlock->instructionsRawPointer + cfr->callSiteIndex : NULL;
        llint_slow_path_handle_exception(cfr, throwPC);
        VM *frameVM = vmFromFrame(cfr);
        opcode = (CLoopOpcode)(uintptr_t)VM_fields(frameVM)->targetMachinePCForThrow;
        goto cloop_dispatch;
    }

    case cloop_op_catch_narrow:
    case cloop_op_catch_wide16:
    case cloop_op_catch_wide32: {
        VMFields *fields = VM_fields(vm);
        cfr = fields->callFrameForCatch;
        fields->callFrameForCatch = NULL;
        CodeBlock *cb = cfr->codeBlock;
        sp = (EncodedJSValue *)(void *)cfr - frameLocals(cb);
        metadataTable = cb->metadata;
        PB = cb->instructionsRawPointer;
        PC = (uint64_t)((const uint8_t *)fields->targetInterpreterPCForThrow - PB);
        opcode = opcode == cloop_op_catch_narrow ? cloop_catch_body_narrow : opcode == cloop_op_catch_wide16 ? cloop_catch_body_wide16 : cloop_catch_body_wide32;
        goto cloop_dispatch;
    }

    case cloop_default_call_trampoline: {
        rNewFrame->callerFrame = cfr;
        rNewFrame->returnPC = (void *)(uintptr_t)returnPC;
        sp = (EncodedJSValue *)(void *)rNewFrame;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = llint_default_call(rNewFrame, rLink);
        if (res.second) {
            cfr = rNewFrame;
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        rCallee = rNewFrame->callee;
        opcode = (CLoopOpcode)res.first;
        goto cloop_dispatch;
    }

    case cloop_virtual_call_trampoline:
    case cloop_virtual_construct_trampoline:
    case cloop_virtual_tail_call_trampoline: {
        bool isConstruct = opcode == cloop_virtual_construct_trampoline;
        if (!(rCallee & notCellMask) && ((const JSCell *)(uintptr_t)rCallee)->type == JSFunctionType) {
            JSCell *exec = JSFunction_executable((const JSFunction *)(uintptr_t)rCallee);
            CodeBlock *targetCodeBlock = NULL;
            const void *target = executableEntryForVirtualCall(exec, isConstruct, &targetCodeBlock);
            if (target) {
                rNewFrame->codeBlock = targetCodeBlock;
                opcode = (CLoopOpcode)(uintptr_t)target;
                goto cloop_dispatch;
            }
        }
        rNewFrame->callerFrame = cfr;
        rNewFrame->returnPC = (void *)(uintptr_t)returnPC;
        sp = (EncodedJSValue *)(void *)rNewFrame;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = llint_virtual_call(rNewFrame, rLink);
        if (res.second) {
            cfr = rNewFrame;
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        rCallee = rNewFrame->callee;
        opcode = (CLoopOpcode)res.first;
        goto cloop_dispatch;
    }

    case cloop_polymorphic_normal_call_trampoline:
    case cloop_polymorphic_closure_call_trampoline: {
        bool isClosure = opcode == cloop_polymorphic_closure_call_trampoline;
        void *wanted = NULL;
        if (!isClosure)
            wanted = (void *)(uintptr_t)rCallee;
        else if (!(rCallee & notCellMask) && ((const JSCell *)(uintptr_t)rCallee)->type == JSFunctionType)
            wanted = JSFunction_executable((const JSFunction *)(uintptr_t)rCallee);
        if (wanted && rLink->stub) {
            for (const CallSlot *slot = rLink->stub->slots; slot->calleeOrExecutable; slot++) {
                if (slot->calleeOrExecutable == wanted) {
                    rNewFrame->codeBlock = slot->codeBlock;
                    opcode = (CLoopOpcode)(uintptr_t)slot->target;
                    goto cloop_dispatch;
                }
            }
        }
        rNewFrame->callerFrame = cfr;
        rNewFrame->returnPC = (void *)(uintptr_t)returnPC;
        sp = (EncodedJSValue *)(void *)rNewFrame;
        CLOOP_SYNC_FOR_C();
        UGPRPair res = llint_polymorphic_call(rNewFrame, rLink);
        if (res.second) {
            cfr = rNewFrame;
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        rCallee = rNewFrame->callee;
        opcode = (CLoopOpcode)res.first;
        goto cloop_dispatch;
    }

    case cloop_native_call_trampoline:
    case cloop_native_construct_trampoline: {
        bool isConstruct = opcode == cloop_native_construct_trampoline;
        rNewFrame->callerFrame = cfr;
        rNewFrame->returnPC = (void *)(uintptr_t)returnPC;
        cfr = rNewFrame;
        cfr->codeBlock = NULL;
        sp = (EncodedJSValue *)(void *)cfr;
        const JSFunction *fnObj = (const JSFunction *)(uintptr_t)cfr->callee;
        const NativeExecutable *exec = (const NativeExecutable *)(const void *)JSFunction_executable(fnObj);
        VM *frameVM = MarkedBlock_blockFor((const void *)fnObj)->vm;
        VM_fields(frameVM)->topCallFrame = cfr;
        EncodedJSValue thisArg = cfr->thisArgument;
        if (!isConstruct && !(thisArg & notCellMask)) {
            uint8_t type = ((const JSCell *)(uintptr_t)thisArg)->type;
            if (type >= GlobalLexicalEnvironmentType && type <= LastScopeType)
                thisArg = ValueUndefined;
        }
        int argc = (int)cfr->argumentCountIncludingThis - 1;
        const JSValue *argv = cfr->arguments;
        JSValue padded[256];
        if (argc < (int)exec->readsArguments) {
            for (int i = 0; i < (int)exec->readsArguments; i++)
                padded[i] = i < argc ? argv[i] : ValueUndefined;
            argv = padded;
        }
        CLOOP_SYNC_FOR_C();
        NativeFunction *nativeFn = isConstruct ? exec->constructor : exec->function;
        JSValue result = invokeNativeFunction(nativeFn, (JSGlobalObject *)(void *)fnObj->scopeChain, thisArg, argc, argv);
        if (VM_fields(frameVM)->exception) {
            VM_fields(frameVM)->topCallFrame = cfr;
            opcode = cloop_throw_from_slow_path_trampoline;
            goto cloop_dispatch;
        }
        t0 = result;
        if (result && !(result & notCellMask)) {
            CLOOP_SYNC_FOR_C();
            Heap_unprotectCell(frameVM, (JSCell *)(uintptr_t)result);
        }
        opcode = cloop_do_return;
        goto cloop_dispatch;
    }

    case cloop_get_host_call_return_value: {
        VM *frameVM = MarkedBlock_blockFor((const void *)(uintptr_t)rNewFrame->callee)->vm;
        t0 = VM_fields(frameVM)->encodedHostCallReturnValue;
        sp = (EncodedJSValue *)(void *)cfr;
        opcode = (CLoopOpcode)returnPC;
        goto cloop_dispatch;
    }

    case cloop_piece_tail_call_narrow:
    case cloop_piece_tail_call_wide16:
    case cloop_piece_tail_call_wide32: {
        CallLinkInfo *info = (CallLinkInfo *)(uintptr_t)t0;
        CallFrame *srcFrame = (CallFrame *)(uintptr_t)t1;
        CLoopOpcode target = (CLoopOpcode)(uintptr_t)t2;
        uint32_t callerArgc = cfr->argumentCountIncludingThis;
        uint32_t callerParams = cfr->codeBlock->numParameters;
        if (callerArgc < callerParams)
            callerArgc = callerParams;
        size_t callerSlots = ((size_t)callerArgc + CallFrame_headerSizeInRegisters + 1u) & ~(size_t)1;
        size_t calleeSlots = ((size_t)srcFrame->argumentCountIncludingThis + CallFrame_headerSizeInRegisters + 1u) & ~(size_t)1;
        EncodedJSValue *callerTop = (EncodedJSValue *)(void *)cfr + callerSlots;
        EncodedJSValue *destSlots = callerTop - calleeSlots;
        EncodedJSValue *srcSlots = (EncodedJSValue *)(void *)srcFrame;
        CallFrame *savedCaller = cfr->callerFrame;
        void *savedReturnPC = cfr->returnPC;
        EncodedJSValue savedCallee = srcFrame->callee;
        memmove(destSlots + 2, srcSlots + 2, (calleeSlots - 2) * sizeof(EncodedJSValue));
        CallFrame *destFrame = (CallFrame *)(void *)destSlots;
        destFrame->callerFrame = savedCaller;
        destFrame->returnPC = savedReturnPC;
        cfr = savedCaller;
        returnPC = (uint64_t)(uintptr_t)savedReturnPC;
        rLink = info;
        rNewFrame = destFrame;
        rCallee = savedCallee;
        sp = destSlots;
        opcode = target;
        goto cloop_dispatch;
    }

#define CLOOP_RETURN_LOC(name, size) \
    case cloop_op_##name##_return_location_##size: { \
        CodeBlock *cb = cfr->codeBlock; \
        sp = (EncodedJSValue *)(void *)cfr - frameLocals(cb); \
        metadataTable = cb->metadata; \
        PB = cb->instructionsRawPointer; \
        PC = cfr->callSiteIndex; \
        opcode = cloop_after_##name##_##size; \
        goto cloop_dispatch; \
    }
#define CLOOP_CALL_PIECE(name, size) \
    case cloop_piece_##name##_##size: { \
        rLink = (CallLinkInfo *)(uintptr_t)t0; \
        rNewFrame = (CallFrame *)(uintptr_t)t1; \
        rCallee = rNewFrame->callee; \
        returnPC = (uint64_t)cloop_op_##name##_return_location_##size; \
        sp = (EncodedJSValue *)(void *)rNewFrame; \
        opcode = (CLoopOpcode)(uintptr_t)t2; \
        goto cloop_dispatch; \
    } \
    CLOOP_RETURN_LOC(name, size)
#define CLOOP_CALL_CASES(name) CLOOP_CALL_PIECE(name, narrow) CLOOP_CALL_PIECE(name, wide16) CLOOP_CALL_PIECE(name, wide32)
#define CLOOP_ACCESSOR_CASES(name) CLOOP_RETURN_LOC(name, narrow) CLOOP_RETURN_LOC(name, wide16) CLOOP_RETURN_LOC(name, wide32)
    FOR_EACH_LLINT_CALL(CLOOP_CALL_CASES)
    FOR_EACH_LLINT_ACCESSOR(CLOOP_ACCESSOR_CASES)
#undef CLOOP_RETURN_LOC
#undef CLOOP_CALL_PIECE
#undef CLOOP_CALL_CASES
#undef CLOOP_ACCESSOR_CASES

#define LLINT_FILE "LowLevelInterpreter.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter1.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter2.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter3.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter4.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter5.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
#define LLINT_FILE "LowLevelInterpreter6.c"
#include "LLIntWidths.h"
#undef LLINT_FILE
    }
    __builtin_trap();
}

static bool setupEntryFrame(VM *vm, const ProtoCallFrame *proto, void **outSavedSP, struct EntryFrame **outEntryFrame, VMEntryRecord **outRecord, CallFrame **outInitialFrame)
{
    CLoopStack *stack = VM_cloopStack(vm);
    void *savedSP = CLoopStack_currentStackPointer(stack);
    size_t frameBytes = ((size_t)proto->paddedArgCount + CallFrame_headerSizeInRegisters) * sizeof(EncodedJSValue);
    EncodedJSValue *entryFrameSlot = (EncodedJSValue *)(void *)((char *)savedSP - 16);
    struct EntryFrame *entryFrame = (struct EntryFrame *)(void *)entryFrameSlot;
    VMEntryRecord *record = vmEntryRecord(entryFrame);
    CallFrame *initialFrame = (CallFrame *)(void *)((char *)record - frameBytes);
    ASSERT((char *)record == (char *)entryFrame - ((sizeof(VMEntryRecord) + 15) & ~(size_t)15));
    if (!CLoopStack_ensureCapacityFor(stack, (EncodedJSValue *)(void *)initialFrame)) {
        llint_throw_stack_overflow_error(vm, proto);
        return false;
    }
    VMFields *fields = VM_fields(vm);
    entryFrameSlot[0] = 0;
    entryFrameSlot[1] = 0;
    memset(record, 0, sizeof *record);
    record->vm = vm;
    record->context = proto->context;
    record->prevTopCallFrame = fields->topCallFrame;
    record->prevTopEntryFrame = fields->topEntryFrame;
    initialFrame->callerFrame = (CallFrame *)(void *)entryFrame;
    initialFrame->returnPC = (void *)(uintptr_t)cloop_vm_entry_return;
    initialFrame->codeBlock = proto->codeBlock;
    initialFrame->callee = proto->callee;
    initialFrame->argumentCountIncludingThis = proto->argumentCountIncludingThis;
    initialFrame->callSiteIndex = 0;
    initialFrame->thisArgument = proto->thisArgument;
    EncodedJSValue *frameSlots = (EncodedJSValue *)(void *)initialFrame;
    for (uint32_t i = proto->paddedArgCount; i > proto->argumentCountIncludingThis;) {
        i--;
        frameSlots[CallFrame_thisArgumentOffset + i] = ValueUndefined;
    }
    for (uint32_t i = proto->argumentCountIncludingThis; i > 1;) {
        i--;
        frameSlots[CallFrame_thisArgumentOffset + i] = proto->args[i - 1];
    }
    fields->topCallFrame = initialFrame;
    fields->topEntryFrame = entryFrame;
    CLoopStack_setCurrentStackPointer(stack, initialFrame);
    *outSavedSP = savedSP;
    *outEntryFrame = entryFrame;
    *outRecord = record;
    *outInitialFrame = initialFrame;
    return true;
}

static void teardownEntryFrame(VM *vm, void *savedSP, const VMEntryRecord *record)
{
    VMFields *fields = VM_fields(vm);
    CLoopStack *stack = VM_cloopStack(vm);
    fields->topCallFrame = record->prevTopCallFrame;
    fields->topEntryFrame = record->prevTopEntryFrame;
    stack->currentStackPointer = savedSP;
    CLoopStack_sanitizeStack(stack);
    if (savedSP == (void *)CLoopStack_highAddress(stack))
        CLoopStack_releaseExcessCapacity(stack);
}

EncodedJSValue llint_vm_entry_to_javascript(const void *entry, VM *vm, const ProtoCallFrame *protoCallFrame)
{
    void *savedSP;
    struct EntryFrame *entryFrame;
    VMEntryRecord *record;
    CallFrame *initialFrame;
    if (!setupEntryFrame(vm, protoCallFrame, &savedSP, &entryFrame, &record, &initialFrame))
        return ValueException;
    EncodedJSValue result = CLoop_execute(vm, (CLoopOpcode)(uintptr_t)entry, initialFrame, (CallFrame *)(void *)entryFrame, cloop_vm_entry_return);
    teardownEntryFrame(vm, savedSP, record);
    return result;
}

EncodedJSValue llint_vm_entry_to_native(const void *function, VM *vm, const ProtoCallFrame *protoCallFrame)
{
    void *savedSP;
    struct EntryFrame *entryFrame;
    VMEntryRecord *record;
    CallFrame *initialFrame;
    if (!setupEntryFrame(vm, protoCallFrame, &savedSP, &entryFrame, &record, &initialFrame))
        return ValueException;
    initialFrame->codeBlock = NULL;
    JSGlobalObject *realm = JSCell_structure((const JSCell *)(uintptr_t)initialFrame->callee)->realm;
    NativeFunction *nativeFn = (NativeFunction *)function;
    EncodedJSValue result = invokeNativeFunction(nativeFn, realm, initialFrame->thisArgument, (int)initialFrame->argumentCountIncludingThis - 1, initialFrame->arguments);
    teardownEntryFrame(vm, savedSP, record);
    return result;
}
#endif
