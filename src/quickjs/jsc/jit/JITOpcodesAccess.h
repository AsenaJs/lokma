/// Our own list: which of the instructions of Baseline's access are written, and how. Held by Baseline's access; JITOpcodeList.h puts the lists together. Whoever writes an instruction takes it out of ..._MISSING.
/// Calls and iterators have a list of their own, JITOpcodesCalls.h (Baseline's calls). Where that file is not there they are all missing.
#ifndef LOKMA_JIT_OPCODES_ACCESS_H
#define LOKMA_JIT_OPCODES_ACCESS_H
#if __has_include("JITOpcodesCalls.h")
#include "JITOpcodesCalls.h"
#else
#define JIT_CALLS_EMIT(V)
#define JIT_CALLS_EMIT_WITH_SLOW(V)
#define JIT_CALLS_EMIT_WITH_SLOW_PATH(V)
#define JIT_CALLS_SLOW_PATH_ONLY(V)
#define JIT_CALLS_MISSING(V) \
    V(call, "Baseline's calls") V(call_ignore_result, "Baseline's calls") V(tail_call, "Baseline's calls") V(construct, "Baseline's calls") V(super_construct, "Baseline's calls") V(call_direct_eval, "Baseline's calls") V(call_varargs, "Baseline's calls") \
    V(call_varargs_with_spread, "Baseline's calls") V(tail_call_varargs, "Baseline's calls") V(construct_varargs, "Baseline's calls") V(super_construct_varargs, "Baseline's calls") V(iterator_open, "Baseline's calls") \
    V(iterator_next, "Baseline's calls") V(iterator_close_check, "Baseline's calls") V(async_iterator_open, "Baseline's calls") V(async_iterator_next, "Baseline's calls")
#endif

#define JIT_ACCESS_EMIT(V) V(put_getter_by_id) V(put_setter_by_id) V(put_getter_setter_by_id) V(put_getter_by_val) V(put_setter_by_val) V(get_from_arguments) V(put_to_arguments) V(enumerator_next) V(enumerator_in_by_val) V(enumerator_has_own_property) JIT_CALLS_EMIT(V)
#define JIT_ACCESS_EMIT_WITH_SLOW(V) \
    V(get_by_id) V(get_by_id_direct) V(get_by_id_with_this) V(get_length) V(get_by_val) V(get_by_val_with_this) V(get_private_name) V(put_by_id) V(put_by_val) V(put_by_val_direct) \
    V(put_private_name) V(in_by_id) V(in_by_val) V(has_private_name) V(has_private_brand) V(set_private_brand) V(check_private_brand) V(del_by_id) V(del_by_val) \
    V(resolve_scope) V(get_from_scope) V(put_to_scope) V(enumerator_get_by_val) V(enumerator_put_by_val) V(instanceof) JIT_CALLS_EMIT_WITH_SLOW(V)
#define JIT_ACCESS_EMIT_WITH_SLOW_PATH(V) JIT_CALLS_EMIT_WITH_SLOW_PATH(V)
#define JIT_ACCESS_SLOW_PATH_ONLY(V) V(put_by_id_with_this) V(put_by_val_with_this) V(define_data_property) V(define_accessor_property) JIT_CALLS_SLOW_PATH_ONLY(V)
#define JIT_ACCESS_MISSING(V) JIT_CALLS_MISSING(V)
#endif
