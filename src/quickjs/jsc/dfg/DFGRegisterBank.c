/// Which value lies in which register, and which one leaves when none is free. Follows dfg/DFGRegisterBank.h (two-clause BSD).
#include "dfg_codegen.h"
#include <stdlib.h>

#define BANK_ASSERT(x) ((x) ? (void)0 : abort())
enum { DFGRegisterBank_NoIndex = 0xff };

static uint32_t DFGRegisterBank_toIndex(const DFGRegisterBank *b, Reg r)
{
    BANK_ASSERT(r < sizeof b->indices && b->indices[r] != DFGRegisterBank_NoIndex);
    return b->indices[r];
}
void DFGRegisterBank_init(DFGRegisterBank *b, const Reg *registers, uint32_t count)
{
    BANK_ASSERT(count <= sizeof b->registers);
    memset(b, 0, sizeof *b);
    memset(b->indices, DFGRegisterBank_NoIndex, sizeof b->indices);
    b->count = (uint8_t)count;
    for (uint32_t i = 0; i < 32; i++)
        b->data[i].name = InvalidVirtualRegister;
    for (uint32_t i = 0; i < count; i++) {
        BANK_ASSERT(registers[i] < sizeof b->indices && b->indices[registers[i]] == DFGRegisterBank_NoIndex);
        b->registers[i] = registers[i];
        b->indices[registers[i]] = (uint8_t)i;
    }
}
static Reg DFGRegisterBank_allocateInternal(DFGRegisterBank *b, uint32_t i, VirtualRegister *spillMe)
{
    BANK_ASSERT(i < b->count && !b->data[i].lockCount);
    *spillMe = b->data[i].name;
    b->data[i].name = InvalidVirtualRegister;
    b->data[i].spillOrder = SpillHintInvalid;
    b->data[i].lockCount = 1;
    return b->registers[i];
}
Reg DFGRegisterBank_tryAllocate(DFGRegisterBank *b)
{
    VirtualRegister ignored;
    for (uint32_t i = 0; i < b->count; i++) {
        if (!b->data[i].lockCount && b->data[i].name == InvalidVirtualRegister)
            return DFGRegisterBank_allocateInternal(b, i, &ignored);
    }
    return InvalidReg;
}
Reg DFGRegisterBank_allocate(DFGRegisterBank *b, VirtualRegister *spillMe)
{
    uint32_t lowest = b->count;
    uint32_t lowestOrder = UINT32_MAX;
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->data[i].lockCount)
            continue;
        if (b->data[i].spillOrder == SpillHintInvalid) {
            BANK_ASSERT(b->data[i].name == InvalidVirtualRegister);
            return DFGRegisterBank_allocateInternal(b, i, spillMe);
        }
        if (b->data[i].spillOrder < lowestOrder) {
            lowestOrder = b->data[i].spillOrder;
            lowest = i;
        }
    }
    BANK_ASSERT(lowest != b->count);
    return DFGRegisterBank_allocateInternal(b, lowest, spillMe);
}
VirtualRegister DFGRegisterBank_allocateSpecific(DFGRegisterBank *b, Reg r)
{
    const VirtualRegister name = DFGRegisterBank_name(b, r);
    b->data[DFGRegisterBank_toIndex(b, r)].lockCount++;
    if (name != InvalidVirtualRegister)
        DFGRegisterBank_release(b, r);
    return name;
}
VirtualRegister DFGRegisterBank_name(const DFGRegisterBank *b, Reg r) { return b->data[DFGRegisterBank_toIndex(b, r)].name; }
void DFGRegisterBank_retain(DFGRegisterBank *b, Reg r, VirtualRegister name, DFGSpillOrder order)
{
    const uint32_t i = DFGRegisterBank_toIndex(b, r);
    BANK_ASSERT(order != SpillHintInvalid && b->data[i].lockCount && b->data[i].name == InvalidVirtualRegister && name != InvalidVirtualRegister && b->data[i].spillOrder == SpillHintInvalid);
    b->data[i].name = name;
    b->data[i].spillOrder = (uint8_t)order;
}
void DFGRegisterBank_release(DFGRegisterBank *b, Reg r)
{
    const uint32_t i = DFGRegisterBank_toIndex(b, r);
    BANK_ASSERT(b->data[i].name != InvalidVirtualRegister && b->data[i].spillOrder != SpillHintInvalid);
    b->data[i].name = InvalidVirtualRegister;
    b->data[i].spillOrder = SpillHintInvalid;
}
void DFGRegisterBank_lock(DFGRegisterBank *b, Reg r) { b->data[DFGRegisterBank_toIndex(b, r)].lockCount++; }
void DFGRegisterBank_unlock(DFGRegisterBank *b, Reg r)
{
    const uint32_t i = DFGRegisterBank_toIndex(b, r);
    BANK_ASSERT(b->data[i].lockCount);
    b->data[i].lockCount--;
}
bool DFGRegisterBank_isLocked(const DFGRegisterBank *b, Reg r) { return b->data[DFGRegisterBank_toIndex(b, r)].lockCount; }
bool DFGRegisterBank_isInUse(const DFGRegisterBank *b, Reg r) { return DFGRegisterBank_isLocked(b, r) || DFGRegisterBank_name(b, r) != InvalidVirtualRegister; }
uint32_t DFGRegisterBank_lockedCount(const DFGRegisterBank *b)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < b->count; i++)
        count += b->data[i].lockCount != 0;
    return count;
}
