/// What built-in modules such as `node:net` and `node:http` ask about the `Bun.ModuleGraph` of an
/// async context. The answers come from the `LkModuleGraphHooks` of `promise.h`. While nobody sets
/// them there is no module graph, and these are the answers that ModuleGraph.cpp gives a realm
/// without graphs. The unit that brings module graphs fills in the hooks, these functions stay.

#include "promise.h"

static LkValue module_graph_argument(LkCallFrame *frame)
{
    return frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED;
}

LkValue jsFunctionModuleGraphOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    if (!graphs)
        return LK_UNDEFINED;
    LkValue graph = graphs->of_context(ctx, module_graph_argument(frame), NULL);
    return graph == LK_EMPTY ? LK_UNDEFINED : graph;
}

LkValue jsFunctionModuleGraphFrameOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    LkValue entered_with = LK_UNDEFINED;
    if (graphs)
        graphs->of_context(ctx, module_graph_argument(frame), &entered_with);
    return entered_with;
}

LkValue jsFunctionIsFrameOfStoppedModuleGraph(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    return lk_bool(graphs && graphs->is_stopped(ctx, module_graph_argument(frame)));
}
