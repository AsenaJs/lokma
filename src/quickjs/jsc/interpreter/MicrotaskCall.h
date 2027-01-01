/// MicrotaskCall, MicrotaskCallCache: eight callbacks of jobs with their code, by executable. After interpreter/MicrotaskCall.h (two-clause BSD). The runtime has one cache; its links are weak, and
/// MicrotaskCallCache_reconcileWeakReferencesAtGCEnd() runs at the end of every collection.
#ifndef LOKMA_MICROTASK_CALL_H
#define LOKMA_MICROTASK_CALL_H
#include "code_block.h"

typedef struct MicrotaskCall { CallLinkInfoBase base; CodeBlock *codeBlock; struct FunctionExecutable *functionExecutable; const void *addressForCall; uint32_t numParameters; } MicrotaskCall;
/// All zero at first.
typedef struct MicrotaskCallCache { MicrotaskCall entries[VM_microtaskCallCacheSize]; uint32_t nextEntryIndex, lastHit; } MicrotaskCallCache;
/// Calls any function. `context`: the generator whose body runs, for traces, or NULL. The result is protected, or ValueException.
JSValue MicrotaskCallCache_call(MicrotaskCallCache *cache, JSGlobalObject *ctx, JSValue function, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args);
/// Also before the runtime ends: code that is thrown away later would write into an entry.
void MicrotaskCallCache_clear(MicrotaskCallCache *cache);
void MicrotaskCallCache_reconcileWeakReferencesAtGCEnd(MicrotaskCallCache *cache);
/// CallLinkInfoBase::unlinkOrUpgrade: `newCodeBlock` NULL if the code goes and nothing takes its place.
void MicrotaskCall_unlinkOrUpgrade(MicrotaskCall *c, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock);
#endif
