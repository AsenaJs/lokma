#include "../../../jsc/b3/B3Internal.h"
#include "../../../jsc/assembler/AssemblerBuffer.h"
#include "X86Assembler.h"
#include "AssemblyHelpers.h"
#include <assert.h>

static AirArg reg(Reg r) { return AirArg_tmp(AirTmp_fromReg(r)); }

static void exitGenerator(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    assert(jit->buffer.size && params->numReps == 1);
    assert(params->reps[0].kind == B3ValueRep_Register && params->reps[0].reg == regT0);
    ++*(unsigned *)data;
}

static void saveLastRole(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)arg;
    (void)bank;
    (void)width;
    *(AirArgRole *)data = role;
}

static void checkDump(void *data, const char *text)
{
    const char **expected = data;
    assert(*expected && !strcmp(*expected, text));
    *expected = NULL;
}

static void testCheck(AirCode *code, AirOpcode opcode)
{
    B3Procedure *p = code->proc;
    B3Type type = opcode == Air_BranchAdd64 ? B3_Int64 : B3_Int32;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckAdd), type, NULL, 2, (B3Value *[]){ x, x });
    B3StackmapValue *stackmap = (B3StackmapValue *)check;
    B3StackmapValue_append(p, stackmap, x, B3ValueRep_reg(regT0));
    unsigned exits = 0;
    B3StackmapValue_setGenerator(stackmap, exitGenerator, &exits);
    AirSpecial *s = AirCode_checkSpecial(code, opcode, false, 3, RoleMode_ForceLateUseUnlessRecoverable);
    assert(s == AirCode_checkSpecial(code, opcode, false, 3, RoleMode_ForceLateUseUnlessRecoverable));
    const char *expectedText = type == B3_Int64 ? "BranchAdd64(3,ForceLateUseUnlessRecoverable)" : "BranchAdd32(3,ForceLateUseUnlessRecoverable)";
    assert(s->type->dump && s->type->deepDump);
    s->type->dump(s, checkDump, &expectedText);
    assert(!expectedText);
    expectedText = type == B3_Int64 ? "B3::CheckValue lowered to BranchAdd64 with 3 args." : "B3::CheckValue lowered to BranchAdd32 with 3 args.";
    s->type->deepDump(s, checkDump, &expectedText);
    assert(!expectedText);
    assert(s != AirCode_checkSpecial(code, opcode, true, 3, RoleMode_ForceLateUseUnlessRecoverable));
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), reg(regT0), reg(regT0), reg(regT0));
    assert(s->type->isValid(s, &inst));
    inst.origin = x;
    assert(!s->type->isValid(s, &inst));
    inst.origin = check;
    AirInst shortInst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), reg(regT0));
    assert(!s->type->isValid(s, &shortInst));
    code->frameSize = 96;
    B3StackmapValue_setConstraint(p, stackmap, 2, B3ValueRep_stackArgument(64));
    AirInst_args(&inst)[4] = AirArg_extendedOffsetAddr(-32);
    assert(s->type->isValid(s, &inst));
    assert(!s->type->admitsStack(s, &inst, 4));
    assert(s->type->admitsExtendedOffsetAddr(s, &inst, 4));
    assert(!s->type->admitsExtendedOffsetAddr(s, &inst, 3));
    B3StackmapValue_setConstraint(p, stackmap, 2, B3ValueRep_reg(regT0));
    AirInst_args(&inst)[4] = reg(regT1);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[4] = reg(regT0);
    MacroAssembler *jit = MacroAssembler_new(code->arena);
    AirGenerationContext context = { .code = code };
    Jump result = s->type->generate(s, &inst, jit, &context);
    assert(!Jump_isSet(result) && context.latePaths.size == 1 && !exits);
    uint32_t size = jit->buffer.size;
    AirLatePath path = context.latePaths.data[0];
    path.run(jit, &context, path.data);
    assert(size && jit->buffer.size > size && exits == 1);
    MacroAssembler *expected = MacroAssembler_new(code->arena);
    Jump fail = type == B3_Int64 ? branchAdd64_crr(expected, Overflow, regT0, regT0) : branchAdd32_crr(expected, Overflow, regT0, regT0);
    Jump_link(expected, fail);
    GPRReg scratch = selectScratchGPR((RegisterSet){ RegisterSet_bit(regT0), 0 });
    assert(scratch != regT0);
    push_r(expected, scratch);
    X86Assembler_setCC_r(expected, ConditionC, scratch);
    X86Assembler_movzbl_rr(expected, scratch, scratch);
    if (type == B3_Int64) {
        lshift64_ir(expected, TrustedImm(63), scratch);
        urshift64_ir(expected, TrustedImm(1), regT0);
        or64_rr(expected, scratch, regT0);
    } else {
        lshift32_ir(expected, TrustedImm(31), scratch);
        urshift32_ir(expected, TrustedImm(1), regT0);
        or32_rr(expected, scratch, regT0);
    }
    pop_r(expected, scratch);
    assert(jit->buffer.size == expected->buffer.size);
    assert(!memcmp(jit->buffer.data, expected->buffer.data, jit->buffer.size));
}

static void testExitWidth(AirCode *code, AirOpcode opcode, uint32_t count, B3Type type)
{
    B3Procedure *p = code->proc;
    bool add = opcode == Air_BranchAdd32 || opcode == Air_BranchAdd64;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, type == B3_Int32 ? INT32_MAX : INT64_C(0x123456787fffffff));
    B3Value *y = add && count == 3 ? x : B3Procedure_addIntConstant(p, NULL, type, count == 2 ? 0 : 11);
    B3Value *operands[] = { count == 2 ? y : x, count == 2 ? x : y };
    B3Value *check = B3Procedure_add(p, B3Kind_make(add ? B3_CheckAdd : B3_CheckSub), type, NULL, 2, operands);
    B3StackmapValue *stackmap = (B3StackmapValue *)check;
    B3Value *wide = B3Procedure_addIntConstant(p, NULL, B3_Int64, INT64_C(0x123456787fffffff));
    B3StackmapValue_append(p, stackmap, y, B3ValueRep_reg(regT2));
    B3StackmapValue_append(p, stackmap, wide, B3ValueRep_reg(regT0));
    AirSpecial *s = AirCode_checkSpecial(code, opcode, false, count, RoleMode_SameAsRep);
    AirArg args[7] = { AirArg_special(s), AirArg_resCond(Overflow), reg(regT0), reg(regT0), reg(regT0) };
    if (count == 4 || opcode == Air_BranchSub32 || opcode == Air_BranchSub64)
        args[2] = reg(regT1);
    args[count + 1] = reg(regT2);
    args[count + 2] = reg(regT0);
    AirInst inst = AirInst_make(code, Air_Patch, check, count + 3, args);
    AirArgRole last = AirArg_Scratch;
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == (type == B3_Int32 ? AirArg_LateUse : AirArg_Use));
    assert(s->type->isValid(s, &inst) == (type == B3_Int64));
    B3StackmapValue_setConstraint(p, stackmap, 3, B3ValueRep_reg(regT3));
    AirInst_args(&inst)[count + 2] = reg(regT3);
    assert(s->type->isValid(s, &inst));
    B3Value_children(check)[3] = x;
    B3StackmapValue_setConstraint(p, stackmap, 3, B3ValueRep_reg(regT0));
    AirInst_args(&inst)[count + 2] = reg(regT0);
    assert(s->type->isValid(s, &inst));
}

static void testFourOperandAdd(AirCode *code, AirOpcode opcode)
{
    B3Procedure *p = code->proc;
    B3Type type = opcode == Air_BranchAdd64 ? B3_Int64 : B3_Int32;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, 7);
    B3Value *y = B3Procedure_addIntConstant(p, NULL, type, 9);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckAdd), type, NULL, 2, (B3Value *[]){ x, y });
    B3Value *other = B3Procedure_addIntConstant(p, NULL, type, 11);
    B3StackmapValue_append(p, (B3StackmapValue *)check, other, B3ValueRep_make(B3ValueRep_WarmAny));
    AirInst branch = AirInst_of(code, opcode, check, AirArg_resCond(Overflow), reg(regT0), reg(regT1), reg(regT2));
    AirSpecial *s = AirCode_checkSpecialForBranch(code, &branch);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), reg(regT0), reg(regT1), reg(regT2), reg(regT3));
    assert(s->type->isValid(s, &inst));
    AirArgRole last = AirArg_Scratch;
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == AirArg_LateColdUse);
    AirInst_args(&inst)[5] = reg(regT2);
    assert(!s->type->isValid(s, &inst));
    B3Value_children(check)[2] = y;
    AirInst_args(&inst)[4] = reg(regT1);
    AirInst_args(&inst)[5] = reg(regT1);
    assert(s->type->isValid(s, &inst));
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == AirArg_Use);
}

static void testSelfSubtract(AirCode *code, AirOpcode opcode)
{
    B3Procedure *p = code->proc;
    B3Type type = opcode == Air_BranchSub64 ? B3_Int64 : B3_Int32;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckSub), type, NULL, 2, (B3Value *[]){ x, x });
    B3StackmapValue *stackmap = (B3StackmapValue *)check;
    B3StackmapValue_append(p, stackmap, x, B3ValueRep_reg(regT0));
    unsigned exits = 0;
    B3StackmapValue_setGenerator(stackmap, exitGenerator, &exits);
    AirInst branch = AirInst_of(code, opcode, check, AirArg_resCond(Zero), reg(regT0), reg(regT0));
    AirSpecial *s = AirCode_checkSpecialForBranch(code, &branch);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Zero), reg(regT0), reg(regT0), reg(regT0));
    assert(s->type->isValid(s, &inst));
    MacroAssembler *jit = MacroAssembler_new(code->arena);
    AirGenerationContext context = { .code = code };
    s->type->generate(s, &inst, jit, &context);
    assert(context.latePaths.size == 1);
    AirLatePath path = context.latePaths.data[0];
    path.run(jit, &context, path.data);
    MacroAssembler *expected = MacroAssembler_new(code->arena);
    push_r(expected, regT0);
    Jump fail = type == B3_Int64 ? branchSub64_crr(expected, Zero, regT0, regT0) : branchSub32_crr(expected, Zero, regT0, regT0);
    add64_ir(expected, TrustedImm(8), stackPointerRegister);
    Jump_link(expected, fail);
    pop_r(expected, regT0);
    assert(exits == 1 && jit->buffer.size == expected->buffer.size);
    assert(!memcmp(jit->buffer.data, expected->buffer.data, jit->buffer.size));
}

static void testAddressRecovery(AirCode *code, AirOpcode opcode, bool fourArgs, GPRReg base)
{
    B3Procedure *p = code->proc;
    B3Type type = opcode == Air_BranchAdd64 ? B3_Int64 : B3_Int32;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(opcode == Air_BranchSub32 ? B3_CheckSub : B3_CheckAdd), type, NULL, 2, (B3Value *[]){ x, x });
    B3StackmapValue *stackmap = (B3StackmapValue *)check;
    B3StackmapValue_append(p, stackmap, x, B3ValueRep_reg(regT0));
    unsigned exits = 0;
    B3StackmapValue_setGenerator(stackmap, exitGenerator, &exits);
    AirSpecial *s = AirCode_checkSpecial(code, opcode, false, fourArgs ? 4 : 3, RoleMode_ForceLateUseUnlessRecoverable);
    AirArg mem = AirArg_addr(AirTmp_fromReg(base), 8), dst = reg(regT0);
    AirInst inst = fourArgs
        ? AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), dst, mem, dst, dst)
        : AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), mem, dst, dst);
    assert(s->type->isValid(s, &inst));
    MacroAssembler *jit = MacroAssembler_new(code->arena);
    AirGenerationContext context = { .code = code };
    AirArgRole last = AirArg_Scratch;
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == (opcode == Air_BranchSub32 ? AirArg_LateColdUse : AirArg_Use));
    s->type->generate(s, &inst, jit, &context);
    assert(context.latePaths.size == 1);
    AirLatePath path = context.latePaths.data[0];
    path.run(jit, &context, path.data);
    MacroAssembler *expected = MacroAssembler_new(code->arena);
    push_r(expected, regT0);
    Jump fail = opcode == Air_BranchSub32 ? branchSub32_cmr(expected, Overflow, (Address){ base, 8 }, regT0)
        : branchAdd64_cmr(expected, Overflow, (Address){ base, 8 }, regT0);
    add64_ir(expected, TrustedImm(8), stackPointerRegister);
    Jump_link(expected, fail);
    pop_r(expected, regT0);
    assert(exits == 1 && jit->buffer.size == expected->buffer.size);
    assert(!memcmp(jit->buffer.data, expected->buffer.data, jit->buffer.size));
}

static void visitCAS(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    if (role == AirArg_UseDef) {
        assert(bank == GP && width == Width32);
        *(unsigned *)data |= AirArg_isTmp(arg) ? 1u : AirArg_isMemory(arg) ? 2u : 0u;
    }
}

static void testCAS(AirCode *code)
{
    B3Procedure *p = code->proc;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, B3_Int32, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_Check), B3_Void, NULL, 1, &x);
    B3StackmapValue_append(p, (B3StackmapValue *)check, x, B3ValueRep_make(B3ValueRep_WarmAny));
    AirArg mem = AirArg_addr(AirTmp_fromReg(regT2), 8);
    AirInst branch = AirInst_of(code, Air_BranchAtomicStrongCAS32, check, AirArg_statusCond(Failure), reg(X86_eax), reg(regT1), mem);
    AirSpecial *s = AirCode_checkSpecialForBranch(code, &branch);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_statusCond(Failure), reg(X86_eax), reg(regT1), mem, reg(regT3));
    assert(s->type->isValid(s, &inst));
    AirArgRole last = AirArg_Scratch;
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == AirArg_LateColdUse);
    AirInst_args(&inst)[5] = reg(X86_eax);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[5] = reg(regT3);
    unsigned defs = 0;
    s->type->forEachArg(s, &inst, visitCAS, &defs);
    assert(defs == 3);
}

static void testMultiply(AirCode *code)
{
    B3Procedure *p = code->proc;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, B3_Int64, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckMul), B3_Int64, NULL, 2, (B3Value *[]){ x, x });
    B3StackmapValue_append(p, (B3StackmapValue *)check, x, B3ValueRep_make(B3ValueRep_WarmAny));
    AirSpecial *s = AirCode_checkSpecial(code, Air_BranchMul64, false, 3, RoleMode_SameAsRep);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow), reg(regT1), reg(regT0), reg(regT1));
    assert(s->type->isValid(s, &inst));
    AirArgRole last = AirArg_Scratch;
    s->type->forEachArg(s, &inst, saveLastRole, &last);
    assert(last == AirArg_LateColdUse);
    AirInst_args(&inst)[4] = reg(regT0);
    assert(!s->type->isValid(s, &inst));
}

static void testCall(AirCode *code)
{
    AirSpecial *s = AirCode_cCallSpecial(code);
    assert(s == AirCode_cCallSpecial(code));
    AirInst inst = AirInst_of(code, Air_Patch, NULL, AirArg_special(s), reg(regT3), reg(returnValueGPR),
        reg(returnValueGPR2), reg(returnValueFPR), reg(argumentGPR0));
    assert(s->type->isValid(s, &inst));
    AirInst_args(&inst)[1] = AirArg_addr(AirTmp_fromReg(returnValueFPR), 0);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[1] = AirArg_imm(42);
    assert(s->type->isValid(s, &inst));
    AirInst_args(&inst)[1] = reg(regT3);
    AirInst_args(&inst)[2] = reg(returnValueGPR2);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[2] = reg(returnValueGPR);
    RegisterSet killed = s->type->extraClobberedRegs(s, &inst);
    assert(killed.bits & RegisterSet_bit(nonPreservedNonArgumentGPR0));
    assert(!(killed.bits & (RegisterSet_bit(returnValueGPR) | RegisterSet_bit(returnValueGPR2) | RegisterSet_bit(returnValueFPR))));
    assert(!killed.upper);
    AirInst_args(&inst)[5] = reg(nonPreservedNonArgumentGPR0);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[5] = reg(argumentGPR0);
    MacroAssembler *jit = MacroAssembler_new(code->arena);
    AirGenerationContext context = { .code = code };
    s->type->generate(s, &inst, jit, &context);
    MacroAssembler *expected = MacroAssembler_new(code->arena);
    call_r(expected, regT3);
    AirInst_args(&inst)[1] = AirArg_imm(42);
    s->type->generate(s, &inst, jit, &context);
    move_ir(expected, TrustedImm(42), nonPreservedNonArgumentGPR0);
    call_r(expected, nonPreservedNonArgumentGPR0);
    assert(jit->buffer.size && jit->buffer.size == expected->buffer.size);
    assert(!memcmp(jit->buffer.data, expected->buffer.data, jit->buffer.size));
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    AirCode *code = AirCode_new(p);
    testCheck(code, Air_BranchAdd32);
    testCheck(code, Air_BranchAdd64);
    testAddressRecovery(code, Air_BranchAdd64, false, regT0);
    testAddressRecovery(code, Air_BranchAdd64, false, regT1);
    testAddressRecovery(code, Air_BranchAdd64, true, regT0);
    testAddressRecovery(code, Air_BranchSub32, false, regT0);
    testExitWidth(code, Air_BranchAdd32, 3, B3_Int32);
    testExitWidth(code, Air_BranchAdd32, 4, B3_Int32);
    testExitWidth(code, Air_BranchSub32, 3, B3_Int32);
    testExitWidth(code, Air_BranchNeg32, 2, B3_Int32);
    testExitWidth(code, Air_BranchAdd64, 3, B3_Int64);
    testExitWidth(code, Air_BranchAdd64, 4, B3_Int64);
    testExitWidth(code, Air_BranchSub64, 3, B3_Int64);
    testExitWidth(code, Air_BranchNeg64, 2, B3_Int64);
    testFourOperandAdd(code, Air_BranchAdd32);
    testFourOperandAdd(code, Air_BranchAdd64);
    testSelfSubtract(code, Air_BranchSub32);
    testSelfSubtract(code, Air_BranchSub64);
    testCAS(code);
    testMultiply(code);
    testCall(code);
    Arena_end(&arena);
    return 0;
}
