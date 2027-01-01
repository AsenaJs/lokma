/// The look at a stack: which words are addresses of living cells. After heap/ConservativeRoots.cpp (BSD); the registers are written from our own description.
#include "HeapInternals.h"
#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

enum { sizeOfIndexingHeader = 8 };

static void found(ConservativeRoots *r, void *cell, uint8_t kind)
{
    if (isJSCellKind(kind) && r->foundCell)
        r->foundCell(r->opaque, cell);
    if (r->size == r->capacity) {
        r->capacity = r->capacity ? r->capacity * 2 : 128;
        r->roots = realloc(r->roots, r->capacity * sizeof *r->roots);
        if (!r->roots)
            crashBecauseMemoryIsExhausted("what was found on a stack");
    }
    r->roots[r->size++] = cell;
}

static void tryLarge(ConservativeRoots *r, PreciseAllocation *p, const char *pointer)
{
    if (PreciseAllocation_aboveLowerBound(p, pointer) && PreciseAllocation_belowUpperBound(p, pointer) && p->hasValidCell)
        found(r, PreciseAllocation_cell(p), p->subspace->heapCellType->cellKind);
}
/// The list is sorted by prepareForConservativeScan(). The last one that begins at or in front of the address, and its neighbour in front.
static void addLarge(ConservativeRoots *r, const char *pointer)
{
    uint32_t first = r->space->preciseAllocationsOffsetForThisCollection, low = first, high = r->space->preciseAllocationCount;
    PreciseAllocation **all = r->space->preciseAllocations;
    if (Options.verifyGC) {
        for (uint32_t i = 0; i < first; i++)
            tryLarge(r, all[i], pointer);
    }
    if (low == high || !PreciseAllocation_aboveLowerBound(all[low], pointer) || !PreciseAllocation_belowUpperBound(all[high - 1], pointer))
        return;
    while (high - low > 1) {
        uint32_t middle = low + (high - low) / 2;
        if (PreciseAllocation_aboveLowerBound(all[middle], pointer))
            low = middle;
        else
            high = middle;
    }
    if (low > first)
        tryLarge(r, all[low - 1], pointer);
    tryLarge(r, all[low], pointer);
}

static bool tryPointer(ConservativeRoots *r, MarkedBlockHandle *h, void *pointer)
{
    if (!MarkedBlockHandle_isLiveCell(h, pointer))
        return false;
    found(r, pointer, h->cellKind);
    return !mayHaveIndexingHeader(h->cellKind);
}
static inline __attribute__((always_inline)) void addPointer(ConservativeRoots *r, char *pointer, uintptr_t filter)
{
    if (r->space->preciseAllocationCount != r->space->preciseAllocationsOffsetForThisCollection || (Options.verifyGC && r->space->preciseAllocationsOffsetForThisCollection))
        addLarge(r, pointer);
    MarkedBlockHeader *candidate = MarkedBlock_blockFor(pointer);
    if ((uintptr_t)pointer <= (uintptr_t)candidate + sizeOfIndexingHeader) {
        char *inFront = (char *)((uintptr_t)pointer - sizeOfIndexingHeader - 1);
        MarkedBlockHeader *previous = MarkedBlock_blockFor(inFront);
        if (!TinyBloomFilter_ruleOut(filter, (uintptr_t)previous) && MarkedBlockSet_contains(&r->space->blocks, previous) && mayHaveIndexingHeader(previous->handle->cellKind))
            tryPointer(r, previous->handle, MarkedBlockHandle_cellAlign(previous->handle, inFront));
    }
    if (TinyBloomFilter_ruleOut(filter, (uintptr_t)candidate) || !MarkedBlockSet_contains(&r->space->blocks, candidate))
        return;
    MarkedBlockHandle *h = candidate->handle;
    bool testedExact = isJSCellKind(h->cellKind) && !((uintptr_t)pointer % atomSize);
    if (testedExact && tryPointer(r, h, pointer))
        return;
    char *aligned = MarkedBlockHandle_cellAlign(h, pointer);
    if ((!testedExact || aligned != pointer) && tryPointer(r, h, aligned))
        return;
    if (mayHaveIndexingHeader(h->cellKind) && MarkedBlock_atomNumber(aligned) > h->startAtom && pointer <= aligned + sizeOfIndexingHeader)
        tryPointer(r, h, aligned - h->atomsPerCell * atomSize);
}

__attribute__((no_sanitize("address"))) void ConservativeRoots_add(ConservativeRoots *r, const void *begin, const void *end, void (*hook)(void *opaque, uintptr_t word), void *opaque)
{
    if ((uintptr_t)begin > (uintptr_t)end) {
        const void *swapped = begin;
        begin = end;
        end = swapped;
    }
    RELEASE_ASSERT(!((uintptr_t)begin % sizeof(void *)) && !((uintptr_t)end % sizeof(void *)));
    ASSERT(r->space->isMarking);
    uintptr_t filter = r->space->blocks.filter;
    for (char *const volatile *it = begin; it != (char *const volatile *)end; it++) {
        char *pointer = *it;
        if (hook)
            hook(opaque, (uintptr_t)pointer);
        addPointer(r, pointer, filter);
    }
}

#if defined(__GLIBC__)
extern void *__libc_stack_end __attribute__((weak));
#endif
static uintptr_t askForStackOrigin(void)
{
#if defined(_WIN32)
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    return high;
#elif defined(__APPLE__)
    return (uintptr_t)pthread_get_stackaddr_np(pthread_self());
#else
    pthread_attr_t attributes;
    if (!pthread_getattr_np(pthread_self(), &attributes)) {
        void *low = NULL;
        size_t size = 0;
        pthread_attr_getstack(&attributes, &low, &size);
        pthread_attr_destroy(&attributes);
        return (uintptr_t)low + size;
    }
#if defined(__GLIBC__)
    if (&__libc_stack_end && getpid() == gettid())
        return (uintptr_t)__libc_stack_end;
#endif
    return 0;
#endif
}
/// The system is asked once for each thread: for the first one glibc reads /proc/self/maps, and where there is no /proc its own mark of the first frame has to do.
const void *Thread_stackOrigin(void)
{
    static _Thread_local uintptr_t origin;
    if (!origin) {
        origin = askForStackOrigin() & ~(uintptr_t)7;
        RELEASE_ASSERT(origin);
    }
    return (const void *)origin;
}

/// The frame of this function holds the registers that its callers expect back, in `registers` or where its own prologue put them: both lie above the first word of the array.
__attribute__((noinline, no_sanitize("address"))) void ConservativeRoots_addCurrentThread(ConservativeRoots *r, const void *origin, void (*hook)(void *opaque, uintptr_t word), void *opaque)
{
#if defined(__x86_64__) && defined(_WIN32)
    uintptr_t registers[8];
    __asm__ volatile("movq %%rbx, 0(%0)\n\tmovq %%rbp, 8(%0)\n\tmovq %%rsi, 16(%0)\n\tmovq %%rdi, 24(%0)\n\tmovq %%r12, 32(%0)\n\tmovq %%r13, 40(%0)\n\tmovq %%r14, 48(%0)\n\tmovq %%r15, 56(%0)" : : "r"(registers) : "memory");
#elif defined(__x86_64__)
    uintptr_t registers[6];
    __asm__ volatile("movq %%rbx, 0(%0)\n\tmovq %%rbp, 8(%0)\n\tmovq %%r12, 16(%0)\n\tmovq %%r13, 24(%0)\n\tmovq %%r14, 32(%0)\n\tmovq %%r15, 40(%0)" : : "r"(registers) : "memory");
#elif defined(__aarch64__)
    uintptr_t registers[12];
    __asm__ volatile("stp x19, x20, [%0]\n\tstp x21, x22, [%0, #16]\n\tstp x23, x24, [%0, #32]\n\tstp x25, x26, [%0, #48]\n\tstp x27, x28, [%0, #64]\n\tstp x29, x30, [%0, #80]" : : "r"(registers) : "memory");
#else
#error "which registers does a function of this processor give back?"
#endif
    RELEASE_ASSERT((uintptr_t)registers < (uintptr_t)origin);
    ConservativeRoots_add(r, registers, origin, hook, opaque);
    __asm__ volatile("" : : "r"(registers) : "memory");
}
