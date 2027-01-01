/// The table of thunks of one runtime, beside `thunks.h`. After jit/JITThunks.h of JavaScriptCore (two-clause BSD). It lies in the runtime; its fields are for JITThunks.c alone.
#ifndef LOKMA_JIT_THUNKS_H
#define LOKMA_JIT_THUNKS_H
#include "thunks.h"

typedef struct JITThunkEntry { const void *key; ExecutableMemoryHandle *code; bool needsCrossModifyingCodeFence; } JITThunkEntry;
struct JITThunks {
    /// Filled by JITThunks_initialize() before another thread sees the runtime, so read without a lock.
    ExecutableMemoryHandle *eagerCommonThunks[numberOfRuntimeEagerThunks];
    LazyThunk lazyCommonThunks[numberOfRuntimeLazyThunks];
    /// By the address of the generator or of the slow path's function. The lock is recursive: a generator asks for other thunks. `owner` is an address that each thread has for itself.
    struct { JITThunkEntry *entries; uint32_t capacity, count; } map;
    Lock lock;
    const void *_Atomic owner;
    uint32_t depth;
};
/// SlowPathCall.cpp: the thunk for one function of the interpreter.
ExecutableMemoryHandle *JITSlowPathCall_generateThunk(VM *vm, SlowPathFunction *function);
/// What this processor needs before it runs code that another thread has written.
void crossModifyingCodeFence(void);
#endif
