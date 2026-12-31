#include "wtf.h"

static uint32_t Vector_nextCapacity(uint32_t current, uint32_t wanted)
{
    uint64_t next = (uint64_t)current + current / 4 + 1;
    if (next < 16)
        next = 16;
    if (next < wanted)
        next = wanted;
    return next > UINT32_MAX ? UINT32_MAX : (uint32_t)next;
}

static void *Vector_allocate(Arena *arena, size_t bytes)
{
    void *result = Arena_allocate(arena, bytes);
    if (!result)
        crashBecauseMemoryIsExhausted("memory of a compile");
    return result;
}

void *Vector_reserveBuffer(Arena *arena, void *data, uint32_t *capacity, uint32_t wanted, size_t item)
{
    if (wanted <= *capacity)
        return data;
    if (!item || item > SIZE_MAX / wanted)
        crashBecauseMemoryIsExhausted("a vector of a compile is too large");

    size_t before = *capacity * item;
    size_t after = wanted * item;
    if (!data || !Arena_extend(arena, data, before, after)) {
        void *replacement = Vector_allocate(arena, after);
        if (data) {
            memcpy(replacement, data, before);
            Arena_giveBack(arena, data, before);
        }
        data = replacement;
    }
    *capacity = wanted;
    return data;
}

void *Vector_grow(Arena *arena, void *data, uint32_t *capacity, uint32_t wanted, size_t item)
{
    if (wanted <= *capacity)
        return data;
    return Vector_reserveBuffer(arena, data, capacity, Vector_nextCapacity(*capacity, wanted), item);
}

void *SegmentedVector_expand(Arena *arena, void *segments, uint32_t *segmentCount, uint32_t *segmentCapacity, uint32_t wanted, size_t segmentBytes)
{
    if (wanted <= *segmentCount)
        return segments;
    if (!segmentBytes)
        crashBecauseMemoryIsExhausted("a vector of a compile is too large");

    uint32_t capacity = *segmentCapacity;
    unsigned char *table = segments;
    if (wanted > capacity) {
        capacity = Vector_nextCapacity(capacity, wanted);
        table = Vector_allocate(arena, capacity * sizeof(void *));
        if (segments)
            memcpy(table, segments, *segmentCount * sizeof(void *));
    }
    for (uint32_t i = *segmentCount; i < wanted; ++i) {
        void *segment = Vector_allocate(arena, segmentBytes);
        memcpy(table + i * sizeof segment, &segment, sizeof segment);
    }
    if (segments && table != segments)
        Arena_giveBack(arena, segments, *segmentCapacity * sizeof(void *));
    *segmentCapacity = capacity;
    *segmentCount = wanted;
    return table;
}
