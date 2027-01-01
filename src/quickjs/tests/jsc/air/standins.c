/// Stand-ins for what Air's core calls and nobody has written yet: the sets of registers and the prologue of the helpers of generated code, Options of the counters. All are weak: a real body in the same program wins.
/// The sets give the values of assembler/X86_64Registers.h and ARM64Registers.h (jit/RegisterSet.cpp); the emitters say their name and stop.
#include <stdio.h>
#include <stdlib.h>
#include "air.h"
#include "options.h"

#define STAND_IN __attribute__((weak))
#define STOP(name) (fprintf(stderr, "stand-in: " name " has no body in this unit\n"), exit(70))

STAND_IN OptionsStorage Options = {
#define LOKMA_ONE(type, name, value) .name = value,
    FOR_EACH_JSC_OPTION(LOKMA_ONE)
#undef LOKMA_ONE
};

#if defined(__x86_64__) || defined(_M_X64)
STAND_IN RegisterSet RegisterSet_allGPRs(void) { return (RegisterSet){ 0xffff, 0 }; }
STAND_IN RegisterSet RegisterSet_allFPRs(void) { return (RegisterSet){ UINT64_C(0xffff) << firstFPRIndex, UINT64_C(0xffff) << firstFPRIndex }; }
STAND_IN RegisterSet RegisterSet_reservedHardwareRegisters(void) { return (RegisterSet){ 0, 0 }; }
STAND_IN RegisterSet RegisterSet_calleeSaveRegisters(void) { return (RegisterSet){ 1 << X86_ebx | 1 << X86_ebp | 0xf << X86_r12, 0 }; }
#else
STAND_IN RegisterSet RegisterSet_allGPRs(void) { return (RegisterSet){ UINT32_MAX, 0 }; }
STAND_IN RegisterSet RegisterSet_allFPRs(void) { return (RegisterSet){ (uint64_t)UINT32_MAX << firstFPRIndex, (uint64_t)UINT32_MAX << firstFPRIndex }; }
#if defined(__APPLE__)
STAND_IN RegisterSet RegisterSet_reservedHardwareRegisters(void) { return (RegisterSet){ RegisterSet_bit(18) | RegisterSet_bit(linkRegister), 0 }; }
#else
STAND_IN RegisterSet RegisterSet_reservedHardwareRegisters(void) { return (RegisterSet){ RegisterSet_bit(linkRegister), 0 }; }
#endif
STAND_IN RegisterSet RegisterSet_calleeSaveRegisters(void) { return (RegisterSet){ UINT64_C(0x3ff) << 19 | RegisterSet_bit(callFrameRegister) | UINT64_C(0xff) << (firstFPRIndex + 8), 0 }; }
#endif

void emitFunctionEpilogueWithEmptyFrame(MacroAssembler *jit);
STAND_IN void emitFunctionPrologue(MacroAssembler *jit) { (void)jit; STOP("emitFunctionPrologue"); }
STAND_IN void emitFunctionEpilogue(MacroAssembler *jit) { (void)jit; STOP("emitFunctionEpilogue"); }
STAND_IN void emitFunctionEpilogueWithEmptyFrame(MacroAssembler *jit) { (void)jit; STOP("emitFunctionEpilogueWithEmptyFrame"); }
STAND_IN void emitSaveCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list) { (void)jit, (void)list; STOP("emitSaveCalleeSavesFor"); }
STAND_IN void emitRestoreCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list) { (void)jit, (void)list; STOP("emitRestoreCalleeSavesFor"); }
STAND_IN bool MacroAssembler_beginAllowScratch(MacroAssembler *jit) { (void)jit; STOP("MacroAssembler_beginAllowScratch"); return false; }
STAND_IN void MacroAssembler_endScratchScope(MacroAssembler *jit, bool before) { (void)jit, (void)before; STOP("MacroAssembler_endScratchScope"); }
STAND_IN void sub64_ir(MacroAssembler *jit, Imm imm, GPRReg dest) { (void)jit, (void)imm, (void)dest; STOP("sub64_ir"); }
STAND_IN void ret(MacroAssembler *jit) { (void)jit; STOP("ret"); }

STAND_IN uint32_t CPUFeatures_mask;
STAND_IN uint32_t CPUFeatures_supported(void) { return (CPU_AVX | CPU_ARM64_LSE) & ~CPUFeatures_mask; }
