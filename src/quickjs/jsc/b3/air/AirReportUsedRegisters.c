/// JavaScriptCore: b3/air/AirReportUsedRegisters.cpp (BSD, two clauses). Written anew in C. Tells each Patch which registers hold something behind it, and takes out what only writes registers that hold
/// nothing: they would count as used.
#include "AirInternal.h"

typedef struct Killing { const AirRegLocalCalc *live; bool canDelete; } Killing;
static void canDeleteArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    Killing *k = data;
    if (AirArg_isEarlyDef(role) || (AirArg_isLateDef(role) && (!AirArg_isReg(arg) || AirRegLocalCalc_isLive(k->live, AirTmp_reg(arg->base)))))
        k->canDelete = false;
}

bool Air_reportUsedRegisters(AirCode *c)
{
    AirPhaseScope_begin(c, "reportUsedRegisters");
    Air_padInterference(c);
    Arena arena;
    Arena_begin(&arena);
    AirRegLiveness liveness;
    AirRegLiveness_compute(&arena, c, &liveness);
    bool changed = false;
    AirCode_forEachBlock(c, block) {
        AirRegLocalCalc live = AirRegLocalCalc_begin(&liveness, block);
        uint32_t size = block->insts.size, first = size;
        for (uint32_t i = size; i--;) {
            AirInst inst = block->insts.data[i];
            Killing k = { &live, !AirInst_hasNonArgEffects(&inst) };
            if (k.canDelete)
                AirInst_forEachArg(&inst, canDeleteArg, &k);
            if (inst.opcode == Air_Patch)
                AirInst_reportUsedRegisters(&inst, &live.live);
            if (!k.canDelete)
                block->insts.data[--first] = inst;
            AirRegLocalCalc_execute(&live, i);
        }
        memmove(block->insts.data, block->insts.data + first, (size - first) * sizeof *block->insts.data);
        block->insts.size = size - first;
        if (first && size - first <= 1)
            changed = true;
    }
    Arena_end(&arena);
    AirPhaseScope_end(c);
    return changed;
}
