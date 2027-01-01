/// The encodings of arm64. After ARM64Assembler.h and AssemblerCommon.h of JavaScriptCore (two-clause BSD). A register is its number, 31 is the stack pointer and ARM64_zr the register of zeros, as in
/// JavaScriptCore: an instruction asserts that it can take the one that it gets. Floating point registers count from 0 here. `sf` is 1 for 64 bits and 0 for 32.
#ifndef LOKMA_ARM64_ASSEMBLER_H
#define LOKMA_ARM64_ASSEMBLER_H
#if !defined(__x86_64__) && !defined(_M_X64)
#include <assert.h>
#include "AssemblerBuffer.h"

enum { ARM64_sp = 31, ARM64_zr = 63 };
/// Call::Tail: the label of a tail call is the jump itself, that of a call lies behind it. An offset is a multiple of 4, so its last bit says which of the two it is.
enum { ARM64_isTailCall = 1 };
typedef enum ARM64Condition {
    ConditionEQ, ConditionNE, ConditionHS, ConditionLO, ConditionMI, ConditionPL, ConditionVS, ConditionVC, ConditionHI, ConditionLS, ConditionGE, ConditionLT, ConditionGT, ConditionLE, ConditionAL,
    ConditionCS = ConditionHS, ConditionCC = ConditionLO
} ARM64Condition;
static inline ARM64Condition ARM64_invert(ARM64Condition cond) { return (ARM64Condition)(cond ^ 1); }
typedef enum ARM64Shift { LSL, LSR, ASR, ROR } ARM64Shift;
typedef enum ARM64Extend { UXTB, UXTH, UXTW, UXTX, SXTB, SXTH, SXTW, SXTX } ARM64Extend;
typedef enum ARM64Logical { Logical_AND, Logical_ORR, Logical_EOR, Logical_ANDS } ARM64Logical;
typedef enum ARM64MoveWide { MoveWide_N = 0, MoveWide_Z = 2, MoveWide_K = 3 } ARM64MoveWide;
typedef enum ARM64Bitfield { Bitfield_SBFM, Bitfield_BFM, Bitfield_UBFM } ARM64Bitfield;

/// JumpType: what a jump may become. The ones of a fixed size are never made shorter.
typedef enum ARM64JumpType {
    JumpNoCondition = 1, JumpCondition, JumpCompareAndBranch, JumpTestBit, JumpNoConditionFixedSize, JumpConditionFixedSize, JumpCompareAndBranchFixedSize, JumpTestBitFixedSize
} ARM64JumpType;
/// JumpLinkType: what LinkBuffer makes of it. `Direct` is one word.
typedef enum ARM64JumpLinkType {
    LinkInvalid, LinkJumpNoCondition, LinkJumpConditionDirect, LinkJumpCondition, LinkJumpCompareAndBranch, LinkJumpCompareAndBranchDirect, LinkJumpTestBit, LinkJumpTestBitDirect
} ARM64JumpLinkType;
bool ARM64Assembler_canCompact(ARM64JumpType type);
int32_t ARM64Assembler_jumpSizeDelta(ARM64JumpType type, ARM64JumpLinkType linkType);
/// `from` and `to` are where the jump and its destination lie in the finished code, a destination ahead at the farthest that it can be.
ARM64JumpLinkType ARM64Assembler_computeJumpType(LinkRecord *record, const uint8_t *from, const uint8_t *to);
/// The jumps in the order of their places.
LinkRecord *ARM64Assembler_jumpsToLink(MacroAssembler *jit, uint32_t *count);
/// Writes the jump at `from`; `fromInstruction` is the address at which it will run. Not only here: every function that takes both may write through a second address.
void ARM64Assembler_link(const LinkRecord *record, uint8_t *from, const uint8_t *fromInstruction, const uint8_t *to);

/// What an access to memory is made of: size, bank and kind, and the logarithm of the bytes, by which an offset is scaled.
typedef struct ARM64MemOp { uint32_t bits; uint8_t scale; } ARM64MemOp;
#define ARM64_MEMOP(size, isVector, opc, scale) ((ARM64MemOp){ (uint32_t)(size) << 30 | (uint32_t)(isVector) << 26 | (uint32_t)(opc) << 22, (scale) })
#define ARM64_ldrb ARM64_MEMOP(0, 0, 1, 0)
#define ARM64_ldrsb32 ARM64_MEMOP(0, 0, 3, 0)
#define ARM64_ldrsb64 ARM64_MEMOP(0, 0, 2, 0)
#define ARM64_ldrh ARM64_MEMOP(1, 0, 1, 1)
#define ARM64_ldrsh32 ARM64_MEMOP(1, 0, 3, 1)
#define ARM64_ldrsh64 ARM64_MEMOP(1, 0, 2, 1)
#define ARM64_ldr32 ARM64_MEMOP(2, 0, 1, 2)
#define ARM64_ldrsw ARM64_MEMOP(2, 0, 2, 2)
#define ARM64_ldr64 ARM64_MEMOP(3, 0, 1, 3)
#define ARM64_strb ARM64_MEMOP(0, 0, 0, 0)
#define ARM64_strh ARM64_MEMOP(1, 0, 0, 1)
#define ARM64_str32 ARM64_MEMOP(2, 0, 0, 2)
#define ARM64_str64 ARM64_MEMOP(3, 0, 0, 3)
#define ARM64_ldrS ARM64_MEMOP(2, 1, 1, 2)
#define ARM64_ldrD ARM64_MEMOP(3, 1, 1, 3)
#define ARM64_ldrQ ARM64_MEMOP(0, 1, 3, 4)
#define ARM64_ldrH ARM64_MEMOP(1, 1, 1, 1)
#define ARM64_strH ARM64_MEMOP(1, 1, 0, 1)
#define ARM64_strS ARM64_MEMOP(2, 1, 0, 2)
#define ARM64_strD ARM64_MEMOP(3, 1, 0, 3)
#define ARM64_strQ ARM64_MEMOP(0, 1, 2, 4)
typedef enum ARM64IndexMode { PostIndex = 1, PairOffset = 2, PreIndex = 3 } ARM64IndexMode;
typedef enum ARM64Pair { Pair_32 = 0, Pair_64 = 2, Pair_S = 4, Pair_D = 5, Pair_Q = 6 } ARM64Pair;
static inline uint32_t ARM64_pairScale(ARM64Pair pair) { return pair == Pair_32 || pair == Pair_S ? 2 : pair == Pair_Q ? 4 : 3; }

static inline bool ARM64_isUInt12(int64_t v) { return v >= 0 && v < 4096; }
static inline bool ARM64_isInt(int64_t v, uint32_t bits) { return v >= -(INT64_C(1) << (bits - 1)) && v < INT64_C(1) << (bits - 1); }
static inline bool ARM64_canEncodeSImmOffset(int64_t offset) { return ARM64_isInt(offset, 9); }
static inline bool ARM64_canEncodePImmOffset(uint32_t scale, int64_t offset) { return offset >= 0 && offset <= INT64_C(4095) << scale && !(offset & ((1 << scale) - 1)); }
static inline bool ARM64_isValidPairImm(uint32_t scale, int64_t offset) { return !(offset & ((1 << scale) - 1)) && ARM64_isInt(offset >> scale, 7); }
/// LogicalImmediate: N, immr and imms as they stand in the instruction. A run of ones that is turned and repeated; neither 0 nor all ones.
bool ARM64_logicalImmediate(uint64_t value, uint32_t width, uint32_t *encoded);
/// canEncodeFPImm, encodeFPImm: a sign, three bits of the exponent and four of the fraction.
bool ARM64_canEncodeFPImm(uint64_t value, uint32_t width, uint32_t *imm8);

void ARM64Assembler_insn(MacroAssembler *jit, uint32_t word);
#define E(name, ...) void ARM64Assembler_##name(MacroAssembler *jit, __VA_ARGS__);
E(addSubImmediate, bool sf, bool isSub, bool setFlags, uint32_t rd, uint32_t rn, uint32_t imm12, uint32_t shift)
E(addSub, bool sf, bool isSub, bool setFlags, uint32_t rd, uint32_t rn, uint32_t rm)
E(addSubShifted, bool sf, bool isSub, bool setFlags, uint32_t rd, uint32_t rn, uint32_t rm, ARM64Shift shift, uint32_t amount)
E(addSubExtended, bool sf, bool isSub, bool setFlags, uint32_t rd, uint32_t rn, uint32_t rm, ARM64Extend extend, uint32_t amount)
E(addSubCarry, bool sf, bool isSub, uint32_t rd, uint32_t rn, uint32_t rm)
E(logicalImmediate, bool sf, ARM64Logical op, uint32_t rd, uint32_t rn, uint32_t encoded)
E(logicalShifted, bool sf, ARM64Logical op, bool invert, uint32_t rd, uint32_t rn, uint32_t rm, ARM64Shift shift, uint32_t amount)
E(moveWide, bool sf, ARM64MoveWide op, uint32_t rd, uint16_t imm16, uint32_t shift)
E(mov, bool sf, uint32_t rd, uint32_t rm)
E(bitfield, bool sf, ARM64Bitfield op, uint32_t rd, uint32_t rn, uint32_t immr, uint32_t imms)
E(extr, bool sf, uint32_t rd, uint32_t rn, uint32_t rm, uint32_t lsb)
E(conditionalSelect, bool sf, bool invert, bool increment, uint32_t rd, uint32_t rn, uint32_t rm, ARM64Condition cond)
E(conditionalCompare, bool sf, bool isSub, bool isImmediate, uint32_t rn, uint32_t rmOrImm5, uint32_t nzcv, ARM64Condition cond)
E(dataProcessing1, bool sf, uint32_t op, uint32_t rd, uint32_t rn)
E(dataProcessing2, bool sf, uint32_t op, uint32_t rd, uint32_t rn, uint32_t rm)
E(dataProcessing3, bool sf, uint32_t op, bool isSub, uint32_t rd, uint32_t rn, uint32_t rm, uint32_t ra)
E(loadStoreUnsigned, ARM64MemOp op, uint32_t rt, uint32_t rn, uint32_t offset)
E(loadStoreUnscaled, ARM64MemOp op, uint32_t rt, uint32_t rn, int32_t offset)
E(loadStoreIndexed, ARM64MemOp op, ARM64IndexMode mode, uint32_t rt, uint32_t rn, int32_t offset)
E(loadStoreRegister, ARM64MemOp op, uint32_t rt, uint32_t rn, uint32_t rm, ARM64Extend extend, uint32_t amount)
E(loadStorePair, ARM64Pair pair, bool isLoad, ARM64IndexMode mode, uint32_t rt, uint32_t rt2, uint32_t rn, int32_t offset)
E(loadStoreExclusive, uint32_t op, uint32_t log, uint32_t rs, uint32_t rt, uint32_t rn)
E(atomic, uint32_t op, uint32_t log, uint32_t rs, uint32_t rt, uint32_t rn)
E(cas, uint32_t log, uint32_t rs, uint32_t rt, uint32_t rn)
E(b, int32_t words)
E(bl, int32_t words)
E(b_cond, ARM64Condition cond, int32_t words)
E(cb, bool sf, bool isNonZero, uint32_t rt, int32_t words)
E(tb, bool isNonZero, uint32_t rt, uint32_t bit, int32_t words)
E(br, uint32_t rn)
E(blr, uint32_t rn)
E(brk, uint32_t imm16)
E(dmb, uint32_t option)
E(floatingPoint1, uint32_t type, uint32_t op, uint32_t rd, uint32_t rn)
E(floatingPoint2, uint32_t type, uint32_t op, uint32_t rd, uint32_t rn, uint32_t rm)
E(fcmp, uint32_t type, bool withZero, uint32_t rn, uint32_t rm)
E(fccmp, uint32_t type, uint32_t rn, uint32_t rm, uint32_t nzcv, ARM64Condition cond)
E(fcsel, uint32_t type, uint32_t rd, uint32_t rn, uint32_t rm, ARM64Condition cond)
E(fmovImmediate, uint32_t type, uint32_t rd, uint32_t imm8)
E(floatingPointInteger, bool sf, uint32_t type, uint32_t op, uint32_t rd, uint32_t rn)
E(vectorLogical, uint32_t op, uint32_t rd, uint32_t rn, uint32_t rm)
E(vectorImmediate, bool isWhole, bool op, uint32_t cmode, uint32_t rd, uint32_t imm8)
E(vectorCnt, uint32_t rd, uint32_t rn)
E(addv, uint32_t rd, uint32_t rn)
#undef E
void ARM64Assembler_ret(MacroAssembler *jit), ARM64Assembler_nop(MacroAssembler *jit);

enum { DataProcessing_RBIT = 0, DataProcessing_REV16 = 1, DataProcessing_REV = 2, DataProcessing_CLZ = 4 };
enum { DataProcessing_UDIV = 2, DataProcessing_SDIV = 3, DataProcessing_LSLV = 8, DataProcessing_LSRV = 9, DataProcessing_ASRV = 10, DataProcessing_RORV = 11 };
enum { DataProcessing_MADD = 0, DataProcessing_SMADDL = 1, DataProcessing_SMULH = 2, DataProcessing_UMADDL = 5, DataProcessing_UMULH = 6 };
enum { Exclusive_STXR = 0x08007c00, Exclusive_STLXR = 0x0800fc00, Exclusive_LDXR = 0x085f7c00, Exclusive_LDAXR = 0x085ffc00, Exclusive_STLR = 0x089ffc00, Exclusive_LDAR = 0x08dffc00 };
enum { Atomic_ADD = 0, Atomic_CLR = 1, Atomic_EOR = 2, Atomic_SET = 3, Atomic_SWP = 8 };
enum { FP_S = 0, FP_D = 1, FP_H = 3 };
enum { FP_FABS = 1, FP_FNEG = 2, FP_FSQRT = 3, FP_FCVT_S = 4, FP_FCVT_D = 5, FP_FCVT_H = 7, FP_FRINTN = 8, FP_FRINTP = 9, FP_FRINTM = 10, FP_FRINTZ = 11, FP_FRINT32Z = 16 };
enum { FP_FMUL, FP_FDIV, FP_FADD, FP_FSUB, FP_FMAX, FP_FMIN, FP_FNMUL = 8 };
enum { FP_FCVTNS = 0x00, FP_SCVTF = 0x02, FP_UCVTF = 0x03, FP_FMOV_toGPR = 0x06, FP_FMOV_toFPR = 0x07, FP_FCVTZS = 0x18, FP_FCVTZU = 0x19, FP_FJCVTZS = 0x1e };
enum { Vector_AND = 0x0e201c00, Vector_ORR = 0x0ea01c00, Vector_EOR = 0x2e201c00, Vector_16B = 0x40000000 };
enum { Barrier_ISHST = 10, Barrier_ISH = 11 };

AssemblerLabel ARM64Assembler_label(MacroAssembler *jit), ARM64Assembler_labelIgnoringWatchpoints(MacroAssembler *jit), ARM64Assembler_labelForWatchpoint(MacroAssembler *jit),
    ARM64Assembler_align(MacroAssembler *jit, uint32_t alignment);
void ARM64Assembler_linkJump(MacroAssembler *jit, Jump from, AssemblerLabel to);
enum { ARM64Assembler_maxJumpReplacementSize = 4, ARM64Assembler_patchableJumpSize = 4, NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS = 3 };

/// For code that is finished. A call is known by the address behind it, a jump by its own, a pointer by the first of its three words. Too far for one word is LinkBuffer's matter: it takes a bridge.
bool ARM64Assembler_canEmitJump(const void *from, const void *to);
void ARM64Assembler_linkJumpOrCall(uint32_t *from, const uint32_t *fromInstruction, const void *to, bool isCall);
/// Near calls and near tail calls of `code`, which will run at `codeInstructions`.
void ARM64Assembler_linkCall(void *code, AssemblerLabel from, const uint8_t *codeInstructions, const void *to);
void ARM64Assembler_linkPointer(uint32_t *where, uint64_t value);
uint64_t ARM64Assembler_readPointer(const void *where);
void ARM64Assembler_relinkJump(void *from, const void *to), ARM64Assembler_relinkCall(void *from, const void *to);
void ARM64Assembler_repatchPointer(void *where, uint64_t value), ARM64Assembler_replaceWithJump(void *where, const void *to), ARM64Assembler_replaceWithCall(void *where, const void *to), ARM64Assembler_replaceWithNops(void *where, uint32_t size);
void ARM64Assembler_cacheFlush(void *code, size_t size);
#endif
#endif
