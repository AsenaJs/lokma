/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp (BSD, two clauses). Written anew in C. What a name costs that goes to the stack: its slot stands in the instruction where that is allowed, a
/// constant is written anew, else a name that lives for this instruction only is loaded in front of it or stored behind it.
#include "AirGreedyAllocator.h"

static uint32_t stackSlotMinimumWidth(Width width) { return width <= Width32 ? 4 : width <= Width64 ? 8 : 16; }

AirOpcode GreedyAllocator_moveOpcode(const GreedyAllocator *g, AirTmp tmp)
{
    bool isGP = AirTmp_isGP(tmp);
    switch (stackSlotMinimumWidth(AirTmpWidth_requiredWidth(&g->tmpWidth, tmp))) {
    case 4:
        return isGP ? Air_Move32 : Air_MoveFloat;
    case 8:
        return isGP ? Air_Move : Air_MoveDouble;
    }
    Greedy_assert(!isGP);
    return Air_MoveVector;
}

/// The code is written for all names at once when the queue is empty. The names in the holes of one that was cut around clobbers are not needed any more.
void GreedyAllocator_spill(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data)
{
    Air_check(data->spillability != Spillability_Unspillable, "greedy allocator: a name goes to the stack that must not");
    Greedy_assert(data->assigned == InvalidReg);
    data->stage = Stage_Spilled;
    Greedy_count(AirTmp_bank(tmp), numSpilledTmps, 1);
    if (data->splitAroundClobbersMetadataIndex) {
        const AroundClobbersSplitMetadata *metadata = &g->aroundClobbersMetadata.data[data->splitAroundClobbersMetadataIndex];
        Greedy_assert(metadata->originalTmp == tmp);
        Vector_for(&metadata->splits, i) {
            AirTmp gapTmp = metadata->splits.data[i];
            GreedyTmpData *gapData = GreedyAllocator_data(g, gapTmp);
            if (gapData->assigned != InvalidReg)
                GreedyAllocator_evict(g, gapTmp, gapData, gapData->assigned);
            gapData->stage = Stage_Replaced;
        }
    }
    g->needsEmitSpillCode = true;
    GreedyTmpData_validate(data);
}

typedef struct SpillInst {
    GreedyAllocator *g;
    AirBasicBlock *block;
    AirInst *inst;
    uint32_t instIndex;
    Point positionOfEarly;
    Bank bank;
    bool maybeCoalescable, useMove32IfDidSpill, didSpill, doKillInst;
    AirTmp scratchForTmp;
} SpillInst;

static bool isMoveOpcode(uint32_t opcode)
{
    return opcode == Air_Move || opcode == Air_Move32 || opcode == Air_MoveDouble || opcode == Air_MoveFloat || opcode == Air_MoveVector;
}

static AirStackSlot *spilledIn(const SpillInst *s, const AirArg *arg) { return AirArg_isTmp(arg) ? GreedyAllocator_spillSlot(s->g, arg->base) : NULL; }

/// The slot, or the constant, in place of the name.
static void spillInPlace(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    SpillInst *s = data;
    GreedyAllocator *g = s->g;
    AirInst *inst = s->inst;
    AirArg *args = AirInst_args(inst);
    if (!AirArg_isTmp(arg) || bank != s->bank)
        return;
    AirStackSlot *spilled = spilledIn(s, arg);
    if (!spilled)
        return;
    bool needScratchIfSpilledInPlace = false;
    if (!AirInst_admitsStack(inst, (uint32_t)(arg - args))) {
        if (!isMoveOpcode(inst->opcode) || inst->numArgs != 2)
            return;
        const AirArg *other = &args[(arg - args) ^ 1];
        if (other->kind != AirArg_Stack || !AirStackSlot_isSpill(other->slot))
            return;
        needScratchIfSpilledInPlace = true;
    }
    Greedy_assert(!AirArg_isColdUse(role) || GreedyAllocator_data(g, arg->base)->hasColdUse);
    if (!AirArg_isColdUse(role) && GreedyAllocator_isConstDef(g, arg->base)) {
        if (s->bank != GP)
            return;
        int64_t value = (int64_t)g->useCounts.constants[GP][AirTmp_absoluteIndex(arg->base)][0];
        AirArg old = *arg;
        *arg = AirArg_isValidImmForm(value) ? AirArg_imm(value) : AirArg_bigImm(value);
        if (AirInst_isValidForm(inst))
            Greedy_count(GP, numRematerializeConst, 1);
        else
            *arg = old;
        return;
    }
    AirArg spilledArg = AirArg_stack(spilled, 0);
    if (AirArg_isZDef(role) && (UINT32_C(1) << width) < spilled->byteSize && (!s->maybeCoalescable || !AirArg_equals(&spilledArg, &args[0]))) {
        Greedy_count(s->bank, numInPlaceSpillGiveUpSpillWidth, 1);
        return;
    }
    uint32_t bytes = s->useMove32IfDidSpill ? 4 : UINT32_C(1) << width;
    if (spilled->byteSize < bytes)
        spilled->byteSize = bytes;
    s->didSpill = true;
    if (needScratchIfSpilledInPlace)
        s->scratchForTmp = arg->base;
    *arg = spilledArg;
    Greedy_count(s->bank, numInPlaceSpill, 1);
}

static bool tryRematerialize(SpillInst *s, AirTmp originalTmp, AirTmp tmp)
{
    GreedyAllocator *g = s->g;
    if (!GreedyAllocator_isConstDef(g, originalTmp))
        return false;
    uint32_t index = AirTmp_absoluteIndex(originalTmp);
    const uint64_t *constant = g->useCounts.constants[s->bank][index];
    AirArg imm = { 0 };
    AirOpcode move = Air_Move;
    if (s->bank == GP)
        imm = AirArg_isValidImmForm((int64_t)constant[0]) ? AirArg_imm((int64_t)constant[0]) : AirArg_bigImm((int64_t)constant[0]);
    else if (g->useCounts.fpConstantWidths[index] == Width32) {
        move = Air_MoveFloat;
        if (AirArg_isValidFPImm32Form((int64_t)constant[0]))
            imm = AirArg_fpImm32((int64_t)constant[0]);
    } else if (g->useCounts.fpConstantWidths[index] == Width64) {
        move = Air_MoveDouble;
        if (AirArg_isValidFPImm64Form((int64_t)constant[0]))
            imm = AirArg_fpImm64((int64_t)constant[0]);
    } else {
        move = Air_MoveVector;
        if (AirArg_isValidFPImm128Form(constant[0], constant[1]))
            imm = AirArg_fpImm128(constant[0], constant[1]);
    }
    if (imm.kind == AirArg_Invalid || !Air_isValidFormOf(move, imm.kind, AirArg_Tmp)) {
        Air_check(s->bank == FP, "greedy allocator: a number that no move takes");
        return false;
    }
    GreedyAllocator_insertMove(g, s->block, s->instIndex, SpillMoveFrom, move, s->inst->origin, imm, AirArg_tmp(tmp));
    Greedy_count(s->bank, numRematerializeConst, 1);
    return true;
}

static void spillThroughRegister(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)width;
    SpillInst *s = data;
    GreedyAllocator *g = s->g;
    if (AirTmp_isReg(*tmp) || bank != s->bank)
        return;
    AirStackSlot *spilled = GreedyAllocator_spillSlot(g, *tmp);
    if (!spilled)
        return;
    AirTmp originalTmp = *tmp;
    AirOpcode move = GreedyAllocator_moveOpcode(g, originalTmp);
    bool isConstant = GreedyAllocator_isConstDef(g, originalTmp);
    Greedy_assert(!isConstant || !AirArg_isAnyUse(role) || !AirArg_isAnyDef(role));
    bool canKillDef = isConstant && !GreedyAllocator_data(g, originalTmp)->hasColdUse;
    if (AirArg_isAnyUse(role) || (!canKillDef && AirArg_isAnyDef(role)))
        *tmp = GreedyAllocator_addSpillTmpWithInterval(g, originalTmp, Interval_forSpill(s->positionOfEarly, role));
    if (role == AirArg_Scratch)
        return;
    AirArg slot = AirArg_stack(spilled, 0);
    if (AirArg_isAnyUse(role) && !tryRematerialize(s, originalTmp, *tmp)) {
        GreedyAllocator_insertMove(g, s->block, s->instIndex, SpillMoveFrom, move, s->inst->origin, slot, AirArg_tmp(*tmp));
        Greedy_count(bank, numLoadSpill, 1);
    }
    if (!AirArg_isAnyDef(role))
        return;
    if (canKillDef) {
        Greedy_assert(isMoveOpcode(s->inst->opcode) && AirArg_isSomeImm(&s->inst->inlined[0]) && s->inst->inlined[1].base == originalTmp);
        s->doKillInst = true;
        return;
    }
    GreedyAllocator_insertMove(g, s->block, s->instIndex + 1, SpillMoveTo, move, s->inst->origin, AirArg_tmp(*tmp), slot);
    Greedy_count(bank, numStoreSpill, 1);
}

static bool mentionsSpilledTmp(const SpillInst *s)
{
    for (AirTmpWalk w = AirTmpWalk_begin(s->inst); AirTmpWalk_next(&w);) {
        if (AirTmp_bank(*w.tmp) == s->bank && GreedyAllocator_spillSlot(s->g, *w.tmp))
            return true;
    }
    return false;
}

/// A move from slot to slot. To itself it goes; else it takes a third operand as scratch, and a Padding stands in front: between two such moves the scratch of the one is read late and that of the other
/// written early, which Liveness would take for the same moment.
static void spillMoveBetweenSlots(SpillInst *s)
{
    AirInst *inst = s->inst;
    if (s->maybeCoalescable && AirArg_equals(&inst->inlined[0], &inst->inlined[1])) {
        *inst = (AirInst){ 0 };
        Greedy_count(s->bank, numCoalescedStackSlotMoves, 1);
        return;
    }
    AirTmp scratch = GreedyAllocator_addSpillTmpWithInterval(s->g, s->scratchForTmp, Interval_forSpill(s->positionOfEarly, AirArg_Scratch));
    AirInst_setArgs(s->g->code, inst, 3, (AirArg[]){ inst->inlined[0], inst->inlined[1], AirArg_tmp(scratch) });
    Greedy_count(s->bank, numMoveSpillSpillInsts, 1);
    Greedy_assert(AirInst_isValidForm(inst));
    AirInsertionSet_insertInst(&s->g->insertionSets[s->block->index], s->instIndex, SpillMoveFrom, (AirInst){ .opcode = Air_Padding, .origin = inst->origin });
}

static void emitSpillCodeFor(SpillInst *s)
{
    AirInst *inst = s->inst;
    if (!mentionsSpilledTmp(s))
        return;
    if (s->bank == GP && inst->opcode == Air_Move) {
        const AirArg *args = AirInst_args(inst);
        const AirStackSlot *slot = spilledIn(s, &args[1]);
        if (!slot)
            slot = spilledIn(s, &args[0]);
        s->useMove32IfDidSpill = slot && slot->byteSize == 4;
    }
    s->maybeCoalescable = GreedyAllocator_mayBeCoalescable(s->g, inst);
    AirInst_forEachArg(inst, spillInPlace, s);
    if (s->didSpill && s->useMove32IfDidSpill)
        inst->opcode = Air_Move32;
    if (s->scratchForTmp) {
        spillMoveBetweenSlots(s);
        return;
    }
    AirInst_forEachTmp(inst, spillThroughRegister, s);
    if (s->doKillInst)
        *inst = (AirInst){ 0 };
    else
        Greedy_assert(AirInst_isValidForm(inst));
}

/// Earlier rounds have been here too: whoever was spilled then stands in no instruction any more. What is put in waits in `insertionSets`, so that the points stay.
void GreedyAllocator_emitSpillCodeAndEnqueueNewTmps(GreedyAllocator *g, Bank bank)
{
    for (uint32_t index = AirTmp_registers; index < g->map[bank].size; index++) {
        GreedyTmpData *data = &g->map[bank].data[index];
        if (data->stage != Stage_Spilled)
            continue;
        GreedyAllocator_ensureSpillSlotTableEntry(g, data);
        AirStackSlot **slot = &g->spillSlotTable.data[data->spillSlotTableIndex];
        if (!*slot) {
            *slot = AirCode_addStackSlot(g->code, stackSlotMinimumWidth(AirTmpWidth_requiredWidth(&g->tmpWidth, AirTmp_tmpForAbsoluteIndex(bank, index))), StackSlotKind_Spill);
            Greedy_count(bank, numSpillStackSlots, 1);
        }
    }
    AirCode_forEachBlock(g->code, block) {
        Point head = GreedyAllocator_positionOfHead(g, block);
        Vector_for(&block->insts, i)
            emitSpillCodeFor(&(SpillInst){ .g = g, .block = block, .inst = &block->insts.data[i], .instIndex = i, .positionOfEarly = Point_positionOfEarly(head, i), .bank = bank });
    }
}
