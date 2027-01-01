/// Slow calls out of FTL code, and the thunks that they share. After ftl/FTLSlowPathCall.h and FTLThunks.h of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_FTL_SLOW_PATH_CALL_H
#define LOKMA_FTL_SLOW_PATH_CALL_H
#include "thunks.h"

/// FTL::Thunks of one runtime: the thunk of each SlowPathCallKey. Whoever lays out the VM gives the place, zeroed; FTLThunks_destroy() at its end, before the memory for code goes.
typedef struct FTLThunks {
    struct { SlowPathCallKey key; ExecutableMemoryHandle *code; } *entries;
    uint32_t capacity, count;
    /// The way back from a thunk to its key, by the address of the code. The same capacity.
    struct { const void *thunk; SlowPathCallKey key; } *fromThunk;
    Lock lock;
} FTLThunks;
FTLThunks *VM_ftlThunks(VM *vm);
void FTLThunks_destroy(VM *vm);
/// The key that this thunk was asked for with. Ends the process for any other address. A copy: the table grows.
SlowPathCallKey FTLThunks_keyForSlowPathCallThunk(VM *vm, const void *thunk);
ExecutableMemoryHandle *FTL_slowPathCallThunkGenerator(VM *vm, const SlowPathCallKey *key);

/// callOperation of FTLSlowPathCall.h: saves of `used` what the call would overwrite, but `result`; writes `callSite` into the frame unless it is FTL_noCallSite; `result` InvalidReg for none.
/// `exceptions` NULL: does not ask. The arguments may lie in any register. The second form loads its target from `function`.
#define FTL_noCallSite UINT32_MAX
Call FTL_callOperation(MacroAssembler *jit, VM *vm, RegisterSet used, uint32_t callSite, JumpList *exceptions, const void *function, GPRReg result, uint32_t count, const EmitArg *args);
Call FTL_callOperationIndirect(MacroAssembler *jit, VM *vm, RegisterSet used, uint32_t callSite, JumpList *exceptions, Address function, GPRReg result, uint32_t count, const EmitArg *args);
#endif
