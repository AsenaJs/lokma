/// macOS on arm64. Code needs a mapping with MAP_JIT, which each thread switches as a whole between writing and running. A program with a
/// hardened runtime gets one only with the entitlement `com.apple.security.cs.allow-jit`. The caches change while code runs, so data is a
/// mapping of its own, close enough for `adrp`.
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <sys/mman.h>

#define T2_REACH_OF_DATA ((uintptr_t)1 << 32)

/// A mapping at exactly this address, or NULL. With 0 for the address the system chooses.
static uint8_t *t2_memory_at(uintptr_t address, size_t size, int flags)
{
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE | (flags & MAP_JIT ? PROT_EXEC : 0), MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | flags, -1, 0);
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
        if ((at = t2_memory_at(middle + away, size, MAP_JIT)))
            return at;
    return NULL;
}

static uint8_t *t2_memory_for_data(uintptr_t code, size_t code_size, size_t size)
{
    uint8_t *at = t2_memory_at(code + code_size, size, 0);
    uintptr_t distance;

    if (!at)
        at = t2_memory_at(0, size, 0);
    if (!at)
        return NULL;
    distance = (uintptr_t)at < code ? code + code_size - (uintptr_t)at : (uintptr_t)at + size - code;
    if (distance < T2_REACH_OF_DATA)
        return at;
    munmap(at, size);
    return NULL;
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    uint8_t *code, *data;

    if (!pthread_jit_write_protect_supported_np())
        return false;
    code = t2_memory_close_to(home, code_size);
    if (!code)
        code = t2_memory_at(0, code_size, MAP_JIT);
    if (!code)
        return false;
    data = t2_memory_for_data((uintptr_t)code, code_size, data_size);
    if (!data) {
        munmap(code, code_size);
        return false;
    }
    *memory = (T2Memory){ .code = code, .data = data, .code_size = code_size, .data_size = data_size, .page = getpagesize() };
    return true;
}

static bool t2_memory_write(const T2Memory *memory, uint8_t *at, size_t size)
{
    pthread_jit_write_protect_np(false);
    return true;
}

static bool t2_memory_run(const T2Memory *memory, uint8_t *at, size_t size)
{
    pthread_jit_write_protect_np(true);
    sys_icache_invalidate(at, size);
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    munmap(memory->code, memory->code_size);
    munmap(memory->data, memory->data_size);
}
