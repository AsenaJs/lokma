/// Machine code for a function: the stencils of its operations, one after the other, with the operands filled in. A pointer is
/// never part of the code: it lies in a list of places beside it. Everything else in the code is a number of 32 bits or a distance, so the
/// code can lie at any address.
///
/// What differs from system to system is behind two interfaces. `t2_target.h` chooses who fills them in, and nothing else in this folder
/// asks for a system or a processor.
///
/// A system (`t2_memory_*.h`) has the memory:
///
/// - `t2_memory_get` finds memory for code and for data, close to the address `home` if it can, and proves that code may run there.
/// - `t2_memory_write` makes a range of the code writable, `t2_memory_run` makes it executable and tells the processor that it has changed.
/// - `t2_memory_give_back` ends it.
///
/// A processor (`t2_code_*.h`) knows its instructions:
///
/// - `T2_REACH` is how far a call reaches.
/// - `t2_put_hole` writes a value into an instruction.
/// - `t2_put_way` writes a jump of `T2_WAY_SIZE` bytes that reaches every address.

/// stencils.ts makes sure that everything fits.
typedef struct T2Hole {
    uint32_t at : 10;
    uint32_t what : 6;
    uint32_t kind : 3;
    int32_t addend : 13;
} T2Hole;

typedef struct T2Stencil {
    uint32_t start;
    uint16_t first_hole;
    uint16_t size;
    uint16_t hole_count;
} T2Stencil;

enum { T2_IS_A, T2_IS_B, T2_IS_D, T2_IS_X, T2_IS_P, T2_IS_NEXT, T2_IS_JUMP, T2_IS_HELPER, T2_IS_CONSTANT, T2_IS_ADDRESS = 16 };

/// `page` is the size of the ranges that `t2_memory_write` and `t2_memory_run` change, `handle` belongs to the system.
typedef struct T2Memory {
    uint8_t *code;
    uint8_t *data;
    size_t code_size;
    size_t data_size;
    size_t page;
    void *handle;
} T2Memory;

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size);
static bool t2_memory_write(const T2Memory *memory, uint8_t *at, size_t size);
static bool t2_memory_run(const T2Memory *memory, uint8_t *at, size_t size);
static void t2_memory_give_back(T2Memory *memory);

#include "t2_target.h"

#define T2_CODE_SIZE ((size_t)24 << 20)
#define T2_DATA_SIZE ((size_t)8 << 20)

/// The memory of one thread: code, and beside it places and caches. The code can be written or run, never both at once.
typedef struct T2Region {
    T2Memory memory;
    size_t code_used;
    size_t data_used;
    size_t live;
    bool has_ways;
} T2Region;

static _Thread_local T2Region t2_region;
static _Thread_local bool t2_native_enabled = true;

/// The functions that code calls: the ones that stencils name, then the helpers.
#define T2_ADDRESS_COUNT countof(t2_stencil_addresses)
#define T2_WAY_COUNT (T2_ADDRESS_COUNT + T2H_COUNT)

static uintptr_t t2_function(size_t i)
{
    return i < T2_ADDRESS_COUNT ? (uintptr_t)t2_stencil_addresses[i] : (uintptr_t)t2_helpers[i - T2_ADDRESS_COUNT];
}

static bool t2_is_within(uintptr_t a, uintptr_t b, uintptr_t distance)
{
    return (a < b ? b - a : a - b) < distance;
}

/// Whether a call from anywhere in the code reaches each function.
static bool t2_reaches_all(const T2Memory *memory)
{
    for (size_t i = 0; i < T2_WAY_COUNT; i++)
        if (!t2_is_within(t2_function(i), (uintptr_t)memory->code, T2_REACH) || !t2_is_within(t2_function(i), (uintptr_t)memory->code + memory->code_size, T2_REACH))
            return false;
    return true;
}

/// Memory close to `home`. Where functions are out of reach of it, the code begins with a way to each of them.
static bool t2_reserve_near(T2Region *region, uintptr_t home)
{
    T2Region made = { 0 };
    size_t size = T2_WAY_COUNT * T2_WAY_SIZE;

    if (!t2_memory_get(&made.memory, home, T2_CODE_SIZE, T2_DATA_SIZE))
        return false;
    made.has_ways = !t2_reaches_all(&made.memory);
    if (made.has_ways) {
        if (!t2_memory_write(&made.memory, made.memory.code, size)) {
            t2_memory_give_back(&made.memory);
            return false;
        }
        for (size_t i = 0; i < T2_WAY_COUNT; i++)
            t2_put_way(made.memory.code + i * T2_WAY_SIZE, t2_function(i));
        if (!t2_memory_run(&made.memory, made.memory.code, size)) {
            t2_memory_give_back(&made.memory);
            return false;
        }
        made.code_used = size;
    }
    memcpy(made.memory.data, t2_stencil_constants, sizeof(t2_stencil_constants));
    made.data_used = (sizeof(t2_stencil_constants) + 15) & ~(size_t)15;
    *region = made;
    return true;
}

/// Without a region everything stays with the interpreter.
static bool t2_reserve(T2Region *region)
{
    if (!region->memory.code)
        t2_native_enabled = t2_reserve_near(region, (uintptr_t)t2_reserve);
    return t2_native_enabled;
}

static void *t2_take_data(size_t size)
{
    T2Region *region = &t2_region;
    size = (size + 15) & ~(size_t)15;
    if (!t2_reserve(region) || region->data_used + size > T2_DATA_SIZE)
        return NULL;
    region->data_used += size;
    return region->memory.data + region->data_used - size;
}

/// Single functions do not give their place back. With the last one the region goes, at the latest when the runtime of a worker ends.
static void t2_native_freed(void)
{
    T2Region *region = &t2_region;

    if (--region->live != 0)
        return;
    t2_memory_give_back(&region->memory);
    *region = (T2Region){ 0 };
}

/// Whether this thread can translate, without keeping memory for it.
static bool t2_native_works(void)
{
    T2Memory memory = { 0 };

    if (t2_region.memory.code || !t2_native_enabled)
        return t2_native_enabled;
    if (!t2_memory_get(&memory, (uintptr_t)t2_native_works, T2_CODE_SIZE, T2_DATA_SIZE))
        return false;
    t2_memory_give_back(&memory);
    return true;
}

static const T2Stencil *t2_stencil_of(const uint64_t *word)
{
    _Static_assert(T2_X_OWNS_B == 2 * T2_X_OWNS_A, "the two bits are the number of a form");
    return &t2_stencils[t2_forms[(uint32_t)(word[2] >> 32) / T2_X_OWNS_A & 3][word[0]]];
}

/// What code jumps to for a function.
static uint64_t t2_callee(const T2Region *region, size_t i)
{
    return region->has_ways ? (uintptr_t)region->memory.code + i * T2_WAY_SIZE : t2_function(i);
}

/// Puts the code of one operation at its place: `at` says where it and all those behind and before it begin, from `start` on.
static void t2_fill(const T2Region *region, uint8_t *start, const uint32_t *at, const T2Stencil *stencil, const uint64_t *word, uint64_t place)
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
        case T2_IS_HELPER: value = t2_callee(region, T2_ADDRESS_COUNT + (word[1] >> 32)); break;
        case T2_IS_CONSTANT: value = (uintptr_t)region->memory.data; break;
        default: value = t2_callee(region, hole->what - T2_IS_ADDRESS); break;
        }
        t2_put_hole(to + hole->at, hole->kind, value + (int64_t)hole->addend);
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
    start = region->memory.code + region->code_used;
    if (!place || region->code_used + size > T2_CODE_SIZE || !t2_memory_write(&region->memory, start, size)) {
        js_free_rt(t->ctx->rt, at);
        return false;
    }
    code->places = place;
    code->place_count = places;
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
        t2_fill(region, start, at + i, t2_stencil_of(word), word, where);
    }
    if (!t2_memory_run(&region->memory, start, size)) {
        if (region->code_used % region->memory.page)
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
