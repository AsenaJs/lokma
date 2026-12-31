/// What call links ask of other parts and no border declares yet. Each goes to the header of its part when that part has it; then this file goes.
#ifndef LOKMA_CALL_LINK_WANTED_H
#define LOKMA_CALL_LINK_WANTED_H
#include "Interpreter.h"
#include "MicrotaskCall.h"
#include "assembler.h"
#include "inline_cache.h"
#include "osr.h"

/// The exceptions: "x is not a function" with the text of the instruction at `index` of `codeBlock`. The frame of the caller may be gone, a tail call has thrown it away.
void throwNotAFunctionErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index), throwNotAConstructorErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index);
/// The statuses of caches, ICStatusMap.c. NULL: nothing is known of this place. ICStatusContext_get puts the merged function in front of `origin` (TerminatedCodeOrigin).
const ICStatus *ICStatusMap_get(const ICStatusMap *map, CodeOrigin origin);
const ICStatus *ICStatusContext_get(const ICStatusContext *context, CodeOrigin origin);
bool ICStatusContext_isInlined(const ICStatusContext *context, CodeOrigin origin);
/// The assembler of x64. On the thread of the runtime, in code that may run.
uint32_t MacroAssembler_patchableJumpSize(void);
void MacroAssembler_replaceWithNops(void *label, uint32_t size);
extern const char llint_get_host_call_return_value[];
#endif
