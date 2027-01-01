/// WebKit JavaScriptCore 84806acd06f6 counterparts: interpreter/CLoopStack.cpp and CLoopStack.h (BSD-3-Clause), CLoopStackInlines.h (BSD-2-Clause).
#include "CLoopStack.h"
#include "code_block.h"
#include "MarkedSpace.h"
#include "wtf.h"
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#elif !defined(__wasm__)
#include <sys/mman.h>
#include <unistd.h>
#endif

enum { CLoopStack_defaultCapacity = 4 * 1024 * 1024, CLoopStack_minCommitSize = 16 * 1024 };

static Lock stackStatisticsMutex;
static size_t committedBytesCount;

static size_t systemPageSize(void)
{
#if defined(_WIN32)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize ? (size_t)info.dwPageSize : 4096;
#elif defined(__wasm__)
    return 65536;
#else
    long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? (size_t)size : 4096;
#endif
}

static size_t commitSize(void)
{
    size_t page = systemPageSize();
    return page > CLoopStack_minCommitSize ? page : CLoopStack_minCommitSize;
}

static size_t roundUpToMultipleOf(size_t alignment, size_t value)
{
    size_t remainder = value % alignment;
    return remainder ? value + (alignment - remainder) : value;
}

static void addToCommittedByteCount(ptrdiff_t byteCount)
{
    Lock_lock(&stackStatisticsMutex);
    ASSERT(byteCount >= 0 || committedBytesCount >= (size_t)(-byteCount));
    committedBytesCount = (size_t)((ptrdiff_t)committedBytesCount + byteCount);
    Lock_unlock(&stackStatisticsMutex);
}

static void *reserveRegion(size_t bytes)
{
#if defined(_WIN32)
    return VirtualAlloc(NULL, bytes, MEM_RESERVE, PAGE_NOACCESS);
#elif defined(__wasm__)
    return calloc(1, bytes);
#else
    void *base = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return base == MAP_FAILED ? NULL : base;
#endif
}

static bool commitRegion(void *address, size_t bytes)
{
    if (!bytes)
        return true;
#if defined(_WIN32)
    return VirtualAlloc(address, bytes, MEM_COMMIT, PAGE_READWRITE) != NULL;
#elif defined(__wasm__)
    memset(address, 0, bytes);
    return true;
#else
    return mprotect(address, bytes, PROT_READ | PROT_WRITE) == 0;
#endif
}

static void decommitRegion(void *address, size_t bytes)
{
    if (!bytes)
        return;
#if defined(_WIN32)
    VirtualFree(address, bytes, MEM_DECOMMIT);
#elif defined(__wasm__)
    memset(address, 0, bytes);
#else
    madvise(address, bytes, MADV_DONTNEED);
    mprotect(address, bytes, PROT_NONE);
#endif
}

static void releaseRegion(void *base, size_t bytes)
{
    if (!base)
        return;
#if defined(_WIN32)
    (void)bytes;
    VirtualFree(base, 0, MEM_RELEASE);
#elif defined(__wasm__)
    (void)bytes;
    free(base);
#else
    munmap(base, bytes);
#endif
}


static void setCLoopStackLimit(CLoopStack *stack, EncodedJSValue *newTopOfStack)
{
    stack->end = newTopOfStack;
    if (stack->vm)
        VMTraps_setCLoopStackLimit(stack->vm, newTopOfStack);
}

void CLoopStack_initialize(CLoopStack *stack, VM *vm, size_t capacity)
{
    size_t chunk = commitSize();
    size_t requested = capacity ? capacity : CLoopStack_defaultCapacity;
    if (requested < chunk * 2)
        requested = chunk * 2;
    if (requested > PTRDIFF_MAX - chunk)
        crashBecauseMemoryIsExhausted("the stack of the switch interpreter");
    requested = roundUpToMultipleOf(chunk, requested);

    void *base = reserveRegion(requested);
    if (!base)
        crashBecauseMemoryIsExhausted("the stack of the switch interpreter");

    memset(stack, 0, sizeof *stack);
    stack->vm = vm;
    stack->reservationBase = base;
    stack->reservationSize = requested;
    stack->lowLimit = CLoopStack_reservationTop(stack);

    EncodedJSValue *bottomOfStack = CLoopStack_highAddress(stack);
    stack->commitTop = bottomOfStack;
    stack->lastStackPointer = bottomOfStack;
    stack->currentStackPointer = bottomOfStack;
    setCLoopStackLimit(stack, bottomOfStack);
}

void CLoopStack_destroy(CLoopStack *stack)
{
    if (!stack->reservationBase)
        return;
    ptrdiff_t sizeToDecommit = (char *)CLoopStack_highAddress(stack) - (char *)stack->commitTop;
    if (sizeToDecommit > 0) {
        decommitRegion(stack->commitTop, (size_t)sizeToDecommit);
        addToCommittedByteCount(-sizeToDecommit);
    }
    releaseRegion(stack->reservationBase, stack->reservationSize);
    memset(stack, 0, sizeof *stack);
}

static EncodedJSValue *minimumAllowedEnd(const CLoopStack *stack)
{
    EncodedJSValue *base = stack->lowLimit;
    size_t reservedBytes = (size_t)stack->softReservedZoneSizeInRegisters * sizeof(EncodedJSValue);
    size_t available = (size_t)((char *)CLoopStack_highAddress(stack) - (char *)base);
    if (reservedBytes >= available)
        return CLoopStack_highAddress(stack);
    return base + stack->softReservedZoneSizeInRegisters;
}

bool CLoopStack_grow(CLoopStack *stack, EncodedJSValue *newTopOfStack)
{
    if (!stack->reservationBase)
        return false;
    EncodedJSValue *high = CLoopStack_highAddress(stack);
    if ((uintptr_t)newTopOfStack > (uintptr_t)high)
        return false;

    EncodedJSValue *minEnd = minimumAllowedEnd(stack);
    if ((uintptr_t)newTopOfStack < (uintptr_t)minEnd)
        return false;

    EncodedJSValue *newTopOfStackWithReservedZone = newTopOfStack - stack->softReservedZoneSizeInRegisters;
    if ((uintptr_t)newTopOfStackWithReservedZone >= (uintptr_t)stack->commitTop) {
        EncodedJSValue *newEnd = stack->commitTop + stack->softReservedZoneSizeInRegisters;
        if (newEnd < minEnd)
            newEnd = minEnd;
        setCLoopStackLimit(stack, newEnd);
        return true;
    }

    size_t delta = (size_t)((char *)stack->commitTop - (char *)newTopOfStackWithReservedZone);
    delta = roundUpToMultipleOf(commitSize(), delta);
    size_t remaining = (size_t)((char *)stack->commitTop - (char *)CLoopStack_reservationTop(stack));
    if (delta > remaining)
        return false;

    EncodedJSValue *newCommitTop = (EncodedJSValue *)(void *)((char *)stack->commitTop - delta);
    if (!commitRegion(newCommitTop, delta))
        return false;

    addToCommittedByteCount((ptrdiff_t)delta);
    stack->commitTop = newCommitTop;
    EncodedJSValue *newEnd = stack->commitTop + stack->softReservedZoneSizeInRegisters;
    if (newEnd < minEnd)
        newEnd = minEnd;
    setCLoopStackLimit(stack, newEnd);
    return true;
}

void CLoopStack_gatherConservativeRoots(CLoopStack *stack, ConservativeRoots *roots, void (*hook)(void *opaque, uintptr_t word), void *opaque)
{
    if (!stack || !stack->reservationBase)
        return;
    EncodedJSValue *high = CLoopStack_highAddress(stack);
    if ((uintptr_t)stack->currentStackPointer < (uintptr_t)high)
        ConservativeRoots_add(roots, stack->currentStackPointer, high, hook, opaque);
    for (CLoopSavedState *state = stack->activeStates; state; state = state->prev)
        ConservativeRoots_add(roots, state->registers, state->registers + CLoop_numRootedRegisters, hook, opaque);
}

void CLoopStack_sanitizeStack(CLoopStack *stack)
{
    if (!stack->reservationBase)
        return;
    void *stackTop = stack->currentStackPointer;
    ASSERT((uintptr_t)stackTop <= (uintptr_t)CLoopStack_highAddress(stack));
    if ((uintptr_t)stack->lastStackPointer < (uintptr_t)stackTop) {
        char *begin = (char *)stack->lastStackPointer;
        char *end = (char *)stackTop;
        memset(begin, 0, (size_t)(end - begin));
    }
    stack->lastStackPointer = stackTop;
}

void CLoopStack_releaseExcessCapacity(CLoopStack *stack)
{
    if (!stack->reservationBase)
        return;
    EncodedJSValue *high = CLoopStack_highAddress(stack);
    if (stack->currentStackPointer != (void *)high)
        return;
    size_t reserve = (size_t)stack->softReservedZoneSizeInRegisters * sizeof(EncodedJSValue);
    size_t keepBytes = roundUpToMultipleOf(commitSize(), reserve + CLoopStack_minCommitSize);
    if (keepBytes >= stack->reservationSize)
        return;
    EncodedJSValue *keepTop = (EncodedJSValue *)(void *)((char *)high - keepBytes);
    if ((uintptr_t)keepTop <= (uintptr_t)stack->commitTop)
        return;
    size_t delta = (size_t)((char *)keepTop - (char *)stack->commitTop);
    decommitRegion(stack->commitTop, delta);
    addToCommittedByteCount(-(ptrdiff_t)delta);
    stack->commitTop = keepTop;
    if ((uintptr_t)stack->lastStackPointer < (uintptr_t)keepTop)
        stack->lastStackPointer = keepTop;
    EncodedJSValue *newEnd = stack->commitTop + stack->softReservedZoneSizeInRegisters;
    EncodedJSValue *minEnd = minimumAllowedEnd(stack);
    if (newEnd < minEnd)
        newEnd = minEnd;
    if (newEnd > high)
        newEnd = high;
    setCLoopStackLimit(stack, newEnd);
}

void CLoopStack_setSoftReservedZoneSize(CLoopStack *stack, size_t reservedZoneSize)
{
    if (!stack->reservationBase)
        return;
    if (reservedZoneSize > stack->reservationSize)
        reservedZoneSize = stack->reservationSize;
    size_t reserved = roundUpToMultipleOf(sizeof(EncodedJSValue), reservedZoneSize);
    stack->softReservedZoneSizeInRegisters = reserved / sizeof(EncodedJSValue);
    EncodedJSValue *high = CLoopStack_highAddress(stack);
    EncodedJSValue *limit = minimumAllowedEnd(stack);
    if (stack->end < limit || !CLoopStack_grow(stack, stack->end))
        setCLoopStackLimit(stack, high);
}

void CLoopStack_setMaxStackSize(CLoopStack *stack, size_t maxStackSize)
{
    stack->maxStackSize = maxStackSize;
    if (!stack->reservationBase)
        return;
    size_t effective = maxStackSize && maxStackSize < stack->reservationSize ? maxStackSize : stack->reservationSize;
    effective &= ~(size_t)15;
    stack->lowLimit = (EncodedJSValue *)(void *)((char *)CLoopStack_highAddress(stack) - effective);
    EncodedJSValue *minEnd = minimumAllowedEnd(stack);
    if ((uintptr_t)stack->end < (uintptr_t)minEnd)
        setCLoopStackLimit(stack, minEnd);
}

bool CLoopStack_isSafeToRecurse(const CLoopStack *stack)
{
    if (!stack || !stack->reservationBase)
        return true;
    EncodedJSValue *limit = minimumAllowedEnd(stack);
    if ((uintptr_t)stack->currentStackPointer <= (uintptr_t)limit)
        return false;
    if (!stack->vm)
        return true;
    CallFrame *top = VM_fields(stack->vm)->topCallFrame;
    if (!top)
        return true;
    EncodedJSValue *topOfFrame = (EncodedJSValue *)(void *)top;
    if (top->codeBlock)
        topOfFrame -= top->codeBlock->numCalleeLocals;
    return (uintptr_t)topOfFrame > (uintptr_t)limit;
}

size_t CLoopStack_committedByteCount(void)
{
    Lock_lock(&stackStatisticsMutex);
    size_t count = committedBytesCount;
    Lock_unlock(&stackStatisticsMutex);
    return count;
}
