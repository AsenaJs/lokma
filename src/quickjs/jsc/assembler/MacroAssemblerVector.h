/// The instructions for vectors of 128 bits that Yarr's search needs. After MacroAssemblerX86_64.h, MacroAssemblerARM64.h, X86Assembler.h and ARM64Assembler.h (two-clause BSD), in our own text.
/// The names are those of JavaScriptCore; where it takes a SIMDInfo, the lane is in the name. x64: only for a processor with AVX (MacroAssembler_supportsVectorSearch), as there.
#ifndef LOKMA_MACRO_ASSEMBLER_VECTOR_H
#define LOKMA_MACRO_ASSEMBLER_VECTOR_H
#include "assembler.h"

typedef union V128 { uint8_t u8x16[16]; uint32_t u32x4[4]; uint64_t u64x2[2]; } V128;

bool MacroAssembler_supportsVectorSearch(void);
/// Uses the scratch register. JavaScriptCore has shorter forms for some values; ours are a number for each half.
void move128ToVector_if(MacroAssembler *jit, V128 value, FPRReg dest);
void vectorAnd_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
void vectorOr_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
void vectorEqual8x16_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
void vectorEqual32x4_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
/// dest[i] = a[control[i]]. x64: 0 if bit 7 of control[i] is set, otherwise its low four bits count; arm64: 0 from 16 on.
void vectorSwizzle_fff(MacroAssembler *jit, FPRReg a, FPRReg control, FPRReg dest);
#if defined(__x86_64__) || defined(_M_X64)
void loadVector_mf(MacroAssembler *jit, Address a, FPRReg dest), loadVector_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest), moveVector_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void vectorUshr16x8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest);
/// Bit i of dest is the highest bit of byte i.
void vectorBitmask8x16_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
Jump branchTest128_cf(MacroAssembler *jit, ResultCondition cond, FPRReg src);
#else
/// `b` is the register behind `a`.
void vectorSwizzle2_ffff(MacroAssembler *jit, FPRReg a, FPRReg b, FPRReg control, FPRReg dest);
void vectorUshrInt8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest);
/// All bits of a byte are set if the two have a bit in common there.
void vectorTest8x16_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
/// Eight numbers of 16 bits, shifted to the right, their low bytes in the lower half.
void vectorShrnInt8_fif(MacroAssembler *jit, FPRReg src, Imm shift, FPRReg dest);
#endif
#endif
