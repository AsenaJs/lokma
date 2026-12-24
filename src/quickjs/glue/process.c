#include "../realm.h"
#include "promise.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <signal.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <features.h>
#endif
#ifdef __GLIBC__
#include <gnu/libc-version.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#ifdef __FreeBSD__
#include <sys/sysctl.h>
#include <sys/user.h>
#endif

/// `BindgenBytes` of bindgen.h.
typedef struct ProcessBytes {
    const uint8_t *data;
    size_t length;
} ProcessBytes;

/// `HeapUsage` in src/runtime/node/node_process_usage.rs.
typedef struct ProcessHeapUsage {
    size_t total;
    size_t used;
    size_t external;
    size_t array_buffers;
} ProcessHeapUsage;

/// What `Bun__resolveAndFetchBuiltinModule` fills in, of which only the tag is read. The layout is that of
/// `ErrorableResolvedSource` in src/jsc/Errorable.rs.
typedef struct ProcessFetchedModule {
    _Alignas(8) uint8_t before[72];
    uint32_t tag;
    uint8_t after[68];
} ProcessFetchedModule;
_Static_assert(sizeof(ProcessFetchedModule) == 144, "the size of ErrorableResolvedSource");

typedef struct BindgenClass BindgenClass;
extern const BindgenClass bindgen_class_EventEmitter;
LkValue bindgen_create(JSContext *ctx, const BindgenClass *type, LkValue prototype, void *wrapped);
void *bindgen_payload(LkValue v, const BindgenClass *type);
void Bun__Bindgen__EventEmitter__initializePayload(JSContext *ctx, void *payload);
LK_JS_CALL LkValue Bun__Bindgen__EventEmitterMemberFunction__installListener(JSContext *ctx, LkValue self, ProcessBytes name, LkValue listener);
LK_JS_CALL LkValue Bun__Bindgen__GlobalScopeMemberFunction__stdioPorts(JSContext *ctx);
const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context);

void Bun__Process__didCreate(JSContext *ctx, LkValue emitter_prototype);
LkValue Bun__Process__createDefaultWarningListener(JSContext *ctx);
LkValue Bun__AsyncContext__currentStores(JSContext *ctx);
void Bun__Process__didChangeListeners(JSContext *ctx, const BunString *event, bool is_added);
void Bun__Process__emitWarning(JSContext *ctx, LkValue warning, LkValue type, LkValue code, LkValue ctor);
LkValue Bun__Process__createNextTick(JSContext *ctx);
LkValue Bun__Process__getExitCode(JSContext *ctx);
bool Bun__Process__setExitCode(JSContext *ctx, LkValue code);
bool Bun__Process__hasCaptureCallback(JSContext *ctx);
void Bun__Process__openChannelOfClusterWorker(JSContext *ctx);
LkValue Bun__Process__createArgv(JSContext *ctx);
LkValue Bun__Process__createArgv0(JSContext *ctx);
LkValue Bun__Process__createExecArgv(JSContext *ctx);
LkValue Bun__Process__getExecPath(JSContext *ctx);
LkValue Bun__Process__getEval(JSContext *ctx);
BunString Bun__Process__getTitle(JSContext *ctx);
void Bun__Process__setTitle(JSContext *ctx, const BunString *title);
int32_t Bun__Process__getStdinFdType(void *bun_vm, int descriptor);
void Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(JSContext *ctx, LkValue sink);
void Process__emitErrorEvent(JSContext *ctx, LkValue error);
bool Bun__GlobalObject__hasIPC(JSContext *ctx);
bool Bun__GlobalObject__connectedIPC(JSContext *ctx);
void Bun__closeChildIPC(JSContext *ctx);
bool Bun__Node__appendToFile(const uint8_t *path, size_t path_length, const uint8_t *bytes, size_t length);
void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
bool Bun__resolveAndFetchBuiltinModule(const BunString *specifier, ProcessFetchedModule *result);
LkValue Bun__V__validateString(JSContext *ctx, LkValue value, const char *literal, LkValue name);
uint32_t Bun__VirtualMachine__replaceEnteredContext(void *bun_vm, uint32_t context);
bool Bun__VM__isNodeWorker(void);
size_t Bun__ramSize(void);
extern const char *Bun__version;
extern const char *Bun__version_sha;
extern const char *Bun__githubURL;
extern const char *Bun__reported_node_version;
extern const char *Bun__reported_node_abi_version;
extern const char *Bun__reported_node_v8_version;
const char *Bun__sqlite3_version(void);
const char *Bun__typescript_version(void);
extern int32_t bun_stdio_tty[3];
extern bool isBunTest;
extern bool Bun__Node__ProcessNoDeprecation;
extern bool Bun__Node__ProcessNoWarnings;
extern bool Bun__Node__ProcessTraceWarnings;
extern bool Bun__Node__ProcessTraceDeprecation;
extern bool Bun__Node__ProcessPendingDeprecation;
extern bool Bun__Node__ProcessThrowDeprecation;

LkValue bindgen_NodeProcess_jsAbort(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsAssert(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsAvailableMemory(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsChdir(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsConstrainedMemory(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsCpuUsage(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsCwd(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsExecve(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsGetegid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsGeteuid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsGetgid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsGetgroups(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsGetuid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsHrtime(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsHrtimeBigint(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsInitgroups(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsKill(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsMemoryUsage(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsMemoryUsageRss(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsReallyKill(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsResourceUsage(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSetSourceMapsEnabled(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSetegid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSeteuid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSetgid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSetgroups(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsSetuid(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsThreadCpuUsage(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsUmask(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_NodeProcess_jsUptime(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsEmitWarning(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsExit(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsFatalException(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsHasUncaughtExceptionCaptureCallback(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsOpenStdin(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsReallyExit(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsRef(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsSetUncaughtExceptionCaptureCallback(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_Process_jsUnref(JSContext *ctx, LkCallFrame *frame);
LkValue bindgen_IpcHost_jsSend(JSContext *ctx, LkCallFrame *frame);
LkValue Process_functionDlopen(JSContext *ctx, LkCallFrame *frame);
LkValue jsIsX509Certificate(JSContext *ctx, LkCallFrame *frame);

LkValue Bun__ProcessBinding__create(JSContext *ctx, uint8_t binding);
LkValue ProcessBindingHTTPParser__create(JSContext *ctx);
LkValue createNodeTTYWrapObject(JSContext *ctx);
LkValue lk_builtins_natives(JSContext *ctx);

int32_t lk_builtin_module_id(const char *name, size_t length);
LkValue lk_builtin_module_for_program(JSContext *ctx, uint32_t id);
LkValue lk_builtin_function(JSContext *ctx, const char *name);
extern const uint32_t lk_builtin_module_count;
JSValue lk_module_require_map(JSContext *ctx);
JSValue lk_module_create_require(JSContext *ctx, JSValueConst path);
JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message);
JSValue lk_error_call_stack(JSContext *ctx);
JSValue lk_process_env(JSContext *ctx);

size_t lk_vm_used_at_collection(JSRuntime *rt);
size_t JSC__VM__heapCapacity(JSRuntime *rt);
size_t JSC__VM__extraMemorySize(JSRuntime *rt);

/// Where `process` keeps the state of a property that native code asks about: whether the program or a read has settled
/// what it holds.
enum {
    PROCESS_SETTLED_STDOUT,
    PROCESS_SETTLED_STDERR,
    PROCESS_SETTLED_ARGV,
    PROCESS_SETTLED_COUNT,
};

typedef enum ProcessBinding {
    PROCESS_BINDING_UV,
    PROCESS_BINDING_NATIVES,
    PROCESS_BINDING_BUFFER,
    PROCESS_BINDING_FS,
    PROCESS_BINDING_CONSTANTS,
    PROCESS_BINDING_HTTP_PARSER,
    PROCESS_BINDING_COUNT,
} ProcessBinding;

/// Of a realm that has made its `process`.
///
/// `process` is an instance of the native `EventEmitter`, and an object has one class. So its own properties are those of
/// `properties`, an object with lazy properties that script never gets: the methods of `process_methods` pass every
/// question on to it.
///
/// `initial` is what `properties` had when it was made, in order. A name keeps its place until the program deletes it,
/// whatever becomes of the property.
typedef struct ProcessRealm {
    struct list_head link;
    JSValue process;
    JSValue properties;
    JSPropertyEnum *initial;
    uint32_t initial_count;
    JSValue bindings[PROCESS_BINDING_COUNT];
    JSAtom settling_names[PROCESS_SETTLED_COUNT];
    bool settled[PROCESS_SETTLED_COUNT];
    bool has_warned_of_binding;
} ProcessRealm;

typedef struct ProcessRuntime {
    struct list_head realms;
} ProcessRuntime;

static const LkStateOps process_runtime_ops = { .size = sizeof(ProcessRuntime) };

static ProcessRuntime *process_runtime(JSRuntime *rt)
{
    ProcessRuntime *state = lk_runtime_state(rt, LK_UNIT_PROCESS, &process_runtime_ops);
    if (!state->realms.next)
        init_list_head(&state->realms);
    return state;
}

static void process_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ProcessRealm *realm = opaque;
    if (!realm->link.next)
        return;
    JS_MarkValue(rt, realm->process, mark);
    JS_MarkValue(rt, realm->properties, mark);
    for (int i = 0; i < PROCESS_BINDING_COUNT; i++)
        JS_MarkValue(rt, realm->bindings[i], mark);
}

static void process_realm_release(JSRuntime *rt, void *opaque)
{
    ProcessRealm *realm = opaque;
    if (!realm->link.next)
        return;
    ProcessRealm old = *realm;
    list_del(&realm->link);
    *realm = (ProcessRealm){ 0 };
    JS_FreeValueRT(rt, old.process);
    JS_FreeValueRT(rt, old.properties);
    for (int i = 0; i < PROCESS_BINDING_COUNT; i++)
        JS_FreeValueRT(rt, old.bindings[i]);
    for (int i = 0; i < PROCESS_SETTLED_COUNT; i++)
        JS_FreeAtomRT(rt, old.settling_names[i]);
    for (uint32_t i = 0; i < old.initial_count; i++)
        JS_FreeAtomRT(rt, old.initial[i].atom);
    js_free_rt(rt, old.initial);
}

static const LkStateOps process_realm_ops = {
    .size = sizeof(ProcessRealm),
    .mark = process_realm_mark,
    .release = process_realm_release,
};

/// NULL if the realm has not made its `process`.
static ProcessRealm *process_realm(JSContext *ctx)
{
    ProcessRealm *realm = lk_state(lk_realm_default(ctx), LK_UNIT_PROCESS, &process_realm_ops);
    return realm->link.next ? realm : NULL;
}

/// NULL for another instance of `EventEmitter`.
static ProcessRealm *process_realm_of(JSRuntime *rt, JSValueConst object)
{
    struct list_head *el;
    list_for_each(el, &process_runtime(rt)->realms) {
        ProcessRealm *realm = list_entry(el, ProcessRealm, link);
        if (JS_VALUE_GET_PTR(realm->process) == JS_VALUE_GET_PTR(object))
            return realm;
    }
    return NULL;
}

/// Calls `each` with the `process` of every realm that has made one. It makes none.
void lk_process_each(JSRuntime *rt, void (*each)(void *opaque, JSValueConst process), void *opaque)
{
    struct list_head *el;
    list_for_each(el, &process_runtime(rt)->realms)
        each(opaque, list_entry(el, ProcessRealm, link)->process);
}

/// The object that has the own properties of `object`, which is `object` itself unless it is a `process`. A look at how
/// one is defined there, and a list of their names, make no value.
JSValueConst lk_process_properties(JSContext *ctx, JSValueConst object)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    return realm ? realm->properties : object;
}

static void process_settle(ProcessRealm *realm, JSAtom name)
{
    for (int i = 0; i < PROCESS_SETTLED_COUNT; i++)
        if (realm->settling_names[i] == name)
            realm->settled[i] = true;
}

static int process_get_own(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    if (!realm)
        return false;
    JSValue properties = js_dup(realm->properties);
    int found = JS_GetOwnProperty(ctx, descriptor, properties, name);
    JS_FreeValue(ctx, properties);
    if (found > 0 && descriptor && (realm = process_realm_of(ctx->rt, object)))
        process_settle(realm, name);
    return found;
}

/// Makes no value, so nothing is settled either.
static int process_get_own_flags(JSContext *ctx, int *flags, JSValueConst object, JSAtom name)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    return realm ? JS_GetOwnPropertyFlagsInternal(ctx, flags, JS_VALUE_GET_OBJ(realm->properties), name) : false;
}

enum { PROCESS_INDICES, PROCESS_STRINGS, PROCESS_OTHERS, PROCESS_KINDS };

static int process_kind_of_name(JSContext *ctx, JSAtom name)
{
    uint32_t index;
    return JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_STRING ? PROCESS_OTHERS
        : JS_AtomIsArrayIndex(ctx, &index, name)            ? PROCESS_INDICES
                                                            : PROCESS_STRINGS;
}

/// The names that were there from the start come first, in their places of then, as if their properties had all been
/// ordinary ones from the start. The engine puts lazy properties last, and one that stops being lazy at the end of the
/// ordinary ones.
static int process_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *length, JSValueConst object)
{
    *names = NULL;
    *length = 0;
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    if (!realm)
        return 0;
    JSPropertyEnum *found;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &found, &count, realm->properties, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_PRIVATE_MASK) < 0)
        return -1;
    JSPropertyEnum *sorted = js_malloc(ctx, sizeof(*sorted) * (count + 1));
    if (!sorted) {
        JS_FreePropertyEnum(ctx, found, count);
        return -1;
    }
    uint32_t filled = 0;
    for (int pass = 0; pass < PROCESS_KINDS; pass++) {
        for (uint32_t k = 0; k < realm->initial_count; k++) {
            JSAtom name = realm->initial[k].atom;
            if (name == JS_ATOM_NULL || process_kind_of_name(ctx, name) != pass)
                continue;
            for (uint32_t i = 0; i < count; i++) {
                if (found[i].atom == name) {
                    sorted[filled++] = found[i];
                    found[i].atom = JS_ATOM_NULL;
                    break;
                }
            }
        }
        for (uint32_t i = 0; i < count; i++) {
            if (found[i].atom != JS_ATOM_NULL && process_kind_of_name(ctx, found[i].atom) == pass) {
                sorted[filled++] = found[i];
                found[i].atom = JS_ATOM_NULL;
            }
        }
    }
    js_free(ctx, found);
    *names = sorted;
    *length = count;
    return 0;
}

static int process_delete(JSContext *ctx, JSValueConst object, JSAtom name)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    if (!realm)
        return true;
    process_settle(realm, name);
    int deleted = JS_DeleteProperty(ctx, realm->properties, name, 0);
    for (uint32_t i = 0; deleted > 0 && i < realm->initial_count; i++) {
        if (realm->initial[i].atom == name) {
            JS_FreeAtom(ctx, name);
            realm->initial[i].atom = JS_ATOM_NULL;
        }
    }
    return deleted;
}

static int process_define(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    if (!realm)
        return JS_DefineProperty(ctx, object, name, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    if (!JS_VALUE_GET_OBJ(object)->extensible) {
        int found = JS_GetOwnProperty(ctx, NULL, realm->properties, name);
        if (found < 0)
            return -1;
        if (!found)
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "object is not extensible");
    }
    for (int i = PROCESS_SETTLED_STDOUT; i <= PROCESS_SETTLED_STDERR; i++) {
        if (realm->settling_names[i] != name || realm->settled[i])
            continue;
        JSValue stream = JS_GetProperty(ctx, object, name);
        if (JS_IsException(stream))
            return -1;
        JS_FreeValue(ctx, stream);
    }
    process_settle(realm, name);
    JSValue properties = js_dup(realm->properties);
    int result = JS_DefineProperty(ctx, properties, name, value, getter, setter, flags);
    JS_FreeValue(ctx, properties);
    return result;
}

/// An assignment does not make the value that it replaces.
static int process_set(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    ProcessRealm *realm = process_realm_of(ctx->rt, object);
    int found = realm ? JS_GetOwnProperty(ctx, NULL, realm->properties, name) : false;
    if (found < 0)
        return -1;
    JSValue next;
    JSValueConst target = receiver;
    if (found) {
        next = js_dup(realm->properties);
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(next), name);
        bool has_accessor = shape ? (shape->flags & JS_PROP_TMASK) == JS_PROP_GETSET : lk_lazy_is_accessor(ctx, next, name);
        bool is_receiver = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);
        if (is_receiver && !has_accessor) {
            process_settle(realm, name);
            target = next;
        }
    } else {
        JSObject *parent = JS_VALUE_GET_OBJ(object)->shape->proto;
        next = parent ? js_dup(JS_MKPTR(JS_TAG_OBJECT, parent)) : JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(next))
            return -1;
    }
    int result = JS_SetPropertyInternal2(ctx, next, name, js_dup(value), target, flags);
    JS_FreeValue(ctx, next);
    return result;
}

/// The class of `EventEmitter` gets them with the first `process` of an engine instance. For its other instances they do
/// what the engine does without them.
static const JSClassExoticMethods process_methods = {
    .get_own_property = process_get_own,
    .get_own_property_flags = process_get_own_flags,
    .get_own_property_names = process_names,
    .delete_property = process_delete,
    .define_own_property = process_define,
    .set_property = process_set,
};

/// Takes the exception that is pending and reports it. LK_EMPTY if it stays, because script has to stop.
static LkValue process_report(JSContext *ctx)
{
    if (!JS_HasException(ctx))
        return LK_UNDEFINED;
    if (JS_IsUncatchableError(ctx->rt->current_exception))
        return LK_EMPTY;
    Bun__reportUnhandledError(ctx, lk_own(ctx, JS_GetException(ctx)));
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

/// The names are those of the exports of src/js/builtins/ProcessObjectInternals.ts. What it throws is reported, and the
/// property that asked for it is `undefined` from then on.
static LkValue process_call_builtin(JSContext *ctx, const char *name, uint32_t argc, const LkValue *argv)
{
    LkValue function = lk_builtin_function(ctx, name);
    LkValue result = function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, lk_peek(ctx->global_obj), argc, argv);
    return result == LK_EMPTY ? process_report(ctx) : result;
}

static bool process_put(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

static LkValue process_finish(JSContext *ctx, JSValue object, bool is_complete)
{
    if (is_complete)
        return lk_own(ctx, object);
    JS_FreeValue(ctx, object);
    return LK_EMPTY;
}

static LkValue process_text(JSContext *ctx, const char *text)
{
    return lk_own(ctx, lk_new_utf8(ctx, text, strlen(text)));
}

typedef enum ProcessFieldKind {
    PROCESS_FIELD_NUMBER,
    PROCESS_FIELD_BOOLEAN,
    PROCESS_FIELD_TEXT,
    PROCESS_FIELD_NULL,
    PROCESS_FIELD_ARRAY,
    PROCESS_FIELD_OBJECT,
} ProcessFieldKind;

/// A property of an object that native code fills in.
typedef struct ProcessField {
    const char *name;
    ProcessFieldKind kind;
    union {
        double number;
        bool boolean;
        const char *text;
    };
} ProcessField;

#define PROCESS_NUMBER(key, value) { .name = key, .kind = PROCESS_FIELD_NUMBER, .number = value }
#define PROCESS_BOOLEAN(key, value) { .name = key, .kind = PROCESS_FIELD_BOOLEAN, .boolean = value }
#define PROCESS_TEXT(key, value) { .name = key, .kind = PROCESS_FIELD_TEXT, .text = value }
#define PROCESS_NOTHING(key) { .name = key, .kind = PROCESS_FIELD_NULL }
#define PROCESS_EMPTY_ARRAY(key) { .name = key, .kind = PROCESS_FIELD_ARRAY }
#define PROCESS_EMPTY_OBJECT(key) { .name = key, .kind = PROCESS_FIELD_OBJECT }

static JSValue process_field_value(JSContext *ctx, const ProcessField *field)
{
    switch (field->kind) {
    case PROCESS_FIELD_NUMBER:
        return JS_NewNumber(ctx, field->number);
    case PROCESS_FIELD_BOOLEAN:
        return JS_NewBool(ctx, field->boolean);
    case PROCESS_FIELD_TEXT:
        return lk_new_utf8(ctx, field->text, strlen(field->text));
    case PROCESS_FIELD_NULL:
        return JS_NULL;
    case PROCESS_FIELD_ARRAY:
        return JS_NewArray(ctx);
    case PROCESS_FIELD_OBJECT:
        return JS_NewObject(ctx);
    }
    abort();
}

static bool process_fill(JSContext *ctx, JSValueConst object, const ProcessField *fields, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (!process_put(ctx, object, fields[i].name, process_field_value(ctx, &fields[i])))
            return false;
    return true;
}

static JSValue process_object_of(JSContext *ctx, const ProcessField *fields, size_t count)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object) || process_fill(ctx, object, fields, count))
        return object;
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

static const char process_arch[] =
#if defined(__x86_64__)
    "x64";
#elif defined(__aarch64__)
    "arm64";
#else
#error "Unknown architecture"
#endif

static const char process_platform[] =
#if defined(__APPLE__)
    "darwin";
#elif defined(__ANDROID__)
    "android";
#elif defined(__linux__)
    "linux";
#elif defined(__FreeBSD__)
    "freebsd";
#elif defined(_WIN32)
    "win32";
#else
#error "Unknown platform"
#endif

/// Of libuv, which is linked only on Windows.
static const char process_libuv_version[] = "1.48.0";

/// The newest version of Node-API that an addon may ask for, and the one it gets without asking: `Napi::DEFAULT_NAPI_VERSION`.
enum { PROCESS_NODE_API_VERSION = 10 };

#define PROCESS_STRINGIFY_VALUE(value) #value
#define PROCESS_STRINGIFY(value) PROCESS_STRINGIFY_VALUE(value)

/// The same file that `src/bun_core/lokma_name.rs` and the npm package read.
static const char process_lokma_version[] =
#include "../../lokma/version.json"
    ;

/// Without `webkit`, which is not in the executable. `icu` is the version of its data and of `src/icu`. `zig` is the commit that the
/// runtime was ported from. `jit` is there where the JIT is built, and `off` if LOKMA_JIT=0 or the system does not let it work.
static LkValue process_versions(JSContext *ctx)
{
    char node_api[8];
    snprintf(node_api, sizeof(node_api), "%d", PROCESS_NODE_API_VERSION);
    const ProcessField fields[] = {
        PROCESS_TEXT("node", Bun__reported_node_version),
        PROCESS_TEXT("bun", Bun__version + 1),
        PROCESS_TEXT("lokma", process_lokma_version),
#ifdef BUN_VERSION_BORINGSSL
        PROCESS_TEXT("boringssl", BUN_VERSION_BORINGSSL),
#endif
        PROCESS_TEXT("openssl", "1.1.0"),
        PROCESS_TEXT("llhttp", "9.4.4"),
        PROCESS_TEXT("mimalloc", "3.6.0"),
        PROCESS_TEXT("uwebsockets", Bun__version_sha),
        PROCESS_TEXT("zig", "04e7f6ac1e009525bc00934f20199c68f04e0a24"),
        PROCESS_TEXT("zlib", "1.3.2.1-motley"),
#ifdef BUN_VERSION_TINYCC
        PROCESS_TEXT("tinycc", BUN_VERSION_TINYCC),
#endif
#ifdef BUN_VERSION_LOLHTML
        PROCESS_TEXT("lolhtml", BUN_VERSION_LOLHTML),
#endif
        PROCESS_TEXT("ares", "1.34.9"),
        PROCESS_TEXT("usockets", Bun__version_sha),
        PROCESS_TEXT("zstd", "1.5.7"),
        PROCESS_TEXT("v8", Bun__reported_node_v8_version),
        PROCESS_TEXT("uv", process_libuv_version),
        PROCESS_TEXT("napi", node_api),
        PROCESS_TEXT("icu", "79.1"),
        PROCESS_TEXT("unicode", "18.0"),
        PROCESS_TEXT("sqlite", Bun__sqlite3_version()),
        PROCESS_TEXT("typescript", Bun__typescript_version()),
        PROCESS_TEXT("modules", Bun__reported_node_abi_version),
#ifdef LOKMA_JIT
        PROCESS_TEXT("jit", t2_is_on() ? "on" : "off"),
#endif
    };
    return lk_own(ctx, process_object_of(ctx, fields, countof(fields)));
}

static LkValue process_release(JSContext *ctx)
{
    char headers[128];
    snprintf(headers, sizeof(headers), "https://nodejs.org/download/release/v%s/node-v%s-headers.tar.gz", Bun__reported_node_version, Bun__reported_node_version);
    const ProcessField fields[] = {
        PROCESS_TEXT("name", "node"),
        PROCESS_TEXT("sourceUrl", Bun__githubURL),
        PROCESS_TEXT("headersUrl", headers),
    };
    return lk_own(ctx, process_object_of(ctx, fields, countof(fields)));
}

static LkValue process_features(JSContext *ctx)
{
    static const ProcessField fields[] = {
        PROCESS_BOOLEAN("inspector", true),
#ifdef BUN_DEBUG
        PROCESS_BOOLEAN("debug", true),
#else
        PROCESS_BOOLEAN("debug", false),
#endif
        PROCESS_BOOLEAN("uv", true),
        PROCESS_BOOLEAN("ipv6", true),
        PROCESS_BOOLEAN("tls_alpn", true),
        PROCESS_BOOLEAN("tls_sni", true),
        PROCESS_BOOLEAN("tls_ocsp", true),
        PROCESS_BOOLEAN("tls", true),
        PROCESS_BOOLEAN("cached_builtins", true),
        PROCESS_BOOLEAN("openssl_is_boringssl", true),
        PROCESS_BOOLEAN("quic", true),
        PROCESS_BOOLEAN("require_module", true),
        PROCESS_TEXT("typescript", "transform"),
    };
    return lk_own(ctx, process_object_of(ctx, fields, countof(fields)));
}

/// node-gyp hands `variables` to gyp, which fails on a variable that it lacks.
static LkValue process_config(JSContext *ctx)
{
    const ProcessField variables[] = {
        PROCESS_NUMBER("v8_enable_i18n_support", 1),
        PROCESS_BOOLEAN("enable_lto", false),
        PROCESS_BOOLEAN("enable_thin_lto", false),
        PROCESS_TEXT("lto_jobs", ""),
        PROCESS_NUMBER("node_module_version", atoi(Bun__reported_node_abi_version)),
        PROCESS_NUMBER("napi_build_version", PROCESS_NODE_API_VERSION),
        PROCESS_EMPTY_ARRAY("node_builtin_shareable_builtins"),
        PROCESS_TEXT("node_byteorder", "little"),
        PROCESS_BOOLEAN("node_without_node_options", true),
#ifdef __APPLE__
        PROCESS_NUMBER("clang", 1),
#else
        PROCESS_NUMBER("clang", 0),
#endif
        PROCESS_BOOLEAN("control_flow_guard", false),
        PROCESS_BOOLEAN("coverage", false),
        PROCESS_NUMBER("dcheck_always_on", 0),
        PROCESS_BOOLEAN("debug_nghttp2", false),
        PROCESS_BOOLEAN("debug_node", false),
        PROCESS_BOOLEAN("enable_pgo_generate", false),
        PROCESS_BOOLEAN("enable_pgo_use", false),
        PROCESS_BOOLEAN("error_on_warn", false),
        PROCESS_NUMBER("force_dynamic_crt", 0),
#if defined(_WIN32)
        PROCESS_NUMBER("nasm_version", 2),
#elif defined(__APPLE__)
#ifdef __aarch64__
        PROCESS_TEXT("arm_fpu", "neon"),
#endif
#else
        PROCESS_TEXT("napi_build", "0.0"),
#endif
        PROCESS_TEXT("host_arch", process_arch),
        PROCESS_TEXT("target_arch", process_arch),
        PROCESS_NUMBER("asan", 0),
    };
    JSValue config = JS_NewObject(ctx);
    if (JS_IsException(config))
        return LK_EMPTY;
    bool is_filled = process_put(ctx, config, "target_defaults", JS_NewObject(ctx))
        && process_put(ctx, config, "variables", process_object_of(ctx, variables, countof(variables)));
    if (is_filled) {
        JSValue frozen = js_object_seal(ctx, JS_UNDEFINED, 1, vc(&config), 1);
        is_filled = !JS_IsException(frozen);
        JS_FreeValue(ctx, frozen);
    }
    return process_finish(ctx, config, is_filled);
}

#ifndef _WIN32

#ifdef __APPLE__
static bool process_read_task_info(task_vm_info_data_t *info)
{
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)info, &count) == KERN_SUCCESS;
}
#endif

#ifdef __linux__
/// The 24th field of /proc/self/stat. The second one is the name of the program in parentheses, which can hold any
/// character.
static int process_read_resident_pages(long *pages)
{
    char text[1024];
    int descriptor;
    do
        descriptor = open("/proc/self/stat", O_RDONLY | O_CLOEXEC);
    while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0)
        return errno;
    ssize_t length;
    do
        length = read(descriptor, text, sizeof(text) - 1);
    while (length < 0 && errno == EINTR);
    int error = length < 0 ? errno : 0;
    close(descriptor);
    if (error)
        return error;
    text[length] = '\0';
    const char *field = strrchr(text, ')');
    for (int i = 0; field && i < 22; i++)
        field = strchr(field + 1, ' ');
    if (!field)
        return EINVAL;
    errno = 0;
    *pages = strtol(field, NULL, 10);
    return errno || *pages < 0 ? EINVAL : 0;
}
#endif

/// Bytes: the footprint on macOS, which is the number of the Activity Monitor, and the resident set elsewhere. Zero, or
/// the number of the error.
int getRSS(size_t *rss)
{
#if defined(__APPLE__)
    task_vm_info_data_t info = { 0 };
    if (!process_read_task_info(&info))
        return -1;
    *rss = info.phys_footprint;
    return 0;
#elif defined(__linux__)
    long pages = 0;
    int error = process_read_resident_pages(&pages);
    if (!error)
        *rss = (size_t)pages * getpagesize();
    return error;
#elif defined(__FreeBSD__)
    int name[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    struct kinfo_proc info;
    size_t length = sizeof(info);
    if (sysctl(name, 4, &info, &length, NULL, 0) != 0)
        return errno;
    *rss = (size_t)info.ki_rssize * getpagesize();
    return 0;
#else
#error "Unknown platform"
#endif
}

/// The highest that the number of `getRSS` has been.
int getPeakRSS(size_t *peak)
{
#ifdef __APPLE__
    task_vm_info_data_t info = { 0 };
    if (!process_read_task_info(&info))
        return -1;
    *peak = info.ledger_phys_footprint_peak;
    return 0;
#else
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage) != 0)
        return errno;
    *peak = (size_t)usage.ru_maxrss * 1024;
    return 0;
#endif
}

static JSValue process_limit(JSContext *ctx, rlim_t limit)
{
    return limit == RLIM_INFINITY ? JS_NewString(ctx, "unlimited") : JS_NewNumber(ctx, limit);
}

static JSValue process_report_limits(JSContext *ctx)
{
    static const struct {
        int resource;
        const char *name;
    } limits[] = {
        { RLIMIT_CORE, "core_file_size_blocks" },
        { RLIMIT_DATA, "data_seg_size_kbytes" },
        { RLIMIT_FSIZE, "file_size_blocks" },
        { RLIMIT_MEMLOCK, "max_locked_memory_bytes" },
        { RLIMIT_RSS, "max_memory_size_kbytes" },
        { RLIMIT_NOFILE, "open_files" },
        { RLIMIT_STACK, "stack_size_bytes" },
        { RLIMIT_CPU, "cpu_time_seconds" },
        { RLIMIT_NPROC, "max_user_processes" },
        { RLIMIT_AS, "virtual_memory_kbytes" },
    };
    JSValue all = JS_NewObject(ctx);
    if (JS_IsException(all))
        return all;
    for (size_t i = 0; i < countof(limits); i++) {
        struct rlimit limit;
        if (getrlimit(limits[i].resource, &limit) != 0)
            continue;
        JSValue one = JS_NewObject(ctx);
        bool is_filled = !JS_IsException(one)
            && process_put(ctx, one, "soft", process_limit(ctx, limit.rlim_cur))
            && process_put(ctx, one, "hard", process_limit(ctx, limit.rlim_max));
        if (!is_filled) {
            JS_FreeValue(ctx, one);
            one = JS_EXCEPTION;
        }
        if (!process_put(ctx, all, limits[i].name, one)) {
            JS_FreeValue(ctx, all);
            return JS_EXCEPTION;
        }
    }
    return all;
}

static JSValue process_report_usage(JSContext *ctx)
{
    struct rusage usage = { 0 };
    getrusage(RUSAGE_SELF, &usage);
    size_t resident = 0;
    size_t peak = 0;
    getRSS(&resident);
    getPeakRSS(&peak);
    double seconds = usage.ru_utime.tv_sec;
    const ProcessField fields[] = {
        PROCESS_NUMBER("free_memory", usage.ru_maxrss),
        PROCESS_NUMBER("total_memory", usage.ru_maxrss),
        PROCESS_NUMBER("rss", resident),
        PROCESS_NUMBER("available_memory", usage.ru_maxrss),
        PROCESS_NUMBER("userCpuSeconds", seconds),
        PROCESS_NUMBER("kernelCpuSeconds", usage.ru_stime.tv_sec),
        PROCESS_NUMBER("cpuConsumptionPercent", seconds),
        PROCESS_NUMBER("userCpuConsumptionPercent", seconds),
        PROCESS_NUMBER("kernelCpuConsumptionPercent", seconds),
        PROCESS_NUMBER("maxRss", peak),
    };
    const ProcessField faults[] = {
        PROCESS_NUMBER("IORequired", usage.ru_majflt),
        PROCESS_NUMBER("IONotRequired", usage.ru_minflt),
    };
    const ProcessField activity[] = {
        PROCESS_NUMBER("reads", usage.ru_inblock),
        PROCESS_NUMBER("writes", usage.ru_oublock),
    };
    JSValue report = process_object_of(ctx, fields, countof(fields));
    if (JS_IsException(report)
        || (process_put(ctx, report, "pageFaults", process_object_of(ctx, faults, countof(faults)))
            && process_put(ctx, report, "fsActivity", process_object_of(ctx, activity, countof(activity)))))
        return report;
    JS_FreeValue(ctx, report);
    return JS_EXCEPTION;
}

static JSValue process_report_usage_of_uv_thread(JSContext *ctx)
{
    static const ProcessField fields[] = {
        PROCESS_NUMBER("userCpuSeconds", 0),
        PROCESS_NUMBER("kernelCpuSeconds", 0),
        PROCESS_NUMBER("cpuConsumptionPercent", 0),
        PROCESS_NUMBER("userCpuConsumptionPercent", 0),
        PROCESS_NUMBER("kernelCpuConsumptionPercent", 0),
    };
    static const ProcessField activity[] = {
        PROCESS_NUMBER("reads", 0),
        PROCESS_NUMBER("writes", 0),
    };
    JSValue report = process_object_of(ctx, fields, countof(fields));
    if (JS_IsException(report) || process_put(ctx, report, "fsActivity", process_object_of(ctx, activity, countof(activity))))
        return report;
    JS_FreeValue(ctx, report);
    return JS_EXCEPTION;
}

static JSValue process_take(JSContext *ctx, LkValue (*create)(JSContext *ctx))
{
    return lk_dup(create(ctx));
}

static JSValue process_report_header(JSContext *ctx)
{
    double now = date_now(ctx);
    time_t seconds = now / 1000;
    struct tm calendar;
    gmtime_r(&seconds, &calendar);
    char time_text[32];
    char stamp[64];
    snprintf(time_text, sizeof(time_text), "%.0f", now);
    snprintf(stamp, sizeof(stamp), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", calendar.tm_year + 1900, calendar.tm_mon + 1, calendar.tm_mday, calendar.tm_hour, calendar.tm_min, calendar.tm_sec, (int)(now - seconds * 1000.0));
    char directory[PATH_MAX];
    if (!getcwd(directory, sizeof(directory)))
        strcpy(directory, ".");
    struct utsname system;
    if (uname(&system) != 0)
        memset(&system, 0, sizeof(system));
    char host[1024] = { 0 };
    if (gethostname(host, sizeof(host) - 1) != 0)
        strcpy(host, "0");
    const ProcessField first[] = {
        PROCESS_NUMBER("reportVersion", 3),
        PROCESS_TEXT("event", "JavaScript API"),
        PROCESS_TEXT("trigger", "GetReport"),
        PROCESS_NOTHING("filename"),
        PROCESS_TEXT("dumpEventTime", time_text),
        PROCESS_TEXT("dumpEventTimeStamp", stamp),
        PROCESS_NUMBER("processId", getpid()),
        PROCESS_NUMBER("threadId", 0),
        PROCESS_TEXT("cwd", directory),
    };
    const ProcessField second[] = {
        PROCESS_TEXT("nodejsVersion", Bun__reported_node_version),
        PROCESS_NUMBER("wordSize", 64),
        PROCESS_TEXT("arch", process_arch),
        PROCESS_TEXT("platform", process_platform),
    };
    const ProcessField third[] = {
        PROCESS_TEXT("osName", system.sysname),
        PROCESS_TEXT("osRelease", system.release),
        PROCESS_TEXT("osVersion", system.version),
        PROCESS_TEXT("osMachine", system.machine),
        PROCESS_TEXT("host", host),
#ifdef __GLIBC__
        PROCESS_TEXT("glibcVersionCompiler", PROCESS_STRINGIFY(__GLIBC__) "." PROCESS_STRINGIFY(__GLIBC_MINOR__)),
        PROCESS_TEXT("glibcVersionRuntime", gnu_get_libc_version()),
#endif
        PROCESS_EMPTY_ARRAY("cpus"),
        PROCESS_EMPTY_ARRAY("networkInterfaces"),
    };
    JSValue header = JS_NewObject(ctx);
    if (JS_IsException(header)
        || (process_fill(ctx, header, first, countof(first))
            && process_put(ctx, header, "commandLine", process_take(ctx, Bun__Process__createExecArgv))
            && process_fill(ctx, header, second, countof(second))
            && process_put(ctx, header, "componentVersions", process_take(ctx, process_versions))
            && process_put(ctx, header, "release", process_take(ctx, process_release))
            && process_fill(ctx, header, third, countof(third))))
        return header;
    JS_FreeValue(ctx, header);
    return JS_EXCEPTION;
}

static JSValue process_report_heap(JSContext *ctx)
{
    static const ProcessField spaces[] = {
        PROCESS_EMPTY_OBJECT("read_only_space"),
        PROCESS_EMPTY_OBJECT("new_space"),
        PROCESS_EMPTY_OBJECT("old_space"),
        PROCESS_EMPTY_OBJECT("code_space"),
        PROCESS_EMPTY_OBJECT("shared_space"),
        PROCESS_EMPTY_OBJECT("new_large_object_space"),
        PROCESS_EMPTY_OBJECT("large_object_space"),
        PROCESS_EMPTY_OBJECT("code_large_object_space"),
        PROCESS_EMPTY_OBJECT("shared_large_object_space"),
    };
    const ProcessField fields[] = {
        PROCESS_NUMBER("totalMemory", Bun__ramSize()),
        PROCESS_NUMBER("executableMemory", 0),
        PROCESS_NUMBER("totalCommittedMemory", 0),
        PROCESS_NUMBER("availableMemory", 0),
        PROCESS_NUMBER("totalGlobalHandlesMemory", 0),
        PROCESS_NUMBER("usedGlobalHandlesMemory", 0),
        PROCESS_NUMBER("usedMemory", 0),
        PROCESS_NUMBER("memoryLimit", 0),
        PROCESS_NUMBER("mallocedMemory", 0),
        PROCESS_NUMBER("externalMemory", JSC__VM__extraMemorySize(ctx->rt)),
        PROCESS_NUMBER("peakMallocedMemory", 0),
        PROCESS_NUMBER("nativeContextCount", 1),
        PROCESS_NUMBER("detachedContextCount", 0),
        PROCESS_NUMBER("doesZapGarbage", 0),
    };
    JSValue heap = process_object_of(ctx, fields, countof(fields));
    if (JS_IsException(heap) || process_put(ctx, heap, "heapSpaces", process_object_of(ctx, spaces, countof(spaces))))
        return heap;
    JS_FreeValue(ctx, heap);
    return JS_EXCEPTION;
}

/// The lines of `lk_error_call_stack` that name a frame: the callers of `getReport`.
static JSValue process_report_frames(JSContext *ctx)
{
    JSValue frames = JS_NewArray(ctx);
    if (JS_IsException(frames))
        return frames;
    JSValue stack = lk_error_call_stack(ctx);
    const char *text = JS_IsException(stack) ? NULL : JS_ToCString(ctx, stack);
    JS_FreeValue(ctx, stack);
    bool is_complete = text;
    uint32_t count = 0;
    for (const char *line = text; is_complete && line && *line;) {
        size_t length = strcspn(line, "\n");
        size_t indent = strspn(line, " \t");
        bool names_frame = indent < length && !strncmp(line + indent, "at ", 3);
        if (names_frame) {
            JSValue frame = lk_new_utf8(ctx, line + indent, length - indent);
            is_complete = !JS_IsException(frame) && JS_DefinePropertyValueUint32(ctx, frames, count++, frame, JS_PROP_C_W_E) >= 0;
        }
        line += length;
        line += *line == '\n';
    }
    JS_FreeCString(ctx, text);
    if (is_complete)
        return frames;
    JS_FreeValue(ctx, frames);
    return JS_EXCEPTION;
}

static JSValue process_report_stack(JSContext *ctx)
{
    static const ProcessField message[] = { PROCESS_TEXT("message", "Error [ERR_SYNTHETIC]: JavaScript Callstack") };
    static const ProcessField properties[] = { PROCESS_TEXT("code", "ERR_SYNTHETIC") };
    JSValue stack = process_object_of(ctx, message, countof(message));
    if (JS_IsException(stack)
        || (process_put(ctx, stack, "stack", process_report_frames(ctx))
            && process_put(ctx, stack, "errorProperties", process_object_of(ctx, properties, countof(properties)))))
        return stack;
    JS_FreeValue(ctx, stack);
    return JS_EXCEPTION;
}

static LkValue process_get_report(JSContext *ctx, LkCallFrame *frame)
{
    JSValue report = JS_NewObject(ctx);
    if (JS_IsException(report))
        return LK_EMPTY;
    static const ProcessField before_environment[] = { PROCESS_EMPTY_ARRAY("libuv"), PROCESS_EMPTY_ARRAY("workers") };
    static const ProcessField last[] = {
        PROCESS_EMPTY_ARRAY("sharedObjects"),
        PROCESS_EMPTY_ARRAY("cpus"),
        PROCESS_EMPTY_ARRAY("networkInterfaces"),
    };
    bool is_filled = process_put(ctx, report, "header", process_report_header(ctx))
        && process_put(ctx, report, "javascriptStack", process_report_stack(ctx))
        && process_put(ctx, report, "javascriptHeap", process_report_heap(ctx))
        && process_put(ctx, report, "nativeStack", JS_NewArray(ctx))
        && process_put(ctx, report, "resourceUsage", process_report_usage(ctx))
        && process_put(ctx, report, "uvthreadResourceUsage", process_report_usage_of_uv_thread(ctx))
        && process_fill(ctx, report, before_environment, countof(before_environment))
        && process_put(ctx, report, "environmentVariables", lk_process_env(ctx))
        && process_put(ctx, report, "userLimits", process_report_limits(ctx))
        && process_fill(ctx, report, last, countof(last));
    return process_finish(ctx, report, is_filled);
}

#endif

static LkValue process_write_report(JSContext *ctx, LkCallFrame *frame)
{
    return frame->argc ? frame->argv[0] : LK_UNDEFINED;
}

/// `getReport` is absent on Windows.
static LkValue process_report_object(JSContext *ctx)
{
    static const ProcessField first[] = {
        PROCESS_BOOLEAN("compact", false),
        PROCESS_TEXT("directory", ""),
        PROCESS_TEXT("filename", ""),
    };
    const ProcessField second[] = {
        PROCESS_BOOLEAN("reportOnFatalError", false),
        PROCESS_BOOLEAN("reportOnSignal", false),
        PROCESS_BOOLEAN("reportOnUncaughtException", Bun__Process__hasCaptureCallback(ctx)),
        PROCESS_TEXT("excludeEnv", "SIGUSR2"),
    };
    JSValue report = process_object_of(ctx, first, countof(first));
    if (JS_IsException(report))
        return LK_EMPTY;
    bool is_filled = true;
#ifndef _WIN32
    is_filled = process_put(ctx, report, "getReport", lk_new_host_function(ctx, "getReport", 0, process_get_report, false));
#endif
    is_filled = is_filled && process_fill(ctx, report, second, countof(second))
        && process_put(ctx, report, "writeReport", lk_new_host_function(ctx, "writeReport", 1, process_write_report, false));
    return process_finish(ctx, report, is_filled);
}

/// `process.hrtime` and `process.memoryUsage`: a function with another one on it.
static LkValue process_function_with_member(JSContext *ctx, const char *name, LkHostFunction *function, const char *member_name, LkHostFunction *member)
{
    JSValue made = lk_new_host_function(ctx, name, 0, function, false);
    if (JS_IsException(made))
        return LK_EMPTY;
    return process_finish(ctx, made, process_put(ctx, made, member_name, lk_new_host_function(ctx, member_name, 0, member, false)));
}

static LkValue process_hrtime(JSContext *ctx)
{
    return process_function_with_member(ctx, "hrtime", bindgen_NodeProcess_jsHrtime, "bigint", bindgen_NodeProcess_jsHrtimeBigint);
}

static LkValue process_memory_usage(JSContext *ctx)
{
    return process_function_with_member(ctx, "memoryUsage", bindgen_NodeProcess_jsMemoryUsage, "rss", bindgen_NodeProcess_jsMemoryUsageRss);
}

static LkValue process_do_nothing(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static LkValue process_empty_array(JSContext *ctx)
{
    return lk_own(ctx, JS_NewArray(ctx));
}

static LkValue process_return_empty_array(JSContext *ctx, LkCallFrame *frame)
{
    return process_empty_array(ctx);
}

static LkValue process_true(JSContext *ctx)
{
    return LK_TRUE;
}

static LkValue process_false(JSContext *ctx)
{
    return LK_FALSE;
}

static LkValue process_self(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_PROCESS));
}

static LkValue process_finalization(JSContext *ctx)
{
    LkValue self = process_self(ctx);
    return self == LK_EMPTY ? LK_EMPTY : process_call_builtin(ctx, "createProcessFinalization", 1, &self);
}

static LkValue process_allowed_flags(JSContext *ctx)
{
    return process_call_builtin(ctx, "buildAllowedNodeEnvironmentFlags", 0, NULL);
}

static LkValue process_channel(JSContext *ctx)
{
    return Bun__GlobalObject__hasIPC(ctx) ? process_call_builtin(ctx, "getChannel", 0, NULL) : LK_UNDEFINED;
}

static LkValue process_send(JSContext *ctx)
{
    if (!Bun__GlobalObject__hasIPC(ctx))
        return LK_UNDEFINED;
    return lk_own(ctx, lk_new_host_function(ctx, "send", 1, bindgen_IpcHost_jsSend, false));
}

static LkValue process_disconnect_channel(JSContext *ctx, LkCallFrame *frame)
{
    if (Bun__GlobalObject__connectedIPC(ctx)) {
        Bun__closeChildIPC(ctx);
        return LK_UNDEFINED;
    }
    LkValue error = lk_own(ctx, lk_error_with_code(ctx, "ERR_IPC_DISCONNECTED", "IPC channel is already disconnected"));
    if (error == LK_EMPTY)
        return LK_EMPTY;
    Process__emitErrorEvent(ctx, error);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue process_disconnect(JSContext *ctx)
{
    if (!Bun__GlobalObject__hasIPC(ctx))
        return LK_UNDEFINED;
    return lk_own(ctx, lk_new_host_function(ctx, "disconnect", 1, process_disconnect_channel, false));
}

/// Writes to the standard streams wait for their end, also to a socket: `console` writes to the same descriptors.
static LkValue process_output_stream(JSContext *ctx, int32_t descriptor)
{
    LkValue self = process_self(ctx);
    if (self == LK_EMPTY)
        return LK_EMPTY;
    LkValue ports = Bun__Bindgen__GlobalScopeMemberFunction__stdioPorts(ctx);
    if (JS_IsObject(lk_decode(ports)))
        return process_call_builtin(ctx, "getNodeWorkerStdioStream", 3, (LkValue[]){ self, LK_NUMBER | (uint32_t)descriptor, ports });
    int32_t type = Bun__Process__getStdinFdType(lk_context(ctx)->bun_vm, descriptor);
    LkValue made = process_call_builtin(ctx, "getStdioWriteStream", 4, (LkValue[]){
        self,
        LK_NUMBER | (uint32_t)descriptor,
        lk_bool(bun_stdio_tty[descriptor]),
        LK_NUMBER | (uint32_t)type,
    });
    if (!JS_IsObject(lk_decode(made)))
        return made;
#ifdef _WIN32
    enum { FILE_TYPE_OF_STREAM, PIPE_TYPE_OF_STREAM };
    bool is_synchronous = type == FILE_TYPE_OF_STREAM || type == PIPE_TYPE_OF_STREAM;
#else
    bool is_synchronous = true;
#endif
    if (is_synchronous) {
        LkValue sink = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(made), 1));
        if (sink == LK_EMPTY)
            return process_report(ctx);
        Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(ctx, sink);
    }
    LkValue stream = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(made), 0));
    return stream == LK_EMPTY ? process_report(ctx) : stream;
}

static LkValue process_stdout(JSContext *ctx)
{
    return process_output_stream(ctx, 1);
}

static LkValue process_stderr(JSContext *ctx)
{
    return process_output_stream(ctx, 2);
}

static LkValue process_stdin(JSContext *ctx)
{
    LkValue self = process_self(ctx);
    if (self == LK_EMPTY)
        return LK_EMPTY;
    const LkValue descriptor = LK_NUMBER;
    LkValue ports = Bun__Bindgen__GlobalScopeMemberFunction__stdioPorts(ctx);
    if (JS_IsObject(lk_decode(ports)))
        return process_call_builtin(ctx, "getNodeWorkerStdioStream", 3, (LkValue[]){ self, descriptor, ports });
    int32_t type = Bun__Process__getStdinFdType(lk_context(ctx)->bun_vm, 0);
    return process_call_builtin(ctx, "getStdinStream", 4, (LkValue[]){ self, descriptor, lk_bool(bun_stdio_tty[0]), LK_NUMBER | (uint32_t)type });
}

/// Like every function of src/js it has no `prototype` in the stock Bun.
static LkValue process_next_tick(JSContext *ctx)
{
    LkValue made = Bun__Process__createNextTick(ctx);
    JSValueConst function = lk_decode(made);
    if (!JS_IsObject(function))
        return made;
    JSObject *object = JS_VALUE_GET_OBJ(function);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, object, JS_ATOM_prototype);
    if (!shape)
        return made;
    if (js_update_property_flags(ctx, object, &shape, shape->flags | JS_PROP_CONFIGURABLE)
        || JS_DeleteProperty(ctx, function, JS_ATOM_prototype, 0) < 0)
        return LK_EMPTY;
    return made;
}

static LkValue process_pid(JSContext *ctx)
{
    return LK_NUMBER | (uint32_t)getpid();
}

static LkValue process_version(JSContext *ctx)
{
    char version[32];
    snprintf(version, sizeof(version), "v%s", Bun__reported_node_version);
    return process_text(ctx, version);
}

static LkValue process_revision(JSContext *ctx)
{
    return process_text(ctx, Bun__version_sha);
}

static LkValue process_env(JSContext *ctx)
{
    return lk_own(ctx, lk_process_env(ctx));
}

/// `require.cache.get(Bun.main)`
static LkValue process_find_main_module(JSContext *ctx)
{
    JSValue bun = lk_realm_object(ctx, LK_REALM_BUN);
    JSValue main = JS_IsException(bun) ? bun : JS_GetPropertyStr(ctx, bun, "main");
    if (!JS_IsException(bun))
        JS_FreeValue(ctx, bun);
    JSValue map = JS_IsException(main) ? JS_EXCEPTION : lk_module_require_map(ctx);
    JSValue module = JS_IsException(map) ? map : js_map_get(ctx, map, 1, vc(&main), 0);
    if (!JS_IsException(map))
        JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, main);
    return lk_own(ctx, module);
}

static LkValue process_main_module(JSContext *ctx)
{
    LkValue module = process_find_main_module(ctx);
    return module == LK_EMPTY ? process_report(ctx) : module;
}

/// The receiver of an accessor gets an ordinary property of that name.
static LkValue process_replace(JSContext *ctx, LkCallFrame *frame, const char *name)
{
    JSValueConst receiver = lk_decode(frame->this_value);
    if (!JS_IsObject(receiver))
        return LK_UNDEFINED;
    LkValue value = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    return JS_DefinePropertyValueStr(ctx, receiver, name, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW) < 0 ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue process_set_main_module(JSContext *ctx, LkCallFrame *frame)
{
    return process_replace(ctx, frame, "mainModule");
}

static LkValue process_get_main_module(JSContext *ctx, LkCallFrame *frame)
{
    return process_find_main_module(ctx);
}

static LkValue process_get_eval(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Process__getEval(ctx);
}

/// `process.connected` and `process.exitCode` are those of a `process`, and nothing for another receiver.
static bool process_is_receiver(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst receiver = lk_decode(frame->this_value);
    return JS_IsObject(receiver) && process_realm_of(ctx->rt, receiver);
}

static LkValue process_get_connected(JSContext *ctx, LkCallFrame *frame)
{
    return process_is_receiver(ctx, frame) ? lk_bool(Bun__GlobalObject__connectedIPC(ctx)) : LK_UNDEFINED;
}

static LkValue process_get_exit_code(JSContext *ctx, LkCallFrame *frame)
{
    return process_is_receiver(ctx, frame) ? Bun__Process__getExitCode(ctx) : LK_UNDEFINED;
}

static LkValue process_set_exit_code(JSContext *ctx, LkCallFrame *frame)
{
    if (process_is_receiver(ctx, frame))
        Bun__Process__setExitCode(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

#ifdef _WIN32
int32_t Bun__Process__getParentId(void);
#endif

/// Asked each time: the parent can end before this process does.
static LkValue process_get_ppid(JSContext *ctx, LkCallFrame *frame)
{
#ifdef _WIN32
    return LK_NUMBER | (uint32_t)Bun__Process__getParentId();
#else
    return LK_NUMBER | (uint32_t)getppid();
#endif
}

static LkValue process_set_ppid(JSContext *ctx, LkCallFrame *frame)
{
    return process_replace(ctx, frame, "ppid");
}

/// One for all threads: it is an option of the process.
static _Atomic uint16_t process_debug_port = 9229;

static LkValue process_get_debug_port(JSContext *ctx, LkCallFrame *frame)
{
    return LK_NUMBER | atomic_load_explicit(&process_debug_port, memory_order_relaxed);
}

static LkValue process_set_debug_port(JSContext *ctx, LkCallFrame *frame)
{
    double port;
    if (JS_ToFloat64(ctx, &port, lk_decode(frame->argc ? frame->argv[0] : LK_UNDEFINED)))
        return LK_EMPTY;
    if (!isfinite(port))
        port = 0;
    if ((port != 0 && port < 1024) || port > 65535) {
        JSValue error = JS_MakeError2(ctx, JS_RANGE_ERROR, true, "process.debugPort must be 0 or in range 1024 to 65535");
        if (!JS_IsException(error)) {
            if (process_put(ctx, error, "code", JS_NewString(ctx, "ERR_OUT_OF_RANGE")))
                JS_Throw(ctx, error);
            else
                JS_FreeValue(ctx, error);
        }
        return LK_EMPTY;
    }
    atomic_store_explicit(&process_debug_port, (uint16_t)port, memory_order_relaxed);
    return LK_UNDEFINED;
}

static void process_string_free(const BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
}

static LkValue process_get_title(JSContext *ctx, LkCallFrame *frame)
{
    BunString title = Bun__Process__getTitle(ctx);
    LkValue text = lk_own(ctx, lk_from_bun(ctx, &title));
    process_string_free(&title);
    return text;
}

static LkValue process_set_title(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    if (!JS_IsString(lk_decode(value)) || !JS_IsObject(lk_decode(frame->this_value)))
        return LK_UNDEFINED;
    BunString title = lk_to_bun(ctx, lk_decode(value));
    if (JS_HasException(ctx))
        return LK_EMPTY;
    Bun__Process__setTitle(ctx, &title);
    process_string_free(&title);
    return LK_UNDEFINED;
}

/// A built-in module as `require(name)` gives it.
static LkValue process_require(JSContext *ctx, LkValue name)
{
    if (name == LK_EMPTY)
        return LK_EMPTY;
    JSValue path = JS_NewString(ctx, "/");
    JSValue require = JS_IsException(path) ? path : lk_module_create_require(ctx, path);
    JS_FreeValue(ctx, path);
    LkValue function = lk_own(ctx, require);
    return function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, LK_UNDEFINED, 1, &name);
}

/// `process.getBuiltinModule(id)`. A module that native code makes comes from `require`, which has it only once.
static LkValue process_get_builtin_module(JSContext *ctx, LkCallFrame *frame)
{
    enum { BUILTIN_FLAG = 1 << 9 };
    LkValue name = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    if (Bun__V__validateString(ctx, name, "moduleName", LK_EMPTY) == LK_EMPTY)
        return LK_EMPTY;
    BunString specifier = lk_to_bun(ctx, lk_decode(name));
    if (JS_HasException(ctx))
        return LK_EMPTY;
    ProcessFetchedModule fetched = { 0 };
    bool is_found = Bun__resolveAndFetchBuiltinModule(&specifier, &fetched);
    process_string_free(&specifier);
    if (!is_found || !(fetched.tag & BUILTIN_FLAG))
        return LK_UNDEFINED;
    uint32_t id = fetched.tag & (BUILTIN_FLAG - 1);
    return id < lk_builtin_module_count ? lk_builtin_module_for_program(ctx, id) : process_require(ctx, name);
}

/// What `process.binding(name)` gives is made once in a realm.
static LkValue process_binding_object(JSContext *ctx, ProcessBinding binding)
{
    ProcessRealm *realm = process_realm(ctx);
    if (!JS_IsUndefined(realm->bindings[binding]))
        return lk_own(ctx, js_dup(realm->bindings[binding]));
    LkValue made = binding == PROCESS_BINDING_CONSTANTS
        ? lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(lk_builtins_natives(ctx)), "processBindingConstants"))
        : binding == PROCESS_BINDING_HTTP_PARSER ? ProcessBindingHTTPParser__create(ctx)
                                                 : Bun__ProcessBinding__create(ctx, binding);
    if (made == LK_EMPTY || !JS_IsUndefined(realm->bindings[binding]))
        return made;
    realm->bindings[binding] = lk_dup(made);
    return made;
}

static LkValue process_binding_config(JSContext *ctx)
{
    static const ProcessField fields[] = {
#ifdef BUN_DEBUG
        PROCESS_BOOLEAN("isDebugBuild", true),
#else
        PROCESS_BOOLEAN("isDebugBuild", false),
#endif
        PROCESS_BOOLEAN("hasOpenSSL", true),
        PROCESS_BOOLEAN("fipsMode", true),
        PROCESS_BOOLEAN("hasIntl", true),
        PROCESS_BOOLEAN("hasTracing", true),
        PROCESS_BOOLEAN("hasNodeOptions", true),
        PROCESS_BOOLEAN("hasInspector", true),
        PROCESS_BOOLEAN("noBrowserGlobals", false),
        PROCESS_NUMBER("bits", 64),
    };
    return lk_own(ctx, process_object_of(ctx, fields, countof(fields)));
}

static LkValue process_binding_x509(JSContext *ctx)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    return process_finish(ctx, object, process_put(ctx, object, "isX509Certificate", lk_new_host_function(ctx, "isX509Certificate", 1, jsIsX509Certificate, false)));
}

static const char *const process_missing_bindings[] = {
    "async_wrap", "cares_wrap", "contextify", "crypto", "fs_event_wrap", "icu", "inspector", "js_stream", "os", "pipe_wrap",
    "process_wrap", "signal_wrap", "spawn_sync", "tcp_wrap", "tls_wrap", "udp_wrap", "url", "v8", "zlib",
};

/// `JS_ThrowPlainError` cuts a message after 255 bytes and at a NUL.
static LkValue process_throw_unknown_binding(JSContext *ctx, JSValueConst name)
{
    JSValue message = JS_ConcatString3(ctx, "No such module: ", js_dup(name), "");
    JSValue error = JS_IsException(message) ? JS_EXCEPTION : JS_NewError(ctx);
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, message);
        return LK_EMPTY;
    }
    if (JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// `name` is `key` in UTF-8, and has no NUL.
static LkValue process_binding_named(JSContext *ctx, const char *name, JSValueConst key)
{
    static const struct {
        const char *name;
        ProcessBinding binding;
    } bindings[] = {
        { "buffer", PROCESS_BINDING_BUFFER },
        { "constants", PROCESS_BINDING_CONSTANTS },
        { "fs", PROCESS_BINDING_FS },
        { "http_parser", PROCESS_BINDING_HTTP_PARSER },
        { "natives", PROCESS_BINDING_NATIVES },
        { "uv", PROCESS_BINDING_UV },
    };
    for (size_t i = 0; i < countof(bindings); i++)
        if (!strcmp(name, bindings[i].name))
            return process_binding_object(ctx, bindings[i].binding);
    if (!strcmp(name, "config"))
        return process_binding_config(ctx);
    if (!strcmp(name, "crypto/x509"))
        return process_binding_x509(ctx);
    if (!strcmp(name, "tty_wrap"))
        return createNodeTTYWrapObject(ctx);
    if (!strcmp(name, "util"))
        return process_require(ctx, process_text(ctx, "node:util/types"));
    for (size_t i = 0; i < countof(process_missing_bindings); i++) {
        if (!strcmp(name, process_missing_bindings[i])) {
            JS_ThrowPlainError(ctx, "process.binding(\"%s" "\") is not implemented in Bun. If that breaks something, please file an issue and include a reproducible code sample.", name);
            return LK_EMPTY;
        }
    }
    if (!strcmp(name, "stream_wrap")) {
        JS_ThrowPlainError(ctx, "process.binding(\"stream_wrap" "\") is not implemented in Bun. Track the status & thumbs up the issue: https://github.com/oven-sh/bun/issues/" "4957");
        return LK_EMPTY;
    }
    return process_throw_unknown_binding(ctx, key);
}

/// Whether the function that called native code is one of src/js.
static bool process_is_called_by_builtin(JSContext *ctx)
{
    JSAtom file = JS_GetScriptOrModuleName(ctx, 1);
    const char *name = file == JS_ATOM_NULL ? NULL : JS_AtomToCString(ctx, file);
    JS_FreeAtom(ctx, file);
    static const char *const prefixes[] = { "node:", "bun:", "internal", "native" };
    bool is_builtin = false;
    for (size_t i = 0; name && i < countof(prefixes); i++)
        is_builtin = is_builtin || !strncmp(name, prefixes[i], strlen(prefixes[i]));
    JS_FreeCString(ctx, name);
    return is_builtin;
}

/// `process.binding(name)`. The warning comes once in a realm, and not for Bun's own calls.
static LkValue process_binding(JSContext *ctx, LkCallFrame *frame)
{
    ProcessRealm *realm = process_realm(ctx);
    bool warns = Bun__Node__ProcessPendingDeprecation && !realm->has_warned_of_binding && !process_is_called_by_builtin(ctx);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (warns) {
        LkValue message = process_text(ctx, "process.binding() is deprecated. Please use public APIs instead.");
        LkValue type = message == LK_EMPTY ? LK_EMPTY : process_text(ctx, "DeprecationWarning");
        LkValue code = type == LK_EMPTY ? LK_EMPTY : process_text(ctx, "DEP0111");
        if (code == LK_EMPTY)
            return LK_EMPTY;
        realm->has_warned_of_binding = true;
        Bun__Process__emitWarning(ctx, message, type, code, LK_UNDEFINED);
        if (JS_HasException(ctx))
            return LK_EMPTY;
    }
    JSValue key = JS_ToString(ctx, lk_decode(frame->argc ? frame->argv[0] : LK_UNDEFINED));
    size_t length = 0;
    const char *name = JS_IsException(key) ? NULL : JS_ToCStringLen(ctx, &length, key);
    LkValue binding = LK_EMPTY;
    if (name)
        binding = strlen(name) == length ? process_binding_named(ctx, name, key) : process_throw_unknown_binding(ctx, key);
    JS_FreeCString(ctx, name);
    JS_FreeValue(ctx, key);
    return binding;
}

enum {
    PROCESS_ANY = JS_PROP_C_W_E,
    PROCESS_ALIAS = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE,
};

#define PROCESS_FUNCTION(key, count, body) { key, LK_LAZY_FUNCTION, PROCESS_ANY, count, .function = body }
#define PROCESS_NATIVE(key, count, body) PROCESS_FUNCTION(key, count, bindgen_NodeProcess_js##body)
#define PROCESS_VALUE(key, make) { key, LK_LAZY_VALUE, PROCESS_ANY, 0, .value = make }
#define PROCESS_BUILTIN(key, export) { key, LK_LAZY_UNNAMED_BUILTIN_FUNCTION, PROCESS_ANY, 0, .text = export }
#define PROCESS_STRING(key, value) { key, LK_LAZY_TEXT, PROCESS_ANY, 0, .text = value }
#define PROCESS_ACCESSOR(key, flags, getter, setter) { key, LK_LAZY_ACCESSOR, flags, 0, .accessor = { getter, setter } }

/// The table `processObjectTable` of src/jsc/bindings/BunProcess.cpp, in its order.
static const LkLazyProperty process_table[] = {
    PROCESS_ACCESSOR("_eval", PROCESS_ANY, process_get_eval, process_do_nothing),
    PROCESS_FUNCTION("_getActiveHandles", 0, process_return_empty_array),
    PROCESS_FUNCTION("_getActiveRequests", 0, process_return_empty_array),
    PROCESS_NATIVE("_kill", 2, ReallyKill),
    PROCESS_FUNCTION("_linkedBinding", 0, process_do_nothing),
    PROCESS_VALUE("_preload_modules", process_empty_array),
    PROCESS_BUILTIN("_rawDebug", "rawDebug"),
    PROCESS_FUNCTION("_tickCallback", 0, process_do_nothing),
    PROCESS_NATIVE("abort", 1, Abort),
    PROCESS_VALUE("allowedNodeEnvironmentFlags", process_allowed_flags),
    PROCESS_BUILTIN("loadEnvFile", "loadEnvFile"),
    PROCESS_VALUE("finalization", process_finalization),
    PROCESS_STRING("arch", process_arch),
    PROCESS_VALUE("argv", Bun__Process__createArgv),
    PROCESS_VALUE("argv0", Bun__Process__createArgv0),
    PROCESS_NATIVE("assert", 1, Assert),
    PROCESS_NATIVE("availableMemory", 0, AvailableMemory),
    PROCESS_FUNCTION("binding", 1, process_binding),
    PROCESS_VALUE("browser", process_false),
    PROCESS_VALUE("channel", process_channel),
    PROCESS_NATIVE("chdir", 1, Chdir),
    PROCESS_VALUE("config", process_config),
    PROCESS_ACCESSOR("connected", PROCESS_ANY, process_get_connected, process_do_nothing),
    PROCESS_NATIVE("constrainedMemory", 0, ConstrainedMemory),
    PROCESS_NATIVE("cpuUsage", 1, CpuUsage),
    PROCESS_NATIVE("threadCpuUsage", 1, ThreadCpuUsage),
    PROCESS_NATIVE("cwd", 1, Cwd),
    PROCESS_ACCESSOR("debugPort", PROCESS_ANY, process_get_debug_port, process_set_debug_port),
    PROCESS_VALUE("disconnect", process_disconnect),
    PROCESS_FUNCTION("dlopen", 1, Process_functionDlopen),
    PROCESS_FUNCTION("emitWarning", 1, bindgen_Process_jsEmitWarning),
    PROCESS_VALUE("env", process_env),
    PROCESS_VALUE("execArgv", Bun__Process__createExecArgv),
    PROCESS_VALUE("execPath", Bun__Process__getExecPath),
    PROCESS_NATIVE("execve", 3, Execve),
    PROCESS_FUNCTION("exit", 1, bindgen_Process_jsExit),
    PROCESS_ACCESSOR("exitCode", JS_PROP_ENUMERABLE, process_get_exit_code, process_set_exit_code),
    PROCESS_FUNCTION("_fatalException", 1, bindgen_Process_jsFatalException),
    PROCESS_VALUE("features", process_features),
    PROCESS_FUNCTION("getActiveResourcesInfo", 0, process_return_empty_array),
    PROCESS_FUNCTION("getBuiltinModule", 1, process_get_builtin_module),
    PROCESS_FUNCTION("hasUncaughtExceptionCaptureCallback", 0, bindgen_Process_jsHasUncaughtExceptionCaptureCallback),
    PROCESS_VALUE("hrtime", process_hrtime),
    PROCESS_VALUE("isBun", process_true),
    PROCESS_NATIVE("kill", 2, Kill),
    PROCESS_VALUE("mainModule", process_main_module),
    PROCESS_VALUE("memoryUsage", process_memory_usage),
    PROCESS_VALUE("moduleLoadList", process_empty_array),
    PROCESS_VALUE("nextTick", process_next_tick),
    PROCESS_FUNCTION("openStdin", 0, bindgen_Process_jsOpenStdin),
    PROCESS_VALUE("pid", process_pid),
    PROCESS_STRING("platform", process_platform),
    PROCESS_ACCESSOR("ppid", PROCESS_ANY, process_get_ppid, process_set_ppid),
    PROCESS_FUNCTION("reallyExit", 1, bindgen_Process_jsReallyExit),
    PROCESS_FUNCTION("ref", 1, bindgen_Process_jsRef),
    PROCESS_VALUE("release", process_release),
    PROCESS_VALUE("report", process_report_object),
    PROCESS_NATIVE("resourceUsage", 0, ResourceUsage),
    PROCESS_VALUE("revision", process_revision),
    PROCESS_VALUE("send", process_send),
    PROCESS_NATIVE("setSourceMapsEnabled", 1, SetSourceMapsEnabled),
    PROCESS_FUNCTION("setUncaughtExceptionCaptureCallback", 1, bindgen_Process_jsSetUncaughtExceptionCaptureCallback),
    PROCESS_VALUE("stderr", process_stderr),
    PROCESS_VALUE("stdin", process_stdin),
    PROCESS_VALUE("stdout", process_stdout),
    PROCESS_ACCESSOR("title", PROCESS_ANY, process_get_title, process_set_title),
    PROCESS_NATIVE("umask", 1, Umask),
    PROCESS_FUNCTION("unref", 1, bindgen_Process_jsUnref),
    PROCESS_NATIVE("uptime", 1, Uptime),
    PROCESS_VALUE("version", process_version),
    PROCESS_VALUE("versions", process_versions),
#ifndef _WIN32
    PROCESS_NATIVE("getegid", 0, Getegid),
    PROCESS_NATIVE("geteuid", 0, Geteuid),
    PROCESS_NATIVE("getgid", 0, Getgid),
    PROCESS_NATIVE("getgroups", 0, Getgroups),
    PROCESS_NATIVE("getuid", 0, Getuid),
    PROCESS_NATIVE("setegid", 1, Setegid),
    PROCESS_NATIVE("seteuid", 1, Seteuid),
    PROCESS_NATIVE("setgid", 1, Setgid),
    PROCESS_NATIVE("setgroups", 1, Setgroups),
    PROCESS_NATIVE("initgroups", 2, Initgroups),
    PROCESS_NATIVE("setuid", 1, Setuid),
#endif
};

static const LkLazyProperty process_tag_and_state[] = {
    PROCESS_STRING("[Symbol.toStringTag]", "process"),
    PROCESS_VALUE("_exiting", process_false),
};

/// `bun test` runs many main modules with one `process`.
static const LkLazyProperty process_main_module_of_test = PROCESS_ACCESSOR("mainModule", PROCESS_ANY, process_get_main_module, process_set_main_module);

/// What Node has only on its main thread.
static const LkLazyProperty process_of_main_thread[] = {
    PROCESS_FUNCTION("_debugEnd", 0, process_do_nothing),
    PROCESS_FUNCTION("_debugProcess", 0, process_do_nothing),
    PROCESS_FUNCTION("_startProfilerIdleNotifier", 0, process_do_nothing),
    PROCESS_FUNCTION("_stopProfilerIdleNotifier", 0, process_do_nothing),
};

/// A program that assigns to one of them changes nothing. Each is there only with its flag, and `process.noDeprecation`
/// without `--no-deprecation` is an ordinary property that the program makes.
static bool process_define_aliases(JSContext *ctx, JSValueConst properties)
{
    static const struct {
        const bool *flag;
        LkLazyProperty property;
    } aliases[] = {
        { &Bun__Node__ProcessTraceWarnings, { "traceProcessWarnings", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
        { &Bun__Node__ProcessTraceDeprecation, { "traceDeprecation", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
        { &Bun__Node__ProcessThrowDeprecation, { "throwDeprecation", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
        { &Bun__Node__ProcessNoDeprecation, { "noDeprecation", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
        { &Bun__Node__ProcessPendingDeprecation, { "pendingDeprecation", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
        { &Bun__Node__ProcessNoWarnings, { "noProcessWarnings", LK_LAZY_VALUE, PROCESS_ALIAS, 0, .value = process_true } },
    };
    for (size_t i = 0; i < countof(aliases); i++)
        if (*aliases[i].flag && lk_lazy_define(ctx, properties, &aliases[i].property, 1) < 0)
            return false;
    return true;
}

/// `process_table`, where `bun test` has another `mainModule` in the same place.
static bool process_define_table(JSContext *ctx, JSValueConst properties)
{
    uint32_t main_module = 0;
    while (strcmp(process_table[main_module].name, "mainModule"))
        main_module++;
    return lk_lazy_define(ctx, properties, process_table, main_module) >= 0
        && lk_lazy_define(ctx, properties, isBunTest ? &process_main_module_of_test : &process_table[main_module], 1) >= 0
        && lk_lazy_define(ctx, properties, &process_table[main_module + 1], countof(process_table) - main_module - 1) >= 0;
}

static JSValue process_create_properties(JSContext *ctx)
{
    JSValue properties = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(properties))
        return properties;
    bool is_made = process_define_table(ctx, properties)
        && lk_lazy_define(ctx, properties, process_tag_and_state, countof(process_tag_and_state)) >= 0
        && (Bun__VM__isNodeWorker() || lk_lazy_define(ctx, properties, process_of_main_thread, countof(process_of_main_thread)) >= 0)
        && process_define_aliases(ctx, properties);
    if (is_made)
        return properties;
    JS_FreeValue(ctx, properties);
    return JS_EXCEPTION;
}

static bool process_install_warning_listener(JSContext *ctx, LkValue process)
{
    LkValue listener = Bun__Process__createDefaultWarningListener(ctx);
    if (JS_HasException(ctx))
        return false;
    if (!JS_IsObject(lk_decode(listener)))
        return true;
    static const char name[] = "warning";
    Bun__Bindgen__EventEmitterMemberFunction__installListener(ctx, process, (ProcessBytes){ (const uint8_t *)name, strlen(name) }, listener);
    return !JS_HasException(ctx);
}

/// `process` of a realm. Unit `vm` keeps it, and asks once.
LkValue createProcessObject(JSContext *ctx)
{
    static const char *const settling[PROCESS_SETTLED_COUNT] = { "stdout", "stderr", "argv" };
    JSValue properties = process_create_properties(ctx);
    if (JS_IsException(properties))
        return LK_EMPTY;
    JSPropertyEnum *initial;
    uint32_t initial_count;
    LkValue process = JS_GetOwnPropertyNames(ctx, &initial, &initial_count, properties, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_PRIVATE_MASK) < 0
        ? LK_EMPTY
        : bindgen_create(ctx, &bindgen_class_EventEmitter, LK_EMPTY, NULL);
    if (process == LK_EMPTY) {
        JS_FreePropertyEnum(ctx, initial, initial_count);
        JS_FreeValue(ctx, properties);
        return LK_EMPTY;
    }
    Bun__Bindgen__EventEmitter__initializePayload(ctx, bindgen_payload(process, &bindgen_class_EventEmitter));
    ProcessRealm *realm = lk_state(ctx, LK_UNIT_PROCESS, &process_realm_ops);
    assert(!realm->link.next);
    *realm = (ProcessRealm){ .process = lk_dup(process), .properties = properties, .initial = initial, .initial_count = initial_count };
    for (int i = 0; i < PROCESS_BINDING_COUNT; i++)
        realm->bindings[i] = JS_UNDEFINED;
    for (int i = 0; i < PROCESS_SETTLED_COUNT; i++)
        realm->settling_names[i] = JS_NewAtom(ctx, settling[i]);
    list_add_tail(&realm->link, &process_runtime(ctx->rt)->realms);
    JSObject *object = JS_VALUE_GET_OBJ(realm->process);
    if (js_shape_prepare_update(ctx, object, NULL)) {
        process_realm_release(ctx->rt, realm);
        return LK_EMPTY;
    }
    object->shape->answers_names = 1;
    ctx->rt->class_array[object->class_id].exotic = &process_methods;
    object->is_exotic = true;
    Bun__Process__didCreate(ctx, lk_own(ctx, JS_GetPrototype(ctx, realm->process)));
    if (!JS_HasException(ctx) && process_install_warning_listener(ctx, process))
        return process;
    process_realm_release(ctx->rt, realm);
    return LK_EMPTY;
}

/// Making it runs no script, so what is pending, as in a thread that is being taken down, waits until it is there, with the
/// async context that it was thrown in.
LkValue Bun__Process__object(JSContext *ctx)
{
    bool is_pending = JS_HasException(ctx);
    JSValue async_context = JS_GetExceptionAsyncContext(JS_GetRuntime(ctx));
    JSValue pending = is_pending ? JS_GetException(ctx) : JS_UNDEFINED;
    LkValue process = process_self(ctx);
    if (process == LK_EMPTY)
        abort();
    if (is_pending)
        js_throw_from(ctx, pending, async_context);
    else
        JS_FreeValue(ctx, async_context);
    return process;
}

/// LK_EMPTY if nothing has read `process` yet.
LkValue Bun__Process__objectIfCreated(JSContext *ctx)
{
    ProcessRealm *realm = process_realm(ctx);
    return realm ? lk_own(ctx, js_dup(realm->process)) : LK_EMPTY;
}

LkValue Bun__Process__environment(JSContext *ctx)
{
    return lk_own(ctx, lk_process_env(ctx));
}

bool Bun__Process__mustNotRunScript(JSContext *ctx)
{
    return JS_HasException(ctx) || __js_poll_interrupts(ctx) != 0;
}

LkValue Bun__Process__readMember(JSContext *ctx, LkValue target, const EncodedSlice *name, bool is_registered_symbol)
{
    JSValue key = lk_from_slice(ctx, *name);
    if (is_registered_symbol && !JS_IsException(key)) {
        const char *text = JS_ToCString(ctx, key);
        JS_FreeValue(ctx, key);
        key = text ? JS_NewSymbol(ctx, text, true) : JS_EXCEPTION;
        JS_FreeCString(ctx, text);
    }
    JSAtom atom = JS_IsException(key) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
    JS_FreeValue(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue value = lk_own(ctx, JS_GetProperty(ctx, lk_decode(target), atom));
    JS_FreeAtom(ctx, atom);
    return value;
}

bool Bun__Process__isLooselyEqual(JSContext *ctx, LkValue left, LkValue right)
{
    return JS_IsEqual(ctx, lk_decode(left), lk_decode(right)) > 0;
}

/// The numbers are those of `InternalFunction` in src/jsc/process.rs. LK_EMPTY with an exception if it cannot be made: its
/// first use runs script, and a thread that is being taken down runs none.
LkValue Bun__Process__internalFunction(JSContext *ctx, uint8_t which)
{
    static const char *const names[] = { "createOnWarning", "initializeNextTickQueue" };
    return lk_builtin_function(ctx, names[which]);
}

/// Only the realm that a thread runs its program in drains a queue of ticks.
LkValue Bun__Process__nextTickQueue(JSContext *ctx)
{
    return lk_realm_is_main(ctx) && !lk_realm_is_retired(ctx) ? lk_next_tick_queue(ctx) : LK_EMPTY;
}

/// Every function of src/js is in the executable.
bool Bun__Process__isLeftOut(LkValue function)
{
    return false;
}

/// The engine takes no signal for itself.
bool Bun__Process__isSignalOfEngine(JSContext *ctx, int number)
{
    return false;
}

/// Finding the `ArrayBuffer`s walks the heap. `used` is as of the last collection, and all of `total` before the first.
void Bun__Process__heapUsage(JSContext *ctx, ProcessHeapUsage *usage)
{
    JSRuntime *rt = ctx->rt;
    *usage = (ProcessHeapUsage){
        .total = JSC__VM__heapCapacity(rt),
        .used = lk_vm_used_at_collection(rt),
        .external = JSC__VM__extraMemorySize(rt),
    };
    if (!usage->used)
        usage->used = usage->total;
    if (usage->total < usage->used)
        usage->total = usage->used;
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        JSObject *object = (JSObject *)header;
        if ((object->class_id == JS_CLASS_ARRAY_BUFFER || object->class_id == JS_CLASS_SHARED_ARRAY_BUFFER) && object->u.array_buffer)
            usage->array_buffers += object->u.array_buffer->byte_length;
    }
}

/// `argv[1]` is the main module, and `bun test --isolate=modules` runs many with one `process`. A deleted `argv` stays
/// deleted.
void Bun__Process__resetArgv(JSContext *ctx)
{
    ProcessRealm *realm = process_realm(ctx);
    if (!realm || !realm->settled[PROCESS_SETTLED_ARGV]
        || JS_GetOwnProperty(ctx, NULL, realm->properties, realm->settling_names[PROCESS_SETTLED_ARGV]) <= 0)
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue argv = Bun__Process__createArgv(ctx);
    if (argv != LK_EMPTY && JS_DefinePropertyValueStr(ctx, realm->properties, "argv", lk_dup(argv), JS_PROP_C_W_E) >= 0) {
        JSValue bun = lk_realm_object(ctx, LK_REALM_BUN);
        if (!JS_IsException(bun))
            JS_SetPropertyStr(ctx, bun, "argv", lk_dup(argv));
        JS_FreeValue(ctx, bun);
    }
    lk_scope_close(runtime, mark);
}

void lk_process_open_cluster_channel(JSContext *ctx)
{
    Bun__Process__openChannelOfClusterWorker(ctx);
}

static _Atomic bool process_has_stream_of_errors;

/// Says that `process.stderr` is there. A cut leaves this function out together with the stream, and what stands in its
/// place does nothing (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own: the linker makes one of two
/// functions with the same code, and a function that shares its code is not left out.
__attribute__((noinline)) void lk_stream_of_errors_use(void)
{
    atomic_store_explicit(&process_has_stream_of_errors, true, memory_order_relaxed);
}

/// Whether a warning goes to the file of errors itself, because a cut has left out `process.stderr`.
bool lk_process_writes_warnings_itself(void)
{
    lk_stream_of_errors_use();
    return !atomic_load_explicit(&process_has_stream_of_errors, memory_order_relaxed);
}

static LkValue process_write_warning(JSContext *ctx, LkCallFrame *frame, bool has_stream)
{
    LkValue text = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    JSValueConst file = frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED;
    if (JS_IsString(file)) {
        size_t path_length;
        const char *path = JS_ToCStringLen(ctx, &path_length, file);
        if (!path)
            return LK_EMPTY;
        size_t length;
        const char *bytes = path_length ? JS_ToCStringLen(ctx, &length, lk_decode(text)) : NULL;
        bool is_written = bytes && Bun__Node__appendToFile((const uint8_t *)path, path_length, (const uint8_t *)bytes, length);
        bool has_failed = path_length && !bytes;
        JS_FreeCString(ctx, bytes);
        JS_FreeCString(ctx, path);
        if (has_failed)
            return LK_EMPTY;
        if (is_written)
            return LK_UNDEFINED;
    }
    if (!has_stream || (JS_IsBool(file) && JS_VALUE_GET_BOOL(file))) {
        size_t length;
        const char *bytes = JS_ToCStringLen(ctx, &length, lk_decode(text));
        if (!bytes)
            return LK_EMPTY;
        fwrite(bytes, 1, length, stderr);
        fflush(stderr);
        JS_FreeCString(ctx, bytes);
        return LK_UNDEFINED;
    }
    LkValue self = process_self(ctx);
    LkValue stream = self == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(self), "stderr"));
    LkValue write = stream == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(stream), "write"));
    if (write == LK_EMPTY)
        return LK_EMPTY;
    if (!JS_IsFunction(ctx, lk_decode(write))) {
        JS_ThrowTypeError(ctx, "process.stderr.write is not a function");
        return LK_EMPTY;
    }
    return lk_call(ctx, write, stream, 1, &text) == LK_EMPTY ? LK_EMPTY : LK_UNDEFINED;
}

/// Appends its first argument to the file that the second names. Without one, or if that fails, it goes to
/// `process.stderr.write`, and to the file of errors if a cut has left that stream out. `true` is the file of errors.
LkValue Bun__Process__writeWarning(JSContext *ctx, LkCallFrame *frame)
{
    return process_write_warning(ctx, frame, !lk_process_writes_warnings_itself());
}

/// The native emitter of `process` calls it after a listener was added or removed.
bool Bun__Bindgen__EventEmitterMemberFunction__didChangeListeners(JSContext *ctx, LkValue self, LkValue name, bool is_added)
{
    BunString event = lk_to_bun(ctx, lk_decode(name));
    if (JS_HasException(ctx))
        return false;
    Bun__Process__didChangeListeners(lk_realm_default(ctx), &event, is_added);
    process_string_free(&event);
    return !JS_HasException(ctx);
}

bool Bun__Bindgen__EventEmitterMemberFunction__defineAsEventsOf(JSContext *ctx, LkValue self, LkValue target)
{
    return JS_DefinePropertyValueStr(ctx, lk_decode(target), "_events", lk_dup(self), JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
}

/// Script that runs until `Bun__ErrorHandlerContext__leaveRealm` is of the realm. Returns the async context to put back.
LkValue Bun__ErrorHandlerContext__enterRealm(JSContext *ctx, uint32_t *previously_entered)
{
    const void *context = Bun__Bindgen__DomContextNative__ofRealm(ctx);
    *previously_entered = Bun__VirtualMachine__replaceEnteredContext(lk_context(ctx)->bun_vm, Bun__Bindgen__DomContextNative__identifier(context));
    LkValue previous = lk_own(ctx, JS_GetAsyncContext(ctx->rt));
    JS_SetAsyncContext(ctx->rt, lk_dup(Bun__AsyncContext__currentStores(ctx)));
    return previous;
}

void Bun__ErrorHandlerContext__leaveRealm(JSContext *ctx, LkValue previous, uint32_t previously_entered)
{
    Bun__VirtualMachine__replaceEnteredContext(lk_context(ctx)->bun_vm, previously_entered);
    JS_SetAsyncContext(ctx->rt, lk_dup(previous));
}

LkValue jsFunctionReportUncaughtException(JSContext *ctx, LkCallFrame *frame)
{
    Bun__reportUnhandledError(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

/// `node:events` hands it `EventEmitter.prototype`, which goes above the native prototype of `process`. Where that cannot
/// be relinked, `process` keeps its chain.
LkValue jsFunctionMakeProcessInheritFrom(JSContext *ctx, LkCallFrame *frame)
{
    LkValue wanted = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    JSValue process = lk_realm_object(ctx, LK_REALM_PROCESS);
    JSValue own = JS_IsException(process) ? process : JS_GetPrototype(ctx, process);
    if (JS_IsObject(own) && JS_IsObject(lk_decode(wanted)) && !JS_IsStrictEqual(ctx, own, ctx->class_proto[JS_CLASS_OBJECT])) {
        bool inherits_already = false;
        for (JSObject *p = JS_VALUE_GET_OBJ(own)->shape->proto; p && !inherits_already; p = p->shape->proto)
            inherits_already = p == JS_VALUE_GET_PTR(lk_decode(wanted));
        if (!inherits_already)
            JS_SetPrototype(ctx, own, lk_decode(wanted));
    }
    JS_FreeValue(ctx, own);
    JS_FreeValue(ctx, process);
    if (JS_HasException(ctx) && !JS_IsUncatchableError(ctx->rt->current_exception))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

/// Whether the argument is what the program finds at `process.stdout` or `process.stderr`. `undefined` if one of the two
/// is still to be made: that is not done to answer. `globalThis.process` is read once, and again for the second stream
/// only if the first was read in a way that can run code of the program.
LkValue jsFunctionIsStandardOutputStream(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst asked = lk_decode(frame->argc ? frame->argv[0] : LK_UNDEFINED);
    static const char *const names[] = { [PROCESS_SETTLED_STDOUT] = "stdout", [PROCESS_SETTLED_STDERR] = "stderr" };
    bool is_unmade = false;
    LkValue holder = LK_EMPTY;
    for (size_t i = 0; i < countof(names); i++) {
        if (holder == LK_EMPTY) {
            JSAtom process_name = JS_NewAtom(ctx, "process");
            holder = lk_own(ctx, JS_GetPropertyInternal(ctx, ctx->global_obj, process_name, ctx->global_obj, true));
            JS_FreeAtom(ctx, process_name);
            if (holder == LK_EMPTY)
                return LK_EMPTY;
        }
        ProcessRealm *realm = JS_IsObject(lk_decode(holder)) ? process_realm_of(ctx->rt, lk_decode(holder)) : NULL;
        if (realm && !realm->settled[i]) {
            is_unmade = true;
            continue;
        }
        LkValue held = LK_EMPTY;
        JSPropertyDescriptor own;
        int found = realm ? JS_GetOwnProperty(ctx, &own, lk_decode(holder), realm->settling_names[i]) : false;
        if (found < 0)
            return LK_EMPTY;
        if (found) {
            if (!(own.flags & JS_PROP_GETSET))
                held = lk_own(ctx, js_dup(own.value));
            JS_FreeValue(ctx, own.value);
            JS_FreeValue(ctx, own.getter);
            JS_FreeValue(ctx, own.setter);
        }
        if (held == LK_EMPTY) {
            held = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(holder), names[i]));
            if (held == LK_EMPTY)
                return LK_EMPTY;
            holder = LK_EMPTY;
        }
        if (JS_IsStrictEqual(ctx, lk_decode(held), asked))
            return LK_TRUE;
    }
    return is_unmade ? LK_UNDEFINED : LK_FALSE;
}

#ifndef _WIN32

/// The action of the kernel: nothing stands between it and the program.
int Bun__setSignalAction(int number, const struct sigaction *action, struct sigaction *previous)
{
    return sigaction(number, action, previous);
}

void Bun__setDefaultSignalAction(int number)
{
    signal(number, SIG_DFL);
}

/// Only compiled code raises a signal that is a crash of Bun although the program listens for it.
bool Bun__mayReportOwnCrash(int number)
{
    return false;
}

void Bun__reportOwnCrash(int number, siginfo_t *info, void *context)
{
}

/// Runs `function` here: no thread of the engine is ever suspended, so there is nothing to hold back.
int Bun__callWithoutThreadSuspension(int (*function)(void *), void *context)
{
    return function(context);
}

#endif
