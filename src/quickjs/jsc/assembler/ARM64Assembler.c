/// The encodings of arm64 and the linking of its jumps, after the behaviour of ARM64Assembler.h and AssemblerCommon.h of JavaScriptCore (two-clause BSD).
#if !defined(__x86_64__) && !defined(_M_X64)
#include <stdlib.h>
#include "ARM64Assembler.h"
#include "../jit/ExecutableAllocator.h"

typedef MacroAssembler J;
typedef uint32_t U;

static U ARM64Assembler_xOrSp(U reg) { assert(reg != ARM64_zr && reg < 32); return reg; }
static U ARM64Assembler_xOrZr(U reg) { assert(reg != ARM64_sp && (reg < 32 || reg == ARM64_zr)); return reg & 31; }
static U ARM64Assembler_xOrZrOrSp(bool useZr, U reg) { return useZr ? ARM64Assembler_xOrZr(reg) : ARM64Assembler_xOrSp(reg); }
static U ARM64Assembler_vector(U reg) { assert(reg < 32); return reg; }

void ARM64Assembler_insn(J *jit, U word)
{
    AssemblerBuffer_ensureSpace(jit, 4);
    AssemblerBuffer_putInt(jit, word);
}
#define insn(word) ARM64Assembler_insn(jit, (word))
#define SF ((U)sf << 31)

static bool ARM64Assembler_isShiftedMask(uint64_t v)
{
    if (!v)
        return false;
    v >>= __builtin_ctzll(v);
    return !(v & (v + 1));
}

bool ARM64_logicalImmediate(uint64_t value, U width, U *encoded)
{
    if (width == 32)
        value = (uint32_t)value | value << 32;
    if (!value || !~value)
        return false;
    U size = 64;
    while (size > 2) {
        U half = size / 2;
        uint64_t mask = (UINT64_C(1) << half) - 1;
        if ((value & mask) != (value >> half & mask))
            break;
        size = half;
    }
    uint64_t mask = size == 64 ? ~UINT64_C(0) : (UINT64_C(1) << size) - 1, element = value & mask, others = ~value & mask;
    U start, ones;
    if (ARM64Assembler_isShiftedMask(element)) {
        start = (U)__builtin_ctzll(element);
        ones = (U)__builtin_popcountll(element);
    } else if (ARM64Assembler_isShiftedMask(others)) {
        ones = size - (U)__builtin_popcountll(others);
        start = (U)__builtin_ctzll(others) + size - ones;
    } else
        return false;
    U immr = (size - start) & (size - 1), imms = ((~(size - 1) << 1) | (ones - 1)) & 63;
    *encoded = (U)(size == 64) << 12 | immr << 6 | imms;
    return true;
}

bool ARM64_canEncodeFPImm(uint64_t value, U width, U *imm8)
{
    U fraction = width == 64 ? 52 : width == 32 ? 23 : 10, exponent = width - 1 - fraction;
    uint64_t mantissa = value & ((UINT64_C(1) << fraction) - 1), e = value >> fraction & ((UINT64_C(1) << exponent) - 1);
    if (mantissa & ((UINT64_C(1) << (fraction - 4)) - 1))
        return false;
    uint64_t middle = e >> 2 & ((UINT64_C(1) << (exponent - 3)) - 1), all = (UINT64_C(1) << (exponent - 3)) - 1;
    bool top = e >> (exponent - 1) & 1;
    if (middle != (top ? 0 : all))
        return false;
    *imm8 = (U)(value >> (width - 1) & 1) << 7 | (U)!top << 6 | (U)(e & 3) << 4 | (U)(mantissa >> (fraction - 4));
    return true;
}

void ARM64Assembler_addSubImmediate(J *jit, bool sf, bool isSub, bool setFlags, U rd, U rn, U imm12, U shift)
{
    assert(imm12 < 4096 && (!shift || shift == 12));
    insn(0x11000000 | SF | (U)isSub << 30 | (U)setFlags << 29 | (U)!!shift << 22 | imm12 << 10 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_xOrZrOrSp(setFlags, rd));
}

void ARM64Assembler_addSub(J *jit, bool sf, bool isSub, bool setFlags, U rd, U rn, U rm)
{
    if (rd == ARM64_sp || rn == ARM64_sp)
        ARM64Assembler_addSubExtended(jit, sf, isSub, setFlags, rd, rn, rm, sf ? UXTX : UXTW, 0);
    else
        ARM64Assembler_addSubShifted(jit, sf, isSub, setFlags, rd, rn, rm, LSL, 0);
}

void ARM64Assembler_addSubShifted(J *jit, bool sf, bool isSub, bool setFlags, U rd, U rn, U rm, ARM64Shift shift, U amount)
{
    assert(shift != ROR && amount < (sf ? 64u : 32u));
    insn(0x0b000000 | SF | (U)isSub << 30 | (U)setFlags << 29 | (U)shift << 22 | ARM64Assembler_xOrZr(rm) << 16 | amount << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

void ARM64Assembler_addSubExtended(J *jit, bool sf, bool isSub, bool setFlags, U rd, U rn, U rm, ARM64Extend extend, U amount)
{
    assert(amount <= 4);
    insn(0x0b200000 | SF | (U)isSub << 30 | (U)setFlags << 29 | ARM64Assembler_xOrZr(rm) << 16 | (U)extend << 13 | amount << 10 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_xOrZrOrSp(setFlags, rd));
}

void ARM64Assembler_addSubCarry(J *jit, bool sf, bool isSub, U rd, U rn, U rm) { insn(0x1a000000 | SF | (U)isSub << 30 | ARM64Assembler_xOrZr(rm) << 16 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd)); }

void ARM64Assembler_logicalImmediate(J *jit, bool sf, ARM64Logical op, U rd, U rn, U encoded)
{
    assert(sf || !(encoded >> 12));
    insn(0x12000000 | SF | (U)op << 29 | encoded << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZrOrSp(op == Logical_ANDS, rd));
}

void ARM64Assembler_logicalShifted(J *jit, bool sf, ARM64Logical op, bool invert, U rd, U rn, U rm, ARM64Shift shift, U amount)
{
    assert(amount < (sf ? 64u : 32u));
    insn(0x0a000000 | SF | (U)op << 29 | (U)shift << 22 | (U)invert << 21 | ARM64Assembler_xOrZr(rm) << 16 | amount << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

static U ARM64Assembler_moveWideWord(bool sf, ARM64MoveWide op, U rd, uint16_t imm16, U shift)
{
    assert(!(shift & 15) && shift < (sf ? 64u : 32u));
    return 0x12800000 | SF | (U)op << 29 | shift / 16 << 21 | (U)imm16 << 5 | ARM64Assembler_xOrZr(rd);
}
void ARM64Assembler_moveWide(J *jit, bool sf, ARM64MoveWide op, U rd, uint16_t imm16, U shift) { insn(ARM64Assembler_moveWideWord(sf, op, rd, imm16, shift)); }

void ARM64Assembler_mov(J *jit, bool sf, U rd, U rm)
{
    if (rd == ARM64_sp || rm == ARM64_sp)
        ARM64Assembler_addSubImmediate(jit, sf, false, false, rd, rm, 0, 0);
    else
        ARM64Assembler_logicalShifted(jit, sf, Logical_ORR, false, rd, ARM64_zr, rm, LSL, 0);
}

void ARM64Assembler_bitfield(J *jit, bool sf, ARM64Bitfield op, U rd, U rn, U immr, U imms)
{
    assert(immr < (sf ? 64u : 32u) && imms < (sf ? 64u : 32u));
    insn(0x13000000 | SF | (U)op << 29 | (U)sf << 22 | immr << 16 | imms << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

void ARM64Assembler_extr(J *jit, bool sf, U rd, U rn, U rm, U lsb)
{
    assert(lsb < (sf ? 64u : 32u));
    insn(0x13800000 | SF | (U)sf << 22 | ARM64Assembler_xOrZr(rm) << 16 | lsb << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

void ARM64Assembler_conditionalSelect(J *jit, bool sf, bool invert, bool increment, U rd, U rn, U rm, ARM64Condition cond)
{
    insn(0x1a800000 | SF | (U)invert << 30 | ARM64Assembler_xOrZr(rm) << 16 | (U)cond << 12 | (U)increment << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

void ARM64Assembler_conditionalCompare(J *jit, bool sf, bool isSub, bool isImmediate, U rn, U rmOrImm5, U nzcv, ARM64Condition cond)
{
    assert(nzcv < 16 && (!isImmediate || rmOrImm5 < 32));
    insn(0x3a400000 | SF | (U)isSub << 30 | (isImmediate ? rmOrImm5 : ARM64Assembler_xOrZr(rmOrImm5)) << 16 | (U)cond << 12 | (U)isImmediate << 11 | ARM64Assembler_xOrZr(rn) << 5 | nzcv);
}

void ARM64Assembler_dataProcessing1(J *jit, bool sf, U op, U rd, U rn) { insn(0x5ac00000 | SF | (op == DataProcessing_REV && sf ? 3 : op) << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd)); }
void ARM64Assembler_dataProcessing2(J *jit, bool sf, U op, U rd, U rn, U rm) { insn(0x1ac00000 | SF | ARM64Assembler_xOrZr(rm) << 16 | op << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd)); }
void ARM64Assembler_dataProcessing3(J *jit, bool sf, U op, bool isSub, U rd, U rn, U rm, U ra)
{
    insn(0x1b000000 | SF | op << 21 | ARM64Assembler_xOrZr(rm) << 16 | (U)isSub << 15 | ARM64Assembler_xOrZr(ra) << 10 | ARM64Assembler_xOrZr(rn) << 5 | ARM64Assembler_xOrZr(rd));
}

static U ARM64Assembler_dataRegister(ARM64MemOp op, U rt) { return op.bits >> 26 & 1 ? ARM64Assembler_vector(rt) : ARM64Assembler_xOrZr(rt); }

void ARM64Assembler_loadStoreUnsigned(J *jit, ARM64MemOp op, U rt, U rn, U offset)
{
    assert(ARM64_canEncodePImmOffset(op.scale, offset));
    insn(0x39000000 | op.bits | offset >> op.scale << 10 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_dataRegister(op, rt));
}

void ARM64Assembler_loadStoreUnscaled(J *jit, ARM64MemOp op, U rt, U rn, int32_t offset)
{
    assert(ARM64_canEncodeSImmOffset(offset));
    insn(0x38000000 | op.bits | ((U)offset & 511) << 12 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_dataRegister(op, rt));
}

void ARM64Assembler_loadStoreIndexed(J *jit, ARM64MemOp op, ARM64IndexMode mode, U rt, U rn, int32_t offset)
{
    assert(ARM64_canEncodeSImmOffset(offset) && mode != PairOffset);
    insn(0x38000000 | op.bits | ((U)offset & 511) << 12 | (U)mode << 10 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_dataRegister(op, rt));
}

void ARM64Assembler_loadStoreRegister(J *jit, ARM64MemOp op, U rt, U rn, U rm, ARM64Extend extend, U amount)
{
    assert(!amount || amount == op.scale);
    insn(0x38200800 | op.bits | ARM64Assembler_xOrZr(rm) << 16 | (U)extend << 13 | (U)!!amount << 12 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_dataRegister(op, rt));
}

void ARM64Assembler_loadStorePair(J *jit, ARM64Pair pair, bool isLoad, ARM64IndexMode mode, U rt, U rt2, U rn, int32_t offset)
{
    U scale = ARM64_pairScale(pair);
    bool isVector = pair & 4;
    assert(ARM64_isValidPairImm(scale, offset));
    insn(0x28000000 | (U)(pair & 3) << 30 | (U)isVector << 26 | (U)mode << 23 | (U)isLoad << 22 | ((U)(offset >> scale) & 127) << 15 | (isVector ? ARM64Assembler_vector(rt2) : ARM64Assembler_xOrZr(rt2)) << 10 | ARM64Assembler_xOrSp(rn) << 5
        | (isVector ? ARM64Assembler_vector(rt) : ARM64Assembler_xOrZr(rt)));
}

void ARM64Assembler_loadStoreExclusive(J *jit, U op, U log, U rs, U rt, U rn)
{
    insn(op | log << 30 | (op == Exclusive_STXR || op == Exclusive_STLXR ? ARM64Assembler_xOrZr(rs) << 16 : 0) | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_xOrZr(rt));
}
void ARM64Assembler_atomic(J *jit, U op, U log, U rs, U rt, U rn) { insn(0x38e00000 | log << 30 | ARM64Assembler_xOrZr(rs) << 16 | op << 12 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_xOrZr(rt)); }
void ARM64Assembler_cas(J *jit, U log, U rs, U rt, U rn) { insn(0x08e0fc00 | log << 30 | ARM64Assembler_xOrZr(rs) << 16 | ARM64Assembler_xOrSp(rn) << 5 | ARM64Assembler_xOrZr(rt)); }

static U ARM64Assembler_unconditionalBranchImmediate(bool isCall, int64_t words)
{
    assert(ARM64_isInt(words, 26));
    return 0x14000000 | (U)isCall << 31 | ((U)words & 0x3ffffff);
}
static U ARM64Assembler_conditionalBranchImmediate(ARM64Condition cond, int64_t words)
{
    assert(ARM64_isInt(words, 19));
    return 0x54000000 | ((U)words & 0x7ffff) << 5 | (U)cond;
}
static U ARM64Assembler_compareAndBranchImmediate(bool sf, bool isNonZero, U rt, int64_t words)
{
    assert(ARM64_isInt(words, 19));
    return 0x34000000 | SF | (U)isNonZero << 24 | ((U)words & 0x7ffff) << 5 | ARM64Assembler_xOrZr(rt);
}
static U ARM64Assembler_testAndBranchImmediate(bool isNonZero, U rt, U bit, int64_t words)
{
    assert(ARM64_isInt(words, 14) && bit < 64);
    return 0x36000000 | bit >> 5 << 31 | (U)isNonZero << 24 | (bit & 31) << 19 | ((U)words & 0x3fff) << 5 | ARM64Assembler_xOrZr(rt);
}
void ARM64Assembler_b(J *jit, int32_t words) { insn(ARM64Assembler_unconditionalBranchImmediate(false, words)); }
void ARM64Assembler_bl(J *jit, int32_t words) { insn(ARM64Assembler_unconditionalBranchImmediate(true, words)); }
void ARM64Assembler_b_cond(J *jit, ARM64Condition cond, int32_t words) { insn(ARM64Assembler_conditionalBranchImmediate(cond, words)); }
void ARM64Assembler_cb(J *jit, bool sf, bool isNonZero, U rt, int32_t words) { insn(ARM64Assembler_compareAndBranchImmediate(sf, isNonZero, rt, words)); }
void ARM64Assembler_tb(J *jit, bool isNonZero, U rt, U bit, int32_t words) { insn(ARM64Assembler_testAndBranchImmediate(isNonZero, rt, bit, words)); }
void ARM64Assembler_br(J *jit, U rn) { insn(0xd61f0000 | ARM64Assembler_xOrZr(rn) << 5); }
void ARM64Assembler_blr(J *jit, U rn) { insn(0xd63f0000 | ARM64Assembler_xOrZr(rn) << 5); }
void ARM64Assembler_ret(J *jit) { insn(0xd65f03c0); }
static const U ARM64Assembler_nopPseudo = 0xd503201f;
void ARM64Assembler_nop(J *jit) { insn(ARM64Assembler_nopPseudo); }
void ARM64Assembler_brk(J *jit, U imm16) { insn(0xd4200000 | (imm16 & 0xffff) << 5); }
void ARM64Assembler_dmb(J *jit, U option) { insn(0xd50330bf | option << 8); }

void ARM64Assembler_floatingPoint1(J *jit, U type, U op, U rd, U rn) { insn(0x1e204000 | type << 22 | op << 15 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }
void ARM64Assembler_floatingPoint2(J *jit, U type, U op, U rd, U rn, U rm) { insn(0x1e200800 | type << 22 | ARM64Assembler_vector(rm) << 16 | op << 12 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }
void ARM64Assembler_fcmp(J *jit, U type, bool withZero, U rn, U rm) { insn(0x1e202000 | type << 22 | (withZero ? 0 : ARM64Assembler_vector(rm)) << 16 | ARM64Assembler_vector(rn) << 5 | (U)withZero << 3); }
void ARM64Assembler_fccmp(J *jit, U type, U rn, U rm, U nzcv, ARM64Condition cond)
{
    assert(nzcv < 16);
    insn(0x1e200400 | type << 22 | ARM64Assembler_vector(rm) << 16 | (U)cond << 12 | ARM64Assembler_vector(rn) << 5 | nzcv);
}
void ARM64Assembler_fcsel(J *jit, U type, U rd, U rn, U rm, ARM64Condition cond) { insn(0x1e200c00 | type << 22 | ARM64Assembler_vector(rm) << 16 | (U)cond << 12 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }
void ARM64Assembler_fmovImmediate(J *jit, U type, U rd, U imm8) { insn(0x1e201000 | type << 22 | imm8 << 13 | ARM64Assembler_vector(rd)); }

void ARM64Assembler_floatingPointInteger(J *jit, bool sf, U type, U op, U rd, U rn)
{
    bool toFPR = op == FP_SCVTF || op == FP_UCVTF || op == FP_FMOV_toFPR;
    insn(0x1e200000 | SF | type << 22 | op << 16 | (toFPR ? ARM64Assembler_xOrZr(rn) : ARM64Assembler_vector(rn)) << 5 | (toFPR ? ARM64Assembler_vector(rd) : ARM64Assembler_xOrZr(rd)));
}

void ARM64Assembler_vectorLogical(J *jit, U op, U rd, U rn, U rm) { insn(op | ARM64Assembler_vector(rm) << 16 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }
void ARM64Assembler_vectorImmediate(J *jit, bool isWhole, bool op, U cmode, U rd, U imm8)
{
    insn(0x0f000400 | (U)isWhole << 30 | (U)op << 29 | imm8 >> 5 << 16 | cmode << 12 | (imm8 & 31) << 5 | ARM64Assembler_vector(rd));
}
void ARM64Assembler_vectorCnt(J *jit, U rd, U rn) { insn(0x0e205800 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }
void ARM64Assembler_addv(J *jit, U rd, U rn) { insn(0x0e31b800 | ARM64Assembler_vector(rn) << 5 | ARM64Assembler_vector(rd)); }

AssemblerLabel ARM64Assembler_labelIgnoringWatchpoints(J *jit) { return (AssemblerLabel){ jit->buffer.size }; }

AssemblerLabel ARM64Assembler_label(J *jit)
{
    while ((int32_t)jit->buffer.size < jit->indexOfTailOfLastWatchpoint)
        ARM64Assembler_nop(jit);
    return ARM64Assembler_labelIgnoringWatchpoints(jit);
}

AssemblerLabel ARM64Assembler_labelForWatchpoint(J *jit)
{
    AssemblerLabel result = ARM64Assembler_labelIgnoringWatchpoints(jit);
    if ((int32_t)result.offset != jit->indexOfLastWatchpoint)
        result = ARM64Assembler_label(jit);
    jit->indexOfLastWatchpoint = (int32_t)result.offset;
    jit->indexOfTailOfLastWatchpoint = (int32_t)result.offset + ARM64Assembler_maxJumpReplacementSize;
    return result;
}

AssemblerLabel ARM64Assembler_align(J *jit, U alignment)
{
    assert(!(alignment & 3));
    ARM64Assembler_label(jit);
    while (jit->buffer.size & (alignment - 1))
        ARM64Assembler_brk(jit, 0);
    return ARM64Assembler_labelIgnoringWatchpoints(jit);
}

void ARM64Assembler_linkJump(J *jit, Jump from, AssemblerLabel to)
{
    assert(Jump_isSet(from));
    Vector_append(jit->arena, &jit->jumpsToLink,
        (LinkRecord){ .from = from.label.offset, .to = to.offset, .type = from.type, .condition = from.condition, .compareRegister = from.compareRegister, .bitNumber = from.bitNumber });
}

static int32_t ARM64Assembler_jumpSize(ARM64JumpType type) { return type == JumpNoCondition || type == JumpNoConditionFixedSize ? 4 : 8; }
static int32_t ARM64Assembler_jumpLinkSize(ARM64JumpLinkType type)
{
    switch (type) {
    case LinkInvalid: return 0;
    case LinkJumpNoCondition:
    case LinkJumpConditionDirect:
    case LinkJumpCompareAndBranchDirect:
    case LinkJumpTestBitDirect: return 4;
    case LinkJumpCondition:
    case LinkJumpCompareAndBranch:
    case LinkJumpTestBit: return 8;
    }
    __builtin_unreachable();
}
int32_t ARM64Assembler_jumpSizeDelta(ARM64JumpType type, ARM64JumpLinkType linkType) { return ARM64Assembler_jumpSize(type) - ARM64Assembler_jumpLinkSize(linkType); }
bool ARM64Assembler_canCompact(ARM64JumpType type) { return type == JumpNoCondition || type == JumpCondition || type == JumpCompareAndBranch || type == JumpTestBit; }

static ARM64JumpLinkType ARM64Assembler_computeJumpTypeLocal(ARM64JumpType type, int64_t relative)
{
    switch (type) {
    case JumpNoCondition:
    case JumpNoConditionFixedSize: return LinkJumpNoCondition;
    case JumpConditionFixedSize: return LinkJumpCondition;
    case JumpCompareAndBranchFixedSize: return LinkJumpCompareAndBranch;
    case JumpTestBitFixedSize: return LinkJumpTestBit;
    case JumpCondition: return ARM64_isInt(relative, 21) ? LinkJumpConditionDirect : LinkJumpCondition;
    case JumpCompareAndBranch: return ARM64_isInt(relative, 21) ? LinkJumpCompareAndBranchDirect : LinkJumpCompareAndBranch;
    case JumpTestBit: return ARM64_isInt(relative, 16) ? LinkJumpTestBitDirect : LinkJumpTestBit;
    }
    __builtin_unreachable();
}

ARM64JumpLinkType ARM64Assembler_computeJumpType(LinkRecord *record, const uint8_t *from, const uint8_t *to)
{
    ARM64JumpLinkType linkType = ARM64Assembler_computeJumpTypeLocal((ARM64JumpType)record->type, (int64_t)((intptr_t)to - (intptr_t)from));
    record->linkType = (uint8_t)linkType;
    return linkType;
}

static int ARM64Assembler_byFrom(const void *a, const void *b)
{
    U x = ((const LinkRecord *)a)->from, y = ((const LinkRecord *)b)->from;
    return (x > y) - (x < y);
}

LinkRecord *ARM64Assembler_jumpsToLink(J *jit, U *count)
{
    U size = jit->jumpsToLink.size;
    LinkRecord *records = jit->jumpsToLink.data;
    *count = size;
    for (U i = 1; i < size; i++) {
        if (records[i].from < records[i - 1].from) {
            qsort(records, size, sizeof *records, ARM64Assembler_byFrom);
            break;
        }
    }
    return records;
}

static int64_t ARM64Assembler_branchDisplacement(const void *from, const void *to) { return ((intptr_t)to - (intptr_t)from) >> 2; }
bool ARM64Assembler_canEmitJump(const void *from, const void *to) { return ARM64_isInt(ARM64Assembler_branchDisplacement(from, to), 26); }
void ARM64Assembler_linkJumpOrCall(U *from, const U *fromInstruction, const void *to, bool isCall) { *from = ARM64Assembler_unconditionalBranchImmediate(isCall, ARM64Assembler_branchDisplacement(fromInstruction, to)); }

static U ARM64Assembler_conditional(const LinkRecord *record, bool invert, int64_t words)
{
    ARM64Condition cond = (ARM64Condition)record->condition;
    if (invert)
        cond = ARM64_invert(cond);
    switch ((ARM64JumpType)record->type) {
    case JumpCondition:
    case JumpConditionFixedSize: return ARM64Assembler_conditionalBranchImmediate(cond, words);
    case JumpCompareAndBranch:
    case JumpCompareAndBranchFixedSize: return ARM64Assembler_compareAndBranchImmediate(record->bitNumber == 64, cond == ConditionNE, record->compareRegister, words);
    case JumpTestBit:
    case JumpTestBitFixedSize: return ARM64Assembler_testAndBranchImmediate(cond == ConditionNE, record->compareRegister, record->bitNumber, words);
    case JumpNoCondition:
    case JumpNoConditionFixedSize: break;
    }
    __builtin_unreachable();
}

void ARM64Assembler_link(const LinkRecord *record, uint8_t *from8, const uint8_t *fromInstruction8, const uint8_t *to)
{
    U *from = (U *)from8;
    const U *fromInstruction = (const U *)fromInstruction8;
    switch ((ARM64JumpLinkType)record->linkType) {
    case LinkInvalid: return;
    case LinkJumpNoCondition:
        ARM64Assembler_linkJumpOrCall(from, fromInstruction, to, false);
        return;
    case LinkJumpConditionDirect:
    case LinkJumpCompareAndBranchDirect:
    case LinkJumpTestBitDirect:
        *from = ARM64Assembler_conditional(record, false, ARM64Assembler_branchDisplacement(fromInstruction, to));
        return;
    case LinkJumpCondition:
    case LinkJumpCompareAndBranch:
    case LinkJumpTestBit:
        break;
    }
    int64_t offset = ARM64Assembler_branchDisplacement(fromInstruction - 1, to);
    if (ARM64_isInt(offset, record->linkType == LinkJumpTestBit ? 14 : 19)) {
        from[-1] = ARM64Assembler_conditional(record, false, offset);
        *from = ARM64Assembler_nopPseudo;
        return;
    }
    from[-1] = ARM64Assembler_conditional(record, true, 2);
    ARM64Assembler_linkJumpOrCall(from, fromInstruction, to, false);
}

void ARM64Assembler_linkCall(void *code, AssemblerLabel from, const uint8_t *codeInstructions, const void *to)
{
    bool isTail = from.offset & ARM64_isTailCall;
    U at = isTail ? from.offset - ARM64_isTailCall : from.offset - 4;
    ARM64Assembler_linkJumpOrCall((U *)((uint8_t *)code + at), (const U *)(codeInstructions + at), to, !isTail);
}

void ARM64Assembler_linkPointer(U *where, uint64_t value)
{
    assert(!(value >> 48) && where[0] >> 23 == 0x1a5 && where[1] >> 23 == 0x1e5 && where[2] >> 23 == 0x1e5);
    U rd = where[0] & 31;
    if (rd == 31)
        rd = ARM64_zr;
    U words[NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS];
    for (U i = 0; i < NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS; i++)
        words[i] = ARM64Assembler_moveWideWord(true, i ? MoveWide_K : MoveWide_Z, rd, (uint16_t)(value >> (16 * i)), 16 * i);
    memcpy(where, words, sizeof words);
}

uint64_t ARM64Assembler_readPointer(const void *where)
{
    const U *words = where;
    uint64_t value = 0;
    for (U i = 0; i < NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS; i++)
        value |= (uint64_t)(words[i] >> 5 & 0xffff) << (16 * i);
    return value;
}

void ARM64Assembler_cacheFlush(void *code, size_t size) { ExecutableAllocator_cacheFlush(code, size); }

static void ARM64Assembler_replaceWord(U *where, U word)
{
    performJITMemcpy(where, &word, 4);
    ARM64Assembler_cacheFlush(where, 4);
}

/// Behind a jump with a condition that reached its place in one word stands a nop: then both words are written again.
void ARM64Assembler_relinkJump(void *from, const void *to)
{
    U *words = from;
    LinkRecord record = { 0 };
    if (*words == ARM64Assembler_nopPseudo) {
        U before = words[-1];
        record.condition = (uint8_t)(before >> 24 & 1);
        record.compareRegister = (uint8_t)((before & 31) == 31 ? (U)ARM64_zr : before & 31);
        if ((before & 0xff000010) == 0x54000000)
            record = (LinkRecord){ .type = JumpConditionFixedSize, .linkType = LinkJumpCondition, .condition = (uint8_t)(before & 15) };
        else if ((before & 0x7e000000) == 0x34000000) {
            record.type = JumpCompareAndBranchFixedSize, record.linkType = LinkJumpCompareAndBranch;
            record.bitNumber = before >> 31 ? 64 : 32;
        } else if ((before & 0x7e000000) == 0x36000000) {
            record.type = JumpTestBitFixedSize, record.linkType = LinkJumpTestBit;
            record.bitNumber = (uint8_t)(before >> 31 << 5 | (before >> 19 & 31));
        }
    }
    if (!record.type) {
        ARM64Assembler_replaceWord(words, ARM64Assembler_unconditionalBranchImmediate(false, ARM64Assembler_branchDisplacement(from, to)));
        return;
    }
    U both[2] = { words[-1], words[0] };
    ARM64Assembler_link(&record, (uint8_t *)&both[1], from, to);
    performJITMemcpy(words - 1, both, 8);
    ARM64Assembler_cacheFlush(words - 1, 8);
}
void ARM64Assembler_relinkCall(void *from, const void *to) { ARM64Assembler_replaceWord((U *)from - 1, ARM64Assembler_unconditionalBranchImmediate(true, ARM64Assembler_branchDisplacement((U *)from - 1, to))); }
void ARM64Assembler_replaceWithJump(void *where, const void *to) { ARM64Assembler_replaceWord(where, ARM64Assembler_unconditionalBranchImmediate(false, ARM64Assembler_branchDisplacement(where, to))); }
void ARM64Assembler_replaceWithCall(void *where, const void *to) { ARM64Assembler_replaceWord(where, ARM64Assembler_unconditionalBranchImmediate(true, ARM64Assembler_branchDisplacement(where, to))); }

void ARM64Assembler_repatchPointer(void *where, uint64_t value)
{
    U words[NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS];
    memcpy(words, where, sizeof words);
    ARM64Assembler_linkPointer(words, value);
    performJITMemcpy(where, words, sizeof words);
    ARM64Assembler_cacheFlush(where, NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS * 4);
}

void ARM64Assembler_replaceWithNops(void *where, U size)
{
    assert(!(size & 3));
    for (U i = 0; i < size / 4; i++)
        performJITMemcpy((U *)where + i, &(U){ ARM64Assembler_nopPseudo }, 4);
    ARM64Assembler_cacheFlush(where, size);
}
#undef insn
#undef SF
#endif
