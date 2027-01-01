/// The library's Atomics for the operations of compiled code (dfg/DFGOperationsArrays.c). In the unit of the engine: the three functions are static there.
JSValue Atomics_op(JSContext *ctx, int argc, JSValue *argv, int op) { return js_atomics_op(ctx, JS_UNDEFINED, argc, argv, op); }
JSValue Atomics_store(JSContext *ctx, int argc, JSValue *argv) { return js_atomics_store(ctx, JS_UNDEFINED, argc, argv); }
JSValue Atomics_isLockFree(JSContext *ctx, int argc, JSValue *argv) { return js_atomics_isLockFree(ctx, JS_UNDEFINED, argc, argv); }
_Static_assert(ATOMICS_OP_ADD == 0 && ATOMICS_OP_AND == 1 && ATOMICS_OP_OR == 2 && ATOMICS_OP_SUB == 3 && ATOMICS_OP_XOR == 4 && ATOMICS_OP_EXCHANGE == 5 && ATOMICS_OP_COMPARE_EXCHANGE == 6 && ATOMICS_OP_LOAD == 7,
    "the order that DFGOperationsArrays.c has");
