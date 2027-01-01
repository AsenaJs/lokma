/// Math.random: one state for each realm, the WeakRandom of JSGlobalObject. The thunk, the DFG and the FTL do the same step in machine code (emitRandomThunk). After WeakRandom.h of WTF
/// (two-clause BSD). In the unit of the engine.
void WeakRandom_setSeed(WeakRandom *random, uint32_t seed)
{
    *random = (WeakRandom){ .seed = seed, .low = seed ? seed : 1, .high = seed ? seed : 1 };
    WeakRandom_advance(random);
}
uint64_t WeakRandom_advance(WeakRandom *random)
{
    uint64_t x = random->low, y = random->high;
    x ^= x << 23;
    x ^= x >> 17;
    random->low = y;
    random->high = x ^ y ^ (y >> 26);
    return random->high + random->low;
}
double js_random_number(JSContext *ctx) { return (double)(WeakRandom_advance(&ctx->weakRandom) & ((UINT64_C(1) << 53) - 1)) * 0x1p-53; }
/// `bun:jsc`: getRandomSeed(), setRandomSeed().
uint32_t js_random_seed(const JSContext *ctx) { return ctx->weakRandom.seed; }
void js_random_set_seed(JSContext *ctx, uint32_t seed) { WeakRandom_setSeed(&ctx->weakRandom, seed); }
