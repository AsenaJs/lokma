/// Memory for code: what ExecutableAllocator.h, ExecutableMemoryHandle.h of JavaScriptCore and CompilationThread.h of its WTF (two-clause BSD) offer beyond `assembler.h`.
///
/// One pool for the process: 256 MB of addresses on x64, 120 MB on arm64, where every near jump reaches every place of it, so there are no jump islands. `Options.jitMemoryReservationSize` gives another
/// size. A quarter, at least 256 KB, is kept back for JITCompilationMustSucceed. The first allocation reserves it.
///
/// The pool gives a runtime pieces of 64 KB, and no two runtimes share one. A runtime gives code in granules of 32 bytes out of its pieces, and gives an empty piece back.
///
/// No address can be written and run. There are two ways, and the host chooses before the first allocation:
/// - **Two addresses** (Linux, ExecutableAllocator_useTwoAddresses()): the code runs at one and is written at the other. No right changes, so any thread writes while others run. A child made by fork()
///   has neither: it gets no memory for code, and running old code ends it with SIGSEGV.
/// - **One address:** a page loses its right to run while it is written. So what a compiler thread allocates, and what belongs to no runtime, gets whole pages to itself; everything else is written on
///   the thread of its runtime, which then runs nothing. A child made by fork() goes on with a copy.
#ifndef LOKMA_EXECUTABLE_ALLOCATOR_H
#define LOKMA_EXECUTABLE_ALLOCATOR_H
#include "assembler.h"

enum { jitAllocationGranule = 32 };

/// The code of one runtime. It lies in the runtime; VM_executableMemory() is given by who holds the fields of the runtime. Its fields are for ExecutableAllocator.c alone.
typedef struct VMExecutableMemory {
    struct VMExecutableMemory *next, *previous;
    struct CodeRun *runs, *emptyRun;
    _Atomic size_t bytesAllocated, limit;
    Lock lock;
} VMExecutableMemory;
VMExecutableMemory *VM_executableMemory(VM *vm);
void VMExecutableMemory_initialize(VMExecutableMemory *memory);
/// When nobody runs or compiles for the runtime any more. A handle that is still there may not be used after it.
void VMExecutableMemory_destroy(VMExecutableMemory *memory);
/// JS_SetJITCodeSize(): the most bytes of code of the runtime, SIZE_MAX for as many as the pool has, 0 for none at all. Code that must succeed may go beyond it, but for 0.
void VMExecutableMemory_setLimit(VMExecutableMemory *memory, size_t bytes);

/// JS_UseTwoJITAddresses(). False if the pool is there already with one address.
bool ExecutableAllocator_useTwoAddresses(void);
/// JS_SetJITProcessLimit(): the most bytes that all runtimes take in pieces. Code that must succeed may go beyond it, but not beyond the pool. 0 before the first allocation: no pool.
void ExecutableAllocator_setProcessLimit(size_t bytes);
/// The bytes of all pieces that are taken.
size_t ExecutableAllocator_bytesTaken(void);
/// Whether `vm` can have machine code. `vm` is NULL here and below for code that belongs to no runtime.
bool ExecutableAllocator_isValid(VM *vm);
/// A count of 1. NULL without room if it can fail, and always if isValid() is false. Without room for JITCompilationMustSucceed the process ends.
ExecutableMemoryHandle *ExecutableAllocator_allocate(VM *vm, size_t sizeInBytes, JITCompilationEffort effort);
/// Gives back what lies behind `newSizeInBytes`.
void ExecutableMemoryHandle_shrink(VM *vm, ExecutableMemoryHandle *h, size_t newSizeInBytes);

/// [start, end) of the pool, NULL without one.
void *startOfFixedExecutableMemoryPool(void), *endOfFixedExecutableMemoryPool(void);
static inline bool isJITPC(const void *pc)
{
    const void *start = startOfFixedExecutableMemoryPool();
    return start && (uintptr_t)start <= (uintptr_t)pc && (uintptr_t)pc < (uintptr_t)endOfFixedExecutableMemoryPool();
}

/// The only way to write finished code, `dst` is the address where it runs. 1, 2, 4 or 8 bytes that are aligned are written at once, so a thread that runs them meets the old or the new ones. Outside of the pool
/// it is memcpy(). It does not flush. If the system refuses the right to write (one address), the process ends: whoever patches finished code relies on it.
void *performJITMemcpy(void *dst, const void *src, size_t n);
/// The same for code that nobody runs yet. False if the system refuses the right to write: there is no memory for this code, and all other code is as it was.
bool ExecutableAllocator_writeNewCode(void *dst, const void *src, size_t n);
/// After each write, with the address where the code runs: no thread runs the old bytes any more.
void ExecutableAllocator_cacheFlush(void *code, size_t size);

/// A thread that compiles beside the runtime says so once at its beginning: exchangeIsCompilationThread(true).
bool isCompilationThread(void), exchangeIsCompilationThread(bool newValue);
#endif
