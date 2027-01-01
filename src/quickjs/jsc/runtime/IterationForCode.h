/// The slow functions of calls with a list, `super`, direct eval, instanceof and iteration, after runtime/CommonSlowPaths.cpp and llint/LLIntSlowPaths.cpp (two-clause BSD).
#ifndef LOKMA_ITERATION_FOR_CODE_H
#define LOKMA_ITERATION_FOR_CODE_H
#include "CommonSlowPaths.h"
#include "IteratorOperations.h"
#include "PropertiesForCode.h"

/// Checkpoints of async_iterator_open; those of the others are in PropertiesForCode.h.
enum { OpAsyncIteratorOpen_symbolCall, OpAsyncIteratorOpen_getNext };

/// Wanted from the executables: eval() of interpreter/Interpreter.cpp. `calleeFrame` has its callee and its arguments. ValueEmpty without an exception: the callee is not the eval of the realm.
JSValue Interpreter_directEval(CallFrame *calleeFrame, JSValue thisValue, JSScope *callerScopeChain, CodeBlock *callerBaselineCodeBlock, BytecodeIndex bytecodeIndex, uint32_t lexicallyScopedFeatures);

#define FOR_EACH_SLOW_PATH_OF_ITERATION(OP) \
    OP(iterator_open_try_fast) OP(iterator_next_try_fast) OP(iterator_next_fast_array) OP(iterator_next_fast_string) OP(slow_path_iterator_close_check) \
    OP(async_iterator_open_try_fast) OP(llint_slow_path_async_iterator_open_get_next) OP(llint_slow_path_async_iterator_next_with_driver) \
    OP(llint_slow_path_iterator_open_get_next) OP(llint_slow_path_iterator_next_get_done) OP(llint_slow_path_iterator_next_get_value) \
    OP(llint_slow_path_get_hasInstance_from_instanceof) OP(llint_slow_path_get_prototype_from_instanceof) OP(llint_slow_path_instanceof_from_instanceof) \
    OP(slow_path_throw_static_error_from_instanceof) OP(slow_path_instanceof_custom_from_instanceof) \
    OP(llint_slow_path_size_frame_for_varargs) OP(llint_slow_path_size_frame_for_varargs_with_spread) OP(llint_slow_path_call_varargs) OP(llint_slow_path_call_varargs_with_spread) \
    OP(llint_slow_path_tail_call_varargs) OP(llint_slow_path_construct_varargs) OP(llint_slow_path_super_construct_varargs) OP(llint_slow_path_call_direct_eval)
#define LOKMA_SLOW_PATH(name) SlowPathFunction name;
FOR_EACH_SLOW_PATH_OF_ITERATION(LOKMA_SLOW_PATH)
#undef LOKMA_SLOW_PATH
#endif
