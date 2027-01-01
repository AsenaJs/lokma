/// The thunk that all exits call until they have code of their own. After ftl/FTLThunks.cpp and FTLSaveRestore.cpp of JavaScriptCore (two-clause BSD).
#include "FTLOSRExit.h"
#include "DFGOSRExitCompilerCommon.h"
#include "thunks.h"

static bool isKept(Reg reg) { return reg != stackPointerRegister && reg != callFrameRegister; }
static RegisterSet allRegisters(void) { return RegisterSet_exclude(RegisterSet_merge(RegisterSet_allGPRs(), RegisterSet_allFPRs()), RegisterSet_reservedHardwareRegisters()); }

void FTL_saveAllRegisters(MacroAssembler *jit, void *buffer)
{
    const RegisterSet all = allRegisters();
    const GPRReg base = regT0;
    store64_rm(jit, base, (Address){ stackPointerRegister, 0 });
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)buffer), base);
    for (Reg reg = 0; reg < firstFPRIndex; reg++)
        if (reg != base && reg != stackPointerRegister && RegisterSet_contains(all, reg))
            store64_rm(jit, reg, (Address){ base, reg * 8 });
    const GPRReg other = regT1;
    load64_mr(jit, (Address){ stackPointerRegister, 0 }, other);
    store64_rm(jit, other, (Address){ base, base * 8 });
    for (Reg reg = firstFPRIndex; reg < 64; reg++)
        if (RegisterSet_contains(all, reg))
            storeDouble_fm(jit, reg, (Address){ base, reg * 8 });
}
void FTL_restoreAllRegisters(MacroAssembler *jit, void *buffer)
{
    const RegisterSet all = allRegisters();
    const GPRReg base = regT0;
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)buffer), base);
    for (Reg reg = firstFPRIndex; reg < 64; reg++)
        if (RegisterSet_contains(all, reg))
            loadDouble_mf(jit, (Address){ base, reg * 8 }, reg);
    for (Reg reg = 0; reg < firstFPRIndex; reg++)
#if !defined(__x86_64__) && !defined(_M_X64)
        if (reg != base && reg != linkRegister && isKept(reg) && RegisterSet_contains(all, reg))
#else
        if (reg != base && isKept(reg) && RegisterSet_contains(all, reg))
#endif
            load64_mr(jit, (Address){ base, reg * 8 }, reg);
    load64_mr(jit, (Address){ base, base * 8 }, base);
}

static ExecutableMemoryHandle *genericGenerationThunkGenerator(MacroAssembler *jit, VM *vm, const void *operation, const char *name)
{
    int32_t misalignment = FTL_pushToSaveByteOffset;
    pushToSave_r(jit, callFrameRegister);
    move_rr(jit, stackPointerRegister, callFrameRegister);
    misalignment += FTL_pushToSaveByteOffset;
    int32_t pops = 0;
    do {
        misalignment += FTL_pushToSaveByteOffset;
        pops++;
    } while (misalignment % 16);
    sub64_ir(jit, TrustedImm(pops * FTL_pushToSaveByteOffset), stackPointerRegister);
    ScratchBuffer *scratch = VM_scratchBufferForSize(vm, FTL_registerBufferSize);
    FTL_saveAllRegisters(jit, scratch->values);
    load64_mr(jit, (Address){ callFrameRegister, 0 }, argumentGPR0);
    load64_mr(jit, (Address){ stackPointerRegister, misalignment - FTL_pushToSaveByteOffset }, argumentGPR1);
    prepareCallOperation(jit, vm);
    MacroAssembler_callOperation(jit, operation);
    move_rr(jit, returnValueGPR, regT0);
    load64_mr(jit, (Address){ stackPointerRegister, pops * FTL_pushToSaveByteOffset }, callFrameRegister);
    pops += 2;
    add64_ir(jit, TrustedImm(pops * FTL_pushToSaveByteOffset), stackPointerRegister);
#if defined(__x86_64__) || defined(_M_X64)
    push_r(jit, regT0);
#else
    move_rr(jit, regT0, linkRegister);
#endif
    FTL_restoreAllRegisters(jit, scratch->values);
    ret(jit);
    return LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_FTLThunk, JITCompilationMustSucceed), name);
}

ExecutableMemoryHandle *FTL_osrExitGenerationThunkGenerator(VM *vm)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
#if !defined(__x86_64__) && !defined(_M_X64)
    pushToSave_r(jit, linkRegister);
#endif
    adjustFrameAndStackInOSRExitCompilerThunk(jit, vm, JITType_FTLJIT);
    ExecutableMemoryHandle *code = genericGenerationThunkGenerator(jit, vm, (const void *)(uintptr_t)operationCompileFTLOSRExit, "FTL OSR exit generation thunk");
    Arena_end(&arena);
    return code;
}
ExecutableMemoryHandle *FTL_lazySlowPathGenerationThunkGenerator(VM *vm)
{
    Arena arena;
    Arena_begin(&arena);
    ExecutableMemoryHandle *code = genericGenerationThunkGenerator(MacroAssembler_new(&arena), vm, (const void *)(uintptr_t)operationCompileFTLLazySlowPath, "FTL lazy slow path generation thunk");
    Arena_end(&arena);
    return code;
}
