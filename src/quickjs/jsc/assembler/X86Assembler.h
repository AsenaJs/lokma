/// The x64 encoder. Names of the instructions are those of X86Assembler.h of JavaScriptCore (two-clause BSD), `X86Assembler::movq_rr` is `X86Assembler_movq_rr` with the object first;
/// operands stand in JavaScriptCore's order (AT&T: sources first). The letters: r register, m base and offset, x base, index, scale and offset, a absolute address, i number.
#ifndef LOKMA_X86_ASSEMBLER_H
#define LOKMA_X86_ASSEMBLER_H
#include "AssemblerBuffer.h"

typedef enum X86Condition {
    ConditionO, ConditionNO, ConditionB, ConditionAE, ConditionE, ConditionNE, ConditionBE, ConditionA,
    ConditionS, ConditionNS, ConditionP, ConditionNP, ConditionL, ConditionGE, ConditionLE, ConditionG,
    ConditionC = ConditionB, ConditionNC = ConditionAE,
} X86Condition;

typedef enum X86OperandKind { X86Operand_Register, X86Operand_Base, X86Operand_BaseIndex, X86Operand_Address } X86OperandKind;
typedef struct X86Operand { uint8_t kind, base, index, scale; int32_t offset; } X86Operand;
static inline X86Operand X86_r(uint32_t reg) { return (X86Operand){ X86Operand_Register, (uint8_t)reg, 0, 0, 0 }; }
static inline X86Operand X86_m(uint32_t base, int32_t offset) { return (X86Operand){ X86Operand_Base, (uint8_t)base, 0, 0, offset }; }
static inline X86Operand X86_x(uint32_t base, uint32_t index, uint32_t scale, int32_t offset) { return (X86Operand){ X86Operand_BaseIndex, (uint8_t)base, (uint8_t)index, (uint8_t)scale, offset }; }
static inline X86Operand X86_a(uint32_t address) { return (X86Operand){ X86Operand_Address, 0, 0, 0, (int32_t)address }; }

/// X86_W: REX.W. X86_P66, X86_PF2, X86_PF3: the prefix before REX. X86_BYTE_REG, X86_BYTE_RM: that operand is a byte register, so that spl, bpl, sil, dil want a REX.
enum { X86_W = 1, X86_P66 = 2, X86_PF2 = 4, X86_PF3 = 8, X86_BYTE_REG = 16, X86_BYTE_RM = 32 };
/// The opcode with its bytes in order: 0x89, 0x0faf, 0x0f3a0b.
void X86_instruction(MacroAssembler *jit, uint32_t flags, uint32_t opcode, uint32_t reg, X86Operand rm);
/// The opcodes that carry their register in their last three bits.
void X86_plusRegister(MacroAssembler *jit, uint32_t flags, uint32_t opcode, uint32_t reg);
void X86_opcodeOnly(MacroAssembler *jit, uint32_t flags, uint32_t opcode);
/// VEX. `pp` is 0, X86_P66, X86_PF3 or X86_PF2, `vvvv` the second source or 0.
void X86_vex(MacroAssembler *jit, uint32_t pp, uint32_t map, bool w, uint32_t opcode, uint32_t reg, uint32_t vvvv, X86Operand rm);
static inline void X86_immediate8(MacroAssembler *jit, int32_t v) { AssemblerBuffer_putByte(jit, (uint32_t)v); }
static inline void X86_immediate16(MacroAssembler *jit, int32_t v) { AssemblerBuffer_putShort(jit, (uint32_t)v); }
static inline void X86_immediate32(MacroAssembler *jit, int32_t v) { AssemblerBuffer_putInt(jit, (uint32_t)v); }
static inline void X86_immediate64(MacroAssembler *jit, int64_t v) { AssemblerBuffer_putInt64(jit, (uint64_t)v); }

#define X86_REGISTER_FORMS(M) \
    M(movq_rr, X86_W, 0x89) M(movl_rr, 0, 0x89) M(testl_rr, 0, 0x85) M(testq_rr, X86_W, 0x85) M(testw_rr, X86_P66, 0x85) \
    M(testb_rr, X86_BYTE_REG | X86_BYTE_RM, 0x84) M(cmpl_rr, 0, 0x39) M(cmpq_rr, X86_W, 0x39) M(cmpw_rr, X86_P66, 0x39) M(xorl_rr, 0, 0x31) M(xorq_rr, X86_W, 0x31)
#define X86_REGISTER_FORMS_SWAPPED(M) \
    M(movsxdq_rr, X86_W, 0x63) M(movzbl_rr, X86_BYTE_RM, 0x0fb6) M(movsbl_rr, X86_BYTE_RM, 0x0fbe) M(movzwl_rr, 0, 0x0fb7) M(movswl_rr, 0, 0x0fbf) \
    M(movsbq_rr, X86_W | X86_BYTE_RM, 0x0fbe) M(movswq_rr, X86_W, 0x0fbf)
#define X86_LOAD_FORMS(M) \
    M(movl, 0, 0x8b) M(movq, X86_W, 0x8b) M(movzbl, 0, 0x0fb6) M(movsbl, 0, 0x0fbe) M(movzwl, 0, 0x0fb7) M(movswl, 0, 0x0fbf) \
    M(movsbq, X86_W, 0x0fbe) M(movswq, X86_W, 0x0fbf) M(movslq, X86_W, 0x63) M(leaq, X86_W, 0x8d) M(leal, 0, 0x8d) M(cmpl, 0, 0x3b) M(cmpq, X86_W, 0x3b)
#define X86_STORE_FORMS(M) \
    M(movb, X86_BYTE_REG, 0x88) M(movw, X86_P66, 0x89) M(movl, 0, 0x89) M(movq, X86_W, 0x89) M(cmpl, 0, 0x39) M(cmpq, X86_W, 0x39)

#define X86_DECLARE_RR(name, flags, op) void X86Assembler_##name(MacroAssembler *jit, uint32_t src, uint32_t dst);
#define X86_DECLARE_LOAD(name, flags, op) \
    void X86Assembler_##name##_mr(MacroAssembler *jit, int32_t offset, uint32_t base, uint32_t dst); \
    void X86Assembler_##name##_mxr(MacroAssembler *jit, int32_t offset, uint32_t base, uint32_t index, uint32_t scale, uint32_t dst);
#define X86_DECLARE_STORE(name, flags, op) \
    void X86Assembler_##name##_rm(MacroAssembler *jit, uint32_t src, int32_t offset, uint32_t base); \
    void X86Assembler_##name##_rmx(MacroAssembler *jit, uint32_t src, int32_t offset, uint32_t base, uint32_t index, uint32_t scale);
X86_REGISTER_FORMS(X86_DECLARE_RR)
X86_REGISTER_FORMS_SWAPPED(X86_DECLARE_RR)
X86_LOAD_FORMS(X86_DECLARE_LOAD)
X86_STORE_FORMS(X86_DECLARE_STORE)

void X86Assembler_movl_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_mov_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_movq_i64r(MacroAssembler *jit, int64_t imm, uint32_t dst);
void X86Assembler_movb_i8m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_movw_i16m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_movl_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_movq_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_movq_mEAX(MacroAssembler *jit, const void *address);
void X86Assembler_movq_EAXm(MacroAssembler *jit, const void *address);
void X86Assembler_movl_mEAX(MacroAssembler *jit, const void *address);
void X86Assembler_movl_EAXm(MacroAssembler *jit, const void *address);
void X86Assembler_xchgl_rr(MacroAssembler *jit, uint32_t src, uint32_t dst);
void X86Assembler_xchgq_rr(MacroAssembler *jit, uint32_t src, uint32_t dst);

void X86Assembler_cmpl_ir(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_cmpq_ir(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_cmpb_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_cmpw_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_cmpl_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_cmpq_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_testl_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_testq_i32r(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_testb_i8r(MacroAssembler *jit, int32_t imm, uint32_t dst);
void X86Assembler_testb_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_testw_im(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_testl_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_testq_i32m(MacroAssembler *jit, int32_t imm, X86Operand dst);
void X86Assembler_setCC_r(MacroAssembler *jit, X86Condition cond, uint32_t dst);

void X86Assembler_push_r(MacroAssembler *jit, uint32_t reg);
void X86Assembler_pop_r(MacroAssembler *jit, uint32_t reg);
void X86Assembler_push_i32(MacroAssembler *jit, int32_t imm);
void X86Assembler_push_m(MacroAssembler *jit, int32_t offset, uint32_t base);
void X86Assembler_pop_m(MacroAssembler *jit, int32_t offset, uint32_t base);
AssemblerLabel X86Assembler_call(MacroAssembler *jit);
AssemblerLabel X86Assembler_call_r(MacroAssembler *jit, uint32_t dst);
void X86Assembler_call_m(MacroAssembler *jit, int32_t offset, uint32_t base);
AssemblerLabel X86Assembler_jmp(MacroAssembler *jit);
AssemblerLabel X86Assembler_jmp_r(MacroAssembler *jit, uint32_t dst);
void X86Assembler_jmp_m(MacroAssembler *jit, X86Operand dst);
AssemblerLabel X86Assembler_jCC(MacroAssembler *jit, X86Condition cond);
void X86Assembler_ret(MacroAssembler *jit);
void X86Assembler_int3(MacroAssembler *jit);
void X86Assembler_nop(MacroAssembler *jit);
void X86Assembler_ud2(MacroAssembler *jit);

/// Group 1 in one function for each form; `width` is 8, 16, 32 or 64. X86Assembler_group1_ir is addl_ir, addq_ir and so on.
typedef enum X86Group1 { GROUP1_OP_ADD, GROUP1_OP_OR, GROUP1_OP_ADC, GROUP1_OP_SBB, GROUP1_OP_AND, GROUP1_OP_SUB, GROUP1_OP_XOR, GROUP1_OP_CMP } X86Group1;
void X86Assembler_group1_rm(MacroAssembler *jit, X86Group1 op, uint32_t width, uint32_t src, X86Operand dst);
void X86Assembler_group1_mr(MacroAssembler *jit, X86Group1 op, uint32_t width, X86Operand src, uint32_t dst);
void X86Assembler_group1_ir(MacroAssembler *jit, X86Group1 op, uint32_t width, int32_t imm, uint32_t dst);
void X86Assembler_group1_im(MacroAssembler *jit, X86Group1 op, uint32_t width, int32_t imm, X86Operand dst);
typedef enum X86Group2 { GROUP2_OP_ROL, GROUP2_OP_ROR, GROUP2_OP_SHL = 4, GROUP2_OP_SHR = 5, GROUP2_OP_SAR = 7 } X86Group2;
void X86Assembler_shift_i8r(MacroAssembler *jit, X86Group2 op, uint32_t width, int32_t imm, uint32_t dst);
void X86Assembler_shift_CLr(MacroAssembler *jit, X86Group2 op, uint32_t width, uint32_t dst);
typedef enum X86Group3 { GROUP3_OP_NOT = 2, GROUP3_OP_NEG = 3, GROUP3_OP_MUL = 4, GROUP3_OP_IMUL = 5, GROUP3_OP_DIV = 6, GROUP3_OP_IDIV = 7 } X86Group3;
void X86Assembler_group3(MacroAssembler *jit, X86Group3 op, uint32_t width, X86Operand rm);
void X86Assembler_inc(MacroAssembler *jit, uint32_t width, X86Operand rm);
void X86Assembler_dec(MacroAssembler *jit, uint32_t width, X86Operand rm);
void X86Assembler_imul_rmr(MacroAssembler *jit, uint32_t width, X86Operand src, uint32_t dst);
void X86Assembler_imull_i32r(MacroAssembler *jit, uint32_t src, int32_t imm, uint32_t dst);
void X86Assembler_cdq(MacroAssembler *jit);
void X86Assembler_cqo(MacroAssembler *jit);
void X86Assembler_cmovq_rr(MacroAssembler *jit, X86Condition cond, uint32_t src, uint32_t dst);
void X86Assembler_bt_i8(MacroAssembler *jit, uint32_t width, int32_t bit, X86Operand rm);
void X86Assembler_bt_rr(MacroAssembler *jit, uint32_t width, uint32_t bit, uint32_t reg);
void X86Assembler_bswap_r(MacroAssembler *jit, uint32_t width, uint32_t dst);
/// lzcnt, tzcnt, popcnt, bsr, bsf: 0xf30fbd, 0xf30fbc, 0xf30fb8, 0x0fbd, 0x0fbc.
typedef enum X86BitCount { X86_LZCNT, X86_TZCNT, X86_POPCNT, X86_BSR, X86_BSF } X86BitCount;
void X86Assembler_bitCount(MacroAssembler *jit, X86BitCount op, uint32_t width, X86Operand src, uint32_t dst);
void X86Assembler_lock(MacroAssembler *jit);
void X86Assembler_xchg_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst);
void X86Assembler_xadd_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst);
void X86Assembler_cmpxchg_rm(MacroAssembler *jit, uint32_t width, uint32_t src, X86Operand dst);

/// SSE and AVX: `vex` chooses the AVX form.
/// The operations of one pattern: `pp` 0x0F `opcode`. X86Assembler_sse2 is dst = dst op src, X86Assembler_vex3 is dst = left op right as VEX; if it is `commutative`, the two change places when the
/// shorter form asks for it.
typedef enum X86FloatingOpcode {
    OP2_UCOMIS = 0x2e, OP2_CVTSI2 = 0x2a, OP2_CVTT2SI = 0x2c, OP2_MOVMSKPD = 0x50, OP2_SQRT = 0x51, OP2_AND = 0x54, OP2_OR = 0x56, OP2_XOR = 0x57, OP2_ADD = 0x58, OP2_MUL = 0x59, OP2_CVTS2S = 0x5a,
    OP2_SUB = 0x5c, OP2_DIV = 0x5e, OP2_PCMPEQD = 0x76, OP2_PADDQ = 0xd4, OP2_PSUBQ = 0xfb,
} X86FloatingOpcode;
void X86Assembler_sse2(MacroAssembler *jit, uint32_t pp, bool w, X86FloatingOpcode op, X86Operand src, uint32_t dst);
void X86Assembler_vex3(MacroAssembler *jit, uint32_t pp, bool w, X86FloatingOpcode op, bool commutative, uint32_t left, X86Operand right, uint32_t dst);
/// roundsd and roundss: 0 nearest, 1 down, 2 up, 3 to zero.
void X86Assembler_round(MacroAssembler *jit, bool vex, bool isDouble, uint32_t mode, X86Operand src, uint32_t dst);
void X86Assembler_shiftVector(MacroAssembler *jit, bool vex, bool is64, bool left, uint32_t amount, uint32_t src, uint32_t dst);
void X86Assembler_broadcast32(MacroAssembler *jit, bool vex, bool avx2, uint32_t dst);
void X86Assembler_movsd_mr(MacroAssembler *jit, bool vex, X86Operand src, uint32_t dst);
void X86Assembler_movsd_rm(MacroAssembler *jit, bool vex, uint32_t src, X86Operand dst);
void X86Assembler_movss_mr(MacroAssembler *jit, bool vex, X86Operand src, uint32_t dst);
void X86Assembler_movss_rm(MacroAssembler *jit, bool vex, uint32_t src, X86Operand dst);
void X86Assembler_movaps_rr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);
void X86Assembler_xorps_rr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);
void X86Assembler_movq_rf(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);
void X86Assembler_movq_fr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);
void X86Assembler_movd_rf(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);
void X86Assembler_movd_fr(MacroAssembler *jit, bool vex, uint32_t src, uint32_t dst);

/// F16C and what moves 16 bits, VEX alone: vcvtph2ps, vcvtps2ph to a register with the nearest value and ties to even, vpinsrw and vpextrw of place 0.
void X86Assembler_vcvtph2ps_rr(MacroAssembler *jit, uint32_t src, uint32_t dst);
void X86Assembler_vcvtps2ph_rr(MacroAssembler *jit, uint32_t src, uint32_t dst);
void X86Assembler_vpinsrw(MacroAssembler *jit, X86Operand src, uint32_t left, uint32_t dst);
void X86Assembler_vpextrw(MacroAssembler *jit, uint32_t src, X86Operand dst);
void X86Assembler_sbbl_ir(MacroAssembler *jit, int32_t imm, uint32_t dst);

AssemblerLabel X86Assembler_labelIgnoringWatchpoints(MacroAssembler *jit);
AssemblerLabel X86Assembler_label(MacroAssembler *jit);
AssemblerLabel X86Assembler_labelForWatchpoint(MacroAssembler *jit);
AssemblerLabel X86Assembler_align(MacroAssembler *jit, uint32_t alignment);
/// A test switch (ENABLE_FORCED_JIT_BLINDING): every number of a script is hidden, not one of 64.
extern bool MacroAssembler_forcedBlinding;
static inline uint32_t X86Assembler_maxJumpReplacementSize(void) { return 5; }
static inline uint32_t X86Assembler_patchableJumpSize(void) { return 5; }
/// `from` is the label behind the 32-bit distance.
void X86Assembler_linkJump(MacroAssembler *jit, AssemblerLabel from, AssemblerLabel to);
/// The same in code that has been copied, and in code that runs.
void X86Assembler_linkCode(void *code, AssemblerLabel from, const void *to);
void X86Assembler_linkPointer(void *code, AssemblerLabel where, uint64_t value);
void X86Assembler_relinkJump(void *from, const void *to);
void X86Assembler_repatchPointer(void *where, uint64_t value);
uint64_t X86Assembler_readPointer(const void *where);
void X86Assembler_replaceWithJump(void *instructionStart, const void *to), X86Assembler_replaceWithCall(void *instructionStart, const void *to);
void X86Assembler_fillNops(void *base, size_t size);
/// The same in finished code.
void X86Assembler_replaceWithNops(void *instructionStart, size_t size);
#endif
