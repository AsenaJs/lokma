/// The bytes of a linear memory. **A memory stays in place as long as that costs nobody else anything, and where it cannot, it moves.** Growing
/// never fails where it would have succeeded without reservations.
///
/// Where the bytes are is their kind. `WASM_IN_BLOCK` comes from the allocator of the runtime and moves with `realloc`. `WASM_IN_RESERVATION` lies at the
/// start of a reservation of addresses that nothing may read: growing makes more of it usable and moves nothing, the usable bytes count towards the
/// limit of the runtime, and huge pages are turned off where they would appear. `WASM_IN_MAPPING` is a memory that has used up its reservation, on a
/// system with `mremap`: pages of its own that move without being copied.
///
/// A memory that can grow begins with a reservation of WASM_FIRST_ROOM, or twice its size if that is more, never past its maximum. It gets none, and
/// is a block, where that would take something from others: if the host allows the runtime none or its share is used up, if all runtimes together
/// have reached the bound of the process, if the system limits addresses or data (`ulimit -v`, `-d`), or if it refuses. Freed reservations of
/// memories that stayed small wait for the next memory of the process: a few, cleared before they wait, still counted in the bound of the process.
///
/// Bytes that native code holds on to (a pinned buffer) do not go when their memory moves: they are kept in a list of the memory until the last
/// buffer lets go of them.
#ifndef _WIN32
#include <sys/mman.h>
#include <sys/resource.h>
#endif

#define WASM_FIRST_ROOM ((size_t)1 << 28)
#define WASM_PROCESS_BYTES ((uint64_t)1 << 38)
#define WASM_PROCESS_RESERVATIONS 4096
#define WASM_RUNTIME_BYTES ((uint64_t)1 << 31)
#define WASM_RUNTIME_RESERVATIONS 64
#define WASM_HUGE_PAGE ((size_t)1 << 21)
#define WASM_SPARES 8
#define WASM_SPARE_BYTES ((size_t)2 * WASM_PAGE)

/// Bytes that a memory has moved away from while `refs` buffers still use them.
struct WasmLeft {
    struct WasmLeft *next;
    uint8_t *data;
    size_t room, size;
    uint32_t refs;
    uint8_t kind;
};

/// The head of a reservation that waits for a memory. All its other usable bytes are zero.
typedef struct WasmSpare {
    size_t room, usable;
} WasmSpare;

static _Atomic(WasmSpare *) wasm_spares[WASM_SPARES];
/// The addresses and the number of the reservations of all runtimes, those that wait included.
static _Atomic uint64_t wasm_reserved_of_all;
static _Atomic uint32_t wasm_reservations_of_all;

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

/// Whether the system limits what a reservation or its pages would take from the rest of the process.
static bool wasm_system_is_limited(void)
{
#ifndef _WIN32
    struct rlimit limit;

    if (!getrlimit(RLIMIT_AS, &limit) && limit.rlim_cur != RLIM_INFINITY)
        return true;
    if (!getrlimit(RLIMIT_DATA, &limit) && limit.rlim_cur != RLIM_INFINITY)
        return true;
#endif
    return false;
}

static void wasm_return_to_process(size_t room)
{
    atomic_fetch_sub(&wasm_reserved_of_all, room);
    atomic_fetch_sub(&wasm_reservations_of_all, 1);
}

/// Counts a reservation before it is mapped, false if the process has no room for it.
static bool wasm_claim_of_process(size_t room)
{
    uint64_t bytes = atomic_fetch_add(&wasm_reserved_of_all, room);
    uint32_t count = atomic_fetch_add(&wasm_reservations_of_all, 1);

    if (bytes + room <= WASM_PROCESS_BYTES && count < WASM_PROCESS_RESERVATIONS)
        return true;
    wasm_return_to_process(room);
    return false;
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
        if (!atomic_compare_exchange_strong(&wasm_spares[i], &none, spare)) {
            wasm_return_to_process(spare->room);
            wasm_free_addresses((uint8_t *)spare, spare->room);
        }
    }
    return NULL;
}

/// Frees a reservation whose first `size` bytes were used, or lets it wait.
static void wasm_give_back_addresses(uint8_t *at, size_t size, size_t room)
{
    if (size && size <= WASM_SPARE_BYTES) {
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
    wasm_return_to_process(room);
    wasm_free_addresses(at, room);
}

/// A reservation for a memory that begins with `size` bytes and may have `most`, or NULL if it shall be a block. `room` says how many addresses it
/// has, the first `usable` of them need not be asked for.
static uint8_t *wasm_reserve(JSRuntime *rt, size_t size, size_t most, size_t *room, size_t *usable)
{
    WasmState *state = wasm_state(rt);
    size_t want = size > WASM_FIRST_ROOM / 2 ? size * 2 : WASM_FIRST_ROOM;
    uint8_t *at;

    if (want > most)
        want = most;
    if (!state || state->reservations >= WASM_RUNTIME_RESERVATIONS || state->reserved + want > state->reservation_limit)
        return NULL;
    at = wasm_take_spare(want, usable);
    if (!at) {
        if (wasm_system_is_limited() || !wasm_claim_of_process(want))
            return NULL;
        at = wasm_reserve_addresses(want);
        if (!at) {
            wasm_return_to_process(want);
            return NULL;
        }
        *usable = 0;
    }
    state->reserved += want;
    state->reservations++;
    *room = want;
    return at;
}

/// The runtime no longer holds a reservation of `room` bytes.
static void wasm_leave_share(JSRuntime *rt, size_t room)
{
    rt->wasm->reserved -= room;
    rt->wasm->reservations--;
}

static bool wasm_count_bytes(JSRuntime *rt, size_t more)
{
    JSMallocState *s = &rt->malloc_state;

    if (s->malloc_size + more > s->malloc_limit - 1)
        return false;
    s->malloc_size += more;
    return true;
}

/// Frees the mapping of bytes that are not a block and no longer counted.
static void wasm_unmap(JSRuntime *rt, uint8_t *data, size_t room, size_t size, uint8_t kind)
{
    if (kind == WASM_IN_RESERVATION) {
        wasm_leave_share(rt, room);
        wasm_give_back_addresses(data, size, room);
    } else {
        wasm_free_addresses(data, room);
    }
}

/// Frees the bytes of a memory, of any kind.
static void wasm_free_bytes(JSRuntime *rt, uint8_t *data, size_t room, size_t size, uint8_t kind)
{
    if (kind == WASM_IN_BLOCK) {
        js_free_rt(rt, data);
        return;
    }
    rt->malloc_state.malloc_size -= size;
    wasm_unmap(rt, data, room, size, kind);
}

/// A buffer lets go of bytes that its memory has moved away from.
static void wasm_free_left(JSRuntime *rt, WasmMemory *memory, const uint8_t *data)
{
    for (struct WasmLeft **at = &memory->left; *at; at = &(*at)->next) {
        struct WasmLeft *left = *at;

        if (left->data == data) {
            if (--left->refs == 0) {
                *at = left->next;
                wasm_free_bytes(rt, left->data, left->room, left->size, left->kind);
                js_free_rt(rt, left);
            }
            return;
        }
    }
}

/// Makes the bytes of a reservation up to `size` usable, the first `usable` of which are already.
static bool wasm_take_pages(JSRuntime *rt, uint8_t *data, size_t room, size_t usable, size_t from, size_t size)
{
    if (!wasm_count_bytes(rt, size - from))
        return false;
    if (size > usable && !wasm_use_addresses(data + from, size - from)) {
        rt->malloc_state.malloc_size -= size - from;
        return false;
    }
#ifdef MADV_NOHUGEPAGE
    if (from <= WASM_HUGE_PAGE && size > WASM_HUGE_PAGE)
        madvise(data, room, MADV_NOHUGEPAGE);
#endif
    return true;
}

/// The first bytes of a memory, which may have `most` of them.
static bool wasm_first_bytes(JSRuntime *rt, WasmMemory *memory, size_t size, size_t most)
{
    size_t room = 0, usable;
    uint8_t *data = size < most ? wasm_reserve(rt, size, most, &room, &usable) : NULL;

    if (data && !wasm_take_pages(rt, data, room, usable, 0, size)) {
        wasm_unmap(rt, data, room, 0, WASM_IN_RESERVATION);
        data = NULL;
    }
    memory->kind = data ? WASM_IN_RESERVATION : WASM_IN_BLOCK;
    if (!data) {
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

/// Moves a memory that is not a block, and that no native code holds on to, without copying its pages. False where the system cannot.
static bool wasm_remap(JSRuntime *rt, WasmMemory *memory, size_t size)
{
#ifdef MREMAP_MAYMOVE
    size_t held = memory->size;
    void *moved;

    if (!wasm_count_bytes(rt, size - held))
        return false;
    moved = mremap(memory->data, held, size, MREMAP_MAYMOVE);
    if (moved == MAP_FAILED) {
        rt->malloc_state.malloc_size -= size - held;
        return false;
    }
    if (memory->kind == WASM_IN_RESERVATION) {
        if (memory->room > held)
            wasm_free_addresses(memory->data + held, memory->room - held);
        wasm_leave_share(rt, memory->room);
        wasm_return_to_process(memory->room);
    }
#ifdef MADV_NOHUGEPAGE
    if (size > WASM_HUGE_PAGE)
        madvise(moved, size, MADV_NOHUGEPAGE);
#endif
    memory->kind = WASM_IN_MAPPING;
    memory->data = moved;
    memory->room = size;
    return true;
#else
    return false;
#endif
}

/// The room of a block that has to move: a quarter more than asked for once a large memory has grown before, because it will again.
static size_t wasm_room_of_block(const WasmMemory *memory, size_t size, size_t most)
{
    if (!memory->has_grown || size < 1 << 20)
        return size;
    return min_int64(size + size / 4 / WASM_PAGE * WASM_PAGE, most);
}

/// Copies a memory into a new block. `holders` buffers go on using the bytes that it has now.
static bool wasm_copy_to_block(JSRuntime *rt, WasmMemory *memory, size_t size, size_t most, uint32_t holders)
{
    struct WasmLeft *left = NULL;
    size_t room = wasm_room_of_block(memory, size, most), freed = 0;
    uint8_t *data;

    if (holders) {
        left = js_malloc_rt(rt, sizeof(*left));
        if (!left)
            return false;
    } else if (memory->kind != WASM_IN_BLOCK) {
        freed = memory->size;
        rt->malloc_state.malloc_size -= freed;
    }
    data = js_calloc_rt(rt, 1, room);
    if (!data && room > size)
        data = js_calloc_rt(rt, 1, room = size);
    if (!data) {
        rt->malloc_state.malloc_size += freed;
        js_free_rt(rt, left);
        return false;
    }
    memcpy(data, memory->data, memory->size);
    if (left) {
        *left = (struct WasmLeft){ .next = memory->left, .data = memory->data, .room = memory->room, .size = memory->size, .refs = holders,
                                   .kind = memory->kind };
        memory->left = left;
        memory->owners -= holders;
    } else if (memory->kind == WASM_IN_BLOCK) {
        js_free_rt(rt, memory->data);
    } else {
        wasm_unmap(rt, memory->data, memory->room, memory->size, memory->kind);
    }
    memory->kind = WASM_IN_BLOCK;
    memory->data = data;
    memory->room = room;
    return true;
}

/// Gives a memory `size` bytes, which are no fewer than it has, where `most` is all that it may ever have. `holders` buffers that will not follow a
/// move use its bytes. A block leaves such bytes to them also if it does not grow.
static bool wasm_make_room(JSRuntime *rt, WasmMemory *memory, size_t size, size_t most, uint32_t holders)
{
    size_t room;
    uint8_t *data;

    if (!memory->room)
        return size == memory->size || wasm_first_bytes(rt, memory, size, most);
    if (memory->kind == WASM_IN_RESERVATION) {
        if (size == memory->size || (size <= memory->room && wasm_take_pages(rt, memory->data, memory->room, 0, memory->size, size)))
            return true;
    } else if (memory->kind == WASM_IN_MAPPING) {
        if (size == memory->size)
            return true;
    } else if (!holders) {
        if (size > memory->room) {
            room = wasm_room_of_block(memory, size, most);
            data = js_realloc_rt(rt, memory->data, room);
            if (!data && room > size)
                data = js_realloc_rt(rt, memory->data, room = size);
            if (!data)
                return false;
            memory->data = data;
            memory->room = room;
        }
        memset(memory->data + memory->size, 0, size - memory->size);
        return true;
    }
    if (memory->kind != WASM_IN_BLOCK && !holders && wasm_remap(rt, memory, size))
        return true;
    return wasm_copy_to_block(rt, memory, size, most, holders);
}
