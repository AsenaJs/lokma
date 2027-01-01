/// After wtf/BitVector.h (two-clause BSD) on an Arena. `bits` is the largest size that was asked for; the bits of the last word above it are 0, so that words can be worked on whole. Room for words
/// is the next power of two, so that setting one bit after the other costs no more than a vector does.
#include "wtf.h"

static uint32_t wordsFor(uint32_t bits) { return bits / 64 + (bits % 64 != 0); }

static uint32_t roomFor(uint32_t words) { return words < 2 ? words : 1u << (32 - __builtin_clz(words - 1)); }

void BitVector_ensure(Arena *arena, BitVector *b, uint32_t bits)
{
    if (bits <= b->bits)
        return;
    uint32_t have = wordsFor(b->bits);
    uint32_t need = wordsFor(bits);
    if (need > roomFor(have)) {
        uint64_t *words = Arena_allocate(arena, (size_t)roomFor(need) * sizeof *words);
        if (have) {
            memcpy(words, b->words, (size_t)have * sizeof *words);
            Arena_giveBack(arena, b->words, (size_t)roomFor(have) * sizeof *words);
        }
        b->words = words;
    }
    b->bits = bits;
}

bool BitVector_set(Arena *arena, BitVector *b, uint32_t i)
{
    if (i == UINT32_MAX)
        crashBecauseMemoryIsExhausted("a bit vector of a compile is too large");
    BitVector_ensure(arena, b, i + 1);
    uint64_t mask = (uint64_t)1 << i % 64;
    bool old = b->words[i / 64] & mask;
    b->words[i / 64] |= mask;
    return old;
}

bool BitVector_clear(BitVector *b, uint32_t i)
{
    if (i >= b->bits)
        return false;
    uint64_t mask = (uint64_t)1 << i % 64;
    bool old = b->words[i / 64] & mask;
    b->words[i / 64] &= ~mask;
    return old;
}

bool BitVector_merge(Arena *arena, BitVector *into, const BitVector *from)
{
    BitVector_ensure(arena, into, from->bits);
    uint64_t changed = 0;
    for (uint32_t i = 0; i < wordsFor(from->bits); i++) {
        changed |= from->words[i] & ~into->words[i];
        into->words[i] |= from->words[i];
    }
    return changed;
}

void BitVector_filter(BitVector *into, const BitVector *by)
{
    uint32_t shared = wordsFor(by->bits);
    for (uint32_t i = 0; i < wordsFor(into->bits); i++)
        into->words[i] &= i < shared ? by->words[i] : 0;
}

void BitVector_exclude(BitVector *from, const BitVector *what)
{
    uint32_t words = wordsFor(from->bits);
    if (wordsFor(what->bits) < words)
        words = wordsFor(what->bits);
    for (uint32_t i = 0; i < words; i++)
        from->words[i] &= ~what->words[i];
}

uint32_t BitVector_find(const BitVector *b, uint32_t from, bool value)
{
    if (from >= b->bits)
        return b->bits;
    uint64_t flip = value ? 0 : ~(uint64_t)0;
    uint32_t word = from / 64;
    uint64_t rest = (b->words[word] ^ flip) & ~(uint64_t)0 << from % 64;
    while (!rest) {
        if (++word == wordsFor(b->bits))
            return b->bits;
        rest = b->words[word] ^ flip;
    }
    return word * 64 + (uint32_t)__builtin_ctzll(rest);
}
