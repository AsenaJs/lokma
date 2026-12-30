/// Machine code for a function: the stencils of its operations, one after the other, with the operands filled in. A pointer is
/// never part of the code: it lies in a list of places beside it. Everything else in the code is a number of 32 bits or a distance. It is put
/// together in ordinary memory, with the distances of the address where it will run, and copied there once.
///
/// What differs from system to system is behind two interfaces. `t2_target.h` chooses who fills them in, and nothing else in this folder
/// asks for a system or a processor.
///
/// A system (`t2_memory_*.h`) has the memory:
///
/// - `t2_memory_get` finds memory for code and for data, close to the address `home` if it can, and proves that code may run there.
/// - `t2_memory_put` copies finished code from ordinary memory to where it runs and tells the processor. How that memory is written is its
///   business, and nobody else has an address to write it. It gives false only if nothing was written; if it has written and cannot make the
///   code executable again, it ends the process, since the pages may hold code that is running.
/// - `t2_memory_give_back` ends it.
///
/// A processor (`t2_code_*.h`) knows its instructions:
///
/// - `T2_REACH` is how far a call reaches.
/// - `t2_put_hole` writes a value into an instruction that will run at another address than the one it is written at.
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

/// `page` is the size of the ranges whose rights change, `handle` belongs to the system.
typedef struct T2Memory {
    uint8_t *code;
    uint8_t *data;
    size_t code_size;
    size_t data_size;
    size_t page;
    void *handle;
} T2Memory;

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size);
static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size);
static void t2_memory_give_back(T2Memory *memory);

/// What the searches for memory close to a function have learnt, for the whole process: the smallest size for which one has found no room
/// although there was memory elsewhere. Without this every region of a process with many asks for about a hundred addresses, each question
/// holds the lock of the address space, and the threads of the process wait for each other. So no search is made for as much or more, until
/// one of these: memory close to the code is given back, or it is the turn of every T2_SEARCHES_AGAIN-th region that would do without, since
/// room can also come from what is not ours.
static size_t t2_no_near_room = SIZE_MAX;
static size_t t2_near_returns;
static uint32_t t2_regions_without_search;
#define T2_SEARCHES_AGAIN 256

/// Whether to search for `size`, and in `returns` what t2_end_near_search() needs to know about the time of the search.
static bool t2_begin_near_search(size_t size, size_t *returns)
{
    *returns = __atomic_load_n(&t2_near_returns, __ATOMIC_SEQ_CST);
    return size < __atomic_load_n(&t2_no_near_room, __ATOMIC_SEQ_CST)
        || __atomic_fetch_add(&t2_regions_without_search, 1, __ATOMIC_RELAXED) % T2_SEARCHES_AGAIN == T2_SEARCHES_AGAIN - 1;
}

/// Only for a search that has been made: one that was skipped knows nothing. A search that has found room takes back what was learnt only for
/// sizes up to its own. A search that has found no room says nothing if memory has been given back while it went on, since it may have passed
/// that place before.
static void t2_end_near_search(size_t size, size_t returns, bool found)
{
    if (found) {
        if (size >= __atomic_load_n(&t2_no_near_room, __ATOMIC_SEQ_CST))
            __atomic_store_n(&t2_no_near_room, SIZE_MAX, __ATOMIC_SEQ_CST);
        return;
    }
    size_t least = __atomic_load_n(&t2_no_near_room, __ATOMIC_SEQ_CST);
    while (size < least && !__atomic_compare_exchange_n(&t2_no_near_room, &least, size, true, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
    }
    if (__atomic_load_n(&t2_near_returns, __ATOMIC_SEQ_CST) != returns)
        __atomic_store_n(&t2_no_near_room, SIZE_MAX, __ATOMIC_SEQ_CST);
}

#include "t2_target.h"

/// Memory that has been given back: where it lay close enough to the code, a search can find room again.
static void t2_gave_back_at(const uint8_t *code)
{
    uintptr_t at = (uintptr_t)code, home = (uintptr_t)t2_gave_back_at;
    if ((at < home ? home - at : at - home) < T2_REACH) {
        __atomic_fetch_add(&t2_near_returns, 1, __ATOMIC_SEQ_CST);
        __atomic_store_n(&t2_no_near_room, SIZE_MAX, __ATOMIC_SEQ_CST);
    }
}

/// A test has a small region, so that its memory goes round.
#ifndef T2_CODE_SIZE
#define T2_CODE_SIZE ((size_t)24 << 20)
#define T2_DATA_SIZE ((size_t)8 << 20)
#endif

/// The memory of one function: a piece of the code and a piece of the data, whose first bytes this is. Both areas are divided in the same order
/// and without a gap, so the neighbours of a block in the data are its neighbours in the code. `before` is the size of the data of the one in
/// front. Two free blocks never lie side by side, and the last one is never free: what lies behind it has not been used, or is unused again.
typedef struct T2Block {
    _Alignas(16) struct T2Block *next;
    struct T2Block *previous;
    uint32_t code;
    uint32_t code_size;
    uint32_t data_size;
    uint32_t before;
    bool is_free;
} T2Block;

/// The memory of one runtime: code, and beside it places and caches. The code can be written or run, never both at once. It goes with the runtime
/// from thread to thread: nothing here belongs to the thread that runs it.
typedef struct T2Region {
    T2Memory memory;
    size_t code_used;
    size_t data_used;
    size_t live;
    T2Block *last;
    T2Block *free;
    bool has_ways;
    bool is_large;
    bool has_refused;
    bool is_over_limit;
} T2Region;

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

static bool t2_large_is_taken;

#ifdef T2_LARGE_CODE_SIZE
#define T2_MOST_CODE_SIZE T2_LARGE_CODE_SIZE
#else
#define T2_MOST_CODE_SIZE T2_CODE_SIZE
#endif
/// The least that a host can ask for, and the step of the sizes in between: the largest granularity of the systems.
#define T2_LEAST_CODE_SIZE ((size_t)256 << 10)
#define T2_SIZE_STEP ((size_t)64 << 10)

/// Memory that is counted against the limit of the process. `is_over_limit` says that the limit refused it and not the system.
static bool t2_get_memory(T2Region *region, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, reserved = __atomic_load_n(&js_jit_reserved_bytes, __ATOMIC_RELAXED);
    do {
        size_t limit = __atomic_load_n(&js_jit_reserved_limit, __ATOMIC_RELAXED);
        region->is_over_limit = reserved > limit || size > limit - reserved;
        if (region->is_over_limit)
            return false;
    } while (!__atomic_compare_exchange_n(&js_jit_reserved_bytes, &reserved, reserved + size, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    if (t2_memory_get(&region->memory, home, code_size, data_size))
        return true;
    __atomic_fetch_sub(&js_jit_reserved_bytes, size, __ATOMIC_RELAXED);
    return false;
}

static void t2_return_memory(T2Region *region)
{
    size_t size = region->memory.code_size + region->memory.data_size;
    const uint8_t *code = region->memory.code;
    t2_memory_give_back(&region->memory);
    t2_gave_back_at(code);
    __atomic_fetch_sub(&js_jit_reserved_bytes, size, __ATOMIC_RELAXED);
}

/// With `room` SIZE_MAX the large region, if nobody in the process has it and if it can lie where every function is within reach, or else one of
/// the usual size. With another `room` one for that much code.
static bool t2_take_memory(T2Region *region, uintptr_t home, size_t room)
{
    if (room != SIZE_MAX) {
        size_t code_size = room < T2_LEAST_CODE_SIZE ? T2_LEAST_CODE_SIZE : room > T2_MOST_CODE_SIZE ? T2_MOST_CODE_SIZE : room;
        code_size = (code_size + T2_SIZE_STEP - 1) & ~(T2_SIZE_STEP - 1);
        size_t data_size = (code_size / 3 + T2_SIZE_STEP - 1) & ~(T2_SIZE_STEP - 1);
        return t2_get_memory(region, home, code_size, data_size);
    }
#ifdef T2_LARGE_CODE_SIZE
    if (!__atomic_exchange_n(&t2_large_is_taken, true, __ATOMIC_ACQ_REL)) {
        if (t2_get_memory(region, home, T2_LARGE_CODE_SIZE, T2_LARGE_DATA_SIZE)) {
            region->is_large = t2_reaches_all(&region->memory);
            if (region->is_large)
                return true;
            t2_return_memory(region);
        }
        __atomic_store_n(&t2_large_is_taken, false, __ATOMIC_RELEASE);
    }
#endif
    return t2_get_memory(region, home, T2_CODE_SIZE, T2_DATA_SIZE);
}

static void t2_give_memory(T2Region *region)
{
    t2_return_memory(region);
    if (region->is_large)
        __atomic_store_n(&t2_large_is_taken, false, __ATOMIC_RELEASE);
    *region = (T2Region){ 0 };
}

/// Memory close to `home`. Where functions are out of reach of it, the code begins with a way to each of them.
static bool t2_reserve_near(T2Region *region, uintptr_t home, size_t room)
{
    T2Region made = { 0 };
    size_t size = T2_WAY_COUNT * T2_WAY_SIZE;

    if (!t2_take_memory(&made, home, room)) {
        region->is_over_limit = made.is_over_limit;
        return false;
    }
    made.has_ways = !t2_reaches_all(&made.memory);
    if (made.has_ways) {
        uint8_t ways[T2_WAY_COUNT * T2_WAY_SIZE] = { 0 };
        for (size_t i = 0; i < T2_WAY_COUNT; i++)
            t2_put_way(ways + i * T2_WAY_SIZE, t2_function(i));
        if (!t2_memory_put(&made.memory, made.memory.code, ways, size)) {
            t2_give_memory(&made);
            return false;
        }
        made.code_used = size;
    }
    memcpy(made.memory.data, t2_stencil_constants, sizeof(t2_stencil_constants));
    made.data_used = (sizeof(t2_stencil_constants) + 15) & ~(size_t)15;
    *region = made;
    return true;
}

/// The region of the runtime, which is made at its first use. Without one everything stays with the interpreter.
static T2Region *t2_reserve(JSRuntime *rt)
{
    if (rt->t2_region || rt->t2_native_off || !rt->t2_code_size)
        return rt->t2_region;
    T2Region *region = js_mallocz_rt(rt, sizeof(T2Region));
    if (!region)
        return NULL;
    if (t2_reserve_near(region, (uintptr_t)t2_reserve, rt->t2_code_size))
        return rt->t2_region = region;
    rt->t2_native_off = !region->is_over_limit;
    js_free_rt(rt, region);
    return NULL;
}

/// The region goes, with whatever is still in it: the runtime ends, or its last function has died.
static void t2_close(JSRuntime *rt)
{
    if (!rt->t2_region)
        return;
    t2_give_memory(rt->t2_region);
    js_free_rt(rt, rt->t2_region);
    rt->t2_region = NULL;
}

static T2Block *t2_block_behind(const T2Region *region, T2Block *block) { return block == region->last ? NULL : (T2Block *)((char *)block + block->data_size); }
static T2Block *t2_block_before(T2Block *block) { return block->before ? (T2Block *)((char *)block - block->before) : NULL; }

static void t2_list_block(T2Region *region, T2Block *block)
{
    block->is_free = true;
    block->previous = NULL;
    block->next = region->free;
    if (region->free)
        region->free->previous = block;
    region->free = block;
}

static void t2_unlist_block(T2Region *region, T2Block *block)
{
    block->is_free = false;
    if (block->previous)
        block->previous->next = block->next;
    else
        region->free = block->next;
    if (block->next)
        block->next->previous = block->previous;
}

/// Memory for a function: that of a dead one if one is large enough, whose rest stays free, or else some that has not been used.
static T2Block *t2_take_block(JSRuntime *rt, size_t code_size, size_t data_size)
{
    enum { SMALLEST_CODE = 64 };
    T2Region *region = t2_reserve(rt);
    T2Block *block;

    if (!region)
        return NULL;
    code_size = (code_size + 15) & ~(size_t)15;
    data_size = (sizeof(T2Block) + data_size + 15) & ~(size_t)15;
    for (block = region->free; block; block = block->next)
        if (block->code_size >= code_size && block->data_size >= data_size)
            break;
    if (!block) {
        if (region->code_used + code_size > region->memory.code_size || region->data_used + data_size > region->memory.data_size)
            return NULL;
        block = (T2Block *)(region->memory.data + region->data_used);
        *block = (T2Block){ .code = region->code_used, .code_size = code_size, .data_size = data_size, .before = region->last ? region->last->data_size : 0 };
        region->last = block;
        region->code_used += code_size;
        region->data_used += data_size;
        return block;
    }
    t2_unlist_block(region, block);
    if (block->code_size - code_size >= SMALLEST_CODE && block->data_size - data_size >= sizeof(T2Block)) {
        T2Block *rest = (T2Block *)((char *)block + data_size);
        *rest = (T2Block){ .code = block->code + code_size, .code_size = block->code_size - code_size, .data_size = block->data_size - data_size, .before = data_size };
        t2_block_behind(region, rest)->before = rest->data_size;
        block->code_size = code_size;
        block->data_size = data_size;
        t2_list_block(region, rest);
    }
    return block;
}

/// Free neighbours become one, and what is free at the end counts as never used.
static void t2_give_block(T2Region *region, T2Block *block)
{
    T2Block *behind = t2_block_behind(region, block), *before = t2_block_before(block);

#ifndef NDEBUG
    enum { TRAP = 0xcc, AT_ONCE = 4096 };
    static const uint8_t traps[AT_ONCE] = { [0 ... AT_ONCE - 1] = TRAP };
    uint8_t *code = region->memory.code + block->code;
    for (size_t done = 0; done < block->code_size; done += AT_ONCE)
        if (!t2_memory_put(&region->memory, code + done, traps, block->code_size - done < AT_ONCE ? block->code_size - done : AT_ONCE))
            break;
    memset(block + 1, TRAP, block->data_size - sizeof(T2Block));
#endif
    if (behind && behind->is_free) {
        t2_unlist_block(region, behind);
        block->code_size += behind->code_size;
        block->data_size += behind->data_size;
        behind = t2_block_behind(region, block);
    }
    if (before && before->is_free) {
        t2_unlist_block(region, before);
        before->code_size += block->code_size;
        before->data_size += block->data_size;
        block = before;
    }
    if (behind) {
        behind->before = block->data_size;
        t2_list_block(region, block);
    } else {
        region->code_used = block->code;
        region->data_used = (uint8_t *)block - region->memory.data;
        region->last = t2_block_before(block);
    }
}

/// The memory of a function that has died is used again. With the last function the region goes, at the latest when the runtime of a worker ends.
static void t2_native_freed(JSRuntime *rt, T2Block *block)
{
    T2Region *region = rt->t2_region;

    if (--region->live != 0) {
        if (block)
            t2_give_block(region, block);
        return;
    }
    t2_close(rt);
}

/// A function has found no room, or no memory to be put together in: then it has a block that it gives back. It stays with the interpreter, the
/// others do not. Only a system that does not give the memory or its rights ends all translating.
static void t2_native_refused(JSRuntime *rt, T2Block *block)
{
    T2Region *region = rt->t2_region;

    if (!region)
        return;
    if (!block && !region->has_refused) {
        region->has_refused = true;
        if (unlikely(t2_log)) {
            fprintf(t2_log, "no room\t%zu\t%zu\n", region->code_used, region->data_used);
            fflush(t2_log);
        }
    }
    region->live++;
    t2_native_freed(rt, block);
}

/// Whether this runtime can translate, without keeping memory for it: what stops t2_translate() first, then, without a region, asked for as a
/// translation would ask, with the size of the runtime and against the limit of the process.
static bool t2_native_works(const JSRuntime *rt)
{
    T2Region region = { 0 };

    if (rt->t2_native_off || !rt->t2_code_size)
        return false;
    if (rt->t2_region)
        return true;
    if (!t2_take_memory(&region, (uintptr_t)t2_native_works, rt->t2_code_size))
        return false;
    t2_give_memory(&region);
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

/// Writes the code of one operation into `made`, which will run at `start`: `at` says where it and all those behind and before it begin.
static void t2_fill(const T2Region *region, uint8_t *made, const uint8_t *start, const uint32_t *at, const T2Stencil *stencil, const uint64_t *word, uint64_t place)
{
    uint8_t *to = made + at[0];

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
        t2_put_hole(to + hole->at, (uintptr_t)(start + at[0] + hole->at), hole->kind, value + (int64_t)hole->addend);
    }
}

/// How many places of 8 bytes an operation needs beside the code.
static int t2_places_of(const uint64_t *word)
{
    switch (word[0]) {
    case T2O_constant: return 2;
    case T2O_note_call: return sizeof(T2Met) / sizeof(uint64_t);
    default: return word[3] && !t2_takes_cache(word[0]);
    }
}

/// Memory for the code of `words`, for the caches, and behind them for what the operations point to.
static T2Block *t2_block_for(const T2Builder *t, const uint64_t *words)
{
    size_t size = 0, places = 0;
    for (uint32_t i = 0; i < t->word_count; i += T2_WORDS) {
        size += t2_stencil_of(words + i)->size;
        places += t2_places_of(words + i);
    }
    return t2_take_block(t->ctx->rt, size, ((sizeof(T2IC) * t->ic_count + 15) & ~(size_t)15) + places * sizeof(uint64_t));
}
static T2IC *t2_caches_of(T2Block *block) { return (T2IC *)(block + 1); }

/// `words` still have the numbers of the operations, and in jumps the distance in words. The caches are in the block already.
/// t2_fill() gets a copy of the region: for all the compiler knows a write into the code could change the region behind a pointer, and it would
/// read it again for every hole.
static bool t2_assemble(T2Builder *t, T2Code *code, const uint64_t *words, T2Block *block)
{
    T2Region *region = t->ctx->rt->t2_region;
    uint32_t count = t->word_count / T2_WORDS, size = 0, places = 0;
    uint32_t *at = js_malloc_rt(t->ctx->rt, sizeof(uint32_t) * (count + 1) + block->code_size);
    uint64_t *place = (uint64_t *)((char *)t2_caches_of(block) + ((sizeof(T2IC) * t->ic_count + 15) & ~(size_t)15));
    uint8_t *start = region->memory.code + block->code;

    if (!at)
        return false;
    uint8_t *made = (uint8_t *)(at + count + 1);
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t *word = words + i * T2_WORDS;
        at[i] = size;
        size += t2_stencil_of(word)->size;
        places += t2_places_of(word);
    }
    at[count] = size;
    code->mets = (T2Met *)place;
    code->met_count = t->met_count;
    code->notes = (uint32_t *)(code->mets + t->met_count);
    code->note_count = t->note_count;
    uint32_t noted = sizeof(T2Met) / sizeof(uint64_t) * t->met_count + t->note_count;
    memset(place, 0, noted * sizeof(uint64_t));
    code->places = place += noted;
    code->place_count = places - noted;
    const T2Region filled = *region;
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t *word = words + i * T2_WORDS;
        uint64_t where = 0;
        if (t2_takes_cache(word[0])) {
            where = word[3];
        } else if (word[0] == T2O_constant) {
            *(JSValue *)place = *(JSValue *)(uintptr_t)word[3];
            where = (uintptr_t)place;
            place += 2;
        } else if (word[0] == T2O_note) {
            where = (uintptr_t)&code->notes[word[3] - 1];
        } else if (word[0] == T2O_note_call) {
            where = (uintptr_t)&code->mets[word[3] - 1];
        } else if (word[3]) {
            *place = word[3];
            where = (uintptr_t)place++;
        }
        t2_fill(&filled, made, start, at + i, t2_stencil_of(word), word, where);
    }
    if (!t2_memory_put(&region->memory, start, made, size)) {
        t->ctx->rt->t2_native_off = true;
        js_free_rt(t->ctx->rt, at);
        return false;
    }
    region->live++;
    code->block = block;
    code->start = code->base = (const char *)start;
    code->native_size = size;
    for (uint32_t i = 0; i < code->entry_count; i++)
        code->entries[i].at = at[code->entries[i].at / (8 * T2_WORDS)];
    js_free_rt(t->ctx->rt, at);
    return true;
}
