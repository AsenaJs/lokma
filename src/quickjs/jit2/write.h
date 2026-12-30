/// What the writers of all processors share: places in the frame, moves that happen at once, and the order of the blocks. The writer that includes it
/// says which registers it has:
///
/// - `B2_SURVIVES`, `B2_REGISTERS`, `B2_FLOATS` for registers.h, `b2_param_registers` for the arguments of a function,
/// - `B2_FRAME_REGISTER` holds the address of the frame, below which `B2_KEPT_BYTES` belong to registers of the caller,
/// - `B2_SPARE`, `B2_SPARE_FLOAT` and `B2_PASSING` belong to the writer, and are for moves. The last one is for numbers with a fraction.
///
/// A register that belongs to the writer has a number that registers.h never gives out, or one below that of any place.

/// A place in memory. `base` is a register, B2_DATA for the data beside the code.
enum { B2_DATA = -1, B2_NO_INDEX = -1 };
typedef struct B2At {
    int8_t base, index;
    uint8_t scale;
    int32_t at;
} B2At;

static void b2_byte(B2 *b, int value)
{
    if (likely(b->code_count < b->code_size || b2_grow(b, (void **)&b->code, &b->code_size, b->code_count + 1, 1)))
        b->code[b->code_count++] = value;
}
static void b2_bytes(B2 *b, const void *bytes, int count)
{
    if (likely(b->code_count + count <= b->code_size || b2_grow(b, (void **)&b->code, &b->code_size, b->code_count + count, 1))) {
        memcpy(b->code + b->code_count, bytes, count);
        b->code_count += count;
    }
}
static void b2_word(B2 *b, int32_t value) { b2_bytes(b, &value, 4); }

static bool b2_is_float(int r);
static void b2_move_register(B2 *b, int to, int from, bool wide);
static void b2_put_number(B2 *b, int r, int64_t value);
static void b2_put_fraction(B2 *b, int r, int64_t bits);
static void b2_load_spill(B2 *b, int r, B2At m, bool wide);
static void b2_store_spill(B2 *b, B2At m, int r);
static void b2_put_into_spill(B2 *b, B2At m, int64_t value);
static void b2_write_op(B2 *b, uint32_t i, uint32_t next);
/// One round of writing. The first one finds out how long everything is, the second one knows where it lies.
static void b2_write_all(B2 *b);

static B2At b2_at(int base, int32_t at) { return (B2At){ .base = base, .index = B2_NO_INDEX, .scale = 1, .at = at }; }
static int32_t b2_spill_at(const B2 *b, int place) { return -(int32_t)(B2_KEPT_BYTES + b->frame_bytes + 8 * (place - B2_SPILL + 1)); }
static B2At b2_spill(const B2 *b, int place) { return b2_at(B2_FRAME_REGISTER, b2_spill_at(b, place)); }
static int32_t b2_stack_bytes(const B2 *b) { return (B2_KEPT_BYTES + b->frame_bytes + 8 * (b->spills + 32) + 15) & ~15; }
static B2At b2_save(const B2 *b, int r) { return b2_spill(b, B2_SPILL + b->spills + r); }

static inline int b2_type_of(const B2 *b, B2V v) { return v == B2_FRAME || b2_is_constant(v) ? B2_I64 : b2_class(&b->ops[v]); }

/// The register that holds `v`: its own, or `scratch` after it was read into it.
static int b2_in(B2 *b, B2V v, int scratch)
{
    if (v == B2_FRAME)
        return B2_FRAME_REGISTER;
    if (b2_is_constant(v)) {
        if (b2_is_float(scratch))
            b2_put_fraction(b, scratch, b2_value_of(b, v));
        else
            b2_put_number(b, scratch, b2_value_of(b, v));
        return scratch;
    }
    int place = b->place[v];
    assert(place >= 0);
    if (place < B2_SPILL)
        return place;
    b2_load_spill(b, scratch, b2_spill(b, place), true);
    return scratch;
}

/// Where an operation writes its value: into its register, or into `scratch`, and then b2_out() puts it into the frame.
static int b2_to(const B2 *b, B2V v, int scratch) { return b->place[v] >= 0 && b->place[v] < B2_SPILL ? b->place[v] : scratch; }
static void b2_out(B2 *b, B2V v, int r)
{
    if (b->place[v] >= B2_SPILL)
        b2_store_spill(b, b2_spill(b, b->place[v]), r);
}

enum { B2_TO_BLOCK, B2_TO_EXIT, B2_TO_TAIL, B2_TO_EPILOGUE };

/// Moves that happen at once. A source is a place, or a constant.
typedef struct B2Move {
    int16_t to, from;
    B2V v;
    bool wide;
} B2Move;

static void b2_move_place(B2 *b, int to, int from, bool wide)
{
    if (to < B2_SPILL && from < B2_SPILL)
        b2_move_register(b, to, from, wide);
    else if (to < B2_SPILL)
        b2_load_spill(b, to, b2_spill(b, from), true);
    else if (from < B2_SPILL)
        b2_store_spill(b, b2_spill(b, to), from);
    else {
        b2_load_spill(b, B2_PASSING, b2_spill(b, from), true);
        b2_store_spill(b, b2_spill(b, to), B2_PASSING);
    }
}

enum { B2_MOST_MOVES = 256 };
static void b2_move_all(B2 *b, B2Move *moves, int count)
{
    int left = 0;
    B2Move constants[B2_MOST_MOVES];
    int constant_count = 0;
    for (int i = 0; i < count; i++) {
        if (moves[i].to < 0)
            continue;
        if (b2_is_constant(moves[i].v) || moves[i].v == B2_FRAME)
            constants[constant_count++] = moves[i];
        else if (moves[i].to != moves[i].from)
            moves[left++] = moves[i];
    }
    while (left) {
        bool moved = false;
        for (int i = 0; i < left; i++) {
            bool is_read = false;
            for (int j = 0; j < left && !is_read; j++)
                is_read = j != i && moves[j].from == moves[i].to;
            if (is_read)
                continue;
            b2_move_place(b, moves[i].to, moves[i].from, moves[i].wide);
            moves[i--] = moves[--left];
            moved = true;
        }
        if (moved || !left)
            continue;
        int from = moves[0].from, kept = from < 16 || from >= B2_SPILL ? B2_SPARE : B2_SPARE_FLOAT;
        b2_move_place(b, kept, from, true);
        for (int j = 0; j < left; j++)
            if (moves[j].from == from)
                moves[j].from = kept;
    }
    for (int i = 0; i < constant_count; i++) {
        int to = constants[i].to;
        if (constants[i].v == B2_FRAME) {
            b2_move_place(b, to, B2_FRAME_REGISTER, true);
            continue;
        }
        int64_t value = b2_value_of(b, constants[i].v);
        if (to < 16) {
            b2_put_number(b, to, value);
        } else if (to < B2_SPILL) {
            b2_put_fraction(b, to, value);
        } else {
            b2_put_into_spill(b, b2_spill(b, to), value);
        }
    }
}

static B2Move b2_move_to(const B2 *b, int to, B2V v)
{
    return (B2Move){ .to = to, .from = b2_is_constant(v) || v == B2_FRAME ? -1 : b->place[v], .v = v, .wide = b2_type_of(b, v) != B2_I32 };
}

/// Where a jump to a block ends that only jumps on.
static uint32_t b2_thread(const B2 *b, uint32_t k)
{
    for (int steps = 0; steps < 8; steps++) {
        const B2Block *block = &b->blocks[k];
        uint32_t i = block->first;
        while (i < block->end && (b->ops[i].op == B2_NOP || (b->ops[i].op == B2_SET && (b->place[b->ops[i].a] < 0 || (!b2_is_constant(b->ops[i].b) && b->ops[i].b != B2_FRAME && b->place[b->ops[i].a] == b->place[b->ops[i].b])))))
            i++;
        if (i + 1 != block->end || b->ops[i].op != B2_JMP || b->ops[i].d == (int32_t)k)
            break;
        k = b->ops[i].d;
    }
    return k;
}

static void b2_write_block(B2 *b, uint32_t k, uint32_t next)
{
    B2Block *block = &b->blocks[k];
    block->at = b->code_count;
    for (uint32_t i = block->first; i < block->end && !b->failed; i++) {
        if (b->ops[i].op == B2_SET || b->ops[i].op == B2_PARAM) {
            B2Move moves[B2_MOST_MOVES];
            int count = 0, op = b->ops[i].op;
            for (; i < block->end && (b->ops[i].op == op || b->ops[i].op == B2_NOP); i++) {
                if (b->ops[i].op == B2_NOP)
                    continue;
                if (count == B2_MOST_MOVES) {
                    b->failed = true;
                    return;
                }
                moves[count++] = op == B2_SET ? b2_move_to(b, b->place[b->ops[i].a], b->ops[i].b) : (B2Move){ .to = b->place[i], .from = b2_param_registers[b->ops[i].d], .v = i, .wide = true };
            }
            i--;
            b2_move_all(b, moves, count);
            continue;
        }
        b2_write_op(b, i, next);
    }
}

/// Finds registers and writes the code once, to know how much room it needs.
static bool b2_compile(B2 *b)
{
    if (!b2_allocate(b))
        return false;
#ifdef B2_VERIFIES
    b2_verify(b);
#endif
    if (!b2_resize(b, (void **)&b->exit_at, (b->exit_count + 1) * sizeof(uint32_t)))
        return false;
    for (uint32_t i = 2; i < b->op_count; i++) {
        B2Op *op = &b->ops[i];
        if (op->op == B2_JMP || op->op == B2_BR || op->op == B2_BRDEC) {
            op->d = b2_thread(b, op->d);
            b->blocks[op->d].is_wanted = true;
        }
        if (op->op == B2_BR || op->op == B2_BRDEC) {
            op->c = b2_thread(b, op->c);
            b->blocks[op->c].is_wanted = true;
        }
    }
    for (uint32_t k = 0; k < b->block_count; k++)
        if (b->blocks[k].is_wanted && !b->blocks[k].is_begun) {
            assert(!"a jump leads to a block that nobody has written");
            b->failed = true;
            return false;
        }
    uint32_t count = 0;
    if (!b2_resize(b, (void **)&b->order, b->begun_count * sizeof(uint32_t)))
        return false;
    for (int cold = 0; cold < 2; cold++)
        for (uint32_t k = 0; k < b->begun_count; k++)
            if (b->blocks[b->beguns[k]].is_cold == cold && (k == 0 || b->blocks[b->beguns[k]].is_wanted))
                b->order[count++] = b->beguns[k];
    b->order_count = count;
    b->is_final = false;
    b2_write_all(b);
    return !b->failed;
}

/// Writes the code for the place where it will lie, with `owner` in it. The room was taken for the length of the first round, so it must not be longer. False if it is, or if the
/// data is further away than an instruction reaches: 2 GB on x64, 4 GB on arm64.
static bool b2_write_for(B2 *b, uintptr_t code, uintptr_t data)
{
    b->code_home = code;
    b->data_home = data;
    b->is_final = true;
    const uint32_t room = b->code_count;
    b2_write_all(b);
    assert(b->failed || b->code_count <= room);
    if (b->code_count > room)
        b->failed = true;
    return !b->failed;
}
