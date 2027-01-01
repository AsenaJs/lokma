/// JavaScriptCore: b3/air/AirValidate.cpp (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

typedef struct Validater { AirCode *code; const char *dumpBefore; const AirBasicBlock *block; AirInst *inst; } Validater;

static void printToStderr(void *data, const char *text)
{
    (void)data;
    fputs(text, stderr);
}

_Noreturn static void fail(const Validater *v, const char *condition)
{
    fprintf(stderr, "AIR VALIDATION FAILURE\n    %s\n    In #%u", condition, v->block->index);
    if (v->inst) {
        fputs(", at ", stderr);
        AirInst_dump(v->inst, printToStderr, NULL);
    }
    fprintf(stderr, "\n    After %s\n", v->code->lastPhaseName);
    if (v->dumpBefore)
        fprintf(stderr, "Before %s:\n%s", v->code->lastPhaseName, v->dumpBefore);
    fputs("At time of failure:\n", stderr);
    AirCode_dump(v->code, printToStderr, NULL);
    fprintf(stderr, "AIR VALIDATION FAILURE: %s\n", condition);
    abort();
}
#define VALIDATE(condition) ((condition) ? (void)0 : fail(v, #condition))

static void validateArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank;
    const Validater *v = data;
    VALIDATE(arg >= AirInst_args(v->inst) && arg < AirInst_args(v->inst) + v->inst->numArgs);
    VALIDATE(v->code->proc->usesSIMD || !AirArg_isAnyUse(role) || width <= Width64);
}

static uint32_t elementByteSize(uint8_t lane)
{
    static const uint8_t sizes[] = { 16, 1, 2, 4, 8, 4, 8 };
    return sizes[lane];
}

static void validateInst(Validater *v, bool isLast)
{
    AirCode *c = v->code;
    AirInst *inst = v->inst;
    const AirArg *args = AirInst_args(inst);
    for (uint32_t n = 0; n < inst->numArgs; n++) {
        if (args[n].kind == AirArg_Stack)
            VALIDATE(args[n].slot && args[n].slot->index < c->stackSlots.size && c->stackSlots.data[args[n].slot->index] == args[n].slot);
        if (args[n].kind == AirArg_Special)
            VALIDATE(args[n].special && args[n].special->index < c->specials.size && c->specials.data[args[n].special->index] == args[n].special);
    }
    VALIDATE(AirInst_isValidForm(inst));
    VALIDATE(AirInst_isTerminal(inst) == isLast);
    AirInst_forEachArg(inst, validateArg, v);
    if (inst->opcode == Air_EntrySwitch)
        VALIDATE(v->block->successors.size == c->proc->numEntrypoints);
    if (inst->opcode == Air_Shuffle)
        VALIDATE(!inst->effects);
    if (inst->opcode == Air_VectorExtendLow || inst->opcode == Air_VectorExtendHigh)
        VALIDATE(elementByteSize(args[0].scale) <= 8 && elementByteSize(args[0].scale) >= 2);
    if (inst->opcode == Air_ExtractRegister64 || inst->opcode == Air_ExtractRegister32)
        VALIDATE(args[2].kind == AirArg_Imm && args[2].value >= 0 && args[2].value < (inst->opcode == Air_ExtractRegister64 ? 64 : 32));
}

void Air_validate(AirCode *c, const char *dumpBefore)
{
    Validater validater = { c, dumpBefore, NULL, NULL }, *v = &validater;
    BitVector seen = { 0 };
    AirCode_forEachBlock(c, block) {
        v->block = block;
        VALIDATE(!AirCode_isEntrypoint(c, block) || !block->predecessors.size);
        Vector_for(&block->insts, i) {
            v->inst = &block->insts.data[i];
            validateInst(v, i == block->insts.size - 1);
        }
        v->inst = NULL;
        Vector_for(&block->successors, i) {
            const AirBasicBlock *successor = block->successors.data[i].block;
            VALIDATE(successor && successor->index < c->blocks.size && c->blocks.data[successor->index] == successor);
        }
        Vector_for(&block->predecessors, i)
            VALIDATE(!BitVector_set(c->arena, &seen, block->predecessors.data[i]->index));
        Vector_for(&block->predecessors, i)
            BitVector_clear(&seen, block->predecessors.data[i]->index);
    }
}
