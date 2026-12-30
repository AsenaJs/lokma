#include "harness.h"
#include "../glue/strong.c"
#include "../glue/vm.c"

#include <pthread.h>
#include <sys/stat.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int responses_finalized;

void Bun__FetchResponse_finalize(void *context)
{
    responses_finalized++;
}

typedef struct DomContext {
    JSContext *realm;
    uint32_t identifier;
    int references;
    bool is_terminating;
    bool is_stopped;
} DomContext;

static _Atomic int dom_contexts;
static _Atomic uint32_t next_identifier = 100;
static _Thread_local JSContext *default_global;
static _Thread_local char calls[1024];
static _Thread_local LkValue seen[8];
static _Thread_local int makings;

bool isBunTest;
const char *Bun__userAgent = "Bun/1.2.3";

static void note(const char *format, ...)
{
    va_list arguments;
    size_t length = strlen(calls);
    va_start(arguments, format);
    vsnprintf(calls + length, sizeof(calls) - length, format, arguments);
    va_end(arguments);
}

static bool noted(const char *expected)
{
    bool is_same = !strcmp(calls, expected);
    if (!is_same)
        printf("     noted: %s\n", calls);
    calls[0] = 0;
    return is_same;
}

static const char *text_of(JSContext *ctx, LkValue value)
{
    static _Thread_local char text[256];
    const char *characters = JS_ToCString(ctx, lk_decode(value));
    snprintf(text, sizeof(text), "%s", characters ? characters : "?");
    JS_FreeCString(ctx, characters);
    return text;
}

uint32_t *Bun__coverageCounters(size_t *length)
{
    return NULL;
}

void Bun__enableCoverageCounters(void)
{
}

void *Bun__getVM(void)
{
    return (void *)0x1234567890ull;
}

void Bun__setDefaultGlobalObject(JSContext *ctx)
{
    default_global = ctx;
}

void Bun__StackCheck__initialize(void)
{
}

void *Bun__StackCheck__getMaxStack(void)
{
#ifdef __APPLE__
    pthread_t self = pthread_self();
    return (char *)pthread_get_stackaddr_np(self) - pthread_get_stacksize_np(self);
#else
    pthread_attr_t attributes;
    void *lowest = NULL;
    size_t size;
    pthread_getattr_np(pthread_self(), &attributes);
    pthread_attr_getstack(&attributes, &lowest, &size);
    pthread_attr_destroy(&attributes);
    return lowest;
#endif
}

static uintptr_t limit_outside_of_reports;

void Bun__reportError(JSContext *ctx, LkValue error)
{
    if (!JS_IsFunction(ctx, lk_decode(error))) {
        note("report(%s)", text_of(ctx, error));
        return;
    }
    note("lent(%zu);", (size_t)(limit_outside_of_reports - JS_GetRuntime(ctx)->stack_limit));
    JSValue result = JS_Call(ctx, lk_decode(error), JS_UNDEFINED, 0, NULL);
    if (JS_IsException(result))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, result);
}

size_t Bun__gc(void *bun_vm, bool sync)
{
    note("gc(%d,%d)", bun_vm == Bun__getVM(), sync);
    return 0;
}

void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected)
{
    JS_ThrowTypeError(ctx, "The \"%s\" argument must be of type %s", name, expected);
}

void Bun__Bindgen__DomContextNative__ref(const void *context)
{
    ((DomContext *)context)->references++;
}

void Bun__Bindgen__DomContextNative__deref(const void *context)
{
    DomContext *dom = (DomContext *)context;
    if (--dom->references)
        return;
    dom_contexts--;
    free(dom);
}

const void *Bun__Bindgen__DomContextNative__createForRealm(JSContext *ctx, uint32_t identifier)
{
    DomContext *dom = calloc(1, sizeof(*dom));
    *dom = (DomContext){ .realm = ctx, .identifier = identifier, .references = 1 };
    dom_contexts++;
    return dom;
}

uint32_t Bun__Bindgen__DomContextNative__giveUpIdentifier(const void *context)
{
    DomContext *dom = (DomContext *)context;
    uint32_t identifier = dom->identifier;
    dom->identifier = next_identifier++;
    return identifier;
}

void Bun__Bindgen__DomContextNative__markTerminating(const void *context)
{
    ((DomContext *)context)->is_terminating = true;
}

void Lokma__WebView__retireForTestIsolation(JSContext *ctx)
{
}

void Bun__Bindgen__DomContextNative__prepareForDestruction(JSContext *ctx, const void *context)
{
    ((DomContext *)context)->is_stopped = ((DomContext *)context)->realm == ctx;
}

void Bun__Bindgen__DomContextNative__globalObjectDestroyed(const void *context)
{
    ((DomContext *)context)->realm = NULL;
}

static _Thread_local LkValue *handler;

LkValue Bun__Bindgen__GlobalScopeMemberFunction__onmessage(JSContext *ctx)
{
    return handler ? Bun__StrongRef__get(handler) : LK_NULL;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnmessage(JSContext *ctx, LkValue value)
{
    if (handler)
        Bun__StrongRef__delete(handler);
    handler = JS_IsFunction(ctx, lk_decode(value)) ? Bun__StrongRef__new(ctx, value) : NULL;
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__onerror(JSContext *ctx)
{
    return LK_NULL;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnerror(JSContext *ctx, LkValue value)
{
    JS_ThrowTypeError(ctx, "no onerror");
    return LK_EMPTY;
}

static LkValue make_object(JSContext *ctx, const char *kind)
{
    makings++;
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    LkValue made = lk_own(ctx, object);
    JSValue text = JS_NewString(ctx, kind);
    if (JS_IsException(text) || JS_DefinePropertyValueStr(ctx, object, "kind", text, JS_PROP_C_W_E) < 0)
        return LK_EMPTY;
    return made;
}

uint32_t Bun__Bindgen__DomContextNative__generateIdentifier(void)
{
    return next_identifier++;
}

JSContext *lk_node_vm_create_shadow(JSContext *from)
{
    note("shadow of a context;");
    JS_ThrowTypeError(from, "no context");
    return NULL;
}

LkValue Bun__Bindgen__PerformanceMemberFunction__createForRealm(JSContext *ctx)
{
    return make_object(ctx, "performance");
}

LkValue Bun__Bindgen__DOMExceptionMemberFunction__createWithCode(JSContext *ctx, uint8_t code, LkValue message)
{
    LkValue error = make_object(ctx, "DOMException");
    if (error != LK_EMPTY)
        JS_DefinePropertyValueStr(ctx, lk_decode(error), "name", JS_NewString(ctx, code == 3 ? "InvalidCharacterError" : "?"), JS_PROP_C_W_E);
    return error;
}

void Bun__ConsoleObject__messageWithTypeAndLevel(uint32_t type, uint32_t level, JSContext *ctx, const LkValue *values, size_t count)
{
    note("message(%u,%u", type, level);
    for (size_t i = 0; i < count && i < 4; i++)
        note(",%s", text_of(ctx, values[i]));
    note(count > 4 ? ",%zu)" : ")", count);
}

static const char *label_of(const BunString *label)
{
    static _Thread_local char text[64];
    EncodedSlice slice = label->impl.encoded;
    if (label->tag == LK_BUN_STRING_IMPL)
        slice = (EncodedSlice){ label->impl.wtf->characters, label->impl.wtf->length };
    snprintf(text, sizeof(text), "%.*s", label->tag == LK_BUN_STRING_EMPTY ? 0 : (int)slice.len, slice.ptr);
    return text;
}

void Bun__ConsoleObject__count(JSContext *ctx, const BunString *label)
{
    note("count(%s)", label_of(label));
}

void Bun__ConsoleObject__countReset(JSContext *ctx, const BunString *label)
{
    note("countReset(%s)", label_of(label));
}

void Bun__ConsoleObject__time(const BunString *label)
{
    note("time(%s)", label_of(label));
}

void Bun__ConsoleObject__timeLog(JSContext *ctx, const BunString *label, const LkValue *values, size_t count)
{
    note("timeLog(%s,%zu", label_of(label), count);
    note(count ? ",%s)" : ")", count ? text_of(ctx, values[0]) : "");
}

void Bun__ConsoleObject__timeEnd(JSContext *ctx, const BunString *label)
{
    note("timeEnd(%s)", label_of(label));
}

void Bun__ConsoleObject__takeHeapSnapshot(JSContext *ctx)
{
    note("snapshot()");
}

static bool replaces_console;

bool publishConsoleCall(JSContext *ctx, uint32_t *type, uint32_t level, const LkValue *values, size_t count, LkValue *printed, size_t *printed_count)
{
    if (count && values[0] == LK_NULL) {
        JS_ThrowTypeError(ctx, "a subscriber failed");
        return false;
    }
    if (!replaces_console)
        return false;
    *type = VM_MESSAGE_LOG;
    note("published %zu;", count);
    printed[0] = LK_TRUE;
    *printed_count = 1;
    return true;
}

void JSC__VM__notifyNeedTermination(JSRuntime *rt)
{
    note("terminate()");
}

JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error))
        return error;
    JS_DefinePropertyValueStr(ctx, error, "code", JS_NewString(ctx, code), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, error, "message", JS_NewString(ctx, message), JS_PROP_C_W_E);
    return error;
}

void lk_atomics_install(JSRuntime *runtime)
{
}

static int tail_frames_kept;

void lk_error_keep_tail_frames(void)
{
    tail_frames_kept++;
}

void lk_error_install(JSContext *ctx)
{
    note("error;");
}

bool collation_install(JSContext *ctx)
{
    return true;
}

bool intl_format_install(JSContext *ctx)
{
    return true;
}

static bool json_fails;

bool lk_language_define_keyed_promises(JSContext *ctx)
{
    return true;
}

bool json_install(JSContext *ctx)
{
    note("json;");
    if (json_fails)
        JS_ThrowTypeError(ctx, "no JSON");
    return !json_fails;
}

void lk_promise_install(JSRuntime *rt)
{
    note("promise;");
}

void lk_report_rejections(JSContext *ctx)
{
    note("report rejections;");
}

size_t lk_hold_rejections(JSRuntime *rt)
{
    return 7;
}

void lk_release_rejections(JSRuntime *rt, size_t mark)
{
    note("release %zu;", mark);
}

bool lk_run_jobs(JSRuntime *rt)
{
    JSContext *job;
    while (JS_ExecutePendingJob(rt, &job) != 0)
        ;
    return true;
}

void lk_discard_jobs(JSContext *ctx)
{
    lk_drop_jobs_of(ctx->rt, ctx);
}

void lk_promise_forget_realm(JSContext *ctx)
{
}

void lk_promise_drop_later_cleanups(JSContext *ctx)
{
}

static JSValue run_microtask(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
}

void lk_queue_microtask(JSContext *ctx, LkValue function, uint32_t argc, const LkValue *argv)
{
    JSValue job = lk_decode(function);
    JS_EnqueueJob(ctx, run_microtask, 1, vc(&job));
}

bool lk_script_is_running(JSRuntime *rt)
{
    return rt->current_stack_frame;
}

void lk_module_install(JSContext *ctx)
{
    note("module;");
}

void lk_node_vm_name_sources(JSContext *ctx)
{
    (void)ctx;
}

static bool clearing_fails;

void lk_module_clear(JSContext *ctx)
{
    note("clear modules;");
    if (clearing_fails)
        JS_ThrowTypeError(ctx, "no");
}

void lk_module_let_go_of_old(JSContext *ctx)
{
    note("let go;");
}

typedef struct Natives {
    JSValue object;
} Natives;

static void natives_mark(JSRuntime *rt, void *state, JS_MarkFunc *mark)
{
    JS_MarkValue(rt, ((Natives *)state)->object, mark);
}

static void natives_release(JSRuntime *rt, void *state)
{
    JSValue object = ((Natives *)state)->object;
    ((Natives *)state)->object = JS_UNDEFINED;
    JS_FreeValueRT(rt, object);
}

static const LkStateOps natives_ops = { .size = sizeof(Natives), .mark = natives_mark, .release = natives_release };

static Natives *natives(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_MISC, &natives_ops);
}

bool lk_builtins_init(JSContext *ctx)
{
    natives(ctx)->object = JS_NewObjectProto(ctx, JS_NULL);
    return true;
}

JSValue lk_module_require_map(JSContext *ctx)
{
    return JS_NewString(ctx, "require map");
}

bool lk_module_define_repl_scope(JSContext *ctx, JSValueConst filename, JSValueConst dirname)
{
    JSValue global = JS_GetGlobalObject(ctx);
    bool succeeded = JS_SetPropertyStr(ctx, global, "replFilename", js_dup(filename)) >= 0
        && JS_SetPropertyStr(ctx, global, "replDirname", js_dup(dirname)) >= 0;
    JS_FreeValue(ctx, global);
    return succeeded;
}

LkValue ProcessBindingConstants__create(JSContext *ctx)
{
    return lk_own(ctx, JS_NewString(ctx, "constants"));
}

LkValue lk_builtins_natives(JSContext *ctx)
{
    return lk_peek(natives(ctx)->object);
}

static const char *const modules[] = { "node:fs", "bun:sqlite", "internal:util/inspect", "internal:process/pre_execution", "node:worker_threads" };
static _Thread_local bool modules_fail;

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    for (size_t i = 0; i < countof(modules); i++)
        if (strlen(modules[i]) == length && !memcmp(modules[i], name, length))
            return i;
    return -1;
}

LkValue lk_builtin_module(JSContext *ctx, uint32_t id)
{
    note("load(%s)", modules[id]);
    if (modules_fail) {
        JS_ThrowTypeError(ctx, "the module failed");
        return LK_EMPTY;
    }
    LkValue exports = make_object(ctx, modules[id]);
    if (exports != LK_EMPTY && id == 2)
        JS_DefinePropertyValueStr(ctx, lk_decode(exports), "inspect", JS_Eval(ctx, "(function inspect(){})", 22, "inspect", JS_EVAL_TYPE_GLOBAL), JS_PROP_C_W_E);
    return exports;
}

LkValue lk_builtin_function(JSContext *ctx, const char *name)
{
    static const struct {
        const char *name;
        const char *text;
    } functions[] = {
        { "write", "(function(){return 'written'})" },
        { "asyncIterator", "(function asyncIterator(){})" },
        { "createConsoleConstructor", "(function(console){const self=this;return function Console(){return self===console}})" },
        { "stylizeWithNoColor", "(function plain(text){return text})" },
        { "getStylizeWithColor", "(function(inspect){return function colored(){return inspect.name}})" },
    };
    for (size_t i = 0; i < countof(functions); i++)
        if (!strcmp(functions[i].name, name))
            return lk_own(ctx, JS_Eval(ctx, functions[i].text, strlen(functions[i].text), name, JS_EVAL_TYPE_GLOBAL));
    JS_ThrowInternalError(ctx, "no function %s", name);
    return LK_EMPTY;
}

void lk_plugins_clear(JSContext *ctx)
{
    note("clear plugins;");
}

void lk_process_share_env(JSContext *to, JSContext *from)
{
    note("env;");
}

static const JSObject *measured_instance;

size_t lk_instance_memory(const JSObject *object)
{
    return object == measured_instance ? 1000 : 0;
}

void lk_profiler_sample_from_start(JSContext *ctx, const char *directory, uint32_t interval_us)
{
}

void lk_napi_move_environments(JSContext *to, JSContext *from)
{
    note("addons;");
}

static const void *graph_context;

const void *lk_module_graph_context(JSContext *ctx)
{
    return graph_context;
}

static LkValue inspect_function_of_buffer;

bool lk_buffer_is_inspect_function(LkValue value)
{
    return value == inspect_function_of_buffer;
}

LkValue createBunObject(JSContext *ctx)
{
    return make_object(ctx, "Bun");
}

static _Thread_local bool process_fails;

LkValue createProcessObject(JSContext *ctx)
{
    if (process_fails) {
        JS_ThrowTypeError(ctx, "no process");
        return LK_EMPTY;
    }
    JSValue nested = JS_Eval(ctx, "'process' in globalThis && typeof process", 41, "process", JS_EVAL_TYPE_GLOBAL);
    seen[0] = lk_own(ctx, nested);
    LkValue process = make_object(ctx, "process");
    if (process != LK_EMPTY)
        JS_DefinePropertyValueStr(ctx, lk_decode(process), "stdout", JS_NewString(ctx, "the stdout"), JS_PROP_C_W_E);
    return process;
}

LkValue CryptoObject__create(JSContext *ctx)
{
    makings++;
    return lk_own(ctx, JS_Eval(ctx, "new (class Crypto { kind = 'crypto' })", 38, "crypto", JS_EVAL_TYPE_GLOBAL));
}

LkValue createJSDOMFileConstructor(JSContext *ctx)
{
    return make_object(ctx, "File");
}

LkValue lk_temporal_object(JSContext *ctx)
{
    return LK_UNDEFINED;
}

LkValue lk_intl_object(JSContext *ctx)
{
    return LK_UNDEFINED;
}

LkValue Bun__WebAssembly__object(JSContext *ctx)
{
    return LK_UNDEFINED;
}

bool lk_temporal_define_date(JSContext *ctx)
{
    return true;
}

LkValue lk_shadow_realm_constructor(JSContext *ctx)
{
    return make_object(ctx, "ShadowRealm");
}

static LkValue make_class(JSContext *ctx, const char *name)
{
    char source[256];
    makings++;
    int length = snprintf(source, sizeof(source), "(JSON.classes || (JSON.classes = {})).%s || (JSON.classes.%s = class %s {})", name, name, name);
    return lk_own(ctx, JS_Eval(ctx, source, length, name, JS_EVAL_TYPE_GLOBAL));
}

#define F(name, length, function)                               \
    LkValue function(JSContext *ctx, LkCallFrame *frame)        \
    {                                                           \
        return lk_own(ctx, JS_NewString(ctx, "called " #name)); \
    }
#define S(name, length, function)
#define V(name, flags, create)          \
    LkValue create(JSContext *ctx)      \
    {                                   \
        return make_object(ctx, #name); \
    }
#define A(name, flags, create)
#define O(name, flags, object)
#define C(name, flags)                             \
    LkValue get##name##Constructor(JSContext *ctx) \
    {                                              \
        return make_class(ctx, #name);             \
    }
VM_GLOBALS(F, S, V, A, O, C)
#undef F
#undef S
#undef V
#undef A
#undef O
#undef C

static void the_realm_was_set_up_in_order(void)
{
    CHECK(noted("promise;json;error;module;"));
    CHECK(default_global == ctx);
    CHECK(JSC__JSGlobalObject__bunVM(ctx) == Bun__getVM() && JSC__JSGlobalObject__vm(ctx) == rt);
    const DomContext *dom = Bun__Bindgen__DomContextNative__ofRealm(ctx);
    CHECK(dom->identifier == 1 && dom->realm == ctx);
    CHECK(Bun__Bindgen__DomContextNative__current(ctx) == dom);
    graph_context = &graph_context;
    CHECK(Bun__Bindgen__DomContextNative__current(ctx) == &graph_context);
    graph_context = NULL;
    CHECK(!lk_realm_is_for_eval(ctx) && !Bun__Bindgen__DomContextNative__isRealmRetired(ctx));
}

static void globals_are_made_at_the_first_read(void)
{
    CHECK(makings == 0);
    CHECK(holds("'Blob' in globalThis && !('Blub' in globalThis)"));
    CHECK(makings == 0);
    CHECK(holds("typeof Blob === 'function' && Blob.name === 'Blob' && Blob === globalThis.Blob"));
    CHECK(makings == 1);
    CHECK(holds("Bun.kind === 'Bun' && Bun === globalThis.Bun && global === globalThis"));
    CHECK(makings == 2);
    CHECK(holds("typeof Missing === 'undefined'"));
    js("Missing");
    CHECK(threw("ReferenceError"));
    CHECK(holds("BuildError === BuildMessage && ResolveError === ResolveMessage"));
    CHECK(holds("Object.create(globalThis).Event === Event"));
}

static void globals_have_the_attributes_of_bun(void)
{
    js("function shape(name, object = globalThis) { const d = Object.getOwnPropertyDescriptor(object, name);"
       " return d && ('value' in d ? (d.writable ? 'W' : '-') : 'A') + (d.enumerable ? 'E' : '-') + (d.configurable ? 'C' : '-') }");
    CHECK(holds("shape('fetch') === 'WEC' && shape('URL') === 'W-C' && shape('Bun') === '-E-' && shape('console') === 'W-C'"));
    CHECK(holds("shape('self') === 'AEC' && shape('onmessage') === 'WEC' && shape('Nothing') === undefined"));
    CHECK(holds("alert.name === 'alert' && alert.length === 1 && structuredClone.length === 2 && alert() === 'called alert'"));
    js("new alert()");
    CHECK(threw("TypeError"));
    CHECK(holds("Object.prototype.toString.call(globalThis) === '[object Object]' && typeof InternalError === 'undefined'"));
    CHECK(holds("Object.getOwnPropertySymbols(globalThis).length === 0"));
}

static void names_keep_their_order(void)
{
    CHECK(holds("(keys => ['self', 'addEventListener', 'alert', 'atob', 'fetch', 'process', 'Blob', 'Worker'].every((key, i, all) => !i || keys.indexOf(all[i - 1]) < keys.indexOf(key)))(Object.keys(globalThis))"));
    CHECK(holds("(names => names.indexOf('Worker') > names.indexOf('fetch') && names.at(-1) === 'onerror' && names.at(-3) === 'console')(Object.getOwnPropertyNames(globalThis))"));
    CHECK(holds("(keys => !keys.includes('URL') && !keys.includes('console') && keys.includes('Worker') && new Set(keys).size === keys.length)(Object.keys(globalThis))"));
    CHECK(holds("(() => { let count = 0; for (const key in globalThis) count += key === 'process'; return count === 1 })()"));
    CHECK(holds("(copy => copy.Worker === Worker && copy.Blob === Blob)({ ...globalThis })"));
}

static void globals_are_replaced(void)
{
    int before = makings;
    js("globalThis.WebSocket = 5");
    CHECK(holds("WebSocket === 5 && shape('WebSocket') === 'WEC'"));
    js("URLPattern = 6");
    CHECK(holds("URLPattern === 6"));
    js("Object.defineProperty(globalThis, 'FormData', { value: 7 })");
    CHECK(holds("FormData === 7 && shape('FormData') === 'WEC'"));
    js("Object.defineProperty(globalThis, 'Headers', { get() { return 8 }, configurable: true })");
    CHECK(holds("Headers === 8 && shape('Headers') === 'AEC'"));
    js("var MessagePort = 9; function MessageEvent() {}");
    CHECK(holds("MessagePort === 9 && MessageEvent.name === 'MessageEvent'"));
    CHECK(holds("delete globalThis.CustomEvent && !('CustomEvent' in globalThis) && typeof CustomEvent === 'undefined'"));
    js("CustomEvent = 1");
    CHECK(holds("CustomEvent === 1 && delete globalThis.CustomEvent && !('CustomEvent' in globalThis)"));
    CHECK(makings == before);
    js("Object.defineProperty(globalThis, 'CloseEvent', { enumerable: false })");
    CHECK(holds("CloseEvent.name === 'CloseEvent' && shape('CloseEvent') === 'W-C'"));
    js("'use strict'; Bun = 1");
    CHECK(threw("TypeError"));
    js("Object.defineProperty(globalThis, 'Bun', { value: 1 })");
    CHECK(threw("TypeError"));
    CHECK(holds("!Reflect.set(globalThis, 'Bun', 1) && !Reflect.deleteProperty(globalThis, 'Bun') && Bun.kind === 'Bun'"));
    CHECK(holds("(child => { child.ErrorEvent = 3; return child.ErrorEvent === 3 && ErrorEvent.name === 'ErrorEvent' })(Object.create(globalThis))"));
    CHECK(holds("Reflect.set(globalThis, 'ErrorEvent', 4, shape) && shape.ErrorEvent === 4 && !Reflect.set(globalThis, 'ErrorEvent', 4, 1)"));
    js("globalThis.fresh = 1; undeclared = 2");
    CHECK(holds("fresh === 1 && undeclared === 2 && shape('fresh') === 'WEC'"));
    js("'use strict'; neverDeclared = 1");
    CHECK(threw("ReferenceError"));
}

static void a_global_that_fails_is_tried_again(void)
{
    process_fails = true;
    js("process");
    CHECK(threw("TypeError"));
    process_fails = false;
    CHECK(holds("process.kind === 'process'"));
    give("nested", seen[0]);
    CHECK(holds("nested === 'undefined'"));
}

static void handlers_of_the_scope_are_live(void)
{
    CHECK(holds("onmessage === null && 'onmessage' in globalThis"));
    js("onmessage = function hello() {}");
    CHECK(holds("onmessage.name === 'hello' && Object.getOwnPropertyDescriptor(globalThis, 'onmessage').value === onmessage"));
    CHECK(holds("(child => { child.onmessage = 1; return child.onmessage === 1 && Object.hasOwn(child, 'onmessage') && onmessage.name === 'hello' })(Object.create(globalThis))"));
    CHECK(holds("(other => Reflect.set(globalThis, 'onmessage', 2, other) && other.onmessage === 2 && onmessage.name === 'hello')({})"));
    js("Object.defineProperty(globalThis, 'onmessage', { value: 5 })");
    CHECK(holds("onmessage === null"));
    js("onerror = 1");
    CHECK(threw("TypeError"));
    CHECK(holds("delete globalThis.onerror && !('onerror' in globalThis)"));
    js("Object.defineProperty(globalThis, 'onmessage', { enumerable: false })");
    CHECK(holds("onmessage === null && shape('onmessage') === 'W-C'"));
}

static void self_is_an_accessor(void)
{
    CHECK(holds("self === globalThis && Object.getOwnPropertyDescriptor(globalThis, 'self').get.call(1) === globalThis"));
    js("self = 5");
    CHECK(holds("self === 5 && shape('self') === 'WEC'"));
}

static int live_value;

LK_JS_CALL static LkValue read_live_value(JSContext *ctx)
{
    return LK_NUMBER | (uint32_t)live_value;
}

LK_JS_CALL static LkValue write_live_value(JSContext *ctx, LkValue value)
{
    JS_ToInt32(ctx, &live_value, lk_decode(value));
    return LK_UNDEFINED;
}

static void a_live_property_stays_live(void)
{
    static const LkLazyProperty properties[] = {
        { "fixed", LK_LAZY_LIVE, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE, 0, .live = { read_live_value, write_live_value } },
        { "loose", LK_LAZY_LIVE, VM_CALLABLE, 0, .live = { read_live_value, write_live_value } },
    };
    static const char *const refused[] = {
        "{ enumerable: false }",
        "{ enumerable: false, value: 9 }",
        "{ configurable: true }",
        "{ get() { return 9 } }",
        "{ set(value) {} }",
    };
    CHECK(lk_lazy_define(ctx, lk_decode(js("globalThis.kept = {}")), properties, countof(properties)) == 0);
    for (size_t i = 0; i < countof(refused); i++) {
        char source[128];
        snprintf(source, sizeof(source), "Object.defineProperty(kept, 'fixed', %s)", refused[i]);
        js(source);
        CHECK(threw("TypeError"));
        snprintf(source, sizeof(source), "!Reflect.defineProperty(kept, 'fixed', %s)", refused[i]);
        CHECK(holds(source));
        live_value = 0;
        js("kept.fixed = 1");
        CHECK(live_value == 1);
    }
    js("Object.defineProperty(kept, 'fixed', { enumerable: true, configurable: false })");
    js("kept.fixed = 2");
    CHECK(live_value == 2 && holds("shape('fixed', kept) === 'WE-'"));
    js("Object.defineProperty(kept, 'loose', { enumerable: false })");
    js("kept.loose = 3");
    CHECK(live_value == 3 && holds("Object.keys(kept).join() === 'fixed' && shape('loose', kept) === 'W-C'"));
    js("Object.seal(kept)");
    CHECK(holds("Object.isSealed(kept) && shape('fixed', kept) === 'WE-' && shape('loose', kept) === 'W--'"));
    js("kept.fixed = 4");
    CHECK(live_value == 4);
    js("kept.loose = 5");
    CHECK(live_value == 5);
    js("Object.freeze(kept)");
    CHECK(holds("Object.isFrozen(kept) && kept.fixed === 5 && kept.loose === 5"));
    js("'use strict'; kept.fixed = 6");
    CHECK(threw("TypeError") && live_value == 5);
    js("delete globalThis.kept");
}

/// The JIT knows a form of objects by its shape, and the object had the shape of an ordinary one before.
static void a_lazy_property_is_found_after_an_ordinary_object(void)
{
    static const LkLazyProperty properties[] = {
        { "late", LK_LAZY_LIVE, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE, 0, .live = { read_live_value, write_live_value } },
    };
    live_value = 7;
    js("globalThis.reads = o => o.late; globalThis.plain = {}; globalThis.parent = {}; globalThis.child = Object.create(parent); globalThis.kept = {}; undefined");
    LkValue kept = js("kept"), parent = js("parent");
    static const char *const warm = "for (let i = 0; i < 3; i++) reads(plain), reads(child); reads(plain) === undefined && reads(child) === undefined";
    CHECK(holds(warm));
    CHECK(lk_lazy_define(ctx, lk_decode(kept), properties, countof(properties)) == 0);
    CHECK(holds("reads(plain) === undefined && reads(kept) === 7"));
    CHECK(holds(warm));
    CHECK(lk_lazy_define(ctx, lk_decode(parent), properties, countof(properties)) == 0);
    CHECK(holds("reads(child) === 7 && reads(plain) === undefined"));
    js("delete globalThis.reads; delete globalThis.plain; delete globalThis.parent; delete globalThis.child; delete globalThis.kept");
}

static LkValue define_one_more(JSContext *ctx)
{
    return lk_own(ctx, JS_Eval(ctx, "lazy.more = 1; lazy.second = 'set'; delete lazy.third; 'made'", 61, "more", JS_EVAL_TYPE_GLOBAL));
}

static LkValue hide_what_is_made(JSContext *ctx)
{
    return lk_own(ctx, JS_Eval(ctx, "Object.defineProperty(lazy, 'hidden', { enumerable: false }); 'made'", strlen("Object.defineProperty(lazy, 'hidden', { enumerable: false }); 'made'"), "hide", JS_EVAL_TYPE_GLOBAL));
}

static LkValue replace_what_is_fixed(JSContext *ctx)
{
    return lk_own(ctx, JS_Eval(ctx, "Reflect.defineProperty(lazy, 'fixed', { value: 1 })", 51, "fix", JS_EVAL_TYPE_GLOBAL));
}

static void making_a_property_may_change_the_object(void)
{
    static const LkLazyProperty properties[] = {
        { "first", LK_LAZY_VALUE, VM_CALLABLE, 0, .value = define_one_more },
        { "second", LK_LAZY_TEXT, VM_CALLABLE, 0, .text = "unused" },
        { "third", LK_LAZY_TEXT, VM_CALLABLE, 0, .text = "unused" },
        { "fourth", LK_LAZY_TEXT, 0, 0, .text = "last" },
    };
    LkValue lazy = js("globalThis.lazy = { own: 0, second: 'before' }");
    CHECK(lk_lazy_define(ctx, lk_decode(lazy), properties, countof(properties)) == 0);
    js("var names = Object.keys(lazy).join()");
    CHECK(holds("names === 'own,first,second,third'"));
    CHECK(holds("lazy.first === 'made' && lazy.second === 'set' && lazy.more === 1 && !('third' in lazy) && lazy.fourth === 'last'"));
    CHECK(holds("Object.isFrozen(Object.freeze(lazy)) && lazy.more === 1 && shape('first', lazy) === '-E-'"));
    js("lazy = Object.preventExtensions({}); 0");
    JSValue sealed = JS_GetPropertyStr(ctx, ctx->global_obj, "lazy");
    CHECK(lk_lazy_define(ctx, sealed, properties + 1, 1) == 0);
    JS_FreeValue(ctx, sealed);
    js("'use strict'; lazy.another = 1");
    CHECK(threw("TypeError"));
    CHECK(holds("lazy.second === 'unused' && Object.keys(lazy).join() === 'second'"));
    js("lazy = {}; 0");
    JSValue behind = JS_GetPropertyStr(ctx, ctx->global_obj, "lazy");
    CHECK(lk_lazy_define(ctx, behind, properties + 1, 1) == 0);
    JS_FreeValue(ctx, behind);
    CHECK(holds("(() => { 'use strict'; const p = new Proxy(lazy, { defineProperty: () => false }); try { p.second = 1 } catch (e) { return e instanceof TypeError && !Reflect.set(p, 'second', 1) } return false })()"));
    CHECK(holds("Function('p', 'p.second = 1; return true')(new Proxy(lazy, { defineProperty: () => false })) && Reflect.set(new Proxy(lazy, {}), 'second', 5) && lazy.second === 5"));
    js("lazy = { __proto__: null }; 0");
    JSValue orphan = JS_GetPropertyStr(ctx, ctx->global_obj, "lazy");
    CHECK(lk_lazy_define(ctx, orphan, properties + 1, 1) == 0);
    JS_FreeValue(ctx, orphan);
    CHECK(holds("(lazy.another = 1, lazy.another === 1 && lazy.second === 'unused' && lazy.nothing === undefined)"));
    js("lazy = Object.defineProperty({}, 'second', { value: 1 }); 0");
    JSValue fixed = JS_GetPropertyStr(ctx, ctx->global_obj, "lazy");
    CHECK(lk_lazy_define(ctx, fixed, properties + 1, 1) < 0);
    CHECK(threw("TypeError"));
    JS_FreeValue(ctx, fixed);
    CHECK(holds("Object.getOwnPropertyNames(lazy).join() === 'second' && lazy.second === 1"));
    js("lazy = {}; 0");
    JSValue changed = JS_GetPropertyStr(ctx, ctx->global_obj, "lazy");
    static const LkLazyProperty changing[] = {
        { "hidden", LK_LAZY_VALUE, VM_CALLABLE, 0, .value = hide_what_is_made },
        { "fixed", LK_LAZY_VALUE, 0, 0, .value = replace_what_is_fixed },
    };
    CHECK(lk_lazy_define(ctx, changed, changing, 2) == 0);
    JS_FreeValue(ctx, changed);
    CHECK(holds("lazy.hidden === 'made' && shape('hidden', lazy) === 'W-C' && Object.getOwnPropertyNames(lazy).join() === 'hidden,fixed'"));
    CHECK(holds("lazy.fixed === false && shape('fixed', lazy) === '---' && delete lazy.hidden && !('hidden' in lazy)"));
    js("delete globalThis.lazy; delete globalThis.names");
}

static bool is_made(LkValue object, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    bool made = lk_lazy_is_made(ctx, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    return made;
}

static void tells_whether_a_value_is_made(void)
{
    static const LkLazyProperty properties[] = {
        { "text", LK_LAZY_TEXT, VM_CALLABLE, 0, .text = "made" },
        { "live", LK_LAZY_LIVE, VM_CALLABLE, 0, .live = { read_live_value, write_live_value } },
    };
    LkValue told = js("globalThis.told = { own: 1 }");
    CHECK(!is_made(told, "own"));
    CHECK(lk_lazy_define(ctx, lk_decode(told), properties, countof(properties)) == 0);
    CHECK(!is_made(told, "text") && !is_made(told, "live") && !is_made(told, "own") && !is_made(told, "none"));
    js("told.text; told.live");
    CHECK(is_made(told, "text") && !is_made(told, "live"));
    js("delete told.text");
    CHECK(!is_made(told, "text"));
    js("delete globalThis.told");
    LkValue waiting = js("globalThis.waiting = {}");
    CHECK(!lk_lazy_has_waiting(ctx, lk_decode(waiting)));
    CHECK(lk_lazy_define(ctx, lk_decode(waiting), properties, 1) == 0);
    CHECK(lk_lazy_has_waiting(ctx, lk_decode(waiting)));
    js("Object.keys(waiting)");
    CHECK(lk_lazy_has_waiting(ctx, lk_decode(waiting)));
    js("({ ...waiting })");
    CHECK(!lk_lazy_has_waiting(ctx, lk_decode(waiting)));
    js("delete globalThis.waiting");
}

static LkValue remove_what_is_listed(JSContext *ctx)
{
    static const char source[] = "for (const name of ['a', 'b', 'c']) delete lazy[name]; lazy.d = 1; 'made'";
    return lk_own(ctx, JS_Eval(ctx, source, strlen(source), "remove", JS_EVAL_TYPE_GLOBAL));
}

static LkValue get_level(JSContext *ctx, LkCallFrame *frame)
{
    LkValue level = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(frame->this_value), "level"));
    if (level != LK_NULL)
        return level;
    JS_ThrowTypeError(ctx, "no level");
    return LK_EMPTY;
}

static LkValue set_level(JSContext *ctx, LkCallFrame *frame)
{
    if (JS_SetPropertyStr(ctx, lk_decode(frame->this_value), "level", lk_dup(frame->argv[0])) < 0)
        return LK_EMPTY;
    return LK_UNDEFINED;
}

static void accessors_show_their_functions(void)
{
    static const LkLazyProperty properties[] = {
        { "volume", LK_LAZY_ACCESSOR, VM_CALLABLE, 0, .accessor = { get_level, set_level } },
        { "fixed", LK_LAZY_ACCESSOR, JS_PROP_ENUMERABLE, 0, .accessor = { get_level, set_level } },
        { "constant", LK_LAZY_ACCESSOR, VM_HIDDEN, 0, .accessor = { get_level } },
    };
    LkValue lazy = js("globalThis.lazy = { level: 1 }");
    CHECK(lk_lazy_define(ctx, lk_decode(lazy), properties, countof(properties)) == 0);
    js("var own = (name, object = lazy) => Object.getOwnPropertyDescriptor(object, name)");
    CHECK(holds("Object.getOwnPropertyNames(lazy).join() === 'level,volume,fixed,constant' && 'constant' in lazy"));
    CHECK(vm_holder(rt, lk_decode(lazy))->slots[0].state == VM_SLOT_WAITING);
    JSAtom volume = JS_NewAtom(ctx, "volume");
    JSAtom level = JS_NewAtom(ctx, "level");
    JSAtom fixed = JS_NewAtom(ctx, "fixed");
    CHECK(lk_lazy_is_accessor(ctx, lk_decode(lazy), volume) && !lk_lazy_is_accessor(ctx, lk_decode(lazy), level));
    CHECK(!lk_lazy_is_accessor(ctx, lk_decode(js("({ volume: 1 })")), volume));
    CHECK(vm_holder(rt, lk_decode(lazy))->slots[0].state == VM_SLOT_WAITING);
    CHECK(holds("Object.keys(lazy).join() === 'level,volume,fixed' && lazy.volume === 1 && ((lazy.volume = 2), lazy.volume === 2) && lazy.level === 2"));
    CHECK(holds("own('volume').get === own('volume').get && own('volume').get.name === 'get volume' && own('volume').set.name === 'set volume'"));
    CHECK(holds("own('volume').get.length === 0 && own('volume').set.length === 1 && !('value' in own('volume')) && !('writable' in own('volume'))"));
    CHECK(holds("shape('volume', lazy) === 'AEC' && shape('fixed', lazy) === 'AE-' && shape('constant', lazy) === 'A-C' && own('constant').set === undefined"));
    js("var names = Object.getOwnPropertyNames(lazy).join(); var defines = descriptor => Reflect.defineProperty(lazy, 'fixed', descriptor)");
    CHECK(holds("[{}, { enumerable: true }, { configurable: false }, own('fixed')].every(descriptor => defines(descriptor))"));
    CHECK(holds("[{ enumerable: false }, { configurable: true }, { value: 1 }, { value: undefined }, { writable: false }, { writable: true }, { get() {} }, { get: undefined }, { set: undefined }].every(descriptor => !defines(descriptor))"));
    CHECK(holds("Object.getOwnPropertyNames(lazy).join() === names && shape('fixed', lazy) === 'AE-'"));
    CHECK(lk_lazy_is_accessor(ctx, lk_decode(lazy), fixed));
    CHECK(holds("own('volume').get.call({ level: 9 }) === 9 && (child => { child.volume = 5; return child.level === 5 && !Object.hasOwn(child, 'volume') && lazy.level === 2 })(Object.create(lazy))"));
    js("lazy.level = null; lazy.volume");
    CHECK(threw("TypeError"));
    CHECK(holds("((lazy.level = 3), { ...lazy }).volume === 3 && !Reflect.set(lazy, 'constant', 1) && !delete lazy.fixed"));
    js("'use strict'; lazy.constant = 1");
    CHECK(threw("TypeError"));
    js("Object.defineProperty(lazy, 'fixed', { value: 1 })");
    CHECK(threw("TypeError"));
    CHECK(holds("shape('fixed', lazy) === 'AE-' && lazy.fixed === 3"));
    CHECK(holds("(set => { Object.defineProperty(lazy, 'volume', { get() { return 'own' }, enumerable: false }); return lazy.volume === 'own' && own('volume').set === set && shape('volume', lazy) === 'A-C' })(own('volume').set)"));
    CHECK(!lk_lazy_is_accessor(ctx, lk_decode(lazy), volume));
    CHECK(holds("Object.defineProperty(lazy, 'constant', { value: 7 }).constant === 7 && shape('constant', lazy) === '--C' && delete lazy.constant && !('constant' in lazy)"));
    CHECK(lk_lazy_define(ctx, lk_decode(lazy), properties, 1) == 0 && holds("lazy.volume === 3 && delete lazy.volume && !('volume' in lazy)"));
    JS_FreeAtom(ctx, volume);
    JS_FreeAtom(ctx, level);
    JS_FreeAtom(ctx, fixed);
    js("delete globalThis.lazy");
}

static void a_value_can_be_made_while_names_are_listed(void)
{
    static const LkLazyProperty properties[] = {
        { "lazy", LK_LAZY_VALUE, VM_CALLABLE, 0, .value = remove_what_is_listed },
        { "hidden", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = remove_what_is_listed },
    };
    static const char *const listings[] = {
        "Object.getOwnPropertyNames(lazy).join() === 'a,b,c,lazy,hidden' && lazy.a === 1",
        "Object.keys(lazy).join() === 'a,b,c,lazy' && Object.keys(lazy).join() === 'a,b,c,lazy' && lazy.a === 1",
        "lazy.propertyIsEnumerable('lazy') && !lazy.propertyIsEnumerable('hidden') && lazy.hasOwnProperty('hidden') && lazy.a === 1",
        "(seen => { for (const name in lazy) seen.push(name); return seen.length === 4 && lazy.a === 1 })([])",
        "(copy => copy.a === 1 && copy.lazy === 'made' && !('hidden' in copy))({ ...lazy })",
        "Object.assign({}, lazy).lazy === 'made' && lazy.hidden === 'made' && lazy.a === undefined",
        "(seen => { for (const name in lazy) seen.push(name); return seen.join() === 'a,b,c,lazy' || seen.join() })([])",
        "JSON.stringify(lazy).includes('\"lazy\":\"made\"')",
        "Object.entries(lazy).length > 1 && Reflect.ownKeys(lazy).join() === 'd,lazy,hidden'",
    };
    for (size_t i = 0; i < countof(listings); i++) {
        LkValue lazy = js("globalThis.lazy = { a: 1, b: 2, c: 3 }");
        CHECK(lk_lazy_define(ctx, lk_decode(lazy), properties, countof(properties)) == 0);
        if (!holds(listings[i])) {
            printf("     %s\n", listings[i]);
            CHECK(!"a listing");
        }
        CHECK(i > 3 || vm_holder(rt, lk_decode(lazy))->slots[0].state == VM_SLOT_WAITING);
    }
    js("delete globalThis.lazy");
}

static void natives_do_not_see_what_the_program_does(void)
{
    give("$natives", lk_builtins_natives(ctx));
    js("globalThis.structuredClone = 1");
    CHECK(holds("typeof $natives.structuredClone === 'function' && $natives.Blob === Blob && $natives.Bun === Bun"));
    CHECK(holds("$natives.WebSocket.name === 'WebSocket' && $natives.nothing === undefined && !('console' in $natives)"));
    CHECK(holds("shape('Blob', $natives) === '-E-' && Object.getPrototypeOf($natives) === null"));
    CHECK(holds("$natives.requireMap === 'require map' && $natives.processBindingConstants === 'constants'"));
    CHECK(holds("typeof requireMap === 'undefined' && typeof processBindingConstants === 'undefined'"));
    js("delete globalThis.$natives; delete globalThis.structuredClone");
}

static void base64(void)
{
    CHECK(holds("btoa('a') === 'YQ==' && btoa('ab') === 'YWI=' && btoa('abc') === 'YWJj' && btoa('') === '' && btoa(null) === 'bnVsbA=='"));
    CHECK(holds("btoa('\\xff') === '/w==' && btoa('\\u0131\\xff'.slice(1)) === '/w=='"));
    CHECK(holds("btoa('x'.repeat(9000) + 'y'.repeat(9000)).length === 24000"));
    CHECK(holds("(() => { try { btoa('x'.repeat(805306368)) } catch (error) { return error.code === 'ERR_STRING_TOO_LONG'"
                " && error.message === 'Cannot create a string longer than 1073741823 characters' } return false })()"));
    js("btoa('\\u0131')");
    CHECK(threw("InvalidCharacterError"));
    js("btoa()");
    CHECK(threw("TypeError"));
    js("btoa(Symbol())");
    CHECK(threw("TypeError"));
    js("btoa({ toString() { throw new RangeError } })");
    CHECK(threw("RangeError"));
}

static void errors_reported_where_the_stack_is_full(void)
{
    noted("");
    limit_outside_of_reports = rt->stack_limit;
    js("reportError(() => reportError(() => { throw 1 }))");
    char expected[64];
    snprintf(expected, sizeof(expected), "lent(%zu);lent(%zu);", (size_t)VM_STACK_RESERVE / 2, (size_t)VM_STACK_RESERVE / 2);
    CHECK(noted(expected));
    CHECK(rt->stack_limit == limit_outside_of_reports);
}

static void microtasks_and_errors(void)
{
    js("var ran = 0; queueMicrotask(() => ran++)");
    CHECK(holds("ran === 0"));
    JSC__VM__drainMicrotasks(rt);
    CHECK(holds("ran === 1"));
    js("queueMicrotask(1)");
    CHECK(threw("TypeError"));
    js("queueMicrotask()");
    CHECK(threw("TypeError"));
    js("reportError()");
    js("reportError(5)");
    CHECK(noted("report(5)"));
    JSC__JSGlobalObject__handleRejectedPromises(ctx);
    Bun__releaseRejectedPromises(ctx, Bun__holdRejectedPromises(ctx));
    CHECK(noted("report rejections;release 7;"));
}

#ifdef __linux__
static void write_group_file(const char *root, const char *name, const char *text)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (char *slash = path + strlen(root) + 1; (slash = strchr(slash, '/')); slash++) {
        *slash = 0;
        mkdir(path, 0700);
        *slash = '/';
    }
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && !fclose(file));
}

static void reads_the_limits_of_control_groups(void)
{
    static const struct {
        const char *groups;
        const char *files[8];
        long long processors, memory;
    } cases[] = {
        { "0::/\n", { "cpu.max", "200000 100000\n", "memory.max", "1024\n" }, 2, 1024 },
        { "0::/a/b\n", { "a/cpu.max", "100000 100000\n", "a/b/cpu.max", "max 100000\n", "a/memory.max", "2048\n", "a/b/memory.max", "max\n" }, 1, 2048 },
        { "5:cpu,cpuacct:/a\n4:memory:/a\n1:name=systemd:/a\n",
            { "cpu/a/cpu.cfs_quota_us", "300000\n", "cpu/a/cpu.cfs_period_us", "100000\n", "memory/a/memory.limit_in_bytes", "4096\n" }, 3, 4096 },
        { "5:cpu,cpuacct:/a\n4:memory:/a\n0::/a\n",
            { "cpu/a/cpu.cfs_quota_us", "300000\n", "cpu/a/cpu.cfs_period_us", "100000\n", "memory/a/memory.limit_in_bytes", "4096\n" }, 3, 4096 },
        { "3:cpu,cpuacct,memory:/a\n0::/a\n",
            { "cpu/cpu.cfs_quota_us", "50000\n", "cpu/cpu.cfs_period_us", "100000\n", "memory/memory.limit_in_bytes", "512\n" }, 1, 512 },
        { "1:name=systemd:/\n0::/a\n", { "a/cpu.max", "100000 100000\n", "a/memory.max", "8192\n" }, 1, 8192 },
        { "0::/a\n", { "a/cpu.max", "max 100000\n", "a/memory.max", "max\n" }, 0, 0 },
    };
    const char *temporary = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    for (size_t i = 0; i < countof(cases); i++) {
        char root[256], groups[300], command[300];
        snprintf(root, sizeof(root), "%s/lokma-groups-XXXXXX", temporary);
        CHECK(mkdtemp(root));
        for (size_t file = 0; file < countof(cases[i].files) && cases[i].files[file]; file += 2)
            write_group_file(root, cases[i].files[file], cases[i].files[file + 1]);
        write_group_file(root, "groups", cases[i].groups);
        snprintf(groups, sizeof(groups), "%s/groups", root);
        CHECK(vm_lowest_limit(groups, root, "cpu", vm_processor_limit) == cases[i].processors);
        CHECK(vm_lowest_limit(groups, root, "memory", vm_memory_limit) == cases[i].memory);
        snprintf(command, sizeof(command), "rm -r '%s'", root);
        CHECK(!system(command));
    }
    CHECK(lk_ram_size() > 0 && lk_ram_size() <= (size_t)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE));
}
#endif

static void navigator_describes_the_machine(void)
{
    CHECK(holds("navigator.userAgent === 'Bun/1.2.3' && navigator.hardwareConcurrency > 0"));
#if defined(__APPLE__)
    const char *platform = "MacIntel";
#elif defined(__FreeBSD__) && defined(__aarch64__)
    const char *platform = "FreeBSD arm64";
#elif defined(__FreeBSD__)
    const char *platform = "FreeBSD amd64";
#else
    const char *platform = "Linux x86_64";
#endif
    give("platform", lk_own(ctx, JS_NewString(ctx, platform)));
    CHECK(holds("navigator.platform === platform"));
    CHECK(WTF__numberOfProcessorCores() <= sysconf(_SC_NPROCESSORS_ONLN));
    CHECK(holds("Object.keys(navigator).join() === 'userAgent,platform,hardwareConcurrency' && String(navigator) === '[object Navigator]'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(navigator, 'platform').get.name === 'get platform' && Object.getPrototypeOf(navigator) === Object.prototype"));
}

static void crypto_is_what_rust_makes(void)
{
    CHECK(holds("crypto.kind === 'crypto' && crypto === crypto"));
    CHECK(holds("Reflect.ownKeys(Object.getPrototypeOf(crypto)).join() === 'constructor'"));
}

static void objects_of_the_realm_outlive_their_names(void)
{
    js("var before = performance; performance = 1");
    give("found", Zig__GlobalObject__performanceObject(ctx));
    CHECK(holds("found === before && found.kind === 'performance'"));
    js("delete globalThis.before; delete globalThis.found");
}

static void console_calls(void)
{
    calls[0] = 0;
    js("console.log('a', 1); console.warn(); console.error('e'); console.debug(2); console.info(3)");
    CHECK(noted("message(0,0,a,1)message(0,1)message(0,2,e)message(0,3,2)message(0,4,3)"));
    js("console.dir(1, 2); console.dirxml(1); console.trace(1); console.group('g'); console.groupCollapsed(); console.groupEnd(); console.clear(1)");
    CHECK(noted("message(1,0,1,2)message(2,0,1)message(4,0,1)message(5,0,g)message(6,0)message(7,0)message(8,0)"));
    js("console.assert(); console.assert(1, 'no'); console.assert(0, 'yes', 2)");
    CHECK(noted("message(9,2)message(9,2,yes,2)"));
    js("console.table(); console.table(1); console.table([1], ['a']); console.table([1], undefined)");
    CHECK(noted("message(3,0,1)message(3,0,1,a)message(3,0,1,undefined)"));
    js("console.table([], null)");
    CHECK(threw("TypeError"));
    js("console.table([], {})");
    CHECK(threw("TypeError"));
    js("console.count(); console.count(null); console.countReset('x'); console.time(); console.timeLog(); console.timeLog('t', 5, 6); console.timeEnd('')");
    CHECK(noted("count(default)count(null)countReset(x)time(default)timeLog(default,0)timeLog(t,2,5)timeEnd()"));
    js("console.count(Symbol())");
    CHECK(threw("TypeError"));
    js("console.timeLog({ toString() { throw new RangeError } })");
    CHECK(threw("RangeError"));
    js("console.takeHeapSnapshot('x'); console.profile(); console.profileEnd('x'); console.record(1); console.timeStamp()");
    CHECK(noted("snapshot()"));
    js("console.profile(Symbol())");
    CHECK(threw("TypeError"));
    js("console.log(...Array(400).keys())");
    CHECK(noted("message(0,0,0,1,2,3,255)"));
    js("console.log(null)");
    CHECK(threw("TypeError"));
    replaces_console = true;
    js("console.dirxml(...Array(400).keys())");
    CHECK(noted("published 400;message(0,0,true)"));
    replaces_console = false;
}

static void console_is_an_object(void)
{
    CHECK(holds("Object.keys(console).join() === 'debug,error,log,info,warn,clear,dir,dirxml,table,trace,assert,count,countReset,profile,profileEnd,time,timeLog,timeEnd,timeStamp,takeHeapSnapshot,group,groupCollapsed,groupEnd,record,recordEnd,screenshot,write,Console' || Object.keys(console).join()"));
    CHECK(holds("String(console) === '[object console]' && shape(Symbol.toStringTag, console) === '--C' && shape('_stdout', console) === 'W-C'"));
    CHECK(holds("console._stdout === 'the stdout' && console._stderr === undefined && console.write() === 'written'"));
    CHECK(holds("console.Console() && console.Console === console.Console && console[Symbol.asyncIterator].name === 'asyncIterator'"));
    CHECK(holds("console.log.name === 'log' && console.log.length === 0 && Reflect.ownKeys(console).slice(-2).every(key => typeof key === 'symbol')"));
    CHECK(holds("console[Symbol('own')] = 1, (keys => keys.findIndex(key => typeof key === 'symbol') === keys.filter(key => typeof key === 'string').length)(Reflect.ownKeys(console))"));
}

static void custom_inspect_functions(void)
{
    LkValue function = js("(function (depth, options, inspect) { return [this, depth, options, inspect] })");
    LkValue receiver = js("'receiver'");
    calls[0] = 0;
    give("result", JSC__JSValue__callCustomInspectFunction(ctx, function, receiver, 2, 5, false));
    CHECK(noted("load(internal:util/inspect)"));
    CHECK(holds("result[0] == 'receiver' && result[1] === 2 && result[3].name === 'inspect' && result[2].stylize('x') === 'x'"));
    CHECK(holds("Object.keys(result[2]).join() === 'stylize,depth,colors' && result[2].depth === 5 && result[2].colors === false"));
    give("result", JSC__JSValue__callCustomInspectFunction(ctx, function, receiver, 2, 5, true));
    CHECK(holds("result[2].stylize() === 'inspect' && result[2].stylize.name === 'colored' && result[2].colors === true"));
    CHECK(noted(""));
    inspect_function_of_buffer = function;
    give("result", JSC__JSValue__callCustomInspectFunction(ctx, function, receiver, 2, 5, true));
    CHECK(holds("result[3] === undefined && Object.keys(result[2]).length === 0"));
    inspect_function_of_buffer = LK_EMPTY;
    CHECK(JSC__JSValue__callCustomInspectFunction(ctx, js("(() => { throw new RangeError })"), receiver, 0, 0, false) == LK_EMPTY);
    CHECK(threw("RangeError"));
    js("delete globalThis.result");
}

static void modules_become_globals_on_request(void)
{
    calls[0] = 0;
    js("globalThis.fs = 'before'");
    Bun__ExposeNodeModuleGlobals(ctx);
    CHECK(noted(""));
    CHECK(holds("fs.kind === 'node:fs' && sqlite.kind === 'bun:sqlite' && shape('fs') === 'WEC'"));
    CHECK(noted("load(node:fs)load(bun:sqlite)"));
    js("fs = 1");
    CHECK(holds("fs === 1"));
    js("zlib");
    CHECK(threw("InternalError"));
    JSC__JSGlobalObject__addGc(ctx);
    js("gc()");
    CHECK(noted("gc(1,1)"));
    CHECK(holds("shape('gc') === 'W-C'"));
    Bun__preExecutionBootstrap(ctx);
    Bun__loadNodeWorkerThreadsModule(ctx);
    CHECK(noted("load(internal:process/pre_execution)load(node:worker_threads)"));
    modules_fail = true;
    Bun__preExecutionBootstrap(ctx);
    CHECK(noted("load(internal:process/pre_execution)report(TypeError: the module failed)"));
    Bun__loadNodeWorkerThreadsModule(ctx);
    CHECK(threw("TypeError"));
    modules_fail = false;
}

static LkValue repl_evaluate(const char *source, LkValue *exception)
{
    return Bun__REPL__evaluate(ctx, (const unsigned char *)source, strlen(source), (const unsigned char *)"[eval]", 6, exception);
}

static void the_repl_evaluates_completes_and_reads(void)
{
    LkValue exception = LK_UNDEFINED;
    give("result", repl_evaluate("var replVariable = 40; let replLexical = 2; replVariable + replLexical", &exception));
    CHECK(exception == LK_UNDEFINED && holds("result === 42"));
    give("result", repl_evaluate("replVariable + replLexical + 1", &exception));
    CHECK(exception == LK_UNDEFINED && holds("result === 43"));
    give("result", repl_evaluate("throw new RangeError('typed')", &exception));
    give("thrown", exception);
    CHECK(holds("result === undefined && thrown instanceof RangeError && _error === thrown"));
    exception = LK_UNDEFINED;
    give("result", repl_evaluate("(", &exception));
    give("thrown", exception);
    CHECK(holds("result === undefined && thrown instanceof SyntaxError"));
    exception = LK_UNDEFINED;
    give("result", Bun__REPL__evaluate(ctx, (const unsigned char *)"new Error().stack", 17, (const unsigned char *)"", 0, &exception));
    CHECK(holds("result.includes('[repl]')"));

    LkValue object = js("(() => { const object = Object.create({ inherited: 1, alphaBelow: 2 }); object.alpha = 1; object['\u00e9t\u00e9'] = 2;"
        " Object.defineProperty(object, 'alphaHidden', { value: 3 }); object[Symbol('alphaSymbol')] = 4; return object })()");
    give("result", Bun__REPL__getCompletions(ctx, object, (const unsigned char *)"alpha", 5));
    CHECK(holds("result.join() === 'alpha,alphaHidden,alphaBelow'"));
    give("result", Bun__REPL__getCompletions(ctx, object, (const unsigned char *)"\xc3\xa9", 2));
    CHECK(holds("result.join() === '\u00e9t\u00e9'"));
    give("result", Bun__REPL__getCompletions(ctx, LK_UNDEFINED, (const unsigned char *)"replVar", 7));
    CHECK(holds("result.join() === 'replVariable'"));
    give("result", Bun__REPL__getCompletions(ctx, js("new Uint8Array(1 << 24)"), (const unsigned char *)"", 0));
    CHECK(holds("result.includes('subarray') && !result.includes('0') && result.length < 200"));
    give("result", Bun__REPL__getCompletions(ctx, js("'text'"), (const unsigned char *)"toUpper", 7));
    CHECK(holds("result.join() === 'toUpperCase'"));
    give("result", Bun__REPL__getCompletions(ctx, js("new Proxy({ proxied: 1 }, {})"), (const unsigned char *)"prox", 4));
    CHECK(holds("result.join() === 'proxied'"));
    give("result", Bun__REPL__getCompletions(ctx, js("new Proxy({}, { ownKeys() { throw new Error('keys') } })"), (const unsigned char *)"", 0));
    CHECK(holds("result === undefined"));

    give("result", Bun__REPL__getProperty(ctx, js("({ get value() { return 5 } })"), (const unsigned char *)"value", 5));
    CHECK(holds("result === 5"));
    give("result", Bun__REPL__getProperty(ctx, js("'text'"), (const unsigned char *)"length", 6));
    CHECK(holds("result === 4"));
    give("result", Bun__REPL__getProperty(ctx, js("({ get value() { throw 1 } })"), (const unsigned char *)"value", 5));
    CHECK(holds("result === undefined"));
    CHECK(Bun__REPL__getProperty(ctx, LK_NULL, (const unsigned char *)"value", 5) == LK_UNDEFINED);
    js("Object.defineProperty(String.prototype, 'kindOfThis', { configurable: true, get() { 'use strict'; return typeof this } })");
    give("result", Bun__REPL__getProperty(ctx, js("'text'"), (const unsigned char *)"kindOfThis", 10));
    CHECK(holds("result === 'object'"));
    js("delete String.prototype.kindOfThis");

    Bun__REPL__setupGlobalRequire(ctx, (const unsigned char *)"/work", 5);
    CHECK(holds("replDirname === '/work' && replFilename === '/work/[repl]'"));
    js("delete globalThis.result; delete globalThis.thrown; delete globalThis._error; delete globalThis.replFilename; delete globalThis.replDirname");
}

static LkValue is_entered(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(JSC__VM__isEntered(ctx->rt) && !JSC__VM__shrinkFootprintNow(ctx->rt));
}

static void the_engine_knows_whether_script_runs(void)
{
    CHECK(!JSC__VM__isEntered(rt) && !JSC__VM__executionForbidden(rt));
    lk_forbid_execution(rt);
    CHECK(JSC__VM__executionForbidden(rt));
    vm_runtime(rt)->forbids_execution = false;
    give("isEntered", lk_own(ctx, lk_new_host_function(ctx, "isEntered", 0, is_entered, false)));
    CHECK(holds("isEntered()"));
    js("delete globalThis.isEntered; var ran = false; Promise.resolve().then(() => ran = true)");
    JSC__VM__getAPILock(rt);
    JSC__VM__getAPILock(rt);
    JSC__VM__releaseAPILock(rt);
    CHECK(holds("!ran"));
    JSC__VM__releaseAPILock(rt);
    CHECK(holds("ran"));
}

static void make_cycle(void)
{
    size_t mark = lk_scope_open(runtime);
    js("(() => { const made = {}; made.itself = made; globalThis.weak = new WeakRef(made) })()");
    lk_scope_close(runtime, mark);
    JSC__VM__releaseWeakRefs(rt);
}

static void a_target_stays_until_the_turn_ends(void)
{
    size_t mark = lk_scope_open(runtime);
    js("weak = new WeakRef({}); 0");
    lk_scope_close(runtime, mark);
    CHECK(holds("typeof weak.deref() === 'object' && weak.deref() === weak.deref()"));
    JSC__VM__releaseWeakRefs(rt);
    CHECK(holds("weak.deref() === undefined"));
    size_t blocks = rt->malloc_state.malloc_count, handles = runtime->length;
    uint32_t depth = runtime->depth;
    JSC__VM__releaseWeakRefs(rt);
    CHECK(rt->malloc_state.malloc_count == blocks && runtime->length == handles && runtime->depth == depth);
    mark = lk_scope_open(runtime);
    js("var target = {}; weak = new WeakRef(target); 0");
    lk_scope_close(runtime, mark);
    JSC__VM__releaseWeakRefs(rt);
    js("weak.deref(); target = undefined; 0");
    CHECK(holds("weak.deref() !== undefined"));
    JSC__VM__runGC(rt, true);
    CHECK(holds("weak.deref() === undefined"));
    CHECK(holds("WeakRef.name === 'WeakRef' && WeakRef.length === 1 && WeakRef.prototype.deref.name === 'deref'"));
    js("new WeakRef(1)");
    CHECK(threw("TypeError"));
    js("WeakRef({})");
    CHECK(threw("TypeError"));
    js("WeakRef.prototype.deref.call({})");
    CHECK(threw("TypeError"));
}

static void memory_is_collected(void)
{
    make_cycle();
    size_t size = JSC__VM__runGC(rt, true);
    CHECK(holds("weak.deref() === undefined"));
    CHECK(size > 0 && JSC__VM__heapSize(rt) >= size && JSC__VM__heapCapacity(rt) >= size);
    make_cycle();
    JSC__VM__collectAsync(rt, true);
    CHECK(holds("weak.deref() === undefined"));
    make_cycle();
    JSC__VM__collectAsyncIdle(rt);
    CHECK(holds("weak.deref() === undefined"));
    make_cycle();
    JSC__VM__shrinkFootprint(rt);
    CHECK(holds("weak.deref() === undefined"));
}

static void a_request_for_a_small_collection_gets_one(void)
{
    JSC__VM__runGC(rt, true);
    make_cycle();
    JSC__VM__collectAsync(rt, false);
    CHECK(holds("weak.deref() === undefined"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(vm_runtime(rt)->small_collections == 1);
    size_t threshold = JS_GetGCThreshold(rt);
    for (int i = 1; i < VM_SMALL_COLLECTIONS; i++)
        JSC__VM__collectAsync(rt, false);
    CHECK(vm_runtime(rt)->small_collections == VM_SMALL_COLLECTIONS && JS_GetGCThreshold(rt) == threshold);
    JSC__VM__reportExtraMemory(rt, 1000);
    size_t extra = vm_runtime(rt)->extra;
    threshold = JS_GetGCThreshold(rt);
    for (int i = 0; i < 3 * VM_SMALL_COLLECTIONS; i++) {
        make_cycle();
        JSC__VM__collectAsync(rt, false);
        CHECK(holds("weak.deref() === undefined"));
    }
    CHECK(vm_runtime(rt)->small_collections == VM_SMALL_COLLECTIONS && vm_runtime(rt)->extra == extra && extra >= 1000);
    CHECK(JS_GetGCThreshold(rt) == threshold);
    JSC__VM__reportExtraMemory(rt, VM_CYCLE_MINIMUM * 2);
    CHECK(vm_runtime(rt)->small_collections == 0);
#endif
    vm_runtime(rt)->patience = 0;
}

static JSValue ask_for_a_small_collection(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSC__VM__collectAsync(rt, false);
    return JS_NewInt32(ctx, vm_runtime(rt)->small_collections);
}

/// When it is the turn of a full one, whoever asks from a script gets it, and the timer, which never does, one more small one.
static void a_script_that_asks_gets_the_full_one(void)
{
#ifndef FORCE_GC_AT_MALLOC
    JSC__VM__runGC(rt, true);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ask", JS_NewCFunction(ctx, ask_for_a_small_collection, "ask", 0));
    JS_FreeValue(ctx, global);
    for (int i = 0; i < 2 * VM_SMALL_COLLECTIONS; i++)
        JSC__VM__collectAsync(rt, false);
    CHECK(vm_runtime(rt)->small_collections == VM_SMALL_COLLECTIONS);
    CHECK(holds("ask() === 0 && ask() === 1 && delete globalThis.ask"));
    JSC__VM__runGC(rt, true);
#endif
}

/// Before its first full collection a program gets no small ones. The timer brings that one, but not where an executable has asked for more room first.
static void the_first_request_of_the_timer_brings_a_full_one(void)
{
#ifndef FORCE_GC_AT_MALLOC
    JSC__VM__runGC(rt, true);
    rt->young_threshold = SIZE_MAX;
    make_cycle();
    JSC__VM__collectAsync(rt, false);
    CHECK(holds("weak.deref() === undefined"));
    CHECK(rt->young_threshold != SIZE_MAX && vm_runtime(rt)->small_collections == 0);
    make_cycle();
    JSC__VM__collectAsync(rt, false);
    CHECK(holds("weak.deref() === undefined") && vm_runtime(rt)->small_collections == 1);

    JSC__VM__runGC(rt, true);
    rt->young_threshold = SIZE_MAX;
    JSC__Heap__setInitialAllocationBudget(rt, (size_t)64 << 20);
    make_cycle();
    size_t threshold = JS_GetGCThreshold(rt);
    JSC__VM__collectAsync(rt, false);
    CHECK(rt->young_threshold == SIZE_MAX && JS_GetGCThreshold(rt) == threshold);
    CHECK(holds("weak.deref() !== undefined"));
    JSC__VM__releaseWeakRefs(rt);
    JSC__VM__runGC(rt, true);
    CHECK(holds("weak.deref() === undefined"));
#endif
}

/// The engine gives a small heap a small step. A collection of the glue gives the heap 8 MB of room, and with it the large step, for the very next small one.
static void a_collection_of_the_glue_sets_the_step(void)
{
    vm_collect(rt);
    js_collect_all(rt);
    CHECK(rt->young_step < JS_YOUNG_STEP);
    rt->young_rest = 0;
    vm_collect(rt);
    CHECK(vm_runtime(rt)->allowance >= 2 * JS_YOUNG_STEP && rt->young_step == JS_YOUNG_STEP);
    CHECK(rt->young_threshold == vm_runtime(rt)->used_after_collection + JS_YOUNG_STEP);
}

static void native_memory_counts(void)
{
    JSC__VM__runGC(rt, true);
    CHECK(vm_current_cycle(rt)->extra == 0);
    size_t external = JSC__VM__extraMemorySize(rt);
    CHECK(holds("(globalThis.held = [new ArrayBuffer(1000), new Uint8Array(24)], true)") && JSC__VM__extraMemorySize(rt) == external + 1024);
    JSC__VM__runGC(rt, true);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 1024);
    CHECK(holds("(globalThis.held = undefined, true)") && JSC__VM__extraMemorySize(rt) == external);
    JSC__VM__runGC(rt, true);
    CHECK(vm_current_cycle(rt)->extra == 0);
    size_t threshold = JS_GetGCThreshold(rt);
    size_t size = JSC__VM__heapSize(rt);
    JSC__VM__reportExtraMemory(rt, 1000);
    JSC__VM__reportExtraMemoryAllocated(rt, LK_UNDEFINED, 24);
    CHECK(vm_current_cycle(rt)->extra == 1024 && JSC__VM__heapSize(rt) == size + 1024 && JSC__VM__blockBytesAllocated(rt) == size + 1024);
    CHECK(JS_GetGCThreshold(rt) == threshold - 1024);
    make_cycle();
    JSC__VM__reportExtraMemory(rt, 64u << 20);
    CHECK(holds("weak.deref() === undefined"));
    CHECK(vm_current_cycle(rt)->extra == 0 && vm_runtime(rt)->patience == 1);
    JSC__VM__reportExtraMemory(rt, VM_CYCLE_MINIMUM + 1000);
    CHECK(vm_current_cycle(rt)->extra > 0);
    JSC__VM__reportExtraMemory(rt, SIZE_MAX);
    CHECK(vm_current_cycle(rt)->extra == 0 && vm_runtime(rt)->patience == 2);
}

static void the_heap_size_has_the_external_memory_once(void)
{
    static uint8_t foreign[4096];
    static JSClassID instance_class;
    JS_NewClassID(rt, &instance_class);
    JS_NewClass(rt, instance_class, &(JSClassDef){ .class_name = "Measured" });
    JSC__VM__runGC(rt, true);
    size_t outside = lk_vm_heap_size(rt) - vm_used(rt), external = JSC__VM__extraMemorySize(rt);
    js("globalThis.ofEngine = new ArrayBuffer(1 << 20); 0");
    CHECK(lk_vm_heap_size(rt) - vm_used(rt) == outside && JSC__VM__extraMemorySize(rt) == external + (1 << 20));
    js("globalThis.shared = new SharedArrayBuffer(512); 0");
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue instance = JS_NewObjectClass(ctx, instance_class);
    measured_instance = JS_VALUE_GET_OBJ(instance);
    LkInstance measured = { .wrapper = lk_peek(instance) };
    list_add_tail(&measured.reporting, &lk_runtime_of(rt)->reporting);
    JS_SetPropertyStr(ctx, global, "instance", instance);
    JS_SetPropertyStr(ctx, global, "foreign", JS_NewArrayBuffer(ctx, foreign, sizeof(foreign), 0, NULL, NULL, false));
    JS_FreeValue(ctx, global);
    size_t added = 512 + 1000 + sizeof(foreign);
    CHECK(lk_vm_heap_size(rt) - vm_used(rt) == outside + added);
    CHECK(JSC__VM__extraMemorySize(rt) == external + (1 << 20) + added);
    CHECK(lk_vm_heap_size(rt) >= JSC__VM__extraMemorySize(rt));
    JSC__VM__runGC(rt, true);
    CHECK(lk_vm_heap_size(rt) - vm_used(rt) == outside + added);
    CHECK(lk_vm_heap_size(rt) >= JSC__VM__extraMemorySize(rt));
    measured_instance = NULL;
    list_del(&measured.reporting);
    js("delete globalThis.ofEngine; delete globalThis.shared; delete globalThis.instance; delete globalThis.foreign");
    CHECK(lk_vm_heap_size(rt) - vm_used(rt) == outside);
}

static void the_first_cycle_can_be_given_a_budget(void)
{
    vm_collect(rt);
    size_t before = vm_current_cycle(rt)->allowance;
    JSC__Heap__setInitialAllocationBudget(rt, before + (64u << 20));
    CHECK(vm_current_cycle(rt)->allowance == before + (64u << 20));
    CHECK(rt->malloc_gc_threshold == vm_runtime(rt)->used_after_collection + vm_runtime(rt)->allowance);
    JSC__Heap__setInitialAllocationBudget(rt, 1);
    CHECK(vm_current_cycle(rt)->allowance == before + (64u << 20));
    vm_collect(rt);
    CHECK(vm_current_cycle(rt)->allowance < before + (64u << 20));
}

static void the_translation_of_the_jit_can_be_put_off(void)
{
#ifdef LOKMA_JIT
    uint32_t calls = t2_calls_before;
    JSC__VM__setStartupJITDeferralScale(rt, 10);
    CHECK(t2_calls_before == calls * 10);
    JSC__VM__setStartupJITDeferralScale(rt, 10);
    CHECK(t2_calls_before == calls * 10);
    JSC__VM__setStartupJITDeferralScale(rt, 1e300);
    CHECK(t2_calls_before == UINT32_MAX / 2);
    JSC__VM__setStartupJITDeferralScale(rt, 1);
    CHECK(t2_calls_before == calls);
#else
    JSC__VM__setStartupJITDeferralScale(rt, 10);
    CHECK(t2_calls_before == 0);
#endif
}

static void the_pool_gives_its_memory_back(void)
{
    size_t mark = lk_scope_open(runtime);
    for (int i = 0; i < 5000; i++)
        lk_own(ctx, JS_NewObject(ctx));
    lk_scope_close(runtime, mark);
    CHECK(runtime->capacity >= 5000);
    CHECK(JSC__VM__shrinkFootprintNow(rt) && runtime->capacity == 256);
    CHECK(holds("[1, 2, 3].map(x => ({ x })).length === 3"));
}

static bool asked_while_dead;
static bool asked_while_ending;
static LkValue its_handle;

static void asks_at_its_end(void *native)
{
    asked_while_ending = JSC__JSValue__isLiveCell(its_handle);
}

static LkValue drops_it(JSContext *ctx, LkCallFrame *frame)
{
    js("held = undefined");
    asked_while_dead = JSC__JSValue__isLiveCell(its_handle);
    return LK_UNDEFINED;
}

static void a_dead_object_is_not_live(void)
{
    const LkClass *thing = lk_class_register(rt, "Thing", 0, asks_at_its_end);
    size_t mark = lk_scope_open(runtime);
    JSValue instance = lk_instance_create(ctx, thing, JS_NULL, NULL);
    its_handle = lk_peek(instance);
    give("held", lk_own(ctx, instance));
    give("dropsIt", lk_own(ctx, lk_new_host_function(ctx, "dropsIt", 0, drops_it, false)));
    CHECK(JSC__JSValue__isLiveCell(its_handle) && !JSC__JSValue__isLiveCell(LK_TRUE) && !JSC__JSValue__isLiveCell(js("1.5")));
    lk_scope_close(runtime, mark);
    asked_while_dead = asked_while_ending = true;
    js("dropsIt()");
    CHECK(!asked_while_dead && !asked_while_ending);
    js("delete globalThis.held; delete globalThis.dropsIt");
}

static void buffers_that_can_shrink(void)
{
    CHECK(!JSC__JSValue__canBeFreedWhilePinned(js("new ArrayBuffer(8)")) && !JSC__JSValue__canBeFreedWhilePinned(js("({})")));
    CHECK(JSC__JSValue__canBeFreedWhilePinned(js("new ArrayBuffer(8, { maxByteLength: 16 })")));
    CHECK(JSC__JSValue__canBeFreedWhilePinned(js("new Uint8Array(new ArrayBuffer(8, { maxByteLength: 16 }))")));
    CHECK(JSC__JSValue__canBeFreedWhilePinned(js("new DataView(new ArrayBuffer(8, { maxByteLength: 16 }))")));
    CHECK(!JSC__JSValue__canBeFreedWhilePinned(js("new SharedArrayBuffer(8)")));
    CHECK(!JSC__JSValue__canBeFreedWhilePinned(LK_TRUE) && !JSC__JSValue__canBeFreedWhilePinned(js("'text'")));
}

static void realms_are_found(void)
{
    LkValue global = js("globalThis");
    CHECK(Zig__GlobalObject__fromValue(global) == ctx && !Zig__GlobalObject__fromValue(js("({})")) && !Zig__GlobalObject__fromValue(LK_NULL));
    CHECK(Zig__GlobalObject__fromReceiver(ctx, LK_UNDEFINED) == ctx && Zig__GlobalObject__fromReceiver(ctx, global) == ctx);
    CHECK(!Zig__GlobalObject__fromReceiver(ctx, LK_TRUE));
    CHECK(Zig__GlobalObject__globalScope(ctx) == LK_EMPTY);
    LkValue scope = js("({ scope: true })");
    Zig__GlobalObject__setGlobalScope(ctx, scope);
    JSContext *other = lk_context_create(rt, NULL);
    CHECK(Zig__GlobalObject__globalScope(other) == scope && lk_realm_default(other) == ctx);
    CHECK(!Zig__GlobalObject__fromValue(lk_peek(other->global_obj)) && !Zig__GlobalObject__fromReceiver(other, LK_UNDEFINED));
    CHECK(Bun__Bindgen__DomContextNative__ofRealm(other) == Bun__Bindgen__DomContextNative__ofRealm(ctx));
    Zig__GlobalObject__setGlobalScope(ctx, js("({})"));
    CHECK(Zig__GlobalObject__globalScope(ctx) != scope);
    lk_context_destroy(other);
    double now = JSC__JSGlobalObject__jsDateNow(ctx);
    give("now", lk_own(ctx, JS_NewFloat64(ctx, now)));
    CHECK(holds("Date.now() - now < 60000 && Date.now() >= now && Number.isInteger(now)"));
}

static void reloading_forgets_modules(void)
{
    calls[0] = 0;
    make_cycle();
    JSC__JSGlobalObject__reload(ctx);
    JSC__JSGlobalObject__reload(ctx);
    CHECK(noted("clear modules;let go;clear modules;let go;"));
    CHECK(holds("weak.deref() === undefined"));
    clearing_fails = true;
    JSC__JSGlobalObject__reload(ctx);
    CHECK(threw("TypeError"));
    clearing_fails = false;
    calls[0] = 0;
}

static void each_test_file_gets_a_realm(void)
{
    const DomContext *dom = Bun__Bindgen__DomContextNative__ofRealm(ctx);
    size_t mark = lk_scope_open(runtime);
    js("var leftover = 1; var ran = 0; Promise.resolve().then(() => ran++)");
    JSContext *derived = lk_context_create(rt, NULL);
    JSContext *unrelated = lk_context_create(rt, NULL);
    lk_realm_derive(derived, ctx);
    Zig__GlobalObject__stopActiveDOMObjectsForTestIsolation(ctx);
    CHECK(dom->is_stopped);
    Zig__GlobalObject__retireForTestIsolation(ctx);
    CHECK(lk_realm_is_retired(ctx) && lk_realm_is_retired(derived) && !lk_realm_is_retired(unrelated));
    lk_run_jobs(rt);
    CHECK(holds("ran === 0"));
    lk_context_destroy(derived);
    lk_context_destroy(unrelated);
    lk_scope_close(runtime, mark);
    JSContext *old = ctx;
    calls[0] = 0;
    ctx = Zig__GlobalObject__createForTestIsolation(old);
    CHECK(noted("json;error;module;env;clear plugins;clear modules;addons;"));
    CHECK(ctx != old && default_global == ctx && !lk_realm_is_retired(ctx));
    JSC__VM__releaseWeakRefs(rt);
    const DomContext *next = Bun__Bindgen__DomContextNative__ofRealm(ctx);
    CHECK(next->identifier == 1 && next->realm == ctx);
    collect();
    CHECK(dom_contexts == 1);
    CHECK(holds("typeof leftover === 'undefined' && Bun.kind === 'Bun'"));
}

static int import_nothing(JSContext *context, JSValueConst function, JSValueConst referrer, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions, void *opaque)
{
    return 0;
}

static void a_shadow_realm_is_a_realm_of_its_own(void)
{
    CHECK(holds("Object.getOwnPropertyNames(globalThis).includes('ShadowRealm') && !Object.keys(globalThis).includes('ShadowRealm')"));
    JS_SetImportCallFunc(rt, import_nothing, NULL);
    int contexts = dom_contexts;
    calls[0] = 0;
    JSContext *shadow = lk_realm_create_shadow(ctx);
    CHECK(shadow && shadow != ctx && noted("json;error;module;"));
    CHECK(rt->import_call == import_nothing && default_global == ctx && vm_runtime(rt)->realm == ctx);
    CHECK(lk_realm_default(shadow) == shadow && vm_realm(shadow)->derived_from == vm_realm(ctx)->serial);
    const DomContext *dom = Bun__Bindgen__DomContextNative__ofRealm(shadow);
    CHECK(dom->realm == shadow && dom->identifier >= 100 && dom_contexts == contexts + 1);
    JSContext *nested = lk_realm_create_shadow(shadow);
    CHECK(nested && vm_realm(nested)->derived_from == vm_realm(ctx)->serial);
    JSValue own = JS_Eval(shadow, "typeof Bun === 'object' && typeof Blob === 'function' && global === globalThis", 74, "shadow.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsBool(own) && JS_VALUE_GET_BOOL(own));
    JS_FreeValue(shadow, own);
    JSContext *context = lk_context_create(rt, NULL);
    lk_realm_derive(context, shadow);
    CHECK(vm_realm(context)->derived_from == vm_realm(ctx)->serial);
    lk_context_destroy(context);
    json_fails = true;
    CHECK(!lk_realm_create_shadow(ctx) && threw("TypeError"));
    json_fails = false;
    CHECK(rt->import_call == import_nothing && default_global == ctx && vm_runtime(rt)->realm == ctx);
    calls[0] = 0;
    JSContext *plain = lk_context_create(rt, lk_context(ctx)->bun_vm);
    CHECK(!lk_realm_create_shadow(plain) && noted("shadow of a context;") && threw("TypeError"));
    lk_context_destroy(plain);
    lk_context_destroy(nested);
    lk_context_destroy(shadow);
    collect();
    CHECK(dom_contexts == contexts);
    JS_SetImportCallFunc(rt, NULL, NULL);
}

static void one_realm_lasts_through_the_test_files(void)
{
    JSContext *first = ctx;
    JS_SetImportCallFunc(rt, import_nothing, NULL);
    JSContext *lasting = lk_realm_lasting(ctx);
    CHECK(rt->import_call == import_nothing);
    JS_SetImportCallFunc(rt, NULL, NULL);
    CHECK(lasting != ctx && default_global == ctx && vm_runtime(rt)->realm == ctx && lk_realm_lasting(ctx) == lasting);
    CHECK(lk_realm_default(lasting) == lasting && dom_contexts == 2);
    ctx = Zig__GlobalObject__createForTestIsolation(first);
    Zig__GlobalObject__retireForTestIsolation(ctx);
    CHECK(lk_realm_lasting(ctx) == lasting && !lk_realm_is_retired(lasting) && default_global == ctx);
    lk_context(ctx)->is_retired = false;
    collect();
    CHECK(dom_contexts == 2);
    calls[0] = 0;
}

static void the_realm_shuts_down(void)
{
    const DomContext *dom = Bun__Bindgen__DomContextNative__ofRealm(ctx);
    const DomContext *lasting = vm_realm(lk_realm_lasting(ctx))->dom_context;
    CHECK(!lasting->is_terminating && !lasting->is_stopped);
    calls[0] = 0;
    js("var ran = 0; Promise.resolve().then(() => ran++)");
    Zig__GlobalObject__prepareForDestruction(ctx);
    CHECK(dom->is_terminating && dom->is_stopped && !JS_IsJobPending(rt));
    CHECK(lasting->is_terminating && lasting->is_stopped);
    clearing_fails = true;
    Zig__GlobalObject__forbidExecution(ctx);
    clearing_fails = false;
    CHECK(noted("clear modules;terminate()"));
    CHECK(JSC__VM__executionForbidden(rt) && !JS_HasException(ctx));
}

static void start(int32_t context_id, bool mini_mode, bool eval_mode)
{
    ctx = Zig__GlobalObject__create(context_id, mini_mode, eval_mode, 0);
    rt = ctx->rt;
    runtime = lk_runtime_of(rt);
}

static _Atomic int natives_finalized;

static void count_native(void *native)
{
    natives_finalized++;
}

static LkValue exits(JSContext *ctx, LkCallFrame *frame)
{
    Zig__GlobalObject__destructOnExit(ctx);
    pthread_exit(NULL);
}

static size_t touched_pages_of_stack(void)
{
#ifdef __linux__
    size_t page = sysconf(_SC_PAGESIZE);
    uintptr_t lowest = ((uintptr_t)Bun__StackCheck__getMaxStack() + page - 1) & ~(page - 1);
    size_t count = ((uintptr_t)__builtin_frame_address(0) - (VM_STACK_KEPT + (1u << 20)) - lowest) / page, touched = 0;
    unsigned char *pages = malloc(count);
    CHECK(mincore((void *)lowest, count * page, pages) == 0);
    for (size_t i = 0; i < count; i++)
        touched += pages[i] & 1;
    free(pages);
    return touched;
#else
    return 0;
#endif
}

static void *a_worker(void *argument)
{
    start(7, true, true);
    CHECK(((const DomContext *)Bun__Bindgen__DomContextNative__ofRealm(ctx))->identifier == 7);
    CHECK(!lk_realm_is_for_eval(ctx) && vm_runtime(rt)->allowance == VM_CYCLE_MINIMUM_SMALL);
    size_t mark = lk_scope_open(runtime);
    js("globalThis.itself = globalThis; onmessage = () => itself; var deepest = 0; (function deeper() { deepest++; deeper() })()");
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(holds("deepest > 1000"));
    CHECK(rt->stack_size > 60u << 20 && rt->stack_size < 64u << 20);
#ifdef __linux__
    CHECK(touched_pages_of_stack() > 1000);
    uintptr_t measured = rt->stack_top;
    rt->stack_top = (uintptr_t)Bun__StackCheck__getMaxStack();
    JSC__VM__runGC(rt, true);
    CHECK(touched_pages_of_stack() > 1000);
    rt->stack_top = measured;
    size_t page = sysconf(_SC_PAGESIZE);
    void *gap = (void *)((((uintptr_t)Bun__StackCheck__getMaxStack() + page - 1) & ~(page - 1)) + page);
    CHECK(munmap(gap, page) == 0);
    JSC__VM__runGC(rt, true);
    CHECK(mmap(gap, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == gap);
    CHECK(touched_pages_of_stack() > 1000);
#endif
    JSC__VM__runGC(rt, true);
    CHECK(touched_pages_of_stack() == 0);
    CHECK(holds("Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 1) === 'timed-out'"));
    js("onmessage = null");
    lk_scope_close(runtime, mark);
    WebWorker__teardownJSCVM(ctx);
    return NULL;
}

static void *an_evaluation(void *argument)
{
    start(1, false, true);
    CHECK(lk_realm_is_for_eval(ctx));
    calls[0] = 0;
    size_t mark = lk_scope_open(runtime);
    give("exits", lk_own(ctx, lk_new_host_function(ctx, "exits", 0, exits, false)));
    const LkClass *thing = lk_class_register(rt, "Thing", 1, count_native);
    JSValue instance = lk_instance_create(ctx, thing, JS_NULL, NULL);
    lk_instance_set_slot(runtime, lk_instance_of(instance, thing), 0, js_dup(instance));
    give("held", lk_own(ctx, instance));
    js("(function outer(mine) { onmessage = outer; exits(mine); return mine })(held)");
    lk_scope_close(runtime, mark);
    CHECK(!"process.exit() came back");
    return NULL;
}

static void run_on_a_thread(void *(*body)(void *))
{
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 64u << 20);
    int created = pthread_create(&thread, &attributes, body, NULL);
    int joined = created ? created : pthread_join(thread, NULL);
    CHECK(created == 0 && joined == 0);
    pthread_attr_destroy(&attributes);
}

static int invalid;

static void note_invalid(VmText entry)
{
    invalid += entry.length;
}

static void unowned_memory_is_external_until_a_collection(void)
{
    JSC__VM__runGC(rt, true);
    size_t external = JSC__VM__extraMemorySize(rt), outside = lk_vm_heap_size(rt) - vm_used(rt);
    JSC__VM__deprecatedReportExtraMemory(rt, 4096);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 4096);
    CHECK(lk_vm_heap_size(rt) - vm_used(rt) == outside + 4096);
    JSC__VM__reportExtraMemory(rt, 4096);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 4096);
    JSC__VM__runGC(rt, true);
    CHECK(JSC__VM__extraMemorySize(rt) == external);
}

/// What a request holds is external as long as it lasts, whatever is collected meanwhile, and gone when it ends. The next collection comes as if it were still there.
static void a_request_is_external_until_it_ends(void)
{
    JSC__VM__runGC(rt, true);
    size_t external = JSC__VM__extraMemorySize(rt), outside = lk_vm_heap_size(rt) - vm_used(rt), threshold = JS_GetGCThreshold(rt) - (4096 >> vm_runtime(rt)->patience);
    CHECK(JSC__VM__heapSize(rt) == vm_used(rt));
    lk_vm_request_begins(rt, 4096);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 4096 && lk_vm_heap_size(rt) - vm_used(rt) == outside + 4096);
    CHECK(JSC__VM__heapSize(rt) == vm_used(rt) + 4096 && JS_GetGCThreshold(rt) == threshold);
    lk_vm_request_ends(rt, 4096);
    CHECK(JSC__VM__extraMemorySize(rt) == external && lk_vm_heap_size(rt) - vm_used(rt) == outside && JSC__VM__heapSize(rt) == vm_used(rt));
    CHECK(JSC__VM__blockBytesAllocated(rt) == vm_used(rt) + 4096 && JS_GetGCThreshold(rt) == threshold);

    lk_vm_request_begins(rt, 4096);
    JSC__VM__runGC(rt, true);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 4096);
    lk_vm_request_begins(rt, 1000);
    lk_vm_request_ends(rt, 4096);
    CHECK(JSC__VM__extraMemorySize(rt) == external + 1000 && JSC__VM__heapSize(rt) == vm_used(rt));
    lk_vm_request_ends(rt, 1000);
    CHECK(JSC__VM__extraMemorySize(rt) == external && JSC__VM__heapSize(rt) == vm_used(rt));

    for (int i = 0; i < 1000000; i++) {
        lk_vm_request_begins(rt, 496);
        lk_vm_request_ends(rt, 496);
    }
    CHECK(JSC__VM__extraMemorySize(rt) == external && JSC__VM__heapSize(rt) == vm_used(rt));
    JSC__VM__runGC(rt, true);
}

static void options_come_from_the_environment(void)
{
    static const char *const none[] = { "PATH=/bin", "BUN_JSC_useJIT=0", "BUN_JSC_useGC=false", "BUN_JSC_maxPerThreadStackUsage=1048576" };
    JSCInitialize(none, countof(none), note_invalid, false, false, false, false, false, false);
    CHECK(invalid == 0 && vm_option_keeps_garbage && vm_option_stack_usage == 1048576);
    start(1, false, false);
    CHECK(rt->stack_size == 1048576);
    size_t mark = lk_scope_open(runtime);
    make_cycle();
    JSC__VM__runGC(rt, true);
#ifndef FORCE_GC_AT_MALLOC
    CHECK(holds("weak.deref() !== undefined"));
#endif
    lk_scope_close(runtime, mark);
    WebWorker__teardownJSCVM(ctx);
    static const char *const wrong[] = { "BUN_JSC_useGC=maybe", "BUN_JSC_maxPerThreadStackUsage=1x", "BUN_JSC_maxPerThreadStackUsage=-1" };
    JSCInitialize(wrong, countof(wrong), note_invalid, false, false, false, false, false, false);
    CHECK(invalid == strlen(wrong[0]) + strlen(wrong[1]) + strlen(wrong[2]));
    static const char *const usual[] = { "BUN_JSC_useGC=1", "BUN_JSC_maxPerThreadStackUsage=0" };
    JSCInitialize(usual, countof(usual), note_invalid, false, false, false, false, false, false);
    CHECK(!vm_option_keeps_garbage && vm_option_stack_usage == 0);
    static const char *const sampling[] = { "BUN_JSC_useSamplingProfiler=1", "BUN_JSC_samplingProfilerPath=some/where", "BUN_JSC_sampleInterval=250" };
    invalid = 0;
    static const char *const framed[] = { "BUN_JSC_useTailCalls=1", "BUN_JSC_useTailCalls=0", "BUN_JSC_useTailCalls=no?" };
    JSCInitialize(framed, countof(framed), note_invalid, false, false, false, false, false, false);
    CHECK(tail_frames_kept == 1 && invalid == strlen(framed[2]));
    invalid = 0;
    JSCInitialize(sampling, countof(sampling), note_invalid, false, false, false, false, false, false);
    CHECK(!invalid && vm_option_samples && vm_option_sample_interval_us == 250 && !strcmp(vm_option_samples_directory, "some/where"));
    static const char *const unsampled[] = { "BUN_JSC_useSamplingProfiler=0", "BUN_JSC_sampleInterval=x", "BUN_JSC_samplingProfilerPath=" };
    JSCInitialize(unsampled, countof(unsampled), note_invalid, false, false, false, false, false, false);
    CHECK(invalid == strlen(unsampled[1]) && !vm_option_samples && !*vm_option_samples_directory);
    free(vm_option_samples_directory);
    vm_option_samples_directory = NULL;
}

static const LkTest tests[] = {
    { "the realm was set up in order", the_realm_was_set_up_in_order },
    { "globals are made at the first read", globals_are_made_at_the_first_read },
    { "globals have the attributes of Bun", globals_have_the_attributes_of_bun },
    { "a global that fails is tried again", a_global_that_fails_is_tried_again },
    { "globals are replaced", globals_are_replaced },
    { "names keep their order", names_keep_their_order },
    { "handlers of the scope are live", handlers_of_the_scope_are_live },
    { "self is an accessor", self_is_an_accessor },
    { "a live property stays live", a_live_property_stays_live },
    { "a lazy property is found after an ordinary object", a_lazy_property_is_found_after_an_ordinary_object },
    { "making a property may change the object", making_a_property_may_change_the_object },
    { "tells whether a value is made", tells_whether_a_value_is_made },
    { "accessors show their functions", accessors_show_their_functions },
    { "a value can be made while names are listed", a_value_can_be_made_while_names_are_listed },
    { "natives do not see what the program does", natives_do_not_see_what_the_program_does },
    { "base64", base64 },
    { "errors reported where the stack is full", errors_reported_where_the_stack_is_full },
    { "microtasks and errors", microtasks_and_errors },
#ifdef __linux__
    { "reads the limits of control groups", reads_the_limits_of_control_groups },
#endif
    { "navigator describes the machine", navigator_describes_the_machine },
    { "crypto is what Rust makes", crypto_is_what_rust_makes },
    { "objects of the realm outlive their names", objects_of_the_realm_outlive_their_names },
    { "console calls", console_calls },
    { "console is an object", console_is_an_object },
    { "custom inspect functions", custom_inspect_functions },
    { "modules become globals on request", modules_become_globals_on_request },
    { "the REPL evaluates, completes and reads", the_repl_evaluates_completes_and_reads },
    { "the engine knows whether script runs", the_engine_knows_whether_script_runs },
    { "a target stays until the turn ends", a_target_stays_until_the_turn_ends },
    { "memory is collected", memory_is_collected },
    { "a request for a small collection gets one", a_request_for_a_small_collection_gets_one },
    { "a script that asks gets the full one", a_script_that_asks_gets_the_full_one },
    { "the first request of the timer brings a full one", the_first_request_of_the_timer_brings_a_full_one },
    { "native memory counts", native_memory_counts },
    { "the heap size has the external memory once", the_heap_size_has_the_external_memory_once },
    { "a collection of the glue sets the step", a_collection_of_the_glue_sets_the_step },
    { "memory that no object holds is external until a collection", unowned_memory_is_external_until_a_collection },
    { "a request is external until it ends", a_request_is_external_until_it_ends },
    { "the first cycle can be given a budget", the_first_cycle_can_be_given_a_budget },
    { "the translation of the JIT can be put off", the_translation_of_the_jit_can_be_put_off },
    { "the pool gives its memory back", the_pool_gives_its_memory_back },
    { "a dead object is not live", a_dead_object_is_not_live },
    { "buffers that can shrink", buffers_that_can_shrink },
    { "realms are found", realms_are_found },
    { "a shadow realm is a realm of its own", a_shadow_realm_is_a_realm_of_its_own },
    { "reloading forgets modules", reloading_forgets_modules },
    { "each test file gets a realm", each_test_file_gets_a_realm },
    { "one realm lasts through the test files", one_realm_lasts_through_the_test_files },
    { "the realm shuts down", the_realm_shuts_down },
};

int main(void)
{
    start(1, false, false);
    for (size_t i = 0; i < countof(tests); i++) {
        int before = failures;
        size_t mark = lk_scope_open(runtime);
        tests[i].run();
        if (JS_HasException(ctx)) {
            printf("FAIL %s left an exception pending\n", tests[i].name);
            failures++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        lk_scope_close(runtime, mark);
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
    }
    Zig__GlobalObject__destructOnExit(ctx);
    CHECK(dom_contexts == 0 && !lk_thread_runtime && responses_finalized == 0);
    options_come_from_the_environment();
    run_on_a_thread(a_worker);
    CHECK(dom_contexts == 0);
    run_on_a_thread(an_evaluation);
    CHECK(dom_contexts == 0 && natives_finalized == 1);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
