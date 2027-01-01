/// JavaScriptCore: b3/air/AirStackAllocation.cpp (BSD, two clauses). Written anew in C.
#include "AirStackAllocation.h"

enum { stackAlignmentBytes = 16 };

static int64_t roundUp(int64_t to, int64_t bytes) { return (bytes + to - 1) / to * to; }

static void setFrameSizeFor(AirCode *c, const AirStackSlotList *slots)
{
    int64_t frameSize = 0;
    Vector_for(slots, i) {
        const AirStackSlot *slot = slots->data[i];
        if (slot && -(int64_t)slot->offsetFromFP > frameSize)
            frameSize = -(int64_t)slot->offsetFromFP;
    }
    frameSize = roundUp(stackAlignmentBytes, frameSize);
    Air_check(frameSize <= INT32_MAX, "a frame too large");
    AirCode_setFrameSize(c, (uint32_t)frameSize);
}

void Air_assignStackSlot(AirStackSlot *slot, const AirStackSlotList *others)
{
    int64_t size = slot->byteSize, alignment = AirStackSlot_alignment(slot), offset = -roundUp(alignment, size), previous = 0;
    Vector_for(others, i) {
        const AirStackSlot *other = others->data[i];
        int64_t start = other->offsetFromFP;
        Air_check(start < 0 && start <= previous, "slots out of order");
        previous = start;
        if (offset < start + other->byteSize && start < offset + size)
            offset = -roundUp(alignment, size - start);
    }
    Air_check(offset >= INT32_MIN, "a frame too large");
    slot->offsetFromFP = (int32_t)offset;
}

static int byOffsetDescending(const void *a, const void *b)
{
    const AirStackSlot *x = *(AirStackSlot *const *)a, *y = *(AirStackSlot *const *)b;
    if (x->offsetFromFP != y->offsetFromFP)
        return x->offsetFromFP > y->offsetFromFP ? -1 : 1;
    return x->index < y->index ? -1 : x->index > y->index;
}

void AirStackSlotList_sortByOffset(AirStackSlotList *slots)
{
    if (slots->size > 1)
        qsort(slots->data, slots->size, sizeof *slots->data, byOffsetDescending);
}

AirStackSlotList Air_allocateAndGetEscapedStackSlotsWithoutChangingFrameSize(Arena *arena, AirCode *c)
{
    Air_check(!c->frameSize, "a frame that has a size before its slots have places");
    AirStackSlotList assigned = { 0 }, worklist = { 0 };
    Vector_for(&c->stackSlots, i) {
        AirStackSlot *slot = c->stackSlots.data[i];
        if (!slot)
            continue;
        if (AirStackSlot_isSpill(slot)) {
            Air_check(!slot->offsetFromFP, "a spill slot that has a place already");
            continue;
        }
        if (slot->offsetFromFP)
            Vector_append(arena, &assigned, slot);
        else
            Vector_append(arena, &worklist, slot);
    }
    AirStackSlotList_sortByOffset(&assigned);
    while (worklist.size) {
        AirStackSlot *slot = Vector_takeLast(&worklist);
        Air_assignStackSlot(slot, &assigned);
        Vector_append(arena, &assigned, slot);
        uint32_t at = assigned.size - 1;
        for (; at && assigned.data[at - 1]->offsetFromFP < slot->offsetFromFP; at--)
            assigned.data[at] = assigned.data[at - 1];
        assigned.data[at] = slot;
    }
    return assigned;
}

void Air_allocateEscapedStackSlots(AirCode *c)
{
    Arena arena;
    Arena_begin(&arena);
    AirStackSlotList slots = Air_allocateAndGetEscapedStackSlotsWithoutChangingFrameSize(&arena, c);
    setFrameSizeFor(c, &slots);
    Arena_end(&arena);
}

void Air_updateFrameSizeBasedOnStackSlots(AirCode *c)
{
    setFrameSizeFor(c, &(AirStackSlotList){ c->stackSlots.data, c->stackSlots.size, c->stackSlots.capacity });
}
