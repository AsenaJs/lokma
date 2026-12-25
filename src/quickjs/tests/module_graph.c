#include "../lokma.h"

#define TEST_MODULE_AS_STAND_INS
#include "module.c"
#include "../glue/module_graph.c"

typedef struct FakeDomContext {
    uint32_t identifier;
    bool is_stopped;
    bool is_destroyed;
    bool is_released;
    const struct FakeDomContext *maker;
} FakeDomContext;

static FakeDomContext realm_context = { .identifier = 1 };
static FakeDomContext contexts[256];
static uint32_t context_count;
static uint32_t first;
static const LkModuleGraphHooks *set_hooks;
static bool script_is_running;
static int plugins_cleared, mocks_cleared, cwd_forgotten;
static uint32_t sqlite_closed, node_sqlite_closed;

static bool graph_is_removed;

bool Lokma__throwIfModuleGraphIsRemoved(JSContext *context)
{
    if (graph_is_removed)
        JS_ThrowTypeError(context, "removed");
    return graph_is_removed;
}

void lk_promise_set_module_graph_hooks(JSRuntime *of_runtime, const LkModuleGraphHooks *hooks)
{
    set_hooks = hooks;
}

const LkModuleGraphHooks *lk_promise_module_graph_hooks(JSRuntime *of_runtime)
{
    return set_hooks;
}

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *context, void *data), void (*destroy)(void *data), void *data)
{
    LkEventLoopTask *task = malloc(sizeof(*task));
    *task = (LkEventLoopTask){ .run = run, .destroy = destroy, .data = data };
    return task;
}

static int turns_taken;

void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *posted)
{
    LkEventLoopTask *task = posted;
    turns_taken++;
    task->run(ctx, task->data);
    task->destroy(task->data);
    free(task);
}

static JSValue (*enter_realm)(JSContext *);

void lk_builtins_set_realm_entry(JSRuntime *of_runtime, JSValue (*enter)(JSContext *))
{
    enter_realm = enter;
}

bool lk_script_is_running(JSRuntime *of_runtime)
{
    return script_is_running;
}

JSContext *lk_realm_default(JSContext *realm)
{
    return lk_context_host(realm);
}

void lk_plugins_clear(JSContext *realm)
{
    plugins_cleared++;
}

void lk_module_mock_clear(JSContext *realm)
{
    mocks_cleared++;
}

LkValue lk_exception_value(LkValue value)
{
    return value;
}

static LkValue thrown_in = LK_EMPTY;

LkValue lk_exception_async_context(LkValue value)
{
    return thrown_in;
}

void Bun__closeSQLiteDatabasesOfGraphContext(uint32_t graph_context)
{
    sqlite_closed = graph_context;
}

void Bun__closeNodeSqliteDatabasesOfGraphContext(uint32_t graph_context)
{
    node_sqlite_closed = graph_context;
}

void Bun__Process__clearCachedCwd(JSContext *realm)
{
    cwd_forgotten++;
}

void lk_node_module_set_cache(JSContext *realm)
{
    give("moduleCache", lk_own(realm, lk_module_require_cache(realm)));
}

void Bun__reportError(JSContext *realm, LkValue error)
{
    give("reportedError", error);
    js("reported.push(reportedError.message + ' in ' + (Bun.ModuleGraph.current === undefined ? 'the realm' : 'a graph'))");
}

void Bun__throwInvalidArgType(JSContext *realm, LkValue value, const char *name, const char *expected)
{
    JS_ThrowTypeError(realm, "%s must be of type %s", name, expected);
}

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *realm)
{
    return &realm_context;
}

const void *Bun__Bindgen__DomContextNative__createForModuleGraph(const void *realm)
{
    FakeDomContext *context = &contexts[context_count];
    *context = (FakeDomContext){ .identifier = ++context_count + 1 };
    return context;
}

void Bun__Bindgen__DomContextNative__setModuleGraph(JSContext *realm, const void *context, LkValue graph)
{
}

void Bun__Bindgen__DomContextNative__ownGraphContext(JSContext *realm, const void *context, const void *made)
{
    ((FakeDomContext *)made)->maker = context;
}

void Bun__Bindgen__DomContextNative__stop(JSContext *realm, const void *context)
{
    ((FakeDomContext *)context)->is_stopped = true;
}

void Bun__Bindgen__DomContextNative__moduleGraphDestroyed(const void *context)
{
    ((FakeDomContext *)context)->is_destroyed = true;
}

void Bun__Bindgen__DomContextNative__deref(const void *context)
{
    ((FakeDomContext *)context)->is_released = true;
}

uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context)
{
    return ((const FakeDomContext *)context)->identifier;
}

bool Bun__Bindgen__DomContextNative__isStopped(const void *context)
{
    return ((const FakeDomContext *)context)->is_stopped;
}

static void graphs(void)
{
    reset();
    first = context_count;
    script_is_running = true;
    give("Bun", lk_own(ctx, JS_NewObject(ctx)));
    give("ModuleGraph", lk_module_graph_constructor(ctx));
    graph_is_removed = true;
    CHECK(holds("(() => { try { new ModuleGraph(); } catch (error) { return error.message === 'removed' } })()"));
    graph_is_removed = false;
    js("Bun.ModuleGraph = ModuleGraph; globalThis.reported = []; globalThis.make = options => new ModuleGraph(options);"
       "globalThis.load = (graph, specifier) => { loaded = failed = undefined; graph.import(specifier).then(value => { loaded = value }, reason => { failed = reason }) };"
       "globalThis.loaded = globalThis.failed = undefined");
}

static void has_the_shape_of_a_class(void)
{
    graphs();
    CHECK(holds("ModuleGraph.name === 'ModuleGraph' && ModuleGraph.length === 1"));
    CHECK(holds("Object.getOwnPropertyNames(ModuleGraph.prototype).join() === 'import,dispose,run,constructor'"));
    CHECK(holds("ModuleGraph.prototype[Symbol.dispose] === ModuleGraph.prototype.dispose && Object.prototype.toString.call(make()) === '[object ModuleGraph]'"));
    CHECK(holds("(d => typeof d.get === 'function' && d.set === undefined && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(ModuleGraph, 'current'))"));
    js("ModuleGraph()");
    CHECK(threw("TypeError"));
    js("class X extends ModuleGraph { hi() { return 1 } }; globalThis.sub = new X()");
    CHECK(holds("sub.hi() === 1 && sub instanceof ModuleGraph && sub.run(() => ModuleGraph.current) === sub"));
}

static void checks_its_arguments(void)
{
    graphs();
    const char *const bad[] = { "make(1)", "make(null)", "make([])", "make(() => 1)", "make({ globals: 1 })", "make({ globals: [] })",
        "make({ onError: 1 })", "make().run(1)", "ModuleGraph.prototype.run.call({}, () => 1)", "ModuleGraph.prototype.dispose.call(1)",
        "ModuleGraph.prototype.import.call({}, 'a')" };
    for (size_t i = 0; i < countof(bad); i++) {
        size_t mark = lk_scope_open(runtime);
        js(bad[i]);
        CHECK(threw("TypeError"));
        lk_scope_close(runtime, mark);
    }
    js("make({ get globals() { throw new RangeError('globals') } })");
    CHECK(threw("RangeError"));
    js("make({ globals: { get x() { throw new RangeError('x') } } })");
    CHECK(threw("RangeError"));
    js("load(make(), 5)");
    jobs();
    CHECK(holds("failed instanceof TypeError && /specifier/.test(failed.message)"));
}

static void each_graph_has_its_modules(void)
{
    graphs();
    file("/app/dep.mjs", ESM, "export let count = 0; export const add = () => ++count; globalThis.loads = (globalThis.loads || 0) + 1");
    file("/app/main.mjs", ESM, "import * as dep from './dep.mjs'; export { dep }; export const array = () => [1]; export const main = import.meta.main");
    js("globalThis.a = make(); globalThis.b = make(); load(a, '/app/main.mjs'); load(b, '/app/main.mjs')");
    jobs();
    js("globalThis.first = loaded; load(a, '/app/main.mjs')");
    jobs();
    CHECK(holds("loads === 2 && loaded.dep.add() === 1 && first.dep.count === 0 && loaded.array() instanceof Array && loaded.main === true"));
    file("/app/q.mjs", ESM, "export const main = import.meta.main");
    js("globalThis.q = make(); load(q, '/app/q.mjs?x')");
    jobs();
    CHECK(holds("loaded.main === true"));
    js("load(q, '/app/q.mjs')");
    jobs();
    CHECK(holds("loaded.main === false"));
    js("load(a, '/app/dep.mjs')");
    jobs();
    CHECK(holds("loaded.count === 1 && loads === 2"));
    start("/app/dep.mjs");
    jobs();
    CHECK(holds("ns.count === 0 && loads === 3"));
    file("/app/top.mjs", ESM, "export default ModuleGraph.current");
    js("load(a, '/app/top.mjs')");
    jobs();
    CHECK(holds("loaded.default === a"));
    js("load(a, '/app/nothing.mjs')");
    jobs();
    CHECK(holds("failed !== undefined && loaded === undefined"));
}

static void globals_are_variables_of_the_graph(void)
{
    graphs();
    file("/app/g.mjs", ESM, "export const read = () => [x, typeof process, typeof y, globalThis.x]; export const write = value => { x = value }; export const evaluated = () => eval('x')");
    file("/app/c.cjs", CJS, "exports.seen = [x, typeof x]");
    js("globalThis.y = 'global'; globalThis.a = make({ globals: { x: 'one', process: 1 } }); globalThis.b = make({ globals: { x: 'two' } }); load(a, '/app/g.mjs')");
    jobs();
    js("globalThis.first = loaded; load(b, '/app/g.mjs')");
    jobs();
    CHECK(holds("first.read().join() === 'one,number,string,' && loaded.read().join() === 'two,object,string,'"));
    CHECK(holds("first.write('three'), first.read()[0] === 'three' && first.evaluated() === 'three' && loaded.read()[0] === 'two' && typeof x === 'undefined'"));
    js("load(a, '/app/c.cjs')");
    jobs();
    CHECK(holds("loaded.default.seen.join() === 'three,string'"));
    file("/app/h.mjs", ESM, "export default typeof hidden");
    js("load(make({ globals: Object.defineProperty({}, 'hidden', { get() { throw new Error('read') }, enumerable: false }) }), '/app/h.mjs')");
    jobs();
    CHECK(holds("failed === undefined && loaded.default === 'undefined'"));
}

static void require_made_in_a_graph_is_the_graphs(void)
{
    graphs();
    file("/app/who.cjs", CJS, "module.exports = typeof TENANT === 'undefined' ? 'host' : 'graph'");
    js("globalThis.a = make({ globals: { TENANT: true } })");
    JSValue path = JS_NewString(ctx, "/app/x.js");
    JSValue outside = lk_module_create_require(ctx, path);
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, js("a"));
    JSValue inside = lk_module_create_require(ctx, path);
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    give("inside", lk_own(ctx, inside));
    give("outside", lk_own(ctx, outside));
    CHECK(holds("inside('./who.cjs') === 'graph' && outside('./who.cjs') === 'host'"));
    JS_FreeValue(ctx, path);
}

static void what_a_program_replaces_holds_for_graphs(void)
{
    graphs();
    file("/app/a.cjs", CJS, "module.exports = require('./b.cjs')");
    file("/app/b.cjs", CJS, "module.exports = 'from b'");
    lk_module_set_resolve_filename(ctx, lk_decode(js("(specifier => specifier === './b.cjs' ? '/app/c.cjs' : specifier.replace('./', '/app/'))")));
    file("/app/c.cjs", CJS, "module.exports = 'from c'");
    js("load(make(), '/app/a.cjs')");
    jobs();
    CHECK(holds("loaded.default === 'from c'"));
    lk_module_set_resolve_filename(ctx, JS_UNDEFINED);
}

static void shared_prototypes_stay_observed(void)
{
    graphs();
    file("/app/proto.cjs", CJS, "Object.defineProperty(Array.prototype, 0, { set(value) { globalThis.hit = value }, get() { return 'from the graph' }, configurable: true })");
    js("globalThis.hit = 0; load(make(), '/app/proto.cjs')");
    jobs();
    CHECK(holds("(list => (list.push(7), hit === 7 && list[0] === 'from the graph'))([])"));
    CHECK(holds("delete Array.prototype[0]"));
}

static void run_enters_the_graph(void)
{
    graphs();
    js("globalThis.a = make(); globalThis.b = make()");
    CHECK(holds("ModuleGraph.current === undefined && a.run(() => ModuleGraph.current) === a && b.run(() => a.run(() => ModuleGraph.current)) === a"));
    CHECK(holds("a.run((p, q) => [p, q].join(), 1, 2) === '1,2' && ModuleGraph.current === undefined"));
    js("a.run(() => { throw new RangeError('from run') })");
    CHECK(threw("RangeError"));
    CHECK(holds("ModuleGraph.current === undefined"));
    CHECK(lk_module_graph_context(ctx) == NULL);
    js("a.run(() => 1)");
    LkValue graph = js("a");
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    CHECK(previous != LK_EMPTY && lk_module_graph_context(ctx) == &contexts[first]);
    CHECK(Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph) == LK_EMPTY);
    CHECK(holds("ModuleGraph.current === a"));
    LkValue inside = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, LK_EMPTY);
    CHECK(holds("ModuleGraph.current === undefined"));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, inside);
    CHECK(holds("ModuleGraph.current === a"));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(holds("ModuleGraph.current === undefined"));
}

static void what_native_code_enters_stays_for_a_checkpoint(void)
{
    graphs();
    js("globalThis.a = make()");
    LkValue graph = js("a");
    script_is_running = false;
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    CHECK(set_hooks->context_at_event_loop(ctx) != LK_UNDEFINED);
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(set_hooks->context_at_event_loop(ctx) == LK_UNDEFINED);
    script_is_running = true;
}

static void frames_of_graphs_are_left_out(void)
{
    graphs();
    js("globalThis.a = make()");
    LkValue graph = js("a");
    LkValue outer = js("({ storage: { name: 'als' }, value: 1, prev: undefined, masked: undefined })");
    JS_SetAsyncContext(rt, lk_dup(outer));
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    LkValue inner = lk_own(ctx, JS_GetAsyncContext(rt));
    CHECK(set_hooks->without_graphs(ctx, inner) == outer);
    CHECK(set_hooks->without_graphs(ctx, outer) == outer);
    CHECK(set_hooks->of_context(ctx, inner, NULL) == graph && set_hooks->of_context(ctx, outer, NULL) == LK_EMPTY);
    CHECK(set_hooks->current_frame(ctx) == inner);
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(set_hooks->current_frame(ctx) == LK_EMPTY);
    JS_SetAsyncContext(rt, JS_UNDEFINED);
}

static void answers_about_the_frames_of_graphs(void)
{
    graphs();
    give("graphOf", lk_own(ctx, lk_new_host_function(ctx, "graphOf", 1, jsFunctionModuleGraphOfFrame, false)));
    give("frameOf", lk_own(ctx, lk_new_host_function(ctx, "frameOf", 1, jsFunctionModuleGraphFrameOfFrame, false)));
    give("stopped", lk_own(ctx, lk_new_host_function(ctx, "stopped", 1, jsFunctionIsFrameOfStoppedModuleGraph, false)));
    const char *const nobodys = "[undefined, {}, { storage: 'store' }, { storage: globalThis }]"
                                ".every(frame => graphOf(frame) === undefined && frameOf(frame) === undefined && stopped(frame) === false)"
                                " && graphOf() === undefined && frameOf() === undefined && stopped() === false";
    const LkModuleGraphHooks *hooks = set_hooks;
    set_hooks = NULL;
    CHECK(holds(nobodys));
    set_hooks = hooks;
    js("globalThis.a = make()");
    CHECK(holds(nobodys));
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, js("a"));
    give("entered", lk_own(ctx, JS_GetAsyncContext(rt)));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    js("globalThis.covered = { storage: 'store', prev: { storage: {}, prev: entered } };"
       "globalThis.left = { storage: globalThis, prev: entered }");
    CHECK(holds("graphOf(entered) === a && frameOf(entered) === entered"));
    CHECK(holds("graphOf(covered) === a && frameOf(covered) === entered"));
    CHECK(holds("graphOf(left) === undefined && frameOf(left) === undefined && stopped(left) === false"));
    CHECK(holds("stopped(entered) === false && stopped(covered) === false"));
    js("a.dispose()");
    CHECK(holds("stopped(entered) === true && stopped(covered) === true && stopped(left) === false && graphOf(covered) === a"));
    js("entered = covered = left = undefined");
}

static void errors_go_to_the_handler(void)
{
    graphs();
    js("globalThis.seen = []; globalThis.a = make({ onError: (error, kind) => { seen.push(kind + ' ' + error.message + ' ' + (ModuleGraph.current === undefined)) } });"
       "globalThis.made = a.run(() => make());"
       "globalThis.plain = make();"
       "globalThis.throwing = make({ onError: () => { throw new Error('from the handler') } });"
       "globalThis.boom = new Error('boom')");
    LkValue error = js("boom");
    CHECK(!set_hooks->handle_uncaught_exception(ctx, error));
    CHECK(set_hooks->rejecting(ctx) == LK_NULL);
    LkValue graph = js("made");
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    LkValue owner = set_hooks->rejecting(ctx);
    CHECK(set_hooks->handle_uncaught_exception(ctx, error));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    thrown_in = previous;
    previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    CHECK(!set_hooks->handle_uncaught_exception(ctx, error));
    thrown_in = set_hooks->current_frame(ctx);
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(set_hooks->handle_uncaught_exception(ctx, error));
    CHECK(holds("seen.pop() === 'uncaughtException boom true'"));
    thrown_in = LK_EMPTY;
    CHECK(set_hooks->handle_unhandled_rejection(ctx, error, owner));
    CHECK(!set_hooks->handle_unhandled_rejection(ctx, error, LK_NULL));
    CHECK(holds("seen.join() === 'uncaughtException boom true,unhandledRejection boom true'"));
    graph = js("plain");
    previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    CHECK(!set_hooks->handle_uncaught_exception(ctx, error));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    graph = js("throwing");
    previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, graph);
    CHECK(set_hooks->handle_uncaught_exception(ctx, error));
    CHECK(holds("reported.join() === 'from the handler in the realm' && ModuleGraph.current === throwing"));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
}

static void a_disposed_graph_loads_nothing(void)
{
    graphs();
    Bun__Bindgen__DomContextNative__closeDatabasesOfModuleGraph(7);
    CHECK(sqlite_closed == 7 && node_sqlite_closed == 7);
    file("/app/d.mjs", ESM, "export const dyn = () => import('./dep.mjs')");
    file("/app/r.cjs", CJS, "exports.req = () => require('./c.cjs')");
    file("/app/dep.mjs", ESM, "export default 1");
    file("/app/c.cjs", CJS, "module.exports = 1");
    js("globalThis.a = make(); load(a, '/app/r.cjs')");
    jobs();
    js("globalThis.r = loaded.default; load(a, '/app/d.mjs')");
    jobs();
    js("globalThis.m = loaded; a.dispose(); a.dispose(); load(a, '/app/d.mjs'); globalThis.late = undefined; m.dyn().catch(reason => { late = reason })");
    jobs();
    CHECK(contexts[first].is_stopped);
    CHECK(holds("failed.code === 'ERR_INVALID_STATE' && late.code === 'ERR_INVALID_STATE'"));
    js("globalThis.b = make(); load(b, '/app/d.mjs')");
    jobs();
    js("globalThis.late = undefined; loaded.dyn().catch(reason => { late = reason }); b.dispose()");
    jobs();
    CHECK(holds("late.code === 'ERR_INVALID_STATE' && ModuleGraph.current === undefined"));
    CHECK(holds("[() => a.run(() => 1), () => r.req()].every(call => { try { call(); return false } catch (error) { return error.code === 'ERR_INVALID_STATE' } })"));
}

static void an_import_is_the_callers(void)
{
    graphs();
    file("/app/bad.mjs", ESM, "throw new Error('top')");
    file("/app/never.mjs", ESM, "await new Promise(() => {})");
    file("/app/dep.mjs", ESM, "export default 1");
    js("globalThis.a = make(); load(a, '/app/bad.mjs')");
    jobs();
    CHECK(holds("failed.message === 'top'"));
    js("globalThis.b = make(); load(b, '/app/never.mjs')");
    jobs();
    js("b.dispose()");
    jobs();
    CHECK(holds("loaded === undefined && failed === undefined"));
    js("globalThis.c = make(); load(c, '/app/dep.mjs'); c.dispose()");
    jobs();
    CHECK(holds("failed.code === 'ERR_INVALID_STATE'"));
}

static void an_import_of_a_graph_takes_a_turn(void)
{
    graphs();
    file("/app/loop.mjs", ESM, "export const once = n => import('./dep' + n + '.mjs')");
    file("/app/dep1.mjs", ESM, "export default 1");
    file("/app/dep2.mjs", ESM, "export default 2");
    js("globalThis.a = make(); load(a, '/app/loop.mjs')");
    jobs();
    int before = turns_taken, resolved = names_resolved;
    js("globalThis.got = []; globalThis.once = loaded.once; once(1).then(ns => { got.push(ns.default) }); 0");
    jobs();
    CHECK(turns_taken == before + 1 && names_resolved == resolved + 1 && holds("got.join() === '1'"));
    js("once(1).then(ns => { got.push(ns.default) }); 0");
    jobs();
    CHECK(turns_taken == before + 1 && holds("got.join() === '1,1'"));
    js("a.dispose(); once(2).catch(reason => { got.push(reason.code) }); 0");
    jobs();
    CHECK(holds("got.join() === '1,1,ERR_INVALID_STATE'"));
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, js("a"));
    js("once(2).then(() => { got.push('loaded') }, () => { got.push('told') }); 0");
    jobs();
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(holds("got.join() === '1,1,ERR_INVALID_STATE'"));
    js("delete globalThis.got; delete globalThis.once");
}

static void an_answer_of_a_plugin_is_for_the_graph_that_asked(void)
{
    graphs();
    has_plugins = true;
    file("/app/held.mjs", ESM, "export default ModuleGraph.current");
    js("globalThis.plugin = key => key === '/app/held.mjs' ? new Promise(resolve => { globalThis.answer = resolve }) : undefined");
    js("globalThis.a = make(); load(a, '/app/held.mjs')");
    jobs();
    CHECK(holds("loaded === undefined && typeof answer === 'function'"));
    js("answer(undefined)");
    jobs();
    CHECK(holds("failed === undefined && loaded.default === a"));
    js("load(make(), '/app/held.mjs')");
    jobs();
    js("a = undefined");
    JS_RunGC(rt);
    js("answer(undefined)");
    jobs();
    CHECK(holds("failed === undefined && loaded.default instanceof ModuleGraph"));
    has_plugins = false;
    js("delete globalThis.plugin; delete globalThis.answer");
}

static void a_disposed_graph_runs_no_deferred_module(void)
{
    graphs();
    file("/app/side.mjs", ESM, "globalThis.side = 1; export const x = 1");
    file("/app/defers.mjs", ESM, "import defer * as d from './side.mjs'; export const get = () => d.x");
    js("globalThis.a = make(); load(a, '/app/defers.mjs')");
    jobs();
    js("a.dispose(); globalThis.said = (() => { try { return loaded.get() } catch (error) { return error.code } })()");
    CHECK(holds("said === 'ERR_INVALID_STATE' && typeof side === 'undefined'"));
}

static void a_builtin_module_is_the_realms(void)
{
    graphs();
    js("globalThis.a = make()");
    LkValue previous = Bun__Bindgen__DomContextNative__enterModuleGraph(ctx, js("a"));
    JSValue left = enter_realm(ctx);
    CHECK(!JS_IsUninitialized(left) && holds("ModuleGraph.current === undefined"));
    JS_SetAsyncContext(rt, left);
    CHECK(holds("ModuleGraph.current === a"));
    Bun__Bindgen__DomContextNative__leaveModuleGraph(ctx, previous);
    CHECK(JS_IsUninitialized(enter_realm(ctx)));
}

static void a_graph_that_disposes_itself_while_it_loads(void)
{
    graphs();
    file("/app/self.mjs", ESM, "ModuleGraph.current.dispose(); export const value = 'still exported'");
    file("/app/later.mjs", ESM, "ModuleGraph.current.dispose(); await 1; export const value = 'after await'");
    file("/app/c.cjs", CJS, "module.exports = 1");
    file("/app/self.cjs", CJS, "ModuleGraph.current.dispose(); let seen; try { require('./c.cjs'); seen = 'required' } catch (e) { seen = e.code } exports.value = seen");
    file("/app/kill.mjs", ESM, "ModuleGraph.current.dispose()");
    file("/app/importer.mjs", ESM, "import './kill.mjs'; export const value = 1");
    file("/app/requirer.cjs", CJS, "exports.load = specifier => require(specifier).value");
    js("load(make(), '/app/self.mjs')");
    jobs();
    CHECK(holds("failed === undefined && loaded.value === 'still exported'"));
    js("load(make(), '/app/later.mjs')");
    jobs();
    CHECK(holds("failed === undefined && loaded.value === 'after await'"));
    js("load(make(), '/app/self.cjs')");
    jobs();
    CHECK(holds("failed === undefined && loaded.default.value === 'ERR_INVALID_STATE'"));
    js("load(make(), '/app/importer.mjs')");
    jobs();
    CHECK(holds("loaded === undefined && failed.code === 'ERR_INVALID_STATE'"));
    js("globalThis.a = make(); load(a, '/app/requirer.cjs')");
    jobs();
    js("globalThis.first = loaded.default; globalThis.b = make(); load(b, '/app/requirer.cjs')");
    jobs();
    js("globalThis.second = loaded.default");
    CHECK(holds("a.run(() => first.load('./self.mjs')) === 'still exported'"));
    CHECK(holds("(() => { try { b.run(() => second.load('./importer.mjs')); return false } catch (e) { return e.code === 'ERR_INVALID_STATE' } })()"));
    js("first = second = a = b = undefined");
}

static void the_default_require_is_the_modules(void)
{
    graphs();
    file("/app/dep.cjs", CJS, "exports.n = (globalThis.depRuns = (globalThis.depRuns || 0) + 1)");
    file("/app/uses.cjs", CJS, "exports.later = () => require('./dep.cjs').n; exports.n = exports.later()");
    js("globalThis.depRuns = 0; globalThis.a = make(); globalThis.b = make(); globalThis.c = make(); load(a, '/app/uses.cjs')");
    jobs();
    js("globalThis.A = loaded.default");
    give("original", lk_own(ctx, lk_module_overridable_require(ctx)));
    give("again", lk_own(ctx, lk_module_overridable_require(ctx)));
    CHECK(holds("original === again"));
    js("load(b, '/app/uses.cjs')");
    jobs();
    js("globalThis.B = loaded.default");
    CHECK(holds("A.n === 1 && B.n === 2 && A.later() === 1 && B.later() === 2"));
    lk_module_set_constructor_prototype(ctx, lk_decode(js("({ require: function (id) { return original.apply(this, arguments) } })")));
    js("load(c, '/app/uses.cjs')");
    jobs();
    js("globalThis.C = loaded.default");
    CHECK(holds("C.n === 3 && C.later() === 3 && A.later() === 1 && B.later() === 2"));
    js("b.dispose()");
    CHECK(holds("(() => { try { B.later(); return false } catch (e) { return e.code === 'ERR_INVALID_STATE' } })()"));
    lk_module_set_constructor_prototype(ctx, JS_UNDEFINED);
    js("A = B = C = original = again = undefined");
}

static void each_test_file_has_its_require_cache(void)
{
    graphs();
    file("/app/dep.cjs", CJS, "module.exports = 1");
    file("/app/one.cjs", CJS, "require('./dep.cjs'); module.exports = require.cache");
    file("/app/two.cjs", CJS, "require('./dep.cjs'); module.exports = require.cache");
    give("programs", lk_own(ctx, lk_module_require_cache(ctx)));
    const char *const files[] = { "/app/one.cjs", "/app/two.cjs" };
    for (size_t i = 0; i < countof(files); i++) {
        Bun__TestFile__enterModuleGraph(ctx);
        start(files[i]);
        jobs();
        js("globalThis.mine = ns.default");
        CHECK(holds("mine !== programs && moduleCache === mine"));
        CHECK(holds("mine['missing'] === undefined && !('missing' in mine) && '/app/dep.cjs' in mine"));
        CHECK(holds("Object.defineProperty(mine, 'defined', { value: 5, configurable: true }), mine.defined === 5"));
        if (i)
            CHECK(holds("saved !== mine && !('/app/two.cjs' in saved) && '/app/two.cjs' in mine"));
        js("globalThis.saved = mine");
        Bun__TestFile__leaveModuleGraph(ctx);
        CHECK(holds("moduleCache === programs"));
    }
    js("saved = mine = moduleCache = undefined");
}

static void asks_nothing_of_the_symbol_of_the_program(void)
{
    reset();
    give("Bun", lk_own(ctx, JS_NewObject(ctx)));
    ModuleGraphRealm *realm = module_graph_realm(ctx);
    JS_FreeValue(ctx, realm->constructor);
    JS_FreeValue(ctx, realm->prototype);
    realm->constructor = realm->prototype = JS_UNDEFINED;
    js("globalThis.RealSymbol = Symbol; globalThis.Symbol = Object.assign(() => {}, { dispose: 'fake' })");
    give("ModuleGraph", lk_module_graph_constructor(ctx));
    js("globalThis.Symbol = RealSymbol");
    CHECK(holds("ModuleGraph.prototype[Symbol.dispose] === ModuleGraph.prototype.dispose && !('fake' in ModuleGraph.prototype)"));
    CHECK(holds("Reflect.ownKeys(ModuleGraph).join() === 'length,name,prototype,current'"));
}

static void a_test_file_has_its_graph(void)
{
    graphs();
    file("/app/test.mjs", ESM, "globalThis.runs = (globalThis.runs || 0) + 1; export default ModuleGraph.current");
    start("/app/test.mjs");
    jobs();
    CHECK(holds("runs === 1 && ns.default === undefined"));
    js("globalThis.hostsNamespace = ns");
    uint32_t identifier = Bun__TestFile__enterModuleGraph(ctx);
    CHECK(identifier == contexts[first].identifier);
    start("/app/test.mjs");
    jobs();
    CHECK(holds("runs === 2"));
    file("/app/stuck.mjs", ESM, "await new Promise(() => {})");
    start("/app/stuck.mjs");
    jobs();
    BunString notes = Bun__evictUnfinishedModules(ctx);
    give("notes", lk_own(ctx, lk_from_bun(ctx, &notes)));
    module_string_free(&notes);
    CHECK(holds("notes.includes('/app/stuck.mjs')"));
    file("/app/cache.cjs", CJS, "module.exports = require.cache");
    start("/app/cache.cjs");
    jobs();
    JSValue cache = lk_module_require_cache(ctx);
    give("programs", lk_own(ctx, cache));
    CHECK(holds("ns.default === programs && '/app/cache.cjs' in programs"));
    main_path = "/app/first.mjs";
    file("/app/first.mjs", ESM, "export const main = import.meta.main");
    start("/app/first.mjs");
    jobs();
    CHECK(holds("ns.main === true"));
    start("/app/test.mjs");
    jobs();
    CHECK(holds("runs === 2"));
    int plugins = plugins_cleared, mocks = mocks_cleared, cwd = cwd_forgotten;
    Bun__TestFile__leaveModuleGraph(ctx);
    Bun__TestFile__leaveModuleGraph(ctx);
    CHECK(contexts[first].is_stopped && plugins_cleared == plugins + 1 && mocks_cleared == mocks + 1 && cwd_forgotten == cwd + 1);
    start("/app/test.mjs");
    jobs();
    CHECK(holds("runs === 2 && error === undefined && ns === hostsNamespace"));
    js("hostsNamespace = programs = undefined");
}

static JSValue held_job(JSContext *context, int argc, JSValueConst *argv)
{
    return JS_UNDEFINED;
}

/// The context of a graph is not made by `JS_NewContext`, and has the list of held jobs all the same.
static void a_freed_graph_releases_the_jobs_it_holds(void)
{
    JSContext *shared = lk_context_share(ctx, JS_UNDEFINED);
    CHECK(shared);
    JS_RunGC(rt);
    js_hold_jobs(shared);
    JSValue kept = JS_NewObject(shared);
    CHECK(!JS_EnqueueJob(shared, held_job, 1, (JSValueConst *)&kept));
    JS_FreeValue(shared, kept);
    CHECK(!JS_IsJobPending(rt));
    JS_RunGC(rt);
    lk_context_release(shared);
    JS_RunGC(rt);
}

static void a_graph_that_nobody_holds_is_collected(void)
{
    graphs();
    file("/app/dep.mjs", ESM, "export default 1");
    js("(() => { const g = make({ globals: { x: {} } }); load(g, '/app/dep.mjs') })()");
    jobs();
    js("loaded = failed = undefined");
    JS_RunGC(rt);
    CHECK(contexts[first].is_destroyed && contexts[first].is_released);
}

RUN_TESTS({ "has the shape of a class", has_the_shape_of_a_class },
    { "checks its arguments", checks_its_arguments },
    { "each graph has its modules", each_graph_has_its_modules },
    { "globals are variables of the graph", globals_are_variables_of_the_graph },
    { "require made in a graph is the graph's", require_made_in_a_graph_is_the_graphs },
    { "what a program replaces holds for graphs", what_a_program_replaces_holds_for_graphs },
    { "shared prototypes stay observed", shared_prototypes_stay_observed },
    { "run enters the graph", run_enters_the_graph },
    { "what native code enters stays for a checkpoint", what_native_code_enters_stays_for_a_checkpoint },
    { "frames of graphs are left out", frames_of_graphs_are_left_out },
    { "answers about the frames of graphs", answers_about_the_frames_of_graphs },
    { "errors go to the handler", errors_go_to_the_handler },
    { "a disposed graph loads nothing", a_disposed_graph_loads_nothing },
    { "an import is the caller's", an_import_is_the_callers },
    { "an import of a graph takes a turn", an_import_of_a_graph_takes_a_turn },
    { "an answer of a plugin is for the graph that asked", an_answer_of_a_plugin_is_for_the_graph_that_asked },
    { "a disposed graph runs no deferred module", a_disposed_graph_runs_no_deferred_module },
    { "a builtin module is the realm's", a_builtin_module_is_the_realms },
    { "a graph that disposes itself while it loads", a_graph_that_disposes_itself_while_it_loads },
    { "the default require is the module's", the_default_require_is_the_modules },
    { "each test file has its require cache", each_test_file_has_its_require_cache },
    { "asks nothing of the Symbol of the program", asks_nothing_of_the_symbol_of_the_program },
    { "a test file has its graph", a_test_file_has_its_graph },
    { "a graph that nobody holds is collected", a_graph_that_nobody_holds_is_collected },
    { "a freed graph releases the jobs it holds", a_freed_graph_releases_the_jobs_it_holds })
