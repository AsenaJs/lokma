/// The rest of an instruction with several steps that optimized code has left between two of them, in C. After llint/LLIntSlowPaths.cpp of JavaScriptCore, from handleVarargsCheckpoint to
/// llint_slow_path_array_sort_comparator_return (two-clause BSD).
///
/// The trampolines of LLIntStubs.c call these with the frame of the lower tier and look at VM.exception behind them. The answer: the next instruction and the trampoline that goes there, or 1
/// and code of Baseline.
#include "ExceptionHelpers.h"
#include "InstanceOf.h"
#include "Interpreter.h"
#include "JSGlobalObject.h"
#include "OperatorsForCode.h"
#include "PropertiesForCode.h"
#include "VMTraps.h"
#include "Varargs.h"
#include "code_block.h"
#include "osr.h"
#include <alloca.h>
#include <stdlib.h>
#include <string.h>

enum {
    JS_ATOM_nothing,
#define DEF(name, text) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
UGPRPair llint_slow_path_checkpoint_osr_exit(CallFrame *callFrame, EncodedJSValue unused);
UGPRPair llint_slow_path_checkpoint_osr_exit_from_inlined_call(CallFrame *callFrame, EncodedJSValue result);
UGPRPair llint_slow_path_array_sort_comparator_return(CallFrame *callFrame, EncodedJSValue unused);

typedef struct Exit { CallFrame *frame; CodeBlock *code; JSGlobalObject *realm; VM *vm; uint32_t offset; JSInstruction instruction; } Exit;
static Exit begin(CallFrame *callFrame)
{
    CodeBlock *code = callFrame->codeBlock;
    VM_fields(code->vm)->topCallFrame = callFrame;
    return (Exit){ .frame = callFrame, .code = code, .realm = code->globalObject, .vm = code->vm };
}
static void decode(Exit *e, uint32_t offset)
{
    e->offset = offset;
    e->instruction = JSInstructionStream_at(e->code->instructionsRawPointer, offset);
}
static JSValue *place(const Exit *e, uint32_t operand) { return CallFrame_r(e->frame, e->instruction.operands[operand]); }
static JSValue value(const Exit *e, uint32_t operand)
{
    int32_t r = e->instruction.operands[operand];
    return r >= FirstConstantRegisterIndex ? e->code->constantRegisters[r - FirstConstantRegisterIndex] : *CallFrame_r(e->frame, r);
}
static bool threw(const Exit *e) { return VM_fields(e->vm)->exception; }
static bool isObject(JSValue v) { return v != ValueEmpty && JSValue_isCell(v) && JSValue_asCell(v)->type >= FirstObjectType; }
static JSValue get(const Exit *e, JSValue base, JSAtom name) { return JSValue_get(e->realm, base, name, base, NULL); }

/// The list lies on the machine stack, where the collector looks at every word of it. NULL with the error that JavaScriptCore throws for a list that has overflowed.
#define MARKED_ARGUMENTS(e, count) \
    ({ \
        size_t bytes_ = (size_t)(count) * sizeof(JSValue) + 16; \
        JSValue *list_ = NULL; \
        if ((count) <= Interpreter_maxArguments && (char *)__builtin_frame_address(0) - bytes_ > (char *)VM_fields((e)->vm)->softStackLimit) \
            list_ = memset(alloca(bytes_), 0, bytes_); \
        else \
            throwStackOverflowError((e)->realm); \
        list_; \
    })
/// `callee`, `this` and `dst` are the same operands in all six instructions.
static void callWithList(const Exit *e, uint32_t count, const JSValue *args, bool isConstruct)
{
    JSValue callee = value(e, 1), thisValue = value(e, 2);
    JSValue result = isConstruct ? JSC_construct(e->realm, callee, count, args, thisValue) : JSC_call(e->realm, callee, thisValue, count, args);
    if (!threw(e))
        *place(e, 0) = result;
}
static void handleVarargsCheckpoint(const Exit *e, const CheckpointOSRExitSideState *sideState, bool isConstruct)
{
    uint32_t count = (uint32_t)sideState->tmps[0] - 1;
    JSValue *args = MARKED_ARGUMENTS(e, count);
    if (!args)
        return;
    loadVarargs(e->realm, args, value(e, 3), (uint32_t)e->instruction.operands[5], count);
    if (!threw(e))
        callWithList(e, count, args, isConstruct);
}
static void handleVarargsWithSpreadCheckpoint(const Exit *e, const CheckpointOSRExitSideState *sideState)
{
    uint32_t count = (uint32_t)sideState->tmps[0] - 1, argc = (uint32_t)e->instruction.operands[5];
    JSValue *args = MARKED_ARGUMENTS(e, count);
    if (!args)
        return;
    const BitVector *isSpread = &e->code->unlinkedCode->bitVectors[e->instruction.operands[6]];
    JSValue *to = args;
    for (uint32_t i = 0; i < argc; i++) {
        JSValue v = *CallFrame_r(e->frame, e->instruction.operands[4] - (int32_t)i);
        if (!BitVector_get(isSpread, i)) {
            *to++ = v;
            continue;
        }
        const JSCellButterfly *list = (const JSCellButterfly *)(const void *)JSValue_asCell(v);
        for (uint32_t n = 0; n < list->header.publicLength; n++)
            *to++ = list->values[n] == ValueEmpty ? ValueUndefined : list->values[n];
    }
    callWithList(e, count, args, false);
}

static bool checkIteratorResult(const Exit *e, JSValue v)
{
    if (isObject(v))
        return true;
    throwTypeErrorWithSource(e->realm, "Iterator result interface is not an object.", Appender_none);
    return false;
}
static void handleIteratorOpenCheckpoint(const Exit *e)
{
    JSValue iterator = *place(e, 0);
    if (!checkIteratorResult(e, iterator))
        return;
    JSValue next = get(e, iterator, JS_ATOM_next);
    if (!threw(e))
        *place(e, 1) = next;
}
static void getValueOfIteratorResult(const Exit *e, JSValue iteratorResultObject)
{
    if (JSValue_toBoolean(e->realm, *place(e, 0))) {
        *place(e, 1) = ValueUndefined;
        return;
    }
    JSValue v = get(e, iteratorResultObject, JS_ATOM_value);
    if (!threw(e))
        *place(e, 1) = v;
}
static void handleIteratorNextCheckpoint(const Exit *e, const CheckpointOSRExitSideState *sideState)
{
    JSValue iteratorResultObject = sideState->tmps[0];
    RELEASE_ASSERT(value(e, 3) != ValueEmpty);
    if (!checkIteratorResult(e, iteratorResultObject))
        return;
    if (BytecodeIndex_checkpoint(sideState->bytecodeIndex) == OpIteratorNext_getDone) {
        JSValue done = get(e, iteratorResultObject, JS_ATOM_done);
        if (threw(e))
            return;
        *place(e, 0) = done;
    }
    getValueOfIteratorResult(e, iteratorResultObject);
}
static void storeAnswer(const Exit *e, int answer)
{
    if (answer >= 0)
        *place(e, 0) = answer ? ValueTrue : ValueFalse;
}
static void handleOpInstanceofCheckpoint(const Exit *e, const CheckpointOSRExitSideState *sideState)
{
    JSValue v = value(e, 1), hasInstanceOrPrototype = value(e, 3);
    if (BytecodeIndex_checkpoint(sideState->bytecodeIndex) == OpInstanceof_getPrototype) {
        JSValue constructor = value(e, 2);
        const JSObject *defaultFunction = JSGlobalObject_iteration(e->realm)->functionProtoHasInstanceSymbolFunction;
        if (!defaultFunction || hasInstanceOrPrototype != JSValue_fromCell(defaultFunction) || !(JSValue_asCell(constructor)->flags & ImplementsDefaultHasInstance)) {
            storeAnswer(e, JSObject_hasInstance(e->realm, (JSObject *)(void *)JSValue_asCell(constructor), v, hasInstanceOrPrototype));
            return;
        }
        if (!isObject(v)) {
            storeAnswer(e, 0);
            return;
        }
        hasInstanceOrPrototype = get(e, constructor, JS_ATOM_prototype);
        if (threw(e))
            return;
    }
    storeAnswer(e, defaultHasInstance(e->realm, v, hasInstanceOrPrototype));
}

static UGPRPair dispatchDuringExit(const Exit *e, uint32_t offset)
{
    if (threw(e))
        return (UGPRPair){ 0, 0 };
    if (Options.forceOSRExitToLLInt || CodeBlock_jitType(e->code) == JITType_InterpreterThunk)
        return (UGPRPair){ (uintptr_t)(e->code->instructionsRawPointer + offset), (uintptr_t)LLInt_thunk(LLIntThunk_normalOSRExitTrampoline) };
    const BaselineJITCode *code = (const BaselineJITCode *)(const void *)e->code->jitCode;
    const void *target = JITCodeMap_find(&code->jitCodeMap, (const uint8_t *)code->base.code->start, BytecodeIndex_make(offset, 0));
    RELEASE_ASSERT(target);
    return (UGPRPair){ 1, (uintptr_t)target };
}
static UGPRPair dispatchToNextInstructionDuringExit(const Exit *e) { return dispatchDuringExit(e, e->offset + e->instruction.size); }

/// `result` is what the merged function has returned: it goes where the step that called it would put it, and the steps behind it follow.
UGPRPair llint_slow_path_checkpoint_osr_exit_from_inlined_call(CallFrame *callFrame, EncodedJSValue result)
{
    Exit exit = begin(callFrame), *e = &exit;
    CheckpointOSRExitSideState sideState = VM_popCheckpointOSRSideState(e->vm, callFrame);
    uint32_t checkpoint = BytecodeIndex_checkpoint(sideState.bytecodeIndex);
    RELEASE_ASSERT(checkpoint);
    decode(e, BytecodeIndex_offset(sideState.bytecodeIndex));
    switch (e->instruction.opcodeID) {
    case op_call_varargs:
    case op_call_varargs_with_spread:
    case op_construct_varargs:
    case op_super_construct_varargs:
        *place(e, 0) = result;
        break;
    case op_iterator_open:
    case op_async_iterator_open:
        *place(e, 1) = result;
        break;
    case op_iterator_next:
        if (checkpoint == OpIteratorNext_getDone) {
            *place(e, 0) = result;
            getValueOfIteratorResult(e, sideState.tmps[0]);
        } else
            *place(e, 1) = result;
        break;
    case op_instanceof:
        RELEASE_ASSERT(checkpoint == OpInstanceof_getPrototype);
        storeAnswer(e, defaultHasInstance(e->realm, value(e, 1), result));
        break;
    default: abort();
    }
    return dispatchToNextInstructionDuringExit(e);
}

UGPRPair llint_slow_path_checkpoint_osr_exit(CallFrame *callFrame, EncodedJSValue unused)
{
    (void)unused;
    Exit exit = begin(callFrame), *e = &exit;
    CheckpointOSRExitSideState sideState = VM_popCheckpointOSRSideState(e->vm, callFrame);
    RELEASE_ASSERT(BytecodeIndex_checkpoint(sideState.bytecodeIndex));
    decode(e, BytecodeIndex_offset(sideState.bytecodeIndex));
    switch (e->instruction.opcodeID) {
    case op_call_varargs:
    case op_tail_call_varargs:
        handleVarargsCheckpoint(e, &sideState, false);
        break;
    case op_call_varargs_with_spread:
        handleVarargsWithSpreadCheckpoint(e, &sideState);
        break;
    case op_construct_varargs:
    case op_super_construct_varargs:
        handleVarargsCheckpoint(e, &sideState, true);
        break;
    case op_iterator_open:
    case op_async_iterator_open:
        handleIteratorOpenCheckpoint(e);
        break;
    case op_iterator_next:
        handleIteratorNextCheckpoint(e, &sideState);
        break;
    case op_instanceof:
        handleOpInstanceofCheckpoint(e, &sideState);
        break;
    default: abort();
    }
    return dispatchToNextInstructionDuringExit(e);
}

/// The sort begins again with the lower tier: optimized code writes the list only behind the last comparison, and a comparison may be made as often as one likes.
UGPRPair llint_slow_path_array_sort_comparator_return(CallFrame *callFrame, EncodedJSValue unused)
{
    (void)unused;
    Exit exit = begin(callFrame), *e = &exit;
    decode(e, callFrame->callSiteIndex);
    RELEASE_ASSERT(e->instruction.opcodeID == op_call || e->instruction.opcodeID == op_call_ignore_result || e->instruction.opcodeID == op_tail_call);
    return dispatchDuringExit(e, e->offset);
}
