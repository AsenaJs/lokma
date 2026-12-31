/// Our own declarations for the port.
/// Which instruction of Baseline is written, and how. Every instruction of bytecode.h stands in exactly one list: a missing one is a warning in JIT.c, a second place an error.
/// Whoever writes an instruction takes it out of FOR_EACH_JIT_MISSING and puts it into the list that fits.
#ifndef LOKMA_JIT_OPCODE_LIST_H
#define LOKMA_JIT_OPCODE_LIST_H
#include "JITOpcodesArithmetic.h"
#include "JITOpcodesAccess.h"

/// JIT_emit_op_x alone.
#define FOR_EACH_JIT_EMIT(V) \
    V(mov) V(jmp) V(ret) V(nop) V(throw) V(catch) V(get_scope) V(get_parent_scope) V(argument_count) V(get_argument) V(identity_with_profile) \
    V(is_empty) V(is_undefined_or_null) V(is_boolean) V(is_number) V(is_cell_with_type) V(is_object) V(has_structure_with_flags) V(jundefined_or_null) V(jnundefined_or_null) V(jtrue) V(jfalse) V(switch_imm) V(switch_char) V(switch_string) V(typeof_is_undefined) V(set_function_name) V(new_array) V(new_array_with_size) V(new_func) V(new_func_exp) V(new_generator_func) V(new_generator_func_exp) V(new_async_func) V(new_async_func_exp) V(new_async_generator_func) V(new_async_generator_func_exp) V(new_reg_exp) V(create_lexical_environment) V(create_direct_arguments) V(create_scoped_arguments) V(create_cloned_arguments) V(save_generator_locals) V(restore_generator_locals) V(get_internal_field) V(put_internal_field) V(get_property_enumerator) \
    JIT_ARITHMETIC_EMIT(V) JIT_ACCESS_EMIT(V)

/// JIT_emit_op_x and JIT_emitSlow_op_x.
#define FOR_EACH_JIT_EMIT_WITH_SLOW(V) V(enter) V(loop_hint) V(check_traps) V(new_object) JIT_ARITHMETIC_EMIT_WITH_SLOW(V) JIT_ACCESS_EMIT_WITH_SLOW(V)

/// JIT_emit_op_x, and as its slow way slow_path_x by the shared stub.
#define FOR_EACH_JIT_EMIT_WITH_SLOW_PATH(V) V(not) V(check_tdz) V(to_primitive) V(to_property_key) V(to_property_key_or_number) V(to_string) V(typeof_is_object) V(typeof_is_function) V(to_object) V(to_this) V(create_this) V(get_prototype_of) \
    JIT_ARITHMETIC_EMIT_WITH_SLOW_PATH(V) JIT_ACCESS_EMIT_WITH_SLOW_PATH(V)

/// slow_path_x by the shared stub, nothing else.
#define FOR_EACH_JIT_SLOW_PATH_ONLY(V) V(is_callable) V(is_constructor) V(typeof) V(strcat) V(unreachable) V(throw_static_error) V(new_array_buffer) V(new_array_with_spread) V(new_array_with_species) V(spread) V(create_rest) V(create_promise) V(new_promise) V(create_generator) V(create_async_generator) V(new_async_function_generator) V(push_with_scope) V(resolve_scope_for_hoisting_func_decl_in_eval) JIT_ARITHMETIC_SLOW_PATH_ONLY(V) JIT_ACCESS_SLOW_PATH_ONLY(V)

/// V(instruction, part that writes it)
#define FOR_EACH_JIT_MISSING(V) \
    JIT_ARITHMETIC_MISSING(V) JIT_ACCESS_MISSING(V)

/// Never in finished bytecode: the prefixes are part of the instruction behind them, `yield` is gone after the generator.
#define FOR_EACH_JIT_NOT_IN_BYTECODE(V) V(wide16) V(wide32) V(yield)
#endif
