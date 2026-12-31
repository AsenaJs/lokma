/// JavaScriptCore: b3/air/AirTmpWidth.h, AirTmpWidth.cpp, AirTmpWidthInlines.h, AirInstAnalyzer.h (BSD, two clauses). Written anew in C.
#include "AirInstAnalyzer.h"

typedef struct VisitTmp { AirInstAnalyzer *const *analyzers; uint32_t count; bool wantsTmps[2]; } VisitTmp;
static void visitTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    const VisitTmp *v = data;
    for (uint32_t n = 0; n < v->count; n++) {
        if (v->wantsTmps[n])
            v->analyzers[n]->visitTmp(v->analyzers[n], *tmp, role, bank, width);
    }
}

void AirInstAnalyzer_run(AirCode *c, AirInstAnalyzer *const *analyzers, uint32_t count)
{
    Air_check(count <= 2, "too many analyses for one walk");
    for (uint32_t n = 0; n < count; n++)
        analyzers[n]->prepare(analyzers[n], c);
    AirCode_forEachBlock(c, block) {
        for (uint32_t n = 0; n < count; n++) {
            if (analyzers[n]->startBlock)
                analyzers[n]->startBlock(analyzers[n], block);
        }
        Vector_for(&block->insts, i) {
            AirInst *inst = &block->insts.data[i];
            VisitTmp visit = { analyzers, count, { false, false } };
            bool isWanted = false;
            for (uint32_t n = 0; n < count; n++)
                isWanted |= visit.wantsTmps[n] = !analyzers[n]->visitInst(analyzers[n], inst);
            if (isWanted)
                AirInst_forEachTmp(inst, visitTmp, &visit);
        }
    }
    for (uint32_t n = 0; n < count; n++)
        analyzers[n]->finish(analyzers[n]);
}

static AirWidths *widthsOf(AirTmpWidth *w, AirTmp tmp)
{
    __auto_type of = &w->of[AirTmp_isGP(tmp) ? GP : FP];
    uint32_t index = AirTmp_absoluteIndex(tmp);
    Air_check(index < of->size, "a name without a width");
    return &of->data[index];
}

static void widen(uint8_t *width, Width to)
{
    if (*width < to)
        *width = (uint8_t)to;
}

static void prepare(AirInstAnalyzer *base, AirCode *c)
{
    AirTmpWidthAnalyzer *a = (AirTmpWidthAnalyzer *)base;
    static const Width minimum[] = { [GP] = Width8, [FP] = Width32 };
    a->conservative[GP] = Width64;
    a->conservative[FP] = c->proc->usesSIMD ? Width128 : Width64;
    for (Bank bank = GP; bank <= FP; bank++) {
        __auto_type of = &a->widths->of[bank];
        uint32_t size = AirTmp_absoluteIndexEnd(c, bank);
        Vector_reserve(a->arena, of, size);
        of->size = size;
        for (uint32_t i = 0; i < size; i++)
            of->data[i] = (AirWidths){ (uint8_t)minimum[bank], (uint8_t)minimum[bank] };
        for (uint64_t left = (bank == GP ? RegisterSet_allGPRs() : RegisterSet_allFPRs()).bits; left; left &= left - 1)
            *widthsOf(a->widths, AirTmp_fromReg((Reg)__builtin_ctzll(left))) = (AirWidths){ (uint8_t)a->conservative[bank], (uint8_t)a->conservative[bank] };
    }
}

/// All but a Move from name to name, which finish() has to go through again and again, and a small number.
static bool visitInst(AirInstAnalyzer *base, const AirInst *inst)
{
    AirTmpWidthAnalyzer *a = (AirTmpWidthAnalyzer *)base;
    if (inst->opcode != Air_Move)
        return false;
    const AirArg *args = AirInst_args((AirInst *)inst);
    if (args[1].kind != AirArg_Tmp)
        return false;
    if (args[0].kind == AirArg_Tmp) {
        Vector_append(a->arena, &a->moves[AirArg_bank(&args[1])], (AirTmpMove){ args[0].base, args[1].base });
        return true;
    }
    if (args[0].kind == AirArg_Imm && args[0].value >= 0) {
        int64_t value = args[0].value;
        widen(&widthsOf(a->widths, args[1].base)->def, value <= INT8_MAX ? Width8 : value <= INT16_MAX ? Width16 : value <= INT32_MAX ? Width32 : Width64);
        return true;
    }
    return false;
}

static void visitName(AirInstAnalyzer *base, AirTmp tmp, AirArgRole role, Bank bank, Width width)
{
    AirTmpWidthAnalyzer *a = (AirTmpWidthAnalyzer *)base;
    AirWidths *widths = widthsOf(a->widths, tmp);
    if (AirArg_isAnyUse(role))
        widen(&widths->use, width);
    if (AirArg_isZDef(role))
        widen(&widths->def, width);
    else if (AirArg_isAnyDef(role))
        widths->def = (uint8_t)a->conservative[bank];
}

/// What the source may hold flows forwards, what is read of the target flows backwards.
static void finish(AirInstAnalyzer *base)
{
    AirTmpWidthAnalyzer *a = (AirTmpWidthAnalyzer *)base;
    for (Bank bank = GP; bank <= FP; bank++) {
        for (bool isChanged = true; isChanged;) {
            isChanged = false;
            Vector_for(&a->moves[bank], i) {
                AirWidths *src = widthsOf(a->widths, a->moves[bank].data[i].src), *dst = widthsOf(a->widths, a->moves[bank].data[i].dst);
                if (dst->def < src->def) {
                    dst->def = src->def;
                    isChanged = true;
                }
                if (src->use < dst->use) {
                    src->use = dst->use;
                    isChanged = true;
                }
            }
        }
    }
}

AirTmpWidthAnalyzer AirTmpWidthAnalyzer_make(Arena *arena, AirTmpWidth *widths)
{
    return (AirTmpWidthAnalyzer){ .base = { prepare, NULL, visitInst, visitName, finish }, .arena = arena, .widths = widths };
}

void AirTmpWidth_recompute(Arena *arena, AirCode *c, AirTmpWidth *widths) { Air_analyzeCode(arena, c, widths, NULL); }

void AirTmpWidth_setWidths(Arena *arena, AirTmpWidth *w, AirTmp tmp, Width use, Width def)
{
    __auto_type of = &w->of[AirTmp_isGP(tmp) ? GP : FP];
    while (of->size <= AirTmp_absoluteIndex(tmp))
        Vector_append(arena, of, (AirWidths){ Width8, Width8 });
    *widthsOf(w, tmp) = (AirWidths){ (uint8_t)use, (uint8_t)def };
}

void Air_analyzeCode(Arena *arena, AirCode *c, AirTmpWidth *widths, AirUseCounts *counts)
{
    AirTmpWidthAnalyzer width = AirTmpWidthAnalyzer_make(arena, widths);
    AirUseCountsAnalyzer count = AirUseCountsAnalyzer_make(arena, counts);
    AirInstAnalyzer *analyzers[2];
    uint32_t number = 0;
    if (widths) {
        *widths = (AirTmpWidth){ 0 };
        analyzers[number++] = &width.base;
    }
    if (counts) {
        *counts = (AirUseCounts){ 0 };
        analyzers[number++] = &count.base;
    }
    AirInstAnalyzer_run(c, analyzers, number);
}
