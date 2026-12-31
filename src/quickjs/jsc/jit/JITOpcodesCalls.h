/// Our own declarations for the port.
/// Calls and iteration: which of the instructions of JITCall.c are written, and how. Held by Baseline's access; JITOpcodeList.h puts the lists together. Whoever writes an instruction takes it out of ..._MISSING.
#ifndef LOKMA_JIT_OPCODES_CALLS_H
#define LOKMA_JIT_OPCODES_CALLS_H
#define JIT_CALLS_EMIT(V) V(call) V(call_ignore_result) V(construct) V(super_construct) V(tail_call) V(call_varargs) V(construct_varargs) V(super_construct_varargs) V(call_varargs_with_spread) V(tail_call_varargs) V(iterator_close_check) V(async_iterator_next)
#define JIT_CALLS_EMIT_WITH_SLOW(V) V(call_direct_eval) V(iterator_open) V(async_iterator_open) V(iterator_next)
#define JIT_CALLS_EMIT_WITH_SLOW_PATH(V)
#define JIT_CALLS_SLOW_PATH_ONLY(V)
#define JIT_CALLS_MISSING(V)
#endif
