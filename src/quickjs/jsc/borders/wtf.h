/// Border 0 of lokma-jit: the common C interface for the port of WebKit WTF. Names of types and fields in all borders are those of JavaScriptCore; a method
/// `Class::method` is the function `Class_method` with the object first, a member `m_name` is the field `name`. VM is the JSRuntime of quickjs-ng, JSGlobalObject its JSContext.
///
/// Memory. As in JavaScriptCore (fastMalloc), a compiler that the system refuses memory ends the process, and no part of a compiler asks for NULL. Nothing jumps out of a plan: it
/// holds locks, registered dependencies and memory for code. A plan ends early only where JavaScriptCore's ends: cancelled at a Safepoint, or its generator found no executable memory.
/// What a plan allocates is not counted for the limit of a runtime. An Arena is only the owner that gives back at the end
/// whatever was not given back before.
#ifndef LOKMA_WTF_H
#define LOKMA_WTF_H
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct JSRuntime VM;
typedef struct JSContext JSGlobalObject;

/// WTF::TriState.
typedef enum TriState { TriState_False, TriState_True, TriState_Indeterminate } TriState;

typedef struct ArenaBlock ArenaBlock;
/// `bytes`: what it holds from the system now.
typedef struct Arena {
    ArenaBlock *blocks, *ownBlocks, *current;
    char *next, *end;
    size_t bytes;
    /// Each allocation is a block of its own size: for something that lives long and is mostly a few words.
    bool isSmall;
} Arena;
void Arena_begin(Arena *arena);
/// Zeroed, a multiple of 16, never NULL.
void *Arena_allocate(Arena *arena, size_t size);
/// Makes the latest allocation longer where it lies; what it gains is zero. It never makes one shorter. False if `data` is not the latest or there is no
/// room, and always under AddressSanitizer, so that every growth moves and an address that was kept is found.
bool Arena_extend(Arena *arena, void *data, size_t oldSize, size_t newSize);
/// fastFree() for an allocation of `size` bytes that nobody uses any more: a large one, which has a block of its own, goes back to the system at once, a small one stays until the end.
/// AddressSanitizer reports every later use of either.
void Arena_giveBack(Arena *arena, void *data, size_t size);
void Arena_end(Arena *arena);

/// Vector<T> on an Arena. As in JavaScriptCore a growth gives the old buffer back: an address of an element, or a copy of the struct, is a fault after the next append, reserve or
/// resize. Where an address is kept, take a SegmentedVector.
#define Vector(...) struct { __VA_ARGS__ *data; uint32_t size, capacity; }
/// expandCapacity(): room for `wanted` at least, else 16, else a quarter more.
void *Vector_grow(Arena *arena, void *data, uint32_t *capacity, uint32_t wanted, size_t item);
/// reserveCapacity(): room for exactly `wanted`, if there is less.
void *Vector_reserveBuffer(Arena *arena, void *data, uint32_t *capacity, uint32_t wanted, size_t item);
#define Vector_reserve(arena, v, wanted) ((v)->data = Vector_reserveBuffer((arena), (v)->data, &(v)->capacity, (wanted), sizeof *(v)->data))
/// The value is evaluated first, so that it may read the vector.
#define Vector_append(arena, v, ...) ({ __typeof__(*(v)->data) Vector_value_ = __VA_ARGS__; \
    if ((v)->size == UINT32_MAX) crashBecauseMemoryIsExhausted("a vector of a compile is too large"); \
    if ((v)->size == (v)->capacity) (v)->data = Vector_grow((arena), (v)->data, &(v)->capacity, (v)->size + 1, sizeof *(v)->data); \
    (v)->data[(v)->size++] = Vector_value_; })
#define Vector_last(v) ((v)->data[(v)->size - 1])
#define Vector_removeLast(v) ((void)--(v)->size)
#define Vector_takeLast(v) ((v)->data[--(v)->size])
#define Vector_shrink(v, newSize) ((void)((v)->size = (newSize)))
/// resize(): new elements are zeroed.
#define Vector_resize(arena, v, newSize) do { uint32_t Vector_size_ = (newSize); \
    if (Vector_size_ > (v)->capacity) (v)->data = Vector_grow((arena), (v)->data, &(v)->capacity, Vector_size_, sizeof *(v)->data); \
    if (Vector_size_ > (v)->size) memset((v)->data + (v)->size, 0, (size_t)(Vector_size_ - (v)->size) * sizeof *(v)->data); \
    (v)->size = Vector_size_; } while (0)
#define Vector_for(v, i) for (uint32_t i = 0; i < (v)->size; i++)

/// SegmentedVector<T, SegmentSize>: an element never moves. `SegmentedVector(RegisterID, 32) calleeLocals;`
#define SegmentedVector(type, segmentSize) struct { type (**segments)[segmentSize]; uint32_t size, segmentCount, segmentCapacity; }
void *SegmentedVector_expand(Arena *arena, void *segments, uint32_t *segmentCount, uint32_t *segmentCapacity, uint32_t wanted, size_t segmentBytes);
#define SegmentedVector_segmentSize(v) ((uint32_t)(sizeof *(v)->segments[0] / sizeof (*(v)->segments[0])[0]))
/// The address of element `i`.
#define SegmentedVector_at(v, i) ({ uint32_t SegmentedVector_index_ = (i); &(*(v)->segments[SegmentedVector_index_ / SegmentedVector_segmentSize(v)])[SegmentedVector_index_ % SegmentedVector_segmentSize(v)]; })
#define SegmentedVector_last(v) SegmentedVector_at((v), (v)->size - 1)
#define SegmentedVector_segmentsFor(v, elements) ((uint32_t)(((uint64_t)(elements) + SegmentedVector_segmentSize(v) - 1) / SegmentedVector_segmentSize(v)))
#define SegmentedVector_reserveSegments(arena, v, elements) ((v)->segments = SegmentedVector_expand((arena), (v)->segments, &(v)->segmentCount, &(v)->segmentCapacity, \
    SegmentedVector_segmentsFor((v), (elements)), sizeof *(v)->segments[0]))
/// The address of the new element.
#define SegmentedVector_append(arena, v, ...) ({ __typeof__((*(v)->segments[0])[0]) SegmentedVector_value_ = __VA_ARGS__; \
    if ((v)->size == UINT32_MAX) crashBecauseMemoryIsExhausted("a vector of a compile is too large"); \
    SegmentedVector_reserveSegments((arena), (v), (v)->size + 1); \
    __typeof__(&(*(v)->segments[0])[0]) SegmentedVector_place_ = SegmentedVector_at((v), (v)->size); \
    *SegmentedVector_place_ = SegmentedVector_value_; (v)->size++; SegmentedVector_place_; })
#define SegmentedVector_removeLast(v) ((void)--(v)->size)
/// grow(): new elements are zeroed, also where removed ones lay.
#define SegmentedVector_grow(arena, v, newSize) do { uint32_t SegmentedVector_size_ = (newSize); \
    SegmentedVector_reserveSegments((arena), (v), SegmentedVector_size_); \
    while ((v)->size < SegmentedVector_size_) { memset(SegmentedVector_at((v), (v)->size), 0, sizeof (*(v)->segments[0])[0]); (v)->size++; } } while (0)

/// BitVector on an Arena. A growth gives the old words back: a copy of the struct, or an address of a word, is a fault after the next ensure, set or merge into it.
typedef struct BitVector { uint64_t *words; uint32_t bits; } BitVector;
void BitVector_ensure(Arena *arena, BitVector *b, uint32_t bits);
static inline bool BitVector_get(const BitVector *b, uint32_t i) { return i < b->bits && b->words[i / 64] >> i % 64 & 1; }
bool BitVector_set(Arena *arena, BitVector *b, uint32_t i);
bool BitVector_clear(BitVector *b, uint32_t i);
bool BitVector_merge(Arena *arena, BitVector *into, const BitVector *from);
void BitVector_filter(BitVector *into, const BitVector *by);
void BitVector_exclude(BitVector *from, const BitVector *what);
uint32_t BitVector_find(const BitVector *b, uint32_t from, bool value);

/// HashMap from 64 bits to 64 bits, in the order of insertion when it is walked (`entries[0 .. size)`), so that two compiles of one function are the same. A pointer to a value,
/// or a copy of the struct, is good until the next add or remove: a growth gives the old table back. Zeroed, it is empty.
typedef struct HashMap { uint32_t *index; struct { uint64_t key, value; } *entries; uint32_t size, capacity; } HashMap;
uint64_t *HashMap_find(const HashMap *m, uint64_t key);
/// The value that is there, or the new one holding `value`. `is_new` may be NULL.
uint64_t *HashMap_add(Arena *arena, HashMap *m, uint64_t key, uint64_t value, bool *is_new);
/// Keeps the order of the others; costs the size of the map.
bool HashMap_remove(HashMap *m, uint64_t key);

/// HashSet of 64 bits: a HashMap whose values say nothing. The members are `entries[i].key`.
typedef HashMap HashSet;
static inline bool HashSet_add(Arena *arena, HashSet *s, uint64_t key) { bool is_new; HashMap_add(arena, s, key, 0, &is_new); return is_new; }
static inline bool HashSet_contains(const HashSet *s, uint64_t key) { return HashMap_find(s, key); }
static inline bool HashSet_remove(HashSet *s, uint64_t key) { return HashMap_remove(s, key); }

/// RELEASE_ASSERT_RESOURCE_AVAILABLE(MemoryExhaustion): the system has no memory for something that cannot fail. Says so on the error output and ends the process.
_Noreturn void crashBecauseMemoryIsExhausted(const char *what);

/// WTF::Lock: one byte, zeroed it is free. Who waits spins a little and then sleeps.
typedef struct Lock { _Atomic uint8_t byte; } Lock;
void Lock_lock(Lock *l);
bool Lock_tryLock(Lock *l);
void Lock_unlock(Lock *l);
/// Hands the lock to the one who waits longest.
void Lock_unlockFairly(Lock *l);
bool Lock_isHeld(const Lock *l);
/// WTF::Condition. A wait may end without a notify.
typedef struct Condition { _Atomic uint8_t hasWaiters; } Condition;
void Condition_wait(Condition *c, Lock *l);
/// False if the time ran out.
bool Condition_waitFor(Condition *c, Lock *l, double seconds);
void Condition_notifyOne(Condition *c);
void Condition_notifyAll(Condition *c);
static inline void storeStoreFence(void) { atomic_thread_fence(memory_order_release); }
static inline void loadLoadFence(void) { atomic_thread_fence(memory_order_acquire); }
static inline void storeLoadFence(void) { atomic_thread_fence(memory_order_seq_cst); }
/// opaque(): what depends on `x` for the processor without depending on it for the compiler (Dependency).
static inline uintptr_t opaque(uintptr_t x) { __asm__ volatile("" : "+r"(x)); return x; }
#endif
