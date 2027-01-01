#include "../../../jsc/b3/B3Internal.h"
#include <assert.h>

static AirArg reg(Reg r) { return AirArg_tmp(AirTmp_fromReg(r)); }

static void testSubtract(AirCode *code, AirOpcode opcode)
{
    B3Procedure *p = code->proc;
    B3Type type = opcode == Air_BranchSub64 ? B3_Int64 : B3_Int32;
    B3Value *x = B3Procedure_addIntConstant(p, NULL, type, 7);
    B3Value *y = B3Procedure_addIntConstant(p, NULL, type, 3);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckSub), type, NULL, 2, (B3Value *[]){ x, y });
    B3Value *other = B3Procedure_addIntConstant(p, NULL, type, 11);
    B3StackmapValue_append(p, (B3StackmapValue *)check, other, B3ValueRep_reg(regT2));
    AirSpecial *s = AirCode_checkSpecial(code, opcode, false, 4, RoleMode_SameAsRep);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow),
        reg(regT0), reg(regT1), reg(regT2), reg(regT2));
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[4] = reg(regT3);
    assert(s->type->isValid(s, &inst));
    AirInst_args(&inst)[4] = reg(regT0);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[4] = reg(regT1);
    assert(!s->type->isValid(s, &inst));
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    AirCode *code = AirCode_new(p);
    B3Value *x = B3Procedure_addIntConstant(p, NULL, B3_Int64, 7);
    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_CheckMul), B3_Int64, NULL, 2, (B3Value *[]){ x, x });
    B3StackmapValue_append(p, (B3StackmapValue *)check, x, B3ValueRep_make(B3ValueRep_WarmAny));
    AirSpecial *s = AirCode_checkSpecial(code, Air_BranchMul64, false, 5, RoleMode_SameAsRep);
    AirInst inst = AirInst_of(code, Air_Patch, check, AirArg_special(s), AirArg_resCond(Overflow),
        reg(regT0), reg(regT1), reg(regT2), reg(regT3), reg(regT4));
    assert(s->type->isValid(s, &inst));
    for (unsigned i = 2; i <= 5; ++i) {
        if (i == 4)
            continue;
        AirInst_args(&inst)[4] = AirInst_args(&inst)[i];
        assert(!s->type->isValid(s, &inst));
    }
    AirInst_args(&inst)[4] = reg(regT2);
    AirInst_args(&inst)[6] = reg(regT2);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[6] = reg(regT3);
    assert(!s->type->isValid(s, &inst));
    AirInst_args(&inst)[6] = reg(regT1);
    assert(s->type->isValid(s, &inst));
    testSubtract(code, Air_BranchSub32);
    testSubtract(code, Air_BranchSub64);
    Arena_end(&arena);
    return 0;
}
