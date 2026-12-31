/// Border 5: registers, MacroAssembler, LinkBuffer, ExecutableAllocator. From the behaviour of assembler/* and of jit/GPRInfo.h, FPRInfo.h, Reg.h, RegisterSet, RegisterAtOffset*,
/// AssemblyHelpers, CCallHelpers, ExecutableAllocator, ExecutableMemoryHandle.h. All of them are under BSD.
///
/// One name of MacroAssembler with several forms of operands is one row in `opcodes.def` and one function for each form: add64_rr(jit, src, dest), add64_rrr(jit, a, b, dest),
/// add64_ir(jit, imm, dest), add64_mr(jit, address, dest). The letters say the operands in their order: r register, i number, m Address, x BaseIndex, a AbsoluteAddress, f float
/// register, c condition. Air calls MacroAssembler_emit() with the operands as data.
#ifndef LOKMA_ASSEMBLER_H
#define LOKMA_ASSEMBLER_H
#include "wtf.h"

/// Reg::index(): general registers from 0, floating point from 32.
typedef uint8_t Reg;
typedef Reg GPRReg, FPRReg;
enum { InvalidReg = 0xff, firstFPRIndex = 32 };
typedef enum Width { Width8, Width16, Width32, Width64, Width128 } Width;
/// RegisterSet with widths: `upper` are the registers whose upper half of 128 bits counts too.
typedef struct RegisterSet { uint64_t bits, upper; } RegisterSet;
#define RegisterSet_bit(reg) (UINT64_C(1) << (reg))

#if defined(__x86_64__) || defined(_M_X64)
enum { X86_eax, X86_ecx, X86_edx, X86_ebx, X86_esp, X86_ebp, X86_esi, X86_edi, X86_r8, X86_r9, X86_r10, X86_r11, X86_r12, X86_r13, X86_r14, X86_r15 };
enum {
    callFrameRegister = X86_ebp, stackPointerRegister = X86_esp, scratchRegister = X86_r11, scratchRegister2 = InvalidReg, fpTempRegister = firstFPRIndex + 15,
    regT0 = X86_eax, regT1 = X86_esi, regT2 = X86_edx, regT3 = X86_ecx, regT4 = X86_r8, regT5 = X86_r10, regT6 = X86_edi, regT7 = X86_r9,
    regCS0 = X86_ebx, regCS1 = X86_r12, regCS2 = X86_r13, regCS3 = X86_r14, regCS4 = X86_r15,
    metadataTableRegister = regCS1, jitDataRegister = regCS2, numberTagRegister = regCS3, notCellMaskRegister = regCS4,
    argumentGPR0 = X86_edi, argumentGPR1 = X86_esi, argumentGPR2 = X86_edx, argumentGPR3 = X86_ecx, argumentGPR4 = X86_r8, argumentGPR5 = X86_r9,
    returnValueGPR = X86_eax, returnValueGPR2 = X86_edx, nonPreservedNonReturnGPR = X86_r10, nonPreservedNonArgumentGPR0 = X86_r10, nonPreservedNonArgumentGPR1 = X86_eax,
    handlerGPR = nonPreservedNonArgumentGPR1, patchpointScratchRegister = scratchRegister, returnValueFPR = firstFPRIndex, nonPreservedNonArgumentFPR0 = firstFPRIndex + 8,
    NUMBER_OF_ARGUMENT_REGISTERS = 6, NUMBER_OF_CALLEE_SAVES_REGISTERS = 5, GPRInfo_numberOfRegisters = 10, FPRInfo_numberOfRegisters = 15,
};
#else
enum {
    callFrameRegister = 29, linkRegister = 30, stackPointerRegister = 31, scratchRegister = 16, scratchRegister2 = 17, fpTempRegister = firstFPRIndex + 31,
    regT0 = 0, regT1, regT2, regT3, regT4, regT5, regT6, regT7, regT8, regT9, regT10, regT11, regT12, regT13, regT14, regT15,
    regCS0 = 19, regCS1, regCS2, regCS3, regCS4, regCS5, regCS6, regCS7, regCS8, regCS9,
    metadataTableRegister = regCS6, jitDataRegister = regCS7, numberTagRegister = regCS8, notCellMaskRegister = regCS9,
    argumentGPR0 = 0, argumentGPR1, argumentGPR2, argumentGPR3, argumentGPR4, argumentGPR5, argumentGPR6, argumentGPR7,
    returnValueGPR = 0, returnValueGPR2 = 1, nonPreservedNonReturnGPR = 2, nonPreservedNonArgumentGPR0 = 8, nonPreservedNonArgumentGPR1 = 9,
    handlerGPR = nonPreservedNonArgumentGPR1, dataTempRegister = scratchRegister, memoryTempRegister = scratchRegister2, patchpointScratchRegister = scratchRegister,
    returnValueFPR = firstFPRIndex, nonPreservedNonArgumentFPR0 = firstFPRIndex + 16,
    NUMBER_OF_ARGUMENT_REGISTERS = 8, NUMBER_OF_CALLEE_SAVES_REGISTERS = 18, GPRInfo_numberOfRegisters = 16, FPRInfo_numberOfRegisters = 23,
};
#endif
enum { numberOfArgumentFPRs = 8, FPRInfo_InvalidIndex = -1 };
/// GPRInfo::toRegister, FPRInfo::toRegister: the registers that DFG gives out, by number. x64: regT0 to regT7, regCS0, regCS1; xmm0 to xmm14. arm64: x0 to x15; q0 to q7, then q16 to q30, so the number
/// of a floating point register is not its index there: q8 to q15 belong to the caller.
static inline Reg GPRInfo_toRegister(uint32_t index)
{
#if defined(__x86_64__) || defined(_M_X64)
    static const uint8_t registers[GPRInfo_numberOfRegisters] = { regT0, regT1, regT2, regT3, regT4, regT5, regT6, regT7, regCS0, regCS1 };
    return registers[index];
#else
    return (Reg)index;
#endif
}
static inline Reg FPRInfo_toRegister(uint32_t index)
{
#if defined(__x86_64__) || defined(_M_X64)
    return (Reg)(firstFPRIndex + index);
#else
    return (Reg)(firstFPRIndex + (index < 8 ? index : index + 8));
#endif
}
RegisterSet RegisterSet_calleeSaveRegisters(void), RegisterSet_vmCalleeSaveRegisters(void), RegisterSet_llintBaselineCalleeSaveRegisters(void), RegisterSet_dfgCalleeSaveRegisters(void),
    RegisterSet_ftlCalleeSaveRegisters(void), RegisterSet_allGPRs(void), RegisterSet_allFPRs(void), RegisterSet_reservedHardwareRegisters(void), RegisterSet_macroClobberedGPRs(void),
    RegisterSet_registersToSaveForCCall(RegisterSet live), RegisterSet_registersToSaveForJSCall(RegisterSet live);
/// Where a frame has saved what its code uses of the callee's registers, in bytes from the frame pointer.
typedef struct RegisterAtOffset { Reg reg; Width width; int32_t offset; } RegisterAtOffset;
typedef struct RegisterAtOffsetList { uint32_t count; RegisterAtOffset registers[]; } RegisterAtOffsetList;

typedef struct Address { GPRReg base; int32_t offset; } Address;
typedef enum Scale { TimesOne, TimesTwo, TimesFour, TimesEight } Scale;
/// MacroAssembler::Extend: how the index is widened before it is shifted. Only arm64 has it, and only loads, stores and their like take it. None is 0 here, so a BaseIndex without it is the usual one.
typedef enum Extend { Extend_None, Extend_ZExt32, Extend_SExt32 } Extend;
typedef struct BaseIndex { GPRReg base, index; uint8_t scale; int32_t offset; uint8_t extend; } BaseIndex;
typedef struct AbsoluteAddress { const void *ptr; } AbsoluteAddress;
/// Imm32 and Imm64 come from a script, TrustedImm from us: only the first may be blinded.
typedef struct Imm { int64_t value; bool isTrusted; } Imm;
static inline Imm TrustedImm(int64_t v) { return (Imm){ v, true }; }
static inline Imm ScriptImm(int64_t v) { return (Imm){ v, false }; }

/// The numbers of the three lists of conditions are ours: JavaScriptCore's are the codes of each processor. Whoever writes an instruction translates them, nobody else looks at the number.
typedef enum RelationalCondition { Equal, NotEqual, Above, AboveOrEqual, Below, BelowOrEqual, GreaterThan, GreaterThanOrEqual, LessThan, LessThanOrEqual } RelationalCondition;
typedef enum ResultCondition { Carry, Overflow, Signed, PositiveOrZero, Zero, NonZero } ResultCondition;
typedef enum StatusCondition { Success, Failure } StatusCondition;
typedef enum DoubleCondition {
    DoubleEqualAndOrdered, DoubleNotEqualAndOrdered, DoubleGreaterThanAndOrdered, DoubleGreaterThanOrEqualAndOrdered, DoubleLessThanAndOrdered, DoubleLessThanOrEqualAndOrdered,
    DoubleEqualOrUnordered, DoubleNotEqualOrUnordered, DoubleGreaterThanOrUnordered, DoubleGreaterThanOrEqualOrUnordered, DoubleLessThanOrUnordered, DoubleLessThanOrEqualOrUnordered,
} DoubleCondition;

typedef struct MacroAssembler MacroAssembler;
struct LocalAllocator;
typedef struct AssemblerLabel { uint32_t offset; } AssemblerLabel, Label, Call, DataLabelPtr, DataLabel32;
typedef struct Jump { AssemblerLabel label; uint8_t type, condition; Reg compareRegister; uint8_t bitNumber; } Jump;
/// A Jump of zeros is not set (Jump::isSet); JumpList_append leaves it out. From 1 on the types are those of the processor, x64 has only Jump_Linkable.
enum { Jump_NotSet, Jump_Linkable };
static inline bool Jump_isSet(Jump jump) { return jump.type != Jump_NotSet; }
typedef Vector(Jump) JumpList;
MacroAssembler *MacroAssembler_new(Arena *arena);
Arena *MacroAssembler_arena(MacroAssembler *jit);
/// Whether an instruction may use the scratch registers for itself. Two scopes, as AllowMacroScratchRegisterUsage and DisallowMacroScratchRegisterUsage: `begin` gives back what held before,
/// `end` gets it. While it is forbidden, an instruction that needs one stops a debug build, and Air gives the registers to values. On arm64 a scope that allows it again forgets what the two
/// registers held. Allowed at first. Air's generator forbids it for its whole run and allows it where Arg forms say so.
bool MacroAssembler_beginAllowScratch(MacroAssembler *jit), MacroAssembler_beginDisallowScratch(MacroAssembler *jit);
void MacroAssembler_endScratchScope(MacroAssembler *jit, bool before), MacroAssembler_invalidateAllTempRegisters(MacroAssembler *jit);
/// What the processor of this run has. Asked once in the process, before the first code is made and before other threads see it; `CPUFeatures_mask` is a test switch that takes some away.
/// Every instruction that needs one has another form for a processor without it, and a row of testmasm for both. arm64: LSE, FP16, JSCVT, dot product, SHA3, FRINTTS.
typedef enum CPUFeature {
    CPU_SSE3 = 1 << 0, CPU_SSSE3 = 1 << 1, CPU_SSE4_1 = 1 << 2, CPU_SSE4_2 = 1 << 3, CPU_POPCNT = 1 << 4, CPU_AVX = 1 << 5, CPU_F16C = 1 << 6, CPU_BMI1 = 1 << 7, CPU_AVX2 = 1 << 8,
    CPU_LZCNT = 1 << 9, CPU_FMA = 1 << 10, CPU_ARM64_LSE = 1 << 16, CPU_ARM64_FP16 = 1 << 17, CPU_ARM64_JSCVT = 1 << 18, CPU_ARM64_DotProd = 1 << 19, CPU_ARM64_SHA3 = 1 << 20,
    CPU_ARM64_FRINTTS = 1 << 21,
} CPUFeature;
uint32_t CPUFeatures_supported(void);
extern uint32_t CPUFeatures_mask;

/// One operand of an Air instruction once its registers are known (Air::Arg, Tmp gone). `value` is the number, the condition, or the Extend of an Arg_Index. BitImm and scalar FPImm are Arg_Imm (an FPImm
/// with its bits). Arg_ZeroReg is ZeroReg, arm64 alone, with `reg` zeroRegister: a kind of its own, because that number is also the one of v31.
typedef enum ArgKind { Arg_Invalid, Arg_Reg, Arg_Imm, Arg_BigImm, Arg_Addr, Arg_Index, Arg_PreIndex, Arg_PostIndex, Arg_RelCond, Arg_ResCond, Arg_DoubleCond, Arg_StatusCond, Arg_Width, Arg_SIMDInfo, Arg_ZeroReg } ArgKind;
typedef struct EmitArg { uint8_t kind; Reg reg; Reg index; uint8_t scale; int32_t offset; int64_t value; } EmitArg;
/// `opcodes.def` has a row AIR_OPCODE(name, attributes) for each opcode and rows AIR_FORM for what it takes. Made after AirOpcode.opcodes.
typedef enum AirOpcode {
#define AIR_OPCODE(name, ...) Air_##name,
#if __has_include("opcodes.def")
#include "opcodes.def"
#endif
#undef AIR_OPCODE
    AirOpcode_count
} AirOpcode;
/// Inst::generate for all but the special ones. A branch gives its Jump. The operands have to be a form of the row (Air_isValidFormOf); one that has none here ends the process. Made by tools/air-emit.ts
/// out of `opcodes.def`: jsc/assembler/MacroAssemblerEmit.c. The opcodes for vectors but the moves have no functions yet.
Jump MacroAssembler_emit(MacroAssembler *jit, AirOpcode opcode, uint32_t count, const EmitArg *args);

Label MacroAssembler_label(MacroAssembler *jit);
/// watchpointLabel: at least maxJumpReplacementSize() bytes lie between it and the next label that somebody can jump to.
Label MacroAssembler_watchpointLabel(MacroAssembler *jit);
Label MacroAssembler_align(MacroAssembler *jit, uint32_t alignment);
Jump MacroAssembler_jump(MacroAssembler *jit);
void Jump_link(MacroAssembler *jit, Jump from), Jump_linkTo(MacroAssembler *jit, Jump from, Label to);
void JumpList_append(MacroAssembler *jit, JumpList *list, Jump jump);
void JumpList_link(MacroAssembler *jit, JumpList *list), JumpList_linkTo(MacroAssembler *jit, JumpList *list, Label to);
Call MacroAssembler_nearCall(MacroAssembler *jit), MacroAssembler_nearTailCall(MacroAssembler *jit), MacroAssembler_threadSafePatchableNearCall(MacroAssembler *jit);
void MacroAssembler_callOperation(MacroAssembler *jit, const void *operation);
DataLabelPtr MacroAssembler_moveWithPatch(MacroAssembler *jit, uint64_t initial, GPRReg dest);
/// Jumps that somebody turns later with MacroAssembler_repatchJump(): never shortened on arm64. replaceWithNops() and replaceWithJump() overwrite finished code; patchableJumpSize() is what a jump takes.
Jump MacroAssembler_patchableJump(MacroAssembler *jit);
Call MacroAssembler_threadSafePatchableNearTailCall(MacroAssembler *jit);
DataLabelPtr storePtrWithPatch_im(MacroAssembler *jit, uint64_t initial, Address a);
Jump patchableBranch32_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right);
Jump patchableBranch64_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right);
Jump patchableBranch64_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right);
Jump patchableBranch8_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump patchableBranch32_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump patchableBranch64_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump patchableBranchTest32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask);
uint32_t MacroAssembler_patchableJumpSize(void), MacroAssembler_maxJumpReplacementSize(void);
void MacroAssembler_replaceWithNops(void *label, uint32_t size);
/// A call in the place of finished code, callReplacementSize() bytes long. A place of FTL calls its stub with it (the stubs of the FTL).
void MacroAssembler_replaceWithCall(void *label, const void *target);
uint32_t MacroAssembler_callReplacementSize(void);

/// The forms, the same names for both processors. One form takes numbers of 32 and of 64 bits and is as short as the number allows; `move32_ir` is move(TrustedImm32), `move_ir` move(TrustedImm64)
/// and move(TrustedImmPtr), `signExtend32To64_ir` signExtend32ToPtr. A form that a processor has no use for does not exist there: which it has says `opcodes.def`.
void move32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void move_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void move32WithoutClobberingFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void moveWithoutClobberingFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void move_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void swap_rr(MacroAssembler *jit, GPRReg a, GPRReg b);
void swap32_rr(MacroAssembler *jit, GPRReg a, GPRReg b);
void swap32_rm(MacroAssembler *jit, GPRReg src, Address dest);
void zeroExtend32ToWord_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void signExtend32To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void zeroExtend8To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void signExtend8To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void signExtend8To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void zeroExtend16To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void signExtend16To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void signExtend16To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void moveDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void moveZeroToDouble_f(MacroAssembler *jit, FPRReg dest);
void moveZeroToFloat_f(MacroAssembler *jit, FPRReg dest);
void move64ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void moveDoubleTo64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void move32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void moveFloatTo32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void load8_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void loadDouble_mf(MacroAssembler *jit, Address a, FPRReg dest);
void loadDouble_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest);
void loadDouble_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void loadFloat_mf(MacroAssembler *jit, Address a, FPRReg dest);
void loadFloat_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest);
void storeDouble_fm(MacroAssembler *jit, FPRReg src, Address a);
void storeDouble_fx(MacroAssembler *jit, FPRReg src, BaseIndex a);
void storeDouble_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a);
void storeFloat_fm(MacroAssembler *jit, FPRReg src, Address a);
void storeFloat_fx(MacroAssembler *jit, FPRReg src, BaseIndex a);
void store8_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void store32_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void store64_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void store8_im(MacroAssembler *jit, Imm imm, Address a);
void store8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void store8_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void store16_im(MacroAssembler *jit, Imm imm, Address a);
void store16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void store32_im(MacroAssembler *jit, Imm imm, Address a);
void store32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void store32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void store64_im(MacroAssembler *jit, Imm imm, Address a);
void store64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void store64_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void push_r(MacroAssembler *jit, GPRReg src);
void push_i(MacroAssembler *jit, Imm imm);
void push_m(MacroAssembler *jit, Address a);
void pop_r(MacroAssembler *jit, GPRReg dest);
void farJump_r(MacroAssembler *jit, GPRReg target);
void farJump_m(MacroAssembler *jit, Address a);
void farJump_x(MacroAssembler *jit, BaseIndex a);
void farJump_i(MacroAssembler *jit, const void *target);
void emitNops(MacroAssembler *jit, uint32_t size);
Call call_r(MacroAssembler *jit, GPRReg target);
void call_m(MacroAssembler *jit, Address a);
void ret(MacroAssembler *jit);
void breakpoint(MacroAssembler *jit);
void nop(MacroAssembler *jit);
Jump branch32_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right);
Jump branch32_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right);
Jump branch32_crm(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right);
Jump branch32_cmr(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right);
Jump branch32_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump branch32_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right);
Jump branch8_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump branch8_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right);
Jump branch16_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
Jump branch16_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right);
Jump branchTest32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask);
Jump branchTest32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask);
Jump branchTest32_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask);
Jump branchTest32_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask);
Jump branchTest32_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask);
Jump branchTest8_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask);
Jump branchTest8_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask);
Jump branchTest16_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask);
Jump branchTest16_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask);
Jump branchTest64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask);
Jump branchTest64_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask);
Jump branchTest64_cmr(MacroAssembler *jit, ResultCondition cond, Address a, GPRReg reg);
Jump branchTest64_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask);
Jump branchTest64_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask);
Jump branchTest64_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask);
Jump branch64_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right);
Jump branch64_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right);
Jump branch64_crm(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right);
Jump branch64_cmr(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right);
Jump branch64_cxr(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, GPRReg right);
Jump branch64_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right);
void compare32_crrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg dest);
void compare32_crir(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest);
void compare64_crrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg dest);
void compare64_crir(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest);
void test32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask, GPRReg dest);
void test32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask, GPRReg dest);
void signExtend32To64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void zeroExtend32ToWord_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void swap64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void move_mmr(MacroAssembler *jit, Address src, Address dest, GPRReg temp);
void move32_mmr(MacroAssembler *jit, Address src, Address dest, GPRReg temp);
void moveDouble_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp);
void moveFloat_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp);
void swap64_rm(MacroAssembler *jit, GPRReg src, Address dest);
void add8_rm(MacroAssembler *jit, GPRReg src, Address a);
void add8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void add8_im(MacroAssembler *jit, Imm imm, Address a);
void add8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void add16_rm(MacroAssembler *jit, GPRReg src, Address a);
void add16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void add16_im(MacroAssembler *jit, Imm imm, Address a);
void add16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void add32_rm(MacroAssembler *jit, GPRReg src, Address a);
void add32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void add32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void add32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void add32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void add32_im(MacroAssembler *jit, Imm imm, Address a);
void add32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void add64_rm(MacroAssembler *jit, GPRReg src, Address a);
void add64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void add64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void add64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void add64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void add64_im(MacroAssembler *jit, Imm imm, Address a);
void add64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void sub8_rm(MacroAssembler *jit, GPRReg src, Address a);
void sub8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void sub8_im(MacroAssembler *jit, Imm imm, Address a);
void sub8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void sub16_rm(MacroAssembler *jit, GPRReg src, Address a);
void sub16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void sub16_im(MacroAssembler *jit, Imm imm, Address a);
void sub16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void sub32_rm(MacroAssembler *jit, GPRReg src, Address a);
void sub32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void sub32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void sub32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void sub32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void sub32_im(MacroAssembler *jit, Imm imm, Address a);
void sub32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void sub64_rm(MacroAssembler *jit, GPRReg src, Address a);
void sub64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void sub64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void sub64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void sub64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void sub64_im(MacroAssembler *jit, Imm imm, Address a);
void sub64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void and8_rm(MacroAssembler *jit, GPRReg src, Address a);
void and8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void and8_im(MacroAssembler *jit, Imm imm, Address a);
void and8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void and16_rm(MacroAssembler *jit, GPRReg src, Address a);
void and16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void and16_mr(MacroAssembler *jit, Address a, GPRReg dest);
void and16_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void and16_im(MacroAssembler *jit, Imm imm, Address a);
void and16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void and32_rm(MacroAssembler *jit, GPRReg src, Address a);
void and32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void and32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void and32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void and32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void and32_im(MacroAssembler *jit, Imm imm, Address a);
void and32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void and64_rm(MacroAssembler *jit, GPRReg src, Address a);
void and64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void and64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void and64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void and64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void and64_im(MacroAssembler *jit, Imm imm, Address a);
void and64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void or8_rm(MacroAssembler *jit, GPRReg src, Address a);
void or8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void or8_im(MacroAssembler *jit, Imm imm, Address a);
void or8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void or16_rm(MacroAssembler *jit, GPRReg src, Address a);
void or16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void or16_im(MacroAssembler *jit, Imm imm, Address a);
void or16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void or32_rm(MacroAssembler *jit, GPRReg src, Address a);
void or32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void or32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void or32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void or32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void or32_im(MacroAssembler *jit, Imm imm, Address a);
void or32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void or64_rm(MacroAssembler *jit, GPRReg src, Address a);
void or64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void or64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void or64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void or64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void or64_im(MacroAssembler *jit, Imm imm, Address a);
void or64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void xor8_rm(MacroAssembler *jit, GPRReg src, Address a);
void xor8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void xor8_im(MacroAssembler *jit, Imm imm, Address a);
void xor8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void xor16_rm(MacroAssembler *jit, GPRReg src, Address a);
void xor16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void xor16_im(MacroAssembler *jit, Imm imm, Address a);
void xor16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void xor32_rm(MacroAssembler *jit, GPRReg src, Address a);
void xor32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void xor32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void xor32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void xor32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void xor32_im(MacroAssembler *jit, Imm imm, Address a);
void xor32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void xor64_rm(MacroAssembler *jit, GPRReg src, Address a);
void xor64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void xor64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void xor64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void xor64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void xor64_im(MacroAssembler *jit, Imm imm, Address a);
void xor64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void add32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void sub32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void or32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void not32_r(MacroAssembler *jit, GPRReg dest);
void not64_r(MacroAssembler *jit, GPRReg dest);
void neg32_r(MacroAssembler *jit, GPRReg dest);
void neg64_r(MacroAssembler *jit, GPRReg dest);
void not32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void neg32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void neg64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void xor32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void add64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void sub64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void or64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void xor64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void add32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void add64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void getEffectiveAddress_mr(MacroAssembler *jit, Address a, GPRReg dest);
void addPtrNoFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void getEffectiveAddress_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void add32_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void add64_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void sub32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void sub64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void sub32_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void sub64_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void and32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void and64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void and32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest);
void and32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest);
void or32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void or64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void or32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest);
void or32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest);
void xor32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void xor64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void xor32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest);
void xor32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest);
void and32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void and32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void and64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void and64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void or32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void or64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void xor32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void xor64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void not8_m(MacroAssembler *jit, Address a);
void not8_x(MacroAssembler *jit, BaseIndex a);
void not16_m(MacroAssembler *jit, Address a);
void not16_x(MacroAssembler *jit, BaseIndex a);
void not32_m(MacroAssembler *jit, Address a);
void not32_x(MacroAssembler *jit, BaseIndex a);
void not64_m(MacroAssembler *jit, Address a);
void not64_x(MacroAssembler *jit, BaseIndex a);
void neg8_m(MacroAssembler *jit, Address a);
void neg8_x(MacroAssembler *jit, BaseIndex a);
void neg16_m(MacroAssembler *jit, Address a);
void neg16_x(MacroAssembler *jit, BaseIndex a);
void neg32_m(MacroAssembler *jit, Address a);
void neg32_x(MacroAssembler *jit, BaseIndex a);
void neg64_m(MacroAssembler *jit, Address a);
void neg64_x(MacroAssembler *jit, BaseIndex a);
void add32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void add64_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void and32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void or32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void or16_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void or8_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void sub32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void or32_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void or16_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void or8_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void add32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void add64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void mul32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void mul64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void mul32_mr(MacroAssembler *jit, Address src, GPRReg dest);
void mul32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void mul32_rrr(MacroAssembler *jit, GPRReg src1, GPRReg src2, GPRReg dest);
void mul64_rrr(MacroAssembler *jit, GPRReg src1, GPRReg src2, GPRReg dest);
void mul32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest);
void mul32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest);
void lshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void lshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void lshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void lshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void lshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest);
void lshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void lshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void lshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void lshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void lshift64_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest);
void rshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void rshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest);
void rshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void urshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void urshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void urshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void urshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void urshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest);
void urshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void urshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void urshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void urshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void rotateRight32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rotateRight32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rotateRight32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rotateRight32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void rotateRight64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rotateRight64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rotateRight64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rotateRight64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void rotateLeft32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rotateLeft32_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rotateLeft32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rotateLeft32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void rotateLeft64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest);
void rotateLeft64_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void rotateLeft64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest);
void rotateLeft64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest);
void countLeadingZeros32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countLeadingZeros32_mr(MacroAssembler *jit, Address src, GPRReg dest);
void countTrailingZeros32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countPopulation32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countPopulation32_mr(MacroAssembler *jit, Address src, GPRReg dest);
void countLeadingZeros64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countLeadingZeros64_mr(MacroAssembler *jit, Address src, GPRReg dest);
void countTrailingZeros64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countPopulation64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countPopulation64_mr(MacroAssembler *jit, Address src, GPRReg dest);
void byteSwap32_r(MacroAssembler *jit, GPRReg dest);
void byteSwap64_r(MacroAssembler *jit, GPRReg dest);
void byteSwap16_r(MacroAssembler *jit, GPRReg dest);
Jump branchAdd32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchAdd32_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest);
Jump branchAdd32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest);
Jump branchAdd32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest);
Jump branchAdd32_cim(MacroAssembler *jit, ResultCondition cond, Imm imm, Address dest);
Jump branchAdd32_crm(MacroAssembler *jit, ResultCondition cond, GPRReg src, Address dest);
Jump branchAdd32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchAdd32_cmrr(MacroAssembler *jit, ResultCondition cond, Address op1, GPRReg op2, GPRReg dest);
Jump branchAdd32_crmr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, Address src2, GPRReg dest);
Jump branchAdd64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchAdd64_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest);
Jump branchAdd64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest);
Jump branchAdd64_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest);
Jump branchAdd64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchAdd64_cmrr(MacroAssembler *jit, ResultCondition cond, Address op1, GPRReg op2, GPRReg dest);
Jump branchAdd64_crmr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, Address src2, GPRReg dest);
Jump branchSub32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchSub32_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest);
Jump branchSub32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest);
Jump branchSub32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest);
Jump branchSub32_cim(MacroAssembler *jit, ResultCondition cond, Imm imm, Address dest);
Jump branchSub32_crm(MacroAssembler *jit, ResultCondition cond, GPRReg src, Address dest);
Jump branchSub32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchSub64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchSub64_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest);
Jump branchSub64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest);
Jump branchSub64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchAdd32_cia(MacroAssembler *jit, ResultCondition cond, Imm imm, AbsoluteAddress a);
Jump branchMul32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchMul32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchNeg32_cr(MacroAssembler *jit, ResultCondition cond, GPRReg dest);
Jump branchMul64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchMul64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest);
Jump branchNeg64_cr(MacroAssembler *jit, ResultCondition cond, GPRReg dest);
Jump branchMul32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest);
Jump branchMul32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest);
Jump branchOr32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchTestBit32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm bit);
Jump branchTestBit32_cmi(MacroAssembler *jit, ResultCondition cond, Address value, Imm bit);
Jump branchTestBit32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg bit);
Jump branchTestBit64_cri(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm bit);
Jump branchTestBit64_cmi(MacroAssembler *jit, ResultCondition cond, Address value, Imm bit);
Jump branchTestBit64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg bit);
Jump branch8_cai(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, Imm right);
Jump branch16_cai(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, Imm right);
Jump branchTest8_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask);
Jump branchTest16_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask);
Jump branch64_car(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right);
Jump branch32_car(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right);
Jump branch64_cmm(MacroAssembler *jit, RelationalCondition cond, Address left, Address right);
Jump branchPtrWithPatch_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, DataLabelPtr *label, uint64_t initial);
Jump branchPtrWithPatch_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, DataLabelPtr *label, uint64_t initial);
void test32_cmir(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest);
void test8_cmir(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest);
void test64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg dest);
void test64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg dest);
void compare8_cmir(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, GPRReg dest);
void memoryFence(MacroAssembler *jit);
void storeFence(MacroAssembler *jit);
void loadFence(MacroAssembler *jit);
void xchg8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchg8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchgAdd8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAdd8_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAdd8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicSub8_im(MacroAssembler *jit, Imm imm, Address a);
void atomicSub8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAnd8_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAnd8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicOr8_im(MacroAssembler *jit, Imm imm, Address a);
void atomicOr8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXor8_im(MacroAssembler *jit, Imm imm, Address a);
void atomicXor8_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicNeg8_m(MacroAssembler *jit, Address a);
void atomicNot8_m(MacroAssembler *jit, Address a);
void xchg8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchg8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchgAdd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAdd8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAdd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicSub8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicSub8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAnd8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAnd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicOr8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicOr8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXor8_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicXor8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicNeg8_x(MacroAssembler *jit, BaseIndex a);
void atomicNot8_x(MacroAssembler *jit, BaseIndex a);
void xchg16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchg16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchgAdd16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAdd16_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAdd16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicSub16_im(MacroAssembler *jit, Imm imm, Address a);
void atomicSub16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAnd16_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAnd16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicOr16_im(MacroAssembler *jit, Imm imm, Address a);
void atomicOr16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXor16_im(MacroAssembler *jit, Imm imm, Address a);
void atomicXor16_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicNeg16_m(MacroAssembler *jit, Address a);
void atomicNot16_m(MacroAssembler *jit, Address a);
void xchg16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchg16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchgAdd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAdd16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAdd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicSub16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicSub16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAnd16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAnd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicOr16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicOr16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXor16_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicXor16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicNeg16_x(MacroAssembler *jit, BaseIndex a);
void atomicNot16_x(MacroAssembler *jit, BaseIndex a);
void xchg32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchg32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchgAdd32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAdd32_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAdd32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicSub32_im(MacroAssembler *jit, Imm imm, Address a);
void atomicSub32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAnd32_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAnd32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicOr32_im(MacroAssembler *jit, Imm imm, Address a);
void atomicOr32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXor32_im(MacroAssembler *jit, Imm imm, Address a);
void atomicXor32_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicNeg32_m(MacroAssembler *jit, Address a);
void atomicNot32_m(MacroAssembler *jit, Address a);
void xchg32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchg32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchgAdd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAdd32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAdd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicSub32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicSub32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAnd32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAnd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicOr32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicOr32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXor32_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicXor32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicNeg32_x(MacroAssembler *jit, BaseIndex a);
void atomicNot32_x(MacroAssembler *jit, BaseIndex a);
void xchg64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchg64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXchgAdd64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAdd64_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAdd64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicSub64_im(MacroAssembler *jit, Imm imm, Address a);
void atomicSub64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicAnd64_im(MacroAssembler *jit, Imm imm, Address a);
void atomicAnd64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicOr64_im(MacroAssembler *jit, Imm imm, Address a);
void atomicOr64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicXor64_im(MacroAssembler *jit, Imm imm, Address a);
void atomicXor64_rm(MacroAssembler *jit, GPRReg value, Address a);
void atomicNeg64_m(MacroAssembler *jit, Address a);
void atomicNot64_m(MacroAssembler *jit, Address a);
void xchg64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchg64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXchgAdd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAdd64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAdd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicSub64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicSub64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicAnd64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicAnd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicOr64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicOr64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicXor64_ix(MacroAssembler *jit, Imm imm, BaseIndex a);
void atomicXor64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a);
void atomicNeg64_x(MacroAssembler *jit, BaseIndex a);
void atomicNot64_x(MacroAssembler *jit, BaseIndex a);
void atomicStrongCAS8_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS8_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
Jump branchAtomicStrongCAS8_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS8_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS8_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
Jump branchAtomicStrongCAS8_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS16_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS16_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
Jump branchAtomicStrongCAS16_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS16_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS16_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
Jump branchAtomicStrongCAS16_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS32_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS32_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
Jump branchAtomicStrongCAS32_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS32_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS32_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
Jump branchAtomicStrongCAS32_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS64_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS64_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
Jump branchAtomicStrongCAS64_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a);
void atomicStrongCAS64_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void atomicStrongCAS64_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
Jump branchAtomicStrongCAS64_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a);
void moveConditionally32_crrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg src, GPRReg dest);
void moveConditionally32_crrrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionally32_crirrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest32_crrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg src, GPRReg dest);
void moveConditionallyTest32_crirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg src, GPRReg dest);
void moveConditionallyTest32_crrrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest32_crirrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionally64_crrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg src, GPRReg dest);
void moveConditionally64_crrrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionally64_crirrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest64_crrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg src, GPRReg dest);
void moveConditionallyTest64_crirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg src, GPRReg dest);
void moveConditionallyTest64_crrrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest64_crirrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionally32_criirr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, Imm thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest32_crrirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, Imm thenCase, GPRReg elseCase, GPRReg dest);
void moveConditionallyTest32_criirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, Imm thenCase, GPRReg elseCase, GPRReg dest);
void moveDoubleConditionally32_crrfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally32_crifff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally32_cmifff(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally32_crmfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally32_cmrfff(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally32_cxifff(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_crrfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_crifff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_crmfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_cmrfff(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_cmifff(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionally64_cxrfff(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest32_crrfff(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest32_crifff(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest32_cmifff(MacroAssembler *jit, ResultCondition cond, Address value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest32_cxifff(MacroAssembler *jit, ResultCondition cond, BaseIndex value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest64_crrfff(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest64_crifff(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest64_cmifff(MacroAssembler *jit, ResultCondition cond, Address value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest64_cmrfff(MacroAssembler *jit, ResultCondition cond, Address value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void moveDoubleConditionallyTest64_cxifff(MacroAssembler *jit, ResultCondition cond, BaseIndex value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
Jump branchDouble_cff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right);
void compareDouble_cffr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest);
void moveConditionallyDouble_cffrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg src, GPRReg dest);
void moveConditionallyDouble_cffrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveDoubleConditionallyDouble_cfffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
Jump branchFloat_cff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right);
void compareFloat_cffr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest);
void moveConditionallyFloat_cffrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg src, GPRReg dest);
void moveConditionallyFloat_cffrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveDoubleConditionallyFloat_cfffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void addDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void addDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void addDouble_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest);
void addDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void addDouble_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest);
void addDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void mulDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void mulDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void mulDouble_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest);
void mulDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void mulDouble_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest);
void mulDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void subDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void subDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void subDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void subDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void subDouble_fxf(MacroAssembler *jit, FPRReg op1, BaseIndex op2, FPRReg dest);
void divDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void divDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void divDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
/// Whole numbers of 64 bits in registers for floating point (paddq, psubq; add and sub of d registers): DFG and FTL box and unbox doubles with them. dest = left + right, left - right.
void add64_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
void sub64_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest);
void andDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void andDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void orDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void orDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void xorDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void xorDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void sqrtDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void sqrtDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void roundTowardNearestIntDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void floorDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void floorDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void ceilDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void ceilDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void truncDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void roundTowardZeroDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void roundTowardZeroDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void convertInt32ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertInt32ToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncateDoubleToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void convertInt64ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertInt64ToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncateDoubleToInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void truncateDoubleToUint32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void convertUInt32ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertUInt64ToDouble_rfr(MacroAssembler *jit, GPRReg src, FPRReg dest, GPRReg temp);
void truncateDoubleToUint64_frff(MacroAssembler *jit, FPRReg src, GPRReg dest, FPRReg temp, FPRReg int64Min);
void addFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void addFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void addFloat_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest);
void addFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void addFloat_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest);
void addFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void mulFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void mulFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void mulFloat_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest);
void mulFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void mulFloat_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest);
void mulFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void subFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void subFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void subFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void subFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest);
void subFloat_fxf(MacroAssembler *jit, FPRReg op1, BaseIndex op2, FPRReg dest);
void divFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void divFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void divFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void andFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void andFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void orFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void orFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void xorFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest);
void xorFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void sqrtFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void sqrtFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void roundTowardNearestIntFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void floorFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void floorFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void ceilFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void ceilFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void truncFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void roundTowardZeroFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void roundTowardZeroFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void convertInt32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertInt32ToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncateFloatToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void convertInt64ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertInt64ToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void truncateFloatToInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void truncateFloatToUint32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void convertUInt32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void convertUInt64ToFloat_rfr(MacroAssembler *jit, GPRReg src, FPRReg dest, GPRReg temp);
void truncateFloatToUint64_frff(MacroAssembler *jit, FPRReg src, GPRReg dest, FPRReg temp, FPRReg int64Min);
void convertDoubleToFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void convertDoubleToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest);
void convertFloatToDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void convertFloatToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest);
void addDouble_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void convertInt32ToDouble_if(MacroAssembler *jit, Imm imm, FPRReg dest);
void swapDouble_ff(MacroAssembler *jit, FPRReg a, FPRReg b);
void absDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void absFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void negateDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void negateFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void move32ToFloat_if(MacroAssembler *jit, Imm imm, FPRReg dest);
void move64ToDouble_if(MacroAssembler *jit, Imm imm, FPRReg dest);
Jump branchTruncateDoubleToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest, bool ifSuccessful);
Jump branchTruncateDoubleToInt32ViaInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void branchConvertDoubleToInt32(MacroAssembler *jit, FPRReg src, GPRReg dest, JumpList *failureCases, FPRReg fpTemp, bool negZeroCheck);
Jump branchDoubleNonZero_ff(MacroAssembler *jit, FPRReg value, FPRReg temp);
Jump branchDoubleZeroOrNaN_ff(MacroAssembler *jit, FPRReg value, FPRReg temp);
void abortWithReason(MacroAssembler *jit, uint32_t reason);
/// What B3 calls besides: a return that says which register it reads, the place that nobody reaches (reason B3Oops), and an address in two additions.
void retVoid(MacroAssembler *jit), ret32_r(MacroAssembler *jit, GPRReg value), ret64_r(MacroAssembler *jit, GPRReg value), retFloat_f(MacroAssembler *jit, FPRReg value), retDouble_f(MacroAssembler *jit, FPRReg value);
void oops(MacroAssembler *jit);
void lea32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void lea64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load8_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load8_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load8SignedExtendTo32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load8SignedExtendTo32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load8SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load8SignedExtendTo64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load16_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load16_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load16SignedExtendTo32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load16SignedExtendTo32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load16SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load16SignedExtendTo64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load32SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load32SignedExtendTo64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void load64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void load64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void store8_rm(MacroAssembler *jit, GPRReg src, Address a);
void store8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void store16_rm(MacroAssembler *jit, GPRReg src, Address a);
void store16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void store32_rm(MacroAssembler *jit, GPRReg src, Address a);
void store32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void store64_rm(MacroAssembler *jit, GPRReg src, Address a);
void store64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void loadVector_mf(MacroAssembler *jit, Address a, FPRReg dest);
void loadVector_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest);
void storeVector_fm(MacroAssembler *jit, FPRReg src, Address a);
void storeVector_fx(MacroAssembler *jit, FPRReg src, BaseIndex a);
void moveVector_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp);
void moveVector_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
/// Numbers of 16 bits. Without them (x64 without F16C, arm64 without FP16) nobody may ask for the rest: the caller stays with C, as JavaScriptCore's Repatch, parser and Fixup do.
/// convertDoubleToFloat16_ff rounds once; on x64 it uses the scratch register and fpTempRegister, and `src` is neither fpTempRegister nor, unless they are one register, changed.
bool MacroAssembler_supportsFloat16(void);
void convertDoubleToFloat16_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void convertFloat16ToDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest);
void loadFloat16_mf(MacroAssembler *jit, Address a, FPRReg dest);
void loadFloat16_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest);
void loadFloat16_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void storeFloat16_fm(MacroAssembler *jit, FPRReg src, Address a);
void storeFloat16_fx(MacroAssembler *jit, FPRReg src, BaseIndex a);
void moveZeroToFloat16_f(MacroAssembler *jit, FPRReg dest);
void move16ToFloat16_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void moveFloat16To16_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);

#if defined(__x86_64__) || defined(_M_X64)
void x86Lea32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void x86Lea64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void x86Lea32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void x86Lea64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void x86MulHigh32_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx);
void x86MulHigh64_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx);
void x86UMulHigh32_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx);
void x86UMulHigh64_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx);
void x86Div32_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator);
void x86Div64_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator);
void x86UDiv32_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator);
void x86UDiv64_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator);
void x86ConvertToDoubleWord32_rr(MacroAssembler *jit, GPRReg eax, GPRReg edx);
void x86ConvertToQuadWord64_rr(MacroAssembler *jit, GPRReg eax, GPRReg edx);
#else
/// arm64 alone. A register of zeros (ZeroReg of Air) is `zeroRegister`, 63: a number of the general bank only, it stands in no RegisterSet. The two addresses that move their base have letters of
/// their own: p PreIndex, q PostIndex. A `Call` of a near tail call has the last bit of its offset set (the label is the jump itself, that of a call lies behind it).
enum { zeroRegister = 63 };
typedef struct PreIndexAddress { GPRReg base; int32_t index; } PreIndexAddress;
typedef struct PostIndexAddress { GPRReg base; int32_t index; } PostIndexAddress;
void zeroExtend48ToWord_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void load16_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load8SignedExtendTo32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load16SignedExtendTo32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void store16_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a);
void loadFloat_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void loadVector_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void storeFloat_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a);
void storeVector_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a);
void store16_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a);
void load32_pr(MacroAssembler *jit, PreIndexAddress a, GPRReg dest);
void load32_qr(MacroAssembler *jit, PostIndexAddress a, GPRReg dest);
void store32_rp(MacroAssembler *jit, GPRReg src, PreIndexAddress a);
void store32_rq(MacroAssembler *jit, GPRReg src, PostIndexAddress a);
void load64_pr(MacroAssembler *jit, PreIndexAddress a, GPRReg dest);
void load64_qr(MacroAssembler *jit, PostIndexAddress a, GPRReg dest);
void store64_rp(MacroAssembler *jit, GPRReg src, PreIndexAddress a);
void store64_rq(MacroAssembler *jit, GPRReg src, PostIndexAddress a);
void loadPair32_mrr(MacroAssembler *jit, Address a, GPRReg dest1, GPRReg dest2);
void storePair32_rrm(MacroAssembler *jit, GPRReg src1, GPRReg src2, Address a);
void loadPair64_mrr(MacroAssembler *jit, Address a, GPRReg dest1, GPRReg dest2);
void storePair64_rrm(MacroAssembler *jit, GPRReg src1, GPRReg src2, Address a);
void loadPair64_prr(MacroAssembler *jit, PreIndexAddress a, GPRReg dest1, GPRReg dest2);
void loadPair64_qrr(MacroAssembler *jit, PostIndexAddress a, GPRReg dest1, GPRReg dest2);
void storePair64_rrp(MacroAssembler *jit, GPRReg src1, GPRReg src2, PreIndexAddress a);
void storePair64_rrq(MacroAssembler *jit, GPRReg src1, GPRReg src2, PostIndexAddress a);
void loadPairFloat_mff(MacroAssembler *jit, Address a, FPRReg dest1, FPRReg dest2);
void storePairFloat_ffm(MacroAssembler *jit, FPRReg src1, FPRReg src2, Address a);
void loadPairDouble_mff(MacroAssembler *jit, Address a, FPRReg dest1, FPRReg dest2);
void storePairDouble_ffm(MacroAssembler *jit, FPRReg src1, FPRReg src2, Address a);
void pushPair_rr(MacroAssembler *jit, GPRReg src1, GPRReg src2);
void popPair_rr(MacroAssembler *jit, GPRReg dest1, GPRReg dest2);
void pushToSave_r(MacroAssembler *jit, GPRReg src);
void popToRestore_r(MacroAssembler *jit, GPRReg dest);
void pushToSave_m(MacroAssembler *jit, Address a);
void pushToSave_i(MacroAssembler *jit, Imm imm);
void pushToSave_f(MacroAssembler *jit, FPRReg src);
void popToRestore_f(MacroAssembler *jit, FPRReg dest);
void addZeroExtend64_rrr(MacroAssembler *jit, GPRReg src, GPRReg srcExtend, GPRReg dest);
void addSignExtend64_rrr(MacroAssembler *jit, GPRReg src, GPRReg srcExtend, GPRReg dest);
void reverseBits32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void depend32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void not64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void reverseBits64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void depend64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void countPopulation32_rrf(MacroAssembler *jit, GPRReg src, GPRReg dest, FPRReg temp);
void countPopulation64_rrf(MacroAssembler *jit, GPRReg src, GPRReg dest, FPRReg temp);
void lshift32_mrr(MacroAssembler *jit, Address src, GPRReg amount, GPRReg dest);
void lshift64_mrr(MacroAssembler *jit, Address src, GPRReg amount, GPRReg dest);
void multiplyAdd32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest);
void multiplySub32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest);
void multiplyNeg32_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void div32_rrr(MacroAssembler *jit, GPRReg dividend, GPRReg divisor, GPRReg dest);
void uDiv32_rrr(MacroAssembler *jit, GPRReg dividend, GPRReg divisor, GPRReg dest);
void multiplyAdd64_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest);
void multiplySub64_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest);
void multiplyNeg64_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void div64_rrr(MacroAssembler *jit, GPRReg dividend, GPRReg divisor, GPRReg dest);
void uDiv64_rrr(MacroAssembler *jit, GPRReg dividend, GPRReg divisor, GPRReg dest);
void multiplyAddSignExtend32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest);
void multiplySubSignExtend32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest);
void multiplyNegSignExtend32_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void multiplySignExtend32_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void multiplyAddZeroExtend32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest);
void multiplySubZeroExtend32_rrrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest);
void multiplyNegZeroExtend32_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void multiplyZeroExtend32_rrr(MacroAssembler *jit, GPRReg l, GPRReg r, GPRReg dest);
void mulHigh32_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void uMulHigh32_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void mulHigh64_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void uMulHigh64_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest);
void extractUnsignedBitfield32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void extractSignedBitfield32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void extractInsertBitfieldAtLowEnd32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertUnsignedBitfieldInZero32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertSignedBitfieldInZero32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertBitField32_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void clearBitField32_iir(MacroAssembler *jit, Imm lsb, Imm width, GPRReg dest);
void clearBitsWithMask32_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void orNot32_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void xorNot32_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void extractRegister32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm lsb, GPRReg dest);
void extractUnsignedBitfield64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void extractSignedBitfield64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void extractInsertBitfieldAtLowEnd64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertUnsignedBitfieldInZero64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertSignedBitfieldInZero64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void insertBitField64_riir(MacroAssembler *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest);
void clearBitField64_iir(MacroAssembler *jit, Imm lsb, Imm width, GPRReg dest);
void clearBitsWithMask64_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void orNot64_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void xorNot64_rrr(MacroAssembler *jit, GPRReg src, GPRReg mask, GPRReg dest);
void extractRegister64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm lsb, GPRReg dest);
void addLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void addRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void addUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskLeftShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskUnsignedRightShift32_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void addLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void addRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void addUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void subUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void andUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void orUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void xorNotUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskLeftShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void clearBitsWithMaskUnsignedRightShift64_rrir(MacroAssembler *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest);
void farJump_a(MacroAssembler *jit, AbsoluteAddress a);
Jump branch64LeftShift_crri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, Imm amount);
Jump branch32_cai(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, Imm right);
void compareOnFlags32_rr(MacroAssembler *jit, GPRReg left, GPRReg right);
void compareOnFlags32_ri(MacroAssembler *jit, GPRReg left, Imm right);
void compareConditionallyOnFlags32_rric(MacroAssembler *jit, GPRReg left, GPRReg right, Imm nzcv, RelationalCondition cond);
void compareConditionallyOnFlags32_riic(MacroAssembler *jit, GPRReg left, Imm right, Imm nzcv, RelationalCondition cond);
void compareOnFlags64_rr(MacroAssembler *jit, GPRReg left, GPRReg right);
void compareOnFlags64_ri(MacroAssembler *jit, GPRReg left, Imm right);
void compareConditionallyOnFlags64_rric(MacroAssembler *jit, GPRReg left, GPRReg right, Imm nzcv, RelationalCondition cond);
void compareConditionallyOnFlags64_riic(MacroAssembler *jit, GPRReg left, Imm right, Imm nzcv, RelationalCondition cond);
void compare32_cmrr(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right, GPRReg dest);
Jump branchOnFlags_c(MacroAssembler *jit, RelationalCondition cond);
void setOnFlags_cr(MacroAssembler *jit, RelationalCondition cond, GPRReg dest);
void setCarry_r(MacroAssembler *jit, GPRReg dest);
void addOneConditionally32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest);
Jump branchMul64_crrrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg scratch1, GPRReg dest);
void multiplyNegDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
Jump branchDoubleWithZero_cf(MacroAssembler *jit, DoubleCondition cond, FPRReg left);
void compareDoubleWithZero_cfr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg dest);
void moveConditionallyDoubleWithZero_cfrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg src, GPRReg dest);
void moveConditionallyDoubleWithZero_cfrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveDoubleConditionallyDoubleWithZero_cffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void compareOnFlagsDouble_ff(MacroAssembler *jit, FPRReg left, FPRReg right);
void compareConditionallyOnFlagsDouble_ffic(MacroAssembler *jit, FPRReg left, FPRReg right, Imm nzcv, RelationalCondition cond);
void convertUInt64ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void truncateDoubleToUint64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void multiplyNegFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
Jump branchFloatWithZero_cf(MacroAssembler *jit, DoubleCondition cond, FPRReg left);
void compareFloatWithZero_cfr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg dest);
void moveConditionallyFloatWithZero_cfrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg src, GPRReg dest);
void moveConditionallyFloatWithZero_cfrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, GPRReg thenCase, GPRReg elseCase, GPRReg dest);
void moveDoubleConditionallyFloatWithZero_cffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg thenCase, FPRReg elseCase, FPRReg dest);
void compareOnFlagsFloat_ff(MacroAssembler *jit, FPRReg left, FPRReg right);
void compareConditionallyOnFlagsFloat_ffic(MacroAssembler *jit, FPRReg left, FPRReg right, Imm nzcv, RelationalCondition cond);
void convertUInt64ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest);
void truncateFloatToUint64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void doubleMax_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void doubleMin_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void floatMax_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void floatMin_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest);
void convertInt32ToDouble_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest);
void convertDoubleToInt32UsingJavaScriptSemantics_fr(MacroAssembler *jit, FPRReg src, GPRReg dest);
void atomicRelaxedStrongCAS8_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
JumpList branchAtomicWeakCAS8_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
JumpList branchAtomicRelaxedWeakCAS8_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
void loadAcq8_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeRel8_rm(MacroAssembler *jit, GPRReg src, Address a);
void atomicRelaxedStrongCAS8_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
JumpList branchAtomicWeakCAS8_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
JumpList branchAtomicRelaxedWeakCAS8_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
void loadAcq8_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void storeRel8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void atomicXchgAdd8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgOr8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgClear8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgXor8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchg8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void loadLink8_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadLinkAcq8_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeCond8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void storeCondRel8_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicRelaxedStrongCAS16_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
JumpList branchAtomicWeakCAS16_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
JumpList branchAtomicRelaxedWeakCAS16_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
void loadAcq16_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeRel16_rm(MacroAssembler *jit, GPRReg src, Address a);
void atomicRelaxedStrongCAS16_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
JumpList branchAtomicWeakCAS16_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
JumpList branchAtomicRelaxedWeakCAS16_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
void loadAcq16_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void storeRel16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void atomicXchgAdd16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgOr16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgClear16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgXor16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchg16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void loadLink16_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadLinkAcq16_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeCond16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void storeCondRel16_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicRelaxedStrongCAS32_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
JumpList branchAtomicWeakCAS32_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
JumpList branchAtomicRelaxedWeakCAS32_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
void loadAcq32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeRel32_rm(MacroAssembler *jit, GPRReg src, Address a);
void atomicRelaxedStrongCAS32_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
JumpList branchAtomicWeakCAS32_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
JumpList branchAtomicRelaxedWeakCAS32_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
void loadAcq32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void storeRel32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void atomicXchgAdd32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgOr32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgClear32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgXor32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchg32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void loadLink32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadLinkAcq32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeCond32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void storeCondRel32_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicRelaxedStrongCAS64_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest);
JumpList branchAtomicWeakCAS64_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
JumpList branchAtomicRelaxedWeakCAS64_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, Address a);
void loadAcq64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeRel64_rm(MacroAssembler *jit, GPRReg src, Address a);
void atomicRelaxedStrongCAS64_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest);
JumpList branchAtomicWeakCAS64_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
JumpList branchAtomicRelaxedWeakCAS64_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, BaseIndex a);
void loadAcq64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest);
void storeRel64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a);
void atomicXchgAdd64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgOr64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgClear64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchgXor64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void atomicXchg64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void loadLink64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadLinkAcq64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void storeCond64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void storeCondRel64_rmr(MacroAssembler *jit, GPRReg src, Address a, GPRReg dest);
void loadAcq8SignedExtendTo32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadAcq8SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadAcq16SignedExtendTo32_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadAcq16SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void loadAcq32SignedExtendTo64_mr(MacroAssembler *jit, Address a, GPRReg dest);
void add32AndSetFlags_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void add32AndSetFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void add32AndSetFlags_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void sub32AndSetFlags_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void test32_ri(MacroAssembler *jit, GPRReg reg, Imm mask);
void add64AndSetFlags_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void add64AndSetFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void add64AndSetFlags_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void sub64AndSetFlags_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void test64_ri(MacroAssembler *jit, GPRReg reg, Imm mask);
void and32AndSetFlags_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest);
void and32AndSetFlags_rr(MacroAssembler *jit, GPRReg src, GPRReg dest);
void and32AndSetFlags_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest);
void and32AndSetFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest);
void addCarry64_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
void subBorrow64_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest);
Jump branch_c(MacroAssembler *jit, ResultCondition cond);
Jump branchSub32_cr(MacroAssembler *jit, ResultCondition cond, GPRReg dest);
void transfer64_qq(MacroAssembler *jit, PostIndexAddress src, PostIndexAddress dest);
void transferPair64_qq(MacroAssembler *jit, PostIndexAddress src, PostIndexAddress dest);
void pushToSaveImmediateWithoutTouchingRegisters_i(MacroAssembler *jit, Imm imm);
void storeFloat16_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a);
void load16SignedExtendTo64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load8SignedExtendTo64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
void load32SignedExtendTo64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest);
#endif

/// The names with Ptr: both processors have pointers of 64 bits.
#define loadPtr_ar load64_ar
#define loadPtr_mr load64_mr
#define loadPtr_xr load64_xr
#define storePtr_ia store64_ia
#define storePtr_im store64_im
#define storePtr_ix store64_ix
#define storePtr_ra store64_ra
#define storePtr_rm store64_rm
#define storePtr_rx store64_rx
#define addPtr_ar add64_ar
#define addPtr_ia add64_ia
#define addPtr_im add64_im
#define addPtr_ir add64_ir
#define addPtr_irr add64_irr
#define addPtr_ix add64_ix
#define addPtr_mr add64_mr
#define addPtr_rm add64_rm
#define addPtr_rr add64_rr
#define addPtr_rrr add64_rrr
#define addPtr_rx add64_rx
#define addPtr_xr add64_xr
#define subPtr_im sub64_im
#define subPtr_ir sub64_ir
#define subPtr_ix sub64_ix
#define subPtr_mr sub64_mr
#define subPtr_rir sub64_rir
#define subPtr_rm sub64_rm
#define subPtr_rr sub64_rr
#define subPtr_rrr sub64_rrr
#define subPtr_rx sub64_rx
#define subPtr_xr sub64_xr
#define andPtr_im and64_im
#define andPtr_ir and64_ir
#define andPtr_irr and64_irr
#define andPtr_ix and64_ix
#define andPtr_mr and64_mr
#define andPtr_rm and64_rm
#define andPtr_rr and64_rr
#define andPtr_rrr and64_rrr
#define andPtr_rx and64_rx
#define andPtr_xr and64_xr
#define orPtr_im or64_im
#define orPtr_ir or64_ir
#define orPtr_irr or64_irr
#define orPtr_ix or64_ix
#define orPtr_mr or64_mr
#define orPtr_rm or64_rm
#define orPtr_rr or64_rr
#define orPtr_rrr or64_rrr
#define orPtr_rx or64_rx
#define orPtr_xr or64_xr
#define xorPtr_im xor64_im
#define xorPtr_ir xor64_ir
#define xorPtr_irr xor64_irr
#define xorPtr_ix xor64_ix
#define xorPtr_mr xor64_mr
#define xorPtr_rm xor64_rm
#define xorPtr_rr xor64_rr
#define xorPtr_rrr xor64_rrr
#define xorPtr_rx xor64_rx
#define xorPtr_xr xor64_xr
#define lshiftPtr_ir lshift64_ir
#define lshiftPtr_irr lshift64_irr
#define lshiftPtr_rir lshift64_rir
#define lshiftPtr_rr lshift64_rr
#define lshiftPtr_rrr lshift64_rrr
#define rshiftPtr_ir rshift64_ir
#define rshiftPtr_rir rshift64_rir
#define rshiftPtr_rr rshift64_rr
#define rshiftPtr_rrr rshift64_rrr
#define urshiftPtr_ir urshift64_ir
#define urshiftPtr_rir urshift64_rir
#define urshiftPtr_rr urshift64_rr
#define urshiftPtr_rrr urshift64_rrr
#define negPtr_m neg64_m
#define negPtr_r neg64_r
#define negPtr_rr neg64_rr
#define negPtr_x neg64_x
#define comparePtr_crir compare64_crir
#define comparePtr_crrr compare64_crrr
#define branchPtr_car branch64_car
#define branchPtr_cmi branch64_cmi
#define branchPtr_cmm branch64_cmm
#define branchPtr_cmr branch64_cmr
#define branchPtr_cri branch64_cri
#define branchPtr_crm branch64_crm
#define branchPtr_crr branch64_crr
#define branchPtr_cxr branch64_cxr
#define branchTestPtr_cai branchTest64_cai
#define branchTestPtr_cmi branchTest64_cmi
#define branchTestPtr_cmr branchTest64_cmr
#define branchTestPtr_cri branchTest64_cri
#define branchTestPtr_crr branchTest64_crr
#define branchTestPtr_cxi branchTest64_cxi
#define branchAddPtr_cir branchAdd64_cir
#define branchAddPtr_cmr branchAdd64_cmr
#define branchAddPtr_cmrr branchAdd64_cmrr
#define branchAddPtr_crir branchAdd64_crir
#define branchAddPtr_crmr branchAdd64_crmr
#define branchAddPtr_crr branchAdd64_crr
#define branchAddPtr_crrr branchAdd64_crrr
#define branchSubPtr_cir branchSub64_cir
#define branchSubPtr_crir branchSub64_crir
#define branchSubPtr_crr branchSub64_crr
#define branchSubPtr_crrr branchSub64_crrr
#define signExtend32ToPtr_ir signExtend32To64_ir
#define signExtend32ToPtr_rr signExtend32To64_rr

/// AssemblyHelpers and CCallHelpers: the ones that more than one block calls. Each other block adds its own beside them.
void emitFunctionPrologue(MacroAssembler *jit), emitFunctionEpilogue(MacroAssembler *jit), emitFunctionEpilogueWithEmptyFrame(MacroAssembler *jit);
void emitSaveCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list), emitRestoreCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list);
void emitMaterializeTagCheckRegisters(MacroAssembler *jit);
void copyCalleeSavesToEntryFrameCalleeSavesBuffer(MacroAssembler *jit, GPRReg topEntryFrame), restoreCalleeSavesFromEntryFrameCalleeSavesBuffer(MacroAssembler *jit, GPRReg topEntryFrame);
/// setupArguments: a parallel move into the registers of C, then the call. `prepareCallOperation` stores the frame as VM.topCallFrame.
void setupArguments(MacroAssembler *jit, uint32_t count, const EmitArg *args);
void prepareCallOperation(MacroAssembler *jit, VM *vm);
/// Behind an operation: a jump if `exceptionReg` is not 0. That is returnValueGPR2 for one with a value and returnValueGPR for one without; InvalidReg asks VM.exception, else `vm` is not looked at.
Jump emitExceptionCheck(MacroAssembler *jit, VM *vm, GPRReg exceptionReg);
Jump branchIfNotCell(MacroAssembler *jit, GPRReg v), branchIfCell(MacroAssembler *jit, GPRReg v), branchIfNotInt32(MacroAssembler *jit, GPRReg v), branchIfInt32(MacroAssembler *jit, GPRReg v);
Jump branchIfNotNumber(MacroAssembler *jit, GPRReg v), branchIfNotOther(MacroAssembler *jit, GPRReg v, GPRReg temp), branchIfNotBoolean(MacroAssembler *jit, GPRReg v, GPRReg temp);
Jump branchIfType(MacroAssembler *jit, GPRReg cell, uint8_t first, uint8_t last), branchIfNotType(MacroAssembler *jit, GPRReg cell, uint8_t first, uint8_t last);
Jump branchIfNotObject(MacroAssembler *jit, GPRReg cell), branchIfNotString(MacroAssembler *jit, GPRReg cell), branchIfRopeStringImpl(MacroAssembler *jit, GPRReg impl);
void boxDouble(MacroAssembler *jit, FPRReg f, GPRReg to), unboxDouble(MacroAssembler *jit, GPRReg from, GPRReg temp, FPRReg to), purifyNaN_ff(MacroAssembler *jit, FPRReg from, FPRReg to);
void boxInt32(MacroAssembler *jit, GPRReg from, GPRReg to);
void emitLoadStructure(MacroAssembler *jit, GPRReg cell, GPRReg dest);
/// The barrier: a jump past the slow way if `cell` is not black. The slow way calls operationWriteBarrierSlowPath.
Jump barrierBranch(MacroAssembler *jit, VM *vm, GPRReg cell, GPRReg scratch);
void mutatorFence(MacroAssembler *jit, VM *vm);
void nukeStructureAndStoreButterfly(MacroAssembler *jit, VM *vm, GPRReg butterfly, GPRReg object);
/// The free list of a LocalAllocator: emitAllocate() and emitAllocateJSCell() of jsc/jit/AssemblyHelpers.h. `slow` gets the jump when the list is empty.
void emitAllocateVariableSized(MacroAssembler *jit, struct LocalAllocator *const *table, GPRReg size, GPRReg result, GPRReg scratch1, GPRReg scratch2, JumpList *slow);

/// BinarySwitch: a tree of comparisons for a set of keys, for `switch`, polymorphic caches and calls. Int32 or pointer keys, signed or not; runs of neighbours become `below`. `advance` writes the next
/// comparison and gives the case that is reached, or false at the end; `fallThrough` then has the jumps of all others.
typedef struct BinarySwitch BinarySwitch;
BinarySwitch *BinarySwitch_new(MacroAssembler *jit, GPRReg value, const int64_t *cases, uint32_t count, bool isPointer);
bool BinarySwitch_advance(BinarySwitch *s, uint32_t *caseIndex);
JumpList *BinarySwitch_fallThrough(BinarySwitch *s);
/// SetupVarargsFrame: how large the frame for `f(...list)` is, with room for `length` and the alignment, and the copying of the caller's own arguments from the last to the first, because both may
/// overlap. `slow` gets the jump for more than the limit and for a stack without room.
void emitSetVarargsFrame(MacroAssembler *jit, GPRReg lengthGPR, bool lengthIncludesThis, GPRReg numUsedSlotsGPR, GPRReg resultGPR);
void emitSetupVarargsFrameFastCase(MacroAssembler *jit, VM *vm, GPRReg numUsedSlotsGPR, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, uint32_t firstVarArgOffset, JumpList *slow);

/// Memory for code. A handle is counted; the count goes up and down on the thread of the runtime only.
typedef struct ExecutableMemoryHandle { uint8_t *start; uint32_t size, refCount; } ExecutableMemoryHandle;
typedef enum LinkBufferProfile {
    Profile_Baseline, Profile_DFG, Profile_FTL, Profile_DFGOSREntry, Profile_DFGOSRExit, Profile_FTLOSRExit, Profile_InlineCache, Profile_JumpIsland, Profile_Thunk, Profile_LLIntThunk,
    Profile_DFGThunk, Profile_FTLThunk, Profile_WasmThunk, Profile_ExtraCTIThunk, Profile_WasmOMG, Profile_WasmBBQ, Profile_YarrJIT, Profile_Uncategorized, numberOfProfiles
} LinkBufferProfile;
typedef enum JITCompilationEffort { JITCompilationCanFail, JITCompilationMustSucceed } JITCompilationEffort;
typedef struct LinkBuffer LinkBuffer;
/// Takes memory, compacts branches (arm64), resolves distances, copies. NULL without room if it can fail, and the compile ends as JavaScriptCore's does; with JITCompilationMustSucceed the quarter that is kept back is used too, and then the process ends. A compiler thread may do it: it writes only what nobody runs yet.
LinkBuffer *LinkBuffer_new(MacroAssembler *jit, VM *vm, LinkBufferProfile profile, JITCompilationEffort effort);
void LinkBuffer_link(LinkBuffer *l, Call call, const void *target), LinkBuffer_linkJump(LinkBuffer *l, Jump jump, const void *target);
void *LinkBuffer_locationOf(LinkBuffer *l, Label label);
/// NULL after JITCompilationCanFail if the system refuses the right to write (one address): it counts as no memory for code, the function stays in its tier. The memory is given back, the tasks have
/// run and what they wrote goes with the plan. For code that must succeed the process ends, as in LinkBuffer_new(), so only who said JITCompilationCanFail has to ask.
ExecutableMemoryHandle *LinkBuffer_finalizeCode(LinkBuffer *l, const char *simpleName);
void ExecutableMemoryHandle_deref(VM *vm, ExecutableMemoryHandle *h);
/// On the thread of the runtime, in code that may run.
void MacroAssembler_repatchNearCall(void *call, const void *target), MacroAssembler_repatchPointer(void *label, uint64_t value), MacroAssembler_replaceWithJump(void *label, const void *target), MacroAssembler_replaceWithVMHalt(void *label),
    MacroAssembler_repatchJump(void *jump, const void *target);
double ExecutableAllocator_memoryPressureMultiplier(VM *vm, size_t addedMemoryUsage);
bool ExecutableAllocator_underMemoryPressure(VM *vm);
#endif
