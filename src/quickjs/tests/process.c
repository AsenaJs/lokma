#define BUN_VERSION_TINYCC "05f0fafa"

#include "harness.h"
#include "../glue/promise.c"
#include "../glue/process.c"
#include "../glue/strong.c"
#include "../glue/vm.c"

LkValue Lokma__throwForPart(JSContext *ctx, const char *part, const char *keep)
{
    (void)JS_ThrowTypeError(ctx, "%s %s", part, keep);
    return LK_EMPTY;
}

#include <pthread.h>

static char calls[2048];
static void *const the_vm = (void *)0x1234567890ull;
static const int dom_context;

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

static void note_value(JSContext *ctx, LkValue value)
{
    const char *text = JS_ToCString(ctx, lk_decode(value));
    note("%s", text ? text : "?");
    JS_FreeCString(ctx, text);
}

static LkValue evaluate(JSContext *ctx, const char *source)
{
    return lk_own(ctx, JS_Eval(ctx, source, strlen(source), "native", JS_EVAL_TYPE_GLOBAL));
}

typedef struct Realm {
    JSValue natives;
    JSValue emitter;
    JSValue require_map;
    JSValue env;
} Realm;

static void realm_mark(JSRuntime *rt, void *state, JS_MarkFunc *mark)
{
    Realm *realm = state;
    JS_MarkValue(rt, realm->natives, mark);
    JS_MarkValue(rt, realm->emitter, mark);
    JS_MarkValue(rt, realm->require_map, mark);
    JS_MarkValue(rt, realm->env, mark);
}

static void realm_release(JSRuntime *rt, void *state)
{
    Realm old = *(Realm *)state;
    *(Realm *)state = (Realm){ JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    JS_FreeValueRT(rt, old.natives);
    JS_FreeValueRT(rt, old.emitter);
    JS_FreeValueRT(rt, old.require_map);
    JS_FreeValueRT(rt, old.env);
}

static const LkStateOps realm_ops = { .size = sizeof(Realm), .mark = realm_mark, .release = realm_release };

static Realm *realm_of(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_MISC, &realm_ops);
}

struct BindgenClass {
    int unused;
};
const BindgenClass bindgen_class_EventEmitter;
static const LkClass *emitter_class;
static int payloads;
static bool emitter_fails;

static LkValue tell_of_change(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__EventEmitterMemberFunction__didChangeListeners(ctx, frame->argv[0], frame->argv[1], frame->argv[2] == LK_TRUE) ? LK_UNDEFINED : LK_EMPTY;
}

/// The prototype of a small `EventEmitter`.
static LkValue emitter_prototype(JSContext *ctx)
{
    static const char source[] =
        "(tell => {"
        "  const all = new WeakMap(), listeners = (self, name) => { let map = all.get(self); if (!map) all.set(self, map = {}); if (!map[name]) map[name] = []; return map[name] };"
        "  return (class EventEmitter {"
        "    install(name, listener) { listeners(this, name).push(listener) }"
        "    on(name, listener) { listeners(this, name).push(listener); tell(this, name, true); return this }"
        "    off(name, listener) { const list = listeners(this, name); list.splice(list.indexOf(listener), 1); tell(this, name, false); return this }"
        "    emit(name, ...rest) { const list = [...listeners(this, name)]; for (const listener of list) listener.apply(this, rest); return list.length > 0 }"
        "    listenerCount(name) { return listeners(this, name).length }"
        "  }).prototype })";
    Realm *realm = realm_of(ctx);
    if (!JS_IsObject(realm->emitter)) {
        LkValue tell = lk_own(ctx, lk_new_host_function(ctx, "", 3, tell_of_change, false));
        LkValue made = lk_call(ctx, evaluate(ctx, source), LK_UNDEFINED, 1, &tell);
        realm->emitter = lk_dup(made);
    }
    return lk_peek(realm->emitter);
}

LkValue JSGlobalObject__tryTakeException(JSContext *context)
{
    return lk_own(context, JS_GetException(context));
}

LkValue bindgen_create(JSContext *ctx, const BindgenClass *type, LkValue prototype, void *wrapped)
{
    if (emitter_fails) {
        emitter_fails = false;
        JS_ThrowTypeError(ctx, "no emitter");
        return LK_EMPTY;
    }
    if (!emitter_class)
        emitter_class = lk_class_register(ctx->rt, "EventEmitter", 1, free);
    return lk_own(ctx, lk_instance_create(ctx, emitter_class, lk_decode(prototype == LK_EMPTY ? emitter_prototype(ctx) : prototype), malloc(8)));
}

void *bindgen_payload(LkValue v, const BindgenClass *type)
{
    LkInstance *instance = lk_instance_of(lk_decode(v), emitter_class);
    return instance ? instance->native : NULL;
}

void Bun__Bindgen__EventEmitter__initializePayload(JSContext *ctx, void *payload)
{
    payloads += payload != NULL;
}

LkValue Bun__Bindgen__EventEmitterMemberFunction__installListener(JSContext *ctx, LkValue self, ProcessBytes name, LkValue listener)
{
    LkValue arguments[] = { lk_own(ctx, lk_new_latin1(ctx, name.data, name.length)), listener };
    return lk_call(ctx, lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(self), "install")), self, 2, arguments);
}

static bool creation_fails;

void Bun__Process__didCreate(JSContext *ctx, LkValue prototype)
{
    CHECK(prototype == emitter_prototype(ctx));
    CHECK(Bun__Process__objectIfCreated(ctx) != LK_EMPTY);
    note("created;");
    if (creation_fails)
        JS_ThrowTypeError(ctx, "no process");
}

static bool has_warning_listener = true;

LkValue Bun__Process__createDefaultWarningListener(JSContext *ctx)
{
    return has_warning_listener ? evaluate(ctx, "(function onWarning(warning) { globalThis.warned = [this, warning] })") : LK_EMPTY;
}

void Bun__Process__didChangeListeners(JSContext *ctx, const BunString *event, bool is_added)
{
    note("%c", is_added ? '+' : '-');
    note_value(ctx, lk_own(ctx, lk_from_bun(ctx, event)));
    note(";");
}

void Bun__Process__emitWarning(JSContext *ctx, LkValue warning, LkValue type, LkValue code, LkValue ctor)
{
    note("warning(");
    note_value(ctx, type);
    note(",");
    note_value(ctx, code);
    note(");");
}

LkValue Bun__Process__createNextTick(JSContext *ctx)
{
    LkValue initialize = Bun__Process__internalFunction(ctx, 1);
    LkValue queue = Bun__Process__nextTickQueue(ctx);
    return queue == LK_EMPTY ? LK_UNDEFINED : lk_call(ctx, initialize, LK_UNDEFINED, 1, &queue);
}

static LkValue exit_code = LK_UNDEFINED;

LkValue Bun__Process__getExitCode(JSContext *ctx)
{
    return exit_code;
}

bool Bun__Process__setExitCode(JSContext *ctx, LkValue code)
{
    if (code != LK_UNDEFINED && code < LK_NUMBER) {
        JS_ThrowTypeError(ctx, "The \"code\" argument must be of type number");
        return false;
    }
    exit_code = code;
    return true;
}

bool Bun__Process__hasCaptureCallback(JSContext *ctx)
{
    return true;
}

void Bun__Process__openChannelOfClusterWorker(JSContext *ctx)
{
    note("channel;");
}

static int argvs;

LkValue Bun__Process__createArgv(JSContext *ctx)
{
    char source[32];
    snprintf(source, sizeof(source), "['bun', 'main%d.js']", ++argvs);
    return evaluate(ctx, source);
}

static int argv0s;
static int stdin_streams;

LkValue Bun__Process__createArgv0(JSContext *ctx)
{
    argv0s++;
    return evaluate(ctx, "'bun'");
}

LkValue Bun__Process__createExecArgv(JSContext *ctx)
{
    return evaluate(ctx, "['--smol']");
}

LkValue Bun__Process__getExecPath(JSContext *ctx)
{
    return evaluate(ctx, "'/usr/bin/bun'");
}

LkValue Bun__Process__getEval(JSContext *ctx)
{
    return LK_UNDEFINED;
}

static LkStringImpl *title;

BunString Bun__Process__getTitle(JSContext *ctx)
{
    if (!title)
        return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)"bun", 3 } };
    lk_impl_ref(title);
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = title };
}

void Bun__Process__setTitle(JSContext *ctx, const BunString *text)
{
    if (title)
        lk_impl_deref(title);
    title = text->tag == LK_BUN_STRING_IMPL ? text->impl.wtf : NULL;
    if (title)
        lk_impl_ref(title);
}

int32_t Bun__Process__getStdinFdType(void *bun_vm, int descriptor)
{
    CHECK(bun_vm == the_vm);
    return 1;
}

void Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(JSContext *ctx, LkValue sink)
{
    note("sync(");
    note_value(ctx, sink);
    note(");");
}

void Process__emitErrorEvent(JSContext *ctx, LkValue error)
{
    note("error(");
    note_value(ctx, lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(error), "code")));
    note(");");
}

static bool has_channel;
static bool is_connected;

bool Bun__GlobalObject__hasIPC(JSContext *ctx)
{
    return has_channel;
}

bool Bun__GlobalObject__connectedIPC(JSContext *ctx)
{
    return is_connected;
}

static bool channel_is_left_out;

bool Lokma__throwIfChannelIsRemoved(JSContext *ctx)
{
    if (channel_is_left_out)
        JS_ThrowTypeError(ctx, "left out");
    return channel_is_left_out;
}

void Bun__closeChildIPC(JSContext *ctx)
{
    note("close;");
}

static bool can_append;

bool Bun__Node__appendToFile(const uint8_t *path, size_t path_length, const uint8_t *bytes, size_t length)
{
    note("append(%.*s,%.*s);", (int)path_length, path, (int)length, bytes);
    return can_append;
}

void Bun__reportUnhandledError(JSContext *ctx, LkValue error)
{
    note("report(");
    note_value(ctx, error);
    note(");");
}

void Bun__reportError(JSContext *ctx, LkValue error)
{
    Bun__reportUnhandledError(ctx, error);
}

static const char *const modules[] = { "node:fs", "node:path" };
const uint32_t lk_builtin_module_count = countof(modules);

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    for (size_t i = 0; i < countof(modules); i++)
        if (strlen(modules[i]) == length && !memcmp(modules[i], name, length))
            return i;
    return -1;
}

LkValue lk_builtin_module(JSContext *ctx, uint32_t id)
{
    note("load(%s);", modules[id]);
    return evaluate(ctx, "({ loaded: true })");
}

LkValue lk_builtin_module_for_program(JSContext *ctx, uint32_t id)
{
    return lk_builtin_module(ctx, id);
}

bool Bun__resolveAndFetchBuiltinModule(const BunString *specifier, ProcessFetchedModule *result)
{
    if (specifier->tag != LK_BUN_STRING_IMPL || specifier->impl.wtf->length < 2)
        return false;
    const char *text = specifier->impl.wtf->characters;
    result->tag = !memcmp(text, "fs", 2) ? 1 << 9 : !memcmp(text, "bun", 3) ? 1 << 9 | 7 : 3;
    return memcmp(text, "no", 2);
}

LkValue Bun__V__validateString(JSContext *ctx, LkValue value, const char *literal, LkValue name)
{
    if (JS_IsString(lk_decode(value)))
        return LK_UNDEFINED;
    JS_ThrowTypeError(ctx, "The \"%s\" argument must be of type string", literal);
    return LK_EMPTY;
}

static uint32_t entered_context = 5;

uint32_t Bun__VirtualMachine__replaceEnteredContext(void *bun_vm, uint32_t context)
{
    uint32_t previous = entered_context;
    CHECK(bun_vm == the_vm);
    entered_context = context;
    return previous;
}

static bool is_node_worker;

bool Bun__VM__isNodeWorker(void)
{
    return is_node_worker;
}

size_t Bun__ramSize(void)
{
    return 1 << 30;
}

const char *Bun__version = "v1.5.0";
const char *Bun__version_sha = "0123abcd";
const char *Bun__reported_node_version = "26.12.1";
const char *Bun__reported_node_abi_version = "147";
const char *Bun__reported_node_v8_version = "14.6.202.34-node.40";
const char *Bun__githubURL = "https://example.com/bun.zip";
int32_t bun_stdio_tty[3] = { 0, 1, 0 };
bool isBunTest;
bool Bun__Node__ProcessNoDeprecation;
bool Bun__Node__ProcessNoWarnings;
bool Bun__Node__ProcessTraceWarnings;
bool Bun__Node__ProcessTraceDeprecation;
bool Bun__Node__ProcessPendingDeprecation;
bool Bun__Node__ProcessThrowDeprecation;

const char *Bun__sqlite3_version(void)
{
    return "3.54.1";
}

const char *Bun__typescript_version(void)
{
    return "7.1.2";
}

#define NATIVES(X) \
    X(NodeProcess_jsAbort) \
    X(NodeProcess_jsAssert) \
    X(NodeProcess_jsAvailableMemory) \
    X(NodeProcess_jsChdir) \
    X(NodeProcess_jsConstrainedMemory) \
    X(NodeProcess_jsCpuUsage) \
    X(NodeProcess_jsCwd) \
    X(NodeProcess_jsExecve) \
    X(NodeProcess_jsGetegid) \
    X(NodeProcess_jsGeteuid) \
    X(NodeProcess_jsGetgid) \
    X(NodeProcess_jsGetgroups) \
    X(NodeProcess_jsGetuid) \
    X(NodeProcess_jsHrtime) \
    X(NodeProcess_jsHrtimeBigint) \
    X(NodeProcess_jsInitgroups) \
    X(NodeProcess_jsKill) \
    X(NodeProcess_jsMemoryUsage) \
    X(NodeProcess_jsMemoryUsageRss) \
    X(NodeProcess_jsReallyKill) \
    X(NodeProcess_jsResourceUsage) \
    X(NodeProcess_jsSetSourceMapsEnabled) \
    X(NodeProcess_jsSetegid) \
    X(NodeProcess_jsSeteuid) \
    X(NodeProcess_jsSetgid) \
    X(NodeProcess_jsSetgroups) \
    X(NodeProcess_jsSetuid) \
    X(NodeProcess_jsThreadCpuUsage) \
    X(NodeProcess_jsUmask) \
    X(NodeProcess_jsUptime) \
    X(Process_jsEmitWarning) \
    X(Process_jsExit) \
    X(Process_jsFatalException) \
    X(Process_jsHasUncaughtExceptionCaptureCallback) \
    X(Process_jsOpenStdin) \
    X(Process_jsReallyExit) \
    X(Process_jsRef) \
    X(Process_jsSetUncaughtExceptionCaptureCallback) \
    X(Process_jsUnref) \
    X(IpcHost_jsSend)
#define X(name) \
    LkValue bindgen_##name(JSContext *ctx, LkCallFrame *frame) \
    { \
        return lk_own(ctx, JS_NewString(ctx, #name)); \
    }
NATIVES(X)
#undef X

LkValue Process_functionDlopen(JSContext *ctx, LkCallFrame *frame)
{
    return LK_TRUE;
}

LkValue jsIsX509Certificate(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}

static int bindings_made;

static LkValue make_binding(JSContext *ctx, const char *name)
{
    char source[64];
    bindings_made++;
    snprintf(source, sizeof(source), "({ binding: '%s' })", name);
    return evaluate(ctx, source);
}

LkValue Bun__ProcessBinding__create(JSContext *ctx, uint8_t binding)
{
    static const char *const names[] = { "uv", "natives", "buffer", "fs" };
    return make_binding(ctx, names[binding]);
}

static bool constants_fail;

LkValue ProcessBindingConstants__create(JSContext *ctx)
{
    if (constants_fail) {
        constants_fail = false;
        JS_ThrowRangeError(ctx, "no constants");
        return LK_EMPTY;
    }
    return make_binding(ctx, "constants");
}

LkValue ProcessBindingHTTPParser__create(JSContext *ctx)
{
    return make_binding(ctx, "http_parser");
}

LkValue createNodeTTYWrapObject(JSContext *ctx)
{
    return make_binding(ctx, "tty_wrap");
}

static bool function_cannot_be_made;

LkValue lk_builtin_function(JSContext *ctx, const char *name)
{
    if (function_cannot_be_made) {
        JS_ThrowInternalError(ctx, "interrupted");
        return LK_EMPTY;
    }
    static const struct {
        const char *name;
        const char *text;
    } functions[] = {
        { "rawDebug", "(function () {})" },
        { "loadEnvFile", "(function (path) {})" },
        { "createOnWarning", "(function createOnWarning() {})" },
        { "initializeNextTickQueue", "(function (queue) { return Object.assign(function nextTick(callback) {}, { queue }) })" },
        { "createProcessFinalization", "(function (process) { return { process } })" },
        { "buildAllowedNodeEnvironmentFlags", "(function () { if (globalThis.flagsFail) throw new Error('no flags'); return new Set(['--smol']) })" },
        { "getChannel", "(function () { return { channel: true } })" },
        { "getStdioWriteStream", "(function (process, fd, isTTY, type) { if (globalThis.streamsFail) throw new Error('no stream');"
                                 " return [{ process, fd, isTTY, type, written: '', write(text) { this.written += text } }, 'sink' + fd] })" },
        { "getStdinStream", "(function (process, fd, isTTY, type) { return { process, fd, isTTY, type } })" },
        { "getNodeWorkerStdioStream", "(function (process, fd, ports) { return { process, fd, port: ports[fd] } })" },
    };
    stdin_streams += !strcmp(name, "getStdinStream");
    for (size_t i = 0; i < countof(functions); i++)
        if (!strcmp(functions[i].name, name))
            return evaluate(ctx, functions[i].text);
    JS_ThrowInternalError(ctx, "no function %s", name);
    return LK_EMPTY;
}

JSValue lk_module_require_map(JSContext *ctx)
{
    Realm *realm = realm_of(ctx);
    if (!JS_IsObject(realm->require_map))
        realm->require_map = lk_dup(evaluate(ctx, "new Map([['/main.js', { id: '/main.js' }], ['/other.js', { id: '/other.js' }]])"));
    return js_dup(realm->require_map);
}

JSValue lk_module_create_require(JSContext *ctx, JSValueConst path)
{
    return lk_dup(evaluate(ctx, "(id => ({ required: id }))"));
}

JSValue lk_process_env(JSContext *ctx)
{
    Realm *realm = realm_of(ctx);
    if (!JS_IsObject(realm->env))
        realm->env = lk_dup(evaluate(ctx, "({ HOME: '/home' })"));
    return js_dup(realm->env);
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__stdioPorts(JSContext *ctx)
{
    return lk_own(ctx, JS_GetPropertyStr(ctx, ctx->global_obj, "ports"));
}

LkValue createBunObject(JSContext *ctx)
{
    return evaluate(ctx, "({ main: '/main.js' })");
}

JSValue lk_error_call_stack(JSContext *ctx)
{
    return JS_NewString(ctx, "\n    at asked (native:1:1)\n    at native:1:2");
}

JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = JS_MakeError2(ctx, JS_PLAIN_ERROR, true, message);
    process_put(ctx, error, "code", JS_NewString(ctx, code));
    return error;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__FetchResponse_finalize(void *context)
{
}

const char *Bun__userAgent = "Bun";

uint32_t *Bun__coverageCounters(size_t *length)
{
    return NULL;
}

void Bun__enableCoverageCounters(void)
{
}

void *Bun__getVM(void)
{
    return the_vm;
}

void Bun__setDefaultGlobalObject(JSContext *ctx)
{
}

void Bun__StackCheck__initialize(void)
{
}

void *Bun__StackCheck__getMaxStack(void)
{
    return (char *)__builtin_frame_address(0) - (4 << 20);
}

size_t Bun__gc(void *bun_vm, bool sync)
{
    return 0;
}

void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected)
{
    JS_ThrowTypeError(ctx, "%s is no %s", name, expected);
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    return &dom_context;
}

void Bun__VmHandle__release(const void *handle)
{
}

bool Bun__VmHandle__scriptAllowed(const void *handle)
{
    return true;
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx)
{
    return false;
}

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx)
{
    return JS_IsUncatchableError(ctx->rt->current_exception);
}

void JSC__VM__notifyNeedTermination(JSRuntime *rt)
{
}

bool lk_module_define_repl_scope(JSContext *ctx, JSValueConst filename, JSValueConst dirname)
{
    return true;
}

void lk_module_forget_file_context(JSContext *ctx)
{
}

void Bun__handleRejectedPromise(JSContext *ctx, LkValue promise, LkValue owner)
{
}

void Bun__handleHandledPromise(JSContext *ctx, LkValue promise)
{
}

void Bun__NativePromiseContext__destroy(void *native, uint8_t tag)
{
}

void Bun__Bindgen__DomContextNative__ref(const void *context)
{
}

void Bun__Bindgen__DomContextNative__deref(const void *context)
{
}

const void *Bun__Bindgen__DomContextNative__createForRealm(JSContext *ctx, uint32_t identifier)
{
    return &dom_context;
}

uint32_t Bun__Bindgen__DomContextNative__generateIdentifier(void)
{
    return 2;
}

JSContext *lk_node_vm_create_shadow(JSContext *from)
{
    return NULL;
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
    return lk_own(ctx, JS_NewObject(ctx));
}

uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context)
{
    CHECK(context == &dom_context);
    return 1;
}

uint32_t Bun__Bindgen__DomContextNative__giveUpIdentifier(const void *context)
{
    return 1;
}

void Bun__Bindgen__DomContextNative__markTerminating(const void *context)
{
}

void Lokma__WebView__retireForTestIsolation(JSContext *ctx)
{
}

void Bun__Bindgen__DomContextNative__prepareForDestruction(JSContext *ctx, const void *context)
{
}

void Bun__Bindgen__DomContextNative__globalObjectDestroyed(const void *context)
{
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__onmessage(JSContext *ctx)
{
    return LK_NULL;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnmessage(JSContext *ctx, LkValue value)
{
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__onerror(JSContext *ctx)
{
    return LK_NULL;
}

LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnerror(JSContext *ctx, LkValue value)
{
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__PerformanceMemberFunction__createForRealm(JSContext *ctx)
{
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__DOMExceptionMemberFunction__createWithCode(JSContext *ctx, uint8_t code, LkValue message)
{
    return LK_UNDEFINED;
}

void Bun__ConsoleObject__messageWithTypeAndLevel(uint32_t type, uint32_t level, JSContext *ctx, const LkValue *values, size_t count)
{
}

void Bun__ConsoleObject__count(JSContext *ctx, const BunString *label)
{
}

void Bun__ConsoleObject__countReset(JSContext *ctx, const BunString *label)
{
}

void Bun__ConsoleObject__time(const BunString *label)
{
}

void Bun__ConsoleObject__timeLog(JSContext *ctx, const BunString *label, const LkValue *values, size_t count)
{
}

void Bun__ConsoleObject__timeEnd(JSContext *ctx, const BunString *label)
{
}

void Bun__ConsoleObject__takeHeapSnapshot(JSContext *ctx)
{
}

bool publishConsoleCall(JSContext *ctx, uint32_t *type, uint32_t level, const LkValue *values, size_t count, LkValue *printed, size_t *printed_count)
{
    return false;
}

void lk_atomics_install(JSRuntime *runtime)
{
}

void lk_error_install(JSContext *ctx)
{
}

bool collation_install(JSContext *ctx)
{
    return true;
}

bool intl_format_install(JSContext *ctx)
{
    return true;
}

bool json_install(JSContext *ctx)
{
    return true;
}

void lk_module_install(JSContext *ctx)
{
}

void lk_node_vm_name_sources(JSContext *ctx)
{
    (void)ctx;
}

void lk_error_keep_tail_frames(void)
{
}

void lk_module_let_go_of_old(JSContext *ctx)
{
}

void lk_module_clear(JSContext *ctx)
{
}

bool lk_language_define_keyed_promises(JSContext *ctx)
{
    return true;
}

bool lk_builtins_init(JSContext *ctx)
{
    *realm_of(ctx) = (Realm){ JS_NewObjectProto(ctx, JS_NULL), JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    return true;
}

LkValue lk_builtins_natives(JSContext *ctx)
{
    return lk_peek(realm_of(ctx)->natives);
}

void lk_plugins_clear(JSContext *ctx)
{
}

void lk_process_share_env(JSContext *to, JSContext *from)
{
}

size_t lk_instance_memory(const JSObject *object)
{
    return 0;
}

void lk_profiler_sample_from_start(JSContext *ctx, const char *directory, uint32_t interval_us)
{
}

void lk_napi_move_environments(JSContext *to, JSContext *from)
{
}

const void *lk_module_graph_context(JSContext *ctx)
{
    return NULL;
}

bool lk_buffer_is_inspect_function(LkValue value)
{
    return false;
}

LkValue CryptoObject__create(JSContext *ctx)
{
    return LK_UNDEFINED;
}

LkValue createSubtleCrypto(JSContext *ctx)
{
    return LK_UNDEFINED;
}

LkValue createJSDOMFileConstructor(JSContext *ctx)
{
    return LK_UNDEFINED;
}

#define F(name, length, function) \
    LkValue function(JSContext *ctx, LkCallFrame *frame) \
    { \
        return LK_UNDEFINED; \
    }
#define S(name, length, function)
#define V(name, flags, create) \
    LkValue create(JSContext *ctx) \
    { \
        return LK_UNDEFINED; \
    }
#define A(name, flags, create)
#define O(name, flags, object)
#define C(name, flags) \
    LkValue get##name##Constructor(JSContext *ctx) \
    { \
        return LK_UNDEFINED; \
    }
VM_GLOBALS(F, S, V, A, O, C)
#undef F
#undef S
#undef V
#undef A
#undef O
#undef C

/// Name, attributes, type, and of a native function its name and length: what Bun 1.5.0 answers on Linux. Of an
/// accessor both functions.
static const char properties_of_bun[] =
    "_eval c-e get _eval/0 set _eval/1,_getActiveHandles cwe _getActiveHandles/0,_getActiveRequests cwe _getActiveRequests/0,_kill cwe _kill/2,"
    "_linkedBinding cwe _linkedBinding/0,_preload_modules cwe object,_rawDebug cwe /0,_tickCallback cwe _tickCallback/0,abort cwe abort/1,"
    "allowedNodeEnvironmentFlags cwe object,loadEnvFile cwe /1,finalization cwe object,arch cwe string,argv cwe object,argv0 cwe string,"
    "assert cwe assert/1,availableMemory cwe availableMemory/0,binding cwe binding/1,browser cwe boolean,channel cwe undefined,chdir cwe chdir/1,"
    "config cwe object,connected c-e get connected/0 set connected/1,constrainedMemory cwe constrainedMemory/0,cpuUsage cwe cpuUsage/1,threadCpuUsage cwe threadCpuUsage/1,"
    "cwd cwe cwd/1,debugPort c-e get debugPort/0 set debugPort/1,disconnect cwe undefined,dlopen cwe dlopen/1,emitWarning cwe emitWarning/1,env cwe object,execArgv cwe object,"
    "execPath cwe string,execve cwe execve/3,exit cwe exit/1,exitCode --e get exitCode/0 set exitCode/1,_fatalException cwe _fatalException/1,features cwe object,"
    "getActiveResourcesInfo cwe getActiveResourcesInfo/0,getBuiltinModule cwe getBuiltinModule/1,"
    "hasUncaughtExceptionCaptureCallback cwe hasUncaughtExceptionCaptureCallback/0,hrtime cwe hrtime/0,isBun cwe boolean,kill cwe kill/2,"
    "mainModule cwe object,memoryUsage cwe memoryUsage/0,moduleLoadList cwe object,nextTick cwe nextTick/1,openStdin cwe openStdin/0,pid cwe number,"
    "platform cwe string,ppid c-e get ppid/0 set ppid/1,reallyExit cwe reallyExit/1,ref cwe ref/1,release cwe object,report cwe object,resourceUsage cwe resourceUsage/0,"
    "revision cwe string,send cwe undefined,setSourceMapsEnabled cwe setSourceMapsEnabled/1,"
    "setUncaughtExceptionCaptureCallback cwe setUncaughtExceptionCaptureCallback/1,stderr cwe object,stdin cwe object,stdout cwe object,title c-e get title/0 set title/1,"
    "umask cwe umask/1,unref cwe unref/1,uptime cwe uptime/1,version cwe string,versions cwe object,getegid cwe getegid/0,geteuid cwe geteuid/0,"
    "getgid cwe getgid/0,getgroups cwe getgroups/0,getuid cwe getuid/0,setegid cwe setegid/1,seteuid cwe seteuid/1,setgid cwe setgid/1,"
    "setgroups cwe setgroups/1,initgroups cwe initgroups/2,setuid cwe setuid/1,_exiting cwe boolean,_debugEnd cwe _debugEnd/0,"
    "_debugProcess cwe _debugProcess/0,_startProfilerIdleNotifier cwe _startProfilerIdleNotifier/0,"
    "_stopProfilerIdleNotifier cwe _stopProfilerIdleNotifier/0,Symbol(Symbol.toStringTag) cwe string";

static void start(void)
{
    ctx = Zig__GlobalObject__create(1, false, false, 0);
    rt = JS_GetRuntime(ctx);
    runtime = lk_runtime(ctx);
    calls[0] = 0;
}

static void end(void)
{
    Zig__GlobalObject__destructOnExit(ctx);
    emitter_class = NULL;
    CHECK(!lk_thread_runtime);
}

static void it_is_made_once(void)
{
    CHECK(Bun__Process__objectIfCreated(ctx) == LK_EMPTY);
    int before = payloads;
    CHECK(holds("typeof process === 'object' && process === globalThis.process"));
    CHECK(noted("created;") && payloads == before + 1);
    CHECK(Bun__Process__object(ctx) == js("process") && Bun__Process__objectIfCreated(ctx) == js("process"));
    CHECK(holds("Object.getPrototypeOf(process) === process.constructor.prototype && process.constructor.name === 'EventEmitter'"));
    CHECK(holds("Object.prototype.toString.call(process) === '[object process]' && !('_events' in process)"));
}

static void it_is_made_although_something_is_pending(void)
{
    JS_ThrowTypeError(ctx, "on its way");
    LkValue made = Bun__Process__object(ctx);
    CHECK(made != LK_EMPTY && threw("TypeError"));
    CHECK(noted("created;") && made == js("process"));
}

static void what_is_pending_stays_as_it_was_thrown(void)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_SetAsyncContext(rt, JS_NewInt32(ctx, 1));
    JS_ThrowTypeError(ctx, "on its way");
    JSValue error = JS_GetException(ctx);
    JS_SetUncatchableError(ctx, error);
    JS_Throw(ctx, error);
    JS_SetAsyncContext(rt, JS_NewInt32(ctx, 2));
    CHECK(Bun__Process__object(ctx) != LK_EMPTY && JS_HasException(ctx));
    JSValue thrown_in = JS_GetExceptionAsyncContext(rt);
    CHECK(JS_VALUE_GET_TAG(thrown_in) == JS_TAG_INT && JS_VALUE_GET_INT(thrown_in) == 1);
    error = JS_GetException(ctx);
    CHECK(JS_IsUncatchableError(error));
    JS_FreeValue(ctx, error);
    JS_SetAsyncContext(rt, JS_UNDEFINED);
}

static void a_function_that_cannot_be_made_is_an_exception(void)
{
    function_cannot_be_made = true;
    CHECK(Bun__Process__internalFunction(ctx, 0) == LK_EMPTY && threw("InternalError"));
    CHECK(Bun__Process__internalFunction(ctx, 1) == LK_EMPTY && threw("InternalError"));
    function_cannot_be_made = false;
    CHECK(JS_IsFunction(ctx, lk_decode(Bun__Process__internalFunction(ctx, 0))));
}

static int listed_processes;

static void count_process(void *opaque, JSValueConst process)
{
    listed_processes += JS_VALUE_GET_PTR(process) == opaque ? 1 : 100;
}

static void every_realm_lists_its_process_and_makes_none(void)
{
    listed_processes = 0;
    lk_process_each(rt, count_process, NULL);
    CHECK(!listed_processes && Bun__Process__objectIfCreated(ctx) == LK_EMPTY && noted(""));
    CHECK(holds("globalThis.real = process; globalThis.process = {}; true"));
    void *real = JS_VALUE_GET_PTR(lk_decode(Bun__Process__object(ctx)));
    lk_process_each(rt, count_process, real);
    CHECK(listed_processes == 1);
    js("globalThis.process = real; delete globalThis.real");
    calls[0] = 0;
}

static void define_describe(void)
{
    js("const callable = f => `${f.name}/${f.length}`;"
       "globalThis.describe = key => { const d = Object.getOwnPropertyDescriptor(process, key), v = d.value;"
       " return `${String(key)} ${d.configurable ? 'c' : '-'}${d.writable ? 'w' : '-'}${d.enumerable ? 'e' : '-'} ${d.get ? `${callable(d.get)} ${callable(d.set)}` : typeof v === 'function' ? callable(v) : typeof v}` }");
}

static void it_has_the_properties_of_bun(void)
{
    define_describe();
    give("wanted", lk_own(ctx, JS_NewString(ctx, properties_of_bun)));
    CHECK(holds("(found => { const all = wanted.split(','); for (const [i, line] of found.entries()) if (line !== all[i]) throw new Error(`${line} is not ${all[i]}`);"
                " return found.length === all.length })(Reflect.ownKeys(process).map(describe))"));
    CHECK(noted("sync(sink2);sync(sink1);"));
    CHECK(holds("Object.keys(process).length === Reflect.ownKeys(process).length - 1"));
}

static void functions_reach_native_code(void)
{
    CHECK(holds("process.cwd() === 'NodeProcess_jsCwd' && process.exit() === 'Process_jsExit' && process._kill() === 'NodeProcess_jsReallyKill'"));
    CHECK(holds("process.hrtime() === 'NodeProcess_jsHrtime' && process.hrtime.bigint() === 'NodeProcess_jsHrtimeBigint' && process.hrtime.bigint.length === 0"));
    CHECK(holds("process.memoryUsage() === 'NodeProcess_jsMemoryUsage' && process.memoryUsage.rss() === 'NodeProcess_jsMemoryUsageRss'"));
    CHECK(holds("process._getActiveHandles().length === 0 && process._tickCallback() === undefined && process._debugEnd() === undefined"));
    js("new process.cwd()");
    CHECK(threw("TypeError"));
}

static void plain_values(void)
{
    CHECK(holds("process.version === 'v26.12.1' && process.versions.node === '26.12.1' && process.versions.bun === '1.5.0' && process.versions.modules === '147'"));
    CHECK(holds("/^\\d+\\.\\d+\\.\\d+$/.test(process.versions.lokma) && Object.keys(process.versions)[1] === 'bun'"));
    CHECK(holds("process.versions === process.versions && process.versions.sqlite === '3.54.1' && process.versions.tinycc === '05f0fafa' && process.versions.usockets === '0123abcd' && !('webkit' in process.versions)"));
#ifdef LOKMA_JIT
    CHECK(holds("process.versions.jit === 'on'"));
#else
    CHECK(holds("!('jit' in process.versions)"));
#endif
    CHECK(holds("(() => { const other = Object.create(Object.getPrototypeOf(process)), reads = o => o.version; for (let i = 0; i < 3; i++) reads(other); return reads(process) === 'v26.12.1' })()"));
    CHECK(holds("process.release.name === 'node' && process.release.headersUrl === 'https://nodejs.org/download/release/v26.12.1/node-v26.12.1-headers.tar.gz'"));
    CHECK(holds("process.features.typescript === 'transform' && Object.keys(process.features).length === 13 && process.isBun && !process.browser"));
    CHECK(holds("Object.isFrozen(process.config) && process.config.variables.node_module_version === 147 && Array.isArray(process.config.variables.node_builtin_shareable_builtins)"));
    CHECK(holds("process.config.variables.host_arch === process.arch && ['linux', 'darwin', 'freebsd'].includes(process.platform)"));
    CHECK(holds("process.pid > 0 && process.revision === '0123abcd' && process.execPath === '/usr/bin/bun' && process.argv0 === 'bun'"));
    CHECK(holds("process.finalization.process === process && process.allowedNodeEnvironmentFlags.has('--smol')"));
    CHECK(holds("process.env === process.env && process.env.HOME === '/home'"));
    CHECK(Bun__Process__environment(ctx) == js("process.env"));
}

static void the_report_describes_the_process(void)
{
    CHECK(holds("Object.keys(process.report).join() === 'compact,directory,filename,getReport,reportOnFatalError,reportOnSignal,reportOnUncaughtException,excludeEnv,writeReport'"));
    CHECK(holds("process.report.reportOnUncaughtException === true && process.report.writeReport('x') === 'x'"));
    js("globalThis.report = (function asked() { return process.report.getReport() })()");
    CHECK(holds("Object.keys(report).join() === 'header,javascriptStack,javascriptHeap,nativeStack,resourceUsage,uvthreadResourceUsage,libuv,workers,environmentVariables,userLimits,sharedObjects,cpus,networkInterfaces'"));
    CHECK(holds("report.header.processId === process.pid && report.header.commandLine[0] === '--smol' && report.header.componentVersions.node === '26.12.1'"));
    CHECK(holds("new Date(Number(report.header.dumpEventTime)).toISOString() === report.header.dumpEventTimeStamp"));
#ifdef __GLIBC__
    CHECK(holds("/^\\d+\\.\\d+/.test(report.header.glibcVersionRuntime) && /^\\d+\\.\\d+$/.test(report.header.glibcVersionCompiler)"));
#endif
    CHECK(holds("report.resourceUsage.rss > 1e6 && report.resourceUsage.maxRss >= 1e6 && Object.keys(report.userLimits).length === 10"));
    CHECK(holds("report.javascriptStack.stack.join() === 'at asked (native:1:1),at native:1:2' && report.javascriptStack.errorProperties.code === 'ERR_SYNTHETIC'"));
    CHECK(holds("report.environmentVariables === process.env && report.userLimits.open_files.soft !== undefined"));
}

static void accessors_are_those_of_bun(void)
{
    js("var own = (name, object = process) => Object.getOwnPropertyDescriptor(object, name)");
    CHECK(holds("own('title').get === own('title').get && own('title').get.call({}) === process.title && String(own('title').get).includes('[native code]')"));
    CHECK(holds("['exitCode', 'connected'].every(name => own(name).get.call({}) === undefined && own(name).get.call() === undefined) && own('ppid').get.call() === process.ppid"));
    js("var parent = process.ppid; var child = Object.create(process); child.title = 'child'; child.exitCode = 4; child.ppid = -1; child.connected = 1");
    CHECK(holds("process.title === 'child' && Object.keys(child).join() === 'ppid' && child.ppid === -1 && process.ppid === parent && process.exitCode === undefined && child.exitCode === undefined"));
    CHECK(holds("Reflect.set(process, 'connected', 1) && Reflect.set(process, '_eval', 1) && Reflect.set(process, 'title', 5) && process.title === 'child'"));
    CHECK(holds("(function () { 'use strict'; process.connected = 1; process._eval = 1; process.title = 5; return true })()"));
    js("Object.defineProperty(process, 'exitCode', { value: 4 })");
    CHECK(threw("TypeError"));
    CHECK(holds("!Reflect.defineProperty(process, 'exitCode', { get() {} }) && describe('exitCode') === 'exitCode --e get exitCode/0 set exitCode/1'"));
    js("own('title').set.call(process, 'bun'); own('title').set.call(undefined, 'nobody')");
    CHECK(holds("process.title === 'bun'"));
}

static void accessors_can_be_redefined(void)
{
    js("var own = name => Object.getOwnPropertyDescriptor(process, name); var names = Object.getOwnPropertyNames(process).join(); var set = own('debugPort').set");
    CHECK(holds("Object.defineProperty(process, 'debugPort', { enumerable: false }) === process && describe('debugPort') === 'debugPort c-- get debugPort/0 set debugPort/1' && process.debugPort === 9229"));
    CHECK(holds("Object.defineProperty(process, 'debugPort', { get() { return 'own' } }).debugPort === 'own' && own('debugPort').set === set"));
    CHECK(holds("Object.defineProperty(process, 'title', { value: 'plain' }).title === 'plain' && describe('title') === 'title c-e string'"));
    CHECK(holds("(process.ppid = 7) === 7 && describe('ppid') === 'ppid cwe number' && Object.getOwnPropertyNames(process).join() === names"));
    CHECK(holds("Object.defineProperty(process, '_eval', own('_eval')) === process && describe('_eval') === '_eval c-e get _eval/0 set _eval/1' && delete process._eval && !('_eval' in process)"));
}

static void live_properties_ask_each_time(void)
{
    CHECK(holds("process.exitCode === undefined && (process.exitCode = 3) && process.exitCode === 3"));
    js("process.exitCode = {}");
    CHECK(threw("TypeError"));
    CHECK(holds("process.exitCode === 3 && Reflect.deleteProperty(process, 'exitCode') === false"));
    CHECK(holds("process.title === 'bun'"));
    js("process.title = 'other'; process.title = 5");
    CHECK(holds("process.title === 'other'"));
    js("process.title = '\\u4e16'");
    CHECK(holds("process.title === '\\u4e16'"));
    js("process.title = 'a\\0b'");
    CHECK(holds("process.title === 'a\\0b'"));
    CHECK(holds("process.connected === false && (process.connected = 5) && process.connected === false && process._eval === undefined"));
    is_connected = true;
    CHECK(holds("process.connected === true"));
    is_connected = false;
    CHECK(holds("process.debugPort === 9229 && (process.debugPort = '1024.7') && process.debugPort === 1024 && ((process.debugPort = NaN), process.debugPort === 0)"));
    js("process.debugPort = 80");
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.code === 'ERR_OUT_OF_RANGE' && process.debugPort === 0"));
    js("process.debugPort = { valueOf() { throw new SyntaxError('no') } }");
    CHECK(threw("SyntaxError"));
    js("process.debugPort = 9229");
    give("parent", LK_NUMBER | (uint32_t)getppid());
    CHECK(holds("process.ppid === parent"));
    js("process.ppid = 'mine'");
    CHECK(holds("process.ppid === 'mine' && delete process.ppid && !('ppid' in process)"));
}

static void the_program_can_change_it(void)
{
    argv0s = 0;
    stdin_streams = 0;
    CHECK(holds("Object.keys(process).includes('stdin') && process.propertyIsEnumerable('stdin')"));
    CHECK(holds("(seen => { for (const name in process) seen.push(name); return seen.includes('stdin') })([])"));
    CHECK(noted("") && argv0s == 0 && stdin_streams == 0);
    js("process.stdin = 1; process.argv0 = 2");
    CHECK(noted("") && argv0s == 0 && stdin_streams == 0);
    CHECK(holds("process.stdin === 1 && process.argv0 === 2 && describe('stdin') === 'stdin cwe number'"));
    js("process.mine = 1; process[7] = 2; process[Symbol.for('s')] = 3");
    CHECK(holds("process.mine === 1 && process[7] === 2 && process[Symbol.for('s')] === 3 && describe('mine') === 'mine cwe number'"));
    CHECK(holds("(keys => keys[0] === '7' && keys[1] === '_eval' && keys.at(-3) === 'mine' && keys.at(-2) === Symbol.toStringTag && keys.at(-1) === Symbol.for('s'))(Reflect.ownKeys(process))"));
    CHECK(holds("delete process.mine && !('mine' in process) && process.mine === undefined && delete process[7] && delete process.missing"));
    js("Object.defineProperty(process, 'both', { get() { return [this] }, set(value) { this.kept = [this, value] }, configurable: true })");
    js("process.both = 4");
    CHECK(holds("process.both[0] === process && process.kept[0] === process && process.kept[1] === 4"));
    js("Object.defineProperty(process, 'platform', { get() { return 'plan9' }, configurable: true })");
    CHECK(holds("process.platform === 'plan9'"));
    js("'use strict'; Object.defineProperty(process, 'fixed', { value: 1 }); process.fixed = 2");
    CHECK(threw("TypeError"));
    CHECK(holds("(child => { child.version = 1; child.fresh = 2; return child.version === 1 && child.fresh === 2 && process.version === 'v26.12.1' && !('fresh' in process) })(Object.create(process))"));
    CHECK(holds("Reflect.set(process, 'fresh', 1, describe) && describe.fresh === 1 && !('fresh' in process)"));
    CHECK(holds("({ ...process }).pid === process.pid && Object.assign({}, process).version === process.version"));
    calls[0] = 0;
}

static void a_setter_above_it_is_found(void)
{
    js("globalThis.above = Object.getPrototypeOf(process); Object.defineProperty(above, 'watched', { set(value) { this.seen = value }, configurable: true })");
    js("process.watched = 5");
    CHECK(holds("process.seen === 5 && !Object.hasOwn(process, 'watched') && delete above.watched && delete process.seen"));
    js("Object.setPrototypeOf(process, null); process.alone = 1");
    CHECK(holds("process.alone === 1 && Object.getPrototypeOf(process) === null && process.version === 'v26.12.1'"));
    js("Object.setPrototypeOf(process, above); delete process.alone");
}

static void redefined_properties_keep_their_place(void)
{
    js("globalThis.around = () => ['argv', 'ppid', 'title', 'mainModule'].map(name => {"
       " const all = Reflect.ownKeys(process).map(String), at = all.indexOf(name); return `${all[at - 1]},${at},${all[at + 1]}` }).join(' ');"
       "globalThis.placed = around()");
    CHECK(holds("/^arch,\\d+,argv0 platform,\\d+,reallyExit stdout,\\d+,umask kill,\\d+,memoryUsage$/.test(placed)"));
    js("Object.defineProperty(process, 'argv', { enumerable: false }); process.ppid = 1; process.mainModule = 2;"
       "Object.defineProperty(process, 'title', { get() { return 'x' }, configurable: true })");
    CHECK(holds("around() === placed"));
    CHECK(holds("delete process.ppid && ((process.ppid = 3), Object.getOwnPropertyNames(process).at(-1) === 'ppid')"));
    CHECK(holds("Reflect.deleteProperty(process, 'exitCode') === false && Reflect.ownKeys(process).indexOf('exitCode') < Reflect.ownKeys(process).indexOf('features')"));
    CHECK(holds("delete process.version && ((process.version = 4), Object.getOwnPropertyNames(process).at(-1) === 'version')"));
    calls[0] = 0;
}

static void other_emitters_stay_ordinary(void)
{
    LkValue other = bindgen_create(ctx, &bindgen_class_EventEmitter, LK_EMPTY, NULL);
    give("other", other);
    js("'use strict'; other.a = 1; other.b = 2; other.a = 3; Object.defineProperty(other, 'c', { get() { return 4 }, configurable: true })");
    CHECK(holds("Object.keys(other).join() === 'a,b' && other.a === 3 && other.c === 4 && delete other.b && !('b' in other) && other.version === undefined"));
    CHECK(holds("typeof other.on === 'function' && Object.isFrozen(Object.freeze(other)) && !Reflect.set(other, 'z', 1) && !('z' in other)"));
    CHECK(Bun__Bindgen__EventEmitterMemberFunction__defineAsEventsOf(ctx, other, js("globalThis.holder = {}")));
    CHECK(holds("holder._events === other"));
    CHECK(!Bun__Bindgen__EventEmitterMemberFunction__defineAsEventsOf(ctx, other, js("Object.freeze({})")));
    CHECK(threw("TypeError"));
}

static void listeners_are_told_to_native_code(void)
{
    CHECK(holds("process.on('SIGINT', print = () => {}) === process"));
    js("process.off('SIGINT', print); process.on('\\u4e16', print)");
    CHECK(noted("+SIGINT;-SIGINT;+\xe4\xb8\x96;"));
    CHECK(holds("process.listenerCount('warning') === 1 && process.emit('warning', 'text') && warned[0] === process && warned[1] === 'text'"));
}

static void streams_are_made_at_the_first_read(void)
{
    CHECK(holds("isStandard({}) === undefined"));
    CHECK(noted(""));
    CHECK(holds("(s => s.process === process && s.fd === 1 && s.isTTY === true && s.type === 1 && s === process.stdout)(process.stdout)"));
    CHECK(noted("sync(sink1);"));
    CHECK(holds("isStandard(process.stdout) === true && isStandard({}) === undefined"));
    CHECK(holds("process.stderr.fd === 2 && process.stderr.isTTY === false && isStandard(process.stderr) === true && isStandard({}) === false"));
    CHECK(noted("sync(sink2);"));
    CHECK(holds("process.stdin.fd === 0 && process.stdin.type === 1"));
}

static void the_global_process_is_read_as_in_bun(void)
{
    js("globalThis.reads = 0; globalThis.genuine = process; globalThis.answered = genuine;"
       "globalThis.declared = Object.getOwnPropertyDescriptor(globalThis, 'process');"
       "Object.defineProperty(globalThis, 'process', { get() { reads++; return answered }, configurable: true });"
       "globalThis.readsFor = asked => { reads = 0; const answer = isStandard(asked); return `${answer} ${reads}` }");
    CHECK(holds("readsFor({}) === 'undefined 1'"));
    js("genuine.stdout; genuine.stderr");
    CHECK(holds("readsFor({}) === 'false 1' && readsFor(genuine.stderr) === 'true 1' && readsFor(genuine.stdout) === 'true 1'"));
    js("Object.defineProperty(genuine, 'stdout', { get() { return 1 }, configurable: true })");
    CHECK(holds("readsFor({}) === 'false 2' && readsFor(1) === 'true 1'"));
    js("delete genuine.stdout");
    CHECK(holds("readsFor({}) === 'false 2'"));
    js("answered = { stdout: 3, stderr: 4 }");
    CHECK(holds("readsFor({}) === 'false 2' && readsFor(4) === 'true 2'"));
    js("Object.defineProperty(globalThis, 'process', declared)");
}

static bool value_is_made(JSValueConst properties, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    bool made = lk_lazy_is_made(ctx, properties, atom);
    JS_FreeAtom(ctx, atom);
    return made;
}

static void its_properties_are_listed_without_being_made(void)
{
    JSValueConst process = lk_decode(Bun__Process__object(ctx));
    JSValueConst properties = lk_process_properties(ctx, process);
    CHECK(JS_VALUE_GET_PTR(properties) != JS_VALUE_GET_PTR(process));
    JSPropertyEnum *names;
    uint32_t count;
    CHECK(JS_GetOwnPropertyNames(ctx, &names, &count, properties, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0 && count > 10);
    JS_FreePropertyEnum(ctx, names, count);
    CHECK(!value_is_made(properties, "stdin") && !value_is_made(properties, "argv") && noted(""));
    CHECK(holds("process.argv.length >= 0"));
    CHECK(value_is_made(properties, "argv") && !value_is_made(properties, "stdin"));
    CHECK(JS_VALUE_GET_PTR(lk_process_properties(ctx, properties)) == JS_VALUE_GET_PTR(properties));
    calls[0] = 0;
}

static void a_stream_that_fails_is_undefined(void)
{
    js("globalThis.streamsFail = true");
    CHECK(holds("process.stdout === undefined && process.stdout === undefined"));
    CHECK(noted("report(Error: no stream);"));
    js("globalThis.flagsFail = true");
    CHECK(holds("process.allowedNodeEnvironmentFlags === undefined"));
    CHECK(noted("report(Error: no flags);"));
    js("process.stderr = 1");
    CHECK(holds("isStandard(1) === true && isStandard(2) === false"));
}

static void streams_of_a_worker(void)
{
    js("globalThis.ports = ['p0', 'p1', 'p2']");
    CHECK(holds("process.stdin.port === 'p0' && process.stdout.port === 'p1' && process.stderr.port === 'p2' && process.stderr.process === process"));
    CHECK(holds("!('_debugEnd' in process) && '_exiting' in process"));
    CHECK(noted("created;"));
}

static LkValue write_warning(const char *text, const char *file)
{
    LkValue arguments[] = { js(text), file ? js(file) : LK_UNDEFINED };
    LkCallFrame frame = { .ctx = ctx, .argc = 2, .argv = arguments };
    return Bun__Process__writeWarning(ctx, &frame);
}

/// Whether a warning reaches the file of errors with exactly these bytes.
static bool goes_to_the_file_of_errors(const char *text, const char *file, bool has_stream, const char *expected)
{
    LkValue arguments[] = { js(text), js(file) };
    LkCallFrame frame = { .ctx = ctx, .argc = 2, .argv = arguments };
    int ends[2];
    CHECK(pipe(ends) == 0);
    fflush(stderr);
    int before = dup(STDERR_FILENO);
    dup2(ends[1], STDERR_FILENO);
    close(ends[1]);
    LkValue result = process_write_warning(ctx, &frame, has_stream);
    dup2(before, STDERR_FILENO);
    close(before);
    char written[256];
    size_t length = 0;
    ssize_t count;
    while (length < sizeof(written) && (count = read(ends[0], written + length, sizeof(written) - length)) > 0)
        length += count;
    close(ends[0]);
    return result == LK_UNDEFINED && length == strlen(expected) && !memcmp(written, expected, length);
}

static void warnings_are_written(void)
{
    can_append = true;
    CHECK(write_warning("'kept'", "'/log'") == LK_UNDEFINED);
    CHECK(noted("append(/log,kept);"));
    CHECK(!lk_process_writes_warnings_itself());
    can_append = false;
    CHECK(goes_to_the_file_of_errors("'direct \\u4e16\\n'", "true", true, "direct \xe4\xb8\x96\n") && noted(""));
    CHECK(goes_to_the_file_of_errors("'no stream\\n'", "'/log'", false, "no stream\n") && noted("append(/log,no stream\n);"));
    can_append = true;
    CHECK(goes_to_the_file_of_errors("'kept'", "'/log'", false, "") && noted("append(/log,kept);"));
    can_append = false;
    CHECK(write_warning("Symbol()", "true") == LK_EMPTY && threw("TypeError"));
    CHECK(write_warning("'text'", "'/log'") == LK_UNDEFINED);
    CHECK(noted("append(/log,text);"));
    CHECK(write_warning("'more'", "''") == LK_UNDEFINED && write_warning("'\\u4e16'", NULL) == LK_UNDEFINED);
    CHECK(noted("") && holds("process.stderr.written === 'textmore\\u4e16'"));
    CHECK(write_warning("Symbol()", "'/log'") == LK_EMPTY && threw("TypeError"));
    js("process.stderr = { write: 5 }");
    CHECK(write_warning("'text'", NULL) == LK_EMPTY && threw("TypeError"));
    CHECK(holds("thrown.message === 'process.stderr.write is not a function'"));
}

static void ticks_go_to_the_queue_of_the_thread(void)
{
    CHECK(holds("!Object.hasOwn(process.nextTick, 'prototype')"));
    CHECK(holds("typeof process.nextTick === 'function' && process.nextTick === process.nextTick"));
    CHECK(lk_next_tick_queue(ctx) == js("process.nextTick.queue") && Bun__Process__nextTickQueue(ctx) == js("process.nextTick.queue"));
    JSContext *derived = lk_context_create(rt, the_vm);
    CHECK(Bun__Process__nextTickQueue(derived) == LK_EMPTY && Bun__Process__object(derived) == js("process"));
    lk_context_destroy(derived);
    JSContext *shadow = lk_realm_create_shadow(ctx);
    CHECK(shadow && !lk_realm_is_main(shadow) && lk_realm_is_main(ctx) && Bun__Process__nextTickQueue(shadow) == LK_EMPTY);
    lk_context_destroy(shadow);
}

static void built_in_modules(void)
{
    CHECK(holds("process.getBuiltinModule('fs').loaded && process.getBuiltinModule('bun').required === 'bun'"));
    CHECK(noted("load(node:fs);"));
    CHECK(holds("process.getBuiltinModule('nothing') === undefined && process.getBuiltinModule('esm') === undefined && process.getBuiltinModule('') === undefined"));
    js("process.getBuiltinModule(5)");
    CHECK(threw("TypeError"));
    js("process.getBuiltinModule()");
    CHECK(threw("TypeError"));
}

static void bindings(void)
{
    bindings_made = 0;
    give("natives", lk_builtins_natives(ctx));
    CHECK(holds("process.binding('constants') === natives.processBindingConstants && process.binding('constants') === natives.processBindingConstants"));
    CHECK(holds("['uv', 'natives', 'buffer', 'fs', 'constants', 'http_parser'].every(name => process.binding(name).binding === name && process.binding(name) === process.binding(name))"));
    CHECK(bindings_made == 6);
    CHECK(holds("process.binding('config').bits === 64 && process.binding('crypto/x509').isX509Certificate() === false && process.binding('tty_wrap').binding === 'tty_wrap'"));
    CHECK(holds("process.binding('util').required === 'node:util/types'"));
    js("process.binding('zlib')");
    CHECK(threw("Error") && holds("thrown.message.startsWith('process.binding(\"zlib\") is not ') && thrown.message.endsWith(' a reproducible code sample.')"));
    js("process.binding('stream_wrap')");
    CHECK(threw("Error") && holds("thrown.message.endsWith('/issues/4957')"));
    js("process.binding()");
    CHECK(threw("Error") && holds("thrown.message === 'No such module: undefined'"));
    js("process.binding('fs\\0other')");
    CHECK(threw("Error") && holds("thrown.message === 'No such module: fs\\0other' && thrown.code === undefined"));
    js("process.binding('\\u4e16'.repeat(400))");
    CHECK(threw("Error") && holds("thrown.message === 'No such module: ' + '\\u4e16'.repeat(400)"));
    js("process.binding('a'.repeat(400))");
    CHECK(threw("Error") && holds("thrown.message === 'No such module: ' + 'a'.repeat(400) && thrown.message.length === 416"));
    js("process.binding(Symbol())");
    CHECK(threw("TypeError"));
    CHECK(noted(""));
    Bun__Node__ProcessPendingDeprecation = true;
    evaluate(ctx, "process.binding('uv')");
    CHECK(noted(""));
    js("process.binding('uv'); process.binding('uv')");
    CHECK(noted("warning(DeprecationWarning,DEP0111);"));
    Bun__Node__ProcessPendingDeprecation = false;
}

static void the_channel_to_the_parent(void)
{
    CHECK(holds("process.channel.channel === true && process.send() === 'IpcHost_jsSend' && process.send.length === 1 && process.disconnect.name === 'disconnect'"));
    js("process.disconnect()");
    CHECK(noted("created;error(ERR_IPC_DISCONNECTED);"));
    is_connected = true;
    js("process.disconnect()");
    CHECK(noted("close;"));
    channel_is_left_out = true;
    CHECK(holds("(() => { try { process.disconnect(); return false } catch (error) { return error.message === 'left out' } })()"));
    CHECK(noted(""));
    channel_is_left_out = false;
    is_connected = false;
    lk_process_open_cluster_channel(ctx);
    CHECK(noted("channel;"));
}

static void the_main_module(void)
{
    CHECK(holds("process.mainModule.id === '/main.js'"));
    js("Bun.main = '/other.js'");
    CHECK(holds("process.mainModule.id === '/main.js'"));
}

static void the_main_module_of_a_test(void)
{
    CHECK(holds("describe('mainModule') === 'mainModule c-e get mainModule/0 set mainModule/1'"));
    CHECK(holds("process.mainModule.id === '/main.js' && ((Bun.main = '/other.js'), process.mainModule.id === '/other.js')"));
    js("globalThis.named = Object.getOwnPropertyNames(process).join(); process.mainModule = 5; Bun.main = '/main.js'");
    CHECK(holds("process.mainModule === 5 && describe('mainModule') === 'mainModule cwe number'"));
    CHECK(holds("Object.getOwnPropertyNames(process).join() === named"));
    CHECK(holds("(at => named.split(',').slice(at - 1, at + 2).join() === 'kill,mainModule,memoryUsage')(named.split(',').indexOf('mainModule'))"));
}

static void arguments_are_made_anew(void)
{
    argvs = 0;
    Bun__Process__resetArgv(ctx);
    CHECK(argvs == 0);
    CHECK(holds("process.argv[1] === 'main1.js' && process.argv === process.argv"));
    Bun__Process__resetArgv(ctx);
    CHECK(holds("process.argv[1] === 'main2.js' && Bun.argv === process.argv"));
    js("delete process.argv");
    argvs = 0;
    Bun__Process__resetArgv(ctx);
    CHECK(argvs == 0 && holds("!('argv' in process)"));
}

static void flags_are_shown(void)
{
    CHECK(holds("process.noDeprecation === true && process.throwDeprecation === undefined && describe('noDeprecation') === 'noDeprecation c-e boolean'"));
    js("process.noDeprecation = false; process.throwDeprecation = 1");
    CHECK(holds("process.noDeprecation === true && process.throwDeprecation === 1"));
}

static void members_and_equality(void)
{
    EncodedSlice name = { (const unsigned char *)"key", 3 };
    CHECK(Bun__Process__readMember(ctx, js("({ key: 5 })"), &name, false) == js("5"));
    CHECK(Bun__Process__readMember(ctx, js("({ [Symbol.for('key')]: 6 })"), &name, true) == js("6"));
    CHECK(Bun__Process__readMember(ctx, js("({ get key() { throw new TypeError('no') } })"), &name, false) == LK_EMPTY && threw("TypeError"));
    CHECK(Bun__Process__isLooselyEqual(ctx, js("'5'"), js("5")) && !Bun__Process__isLooselyEqual(ctx, js("'6'"), js("5")));
    CHECK(!Bun__Process__isLooselyEqual(ctx, js("({ valueOf() { throw new TypeError('no') } })"), js("5")) && threw("TypeError"));
    CHECK(!Bun__Process__mustNotRunScript(ctx));
    JS_ThrowTypeError(ctx, "on its way");
    CHECK(Bun__Process__mustNotRunScript(ctx) && threw("TypeError"));
    CHECK(JS_IsFunction(ctx, lk_decode(Bun__Process__internalFunction(ctx, 0))) && !Bun__Process__isLeftOut(js("print")) && !Bun__Process__isSignalOfEngine(ctx, SIGTRAP));
}

static void memory_is_counted(void)
{
    ProcessHeapUsage before;
    ProcessHeapUsage after;
    vm_runtime(rt)->used_at_collection = 0;
    Bun__Process__heapUsage(ctx, &before);
    CHECK(before.used == before.total);
    size_t collected = JSC__VM__runGC(rt, true);
    Bun__Process__heapUsage(ctx, &before);
    CHECK(before.used == collected);
    js("globalThis.kept = [new ArrayBuffer(1 << 20), new Uint8Array(4096), new SharedArrayBuffer(16)]");
    Bun__Process__heapUsage(ctx, &after);
    CHECK(after.array_buffers - before.array_buffers == (1 << 20) + 4096 + 16);
    CHECK(after.used == collected);
    JSC__VM__runGC(rt, true);
    Bun__Process__heapUsage(ctx, &after);
    CHECK(after.used >= collected + (1 << 20));
    CHECK(before.used > 0 && before.total >= before.used && after.total >= after.used);
    size_t resident = 0;
    size_t peak = 0;
    CHECK(getRSS(&resident) == 0 && getPeakRSS(&peak) == 0 && resident > 1 << 20 && peak > 1 << 20);
    js("delete globalThis.kept");
}

static void handlers_run_in_the_realm(void)
{
    JS_SetAsyncContext(rt, JS_NewInt32(ctx, 7));
    uint32_t previously = 0;
    LkValue previous = Bun__ErrorHandlerContext__enterRealm(ctx, &previously);
    CHECK(previously == 5 && entered_context == 1);
    CHECK(lk_peek(rt->async_context) == js("7"));
    JS_SetAsyncContext(rt, JS_NewInt32(ctx, 8));
    Bun__ErrorHandlerContext__leaveRealm(ctx, previous, previously);
    CHECK(entered_context == 5 && lk_peek(rt->async_context) == js("7"));
    JS_SetAsyncContext(rt, JS_UNDEFINED);
}

static void it_inherits_from_the_emitter_of_node(void)
{
    js("globalThis.nodes = { fromNode: true }; inherit(nodes)");
    CHECK(holds("process.fromNode === true && Object.getPrototypeOf(Object.getPrototypeOf(process)) === nodes"));
    js("inherit(nodes); inherit(5); inherit()");
    CHECK(holds("Object.getPrototypeOf(Object.getPrototypeOf(process)) === nodes"));
    js("inherit(process)");
    CHECK(holds("Object.getPrototypeOf(Object.getPrototypeOf(process)) === nodes"));
    CHECK(noted(""));
    js("reportUncaught(new Error('late'))");
    CHECK(noted("report(Error: late);"));
}

static int signals;

static void on_signal(int number)
{
    signals += number;
}

static void signals_go_to_the_kernel(void)
{
    struct sigaction action = { .sa_handler = on_signal };
    struct sigaction previous;
    struct sigaction by_default = { .sa_handler = SIG_DFL };
    struct sigaction saved_action;
    sigset_t user_signal;
    sigset_t saved_mask;
    sigemptyset(&user_signal);
    sigaddset(&user_signal, SIGUSR1);
    CHECK(sigaction(SIGUSR1, &by_default, &saved_action) == 0 && pthread_sigmask(SIG_UNBLOCK, &user_signal, &saved_mask) == 0);
    CHECK(Bun__setSignalAction(SIGUSR1, &action, &previous) == 0 && previous.sa_handler == SIG_DFL);
    raise(SIGUSR1);
    CHECK(signals == SIGUSR1);
    Bun__setDefaultSignalAction(SIGUSR1);
    CHECK(Bun__setSignalAction(SIGUSR1, NULL, &previous) == 0 && previous.sa_handler == SIG_DFL);
    CHECK(!Bun__mayReportOwnCrash(SIGSEGV));
    CHECK(sigaction(SIGUSR1, &saved_action, NULL) == 0 && pthread_sigmask(SIG_SETMASK, &saved_mask, NULL) == 0);
}

static void a_refused_change_leaves_exit_code_live(void)
{
    exit_code = LK_UNDEFINED;
    js("Object.defineProperty(process, 'exitCode', { enumerable: false })");
    CHECK(threw("TypeError"));
    js("process.exitCode = 3");
    CHECK(exit_code == js("3"));
    js("Object.defineProperty(process, 'exitCode', { get() { return 1 } })");
    CHECK(threw("TypeError"));
    js("process.exitCode = 4");
    CHECK(exit_code == js("4"));
    js("Object.seal(process)");
    CHECK(!JS_HasException(ctx) && holds("Object.isSealed(process)"));
    js("process.exitCode = 5");
    CHECK(exit_code == js("5") && holds("process.exitCode === 5"));
    exit_code = LK_UNDEFINED;
    calls[0] = 0;
}

static void it_can_be_frozen(void)
{
    js("Object.freeze(process)");
    CHECK(!JS_HasException(ctx) && holds("Object.isFrozen(process)"));
    CHECK(noted("created;sync(sink2);sync(sink1);"));
    CHECK(holds("!Object.isExtensible(process) && !Reflect.set(process, 'fresh', 1) && !('fresh' in process)"));
    js("'use strict'; process.fresh = 1");
    CHECK(threw("TypeError"));
    CHECK(holds("!Reflect.set(process, 'version', 1) && process.version === 'v26.12.1' && !Reflect.defineProperty(process, 'fresh', { value: 1 })"));
}

static void constants_that_throw_are_read_again(void)
{
    give("natives", lk_builtins_natives(ctx));
    constants_fail = true;
    js("process.binding('constants')");
    CHECK(threw("RangeError") && !constants_fail);
    CHECK(holds("process.binding('constants').binding === 'constants' && process.binding('constants') === natives.processBindingConstants"));
}

static void it_can_fail_to_be_made(void)
{
    emitter_fails = true;
    js("process");
    CHECK(threw("TypeError") && Bun__Process__objectIfCreated(ctx) == LK_EMPTY);
    CHECK(noted("") && holds("thrown.message === 'no emitter'"));
    creation_fails = true;
    js("process");
    CHECK(threw("TypeError") && Bun__Process__objectIfCreated(ctx) == LK_EMPTY);
    CHECK(noted("created;"));
    creation_fails = false;
    has_warning_listener = false;
    CHECK(holds("process.listenerCount('warning') === 0 && process.version === 'v26.12.1'"));
    CHECK(noted("created;"));
    has_warning_listener = true;
}

static void a_realm_for_each_test_file(void)
{
    js("process.mine = 1; process.on('exit', () => {})");
    calls[0] = 0;
    size_t mark = lk_scope_open(runtime);
    ctx = Zig__GlobalObject__createForTestIsolation(ctx);
    lk_scope_close(runtime, mark);
    CHECK(Bun__Process__objectIfCreated(ctx) == LK_EMPTY);
    CHECK(holds("process.mine === undefined && process.version === 'v26.12.1' && process.listenerCount('exit') === 0"));
    CHECK(noted("created;"));
}

static void prepare(void)
{
    static const struct {
        const char *name;
        LkHostFunction *function;
    } functions[] = {
        { "isStandard", jsFunctionIsStandardOutputStream },
        { "inherit", jsFunctionMakeProcessInheritFrom },
        { "reportUncaught", jsFunctionReportUncaughtException },
    };
    for (size_t i = 0; i < countof(functions); i++)
        give(functions[i].name, lk_own(ctx, lk_new_host_function(ctx, functions[i].name, 1, functions[i].function, false)));
    js("globalThis.print = undefined");
}

/// Each group has an engine instance of its own.
static void run_group(const char *name, void (*const *cases)(void), size_t count)
{
    start();
    int before = failures;
    for (size_t i = 0; i < count; i++) {
        size_t mark = lk_scope_open(runtime);
        if (!i)
            prepare();
        cases[i]();
        if (JS_HasException(ctx)) {
            printf("FAIL case %zu of \"%s\" left an exception pending\n", i, name);
            failures++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        lk_scope_close(runtime, mark);
        collect();
    }
    calls[0] = 0;
    end();
    printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
}

#define GROUP(name, ...)                                     \
    do {                                                     \
        static void (*const cases[])(void) = { __VA_ARGS__ }; \
        run_group(name, cases, countof(cases));              \
    } while (0)

int main(void)
{
    GROUP("the object", it_is_made_once, it_has_the_properties_of_bun, functions_reach_native_code, plain_values, accessors_are_those_of_bun, live_properties_ask_each_time);
    GROUP("accessors", define_describe, accessors_can_be_redefined);
    GROUP("changes", it_is_made_once, it_has_the_properties_of_bun, a_setter_above_it_is_found, other_emitters_stay_ordinary);
    GROUP("the report", it_is_made_once, the_report_describes_the_process);
    GROUP("places", it_is_made_once, redefined_properties_keep_their_place);
    GROUP("listeners", it_is_made_once, listeners_are_told_to_native_code, it_inherits_from_the_emitter_of_node);
    GROUP("streams", it_is_made_once, streams_are_made_at_the_first_read, warnings_are_written);
    GROUP("streams that fail", it_is_made_once, a_stream_that_fails_is_undefined);
    GROUP("listed", it_is_made_once, its_properties_are_listed_without_being_made);
    GROUP("the global process", it_is_made_once, the_global_process_is_read_as_in_bun);
    GROUP("modules", it_is_made_once, ticks_go_to_the_queue_of_the_thread, built_in_modules, bindings, the_main_module, arguments_are_made_anew);
    GROUP("constants that fail", it_is_made_once, constants_that_throw_are_read_again);
    GROUP("what Rust calls", it_is_made_once, members_and_equality, memory_is_counted, handlers_run_in_the_realm, signals_go_to_the_kernel);
    GROUP("replaced before it is read", it_is_made_once, define_describe, the_program_can_change_it);
    GROUP("listed for each realm", every_realm_lists_its_process_and_makes_none);
    GROUP("frozen", it_can_be_frozen);
    GROUP("sealed", a_refused_change_leaves_exit_code_live);
    GROUP("creation fails", it_can_fail_to_be_made);
    GROUP("something is pending", it_is_made_although_something_is_pending, what_is_pending_stays_as_it_was_thrown);
    GROUP("a function cannot be made", a_function_that_cannot_be_made_is_an_exception);
    GROUP("a realm for each test file", it_is_made_once, a_realm_for_each_test_file);
    is_node_worker = true;
    GROUP("a worker", streams_of_a_worker);
    is_node_worker = false;
    has_channel = true;
    GROUP("a channel", the_channel_to_the_parent);
    has_channel = false;
    isBunTest = true;
    GROUP("a test", define_describe, the_main_module_of_a_test);
    isBunTest = false;
    Bun__Node__ProcessNoDeprecation = true;
    GROUP("flags", define_describe, flags_are_shown);
    if (title)
        lk_impl_deref(title);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
