/// `glue/webassembly.c`: what Lokma adds to the engine's `WebAssembly`. Bun's check of a `Response` and its built-in that
/// reads a stream stand in.
#include "harness.h"
#include "../glue/webassembly.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl) {}

/// A source is a buffer (all at once), an object with a `chunks` list (a stream) or a string (refused).
LkValue Zig__GlobalObject__getBodyStreamOrBytesForWasmStreaming(JSContext *context, LkValue response, WebAssemblyBytes *bytes)
{
    JSValue value = lk_decode(response);
    if (JS_IsString(value)) {
        JS_ThrowTypeError(context, "not a Response");
        return LK_EMPTY;
    }
    JSValue chunks = JS_GetPropertyStr(context, value, "chunks");
    if (!JS_IsUndefined(chunks))
        return lk_own(context, chunks);
    const uint8_t *data;
    size_t length;
    if (!web_assembly_chunk(context, value, &data, &length))
        return LK_EMPTY;
    JSC__Wasm__StreamingCompiler__addBytes(bytes, (WebAssemblySlice){ data, length });
    return LK_NULL;
}

/// The event loop: a task runs in `turn`, when no job is left.
static LkEventLoopTask *posted[16], *after_yield[16];
static int posted_count, after_yield_count;

JSContext *lk_realm_default(JSContext *context)
{
    return context;
}

bool lk_realm_is_retired(JSContext *context)
{
    return false;
}

const void *Bun__Bindgen__DomContextNative__current(JSContext *context)
{
    return context;
}

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *context, void *data), void (*destroy)(void *data), void *data)
{
    LkEventLoopTask *task = malloc(sizeof(*task));
    *task = (LkEventLoopTask){ .run = run, .destroy = destroy, .data = data };
    return task;
}

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *context)
{
    return context;
}

void Bun__Bindgen__DomContextNative__postTask(const void *context, void *task)
{
    posted[posted_count++] = task;
}

void Bun__Bindgen__DomContextNative__postTaskAfterYield(const void *context, void *task)
{
    after_yield[after_yield_count++] = task;
}

const LkModuleGraphHooks *lk_promise_module_graph_hooks(JSRuntime *rt)
{
    return NULL;
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    static const char consume[] = "(function (chunks) { try { for (const chunk of chunks) this.addBytes(chunk) } catch (error) { this.fail(error); return } this.finalize() })";
    return strcmp(name, "consumeStream") ? LK_EMPTY : lk_own(context, JS_Eval(context, consume, sizeof(consume) - 1, "consume.js", JS_EVAL_TYPE_GLOBAL));
}

static void run_posted(LkEventLoopTask **tasks, int *count)
{
    for (int i = 0; i < *count; i++) {
        LkEventLoopTask *task = tasks[i];
        task->run(ctx, task->data);
        task->destroy(task->data);
        free(task);
        jobs();
    }
    *count = 0;
}

static void turn(void)
{
    jobs();
    run_posted(posted, &posted_count);
    run_posted(after_yield, &after_yield_count);
}

static void install(void)
{
    js("delete globalThis.WebAssembly");
    LkValue namespace = lk_web_assembly_create(ctx);
    CHECK(namespace != LK_EMPTY);
    give("WebAssembly", namespace);
    js("globalThis.bytes = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0]);"
       "globalThis.settled = (promise) => { globalThis.ns = globalThis.error = undefined; promise.then(value => { ns = value }, reason => { error = reason }) }");
}

static bool settles(const char *promise, const char *expression)
{
    char source[512];
    snprintf(source, sizeof(source), "settled(%s)", promise);
    js(source);
    turn();
    return holds(expression);
}

static void the_object(void)
{
    install();
    CHECK(holds("Object.keys(WebAssembly).join() === 'compile,instantiate,validate,compileStreaming,instantiateStreaming'"));
    CHECK(holds("WebAssembly.compileStreaming.name === 'compileStreaming' && WebAssembly.compileStreaming.length === 1"));
    CHECK(holds("WebAssembly.instantiateStreaming.name === 'instantiateStreaming' && WebAssembly.instantiateStreaming.length === 1"));
    CHECK(holds("Object.getPrototypeOf(WebAssembly.Module).name === 'AbstractModuleSource'"));
    CHECK(holds("Object.getPrototypeOf(WebAssembly.Module.prototype) === Object.getPrototypeOf(WebAssembly.Module).prototype"));
    CHECK(holds("Object.getOwnPropertyDescriptor(Object.getPrototypeOf(WebAssembly.Module).prototype, Symbol.toStringTag).get.call(new WebAssembly.Module(bytes)) === 'WebAssembly.Module'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(Object.getPrototypeOf(WebAssembly.Module).prototype, Symbol.toStringTag).get.call({}) === undefined"));
    js("globalThis.Source = Object.getPrototypeOf(WebAssembly.Module)");
    CHECK(js("Source()") == LK_EMPTY && threw("TypeError"));
    CHECK(js("new Source()") == LK_EMPTY && threw("TypeError"));
    CHECK(holds("!('AbstractModuleSource' in globalThis)"));
}

static void settles_from_the_event_loop(void)
{
    install();
    js("globalThis.order = []; const note = what => () => order.push(what);"
       "WebAssembly.compile(bytes).then(note('compiled')); WebAssembly.instantiate(bytes).then(note('instantiated'));"
       "WebAssembly.compile(new Uint8Array(9)).catch(note('bad bytes')); WebAssembly.compile(5).catch(note('no buffer'));"
       "WebAssembly.instantiate(new WebAssembly.Module(bytes), 5).catch(note('no object'));"
       "(async () => { for (let i = 0; i < 100; i++) await null; order.push('microtasks') })()");
    jobs();
    CHECK(holds("order.join() === 'no buffer,no object,microtasks'"));
    turn();
    CHECK(holds("order.slice(3).sort().join() === 'bad bytes,compiled,instantiated'"));
}

static void streaming(void)
{
    install();
    CHECK(settles("WebAssembly.compileStreaming(bytes)", "ns instanceof WebAssembly.Module"));
    CHECK(settles("WebAssembly.compileStreaming(Promise.resolve(bytes))", "ns instanceof WebAssembly.Module"));
    CHECK(settles("WebAssembly.instantiateStreaming(bytes)", "ns.module instanceof WebAssembly.Module && ns.instance instanceof WebAssembly.Instance"));
    CHECK(settles("WebAssembly.compileStreaming({ chunks: [bytes.slice(0, 3), bytes.buffer.slice(3, 5), new DataView(bytes.buffer, 5)] })", "ns instanceof WebAssembly.Module"));
    CHECK(settles("WebAssembly.compileStreaming({ chunks: ['text'] })", "error instanceof TypeError && error.message === 'chunk must be an ArrayBufferView or an ArrayBuffer'"));
    CHECK(settles("WebAssembly.compileStreaming('text')", "error instanceof TypeError && error.message === 'not a Response'"));
    CHECK(settles("WebAssembly.compileStreaming(Promise.reject(new Error('gone')))", "error.message === 'gone'"));
    CHECK(settles("WebAssembly.compileStreaming(new Uint8Array(4))", "error instanceof WebAssembly.CompileError"));
    CHECK(settles("WebAssembly.compileStreaming({ chunks: [new Uint8Array(4)] })", "error instanceof WebAssembly.CompileError && !error.message.includes('evaluating')"));
    js("globalThis.constant = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 2, 12, 1, 1, 99, 5, 104, 101, 108, 108, 111, 3, 0x6f, 0])");
    CHECK(settles("WebAssembly.compileStreaming(constant, { importedStringConstants: 'c' })", "WebAssembly.Module.imports(ns).length === 0"));
    CHECK(settles("WebAssembly.compileStreaming({ chunks: [constant] }, { importedStringConstants: 'c' })", "WebAssembly.Module.imports(ns).length === 0"));
    CHECK(settles("WebAssembly.instantiateStreaming(constant, {}, { importedStringConstants: 'c' })", "ns.instance instanceof WebAssembly.Instance"));
    CHECK(settles("WebAssembly.instantiateStreaming({ chunks: [constant] }, {}, { importedStringConstants: 'c' })", "ns.instance instanceof WebAssembly.Instance"));
    CHECK(settles("WebAssembly.instantiateStreaming(bytes, 1)", "error instanceof TypeError && error.message.startsWith('second argument to WebAssembly.instantiateStreaming must be undefined or an Object')"));
}

static void module_sources(void)
{
    install();
    BunString path = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const uint8_t *)"/app/a.wasm", 11 } };
    static const uint8_t empty[] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
    LkValue module = Bun__createWebAssemblyModuleFromBytes(ctx, empty, sizeof(empty), &path);
    CHECK(module != LK_EMPTY);
    give("made", module);
    CHECK(holds("made instanceof WebAssembly.Module"));
    CHECK(Bun__createWebAssemblyModuleFromBytes(ctx, empty, 3, &path) == LK_EMPTY && threw("CompileError"));
    CHECK(holds("thrown.message.startsWith('/app/a.wasm: WebAssembly.Module doesn\\'t parse')"));
    static const uint8_t reserved[] = { 0, 'a', 's', 'm', 1, 0, 0, 0, 1, 4, 1, 0x60, 0, 0, 2, 13, 1, 4, 't', 'e', 's', 't', 4, 'w', 'a', 's', 'm', 0, 0 };
    CHECK(Bun__createWebAssemblyModuleFromBytes(ctx, reserved, sizeof(reserved), &path) != LK_EMPTY);
    static const uint8_t refused[] = { 0, 'a', 's', 'm', 1, 0, 0, 0, 1, 4, 1, 0x60, 0, 0, 2, 17, 1, 8, 'w', 'a', 's', 'm', '-', 'j', 's', ':', 4, 't', 'e', 's', 't', 0, 0 };
    CHECK(Bun__createWebAssemblyModuleFromBytes(ctx, refused, sizeof(refused), &path) == LK_EMPTY && threw("LinkError"));
    CHECK(holds("thrown.message === \"Import module 'wasm-js:' is reserved\""));
    static const uint8_t exported[] = { 0, 'a', 's', 'm', 1, 0, 0, 0, 1, 4, 1, 0x60, 0, 0, 3, 2, 1, 0, 7, 18, 1,
        14, 'w', 'a', 's', 'm', ':', 'j', 's', '-', 's', 't', 'r', 'i', 'n', 'g', 0, 0, 10, 4, 1, 2, 0, 0x0b };
    CHECK(Bun__createWebAssemblyModuleFromBytes(ctx, exported, sizeof(exported), &path) == LK_EMPTY && threw("LinkError"));
    CHECK(holds("thrown.message === \"Export name 'wasm:js-string' is reserved\""));
    static const uint8_t constant[] = { 0, 'a', 's', 'm', 1, 0, 0, 0, 2, 40, 1,
        24, 'w', 'a', 's', 'm', ':', 'j', 's', '/', 's', 't', 'r', 'i', 'n', 'g', '-', 'c', 'o', 'n', 's', 't', 'a', 'n', 't', 's',
        10, 'w', 'a', 's', 'm', ':', 'h', 'e', 'l', 'l', 'o', 3, 0x6f, 0 };
    LkValue with_constant = Bun__createWebAssemblyModuleFromBytes(ctx, constant, sizeof(constant), &path);
    CHECK(with_constant != LK_EMPTY);
    give("constant", with_constant);
    CHECK(holds("WebAssembly.Module.imports(constant).length === 0 && !!new WebAssembly.Instance(constant, {})"));
}

static void memory_of_buffers(void)
{
    install();
    size_t offset = 7;
    CHECK(!JSC__JSValue__isNonSharedWasmMemory(js("new ArrayBuffer(8)")) && !JSC__JSValue__isNonSharedWasmMemory(LK_EMPTY));
    CHECK(JSC__JSValue__findWasmMemory(js("new Uint8Array(8)"), &offset) == LK_EMPTY && offset == 7);
    js("globalThis.memory = new WebAssembly.Memory({ initial: 1 }); globalThis.view = new Uint8Array(memory.buffer, 8, 4)");
    CHECK(JSC__JSValue__isNonSharedWasmMemory(js("view")) && JSC__JSArrayBuffer__isWasmMemory(js("memory.buffer")));
    LkValue found = JSC__JSValue__findWasmMemory(js("view"), &offset);
    CHECK(found == js("memory") && offset == 8);
    uint8_t *bytes = NULL;
    size_t length = 0;
    CHECK(lk_wasm_memory_extent(js("memory"), &bytes, &length) && length == 65536 && !lk_wasm_memory_extent(js("view"), &bytes, &length));
    js("memory.grow(1)");
    CHECK(JSC__JSValue__isNonSharedWasmMemory(js("view")));
    CHECK(lk_wasm_memory_extent(js("memory"), &bytes, &length) && length == 131072);
}

static void modules_that_leave_their_realm(void)
{
    install();
    LkValue module = js("new WebAssembly.Module(bytes)");
    CHECK(Lokma__isWasmModule(module) && !Lokma__isWasmModule(js("({})")));
    CHECK(!Lokma__shareWasmModule(js("({})")));
    JSWasmModule *shared = Lokma__shareWasmModule(module);
    CHECK(shared != NULL);
    LkValue other = Lokma__receiveWasmModule(ctx, shared);
    CHECK(other != LK_EMPTY && other != module);
    give("other", other);
    CHECK(holds("other instanceof WebAssembly.Module && Object.keys(new WebAssembly.Instance(other).exports).length === 0"));
    Lokma__releaseWasmModule(shared);
}

/// A global that the engine does not see as lazy, as the one that `glue/vm.c` defines.
static JSValue read_web_assembly(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LkValue namespace = lk_web_assembly_create(context);
    return namespace == LK_EMPTY ? JS_EXCEPTION : lk_dup(namespace);
}

/// The host asks for a module in a realm that has not read `WebAssembly` yet: it gets one of the `WebAssembly` that
/// the script reads afterwards.
static void a_module_before_its_global(void)
{
    install();
    JSContext *fresh = lk_context_create(rt, NULL);
    JSValue global = JS_GetGlobalObject(fresh);
    JSAtom name = JS_NewAtom(fresh, "WebAssembly");
    CHECK(JS_DeleteProperty(fresh, global, name, 0) == 1);
    JSValue getter = JS_NewCFunction2(fresh, read_web_assembly, "get", 0, JS_CFUNC_generic, 0);
    CHECK(JS_DefinePropertyGetSet(fresh, global, name, getter, JS_UNDEFINED, JS_PROP_CONFIGURABLE) >= 0);
    BunString path = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const uint8_t *)"/app/a.wasm", 11 } };
    static const uint8_t empty[] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
    LkValue module = Bun__createWebAssemblyModuleFromBytes(fresh, empty, sizeof(empty), &path);
    CHECK(module != LK_EMPTY);
    JS_SetPropertyStr(fresh, global, "made", lk_dup(module));
    static const char source[] = "made instanceof WebAssembly.Module";
    JSValue same = JS_Eval(fresh, source, sizeof(source) - 1, "fresh.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsBool(same) && JS_ToBool(fresh, same));
    JS_FreeValue(fresh, same);
    JS_FreeAtom(fresh, name);
    JS_FreeValue(fresh, global);
    lk_context_destroy(fresh);
}

static void a_realm_without_code(void)
{
    install();
    JSContext *closed = lk_context_create(rt, NULL);
    LkValue namespace = lk_web_assembly_create(closed);
    CHECK(namespace != LK_EMPTY);
    JS_SetWasmCodeGeneration(closed, false);
    JSValue global = JS_GetGlobalObject(closed);
    JS_SetPropertyStr(closed, global, "WebAssembly", lk_dup(namespace));
    JS_FreeValue(closed, global);
    static const char source[] = "new WebAssembly.Module(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0]))";
    JSValue made = JS_Eval(closed, source, sizeof(source) - 1, "closed.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(made));
    JSValue error = JS_GetException(closed);
    const char *text = JS_ToCString(closed, error);
    CHECK(text && strstr(text, "CompileError: Wasm code generation disallowed by embedder"));
    JS_FreeCString(closed, text);
    JS_FreeValue(closed, error);
    lk_context_destroy(closed);
}

RUN_TESTS({ "the object", the_object },
    { "compile and instantiate settle from the event loop", settles_from_the_event_loop },
    { "compileStreaming and instantiateStreaming", streaming },
    { "the module of import source", module_sources },
    { "the memory of a buffer", memory_of_buffers },
    { "a module that leaves its realm", modules_that_leave_their_realm },
    { "a realm that may not make code", a_realm_without_code },
    { "a module before its global", a_module_before_its_global })
