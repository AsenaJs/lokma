/// JavaScriptCore: b3/air/AirFixPartialRegisterStalls.cpp (BSD, two clauses). Written anew in C.
///
/// x64: cvtsi2sd and its like write a part of a register and so wait for who wrote it last. If that is less than 16 instructions back, the register is made zero in front, which waits for nobody.
#include "AirInternal.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { minimumSafeDistance = 16, farAway = 255, numberOfFPRegisters = 16 };
/// For each register how many instructions ago it was written.
typedef struct Distances { uint8_t of[numberOfFPRegisters]; } Distances;

static bool hasPartialXmmRegUpdate(const AirInst *inst)
{
    return inst->opcode == Air_ConvertDoubleToFloat || inst->opcode == Air_ConvertFloatToDouble || inst->opcode == Air_ConvertInt32ToDouble || inst->opcode == Air_ConvertInt64ToDouble
        || inst->opcode == Air_ConvertInt32ToFloat || inst->opcode == Air_ConvertInt64ToFloat || inst->opcode == Air_SqrtDouble || inst->opcode == Air_SqrtFloat || inst->opcode == Air_CeilDouble
        || inst->opcode == Air_CeilFloat || inst->opcode == Air_FloorDouble || inst->opcode == Air_FloorFloat || inst->opcode == Air_TruncDouble || inst->opcode == Air_TruncFloat;
}

/// xorps of a register with itself.
static bool isDependencyBreaking(const AirInst *inst)
{
    if (inst->opcode != Air_MoveFloat && inst->opcode != Air_MoveDouble && inst->opcode != Air_MoveVector)
        return false;
    const AirArg *from = &AirInst_args((AirInst *)inst)[0];
    switch ((AirArgKind)from->kind) {
    case AirArg_FPImm32: case AirArg_FPImm64:
        return !from->value;
    case AirArg_FPImm128:
        return !from->upper && !from->lower;
    case AirArg_Invalid: case AirArg_Tmp: case AirArg_Imm: case AirArg_BigImm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr:
    case AirArg_Stack: case AirArg_CallArg: case AirArg_Index: case AirArg_PreIndex: case AirArg_PostIndex: case AirArg_RelCond: case AirArg_ResCond: case AirArg_DoubleCond: case AirArg_StatusCond:
    case AirArg_Special: case AirArg_WidthArg: case AirArg_ZeroReg: case AirArg_SIMDInfo:
        return false;
    }
    Air_unreachable("no such kind of operand");
}

static uint32_t indexOf(AirTmp tmp) { return AirTmp_reg(tmp) - firstFPRIndex; }
static bool update(Distances *d, const Distances *predecessor, uint32_t further)
{
    bool changed = false;
    for (int i = 0; i < numberOfFPRegisters; i++) {
        uint32_t distance = predecessor->of[i] + further;
        if (distance < minimumSafeDistance && distance < d->of[i]) {
            d->of[i] = (uint8_t)distance;
            changed = true;
        }
    }
    return changed;
}

typedef struct Walk { Distances *distances; uint32_t toBlockEnd; } Walk;
static void noteDef(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    Walk *w = data;
    Air_check(AirTmp_isReg(*tmp), "fixPartialRegisterStalls comes behind the allocation of registers");
    if (AirTmp_isFP(*tmp) && AirArg_isAnyDef(role) && w->toBlockEnd < w->distances->of[indexOf(*tmp)])
        w->distances->of[indexOf(*tmp)] = (uint8_t)w->toBlockEnd;
}
static void updateDistances(Walk *w, AirInst *inst)
{
    w->toBlockEnd--;
    if (isDependencyBreaking(inst))
        w->distances->of[indexOf(AirInst_args(inst)[1].base)] = farAway;
    else
        AirInst_forEachTmp(inst, noteDef, w);
}

typedef struct DefsAndUses { uint32_t defs, uses; } DefsAndUses;
static void noteDefOrUse(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank;
    DefsAndUses *both = data;
    if (!AirTmp_isFP(*tmp) || width > Width64)
        return;
    if (AirArg_isAnyDef(role))
        both->defs |= 1u << indexOf(*tmp);
    if (AirArg_isAnyUse(role))
        both->uses |= 1u << indexOf(*tmp);
}

static void fixBlock(AirCode *c, AirBasicBlock *block, Distances *atHead, AirInsertionSet *insertions)
{
    Walk w = { atHead, block->insts.size };
    Vector_for(&block->insts, i) {
        AirInst *inst = &block->insts.data[i];
        if (hasPartialXmmRegUpdate(inst)) {
            DefsAndUses both = { 0 };
            AirInst_forEachTmp(inst, noteDefOrUse, &both);
            for (uint32_t defs = both.defs & ~both.uses; defs; defs &= defs - 1) {
                uint32_t reg = (uint32_t)__builtin_ctz(defs);
                if (atHead->of[reg] < minimumSafeDistance)
                    AirInsertionSet_insertInst(insertions, i, 0, AirInst_of(c, Air_MoveDouble, inst->origin, AirArg_fpImm64(0), AirArg_tmp(AirTmp_fromReg((Reg)(firstFPRIndex + reg)))));
            }
        }
        updateDistances(&w, inst);
    }
    AirInsertionSet_execute(insertions, block);
}

static void fix(AirCode *c, Arena *arena)
{
    Vector(AirBasicBlock *) candidates = { 0 };
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i) {
            if (hasPartialXmmRegUpdate(&block->insts.data[i])) {
                Vector_append(arena, &candidates, block);
                break;
            }
        }
    }
    if (!candidates.size)
        return;
    Distances *atHead = Arena_allocate(arena, c->blocks.size * sizeof *atHead);
    memset(atHead, farAway, c->blocks.size * sizeof *atHead);
    BitVector dirty = { 0 };
    AirCode_forEachBlock(c, block) {
        Distances local;
        memset(&local, farAway, sizeof local);
        Walk w = { &local, block->insts.size };
        Vector_for(&block->insts, i)
            updateDistances(&w, &block->insts.data[i]);
        Vector_for(&block->successors, i) {
            uint32_t to = block->successors.data[i].block->index;
            if (update(&atHead[to], &local, 0))
                BitVector_set(arena, &dirty, to);
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        AirCode_forEachBlock(c, block) {
            if (!BitVector_clear(&dirty, block->index) || block->insts.size >= minimumSafeDistance)
                continue;
            Vector_for(&block->successors, i) {
                uint32_t to = block->successors.data[i].block->index;
                if (update(&atHead[to], &atHead[block->index], block->insts.size)) {
                    BitVector_set(arena, &dirty, to);
                    changed = true;
                }
            }
        }
    }
    AirInsertionSet insertions = { .code = c };
    Vector_for(&candidates, i)
        fixBlock(c, candidates.data[i], &atHead[candidates.data[i]->index], &insertions);
}
#endif

void Air_fixPartialRegisterStalls(AirCode *c)
{
#if defined(__x86_64__) || defined(_M_X64)
    AirPhaseScope_begin(c, "fixPartialRegisterStalls");
    Arena arena;
    Arena_begin(&arena);
    fix(c, &arena);
    Arena_end(&arena);
    AirPhaseScope_end(c);
#else
    (void)c;
#endif
}
