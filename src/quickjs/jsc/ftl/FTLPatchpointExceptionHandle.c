/// The handle of a patchpoint that may throw: the exit into the `catch` of this function, or the common way out. After ftl/FTLPatchpointExceptionHandle.cpp of JavaScriptCore (two-clause BSD).
#include "FTLExceptionTarget.h"
#include "FTLExceptionTargetInternal.h"
#include "LinkBuffer.h"
#include "plan.h"

struct FTLPatchpointExceptionHandle {
    FTLState *state;
    /// NULL: nobody in this function catches.
    FTLOSRExitDescriptor *descriptor;
    DFGNodeOrigin origin;
    uint32_t dfgNodeIndex, offset;
    UnlinkedHandlerInfo handler;
};

FTLPatchpointExceptionHandle *FTLPatchpointExceptionHandle_create(FTLState *s, FTLOSRExitDescriptor *d, DFGNodeOrigin origin, uint32_t dfgNodeIndex, uint32_t offset, const UnlinkedHandlerInfo *handler)
{
    FTLPatchpointExceptionHandle *h = Arena_allocate(s->arena, sizeof *h);
    *h = (FTLPatchpointExceptionHandle){ s, d, origin, dfgNodeIndex, offset, *handler };
    return h;
}
FTLPatchpointExceptionHandle *FTLPatchpointExceptionHandle_defaultHandle(FTLState *s, uint32_t dfgNodeIndex)
{
    if (!s->defaultExceptionHandle) {
        s->defaultExceptionHandle = Arena_allocate(s->arena, sizeof *s->defaultExceptionHandle);
        *s->defaultExceptionHandle = (FTLPatchpointExceptionHandle){ .state = s, .dfgNodeIndex = dfgNodeIndex };
    }
    return s->defaultExceptionHandle;
}

static uint32_t createHandle(FTLPatchpointExceptionHandle *h, ExitKind kind, const B3StackmapGenerationParams *params)
{
    return FTLOSRExitDescriptor_emitOSRExitLater(h->descriptor, h->state, kind, h->origin, params, h->dfgNodeIndex, h->offset);
}
FTLExceptionTarget *FTLPatchpointExceptionHandle_scheduleExitCreation(FTLPatchpointExceptionHandle *h, const B3StackmapGenerationParams *params)
{
    FTLExceptionTarget *t = Arena_allocate(h->state->arena, sizeof *t);
    *t = (FTLExceptionTarget){ .state = h->state, .isDefaultHandler = !h->descriptor };
    if (h->descriptor)
        t->exitIndex = createHandle(h, ExitKind_ExceptionCheck, params);
    return t;
}

typedef struct UnwindHandler { FTLState *state; CodeBlock *codeBlock; HandlerInfo handler; uint32_t exitIndex; } UnwindHandler;
static void appendHandler(void *data)
{
    const UnwindHandler *it = data;
    CodeBlock_appendExceptionHandler(it->codeBlock, it->handler);
}
static void linkHandler(LinkBuffer *l, void *data)
{
    UnwindHandler *it = data;
    it->handler.nativeCode = LinkBuffer_locationOf(l, it->state->osrExitEntrances.data[it->exitIndex]);
    JITPlan_addMainThreadFinalizationTask(it->state->graph->plan, appendHandler, it);
}
static void addHandlerLinkTask(MacroAssembler *jit, void *data) { MacroAssembler_addLinkTask(jit, linkHandler, data, sizeof(UnwindHandler)); }
void FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(FTLPatchpointExceptionHandle *h, const B3StackmapGenerationParams *params, uint32_t callSite)
{
    if (!h->descriptor)
        return;
    FTLState *s = h->state;
    UnwindHandler *it = Arena_allocate(s->arena, sizeof *it);
    *it = (UnwindHandler){ .state = s, .codeBlock = s->graph->codeBlock, .exitIndex = createHandle(h, ExitKind_GenericUnwind, params) };
    it->handler = (HandlerInfo){ .start = callSite, .end = callSite + 1, .target = h->handler.target, .type = h->handler.type };
    s->osrExits.data[it->exitIndex].exceptionHandlerCallSite = callSite;
    B3StackmapGenerationParams_addLatePath(params, addHandlerLinkTask, it);
}
