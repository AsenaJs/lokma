/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp (BSD, two clauses). Written anew in C. The checks of the greedy allocator behind Options.airValidateGreedRegAlloc, and its dump. Test builds only.
#include "AirGreedyAllocator.h"

#ifdef LOKMA_JIT_TESTS
static void printToStderr(void *data, const char *text)
{
    (void)data;
    fputs(text, stderr);
}

static const char *const stageNames[] = { "New", "Unspillable", "TryAllocate", "TrySplit", "Spill", "Assigned", "Coalesced", "Spilled", "Replaced" };

void GreedyAllocator_dump(const GreedyAllocator *g)
{
    AirCode_dump(g->code, printToStderr, NULL);
    for (Bank bank = GP; bank <= FP; bank++) {
        Vector_for(&g->map[bank], i) {
            const GreedyTmpData *data = &g->map[bank].data[i];
            if (!data->liveRange.size)
                continue;
            fputs("    ", stderr);
            AirTmp_dump(AirTmp_tmpForAbsoluteIndex(bank, i), printToStderr, NULL);
            fprintf(stderr, ": %s, assigned %d, preferred %d, cost %g, spillability %d, {", stageNames[data->stage], data->assigned, data->preferredReg, (double)data->useDefCost, data->spillability);
            Vector_for(&data->liveRange.intervals, n)
                fprintf(stderr, " %u-%u", data->liveRange.intervals.data[n].begin, data->liveRange.intervals.data[n].end);
            fprintf(stderr, " } partners");
            Vector_for(&data->coalescables, n)
                fprintf(stderr, " %d", data->coalescables.data[n].tmp);
            fputs("\n", stderr);
        }
    }
}

_Noreturn static void fail(const GreedyAllocator *g, const char *what, const AirBasicBlock *block, uint32_t instIndex, AirTmp a, AirTmp b)
{
    GreedyAllocator_dump(g);
    fprintf(stderr, "AIR GREEDY REGISTER ALLOCATION VALIDATION FAILURE: %s, in #%u at %u: ", what, block->index, instIndex);
    AirTmp_dump(a, printToStderr, NULL);
    fputs(" and ", stderr);
    AirTmp_dump(b, printToStderr, NULL);
    fputs("\n", stderr);
    abort();
}

void GreedyAllocator_validateFusedAnalyses(GreedyAllocator *g)
{
    AirTmpWidth widths = { 0 };
    AirUseCounts counts = { 0 };
    AirTmpWidth_recompute(g->arena, g->code, &widths);
    AirUseCounts_compute(g->arena, g->code, &counts);
    for (Bank bank = GP; bank <= FP; bank++) {
        for (uint32_t i = 0; i < AirTmp_absoluteIndexEnd(g->code, bank); i++) {
            AirTmp tmp = AirTmp_tmpForAbsoluteIndex(bank, i);
            Greedy_assert(AirTmpWidth_useWidth(&g->tmpWidth, tmp) == AirTmpWidth_useWidth(&widths, tmp) && AirTmpWidth_defWidth(&g->tmpWidth, tmp) == AirTmpWidth_defWidth(&widths, tmp));
            Greedy_assert(g->useCounts.warmUsesAndDefs[bank][i] == counts.warmUsesAndDefs[bank][i]);
            Greedy_assert(GreedyAllocator_isConstDef(g, tmp) == BitVector_get(&counts.isConstDef[bank], i));
        }
    }
}

typedef struct DefCheck { GreedyAllocator *g; Bank bank; const uint32_t *tmpToGroup; const LiveSet *live; const AirBasicBlock *block; uint32_t instIndex; bool early; } DefCheck;
static void checkDef(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)width;
    const DefCheck *c = data;
    if (bank != c->bank || AirTmp_isReg(*tmp) || !(c->early ? AirArg_isEarlyDef(role) : AirArg_isLateDef(role)))
        return;
    uint32_t group = c->tmpToGroup[AirTmp_tmpIndex(*tmp)];
    for (uint32_t i = LiveSet_next(c->live, AirTmp_registers); group != UINT32_MAX && i != NoNode; i = LiveSet_next(c->live, i + 1)) {
        AirTmp live = AirTmp_tmpForAbsoluteIndex(bank, i);
        if (live != *tmp && c->tmpToGroup[AirTmp_tmpIndex(live)] == group)
            fail(c->g, "a member of a group is written while another one lives", c->block, c->instIndex, *tmp, live);
    }
}

void GreedyAllocator_validateCoalescing(GreedyAllocator *g, Bank bank, const uint32_t *tmpToGroup)
{
    Liveness *liveness = AirLiveness_newForTmps(g->arena, g->code, bank);
    AirCode_forEachBlock(g->code, block) {
        LivenessLocalCalc_begin(liveness, block->index);
        for (uint32_t i = block->insts.size; i--;) {
            AirInst *inst = &block->insts.data[i];
            bool isSameGroupMove = false;
            if (GreedyAllocator_mayBeCoalescable(g, inst)) {
                AirTmp from = inst->inlined[0].base, to = inst->inlined[1].base;
                isSameGroupMove = !AirTmp_isReg(from) && !AirTmp_isReg(to) && AirTmp_bank(from) == bank && tmpToGroup[AirTmp_tmpIndex(from)] != UINT32_MAX
                    && tmpToGroup[AirTmp_tmpIndex(from)] == tmpToGroup[AirTmp_tmpIndex(to)];
            }
            DefCheck check = { g, bank, tmpToGroup, &liveness->workset, block, i, false };
            if (!isSameGroupMove)
                AirInst_forEachTmp(inst, checkDef, &check);
            LivenessLocalCalc_execute(liveness, block->index, i);
            check.early = true;
            if (!isSameGroupMove)
                AirInst_forEachTmp(inst, checkDef, &check);
        }
    }
}

static bool isCoalescedWithPinned(const GreedyAllocator *g, Reg reg, AirTmp tmp)
{
    const Coalescables *partners = &GreedyAllocator_data(g, AirTmp_fromReg(reg))->coalescables;
    if (tmp == AirTmp_fromReg(reg))
        return true;
    Vector_for(partners, i) {
        if (partners->data[i].tmp == tmp)
            return true;
    }
    return false;
}

static void checkConflicts(GreedyAllocator *g, Bank bank, const LiveSet *live, const AirBasicBlock *block, uint32_t instIndex)
{
    AirTmp holder[64] = { 0 };
    for (uint32_t i = LiveSet_next(live, 0); i != NoNode; i = LiveSet_next(live, i + 1)) {
        AirTmp tmp = AirTmp_tmpForAbsoluteIndex(bank, i);
        Reg reg = GreedyAllocator_assignedReg(g, tmp);
        if (reg == InvalidReg)
            continue;
        if (holder[reg] && !(GreedyAllocator_isPinned(g, reg) && isCoalescedWithPinned(g, reg, tmp) && isCoalescedWithPinned(g, reg, holder[reg])))
            fail(g, "two names that live have the same register", block, instIndex, holder[reg], tmp);
        holder[reg] = tmp;
    }
}

void GreedyAllocator_validateAssignments(GreedyAllocator *g, Bank bank)
{
    Liveness *liveness = AirLiveness_newForTmps(g->arena, g->code, bank);
    AirCode_forEachBlock(g->code, block) {
        LivenessLocalCalc_begin(liveness, block->index);
        for (uint32_t i = block->insts.size; i--;) {
            checkConflicts(g, bank, &liveness->workset, block, i);
            LivenessLocalCalc_execute(liveness, block->index, i);
        }
        checkConflicts(g, bank, &liveness->workset, block, 0);
    }
}
#endif
