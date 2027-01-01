/// WebKit JavaScriptCore 84806acd06f6 counterparts: llint/LLIntCLoop.cpp and LLIntCLoop.h (BSD-2-Clause).
#ifndef LOKMA_LLINT_CLOOP_H
#define LOKMA_LLINT_CLOOP_H
#include "bytecode.h"

/// The places that call. Merged code of DFG and FTL returns to them as if they had.
#define FOR_EACH_LLINT_CALL(OP) \
    OP(call) OP(call_ignore_result) OP(construct) OP(super_construct) OP(call_direct_eval) OP(call_varargs) OP(call_varargs_with_spread) OP(construct_varargs) \
    OP(super_construct_varargs) OP(iterator_open) OP(async_iterator_open) OP(iterator_next) OP(async_iterator_next)

/// Accessors: the interpreter calls them out of C. Only an exit goes to these places.
#define FOR_EACH_LLINT_ACCESSOR(OP) \
    OP(get_by_id) OP(get_by_id_direct) OP(get_length) OP(get_by_val) OP(get_private_name) OP(put_by_id) OP(put_by_val) OP(put_by_val_direct) OP(in_by_id) OP(in_by_val) \
    OP(instanceof) OP(enumerator_get_by_val) OP(enumerator_put_by_val) OP(enumerator_in_by_val)

#ifdef LOKMA_CLOOP
#include "CLoopStack.h"
#define FOR_EACH_CLOOP_STEP(OP) \
    OP(enter_traps) OP(enter_done) OP(ret) OP(catch_store) OP(catch_done) OP(tail_call) \
    OP(call_varargs) OP(construct_varargs) OP(super_construct_varargs) OP(call_varargs_with_spread) \
    OP(tail_call_varargs) OP(tail_call_varargs_begin) OP(call_direct_eval) \
    OP(instanceof_get_prototype) OP(instanceof_test) \
    OP(iterator_open_generic) OP(iterator_open_get_next) \
    OP(async_iterator_open_generic) OP(async_iterator_open_get_next) \
    OP(iterator_next_generic) OP(iterator_next_get_done) OP(iterator_next_get_value)

typedef enum CLoopOpcode {
    cloop_invalid_opcode = 1,
#define CLOOP_ENUM_BYTECODE(name, operands, metadata, checkpoints, tmps) \
    cloop_op_##name##_narrow, cloop_op_##name##_wide16, cloop_op_##name##_wide32,
    FOR_EACH_BYTECODE_ID(CLOOP_ENUM_BYTECODE)
#undef CLOOP_ENUM_BYTECODE
#define CLOOP_ENUM_CALL(name) \
    cloop_piece_##name##_narrow, cloop_piece_##name##_wide16, cloop_piece_##name##_wide32, \
    cloop_after_##name##_narrow, cloop_after_##name##_wide16, cloop_after_##name##_wide32, \
    cloop_op_##name##_return_location_narrow, cloop_op_##name##_return_location_wide16, cloop_op_##name##_return_location_wide32,
    FOR_EACH_LLINT_CALL(CLOOP_ENUM_CALL)
#undef CLOOP_ENUM_CALL
#define CLOOP_ENUM_ACCESSOR(name) \
    cloop_after_##name##_narrow, cloop_after_##name##_wide16, cloop_after_##name##_wide32, \
    cloop_op_##name##_return_location_narrow, cloop_op_##name##_return_location_wide16, cloop_op_##name##_return_location_wide32,
    FOR_EACH_LLINT_ACCESSOR(CLOOP_ENUM_ACCESSOR)
#undef CLOOP_ENUM_ACCESSOR
#define CLOOP_ENUM_STEP(name) \
    cloop_step_##name##_narrow, cloop_step_##name##_wide16, cloop_step_##name##_wide32,
    FOR_EACH_CLOOP_STEP(CLOOP_ENUM_STEP)
#undef CLOOP_ENUM_STEP
    cloop_piece_tail_call_narrow, cloop_piece_tail_call_wide16, cloop_piece_tail_call_wide32,
    cloop_catch_body_narrow, cloop_catch_body_wide16, cloop_catch_body_wide32,
    cloop_program_prologue, cloop_module_program_prologue, cloop_eval_prologue,
    cloop_function_for_call_prologue, cloop_function_for_construct_prologue,
    cloop_function_for_call_arity_check, cloop_function_for_construct_arity_check,
    cloop_function_initialization,
    cloop_do_return,
    cloop_vm_entry_return,
    cloop_handle_uncaught_exception,
    cloop_throw_from_slow_path_trampoline,
    cloop_throw_during_call_trampoline,
    cloop_call_slow_path,
    cloop_call_slow_path_then,
    cloop_call_varargs_frame,
    cloop_default_call_trampoline,
    cloop_virtual_call_trampoline,
    cloop_virtual_construct_trampoline,
    cloop_virtual_tail_call_trampoline,
    cloop_polymorphic_normal_call_trampoline,
    cloop_polymorphic_closure_call_trampoline,
    cloop_native_call_trampoline,
    cloop_native_construct_trampoline,
    cloop_get_host_call_return_value,
} CLoopOpcode;

static inline const void *CLoop_opcodePtr(CLoopOpcode opcode) { return (const void *)(uintptr_t)opcode; }

EncodedJSValue CLoop_execute(VM *vm, CLoopOpcode entryOpcode, CallFrame *initialFrame, CallFrame *entryFrame, CLoopOpcode returnOpcode);
#endif
#endif
