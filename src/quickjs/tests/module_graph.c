#include "harness.h"
#include "../glue/module_graph.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void no_context_belongs_to_a_graph(void)
{
    give("graph", lk_own(ctx, lk_new_host_function(ctx, "graph", 1, jsFunctionModuleGraphOfFrame, false)));
    give("frameOf", lk_own(ctx, lk_new_host_function(ctx, "frameOf", 1, jsFunctionModuleGraphFrameOfFrame, false)));
    give("stopped", lk_own(ctx, lk_new_host_function(ctx, "stopped", 1, jsFunctionIsFrameOfStoppedModuleGraph, false)));
    CHECK(holds("[undefined, {}, { storage: globalThis }].every(frame => graph(frame) === undefined && frameOf(frame) === undefined && stopped(frame) === false)"));
    CHECK(holds("graph() === undefined && frameOf() === undefined && stopped() === false"));
    js("graph = frameOf = stopped = undefined");
}

RUN_TESTS({ "no context belongs to a graph", no_context_belongs_to_a_graph })
