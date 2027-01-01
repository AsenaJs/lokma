#undef NDEBUG
#include "RegisterSet.h"
#include <assert.h>

static void checkSet(RegisterSet set, uint64_t bits, uint64_t upper)
{
    assert(set.bits == bits && set.upper == upper);
}

static void abi(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    uint64_t gprs = 0xffff, fprs = UINT64_C(0xffff) << 32;
    uint64_t vm = 0xf008, stack = 0x30, reserved = 0, tags = 0xc000;
    checkSet(RegisterSet_argumentGPRs(), 0x3c6, 0);
    checkSet(RegisterSet_macroClobberedGPRs(), 0x800, 0);
    checkSet(RegisterSet_macroClobberedFPRs(), UINT64_C(1) << 47, 0);
    checkSet(RegisterSet_calleeSaveRegisters(), 0xf028, 0);
    checkSet(RegisterSet_llintBaselineCalleeSaveRegisters(), 0xf000, 0);
    checkSet(RegisterSet_dfgCalleeSaveRegisters(), vm, 0);
#else
    uint64_t gprs = UINT32_MAX, fprs = UINT64_MAX << 32;
    uint64_t vm = (UINT64_C(0xff) << 40) | 0x1ff80000, stack = 0xa0000000, reserved = 0x40000000, tags = 0x18000000;
#if !defined(__linux__)
    reserved |= 0x40000;
#endif
    checkSet(RegisterSet_argumentGPRs(), 0xff, 0);
    checkSet(RegisterSet_macroClobberedGPRs(), 0x30000, 0);
    checkSet(RegisterSet_macroClobberedFPRs(), UINT64_C(1) << 63, 0);
    checkSet(RegisterSet_calleeSaveRegisters(), vm | 0x20000000, 0);
    checkSet(RegisterSet_llintBaselineCalleeSaveRegisters(), 0x1e000000, 0);
    checkSet(RegisterSet_dfgCalleeSaveRegisters(), 0x1c000000, 0);
#endif
    checkSet(RegisterSet_allGPRs(), gprs, 0);
    checkSet(RegisterSet_allFPRs(), fprs, fprs);
    checkSet(RegisterSet_argumentFPRs(), UINT64_C(0xff) << 32, 0);
    checkSet(RegisterSet_allRegisters(), gprs | fprs, fprs);
    checkSet(RegisterSet_allScalarRegisters(), gprs | fprs, 0);
    checkSet(RegisterSet_stackRegisters(), stack, 0);
    checkSet(RegisterSet_reservedHardwareRegisters(), reserved, 0);
    checkSet(RegisterSet_runtimeTagRegisters(), tags, 0);
    checkSet(RegisterSet_specialRegisters(), stack | reserved | tags, 0);
    checkSet(RegisterSet_stubUnavailableRegisters(), stack | reserved | tags | vm, 0);
    checkSet(RegisterSet_vmCalleeSaveRegisters(), vm, 0);
    checkSet(RegisterSet_ftlCalleeSaveRegisters(), vm, 0);
    RegisterSet all = RegisterSet_allRegisters();
    uint64_t save = (all.bits & ~(stack | reserved | vm)) | fprs;
    checkSet(RegisterSet_registersToSaveForJSCall(all), save, fprs);
    checkSet(RegisterSet_registersToSaveForCCall(all), save, fprs);
    checkSet(RegisterSet_registersToSaveForCCall(RegisterSet_vmCalleeSaveRegisters()), 0, 0);
    checkSet(RegisterSet_registersToSaveForJSCall(RegisterSet_argumentGPRs()), RegisterSet_argumentGPRs().bits, 0);
}

static void layout(const RegisterAtOffsetList *list, RegisterSet set, OffsetBaseType base)
{
    set.bits |= set.upper;
    uint32_t bytes = RegisterSet_byteSizeOfSetRegisters(set);
    assert(list->count == RegisterSet_numberOfSetRegisters(set));
    assert(RegisterAtOffsetList_sizeOfAreaInBytes(list) == bytes);
    int32_t offset = base == FramePointerBased ? -(int32_t)bytes : 0;
    uint32_t index = 0;
    for (Reg r = 0; r < 64; r++) {
        const RegisterAtOffset *entry = RegisterAtOffsetList_find(list, r);
        if (!(set.bits & RegisterSet_bit(r))) {
            assert(!entry);
            continue;
        }
        assert(entry == &list->registers[index++] && entry->reg == r && entry->offset == offset);
        bool wide = set.upper & RegisterSet_bit(r);
        assert(entry->width == (wide ? Width128 : Width64));
        offset += wide ? 16 : 8;
    }
    assert(offset == (base == FramePointerBased ? 0 : (int32_t)bytes));
    assert(!RegisterAtOffsetList_find(list, InvalidReg));
}

int main(void)
{
    abi();
    layout(RegisterSet_vmCalleeSaveRegisterOffsets(), RegisterSet_vmCalleeSaveRegisters(), ZeroBased);
    layout(RegisterAtOffsetList_llintBaselineCalleeSaveRegisters(), RegisterSet_llintBaselineCalleeSaveRegisters(), FramePointerBased);
    layout(RegisterAtOffsetList_dfgCalleeSaveRegisters(), RegisterSet_dfgCalleeSaveRegisters(), FramePointerBased);
    Arena arena;
    Arena_begin(&arena);
    for (unsigned i = 0; i < 4096; i++) {
        RegisterSet set = { (i & 3) | ((uint64_t)((i >> 2) & 31) << 32), (uint64_t)(i >> 7) << 32 };
        layout(RegisterAtOffsetList_new(&arena, set, ZeroBased), set, ZeroBased);
        layout(RegisterAtOffsetList_new(&arena, set, FramePointerBased), set, FramePointerBased);
    }
    RegisterSet all = RegisterSet_allRegisters();
    layout(RegisterAtOffsetList_new(&arena, all, FramePointerBased), all, FramePointerBased);
    RegisterSet live = { 0, RegisterSet_bit(firstFPRIndex + 8) };
    RegisterSet spills[] = { RegisterSet_registersToSaveForCCall(live), RegisterSet_registersToSaveForJSCall(live),
        RegisterSet_registersToSaveForCCall(all), RegisterSet_registersToSaveForJSCall(all) };
    for (unsigned i = 0; i < sizeof spills / sizeof spills[0]; i++) {
        RegisterAtOffsetList *list = RegisterAtOffsetList_new(&arena, spills[i], FramePointerBased);
        assert(list->count == RegisterSet_numberOfSetRegisters(spills[i]));
        assert(RegisterAtOffsetList_sizeOfAreaInBytes(list) == RegisterSet_byteSizeOfSetRegisters(spills[i]));
        layout(list, spills[i], FramePointerBased);
    }
    Arena_end(&arena);
    return 0;
}
