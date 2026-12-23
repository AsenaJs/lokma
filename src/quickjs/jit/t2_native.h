/// Machine code for a function: the stencils of its operations, one after the other, with the operands filled in. A pointer is
/// never part of the code: it lies in a list of places beside it. So the same code can be made when a program is built.

typedef struct T2Hole {
    uint16_t at;
    uint8_t what;
    uint8_t is_relative;
    int32_t addend;
} T2Hole;

typedef struct T2Stencil {
    uint32_t start;
    uint16_t first_hole;
    uint16_t size;
    uint16_t hole_count;
} T2Stencil;

enum { T2_IS_A, T2_IS_B, T2_IS_D, T2_IS_X, T2_IS_P, T2_IS_NEXT, T2_IS_JUMP, T2_IS_HELPER, T2_IS_CONSTANT };

#include "t2_stencils.h"
#include <sys/mman.h>

#define T2_REGION_SIZE ((size_t)32 << 20)

/// One region of addresses below 2 GB for each thread: code from the start, places and caches from the end. The code can be
/// written or run, never both at once.
typedef struct T2Region {
    uint8_t *start;
    size_t code_used;
    size_t data_used;
    size_t live;
} T2Region;

static _Thread_local T2Region t2_region;
static _Thread_local bool t2_native_enabled = true;

/// Memory for code, writable for now. NULL where the code could not reach the functions of the runtime, because the program was loaded
/// above 2 GB, or where the system allows no new code.
static uint8_t *t2_map(size_t size)
{
    void *at = (uintptr_t)t2_map >> 31 ? MAP_FAILED : mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (mprotect(at, 4096, PROT_READ | PROT_EXEC) != 0 || mprotect(at, 4096, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Without a region everything stays with the interpreter.
static bool t2_reserve(T2Region *region)
{
    if (region->start)
        return true;
    region->start = t2_map(T2_REGION_SIZE);
    if (!region->start) {
        t2_native_enabled = false;
        return false;
    }
    madvise(region->start, T2_REGION_SIZE, MADV_NOHUGEPAGE);
    return true;
}

static void *t2_take_data(size_t size)
{
    T2Region *region = &t2_region;
    size = (size + 15) & ~(size_t)15;
    if (!t2_reserve(region) || region->data_used + size > T2_REGION_SIZE / 4)
        return NULL;
    region->data_used += size;
    return region->start + T2_REGION_SIZE - region->data_used;
}

/// Single functions do not give their place back. With the last one the region goes, at the latest when the runtime of a worker ends.
static void t2_native_freed(void)
{
    T2Region *region = &t2_region;

    if (--region->live != 0)
        return;
    munmap(region->start, T2_REGION_SIZE);
    *region = (T2Region){ 0 };
}

/// Whether this thread can translate, without keeping memory for it.
static bool t2_native_works(void)
{
    uint8_t *at;

    if (t2_region.start || !t2_native_enabled)
        return t2_native_enabled;
    at = t2_map(4096);
    if (at)
        munmap(at, 4096);
    return at != NULL;
}

static const T2Stencil *t2_stencil_of(const uint64_t *word)
{
    return &t2_stencils[(uint32_t)(word[2] >> 32) & T2_X_OWNS_A ? 1 : 0][word[0]];
}

/// Puts the code of one operation at its place: `at` says where it and all those behind and before it begin, from `start` on.
static void t2_fill(uint8_t *start, const uint32_t *at, const T2Stencil *stencil, const uint64_t *word, uint64_t place)
{
    uint8_t *to = start + at[0];

    memcpy(to, t2_stencil_code + stencil->start, stencil->size);
    for (int i = 0; i < stencil->hole_count; i++) {
        const T2Hole *hole = &t2_stencil_holes[stencil->first_hole + i];
        uint64_t value;
        switch (hole->what) {
        case T2_IS_A: value = (uint32_t)word[1]; break;
        case T2_IS_B: value = word[1] >> 32; break;
        case T2_IS_D: value = (uint32_t)word[2]; break;
        case T2_IS_X: value = word[2] >> 32; break;
        case T2_IS_P: value = place; break;
        case T2_IS_NEXT: value = (uintptr_t)(start + at[1]); break;
        case T2_IS_JUMP: value = (uintptr_t)(start + at[(int32_t)word[2] / (8 * T2_WORDS)]); break;
        case T2_IS_HELPER: value = (uintptr_t)t2_helpers[word[1] >> 32]; break;
        case T2_IS_CONSTANT: value = (uintptr_t)t2_stencil_constants; break;
        default: value = (uintptr_t)t2_stencil_addresses[hole->what - 16]; break;
        }
        value += (int64_t)hole->addend;
        if (hole->is_relative)
            value -= (uintptr_t)to + hole->at;
        put_u32(to + hole->at, value);
    }
}

/// `words` still have the numbers of the operations, and in jumps the distance in words. The caches are in the region already.
/// The first page may hold code that is running: if that cannot be made executable again, nothing can go on.
static bool t2_assemble(T2Builder *t, T2Code *code, const uint64_t *words)
{
    T2Region *region = &t2_region;
    uint32_t count = t->word_count / T2_WORDS, size = 0, places = 0;
    uint32_t *at;
    uint64_t *place;
    uint8_t *start;
    size_t page = 4096, from, to;

    if (!t2_reserve(region))
        return false;
    at = js_malloc_rt(t->ctx->rt, sizeof(uint32_t) * (count + 1));
    if (!at)
        return false;
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t *word = words + i * T2_WORDS;
        at[i] = size;
        size += t2_stencil_of(word)->size;
        places += word[0] == T2O_constant ? 2 : word[3] && !t2_takes_cache(word[0]);
    }
    at[count] = size;
    place = t2_take_data(places * sizeof(uint64_t));
    if (!place || region->code_used + size > T2_REGION_SIZE * 3 / 4) {
        js_free_rt(t->ctx->rt, at);
        return false;
    }
    code->places = place;
    code->place_count = places;
    start = region->start + region->code_used;
    from = region->code_used & ~(page - 1);
    to = (region->code_used + size + page - 1) & ~(page - 1);
    if (mprotect(region->start + from, to - from, PROT_READ | PROT_WRITE) != 0) {
        js_free_rt(t->ctx->rt, at);
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t *word = words + i * T2_WORDS;
        uint64_t where = 0;
        if (t2_takes_cache(word[0])) {
            where = word[3];
        } else if (word[0] == T2O_constant) {
            *(JSValue *)place = *(JSValue *)(uintptr_t)word[3];
            where = (uintptr_t)place;
            place += 2;
        } else if (word[3]) {
            *place = word[3];
            where = (uintptr_t)place++;
        }
        t2_fill(start, at + i, t2_stencil_of(word), word, where);
    }
    if (mprotect(region->start + from, to - from, PROT_READ | PROT_EXEC) != 0) {
        if (from != region->code_used)
            abort();
        js_free_rt(t->ctx->rt, at);
        return false;
    }
    region->code_used = (region->code_used + size + 15) & ~(size_t)15;
    region->live++;
    code->start = (const char *)start;
    code->native_size = size;
    for (uint32_t i = 0; i < code->entry_count; i++)
        code->entries[i].at = at[code->entries[i].at / (8 * T2_WORDS)];
    js_free_rt(t->ctx->rt, at);
    return true;
}
