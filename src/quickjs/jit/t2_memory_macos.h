/// macOS on arm64: one mapping, code first. `mprotect` makes a page writable or executable, as on Linux.
///
/// This is ordinary memory and not one with MAP_JIT, which a thread switches as a whole between writing and running without a system call: a
/// virtual Mac has no such switch, and a real one refuses `mprotect` for such memory. So only ordinary memory goes one way on both. A program
/// with a hardened runtime needs the entitlement `com.apple.security.cs.allow-unsigned-executable-memory` for it.
#include <libkern/OSCacheControl.h>
#include <sys/mman.h>

/// A mapping at exactly this address, or NULL. With 0 for the address the system chooses.
static uint8_t *t2_memory_at(uintptr_t address, size_t size)
{
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (address && at != (void *)address) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Below the program nothing can be mapped. Above it are its libraries and the heap, with holes between them.
static uint8_t *t2_memory_close_to(uintptr_t home, size_t size)
{
    uintptr_t step = (T2_REACH >> 6) + 1, reach = T2_REACH - T2_REACH / 8 - step, middle = home - home % step;
    uint8_t *at;

    for (uintptr_t away = step; away < reach - size; away += step)
        if ((at = t2_memory_at(middle + away, size)))
            return at;
    return NULL;
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, page = getpagesize();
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
    *memory = (T2Memory){ .code = at, .data = at + code_size, .code_size = code_size, .data_size = data_size, .page = page };
    return true;
}

static bool t2_memory_protect(const T2Memory *memory, uint8_t *at, size_t size, int rights)
{
    size_t before = (uintptr_t)at % memory->page;
    return mprotect(at - before, before + size, rights) == 0;
}

static bool t2_memory_write(const T2Memory *memory, uint8_t *at, size_t size)
{
    return t2_memory_protect(memory, at, size, PROT_READ | PROT_WRITE);
}

static bool t2_memory_run(const T2Memory *memory, uint8_t *at, size_t size)
{
    sys_icache_invalidate(at, size);
    return t2_memory_protect(memory, at, size, PROT_READ | PROT_EXEC);
}

static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size)
{
    if (!t2_memory_write(memory, at, size))
        return false;
    memcpy(at, from, size);
    if (!t2_memory_run(memory, at, size))
        abort();
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    munmap(memory->code, memory->code_size + memory->data_size);
}
