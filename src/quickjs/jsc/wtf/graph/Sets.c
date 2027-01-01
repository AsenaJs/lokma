/// wtf/IndexSparseSet.h (Briggs' sparse set), RangeSet.h, PriorityQueue.h and LEBDecoder.h (two-clause BSD).
#include <stdlib.h>

#include "GraphInternal.h"

void IndexSparseSet_init(Arena *arena, IndexSparseSet *s, uint32_t capacity)
{
    *s = (IndexSparseSet){ .capacity = capacity };
    s->place = newArray(arena, capacity, sizeof *s->place);
    s->member = newArray(arena, capacity, sizeof *s->member);
    s->value = newArray(arena, capacity, sizeof *s->value);
}

uintptr_t *IndexSparseSet_get(const IndexSparseSet *s, uint32_t key)
{
    return IndexSparseSet_contains(s, key) ? &s->value[s->place[key]] : NULL;
}

bool IndexSparseSet_add(IndexSparseSet *s, uint32_t key, uintptr_t value)
{
    if (IndexSparseSet_contains(s, key))
        return false;
    s->place[key] = s->size;
    s->member[s->size] = key;
    s->value[s->size++] = value;
    return true;
}

bool IndexSparseSet_set(IndexSparseSet *s, uint32_t key, uintptr_t value)
{
    if (IndexSparseSet_add(s, key, value))
        return true;
    s->value[s->place[key]] = value;
    return false;
}

bool IndexSparseSet_remove(IndexSparseSet *s, uint32_t key)
{
    if (!IndexSparseSet_contains(s, key))
        return false;
    uint32_t position = s->place[key], last = --s->size;
    s->place[s->member[last]] = position;
    s->member[position] = s->member[last];
    s->value[position] = s->value[last];
    return true;
}

static void IndexSparseSet_swap(IndexSparseSet *s, uint32_t a, uint32_t b)
{
    uint32_t member = s->member[a];
    uintptr_t value = s->value[a];
    s->member[a] = s->member[b];
    s->value[a] = s->value[b];
    s->member[b] = member;
    s->value[b] = value;
}

static void IndexSparseSet_siftDown(IndexSparseSet *s, uint32_t location, uint32_t size)
{
    for (uint32_t child; (child = location * 2 + 1) < size; location = child) {
        if (child + 1 < size && s->member[child] < s->member[child + 1])
            child++;
        if (s->member[location] >= s->member[child])
            return;
        IndexSparseSet_swap(s, location, child);
    }
}

void IndexSparseSet_sort(IndexSparseSet *s)
{
    for (uint32_t i = s->size / 2; i--;)
        IndexSparseSet_siftDown(s, i, s->size);
    for (uint32_t size = s->size; size > 1;) {
        IndexSparseSet_swap(s, 0, --size);
        IndexSparseSet_siftDown(s, 0, size);
    }
    for (uint32_t i = 0; i < s->size; i++)
        s->place[s->member[i]] = i;
}

static bool subsumesNonEmpty(Range a, Range b) { return a.begin <= b.begin && a.end >= b.end; }

void RangeSet_add(Arena *arena, RangeSet *s, Range r)
{
    if (r.begin == r.end)
        return;
    if (s->ranges.size && subsumesNonEmpty(Vector_last(&s->ranges), r))
        return;
    bool hasRoom = s->ranges.size + 1 < s->ranges.capacity;
    s->needsCompact = true;
    Vector_append(arena, &s->ranges, r);
    if (!hasRoom)
        RangeSet_compact(s);
}

void RangeSet_addAll(Arena *arena, RangeSet *s, const RangeSet *other)
{
    for (uint32_t i = 0; i < other->ranges.size; i++)
        RangeSet_add(arena, s, other->ranges.data[i]);
}

static int compareRanges(const void *a, const void *b)
{
    const Range *left = a, *right = b;
    return (left->begin > right->begin) - (left->begin < right->begin);
}

void RangeSet_compact(RangeSet *s)
{
    if (!s->needsCompact)
        return;
    s->needsCompact = false;
    if (!s->ranges.size)
        return;
    qsort(s->ranges.data, s->ranges.size, sizeof *s->ranges.data, compareRanges);
    Range *last = s->ranges.data;
    for (uint32_t i = 1; i < s->ranges.size; i++) {
        Range range = s->ranges.data[i];
        if (range.end <= last->end)
            continue;
        if (range.begin <= last->end)
            last->end = range.end;
        else
            *++last = range;
    }
    s->ranges.size = (uint32_t)(last - s->ranges.data) + 1;
}

static const Range *RangeSet_findRange(RangeSet *s, Range r)
{
    if (r.begin == r.end)
        return NULL;
    RangeSet_compact(s);
    for (uint32_t i = 0; i < s->ranges.size; i++) {
        if (Range_overlaps(s->ranges.data[i], r))
            return &s->ranges.data[i];
    }
    return NULL;
}

bool RangeSet_contains(RangeSet *s, Range r)
{
    const Range *found = RangeSet_findRange(s, r);
    return found && subsumesNonEmpty(*found, r);
}

bool RangeSet_overlaps(RangeSet *s, Range r) { return RangeSet_findRange(s, r); }

static void PriorityQueue_swap(PriorityQueue *q, uint32_t a, uint32_t b)
{
    __typeof__(*q->heap.data) item = q->heap.data[a];
    q->heap.data[a] = q->heap.data[b];
    q->heap.data[b] = item;
}

void PriorityQueue_enqueue(Arena *arena, PriorityQueue *q, uint64_t priority, uint32_t item)
{
    uint32_t location = q->heap.size;
    Vector_append(arena, &q->heap, { priority, item });
    while (location) {
        uint32_t parent = (location - 1) / 2;
        if (q->heap.data[parent].priority >= q->heap.data[location].priority)
            return;
        PriorityQueue_swap(q, parent, location);
        location = parent;
    }
}

bool PriorityQueue_dequeue(PriorityQueue *q, uint64_t *priority, uint32_t *item)
{
    if (!q->heap.size)
        return false;
    if (priority)
        *priority = q->heap.data[0].priority;
    *item = q->heap.data[0].item;
    uint32_t size = --q->heap.size;
    q->heap.data[0] = q->heap.data[size];
    for (uint32_t location = 0, child; (child = location * 2 + 1) < size; location = child) {
        if (child + 1 < size && q->heap.data[child].priority < q->heap.data[child + 1].priority)
            child++;
        if (q->heap.data[location].priority >= q->heap.data[child].priority)
            break;
        PriorityQueue_swap(q, location, child);
    }
    return true;
}

void LEB_putUnsigned(Arena *arena, LEBBytes *to, uint64_t value)
{
    while (value >= 0x80) {
        Vector_append(arena, to, (uint8_t)(value | 0x80));
        value >>= 7;
    }
    Vector_append(arena, to, (uint8_t)value);
}

void LEB_putSigned(Arena *arena, LEBBytes *to, int64_t value)
{
    while (value < -0x40 || value >= 0x40) {
        Vector_append(arena, to, (uint8_t)(value | 0x80));
        value >>= 7;
    }
    Vector_append(arena, to, (uint8_t)(value & 0x7f));
}

enum { maxByteLength = 10 };

/// The bits of all bytes and how many there are; the byte that ends the number is the last. A number that ends within the next eight bytes is taken out of one word.
static uint64_t LEB_payload(const uint8_t *bytes, uint32_t size, uint32_t *at, uint32_t *numBits, uint8_t *last)
{
    uint64_t result = 0, window;
    if (*at < size && size - *at >= sizeof window) {
        memcpy(&window, bytes + *at, sizeof window);
        uint64_t terminators = ~window & 0x8080808080808080u;
        if (terminators) {
            terminators &= -terminators;
            uint32_t length = ((uint32_t)__builtin_ctzll(terminators) + 1) / 8;
            window &= terminators - 1;
            for (uint32_t i = 0; i < sizeof window; i++)
                result |= window >> i & (uint64_t)0x7f << 7 * i;
            *at += length;
            *numBits = 7 * length;
            *last = bytes[*at - 1];
            return result;
        }
    }
    for (*numBits = 0;; *numBits += 7) {
        RELEASE_ASSERT(*at < size && *numBits < 7 * maxByteLength);
        *last = bytes[(*at)++];
        result |= (uint64_t)(*last & 0x7f) << *numBits;
        if (!(*last & 0x80))
            break;
    }
    *numBits += 7;
    return result;
}

uint64_t LEB_getUnsigned(const uint8_t *bytes, uint32_t size, uint32_t *at)
{
    if (*at < size && bytes[*at] < 0x80)
        return bytes[(*at)++];
    uint32_t numBits;
    uint8_t last;
    uint64_t result = LEB_payload(bytes, size, at, &numBits, &last);
    RELEASE_ASSERT(numBits < 7 * maxByteLength || last <= 1);
    return result;
}

int64_t LEB_getSigned(const uint8_t *bytes, uint32_t size, uint32_t *at)
{
    uint32_t numBits;
    uint8_t last;
    uint64_t result = LEB_payload(bytes, size, at, &numBits, &last);
    RELEASE_ASSERT(numBits < 7 * maxByteLength || !last || last == 0x7f);
    if (numBits < 64 && last & 0x40)
        result |= ~(uint64_t)0 << numBits;
    return (int64_t)result;
}
