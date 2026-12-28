/// The operations, written once. An operand is read from the word that names it; for ready machine code the same lines can be compiled
/// with unknown addresses in the place of `A`, `B`, `D` and `N`.

#define A ((uint16_t)(w >> 16))
#define B ((uint16_t)(w >> 32))
#define D ((uint16_t)(w >> 48))
#define N ((int32_t)(w >> 32))
#define BI ((int16_t)(w >> 32))
#define DI ((int16_t)(w >> 48))
#define X1 (ip[1])
#define S(slot) (fp[slot])
#define A32 ((uint32_t)S(A))
#define B32 ((uint32_t)S(B))
#define SET(value) (S(D) = (value))
#define SET32(value) (S(D) = (uint32_t)(value))
#define F32(slot) wasm_f32(S(slot))
#define F64(slot) wasm_f64(S(slot))
#define SETF32(value) (S(D) = wasm_bits32(value))
#define SETF64(value) (S(D) = wasm_bits64(value))

#define OP(name) static WASM_CC int wasm_op_##name(WASM_PARAMS)
#define GO __attribute__((musttail)) return wasm_table[(uint16_t)w](ip, fp, mem, size, in, run, w)
#define SKIP(words) do { ip += (words); w = *ip; GO; } while (0)
#define NEXT SKIP(1)
/// Counts one step and asks the host from time to time whether the script has to stop. What it does then may make the memory larger.
#define ASK do { \
        if (unlikely(--in->ctx->interrupt_counter <= 0)) { \
            if (js_counter_is_out(in->ctx)) return -1; \
            RELOAD; \
        } \
    } while (0)
/// A jump backwards asks.
#define JUMP(distance) do { \
        intptr_t distance_ = (distance); \
        if (distance_ <= 0) ASK; \
        SKIP(distance_); \
    } while (0)
#define TRAP(what) return wasm_trap(in, what)
#define RELOAD do { mem = in->memory->data; size = in->memory->size; } while (0)

OP(exit) { return 0; }
OP(unreachable) { TRAP(WASM_UNREACHABLE); }
OP(move) { SET(S(A)); NEXT; }
/// `D` slots side by side go down, from `a` to `b`.
OP(moves) { const uint64_t *from = fp + A; uint64_t *to = fp + B; for (uint32_t i = 0, count = D; i < count; i++) to[i] = from[i]; NEXT; }
OP(const32) { S(A) = (uint32_t)N; NEXT; }
OP(const32s) { S(A) = (int64_t)N; NEXT; }
OP(const64) { S(A) = X1; SKIP(2); }
OP(select) { SET((uint32_t)S(X1) ? S(A) : S(B)); SKIP(2); }

OP(jump) { JUMP(N); }
OP(jnz) { if (A32) JUMP(N); NEXT; }
OP(jz) { if (!A32) JUMP(N); NEXT; }
/// Behind the word lie `N` + 1 distances of 32 bits, the last one for every number that has none.
OP(jump_table) { uint32_t i = A32; if (i > (uint32_t)N) i = N; JUMP(((const int32_t *)(ip + 1))[i]); }

OP(ret) { uint64_t *from = fp + A; ip = (const uint64_t *)(uintptr_t)from[0]; fp = (uint64_t *)(uintptr_t)from[1]; w = *ip; GO; }
OP(ret1) { uint64_t *from = fp + A, value = S(B); ip = (const uint64_t *)(uintptr_t)from[0]; uint64_t *to = fp; fp = (uint64_t *)(uintptr_t)from[1]; to[0] = value; w = *ip; GO; }
OP(retn) {
    uint64_t *from = fp + A, *to = fp, *values = fp + B;
    uint32_t count = D;
    ip = (const uint64_t *)(uintptr_t)from[0];
    fp = (uint64_t *)(uintptr_t)from[1];
    for (uint32_t i = 0; i < count; i++) to[i] = values[i];
    w = *ip;
    GO;
}

/// Goes on in the function `def` of this instance, whose frame begins at `callee`. `words` is the length of the calling operation.
#define ENTER(def, callee, words) do { \
        const WasmFuncDef *def_ = (def); \
        uint64_t *callee_ = (callee), *record_ = callee_ + def_->locals; \
        for (uint64_t *local_ = callee_ + def_->params; local_ < record_; local_++) *local_ = 0; \
        record_[0] = (uintptr_t)(ip + (words)); \
        record_[1] = (uintptr_t)fp; \
        fp = callee_; \
        ip = in->code + def_->start; \
        w = *ip; \
        GO; \
    } while (0)

OP(call) {
    const WasmFuncDef *def = in->defs + (uint32_t)N;
    ASK;
    if (unlikely(def->frame > (size_t)(run->end - (fp + A)))) {
        if (wasm_run(in, def, fp + A, NULL)) return -1;
        RELOAD;
        NEXT;
    }
    ENTER(def, fp + A, 1);
}
OP(call_link) {
    if (wasm_call_link(in, in->links + (uint32_t)N, (uint32_t)N, fp + A)) return -1;
    RELOAD;
    NEXT;
}
OP(call_indirect) {
    const WasmTable *table = in->tables[D];
    uint32_t i = B32;
    if (unlikely(i >= table->count)) TRAP(WASM_NO_ENTRY);
    WasmFunc *func = table->u.funcs[i];
    if (unlikely(!func)) TRAP(WASM_WRONG_TYPE);
    if (likely(func->in == in)) {
        const WasmFuncDef *def = in->defs + func->index;
        if (unlikely(def->type != (uint32_t)X1)) TRAP(WASM_WRONG_TYPE);
        if (likely(def->start != WASM_NONE) && likely(def->frame <= (size_t)(run->end - (fp + A)))) {
            ASK;
            ENTER(def, fp + A, 2);
        }
    } else if (!wasm_same_type(in->module, (uint32_t)X1, func->in->module, func->in->defs[func->index].type)) {
        TRAP(WASM_WRONG_TYPE);
    }
    if (wasm_call_func(in, func, fp + A)) return -1;
    RELOAD;
    SKIP(2);
}
/// `D` is the number of the work, `B` and the second word say on what.
OP(work) { if (wasm_works[D](in, fp + A, B, X1)) return -1; RELOAD; SKIP(2); }

OP(global_get) { S(A) = in->globals[(uint32_t)N]; NEXT; }
OP(global_set) { in->globals[(uint32_t)N] = S(A); NEXT; }
OP(cell_get) { S(A) = ((const WasmGlobal *)(uintptr_t)in->globals[(uint32_t)N])->u.number.bits; NEXT; }
OP(cell_set) { ((WasmGlobal *)(uintptr_t)in->globals[(uint32_t)N])->u.number.bits = S(A); NEXT; }

/// An address with a distance that has no room in a field. The sum has up to 33 bits and is a slot like any other.
OP(address) { SET(S(A) + X1); SKIP(2); }
#define LOAD(name, type, give) OP(name) { \
        uint64_t at = S(A) + B; \
        type value; \
        if (unlikely(at + sizeof(value) > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS); \
        value = wasm_read_##type(mem + at); \
        SET(give value); \
        NEXT; \
    }
#define STORE(name, type) OP(name) { \
        uint64_t at = S(A) + D; \
        if (unlikely(at + sizeof(type) > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS); \
        wasm_write_##type(mem + at, (type)S(B)); \
        NEXT; \
    }
LOAD(load8_u, uint8_t, )
LOAD(load16_u, uint16_t, )
LOAD(load32, uint32_t, )
LOAD(load64, uint64_t, )
LOAD(load8_s32, uint8_t, (uint32_t)(int8_t))
LOAD(load16_s32, uint16_t, (uint32_t)(int16_t))
LOAD(load8_s64, uint8_t, (int64_t)(int8_t))
LOAD(load16_s64, uint16_t, (int64_t)(int16_t))
LOAD(load32_s64, uint32_t, (int64_t)(int32_t))
STORE(store8, uint8_t)
STORE(store16, uint16_t)
STORE(store32, uint32_t)
STORE(store64, uint64_t)
OP(memory_size) { S(A) = size / WASM_PAGE; NEXT; }

#define COMPARE_SS(name, type, sign) \
    OP(name) { SET((type)S(A) sign (type)S(B)); NEXT; } \
    OP(j##name) { if ((type)S(A) sign (type)S(B)) JUMP(DI); NEXT; }
#define COMPARE_SI(name, type, sign) \
    OP(name) { SET((type)S(A) sign (type)(int64_t)BI); NEXT; } \
    OP(j##name) { if ((type)S(A) sign (type)(int64_t)BI) JUMP(DI); NEXT; }
#define COMPARES(bits) \
    COMPARE_SS(eq##bits, uint##bits##_t, ==) COMPARE_SS(ne##bits, uint##bits##_t, !=) \
    COMPARE_SS(lt_s##bits, int##bits##_t, <) COMPARE_SS(lt_u##bits, uint##bits##_t, <) \
    COMPARE_SS(le_s##bits, int##bits##_t, <=) COMPARE_SS(le_u##bits, uint##bits##_t, <=) \
    COMPARE_SI(eq##bits##_i, uint##bits##_t, ==) COMPARE_SI(ne##bits##_i, uint##bits##_t, !=) \
    COMPARE_SI(lt_s##bits##_i, int##bits##_t, <) COMPARE_SI(lt_u##bits##_i, uint##bits##_t, <) \
    COMPARE_SI(le_s##bits##_i, int##bits##_t, <=) COMPARE_SI(le_u##bits##_i, uint##bits##_t, <=) \
    COMPARE_SI(gt_s##bits##_i, int##bits##_t, >) COMPARE_SI(gt_u##bits##_i, uint##bits##_t, >) \
    COMPARE_SI(ge_s##bits##_i, int##bits##_t, >=) COMPARE_SI(ge_u##bits##_i, uint##bits##_t, >=)
COMPARES(32)
COMPARES(64)

#define BINARY(name, bits, expression) \
    OP(name##bits) { uint##bits##_t a = (uint##bits##_t)S(A), b = (uint##bits##_t)S(B); SET((uint##bits##_t)(expression)); NEXT; }
#define BINARY_I(name, bits, expression) \
    BINARY(name, bits, expression) \
    OP(name##bits##_i) { uint##bits##_t a = (uint##bits##_t)S(A), b = (uint##bits##_t)(int64_t)BI; SET((uint##bits##_t)(expression)); NEXT; }
#define UNARY(name, type, expression) OP(name) { type a = (type)S(A); SET(expression); NEXT; }
#define DIVISIONS(bits) \
    OP(div_s##bits) { \
        int##bits##_t a = (int##bits##_t)S(A), b = (int##bits##_t)S(B); \
        if (unlikely(b == 0)) TRAP(WASM_DIVISION_BY_ZERO); \
        if (unlikely(b == -1 && a == INT##bits##_MIN)) TRAP(WASM_OVERFLOW); \
        SET((uint##bits##_t)(a / b)); \
        NEXT; \
    } \
    OP(rem_s##bits) { \
        int##bits##_t a = (int##bits##_t)S(A), b = (int##bits##_t)S(B); \
        if (unlikely(b == 0)) TRAP(WASM_DIVISION_BY_ZERO); \
        SET(b == -1 ? 0 : (uint##bits##_t)(a % b)); \
        NEXT; \
    } \
    OP(div_u##bits) { uint##bits##_t b = (uint##bits##_t)S(B); if (unlikely(b == 0)) TRAP(WASM_DIVISION_BY_ZERO); SET((uint##bits##_t)S(A) / b); NEXT; } \
    OP(rem_u##bits) { uint##bits##_t b = (uint##bits##_t)S(B); if (unlikely(b == 0)) TRAP(WASM_DIVISION_BY_ZERO); SET((uint##bits##_t)S(A) % b); NEXT; }
#define INTEGERS(bits) \
    BINARY_I(add, bits, a + b) BINARY(sub, bits, a - b) BINARY_I(mul, bits, a * b) \
    BINARY_I(and, bits, a & b) BINARY_I(or, bits, a | b) BINARY_I(xor, bits, a ^ b) \
    BINARY_I(shl, bits, a << (b & (bits - 1))) BINARY_I(shr_u, bits, a >> (b & (bits - 1))) \
    BINARY_I(shr_s, bits, (int##bits##_t)a >> (b & (bits - 1))) \
    BINARY_I(rotl, bits, a << (b & (bits - 1)) | a >> (-b & (bits - 1))) BINARY(rotr, bits, a >> (b & (bits - 1)) | a << (-b & (bits - 1))) \
    DIVISIONS(bits) \
    UNARY(eqz##bits, uint##bits##_t, a == 0) \
    UNARY(extend8_##bits, int8_t, (uint##bits##_t)(int##bits##_t)a) UNARY(extend16_##bits, int16_t, (uint##bits##_t)(int##bits##_t)a)
INTEGERS(32)
INTEGERS(64)
UNARY(clz32, uint32_t, a ? __builtin_clz(a) : 32)
UNARY(ctz32, uint32_t, a ? __builtin_ctz(a) : 32)
UNARY(popcnt32, uint32_t, __builtin_popcount(a))
UNARY(clz64, uint64_t, a ? __builtin_clzll(a) : 64)
UNARY(ctz64, uint64_t, a ? __builtin_ctzll(a) : 64)
UNARY(popcnt64, uint64_t, __builtin_popcountll(a))
UNARY(extend32_64, int32_t, (uint64_t)(int64_t)a)
UNARY(wrap, uint32_t, a)

#define FLOAT_BINARY(name, bits, expression) \
    OP(name##bits) { WASM_FLOAT##bits a = F##bits(A), b = F##bits(B); SETF##bits(expression); NEXT; }
#define FLOAT_UNARY(name, bits, expression) OP(name##bits) { WASM_FLOAT##bits a = F##bits(A); SETF##bits(expression); NEXT; }
#define FLOAT_COMPARE(name, bits, sign) OP(name##bits) { SET(F##bits(A) sign F##bits(B)); NEXT; }
/// `suffix` is what the functions of the C library end with. The sign is changed as a bit, so that a NaN keeps the rest.
#define FLOATS(bits, suffix) \
    FLOAT_BINARY(fadd, bits, a + b) FLOAT_BINARY(fsub, bits, a - b) FLOAT_BINARY(fmul, bits, a * b) FLOAT_BINARY(fdiv, bits, a / b) \
    FLOAT_BINARY(fmin, bits, wasm_min##bits(a, b)) FLOAT_BINARY(fmax, bits, wasm_max##bits(a, b)) \
    BINARY(fcopysign, bits, (a & ~WASM_SIGN##bits) | (b & WASM_SIGN##bits)) \
    UNARY(fabs##bits, uint##bits##_t, a & ~WASM_SIGN##bits) UNARY(fneg##bits, uint##bits##_t, a ^ WASM_SIGN##bits) \
    FLOAT_UNARY(fceil, bits, ceil##suffix(a)) FLOAT_UNARY(ffloor, bits, floor##suffix(a)) FLOAT_UNARY(ftrunc, bits, trunc##suffix(a)) \
    FLOAT_UNARY(fnearest, bits, rint##suffix(a)) FLOAT_UNARY(fsqrt, bits, sqrt##suffix(a)) \
    FLOAT_COMPARE(feq, bits, ==) FLOAT_COMPARE(fne, bits, !=) FLOAT_COMPARE(flt, bits, <) FLOAT_COMPARE(fle, bits, <=)
#define WASM_FLOAT32 float
#define WASM_FLOAT64 double
FLOATS(32, f)
FLOATS(64, )

/// `condition` holds if the number has room in the type once its fraction is cut off. The saturating form gives `least` or `most` where it does not.
#define TRUNCS(name, bits, type, unsigned_type, condition, least, most) \
    OP(trunc##name) { WASM_FLOAT##bits a = F##bits(A); if (unlikely(!(condition))) TRAP(WASM_BAD_TRUNC); SET((unsigned_type)(type)a); NEXT; } \
    OP(sat##name) { \
        WASM_FLOAT##bits a = F##bits(A); \
        SET(likely(condition) ? (unsigned_type)(type)a : a != a ? 0 : a < 0 ? (unsigned_type)(least) : (unsigned_type)(most)); \
        NEXT; \
    }
TRUNCS(32_s_f32, 32, int32_t, uint32_t, a >= -0x1p31f && a < 0x1p31f, INT32_MIN, INT32_MAX)
TRUNCS(32_u_f32, 32, uint32_t, uint32_t, a > -1.0f && a < 0x1p32f, 0, UINT32_MAX)
TRUNCS(32_s_f64, 64, int32_t, uint32_t, a > -0x1p31 - 1.0 && a < 0x1p31, INT32_MIN, INT32_MAX)
TRUNCS(32_u_f64, 64, uint32_t, uint32_t, a > -1.0 && a < 0x1p32, 0, UINT32_MAX)
TRUNCS(64_s_f32, 32, int64_t, uint64_t, a >= -0x1p63f && a < 0x1p63f, INT64_MIN, INT64_MAX)
TRUNCS(64_u_f32, 32, uint64_t, uint64_t, a > -1.0f && a < 0x1p64f, 0, UINT64_MAX)
TRUNCS(64_s_f64, 64, int64_t, uint64_t, a >= -0x1p63 && a < 0x1p63, INT64_MIN, INT64_MAX)
TRUNCS(64_u_f64, 64, uint64_t, uint64_t, a > -1.0 && a < 0x1p64, 0, UINT64_MAX)

OP(convert_s32_f32) { SETF32((float)(int32_t)A32); NEXT; }
OP(convert_u32_f32) { SETF32((float)A32); NEXT; }
OP(convert_s64_f32) { SETF32((float)(int64_t)S(A)); NEXT; }
OP(convert_u64_f32) { SETF32((float)S(A)); NEXT; }
OP(convert_s32_f64) { SETF64((double)(int32_t)A32); NEXT; }
OP(convert_u32_f64) { SETF64((double)A32); NEXT; }
OP(convert_s64_f64) { SETF64((double)(int64_t)S(A)); NEXT; }
OP(convert_u64_f64) { SETF64((double)S(A)); NEXT; }
OP(demote) { SETF32((float)F64(A)); NEXT; }
OP(promote) { SETF64((double)F32(A)); NEXT; }

#include "wasm_vector_ops.h"

static const WasmHandler wasm_table[WASM_OP_COUNT] = {
#define X(name) wasm_op_##name,
#define WASM_NAME_OF_VECTOR(number, name, kind, type, lanes) wasm_op_v_##name,
    WASM_OPS(X)
#undef WASM_NAME_OF_VECTOR
#undef X
};

#undef A
#undef B
#undef D
#undef N
#undef BI
#undef DI
#undef X1
#undef S
#undef A32
#undef B32
#undef SET
#undef SET32
#undef F32
#undef F64
#undef SETF32
#undef SETF64
#undef OP
#undef GO
#undef SKIP
#undef NEXT
#undef JUMP
#undef ASK
#undef TRAP
#undef RELOAD
#undef ENTER
#undef LOAD
#undef STORE
#undef COMPARE_SS
#undef COMPARE_SI
#undef COMPARES
#undef BINARY
#undef BINARY_I
#undef UNARY
#undef DIVISIONS
#undef INTEGERS
#undef FLOAT_BINARY
#undef FLOAT_UNARY
#undef FLOAT_COMPARE
#undef FLOATS
#undef TRUNCS
