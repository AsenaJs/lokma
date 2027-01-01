/// jit/ScratchRegisterAllocator.h (BSD, two clauses): registers for a stub that runs in the middle of somebody else's code. Free ones come first; then used ones, which the stub saves around itself.
#ifndef LOKMA_SCRATCH_REGISTER_ALLOCATOR_H
#define LOKMA_SCRATCH_REGISTER_ALLOCATOR_H
#include "RegisterSet.h"

/// Begin with { .usedRegisters = … }.
typedef struct ScratchRegisterAllocator { RegisterSet usedRegisters, lockedRegisters, scratchRegisters; uint32_t numberOfReusedRegisters; } ScratchRegisterAllocator;
/// InvalidReg does nothing.
void ScratchRegisterAllocator_lock(ScratchRegisterAllocator *a, Reg reg);
/// The first two end the process if nothing is left, the others give InvalidReg if nothing is free.
GPRReg ScratchRegisterAllocator_allocateScratchGPR(ScratchRegisterAllocator *a), ScratchRegisterAllocator_tryAllocateScratchGPR(ScratchRegisterAllocator *a);
FPRReg ScratchRegisterAllocator_allocateScratchFPR(ScratchRegisterAllocator *a), ScratchRegisterAllocator_tryAllocateScratchFPR(ScratchRegisterAllocator *a);
static inline bool ScratchRegisterAllocator_didReuseRegisters(const ScratchRegisterAllocator *a) { return a->numberOfReusedRegisters; }

/// SpaceForCCall: with room on top for what a C function wants to find there. It is nothing on both processors, Windows too: JavaScriptCore calls with the convention of System V there.
typedef enum ExtraStackSpace { SpaceForCCall, NoExtraSpace } ExtraStackSpace;
enum { maxFrameExtentForSlowPathCall = 0 };
typedef struct PreservedState { uint32_t numberOfBytesPreserved; ExtraStackSpace extraStackSpaceRequirement; } PreservedState;
/// Around the stub, on each way out of it: the stack pointer has to be where the first has left it.
PreservedState ScratchRegisterAllocator_preserveReusedRegistersByPushing(const ScratchRegisterAllocator *a, MacroAssembler *jit, ExtraStackSpace extraStackSpace);
void ScratchRegisterAllocator_restoreReusedRegistersByPopping(const ScratchRegisterAllocator *a, MacroAssembler *jit, PreservedState preserved);

/// Any registers around a call: `extraBytesAtTopOfStack` stay free below them. The first gives the number of bytes that the second wants. `ignore`: what the call has given stays.
uint32_t preserveRegistersToStackForCall(MacroAssembler *jit, RegisterSet usedRegisters, uint32_t extraBytesAtTopOfStack);
void restoreRegistersFromStackForCall(MacroAssembler *jit, RegisterSet usedRegisters, RegisterSet ignore, uint32_t numberOfStackBytesUsedForRegisterPreservation, uint32_t extraBytesAtTopOfStack);
#endif
