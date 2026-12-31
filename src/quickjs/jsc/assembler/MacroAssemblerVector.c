/// Vectors of 128 bits: see MacroAssemblerVector.h.
#include "MacroAssemblerVector.h"
#include <assert.h>
#include <stdlib.h>

#if defined(__x86_64__) || defined(_M_X64)
#include "X86Assembler.h"
enum {
    OP2_MOVDQU_load = 0x6f, OP2_PUNPCKLQDQ = 0x6c, OP2_PSRLW_group = 0x71, OP2_PCMPEQB = 0x74, OP2_PCMPEQD_vector = 0x76, OP2_PMOVMSKB = 0xd7, OP2_PAND = 0xdb, OP2_POR = 0xeb,
    OP38_PSHUFB = 0x00, OP38_PTEST = 0x17, OP3A_PINSRQ = 0x22, group12_SRL = 2, map0F = 1, map0F38 = 2, map0F3A = 3
};
static uint32_t xmm(FPRReg reg)
{
    assert(reg >= firstFPRIndex && reg < firstFPRIndex + 16);
    return (uint32_t)reg - firstFPRIndex;
}
static void three(MacroAssembler *jit, uint32_t map, uint32_t opcode, FPRReg left, FPRReg right, FPRReg dest) { X86_vex(jit, X86_P66, map, false, opcode, xmm(dest), xmm(left), X86_r(xmm(right))); }
/// The second source in the place where a register from 8 on costs no byte.
static void commutative(MacroAssembler *jit, uint32_t opcode, FPRReg left, FPRReg right, FPRReg dest)
{
    bool swaps = xmm(right) >= 8 && xmm(left) < 8;
    three(jit, map0F, opcode, swaps ? right : left, swaps ? left : right, dest);
}

bool MacroAssembler_supportsVectorSearch(void) { return CPUFeatures_supported() & CPU_AVX; }
void loadVector_mf(MacroAssembler *jit, Address a, FPRReg dest) { X86_vex(jit, X86_PF3, map0F, false, OP2_MOVDQU_load, xmm(dest), 0, X86_m(a.base, a.offset)); }
void loadVector_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest) { X86_vex(jit, X86_PF3, map0F, false, OP2_MOVDQU_load, xmm(dest), 0, X86_x(a.base, a.index, a.scale, a.offset)); }
void moveVector_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    if (src != dest) X86Assembler_movaps_rr(jit, MacroAssembler_supportsVectorSearch(), xmm(src), xmm(dest));
}
void move128ToVector_if(MacroAssembler *jit, V128 value, FPRReg dest)
{
    move_ir(jit, TrustedImm((int64_t)value.u64x2[0]), scratchRegister);
    move64ToDouble_rf(jit, scratchRegister, dest);
    if (value.u64x2[0] == value.u64x2[1]) {
        three(jit, map0F, OP2_PUNPCKLQDQ, dest, dest, dest);
        return;
    }
    move_ir(jit, TrustedImm((int64_t)value.u64x2[1]), scratchRegister);
    X86_vex(jit, X86_P66, map0F3A, true, OP3A_PINSRQ, xmm(dest), xmm(dest), X86_r(scratchRegister));
    X86_immediate8(jit, 1);
}
void vectorAnd_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { commutative(jit, OP2_PAND, left, right, dest); }
void vectorOr_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { commutative(jit, OP2_POR, left, right, dest); }
void vectorEqual8x16_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { commutative(jit, OP2_PCMPEQB, left, right, dest); }
void vectorEqual32x4_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { commutative(jit, OP2_PCMPEQD_vector, left, right, dest); }
void vectorSwizzle_fff(MacroAssembler *jit, FPRReg a, FPRReg control, FPRReg dest) { three(jit, map0F38, OP38_PSHUFB, a, control, dest); }
void vectorUshr16x8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest)
{
    X86_vex(jit, X86_P66, map0F, false, OP2_PSRLW_group, group12_SRL, xmm(dest), X86_r(xmm(src)));
    X86_immediate8(jit, (int32_t)shift.value);
}
void vectorBitmask8x16_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { X86_vex(jit, X86_P66, map0F, false, OP2_PMOVMSKB, dest, 0, X86_r(xmm(src))); }
Jump branchTest128_cf(MacroAssembler *jit, ResultCondition cond, FPRReg src)
{
    if (cond != Zero && cond != NonZero) abort();
    X86_vex(jit, X86_P66, map0F38, false, OP38_PTEST, xmm(src), 0, X86_r(xmm(src)));
    return (Jump){ .label = X86Assembler_jCC(jit, cond == Zero ? ConditionE : ConditionNE), .type = Jump_Linkable };
}
#else
#include "ARM64Assembler.h"
enum {
    Vector_CMEQ_16B = 0x6e208c00, Vector_CMEQ_4S = 0x6ea08c00, Vector_CMTST_16B = 0x4e208c00, Vector_TBL_16B = 0x4e000000, Vector_TBL2_16B = 0x4e002000, Vector_USHR_16B = 0x6f000400,
    Vector_SHRN_8B = 0x0f008400, Vector_DUP_2D_element0 = 0x4e080400, Vector_INS_D1 = 0x4e181c00
};
static uint32_t q(FPRReg reg)
{
    assert(reg >= firstFPRIndex && reg < firstFPRIndex + 32);
    return (uint32_t)reg - firstFPRIndex;
}
static void three(MacroAssembler *jit, uint32_t word, FPRReg left, FPRReg right, FPRReg dest) { ARM64Assembler_insn(jit, word | q(right) << 16 | q(left) << 5 | q(dest)); }
static void shiftRight(MacroAssembler *jit, uint32_t word, FPRReg src, Imm shift, FPRReg dest)
{
    if (shift.value < 1 || shift.value > 8) abort();
    ARM64Assembler_insn(jit, word | (uint32_t)(16 - shift.value) << 16 | q(src) << 5 | q(dest));
}

bool MacroAssembler_supportsVectorSearch(void) { return true; }
void move128ToVector_if(MacroAssembler *jit, V128 value, FPRReg dest)
{
    move_ir(jit, TrustedImm((int64_t)value.u64x2[0]), scratchRegister);
    move64ToDouble_rf(jit, scratchRegister, dest);
    if (value.u64x2[0] == value.u64x2[1]) ARM64Assembler_insn(jit, Vector_DUP_2D_element0 | q(dest) << 5 | q(dest));
    else {
        move_ir(jit, TrustedImm((int64_t)value.u64x2[1]), scratchRegister);
        ARM64Assembler_insn(jit, Vector_INS_D1 | (uint32_t)scratchRegister << 5 | q(dest));
    }
    MacroAssembler_invalidateAllTempRegisters(jit);
}
void vectorAnd_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { three(jit, Vector_AND | Vector_16B, left, right, dest); }
void vectorOr_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { three(jit, Vector_ORR | Vector_16B, left, right, dest); }
void vectorEqual8x16_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { three(jit, Vector_CMEQ_16B, left, right, dest); }
void vectorEqual32x4_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { three(jit, Vector_CMEQ_4S, left, right, dest); }
void vectorSwizzle_fff(MacroAssembler *jit, FPRReg a, FPRReg control, FPRReg dest) { three(jit, Vector_TBL_16B, a, control, dest); }
void vectorSwizzle2_ffff(MacroAssembler *jit, FPRReg a, FPRReg b, FPRReg control, FPRReg dest)
{
    if (q(b) != (q(a) + 1) % 32) abort();
    three(jit, Vector_TBL2_16B, a, control, dest);
}
void vectorUshrInt8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest) { shiftRight(jit, Vector_USHR_16B, src, shift, dest); }
void vectorTest8x16_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest) { three(jit, Vector_CMTST_16B, left, right, dest); }
void vectorShrnInt8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest) { shiftRight(jit, Vector_SHRN_8B, src, shift, dest); }
#endif
