/// What the builder knows about each place of the frame while it goes through a listing: which value is there, in which register or constant, of which
/// kind, and who holds its count.

/// The kind of a value is its tag, or J2_ANYTHING if only the program knows.
enum { J2_ANYTHING = 100 };

/// Who holds the count of a value. Without need of one: J2_FREE. J2_OWNED: this place does. The others are borrowed: J2_HEAP from a property or a
/// captured variable, until something can change it. J2_LOCAL from the variable `lender`. J2_FOREVER from somebody who holds it as long as the function
/// runs: an argument, a constant, `this`. J2_LENT is what the first JIT calls lent: nobody will ever count it.
enum { J2_FREE, J2_OWNED, J2_HEAP, J2_LOCAL, J2_FOREVER, J2_LENT };

/// Where a value can be read again: nowhere, in its place of the frame, at `base` + `at`, which holds for J2_HERE only until something is written.
enum { J2_NO_HOME, J2_IN_FRAME, J2_IN_ARGS, J2_HERE };

/// What is known of a value is compared as a whole at the end of a turn (j2_is_as, j2_keeps_facts). So these two have no holes, and `none` stands where one would be.
#pragma clang diagnostic push
#pragma clang diagnostic error "-Wpadded"
typedef struct J2Val {
    int8_t tag;
    uint8_t own;
    uint8_t home;
    /// The place holds nothing that counts.
    bool is_gone;
    uint16_t lender;
    /// The number of the note plus one, for a guard that fails to add what it has found.
    uint16_t note;
    /// What lies there after an operation in C that nobody has looked into. If the stack gets lower it was taken.
    bool is_loose;
    /// Most likely the object of a walk through the names of an object. Only a hint: whoever lets go of it asks (j2_end_walk).
    bool is_walk;
    uint8_t none[2];
    /// The kinds that have been seen here, a bit for each, 0 if nobody knows.
    uint32_t seen;
    /// Not 0 if the value is in a register, or a constant. `kind` is only needed for J2_ANYTHING.
    B2V payload, kind;
    /// Another name of the same value, from before its kind was asked for, or 0. Like every name that stands here it has its value on each way that leads here.
    B2V root, root_kind;
    B2V base;
    int32_t at;
    /// Changes with each value that the place gets, so two values with the same number are the same.
    uint32_t stamp;
} J2Val;

/// A shape that an object surely has, or that it is an array, which it stays. A shape says where the names of the object itself lie. What a name leads to in a
/// prototype, or that it leads nowhere, is not in it and changes without it: this is only known of the one name `atom`, for which it was asked last.
typedef struct J2Fact {
    const JSShape *shape;
    B2V object;
    JSAtom atom;
    bool is_array;
    uint8_t none[7];
} J2Fact;
#pragma clang diagnostic pop
enum { J2_FACTS = 12, J2_MOST_PASSES = 14 };

/// The name that a walk through the names of an object has given last. An object with the layout `shape` has it as a value of its own that lies `at` bytes behind its first one.
/// 0 is no layout: then only C knows where the name leads. This holds as long as the walk in the place `record` goes on, which keeps the layout: behind it the address could be
/// that of another one. `stamp` is that of the place.
typedef struct J2Walk {
    B2V name, shape, at;
    int record;
    uint32_t stamp;
} J2Walk;

typedef struct J2State {
    struct J2State *next;
    uint32_t block;
    J2Walk walk;
    J2Fact facts[J2_FACTS];
    J2Val v[];
} J2State;

/// What earlier passes have learned about the start of a loop, for each place.
typedef struct J2Header {
    /// The value changes in the loop, so it needs a phi or its place in the frame.
    bool changes;
    /// ... and has not one kind, or not one that a register is worth.
    bool in_frame;
    /// It counts in some turn.
    bool owned;
    /// Its home does not hold for the whole loop.
    bool loses_home;
    /// It is read in the loop and should be there before.
    bool wants_loaded;
    /// A number with a fraction in some turn.
    bool is_fraction;
    /// The kind that it has on the way in does not hold.
    bool loses_kind;
    /// It is the same value at the end of some turn, but the register that it has on the way in was never filled on that way: a loop with two entrances.
    bool loses_names;
    /// ... and this is so of the other name (J2Val.root).
    bool loses_root;
    /// Another value lies in its home at the end of some turn.
    bool is_written;
    /// At the end of some turn nobody has looked into it.
    bool is_loose;
} J2Header;

typedef struct J2Loop {
    J2Header *places;
    /// A shape that is known on the way in is not known any more at the end of some turn, or that something is an array.
    bool loses_shapes, loses_arrays;
    uint32_t header;
    J2State *state;
} J2Loop;

/// How much one compile may cost the program, which waits for it. J2_MOST_MEMORY: bytes at once, for all that j2_grow_block() gives out. J2_MOST_WORK: the operations of the
/// listing times the places of its frame, once for each pass, because most steps look at every place. Whoever goes beyond one of them is refused for good and stays with the
/// first JIT. Of 21,000 compiles in 50 programs all but one needed less than 2.4 MB and less
/// work than 0.91 million, and took 5 ms at most.
#ifndef J2_MOST_MEMORY
#define J2_MOST_MEMORY ((size_t)8 << 20)
#endif
#ifndef J2_MOST_WORK
#define J2_MOST_WORK 1000000
#endif

#ifdef J2_ASKS
/// How many places the compiles of this thread have looked at only because the value of another one goes or gets its count. For tests: that must stay inside of J2_MOST_WORK too.
static _Thread_local uint64_t j2_looks;
#define J2_LOOKS_AT(count) ((void)(j2_looks += (uint64_t)(count)))
#else
#define J2_LOOKS_AT(count) ((void)0)
#endif

typedef struct J2 {
    B2 b;
    JSRuntime *rt;
    JSContext *ctx;
    /// The listing.
    JSFunctionBytecode *function;
    T2Builder *t;
    T2Code *code;
    J2Past *past;
    const uint8_t *round;
    int8_t *round_tags;
    uint32_t begins_at;
    /// For each operation of the listing: the edges that lead to it, the loop that begins there, how deep the stack is.
    J2State **edges;
    J2Loop **loops;
    uint16_t *levels;
    /// For the check at exceptions: how much of the stack there is up to the mark of the innermost handler, 0 without one.
    uint16_t *handlers;
    uint32_t *native_at;
    /// Where blocks of the listing begin, in the order in which they are gone through: each behind all ways that lead to it but for the ways back of loops.
    uint32_t *order;
    uint32_t order_count;
    uint8_t *is_leader;
    /// Which of them have had their turn in this pass.
    uint8_t *is_passed;
    /// Where the end of a `finally` goes on: the operation `ret`, one that it leads to, and the position in the bytecode that says so.
    uint32_t (*returns)[3];
    uint32_t return_count, return_size;
    uint32_t word_count;
    /// The operation that has its turn, and how deep the stack was behind the one before.
    uint32_t w;
    const uint64_t *word;
    int depth, args, first_stack, count;
    bool is_framed, again, is_reachable;
    int frame_at;
    J2State *now;
    J2Val *v;
    B2V argv;
    J2Place *places;
    uint32_t place_count, place_size;
    uint64_t (*steps)[T2_WORDS];
    uint32_t step_count, step_size;
    /// What j2_take() has given out. The first `lasting` blocks belong to the whole compile, the others to one pass.
    void **pool;
    uint32_t pool_count, pool_size, lasting;
    /// The bytes that the compile holds now, and whether it wanted more than it may have.
    size_t held;
    bool is_too_large;
    uint32_t stamp;
#ifdef J2_SHOWS
    bool shows;
    /// From the operation behind this one on everything leaves.
    uint32_t last;
#endif
} J2;

/// Memory for the compiler, for its back end too (B2.grow): as realloc(), and free() for a size of 0. While a block grows the old one is still there, so both count.
static void *j2_grow_block(void *opaque, void *block, size_t size)
{
    J2 *j = opaque;
    const size_t had = block ? js_malloc_usable_size_rt(j->rt, block) : 0;
    if (!size) {
        js_free_rt(j->rt, block);
        j->held -= had;
        return NULL;
    }
    if (j->held + size > J2_MOST_MEMORY) {
        j->is_too_large = true;
        return NULL;
    }
    void *made = js_realloc_rt(j->rt, block, size);
    if (made)
        j->held += js_malloc_usable_size_rt(j->rt, made) - had;
    return made;
}

/// A block of zeros, which goes at the end of the compile, or of the pass, if nobody gives it back before.
static void *j2_take(J2 *j, size_t size)
{
    void *block = NULL;
    if (b2_grow(&j->b, (void **)&j->pool, &j->pool_size, j->pool_count + 1, sizeof(void *)))
        block = j->pool[j->pool_count] = j2_grow_block(j, NULL, size);
    if (block)
        j->pool_count++;
    else
        j->b.failed = true;
    return block ? memset(block, 0, size) : NULL;
}

/// The block is not needed any more. Those that were taken last are asked first.
static void j2_give_back(J2 *j, void *block)
{
    for (uint32_t i = j->pool_count; block && i-- > j->lasting;)
        if (j->pool[i] == block) {
            j2_grow_block(j, block, 0);
            j->pool[i] = j->pool[--j->pool_count];
            return;
        }
}

static inline int j2_slot_at(const J2 *j, int slot) { return j->frame_at + (int)sizeof(JSStackFrame) + slot * (int)sizeof(JSValue); }
/// The place behind the last one is no place of the frame: it stands for `this`.
static inline int j2_this(const J2 *j) { return j->count - 1; }
static inline bool j2_is_captured(const J2 *j, int slot) { return slot < j->first_stack && slot < j->count - 1 && t2_is_captured(j->t, slot); }

static inline bool j2_is_ref(int tag) { return tag < 0; }
static inline bool j2_has_payload(int tag) { return tag != JS_TAG_NULL && tag != JS_TAG_UNDEFINED; }
static inline int j2_type_of(int tag) { return tag == JS_TAG_FLOAT64 ? B2_F64 : tag < 0 || tag == J2_ANYTHING ? B2_I64 : B2_I32; }
static inline bool j2_may_count(const J2Val *v) { return v->tag == J2_ANYTHING || j2_is_ref(v->tag); }
static inline bool j2_is_loaded(const J2Val *v) { return v->payload || !j2_has_payload(v->tag); }
#define J2_KIND(tag) (1u << ((tag) & 31))

static J2Val j2_number(J2 *j, int tag, int32_t value) { return (J2Val){ .tag = tag, .own = J2_FREE, .payload = b2_constant(&j->b, (uint32_t)value) }; }
static J2Val j2_known(int tag, B2V payload, int own) { return (J2Val){ .tag = tag, .own = j2_is_ref(tag) ? own : J2_FREE, .payload = payload }; }
static J2Val j2_anything(B2V payload, B2V kind, int own) { return (J2Val){ .tag = J2_ANYTHING, .own = own, .payload = payload, .kind = kind }; }

static B2V j2_ctx(J2 *j) { return b2_address(&j->b, j->ctx); }
static B2V j2_sf(J2 *j) { return b2_emit(&j->b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j->frame_at }); }

#ifdef J2_ASKS
static void j2_ask_tag(J2 *j, B2V base, int32_t at, int tag);
#else
#define j2_ask_tag(j, base, at, tag) ((void)0)
#endif

/// Reads a value from its home into registers.
static void j2_bring_value(J2 *j, J2Val *v, int slot)
{
    B2 *b = &j->b;
    B2V base = B2_FRAME;
    int32_t at = v->at;
    if (j2_is_loaded(v))
        return;
    switch (v->home) {
    case J2_IN_FRAME: at = slot == j2_this(j) ? j->frame_at + (int)offsetof(JSStackFrame, t2_this) : j2_slot_at(j, slot); break;
    case J2_IN_ARGS: base = j->argv; at = v->at * (int)sizeof(JSValue); break;
    case J2_HERE: base = v->base; break;
    default: b->failed = true; return;
    }
    if (v->tag == J2_ANYTHING) {
        v->kind = b2_load(b, B2_M64, base, at + offsetof(JSValue, tag));
        v->payload = b2_load(b, B2_M64, base, at);
    } else {
        j2_ask_tag(j, base, at, v->tag);
        v->payload = b2_load(b, v->tag == JS_TAG_FLOAT64 ? B2_MF64 : j2_is_ref(v->tag) ? B2_M64 : B2_M32, base, at);
    }
}
static J2Val *j2_bring(J2 *j, int slot)
{
    assert(slot >= 0 && slot < j->count);
    j2_bring_value(j, &j->v[slot], slot);
    return &j->v[slot];
}

/// The payload of a value, for whoever can do something with one kind only. The kind has to be known here: asked for by a guard, or made by the code itself.
/// Code that believes it without that is not made. Behind a branch that has asked for the tag the field itself is read.
static B2V j2_payload_of(J2 *j, const J2Val *v, int tag)
{
    assert(v->tag == tag || j->b.failed);
    j->b.failed |= v->tag != tag;
    return v->payload;
}
static B2V j2_payload(J2 *j, int slot, int tag) { return j2_payload_of(j, j2_bring(j, slot), tag); }

/// The payload and the tag as 64 bits each, as C takes them.
static B2V j2_bits_of(J2 *j, const J2Val *v)
{
    if (!j2_has_payload(v->tag))
        return b2_constant(&j->b, 0);
    if (v->tag == JS_TAG_FLOAT64 && !b2_is_constant(v->payload))
        return b2_one(&j->b, B2_F2B, B2_I64, v->payload);
    return v->payload;
}
static B2V j2_tag_of(J2 *j, const J2Val *v) { return v->tag == J2_ANYTHING ? v->kind : b2_constant(&j->b, v->tag); }

/// The bits of a value go to a place in memory. The count is not touched. `null` and `undefined` have a payload too: the engine reads 0 there when it asks
/// whether they count as true.
static void j2_write(J2 *j, B2V base, int32_t at, const J2Val *v)
{
    B2 *b = &j->b;
    b2_store(b, v->tag == JS_TAG_FLOAT64 ? B2_MF64 : B2_M64, base, at, j2_has_payload(v->tag) ? v->payload : b2_constant(b, 0));
    b2_store(b, B2_M64, base, at + offsetof(JSValue, tag), j2_tag_of(j, v));
}

/// Exits. A line of one keeps a value alive and says what the frame needs.
static void j2_line(J2 *j, int what, int slot, int from, B2V v)
{
    assert(slot >= 0 && slot < j->count && from == (int8_t)from);
    b2_line(&j->b, what, slot | (from & 0xff) << 16, v);
}

/// What an exit does for the value of a place. One that is not in a register is in the frame or an argument: what was read from anywhere else (J2_HERE) is loaded before
/// it gets a place, because an exit cannot read it again. Code that breaks this is not made.
static void j2_lines_of(J2 *j, int slot, const J2Val *v)
{
    bool counts = v->own >= J2_HEAP && v->own != J2_LENT && (v->tag == J2_ANYTHING || j2_is_ref(v->tag));
    int more = counts ? J2_COUNTS : 0;
    if (v->home == J2_IN_FRAME) {
        if (counts)
            j2_line(j, J2_IS_GROWN, slot, 0, 0);
    } else if (!j2_has_payload(v->tag)) {
        j2_line(j, J2_IS_NUMBER, slot, v->tag, b2_constant(&j->b, 0));
    } else if (!v->payload) {
        assert(v->home == J2_IN_ARGS || j->b.failed);
        j->b.failed |= v->home != J2_IN_ARGS;
        j2_line(j, J2_IS_ARGUMENT | more, slot, 0, b2_constant(&j->b, v->at));
    } else if (v->tag != J2_ANYTHING) {
        j2_line(j, J2_IS_PAYLOAD | more, slot, v->tag, v->payload);
    } else {
        j2_line(j, J2_IS_PAIR | more, slot, 0, v->payload);
        j2_line(j, J2_IS_PAIR, slot, 0, v->kind);
    }
}

/// The exit to the first JIT at the operation `w`, with everything as it is now. In a test build B2_DOUBTS=3 says that each of them is taken when its guard is passed for
/// the third time, whatever that finds, and B2_DOUBTS=3,7,20 that this is only done to every twentieth, beginning with the seventh.
static uint32_t j2_exit(J2 *j)
{
    uint32_t exit = b2_new_exit(&j->b, J2_BEFORE, j->w, NULL);
#ifdef B2_DOUBTS
    static _Thread_local int time = -1, which, of;
    static _Thread_local uint32_t number;
    if (time < 0) {
        const char *doubts = getenv("B2_DOUBTS");
        time = 0;
        if (doubts)
            sscanf(doubts, "%d,%d,%d", &time, &which, &of);
    }
    if (!j->b.failed)
        j->b.exits[exit].doubted_at = time && (!of || number++ % of == which) ? time : 0;
#endif
    for (int i = 0; i < j->first_stack + j->depth; i++)
        if (!j->v[i].is_gone)
            j2_lines_of(j, i, &j->v[i]);
    return exit;
}

#ifndef NDEBUG
/// The interpreter goes down from this depth until it finds the mark of a handler, and lets go of all that lies above it. So the mark of the right one lies within the
/// depth, none of another lies above it, and above the depth nothing is left that has a count: nobody would let go of it.
static void j2_ask_depth(const J2 *j, int depth)
{
    uint32_t w = j->w;
    while (w && j->handlers[w] == 0xffff)
        w--;
    const int handler = j->handlers[w] == 0xffff ? 0 : j->handlers[w];
    const char *what = NULL;
    int at = j->first_stack + handler - 1;
    if (handler > depth)
        what = "the handler lies above it";
    else if (handler && !j->b.failed && (j->v[at].is_gone || (j->v[at].tag != JS_TAG_CATCH_OFFSET && j->v[at].tag != J2_ANYTHING)))
        what = "there is no mark of the handler";
    for (int i = j->first_stack + handler; !what && !j->b.failed && i < j->count - 1; i++) {
        const J2Val *v = &j->v[i];
        at = i;
        if (!v->is_gone && i < j->first_stack + depth && v->tag == JS_TAG_CATCH_OFFSET)
            what = "another handler lies above the right one";
        if (!v->is_gone && i >= j->first_stack + depth && v->own == J2_OWNED && !v->is_loose && j2_may_count(v))
            what = "something that has a count lies above it";
    }
    if (what) {
        char name[128];
        fprintf(stderr, "jit2: an exception in %s:%d at operation %u, %s, finds the stack %d deep, handler %d: %s, place %d; operands %d %d %d, x %x\n", JS_AtomGetStrRT(j->rt, name, sizeof(name), j->function->func_name), j->function->line_num, j->w, t2_names[j->word[0]], depth, handler, what, at - j->first_stack,
            (int32_t)j->word[1] / 16 - j->first_stack, (int32_t)(j->word[1] >> 32) / 16 - j->first_stack, (int32_t)j->word[2] / 16 - j->first_stack, (uint32_t)(j->word[2] >> 32));
        abort();
    }
}
#else
#define j2_ask_depth(j, depth) ((void)0)
#endif

/// The exit after an exception. `x` is what the operation knows about it: its lowest bits say how deep the stack is, the next ones which values on it
/// the first JIT has only named, so that nothing lies in their places.
static uint32_t j2_exit_thrown(J2 *j, uint32_t x)
{
    int depth = x & ((1u << T2_X_LAZY_SHIFT) - 1);
    j2_ask_depth(j, depth);
    uint32_t exit = b2_new_exit(&j->b, J2_THROWS, depth, NULL);
    for (int i = 0; i < j->first_stack + depth; i++) {
        const int below = j->first_stack + depth - 1 - i;
        const bool is_named = below < T2_X_LAZY_BITS && i >= j->first_stack && x >> (T2_X_LAZY_SHIFT + below) & 1;
        if (!j->v[i].is_gone && !is_named)
            j2_lines_of(j, i, &j->v[i]);
        else
            j2_line(j, J2_IS_NUMBER, i, JS_TAG_UNDEFINED, b2_constant(&j->b, 0));
    }
    return exit;
}

/// An exit behind a call that says whether it has done the whole work. A test that doubts everything must not doubt this one, or it would be done twice.
static void j2_never_doubt(J2 *j, uint32_t exit)
{
#ifdef B2_DOUBTS
    if (!j->b.failed)
        j->b.exits[exit].doubted_at = 0;
#endif
}

static void j2_give_up(J2 *j) { j->b.failed = true; }

/// This way was never taken, or always left: the first JIT goes on from here.
static void j2_leave(J2 *j)
{
    uint32_t exit = j2_exit(j);
    b2_finish(&j->b, (B2Op){ .op = B2_EXIT, .d = exit });
    j->is_reachable = false;
}

#include "ask.h"

/// Counts.
static void j2_grow_count(J2 *j, B2V p)
{
    B2 *b = &j->b;
    j2_ask_alive(j, p);
    b2_emit(b, (B2Op){ .op = B2_ADDM, .a = p, .c = b2_constant(b, 1), .d = (int)offsetof(JSMallocBlockHeader, ref_count) - (int)offsetof(JSMallocBlockHeader, user_data) });
}

/// Gives a value a count of its own.
static void j2_count_value(J2 *j, J2Val *v, int slot)
{
    B2 *b = &j->b;
    if (v->own < J2_HEAP || v->own == J2_LENT)
        return;
    if (v->tag != J2_ANYTHING && !j2_is_ref(v->tag)) {
        v->own = J2_FREE;
        return;
    }
    j2_bring_value(j, v, slot);
    if (v->tag != J2_ANYTHING) {
        j2_grow_count(j, v->payload);
    } else {
        uint32_t some = b2_new_block(b, false), next = b2_new_block(b, false);
        b2_branch(b, B2_I64, B2_LT, v->kind, b2_constant(b, 0), some, next);
        b2_begin(b, some);
        j2_grow_count(j, v->payload);
        b2_jump(b, next);
        b2_begin(b, next);
    }
    v->own = J2_OWNED;
}
static void j2_count(J2 *j, int slot) { j2_count_value(j, &j->v[slot], slot); }

/// Before anything that can let go of a value or change one: whatever is borrowed from the heap gets its count.
static void j2_settle(J2 *j)
{
    J2_LOOKS_AT(j->count);
    for (int i = 0; i < j->first_stack + j->depth + T2_ROOM && i < j->count - 1; i++)
        if (!j->v[i].is_gone && j->v[i].own == J2_HEAP)
            j2_count(j, i);
}

/// Lets go of a value that was owned.
static void j2_drop(J2 *j, const J2Val *v)
{
    B2 *b = &j->b;
    const int32_t at = (int)offsetof(JSMallocBlockHeader, ref_count) - (int)offsetof(JSMallocBlockHeader, user_data);
    if (v->own != J2_OWNED || (v->tag != J2_ANYTHING && !j2_is_ref(v->tag)))
        return;
    if (v->is_walk && v->tag == JS_TAG_OBJECT) {
        j2_ask_alive(j, v->payload);
        const B2V walk[] = { b2_address(b, j->ctx), v->payload };
        b2_call(b, B2_I64, b2_address(b, j2_end_walk), 2, walk, false);
        return;
    }
    uint32_t next = b2_new_block(b, false), last = b2_new_block(b, true);
    if (v->tag == J2_ANYTHING) {
        uint32_t some = b2_new_block(b, false);
        b2_branch(b, B2_I64, B2_LT, v->kind, b2_constant(b, 0), some, next);
        b2_begin(b, some);
    }
    j2_ask_alive(j, v->payload);
    b2_finish(b, (B2Op){ .op = B2_BRDEC, .a = v->payload, .b = (uint32_t)at, .c = last, .d = next });
    b2_begin(b, last);
    B2V args[] = { b2_address(b, j->ctx), v->payload, j2_tag_of(j, v) };
    b2_call(b, B2_I64, b2_address(b, j2_free), 3, args, true);
    b2_jump(b, next);
    b2_begin(b, next);
}

/// The value of a place is about to go over to somebody else, with its count. Who has borrowed it from there gets a count of his own.
static void j2_part_with(J2 *j, int slot)
{
    J2_LOOKS_AT(j->count);
    for (int i = 0; i < j->count - 1; i++)
        if (!j->v[i].is_gone && j->v[i].own == J2_LOCAL && j->v[i].lender == slot)
            j2_count(j, i);
}

/// The value of a place goes. A borrower takes its count over if there is one.
static void j2_let_go(J2 *j, int slot)
{
    assert(slot >= 0 && slot < j->count - 1);
    J2Val gone = j->v[slot];
    int heir = -1;
    if (gone.is_gone)
        return;
    J2_LOOKS_AT(j->count);
    for (int i = 0; i < j->count - 1; i++) {
        J2Val *v = &j->v[i];
        if (v->is_gone || v->own != J2_LOCAL || v->lender != slot || i == slot)
            continue;
        if (heir < 0) {
            heir = i;
            if (!j2_is_loaded(v)) {
                j2_give_up(j);
                return;
            }
            v->own = gone.own == J2_OWNED ? J2_OWNED : gone.own;
            if (gone.own == J2_LOCAL)
                v->lender = gone.lender;
        } else {
            v->lender = heir;
        }
    }
    if (heir < 0 && gone.own == J2_OWNED && (gone.tag == J2_ANYTHING || j2_is_ref(gone.tag))) {
        j2_bring_value(j, &gone, slot);
        j->v[slot].is_gone = true;
        if (gone.tag == J2_ANYTHING || gone.tag == JS_TAG_OBJECT || gone.tag == JS_TAG_FUNCTION_BYTECODE)
            j2_settle(j);
        j2_drop(j, &gone);
    }
    j->v[slot] = (J2Val){ .is_gone = true };
}

/// Puts a value into a place whose old value is gone already. A captured variable lives in the frame alone, where closures find it.
static void j2_put(J2 *j, int slot, J2Val v)
{
    assert(slot >= 0 && slot < j->count - 1);
    if (j2_is_captured(j, slot)) {
        j2_count_value(j, &v, slot);
        j2_bring_value(j, &v, slot);
        j2_write(j, B2_FRAME, j2_slot_at(j, slot), &v);
        v = (J2Val){ .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_IN_FRAME };
    } else {
        j2_bring_value(j, &v, slot);
        v.home = J2_NO_HOME;
    }
    v.is_gone = v.is_loose = false;
    v.stamp = ++j->stamp;
    j->v[slot] = v;
}

/// A place whose value an operation in C has left in the frame, with a count.
static void j2_found_in_frame(J2 *j, int slot, bool is_loose)
{
    j->v[slot] = (J2Val){ .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_IN_FRAME, .is_loose = is_loose, .stamp = ++j->stamp };
}

/// Brings a value into its place in the frame, with a count if `counts`.
static void j2_flush(J2 *j, int slot, bool counts)
{
    J2Val *v = &j->v[slot];
    assert(slot >= 0 && slot < j->count);
    if (v->is_gone)
        return;
    if (counts)
        j2_count(j, slot);
    if (v->home == J2_IN_FRAME)
        return;
    assert(slot < j->count - 1);
    j2_bring(j, slot);
    j2_write(j, B2_FRAME, j2_slot_at(j, slot), v);
    v->home = J2_IN_FRAME;
}

/// Everything that is known about shapes ends here.
static void j2_effect(J2 *j)
{
    for (int i = 0; i < J2_FACTS; i++)
        j->now->facts[i].shape = NULL;
}

static J2Fact *j2_fact(J2 *j, B2V object, bool makes)
{
    J2Fact *is_free = NULL;
    for (int i = 0; i < J2_FACTS; i++) {
        J2Fact *fact = &j->now->facts[i];
        if (fact->object == object)
            return fact;
        if (!is_free && (!fact->object || (!fact->shape && !fact->is_array)))
            is_free = fact;
    }
    if (!makes)
        return NULL;
    if (!is_free)
        is_free = &j->now->facts[object % J2_FACTS];
    *is_free = (J2Fact){ .object = object };
    return is_free;
}

/// Kinds. The value at `v` surely has this kind behind a guard. Everybody who has the same value learns it.
static void j2_becomes(J2 *j, J2Val *v, int tag)
{
    B2 *b = &j->b;
    const J2Val old = *v;
    B2V payload = 0;
    if (old.payload && j2_has_payload(tag))
        payload = tag == JS_TAG_FLOAT64 ? b2_one(b, B2_B2F, B2_F64, old.payload) : j2_is_ref(tag) ? old.payload : b2_one(b, B2_LOW, B2_I32, old.payload);
    for (int i = -1; i < j->count; i++) {
        J2Val *it = i < 0 ? v : &j->v[i];
        if (it->is_gone || it->tag != J2_ANYTHING || (i >= 0 && (!old.payload || it->payload != old.payload)))
            continue;
        it->tag = tag;
        it->root = old.payload;
        it->root_kind = old.payload ? old.kind : 0;
        it->payload = payload;
        it->kind = 0;
        if (!j2_is_ref(tag))
            it->own = J2_FREE;
    }
}

static int j2_single_kind(uint32_t seen)
{
    if (!seen || seen & (seen - 1))
        return J2_ANYTHING;
    int bit = __builtin_ctz(seen);
    return bit >= 16 ? bit - 32 : bit;
}

/// Asks that a value has the kind `tag`.
static void j2_ask_kind(J2 *j, J2Val *v, int slot, int tag)
{
    B2 *b = &j->b;
    uint32_t exit = j2_exit(j);
    if (!b->failed) {
        b->exits[exit].place = NULL;
        b->exits[exit].note = v->note;
        b->exits[exit].noted = slot;
    }
    if (v->payload) {
        b2_guard(b, B2_I64, B2_EQ, v->kind, b2_constant(b, tag), exit);
    } else {
        B2V base = B2_FRAME;
        int32_t at = v->at;
        if (v->home == J2_IN_FRAME)
            at = slot == j2_this(j) ? j->frame_at + (int)offsetof(JSStackFrame, t2_this) : j2_slot_at(j, slot);
        else if (v->home == J2_IN_ARGS)
            base = j->argv, at = v->at * (int)sizeof(JSValue);
        else
            base = v->base;
        b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, base, at + offsetof(JSValue, tag)), b2_constant(b, tag), exit);
    }
    j2_becomes(j, v, tag);
}

/// The kind of a value. If the first JIT has only ever seen one there, it is asked whether it is that one.
static int j2_kind_of_value(J2 *j, J2Val *v, int slot)
{
    int tag;
    if (v->tag == J2_ANYTHING && (tag = j2_single_kind(v->seen)) != J2_ANYTHING)
        j2_ask_kind(j, v, slot, tag);
    return v->tag;
}
static int j2_kind_of(J2 *j, int slot) { return j2_kind_of_value(j, &j->v[slot], slot); }

/// The kind of a value for an operation that has a short way only for `tag`: if it was seen here, or if nobody knows what was seen, it is asked for, although
/// others came by as well. Whoever leaves here too often gets the long way.
static int j2_want_kind(J2 *j, int slot, int tag)
{
    J2Val *v = &j->v[slot];
    if (v->tag == J2_ANYTHING && (!v->seen || v->seen & J2_KIND(tag)) && !j2_is_captured(j, slot))
        j2_ask_kind(j, v, slot, tag);
    return v->tag;
}

/// Joins two ways inside of one operation.
static uint32_t j2_set_later(J2 *j, B2V v) { return b2_emit(&j->b, (B2Op){ .op = B2_SET, .b = v }); }
static B2V j2_phi(J2 *j, int type, int count, const uint32_t *sets)
{
    B2V phi = b2_emit(&j->b, (B2Op){ .op = B2_PHI, .type = type });
    for (int i = 0; i < count && !j->b.failed; i++)
        j->b.ops[sets[i]].a = phi;
    return phi;
}

enum { J2_NO_NUMBER, J2_WHOLE, J2_FRACTION };
/// Whether a value is a number that can be calculated with. If both kinds were seen it becomes one with a fraction.
static int j2_number_of(J2 *j, int slot)
{
    B2 *b = &j->b;
    J2Val *v = &j->v[slot];
    int tag = j2_kind_of(j, slot);
    if (tag == JS_TAG_INT || tag == JS_TAG_FLOAT64)
        return tag == JS_TAG_INT ? J2_WHOLE : J2_FRACTION;
    if (tag != J2_ANYTHING || !v->seen || v->seen & ~(J2_KIND(JS_TAG_INT) | J2_KIND(JS_TAG_FLOAT64)) || j2_is_captured(j, slot))
        return J2_NO_NUMBER;
    j2_bring(j, slot);
    uint32_t whole = b2_new_block(b, false), other = b2_new_block(b, false), next = b2_new_block(b, false), sets[2], exit = j2_exit(j);
    if (!b->failed) {
        b->exits[exit].note = v->note;
        b->exits[exit].noted = slot;
    }
    const J2Val old = *v;
    b2_branch(b, B2_I64, B2_EQ, old.kind, b2_constant(b, JS_TAG_INT), whole, other);
    b2_begin(b, whole);
    B2V low = b2_one(b, B2_LOW, B2_I32, old.payload);
    sets[0] = j2_set_later(j, b2_one(b, B2_I2F, B2_F64, low));
    b2_jump(b, next);
    b2_begin(b, other);
    b2_guard(b, B2_I64, B2_EQ, old.kind, b2_constant(b, JS_TAG_FLOAT64), exit);
    sets[1] = j2_set_later(j, b2_one(b, B2_B2F, B2_F64, old.payload));
    b2_jump(b, next);
    b2_begin(b, next);
    B2V phi = j2_phi(j, B2_F64, 2, sets);
    for (int i = 0; i < j->count; i++)
        if (!j->v[i].is_gone && j->v[i].tag == J2_ANYTHING && j->v[i].payload == old.payload) {
            j->v[i].tag = JS_TAG_FLOAT64;
            j->v[i].own = J2_FREE;
            j->v[i].root = old.payload;
            j->v[i].root_kind = old.kind;
            j->v[i].payload = phi;
            j->v[i].kind = 0;
            j->v[i].home = J2_NO_HOME;
        }
    return J2_FRACTION;
}

static B2V j2_fraction(J2 *j, int slot)
{
    J2Val *v = j2_bring(j, slot);
    if (v->tag == JS_TAG_FLOAT64)
        return v->payload;
    if (b2_is_constant(v->payload)) {
        union { double d; int64_t i; } u = { .d = (int32_t)b2_value_of(&j->b, v->payload) };
        return b2_constant(&j->b, u.i);
    }
    return b2_one(&j->b, B2_I2F, B2_F64, v->payload);
}
