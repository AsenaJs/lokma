/// The accesses by index, for the shared handlers of InlineCacheIndexed.c and for the stubs of all cases that FTL's places get. After bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_INLINE_CACHE_INDEXED_H
#define LOKMA_INLINE_CACHE_INDEXED_H
#include "InlineCacheHandlers.h"

typedef struct IndexedAccessRegisters { GPRReg baseGPR, propertyGPR, valueGPR, arrayProfileGPR, scratchGPR, scratch2GPR, scratch3GPR; FPRReg scratchFPR; } IndexedAccessRegisters;
/// fallThrough: another kind of object. failAndIgnore: the slow way, and the miss is not worth a look. failAndRepatch: the slow way, and it is. Those "AfterPreserve" leave behind preserveScratch.
typedef struct IndexedAccessJumps { JumpList fallThrough, failAndIgnore, failAndRepatch, failAndIgnoreAfterPreserve, failAndRepatchAfterPreserve; } IndexedAccessJumps;
/// preserveScratch runs once, behind the last jump that goes to another case; NULL: nothing to preserve. succeed writes how the place goes on, and may run twice.
typedef struct IndexedAccessHooks { void (*preserveScratch)(MacroAssembler *jit, void *context); void (*succeed)(MacroAssembler *jit, void *context); void *context; } IndexedAccessHooks;

/// Lists, texts, arguments and typed arrays: load, store, `in`, delete, and the store of a list's `length` (propertyGPR is not used). The index is an Int32 already. `vm` counts for IndexedStringLoad only.
/// The barrier behind a store is the caller's. isDirect: a typed array out of bounds goes the slow way, which throws.
void InlineCacheCompiler_emitIndexedAccess(MacroAssembler *jit, VM *vm, AccessCaseType type, bool isDirect, const IndexedAccessRegisters *regs, IndexedAccessJumps *jumps, const IndexedAccessHooks *hooks);
/// The JSType of a typed array's case.
uint8_t AccessCaseType_typedArrayType(AccessCaseType type);
/// The shared handler of a case by index or of ArrayLengthStore at this kind of place, a CommonJITThunkID; -1: none (Proxy, fixed keys and megamorphic cases among them).
int InlineCacheCompiler_indexedThunk(AccessCaseType type, AccessType access);
#endif
