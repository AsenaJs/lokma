/// `Bun.ModuleGraph`, in place of ModuleGraph.cpp, and the module graph of each test file of `bun test --isolate=modules`.
///
/// A graph runs its modules in a context of its own that `lk_context_share` makes: the same global object and intrinsics,
/// but its own registry of modules, and its own lexical variables for the names of `globals`. Which graph's script is
/// running is what the async context says: a frame shaped like the `Frame` of `async_hooks` whose `storage` is the graph,
/// or the global object for a frame that leaves the graph that the frames below are in.

#include "../module.h"
#include "../module_mock.h"
#include "../plugins.h"
#include "../realm.h"
#include "promise.h"

#ifdef _WIN32
#include <direct.h>
#define getcwd _getcwd
#define MODULE_GRAPH_REFERRER "\\[module-graph]"
#else
#include <unistd.h>
#define MODULE_GRAPH_REFERRER "/[module-graph]"
#endif

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
const void *Bun__Bindgen__DomContextNative__createForModuleGraph(const void *realm);
void Bun__Bindgen__DomContextNative__setModuleGraph(JSContext *ctx, const void *context, LkValue graph);
void Bun__Bindgen__DomContextNative__ownGraphContext(JSContext *ctx, const void *context, const void *made);
void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *task);
void Bun__Bindgen__DomContextNative__stop(JSContext *ctx, const void *context);
void Bun__Bindgen__DomContextNative__moduleGraphDestroyed(const void *context);
void Bun__Bindgen__DomContextNative__deref(const void *context);
uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context);
bool Bun__Bindgen__DomContextNative__isStopped(const void *context);
bool Lokma__throwIfModuleGraphIsRemoved(JSContext *ctx);
__attribute__((weak)) void Bun__closeSQLiteDatabasesOfGraphContext(uint32_t graph_context);
__attribute__((weak)) void Bun__closeNodeSqliteDatabasesOfGraphContext(uint32_t graph_context);
void Bun__Process__clearCachedCwd(JSContext *ctx);
void Bun__reportError(JSContext *ctx, LkValue error);
void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected);

typedef struct ModuleGraph {
    JSContext *ctx;
    const void *dom_context;
    JSValue on_error;
    JSValue maker;
    JSValue frame;
} ModuleGraph;

typedef struct ModuleGraphRuntime {
    bool is_ready;
    JSClassID id;
    JSAtom storage;
    JSAtom previous;
    JSAtom value;
    JSAtom masked;
} ModuleGraphRuntime;

typedef struct ModuleGraphRealm {
    bool is_ready;
    JSValue self;
    JSValue prototype;
    JSValue constructor;
    JSValue entered;
    JSValue test_file;
} ModuleGraphRealm;

static void module_graph_runtime_release(JSRuntime *rt, void *opaque)
{
    ModuleGraphRuntime *state = opaque;
    if (!state->is_ready)
        return;
    JS_FreeAtomRT(rt, state->storage);
    JS_FreeAtomRT(rt, state->previous);
    JS_FreeAtomRT(rt, state->value);
    JS_FreeAtomRT(rt, state->masked);
    state->storage = state->previous = state->value = state->masked = JS_ATOM_NULL;
}

static const LkStateOps module_graph_runtime_ops = {
    .size = sizeof(ModuleGraphRuntime),
    .release = module_graph_runtime_release,
};

static void module_graph_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ModuleGraphRealm *realm = opaque;
    if (!realm->is_ready)
        return;
    JS_MarkValue(rt, realm->self, mark);
    JS_MarkValue(rt, realm->prototype, mark);
    JS_MarkValue(rt, realm->constructor, mark);
    JS_MarkValue(rt, realm->entered, mark);
    JS_MarkValue(rt, realm->test_file, mark);
}

static void module_graph_realm_release(JSRuntime *rt, void *opaque)
{
    ModuleGraphRealm *realm = opaque;
    if (!realm->is_ready)
        return;
    realm->is_ready = false;
    JS_FreeValueRT(rt, realm->self);
    JS_FreeValueRT(rt, realm->prototype);
    JS_FreeValueRT(rt, realm->constructor);
    JS_FreeValueRT(rt, realm->entered);
    JS_FreeValueRT(rt, realm->test_file);
}

static const LkStateOps module_graph_realm_ops = {
    .size = sizeof(ModuleGraphRealm),
    .mark = module_graph_realm_mark,
    .release = module_graph_realm_release,
};

/// The state of `ctx`, which for the context of a graph is another one than that of the realm.
static ModuleGraphRealm *module_graph_state_of(JSContext *ctx)
{
    ModuleGraphRealm *realm = lk_state(ctx, LK_UNIT_MODULE_GRAPH, &module_graph_realm_ops);
    if (realm->is_ready)
        return realm;
    realm->self = realm->prototype = realm->constructor = realm->entered = realm->test_file = JS_UNDEFINED;
    realm->is_ready = true;
    return realm;
}

static ModuleGraphRealm *module_graph_realm(JSContext *ctx)
{
    return module_graph_state_of(lk_realm_default(ctx));
}

static void module_graph_finalize(JSRuntime *rt, JSValueConst value);
static void module_graph_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);

static const JSClassDef module_graph_class = {
    .class_name = "ModuleGraph",
    .finalizer = module_graph_finalize,
    .gc_mark = module_graph_mark,
};

static ModuleGraphRuntime *module_graph_runtime(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    ModuleGraphRuntime *state = lk_runtime_state(rt, LK_UNIT_MODULE_GRAPH, &module_graph_runtime_ops);
    if (state->is_ready)
        return state;
    JS_NewClassID(rt, &state->id);
    if (JS_NewClass(rt, state->id, &module_graph_class) < 0)
        abort();
    state->storage = JS_NewAtom(ctx, "storage");
    state->previous = JS_NewAtom(ctx, "prev");
    state->value = JS_NewAtom(ctx, "value");
    state->masked = JS_NewAtom(ctx, "masked");
    state->is_ready = true;
    return state;
}

/// The runtime state if a graph was made, which is what everything that is asked often looks at first.
static ModuleGraphRuntime *module_graph_made(JSRuntime *rt)
{
    ModuleGraphRuntime *state = lk_runtime_state(rt, LK_UNIT_MODULE_GRAPH, &module_graph_runtime_ops);
    return state->is_ready ? state : NULL;
}

static ModuleGraph *module_graph_native(JSRuntime *rt, JSValueConst value)
{
    const ModuleGraphRuntime *state = module_graph_made(rt);
    return state && JS_IsObject(value) ? JS_GetOpaque(value, state->id) : NULL;
}

static bool module_graph_is_stopped(const ModuleGraph *graph)
{
    return Bun__Bindgen__DomContextNative__isStopped(graph->dom_context);
}

static void module_graph_finalize(JSRuntime *rt, JSValueConst value)
{
    ModuleGraphRuntime *state = lk_runtime_state(rt, LK_UNIT_MODULE_GRAPH, &module_graph_runtime_ops);
    ModuleGraph *graph = JS_GetOpaque(value, state->id);
    if (!graph)
        return;
    if (graph->dom_context) {
        Bun__Bindgen__DomContextNative__moduleGraphDestroyed(graph->dom_context);
        Bun__Bindgen__DomContextNative__deref(graph->dom_context);
    }
    JS_FreeValueRT(rt, graph->on_error);
    JS_FreeValueRT(rt, graph->maker);
    JS_FreeValueRT(rt, graph->frame);
    if (graph->ctx)
        lk_context_release(graph->ctx);
    free(graph);
}

static void module_graph_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    ModuleGraphRuntime *state = lk_runtime_state(rt, LK_UNIT_MODULE_GRAPH, &module_graph_runtime_ops);
    const ModuleGraph *graph = JS_GetOpaque(value, state->id);
    if (!graph)
        return;
    JS_MarkValue(rt, graph->on_error, mark);
    JS_MarkValue(rt, graph->maker, mark);
    JS_MarkValue(rt, graph->frame, mark);
    if (graph->ctx)
        mark(rt, &graph->ctx->header);
}

/// An own data property of a frame, borrowed from it: `undefined` if it has none.
static JSValueConst module_graph_field(JSContext *ctx, JSValueConst frame, JSAtom name)
{
    JSPropertyDescriptor property;
    if (JS_GetOwnProperty(ctx, &property, frame, name) <= 0)
        return JS_UNDEFINED;
    JSValue value = property.value;
    JS_FreeValue(ctx, property.getter);
    JS_FreeValue(ctx, property.setter);
    JS_FreeValue(ctx, value);
    return value;
}

/// The graph whose context the frames headed by `frame` are inside of, borrowed, and in `entered_with` the frame that
/// entered it. `undefined` for none.
static JSValueConst module_graph_of_frame(JSContext *ctx, JSValueConst frame, JSValueConst *entered_with)
{
    const ModuleGraphRuntime *state = module_graph_made(JS_GetRuntime(ctx));
    if (!state)
        return JS_UNDEFINED;
    JSContext *realm = lk_realm_default(ctx);
    for (JSValueConst current = frame; JS_IsObject(current); current = module_graph_field(realm, current, state->previous)) {
        JSValueConst storage = module_graph_field(realm, current, state->storage);
        if (JS_IsUndefined(storage))
            break;
        if (module_graph_native(JS_GetRuntime(ctx), storage)) {
            if (entered_with)
                *entered_with = current;
            return storage;
        }
        if (lk_peek(storage) == lk_peek(realm->global_obj))
            break;
    }
    return JS_UNDEFINED;
}

static JSValueConst module_graph_current(JSContext *ctx, JSValueConst *entered_with)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    if (!module_graph_made(rt))
        return JS_UNDEFINED;
    JSValue context = JS_GetAsyncContext(rt);
    JSValueConst graph = module_graph_of_frame(ctx, context, entered_with);
    JS_FreeValue(ctx, context);
    return graph;
}

/// A frame for `storage` over `previous`, with the properties that the `Frame` of `async_hooks` has.
static JSValue module_graph_frame(JSContext *ctx, JSValueConst storage, JSValueConst previous)
{
    JSContext *realm = lk_realm_default(ctx);
    const ModuleGraphRuntime *state = module_graph_runtime(realm);
    JSValue frame = JS_NewObjectProto(realm, JS_NULL);
    if (JS_IsException(frame))
        return frame;
    JSValueConst masked = JS_IsObject(previous) ? module_graph_field(realm, previous, state->masked) : JS_UNDEFINED;
    if (JS_DefinePropertyValue(realm, frame, state->storage, js_dup(storage), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValue(realm, frame, state->value, JS_UNDEFINED, JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValue(realm, frame, state->previous, js_dup(previous), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValue(realm, frame, state->masked, js_dup(masked), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(realm, frame);
        return JS_EXCEPTION;
    }
    return frame;
}

/// Makes the context of `graph` current, or with `undefined` that of the realm. Gives what `JS_SetAsyncContext` puts
/// back, `JS_UNINITIALIZED` if it is current already, `JS_EXCEPTION` without memory.
static JSValue module_graph_make_current(JSContext *ctx, JSValueConst graph)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    if (lk_peek(module_graph_current(ctx, NULL)) == lk_peek(graph))
        return JS_UNINITIALIZED;
    JSValue previous = JS_GetAsyncContext(rt);
    const ModuleGraph *native = module_graph_native(rt, graph);
    JSValue frame = native && (JS_IsUndefined(previous) || JS_IsNull(previous))
        ? js_dup(native->frame)
        : module_graph_frame(ctx, native ? graph : lk_realm_default(ctx)->global_obj, previous);
    if (JS_IsException(frame)) {
        JS_FreeValue(ctx, previous);
        return frame;
    }
    JS_SetAsyncContext(rt, frame);
    return previous;
}

/// With no script on the stack a microtask checkpoint resets the async context: to what native code has entered.
static void module_graph_note_entered(JSContext *ctx, JSValueConst context)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    if (!module_graph_made(rt) || lk_script_is_running(rt))
        return;
    ModuleGraphRealm *realm = module_graph_realm(ctx);
    JSValue previous = realm->entered;
    realm->entered = JS_IsObject(context) ? js_dup(context) : JS_UNDEFINED;
    JS_FreeValue(ctx, previous);
}

static void module_graph_note_current(JSContext *ctx)
{
    JSValue context = JS_GetAsyncContext(JS_GetRuntime(ctx));
    module_graph_note_entered(ctx, context);
    JS_FreeValue(ctx, context);
}

/// Enters as native code that the event loop calls does. Gives what `module_graph_leave` takes.
static JSValue module_graph_enter(JSContext *ctx, JSValueConst graph)
{
    JSValue previous = module_graph_make_current(ctx, graph);
    if (!JS_IsUninitialized(previous) && !JS_IsException(previous))
        module_graph_note_current(ctx);
    return previous;
}

/// Takes `previous` over.
static void module_graph_leave(JSContext *ctx, JSValue previous)
{
    if (JS_IsUninitialized(previous) || JS_IsException(previous))
        return;
    module_graph_note_entered(ctx, previous);
    JS_SetAsyncContext(JS_GetRuntime(ctx), previous);
}

static JSValue module_graph_enter_own(JSContext *ctx)
{
    JSValue graph = js_dup(module_graph_state_of(ctx)->self);
    JSValue previous = module_graph_make_current(ctx, graph);
    JS_FreeValue(ctx, graph);
    return JS_IsException(previous) ? JS_UNINITIALIZED : previous;
}

static JSValue module_graph_enter_realm(JSContext *ctx)
{
    JSValue previous = module_graph_make_current(ctx, JS_UNDEFINED);
    if (!JS_IsException(previous))
        return previous;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_UNINITIALIZED;
}

/// A graph that was given no `onError` is part of the program of the graph whose script made it.
static JSValueConst module_graph_given_errors(JSContext *ctx, JSValueConst graph)
{
    const ModuleGraph *native;
    while ((native = module_graph_native(JS_GetRuntime(ctx), graph)) && JS_IsUndefined(native->on_error))
        graph = native->maker;
    return native ? graph : JS_UNDEFINED;
}

static bool module_graph_deliver(JSContext *ctx, JSValueConst graph, LkValue error, const char *kind)
{
    JSContext *realm = lk_realm_default(ctx);
    JSValue owner = js_dup(module_graph_given_errors(ctx, graph));
    const ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), owner);
    if (!native)
        return false;
    JSValue on_error = js_dup(native->on_error);
    JSValue maker = js_dup(native->maker);
    JSValue previous = module_graph_make_current(realm, maker);
    JSValue arguments[] = { js_dup(lk_decode(lk_exception_value(error))), JS_NewString(realm, kind) };
    JSValue result = JS_Call(realm, on_error, JS_UNDEFINED, 2, vc(arguments));
    if (JS_IsException(result) && !JS_IsUncatchableError(JS_GetRuntime(realm)->current_exception)) {
        LkRuntime *runtime = lk_runtime(realm);
        size_t mark = lk_scope_open(runtime);
        LkValue thrown = lk_own(realm, JS_GetException(realm));
        Bun__reportError(realm, thrown);
        lk_scope_close(runtime, mark);
    }
    JS_FreeValue(realm, result);
    JS_FreeValue(realm, arguments[0]);
    JS_FreeValue(realm, arguments[1]);
    if (!JS_IsUninitialized(previous) && !JS_IsException(previous))
        JS_SetAsyncContext(JS_GetRuntime(ctx), previous);
    JS_FreeValue(realm, maker);
    JS_FreeValue(realm, on_error);
    JS_FreeValue(realm, owner);
    return true;
}

static LkValue module_graph_current_frame(JSContext *ctx)
{
    JSValueConst entered_with = JS_UNDEFINED;
    if (JS_IsUndefined(module_graph_current(ctx, &entered_with)))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(entered_with));
}

static LkValue module_graph_rejecting(JSContext *ctx)
{
    JSValueConst graph = module_graph_given_errors(ctx, module_graph_current(ctx, NULL));
    return JS_IsUndefined(graph) ? LK_NULL : lk_own(ctx, js_dup(graph));
}

/// `async_context` without the frames of graphs. Frames older than the oldest of them are kept, newer ones are copied.
static LkValue module_graph_without_graphs(JSContext *ctx, LkValue async_context)
{
    const ModuleGraphRuntime *state = module_graph_made(JS_GetRuntime(ctx));
    if (!state)
        return async_context;
    JSContext *realm = lk_realm_default(ctx);
    JSValueConst *frames = NULL;
    size_t count = 0, capacity = 0, rebuild = 0;
    for (JSValueConst frame = lk_decode(async_context); JS_IsObject(frame); frame = module_graph_field(realm, frame, state->previous)) {
        if (count == capacity) {
            capacity = capacity ? capacity * 2 : 16;
            frames = realloc(frames, capacity * sizeof(*frames));
            if (!frames)
                abort();
        }
        frames[count++] = frame;
        JSValueConst storage = module_graph_field(realm, frame, state->storage);
        if (module_graph_native(JS_GetRuntime(ctx), storage) || lk_peek(storage) == lk_peek(realm->global_obj))
            rebuild = count;
    }
    if (!rebuild) {
        free(frames);
        return async_context;
    }
    JSValue result = js_dup(module_graph_field(realm, frames[rebuild - 1], state->previous));
    for (size_t i = rebuild - 1; i-- > 0 && !JS_IsException(result);) {
        JSValueConst storage = module_graph_field(realm, frames[i], state->storage);
        if (module_graph_native(JS_GetRuntime(ctx), storage) || lk_peek(storage) == lk_peek(realm->global_obj))
            continue;
        JSValue copy = module_graph_frame(realm, storage, result);
        if (!JS_IsException(copy)) {
            JS_SetProperty(realm, copy, state->value, js_dup(module_graph_field(realm, frames[i], state->value)));
            JS_SetProperty(realm, copy, state->masked, js_dup(module_graph_field(realm, frames[i], state->masked)));
        }
        JS_FreeValue(realm, result);
        result = copy;
    }
    free(frames);
    return lk_own(ctx, result);
}

static LkValue module_graph_context_at_event_loop(JSContext *ctx)
{
    return lk_own(ctx, js_dup(module_graph_realm(ctx)->entered));
}

static bool module_graph_is_stopped_frame(JSContext *ctx, LkValue async_context)
{
    JSValueConst graph = module_graph_of_frame(ctx, lk_decode(async_context), NULL);
    const ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), graph);
    return native && module_graph_is_stopped(native);
}

static void module_graph_entered(JSContext *ctx, LkValue async_context)
{
    module_graph_note_entered(ctx, lk_decode(async_context));
}

static bool module_graph_handle_uncaught(JSContext *ctx, LkValue error)
{
    LkValue thrown_in = lk_exception_async_context(error);
    JSValueConst graph = thrown_in == LK_EMPTY ? module_graph_current(ctx, NULL) : module_graph_of_frame(ctx, lk_decode(thrown_in), NULL);
    return module_graph_deliver(ctx, graph, error, "uncaughtException");
}

static bool module_graph_handle_rejection(JSContext *ctx, LkValue reason, LkValue owner)
{
    return module_graph_deliver(ctx, lk_decode(owner), reason, "unhandledRejection");
}

static LkValue module_graph_of_context(JSContext *ctx, LkValue async_context, LkValue *entered_with)
{
    JSValueConst frame = JS_UNDEFINED;
    JSValueConst graph = module_graph_of_frame(ctx, lk_decode(async_context), &frame);
    if (JS_IsUndefined(graph))
        return LK_EMPTY;
    if (entered_with)
        *entered_with = lk_own(ctx, js_dup(frame));
    return lk_own(ctx, js_dup(graph));
}

static const LkModuleGraphHooks module_graph_hooks = {
    .current_frame = module_graph_current_frame,
    .rejecting = module_graph_rejecting,
    .without_graphs = module_graph_without_graphs,
    .context_at_event_loop = module_graph_context_at_event_loop,
    .is_stopped = module_graph_is_stopped_frame,
    .entered = module_graph_entered,
    .handle_uncaught_exception = module_graph_handle_uncaught,
    .handle_unhandled_rejection = module_graph_handle_rejection,
    .of_context = module_graph_of_context,
};

const void *lk_module_graph_context(JSContext *ctx)
{
    const ModuleGraph *graph = module_graph_native(JS_GetRuntime(ctx), module_graph_current(ctx, NULL));
    return graph ? graph->dom_context : NULL;
}

static JSContext *module_graph_current_realm(JSContext *ctx)
{
    const ModuleGraph *graph = module_graph_native(JS_GetRuntime(ctx), module_graph_current(ctx, NULL));
    return graph ? graph->ctx : NULL;
}

typedef struct ModuleGraphTurn {
    JSContext *ctx;
    JSJobFunc *job;
    JSValue async_context;
    int argc;
    JSValue argv[];
} ModuleGraphTurn;

static void module_graph_turn_free(void *data)
{
    ModuleGraphTurn *turn = data;
    if (lk_thread_runtime) {
        for (int i = 0; i < turn->argc; i++)
            JS_FreeValue(turn->ctx, turn->argv[i]);
        JS_FreeValue(turn->ctx, turn->async_context);
        JS_FreeContext(turn->ctx);
    }
    free(turn);
}

static void module_graph_turn_run(JSContext *ctx, void *data)
{
    ModuleGraphTurn *turn = data;
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSValue previous = JS_GetAsyncContext(rt);
    JS_SetAsyncContext(rt, js_dup(turn->async_context));
    if (JS_EnqueueJob(turn->ctx, turn->job, turn->argc, vc(turn->argv)) < 0)
        abort();
    JS_SetAsyncContext(rt, previous);
}

static void module_graph_take_turn(JSContext *ctx, JSJobFunc *job, int argc, JSValueConst *argv)
{
    ModuleGraphTurn *turn = malloc(sizeof(*turn) + (argc + 1) * sizeof(JSValue));
    if (!turn)
        abort();
    *turn = (ModuleGraphTurn){ .ctx = JS_DupContext(ctx), .job = job, .async_context = JS_GetAsyncContext(JS_GetRuntime(ctx)), .argc = argc + 1 };
    for (int i = 0; i < argc; i++)
        turn->argv[i] = js_dup(argv[i]);
    turn->argv[argc] = JS_TRUE;
    Bun__Bindgen__DomContextNative__postTaskAfterYield(Bun__Bindgen__DomContextNative__ofRealm(lk_realm_default(ctx)),
        lk_event_loop_task_create(module_graph_turn_run, module_graph_turn_free, turn));
}

/// The names of `globals` become lexical variables over those of the realm, of which there are none but what a script has
/// declared. Without `globals` a graph shares them.
static JSValue module_graph_scope(JSContext *ctx, JSValueConst globals)
{
    if (!JS_IsObject(globals))
        return JS_UNDEFINED;
    JSValue scope = JS_NewObjectProto(ctx, JS_NULL);
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    if (JS_IsException(scope))
        return scope;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, globals, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
        JS_FreeValue(ctx, scope);
        return JS_EXCEPTION;
    }
    for (uint32_t i = 0; i < count; i++) {
        JSValue value = JS_GetProperty(ctx, globals, names[i].atom);
        if (JS_IsException(value) || JS_DefinePropertyValue(ctx, scope, names[i].atom, value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, scope);
            scope = JS_EXCEPTION;
            break;
        }
    }
    JS_FreePropertyEnum(ctx, names, count);
    return scope;
}

/// Takes nothing over. `maker` is the graph whose script makes this one, or `undefined`.
static JSValue module_graph_create(JSContext *ctx, JSValueConst globals, JSValueConst on_error, JSValueConst maker, JSValueConst prototype)
{
    const ModuleGraphRuntime *state = module_graph_runtime(ctx);
    lk_promise_set_module_graph_hooks(JS_GetRuntime(ctx), &module_graph_hooks);
    lk_module_set_current_realm(ctx, module_graph_current_realm);
    lk_builtins_set_realm_entry(JS_GetRuntime(ctx), module_graph_enter_realm);
    JSValue scope = module_graph_scope(ctx, globals);
    if (JS_IsException(scope))
        return scope;
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, state->id);
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, scope);
        return object;
    }
    ModuleGraph *graph = calloc(1, sizeof(*graph));
    if (!graph)
        abort();
    graph->on_error = js_dup(on_error);
    graph->maker = js_dup(maker);
    graph->frame = JS_UNDEFINED;
    JS_SetOpaque(object, graph);
    graph->ctx = lk_context_share(ctx, scope);
    JS_FreeValue(ctx, scope);
    if (!graph->ctx) {
        JS_FreeValue(ctx, object);
        return JS_ThrowOutOfMemory(ctx);
    }
    module_graph_state_of(graph->ctx)->self = js_dup(object);
    graph->frame = module_graph_frame(ctx, object, JS_UNDEFINED);
    if (JS_IsException(graph->frame)) {
        graph->frame = JS_UNDEFINED;
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    graph->dom_context = Bun__Bindgen__DomContextNative__createForModuleGraph(Bun__Bindgen__DomContextNative__ofRealm(ctx));
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    Bun__Bindgen__DomContextNative__setModuleGraph(ctx, graph->dom_context, lk_own(ctx, js_dup(object)));
    lk_scope_close(runtime, mark);
    const ModuleGraph *made_by = module_graph_native(JS_GetRuntime(ctx), maker);
    if (made_by)
        Bun__Bindgen__DomContextNative__ownGraphContext(ctx, made_by->dom_context, graph->dom_context);
    lk_module_set_graph(graph->ctx, Bun__Bindgen__DomContextNative__identifier(graph->dom_context), module_graph_enter_own, module_graph_take_turn);
    return object;
}

static JSValue module_graph_throw_disposed(JSContext *ctx)
{
    return JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_STATE", "ModuleGraph has been disposed"));
}

static JSValue module_graph_throw_type(JSContext *ctx, JSValueConst value, const char *name, const char *expected)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    Bun__throwInvalidArgType(ctx, lk_own(ctx, js_dup(value)), name, expected);
    lk_scope_close(runtime, mark);
    return JS_EXCEPTION;
}

static ModuleGraph *module_graph_this(JSContext *ctx, JSValueConst this_value, const char *method)
{
    ModuleGraph *graph = module_graph_native(JS_GetRuntime(ctx), this_value);
    if (!graph) {
        char message[96];
        snprintf(message, sizeof(message), "Can only call ModuleGraph.%s on instances of ModuleGraph", method);
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_THIS", message));
    }
    return graph;
}

static void module_graph_dispose(JSContext *ctx, ModuleGraph *graph)
{
    lk_module_dispose_graph(graph->ctx);
    Bun__Bindgen__DomContextNative__stop(ctx, graph->dom_context);
    lk_module_clear(graph->ctx);
}

/// Bare and relative specifiers resolve against the working directory.
static JSValue module_graph_referrer(JSContext *ctx)
{
    char buffer[4096 + sizeof(MODULE_GRAPH_REFERRER)];
    if (!getcwd(buffer, 4096))
        return JS_ThrowInternalError(ctx, "Failed to get the current working directory");
    strcat(buffer, MODULE_GRAPH_REFERRER);
    return JS_NewString(ctx, buffer);
}

static JSValue module_graph_load(JSContext *ctx, JSValueConst this_value, const ModuleGraph *graph, JSValueConst specifier)
{
    const ModuleGraph *current = module_graph_native(JS_GetRuntime(ctx), module_graph_current(ctx, NULL));
    if (current && module_graph_is_stopped(current)) {
        JSValue resolvers[2];
        JSValue promise = JS_NewPromiseCapability(ctx, resolvers);
        if (!JS_IsException(promise)) {
            JS_FreeValue(ctx, resolvers[0]);
            JS_FreeValue(ctx, resolvers[1]);
        }
        return promise;
    }
    if (module_graph_is_stopped(graph))
        return module_graph_throw_disposed(ctx);
    if (!JS_IsString(specifier))
        return module_graph_throw_type(ctx, specifier, "specifier", "string");
    JSValue referrer = module_graph_referrer(ctx);
    if (JS_IsException(referrer))
        return referrer;
    JSValue previous = module_graph_make_current(ctx, this_value);
    JSValue promise = lk_module_import_from(graph->ctx, specifier, referrer);
    if (!JS_IsUninitialized(previous) && !JS_IsException(previous))
        JS_SetAsyncContext(JS_GetRuntime(ctx), previous);
    JS_FreeValue(ctx, referrer);
    return lk_module_follow(ctx, promise);
}

static JSValue module_graph_import(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    const ModuleGraph *graph = module_graph_this(ctx, this_value, "import");
    if (!graph)
        return JS_EXCEPTION;
    JSValue promise = module_graph_load(ctx, this_value, graph, argc > 0 ? argv[0] : JS_UNDEFINED);
    if (!JS_IsException(promise) || JS_IsUncatchableError(JS_GetRuntime(ctx)->current_exception))
        return promise;
    JSValue reason = JS_GetException(ctx);
    JSValue rejected = JS_NewSettledPromise(ctx, true, reason);
    JS_FreeValue(ctx, reason);
    return rejected;
}

static JSValue module_graph_run(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    const ModuleGraph *graph = module_graph_this(ctx, this_value, "run");
    if (!graph)
        return JS_EXCEPTION;
    JSValueConst function = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (!JS_IsFunction(ctx, function))
        return module_graph_throw_type(ctx, function, "fn", "function");
    if (module_graph_is_stopped(graph))
        return module_graph_throw_disposed(ctx);
    JSValue previous = module_graph_enter(ctx, this_value);
    JSValue result = JS_Call(ctx, function, JS_UNDEFINED, argc - 1, argv + 1);
    module_graph_leave(ctx, previous);
    return result;
}

static JSValue module_graph_dispose_host(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    ModuleGraph *graph = module_graph_this(ctx, this_value, "dispose");
    if (!graph)
        return JS_EXCEPTION;
    module_graph_dispose(ctx, graph);
    return JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue module_graph_current_getter(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_dup(module_graph_current(ctx, NULL));
}

/// An object, not an array and not a function, as `validateObject` of Node takes it.
static bool module_graph_is_options(JSContext *ctx, JSValueConst value)
{
    return JS_IsObject(value) && !JS_IsFunction(ctx, value) && !JS_IsArray(value);
}

static JSValue module_graph_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return JS_ThrowTypeError(ctx, "Class constructor ModuleGraph cannot be invoked without 'new'");
    if (Lokma__throwIfModuleGraphIsRemoved(ctx))
        return JS_EXCEPTION;
    JSValueConst options = argc > 0 ? argv[0] : JS_UNDEFINED;
    JSValue globals = JS_UNDEFINED, on_error = JS_UNDEFINED, prototype = JS_UNDEFINED, result = JS_EXCEPTION;
    if (!JS_IsUndefined(options)) {
        if (!module_graph_is_options(ctx, options))
            return module_graph_throw_type(ctx, options, "options", "object");
        globals = JS_GetPropertyStr(ctx, options, "globals");
        if (JS_IsException(globals))
            return globals;
        if (!JS_IsUndefined(globals) && !module_graph_is_options(ctx, globals)) {
            module_graph_throw_type(ctx, globals, "options.globals", "object");
            goto done;
        }
        on_error = JS_GetPropertyStr(ctx, options, "onError");
        if (JS_IsException(on_error))
            goto done;
        if (!JS_IsUndefined(on_error) && !JS_IsFunction(ctx, on_error)) {
            module_graph_throw_type(ctx, on_error, "options.onError", "function");
            goto done;
        }
    }
    prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype))
        goto done;
    if (!JS_IsObject(prototype)) {
        JS_FreeValue(ctx, prototype);
        prototype = js_dup(module_graph_realm(ctx)->prototype);
    }
    JSValue maker = js_dup(module_graph_current(ctx, NULL));
    result = module_graph_create(ctx, globals, on_error, maker, prototype);
    JS_FreeValue(ctx, maker);
done:
    JS_FreeValue(ctx, globals);
    JS_FreeValue(ctx, on_error);
    JS_FreeValue(ctx, prototype);
    return result;
}

static const JSCFunctionListEntry module_graph_prototype_properties[] = {
    JS_CFUNC_DEF2("import", 1, module_graph_import, JS_PROP_C_W_E),
    JS_CFUNC_DEF2("dispose", 0, module_graph_dispose_host, JS_PROP_C_W_E),
    JS_CFUNC_DEF2("run", 1, module_graph_run, JS_PROP_C_W_E),
};

static bool module_graph_define_current(JSContext *ctx, JSValueConst constructor)
{
    JSValue getter = JS_NewCFunction(ctx, module_graph_current_getter, "current", 0);
    if (JS_IsException(getter))
        return false;
    JSAtom name = JS_NewAtom(ctx, "current");
    bool is_defined = JS_DefinePropertyGetSet(ctx, constructor, name, getter, JS_UNDEFINED, JS_PROP_CONFIGURABLE) >= 0;
    JS_FreeAtom(ctx, name);
    return is_defined;
}

static bool module_graph_define_class(JSContext *ctx, ModuleGraphRealm *realm)
{
    JSClassID class_id = module_graph_runtime(ctx)->id;
    JSValue prototype = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_OBJECT], class_id);
    JSValue constructor = JS_NewCFunction2(ctx, (JSCFunction *)module_graph_construct, "ModuleGraph", 1, JS_CFUNC_constructor_or_func, 0);
    bool is_made = !JS_IsException(prototype) && !JS_IsException(constructor)
        && JS_SetPropertyFunctionList(ctx, prototype, module_graph_prototype_properties, countof(module_graph_prototype_properties)) >= 0
        && JS_DefinePropertyValueStr(ctx, prototype, "constructor", js_dup(constructor), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) >= 0
        && JS_DefinePropertyValueStr(ctx, constructor, "prototype", js_dup(prototype), 0) >= 0
        && module_graph_define_current(ctx, constructor);
    JSValue dispose = is_made ? JS_GetPropertyStr(ctx, prototype, "dispose") : JS_EXCEPTION;
    is_made = !JS_IsException(dispose)
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_dispose, js_dup(dispose), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) >= 0
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_toStringTag, JS_NewString(ctx, "ModuleGraph"), JS_PROP_CONFIGURABLE) >= 0;
    JS_FreeValue(ctx, dispose);
    if (!is_made) {
        JS_FreeValue(ctx, prototype);
        JS_FreeValue(ctx, constructor);
        return false;
    }
    realm->prototype = prototype;
    realm->constructor = constructor;
    return true;
}

/// `Bun.ModuleGraph`.
LkValue lk_module_graph_constructor(JSContext *ctx)
{
    ctx = lk_realm_default(ctx);
    module_graph_runtime(ctx);
    ModuleGraphRealm *realm = module_graph_realm(ctx);
    if (JS_IsUndefined(realm->constructor) && !module_graph_define_class(ctx, realm))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(realm->constructor));
}

/// The graph that native code enters, or with `LK_EMPTY` none. Gives the async context to put back, or `LK_EMPTY` if it
/// has not changed.
LkValue Bun__Bindgen__DomContextNative__enterModuleGraph(JSContext *ctx, LkValue graph)
{
    JSValue previous = module_graph_enter(ctx, graph == LK_EMPTY ? JS_UNDEFINED : lk_decode(graph));
    if (JS_IsException(previous))
        return LK_EMPTY;
    return JS_IsUninitialized(previous) ? LK_EMPTY : lk_own(ctx, previous);
}

void Bun__Bindgen__DomContextNative__leaveModuleGraph(JSContext *ctx, LkValue previous)
{
    module_graph_leave(ctx, lk_dup(previous));
}

void Bun__Bindgen__DomContextNative__clearRegistryOfModuleGraph(JSContext *ctx, LkValue graph)
{
    const ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), lk_decode(graph));
    if (native)
        lk_module_dispose_graph(native->ctx);
}

void Bun__Bindgen__DomContextNative__clearRequireCacheOfModuleGraph(JSContext *ctx, LkValue graph)
{
    const ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), lk_decode(graph));
    if (native)
        lk_module_clear(native->ctx);
}

/// `bun:sqlite` and `node:sqlite` each close their own. While one of them is not there, nothing opens its databases.
void Bun__Bindgen__DomContextNative__closeDatabasesOfModuleGraph(uint32_t identifier)
{
    if (Bun__closeSQLiteDatabasesOfGraphContext)
        Bun__closeSQLiteDatabasesOfGraphContext(identifier);
    if (Bun__closeNodeSqliteDatabasesOfGraphContext)
        Bun__closeNodeSqliteDatabasesOfGraphContext(identifier);
}

/// The graph for the test file that is about to run. Gives the identifier of the context that its callbacks run in.
uint32_t Bun__TestFile__enterModuleGraph(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    if (lk_module_graph_constructor(ctx) == LK_EMPTY)
        abort();
    ModuleGraphRealm *realm = module_graph_realm(ctx);
    JSValue graph = module_graph_create(ctx, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, realm->prototype);
    if (JS_IsException(graph))
        abort();
    const ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), graph);
    JS_FreeValue(ctx, realm->test_file);
    realm->test_file = graph;
    lk_module_set_file_realm(ctx, native->ctx);
    lk_node_module_set_cache(ctx);
    uint32_t identifier = Bun__Bindgen__DomContextNative__identifier(native->dom_context);
    lk_scope_close(runtime, mark);
    return identifier;
}

/// Disposes the graph of the finished file. Preloads run again for the next one and register their plugins and mocks,
/// and the runner restores the working directory.
void Bun__TestFile__leaveModuleGraph(JSContext *ctx)
{
    ModuleGraphRealm *realm = module_graph_realm(ctx);
    if (JS_IsUndefined(realm->test_file))
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue graph = realm->test_file;
    realm->test_file = JS_UNDEFINED;
    lk_module_set_file_realm(ctx, NULL);
    lk_node_module_set_cache(ctx);
    ModuleGraph *native = module_graph_native(JS_GetRuntime(ctx), graph);
    module_graph_dispose(ctx, native);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    lk_module_mock_clear(ctx);
    lk_plugins_clear(ctx);
    Bun__Process__clearCachedCwd(ctx);
    JS_FreeValue(ctx, graph);
    lk_scope_close(runtime, mark);
}

/// What built-in modules such as `node:net` and `node:http` ask about the graph of an async context. While nobody has
/// made a graph there are no hooks, and these are the answers of a realm without graphs.
LkValue jsFunctionModuleGraphOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    if (!graphs)
        return LK_UNDEFINED;
    LkValue graph = graphs->of_context(ctx, frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED, NULL);
    return graph == LK_EMPTY ? LK_UNDEFINED : graph;
}

LkValue jsFunctionModuleGraphFrameOfFrame(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    LkValue entered_with = LK_UNDEFINED;
    if (graphs)
        graphs->of_context(ctx, frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED, &entered_with);
    return entered_with;
}

LkValue jsFunctionIsFrameOfStoppedModuleGraph(JSContext *ctx, LkCallFrame *frame)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    return lk_bool(graphs && graphs->is_stopped(ctx, frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED));
}
