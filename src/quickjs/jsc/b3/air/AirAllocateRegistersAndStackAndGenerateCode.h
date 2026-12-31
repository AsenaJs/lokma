/// b3/air/AirAllocateRegistersAndStackAndGenerateCode.h (BSD, two clauses): level 0. Preparing gives every name its slot and the frame its size, before the code around it is written; the second step chooses registers
/// while it writes, and can run once. Air_generateAndAllocateRegisters() of air.h does both.
#ifndef LOKMA_AIR_GENERATE_AND_ALLOCATE_REGISTERS_H
#define LOKMA_AIR_GENERATE_AND_ALLOCATE_REGISTERS_H
#include "AirInternal.h"

typedef struct GenerateAndAllocateRegisters GenerateAndAllocateRegisters;
/// Lies in the arena of the code.
GenerateAndAllocateRegisters *GenerateAndAllocateRegisters_new(AirCode *c);
/// GenerateAndAllocateRegisters::prepareForGeneration(). Behind lowerAfterRegAlloc, lowerEntrySwitch and optimizeBlockOrder.
void GenerateAndAllocateRegisters_prepareForGeneration(GenerateAndAllocateRegisters *g);
void GenerateAndAllocateRegisters_generate(GenerateAndAllocateRegisters *g, MacroAssembler *jit);
#endif
