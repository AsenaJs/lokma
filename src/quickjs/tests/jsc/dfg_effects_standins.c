/// Stand-ins for a unit of the effects, weak, so that the real body wins by itself. A word of zeros is an InferredValue that is still valid; the lists of a realm are watched if `watchesRealm` says so.
/// What belongs to a part that is not linked stops with its name.
#include "dfg_abstract.h"
#include <stdio.h>
#include <stdlib.h>
#define STANDIN __attribute__((weak))

bool watchesRealm = true;

static _Noreturn void stopWith(const char *name)
{
    fprintf(stderr, "stand-in: %s has no body in this unit\n", name);
    exit(70);
}
STANDIN WatchpointState InferredValue_state(const InferredValue *v) { return *(const uintptr_t *)v ? IsInvalidated : ClearWatchpoint; }
STANDIN RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { return (RealmWatchpointSets *)ctx; }
STANDIN bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set)
{
    (void)g, (void)ctx, (void)set;
    return watchesRealm;
}
STANDIN CodeOrigin *InlineCallFrame_getCallerSkippingTailCalls(InlineCallFrame *frame, InlineCallFrameKind *callerCallKind)
{
    (void)callerCallKind;
    return &frame->directCaller;
}
STANDIN bool DFG_isInt32(DFGUseKind use) { return use == Int32Use || use == KnownInt32Use; }
STANDIN DFGAbstractValue *DFGInPlaceAbstractState_forNode(DFGInPlaceAbstractState *s, DFGNodeFlowProjection node)
{
    (void)s, (void)node;
    stopWith("DFGInPlaceAbstractState_forNode");
}
