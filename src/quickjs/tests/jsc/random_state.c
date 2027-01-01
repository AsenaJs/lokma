#include "JSGlobalObject.h"
#include "doors/random.c"
#include <assert.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(((JSContext *)0)->weakRandom) == sizeof(WeakRandom));
_Static_assert(offsetof(WeakRandom, seed) == 0);
_Static_assert(offsetof(WeakRandom, low) > offsetof(WeakRandom, seed));
_Static_assert(offsetof(WeakRandom, high) > offsetof(WeakRandom, low));

typedef struct ReferenceRandom {
    uint64_t low;
    uint64_t high;
} ReferenceRandom;

static uint64_t reference_advance(ReferenceRandom *state)
{
    uint64_t x = state->low;
    uint64_t y = state->high;
    state->low = y;
    x ^= x << 23;
    x ^= x >> 17;
    x ^= y ^ (y >> 26);
    state->high = x;
    return state->high + state->low;
}

static void reference_seed(ReferenceRandom *state, uint32_t seed)
{
    uint64_t initial = seed ? (uint64_t)seed : UINT64_C(1);
    state->low = initial;
    state->high = initial;
    reference_advance(state);
}

static double reference_number(ReferenceRandom *state)
{
    uint64_t bits = reference_advance(state) & ((UINT64_C(1) << 53) - 1);
    return (double)bits * (1.0 / 9007199254740992.0);
}

static uint64_t double_bits(double value)
{
    uint64_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void check_seed_sequence(uint32_t seed)
{
    static JSContext ctx;
    memset(&ctx, 0xa5, sizeof(ctx));

    ReferenceRandom ref;
    reference_seed(&ref, seed);
    js_random_set_seed(&ctx, seed);

    assert(js_random_seed(&ctx) == seed);
    assert(ctx.weakRandom.seed == seed);
    assert(ctx.weakRandom.low == ref.low);
    assert(ctx.weakRandom.high == ref.high);

    for (int i = 0; i < 64; i++) {
        double got = js_random_number(&ctx);
        double want = reference_number(&ref);
        assert(isfinite(got));
        assert(got >= 0.0 && got < 1.0);
        assert(double_bits(got) == double_bits(want));
        assert(ctx.weakRandom.low == ref.low);
        assert(ctx.weakRandom.high == ref.high);
    }

    for (int i = 0; i < 64; i++) {
        if ((i & 1) == 0) {
            uint64_t got_raw = WeakRandom_advance(&ctx.weakRandom);
            uint64_t want_raw = reference_advance(&ref);
            assert(got_raw == want_raw);
        } else {
            double got = js_random_number(&ctx);
            double want = reference_number(&ref);
            assert(double_bits(got) == double_bits(want));
        }
        assert(ctx.weakRandom.low == ref.low);
        assert(ctx.weakRandom.high == ref.high);
        assert(js_random_seed(&ctx) == seed);
    }
}

int main(void)
{
    static const uint32_t seeds[] = {
        0u,
        1u,
        2u,
        42u,
        0x12345678u,
        0x7fffffffu,
        0x80000000u,
        0xffffffffu,
    };

    for (size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++)
        check_seed_sequence(seeds[i]);

    static JSContext zero_ctx;
    static JSContext one_ctx;
    memset(&zero_ctx, 0, sizeof(zero_ctx));
    memset(&one_ctx, 0, sizeof(one_ctx));

    js_random_set_seed(&zero_ctx, 0u);
    js_random_set_seed(&one_ctx, 1u);
    assert(js_random_seed(&zero_ctx) == 0u);
    assert(js_random_seed(&one_ctx) == 1u);
    assert(zero_ctx.weakRandom.low == UINT64_C(1));
    assert(zero_ctx.weakRandom.high == UINT64_C(0x800040));
    assert(zero_ctx.weakRandom.low == one_ctx.weakRandom.low);
    assert(zero_ctx.weakRandom.high == one_ctx.weakRandom.high);

    for (int i = 0; i < 32; i++)
        assert(double_bits(js_random_number(&zero_ctx)) == double_bits(js_random_number(&one_ctx)));

    static JSContext first_realm;
    static JSContext second_realm;
    memset(&first_realm, 0, sizeof(first_realm));
    memset(&second_realm, 0, sizeof(second_realm));

    js_random_set_seed(&first_realm, 0x2468ace0u);
    js_random_set_seed(&second_realm, 0x13579bdfu);
    double first_initial = js_random_number(&first_realm);
    double second_initial = js_random_number(&second_realm);
    assert(double_bits(first_initial) != double_bits(second_initial));
    assert(js_random_seed(&first_realm) == 0x2468ace0u);
    assert(js_random_seed(&second_realm) == 0x13579bdfu);

    js_random_set_seed(&first_realm, 0x2468ace0u);
    assert(double_bits(js_random_number(&first_realm)) == double_bits(first_initial));
    return 0;
}
