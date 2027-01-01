#include "../webassembly_memory.h"
#include "../builtins.h"
#include "promise.h"
#include "../realm.h"

/// What the engine's `WebAssembly` lacks of Bun's: `compileStreaming` and `instantiateStreaming`, `%AbstractModuleSource%`
/// above `WebAssembly.Module`, the module of a `.wasm` file for `import source`, and a module that a structured clone
/// hands to another realm or thread. The check of the `Response` is that of Bun (src/runtime/webcore/wasm_streaming.rs),
/// and a stream is read by its built-in `consumeStream`.

enum { WEB_ASSEMBLY_COMPILE, WEB_ASSEMBLY_INSTANTIATE };

/// What the functions of one call of `compileStreaming` or `instantiateStreaming` have. CHUNKS is the list of the pieces of
/// a stream.
enum {
    WEB_ASSEMBLY_RESOLVE,
    WEB_ASSEMBLY_REJECT,
    WEB_ASSEMBLY_IMPORTS,
    WEB_ASSEMBLY_OPTIONS,
    WEB_ASSEMBLY_ORIGINAL,
    WEB_ASSEMBLY_CHUNKS,
    WEB_ASSEMBLY_STATE_COUNT,
};

/// `bun_core::ffi::FfiSlice<u8>`.
typedef struct WebAssemblySlice {
    const uint8_t *data;
    size_t length;
} WebAssemblySlice;

/// What Bun's Rust gives the bytes of a body to, if it has them all at once.
typedef struct WebAssemblyBytes {
    JSContext *ctx;
    JSValue buffer;
} WebAssemblyBytes;

LkValue Zig__GlobalObject__getBodyStreamOrBytesForWasmStreaming(JSContext *ctx, LkValue response, WebAssemblyBytes *bytes);
const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
const void *Bun__Bindgen__DomContextNative__current(JSContext *ctx);
void Bun__Bindgen__DomContextNative__postTask(const void *context, void *task);
void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *task);
LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *ctx, void *data), void (*destroy)(void *data), void *data);

void JSC__Wasm__StreamingCompiler__addBytes(WebAssemblyBytes *bytes, WebAssemblySlice slice)
{
    bytes->buffer = JS_NewArrayBufferCopy(bytes->ctx, slice.data, slice.length);
}

/// The `WebAssembly` object of a realm, which the row of its global and the host share.
typedef struct WebAssemblyRealm {
    JSValue object;
} WebAssemblyRealm;

static void web_assembly_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    JS_MarkValue(rt, ((WebAssemblyRealm *)opaque)->object, mark);
}

static void web_assembly_realm_release(JSRuntime *rt, void *opaque)
{
    WebAssemblyRealm *realm = opaque;
    JSValue object = realm->object;
    realm->object = JS_UNDEFINED;
    JS_FreeValueRT(rt, object);
}

static const LkStateOps web_assembly_realm_ops = {
    .size = sizeof(WebAssemblyRealm),
    .mark = web_assembly_realm_mark,
    .release = web_assembly_realm_release,
};

/// Makes the `WebAssembly` of the realm of `ctx` before the engine is asked for an object of it. The engine knows only a
/// lazy property of its own, which Lokma's global is not, and would make a second `WebAssembly` beside the one that the
/// script reads.
static int web_assembly_load(JSContext *ctx)
{
    return ctx->has_wasm || lk_web_assembly_create(ctx) != LK_EMPTY ? 0 : -1;
}

static JSValue web_assembly_receive(JSContext *ctx, JSWasmModule *module)
{
    return web_assembly_load(ctx) ? JS_EXCEPTION : JS_NewWasmModule(ctx, module);
}

/// The module of a `WebAssembly.Module` leaves its realm with these. They are set when a realm makes its `WebAssembly`,
/// and whoever has no module to share never calls them: that keeps the engine's code out of a program without one. The
/// pointer is atomic, because threads set and read it at once, and volatile, so that the compiler does not turn a call
/// through it into one of the only table there is.
typedef struct WebAssemblySharing {
    JSWasmModule *(*share)(JSContext *ctx, JSValueConst module);
    JSValue (*receive)(JSContext *ctx, JSWasmModule *module);
    void (*release)(JSWasmModule *module);
} WebAssemblySharing;

static const WebAssemblySharing web_assembly_sharing = { JS_ShareWasmModule, web_assembly_receive, JS_FreeWasmModule };
static _Atomic(const WebAssemblySharing *) volatile web_assembly_shares;

bool Lokma__isWasmModule(LkValue value)
{
    return lk_is_heap(value) && (value & LK_KIND_MASK) == LK_KIND_OBJECT && js_class_of(JS_VALUE_GET_OBJ(lk_decode(value))) == JS_CLASS_WASM_MODULE;
}

/// NULL if `value` is no module or there is no memory.
JSWasmModule *Lokma__shareWasmModule(LkValue value)
{
    const WebAssemblySharing *sharing = web_assembly_shares;
    if (!sharing || !Lokma__isWasmModule(value))
        return NULL;
    JSContext *ctx = list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
    JSWasmModule *module = sharing->share(ctx, lk_decode(value));
    if (!module)
        JS_FreeValue(ctx, JS_GetException(ctx));
    return module;
}

LkValue Lokma__receiveWasmModule(JSContext *ctx, JSWasmModule *module)
{
    const WebAssemblySharing *sharing = web_assembly_shares;
    ctx = lk_context_host(ctx);
    JSValue object = sharing->receive(ctx, module);
    return JS_IsException(object) ? LK_EMPTY : lk_own(ctx, object);
}

void Lokma__releaseWasmModule(JSWasmModule *module)
{
    const WebAssemblySharing *sharing = web_assembly_shares;
    sharing->release(module);
}

/// Rejects with the pending exception. What no script may catch stays pending.
static JSValue web_assembly_reject(JSContext *ctx, JSValueConst reject)
{
    if (JS_IsUncatchableError(ctx->rt->current_exception))
        return JS_EXCEPTION;
    JSValue reason = JS_GetException(ctx);
    JSValue answer = JS_Call(ctx, reject, JS_UNDEFINED, 1, vc(&reason));
    JS_FreeValue(ctx, reason);
    return answer;
}

/// Settles the promise with what `compile` or `instantiate` makes of the bytes of `buffer`, which it takes.
static JSValue web_assembly_finish(JSContext *ctx, JSValueConst *state, int magic, JSValue buffer)
{
    if (JS_IsException(buffer))
        return web_assembly_reject(ctx, state[WEB_ASSEMBLY_REJECT]);
    bool instantiates = magic == WEB_ASSEMBLY_INSTANTIATE;
    JSValueConst arguments[] = { buffer, state[instantiates ? WEB_ASSEMBLY_IMPORTS : WEB_ASSEMBLY_OPTIONS], state[WEB_ASSEMBLY_OPTIONS] };
    JSValue made = JS_Call(ctx, state[WEB_ASSEMBLY_ORIGINAL], JS_UNDEFINED, instantiates ? 3 : 2, arguments);
    JS_FreeValue(ctx, buffer);
    if (JS_IsException(made))
        return web_assembly_reject(ctx, state[WEB_ASSEMBLY_REJECT]);
    JSValue answer = JS_Call(ctx, state[WEB_ASSEMBLY_RESOLVE], JS_UNDEFINED, 1, vc(&made));
    JS_FreeValue(ctx, made);
    return answer;
}

/// The bytes under a buffer or a view. False with an exception of the text of the stock `bun`.
static bool web_assembly_chunk(JSContext *ctx, JSValueConst chunk, const uint8_t **bytes, size_t *length)
{
    JSObject *object = JS_VALUE_GET_TAG(chunk) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(chunk) : NULL;
    *bytes = NULL;
    *length = 0;
    if (object && (js_class_of(object) == JS_CLASS_ARRAY_BUFFER || js_class_of(object) == JS_CLASS_SHARED_ARRAY_BUFFER)) {
        *bytes = js_fields(object, array_buffer)->data;
        *length = js_fields(object, array_buffer)->byte_length;
    } else if (object && is_typed_array(js_class_of(object))) {
        if (!typed_array_is_oob(object)) {
            *bytes = js_fields(js_fields(object, typed_array)->buffer, array_buffer)->data + js_fields(object, typed_array)->offset;
            *length = (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
        }
    } else if (object && js_class_of(object) == JS_CLASS_DATAVIEW) {
        const JSTypedArray *view = js_fields(object, typed_array);
        const JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
        if (!dataview_is_oob(object)) {
            *bytes = buffer->data + view->offset;
            *length = view->track_rab ? (size_t)buffer->byte_length - view->offset : view->length;
        }
    } else {
        JS_ThrowTypeError(ctx, "chunk must be an ArrayBufferView or an ArrayBuffer");
        return false;
    }
    return true;
}

/// `addBytes`, `fail` and `finalize` of what `consumeStream` is called on.
static JSValue web_assembly_add_bytes(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *state)
{
    const uint8_t *bytes;
    size_t length;
    if (!web_assembly_chunk(ctx, argv[0], &bytes, &length))
        return JS_EXCEPTION;
    JSValue copy = JS_NewArrayBufferCopy(ctx, bytes, length);
    uint32_t count = 0;
    JSValue size = JS_GetPropertyStr(ctx, state[WEB_ASSEMBLY_CHUNKS], "length");
    if (JS_IsException(copy) || JS_IsException(size) || JS_ToUint32(ctx, &count, size)
        || JS_DefinePropertyValueUint32(ctx, state[WEB_ASSEMBLY_CHUNKS], count, js_dup(copy), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, copy);
        JS_FreeValue(ctx, size);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, copy);
    JS_FreeValue(ctx, size);
    return JS_UNDEFINED;
}

static JSValue web_assembly_fail(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *state)
{
    return JS_Call(ctx, state[WEB_ASSEMBLY_REJECT], JS_UNDEFINED, 1, argv);
}

/// `finalize` of a stream is called from `consumeStream`, and a job has no script under it, so that a `CompileError` does
/// not name a place in that function. Its arguments are the state, with the bytes in the place of the chunks.
static JSValue web_assembly_finish_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    int magic = JS_VALUE_GET_INT(argv[WEB_ASSEMBLY_STATE_COUNT]);
    return web_assembly_finish(ctx, argv, magic, js_dup(argv[WEB_ASSEMBLY_CHUNKS]));
}

static JSValue web_assembly_finalize(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *state)
{
    JSObject *chunks = JS_VALUE_GET_OBJ(state[WEB_ASSEMBLY_CHUNKS]);
    uint32_t count = js_elements_length(chunks);
    size_t total = 0;
    for (uint32_t i = 0; i < count; i++)
        total += js_fields(JS_VALUE_GET_OBJ(js_elements_as_values(chunks)[i]), array_buffer)->byte_length;
    JSValue buffer = JS_NewArrayBufferCopy(ctx, NULL, total);
    if (JS_IsException(buffer))
        return web_assembly_reject(ctx, state[WEB_ASSEMBLY_REJECT]);
    uint8_t *joined = js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer)->data;
    size_t at = 0;
    for (uint32_t i = 0; i < count; i++) {
        const JSArrayBuffer *chunk = js_fields(JS_VALUE_GET_OBJ(js_elements_as_values(chunks)[i]), array_buffer);
        if (chunk->byte_length)
            memcpy(joined + at, chunk->data, chunk->byte_length);
        at += chunk->byte_length;
    }
    JSValueConst arguments[WEB_ASSEMBLY_STATE_COUNT + 1] = {
        state[WEB_ASSEMBLY_RESOLVE], state[WEB_ASSEMBLY_REJECT], state[WEB_ASSEMBLY_IMPORTS], state[WEB_ASSEMBLY_OPTIONS], state[WEB_ASSEMBLY_ORIGINAL], buffer,
        js_int32(magic),
    };
    int status = JS_EnqueueJob(ctx, web_assembly_finish_job, countof(arguments), arguments);
    JS_FreeValue(ctx, buffer);
    return status < 0 ? web_assembly_reject(ctx, state[WEB_ASSEMBLY_REJECT]) : JS_UNDEFINED;
}

/// Reads a body that has not arrived as a whole.
static bool web_assembly_consume(JSContext *ctx, JSValueConst *state, int magic, JSValueConst stream)
{
    static const struct { const char *name; JSCFunctionData *function; int length; } methods[] = {
        { "addBytes", web_assembly_add_bytes, 1 },
        { "fail", web_assembly_fail, 1 },
        { "finalize", web_assembly_finalize, 0 },
    };
    LkValue consume = lk_builtin_function(ctx, "consumeStream");
    JSValue consumer = consume == LK_EMPTY ? JS_EXCEPTION : JS_NewObject(ctx);
    for (size_t i = 0; !JS_IsException(consumer) && i < countof(methods); i++) {
        JSValue function = JS_NewCFunctionData(ctx, methods[i].function, methods[i].length, magic, WEB_ASSEMBLY_STATE_COUNT, state);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, consumer, methods[i].name, function, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, consumer);
            consumer = JS_EXCEPTION;
        }
    }
    if (JS_IsException(consumer))
        return false;
    JSValue reading = JS_Call(ctx, lk_decode(consume), consumer, 1, &stream);
    JS_FreeValue(ctx, consumer);
    JS_FreeValue(ctx, reading);
    return !JS_IsException(reading);
}

/// The source has arrived. `state` is without the chunks, which only a stream has.
static JSValue web_assembly_source(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    WebAssemblyBytes bytes = { ctx, JS_UNDEFINED };
    LkValue result = Zig__GlobalObject__getBodyStreamOrBytesForWasmStreaming(ctx, lk_peek(argv[0]), &bytes);
    if (result == LK_EMPTY) {
        JS_FreeValue(ctx, bytes.buffer);
        return web_assembly_reject(ctx, data[WEB_ASSEMBLY_REJECT]);
    }
    if (result == LK_NULL)
        return web_assembly_finish(ctx, data, magic, bytes.buffer);
    JSValue chunks = JS_NewArray(ctx);
    if (JS_IsException(chunks))
        return web_assembly_reject(ctx, data[WEB_ASSEMBLY_REJECT]);
    JSValueConst state[WEB_ASSEMBLY_STATE_COUNT] = {
        data[WEB_ASSEMBLY_RESOLVE], data[WEB_ASSEMBLY_REJECT], data[WEB_ASSEMBLY_IMPORTS], data[WEB_ASSEMBLY_OPTIONS], data[WEB_ASSEMBLY_ORIGINAL], chunks,
    };
    bool is_reading = web_assembly_consume(ctx, state, magic, lk_decode(result));
    JS_FreeValue(ctx, chunks);
    return is_reading ? JS_UNDEFINED : web_assembly_reject(ctx, data[WEB_ASSEMBLY_REJECT]);
}

/// `compileStreaming` and `instantiateStreaming`. Its data is `compile` or `instantiate` of the realm.
static JSValue web_assembly_streaming(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    int options_at = magic == WEB_ASSEMBLY_INSTANTIATE ? 2 : 1;
    JSValueConst imports = magic == WEB_ASSEMBLY_INSTANTIATE && argc > 1 ? argv[1] : JS_UNDEFINED;
    JSValueConst options = argc > options_at ? argv[options_at] : JS_UNDEFINED;
    JSValue functions[2];
    JSValue promise = JS_NewPromiseCapability(ctx, functions);
    if (JS_IsException(promise))
        return promise;
    if (magic == WEB_ASSEMBLY_INSTANTIATE && !JS_IsUndefined(imports) && !JS_IsObject(imports)) {
        js_throw_evaluating(ctx, "second argument to WebAssembly.instantiateStreaming must be undefined or an Object");
        JS_FreeValue(ctx, web_assembly_reject(ctx, functions[1]));
    } else {
        JSValueConst state[] = { functions[0], functions[1], imports, options, data[0] };
        JSValue given = argc ? argv[0] : JS_UNDEFINED;
        JSValue source = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&given), 0);
        JSValue handlers[2] = { JS_NewCFunctionData(ctx, web_assembly_source, 1, magic, countof(state), state), js_dup(functions[1]) };
        JSValue nobody[2] = { JS_UNDEFINED, JS_UNDEFINED };
        if (JS_IsException(source) || JS_IsException(handlers[0]) || perform_promise_then(ctx, source, vc(handlers), vc(nobody)) < 0)
            JS_FreeValue(ctx, web_assembly_reject(ctx, functions[1]));
        JS_FreeValue(ctx, source);
        JS_FreeValue(ctx, handlers[0]);
        JS_FreeValue(ctx, handlers[1]);
    }
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    return promise;
}

static JSValue web_assembly_abstract_source(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_ThrowTypeError(ctx, "AbstractModuleSource cannot be constructed directly");
}

static JSValue web_assembly_abstract_tag(JSContext *ctx, JSValueConst this_value)
{
    return Lokma__isWasmModule(lk_peek(this_value)) ? JS_NewString(ctx, "WebAssembly.Module") : JS_UNDEFINED;
}

/// Puts `%AbstractModuleSource%` above `WebAssembly.Module` and its prototype, as `import source` has it.
static bool web_assembly_add_abstract_source(JSContext *ctx, JSValueConst namespace)
{
    static const JSCFunctionListEntry tag[] = { JS_CGETSET_DEF("[Symbol.toStringTag]", web_assembly_abstract_tag, NULL) };
    JSValue module = JS_GetPropertyStr(ctx, namespace, "Module");
    JSValue prototype = JS_IsException(module) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, module, "prototype");
    JSValue source = JS_NewCFunction2(ctx, web_assembly_abstract_source, "AbstractModuleSource", 0, JS_CFUNC_constructor_or_func, 0);
    JSValue above = JS_NewObject(ctx);
    bool is_done = !JS_IsException(prototype) && !JS_IsException(source) && !JS_IsException(above)
        && JS_SetPropertyFunctionList(ctx, above, tag, countof(tag)) >= 0
        && JS_DefinePropertyValueStr(ctx, above, "constructor", js_dup(source), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0
        && JS_DefinePropertyValueStr(ctx, source, "prototype", js_dup(above), 0) >= 0
        && JS_SetPrototype(ctx, module, source) >= 0
        && JS_SetPrototype(ctx, prototype, above) >= 0;
    JS_FreeValue(ctx, module);
    JS_FreeValue(ctx, prototype);
    JS_FreeValue(ctx, source);
    JS_FreeValue(ctx, above);
    return is_done;
}

/// A job of `compile` or `instantiate` on its way through the event loop.
typedef struct WebAssemblyTask {
    JSContext *ctx;
    JSJobFunc *job;
    JSValue async_context;
    int argc;
    JSValue argv[];
} WebAssemblyTask;

/// How many of these may be settled before the immediates of one turn of the event loop.
enum { WEB_ASSEMBLY_BEFORE_IMMEDIATES = 64 };

/// What this turn of the event loop has seen of them.
typedef struct WebAssemblyTurn {
    unsigned settled;
    unsigned waiting;
    bool has_run;
    bool is_marked;
} WebAssemblyTurn;

static _Thread_local WebAssemblyTurn web_assembly_turn;

static void web_assembly_start_turn(void *data)
{
    web_assembly_turn.settled = 0;
    web_assembly_turn.has_run = false;
    web_assembly_turn.is_marked = false;
}

static void web_assembly_came_around(JSContext *ctx, void *data)
{
    web_assembly_start_turn(data);
}

static void web_assembly_task_free(void *data)
{
    WebAssemblyTask *task = data;
    web_assembly_turn.waiting--;
    if (lk_thread_runtime) {
        for (int i = 0; i < task->argc; i++)
            JS_FreeValue(task->ctx, task->argv[i]);
        JS_FreeValue(task->ctx, task->async_context);
        JS_FreeContext(task->ctx);
    }
    free(task);
}

/// Whether nothing of these may run any more: the realm is retired, or the `Bun.ModuleGraph` of the frame is disposed.
static bool web_assembly_is_over(JSContext *ctx, JSValueConst async_context)
{
    const LkModuleGraphHooks *graphs = lk_promise_module_graph_hooks(JS_GetRuntime(ctx));
    return lk_realm_is_retired(ctx) || (graphs && graphs->is_stopped(ctx, lk_peek(async_context)));
}

static void web_assembly_task_run(JSContext *ctx, void *data)
{
    WebAssemblyTask *task = data;
    JSRuntime *rt = JS_GetRuntime(task->ctx);
    if (web_assembly_is_over(task->ctx, task->async_context))
        return;
    web_assembly_turn.has_run = true;
    JSValue previous = JS_GetAsyncContext(rt);
    JS_SetAsyncContext(rt, js_dup(task->async_context));
    JSValue answer = task->job(task->ctx, task->argc, vc(task->argv));
    if (JS_IsException(answer) && !JS_IsUncatchableError(rt->current_exception))
        JS_FreeValue(task->ctx, JS_GetException(task->ctx));
    JS_FreeValue(task->ctx, answer);
    JS_SetAsyncContext(rt, previous);
}

/// The stock `bun` settles these promises from its event loop, after the microtasks and before an immediate that was
/// queued first: the first of a turn is a task. Once one has run and none waits, the next ones are left to the engine,
/// which settles them before the immediates anyway and without the price of a task. A task that a task posts runs in the
/// same drain, so a loop that awaits `instantiate` would keep the timers and immediates waiting for good: past the count the
/// tasks wait for them, until a task that was posted the same way says that they have had their turn. A task goes to the
/// context of the running `Bun.ModuleGraph`, if it is one's. What a disposed graph asks for is taken and never run.
bool lk_web_assembly_run_later(JSContext *ctx, JSJobFunc *job, int argc, JSValueConst *argv)
{
    JSValue async_context = JS_GetAsyncContext(JS_GetRuntime(ctx));
    if (web_assembly_is_over(ctx, async_context)) {
        JS_FreeValue(ctx, async_context);
        return true;
    }
    WebAssemblyTurn *turn = &web_assembly_turn;
    bool is_early = turn->settled < WEB_ASSEMBLY_BEFORE_IMMEDIATES;
    turn->settled += is_early;
    if (is_early && turn->has_run && !turn->waiting) {
        JS_FreeValue(ctx, async_context);
        return false;
    }
    WebAssemblyTask *task = malloc(sizeof(*task) + argc * sizeof(JSValue));
    if (!task) {
        JS_FreeValue(ctx, async_context);
        return false;
    }
    *task = (WebAssemblyTask){ .ctx = JS_DupContext(ctx), .job = job, .async_context = async_context, .argc = argc };
    for (int i = 0; i < argc; i++)
        task->argv[i] = js_dup(argv[i]);
    if (!turn->is_marked) {
        turn->is_marked = true;
        Bun__Bindgen__DomContextNative__postTaskAfterYield(Bun__Bindgen__DomContextNative__ofRealm(lk_realm_default(ctx)),
            lk_event_loop_task_create(web_assembly_came_around, web_assembly_start_turn, NULL));
    }
    turn->waiting++;
    const void *context = Bun__Bindgen__DomContextNative__current(lk_realm_default(ctx));
    LkEventLoopTask *queued = lk_event_loop_task_create(web_assembly_task_run, web_assembly_task_free, task);
    if (is_early)
        Bun__Bindgen__DomContextNative__postTask(context, queued);
    else
        Bun__Bindgen__DomContextNative__postTaskAfterYield(context, queued);
    return true;
}

static bool web_assembly_add_streaming(JSContext *ctx, JSValueConst namespace, const char *name, const char *original_name, int magic)
{
    JSValue original = JS_GetPropertyStr(ctx, namespace, original_name);
    JSValue function = JS_IsException(original) ? JS_EXCEPTION : JS_NewCFunctionData(ctx, web_assembly_streaming, 1, magic, 1, vc(&original));
    JS_FreeValue(ctx, original);
    if (JS_IsException(function))
        return false;
    if (JS_DefinePropertyValueStr(ctx, function, "name", JS_NewString(ctx, name), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, function);
        return false;
    }
    return JS_DefinePropertyValueStr(ctx, namespace, name, function, JS_PROP_C_W_E) >= 0;
}

LkValue lk_web_assembly_create(JSContext *ctx)
{
    ctx = lk_context_host(ctx);
    WebAssemblyRealm *realm = lk_state(ctx, LK_UNIT_WEBASSEMBLY, &web_assembly_realm_ops);
    if (JS_IsObject(realm->object))
        return lk_own(ctx, js_dup(realm->object));
    web_assembly_shares = &web_assembly_sharing;
#ifdef LOKMA_WASM_HOSTED
    ctx->rt->load_wasm = web_assembly_load;
#endif
    JSValue namespace = wasm_make_namespace(ctx);
    if (!JS_IsException(namespace)
        && (!web_assembly_add_streaming(ctx, namespace, "compileStreaming", "compile", WEB_ASSEMBLY_COMPILE)
            || !web_assembly_add_streaming(ctx, namespace, "instantiateStreaming", "instantiate", WEB_ASSEMBLY_INSTANTIATE)
            || !web_assembly_add_abstract_source(ctx, namespace))) {
        JS_FreeValue(ctx, namespace);
        namespace = JS_EXCEPTION;
    }
    if (JS_IsException(namespace))
        return LK_EMPTY;
    realm->object = js_dup(namespace);
    return lk_own(ctx, namespace);
}

/// The names that an ES module loader keeps for itself (WebAssembly's ES module integration): `wasm-js:` everywhere, and
/// `wasm:` for what is imported or exported, not for the module that it comes from. The constants of the string builtins
/// are no imports of a module that was compiled with them. The constructor takes all of them.
static bool web_assembly_is_reserved(const char *name, bool is_of_module)
{
    return !strncmp(name, "wasm-js:", 8) || (!is_of_module && !strncmp(name, "wasm:", 5));
}

static bool web_assembly_refuses_names(JSContext *ctx, JSValueConst module, int magic)
{
    JSValue list = js_wasm_module_list(ctx, JS_UNDEFINED, 1, &module, magic);
    if (JS_IsException(list))
        return true;
    uint32_t count = js_elements_length(JS_VALUE_GET_OBJ(list));
    bool is_refused = false;
    for (uint32_t i = 0; !is_refused && i < count; i++) {
        JSValueConst item = js_elements_as_values(JS_VALUE_GET_OBJ(list))[i];
        JSValue names[2] = {
            magic == WASM_ASKS_IMPORTS ? JS_GetPropertyStr(ctx, item, "module") : JS_UNDEFINED,
            JS_GetPropertyStr(ctx, item, "name"),
        };
        const char *of_module = magic == WASM_ASKS_IMPORTS ? JS_ToCString(ctx, names[0]) : NULL;
        const char *name = JS_ToCString(ctx, names[1]);
        if (of_module && web_assembly_is_reserved(of_module, true)) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, false, "Import module '%s' is reserved", of_module);
            is_refused = true;
        } else if (name && web_assembly_is_reserved(name, false)) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, false, magic == WASM_ASKS_IMPORTS ? "Import name '%s' is reserved" : "Export name '%s' is reserved", name);
            is_refused = true;
        }
        JS_FreeCString(ctx, of_module);
        JS_FreeCString(ctx, name);
        JS_FreeValue(ctx, names[0]);
        JS_FreeValue(ctx, names[1]);
    }
    JS_FreeValue(ctx, list);
    return is_refused;
}

/// The `WebAssembly.Module` that the module loader makes of the bytes of the file at `path`, for `import source`
/// (`Bun__createWebAssemblyModuleFromBytes` of BunModuleSource.cpp), with the string builtins that it compiles with. A
/// `CompileError` names the file.
LkValue Bun__createWebAssemblyModuleFromBytes(JSContext *ctx, const uint8_t *bytes, size_t length, const BunString *path)
{
    ctx = lk_context_host(ctx);
    if (web_assembly_load(ctx))
        return LK_EMPTY;
    JSValue module = JS_CompileWasmModule2(ctx, bytes, length, "wasm:js/string-constants");
    if (JS_IsException(module)) {
        JSValue error = JS_GetException(ctx);
        JSValue message = JS_IsError(error) ? JS_GetPropertyStr(ctx, error, "message") : JS_EXCEPTION;
        JSValue file = lk_from_bun(ctx, path);
        const char *text = JS_IsException(message) ? NULL : JS_ToCString(ctx, message);
        const char *name = JS_IsException(file) ? NULL : JS_ToCString(ctx, file);
        if (text && name) {
            size_t size = strlen(text) + strlen(name) + 3;
            char *joined = js_malloc(ctx, size);
            if (joined) {
                snprintf(joined, size, "%s: %s", name, text);
                JS_DefinePropertyValue(ctx, error, JS_ATOM_message, JS_NewString(ctx, joined), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
                js_free(ctx, joined);
            }
        }
        JS_FreeCString(ctx, text);
        JS_FreeCString(ctx, name);
        JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, file);
        JS_Throw(ctx, error);
        return LK_EMPTY;
    }
    if (web_assembly_refuses_names(ctx, module, WASM_ASKS_IMPORTS) || web_assembly_refuses_names(ctx, module, WASM_ASKS_EXPORTS)) {
        JS_FreeValue(ctx, module);
        return LK_EMPTY;
    }
    return lk_own(ctx, module);
}

bool JSC__JSArrayBuffer__isWasmMemory(LkValue value)
{
    return lk_wasm_memory_buffer(value) != NULL;
}

bool JSC__JSValue__isNonSharedWasmMemory(LkValue value)
{
    return lk_wasm_memory_buffer(value) != NULL;
}

/// The `WebAssembly.Memory` under a buffer or a view, and where the view starts in it, which stays right when `grow()`
/// detaches the view.
LkValue JSC__JSValue__findWasmMemory(LkValue value, size_t *out_offset)
{
    JSObject *buffer = lk_wasm_memory_buffer(value);
    if (!buffer)
        return LK_EMPTY;
    JSContext *ctx = list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
    JSValue memory = JS_GetWasmMemory(ctx, JS_MKPTR(JS_TAG_OBJECT, buffer));
    if (!JS_IsObject(memory)) {
        JS_FreeValue(ctx, memory);
        return LK_EMPTY;
    }
    JSObject *view = JS_VALUE_GET_OBJ(lk_decode(value));
    *out_offset = view == buffer ? 0 : js_fields(view, typed_array)->offset;
    return lk_own(ctx, memory);
}
