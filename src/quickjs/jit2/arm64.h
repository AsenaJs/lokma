/// Writes machine code for arm64. A place is one of 16 registers for whole numbers, x0 to x5 and x19 to x28, or of 16 for numbers with a fraction,
/// d0 to d7, d16 to d19 and d8 to d11. x9 to x17, d30 and d31 belong to the writer, x18 to the system. The code is a function of the convention of the
/// system: Linux and macOS agree in all that is used here.
///
///     x29 + 8       the address behind the call
///     x29           the frame of the caller
///     x29 - 112     registers of the caller that the code uses, each at its own place
///     - frame_bytes the frame of the one who asks, B2_FRAME is its end
///                   spilled values, 8 bytes each, then the registers that a call on a rare way keeps
///     sp
///
/// The stack pointer stays where the beginning has put it, and everything below x29 is addressed from there: a distance upwards reaches 32 KB in one
/// instruction, one downwards 256 bytes.

/// Places have the numbers from 0 to 31. A register that is no place has its own number below zero, and one for numbers with a fraction 32 less.
enum { X9 = -9, X10 = -10, X11 = -11, X14 = -14, X15 = -15, X16 = -16, X17 = -17, X29 = -29, X30 = -30, SP = -31, ZERO = -31, D30 = -62, D31 = -63 };

#define B2_SURVIVES 0xf000ffc0u
#define B2_REGISTERS 0xffffu
#define B2_FLOATS 0xffff
#define B2_KEPT_BYTES 112
enum { B2_FRAME_REGISTER = X29, B2_SPARE = X9, B2_SPARE_FLOAT = D30, B2_PASSING = D31 };
/// Where an exit goes on, behind its registers (b2_take_exit).
enum { B2_GOES_ON = 32 };
enum { B2_ARGUMENTS = 6 };
static const uint8_t b2_param_registers[B2_ARGUMENTS] = { 0, 1, 2, 3, 4, 5 };

#include "registers.h"
#include "verify.h"
#include "write.h"

/// The number that a register has in an instruction.
static uint32_t b2_number_of(int r)
{
    static const uint8_t numbers[] = { 0, 1, 2, 3, 4, 5, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 8, 9, 10, 11 };
    return r >= 0 ? numbers[r] : -r & 31;
}
static bool b2_is_float(int r) { return r >= 16 || r <= -32; }

#define B2_WIDE(wide) ((uint32_t)!!(wide) << 31)
/// The bit with which a sum also says whether it was too large, below zero or zero.
#define B2_FLAGS 0x20000000u

/// Conditions of the processor. One and the next differ only in that the second is the opposite of the first.
enum { B2_IF_EQ, B2_IF_NE, B2_IF_HS, B2_IF_LO, B2_IF_MI, B2_IF_PL, B2_IF_VS, B2_IF_VC, B2_IF_HI, B2_IF_LS, B2_IF_GE, B2_IF_LT, B2_IF_GT, B2_IF_LE };

static void b2_rrr(B2 *b, uint32_t opcode, int to, int left, int right)
{
    b2_word(b, opcode | b2_number_of(right) << 16 | b2_number_of(left) << 5 | b2_number_of(to));
}
static void b2_rr(B2 *b, uint32_t opcode, int to, int from) { b2_word(b, opcode | b2_number_of(from) << 5 | b2_number_of(to)); }

/// The twelve bits of a number that is a pattern repeated over the whole register, the pattern a row of ones turned around. -1 if it is none.
static int b2_pattern_of(uint64_t value, bool wide)
{
    if (!wide)
        value = (uint32_t)value | value << 32;
    if (!value || !~value)
        return -1;
    int size = 64;
    while (size > 2 && (value >> (size / 2) & ((1ull << (size / 2)) - 1)) == (value & ((1ull << (size / 2)) - 1)))
        size /= 2;
    uint64_t mask = size == 64 ? ~0ull : (1ull << size) - 1, one = value & mask;
    int ones = __builtin_popcountll(one);
    for (int turned = 0; turned < size; turned++) {
        uint64_t back = turned ? ((one << turned) | (one >> (size - turned))) & mask : one;
        if (back == (1ull << ones) - 1)
            return (size == 64) << 12 | turned << 6 | ((-size * 2 & 63) | (ones - 1));
    }
    return -1;
}

static void b2_put_number(B2 *b, int r, int64_t value)
{
    uint64_t left = value;
    int zeros = 0, ones = 0, pattern;
    for (int i = 0; i < 4; i++) {
        zeros += (left >> 16 * i & 0xffff) == 0;
        ones += (left >> 16 * i & 0xffff) == 0xffff;
    }
    const uint32_t to = b2_number_of(r);
    const int most = zeros > ones ? zeros : ones;
    if (most < 3 && (pattern = b2_pattern_of(left, true)) >= 0) {
        b2_word(b, 0xb2000000 | pattern << 10 | 31 << 5 | to);
        return;
    }
    if (most < 2 && b->is_final) {
        const int64_t pages = (int64_t)(left >> 12) - (int64_t)((b->code_home + b->code_count) >> 12);
        if (pages >= -(1 << 20) && pages < 1 << 20) {
            b2_word(b, 0x90000000 | (pages & 3) << 29 | (pages >> 2 & 0x7ffff) << 5 | to);
            if (left & 0xfff)
                b2_word(b, 0x91000000 | (left & 0xfff) << 10 | to << 5 | to);
            return;
        }
    }
    const uint32_t usual = ones > zeros ? 0xffff : 0;
    bool is_begun = false;
    for (int i = 0; i < 4; i++) {
        uint32_t part = left >> 16 * i & 0xffff;
        if (part == usual && (is_begun || i < 3))
            continue;
        b2_word(b, (is_begun ? 0xf2800000 : usual ? 0x92800000 : 0xd2800000) | i << 21 | (is_begun || !usual ? part : part ^ 0xffff) << 5 | to);
        is_begun = true;
    }
}

static void b2_move_register(B2 *b, int to, int from, bool wide)
{
    if (to == from)
        return;
    if (!b2_is_float(to) && !b2_is_float(from))
        b2_rrr(b, 0x2a000000 | B2_WIDE(wide), to, ZERO, from);
    else
        b2_rr(b, b2_is_float(to) && b2_is_float(from) ? 0x1e604000 : b2_is_float(to) ? 0x9e670000 : 0x9e660000, to, from);
}

/// `to = from + value`. x16 is for a number that no instruction holds.
static void b2_add_number(B2 *b, int to, int from, int64_t value)
{
    uint64_t size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    const uint32_t opcode = value < 0 ? 0xd1000000 : 0x91000000;
    if (size >> 24) {
        b2_put_number(b, X16, value);
        b2_rrr(b, 0x8b206000, to, from, X16);
        return;
    }
    if (size >> 12) {
        b2_rr(b, opcode | 1 << 22 | (uint32_t)(size >> 12) << 10, to, from);
        from = to;
    }
    if ((size & 0xfff) || (to != from && !(size >> 12)))
        b2_rr(b, opcode | (uint32_t)(size & 0xfff) << 10, to, from);
}

/// `adrp`: the page of `goal`, which reaches 4 GB. In the first round nobody knows where it lies.
static void b2_put_page(B2 *b, int to, uintptr_t goal)
{
    const int64_t pages = b->is_final ? (int64_t)(goal >> 12) - (int64_t)((b->code_home + b->code_count) >> 12) : 0;
    if (pages < -(1 << 20) || pages >= 1 << 20)
        b->failed = true;
    b2_word(b, 0x90000000 | (uint32_t)(pages & 3) << 29 | (uint32_t)(pages >> 2 & 0x7ffff) << 5 | b2_number_of(to));
}

/// Reads or writes 1 << `width` bytes. `opcode` is the instruction with a distance of twelve bits, less the width. x16 and x17 are for addresses
/// that no instruction holds.
static void b2_memory(B2 *b, uint32_t opcode, int width, int r, B2At m)
{
    int64_t at = m.at;
    int base = m.base;
    opcode |= (uint32_t)width << 30;
    if (base == B2_DATA) {
        const uintptr_t goal = b->data_home + at;
        b2_put_page(b, X16, goal);
        assert(!b->is_final || !(goal & ((1u << width) - 1)));
        b2_rr(b, opcode | (b->is_final ? (goal & 0xfff) >> width : 0) << 10, r, X16);
        return;
    }
    if (base == X29) {
        base = SP;
        at += b2_stack_bytes(b);
    }
    if (m.index != B2_NO_INDEX) {
        const int scale = __builtin_ctz(m.scale);
        if (!at && (!scale || scale == width)) {
            b2_rrr(b, (opcode & ~0x01000000u) | 0x00206800 | (scale ? 1 << 12 : 0), r, base, m.index);
            return;
        }
        b2_rrr(b, 0x8b206000 | scale << 10, X16, base, m.index);
        base = X16;
    }
    if (at >= 0 && !(at & ((1 << width) - 1)) && at >> width < 4096) {
        b2_rr(b, opcode | (uint32_t)(at >> width) << 10, r, base);
    } else if (at >= -256 && at < 256) {
        b2_rr(b, (opcode & ~0x01000000u) | (at & 0x1ff) << 12, r, base);
    } else {
        const int far = base == X16 ? X17 : X16;
        b2_put_number(b, far, at);
        b2_rrr(b, (opcode & ~0x01000000u) | 0x00206800, r, base, far);
    }
}

enum { B2_STORES = 0x39000000, B2_LOADS = 0x39400000, B2_LOADS_SIGN = 0x39800000, B2_STORES_FLOAT = 0x3d000000, B2_LOADS_FLOAT = 0x3d400000 };

static void b2_load_spill(B2 *b, int r, B2At m, bool wide) { b2_memory(b, b2_is_float(r) ? B2_LOADS_FLOAT : B2_LOADS, wide || b2_is_float(r) ? 3 : 2, r, m); }
static void b2_store_spill(B2 *b, B2At m, int r) { b2_memory(b, b2_is_float(r) ? B2_STORES_FLOAT : B2_STORES, 3, r, m); }
static void b2_put_into_spill(B2 *b, B2At m, int64_t value)
{
    if (value)
        b2_put_number(b, X9, value);
    b2_store_spill(b, m, value ? X9 : ZERO);
}

static void b2_put_fraction(B2 *b, int r, int64_t bits)
{
    const uint64_t left = bits, exponent = left >> 54 & 0x1ff;
    if (!bits) {
        b2_word(b, 0x2f00e400 | b2_number_of(r));
    } else if (!(left << 16) && (exponent == 0x100 || exponent == 0x0ff)) {
        b2_word(b, 0x1e601000 | (uint32_t)((left >> 63) << 7 | (exponent == 0x0ff) << 6 | (left >> 48 & 0x3f)) << 13 | b2_number_of(r));
    } else {
        b2_put_number(b, X9, bits);
        b2_move_register(b, r, X9, true);
    }
}

/// The number that a constant is for an operation of this width.
static bool b2_known(const B2 *b, B2V v, bool wide, int64_t *value)
{
    if (!b2_is_constant(v))
        return false;
    *value = wide ? b2_value_of(b, v) : (int32_t)b2_value_of(b, v);
    return true;
}
/// Whether an addition or a comparison holds it: twelve bits, or twelve in front of twelve zeros. The sign is a matter of the instruction.
static bool b2_is_short(int64_t value)
{
    uint64_t size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    return size < 4096 || (!(size & 0xfff) && size < 1 << 24);
}
/// `to = left + value`, or `left - value`. `opcode` has the width and whether the flags are wanted.
static void b2_add_short(B2 *b, uint32_t opcode, bool subtracts, int to, int left, int64_t value)
{
    const uint32_t size = value < 0 ? -value : value;
    b2_rr(b, 0x11000000 | opcode | (uint32_t)(subtracts != (value < 0)) << 30 | (size < 4096 ? size : 1 << 12 | size >> 12) << 10, to, left);
}

static B2At b2_memory_of(B2 *b, const B2Op *op)
{
    B2At m = b2_at(X9, op->d);
    if (b2_is_constant(op->a)) {
        b2_put_number(b, X9, (int64_t)((uint64_t)b2_value_of(b, op->a) + (int64_t)op->d));
        m.at = 0;
    } else {
        m.base = b2_in(b, op->a, X9);
    }
    if (op->b) {
        m.index = b2_in(b, op->b, X10);
        m.scale = op->scale;
    }
    return m;
}

/// The address itself.
static void b2_put_address(B2 *b, int to, B2At m)
{
    if (m.base == B2_DATA) {
        const uintptr_t goal = b->data_home + m.at;
        b2_put_page(b, to, goal);
        b2_rr(b, 0x91000000 | (b->is_final ? goal & 0xfff : 0) << 10, to, to);
        return;
    }
    int64_t at = m.at;
    int base = m.base;
    if (base == X29) {
        base = SP;
        at += b2_stack_bytes(b);
    }
    if (m.index != B2_NO_INDEX) {
        const int work = at ? X16 : to;
        b2_rrr(b, 0x8b206000 | (uint32_t)__builtin_ctz(m.scale) << 10, work, base, m.index);
        if (!at)
            return;
        base = work;
        if ((at < 0 ? -at : at) >> 24) {
            b2_put_number(b, X17, at);
            b2_rrr(b, 0x8b000000, to, base, X17);
            return;
        }
    }
    b2_add_number(b, to, base, at);
}

/// Jumps: always, with a condition, and if a register is or is not zero.
enum { B2_ALWAYS = 0x14000000, B2_IF = 0x54000000, B2_IF_ZERO = 0x34000000, B2_IF_NOT_ZERO = 0x35000000 };
/// How long code may be whose jumps with a condition reach everything in it. A test makes it 0, then all code is long.
#ifndef B2_NEAR_BYTES
#define B2_NEAR_BYTES ((1 << 20) - 4096)
#endif

static bool b2_is_always(uint32_t jump) { return (jump & 0x7c000000) == B2_ALWAYS; }
static uint32_t b2_opposite(uint32_t jump) { return (jump & 0xff000000) == B2_IF ? jump ^ 1 : jump ^ 0x01000000; }

/// A jump whose goal is written into it at the end of the round. In long code one with a condition jumps over one without.
static void b2_go(B2 *b, uint32_t jump, int kind, uint32_t to)
{
    if (b->is_long && !b2_is_always(jump)) {
        b2_word(b, b2_opposite(jump) | 2 << 5);
        jump = B2_ALWAYS;
    }
    b2_word(b, jump);
    if (!B2_MORE(b, jump, b->jump_count + 1))
        return;
    b->jumps[b->jump_count][0] = b->code_count - 4;
    b->jumps[b->jump_count][1] = kind;
    b->jumps[b->jump_count++][2] = to;
}

/// A call or a jump out of the code. x16 is for one that is too far.
static void b2_go_out(B2 *b, bool returns, uintptr_t to)
{
    const int64_t distance = (int64_t)(to - (b->code_home + b->code_count)) >> 2;
    if (b->is_final && distance >= -(1 << 25) && distance < 1 << 25) {
        b2_word(b, (returns ? 0x94000000 : 0x14000000) | (distance & 0x3ffffff));
        return;
    }
    b2_put_number(b, X16, to);
    b2_word(b, (returns ? 0xd63f0000 : 0xd61f0000) | b2_number_of(X16) << 5);
}

/// Compares, and gives the jump that is taken if the answer is yes. After one of numbers with a fraction, of which one is none, the conditions MI, LS, GT
/// and GE do not hold, and NE does.
static uint32_t b2_compare(B2 *b, uint32_t i, bool wants_flags)
{
    static const uint8_t whole[] = { [B2_EQ] = B2_IF_EQ, [B2_NE] = B2_IF_NE, [B2_LT] = B2_IF_LT, [B2_GE] = B2_IF_GE, [B2_LE] = B2_IF_LE, [B2_GT] = B2_IF_GT, [B2_ULT] = B2_IF_LO, [B2_UGE] = B2_IF_HS, [B2_ULE] = B2_IF_LS, [B2_UGT] = B2_IF_HI };
    static const uint8_t fraction[] = { [B2_EQ] = B2_IF_EQ, [B2_NE] = B2_IF_NE, [B2_LT] = B2_IF_MI, [B2_GE] = B2_IF_GE, [B2_LE] = B2_IF_LS, [B2_GT] = B2_IF_GT };
    const B2Op *op = &b->ops[i];
    int64_t value;
    int left;
    if (op->type == B2_F64) {
        assert(op->cc <= B2_GT);
        left = b2_in(b, op->a, D30);
        if (b2_known(b, op->b, true, &value) && !value)
            b2_rrr(b, 0x1e602008, 0, left, 0);
        else
            b2_rrr(b, 0x1e602000, 0, left, b2_in(b, op->b, D31));
        return B2_IF | fraction[op->cc];
    }
    const bool wide = op->type == B2_I64;
    if (i > 2 && b->place[i - 1] == B2_FOLDED && op->a == i - 1) {
        const B2Op *load = &b->ops[i - 1];
        left = X9;
        b2_memory(b, B2_LOADS, load->cc == B2_M8 ? 0 : load->cc == B2_M16 ? 1 : wide ? 3 : 2, left, b2_memory_of(b, load));
    } else {
        left = b2_in(b, op->a, X9);
    }
    if (b2_known(b, op->b, wide, &value)) {
        if (!value && op->cc <= B2_NE && !wants_flags)
            return (op->cc == B2_EQ ? B2_IF_ZERO : B2_IF_NOT_ZERO) | B2_WIDE(wide) | b2_number_of(left);
        if (b2_is_short(value)) {
            b2_add_short(b, B2_FLAGS | B2_WIDE(wide), true, ZERO, left, value);
            return B2_IF | whole[op->cc];
        }
    }
    b2_rrr(b, 0x6b000000 | B2_WIDE(wide), ZERO, left, b2_in(b, op->b, X10));
    return B2_IF | whole[op->cc];
}

static void b2_exit_if(B2 *b, uint32_t jump, uint32_t exit)
{
    b->exits[exit].is_used = true;
    b2_go(b, jump, B2_TO_EXIT, exit);
}

/// `to = left + right`, or `left - right`. `flags` is B2_FLAGS or 0.
static void b2_write_sum(B2 *b, uint32_t i, bool subtracts, uint32_t flags)
{
    const B2Op *op = &b->ops[i];
    const bool wide = op->type == B2_I64;
    B2V left = op->a, right = op->b;
    int64_t value;
    int to = b2_to(b, i, X9);
    if (!subtracts && b2_is_constant(left))
        left = op->b, right = op->a;
    if (left == B2_FRAME && b2_known(b, right, true, &value))
        b2_put_address(b, to, b2_at(X29, subtracts ? -value : value));
    else if (b2_known(b, right, wide, &value) && b2_is_short(value))
        b2_add_short(b, flags | B2_WIDE(wide), subtracts, to, b2_in(b, left, X9), value);
    else
        b2_rrr(b, (subtracts ? 0x4b000000 : 0x0b000000) | flags | B2_WIDE(wide), to, b2_in(b, left, X9), b2_in(b, right, X10));
    b2_out(b, i, to);
}

static void b2_write_bits(B2 *b, uint32_t i, uint32_t opcode, uint32_t with_number)
{
    const B2Op *op = &b->ops[i];
    const bool wide = op->type == B2_I64;
    B2V left = op->a, right = op->b;
    int64_t value;
    int to = b2_to(b, i, X9), pattern;
    if (b2_is_constant(left))
        left = op->b, right = op->a;
    if (b2_known(b, right, wide, &value) && (pattern = b2_pattern_of(value, wide)) >= 0)
        b2_rr(b, with_number | B2_WIDE(wide) | (uint32_t)pattern << 10, to, b2_in(b, left, X9));
    else
        b2_rrr(b, opcode | B2_WIDE(wide), to, b2_in(b, left, X9), b2_in(b, right, X10));
    b2_out(b, i, to);
}

static void b2_write_shift(B2 *b, uint32_t i)
{
    const B2Op *op = &b->ops[i];
    const bool wide = op->type == B2_I64;
    const uint32_t bits = wide ? 64 : 32;
    int to = b2_to(b, i, X9), from = b2_in(b, op->a, X9);
    if (b2_is_constant(op->b)) {
        const uint32_t count = b2_value_of(b, op->b) & (bits - 1), first = op->op == B2_SHL ? -count & (bits - 1) : count, last = op->op == B2_SHL ? bits - 1 - count : bits - 1;
        b2_rr(b, (op->op == B2_SAR ? 0x13000000 : 0x53000000) | B2_WIDE(wide) | (uint32_t)wide << 22 | first << 16 | last << 10, to, from);
    } else {
        b2_rrr(b, (op->op == B2_SHL ? 0x1ac02000 : op->op == B2_SHR ? 0x1ac02400 : 0x1ac02800) | B2_WIDE(wide), to, from, b2_in(b, op->b, X10));
    }
    b2_out(b, i, to);
}

static void b2_write_fraction(B2 *b, uint32_t i, uint32_t opcode)
{
    const B2Op *op = &b->ops[i];
    int to = b2_to(b, i, D30), left = b2_in(b, op->a, D30), right = b2_in(b, op->b, D31);
    b2_rrr(b, opcode, to, left, right);
    b2_out(b, i, to);
}

/// Whether the operation behind `i` does the same with the eight bytes behind those of `i`, close enough for one instruction, and at which distance.
static bool b2_is_pair(B2 *b, uint32_t i, B2At *m)
{
    const B2Op *op = &b->ops[i], *next = op + 1;
    if (i + 1 >= b->op_count || next->op != op->op || next->a != op->a || op->b || next->b || b2_is_constant(op->a) || (int64_t)next->d != (int64_t)op->d + 8)
        return false;
    int64_t at = op->d + (op->a == B2_FRAME ? b2_stack_bytes(b) : 0);
    if (at & 7 || at < -512 || at > 504)
        return false;
    *m = b2_at(0, at);
    return true;
}
/// `m` comes from b2_is_pair(), and its base is still to be found.
static void b2_write_pair(B2 *b, uint32_t i, bool stores, int first, int second, B2At m)
{
    const int base = b->ops[i].a == B2_FRAME ? SP : b2_in(b, b->ops[i].a, X9);
    b2_word(b, (b2_is_float(first) ? 0x6d000000 : 0xa9000000) | (uint32_t)!stores << 22 | (m.at / 8 & 0x7f) << 15 | b2_number_of(second) << 10 | b2_number_of(base) << 5 | b2_number_of(first));
    b->paired = i + 1;
}

/// The register that a store reads: a zero needs none.
static int b2_stored(B2 *b, const B2Op *op, int scratch)
{
    if (b2_is_constant(op->c)) {
        int64_t value = b2_value_of(b, op->c);
        if (!value)
            return ZERO;
        b2_put_number(b, scratch, value);
        return scratch;
    }
    return b2_in(b, op->c, scratch);
}
static bool b2_stores_float(const B2 *b, const B2Op *op) { return !b2_is_constant(op->c) && b2_type_of(b, op->c) == B2_F64; }

static void b2_write_store(B2 *b, uint32_t i)
{
    const B2Op *op = &b->ops[i];
    B2At m;
    assert(op->cc != B2_MF32);
    if (op->cc >= B2_M64 && b2_is_pair(b, i, &m) && op[1].cc >= B2_M64 && b2_stores_float(b, op) == b2_stores_float(b, op + 1)) {
        const bool is_float = b2_stores_float(b, op);
        const int first = b2_stored(b, op, is_float ? D30 : X11);
        b2_write_pair(b, i, true, first, b2_stored(b, op + 1, is_float ? D31 : X10), m);
        return;
    }
    m = b2_memory_of(b, op);
    int r = b2_stored(b, op, b2_stores_float(b, op) ? D31 : X11);
    b2_memory(b, b2_is_float(r) ? B2_STORES_FLOAT : B2_STORES, op->cc <= B2_M8S ? 0 : op->cc <= B2_M16S ? 1 : op->cc <= B2_M32S ? 2 : 3, r, m);
}

static void b2_write_load(B2 *b, uint32_t i)
{
    static const struct { uint32_t opcode; int width; } loads[] = { [B2_M8] = { B2_LOADS, 0 }, [B2_M8S] = { 0x39c00000, 0 }, [B2_M16] = { B2_LOADS, 1 }, [B2_M16S] = { 0x39c00000, 1 }, [B2_M32] = { B2_LOADS, 2 },
        [B2_M32S] = { B2_LOADS_SIGN, 2 }, [B2_M64] = { B2_LOADS, 3 }, [B2_MF64] = { B2_LOADS_FLOAT, 3 }, [B2_MF32] = { B2_LOADS_FLOAT, 2 } };
    const B2Op *op = &b->ops[i];
    int to = b2_to(b, i, op->type == B2_F64 ? D30 : X9);
    B2At m;
    if ((op->cc == B2_M64 || op->cc == B2_MF64) && to >= 0 && b2_is_pair(b, i, &m) && op[1].cc == op->cc && b->place[i + 1] >= 0 && b->place[i + 1] < B2_SPILL && b->place[i + 1] != to) {
        b2_write_pair(b, i, false, to, b->place[i + 1], m);
        return;
    }
    b2_memory(b, loads[op->cc].opcode, loads[op->cc].width, to, b2_memory_of(b, op));
    if (op->cc == B2_MF32)
        b2_rr(b, 0x1e22c000, to, to);
    b2_out(b, i, to);
}

static void b2_write_call(B2 *b, uint32_t i)
{
    const B2Op *op = &b->ops[i];
    const bool is_direct = b2_is_constant(op->a), has_second = i + 1 < b->op_count && b->ops[i + 1].op == B2_RESULT2;
    B2Move moves[B2_ARGUMENTS];
    for (int r = 0; r < 32; r++)
        if (b->saves[i] >> r & 1)
            b2_store_spill(b, b2_save(b, r), r);
    if (!is_direct)
        b2_move_register(b, X17, b2_in(b, op->a, X17), true);
    if (op->c > B2_ARGUMENTS) {
        b->failed = true;
        return;
    }
    for (uint32_t k = 0; k < op->c; k++)
        moves[k] = b2_move_to(b, b2_param_registers[k], b->args[op->b + k]);
    b2_move_all(b, moves, op->c);
    if (is_direct)
        b2_go_out(b, true, b2_value_of(b, op->a));
    else
        b2_word(b, 0xd63f0000 | b2_number_of(X17) << 5);
    int first = b->place[i], second = has_second ? b->place[i + 1] : B2_NOWHERE;
    if (first >= 0 && op->type == B2_I32)
        b2_rrr(b, 0x2a000000, 0, ZERO, 0);
    moves[0] = (B2Move){ .to = first, .from = op->type == B2_F64 ? 16 : 0, .v = i, .wide = true };
    moves[1] = (B2Move){ .to = second, .from = 1, .v = i + 1, .wide = true };
    b2_move_all(b, moves, 2);
    for (int r = 0; r < 32; r++)
        if (b->saves[i] >> r & 1)
            b2_load_spill(b, r, b2_save(b, r), true);
}

/// The two jumps at the end of a block, `next` is the block that follows in the code.
static void b2_write_ways(B2 *b, uint32_t jump, const B2Op *op, uint32_t next)
{
    if (op->c == next) {
        b2_go(b, b2_opposite(jump), B2_TO_BLOCK, op->d);
        return;
    }
    b2_go(b, jump, B2_TO_BLOCK, op->c);
    if ((uint32_t)op->d != next)
        b2_go(b, B2_ALWAYS, B2_TO_BLOCK, op->d);
}

static void b2_write_op(B2 *b, uint32_t i, uint32_t next)
{
    const B2Op *op = &b->ops[i];
    const bool wide = op->type == B2_I64;
    int to, r;
#ifdef B2_DOUBTS
    if (b2_can_exit(op) && op->op != B2_EXIT && b->exits[op->d].doubted_at) {
        B2Exit *exit = &b->exits[op->d];
        if (!exit->doubt) {
            static _Thread_local int32_t *room, left;
            if (!left)
                room = malloc((left = 4096) * sizeof(*room));
            exit->doubt = &room[--left];
            *exit->doubt = exit->doubted_at;
        }
        b2_put_number(b, X17, (int64_t)(uintptr_t)exit->doubt);
        b2_memory(b, B2_LOADS, 2, X16, b2_at(X17, 0));
        b2_add_short(b, B2_FLAGS, true, X16, X16, 1);
        b2_memory(b, B2_STORES, 2, X16, b2_at(X17, 0));
        b2_exit_if(b, B2_IF | B2_IF_EQ, op->d);
    }
#endif
    switch (op->op) {
    case B2_NOP: case B2_PARAM: case B2_PHI: case B2_SET: case B2_RESULT2: break;
    case B2_ADD: b2_write_sum(b, i, false, 0); break;
    case B2_SUB: b2_write_sum(b, i, true, 0); break;
    case B2_ADDO: b2_write_sum(b, i, false, B2_FLAGS); b2_exit_if(b, B2_IF | B2_IF_VS, op->d); break;
    case B2_SUBO: b2_write_sum(b, i, true, B2_FLAGS); b2_exit_if(b, B2_IF | B2_IF_VS, op->d); break;
    case B2_AND: b2_write_bits(b, i, 0x0a000000, 0x12000000); break;
    case B2_OR: b2_write_bits(b, i, 0x2a000000, 0x32000000); break;
    case B2_XOR: b2_write_bits(b, i, 0x4a000000, 0x52000000); break;
    case B2_MUL:
        to = b2_to(b, i, X9);
        b2_rrr(b, 0x1b007c00 | B2_WIDE(wide), to, b2_in(b, op->a, X9), b2_in(b, op->b, X10));
        b2_out(b, i, to);
        break;
    case B2_MULO:
        b2_rrr(b, 0x9b207c00, X9, b2_in(b, op->a, X9), b2_in(b, op->b, X10));
        b2_rrr(b, 0xeb20c000, ZERO, X9, X9);
        b2_exit_if(b, B2_IF | B2_IF_NE, op->d);
        to = b2_to(b, i, X9);
        b2_rrr(b, 0x2a000000, to, ZERO, X9);
        b2_out(b, i, to);
        break;
    case B2_SHL: case B2_SHR: case B2_SAR: b2_write_shift(b, i); break;
    case B2_NEG: case B2_NOT:
        to = b2_to(b, i, X9);
        b2_rrr(b, (op->op == B2_NEG ? 0x4b000000 : 0x2a200000) | B2_WIDE(wide), to, ZERO, b2_in(b, op->a, X9));
        b2_out(b, i, to);
        break;
    case B2_DIV: case B2_MOD: {
        int left = b2_in(b, op->a, X9), right = b2_in(b, op->b, X10);
        to = b2_to(b, i, X9);
        b2_rrr(b, 0x1ac00c00 | B2_WIDE(wide), op->op == B2_DIV ? to : X11, left, right);
        if (op->op == B2_MOD)
            b2_rrr(b, 0x1b008000 | B2_WIDE(wide) | b2_number_of(left) << 10, to, X11, right);
        b2_out(b, i, to);
        break;
    }
    case B2_FADD: b2_write_fraction(b, i, 0x1e602800); break;
    case B2_FSUB: b2_write_fraction(b, i, 0x1e603800); break;
    case B2_FMUL: b2_write_fraction(b, i, 0x1e600800); break;
    case B2_FDIV: b2_write_fraction(b, i, 0x1e601800); break;
    case B2_FNEG: case B2_FSQRT:
        to = b2_to(b, i, D30);
        b2_rr(b, op->op == B2_FNEG ? 0x1e614000 : 0x1e61c000, to, b2_in(b, op->a, D30));
        b2_out(b, i, to);
        break;
    case B2_I2F:
        to = b2_to(b, i, D30);
        b2_rr(b, 0x1e620000, to, b2_in(b, op->a, X9));
        b2_out(b, i, to);
        break;
    case B2_U2F:
        to = b2_to(b, i, D30);
        b2_rr(b, 0x1e630000, to, b2_in(b, op->a, X9));
        b2_out(b, i, to);
        break;
    case B2_F2L:
        to = b2_to(b, i, X9);
        b2_rr(b, 0x9e780000, X9, b2_in(b, op->a, D30));
        b2_add_short(b, B2_FLAGS | B2_WIDE(true), false, ZERO, X9, 1);
        b2_rrr(b, 0x9a800400 | B2_IF_VC << 12, to, X9, X9);
        b2_out(b, i, to);
        break;
    case B2_F2I:
        r = b2_in(b, op->a, D30);
        b2_rr(b, 0x1e780000, X9, r);
        b2_rr(b, 0x1e620000, D31, X9);
        b2_move_register(b, X10, D31, true);
        b2_move_register(b, X11, r, true);
        b2_rrr(b, 0xeb000000, ZERO, X10, X11);
        b2_exit_if(b, B2_IF | B2_IF_NE, op->d);
        to = b2_to(b, i, X9);
        b2_move_register(b, to, X9, false);
        b2_out(b, i, to);
        break;
    case B2_F2B:
        to = b2_to(b, i, X9);
        b2_move_register(b, to, b2_in(b, op->a, D30), true);
        b2_out(b, i, to);
        break;
    case B2_B2F:
        to = b2_to(b, i, D30);
        b2_move_register(b, to, b2_in(b, op->a, X9), true);
        b2_out(b, i, to);
        break;
    case B2_ZEXT:
        to = b2_to(b, i, X9);
        b2_move_register(b, to, b2_in(b, op->a, to), true);
        b2_out(b, i, to);
        break;
    case B2_LOW:
        to = b2_to(b, i, X9);
        b2_rrr(b, 0x2a000000, to, ZERO, b2_in(b, op->a, X9));
        b2_out(b, i, to);
        break;
    case B2_SEXT:
        to = b2_to(b, i, X9);
        b2_rr(b, 0x93407c00, to, b2_in(b, op->a, X9));
        b2_out(b, i, to);
        break;
    case B2_LD:
        if (b->place[i] != B2_FOLDED && b->paired != i)
            b2_write_load(b, i);
        break;
    case B2_ST:
        if (b->paired != i)
            b2_write_store(b, i);
        break;
    case B2_LDD:
        to = b2_to(b, i, X9);
        b2_memory(b, B2_LOADS, 3, to, (B2At){ .base = B2_DATA, .at = op->d });
        b2_out(b, i, to);
        break;
    case B2_WHERE:
        to = b2_to(b, i, X9);
        b2_put_address(b, to, (B2At){ .base = B2_DATA, .at = op->d });
        b2_out(b, i, to);
        break;
    case B2_BOTTOM:
        to = b2_to(b, i, X9);
        b2_add_number(b, to, SP, -(int64_t)op->d);
        b2_out(b, i, to);
        break;
    case B2_LEA:
        to = b2_to(b, i, X9);
        b2_put_address(b, to, b2_memory_of(b, op));
        b2_out(b, i, to);
        break;
    case B2_ADDM: {
        B2At m = b2_memory_of(b, op);
        int64_t value = (int32_t)b2_value_of(b, op->c);
        b2_memory(b, B2_LOADS, 2, X11, m);
        if (b2_is_short(value)) {
            b2_add_short(b, 0, false, X11, X11, value);
        } else {
            b2_put_number(b, X17, value);
            b2_rrr(b, 0x0b000000, X11, X11, X17);
        }
        b2_memory(b, B2_STORES, 2, X11, m);
        break;
    }
    case B2_SETC: {
        uint32_t jump = b2_compare(b, i, true);
        to = b2_to(b, i, X9);
        b2_word(b, 0x1a9f07e0 | ((jump & 15) ^ 1) << 12 | b2_number_of(to));
        b2_out(b, i, to);
        break;
    }
    case B2_CALL: b2_write_call(b, i); break;
    case B2_GUARD:
        b2_exit_if(b, b2_opposite(b2_compare(b, i, false)), op->d);
        b->exits[op->d].behind = b->code_count;
        break;
    case B2_JMP:
        if ((uint32_t)op->d != next)
            b2_go(b, B2_ALWAYS, B2_TO_BLOCK, op->d);
        break;
    case B2_BR: b2_write_ways(b, b2_compare(b, i, false), op, next); break;
    case B2_BRDEC: {
        B2At m = b2_at(b2_in(b, op->a, X9), op->b);
        b2_memory(b, B2_LOADS, 2, X11, m);
        b2_add_short(b, B2_FLAGS, true, X11, X11, 1);
        b2_memory(b, B2_STORES, 2, X11, m);
        b2_write_ways(b, B2_IF | B2_IF_LE, op, next);
        break;
    }
    case B2_RET: {
        B2Move moves[2] = { b2_move_to(b, 0, op->a), b2_move_to(b, 1, op->b) };
        b2_move_all(b, moves, 2);
        b2_go(b, B2_ALWAYS, B2_TO_EPILOGUE, 0);
        break;
    }
    case B2_EXIT: b2_exit_if(b, B2_ALWAYS, op->d); break;
    default: abort();
    }
}

/// The registers of the caller that the code uses. Two side by side go in one instruction.
static void b2_write_kept(B2 *b, bool stores)
{
    static const uint8_t kept[] = { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 28, 29, 30, 31 };
    for (int i = 0; i < countof(kept); i += 2) {
        const bool first = b->used >> kept[i] & 1, second = b->used >> kept[i + 1] & 1, is_float = kept[i] >= 16;
        const int at = -8 * (i + 1);
        if (first && second)
            b2_word(b, (is_float ? 0x6d000000 : 0xa9000000) | (uint32_t)!stores << 22 | ((at / 8 - 1) & 0x7f) << 15 | b2_number_of(kept[i]) << 10 | b2_number_of(X29) << 5 | b2_number_of(kept[i + 1]));
        else if (first || second)
            b2_word(b, (is_float ? 0xfc000000 : 0xf8000000) | (uint32_t)!stores << 22 | ((first ? at : at - 8) & 0x1ff) << 12 | b2_number_of(X29) << 5 | b2_number_of(kept[first ? i : i + 1]));
    }
}

static void b2_put_goals(B2 *b)
{
    for (uint32_t k = 0; k < b->jump_count && !b->failed; k++) {
        uint32_t at = b->jumps[k][0], kind = b->jumps[k][1], to = b->jumps[k][2], jump = get_u32(b->code + at);
        uint32_t goal = kind == B2_TO_BLOCK ? b->blocks[to].at : kind == B2_TO_EXIT ? b->exit_at[to] : kind == B2_TO_TAIL ? b->tail_at : b->epilogue_at;
        int32_t distance = (int32_t)(goal - at) >> 2;
        if (b2_is_always(jump))
            jump |= distance & 0x3ffffff;
        else
            jump |= (distance & 0x7ffff) << 5;
        assert(b2_is_always(jump) || !b->is_final || (distance >= -(1 << 18) && distance < 1 << 18));
        put_u32(b->code + at, jump);
    }
}

#ifdef B2_SIMULATES
#include "simulate.h"
#endif

/// A number that takes as many instructions as any other. The owner of the code is not known in the first round.
#define B2_LONGEST 0x123456789abcdef0

static void b2_write_round(B2 *b)
{
    b->code_count = b->jump_count = b->paired = 0;
#ifdef B2_SIMULATES
    b2_write_simulated_entry(b);
#endif
    b2_word(b, 0xa9bf7bfd);
    b2_word(b, 0x910003fd);
    b2_add_number(b, SP, SP, -(int64_t)b2_stack_bytes(b));
    b2_write_kept(b, true);
    for (uint32_t k = 0; k < b->order_count; k++)
        b2_write_block(b, b->order[k], k + 1 < b->order_count ? b->order[k + 1] : UINT32_MAX);
    b->epilogue_at = b->code_count;
    b2_write_kept(b, false);
    b2_word(b, 0x910003bf);
    b2_word(b, 0xa8c17bfd);
    b2_word(b, 0xd65f03c0);
    b->tail_at = b->code_count;
    b2_put_number(b, X17, b->is_final ? (int64_t)(uintptr_t)b->owner : B2_LONGEST);
    const int32_t back = (int32_t)(b->epilogue_at - b->code_count);
    b2_word(b, 0x10000000 | (back >> 2 & 0x7ffff) << 5 | b2_number_of(X14));
    b2_go_out(b, false, (uintptr_t)b2_exit_thunk);
    for (uint32_t k = 0; k < b->exit_count; k++) {
        if (!b->exits[k].is_used)
            continue;
        b->exit_at[k] = b->code_count;
        b2_put_number(b, X15, k);
        b2_go(b, B2_ALWAYS, B2_TO_TAIL, 0);
    }
}

static void b2_write_all(B2 *b)
{
    if (!b->is_final)
        b->is_long = false;
    b2_write_round(b);
    if (!b->is_final && b->code_count > B2_NEAR_BYTES) {
        b->is_long = true;
        b2_write_round(b);
    }
    b2_put_goals(b);
}

#ifdef __APPLE__
#define B2_NAME_OF(x) "_" #x
#else
#define B2_NAME_OF(x) #x
#endif

#ifndef B2_SIMULATES
/// x15 is the number of the exit, x17 the owner of the code, and x14 where the code ends. Everything else is as the guard has left it.
__attribute__((naked, used)) void b2_exit_thunk(void)
{
    __asm__(
        "sub sp, sp, #272\n"
        "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x19, x20, [sp, #48]\n stp x21, x22, [sp, #64]\n"
        "stp x23, x24, [sp, #80]\n stp x25, x26, [sp, #96]\n stp x27, x28, [sp, #112]\n"
        "stp d0, d1, [sp, #128]\n stp d2, d3, [sp, #144]\n stp d4, d5, [sp, #160]\n stp d6, d7, [sp, #176]\n"
        "stp d16, d17, [sp, #192]\n stp d18, d19, [sp, #208]\n stp d8, d9, [sp, #224]\n stp d10, d11, [sp, #240]\n"
        "stp xzr, x14, [sp, #256]\n"
        "mov x0, sp\n mov x1, x17\n mov w2, w15\n mov x3, x29\n bl " B2_NAME_OF(b2_take_exit) "\n"
        "ldp x16, x14, [sp, #256]\n cbnz x16, 1f\n add sp, sp, #272\n br x14\n"
        "1: ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x19, x20, [sp, #48]\n ldp x21, x22, [sp, #64]\n"
        "ldp x23, x24, [sp, #80]\n ldp x25, x26, [sp, #96]\n ldp x27, x28, [sp, #112]\n"
        "ldp d0, d1, [sp, #128]\n ldp d2, d3, [sp, #144]\n ldp d4, d5, [sp, #160]\n ldp d6, d7, [sp, #176]\n"
        "ldp d16, d17, [sp, #192]\n ldp d18, d19, [sp, #208]\n ldp d8, d9, [sp, #224]\n ldp d10, d11, [sp, #240]\n"
        "add sp, sp, #272\n br x16\n");
}
#endif
