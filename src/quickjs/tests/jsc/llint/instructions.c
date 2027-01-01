/// Minimal instruction handlers for the frame protocol fixture.
#include "../../../jsc/llint/LowLevelInterpreter.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "../../tests/jsc/llint/instructions.c"
SlowPathFunction test_get_by_id, test_get_done, test_get_value, test_throw, test_size_varargs, test_fill_varargs;
#include "../../../jsc/llint/LLIntWidths.h"
#else
LLINT_OP(mov) { LLINT_RETURN(mov, 0, LLINT_VALUE(1)); }
LLINT_OP(add)
{
    EncodedJSValue a = LLINT_VALUE(1), b = LLINT_VALUE(2);
    LLINT_RETURN(add, 0, numberTag | (uint32_t)((uint32_t)a + (uint32_t)b));
}
LLINT_OP(jmp) { LLINT_JUMP_TARGET(0); }
LLINT_OP(throw) { LLINT_SLOW(throw, test_throw); }
LLINT_OP(get_by_id) { LLINT_SLOW(get_by_id, test_get_by_id); }
LLINT_AFTER_CALL(get_by_id) { LLINT_RETURN_PROFILED(get_by_id, 0, 3, t0); }

#define ACCESSOR(name) LLINT_AFTER_CALL(name) { LLINT_RETURN(name, 0, t0); }
ACCESSOR(get_by_id_direct) ACCESSOR(get_length) ACCESSOR(get_by_val) ACCESSOR(get_private_name) ACCESSOR(in_by_id) ACCESSOR(in_by_val) ACCESSOR(instanceof) ACCESSOR(enumerator_get_by_val)
ACCESSOR(enumerator_in_by_val) ACCESSOR(put_by_id) ACCESSOR(put_by_val) ACCESSOR(put_by_val_direct) ACCESSOR(enumerator_put_by_val)
#undef ACCESSOR

LLINT_DECLARE_STEP(get_value);
LLINT_DECLARE_STEP(iterator_done);
LLINT_OP(iterator_next)
{
    OpIteratorNext_Metadata *metadata = LLINT_METADATA(iterator_next, OpIteratorNext_Metadata);
    metadata->iterationMetadata.seenModes |= IterationMode_Generic;
    LLINT_CALL(iterator_next, &metadata->callLinkInfo, LLINT_VALUE(3), LLINT_GETU(5), 1);
}
LLINT_AFTER_CALL(iterator_next)
{
    LLINT_PROFILE(6, t0);
    LLINT_REGISTER(1) = t0;
    LLINT_SLOW_THEN(test_get_done, LLINT_STEP(get_value));
}
LLINT_DEFINE_STEP(get_value) { LLINT_SLOW_THEN(test_get_value, LLINT_STEP(iterator_done)); }
LLINT_DEFINE_STEP(iterator_done) { LLINT_DISPATCH(iterator_next); }

LLINT_DECLARE_STEP(varargs_linked);
LLINT_OP(call_varargs) { LLINT_SLOW_FRAME(test_size_varargs, test_fill_varargs, LLINT_STEP(varargs_linked)); }
LLINT_DEFINE_STEP(varargs_linked)
{
    CallFrame *frame = (CallFrame *)(uintptr_t)t0;
    frame->callee = LLINT_VALUE(1);
    LLINT_INVOKE(call_varargs, &LLINT_METADATA(call_varargs, OpCallVarargs_Metadata)->callLinkInfo, frame);
}
LLINT_AFTER_CALL(call_varargs) { LLINT_RETURN_PROFILED(call_varargs, 0, 6, t0); }
#endif
