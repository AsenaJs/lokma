/// wtf/InterferenceGraph.h and LikelyDenseUnsignedIntegerSet.h (two-clause BSD), the iterable kinds: every edge stands with both of its ends.
#include "GraphInternal.h"

/// Either bits from `min` on, a multiple of 64, or a set; it changes from one to the other when that halves its memory at least.
typedef struct LikelyDenseSet { BitVector bitVector; HashSet hashSet; bool isHashSet; uint32_t size, min, max; } LikelyDenseSet;

struct InterferenceGraph {
    Arena *arena;
    uint32_t members, size;
    BitVector square;
    LikelyDenseSet *sets;
};

static uint32_t LikelyDenseSet_indexBytes(const InterferenceGraph *g) { return g->members < UINT16_MAX ? 2 : 4; }

static uint32_t estimateHashSetSize(uint32_t size, uint32_t indexBytes)
{
    const uint32_t hashSetEstimatedOccupancyOverhead = 3;
    return (size < 8 ? 8 : size) * hashSetEstimatedOccupancyOverhead * indexBytes;
}

static void LikelyDenseSet_transitionToHashSet(Arena *arena, LikelyDenseSet *s)
{
    s->hashSet = (HashSet){ 0 };
    for (uint32_t i = BitVector_find(&s->bitVector, 0, true); i < s->bitVector.bits; i = BitVector_find(&s->bitVector, i + 1, true))
        HashSet_add(arena, &s->hashSet, i + s->min);
    s->bitVector = (BitVector){ 0 };
    s->isHashSet = true;
}

static void LikelyDenseSet_transitionToBitVector(Arena *arena, LikelyDenseSet *s)
{
    s->bitVector = newBitVector(arena, s->max - s->min + 1);
    for (uint32_t i = 0; i < s->hashSet.size; i++)
        addNode(&s->bitVector, (uint32_t)s->hashSet.entries[i].key - s->min);
    s->hashSet = (HashSet){ 0 };
    s->isHashSet = false;
}

static bool LikelyDenseSet_contains(const LikelyDenseSet *s, uint32_t value)
{
    if (s->isHashSet)
        return HashSet_contains(&s->hashSet, value);
    return value >= s->min && BitVector_get(&s->bitVector, value - s->min);
}

static bool LikelyDenseSet_add(Arena *arena, LikelyDenseSet *s, uint32_t value, uint32_t indexBytes)
{
    if (LikelyDenseSet_contains(s, value))
        return false;
    uint32_t roundedDown = value & ~63u, oldMin = s->min;
    bool isFirst = !s->size++;
    s->min = isFirst || roundedDown < s->min ? roundedDown : s->min;
    s->max = isFirst || value > s->max ? value : s->max;
    uint32_t bitVectorSize = (s->max - s->min) / 8;
    if (s->isHashSet) {
        HashSet_add(arena, &s->hashSet, value);
        uint32_t hashSetSize = s->hashSet.capacity * 2 * indexBytes;
        if (bitVectorSize * 2 < hashSetSize)
            LikelyDenseSet_transitionToBitVector(arena, s);
        return true;
    }
    if (!isFirst && estimateHashSetSize(s->size, indexBytes) * 2 < bitVectorSize) {
        uint32_t newMin = s->min;
        s->min = oldMin;
        LikelyDenseSet_transitionToHashSet(arena, s);
        s->min = newMin;
        HashSet_add(arena, &s->hashSet, value);
        return true;
    }
    if (!isFirst && s->min < oldMin) {
        uint32_t shift = (oldMin - s->min) / 64, words = (s->bitVector.bits + 63) / 64;
        BitVector_ensure(arena, &s->bitVector, s->bitVector.bits + shift * 64);
        memmove(s->bitVector.words + shift, s->bitVector.words, words * sizeof *s->bitVector.words);
        memset(s->bitVector.words, 0, shift * sizeof *s->bitVector.words);
    }
    BitVector_set(arena, &s->bitVector, value - s->min);
    return true;
}

InterferenceGraph *InterferenceGraph_new(Arena *arena, uint32_t members)
{
    InterferenceGraph *g = Arena_allocate(arena, sizeof *g);
    g->arena = arena;
    g->members = members;
    if (members < maxSizeForSmallInterferenceGraph)
        g->square = newBitVector(arena, members * members);
    else
        g->sets = newArray(arena, members, sizeof *g->sets);
    return g;
}

static bool addOneWay(InterferenceGraph *g, uint32_t u, uint32_t v)
{
    bool isNew = g->sets ? LikelyDenseSet_add(g->arena, &g->sets[u], v, LikelyDenseSet_indexBytes(g)) : addNode(&g->square, u * g->members + v);
    g->size += isNew;
    return isNew;
}

bool InterferenceGraph_add(InterferenceGraph *g, uint32_t u, uint32_t v)
{
    bool isNew = addOneWay(g, u, v);
    addOneWay(g, v, u);
    return isNew;
}

bool InterferenceGraph_contains(const InterferenceGraph *g, uint32_t u, uint32_t v)
{
    return g->sets ? LikelyDenseSet_contains(&g->sets[u], v) : BitVector_get(&g->square, u * g->members + v);
}

uint32_t InterferenceGraph_next(const InterferenceGraph *g, uint32_t u, uint32_t *at)
{
    if (!g->sets) {
        uint32_t begin = u * g->members, found = *at < g->members ? BitVector_find(&g->square, begin + *at, true) : NoNode;
        if (found >= begin + g->members)
            return NoNode;
        *at = found - begin + 1;
        return found - begin;
    }
    const LikelyDenseSet *s = &g->sets[u];
    if (s->isHashSet)
        return *at < s->hashSet.size ? (uint32_t)s->hashSet.entries[(*at)++].key : NoNode;
    uint32_t found = *at < s->bitVector.bits ? BitVector_find(&s->bitVector, *at, true) : NoNode;
    if (found >= s->bitVector.bits)
        return NoNode;
    *at = found + 1;
    return found + s->min;
}

void InterferenceGraph_mayClear(InterferenceGraph *g, uint32_t u)
{
    if (g->sets)
        g->sets[u] = (LikelyDenseSet){ 0 };
}

uint32_t InterferenceGraph_size(const InterferenceGraph *g) { return g->size; }
