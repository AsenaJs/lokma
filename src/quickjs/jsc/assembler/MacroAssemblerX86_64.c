/// MacroAssembler for x64, after the behaviour of MacroAssemblerX86_64.h and AbstractMacroAssembler.h of JavaScriptCore (two-clause BSD).
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>
#include "X86Assembler.h"
#include "ExecutableAllocator.h"
#include "value.h"
#if defined(__x86_64__) || defined(_M_X64)

uint32_t CPUFeatures_mask = 0;

uint32_t CPUFeatures_supported(void)
{
    static uint32_t features;
    static bool asked;
    if (!__atomic_load_n(&asked, __ATOMIC_ACQUIRE)) {
        __builtin_cpu_init();
        uint32_t found = 0;
        found |= __builtin_cpu_supports("sse3") ? CPU_SSE3 : 0;
        found |= __builtin_cpu_supports("ssse3") ? CPU_SSSE3 : 0;
        found |= __builtin_cpu_supports("sse4.1") ? CPU_SSE4_1 : 0;
        found |= __builtin_cpu_supports("sse4.2") ? CPU_SSE4_2 : 0;
        found |= __builtin_cpu_supports("popcnt") ? CPU_POPCNT : 0;
        found |= __builtin_cpu_supports("avx") ? CPU_AVX : 0;
        found |= __builtin_cpu_supports("f16c") ? CPU_F16C : 0;
        found |= __builtin_cpu_supports("bmi") ? CPU_BMI1 : 0;
        found |= __builtin_cpu_supports("avx2") ? CPU_AVX2 : 0;
        found |= __builtin_cpu_supports("lzcnt") ? CPU_LZCNT : 0;
        found |= __builtin_cpu_supports("fma") ? CPU_FMA : 0;
        __atomic_store_n(&features, found, __ATOMIC_RELAXED);
        __atomic_store_n(&asked, true, __ATOMIC_RELEASE);
    }
    return __atomic_load_n(&features, __ATOMIC_RELAXED) & ~CPUFeatures_mask;
}

static bool supportsAVX(void) { return CPUFeatures_supported() & CPU_AVX; }

bool MacroAssembler_beginAllowScratch(MacroAssembler *jit)
{
    bool before = jit->allowScratch;
    jit->allowScratch = true;
    return before;
}

bool MacroAssembler_beginDisallowScratch(MacroAssembler *jit)
{
    bool before = jit->allowScratch;
    jit->allowScratch = false;
    return before;
}

void MacroAssembler_endScratchScope(MacroAssembler *jit, bool before) { jit->allowScratch = before; }
void MacroAssembler_invalidateAllTempRegisters(MacroAssembler *jit) { (void)jit; }

static uint32_t scratch(MacroAssembler *jit)
{
    assert(jit->allowScratch);
    return scratchRegister;
}

/// Blinding (MacroAssembler.h): a number that a script chose does not stand in the code as it is, so that nobody writes instructions with numbers. One of 64 is hidden, which is enough to make guessing
/// useless, and only those of 24 bits and more. arm64 has nothing like it: a number there is spread over instructions of one length. An Imm of ours is trusted and never asked for.
bool MacroAssembler_forcedBlinding;

/// AbstractMacroAssemblerBase::random(): a WeakRandom for each piece of code, with a seed of the system.
static uint32_t randomNumber(MacroAssembler *jit)
{
    if (!jit->randomIsInitialized) {
        uint32_t of;
        if (getentropy(&of, sizeof of) != 0)
            abort();
        jit->random[0] = jit->random[1] = of ? of : 1;
        jit->randomIsInitialized = true;
    }
    uint64_t x = jit->random[0], y = jit->random[1];
    jit->random[0] = y;
    x ^= x << 23;
    x ^= x >> 17;
    x ^= y ^ (y >> 26);
    jit->random[1] = x;
    return (uint32_t)(x + y);
}
static bool shouldConsiderBlinding(MacroAssembler *jit) { return !(randomNumber(jit) & 63); }

static bool shouldBlind32(MacroAssembler *jit, Imm imm)
{
    uint32_t value = (uint32_t)imm.value;
    if (imm.isTrusted)
        return false;
    if (MacroAssembler_forcedBlinding)
        return true;
    if (value <= 0xff || ~value <= 0xff || value == 0xffff || value == 0xffffff)
        return false;
    return shouldConsiderBlinding(jit) && value >= 0x00ffffff;
}
static bool shouldBlindDouble(MacroAssembler *jit, double value)
{
    double size = __builtin_fabs(value), scaled = size * 8;
    if (!__builtin_isfinite(value) || scaled / 8 != size || scaled != __builtin_floor(scaled))
        return shouldConsiderBlinding(jit);
    return size > 0xff;
}
static bool shouldBlind64(MacroAssembler *jit, Imm imm)
{
    uint64_t value = (uint64_t)imm.value;
    if (imm.isTrusted)
        return false;
    if (MacroAssembler_forcedBlinding)
        return true;
    if (value <= 0xff || ~value <= 0xff)
        return false;
    for (int bits = 16; bits < 64; bits += 8) {
        if (value == (UINT64_C(1) << bits) - 1)
            return false;
    }
    if (JSValue_isInt32(value))
        return shouldBlind32(jit, ScriptImm((int32_t)value));
    if (JSValue_isDouble(value) && !shouldBlindDouble(jit, JSValue_asDouble(value)))
        return false;
    double asBits;
    memcpy(&asBits, &value, sizeof asBits);
    if (!shouldBlindDouble(jit, asBits))
        return false;
    return shouldConsiderBlinding(jit) && value >= 0x00ffffff;
}
/// Asks once: afterwards the number counts as trusted, so that a form that is made of others does not ask again.
#define BLIND(width, imm) (shouldBlind##width(jit, imm) || (imm.isTrusted = true, false))

typedef struct BlindedImm32 { Imm value1, value2; } BlindedImm32;
static BlindedImm32 blinded(uint32_t value1, uint32_t value2) { return (BlindedImm32){ TrustedImm((int32_t)value1), TrustedImm((int32_t)value2) }; }
static uint32_t maskForConstant(uint32_t value) { return value <= 0xff ? 0xff : value <= 0xffff ? 0xffff : value <= 0xffffff ? 0xffffff : 0xffffffff; }
static uint32_t keyForConstant(MacroAssembler *jit, uint32_t value) { return randomNumber(jit) & maskForConstant(value); }
static BlindedImm32 xorBlindConstant(MacroAssembler *jit, Imm imm)
{
    uint32_t value = (uint32_t)imm.value, key = keyForConstant(jit, value);
    return blinded(value ^ key, key);
}
/// Two numbers with this sum. The last bits of the key keep an address aligned in between.
static BlindedImm32 additionBlindedConstant(MacroAssembler *jit, Imm imm)
{
    static const uint32_t maskTable[4] = { 0xfffffffc, 0xffffffff, 0xfffffffe, 0xffffffff };
    uint32_t value = (uint32_t)imm.value, key = keyForConstant(jit, value) & maskTable[value & 3];
    if (key > value)
        key -= value;
    int64_t difference = (int64_t)(int32_t)value - (int32_t)key;
    if (difference != (int32_t)difference)
        key ^= 0x80000000;
    return blinded(value - key, key);
}
static BlindedImm32 andBlindedConstant(MacroAssembler *jit, Imm imm)
{
    uint32_t value = (uint32_t)imm.value, mask = maskForConstant(value), key = keyForConstant(jit, value);
    return blinded(((value & key) | ~key) & mask, ((value & ~key) | key) & mask);
}
static BlindedImm32 orBlindedConstant(MacroAssembler *jit, Imm imm)
{
    uint32_t value = (uint32_t)imm.value, key = keyForConstant(jit, value);
    return blinded(value & key, value & ~key);
}
static void loadXorBlindedConstant(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    BlindedImm32 constant = xorBlindConstant(jit, imm);
    move32_ir(jit, constant.value1, dest);
    xor32_ir(jit, constant.value2, dest);
}
static void loadRotationBlindedConstant(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    uint32_t rotation = randomNumber(jit) % 63 + 1;
    uint64_t value = (uint64_t)imm.value;
    move_ir(jit, TrustedImm((int64_t)(value << rotation | value >> (64 - rotation))), dest);
    rotateRight64_ir(jit, TrustedImm(rotation), dest);
}
static void loadBlinded(MacroAssembler *jit, int width, Imm imm, GPRReg dest) { width == 32 ? loadXorBlindedConstant(jit, imm, dest) : loadRotationBlindedConstant(jit, imm, dest); }
/// Where no register is free the number stays, but not where it is expected. It counts as trusted then.
static Imm shiftedByNops(MacroAssembler *jit, Imm imm)
{
    for (uint32_t count = randomNumber(jit) & 3; count; count--)
        nop(jit);
    return TrustedImm(imm.value);
}

static uint32_t xmm(FPRReg reg) { return (uint32_t)reg - firstFPRIndex; }
static X86Operand memory(Address a) { return X86_m(a.base, a.offset); }
static X86Operand indexed(BaseIndex a) { return X86_x(a.base, a.index, a.scale, a.offset); }
static bool fitsInInt32(int64_t v) { return v == (int32_t)v; }

static X86Condition relational(RelationalCondition cond)
{
    switch (cond) {
    case Equal: return ConditionE;
    case NotEqual: return ConditionNE;
    case Above: return ConditionA;
    case AboveOrEqual: return ConditionAE;
    case Below: return ConditionB;
    case BelowOrEqual: return ConditionBE;
    case GreaterThan: return ConditionG;
    case GreaterThanOrEqual: return ConditionGE;
    case LessThan: return ConditionL;
    case LessThanOrEqual: return ConditionLE;
    }
    __builtin_unreachable();
}

static X86Condition result(ResultCondition cond)
{
    switch (cond) {
    case Carry: return ConditionC;
    case Overflow: return ConditionO;
    case Signed: return ConditionS;
    case PositiveOrZero: return ConditionNS;
    case Zero: return ConditionE;
    case NonZero: return ConditionNE;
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

static int32_t byteMaskForTest32(ResultCondition cond) { return cond == Zero || cond == NonZero ? 0xff : 0x7f; }

void move32_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        loadXorBlindedConstant(jit, imm, dest);
        return;
    }
    if (!(int32_t)imm.value)
        X86Assembler_xorl_rr(jit, dest, dest);
    else
        X86Assembler_movl_i32r(jit, (int32_t)imm.value, dest);
}

void move_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm)) {
        loadRotationBlindedConstant(jit, imm, dest);
        return;
    }
    int64_t value = imm.value;
    if (!value)
        X86Assembler_xorl_rr(jit, dest, dest);
    else if ((uint64_t)value <= UINT32_MAX)
        X86Assembler_movl_i32r(jit, (int32_t)value, dest);
    else if (fitsInInt32(value))
        X86Assembler_mov_i32r(jit, (int32_t)value, dest);
    else
        X86Assembler_movq_i64r(jit, value, dest);
}

void move32WithoutClobberingFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { X86Assembler_movl_i32r(jit, (int32_t)imm.value, dest); }
void moveWithoutClobberingFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { X86Assembler_movq_i64r(jit, imm.value, dest); }

void move_rr(MacroAssembler *jit, GPRReg src, GPRReg dest)
{
    if (src != dest)
        X86Assembler_movq_rr(jit, src, dest);
}

void swap_rr(MacroAssembler *jit, GPRReg a, GPRReg b)
{
    if (a != b)
        X86Assembler_xchgq_rr(jit, a, b);
}

void swap32_rr(MacroAssembler *jit, GPRReg a, GPRReg b) { X86Assembler_xchgl_rr(jit, a, b); }
void swap32_rm(MacroAssembler *jit, GPRReg src, Address dest) { X86_instruction(jit, 0, 0x87, src, memory(dest)); }

void zeroExtend32ToWord_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movl_rr(jit, src, dest); }
void signExtend32To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movsxdq_rr(jit, src, dest); }
void zeroExtend8To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movzbl_rr(jit, src, dest); }
void signExtend8To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movsbl_rr(jit, src, dest); }
void signExtend8To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movsbq_rr(jit, src, dest); }
void zeroExtend16To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movzwl_rr(jit, src, dest); }
void signExtend16To32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movswl_rr(jit, src, dest); }
void signExtend16To64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_movswq_rr(jit, src, dest); }

void moveDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    if (src != dest)
        X86Assembler_movaps_rr(jit, supportsAVX(), xmm(src), xmm(dest));
}

void moveZeroToDouble_f(MacroAssembler *jit, FPRReg dest) { X86Assembler_xorps_rr(jit, supportsAVX(), xmm(dest), xmm(dest)); }
void moveZeroToFloat_f(MacroAssembler *jit, FPRReg dest) { X86Assembler_xorps_rr(jit, supportsAVX(), xmm(dest), xmm(dest)); }
void move64ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { X86Assembler_movq_rf(jit, supportsAVX(), src, xmm(dest)); }
void moveDoubleTo64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { X86Assembler_movq_fr(jit, supportsAVX(), xmm(src), dest); }
void move32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { X86Assembler_movd_rf(jit, supportsAVX(), src, xmm(dest)); }
void moveFloatTo32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { X86Assembler_movd_fr(jit, supportsAVX(), xmm(src), dest); }

#define LOAD(name, assembler) \
    void name##_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_##assembler##_mr(jit, a.offset, a.base, dest); } \
    void name##_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_##assembler##_mxr(jit, a.offset, a.base, a.index, a.scale, dest); }
LOAD(load8, movzbl)
LOAD(load8SignedExtendTo32, movsbl)
LOAD(load8SignedExtendTo64, movsbq)
LOAD(load16, movzwl)
LOAD(load16SignedExtendTo32, movswl)
LOAD(load16SignedExtendTo64, movswq)
LOAD(load32, movl)
LOAD(load32SignedExtendTo64, movslq)
LOAD(load64, movq)

void load8_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest)
{
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)a.ptr), dest);
    load8_mr(jit, (Address){ dest, 0 }, dest);
}

void load32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest)
{
    if (dest == X86_eax) {
        X86Assembler_movl_mEAX(jit, a.ptr);
        return;
    }
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)a.ptr), dest);
    load32_mr(jit, (Address){ dest, 0 }, dest);
}

void load64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest)
{
    if (dest == X86_eax) {
        X86Assembler_movq_mEAX(jit, a.ptr);
        return;
    }
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)a.ptr), dest);
    load64_mr(jit, (Address){ dest, 0 }, dest);
}

static Address materialize(MacroAssembler *jit, AbsoluteAddress a)
{
    uint32_t reg = scratch(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)a.ptr), (GPRReg)reg);
    return (Address){ (GPRReg)reg, 0 };
}

void loadDouble_mf(MacroAssembler *jit, Address a, FPRReg dest) { X86Assembler_movsd_mr(jit, supportsAVX(), memory(a), xmm(dest)); }
void loadDouble_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest) { X86Assembler_movsd_mr(jit, supportsAVX(), indexed(a), xmm(dest)); }
void loadDouble_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest) { loadDouble_mf(jit, materialize(jit, a), dest); }
void loadFloat_mf(MacroAssembler *jit, Address a, FPRReg dest) { X86Assembler_movss_mr(jit, supportsAVX(), memory(a), xmm(dest)); }
void loadFloat_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest) { X86Assembler_movss_mr(jit, supportsAVX(), indexed(a), xmm(dest)); }
void storeDouble_fm(MacroAssembler *jit, FPRReg src, Address a) { X86Assembler_movsd_rm(jit, supportsAVX(), xmm(src), memory(a)); }
void storeDouble_fx(MacroAssembler *jit, FPRReg src, BaseIndex a) { X86Assembler_movsd_rm(jit, supportsAVX(), xmm(src), indexed(a)); }
void storeDouble_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a) { storeDouble_fm(jit, src, materialize(jit, a)); }
void storeFloat_fm(MacroAssembler *jit, FPRReg src, Address a) { X86Assembler_movss_rm(jit, supportsAVX(), xmm(src), memory(a)); }
void storeFloat_fx(MacroAssembler *jit, FPRReg src, BaseIndex a) { X86Assembler_movss_rm(jit, supportsAVX(), xmm(src), indexed(a)); }

#define STORE(name, assembler) \
    void name##_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_##assembler##_rm(jit, src, a.offset, a.base); } \
    void name##_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_##assembler##_rmx(jit, src, a.offset, a.base, a.index, a.scale); }
STORE(store8, movb)
STORE(store16, movw)
STORE(store32, movl)
STORE(store64, movq)

void store8_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a) { store8_rm(jit, src, materialize(jit, a)); }

void store32_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a)
{
    if (src == X86_eax)
        X86Assembler_movl_EAXm(jit, a.ptr);
    else
        store32_rm(jit, src, materialize(jit, a));
}

void store64_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a)
{
    if (src == X86_eax)
        X86Assembler_movq_EAXm(jit, a.ptr);
    else
        store64_rm(jit, src, materialize(jit, a));
}

void store8_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_movb_i8m(jit, (int8_t)imm.value, memory(a)); }
void store8_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_movb_i8m(jit, (int8_t)imm.value, indexed(a)); }
void store8_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { store8_im(jit, imm, materialize(jit, a)); }
void store16_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_movw_i16m(jit, (int16_t)imm.value, memory(a)); }
void store16_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_movw_i16m(jit, (int16_t)imm.value, indexed(a)); }
void store32_im(MacroAssembler *jit, Imm imm, Address a)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = xorBlindConstant(jit, imm);
        store32_im(jit, key.value1, a);
        xor32_im(jit, key.value2, a);
        return;
    }
    X86Assembler_movl_i32m(jit, (int32_t)imm.value, memory(a));
}
void store32_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_movl_i32m(jit, (int32_t)imm.value, indexed(a)); }
void store32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { store32_im(jit, imm, materialize(jit, a)); }

void store64_im(MacroAssembler *jit, Imm imm, Address a)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        store64_rm(jit, scratchRegister, a);
        return;
    }
    if (fitsInInt32(imm.value)) {
        X86Assembler_movq_i32m(jit, (int32_t)imm.value, memory(a));
        return;
    }
    uint32_t reg = scratch(jit);
    move_ir(jit, imm, (GPRReg)reg);
    store64_rm(jit, (GPRReg)reg, a);
}

void store64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if (fitsInInt32(imm.value)) {
        X86Assembler_movq_i32m(jit, (int32_t)imm.value, indexed(a));
        return;
    }
    uint32_t reg = scratch(jit);
    move_ir(jit, imm, (GPRReg)reg);
    store64_rx(jit, (GPRReg)reg, a);
}

void store64_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a)
{
    if (fitsInInt32(imm.value)) {
        Address address = materialize(jit, a);
        X86Assembler_movq_i32m(jit, (int32_t)imm.value, memory(address));
        return;
    }
    uint32_t reg = scratch(jit);
    move_ir(jit, imm, (GPRReg)reg);
    swap_rr(jit, (GPRReg)reg, X86_eax);
    X86Assembler_movq_EAXm(jit, a.ptr);
    swap_rr(jit, (GPRReg)reg, X86_eax);
}

void push_r(MacroAssembler *jit, GPRReg src) { X86Assembler_push_r(jit, src); }
void push_i(MacroAssembler *jit, Imm imm) { X86Assembler_push_i32(jit, (int32_t)imm.value); }
void push_m(MacroAssembler *jit, Address a) { X86Assembler_push_m(jit, a.offset, a.base); }
void pop_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_pop_r(jit, dest); }

Label MacroAssembler_label(MacroAssembler *jit) { return X86Assembler_label(jit); }
Label MacroAssembler_watchpointLabel(MacroAssembler *jit) { return X86Assembler_labelForWatchpoint(jit); }
Label MacroAssembler_align(MacroAssembler *jit, uint32_t alignment) { return X86Assembler_align(jit, alignment); }

static Jump jumpAt(AssemblerLabel label) { return (Jump){ .label = label, .type = Jump_Linkable }; }
static Jump branch(MacroAssembler *jit, X86Condition cond) { return jumpAt(X86Assembler_jCC(jit, cond)); }

Jump MacroAssembler_jump(MacroAssembler *jit) { return jumpAt(X86Assembler_jmp(jit)); }
void Jump_linkTo(MacroAssembler *jit, Jump from, Label to) { X86Assembler_linkJump(jit, from.label, to); }
void Jump_link(MacroAssembler *jit, Jump from) { Jump_linkTo(jit, from, X86Assembler_label(jit)); }

void farJump_r(MacroAssembler *jit, GPRReg target) { X86Assembler_jmp_r(jit, target); }
void farJump_m(MacroAssembler *jit, Address a) { X86Assembler_jmp_m(jit, memory(a)); }
void farJump_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_jmp_m(jit, indexed(a)); }

void farJump_i(MacroAssembler *jit, const void *target)
{
    uint32_t reg = scratch(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)target), (GPRReg)reg);
    X86Assembler_jmp_r(jit, reg);
}

void emitNops(MacroAssembler *jit, uint32_t size)
{
    AssemblerBuffer_ensureSpace(jit, size);
    X86Assembler_fillNops(jit->buffer.data + jit->buffer.size, size);
    jit->buffer.size += size;
}

Call MacroAssembler_nearCall(MacroAssembler *jit) { return X86Assembler_call(jit); }
Call MacroAssembler_nearTailCall(MacroAssembler *jit) { return X86Assembler_jmp(jit); }

Call MacroAssembler_threadSafePatchableNearCall(MacroAssembler *jit)
{
    X86Assembler_label(jit);
    emitNops(jit, (0u - (jit->buffer.size + 1)) & 3);
    return X86Assembler_call(jit);
}

Call MacroAssembler_threadSafePatchableNearTailCall(MacroAssembler *jit)
{
    X86Assembler_label(jit);
    emitNops(jit, (0u - (jit->buffer.size + 1)) & 3);
    return X86Assembler_jmp(jit);
}

Call call_r(MacroAssembler *jit, GPRReg target) { return X86Assembler_call_r(jit, target); }
void call_m(MacroAssembler *jit, Address a) { X86Assembler_call_m(jit, a.offset, a.base); }
void ret(MacroAssembler *jit) { X86Assembler_ret(jit); }
void breakpoint(MacroAssembler *jit) { X86Assembler_int3(jit); }
void nop(MacroAssembler *jit) { X86Assembler_nop(jit); }

DataLabelPtr MacroAssembler_moveWithPatch(MacroAssembler *jit, uint64_t initial, GPRReg dest)
{
    X86Assembler_label(jit);
    X86Assembler_movq_i64r(jit, (int64_t)initial, dest);
    return X86Assembler_labelIgnoringWatchpoints(jit);
}

DataLabelPtr storePtrWithPatch_im(MacroAssembler *jit, uint64_t initial, Address a)
{
    GPRReg temp = (GPRReg)scratch(jit);
    DataLabelPtr label = MacroAssembler_moveWithPatch(jit, initial, temp);
    store64_rm(jit, temp, a);
    return label;
}

#define PATCHABLE(call) { X86Assembler_label(jit); return call; }
Jump MacroAssembler_patchableJump(MacroAssembler *jit) PATCHABLE(MacroAssembler_jump(jit))
Jump patchableBranch32_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right) PATCHABLE(branch32_cri(jit, cond, left, right))
Jump patchableBranch64_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right) PATCHABLE(branch64_cri(jit, cond, left, right))
Jump patchableBranch64_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right) PATCHABLE(branch64_crr(jit, cond, left, right))
Jump patchableBranch8_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch8_cmi(jit, cond, left, right))
Jump patchableBranch32_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch32_cmi(jit, cond, left, right))
Jump patchableBranch64_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right) PATCHABLE(branch64_cmi(jit, cond, left, right))
Jump patchableBranchTest32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask) PATCHABLE(branchTest32_cri(jit, cond, reg, mask))

void MacroAssembler_callOperation(MacroAssembler *jit, const void *operation)
{
    uint32_t reg = scratch(jit);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)operation), (GPRReg)reg);
    X86Assembler_call_r(jit, reg);
}

void MacroAssembler_repatchNearCall(void *call, const void *target) { X86Assembler_relinkJump(call, target); }
void MacroAssembler_repatchPointer(void *label, uint64_t value) { X86Assembler_repatchPointer(label, value); }
void MacroAssembler_replaceWithJump(void *label, const void *target) { X86Assembler_replaceWithJump(label, target); }
/// `hlt` is not allowed to a program, so the processor reports a fault of memory, as JavaScriptCore wants it.
void MacroAssembler_replaceWithVMHalt(void *label) { performJITMemcpy(label, &(const uint8_t){ 0xf4 }, 1); }
void MacroAssembler_replaceWithCall(void *label, const void *target) { X86Assembler_replaceWithCall(label, target); }
uint32_t MacroAssembler_callReplacementSize(void) { return 5; }
void MacroAssembler_repatchJump(void *jump, const void *target) { X86Assembler_relinkJump(jump, target); }
void MacroAssembler_replaceWithNops(void *label, uint32_t size) { X86Assembler_replaceWithNops(label, size); }
uint32_t MacroAssembler_patchableJumpSize(void) { return X86Assembler_patchableJumpSize(); }
uint32_t MacroAssembler_maxJumpReplacementSize(void) { return X86Assembler_maxJumpReplacementSize(); }

static void set32(MacroAssembler *jit, X86Condition cond, GPRReg dest)
{
    X86Assembler_setCC_r(jit, cond, dest);
    X86Assembler_movzbl_rr(jit, dest, dest);
}

static void test32Flags(MacroAssembler *jit, ResultCondition cond, GPRReg reg, int32_t mask)
{
    int32_t byteMask = byteMaskForTest32(cond);
    if (mask == -1) {
        X86Assembler_testl_rr(jit, reg, reg);
        return;
    }
    if (!(mask & ~byteMask) && reg < X86_esp) {
        if (mask == 0xff)
            X86Assembler_testb_rr(jit, reg, reg);
        else
            X86Assembler_testb_i8r(jit, mask, reg);
        return;
    }
    X86Assembler_testl_i32r(jit, mask, reg);
}

static void test32MemoryFlags(MacroAssembler *jit, ResultCondition cond, Address a, int32_t mask)
{
    int32_t byteMask = byteMaskForTest32(cond);
    Address at = a;
    if (mask == -1)
        X86Assembler_cmpl_im(jit, 0, memory(a));
    else if (!(mask & ~byteMask))
        X86Assembler_testb_im(jit, mask, memory(a));
    else if (!((uint32_t)mask & ~((uint32_t)byteMask << 8)) && a.offset <= INT32_MAX - 1) {
        at.offset += 1;
        X86Assembler_testb_im(jit, mask >> 8, memory(at));
    } else if (!((uint32_t)mask & ~((uint32_t)byteMask << 16)) && a.offset <= INT32_MAX - 2) {
        at.offset += 2;
        X86Assembler_testb_im(jit, mask >> 16, memory(at));
    } else if (!((uint32_t)mask & ~0xff000000u) && a.offset <= INT32_MAX - 3) {
        at.offset += 3;
        X86Assembler_testb_im(jit, mask >> 24, memory(at));
    } else
        X86Assembler_testl_i32m(jit, mask, memory(a));
}

static void compare32Flags(MacroAssembler *jit, GPRReg left, GPRReg right) { X86Assembler_cmpl_rr(jit, right, left); }

static bool compare32WithZero(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, ResultCondition *test)
{
    if (!(int32_t)right.value && commuteCompareToZeroIntoTest(cond, test)) {
        test32Flags(jit, *test, left, -1);
        return true;
    }
    X86Assembler_cmpl_ir(jit, (int32_t)right.value, left);
    return false;
}

Jump branch32_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right)
{
    compare32Flags(jit, left, right);
    return branch(jit, relational(cond));
}

Jump branch32_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right)
{
    if (BLIND(32, right)) {
        if (jit->allowScratch) {
            loadBlinded(jit, 32, right, scratchRegister);
            return branch32_crr(jit, cond, left, scratchRegister);
        }
        right = shiftedByNops(jit, right);
    }
    ResultCondition test;
    if (compare32WithZero(jit, cond, left, right, &test))
        return branch(jit, result(test));
    return branch(jit, relational(cond));
}

Jump branch32_crm(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right)
{
    X86Assembler_cmpl_mr(jit, right.offset, right.base, left);
    return branch(jit, relational(cond));
}

Jump branch32_cmr(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right)
{
    X86Assembler_cmpl_rm(jit, right, left.offset, left.base);
    return branch(jit, relational(cond));
}

Jump branch32_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right)
{
    X86Assembler_cmpl_im(jit, (int32_t)right.value, memory(left));
    return branch(jit, relational(cond));
}

Jump branch32_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right)
{
    X86Assembler_cmpl_im(jit, (int32_t)right.value, indexed(left));
    return branch(jit, relational(cond));
}

Jump branch8_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right)
{
    X86Assembler_cmpb_im(jit, (int8_t)right.value, memory(left));
    return branch(jit, relational(cond));
}

Jump branch8_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right)
{
    X86Assembler_cmpb_im(jit, (int8_t)right.value, indexed(left));
    return branch(jit, relational(cond));
}

Jump branch16_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right)
{
    X86Assembler_cmpw_im(jit, (int16_t)right.value, memory(left));
    return branch(jit, relational(cond));
}

Jump branch16_cxi(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right)
{
    X86Assembler_cmpw_im(jit, (int16_t)right.value, indexed(left));
    return branch(jit, relational(cond));
}

Jump branchTest32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask)
{
    X86Assembler_testl_rr(jit, reg, mask);
    return branch(jit, result(cond));
}

Jump branchTest32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask)
{
    test32Flags(jit, cond, reg, (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest32_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask)
{
    test32MemoryFlags(jit, cond, a, (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest32_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask)
{
    if ((int32_t)mask.value == -1)
        X86Assembler_cmpl_im(jit, 0, indexed(a));
    else
        X86Assembler_testl_i32m(jit, (int32_t)mask.value, indexed(a));
    return branch(jit, result(cond));
}

Jump branchTest32_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask) { return branchTest32_cmi(jit, cond, materialize(jit, a), mask); }

static void testByteFlags(MacroAssembler *jit, X86Operand a, int32_t mask)
{
    if ((int8_t)mask == -1)
        X86Assembler_cmpb_im(jit, 0, a);
    else
        X86Assembler_testb_im(jit, (int8_t)mask, a);
}

static void testShortFlags(MacroAssembler *jit, X86Operand a, int32_t mask)
{
    if ((int16_t)mask == -1)
        X86Assembler_cmpw_im(jit, 0, a);
    else
        X86Assembler_testw_im(jit, (int16_t)mask, a);
}

Jump branchTest8_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask)
{
    testByteFlags(jit, memory(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest8_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask)
{
    testByteFlags(jit, indexed(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest16_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask)
{
    testShortFlags(jit, memory(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest16_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask)
{
    testShortFlags(jit, indexed(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

static void test64Flags(MacroAssembler *jit, GPRReg reg, Imm mask)
{
    int64_t m = mask.value;
    if (m == -1)
        X86Assembler_testq_rr(jit, reg, reg);
    else if (!(m & ~INT64_C(0x7f)))
        X86Assembler_testb_i8r(jit, (int32_t)m, reg);
    else if (fitsInInt32(m))
        X86Assembler_testq_i32r(jit, (int32_t)m, reg);
    else {
        uint32_t temp = scratch(jit);
        move_ir(jit, mask, (GPRReg)temp);
        X86Assembler_testq_rr(jit, reg, temp);
    }
}

Jump branchTest64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask)
{
    X86Assembler_testq_rr(jit, reg, mask);
    return branch(jit, result(cond));
}

Jump branchTest64_cri(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask)
{
    test64Flags(jit, reg, mask);
    return branch(jit, result(cond));
}

Jump branchTest64_cmr(MacroAssembler *jit, ResultCondition cond, Address a, GPRReg reg)
{
    X86_instruction(jit, X86_W, 0x85, reg, memory(a));
    return branch(jit, result(cond));
}

static void test64MemoryFlags(MacroAssembler *jit, X86Operand a, int32_t mask)
{
    if (mask == -1)
        X86Assembler_cmpq_im(jit, 0, a);
    else
        X86Assembler_testq_i32m(jit, mask, a);
}

Jump branchTest64_cmi(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask)
{
    if (!fitsInInt32(mask.value)) {
        uint32_t temp = scratch(jit);
        move_ir(jit, mask, (GPRReg)temp);
        return branchTest64_cmr(jit, cond, a, (GPRReg)temp);
    }
    test64MemoryFlags(jit, memory(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest64_cxi(MacroAssembler *jit, ResultCondition cond, BaseIndex a, Imm mask)
{
    if (!fitsInInt32(mask.value)) {
        uint32_t temp = scratch(jit);
        move_ir(jit, mask, (GPRReg)temp);
        X86_instruction(jit, X86_W, 0x85, temp, indexed(a));
        return branch(jit, result(cond));
    }
    test64MemoryFlags(jit, indexed(a), (int32_t)mask.value);
    return branch(jit, result(cond));
}

Jump branchTest64_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask)
{
    uint32_t temp = scratch(jit);
    if (!fitsInInt32(mask.value)) {
        X86Assembler_push_r(jit, X86_eax);
        X86Assembler_movq_mEAX(jit, a.ptr);
        move_ir(jit, mask, (GPRReg)temp);
        X86Assembler_testq_rr(jit, X86_eax, temp);
        X86Assembler_pop_r(jit, X86_eax);
        return branch(jit, result(cond));
    }
    load64_ar(jit, a, (GPRReg)temp);
    return branchTest64_cri(jit, cond, (GPRReg)temp, mask);
}

Jump branch64_crr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right)
{
    X86Assembler_cmpq_rr(jit, right, left);
    return branch(jit, relational(cond));
}

/// A number of 32 bits is compared as it stands, a larger one through the scratch register, as TrustedImm32 and TrustedImm64.
Jump branch64_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right)
{
    if (BLIND(64, right)) {
        if (jit->allowScratch) {
            loadBlinded(jit, 64, right, scratchRegister);
            return branch64_crr(jit, cond, left, scratchRegister);
        }
        right = shiftedByNops(jit, right);
    }
    ResultCondition test;
    if (fitsInInt32(right.value)) {
        if (!right.value && commuteCompareToZeroIntoTest(cond, &test))
            return branchTest64_cri(jit, test, left, TrustedImm(-1));
        X86Assembler_cmpq_ir(jit, (int32_t)right.value, left);
        return branch(jit, relational(cond));
    }
    uint32_t temp = scratch(jit);
    move_ir(jit, right, (GPRReg)temp);
    return branch64_crr(jit, cond, left, (GPRReg)temp);
}

Jump branch64_crm(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right)
{
    X86Assembler_cmpq_mr(jit, right.offset, right.base, left);
    return branch(jit, relational(cond));
}

Jump branch64_cmr(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right)
{
    X86Assembler_cmpq_rm(jit, right, left.offset, left.base);
    return branch(jit, relational(cond));
}

Jump branch64_cxr(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, GPRReg right)
{
    X86Assembler_cmpq_rmx(jit, right, left.offset, left.base, left.index, left.scale);
    return branch(jit, relational(cond));
}

Jump branch64_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right)
{
    if (fitsInInt32(right.value)) {
        X86Assembler_cmpq_im(jit, (int32_t)right.value, memory(left));
        return branch(jit, relational(cond));
    }
    uint32_t temp = scratch(jit);
    move_ir(jit, right, (GPRReg)temp);
    return branch64_cmr(jit, cond, left, (GPRReg)temp);
}

void compare32_crrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg dest)
{
    compare32Flags(jit, left, right);
    set32(jit, relational(cond), dest);
}

void compare32_crir(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest)
{
    if (BLIND(32, right)) {
        if (left != dest || jit->allowScratch) {
            GPRReg constant = left == dest ? scratchRegister : dest;
            loadBlinded(jit, 32, right, constant);
            compare32_crrr(jit, cond, left, constant, dest);
            return;
        }
        right = shiftedByNops(jit, right);
    }
    ResultCondition test;
    if (compare32WithZero(jit, cond, left, right, &test))
        set32(jit, result(test), dest);
    else
        set32(jit, relational(cond), dest);
}

void compare64_crrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg dest)
{
    X86Assembler_cmpq_rr(jit, right, left);
    set32(jit, relational(cond), dest);
}

void compare64_crir(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg dest)
{
    if (BLIND(64, right)) {
        if (left != dest || jit->allowScratch) {
            GPRReg constant = left == dest ? scratchRegister : dest;
            loadBlinded(jit, 64, right, constant);
            compare64_crrr(jit, cond, left, constant, dest);
            return;
        }
        right = shiftedByNops(jit, right);
    }
    ResultCondition test;
    if (!right.value && commuteCompareToZeroIntoTest(cond, &test)) {
        X86Assembler_testq_rr(jit, left, left);
        set32(jit, result(test), dest);
        return;
    }
    if (fitsInInt32(right.value))
        X86Assembler_cmpq_ir(jit, (int32_t)right.value, left);
    else {
        uint32_t temp = scratch(jit);
        move_ir(jit, right, (GPRReg)temp);
        X86Assembler_cmpq_rr(jit, temp, left);
    }
    set32(jit, relational(cond), dest);
}

void test32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg reg, Imm mask, GPRReg dest)
{
    test32Flags(jit, cond, reg, (int32_t)mask.value);
    set32(jit, result(cond), dest);
}

void test32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg reg, GPRReg mask, GPRReg dest)
{
    X86Assembler_testl_rr(jit, reg, mask);
    set32(jit, result(cond), dest);
}

void move_mmr(MacroAssembler *jit, Address src, Address dest, GPRReg temp)
{
    load64_mr(jit, src, temp);
    store64_rm(jit, temp, dest);
}

void move32_mmr(MacroAssembler *jit, Address src, Address dest, GPRReg temp)
{
    load32_mr(jit, src, temp);
    store32_rm(jit, temp, dest);
}

void moveDouble_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp)
{
    loadDouble_mf(jit, src, temp);
    storeDouble_fm(jit, temp, dest);
}

void moveFloat_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp)
{
    loadFloat_mf(jit, src, temp);
    storeFloat_fm(jit, temp, dest);
}

#define FLAGS_JUMP(condition) return branch(jit, result(condition))

void signExtend32To64_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (!(int32_t)imm.value)
        X86Assembler_xorq_rr(jit, dest, dest);
    else
        X86Assembler_mov_i32r(jit, (int32_t)imm.value, dest);
}

void zeroExtend32ToWord_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { X86Assembler_movl_i32r(jit, (int32_t)imm.value, dest); }
void swap64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_xchgq_rr(jit, src, dest); }
void swap64_rm(MacroAssembler *jit, GPRReg src, Address dest) { X86Assembler_xchg_rm(jit, 64, src, memory(dest)); }

static void move32IfNeeded(MacroAssembler *jit, GPRReg src, GPRReg dest)
{
    if (src != dest)
        X86Assembler_movl_rr(jit, src, dest);
}

static void moveSame(MacroAssembler *jit, uint32_t width, GPRReg src, GPRReg dest)
{
    if (width == 64)
        move_rr(jit, src, dest);
    else
        move32IfNeeded(jit, src, dest);
}

static void copyWhole(MacroAssembler *jit, uint32_t width, GPRReg src, GPRReg dest)
{
    if (width == 64)
        move_rr(jit, src, dest);
    else
        zeroExtend32ToWord_rr(jit, src, dest);
}

static void loadWidth(MacroAssembler *jit, uint32_t width, Address a, GPRReg dest)
{
    if (width == 64)
        load64_mr(jit, a, dest);
    else
        load32_mr(jit, a, dest);
}

static X86Operand reg(GPRReg r) { return X86_r(r); }
void add8_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 8, src, memory(a)); }
void add8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 8, src, indexed(a)); }
void add8_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 8, (int8_t)imm.value, memory(a)); }
void add8_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 8, (int8_t)imm.value, indexed(a)); }
void add16_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 16, src, memory(a)); }
void add16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 16, src, indexed(a)); }
void add16_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 16, (int32_t)imm.value, memory(a)); }
void add16_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 16, (int32_t)imm.value, indexed(a)); }
void add32_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 32, src, memory(a)); }
void add32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 32, src, indexed(a)); }
void add32_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_ADD, 32, memory(a), dest); }
void add32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_ADD, 32, indexed(a), dest); }
void add32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 32, src, reg(dest)); }
void add32_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 32, (int32_t)imm.value, memory(a)); }
void add32_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_ADD, 32, (int32_t)imm.value, indexed(a)); }
void add64_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 64, src, memory(a)); }
void add64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 64, src, indexed(a)); }
void add64_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_ADD, 64, memory(a), dest); }
void add64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_ADD, 64, indexed(a), dest); }
void add64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_ADD, 64, src, reg(dest)); }

void add64_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int32_t)imm.value == 1)
        X86Assembler_inc(jit, 64, memory(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_ADD, 64, (int32_t)imm.value, memory(a));
}

void add64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int32_t)imm.value == 1)
        X86Assembler_inc(jit, 64, indexed(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_ADD, 64, (int32_t)imm.value, indexed(a));
}
void sub8_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 8, src, memory(a)); }
void sub8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 8, src, indexed(a)); }
void sub8_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 8, (int8_t)imm.value, memory(a)); }
void sub8_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 8, (int8_t)imm.value, indexed(a)); }
void sub16_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 16, src, memory(a)); }
void sub16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 16, src, indexed(a)); }
void sub16_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 16, (int16_t)imm.value, memory(a)); }
void sub16_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 16, (int16_t)imm.value, indexed(a)); }
void sub32_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 32, src, memory(a)); }
void sub32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 32, src, indexed(a)); }
void sub32_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_SUB, 32, memory(a), dest); }
void sub32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_SUB, 32, indexed(a), dest); }
void sub32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 32, src, reg(dest)); }
void sub32_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 32, (int32_t)imm.value, memory(a)); }
void sub32_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 32, (int32_t)imm.value, indexed(a)); }
void sub64_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 64, src, memory(a)); }
void sub64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 64, src, indexed(a)); }
void sub64_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_SUB, 64, memory(a), dest); }
void sub64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_SUB, 64, indexed(a), dest); }
void sub64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_SUB, 64, src, reg(dest)); }
void sub64_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 64, (int32_t)imm.value, memory(a)); }
void sub64_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_SUB, 64, (int32_t)imm.value, indexed(a)); }
void and8_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 8, src, memory(a)); }
void and8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 8, src, indexed(a)); }
void and8_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_AND, 8, (int8_t)imm.value, memory(a)); }
void and8_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_AND, 8, (int8_t)imm.value, indexed(a)); }
void and16_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 16, src, memory(a)); }
void and16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 16, src, indexed(a)); }
void and16_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 16, memory(a), dest); }
void and16_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 16, indexed(a), dest); }
void and16_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_AND, 16, (int16_t)imm.value, memory(a)); }
void and16_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_AND, 16, (int16_t)imm.value, indexed(a)); }
void and32_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 32, src, memory(a)); }
void and32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 32, src, indexed(a)); }
void and32_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 32, memory(a), dest); }
void and32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 32, indexed(a), dest); }
void and32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 32, src, reg(dest)); }

void and32_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int32_t)imm.value != -1)
        X86Assembler_group1_im(jit, GROUP1_OP_AND, 32, (int32_t)imm.value, memory(a));
}

void and32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int32_t)imm.value != -1)
        X86Assembler_group1_im(jit, GROUP1_OP_AND, 32, (int32_t)imm.value, indexed(a));
}
void and64_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 64, src, memory(a)); }
void and64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 64, src, indexed(a)); }
void and64_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 64, memory(a), dest); }
void and64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_AND, 64, indexed(a), dest); }
void and64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_AND, 64, src, reg(dest)); }

void and64_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int32_t)imm.value != -1)
        X86Assembler_group1_im(jit, GROUP1_OP_AND, 64, (int32_t)imm.value, memory(a));
}

void and64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int32_t)imm.value != -1)
        X86Assembler_group1_im(jit, GROUP1_OP_AND, 64, (int32_t)imm.value, indexed(a));
}
void or8_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 8, src, memory(a)); }
void or8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 8, src, indexed(a)); }
void or8_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 8, (int8_t)imm.value, memory(a)); }
void or8_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 8, (int8_t)imm.value, indexed(a)); }
void or16_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 16, src, memory(a)); }
void or16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 16, src, indexed(a)); }
void or16_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 16, (int16_t)imm.value, memory(a)); }
void or16_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 16, (int16_t)imm.value, indexed(a)); }
void or32_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 32, src, memory(a)); }
void or32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 32, src, indexed(a)); }
void or32_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_OR, 32, memory(a), dest); }
void or32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_OR, 32, indexed(a), dest); }
void or32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 32, src, reg(dest)); }
void or32_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 32, (int32_t)imm.value, memory(a)); }
void or32_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 32, (int32_t)imm.value, indexed(a)); }
void or64_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 64, src, memory(a)); }
void or64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 64, src, indexed(a)); }
void or64_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_OR, 64, memory(a), dest); }
void or64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_OR, 64, indexed(a), dest); }
void or64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_OR, 64, src, reg(dest)); }
void or64_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 64, (int32_t)imm.value, memory(a)); }
void or64_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_OR, 64, (int32_t)imm.value, indexed(a)); }
void xor8_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 8, src, memory(a)); }
void xor8_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 8, src, indexed(a)); }

void xor8_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int8_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 8, memory(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 8, (int8_t)imm.value, memory(a));
}

void xor8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int8_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 8, indexed(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 8, (int8_t)imm.value, indexed(a));
}
void xor16_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 16, src, memory(a)); }
void xor16_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 16, src, indexed(a)); }

void xor16_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int16_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 16, memory(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 16, (int16_t)imm.value, memory(a));
}

void xor16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int16_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 16, indexed(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 16, (int16_t)imm.value, indexed(a));
}
void xor32_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 32, src, memory(a)); }
void xor32_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 32, src, indexed(a)); }
void xor32_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_XOR, 32, memory(a), dest); }
void xor32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_XOR, 32, indexed(a), dest); }
void xor32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 32, src, reg(dest)); }

void xor32_im(MacroAssembler *jit, Imm imm, Address a)
{
    if ((int32_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 32, memory(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 32, (int32_t)imm.value, memory(a));
}

void xor32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    if ((int32_t)imm.value == -1)
        X86Assembler_group3(jit, GROUP3_OP_NOT, 32, indexed(a));
    else
        X86Assembler_group1_im(jit, GROUP1_OP_XOR, 32, (int32_t)imm.value, indexed(a));
}
void xor64_rm(MacroAssembler *jit, GPRReg src, Address a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 64, src, memory(a)); }
void xor64_rx(MacroAssembler *jit, GPRReg src, BaseIndex a) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 64, src, indexed(a)); }
void xor64_mr(MacroAssembler *jit, Address a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_XOR, 64, memory(a), dest); }
void xor64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { X86Assembler_group1_mr(jit, GROUP1_OP_XOR, 64, indexed(a), dest); }
void xor64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_group1_rm(jit, GROUP1_OP_XOR, 64, src, reg(dest)); }
void xor64_im(MacroAssembler *jit, Imm imm, Address a) { X86Assembler_group1_im(jit, GROUP1_OP_XOR, 64, (int32_t)imm.value, memory(a)); }
void xor64_ix(MacroAssembler *jit, Imm imm, BaseIndex a) { X86Assembler_group1_im(jit, GROUP1_OP_XOR, 64, (int32_t)imm.value, indexed(a)); }

void add32_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = additionBlindedConstant(jit, imm);
        add32_ir(jit, key.value1, dest);
        add32_ir(jit, key.value2, dest);
        return;
    }
    if ((int32_t)imm.value == 1)
        X86Assembler_inc(jit, 32, reg(dest));
    else
        X86Assembler_group1_ir(jit, GROUP1_OP_ADD, 32, (int32_t)imm.value, dest);
}

void sub32_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = additionBlindedConstant(jit, imm);
        sub32_ir(jit, key.value1, dest);
        sub32_ir(jit, key.value2, dest);
        return;
    }
    if ((int32_t)imm.value == 1)
        X86Assembler_dec(jit, 32, reg(dest));
    else
        X86Assembler_group1_ir(jit, GROUP1_OP_SUB, 32, (int32_t)imm.value, dest);
}

void or32_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = orBlindedConstant(jit, imm);
        or32_ir(jit, key.value1, dest);
        or32_ir(jit, key.value2, dest);
        return;
    }
    X86Assembler_group1_ir(jit, GROUP1_OP_OR, 32, (int32_t)imm.value, dest);
}

void not32_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_group3(jit, GROUP3_OP_NOT, 32, reg(dest)); }
void not64_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_group3(jit, GROUP3_OP_NOT, 64, reg(dest)); }
void neg32_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_group3(jit, GROUP3_OP_NEG, 32, reg(dest)); }
void neg64_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_group3(jit, GROUP3_OP_NEG, 64, reg(dest)); }

void not32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest)
{
    move32IfNeeded(jit, src, dest);
    not32_r(jit, dest);
}

void neg32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest)
{
    move32IfNeeded(jit, src, dest);
    neg32_r(jit, dest);
}

void neg64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest)
{
    move_rr(jit, src, dest);
    neg64_r(jit, dest);
}

void xor32_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = xorBlindConstant(jit, imm);
        xor32_ir(jit, key.value1, dest);
        xor32_ir(jit, key.value2, dest);
        return;
    }
    if ((int32_t)imm.value == -1)
        not32_r(jit, dest);
    else
        X86Assembler_group1_ir(jit, GROUP1_OP_XOR, 32, (int32_t)imm.value, dest);
}

void add64_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        add64_rr(jit, scratchRegister, dest);
        return;
    }
    if (!fitsInInt32(imm.value)) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_ir(jit, imm, temp);
        add64_rr(jit, temp, dest);
    } else if (imm.value == 1)
        X86Assembler_inc(jit, 64, reg(dest));
    else if (imm.value)
        X86Assembler_group1_ir(jit, GROUP1_OP_ADD, 64, (int32_t)imm.value, dest);
}

void sub64_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        sub64_rr(jit, scratchRegister, dest);
        return;
    }
    if (!fitsInInt32(imm.value)) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_ir(jit, imm, temp);
        sub64_rr(jit, temp, dest);
    } else if (imm.value == 1)
        X86Assembler_dec(jit, 64, reg(dest));
    else if (imm.value)
        X86Assembler_group1_ir(jit, GROUP1_OP_SUB, 64, (int32_t)imm.value, dest);
}

void or64_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        or64_rr(jit, scratchRegister, dest);
        return;
    }
    if (!fitsInInt32(imm.value)) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_ir(jit, imm, temp);
        or64_rr(jit, temp, dest);
    } else if (imm.value)
        X86Assembler_group1_ir(jit, GROUP1_OP_OR, 64, (int32_t)imm.value, dest);
}

void xor64_ir(MacroAssembler *jit, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        xor64_rr(jit, scratchRegister, dest);
        return;
    }
    if (!fitsInInt32(imm.value)) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_ir(jit, imm, temp);
        xor64_rr(jit, temp, dest);
    } else if (imm.value == -1)
        not64_r(jit, dest);
    else if (imm.value)
        X86Assembler_group1_ir(jit, GROUP1_OP_XOR, 64, (int32_t)imm.value, dest);
}

void add32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = additionBlindedConstant(jit, imm);
        add32_irr(jit, key.value1, src, dest);
        add32_ir(jit, key.value2, dest);
        return;
    }
    if (!(int32_t)imm.value)
        zeroExtend32ToWord_rr(jit, src, dest);
    else if (src == dest)
        add32_ir(jit, imm, dest);
    else
        X86Assembler_leal_mr(jit, (int32_t)imm.value, src, dest);
}

void add64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        add64_rrr(jit, scratchRegister, src, dest);
        return;
    }
    if (!imm.value)
        move_rr(jit, src, dest);
    else if (fitsInInt32(imm.value))
        X86Assembler_leaq_mr(jit, (int32_t)imm.value, src, dest);
    else {
        move_rr(jit, src, dest);
        add64_ir(jit, imm, dest);
    }
}

void getEffectiveAddress_mr(MacroAssembler *jit, Address a, GPRReg dest) { add64_irr(jit, TrustedImm(a.offset), a.base, dest); }
void addPtrNoFlags_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { X86Assembler_leaq_mr(jit, (int32_t)imm.value, dest, dest); }
void x86Lea32_mr(MacroAssembler *jit, Address a, GPRReg dest) { add32_irr(jit, TrustedImm(a.offset), a.base, dest); }
void x86Lea64_mr(MacroAssembler *jit, Address a, GPRReg dest) { add64_irr(jit, TrustedImm(a.offset), a.base, dest); }

void x86Lea32_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest)
{
    if (!a.scale && !a.offset && (a.base == dest || a.index == dest))
        add32_rr(jit, a.base == dest ? a.index : a.base, dest);
    else
        X86Assembler_leal_mxr(jit, a.offset, a.base, a.index, a.scale, dest);
}

void x86Lea64_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest)
{
    if (!a.scale && !a.offset && (a.base == dest || a.index == dest))
        add64_rr(jit, a.base == dest ? a.index : a.base, dest);
    else
        X86Assembler_leaq_mxr(jit, a.offset, a.base, a.index, a.scale, dest);
}

void getEffectiveAddress_xr(MacroAssembler *jit, BaseIndex a, GPRReg dest) { x86Lea64_xr(jit, a, dest); }
void add32_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest)
{
    if (a == X86_esp && b == X86_esp) {
        if (dest != X86_esp)
            zeroExtend32ToWord_rr(jit, a, dest);
        add32_rr(jit, dest, dest);
        return;
    }
    if (b == X86_esp) {
        GPRReg swap = a;
        a = b;
        b = swap;
    }
    x86Lea32_xr(jit, (BaseIndex){ .base = a, .index = b }, dest);
}
void lea32_mr(MacroAssembler *jit, Address a, GPRReg dest) { add32_irr(jit, TrustedImm(a.offset), a.base, dest); }
void lea64_mr(MacroAssembler *jit, Address a, GPRReg dest) { add64_irr(jit, TrustedImm(a.offset), a.base, dest); }
void add64_rrr(MacroAssembler *jit, GPRReg a, GPRReg b, GPRReg dest)
{
    if (a == X86_esp && b == X86_esp) {
        move_rr(jit, a, dest);
        add64_rr(jit, dest, dest);
        return;
    }
    if (b == X86_esp) {
        GPRReg swap = a;
        a = b;
        b = swap;
    }
    x86Lea64_xr(jit, (BaseIndex){ .base = a, .index = b }, dest);
}

void sub32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = additionBlindedConstant(jit, imm);
        sub32_rir(jit, src, key.value1, dest);
        sub32_ir(jit, key.value2, dest);
        return;
    }
    if (!(int32_t)imm.value)
        zeroExtend32ToWord_rr(jit, src, dest);
    else if (src == dest)
        sub32_ir(jit, imm, dest);
    else
        X86Assembler_leal_mr(jit, (int32_t)(0u - (uint32_t)imm.value), src, dest);
}

void sub64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        move_rr(jit, src, dest);
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        sub64_rr(jit, scratchRegister, dest);
        return;
    }
    if (!imm.value)
        move_rr(jit, src, dest);
    else if (src != dest && fitsInInt32(imm.value) && imm.value != INT32_MIN)
        X86Assembler_leaq_mr(jit, (int32_t)-imm.value, src, dest);
    else {
        move_rr(jit, src, dest);
        sub64_ir(jit, imm, dest);
    }
}

void sub32_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest)
{
    if (left == right) {
        move32_ir(jit, TrustedImm(0), dest);
        return;
    }
    if (dest == right) {
        neg32_r(jit, dest);
        add32_rr(jit, left, dest);
        return;
    }
    move_rr(jit, left, dest);
    sub32_rr(jit, right, dest);
}

void sub64_rrr(MacroAssembler *jit, GPRReg left, GPRReg right, GPRReg dest)
{
    if (left == right) {
        move32_ir(jit, TrustedImm(0), dest);
        return;
    }
    if (dest == right) {
        neg64_r(jit, dest);
        add64_rr(jit, left, dest);
        return;
    }
    move_rr(jit, left, dest);
    sub64_rr(jit, right, dest);
}

void and32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2)
        zeroExtend32ToWord_rr(jit, op1, dest);
    else if (op1 == dest)
        and32_rr(jit, op2, dest);
    else {
        move32IfNeeded(jit, op2, dest);
        and32_rr(jit, op1, dest);
    }
}

void and64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2 && op1 != dest)
        move_rr(jit, op1, dest);
    else if (op1 == dest)
        and64_rr(jit, op2, dest);
    else {
        move_rr(jit, op2, dest);
        and64_rr(jit, op1, dest);
    }
}

void and32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        and32_mr(jit, op1, dest);
    else if (op1.base == dest) {
        load32_mr(jit, op1, dest);
        and32_rr(jit, op2, dest);
    } else {
        zeroExtend32ToWord_rr(jit, op2, dest);
        and32_mr(jit, op1, dest);
    }
}

void and32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest) { and32_mrr(jit, op2, op1, dest); }

void or32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2)
        zeroExtend32ToWord_rr(jit, op1, dest);
    else if (op1 == dest)
        or32_rr(jit, op2, dest);
    else {
        move32IfNeeded(jit, op2, dest);
        or32_rr(jit, op1, dest);
    }
}

void or64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2)
        move_rr(jit, op1, dest);
    else if (op1 == dest)
        or64_rr(jit, op2, dest);
    else {
        move_rr(jit, op2, dest);
        or64_rr(jit, op1, dest);
    }
}

void or32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        or32_mr(jit, op1, dest);
    else if (op1.base == dest) {
        load32_mr(jit, op1, dest);
        or32_rr(jit, op2, dest);
    } else {
        zeroExtend32ToWord_rr(jit, op2, dest);
        or32_mr(jit, op1, dest);
    }
}

void or32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest) { or32_mrr(jit, op2, op1, dest); }

void xor32_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2)
        move32_ir(jit, TrustedImm(0), dest);
    else if (op1 == dest)
        xor32_rr(jit, op2, dest);
    else {
        move32IfNeeded(jit, op2, dest);
        xor32_rr(jit, op1, dest);
    }
}

void xor64_rrr(MacroAssembler *jit, GPRReg op1, GPRReg op2, GPRReg dest)
{
    if (op1 == op2)
        move32_ir(jit, TrustedImm(0), dest);
    else if (op1 == dest)
        xor64_rr(jit, op2, dest);
    else {
        move_rr(jit, op2, dest);
        xor64_rr(jit, op1, dest);
    }
}

void xor32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        xor32_mr(jit, op1, dest);
    else if (op1.base == dest) {
        load32_mr(jit, op1, dest);
        xor32_rr(jit, op2, dest);
    } else {
        zeroExtend32ToWord_rr(jit, op2, dest);
        xor32_mr(jit, op1, dest);
    }
}

void xor32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest) { xor32_mrr(jit, op2, op1, dest); }

void and32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(32, imm)) {
        if (src == dest) {
            BlindedImm32 key = andBlindedConstant(jit, imm);
            and32_irr(jit, key.value1, dest, dest);
            and32_irr(jit, key.value2, dest, dest);
            return;
        }
        loadXorBlindedConstant(jit, imm, dest);
        and32_rr(jit, src, dest);
        return;
    }
    int32_t value = (int32_t)imm.value;
    if (!value)
        move32_ir(jit, TrustedImm(0), dest);
    else if (value == -1)
        zeroExtend32ToWord_rr(jit, src, dest);
    else if (value == 0xff)
        zeroExtend8To32_rr(jit, src, dest);
    else if (value == 0xffff)
        zeroExtend16To32_rr(jit, src, dest);
    else {
        move32IfNeeded(jit, src, dest);
        X86Assembler_group1_ir(jit, GROUP1_OP_AND, 32, value, dest);
    }
}

void and32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { and32_irr(jit, imm, dest, dest); }

void and64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        and64_rrr(jit, scratchRegister, src, dest);
        return;
    }
    int64_t value = imm.value;
    if (value == -1)
        move_rr(jit, src, dest);
    else if (value >= 0 && value <= UINT32_MAX)
        and32_irr(jit, imm, src, dest);
    else if (fitsInInt32(value)) {
        move_rr(jit, src, dest);
        X86Assembler_group1_ir(jit, GROUP1_OP_AND, 64, (int32_t)value, dest);
    } else if (src == dest) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_ir(jit, imm, temp);
        and64_rr(jit, temp, dest);
    } else {
        move_ir(jit, imm, dest);
        and64_rr(jit, src, dest);
    }
}

void and64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { and64_irr(jit, imm, dest, dest); }

void or32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(32, imm)) {
        if (src == dest) {
            BlindedImm32 key = orBlindedConstant(jit, imm);
            or32_irr(jit, key.value1, dest, dest);
            or32_irr(jit, key.value2, dest, dest);
            return;
        }
        loadXorBlindedConstant(jit, imm, dest);
        or32_rr(jit, src, dest);
        return;
    }
    if (!(int32_t)imm.value)
        zeroExtend32ToWord_rr(jit, src, dest);
    else if ((int32_t)imm.value == -1)
        move32_ir(jit, imm, dest);
    else {
        move32IfNeeded(jit, src, dest);
        or32_ir(jit, imm, dest);
    }
}

void or64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        or64_rrr(jit, scratchRegister, src, dest);
        return;
    }
    if (imm.value == -1)
        move_ir(jit, imm, dest);
    else if (fitsInInt32(imm.value) || src == dest) {
        move_rr(jit, src, dest);
        or64_ir(jit, imm, dest);
    } else {
        move_ir(jit, imm, dest);
        or64_rr(jit, src, dest);
    }
}

void xor32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(32, imm)) {
        BlindedImm32 key = xorBlindConstant(jit, imm);
        xor32_irr(jit, key.value1, src, dest);
        xor32_ir(jit, key.value2, dest);
        return;
    }
    if (!(int32_t)imm.value) {
        zeroExtend32ToWord_rr(jit, src, dest);
        return;
    }
    move32IfNeeded(jit, src, dest);
    xor32_ir(jit, imm, dest);
}

void xor64_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(64, imm) && jit->allowScratch) {
        loadRotationBlindedConstant(jit, imm, scratchRegister);
        xor64_rrr(jit, scratchRegister, src, dest);
        return;
    }
    if (fitsInInt32(imm.value) || src == dest) {
        move_rr(jit, src, dest);
        xor64_ir(jit, imm, dest);
    } else {
        move_ir(jit, imm, dest);
        xor64_rr(jit, src, dest);
    }
}
void not8_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 8, memory(a)); }
void not8_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 8, indexed(a)); }
void not16_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 16, memory(a)); }
void not16_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 16, indexed(a)); }
void not32_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 32, memory(a)); }
void not32_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 32, indexed(a)); }
void not64_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 64, memory(a)); }
void not64_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NOT, 64, indexed(a)); }
void neg8_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 8, memory(a)); }
void neg8_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 8, indexed(a)); }
void neg16_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 16, memory(a)); }
void neg16_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 16, indexed(a)); }
void neg32_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 32, memory(a)); }
void neg32_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 32, indexed(a)); }
void neg64_m(MacroAssembler *jit, Address a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 64, memory(a)); }
void neg64_x(MacroAssembler *jit, BaseIndex a) { X86Assembler_group3(jit, GROUP3_OP_NEG, 64, indexed(a)); }

/// An operation on a cell whose address is a number: the address goes into the scratch register.
void add32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { add32_im(jit, imm, materialize(jit, a)); }
void add64_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { add64_im(jit, imm, materialize(jit, a)); }
void and32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { and32_im(jit, imm, materialize(jit, a)); }
void or32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { or32_im(jit, imm, materialize(jit, a)); }
void or16_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { or16_im(jit, imm, materialize(jit, a)); }
void or8_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { or8_im(jit, imm, materialize(jit, a)); }
void sub32_ia(MacroAssembler *jit, Imm imm, AbsoluteAddress a) { sub32_im(jit, imm, materialize(jit, a)); }
void or32_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a) { or32_rm(jit, src, materialize(jit, a)); }
void or16_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a) { or16_rm(jit, src, materialize(jit, a)); }
void or8_ra(MacroAssembler *jit, GPRReg src, AbsoluteAddress a) { or8_rm(jit, src, materialize(jit, a)); }
void add32_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest) { add32_mr(jit, materialize(jit, a), dest); }
void add64_ar(MacroAssembler *jit, AbsoluteAddress a, GPRReg dest) { add64_mr(jit, materialize(jit, a), dest); }

void mul32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_imul_rmr(jit, 32, reg(src), dest); }
void mul64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { X86Assembler_imul_rmr(jit, 64, reg(src), dest); }
void mul32_mr(MacroAssembler *jit, Address src, GPRReg dest) { X86Assembler_imul_rmr(jit, 32, memory(src), dest); }
void mul32_irr(MacroAssembler *jit, Imm imm, GPRReg src, GPRReg dest)
{
    if (BLIND(32, imm)) {
        if (src != dest || jit->allowScratch) {
            if (src == dest) {
                move_rr(jit, src, scratchRegister);
                src = scratchRegister;
            }
            loadXorBlindedConstant(jit, imm, dest);
            mul32_rr(jit, src, dest);
            return;
        }
        imm = shiftedByNops(jit, imm);
    }
    X86Assembler_imull_i32r(jit, src, (int32_t)imm.value, dest);
}

static void multiply(MacroAssembler *jit, uint32_t width, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (src2 == dest) {
        X86Assembler_imul_rmr(jit, width, reg(src1), dest);
        return;
    }
    moveSame(jit, width, src1, dest);
    X86Assembler_imul_rmr(jit, width, reg(src2), dest);
}

void mul32_rrr(MacroAssembler *jit, GPRReg src1, GPRReg src2, GPRReg dest) { multiply(jit, 32, src1, src2, dest); }
void mul64_rrr(MacroAssembler *jit, GPRReg src1, GPRReg src2, GPRReg dest) { multiply(jit, 64, src1, src2, dest); }

void mul32_mrr(MacroAssembler *jit, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        mul32_mr(jit, op1, dest);
    else if (op1.base == dest) {
        load32_mr(jit, op1, dest);
        mul32_rr(jit, op2, dest);
    } else {
        zeroExtend32ToWord_rr(jit, op2, dest);
        mul32_mr(jit, op1, dest);
    }
}

void mul32_rmr(MacroAssembler *jit, GPRReg op1, Address op2, GPRReg dest) { mul32_mrr(jit, op2, op1, dest); }

static void requireEAXAndEDX(GPRReg eax, GPRReg edx)
{
    assert(eax == X86_eax && edx == X86_edx);
    (void)eax;
    (void)edx;
}

void x86MulHigh32_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_IMUL, 32, reg(src));
}

void x86MulHigh64_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_IMUL, 64, reg(src));
}

void x86UMulHigh32_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_MUL, 32, reg(src));
}

void x86UMulHigh64_rrr(MacroAssembler *jit, GPRReg src, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_MUL, 64, reg(src));
}

void x86Div32_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_IDIV, 32, reg(denominator));
}

void x86Div64_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_IDIV, 64, reg(denominator));
}

void x86UDiv32_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_DIV, 32, reg(denominator));
}

void x86UDiv64_rrr(MacroAssembler *jit, GPRReg eax, GPRReg edx, GPRReg denominator)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_group3(jit, GROUP3_OP_DIV, 64, reg(denominator));
}

void x86ConvertToDoubleWord32_rr(MacroAssembler *jit, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_cdq(jit);
}

void x86ConvertToQuadWord64_rr(MacroAssembler *jit, GPRReg eax, GPRReg edx)
{
    requireEAXAndEDX(eax, edx);
    X86Assembler_cqo(jit);
}

static void shiftByRegister(MacroAssembler *jit, X86Group2 op, uint32_t width, GPRReg amount, GPRReg dest)
{
    if (amount == X86_ecx) {
        X86Assembler_shift_CLr(jit, op, width, dest);
        return;
    }
    assert(amount != dest);
    swap_rr(jit, amount, X86_ecx);
    X86Assembler_shift_CLr(jit, op, width, dest == X86_ecx ? amount : dest);
    swap_rr(jit, amount, X86_ecx);
}

static void shiftByNumber(MacroAssembler *jit, X86Group2 op, uint32_t width, GPRReg src, Imm imm, GPRReg dest)
{
    if (!(imm.value & (width - 1))) {
        copyWhole(jit, width, src, dest);
        return;
    }
    moveSame(jit, width, src, dest);
    X86Assembler_shift_i8r(jit, op, width, (int32_t)imm.value, dest);
}

static void shiftSource(MacroAssembler *jit, X86Group2 op, uint32_t width, GPRReg src, GPRReg amount, GPRReg dest)
{
    if (width == 64 && amount == dest) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_rr(jit, amount, temp);
        move_rr(jit, src, dest);
        shiftByRegister(jit, op, width, temp, dest);
        return;
    }
    assert(amount != dest);
    moveSame(jit, width, src, dest);
    shiftByRegister(jit, op, width, amount, dest);
}

static void moveNumber(MacroAssembler *jit, uint32_t width, Imm imm, GPRReg dest)
{
    if (width == 64)
        move_ir(jit, imm, dest);
    else
        move32_ir(jit, imm, dest);
}

static void shiftNumber(MacroAssembler *jit, X86Group2 op, uint32_t width, Imm imm, GPRReg amount, GPRReg dest)
{
    if (amount == dest) {
        GPRReg temp = (GPRReg)scratch(jit);
        moveNumber(jit, width, imm, temp);
        shiftByRegister(jit, op, width, amount, temp);
        move_rr(jit, temp, dest);
    } else {
        moveNumber(jit, width, imm, dest);
        shiftByRegister(jit, op, width, amount, dest);
    }
}

void lshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SHL, 32, amount, dest); }
void lshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHL, 32, dest, imm, dest); }
void lshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHL, 32, src, imm, dest); }
void lshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SHL, 32, src, amount, dest); }
void lshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest) { shiftNumber(jit, GROUP2_OP_SHL, 32, imm, amount, dest); }
void lshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SHL, 64, amount, dest); }
void lshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHL, 64, dest, imm, dest); }
void lshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHL, 64, src, imm, dest); }
void lshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SHL, 64, src, amount, dest); }
void lshift64_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest) { shiftNumber(jit, GROUP2_OP_SHL, 64, imm, amount, dest); }
void rshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SAR, 32, amount, dest); }
void rshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SAR, 32, dest, imm, dest); }
void rshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SAR, 32, src, imm, dest); }
void rshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SAR, 32, src, amount, dest); }
void rshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest) { shiftNumber(jit, GROUP2_OP_SAR, 32, imm, amount, dest); }
void rshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SAR, 64, amount, dest); }
void rshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SAR, 64, dest, imm, dest); }
void rshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SAR, 64, src, imm, dest); }
void rshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SAR, 64, src, amount, dest); }
void urshift32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SHR, 32, amount, dest); }
void urshift32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHR, 32, dest, imm, dest); }
void urshift32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHR, 32, src, imm, dest); }
void urshift32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SHR, 32, src, amount, dest); }
void urshift32_irr(MacroAssembler *jit, Imm imm, GPRReg amount, GPRReg dest) { shiftNumber(jit, GROUP2_OP_SHR, 32, imm, amount, dest); }
void urshift64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_SHR, 64, amount, dest); }
void urshift64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHR, 64, dest, imm, dest); }
void urshift64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_SHR, 64, src, imm, dest); }
void urshift64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_SHR, 64, src, amount, dest); }
void rotateRight32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_ROR, 32, amount, dest); }
void rotateRight32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROR, 32, dest, imm, dest); }
void rotateRight32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROR, 32, src, imm, dest); }
void rotateRight32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_ROR, 32, src, amount, dest); }
void rotateRight64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_ROR, 64, amount, dest); }
void rotateRight64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROR, 64, dest, imm, dest); }
void rotateRight64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROR, 64, src, imm, dest); }
void rotateRight64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_ROR, 64, src, amount, dest); }
void rotateLeft32_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_ROL, 32, amount, dest); }
void rotateLeft32_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROL, 32, dest, imm, dest); }
void rotateLeft32_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROL, 32, src, imm, dest); }
void rotateLeft32_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_ROL, 32, src, amount, dest); }
void rotateLeft64_rr(MacroAssembler *jit, GPRReg amount, GPRReg dest) { shiftByRegister(jit, GROUP2_OP_ROL, 64, amount, dest); }
void rotateLeft64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROL, 64, dest, imm, dest); }
void rotateLeft64_rir(MacroAssembler *jit, GPRReg src, Imm imm, GPRReg dest) { shiftByNumber(jit, GROUP2_OP_ROL, 64, src, imm, dest); }
void rotateLeft64_rrr(MacroAssembler *jit, GPRReg src, GPRReg amount, GPRReg dest) { shiftSource(jit, GROUP2_OP_ROL, 64, src, amount, dest); }

static void leadingZeros(MacroAssembler *jit, uint32_t width, X86Operand src, GPRReg dest)
{
    if (CPUFeatures_supported() & CPU_LZCNT) {
        X86Assembler_bitCount(jit, X86_LZCNT, width, src, dest);
        return;
    }
    X86Assembler_bitCount(jit, X86_BSR, width, src, dest);
    Jump srcIsNonZero = branch(jit, ConditionNE);
    move32_ir(jit, TrustedImm(width), dest);
    Jump skipNonZeroCase = MacroAssembler_jump(jit);
    Jump_link(jit, srcIsNonZero);
    xor32_ir(jit, TrustedImm(width - 1), dest);
    Jump_link(jit, skipNonZeroCase);
}

static void trailingZeros(MacroAssembler *jit, uint32_t width, X86Operand src, GPRReg dest)
{
    if (CPUFeatures_supported() & CPU_BMI1) {
        X86Assembler_bitCount(jit, X86_TZCNT, width, src, dest);
        return;
    }
    X86Assembler_bitCount(jit, X86_BSF, width, src, dest);
    Jump srcIsNonZero = branch(jit, ConditionNE);
    move32_ir(jit, TrustedImm(width), dest);
    Jump_link(jit, srcIsNonZero);
}

static void population(MacroAssembler *jit, uint32_t width, X86Operand src, GPRReg dest)
{
    assert(CPUFeatures_supported() & CPU_POPCNT);
    X86Assembler_bitCount(jit, X86_POPCNT, width, src, dest);
}

void countLeadingZeros32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { leadingZeros(jit, 32, reg(src), dest); }
void countLeadingZeros32_mr(MacroAssembler *jit, Address src, GPRReg dest) { leadingZeros(jit, 32, memory(src), dest); }
void countTrailingZeros32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { trailingZeros(jit, 32, reg(src), dest); }
void countPopulation32_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { population(jit, 32, reg(src), dest); }
void countPopulation32_mr(MacroAssembler *jit, Address src, GPRReg dest) { population(jit, 32, memory(src), dest); }
void countLeadingZeros64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { leadingZeros(jit, 64, reg(src), dest); }
void countLeadingZeros64_mr(MacroAssembler *jit, Address src, GPRReg dest) { leadingZeros(jit, 64, memory(src), dest); }
void countTrailingZeros64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { trailingZeros(jit, 64, reg(src), dest); }
void countPopulation64_rr(MacroAssembler *jit, GPRReg src, GPRReg dest) { population(jit, 64, reg(src), dest); }
void countPopulation64_mr(MacroAssembler *jit, Address src, GPRReg dest) { population(jit, 64, memory(src), dest); }
void byteSwap32_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_bswap_r(jit, 32, dest); }
void byteSwap64_r(MacroAssembler *jit, GPRReg dest) { X86Assembler_bswap_r(jit, 64, dest); }

void byteSwap16_r(MacroAssembler *jit, GPRReg dest)
{
    X86Assembler_shift_i8r(jit, GROUP2_OP_ROL, 16, 8, dest);
    zeroExtend16To32_rr(jit, dest, dest);
}

Jump branchAdd32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    add32_rr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd32_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest)
{
    X86Assembler_group1_ir(jit, GROUP1_OP_ADD, 32, (int32_t)imm.value, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        if (src != dest || jit->allowScratch) {
            if (src == dest) {
                move_rr(jit, src, scratchRegister);
                src = scratchRegister;
            }
            loadXorBlindedConstant(jit, imm, dest);
            return branchAdd32_crr(jit, cond, src, dest);
        }
        imm = shiftedByNops(jit, imm);
    }
    moveSame(jit, 32, src, dest);
    return branchAdd32_cir(jit, cond, imm, dest);
}

Jump branchAdd32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest)
{
    add32_mr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd32_cim(MacroAssembler *jit, ResultCondition cond, Imm imm, Address dest)
{
    add32_im(jit, imm, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd32_crm(MacroAssembler *jit, ResultCondition cond, GPRReg src, Address dest)
{
    add32_rm(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (src1 == dest)
        return branchAdd32_crr(jit, cond, src2, dest);
    moveSame(jit, 32, src2, dest);
    return branchAdd32_crr(jit, cond, src1, dest);
}

Jump branchAdd32_cmrr(MacroAssembler *jit, ResultCondition cond, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        return branchAdd32_cmr(jit, cond, op1, dest);
    if (op1.base == dest) {
        loadWidth(jit, 32, op1, dest);
        return branchAdd32_crr(jit, cond, op2, dest);
    }
    copyWhole(jit, 32, op2, dest);
    return branchAdd32_cmr(jit, cond, op1, dest);
}

Jump branchAdd32_crmr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, Address src2, GPRReg dest) { return branchAdd32_cmrr(jit, cond, src2, src1, dest); }

Jump branchAdd64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    add64_rr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd64_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest)
{
    X86Assembler_group1_ir(jit, GROUP1_OP_ADD, 64, (int32_t)imm.value, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    moveSame(jit, 64, src, dest);
    return branchAdd64_cir(jit, cond, imm, dest);
}

Jump branchAdd64_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest)
{
    add64_mr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchAdd64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (src1 == dest)
        return branchAdd64_crr(jit, cond, src2, dest);
    moveSame(jit, 64, src2, dest);
    return branchAdd64_crr(jit, cond, src1, dest);
}

Jump branchAdd64_cmrr(MacroAssembler *jit, ResultCondition cond, Address op1, GPRReg op2, GPRReg dest)
{
    if (op2 == dest)
        return branchAdd64_cmr(jit, cond, op1, dest);
    if (op1.base == dest) {
        loadWidth(jit, 64, op1, dest);
        return branchAdd64_crr(jit, cond, op2, dest);
    }
    copyWhole(jit, 64, op2, dest);
    return branchAdd64_cmr(jit, cond, op1, dest);
}

Jump branchAdd64_crmr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, Address src2, GPRReg dest) { return branchAdd64_cmrr(jit, cond, src2, src1, dest); }

Jump branchSub32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    sub32_rr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub32_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest)
{
    X86Assembler_group1_ir(jit, GROUP1_OP_SUB, 32, (int32_t)imm.value, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm) && jit->allowScratch) {
        loadXorBlindedConstant(jit, imm, scratchRegister);
        return branchSub32_crrr(jit, cond, src, scratchRegister, dest);
    }
    moveSame(jit, 32, src, dest);
    return branchSub32_cir(jit, cond, imm, dest);
}

Jump branchSub32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest)
{
    sub32_mr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub32_cim(MacroAssembler *jit, ResultCondition cond, Imm imm, Address dest)
{
    sub32_im(jit, imm, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub32_crm(MacroAssembler *jit, ResultCondition cond, GPRReg src, Address dest)
{
    sub32_rm(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    assert(src1 == dest || src2 != dest);
    moveSame(jit, 32, src1, dest);
    return branchSub32_crr(jit, cond, src2, dest);
}

Jump branchSub64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    sub64_rr(jit, src, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub64_cir(MacroAssembler *jit, ResultCondition cond, Imm imm, GPRReg dest)
{
    X86Assembler_group1_ir(jit, GROUP1_OP_SUB, 64, (int32_t)imm.value, dest);
    FLAGS_JUMP(cond);
}

Jump branchSub64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    moveSame(jit, 64, src, dest);
    return branchSub64_cir(jit, cond, imm, dest);
}

Jump branchSub64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    assert(src1 == dest || src2 != dest);
    moveSame(jit, 64, src1, dest);
    return branchSub64_crr(jit, cond, src2, dest);
}

Jump branchAdd32_cia(MacroAssembler *jit, ResultCondition cond, Imm imm, AbsoluteAddress a) { return branchAdd32_cim(jit, cond, imm, materialize(jit, a)); }

static Jump branchAfterMultiply(MacroAssembler *jit, ResultCondition cond, uint32_t width, GPRReg dest)
{
    if (cond != Overflow)
        X86_instruction(jit, width == 64 ? X86_W : 0, 0x85, dest, reg(dest));
    FLAGS_JUMP(cond);
}

Jump branchMul32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    mul32_rr(jit, src, dest);
    return branchAfterMultiply(jit, cond, 32, dest);
}

Jump branchMul32_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (src1 == dest)
        return branchMul32_crr(jit, cond, src2, dest);
    moveSame(jit, 32, src2, dest);
    return branchMul32_crr(jit, cond, src1, dest);
}

Jump branchNeg32_cr(MacroAssembler *jit, ResultCondition cond, GPRReg dest)
{
    neg32_r(jit, dest);
    FLAGS_JUMP(cond);
}

Jump branchMul64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    mul64_rr(jit, src, dest);
    return branchAfterMultiply(jit, cond, 64, dest);
}

Jump branchMul64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg src1, GPRReg src2, GPRReg dest)
{
    if (src1 == dest)
        return branchMul64_crr(jit, cond, src2, dest);
    moveSame(jit, 64, src2, dest);
    return branchMul64_crr(jit, cond, src1, dest);
}

Jump branchNeg64_cr(MacroAssembler *jit, ResultCondition cond, GPRReg dest)
{
    neg64_r(jit, dest);
    FLAGS_JUMP(cond);
}

Jump branchMul32_cmr(MacroAssembler *jit, ResultCondition cond, Address src, GPRReg dest)
{
    mul32_mr(jit, src, dest);
    return branchAfterMultiply(jit, cond, 32, dest);
}

Jump branchMul32_crir(MacroAssembler *jit, ResultCondition cond, GPRReg src, Imm imm, GPRReg dest)
{
    if (BLIND(32, imm)) {
        if (src != dest || jit->allowScratch) {
            if (src == dest) {
                move_rr(jit, src, scratchRegister);
                src = scratchRegister;
            }
            loadXorBlindedConstant(jit, imm, dest);
            return branchMul32_crr(jit, cond, src, dest);
        }
        imm = shiftedByNops(jit, imm);
    }
    mul32_irr(jit, imm, src, dest);
    return branchAfterMultiply(jit, cond, 32, dest);
}

Jump branchOr32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg src, GPRReg dest)
{
    or32_rr(jit, src, dest);
    FLAGS_JUMP(cond);
}

static Jump branchOnBit(MacroAssembler *jit, ResultCondition cond)
{
    assert(cond == Zero || cond == NonZero);
    return branch(jit, cond == NonZero ? ConditionB : ConditionAE);
}

Jump branchTestBit32_cri(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm bit)
{
    X86Assembler_bt_i8(jit, 32, (int32_t)((uint32_t)bit.value % 32), reg(value));
    return branchOnBit(jit, cond);
}

Jump branchTestBit32_cmi(MacroAssembler *jit, ResultCondition cond, Address value, Imm bit)
{
    X86Assembler_bt_i8(jit, 32, (int32_t)((uint32_t)bit.value % 32), memory(value));
    return branchOnBit(jit, cond);
}

Jump branchTestBit32_crr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg bit)
{
    X86Assembler_bt_rr(jit, 32, bit, value);
    return branchOnBit(jit, cond);
}

Jump branchTestBit64_cri(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm bit)
{
    X86Assembler_bt_i8(jit, 64, (int32_t)((uint32_t)bit.value % 64), reg(value));
    return branchOnBit(jit, cond);
}

Jump branchTestBit64_cmi(MacroAssembler *jit, ResultCondition cond, Address value, Imm bit)
{
    X86Assembler_bt_i8(jit, 64, (int32_t)((uint32_t)bit.value % 64), memory(value));
    return branchOnBit(jit, cond);
}

Jump branchTestBit64_crr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg bit)
{
    X86Assembler_bt_rr(jit, 64, bit, value);
    return branchOnBit(jit, cond);
}

Jump branch8_cai(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, Imm right) { return branch8_cmi(jit, cond, materialize(jit, left), right); }
Jump branch16_cai(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, Imm right) { return branch16_cmi(jit, cond, materialize(jit, left), right); }
Jump branchTest8_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask) { return branchTest8_cmi(jit, cond, materialize(jit, a), mask); }
Jump branchTest16_cai(MacroAssembler *jit, ResultCondition cond, AbsoluteAddress a, Imm mask) { return branchTest16_cmi(jit, cond, materialize(jit, a), mask); }
Jump branch64_car(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right) { return branch64_cmr(jit, cond, materialize(jit, left), right); }

Jump branch32_car(MacroAssembler *jit, RelationalCondition cond, AbsoluteAddress left, GPRReg right)
{
    GPRReg temp = (GPRReg)scratch(jit);
    load32_ar(jit, left, temp);
    return branch32_crr(jit, cond, temp, right);
}

Jump branch64_cmm(MacroAssembler *jit, RelationalCondition cond, Address left, Address right)
{
    GPRReg temp = (GPRReg)scratch(jit);
    load64_mr(jit, right, temp);
    return branch64_cmr(jit, cond, left, temp);
}

Jump branchPtrWithPatch_cri(MacroAssembler *jit, RelationalCondition cond, GPRReg left, DataLabelPtr *label, uint64_t initial)
{
    GPRReg temp = (GPRReg)scratch(jit);
    *label = MacroAssembler_moveWithPatch(jit, initial, temp);
    return branch64_crr(jit, cond, left, temp);
}

Jump branchPtrWithPatch_cmi(MacroAssembler *jit, RelationalCondition cond, Address left, DataLabelPtr *label, uint64_t initial)
{
    GPRReg temp = (GPRReg)scratch(jit);
    *label = MacroAssembler_moveWithPatch(jit, initial, temp);
    return branch64_cmr(jit, cond, left, temp);
}

void test32_cmir(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest)
{
    test32MemoryFlags(jit, cond, a, (int32_t)mask.value);
    set32(jit, result(cond), dest);
}

void test8_cmir(MacroAssembler *jit, ResultCondition cond, Address a, Imm mask, GPRReg dest)
{
    testByteFlags(jit, memory(a), (int32_t)mask.value);
    set32(jit, result(cond), dest);
}

void test64_crrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg dest)
{
    X86Assembler_testq_rr(jit, value, mask);
    set32(jit, result(cond), dest);
}

void test64_crir(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg dest)
{
    test64Flags(jit, value, mask);
    set32(jit, result(cond), dest);
}

void compare8_cmir(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, GPRReg dest)
{
    X86Assembler_cmpb_im(jit, (int8_t)right.value, memory(left));
    set32(jit, relational(cond), dest);
}

void memoryFence(MacroAssembler *jit)
{
    X86Assembler_lock(jit);
    X86Assembler_group1_im(jit, GROUP1_OP_OR, 32, 0, X86_m(X86_esp, 0));
}

void storeFence(MacroAssembler *jit) { (void)jit; }
void loadFence(MacroAssembler *jit) { (void)jit; }

void xchg8_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 8, value, memory(a)); }
void atomicXchg8_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 8, value, memory(a)); }

void atomicXchgAdd8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 8, value, memory(a));
}

void atomicAdd8_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    add8_im(jit, imm, a);
}

void atomicAdd8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    add8_rm(jit, value, a);
}

void atomicSub8_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    sub8_im(jit, imm, a);
}

void atomicSub8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    sub8_rm(jit, value, a);
}

void atomicAnd8_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    and8_im(jit, imm, a);
}

void atomicAnd8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    and8_rm(jit, value, a);
}

void atomicOr8_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    or8_im(jit, imm, a);
}

void atomicOr8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    or8_rm(jit, value, a);
}

void atomicXor8_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    xor8_im(jit, imm, a);
}

void atomicXor8_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    xor8_rm(jit, value, a);
}

void atomicNeg8_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    neg8_m(jit, a);
}

void atomicNot8_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    not8_m(jit, a);
}

void xchg8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 8, value, indexed(a)); }
void atomicXchg8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 8, value, indexed(a)); }

void atomicXchgAdd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 8, value, indexed(a));
}

void atomicAdd8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    add8_ix(jit, imm, a);
}

void atomicAdd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    add8_rx(jit, value, a);
}

void atomicSub8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub8_ix(jit, imm, a);
}

void atomicSub8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub8_rx(jit, value, a);
}

void atomicAnd8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    and8_ix(jit, imm, a);
}

void atomicAnd8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    and8_rx(jit, value, a);
}

void atomicOr8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    or8_ix(jit, imm, a);
}

void atomicOr8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    or8_rx(jit, value, a);
}

void atomicXor8_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor8_ix(jit, imm, a);
}

void atomicXor8_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor8_rx(jit, value, a);
}

void atomicNeg8_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    neg8_x(jit, a);
}

void atomicNot8_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    not8_x(jit, a);
}

void xchg16_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 16, value, memory(a)); }
void atomicXchg16_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 16, value, memory(a)); }

void atomicXchgAdd16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 16, value, memory(a));
}

void atomicAdd16_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    add16_im(jit, imm, a);
}

void atomicAdd16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    add16_rm(jit, value, a);
}

void atomicSub16_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    sub16_im(jit, imm, a);
}

void atomicSub16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    sub16_rm(jit, value, a);
}

void atomicAnd16_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    and16_im(jit, imm, a);
}

void atomicAnd16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    and16_rm(jit, value, a);
}

void atomicOr16_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    or16_im(jit, imm, a);
}

void atomicOr16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    or16_rm(jit, value, a);
}

void atomicXor16_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    xor16_im(jit, imm, a);
}

void atomicXor16_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    xor16_rm(jit, value, a);
}

void atomicNeg16_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    neg16_m(jit, a);
}

void atomicNot16_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    not16_m(jit, a);
}

void xchg16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 16, value, indexed(a)); }
void atomicXchg16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 16, value, indexed(a)); }

void atomicXchgAdd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 16, value, indexed(a));
}

void atomicAdd16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    add16_ix(jit, imm, a);
}

void atomicAdd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    add16_rx(jit, value, a);
}

void atomicSub16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub16_ix(jit, imm, a);
}

void atomicSub16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub16_rx(jit, value, a);
}

void atomicAnd16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    and16_ix(jit, imm, a);
}

void atomicAnd16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    and16_rx(jit, value, a);
}

void atomicOr16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    or16_ix(jit, imm, a);
}

void atomicOr16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    or16_rx(jit, value, a);
}

void atomicXor16_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor16_ix(jit, imm, a);
}

void atomicXor16_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor16_rx(jit, value, a);
}

void atomicNeg16_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    neg16_x(jit, a);
}

void atomicNot16_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    not16_x(jit, a);
}

void xchg32_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 32, value, memory(a)); }
void atomicXchg32_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 32, value, memory(a)); }

void atomicXchgAdd32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 32, value, memory(a));
}

void atomicAdd32_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    add32_im(jit, imm, a);
}

void atomicAdd32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    add32_rm(jit, value, a);
}

void atomicSub32_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    sub32_im(jit, imm, a);
}

void atomicSub32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    sub32_rm(jit, value, a);
}

void atomicAnd32_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_group1_im(jit, GROUP1_OP_AND, 32, (int32_t)imm.value, memory(a));
}

void atomicAnd32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    and32_rm(jit, value, a);
}

void atomicOr32_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    or32_im(jit, imm, a);
}

void atomicOr32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    or32_rm(jit, value, a);
}

void atomicXor32_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    xor32_im(jit, imm, a);
}

void atomicXor32_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    xor32_rm(jit, value, a);
}

void atomicNeg32_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    neg32_m(jit, a);
}

void atomicNot32_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    not32_m(jit, a);
}

void xchg32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 32, value, indexed(a)); }
void atomicXchg32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 32, value, indexed(a)); }

void atomicXchgAdd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 32, value, indexed(a));
}

void atomicAdd32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    add32_ix(jit, imm, a);
}

void atomicAdd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    add32_rx(jit, value, a);
}

void atomicSub32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub32_ix(jit, imm, a);
}

void atomicSub32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub32_rx(jit, value, a);
}

void atomicAnd32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_group1_im(jit, GROUP1_OP_AND, 32, (int32_t)imm.value, indexed(a));
}

void atomicAnd32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    and32_rx(jit, value, a);
}

void atomicOr32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    or32_ix(jit, imm, a);
}

void atomicOr32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    or32_rx(jit, value, a);
}

void atomicXor32_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor32_ix(jit, imm, a);
}

void atomicXor32_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor32_rx(jit, value, a);
}

void atomicNeg32_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    neg32_x(jit, a);
}

void atomicNot32_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    not32_x(jit, a);
}

void xchg64_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 64, value, memory(a)); }
void atomicXchg64_rm(MacroAssembler *jit, GPRReg value, Address a) { X86Assembler_xchg_rm(jit, 64, value, memory(a)); }

void atomicXchgAdd64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 64, value, memory(a));
}

void atomicAdd64_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    add64_im(jit, imm, a);
}

void atomicAdd64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    add64_rm(jit, value, a);
}

void atomicSub64_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    sub64_im(jit, imm, a);
}

void atomicSub64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    sub64_rm(jit, value, a);
}

void atomicAnd64_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    X86Assembler_group1_im(jit, GROUP1_OP_AND, 64, (int32_t)imm.value, memory(a));
}

void atomicAnd64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    and64_rm(jit, value, a);
}

void atomicOr64_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    or64_im(jit, imm, a);
}

void atomicOr64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    or64_rm(jit, value, a);
}

void atomicXor64_im(MacroAssembler *jit, Imm imm, Address a)
{
    X86Assembler_lock(jit);
    xor64_im(jit, imm, a);
}

void atomicXor64_rm(MacroAssembler *jit, GPRReg value, Address a)
{
    X86Assembler_lock(jit);
    xor64_rm(jit, value, a);
}

void atomicNeg64_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    neg64_m(jit, a);
}

void atomicNot64_m(MacroAssembler *jit, Address a)
{
    X86Assembler_lock(jit);
    not64_m(jit, a);
}

void xchg64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 64, value, indexed(a)); }
void atomicXchg64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a) { X86Assembler_xchg_rm(jit, 64, value, indexed(a)); }

void atomicXchgAdd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_xadd_rm(jit, 64, value, indexed(a));
}

void atomicAdd64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    add64_ix(jit, imm, a);
}

void atomicAdd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    add64_rx(jit, value, a);
}

void atomicSub64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub64_ix(jit, imm, a);
}

void atomicSub64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    sub64_rx(jit, value, a);
}

void atomicAnd64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    X86Assembler_group1_im(jit, GROUP1_OP_AND, 64, (int32_t)imm.value, indexed(a));
}

void atomicAnd64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    and64_rx(jit, value, a);
}

void atomicOr64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    or64_ix(jit, imm, a);
}

void atomicOr64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    or64_rx(jit, value, a);
}

void atomicXor64_ix(MacroAssembler *jit, Imm imm, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor64_ix(jit, imm, a);
}

void atomicXor64_rx(MacroAssembler *jit, GPRReg value, BaseIndex a)
{
    X86Assembler_lock(jit);
    xor64_rx(jit, value, a);
}

void atomicNeg64_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    neg64_x(jit, a);
}

void atomicNot64_x(MacroAssembler *jit, BaseIndex a)
{
    X86Assembler_lock(jit);
    not64_x(jit, a);
}

static uint8_t withSwappedRegister(uint8_t original, uint8_t left, uint8_t right) { return original == left ? right : original == right ? left : original; }

/// `lock cmpxchg` wants the expected value in eax: it changes places with it before and after, so the address and the new value are named anew.
static void compareAndSwap(MacroAssembler *jit, uint32_t width, GPRReg expectedAndResult, GPRReg newValue, X86Operand address)
{
    if (newValue == X86_eax && expectedAndResult != X86_eax) {
        GPRReg temp = (GPRReg)scratch(jit);
        move_rr(jit, newValue, temp);
        newValue = temp;
    } else
        newValue = withSwappedRegister(newValue, X86_eax, expectedAndResult);
    address.base = withSwappedRegister(address.base, X86_eax, expectedAndResult);
    if (address.kind == X86Operand_BaseIndex)
        address.index = withSwappedRegister(address.index, X86_eax, expectedAndResult);
    swap_rr(jit, expectedAndResult, X86_eax);
    X86Assembler_lock(jit);
    X86Assembler_cmpxchg_rm(jit, width, newValue, address);
    swap_rr(jit, expectedAndResult, X86_eax);
}

static X86Condition status(StatusCondition cond) { return cond == Success ? ConditionE : ConditionNE; }

void atomicStrongCAS8_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a) { compareAndSwap(jit, 8, expectedAndResult, newValue, memory(a)); }

void atomicStrongCAS8_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest)
{
    compareAndSwap(jit, 8, expectedAndResult, newValue, memory(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS8_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a)
{
    compareAndSwap(jit, 8, expectedAndResult, newValue, memory(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS8_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a) { compareAndSwap(jit, 8, expectedAndResult, newValue, indexed(a)); }

void atomicStrongCAS8_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest)
{
    compareAndSwap(jit, 8, expectedAndResult, newValue, indexed(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS8_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a)
{
    compareAndSwap(jit, 8, expectedAndResult, newValue, indexed(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS16_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a) { compareAndSwap(jit, 16, expectedAndResult, newValue, memory(a)); }

void atomicStrongCAS16_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest)
{
    compareAndSwap(jit, 16, expectedAndResult, newValue, memory(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS16_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a)
{
    compareAndSwap(jit, 16, expectedAndResult, newValue, memory(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS16_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a) { compareAndSwap(jit, 16, expectedAndResult, newValue, indexed(a)); }

void atomicStrongCAS16_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest)
{
    compareAndSwap(jit, 16, expectedAndResult, newValue, indexed(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS16_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a)
{
    compareAndSwap(jit, 16, expectedAndResult, newValue, indexed(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS32_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a) { compareAndSwap(jit, 32, expectedAndResult, newValue, memory(a)); }

void atomicStrongCAS32_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest)
{
    compareAndSwap(jit, 32, expectedAndResult, newValue, memory(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS32_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a)
{
    compareAndSwap(jit, 32, expectedAndResult, newValue, memory(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS32_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a) { compareAndSwap(jit, 32, expectedAndResult, newValue, indexed(a)); }

void atomicStrongCAS32_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest)
{
    compareAndSwap(jit, 32, expectedAndResult, newValue, indexed(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS32_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a)
{
    compareAndSwap(jit, 32, expectedAndResult, newValue, indexed(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS64_rrm(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, Address a) { compareAndSwap(jit, 64, expectedAndResult, newValue, memory(a)); }

void atomicStrongCAS64_crrmr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a, GPRReg dest)
{
    compareAndSwap(jit, 64, expectedAndResult, newValue, memory(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS64_crrm(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, Address a)
{
    compareAndSwap(jit, 64, expectedAndResult, newValue, memory(a));
    return branch(jit, status(cond));
}

void atomicStrongCAS64_rrx(MacroAssembler *jit, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a) { compareAndSwap(jit, 64, expectedAndResult, newValue, indexed(a)); }

void atomicStrongCAS64_crrxr(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a, GPRReg dest)
{
    compareAndSwap(jit, 64, expectedAndResult, newValue, indexed(a));
    set32(jit, status(cond), dest);
}

Jump branchAtomicStrongCAS64_crrx(MacroAssembler *jit, StatusCondition cond, GPRReg expectedAndResult, GPRReg newValue, BaseIndex a)
{
    compareAndSwap(jit, 64, expectedAndResult, newValue, indexed(a));
    return branch(jit, status(cond));
}

static RelationalCondition invertRelational(RelationalCondition cond)
{
    switch (cond) {
    case Equal: return NotEqual;
    case NotEqual: return Equal;
    case Above: return BelowOrEqual;
    case AboveOrEqual: return Below;
    case Below: return AboveOrEqual;
    case BelowOrEqual: return Above;
    case GreaterThan: return LessThanOrEqual;
    case GreaterThanOrEqual: return LessThan;
    case LessThan: return GreaterThanOrEqual;
    case LessThanOrEqual: return GreaterThan;
    }
    __builtin_unreachable();
}

static bool isInvertible(ResultCondition cond) { return cond != Carry && cond != Overflow; }

static ResultCondition invertResult(ResultCondition cond)
{
    switch (cond) {
    case Zero: return NonZero;
    case NonZero: return Zero;
    case Signed: return PositiveOrZero;
    case PositiveOrZero: return Signed;
    case Carry:
    case Overflow: break;
    }
    __builtin_trap();
}

static X86Condition invertCode(X86Condition cond) { return (X86Condition)(cond ^ 1); }

static void moveChosen(MacroAssembler *jit, X86Condition cond, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        move_rr(jit, elseCase, dest);
        elseCase = dest;
    }
    if (elseCase == dest)
        X86Assembler_cmovq_rr(jit, cond, thenCase, dest);
    else
        X86Assembler_cmovq_rr(jit, invertCode(cond), elseCase, dest);
}

static void moveChosenNumber(MacroAssembler *jit, X86Condition cond, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    if (elseCase == dest) {
        GPRReg temp = (GPRReg)scratch(jit);
        move32WithoutClobberingFlags_ir(jit, thenCase, temp);
        X86Assembler_cmovq_rr(jit, cond, temp, dest);
    } else {
        move32WithoutClobberingFlags_ir(jit, thenCase, dest);
        X86Assembler_cmovq_rr(jit, invertCode(cond), elseCase, dest);
    }
}

static X86Condition compareWithNumber(MacroAssembler *jit, uint32_t width, RelationalCondition cond, GPRReg left, Imm right)
{
    ResultCondition test;
    if (!(int32_t)right.value && commuteCompareToZeroIntoTest(cond, &test)) {
        X86_instruction(jit, width == 64 ? X86_W : 0, 0x85, left, reg(left));
        return result(test);
    }
    X86Assembler_group1_ir(jit, GROUP1_OP_CMP, width, (int32_t)right.value, left);
    return relational(cond);
}

void moveConditionally32_crrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg src, GPRReg dest)
{
    X86Assembler_cmpl_rr(jit, right, left);
    X86Assembler_cmovq_rr(jit, relational(cond), src, dest);
}

void moveConditionally32_crrrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    X86Assembler_cmpl_rr(jit, right, left);
    moveChosen(jit, relational(cond), thenCase, elseCase, dest);
}

void moveConditionally32_crirrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    moveChosen(jit, compareWithNumber(jit, 32, cond, left, right), thenCase, elseCase, dest);
}

void moveConditionallyTest32_crrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg src, GPRReg dest)
{
    X86Assembler_testl_rr(jit, value, mask);
    X86Assembler_cmovq_rr(jit, result(cond), src, dest);
}

void moveConditionallyTest32_crirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg src, GPRReg dest)
{
    test32Flags(jit, cond, value, (int32_t)mask.value);
    X86Assembler_cmovq_rr(jit, result(cond), src, dest);
}

void moveConditionallyTest32_crrrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    X86Assembler_testl_rr(jit, mask, value);
    moveChosen(jit, result(cond), thenCase, elseCase, dest);
}

void moveConditionallyTest32_crirrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    test32Flags(jit, cond, value, (int32_t)mask.value);
    moveChosen(jit, result(cond), thenCase, elseCase, dest);
}

void moveConditionally64_crrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg src, GPRReg dest)
{
    X86Assembler_cmpq_rr(jit, right, left);
    X86Assembler_cmovq_rr(jit, relational(cond), src, dest);
}

void moveConditionally64_crrrrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    X86Assembler_cmpq_rr(jit, right, left);
    moveChosen(jit, relational(cond), thenCase, elseCase, dest);
}

void moveConditionally64_crirrr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    moveChosen(jit, compareWithNumber(jit, 64, cond, left, right), thenCase, elseCase, dest);
}

void moveConditionallyTest64_crrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg src, GPRReg dest)
{
    X86Assembler_testq_rr(jit, value, mask);
    X86Assembler_cmovq_rr(jit, result(cond), src, dest);
}

void moveConditionallyTest64_crirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg src, GPRReg dest)
{
    test64Flags(jit, value, mask);
    X86Assembler_cmovq_rr(jit, result(cond), src, dest);
}

void moveConditionallyTest64_crrrrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    X86Assembler_testq_rr(jit, mask, value);
    moveChosen(jit, result(cond), thenCase, elseCase, dest);
}

void moveConditionallyTest64_crirrr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    test64Flags(jit, value, mask);
    moveChosen(jit, result(cond), thenCase, elseCase, dest);
}

void moveConditionally32_criirr(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    moveChosenNumber(jit, compareWithNumber(jit, 32, cond, left, right), thenCase, elseCase, dest);
}

void moveConditionallyTest32_crrirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    X86Assembler_testl_rr(jit, mask, value);
    moveChosenNumber(jit, result(cond), thenCase, elseCase, dest);
}

void moveConditionallyTest32_criirr(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, Imm thenCase, GPRReg elseCase, GPRReg dest)
{
    assert(isInvertible(cond));
    test32Flags(jit, cond, value, (int32_t)mask.value);
    moveChosenNumber(jit, result(cond), thenCase, elseCase, dest);
}

void moveDoubleConditionally32_crrfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_crr(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally32_crifff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_cri(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally32_cmifff(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_cmi(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally32_crmfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_crm(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally32_cmrfff(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_cmr(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally32_cxifff(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch32_cxi(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_crrfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_crr(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_crifff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_cri(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_crmfff(MacroAssembler *jit, RelationalCondition cond, GPRReg left, Address right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_crm(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_cmrfff(MacroAssembler *jit, RelationalCondition cond, Address left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_cmr(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_cmifff(MacroAssembler *jit, RelationalCondition cond, Address left, Imm right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_cmi(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionally64_cxrfff(MacroAssembler *jit, RelationalCondition cond, BaseIndex left, GPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        moveDouble_ff(jit, elseCase, dest);
        elseCase = dest;
    }
    Jump skip = branch64_cxr(jit, elseCase == dest ? invertRelational(cond) : cond, left, right);
    moveDouble_ff(jit, elseCase == dest ? thenCase : elseCase, dest);
    Jump_link(jit, skip);
}

void moveDoubleConditionallyTest32_crrfff(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest32_crr(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest32_crr(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest32_crr(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest32_crifff(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest32_cri(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest32_cri(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest32_cri(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest32_cmifff(MacroAssembler *jit, ResultCondition cond, Address value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest32_cmi(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest32_cmi(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest32_cmi(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest32_cxifff(MacroAssembler *jit, ResultCondition cond, BaseIndex value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest32_cxi(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest32_cxi(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest32_cxi(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest64_crrfff(MacroAssembler *jit, ResultCondition cond, GPRReg value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest64_crr(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest64_crr(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest64_crr(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest64_crifff(MacroAssembler *jit, ResultCondition cond, GPRReg value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest64_cri(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest64_cri(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest64_cri(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest64_cmifff(MacroAssembler *jit, ResultCondition cond, Address value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest64_cmi(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest64_cmi(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest64_cmi(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest64_cmrfff(MacroAssembler *jit, ResultCondition cond, Address value, GPRReg mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest64_cmr(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest64_cmr(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest64_cmr(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void moveDoubleConditionallyTest64_cxifff(MacroAssembler *jit, ResultCondition cond, BaseIndex value, Imm mask, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest && isInvertible(cond)) {
        Jump falseCase = branchTest64_cxi(jit, invertResult(cond), value, mask);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    if (thenCase == dest) {
        Jump trueCase = branchTest64_cxi(jit, cond, value, mask);
        moveDouble_ff(jit, elseCase, dest);
        Jump_link(jit, trueCase);
        return;
    }
    Jump trueCase = branchTest64_cxi(jit, cond, value, mask);
    moveDouble_ff(jit, elseCase, dest);
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

typedef struct FloatingCondition { X86Condition code; bool invert, special; } FloatingCondition;

static FloatingCondition floating(DoubleCondition cond)
{
    switch (cond) {
    case DoubleEqualAndOrdered: return (FloatingCondition){ ConditionE, false, true };
    case DoubleNotEqualAndOrdered: return (FloatingCondition){ ConditionNE, false, false };
    case DoubleGreaterThanAndOrdered: return (FloatingCondition){ ConditionA, false, false };
    case DoubleGreaterThanOrEqualAndOrdered: return (FloatingCondition){ ConditionAE, false, false };
    case DoubleLessThanAndOrdered: return (FloatingCondition){ ConditionA, true, false };
    case DoubleLessThanOrEqualAndOrdered: return (FloatingCondition){ ConditionAE, true, false };
    case DoubleEqualOrUnordered: return (FloatingCondition){ ConditionE, false, false };
    case DoubleNotEqualOrUnordered: return (FloatingCondition){ ConditionNE, false, true };
    case DoubleGreaterThanOrUnordered: return (FloatingCondition){ ConditionB, true, false };
    case DoubleGreaterThanOrEqualOrUnordered: return (FloatingCondition){ ConditionBE, true, false };
    case DoubleLessThanOrUnordered: return (FloatingCondition){ ConditionB, false, false };
    case DoubleLessThanOrEqualOrUnordered: return (FloatingCondition){ ConditionBE, false, false };
    }
    __builtin_unreachable();
}

static DoubleCondition invertDouble(DoubleCondition cond)
{
    switch (cond) {
    case DoubleEqualAndOrdered: return DoubleNotEqualOrUnordered;
    case DoubleNotEqualAndOrdered: return DoubleEqualOrUnordered;
    case DoubleGreaterThanAndOrdered: return DoubleLessThanOrEqualOrUnordered;
    case DoubleGreaterThanOrEqualAndOrdered: return DoubleLessThanOrUnordered;
    case DoubleLessThanAndOrdered: return DoubleGreaterThanOrEqualOrUnordered;
    case DoubleLessThanOrEqualAndOrdered: return DoubleGreaterThanOrUnordered;
    case DoubleEqualOrUnordered: return DoubleNotEqualAndOrdered;
    case DoubleNotEqualOrUnordered: return DoubleEqualAndOrdered;
    case DoubleGreaterThanOrUnordered: return DoubleLessThanOrEqualAndOrdered;
    case DoubleGreaterThanOrEqualOrUnordered: return DoubleLessThanAndOrdered;
    case DoubleLessThanOrUnordered: return DoubleGreaterThanOrEqualAndOrdered;
    case DoubleLessThanOrEqualOrUnordered: return DoubleGreaterThanAndOrdered;
    }
    __builtin_unreachable();
}

static X86Operand freg(FPRReg f) { return X86_r(xmm(f)); }

static void loadFloating(MacroAssembler *jit, bool isDouble, X86Operand a, FPRReg dest)
{
    if (isDouble)
        X86Assembler_movsd_mr(jit, supportsAVX(), a, xmm(dest));
    else
        X86Assembler_movss_mr(jit, supportsAVX(), a, xmm(dest));
}

/// dest = op1 op op2 where the order does not matter; `op1` may lie in memory.
static void commutative(MacroAssembler *jit, uint32_t pp, X86FloatingOpcode op, X86Operand op1, FPRReg op2, FPRReg dest)
{
    if (supportsAVX()) {
        X86Assembler_vex3(jit, pp, false, op, true, xmm(op2), op1, xmm(dest));
        return;
    }
    if (op1.kind == X86Operand_Register) {
        if (op1.base == xmm(dest)) {
            X86Assembler_sse2(jit, pp, false, op, freg(op2), xmm(dest));
            return;
        }
        moveDouble_ff(jit, op2, dest);
        X86Assembler_sse2(jit, pp, false, op, op1, xmm(dest));
        return;
    }
    if (op2 == dest) {
        X86Assembler_sse2(jit, pp, false, op, op1, xmm(dest));
        return;
    }
    loadFloating(jit, pp == X86_PF2, op1, dest);
    X86Assembler_sse2(jit, pp, false, op, freg(op2), xmm(dest));
}

/// dest = op1 op op2 where the order matters; `op2` may lie in memory.
static void ordered(MacroAssembler *jit, uint32_t pp, X86FloatingOpcode op, FPRReg op1, X86Operand op2, FPRReg dest)
{
    if (supportsAVX()) {
        X86Assembler_vex3(jit, pp, false, op, false, xmm(op1), op2, xmm(dest));
        return;
    }
    if (op2.kind == X86Operand_Register && op1 != dest && op2.base == xmm(dest)) {
        (void)scratch(jit);
        moveDouble_ff(jit, dest, fpTempRegister);
        op2 = freg(fpTempRegister);
    }
    moveDouble_ff(jit, op1, dest);
    X86Assembler_sse2(jit, pp, false, op, op2, xmm(dest));
}

/// dest = op(src). The AVX form keeps the upper half of dest, as the SSE form does.
static void unary(MacroAssembler *jit, uint32_t pp, bool w, X86FloatingOpcode op, X86Operand src, FPRReg dest)
{
    if (supportsAVX())
        X86Assembler_vex3(jit, pp, w, op, false, xmm(dest), src, xmm(dest));
    else
        X86Assembler_sse2(jit, pp, w, op, src, xmm(dest));
}

static void bitwise(MacroAssembler *jit, X86FloatingOpcode op, FPRReg src1, FPRReg src2, FPRReg dest)
{
    if (supportsAVX()) {
        X86Assembler_vex3(jit, 0, false, op, true, xmm(src1), freg(src2), xmm(dest));
        return;
    }
    if (src1 == dest) {
        X86Assembler_sse2(jit, 0, false, op, freg(src2), xmm(dest));
        return;
    }
    moveDouble_ff(jit, src2, dest);
    X86Assembler_sse2(jit, 0, false, op, freg(src1), xmm(dest));
}

static void truncateFloating(MacroAssembler *jit, uint32_t pp, bool w, FPRReg src, GPRReg dest)
{
    if (supportsAVX())
        X86Assembler_vex3(jit, pp, w, OP2_CVTT2SI, false, 0, freg(src), dest);
    else
        X86Assembler_sse2(jit, pp, w, OP2_CVTT2SI, freg(src), dest);
}

static void compareFloating(MacroAssembler *jit, bool isDouble, FPRReg first, FPRReg second)
{
    uint32_t pp = isDouble ? X86_P66 : 0;
    if (supportsAVX())
        X86Assembler_vex3(jit, pp, false, OP2_UCOMIS, false, 0, freg(first), xmm(second));
    else
        X86Assembler_sse2(jit, pp, false, OP2_UCOMIS, freg(first), xmm(second));
}

static FloatingCondition compareInOrder(MacroAssembler *jit, bool isDouble, DoubleCondition cond, FPRReg left, FPRReg right)
{
    FloatingCondition c = floating(cond);
    if (c.invert)
        compareFloating(jit, isDouble, left, right);
    else
        compareFloating(jit, isDouble, right, left);
    return c;
}

static Jump jumpAfterFloatingPointCompare(MacroAssembler *jit, DoubleCondition cond, FloatingCondition c, bool same)
{
    if (cond == DoubleEqualAndOrdered) {
        if (same)
            return branch(jit, ConditionNP);
        Jump isUnordered = branch(jit, ConditionP);
        Jump equal = branch(jit, ConditionE);
        Jump_link(jit, isUnordered);
        return equal;
    }
    if (cond == DoubleNotEqualOrUnordered) {
        if (same)
            return branch(jit, ConditionP);
        Jump isUnordered = branch(jit, ConditionP);
        Jump isEqual = branch(jit, ConditionE);
        Jump_link(jit, isUnordered);
        Jump differs = MacroAssembler_jump(jit);
        Jump_link(jit, isEqual);
        return differs;
    }
    assert(!c.special);
    return branch(jit, c.code);
}

static void setAfterFloatingPointCompare(MacroAssembler *jit, bool isDouble, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest)
{
    FloatingCondition c = floating(cond);
    if (!c.special) {
        compareInOrder(jit, isDouble, cond, left, right);
        set32(jit, c.code, dest);
        return;
    }
    bool equal = cond == DoubleEqualAndOrdered;
    if (left == right) {
        compareFloating(jit, isDouble, right, left);
        set32(jit, equal ? ConditionNP : ConditionP, dest);
        return;
    }
    move32_ir(jit, TrustedImm(!equal), dest);
    compareFloating(jit, isDouble, right, left);
    Jump isUnordered = branch(jit, ConditionP);
    set32(jit, equal ? ConditionE : ConditionNE, dest);
    Jump_link(jit, isUnordered);
}

static void moveAfterFloatingPointCompare(MacroAssembler *jit, DoubleCondition cond, FloatingCondition c, bool same, GPRReg src, GPRReg dest)
{
    if (cond == DoubleEqualAndOrdered) {
        if (same) {
            X86Assembler_cmovq_rr(jit, ConditionNP, src, dest);
            return;
        }
        Jump isUnordered = branch(jit, ConditionP);
        X86Assembler_cmovq_rr(jit, ConditionE, src, dest);
        Jump_link(jit, isUnordered);
        return;
    }
    if (cond == DoubleNotEqualOrUnordered) {
        X86Assembler_cmovq_rr(jit, ConditionP, src, dest);
        if (!same)
            X86Assembler_cmovq_rr(jit, ConditionNE, src, dest);
        return;
    }
    assert(!c.special);
    X86Assembler_cmovq_rr(jit, c.code, src, dest);
}

Jump branchDouble_cff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right)
{
    FloatingCondition c = compareInOrder(jit, true, cond, left, right);
    return jumpAfterFloatingPointCompare(jit, cond, c, left == right);
}

void compareDouble_cffr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest) { setAfterFloatingPointCompare(jit, true, cond, left, right, dest); }

void moveConditionallyDouble_cffrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg src, GPRReg dest)
{
    FloatingCondition c = compareInOrder(jit, true, cond, left, right);
    moveAfterFloatingPointCompare(jit, cond, c, left == right, src, dest);
}

void moveConditionallyDouble_cffrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        move_rr(jit, elseCase, dest);
        elseCase = dest;
    }
    if (elseCase == dest)
        moveConditionallyDouble_cffrr(jit, cond, left, right, thenCase, dest);
    else
        moveConditionallyDouble_cffrr(jit, invertDouble(cond), left, right, elseCase, dest);
}

void moveDoubleConditionallyDouble_cfffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest) {
        Jump falseCase = branchDouble_cff(jit, invertDouble(cond), left, right);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    Jump trueCase = branchDouble_cff(jit, cond, left, right);
    moveDouble_ff(jit, elseCase, dest);
    if (thenCase == dest) {
        Jump_link(jit, trueCase);
        return;
    }
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

Jump branchFloat_cff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right)
{
    FloatingCondition c = compareInOrder(jit, false, cond, left, right);
    return jumpAfterFloatingPointCompare(jit, cond, c, left == right);
}

void compareFloat_cffr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg dest) { setAfterFloatingPointCompare(jit, false, cond, left, right, dest); }

void moveConditionallyFloat_cffrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg src, GPRReg dest)
{
    FloatingCondition c = compareInOrder(jit, false, cond, left, right);
    moveAfterFloatingPointCompare(jit, cond, c, left == right, src, dest);
}

void moveConditionallyFloat_cffrrr(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, GPRReg thenCase, GPRReg elseCase, GPRReg dest)
{
    if (thenCase != dest && elseCase != dest) {
        move_rr(jit, elseCase, dest);
        elseCase = dest;
    }
    if (elseCase == dest)
        moveConditionallyFloat_cffrr(jit, cond, left, right, thenCase, dest);
    else
        moveConditionallyFloat_cffrr(jit, invertDouble(cond), left, right, elseCase, dest);
}

void moveDoubleConditionallyFloat_cfffff(MacroAssembler *jit, DoubleCondition cond, FPRReg left, FPRReg right, FPRReg thenCase, FPRReg elseCase, FPRReg dest)
{
    if (elseCase == dest) {
        Jump falseCase = branchFloat_cff(jit, invertDouble(cond), left, right);
        moveDouble_ff(jit, thenCase, dest);
        Jump_link(jit, falseCase);
        return;
    }
    Jump trueCase = branchFloat_cff(jit, cond, left, right);
    moveDouble_ff(jit, elseCase, dest);
    if (thenCase == dest) {
        Jump_link(jit, trueCase);
        return;
    }
    Jump falseCase = MacroAssembler_jump(jit);
    Jump_link(jit, trueCase);
    moveDouble_ff(jit, thenCase, dest);
    Jump_link(jit, falseCase);
}

void addDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, freg(op1), op2, dest); }
void addDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, freg(src), dest, dest); }
void addDouble_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, memory(op1), op2, dest); }
void addDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, memory(op2), op1, dest); }
void addDouble_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, indexed(op1), op2, dest); }
void addDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { commutative(jit, X86_PF2, OP2_ADD, memory(src), dest, dest); }
void mulDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, freg(op1), op2, dest); }
void mulDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, freg(src), dest, dest); }
void mulDouble_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, memory(op1), op2, dest); }
void mulDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, memory(op2), op1, dest); }
void mulDouble_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, indexed(op1), op2, dest); }
void mulDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { commutative(jit, X86_PF2, OP2_MUL, memory(src), dest, dest); }
void subDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { ordered(jit, X86_PF2, OP2_SUB, op1, freg(op2), dest); }
void subDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { ordered(jit, X86_PF2, OP2_SUB, dest, freg(src), dest); }
void subDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { ordered(jit, X86_PF2, OP2_SUB, dest, memory(src), dest); }
void subDouble_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { ordered(jit, X86_PF2, OP2_SUB, op1, memory(op2), dest); }
void subDouble_fxf(MacroAssembler *jit, FPRReg op1, BaseIndex op2, FPRReg dest) { ordered(jit, X86_PF2, OP2_SUB, op1, indexed(op2), dest); }
void divDouble_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { ordered(jit, X86_PF2, OP2_DIV, op1, freg(op2), dest); }
void divDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { ordered(jit, X86_PF2, OP2_DIV, dest, freg(src), dest); }
void divDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { ordered(jit, X86_PF2, OP2_DIV, dest, memory(src), dest); }
void add64_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest)
{
    if (supportsAVX()) {
        X86Assembler_vex3(jit, X86_P66, false, OP2_PADDQ, true, xmm(left), freg(right), xmm(dest));
        return;
    }
    if (right == dest)
        right = left;
    else
        moveDouble_ff(jit, left, dest);
    X86Assembler_sse2(jit, X86_P66, false, OP2_PADDQ, freg(right), xmm(dest));
}
void sub64_fff(MacroAssembler *jit, FPRReg left, FPRReg right, FPRReg dest)
{
    if (supportsAVX()) {
        X86Assembler_vex3(jit, X86_P66, false, OP2_PSUBQ, false, xmm(left), freg(right), xmm(dest));
        return;
    }
    if (dest != left) {
        if (dest == right) {
            moveDouble_ff(jit, right, fpTempRegister);
            right = fpTempRegister;
        }
        moveDouble_ff(jit, left, dest);
    }
    X86Assembler_sse2(jit, X86_P66, false, OP2_PSUBQ, freg(right), xmm(dest));
}
void andDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_AND, src1, src2, dest); }
void andDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_AND, dest, src, dest); }
void orDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_OR, src1, src2, dest); }
void orDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_OR, dest, src, dest); }
void xorDouble_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_XOR, src1, src2, dest); }
void xorDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_XOR, dest, src, dest); }
void sqrtDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_SQRT, freg(src), dest); }
void sqrtDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_SQRT, memory(src), dest); }
void roundTowardNearestIntDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 0, freg(src), xmm(dest)); }
void floorDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 1, freg(src), xmm(dest)); }
void floorDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 1, memory(src), xmm(dest)); }
void ceilDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 2, freg(src), xmm(dest)); }
void ceilDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 2, memory(src), xmm(dest)); }
void truncDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 3, freg(src), xmm(dest)); }
void truncDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 3, memory(src), xmm(dest)); }
void roundTowardZeroDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 3, freg(src), xmm(dest)); }
void roundTowardZeroDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), true, 3, memory(src), xmm(dest)); }
void convertInt32ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_CVTSI2, reg(src), dest); }
void convertInt32ToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_CVTSI2, memory(src), dest); }
void truncateDoubleToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF2, false, src, dest); }
void convertInt64ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { unary(jit, X86_PF2, true, OP2_CVTSI2, reg(src), dest); }
void convertInt64ToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF2, true, OP2_CVTSI2, memory(src), dest); }
void truncateDoubleToInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF2, true, src, dest); }
void truncateDoubleToUint32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF2, true, src, dest); }

void convertUInt32ToDouble_rf(MacroAssembler *jit, GPRReg src, FPRReg dest)
{
    GPRReg temp = (GPRReg)scratch(jit);
    zeroExtend32ToWord_rr(jit, src, temp);
    convertInt64ToDouble_rf(jit, temp, dest);
}

void convertUInt64ToDouble_rfr(MacroAssembler *jit, GPRReg src, FPRReg dest, GPRReg temp)
{
    GPRReg temp2 = (GPRReg)scratch(jit);
    X86Assembler_testq_rr(jit, src, src);
    Jump signBitSet = branch(jit, ConditionS);
    convertInt64ToDouble_rf(jit, src, dest);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, signBitSet);
    move_rr(jit, src, temp);
    move_rr(jit, src, temp2);
    X86Assembler_shift_i8r(jit, GROUP2_OP_SHR, 64, 1, temp);
    X86Assembler_group1_ir(jit, GROUP1_OP_AND, 64, 1, temp2);
    or64_rr(jit, temp, temp2);
    convertInt64ToDouble_rf(jit, temp2, dest);
    addDouble_ff(jit, dest, dest);
    Jump_link(jit, done);
}

/// `int64Min` holds 2^63 in this width.
void truncateDoubleToUint64_frff(MacroAssembler *jit, FPRReg src, GPRReg dest, FPRReg temp, FPRReg int64Min)
{
    assert(temp != int64Min);
    Jump large = branchDouble_cff(jit, DoubleGreaterThanOrEqualAndOrdered, src, int64Min);
    truncateFloating(jit, X86_PF2, true, src, dest);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, large);
    subDouble_fff(jit, src, int64Min, temp);
    truncateFloating(jit, X86_PF2, true, temp, dest);
    GPRReg bit = (GPRReg)scratch(jit);
    X86Assembler_movq_i64r(jit, INT64_MIN, bit);
    or64_rr(jit, bit, dest);
    Jump_link(jit, done);
}

void addFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, freg(op1), op2, dest); }
void addFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, freg(src), dest, dest); }
void addFloat_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, memory(op1), op2, dest); }
void addFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, memory(op2), op1, dest); }
void addFloat_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, indexed(op1), op2, dest); }
void addFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { commutative(jit, X86_PF3, OP2_ADD, memory(src), dest, dest); }
void mulFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, freg(op1), op2, dest); }
void mulFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, freg(src), dest, dest); }
void mulFloat_mff(MacroAssembler *jit, Address op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, memory(op1), op2, dest); }
void mulFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, memory(op2), op1, dest); }
void mulFloat_xff(MacroAssembler *jit, BaseIndex op1, FPRReg op2, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, indexed(op1), op2, dest); }
void mulFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { commutative(jit, X86_PF3, OP2_MUL, memory(src), dest, dest); }
void subFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { ordered(jit, X86_PF3, OP2_SUB, op1, freg(op2), dest); }
void subFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { ordered(jit, X86_PF3, OP2_SUB, dest, freg(src), dest); }
void subFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { ordered(jit, X86_PF3, OP2_SUB, dest, memory(src), dest); }
void subFloat_fmf(MacroAssembler *jit, FPRReg op1, Address op2, FPRReg dest) { ordered(jit, X86_PF3, OP2_SUB, op1, memory(op2), dest); }
void subFloat_fxf(MacroAssembler *jit, FPRReg op1, BaseIndex op2, FPRReg dest) { ordered(jit, X86_PF3, OP2_SUB, op1, indexed(op2), dest); }
void divFloat_fff(MacroAssembler *jit, FPRReg op1, FPRReg op2, FPRReg dest) { ordered(jit, X86_PF3, OP2_DIV, op1, freg(op2), dest); }
void divFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { ordered(jit, X86_PF3, OP2_DIV, dest, freg(src), dest); }
void divFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { ordered(jit, X86_PF3, OP2_DIV, dest, memory(src), dest); }
void andFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_AND, src1, src2, dest); }
void andFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_AND, dest, src, dest); }
void orFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_OR, src1, src2, dest); }
void orFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_OR, dest, src, dest); }
void xorFloat_fff(MacroAssembler *jit, FPRReg src1, FPRReg src2, FPRReg dest) { bitwise(jit, OP2_XOR, src1, src2, dest); }
void xorFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { bitwise(jit, OP2_XOR, dest, src, dest); }
void sqrtFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_SQRT, freg(src), dest); }
void sqrtFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_SQRT, memory(src), dest); }
void roundTowardNearestIntFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 0, freg(src), xmm(dest)); }
void floorFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 1, freg(src), xmm(dest)); }
void floorFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 1, memory(src), xmm(dest)); }
void ceilFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 2, freg(src), xmm(dest)); }
void ceilFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 2, memory(src), xmm(dest)); }
void truncFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 3, freg(src), xmm(dest)); }
void truncFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 3, memory(src), xmm(dest)); }
void roundTowardZeroFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 3, freg(src), xmm(dest)); }
void roundTowardZeroFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { X86Assembler_round(jit, supportsAVX(), false, 3, memory(src), xmm(dest)); }
void convertInt32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_CVTSI2, reg(src), dest); }
void convertInt32ToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_CVTSI2, memory(src), dest); }
void truncateFloatToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF3, false, src, dest); }
void convertInt64ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { unary(jit, X86_PF3, true, OP2_CVTSI2, reg(src), dest); }
void convertInt64ToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF3, true, OP2_CVTSI2, memory(src), dest); }
void truncateFloatToInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF3, true, src, dest); }
void truncateFloatToUint32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { truncateFloating(jit, X86_PF3, true, src, dest); }

void convertUInt32ToFloat_rf(MacroAssembler *jit, GPRReg src, FPRReg dest)
{
    GPRReg temp = (GPRReg)scratch(jit);
    zeroExtend32ToWord_rr(jit, src, temp);
    convertInt64ToFloat_rf(jit, temp, dest);
}

void convertUInt64ToFloat_rfr(MacroAssembler *jit, GPRReg src, FPRReg dest, GPRReg temp)
{
    GPRReg temp2 = (GPRReg)scratch(jit);
    X86Assembler_testq_rr(jit, src, src);
    Jump signBitSet = branch(jit, ConditionS);
    convertInt64ToFloat_rf(jit, src, dest);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, signBitSet);
    move_rr(jit, src, temp);
    move_rr(jit, src, temp2);
    X86Assembler_shift_i8r(jit, GROUP2_OP_SHR, 64, 1, temp);
    X86Assembler_group1_ir(jit, GROUP1_OP_AND, 64, 1, temp2);
    or64_rr(jit, temp, temp2);
    convertInt64ToFloat_rf(jit, temp2, dest);
    addFloat_ff(jit, dest, dest);
    Jump_link(jit, done);
}

/// `int64Min` holds 2^63 in this width.
void truncateFloatToUint64_frff(MacroAssembler *jit, FPRReg src, GPRReg dest, FPRReg temp, FPRReg int64Min)
{
    assert(temp != int64Min);
    Jump large = branchFloat_cff(jit, DoubleGreaterThanOrEqualAndOrdered, src, int64Min);
    truncateFloating(jit, X86_PF3, true, src, dest);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, large);
    subFloat_fff(jit, src, int64Min, temp);
    truncateFloating(jit, X86_PF3, true, temp, dest);
    GPRReg bit = (GPRReg)scratch(jit);
    X86Assembler_movq_i64r(jit, INT64_MIN, bit);
    or64_rr(jit, bit, dest);
    Jump_link(jit, done);
}

void convertDoubleToFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_CVTS2S, freg(src), dest); }
void convertDoubleToFloat_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF2, false, OP2_CVTS2S, memory(src), dest); }
void convertFloatToDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_CVTS2S, freg(src), dest); }
void convertFloatToDouble_mf(MacroAssembler *jit, Address src, FPRReg dest) { unary(jit, X86_PF3, false, OP2_CVTS2S, memory(src), dest); }
void addDouble_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest) { addDouble_mf(jit, materialize(jit, a), dest); }

void convertInt32ToDouble_if(MacroAssembler *jit, Imm imm, FPRReg dest)
{
    if (BLIND(32, imm) && jit->allowScratch) {
        loadXorBlindedConstant(jit, imm, scratchRegister);
        convertInt32ToDouble_rf(jit, scratchRegister, dest);
        return;
    }
    GPRReg temp = (GPRReg)scratch(jit);
    move32_ir(jit, imm, temp);
    convertInt32ToDouble_rf(jit, temp, dest);
}

void swapDouble_ff(MacroAssembler *jit, FPRReg a, FPRReg b)
{
    if (a == b)
        return;
    (void)scratch(jit);
    moveDouble_ff(jit, a, fpTempRegister);
    moveDouble_ff(jit, b, a);
    moveDouble_ff(jit, fpTempRegister, b);
}

static void shiftLanes(MacroAssembler *jit, bool is64, bool left, uint32_t amount, FPRReg src, FPRReg dest)
{
    bool vex = supportsAVX();
    if (!vex)
        moveDouble_ff(jit, src, dest);
    X86Assembler_shiftVector(jit, vex, is64, left, amount, xmm(src), xmm(dest));
}

void absDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    shiftLanes(jit, true, true, 1, src, dest);
    shiftLanes(jit, true, false, 1, dest, dest);
}

void absFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    shiftLanes(jit, false, true, 1, src, dest);
    shiftLanes(jit, false, false, 1, dest, dest);
}

static void flipSign(MacroAssembler *jit, uint32_t pp, const void *mask, FPRReg src, FPRReg dest)
{
    Address a = materialize(jit, (AbsoluteAddress){ mask });
    if (supportsAVX()) {
        X86Assembler_vex3(jit, pp, false, OP2_XOR, false, xmm(src), memory(a), xmm(dest));
        return;
    }
    moveDouble_ff(jit, src, dest);
    X86Assembler_sse2(jit, pp, false, OP2_XOR, memory(a), xmm(dest));
}

void negateDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    static const _Alignas(16) double negativeZeros[] = { -0.0, -0.0 };
    flipSign(jit, X86_P66, negativeZeros, src, dest);
}

void negateFloat_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    static const _Alignas(16) float negativeZeros[] = { -0.0f, -0.0f, -0.0f, -0.0f };
    flipSign(jit, 0, negativeZeros, src, dest);
}

static void moveAllOnesToVector(MacroAssembler *jit, FPRReg dest)
{
    if (supportsAVX())
        X86Assembler_vex3(jit, X86_P66, false, OP2_PCMPEQD, true, xmm(dest), freg(dest), xmm(dest));
    else
        X86Assembler_sse2(jit, X86_P66, false, OP2_PCMPEQD, freg(dest), xmm(dest));
}

/// One run of ones in `width` bits comes from all ones by a shift to the left and one to the right (X86ContiguousBitPattern).
static bool moveContiguousPattern(MacroAssembler *jit, uint32_t width, uint64_t value, FPRReg dest)
{
    uint32_t leading = (uint32_t)__builtin_clzll(value) - (64 - width), trailing = (uint32_t)__builtin_ctzll(value), ones = (uint32_t)__builtin_popcountll(value);
    if (leading + trailing + ones != width)
        return false;
    moveAllOnesToVector(jit, dest);
    if (width - ones)
        shiftLanes(jit, width == 64, true, width - ones, dest, dest);
    if (leading)
        shiftLanes(jit, width == 64, false, leading, dest, dest);
    return true;
}

void move32ToFloat_if(MacroAssembler *jit, Imm imm, FPRReg dest)
{
    uint32_t value = (uint32_t)imm.value;
    if (!value) {
        moveZeroToFloat_f(jit, dest);
        return;
    }
    if (moveContiguousPattern(jit, 32, value, dest))
        return;
    GPRReg temp = (GPRReg)scratch(jit);
    move32_ir(jit, imm, temp);
    move32ToFloat_rf(jit, temp, dest);
}

void move64ToDouble_if(MacroAssembler *jit, Imm imm, FPRReg dest)
{
    uint64_t value = (uint64_t)imm.value;
    if (!value) {
        moveZeroToDouble_f(jit, dest);
        return;
    }
    if (moveContiguousPattern(jit, 64, value, dest))
        return;
    if ((uint32_t)value == value >> 32 && moveContiguousPattern(jit, 32, (uint32_t)value, dest)) {
        X86Assembler_broadcast32(jit, supportsAVX(), CPUFeatures_supported() & CPU_AVX2, xmm(dest));
        return;
    }
    GPRReg temp = (GPRReg)scratch(jit);
    move_ir(jit, imm, temp);
    move64ToDouble_rf(jit, temp, dest);
}

Jump branchTruncateDoubleToInt32_fr(MacroAssembler *jit, FPRReg src, GPRReg dest, bool ifSuccessful)
{
    truncateDoubleToInt32_fr(jit, src, dest);
    return branch32_cri(jit, ifSuccessful ? NotEqual : Equal, dest, TrustedImm(INT32_MIN));
}

Jump branchTruncateDoubleToInt32ViaInt64_fr(MacroAssembler *jit, FPRReg src, GPRReg dest)
{
    truncateDoubleToInt64_fr(jit, src, dest);
    X86Assembler_cmpq_ir(jit, 1, dest);
    Jump failed = branch(jit, ConditionO);
    zeroExtend32ToWord_rr(jit, dest, dest);
    return failed;
}

void branchConvertDoubleToInt32(MacroAssembler *jit, FPRReg src, GPRReg dest, JumpList *failureCases, FPRReg fpTemp, bool negZeroCheck)
{
    truncateDoubleToInt32_fr(jit, src, dest);
    if (negZeroCheck) {
        Jump valueIsNonZero = branchTest32_cri(jit, NonZero, dest, TrustedImm(-1));
        GPRReg temp = (GPRReg)scratch(jit);
        if (supportsAVX())
            X86Assembler_vex3(jit, X86_P66, false, OP2_MOVMSKPD, false, 0, freg(src), temp);
        else
            X86Assembler_sse2(jit, X86_P66, false, OP2_MOVMSKPD, freg(src), temp);
        JumpList_append(jit, failureCases, branchTest32_cri(jit, NonZero, temp, TrustedImm(1)));
        Jump_link(jit, valueIsNonZero);
    }
    convertInt32ToDouble_rf(jit, dest, fpTemp);
    compareFloating(jit, true, fpTemp, src);
    JumpList_append(jit, failureCases, branch(jit, ConditionP));
    JumpList_append(jit, failureCases, branch(jit, ConditionNE));
}

static void clearFloating(MacroAssembler *jit, FPRReg dest)
{
    if (supportsAVX())
        X86Assembler_vex3(jit, X86_P66, false, OP2_XOR, true, xmm(dest), freg(dest), xmm(dest));
    else
        X86Assembler_sse2(jit, X86_P66, false, OP2_XOR, freg(dest), xmm(dest));
}

Jump branchDoubleNonZero_ff(MacroAssembler *jit, FPRReg value, FPRReg temp)
{
    clearFloating(jit, temp);
    return branchDouble_cff(jit, DoubleNotEqualAndOrdered, value, temp);
}

Jump branchDoubleZeroOrNaN_ff(MacroAssembler *jit, FPRReg value, FPRReg temp)
{
    clearFloating(jit, temp);
    return branchDouble_cff(jit, DoubleEqualOrUnordered, value, temp);
}

void abortWithReason(MacroAssembler *jit, uint32_t reason)
{
    move32_ir(jit, TrustedImm(reason), X86_r11);
    breakpoint(jit);
}

static void moveUnaligned128(MacroAssembler *jit, uint32_t opcode, FPRReg reg, X86Operand mem)
{
    if (supportsAVX())
        X86_vex(jit, X86_PF3, 1, false, opcode, xmm(reg), 0, mem);
    else
        X86_instruction(jit, X86_PF3, 0x0f00 | opcode, xmm(reg), mem);
}

void loadVector_mf(MacroAssembler *jit, Address a, FPRReg dest) { moveUnaligned128(jit, 0x6f, dest, memory(a)); }
void loadVector_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest) { moveUnaligned128(jit, 0x6f, dest, indexed(a)); }
void loadVector_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest) { loadVector_mf(jit, materialize(jit, a), dest); }
void storeVector_fm(MacroAssembler *jit, FPRReg src, Address a) { moveUnaligned128(jit, 0x7f, src, memory(a)); }
void storeVector_fx(MacroAssembler *jit, FPRReg src, BaseIndex a) { moveUnaligned128(jit, 0x7f, src, indexed(a)); }
void storeVector_fa(MacroAssembler *jit, FPRReg src, AbsoluteAddress a) { storeVector_fm(jit, src, materialize(jit, a)); }
void moveVector_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    if (src != dest)
        X86Assembler_movaps_rr(jit, supportsAVX(), xmm(src), xmm(dest));
}
void moveVector_mmf(MacroAssembler *jit, Address src, Address dest, FPRReg temp)
{
    loadVector_mf(jit, src, temp);
    storeVector_fm(jit, temp, dest);
}

bool MacroAssembler_supportsFloat16(void) { return (CPUFeatures_supported() & (CPU_AVX | CPU_F16C)) == (CPU_AVX | CPU_F16C); }
void moveZeroToFloat16_f(MacroAssembler *jit, FPRReg dest) { moveZeroToFloat_f(jit, dest); }
static void insert16(MacroAssembler *jit, X86Operand src, FPRReg dest)
{
    assert(MacroAssembler_supportsFloat16());
    moveZeroToFloat_f(jit, dest);
    X86Assembler_vpinsrw(jit, src, xmm(dest), xmm(dest));
}
static void extract16(MacroAssembler *jit, FPRReg src, X86Operand dest)
{
    assert(MacroAssembler_supportsFloat16());
    X86Assembler_vpextrw(jit, xmm(src), dest);
}
void loadFloat16_mf(MacroAssembler *jit, Address a, FPRReg dest) { insert16(jit, memory(a), dest); }
void loadFloat16_xf(MacroAssembler *jit, BaseIndex a, FPRReg dest) { insert16(jit, indexed(a), dest); }
void loadFloat16_af(MacroAssembler *jit, AbsoluteAddress a, FPRReg dest) { loadFloat16_mf(jit, materialize(jit, a), dest); }
void storeFloat16_fm(MacroAssembler *jit, FPRReg src, Address a) { extract16(jit, src, memory(a)); }
void storeFloat16_fx(MacroAssembler *jit, FPRReg src, BaseIndex a) { extract16(jit, src, indexed(a)); }
void move16ToFloat16_rf(MacroAssembler *jit, GPRReg src, FPRReg dest) { insert16(jit, X86_r(src), dest); }
void moveFloat16To16_fr(MacroAssembler *jit, FPRReg src, GPRReg dest) { extract16(jit, src, X86_r(dest)); }
void convertFloat16ToDouble_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    assert(MacroAssembler_supportsFloat16());
    X86Assembler_vcvtph2ps_rr(jit, xmm(src), xmm(dest));
    X86Assembler_vex3(jit, X86_PF3, false, OP2_CVTS2S, false, xmm(dest), freg(dest), xmm(dest));
}
/// F16C knows only the way over a float, and two roundings go wrong where the float lies exactly between two halves; there its low 12 bits are 0. Such a float is rounded to odd instead:
/// cut off, and its lowest bit set if something was lost. The carry says that the nearest float was the larger one in magnitude, so cutting off is one less.
void convertDoubleToFloat16_ff(MacroAssembler *jit, FPRReg src, FPRReg dest)
{
    assert(MacroAssembler_supportsFloat16() && src != fpTempRegister && dest != fpTempRegister);
    uint32_t temp = xmm(fpTempRegister), bits = scratch(jit);
    X86Assembler_vex3(jit, X86_PF2, false, OP2_CVTS2S, false, xmm(src), freg(src), temp);
    X86Assembler_movd_fr(jit, true, temp, bits);
    Jump notMidpoint = branchTest32_cri(jit, NonZero, (GPRReg)bits, TrustedImm(0xfff));
    X86Assembler_vex3(jit, X86_PF3, false, OP2_CVTS2S, false, temp, freg(fpTempRegister), temp);
    X86Assembler_shiftVector(jit, true, true, true, 1, temp, temp);
    X86Assembler_shiftVector(jit, true, true, false, 1, temp, temp);
    X86Assembler_shiftVector(jit, true, true, true, 1, xmm(src), xmm(dest));
    X86Assembler_shiftVector(jit, true, true, false, 1, xmm(dest), xmm(dest));
    X86Assembler_vex3(jit, X86_P66, false, OP2_UCOMIS, false, 0, freg(fpTempRegister), xmm(dest));
    Jump exactOrNaN = branch(jit, ConditionE);
    X86Assembler_sbbl_ir(jit, 0, bits);
    or32_ir(jit, TrustedImm(1), (GPRReg)bits);
    Jump_link(jit, exactOrNaN);
    X86Assembler_movd_rf(jit, true, bits, temp);
    Jump_link(jit, notMidpoint);
    X86Assembler_vcvtps2ph_rr(jit, temp, xmm(dest));
}
#endif
