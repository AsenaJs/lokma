#include "../../../jsc/b3/B3StackmapSpecial.h"
#include "../../../jsc/assembler/AssemblerBuffer.h"
#include "osr.h"
#include <assert.h>

static void visit(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    unsigned *index = data;
    AirArgRole roles[] = { AirArg_EarlyDef, AirArg_ColdUse, AirArg_LateUse, AirArg_Scratch, AirArg_Scratch };
    assert(*index < 5 && role == roles[*index]);
    assert(bank == (*index == 4 ? FP : GP));
    assert(width == (*index == 4 ? Width128 : Width64));
    assert(arg->kind == (*index == 1 ? AirArg_BigImm : AirArg_Tmp));
    ++*index;
}

static void generate(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    assert(params->numReps == 3);
    assert(params->reps[0].kind == B3ValueRep_Register && params->reps[0].reg == regT0);
    assert(params->reps[1].kind == B3ValueRep_Constant && params->reps[1].value == INT64_MIN);
    assert(params->reps[2].kind == B3ValueRep_Register && params->reps[2].reg == regT1);
    assert(params->gpScratch[0] == regT2 && params->fpScratch[0] == firstFPRIndex);
    B3ValueRep_emitRestore(params->reps[1], jit, params->gpScratch[0]);
    B3ValueRep_emitRestore(params->reps[2], jit, params->fpScratch[0]);
    ++*(unsigned *)data;
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *proc = B3Procedure_new(&arena);
    proc->usesSIMD = true;
    AirCode code = { .proc = proc, .arena = &arena, .frameSize = 96 };
    proc->code = &code;
    AirSpecial *special = AirCode_patchpointSpecial(&code);
    assert(AirCode_patchpointSpecial(&code) == special);
    B3PatchpointValue *patch = (B3PatchpointValue *)B3Procedure_add(proc, B3Kind_make(B3_Patchpoint), B3_Int64, NULL, 0, NULL);
    patch->resultConstraints.data[0] = B3ValueRep_make(B3ValueRep_SomeEarlyRegister);
    patch->numGPScratchRegisters = patch->numFPScratchRegisters = 1;
    B3StackmapValue *v = &patch->stackmap;
    B3Value *a = B3Procedure_addInt64Constant(proc, NULL, INT64_MIN);
    B3Value *b = B3Procedure_addInt64Constant(proc, NULL, 9);
    B3ValueRep cold = B3ValueRep_make(B3ValueRep_ColdAny);
    B3StackmapValue_append(proc, v, a, cold);
    B3StackmapValue_append(proc, v, a, cold);
    B3StackmapValue_setConstrainedChild(proc, v, 1, b, B3ValueRep_lateReg(regT1));
    B3StackmapValue_setConstraint(proc, v, 1, cold);
    assert(v->base.list.data[1] == b && v->reps.data[0].kind == B3ValueRep_ColdAny && v->reps.data[1].reg == regT1);
    AirInst inst = AirInst_of(&code, Air_Patch, &v->base, AirArg_special(special), AirArg_tmp(AirTmp_fromReg(regT0)),
        AirArg_bigImm(INT64_MIN), AirArg_tmp(AirTmp_fromReg(regT1)), AirArg_tmp(AirTmp_fromReg(regT2)), AirArg_tmp(AirTmp_fromReg(firstFPRIndex)));
    const AirSpecialType *type = special->type;
    assert(type->isValid(special, &inst));
    patch->resultConstraints.data[0] = B3ValueRep_make(B3ValueRep_WarmAny);
    AirInst_args(&inst)[1] = AirArg_bigImm(42);
    assert(!type->isValid(special, &inst));
    AirInst_args(&inst)[1] = AirArg_tmp(AirTmp_fromReg(regT0));
    patch->resultConstraints.data[0] = B3ValueRep_make(B3ValueRep_SomeEarlyRegister);
    assert(!type->admitsStack(special, &inst, 1) && type->admitsStack(special, &inst, 2) && !type->admitsStack(special, &inst, 3));
    B3StackmapValue_setConstraint(proc, v, 0, B3ValueRep_stackArgument(64));
    AirInst_args(&inst)[2] = AirArg_extendedOffsetAddr(-32);
    assert(type->isValid(special, &inst));
    assert(!type->admitsStack(special, &inst, 2));
    assert(type->admitsExtendedOffsetAddr(special, &inst, 2));
    assert(!type->admitsExtendedOffsetAddr(special, &inst, 3));
    assert(!type->admitsExtendedOffsetAddr(special, &inst, 4));
    v->reps.data[0] = cold;
    AirInst_args(&inst)[2] = AirArg_bigImm(INT64_MIN);
    unsigned visited = 0;
    type->forEachArg(special, &inst, visit, &visited);
    assert(visited == 5);
    AirInst_args(&inst)[5] = AirArg_tmp(AirTmp_fromReg(regT3));
    assert(!type->isValid(special, &inst));
    AirInst_args(&inst)[5] = AirArg_tmp(AirTmp_fromReg(firstFPRIndex));
    B3ValueRep reps[] = { B3ValueRep_reg(regT3), B3ValueRep_lateReg(firstFPRIndex), B3ValueRep_stack(-32) };
    RegisterSet used = B3ValueRep_usedRegistersOfList(reps, 3, true);
    assert(used.bits == (RegisterSet_bit(regT3) | RegisterSet_bit(firstFPRIndex) | RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(callFrameRegister)));
    assert(used.upper == RegisterSet_bit(firstFPRIndex) && !B3ValueRep_usedRegistersOfList(reps, 3, false).upper);
    type->reportUsedRegisters(special, &inst, &used);
    assert(v->usedRegisters.bits == used.bits && v->usedRegisters.upper == used.upper);
    B3StackmapValue_clobberEarly(v, used);
    B3StackmapValue_clobberLate(v, (RegisterSet){ .bits = RegisterSet_bit(regT1) });
    assert(type->extraEarlyClobberedRegs(special, &inst).upper == used.upper);
    assert(type->extraClobberedRegs(special, &inst).bits == RegisterSet_bit(regT1));
    AirArg place = AirArg_addr(AirTmp_fromReg(stackPointerRegister), 64);
    B3ValueRep stack = B3StackmapSpecial_repForArg(&code, &place);
    assert(stack.kind == B3ValueRep_Stack && stack.offset == -32);
    ValueRecovery recovery = B3ValueRep_recoveryForJSValue(stack);
    assert(recovery.technique == DisplacedInJSStack && recovery.source.virtualReg == -4);
    unsigned called = 0;
    B3StackmapValue_setGenerator(v, generate, &called);
    AirGenerationContext context = { .code = &code };
    MacroAssembler *jit = MacroAssembler_new(&arena);
    type->generate(special, &inst, jit, &context);
    MacroAssembler *expected = MacroAssembler_new(&arena);
    move_ir(expected, TrustedImm(INT64_MIN), regT2);
    move64ToDouble_rf(expected, regT1, firstFPRIndex);
    assert(called == 1 && jit->buffer.size && jit->buffer.size == expected->buffer.size);
    assert(!memcmp(jit->buffer.data, expected->buffer.data, jit->buffer.size));
    Arena_end(&arena);
    return 0;
}
