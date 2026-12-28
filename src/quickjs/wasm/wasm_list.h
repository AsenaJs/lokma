/// The operations of wasm_ops.h and wasm_vector_ops.h, in the order of their numbers.
#include "wasm_vector_list.h"

#define WASM_COMPARES_SS(X, bits) X(eq##bits) X(ne##bits) X(lt_s##bits) X(lt_u##bits) X(le_s##bits) X(le_u##bits)
#define WASM_COMPARES_SI(X, bits) X(eq##bits##_i) X(ne##bits##_i) X(lt_s##bits##_i) X(lt_u##bits##_i) X(le_s##bits##_i) X(le_u##bits##_i) \
    X(gt_s##bits##_i) X(gt_u##bits##_i) X(ge_s##bits##_i) X(ge_u##bits##_i)
#define WASM_JUMPS_SS(X, bits) X(jeq##bits) X(jne##bits) X(jlt_s##bits) X(jlt_u##bits) X(jle_s##bits) X(jle_u##bits)
#define WASM_JUMPS_SI(X, bits) X(jeq##bits##_i) X(jne##bits##_i) X(jlt_s##bits##_i) X(jlt_u##bits##_i) X(jle_s##bits##_i) X(jle_u##bits##_i) \
    X(jgt_s##bits##_i) X(jgt_u##bits##_i) X(jge_s##bits##_i) X(jge_u##bits##_i)
#define WASM_INTEGERS(X, bits) X(add##bits) X(sub##bits) X(mul##bits) X(and##bits) X(or##bits) X(xor##bits) X(shl##bits) X(shr_s##bits) X(shr_u##bits) \
    X(rotl##bits) X(rotr##bits) X(div_s##bits) X(div_u##bits) X(rem_s##bits) X(rem_u##bits) \
    X(add##bits##_i) X(mul##bits##_i) X(and##bits##_i) X(or##bits##_i) X(xor##bits##_i) X(shl##bits##_i) X(shr_s##bits##_i) X(shr_u##bits##_i) X(rotl##bits##_i) \
    X(clz##bits) X(ctz##bits) X(popcnt##bits) X(eqz##bits) X(extend8_##bits) X(extend16_##bits)
#define WASM_FLOATS(X, bits) X(fadd##bits) X(fsub##bits) X(fmul##bits) X(fdiv##bits) X(fmin##bits) X(fmax##bits) X(fcopysign##bits) \
    X(fabs##bits) X(fneg##bits) X(fceil##bits) X(ffloor##bits) X(ftrunc##bits) X(fnearest##bits) X(fsqrt##bits) \
    X(feq##bits) X(fne##bits) X(flt##bits) X(fle##bits)
#define WASM_TRUNCS(X, prefix) X(prefix##32_s_f32) X(prefix##32_u_f32) X(prefix##32_s_f64) X(prefix##32_u_f64) \
    X(prefix##64_s_f32) X(prefix##64_u_f32) X(prefix##64_s_f64) X(prefix##64_u_f64)

#define WASM_OPS(X) \
    X(exit) X(unreachable) X(move) X(moves) X(const32) X(const32s) X(const64) X(select) \
    X(jump) X(jnz) X(jz) X(jump_table) X(ret) X(ret1) X(retn) \
    X(call) X(call_link) X(call_indirect) X(work) \
    X(global_get) X(global_set) X(cell_get) X(cell_set) \
    X(address) X(load8_u) X(load16_u) X(load32) X(load64) X(load8_s32) X(load16_s32) X(load8_s64) X(load16_s64) X(load32_s64) \
    X(store8) X(store16) X(store32) X(store64) X(memory_size) \
    WASM_COMPARES_SS(X, 32) WASM_COMPARES_SI(X, 32) WASM_COMPARES_SS(X, 64) WASM_COMPARES_SI(X, 64) \
    WASM_JUMPS_SS(X, 32) WASM_JUMPS_SI(X, 32) WASM_JUMPS_SS(X, 64) WASM_JUMPS_SI(X, 64) \
    WASM_INTEGERS(X, 32) WASM_INTEGERS(X, 64) X(extend32_64) X(wrap) \
    WASM_FLOATS(X, 32) WASM_FLOATS(X, 64) \
    WASM_TRUNCS(X, trunc) WASM_TRUNCS(X, sat) \
    X(convert_s32_f32) X(convert_u32_f32) X(convert_s64_f32) X(convert_u64_f32) \
    X(convert_s32_f64) X(convert_u32_f64) X(convert_s64_f64) X(convert_u64_f64) X(demote) X(promote) \
    X(move128) X(select128) X(cell_get128) X(cell_set128) WASM_VECTORS(WASM_NAME_OF_VECTOR)

typedef enum WasmOp {
#define X(name) WASM_OP_##name,
#define WASM_NAME_OF_VECTOR(number, name, kind, type, lanes) WASM_OP_v_##name,
    WASM_OPS(X)
#undef WASM_NAME_OF_VECTOR
#undef X
    WASM_OP_COUNT,
} WasmOp;

/// The works that the operation `work` calls. Their operands lie side by side from slot `a` on, and the result goes there.
#define WASM_WORKS(X) \
    X(memory_grow) X(memory_fill) X(memory_copy) X(memory_init) X(data_drop) \
    X(table_get) X(table_set) X(table_size) X(table_grow) X(table_fill) X(table_copy) X(table_init) X(elem_drop) \
    X(ref_func) X(ref_get) X(ref_set)

typedef enum WasmWork {
#define X(name) WASM_WORK_##name,
    WASM_WORKS(X)
#undef X
    WASM_WORK_COUNT,
} WasmWork;
