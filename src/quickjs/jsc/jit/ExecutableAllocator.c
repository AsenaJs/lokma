/// Memory for code, after the behaviour of ExecutableAllocator.cpp of JavaScriptCore (two-clause BSD): one pool, a reserve for what must succeed, thresholds that rise with its use. Dividing the pool is
/// ours, because the source of JavaScriptCore leaves that to its malloc. Getting memory from the system comes from Lokma's first JIT.
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include "ExecutableAllocator.h"
#include "options.h"
#ifdef LOKMA_JIT_TESTS
#include "testing.h"
#endif

#if defined(__x86_64__)
static const size_t nearJumpRange = (size_t)2 << 30, fixedExecutableMemoryPoolSize = (size_t)256 << 20;
#else
static const size_t nearJumpRange = (size_t)128 << 20, fixedExecutableMemoryPoolSize = (size_t)120 << 20;
#endif
static const size_t minimumExecutablePoolReservationSize = (size_t)256 << 10;
enum { executablePoolReservationDivisor = 4, pieceSize = 64 << 10, granulesInPiece = pieceSize / jitAllocationGranule };

/// Pieces that lie side by side and were taken together. `taken` has a bit for each granule. No free place is longer than `longestFree`.
typedef struct CodeRun {
    struct CodeRun *next;
    uint8_t *start;
    uint32_t granules, used, longestFree;
    uint64_t taken[];
} CodeRun;

static struct {
    uint8_t *start, *writable;
    size_t size;
    pid_t process;
    CodeRun **runOfPiece;
    uint64_t *takenPieces;
    uint32_t pieceCount;
    _Atomic uint32_t piecesTaken;
    _Atomic size_t bytesAllocated;
    Lock lock;
} pool;
static _Atomic size_t processLimit = SIZE_MAX;
static size_t pageSize;

static Lock ownersLock;
static Lock oneAddressWriteLock;
static VMExecutableMemory *owners;
static VMExecutableMemory noRuntime = { .limit = SIZE_MAX };

enum { AddressesUndecided, OneAddress, TwoAddresses };
static _Atomic int addresses = AddressesUndecided;

static _Thread_local bool threadIsCompilationThread;
bool isCompilationThread(void) { return threadIsCompilationThread; }
bool exchangeIsCompilationThread(bool newValue)
{
    bool result = threadIsCompilationThread;
    threadIsCompilationThread = newValue;
    return result;
}

static size_t roundUp(size_t size, size_t multiple) { return (size + multiple - 1) / multiple * multiple; }

/// A mapping at exactly this address, or NULL. With 0 the system chooses.
static uint8_t *reserveAt(uintptr_t address, size_t size)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#if defined(__linux__)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
    if (address)
        flags |= MAP_FIXED_NOREPLACE;
#endif
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (address && at != (void *)address) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Free addresses within reach of the functions around `home`, or NULL. Above a program lies its heap, which grows upwards, so the search there begins at the far end. On a Mac nothing can be mapped below.
static uint8_t *reserveNear(uintptr_t home, size_t size)
{
    uintptr_t step = nearJumpRange >> 6, reach = nearJumpRange - nearJumpRange / 8 - step, middle = home - home % step;
    uint8_t *at;

    if (size >= reach)
        return NULL;
#if !defined(__APPLE__)
    for (uintptr_t away = size; away < reach && away < middle; away += step)
        if ((at = reserveAt(middle - away, size)))
            return at;
#endif
    for (uintptr_t away = (reach - size) / step * step; away > 0; away -= step)
        if ((at = reserveAt(middle + away, size)))
            return at;
    return NULL;
}

#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#if defined(__aarch64__)
#include <linux/membarrier.h>
#endif

static bool newCodeRuns(void) { return true; }

/// x64 needs nothing. On arm64 the kernel tells each core with membarrier(2), if it can.
static bool coresCanBeTold(void)
{
#if defined(__aarch64__)
    return syscall(SYS_membarrier, MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0) == 0;
#else
    return true;
#endif
}

static void tellCores(void)
{
#if defined(__aarch64__)
    if (syscall(SYS_membarrier, MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0) != 0)
        abort();
#endif
}

/// Where a view to write is wished: anywhere in a space that is mostly empty, so that no overflow of another memory runs into it.
static void *somewhereAtRandom(void)
{
    uint64_t random = 0;
    if (syscall(SYS_getrandom, &random, sizeof random, 0) != sizeof random)
        return NULL;
    return (void *)(uintptr_t)((0x100000000000 + random % 0x500000000000) & ~(uint64_t)(pageSize - 1));
}

/// Maps a file without a name twice: over the bytes at `at` to run, and at another address to write, which it gives. NULL if the system does not, and `at` is ordinary memory then.
static uint8_t *makeSeparatedWXHeaps(uint8_t *at, size_t size)
{
    enum { CloseOnExec = 1, MayRun = 0x10 };
    struct rlimit largestFile;
    if (!coresCanBeTold())
        return NULL;
    if (getrlimit(RLIMIT_FSIZE, &largestFile) != 0 || (largestFile.rlim_cur != RLIM_INFINITY && largestFile.rlim_cur < size))
        return NULL;
    int file = (int)syscall(SYS_memfd_create, "lokma-jit", CloseOnExec | MayRun);
    if (file < 0 && errno == EINVAL)
        file = (int)syscall(SYS_memfd_create, "lokma-jit", CloseOnExec);
    if (file < 0)
        return NULL;
    uint8_t *written = MAP_FAILED;
    if (ftruncate(file, (off_t)size) == 0)
        written = mmap(somewhereAtRandom(), size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, file, 0);
    bool runs = written != MAP_FAILED && mmap(at, size, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_NORESERVE | MAP_FIXED, file, 0) != MAP_FAILED;
    close(file);
    if (runs && madvise(at, size, MADV_DONTFORK) == 0 && madvise(written, size, MADV_DONTFORK) == 0) {
        madvise(written, size, MADV_DONTDUMP);
        return written;
    }
    if (written != MAP_FAILED)
        munmap(written, size);
    if (mmap(at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) == MAP_FAILED)
        abort();
    return NULL;
}

static void doNotUseHugePages(uint8_t *at, size_t size) { madvise(at, size, MADV_NOHUGEPAGE); }

/// The pages behind `at` go back to the system.
static void decommit(uint8_t *at, size_t size)
{
    if (pool.writable)
        madvise(pool.writable + (at - pool.start), size, MADV_REMOVE);
    else
        madvise(at, size, MADV_DONTNEED);
}
#elif defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#include <setjmp.h>
#include <signal.h>

/// What the system knows of the signature of a process. It is in no header.
int csops(pid_t process, unsigned int question, void *answer, size_t size);

/// Whether only signed code runs in this process. mprotect() may agree all the same, and the first call ends the process with SIGKILL, which nobody can catch. No answer counts as yes.
static bool onlySignedCodeRuns(void)
{
    enum { Status = 0, Enforcement = 0x1000 };
    uint32_t flags = 0;
    return csops(getpid(), Status, &flags, sizeof flags) != 0 || flags & Enforcement;
}

/// A question that is open: who asks, where it goes on after a signal, and what the signals did before.
static struct {
    sigjmp_buf back;
    pthread_t thread;
    struct sigaction before[3];
} asking;
static const int askingSignals[] = { SIGILL, SIGSEGV, SIGBUS };

/// The thread that asks goes back. Another one gets its handler back, and its instruction, which runs again, meets that one.
static void askingSignal(int signal)
{
    if (pthread_equal(pthread_self(), asking.thread))
        siglongjmp(asking.back, 1);
    for (int i = 0; i < 3; i++)
        if (askingSignals[i] == signal)
            sigaction(signal, &asking.before[i], NULL);
}

/// Whether a short function returning 42 and one returning 43, written to the same place one after the other and twice, give 42 and 43.
static bool codeAnswers(void)
{
#if defined(__x86_64__)
    static const uint8_t code[2][6] = {
        { 0xb8, 42, 0, 0, 0, 0xc3 },
        { 0xb8, 43, 0, 0, 0, 0xc3 },
    };
#else
    static const uint32_t code[2][2] = { { 0x52800540, 0xd65f03c0 }, { 0x52800560, 0xd65f03c0 } };
#endif
    struct sigaction action = { .sa_handler = askingSignal };
    uint8_t *at = mmap(NULL, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    volatile bool isRight = false;

    if (at == MAP_FAILED)
        return false;
    asking.thread = pthread_self();
    sigemptyset(&action.sa_mask);
    for (int i = 0; i < 3; i++)
        sigaction(askingSignals[i], NULL, &asking.before[i]);
    if (!sigsetjmp(asking.back, 1)) {
        for (int i = 0; i < 3; i++)
            sigaction(askingSignals[i], &action, NULL);
        bool goesOn = true;
        for (int turn = 0; goesOn && turn < 4; turn++) {
            goesOn = mprotect(at, pageSize, PROT_READ | PROT_WRITE) == 0;
            if (goesOn) {
                memcpy(at, code[turn % 2], sizeof code[0]);
                sys_icache_invalidate(at, sizeof code[0]);
                goesOn = mprotect(at, pageSize, PROT_READ | PROT_EXEC) == 0 && ((int (*)(void))at)() == 42 + turn % 2;
            }
        }
        isRight = goesOn;
    }
    for (int i = 0; i < 3; i++)
        sigaction(askingSignals[i], &asking.before[i], NULL);
    munmap(at, pageSize);
    return isRight;
}

static bool newCodeRuns(void) { return !onlySignedCodeRuns() && codeAnswers(); }
static uint8_t *makeSeparatedWXHeaps(uint8_t *at, size_t size) { (void)at, (void)size; return NULL; }
static void doNotUseHugePages(uint8_t *at, size_t size) { (void)at, (void)size; }
static void decommit(uint8_t *at, size_t size) { madvise(at, size, MADV_FREE); }
#else
#error "Memory for code is written for Linux and macOS"
#endif

static void lockForFork(void)
{
    Lock_lock(&oneAddressWriteLock);
    Lock_lock(&ownersLock);
    for (VMExecutableMemory *owner = owners; owner; owner = owner->next)
        Lock_lock(&owner->lock);
    Lock_lock(&noRuntime.lock);
    Lock_lock(&pool.lock);
}

static void unlockInParent(void)
{
    Lock_unlock(&pool.lock);
    Lock_unlock(&noRuntime.lock);
    for (VMExecutableMemory *owner = owners; owner; owner = owner->next)
        Lock_unlock(&owner->lock);
    Lock_unlock(&ownersLock);
    Lock_unlock(&oneAddressWriteLock);
}

/// Who waited for a lock is not in the child, so there is nobody to wake.
static void unlockInChild(void)
{
    atomic_store(&pool.lock.byte, 0);
    atomic_store(&noRuntime.lock.byte, 0);
    for (VMExecutableMemory *owner = owners; owner; owner = owner->next)
        atomic_store(&owner->lock.byte, 0);
    atomic_store(&ownersLock.byte, 0);
    atomic_store(&oneAddressWriteLock.byte, 0);
}

static void initializeUnderlyingAllocator(void)
{
    int found = AddressesUndecided;
    atomic_compare_exchange_strong(&addresses, &found, OneAddress);
    pageSize = (size_t)sysconf(_SC_PAGESIZE);
    if (!atomic_load(&processLimit) || !newCodeRuns())
        return;

    size_t size = fixedExecutableMemoryPoolSize;
    if (Options.jitMemoryReservationSize) {
        size = Options.jitMemoryReservationSize;
        if (size / executablePoolReservationDivisor < minimumExecutablePoolReservationSize)
            size += minimumExecutablePoolReservationSize;
    }
    size = roundUp(size, pieceSize);
    if (size > nearJumpRange) {
        fprintf(stderr, "jitMemoryReservationSize is too large for near jumps\n");
        abort();
    }

    size_t withGuards = size + 2 * pageSize;
    uint8_t *at = reserveNear((uintptr_t)&initializeUnderlyingAllocator, withGuards);
    if (!at)
        at = reserveAt(0, withGuards);
    if (!at)
        return;
    uint8_t *start = at + pageSize;
    if (mprotect(at, pageSize, PROT_NONE) != 0 || mprotect(start + size, pageSize, PROT_NONE) != 0
        || mprotect(start, pageSize, PROT_READ | PROT_EXEC) != 0 || mprotect(start, pageSize, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, withGuards);
        return;
    }
    if (found == TwoAddresses) {
        pool.writable = makeSeparatedWXHeaps(start, size);
        if (!pool.writable)
            atomic_store(&addresses, OneAddress);
    }
    doNotUseHugePages(start, size);

    pool.pieceCount = (uint32_t)(size / pieceSize);
    pool.runOfPiece = calloc(pool.pieceCount, sizeof *pool.runOfPiece);
    pool.takenPieces = calloc((pool.pieceCount + 63) / 64, sizeof *pool.takenPieces);
    if (!pool.runOfPiece || !pool.takenPieces)
        crashBecauseMemoryIsExhausted("the list of the pieces for code");
    pool.size = size;
    pool.process = getpid();
    if (pthread_atfork(lockForFork, unlockInParent, unlockInChild) != 0)
        crashBecauseMemoryIsExhausted("pthread_atfork");
    __atomic_store_n(&pool.start, start, __ATOMIC_RELEASE);
}

static bool poolIsThere(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, initializeUnderlyingAllocator);
    return pool.start;
}

/// A child of fork() has the lists and not the memory. It is told by its number, since a child can come from clone() too.
static bool memoryIsInParent(void) { return pool.writable && pool.process != getpid(); }

void *startOfFixedExecutableMemoryPool(void) { return __atomic_load_n(&pool.start, __ATOMIC_ACQUIRE); }
void *endOfFixedExecutableMemoryPool(void)
{
    uint8_t *start = startOfFixedExecutableMemoryPool();
    return start ? start + pool.size : NULL;
}

bool ExecutableAllocator_useTwoAddresses(void)
{
#if defined(__linux__)
    int found = AddressesUndecided;
    return atomic_compare_exchange_strong(&addresses, &found, TwoAddresses) || found == TwoAddresses;
#else
    return atomic_load(&addresses) == AddressesUndecided;
#endif
}

void ExecutableAllocator_setProcessLimit(size_t bytes) { atomic_store(&processLimit, bytes); }
size_t ExecutableAllocator_bytesTaken(void) { return (size_t)atomic_load_explicit(&pool.piecesTaken, memory_order_relaxed) * pieceSize; }

static size_t bytesReserved(void)
{
    size_t limit = atomic_load_explicit(&processLimit, memory_order_relaxed);
    return limit < pool.size ? limit : pool.size;
}

static size_t bytesAvailable(void)
{
    size_t reserved = bytesReserved(), nonAvailableSize = reserved / executablePoolReservationDivisor;
    if (nonAvailableSize < minimumExecutablePoolReservationSize)
        nonAvailableSize = minimumExecutablePoolReservationSize;
    return reserved > nonAvailableSize ? reserved - nonAvailableSize : 0;
}

static VMExecutableMemory *ownerOf(VM *vm) { return vm ? VM_executableMemory(vm) : &noRuntime; }

void VMExecutableMemory_initialize(VMExecutableMemory *memory)
{
    memset(memory, 0, sizeof *memory);
    atomic_init(&memory->limit, SIZE_MAX);
    Lock_lock(&ownersLock);
    memory->next = owners;
    if (owners)
        owners->previous = memory;
    owners = memory;
    Lock_unlock(&ownersLock);
}

void VMExecutableMemory_setLimit(VMExecutableMemory *memory, size_t bytes) { atomic_store(&memory->limit, bytes); }

bool ExecutableAllocator_isValid(VM *vm) { return atomic_load(&ownerOf(vm)->limit) && poolIsThere() && !memoryIsInParent(); }

/// The first of `count` free pieces that lie side by side, or pieceCount.
static uint32_t findPieces(uint32_t count)
{
    uint32_t length = 0;
    for (uint32_t i = 0; i < pool.pieceCount; i++) {
        length = pool.takenPieces[i / 64] >> i % 64 & 1 ? 0 : length + 1;
        if (length == count)
            return i + 1 - count;
    }
    return pool.pieceCount;
}

static void CodeRun_destroy(CodeRun *run)
{
    uint32_t first = (uint32_t)((size_t)(run->start - pool.start) / pieceSize), count = run->granules / granulesInPiece;
    decommit(run->start, (size_t)count * pieceSize);
    Lock_lock(&pool.lock);
    for (uint32_t i = first; i < first + count; i++) {
        pool.takenPieces[i / 64] &= ~(UINT64_C(1) << i % 64);
        pool.runOfPiece[i] = NULL;
    }
    atomic_fetch_sub_explicit(&pool.piecesTaken, count, memory_order_relaxed);
    Lock_unlock(&pool.lock);
    free(run);
}

/// With one address the pieces get the right to run here, once. So a system that refuses says it to who asks for memory, and a page that was written only goes back to the rights that it had.
static CodeRun *CodeRun_new(uint32_t granules, JITCompilationEffort effort)
{
    uint32_t count = (granules + granulesInPiece - 1) / granulesInPiece;
    CodeRun *run = calloc(1, sizeof(CodeRun) + (size_t)count * (granulesInPiece / 64) * sizeof(uint64_t));
    if (!run)
        crashBecauseMemoryIsExhausted("the list of a piece for code");
    Lock_lock(&pool.lock);
    uint32_t taken = atomic_load_explicit(&pool.piecesTaken, memory_order_relaxed), first = pool.pieceCount;
    if (effort == JITCompilationMustSucceed || ((size_t)taken + count) * pieceSize <= bytesAvailable())
        first = findPieces(count);
    if (first == pool.pieceCount) {
        Lock_unlock(&pool.lock);
        free(run);
        return NULL;
    }
    for (uint32_t i = first; i < first + count; i++) {
        pool.takenPieces[i / 64] |= UINT64_C(1) << i % 64;
        pool.runOfPiece[i] = run;
    }
    atomic_store_explicit(&pool.piecesTaken, taken + count, memory_order_relaxed);
    Lock_unlock(&pool.lock);
    run->start = pool.start + (size_t)first * pieceSize;
    run->granules = run->longestFree = count * granulesInPiece;
    if (!pool.writable && mprotect(run->start, (size_t)count * pieceSize, PROT_READ | PROT_EXEC) != 0) {
        CodeRun_destroy(run);
        return NULL;
    }
    return run;
}

/// The next granule from `from` on whose bit is `value`, or the end.
static uint32_t CodeRun_find(const CodeRun *run, uint32_t from, bool value)
{
    while (from < run->granules) {
        uint64_t word = (value ? run->taken[from / 64] : ~run->taken[from / 64]) >> from % 64;
        if (word)
            return from + (uint32_t)__builtin_ctzll(word);
        from = (from / 64 + 1) * 64;
    }
    return run->granules;
}

static void CodeRun_mark(CodeRun *run, uint32_t first, uint32_t count, bool value)
{
    for (uint32_t i = first, end = first + count; i < end;) {
        uint32_t bits = 64 - i % 64 < end - i ? 64 - i % 64 : end - i;
        uint64_t mask = (bits == 64 ? ~UINT64_C(0) : (UINT64_C(1) << bits) - 1) << i % 64;
        if (value ? run->taken[i / 64] & mask : ~run->taken[i / 64] & mask) {
            fprintf(stderr, "Memory for code was %s twice\n", value ? "given" : "freed");
            abort();
        }
        run->taken[i / 64] ^= mask;
        i += bits;
    }
    run->used = value ? run->used + count : run->used - count;
}

/// The first place for `count` granules that begins at a multiple of `alignment`. What it learns about a run that has none goes into longestFree.
static uint8_t *CodeRun_allocate(CodeRun *run, uint32_t count, uint32_t alignment)
{
    if (run->longestFree < count)
        return NULL;
    uint32_t longest = 0;
    for (uint32_t from = CodeRun_find(run, 0, false); from < run->granules;) {
        uint32_t end = CodeRun_find(run, from, true), first = (uint32_t)roundUp(from, alignment);
        if (first < end && end - first >= count) {
            CodeRun_mark(run, first, count, true);
            return run->start + (size_t)first * jitAllocationGranule;
        }
        if (end - from > longest)
            longest = end - from;
        from = CodeRun_find(run, end, false);
    }
    run->longestFree = longest;
    return NULL;
}

/// Whether the memory needs pages of its own, because it is written while a thread runs what lies beside it.
static bool needsOwnPages(const VMExecutableMemory *owner) { return !pool.writable && (owner == &noRuntime || isCompilationThread()); }

static uint8_t *allocateFrom(VMExecutableMemory *owner, uint32_t granules, uint32_t alignment, JITCompilationEffort effort)
{
    for (CodeRun *run = owner->runs; run; run = run->next) {
        uint8_t *start = CodeRun_allocate(run, granules, alignment);
        if (start) {
            if (run == owner->emptyRun)
                owner->emptyRun = NULL;
            return start;
        }
    }
    CodeRun *run = CodeRun_new(granules, effort);
    if (!run)
        return NULL;
    CodeRun **place = &owner->runs;
    while (*place && (*place)->start < run->start)
        place = &(*place)->next;
    run->next = *place;
    *place = run;
    return CodeRun_allocate(run, granules, alignment);
}

static void removeRun(VMExecutableMemory *owner, CodeRun *run)
{
    CodeRun **place = &owner->runs;
    while (*place != run)
        place = &(*place)->next;
    *place = run->next;
    CodeRun_destroy(run);
}

/// A runtime keeps one empty piece, so that a function that comes and goes does not ask the system each time.
static void freeIn(VMExecutableMemory *owner, uint8_t *start, size_t size)
{
    CodeRun *run = pool.runOfPiece[(size_t)(start - pool.start) / pieceSize];
    CodeRun_mark(run, (uint32_t)((size_t)(start - run->start) / jitAllocationGranule), (uint32_t)(size / jitAllocationGranule), false);
    run->longestFree = run->granules - run->used;
    if (run->used)
        return;
    if (run->granules == granulesInPiece && !owner->emptyRun)
        owner->emptyRun = run;
    else
        removeRun(owner, run);
}

typedef struct AllocatedHandle {
    ExecutableMemoryHandle handle;
    bool ownsPages;
} AllocatedHandle;

static bool reservePoolBytes(size_t size, JITCompilationEffort effort)
{
    if (effort != JITCompilationCanFail) {
        atomic_fetch_add_explicit(&pool.bytesAllocated, size, memory_order_relaxed);
        return true;
    }
    size_t poolUsed = atomic_load_explicit(&pool.bytesAllocated, memory_order_relaxed);
    for (;;) {
        size_t available = bytesAvailable();
        if (size > available || poolUsed > available - size)
            return false;
        if (atomic_compare_exchange_weak_explicit(&pool.bytesAllocated, &poolUsed, poolUsed + size, memory_order_relaxed, memory_order_relaxed))
            return true;
    }
}

ExecutableMemoryHandle *ExecutableAllocator_allocate(VM *vm, size_t sizeInBytes, JITCompilationEffort effort)
{
    if (!ExecutableAllocator_isValid(vm))
        return NULL;
    VMExecutableMemory *owner = ownerOf(vm);
#ifdef LOKMA_JIT_TESTS
    if (effort == JITCompilationCanFail && Fuzz_fires(Fuzz_ExecutableAllocation))
        return NULL;
#endif
    bool ownPages = needsOwnPages(owner);
    uint32_t alignment = ownPages ? (uint32_t)(pageSize / jitAllocationGranule) : 1;
    uint8_t *start = NULL;
    size_t size = 0;
    if (sizeInBytes <= pool.size) {
        size = roundUp(sizeInBytes ? sizeInBytes : 1, (size_t)alignment * jitAllocationGranule);
        Lock_lock(&owner->lock);
        size_t limit = atomic_load_explicit(&owner->limit, memory_order_relaxed);
        if (!limit) {
            Lock_unlock(&owner->lock);
            return NULL;
        }
        size_t used = atomic_load_explicit(&owner->bytesAllocated, memory_order_relaxed);
        if ((effort != JITCompilationCanFail || (size <= limit && used <= limit - size)) && reservePoolBytes(size, effort)) {
            start = allocateFrom(owner, (uint32_t)(size / jitAllocationGranule), alignment, effort);
            if (start)
                atomic_fetch_add_explicit(&owner->bytesAllocated, size, memory_order_relaxed);
            else
                atomic_fetch_sub_explicit(&pool.bytesAllocated, size, memory_order_relaxed);
        }
        Lock_unlock(&owner->lock);
    }
    if (!start) {
        if (effort == JITCompilationCanFail)
            return NULL;
        fprintf(stderr, "Ran out of executable memory while allocating %zu bytes.\n", sizeInBytes);
        abort();
    }
    AllocatedHandle *allocated = malloc(sizeof *allocated);
    if (!allocated)
        crashBecauseMemoryIsExhausted("a handle for code");
    *allocated = (AllocatedHandle){
        .handle = { .start = start, .size = (uint32_t)size, .refCount = 1 },
        .ownsPages = ownPages,
    };
    return &allocated->handle;
}

static void release(VMExecutableMemory *owner, uint8_t *start, size_t size)
{
    if (!size || memoryIsInParent())
        return;
    Lock_lock(&owner->lock);
    freeIn(owner, start, size);
    atomic_fetch_sub_explicit(&owner->bytesAllocated, size, memory_order_relaxed);
    atomic_fetch_sub_explicit(&pool.bytesAllocated, size, memory_order_relaxed);
    Lock_unlock(&owner->lock);
}

void ExecutableMemoryHandle_shrink(VM *vm, ExecutableMemoryHandle *h, size_t newSizeInBytes)
{
    if (newSizeInBytes >= h->size)
        return;
    const AllocatedHandle *allocated = (const AllocatedHandle *)h;
    VMExecutableMemory *owner = ownerOf(vm);
    size_t size = roundUp(newSizeInBytes ? newSizeInBytes : 1, allocated->ownsPages ? pageSize : jitAllocationGranule);
    if (size >= h->size)
        return;
    release(owner, h->start + size, h->size - size);
    h->size = (uint32_t)size;
}

void ExecutableMemoryHandle_deref(VM *vm, ExecutableMemoryHandle *h)
{
    if (--h->refCount)
        return;
    release(ownerOf(vm), h->start, h->size);
    free(h);
}

void VMExecutableMemory_destroy(VMExecutableMemory *memory)
{
    if (memory->runs && !memoryIsInParent()) {
        Lock_lock(&memory->lock);
        atomic_fetch_sub_explicit(&pool.bytesAllocated, atomic_load(&memory->bytesAllocated), memory_order_relaxed);
        atomic_store_explicit(&memory->bytesAllocated, 0, memory_order_relaxed);
        memory->emptyRun = NULL;
        while (memory->runs)
            removeRun(memory, memory->runs);
        Lock_unlock(&memory->lock);
    }
    Lock_lock(&ownersLock);
    if (memory->previous)
        memory->previous->next = memory->next;
    else
        owners = memory->next;
    if (memory->next)
        memory->next->previous = memory->previous;
    memory->next = memory->previous = NULL;
    Lock_unlock(&ownersLock);
}

bool ExecutableAllocator_underMemoryPressure(VM *vm)
{
    if (!ExecutableAllocator_isValid(vm))
        return false;
    VMExecutableMemory *owner = ownerOf(vm);
    return atomic_load_explicit(&pool.bytesAllocated, memory_order_relaxed) > bytesReserved() / 2
        || atomic_load_explicit(&owner->bytesAllocated, memory_order_relaxed) > atomic_load_explicit(&owner->limit, memory_order_relaxed) / 2;
}

/// M / (M - U): half full, twice as many runs before a function is compiled. All full, once as many: nothing can be compiled then.
static double multiplier(size_t allocated, size_t available)
{
    size_t divisor = allocated < available ? available - allocated : 0;
    return divisor ? (double)available / (double)divisor : 1.0;
}

double ExecutableAllocator_memoryPressureMultiplier(VM *vm, size_t addedMemoryUsage)
{
    if (!ExecutableAllocator_isValid(vm))
        return 1.0;
    VMExecutableMemory *owner = ownerOf(vm);
    double ofPool = multiplier(atomic_load_explicit(&pool.bytesAllocated, memory_order_relaxed) + addedMemoryUsage, bytesAvailable());
    double ofRuntime = multiplier(atomic_load_explicit(&owner->bytesAllocated, memory_order_relaxed) + addedMemoryUsage, atomic_load_explicit(&owner->limit, memory_order_relaxed));
    return ofPool > ofRuntime ? ofPool : ofRuntime;
}

static void memcpyAtomicIfPossible(void *dst, const void *src, size_t n)
{
#define COPY_AT_ONCE(type) if (n == sizeof(type) && !((uintptr_t)dst % sizeof(type))) { type value; memcpy(&value, src, sizeof value); __atomic_store_n((type *)dst, value, __ATOMIC_RELAXED); return; }
    COPY_AT_ONCE(uint64_t)
    COPY_AT_ONCE(uint32_t)
    COPY_AT_ONCE(uint16_t)
    COPY_AT_ONCE(uint8_t)
#undef COPY_AT_ONCE
    memcpy(dst, src, n);
}

/// False if the system refuses the right to write; nothing is changed then. If it refuses to give the right to run back, the other code of these pages is lost, and the process ends.
static bool writeCode(void *dst, const void *src, size_t n)
{
    if (!n)
        return true;
    if (!isJITPC(dst)) {
        memcpyAtomicIfPossible(dst, src, n);
        return true;
    }
    uint8_t *start = startOfFixedExecutableMemoryPool();
    size_t offset = (size_t)((uint8_t *)dst - start);
    if (n > pool.size - offset) {
        fprintf(stderr, "Code is written beyond the end of its memory\n");
        abort();
    }
    if (pool.writable) {
        memcpyAtomicIfPossible(pool.writable + offset, src, n);
        return true;
    }
    uint8_t *first = start + offset / pageSize * pageSize;
    size_t size = roundUp((size_t)((uint8_t *)dst + n - first), pageSize);
    Lock_lock(&oneAddressWriteLock);
    if (mprotect(first, size, PROT_READ | PROT_WRITE) != 0) {
        Lock_unlock(&oneAddressWriteLock);
        return false;
    }
    memcpyAtomicIfPossible(dst, src, n);
    if (mprotect(first, size, PROT_READ | PROT_EXEC) != 0)
        crashBecauseMemoryIsExhausted("the rights of memory for code");
    Lock_unlock(&oneAddressWriteLock);
    return true;
}

bool ExecutableAllocator_writeNewCode(void *dst, const void *src, size_t n) { return writeCode(dst, src, n); }

void *performJITMemcpy(void *dst, const void *src, size_t n)
{
    if (!writeCode(dst, src, n))
        crashBecauseMemoryIsExhausted("the rights of memory for code");
    return dst;
}

void ExecutableAllocator_cacheFlush(void *code, size_t size)
{
#if defined(__APPLE__)
    sys_icache_invalidate(code, size);
#else
    __builtin___clear_cache((char *)code, (char *)code + size);
    if (pool.writable)
        tellCores();
#endif
}
