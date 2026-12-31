/// JavaScriptCore: b3/air/AirHandleCalleeSaves.cpp (BSD, two clauses). Written anew in C.
#include "AirStackAllocation.h"
#include "../../jit/RegisterSet.h"

static void recordRegister(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    Air_check(AirTmp_isReg(*tmp), "a name without a register when registers are saved");
    RegisterSet_add(data, AirTmp_reg(*tmp));
}

void Air_handleCalleeSaves(AirCode *c)
{
    RegisterSet used = { 0, 0 };
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i) {
            AirInst *inst = &block->insts.data[i];
            AirInst_forEachTmp(inst, recordRegister, &used);
            if (inst->opcode == Air_Patch)
                used = RegisterSet_merge(used, RegisterSet_merge(AirInst_extraClobberedRegs(inst), AirInst_extraEarlyClobberedRegs(inst)));
        }
    }
    Air_handleCalleeSavesOf(c, used);
}

void Air_handleCalleeSavesOf(AirCode *c, RegisterSet usedCalleeSaves)
{
    RegisterSet toSave = RegisterSet_filter(RegisterSet_filter(usedCalleeSaves, RegisterSet_calleeSaveRegisters()), c->mutableRegs);
    toSave = RegisterSet_exclude(toSave, RegisterSet_stackRegisters());
    if (!RegisterSet_numberOfSetRegisters(toSave))
        return;
    RegisterAtOffsetList *list = RegisterAtOffsetList_new(c->arena, toSave, FramePointerBased);
    uint32_t bytes = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if ((uint32_t)-list->registers[i].offset > bytes)
            bytes = (uint32_t)-list->registers[i].offset;
    }
    Air_check(bytes == RegisterAtOffsetList_sizeOfAreaInBytes(list), "saved registers with a hole between them");
    AirCode_setCalleeSaveRegisterAtOffsetList(c, list, AirCode_addStackSlot(c, bytes, StackSlotKind_Locked));
}
