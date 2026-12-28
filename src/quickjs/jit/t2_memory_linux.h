/// Linux: code first, data behind it. The code has one address, and `mprotect` makes a page writable or executable. Where the host has asked
/// for it with JS_UseTwoJITAddresses(), the code has two addresses of the same memory, that of a file without a name: one to run it, close to
/// the functions of the program, and one to write it, somewhere at random with nothing beside it. No right changes after the start then, so a
/// new function stops no other thread. `handle` is the address to write, NULL for one address.
///
/// The price is fork(): a child gets neither view, since it must not run code that its parent goes on writing. So the host promises that a child
/// made by fork() without exec() runs no script. A child that does all the same ends with SIGSEGV at its first call of a translated function:
/// the code is not mapped there, and no region is made in a child that could take its place.
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#ifdef __aarch64__
#include <linux/membarrier.h>
#endif
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

/// A mapping at exactly this address, or NULL. A kernel from before 4.17 takes the address as a wish.
static uint8_t *t2_memory_at(uintptr_t address, size_t size)
{
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (address ? MAP_FIXED_NOREPLACE : 0), -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (address && at != (void *)address) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Free addresses from where calls reach the functions around `home`. Below the program there is nothing. Above it is the heap, which grows
/// upwards, so the search there begins at the far end.
static uint8_t *t2_memory_close_to(uintptr_t home, size_t size)
{
    uintptr_t step = (T2_REACH >> 6) + 1, reach = T2_REACH - T2_REACH / 8 - step, middle = home - home % step;
    uint8_t *at;

    for (uintptr_t away = size; away < reach && away < middle; away += step)
        if ((at = t2_memory_at(middle - away, size)))
            return at;
    for (uintptr_t away = (reach - size) / step * step; away > 0; away -= step)
        if ((at = t2_memory_at(middle + away, size)))
            return at;
    return NULL;
}

/// The system has refused two addresses for a reason that does not pass, so no region of the process asks again.
static bool t2_views_refused;
/// The process that has made views, 0 before.
static pid_t t2_views_owner;

/// Whether the host has asked for two addresses. The first region that asks ends the time in which the host can.
static bool t2_wants_two_addresses(void)
{
    int found = JS_JIT_UNDECIDED;
    __atomic_compare_exchange_n(&js_jit_addresses, &found, JS_JIT_ONE_ADDRESS, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return found == JS_JIT_TWO_ADDRESSES;
}

/// Whether what one core has written is seen as code by the others without a change of rights. On arm64 each core has to be told, which the
/// kernel does with membarrier(2) if it can; x86 needs nothing.
static bool t2_cores_can_be_told(void)
{
#ifdef __aarch64__
    return syscall(SYS_membarrier, MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0) == 0;
#else
    return true;
#endif
}

static void t2_tell_cores(void)
{
#ifdef __aarch64__
    if (syscall(SYS_membarrier, MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0) != 0)
        abort();
#endif
}

/// Where a view to write is wished: anywhere in a space that is mostly empty, so that no overflow of another memory runs into it.
static void *t2_memory_anywhere(size_t page)
{
    uint64_t random = 0;
    if (syscall(SYS_getrandom, &random, sizeof(random), 0) != sizeof(random))
        return NULL;
    return (void *)(uintptr_t)((0x100000000000 + random % 0x500000000000) & ~(uint64_t)(page - 1));
}

/// Maps a file without a name twice: over the `size` bytes at `at` to run, and at another address to write, which it gives. NULL if the system
/// does not, and then `at` is ordinary memory as before.
static uint8_t *t2_memory_views(uint8_t *at, size_t size, size_t page)
{
    enum { CLOSE_ON_EXEC = 1, MAY_RUN = 0x10 };
    struct rlimit largest_file;
    if (__atomic_load_n(&t2_views_refused, __ATOMIC_RELAXED) || !t2_cores_can_be_told())
        return NULL;
    if (getrlimit(RLIMIT_FSIZE, &largest_file) != 0 || (largest_file.rlim_cur != RLIM_INFINITY && largest_file.rlim_cur < size))
        return NULL;
    int file = syscall(SYS_memfd_create, "lokma-jit", CLOSE_ON_EXEC | MAY_RUN);
    if (file < 0 && errno == EINVAL)
        file = syscall(SYS_memfd_create, "lokma-jit", CLOSE_ON_EXEC);
    uint8_t *written = MAP_FAILED;
    if (file >= 0 && ftruncate(file, size) == 0)
        written = mmap(t2_memory_anywhere(page), size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, file, 0);
    bool runs = written != MAP_FAILED && mmap(at, size, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_NORESERVE | MAP_FIXED, file, 0) != MAP_FAILED;
    if (!runs && (errno == ENOSYS || errno == EPERM || errno == EACCES))
        __atomic_store_n(&t2_views_refused, true, __ATOMIC_RELAXED);
    if (file >= 0)
        close(file);
    if (runs)
        runs = madvise(at, size, MADV_DONTFORK) == 0 && madvise(written, size, MADV_DONTFORK) == 0;
    if (!runs) {
        if (written != MAP_FAILED) {
            munmap(written, size);
            (void)mmap(at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
        }
        return NULL;
    }
    madvise(written, size, MADV_DONTDUMP);
    __atomic_store_n(&t2_views_owner, getpid(), __ATOMIC_RELAXED);
    return written;
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, page = sysconf(_SC_PAGESIZE);
    bool two = t2_wants_two_addresses();
    pid_t owner = __atomic_load_n(&t2_views_owner, __ATOMIC_RELAXED);

    if (two && owner && owner != getpid())
        return false;

    size_t returns;
    bool searches = t2_begin_near_search(size, &returns);
    uint8_t *at = searches ? t2_memory_close_to(home, size) : NULL;

    if (at && searches)
        t2_end_near_search(size, returns, true);
    if (!at) {
        at = t2_memory_at(0, size);
        if (at && searches)
            t2_end_near_search(size, returns, false);
    }
    if (!at)
        return false;
    if (mprotect(at, page, PROT_READ | PROT_EXEC) != 0 || mprotect(at, page, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, size);
        return false;
    }
    uint8_t *written = two ? t2_memory_views(at, code_size, page) : NULL;
    if (two && !written && mprotect(at, code_size, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, size);
        return false;
    }
    madvise(at, size, MADV_NOHUGEPAGE);
    *memory = (T2Memory){ .code = at, .data = at + code_size, .code_size = code_size, .data_size = data_size, .page = page, .handle = written };
    return true;
}

static bool t2_memory_protect(const T2Memory *memory, uint8_t *at, size_t size, int rights)
{
    size_t before = (uintptr_t)at % memory->page;
    return mprotect(at - before, before + size, rights) == 0;
}

static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size)
{
    uint8_t *written = memory->handle;

    if (written)
        memcpy(written + (at - memory->code), from, size);
    else if (t2_memory_protect(memory, at, size, PROT_READ | PROT_WRITE))
        memcpy(at, from, size);
    else
        return false;
    __builtin___clear_cache((char *)at, (char *)at + size);
    if (written)
        t2_tell_cores();
    else if (!t2_memory_protect(memory, at, size, PROT_READ | PROT_EXEC))
        abort();
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    if (memory->handle)
        munmap(memory->handle, memory->code_size);
    munmap(memory->code, memory->code_size + memory->data_size);
}
