/// Writes machine code for x86-64. rax, rcx, rdx and r11 belong to the writer, so do xmm14 and xmm15. The code is a function of the System V
/// convention on every system.
///
///     rbp + 8       the address behind the call
///     rbp           the frame of the caller
///     rbp - 40      registers of the caller that the code uses, each at its own place
///     - frame_bytes the frame of the one who asks, B2_FRAME is its end
///                   spilled values, 8 bytes each, then the registers that a call on a rare way keeps

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15, XMM0, XMM14 = 30, XMM15 = 31 };
/// Where b2_take_exit() puts the address at which the code goes on, among the registers that it gets: the place of the stack pointer.
enum { B2_GOES_ON = RSP };

#define B2_SURVIVES ((uint32_t)(1 << RBX | 1 << R12 | 1 << R13 | 1 << R14 | 1 << R15))
#define B2_REGISTERS ((uint32_t)(B2_SURVIVES | 1 << RSI | 1 << RDI | 1 << R8 | 1 << R9 | 1 << R10))
#define B2_FLOATS 0x3fff
#define B2_KEPT_BYTES 40
enum { B2_ARGUMENTS = 6 };
static const uint8_t b2_param_registers[B2_ARGUMENTS] = { RDI, RSI, RDX, RCX, R8, R9 };

#include "registers.h"
#include "verify.h"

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

/// An instruction with a register and a register or memory. `opcode` holds in its upper bytes 0x0f and what stands in front: 0x66, 0xf2 or 0xf3.
static void b2_opcode(B2 *b, int opcode, int wide, int reg, int index, int base, bool narrow)
{
    int rex = (wide ? 8 : 0) | (reg >> 3 & 1) << 2 | (index >> 3 & 1) << 1 | (base >> 3 & 1);
    if (opcode >> 16)
        b2_byte(b, opcode >> 16);
    if (rex || narrow)
        b2_byte(b, 0x40 | rex);
    if (opcode >> 8 & 0xff)
        b2_byte(b, opcode >> 8 & 0xff);
    b2_byte(b, opcode & 0xff);
}

static void b2_rr(B2 *b, int opcode, int wide, int reg, int rm)
{
    b2_opcode(b, opcode, wide, reg & 15, 0, rm & 15, false);
    b2_byte(b, 0xc0 | (reg & 7) << 3 | (rm & 7));
}

/// `behind` is the number of bytes that follow in the same instruction.
static void b2_rm(B2 *b, int opcode, int wide, int reg, B2At m, int behind, bool narrow)
{
    reg &= 15;
    if (m.base == B2_DATA) {
        b2_opcode(b, opcode, wide, reg, 0, 0, narrow);
        b2_byte(b, 5 | (reg & 7) << 3);
        const int64_t distance = b->is_final ? (int64_t)(b->data_home + m.at - (b->code_home + b->code_count + 4 + behind)) : 0;
        if (distance != (int32_t)distance)
            b->failed = true;
        b2_word(b, distance);
        return;
    }
    int index = m.index < 0 ? 0 : m.index, mode = m.at == 0 && (m.base & 7) != RBP ? 0 : m.at == (int8_t)m.at ? 1 : 2;
    b2_opcode(b, opcode, wide, reg, index, m.base, narrow);
    if (m.index >= 0 || (m.base & 7) == RSP) {
        b2_byte(b, mode << 6 | (reg & 7) << 3 | 4);
        b2_byte(b, (m.index < 0 ? 0 : __builtin_ctz(m.scale)) << 6 | (m.index < 0 ? 4 : index & 7) << 3 | (m.base & 7));
    } else {
        b2_byte(b, mode << 6 | (reg & 7) << 3 | (m.base & 7));
    }
    if (mode == 1)
        b2_byte(b, m.at);
    else if (mode == 2)
        b2_word(b, m.at);
}

static B2At b2_at(int base, int32_t at) { return (B2At){ .base = base, .index = B2_NO_INDEX, .scale = 1, .at = at }; }
static int32_t b2_spill_at(const B2 *b, int place) { return -(int32_t)(B2_KEPT_BYTES + b->frame_bytes + 8 * (place - B2_SPILL + 1)); }
static B2At b2_spill(const B2 *b, int place) { return b2_at(RBP, b2_spill_at(b, place)); }
static int32_t b2_stack_bytes(const B2 *b) { return (B2_KEPT_BYTES + b->frame_bytes + 8 * (b->spills + 32) + 15) & ~15; }
static B2At b2_save(const B2 *b, int r) { return b2_spill(b, B2_SPILL + b->spills + r); }

static void b2_put_number(B2 *b, int r, int64_t value)
{
    if (value == 0) {
        b2_rr(b, 0x31, 0, r, r);
    } else if ((uint64_t)value <= UINT32_MAX) {
        if (r >> 3)
            b2_byte(b, 0x41);
        b2_byte(b, 0xb8 | (r & 7));
        b2_word(b, value);
    } else if (value == (int32_t)value) {
        b2_rr(b, 0xc7, 1, 0, r);
        b2_word(b, value);
    } else {
        b2_byte(b, 0x48 | r >> 3);
        b2_byte(b, 0xb8 | (r & 7));
        b2_bytes(b, &value, 8);
    }
}

static void b2_move_register(B2 *b, int to, int from, bool wide)
{
    if (to == from)
        return;
    if (to < 16 && from < 16)
        b2_rr(b, 0x89, wide, from, to);
    else if (to >= 16 && from >= 16)
        b2_rr(b, 0x0f28, 0, to, from);
    else if (to >= 16)
        b2_rr(b, 0x660f6e, 1, to, from);
    else
        b2_rr(b, 0x660f7e, 1, from, to);
}

static void b2_put_fraction(B2 *b, int r, int64_t bits)
{
    if (!bits) {
        b2_rr(b, 0x0f57, 0, r, r);
        return;
    }
    b2_put_number(b, RAX, bits);
    b2_move_register(b, r, RAX, true);
}

static void b2_load_spill(B2 *b, int r, B2At m, bool wide)
{
    if (r >= 16)
        b2_rm(b, 0xf30f7e, 0, r, m, 0, false);
    else
        b2_rm(b, 0x8b, wide, r, m, 0, false);
}
static void b2_store_spill(B2 *b, B2At m, int r)
{
    if (r >= 16)
        b2_rm(b, 0x660fd6, 0, r, m, 0, false);
    else
        b2_rm(b, 0x89, 1, r, m, 0, false);
}

static inline int b2_type_of(const B2 *b, B2V v) { return v == B2_FRAME || b2_is_constant(v) ? B2_I64 : b2_class(&b->ops[v]); }

/// The register that holds `v`: its own, or `scratch` after it was read into it.
static int b2_in(B2 *b, B2V v, int scratch)
{
    if (v == B2_FRAME)
        return RBP;
    if (b2_is_constant(v)) {
        if (scratch >= 16)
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

/// Whether a constant fits into an instruction.
static bool b2_fits(const B2 *b, B2V v, bool wide, int32_t *value)
{
    if (!b2_is_constant(v))
        return false;
    int64_t whole = b2_value_of(b, v);
    *value = (int32_t)whole;
    return !wide || whole == (int32_t)whole;
}

static B2At b2_memory_of(B2 *b, const B2Op *op)
{
    B2At m = b2_at(0, op->d);
    if (b2_is_constant(op->a)) {
        const int64_t whole = (int64_t)((uint64_t)b2_value_of(b, op->a) + (int64_t)op->d);
        b2_put_number(b, RAX, whole);
        m.at = 0;
        m.base = RAX;
    } else {
        m.base = b2_in(b, op->a, RAX);
    }
    if (op->b) {
        m.index = b2_in(b, op->b, RCX);
        m.scale = op->scale;
    }
    return m;
}

enum { B2_TO_BLOCK, B2_TO_EXIT, B2_TO_TAIL, B2_TO_EPILOGUE };

static bool b2_is_near(int64_t distance) { return distance >= -120 && distance <= 120; }

/// A jump, `cc` is the number of the condition of the processor or -1. Where it goes is known from the round before.
static void b2_go(B2 *b, int cc, int kind, uint32_t to)
{
    uint32_t at = kind == B2_TO_BLOCK ? b->blocks[to].at : kind == B2_TO_EXIT ? b->exit_at[to] : kind == B2_TO_TAIL ? b->tail_at : b->epilogue_at;
    if (b->is_final && b2_is_near((int64_t)at - b->code_count)) {
        b2_byte(b, cc < 0 ? 0xeb : 0x70 | cc);
        b2_byte(b, 0);
        if (!B2_MORE(b, jump, b->jump_count + 1))
            return;
        b->jumps[b->jump_count][0] = b->code_count - 1;
        b->jumps[b->jump_count][1] = kind | 8;
        b->jumps[b->jump_count++][2] = to;
        return;
    }
    if (cc >= 0)
        b2_byte(b, 0x0f);
    b2_byte(b, cc < 0 ? 0xe9 : 0x80 | cc);
    b2_word(b, 0);
    if (!B2_MORE(b, jump, b->jump_count + 1))
        return;
    b->jumps[b->jump_count][0] = b->code_count - 4;
    b->jumps[b->jump_count][1] = kind;
    b->jumps[b->jump_count++][2] = to;
}

/// A call or a jump out of the code.
static void b2_go_out(B2 *b, int opcode, uintptr_t to)
{
    int64_t distance = (int64_t)(to - (b->code_home + b->code_count + 5));
    if (b->is_final && distance == (int32_t)distance) {
        b2_byte(b, opcode);
        b2_word(b, distance);
        return;
    }
    b2_put_number(b, RAX, to);
    b2_byte(b, 0xff);
    b2_byte(b, opcode == 0xe8 ? 0xd0 : 0xe0);
}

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
        b2_load_spill(b, XMM15, b2_spill(b, from), true);
        b2_store_spill(b, b2_spill(b, to), XMM15);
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
        int from = moves[0].from, kept = from < 16 || from >= B2_SPILL ? RAX : XMM14;
        b2_move_place(b, kept, from, true);
        for (int j = 0; j < left; j++)
            if (moves[j].from == from)
                moves[j].from = kept;
    }
    for (int i = 0; i < constant_count; i++) {
        int to = constants[i].to;
        if (constants[i].v == B2_FRAME) {
            b2_move_place(b, to, RBP, true);
            continue;
        }
        int64_t value = b2_value_of(b, constants[i].v);
        if (to < 16) {
            b2_put_number(b, to, value);
        } else if (to < B2_SPILL) {
            b2_put_fraction(b, to, value);
        } else if (value == (int32_t)value) {
            b2_rm(b, 0xc7, 1, 0, b2_spill(b, to), 4, false);
            b2_word(b, value);
        } else {
            b2_put_number(b, RAX, value);
            b2_store_spill(b, b2_spill(b, to), RAX);
        }
    }
}

static B2Move b2_move_to(const B2 *b, int to, B2V v)
{
    return (B2Move){ .to = to, .from = b2_is_constant(v) || v == B2_FRAME ? -1 : b->place[v], .v = v, .wide = b2_type_of(b, v) != B2_I32 };
}

static const uint8_t b2_condition[] = { [B2_EQ] = 4, [B2_NE] = 5, [B2_LT] = 0xc, [B2_GE] = 0xd, [B2_LE] = 0xe, [B2_GT] = 0xf, [B2_ULT] = 2, [B2_UGE] = 3, [B2_ULE] = 6, [B2_UGT] = 7 };

/// Compares, and gives the condition of the processor that then holds. For numbers with a fraction EQ and NE need a second question about the parity.
static int b2_compare(B2 *b, uint32_t i)
{
    const B2Op *op = &b->ops[i];
    int cc = op->cc;
    if (op->type == B2_F64) {
        B2V left = op->a, right = op->b;
        bool turned = cc == B2_LT || cc == B2_LE;
        if (turned)
            left = op->b, right = op->a;
        int l = b2_in(b, left, XMM14), r = b2_in(b, right, XMM15);
        b2_rr(b, 0x660f2e, 0, l, r);
        switch (cc) {
        case B2_LT: case B2_GT: return 7;
        case B2_LE: case B2_GE: return 3;
        case B2_EQ: return 4;
        default: return 5;
        }
    }
    bool wide = op->type == B2_I64;
    if (i > 2 && b->place[i - 1] == B2_FOLDED && op->a == i - 1) {
        const B2Op *load = &b->ops[i - 1];
        B2At m = b2_memory_of(b, load);
        int narrow = load->cc == B2_M8 ? 1 : load->cc == B2_M16 ? 2 : 0;
        int32_t value;
        if (b2_fits(b, op->b, wide, &value)) {
            bool is_short = value == (int8_t)value && narrow != 1;
            b2_rm(b, narrow == 1 ? 0x80 : narrow == 2 ? (is_short ? 0x660083 : 0x660081) : is_short ? 0x83 : 0x81, wide, 7, m, is_short || narrow == 1 ? 1 : narrow == 2 ? 2 : 4, false);
            if (is_short || narrow == 1)
                b2_byte(b, value);
            else if (narrow == 2)
                b2_bytes(b, &value, 2);
            else
                b2_word(b, value);
        } else {
            int r = b2_in(b, op->b, RDX);
            b2_rm(b, 0x39, wide, r, m, 0, false);
        }
        return b2_condition[cc];
    }
    int32_t value;
    if (b2_fits(b, op->b, wide, &value)) {
        bool is_short = value == (int8_t)value;
        if (!b2_is_constant(op->a) && op->a != B2_FRAME && b->place[op->a] >= B2_SPILL) {
            b2_rm(b, is_short ? 0x83 : 0x81, wide, 7, b2_spill(b, b->place[op->a]), is_short ? 1 : 4, false);
        } else {
            int l = b2_in(b, op->a, RAX);
            if (value == 0) {
                b2_rr(b, 0x85, wide, l, l);
                return b2_condition[cc];
            }
            b2_rr(b, is_short ? 0x83 : 0x81, wide, 7, l);
        }
        if (is_short)
            b2_byte(b, value);
        else
            b2_word(b, value);
        return b2_condition[cc];
    }
    int l = b2_in(b, op->a, RAX);
    if (!b2_is_constant(op->b) && op->b != B2_FRAME && b->place[op->b] >= B2_SPILL)
        b2_rm(b, 0x3b, wide, l, b2_spill(b, b->place[op->b]), 0, false);
    else
        b2_rr(b, 0x39, wide, b2_in(b, op->b, RCX), l);
    return b2_condition[cc];
}

static void b2_exit_if(B2 *b, int cc, uint32_t exit)
{
    b->exits[exit].is_used = true;
    b2_go(b, cc, B2_TO_EXIT, exit);
}

/// `to = left op right` for the operations that have one form for all.
static void b2_write_two(B2 *b, uint32_t i, int opcode, int extension, bool commutes)
{
    const B2Op *op = &b->ops[i];
    bool wide = op->type == B2_I64;
    B2V left = op->a, right = op->b;
    int to = b2_to(b, i, RAX);
    if (commutes && (b2_is_constant(left) || (!b2_is_constant(right) && right != B2_FRAME && b->place[right] == to)))
        left = op->b, right = op->a;
    int32_t value;
    if (b2_fits(b, right, wide, &value)) {
        int l = b2_in(b, left, to);
        b2_move_register(b, to, l, wide);
        b2_rr(b, value == (int8_t)value ? 0x83 : 0x81, wide, extension, to);
        if (value == (int8_t)value)
            b2_byte(b, value);
        else
            b2_word(b, value);
    } else {
        int r = b2_in(b, right, RCX), work = r == to ? RAX : to;
        b2_move_register(b, work, b2_in(b, left, work), wide);
        b2_rr(b, opcode, wide, r, work);
        b2_move_register(b, to, work, wide);
    }
    b2_out(b, i, to);
}

static void b2_write_shift(B2 *b, uint32_t i, int extension)
{
    const B2Op *op = &b->ops[i];
    bool wide = op->type == B2_I64;
    int to = b2_to(b, i, RAX);
    if (!b2_is_constant(op->b))
        b2_move_register(b, RCX, b2_in(b, op->b, RCX), false);
    b2_move_register(b, to, b2_in(b, op->a, to), wide);
    if (b2_is_constant(op->b)) {
        b2_rr(b, 0xc1, wide, extension, to);
        b2_byte(b, b2_value_of(b, op->b) & (wide ? 63 : 31));
    } else {
        b2_rr(b, 0xd3, wide, extension, to);
    }
    b2_out(b, i, to);
}

static void b2_write_fraction(B2 *b, uint32_t i, int opcode, bool commutes)
{
    const B2Op *op = &b->ops[i];
    int to = b2_to(b, i, XMM14), l = b2_in(b, op->a, XMM14), r = b2_in(b, op->b, XMM15);
    if (to == r && to != l) {
        if (commutes) {
            b2_rr(b, opcode, 0, to, l);
            b2_out(b, i, to);
            return;
        }
        b2_move_register(b, XMM15, r, true);
        r = XMM15;
    }
    b2_move_register(b, to, l, true);
    b2_rr(b, opcode, 0, to, r);
    b2_out(b, i, to);
}

static void b2_write_store(B2 *b, const B2Op *op)
{
    B2At m = b2_memory_of(b, op);
    bool wide = op->cc == B2_M64;
    assert(op->cc != B2_MF32);
    if (op->cc == B2_MF64) {
        if (b2_is_constant(op->c)) {
            int64_t bits = b2_value_of(b, op->c);
            if (bits == (int32_t)bits) {
                b2_rm(b, 0xc7, 1, 0, m, 4, false);
                b2_word(b, bits);
            } else {
                b2_put_number(b, RDX, bits);
                b2_rm(b, 0x89, 1, RDX, m, 0, false);
            }
            return;
        }
        b2_rm(b, 0x660fd6, 0, b2_in(b, op->c, XMM15), m, 0, false);
        return;
    }
    if (b2_is_constant(op->c) && (!wide || b2_value_of(b, op->c) == (int32_t)b2_value_of(b, op->c))) {
        int32_t value = b2_value_of(b, op->c);
        if (op->cc <= B2_M8S) {
            b2_rm(b, 0xc6, 0, 0, m, 1, false);
            b2_byte(b, value);
        } else if (op->cc <= B2_M16S) {
            b2_rm(b, 0x6600c7, 0, 0, m, 2, false);
            b2_bytes(b, &value, 2);
        } else {
            b2_rm(b, 0xc7, wide, 0, m, 4, false);
            b2_word(b, value);
        }
        return;
    }
    int r = b2_in(b, op->c, RDX);
    if (op->cc <= B2_M8S)
        b2_rm(b, 0x88, 0, r, m, 0, true);
    else if (op->cc <= B2_M16S)
        b2_rm(b, 0x660089, 0, r, m, 0, false);
    else
        b2_rm(b, 0x89, wide, r, m, 0, false);
}

static void b2_write_load(B2 *b, uint32_t i)
{
    static const int opcodes[] = { [B2_M8] = 0x0fb6, [B2_M8S] = 0x0fbe, [B2_M16] = 0x0fb7, [B2_M16S] = 0x0fbf, [B2_M32] = 0x8b, [B2_M32S] = 0x63, [B2_M64] = 0x8b, [B2_MF64] = 0xf30f7e, [B2_MF32] = 0xf30f5a };
    const B2Op *op = &b->ops[i];
    int to = b2_to(b, i, op->type == B2_F64 ? XMM14 : RAX);
    b2_rm(b, opcodes[op->cc], op->cc == B2_M64 || op->cc == B2_M32S, to, b2_memory_of(b, op), 0, false);
    b2_out(b, i, to);
}

static void b2_write_call(B2 *b, uint32_t i)
{
    const B2Op *op = &b->ops[i];
    B2Move moves[B2_ARGUMENTS];
    bool is_direct = b2_is_constant(op->a);
    for (int r = 0; r < 32; r++)
        if (b->saves[i] >> r & 1)
            b2_store_spill(b, b2_save(b, r), r);
    if (!is_direct)
        b2_move_register(b, R11, b2_in(b, op->a, R11), true);
    if (op->c > B2_ARGUMENTS) {
        b->failed = true;
        return;
    }
    for (uint32_t k = 0; k < op->c; k++)
        moves[k] = b2_move_to(b, b2_param_registers[k], b->args[op->b + k]);
    b2_move_all(b, moves, op->c);
    if (is_direct)
        b2_go_out(b, 0xe8, b2_value_of(b, op->a));
    else
        b2_rr(b, 0xff, 0, 2, R11);
    bool has_second = i + 1 < b->op_count && b->ops[i + 1].op == B2_RESULT2;
    if (has_second && b->place[i + 1] >= 0) {
        if (b->place[i + 1] < B2_SPILL)
            b2_move_register(b, b->place[i + 1], RDX, true);
        else
            b2_out(b, i + 1, RDX);
    }
    if (b->place[i] >= 0) {
        int from = op->type == B2_F64 ? XMM0 : RAX;
        if (op->type == B2_I32)
            b2_rr(b, 0x89, 0, RAX, RAX);
        if (b->place[i] < B2_SPILL)
            b2_move_register(b, b->place[i], from, true);
        else
            b2_out(b, i, from);
    }
    for (int r = 0; r < 32; r++)
        if (b->saves[i] >> r & 1)
            b2_load_spill(b, r, b2_save(b, r), true);
}

/// The jumps at the end of a block, `next` is the block that follows in the code.
static void b2_write_branch(B2 *b, uint32_t i, uint32_t next)
{
    const B2Op *op = &b->ops[i];
    int cc = b2_compare(b, i);
    if (op->type == B2_F64 && op->cc == B2_EQ) {
        b2_go(b, 0xa, B2_TO_BLOCK, op->d);
    } else if (op->type == B2_F64 && op->cc == B2_NE) {
        b2_go(b, 0xa, B2_TO_BLOCK, op->c);
    } else if (op->c == next) {
        b2_go(b, cc ^ 1, B2_TO_BLOCK, op->d);
        return;
    }
    b2_go(b, cc, B2_TO_BLOCK, op->c);
    if ((uint32_t)op->d != next)
        b2_go(b, -1, B2_TO_BLOCK, op->d);
}

static void b2_write_op(B2 *b, uint32_t i, uint32_t next)
{
    const B2Op *op = &b->ops[i];
    int to, r;
#ifdef B2_DOUBTS
    if (b2_can_exit(op) && op->op != B2_EXIT && b->exits[op->d].doubted_at) {
        static const uint8_t count[] = { 0x41, 0xff, 0x0b };
        B2Exit *exit = &b->exits[op->d];
        if (!exit->doubt) {
            static _Thread_local int32_t *room, left;
            if (!left)
                room = malloc((left = 4096) * sizeof(*room));
            exit->doubt = &room[--left];
            *exit->doubt = exit->doubted_at;
        }
        b2_put_number(b, R11, (int64_t)(uintptr_t)exit->doubt);
        b2_bytes(b, count, sizeof(count));
        b2_exit_if(b, 4, op->d);
    }
#endif
    switch (op->op) {
    case B2_NOP: case B2_PARAM: case B2_PHI: case B2_SET: case B2_RESULT2: break;
    case B2_ADD:
        if (!b2_is_constant(op->a) && op->type == B2_I64 && (!b2_is_constant(op->b) || b2_fits(b, op->b, true, &r))) {
            to = b2_to(b, i, RAX);
            B2At m = b2_at(b2_in(b, op->a, RAX), 0);
            if (b2_is_constant(op->b)) {
                m.at = b2_value_of(b, op->b);
            } else {
                m.index = b2_in(b, op->b, RCX);
                m.scale = 1;
            }
            b2_rm(b, 0x8d, 1, to, m, 0, false);
            b2_out(b, i, to);
            break;
        }
        b2_write_two(b, i, 0x01, 0, true);
        break;
    case B2_SUB: b2_write_two(b, i, 0x29, 5, false); break;
    case B2_AND: b2_write_two(b, i, 0x21, 4, true); break;
    case B2_OR: b2_write_two(b, i, 0x09, 1, true); break;
    case B2_XOR: b2_write_two(b, i, 0x31, 6, true); break;
    case B2_ADDO: b2_write_two(b, i, 0x01, 0, true); b2_exit_if(b, 0, op->d); break;
    case B2_SUBO: b2_write_two(b, i, 0x29, 5, false); b2_exit_if(b, 0, op->d); break;
    case B2_MUL: case B2_MULO: {
        bool wide = op->type == B2_I64;
        to = b2_to(b, i, RAX);
        int left = b2_in(b, op->a, RCX), right = b2_in(b, op->b, RDX);
        b2_move_register(b, RAX, left, wide);
        b2_rr(b, 0x0faf, wide, RAX, right);
        b2_move_register(b, to, RAX, wide);
        b2_out(b, i, to);
        if (op->op == B2_MULO)
            b2_exit_if(b, 0, op->d);
        break;
    }
    case B2_SHL: b2_write_shift(b, i, 4); break;
    case B2_SHR: b2_write_shift(b, i, 5); break;
    case B2_SAR: b2_write_shift(b, i, 7); break;
    case B2_NEG: case B2_NOT:
        to = b2_to(b, i, RAX);
        b2_move_register(b, to, b2_in(b, op->a, to), op->type == B2_I64);
        b2_rr(b, 0xf7, op->type == B2_I64, op->op == B2_NEG ? 3 : 2, to);
        b2_out(b, i, to);
        break;
    case B2_DIV: case B2_MOD:
        r = b2_in(b, op->b, RCX);
        b2_move_register(b, RAX, b2_in(b, op->a, RAX), op->type == B2_I64);
        if (op->type == B2_I64)
            b2_byte(b, 0x48);
        b2_byte(b, 0x99);
        b2_rr(b, 0xf7, op->type == B2_I64, 7, r);
        r = op->op == B2_DIV ? RAX : RDX;
        to = b2_to(b, i, r);
        b2_move_register(b, to, r, op->type == B2_I64);
        b2_out(b, i, to);
        break;
    case B2_FADD: b2_write_fraction(b, i, 0xf20f58, true); break;
    case B2_FSUB: b2_write_fraction(b, i, 0xf20f5c, false); break;
    case B2_FMUL: b2_write_fraction(b, i, 0xf20f59, true); break;
    case B2_FDIV: b2_write_fraction(b, i, 0xf20f5e, false); break;
    case B2_FNEG:
        to = b2_to(b, i, XMM14);
        b2_put_fraction(b, XMM15, INT64_MIN);
        b2_move_register(b, XMM14, b2_in(b, op->a, XMM14), true);
        b2_rr(b, 0x0f57, 0, XMM14, XMM15);
        b2_move_register(b, to, XMM14, true);
        b2_out(b, i, to);
        break;
    case B2_FSQRT:
        to = b2_to(b, i, XMM14);
        b2_rr(b, 0xf20f51, 0, to, b2_in(b, op->a, XMM14));
        b2_out(b, i, to);
        break;
    case B2_I2F:
        to = b2_to(b, i, XMM14);
        r = b2_in(b, op->a, RAX);
        b2_rr(b, 0x0f57, 0, to, to);
        b2_rr(b, 0xf20f2a, 0, to, r);
        b2_out(b, i, to);
        break;
    case B2_F2I:
        r = b2_in(b, op->a, XMM14);
        b2_rr(b, 0xf20f2c, 0, RAX, r);
        b2_rr(b, 0x0f57, 0, XMM15, XMM15);
        b2_rr(b, 0xf20f2a, 0, XMM15, RAX);
        b2_rr(b, 0x660f7e, 1, XMM15, RCX);
        b2_rr(b, 0x660f7e, 1, r, RDX);
        b2_rr(b, 0x39, 1, RCX, RDX);
        b2_exit_if(b, 5, op->d);
        to = b2_to(b, i, RAX);
        b2_move_register(b, to, RAX, false);
        b2_out(b, i, to);
        break;
    case B2_F2B:
        to = b2_to(b, i, RAX);
        b2_move_register(b, to, b2_in(b, op->a, XMM14), true);
        b2_out(b, i, to);
        break;
    case B2_B2F:
        to = b2_to(b, i, XMM14);
        b2_move_register(b, to, b2_in(b, op->a, RAX), true);
        b2_out(b, i, to);
        break;
    case B2_ZEXT:
        to = b2_to(b, i, RAX);
        b2_move_register(b, to, b2_in(b, op->a, to), true);
        b2_out(b, i, to);
        break;
    case B2_LOW:
        to = b2_to(b, i, RAX);
        b2_rr(b, 0x89, 0, b2_in(b, op->a, RAX), to);
        b2_out(b, i, to);
        break;
    case B2_SEXT:
        to = b2_to(b, i, RAX);
        b2_rr(b, 0x63, 1, to, b2_in(b, op->a, RAX));
        b2_out(b, i, to);
        break;
    case B2_LD:
        if (b->place[i] != B2_FOLDED)
            b2_write_load(b, i);
        break;
    case B2_ST: b2_write_store(b, op); break;
    case B2_LDD:
        to = b2_to(b, i, RAX);
        b2_rm(b, 0x8b, 1, to, (B2At){ .base = B2_DATA, .at = op->d }, 0, false);
        b2_out(b, i, to);
        break;
    case B2_WHERE:
        to = b2_to(b, i, RAX);
        b2_rm(b, 0x8d, 1, to, (B2At){ .base = B2_DATA, .at = op->d }, 0, false);
        b2_out(b, i, to);
        break;
    case B2_BOTTOM:
        to = b2_to(b, i, RAX);
        b2_rm(b, 0x8d, 1, to, b2_at(RBP, -b2_stack_bytes(b) - op->d), 0, false);
        b2_out(b, i, to);
        break;
    case B2_LEA:
        to = b2_to(b, i, RAX);
        b2_rm(b, 0x8d, 1, to, b2_memory_of(b, op), 0, false);
        b2_out(b, i, to);
        break;
    case B2_ADDM: {
        int32_t value = b2_value_of(b, op->c);
        b2_rm(b, value == 1 ? 0xff : 0x81, 0, 0, b2_memory_of(b, op), value == 1 ? 0 : 4, false);
        if (value != 1)
            b2_word(b, value);
        break;
    }
    case B2_SETC: {
        int cc = b2_compare(b, i);
        to = b2_to(b, i, RAX);
        b2_opcode(b, 0x0f90 | cc, 0, 0, 0, RAX, false);
        b2_byte(b, 0xc0 | RAX);
        if (op->type == B2_F64 && (op->cc == B2_EQ || op->cc == B2_NE)) {
            b2_opcode(b, op->cc == B2_EQ ? 0x0f9b : 0x0f9a, 0, 0, 0, RCX, false);
            b2_byte(b, 0xc0 | RCX);
            b2_byte(b, op->cc == B2_EQ ? 0x20 : 0x08);
            b2_byte(b, 0xc8);
        }
        b2_rr(b, 0x0fb6, 0, to, RAX);
        b2_out(b, i, to);
        break;
    }
    case B2_CALL: b2_write_call(b, i); break;
    case B2_GUARD: {
        int cc = b2_compare(b, i);
        if (op->type == B2_F64 && op->cc == B2_EQ)
            b2_exit_if(b, 0xa, op->d);
        if (op->type == B2_F64 && op->cc == B2_NE) {
            b2_byte(b, 0x7a);
            b2_byte(b, 6);
            b->exits[op->d].is_used = true;
            b2_byte(b, 0x0f);
            b2_byte(b, 0x84);
            b2_word(b, 0);
            if (B2_MORE(b, jump, b->jump_count + 1)) {
                b->jumps[b->jump_count][0] = b->code_count - 4;
                b->jumps[b->jump_count][1] = B2_TO_EXIT;
                b->jumps[b->jump_count++][2] = op->d;
            }
            b->exits[op->d].behind = b->code_count;
            break;
        }
        b2_exit_if(b, cc ^ 1, op->d);
        b->exits[op->d].behind = b->code_count;
        break;
    }
    case B2_JMP:
        if ((uint32_t)op->d != next)
            b2_go(b, -1, B2_TO_BLOCK, op->d);
        break;
    case B2_BR: b2_write_branch(b, i, next); break;
    case B2_BRDEC:
        b2_rm(b, 0x83, 0, 5, b2_at(b2_in(b, op->a, RAX), op->b), 1, false);
        b2_byte(b, 1);
        if (op->c == next) {
            b2_go(b, 0xf, B2_TO_BLOCK, op->d);
        } else {
            b2_go(b, 0xe, B2_TO_BLOCK, op->c);
            if ((uint32_t)op->d != next)
                b2_go(b, -1, B2_TO_BLOCK, op->d);
        }
        break;
    case B2_RET: {
        B2Move moves[2] = { b2_move_to(b, RAX, op->a), b2_move_to(b, RDX, op->b) };
        b2_move_all(b, moves, 2);
        b2_go(b, -1, B2_TO_EPILOGUE, 0);
        break;
    }
    case B2_EXIT: b2_exit_if(b, -1, op->d); break;
    default: abort();
    }
}

static void b2_write_kept(B2 *b, bool stores)
{
    static const uint8_t kept[] = { RBX, R12, R13, R14, R15 };
    for (int i = 0; i < countof(kept); i++)
        if (b->used >> kept[i] & 1)
            b2_rm(b, stores ? 0x89 : 0x8b, 1, kept[i], b2_at(RBP, -8 * (i + 1)), 0, false);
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

/// One round of writing. The first one finds out how long everything is, the second one knows where it lies.
static void b2_write_all(B2 *b)
{
    static const uint8_t begin[] = { 0x55, 0x48, 0x89, 0xe5, 0x48, 0x81, 0xec };
    b->code_count = b->jump_count = 0;
    b2_bytes(b, begin, sizeof(begin));
    b2_word(b, b2_stack_bytes(b));
    b2_write_kept(b, true);
    for (uint32_t k = 0; k < b->order_count; k++)
        b2_write_block(b, b->order[k], k + 1 < b->order_count ? b->order[k + 1] : UINT32_MAX);
    b->epilogue_at = b->code_count;
    b2_write_kept(b, false);
    b2_byte(b, 0xc9);
    b2_byte(b, 0xc3);
    b->tail_at = b->code_count;
    b2_put_number(b, R11, b->is_final ? (int64_t)(uintptr_t)b->owner : INT64_MIN);
    static const uint8_t where[] = { 0x48, 0x8d, 0x0d }, keep[] = { 0x41, 0x53, 0x50 };
    b2_bytes(b, where, sizeof(where));
    b2_word(b, b->is_final ? (int32_t)b->epilogue_at - (int32_t)(b->code_count + 4) : 0);
    b2_bytes(b, keep, sizeof(keep));
    b2_go_out(b, 0xe9, (uintptr_t)b2_exit_thunk);
    for (uint32_t k = 0; k < b->exit_count; k++) {
        if (!b->exits[k].is_used)
            continue;
        b->exit_at[k] = b->code_count;
        b2_byte(b, 0xb8);
        b2_word(b, k);
        b2_go(b, -1, B2_TO_TAIL, 0);
    }
    for (uint32_t k = 0; k < b->jump_count && !b->failed; k++) {
        uint32_t at = b->jumps[k][0], kind = b->jumps[k][1], to = b->jumps[k][2];
        uint32_t goal = (kind & 7) == B2_TO_BLOCK ? b->blocks[to].at : (kind & 7) == B2_TO_EXIT ? b->exit_at[to] : (kind & 7) == B2_TO_TAIL ? b->tail_at : b->epilogue_at;
        if (kind & 8) {
            int32_t distance = (int32_t)(goal - (at + 1));
            assert(distance == (int8_t)distance);
            b->code[at] = distance;
        } else {
            put_u32(b->code + at, goal - (at + 4));
        }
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
/// data is further away than 2 GB.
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

#ifdef __APPLE__
#define B2_NAME_OF(x) "_" #x
#else
#define B2_NAME_OF(x) #x
#endif

/// On the stack lie the number of the exit and the owner of the code, and rcx is where the code ends. Everything else is as the guard has left it.
__attribute__((naked, used)) void b2_exit_thunk(void)
{
    __asm__(
        "pushq %rcx\n subq $248, %rsp\n"
        "movq %rbx, 24(%rsp)\n movq %rsi, 48(%rsp)\n movq %rdi, 56(%rsp)\n movq %r8, 64(%rsp)\n movq %r9, 72(%rsp)\n movq %r10, 80(%rsp)\n"
        "movq %r12, 96(%rsp)\n movq %r13, 104(%rsp)\n movq %r14, 112(%rsp)\n movq %r15, 120(%rsp)\n"
        "movq %xmm0, 128(%rsp)\n movq %xmm1, 136(%rsp)\n movq %xmm2, 144(%rsp)\n movq %xmm3, 152(%rsp)\n movq %xmm4, 160(%rsp)\n"
        "movq %xmm5, 168(%rsp)\n movq %xmm6, 176(%rsp)\n movq %xmm7, 184(%rsp)\n movq %xmm8, 192(%rsp)\n movq %xmm9, 200(%rsp)\n"
        "movq %xmm10, 208(%rsp)\n movq %xmm11, 216(%rsp)\n movq %xmm12, 224(%rsp)\n movq %xmm13, 232(%rsp)\n"
        "movq $0, 32(%rsp)\n movq %rsp, %rdi\n movq 264(%rsp), %rsi\n movl 256(%rsp), %edx\n movq %rbp, %rcx\n"
        "call " B2_NAME_OF(b2_take_exit) "\n movq 32(%rsp), %rcx\n testq %rcx, %rcx\n jnz 1f\n movq 248(%rsp), %rcx\n jmpq *%rcx\n"
        "1: movq 24(%rsp), %rbx\n movq 48(%rsp), %rsi\n movq 56(%rsp), %rdi\n movq 64(%rsp), %r8\n movq 72(%rsp), %r9\n movq 80(%rsp), %r10\n"
        "movq 96(%rsp), %r12\n movq 104(%rsp), %r13\n movq 112(%rsp), %r14\n movq 120(%rsp), %r15\n"
        "movq 128(%rsp), %xmm0\n movq 136(%rsp), %xmm1\n movq 144(%rsp), %xmm2\n movq 152(%rsp), %xmm3\n movq 160(%rsp), %xmm4\n"
        "movq 168(%rsp), %xmm5\n movq 176(%rsp), %xmm6\n movq 184(%rsp), %xmm7\n movq 192(%rsp), %xmm8\n movq 200(%rsp), %xmm9\n"
        "movq 208(%rsp), %xmm10\n movq 216(%rsp), %xmm11\n movq 224(%rsp), %xmm12\n movq 232(%rsp), %xmm13\n"
        "addq $272, %rsp\n jmpq *%rcx\n");
}
