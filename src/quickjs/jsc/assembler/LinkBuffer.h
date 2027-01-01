/// Linking: what LinkBuffer.h of JavaScriptCore (two-clause BSD) offers beyond `assembler.h`.
///
/// LinkBuffer_new() gives the code its place in the pool and keeps the bytes in ordinary memory of the compile. All that is linked goes into these bytes. LinkBuffer_finalizeCode() runs the tasks, copies
/// once and flushes. So nothing may be patched at its final address before that: take LinkBuffer_patch(), where JavaScriptCore calls MacroAssembler::repatchPointer() in a task.
///
/// A compiler thread may link new code. In one-address mode only the owning runtime thread may finalize a rewrite on shared runtime pages, while it is outside JIT code.
/// The address of a place is known as soon as LinkBuffer_new() has returned.
#ifndef LOKMA_LINK_BUFFER_H
#define LOKMA_LINK_BUFFER_H
#include "AssemblerBuffer.h"

/// For code that takes the place of finished code: the `size` bytes at `code`. NULL if it is longer; what it leaves over becomes nops. LinkBuffer_finalizeCode() gives NULL for it.
LinkBuffer *LinkBuffer_newRewriting(MacroAssembler *jit, void *code, size_t size, LinkBufferProfile profile);
/// For a LinkBuffer that is not finalized: its memory goes back. After LinkBuffer_finalizeCode() it does nothing.
void LinkBuffer_destroy(LinkBuffer *l);
void LinkBuffer_linkJumpList(LinkBuffer *l, const JumpList *list, const void *target);
/// The number of MacroAssembler_moveWithPatch() and its like.
void LinkBuffer_patch(LinkBuffer *l, DataLabelPtr label, uint64_t value);
void *LinkBuffer_entrypoint(const LinkBuffer *l);
uint32_t LinkBuffer_offsetOf(const LinkBuffer *l, Label label);
/// The bytes of the code, on arm64 after its jumps became short.
size_t LinkBuffer_size(const LinkBuffer *l);

/// MacroAssembler::addLinkTask and addLateLinkTask. `size` bytes of `data` are copied, `run` gets the copy.
void MacroAssembler_addLinkTask(MacroAssembler *jit, void (*run)(LinkBuffer *l, void *data), const void *data, size_t size);
void MacroAssembler_addLateLinkTask(MacroAssembler *jit, void (*run)(LinkBuffer *l, void *data), const void *data, size_t size);
/// Jump::linkThunk: a jump to code that is finished.
void Jump_linkThunk(MacroAssembler *jit, Jump jump, const void *target), JumpList_linkThunk(MacroAssembler *jit, const JumpList *list, const void *target);

/// The bytes and numbers of all code by profile, since the start or LinkBuffer_clearProfileStatistics().
typedef struct LinkBufferProfileStatistics { size_t size, count; } LinkBufferProfileStatistics;
LinkBufferProfileStatistics LinkBuffer_profileStatistics(LinkBufferProfile profile);
void LinkBuffer_clearProfileStatistics(void);
const char *LinkBuffer_profileName(LinkBufferProfile profile);
#if !defined(__x86_64__) && !defined(_M_X64)
/// dumpLinkStatistics: bytes before and after, jumps that can become short, and those that did.
typedef struct LinkStatistics { size_t initialSize, finalSize, jumps, shortJumps; } LinkStatistics;
LinkStatistics LinkBuffer_linkStatistics(void);
#endif
#endif
