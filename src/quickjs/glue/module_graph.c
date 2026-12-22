/// What built-in modules such as `node:net` and `node:http` ask about the `Bun.ModuleGraph` of an
/// async context. quickjs-ng has no module graph yet, so no context belongs to one: these are the
/// answers that ModuleGraph.cpp gives a realm without graphs. The unit that brings module graphs
/// replaces them.

LkValue jsFunctionModuleGraphOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue jsFunctionModuleGraphFrameOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue jsFunctionIsFrameOfStoppedModuleGraph(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}
