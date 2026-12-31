/// The containers of wtf_graph.h, each driven by random operations beside the same thing in plain arrays, and LEB128 against the standard's own examples and there and back.
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "wtf_graph_random.h"

typedef struct Wide { uint64_t a, b; } Wide;
static bool equalWide(const void *a, const void *b) { return !memcmp(a, b, sizeof(Wide)); }

static void keyMap(Arena *arena)
{
    enum { range = 200 };
    static Wide keys[range], copies[range];
    KeyMap m = { .equal = equalWide };
    uint32_t order[range], size = 0;
    uintptr_t values[range];
    uint32_t hashes = below(3) ? 1000 : 1 + below(5);
    for (uint32_t i = 0; i < range; i++)
        keys[i] = copies[i] = (Wide){ i % 14, i / 14 };
    for (uint32_t step = 0; step < 600; step++) {
        uint32_t key = below(range), at = 0;
        uint64_t hash = key % hashes;
        while (at < size && order[at] != key)
            at++;
        KeyMapEntry *found = KeyMap_find(&m, hash, &copies[key]);
        check(!found == (at == size) && (!found || found->value == values[at]));
        if (below(3)) {
            bool isNew;
            KeyMapEntry *entry = KeyMap_add(arena, &m, hash, &keys[key], below(9) ? &isNew : (isNew = !found, NULL));
            check(isNew == !found && (isNew ? !entry->value : entry->value == values[at]) && entry->key == &keys[key]);
            if (isNew)
                order[size++] = key;
            entry->value = values[at] = step + 1;
        } else if (found) {
            KeyMap_remove(&m, found);
            size--;
            memmove(order + at, order + at + 1, (size - at) * sizeof *order);
            memmove(values + at, values + at + 1, (size - at) * sizeof *values);
        }
        check(m.size == size);
        for (uint32_t i = 0; i < size; i++)
            check(m.entries[i].key == &keys[order[i]] && m.entries[i].value == values[i]);
    }
}

static void sparseSet(Arena *arena)
{
    uint32_t capacity = 1 + below(100), size = 0;
    IndexSparseSet s;
    IndexSparseSet_init(arena, &s, capacity);
    bool *there = calloc(capacity, 1);
    uintptr_t *values = calloc(capacity, sizeof *values);
    for (uint32_t step = 0; step < 500; step++) {
        uint32_t key = below(capacity);
        switch (below(step % 50 ? 4 : 6)) {
        case 0:
            check(IndexSparseSet_add(&s, key, step) == !there[key]);
            if (!there[key])
                values[key] = step;
            size += !there[key];
            there[key] = true;
            break;
        case 1:
            check(IndexSparseSet_set(&s, key, step) == !there[key]);
            values[key] = step;
            size += !there[key];
            there[key] = true;
            break;
        case 2:
        case 3:
            check(IndexSparseSet_remove(&s, key) == there[key]);
            size -= there[key];
            there[key] = false;
            break;
        case 4:
            IndexSparseSet_sort(&s);
            for (uint32_t i = 1; i < s.size; i++)
                check(s.member[i - 1] < s.member[i]);
            break;
        case 5:
            IndexSparseSet_clear(&s);
            memset(there, 0, capacity);
            size = 0;
            break;
        }
        check(s.size == size);
        for (uint32_t i = 0; i < capacity; i++) {
            uintptr_t *value = IndexSparseSet_get(&s, i);
            check(!value == !there[i] && IndexSparseSet_contains(&s, i) == there[i] && (!value || *value == values[i]));
        }
    }
    free(there);
    free(values);
}

static void rangeSet(Arena *arena)
{
    enum { size = 300 };
    bool points[size + 1] = { 0 };
    RangeSet s = { 0 }, other = { 0 };
    uint32_t longest = 1 + below(30);
    for (uint32_t step = 0; step < 60; step++) {
        uint32_t begin = below(size), end = begin + below(longest + 1);
        if (end > size)
            end = size;
        bool all = begin < end, any = false;
        for (uint32_t i = begin; i < end; i++) {
            all &= points[i];
            any |= points[i];
        }
        if (below(2)) {
            check(RangeSet_overlaps(&s, (Range){ begin, end }) == any);
            check(RangeSet_contains(&s, (Range){ begin, end }) == all);
        }
        if (below(8))
            RangeSet_add(arena, &s, (Range){ begin, end });
        else {
            RangeSet_clear(&other);
            RangeSet_add(arena, &other, (Range){ begin, end });
            RangeSet_addAll(arena, &s, &other);
        }
        memset(points + begin, 1, end - begin);
        if (below(4))
            continue;
        RangeSet_compact(&s);
        uint32_t at = 0;
        for (uint32_t i = 0; i < size;) {
            uint32_t from = i;
            while (i < size && points[i])
                i++;
            if (from == i++)
                continue;
            check(at < s.ranges.size && s.ranges.data[at].begin == from && s.ranges.data[at].end == i - 1);
            at++;
        }
        check(at == s.ranges.size);
    }
}

static uint32_t highest;
static uint64_t atHeight[IntervalSet_maxDepth];

static void sameIntervals(IntervalSet *s, const uint32_t *owner, const uint32_t *begin, const uint32_t *end, uint32_t points)
{
    uint32_t point = 0;
    for (IntervalSetIterator i = IntervalSet_begin(s); i.depth; IntervalSetIterator_next(&i)) {
        while (!owner[point])
            point++;
        check(i.interval.begin == begin[point] && i.interval.begin == point && i.interval.end == end[point] && *i.value == owner[point]);
        point = i.interval.end;
    }
    while (point < points)
        check(!owner[point++]);
}

/// `owner` holds the value of the interval that covers a point, 0 if none does.
static void intervalSet(Arena *arena, uint32_t points, uint32_t steps, uint32_t longest)
{
    IntervalSet s = { 0 };
    uint32_t *owner = calloc(points + 1, 4), *begin = calloc(points + 1, 4), *end = calloc(points + 1, 4);
    if (below(2)) {
        Vector(Interval) run = { 0 };
        for (uint32_t at = below(5); at < points / 2;) {
            uint32_t to = at + 1 + below(longest);
            Vector_append(arena, &run, { at, to });
            for (uint32_t i = at; i < to; i++) {
                owner[i] = 7;
                begin[i] = at;
                end[i] = to;
            }
            at = to + below(3) * below(20);
        }
        IntervalSet_build(arena, &s, run.data, run.size, 7);
        sameIntervals(&s, owner, begin, end, points);
    }
    uint32_t inserting = 1;
    for (uint32_t step = 0; step < steps; step++) {
        if (!below(steps / 6 + 1))
            inserting = below(4);
        uint32_t from = below(points), to = from + 1 + below(longest), first = from;
        if (below(3) == 0)
            to = from + 1 + below(points / 4);
        if (to > points)
            to = points;
        while (first < to && !owner[first])
            first++;
        Interval with = { from, to }, found = { 0 };
        uint32_t value = 0;
        check(IntervalSet_hasOverlap(&s, with) == (first < to));
        check(IntervalSet_find(&s, with, &found, &value) == (first < to));
        if (first < to) {
            check(found.begin == begin[first] && found.end == end[first] && value == owner[first]);
            if (!below(inserting + 1)) {
                IntervalSet_erase(&s, found);
                memset(owner + found.begin, 0, (found.end - found.begin) * sizeof *owner);
            }
        } else if (inserting) {
            IntervalSet_insert(arena, &s, with, step + 1);
            for (uint32_t i = from; i < to; i++) {
                owner[i] = step + 1;
                begin[i] = from;
                end[i] = to;
            }
        }
        if (s.height > highest)
            highest = s.height;
        atHeight[s.height]++;
        if (!below(steps / 20 + 1))
            sameIntervals(&s, owner, begin, end, points);
    }
    sameIntervals(&s, owner, begin, end, points);
    for (uint32_t point = 0; point < points; point++) {
        if (owner[point]) {
            Interval gone = { begin[point], end[point] };
            IntervalSet_erase(&s, gone);
            check(!IntervalSet_hasOverlap(&s, gone));
            point = gone.end - 1;
        }
    }
    check(IntervalSet_isEmpty(&s) && !s.root && !s.height && !IntervalSet_begin(&s).depth);
    IntervalSet_insert(arena, &s, (Interval){ 3, 4 }, 9);
    check(IntervalSet_hasOverlap(&s, (Interval){ 0, 4 }) && !IntervalSet_hasOverlap(&s, (Interval){ 4, 5 }));
    free(owner);
    free(begin);
    free(end);
}

static void priorityQueue(Arena *arena)
{
    enum { most = 300 };
    uint64_t waiting[most];
    bool taken[most] = { 0 };
    PriorityQueue q = { 0 };
    uint32_t added = 0, removed = 0, range = 1 + below(400), item;
    uint64_t priority;
    while (removed < most) {
        if (added < most && below(5) > 1) {
            waiting[added] = (uint64_t)below(range) << below(40);
            PriorityQueue_enqueue(arena, &q, waiting[added], added);
            added++;
            continue;
        }
        check(PriorityQueue_isEmpty(&q) == (added == removed));
        bool some = PriorityQueue_dequeue(&q, &priority, &item);
        check(some == (added != removed));
        if (!some)
            continue;
        check(item < added && !taken[item] && waiting[item] == priority);
        taken[item] = true;
        removed++;
        for (uint32_t i = 0; i < added; i++)
            check(taken[i] || waiting[i] <= priority);
    }
}

static uint64_t edgesSeen;

static void interference(Arena *arena, uint32_t members, uint32_t steps)
{
    InterferenceGraph *g = InterferenceGraph_new(arena, members);
    bool *edges = calloc(members, members);
    uint32_t size = 0, near = below(3) ? members : 100;
    for (uint32_t step = 0; step < steps; step++) {
        uint32_t u = below(4) ? below(5) * (members - 1) / 4 : below(members), v = below(3) ? (u + below(near)) % members : below(members);
        if (u == v)
            continue;
        check(InterferenceGraph_contains(g, u, v) == edges[u * members + v] && InterferenceGraph_contains(g, v, u) == edges[u * members + v]);
        check(InterferenceGraph_add(g, u, v) == !edges[u * members + v]);
        size += 2 * !edges[u * members + v];
        edges[u * members + v] = edges[v * members + u] = true;
        check(InterferenceGraph_size(g) == size);
    }
    bool *seen = malloc(members);
    for (uint32_t u = 0; u < members; u++) {
        memset(seen, 0, members);
        for (uint32_t at = 0, v; (v = InterferenceGraph_next(g, u, &at)) != NoNode;) {
            check(v < members && !seen[v]);
            seen[v] = true;
            edgesSeen++;
        }
        check(!memcmp(seen, edges + (size_t)u * members, members));
        for (uint32_t v = 0; v < members; v += 1 + members / 97)
            check(InterferenceGraph_contains(g, u, v) == seen[v]);
        if (u % 3 == 0)
            InterferenceGraph_mayClear(g, u);
    }
    free(seen);
    free(edges);
}

static bool stops(const uint8_t *bytes, uint32_t size, bool isSigned)
{
    pid_t child = fork();
    check(child >= 0);
    if (!child) {
        fclose(stderr);
        uint32_t at = 0;
        if (isSigned)
            LEB_getSigned(bytes, size, &at);
        else
            LEB_getUnsigned(bytes, size, &at);
        _exit(0);
    }
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    check(result == child);
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}

static void leb(Arena *arena)
{
    LEBBytes b = { 0 };
    uint32_t at = 0;
    LEB_putUnsigned(arena, &b, 624485);
    LEB_putSigned(arena, &b, -123456);
    static const uint8_t known[] = { 0xe5, 0x8e, 0x26, 0xc0, 0xbb, 0x78 };
    check(b.size == sizeof known && !memcmp(b.data, known, sizeof known));
    uint64_t values[200];
    for (uint32_t i = 0; i < 200; i++) {
        uint64_t mixed = (uint64_t)below(UINT32_MAX) << 32 ^ (uint64_t)below(UINT32_MAX) << 11;
        values[i] = i < 128 ? ((uint64_t)1 << i / 2) - i % 2 : mixed >> below(64);
        if (!below(3))
            values[i] = ~values[i];
        LEB_putUnsigned(arena, &b, values[i]);
        LEB_putSigned(arena, &b, (int64_t)values[i]);
    }
    uint8_t *exact = malloc(b.size);
    memcpy(exact, b.data, b.size);
    check(LEB_getUnsigned(exact, b.size, &at) == 624485 && LEB_getSigned(exact, b.size, &at) == -123456 && at == 6);
    for (uint32_t i = 0; i < 200; i++) {
        check(LEB_getUnsigned(exact, b.size, &at) == values[i]);
        check(LEB_getSigned(exact, b.size, &at) == (int64_t)values[i]);
    }
    check(at == b.size);
    free(exact);
}

static void brokenLeb(void)
{
    static const uint8_t open[] = { 0x80, 0x80, 0x80 }, wide[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02 }, endless[12] = { [0 ... 11] = 0x80 };
    static const uint8_t largest[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01 };
    uint32_t at = 0;
    check(LEB_getUnsigned(largest, 10, &at) == UINT64_MAX && at == 10);
    for (uint32_t isSigned = 0; isSigned < 2; isSigned++)
        check(stops(open, 3, isSigned) && stops(open, 0, isSigned) && stops(wide, 10, isSigned) && stops(endless, 12, isSigned));
}

void testRest(uint64_t rounds)
{
    brokenLeb();
    for (uint64_t s = 1; s <= rounds / 4; s++) {
        seedWith(s + 2000000);
        Arena arena;
        Arena_begin(&arena);
        keyMap(&arena);
        sparseSet(&arena);
        rangeSet(&arena);
        priorityQueue(&arena);
        leb(&arena);
        intervalSet(&arena, 20 + below(2000), 600, 1 + below(9));
        if (s % 40 == 0)
            intervalSet(&arena, 60000, 40000, 2);
        interference(&arena, s % 4 ? 1 + below(399) : 400 + below(300), 1500);
        if (s % 100 == 0)
            interference(&arena, 6000, 20000);
        Arena_end(&arena);
    }
    printf("containers: ok; %llu ends of edges; interval trees up to height %u:", (unsigned long long)edgesSeen, highest);
    for (uint32_t i = 0; i <= highest; i++)
        printf(" %llu", (unsigned long long)atHeight[i]);
    printf("\n");
}

static double nanoseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

void measureRest(void)
{
    double best[2] = { 1e30, 1e30 };
    enum { count = 5000 };
    uint32_t sum = 0;
    size_t bytes = 0;
    for (uint32_t round = 0; round < 20; round++) {
        seedWith(round % 3 + 1);
        Arena arena;
        Arena_begin(&arena);
        IntervalSet s = { 0 };
        double start = nanoseconds();
        for (uint32_t i = 0; i < count; i++) {
            uint32_t at = i * 7919u % count * 4;
            IntervalSet_insert(&arena, &s, (Interval){ at, at + 3 }, i);
        }
        double middle = nanoseconds();
        for (uint32_t i = 0; i < 10 * count; i++) {
            uint32_t at = below(4 * count);
            sum += IntervalSet_hasOverlap(&s, (Interval){ at, at + 1 });
        }
        double end = nanoseconds();
        best[0] = (middle - start) / count < best[0] ? (middle - start) / count : best[0];
        best[1] = (end - middle) / (10 * count) < best[1] ? (end - middle) / (10 * count) : best[1];
        bytes = arena.bytes;
        Arena_end(&arena);
    }
    printf("IntervalSet with %d: insert %.1f ns, hasOverlap %.1f ns, %.1f bytes an interval (%u hits)\n", count, best[0], best[1], (double)bytes / count, sum);
}
