/// The bytes of a linear memory. **A memory never moves**, so an address that native code holds stays good as long as the memory lives.
///
/// A small memory that cannot grow comes from `js_calloc_rt`. Every other one gets, at its first byte, a reservation of addresses for all that it may ever
/// have: nothing may be read there and it costs no memory. Growing makes more of it usable, which the system fills with zeros when they are touched.
/// The usable bytes count towards the limit of the runtime, the addresses do not. Nothing relies on the pages behind the memory, every access is
/// checked.
///
/// Huge pages are turned off where they would appear, so a memory costs the pages that were touched and no more. Freed reservations of memories that
/// stayed small wait for the next memory of the process, whichever runtime it is in: a few, cleared before they wait. The first write into new
/// addresses costs much more than clearing.
///
/// Under a limit of addresses (`ulimit -v`) the reservations of all runtimes keep to half of it, each to a quarter of what is left of that half, so
/// the rest of the process has room and later memories can still grow. Where that is less than a memory holds, it gets just what it holds: those
/// addresses it needs wherever its bytes are, and they may take the sum past the half.
///
/// A system may refuse a reservation (a limit of addresses, the number of mappings). Then the memory gets less, down to what it holds now, and
/// `memory.grow` answers -1 where the reservation ends.
#ifndef _WIN32
#include <sys/mman.h>
#include <sys/resource.h>
#endif

/// What all reservations of a runtime may hold before later ones get WASM_LATE_RESERVATION. A process has 128 TiB of addresses on x86-64.
#define WASM_MOST_RESERVED ((uint64_t)1 << 40)
#define WASM_LATE_RESERVATION ((uint64_t)1 << 28)
#define WASM_HUGE_PAGE ((size_t)1 << 21)
#define WASM_SPARES 8
#define WASM_SPARE_BYTES ((size_t)2 * WASM_PAGE)

/// The head of a reservation that waits for a memory. All its other usable bytes are zero.
typedef struct WasmSpare {
    size_t room, usable;
} WasmSpare;

static _Atomic(WasmSpare *) wasm_spares[WASM_SPARES];
/// What the reservations of all runtimes hold.
static _Atomic uint64_t wasm_reserved_of_all;

/// Addresses that nothing may read yet, or NULL.
static uint8_t *wasm_reserve_addresses(size_t size)
{
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
#else
    void *at = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);

    return at == MAP_FAILED ? NULL : at;
#endif
}

static bool wasm_use_addresses(uint8_t *at, size_t size)
{
#ifdef _WIN32
    return VirtualAlloc(at, size, MEM_COMMIT, PAGE_READWRITE);
#else
    return !mprotect(at, size, PROT_READ | PROT_WRITE);
#endif
}

static void wasm_free_addresses(uint8_t *at, size_t size)
{
#ifdef _WIN32
    VirtualFree(at, 0, MEM_RELEASE);
#else
    munmap(at, size);
#endif
}

/// The limit of addresses of the process, UINT64_MAX if the system sets none.
static uint64_t wasm_limit_of_addresses(void)
{
#ifndef _WIN32
    struct rlimit limit;

    if (!getrlimit(RLIMIT_AS, &limit) && limit.rlim_cur != RLIM_INFINITY)
        return limit.rlim_cur;
#endif
    return UINT64_MAX;
}

/// Counts addresses for a reservation before they are mapped, so that two runtimes never take the same ones, and says how many: `most`, under a limit
/// no more than a quarter of what is left of its half, and never less than `size`.
static size_t wasm_claim_addresses(size_t size, size_t most)
{
    uint64_t limit = wasm_limit_of_addresses(), held = atomic_load(&wasm_reserved_of_all), want;

    do {
        want = most;
        if (limit != UINT64_MAX) {
            uint64_t left = held < limit / 2 ? (limit / 2 - held) / 4 / WASM_PAGE * WASM_PAGE : 0;

            if (want > left)
                want = left;
        }
        if (want < size)
            want = size;
    } while (!atomic_compare_exchange_strong(&wasm_reserved_of_all, &held, held + want));
    return want;
}

/// A waiting reservation of `room` bytes, or NULL. The first `usable` bytes of it may be read and written.
static uint8_t *wasm_take_spare(size_t room, size_t *usable)
{
    for (int i = 0; i < WASM_SPARES; i++) {
        WasmSpare *spare = atomic_exchange(&wasm_spares[i], NULL), *none = NULL;

        if (!spare)
            continue;
        if (spare->room == room) {
            *usable = spare->usable;
            spare->room = spare->usable = 0;
            return (uint8_t *)spare;
        }
        if (!atomic_compare_exchange_strong(&wasm_spares[i], &none, spare))
            wasm_free_addresses((uint8_t *)spare, spare->room);
    }
    return NULL;
}

/// Frees a reservation whose first `size` bytes were used, or lets it wait.
static void wasm_give_back_addresses(uint8_t *at, size_t size, size_t room)
{
    if (size <= WASM_SPARE_BYTES && wasm_limit_of_addresses() == UINT64_MAX) {
        WasmSpare *spare = (WasmSpare *)at;

        memset(at, 0, size);
        spare->room = room;
        spare->usable = size;
        for (int i = 0; i < WASM_SPARES; i++) {
            WasmSpare *none = NULL;

            if (atomic_compare_exchange_strong(&wasm_spares[i], &none, spare))
                return;
        }
    }
    wasm_free_addresses(at, room);
}

/// Addresses for a memory that begins with `size` bytes and may have `most`. `room` says how many there are: all of them unless the system refuses.
/// The first `usable` of them need not be asked for. They are counted in `wasm_reserved_of_all`.
static uint8_t *wasm_reserve(const WasmState *state, size_t size, size_t most, size_t *room, size_t *usable)
{
    size_t want;

    if (state->reserved + most > WASM_MOST_RESERVED && most > WASM_LATE_RESERVATION)
        most = size > WASM_LATE_RESERVATION ? size : WASM_LATE_RESERVATION;
    want = wasm_claim_addresses(size, most);
    for (;;) {
        uint8_t *at = wasm_take_spare(want, usable);
        size_t less;

        if (!at) {
            *usable = 0;
            at = wasm_reserve_addresses(want);
        }
        if (at) {
            *room = want;
            return at;
        }
        if (want == size)
            break;
        less = want / 2 / WASM_PAGE * WASM_PAGE;
        if (less < size)
            less = size;
        atomic_fetch_sub(&wasm_reserved_of_all, want - less);
        want = less;
    }
    atomic_fetch_sub(&wasm_reserved_of_all, want);
    return NULL;
}

/// Gives a memory the bytes from `from` to `to` of its reservation, if the limit of the runtime and the system allow it. The first `usable` bytes
/// can be read and written already.
static bool wasm_take_pages(JSRuntime *rt, uint8_t *data, size_t room, size_t usable, size_t from, size_t to)
{
    JSMallocState *s = &rt->malloc_state;

    if (s->malloc_size + (to - from) > s->malloc_limit - 1 || (to > usable && !wasm_use_addresses(data + from, to - from)))
        return false;
    s->malloc_size += to - from;
#ifdef MADV_NOHUGEPAGE
    if (from <= WASM_HUGE_PAGE && to > WASM_HUGE_PAGE)
        madvise(data, room, MADV_NOHUGEPAGE);
#endif
    return true;
}

/// Gives the memory `size` bytes, which are more than it has, where `most` is all that it may ever have.
static bool wasm_make_room(JSRuntime *rt, WasmMemory *memory, size_t size, size_t most)
{
    WasmState *state;
    uint8_t *data;
    size_t room, usable;

    if (memory->room)
        return memory->is_reserved && size <= memory->room && wasm_take_pages(rt, memory->data, memory->room, 0, memory->size, size);
    state = size < most || size > WASM_HUGE_PAGE ? wasm_state(rt) : NULL;
    data = state ? wasm_reserve(state, size, most, &room, &usable) : NULL;
    if (data) {
        if (!wasm_take_pages(rt, data, room, usable, 0, size)) {
            wasm_free_addresses(data, room);
            atomic_fetch_sub(&wasm_reserved_of_all, room);
            return false;
        }
        state->reserved += room;
        memory->is_reserved = true;
    } else {
        data = js_calloc_rt(rt, 1, size);
        if (!data)
            return false;
        room = size;
    }
    memory->data = data;
    memory->room = room;
    memory->owners = 1;
    return true;
}

static void wasm_free_bytes(JSRuntime *rt, const WasmMemory *memory)
{
    if (!memory->is_reserved) {
        js_free_rt(rt, memory->data);
        return;
    }
    wasm_give_back_addresses(memory->data, memory->size, memory->room);
    rt->malloc_state.malloc_size -= memory->size;
    rt->wasm->reserved -= memory->room;
    atomic_fetch_sub(&wasm_reserved_of_all, memory->room);
}
