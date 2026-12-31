/// The operations of calls, lists of arguments, `eval`, exceptions, stops and plain memory that compiled code calls (parts C3 and C4 of borders/operations.tsv), after jit/JITOperations.cpp,
/// dfg/DFGOperations.cpp and b3/B3Operations.cpp of JavaScriptCore (two-clause BSD). The work is done by the functions behind the slow ways of the interpreter: CallLinkInfo.c, Varargs.c,
/// direct_eval.c, VMTraps.c, JITExceptions.c. From Baseline to the DFG leads operationOptimize; the ways from the DFG on, exits and FTL's lazy slow paths are rows of C4 whose bodies the parts of
/// those tiers give.
///
/// Compiled with frame pointers: the prologue takes the frame that called from __builtin_frame_address(1).
#include "ExceptionHelpers.h"
#include "Interpreter.h"
#include "OperatorsForCode.h"
#include "VMTraps.h"
#include "Varargs.h"
#include "call_link.h"
#include "executable.h"
#include "osr.h"
#include "plan.h"
#include "speculation.h"
#include "testing.h"
#include "thunks.h"

/// Of the executables, doors/direct_eval.c. ValueEmpty without an exception: the callee is not the eval of the realm.
JSValue Interpreter_directEval(CallFrame *calleeFrame, JSValue thisValue, JSScope *callerScopeChain, CodeBlock *callerBaselineCodeBlock, BytecodeIndex bytecodeIndex, uint32_t lexicallyScopedFeatures);

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define FRAME() VM_fields(vm)->topCallFrame
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(__VA_ARGS__)
#define VOID_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(__VA_ARGS__)
#define PLAIN_OPERATION(result, name, ...) JIT_OPERATION_ATTRIBUTES result operation##name(__VA_ARGS__)

/// --- Calls that no link answers

/// CallLinkInfo::ownerForSlowPath: a link in a handler that several places share has no owner of its own.
static JSCell *ownerForSlowPath(const CallLinkInfo *info, const CallFrame *calleeFrame) { return info->owner ? info->owner : &calleeFrame->callerFrame->codeBlock->cell; }
/// NativeCallFrameTracer: the new frame is the top one, and has no code yet.
static VM *beginLink(JSCell *owner, CallFrame *calleeFrame)
{
    VM *vm = MarkedBlock_blockFor(owner)->vm;
    VM_fields(vm)->topCallFrame = calleeFrame;
    calleeFrame->codeBlock = NULL;
    return vm;
}
/// Where the thunk goes: after an exception the piece that looks for the handler. `owner` lives until here, for a tail call has thrown its frame away.
static ExceptionOperationResult endLink(VM *vm, const JSCell *owner, const void *target)
{
    ensureStillAlive(owner);
    if (HAS_EXCEPTION())
        target = JITThunks_get(vm, ThunkID_ThrowExceptionFromCall);
    OPERATION_RETURN(vm, (uintptr_t)target);
}
VALUE_OPERATION(DefaultCall, CallFrame *calleeFrame, CallLinkInfo *info)
{
    JSCell *owner = ownerForSlowPath(info, calleeFrame);
    VM *vm = beginLink(owner, calleeFrame);
    return endLink(vm, owner, linkFor(calleeFrame, info));
}
VALUE_OPERATION(VirtualCall, CallFrame *calleeFrame, CallLinkInfo *info)
{
    JSCell *owner = ownerForSlowPath(info, calleeFrame);
    VM *vm = beginLink(owner, calleeFrame);
    return endLink(vm, owner, virtualForWithFunction(calleeFrame, info));
}
/// Whoever is no JSFunction may have run a script, and `info` may be gone: nothing is linked then. A proxy that passes its calls on becomes its target in the frame.
VALUE_OPERATION(PolymorphicCall, CallFrame *calleeFrame, CallLinkInfo *info)
{
    JSCell *owner = ownerForSlowPath(info, calleeFrame);
    VM *vm = beginLink(owner, calleeFrame);
    JSCell *callee = JSValue_isCell(calleeFrame->callee) ? JSValue_asCell(calleeFrame->callee) : NULL;
    bool isFunction = callee && callee->type == JSFunctionType;
    const void *target = virtualForWithFunction(calleeFrame, info);
    if (isFunction && !HAS_EXCEPTION())
        linkPolymorphicCall(calleeFrame, info, (CallVariant){ callee });
    return endLink(vm, owner, target);
}

/// The code of a function of a script is made if it is not there. After an exception both are NULL.
static UGPRPair materializeTargetCode(JSFunction *target)
{
    JSCell *executable = JSFunction_executable(target);
    CodeBlock *codeBlock = NULL;
    if (executable->type != NativeExecutableType) {
        FunctionExecutable *function = (FunctionExecutable *)(void *)executable;
        codeBlock = FunctionExecutable_prepareForExecution(function->realm, function, target, target->scopeChain, CodeForCall);
        if (!codeBlock)
            return (UGPRPair){ 0, 0 };
    }
    return (UGPRPair){ (uintptr_t)Executable_entrypointFor(executable, CodeForCall, true), (uintptr_t)codeBlock };
}
PLAIN_OPERATION(UGPRPair, MaterializeBoundFunctionTargetCode, struct JSBoundFunction *callee)
{
    JSGlobalObject *ctx = JSCell_structure(&callee->function.object.cell)->realm;
    PROLOGUE();
    ASSERT(callee->targetFunction->cell.type == JSFunctionType);
    return materializeTargetCode((JSFunction *)(void *)callee->targetFunction);
}
VOID_OPERATION(LinkDirectCall, DirectCallLinkInfo *info, JSFunction *callee)
{
    JSGlobalObject *ctx = JSCell_structure(&callee->object.cell)->realm;
    PROLOGUE();
    CodeSpecializationKind kind = CallLinkInfo_specializationKindFor((CallType)info->callType);
    JSCell *executable = JSFunction_executable(callee);
    CodeBlock *codeBlock = NULL;
    bool mustCheckArity = true;
    if (executable->type != NativeExecutableType) {
        FunctionExecutable *function = (FunctionExecutable *)(void *)executable;
        RELEASE_ASSERT(kind == CodeForCall || function->unlinkedExecutable->constructAbility != ConstructAbility_CannotConstruct);
        codeBlock = FunctionExecutable_prepareForExecution(function->realm, function, callee, callee->scopeChain, kind);
        if (HAS_EXCEPTION())
            OPERATION_RETURN_VOID(vm);
        mustCheckArity = info->maxArgumentCountIncludingThis < codeBlock->numParameters;
    }
    linkDirectCall(info, codeBlock, Executable_entrypointFor(executable, kind, mustCheckArity));
    OPERATION_RETURN_VOID(vm);
}

/// --- eval(...)

/// LexicallyScopedFeatures of parser/ParserModes.h (two-clause BSD).
enum { NoLexicallyScopedFeatures = 0, StrictModeLexicallyScopedFeature = 1 << 0, TaintedByWithScopeLexicallyScopedFeature = 1 << 1 };
/// The new frame has its caller, its callee and its arguments. ValueEmpty without an exception: it is not the eval of the realm, and an ordinary call follows.
static ExceptionOperationResult callDirectEval(void *frame, JSScope *scope, EncodedJSValue thisValue, CodeBlock *baseline, uint32_t bytecodeIndexBits, uint32_t features)
{
    CallFrame *calleeFrame = frame, *callFrame = calleeFrame->callerFrame;
    VM *vm = baseline->vm;
    VM_fields(vm)->topCallFrame = callFrame;
    calleeFrame->codeBlock = NULL;
    JSValue result = Interpreter_directEval(calleeFrame, thisValue, scope, baseline, bytecodeIndexBits, features);
    VM_fields(vm)->topCallFrame = callFrame;
    OPERATION_RETURN(vm, result);
}
#define DIRECT_EVAL(name, features) \
    VALUE_OPERATION(CallDirectEval##name, void *frame, JSScope *scope, EncodedJSValue thisValue, CodeBlock *baseline, uint32_t bytecodeIndexBits) \
    { \
        return callDirectEval(frame, scope, thisValue, baseline, bytecodeIndexBits, (features)); \
    }
DIRECT_EVAL(Sloppy, NoLexicallyScopedFeatures)
DIRECT_EVAL(Strict, StrictModeLexicallyScopedFeature)
DIRECT_EVAL(SloppyTaintedByWithScope, TaintedByWithScopeLexicallyScopedFeature)
DIRECT_EVAL(StrictTaintedByWithScope, StrictModeLexicallyScopedFeature | TaintedByWithScopeLexicallyScopedFeature)

/// --- Lists of arguments. First the size, which throws where the stack does not hold it, then the frame

static JSValue *firstArgument(CallFrame *frame) { return &frame->thisArgument + 1; }
static bool ensureStackCapacityFor(VM *vm, const CallFrame *frame) { return (uintptr_t)frame > (uintptr_t)VM_fields(vm)->softStackLimit; }
/// JSCellButterfly::copyToArguments. One that was made of a literal may hold plain doubles.
static uint32_t copyButterfly(const JSCellButterfly *from, JSValue *dest)
{
    uint32_t length = from->header.publicLength;
    bool hasDoubles = (from->cell.indexingTypeAndMisc & IndexingShapeMask) == DoubleShape;
    for (uint32_t i = 0; i < length; i++) {
        double d;
        memcpy(&d, &from->values[i], sizeof d);
        dest[i] = hasDoubles ? (d == d ? JSValue_fromDouble(d) : ValueUndefined) : from->values[i] == ValueEmpty ? ValueUndefined : from->values[i];
    }
    return length;
}

VALUE_OPERATION(SizeFrameForForwardArguments, JSGlobalObject *ctx, EncodedJSValue unusedArguments, int32_t numUsedStackSlots, int32_t unusedOffset)
{
    (void)unusedArguments, (void)unusedOffset;
    PROLOGUE();
    uint32_t length = FRAME()->argumentCountIncludingThis - 1;
    if (!ensureStackCapacityFor(vm, calleeFrameForVarargs(FRAME(), (uint32_t)numUsedStackSlots, length + 1)))
        throwStackOverflowError(ctx);
    OPERATION_RETURN(vm, length);
}
VALUE_OPERATION(SetupForwardArgumentsFrame, JSGlobalObject *ctx, CallFrame *newCallFrame, EncodedJSValue unusedArguments, int32_t unusedOffset, int32_t length)
{
    (void)unusedArguments, (void)unusedOffset;
    PROLOGUE();
    ASSERT((uint32_t)length == FRAME()->argumentCountIncludingThis - 1);
    memcpy(firstArgument(newCallFrame), firstArgument(FRAME()), (uint32_t)length * sizeof(JSValue));
    newCallFrame->argumentCountIncludingThis = (uint32_t)length + 1;
    OPERATION_RETURN(vm, (uintptr_t)newCallFrame);
}
VALUE_OPERATION(SizeFrameForVarargs, JSGlobalObject *ctx, EncodedJSValue arguments, int32_t numUsedStackSlots, int32_t firstVarArgOffset)
{
    PROLOGUE();
    OPERATION_RETURN(vm, sizeFrameForVarargs(ctx, FRAME(), vm, arguments, (uint32_t)numUsedStackSlots, (uint32_t)firstVarArgOffset));
}
VALUE_OPERATION(SetupVarargsFrame, JSGlobalObject *ctx, CallFrame *newCallFrame, EncodedJSValue arguments, int32_t firstVarArgOffset, int32_t length)
{
    PROLOGUE();
    loadVarargs(ctx, firstArgument(newCallFrame), arguments, (uint32_t)firstVarArgOffset, (uint32_t)length);
    newCallFrame->argumentCountIncludingThis = (uint32_t)length + 1;
    OPERATION_RETURN(vm, (uintptr_t)newCallFrame);
}
VALUE_OPERATION(SizeFrameForVarargsWithSpread, JSGlobalObject *ctx, int32_t argvOffset, int32_t argc, const BitVector *bits, int32_t numUsedStackSlots)
{
    PROLOGUE();
    OPERATION_RETURN(vm, sizeFrameForVarargsWithSpread(ctx, FRAME(), vm, CallFrame_r(FRAME(), argvOffset), (uint32_t)argc, bits, (uint32_t)numUsedStackSlots));
}
/// `this` of the new frame is written by the caller before or after this, so it stays as it is.
VALUE_OPERATION(SetupVarargsFrameWithSpread, JSGlobalObject *ctx, CallFrame *newCallFrame, int32_t argvOffset, int32_t argc, const BitVector *bits, int32_t length)
{
    PROLOGUE();
    setupVarargsFrameWithSpreadAndSetThis(newCallFrame, newCallFrame->thisArgument, CallFrame_r(FRAME(), argvOffset), (uint32_t)argc, bits, (uint32_t)length);
    OPERATION_RETURN(vm, (uintptr_t)newCallFrame);
}

/// The values of a ScratchBuffer: each one argument or a JSCellButterfly made by `spread`, which no script can have. With `descriptors` an empty place stands for arguments that still lie in the
/// frame of the caller, for the list of a `...rest` that was never made.
struct VarargsSpreadForwardDescriptor { InlineCallFrame *inlineCallFrame; uint32_t numberOfArgumentsToSkip; };
typedef struct VarargsSpreadForwardDescriptor Descriptor;
static const JSCellButterfly *spreadOf(JSValue value)
{
    return JSValue_isCell(value) && value != ValueEmpty && JSValue_asCell(value)->type == JSCellButterflyType ? (const JSCellButterfly *)(const void *)JSValue_asCell(value) : NULL;
}
static uint32_t forwardedRestLength(const CallFrame *callFrame, const Descriptor *d)
{
    const InlineCallFrame *merged = d->inlineCallFrame;
    uint32_t count = callFrame->argumentCountIncludingThis;
    if (merged)
        count = !InlineCallFrame_isVarargs(merged) ? merged->argumentCountIncludingThis : (uint32_t)*CallFrame_r((CallFrame *)(uintptr_t)callFrame, merged->argumentCountRegister);
    uint32_t length = count > 1 ? count - 1 : 0;
    return length > d->numberOfArgumentsToSkip ? length - d->numberOfArgumentsToSkip : 0;
}
/// AssemblyHelpers::argumentsStart: where the first argument behind `this` lies, also in the place of a merged function.
static VirtualRegister argumentsStart(const InlineCallFrame *merged)
{
    if (!merged)
        return CallFrameSlot_firstArgument;
    if (merged->argumentsWithFixupCount <= 1)
        return virtualRegisterForLocal(0);
    const ValueRecovery *recovery = &merged->argumentsWithFixup[1];
    RELEASE_ASSERT(recovery->technique == DisplacedInJSStack);
    return recovery->source.virtualReg;
}
static const JSValue *forwardedRest(CallFrame *callFrame, const Descriptor *d) { return CallFrame_r(callFrame, argumentsStart(d->inlineCallFrame) + (int32_t)d->numberOfArgumentsToSkip); }
static ScratchBuffer *activate(EncodedJSValue *values, int32_t count)
{
    ScratchBuffer *buffer = (ScratchBuffer *)(void *)((char *)values - offsetof(ScratchBuffer, values));
    buffer->activeLength = (uint32_t)count * sizeof(EncodedJSValue);
    return buffer;
}
static uint32_t sizeFrameForBuffer(JSGlobalObject *ctx, CallFrame *callFrame, VM *vm, EncodedJSValue *values, int32_t argc, const Descriptor *descriptors, int32_t numUsedStackSlots)
{
    ScratchBuffer *buffer = activate(values, argc);
    uint64_t length = 0;
    for (int32_t i = 0; i < argc; i++) {
        const JSCellButterfly *spread = spreadOf(values[i]);
        length += spread ? spread->header.publicLength : descriptors && values[i] == ValueEmpty ? forwardedRestLength(callFrame, &descriptors[i]) : 1;
    }
    if (length > Interpreter_maxArguments || !ensureStackCapacityFor(vm, calleeFrameForVarargs(callFrame, (uint32_t)numUsedStackSlots, (uint32_t)length + 1))) {
        throwStackOverflowError(ctx);
        length = 0;
    }
    buffer->activeLength = 0;
    return (uint32_t)length;
}
static void setupFrameOfBuffer(CallFrame *callFrame, CallFrame *newCallFrame, EncodedJSValue *values, int32_t argc, const Descriptor *descriptors, int32_t length)
{
    ScratchBuffer *buffer = activate(values, argc);
    JSValue *dest = firstArgument(newCallFrame);
    for (int32_t i = 0; i < argc; i++) {
        const JSCellButterfly *spread = spreadOf(values[i]);
        if (spread)
            dest += copyButterfly(spread, dest);
        else if (descriptors && values[i] == ValueEmpty) {
            uint32_t count = forwardedRestLength(callFrame, &descriptors[i]);
            memcpy(dest, forwardedRest(callFrame, &descriptors[i]), count * sizeof(JSValue));
            dest += count;
        } else
            *dest++ = values[i];
    }
    newCallFrame->argumentCountIncludingThis = (uint32_t)length + 1;
    buffer->activeLength = 0;
}
VALUE_OPERATION(SizeFrameForVarargsWithSpreadBuffer, JSGlobalObject *ctx, EncodedJSValue *buffer, int32_t argc, int32_t numUsedStackSlots)
{
    PROLOGUE();
    OPERATION_RETURN(vm, sizeFrameForBuffer(ctx, FRAME(), vm, buffer, argc, NULL, numUsedStackSlots));
}
VALUE_OPERATION(SetupVarargsFrameWithSpreadBuffer, JSGlobalObject *ctx, CallFrame *newCallFrame, EncodedJSValue *buffer, int32_t argc, int32_t length)
{
    PROLOGUE();
    setupFrameOfBuffer(FRAME(), newCallFrame, buffer, argc, NULL, length);
    OPERATION_RETURN(vm, (uintptr_t)newCallFrame);
}
VALUE_OPERATION(SizeFrameForVarargsWithSpreadForwardBuffer, JSGlobalObject *ctx, EncodedJSValue *buffer, int32_t argc, const Descriptor *descriptors, int32_t numUsedStackSlots)
{
    PROLOGUE();
    OPERATION_RETURN(vm, sizeFrameForBuffer(ctx, FRAME(), vm, buffer, argc, descriptors, numUsedStackSlots));
}
VALUE_OPERATION(SetupVarargsFrameWithSpreadForwardBuffer, JSGlobalObject *ctx, CallFrame *newCallFrame, EncodedJSValue *buffer, int32_t argc, const Descriptor *descriptors, int32_t length)
{
    PROLOGUE();
    setupFrameOfBuffer(FRAME(), newCallFrame, buffer, argc, descriptors, length);
    OPERATION_RETURN(vm, (uintptr_t)newCallFrame);
}

/// The merged forms: the arguments go into locals of the frame that calls, and `mandatoryMinimum` of them are read without a question.
VALUE_OPERATION(SizeOfVarargs, JSGlobalObject *ctx, EncodedJSValue arguments, uint32_t firstVarArgOffset)
{
    PROLOGUE();
    OPERATION_RETURN(vm, sizeOfVarargs(ctx, arguments, firstVarArgOffset));
}
VOID_OPERATION(LoadVarargs, JSGlobalObject *ctx, int32_t firstElement, EncodedJSValue arguments, uint32_t offset, uint32_t lengthIncludingThis, uint32_t mandatoryMinimum)
{
    PROLOGUE();
    JSValue *dest = CallFrame_r(FRAME(), firstElement);
    loadVarargs(ctx, dest, arguments, offset, lengthIncludingThis - 1);
    for (uint32_t i = lengthIncludingThis - 1; i < mandatoryMinimum; i++)
        dest[i] = ValueUndefined;
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(ThrowStackOverflowForVarargs, JSGlobalObject *ctx)
{
    PROLOGUE();
    throwStackOverflowError(ctx);
    OPERATION_RETURN_VOID(vm);
}

/// --- Exceptions. What is found goes into VMFields: callFrameForCatch, targetInterpreterPCForThrow, targetMachinePCForThrow

PLAIN_OPERATION(void, LookupExceptionHandler, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    genericUnwind(vm, FRAME());
    ASSERT(VM_fields(vm)->targetMachinePCForThrow);
}
/// The frame of a function that found no room on the stack: a zombie since operationThrowStackOverflowError.
PLAIN_OPERATION(void, LookupExceptionHandlerFromCallerFrame, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    ASSERT(CallFrame_isZombieFrame(FRAME(), vm));
    genericUnwind(vm, FRAME());
    ASSERT(VM_fields(vm)->targetMachinePCForThrow);
}
PLAIN_OPERATION(void, VMHandleException, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    genericUnwind(vm, FRAME());
}
/// NULL: a termination, which no script catches, and the way to the end of the entry is in VMFields.
bool VM_hasExceptionsInOperation(VM *vm);
PLAIN_OPERATION(void *, RetrieveAndClearExceptionIfCatchable, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    JSCell *exception = VM_fields(vm)->exception;
    RELEASE_ASSERT(exception);
    if (VM_tryClearException(vm) && !VM_hasExceptionsInOperation(vm))
        return exception;
    genericUnwind(vm, FRAME());
    return NULL;
}
/// The frame has a caller and a callee and nothing else, so the code comes as an argument.
PLAIN_OPERATION(void, ThrowStackOverflowError, CodeBlock *codeBlock)
{
    VM *vm = codeBlock->vm;
    JIT_OPERATION_PROLOGUE(vm);
    CallFrame_convertToZombieFrame(FRAME(), vm, codeBlock);
    throwStackOverflowError(codeBlock->globalObject);
}
PLAIN_OPERATION(void, ThrowStackOverflowErrorFromThunk, JSGlobalObject *ctx)
{
    PROLOGUE();
    CallFrame *callFrame = FRAME();
    throwStackOverflowError(ctx);
    genericUnwind(vm, callFrame);
    ASSERT(VM_fields(vm)->targetMachinePCForThrow);
}
/// In the realm of the function that asked, which may be merged into another one.
PLAIN_OPERATION(void, ThrowOutOfMemoryError, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    CodeBlock *codeBlock = FRAME()->codeBlock;
    if (JITCode_isOptimizingJIT(CodeBlock_jitType(codeBlock))) {
        const InlineCallFrame *merged = CodeBlock_codeOrigin(codeBlock, FRAME()->callSiteIndex).inlineCallFrame;
        if (merged)
            codeBlock = merged->baselineCodeBlock;
    }
    throwOutOfMemoryError(codeBlock->globalObject);
}
VOID_OPERATION(ThrowIteratorResultIsNotObject, JSGlobalObject *ctx)
{
    PROLOGUE();
    throwTypeErrorWithSource(ctx, "Iterator result interface is not an object.", Appender_none);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(Throw, JSGlobalObject *ctx, EncodedJSValue value)
{
    PROLOGUE();
    CallFrame *callFrame = FRAME();
    VM_throwException(ctx, value);
    genericUnwind(vm, callFrame);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(ThrowDFG, JSGlobalObject *ctx, EncodedJSValue value)
{
    PROLOGUE();
    VM_throwException(ctx, value);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(ThrowStaticError, JSGlobalObject *ctx, JSString *message, uint32_t errorType)
{
    PROLOGUE();
    throwErrorWithText(ctx, errorType, JSValue_fromCell(message));
    OPERATION_RETURN_VOID(vm);
}
/// The value means nothing: the DFG's slow path generator wants one.
VALUE_OPERATION(HandleTraps, JSGlobalObject *ctx)
{
    PROLOGUE();
    ASSERT(VMTraps_needHandling(vm, VMTraps_AsyncEvents));
    VMTraps_handleTraps(ctx, FRAME());
    OPERATION_RETURN(vm, 0);
}

/// doExceptionFuzzing: an exception that no script has thrown, behind the call with the number that was asked for.
static void doExceptionFuzzing(JSGlobalObject *ctx, VM *vm)
{
    static const char text[] = "Exception Fuzz";
    if (!Fuzz_fires(Fuzz_Exception))
        return;
    Heap_incrementDeferralDepth(vm);
    VM_throwException(ctx, JSValue_fromCell(ErrorInstance_create(ctx, ErrorType_Error, text, sizeof text - 1)));
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
}
PLAIN_OPERATION(void, ExceptionFuzz, JSGlobalObject *ctx)
{
    PROLOGUE();
    doExceptionFuzzing(ctx, vm);
}
PLAIN_OPERATION(void, ExceptionFuzzWithCallFrame, VM *vm)
{
    JIT_OPERATION_PROLOGUE(vm);
    const CallFrame *callFrame = FRAME();
    doExceptionFuzzing(callFrame->codeBlock ? callFrame->codeBlock->globalObject : JSCell_structure(JSValue_asCell(callFrame->callee))->realm, vm);
}

/// --- From Baseline to the DFG

/// The locals in which interpreter and Baseline have saved the registers of their caller: they have no value.
enum { llintBaselineCalleeSaveSpaceAsVirtualRegisters = 4 };

/// Arguments with `this`, then locals, as they lie in the frame; what is dead there may be any word.
static CompilationResult compileReplacement(VM *vm, CallFrame *callFrame, CodeBlock *codeBlock, BytecodeIndex bytecodeIndex)
{
    uint32_t arguments = codeBlock->numParameters, locals = bytecodeIndex == invalidBytecodeIndex ? 0 : codeBlock->numCalleeLocals;
    OptionalJSValue *values = calloc(arguments + locals + 1, sizeof *values);
    if (!values)
        crashBecauseMemoryIsExhausted("the values of a frame");
    for (uint32_t i = 0; i < arguments; i++)
        values[i] = (OptionalJSValue){ *CallFrame_r(callFrame, virtualRegisterForArgumentIncludingThis(i)), true };
    for (uint32_t i = llintBaselineCalleeSaveSpaceAsVirtualRegisters; i < locals; i++)
        values[arguments + i] = (OptionalJSValue){ *CallFrame_r(callFrame, virtualRegisterForLocal(i)), true };
    CodeBlock *replacement = CodeBlock_newReplacement(codeBlock);
    CompilationResult result = DFG_compile(vm, replacement, NULL, JITCompilationMode_DFG, bytecodeIndex, values, arguments + locals, &JITToDFGDeferredCompilationCallback, NULL);
    free(values);
    return result;
}
/// {0, 0}: Baseline goes on. Otherwise the thunk that makes the new frame, and its buffer.
static UGPRPair optimize(VM *vm, CallFrame *callFrame, BytecodeIndex bytecodeIndex)
{
    static const UGPRPair goOn = { 0, 0 };
    CodeBlock *codeBlock = callFrame->codeBlock;
    RELEASE_ASSERT(CodeBlock_jitType(codeBlock) == JITType_BaselineJIT);
    if (DFG_capabilityLevel(codeBlock) == CannotCompile)
        return goOn;
    if (!CodeBlock_checkIfOptimizationThresholdReached(codeBlock)) {
        CodeBlock_updateAllPredictions(codeBlock);
        return goOn;
    }
    if (VM_traps(vm)->hasTerminationRequest) {
        CodeBlock_updateAllPredictions(codeBlock);
        CodeBlock_optimizeAfterWarmUp(codeBlock);
        return goOn;
    }
    JITWorklistState state = JITWorklist_completeAllReadyPlansForVM(vm, (JITCompilationKey){ &codeBlock->cell, JITCompilationMode_DFG });
    if (state == JITWorklist_Compiling) {
        RELEASE_ASSERT(!CodeBlock_hasOptimizedReplacement(codeBlock));
        CodeBlock_setOptimizationThresholdBasedOnCompilationResult(codeBlock, CompilationDeferred, DontCountReoptimization);
        return goOn;
    }
    if (state == JITWorklist_Compiled) {
        if (!CodeBlock_hasOptimizedReplacement(codeBlock)) {
            CodeBlock_updateAllPredictions(codeBlock);
            return goOn;
        }
    } else if (CodeBlock_hasOptimizedReplacement(codeBlock)) {
        CodeBlock *replacement = CodeBlock_replacement(codeBlock);
        if (CodeBlock_shouldReoptimizeFromLoopNow(replacement)) {
            CodeBlock_jettison(replacement, JettisonDueToBaselineLoopReoptimizationTrigger, CountReoptimization, NULL);
            return goOn;
        }
    } else {
        if (!CodeBlock_shouldOptimizeNowFromBaseline(codeBlock, bytecodeIndex))
            return goOn;
        CompilationResult result = compileReplacement(vm, callFrame, codeBlock, bytecodeIndex);
        if (result != CompilationSuccessful) {
            if (result == CompilationDeferred)
                CodeBlock_setOptimizationThresholdBasedOnCompilationResult(codeBlock, result, DontCountReoptimization);
            return goOn;
        }
    }

    CodeBlock *optimizedCodeBlock = CodeBlock_replacement(codeBlock);
    ASSERT(optimizedCodeBlock && JITCode_isOptimizingJIT(CodeBlock_jitType(optimizedCodeBlock)));
    void *dataBuffer = DFG_prepareOSREntry(vm, callFrame, optimizedCodeBlock, bytecodeIndex);
    if (dataBuffer) {
        CodeBlock_optimizeSoon(codeBlock);
        if (codeBlock->unlinkedCode->metadata)
            codeBlock->unlinkedCode->metadata->didOptimize = TriState_True;
        return (UGPRPair){ (uintptr_t)JITThunks_getByGenerator(vm, DFG_osrEntryThunkGenerator), (uintptr_t)dataBuffer };
    }
    optimizedCodeBlock->osrExitCounter++;
    if (CodeBlock_shouldReoptimizeNow(optimizedCodeBlock))
        CodeBlock_jettison(optimizedCodeBlock, JettisonDueToBaselineLoopReoptimizationTriggerOnOSREntryFail, CountReoptimization, NULL);
    else
        CodeBlock_optimizeAfterWarmUpIgnoreQuickTierUp(codeBlock);
    return goOn;
}
/// No collection until the end: it could throw away the code that was just found.
PLAIN_OPERATION(UGPRPair, Optimize, VM *vm, uint32_t bytecodeIndexBits)
{
    JIT_OPERATION_PROLOGUE(vm);
    CallFrame *callFrame = FRAME();
    Heap_incrementDeferralDepth(vm);
    UGPRPair result = optimize(vm, callFrame, bytecodeIndexBits);
    Heap_decrementDeferralDepth(vm);
    return result;
}
/// At a `catch` of Baseline. The first word: where optimized code goes on, the second its CodeBlock. {0, 0}: the values of the registers have been noted, Baseline goes on.
PLAIN_OPERATION(UGPRPair, TryOSREnterAtCatchAndValueProfile, VM *vm, uint32_t bytecodeIndexBits)
{
    JIT_OPERATION_PROLOGUE(vm);
    CallFrame *callFrame = FRAME();
    CodeBlock *codeBlock = callFrame->codeBlock, *optimizedReplacement = CodeBlock_replacement(codeBlock);
    if (!optimizedReplacement)
        return (UGPRPair){ 0, 0 };
    if (JITCode_isOptimizingJIT(CodeBlock_jitType(optimizedReplacement)))
        return (UGPRPair){ (uintptr_t)DFG_prepareCatchOSREntry(vm, callFrame, codeBlock, optimizedReplacement, bytecodeIndexBits), (uintptr_t)optimizedReplacement };
    CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(codeBlock, bytecodeIndexBits);
    JSInstruction instruction = JSInstructionStream_at(codeBlock->instructionsRawPointer, BytecodeIndex_offset(bytecodeIndexBits));
    ASSERT(instruction.opcodeID == op_catch);
    OpCatch_Metadata *metadata = MetadataTable_get(codeBlock->metadata, op_catch, (uint32_t)instruction.metadataID);
    ValueProfileAndVirtualRegisterBuffer *buffer = atomic_load_explicit(&metadata->buffer, memory_order_acquire);
    for (uint32_t i = 0; buffer && i < buffer->size; i++) {
        const JSValue value = *CallFrame_r(callFrame, buffer->data[i].operand);
        if (value == ValueEmpty)
            buffer->data[i].profile.prediction |= SpecEmpty;
        else
            buffer->data[i].profile.buckets[0] = value;
    }
    return (UGPRPair){ 0, 0 };
}

/// --- The collector, profiles, watchpoints

PLAIN_OPERATION(void, WriteBarrierSlowPath, VM *vm, JSCell *cell)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_writeBarrierSlowPath(vm, cell);
}
PLAIN_OPERATION(void, OSRWriteBarrier, VM *vm, JSCell *cell)
{
    JIT_OPERATION_PROLOGUE(vm);
    Heap_writeBarrierOwner(vm, cell);
}
PLAIN_OPERATION(void, NotifyWrite, VM *vm, InlineWatchpointSet *set)
{
    JIT_OPERATION_PROLOGUE(vm);
    FireDetail detail = { "Executed NotifyWrite" };
    InlineWatchpointSet_touch(vm, set, &detail);
}

/// For an exit behind restore_generator_locals: the profiles learn what the generator holds. A module keeps its variables in its environment.
typedef struct GeneratorLocals { MetadataTable *metadata; const JSValue *slots; uint32_t valueProfile; } GeneratorLocals;
static void reportGeneratorLocal(void *opaque, VirtualRegister local, uint32_t slot)
{
    (void)local;
    GeneratorLocals *l = opaque;
    EncodedJSValue bucket = l->slots[slot];
    ValueProfile_computeUpdatedPredictionForExtraValue(MetadataTable_valueProfileForOffset(l->metadata, l->valueProfile++), &bucket);
}
__attribute__((weak)) PLAIN_OPERATION(void, OSRExitReportGeneratorLocals, CodeBlock *profiledBlock, const uint8_t *pc, JSCell *frame)
{
    enum { firstValueProfileOperand = 3 };
    const UnlinkedCodeBlock *unlinked = profiledBlock->unlinkedCode;
    JSInstruction instruction = JSInstructionStream_at(pc, 0);
    ASSERT(instruction.opcodeID == op_restore_generator_locals);
    const JSValue *slots = unlinked->codeType == ModuleCode ? ((const JSLexicalEnvironment *)(const void *)frame)->variables : ((const JSInternalFieldObject *)(const void *)frame)->internalFields;
    GeneratorLocals locals = { profiledBlock->metadata, slots, (uint32_t)instruction.operands[firstValueProfileOperand] };
    forEachLiveGeneratorLocal(unlinked, &instruction, reportGeneratorLocal, &locals);
}

/// --- Memory, for B3. An address may be any number. The two for the collector write whole words, because it may read them meanwhile

PLAIN_OPERATION(void, MemoryMove, void *dst, const void *src, size_t count) { memmove(dst, src, count); }
PLAIN_OPERATION(void, MemoryFill8, void *dst, int32_t target, size_t count) { memset(dst, target, count); }
static inline __attribute__((always_inline)) void fillElements(void *dst, const void *element, size_t size, size_t count)
{
    for (char *to = dst; count--; to += size)
        memcpy(to, element, size);
}
PLAIN_OPERATION(void, MemoryFill16, void *dst, uint32_t pattern, size_t count)
{
    uint16_t element = (uint16_t)pattern;
    fillElements(dst, &element, sizeof element, count);
}
PLAIN_OPERATION(void, MemoryFill32, void *dst, uint32_t pattern, size_t count) { fillElements(dst, &pattern, sizeof pattern, count); }
PLAIN_OPERATION(void, MemoryFill64, void *dst, uint64_t pattern, size_t count) { fillElements(dst, &pattern, sizeof pattern, count); }
PLAIN_OPERATION(void, MemoryFill128, void *dst, uint64_t lane0, uint64_t lane1, size_t count) { fillElements(dst, (uint64_t[2]){ lane0, lane1 }, 2 * sizeof lane0, count); }
PLAIN_OPERATION(void, GCSafeMemoryMove, void *dst, const void *src, size_t bytes)
{
    volatile uint64_t *to = dst;
    const volatile uint64_t *from = src;
    size_t words = bytes / sizeof *to;
    RELEASE_ASSERT(bytes % sizeof *to == 0);
    if ((uintptr_t)src >= (uintptr_t)dst) {
        for (size_t i = 0; i < words; i++)
            to[i] = from[i];
    } else {
        for (size_t i = words; i--;)
            to[i] = from[i];
    }
}
PLAIN_OPERATION(void, GCSafeMemoryFill64, void *dst, uint64_t pattern, size_t count)
{
    for (volatile uint64_t *to = dst; count--; to++)
        *to = pattern;
}
