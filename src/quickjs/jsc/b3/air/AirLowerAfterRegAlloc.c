/// JavaScriptCore: b3/air/AirLowerAfterRegAlloc.cpp (BSD, two clauses). Written anew in C. A Shuffle becomes single moves, a ColdCCall a call that saves and restores what lives: it is rare, so nobody
/// gave way to it in the allocation. Procedure::usesShuffle and usesColdCCall do not exist here: one look over the instructions answers the same question.
#include "AirCCallingConvention.h"
#include "AirEmitShuffle.h"

typedef struct Lowering {
    AirCode *code;
    /// A place for each scratch that no register was free for, made at the first need and shared by all.
    AirStackSlot *slots[2][2];
    uint64_t disallowedCalleeSaves;
} Lowering;
typedef struct Scratches { AirArg of[2]; } Scratches;

static bool isRelevant(const AirInst *inst) { return inst->opcode == Air_Shuffle || inst->opcode == Air_ColdCCall; }

static Scratches getScratches(Lowering *l, uint64_t used, Bank bank)
{
    Scratches result;
    __auto_type regs = &l->code->regsInPriorityOrder[bank];
    for (int i = 0; i < 2; i++) {
        bool found = false;
        Vector_for(regs, k) {
            uint64_t bit = RegisterSet_bit(regs->data[k]);
            if (!((used | l->disallowedCalleeSaves) & bit)) {
                result.of[i] = AirArg_tmp(AirTmp_fromReg(regs->data[k]));
                used |= bit;
                found = true;
                break;
            }
        }
        if (!found) {
            AirStackSlot **slot = &l->slots[bank][i];
            if (!*slot)
                *slot = AirCode_addStackSlot(l->code, bank == FP && l->code->proc->usesSIMD ? 16 : 8, StackSlotKind_Spill);
            result.of[i] = AirArg_stack(*slot, 0);
        }
    }
    return result;
}

static void addRegister(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    if (AirTmp_isReg(*tmp))
        *(uint64_t *)data |= RegisterSet_bit(AirTmp_reg(*tmp));
}

/// The registers of a pair, also those inside of addresses: a scratch may not be one of them.
static void addRegistersOfPair(uint64_t *used, AirShufflePair pair)
{
    AirArg_forEachTmp(&pair.from, AirArg_Use, GP, Width64, addRegister, used);
    AirArg_forEachTmp(&pair.to, AirArg_Def, GP, Width64, addRegister, used);
}

static void lowerShuffle(Lowering *l, Arena *arena, AirInst *inst, uint64_t used, AirInsertionSet *insertions, uint32_t instIndex)
{
    const AirArg *args = AirInst_args(inst);
    uint32_t count = inst->numArgs / 3;
    AirShufflePair *pairs = Arena_allocate(arena, (count + 1) * sizeof *pairs);
    for (uint32_t i = 0; i < count; i++) {
        pairs[i] = (AirShufflePair){ args[i * 3], args[i * 3 + 1], AirArg_width(&args[i * 3 + 2]) };
        addRegistersOfPair(&used, pairs[i]);
    }
    Scratches gpScratch = getScratches(l, used, GP), fpScratch = getScratches(l, used, FP);
    Air_emitShuffleOfBothBanks(l->code, pairs, count, gpScratch.of, fpScratch.of, inst->origin, insertions, instIndex, 0);
    *inst = (AirInst){ .opcode = Air_Nop };
}

static RegisterSet registersToSave(RegisterSet live)
{
    RegisterSet saved = RegisterSet_calleeSaveRegisters(), reserved = RegisterSet_reservedHardwareRegisters();
    uint64_t never = RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(callFrameRegister) | reserved.bits;
    RegisterSet result = { live.bits & ~(saved.bits | never), live.upper & ~(saved.upper | never) };
    result.bits |= result.upper;
    return result;
}

static void lowerColdCCall(Lowering *l, Arena *arena, AirInst *inst, RegisterSet live, AirInsertionSet *insertions, uint32_t instIndex)
{
    AirCode *c = l->code;
    B3Value *origin = inst->origin;
    B3CCallValue *call = (B3CCallValue *)origin;
    const AirArg *args = AirInst_args(inst);
    bool effects = inst->effects;
    uint32_t children = B3Value_numChildren(origin), results = Air_cCallResultCount(c, call), count = 0;
    RegisterSet regsToSave = registersToSave(live);
    uint64_t preUsed = live.bits, postUsed = live.bits;
    AirArg *destinations = Arena_allocate(arena, children * sizeof *destinations);
    Air_computeCCallingConvention(c, call, destinations);

    AirShufflePair *pairs = Arena_allocate(arena, (children + 64 + results) * sizeof *pairs);
    for (uint32_t i = 0; i < children; i++) {
        pairs[count] = (AirShufflePair){ args[i ? i + results + 1 : 1], destinations[i], Air_cCallArgumentRegisterWidth(B3Value_children(origin)[i]->type) };
        addRegistersOfPair(&preUsed, pairs[count++]);
    }
    Scratches gpScratch = getScratches(l, preUsed, GP), fpScratch = getScratches(l, preUsed, FP);

    AirArg originalResults[2];
    for (uint32_t i = 0; i < results; i++) {
        originalResults[i] = args[i + 2];
        if (AirArg_isReg(&originalResults[i])) {
            uint64_t bit = RegisterSet_bit(AirTmp_reg(originalResults[i].base));
            regsToSave.bits &= ~bit;
            regsToSave.upper &= ~bit;
        }
    }
    AirShufflePair restores[64];
    uint32_t numRestores = 0;
    for (uint64_t left = regsToSave.bits; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        Width width = regsToSave.upper & RegisterSet_bit(reg) ? Width128 : Width64;
        AirArg inRegister = AirArg_tmp(AirTmp_fromReg(reg)), inSlot = AirArg_stack(AirCode_addStackSlot(c, 1u << width, StackSlotKind_Spill), 0);
        pairs[count++] = (AirShufflePair){ inRegister, inSlot, width };
        restores[numRestores++] = (AirShufflePair){ inSlot, inRegister, width };
    }
    Air_emitShuffleOfBothBanks(c, pairs, count, gpScratch.of, fpScratch.of, origin, insertions, instIndex, 0);

    *inst = Air_buildCCall(c, origin, destinations, children);
    inst->effects = effects;

    memcpy(pairs, restores, numRestores * sizeof *pairs);
    count = numRestores;
    for (uint32_t i = 0; i < results; i++) {
        pairs[count++] = (AirShufflePair){ AirArg_tmp(Air_cCallResult(c, call, i)), originalResults[i], Air_cCallArgumentRegisterWidth(Air_cCallResultType(c, call, i)) };
        if (AirArg_isReg(&originalResults[i]))
            postUsed |= RegisterSet_bit(AirTmp_reg(originalResults[i].base));
    }
    gpScratch = getScratches(l, postUsed, GP);
    fpScratch = getScratches(l, postUsed, FP);
    Air_emitShuffleOfBothBanks(c, pairs, count, gpScratch.of, fpScratch.of, origin, insertions, instIndex + 1, 0);
}

static bool isEmpty(const AirInst *inst) { return inst->opcode == Air_Nop && !inst->effects && !inst->spill && !inst->origin && !inst->numArgs; }

void Air_lowerAfterRegAlloc(AirCode *c)
{
    AirPhaseScope_begin(c, "lowerAfterRegAlloc");
    bool isNeeded = false;
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i)
            isNeeded |= isRelevant(&block->insts.data[i]);
    }
    if (!isNeeded) {
        AirPhaseScope_end(c);
        return;
    }
    Air_padInterference(c);

    Arena arena;
    Arena_begin(&arena);
    AirRegLiveness liveness;
    AirRegLiveness_compute(&arena, c, &liveness);
    Lowering l = { .code = c };
    if (c->stackIsAllocated)
        l.disallowedCalleeSaves = RegisterSet_calleeSaveRegisters().bits & ~c->calleeSaveRegisters.bits;

    AirInsertionSet insertions = { .code = c };
    AirCode_forEachBlock(c, block) {
        RegisterSet *usedRegisters = Arena_allocate(&arena, (block->insts.size + 1) * sizeof *usedRegisters);
        AirRegLocalCalc calc = AirRegLocalCalc_begin(&liveness, block);
        for (uint32_t i = block->insts.size; i--;) {
            usedRegisters[i] = calc.live;
            AirRegLocalCalc_execute(&calc, i);
        }
        Vector_for(&block->insts, i) {
            AirInst *inst = &block->insts.data[i];
            if (inst->opcode == Air_Shuffle)
                lowerShuffle(&l, &arena, inst, usedRegisters[i].bits, &insertions, i);
            else if (inst->opcode == Air_ColdCCall)
                lowerColdCCall(&l, &arena, inst, usedRegisters[i], &insertions, i);
        }
        AirInsertionSet_execute(&insertions, block);
        uint32_t kept = 0;
        Vector_for(&block->insts, i) {
            if (!isEmpty(&block->insts.data[i]))
                block->insts.data[kept++] = block->insts.data[i];
        }
        Vector_shrink(&block->insts, kept);
    }
    Arena_end(&arena);
    AirPhaseScope_end(c);
}
