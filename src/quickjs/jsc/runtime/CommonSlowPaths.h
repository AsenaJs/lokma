/// The frame of every slow function of the instructions, after runtime/CommonSlowPaths.cpp and llint/LLIntSlowPaths.cpp (two-clause BSD).
///
///     SLOW_PATH(slow_path_sub)
///     {
///         BEGIN();
///         JSValue result = jsSub(globalObject, OPERAND(1), OPERAND(2));
///         CHECK_EXCEPTION();
///         RETURN(result);
///     }
///
/// An operand is named by its place in the letters of FOR_EACH_BYTECODE_ID, from 0. The function gives the address of its own instruction, and BRANCH the one that follows.
#ifndef LOKMA_COMMON_SLOW_PATHS_H
#define LOKMA_COMMON_SLOW_PATHS_H
#include "../llint/LowLevelInterpreter.h"
#include "OperatorsForCode.h"

/// fq2d and fd2q with the offset. A body may not call memcpy, which value.h does in a build with -ffreestanding.
LLINT_INLINE double LLInt_asDouble(EncodedJSValue v)
{
    double d;
    v -= DoubleEncodeOffset;
    __builtin_memcpy_inline(&d, &v, sizeof(d));
    return d;
}
LLINT_INLINE EncodedJSValue LLInt_fromDouble(double d)
{
    uint64_t bits;
    __builtin_memcpy_inline(&bits, &d, sizeof(bits));
    return bits + DoubleEncodeOffset;
}

#define SLOW_PATH(name) JIT_OPERATION_ATTRIBUTES UGPRPair name(CallFrame *callFrame, const uint8_t *pc)
#define BEGIN() \
    CodeBlock *codeBlock = callFrame->codeBlock; \
    JSGlobalObject *globalObject = codeBlock->globalObject; \
    VM *vm = codeBlock->vm; \
    VM_fields(vm)->topCallFrame = callFrame; \
    const JSInstruction bytecode = JSInstructionStream_at(codeBlock->instructionsRawPointer, (uint32_t)(pc - codeBlock->instructionsRawPointer)); \
    callFrame->callSiteIndex = (uint32_t)(pc - codeBlock->instructionsRawPointer); \
    (void)globalObject, (void)vm, (void)bytecode
#define OPERAND(index) SlowPath_value(callFrame, bytecode.operands[index])
#define END() return (UGPRPair){ (uintptr_t)pc, 0 }
#define THROW_IMPL() return (UGPRPair){ (uintptr_t)pc, LLInt_exceptionSignal }
#define CHECK_EXCEPTION() do { if (__builtin_expect(VM_fields(vm)->exception != NULL, 0)) THROW_IMPL(); } while (0)
#define STORE(value) (((JSValue *)(void *)callFrame)[bytecode.operands[0]] = (value))
#define RETURN(value) do { JSValue slowPathResult = (value); CHECK_EXCEPTION(); STORE(slowPathResult); END(); } while (0)
#define RETURN_BOOLEAN(value) do { int slowPathAnswer = (value); CHECK_EXCEPTION(); STORE(slowPathAnswer ? ValueTrue : ValueFalse); END(); } while (0)
/// `index`: the operand with the number of the value profile.
#define PROFILE_VALUE(index, value) LLInt_valueProfile(codeBlock->metadata, (uint32_t)bytecode.operands[index], (value))
#define RETURN_PROFILED(index, value) do { JSValue slowPathResult = (value); CHECK_EXCEPTION(); STORE(slowPathResult); PROFILE_VALUE(index, slowPathResult); END(); } while (0)
/// The last operand is the distance.
#define BRANCH(condition) \
    do { \
        bool slowPathCondition = (condition); \
        CHECK_EXCEPTION(); \
        uint32_t slowPathOffset = (uint32_t)(pc - codeBlock->instructionsRawPointer); \
        pc += slowPathCondition ? UnlinkedCodeBlock_jumpOffset(codeBlock->unlinkedCode, slowPathOffset, &bytecode) : (int32_t)bytecode.size; \
        END(); \
    } while (0)
static inline JSValue SlowPath_value(const CallFrame *callFrame, int32_t index)
{
    if (VirtualRegister_isConstant(index))
        return callFrame->codeBlock->constantRegisters[VirtualRegister_toConstantIndex(index)];
    return ((const JSValue *)(const void *)callFrame)[index];
}

#define FOR_EACH_SLOW_PATH_OF_NUMBERS(OP) \
    OP(slow_path_add) OP(slow_path_sub) OP(slow_path_mul) OP(slow_path_div) OP(slow_path_mod) OP(slow_path_pow) OP(slow_path_inc) OP(slow_path_dec) OP(slow_path_negate) OP(slow_path_bitnot) \
    OP(slow_path_unsigned) OP(slow_path_lshift) OP(slow_path_rshift) OP(slow_path_urshift) OP(slow_path_bitand) OP(slow_path_bitor) OP(slow_path_bitxor) OP(slow_path_eq) OP(slow_path_neq) \
    OP(slow_path_stricteq) OP(slow_path_nstricteq) OP(llint_slow_path_less) OP(llint_slow_path_lesseq) OP(llint_slow_path_greater) OP(llint_slow_path_greatereq) OP(llint_slow_path_jless) \
    OP(llint_slow_path_jlesseq) OP(llint_slow_path_jgreater) OP(llint_slow_path_jgreatereq) OP(llint_slow_path_jnless) OP(llint_slow_path_jnlesseq) OP(llint_slow_path_jngreater) \
    OP(llint_slow_path_jngreatereq) OP(llint_slow_path_jeq) OP(llint_slow_path_jneq) OP(llint_slow_path_jstricteq) OP(llint_slow_path_jnstricteq)
#define FOR_EACH_SLOW_PATH_OF_KINDS(OP) \
    OP(slow_path_to_this) OP(slow_path_check_tdz) OP(slow_path_not) OP(slow_path_to_string) OP(slow_path_to_number) OP(slow_path_to_numeric) OP(slow_path_to_object) OP(slow_path_to_primitive) \
    OP(slow_path_to_property_key) OP(slow_path_to_property_key_or_number) OP(slow_path_typeof) OP(slow_path_typeof_is_object) OP(slow_path_typeof_is_function) OP(slow_path_is_callable) \
    OP(slow_path_is_constructor) OP(slow_path_strcat) OP(slow_path_unreachable) OP(slow_path_throw_static_error) OP(llint_slow_path_jtrue) OP(llint_slow_path_jfalse) \
    OP(llint_slow_path_switch_imm) OP(llint_slow_path_switch_char) OP(llint_slow_path_switch_string) OP(llint_slow_path_throw)
#define LOKMA_SLOW_PATH(name) SlowPathFunction name;
FOR_EACH_SLOW_PATH_OF_NUMBERS(LOKMA_SLOW_PATH)
FOR_EACH_SLOW_PATH_OF_KINDS(LOKMA_SLOW_PATH)
#undef LOKMA_SLOW_PATH
#endif
