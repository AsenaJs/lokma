/// Sets of registers and where a frame keeps them. After jit/RegisterSet.cpp and jit/RegisterAtOffsetList.cpp (BSD, two clauses).
#include "RegisterSet.h"

#define GPRS(first, last) ((RegisterSet_bit(last) << 1) - RegisterSet_bit(first))
#define FPRS(first, last) GPRS(firstFPRIndex + (first), firstFPRIndex + (last))

RegisterSet RegisterSet_stackRegisters(void) { return (RegisterSet){ RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(callFrameRegister), 0 }; }
RegisterSet RegisterSet_runtimeTagRegisters(void) { return (RegisterSet){ RegisterSet_bit(numberTagRegister) | RegisterSet_bit(notCellMaskRegister), 0 }; }

#if defined(__x86_64__) || defined(_M_X64)
RegisterSet RegisterSet_allGPRs(void) { return (RegisterSet){ GPRS(X86_eax, X86_r15), 0 }; }
RegisterSet RegisterSet_allFPRs(void) { return (RegisterSet){ FPRS(0, 15), FPRS(0, 15) }; }
RegisterSet RegisterSet_reservedHardwareRegisters(void) { return (RegisterSet){ 0, 0 }; }
RegisterSet RegisterSet_macroClobberedGPRs(void) { return (RegisterSet){ RegisterSet_bit(scratchRegister), 0 }; }
RegisterSet RegisterSet_calleeSaveRegisters(void) { return (RegisterSet){ RegisterSet_bit(X86_ebx) | RegisterSet_bit(X86_ebp) | GPRS(X86_r12, X86_r15), 0 }; }
RegisterSet RegisterSet_vmCalleeSaveRegisters(void) { return (RegisterSet){ RegisterSet_bit(regCS0) | GPRS(regCS1, regCS4), 0 }; }
RegisterSet RegisterSet_llintBaselineCalleeSaveRegisters(void) { return (RegisterSet){ GPRS(regCS1, regCS4), 0 }; }
RegisterSet RegisterSet_dfgCalleeSaveRegisters(void) { return RegisterSet_vmCalleeSaveRegisters(); }
RegisterSet RegisterSet_argumentGPRs(void)
{
    return (RegisterSet){ RegisterSet_bit(argumentGPR0) | RegisterSet_bit(argumentGPR1) | RegisterSet_bit(argumentGPR2) | RegisterSet_bit(argumentGPR3) | RegisterSet_bit(argumentGPR4)
        | RegisterSet_bit(argumentGPR5), 0 };
}
#else
RegisterSet RegisterSet_allGPRs(void) { return (RegisterSet){ GPRS(0, 31), 0 }; }
RegisterSet RegisterSet_allFPRs(void) { return (RegisterSet){ ~UINT64_C(0) << firstFPRIndex, ~UINT64_C(0) << firstFPRIndex }; }
RegisterSet RegisterSet_reservedHardwareRegisters(void)
{
#if defined(__APPLE__)
    return (RegisterSet){ RegisterSet_bit(18) | RegisterSet_bit(linkRegister), 0 };
#else
    return (RegisterSet){ RegisterSet_bit(linkRegister), 0 };
#endif
}
RegisterSet RegisterSet_macroClobberedGPRs(void) { return (RegisterSet){ RegisterSet_bit(dataTempRegister) | RegisterSet_bit(memoryTempRegister), 0 }; }
RegisterSet RegisterSet_vmCalleeSaveRegisters(void) { return (RegisterSet){ GPRS(regCS0, regCS9) | FPRS(8, 15), 0 }; }
RegisterSet RegisterSet_calleeSaveRegisters(void) { return (RegisterSet){ RegisterSet_vmCalleeSaveRegisters().bits | RegisterSet_bit(callFrameRegister), 0 }; }
RegisterSet RegisterSet_llintBaselineCalleeSaveRegisters(void) { return (RegisterSet){ GPRS(regCS6, regCS9), 0 }; }
RegisterSet RegisterSet_dfgCalleeSaveRegisters(void) { return (RegisterSet){ GPRS(regCS7, regCS9), 0 }; }
RegisterSet RegisterSet_argumentGPRs(void) { return (RegisterSet){ GPRS(argumentGPR0, argumentGPR7), 0 }; }
#endif

RegisterSet RegisterSet_ftlCalleeSaveRegisters(void) { return RegisterSet_vmCalleeSaveRegisters(); }
RegisterSet RegisterSet_macroClobberedFPRs(void) { return (RegisterSet){ RegisterSet_bit(fpTempRegister), 0 }; }
RegisterSet RegisterSet_argumentFPRs(void) { return (RegisterSet){ FPRS(0, numberOfArgumentFPRs - 1), 0 }; }
RegisterSet RegisterSet_allRegisters(void) { return RegisterSet_merge(RegisterSet_allGPRs(), RegisterSet_allFPRs()); }
RegisterSet RegisterSet_allScalarRegisters(void) { return (RegisterSet){ RegisterSet_allRegisters().bits, 0 }; }
RegisterSet RegisterSet_specialRegisters(void)
{
    return RegisterSet_merge(RegisterSet_stackRegisters(), RegisterSet_merge(RegisterSet_reservedHardwareRegisters(), RegisterSet_runtimeTagRegisters()));
}
RegisterSet RegisterSet_stubUnavailableRegisters(void) { return RegisterSet_merge(RegisterSet_specialRegisters(), RegisterSet_vmCalleeSaveRegisters()); }
static RegisterSet withoutStackAndReserved(RegisterSet live)
{
    return RegisterSet_exclude(RegisterSet_exclude(live, RegisterSet_stackRegisters()), RegisterSet_reservedHardwareRegisters());
}
/// The callee's registers lose their upper half in a call all the same: `upper` of a saved register stays in the set, as in JavaScriptCore.
RegisterSet RegisterSet_registersToSaveForJSCall(RegisterSet live) { return withoutStackAndReserved(RegisterSet_exclude(live, RegisterSet_vmCalleeSaveRegisters())); }
RegisterSet RegisterSet_registersToSaveForCCall(RegisterSet live) { return withoutStackAndReserved(RegisterSet_exclude(live, RegisterSet_calleeSaveRegisters())); }

RegisterAtOffsetList *RegisterAtOffsetList_new(Arena *arena, RegisterSet set, OffsetBaseType base)
{
    RegisterAtOffsetList *list = Arena_allocate(arena, sizeof *list + RegisterSet_numberOfSetRegisters(set) * sizeof list->registers[0]);
    int32_t offset = base == FramePointerBased ? -(int32_t)RegisterSet_byteSizeOfSetRegisters(set) : 0;
    list->count = 0;
    RegisterSet_for(set, reg) {
        bool wide = set.upper & RegisterSet_bit(reg);
        if (wide)
            offset = (offset + 15) & ~15;
        list->registers[list->count++] = (RegisterAtOffset){ reg, wide ? Width128 : Width64, offset };
        offset += wide ? 16 : 8;
    }
    return list;
}
const RegisterAtOffset *RegisterAtOffsetList_find(const RegisterAtOffsetList *list, Reg reg)
{
    uint32_t low = 0, high = list->count;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (list->registers[middle].reg == reg)
            return &list->registers[middle];
        if (list->registers[middle].reg < reg)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}
uint32_t RegisterAtOffsetList_sizeOfAreaInBytes(const RegisterAtOffsetList *list)
{
    uint32_t size = 0;
    for (uint32_t i = 0; i < list->count; i++)
        size += list->registers[i].width == Width128 ? 16 : 8;
    return size;
}

#define AT(reg, offset) { reg, Width64, offset }
#if defined(__x86_64__) || defined(_M_X64)
static const RegisterAtOffsetList vmCalleeSaves = { 5, { AT(regCS0, 0), AT(regCS1, 8), AT(regCS2, 16), AT(regCS3, 24), AT(regCS4, 32) } };
static const RegisterAtOffsetList llintBaselineCalleeSaves = { 4, { AT(regCS1, -32), AT(regCS2, -24), AT(regCS3, -16), AT(regCS4, -8) } };
static const RegisterAtOffsetList dfgCalleeSaves = { 5, { AT(regCS0, -40), AT(regCS1, -32), AT(regCS2, -24), AT(regCS3, -16), AT(regCS4, -8) } };
#else
static const RegisterAtOffsetList vmCalleeSaves = { 18, { AT(regCS0, 0), AT(regCS1, 8), AT(regCS2, 16), AT(regCS3, 24), AT(regCS4, 32), AT(regCS5, 40), AT(regCS6, 48), AT(regCS7, 56),
    AT(regCS8, 64), AT(regCS9, 72), AT(firstFPRIndex + 8, 80), AT(firstFPRIndex + 9, 88), AT(firstFPRIndex + 10, 96), AT(firstFPRIndex + 11, 104), AT(firstFPRIndex + 12, 112),
    AT(firstFPRIndex + 13, 120), AT(firstFPRIndex + 14, 128), AT(firstFPRIndex + 15, 136) } };
static const RegisterAtOffsetList llintBaselineCalleeSaves = { 4, { AT(regCS6, -32), AT(regCS7, -24), AT(regCS8, -16), AT(regCS9, -8) } };
static const RegisterAtOffsetList dfgCalleeSaves = { 3, { AT(regCS7, -24), AT(regCS8, -16), AT(regCS9, -8) } };
#endif
const RegisterAtOffsetList *RegisterSet_vmCalleeSaveRegisterOffsets(void) { return &vmCalleeSaves; }
const RegisterAtOffsetList *RegisterAtOffsetList_llintBaselineCalleeSaveRegisters(void) { return &llintBaselineCalleeSaves; }
const RegisterAtOffsetList *RegisterAtOffsetList_dfgCalleeSaveRegisters(void) { return &dfgCalleeSaves; }
