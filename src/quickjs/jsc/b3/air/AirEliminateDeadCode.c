/// JavaScriptCore: b3/air/AirEliminateDeadCode.cpp (BSD, two clauses). Written anew in C.
///
/// A name or spill slot lives if a living instruction mentions it. An instruction lives if it does something that its operands do not say, or writes something that lives. What is not known to live after
/// the first walk is asked again until nothing changes: twice from the end to the beginning, then once the other way.
#include "AirInternal.h"

typedef struct DeadCode { AirCode *code; Arena *arena; BitVector tmps, slots; bool storesToLive; Vector(AirInst *) candidates; } DeadCode;

static void isArgLive(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    DeadCode *d = data;
    if (!AirArg_isAnyDef(role) || role == AirArg_Scratch)
        return;
    if (arg->kind == AirArg_Tmp)
        d->storesToLive |= AirTmp_isReg(arg->base) || BitVector_get(&d->tmps, AirTmp_linearIndex(d->code, arg->base));
    else if (arg->kind == AirArg_Stack)
        d->storesToLive |= !AirStackSlot_isSpill(arg->slot) || BitVector_get(&d->slots, arg->slot->index);
    else
        d->storesToLive = true;
}
static bool isLiveByDefs(DeadCode *d, AirInst *inst)
{
    d->storesToLive = false;
    AirInst_forEachArg(inst, isArgLive, d);
    return d->storesToLive;
}

static void markTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    DeadCode *d = data;
    if (!AirTmp_isReg(*tmp))
        BitVector_set(d->arena, &d->tmps, AirTmp_linearIndex(d->code, *tmp));
}
static void markArgsLive(DeadCode *d, AirInst *inst)
{
    AirArg *args = AirInst_args(inst);
    for (uint32_t i = 0; i < inst->numArgs; i++) {
        if (args[i].kind == AirArg_Stack && AirStackSlot_isSpill(args[i].slot))
            BitVector_set(d->arena, &d->slots, args[i].slot->index);
        AirArg_forEachTmp(&args[i], AirArg_Use, GP, Width64, markTmp, d);
    }
}
static bool becomesLive(DeadCode *d, AirInst *inst)
{
    if (!isLiveByDefs(d, inst))
        return false;
    markArgsLive(d, inst);
    return true;
}

/// Both keep the order of those that stay, the last instruction first.
static bool runBackward(DeadCode *d)
{
    uint32_t kept = 0, before = d->candidates.size;
    Vector_for(&d->candidates, i) {
        AirInst *inst = d->candidates.data[i];
        if (!becomesLive(d, inst))
            d->candidates.data[kept++] = inst;
    }
    d->candidates.size = kept;
    return kept != before;
}
static bool runForward(DeadCode *d)
{
    uint32_t first = d->candidates.size, before = first;
    for (uint32_t i = before; i--;) {
        AirInst *inst = d->candidates.data[i];
        if (!becomesLive(d, inst))
            d->candidates.data[--first] = inst;
    }
    memmove(d->candidates.data, d->candidates.data + first, (before - first) * sizeof *d->candidates.data);
    d->candidates.size = before - first;
    return first;
}

static bool eliminate(DeadCode *d)
{
    AirCode *c = d->code;
    for (uint32_t b = c->blocks.size; b--;) {
        AirBasicBlock *block = c->blocks.data[b];
        for (uint32_t i = block ? block->insts.size : 0; i--;) {
            AirInst *inst = &block->insts.data[i];
            if (AirInst_hasNonArgEffects(inst) || isLiveByDefs(d, inst))
                markArgsLive(d, inst);
            else
                Vector_append(d->arena, &d->candidates, inst);
        }
    }
    while (runBackward(d) && runBackward(d) && runForward(d))
        continue;
    if (!d->candidates.size)
        return false;
    Vector_for(&d->candidates, i)
        *d->candidates.data[i] = (AirInst){ 0 };
    AirCode_forEachBlock(c, block) {
        uint32_t kept = 0;
        Vector_for(&block->insts, i) {
            AirInst inst = block->insts.data[i];
            if (inst.opcode != Air_Padding || inst.numArgs || inst.origin)
                block->insts.data[kept++] = inst;
        }
        block->insts.size = kept;
    }
    return true;
}

bool Air_eliminateDeadCode(AirCode *c)
{
    AirPhaseScope_begin(c, "eliminateDeadCode");
    Arena arena;
    Arena_begin(&arena);
    DeadCode d = { .code = c, .arena = &arena };
    BitVector_ensure(&arena, &d.tmps, AirTmp_linearIndexEnd(c));
    bool changed = eliminate(&d);
    Arena_end(&arena);
    AirPhaseScope_end(c);
    return changed;
}
