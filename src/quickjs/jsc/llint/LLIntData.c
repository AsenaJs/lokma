/// The table of the interpreter's instructions and the addresses that other parts ask for, after llint/LLIntData.cpp and LLIntThunks.cpp (two-clause BSD).
#include "LowLevelInterpreter.h"

#define DECLARE(name, operands, metadata, checkpoints, tmps) LLIntHandler llint_op_##name##_narrow, llint_op_##name##_wide16, llint_op_##name##_wide32;
FOR_EACH_BYTECODE_ID(DECLARE)
#undef DECLARE
static void stop(LLINT_PARAMS)
{
    LLINT_UNUSED();
    __builtin_trap();
}
/// A prefix behind a prefix.
#define llint_op_wide16_wide16 stop
#define llint_op_wide16_wide32 stop
#define llint_op_wide32_wide16 stop
#define llint_op_wide32_wide32 stop
#define NARROW(name, operands, metadata, checkpoints, tmps) llint_op_##name##_narrow,
#define WIDE16(name, operands, metadata, checkpoints, tmps) llint_op_##name##_wide16,
#define WIDE32(name, operands, metadata, checkpoints, tmps) llint_op_##name##_wide32,
#define REST [numOpcodeIDs ... 255] = stop
LLIntHandler *const LLInt_opcodeMap[3][256] = { { FOR_EACH_BYTECODE_ID(NARROW) REST }, { FOR_EACH_BYTECODE_ID(WIDE16) REST }, { FOR_EACH_BYTECODE_ID(WIDE32) REST } };
const void *LLInt_defaultCallThunk = (const void *)llint_default_call_trampoline;

const void *LLInt_returnLocation(OpcodeID call, uint8_t width)
{
#define LOCATIONS(name) [op_##name] = { llint_op_##name##_return_location_narrow, llint_op_##name##_return_location_wide16, llint_op_##name##_return_location_wide32 },
    static const char *const locations[numOpcodeIDs][3] = { FOR_EACH_LLINT_CALL(LOCATIONS) FOR_EACH_LLINT_ACCESSOR(LOCATIONS) };
    const char *location = locations[call][width >> 1];
    if (!location)
        __builtin_trap();
    return location;
}

/// JavaScriptCore makes a jump in machine code for each, because its code may not call into the text of the program directly. Ours may, so these are the addresses themselves.
const void *LLInt_thunk(LLIntThunk which)
{
    switch (which) {
    case LLIntThunk_normalOSRExitTrampoline: return (const void *)llint_normal_osr_exit_trampoline;
    case LLIntThunk_checkpointOSRExitTrampoline: return (const void *)llint_checkpoint_osr_exit_trampoline;
    case LLIntThunk_checkpointOSRExitFromInlinedCallTrampoline: return (const void *)llint_checkpoint_osr_exit_from_inlined_call_trampoline;
    case LLIntThunk_arraySortComparatorReturnTrampoline: return (const void *)llint_array_sort_comparator_return_trampoline;
    case LLIntThunk_defaultCall: return (const void *)llint_default_call_trampoline;
    case LLIntThunk_virtualCall: return (const void *)llint_virtual_call_trampoline;
    case LLIntThunk_virtualConstruct: return (const void *)llint_virtual_construct_trampoline;
    case LLIntThunk_virtualTailCall: return (const void *)llint_virtual_tail_call_trampoline;
    case LLIntThunk_polymorphicCall: return (const void *)llint_polymorphic_normal_call_trampoline;
    case LLIntThunk_polymorphicClosureCall: return (const void *)llint_polymorphic_closure_call_trampoline;
    case LLIntThunk_functionForCallEntry: return (const void *)llint_function_for_call_prologue;
    case LLIntThunk_functionForConstructEntry: return (const void *)llint_function_for_construct_prologue;
    case LLIntThunk_functionForCallArityCheck: return (const void *)llint_function_for_call_arity_check;
    case LLIntThunk_functionForConstructArityCheck: return (const void *)llint_function_for_construct_arity_check;
    case LLIntThunk_programEntry: return (const void *)llint_program_prologue;
    case LLIntThunk_evalEntry: return (const void *)llint_eval_prologue;
    case LLIntThunk_moduleProgramEntry: return (const void *)llint_module_program_prologue;
    case LLIntThunk_loopOSREntryGate:
    case numberOfLLIntThunks: break;
    }
    __builtin_trap();
}
