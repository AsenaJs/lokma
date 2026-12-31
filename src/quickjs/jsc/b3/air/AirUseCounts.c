/// JavaScriptCore: b3/air/AirUseCounts.h (BSD, two clauses). Written anew in C.
#include "AirInstAnalyzer.h"
#include "options.h"

static void findFastBlocks(AirUseCountsAnalyzer *a, AirCode *c)
{
    Vector(AirBasicBlock *) worklist = { 0 };
    BitVector_ensure(a->arena, &a->fastBlocks, c->blocks.size);
    BitVector_set(a->arena, &a->fastBlocks, 0);
    Vector_append(a->arena, &worklist, c->blocks.data[0]);
    while (worklist.size) {
        const AirBasicBlock *block = Vector_takeLast(&worklist);
        Vector_for(&block->successors, i) {
            AirFrequentedBlock successor = block->successors.data[i];
            if (successor.frequency == FrequencyClass_Rare || BitVector_get(&a->fastBlocks, successor.block->index))
                continue;
            BitVector_set(a->arena, &a->fastBlocks, successor.block->index);
            Vector_append(a->arena, &worklist, successor.block);
        }
    }
}

static void prepare(AirInstAnalyzer *base, AirCode *c)
{
    AirUseCountsAnalyzer *a = (AirUseCountsAnalyzer *)base;
    findFastBlocks(a, c);
    for (Bank bank = GP; bank <= FP; bank++) {
        uint32_t size = AirTmp_absoluteIndexEnd(c, bank);
        a->counts->warmUsesAndDefs[bank] = Arena_allocate(a->arena, size * sizeof *a->counts->warmUsesAndDefs[bank]);
        a->counts->constants[bank] = Arena_allocate(a->arena, size * sizeof *a->counts->constants[bank]);
        BitVector_ensure(a->arena, &a->counts->isConstDef[bank], size);
        BitVector_ensure(a->arena, &a->isNonConstDef[bank], size);
    }
    a->counts->fpConstantWidths = Arena_allocate(a->arena, AirTmp_absoluteIndexEnd(c, FP));
}

static void startBlock(AirInstAnalyzer *base, const AirBasicBlock *block)
{
    AirUseCountsAnalyzer *a = (AirUseCountsAnalyzer *)base;
    a->frequency = block->frequency;
    if (!BitVector_get(&a->fastBlocks, block->index))
        a->frequency *= Options.rareBlockPenalty;
}

static void countOne(AirUseCountsAnalyzer *a, Bank bank, uint32_t index)
{
    float *count = &a->counts->warmUsesAndDefs[bank][index];
    *count = (float)(*count + a->frequency);
}

/// A constant that is moved into a name is counted here, to keep the constant.
static bool visitInst(AirInstAnalyzer *base, const AirInst *inst)
{
    AirUseCountsAnalyzer *a = (AirUseCountsAnalyzer *)base;
    Bank bank;
    Width width;
    if (inst->opcode == Air_Move || inst->opcode == Air_Move32)
        bank = GP, width = Width64;
    else if (inst->opcode == Air_MoveFloat)
        bank = FP, width = Width32;
    else if (inst->opcode == Air_MoveDouble)
        bank = FP, width = Width64;
    else if (inst->opcode == Air_MoveVector)
        bank = FP, width = Width128;
    else
        return false;
    const AirArg *args = AirInst_args((AirInst *)inst);
    if (!AirArg_isSomeImm(&args[0]) || args[1].kind != AirArg_Tmp || (AirTmp_isGP(args[1].base) ? GP : FP) != bank)
        return false;
    uint32_t index = AirTmp_absoluteIndex(args[1].base);
    AirUseCounts *counts = a->counts;
    if (!BitVector_get(&counts->isConstDef[bank], index)) {
        BitVector_set(a->arena, &counts->isConstDef[bank], index);
        uint64_t *constant = counts->constants[bank][index];
        if (args[0].kind == AirArg_FPImm128) {
            constant[0] = args[0].lower;
            constant[1] = args[0].upper;
        } else
            constant[0] = inst->opcode == Air_Move32 ? (uint32_t)args[0].value : (uint64_t)args[0].value;
        if (bank == FP)
            counts->fpConstantWidths[index] = (uint8_t)width;
    } else
        BitVector_set(a->arena, &a->isNonConstDef[bank], index);
    countOne(a, bank, index);
    return true;
}

static void visitTmp(AirInstAnalyzer *base, AirTmp tmp, AirArgRole role, Bank bank, Width width)
{
    (void)width;
    AirUseCountsAnalyzer *a = (AirUseCountsAnalyzer *)base;
    bool isDef = AirArg_isAnyDef(role);
    if (!isDef && (!AirArg_isAnyUse(role) || AirArg_isColdUse(role)))
        return;
    uint32_t index = AirTmp_absoluteIndex(tmp);
    countOne(a, bank, index);
    if (isDef)
        BitVector_set(a->arena, &a->isNonConstDef[bank], index);
}

static void finish(AirInstAnalyzer *base)
{
    AirUseCountsAnalyzer *a = (AirUseCountsAnalyzer *)base;
    for (Bank bank = GP; bank <= FP; bank++)
        BitVector_exclude(&a->counts->isConstDef[bank], &a->isNonConstDef[bank]);
}

AirUseCountsAnalyzer AirUseCountsAnalyzer_make(Arena *arena, AirUseCounts *counts)
{
    return (AirUseCountsAnalyzer){ .base = { prepare, startBlock, visitInst, visitTmp, finish }, .arena = arena, .counts = counts };
}

void AirUseCounts_compute(Arena *arena, AirCode *c, AirUseCounts *counts) { Air_analyzeCode(arena, c, NULL, counts); }
