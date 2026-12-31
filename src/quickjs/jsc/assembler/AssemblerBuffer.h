/// The inside of MacroAssembler that the writers of both processors and LinkBuffer share. After AssemblerBuffer.h and AbstractMacroAssembler.h of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_ASSEMBLER_BUFFER_H
#define LOKMA_ASSEMBLER_BUFFER_H
#include "assembler.h"

typedef struct AssemblerBuffer { uint8_t *data; uint32_t size, capacity; } AssemblerBuffer;

#if !defined(__x86_64__) && !defined(_M_X64)
/// A jump that is not resolved yet: LinkBuffer chooses its short or long form. `from` is the last word of the jump, `bitNumber` says 64 or 32 for a jump that compares with zero.
typedef struct LinkRecord { uint32_t from, to; uint8_t type, linkType, condition, compareRegister, bitNumber; } LinkRecord;
#endif

/// Work that waits until the code has its place. LinkBuffer_finalizeCode() runs the tasks in their order, then the late ones.
typedef struct LinkTask { void (*run)(struct LinkBuffer *link, void *data); void *data; } LinkTask;

struct MacroAssembler {
    Arena *arena;
    AssemblerBuffer buffer;
    bool allowScratch;
    int32_t indexOfLastWatchpoint, indexOfTailOfLastWatchpoint;
    Vector(LinkTask) linkTasks, lateLinkTasks;
    bool randomIsInitialized;
    uint64_t random[2];
#if !defined(__x86_64__) && !defined(_M_X64)
    bool makeJumpPatchable;
    uint32_t tempRegistersValidBits;
    int64_t tempRegisterValue[2];
    Vector(LinkRecord) jumpsToLink;
#endif
};

void AssemblerBuffer_grow(MacroAssembler *jit, uint32_t space);
static inline void AssemblerBuffer_ensureSpace(MacroAssembler *jit, uint32_t space)
{
    if (jit->buffer.capacity - jit->buffer.size < space)
        AssemblerBuffer_grow(jit, space);
}
static inline void AssemblerBuffer_putByte(MacroAssembler *jit, uint32_t byte) { jit->buffer.data[jit->buffer.size++] = (uint8_t)byte; }
static inline void AssemblerBuffer_putShort(MacroAssembler *jit, uint32_t value) { uint16_t v = (uint16_t)value; memcpy(jit->buffer.data + jit->buffer.size, &v, 2); jit->buffer.size += 2; }
static inline void AssemblerBuffer_putInt(MacroAssembler *jit, uint32_t value) { memcpy(jit->buffer.data + jit->buffer.size, &value, 4); jit->buffer.size += 4; }
static inline void AssemblerBuffer_putInt64(MacroAssembler *jit, uint64_t value) { memcpy(jit->buffer.data + jit->buffer.size, &value, 8); jit->buffer.size += 8; }
#endif
