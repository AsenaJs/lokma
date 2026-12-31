/// Where the jumps of a patchpoint go that has thrown. After ftl/FTLExceptionTarget.cpp of JavaScriptCore (two-clause BSD).
#include "FTLExceptionTarget.h"
#include "FTLExceptionTargetInternal.h"
#include "LinkBuffer.h"

void *FTLExceptionTarget_label(const FTLExceptionTarget *t, LinkBuffer *l)
{
    return LinkBuffer_locationOf(l, t->isDefaultHandler ? t->state->exceptionHandler : t->state->osrExitEntrances.data[t->exitIndex]);
}
typedef struct JumpsToTarget { JumpList *jumps; const FTLExceptionTarget *target; } JumpsToTarget;
static void linkJumps(LinkBuffer *l, void *data)
{
    const JumpsToTarget *it = data;
    LinkBuffer_linkJumpList(l, it->jumps, FTLExceptionTarget_label(it->target, l));
}
JumpList *FTLExceptionTarget_jumps(FTLExceptionTarget *t, MacroAssembler *jit)
{
    const JumpsToTarget it = { Arena_allocate(t->state->arena, sizeof(JumpList)), t };
    *it.jumps = (JumpList){ 0 };
    MacroAssembler_addLinkTask(jit, linkJumps, &it, sizeof it);
    return it.jumps;
}
