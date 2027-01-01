/// Calls out of compiled code. After jit/CCallHelpers.h (BSD, two clauses).
#include "AssemblyHelpers.h"
#include <stdlib.h>

typedef enum ShuffleStatus { ToMove, BeingMoved, Moved } ShuffleStatus;
typedef struct Move { Reg from, to; ShuffleStatus status; } Move;
typedef struct MoveList { Move moves[NUMBER_OF_ARGUMENT_REGISTERS + numberOfArgumentFPRs + 1]; uint32_t count; bool isFPR; } MoveList;

static void moveOne(MacroAssembler *jit, bool isFPR, Reg from, Reg to) { isFPR ? moveDouble_ff(jit, from, to) : move_rr(jit, from, to); }
/// Whoever reads the destination goes first. If that leads back to a move that waits, a circle is closed: what this one reads goes to the scratch register.
static void emitShuffleMove(MacroAssembler *jit, MoveList *list, uint32_t index)
{
    Reg scratch = list->isFPR ? (Reg)fpTempRegister : (Reg)scratchRegister;
    list->moves[index].status = BeingMoved;
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->moves[i].from != list->moves[index].to)
            continue;
        switch (list->moves[i].status) {
        case ToMove:
            emitShuffleMove(jit, list, i);
            break;
        case BeingMoved:
            moveOne(jit, list->isFPR, list->moves[i].from, scratch);
            list->moves[i].from = scratch;
            break;
        case Moved:
            break;
        }
    }
    moveOne(jit, list->isFPR, list->moves[index].from, list->moves[index].to);
    list->moves[index].status = Moved;
}
static void addMove(MoveList *list, Reg from, Reg to)
{
    if (from != to)
        list->moves[list->count++] = (Move){ from, to, ToMove };
}
static void shuffleRegisters(MacroAssembler *jit, MoveList *list)
{
    MacroAssembler_invalidateAllTempRegisters(jit);
    bool before = MacroAssembler_beginDisallowScratch(jit);
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->moves[i].status == ToMove)
            emitShuffleMove(jit, list, i);
    }
    MacroAssembler_endScratchScope(jit, before);
    MacroAssembler_invalidateAllTempRegisters(jit);
}
static GPRReg toArgumentRegister(uint32_t index)
{
    static const uint8_t registers[NUMBER_OF_ARGUMENT_REGISTERS] = {
        argumentGPR0, argumentGPR1, argumentGPR2, argumentGPR3, argumentGPR4, argumentGPR5,
#if !defined(__x86_64__) && !defined(_M_X64)
        argumentGPR6, argumentGPR7,
#endif
    };
    return registers[index];
}

/// An address is JavaScriptCore's constant out of the pool of the code (ConstantMaterializer): for a register it is read behind the moves, so its base must outlive them. Baseline's is jitDataRegister.
static bool outlivesTheMoves(Reg base, GPRReg function)
{
    for (uint32_t i = 0; i < NUMBER_OF_ARGUMENT_REGISTERS; i++)
        if (toArgumentRegister(i) == base)
            return false;
    return base != (Reg)scratchRegister && (function == InvalidReg || base != nonPreservedNonArgumentGPR0);
}
/// Numbers for registers come last, because until then a register may still be read; what goes to the stack goes first, while all registers have what they had.
static void setupArgumentsImpl(MacroAssembler *jit, GPRReg function, uint32_t count, const EmitArg *args)
{
    MoveList gprs = { .count = 0 }, fprs = { .count = 0, .isFPR = true };
    uint32_t gprIndex = 0, fprIndex = 0, stackSlots = 0, numbers = 0;
    typedef struct NumberFor { GPRReg dest; const EmitArg *arg; } NumberFor;
    NumberFor numberFor[NUMBER_OF_ARGUMENT_REGISTERS];
    if (function != InvalidReg)
        addMove(&gprs, function, nonPreservedNonArgumentGPR0);
    for (uint32_t i = 0; i < count; i++) {
        const EmitArg *arg = &args[i];
        bool isFPR = arg->kind == Arg_Reg && !Reg_isGPR(arg->reg);
        if (arg->kind != Arg_Reg && arg->kind != Arg_Imm && arg->kind != Arg_BigImm && arg->kind != Arg_Addr)
            abort();
        if (isFPR ? fprIndex < numberOfArgumentFPRs : gprIndex < NUMBER_OF_ARGUMENT_REGISTERS) {
            if (isFPR)
                addMove(&fprs, arg->reg, (Reg)(firstFPRIndex + fprIndex++));
            else if (arg->kind == Arg_Reg)
                addMove(&gprs, arg->reg, toArgumentRegister(gprIndex++));
            else if (arg->kind == Arg_Addr && !outlivesTheMoves(arg->reg, function))
                abort();
            else
                numberFor[numbers++] = (NumberFor){ toArgumentRegister(gprIndex++), arg };
            continue;
        }
        Address slot = { stackPointerRegister, 8 * (int32_t)stackSlots++ };
        if (isFPR)
            storeDouble_fm(jit, arg->reg, slot);
        else if (arg->kind == Arg_Reg)
            store64_rm(jit, arg->reg, slot);
        else if (arg->kind == Arg_Addr) {
            MacroAssembler_invalidateAllTempRegisters(jit);
            load64_mr(jit, (Address){ arg->reg, arg->offset }, scratchRegister);
            store64_rm(jit, scratchRegister, slot);
        } else
            store64_im(jit, TrustedImm(arg->value), slot);
    }
    shuffleRegisters(jit, &gprs);
    shuffleRegisters(jit, &fprs);
    for (uint32_t i = numbers; i--;) {
        const EmitArg *arg = numberFor[i].arg;
        if (arg->kind == Arg_Addr)
            load64_mr(jit, (Address){ arg->reg, arg->offset }, numberFor[i].dest);
        else
            move_ir(jit, TrustedImm(arg->value), numberFor[i].dest);
    }
}
void setupArguments(MacroAssembler *jit, uint32_t count, const EmitArg *args) { setupArgumentsImpl(jit, InvalidReg, count, args); }
void setupArgumentsForIndirectCall(MacroAssembler *jit, GPRReg function, uint32_t count, const EmitArg *args) { setupArgumentsImpl(jit, function, count, args); }

void setupResults(MacroAssembler *jit, GPRReg destA, GPRReg destB)
{
    if (destA == InvalidReg) {
        if (destB != InvalidReg)
            move_rr(jit, returnValueGPR2, destB);
    } else if (destB == InvalidReg)
        move_rr(jit, returnValueGPR, destA);
    else if (returnValueGPR2 != destA) {
        move_rr(jit, returnValueGPR, destA);
        move_rr(jit, returnValueGPR2, destB);
    } else if (returnValueGPR != destB) {
        move_rr(jit, returnValueGPR2, destB);
        move_rr(jit, returnValueGPR, destA);
    } else
        swap_rr(jit, destA, destB);
}
void jumpToExceptionHandler(MacroAssembler *jit, VM *vm)
{
    loadPtr_ar(jit, (AbsoluteAddress){ &VM_fields(vm)->targetMachinePCForThrow }, regT1);
    farJump_r(jit, regT1);
}
