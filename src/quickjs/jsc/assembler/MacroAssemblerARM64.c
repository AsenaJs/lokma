/// MacroAssembler for arm64, after the behaviour of MacroAssemblerARM64.h, MacroAssemblerARM64.cpp, MacroAssemblerHelpers.h and AbstractMacroAssembler.h of JavaScriptCore (two-clause BSD).
#if !defined(__x86_64__) && !defined(_M_X64)
#include "ARM64Assembler.h"
#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#elif defined(__aarch64__) && defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

typedef MacroAssembler J;
typedef uint32_t U;
#define A(name, ...) ARM64Assembler_##name(jit, __VA_ARGS__)

uint32_t CPUFeatures_mask = 0;

#if defined(__aarch64__) && defined(__APPLE__)
static bool has(const char *name)
{
    int value = 0;
    size_t size = sizeof value;
    return !sysctlbyname(name, &value, &size, NULL, 0) && value;
}
#endif

static uint32_t collectCPUFeatures(void)
{
    uint32_t found = 0;
#if defined(__aarch64__) && defined(__linux__)
    unsigned long bits = getauxval(AT_HWCAP);
    found |= bits & 1 << 8 ? CPU_ARM64_LSE : 0;
    found |= (bits & 1 << 9) && (bits & 1 << 10) ? CPU_ARM64_FP16 : 0;
    found |= bits & 1 << 13 ? CPU_ARM64_JSCVT : 0;
    found |= bits & 1 << 17 ? CPU_ARM64_SHA3 : 0;
    found |= bits & 1 << 20 ? CPU_ARM64_DotProd : 0;
    found |= getauxval(AT_HWCAP2) & 1 << 8 ? CPU_ARM64_FRINTTS : 0;
#elif defined(__aarch64__) && defined(__APPLE__)
    found |= has("hw.optional.arm.FEAT_LSE") ? CPU_ARM64_LSE : 0;
    found |= has("hw.optional.arm.FEAT_FP16") ? CPU_ARM64_FP16 : 0;
    found |= has("hw.optional.arm.FEAT_JSCVT") ? CPU_ARM64_JSCVT : 0;
    found |= has("hw.optional.arm.FEAT_SHA3") ? CPU_ARM64_SHA3 : 0;
    found |= has("hw.optional.arm.FEAT_DotProd") ? CPU_ARM64_DotProd : 0;
    found |= has("hw.optional.arm.FEAT_FRINTTS") ? CPU_ARM64_FRINTTS : 0;
#elif defined(_WIN32)
    found |= IsProcessorFeaturePresent(34) ? CPU_ARM64_LSE : 0;
    found |= IsProcessorFeaturePresent(43) ? CPU_ARM64_DotProd : 0;
    found |= IsProcessorFeaturePresent(44) ? CPU_ARM64_JSCVT : 0;
#elif !defined(__aarch64__)
    found = CPU_ARM64_LSE | CPU_ARM64_FP16 | CPU_ARM64_JSCVT | CPU_ARM64_DotProd | CPU_ARM64_SHA3 | CPU_ARM64_FRINTTS;
#endif
    return found;
}

uint32_t CPUFeatures_supported(void)
{
    static uint32_t features;
    static bool asked;
    if (!asked) {
        features = collectCPUFeatures();
        asked = true;
    }
    return features & ~CPUFeatures_mask;
}

static bool supportsRoundFloatToIntegerFloat(void) { return CPUFeatures_supported() & CPU_ARM64_FRINTTS; }
bool MacroAssembler_supportsFloat16(void) { return CPUFeatures_supported() & CPU_ARM64_FP16; }

enum { DataTemp, MemoryTemp };
static const U tempRegister[2] = { dataTempRegister, memoryTempRegister };
static const U dT = dataTempRegister, mT = memoryTempRegister;

static U registerIDNoInvalidate(J *jit, int which)
{
    (void)jit;
    assert(jit->allowScratch);
    return tempRegister[which];
}
static void invalidate(J *jit, int which) { jit->tempRegistersValidBits &= ~(1u << which); }
static void setValue(J *jit, int which, int64_t value)
{
    jit->tempRegisterValue[which] = value;
    jit->tempRegistersValidBits |= 1u << which;
}
static bool isValid(J *jit, int which) { return jit->tempRegistersValidBits >> which & 1; }
static GPRReg dataTemp(J *jit)
{
    invalidate(jit, DataTemp);
    return (GPRReg)registerIDNoInvalidate(jit, DataTemp);
}
static GPRReg memoryTemp(J *jit)
{
    invalidate(jit, MemoryTemp);
    return (GPRReg)registerIDNoInvalidate(jit, MemoryTemp);
}

void MacroAssembler_invalidateAllTempRegisters(J *jit) { jit->tempRegistersValidBits = 0; }

bool MacroAssembler_beginAllowScratch(J *jit)
{
    bool before = jit->allowScratch;
    if (!before)
        MacroAssembler_invalidateAllTempRegisters(jit);
    jit->allowScratch = true;
    return before;
}

bool MacroAssembler_beginDisallowScratch(J *jit)
{
    bool before = jit->allowScratch;
    jit->allowScratch = false;
    return before;
}

void MacroAssembler_endScratchScope(J *jit, bool before)
{
    if (before && !jit->allowScratch)
        MacroAssembler_invalidateAllTempRegisters(jit);
    jit->allowScratch = before;
}

static U d(FPRReg reg)
{
    assert(reg >= firstFPRIndex && reg < firstFPRIndex + 32);
    return (U)reg - firstFPRIndex;
}

static ARM64Condition relational(RelationalCondition cond)
{
    switch (cond) {
    case Equal: return ConditionEQ;
    case NotEqual: return ConditionNE;
    case Above: return ConditionHI;
    case AboveOrEqual: return ConditionHS;
    case Below: return ConditionLO;
    case BelowOrEqual: return ConditionLS;
    case GreaterThan: return ConditionGT;
    case GreaterThanOrEqual: return ConditionGE;
    case LessThan: return ConditionLT;
    case LessThanOrEqual: return ConditionLE;
    }
    __builtin_unreachable();
}

static ARM64Condition result(ResultCondition cond)
{
    switch (cond) {
    case Carry: return ConditionCS;
    case Overflow: return ConditionVS;
    case Signed: return ConditionMI;
    case PositiveOrZero: return ConditionPL;
    case Zero: return ConditionEQ;
    case NonZero: return ConditionNE;
    }
    __builtin_unreachable();
}

/// Two conditions have no flag of their own: whoever asks for DoubleNotEqualAndOrdered or DoubleEqualOrUnordered takes care of them first.
static ARM64Condition ofDouble(DoubleCondition cond)
{
    switch (cond) {
    case DoubleEqualAndOrdered: return ConditionEQ;
    case DoubleNotEqualAndOrdered: return ConditionVC;
    case DoubleGreaterThanAndOrdered: return ConditionGT;
    case DoubleGreaterThanOrEqualAndOrdered: return ConditionGE;
    case DoubleLessThanAndOrdered: return ConditionLO;
    case DoubleLessThanOrEqualAndOrdered: return ConditionLS;
    case DoubleEqualOrUnordered: return ConditionVS;
    case DoubleNotEqualOrUnordered: return ConditionNE;
    case DoubleGreaterThanOrUnordered: return ConditionHI;
    case DoubleGreaterThanOrEqualOrUnordered: return ConditionHS;
    case DoubleLessThanOrUnordered: return ConditionLT;
    case DoubleLessThanOrEqualOrUnordered: return ConditionLE;
    }
    __builtin_unreachable();
}

static bool commuteCompareToZeroIntoTest(RelationalCondition cond, ResultCondition *out)
{
    switch (cond) {
    case Equal: *out = Zero; return true;
    case NotEqual: *out = NonZero; return true;
    case LessThan: *out = Signed; return true;
    case GreaterThanOrEqual: *out = PositiveOrZero; return true;
    case Above: *out = NonZero; return true;
    case BelowOrEqual: *out = Zero; return true;
    case AboveOrEqual:
    case Below:
    case GreaterThan:
    case LessThanOrEqual:
        return false;
    }
    __builtin_unreachable();
}

typedef struct ShiftedImm { U u12, shift; bool inverted; } ShiftedImm;
static bool tryExtractShiftedImm(int64_t v, ShiftedImm *out)
{
    int64_t negated = (int64_t)(0 - (uint64_t)v);
    if (ARM64_isUInt12(v))
        *out = (ShiftedImm){ (U)v, 0, false };
    else if (ARM64_isUInt12(negated))
        *out = (ShiftedImm){ (U)negated, 0, true };
    else if (v & 4095)
        return false;
    else if (ARM64_isUInt12(v >> 12))
        *out = (ShiftedImm){ (U)(v >> 12), 12, false };
    else if (ARM64_isUInt12(-(v >> 12)))
        *out = (ShiftedImm){ (U)-(v >> 12), 12, true };
    else
        return false;
    return true;
}

static void moveInternal(J *jit, bool sf, int64_t value, U dest)
{
    U count = sf ? 4 : 2, encoded;
    uint64_t v = sf ? (uint64_t)value : (uint32_t)value;
    if (!v) {
        A(moveWide, sf, MoveWide_Z, dest, 0, 0);
        return;
    }
    if (v == (sf ? ~UINT64_C(0) : UINT32_MAX)) {
        A(moveWide, sf, MoveWide_N, dest, 0, 0);
        return;
    }
    if (ARM64_logicalImmediate(v, sf ? 64 : 32, &encoded)) {
        A(logicalImmediate, sf, Logical_ORR, dest, ARM64_zr, encoded);
        return;
    }
    uint16_t halfword[4];
    int zeroOrNegateVote = 0;
    for (U i = 0; i < count; i++) {
        halfword[i] = (uint16_t)(v >> (16 * i));
        zeroOrNegateVote += halfword[i] ? halfword[i] == 0xffff ? -1 : 0 : 1;
    }
    bool negate = zeroOrNegateVote < 0, needToClearRegister = true;
    for (U i = 0; i < count; i++) {
        if (halfword[i] == (negate ? 0xffff : 0))
            continue;
        if (needToClearRegister)
            A(moveWide, sf, negate ? MoveWide_N : MoveWide_Z, dest, negate ? (uint16_t)~halfword[i] : halfword[i], 16 * i);
        else
            A(moveWide, sf, MoveWide_K, dest, halfword[i], 16 * i);
        needToClearRegister = false;
    }
}

static bool tryMoveUsingCacheRegisterContents(J *jit, bool sf, int64_t immediate, int which)
{
    if (!isValid(jit, which))
        return false;
    U encoded, reg = registerIDNoInvalidate(jit, which);
    uint64_t wanted = (uint64_t)immediate, current = (uint64_t)jit->tempRegisterValue[which];
    if (wanted == current)
        return true;
    if (ARM64_logicalImmediate(wanted, sf ? 64 : 32, &encoded))
        A(logicalImmediate, sf, Logical_ORR, reg, ARM64_zr, encoded);
    else if (wanted >> 32 == current >> 32) {
        if ((wanted ^ current) & 0xffff0000)
            A(moveWide, sf, MoveWide_K, reg, (uint16_t)(wanted >> 16), 16);
        if ((wanted ^ current) & 0xffff)
            A(moveWide, sf, MoveWide_K, reg, (uint16_t)wanted, 0);
    } else
        return false;
    setValue(jit, which, immediate);
    return true;
}

static GPRReg moveToCachedReg(J *jit, bool sf, int64_t value, int which)
{
    if (!sf)
        value = (uint32_t)value;
    U reg = registerIDNoInvalidate(jit, which);
    if (!tryMoveUsingCacheRegisterContents(jit, sf, value, which)) {
        moveInternal(jit, sf, value, reg);
        setValue(jit, which, value);
    }
    return (GPRReg)reg;
}

void move32_ir(J *jit, Imm imm, GPRReg dest) { moveInternal(jit, false, imm.value, dest); }
void move_ir(J *jit, Imm imm, GPRReg dest) { moveInternal(jit, true, imm.value, dest); }
void move32WithoutClobberingFlags_ir(J *jit, Imm imm, GPRReg dest) { move32_ir(jit, imm, dest); }
void moveWithoutClobberingFlags_ir(J *jit, Imm imm, GPRReg dest) { move_ir(jit, imm, dest); }
void signExtend32To64_ir(J *jit, Imm imm, GPRReg dest) { moveInternal(jit, true, (int32_t)imm.value, dest); }
void zeroExtend32ToWord_ir(J *jit, Imm imm, GPRReg dest) { moveInternal(jit, true, (uint32_t)imm.value, dest); }

void move_rr(J *jit, GPRReg src, GPRReg dest)
{
    if (src == dest)
        return;
    if (src == ARM64_zr && dest != ARM64_sp)
        A(moveWide, true, MoveWide_Z, dest, 0, 0);
    else
        A(mov, true, dest, src);
}

void zeroExtend32ToWord_rr(J *jit, GPRReg src, GPRReg dest)
{
    if (src == ARM64_zr && dest != ARM64_sp)
        A(moveWide, false, MoveWide_Z, dest, 0, 0);
    else
        A(mov, false, dest, src);
}

void swap_rr(J *jit, GPRReg a, GPRReg b)
{
    if (a == b)
        return;
    GPRReg temp = dataTemp(jit);
    move_rr(jit, a, temp);
    move_rr(jit, b, a);
    move_rr(jit, temp, b);
}

void signExtend32To64_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, true, Bitfield_SBFM, dest, src, 0, 31); }
void zeroExtend8To32_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, false, Bitfield_UBFM, dest, src, 0, 7); }
void zeroExtend16To32_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, false, Bitfield_UBFM, dest, src, 0, 15); }
void zeroExtend48ToWord_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, true, Bitfield_UBFM, dest, src, 0, 47); }
void signExtend8To32_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, false, Bitfield_SBFM, dest, src, 0, 7); }
void signExtend16To32_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, false, Bitfield_SBFM, dest, src, 0, 15); }
void signExtend8To64_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, true, Bitfield_SBFM, dest, src, 0, 7); }
void signExtend16To64_rr(J *jit, GPRReg src, GPRReg dest) { A(bitfield, true, Bitfield_SBFM, dest, src, 0, 15); }

static bool tryAccessWithOffset(J *jit, ARM64MemOp op, U rt, U rn, int64_t offset)
{
    if (ARM64_canEncodeSImmOffset(offset))
        A(loadStoreUnscaled, op, rt, rn, (int32_t)offset);
    else if (ARM64_canEncodePImmOffset(op.scale, offset))
        A(loadStoreUnsigned, op, rt, rn, (U)offset);
    else
        return false;
    return true;
}

static void accessAddress(J *jit, ARM64MemOp op, U rt, Address a)
{
    if (tryAccessWithOffset(jit, op, rt, a.base, a.offset))
        return;
    GPRReg temp = memoryTemp(jit);
    signExtend32To64_ir(jit, TrustedImm(a.offset), temp);
    A(loadStoreRegister, op, rt, a.base, temp, UXTX, 0);
}

static bool tryFoldBaseAndOffsetPart(J *jit, BaseIndex a, U *base)
{
    ShiftedImm imm;
    *base = a.base;
    if (!a.offset)
        return true;
    if (!tryExtractShiftedImm(a.offset, &imm))
        return false;
    *base = memoryTemp(jit);
    A(addSubImmediate, true, imm.inverted, false, *base, a.base, imm.u12, imm.shift);
    return true;
}

static ARM64Extend indexExtendType(BaseIndex a)
{
    switch ((Extend)a.extend) {
    case Extend_None: return UXTX;
    case Extend_ZExt32: return UXTW;
    case Extend_SExt32: return SXTW;
    }
    __builtin_unreachable();
}

static void accessIndex(J *jit, ARM64MemOp op, U rt, BaseIndex a)
{
    U base;
    if ((a.scale == TimesOne || a.scale == op.scale) && tryFoldBaseAndOffsetPart(jit, a, &base)) {
        A(loadStoreRegister, op, rt, base, a.index, indexExtendType(a), a.scale);
        return;
    }
    GPRReg temp = memoryTemp(jit);
    signExtend32To64_ir(jit, TrustedImm(a.offset), temp);
    A(addSubExtended, true, false, false, temp, temp, a.index, indexExtendType(a), a.scale);
    A(loadStoreRegister, op, rt, a.base, temp, UXTX, 0);
}

static U absoluteAddressFoldableOffset(U scale, int64_t address)
{
    U offset = address & 0xffff, encoded;
    if (!offset || !ARM64_canEncodePImmOffset(scale, offset) || ARM64_logicalImmediate((uint64_t)address, 64, &encoded))
        return 0;
    int zeroOrNegateVote = 0;
    for (U i = 1; i < 4; i++) {
        uint16_t halfword = (uint16_t)((uint64_t)address >> (16 * i));
        zeroOrNegateVote += halfword ? halfword == 0xffff ? -1 : 0 : 1;
    }
    return zeroOrNegateVote >= 0 ? offset : 0;
}

static void accessAbsolute(J *jit, ARM64MemOp op, U rt, AbsoluteAddress a, bool isLoad)
{
    int64_t address = (int64_t)(uintptr_t)a.ptr;
    U base = registerIDNoInvalidate(jit, MemoryTemp);
    bool clobbers = isLoad && rt == mT;
    if (isValid(jit, MemoryTemp)) {
        int64_t current = jit->tempRegisterValue[MemoryTemp], delta = (int64_t)((uint64_t)address - (uint64_t)current);
        if (clobbers)
            invalidate(jit, MemoryTemp);
        if (tryAccessWithOffset(jit, op, rt, base, delta))
            return;
        if ((address & ~INT64_C(0xffff)) == (current & ~INT64_C(0xffff))) {
            A(moveWide, true, MoveWide_K, base, (uint16_t)address, 0);
            if (!clobbers)
                setValue(jit, MemoryTemp, address);
            A(loadStoreUnsigned, op, rt, base, 0);
            return;
        }
    }
    U offset = absoluteAddressFoldableOffset(op.scale, address);
    moveInternal(jit, true, address - offset, base);
    if (clobbers)
        invalidate(jit, MemoryTemp);
    else
        setValue(jit, MemoryTemp, address - offset);
    A(loadStoreUnsigned, op, rt, base, offset);
}

static void accessAbsoluteByRegister(J *jit, ARM64MemOp op, U rt, AbsoluteAddress a, bool isLoadOfGPR)
{
    U base = moveToCachedReg(jit, true, (int64_t)(uintptr_t)a.ptr, MemoryTemp);
    A(loadStoreRegister, op, rt, base, ARM64_zr, UXTX, 0);
    if (isLoadOfGPR && rt == mT)
        invalidate(jit, MemoryTemp);
}

#define LOAD(name, op) \
    void name##_mr(J *jit, Address a, GPRReg dest) { accessAddress(jit, ARM64_##op, dest, a); } \
    void name##_xr(J *jit, BaseIndex a, GPRReg dest) { accessIndex(jit, ARM64_##op, dest, a); }
LOAD(load8, ldrb)
LOAD(load8SignedExtendTo32, ldrsb32)
LOAD(load8SignedExtendTo64, ldrsb64)
LOAD(load16, ldrh)
LOAD(load16SignedExtendTo32, ldrsh32)
LOAD(load16SignedExtendTo64, ldrsh64)
LOAD(load32, ldr32)
LOAD(load32SignedExtendTo64, ldrsw)
LOAD(load64, ldr64)

void load8_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsolute(jit, ARM64_ldrb, dest, a, true); }
void load16_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsolute(jit, ARM64_ldrh, dest, a, true); }
void load32_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsolute(jit, ARM64_ldr32, dest, a, true); }
void load64_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsolute(jit, ARM64_ldr64, dest, a, true); }
void load8SignedExtendTo32_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsoluteByRegister(jit, ARM64_ldrsb32, dest, a, true); }
void load16SignedExtendTo32_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsoluteByRegister(jit, ARM64_ldrsh32, dest, a, true); }

#define STORE(name, op) \
    void name##_rm(J *jit, GPRReg src, Address a) { accessAddress(jit, ARM64_##op, src, a); } \
    void name##_rx(J *jit, GPRReg src, BaseIndex a) { accessIndex(jit, ARM64_##op, src, a); } \
    void name##_ra(J *jit, GPRReg src, AbsoluteAddress a) { accessAbsolute(jit, ARM64_##op, src, a, false); }
STORE(store8, strb)
STORE(store16, strh)
STORE(store32, str32)
STORE(store64, str64)

#define LOAD_FP(name, op) \
    void name##_mf(J *jit, Address a, FPRReg dest) { accessAddress(jit, ARM64_##op, d(dest), a); } \
    void name##_xf(J *jit, BaseIndex a, FPRReg dest) { accessIndex(jit, ARM64_##op, d(dest), a); } \
    void name##_af(J *jit, AbsoluteAddress a, FPRReg dest) { accessAbsoluteByRegister(jit, ARM64_##op, d(dest), a, false); }
LOAD_FP(loadDouble, ldrD)
LOAD_FP(loadFloat, ldrS)
LOAD_FP(loadVector, ldrQ)
#define STORE_FP(name, op) \
    void name##_fm(J *jit, FPRReg src, Address a) { accessAddress(jit, ARM64_##op, d(src), a); } \
    void name##_fx(J *jit, FPRReg src, BaseIndex a) { accessIndex(jit, ARM64_##op, d(src), a); } \
    void name##_fa(J *jit, FPRReg src, AbsoluteAddress a) { accessAbsoluteByRegister(jit, ARM64_##op, d(src), a, false); }
STORE_FP(storeDouble, strD)
STORE_FP(storeFloat, strS)
STORE_FP(storeVector, strQ)

static GPRReg small(J *jit, Imm imm, int64_t value)
{
    (void)imm;
    if (!value)
        return ARM64_zr;
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, TrustedImm(value), temp);
    return temp;
}
#define STORE_SMALL(name, type) \
    void name##_im(J *jit, Imm imm, Address a) { name##_rm(jit, small(jit, imm, (type)imm.value), a); } \
    void name##_ix(J *jit, Imm imm, BaseIndex a) { name##_rx(jit, small(jit, imm, (type)imm.value), a); } \
    void name##_ia(J *jit, Imm imm, AbsoluteAddress a) { name##_ra(jit, small(jit, imm, (type)imm.value), a); }
STORE_SMALL(store8, int8_t)
STORE_SMALL(store16, int16_t)

static GPRReg cached(J *jit, bool sf, Imm imm) { return (sf ? imm.value : (int32_t)imm.value) ? moveToCachedReg(jit, sf, imm.value, DataTemp) : (GPRReg)ARM64_zr; }
void store32_im(J *jit, Imm imm, Address a) { store32_rm(jit, cached(jit, false, imm), a); }
void store32_ix(J *jit, Imm imm, BaseIndex a) { store32_rx(jit, cached(jit, false, imm), a); }
void store32_ia(J *jit, Imm imm, AbsoluteAddress a) { store32_ra(jit, cached(jit, false, imm), a); }
void store64_im(J *jit, Imm imm, Address a) { store64_rm(jit, cached(jit, true, imm), a); }
void store64_ix(J *jit, Imm imm, BaseIndex a) { store64_rx(jit, cached(jit, true, imm), a); }
void store64_ia(J *jit, Imm imm, AbsoluteAddress a) { store64_ra(jit, cached(jit, true, imm), a); }

#define INDEXED(size) \
    void load##size##_pr(J *jit, PreIndexAddress a, GPRReg dest) { A(loadStoreIndexed, ARM64_ldr##size, PreIndex, dest, a.base, a.index); } \
    void load##size##_qr(J *jit, PostIndexAddress a, GPRReg dest) { A(loadStoreIndexed, ARM64_ldr##size, PostIndex, dest, a.base, a.index); } \
    void store##size##_rp(J *jit, GPRReg src, PreIndexAddress a) { A(loadStoreIndexed, ARM64_str##size, PreIndex, src, a.base, a.index); } \
    void store##size##_rq(J *jit, GPRReg src, PostIndexAddress a) { A(loadStoreIndexed, ARM64_str##size, PostIndex, src, a.base, a.index); }
INDEXED(32)
INDEXED(64)

static Address normalizePairOverflow(J *jit, Address a, int32_t size)
{
    if (a.offset <= INT32_MAX - size)
        return a;
    GPRReg temp = memoryTemp(jit);
    add64_irr(jit, TrustedImm(a.offset), a.base, temp);
    return (Address){ temp, 0 };
}

#define PAIR(name, pair, size) \
    void loadPair##name##_mrr(J *jit, Address a, GPRReg dest1, GPRReg dest2) \
    { \
        if (ARM64_isValidPairImm(size == 8 ? 3 : 2, a.offset)) \
            A(loadStorePair, pair, true, PairOffset, dest1, dest2, a.base, a.offset); \
        else { \
            Address base = normalizePairOverflow(jit, a, size); \
            if (base.base == dest1) { \
                load##name##_mr(jit, (Address){ base.base, base.offset + size }, dest2); \
                load##name##_mr(jit, base, dest1); \
            } else { \
                load##name##_mr(jit, base, dest1); \
                load##name##_mr(jit, (Address){ base.base, base.offset + size }, dest2); \
            } \
        } \
    } \
    void storePair##name##_rrm(J *jit, GPRReg src1, GPRReg src2, Address a) \
    { \
        if (ARM64_isValidPairImm(size == 8 ? 3 : 2, a.offset)) \
            A(loadStorePair, pair, false, PairOffset, src1, src2, a.base, a.offset); \
        else { \
            Address base = normalizePairOverflow(jit, a, size); \
            store##name##_rm(jit, src1, base); \
            store##name##_rm(jit, src2, (Address){ base.base, base.offset + size }); \
        } \
    }
PAIR(32, Pair_32, 4)
PAIR(64, Pair_64, 8)
void loadPair64_prr(J *jit, PreIndexAddress a, GPRReg dest1, GPRReg dest2) { A(loadStorePair, Pair_64, true, PreIndex, dest1, dest2, a.base, a.index); }
void loadPair64_qrr(J *jit, PostIndexAddress a, GPRReg dest1, GPRReg dest2) { A(loadStorePair, Pair_64, true, PostIndex, dest1, dest2, a.base, a.index); }
void storePair64_rrp(J *jit, GPRReg src1, GPRReg src2, PreIndexAddress a) { A(loadStorePair, Pair_64, false, PreIndex, src1, src2, a.base, a.index); }
void storePair64_rrq(J *jit, GPRReg src1, GPRReg src2, PostIndexAddress a) { A(loadStorePair, Pair_64, false, PostIndex, src1, src2, a.base, a.index); }

#define PAIR_FP(name, pair, size) \
    void loadPair##name##_mff(J *jit, Address a, FPRReg dest1, FPRReg dest2) \
    { \
        if (ARM64_isValidPairImm(size == 8 ? 3 : 2, a.offset)) \
            A(loadStorePair, pair, true, PairOffset, d(dest1), d(dest2), a.base, a.offset); \
        else { \
            Address base = normalizePairOverflow(jit, a, size); \
            load##name##_mf(jit, base, dest1); \
            load##name##_mf(jit, (Address){ base.base, base.offset + size }, dest2); \
        } \
    } \
    void storePair##name##_ffm(J *jit, FPRReg src1, FPRReg src2, Address a) \
    { \
        if (ARM64_isValidPairImm(size == 8 ? 3 : 2, a.offset)) \
            A(loadStorePair, pair, false, PairOffset, d(src1), d(src2), a.base, a.offset); \
        else { \
            Address base = normalizePairOverflow(jit, a, size); \
            store##name##_fm(jit, src1, base); \
            store##name##_fm(jit, src2, (Address){ base.base, base.offset + size }); \
        } \
    }
PAIR_FP(Float, Pair_S, 4)
PAIR_FP(Double, Pair_D, 8)

void pushPair_rr(J *jit, GPRReg src1, GPRReg src2) { A(loadStorePair, Pair_64, false, PreIndex, src1, src2, ARM64_sp, -16); }
void popPair_rr(J *jit, GPRReg dest1, GPRReg dest2) { A(loadStorePair, Pair_64, true, PostIndex, dest1, dest2, ARM64_sp, 16); }
void pushToSave_r(J *jit, GPRReg src) { A(loadStoreIndexed, ARM64_str64, PreIndex, src, ARM64_sp, -16); }
void popToRestore_r(J *jit, GPRReg dest) { A(loadStoreIndexed, ARM64_ldr64, PostIndex, dest, ARM64_sp, 16); }
void pushToSave_m(J *jit, Address a)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    pushToSave_r(jit, temp);
}
void pushToSave_i(J *jit, Imm imm)
{
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, imm, temp);
    pushToSave_r(jit, temp);
}
void pushToSave_f(J *jit, FPRReg src)
{
    sub64_ir(jit, TrustedImm(16), stackPointerRegister);
    storeDouble_fm(jit, src, (Address){ stackPointerRegister, 0 });
}
void popToRestore_f(J *jit, FPRReg dest)
{
    loadDouble_mf(jit, (Address){ stackPointerRegister, 0 }, dest);
    add64_ir(jit, TrustedImm(16), stackPointerRegister);
}

void move_mmr(J *jit, Address src, Address dest, GPRReg temp)
{
    load64_mr(jit, src, temp);
    store64_rm(jit, temp, dest);
}
void move32_mmr(J *jit, Address src, Address dest, GPRReg temp)
{
    load32_mr(jit, src, temp);
    store32_rm(jit, temp, dest);
}
void moveDouble_mmf(J *jit, Address src, Address dest, FPRReg temp)
{
    loadDouble_mf(jit, src, temp);
    storeDouble_fm(jit, temp, dest);
}
void moveFloat_mmf(J *jit, Address src, Address dest, FPRReg temp)
{
    loadFloat_mf(jit, src, temp);
    storeFloat_fm(jit, temp, dest);
}
void moveVector_mmf(J *jit, Address src, Address dest, FPRReg temp)
{
    loadVector_mf(jit, src, temp);
    storeVector_fm(jit, temp, dest);
}

static int64_t sized(bool sf, Imm imm) { return sf ? imm.value : (int32_t)imm.value; }
static void moveSized(J *jit, bool sf, GPRReg src, GPRReg dest)
{
    if (sf)
        move_rr(jit, src, dest);
    else
        zeroExtend32ToWord_rr(jit, src, dest);
}

static void addSubByTemp(J *jit, bool sf, bool isSub, bool setFlags, int64_t value, GPRReg src, GPRReg dest, GPRReg temp)
{
    ShiftedImm imm;
    if (tryExtractShiftedImm(value, &imm)) {
        A(addSubImmediate, sf, isSub != imm.inverted, setFlags, dest, src, imm.u12, imm.shift);
        return;
    }
    if (temp == dT)
        dataTemp(jit);
    else
        memoryTemp(jit);
    moveInternal(jit, sf, value, temp);
    A(addSub, sf, isSub, setFlags, dest, src, temp);
}

void add32_irr(J *jit, Imm imm, GPRReg src, GPRReg dest)
{
    ShiftedImm shifted;
    int32_t value = (int32_t)imm.value;
    if (!value)
        zeroExtend32ToWord_rr(jit, src, dest);
    else if (tryExtractShiftedImm(value, &shifted) || src == dest)
        addSubByTemp(jit, false, false, false, value, src, dest, dT);
    else {
        move32_ir(jit, imm, dest);
        add32_rr(jit, src, dest);
    }
}
void add64_irr(J *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (!imm.value)
        move_rr(jit, src, dest);
    else
        addSubByTemp(jit, true, false, false, imm.value, src, dest, dT);
}
void sub32_rir(J *jit, GPRReg src, Imm imm, GPRReg dest)
{
    if (!(int32_t)imm.value)
        zeroExtend32ToWord_rr(jit, src, dest);
    else
        addSubByTemp(jit, false, true, false, (int32_t)imm.value, src, dest, dT);
}
void sub64_rir(J *jit, GPRReg src, Imm imm, GPRReg dest)
{
    if (!imm.value)
        move_rr(jit, src, dest);
    else
        addSubByTemp(jit, true, true, false, imm.value, src, dest, dT);
}
void add32_ir(J *jit, Imm imm, GPRReg dest) { add32_irr(jit, imm, dest, dest); }
void add64_ir(J *jit, Imm imm, GPRReg dest) { add64_irr(jit, imm, dest, dest); }
void sub32_ir(J *jit, Imm imm, GPRReg dest) { sub32_rir(jit, dest, imm, dest); }
void sub64_ir(J *jit, Imm imm, GPRReg dest) { sub64_rir(jit, dest, imm, dest); }
void addPtrNoFlags_ir(J *jit, Imm imm, GPRReg dest) { add64_ir(jit, imm, dest); }

static void addRegisters(J *jit, bool sf, GPRReg a, GPRReg b, GPRReg dest)
{
    if (b == ARM64_sp) {
        b = a;
        a = ARM64_sp;
    }
    A(addSub, sf, false, false, dest, a, b);
}
void add32_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { addRegisters(jit, false, a, b, dest); }
void add64_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { addRegisters(jit, true, a, b, dest); }
void add32_rr(J *jit, GPRReg src, GPRReg dest) { addRegisters(jit, false, dest, src, dest); }
void add64_rr(J *jit, GPRReg src, GPRReg dest) { addRegisters(jit, true, dest, src, dest); }
void sub32_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest) { A(addSub, false, true, false, dest, left, right); }
void sub64_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest) { A(addSub, true, true, false, dest, left, right); }
void sub32_rr(J *jit, GPRReg src, GPRReg dest) { sub32_rrr(jit, dest, src, dest); }
void sub64_rr(J *jit, GPRReg src, GPRReg dest) { sub64_rrr(jit, dest, src, dest); }
void addZeroExtend64_rrr(J *jit, GPRReg src, GPRReg srcExtend, GPRReg dest) { A(addSubExtended, true, false, false, dest, src, srcExtend, UXTW, 0); }
void addSignExtend64_rrr(J *jit, GPRReg src, GPRReg srcExtend, GPRReg dest) { A(addSubExtended, true, false, false, dest, src, srcExtend, SXTW, 0); }

#define MEMORY(kind, type, letter) \
    void add32_i##letter(J *jit, Imm imm, type a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load32_##letter##r(jit, a, temp); \
        addSubByTemp(jit, false, false, false, (int32_t)imm.value, temp, temp, mT); \
        store32_r##letter(jit, temp, a); \
    } \
    void sub32_i##letter(J *jit, Imm imm, type a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load32_##letter##r(jit, a, temp); \
        addSubByTemp(jit, false, true, false, (int32_t)imm.value, temp, temp, mT); \
        store32_r##letter(jit, temp, a); \
    } \
    void add64_i##letter(J *jit, Imm imm, type a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load64_##letter##r(jit, a, temp); \
        addSubByTemp(jit, true, false, false, imm.value, temp, temp, mT); \
        store64_r##letter(jit, temp, a); \
    } \
    void add32_##letter##r(J *jit, type a, GPRReg dest) \
    { \
        GPRReg temp = dataTemp(jit); \
        load32_##letter##r(jit, a, temp); \
        add32_rr(jit, temp, dest); \
    } \
    void add64_##letter##r(J *jit, type a, GPRReg dest) \
    { \
        GPRReg temp = dataTemp(jit); \
        load64_##letter##r(jit, a, temp); \
        add64_rr(jit, temp, dest); \
    } \
    void or32_r##letter(J *jit, GPRReg src, type a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load32_##letter##r(jit, a, temp); \
        A(logicalShifted, false, Logical_ORR, false, temp, temp, src, LSL, 0); \
        store32_r##letter(jit, temp, a); \
    }
MEMORY(address, Address, m)
MEMORY(absolute, AbsoluteAddress, a)

void add64_rm(J *jit, GPRReg src, Address a)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    add64_rr(jit, src, temp);
    store64_rm(jit, temp, a);
}
void add8_im(J *jit, Imm imm, Address a)
{
    GPRReg temp = memoryTemp(jit), sum = dataTemp(jit);
    load8_mr(jit, a, temp);
    add32_irr(jit, imm, temp, sum);
    store8_rm(jit, sum, a);
}
void sub32_mr(J *jit, Address a, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, a, temp);
    sub32_rr(jit, temp, dest);
}

static void lea(J *jit, bool sf, Address a, GPRReg dest)
{
    if (sf)
        add64_irr(jit, TrustedImm(a.offset), a.base, dest);
    else
        add32_irr(jit, TrustedImm(a.offset), a.base, dest);
}
void lea32_mr(J *jit, Address a, GPRReg dest) { lea(jit, false, a, dest); }
void lea64_mr(J *jit, Address a, GPRReg dest) { lea(jit, true, a, dest); }
void getEffectiveAddress_mr(J *jit, Address a, GPRReg dest) { lea(jit, true, a, dest); }
void getEffectiveAddress_xr(J *jit, BaseIndex a, GPRReg dest)
{
    assert(!a.extend);
    if (dest == ARM64_sp || a.base == ARM64_sp)
        A(addSubExtended, true, false, false, dest, a.base, a.index, UXTX, a.scale);
    else
        A(addSubShifted, true, false, false, dest, a.base, a.index, LSL, a.scale);
    if (a.offset)
        add64_ir(jit, TrustedImm(a.offset), dest);
}

static void logical(J *jit, bool sf, ARM64Logical op, Imm imm, GPRReg src, GPRReg dest)
{
    U encoded;
    int64_t value = sized(sf, imm);
    if (ARM64_logicalImmediate((uint64_t)value, sf ? 64 : 32, &encoded)) {
        A(logicalImmediate, sf, op, dest, src, encoded);
        return;
    }
    GPRReg temp = dataTemp(jit);
    moveInternal(jit, sf, value, temp);
    A(logicalShifted, sf, op, false, dest, src, temp, LSL, 0);
}
static void andImmediate(J *jit, bool sf, Imm imm, GPRReg src, GPRReg dest)
{
    int64_t value = sized(sf, imm);
    if (!value)
        moveInternal(jit, false, 0, dest);
    else if (value == -1)
        moveSized(jit, sf, src, dest);
    else if (sf && value == UINT32_MAX)
        zeroExtend32ToWord_rr(jit, src, dest);
    else
        logical(jit, sf, Logical_AND, imm, src, dest);
}
static void orImmediate(J *jit, bool sf, Imm imm, GPRReg src, GPRReg dest)
{
    int64_t value = sized(sf, imm);
    if (!value)
        moveSized(jit, sf, src, dest);
    else if (value == -1)
        moveInternal(jit, sf, -1, dest);
    else
        logical(jit, sf, Logical_ORR, imm, src, dest);
}
static void xorImmediate(J *jit, bool sf, Imm imm, GPRReg src, GPRReg dest)
{
    int64_t value = sized(sf, imm);
    if (!value)
        moveSized(jit, sf, src, dest);
    else if (value == -1)
        A(logicalShifted, sf, Logical_ORR, true, dest, ARM64_zr, src, LSL, 0);
    else
        logical(jit, sf, Logical_EOR, imm, src, dest);
}
#define LOGICAL(name, op, size, sf) \
    void name##size##_irr(J *jit, Imm imm, GPRReg src, GPRReg dest) { name##Immediate(jit, sf, imm, src, dest); } \
    void name##size##_ir(J *jit, Imm imm, GPRReg dest) { name##Immediate(jit, sf, imm, dest, dest); } \
    void name##size##_rrr(J *jit, GPRReg op1, GPRReg op2, GPRReg dest) { A(logicalShifted, sf, op, false, dest, op1, op2, LSL, 0); } \
    void name##size##_rr(J *jit, GPRReg src, GPRReg dest) { name##size##_rrr(jit, dest, src, dest); }
LOGICAL(and, Logical_AND, 32, false)
LOGICAL(and, Logical_AND, 64, true)
LOGICAL(or, Logical_ORR, 32, false)
LOGICAL(or, Logical_ORR, 64, true)
LOGICAL(xor, Logical_EOR, 32, false)
LOGICAL(xor, Logical_EOR, 64, true)

void and32_mr(J *jit, Address a, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, a, temp);
    and32_rr(jit, temp, dest);
}
void and16_mr(J *jit, Address a, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load16_mr(jit, a, temp);
    and32_rr(jit, temp, dest);
}
void xor32_mr(J *jit, Address a, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, a, temp);
    xor32_rr(jit, temp, dest);
}
void xor64_mr(J *jit, Address a, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    xor64_rr(jit, temp, dest);
}
void xor64_rm(J *jit, GPRReg src, Address a)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    xor64_rr(jit, src, temp);
    store64_rm(jit, temp, a);
}

static bool isLogicalImmediate32(Imm imm)
{
    U encoded;
    return ARM64_logicalImmediate((uint32_t)imm.value, 32, &encoded);
}
#define OR_ABSOLUTE(size) \
    void or##size##_ia(J *jit, Imm imm, AbsoluteAddress a) \
    { \
        bool isLogical = isLogicalImmediate32(imm); \
        GPRReg temp = isLogical ? dataTemp(jit) : memoryTemp(jit); \
        load##size##_ar(jit, a, temp); \
        or32_irr(jit, imm, temp, dataTemp(jit)); \
        store##size##_ra(jit, dT, a); \
    }
OR_ABSOLUTE(8)
OR_ABSOLUTE(16)
OR_ABSOLUTE(32)
#define OR_REGISTER_ABSOLUTE(size) \
    void or##size##_ra(J *jit, GPRReg src, AbsoluteAddress a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load##size##_ar(jit, a, temp); \
        or32_rr(jit, src, temp); \
        store##size##_ra(jit, temp, a); \
    }
OR_REGISTER_ABSOLUTE(8)
OR_REGISTER_ABSOLUTE(16)
void or32_im(J *jit, Imm imm, Address a)
{
    GPRReg temp = memoryTemp(jit), sum = dataTemp(jit);
    load32_mr(jit, a, temp);
    or32_irr(jit, imm, temp, sum);
    store32_rm(jit, sum, a);
}

#define BOTH_SIZES(X) X(32, false) X(64, true)
#define UNARY(size, sf) \
    void not##size##_rr(J *jit, GPRReg src, GPRReg dest) { A(logicalShifted, sf, Logical_ORR, true, dest, ARM64_zr, src, LSL, 0); } \
    void not##size##_r(J *jit, GPRReg dest) { not##size##_rr(jit, dest, dest); } \
    void neg##size##_rr(J *jit, GPRReg src, GPRReg dest) { A(addSub, sf, true, false, dest, ARM64_zr, src); } \
    void neg##size##_r(J *jit, GPRReg dest) { neg##size##_rr(jit, dest, dest); } \
    void countLeadingZeros##size##_rr(J *jit, GPRReg src, GPRReg dest) { A(dataProcessing1, sf, DataProcessing_CLZ, dest, src); } \
    void reverseBits##size##_rr(J *jit, GPRReg src, GPRReg dest) { A(dataProcessing1, sf, DataProcessing_RBIT, dest, src); } \
    void countTrailingZeros##size##_rr(J *jit, GPRReg src, GPRReg dest) \
    { \
        reverseBits##size##_rr(jit, src, dest); \
        countLeadingZeros##size##_rr(jit, dest, dest); \
    } \
    void byteSwap##size##_r(J *jit, GPRReg dest) { A(dataProcessing1, sf, DataProcessing_REV, dest, dest); } \
    void depend##size##_rr(J *jit, GPRReg src, GPRReg dest) { A(logicalShifted, sf, Logical_EOR, false, dest, src, src, LSL, 0); }
BOTH_SIZES(UNARY)
void byteSwap16_r(J *jit, GPRReg dest)
{
    A(dataProcessing1, false, DataProcessing_REV16, dest, dest);
    zeroExtend16To32_rr(jit, dest, dest);
}
void countPopulation32_rrf(J *jit, GPRReg src, GPRReg dest, FPRReg temp)
{
    move32ToFloat_rf(jit, src, temp);
    A(vectorCnt, d(temp), d(temp));
    A(addv, d(temp), d(temp));
    moveFloatTo32_fr(jit, temp, dest);
}
void countPopulation64_rrf(J *jit, GPRReg src, GPRReg dest, FPRReg temp)
{
    move64ToDouble_rf(jit, src, temp);
    A(vectorCnt, d(temp), d(temp));
    A(addv, d(temp), d(temp));
    moveDoubleTo64_fr(jit, temp, dest);
}

static void lsl(J *jit, bool sf, U rd, U rn, U amount) { A(bitfield, sf, Bitfield_UBFM, rd, rn, (0u - amount) & (sf ? 63 : 31), (sf ? 63 : 31) - amount); }
static void lsr(J *jit, bool sf, U rd, U rn, U amount) { A(bitfield, sf, Bitfield_UBFM, rd, rn, amount, sf ? 63 : 31); }
static void asr(J *jit, bool sf, U rd, U rn, U amount) { A(bitfield, sf, Bitfield_SBFM, rd, rn, amount, sf ? 63 : 31); }
static void ror(J *jit, bool sf, U rd, U rn, U amount) { A(extr, sf, rd, rn, rn, amount); }
#define SHIFT(name, size, sf, op, byAmount) \
    void name##size##_rir(J *jit, GPRReg src, Imm imm, GPRReg dest) \
    { \
        U amount = (U)imm.value & (size - 1); \
        if (amount) \
            byAmount(jit, sf, dest, src, amount); \
        else \
            moveSized(jit, sf, src, dest); \
    } \
    void name##size##_ir(J *jit, Imm imm, GPRReg dest) { name##size##_rir(jit, dest, imm, dest); } \
    void name##size##_rrr(J *jit, GPRReg src, GPRReg amount, GPRReg dest) { A(dataProcessing2, sf, op, dest, src, amount); } \
    void name##size##_rr(J *jit, GPRReg amount, GPRReg dest) { name##size##_rrr(jit, dest, amount, dest); }
#define SHIFTS(size, sf) \
    SHIFT(lshift, size, sf, DataProcessing_LSLV, lsl) \
    SHIFT(rshift, size, sf, DataProcessing_ASRV, asr) \
    SHIFT(urshift, size, sf, DataProcessing_LSRV, lsr) \
    SHIFT(rotateRight, size, sf, DataProcessing_RORV, ror)
BOTH_SIZES(SHIFTS)
#define SHIFT_IMMEDIATE(name, size, sf) \
    void name##size##_irr(J *jit, Imm imm, GPRReg amount, GPRReg dest) \
    { \
        GPRReg temp = dataTemp(jit); \
        moveInternal(jit, sf, imm.value, temp); \
        name##size##_rrr(jit, temp, amount, dest); \
    }
SHIFT_IMMEDIATE(lshift, 32, false)
SHIFT_IMMEDIATE(lshift, 64, true)
SHIFT_IMMEDIATE(rshift, 32, false)
SHIFT_IMMEDIATE(urshift, 32, false)
void lshift32_mrr(J *jit, Address src, GPRReg amount, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, src, temp);
    lshift32_rrr(jit, temp, amount, dest);
}
void lshift64_mrr(J *jit, Address src, GPRReg amount, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, src, temp);
    lshift64_rrr(jit, temp, amount, dest);
}

#define MULTIPLY(size, sf) \
    void mul##size##_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest) { A(dataProcessing3, sf, DataProcessing_MADD, false, dest, left, right, ARM64_zr); } \
    void mul##size##_rr(J *jit, GPRReg src, GPRReg dest) { mul##size##_rrr(jit, dest, src, dest); } \
    void multiplyAdd##size##_rrrr(J *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest) { A(dataProcessing3, sf, DataProcessing_MADD, false, dest, l, r, add); } \
    void multiplySub##size##_rrrr(J *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest) { A(dataProcessing3, sf, DataProcessing_MADD, true, dest, l, r, from); } \
    void multiplyNeg##size##_rrr(J *jit, GPRReg l, GPRReg r, GPRReg dest) { A(dataProcessing3, sf, DataProcessing_MADD, true, dest, l, r, ARM64_zr); } \
    void div##size##_rrr(J *jit, GPRReg dividend, GPRReg divisor, GPRReg dest) { A(dataProcessing2, sf, DataProcessing_SDIV, dest, dividend, divisor); } \
    void uDiv##size##_rrr(J *jit, GPRReg dividend, GPRReg divisor, GPRReg dest) { A(dataProcessing2, sf, DataProcessing_UDIV, dest, dividend, divisor); }
BOTH_SIZES(MULTIPLY)
#define MULTIPLY_LONG(extend, op) \
    void multiplyAdd##extend##_rrrr(J *jit, GPRReg l, GPRReg r, GPRReg add, GPRReg dest) { A(dataProcessing3, true, op, false, dest, l, r, add); } \
    void multiplySub##extend##_rrrr(J *jit, GPRReg l, GPRReg r, GPRReg from, GPRReg dest) { A(dataProcessing3, true, op, true, dest, l, r, from); } \
    void multiplyNeg##extend##_rrr(J *jit, GPRReg l, GPRReg r, GPRReg dest) { A(dataProcessing3, true, op, true, dest, l, r, ARM64_zr); } \
    void multiply##extend##_rrr(J *jit, GPRReg l, GPRReg r, GPRReg dest) { A(dataProcessing3, true, op, false, dest, l, r, ARM64_zr); }
MULTIPLY_LONG(SignExtend32, DataProcessing_SMADDL)
MULTIPLY_LONG(ZeroExtend32, DataProcessing_UMADDL)
void mul32_irr(J *jit, Imm imm, GPRReg src, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, imm, temp);
    mul32_rrr(jit, src, temp, dest);
}
void mulHigh32_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest)
{
    multiplySignExtend32_rrr(jit, left, right, dest);
    asr(jit, true, dest, dest, 32);
}
void uMulHigh32_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest)
{
    multiplyZeroExtend32_rrr(jit, left, right, dest);
    lsr(jit, true, dest, dest, 32);
}
void mulHigh64_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest) { A(dataProcessing3, true, DataProcessing_SMULH, false, dest, left, right, ARM64_zr); }
void uMulHigh64_rrr(J *jit, GPRReg left, GPRReg right, GPRReg dest) { A(dataProcessing3, true, DataProcessing_UMULH, false, dest, left, right, ARM64_zr); }

#define BITFIELDS(size, sf) \
    void extractUnsignedBitfield##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_UBFM, dest, src, (U)lsb.value, (U)(lsb.value + width.value - 1)); } \
    void extractSignedBitfield##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_SBFM, dest, src, (U)lsb.value, (U)(lsb.value + width.value - 1)); } \
    void extractInsertBitfieldAtLowEnd##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_BFM, dest, src, (U)lsb.value, (U)(lsb.value + width.value - 1)); } \
    void insertUnsignedBitfieldInZero##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_UBFM, dest, src, (U)-lsb.value & (size - 1), (U)width.value - 1); } \
    void insertSignedBitfieldInZero##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_SBFM, dest, src, (U)-lsb.value & (size - 1), (U)width.value - 1); } \
    void insertBitField##size##_riir(J *jit, GPRReg src, Imm lsb, Imm width, GPRReg dest) { A(bitfield, sf, Bitfield_BFM, dest, src, (U)-lsb.value & (size - 1), (U)width.value - 1); } \
    void clearBitField##size##_iir(J *jit, Imm lsb, Imm width, GPRReg dest) { insertBitField##size##_riir(jit, ARM64_zr, lsb, width, dest); } \
    void clearBitsWithMask##size##_rrr(J *jit, GPRReg src, GPRReg mask, GPRReg dest) { A(logicalShifted, sf, Logical_AND, true, dest, src, mask, LSL, 0); } \
    void orNot##size##_rrr(J *jit, GPRReg src, GPRReg mask, GPRReg dest) { A(logicalShifted, sf, Logical_ORR, true, dest, src, mask, LSL, 0); } \
    void xorNot##size##_rrr(J *jit, GPRReg src, GPRReg mask, GPRReg dest) { A(logicalShifted, sf, Logical_EOR, true, dest, src, mask, LSL, 0); } \
    void extractRegister##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm lsb, GPRReg dest) { A(extr, sf, dest, n, m, (U)lsb.value); }
BOTH_SIZES(BITFIELDS)
#define SHIFTED_LOGICAL(name, op, invert, size, sf) \
    void name##LeftShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(logicalShifted, sf, op, invert, dest, n, m, LSL, (U)amount.value); } \
    void name##RightShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(logicalShifted, sf, op, invert, dest, n, m, ASR, (U)amount.value); } \
    void name##UnsignedRightShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(logicalShifted, sf, op, invert, dest, n, m, LSR, (U)amount.value); }
#define SHIFTED_ADD(name, isSub, size, sf) \
    void name##LeftShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(addSubShifted, sf, isSub, false, dest, n, m, LSL, (U)amount.value); } \
    void name##RightShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(addSubShifted, sf, isSub, false, dest, n, m, ASR, (U)amount.value); } \
    void name##UnsignedRightShift##size##_rrir(J *jit, GPRReg n, GPRReg m, Imm amount, GPRReg dest) { A(addSubShifted, sf, isSub, false, dest, n, m, LSR, (U)amount.value); }
#define SHIFTED(size, sf) \
    SHIFTED_ADD(add, false, size, sf) \
    SHIFTED_ADD(sub, true, size, sf) \
    SHIFTED_LOGICAL(and, Logical_AND, false, size, sf) \
    SHIFTED_LOGICAL(or, Logical_ORR, false, size, sf) \
    SHIFTED_LOGICAL(xor, Logical_EOR, false, size, sf) \
    SHIFTED_LOGICAL(xorNot, Logical_EOR, true, size, sf) \
    SHIFTED_LOGICAL(clearBitsWithMask, Logical_AND, true, size, sf)
BOTH_SIZES(SHIFTED)

Label MacroAssembler_label(J *jit)
{
    Label result = ARM64Assembler_label(jit);
    MacroAssembler_invalidateAllTempRegisters(jit);
    return result;
}
Label MacroAssembler_watchpointLabel(J *jit)
{
    Label result = ARM64Assembler_labelForWatchpoint(jit);
    MacroAssembler_invalidateAllTempRegisters(jit);
    return result;
}
Label MacroAssembler_align(J *jit, uint32_t alignment)
{
    A(align, alignment);
    return MacroAssembler_label(jit);
}
void Jump_linkTo(J *jit, Jump from, Label to) { ARM64Assembler_linkJump(jit, from, to); }
void Jump_link(J *jit, Jump from)
{
    MacroAssembler_invalidateAllTempRegisters(jit);
    ARM64Assembler_linkJump(jit, from, ARM64Assembler_label(jit));
}

static void padBeforePatch(J *jit) { MacroAssembler_label(jit); }

static Jump makeBranch(J *jit, ARM64Condition cond)
{
    if (jit->makeJumpPatchable)
        padBeforePatch(jit);
    A(b_cond, cond, 0);
    AssemblerLabel label = ARM64Assembler_labelIgnoringWatchpoints(jit);
    ARM64Assembler_nop(jit);
    return (Jump){ .label = label, .type = jit->makeJumpPatchable ? JumpConditionFixedSize : JumpCondition, .condition = (uint8_t)cond };
}
static Jump makeBranchAfterSubtract(J *jit, ResultCondition cond) { return makeBranch(jit, cond == Carry ? ConditionCC : result(cond)); }

static Jump makeCompareAndBranch(J *jit, bool sf, bool isNonZero, GPRReg reg)
{
    if (jit->makeJumpPatchable)
        padBeforePatch(jit);
    A(cb, sf, isNonZero, reg, 0);
    AssemblerLabel label = ARM64Assembler_labelIgnoringWatchpoints(jit);
    ARM64Assembler_nop(jit);
    return (Jump){ .label = label, .type = jit->makeJumpPatchable ? JumpCompareAndBranchFixedSize : JumpCompareAndBranch, .condition = isNonZero ? ConditionNE : ConditionEQ,
        .compareRegister = reg, .bitNumber = sf ? 64 : 32 };
}

static Jump makeTestBitAndBranch(J *jit, GPRReg reg, U bit, bool isNonZero)
{
    if (jit->makeJumpPatchable)
        padBeforePatch(jit);
    bit &= 63;
    A(tb, isNonZero, reg, bit, 0);
    AssemblerLabel label = ARM64Assembler_labelIgnoringWatchpoints(jit);
    ARM64Assembler_nop(jit);
    return (Jump){ .label = label, .type = jit->makeJumpPatchable ? JumpTestBitFixedSize : JumpTestBit, .condition = isNonZero ? ConditionNE : ConditionEQ, .compareRegister = reg, .bitNumber = (uint8_t)bit };
}

Jump MacroAssembler_jump(J *jit)
{
    AssemblerLabel label = ARM64Assembler_label(jit);
    A(b, 0);
    return (Jump){ .label = label, .type = jit->makeJumpPatchable ? JumpNoConditionFixedSize : JumpNoCondition };
}
Jump MacroAssembler_patchableJump(J *jit)
{
    jit->makeJumpPatchable = true;
    Jump jump = MacroAssembler_jump(jit);
    jit->makeJumpPatchable = false;
    return jump;
}

void farJump_r(J *jit, GPRReg target) { A(br, target); }
void farJump_i(J *jit, const void *target)
{
    GPRReg temp = dataTemp(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)target), temp);
    A(br, temp);
}
void farJump_m(J *jit, Address a)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    A(br, temp);
}
void farJump_x(J *jit, BaseIndex a)
{
    GPRReg temp = dataTemp(jit);
    load64_xr(jit, a, temp);
    A(br, temp);
}
void farJump_a(J *jit, AbsoluteAddress a)
{
    GPRReg temp = dataTemp(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)a.ptr), temp);
    load64_mr(jit, (Address){ temp, 0 }, temp);
    A(br, temp);
}

Call MacroAssembler_nearCall(J *jit)
{
    MacroAssembler_invalidateAllTempRegisters(jit);
    A(bl, 0);
    return ARM64Assembler_labelIgnoringWatchpoints(jit);
}
Call MacroAssembler_threadSafePatchableNearCall(J *jit)
{
    padBeforePatch(jit);
    return MacroAssembler_nearCall(jit);
}
Call MacroAssembler_nearTailCall(J *jit)
{
    AssemblerLabel label = ARM64Assembler_label(jit);
    A(b, 0);
    return (Call){ label.offset | ARM64_isTailCall };
}
Call MacroAssembler_threadSafePatchableNearTailCall(J *jit) { return MacroAssembler_nearTailCall(jit); }
Call call_r(J *jit, GPRReg target)
{
    MacroAssembler_invalidateAllTempRegisters(jit);
    A(blr, target);
    return ARM64Assembler_labelIgnoringWatchpoints(jit);
}
void call_m(J *jit, Address a)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    call_r(jit, temp);
}
void MacroAssembler_callOperation(J *jit, const void *operation)
{
    GPRReg temp = dataTemp(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)operation), temp);
    call_r(jit, temp);
}

void ret(J *jit) { ARM64Assembler_ret(jit); }
void breakpoint(J *jit) { A(brk, 0xc471); }
void abortWithReason(J *jit, uint32_t reason)
{
    invalidate(jit, DataTemp);
    move32_ir(jit, TrustedImm(reason), dataTempRegister);
    breakpoint(jit);
}
void nop(J *jit) { ARM64Assembler_nop(jit); }
void emitNops(J *jit, uint32_t size)
{
    assert(!(size & 3));
    for (U i = 0; i < size / 4; i++)
        ARM64Assembler_nop(jit);
}
void memoryFence(J *jit) { A(dmb, Barrier_ISH); }
void storeFence(J *jit) { A(dmb, Barrier_ISHST); }
void loadFence(J *jit) { A(dmb, Barrier_ISH); }

DataLabelPtr MacroAssembler_moveWithPatch(J *jit, uint64_t initial, GPRReg dest)
{
    assert(!(initial >> 48));
    DataLabelPtr label = ARM64Assembler_label(jit);
    for (U i = 0; i < NUMBER_OF_ADDRESS_ENCODING_INSTRUCTIONS; i++)
        A(moveWide, true, i ? MoveWide_K : MoveWide_Z, dest, (uint16_t)(initial >> (16 * i)), 16 * i);
    return label;
}
DataLabelPtr storePtrWithPatch_im(J *jit, uint64_t initial, Address a)
{
    DataLabelPtr label = MacroAssembler_moveWithPatch(jit, initial, dataTemp(jit));
    store64_rm(jit, dT, a);
    return label;
}
void MacroAssembler_repatchNearCall(void *call, const void *target)
{
    if ((uintptr_t)call & ARM64_isTailCall)
        ARM64Assembler_relinkJump((uint8_t *)call - ARM64_isTailCall, target);
    else
        ARM64Assembler_relinkCall(call, target);
}
void MacroAssembler_repatchPointer(void *label, uint64_t value) { ARM64Assembler_repatchPointer(label, value); }
void MacroAssembler_replaceWithJump(void *label, const void *target) { ARM64Assembler_replaceWithJump(label, target); }
void MacroAssembler_replaceWithCall(void *label, const void *target) { ARM64Assembler_replaceWithCall(label, target); }
uint32_t MacroAssembler_callReplacementSize(void) { return 4; }
void MacroAssembler_repatchJump(void *jump, const void *target) { ARM64Assembler_relinkJump(jump, target); }
void MacroAssembler_replaceWithNops(void *label, uint32_t size) { ARM64Assembler_replaceWithNops(label, size); }
uint32_t MacroAssembler_patchableJumpSize(void) { return ARM64Assembler_patchableJumpSize; }
uint32_t MacroAssembler_maxJumpReplacementSize(void) { return ARM64Assembler_maxJumpReplacementSize; }

static void compareRegisters(J *jit, bool sf, GPRReg left, GPRReg right) { A(addSub, sf, true, true, ARM64_zr, left, right); }
static void compareImmediate(J *jit, bool sf, GPRReg left, int64_t right)
{
    ShiftedImm imm;
    if (tryExtractShiftedImm(right, &imm))
        A(addSubImmediate, sf, !imm.inverted, true, ARM64_zr, left, imm.u12, imm.shift);
    else
        compareRegisters(jit, sf, left, moveToCachedReg(jit, sf, right, DataTemp));
}
static void testRegisters(J *jit, bool sf, GPRReg left, GPRReg right) { A(logicalShifted, sf, Logical_ANDS, false, ARM64_zr, left, right, LSL, 0); }
static void testImmediate(J *jit, bool sf, GPRReg reg, int64_t mask)
{
    U encoded;
    if (mask == -1)
        testRegisters(jit, sf, reg, reg);
    else if (ARM64_logicalImmediate((uint64_t)mask, sf ? 64 : 32, &encoded))
        A(logicalImmediate, sf, Logical_ANDS, ARM64_zr, reg, encoded);
    else {
        GPRReg temp = dataTemp(jit);
        moveInternal(jit, sf, mask, temp);
        testRegisters(jit, sf, reg, temp);
    }
}
static bool isZeroOrNonZero(ResultCondition cond) { return cond == Zero || cond == NonZero; }

static Jump branchTestRegisters(J *jit, bool sf, ResultCondition cond, GPRReg reg, GPRReg mask)
{
    if (reg == mask && isZeroOrNonZero(cond))
        return makeCompareAndBranch(jit, sf, cond == NonZero, reg);
    testRegisters(jit, sf, reg, mask);
    return makeBranch(jit, result(cond));
}
static Jump branchTestImmediate(J *jit, bool sf, ResultCondition cond, GPRReg reg, int64_t mask)
{
    uint64_t bits = sf ? (uint64_t)mask : (uint32_t)mask;
    if (isZeroOrNonZero(cond)) {
        if (mask == -1)
            return makeCompareAndBranch(jit, sf, cond == NonZero, reg);
        if (bits && !(bits & (bits - 1)))
            return makeTestBitAndBranch(jit, reg, (U)__builtin_ctzll(bits), cond == NonZero);
    }
    testImmediate(jit, sf, reg, mask);
    return makeBranch(jit, result(cond));
}

static bool attemptToFoldToBitTest(J *jit, bool sf, RelationalCondition cond, GPRReg left, int64_t immediate, Jump *out)
{
    int64_t signbit = sf ? INT64_MIN : INT32_MIN, before = sf ? INT64_MAX : INT32_MAX;
    ResultCondition test;
    int64_t wanted;
    switch (cond) {
    case LessThan: wanted = 0, test = NonZero; break;
    case LessThanOrEqual: wanted = -1, test = NonZero; break;
    case GreaterThan: wanted = -1, test = Zero; break;
    case GreaterThanOrEqual: wanted = 0, test = Zero; break;
    case Below: wanted = signbit, test = Zero; break;
    case BelowOrEqual: wanted = before, test = Zero; break;
    case Above: wanted = before, test = NonZero; break;
    case AboveOrEqual: wanted = signbit, test = NonZero; break;
    case Equal:
    case NotEqual: return false;
    }
    if (immediate != wanted)
        return false;
    *out = branchTestImmediate(jit, sf, test, left, signbit);
    return true;
}
static Jump branchImmediate(J *jit, bool sf, RelationalCondition cond, GPRReg left, Imm right)
{
    int64_t immediate = sized(sf, right);
    Jump jump;
    ResultCondition test;
    if (left != ARM64_sp) {
        if (attemptToFoldToBitTest(jit, sf, cond, left, immediate, &jump))
            return jump;
        if (!immediate && commuteCompareToZeroIntoTest(cond, &test))
            return branchTestRegisters(jit, sf, test, left, left);
    }
    compareImmediate(jit, sf, left, immediate);
    return makeBranch(jit, relational(cond));
}

Jump branch32_crr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right)
{
    compareRegisters(jit, false, left, right);
    return makeBranch(jit, relational(cond));
}
Jump branch64_crr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right)
{
    if (right == ARM64_sp) {
        if (cond == Equal && left != ARM64_sp) {
            right = left;
            left = ARM64_sp;
        } else {
            right = dataTemp(jit);
            move_rr(jit, ARM64_sp, right);
        }
    }
    compareRegisters(jit, true, left, right);
    return makeBranch(jit, relational(cond));
}
Jump branch64LeftShift_crri(J *jit, RelationalCondition cond, GPRReg left, GPRReg right, Imm amount)
{
    A(addSubShifted, true, true, true, ARM64_zr, left, right, LSL, (U)amount.value);
    return makeBranch(jit, relational(cond));
}
Jump branch32_cri(J *jit, RelationalCondition cond, GPRReg left, Imm right) { return branchImmediate(jit, false, cond, left, right); }
Jump branch64_cri(J *jit, RelationalCondition cond, GPRReg left, Imm right) { return branchImmediate(jit, true, cond, left, right); }
#define LOADED(load, a) ({ GPRReg loaded_ = memoryTemp(jit); load(jit, a, loaded_); loaded_; })
Jump branch32_crm(J *jit, RelationalCondition cond, GPRReg left, Address right) { return branch32_crr(jit, cond, left, LOADED(load32_mr, right)); }
Jump branch32_cmr(J *jit, RelationalCondition cond, Address left, GPRReg right) { return branch32_crr(jit, cond, LOADED(load32_mr, left), right); }
Jump branch32_cmi(J *jit, RelationalCondition cond, Address left, Imm right) { return branch32_cri(jit, cond, LOADED(load32_mr, left), right); }
Jump branch32_cxi(J *jit, RelationalCondition cond, BaseIndex left, Imm right) { return branch32_cri(jit, cond, LOADED(load32_xr, left), right); }
Jump branch32_cai(J *jit, RelationalCondition cond, AbsoluteAddress left, Imm right) { return branch32_cri(jit, cond, LOADED(load32_ar, left), right); }
Jump branch32_car(J *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right)
{
    GPRReg temp = dataTemp(jit);
    load32_ar(jit, left, temp);
    return branch32_crr(jit, cond, temp, right);
}
Jump branch64_crm(J *jit, RelationalCondition cond, GPRReg left, Address right) { return branch64_crr(jit, cond, left, LOADED(load64_mr, right)); }
Jump branch64_cmr(J *jit, RelationalCondition cond, Address left, GPRReg right) { return branch64_crr(jit, cond, LOADED(load64_mr, left), right); }
Jump branch64_cxr(J *jit, RelationalCondition cond, BaseIndex left, GPRReg right) { return branch64_crr(jit, cond, LOADED(load64_xr, left), right); }
Jump branch64_car(J *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right) { return branch64_crr(jit, cond, LOADED(load64_ar, left), right); }
Jump branch64_cmi(J *jit, RelationalCondition cond, Address left, Imm right) { return branch64_cri(jit, cond, LOADED(load64_mr, left), right); }
Jump branch64_cmm(J *jit, RelationalCondition cond, Address left, Address right)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, left, temp);
    return branch64_crm(jit, cond, temp, right);
}

Jump branchTest32_crr(J *jit, ResultCondition cond, GPRReg reg, GPRReg mask) { return branchTestRegisters(jit, false, cond, reg, mask); }
Jump branchTest32_cri(J *jit, ResultCondition cond, GPRReg reg, Imm mask) { return branchTestImmediate(jit, false, cond, reg, (int32_t)mask.value); }
Jump branchTest32_cmi(J *jit, ResultCondition cond, Address a, Imm mask) { return branchTest32_cri(jit, cond, LOADED(load32_mr, a), mask); }
Jump branchTest32_cxi(J *jit, ResultCondition cond, BaseIndex a, Imm mask) { return branchTest32_cri(jit, cond, LOADED(load32_xr, a), mask); }
Jump branchTest32_cai(J *jit, ResultCondition cond, AbsoluteAddress a, Imm mask) { return branchTest32_cri(jit, cond, LOADED(load32_ar, a), mask); }
Jump branchTest64_crr(J *jit, ResultCondition cond, GPRReg reg, GPRReg mask) { return branchTestRegisters(jit, true, cond, reg, mask); }
Jump branchTest64_cri(J *jit, ResultCondition cond, GPRReg reg, Imm mask) { return branchTestImmediate(jit, true, cond, reg, mask.value); }
Jump branchTest64_cmi(J *jit, ResultCondition cond, Address a, Imm mask) { return branchTest64_cri(jit, cond, LOADED(load64_mr, a), mask); }
Jump branchTest64_cxi(J *jit, ResultCondition cond, BaseIndex a, Imm mask) { return branchTest64_cri(jit, cond, LOADED(load64_xr, a), mask); }
Jump branchTest64_cai(J *jit, ResultCondition cond, AbsoluteAddress a, Imm mask) { return branchTest64_cri(jit, cond, LOADED(load64_ar, a), mask); }
Jump branchTest64_cmr(J *jit, ResultCondition cond, Address a, GPRReg mask)
{
    GPRReg temp = dataTemp(jit);
    load64_mr(jit, a, temp);
    return branchTest64_crr(jit, cond, temp, mask);
}
static Jump branchTestBit(J *jit, GPRReg reg, U bit, ResultCondition cond)
{
    assert(isZeroOrNonZero(cond));
    return makeTestBitAndBranch(jit, reg, bit, cond == NonZero);
}
Jump branchTestBit32_cri(J *jit, ResultCondition cond, GPRReg value, Imm bit) { return branchTestBit(jit, value, (U)bit.value & 31, cond); }
Jump branchTestBit64_cri(J *jit, ResultCondition cond, GPRReg value, Imm bit) { return branchTestBit(jit, value, (U)bit.value & 63, cond); }

static bool isUnsigned(RelationalCondition cond)
{
    switch (cond) {
    case Equal:
    case NotEqual:
    case Above:
    case AboveOrEqual:
    case Below:
    case BelowOrEqual: return true;
    case GreaterThan:
    case GreaterThanOrEqual:
    case LessThan:
    case LessThanOrEqual: return false;
    }
    __builtin_unreachable();
}
static bool isUnsignedResult(ResultCondition cond)
{
    assert(cond != Overflow);
    return isZeroOrNonZero(cond);
}
static Imm maskOf(int64_t value, bool isUnsigned, U bits)
{
    if (bits == 8)
        return TrustedImm(isUnsigned ? (int64_t)(uint8_t)value : (int64_t)(int8_t)value);
    return TrustedImm(isUnsigned ? (int64_t)(uint16_t)value : (int64_t)(int16_t)value);
}
static Imm testMaskOf(ResultCondition cond, Imm mask, U bits) { return isZeroOrNonZero(cond) && (int32_t)mask.value == -1 ? TrustedImm(-1) : maskOf(mask.value, isUnsignedResult(cond), bits); }
#define ON_CONDITION(load, letter, isUnsigned, a) ((isUnsigned) ? LOADED(load##_##letter##r, a) : LOADED(load##SignedExtendTo32_##letter##r, a))
#define SMALL_BRANCH(size, type, letter) \
    Jump branch##size##_c##letter##i(J *jit, RelationalCondition cond, type left, Imm right) \
    { \
        return branch32_cri(jit, cond, ON_CONDITION(load##size, letter, isUnsigned(cond), left), maskOf(right.value, isUnsigned(cond), size)); \
    } \
    Jump branchTest##size##_c##letter##i(J *jit, ResultCondition cond, type a, Imm mask) \
    { \
        return branchTest32_cri(jit, cond, ON_CONDITION(load##size, letter, isUnsignedResult(cond), a), testMaskOf(cond, mask, size)); \
    }
SMALL_BRANCH(8, Address, m)
SMALL_BRANCH(8, BaseIndex, x)
SMALL_BRANCH(8, AbsoluteAddress, a)
SMALL_BRANCH(16, Address, m)
SMALL_BRANCH(16, BaseIndex, x)
SMALL_BRANCH(16, AbsoluteAddress, a)

Jump branchPtrWithPatch_cri(J *jit, RelationalCondition cond, GPRReg left, DataLabelPtr *label, uint64_t initial)
{
    *label = MacroAssembler_moveWithPatch(jit, initial, dataTemp(jit));
    return branch64_crr(jit, cond, left, dT);
}
Jump branchPtrWithPatch_cmi(J *jit, RelationalCondition cond, Address left, DataLabelPtr *label, uint64_t initial)
{
    *label = MacroAssembler_moveWithPatch(jit, initial, dataTemp(jit));
    return branch64_cmr(jit, cond, left, dT);
}

static void cset(J *jit, GPRReg dest, ARM64Condition cond) { A(conditionalSelect, false, false, true, dest, ARM64_zr, ARM64_zr, ARM64_invert(cond)); }
static void compareToImmediate(J *jit, bool sf, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest)
{
    int64_t immediate = sized(sf, right);
    ResultCondition test;
    ShiftedImm imm;
    if (left != ARM64_sp && !immediate && commuteCompareToZeroIntoTest(cond, &test)) {
        testRegisters(jit, sf, left, left);
        cset(jit, dest, result(test));
        return;
    }
    if (tryExtractShiftedImm(immediate, &imm))
        compareImmediate(jit, sf, left, immediate);
    else {
        GPRReg temp = dataTemp(jit);
        moveInternal(jit, sf, immediate, temp);
        compareRegisters(jit, sf, left, temp);
    }
    cset(jit, dest, relational(cond));
}
#define COMPARE(size, sf) \
    void compare##size##_crrr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg dest) \
    { \
        compareRegisters(jit, sf, left, right); \
        cset(jit, dest, relational(cond)); \
    } \
    void compare##size##_crir(J *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest) { compareToImmediate(jit, sf, cond, left, right, dest); } \
    void test##size##_crrr(J *jit, ResultCondition cond, GPRReg reg, GPRReg mask, GPRReg dest) \
    { \
        testRegisters(jit, sf, reg, mask); \
        cset(jit, dest, result(cond)); \
    } \
    void test##size##_crir(J *jit, ResultCondition cond, GPRReg reg, Imm mask, GPRReg dest) \
    { \
        testImmediate(jit, sf, reg, sized(sf, mask)); \
        cset(jit, dest, result(cond)); \
    } \
    void compareOnFlags##size##_rr(J *jit, GPRReg left, GPRReg right) { compareRegisters(jit, sf, left, right); } \
    void compareOnFlags##size##_ri(J *jit, GPRReg left, Imm right) { compareImmediate(jit, sf, left, sized(sf, right)); } \
    void compareConditionallyOnFlags##size##_rric(J *jit, GPRReg left, GPRReg right, Imm nzcv, RelationalCondition cond) \
    { \
        A(conditionalCompare, sf, true, false, left, right, (U)nzcv.value, relational(cond)); \
    } \
    void compareConditionallyOnFlags##size##_riic(J *jit, GPRReg left, Imm right, Imm nzcv, RelationalCondition cond) \
    { \
        int64_t value = sized(sf, right); \
        if (value >= -31 && value <= 31) { \
            A(conditionalCompare, sf, value >= 0, true, left, (U)(value < 0 ? -value : value), (U)nzcv.value, relational(cond)); \
            return; \
        } \
        compareConditionallyOnFlags##size##_rric(jit, left, moveToCachedReg(jit, sf, value, DataTemp), nzcv, cond); \
    }
BOTH_SIZES(COMPARE)
void compare32_cmrr(J *jit, RelationalCondition cond, Address left, GPRReg right, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, left, temp);
    compare32_crrr(jit, cond, temp, right, dest);
}
void compare8_cmir(J *jit, RelationalCondition cond, Address left, Imm right, GPRReg dest)
{
    GPRReg loaded = ON_CONDITION(load8, m, isUnsigned(cond), left), temp = dataTemp(jit);
    move32_ir(jit, maskOf(right.value, isUnsigned(cond), 8), temp);
    compare32_crrr(jit, cond, loaded, temp, dest);
}
void test32_cmir(J *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest) { test32_crir(jit, cond, LOADED(load32_mr, a), mask, dest); }
void test8_cmir(J *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest)
{
    test32_crir(jit, cond, ON_CONDITION(load8, m, isUnsignedResult(cond), a), testMaskOf(cond, mask, 8), dest);
}
Jump branchOnFlags_c(J *jit, RelationalCondition cond) { return makeBranch(jit, relational(cond)); }
void setOnFlags_cr(J *jit, RelationalCondition cond, GPRReg dest) { cset(jit, dest, relational(cond)); }
void setCarry_r(J *jit, GPRReg dest) { cset(jit, dest, ConditionCS); }
void addOneConditionally32_crr(J *jit, ResultCondition cond, GPRReg src, GPRReg dest) { A(conditionalSelect, false, false, true, dest, src, src, ARM64_invert(result(cond))); }

static void addSubAndSetFlags(J *jit, bool sf, bool isSub, GPRReg src, Imm imm, GPRReg dest)
{
    int64_t value = sized(sf, imm);
    ShiftedImm shifted;
    if (tryExtractShiftedImm(value, &shifted)) {
        A(addSubImmediate, sf, isSub != shifted.inverted, true, dest, src, shifted.u12, shifted.shift);
        return;
    }
    GPRReg temp = dataTemp(jit);
    move_ir(jit, TrustedImm(value), temp);
    A(addSub, sf, isSub, true, dest, src, temp);
}
#define BRANCH_ADD_SUB(size, sf) \
    Jump branchAdd##size##_crrr(J *jit, ResultCondition cond, GPRReg op1, GPRReg op2, GPRReg dest) \
    { \
        A(addSub, sf, false, true, dest, op1, op2); \
        return makeBranch(jit, result(cond)); \
    } \
    Jump branchAdd##size##_crir(J *jit, ResultCondition cond, GPRReg op1, Imm imm, GPRReg dest) \
    { \
        addSubAndSetFlags(jit, sf, false, op1, imm, dest); \
        return makeBranch(jit, result(cond)); \
    } \
    Jump branchAdd##size##_crr(J *jit, ResultCondition cond, GPRReg src, GPRReg dest) { return branchAdd##size##_crrr(jit, cond, dest, src, dest); } \
    Jump branchAdd##size##_cir(J *jit, ResultCondition cond, Imm imm, GPRReg dest) { return branchAdd##size##_crir(jit, cond, dest, imm, dest); } \
    Jump branchSub##size##_crrr(J *jit, ResultCondition cond, GPRReg op1, GPRReg op2, GPRReg dest) \
    { \
        A(addSub, sf, true, true, dest, op1, op2); \
        return makeBranchAfterSubtract(jit, cond); \
    } \
    Jump branchSub##size##_crir(J *jit, ResultCondition cond, GPRReg op1, Imm imm, GPRReg dest) \
    { \
        addSubAndSetFlags(jit, sf, true, op1, imm, dest); \
        return makeBranchAfterSubtract(jit, cond); \
    } \
    Jump branchSub##size##_crr(J *jit, ResultCondition cond, GPRReg src, GPRReg dest) { return branchSub##size##_crrr(jit, cond, dest, src, dest); } \
    Jump branchSub##size##_cir(J *jit, ResultCondition cond, Imm imm, GPRReg dest) { return branchSub##size##_crir(jit, cond, dest, imm, dest); } \
    Jump branchNeg##size##_cr(J *jit, ResultCondition cond, GPRReg dest) \
    { \
        A(addSub, sf, true, true, dest, ARM64_zr, dest); \
        return makeBranchAfterSubtract(jit, cond); \
    }
BOTH_SIZES(BRANCH_ADD_SUB)
Jump branchAdd32_cmr(J *jit, ResultCondition cond, Address src, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, src, temp);
    return branchAdd32_crrr(jit, cond, dest, temp, dest);
}
#define BRANCH_ADD_MEMORY(type, letter) \
    Jump branchAdd32_ci##letter(J *jit, ResultCondition cond, Imm imm, type a) \
    { \
        GPRReg temp = dataTemp(jit); \
        load32_##letter##r(jit, a, temp); \
        addSubByTemp(jit, false, false, true, (int32_t)imm.value, temp, temp, mT); \
        store32_r##letter(jit, temp, a); \
        return makeBranch(jit, result(cond)); \
    }
BRANCH_ADD_MEMORY(Address, m)
BRANCH_ADD_MEMORY(AbsoluteAddress, a)

Jump branchMul32_crrr(J *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (cond != Overflow) {
        mul32_rrr(jit, src1, src2, dest);
        return branchTest32_cri(jit, cond, dest, TrustedImm(-1));
    }
    multiplySignExtend32_rrr(jit, src1, src2, dest);
    A(addSubExtended, true, true, true, ARM64_zr, dest, dest, SXTW, 0);
    zeroExtend32ToWord_rr(jit, dest, dest);
    return makeBranch(jit, ConditionNE);
}
Jump branchMul32_crr(J *jit, ResultCondition cond, GPRReg src, GPRReg dest) { return branchMul32_crrr(jit, cond, dest, src, dest); }
Jump branchMul32_crir(J *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, imm, temp);
    return branchMul32_crrr(jit, cond, temp, src, dest);
}
Jump branchMul64_crrrr(J *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg scratch1, GPRReg dest)
{
    if (cond != Overflow) {
        mul64_rrr(jit, src1, src2, dest);
        return branchTest64_cri(jit, cond, dest, TrustedImm(-1));
    }
    mulHigh64_rrr(jit, src1, src2, scratch1);
    mul64_rrr(jit, src1, src2, dest);
    A(addSubShifted, true, true, true, ARM64_zr, scratch1, dest, ASR, 63);
    return makeBranch(jit, ConditionNE);
}
Jump branchMul64_crrr(J *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest) { return branchMul64_crrrr(jit, cond, src1, src2, dataTemp(jit), dest); }
Jump branchMul64_crr(J *jit, ResultCondition cond, GPRReg src, GPRReg dest) { return branchMul64_crrr(jit, cond, dest, src, dest); }

static void csel(J *jit, ARM64Condition cond, GPRReg thenCase, GPRReg elseCase, GPRReg dest) { A(conditionalSelect, true, false, false, dest, thenCase, elseCase, cond); }
static ARM64Condition compareForSelect(J *jit, bool sf, RelationalCondition cond, GPRReg left, Imm right)
{
    int64_t immediate = sized(sf, right);
    ResultCondition test;
    if (left != ARM64_sp && !immediate && commuteCompareToZeroIntoTest(cond, &test)) {
        testRegisters(jit, sf, left, left);
        return result(test);
    }
    compareImmediate(jit, sf, left, immediate);
    return relational(cond);
}
#define SELECT(size, sf) \
    void moveConditionally##size##_crrrr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg src, GPRReg dest) \
    { \
        compareRegisters(jit, sf, left, right); \
        csel(jit, relational(cond), src, dest, dest); \
    } \
    void moveConditionally##size##_crrrrr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        compareRegisters(jit, sf, left, right); \
        csel(jit, relational(cond), thenCase, elseCase, dest); \
    } \
    void moveConditionally##size##_crirrr(J *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        ARM64Condition flag = compareForSelect(jit, sf, cond, left, right); \
        csel(jit, flag, thenCase, elseCase, dest); \
    } \
    void moveConditionallyTest##size##_crrrr(J *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg src, GPRReg dest) \
    { \
        testRegisters(jit, sf, value, mask); \
        csel(jit, result(cond), src, dest, dest); \
    } \
    void moveConditionallyTest##size##_crirr(J *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg src, GPRReg dest) \
    { \
        testImmediate(jit, sf, value, sized(sf, mask)); \
        csel(jit, result(cond), src, dest, dest); \
    } \
    void moveConditionallyTest##size##_crrrrr(J *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        testRegisters(jit, sf, value, mask); \
        csel(jit, result(cond), thenCase, elseCase, dest); \
    } \
    void moveConditionallyTest##size##_crirrr(J *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        testImmediate(jit, sf, value, sized(sf, mask)); \
        csel(jit, result(cond), thenCase, elseCase, dest); \
    } \
    void moveDoubleConditionally##size##_crrfff(J *jit, RelationalCondition cond, GPRReg left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        compareRegisters(jit, sf, left, right); \
        A(fcsel, FP_D, d(dest), d(thenCase), d(elseCase), relational(cond)); \
    } \
    void moveDoubleConditionally##size##_crifff(J *jit, RelationalCondition cond, GPRReg left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        ARM64Condition flag = compareForSelect(jit, sf, cond, left, right); \
        A(fcsel, FP_D, d(dest), d(thenCase), d(elseCase), flag); \
    } \
    void moveDoubleConditionallyTest##size##_crrfff(J *jit, ResultCondition cond, GPRReg value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        testRegisters(jit, sf, value, mask); \
        A(fcsel, FP_D, d(dest), d(thenCase), d(elseCase), result(cond)); \
    } \
    void moveDoubleConditionallyTest##size##_crifff(J *jit, ResultCondition cond, GPRReg value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        testImmediate(jit, sf, value, sized(sf, mask)); \
        A(fcsel, FP_D, d(dest), d(thenCase), d(elseCase), result(cond)); \
    }
BOTH_SIZES(SELECT)
void moveConditionally32_criirr(J *jit, RelationalCondition cond, GPRReg left, Imm right, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    ARM64Condition flag = compareForSelect(jit, false, cond, left, right);
    csel(jit, flag, moveToCachedReg(jit, false, thenCase.value, DataTemp), elseCase, dest);
}
void moveConditionallyTest32_crrirr(J *jit, ResultCondition cond, GPRReg value, GPRReg mask, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    testRegisters(jit, false, value, mask);
    csel(jit, result(cond), moveToCachedReg(jit, false, thenCase.value, DataTemp), elseCase, dest);
}
void moveConditionallyTest32_criirr(J *jit, ResultCondition cond, GPRReg value, Imm mask, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    testImmediate(jit, false, value, (int32_t)mask.value);
    csel(jit, result(cond), moveToCachedReg(jit, false, thenCase.value, DataTemp), elseCase, dest);
}

void moveDouble_ff(J *jit, FPRReg src, FPRReg dest)
{
    if (src != dest)
        A(floatingPoint1, FP_D, 0, d(dest), d(src));
}
void moveVector_ff(J *jit, FPRReg src, FPRReg dest)
{
    if (src != dest)
        A(vectorLogical, Vector_ORR | Vector_16B, d(dest), d(src), d(src));
}
void swapDouble_ff(J *jit, FPRReg a, FPRReg b)
{
    if (a == b)
        return;
    moveDouble_ff(jit, a, fpTempRegister);
    moveDouble_ff(jit, b, a);
    moveDouble_ff(jit, fpTempRegister, b);
}
enum { Cmode_8BitOr64 = 14, Cmode_FP = 15, Cmode_MSL = 12, Cmode_16Bit = 8 };
void moveZeroToDouble_f(J *jit, FPRReg dest) { A(vectorImmediate, true, false, Cmode_8BitOr64, d(dest), 0); }
void moveZeroToFloat_f(J *jit, FPRReg dest) { moveZeroToDouble_f(jit, dest); }
void move64ToDouble_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, true, FP_D, FP_FMOV_toFPR, d(dest), src); }
void moveDoubleTo64_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, true, FP_D, FP_FMOV_toGPR, dest, d(src)); }
void move32ToFloat_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, false, FP_S, FP_FMOV_toFPR, d(dest), src); }
void moveFloatTo32_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, false, FP_S, FP_FMOV_toGPR, dest, d(src)); }

/// ShiftedImmediate32 and ShiftedImmediateMSL32: one byte at a multiple of eight bits, with zeros or, for MSL, ones behind it.
static bool tryMoveShifted32(J *jit, uint32_t value, U dest)
{
    for (U inverted = 0; inverted < 2; inverted++) {
        uint32_t v = inverted ? ~value : value;
        for (U shift = 0; shift < 32; shift += 8) {
            if (!(v & ~(0xffu << shift))) {
                A(vectorImmediate, false, inverted, shift / 8 * 2, dest, v >> shift);
                return true;
            }
        }
    }
    for (U inverted = 0; inverted < 2; inverted++) {
        uint32_t v = inverted ? ~value : value;
        for (U shift = 8; shift <= 16; shift += 8) {
            uint32_t ones = (1u << shift) - 1;
            if ((v & ones) == ones && !(v >> shift & ~0xffu)) {
                A(vectorImmediate, false, inverted, Cmode_MSL + (shift == 16), dest, v >> shift);
                return true;
            }
        }
    }
    return false;
}
static bool tryMoveShifted16(J *jit, uint16_t value, U dest)
{
    U imm8;
    if (MacroAssembler_supportsFloat16() && ARM64_canEncodeFPImm(value, 16, &imm8)) {
        ARM64Assembler_insn(jit, 0x0f00fc00 | imm8 >> 5 << 16 | (imm8 & 31) << 5 | dest);
        return true;
    }
    for (U inverted = 0; inverted < 2; inverted++) {
        uint16_t v = inverted ? (uint16_t)~value : value;
        for (U shift = 0; shift < 16; shift += 8) {
            if (!(v & ~(0xffu << shift) & 0xffff)) {
                A(vectorImmediate, false, inverted, Cmode_16Bit + shift / 8 * 2, dest, (U)v >> shift);
                return true;
            }
        }
    }
    return false;
}
static bool tryMoveByteMask(J *jit, uint64_t value, U dest)
{
    U imm8 = 0;
    for (U i = 0; i < 8; i++) {
        uint8_t byte = (uint8_t)(value >> (8 * i));
        if (byte && byte != 0xff)
            return false;
        imm8 |= (U)(byte & 1) << i;
    }
    A(vectorImmediate, false, true, Cmode_8BitOr64, dest, imm8);
    return true;
}
void move64ToDouble_if(J *jit, Imm imm, FPRReg dest)
{
    uint64_t value = (uint64_t)imm.value;
    uint32_t low32 = (uint32_t)value;
    U imm8;
    if (!value) {
        moveZeroToDouble_f(jit, dest);
        return;
    }
    if (ARM64_canEncodeFPImm(value, 64, &imm8)) {
        A(fmovImmediate, FP_D, d(dest), imm8);
        return;
    }
    if (tryMoveByteMask(jit, value, d(dest)))
        return;
    if (low32 == value >> 32) {
        if (ARM64_canEncodeFPImm(low32, 32, &imm8)) {
            A(vectorImmediate, false, false, Cmode_FP, d(dest), imm8);
            return;
        }
        if (tryMoveShifted32(jit, low32, d(dest)))
            return;
        if ((uint16_t)low32 == low32 >> 16) {
            if (tryMoveShifted16(jit, (uint16_t)low32, d(dest)))
                return;
            if ((uint8_t)low32 == (uint8_t)(low32 >> 8)) {
                A(vectorImmediate, false, false, Cmode_8BitOr64, d(dest), low32 & 0xff);
                return;
            }
        }
    }
    GPRReg temp = dataTemp(jit);
    move_ir(jit, imm, temp);
    move64ToDouble_rf(jit, temp, dest);
}
void move32ToFloat_if(J *jit, Imm imm, FPRReg dest)
{
    uint32_t value = (uint32_t)imm.value;
    U imm8;
    if (!value) {
        moveZeroToFloat_f(jit, dest);
        return;
    }
    if (ARM64_canEncodeFPImm(value, 32, &imm8)) {
        A(fmovImmediate, FP_S, d(dest), imm8);
        return;
    }
    if (tryMoveShifted32(jit, value, d(dest)) || tryMoveByteMask(jit, value, d(dest)))
        return;
    if ((uint16_t)value == value >> 16) {
        if (tryMoveShifted16(jit, (uint16_t)value, d(dest)))
            return;
        if ((uint8_t)value == (uint8_t)(value >> 8)) {
            A(vectorImmediate, false, false, Cmode_8BitOr64, d(dest), value & 0xff);
            return;
        }
    }
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, imm, temp);
    move32ToFloat_rf(jit, temp, dest);
}

#define FP_BINARY(name, type, op) \
    void name##_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, type, op, d(dest), d(op1), d(op2)); } \
    void name##_ff(J *jit, FPRReg src, FPRReg dest) { name##_fff(jit, dest, src, dest); }
#define FP_MEMORY(name, load) \
    void name##_mf(J *jit, Address src, FPRReg dest) \
    { \
        load(jit, src, fpTempRegister); \
        name##_ff(jit, fpTempRegister, dest); \
    }
#define FP_UNARY(name, type, op) void name##_ff(J *jit, FPRReg src, FPRReg dest) { A(floatingPoint1, type, op, d(dest), d(src)); }
void add64_fff(J *jit, FPRReg left, FPRReg right, FPRReg dest) { A(vectorLogical, 0x5ee08400, d(dest), d(left), d(right)); }
void sub64_fff(J *jit, FPRReg left, FPRReg right, FPRReg dest) { A(vectorLogical, 0x7ee08400, d(dest), d(left), d(right)); }
#define FP_LOGICAL(name, op) \
    void name##_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(vectorLogical, op, d(dest), d(op1), d(op2)); } \
    void name##_ff(J *jit, FPRReg src, FPRReg dest) { name##_fff(jit, dest, src, dest); }
#define FP_COMPARE(name, type) \
    Jump branch##name##_cff(J *jit, DoubleCondition cond, FPRReg left, FPRReg right) \
    { \
        A(fcmp, type, false, d(left), d(right)); \
        return jumpAfterFloatingPointCompare(jit, cond); \
    } \
    Jump branch##name##WithZero_cf(J *jit, DoubleCondition cond, FPRReg left) \
    { \
        A(fcmp, type, true, d(left), 0); \
        return jumpAfterFloatingPointCompare(jit, cond); \
    } \
    void compare##name##_cffr(J *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest) { floatingPointCompare(jit, type, cond, false, d(left), d(right), dest); } \
    void compare##name##WithZero_cfr(J *jit, DoubleCondition cond, FPRReg left, GPRReg dest) { floatingPointCompare(jit, type, cond, true, d(left), 0, dest); } \
    void moveConditionally##name##_cffrr(J *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg src, GPRReg dest) \
    { \
        A(fcmp, type, false, d(left), d(right)); \
        moveConditionallyAfterFloatingPointCompare(jit, cond, src, dest); \
    } \
    void moveConditionally##name##_cffrrr(J *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        A(fcmp, type, false, d(left), d(right)); \
        selectAfterFloatingPointCompare(jit, cond, thenCase, elseCase, dest); \
    } \
    void moveConditionally##name##WithZero_cfrr(J *jit, DoubleCondition cond, FPRReg left, GPRReg src, GPRReg dest) \
    { \
        A(fcmp, type, true, d(left), 0); \
        moveConditionallyAfterFloatingPointCompare(jit, cond, src, dest); \
    } \
    void moveConditionally##name##WithZero_cfrrr(J *jit, DoubleCondition cond, FPRReg left, GPRReg thenCase, GPRReg elseCase, GPRReg dest) \
    { \
        A(fcmp, type, true, d(left), 0); \
        selectAfterFloatingPointCompare(jit, cond, thenCase, elseCase, dest); \
    } \
    void moveDoubleConditionally##name##_cfffff(J *jit, DoubleCondition cond, FPRReg left, FPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        A(fcmp, type, false, d(left), d(right)); \
        selectDoubleAfterFloatingPointCompare(jit, cond, thenCase, elseCase, dest); \
    } \
    void moveDoubleConditionally##name##WithZero_cffff(J *jit, DoubleCondition cond, FPRReg left, FPRReg thenCase, FPRReg elseCase, FPRReg dest) \
    { \
        A(fcmp, type, true, d(left), 0); \
        selectDoubleAfterFloatingPointCompare(jit, cond, thenCase, elseCase, dest); \
    } \
    void compareOnFlags##name##_ff(J *jit, FPRReg left, FPRReg right) { A(fcmp, type, false, d(left), d(right)); } \
    void compareConditionallyOnFlags##name##_ffic(J *jit, FPRReg left, FPRReg right, Imm nzcv, RelationalCondition cond) \
    { \
        A(fccmp, type, d(left), d(right), (U)nzcv.value, relational(cond)); \
    }

static Jump jumpAfterFloatingPointCompare(J *jit, DoubleCondition cond)
{
    if (cond == DoubleNotEqualAndOrdered) {
        Jump unordered = makeBranch(jit, ConditionVS), notEqual = makeBranch(jit, ConditionNE);
        Jump_link(jit, unordered);
        return notEqual;
    }
    if (cond == DoubleEqualOrUnordered) {
        Jump unordered = makeBranch(jit, ConditionVS), notEqual = makeBranch(jit, ConditionNE);
        Jump_link(jit, unordered);
        Jump equalOrUnordered = MacroAssembler_jump(jit);
        Jump_link(jit, notEqual);
        return equalOrUnordered;
    }
    return makeBranch(jit, ofDouble(cond));
}
static void floatingPointCompare(J *jit, U type, DoubleCondition cond, bool withZero, U left, U right, GPRReg dest)
{
    bool isEqual = cond == DoubleEqualOrUnordered;
    if (isEqual || cond == DoubleNotEqualAndOrdered) {
        move32_ir(jit, TrustedImm(isEqual), dest);
        A(fcmp, type, withZero, left, right);
        Jump unordered = makeBranch(jit, ConditionVS);
        cset(jit, dest, isEqual ? ConditionEQ : ConditionNE);
        Jump_link(jit, unordered);
        return;
    }
    A(fcmp, type, withZero, left, right);
    cset(jit, dest, ofDouble(cond));
}
static void moveConditionallyAfterFloatingPointCompare(J *jit, DoubleCondition cond, GPRReg src, GPRReg dest)
{
    if (cond == DoubleNotEqualAndOrdered) {
        Jump unordered = makeBranch(jit, ConditionVS);
        csel(jit, ConditionNE, src, dest, dest);
        Jump_link(jit, unordered);
    } else if (cond == DoubleEqualOrUnordered) {
        csel(jit, ConditionVS, src, dest, dest);
        csel(jit, ConditionEQ, src, dest, dest);
    } else
        csel(jit, ofDouble(cond), src, dest, dest);
}
static void fcsel(J *jit, ARM64Condition cond, FPRReg thenCase, FPRReg elseCase, FPRReg dest) { A(fcsel, FP_D, d(dest), d(thenCase), d(elseCase), cond); }
#define SELECT_AFTER_COMPARE(name, Register, select, move) \
    static void name(J *jit, DoubleCondition cond, Register thenCase, Register elseCase, Register dest) \
    { \
        if (cond == DoubleNotEqualAndOrdered) { \
            if (dest == thenCase) { \
                select(jit, ConditionVS, elseCase, thenCase, thenCase); \
                select(jit, ConditionNE, thenCase, elseCase, dest); \
                return; \
            } \
            move(jit, elseCase, dest); \
            Jump unordered = makeBranch(jit, ConditionVS); \
            select(jit, ConditionNE, thenCase, elseCase, dest); \
            Jump_link(jit, unordered); \
        } else if (cond == DoubleEqualOrUnordered) { \
            if (dest == elseCase) { \
                select(jit, ConditionVS, thenCase, elseCase, elseCase); \
                select(jit, ConditionEQ, thenCase, elseCase, dest); \
                return; \
            } \
            move(jit, thenCase, dest); \
            Jump unordered = makeBranch(jit, ConditionVS); \
            select(jit, ConditionEQ, thenCase, elseCase, dest); \
            Jump_link(jit, unordered); \
        } else \
            select(jit, ofDouble(cond), thenCase, elseCase, dest); \
    }
SELECT_AFTER_COMPARE(selectAfterFloatingPointCompare, GPRReg, csel, move_rr)
SELECT_AFTER_COMPARE(selectDoubleAfterFloatingPointCompare, FPRReg, fcsel, moveDouble_ff)

#define FLOATING_POINT(name, type, load) \
    FP_BINARY(add##name, type, FP_FADD) \
    FP_BINARY(sub##name, type, FP_FSUB) \
    FP_BINARY(mul##name, type, FP_FMUL) \
    FP_BINARY(div##name, type, FP_FDIV) \
    FP_MEMORY(add##name, load) \
    FP_MEMORY(sub##name, load) \
    FP_MEMORY(mul##name, load) \
    FP_MEMORY(div##name, load) \
    void multiplyNeg##name##_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, type, FP_FNMUL, d(dest), d(op1), d(op2)); } \
    FP_LOGICAL(and##name, Vector_AND) \
    FP_LOGICAL(or##name, Vector_ORR) \
    FP_LOGICAL(xor##name, Vector_EOR) \
    FP_UNARY(abs##name, type, FP_FABS) \
    FP_UNARY(negate##name, type, FP_FNEG) \
    FP_UNARY(sqrt##name, type, FP_FSQRT) \
    FP_UNARY(ceil##name, type, FP_FRINTP) \
    FP_UNARY(floor##name, type, FP_FRINTM) \
    FP_UNARY(trunc##name, type, FP_FRINTZ) \
    FP_UNARY(roundTowardZero##name, type, FP_FRINTZ) \
    FP_UNARY(roundTowardNearestInt##name, type, FP_FRINTN) \
    FP_COMPARE(name, type) \
    void convertInt32To##name##_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, false, type, FP_SCVTF, d(dest), src); } \
    void convertInt64To##name##_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, true, type, FP_SCVTF, d(dest), src); } \
    void convertUInt32To##name##_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, false, type, FP_UCVTF, d(dest), src); } \
    void convertUInt64To##name##_rf(J *jit, GPRReg src, FPRReg dest) { A(floatingPointInteger, true, type, FP_UCVTF, d(dest), src); } \
    void truncate##name##ToInt32_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, false, type, FP_FCVTZS, dest, d(src)); } \
    void truncate##name##ToInt64_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, true, type, FP_FCVTZS, dest, d(src)); } \
    void truncate##name##ToUint32_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, false, type, FP_FCVTZU, dest, d(src)); } \
    void truncate##name##ToUint64_fr(J *jit, FPRReg src, GPRReg dest) { A(floatingPointInteger, true, type, FP_FCVTZU, dest, d(src)); } \
    void truncate##name##ToUint64_frff(J *jit, FPRReg src, GPRReg dest, FPRReg temp, FPRReg int64Min) \
    { \
        (void)temp; \
        (void)int64Min; \
        truncate##name##ToUint64_fr(jit, src, dest); \
    }
FLOATING_POINT(Double, FP_D, loadDouble_mf)
FLOATING_POINT(Float, FP_S, loadFloat_mf)
void doubleMax_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, FP_D, FP_FMAX, d(dest), d(op1), d(op2)); }
void doubleMin_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, FP_D, FP_FMIN, d(dest), d(op1), d(op2)); }
void floatMax_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, FP_S, FP_FMAX, d(dest), d(op1), d(op2)); }
void floatMin_fff(J *jit, FPRReg op1, FPRReg op2, FPRReg dest) { A(floatingPoint2, FP_S, FP_FMIN, d(dest), d(op1), d(op2)); }
void addDouble_af(J *jit, AbsoluteAddress a, FPRReg dest)
{
    loadDouble_af(jit, a, fpTempRegister);
    addDouble_ff(jit, fpTempRegister, dest);
}
void convertDoubleToFloat_ff(J *jit, FPRReg src, FPRReg dest) { A(floatingPoint1, FP_D, FP_FCVT_S, d(dest), d(src)); }
void convertFloatToDouble_ff(J *jit, FPRReg src, FPRReg dest) { A(floatingPoint1, FP_S, FP_FCVT_D, d(dest), d(src)); }
void convertDoubleToFloat16_ff(J *jit, FPRReg src, FPRReg dest) { A(floatingPoint1, FP_D, FP_FCVT_H, d(dest), d(src)); }
void convertFloat16ToDouble_ff(J *jit, FPRReg src, FPRReg dest) { A(floatingPoint1, FP_H, FP_FCVT_D, d(dest), d(src)); }
void convertInt32ToDouble_if(J *jit, Imm imm, FPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    move32_ir(jit, imm, temp);
    convertInt32ToDouble_rf(jit, temp, dest);
}
void convertInt32ToDouble_mf(J *jit, Address a, FPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_mr(jit, a, temp);
    convertInt32ToDouble_rf(jit, temp, dest);
}
void convertInt32ToDouble_af(J *jit, AbsoluteAddress a, FPRReg dest)
{
    GPRReg temp = dataTemp(jit);
    load32_ar(jit, a, temp);
    convertInt32ToDouble_rf(jit, temp, dest);
}
void convertDoubleToInt32UsingJavaScriptSemantics_fr(J *jit, FPRReg src, GPRReg dest)
{
    assert(CPUFeatures_supported() & CPU_ARM64_JSCVT);
    A(floatingPointInteger, false, FP_D, FP_FJCVTZS, dest, d(src));
}

Jump branchDoubleNonZero_ff(J *jit, FPRReg value, FPRReg temp)
{
    (void)temp;
    return branchDoubleWithZero_cf(jit, DoubleNotEqualAndOrdered, value);
}
Jump branchDoubleZeroOrNaN_ff(J *jit, FPRReg value, FPRReg temp)
{
    (void)temp;
    return branchDoubleWithZero_cf(jit, DoubleEqualOrUnordered, value);
}
Jump branchTruncateDoubleToInt32_fr(J *jit, FPRReg src, GPRReg dest, bool ifSuccessful)
{
    GPRReg temp = dataTemp(jit);
    truncateDoubleToInt64_fr(jit, src, temp);
    zeroExtend32ToWord_rr(jit, temp, dest);
    A(addSubExtended, true, true, true, ARM64_zr, temp, temp, SXTW, 0);
    return makeBranch(jit, ifSuccessful ? ConditionEQ : ConditionNE);
}
void branchConvertDoubleToInt32(J *jit, FPRReg src, GPRReg dest, JumpList *failureCases, FPRReg fpTemp, bool negZeroCheck)
{
    FPRReg temp = src == fpTempRegister ? fpTemp : fpTempRegister;
    assert(temp != src);
    U t = d(temp);
    A(floatingPointInteger, false, FP_D, FP_FCVTNS, dest, d(src));
    if (supportsRoundFloatToIntegerFloat())
        A(floatingPoint1, FP_D, FP_FRINT32Z, t, d(src));
    else
        A(floatingPointInteger, false, FP_D, FP_SCVTF, t, dest);
    JumpList_append(jit, failureCases, branchDouble_cff(jit, DoubleNotEqualOrUnordered, src, temp));
    if (negZeroCheck) {
        Jump valueIsNonZero = branchTest32_cri(jit, NonZero, dest, TrustedImm(-1));
        GPRReg scratch = memoryTemp(jit);
        moveDoubleTo64_fr(jit, src, scratch);
        JumpList_append(jit, failureCases, makeTestBitAndBranch(jit, scratch, 63, true));
        Jump_link(jit, valueIsNonZero);
    }
}

static GPRReg simpleAddress(J *jit, Address a)
{
    if (!a.offset)
        return a.base;
    GPRReg temp = memoryTemp(jit);
    signExtend32To64_ir(jit, TrustedImm(a.offset), temp);
    add64_rr(jit, a.base, temp);
    return temp;
}
static GPRReg simpleIndex(J *jit, BaseIndex a)
{
    GPRReg temp = memoryTemp(jit);
    if (a.extend == Extend_None) {
        lshift64_rir(jit, a.index, TrustedImm(a.scale), temp);
        add64_rr(jit, a.base, temp);
    } else
        A(addSubExtended, true, false, false, temp, a.base, a.index, indexExtendType(a), a.scale);
    add64_ir(jit, TrustedImm(a.offset), temp);
    return temp;
}
static void zeroExtendSized(J *jit, U log, GPRReg reg)
{
    if (log == 0)
        zeroExtend8To32_rr(jit, reg, reg);
    else if (log == 1)
        zeroExtend16To32_rr(jit, reg, reg);
}
static Jump branchSized(J *jit, U log, RelationalCondition cond, GPRReg left, GPRReg right) { return log == 3 ? branch64_crr(jit, cond, left, right) : branch32_crr(jit, cond, left, right); }
static void strongCAS(J *jit, U log, bool isRelaxed, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, GPRReg address, GPRReg dest)
{
    U load = isRelaxed ? Exclusive_LDXR : Exclusive_LDAXR, store = isRelaxed ? Exclusive_STXR : Exclusive_STLXR;
    GPRReg temp = dataTemp(jit);
    Label reloop = MacroAssembler_label(jit);
    A(loadStoreExclusive, load, log, 0, temp, address);
    Jump failure = branchSized(jit, log, NotEqual, expectedAndResult, temp);
    A(loadStoreExclusive, store, log, dest, newValue, address);
    Jump_linkTo(jit, branchTest32_cri(jit, NonZero, dest, TrustedImm(-1)), reloop);
    move32_ir(jit, TrustedImm(cond == Success), dest);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, failure);
    if (!isRelaxed) {
        A(loadStoreExclusive, store, log, dest, temp, address);
        Jump_linkTo(jit, branchTest32_cri(jit, NonZero, dest, TrustedImm(-1)), reloop);
    }
    move_rr(jit, temp, expectedAndResult);
    move32_ir(jit, TrustedImm(cond == Failure), dest);
    Jump_link(jit, done);
}
static JumpList branchWeakCAS(J *jit, U log, bool isRelaxed, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, GPRReg address)
{
    GPRReg temp = dataTemp(jit);
    JumpList success = { 0 }, failure = { 0 };
    A(loadStoreExclusive, isRelaxed ? Exclusive_LDXR : Exclusive_LDAXR, log, 0, temp, address);
    JumpList_append(jit, &failure, branchSized(jit, log, NotEqual, expectedAndClobbered, temp));
    A(loadStoreExclusive, isRelaxed ? Exclusive_STXR : Exclusive_STLXR, log, expectedAndClobbered, newValue, address);
    switch (cond) {
    case Success:
        JumpList_append(jit, &success, branchTest32_cri(jit, Zero, expectedAndClobbered, TrustedImm(-1)));
        JumpList_link(jit, &failure);
        return success;
    case Failure:
        JumpList_append(jit, &failure, branchTest32_cri(jit, NonZero, expectedAndClobbered, TrustedImm(-1)));
        return failure;
    }
    __builtin_unreachable();
}
static void needsLSE(void) { assert(CPUFeatures_supported() & CPU_ARM64_LSE); }

static GPRReg MacroAssemblerARM64_prepareCASAddress(J *jit, U log, Address a, GPRReg expected)
{
    if (a.base == expected) {
        GPRReg addr = simpleAddress(jit, a);
        if (addr == expected) {
            GPRReg temp = memoryTemp(jit);
            move_rr(jit, addr, temp);
            addr = temp;
        }
        zeroExtendSized(jit, log, expected);
        return addr;
    }
    zeroExtendSized(jit, log, expected);
    return simpleAddress(jit, a);
}
static GPRReg MacroAssemblerARM64_prepareCASIndex(J *jit, U log, BaseIndex a, GPRReg expected)
{
    if (a.base == expected || a.index == expected) {
        GPRReg addr = simpleIndex(jit, a);
        zeroExtendSized(jit, log, expected);
        return addr;
    }
    zeroExtendSized(jit, log, expected);
    return simpleIndex(jit, a);
}

#define ATOMIC_ADDRESS(size, log, type, letter, simple, prepareCAS) \
    void atomicStrongCAS##size##_crr##letter##r(J *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, type a, GPRReg dest) \
    { \
        GPRReg addr = prepareCAS(jit, log, a, expectedAndResult); \
        strongCAS(jit, log, false, cond, expectedAndResult, newValue, addr, dest); \
    } \
    void atomicRelaxedStrongCAS##size##_crr##letter##r(J *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, type a, GPRReg dest) \
    { \
        GPRReg addr = prepareCAS(jit, log, a, expectedAndResult); \
        strongCAS(jit, log, true, cond, expectedAndResult, newValue, addr, dest); \
    } \
    JumpList branchAtomicWeakCAS##size##_crr##letter(J *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, type a) \
    { \
        GPRReg addr = prepareCAS(jit, log, a, expectedAndClobbered); \
        return branchWeakCAS(jit, log, false, cond, expectedAndClobbered, newValue, addr); \
    } \
    JumpList branchAtomicRelaxedWeakCAS##size##_crr##letter(J *jit, StatusCondition cond, GPRReg expectedAndClobbered, GPRReg newValue, type a) \
    { \
        GPRReg addr = prepareCAS(jit, log, a, expectedAndClobbered); \
        return branchWeakCAS(jit, log, true, cond, expectedAndClobbered, newValue, addr); \
    } \
    void loadAcq##size##_##letter##r(J *jit, type a, GPRReg dest) { A(loadStoreExclusive, Exclusive_LDAR, log, 0, dest, simple(jit, a)); } \
    void storeRel##size##_r##letter(J *jit, GPRReg src, type a) { A(loadStoreExclusive, Exclusive_STLR, log, 0, src, simple(jit, a)); }
#define ATOMIC_XCHG(name, op, size, log) \
    void name##size##_rmr(J *jit, GPRReg src, Address a, GPRReg dest) \
    { \
        needsLSE(); \
        A(atomic, op, log, src, dest, simpleAddress(jit, a)); \
    }
#define ATOMIC(size, log) \
    ATOMIC_ADDRESS(size, log, Address, m, simpleAddress, MacroAssemblerARM64_prepareCASAddress) \
    ATOMIC_ADDRESS(size, log, BaseIndex, x, simpleIndex, MacroAssemblerARM64_prepareCASIndex) \
    void atomicStrongCAS##size##_rrm(J *jit, GPRReg expectedAndResult, GPRReg newValue, Address a) \
    { \
        needsLSE(); \
        A(cas, log, expectedAndResult, newValue, simpleAddress(jit, a)); \
    } \
    ATOMIC_XCHG(atomicXchgAdd, Atomic_ADD, size, log) \
    ATOMIC_XCHG(atomicXchgOr, Atomic_SET, size, log) \
    ATOMIC_XCHG(atomicXchgClear, Atomic_CLR, size, log) \
    ATOMIC_XCHG(atomicXchgXor, Atomic_EOR, size, log) \
    ATOMIC_XCHG(atomicXchg, Atomic_SWP, size, log) \
    void loadLink##size##_mr(J *jit, Address a, GPRReg dest) { A(loadStoreExclusive, Exclusive_LDXR, log, 0, dest, simpleAddress(jit, a)); } \
    void loadLinkAcq##size##_mr(J *jit, Address a, GPRReg dest) { A(loadStoreExclusive, Exclusive_LDAXR, log, 0, dest, simpleAddress(jit, a)); } \
    void storeCond##size##_rmr(J *jit, GPRReg src, Address a, GPRReg dest) { A(loadStoreExclusive, Exclusive_STXR, log, dest, src, simpleAddress(jit, a)); } \
    void storeCondRel##size##_rmr(J *jit, GPRReg src, Address a, GPRReg dest) { A(loadStoreExclusive, Exclusive_STLXR, log, dest, src, simpleAddress(jit, a)); }
ATOMIC(8, 0)
ATOMIC(16, 1)
ATOMIC(32, 2)
ATOMIC(64, 3)
#define LOAD_ACQ_SIGNED(from, to) \
    void loadAcq##from##SignedExtendTo##to##_mr(J *jit, Address a, GPRReg dest) \
    { \
        loadAcq##from##_mr(jit, a, dest); \
        signExtend##from##To##to##_rr(jit, dest, dest); \
    }
LOAD_ACQ_SIGNED(8, 32)
LOAD_ACQ_SIGNED(8, 64)
LOAD_ACQ_SIGNED(16, 32)
LOAD_ACQ_SIGNED(16, 64)
LOAD_ACQ_SIGNED(32, 64)

#define AND_SET_FLAGS(size, sf) \
    void add##size##AndSetFlags_irr(J *jit, Imm imm, GPRReg src, GPRReg dest) { addSubByTemp(jit, sf, false, true, sized(sf, imm), src, dest, dT); } \
    void add##size##AndSetFlags_ir(J *jit, Imm imm, GPRReg dest) { add##size##AndSetFlags_irr(jit, imm, dest, dest); } \
    void add##size##AndSetFlags_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { A(addSub, sf, false, true, dest, a, b); } \
    void sub##size##AndSetFlags_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { A(addSub, sf, true, true, dest, a, b); } \
    void test##size##_ri(J *jit, GPRReg reg, Imm mask) { testImmediate(jit, sf, reg, sized(sf, mask)); }
BOTH_SIZES(AND_SET_FLAGS)
void and32AndSetFlags_rrr(J *jit, GPRReg op1, GPRReg op2, GPRReg dest) { A(logicalShifted, false, Logical_ANDS, false, dest, op1, op2, LSL, 0); }
void and32AndSetFlags_rr(J *jit, GPRReg src, GPRReg dest) { and32AndSetFlags_rrr(jit, dest, src, dest); }
void and32AndSetFlags_irr(J *jit, Imm imm, GPRReg src, GPRReg dest) { logical(jit, false, Logical_ANDS, imm, src, dest); }
void and32AndSetFlags_ir(J *jit, Imm imm, GPRReg dest) { and32AndSetFlags_irr(jit, imm, dest, dest); }
void addCarry64_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { A(addSubCarry, true, false, dest, a, b); }
void subBorrow64_rrr(J *jit, GPRReg a, GPRReg b, GPRReg dest) { A(addSubCarry, true, true, dest, a, b); }
Jump branch_c(J *jit, ResultCondition cond) { return makeBranch(jit, result(cond)); }
Jump branchSub32_cr(J *jit, ResultCondition cond, GPRReg dest) { return branchNeg32_cr(jit, cond, dest); }

void transfer64_qq(J *jit, PostIndexAddress src, PostIndexAddress dest)
{
    GPRReg temp = dataTemp(jit);
    load64_qr(jit, src, temp);
    store64_rq(jit, temp, dest);
}
void transferPair64_qq(J *jit, PostIndexAddress src, PostIndexAddress dest)
{
    GPRReg temp1 = dataTemp(jit), temp2 = memoryTemp(jit);
    loadPair64_qrr(jit, src, temp1, temp2);
    storePair64_rrq(jit, temp1, temp2, dest);
}
void pushToSaveImmediateWithoutTouchingRegisters_i(J *jit, Imm imm)
{
    GPRReg reg = dataTemp(jit);
    pushPair_rr(jit, reg, reg);
    move32_ir(jit, imm, reg);
    store64_rm(jit, reg, (Address){ stackPointerRegister, 0 });
    load64_mr(jit, (Address){ stackPointerRegister, 8 }, reg);
}

#define PATCHABLE(call) \
    { \
        jit->makeJumpPatchable = true; \
        Jump jump = call; \
        jit->makeJumpPatchable = false; \
        return jump; \
    }
Jump patchableBranch32_cri(J *jit, RelationalCondition cond, GPRReg left, Imm right) PATCHABLE(branch32_cri(jit, cond, left, right))
Jump patchableBranch64_cri(J *jit, RelationalCondition cond, GPRReg left, Imm right) PATCHABLE(branch64_cri(jit, cond, left, right))
Jump patchableBranch64_crr(J *jit, RelationalCondition cond, GPRReg left, GPRReg right) PATCHABLE(branch64_crr(jit, cond, left, right))
Jump patchableBranch8_cmi(J *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch8_cmi(jit, cond, left, right))
Jump patchableBranch32_cmi(J *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch32_cmi(jit, cond, left, right))
Jump patchableBranch64_cmi(J *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch64_cmi(jit, cond, left, right))
Jump patchableBranchTest32_cri(J *jit, ResultCondition cond, GPRReg reg, Imm mask) PATCHABLE(branchTest32_cri(jit, cond, reg, mask))

LOAD_FP(loadFloat16, ldrH)
STORE_FP(storeFloat16, strH)
void moveZeroToFloat16_f(J *jit, FPRReg dest) { moveZeroToDouble_f(jit, dest); }
void move16ToFloat16_rf(J *jit, GPRReg src, FPRReg dest)
{
    assert(MacroAssembler_supportsFloat16());
    A(floatingPointInteger, false, FP_H, FP_FMOV_toFPR, d(dest), src);
}
void moveFloat16To16_fr(J *jit, FPRReg src, GPRReg dest)
{
    assert(MacroAssembler_supportsFloat16());
    A(floatingPointInteger, false, FP_H, FP_FMOV_toGPR, dest, d(src));
}
void load16SignedExtendTo64_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsoluteByRegister(jit, ARM64_ldrsh64, dest, a, true); }
void load8SignedExtendTo64_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsoluteByRegister(jit, ARM64_ldrsb64, dest, a, true); }
void load32SignedExtendTo64_ar(J *jit, AbsoluteAddress a, GPRReg dest) { accessAbsoluteByRegister(jit, ARM64_ldrsw, dest, a, true); }
#endif
