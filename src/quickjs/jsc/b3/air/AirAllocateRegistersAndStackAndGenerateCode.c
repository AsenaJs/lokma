/// JavaScriptCore: b3/air/AirAllocateRegistersAndStackAndGenerateCode.cpp (BSD, two clauses). Written anew in C.
///
/// Every name has a slot. A value lives in its register until the register is wanted or the block ends; a slot may be shared by names that do not live together, so a dead name has to leave its register
/// before anything else happens: spilling it would overwrite a living one.
///
/// Not here yet: the labels of a disassembler and the map from places in the code to origins (Air has both).
#include "AirAllocateRegistersAndStackAndGenerateCode.h"
#include "AirBlockInsertionSet.h"
#include "AirStackAllocation.h"
#include "options.h"
#include "../../jit/RegisterSet.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { isX86 = true };
static const Reg extendedOffsetAddrRegister = InvalidReg;
#else
enum { isX86 = false };
static const Reg extendedOffsetAddrRegister = linkRegister;
#endif

enum { numberOfRegisters = 64 };
typedef struct TmpData { AirStackSlot *spillSlot; Reg reg; } TmpData;
typedef struct RegisterFile { AirTmp at[numberOfRegisters]; } RegisterFile;
/// A block that was put behind a terminal Patch: its first jump leads to code at the end that stores what the Patch has defined, and back to `continueLabel`.
typedef struct PatchSpillData { AirBasicBlock *block, *from; Jump jump; Label continueLabel; Vector(struct { AirTmp tmp; uint32_t argIndex; }) defdTmps; } PatchSpillData;
typedef struct TmpToAllocate { AirTmp *tmp; AirArgRole role; } TmpToAllocate;

struct GenerateAndAllocateRegisters {
    AirCode *code;
    MacroAssembler *jit;
    Arena *arena;
    /// By AirTmp_linearIndex, registers too.
    TmpData *map;
    uint32_t *liveRangeEnd;
    /// By the number of an instruction: the names that die in front of it, as a list through `nextToRelease`. Linear indexes plus one.
    uint32_t *tmpsToRelease, *nextToRelease;
    uint32_t globalInstIndex, numTmps, numAtPrepare[2];
    RegisterFile *currentAllocation;
    uint64_t availableRegs[2], allowedRegisters;
    uint64_t namedUsedRegs, namedDefdRegs, earlyClobber, lateClobber, clobberedToClear;
    Liveness *liveness;
    Vector(PatchSpillData) blocksAfterTerminalPatchForSpilling;
    AirInst *inst;
    uint32_t pinnedRegisterUses;
    Vector(TmpToAllocate) usesToAlloc, defsToAlloc;
};

GenerateAndAllocateRegisters *GenerateAndAllocateRegisters_new(AirCode *c)
{
    GenerateAndAllocateRegisters *g = Arena_allocate(c->arena, sizeof *g);
    g->code = c;
    g->arena = c->arena;
    return g;
}

static TmpData *dataOf(GenerateAndAllocateRegisters *g, AirTmp tmp) { return &g->map[AirTmp_linearIndex(g->code, tmp)]; }
static uint32_t *liveRangeEndOf(GenerateAndAllocateRegisters *g, AirTmp tmp) { return &g->liveRangeEnd[AirTmp_linearIndex(g->code, tmp)]; }
static Bank bankOf(AirTmp tmp) { return AirTmp_isGP(tmp) ? GP : FP; }
static Bank bankForReg(Reg reg) { return Reg_isGPR(reg) ? GP : FP; }
static bool isDisallowedRegister(const GenerateAndAllocateRegisters *g, Reg reg) { return !(g->allowedRegisters & RegisterSet_bit(reg)); }

static void checkConsistency(GenerateAndAllocateRegisters *g)
{
    if (!Options.validateGraph && !Options.validateGraphAtEachPhase)
        return;
    for (uint32_t i = 0; i < g->numTmps; i++) {
        AirTmp tmp = AirTmp_tmpForLinearIndex(g->code, i);
        Reg reg = g->map[i].reg;
        Air_check(reg == InvalidReg || (!(g->availableRegs[bankOf(tmp)] & RegisterSet_bit(reg)) && g->currentAllocation->at[reg] == tmp), "a name and its register do not agree");
    }
    for (uint64_t left = g->allowedRegisters; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        AirTmp tmp = g->currentAllocation->at[reg];
        bool isAvailable = g->availableRegs[bankForReg(reg)] & RegisterSet_bit(reg);
        Air_check(tmp ? !isAvailable && dataOf(g, tmp)->reg == reg : isAvailable, "a register that is neither free nor held");
    }
}

static void extendLiveRange(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (!AirTmp_isReg(*tmp))
        *liveRangeEndOf(g, *tmp) = g->globalInstIndex;
}

static void extendLiveRanges(GenerateAndAllocateRegisters *g, LiveSet live)
{
    for (uint32_t i = LiveSet_next(&live, 0); i != NoNode; i = LiveSet_next(&live, i + 1)) {
        if (!AirTmp_isReg(AirTmp_tmpForLinearIndex(g->code, i)))
            g->liveRangeEnd[i] = g->globalInstIndex;
    }
}

static void buildLiveRanges(GenerateAndAllocateRegisters *g)
{
    memset(g->liveRangeEnd, 0, g->numTmps * sizeof *g->liveRangeEnd);
    g->globalInstIndex = 1;
    AirCode_forEachBlock(g->code, block) {
        extendLiveRanges(g, Liveness_liveAtHead(g->liveness, block->index));
        g->globalInstIndex++;
        Vector_for(&block->insts, i) {
            AirInst_forEachTmp(&block->insts.data[i], extendLiveRange, g);
            g->globalInstIndex++;
        }
        extendLiveRanges(g, Liveness_liveAtTail(g->liveness, block->index));
        g->globalInstIndex++;
    }
}

typedef struct FindDefs { GenerateAndAllocateRegisters *g; AirInst *inst; PatchSpillData *into; } FindDefs;
static void findDef(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    FindDefs *f = data;
    if (arg->kind != AirArg_Tmp || !AirArg_isAnyDef(role) || AirTmp_isReg(arg->base))
        return;
    Vector_for(&f->into->defdTmps, i) {
        if (f->into->defdTmps.data[i].tmp == arg->base)
            return;
    }
    __typeof__(*f->into->defdTmps.data) def = { arg->base, (uint32_t)(arg - AirInst_args(f->inst)) };
    Vector_append(f->g->arena, &f->into->defdTmps, def);
}

static void insertBlocksForFlushAfterTerminalPatchpoints(GenerateAndAllocateRegisters *g)
{
    AirBlockInsertionSet blockInsertionSet = { .code = g->code };
    AirCode_forEachBlock(g->code, block) {
        AirInst *inst = &Vector_last(&block->insts);
        if (inst->opcode != Air_Patch)
            continue;
        PatchSpillData needToDef = { .from = block };
        AirInst_forEachArg(inst, findDef, &(FindDefs){ g, inst, &needToDef });
        if (!needToDef.defdTmps.size)
            continue;
        Vector_for(&block->successors, i) {
            AirBasicBlock *successor = block->successors.data[i].block, *newBlock = AirBlockInsertionSet_insertBefore(&blockInsertionSet, successor, successor->frequency);
            AirBasicBlock_append(newBlock, (AirInst){ .opcode = Air_Jump, .origin = inst->origin });
            AirBasicBlock_setSuccessor(newBlock, (AirFrequentedBlock){ successor, FrequencyClass_Normal });
            AirBasicBlock_addPredecessor(newBlock, block);
            block->successors.data[i].block = newBlock;
            AirBasicBlock_replacePredecessor(successor, block, newBlock);
            needToDef.block = newBlock;
            Vector_append(g->arena, &g->blocksAfterTerminalPatchForSpilling, needToDef);
        }
    }
    AirBlockInsertionSet_execute(&blockInsertionSet);
}

/// An address that the processor takes for a whole register at this distance: from the frame pointer, from the stack pointer, or through the register for long distances, which is then overwritten.
static AirArg callFrameAddr(GenerateAndAllocateRegisters *g, int32_t offsetFromFP, Width width)
{
    AirArg addr = AirArg_addr(AirTmp_fromReg(callFrameRegister), offsetFromFP);
    if (AirArg_isValidFormForWidth(&addr, width))
        return addr;
    Air_check(!isX86, "a distance in the frame that x64 cannot reach");
    addr = AirArg_addr(AirTmp_fromReg(stackPointerRegister), offsetFromFP + (int32_t)g->code->frameSize);
    if (AirArg_isValidFormForWidth(&addr, width))
        return addr;
    move_ir(g->jit, TrustedImm(offsetFromFP), extendedOffsetAddrRegister);
    addr = AirArg_index(AirTmp_fromReg(callFrameRegister), AirTmp_fromReg(extendedOffsetAddrRegister), TimesOne, 0, AirArgExtend_None);
    if (AirArg_isValidFormForWidth(&addr, width))
        return addr;
    add64_rr(g->jit, callFrameRegister, extendedOffsetAddrRegister);
    return AirArg_addr(AirTmp_fromReg(extendedOffsetAddrRegister), 0);
}
static Address asAddress(const AirArg *a) { return (Address){ AirTmp_reg(a->base), a->offset }; }
static BaseIndex asBaseIndex(const AirArg *a) { return (BaseIndex){ .base = AirTmp_reg(a->base), .index = AirTmp_reg(a->index), .scale = a->scale, .offset = a->offset }; }
/// The moves of vectors have no name that both processors share.
static EmitArg asEmitArg(const AirArg *a)
{
    if (a->kind == AirArg_Addr)
        return (EmitArg){ .kind = Arg_Addr, .reg = AirTmp_reg(a->base), .offset = a->offset };
    return (EmitArg){ .kind = Arg_Index, .reg = AirTmp_reg(a->base), .index = AirTmp_reg(a->index), .scale = a->scale, .offset = a->offset, .value = Extend_None };
}

static Width slotWidth(const GenerateAndAllocateRegisters *g, Bank bank) { return bank == FP && g->code->proc->usesSIMD ? Width128 : Width64; }

static void release(GenerateAndAllocateRegisters *g, AirTmp tmp, Reg reg)
{
    TmpData *data = dataOf(g, tmp);
    uint64_t *available = &g->availableRegs[bankOf(tmp)];
    Air_check(g->currentAllocation->at[reg] == tmp && data->reg == reg && !(*available & RegisterSet_bit(reg)), "a register that is given back by who does not hold it");
    g->currentAllocation->at[reg] = 0;
    *available |= RegisterSet_bit(reg);
    data->reg = InvalidReg;
}

static void flush(GenerateAndAllocateRegisters *g, AirTmp tmp, Reg reg)
{
    const AirStackSlot *slot = dataOf(g, tmp)->spillSlot;
    Width width = slotWidth(g, bankOf(tmp));
    Air_check(slot && slot->byteSize >= UINT32_C(1) << width, "a register that is stored without a place");
    AirArg dest = callFrameAddr(g, slot->offsetFromFP, width);
    bool isAddr = dest.kind == AirArg_Addr;
    if (AirTmp_isGP(tmp))
        isAddr ? store64_rm(g->jit, reg, asAddress(&dest)) : store64_rx(g->jit, reg, asBaseIndex(&dest));
    else if (width == Width64)
        isAddr ? storeDouble_fm(g->jit, reg, asAddress(&dest)) : storeDouble_fx(g->jit, reg, asBaseIndex(&dest));
    else
        MacroAssembler_emit(g->jit, Air_MoveVector, 2, (EmitArg[]){ { .kind = Arg_Reg, .reg = reg }, asEmitArg(&dest) });
}

static void load(GenerateAndAllocateRegisters *g, AirTmp tmp, Reg reg)
{
    const AirStackSlot *slot = dataOf(g, tmp)->spillSlot;
    Width width = slotWidth(g, bankOf(tmp));
    Air_check(slot && slot->byteSize >= UINT32_C(1) << width, "a register that is loaded without a place");
    AirArg src = callFrameAddr(g, slot->offsetFromFP, width);
    bool isAddr = src.kind == AirArg_Addr;
    if (AirTmp_isGP(tmp))
        isAddr ? load64_mr(g->jit, asAddress(&src), reg) : load64_xr(g->jit, asBaseIndex(&src), reg);
    else if (width == Width64)
        isAddr ? loadDouble_mf(g->jit, asAddress(&src), reg) : loadDouble_xf(g->jit, asBaseIndex(&src), reg);
    else
        MacroAssembler_emit(g->jit, Air_MoveVector, 2, (EmitArg[]){ asEmitArg(&src), { .kind = Arg_Reg, .reg = reg } });
}

static void spill(GenerateAndAllocateRegisters *g, AirTmp tmp, Reg reg)
{
    Air_check(AirTmp_isReg(tmp) || *liveRangeEndOf(g, tmp) >= g->globalInstIndex, "a dead name is spilled");
    flush(g, tmp, reg);
    release(g, tmp, reg);
}

static void alloc(GenerateAndAllocateRegisters *g, AirTmp tmp, Reg reg, AirArgRole role)
{
    AirTmp occupyingTmp = g->currentAllocation->at[reg];
    if (occupyingTmp)
        spill(g, occupyingTmp, reg);
    uint64_t *available = &g->availableRegs[bankOf(tmp)];
    Air_check(*available & RegisterSet_bit(reg), "a register that is not there to be taken");
    dataOf(g, tmp)->reg = reg;
    *available &= ~RegisterSet_bit(reg);
    g->currentAllocation->at[reg] = tmp;
    if (AirArg_isAnyUse(role))
        load(g, tmp, reg);
}

/// The names that died at the instruction before this one. Those that are dead at the head of a block only freeDeadTmpsAtCurrentBlock() finds.
static void freeDeadTmpsAtCurrentInst(GenerateAndAllocateRegisters *g)
{
    for (uint32_t next = g->tmpsToRelease[g->globalInstIndex]; next; next = g->nextToRelease[next - 1]) {
        AirTmp tmp = AirTmp_tmpForLinearIndex(g->code, next - 1);
        if (g->map[next - 1].reg != InvalidReg)
            release(g, tmp, g->map[next - 1].reg);
    }
}

static void freeDeadTmpsAtCurrentBlock(GenerateAndAllocateRegisters *g)
{
    for (Reg reg = 0; reg < numberOfRegisters; reg++) {
        AirTmp tmp = g->currentAllocation->at[reg];
        if (tmp && !AirTmp_isReg(tmp) && *liveRangeEndOf(g, tmp) < g->globalInstIndex)
            release(g, tmp, reg);
    }
}

static bool interferesWithClobber(const GenerateAndAllocateRegisters *g, Reg reg, AirArgRole role)
{
    uint64_t bit = RegisterSet_bit(reg);
    bool isActiveEarly = AirArg_isEarlyUse(role) || AirArg_isEarlyDef(role) || role == AirArg_UseAddr, isActiveLate = AirArg_isLateUse(role) || AirArg_isLateDef(role) || role == AirArg_UseDef || role == AirArg_UseZDef;
    if (g->earlyClobber & bit && (AirArg_isAnyUse(role) || isActiveEarly))
        return true;
    return g->lateClobber & bit && (AirArg_isAnyDef(role) || isActiveLate);
}

static void markRegisterAsUsed(GenerateAndAllocateRegisters *g, Reg reg, AirArgRole role)
{
    if (AirArg_isAnyDef(role))
        g->clobberedToClear &= ~RegisterSet_bit(reg);
    g->namedUsedRegs |= RegisterSet_bit(reg);
}

static bool assignTmp(GenerateAndAllocateRegisters *g, AirTmp *tmp, AirArgRole role)
{
    Bank bank = bankOf(*tmp);
    Reg reg = dataOf(g, *tmp)->reg;
    if (reg != InvalidReg) {
        if (!interferesWithClobber(g, reg, role)) {
            Air_check(!(g->namedDefdRegs & RegisterSet_bit(reg)), "a name in a register that the instruction defines");
            markRegisterAsUsed(g, reg, role);
            *tmp = AirTmp_fromReg(reg);
            return true;
        }
        spill(g, *tmp, reg);
    }
    __auto_type order = &g->code->regsInPriorityOrder[bank];
    for (int mayTakeFromOthers = !g->availableRegs[bank]; mayTakeFromOthers < 2; mayTakeFromOthers++) {
        Vector_for(order, i) {
            reg = order->data[i];
            if (interferesWithClobber(g, reg, role) || (g->namedUsedRegs | g->namedDefdRegs) & RegisterSet_bit(reg))
                continue;
            if (!mayTakeFromOthers && !(g->availableRegs[bank] & RegisterSet_bit(reg)))
                continue;
            markRegisterAsUsed(g, reg, role);
            alloc(g, *tmp, reg, role);
            *tmp = AirTmp_fromReg(reg);
            return true;
        }
    }
    return false;
}

typedef struct AssignSlots {
    GenerateAndAllocateRegisters *g;
    AirStackSlotList freeSlots, toFree;
    Vector(AirTmp) seenTmps;
} AssignSlots;
static void assignStackSlotToTmp(AssignSlots *a, AirTmp tmp)
{
    GenerateAndAllocateRegisters *g = a->g;
    if (AirTmp_isReg(tmp))
        return;
    TmpData *data = dataOf(g, tmp);
    if (data->spillSlot) {
        if (*liveRangeEndOf(g, tmp) == g->globalInstIndex)
            Vector_append(g->arena, &a->toFree, data->spillSlot);
        return;
    }
    uint32_t slotSize = UINT32_C(1) << slotWidth(g, bankOf(tmp));
    if (a->freeSlots.size && Vector_last(&a->freeSlots)->byteSize >= slotSize)
        data->spillSlot = Vector_takeLast(&a->freeSlots);
    else
        data->spillSlot = AirCode_addStackSlot(g->code, slotSize, StackSlotKind_Spill);
}
static void assignStackSlotOnce(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    AssignSlots *a = data;
    Vector_for(&a->seenTmps, i) {
        if (a->seenTmps.data[i] == *tmp)
            return;
    }
    Vector_append(a->g->arena, &a->seenTmps, *tmp);
    assignStackSlotToTmp(a, *tmp);
}
static void assignStackSlots(AssignSlots *a, LiveSet live)
{
    for (uint32_t i = LiveSet_next(&live, 0); i != NoNode; i = LiveSet_next(&live, i + 1))
        assignStackSlotToTmp(a, AirTmp_tmpForLinearIndex(a->g->code, i));
}
static void flushToFreeList(AssignSlots *a)
{
    Vector_for(&a->toFree, i)
        Vector_append(a->g->arena, &a->freeSlots, a->toFree.data[i]);
    a->toFree.size = 0;
    a->g->globalInstIndex++;
}

static void checkLiveness(GenerateAndAllocateRegisters *g)
{
    Arena arena;
    Arena_begin(&arena);
    Liveness *now = AirLiveness_newForUnifiedTmps(&arena, g->code);
    AirCode_forEachBlock(g->code, block) {
        LiveSet sets[2][2] = { { Liveness_liveAtHead(g->liveness, block->index), Liveness_liveAtHead(now, block->index) }, { Liveness_liveAtTail(g->liveness, block->index), Liveness_liveAtTail(now, block->index) } };
        for (int where = 0; where < 2; where++) {
            for (uint32_t i = 0; i < g->numTmps; i++) {
                AirTmp tmp = AirTmp_tmpForLinearIndex(g->code, i);
                Air_check((AirTmp_isReg(tmp) && isDisallowedRegister(g, AirTmp_reg(tmp))) || LiveSet_contains(&sets[where][0], i) == LiveSet_contains(&sets[where][1], i), "lowerStackArgs has changed what lives");
            }
        }
    }
    Arena_end(&arena);
}

void GenerateAndAllocateRegisters_prepareForGeneration(GenerateAndAllocateRegisters *g)
{
    AirCode *c = g->code;
    Air_handleCalleeSavesOf(c, RegisterSet_calleeSaveRegisters());
    Air_allocateEscapedStackSlots(c);
    insertBlocksForFlushAfterTerminalPatchpoints(g);

    g->numAtPrepare[GP] = c->numGPTmps, g->numAtPrepare[FP] = c->numFPTmps;
    g->numTmps = AirTmp_linearIndexEnd(c);
    g->map = Arena_allocate(g->arena, g->numTmps * sizeof *g->map);
    for (uint32_t i = 0; i < g->numTmps; i++)
        g->map[i].reg = InvalidReg;
    g->liveRangeEnd = Arena_allocate(g->arena, g->numTmps * sizeof *g->liveRangeEnd);
    g->liveness = AirLiveness_newForUnifiedTmps(g->arena, c);
    buildLiveRanges(g);

    AssignSlots assign = { .g = g };
    g->globalInstIndex = 1;
    AirCode_forEachBlock(c, block) {
        assignStackSlots(&assign, Liveness_liveAtHead(g->liveness, block->index));
        flushToFreeList(&assign);
        Vector_for(&block->insts, i) {
            assign.seenTmps.size = 0;
            AirInst_forEachTmp(&block->insts.data[i], assignStackSlotOnce, &assign);
            flushToFreeList(&assign);
        }
        assignStackSlots(&assign, Liveness_liveAtTail(g->liveness, block->index));
        flushToFreeList(&assign);
    }

    g->allowedRegisters = 0;
    for (Bank bank = GP; bank <= FP; bank++) {
        Vector_for(&c->regsInPriorityOrder[bank], i) {
            Reg reg = c->regsInPriorityOrder[bank].data[i];
            g->allowedRegisters |= RegisterSet_bit(reg);
            dataOf(g, AirTmp_fromReg(reg))->spillSlot = AirCode_addStackSlot(c, UINT64_C(1) << slotWidth(g, bank), StackSlotKind_Spill);
        }
    }

    int64_t offset = -(int64_t)c->frameSize;
    Vector_for(&c->stackSlots, i) {
        AirStackSlot *slot = c->stackSlots.data[i];
        if (!slot || !AirStackSlot_isSpill(slot))
            continue;
        offset -= slot->byteSize > 8 ? slot->byteSize : 8;
        Air_check(offset >= INT32_MIN, "a frame too large");
        slot->offsetFromFP = (int32_t)offset;
    }
    Air_updateFrameSizeBasedOnStackSlots(c);
    c->stackIsAllocated = true;
    Air_lowerStackArgs(c);

    Air_check(c->numGPTmps == g->numAtPrepare[GP] && c->numFPTmps == g->numAtPrepare[FP], "new names behind the choice of slots");
    if (Options.validateGraph || Options.validateGraphAtEachPhase)
        checkLiveness(g);
}

/// Whether a move between two names has to be written. If not, the target has taken over the register.
static bool needsToGenerateMove(GenerateAndAllocateRegisters *g, const AirInst *inst)
{
    if (inst->opcode != Air_Move && inst->opcode != Air_MoveDouble)
        return true;
    const AirArg *source = &AirInst_args((AirInst *)inst)[0], *dest = &AirInst_args((AirInst *)inst)[1];
    if (source->kind != AirArg_Tmp || dest->kind != AirArg_Tmp || AirTmp_isReg(source->base))
        return true;
    Air_check(*liveRangeEndOf(g, source->base) >= g->globalInstIndex, "a move of a dead name");
    bool isAtEndOfLifetime = *liveRangeEndOf(g, source->base) == g->globalInstIndex;
    if (AirArg_equals(source, dest))
        return false;
    Reg sourceReg = dataOf(g, source->base)->reg;
    if (sourceReg == InvalidReg)
        return true;
    if (AirTmp_isReg(dest->base)) {
        if (AirTmp_reg(dest->base) != sourceReg)
            return true;
        if (isAtEndOfLifetime)
            release(g, source->base, sourceReg);
        else
            spill(g, source->base, sourceReg);
        alloc(g, dest->base, sourceReg, AirArg_Def);
        return false;
    }
    if (!isAtEndOfLifetime)
        return true;
    TmpData *destData = dataOf(g, dest->base);
    if (destData->reg != InvalidReg)
        release(g, dest->base, destData->reg);
    destData->reg = sourceReg;
    g->currentAllocation->at[sourceReg] = dest->base;
    dataOf(g, source->base)->reg = InvalidReg;
    return false;
}

static void findNamedRegister(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (!AirTmp_isReg(*tmp) || isDisallowedRegister(g, AirTmp_reg(*tmp)))
        return;
    if (AirArg_isAnyUse(role))
        g->namedUsedRegs |= RegisterSet_bit(AirTmp_reg(*tmp));
    if (AirArg_isAnyDef(role))
        g->namedDefdRegs |= RegisterSet_bit(AirTmp_reg(*tmp));
}

static bool admitsStack(const GenerateAndAllocateRegisters *g, const AirArg *arg) { return AirInst_admitsStack(g->inst, (uint32_t)(arg - AirInst_args(g->inst))); }
static AirArg placeOf(const TmpData *data)
{
    Air_check(data->spillSlot, "a register that nobody may give out has no place on the stack");
    return AirArg_addr(AirTmp_fromReg(callFrameRegister), data->spillSlot->offsetFromFP);
}

/// A cold use that lies on the stack already is read from there.
static void leaveColdUseOnStack(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (arg->kind != AirArg_Tmp || !AirArg_isColdUse(role) || !admitsStack(g, arg))
        return;
    const TmpData *entry = dataOf(g, arg->base);
    if (entry->reg == InvalidReg)
        *arg = placeOf(entry);
}

static void putOnStack(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (arg->kind != AirArg_Tmp || AirTmp_isReg(arg->base) || !admitsStack(g, arg))
        return;
    const TmpData *entry = dataOf(g, arg->base);
    if (entry->reg != InvalidReg)
        spill(g, arg->base, entry->reg);
    *arg = placeOf(entry);
}

static void makeAddressValid(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (arg->kind != AirArg_Addr || !AirArg_isAnyUse(role) || AirArg_isValidForm(arg))
        return;
    Air_check(!isX86 && ++g->pinnedRegisterUses < 2, "two long distances in one instruction");
    move_ir(g->jit, TrustedImm(arg->offset), extendedOffsetAddrRegister);
    add64_rr(g->jit, AirTmp_reg(arg->base), extendedOffsetAddrRegister);
    *arg = AirArg_addr(AirTmp_fromReg(extendedOffsetAddrRegister), 0);
}

static void allocNamed(GenerateAndAllocateRegisters *g, uint64_t named, AirArgRole role)
{
    for (; named; named &= named - 1) {
        Reg reg = (Reg)__builtin_ctzll(named);
        if (g->currentAllocation->at[reg] != AirTmp_fromReg(reg))
            alloc(g, AirTmp_fromReg(reg), reg, role);
    }
}

static void spillIfNeeded(GenerateAndAllocateRegisters *g, uint64_t set)
{
    for (; set; set &= set - 1) {
        Reg reg = (Reg)__builtin_ctzll(set);
        if (g->currentAllocation->at[reg])
            spill(g, g->currentAllocation->at[reg], reg);
    }
}

static void collectTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    GenerateAndAllocateRegisters *g = data;
    if (AirTmp_isReg(*tmp))
        return;
    TmpToAllocate one = { tmp, role };
    if (AirArg_isAnyUse(role))
        Vector_append(g->arena, &g->usesToAlloc, one);
    else if (AirArg_isAnyDef(role))
        Vector_append(g->arena, &g->defsToAlloc, one);
}

static bool tryAllocate(GenerateAndAllocateRegisters *g)
{
    g->usesToAlloc.size = g->defsToAlloc.size = 0;
    AirInst_forEachTmp(g->inst, collectTmp, g);
    bool success = true;
    Vector_for(&g->usesToAlloc, i)
        success &= assignTmp(g, g->usesToAlloc.data[i].tmp, g->usesToAlloc.data[i].role);
    Vector_for(&g->defsToAlloc, i)
        success &= assignTmp(g, g->defsToAlloc.data[i].tmp, g->defsToAlloc.data[i].role);
    return success;
}

static RegisterSet usedRegisters(const GenerateAndAllocateRegisters *g)
{
    RegisterSet used = { 0, 0 };
    for (Reg reg = 0; reg < numberOfRegisters; reg++) {
        if (!g->currentAllocation->at[reg])
            continue;
        used.bits |= RegisterSet_bit(reg);
        if (g->code->proc->usesSIMD && !Reg_isGPR(reg))
            used.upper |= RegisterSet_bit(reg);
    }
    return used;
}

/// Gives the instruction its registers and writes the moves that this takes. `needsToGenerate` is false if nothing is left of it.
static void allocateInst(GenerateAndAllocateRegisters *g, bool *needsToGenerate)
{
    AirCode *c = g->code;
    AirInst *inst = g->inst;
    for (bool isReplayingSameInst = false;; isReplayingSameInst = true) {
        checkConsistency(g);
        AirInst instCopy = AirInst_clone(c, inst);
        g->namedUsedRegs = g->namedDefdRegs = g->earlyClobber = g->lateClobber = g->clobberedToClear = 0;
        *needsToGenerate = needsToGenerateMove(g, inst);
        checkConsistency(g);
        AirInst_forEachTmp(inst, findNamedRegister, g);
        AirInst_forEachArg(inst, leaveColdUseOnStack, g);
        if (inst->opcode == Air_Patch) {
            RegisterSet early = AirInst_extraEarlyClobberedRegs(inst), late = AirInst_extraClobberedRegs(inst);
            g->earlyClobber = (early.bits | early.upper) & g->allowedRegisters;
            g->lateClobber = (late.bits | late.upper) & g->allowedRegisters;
            g->clobberedToClear = (g->earlyClobber | g->lateClobber) & ~g->namedDefdRegs;
        }
        freeDeadTmpsAtCurrentInst(g);
        spillIfNeeded(g, g->earlyClobber);
        spillIfNeeded(g, g->lateClobber);
        allocNamed(g, g->namedUsedRegs, AirArg_Use);
        allocNamed(g, g->namedDefdRegs, AirArg_Def);
        if (!*needsToGenerate || tryAllocate(g))
            return;
        Air_check(!isReplayingSameInst, "an instruction that needs more registers than there are");
        *inst = instCopy;
        AirInst_forEachArg(inst, putOnStack, g);
        g->pinnedRegisterUses = 0;
        AirInst_forEachArg(inst, makeAddressValid, g);
    }
}

static void handleClobber(GenerateAndAllocateRegisters *g)
{
    for (uint64_t left = g->clobberedToClear; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        if (g->currentAllocation->at[reg])
            release(g, g->currentAllocation->at[reg], reg);
    }
}

static void linkTo(GenerateAndAllocateRegisters *g, AirGenerationContext *context, Jump jump, const AirBasicBlock *target)
{
    if (context->isBound[target->index])
        Jump_linkTo(g->jit, jump, context->blockLabels[target->index]);
    else
        JumpList_append(g->jit, &context->blockJumps[target->index], jump);
}

/// Everything is stored at the end of a block, unless each successor has only this way in and is still to be written: then it goes on with the registers as they are.
static void handOverRegisters(GenerateAndAllocateRegisters *g, const AirGenerationContext *context, const AirBasicBlock *block, RegisterFile *files)
{
    bool everySuccessorGetsOurRegisterState = true;
    Vector_for(&block->successors, i) {
        const AirBasicBlock *successor = block->successors.data[i].block;
        if (successor->predecessors.size == 1 && !context->isBound[successor->index])
            files[successor->index] = *g->currentAllocation;
        else
            everySuccessorGetsOurRegisterState = false;
    }
    if (everySuccessorGetsOurRegisterState)
        return;
    LiveSet live = Liveness_liveAtTail(g->liveness, block->index);
    for (uint32_t i = LiveSet_next(&live, 0); i != NoNode; i = LiveSet_next(&live, i + 1)) {
        AirTmp tmp = AirTmp_tmpForLinearIndex(g->code, i);
        if (AirTmp_isReg(tmp) && isDisallowedRegister(g, AirTmp_reg(tmp)))
            continue;
        if (g->map[i].reg != InvalidReg)
            flush(g, tmp, g->map[i].reg);
    }
}

static void generateTerminal(GenerateAndAllocateRegisters *g, AirGenerationContext *context, RegisterFile *files)
{
    AirBasicBlock *block = context->currentBlock;
    AirInst *inst = g->inst;
    handleClobber(g);
    if (block->successors.size)
        handOverRegisters(g, context, block, files);
    if (inst->opcode == Air_Jump && block->successors.data[0].block == context->nextBlock)
        return;
    if (Air_isReturn((AirOpcode)inst->opcode)) {
        AirCode_emitEpilogue(g->code, g->jit);
        return;
    }
    Jump jump = AirInst_generate(inst, g->jit, context);
    if (!Jump_isSet(jump))
        return;
    Air_check(block->successors.size == 1 || block->successors.size == 2, "a jump with no or many targets");
    linkTo(g, context, jump, block->successors.data[0].block);
    if (block->successors.size == 2 && block->successors.data[1].block != context->nextBlock)
        linkTo(g, context, MacroAssembler_jump(g->jit), block->successors.data[1].block);
}

static uint32_t numEntrypoints(const AirCode *c) { return c->entrypoints.size ? c->entrypoints.size : 1; }
static AirBasicBlock *entrypoint(const AirCode *c, uint32_t index) { return c->entrypoints.size ? c->entrypoints.data[index].block : c->blocks.data[0]; }

static void beginBlock(GenerateAndAllocateRegisters *g, AirGenerationContext *context, RegisterFile *file)
{
    AirCode *c = g->code;
    AirBasicBlock *block = context->currentBlock;
    JumpList_link(g->jit, &context->blockJumps[block->index]);
    context->blockLabels[block->index] = MacroAssembler_label(g->jit);
    context->isBound[block->index] = true;
    for (uint32_t i = 0; i < numEntrypoints(c); i++) {
        if (entrypoint(c, i) == block) {
            Air_check(i < c->prologues.size, "an entrypoint without a prologue");
            c->prologues.data[i].run(g->jit, c, context, c->prologues.data[i].data);
            break;
        }
    }
    Vector_for(&g->blocksAfterTerminalPatchForSpilling, i) {
        PatchSpillData *data = &g->blocksAfterTerminalPatchForSpilling.data[i];
        if (data->block == block) {
            data->jump = MacroAssembler_jump(g->jit);
            data->continueLabel = MacroAssembler_label(g->jit);
        }
    }
    for (Bank bank = GP; bank <= FP; bank++) {
        g->availableRegs[bank] = 0;
        Vector_for(&c->regsInPriorityOrder[bank], i)
            g->availableRegs[bank] |= RegisterSet_bit(c->regsInPriorityOrder[bank].data[i]);
    }
    g->currentAllocation = file;
    for (Reg reg = 0; reg < numberOfRegisters; reg++) {
        if (!file->at[reg])
            continue;
        dataOf(g, file->at[reg])->reg = reg;
        g->availableRegs[bankForReg(reg)] &= ~RegisterSet_bit(reg);
    }
    g->globalInstIndex++;
    freeDeadTmpsAtCurrentBlock(g);
}

static void generateBlock(GenerateAndAllocateRegisters *g, AirGenerationContext *context, RegisterFile *files)
{
    AirBasicBlock *block = context->currentBlock;
    beginBlock(g, context, &files[block->index]);
    Vector_for(&block->insts, instIndex) {
        context->indexInBlock = instIndex;
        g->inst = &block->insts.data[instIndex];
        bool needsToGenerate;
        allocateInst(g, &needsToGenerate);
        if (g->code->proc->needsUsedRegisters && g->inst->opcode == Air_Patch) {
            RegisterSet used = usedRegisters(g);
            AirInst_reportUsedRegisters(g->inst, &used);
        }
        if (AirInst_isTerminal(g->inst)) {
            Air_check(needsToGenerate, "a terminal that is left out");
            generateTerminal(g, context, files);
        } else {
            if (needsToGenerate)
                Air_check(!Jump_isSet(AirInst_generate(g->inst, g->jit, context)), "a jump in the middle of a block");
            handleClobber(g);
        }
        g->globalInstIndex++;
    }
    for (Reg reg = 0; reg < numberOfRegisters; reg++) {
        if (g->currentAllocation->at[reg])
            dataOf(g, g->currentAllocation->at[reg])->reg = InvalidReg;
    }
    g->globalInstIndex++;
}

static void flushBehindTerminalPatches(GenerateAndAllocateRegisters *g)
{
    Vector_for(&g->blocksAfterTerminalPatchForSpilling, i) {
        PatchSpillData *data = &g->blocksAfterTerminalPatchForSpilling.data[i];
        Jump_link(g->jit, data->jump);
        const AirArg *args = AirInst_args(&Vector_last(&data->from->insts));
        Vector_for(&data->defdTmps, n) {
            const AirArg *arg = &args[data->defdTmps.data[n].argIndex];
            if (arg->kind != AirArg_Tmp)
                continue;
            Air_check(AirTmp_isReg(arg->base), "a definition without a register");
            flush(g, data->defdTmps.data[n].tmp, AirTmp_reg(arg->base));
        }
        Jump_linkTo(g->jit, MacroAssembler_jump(g->jit), data->continueLabel);
    }
}

void GenerateAndAllocateRegisters_generate(GenerateAndAllocateRegisters *g, MacroAssembler *jit)
{
    AirCode *c = g->code;
    g->jit = jit;
    bool mayUseScratch = MacroAssembler_beginDisallowScratch(jit);
    buildLiveRanges(g);
    g->tmpsToRelease = Arena_allocate(g->arena, (g->globalInstIndex + 2) * sizeof *g->tmpsToRelease);
    g->nextToRelease = Arena_allocate(g->arena, g->numTmps * sizeof *g->nextToRelease);
    for (uint32_t i = 0; i < g->numTmps; i++) {
        uint32_t end = g->liveRangeEnd[i];
        if (!end)
            continue;
        g->nextToRelease[i] = g->tmpsToRelease[end + 1];
        g->tmpsToRelease[end + 1] = i + 1;
    }

    uint32_t numBlocks = c->blocks.size;
    RegisterFile *files = Arena_allocate(g->arena, numBlocks * sizeof *files);
    for (uint32_t i = 0; i < numEntrypoints(c); i++) {
        AirBasicBlock *block = entrypoint(c, i);
        LiveSet live = Liveness_liveAtHead(g->liveness, block->index);
        for (uint32_t n = LiveSet_next(&live, 0); n != NoNode; n = LiveSet_next(&live, n + 1)) {
            AirTmp tmp = AirTmp_tmpForLinearIndex(c, n);
            if (AirTmp_isReg(tmp))
                files[block->index].at[AirTmp_reg(tmp)] = tmp;
        }
    }

    AirGenerationContext context = { .code = c };
    context.blockLabels = Arena_allocate(g->arena, numBlocks * sizeof *context.blockLabels);
    context.isBound = Arena_allocate(g->arena, numBlocks * sizeof *context.isBound);
    context.blockJumps = Arena_allocate(g->arena, numBlocks * sizeof *context.blockJumps);
    g->globalInstIndex = 1;
    AirCode_forEachBlock(c, block) {
        context.currentBlock = block;
        context.nextBlock = AirCode_findNextBlock(c, block);
        context.indexInBlock = UINT32_MAX;
        generateBlock(g, &context, files);
    }
    flushBehindTerminalPatches(g);
    context.currentBlock = context.nextBlock = NULL;
    context.indexInBlock = UINT32_MAX;
    c->entrypointLabels.size = 0;
    for (uint32_t i = 0; i < numEntrypoints(c); i++)
        Vector_append(c->arena, &c->entrypointLabels, context.blockLabels[entrypoint(c, i)->index]);
    for (uint32_t i = 0; i < context.latePaths.size; i++)
        context.latePaths.data[i].run(jit, &context, context.latePaths.data[i].data);
    MacroAssembler_endScratchScope(jit, mayUseScratch);
}

void Air_generateAndAllocateRegisters(AirCode *c, MacroAssembler *jit)
{
    GenerateAndAllocateRegisters *g = GenerateAndAllocateRegisters_new(c);
    GenerateAndAllocateRegisters_prepareForGeneration(g);
    GenerateAndAllocateRegisters_generate(g, jit);
}
