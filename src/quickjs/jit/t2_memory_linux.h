/// Linux: one mapping, code first. `mprotect` makes a page writable or executable.
#include <sys/mman.h>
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

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, page = sysconf(_SC_PAGESIZE);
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
    madvise(at, size, MADV_NOHUGEPAGE);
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
    __builtin___clear_cache((char *)at, (char *)at + size);
    return t2_memory_protect(memory, at, size, PROT_READ | PROT_EXEC);
}

static void t2_memory_give_back(T2Memory *memory)
{
    munmap(memory->code, memory->code_size + memory->data_size);
}
