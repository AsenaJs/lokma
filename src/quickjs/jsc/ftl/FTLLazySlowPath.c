/// Slow paths whose code is made when they are first taken. After ftl/FTLLazySlowPath.cpp, FTLLazySlowPathCall.h, lazySlowPath() of ftl/FTLLowerDFGToB3.cpp and operationCompileFTLLazySlowPath of
/// ftl/FTLOperations.cpp of JavaScriptCore (two-clause BSD).
#include <stdlib.h>
#include <string.h>
#include "AssemblyHelpers.h"
#include "FTLExceptionTarget.h"
#include "FTLOSRExit.h"
#include "LinkBuffer.h"
#include "operations.h"
#include "thunks.h"

typedef struct Site {
    FTLState *state;
    Jump patchableJump;
    Label done;
    FTLExceptionTarget *exceptionTarget;
    RegisterSet usedRegisters;
    FTLLazySlowPathCode code;
    CodeOrigin origin;
    uint32_t index, callSiteIndex;
} Site;

static void linkSlowPath(LinkBuffer *l, void *data)
{
    const Site *site = data;
    struct FTLLazySlowPath *p = FTL_newZeroed(sizeof *p);
    *p = (struct FTLLazySlowPath){ .patchableJump = LinkBuffer_locationOf(l, site->patchableJump.label), .done = LinkBuffer_locationOf(l, site->done),
        .exceptionTarget = FTLExceptionTarget_label(site->exceptionTarget, l), .usedRegisters = site->usedRegisters, .callSiteIndex = site->callSiteIndex, .code = site->code };
    p->usedRegisters.upper = 0;
    site->state->jitCode->lazySlowPaths[site->index] = p;
}
static void emitEntrance(MacroAssembler *jit, void *data)
{
    Site *site = data;
    FTLState *s = site->state;
    FTLJITCode *code = s->jitCode;
    const bool before = jit->allowScratch;
    jit->allowScratch = true;
    Jump_link(jit, site->patchableJump);
    site->index = code->lazySlowPathCount;
    code->lazySlowPaths = realloc(code->lazySlowPaths, (code->lazySlowPathCount + 1) * sizeof *code->lazySlowPaths);
    FTL_REQUIRE(code->lazySlowPaths);
    code->lazySlowPaths[code->lazySlowPathCount++] = NULL;
    site->callSiteIndex = FTLState_addUniqueCallSiteIndex(s, site->origin);
#if defined(__x86_64__) || defined(_M_X64)
    push_i(jit, TrustedImm((int32_t)site->index));
#else
    pushToSaveImmediateWithoutTouchingRegisters_i(jit, TrustedImm((int32_t)site->index));
#endif
    Jump_linkThunk(jit, MacroAssembler_jump(jit), JITThunks_getByGenerator(s->graph->vm, FTL_lazySlowPathGenerationThunkGenerator));
    MacroAssembler_addLinkTask(jit, linkSlowPath, site, sizeof *site);
    jit->allowScratch = before;
}
void FTLLazySlowPath_generate(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const FTLLazySlowPathSite *given = data;
    FTLState *s = given->state;
    Site *site = Arena_allocate(s->arena, sizeof *site);
    *site = (Site){ .state = s, .origin = given->origin };
    site->code = given->make(s, params->reps, params->numReps, given->data);
    site->patchableJump = MacroAssembler_patchableJump(jit);
    site->done = MacroAssembler_label(jit);
    site->usedRegisters = B3StackmapGenerationParams_unavailableRegisters(params);
    site->exceptionTarget = FTLPatchpointExceptionHandle_scheduleExitCreation(given->handle, params);
    B3StackmapGenerationParams_addLatePath(params, emitEntrance, site);
}

void FTLLazySlowPath_generateStub(struct FTLLazySlowPath *p, VM *vm)
{
    FTL_REQUIRE(!p->stub);
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    JumpList done = { 0 }, exceptions = { 0 };
    const FTLLazySlowPathParams params = { &done, p->exceptionTarget ? &exceptions : NULL, p, vm };
    p->code.generate(jit, &params, p->code.data);
    JumpList_linkThunk(jit, &done, p->done);
    if (p->exceptionTarget)
        JumpList_linkThunk(jit, &exceptions, p->exceptionTarget);
    p->stub = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_FTLThunk, JITCompilationMustSucceed), "Lazy slow path call stub");
    Arena_end(&arena);
    MacroAssembler_repatchJump(p->patchableJump, p->stub->start);
}

JIT_OPERATION_ATTRIBUTES void *operationCompileFTLLazySlowPath(struct CallFrame *callFrame, uint32_t index)
{
    VM *vm = CallFrame_vm(callFrame);
    Heap_incrementDeferralDepth(vm);
    struct FTLLazySlowPath *p = ((FTLJITCode *)(void *)callFrame->codeBlock->jitCode)->lazySlowPaths[index];
    FTLLazySlowPath_generateStub(p, vm);
    Heap_decrementDeferralDepth(vm);
    return p->stub->start;
}

void FTLJITCode_destroyLazySlowPaths(VM *vm, FTLJITCode *code)
{
    for (uint32_t i = 0; i < code->lazySlowPathCount; i++) {
        struct FTLLazySlowPath *p = code->lazySlowPaths[i];
        if (!p)
            continue;
        if (p->stub)
            ExecutableMemoryHandle_deref(vm, p->stub);
        free(p->code.data);
        free(p);
    }
    free(code->lazySlowPaths);
    code->lazySlowPaths = NULL, code->lazySlowPathCount = 0;
}

typedef struct LazyCall { const void *function; GPRReg result; uint32_t count; EmitArg args[]; } LazyCall;
static void generateLazyCall(MacroAssembler *jit, const FTLLazySlowPathParams *params, void *data)
{
    const LazyCall *call = data;
    FTL_callOperation(jit, params->vm, params->slowPath->usedRegisters, params->slowPath->callSiteIndex, params->exceptions, call->function, call->result, call->count, call->args);
    JumpList_append(jit, params->done, MacroAssembler_jump(jit));
}
FTLLazySlowPathCode FTL_createLazyCallGenerator(const void *function, GPRReg result, uint32_t count, const EmitArg *args)
{
    LazyCall *call = FTL_newZeroed(sizeof *call + count * sizeof *args);
    *call = (LazyCall){ .function = function, .result = result, .count = count };
    if (count)
        memcpy(call->args, args, count * sizeof *args);
    return (FTLLazySlowPathCode){ generateLazyCall, call };
}
