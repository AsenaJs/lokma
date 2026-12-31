#include "wtf.h"
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static Arena arena;
static jmp_buf failure;
static const char *expected;
static size_t calls, refuse, returned, requested;
static bool extend, checkingAppend;
static void *blocks[64];
static Vector(uint32_t) words;
static SegmentedVector(uint32_t, 2) pairs;
static uint32_t large;

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    assert(expected && !strcmp(expected, what));
    if (checkingAppend)
        _exit(42);
    longjmp(failure, 1);
}

void *Arena_allocate(Arena *a, size_t bytes)
{
    assert(a == &arena);
    requested = bytes;
    if (++calls == refuse)
        return NULL;
    void *data = calloc(1, bytes + 64);
    assert(data);
    assert(calls < 64);
    blocks[calls] = data;
    return data;
}

bool Arena_extend(Arena *a, void *data, size_t before, size_t after)
{
    assert(a == &arena && data && before < after);
    if (extend)
        assert(after - before <= 64);
    return extend;
}

void Arena_giveBack(Arena *a, void *data, size_t bytes)
{
    assert(a == &arena && data);
    returned = bytes;
    free(data);
}

static void contiguous(void)
{
    Vector_reserve(&arena, &words, 0);
    assert(!words.data && !calls);
    Vector_reserve(&arena, &words, 3);
    assert(words.capacity == 3 && requested == 12);
    uint32_t *start = words.data;
    extend = true;
    Vector_resize(&arena, &words, 16);
    assert(words.data == start && words.capacity == 16 && calls == 1);
    words.data[0] = 73;
    extend = false;
    expected = "memory of a compile";
    refuse = calls + 1;
    if (!setjmp(failure)) {
        Vector_append(&arena, &words, words.data[0]);
        abort();
    }
    assert(words.data == start && words.size == 16 && words.capacity == 16);
    assert(!returned && words.data[0] == 73);
    Vector_append(&arena, &words, words.data[0]);
    assert(words.capacity == 21 && returned == 64 && words.data[16] == 73);
    Vector_resize(&arena, &words, 22);
    assert(words.capacity == 27 && words.data[16] == 73 && !words.data[21]);
    Vector_resize(&arena, &words, 100);
    assert(words.capacity == 100 && words.data[0] == 73 && !words.data[99]);
    free(words.data);
}

static void limits(void)
{
    uint8_t byte = 7;
    size_t prior = calls;
    large = UINT32_MAX;
    assert(Vector_grow(&arena, &byte, &large, 0, 1) == &byte);
    assert(large == UINT32_MAX && calls == prior);
    expected = "memory of a compile";
    large--;
    refuse = calls + 1;
    if (!setjmp(failure)) {
        Vector_grow(&arena, &byte, &large, UINT32_MAX, 1);
        abort();
    }
    assert(requested == UINT32_MAX && large == UINT32_MAX - 1 && byte == 7);
    expected = "a vector of a compile is too large";
    large = 1;
    if (!setjmp(failure)) {
        Vector_reserveBuffer(&arena, &byte, &large, 2, SIZE_MAX / 2 + 1);
        abort();
    }
    assert(large == 1 && calls == prior + 1 && byte == 7);
}

static void segmented(void)
{
    uint32_t *first = SegmentedVector_append(&arena, &pairs, 41);
    uint32_t (*table)[2] = *pairs.segments;
    void *old = pairs.segments;
    uint32_t capacity = pairs.segmentCapacity;
    size_t prior = returned;
    expected = "memory of a compile";
    for (unsigned step = 1; step <= 3; ++step) {
        refuse = calls + step;
        if (!setjmp(failure)) {
            SegmentedVector_reserveSegments(&arena, &pairs, 2 * (capacity + 1));
            abort();
        }
        for (unsigned i = 1; i < step; ++i)
            free(blocks[calls - i]);
        assert(old == pairs.segments && pairs.segmentCapacity == capacity && pairs.segmentCount == 1);
        assert(*pairs.segments == table && *first == 41 && pairs.size == 1 && returned == prior);
    }
    SegmentedVector_grow(&arena, &pairs, 2 * (capacity + 1));
    assert(pairs.segmentCount == capacity + 1 && returned == capacity * sizeof(void *));
    assert(SegmentedVector_at(&pairs, 0) == first && *first == 41);
    *SegmentedVector_last(&pairs) = 82;
    SegmentedVector_removeLast(&pairs);
    SegmentedVector_grow(&arena, &pairs, 2 * (capacity + 1));
    assert(!*SegmentedVector_last(&pairs));
    for (uint32_t i = 0; i < pairs.segmentCount; ++i)
        free(pairs.segments[i]);
    free(pairs.segments);
}

enum Operation { trap, append, appendSegmented };

static int childStatus(enum Operation operation)
{
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        if (operation == trap)
            __builtin_trap();
        checkingAppend = true;
        expected = "a vector of a compile is too large";
        Vector(uint8_t) v = { .size = UINT32_MAX, .capacity = UINT32_MAX };
        SegmentedVector(uint8_t, 2) s = { .size = UINT32_MAX };
        if (operation == appendSegmented)
            SegmentedVector_append(&arena, &s, 0);
        else
            Vector_append(&arena, &v, 0);
        _exit(1);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    return status;
}

int main(void)
{
    contiguous();
    limits();
    segmented();
    int control = childStatus(trap);
    assert(WIFSIGNALED(control));
    for (enum Operation op = append; op <= appendSegmented; ++op) {
        int status = childStatus(op);
        assert((WIFSIGNALED(status) && WTERMSIG(status) == WTERMSIG(control)) || (WIFEXITED(status) && WEXITSTATUS(status) == 42));
    }
}
