/// Linking, after the behaviour of LinkBuffer.cpp and LinkBuffer.h of JavaScriptCore (two-clause BSD). On arm64 the code is copied from jump to jump, and each jump becomes as short as its distance allows.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "LinkBuffer.h"
#include "../jit/ExecutableAllocator.h"
#if defined(__x86_64__) || defined(_M_X64)
#include "X86Assembler.h"
#define ENABLE_BRANCH_COMPACTION 0
#else
#include "ARM64Assembler.h"
#define ENABLE_BRANCH_COMPACTION 1
#endif

/// `code` is where it will run, `data` where it is until LinkBuffer_finalizeCode(). `offsets` has for each word of the code as it was written how many bytes went before its end.
struct LinkBuffer {
    VM *vm;
    ExecutableMemoryHandle *executableMemory;
    uint8_t *code, *data;
    int32_t *offsets;
    size_t size;
    LinkBufferProfile profile;
    JITCompilationEffort effort;
    bool completed;
    __typeof__(((MacroAssembler *)0)->linkTasks) linkTasks;
    __typeof__(((MacroAssembler *)0)->lateLinkTasks) lateLinkTasks;
};

static struct { _Atomic size_t size, count; } profileCummulativeLinked[numberOfProfiles];

const char *LinkBuffer_profileName(LinkBufferProfile profile)
{
    switch (profile) {
#define PROFILE_NAME(name) case Profile_##name: return #name;
    PROFILE_NAME(Baseline) PROFILE_NAME(DFG) PROFILE_NAME(FTL) PROFILE_NAME(DFGOSREntry) PROFILE_NAME(DFGOSRExit) PROFILE_NAME(FTLOSRExit) PROFILE_NAME(InlineCache) PROFILE_NAME(JumpIsland)
    PROFILE_NAME(Thunk) PROFILE_NAME(LLIntThunk) PROFILE_NAME(DFGThunk) PROFILE_NAME(FTLThunk) PROFILE_NAME(WasmThunk) PROFILE_NAME(ExtraCTIThunk) PROFILE_NAME(WasmOMG) PROFILE_NAME(WasmBBQ)
    PROFILE_NAME(YarrJIT) PROFILE_NAME(Uncategorized)
#undef PROFILE_NAME
    case numberOfProfiles: break;
    }
    __builtin_unreachable();
}

LinkBufferProfileStatistics LinkBuffer_profileStatistics(LinkBufferProfile profile)
{
    return (LinkBufferProfileStatistics){ atomic_load_explicit(&profileCummulativeLinked[profile].size, memory_order_relaxed),
        atomic_load_explicit(&profileCummulativeLinked[profile].count, memory_order_relaxed) };
}

void LinkBuffer_clearProfileStatistics(void)
{
    for (int i = 0; i < numberOfProfiles; i++) {
        atomic_store_explicit(&profileCummulativeLinked[i].size, 0, memory_order_relaxed);
        atomic_store_explicit(&profileCummulativeLinked[i].count, 0, memory_order_relaxed);
    }
}

static uint32_t executableOffsetFor(const LinkBuffer *l, uint32_t location)
{
    return l->offsets && location >= sizeof(int32_t) ? (uint32_t)l->offsets[location / sizeof(int32_t) - 1] : 0;
}

uint32_t LinkBuffer_offsetOf(const LinkBuffer *l, Label label)
{
    uint32_t offset = label.offset - executableOffsetFor(l, label.offset);
    if (offset > l->size) {
        fprintf(stderr, "A label lies behind the end of its code\n");
        abort();
    }
    return offset;
}

void *LinkBuffer_locationOf(LinkBuffer *l, Label label) { return l->code + LinkBuffer_offsetOf(l, label); }
void *LinkBuffer_entrypoint(const LinkBuffer *l) { return l->code; }
size_t LinkBuffer_size(const LinkBuffer *l) { return l->size; }

/// Gives `l` its place. False without room.
static bool allocate(LinkBuffer *l, MacroAssembler *jit, JITCompilationEffort effort)
{
    if (l->code) {
        if (jit->buffer.size > l->size)
            return false;
        emitNops(jit, (uint32_t)l->size - jit->buffer.size);
        return true;
    }
    while (jit->buffer.size % jitAllocationGranule)
        breakpoint(jit);
    l->executableMemory = ExecutableAllocator_allocate(l->vm, jit->buffer.size, effort);
    if (!l->executableMemory)
        return false;
    l->code = l->executableMemory->start;
    l->size = jit->buffer.size;
    return true;
}

#if ENABLE_BRANCH_COMPACTION
static struct { _Atomic size_t initialSize, finalSize, jumps, shortJumps; } linkStatistics;

LinkStatistics LinkBuffer_linkStatistics(void)
{
    return (LinkStatistics){ atomic_load_explicit(&linkStatistics.initialSize, memory_order_relaxed), atomic_load_explicit(&linkStatistics.finalSize, memory_order_relaxed),
        atomic_load_explicit(&linkStatistics.jumps, memory_order_relaxed), atomic_load_explicit(&linkStatistics.shortJumps, memory_order_relaxed) };
}

static void recordLinkOffsets(int32_t *offsets, uint32_t regionStart, uint32_t regionEnd, uint32_t offset)
{
    for (uint32_t i = regionStart / 4; i < regionEnd / 4; i++)
        offsets[i] = (int32_t)offset;
}

/// The bytes as they were written become `offsets`, word by word behind the place that is read.
static void copyCompactAndLinkCode(LinkBuffer *l, MacroAssembler *jit, uint8_t *inData, uint32_t initialSize)
{
    uint8_t *outData = Arena_allocate(jit->arena, initialSize);
    uint32_t readPtr = 0, writePtr = 0, jumpCount, canCompact = 0, shortJumps = 0;
    LinkRecord *jumpsToLink = ARM64Assembler_jumpsToLink(jit, &jumpCount);
    l->offsets = (int32_t *)inData;

    for (uint32_t i = 0; i < jumpCount; i++) {
        LinkRecord *linkRecord = &jumpsToLink[i];
        uint32_t offset = readPtr - writePtr, regionSize = linkRecord->from - readPtr, from = linkRecord->from, to = linkRecord->to;
        if (regionSize)
            memcpy(outData + writePtr, inData + readPtr, regionSize);
        recordLinkOffsets(l->offsets, readPtr, from, offset);
        readPtr += regionSize;
        writePtr += regionSize;

        const uint8_t *target = l->code + to - (to >= from ? offset : executableOffsetFor(l, to));
        ARM64JumpLinkType jumpLinkType = ARM64Assembler_computeJumpType(linkRecord, l->code + writePtr, target);
        if (ARM64Assembler_canCompact((ARM64JumpType)linkRecord->type)) {
            uint32_t delta = (uint32_t)ARM64Assembler_jumpSizeDelta((ARM64JumpType)linkRecord->type, jumpLinkType);
            canCompact += linkRecord->type != JumpNoCondition;
            if (delta) {
                shortJumps++;
                writePtr -= delta;
                recordLinkOffsets(l->offsets, from - delta, readPtr, readPtr - writePtr);
            }
        }
        linkRecord->from = writePtr;
    }
    if (initialSize > readPtr)
        memcpy(outData + writePtr, inData + readPtr, initialSize - readPtr);
    recordLinkOffsets(l->offsets, readPtr, initialSize, readPtr - writePtr);

    for (uint32_t i = 0; i < jumpCount; i++) {
        const LinkRecord *linkRecord = &jumpsToLink[i];
        ARM64Assembler_link(linkRecord, outData + linkRecord->from, l->code + linkRecord->from, l->code + linkRecord->to - executableOffsetFor(l, linkRecord->to));
    }

    uint32_t compactSize = writePtr + initialSize - readPtr;
    if (l->executableMemory) {
        l->size = compactSize;
        ExecutableMemoryHandle_shrink(l->vm, l->executableMemory, compactSize);
    } else {
        MacroAssembler *nops = MacroAssembler_new(jit->arena);
        emitNops(nops, initialSize - compactSize);
        if (nops->buffer.size)
            memcpy(outData + compactSize, nops->buffer.data, nops->buffer.size);
    }
    l->data = outData;
    memset(&jit->jumpsToLink, 0, sizeof jit->jumpsToLink);
    atomic_fetch_add_explicit(&linkStatistics.initialSize, initialSize, memory_order_relaxed);
    atomic_fetch_add_explicit(&linkStatistics.finalSize, compactSize, memory_order_relaxed);
    atomic_fetch_add_explicit(&linkStatistics.jumps, canCompact, memory_order_relaxed);
    atomic_fetch_add_explicit(&linkStatistics.shortJumps, shortJumps, memory_order_relaxed);
}
#endif

/// The label first: the last place that a jump may replace does not reach beyond the end.
static LinkBuffer *linkCode(LinkBuffer *l, MacroAssembler *jit, JITCompilationEffort effort)
{
    l->effort = effort;
    MacroAssembler_label(jit);
    if (!allocate(l, jit, effort))
        return NULL;
    l->data = jit->buffer.data;
#if ENABLE_BRANCH_COMPACTION
    copyCompactAndLinkCode(l, jit, l->data, jit->buffer.size);
#endif
    l->linkTasks = jit->linkTasks;
    l->lateLinkTasks = jit->lateLinkTasks;
    memset(&jit->buffer, 0, sizeof jit->buffer);
    memset(&jit->linkTasks, 0, sizeof jit->linkTasks);
    memset(&jit->lateLinkTasks, 0, sizeof jit->lateLinkTasks);
    return l;
}

LinkBuffer *LinkBuffer_new(MacroAssembler *jit, VM *vm, LinkBufferProfile profile, JITCompilationEffort effort)
{
    LinkBuffer *l = Arena_allocate(jit->arena, sizeof *l);
    l->vm = vm;
    l->profile = profile;
    return linkCode(l, jit, effort);
}

LinkBuffer *LinkBuffer_newRewriting(MacroAssembler *jit, void *code, size_t size, LinkBufferProfile profile)
{
    LinkBuffer *l = Arena_allocate(jit->arena, sizeof *l);
    l->code = code;
    l->size = size;
    l->profile = profile;
    return linkCode(l, jit, JITCompilationMustSucceed);
}

void LinkBuffer_destroy(LinkBuffer *l)
{
    if (!l->completed && l->executableMemory)
        ExecutableMemoryHandle_deref(l->vm, l->executableMemory);
    l->executableMemory = NULL;
    l->completed = true;
}

#if ENABLE_BRANCH_COMPACTION
/// A near call or jump goes only to code of the pool, on every processor. Elsewhere arm64 cannot reach it, and x64 only by luck: a thunk of JITThunks_get() that lies outside would stop each compile on arm64 alone.
static void checkReach(const uint8_t *from, const void *target)
{
    assert(isJITPC(target));
    if (!ARM64Assembler_canEmitJump(from, target)) {
        fprintf(stderr, "A jump out of the pool is too far for one instruction\n");
        abort();
    }
}

void LinkBuffer_link(LinkBuffer *l, Call call, const void *target)
{
    assert(!l->completed);
    if (call.offset & ARM64_isTailCall) {
        LinkBuffer_linkJump(l, (Jump){ .label = { call.offset - ARM64_isTailCall }, .type = JumpNoConditionFixedSize }, target);
        return;
    }
    AssemblerLabel from = { LinkBuffer_offsetOf(l, call) };
    if (from.offset < 4) {
        fprintf(stderr, "A call lies before the start of its code\n");
        abort();
    }
    checkReach(l->code + from.offset - 4, target);
    ARM64Assembler_linkCall(l->data, from, l->code, target);
}

/// A jump that no label of its own code has got was not made shorter: it still has the room for its long form.
void LinkBuffer_linkJump(LinkBuffer *l, Jump jump, const void *target)
{
    assert(!l->completed && Jump_isSet(jump));
    uint32_t from = LinkBuffer_offsetOf(l, jump.label);
    checkReach(l->code + from, target);
    LinkRecord record = { .from = from, .type = jump.type, .condition = jump.condition, .compareRegister = jump.compareRegister, .bitNumber = jump.bitNumber };
    switch ((ARM64JumpType)jump.type) {
    case JumpNoCondition:
    case JumpNoConditionFixedSize: record.linkType = LinkJumpNoCondition; break;
    case JumpCondition:
    case JumpConditionFixedSize: record.linkType = LinkJumpCondition; break;
    case JumpCompareAndBranch:
    case JumpCompareAndBranchFixedSize: record.linkType = LinkJumpCompareAndBranch; break;
    case JumpTestBit:
    case JumpTestBitFixedSize: record.linkType = LinkJumpTestBit; break;
    }
    ARM64Assembler_link(&record, l->data + from, l->code + from, target);
}

void LinkBuffer_patch(LinkBuffer *l, DataLabelPtr label, uint64_t value)
{
    assert(!l->completed);
    ARM64Assembler_linkPointer((uint32_t *)(void *)(l->data + LinkBuffer_offsetOf(l, label)), value);
}
#else
/// A near call or jump goes only to code of the pool, on every processor: arm64 cannot reach anything else.
static void linkRel32(LinkBuffer *l, uint32_t from, const void *target)
{
    assert(!l->completed && isJITPC(target));
    intptr_t distance = (intptr_t)target - (intptr_t)(l->code + from);
    if (from < 4 || from > l->size || distance != (int32_t)distance) {
        fprintf(stderr, "A jump out of the pool is too far for one instruction\n");
        abort();
    }
    int32_t distance32 = (int32_t)distance;
    memcpy(l->data + from - 4, &distance32, 4);
}

void LinkBuffer_link(LinkBuffer *l, Call call, const void *target) { linkRel32(l, call.offset, target); }
void LinkBuffer_linkJump(LinkBuffer *l, Jump jump, const void *target)
{
    assert(Jump_isSet(jump));
    linkRel32(l, jump.label.offset, target);
}

void LinkBuffer_patch(LinkBuffer *l, DataLabelPtr label, uint64_t value)
{
    assert(!l->completed);
    X86Assembler_linkPointer(l->data, (AssemblerLabel){ LinkBuffer_offsetOf(l, label) }, value);
}
#endif

void LinkBuffer_linkJumpList(LinkBuffer *l, const JumpList *list, const void *target)
{
    Vector_for(list, i)
        LinkBuffer_linkJump(l, list->data[i], target);
}

ExecutableMemoryHandle *LinkBuffer_finalizeCode(LinkBuffer *l, const char *simpleName)
{
    (void)simpleName;
    assert(!l->completed);
    Vector_for(&l->linkTasks, i)
        l->linkTasks.data[i].run(l, l->linkTasks.data[i].data);
    Vector_for(&l->lateLinkTasks, i)
        l->lateLinkTasks.data[i].run(l, l->lateLinkTasks.data[i].data);
    if (!ExecutableAllocator_writeNewCode(l->code, l->data, l->size)) {
        if (l->effort == JITCompilationMustSucceed) {
            fprintf(stderr, "The system gives no right to write %zu bytes of code that must succeed.\n", l->size);
            abort();
        }
        LinkBuffer_destroy(l);
        return NULL;
    }
    ExecutableAllocator_cacheFlush(l->code, l->size);
    l->completed = true;
    atomic_fetch_add_explicit(&profileCummulativeLinked[l->profile].size, l->size, memory_order_relaxed);
    atomic_fetch_add_explicit(&profileCummulativeLinked[l->profile].count, 1, memory_order_relaxed);
    return l->executableMemory;
}

static LinkTask copyTask(MacroAssembler *jit, void (*run)(LinkBuffer *l, void *data), const void *data, size_t size)
{
    LinkTask task = { run, size ? Arena_allocate(jit->arena, size) : NULL };
    if (size)
        memcpy(task.data, data, size);
    return task;
}

void MacroAssembler_addLinkTask(MacroAssembler *jit, void (*run)(LinkBuffer *l, void *data), const void *data, size_t size)
{
    Vector_append(jit->arena, &jit->linkTasks, copyTask(jit, run, data, size));
}

void MacroAssembler_addLateLinkTask(MacroAssembler *jit, void (*run)(LinkBuffer *l, void *data), const void *data, size_t size)
{
    Vector_append(jit->arena, &jit->lateLinkTasks, copyTask(jit, run, data, size));
}

typedef struct JumpToThunk { Jump jump; const void *target; } JumpToThunk;
static void linkJumpToThunk(LinkBuffer *l, void *data)
{
    const JumpToThunk *it = data;
    LinkBuffer_linkJump(l, it->jump, it->target);
}

void Jump_linkThunk(MacroAssembler *jit, Jump jump, const void *target)
{
    JumpToThunk it = { jump, target };
    MacroAssembler_addLinkTask(jit, linkJumpToThunk, &it, sizeof it);
}

void JumpList_linkThunk(MacroAssembler *jit, const JumpList *list, const void *target)
{
    Vector_for(list, i)
        Jump_linkThunk(jit, list->data[i], target);
}
