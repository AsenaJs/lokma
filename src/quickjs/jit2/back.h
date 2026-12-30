/// The back end of the second compiler. It turns a list of simple operations on numbers and addresses into machine code, and knows nothing of the
/// language that they come from.
///
/// Each value is written once and named by the place of its operation in the list. The list is in the order of the source: a block that is rarely
/// entered stands where it belongs, is marked as cold, and its code goes behind everything else. Where ways meet, a block begins with `B2_PHI`, and
/// each way ends with a `B2_SET` for it in front of its jump.
///
/// A guard that fails takes an exit. An exit is a table of values that are still needed there. b2_exit_thunk() saves the registers and calls
/// `b2_take_exit`, which whoever uses the back end writes: he knows what the values are for.
#ifndef B2_BACK_H
#define B2_BACK_H

/// How machine code calls C and is called, on every system.
#if defined(_WIN32) && defined(__x86_64__)
#define B2_CALLED __attribute__((sysv_abi))
#else
#define B2_CALLED
#endif

/// The number of an operation, or with the highest bit that of a constant.
typedef uint32_t B2V;
#define B2_NONE 0u
/// The address of the frame that the code has asked for, in front of which `frame_bytes` lie.
#define B2_FRAME 1u
#define B2_CONSTANT 0x80000000u

/// A value of 32 bits has zeros above them, in its register and in its place in the frame. Every operation leaves it so, and whoever gives a constant does too: -1 is
/// 0xffffffff.
enum { B2_I32, B2_I64, B2_F64 };

/// Conditions. With numbers that have a fraction every one but NE is false for NaN.
enum { B2_EQ, B2_NE, B2_LT, B2_GE, B2_LE, B2_GT, B2_ULT, B2_UGE, B2_ULE, B2_UGT };

/// How wide a place in memory is. The narrow ones fill the upper bits with zeros, or with the sign. B2_MF32 is only read.
enum { B2_M8, B2_M8S, B2_M16, B2_M16S, B2_M32, B2_M32S, B2_M64, B2_MF64, B2_MF32 };

/// What each operation does with `a`, `b`, `c` and `d` stands in front of its name. `exit` is the number of an exit.
enum {
    B2_NOP,
    /// The argument with the number d, below B2_ARGUMENTS: 64 bits out of a register for whole numbers.
    B2_PARAM,
    B2_PHI,
    /// The phi a becomes b. Those that stand side by side happen at once. One that becomes itself is only kept alive until here.
    B2_SET,
    /// A, b.
    B2_ADD, B2_SUB, B2_MUL, B2_AND, B2_OR, B2_XOR, B2_SHL, B2_SHR, B2_SAR,
    B2_NEG, B2_NOT,
    /// The same with 32 bits, or exit d if the result needs more.
    B2_ADDO, B2_SUBO, B2_MULO,
    /// Whole numbers with a sign. The one who asks has made sure that there is an answer.
    B2_DIV, B2_MOD,
    B2_FADD, B2_FSUB, B2_FMUL, B2_FDIV, B2_FNEG, B2_FSQRT,
    /// A whole number of 32 bits as one with a fraction.
    B2_I2F,
    /// The same without a sign.
    B2_U2F,
    /// The other way round, or exit d if a has a fraction, is too large or is -0.
    B2_F2I,
    /// A without its fraction, as 64 bits. One that needs more gives INT64_MIN, and a NaN gives INT64_MIN or 0, as the processor likes.
    B2_F2L,
    /// The same 64 bits.
    B2_F2B, B2_B2F,
    /// 32 bits as 64.
    B2_ZEXT, B2_SEXT,
    /// The lower 32 of 64 bits.
    B2_LOW,
    /// From a + b * scale + d, as wide as cc says.
    B2_LD,
    /// C to a + b * scale + d.
    B2_ST,
    /// The 64 bits at d in the data beside the code.
    B2_LDD,
    /// The address of the data at d.
    B2_WHERE,
    /// The lowest address of the stack that the code uses by itself, and d below it.
    B2_BOTTOM,
    /// A + b * scale + d.
    B2_LEA,
    /// Adds the constant c to the 32 bits at a + d.
    B2_ADDM,
    /// 1 if a cc b, else 0.
    B2_SETC,
    /// The function a with c arguments, at most B2_ARGUMENTS, from b on in the list of arguments. All go in registers for whole numbers, one with a fraction as its
    /// 64 bits: C takes a uint64_t for it. The result is where C leaves one of the type. scale is 1 on a rare way: then all registers are kept.
    B2_CALL,
    /// Right behind a call: the second half of its result.
    B2_RESULT2,
    /// Goes on if a cc b, else exit d.
    B2_GUARD,
    /// From here on: the ends of a block.
    B2_ENDS,
    /// To the block d.
    B2_JMP = B2_ENDS,
    /// To the block c if a cc b, else to d.
    B2_BR,
    /// Takes one from the 32 bits at a + b, where b is a number. To the block c if nothing is left, else to d.
    B2_BRDEC,
    /// With a and b.
    B2_RET,
    /// Exit d.
    B2_EXIT,
};

typedef struct B2Op {
    uint8_t op, type, cc, scale;
    uint32_t a, b, c;
    int32_t d;
} B2Op;

typedef struct B2Block {
    uint32_t first, end;
    uint32_t at;
    bool is_cold, is_begun, is_wanted;
} B2Block;

/// One line of an exit names a value that is still needed there. What for is said by `kind` and `at`, which belong to the one who uses the back end.
typedef struct B2Line {
    uint8_t kind;
    int32_t at;
    B2V v;
} B2Line;

/// `what` and `aux` belong to the one who uses the back end.
typedef struct B2Exit {
    uint32_t first, count;
    uint32_t what, aux;
    void *place;
    uint32_t note, noted, asked;
    /// Where the code goes on behind the guard, in case the one who takes the exit finds that everything is right after all.
    uint32_t behind;
    bool is_used;
#ifdef B2_DOUBTS
    /// For a test: whoever can take this exit takes it at this time, whatever he finds. 0 if never. The number counts down to it.
    int doubted_at;
    int32_t *doubt;
#endif
} B2Exit;

typedef struct B2 {
    void *(*grow)(void *opaque, void *block, size_t size);
    void *opaque;
    B2Op *ops;
    uint32_t op_count, op_size;
    uint32_t *beguns;
    uint32_t begun_count, begun_size;
    B2Block *blocks;
    uint32_t block_count, block_size, current;
    int64_t *constants;
    uint32_t constant_count, constant_size;
    B2V *args;
    uint32_t arg_count, arg_size;
    B2Exit *exits;
    uint32_t exit_count, exit_size;
    B2Line *lines;
    uint32_t line_count, line_size;
    uint32_t frame_bytes;
    bool failed;
    /// From here on b2_allocate() and the writer.
    uint32_t *end;
    float *weight;
    int16_t *place;
    /// For a call on a rare way the registers that it keeps: they are written again behind it, so none of them may be the place of its results.
    uint32_t *saves;
    uint32_t spills;
    uint32_t used;
    uint8_t *code;
    uint32_t code_count, code_size;
    /// Where the code and its data will lie. In the first round nobody knows, and every distance counts as far.
    uintptr_t code_home, data_home;
    void *owner;
    /// Where a jump stands in the code, what it leads to, and its number.
    uint32_t (*jumps)[3];
    uint32_t jump_count, jump_size;
    /// The blocks as they were begun, and as they lie in the code.
    uint32_t *order;
    uint32_t order_count;
    uint32_t epilogue_at, tail_at;
    uint32_t *exit_at;
    bool is_final;
    /// For a processor whose jumps with a condition do not reach everything in long code.
    bool is_long;
    /// An operation that was written together with the one in front of it, for a processor that reads and writes in pairs.
    uint32_t paired;
#ifdef B2_VERIFIES
    bool is_wrong;
#endif
#ifdef J2_ASKS
    /// The constants that are addresses.
    uintptr_t *addresses;
    uint32_t address_count, address_size;
#endif
} B2;

static bool b2_grow(B2 *b, void **array, uint32_t *size, uint32_t wanted, size_t item)
{
    if (likely(wanted <= *size))
        return true;
    uint32_t bigger = wanted + wanted / 2 + 64;
    void *grown = b->failed ? NULL : b->grow(b->opaque, *array, bigger * item);
    if (!grown) {
        b->failed = true;
        return false;
    }
    *array = grown;
    *size = bigger;
    return true;
}
/// Room for exactly `size` bytes. If there is none the old block stays where it was.
static bool b2_resize(B2 *b, void **array, size_t size)
{
    void *grown = b->failed ? NULL : b->grow(b->opaque, *array, size);
    if (!grown) {
        b->failed = true;
        return false;
    }
    *array = grown;
    return true;
}
#define B2_MORE(b, name, count) b2_grow(b, (void **)&(b)->name##s, &(b)->name##_size, (count), sizeof((b)->name##s[0]))

static void b2_free(B2 *b)
{
    void *all[] = { b->ops, b->blocks, b->constants, b->args, b->exits, b->lines, b->end, b->weight, b->place, b->saves, b->code, b->jumps, b->exit_at, b->beguns, b->order };
    for (int i = 0; i < countof(all); i++)
        if (all[i])
            b->grow(b->opaque, all[i], 0);
#ifdef J2_ASKS
    if (b->addresses)
        b->grow(b->opaque, b->addresses, 0);
#endif
}

/// Begins a new list and keeps the memory of the old one. The first two numbers are taken: nothing, and the frame.
static void b2_reset(B2 *b)
{
    b->op_count = b->block_count = b->constant_count = b->arg_count = b->exit_count = b->line_count = b->begun_count = 0;
    b->current = b->spills = b->used = 0;
#ifdef J2_ASKS
    b->address_count = 0;
#endif
    if (B2_MORE(b, op, 2)) {
        b->ops[0] = b->ops[1] = (B2Op){ .op = B2_NOP };
        b->op_count = 2;
    }
}

static B2V b2_constant(B2 *b, int64_t value)
{
    for (uint32_t i = b->constant_count; i-- > 0 && i + 8 >= b->constant_count;)
        if (b->constants[i] == value)
            return i | B2_CONSTANT;
    if (!B2_MORE(b, constant, b->constant_count + 1))
        return B2_CONSTANT;
    b->constants[b->constant_count] = value;
    return b->constant_count++ | B2_CONSTANT;
}
static B2V b2_address(B2 *b, const void *p)
{
#ifdef J2_ASKS
    if (b2_grow(b, (void **)&b->addresses, &b->address_size, b->address_count + 1, sizeof(uintptr_t)))
        b->addresses[b->address_count++] = (uintptr_t)p;
#endif
    return b2_constant(b, (int64_t)(uintptr_t)p);
}
static inline bool b2_is_constant(B2V v) { return v & B2_CONSTANT; }
static inline int64_t b2_value_of(const B2 *b, B2V v) { return b->constants[v & ~B2_CONSTANT]; }

static B2V b2_emit(B2 *b, B2Op op)
{
    if (unlikely(!B2_MORE(b, op, b->op_count + 1)))
        return 2;
    b->ops[b->op_count] = op;
    return b->op_count++;
}

/// The first block that is begun is where the code is entered, so it must not be a cold one.
static uint32_t b2_new_block(B2 *b, bool is_cold)
{
    if (!B2_MORE(b, block, b->block_count + 1))
        return 0;
    b->blocks[b->block_count] = (B2Block){ .is_cold = is_cold };
    return b->block_count++;
}

/// The operations from here on belong to `block`. The one before has to have its end.
static void b2_begin(B2 *b, uint32_t block)
{
    if (b->failed || !B2_MORE(b, begun, b->begun_count + 1))
        return;
    b->beguns[b->begun_count++] = block;
    assert(!b->blocks[block].is_begun && !(b->begun_count == 1 && b->blocks[block].is_cold));
    b->current = block;
    b->blocks[block].first = b->op_count;
    b->blocks[block].is_begun = true;
}

static void b2_finish(B2 *b, B2Op op)
{
    b2_emit(b, op);
    if (!b->failed)
        b->blocks[b->current].end = b->op_count;
}

static B2V b2_two(B2 *b, int op, int type, B2V left, B2V right) { return b2_emit(b, (B2Op){ .op = op, .type = type, .a = left, .b = right }); }
static B2V b2_one(B2 *b, int op, int type, B2V a) { return b2_emit(b, (B2Op){ .op = op, .type = type, .a = a }); }
static B2V b2_load(B2 *b, int width, B2V base, int32_t at)
{
    return b2_emit(b, (B2Op){ .op = B2_LD, .type = width >= B2_MF64 ? B2_F64 : width == B2_M64 || width == B2_M32S ? B2_I64 : B2_I32, .cc = width, .a = base, .d = at });
}
static B2V b2_load_at(B2 *b, int width, B2V base, B2V index, int scale, int32_t at)
{
    B2V v = b2_load(b, width, base, at);
    if (!b->failed) {
        b->ops[v].b = index;
        b->ops[v].scale = scale;
    }
    return v;
}
static void b2_store(B2 *b, int width, B2V base, int32_t at, B2V value) { b2_emit(b, (B2Op){ .op = B2_ST, .cc = width, .a = base, .c = value, .d = at }); }
static void b2_jump(B2 *b, uint32_t to) { b2_finish(b, (B2Op){ .op = B2_JMP, .d = to }); }
static void b2_branch(B2 *b, int type, int cc, B2V left, B2V right, uint32_t yes, uint32_t no)
{
    b2_finish(b, (B2Op){ .op = B2_BR, .type = type, .cc = cc, .a = left, .b = right, .c = yes, .d = no });
}
static void b2_guard(B2 *b, int type, int cc, B2V left, B2V right, uint32_t exit)
{
    b2_emit(b, (B2Op){ .op = B2_GUARD, .type = type, .cc = cc, .a = left, .b = right, .d = exit });
}

static B2V b2_call(B2 *b, int type, B2V function, int count, const B2V *args, bool is_cold)
{
    uint32_t first = b->arg_count;
    if (!B2_MORE(b, arg, first + count))
        return 2;
    memcpy(b->args + first, args, count * sizeof(B2V));
    b->arg_count += count;
    return b2_emit(b, (B2Op){ .op = B2_CALL, .type = type, .scale = is_cold, .a = function, .b = first, .c = count });
}

static uint32_t b2_new_exit(B2 *b, uint32_t what, uint32_t aux, void *place)
{
    if (!B2_MORE(b, exit, b->exit_count + 1))
        return 0;
    b->exits[b->exit_count] = (B2Exit){ .first = b->line_count, .what = what, .aux = aux, .place = place };
    return b->exit_count++;
}

/// Adds a line to the exit that was made last.
static void b2_line(B2 *b, int kind, int32_t at, B2V v)
{
    if (!B2_MORE(b, line, b->line_count + 1))
        return;
    b->lines[b->line_count++] = (B2Line){ .kind = kind, .at = at, .v = v };
    b->exits[b->exit_count - 1].count++;
}

static inline bool b2_can_exit(const B2Op *op)
{
    switch (op->op) {
    case B2_ADDO: case B2_SUBO: case B2_MULO: case B2_F2I: case B2_GUARD: case B2_EXIT: return true;
    default: return false;
    }
}

/// Which registers hold the value of an operation. An answer is a whole number, whatever was compared.
static inline int b2_class(const B2Op *op) { return op->op == B2_SETC ? B2_I32 : op->type; }

/// Whether an operation gives a value.
static inline bool b2_gives(int op)
{
    switch (op) {
    case B2_NOP: case B2_SET: case B2_ST: case B2_ADDM: case B2_GUARD: case B2_JMP: case B2_BR: case B2_BRDEC: case B2_RET: case B2_EXIT: return false;
    default: return true;
    }
}

/// Whether nobody misses an operation whose value nobody uses.
static inline bool b2_is_pure(int op) { return b2_gives(op) && op != B2_CALL && op != B2_ADDO && op != B2_SUBO && op != B2_MULO && op != B2_F2I && op != B2_PARAM; }

/// What an exit does: `registers` are the 32 registers as the guard has left them, `owner` is that of the code, `exit` the number, and `frame` is
/// B2_FRAME. The code ends with what it returns, or goes on at the address that is in `registers[B2_GOES_ON]` afterwards, if that is not 0. The writer says which one it is.
///
///     B2_CALLED B2Pair b2_take_exit(uint64_t *registers, void *owner, uint32_t exit, char *frame);
///
/// It is declared where it is written, because it runs with the program and is not built for size like what is here.
typedef struct B2Pair { uint64_t first, second; } B2Pair;

/// The code of an exit begins here.
void b2_exit_thunk(void);

#endif
