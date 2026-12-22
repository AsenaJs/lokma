#include "harness.h"
#include "../glue/module_graph.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const LkModuleGraphHooks *set_hooks;

const LkModuleGraphHooks *lk_promise_module_graph_hooks(JSRuntime *of_runtime)
{
    return set_hooks;
}

static LkValue walk_of_context(JSContext *realm, LkValue async_context, LkValue *entered_with)
{
    LkValue global = lk_own(realm, JS_GetGlobalObject(realm));
    LkValue current = async_context;
    while (JS_IsObject(lk_decode(current))) {
        LkValue storage = lk_own(realm, JS_GetPropertyStr(realm, lk_decode(current), "storage"));
        if (storage == global)
            break;
        if (JS_IsObject(lk_decode(storage))) {
            LkValue is_stopped = lk_own(realm, JS_GetPropertyStr(realm, lk_decode(storage), "isStopped"));
            if (is_stopped != LK_UNDEFINED) {
                if (entered_with)
                    *entered_with = current;
                return storage;
            }
        }
        current = lk_own(realm, JS_GetPropertyStr(realm, lk_decode(current), "prev"));
    }
    return LK_EMPTY;
}

static bool walk_is_stopped(JSContext *realm, LkValue async_context)
{
    LkValue graph = walk_of_context(realm, async_context, NULL);
    return graph != LK_EMPTY && lk_own(realm, JS_GetPropertyStr(realm, lk_decode(graph), "isStopped")) == LK_TRUE;
}

static void give_functions(void)
{
    give("graph", lk_own(ctx, lk_new_host_function(ctx, "graph", 1, jsFunctionModuleGraphOfFrame, false)));
    give("frameOf", lk_own(ctx, lk_new_host_function(ctx, "frameOf", 1, jsFunctionModuleGraphFrameOfFrame, false)));
    give("stopped", lk_own(ctx, lk_new_host_function(ctx, "stopped", 1, jsFunctionIsFrameOfStoppedModuleGraph, false)));
}

static void take_functions(void)
{
    js("graph = frameOf = stopped = undefined");
}

static void no_context_belongs_to_a_graph(void)
{
    give_functions();
    CHECK(holds("[undefined, {}, { storage: globalThis }].every(frame => graph(frame) === undefined && frameOf(frame) === undefined && stopped(frame) === false)"));
    CHECK(holds("graph() === undefined && frameOf() === undefined && stopped() === false"));
    take_functions();
}

static void asks_the_hooks_about_the_context(void)
{
    static const LkModuleGraphHooks hooks = {
        .is_stopped = walk_is_stopped,
        .of_context = walk_of_context,
    };
    set_hooks = &hooks;
    give_functions();
    js("globalThis.running = { isStopped: false }; globalThis.halted = { isStopped: true };"
       "globalThis.entered = { storage: running, prev: undefined };"
       "globalThis.covered = { storage: 'store', prev: { storage: {}, prev: entered } };"
       "globalThis.disposed = { storage: 'store', prev: { storage: halted } };");
    CHECK(holds("graph(entered) === running && frameOf(entered) === entered"));
    CHECK(holds("graph(covered) === running && frameOf(covered) === entered"));
    CHECK(holds("[undefined, {}, { storage: 'store' }, { storage: globalThis, prev: entered }]"
                ".every(frame => graph(frame) === undefined && frameOf(frame) === undefined && stopped(frame) === false)"));
    CHECK(holds("graph() === undefined && frameOf() === undefined && stopped() === false"));
    CHECK(holds("stopped(disposed) === true && graph(disposed) === halted && frameOf(disposed) === disposed.prev"));
    CHECK(holds("stopped(entered) === false && stopped(covered) === false"));
    take_functions();
    js("running = halted = entered = covered = disposed = undefined");
    set_hooks = NULL;
}

RUN_TESTS({ "no context belongs to a graph", no_context_belongs_to_a_graph },
          { "asks the hooks about the context", asks_the_hooks_about_the_context })
