/// JavaScriptCore: b3/air/AirLowerStackArgs.cpp (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { isX86 = true };
static const Reg extendedOffsetAddrRegister = InvalidReg;
#else
enum { isX86 = false };
static const Reg extendedOffsetAddrRegister = linkRegister;
#endif

typedef struct LowerStackArgs {
    AirCode *code;
    AirInsertionSet insertions;
    AirInst *inst;
    uint32_t instIndex;
    /// The register for a long distance holds one that `inst` has not used yet.
    bool isLongRegisterInUse;
} LowerStackArgs;

static AirInst moveOfNumber(LowerStackArgs *l, int64_t value, AirTmp to)
{
    return AirInst_of(l->code, Air_Move, l->inst->origin, AirArg_isValidImmForm(value) ? AirArg_imm(value) : AirArg_bigImm(value), AirArg_tmp(to));
}

static AirArg stackAddr(LowerStackArgs *l, uint32_t insertionIndex, AirArg *arg, Width width, int32_t offsetFromFP)
{
    AirInst *inst = l->inst;
    if (AirInst_admitsExtendedOffsetAddr(inst, (uint32_t)(arg - AirInst_args(inst))))
        return AirArg_extendedOffsetAddr(offsetFromFP);
    AirArg result = AirArg_addr(AirTmp_fromReg(callFrameRegister), offsetFromFP);
    if (AirArg_isValidFormForWidth(&result, width))
        return result;
    int32_t offsetFromSP = offsetFromFP + (int32_t)l->code->frameSize;
    result = AirArg_addr(AirTmp_fromReg(stackPointerRegister), offsetFromSP);
    if (AirArg_isValidFormForWidth(&result, width))
        return result;
    if (inst->opcode == Air_Patch)
        return AirArg_extendedOffsetAddr(offsetFromFP);
    Air_check(!isX86, "a distance in the frame that x64 cannot reach");
    Air_check(!l->isLongRegisterInUse, "two long distances in one instruction");
    l->isLongRegisterInUse = true;
    AirTmp tmp = AirTmp_fromReg(extendedOffsetAddrRegister);
    AirInsertionSet_insertInst(&l->insertions, insertionIndex, 0, moveOfNumber(l, offsetFromSP, tmp));
    AirInsertionSet_insertInst(&l->insertions, insertionIndex, 0, AirInst_of(l->code, Air_Add64, inst->origin, AirArg_tmp(AirTmp_fromReg(stackPointerRegister)), AirArg_tmp(tmp)));
    return AirArg_addr(tmp, 0);
}

static bool isMove(const AirInst *i, Width *width)
{
    if (i->opcode == Air_Move || i->opcode == Air_MoveDouble)
        *width = Width64;
    else if (i->opcode == Air_Move32 || i->opcode == Air_MoveFloat)
        *width = Width32;
    else if (i->opcode == Air_MoveVector)
        *width = Width128;
    else
        return false;
    return true;
}

static void lowerArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank;
    LowerStackArgs *l = data;
    if (arg->kind == AirArg_CallArg) {
        *arg = stackAddr(l, l->instIndex, arg, width, arg->offset - (int32_t)l->code->frameSize);
        return;
    }
    if (arg->kind != AirArg_Stack)
        return;
    const AirStackSlot *slot = arg->slot;
    bool isSpill = AirStackSlot_isSpill(slot);
    if (l->inst->opcode == Air_Move && isSpill)
        l->inst->spill = true;
    if (AirArg_isZDef(role) && isSpill && slot->byteSize > UINT32_C(1) << width) {
        Air_check(slot->byteSize == 8 && width == Width32, "a write that has to clear something else than the upper half of 8 bytes");
        Air_check(Air_isValidFormOf(Air_Move32, isX86 ? AirArg_Imm : AirArg_ZeroReg, AirArg_Stack), "no store of zero");
        AirArg upper = stackAddr(l, l->instIndex + 1, arg, width, arg->offset + 4 + slot->offsetFromFP);
        AirInsertionSet_insertInst(&l->insertions, l->instIndex + 1, 0, AirInst_of(l->code, Air_Move32, l->inst->origin, isX86 ? AirArg_imm(0) : AirArg_zeroReg(), upper));
        l->isLongRegisterInUse = false;
    }
    *arg = stackAddr(l, l->instIndex, arg, width, arg->offset + slot->offsetFromFP);
}

/// The addition that Lea is on arm64.
static void lowerArmLea(LowerStackArgs *l)
{
    AirInst *inst = l->inst;
    AirArg from = inst->inlined[0], to = inst->inlined[1];
    AirTmp base = AirTmp_fromReg(callFrameRegister);
    int32_t offset = from.offset;
    if (from.kind == AirArg_Stack)
        offset += from.slot->offsetFromFP;
    else if (from.kind == AirArg_CallArg)
        offset -= (int32_t)l->code->frameSize;
    else if (from.kind == AirArg_Addr)
        base = from.base;
    else {
        Air_check(from.kind != AirArg_ExtendedOffsetAddr, "Lea of a distance that only a Patch takes");
        return;
    }
    Air_check(to.kind == AirArg_Tmp, "Lea into memory");
    AirOpcode add = inst->opcode == Air_Lea32 ? Air_Add32 : Air_Add64;
    if (AirArg_isValidImmForm(offset)) {
        *inst = AirInst_of(l->code, add, inst->origin, AirArg_imm(offset), AirArg_tmp(base), to);
        return;
    }
    AirTmp tmp = AirTmp_fromReg(extendedOffsetAddrRegister);
    AirInsertionSet_insertInst(&l->insertions, l->instIndex, 0, moveOfNumber(l, offset, tmp));
    *inst = AirInst_of(l->code, add, inst->origin, AirArg_tmp(tmp), AirArg_tmp(base), to);
}

/// A move from slot to slot whose first distance is a long one becomes a load and a store: the register for long distances serves one after the other.
static void splitMoveFromSlot(LowerStackArgs *l, Width width)
{
    AirInst *inst = l->inst;
    inst->inlined[0] = stackAddr(l, l->instIndex, &inst->inlined[0], width, inst->inlined[0].offset + inst->inlined[0].slot->offsetFromFP);
    if (!l->isLongRegisterInUse)
        return;
    AirArg scratch = inst->inlined[2];
    Air_check(AirArg_isReg(&scratch), "a move from slot to slot without a register");
    AirInsertionSet_insertInst(&l->insertions, l->instIndex, 0, AirInst_of(l->code, (AirOpcode)inst->opcode, inst->origin, inst->inlined[0], scratch));
    l->isLongRegisterInUse = false;
    AirInst_setArgs(l->code, inst, 2, (AirArg[]){ scratch, inst->inlined[1] });
}

static void lowerInst(LowerStackArgs *l)
{
    AirInst *inst = l->inst;
    l->isLongRegisterInUse = false;
    if (!isX86 && (inst->opcode == Air_Lea32 || inst->opcode == Air_Lea64)) {
        lowerArmLea(l);
        return;
    }
    Width width;
    if (!isX86 && isMove(inst, &width) && inst->numArgs == 3 && inst->inlined[0].kind == AirArg_Stack)
        splitMoveFromSlot(l, width);
    const AirArg *args = AirInst_args(inst);
    for (uint32_t n = 0; n < inst->numArgs; n++) {
        if (args[n].kind == AirArg_Stack || args[n].kind == AirArg_CallArg) {
            AirInst_forEachArg(inst, lowerArg, l);
            return;
        }
    }
}

void Air_lowerStackArgs(AirCode *c)
{
    AirPhaseScope_begin(c, "lowerStackArgs");
    uint32_t callArgBytes = c->proc->usesSIMD ? 16 : 8;
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i) {
            const AirArg *args = AirInst_args(&block->insts.data[i]);
            for (uint32_t n = 0; n < block->insts.data[i].numArgs; n++) {
                if (args[n].kind != AirArg_CallArg)
                    continue;
                Air_check(args[n].offset >= 0, "an argument of a call below the stack");
                AirCode_requestCallArgAreaSizeInBytes(c, (uint32_t)args[n].offset + callArgBytes);
            }
        }
    }
    AirCode_setFrameSize(c, c->frameSize + c->callArgAreaSize);

    LowerStackArgs l = { .code = c, .insertions = { .code = c } };
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i) {
            l.inst = &block->insts.data[i];
            l.instIndex = i;
            lowerInst(&l);
        }
        AirInsertionSet_execute(&l.insertions, block);
    }
    AirPhaseScope_end(c);
}
