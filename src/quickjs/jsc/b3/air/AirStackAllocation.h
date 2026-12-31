/// b3/air/AirStackAllocation.h, AirHandleCalleeSaves.h (BSD, two clauses): what the two ways to give slots their places share (AirAllocateStackByGraphColoring.c, AirAllocateRegistersAndStackAndGenerateCode.c).
#ifndef LOKMA_AIR_STACK_ALLOCATION_H
#define LOKMA_AIR_STACK_ALLOCATION_H
#include "AirInternal.h"

typedef Vector(AirStackSlot *) AirStackSlotList;

/// assign(): the first place below the frame pointer where `slot` meets none of `others`, which stand from the highest offset to the lowest.
void Air_assignStackSlot(AirStackSlot *slot, const AirStackSlotList *others);
void AirStackSlotList_sortByOffset(AirStackSlotList *slots);
/// Gives all locked slots their places; one that somebody has placed already stays there. The list lies in `arena`, the highest offset first.
AirStackSlotList Air_allocateAndGetEscapedStackSlotsWithoutChangingFrameSize(Arena *arena, AirCode *c);
void Air_allocateEscapedStackSlots(AirCode *c), Air_updateFrameSizeBasedOnStackSlots(AirCode *c);

/// handleCalleeSaves() with the registers given; those that the caller does not want back are taken out of them.
void Air_handleCalleeSavesOf(AirCode *c, RegisterSet usedCalleeSaves);
#endif
