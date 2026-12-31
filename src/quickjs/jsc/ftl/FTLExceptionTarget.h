/// Where an exception goes out of FTL code, and the slow ways that are made when they are first taken. After ftl/FTLExceptionTarget.h, FTLPatchpointExceptionHandle.h, FTLLazySlowPath.h and
/// FTLLazySlowPathCall.h of JavaScriptCore (two-clause BSD). What the nodes of the lowering call stands in ftl.h.
#ifndef LOKMA_FTL_EXCEPTION_TARGET_H
#define LOKMA_FTL_EXCEPTION_TARGET_H
#include "FTLSlowPathCall.h"
#include "ftl.h"

/// The address, in a link task: the exit of the patchpoint, or FTLState.exceptionHandler.
void *FTLExceptionTarget_label(const FTLExceptionTarget *t, LinkBuffer *l);

/// FTL::LazySlowPath. It lives in FTLJITCode.lazySlowPaths, by the number that its entrance pushes.
struct FTLLazySlowPath {
    void *patchableJump, *done, *exceptionTarget;
    RegisterSet usedRegisters;
    uint32_t callSiteIndex;
    ExecutableMemoryHandle *stub;
    /// `code.data` is NULL or comes from malloc; it goes with the slow path.
    FTLLazySlowPathCode code;
};
/// LazySlowPath::generate: once, on the thread of the runtime. The code goes to the stub from then on.
void FTLLazySlowPath_generateStub(struct FTLLazySlowPath *p, VM *vm);
/// At the end of the FTLJITCode.
void FTLJITCode_destroyLazySlowPaths(VM *vm, FTLJITCode *code);

/// createLazyCallGenerator: a slow path that is one call of `function`, whose result goes to `result` (InvalidReg: none), and jumps to the end. For a FTLLazySlowPathMaker.
FTLLazySlowPathCode FTL_createLazyCallGenerator(const void *function, GPRReg result, uint32_t count, const EmitArg *args);
#endif
