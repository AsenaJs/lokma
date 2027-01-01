/// What the writers of both processors share: the buffer, the object, lists of jumps. After AssemblerBuffer.h and AbstractMacroAssembler.h of JavaScriptCore (two-clause BSD).
#include "AssemblerBuffer.h"

void AssemblerBuffer_grow(MacroAssembler *jit, uint32_t space)
{
    uint64_t needed = (uint64_t)jit->buffer.size + space;
    if (needed > INT32_MAX)
        crashBecauseMemoryIsExhausted("assembler buffer");
    uint64_t capacity = jit->buffer.capacity ? jit->buffer.capacity : 128;
    while (capacity < needed)
        capacity *= 2;
    if (capacity > INT32_MAX)
        capacity = INT32_MAX;
    if (jit->buffer.data && Arena_extend(jit->arena, jit->buffer.data, jit->buffer.capacity, (size_t)capacity)) {
        jit->buffer.capacity = (uint32_t)capacity;
        return;
    }
    uint8_t *data = Arena_allocate(jit->arena, (size_t)capacity);
    if (jit->buffer.size)
        memcpy(data, jit->buffer.data, jit->buffer.size);
    if (jit->buffer.data)
        Arena_giveBack(jit->arena, jit->buffer.data, jit->buffer.capacity);
    jit->buffer.data = data;
    jit->buffer.capacity = (uint32_t)capacity;
}

MacroAssembler *MacroAssembler_new(Arena *arena)
{
    MacroAssembler *jit = Arena_allocate(arena, sizeof(MacroAssembler));
    jit->arena = arena;
    jit->allowScratch = true;
    jit->indexOfLastWatchpoint = INT32_MIN;
    jit->indexOfTailOfLastWatchpoint = INT32_MIN;
    return jit;
}

Arena *MacroAssembler_arena(MacroAssembler *jit) { return jit->arena; }

enum { B3Oops = 155 };
void oops(MacroAssembler *jit) { abortWithReason(jit, B3Oops); }
void retVoid(MacroAssembler *jit) { ret(jit); }
void ret32_r(MacroAssembler *jit, GPRReg value) { (void)value, ret(jit); }
void ret64_r(MacroAssembler *jit, GPRReg value) { (void)value, ret(jit); }
void retFloat_f(MacroAssembler *jit, FPRReg value) { (void)value, ret(jit); }
void retDouble_f(MacroAssembler *jit, FPRReg value) { (void)value, ret(jit); }

void JumpList_append(MacroAssembler *jit, JumpList *list, Jump jump)
{
    if (Jump_isSet(jump))
        Vector_append(jit->arena, list, jump);
}

void JumpList_linkTo(MacroAssembler *jit, JumpList *list, Label to)
{
    Vector_for(list, i)
        Jump_linkTo(jit, list->data[i], to);
}

void JumpList_link(MacroAssembler *jit, JumpList *list)
{
    Vector_for(list, i)
        Jump_link(jit, list->data[i]);
}
