/// The x64 encoder, after the behaviour of X86Assembler.h of JavaScriptCore (two-clause BSD).
#include <assert.h>
#include "X86Assembler.h"
#include "../jit/ExecutableAllocator.h"
#if defined(__x86_64__) || defined(_M_X64)

enum { noSib = X86_esp, noBaseInDisp = X86_ebp };

static bool fitsInByte(int32_t value) { return value == (int8_t)value; }

static void prefixes(MacroAssembler *jit, uint32_t flags)
{
    if (flags & X86_P66)
        AssemblerBuffer_putByte(jit, 0x66);
    if (flags & X86_PF2)
        AssemblerBuffer_putByte(jit, 0xf2);
    if (flags & X86_PF3)
        AssemblerBuffer_putByte(jit, 0xf3);
}

static void rex(MacroAssembler *jit, bool w, uint32_t r, uint32_t x, uint32_t b, bool force)
{
    uint32_t byte = 0x40 | (uint32_t)w << 3 | (r >> 3 & 1) << 2 | (x >> 3 & 1) << 1 | (b >> 3 & 1);
    if (byte != 0x40 || force)
        AssemblerBuffer_putByte(jit, byte);
}

static void modRM(MacroAssembler *jit, uint32_t mode, uint32_t reg, uint32_t rm) { AssemblerBuffer_putByte(jit, mode << 6 | (reg & 7) << 3 | (rm & 7)); }

static void operandBytes(MacroAssembler *jit, uint32_t reg, X86Operand rm)
{
    if (rm.kind == X86Operand_Register) {
        modRM(jit, 3, reg, rm.base);
        return;
    }
    if (rm.kind == X86Operand_Address) {
        modRM(jit, 0, reg, noSib);
        AssemblerBuffer_putByte(jit, noSib << 3 | noBaseInDisp);
        AssemblerBuffer_putInt(jit, (uint32_t)rm.offset);
        return;
    }
    uint32_t mode = !rm.offset && (rm.base & 7) != noBaseInDisp ? 0 : fitsInByte(rm.offset) ? 1 : 2;
    if (rm.kind == X86Operand_BaseIndex) {
        modRM(jit, mode, reg, noSib);
        AssemblerBuffer_putByte(jit, (uint32_t)rm.scale << 6 | (rm.index & 7u) << 3 | (rm.base & 7u));
    } else if ((rm.base & 7) == noSib) {
        modRM(jit, mode, reg, noSib);
        AssemblerBuffer_putByte(jit, noSib << 3 | (rm.base & 7u));
    } else
        modRM(jit, mode, reg, rm.base);
    if (mode == 1)
        AssemblerBuffer_putByte(jit, (uint32_t)rm.offset);
    else if (mode == 2)
        AssemblerBuffer_putInt(jit, (uint32_t)rm.offset);
}

static void opcodeBytes(MacroAssembler *jit, uint32_t opcode)
{
    if (opcode > 0xffff)
        AssemblerBuffer_putByte(jit, opcode >> 16);
    if (opcode > 0xff)
        AssemblerBuffer_putByte(jit, opcode >> 8);
    AssemblerBuffer_putByte(jit, opcode);
}

void X86_instruction(MacroAssembler *jit, uint32_t flags, uint32_t opcode, uint32_t reg, X86Operand rm)
{
    AssemblerBuffer_ensureSpace(jit, 24);
    if (rm.kind == X86Operand_Address && rm.offset < 0)
        AssemblerBuffer_putByte(jit, 0x67);
    prefixes(jit, flags);
    bool byteRegister = (flags & X86_BYTE_REG && reg >= X86_esp) || (flags & X86_BYTE_RM && rm.kind == X86Operand_Register && rm.base >= X86_esp);
    rex(jit, flags & X86_W, reg, rm.kind == X86Operand_BaseIndex ? rm.index : 0, rm.kind == X86Operand_Address ? 0 : rm.base, byteRegister);
    opcodeBytes(jit, opcode);
    operandBytes(jit, reg, rm);
}

void X86_plusRegister(MacroAssembler *jit, uint32_t flags, uint32_t opcode, uint32_t reg)
{
    AssemblerBuffer_ensureSpace(jit, 24);
    prefixes(jit, flags);
    rex(jit, flags & X86_W, 0, 0, reg, false);
    AssemblerBuffer_putByte(jit, opcode + (reg & 7));
}

void X86_opcodeOnly(MacroAssembler *jit, uint32_t flags, uint32_t opcode)
{
    AssemblerBuffer_ensureSpace(jit, 24);
    prefixes(jit, flags);
    rex(jit, flags & X86_W, 0, 0, 0, false);
    opcodeBytes(jit, opcode);
}

void X86_vex(MacroAssembler *jit, uint32_t pp, uint32_t map, bool w, uint32_t opcode, uint32_t reg, uint32_t vvvv, X86Operand rm)
{
    AssemblerBuffer_ensureSpace(jit, 24);
    if (rm.kind == X86Operand_Address && rm.offset < 0)
        AssemblerBuffer_putByte(jit, 0x67);
    uint32_t simd = pp == X86_P66 ? 1 : pp == X86_PF3 ? 2 : pp == X86_PF2 ? 3 : 0;
    uint32_t r = reg >> 3 & 1;
    uint32_t x = rm.kind == X86Operand_BaseIndex ? rm.index >> 3 & 1u : 0;
    uint32_t b = rm.kind == X86Operand_Address ? 0 : rm.base >> 3 & 1u;
    if (map == 1 && !w && !x && !b) {
        AssemblerBuffer_putByte(jit, 0xc5);
        AssemblerBuffer_putByte(jit, !r << 7 | (~vvvv & 15) << 3 | simd);
    } else {
        AssemblerBuffer_putByte(jit, 0xc4);
        AssemblerBuffer_putByte(jit, (uint32_t)!r << 7 | (uint32_t)!x << 6 | (uint32_t)!b << 5 | map);
        AssemblerBuffer_putByte(jit, (uint32_t)w << 7 | (~vvvv & 15) << 3 | simd);
    }
    AssemblerBuffer_putByte(jit, opcode);
    operandBytes(jit, reg, rm);
}

#define X86_DEFINE_RR(name, flags, op) void X86Assembler_##name(MacroAssembler *jit, uint32_t src, uint32_t dst) { X86_instruction(jit, flags, op, src, X86_r(dst)); }
#define X86_DEFINE_RR_SWAPPED(name, flags, op) void X86Assembler_##name(MacroAssembler *jit, uint32_t src, uint32_t dst) { X86_instruction(jit, flags, op, dst, X86_r(src)); }
#define X86_DEFINE_LOAD(name, flags, op) \
    void X86Assembler_##name##_mr(MacroAssembler *jit, int32_t offset, uint32_t base, uint32_t dst) { X86_instruction(jit, flags, op, dst, X86_m(base, offset)); } \
    void X86Assembler_##name##_mxr(MacroAssembler *jit, int32_t offset, uint32_t base, uint32_t index, uint32_t scale, uint32_t dst) \
    { \
        X86_instruction(jit, flags, op, dst, X86_x(base, index, scale, offset)); \
    }
#define X86_DEFINE_STORE(name, flags, op) \
    void X86Assembler_##name##_rm(MacroAssembler *jit, uint32_t src, int32_t offset, uint32_t base) { X86_instruction(jit, flags, op, src, X86_m(base, offset)); } \
    void X86Assembler_##name##_rmx(MacroAssembler *jit, uint32_t src, int32_t offset, uint32_t base, uint32_t index, uint32_t scale) \
    { \
        X86_instruction(jit, flags, op, src, X86_x(base, index, scale, offset)); \
    }
X86_REGISTER_FORMS(X86_DEFINE_RR)
X86_REGISTER_FORMS_SWAPPED(X86_DEFINE_RR_SWAPPED)
X86_LOAD_FORMS(X86_DEFINE_LOAD)
X86_STORE_FORMS(X86_DEFINE_STORE)

void X86Assembler_movl_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst)
{
    X86_plusRegister(jit, 0, 0xb8, dst);
    X86_immediate32(jit, imm);
}

void X86Assembler_movq_i64r(MacroAssembler *jit, int64_t imm, uint32_t dst)
{
    X86_plusRegister(jit, X86_W, 0xb8, dst);
    X86_immediate64(jit, imm);
}

void X86Assembler_mov_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst)
{
    X86_instruction(jit, X86_W, 0xc7, 0, X86_r(dst));
    X86_immediate32(jit, imm);
}

void X86Assembler_movb_i8m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, 0, 0xc6, 0, dst);
    X86_immediate8(jit, imm);
}

void X86Assembler_movw_i16m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, X86_P66, 0xc7, 0, dst);
    X86_immediate16(jit, imm);
}

void X86Assembler_movl_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, 0, 0xc7, 0, dst);
    X86_immediate32(jit, imm);
}

void X86Assembler_movq_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, X86_W, 0xc7, 0, dst);
    X86_immediate32(jit, imm);
}

static void accumulatorAbsolute(MacroAssembler *jit, uint32_t flags, uint32_t opcode, const void *address)
{
    X86_opcodeOnly(jit, flags, opcode);
    X86_immediate64(jit, (int64_t)(uintptr_t)address);
}

void X86Assembler_movq_mEAX(MacroAssembler *jit, const void *address) { accumulatorAbsolute(jit, X86_W, 0xa1, address); }
void X86Assembler_movq_EAXm(MacroAssembler *jit, const void *address) { accumulatorAbsolute(jit, X86_W, 0xa3, address); }
void X86Assembler_movl_mEAX(MacroAssembler *jit, const void *address) { accumulatorAbsolute(jit, 0, 0xa1, address); }
void X86Assembler_movl_EAXm(MacroAssembler *jit, const void *address) { accumulatorAbsolute(jit, 0, 0xa3, address); }

static void exchange(MacroAssembler *jit, uint32_t flags, uint32_t src, uint32_t dst)
{
    if (src == X86_eax)
        X86_plusRegister(jit, flags, 0x90, dst);
    else if (dst == X86_eax)
        X86_plusRegister(jit, flags, 0x90, src);
    else
        X86_instruction(jit, flags, 0x87, src, X86_r(dst));
}

void X86Assembler_xchgl_rr(MacroAssembler *jit, uint32_t src, uint32_t dst) { exchange(jit, 0, src, dst); }
void X86Assembler_xchgq_rr(MacroAssembler *jit, uint32_t src, uint32_t dst) { exchange(jit, X86_W, src, dst); }

static uint32_t widthFlags(uint32_t width) { return width == 64 ? X86_W : width == 16 ? X86_P66 : 0; }
static uint32_t byteFlag(uint32_t width, uint32_t flag) { return width == 8 ? flag : 0; }

void X86Assembler_group1_rm(MacroAssembler *jit, X86Group1 op, uint32_t width, uint32_t src, X86Operand dst)
{
    X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_REG | X86_BYTE_RM), op << 3 | (width != 8), src, dst);
}

void X86Assembler_group1_mr(MacroAssembler *jit, X86Group1 op, uint32_t width, X86Operand src, uint32_t dst)
{
    X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_REG | X86_BYTE_RM), op << 3 | 2 | (width != 8), dst, src);
}

/// The short form of one byte, the form of the accumulator (`and` has none, as in JavaScriptCore), or the general one.
void X86Assembler_group1_ir(MacroAssembler *jit, X86Group1 op, uint32_t width, int32_t imm, uint32_t dst)
{
    if (width == 8) {
        if (dst == X86_eax && op != GROUP1_OP_AND)
            X86_opcodeOnly(jit, 0, op << 3 | 4);
        else
            X86_instruction(jit, X86_BYTE_RM, 0x80, op, X86_r(dst));
        X86_immediate8(jit, imm);
        return;
    }
    uint32_t flags = widthFlags(width);
    if (fitsInByte(imm)) {
        X86_instruction(jit, flags, 0x83, op, X86_r(dst));
        X86_immediate8(jit, imm);
        return;
    }
    if (dst == X86_eax && op != GROUP1_OP_AND)
        X86_opcodeOnly(jit, flags, op << 3 | 5);
    else
        X86_instruction(jit, flags, 0x81, op, X86_r(dst));
    if (width == 16)
        X86_immediate16(jit, imm);
    else
        X86_immediate32(jit, imm);
}

void X86Assembler_group1_im(MacroAssembler *jit, X86Group1 op, uint32_t width, int32_t imm, X86Operand dst)
{
    bool isShort = width == 8 || fitsInByte(imm);
    X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_RM), width == 8 ? 0x80 : isShort ? 0x83 : 0x81, op, dst);
    if (isShort)
        X86_immediate8(jit, imm);
    else if (width == 16)
        X86_immediate16(jit, imm);
    else
        X86_immediate32(jit, imm);
}

void X86Assembler_shift_i8r(MacroAssembler *jit, X86Group2 op, uint32_t width, int32_t imm, uint32_t dst)
{
    uint32_t flags = widthFlags(width) | byteFlag(width, X86_BYTE_RM);
    uint32_t opcode = width == 8 ? (imm == 1 ? 0xd0 : 0xc0) : (imm == 1 ? 0xd1 : 0xc1);
    X86_instruction(jit, flags, opcode, op, X86_r(dst));
    if (imm != 1)
        X86_immediate8(jit, imm & (width == 64 ? 63 : 31));
}

void X86Assembler_shift_CLr(MacroAssembler *jit, X86Group2 op, uint32_t width, uint32_t dst) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_RM), width == 8 ? 0xd2 : 0xd3, op, X86_r(dst)); }
void X86Assembler_group3(MacroAssembler *jit, X86Group3 op, uint32_t width, X86Operand rm) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_RM), width == 8 ? 0xf6 : 0xf7, op, rm); }
void X86Assembler_inc(MacroAssembler *jit, uint32_t width, X86Operand rm) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_RM), width == 8 ? 0xfe : 0xff, 0, rm); }
void X86Assembler_dec(MacroAssembler *jit, uint32_t width, X86Operand rm) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_RM), width == 8 ? 0xfe : 0xff, 1, rm); }
void X86Assembler_imul_rmr(MacroAssembler *jit, uint32_t width, X86Operand src, uint32_t dst) { X86_instruction(jit, widthFlags(width), 0x0faf, dst, src); }

void X86Assembler_imull_i32r(MacroAssembler *jit, uint32_t src, int32_t imm, uint32_t dst)
{
    X86_instruction(jit, 0, 0x69, dst, X86_r(src));
    X86_immediate32(jit, imm);
}

void X86Assembler_cdq(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0x99); }
void X86Assembler_cqo(MacroAssembler *jit) { X86_opcodeOnly(jit, X86_W, 0x99); }
void X86Assembler_cmovq_rr(MacroAssembler *jit, X86Condition cond, uint32_t src, uint32_t dst) { X86_instruction(jit, X86_W, 0x0f40 + cond, dst, X86_r(src)); }

void X86Assembler_bt_i8(MacroAssembler *jit, uint32_t width, int32_t bit, X86Operand rm)
{
    X86_instruction(jit, widthFlags(width), 0x0fba, 4, rm);
    X86_immediate8(jit, bit);
}

void X86Assembler_bt_rr(MacroAssembler *jit, uint32_t width, uint32_t bit, uint32_t reg) { X86_instruction(jit, widthFlags(width), 0x0fa3, bit, X86_r(reg)); }

void X86Assembler_bswap_r(MacroAssembler *jit, uint32_t width, uint32_t dst)
{
    AssemblerBuffer_ensureSpace(jit, 24);
    rex(jit, width == 64, 0, 0, dst, false);
    AssemblerBuffer_putByte(jit, 0x0f);
    AssemblerBuffer_putByte(jit, 0xc8 | (dst & 7));
}

void X86Assembler_bitCount(MacroAssembler *jit, X86BitCount op, uint32_t width, X86Operand src, uint32_t dst)
{
    static const uint16_t opcodes[] = { [X86_LZCNT] = 0x0fbd, [X86_TZCNT] = 0x0fbc, [X86_POPCNT] = 0x0fb8, [X86_BSR] = 0x0fbd, [X86_BSF] = 0x0fbc };
    X86_instruction(jit, widthFlags(width) | (op <= X86_POPCNT ? X86_PF3 : 0), opcodes[op], dst, src);
}

void X86Assembler_lock(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0xf0); }
void X86Assembler_xchg_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_REG), 0x86 | (width != 8), src, dst); }
void X86Assembler_xadd_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_REG), 0x0fc0 | (width != 8), src, dst); }
void X86Assembler_cmpxchg_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst) { X86_instruction(jit, widthFlags(width) | byteFlag(width, X86_BYTE_REG), 0x0fb0 | (width != 8), src, dst); }

void X86Assembler_cmpl_ir(MacroAssembler *jit, int32_t imm, uint32_t dst) { X86Assembler_group1_ir(jit, GROUP1_OP_CMP, 32, imm, dst); }
void X86Assembler_cmpq_ir(MacroAssembler *jit, int32_t imm, uint32_t dst) { X86Assembler_group1_ir(jit, GROUP1_OP_CMP, 64, imm, dst); }
void X86Assembler_cmpb_im(MacroAssembler *jit, int32_t imm, X86Operand dst) { X86Assembler_group1_im(jit, GROUP1_OP_CMP, 8, imm, dst); }
void X86Assembler_cmpw_im(MacroAssembler *jit, int32_t imm, X86Operand dst) { X86Assembler_group1_im(jit, GROUP1_OP_CMP, 16, imm, dst); }
void X86Assembler_cmpl_im(MacroAssembler *jit, int32_t imm, X86Operand dst) { X86Assembler_group1_im(jit, GROUP1_OP_CMP, 32, imm, dst); }
void X86Assembler_cmpq_im(MacroAssembler *jit, int32_t imm, X86Operand dst) { X86Assembler_group1_im(jit, GROUP1_OP_CMP, 64, imm, dst); }

static void testRegister(MacroAssembler *jit, uint32_t flags, int32_t imm, uint32_t dst)
{
    if (dst == X86_eax)
        X86_opcodeOnly(jit, flags, 0xa9);
    else
        X86_instruction(jit, flags, 0xf7, 0, X86_r(dst));
    X86_immediate32(jit, imm);
}

void X86Assembler_testl_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst) { testRegister(jit, 0, imm, dst); }
void X86Assembler_testq_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst) { testRegister(jit, X86_W, imm, dst); }

void X86Assembler_testb_i8r(MacroAssembler *jit, int32_t imm, uint32_t dst)
{
    if (dst == X86_eax)
        X86_opcodeOnly(jit, 0, 0xa8);
    else
        X86_instruction(jit, X86_BYTE_RM, 0xf6, 0, X86_r(dst));
    X86_immediate8(jit, imm);
}

void X86Assembler_testb_im(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, 0, 0xf6, 0, dst);
    X86_immediate8(jit, imm);
}

void X86Assembler_testw_im(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, X86_P66, 0xf7, 0, dst);
    X86_immediate16(jit, imm);
}

void X86Assembler_testl_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, 0, 0xf7, 0, dst);
    X86_immediate32(jit, imm);
}

void X86Assembler_testq_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst)
{
    X86_instruction(jit, X86_W, 0xf7, 0, dst);
    X86_immediate32(jit, imm);
}

void X86Assembler_setCC_r(MacroAssembler *jit, X86Condition cond, uint32_t dst) { X86_instruction(jit, X86_BYTE_RM, 0x0f90 + cond, 0, X86_r(dst)); }

void X86Assembler_push_r(MacroAssembler *jit, uint32_t reg) { X86_plusRegister(jit, 0, 0x50, reg); }
void X86Assembler_pop_r(MacroAssembler *jit, uint32_t reg) { X86_plusRegister(jit, 0, 0x58, reg); }
void X86Assembler_push_i32(MacroAssembler *jit, int32_t imm)
{
    X86_opcodeOnly(jit, 0, 0x68);
    X86_immediate32(jit, imm);
}
void X86Assembler_push_m(MacroAssembler *jit, int32_t offset, uint32_t base) { X86_instruction(jit, 0, 0xff, 6, X86_m(base, offset)); }
void X86Assembler_pop_m(MacroAssembler *jit, int32_t offset, uint32_t base) { X86_instruction(jit, 0, 0x8f, 0, X86_m(base, offset)); }

static AssemblerLabel here(const MacroAssembler *jit) { return (AssemblerLabel){ jit->buffer.size }; }

static AssemblerLabel emptyDistance(MacroAssembler *jit)
{
    X86_immediate32(jit, 0);
    return here(jit);
}

AssemblerLabel X86Assembler_call(MacroAssembler *jit)
{
    X86_opcodeOnly(jit, 0, 0xe8);
    return emptyDistance(jit);
}

AssemblerLabel X86Assembler_call_r(MacroAssembler *jit, uint32_t dst)
{
    X86_instruction(jit, 0, 0xff, 2, X86_r(dst));
    return here(jit);
}

void X86Assembler_call_m(MacroAssembler *jit, int32_t offset, uint32_t base) { X86_instruction(jit, 0, 0xff, 2, X86_m(base, offset)); }

AssemblerLabel X86Assembler_jmp(MacroAssembler *jit)
{
    X86_opcodeOnly(jit, 0, 0xe9);
    return emptyDistance(jit);
}

AssemblerLabel X86Assembler_jmp_r(MacroAssembler *jit, uint32_t dst)
{
    X86_instruction(jit, 0, 0xff, 4, X86_r(dst));
    return here(jit);
}

void X86Assembler_jmp_m(MacroAssembler *jit, X86Operand dst) { X86_instruction(jit, 0, 0xff, 4, dst); }

AssemblerLabel X86Assembler_jCC(MacroAssembler *jit, X86Condition cond)
{
    X86_opcodeOnly(jit, 0, 0x0f80 + cond);
    return emptyDistance(jit);
}

void X86Assembler_ret(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0xc3); }
void X86Assembler_int3(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0xcc); }
void X86Assembler_nop(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0x90); }
void X86Assembler_ud2(MacroAssembler *jit) { X86_opcodeOnly(jit, 0, 0x0f0b); }

static void sse(MacroAssembler *jit, bool vex, uint32_t pp, uint32_t opcode, uint32_t reg, uint32_t vvvv, bool w, X86Operand rm)
{
    if (vex)
        X86_vex(jit, pp, 1, w, opcode, reg, vvvv, rm);
    else
        X86_instruction(jit, pp | (w ? X86_W : 0), 0x0f00 | opcode, reg, rm);
}

void X86Assembler_movsd_mr(MacroAssembler *jit, bool vex, X86Operand src, uint32_t dst) { sse(jit, vex, X86_PF2, 0x10, dst, 0, false, src); }
void X86Assembler_movsd_rm(MacroAssembler *jit, bool vex, uint32_t src, X86Operand dst) { sse(jit, vex, X86_PF2, 0x11, src, 0, false, dst); }
void X86Assembler_movss_mr(MacroAssembler *jit, bool vex, X86Operand src, uint32_t dst) { sse(jit, vex, X86_PF3, 0x10, dst, 0, false, src); }
void X86Assembler_movss_rm(MacroAssembler *jit, bool vex, uint32_t src, X86Operand dst) { sse(jit, vex, X86_PF3, 0x11, src, 0, false, dst); }
void X86Assembler_movaps_rr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, 0, 0x28, dst, 0, false, X86_r(src)); }
void X86Assembler_xorps_rr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, 0, 0x57, dst, dst, false, X86_r(src)); }
void X86Assembler_movq_rf(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, X86_P66, 0x6e, dst, 0, true, X86_r(src)); }
void X86Assembler_movq_fr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, X86_P66, 0x7e, src, 0, true, X86_r(dst)); }
void X86Assembler_movd_rf(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, X86_P66, 0x6e, dst, 0, false, X86_r(src)); }
void X86Assembler_movd_fr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst) { sse(jit, vex, X86_P66, 0x7e, src, 0, false, X86_r(dst)); }

void X86Assembler_sse2(MacroAssembler *jit, uint32_t pp, bool w, X86FloatingOpcode op, X86Operand src, uint32_t dst) { sse(jit, false, pp, op, dst, 0, w, src); }

void X86Assembler_vex3(MacroAssembler *jit, uint32_t pp, bool w, X86FloatingOpcode op, bool commutative, uint32_t left, X86Operand right, uint32_t dst)
{
    if (commutative && right.kind == X86Operand_Register && right.base >= 8) {
        uint32_t other = right.base;
        right.base = (uint8_t)left;
        left = other;
    }
    X86_vex(jit, pp, 1, w, op, dst, left, right);
}

void X86Assembler_round(MacroAssembler *jit, bool vex, bool isDouble, uint32_t mode, X86Operand src, uint32_t dst)
{
    uint32_t opcode = isDouble ? 0x0b : 0x0a;
    if (vex)
        X86_vex(jit, X86_P66, 3, false, opcode, dst, dst, src);
    else
        X86_instruction(jit, X86_P66, 0x0f3a00 | opcode, dst, src);
    X86_immediate8(jit, (int32_t)mode);
}

void X86Assembler_vcvtph2ps_rr(MacroAssembler *jit, uint32_t src, uint32_t dst) { X86_vex(jit, X86_P66, 2, false, 0x13, dst, 0, X86_r(src)); }
void X86Assembler_vcvtps2ph_rr(MacroAssembler *jit, uint32_t src, uint32_t dst)
{
    X86_vex(jit, X86_P66, 3, false, 0x1d, src, 0, X86_r(dst));
    X86_immediate8(jit, 0);
}
void X86Assembler_vpinsrw(MacroAssembler *jit, X86Operand src, uint32_t left, uint32_t dst)
{
    X86_vex(jit, X86_P66, 1, false, 0xc4, dst, left, src);
    X86_immediate8(jit, 0);
}
void X86Assembler_vpextrw(MacroAssembler *jit, uint32_t src, X86Operand dst)
{
    if (dst.kind == X86Operand_Register)
        X86_vex(jit, X86_P66, 1, false, 0xc5, dst.base, 0, X86_r(src));
    else
        X86_vex(jit, X86_P66, 3, false, 0x15, src, 0, dst);
    X86_immediate8(jit, 0);
}
void X86Assembler_sbbl_ir(MacroAssembler *jit, int32_t imm, uint32_t dst) { X86Assembler_group1_ir(jit, GROUP1_OP_SBB, 32, imm, dst); }

void X86Assembler_shiftVector(MacroAssembler *jit, bool vex, bool is64, bool left, uint32_t amount, uint32_t src, uint32_t dst)
{
    uint32_t opcode = is64 ? 0x73 : 0x72, group = left ? 6 : 2;
    if (vex)
        X86_vex(jit, X86_P66, 1, false, opcode, group, dst, X86_r(src));
    else
        X86_instruction(jit, X86_P66, 0x0f00 | opcode, group, X86_r(dst));
    X86_immediate8(jit, (int32_t)amount);
}

void X86Assembler_broadcast32(MacroAssembler *jit, bool vex, bool avx2, uint32_t dst)
{
    if (avx2) {
        X86_vex(jit, X86_P66, 2, false, 0x18, dst, 0, X86_r(dst));
        return;
    }
    if (vex)
        X86_vex(jit, 0, 1, false, 0xc6, dst, dst, X86_r(dst));
    else
        X86_instruction(jit, 0, 0x0fc6, dst, X86_r(dst));
    X86_immediate8(jit, 0);
}

AssemblerLabel X86Assembler_labelIgnoringWatchpoints(MacroAssembler *jit) { return here(jit); }

AssemblerLabel X86Assembler_label(MacroAssembler *jit)
{
    while ((int32_t)jit->buffer.size < jit->indexOfTailOfLastWatchpoint)
        X86Assembler_nop(jit);
    return here(jit);
}

AssemblerLabel X86Assembler_labelForWatchpoint(MacroAssembler *jit)
{
    AssemblerLabel result = here(jit);
    if ((int32_t)result.offset != jit->indexOfLastWatchpoint)
        result = X86Assembler_label(jit);
    jit->indexOfLastWatchpoint = (int32_t)result.offset;
    jit->indexOfTailOfLastWatchpoint = (int32_t)(result.offset + X86Assembler_maxJumpReplacementSize());
    return result;
}

AssemblerLabel X86Assembler_align(MacroAssembler *jit, uint32_t alignment)
{
    X86Assembler_label(jit);
    while (jit->buffer.size & (alignment - 1))
        X86_opcodeOnly(jit, 0, 0xf4);
    return here(jit);
}

static void setRel32(uint8_t *from, const void *to)
{
    int32_t distance = (int32_t)((intptr_t)to - (intptr_t)from);
    memcpy(from - 4, &distance, 4);
}

void X86Assembler_linkJump(MacroAssembler *jit, AssemblerLabel from, AssemblerLabel to) { setRel32(jit->buffer.data + from.offset, jit->buffer.data + to.offset); }
void X86Assembler_linkCode(void *code, AssemblerLabel from, const void *to) { setRel32((uint8_t *)code + from.offset, to); }
void X86Assembler_linkPointer(void *code, AssemblerLabel where, uint64_t value) { memcpy((uint8_t *)code + where.offset - 8, &value, 8); }
void X86Assembler_relinkJump(void *from, const void *to)
{
    intptr_t distance = (intptr_t)to - (intptr_t)from;
    assert(distance == (int32_t)distance);
    int32_t distance32 = (int32_t)distance;
    performJITMemcpy((uint8_t *)from - 4, &distance32, 4);
}
void X86Assembler_repatchPointer(void *where, uint64_t value) { performJITMemcpy((uint8_t *)where - 8, &value, 8); }
uint64_t X86Assembler_readPointer(const void *where)
{
    uint64_t value;
    memcpy(&value, (const uint8_t *)where - 8, 8);
    return value;
}

static void replaceWithRel32Branch(uint8_t opcode, void *instructionStart, const void *to)
{
    uint8_t bytes[5] = { opcode };
    int32_t distance = (int32_t)((intptr_t)to - (intptr_t)instructionStart - 5);
    memcpy(bytes + 1, &distance, 4);
    performJITMemcpy(instructionStart, bytes, 5);
}
void X86Assembler_replaceWithJump(void *instructionStart, const void *to) { replaceWithRel32Branch(0xe9, instructionStart, to); }
void X86Assembler_replaceWithCall(void *instructionStart, const void *to) { replaceWithRel32Branch(0xe8, instructionStart, to); }

void X86Assembler_fillNops(void *base, size_t size)
{
    static const uint8_t nops[10][10] = {
        { 0x90 },
        { 0x66, 0x90 },
        { 0x0f, 0x1f, 0x00 },
        { 0x0f, 0x1f, 0x40, 0x08 },
        { 0x0f, 0x1f, 0x44, 0x00, 0x08 },
        { 0x66, 0x0f, 0x1f, 0x44, 0x00, 0x08 },
        { 0x0f, 0x1f, 0x80, 0x00, 0x02, 0x00, 0x00 },
        { 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x02, 0x00, 0x00 },
        { 0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x02, 0x00, 0x00 },
        { 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x02, 0x00, 0x00 },
    };
    uint8_t *where = base;
    while (size) {
        size_t nopSize = size < 15 ? size : 15;
        size_t numPrefixes = nopSize <= 10 ? 0 : nopSize - 10;
        memset(where, 0x66, numPrefixes);
        memcpy(where + numPrefixes, nops[nopSize - numPrefixes - 1], nopSize - numPrefixes);
        where += nopSize;
        size -= nopSize;
    }
}

void X86Assembler_replaceWithNops(void *instructionStart, size_t size)
{
    uint8_t nops[60];
    for (size_t done = 0; done < size; done += sizeof nops) {
        size_t part = size - done < sizeof nops ? size - done : sizeof nops;
        X86Assembler_fillNops(nops, part);
        performJITMemcpy((uint8_t *)instructionStart + done, nops, part);
    }
}
#endif
