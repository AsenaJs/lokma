/// Vectors of 128 bits (`WasmV_`) and of 64 bits (`WasmH_`, a half) by the type of their lanes, and what the operations on them share.

#define WASM_VECTOR(name, type) \
    typedef type WasmV_##name __attribute__((vector_size(16))); \
    typedef type WasmH_##name __attribute__((vector_size(8))); \
    static inline WasmV_##name wasm_vector_##name(const uint64_t *slot) { WasmV_##name value; memcpy(&value, slot, sizeof(value)); return value; }
WASM_VECTOR(u8, uint8_t)
WASM_VECTOR(s8, int8_t)
WASM_VECTOR(u16, uint16_t)
WASM_VECTOR(s16, int16_t)
WASM_VECTOR(u32, uint32_t)
WASM_VECTOR(s32, int32_t)
WASM_VECTOR(u64, uint64_t)
WASM_VECTOR(s64, int64_t)
WASM_VECTOR(f32, float)
WASM_VECTOR(f64, double)
#undef WASM_VECTOR

/// Half of the lanes, each brought to twice its size.
#define WASM_HALVES(from, to, low, high) \
    static inline WasmV_##to wasm_low_##from(WasmV_##from a) { return __builtin_convertvector(__builtin_shufflevector(a, a, low), WasmV_##to); } \
    static inline WasmV_##to wasm_high_##from(WasmV_##from a) { return __builtin_convertvector(__builtin_shufflevector(a, a, high), WasmV_##to); }
#define WASM_LIST_OF(...) __VA_ARGS__
#define WASM_HALVES_OF(bits, twice, low, high) WASM_HALVES(u##bits, u##twice, WASM_LIST_OF(low), WASM_LIST_OF(high)) WASM_HALVES(s##bits, s##twice, WASM_LIST_OF(low), WASM_LIST_OF(high))
WASM_HALVES_OF(8, 16, WASM_LIST_OF(0, 1, 2, 3, 4, 5, 6, 7), WASM_LIST_OF(8, 9, 10, 11, 12, 13, 14, 15))
WASM_HALVES_OF(16, 32, WASM_LIST_OF(0, 1, 2, 3), WASM_LIST_OF(4, 5, 6, 7))
WASM_HALVES_OF(32, 64, WASM_LIST_OF(0, 1), WASM_LIST_OF(2, 3))
#undef WASM_HALVES
#undef WASM_HALVES_OF
#undef WASM_LIST_OF
#define wasm_low_half(a) __builtin_shufflevector(a, a, 0, 1)

static inline bool wasm_has_bits(WasmV_u64 a)
{
    return (a[0] | a[1]) != 0;
}

/// The sign of each lane as one bit.
#define WASM_SIGNS(bits, lanes) \
    typedef bool WasmB_##bits __attribute__((ext_vector_type(lanes))); \
    static inline uint32_t wasm_signs##bits(WasmV_s##bits a) \
    { \
        WasmB_##bits signs = __builtin_convertvector(a < 0, WasmB_##bits); \
        uint32_t mask = 0; \
        memcpy(&mask, &signs, sizeof(signs)); \
        return mask & ((1u << lanes) - 1); \
    }
WASM_SIGNS(8, 16)
WASM_SIGNS(16, 8)
WASM_SIGNS(32, 4)
WASM_SIGNS(64, 2)
#undef WASM_SIGNS

/// Two vectors become one with lanes of half the size. What does not lie between `least` and `most` becomes one of them.
static inline WasmV_u8 wasm_narrow16(WasmV_s16 a, WasmV_s16 b, int16_t least, int16_t most)
{
    WasmV_s16 bottom = { least, least, least, least, least, least, least, least }, top = { most, most, most, most, most, most, most, most };
    a = __builtin_elementwise_min(__builtin_elementwise_max(a, bottom), top);
    b = __builtin_elementwise_min(__builtin_elementwise_max(b, bottom), top);
    return __builtin_shufflevector((WasmV_u8)a, (WasmV_u8)b, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30);
}

static inline WasmV_u16 wasm_narrow32(WasmV_s32 a, WasmV_s32 b, int32_t least, int32_t most)
{
    WasmV_s32 bottom = { least, least, least, least }, top = { most, most, most, most };
    a = __builtin_elementwise_min(__builtin_elementwise_max(a, bottom), top);
    b = __builtin_elementwise_min(__builtin_elementwise_max(b, bottom), top);
    return __builtin_shufflevector((WasmV_u16)a, (WasmV_u16)b, 0, 2, 4, 6, 8, 10, 12, 14);
}

/// Lane by lane `a` where the comparison was true, `b` where it was not.
#define WASM_CHOOSE(bits) \
    static inline WasmV_f##bits wasm_choose##bits(WasmV_s##bits where, WasmV_f##bits a, WasmV_f##bits b) \
    { \
        return (WasmV_f##bits)((where & (WasmV_s##bits)a) | (~where & (WasmV_s##bits)b)); \
    }
WASM_CHOOSE(32)
WASM_CHOOSE(64)
#undef WASM_CHOOSE

/// The nearest integer towards 0 that there is, 0 for a NaN.
static inline int32_t wasm_sat_s32(double a)
{
    return a != a ? 0 : a <= INT32_MIN ? INT32_MIN : a >= INT32_MAX ? INT32_MAX : (int32_t)a;
}

static inline uint32_t wasm_sat_u32(double a)
{
    return !(a > 0) ? 0 : a >= UINT32_MAX ? UINT32_MAX : (uint32_t)a;
}
