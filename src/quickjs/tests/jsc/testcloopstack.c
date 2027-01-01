#include "testing.h"
#include "CLoopStack.h"
#include "code_block.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    fprintf(stderr, "out of memory: %s\n", what);
    abort();
}
_Noreturn void Heap_crash(const char *file, int line, const char *message)
{
    fprintf(stderr, "%s:%d: %s\n", file, line, message);
    abort();
}
static VMFields fakeVMFields;
VMFields *VM_fields(VM *vm)
{
    (void)vm;
    return &fakeVMFields;
}

typedef struct RecordedRange {
    const void *begin;
    const void *end;
} RecordedRange;

enum { maxRecordedRanges = 32 };
static RecordedRange recordedRanges[maxRecordedRanges];
static size_t recordedRangeCount;

void ConservativeRoots_add(ConservativeRoots *r, const void *begin, const void *end, void (*hook)(void *opaque, uintptr_t word), void *opaque)
{
    (void)r;
    if (recordedRangeCount < maxRecordedRanges)
        recordedRanges[recordedRangeCount++] = (RecordedRange){ begin, end };
    if (hook) {
        const uintptr_t *p = (const uintptr_t *)begin;
        const uintptr_t *e = (const uintptr_t *)end;
        for (; p < e; p++)
            hook(opaque, *p);
    }
}

static void *lastNotifiedLimit;
static uint32_t notifyCount;
void VMTraps_setCLoopStackLimit(VM *vm, void *limit)
{
    (void)vm;
    lastNotifiedLimit = limit;
    notifyCount++;
}

static void testReserveGrowAndCommitCount(void *a, void *b)
{
    (void)a, (void)b;
    size_t before = CLoopStack_committedByteCount();
    CLoopStack stack;
    CLoopStack_initialize(&stack, NULL, 256 * 1024);
    CHECK(stack.reservationBase != NULL);
    CHECK(stack.reservationSize >= 256 * 1024);
    CHECK(CLoopStack_highAddress(&stack) == stack.currentStackPointer);
    CHECK(CLoopStack_lowAddress(&stack) == CLoopStack_highAddress(&stack));
    CHECK(CLoopStack_committedByteCount() == before);

    EncodedJSValue *high = CLoopStack_highAddress(&stack);
    EncodedJSValue *target1 = high - 64;
    CHECK(CLoopStack_ensureCapacityFor(&stack, target1));
    CHECK(CLoopStack_committedByteCount() > before);
    CHECK(CLoopStack_containsAddress(&stack, target1));
    CHECK(!CLoopStack_containsAddress(&stack, high));
    for (EncodedJSValue *p = target1; p < high; p++)
        *p = (EncodedJSValue)(uintptr_t)(high - p);
    for (EncodedJSValue *p = target1; p < high; p++)
        CHECK(*p == (EncodedJSValue)(uintptr_t)(high - p));

    EncodedJSValue *target2 = high - (128 * 1024) / sizeof(EncodedJSValue);
    size_t midCommitted = CLoopStack_committedByteCount();
    CHECK(CLoopStack_ensureCapacityFor(&stack, target2));
    CHECK(CLoopStack_committedByteCount() > midCommitted);
    *target2 = 0x123456789abcdef0ULL;
    CHECK(*target2 == 0x123456789abcdef0ULL);

    CHECK(!CLoopStack_grow(&stack, CLoopStack_reservationTop(&stack) - 1));
    CHECK(!CLoopStack_grow(&stack, high + 1));

    CLoopStack_destroy(&stack);
    CHECK(CLoopStack_committedByteCount() == before);
}

static void testSoftReservedZoneAndMaxStackSize(void *a, void *b)
{
    (void)a, (void)b;
    CLoopStack stack;
    VM *fakeVM = (VM *)(uintptr_t)0x1000;
    notifyCount = 0;
    lastNotifiedLimit = NULL;
    CLoopStack_initialize(&stack, fakeVM, 256 * 1024);
    CHECK(notifyCount >= 1);
    CHECK(lastNotifiedLimit == CLoopStack_highAddress(&stack));

    CLoopStack_setSoftReservedZoneSize(&stack, 16 * 1024);
    CLoopStack_setMaxStackSize(&stack, 64 * 1024);

    EncodedJSValue *high = CLoopStack_highAddress(&stack);
    EncodedJSValue *insideLimit = high - (40 * 1024) / sizeof(EncodedJSValue);
    EncodedJSValue *beyondLimit = high - (56 * 1024) / sizeof(EncodedJSValue);
    CHECK(CLoopStack_ensureCapacityFor(&stack, insideLimit));
    CHECK(!CLoopStack_ensureCapacityFor(&stack, beyondLimit));
    CHECK(CLoopStack_isSafeToRecurse(&stack));

    CLoopStack_setCurrentStackPointer(&stack, insideLimit);
    CHECK(CLoopStack_isSafeToRecurse(&stack));

    CLoopStack_setMaxStackSize(&stack, 32 * 1024);
    CHECK(!CLoopStack_isSafeToRecurse(&stack));

    CLoopStack_setCurrentStackPointer(&stack, high);
    CLoopStack_setMaxStackSize(&stack, 128 * 1024);
    CHECK(CLoopStack_isSafeToRecurse(&stack));
    CHECK(CLoopStack_ensureCapacityFor(&stack, beyondLimit));

    CodeBlock fakeCB = { .numCalleeLocals = 1024 };
    CallFrame *topFrame = (CallFrame *)(void *)(high - (108 * 1024) / sizeof(EncodedJSValue));
    CHECK(CLoopStack_ensureCapacityFor(&stack, (EncodedJSValue *)(void *)topFrame));
    topFrame->codeBlock = &fakeCB;
    fakeVMFields.topCallFrame = topFrame;
    CHECK(!CLoopStack_isSafeToRecurse(&stack));
    fakeCB.numCalleeLocals = 16;
    CHECK(CLoopStack_isSafeToRecurse(&stack));
    fakeVMFields.topCallFrame = NULL;

    CLoopStack_setSoftReservedZoneSize(&stack, SIZE_MAX);
    CHECK(!CLoopStack_ensureCapacityFor(&stack, high - 1));
    CLoopStack_setSoftReservedZoneSize(&stack, 1);
    CHECK(CLoopStack_ensureCapacityFor(&stack, insideLimit));
    CHECK(!CLoopStack_ensureCapacityFor(&stack, high - 128 * 1024 / sizeof *high));

    CLoopStack_destroy(&stack);
}

static void testSanitizeAndReleaseExcessCapacity(void *a, void *b)
{
    (void)a, (void)b;
    size_t before = CLoopStack_committedByteCount();
    CLoopStack stack;
    CLoopStack_initialize(&stack, NULL, 256 * 1024);
    CLoopStack_setSoftReservedZoneSize(&stack, 16 * 1024);

    EncodedJSValue *high = CLoopStack_highAddress(&stack);
    EncodedJSValue *deep = high - (96 * 1024) / sizeof(EncodedJSValue);
    EncodedJSValue *mid = high - (8 * 1024) / sizeof(EncodedJSValue);
    CHECK(CLoopStack_ensureCapacityFor(&stack, deep));
    CLoopStack_setCurrentStackPointer(&stack, deep);
    for (EncodedJSValue *p = deep; p < high; p++)
        *p = 0xdeadbeefcafebabeULL;

    size_t peakCommitted = CLoopStack_committedByteCount();
    CHECK(peakCommitted > before + 64 * 1024);

    stack.currentStackPointer = mid;
    CLoopStack_sanitizeStack(&stack);
    for (EncodedJSValue *p = deep; p < mid; p++)
        CHECK(*p == 0);
    for (EncodedJSValue *p = mid; p < high; p++)
        CHECK(*p == 0xdeadbeefcafebabeULL);

    CLoopStack_releaseExcessCapacity(&stack);
    CHECK(CLoopStack_committedByteCount() == peakCommitted);

    stack.currentStackPointer = high;
    CLoopStack_sanitizeStack(&stack);
    CLoopStack_releaseExcessCapacity(&stack);
    CHECK(CLoopStack_committedByteCount() < peakCommitted);
    size_t retained = CLoopStack_committedByteCount();
    CHECK(CLoopStack_ensureCapacityFor(&stack, mid));
    CHECK(CLoopStack_committedByteCount() == retained);

    CLoopStack_destroy(&stack);
    CHECK(CLoopStack_committedByteCount() == before);
}

typedef struct HookRecord {
    uintptr_t words[256];
    size_t count;
} HookRecord;

static void recordWord(void *opaque, uintptr_t word)
{
    HookRecord *rec = opaque;
    if (rec->count < 256)
        rec->words[rec->count++] = word;
}

static bool hasWord(const HookRecord *rec, uintptr_t target)
{
    for (size_t i = 0; i < rec->count; i++)
        if (rec->words[i] == target)
            return true;
    return false;
}

static void testGatherConservativeRoots(void *a, void *b)
{
    (void)a, (void)b;
    CLoopStack stack;
    CLoopStack_initialize(&stack, NULL, 128 * 1024);
    EncodedJSValue *high = CLoopStack_highAddress(&stack);
    EncodedJSValue *sp = high - 8;
    CHECK(CLoopStack_ensureCapacityFor(&stack, sp - 4));

    sp[-2] = 0x1111222233334444ULL;
    sp[0] = 0xaaaa000000000001ULL;
    sp[7] = 0xaaaa000000000008ULL;
    CLoopStack_setCurrentStackPointer(&stack, sp);

    CLoopSavedState outer = { 0 };
    outer.registers[2] = 0xbbbb000000000011ULL;
    CLoopSavedState inner = { .prev = &outer };
    inner.registers[5] = 0xcccc000000000022ULL;
    stack.activeStates = &inner;

    recordedRangeCount = 0;
    HookRecord hook = { 0 };
    CLoopStack_gatherConservativeRoots(&stack, NULL, recordWord, &hook);
    CHECK(recordedRangeCount == 3);
    CHECK(recordedRanges[0].begin == sp && recordedRanges[0].end == high);
    CHECK(recordedRanges[1].begin == inner.registers && recordedRanges[1].end == inner.registers + CLoop_numRootedRegisters);
    CHECK(recordedRanges[2].begin == outer.registers && recordedRanges[2].end == outer.registers + CLoop_numRootedRegisters);
    CHECK(hasWord(&hook, 0xaaaa000000000001ULL));
    CHECK(hasWord(&hook, 0xaaaa000000000008ULL));
    CHECK(hasWord(&hook, 0xbbbb000000000011ULL));
    CHECK(hasWord(&hook, 0xcccc000000000022ULL));
    CHECK(!hasWord(&hook, 0x1111222233334444ULL));

    stack.activeStates = NULL;
    CLoopStack_destroy(&stack);
}

static void addAll(void)
{
    Test_add("CLoopStack reserve, grow, and committed byte count", testReserveGrowAndCommitCount, NULL, NULL);
    Test_add("CLoopStack soft reserved zone and max stack size", testSoftReservedZoneAndMaxStackSize, NULL, NULL);
    Test_add("CLoopStack sanitizeStack and releaseExcessCapacity", testSanitizeAndReleaseExcessCapacity, NULL, NULL);
    Test_add("CLoopStack gatherConservativeRoots over stack and activeStates", testGatherConservativeRoots, NULL, NULL);
}

int main(int argc, char **argv)
{
    setenv("TEST_THREADS", "1", 1);
    return Test_main(argc, argv, addAll);
}
