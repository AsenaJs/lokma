/// Calls with a list, `super`, direct eval, and the names that iteration and instanceof look for, after llint/LLIntSlowPaths.cpp (two-clause BSD).
#include "../runtime/IterationForCode.h"
#include "ExceptionHelpers.h"
#include "InstanceOf.h"
#include "JSCoroutine.h"
#include "../interpreter/Varargs.h"

enum {
    JS_ATOM_nothing,
#define DEF(name, text) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
#define METADATA(name, Type) ((Type *)LLInt_metadata(codeBlock->metadata, op_##name, (uint32_t)bytecode.metadataID, sizeof(Type), _Alignof(Type)))
#define BYTECODE_INDEX(checkpoint) BytecodeIndex_make((uint32_t)(pc - codeBlock->instructionsRawPointer), (checkpoint))
#define PUT(index, value) (((JSValue *)(void *)callFrame)[bytecode.operands[index]] = (value))
#define REQUIRE_OBJECT(value) \
    do { \
        if (!JSValue_isCell(value) || (value) == ValueEmpty || JSValue_asCell(value)->type < FirstObjectType) { \
            throwTypeErrorWithSource(globalObject, "Iterator result interface is not an object.", Appender_none); \
            THROW_IMPL(); \
        } \
    } while (0)
#define GET_NAME(checkpoint, base, atom, modeMetadata, destination, profile) \
    do { \
        JSValue found = performLLIntGetByID(BYTECODE_INDEX(checkpoint), codeBlock, globalObject, (base), (atom), &(modeMetadata)); \
        CHECK_EXCEPTION(); \
        PUT(destination, found); \
        PROFILE_VALUE(profile, found); \
        END(); \
    } while (0)

SLOW_PATH(llint_slow_path_iterator_open_get_next)
{
    BEGIN();
    JSValue iterator = OPERAND(0);
    REQUIRE_OBJECT(iterator);
    GET_NAME(OpIteratorOpen_getNext, iterator, JS_ATOM_next, METADATA(iterator_open, OpIteratorOpen_Metadata)->modeMetadata, 1, 7);
}
SLOW_PATH(llint_slow_path_async_iterator_open_get_next)
{
    BEGIN();
    JSValue iterator = OPERAND(0);
    REQUIRE_OBJECT(iterator);
    GET_NAME(OpAsyncIteratorOpen_getNext, iterator, JS_ATOM_next, METADATA(async_iterator_open, OpAsyncIteratorOpen_Metadata)->modeMetadata, 1, 7);
}
/// The value that the generator goes on with lies behind `this` in the frame of the call that is not made.
SLOW_PATH(llint_slow_path_async_iterator_next_with_driver)
{
    BEGIN();
    METADATA(async_iterator_next, OpAsyncIteratorNext_Metadata)->iterationMetadata.seenModes |= IterationMode_FastAsyncGenerator;
    JSValue resumeValue = bytecode.operands[4] ? ((const JSValue *)(const void *)callFrame)[(int64_t)CallFrame_thisArgumentOffset + 1 - (int64_t)bytecode.operands[5]] : ValueEmpty;
    RETURN(asyncIteratorNextWithDriver(globalObject, (JSObject *)JSValue_asCell(OPERAND(2)), (JSObject *)JSValue_asCell(OPERAND(3)), resumeValue));
}
/// The place of the value holds the result of `next` until its own value is there.
SLOW_PATH(llint_slow_path_iterator_next_get_done)
{
    BEGIN();
    JSValue iteratorReturn = OPERAND(1);
    REQUIRE_OBJECT(iteratorReturn);
    GET_NAME(OpIteratorNext_getDone, iteratorReturn, JS_ATOM_done, METADATA(iterator_next, OpIteratorNext_Metadata)->doneModeMetadata, 0, 7);
}
SLOW_PATH(llint_slow_path_iterator_next_get_value)
{
    BEGIN();
    if (JSValue_toBoolean(globalObject, OPERAND(0)))
        END();
    GET_NAME(OpIteratorNext_getValue, OPERAND(1), JS_ATOM_value, METADATA(iterator_next, OpIteratorNext_Metadata)->valueModeMetadata, 1, 8);
}
SLOW_PATH(llint_slow_path_get_hasInstance_from_instanceof)
{
    BEGIN();
    GET_NAME(OpInstanceof_getHasInstance, OPERAND(2), JS_ATOM_Symbol_hasInstance, METADATA(instanceof, OpInstanceof_Metadata)->hasInstanceModeMetadata, 3, 4);
}
SLOW_PATH(llint_slow_path_get_prototype_from_instanceof)
{
    BEGIN();
    GET_NAME(OpInstanceof_getPrototype, OPERAND(2), JS_ATOM_prototype, METADATA(instanceof, OpInstanceof_Metadata)->prototypeModeMetadata, 3, 5);
}
SLOW_PATH(llint_slow_path_instanceof_from_instanceof)
{
    BEGIN();
    RETURN_BOOLEAN(defaultHasInstance(globalObject, OPERAND(1), OPERAND(3)));
}

static UGPRPair sizeEnd(CallFrame *callFrame, const uint8_t *pc, VM *vm, uint32_t used, uint32_t length)
{
    CHECK_EXCEPTION();
    CallFrame *calleeFrame = calleeFrameForVarargs(callFrame, used, length + 1);
    VM_fields(vm)->varargsLength = length;
    return (UGPRPair){ (uintptr_t)pc, (uintptr_t)calleeFrame };
}
SLOW_PATH(llint_slow_path_size_frame_for_varargs)
{
    BEGIN();
    uint32_t used = (uint32_t)-bytecode.operands[4];
    return sizeEnd(callFrame, pc, vm, used, sizeFrameForVarargs(globalObject, callFrame, vm, OPERAND(3), used, (uint32_t)bytecode.operands[5]));
}
static const JSValue *spreadValues(const CallFrame *callFrame, int32_t argv) { return &((const JSValue *)(const void *)callFrame)[argv]; }
SLOW_PATH(llint_slow_path_size_frame_for_varargs_with_spread)
{
    BEGIN();
    uint32_t used = (uint32_t)-bytecode.operands[3];
    const BitVector *bits = &codeBlock->unlinkedCode->bitVectors[bytecode.operands[6]];
    return sizeEnd(callFrame, pc, vm, used, sizeFrameForVarargsWithSpread(globalObject, callFrame, vm, spreadValues(callFrame, bytecode.operands[4]), (uint32_t)bytecode.operands[5], bits, used));
}

/// The frame lies where the function above has put it: the same reckoning, since nothing between the two changes the number.
static UGPRPair varargsEnd(CallFrame *callFrame, const uint8_t *pc, VM *vm, CallFrame *calleeFrame, JSValue callee, CallLinkInfo *info)
{
    CHECK_EXCEPTION();
    calleeFrame->callee = callee;
    uint32_t count = calleeFrame->argumentCountIncludingThis;
    if (info->maxArgumentCountIncludingThisForVarargs < count)
        info->maxArgumentCountIncludingThisForVarargs = count > UINT8_MAX ? UINT8_MAX : (uint8_t)count;
    return (UGPRPair){ (uintptr_t)pc, (uintptr_t)calleeFrame };
}
#define VARARGS(name, Type) \
    SLOW_PATH(llint_slow_path_##name) \
    { \
        BEGIN(); \
        uint32_t length = VM_fields(vm)->varargsLength; \
        CallFrame *calleeFrame = calleeFrameForVarargs(callFrame, (uint32_t)-bytecode.operands[4], length + 1); \
        setupVarargsFrameAndSetThis(globalObject, calleeFrame, OPERAND(2), OPERAND(3), (uint32_t)bytecode.operands[5], length); \
        return varargsEnd(callFrame, pc, vm, calleeFrame, OPERAND(1), &METADATA(name, Type)->callLinkInfo); \
    }
VARARGS(call_varargs, OpCallVarargs_Metadata)
VARARGS(tail_call_varargs, OpCallVarargs_Metadata)
VARARGS(construct_varargs, OpCallVarargs_Metadata)
VARARGS(super_construct_varargs, OpSuperConstruct_Metadata)
SLOW_PATH(llint_slow_path_call_varargs_with_spread)
{
    BEGIN();
    uint32_t length = VM_fields(vm)->varargsLength;
    CallFrame *calleeFrame = calleeFrameForVarargs(callFrame, (uint32_t)-bytecode.operands[3], length + 1);
    setupVarargsFrameWithSpreadAndSetThis(calleeFrame, OPERAND(2), spreadValues(callFrame, bytecode.operands[4]), (uint32_t)bytecode.operands[5], &codeBlock->unlinkedCode->bitVectors[bytecode.operands[6]], length);
    return varargsEnd(callFrame, pc, vm, calleeFrame, OPERAND(1), &METADATA(call_varargs_with_spread, OpCallVarargs_Metadata)->callLinkInfo);
}

/// The second word is the result, or 0: then the frame is ready for an ordinary call.
SLOW_PATH(llint_slow_path_call_direct_eval)
{
    BEGIN();
    CallFrame *calleeFrame = (CallFrame *)(void *)((JSValue *)(void *)callFrame - bytecode.operands[3]);
    calleeFrame->argumentCountIncludingThis = (uint32_t)bytecode.operands[2];
    calleeFrame->callerFrame = callFrame;
    calleeFrame->callee = OPERAND(1);
    calleeFrame->returnPC = NULL;
    calleeFrame->codeBlock = NULL;
    JSValue result = Interpreter_directEval(calleeFrame, OPERAND(4), (JSScope *)(void *)JSValue_asCell(OPERAND(5)), codeBlock, BYTECODE_INDEX(0), (uint32_t)bytecode.operands[6]);
    VM_fields(vm)->topCallFrame = callFrame;
    CHECK_EXCEPTION();
    return (UGPRPair){ (uintptr_t)pc, result };
}
