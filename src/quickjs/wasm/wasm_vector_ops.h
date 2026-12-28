/// The operations on 128 bits, written once like those of `wasm_ops.h`, which includes this file. A vector lies in two slots, the first lanes in
/// the lower one. Everything is said with the vectors of clang, which finds the instructions of the processor for it; what no single one
/// does everywhere is a loop over the lanes.

#define V(type, slot) wasm_vector_##type(&S(slot))
#define SETV(value) do { __auto_type value_ = (value); _Static_assert(sizeof(value_) == 16, "a vector"); memcpy(&S(D), &value_, 16); } while (0)
#define VOP(name) OP(v_##name)
#define V_ONE(name, type, expression) VOP(name) { WasmV_##type a = V(type, A); SETV(expression); NEXT; }
#define V_TWO(name, type, expression) VOP(name) { WasmV_##type a = V(type, A), b = V(type, B); SETV(expression); NEXT; }
#define V_TEST(name, type, expression) VOP(name) { WasmV_##type a = V(type, A); SET(expression); NEXT; }
#define V_PAIR(low, high) do { uint64_t low_ = (low), high_ = (high); S(D) = low_; S(D + 1) = high_; } while (0)

OP(move128) { SETV(V(u64, A)); NEXT; }
OP(select128) { SETV((uint32_t)S(X1) ? V(u64, A) : V(u64, B)); SKIP(2); }
VOP(const128) { uint64_t *to = &S(A); to[0] = ip[1]; to[1] = ip[2]; SKIP(3); }
OP(cell_get128) { const WasmGlobal *global = (const WasmGlobal *)(uintptr_t)in->globals[(uint32_t)N]; S(A) = global->u.number.bits; S(A + 1) = global->u.number.high; NEXT; }
OP(cell_set128) { WasmGlobal *global = (WasmGlobal *)(uintptr_t)in->globals[(uint32_t)N]; global->u.number.bits = S(A); global->u.number.high = S(A + 1); NEXT; }

/// Reads `type` from memory and calls it `value`.
#define V_LOAD(name, type, set) VOP(name) { \
        uint64_t at = S(A) + B; \
        type value; \
        if (unlikely(at + sizeof(value) > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS); \
        memcpy(&value, mem + at, sizeof(value)); \
        set; \
        NEXT; \
    }
#define V_EXTENDING(name, from, to) V_LOAD(name, WasmH_##from, SETV(__builtin_convertvector(value, WasmV_##to)))
V_LOAD(load128, WasmV_u64, SETV(value))
V_EXTENDING(load8x8_s, s8, s16)
V_EXTENDING(load8x8_u, u8, u16)
V_EXTENDING(load16x4_s, s16, s32)
V_EXTENDING(load16x4_u, u16, u32)
V_EXTENDING(load32x2_s, s32, s64)
V_EXTENDING(load32x2_u, u32, u64)
#define SPLAT8(value) ((value) * 0x0101010101010101u)
#define SPLAT16(value) ((value) * 0x0001000100010001u)
#define SPLAT32(value) ((value) * 0x0000000100000001u)
#define BOTH(value) do { uint64_t both_ = (value); V_PAIR(both_, both_); } while (0)
V_LOAD(load_splat8, uint8_t, BOTH(SPLAT8(value)))
V_LOAD(load_splat16, uint16_t, BOTH(SPLAT16(value)))
V_LOAD(load_splat32, uint32_t, BOTH(SPLAT32(value)))
V_LOAD(load_splat64, uint64_t, BOTH(value))
V_LOAD(load32_zero, uint32_t, V_PAIR(value, 0))
V_LOAD(load64_zero, uint64_t, V_PAIR(value, 0))
VOP(store128) {
    uint64_t at = S(A) + D;
    if (unlikely(at + 16 > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS);
    memcpy(mem + at, &S(B), 16);
    NEXT;
}

VOP(splat8) { BOTH(SPLAT8((uint8_t)S(A))); NEXT; }
VOP(splat16) { BOTH(SPLAT16((uint16_t)S(A))); NEXT; }
VOP(splat32) { BOTH(SPLAT32((uint32_t)S(A))); NEXT; }
VOP(splat64) { BOTH(S(A)); NEXT; }

/// A lane is a part of one of the two slots. Writing one leaves the others as they are.
#define LANE(slot, lane, bits) (S((slot) + (lane) / (64 / bits)) >> (lane) % (64 / bits) * bits)
#define PUT_LANE(lane, bits, value) do { \
        uint64_t pair_[2] = { S(B), S(B + 1) }, mask_ = UINT64_MAX >> (64 - bits); \
        uint32_t lane_ = (lane), shift_ = lane_ % (64 / bits) * bits, half_ = lane_ / (64 / bits) & 1; \
        pair_[half_] = (pair_[half_] & ~(mask_ << shift_)) | ((uint64_t)(value) & mask_) << shift_; \
        V_PAIR(pair_[0], pair_[1]); \
    } while (0)
VOP(extract8_s) { SET((uint32_t)(int8_t)LANE(A, B, 8)); NEXT; }
VOP(extract8_u) { SET((uint8_t)LANE(A, B, 8)); NEXT; }
VOP(extract16_s) { SET((uint32_t)(int16_t)LANE(A, B, 16)); NEXT; }
VOP(extract16_u) { SET((uint16_t)LANE(A, B, 16)); NEXT; }
VOP(extract32) { SET((uint32_t)LANE(A, B, 32)); NEXT; }
VOP(extract64) { SET(S(A + B)); NEXT; }
/// The number is in slot `a`, the vector in `b`.
#define V_REPLACE(bits) VOP(replace##bits) { PUT_LANE(X1, bits, S(A)); SKIP(2); }
V_REPLACE(8)
V_REPLACE(16)
V_REPLACE(32)
V_REPLACE(64)
/// The second word has the lane in its first byte. For a read the distance of the address stands above it.
#define V_LANES(bits) \
    VOP(load##bits##_lane) { \
        uint64_t at = S(A) + (X1 >> 8); \
        if (unlikely(at + bits / 8 > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS); \
        PUT_LANE((uint8_t)X1, bits, wasm_read_uint##bits##_t(mem + at)); \
        SKIP(2); \
    } \
    VOP(store##bits##_lane) { \
        uint64_t at = S(A) + D; \
        if (unlikely(at + bits / 8 > size)) TRAP(WASM_OUT_OF_MEMORY_BOUNDS); \
        wasm_write_uint##bits##_t(mem + at, (uint##bits##_t)LANE(B, X1, bits)); \
        SKIP(2); \
    }
V_LANES(8)
V_LANES(16)
V_LANES(32)
V_LANES(64)

VOP(shuffle) {
    uint8_t from[32], to[16], lanes[16];
    memcpy(from, &S(A), 16);
    memcpy(from + 16, &S(B), 16);
    memcpy(lanes, ip + 1, 16);
    for (int i = 0; i < 16; i++) to[i] = from[lanes[i] & 31];
    memcpy(&S(D), to, 16);
    SKIP(3);
}
VOP(swizzle) {
    uint8_t from[16], to[16], lanes[16];
    memcpy(from, &S(A), 16);
    memcpy(lanes, &S(B), 16);
    for (int i = 0; i < 16; i++) to[i] = lanes[i] < 16 ? from[lanes[i]] : 0;
    memcpy(&S(D), to, 16);
    NEXT;
}

V_ONE(not, u64, ~a)
V_TWO(and, u64, a & b)
V_TWO(andnot, u64, a & ~b)
V_TWO(or, u64, a | b)
V_TWO(xor, u64, a ^ b)
VOP(bitselect) { WasmV_u64 a = V(u64, A), b = V(u64, B), c = V(u64, X1); SETV((a & c) | (b & ~c)); SKIP(2); }
VOP(any_true) { SET((S(A) | S(A + 1)) != 0); NEXT; }

#define V_COMPARES(bits) \
    V_TWO(eq##bits, u##bits, a == b) V_TWO(ne##bits, u##bits, a != b) \
    V_TWO(lt_s##bits, s##bits, a < b) V_TWO(le_s##bits, s##bits, a <= b)
/// What integers of every size have. A shift counts modulo the size of a lane.
#define V_INTEGERS(bits) \
    V_COMPARES(bits) \
    V_ONE(abs##bits, s##bits, __builtin_elementwise_abs(a)) V_ONE(neg##bits, u##bits, -a) \
    V_TEST(all_true##bits, u##bits, !wasm_has_bits((WasmV_u64)(a == 0))) \
    V_TEST(bitmask##bits, s##bits, wasm_signs##bits(a)) \
    VOP(shl##bits) { SETV(V(u##bits, A) << (uint##bits##_t)(B32 & (bits - 1))); NEXT; } \
    VOP(shr_s##bits) { SETV(V(s##bits, A) >> (int##bits##_t)(B32 & (bits - 1))); NEXT; } \
    VOP(shr_u##bits) { SETV(V(u##bits, A) >> (uint##bits##_t)(B32 & (bits - 1))); NEXT; } \
    V_TWO(add##bits, u##bits, a + b) V_TWO(sub##bits, u##bits, a - b)
#define V_ORDERED(bits) \
    V_TWO(lt_u##bits, u##bits, a < b) V_TWO(le_u##bits, u##bits, a <= b) \
    V_TWO(min_s##bits, s##bits, __builtin_elementwise_min(a, b)) V_TWO(min_u##bits, u##bits, __builtin_elementwise_min(a, b)) \
    V_TWO(max_s##bits, s##bits, __builtin_elementwise_max(a, b)) V_TWO(max_u##bits, u##bits, __builtin_elementwise_max(a, b))
#define V_SMALL(bits) \
    V_TWO(add_sat_s##bits, s##bits, __builtin_elementwise_add_sat(a, b)) V_TWO(add_sat_u##bits, u##bits, __builtin_elementwise_add_sat(a, b)) \
    V_TWO(sub_sat_s##bits, s##bits, __builtin_elementwise_sub_sat(a, b)) V_TWO(sub_sat_u##bits, u##bits, __builtin_elementwise_sub_sat(a, b)) \
    V_TWO(avgr##bits, u##bits, (a | b) - ((a ^ b) >> 1))
V_INTEGERS(8)
V_INTEGERS(16)
V_INTEGERS(32)
V_INTEGERS(64)
V_ORDERED(8)
V_ORDERED(16)
V_ORDERED(32)
V_SMALL(8)
V_SMALL(16)
V_TWO(mul16, u16, a * b)
V_TWO(mul32, u32, a * b)
V_TWO(mul64, u64, a * b)
V_ONE(popcnt8, u8, __builtin_elementwise_popcount(a))

/// From lanes of `bits` to lanes twice as large, for numbers with a sign (`s`) and without (`u`).
#define V_WIDER(bits, sign) \
    V_ONE(extend_low##bits##_##sign, sign##bits, wasm_low_##sign##bits(a)) V_ONE(extend_high##bits##_##sign, sign##bits, wasm_high_##sign##bits(a)) \
    V_TWO(mul_low##bits##_##sign, sign##bits, wasm_low_##sign##bits(a) * wasm_low_##sign##bits(b)) \
    V_TWO(mul_high##bits##_##sign, sign##bits, wasm_high_##sign##bits(a) * wasm_high_##sign##bits(b))
V_WIDER(8, s)
V_WIDER(8, u)
V_WIDER(16, s)
V_WIDER(16, u)
V_WIDER(32, s)
V_WIDER(32, u)
/// The odd lanes and the even lanes, each brought to twice its size by shifts, and their sum.
V_ONE(add_pairs8_s, s16, (a >> 8) + ((WasmV_s16)((WasmV_u16)a << 8) >> 8))
V_ONE(add_pairs8_u, u16, (a >> 8) + (a & 255))
V_ONE(add_pairs16_s, s32, (a >> 16) + ((WasmV_s32)((WasmV_u32)a << 16) >> 16))
V_ONE(add_pairs16_u, u32, (a >> 16) + (a & 65535))
VOP(dot16) {
    WasmV_s32 a = V(s32, A), b = V(s32, B);
    WasmV_s32 odd = (a >> 16) * (b >> 16), even = ((WasmV_s32)((WasmV_u32)a << 16) >> 16) * ((WasmV_s32)((WasmV_u32)b << 16) >> 16);
    SETV((WasmV_u32)odd + (WasmV_u32)even);
    NEXT;
}
VOP(q15mulr) {
    WasmV_s16 a = V(s16, A), b = V(s16, B);
    WasmV_s32 low = (wasm_low_s16(a) * wasm_low_s16(b) + 0x4000) >> 15, high = (wasm_high_s16(a) * wasm_high_s16(b) + 0x4000) >> 15;
    SETV(wasm_narrow32(low, high, -32768, 32767));
    NEXT;
}
V_TWO(narrow16_s, s16, wasm_narrow16(a, b, -128, 127))
V_TWO(narrow16_u, s16, wasm_narrow16(a, b, 0, 255))
V_TWO(narrow32_s, s32, wasm_narrow32(a, b, -32768, 32767))
V_TWO(narrow32_u, s32, wasm_narrow32(a, b, 0, 65535))

/// `fmin` and `fmax` give a NaN if one of the lanes is one, and know that `-0` is the smaller zero: where both sides are equal their bits differ at
/// most in the sign. `fpmin` and `fpmax` are one comparison.
#define V_FLOATS(bits) \
    V_TWO(feq##bits, f##bits, a == b) V_TWO(fne##bits, f##bits, a != b) V_TWO(flt##bits, f##bits, a < b) V_TWO(fle##bits, f##bits, a <= b) \
    V_ONE(fabs##bits, u##bits, a & ~WASM_SIGN##bits) V_ONE(fneg##bits, u##bits, a ^ WASM_SIGN##bits) \
    V_ONE(fceil##bits, f##bits, __builtin_elementwise_ceil(a)) V_ONE(ffloor##bits, f##bits, __builtin_elementwise_floor(a)) \
    V_ONE(ftrunc##bits, f##bits, __builtin_elementwise_trunc(a)) V_ONE(fnearest##bits, f##bits, __builtin_elementwise_rint(a)) \
    V_ONE(fsqrt##bits, f##bits, __builtin_elementwise_sqrt(a)) \
    V_TWO(fadd##bits, f##bits, a + b) V_TWO(fsub##bits, f##bits, a - b) V_TWO(fmul##bits, f##bits, a * b) V_TWO(fdiv##bits, f##bits, a / b) \
    V_TWO(fmin##bits, f##bits, wasm_choose##bits(a < b, a, wasm_choose##bits(b < a, b, wasm_choose##bits(a == b, (WasmV_f##bits)((WasmV_u##bits)a | (WasmV_u##bits)b), a + b)))) \
    V_TWO(fmax##bits, f##bits, wasm_choose##bits(a > b, a, wasm_choose##bits(b > a, b, wasm_choose##bits(a == b, (WasmV_f##bits)((WasmV_u##bits)a & (WasmV_u##bits)b), a + b)))) \
    V_TWO(fpmin##bits, f##bits, wasm_choose##bits(b < a, b, a)) V_TWO(fpmax##bits, f##bits, wasm_choose##bits(a < b, b, a))
V_FLOATS(32)
V_FLOATS(64)
V_ONE(convert32_s, s32, __builtin_convertvector(a, WasmV_f32))
V_ONE(convert32_u, u32, __builtin_convertvector(a, WasmV_f32))
V_ONE(convert_low32_s, s32, __builtin_convertvector(wasm_low_half(a), WasmV_f64))
V_ONE(convert_low32_u, u32, __builtin_convertvector(wasm_low_half(a), WasmV_f64))
V_ONE(promote_low, f32, __builtin_convertvector(wasm_low_half(a), WasmV_f64))
V_ONE(demote_zero, f64, ((WasmV_f32){ (float)a[0], (float)a[1], 0, 0 }))
V_ONE(sat32_s, f32, ((WasmV_s32){ wasm_sat_s32(a[0]), wasm_sat_s32(a[1]), wasm_sat_s32(a[2]), wasm_sat_s32(a[3]) }))
V_ONE(sat32_u, f32, ((WasmV_u32){ wasm_sat_u32(a[0]), wasm_sat_u32(a[1]), wasm_sat_u32(a[2]), wasm_sat_u32(a[3]) }))
V_ONE(sat64_s_zero, f64, ((WasmV_s32){ wasm_sat_s32(a[0]), wasm_sat_s32(a[1]), 0, 0 }))
V_ONE(sat64_u_zero, f64, ((WasmV_u32){ wasm_sat_u32(a[0]), wasm_sat_u32(a[1]), 0, 0 }))

#undef V
#undef SETV
#undef VOP
#undef V_ONE
#undef V_TWO
#undef V_TEST
#undef V_PAIR
#undef V_LOAD
#undef V_EXTENDING
#undef SPLAT8
#undef SPLAT16
#undef SPLAT32
#undef BOTH
#undef LANE
#undef PUT_LANE
#undef V_REPLACE
#undef V_LANES
#undef V_COMPARES
#undef V_INTEGERS
#undef V_ORDERED
#undef V_SMALL
#undef V_WIDER
#undef V_FLOATS
