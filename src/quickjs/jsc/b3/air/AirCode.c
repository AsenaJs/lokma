/// JavaScriptCore: b3/air/AirCode.h, AirCode.cpp, of wtf/WeakRandom.h what a shuffle needs (BSD, two clauses). Written anew in C.
#include <time.h>
#include "AirInternal.h"
#include "options.h"

enum { stackAlignmentBytes = 16 };
static uint32_t roundUp(uint32_t to, uint64_t bytes)
{
    uint64_t result = (bytes + to - 1) / to * to;
    Air_check(result <= INT32_MAX, "a frame too large");
    return (uint32_t)result;
}

typedef struct WeakRandom { uint64_t low, high; } WeakRandom;
static uint32_t WeakRandom_getUint32(WeakRandom *r)
{
    uint64_t x = r->low, y = r->high;
    r->low = y;
    x ^= x << 23;
    x ^= x >> 17;
    x ^= y ^ (y >> 26);
    r->high = x;
    return (uint32_t)(r->high + r->low);
}

static WeakRandom WeakRandom_new(uint32_t seed)
{
    WeakRandom r = { seed ? seed : 1, seed ? seed : 1 };
    WeakRandom_getUint32(&r);
    return r;
}

static uint32_t WeakRandom_below(WeakRandom *r, uint32_t limit)
{
    if (limit <= 1)
        return 0;
    uint64_t cutoff = (UINT64_C(1) << 32) / limit * limit;
    for (;;) {
        uint32_t value = WeakRandom_getUint32(r);
        if (value < cutoff)
            return value % limit;
    }
}

/// Those that a call destroys first, then those that the callee saves whole, then those of which it saves 64 bits.
static uint32_t initialOrder(Bank bank, Reg *result)
{
    RegisterSet all = bank == GP ? RegisterSet_allGPRs() : RegisterSet_allFPRs(), reserved = RegisterSet_reservedHardwareRegisters(), saved = RegisterSet_calleeSaveRegisters();
    all.bits &= ~(reserved.bits | RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(callFrameRegister));
    uint64_t whole = saved.bits & (bank == GP ? UINT64_MAX : saved.upper);
    const uint64_t groups[] = { all.bits & ~saved.bits, all.bits & whole, all.bits & saved.bits & ~whole };
    uint32_t count = 0;
    for (int g = 0; g < 3; g++) {
        for (uint64_t left = groups[g]; left; left &= left - 1)
            result[count++] = (Reg)__builtin_ctzll(left);
    }
    return count;
}

AirCode *AirCode_new(B3Procedure *proc)
{
    AirCode *c = Arena_allocate(proc->arena, sizeof *c);
    c->proc = proc;
    c->arena = proc->arena;
    c->preserveB3Origins = Options.dumpAirGraphAtEachPhase || Options.dumpFTLDisassembly;
    c->lastPhaseName = "initial";
    c->optLevel = (uint8_t)Options.defaultB3OptLevel;
    WeakRandom seeds = { 0, 0 };
    if (Options.airRandomizeRegs)
        seeds = WeakRandom_new((uint32_t)time(NULL) ^ (uint32_t)clock());
    for (Bank bank = GP; bank <= FP; bank++) {
        Reg regs[32];
        uint32_t count = initialOrder(bank, regs);
        if (Options.airRandomizeRegs) {
            WeakRandom random = WeakRandom_new(Options.airRandomizeRegsSeed ? Options.airRandomizeRegsSeed : WeakRandom_getUint32(&seeds));
            for (uint32_t i = 0; i + 1 < count; i++) {
                uint32_t with = i + WeakRandom_below(&random, count - i);
                Reg reg = regs[i];
                regs[i] = regs[with];
                regs[with] = reg;
            }
        }
        AirCode_setRegsInPriorityOrder(c, bank, count, regs);
    }
    c->pinnedRegs.bits |= RegisterSet_bit(callFrameRegister);
    proc->code = c;
    return c;
}

void AirCode_setRegsInPriorityOrder(AirCode *c, Bank bank, uint32_t count, const Reg *regs)
{
    c->regsInPriorityOrder[bank].size = 0;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(c->arena, &c->regsInPriorityOrder[bank], regs[i]);
    c->mutableRegs = (RegisterSet){ 0, 0 };
    for (Bank b = GP; b <= FP; b++) {
        Vector_for(&c->regsInPriorityOrder[b], i)
            c->mutableRegs.bits |= RegisterSet_bit(c->regsInPriorityOrder[b].data[i]);
    }
    c->mutableRegs.upper = c->mutableRegs.bits;
}

void AirCode_pinRegister(AirCode *c, Reg reg)
{
    __auto_type regs = &c->regsInPriorityOrder[reg < firstFPRIndex ? GP : FP];
    uint32_t at = 0;
    while (at < regs->size && regs->data[at] != reg)
        at++;
    Air_check(at < regs->size, "a register that cannot be pinned, or is already");
    memmove(&regs->data[at], &regs->data[at + 1], (regs->size - at - 1) * sizeof *regs->data);
    Vector_removeLast(regs);
    c->mutableRegs.bits &= ~RegisterSet_bit(reg);
    c->mutableRegs.upper &= ~RegisterSet_bit(reg);
    c->pinnedRegs.bits |= RegisterSet_bit(reg);
}

AirBasicBlock *AirCode_addBlock(AirCode *c, double frequency)
{
    AirBasicBlock *block = Arena_allocate(c->arena, sizeof *block);
    block->index = c->blocks.size;
    block->arena = c->arena;
    block->frequency = frequency;
    Vector_append(c->arena, &c->blocks, block);
    return block;
}

void AirCode_setFrameSize(AirCode *c, uint32_t bytes)
{
    Air_check(!(bytes % stackAlignmentBytes), "a frame that is not aligned");
    c->frameSize = bytes;
}

/// SparseCollection::addNew gives a free number again.
AirStackSlot *AirCode_addStackSlot(AirCode *c, uint64_t bytes, AirStackSlotKind kind)
{
    Air_check(bytes && bytes <= UINT32_MAX, "a slot of no size, or too large");
    AirStackSlot *slot = Arena_allocate(c->arena, sizeof *slot);
    slot->byteSize = (uint32_t)bytes;
    slot->kind = (uint8_t)kind;
    if (c->freeStackSlots.size) {
        slot->index = Vector_takeLast(&c->freeStackSlots);
        c->stackSlots.data[slot->index] = slot;
    } else {
        slot->index = c->stackSlots.size;
        Vector_append(c->arena, &c->stackSlots, slot);
    }
    if (c->stackIsAllocated) {
        uint32_t extent = roundUp(AirStackSlot_alignment(slot), c->frameSize + bytes);
        slot->offsetFromFP = -(int32_t)extent;
        AirCode_setFrameSize(c, roundUp(stackAlignmentBytes, extent));
    }
    return slot;
}

void AirCode_removeStackSlot(AirCode *c, AirStackSlot *slot)
{
    Air_check(slot->index < c->stackSlots.size && c->stackSlots.data[slot->index] == slot, "a slot of another code");
    c->stackSlots.data[slot->index] = NULL;
    Vector_append(c->arena, &c->freeStackSlots, slot->index);
}

AirSpecial *AirCode_addSpecial(AirCode *c, AirSpecial *s)
{
    s->code = c;
    s->index = c->specials.size;
    Vector_append(c->arena, &c->specials, s);
    return s;
}

void AirCode_requestCallArgAreaSizeInBytes(AirCode *c, uint32_t bytes)
{
    uint32_t wanted = roundUp(stackAlignmentBytes, bytes);
    if (wanted > c->callArgAreaSize)
        c->callArgAreaSize = wanted;
}

void AirCode_setNumEntrypoints(AirCode *c, uint32_t count)
{
    c->prologues.size = 0;
    Vector_resize(c->arena, &c->prologues, count);
    Vector_for(&c->prologues, i)
        c->prologues.data[i].run = AirCode_defaultPrologue;
}

void AirCode_setPrologueForEntrypoint(AirCode *c, uint32_t entrypoint, AirPrologueGenerator *run, void *data)
{
    Air_check(entrypoint < c->prologues.size, "no such entrypoint");
    c->prologues.data[entrypoint].run = run;
    c->prologues.data[entrypoint].data = data;
}

void AirCode_setEntrypoints(AirCode *c, uint32_t count, const AirFrequentedBlock *blocks)
{
    Air_check(count == c->prologues.size, "an entrypoint without a prologue");
    c->entrypoints.size = 0;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(c->arena, &c->entrypoints, blocks[i]);
}

bool AirCode_isEntrypoint(const AirCode *c, const AirBasicBlock *block)
{
    if (!c->entrypoints.size)
        return !block->index;
    Vector_for(&c->entrypoints, i) {
        if (c->entrypoints.data[i].block == block)
            return true;
    }
    return false;
}

AirBasicBlock *AirCode_findNextBlock(const AirCode *c, const AirBasicBlock *block)
{
    for (uint32_t i = block ? block->index + 1 : 0; i < c->blocks.size; i++) {
        if (c->blocks.data[i])
            return c->blocks.data[i];
    }
    return NULL;
}

void AirCode_setCalleeSaveRegisterAtOffsetList(AirCode *c, RegisterAtOffsetList *list, AirStackSlot *slot)
{
    c->calleeSaves = list;
    c->calleeSaveRegisters = (RegisterSet){ 0 };
    for (uint32_t i = 0; i < list->count; i++) {
        c->calleeSaveRegisters.bits |= RegisterSet_bit(list->registers[i].reg);
        if (list->registers[i].width > Width64)
            c->calleeSaveRegisters.upper |= RegisterSet_bit(list->registers[i].reg);
    }
    c->calleeSaveStackSlot = slot;
}

RegisterAtOffsetList *AirCode_calleeSaveRegisterAtOffsetList(const AirCode *c)
{
    uint32_t count = c->calleeSaves ? c->calleeSaves->count : 0;
    RegisterAtOffsetList *result = Arena_allocate(c->arena, sizeof *result + count * sizeof *result->registers);
    result->count = count;
    const AirStackSlot *slot = c->calleeSaveStackSlot;
    for (uint32_t i = 0; i < count; i++) {
        result->registers[i] = c->calleeSaves->registers[i];
        if (slot)
            result->registers[i].offset += (int32_t)slot->byteSize + slot->offsetFromFP;
    }
    return result;
}
