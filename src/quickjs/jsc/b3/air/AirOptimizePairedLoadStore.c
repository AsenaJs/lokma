/// JavaScriptCore: b3/air/AirOptimizePairedLoadStore.cpp (BSD, two clauses). Written anew in C.
///
/// arm64: two stores to neighbours become one stp, at the place of the first. The second one goes up to it past what neither reads or writes its memory nor writes its registers, 16 instructions at most.
/// Loads are left as they are, as there.
#include "AirInternal.h"

#if !defined(__x86_64__) && !defined(_M_X64)
enum { scanInstructions = 16 };

/// The store that wants to go up.
typedef struct Store { const AirCode *code; AirTmp base; int64_t offset, bytes; uint64_t clobbered; bool interferes; } Store;

static bool isFrameBase(AirTmp base) { return base == AirTmp_fromReg(stackPointerRegister) || base == AirTmp_fromReg(callFrameRegister); }
static int64_t offsetFromFP(const AirCode *c, AirTmp base, int64_t offset) { return base == AirTmp_fromReg(stackPointerRegister) ? offset - c->frameSize : offset; }
static bool overlaps(int64_t a, int64_t aBytes, int64_t b, int64_t bBytes) { return a < b + bBytes && b < a + aBytes; }

static void noteClobber(void *data, AirTmp tmp, AirArgRole role, Bank bank, Width width, bool preserves64)
{
    (void)role, (void)bank, (void)width, (void)preserves64;
    ((Store *)data)->clobbered |= RegisterSet_bit(AirTmp_reg(tmp));
}
static void noteMemory(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank;
    Store *s = data;
    if (!AirArg_isMemory(arg))
        return;
    int64_t bytes = (int64_t)1 << width, offset = arg->kind == AirArg_Addr ? arg->offset : 0;
    if (arg->kind != AirArg_Addr && arg->kind != AirArg_SimpleAddr)
        s->interferes = true;
    else if (arg->base == s->base)
        s->interferes |= overlaps(offset, bytes, s->offset, s->bytes);
    else if (isFrameBase(arg->base) && isFrameBase(s->base))
        s->interferes |= overlaps(offsetFromFP(s->code, arg->base, offset), bytes, offsetFromFP(s->code, s->base, s->offset), s->bytes);
    else
        s->interferes = true;
}

/// isValidSTPImm: seven bits with a sign, in steps of the width.
static bool isValidPairOffset(int64_t offset, int64_t bytes) { return !(offset % bytes) && offset >= -64 * bytes && offset <= 63 * bytes; }
static bool isStoreOfRegister(const AirInst *inst)
{
    const AirArg *args = inst->inlined;
    return inst->numArgs == 2 && (args[0].kind == AirArg_Tmp || args[0].kind == AirArg_ZeroReg) && args[1].kind == AirArg_Addr;
}

static bool pairUp(AirCode *c, AirInst *target, const AirArg *lower, const AirArg *upper, AirTmp base, int64_t offset)
{
    AirOpcode opcode = target->opcode == Air_Move ? Air_StorePair64 : Air_StorePair32;
    *target = AirInst_of(c, opcode, target->origin, *lower, *upper, AirArg_addr(base, (int32_t)offset));
    return true;
}

static bool tryStorePair(AirCode *c, AirBasicBlock *block, uint32_t current)
{
    AirInst inst = block->insts.data[current];
    AirArg value = inst.inlined[0], to = inst.inlined[1];
    Store s = { .code = c, .base = to.base, .offset = to.offset, .bytes = inst.opcode == Air_Move ? 8 : 4 };
    uint64_t registers = RegisterSet_bit(AirTmp_reg(to.base)) | (value.kind == AirArg_Tmp ? RegisterSet_bit(AirTmp_reg(value.base)) : 0);
    uint32_t limit = current < scanInstructions ? current : scanInstructions;
    for (uint32_t count = 1; count <= limit; count++) {
        AirInst *target = &block->insts.data[current - count];
        if (AirInst_hasNonArgEffects(target))
            return false;
        AirInst_forEachTmpDefWithExtraClobberedRegs(target, target + 1, noteClobber, &s);
        if (s.clobbered & registers)
            return false;
        AirInst_forEachArgUse(target, target + 1, noteMemory, &s);
        AirInst_forEachArgDef(target, target + 1, noteMemory, &s);
        if (s.interferes)
            return false;
        if (target->opcode != inst.opcode || target->effects != inst.effects || target->spill != inst.spill || !isStoreOfRegister(target) || target->inlined[1].base != to.base)
            continue;
        AirArg other = target->inlined[0];
        int64_t otherOffset = target->inlined[1].offset;
        if (isValidPairOffset(s.offset, s.bytes) && otherOffset == s.offset + s.bytes)
            return pairUp(c, target, &value, &other, to.base, s.offset);
        if (isValidPairOffset(otherOffset, s.bytes) && otherOffset + s.bytes == s.offset)
            return pairUp(c, target, &other, &value, to.base, otherOffset);
        if (to.base != AirTmp_fromReg(stackPointerRegister))
            continue;
        AirTmp fp = AirTmp_fromReg(callFrameRegister);
        int64_t fromFP = s.offset - c->frameSize, otherFromFP = otherOffset - c->frameSize;
        if (isValidPairOffset(fromFP, s.bytes) && otherFromFP == fromFP + s.bytes)
            return pairUp(c, target, &value, &other, fp, fromFP);
        if (isValidPairOffset(otherFromFP, s.bytes) && otherFromFP + s.bytes == fromFP)
            return pairUp(c, target, &other, &value, fp, otherFromFP);
    }
    return false;
}

void Air_optimizePairedLoadStore(AirCode *c)
{
    AirPhaseScope_begin(c, "optimizePairedLoadStore");
    AirCode_forEachBlock(c, block) {
        for (uint32_t index = block->insts.size; index--;) {
            const AirInst *inst = &block->insts.data[index];
            if ((inst->opcode != Air_Move && inst->opcode != Air_Move32) || AirInst_hasNonArgEffects(inst) || !isStoreOfRegister(inst) || AirArg_isFPTmp(&inst->inlined[0]))
                continue;
            if ((isFrameBase(inst->inlined[1].base) && !inst->spill) || !tryStorePair(c, block, index))
                continue;
            memmove(&block->insts.data[index], &block->insts.data[index + 1], (block->insts.size - index - 1) * sizeof *inst);
            block->insts.size--;
        }
    }
    AirPhaseScope_end(c);
}
#endif
