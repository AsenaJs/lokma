#include "../builtins.h"
#include "../module_live.h"
#include "../realm.h"
#include "ErrorCode.generated.h"

#include <signal.h>

void lk_error_ensure_stack(JSContext *ctx, JSValueConst error);
bool json_install(JSContext *ctx);
bool collation_install(JSContext *ctx);
bool intl_format_install(JSContext *ctx);
bool lk_vm_define_temporal(JSContext *ctx);
bool JSC__VM__executionForbidden(JSRuntime *rt);
bool lk_must_end(JSRuntime *rt);
bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx);
void JSC__JSGlobalObject__throwTerminationException(JSContext *ctx);
void JSC__JSGlobalObject__addGc(JSContext *ctx);
void JSGlobalObject__clearTerminationException(JSContext *ctx);
bool JSGlobalObject__clearExceptionExceptTermination(JSContext *ctx);
LkValue JSGlobalObject__tryTakeException(JSContext *ctx);
void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
uint8_t Bun__codeGenerationFromStrings(void);
bool Bun__isCodeGenerationFromStringsStrictByFlags(void);
LkValue JSBuffer__prototype(JSContext *ctx);
LkValue jsFunctionMakeErrorWithCode(JSContext *ctx, LkCallFrame *frame);
uint64_t highway_xxhash3_64(const uint8_t *input, size_t length, uint64_t seed);
#if !defined(_WIN32)
void Bun__onPosixSignal(int number);
void Bun__ensureSignalHandler(void);
#endif

#define NODE_VM_DEFAULT_FILENAME "evalmachine.<anonymous>"
#define NODE_VM_STRINGS_DISALLOWED "Code generation from strings disallowed for this context"
#define NODE_VM_NO_IMPORT_CALLBACK "A dynamic import callback was not specified."
#define NODE_VM_LISTENERS 64

/// A longer source line gets no arrow in the stack of an error, as in Node.
#define NODE_VM_LONGEST_ARROW_LINE 1024

/// `columnOffset` is applied by that many spaces before the first line. No line of real code starts further right.
#define NODE_VM_MAX_COLUMN_OFFSET 65536

/// The place of a hash in front of the bytes of `cachedData`, and of the hash of the source after it.
#define NODE_VM_CACHE_HEADER 16

enum {
    NODE_VM_MODE_STRICT_NO_STRINGS = 2,
};

/// What `cachedData` was made of. It is part of what identifies it, so one kind does not accept the data of another.
typedef enum NodeVmCacheKind {
    NODE_VM_CACHE_OF_SCRIPT,
    NODE_VM_CACHE_OF_FUNCTION,
    NODE_VM_CACHE_OF_MODULE,
} NodeVmCacheKind;

/// What every function of a compiled source refers to through its last constant: it lives as long as that code does.
enum {
    NODE_VM_CODE_CALLBACK,
    NODE_VM_CODE_OWNER,
    NODE_VM_CODE_TEXT,
    NODE_VM_CODE_FILENAME,
    NODE_VM_CODE_MODULE,
    NODE_VM_CODE_SLOTS,
};

typedef struct NodeVmCode {
    int line_offset;
    int padding;
} NodeVmCode;

enum {
    NODE_VM_SCRIPT_CODE,
    NODE_VM_SCRIPT_PROGRAM,
    NODE_VM_SCRIPT_CACHED_DATA,
    NODE_VM_SCRIPT_SLOTS,
};

typedef struct NodeVmScript {
    uint8_t *bytecode;
    size_t bytecode_length;
    bool produces_cached_data;
    int8_t is_rejected;
} NodeVmScript;

typedef struct NodeVmGlobal {
    WriteBarrier sandbox;
    WriteBarrier real;
} NodeVmGlobal;

/// The order of the run that listens, times two, plus one once a SIGINT reached it. 0 while the place is free.
typedef struct NodeVmListener {
    _Atomic(uint64_t) state;
} NodeVmListener;

typedef struct NodeVmRun NodeVmRun;

/// One run with a `timeout` or `breakOnSigint`. Runs can be nested.
struct NodeVmRun {
    NodeVmRun *enclosing;
    NodeVmListener *listener;
    int64_t timeout;
    uint64_t deadline;
    uint64_t enclosing_wake_at;
    bool is_late;
    bool is_interrupted;
};

typedef struct NodeVmRuntime {
    bool is_ready;
    JSClassID context_class;
    JSClassID global_class;
    JSClassID definition_class;
    const LkClass *script_class;
    const LkClass *code_class;
    const LkClass *module_class;
    uint32_t last_module;
    JSAtom context_mark;
    JSAtom import_mark;
    NodeVmRun *innermost;
    JSInterruptHandler *enclosing_handler;
    void *enclosing_handler_opaque;
    JSImportCallFunc *default_import;
    void *default_import_opaque;
    JSImportMetaFunc *default_meta;
    void *default_meta_opaque;
    JSDynamicCodeHooks default_hooks;
    void *default_hooks_opaque;
} NodeVmRuntime;

typedef struct NodeVmRealm {
    bool is_ready;
    bool is_context;
    bool allows_strings;
    bool allows_wasm;
    bool has_own_queue;
    WriteBarrier importer;
    WriteBarrier script_constructor;
    WriteBarrier script_prototype;
    WriteBarrier module_constructor;
    WriteBarrier module_prototype;
    WriteBarrier waiting;
    WriteBarrier dont_contextify;
    WriteBarrier use_default_loader;
    WriteBarrier context_object;
} NodeVmRealm;

typedef struct NodeVmContextOptions {
    bool allows_strings;
    bool allows_wasm;
    bool has_own_queue;
    JSValue importer;
} NodeVmContextOptions;

typedef struct NodeVmOptions {
    JSValue filename;
    JSValue importer;
    JSValue cached_data;
    JSValue extensions;
    JSContext *parsing_context;
    int32_t line_offset;
    int32_t column_offset;
    int64_t timeout;
    bool has_filename;
    bool has_timeout;
    bool produces_cached_data;
    bool displays_errors;
    bool breaks_on_sigint;
} NodeVmOptions;

typedef struct NodeVmFailure {
    bool has_position;
    size_t offset;
    int line;
} NodeVmFailure;

/// `--expose-gc`: for the whole process, and for the contexts that are made after it is set.
static _Atomic(bool) node_vm_new_contexts_have_gc;

static NodeVmListener node_vm_listeners[NODE_VM_LISTENERS];
static _Atomic(uint64_t) node_vm_last_listener;
static pthread_mutex_t node_vm_listeners_lock = PTHREAD_MUTEX_INITIALIZER;
static int node_vm_listener_count;

static void node_vm_runtime_release(JSRuntime *rt, void *opaque)
{
    NodeVmRuntime *state = opaque;
    if (!state->is_ready)
        return;
    JSAtom marks[] = { state->context_mark, state->import_mark };
    state->context_mark = state->import_mark = JS_ATOM_NULL;
    for (size_t i = 0; i < countof(marks); i++)
        JS_FreeAtomRT(rt, marks[i]);
}

static const LkStateOps node_vm_runtime_ops = { .size = sizeof(NodeVmRuntime), .release = node_vm_runtime_release };

#define NODE_VM_REALM_VALUES(X) \
    X(importer)                 \
    X(script_constructor)       \
    X(script_prototype)         \
    X(module_constructor)       \
    X(module_prototype)         \
    X(waiting)                  \
    X(dont_contextify)          \
    X(use_default_loader)       \
    X(context_object)

static void node_vm_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    NodeVmRealm *realm = opaque;
    if (!realm->is_ready)
        return;
#define X(name) WriteBarrier_mark(rt, &realm->name, mark);
    NODE_VM_REALM_VALUES(X)
#undef X
}

static void node_vm_realm_release(JSRuntime *rt, void *opaque)
{
    NodeVmRealm *realm = opaque;
    if (!realm->is_ready)
        return;
#define X(name) lk_field_clear(rt, &realm->name);
    NODE_VM_REALM_VALUES(X)
#undef X
}

static const LkStateOps node_vm_realm_ops = {
    .size = sizeof(NodeVmRealm),
    .mark = node_vm_realm_mark,
    .release = node_vm_realm_release,
};

static NodeVmRealm *node_vm_realm(JSContext *ctx)
{
    NodeVmRealm *realm = lk_state(ctx, LK_UNIT_NODEVM, &node_vm_realm_ops);
    if (realm->is_ready)
        return realm;
#define X(name) WriteBarrier_initialize(&realm->name, JS_UNDEFINED);
    NODE_VM_REALM_VALUES(X)
#undef X
    realm->allows_strings = true;
    realm->allows_wasm = true;
    realm->is_ready = true;
    return realm;
}

static void node_vm_context_finalizer(JSRuntime *rt, JSValueConst object)
{
    JSContext *ctx = JS_GetOpaque(object, JS_GetClassID(object));
    if (ctx)
        js_realm_edge_drop(ctx);
}

static void node_vm_context_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    JSContext *ctx = JS_GetOpaque(object, JS_GetClassID(object));
    if (ctx)
        js_realm_edge_mark(rt, ctx, mark);
}

static void node_vm_global_finalizer(JSRuntime *rt, JSValueConst object)
{
    NodeVmGlobal *global = JS_GetOpaque(object, JS_GetClassID(object));
    if (!global)
        return;
    WriteBarrier_destroy(rt, &global->sandbox);
    WriteBarrier_destroy(rt, &global->real);
    js_free_rt(rt, global);
}

static void node_vm_global_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    NodeVmGlobal *global = JS_GetOpaque(object, JS_GetClassID(object));
    if (!global)
        return;
    WriteBarrier_mark(rt, &global->sandbox, mark);
    WriteBarrier_mark(rt, &global->real, mark);
}

enum {
    NODE_VM_UNLINKED,
    NODE_VM_LINKING,
    NODE_VM_LINKED,
    NODE_VM_EVALUATING,
    NODE_VM_EVALUATED,
    NODE_VM_ERRORED,
};

enum {
    NODE_VM_MODULE_IDENTIFIER,
    NODE_VM_MODULE_CONTEXT,
    NODE_VM_MODULE_WRAPPER,
    NODE_VM_MODULE_CODE,
    NODE_VM_MODULE_DEFINITION,
    NODE_VM_MODULE_REQUESTS,
    NODE_VM_MODULE_DEPENDENCIES,
    NODE_VM_MODULE_NAMESPACE,
    NODE_VM_MODULE_RESULT,
    NODE_VM_MODULE_ERROR,
    NODE_VM_MODULE_CACHED_DATA,
    NODE_VM_MODULE_INITIALIZE_META,
    NODE_VM_MODULE_META,
    NODE_VM_MODULE_STEPS,
    NODE_VM_MODULE_ASYNC_CONTEXT,
    NODE_VM_MODULE_SLOTS,
};

typedef struct NodeVmModule {
    uint8_t status;
    bool is_synthetic;
    bool is_link_called;
    bool is_visited;
    int line_offset;
    int column_offset;
} NodeVmModule;

typedef struct NodeVmDefinition {
    JSModuleDef *definition;
} NodeVmDefinition;

/// The engine keeps the modules of a realm until the realm ends. Those of `vm.Module` belong to an object instead, which goes
/// when no code and no importer of the module is left.
static void node_vm_definition_free(JSRuntime *rt, JSModuleDef *definition)
{
    JSContext shell = { .rt = rt };
    js_free_module_def(&shell, definition);
}

static void node_vm_definition_finalizer(JSRuntime *rt, JSValueConst object)
{
    NodeVmDefinition *owner = JS_GetOpaque(object, JS_GetClassID(object));
    if (!owner)
        return;
    node_vm_definition_free(rt, owner->definition);
    js_free_rt(rt, owner);
}

static void node_vm_definition_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    NodeVmDefinition *owner = JS_GetOpaque(object, JS_GetClassID(object));
    if (owner)
        js_mark_module_def(rt, owner->definition, mark);
}

static void node_vm_free_script(void *native)
{
    NodeVmScript *script = native;
    free(script->bytecode);
    free(script);
}

static const JSClassExoticMethods node_vm_global_methods;

static NodeVmRuntime *node_vm_runtime(JSRuntime *rt)
{
    NodeVmRuntime *state = lk_runtime_state(rt, LK_UNIT_NODEVM, &node_vm_runtime_ops);
    if (state->is_ready)
        return state;
    LkRuntime *runtime = lk_runtime_of(rt);
    lk_register_internal_class(runtime, &state->context_class, &(JSClassDef){
        .class_name = "Context",
        .finalizer = node_vm_context_finalizer,
        .gc_mark = node_vm_context_mark,
    });
    lk_register_internal_class(runtime, &state->global_class, &(JSClassDef){
        .class_name = "Object",
        .finalizer = node_vm_global_finalizer,
        .gc_mark = node_vm_global_mark,
        .exotic = (JSClassExoticMethods *)&node_vm_global_methods,
    });
    lk_register_internal_class(runtime, &state->definition_class, &(JSClassDef){
        .class_name = "ModuleDefinition",
        .finalizer = node_vm_definition_finalizer,
        .gc_mark = node_vm_definition_mark,
    });
    state->script_class = lk_class_register(rt, "Script", NODE_VM_SCRIPT_SLOTS, node_vm_free_script);
    state->code_class = lk_class_register(rt, "Code", NODE_VM_CODE_SLOTS, free);
    state->module_class = lk_class_register(rt, "NodeVMModule", NODE_VM_MODULE_SLOTS, free);
    state->is_ready = true;
    return state;
}

static JSAtom node_vm_mark(JSContext *ctx, JSAtom *mark, const char *name)
{
    if (*mark != JS_ATOM_NULL)
        return *mark;
    JSValue symbol = JS_NewPrivateSymbol(ctx, name);
    if (JS_IsException(symbol))
        abort();
    *mark = JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    if (*mark == JS_ATOM_NULL)
        abort();
    return *mark;
}

/// Hangs `value` on an object under a private symbol. The property goes into its shape without asking the object, because
/// a proxy would see it in its traps and an object that is frozen would refuse it.
static bool node_vm_attach(JSContext *ctx, JSValueConst object, JSAtom mark, JSValue value)
{
    return js_add_own(ctx, JS_VALUE_GET_OBJ(object), mark, 0, value) >= 0;
}

static JSValueConst node_vm_attached(JSValueConst object, JSAtom mark)
{
    return JS_IsObject(object) && mark != JS_ATOM_NULL ? js_own_data(JS_VALUE_GET_OBJ(object), mark) : JS_UNDEFINED;
}

/// The context that `vm.createContext()` made for this object, or NULL.
static JSContext *node_vm_context_of(JSRuntime *rt, JSValueConst object)
{
    NodeVmRuntime *state = node_vm_runtime(rt);
    JSValueConst holder = node_vm_attached(object, state->context_mark);
    return JS_IsObject(holder) ? JS_GetOpaque(holder, state->context_class) : NULL;
}

static LkInstance *node_vm_code_of(JSRuntime *rt, const JSCode *function)
{
    const NodeVmRuntime *state = lk_runtime_of(rt)->states[LK_UNIT_NODEVM].state;
    if (!state || !state->is_ready || !function || !js_listing_constant_count(function))
        return NULL;
    JSValueConst last = js_listing_constant(function, js_listing_constant_count(function) - 1);
    return JS_IsObject(last) ? lk_instance_of(last, state->code_class) : NULL;
}

static LkValue node_vm_text(JSContext *ctx, const char *text)
{
    return lk_own(ctx, JS_NewString(ctx, text));
}

static LkValue node_vm_throw_with(JSContext *ctx, int code, const char *name, LkValue second, LkValue third)
{
    LkValue arguments[] = { lk_peek(js_int32(code)), node_vm_text(ctx, name), second, third };
    LkCallFrame frame = { .ctx = ctx, .argc = countof(arguments), .argv = arguments };
    LkValue error = jsFunctionMakeErrorWithCode(ctx, &frame);
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
    return LK_EMPTY;
}

static bool node_vm_throw_type(JSContext *ctx, const char *name, const char *expected, JSValueConst value)
{
    node_vm_throw_with(ctx, LK_ERR_INVALID_ARG_TYPE, name, node_vm_text(ctx, expected), lk_peek(value));
    return false;
}

static bool node_vm_throw_instance(JSContext *ctx, const char *name, const char *expected, JSValueConst value)
{
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list) || JS_SetPropertyUint32(ctx, list, 0, JS_NewString(ctx, expected)) < 0) {
        JS_FreeValue(ctx, list);
        return false;
    }
    node_vm_throw_with(ctx, LK_ERR_INVALID_ARG_TYPE, name, lk_own(ctx, list), lk_peek(value));
    return false;
}

static LkValue node_vm_throw_value(JSContext *ctx, const char *name, LkValue value, const char *reason)
{
    return node_vm_throw_with(ctx, LK_ERR_INVALID_ARG_VALUE, name, value, node_vm_text(ctx, reason));
}

static LkValue node_vm_throw_not_a_context(JSContext *ctx)
{
    JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_ARG_TYPE", "The \"contextifiedObject\" argument must be an vm.Context"));
    return LK_EMPTY;
}

static bool node_vm_refuses_strings(JSContext *ctx)
{
    if (Bun__codeGenerationFromStrings() != NODE_VM_MODE_STRICT_NO_STRINGS)
        return false;
    JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, NODE_VM_STRINGS_DISALLOWED));
    return true;
}

static bool node_vm_forwards(JSContext *ctx, JSAtom name)
{
    return JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_PRIVATE;
}

static NodeVmGlobal *node_vm_global_of(JSRuntime *rt, JSValueConst object)
{
    return JS_GetOpaque(object, node_vm_runtime(rt)->global_class);
}

/// The object that `spyOn()` puts its spy on for the key `name` of `object`, a new reference. The global of a context reads
/// a key that the object of the context inherits from there, so that is where the spy has to go. A key that the object does
/// not have at all is one of the built-ins of the context, or new: the spy stays beside the object, among the built-ins.
JSValue lk_node_vm_spy_target(JSContext *ctx, JSValueConst object, JSAtom name)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (!global || !node_vm_forwards(ctx, name))
        return js_dup(object);
    int own = JS_GetOwnProperty(ctx, NULL, WriteBarrier_get(&global->sandbox), name);
    if (own)
        return own < 0 ? JS_EXCEPTION : js_dup(object);
    int inherited = JS_HasProperty(ctx, WriteBarrier_get(&global->sandbox), name);
    if (inherited < 0)
        return JS_EXCEPTION;
    return js_dup(inherited ? WriteBarrier_get(&global->sandbox) : WriteBarrier_get(&global->real));
}

/// Whether the engine reads a name of a program right now, and has to throw a ReferenceError if there is none. The hook
/// for a property is not told, but the instruction that runs says so.
static bool node_vm_is_reading_name(JSContext *ctx, JSValueConst global, JSAtom name, JSValueConst receiver)
{
    const JSWalk walk = js_walk_begin(ctx->rt);
    if (!js_walk_code(&walk) || !js_walk_is_placed(&walk) || lk_peek(global) != lk_peek(receiver) || lk_peek(js_code_realm(js_walk_code(&walk))->global_obj) != lk_peek(global))
        return false;
    return js_walk_is_at(&walk, JSStep_getVariable, name);
}

/// Whether what the object of the context inherits does not count as a property of its global: when `in`, `Reflect.has()` or
/// a store in strict mode ask. A name that a program reads and writes in one step has to be found.
static bool node_vm_asks_for_own(JSContext *ctx, JSAtom name)
{
    const JSWalk walk = js_walk_begin(ctx->rt);
    if (!js_walk_code(&walk) || !js_walk_is_placed(&walk))
        return true;
    return js_walk_is_at(&walk, JSStep_in, name) || js_walk_is_at(&walk, JSStep_putVariable, name);
}

static int node_vm_find(JSContext *ctx, JSValueConst start, JSAtom name, JSValueConst receiver, JSValue *value);

/// 1 with the value of an own property, 0 if there is none, -1 if a getter or a trap threw.
static int node_vm_find_own(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst receiver, JSValue *value)
{
    JSObject *raw = JS_VALUE_GET_OBJ(object);
    JSPlace place;
    bool is_there = js_find_own(ctx, raw, name, &place);
    if (is_there && (place.attributes & JS_PROP_TMASK) == JS_PROP_NORMAL) {
        *value = js_dup(js_place_get(raw, place));
        return 1;
    }
    if (!is_there && !js_is_exotic(raw))
        return 0;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, object, name);
    if (found <= 0)
        return found;
    if (descriptor.flags & JS_PROP_GETSET) {
        JS_FreeValue(ctx, descriptor.setter);
        *value = JS_IsUndefined(descriptor.getter) ? JS_UNDEFINED : JS_CallFree(ctx, descriptor.getter, receiver, 0, NULL);
    } else {
        *value = descriptor.value;
    }
    return JS_IsException(*value) ? -1 : 1;
}

/// What a context sees under a name before its prototypes: the object of the context with what that inherits, then its own
/// built-ins. The object itself shows as the global.
static int node_vm_global_find(JSContext *ctx, JSValueConst object, JSAtom name, JSValue *value)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (node_vm_forwards(ctx, name)) {
        int found = node_vm_find(ctx, WriteBarrier_get(&global->sandbox), name, WriteBarrier_get(&global->sandbox), value);
        if (found < 0)
            return found;
        if (found) {
            if (JS_IsObject(*value) && JS_VALUE_GET_OBJ(*value) == JS_VALUE_GET_OBJ(WriteBarrier_get(&global->sandbox))) {
                JS_FreeValue(ctx, *value);
                *value = js_dup(object);
            }
            return found;
        }
    }
    return node_vm_find_own(ctx, WriteBarrier_get(&global->real), name, object, value);
}

/// `trap` is the `get` of the handler. The caller gives it away.
static JSValue node_vm_call_get_trap(JSContext *ctx, JSValueConst proxy, JSValue trap, JSAtom name, JSValueConst receiver)
{
    JSProxyData *data = JS_GetOpaque(proxy, JS_CLASS_PROXY);
    JSValue key = JS_AtomToValue(ctx, name);
    if (JS_IsException(key)) {
        JS_FreeValue(ctx, trap);
        return key;
    }
    JSValue target = js_dup(WriteBarrier_get(&data->target));
    JSValueConst arguments[] = { target, key, receiver };
    JSValue result = JS_CallFree(ctx, trap, WriteBarrier_get(&data->handler), countof(arguments), arguments);
    JS_FreeValue(ctx, key);
    JSPropertyDescriptor descriptor;
    int found = JS_IsException(result) ? 0 : JS_GetOwnProperty(ctx, &descriptor, target, name);
    JS_FreeValue(ctx, target);
    bool is_broken = false;
    if (found > 0) {
        bool is_accessor = descriptor.flags & JS_PROP_GETSET;
        if (!(descriptor.flags & JS_PROP_CONFIGURABLE))
            is_broken = is_accessor ? JS_IsUndefined(descriptor.getter) && !JS_IsUndefined(result)
                                    : !(descriptor.flags & JS_PROP_WRITABLE) && !js_same_value(ctx, descriptor.value, result);
        js_free_desc(ctx, &descriptor);
    }
    if (found >= 0 && !is_broken)
        return result;
    JS_FreeValue(ctx, result);
    return is_broken ? JS_ThrowTypeError(ctx, "proxy: inconsistent get") : JS_EXCEPTION;
}

/// [[Get]] that says whether the property exists. A proxy always gives a value: with a `get` trap that is taken, without
/// one its target is asked, as V8 does.
static int node_vm_find(JSContext *ctx, JSValueConst start, JSAtom name, JSValueConst receiver, JSValue *value)
{
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    JSClassID global_class = node_vm_runtime(ctx->rt)->global_class;
    JSValue object = js_dup(start);
    int found = 0;
    while (true) {
        JSClassID class_id = JS_GetClassID(object);
        if (class_id == JS_CLASS_PROXY) {
            JSValue trap;
            JSProxyData *proxy = get_proxy_method(ctx, &trap, object, JS_ATOM_get);
            if (!proxy) {
                found = -1;
            } else if (JS_IsUndefined(trap)) {
                JSValue target = js_dup(WriteBarrier_get(&proxy->target));
                found = node_vm_find(ctx, target, name, receiver, value);
                JS_FreeValue(ctx, target);
            } else {
                *value = node_vm_call_get_trap(ctx, object, trap, name, receiver);
                found = JS_IsException(*value) ? -1 : 1;
            }
            break;
        }
        found = class_id == global_class ? node_vm_global_find(ctx, object, name, value) : node_vm_find_own(ctx, object, name, receiver, value);
        if (found)
            break;
        if (is_typed_array(class_id)) {
            found = JS_AtomIsNumericIndex(ctx, name);
            if (found) {
                found = found < 0 ? -1 : 0;
                break;
            }
        }
        JSObject *next = js_proto_of(JS_VALUE_GET_OBJ(object));
        if (!next)
            break;
        JSValue prototype = js_dup(JS_MKPTR(JS_TAG_OBJECT, next));
        JS_FreeValue(ctx, object);
        object = prototype;
    }
    JS_FreeValue(ctx, object);
    return found;
}

static JSValue node_vm_prototype_of(JSValueConst object)
{
    JSObject *prototype = js_proto_of(JS_VALUE_GET_OBJ(object));
    return prototype ? js_dup(JS_MKPTR(JS_TAG_OBJECT, prototype)) : JS_NULL;
}

static JSValue node_vm_global_get(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst receiver)
{
    bool is_name = node_vm_is_reading_name(ctx, object, name, receiver);
    JSValue value;
    int found = node_vm_global_find(ctx, object, name, &value);
    if (found)
        return found < 0 ? JS_EXCEPTION : value;
    JSValue prototype = node_vm_prototype_of(object);
    if (JS_IsObject(prototype)) {
        value = JS_GetPropertyInternal(ctx, prototype, name, receiver, false);
        found = is_name && JS_IsUndefined(value) ? JS_HasProperty(ctx, prototype, name) : 1;
        JS_FreeValue(ctx, prototype);
        if (found)
            return found < 0 ? JS_EXCEPTION : value;
    }
    return is_name ? JS_ThrowReferenceErrorNotDefined(ctx, name) : JS_UNDEFINED;
}

static int node_vm_global_get_own(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (node_vm_forwards(ctx, name)) {
        int found = JS_GetOwnProperty(ctx, descriptor, WriteBarrier_get(&global->sandbox), name);
        if (found)
            return found;
    }
    return JS_GetOwnProperty(ctx, descriptor, WriteBarrier_get(&global->real), name);
}

/// As [`node_vm_global_get_own`] without the value, which a global that nobody has read yet does not have: `Object.keys` of a
/// global object makes none of them, and asks for none that a cut has left out.
static int node_vm_global_own_flags(JSContext *ctx, int *flags, JSValueConst object, JSAtom name)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (node_vm_forwards(ctx, name)) {
        int found = JS_GetOwnPropertyFlagsInternal(ctx, flags, JS_VALUE_GET_OBJ(WriteBarrier_get(&global->sandbox)), name);
        if (found)
            return found;
    }
    return JS_GetOwnPropertyFlagsInternal(ctx, flags, JS_VALUE_GET_OBJ(WriteBarrier_get(&global->real)), name);
}

/// How a name is declared: 0 not at all, -1 with an exception. `is_accessor` is set for an enumerable accessor. The traps
/// of a proxy do not run for this, it counts as an object that has the name.
static int node_vm_is_declared(JSContext *ctx, JSValueConst start, JSAtom name, bool *is_accessor)
{
    *is_accessor = false;
    JSValue object = js_dup(start);
    int found = 0;
    while (JS_IsObject(object)) {
        if (JS_GetClassID(object) == JS_CLASS_PROXY) {
            found = 1;
            break;
        }
        int flags;
        found = JS_GetOwnPropertyFlagsInternal(ctx, &flags, JS_VALUE_GET_OBJ(object), name);
        if (found) {
            *is_accessor = found > 0 && (flags & JS_PROP_GETSET) && (flags & JS_PROP_ENUMERABLE);
            break;
        }
        JSValue prototype = node_vm_prototype_of(object);
        JS_FreeValue(ctx, object);
        object = prototype;
    }
    JS_FreeValue(ctx, object);
    return found;
}

static int node_vm_global_has(JSContext *ctx, JSValueConst object, JSAtom name)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    int found = 0;
    if (node_vm_forwards(ctx, name)) {
        if (node_vm_asks_for_own(ctx, name))
            found = JS_GetOwnProperty(ctx, NULL, WriteBarrier_get(&global->sandbox), name);
        else
            found = JS_HasProperty(ctx, WriteBarrier_get(&global->sandbox), name);
    }
    if (!found)
        found = JS_GetOwnProperty(ctx, NULL, WriteBarrier_get(&global->real), name);
    if (found)
        return found;
    JSValue prototype = node_vm_prototype_of(object);
    if (JS_IsObject(prototype))
        found = JS_HasProperty(ctx, prototype, name);
    JS_FreeValue(ctx, prototype);
    return found;
}

/// The store of an ordinary global: into the built-ins, or to a setter further up with the global as `this`.
static int node_vm_store_real(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (lk_peek(receiver) != lk_peek(object))
        return JS_SetPropertyInternal2(ctx, WriteBarrier_get(&global->real), name, js_dup(value), receiver, flags);
    int found = JS_GetOwnProperty(ctx, NULL, WriteBarrier_get(&global->real), name);
    if (found < 0)
        return found;
    if (!found) {
        JSValue holder = node_vm_prototype_of(object);
        while (JS_IsObject(holder)) {
            int own_flags = 0;
            bool is_exotic = js_is_exotic(JS_VALUE_GET_OBJ(holder));
            if (!is_exotic)
                found = JS_GetOwnPropertyFlagsInternal(ctx, &own_flags, JS_VALUE_GET_OBJ(holder), name);
            if (found < 0 || is_exotic || (found && ((own_flags & JS_PROP_GETSET) || !(own_flags & JS_PROP_WRITABLE)))) {
                int stored = found < 0 ? -1 : JS_SetPropertyInternal2(ctx, holder, name, js_dup(value), receiver, flags);
                JS_FreeValue(ctx, holder);
                return stored;
            }
            if (found)
                break;
            JSValue prototype = node_vm_prototype_of(holder);
            JS_FreeValue(ctx, holder);
            holder = prototype;
        }
        JS_FreeValue(ctx, holder);
        return JS_DefinePropertyValue(ctx, WriteBarrier_get(&global->real), name, js_dup(value), JS_PROP_C_W_E | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)));
    }
    return JS_SetPropertyInternal2(ctx, WriteBarrier_get(&global->real), name, js_dup(value), WriteBarrier_get(&global->real), flags);
}

static int node_vm_global_set(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (!node_vm_forwards(ctx, name))
        return node_vm_store_real(ctx, object, name, value, receiver, flags);
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    bool is_accessor;
    int declared = node_vm_is_declared(ctx, WriteBarrier_get(&global->sandbox), name, &is_accessor);
    if (declared < 0)
        return declared;
    if (!declared && JS_IsSymbol(value))
        return node_vm_store_real(ctx, object, name, value, receiver, flags);
    int stored = JS_SetPropertyInternal2(ctx, WriteBarrier_get(&global->sandbox), name, js_dup(value), WriteBarrier_get(&global->sandbox), flags);
    if (stored <= 0 || is_accessor)
        return stored;
    return node_vm_store_real(ctx, object, name, value, receiver, flags);
}

/// A declaration that the global keeps stays as it is there: the object of the context has the new property, which hides it.
static int node_vm_define_both(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags, int real_flags)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (!node_vm_forwards(ctx, name))
        return JS_DefineProperty(ctx, WriteBarrier_get(&global->real), name, value, getter, setter, real_flags);
    JSPropertyDescriptor descriptor;
    int is_built_in = JS_GetOwnProperty(ctx, &descriptor, WriteBarrier_get(&global->real), name);
    if (is_built_in < 0)
        return is_built_in;
    bool is_kept = false;
    if (is_built_in) {
        js_free_desc(ctx, &descriptor);
        is_kept = !(descriptor.flags & JS_PROP_CONFIGURABLE);
        if (is_kept && !(descriptor.flags & JS_PROP_WRITABLE))
            return JS_DefineProperty(ctx, WriteBarrier_get(&global->real), name, value, getter, setter, real_flags);
    }
    bool is_accessor;
    int declared = node_vm_is_declared(ctx, WriteBarrier_get(&global->sandbox), name, &is_accessor);
    if (declared < 0)
        return declared;
    int defined = JS_DefineProperty(ctx, WriteBarrier_get(&global->sandbox), name, value, getter, setter, flags);
    if (defined <= 0 || is_kept || (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) || (declared && !is_built_in))
        return defined;
    return JS_DefineProperty(ctx, WriteBarrier_get(&global->real), name, value, getter, setter, real_flags);
}

/// The engine defines the variables and functions that a script declares from the script itself, `Object.defineProperty` is a
/// native function. As in Node, the object of the context says that a declaration can be deleted, the global itself keeps it,
/// and an object that refuses it says nothing. A variable without a value reaches that object with its first store.
static int node_vm_global_define(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    const CallFrame *frame = js_top_frame(ctx->rt);
    if (!frame || !js_function_code(js_frame_function(frame)))
        return node_vm_define_both(ctx, object, name, value, getter, setter, flags, flags);
    int quiet = flags & ~JS_PROP_THROW;
    if (JS_IsUndefined(value) && !(flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)))
        return JS_DefineProperty(ctx, WriteBarrier_get(&node_vm_global_of(ctx->rt, object)->real), name, value, getter, setter, quiet) < 0 ? -1 : true;
    int defined = node_vm_define_both(ctx, object, name, value, getter, setter, quiet | JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE, quiet);
    return defined < 0 ? -1 : true;
}

static int node_vm_global_delete(JSContext *ctx, JSValueConst object, JSAtom name)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    if (node_vm_forwards(ctx, name)) {
        int deleted = JS_DeleteProperty(ctx, WriteBarrier_get(&global->sandbox), name, 0);
        if (deleted <= 0)
            return deleted;
    }
    return JS_DeleteProperty(ctx, WriteBarrier_get(&global->real), name, 0);
}

static int node_vm_global_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *length, JSValueConst object)
{
    NodeVmGlobal *global = node_vm_global_of(ctx->rt, object);
    JSPropertyEnum *real;
    uint32_t real_length;
    int which = JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK;
    if (JS_GetOwnPropertyNames(ctx, names, length, WriteBarrier_get(&global->sandbox), which) < 0)
        return -1;
    if (JS_GetOwnPropertyNames(ctx, &real, &real_length, WriteBarrier_get(&global->real), which) < 0)
        goto fail;
    JSPropertyEnum *all = js_realloc(ctx, *names, sizeof(**names) * max_int(*length + real_length, 1));
    if (!all) {
        js_free_prop_enum(ctx, real, real_length);
        goto fail;
    }
    *names = all;
    uint32_t of_sandbox = *length;
    JSObject *sandbox = JS_VALUE_GET_OBJ(WriteBarrier_get(&global->sandbox));
    for (uint32_t i = 0; i < real_length; i++) {
        bool is_known = false;
        if (js_is_exotic(sandbox)) {
            for (uint32_t same = 0; !is_known && same < of_sandbox; same++)
                is_known = all[same].atom == real[i].atom;
        } else {
            is_known = js_has_own(sandbox, real[i].atom);
        }
        if (is_known)
            JS_FreeAtom(ctx, real[i].atom);
        else
            all[(*length)++] = real[i];
    }
    js_free(ctx, real);
    return 0;
fail:
    js_free_prop_enum(ctx, *names, *length);
    return -1;
}

static const JSClassExoticMethods node_vm_global_methods = {
    .get_own_property = node_vm_global_get_own,
    .get_own_property_flags = node_vm_global_own_flags,
    .get_own_property_names = node_vm_global_names,
    .delete_property = node_vm_global_delete,
    .define_own_property = node_vm_global_define,
    .has_property = node_vm_global_has,
    .get_property = node_vm_global_get,
    .set_property = node_vm_global_set,
};

static LkValue node_vm_console_method(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

/// The `console` of a context talks to an inspector, as in V8. There is none, so its methods have nobody to tell.
static bool node_vm_define_console(JSContext *ctx)
{
    static const char *const methods[] = {
        "debug", "error", "log", "info", "warn", "clear", "dir", "dirxml", "table", "trace", "assert", "count", "countReset",
        "profile", "profileEnd", "time", "timeLog", "timeEnd", "timeStamp", "takeHeapSnapshot", "group", "groupCollapsed",
        "groupEnd", "record", "recordEnd", "screenshot",
    };
    JSValue prototype = JS_NewObject(ctx);
    JSValue console = JS_NewObjectProto(ctx, prototype);
    JS_FreeValue(ctx, prototype);
    bool defined = !JS_IsException(console)
        && JS_DefinePropertyValue(ctx, console, JS_ATOM_Symbol_toStringTag, JS_NewString(ctx, "console"), JS_PROP_CONFIGURABLE) >= 0;
    for (size_t i = 0; defined && i < countof(methods); i++)
        defined = JS_DefinePropertyValueStr(ctx, console, methods[i], lk_new_host_function(ctx, methods[i], 0, node_vm_console_method, false), JS_PROP_C_W_E) >= 0;
    if (!defined) {
        JS_FreeValue(ctx, console);
        return false;
    }
    return JS_DefinePropertyValueStr(ctx, ctx->global_obj, "console", console, JS_PROP_C_W_E & ~JS_PROP_ENUMERABLE) >= 0;
}

/// What the engine puts on `globalThis` and the language does not have.
static bool node_vm_remove_engine_globals(JSContext *ctx)
{
    static const char *const names[] = { "InternalError", "DOMException", "atob", "btoa", "performance", "queueMicrotask", "navigator" };
    bool removed = JS_DeleteProperty(ctx, ctx->global_obj, JS_ATOM_Symbol_toStringTag, 0) >= 0;
    for (size_t i = 0; removed && i < countof(names); i++) {
        JSAtom name = JS_NewAtom(ctx, names[i]);
        removed = name != JS_ATOM_NULL && JS_DeleteProperty(ctx, ctx->global_obj, name, 0) >= 0;
        JS_FreeAtom(ctx, name);
    }
    return removed;
}

/// Puts an object in front of the global of a new realm that looks into `sandbox` first.
static bool node_vm_put_sandbox_first(JSContext *ctx, JSValueConst sandbox)
{
    JSClassID class_id = node_vm_runtime(ctx->rt)->global_class;
    NodeVmGlobal *global = js_malloc(ctx, sizeof(*global));
    JSValue object = global ? JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_OBJECT], class_id) : JS_EXCEPTION;
    if (JS_IsException(object)) {
        js_free(ctx, global);
        return false;
    }
    JSValue real = ctx->global_obj;
    WriteBarrier_initialize(&global->sandbox, sandbox);
    WriteBarrier_initialize(&global->real, real);
    JS_SetOpaque(object, global);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_PTR(object));
    ctx->global_obj = object;
    JS_FreeValue(ctx, real);
    return JS_DefinePropertyValue(ctx, WriteBarrier_get(&global->real), JS_ATOM_globalThis, js_dup(object), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
}

static JSValue node_vm_new_code(JSContext *ctx, JSValueConst importer, JSValueConst text, JSValueConst filename, int line_offset, int padding);
static JSValue node_vm_eval(JSContext *ctx, JSValueConst this_value, const char *input, size_t length, const char *filename, int line, int flags, int scope);
static JSValue node_vm_eval_named(JSContext *ctx, JSValueConst this_value, const char *input, size_t length, const char *filename, int line, int flags, int scope);
static int node_vm_import_call(JSContext *ctx, JSValueConst function, JSValueConst referrer, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions, void *opaque);
static JSValue node_vm_import_meta(JSContext *ctx, JSValueConst function, bool is_before_body, void *opaque);
static int node_vm_ensure_can_compile(JSContext *ctx, const JSCompileInfo *info, void *opaque);

/// Stands in front of the module loader for `import()` and `eval`. Nothing of this costs a program that never uses `node:vm`.
/// A new realm of Bun puts the hooks of the loader back, so this looks each time.
static void node_vm_hook(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    NodeVmRuntime *state = node_vm_runtime(rt);
    if (rt->import_call != node_vm_import_call) {
        state->default_import = rt->import_call;
        state->default_import_opaque = rt->import_call_opaque;
        JS_SetImportCallFunc(rt, node_vm_import_call, state);
    }
    if (rt->import_meta != node_vm_import_meta) {
        state->default_meta = rt->import_meta;
        state->default_meta_opaque = rt->import_meta_opaque;
        JS_SetImportMetaFunc(rt, node_vm_import_meta, NULL);
    }
    if (rt->dynamic_code_hooks.ensure_can_compile != node_vm_ensure_can_compile) {
        state->default_hooks = rt->dynamic_code_hooks;
        state->default_hooks_opaque = rt->dynamic_code_hooks_opaque;
        JSDynamicCodeHooks hooks = rt->dynamic_code_hooks;
        hooks.ensure_can_compile = node_vm_ensure_can_compile;
        JS_SetDynamicCodeHooks(rt, &hooks, state->default_hooks_opaque);
    }
    if (ctx->eval_internal == __JS_EvalInternal || ctx->eval_internal == node_vm_eval_named)
        ctx->eval_internal = node_vm_eval;
}

static bool node_vm_define_shadow_realm(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue constructor = lk_shadow_realm_constructor(ctx);
    bool defined = constructor != LK_EMPTY
        && JS_DefinePropertyValueStr(ctx, ctx->global_obj, "ShadowRealm", lk_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
    lk_scope_close(runtime, mark);
    return defined;
}

/// A realm for a context. `sandbox` is undefined for `vm.constants.DONT_CONTEXTIFY`. The caller owns the reference. NULL
/// with an exception.
static JSContext *node_vm_context_create(JSContext *from, const NodeVmContextOptions *options, JSValueConst sandbox)
{
    JSRuntime *rt = from->rt;
    JSInterruptHandler *handler = rt->interrupt_handler;
    void *handler_opaque = rt->interrupt_opaque;
    JSContext *ctx = lk_context_create(rt, lk_context(from)->bun_vm);
    if (!ctx) {
        JS_ThrowOutOfMemory(from);
        return NULL;
    }
    lk_realm_derive(ctx, from);
    lk_error_install(ctx);
    JS_SetInterruptHandler(rt, handler, handler_opaque);
    NodeVmRealm *realm = node_vm_realm(ctx);
    realm->is_context = true;
    realm->allows_strings = options->allows_strings;
    realm->allows_wasm = options->allows_wasm;
    if (!options->allows_wasm)
        JS_SetWasmCodeGeneration(ctx, false);
    realm->has_own_queue = options->has_own_queue;
    WriteBarrier_set(rt, &realm->importer, lk_context_host(ctx), options->importer);
    bool is_made = json_install(ctx) && collation_install(ctx) && intl_format_install(ctx) && node_vm_remove_engine_globals(ctx) && node_vm_define_console(ctx)
        && node_vm_define_shadow_realm(ctx) && lk_vm_define_temporal(ctx) && lk_intl_define(ctx) && lk_wasm_define(ctx) && lk_coverage_define_counters(ctx);
    if (options->has_own_queue)
        js_hold_jobs(ctx);
    if (is_made && atomic_load_explicit(&node_vm_new_contexts_have_gc, memory_order_relaxed)) {
        JSC__JSGlobalObject__addGc(ctx);
        is_made = !JS_HasException(ctx);
    }
    if (is_made && JS_IsObject(sandbox))
        is_made = node_vm_put_sandbox_first(ctx, sandbox);
    if (!is_made) {
        JS_FreeContext(ctx);
        return NULL;
    }
    WriteBarrier_set(rt, &realm->context_object, lk_context_host(ctx), JS_IsObject(sandbox) ? sandbox : ctx->global_obj);
    node_vm_hook(ctx);
    return ctx;
}

/// `new ShadowRealm()` in a context makes another one, which may make code from strings if that one may and the options of
/// the process allow it. Its `import()` has no callback.
JSContext *lk_node_vm_create_shadow(JSContext *from)
{
    bool allows_strings = node_vm_realm(from)->allows_strings && !Bun__codeGenerationFromStrings();
    NodeVmContextOptions options = { .allows_strings = allows_strings, .allows_wasm = node_vm_realm(from)->allows_wasm, .importer = JS_UNDEFINED };
    return node_vm_context_create(from, &options, JS_UNDEFINED);
}

/// Makes `object` answer for the context from now on. Takes over the reference to the context.
static bool node_vm_remember_context(JSContext *ctx, JSValueConst object, JSContext *context)
{
    NodeVmRuntime *state = node_vm_runtime(ctx->rt);
    JSValue holder = JS_NewObjectProtoClass(ctx, JS_NULL, state->context_class);
    if (JS_IsException(holder)) {
        JS_FreeContext(context);
        return false;
    }
    JS_SetOpaque(holder, js_realm_edge_hold(JS_VALUE_GET_PTR(holder), context));
    JS_FreeContext(context);
    return node_vm_attach(ctx, object, node_vm_mark(ctx, &state->context_mark, "vmContext"), holder);
}

/// Gives each function of a compiled source its last constant.
static void node_vm_adopt(JSContext *ctx, JSCode *function, JSValueConst code)
{
    uint32_t cursor = 0;
    for (JSCode *inner; (inner = js_code_next_inner(function, &cursor));)
        node_vm_adopt(ctx, inner, code);
    js_code_set_host_value(ctx, function, js_dup(code));
}

static void node_vm_rename(JSContext *ctx, JSCode *function, JSAtom name)
{
    js_code_set_file(ctx, function, name);
    uint32_t cursor = 0;
    for (JSCode *inner; (inner = js_code_next_inner(function, &cursor));)
        node_vm_rename(ctx, inner, name);
}

/// Room for the last constant of each function, before the constants are copied into the bytecode.
static bool node_vm_reserve(JSParseState *parser, JSFunctionDef *function)
{
    struct list_head *el;
    list_for_each(el, &function->child_list)
        if (!node_vm_reserve(parser, list_entry(el, JSFunctionDef, link)))
            return false;
    parser->cur_func = function;
    return cpool_add(parser, JS_NULL) >= 0;
}

/// Whether a line of the source ends at `at`: the end of the text, CR, LF, U+2028 or U+2029.
static bool node_vm_line_ends(const char *text, size_t length, size_t at)
{
    if (at == length || text[at] == '\n' || text[at] == '\r')
        return true;
    return length - at >= 3 && !memcmp(text + at, "\xe2\x80", 2) && (text[at + 2] == '\xa8' || text[at + 2] == '\xa9');
}

/// The value that starts at `start`, if only blanks follow it in its line.
static LkStringView node_vm_directive_value(const char *text, size_t length, size_t start)
{
    size_t end = start;
    while (end < length && !strchr(" \t\r\n\"'`", text[end]) && !node_vm_line_ends(text, length, end))
        end++;
    size_t rest = end;
    while (rest < length && (text[rest] == ' ' || text[rest] == '\t'))
        rest++;
    if (end > start && node_vm_line_ends(text, length, rest))
        return (LkStringView){ text + start, end - start, false };
    return (LkStringView){ NULL, 0, false };
}

/// The value of the last comment `//# name=value` of a source, or an empty view.
static LkStringView node_vm_directive(const char *text, size_t length, const char *name)
{
    size_t name_length = strlen(name);
    for (size_t at = length; at-- > 0;) {
        if (text[at] != name[0] || length - at < name_length || memcmp(text + at, name, name_length) || at < 4)
            continue;
        const char *before = text + at - 4;
        if (memcmp(before, "//# ", 4) && memcmp(before, "//@ ", 4))
            continue;
        LkStringView value = node_vm_directive_value(text, length, at + name_length);
        if (value.length)
            return value;
    }
    return (LkStringView){ NULL, 0, false };
}

/// `__JS_EvalInternal` for a script or an `eval`, up to the bytecode, with room for the last constant of each function.
static JSValue node_vm_parse(JSContext *ctx, const char *input, size_t length, const char *filename, int line, int flags, int scope, NodeVmFailure *failure, LkStringView *url)
{
    JSParseState parser, *s = &parser;
    int type = flags & JS_EVAL_TYPE_MASK;
    js_parse_init(ctx, s, input, length, filename, line);
    skip_shebang(&s->buf_ptr, s->buf_end);
    s->columns_at_callee_end = true;
    JSCode *caller = type == JS_EVAL_TYPE_DIRECT ? js_function_code(js_frame_function(js_top_frame(ctx->rt))) : NULL;
    JSFunctionDef *function = js_new_program_def(s);
    if (!function)
        return JS_EXCEPTION;
    if (flags & JS_EVAL_FLAG_OF_SCRIPT)
        function->text->script = js_running_script(ctx);
    function->eval_type = type;
    function->has_this_binding = !caller;
    function->backtrace_barrier = (flags & JS_EVAL_FLAG_BACKTRACE_BARRIER) != 0;
    function->new_target_allowed = caller && js_code_is(caller, JSCodeFlag_mayUseNewTarget);
    function->super_call_allowed = caller && js_code_is(caller, JSCodeFlag_mayUseSuperCall);
    function->super_allowed = caller && js_code_is(caller, JSCodeFlag_mayUseSuperProperty);
    function->arguments_allowed = !caller || js_code_is(caller, JSCodeFlag_mayUseArguments);
    function->is_strict_mode = caller ? js_code_is(caller, JSCodeFlag_strict) : (flags & JS_EVAL_FLAG_STRICT) != 0;
    function->func_name = JS_DupAtom(ctx, JS_ATOM__eval_);
    s->allow_html_comments = true;
    if (caller && add_closure_variables(ctx, function, caller, scope))
        goto fail;
    push_scope(s);
    function->body_scope = function->scope_level;
    if (js_parse_program(s)) {
        if (failure && s->token.ptr) {
            failure->has_position = true;
            failure->offset = s->token.ptr - s->buf_start;
            failure->line = s->token.line_num - line + 1;
        }
        goto fail;
    }
    if (!node_vm_reserve(s, function))
        goto fail;
    *url = s->source_url ? node_vm_directive_value(input, length, s->source_url - (const uint8_t *)input) : (LkStringView){ NULL, 0, false };
    return js_create_function(ctx, function);
fail:
    free_token(s, &s->token);
    js_free_function_def(ctx, function);
    return JS_EXCEPTION;
}

/// Compiles a source whose functions refer to `code`. A comment `//# sourceURL=` gives them the name of their file, `import()` still starts from the real one.
static JSValue node_vm_compile(JSContext *ctx, const char *input, size_t length, const char *filename, int line, int flags, int scope, JSValueConst code, NodeVmFailure *failure)
{
    LkStringView url;
    JSValue program = node_vm_parse(ctx, input, length, filename, line, flags, scope, failure, &url);
    if (JS_IsException(program))
        return program;
    JSCode *function = JS_VALUE_GET_PTR(program);
    JSAtom name = url.length ? JS_NewAtomLen(ctx, url.characters, url.length) : JS_ATOM_NULL;
    if (name != JS_ATOM_NULL) {
        js_code_set_script(ctx, function, js_code_file(function));
        node_vm_rename(ctx, function, name);
    }
    JS_FreeAtom(ctx, name);
    node_vm_adopt(ctx, function, code);
    return program;
}

/// The function that runs `eval` or `new Function`. NULL in a job, which nobody called. One that only returns the value of a call has left, as for js_running_script().
static JSCode *node_vm_calling_function(JSRuntime *rt)
{
    bool has_called = false;
    for (JSWalk walk = js_walk_begin(rt); !js_walk_is_over(&walk); js_walk_next(&walk), has_called = true) {
        JSCode *code = js_walk_code(&walk);
        bool has_left = code && has_called && rt->role_of_frame && rt->role_of_frame(&walk) == JS_FRAME_HAS_LEFT;
        if (code && !has_left)
            return code;
    }
    return NULL;
}

/// What `eval` and `new Function` compile can `import()` like the code that calls them. If that is neither of `node:vm` nor of
/// this context, it cannot, and `null` in place of a callback says so.
static JSValue node_vm_code_for_eval(JSContext *ctx)
{
    JSCode *caller = node_vm_calling_function(ctx->rt);
    LkInstance *code = node_vm_code_of(ctx->rt, caller);
    if (code)
        return lk_instance_wrapper(code);
    bool is_from_outside = caller && js_code_realm(caller) != ctx && node_vm_realm(ctx)->is_context;
    return is_from_outside ? node_vm_new_code(ctx, JS_NULL, JS_UNDEFINED, JS_UNDEFINED, 0, 0) : JS_UNDEFINED;
}

/// Runs what `__JS_EvalFunctionInternal` needs of a compiled `eval` to see the variables of the function around it.
static JSValue node_vm_run_eval(JSContext *ctx, JSValue program, JSValueConst this_value, int flags)
{
    CallFrame *frame = (flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_DIRECT ? js_top_frame(ctx->rt) : NULL;
    return JS_EvalFunctionInternal(ctx, program, this_value, frame);
}

/// The parser of a program that has not used `node:vm`: an `eval` or a `new Function` with a comment `//# sourceURL=` is
/// shown in a stack under that name.
static JSValue node_vm_eval_named(JSContext *ctx, JSValueConst this_value, const char *input, size_t length, const char *filename, int line, int flags, int scope)
{
    int type = flags & JS_EVAL_TYPE_MASK;
    bool is_eval = type == JS_EVAL_TYPE_DIRECT || type == JS_EVAL_TYPE_INDIRECT;
    LkStringView url = is_eval && !(flags & (JS_EVAL_FLAG_ASYNC | JS_EVAL_FLAG_COMPILE_ONLY)) ? node_vm_directive(input, length, "sourceURL=") : (LkStringView){ NULL, 0, false };
    if (!url.length)
        return __JS_EvalInternal(ctx, this_value, input, length, filename, line, flags, scope);
    JSValue program = node_vm_parse(ctx, input, length, filename, line, flags, scope, NULL, &url);
    if (JS_IsException(program))
        return program;
    if (!url.length)
        return node_vm_run_eval(ctx, program, this_value, flags);
    JSValue text = JS_NewStringLen(ctx, url.characters, url.length);
    JSValue shown = JS_IsException(text) ? text : JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(text), JS_ATOM_TYPE_SYMBOL);
    if (JS_IsException(shown)) {
        JS_FreeValue(ctx, program);
        return shown;
    }
    node_vm_adopt(ctx, JS_VALUE_GET_PTR(program), shown);
    JS_FreeValue(ctx, shown);
    return node_vm_run_eval(ctx, program, this_value, flags);
}

/// Stands in front of the parser of a new global object. A program that was cut without the parser has nothing in the
/// place of this function (`src/lokma/cut/conditions.txt`, and `silentFunctions` in `scripts/build/lokma/cut-rules.ts`).
__attribute__((noinline)) void lk_node_vm_name_sources(JSContext *ctx)
{
    if (ctx->eval_internal == __JS_EvalInternal)
        ctx->eval_internal = node_vm_eval_named;
}

static JSValue node_vm_eval(JSContext *ctx, JSValueConst this_value, const char *input, size_t length, const char *filename, int line, int flags, int scope)
{
    int type = flags & JS_EVAL_TYPE_MASK;
    bool is_eval = type == JS_EVAL_TYPE_DIRECT || type == JS_EVAL_TYPE_INDIRECT;
    JSValue holder = is_eval && !(flags & (JS_EVAL_FLAG_ASYNC | JS_EVAL_FLAG_COMPILE_ONLY)) ? node_vm_code_for_eval(ctx) : JS_UNDEFINED;
    if (JS_IsException(holder))
        return holder;
    if (JS_IsUndefined(holder))
        return node_vm_eval_named(ctx, this_value, input, length, filename, line, flags, scope);
    JSValue program = node_vm_compile(ctx, input, length, filename, line, flags, scope, holder, NULL);
    JS_FreeValue(ctx, holder);
    if (JS_IsException(program))
        return program;
    return node_vm_run_eval(ctx, program, this_value, flags);
}

static int node_vm_ensure_can_compile(JSContext *ctx, const JSCompileInfo *info, void *opaque)
{
    NodeVmRealm *realm = node_vm_realm(ctx);
    if (realm->is_context) {
        if (realm->allows_strings && Bun__codeGenerationFromStrings() != NODE_VM_MODE_STRICT_NO_STRINGS)
            return 0;
        JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, NODE_VM_STRINGS_DISALLOWED));
        return -1;
    }
    NodeVmRuntime *state = node_vm_runtime(ctx->rt);
    return state->default_hooks.ensure_can_compile ? state->default_hooks.ensure_can_compile(ctx, info, state->default_hooks_opaque) : 0;
}

enum {
    NODE_VM_REJECT_OTHERS,
    NODE_VM_USE_OTHERS,
    NODE_VM_PREFER_NAMESPACE,
    NODE_VM_WANTS_SOURCE,
};

static const char *const node_vm_phase_names[] = { "evaluation", "defer", "source" };

/// Whether an object is a `vm.Module`: its constructor in vm.ts gives it its native module as a property of its own.
static bool node_vm_is_module(JSContext *ctx, JSValueConst value)
{
    LkClass const *module_class = node_vm_runtime(ctx->rt)->module_class;
    while (JS_GetClassID(value) == JS_CLASS_PROXY)
        value = WriteBarrier_get(&((JSProxyData *)JS_GetOpaque(value, JS_CLASS_PROXY))->target);
    if (!JS_IsObject(value))
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(value);
    const JSOwnWalk walk = js_own_walk(object);
    for (int i = 0; i < js_own_walk_end(&walk); i++) {
        if (js_own_walk_name(&walk, i) == JS_ATOM_NULL || (js_own_walk_attributes(&walk, i) & JS_PROP_TMASK) || !JS_IsObject(js_own_walk_value(&walk, i)))
            continue;
        LkInstance *module = lk_instance_of(js_own_walk_value(&walk, i), module_class);
        if (module && lk_peek(WriteBarrier_get(lk_slot(module, NODE_VM_MODULE_WRAPPER))) == lk_peek(value))
            return true;
    }
    return false;
}

/// Throws an error of `import()`, which has a `stack` also where no JavaScript is running.
static JSValue node_vm_throw_import_error(JSContext *ctx, JSValue error)
{
    if (JS_IsException(error))
        return error;
    lk_error_ensure_stack(ctx, error);
    return JS_Throw(ctx, error);
}

/// No `vm.Module` has a module source object.
static JSValue node_vm_throw_no_source(JSContext *ctx, JSValue identifier)
{
    const char *text = JS_IsException(identifier) ? NULL : JS_ToCString(ctx, identifier);
    JS_FreeValue(ctx, identifier);
    if (!text)
        return JS_EXCEPTION;
    JS_ThrowSyntaxError(ctx, "Source phase import object is not defined for module '%s'", text);
    JS_FreeCString(ctx, text);
    JSValue error = JS_GetException(ctx);
    JSValue code = JS_NewString(ctx, "ERR_SOURCE_PHASE_NOT_DEFINED");
    if (JS_IsException(code) || JS_DefinePropertyValueStr(ctx, error, "code", code, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return node_vm_throw_import_error(ctx, error);
}

static JSValue node_vm_import_module(JSContext *ctx, JSValueConst module, bool wants_source)
{
    JSValue status = JS_GetPropertyStr(ctx, module, "status");
    if (JS_IsException(status))
        return status;
    const char *text = JS_IsString(status) ? JS_ToCString(ctx, status) : NULL;
    JS_FreeValue(ctx, status);
    bool is_errored = text && !strcmp(text, "errored");
    bool is_unlinked = text && (!strcmp(text, "unlinked") || !strcmp(text, "linking"));
    JS_FreeCString(ctx, text);
    if (wants_source && !is_errored)
        return node_vm_throw_no_source(ctx, JS_GetPropertyStr(ctx, module, "identifier"));
    if (is_unlinked)
        return node_vm_throw_import_error(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_STATUS", "Module status must not be unlinked or linking"));
    JSValue result = JS_GetPropertyStr(ctx, module, is_errored ? "error" : "namespace");
    return is_errored && !JS_IsException(result) ? JS_Throw(ctx, result) : result;
}

/// Which namespace the settled result of `importModuleDynamically` stands for.
static JSValue node_vm_finish_import(JSContext *ctx, JSValueConst result, int others)
{
    bool wants_source = others == NODE_VM_WANTS_SOURCE;
    if (!wants_source && JS_IsObject(result) && (js_is_module_ns(JS_VALUE_GET_OBJ(result)) || lk_module_live_is(result)))
        return js_dup(result);
    if (node_vm_is_module(ctx, result))
        return node_vm_import_module(ctx, result, wants_source);
    if (JS_IsObject(result) && others == NODE_VM_PREFER_NAMESPACE) {
        JSValue namespace = JS_GetPropertyStr(ctx, result, "namespace");
        if (!JS_IsUndefined(namespace) && !JS_IsNull(namespace))
            return namespace;
    }
    if (others != NODE_VM_REJECT_OTHERS && !wants_source && !JS_IsUndefined(result) && !JS_IsNull(result))
        return js_dup(result);
    return node_vm_throw_import_error(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_NOT_MODULE", "Provided module is not an instance of Module"));
}

static JSValue node_vm_import_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int others, JSValueConst *data)
{
    return node_vm_finish_import(ctx, argc ? argv[0] : JS_UNDEFINED, others);
}

enum {
    NODE_VM_IMPORT_DID_RUN,
    NODE_VM_IMPORT_REALM,
    NODE_VM_IMPORT_RESOLVE,
    NODE_VM_IMPORT_REJECT,
    NODE_VM_IMPORT_DATA,
    NODE_VM_IMPORT_FAILED = 1 << 8,
};

/// The job that settles the promise of `import()` for a context with its own queue. It is in two queues, and the first run counts.
/// What the context hangs on the promise goes to its own queue, whichever queue this job is in.
static JSValue node_vm_import_settled_once(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    if (JS_VALUE_GET_BOOL(data[NODE_VM_IMPORT_DID_RUN]))
        return JS_UNDEFINED;
    ((JSValue *)data)[NODE_VM_IMPORT_DID_RUN] = JS_TRUE;
    JSContext *importing = JS_GetFunctionRealm(ctx, data[NODE_VM_IMPORT_REALM]);
    bool is_rejected = magic & NODE_VM_IMPORT_FAILED;
    JSValueConst given = argc ? argv[0] : JS_UNDEFINED;
    JSValue value = is_rejected ? js_dup(given) : node_vm_finish_import(importing, given, magic);
    if (JS_IsException(value)) {
        if (JSC__JSGlobalObject__hasPendingTerminationException(ctx))
            return value;
        value = JS_GetException(ctx);
        is_rejected = true;
    }
    JSValue settled = JS_Call(importing, data[is_rejected ? NODE_VM_IMPORT_REJECT : NODE_VM_IMPORT_RESOLVE], JS_UNDEFINED, 1, vc(&value));
    JS_FreeValue(ctx, value);
    return settled;
}

/// Calls its first argument, which is bound, with the others.
static JSValue node_vm_call_bound(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, argc - 1, argv + 1);
}

/// Has the job in the queue of `queue`, whoever settles the promise. A pending promise only looks at the realm of the handler for
/// that, and a function with data has none: hence a function of `queue` around it.
static bool node_vm_wait_in_queue_of(JSContext *queue, JSValueConst promise, JSValueConst finish, JSValueConst fail)
{
    JSValue call = JS_NewCFunction(queue, node_vm_call_bound, "", 1);
    if (JS_IsException(call))
        return false;
    JSValueConst finishing[] = { JS_UNDEFINED, finish }, failing[] = { JS_UNDEFINED, fail };
    JSValueConst nowhere[] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValue handlers[] = { js_function_bind(queue, call, countof(finishing), finishing), JS_UNDEFINED };
    if (!JS_IsException(handlers[0]))
        handlers[1] = js_function_bind(queue, call, countof(failing), failing);
    bool waits = !JS_IsException(handlers[0]) && !JS_IsException(handlers[1])
        && perform_promise_then(queue, promise, vc(handlers), nowhere) >= 0;
    JS_FreeValue(queue, handlers[0]);
    JS_FreeValue(queue, handlers[1]);
    JS_FreeValue(queue, call);
    return waits;
}

/// A context with its own queue runs the job there during an evaluation, and the main queue does outside of one. For a module it
/// is always the main queue: that of the context would run it before those that import the module.
static bool node_vm_wait_in_queues(JSContext *ctx, JSValueConst promise, int others, bool is_of_module, JSValueConst *resolving_functions)
{
    JSValueConst data[NODE_VM_IMPORT_DATA] = { JS_FALSE, ctx->promise_ctor, resolving_functions[0], resolving_functions[1] };
    JSValue finish = JS_NewCFunctionData(ctx, node_vm_import_settled_once, 1, others, countof(data), data);
    JSValue fail = JS_NewCFunctionData(ctx, node_vm_import_settled_once, 1, NODE_VM_IMPORT_FAILED, countof(data), data);
    bool waits = !JS_IsException(finish) && !JS_IsException(fail)
        && (is_of_module || node_vm_wait_in_queue_of(ctx, promise, finish, fail))
        && node_vm_wait_in_queue_of(lk_realm_default(ctx), promise, finish, fail);
    JS_FreeValue(ctx, finish);
    JS_FreeValue(ctx, fail);
    return waits;
}

/// Whether nobody could tell `await` from a call of the `then` of this promise: it inherits that of its context, or that of
/// the main one, also if it was replaced there. A `then` that nobody has read yet is not made. Runs no JavaScript.
static bool node_vm_is_ordinary_promise(JSContext *ctx, JSValueConst value)
{
    if (!JS_IsPromise(value))
        return false;
    JSObject *main_prototype = JS_VALUE_GET_OBJ(lk_realm_default(ctx)->class_proto[JS_CLASS_PROMISE]);
    for (JSObject *object = JS_VALUE_GET_OBJ(value); object && js_class_of(object) != JS_CLASS_PROXY; object = js_proto_of(object)) {
        JSPlace place;
        if (!js_find_own(ctx, object, JS_ATOM_then, &place))
            continue;
        if (object == JS_VALUE_GET_OBJ(value))
            return false;
        if (object == main_prototype)
            return true;
        return js_place_is_unmade(place) || (!(place.attributes & JS_PROP_TMASK) && JS_IsCFunction(ctx, js_place_get(object, place), js_promise_then, 0));
    }
    return false;
}

/// Settles the promise of `import()` with what the callback gave: one job finds the namespace, a second one hands it on, as in Bun.
/// The `then` of an ordinary promise is not asked.
static JSValue node_vm_wait_for_import(JSContext *ctx, JSValue result, int others, bool is_of_module, JSValueConst *resolving_functions)
{
    if (JS_IsException(result))
        return result;
    JSValue functions[2];
    if (!node_vm_is_ordinary_promise(ctx, result)) {
        JSValue promise = JS_NewPromiseCapability(ctx, functions);
        if (!JS_IsException(promise)) {
            JS_FreeValue(ctx, JS_Call(ctx, functions[0], JS_UNDEFINED, 1, vc(&result)));
            JS_FreeValue(ctx, functions[0]);
            JS_FreeValue(ctx, functions[1]);
        }
        JS_FreeValue(ctx, result);
        if (JS_IsException(promise))
            return promise;
        result = promise;
    }
    if (node_vm_realm(ctx)->has_own_queue) {
        bool is_waiting = node_vm_wait_in_queues(ctx, result, others, is_of_module, resolving_functions);
        JS_FreeValue(ctx, result);
        return is_waiting ? JS_UNDEFINED : JS_EXCEPTION;
    }
    JSValue imported = JS_NewPromiseCapability(ctx, functions);
    if (JS_IsException(imported)) {
        JS_FreeValue(ctx, result);
        return imported;
    }
    JSValue finish = JS_NewCFunctionData(ctx, node_vm_import_settled, 1, others, 0, NULL);
    JSValueConst handlers[] = { finish, JS_UNDEFINED };
    JSValueConst nowhere[] = { JS_UNDEFINED, JS_UNDEFINED };
    bool waits = !JS_IsException(finish)
        && perform_promise_then(ctx, result, handlers, vc(functions)) >= 0
        && perform_promise_then(ctx, imported, resolving_functions, nowhere) >= 0;
    JS_FreeValue(ctx, finish);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    JS_FreeValue(ctx, imported);
    JS_FreeValue(ctx, result);
    return waits ? JS_UNDEFINED : JS_EXCEPTION;
}

static bool node_vm_is_default_loader(JSContext *ctx, JSValueConst value)
{
    return JS_IsSymbol(value) && lk_peek(value) == lk_peek(WriteBarrier_get(&node_vm_realm(lk_realm_default(ctx))->use_default_loader));
}

/// For what the `eval` of a context gets from outside. The callback of the context is not asked for it, as in Bun.
static JSValue node_vm_throw_not_imported(JSContext *ctx, JSValueConst specifier)
{
    JSValue message = JS_ConcatString3(ctx, "Could not import the module '", js_dup(specifier), "'.");
    if (JS_IsException(message))
        return message;
    JSValue error = JS_CallConstructor(ctx, ctx->error_ctor, 1, vc(&message));
    JS_FreeValue(ctx, message);
    return node_vm_throw_import_error(ctx, error);
}

/// Asks the callback of the code that runs `import()` during the call, as Bun does.
static int node_vm_import_call(JSContext *ctx, JSValueConst function, JSValueConst referrer, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions, void *opaque)
{
    NodeVmRuntime *state = opaque;
    LkRuntime *runtime = lk_runtime(ctx);
    LkInstance *code = node_vm_code_of(ctx->rt, js_function_code(function));
    NodeVmRealm *realm = node_vm_realm(ctx);
    bool is_from_outside = code && JS_IsNull(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_CALLBACK)));
    JSValueConst callback = code ? WriteBarrier_get(lk_slot(code, NODE_VM_CODE_CALLBACK)) : WriteBarrier_get(&realm->importer);
    bool is_default = code ? node_vm_is_default_loader(ctx, callback) : !realm->is_context;
    if (is_default && state->default_import)
        return state->default_import(lk_realm_default(ctx), function, referrer, specifier, attributes, phase, resolving_functions, state->default_import_opaque);
    size_t mark = lk_scope_open(runtime);
    JSValue outcome;
    if (!JS_IsFunction(ctx, callback)) {
        outcome = is_from_outside
            ? node_vm_throw_not_imported(ctx, specifier)
            : node_vm_throw_import_error(ctx, lk_error_with_code(ctx, "ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING", NODE_VM_NO_IMPORT_CALLBACK));
    } else {
        JSValue arguments[] = {
            js_dup(specifier),
            js_dup(code ? WriteBarrier_get(lk_slot(code, NODE_VM_CODE_OWNER)) : WriteBarrier_get(&realm->context_object)),
            JS_IsObject(attributes) ? js_dup(attributes) : JS_NewObjectProto(ctx, JS_NULL),
            JS_NewString(ctx, node_vm_phase_names[phase]),
        };
        JSValue result = JS_Call(ctx, callback, JS_UNDEFINED, countof(arguments), vc(arguments));
        for (size_t i = 0; i < countof(arguments); i++)
            JS_FreeValue(ctx, arguments[i]);
        int others = JS_IsPromise(result) ? NODE_VM_USE_OTHERS : NODE_VM_PREFER_NAMESPACE;
        bool is_of_module = code && node_vm_is_module(ctx, WriteBarrier_get(lk_slot(code, NODE_VM_CODE_OWNER)));
        if (is_of_module)
            others = NODE_VM_REJECT_OTHERS;
        if (phase == JS_IMPORT_PHASE_SOURCE)
            others = NODE_VM_WANTS_SOURCE;
        outcome = node_vm_wait_for_import(ctx, result, others, is_of_module, resolving_functions);
    }
    lk_scope_close(runtime, mark);
    return JS_IsException(outcome) ? -1 : 0;
}

/// One SIGINT stops the innermost run that listens, on whatever thread it is.
static bool node_vm_interrupt_innermost(void)
{
    for (;;) {
        NodeVmListener *innermost = NULL;
        uint64_t newest = 0;
        for (size_t i = 0; i < countof(node_vm_listeners); i++) {
            uint64_t state = atomic_load_explicit(&node_vm_listeners[i].state, memory_order_acquire);
            if (state >> 1 > newest >> 1) {
                newest = state;
                innermost = &node_vm_listeners[i];
            }
        }
        if (!innermost)
            return false;
        if (newest & 1 || atomic_compare_exchange_strong_explicit(&innermost->state, &newest, newest | 1, memory_order_acq_rel, memory_order_acquire))
            return true;
    }
}

#if defined(_WIN32)
static BOOL WINAPI node_vm_on_console_event(DWORD event)
{
    return event == CTRL_C_EVENT && node_vm_interrupt_innermost();
}

static void node_vm_catch_sigint(void)
{
    SetConsoleCtrlHandler(node_vm_on_console_event, TRUE);
}

static void node_vm_give_sigint_back(void)
{
    SetConsoleCtrlHandler(node_vm_on_console_event, FALSE);
}
#else
static struct sigaction node_vm_previous_action;

static void node_vm_on_sigint(int number)
{
    if (!node_vm_interrupt_innermost())
        Bun__onPosixSignal(number);
}

static void node_vm_catch_sigint(void)
{
    Bun__ensureSignalHandler();
    struct sigaction action = { .sa_handler = node_vm_on_sigint };
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIGINT);
    sigaction(SIGINT, &action, &node_vm_previous_action);
}

/// A handler that the script put in place of ours stays.
static void node_vm_give_sigint_back(void)
{
    struct sigaction current;
    if (!sigaction(SIGINT, NULL, &current) && current.sa_handler == node_vm_on_sigint)
        sigaction(SIGINT, &node_vm_previous_action, NULL);
}
#endif

/// NULL if there are more nested runs than places. Such a run does not stop at a SIGINT, the ones around it do.
static NodeVmListener *node_vm_listen(void)
{
    NodeVmListener *listener = NULL;
    pthread_mutex_lock(&node_vm_listeners_lock);
    for (size_t i = 0; !listener && i < countof(node_vm_listeners); i++)
        if (!atomic_load_explicit(&node_vm_listeners[i].state, memory_order_relaxed))
            listener = &node_vm_listeners[i];
    if (listener) {
        uint64_t order = atomic_fetch_add_explicit(&node_vm_last_listener, 1, memory_order_relaxed) + 1;
        atomic_store_explicit(&listener->state, order << 1, memory_order_release);
        if (!node_vm_listener_count++)
            node_vm_catch_sigint();
    }
    pthread_mutex_unlock(&node_vm_listeners_lock);
    return listener;
}

static bool node_vm_stop_listening(NodeVmListener *listener)
{
    pthread_mutex_lock(&node_vm_listeners_lock);
    if (!--node_vm_listener_count)
        node_vm_give_sigint_back();
    bool is_interrupted = atomic_exchange_explicit(&listener->state, 0, memory_order_acq_rel) & 1;
    pthread_mutex_unlock(&node_vm_listeners_lock);
    return is_interrupted;
}

static void node_vm_run_look(NodeVmRun *run)
{
    if (run->deadline && js__hrtime_ns() >= run->deadline)
        run->is_late = true;
    if (run->listener && atomic_load_explicit(&run->listener->state, memory_order_acquire) & 1)
        run->is_interrupted = true;
}

static int node_vm_on_interrupt(JSContext *ctx, void *opaque)
{
    NodeVmRuntime *state = opaque;
    for (NodeVmRun *run = state->innermost; run; run = run->enclosing) {
        node_vm_run_look(run);
        if (run->is_late || run->is_interrupted) {
            JSC__JSGlobalObject__throwTerminationException(ctx);
            return 1;
        }
    }
    return state->enclosing_handler ? state->enclosing_handler(ctx, state->enclosing_handler_opaque) : 0;
}

/// Every run is on the list, so that one without a limit still ends when the time of one around it is over.
static void node_vm_run_begin(JSRuntime *rt, NodeVmRun *run, const NodeVmOptions *options)
{
    NodeVmRuntime *state = node_vm_runtime(rt);
    *run = (NodeVmRun){ .enclosing = state->innermost, .timeout = options->timeout };
    if (options->breaks_on_sigint)
        run->listener = node_vm_listen();
    if (options->has_timeout) {
        uint64_t now = js__hrtime_ns();
        uint64_t most = (UINT64_MAX - now) / 1000000;
        run->deadline = now + ((uint64_t)options->timeout < most ? options->timeout : most) * 1000000;
    }
    run->enclosing_wake_at = rt->atomics_wake_at;
    if (run->deadline && (!rt->atomics_wake_at || run->deadline < rt->atomics_wake_at))
        rt->atomics_wake_at = run->deadline;
    if (!state->innermost) {
        state->enclosing_handler = rt->interrupt_handler;
        state->enclosing_handler_opaque = rt->interrupt_opaque;
        JS_SetInterruptHandler(rt, node_vm_on_interrupt, state);
    }
    state->innermost = run;
}

/// True if the run was cut short. Then its error is pending in place of whatever the script left.
static bool node_vm_run_finish(JSContext *ctx, NodeVmRun *run)
{
    JSRuntime *rt = ctx->rt;
    NodeVmRuntime *state = node_vm_runtime(rt);
    node_vm_run_look(run);
    if (run->listener && node_vm_stop_listening(run->listener))
        run->is_interrupted = true;
    state->innermost = run->enclosing;
    rt->atomics_wake_at = run->enclosing_wake_at;
    if (!state->innermost)
        JS_SetInterruptHandler(rt, state->enclosing_handler, state->enclosing_handler_opaque);
    if ((!run->is_late && !run->is_interrupted) || JSC__VM__executionForbidden(rt) || lk_must_end(rt))
        return false;
    JSGlobalObject__clearTerminationException(ctx);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    if (run->is_late) {
        char message[80];
        snprintf(message, sizeof(message), "Script execution timed out after %lldms", (long long)run->timeout);
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_SCRIPT_EXECUTION_TIMEOUT", message));
    } else {
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_SCRIPT_EXECUTION_INTERRUPTED", "Script execution was interrupted by `SIGINT`"));
    }
    return true;
}

/// `microtaskMode: "afterEvaluate"`: runs the jobs of the context, and those that they add, before the run ends.
static void node_vm_run_own_jobs(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    while (!JS_HasException(ctx) && js_release_held_job(ctx)) {
        JSContext *ran;
        if (JS_ExecutePendingJob(rt, &ran) >= 0 || JSC__JSGlobalObject__hasPendingTerminationException(ctx))
            continue;
        LkValue error = JSGlobalObject__tryTakeException(ctx);
        Bun__reportUnhandledError(lk_realm_default(ctx), error);
    }
}

static bool node_vm_is_line_end(uint32_t unit)
{
    return unit == '\n' || unit == '\r' || unit == 0x2028 || unit == 0x2029;
}

static uint32_t node_vm_unit(const LkStringView *view, size_t i)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
}

/// The line `number` of a text, counted from 1. False if there is none, or it is too long to show.
static bool node_vm_line(const LkStringView *text, int64_t number, size_t *start, size_t *end)
{
    size_t at = 0;
    if (number < 1)
        return false;
    for (int64_t line = 1;; line++) {
        size_t stop = at;
        while (stop < text->length && !node_vm_is_line_end(node_vm_unit(text, stop)))
            stop++;
        if (line == number) {
            *start = at;
            *end = stop;
            return stop - at <= NODE_VM_LONGEST_ARROW_LINE;
        }
        if (stop == text->length)
            return false;
        at = stop + 1;
        if (node_vm_unit(text, stop) == '\r' && at < text->length && node_vm_unit(text, at) == '\n')
            at++;
    }
}

/// Puts the file, the line and an arrow in front of the stack of an error, as Node does. `number` is the line in `text`,
/// `column` counts from 1.
static void node_vm_decorate(JSContext *ctx, JSValueConst error, JSValueConst url, int reported_line, JSValueConst text, int64_t number, int64_t column)
{
    JSRuntime *rt = ctx->rt;
    JSAtom decorated = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(rt, LK_PRIVATE_vmErrorDecorated)));
    if (decorated == JS_ATOM_NULL || !JS_IsUndefined(node_vm_attached(error, decorated))) {
        JS_FreeAtom(ctx, decorated);
        return;
    }
    JSValue stack = JS_GetProperty(ctx, error, JS_ATOM_stack);
    if (JS_IsException(stack)) {
        if (!JSGlobalObject__clearExceptionExceptTermination(ctx)) {
            JS_FreeAtom(ctx, decorated);
            return;
        }
        stack = JS_GetProperty(ctx, error, JS_ATOM_stack);
    }
    if (JS_IsString(stack)) {
        StringBuffer header;
        string_buffer_init(ctx, &header, 0);
        string_buffer_concat_value(&header, url);
        char position[16];
        snprintf(position, sizeof(position), ":%d\n", reported_line);
        string_buffer_puts8(&header, position);
        LkStringView view;
        size_t start, end;
        if (JS_IsString(text) && lk_view(ctx, text, &view) && node_vm_line(&view, number, &start, &end) && column >= 1 && column <= (int64_t)(end - start) + 1) {
            for (size_t i = start; i < end; i++)
                string_buffer_putc16(&header, node_vm_unit(&view, i));
            string_buffer_putc8(&header, '\n');
            for (size_t i = start; i < start + column - 1; i++)
                string_buffer_putc8(&header, node_vm_unit(&view, i) == '\t' ? '\t' : ' ');
            string_buffer_puts8(&header, "^\n\n");
        }
        string_buffer_concat_value(&header, stack);
        JSValue whole = string_buffer_end(&header);
        if (JS_IsException(whole) || JS_DefinePropertyValue(ctx, error, JS_ATOM_stack, whole, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0)
            JSGlobalObject__clearExceptionExceptTermination(ctx);
        else
            node_vm_attach(ctx, error, decorated, JS_TRUE);
    }
    JS_FreeValue(ctx, stack);
    JS_FreeAtom(ctx, decorated);
}

/// What `eval` and `new Function` compile belongs to the code that calls them, but its lines are not in the text of that.
static bool node_vm_is_eval(JSContext *ctx, const JSCode *function)
{
    char buffer[ATOM_GET_STR_BUF_SIZE];
    return function && !strcmp(JS_AtomGetStr(ctx, buffer, sizeof(buffer), js_code_file(function)), "<input>");
}

/// Whether `function` is of a script of `node:vm` or of an `eval`, not of a file.
bool lk_is_compiled_text(JSContext *ctx, const JSCode *function)
{
    if (node_vm_is_eval(ctx, function) || node_vm_code_of(ctx->rt, function))
        return true;
    return JS_VALUE_GET_TAG(js_code_host_value(function)) == JS_TAG_SYMBOL;
}

/// Decorates the error that a script threw, with the place of the throw. It stays pending.
static void node_vm_decorate_pending(JSContext *ctx)
{
    if (!JS_HasException(ctx) || JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        return;
    JSValue error = JS_GetException(ctx);
    const JSCode *function;
    int line, column;
    if (JS_IsError(error) && lk_error_throw_site(ctx, error, &function, &line, &column)) {
        LkInstance *code = node_vm_is_eval(ctx, function) ? NULL : node_vm_code_of(ctx->rt, function);
        if (code && JS_IsNull(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_CALLBACK))))
            code = NULL;
        JSValue url = code ? js_dup(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_FILENAME))) : function ? JS_AtomToString(ctx, js_code_file(function)) : JS_NewString(ctx, "[native code]");
        if (JS_IsEmptyString(url)) {
            JS_FreeValue(ctx, url);
            url = JS_NewString(ctx, NODE_VM_DEFAULT_FILENAME);
        }
        JSValue text = code ? js_dup(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_TEXT))) : JS_UNDEFINED;
        int64_t number = 0;
        if (code) {
            const NodeVmCode *native = code->native;
            number = (int64_t)line - native->line_offset;
            if (number == 1)
                column -= native->padding;
        }
        if (!JS_IsException(url))
            node_vm_decorate(ctx, error, url, line, text, number, column);
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, url);
    }
    if (JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
}

static void node_vm_ensure_pending_has_stack(JSContext *ctx)
{
    if (!JS_HasException(ctx) || JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        return;
    JSValue error = JS_GetException(ctx);
    lk_error_ensure_stack(ctx, error);
    JS_Throw(ctx, error);
}

/// Decorates the SyntaxError that is pending after a source did not compile.
static void node_vm_decorate_syntax_error(JSContext *ctx, JSValueConst url, JSValueConst text, const char *utf8, const NodeVmFailure *failure, int reported_line, int padding)
{
    node_vm_ensure_pending_has_stack(ctx);
    if (!failure->has_position || JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        return;
    JSValue error = JS_GetException(ctx);
    if (JS_IsError(error)) {
        const uint8_t *at = (const uint8_t *)utf8 + failure->offset;
        const uint8_t *start = at;
        while (start > (const uint8_t *)utf8 && start[-1] != '\n' && start[-1] != '\r')
            start--;
        int64_t column = at - start + 1 - js_utf8_surplus(start, at) - (failure->line == 1 ? padding : 0);
        node_vm_decorate(ctx, error, url, reported_line, text, failure->line, column);
    }
    if (JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
}

static JSValueConst node_vm_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? lk_decode(frame->argv[index]) : JS_UNDEFINED;
}

static LkValue node_vm_returned(JSContext *ctx, JSValue value)
{
    return JS_IsException(value) ? LK_EMPTY : lk_own(ctx, value);
}

/// An option, held by the scope of the call. False with an exception.
static bool node_vm_read(JSContext *ctx, JSValueConst options, const char *name, JSValue *value)
{
    LkValue read = node_vm_returned(ctx, JS_GetPropertyStr(ctx, options, name));
    *value = lk_decode(read);
    return read != LK_EMPTY;
}

static bool node_vm_check_options(JSContext *ctx, JSValueConst options)
{
    if (JS_IsObject(options) && !JS_IsArray(options) && !JS_IsFunction(ctx, options))
        return true;
    return node_vm_throw_type(ctx, "options", "object", options);
}

static bool node_vm_read_text(JSContext *ctx, JSValueConst options, const char *name, const char *title, JSValue *text)
{
    if (!node_vm_read(ctx, options, name, text))
        return false;
    return JS_IsUndefined(*text) || JS_IsString(*text) || node_vm_throw_type(ctx, title, "string", *text);
}

static bool node_vm_read_flag(JSContext *ctx, JSValueConst options, const char *name, const char *title, bool *flag)
{
    JSValue value;
    if (!node_vm_read(ctx, options, name, &value))
        return false;
    if (JS_IsUndefined(value))
        return true;
    if (!JS_IsBool(value))
        return node_vm_throw_type(ctx, title, "boolean", value);
    *flag = JS_VALUE_GET_BOOL(value);
    return true;
}

static bool node_vm_throw_range(JSContext *ctx, const char *title, const char *range, JSValueConst value)
{
    node_vm_throw_with(ctx, LK_ERR_OUT_OF_RANGE, title, node_vm_text(ctx, range), lk_peek(value));
    return false;
}

static bool node_vm_read_offset(JSContext *ctx, JSValueConst options, const char *name, const char *title, int32_t *offset)
{
    JSValue value;
    if (!node_vm_read(ctx, options, name, &value))
        return false;
    if (JS_IsUndefined(value))
        return true;
    if (!JS_IsNumber(value))
        return node_vm_throw_type(ctx, title, "number", value);
    double number;
    JS_ToFloat64(ctx, &number, value);
    if (number != trunc(number) || (number == 0 && signbit(number)) || fabs(number) > MAX_SAFE_INTEGER)
        return node_vm_throw_range(ctx, title, "an integer", value);
    if (number < INT32_MIN || number > INT32_MAX)
        return node_vm_throw_range(ctx, title, ">= -2147483648 and <= 2147483647", value);
    *offset = (int32_t)number;
    return true;
}

static bool node_vm_read_timeout(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    JSValue value;
    if (!node_vm_read(ctx, object, "timeout", &value))
        return false;
    if (JS_IsUndefined(value))
        return true;
    if (!JS_IsNumber(value))
        return node_vm_throw_type(ctx, "options.timeout", "number", value);
    double number;
    JS_ToFloat64(ctx, &number, value);
    if (number != trunc(number) || isinf(number))
        return node_vm_throw_range(ctx, "options.timeout", "an integer", value);
    if (number < 1 || number > 9223372036854775807.0)
        return node_vm_throw_range(ctx, "options.timeout", ">= 1 && <= 9223372036854776000", value);
    options->has_timeout = true;
    options->timeout = number >= 9223372036854775807.0 ? INT64_MAX : (int64_t)number;
    return true;
}

static void node_vm_throw_buffer(JSContext *ctx, JSValueConst value)
{
    static const char *const classes[] = { "Buffer", "TypedArray", "DataView" };
    JSValue list = JS_NewArray(ctx);
    bool is_made = !JS_IsException(list);
    for (size_t i = 0; is_made && i < countof(classes); i++)
        is_made = JS_SetPropertyUint32(ctx, list, i, JS_NewString(ctx, classes[i])) >= 0;
    if (is_made)
        node_vm_throw_with(ctx, LK_ERR_INVALID_ARG_TYPE, "options.cachedData", lk_own(ctx, list), lk_peek(value));
    else
        JS_FreeValue(ctx, list);
}

static bool node_vm_check_cached_data(JSContext *ctx, JSValueConst data)
{
    JSClassID class_id = JS_GetClassID(data);
    if (is_typed_array(class_id) || class_id == JS_CLASS_DATAVIEW || class_id == JS_CLASS_ARRAY_BUFFER || class_id == JS_CLASS_SHARED_ARRAY_BUFFER)
        return true;
    node_vm_throw_buffer(ctx, data);
    return false;
}

/// The bytes in view of a buffer, a typed array or a `DataView`. NULL, and a length of 0, if it is detached or out of bounds.
static const uint8_t *node_vm_bytes_of(JSContext *ctx, JSValueConst data, size_t *length)
{
    const uint8_t *bytes = NULL;
    *length = 0;
    JSClassID class_id = JS_GetClassID(data);
    if (class_id == JS_CLASS_ARRAY_BUFFER || class_id == JS_CLASS_SHARED_ARRAY_BUFFER) {
        bytes = JS_GetArrayBuffer(ctx, length, data);
    } else {
        JSTypedArray *view = js_fields(JS_VALUE_GET_OBJ(data), typed_array);
        size_t whole;
        const uint8_t *buffer = JS_GetArrayBuffer(ctx, &whole, JS_MKPTR(JS_TAG_OBJECT, view->buffer));
        if (buffer && view->offset <= whole && (view->track_rab || view->length <= whole - view->offset)) {
            bytes = buffer + view->offset;
            *length = view->track_rab ? whole - view->offset : view->length;
        }
    }
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return bytes;
}

/// `cachedData` is copied when it is read: the getters of later options can still change the buffer of the program.
static bool node_vm_read_cache_options(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    if (!node_vm_read_flag(ctx, object, "produceCachedData", "options.produceCachedData", &options->produces_cached_data)
        || !node_vm_read(ctx, object, "cachedData", &options->cached_data))
        return false;
    if (JS_IsUndefined(options->cached_data))
        return true;
    if (!node_vm_check_cached_data(ctx, options->cached_data))
        return false;
    size_t length;
    const uint8_t *bytes = node_vm_bytes_of(ctx, options->cached_data, &length);
    LkValue copy = node_vm_returned(ctx, JS_NewArrayBufferCopy(ctx, bytes, length));
    options->cached_data = lk_decode(copy);
    return copy != LK_EMPTY;
}

static bool node_vm_read_importer(JSContext *ctx, JSValueConst object, JSValue *importer, bool is_checked)
{
    JSValue value;
    if (!node_vm_read(ctx, object, "importModuleDynamically", &value))
        return false;
    if (JS_IsFunction(ctx, value) || node_vm_is_default_loader(ctx, value))
        *importer = value;
    else if (is_checked && !JS_IsUndefined(value))
        return node_vm_throw_type(ctx, "options.importModuleDynamically", "function", value);
    return true;
}

static void node_vm_options_init(NodeVmOptions *options)
{
    *options = (NodeVmOptions){
        .filename = JS_UNDEFINED,
        .importer = JS_UNDEFINED,
        .cached_data = JS_UNDEFINED,
        .extensions = JS_UNDEFINED,
        .displays_errors = true,
    };
}

static bool node_vm_read_source_options(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    if (!node_vm_check_options(ctx, object)
        || !node_vm_read_text(ctx, object, "filename", "options.filename", &options->filename)
        || !node_vm_read_offset(ctx, object, "lineOffset", "options.lineOffset", &options->line_offset)
        || !node_vm_read_offset(ctx, object, "columnOffset", "options.columnOffset", &options->column_offset))
        return false;
    options->has_filename = !JS_IsUndefined(options->filename);
    return true;
}

static bool node_vm_read_script_options(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    if (JS_IsUndefined(object))
        return true;
    if (JS_IsString(object)) {
        options->filename = JS_VALUE_GET_TAG(object) == JS_TAG_STRING ? unsafe_unconst(object) : lk_decode(lk_own(ctx, JS_ToString(ctx, object)));
        options->has_filename = true;
        return true;
    }
    JSValue text;
    return node_vm_read_source_options(ctx, object, options)
        && node_vm_read_text(ctx, object, "contextName", "options.contextName", &text)
        && node_vm_read_text(ctx, object, "contextOrigin", "options.contextOrigin", &text)
        && node_vm_read_timeout(ctx, object, options)
        && node_vm_read_cache_options(ctx, object, options)
        && node_vm_read_importer(ctx, object, &options->importer, true);
}

static bool node_vm_read_run_options(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    if (JS_IsUndefined(object))
        return true;
    return node_vm_read_source_options(ctx, object, options)
        && node_vm_read_flag(ctx, object, "displayErrors", "options.displayErrors", &options->displays_errors)
        && node_vm_read_timeout(ctx, object, options)
        && node_vm_read_flag(ctx, object, "breakOnSigint", "options.breakOnSigint", &options->breaks_on_sigint);
}

static bool node_vm_read_extensions(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    if (!node_vm_read(ctx, object, "contextExtensions", &options->extensions))
        return false;
    if (JS_IsUndefined(options->extensions))
        return true;
    if (!JS_IsArray(options->extensions))
        return node_vm_throw_instance(ctx, "options.contextExtensions", "Array", options->extensions);
    uint32_t length;
    if (js_get_length32(ctx, &length, options->extensions))
        return false;
    for (uint32_t i = 0; i < length; i++) {
        JSValue extension = JS_GetPropertyUint32(ctx, options->extensions, i);
        if (JS_IsException(extension))
            return false;
        bool is_object = JS_IsObject(extension);
        if (!is_object)
            node_vm_throw_type(ctx, "options.contextExtensions[0]", "object", extension);
        JS_FreeValue(ctx, extension);
        if (!is_object)
            return false;
    }
    return true;
}

static bool node_vm_read_function_options(JSContext *ctx, JSValueConst object, NodeVmOptions *options)
{
    options->parsing_context = ctx;
    if (JS_IsUndefined(object))
        return true;
    JSValue context;
    if (!node_vm_read_source_options(ctx, object, options)
        || !node_vm_read_cache_options(ctx, object, options)
        || !node_vm_read(ctx, object, "parsingContext", &context))
        return false;
    if (!JS_IsUndefined(context)) {
        options->parsing_context = node_vm_context_of(ctx->rt, context);
        if (!options->parsing_context)
            return node_vm_throw_instance(ctx, "options.parsingContext", "Context", context);
    }
    return node_vm_read_extensions(ctx, object, options) && node_vm_read_importer(ctx, object, &options->importer, false);
}

static bool node_vm_read_context_options(JSContext *ctx, JSValueConst object, bool is_for_run, NodeVmContextOptions *options)
{
    *options = (NodeVmContextOptions){ .allows_strings = true, .allows_wasm = true, .importer = JS_UNDEFINED };
    if (!JS_IsObject(object))
        return true;
    JSValue value;
    if (!node_vm_read_text(ctx, object, "name", "options.name", &value)
        || !node_vm_read_text(ctx, object, "origin", "options.origin", &value)
        || !node_vm_read_importer(ctx, object, &options->importer, false)
        || !node_vm_read(ctx, object, "microtaskMode", &value))
        return false;
    if (!JS_IsUndefined(value)) {
        LkStringView mode;
        options->has_own_queue = JS_IsString(value) && lk_view(ctx, value, &mode) && !mode.is_16_bit && mode.length == 13 && !memcmp(mode.characters, "afterEvaluate", 13);
        if (!options->has_own_queue) {
            node_vm_throw_value(ctx, "options.microtaskMode", lk_peek(value), "must be one of: 'afterEvaluate', 'undefined'");
            return false;
        }
    }
    if (!node_vm_read(ctx, object, is_for_run ? "contextCodeGeneration" : "codeGeneration", &value))
        return false;
    if (JS_IsUndefined(value))
        return true;
    if (!JS_IsObject(value))
        return node_vm_throw_type(ctx, is_for_run ? "options.contextCodeGeneration" : "options.codeGeneration", "object", value);
    return node_vm_read_flag(ctx, value, "strings", is_for_run ? "options.contextCodeGeneration.strings" : "options.codeGeneration.strings", &options->allows_strings)
        && node_vm_read_flag(ctx, value, "wasm", is_for_run ? "options.contextCodeGeneration.wasm" : "options.codeGeneration.wasm", &options->allows_wasm);
}

/// The object of a context: a new one for `undefined`, `undefined` for `vm.constants.DONT_CONTEXTIFY`. False for any other
/// value that is no object.
static bool node_vm_sandbox_of(JSContext *ctx, JSValueConst argument, JSValue *sandbox)
{
    *sandbox = JS_UNDEFINED;
    if (JS_IsUndefined(argument))
        *sandbox = lk_decode(lk_own(ctx, JS_NewObject(ctx)));
    else if (JS_IsObject(argument))
        *sandbox = unsafe_unconst(argument);
    else
        return JS_IsSymbol(argument) && lk_peek(argument) == lk_peek(WriteBarrier_get(&node_vm_realm(ctx)->dont_contextify));
    return true;
}

static LkValue node_vm_create_context(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst argument = node_vm_argument(frame, 0);
    JSValueConst options_argument = node_vm_argument(frame, 1);
    JSValue sandbox;
    NodeVmContextOptions options;
    if (!node_vm_sandbox_of(ctx, argument, &sandbox)) {
        node_vm_throw_type(ctx, "context", "object", argument);
        return LK_EMPTY;
    }
    if (!JS_IsUndefined(options_argument) && !node_vm_check_options(ctx, options_argument))
        return LK_EMPTY;
    if (!node_vm_read_context_options(ctx, options_argument, false, &options))
        return LK_EMPTY;
    if (JS_IsObject(sandbox) && node_vm_context_of(ctx->rt, sandbox))
        return lk_peek(sandbox);
    JSContext *context = node_vm_context_create(ctx, &options, sandbox);
    if (!context)
        return LK_EMPTY;
    LkValue object = JS_IsObject(sandbox) ? lk_peek(sandbox) : lk_own(ctx, js_dup(context->global_obj));
    return node_vm_remember_context(ctx, lk_decode(object), context) ? object : LK_EMPTY;
}

static LkValue node_vm_is_context(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst object = node_vm_argument(frame, 0);
    if (!JS_IsObject(object)) {
        node_vm_throw_type(ctx, "object", "object", object);
        return LK_EMPTY;
    }
    return lk_bool(node_vm_context_of(ctx->rt, object));
}

/// Spaces before the first line, for the column where a source starts. A line `#!` has no code, and has to stay in front.
static int node_vm_padding(const NodeVmOptions *options, const char *source)
{
    if (source[0] == '#' && source[1] == '!')
        return 0;
    return max_int(0, min_int(options->column_offset, NODE_VM_MAX_COLUMN_OFFSET));
}

/// The number before that of the first line, low enough that the last line still has one.
static int node_vm_first_line(const NodeVmOptions *options, size_t length)
{
    int64_t most = (int64_t)INT_MAX - 2 - (int64_t)length;
    if (options->line_offset <= 0 || most <= 0)
        return 0;
    return options->line_offset < most ? options->line_offset : (int)most;
}

static JSValue node_vm_new_code(JSContext *ctx, JSValueConst importer, JSValueConst text, JSValueConst filename, int line_offset, int padding)
{
    NodeVmCode *native = malloc(sizeof(*native));
    if (!native)
        return JS_ThrowOutOfMemory(ctx);
    *native = (NodeVmCode){ line_offset, padding };
    JSValue holder = lk_instance_create(ctx, node_vm_runtime(ctx->rt)->code_class, JS_NULL, native);
    if (JS_IsException(holder)) {
        free(native);
        return holder;
    }
    LkInstance *code = lk_instance_of(holder, node_vm_runtime(ctx->rt)->code_class);
    lk_instance_set_slot(lk_runtime(ctx), code, NODE_VM_CODE_CALLBACK, js_dup(importer));
    lk_instance_set_slot(lk_runtime(ctx), code, NODE_VM_CODE_TEXT, js_dup(text));
    lk_instance_set_slot(lk_runtime(ctx), code, NODE_VM_CODE_FILENAME, js_dup(filename));
    return holder;
}

/// Only a callback is told who imports, so the code refers to its owner only if it has one.
static void node_vm_set_owner(JSContext *ctx, JSValueConst holder, JSValueConst owner)
{
    LkInstance *code = lk_instance_of(holder, node_vm_runtime(ctx->rt)->code_class);
    if (JS_IsObject(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_CALLBACK))))
        lk_instance_set_slot(lk_runtime(ctx), code, NODE_VM_CODE_OWNER, js_dup(owner));
}

static uint64_t node_vm_hash_text(JSContext *ctx, JSValueConst text, NodeVmCacheKind kind)
{
    size_t length;
    const char *bytes = JS_ToCStringLen(ctx, &length, text);
    if (!bytes)
        return 0;
    uint64_t hash = highway_xxhash3_64((const uint8_t *)bytes, length, kind);
    JS_FreeCString(ctx, bytes);
    return hash;
}

/// Whether the bytes are what `node_vm_new_cached_data` made for this source. They are not run: each run links the bytecode
/// that was compiled from the source.
static bool node_vm_accepts_cached_data(JSContext *ctx, JSValueConst data, JSValueConst text, NodeVmCacheKind kind)
{
    size_t length;
    const uint8_t *bytes = node_vm_bytes_of(ctx, data, &length);
    if (!bytes || length <= NODE_VM_CACHE_HEADER)
        return false;
    uint64_t hashes[2];
    memcpy(hashes, bytes, sizeof(hashes));
    bool is_whole = hashes[0] == highway_xxhash3_64(bytes + sizeof(uint64_t), length - sizeof(uint64_t), 0);
    return is_whole && hashes[1] == node_vm_hash_text(ctx, text, kind);
}

/// A `Buffer` with bytecode behind its hash and that of the source.
static JSValue node_vm_new_cached_data(JSContext *ctx, const uint8_t *bytecode, size_t length, JSValueConst text, NodeVmCacheKind kind)
{
    uint8_t *bytes = js_malloc(ctx, NODE_VM_CACHE_HEADER + length);
    if (!bytes)
        return JS_EXCEPTION;
    uint64_t of_text = node_vm_hash_text(ctx, text, kind);
    memcpy(bytes + sizeof(uint64_t), &of_text, sizeof(of_text));
    memcpy(bytes + NODE_VM_CACHE_HEADER, bytecode, length);
    uint64_t of_rest = highway_xxhash3_64(bytes + sizeof(uint64_t), NODE_VM_CACHE_HEADER - sizeof(uint64_t) + length, 0);
    memcpy(bytes, &of_rest, sizeof(of_rest));
    JSValue buffer = JS_NewUint8ArrayCopy(ctx, bytes, NODE_VM_CACHE_HEADER + length);
    js_free(ctx, bytes);
    if (JS_IsException(buffer))
        return buffer;
    LkValue prototype = JSBuffer__prototype(ctx);
    if (prototype == LK_EMPTY || JS_SetPrototype(ctx, buffer, lk_decode(prototype)) < 0) {
        JS_FreeValue(ctx, buffer);
        return JS_EXCEPTION;
    }
    return buffer;
}

/// The bytecode of a compiled source, without what its functions refer to. The caller frees it with `js_free`.
static uint8_t *node_vm_serialize(JSContext *ctx, JSValueConst program, size_t *length)
{
    JSCode *function = js_value_code(program);
    JSValue code = js_dup(js_code_host_value(function));
    node_vm_adopt(ctx, function, JS_NULL);
    uint8_t *bytes = JS_WriteObject(ctx, length, program, JS_WRITE_OBJ_BYTECODE);
    node_vm_adopt(ctx, function, code);
    JS_FreeValue(ctx, code);
    return bytes;
}

static LkInstance *node_vm_script_of(JSContext *ctx, JSValueConst value)
{
    return JS_IsObject(value) ? lk_instance_of(value, node_vm_runtime(ctx->rt)->script_class) : NULL;
}

/// The bytecode of a script for contexts other than its own, made at the first use.
static bool node_vm_script_serialize(JSContext *ctx, LkInstance *script)
{
    NodeVmScript *native = script->native;
    if (native->bytecode)
        return true;
    size_t length;
    uint8_t *bytes = node_vm_serialize(ctx, WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_PROGRAM)), &length);
    if (!bytes)
        return false;
    native->bytecode = malloc(length);
    if (native->bytecode) {
        memcpy(native->bytecode, bytes, length);
        native->bytecode_length = length;
    }
    js_free(ctx, bytes);
    if (!native->bytecode)
        JS_ThrowOutOfMemory(ctx);
    return native->bytecode;
}

static JSValueConst node_vm_script_text(JSContext *ctx, LkInstance *script)
{
    return WriteBarrier_get(lk_slot(lk_instance_of(WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_CODE)), node_vm_runtime(ctx->rt)->code_class), NODE_VM_CODE_TEXT));
}

/// Makes the `cachedData` of a script, once.
static bool node_vm_script_cache(JSContext *ctx, LkInstance *script)
{
    if (!JS_IsUndefined(WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_CACHED_DATA))))
        return true;
    NodeVmScript *native = script->native;
    if (!node_vm_script_serialize(ctx, script))
        return false;
    JSValue buffer = node_vm_new_cached_data(ctx, native->bytecode, native->bytecode_length, node_vm_script_text(ctx, script), NODE_VM_CACHE_OF_SCRIPT);
    if (JS_IsException(buffer))
        return false;
    lk_instance_set_slot(lk_runtime(ctx), script, NODE_VM_SCRIPT_CACHED_DATA, buffer);
    return true;
}

/// Compiles the program of a script. The source gets spaces in front, for the column where it starts.
static JSValue node_vm_compile_script(JSContext *ctx, JSValueConst text, JSValueConst filename, const NodeVmOptions *options, JSValue *holder)
{
    size_t length, name_length;
    const char *bytes = JS_ToCStringLen(ctx, &length, text);
    const char *name = bytes ? JS_ToCStringLen(ctx, &name_length, filename) : NULL;
    int padding = bytes ? node_vm_padding(options, bytes) : 0;
    int first_line = node_vm_first_line(options, length);
    char *padded = NULL;
    JSValue program = JS_EXCEPTION;
    *holder = JS_UNDEFINED;
    if (!name)
        goto done;
    if (padding) {
        padded = js_malloc(ctx, padding + length + 1);
        if (!padded)
            goto done;
        memset(padded, ' ', padding);
        memcpy(padded + padding, bytes, length + 1);
    }
    *holder = node_vm_new_code(ctx, options->importer, text, filename, first_line, padding);
    if (JS_IsException(*holder))
        goto done;
    NodeVmFailure failure = { 0 };
    const char *input = padded ? padded : bytes;
    program = node_vm_compile(ctx, input, padding + length, name, first_line + 1, JS_EVAL_TYPE_GLOBAL, -1, *holder, &failure);
    if (JS_IsException(program))
        node_vm_decorate_syntax_error(ctx, filename, text, input, &failure, options->line_offset < 0 ? failure.line + options->line_offset : failure.line + first_line, padding);
done:
    js_free(ctx, padded);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, bytes);
    return program;
}

static LkValue node_vm_script_construct(JSContext *ctx, LkCallFrame *frame)
{
    if (node_vm_refuses_strings(ctx))
        return LK_EMPTY;
    JSValueConst source = node_vm_argument(frame, 0);
    LkValue text = node_vm_returned(ctx, JS_IsUndefined(source) ? js_empty_string(ctx->rt) : JS_ToString(ctx, source));
    if (text == LK_EMPTY)
        return LK_EMPTY;
    NodeVmOptions options;
    node_vm_options_init(&options);
    if (!node_vm_read_script_options(ctx, node_vm_argument(frame, 1), &options))
        return LK_EMPTY;
    if (frame->new_target == LK_UNDEFINED) {
        JS_ThrowTypeError(ctx, "Class constructor Script cannot be invoked without 'new'");
        return LK_EMPTY;
    }
    LkValue prototype = node_vm_returned(ctx, JS_GetProperty(ctx, lk_decode(frame->new_target), JS_ATOM_prototype));
    if (prototype == LK_EMPTY)
        return LK_EMPTY;
    if (!JS_IsObject(lk_decode(prototype)))
        prototype = lk_peek(WriteBarrier_get(&node_vm_realm(ctx)->script_prototype));
    if (!options.has_filename)
        options.filename = lk_decode(node_vm_text(ctx, NODE_VM_DEFAULT_FILENAME));
    JSValue holder;
    JSValue program = node_vm_compile_script(ctx, lk_decode(text), options.filename, &options, &holder);
    NodeVmScript *native = JS_IsException(program) ? NULL : calloc(1, sizeof(*native));
    if (!native && !JS_IsException(program))
        JS_ThrowOutOfMemory(ctx);
    JSValue wrapper = native ? lk_instance_create(ctx, node_vm_runtime(ctx->rt)->script_class, lk_decode(prototype), native) : JS_EXCEPTION;
    if (JS_IsException(wrapper)) {
        free(native);
        JS_FreeValue(ctx, program);
        JS_FreeValue(ctx, holder);
        return LK_EMPTY;
    }
    LkInstance *script = node_vm_script_of(ctx, wrapper);
    lk_instance_set_slot(lk_runtime(ctx), script, NODE_VM_SCRIPT_CODE, holder);
    lk_instance_set_slot(lk_runtime(ctx), script, NODE_VM_SCRIPT_PROGRAM, program);
    node_vm_set_owner(ctx, holder, wrapper);
    LkValue result = lk_own(ctx, wrapper);
    native->is_rejected = -1;
    native->produces_cached_data = options.produces_cached_data;
    if (!JS_IsUndefined(options.cached_data))
        native->is_rejected = !node_vm_accepts_cached_data(ctx, options.cached_data, lk_decode(text), NODE_VM_CACHE_OF_SCRIPT);
    return result;
}

/// Runs a script in a context and leaves what it throws pending.
static JSValue node_vm_script_evaluate(JSContext *ctx, JSContext *target, LkInstance *script)
{
    JSValueConst own = WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_PROGRAM));
    if (js_code_realm(js_value_code(own)) == target)
        return JS_EvalFunction(target, js_dup(own));
    if (!node_vm_script_serialize(ctx, script))
        return JS_EXCEPTION;
    NodeVmScript *native = script->native;
    JSValue program = JS_ReadObject(target, native->bytecode, native->bytecode_length, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(program))
        return program;
    JSCode *copy = js_value_code(program);
    js_code_set_script(ctx, copy, js_code_script(js_value_code(own)));
    node_vm_adopt(target, copy, WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_CODE)));
    return JS_EvalFunction(target, program);
}

static LkValue node_vm_script_run(JSContext *ctx, JSContext *target, LkInstance *script, JSValueConst options_argument)
{
    NodeVmOptions options;
    node_vm_options_init(&options);
    if (!node_vm_read_run_options(ctx, options_argument, &options))
        return LK_EMPTY;
    node_vm_hook(target);
    NodeVmRun run;
    JS_DupContext(target);
    node_vm_run_begin(ctx->rt, &run, &options);
    LkValue result = node_vm_returned(target, node_vm_script_evaluate(ctx, target, script));
    if (result != LK_EMPTY && node_vm_realm(target)->has_own_queue) {
        node_vm_run_own_jobs(target);
        if (JS_HasException(target))
            result = LK_EMPTY;
    }
    if (node_vm_run_finish(ctx, &run))
        result = LK_EMPTY;
    else if (result == LK_EMPTY && options.displays_errors)
        node_vm_decorate_pending(target);
    JS_FreeContext(target);
    return result;
}

static LkInstance *node_vm_this_script(JSContext *ctx, const LkCallFrame *frame)
{
    LkInstance *script = node_vm_script_of(ctx, lk_decode(frame->this_value));
    if (!script)
        node_vm_throw_value(ctx, "this", frame->this_value, "must be a Script");
    return script;
}

static LkValue node_vm_run_in_this_context(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    return script ? node_vm_script_run(ctx, ctx, script, node_vm_argument(frame, 0)) : LK_EMPTY;
}

static LkValue node_vm_run_in_context(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script)
        return LK_EMPTY;
    JSValueConst object = node_vm_argument(frame, 0);
    if (!JS_IsObject(object)) {
        node_vm_throw_type(ctx, "context", "object", object);
        return LK_EMPTY;
    }
    JSContext *target = node_vm_context_of(ctx->rt, object);
    return target ? node_vm_script_run(ctx, target, script, node_vm_argument(frame, 1)) : node_vm_throw_not_a_context(ctx);
}

/// Each call makes another realm for the same object, but for `vm.constants.DONT_CONTEXTIFY`: what stands for such a context
/// is its global, so the script runs there.
static LkValue node_vm_run_in_new_context(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_script_of(ctx, lk_decode(frame->this_value));
    if (!script) {
        JS_ThrowTypeError(ctx, "this.runInContext is not a function");
        return LK_EMPTY;
    }
    JSValue sandbox;
    if (!node_vm_sandbox_of(ctx, node_vm_argument(frame, 0), &sandbox)) {
        JS_ThrowTypeError(ctx, "Context must be an object");
        return LK_EMPTY;
    }
    JSValueConst argument = node_vm_argument(frame, 1);
    NodeVmContextOptions options;
    if (!node_vm_read_context_options(ctx, argument, true, &options))
        return LK_EMPTY;
    JSContext *existing = JS_IsObject(sandbox) ? node_vm_context_of(ctx->rt, sandbox) : NULL;
    if (existing && lk_peek(existing->global_obj) == lk_peek(sandbox))
        return node_vm_script_run(ctx, existing, script, argument);
    JSContext *target = node_vm_context_create(ctx, &options, sandbox);
    if (!target)
        return LK_EMPTY;
    LkValue result = node_vm_script_run(ctx, target, script, argument);
    JS_FreeContext(target);
    return result;
}

static LkValue node_vm_create_cached_data(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script || !node_vm_script_serialize(ctx, script))
        return LK_EMPTY;
    NodeVmScript *native = script->native;
    return node_vm_returned(ctx, node_vm_new_cached_data(ctx, native->bytecode, native->bytecode_length, node_vm_script_text(ctx, script), NODE_VM_CACHE_OF_SCRIPT));
}

static LkValue node_vm_get_cached_data(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script)
        return LK_EMPTY;
    if (!((NodeVmScript *)script->native)->produces_cached_data)
        return LK_UNDEFINED;
    return node_vm_script_cache(ctx, script) ? lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_CACHED_DATA)))) : LK_EMPTY;
}

/// The engine can always write what it has compiled, so asking for `cachedData` produces it. Where some was given as well,
/// that happens at the first read of `cachedData`.
static LkValue node_vm_get_cached_data_produced(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script)
        return LK_EMPTY;
    NodeVmScript *native = script->native;
    return lk_bool(native->produces_cached_data && (native->is_rejected < 0 || !JS_IsUndefined(WriteBarrier_get(lk_slot(script, NODE_VM_SCRIPT_CACHED_DATA)))));
}

static LkValue node_vm_get_cached_data_rejected(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script)
        return LK_EMPTY;
    int8_t is_rejected = ((NodeVmScript *)script->native)->is_rejected;
    return is_rejected < 0 ? LK_UNDEFINED : lk_bool(is_rejected);
}

static LkValue node_vm_get_source_map_url(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *script = node_vm_this_script(ctx, frame);
    if (!script)
        return LK_EMPTY;
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, node_vm_script_text(ctx, script));
    if (!text)
        return LK_EMPTY;
    LkStringView url = node_vm_directive(text, length, "sourceMappingURL=");
    JSValue result = url.length ? JS_NewStringLen(ctx, url.characters, url.length) : JS_UNDEFINED;
    JS_FreeCString(ctx, text);
    return node_vm_returned(ctx, result);
}

typedef struct NodeVmMember {
    const char *name;
    int length;
    LkHostFunction *function;
    bool is_getter;
} NodeVmMember;

static bool node_vm_define_members(JSContext *ctx, JSValueConst object, const NodeVmMember *members, size_t count, int flags)
{
    for (size_t i = 0; i < count; i++) {
        char name[40];
        snprintf(name, sizeof(name), "%s%s", members[i].is_getter ? "get " : "", members[i].name);
        JSValue function = lk_new_host_function(ctx, name, members[i].length, members[i].function, false);
        JSAtom atom = JS_NewAtom(ctx, members[i].name);
        int defined = -1;
        if (JS_IsException(function) || atom == JS_ATOM_NULL)
            JS_FreeValue(ctx, function);
        else if (members[i].is_getter)
            defined = JS_DefinePropertyGetSet(ctx, object, atom, function, JS_UNDEFINED, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
        else
            defined = JS_DefinePropertyValue(ctx, object, atom, function, flags);
        JS_FreeAtom(ctx, atom);
        if (defined < 0)
            return false;
    }
    return true;
}

static bool node_vm_make_script_class(JSContext *ctx, NodeVmRealm *realm)
{
    static const NodeVmMember members[] = {
        { "createCachedData", 1, node_vm_create_cached_data },
        { "runInContext", 2, node_vm_run_in_context },
        { "runInNewContext", 2, node_vm_run_in_new_context },
        { "runInThisContext", 2, node_vm_run_in_this_context },
        { "sourceMapURL", 0, node_vm_get_source_map_url, true },
        { "cachedData", 0, node_vm_get_cached_data, true },
        { "cachedDataProduced", 0, node_vm_get_cached_data_produced, true },
        { "cachedDataRejected", 0, node_vm_get_cached_data_rejected, true },
    };
    WriteBarrier_setOwned(ctx->rt, &realm->script_prototype, lk_context_host(ctx), JS_NewObject(ctx));
    WriteBarrier_setOwned(ctx->rt, &realm->script_constructor, lk_context_host(ctx), lk_new_host_function(ctx, "Script", 1, node_vm_script_construct, true));
    return !JS_IsException(WriteBarrier_get(&realm->script_prototype)) && !JS_IsException(WriteBarrier_get(&realm->script_constructor))
        && node_vm_define_members(ctx, WriteBarrier_get(&realm->script_prototype), members, countof(members), JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE)
        && JS_DefinePropertyValue(ctx, WriteBarrier_get(&realm->script_prototype), JS_ATOM_Symbol_toStringTag, JS_NewString(ctx, "Script"), JS_PROP_CONFIGURABLE) >= 0
        && JS_DefinePropertyValue(ctx, WriteBarrier_get(&realm->script_prototype), JS_ATOM_constructor, js_dup(WriteBarrier_get(&realm->script_constructor)), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0
        && JS_DefinePropertyValue(ctx, WriteBarrier_get(&realm->script_constructor), JS_ATOM_prototype, js_dup(WriteBarrier_get(&realm->script_prototype)), 0) >= 0;
}

/// The text around the body of a compiled function. `start` is where the text of the function begins, `body` its body.
typedef struct NodeVmWrapped {
    JSValue text;
    size_t start;
    size_t end;
    size_t body;
} NodeVmWrapped;

/// `with` gives the function its context extensions. Nothing but `this` is read there, so no extension sees a name of ours.
static bool node_vm_wrap_function(JSContext *ctx, JSValueConst parameters, uint32_t parameter_count, JSValueConst body, uint32_t extension_count, NodeVmWrapped *wrapped)
{
    StringBuffer text;
    string_buffer_init(ctx, &text, 0);
    string_buffer_putc8(&text, '(');
    if (extension_count) {
        string_buffer_puts8(&text, "function(){");
        for (uint32_t i = 0; i < extension_count; i++) {
            char with[32];
            snprintf(with, sizeof(with), "with(this[%u])", i);
            string_buffer_puts8(&text, with);
        }
        string_buffer_puts8(&text, "return(");
    }
    wrapped->start = text.len;
    string_buffer_puts8(&text, "function (");
    for (uint32_t i = 0; i < parameter_count; i++) {
        LkValue parameter = node_vm_returned(ctx, JS_GetPropertyUint32(ctx, parameters, i));
        if (parameter == LK_EMPTY) {
            string_buffer_free(&text);
            return false;
        }
        if (i)
            string_buffer_puts8(&text, ", ");
        string_buffer_concat_value(&text, lk_decode(parameter));
    }
    string_buffer_puts8(&text, ") {\n");
    wrapped->body = text.len;
    string_buffer_concat_value(&text, body);
    string_buffer_puts8(&text, "\n}");
    wrapped->end = text.len;
    string_buffer_puts8(&text, extension_count ? ")})" : ")");
    LkValue whole = node_vm_returned(ctx, string_buffer_end(&text));
    wrapped->text = lk_decode(whole);
    return whole != LK_EMPTY;
}

/// The bytes that the first `units` UTF-16 units of a text take.
static size_t node_vm_bytes_of_units(const char *text, size_t length, size_t units)
{
    size_t at = 0;
    while (at < length && units) {
        uint8_t first = text[at];
        size_t width = first < 0x80 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
        units -= width == 4 && units > 1 ? 2 : 1;
        at += width;
    }
    return at;
}

/// The function expression of the wrapper. A body such as `});(function() {` ends it early.
static JSCode *node_vm_inner_function(JSCode *program, bool has_extensions)
{
    for (int depth = 0; depth < (has_extensions ? 2 : 1); depth++) {
        uint32_t cursor = 0;
        JSCode *inner = js_code_next_inner(program, &cursor);
        if (!inner)
            return NULL;
        program = inner;
    }
    return program;
}

static LkValue node_vm_compile_wrapped(JSContext *ctx, const NodeVmOptions *options, const NodeVmWrapped *wrapped, JSValueConst body, uint32_t extension_count)
{
    JSContext *target = options->parsing_context;
    size_t length;
    const char *bytes = JS_ToCStringLen(ctx, &length, wrapped->text);
    const char *name = bytes ? JS_ToCString(ctx, options->filename) : NULL;
    LkValue result = LK_EMPTY;
    if (!name) {
        JS_FreeCString(ctx, bytes);
        return LK_EMPTY;
    }
    int first_line = node_vm_first_line(options, length);
    size_t body_start = node_vm_bytes_of_units(bytes, length, wrapped->body);
    size_t function_start = node_vm_bytes_of_units(bytes, length, wrapped->start);
    size_t function_end = node_vm_bytes_of_units(bytes, length, wrapped->end);
    int start_line = max_int(first_line, 1);
    JSValue holder = node_vm_new_code(ctx, options->importer, body, options->filename, start_line, 0);
    NodeVmFailure failure = { 0 };
    JSValue program = JS_IsException(holder) ? holder : node_vm_compile(target, bytes, length, *name ? name : "file:///", start_line, JS_EVAL_TYPE_GLOBAL, -1, holder, &failure);
    if (!JS_IsException(program)) {
        JSCode *function = node_vm_inner_function(JS_VALUE_GET_PTR(program), extension_count);
        if (!function || js_code_text_length(function) != function_end - function_start) {
            size_t end = function ? function_start + js_code_text_length(function) - 1 : body_start;
            failure = (NodeVmFailure){ true, end, 1 };
            for (size_t i = 0; i < end; i++)
                failure.line += bytes[i] == '\n';
            JS_FreeValue(ctx, program);
            program = JS_EXCEPTION;
            JS_ThrowSyntaxError(target, "Unexpected token '}'");
        }
    }
    if (JS_IsException(program)) {
        LkValue url = lk_own(ctx, JS_NewString(ctx, name));
        if (failure.offset >= body_start) {
            size_t body_end = function_end - 2;
            failure.offset = (failure.offset < body_end ? failure.offset : body_end) - body_start;
            failure.line = 1;
            for (size_t i = 0; i < failure.offset; i++)
                failure.line += bytes[body_start + i] == '\n';
            node_vm_decorate_syntax_error(target, lk_decode(url), body, bytes + body_start, &failure, failure.line + (options->line_offset < 0 ? options->line_offset : first_line), 0);
        } else {
            node_vm_decorate_syntax_error(target, lk_decode(url), wrapped->text, bytes, &failure, failure.line + max_int(first_line - 1, 0), 0);
        }
    } else {
        JSValue function = JS_EvalFunction(target, program);
        if (extension_count && !JS_IsException(function))
            function = JS_CallFree(target, function, options->extensions, 0, NULL);
        result = node_vm_returned(ctx, function);
        if (result != LK_EMPTY)
            node_vm_set_owner(ctx, holder, lk_decode(result));
    }
    JS_FreeValue(ctx, holder);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, bytes);
    return result;
}

static bool node_vm_put(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

/// `cachedData` of a function: the bytecode of its wrapper is a function of the source alone, so it is made from that.
static bool node_vm_cache_function(JSContext *ctx, LkValue function, const NodeVmOptions *options, const NodeVmWrapped *wrapped)
{
    JSValueConst object = lk_decode(function);
    if (!JS_IsUndefined(options->cached_data))
        return node_vm_put(ctx, object, "cachedDataRejected", js_bool(!node_vm_accepts_cached_data(ctx, options->cached_data, wrapped->text, NODE_VM_CACHE_OF_FUNCTION)));
    if (!options->produces_cached_data)
        return true;
    size_t length;
    uint8_t *bytecode = node_vm_serialize(ctx, js_code_value(js_function_code(object)), &length);
    if (!bytecode)
        return false;
    JSValue buffer = node_vm_new_cached_data(ctx, bytecode, length, wrapped->text, NODE_VM_CACHE_OF_FUNCTION);
    js_free(ctx, bytecode);
    return !JS_IsException(buffer) && node_vm_put(ctx, object, "cachedData", buffer) && node_vm_put(ctx, object, "cachedDataProduced", JS_TRUE);
}

static LkValue node_vm_compile_function(JSContext *ctx, LkCallFrame *frame)
{
    if (node_vm_refuses_strings(ctx))
        return LK_EMPTY;
    JSValueConst body = node_vm_argument(frame, 0);
    JSValueConst parameters = node_vm_argument(frame, 1);
    if (!JS_IsString(body)) {
        node_vm_throw_type(ctx, "code", "string", body);
        return LK_EMPTY;
    }
    uint32_t parameter_count = 0;
    JSValue names = JS_UNDEFINED;
    if (!JS_IsUndefined(parameters)) {
        if (JS_GetClassID(parameters) != JS_CLASS_ARRAY) {
            node_vm_throw_instance(ctx, "params", "Array", parameters);
            return LK_EMPTY;
        }
        if (js_get_length32(ctx, &parameter_count, parameters))
            return LK_EMPTY;
        LkValue list = node_vm_returned(ctx, JS_NewArray(ctx));
        if (list == LK_EMPTY)
            return LK_EMPTY;
        names = lk_decode(list);
        for (uint32_t i = 0; i < parameter_count; i++) {
            JSValue parameter = JS_GetPropertyUint32(ctx, parameters, i);
            if (JS_IsException(parameter))
                return LK_EMPTY;
            if (!JS_IsString(parameter)) {
                JS_FreeValue(ctx, parameter);
                node_vm_throw_type(ctx, "params", "Array<string>", parameters);
                return LK_EMPTY;
            }
            if (JS_DefinePropertyValueUint32(ctx, names, i, parameter, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                return LK_EMPTY;
        }
    }
    NodeVmOptions options;
    node_vm_options_init(&options);
    if (!node_vm_read_function_options(ctx, node_vm_argument(frame, 2), &options))
        return LK_EMPTY;
    if (!options.has_filename)
        options.filename = lk_decode(node_vm_text(ctx, ""));
    uint32_t extension_count = 0;
    if (!JS_IsUndefined(options.extensions) && js_get_length32(ctx, &extension_count, options.extensions))
        return LK_EMPTY;
    NodeVmWrapped wrapped;
    if (!node_vm_wrap_function(ctx, names, parameter_count, body, extension_count, &wrapped))
        return LK_EMPTY;
    node_vm_hook(options.parsing_context);
    LkValue function = node_vm_compile_wrapped(ctx, &options, &wrapped, body, extension_count);
    return function != LK_EMPTY && node_vm_cache_function(ctx, function, &options, &wrapped) ? function : LK_EMPTY;
}

/// Modules of a graph, each once.
typedef struct NodeVmGraph {
    LkInstance **modules;
    size_t length;
    size_t capacity;
} NodeVmGraph;

/// Takes the definition out of the list of the realm.
static JSValue node_vm_own_definition(JSContext *ctx, JSModuleDef *definition)
{
    list_del(&definition->link);
    init_list_head(&definition->link);
    NodeVmDefinition *owner = js_mallocz(ctx, sizeof(*owner));
    JSValue object = owner ? JS_NewObjectProtoClass(ctx, JS_NULL, node_vm_runtime(ctx->rt)->definition_class) : JS_EXCEPTION;
    if (JS_IsException(object)) {
        js_free(ctx, owner);
        node_vm_definition_free(ctx->rt, definition);
        return object;
    }
    owner->definition = definition;
    JS_SetOpaque(object, owner);
    return object;
}

static LkInstance *node_vm_module_of(JSRuntime *rt, JSValueConst value)
{
    return JS_IsObject(value) ? lk_instance_of(value, node_vm_runtime(rt)->module_class) : NULL;
}

static NodeVmModule *node_vm_module(LkInstance *instance)
{
    return instance->native;
}

static NodeVmDefinition *node_vm_definition_owner(LkInstance *instance)
{
    JSValueConst owner = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_DEFINITION));
    return JS_GetOpaque(owner, JS_GetClassID(owner));
}

static JSModuleDef *node_vm_definition(LkInstance *instance)
{
    return node_vm_definition_owner(instance)->definition;
}

static void node_vm_module_put(JSContext *ctx, LkInstance *instance, int slot, JSValue value)
{
    lk_instance_set_slot(lk_runtime(ctx), instance, slot, value);
}

/// The realm of the context that a module was made for, or that of the caller.
static JSContext *node_vm_module_realm(JSContext *ctx, LkInstance *instance)
{
    JSContext *realm = node_vm_context_of(ctx->rt, WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_CONTEXT)));
    return realm ? realm : ctx;
}

static uint32_t node_vm_list_length(JSValueConst list)
{
    return JS_IsObject(list) ? js_elements_length(JS_VALUE_GET_OBJ(list)) : 0;
}

/// The name of a module in the engine: unique. What follows `\x01` is not shown.
static JSAtom node_vm_module_name(JSContext *ctx, JSValueConst identifier, LkStringView url)
{
    char mark[24];
    snprintf(mark, sizeof(mark), "\x01" "0%u", ++node_vm_runtime(ctx->rt)->last_module);
    JSValue name = url.length ? JS_NewStringLen(ctx, url.characters, url.length) : js_dup(identifier);
    name = JS_ConcatString(ctx, name, JS_NewString(ctx, mark));
    JSAtom atom = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    return atom;
}

/// Compiles a source text module without looking for what it imports.
static JSModuleDef *node_vm_parse_module(JSContext *ctx, const char *input, size_t length, JSAtom name, int line)
{
    JSParseState parser, *s = &parser;
    const char *filename = JS_AtomToCString(ctx, name);
    if (!filename)
        return NULL;
    js_parse_init(ctx, s, input, length, filename, line);
    skip_shebang(&s->buf_ptr, s->buf_end);
    JSModuleDef *definition = js_new_module_def(ctx, JS_DupAtom(ctx, name));
    JSFunctionDef *function = definition ? js_new_program_def(s) : NULL;
    bool is_compiled = false;
    if (function) {
        s->is_module = true;
        function->eval_type = JS_EVAL_TYPE_MODULE;
        function->has_this_binding = true;
        function->arguments_allowed = true;
        function->is_strict_mode = true;
        function->func_name = JS_DupAtom(ctx, JS_ATOM__eval_);
        function->module = definition;
        function->in_function_body = true;
        function->func_kind = JS_FUNC_ASYNC;
        push_scope(s);
        function->body_scope = function->scope_level;
        if (js_parse_program(s) || !node_vm_reserve(s, function)) {
            free_token(s, &s->token);
            js_free_function_def(ctx, function);
        } else {
            definition->has_tla = function->has_await;
            WriteBarrier_setOwned(ctx->rt, &definition->func_obj, definition, js_create_function(ctx, function));
            is_compiled = !JS_IsException(WriteBarrier_get(&definition->func_obj));
            if (!is_compiled)
                WriteBarrier_setOwned(ctx->rt, &definition->func_obj, definition, JS_UNDEFINED);
        }
    }
    JS_FreeCString(ctx, filename);
    if (is_compiled) {
        definition->resolved = true;
        return definition;
    }
    if (definition)
        js_free_module_def(ctx, definition);
    return NULL;
}

/// Makes a new definition from the text of a module. A link that failed leaves the old one half filled.
static bool node_vm_module_compile(JSContext *ctx, LkInstance *instance)
{
    NodeVmModule *module = node_vm_module(instance);
    JSContext *realm = node_vm_module_realm(ctx, instance);
    JSValueConst holder = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_CODE));
    LkInstance *code = lk_instance_of(holder, node_vm_runtime(ctx->rt)->code_class);
    NodeVmCode *place = code->native;
    size_t length;
    const char *bytes = JS_ToCStringLen(ctx, &length, WriteBarrier_get(lk_slot(code, NODE_VM_CODE_TEXT)));
    if (!bytes)
        return false;
    NodeVmOptions options = { .line_offset = module->line_offset, .column_offset = module->column_offset };
    place->line_offset = node_vm_first_line(&options, length);
    place->padding = node_vm_padding(&options, bytes);
    char *input = js_malloc(ctx, place->padding + length + 1);
    JSAtom name = input ? node_vm_module_name(ctx, WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_IDENTIFIER)), node_vm_directive(bytes, length, "sourceURL=")) : JS_ATOM_NULL;
    JSValue owner = JS_EXCEPTION;
    if (name != JS_ATOM_NULL) {
        memset(input, ' ', place->padding);
        memcpy(input + place->padding, bytes, length + 1);
        JSModuleDef *definition = node_vm_parse_module(realm, input, place->padding + length, name, place->line_offset + 1);
        if (definition) {
            JSCode *function = JS_VALUE_GET_PTR(WriteBarrier_get(&definition->func_obj));
            node_vm_adopt(realm, function, holder);
            owner = node_vm_own_definition(realm, definition);
        }
    }
    JS_FreeAtom(ctx, name);
    js_free(ctx, input);
    JS_FreeCString(ctx, bytes);
    if (JS_IsException(owner)) {
        node_vm_ensure_pending_has_stack(realm);
        return false;
    }
    node_vm_module_put(ctx, instance, NODE_VM_MODULE_DEFINITION, owner);
    node_vm_module_put(ctx, instance, NODE_VM_MODULE_META, JS_UNDEFINED);
    return true;
}

static JSCode *node_vm_module_bytecode(const JSModuleDef *definition)
{
    JSCode *code = js_value_code(WriteBarrier_get(&definition->func_obj));
    return code ? code : js_function_code(WriteBarrier_get(&definition->func_obj));
}

/// The `import.meta` of a `vm.Module`, for the code of one. `initializeImportMeta` fills it in once, right before the body of the module
/// runs. Who reads it earlier, through the namespace or in a cycle, gets the same object and it is empty, as in Bun.
static JSValue node_vm_import_meta(JSContext *ctx, JSValueConst function, bool is_before_body, void *opaque)
{
    LkInstance *code = node_vm_code_of(ctx->rt, js_function_code(function));
    LkInstance *instance = code && JS_IsObject(WriteBarrier_get(lk_slot(code, NODE_VM_CODE_MODULE))) ? node_vm_module_of(ctx->rt, WriteBarrier_get(lk_slot(code, NODE_VM_CODE_MODULE))) : NULL;
    if (!instance) {
        const NodeVmRuntime *state = node_vm_runtime(ctx->rt);
        return state->default_meta ? state->default_meta(ctx, function, is_before_body, state->default_meta_opaque) : JS_UNDEFINED;
    }
    JSContext *realm = node_vm_module_realm(ctx, instance);
    if (!JS_IsObject(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_META)))) {
        JSValue made = JS_NewObjectProto(realm, JS_NULL);
        if (JS_IsException(made))
            return made;
        node_vm_module_put(ctx, instance, NODE_VM_MODULE_META, made);
    }
    JSValue meta = js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_META)));
    JSValueConst initialize = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_INITIALIZE_META));
    if (is_before_body && JS_IsFunction(ctx, initialize)) {
        JSValueConst arguments[] = { meta, WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_WRAPPER)) };
        JSValue result = JS_Call(realm, initialize, JS_UNDEFINED, countof(arguments), arguments);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, meta);
            return result;
        }
        JS_FreeValue(ctx, result);
    }
    return meta;
}

static bool node_vm_graph_add(NodeVmGraph *graph, LkInstance *instance)
{
    NodeVmModule *module = node_vm_module(instance);
    if (module->is_visited)
        return true;
    if (graph->length == graph->capacity) {
        size_t capacity = graph->capacity ? graph->capacity * 2 : 16;
        LkInstance **modules = realloc(graph->modules, capacity * sizeof(*modules));
        if (!modules)
            return false;
        graph->modules = modules;
        graph->capacity = capacity;
    }
    module->is_visited = true;
    graph->modules[graph->length++] = instance;
    return true;
}

static void node_vm_graph_free(NodeVmGraph *graph)
{
    free(graph->modules);
    *graph = (NodeVmGraph){ 0 };
}

/// The module and all that it reaches through the modules it was linked with. No recursion: an import chain can be long.
static bool node_vm_graph_walk(JSContext *ctx, LkInstance *root, NodeVmGraph *graph)
{
    *graph = (NodeVmGraph){ 0 };
    bool has_memory = node_vm_graph_add(graph, root);
    for (size_t i = 0; has_memory && i < graph->length; i++) {
        JSValueConst list = WriteBarrier_get(lk_slot(graph->modules[i], NODE_VM_MODULE_DEPENDENCIES));
        uint32_t length = node_vm_list_length(list);
        for (uint32_t j = 0; has_memory && j < length; j++)
            has_memory = node_vm_graph_add(graph, node_vm_module_of(ctx->rt, js_elements_as_values(JS_VALUE_GET_OBJ(list))[j]));
    }
    for (size_t i = 0; i < graph->length; i++)
        node_vm_module(graph->modules[i])->is_visited = false;
    if (!has_memory) {
        node_vm_graph_free(graph);
        JS_ThrowOutOfMemory(ctx);
    }
    return has_memory;
}

/// Takes over what the engine knows of a module that has begun to run. One with a top-level await ends later.
static void node_vm_reconcile(JSContext *ctx, LkInstance *instance)
{
    NodeVmModule *module = node_vm_module(instance);
    JSModuleDef *definition = node_vm_definition(instance);
    if (module->status != NODE_VM_EVALUATING || definition->status != JS_MODULE_STATUS_EVALUATED)
        return;
    module->status = definition->eval_has_exception ? NODE_VM_ERRORED : NODE_VM_EVALUATED;
    if (definition->eval_has_exception)
        node_vm_module_put(ctx, instance, NODE_VM_MODULE_ERROR, js_dup(WriteBarrier_get(&definition->eval_exception)));
}

static LkValue node_vm_throw_status(JSContext *ctx, const char *message)
{
    JS_Throw(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_STATUS", message));
    return LK_EMPTY;
}

/// Points the requests of a module at the definitions that its modules have now. False with an exception if one is missing.
static bool node_vm_module_wire(JSContext *ctx, LkInstance *instance)
{
    JSModuleDef *definition = node_vm_definition(instance);
    JSValueConst list = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_DEPENDENCIES));
    uint32_t length = node_vm_list_length(list);
    if (definition->status != JS_MODULE_STATUS_UNLINKED)
        return true;
    for (int i = 0; i < definition->req_module_entries_count; i++) {
        JSReqModuleEntry *request = &definition->req_module_entries[i];
        if (i < length) {
            LkInstance *dependency = node_vm_module_of(ctx->rt, js_elements_as_values(JS_VALUE_GET_OBJ(list))[i]);
            if (request->phase == JS_IMPORT_PHASE_SOURCE) {
                node_vm_throw_no_source(ctx, js_dup(WriteBarrier_get(lk_slot(dependency, NODE_VM_MODULE_IDENTIFIER))));
                return false;
            }
            request->module = node_vm_definition(dependency);
            request->is_eager = true;
            continue;
        }
        const char *specifier = JS_AtomToCString(ctx, request->module_name);
        if (specifier) {
            size_t size = strlen(specifier) + 40;
            char *message = js_malloc(ctx, size);
            if (message) {
                snprintf(message, size, "request for '%s' is not in cache", specifier);
                JS_Throw(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_LINK_FAILURE", message));
            }
            js_free(ctx, message);
        }
        JS_FreeCString(ctx, specifier);
        return false;
    }
    return true;
}

/// Keeps a module as long as its namespaces: one that is exported again as a namespace is made at the first read.
static bool node_vm_keep_with_namespace(JSContext *ctx, LkInstance *instance)
{
    NodeVmRuntime *state = node_vm_runtime(ctx->rt);
    JSModuleDef *definition = node_vm_definition(instance);
    JSValueConst namespaces[] = { WriteBarrier_get(&definition->module_ns), WriteBarrier_get(&definition->deferred_ns) };
    JSAtom mark = node_vm_mark(ctx, &state->import_mark, "vmCode");
    for (size_t i = 0; i < countof(namespaces); i++) {
        if (!JS_IsObject(namespaces[i]) || !JS_IsUndefined(node_vm_attached(namespaces[i], mark)))
            continue;
        if (!node_vm_attach(ctx, namespaces[i], mark, lk_instance_wrapper(instance)))
            return false;
    }
    return true;
}

static bool node_vm_make_exported_namespaces(JSContext *ctx, LkInstance *instance)
{
    JSContext *realm = node_vm_module_realm(ctx, instance);
    JSModuleDef *definition = node_vm_definition(instance);
    JSValueConst list = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_DEPENDENCIES));
    for (int i = 0; i < definition->export_entries_count; i++) {
        JSExportEntry *entry = &definition->export_entries[i];
        if (entry->export_type != JS_EXPORT_TYPE_INDIRECT || entry->local_name != JS_ATOM__star_)
            continue;
        LkInstance *source = node_vm_module_of(ctx->rt, js_elements_as_values(JS_VALUE_GET_OBJ(list))[entry->u.req_module_idx]);
        JSValue namespace = JS_GetModuleNamespace(realm, node_vm_definition(source));
        JS_FreeValue(ctx, namespace);
        if (JS_IsException(namespace) || !node_vm_keep_with_namespace(ctx, source))
            return false;
    }
    return node_vm_keep_with_namespace(ctx, instance);
}

/// Links a graph whose modules all know what they import. On failure those that did not link start over with a new definition,
/// so that they can be linked with other modules.
static bool node_vm_link_graph(JSContext *ctx, LkInstance *root)
{
    JSContext *realm = node_vm_module_realm(ctx, root);
    NodeVmGraph graph;
    if (!node_vm_graph_walk(ctx, root, &graph))
        return false;
    bool is_linked = true;
    for (size_t i = 0; is_linked && i < graph.length; i++)
        is_linked = node_vm_module_wire(ctx, graph.modules[i]);
    bool has_begun = is_linked;
    for (size_t i = 0; is_linked && i < graph.length; i++) {
        JSModuleDef *definition = node_vm_definition(graph.modules[i]);
        if (!definition->func_created && !definition->init_func)
            is_linked = js_create_module_bytecode_function(realm, definition) >= 0;
        definition->func_created |= is_linked;
    }
    is_linked = is_linked && js_link_module(realm, node_vm_definition(root)) >= 0;
    for (size_t i = 0; is_linked && i < graph.length; i++) {
        NodeVmModule *module = node_vm_module(graph.modules[i]);
        if (module->status == NODE_VM_UNLINKED && node_vm_definition(graph.modules[i])->status >= JS_MODULE_STATUS_LINKED)
            module->status = NODE_VM_LINKED;
        is_linked = node_vm_make_exported_namespaces(ctx, graph.modules[i]);
    }
    if (!is_linked && has_begun && !JSC__JSGlobalObject__hasPendingTerminationException(ctx)) {
        JSValue error = JS_GetException(ctx);
        lk_error_ensure_stack(realm, error);
        for (size_t i = 0; i < graph.length; i++)
            if (node_vm_definition(graph.modules[i])->status == JS_MODULE_STATUS_UNLINKED && !node_vm_module_compile(ctx, graph.modules[i]))
                JSGlobalObject__clearExceptionExceptTermination(ctx);
        JS_Throw(ctx, error);
    }
    node_vm_graph_free(&graph);
    return is_linked;
}

/// Runs the steps of a synthetic module.
static int node_vm_run_steps(JSContext *ctx, JSModuleDef *definition)
{
    LkInstance *instance = node_vm_module_of(ctx->rt, WriteBarrier_get(&definition->private_value));
    JSRuntime *rt = ctx->rt;
    JSValue previous = JS_GetAsyncContext(rt);
    JS_SetAsyncContext(rt, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_ASYNC_CONTEXT))));
    JSValue result = JS_Call(ctx, WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_STEPS)), WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_WRAPPER)), 0, NULL);
    JS_SetAsyncContext(rt, previous);
    JS_FreeValue(ctx, result);
    return JS_IsException(result) ? -1 : 0;
}

/// Lets go of a module that ended after its `evaluate()` returned.
static JSValue node_vm_module_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    LkInstance *instance = node_vm_module_of(ctx->rt, data[0]);
    NodeVmRealm *realm = node_vm_realm(node_vm_module_realm(ctx, instance));
    node_vm_reconcile(ctx, instance);
    JS_FreeValue(ctx, js_map_delete(ctx, WriteBarrier_get(&realm->waiting), 1, data, MAGIC_SET));
    return JS_UNDEFINED;
}

/// The engine only knows the definition of a module that waits, so the realm keeps the module until it ends.
static bool node_vm_keep_while_waiting(JSContext *ctx, LkInstance *instance, JSValueConst promise)
{
    JSContext *owner = node_vm_module_realm(ctx, instance);
    NodeVmRealm *realm = node_vm_realm(owner);
    if (JS_IsUndefined(WriteBarrier_get(&realm->waiting))) {
        JSValue waiting = js_map_constructor(owner, JS_UNDEFINED, 0, NULL, MAGIC_SET);
        if (JS_IsException(waiting))
            return false;
        WriteBarrier_setOwned(ctx->rt, &realm->waiting, lk_context_host(owner), waiting);
    }
    JSValue wrapper = lk_instance_wrapper(instance);
    JSValue added = js_map_set(owner, WriteBarrier_get(&realm->waiting), 1, vc(&wrapper), MAGIC_SET);
    JSValue handler = JS_NewCFunctionData(owner, node_vm_module_settled, 1, 0, 1, vc(&wrapper));
    JSValueConst handlers[] = { handler, handler };
    JSValueConst nowhere[] = { JS_UNDEFINED, JS_UNDEFINED };
    bool was_handled = js_fields(JS_VALUE_GET_OBJ(promise), promise).is_handled;
    bool waits = !JS_IsException(added) && !JS_IsException(handler) && perform_promise_then(owner, promise, handlers, nowhere) >= 0;
    js_fields(JS_VALUE_GET_OBJ(promise), promise).is_handled = was_handled;
    JS_FreeValue(ctx, added);
    JS_FreeValue(ctx, handler);
    JS_FreeValue(ctx, wrapper);
    return waits;
}

static LkValue node_vm_module_fail(JSContext *ctx, LkInstance *instance)
{
    if (JSC__JSGlobalObject__hasPendingTerminationException(ctx))
        return LK_EMPTY;
    JSValue error = JS_GetException(ctx);
    node_vm_module(instance)->status = NODE_VM_ERRORED;
    node_vm_module_put(ctx, instance, NODE_VM_MODULE_ERROR, js_dup(error));
    JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// Marks the modules that are about to run.
static bool node_vm_prepare(JSContext *ctx, LkInstance *instance)
{
    NodeVmModule *module = node_vm_module(instance);
    if (module->status != NODE_VM_LINKED)
        return true;
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return false;
    }
    module->status = NODE_VM_EVALUATING;
    JSValueConst list = WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_DEPENDENCIES));
    uint32_t length = node_vm_list_length(list);
    bool is_ready = true;
    for (uint32_t i = 0; is_ready && i < length; i++)
        is_ready = node_vm_prepare(ctx, node_vm_module_of(ctx->rt, js_elements_as_values(JS_VALUE_GET_OBJ(list))[i]));
    return is_ready;
}

typedef struct NodeVmSuspended {
    JSModuleDef *definition;
    JSModuleDef *cycle_root;
} NodeVmSuspended;

/// Evaluates a linked graph and gives the promise of its root. A module of it that is running already, further down on the
/// stack, counts as done for the engine meanwhile. One that failed before the engine ran it fails the whole graph.
static JSValue node_vm_evaluate_graph(JSContext *ctx, LkInstance *root)
{
    JSContext *realm = node_vm_module_realm(ctx, root);
    NodeVmGraph graph;
    if (!node_vm_graph_walk(ctx, root, &graph))
        return JS_EXCEPTION;
    NodeVmSuspended *suspended = js_malloc(ctx, sizeof(*suspended) * graph.length);
    size_t suspended_length = 0;
    bool is_ready = suspended && node_vm_prepare(ctx, root);
    for (size_t i = 0; is_ready && i < graph.length; i++) {
        JSModuleDef *definition = node_vm_definition(graph.modules[i]);
        if (definition->status == JS_MODULE_STATUS_EVALUATING)
            suspended[suspended_length++] = (NodeVmSuspended){ definition, definition->cycle_root };
    }
    JSValue promise = JS_EXCEPTION;
    if (is_ready) {
        for (size_t i = 0; i < suspended_length; i++) {
            suspended[i].definition->status = JS_MODULE_STATUS_EVALUATED;
            suspended[i].definition->cycle_root = suspended[i].definition;
        }
        promise = js_evaluate_module(realm, node_vm_definition(root));
        for (size_t i = 0; i < suspended_length; i++) {
            suspended[i].definition->status = JS_MODULE_STATUS_EVALUATING;
            suspended[i].definition->cycle_root = suspended[i].cycle_root;
        }
    }
    for (size_t i = 0; i < graph.length; i++) {
        NodeVmModule *module = node_vm_module(graph.modules[i]);
        if (module->status == NODE_VM_EVALUATING && node_vm_definition(graph.modules[i])->status == JS_MODULE_STATUS_LINKED)
            module->status = NODE_VM_LINKED;
        node_vm_reconcile(ctx, graph.modules[i]);
    }
    js_free(ctx, suspended);
    node_vm_graph_free(&graph);
    return promise;
}

/// The promise of a context with its own queue would run what the caller hangs on it in that queue, so a settled one is
/// replaced by one of the caller.
static JSValue node_vm_promise_for_caller(JSContext *ctx, JSValue promise)
{
    JSPromiseStateEnum state = JS_PromiseState(ctx, promise);
    if (state == JS_PROMISE_PENDING)
        return promise;
    JSValue result = JS_PromiseResult(ctx, promise);
    js_promise_set_handled(ctx, promise);
    JS_FreeValue(ctx, promise);
    JSValue copy = JS_NewSettledPromise(ctx, state == JS_PROMISE_REJECTED, result);
    JS_FreeValue(ctx, result);
    return copy;
}

static LkValue node_vm_module_evaluate(JSContext *ctx, LkInstance *instance, const NodeVmOptions *options)
{
    NodeVmModule *module = node_vm_module(instance);
    JSContext *realm = node_vm_module_realm(ctx, instance);
    bool has_own_queue = node_vm_realm(realm)->has_own_queue;
    node_vm_reconcile(ctx, instance);
    if (module->status == NODE_VM_ERRORED) {
        JS_Throw(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_ERROR))));
        return LK_EMPTY;
    }
    if (module->status != NODE_VM_LINKED && module->status != NODE_VM_EVALUATED)
        return node_vm_throw_status(ctx, "Module must be linked, evaluated or errored before evaluating");
    bool is_again = module->status == NODE_VM_EVALUATED;
    if (is_again && !has_own_queue)
        return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_RESULT))));
    node_vm_hook(realm);
    NodeVmRun run;
    node_vm_run_begin(ctx->rt, &run, options);
    LkValue result = is_again ? LK_UNDEFINED : node_vm_returned(ctx, node_vm_evaluate_graph(ctx, instance));
    if (result != LK_EMPTY && has_own_queue) {
        node_vm_run_own_jobs(realm);
        if (JS_HasException(ctx))
            result = LK_EMPTY;
    }
    if (node_vm_run_finish(ctx, &run))
        result = LK_EMPTY;
    if (result == LK_EMPTY) {
        JSValueConst abandoned = WriteBarrier_get(&node_vm_definition(instance)->promise);
        if (JS_IsPromise(abandoned))
            js_promise_set_handled(ctx, abandoned);
        return node_vm_module_fail(ctx, instance);
    }
    if (is_again)
        return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_RESULT))));
    node_vm_reconcile(ctx, instance);
    JSValueConst promise = lk_decode(result);
    if (module->status == NODE_VM_ERRORED) {
        js_promise_set_handled(ctx, promise);
        JS_Throw(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_ERROR))));
        return LK_EMPTY;
    }
    if (module->status == NODE_VM_EVALUATING && !node_vm_keep_while_waiting(ctx, instance, promise))
        return LK_EMPTY;
    if (has_own_queue)
        result = node_vm_returned(ctx, node_vm_promise_for_caller(ctx, lk_dup(result)));
    if (result != LK_EMPTY)
        node_vm_module_put(ctx, instance, NODE_VM_MODULE_RESULT, lk_dup(result));
    return result;
}

static LkInstance *node_vm_this_module(JSContext *ctx, const LkCallFrame *frame, const char *message)
{
    LkInstance *instance = node_vm_module_of(ctx->rt, lk_decode(frame->this_value));
    if (!instance)
        JS_ThrowTypeError(ctx, "This function must be called on a %s", message);
    return instance;
}

#define NODE_VM_THIS_MODULE(instance)                                                                               \
    LkInstance *instance = node_vm_this_module(ctx, frame, "SourceTextModule or SyntheticModule");                  \
    if (!instance)                                                                                                  \
        return LK_EMPTY;

static LkInstance *node_vm_this_source_module(JSContext *ctx, const LkCallFrame *frame, bool is_synthetic)
{
    const char *name = is_synthetic ? "SyntheticModule" : "SourceTextModule";
    LkInstance *instance = node_vm_this_module(ctx, frame, name);
    if (!instance || node_vm_module(instance)->is_synthetic == is_synthetic)
        return instance;
    JS_ThrowTypeError(ctx, "This function must be called on a %s", name);
    return NULL;
}

static LkValue node_vm_module_identifier(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_IDENTIFIER))));
}

static LkValue node_vm_module_status_code(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    node_vm_reconcile(ctx, instance);
    return lk_peek(js_int32(node_vm_module(instance)->status));
}

static LkValue node_vm_module_status(JSContext *ctx, LkCallFrame *frame)
{
    static const char *const names[] = { "unlinked", "linking", "linked", "evaluating", "evaluated", "errored" };
    NODE_VM_THIS_MODULE(instance)
    node_vm_reconcile(ctx, instance);
    return node_vm_text(ctx, names[node_vm_module(instance)->status]);
}

static LkValue node_vm_module_namespace(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    if (node_vm_definition(instance)->status < JS_MODULE_STATUS_LINKED)
        return node_vm_throw_status(ctx, "Module status must not be unlinked or linking");
    LkValue namespace = node_vm_returned(ctx, JS_GetModuleNamespace(node_vm_module_realm(ctx, instance), node_vm_definition(instance)));
    return namespace != LK_EMPTY && node_vm_keep_with_namespace(ctx, instance) ? namespace : LK_EMPTY;
}

static LkValue node_vm_module_error(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    node_vm_reconcile(ctx, instance);
    if (node_vm_module(instance)->status != NODE_VM_ERRORED)
        return node_vm_throw_status(ctx, "Module status must be errored");
    return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_ERROR))));
}

static LkValue node_vm_module_instantiate(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    NodeVmModule *module = node_vm_module(instance);
    if (module->is_synthetic) {
        if (module->status >= NODE_VM_LINKED)
            return node_vm_throw_status(ctx, "Cannot reinstantiate a SyntheticModule");
        JSContext *realm = node_vm_module_realm(ctx, instance);
        JSModuleDef *definition = node_vm_definition(instance);
        if (js_create_module_function(realm, definition) < 0 || js_link_module(realm, definition) < 0)
            return LK_EMPTY;
        module->status = NODE_VM_LINKED;
        return LK_UNDEFINED;
    }
    if (!module->is_link_called) {
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_LINK_FAILURE", "module is not linked"));
        return LK_EMPTY;
    }
    return node_vm_link_graph(ctx, instance) ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue node_vm_module_run(JSContext *ctx, LkCallFrame *frame)
{
    NodeVmOptions options;
    node_vm_options_init(&options);
    JSValueConst timeout = node_vm_argument(frame, 0);
    JSValueConst breaks = node_vm_argument(frame, 1);
    double milliseconds = 0;
    if (JS_IsNumber(timeout))
        JS_ToFloat64(ctx, &milliseconds, timeout);
    options.has_timeout = milliseconds >= 1 && milliseconds <= UINT32_MAX;
    options.timeout = options.has_timeout ? (int64_t)milliseconds : 0;
    options.breaks_on_sigint = JS_IsBool(breaks) && JS_VALUE_GET_BOOL(breaks);
    NODE_VM_THIS_MODULE(instance)
    if ((options.has_timeout || options.breaks_on_sigint) && Bun__isCodeGenerationFromStringsStrictByFlags())
        return node_vm_throw_value(ctx, options.has_timeout ? "options.timeout" : "options.breakOnSigint",
            options.has_timeout ? lk_own(ctx, JS_NewInt64(ctx, options.timeout)) : LK_TRUE,
            "cannot be used with --disallow-code-generation-from-strings=strict");
    return node_vm_module_evaluate(ctx, instance, &options);
}

/// The requests of a module, in the order of the source. Two of the same specifier and attributes are one.
static JSValue node_vm_module_new_requests(JSContext *ctx, const JSModuleDef *definition)
{
    JSValue list = JS_NewArray(ctx);
    for (int i = 0; !JS_IsException(list) && i < definition->req_module_entries_count; i++) {
        const JSReqModuleEntry *entry = &definition->req_module_entries[i];
        JSValue request = JS_NewObject(ctx);
        JSValue attributes = JS_NewObject(ctx);
        bool is_made = !JS_IsException(request) && !JS_IsException(attributes)
            && (!JS_IsObject(WriteBarrier_get(&entry->attributes)) || JS_CopyDataProperties(ctx, attributes, WriteBarrier_get(&entry->attributes), JS_UNDEFINED, true) >= 0)
            && node_vm_put(ctx, request, "specifier", JS_AtomToString(ctx, entry->module_name))
            && node_vm_put(ctx, request, "attributes", js_dup(attributes))
            && node_vm_put(ctx, request, "phase", JS_NewString(ctx, node_vm_phase_names[entry->phase]));
        JS_FreeValue(ctx, attributes);
        if (is_made)
            is_made = JS_DefinePropertyValueUint32(ctx, list, i, request, JS_PROP_C_W_E) >= 0;
        else
            JS_FreeValue(ctx, request);
        if (!is_made) {
            JS_FreeValue(ctx, list);
            return JS_EXCEPTION;
        }
    }
    return list;
}

static LkValue node_vm_module_requests(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_REQUESTS)))) {
        JSValue list = node_vm_module_new_requests(ctx, node_vm_definition(instance));
        if (JS_IsException(list))
            return LK_EMPTY;
        node_vm_module_put(ctx, instance, NODE_VM_MODULE_REQUESTS, list);
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_REQUESTS))));
}

static LkValue node_vm_module_link(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst specifiers = node_vm_argument(frame, 0);
    JSValueConst modules = node_vm_argument(frame, 1);
    if (!JS_IsArray(specifiers) || !JS_IsArray(modules)) {
        JS_ThrowTypeError(ctx, "Argument %s to Module.Module must be an instance of Array", JS_IsArray(specifiers) ? "2 ('moduleNatives')" : "1 ('specifiers')");
        return LK_EMPTY;
    }
    LkInstance *instance = node_vm_this_source_module(ctx, frame, false);
    if (!instance)
        return LK_EMPTY;
    uint32_t length, modules_length;
    if (js_get_length32(ctx, &length, specifiers) || js_get_length32(ctx, &modules_length, modules))
        return LK_EMPTY;
    if (length != modules_length)
        return node_vm_throw_value(ctx, "moduleNatives", lk_peek(modules), "must have the same length as \"specifiers\"");
    NodeVmModule *module = node_vm_module(instance);
    if (module->status != NODE_VM_UNLINKED)
        return node_vm_throw_status(ctx, "Module must be unlinked before linking");
    LkValue list = node_vm_returned(ctx, js_allocate_fast_array(ctx, length));
    for (uint32_t i = 0; list != LK_EMPTY && i < length; i++) {
        LkValue specifier = node_vm_returned(ctx, JS_GetPropertyUint32(ctx, specifiers, i));
        LkValue dependency = node_vm_returned(ctx, JS_GetPropertyUint32(ctx, modules, i));
        if (specifier == LK_EMPTY || dependency == LK_EMPTY)
            return LK_EMPTY;
        if (!JS_IsString(lk_decode(specifier))) {
            node_vm_throw_type(ctx, "specifiers", "Array<string>", lk_decode(specifier));
            return LK_EMPTY;
        }
        if (!node_vm_module_of(ctx->rt, lk_decode(dependency)))
            return node_vm_throw_with(ctx, LK_ERR_INVALID_THIS, "Module", LK_UNDEFINED, LK_UNDEFINED);
        js_element_set(ctx, JS_VALUE_GET_OBJ(lk_decode(list)), i, lk_dup(dependency));
    }
    if (list == LK_EMPTY)
        return LK_EMPTY;
    node_vm_module_put(ctx, instance, NODE_VM_MODULE_DEPENDENCIES, lk_dup(list));
    module->is_link_called = true;
    return LK_UNDEFINED;
}

/// The bytecode of a module is that of its function, which `import` and `export` do not change.
static LkValue node_vm_module_create_cached_data(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *instance = node_vm_this_source_module(ctx, frame, false);
    if (!instance)
        return LK_EMPTY;
    if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_CACHED_DATA)))) {
        LkInstance *code = lk_instance_of(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_CODE)), node_vm_runtime(ctx->rt)->code_class);
        size_t length;
        JSCode *function = node_vm_module_bytecode(node_vm_definition(instance));
        uint8_t *bytecode = node_vm_serialize(ctx, js_code_value(function), &length);
        JSValue buffer = bytecode ? node_vm_new_cached_data(ctx, bytecode, length, WriteBarrier_get(lk_slot(code, NODE_VM_CODE_TEXT)), NODE_VM_CACHE_OF_MODULE) : JS_EXCEPTION;
        js_free(ctx, bytecode);
        if (JS_IsException(buffer))
            return LK_EMPTY;
        node_vm_module_put(ctx, instance, NODE_VM_MODULE_CACHED_DATA, buffer);
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_CACHED_DATA))));
}

static void node_vm_throw_unknown_export(JSContext *ctx, JSValueConst name)
{
    const char *text = JS_ToCString(ctx, name);
    if (text)
        JS_ThrowReferenceError(ctx, "Export '%s' is not defined in module", text);
    JS_FreeCString(ctx, text);
}

static LkValue node_vm_module_set_export(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *instance = node_vm_this_source_module(ctx, frame, true);
    if (!instance)
        return LK_EMPTY;
    JSValueConst name = node_vm_argument(frame, 0);
    if (!JS_IsString(name)) {
        node_vm_throw_type(ctx, "name", "string", name);
        return LK_EMPTY;
    }
    if (node_vm_module(instance)->status < NODE_VM_LINKED)
        return node_vm_throw_status(ctx, "SyntheticModule must be linked before exports can be set");
    JSAtom atom = JS_ValueToAtom(ctx, name);
    JSBinding binding;
    bool is_known = atom != JS_ATOM_NULL && js_export_binding(ctx, node_vm_definition(instance), atom, &binding);
    if (is_known)
        js_binding_set(ctx, binding, js_dup(node_vm_argument(frame, 1)));
    else if (atom != JS_ATOM_NULL)
        node_vm_throw_unknown_export(ctx, name);
    JS_FreeAtom(ctx, atom);
    return is_known ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue node_vm_module_has_top_level_await(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *instance = node_vm_this_source_module(ctx, frame, false);
    return instance ? lk_bool(node_vm_definition(instance)->has_tla) : LK_EMPTY;
}

static LkValue node_vm_module_has_async_graph(JSContext *ctx, LkCallFrame *frame)
{
    NODE_VM_THIS_MODULE(instance)
    NodeVmGraph graph;
    if (!node_vm_graph_walk(ctx, instance, &graph))
        return LK_EMPTY;
    bool is_async = false;
    for (size_t i = 0; !is_async && i < graph.length; i++)
        is_async = node_vm_definition(graph.modules[i])->has_tla;
    node_vm_graph_free(&graph);
    return lk_bool(is_async);
}

static LkInstance *node_vm_new_module(JSContext *ctx, const LkCallFrame *frame, bool is_synthetic, LkValue *wrapper)
{
    NodeVmRuntime *state = node_vm_runtime(ctx->rt);
    NodeVmModule *native = calloc(1, sizeof(*native));
    if (!native) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    *wrapper = node_vm_returned(ctx, lk_instance_create(ctx, state->module_class, WriteBarrier_get(&node_vm_realm(ctx)->module_prototype), native));
    if (*wrapper == LK_EMPTY) {
        free(native);
        return NULL;
    }
    native->is_synthetic = is_synthetic;
    LkInstance *instance = node_vm_module_of(ctx->rt, lk_decode(*wrapper));
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_IDENTIFIER, js_dup(node_vm_argument(frame, 0)));
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_CONTEXT, js_dup(node_vm_argument(frame, 1)));
    return instance;
}

static LkValue node_vm_new_synthetic_module(JSContext *ctx, LkCallFrame *frame)
{
    LkValue wrapper;
    LkInstance *instance = node_vm_new_module(ctx, frame, true, &wrapper);
    if (!instance)
        return LK_EMPTY;
    JSValueConst names = node_vm_argument(frame, 2);
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_STEPS, js_dup(node_vm_argument(frame, 3)));
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_WRAPPER, js_dup(node_vm_argument(frame, 4)));
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_ASYNC_CONTEXT, JS_GetAsyncContext(ctx->rt));
    JSContext *realm = node_vm_module_realm(ctx, instance);
    JSAtom name = JS_ValueToAtom(ctx, node_vm_argument(frame, 0));
    JSModuleDef *definition = name == JS_ATOM_NULL ? NULL : js_new_module_def(realm, name);
    if (!definition)
        return LK_EMPTY;
    definition->init_func = node_vm_run_steps;
    definition->resolved = true;
    uint32_t length = 0;
    bool is_made = !js_get_length32(ctx, &length, names);
    for (uint32_t i = 0; is_made && i < length; i++) {
        JSValue text = JS_GetPropertyUint32(ctx, names, i);
        JSAtom export_name = JS_IsString(text) ? JS_ValueToAtom(ctx, text) : JS_ATOM_NULL;
        if (!JS_IsString(text) && !JS_IsException(text))
            JS_ThrowTypeError(ctx, "Argument 3 ('exportNames') to Module.Module must be an instance of string[]");
        JS_FreeValue(ctx, text);
        is_made = export_name != JS_ATOM_NULL && (find_export_entry(realm, definition, export_name) || add_export_entry2(realm, NULL, definition, JS_ATOM_NULL, export_name, JS_EXPORT_TYPE_LOCAL));
        JS_FreeAtom(ctx, export_name);
    }
    WriteBarrier_setOwned(ctx->rt, &definition->private_value, definition, lk_dup(wrapper));
    JSValue owner = node_vm_own_definition(realm, definition);
    if (JS_IsException(owner))
        return LK_EMPTY;
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_DEFINITION, owner);
    return is_made ? wrapper : LK_EMPTY;
}

static bool node_vm_module_offset(JSContext *ctx, JSValueConst value, const char *name, int *offset)
{
    double number;
    if (!JS_IsNumber(value)) {
        JS_ThrowTypeError(ctx, "Argument '%s' to Module.Module must be a number", name);
        return false;
    }
    JS_ToFloat64(ctx, &number, value);
    *offset = number >= INT32_MIN && number <= INT32_MAX ? (int)number : 0;
    return true;
}

static LkValue node_vm_new_source_module(JSContext *ctx, LkCallFrame *frame)
{
    LkValue wrapper;
    LkInstance *instance = node_vm_new_module(ctx, frame, false, &wrapper);
    if (!instance)
        return LK_EMPTY;
    NodeVmModule *module = node_vm_module(instance);
    JSValueConst text = node_vm_argument(frame, 2);
    JSValueConst cached_data = node_vm_argument(frame, 5);
    if (!node_vm_module_offset(ctx, node_vm_argument(frame, 3), "lineOffset", &module->line_offset)
        || !node_vm_module_offset(ctx, node_vm_argument(frame, 4), "columnOffset", &module->column_offset))
        return LK_EMPTY;
    if (!JS_IsUndefined(cached_data) && !node_vm_check_cached_data(ctx, cached_data))
        return LK_EMPTY;
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_INITIALIZE_META, js_dup(node_vm_argument(frame, 6)));
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_WRAPPER, js_dup(node_vm_argument(frame, 7)));
    JSValue holder = node_vm_new_code(ctx, node_vm_argument(frame, 8), text, node_vm_argument(frame, 0), 0, 0);
    if (JS_IsException(holder))
        return LK_EMPTY;
    lk_instance_set_slot(lk_runtime(ctx), instance, NODE_VM_MODULE_CODE, holder);
    node_vm_set_owner(ctx, holder, WriteBarrier_get(lk_slot(instance, NODE_VM_MODULE_WRAPPER)));
    lk_instance_set_slot(lk_runtime(ctx), lk_instance_of(holder, node_vm_runtime(ctx->rt)->code_class), NODE_VM_CODE_MODULE, lk_dup(wrapper));
    if (!node_vm_module_compile(ctx, instance))
        return LK_EMPTY;
    if (!JS_IsUndefined(cached_data) && !node_vm_accepts_cached_data(ctx, cached_data, text, NODE_VM_CACHE_OF_MODULE)) {
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_VM_MODULE_CACHED_DATA_REJECTED", "cachedData buffer was rejected"));
        return LK_EMPTY;
    }
    return wrapper;
}

/// Both kinds of modules: a text makes one from a source, a list of names a synthetic one.
static LkValue node_vm_module_construct(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst kind = node_vm_argument(frame, 2);
    if (!JS_IsString(node_vm_argument(frame, 0))) {
        JS_ThrowTypeError(ctx, "Argument 1 ('identifier') to Module.Module must be a string");
        return LK_EMPTY;
    }
    if (JS_IsString(kind))
        return node_vm_refuses_strings(ctx) ? LK_EMPTY : node_vm_new_source_module(ctx, frame);
    if (JS_IsArray(kind))
        return node_vm_new_synthetic_module(ctx, frame);
    JS_ThrowTypeError(ctx, "Argument 3 ('sourceText or syntheticExportNames') to Module.Module must be a string or array");
    return LK_EMPTY;
}

static bool node_vm_make_module_class(JSContext *ctx, NodeVmRealm *realm)
{
    static const NodeVmMember members[] = {
        { "getStatusCode", 0, node_vm_module_status_code },
        { "getStatus", 0, node_vm_module_status },
        { "getNamespace", 0, node_vm_module_namespace },
        { "getError", 0, node_vm_module_error },
        { "instantiate", 0, node_vm_module_instantiate },
        { "evaluate", 2, node_vm_module_run },
        { "getModuleRequests", 0, node_vm_module_requests },
        { "link", 2, node_vm_module_link },
        { "createCachedData", 0, node_vm_module_create_cached_data },
        { "setExport", 2, node_vm_module_set_export },
        { "createModuleRecord", 0, node_vm_module_requests },
        { "hasTopLevelAwait", 0, node_vm_module_has_top_level_await },
        { "hasAsyncGraph", 0, node_vm_module_has_async_graph },
    };
    static const NodeVmMember getters[] = { { "identifier", 0, node_vm_module_identifier, true } };
    WriteBarrier_setOwned(ctx->rt, &realm->module_prototype, lk_context_host(ctx), JS_NewObject(ctx));
    WriteBarrier_setOwned(ctx->rt, &realm->module_constructor, lk_context_host(ctx), lk_new_host_function(ctx, "Module", 1, node_vm_module_construct, true));
    return !JS_IsException(WriteBarrier_get(&realm->module_prototype)) && !JS_IsException(WriteBarrier_get(&realm->module_constructor))
        && node_vm_define_members(ctx, WriteBarrier_get(&realm->module_prototype), members, countof(members), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)
        && node_vm_define_members(ctx, WriteBarrier_get(&realm->module_prototype), getters, countof(getters), 0)
        && JS_DefinePropertyValue(ctx, WriteBarrier_get(&realm->module_constructor), JS_ATOM_prototype, js_dup(WriteBarrier_get(&realm->module_prototype)), 0) >= 0;
}

void Bun__NodeVM__setNewContextsHaveGC(bool value)
{
    atomic_store_explicit(&node_vm_new_contexts_have_gc, value, memory_order_relaxed);
}

LkValue jsFunctionSetNewContextsHaveGC(JSContext *ctx, LkCallFrame *frame)
{
    Bun__NodeVM__setNewContextsHaveGC(JS_ToBool(ctx, node_vm_argument(frame, 0)));
    return LK_UNDEFINED;
}

/// What src/js/node/vm.ts takes its functions from.
LkValue createNodeVMBinding(JSContext *ctx)
{
    static const NodeVmMember members[] = {
        { "createContext", 0, node_vm_create_context },
        { "isContext", 0, node_vm_is_context },
        { "compileFunction", 0, node_vm_compile_function },
    };
    NodeVmRealm *realm = node_vm_realm(ctx);
    node_vm_hook(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&realm->script_constructor))) {
        WriteBarrier_setOwned(ctx->rt, &realm->dont_contextify, lk_context_host(ctx), JS_NewSymbol(ctx, "vm_dont_contextify", false));
        WriteBarrier_setOwned(ctx->rt, &realm->use_default_loader, lk_context_host(ctx), JS_NewSymbol(ctx, "vm_use_main_context_default_loader", false));
        if (JS_IsException(WriteBarrier_get(&realm->dont_contextify)) || JS_IsException(WriteBarrier_get(&realm->use_default_loader)) || !node_vm_make_script_class(ctx, realm) || !node_vm_make_module_class(ctx, realm))
            return LK_EMPTY;
    }
    LkValue binding = node_vm_returned(ctx, JS_NewObject(ctx));
    if (binding == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst object = lk_decode(binding);
    bool is_made = node_vm_put(ctx, object, "Script", js_dup(WriteBarrier_get(&realm->script_constructor)))
        && node_vm_put(ctx, object, "Module", js_dup(WriteBarrier_get(&realm->module_constructor)))
        && node_vm_put(ctx, object, "kLinked", js_int32(NODE_VM_LINKED))
        && node_vm_put(ctx, object, "kEvaluated", js_int32(NODE_VM_EVALUATED))
        && node_vm_put(ctx, object, "kErrored", js_int32(NODE_VM_ERRORED))
        && node_vm_define_members(ctx, object, members, countof(members), JS_PROP_C_W_E)
        && node_vm_put(ctx, object, "DONT_CONTEXTIFY", js_dup(WriteBarrier_get(&realm->dont_contextify)))
        && node_vm_put(ctx, object, "USE_MAIN_CONTEXT_DEFAULT_LOADER", js_dup(WriteBarrier_get(&realm->use_default_loader)));
    return is_made ? binding : LK_EMPTY;
}
