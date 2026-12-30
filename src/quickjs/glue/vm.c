#include "../realm.h"
#include "../webassembly_memory.h"
#include "promise.h"

#ifdef _WIN32
#include <windows.h>
#define strcasecmp _stricmp
#else
#include <unistd.h>
#endif
#ifdef __linux__
#include <sched.h>
#include <sys/mman.h>
#endif

#define VM_CALLABLE (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_ENUMERABLE)
#define VM_HIDDEN (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE)
#define VM_CONTEXT_OF_MACROS INT32_MAX
#define VM_INVALID_CHARACTER_ERROR 3
#define VM_CONSOLE_ARGUMENTS 255
#define VM_CYCLE_MINIMUM (8u << 20)
#define VM_CYCLE_MINIMUM_SMALL (1u << 20)
#define VM_MOST_PATIENCE 6
#define VM_SMALL_COLLECTIONS 8
#define VM_ROOM_FOR_YOUNG (512u << 10)
#define VM_STACK_KEPT ((size_t)8 << 20)
#define VM_STACK_ABOVE_THE_MEASURED ((size_t)1 << 20)
#define VM_STACK_RESERVE_FOR_SANITIZER (512u << 10)
#ifdef _WIN32
#define VM_STACK_RESERVE (256u << 10)
#else
#define VM_STACK_RESERVE (128u << 10)
#endif

typedef struct VmText {
    const char *characters;
    size_t length;
} VmText;

void *Bun__getVM(void);
void Bun__setDefaultGlobalObject(JSContext *ctx);
void Bun__StackCheck__initialize(void);
void *Bun__StackCheck__getMaxStack(void);
void Bun__reportError(JSContext *ctx, LkValue error);
size_t Bun__gc(void *bun_vm, bool sync);
void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected);
extern const char *Bun__userAgent;
extern bool isBunTest;

void Bun__Bindgen__DomContextNative__ref(const void *context);
void Bun__Bindgen__DomContextNative__deref(const void *context);
const void *Bun__Bindgen__DomContextNative__createForRealm(JSContext *ctx, uint32_t identifier);
uint32_t Bun__Bindgen__DomContextNative__giveUpIdentifier(const void *context);
void Bun__Bindgen__DomContextNative__markTerminating(const void *context);
void Bun__Bindgen__DomContextNative__prepareForDestruction(JSContext *ctx, const void *context);
void Lokma__WebView__retireForTestIsolation(JSContext *ctx);
void Bun__Bindgen__DomContextNative__globalObjectDestroyed(const void *context);

LK_JS_CALL LkValue Bun__Bindgen__GlobalScopeMemberFunction__onmessage(JSContext *ctx);
LK_JS_CALL LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnmessage(JSContext *ctx, LkValue value);
LK_JS_CALL LkValue Bun__Bindgen__GlobalScopeMemberFunction__onerror(JSContext *ctx);
LK_JS_CALL LkValue Bun__Bindgen__GlobalScopeMemberFunction__setOnerror(JSContext *ctx, LkValue value);
LK_JS_CALL LkValue Bun__Bindgen__PerformanceMemberFunction__createForRealm(JSContext *ctx);
LK_JS_CALL LkValue Bun__Bindgen__DOMExceptionMemberFunction__createWithCode(JSContext *ctx, uint8_t code, LkValue message);

LK_JS_CALL void Bun__ConsoleObject__messageWithTypeAndLevel(uint32_t type, uint32_t level, JSContext *ctx, const LkValue *values, size_t count);
LK_JS_CALL void Bun__ConsoleObject__count(JSContext *ctx, const BunString *label);
LK_JS_CALL void Bun__ConsoleObject__countReset(JSContext *ctx, const BunString *label);
LK_JS_CALL void Bun__ConsoleObject__time(const BunString *label);
LK_JS_CALL void Bun__ConsoleObject__timeLog(JSContext *ctx, const BunString *label, const LkValue *values, size_t count);
LK_JS_CALL void Bun__ConsoleObject__timeEnd(JSContext *ctx, const BunString *label);
LK_JS_CALL void Bun__ConsoleObject__takeHeapSnapshot(JSContext *ctx);

void JSC__VM__notifyNeedTermination(JSRuntime *rt);
void lk_error_install(JSContext *ctx);
void lk_error_keep_tail_frames(void);
void lk_atomics_install(JSRuntime *rt);

bool json_install(JSContext *ctx);
bool lk_language_define_keyed_promises(JSContext *ctx);
bool collation_install(JSContext *ctx);
bool intl_format_install(JSContext *ctx);

void lk_module_install(JSContext *ctx);
void lk_node_vm_name_sources(JSContext *ctx);
void lk_module_clear(JSContext *ctx);
void lk_module_let_go_of_old(JSContext *ctx);

JSValue lk_module_require_map(JSContext *ctx);
bool lk_module_define_repl_scope(JSContext *ctx, JSValueConst filename, JSValueConst dirname);

bool lk_builtins_init(JSContext *ctx);
LkValue lk_builtins_natives(JSContext *ctx);
int32_t lk_builtin_module_id(const char *name, size_t length);
LkValue lk_builtin_module(JSContext *ctx, uint32_t id);
LkValue lk_builtin_function(JSContext *ctx, const char *name);

void lk_plugins_clear(JSContext *ctx);
void lk_napi_move_environments(JSContext *to, JSContext *from);
void lk_process_share_env(JSContext *to, JSContext *from);
const void *lk_module_graph_context(JSContext *ctx);
bool lk_buffer_is_inspect_function(LkValue value);
size_t lk_instance_memory(const JSObject *object);
void lk_profiler_sample_from_start(JSContext *ctx, const char *directory, uint32_t interval_us);

bool publishConsoleCall(JSContext *ctx, uint32_t *type, uint32_t level, const LkValue *values, size_t count, LkValue *printed, size_t *printed_count);

LkValue createBunObject(JSContext *ctx);
LkValue createProcessObject(JSContext *ctx);
LkValue ProcessBindingConstants__create(JSContext *ctx);
LkValue CryptoObject__create(JSContext *ctx);
LkValue Lokma__throwForPart(JSContext *ctx, const char *part, const char *keep);
LkValue createJSDOMFileConstructor(JSContext *ctx);
uint32_t Bun__Bindgen__DomContextNative__generateIdentifier(void);
JSContext *lk_node_vm_create_shadow(JSContext *from);

/// The table of `globalThis`: what ZigGlobalObject.lut.txt lists, in its order. Each entry names the function of another
/// unit by the last part of its name in C++. `$natives` has the same entries, and what only the built-in modules read.
///
/// `F(name, length, function)` is a function, `S(name, length, function)` one of this file, `V(name, flags, create)` a
/// value, `A(name, flags, create)` one that another entry or this file declares, `O(name, flags, object)` an object of
/// the realm, `C(name, flags)` the class that bindgen gives with `get<name>Constructor`.
#define VM_GLOBALS(F, S, V, A, O, C)                                           \
    F(addEventListener, 2, bindgen_GlobalScope_jsAddEventListener)             \
    F(alert, 1, bindgen_Prompt_jsAlert)                                        \
    F(atob, 1, bindgen_TextObject_jsAtob)                                      \
    S(btoa, 1, vm_btoa)                                                        \
    F(clearImmediate, 1, functionClearImmediate)                               \
    F(clearInterval, 1, functionClearInterval)                                 \
    F(clearTimeout, 1, functionClearTimeout)                                   \
    F(confirm, 1, bindgen_Prompt_jsConfirm)                                    \
    F(dispatchEvent, 1, bindgen_GlobalScope_jsDispatchEvent)                   \
    V(fetch, VM_CALLABLE, constructBunFetchObject)                             \
    F(postMessage, 1, bindgen_Worker_jsPostMessage)                            \
    F(prompt, 1, bindgen_Prompt_jsPrompt)                                      \
    S(queueMicrotask, 1, vm_queue_microtask)                                   \
    F(removeEventListener, 2, bindgen_GlobalScope_jsRemoveEventListener)       \
    S(reportError, 1, vm_report_error)                                         \
    V(setImmediate, VM_CALLABLE, createSetImmediateFunction)                   \
    V(setInterval, VM_CALLABLE, createSetIntervalFunction)                     \
    V(setTimeout, VM_CALLABLE, createSetTimeoutFunction)                       \
    F(structuredClone, 2, bindgen_StructuredClone_jsStructuredClone)           \
    A(global, VM_CALLABLE, vm_global_this)                                     \
    O(Bun, JS_PROP_ENUMERABLE, LK_REALM_BUN)                                   \
    O(File, VM_CALLABLE, LK_REALM_FILE)                                        \
    O(crypto, VM_CALLABLE, LK_REALM_CRYPTO)                                    \
    O(navigator, VM_CALLABLE, LK_REALM_NAVIGATOR)                              \
    O(performance, VM_CALLABLE, LK_REALM_PERFORMANCE)                          \
    O(process, VM_CALLABLE, LK_REALM_PROCESS)                                  \
    C(Blob, VM_CALLABLE)                                                       \
    C(Buffer, VM_CALLABLE)                                                     \
    A(BuildError, VM_CALLABLE, getBuildMessageConstructor)                     \
    C(BuildMessage, VM_CALLABLE)                                               \
    C(Crypto, VM_CALLABLE)                                                     \
    C(HTMLRewriter, VM_CALLABLE)                                               \
    C(Request, VM_CALLABLE)                                                    \
    A(ResolveError, VM_CALLABLE, getResolveMessageConstructor)                 \
    C(ResolveMessage, VM_CALLABLE)                                             \
    C(Response, VM_CALLABLE)                                                   \
    C(TextDecoder, VM_CALLABLE)                                                \
    C(AbortController, VM_CALLABLE)                                            \
    C(AbortSignal, VM_CALLABLE)                                                \
    C(BroadcastChannel, VM_CALLABLE)                                           \
    C(ByteLengthQueuingStrategy, VM_HIDDEN)                                    \
    C(CloseEvent, VM_CALLABLE)                                                 \
    C(CompressionStream, VM_CALLABLE)                                          \
    C(CountQueuingStrategy, VM_HIDDEN)                                         \
    C(CryptoKey, VM_CALLABLE)                                                  \
    C(CustomEvent, VM_CALLABLE)                                                \
    C(DecompressionStream, VM_CALLABLE)                                        \
    C(DOMException, VM_CALLABLE)                                               \
    C(ErrorEvent, VM_CALLABLE)                                                 \
    C(Event, VM_CALLABLE)                                                      \
    C(EventTarget, VM_CALLABLE)                                                \
    C(FormData, VM_CALLABLE)                                                   \
    C(Headers, VM_CALLABLE)                                                    \
    C(MessageChannel, VM_CALLABLE)                                             \
    C(MessageEvent, VM_CALLABLE)                                               \
    C(MessagePort, VM_CALLABLE)                                                \
    C(Performance, VM_CALLABLE)                                                \
    C(PerformanceEntry, VM_CALLABLE)                                           \
    C(PerformanceMark, VM_CALLABLE)                                            \
    C(PerformanceMeasure, VM_CALLABLE)                                         \
    C(PerformanceObserver, VM_CALLABLE)                                        \
    C(PerformanceObserverEntryList, VM_CALLABLE)                               \
    C(PerformanceResourceTiming, VM_CALLABLE)                                  \
    C(PerformanceServerTiming, VM_CALLABLE)                                    \
    C(PerformanceTiming, VM_CALLABLE)                                          \
    C(ReadableByteStreamController, VM_HIDDEN)                                 \
    C(ReadableStream, VM_HIDDEN)                                               \
    C(ReadableStreamBYOBReader, VM_HIDDEN)                                     \
    C(ReadableStreamBYOBRequest, VM_HIDDEN)                                    \
    C(ReadableStreamDefaultController, VM_HIDDEN)                              \
    C(ReadableStreamDefaultReader, VM_HIDDEN)                                  \
    C(SubtleCrypto, VM_CALLABLE)                                               \
    C(TextDecoderStream, VM_CALLABLE)                                          \
    C(TextEncoder, VM_CALLABLE)                                                \
    C(TextEncoderStream, VM_CALLABLE)                                          \
    C(TransformStream, VM_HIDDEN)                                              \
    C(TransformStreamDefaultController, VM_HIDDEN)                             \
    C(URL, VM_HIDDEN)                                                          \
    C(URLPattern, VM_CALLABLE)                                                 \
    C(URLSearchParams, VM_HIDDEN)                                              \
    C(WebSocket, VM_CALLABLE)                                                  \
    C(Worker, VM_CALLABLE)                                                     \
    C(WritableStream, VM_HIDDEN)                                               \
    C(WritableStreamDefaultController, VM_HIDDEN)                              \
    C(WritableStreamDefaultWriter, VM_HIDDEN)

static LkValue vm_btoa(JSContext *ctx, LkCallFrame *frame);
static LkValue vm_queue_microtask(JSContext *ctx, LkCallFrame *frame);
static LkValue vm_report_error(JSContext *ctx, LkCallFrame *frame);
static LkValue vm_global_this(JSContext *ctx);

#define F(name, length, function) LkValue function(JSContext *ctx, LkCallFrame *frame);
#define S(name, length, function)
#define V(name, flags, create) LkValue create(JSContext *ctx);
#define A(name, flags, create)
#define O(name, flags, object)
#define C(name, flags) LkValue get##name##Constructor(JSContext *ctx);
VM_GLOBALS(F, S, V, A, O, C)
#undef F
#undef S
#undef V
#undef A
#undef O
#undef C

#define F(name, arity, call) { #name, LK_LAZY_FUNCTION, VM_CALLABLE, arity, .function = call },
#define V(name, flags, create) { #name, LK_LAZY_VALUE, flags, 0, .value = create },
#define O(name, flags, which) { #name, LK_LAZY_OBJECT, flags, 0, .object = which },
#define C(name, flags) V(name, flags, get##name##Constructor)
static const LkLazyProperty vm_globals[] = { VM_GLOBALS(F, F, V, V, O, C) };
#undef F
#undef V
#undef O
#undef C

#define L(name, setter) { #name, LK_LAZY_LIVE, VM_CALLABLE, 0, .live = { Bun__Bindgen__GlobalScopeMemberFunction__##name, Bun__Bindgen__GlobalScopeMemberFunction__##setter } }
static const LkLazyProperty vm_more_globals[] = {
    { "Temporal", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = lk_temporal_object },
    { "ShadowRealm", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = lk_shadow_realm_constructor },
    { "console", LK_LAZY_OBJECT, VM_HIDDEN, 0, .object = LK_REALM_CONSOLE },
    L(onmessage, setOnmessage),
    L(onerror, setOnerror),
};
#undef L

/// Defines `WebAssembly`, whose object is made when a script reads it.
bool lk_wasm_define(JSContext *ctx)
{
    static const LkLazyProperty webassembly = { "WebAssembly", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = Bun__WebAssembly__object };
    return lk_wasm_is_off() || lk_lazy_define(ctx, ctx->global_obj, &webassembly, 1) >= 0;
}

bool lk_intl_define(JSContext *ctx)
{
    static const LkLazyProperty intl = { "Intl", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = lk_intl_object };
    return lk_lazy_define(ctx, ctx->global_obj, &intl, 1) >= 0;
}

/// Options of the process: `BUN_JSC_*` is read once, before the first engine instance is made.
static _Atomic size_t vm_option_stack_usage;
static _Atomic bool vm_option_keeps_garbage;
static _Atomic bool vm_option_without_temporal;
static _Atomic bool vm_option_without_wasm;
static _Atomic bool vm_option_without_await_dictionary;
static _Atomic bool vm_option_samples;
static _Atomic uint32_t vm_option_sample_interval_us;
static char *vm_option_samples_directory;

bool lk_wasm_is_off(void)
{
    return vm_option_without_wasm;
}

bool Bun__Temporal__isDisabled(void)
{
    return vm_option_without_temporal;
}

typedef struct VmRuntime {
    bool ready;
    bool forbids_execution;
    bool is_for_eval;
    bool is_small;
    JSClassID holder_class;
    JSContext *realm;
    JSContext *lasting_realm;
    uint32_t locks;
    uint32_t last_serial;
    uint32_t patience;
    uint32_t small_collections;
    size_t used_after_collection;
    size_t used_at_collection;
    size_t allowance;
    size_t extra;
    size_t unowned;
    /// What the open requests of the servers hold, and how much of `extra` belongs to requests that have ended.
    size_t requests, ended;
    size_t threshold;
    JSValue kept_targets;
} VmRuntime;

typedef struct VmRealm {
    JSContext *ctx;
    const void *dom_context;
    bool is_bun;
    uint32_t serial;
    uint32_t derived_from;
    uint32_t reloads;
    JSValue global_scope;
    JSValue objects[LK_REALM_OBJECT_COUNT];
} VmRealm;

static void vm_let_go_of_targets(JSRuntime *rt, VmRuntime *vm)
{
    JSValue targets = vm->kept_targets;
    vm->kept_targets = JS_UNDEFINED;
    JS_FreeValueRT(rt, targets);
}

static void vm_runtime_release(JSRuntime *rt, void *opaque)
{
    VmRuntime *vm = opaque;
    if (vm->ready)
        vm_let_go_of_targets(rt, vm);
}

static const LkStateOps vm_runtime_ops = { .size = sizeof(VmRuntime), .release = vm_runtime_release };

static void vm_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    VmRealm *realm = opaque;
    if (!realm->ctx)
        return;
    JS_MarkValue(rt, realm->global_scope, mark);
    for (int i = 0; i < LK_REALM_OBJECT_COUNT; i++)
        JS_MarkValue(rt, realm->objects[i], mark);
}

static void vm_realm_release(JSRuntime *rt, void *opaque)
{
    VmRealm *realm = opaque;
    if (!realm->ctx)
        return;
    JSValue scope = realm->global_scope;
    realm->global_scope = JS_UNDEFINED;
    JS_FreeValueRT(rt, scope);
    for (int i = 0; i < LK_REALM_OBJECT_COUNT; i++) {
        JSValue object = realm->objects[i];
        realm->objects[i] = JS_UNDEFINED;
        JS_FreeValueRT(rt, object);
    }
}

static void vm_realm_destroy(JSRuntime *rt, void *opaque)
{
    VmRealm *realm = opaque;
    if (!realm->dom_context)
        return;
    Bun__Bindgen__DomContextNative__globalObjectDestroyed(realm->dom_context);
    Bun__Bindgen__DomContextNative__deref(realm->dom_context);
}

static const LkStateOps vm_realm_ops = {
    .size = sizeof(VmRealm),
    .mark = vm_realm_mark,
    .release = vm_realm_release,
    .destroy = vm_realm_destroy,
};

typedef enum VmSlotState {
    VM_SLOT_GONE,
    VM_SLOT_WAITING,
    VM_SLOT_MAKING,
    VM_SLOT_MADE,
    VM_SLOT_LIVE,
} VmSlotState;

/// An accessor has JS_PROP_GETSET in `flags` and its getter in `value`. Both functions are `undefined` until it is
/// VM_SLOT_MADE.
typedef struct VmSlot {
    JSAtom name;
    uint8_t state;
    uint8_t flags;
    const LkLazyProperty *property;
    JSValue value;
    JSValue setter;
} VmSlot;

/// The lazy properties of an object, which has the class `holder_class` for them.
typedef struct VmHolder {
    JSContext *realm;
    VmSlot *slots;
    uint32_t count;
    uint16_t *index;
    uint32_t index_bits;
} VmHolder;

static VmHolder *vm_holder(JSRuntime *rt, JSValueConst object)
{
    return JS_GetOpaque(object, ((VmRuntime *)lk_runtime_state(rt, LK_UNIT_VM, &vm_runtime_ops))->holder_class);
}

static uint32_t vm_hash(const VmHolder *holder, JSAtom name)
{
    return (name * 0x9e3779b1u) >> (32 - holder->index_bits);
}

static VmSlot *vm_slot(VmHolder *holder, JSAtom name)
{
    uint32_t mask = (1u << holder->index_bits) - 1;
    for (uint32_t i = vm_hash(holder, name); holder->index[i]; i = (i + 1) & mask) {
        VmSlot *slot = &holder->slots[holder->index[i] - 1];
        if (slot->name == name && slot->state != VM_SLOT_GONE)
            return slot;
    }
    return NULL;
}

static int vm_holder_reserve(JSContext *ctx, VmHolder *holder, uint32_t more)
{
    uint32_t count = holder->count + more;
    if (count >= UINT16_MAX) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    VmSlot *slots = js_realloc(ctx, holder->slots, sizeof(VmSlot) * count);
    if (!slots)
        return -1;
    holder->slots = slots;
    JS_InvalidatePropertyCaches(ctx->rt);
    uint32_t bits = 4;
    while ((1u << bits) < count * 2)
        bits++;
    uint16_t *index = js_mallocz(ctx, sizeof(uint16_t) << bits);
    if (!index)
        return -1;
    js_free(ctx, holder->index);
    holder->index = index;
    holder->index_bits = bits;
    uint32_t mask = (1u << bits) - 1;
    for (uint32_t slot = 0; slot < holder->count; slot++) {
        uint32_t i = vm_hash(holder, holder->slots[slot].name);
        while (index[i])
            i = (i + 1) & mask;
        index[i] = slot + 1;
    }
    return 0;
}

static void vm_holder_append(VmHolder *holder, VmSlot slot)
{
    uint32_t mask = (1u << holder->index_bits) - 1;
    uint32_t i = vm_hash(holder, slot.name);
    while (holder->index[i])
        i = (i + 1) & mask;
    holder->slots[holder->count++] = slot;
    holder->index[i] = holder->count;
}

static void vm_slot_replace(JSContext *ctx, VmSlot *slot, JSValue value)
{
    JSValue previous = slot->value;
    slot->value = value;
    slot->state = VM_SLOT_MADE;
    JS_FreeValue(ctx, previous);
}

static JSValue vm_builtin_module(JSContext *ctx, const char *name)
{
    int32_t id = lk_builtin_module_id(name, strlen(name));
    if (id < 0)
        return JS_ThrowInternalError(ctx, "there is no built-in module %s", name);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue module = lk_dup(lk_builtin_module(ctx, id));
    lk_scope_close(runtime, mark);
    return module;
}

static JSValue vm_take(JSContext *ctx, LkValue (*create)(JSContext *ctx))
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue made = lk_dup(create(ctx));
    lk_scope_close(runtime, mark);
    return made;
}

static JSValue vm_take_builtin(JSContext *ctx, const char *name)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue function = lk_dup(lk_builtin_function(ctx, name));
    lk_scope_close(runtime, mark);
    return function;
}

static JSValue vm_take_live(JSContext *ctx, const LkLazyProperty *property)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue value = lk_dup(property->live.get(ctx));
    lk_scope_close(runtime, mark);
    return value;
}

static JSValue vm_make(JSContext *ctx, JSValueConst object, const LkLazyProperty *property)
{
    switch (property->kind) {
    case LK_LAZY_VALUE:
        return vm_take(ctx, property->value);
    case LK_LAZY_VALUE_OF_HOLDER: {
        LkRuntime *runtime = lk_runtime(ctx);
        size_t mark = lk_scope_open(runtime);
        JSValue made = lk_dup(property->value_of_holder(ctx, lk_peek(object)));
        lk_scope_close(runtime, mark);
        return made;
    }
    case LK_LAZY_FUNCTION:
        return lk_new_host_function(ctx, property->name, property->length, property->function, false);
    case LK_LAZY_OBJECT:
        return lk_realm_object(ctx, property->object);
    case LK_LAZY_BUILTIN_MODULE:
        return vm_builtin_module(ctx, property->text);
    case LK_LAZY_BUILTIN_FUNCTION:
        return vm_take_builtin(ctx, property->text);
    case LK_LAZY_UNNAMED_BUILTIN_FUNCTION: {
        JSValue function = vm_take_builtin(ctx, property->text);
        if (!JS_IsException(function)
            && JS_DefinePropertyValue(ctx, function, JS_ATOM_name, js_empty_string(JS_GetRuntime(ctx)), JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, function);
            return JS_EXCEPTION;
        }
        return function;
    }
    case LK_LAZY_TEXT:
        return JS_NewString(ctx, property->text);
    default:
        abort();
    }
}

/// The value of a slot, which the caller owns. 0: the property is gone, or it is what is being made right now.
static int vm_slot_read(JSContext *ctx, VmHolder *holder, JSValueConst object, VmSlot *slot, JSValue *value)
{
    uint32_t position = slot - holder->slots;
    if (slot->state == VM_SLOT_LIVE) {
        *value = vm_take_live(holder->realm, slot->property);
        return JS_IsException(*value) ? -1 : 1;
    }
    if (slot->state == VM_SLOT_WAITING) {
        slot->state = VM_SLOT_MAKING;
        JSValue made = vm_make(holder->realm, object, slot->property);
        slot = &holder->slots[position];
        bool is_wanted = slot->state == VM_SLOT_MAKING;
        if (JS_IsException(made)) {
            if (is_wanted)
                slot->state = VM_SLOT_WAITING;
            return -1;
        }
        if (is_wanted)
            vm_slot_replace(ctx, slot, made);
        else
            JS_FreeValue(ctx, made);
    }
    if (slot->state != VM_SLOT_MADE)
        return 0;
    *value = js_dup(slot->value);
    return 1;
}

/// For who lists an object: its names and flags, without making a value.
static int vm_lazy_flags(JSContext *ctx, int *flags, JSValueConst object, JSAtom name)
{
    VmSlot *slot = vm_slot(JS_VALUE_GET_OBJ(object)->u.opaque, name);
    if (!slot)
        return false;
    *flags = slot->flags;
    return true;
}

static JSValue *vm_lazy_value_slot(JSContext *ctx, JSValueConst object, JSAtom name)
{
    (void)ctx;
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    if (!holder)
        return NULL;
    VmSlot *slot = vm_slot(holder, name);
    if (!slot || slot->state != VM_SLOT_MADE || (slot->flags & JS_PROP_GETSET))
        return NULL;
    return &slot->value;
}

static JSValue vm_make_accessor(JSContext *ctx, const LkLazyProperty *property, bool is_setter)
{
    char name[64];
    snprintf(name, sizeof(name), "%s %s", is_setter ? "set" : "get", property->name);
    return lk_new_host_function(ctx, name, is_setter, is_setter ? property->accessor.set : property->accessor.get, false);
}

/// Makes the functions of an accessor, unless they are there.
static bool vm_slot_make_accessor(VmHolder *holder, VmSlot *slot)
{
    if (slot->state == VM_SLOT_MADE)
        return true;
    JSValue getter = vm_make_accessor(holder->realm, slot->property, false);
    JSValue setter = slot->property->accessor.set ? vm_make_accessor(holder->realm, slot->property, true) : JS_UNDEFINED;
    if (JS_IsException(getter) || JS_IsException(setter)) {
        JS_FreeValue(holder->realm, getter);
        JS_FreeValue(holder->realm, setter);
        return false;
    }
    slot->value = getter;
    slot->setter = setter;
    slot->state = VM_SLOT_MADE;
    return true;
}

static int vm_lazy_get_own(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    VmSlot *slot = vm_slot(holder, name);
    if (!slot)
        return false;
    if (!descriptor)
        return true;
    int flags = slot->flags;
    if (flags & JS_PROP_GETSET) {
        if (!vm_slot_make_accessor(holder, slot))
            return -1;
        *descriptor = (JSPropertyDescriptor){ .flags = flags, .getter = js_dup(slot->value), .setter = js_dup(slot->setter), .value = JS_UNDEFINED };
        return true;
    }
    JSValue value;
    int found = vm_slot_read(ctx, holder, object, slot, &value);
    if (found <= 0)
        return found;
    descriptor->flags = flags;
    descriptor->value = value;
    descriptor->getter = JS_UNDEFINED;
    descriptor->setter = JS_UNDEFINED;
    return true;
}

static int vm_lazy_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *length, JSValueConst object)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    JSPropertyEnum *list = js_mallocz(ctx, sizeof(JSPropertyEnum) * max_int(holder->count, 1));
    if (!list)
        return -1;
    uint32_t count = 0;
    for (uint32_t i = 0; i < holder->count; i++)
        if (holder->slots[i].state != VM_SLOT_GONE)
            list[count++].atom = JS_DupAtom(ctx, holder->slots[i].name);
    *names = list;
    *length = count;
    return 0;
}

static void vm_slot_remove(JSContext *ctx, VmSlot *slot)
{
    JSValue setter = slot->setter;
    slot->setter = JS_UNDEFINED;
    vm_slot_replace(ctx, slot, JS_UNDEFINED);
    slot->state = VM_SLOT_GONE;
    JS_InvalidatePropertyCaches(ctx->rt);
    JS_FreeValue(ctx, setter);
}

static int vm_lazy_delete(JSContext *ctx, JSValueConst object, JSAtom name)
{
    VmSlot *slot = vm_slot(JS_VALUE_GET_OBJ(object)->u.opaque, name);
    if (!slot)
        return true;
    if (!(slot->flags & JS_PROP_CONFIGURABLE))
        return false;
    vm_slot_remove(ctx, slot);
    return true;
}

static int vm_live_set(JSContext *ctx, const LkLazyProperty *property, JSValueConst value)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue result = property->live.set(ctx, lk_peek(value));
    lk_scope_close(runtime, mark);
    return result == LK_EMPTY && JS_HasException(ctx) ? -1 : 1;
}

static int vm_asked_attributes(int flags)
{
    return ((flags & JS_PROP_HAS_CONFIGURABLE) ? JS_PROP_CONFIGURABLE : 0)
        | ((flags & JS_PROP_HAS_WRITABLE) ? JS_PROP_WRITABLE : 0)
        | ((flags & JS_PROP_HAS_ENUMERABLE) ? JS_PROP_ENUMERABLE : 0);
}

static bool vm_keeps_attributes(int slot_flags, int flags)
{
    return !(flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) && ((slot_flags ^ flags) & vm_asked_attributes(flags)) == 0;
}

/// Whether the change is one that a property which is not configurable does not allow.
static bool vm_is_refused_when_fixed(int slot_flags, int flags)
{
    return (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET))
        || ((flags & JS_PROP_HAS_CONFIGURABLE) && (flags & JS_PROP_CONFIGURABLE))
        || ((flags & JS_PROP_HAS_ENUMERABLE) && ((slot_flags ^ flags) & JS_PROP_ENUMERABLE));
}

static JSObject *vm_function_or_null(JSValueConst function)
{
    return JS_IsUndefined(function) ? NULL : JS_VALUE_GET_OBJ(js_dup(function));
}

static int vm_slot_settle_accessor(JSContext *ctx, VmHolder *holder, JSValueConst object, VmSlot *slot)
{
    if (!vm_slot_make_accessor(holder, slot))
        return -1;
    JSProperty *property = add_property(ctx, JS_VALUE_GET_OBJ(object), slot->name, slot->flags);
    if (!property)
        return -1;
    property->u.getset.getter = vm_function_or_null(slot->value);
    property->u.getset.setter = vm_function_or_null(slot->setter);
    vm_slot_remove(ctx, slot);
    return 1;
}

/// A definition over an accessor that cannot be configured never moves it, whether the definition is taken or refused.
static int vm_slot_define_fixed_accessor(JSContext *ctx, VmHolder *holder, VmSlot *slot, JSValueConst getter, JSValueConst setter, int flags)
{
    bool is_same = !(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE)) && ((slot->flags ^ flags) & vm_asked_attributes(flags)) == 0;
    if (is_same && (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET))) {
        if (!vm_slot_make_accessor(holder, slot))
            return -1;
        is_same = (!(flags & JS_PROP_HAS_GET) || js_same_value(ctx, getter, slot->value))
            && (!(flags & JS_PROP_HAS_SET) || js_same_value(ctx, setter, slot->setter));
    }
    return is_same ? true : JS_ThrowTypeErrorOrFalse(ctx, flags, "property is not configurable");
}

/// Turns a slot into an ordinary property of the object.
static int vm_slot_settle(JSContext *ctx, VmHolder *holder, JSValueConst object, VmSlot *slot, int flags)
{
    if (slot->flags & JS_PROP_GETSET)
        return vm_slot_settle_accessor(ctx, holder, object, slot);
    uint32_t position = slot - holder->slots;
    JSValue value = JS_UNDEFINED;
    bool is_replaced = (slot->flags & JS_PROP_CONFIGURABLE) && (flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_GET | JS_PROP_HAS_SET));
    if (!is_replaced) {
        int found = vm_slot_read(ctx, holder, object, slot, &value);
        if (found <= 0)
            return found;
        slot = &holder->slots[position];
    }
    JSProperty *property = add_property(ctx, JS_VALUE_GET_OBJ(object), slot->name, slot->flags);
    if (!property) {
        JS_FreeValue(ctx, value);
        return -1;
    }
    property->u.value = value;
    vm_slot_remove(ctx, slot);
    return 1;
}

static int vm_lazy_define(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    VmSlot *slot = vm_slot(holder, name);
    if (slot) {
        if ((slot->flags & (JS_PROP_GETSET | JS_PROP_CONFIGURABLE)) == JS_PROP_GETSET)
            return vm_slot_define_fixed_accessor(ctx, holder, slot, getter, setter, flags);
        bool only_value = (flags & JS_PROP_HAS_VALUE) && vm_keeps_attributes(slot->flags, flags);
        if (only_value && slot->state == VM_SLOT_LIVE)
            return vm_live_set(holder->realm, slot->property, value);
        if (only_value && (slot->flags & JS_PROP_WRITABLE)) {
            vm_slot_replace(ctx, slot, js_dup(value));
            return true;
        }
        bool is_live = slot->state == VM_SLOT_LIVE;
        if (is_live && !(slot->flags & JS_PROP_CONFIGURABLE) && vm_is_refused_when_fixed(slot->flags, flags))
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "property is not configurable");
        bool stays = is_live ? !(flags & JS_PROP_HAS_WRITABLE) || (flags & JS_PROP_WRITABLE)
                             : slot->state == VM_SLOT_MAKING && (slot->flags & JS_PROP_CONFIGURABLE);
        if (stays && !(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_GET | JS_PROP_HAS_SET))) {
            int asked = vm_asked_attributes(flags);
            slot->flags = (slot->flags & ~asked) | (flags & asked);
            return true;
        }
        int settled = vm_slot_settle(ctx, holder, object, slot, flags);
        if (settled < 0)
            return -1;
        if (!settled)
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "property is not configurable");
    }
    return JS_DefineProperty(ctx, object, name, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
}

/// What an assignment does once no setter was found on the way: the receiver gets the value as its own property.
static int vm_set_on_receiver(JSContext *ctx, JSValueConst receiver, JSAtom name, JSValueConst value, int flags)
{
    if (!JS_IsObject(receiver))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "not an object");
    int own_flags;
    int found = JS_GetOwnPropertyFlagsInternal(ctx, &own_flags, JS_VALUE_GET_OBJ(receiver), name);
    if (found < 0)
        return -1;
    if (!found)
        return JS_DefineProperty(ctx, receiver, name, value, JS_UNDEFINED, JS_UNDEFINED,
            (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)) | JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE);
    if (own_flags & JS_PROP_GETSET)
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "setter is forbidden");
    if (!(own_flags & JS_PROP_WRITABLE))
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    return JS_DefineProperty(ctx, receiver, name, value, JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_VALUE | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)));
}

static int vm_lazy_set(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    VmSlot *slot = vm_slot(holder, name);
    if (!slot) {
        JSObject *parent = JS_VALUE_GET_OBJ(object)->shape->proto;
        if (!parent)
            return vm_set_on_receiver(ctx, receiver, name, value, flags);
        JSValue next = js_dup(JS_MKPTR(JS_TAG_OBJECT, parent));
        int result = JS_SetPropertyInternal2(ctx, next, name, js_dup(value), receiver, flags);
        JS_FreeValue(ctx, next);
        return result;
    }
    if (slot->flags & JS_PROP_GETSET) {
        if (!vm_slot_make_accessor(holder, slot))
            return -1;
        return call_setter(ctx, JS_IsUndefined(slot->setter) ? NULL : JS_VALUE_GET_OBJ(slot->setter), receiver, js_dup(value), flags);
    }
    if (!(slot->flags & JS_PROP_WRITABLE))
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    if (JS_VALUE_GET_TAG(receiver) != JS_TAG_OBJECT || JS_VALUE_GET_PTR(receiver) != JS_VALUE_GET_PTR(object))
        return vm_set_on_receiver(ctx, receiver, name, value, flags);
    if (slot->state == VM_SLOT_LIVE)
        return vm_live_set(holder->realm, slot->property, value);
    vm_slot_replace(ctx, slot, js_dup(value));
    return true;
}

static void vm_holder_finalizer(JSRuntime *rt, JSValueConst object)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    if (!holder)
        return;
    JS_InvalidatePropertyCaches(rt);
    for (uint32_t i = 0; i < holder->count; i++) {
        JS_FreeAtomRT(rt, holder->slots[i].name);
        JS_FreeValueRT(rt, holder->slots[i].value);
        JS_FreeValueRT(rt, holder->slots[i].setter);
    }
    js_free_rt(rt, holder->slots);
    js_free_rt(rt, holder->index);
    JS_FreeContext(holder->realm);
    js_free_rt(rt, holder);
}

static void vm_holder_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    VmHolder *holder = JS_VALUE_GET_OBJ(object)->u.opaque;
    if (!holder)
        return;
    for (uint32_t i = 0; i < holder->count; i++) {
        JS_MarkValue(rt, holder->slots[i].value, mark);
        JS_MarkValue(rt, holder->slots[i].setter, mark);
    }
    mark(rt, &holder->realm->header);
}

static const JSClassExoticMethods vm_lazy_methods = {
    .get_own_property = vm_lazy_get_own,
    .get_own_property_flags = vm_lazy_flags,
    .get_own_value_slot = vm_lazy_value_slot,
    .get_own_property_names = vm_lazy_names,
    .delete_property = vm_lazy_delete,
    .define_own_property = vm_lazy_define,
    .set_property = vm_lazy_set,
};

static size_t vm_used(JSRuntime *rt)
{
    return rt->malloc_state.malloc_size;
}

static void vm_begin_cycle(JSRuntime *rt, VmRuntime *vm)
{
    size_t minimum = vm->is_small ? VM_CYCLE_MINIMUM_SMALL : VM_CYCLE_MINIMUM;
    vm->used_after_collection = vm_used(rt);
    size_t room = js_room_after_collection(rt);
    vm->allowance = room > minimum ? room : minimum;
    vm->extra = 0;
    vm->ended = 0;
    vm->unowned = 0;
    vm->small_collections = 0;
    vm->threshold = vm_option_keeps_garbage ? SIZE_MAX : vm->used_after_collection + vm->allowance;
    JS_SetGCThreshold(rt, vm->threshold);
    js_set_young_step(rt);
}

static __attribute__((noinline)) VmRuntime *vm_runtime_first(JSRuntime *rt)
{
    VmRuntime *vm = lk_runtime_state(rt, LK_UNIT_VM, &vm_runtime_ops);
    if (vm->ready)
        return vm;
    vm->ready = true;
    rt->keeps_shapes = true;
    vm->kept_targets = JS_UNDEFINED;
    lk_register_internal_class(lk_runtime_of(rt), &vm->holder_class, &(JSClassDef){
        .class_name = "Object",
        .finalizer = vm_holder_finalizer,
        .gc_mark = vm_holder_mark,
        .exotic = (JSClassExoticMethods *)&vm_lazy_methods,
    });
    vm_begin_cycle(rt, vm);
    return vm;
}

/// vm_runtime() in place, for what runs with each request.
static __attribute__((always_inline)) inline VmRuntime *vm_runtime_here(JSRuntime *rt)
{
    VmRuntime *vm = lk_runtime_of(rt)->states[LK_UNIT_VM].state;
    return likely(vm && vm->ready) ? vm : vm_runtime_first(rt);
}

static __attribute__((noinline)) VmRuntime *vm_runtime(JSRuntime *rt)
{
    return vm_runtime_here(rt);
}

static VmRealm *vm_realm(JSContext *ctx)
{
    VmRealm *realm = lk_state(ctx, LK_UNIT_VM, &vm_realm_ops);
    if (realm->ctx)
        return realm;
    realm->global_scope = JS_UNDEFINED;
    for (int i = 0; i < LK_REALM_OBJECT_COUNT; i++)
        realm->objects[i] = JS_UNDEFINED;
    realm->serial = ++vm_runtime(ctx->rt)->last_serial;
    realm->ctx = ctx;
    return realm;
}

/// Whether `name` is a lazy property of `object` whose value exists, so that a read of it runs nothing.
bool lk_lazy_is_made(JSContext *ctx, JSValueConst object, JSAtom name)
{
    VmHolder *holder = vm_holder(ctx->rt, object);
    VmSlot *slot = holder ? vm_slot(holder, name) : NULL;
    return slot && slot->state == VM_SLOT_MADE;
}

JSAtom lk_lazy_made_name(JSContext *ctx, JSValueConst object, uint32_t *index)
{
    VmHolder *holder = vm_holder(ctx->rt, object);
    while (holder && *index < holder->count) {
        VmSlot *slot = &holder->slots[(*index)++];
        if (slot->state == VM_SLOT_MADE)
            return slot->name;
    }
    return JS_ATOM_NULL;
}

bool lk_lazy_has_waiting(JSContext *ctx, JSValueConst object)
{
    VmHolder *holder = vm_holder(ctx->rt, object);
    for (uint32_t i = 0; holder && i < holder->count; i++)
        if (holder->slots[i].state == VM_SLOT_WAITING && (holder->slots[i].flags & JS_PROP_ENUMERABLE))
            return true;
    return false;
}

int lk_lazy_define(JSContext *ctx, JSValueConst object, const LkLazyProperty *properties, uint32_t count)
{
    JSObject *target = JS_VALUE_GET_OBJ(object);
    VmRuntime *vm = vm_runtime(ctx->rt);
    if (target->class_id != vm->holder_class) {
        assert(target->class_id == JS_CLASS_OBJECT && !target->is_exotic);
        if (js_shape_prepare_update(ctx, target, NULL))
            return -1;
        target->shape->answers_names = 1;
        VmHolder *made = js_mallocz(ctx, sizeof(*made));
        if (!made)
            return -1;
        if (vm_holder_reserve(ctx, made, count) < 0) {
            js_free(ctx, made->slots);
            js_free(ctx, made);
            return -1;
        }
        made->realm = JS_DupContext(ctx);
        target->class_id = vm->holder_class;
        target->is_exotic = true;
        target->u.opaque = made;
    }
    VmHolder *holder = target->u.opaque;
    if (vm_holder_reserve(ctx, holder, count) < 0)
        return -1;
    for (uint32_t i = 0; i < count; i++) {
        const LkLazyProperty *property = &properties[i];
        JSAtom name = find_atom(ctx, property->name);
        if (name == JS_ATOM_NULL)
            return -1;
        VmSlot *previous = vm_slot(holder, name);
        int deleted = true;
        if (previous)
            vm_slot_remove(ctx, previous);
        else
            deleted = delete_property(ctx, target, name);
        if (deleted <= 0) {
            if (!deleted)
                JS_ThrowTypeErrorAtom(ctx, "property '%s' is not configurable", name);
            JS_FreeAtom(ctx, name);
            return -1;
        }
        vm_holder_append(holder, (VmSlot){
            .name = name,
            .state = property->kind == LK_LAZY_LIVE ? VM_SLOT_LIVE : VM_SLOT_WAITING,
            .flags = property->kind == LK_LAZY_ACCESSOR ? (property->flags & ~JS_PROP_WRITABLE) | JS_PROP_GETSET : property->flags,
            .property = property,
            .value = JS_UNDEFINED,
            .setter = JS_UNDEFINED,
        });
    }
    return 0;
}

bool lk_lazy_is_accessor(JSContext *ctx, JSValueConst object, JSAtom name)
{
    VmHolder *holder = vm_holder(ctx->rt, object);
    VmSlot *slot = holder ? vm_slot(holder, name) : NULL;
    return slot && (slot->flags & JS_PROP_GETSET);
}

/// Gives back the memory that a deep recursion has touched, all but the next 8 MB below the caller. A caller that is on a
/// stack of its own, as the coroutines of an addon are, gives back nothing: what lies between the two stacks is not ours.
/// Neither does a stack that the kernel has not mapped down to its end yet: something else can lie in the gap. msync(2) says
/// so, it fails where a part of the range is not mapped, and does nothing else to memory without a file.
static void vm_give_back_stack(JSRuntime *rt)
{
#ifdef __linux__
    uintptr_t end = (uintptr_t)Bun__StackCheck__getMaxStack(), here = js_get_stack_pointer();
    if (!end || here <= end || here - end <= VM_STACK_KEPT || here > rt->stack_top + VM_STACK_ABOVE_THE_MEASURED)
        return;
    uintptr_t page = sysconf(_SC_PAGESIZE), lowest = (end + page - 1) & ~(page - 1);
    uintptr_t kept = (here - VM_STACK_KEPT) & ~(page - 1);
    if (lowest < kept && msync((void *)lowest, kept - lowest, MS_ASYNC) == 0)
        madvise((void *)lowest, kept - lowest, MADV_DONTNEED);
#endif
}

static void vm_collect(JSRuntime *rt)
{
    VmRuntime *vm = vm_runtime(rt);
    if (vm_option_keeps_garbage || rt->gc_phase != JS_GC_PHASE_NONE)
        return;
    LkRuntime *runtime = lk_runtime_of(rt);
    size_t mark = lk_scope_open(runtime);
    if (unlikely(lk_collection_observer))
        lk_collection_observer(rt, false);
    if (unlikely(lk_addon_collection_observer))
        lk_addon_collection_observer(rt, false);
    JS_RunGC(rt);
    lk_scope_close(runtime, mark);
    vm_give_back_stack(rt);
    vm_begin_cycle(rt, vm);
    js_plan_young(rt);
    vm->used_at_collection = vm->used_after_collection;
    if (unlikely(lk_collection_observer))
        lk_collection_observer(rt, true);
    if (unlikely(lk_addon_collection_observer))
        lk_addon_collection_observer(rt, true);
}

/// The engine sets the threshold anew when it collects by itself, so another threshold means another cycle.
static VmRuntime *vm_current_cycle(JSRuntime *rt)
{
    VmRuntime *vm = vm_runtime(rt);
    if (rt->malloc_gc_threshold != vm->threshold) {
        vm_begin_cycle(rt, vm);
        vm->used_at_collection = vm->used_after_collection;
    }
    return vm;
}

/// Collects the young objects only, no matter whose turn it is. False if that is not possible, as before the first full collection.
static bool vm_run_young(JSRuntime *rt, VmRuntime *vm)
{
    if (rt->young_threshold == SIZE_MAX || rt->gc_phase != JS_GC_PHASE_NONE)
        return false;
    LkRuntime *runtime = lk_runtime_of(rt);
    size_t mark = lk_scope_open(runtime);
    js_collect_young(rt);
    lk_scope_close(runtime, mark);
    vm->used_at_collection = vm_used(rt);
    return true;
}

/// Collects the young objects only. False if that is not possible before the first full collection, or if it is the turn of a
/// full one, which also finds old garbage.
static bool vm_collect_young(JSRuntime *rt, VmRuntime *vm)
{
    if (vm->small_collections >= VM_SMALL_COLLECTIONS || !vm_run_young(rt, vm))
        return false;
    vm->small_collections++;
    vm->extra = 0;
    vm->ended = 0;
    return true;
}

/// Native memory that objects hold counts towards the next collection. What is not in a cycle is freed without one, so
/// each collection that finds next to nothing doubles how much native memory the next one waits for. Where the young objects
/// can be collected alone, native memory by itself does not lead the engine to a full collection.
static void vm_report_extra(JSRuntime *rt, size_t size)
{
    VmRuntime *vm = vm_current_cycle(rt);
    vm->extra = size > SIZE_MAX - vm->extra ? SIZE_MAX : vm->extra + size;
    size_t counted = vm->extra >> vm->patience;
    if (vm_option_keeps_garbage)
        return;
    if (counted <= vm->allowance) {
        size_t most = vm->used_after_collection + vm->allowance, soonest = vm_used(rt) + VM_ROOM_FOR_YOUNG;
        vm->threshold = most - counted;
        if (rt->young_threshold != SIZE_MAX && vm->threshold < soonest)
            vm->threshold = soonest < most ? soonest : most;
        JS_SetGCThreshold(rt, vm->threshold);
        return;
    }
    size_t before = vm_used(rt);
    if (!vm_collect_young(rt, vm))
        vm_collect(rt);
    if (vm_used(rt) < before - before / 8)
        vm->patience = 0;
    else if (vm->patience < VM_MOST_PATIENCE)
        vm->patience++;
}

void JSC__VM__reportExtraMemory(JSRuntime *rt, size_t size)
{
    vm_report_extra(rt, size);
}

/// Native memory that no object holds. As in the stock Bun it is part of `process.memoryUsage().external` until the next
/// collection of everything.
void JSC__VM__deprecatedReportExtraMemory(JSRuntime *rt, size_t size)
{
    VmRuntime *vm = vm_current_cycle(rt);
    vm->unowned = size > SIZE_MAX - vm->unowned ? SIZE_MAX : vm->unowned + size;
    vm_report_extra(rt, size);
}

/// The memory of a request that a server has begun to answer. It counts towards the next collection like all native memory, but for those who
/// ask how much there is it is gone with the request, not with a collection: small heaps are collected seldom, and a million answered requests
/// would look like a leak. The stock Bun leaves them to the collection.
void lk_vm_request_begins(JSRuntime *rt, size_t size)
{
    vm_runtime_here(rt)->requests += size;
    vm_report_extra(rt, size);
}

void lk_vm_request_ends(JSRuntime *rt, size_t size)
{
    VmRuntime *vm = vm_runtime_here(rt);
    assert(vm->requests >= size);
    vm->requests -= size;
    vm->ended = vm->extra - vm->ended > size ? vm->ended + size : vm->extra;
}

void JSC__VM__reportExtraMemoryAllocated(JSRuntime *rt, LkValue owner, size_t size)
{
    vm_report_extra(rt, size);
}

/// An executable with much to load asks for its first cycle to hold that much before anything is collected. Only that cycle.
void JSC__Heap__setInitialAllocationBudget(JSRuntime *rt, size_t bytes)
{
    VmRuntime *vm = vm_current_cycle(rt);
    if (vm_option_keeps_garbage || bytes <= vm->allowance)
        return;
    vm->allowance = bytes;
    vm->threshold = vm->used_after_collection + vm->allowance;
    JS_SetGCThreshold(rt, vm->threshold);
}

#ifdef LOKMA_JIT
/// The calls before a translation as `LOKMA_JIT` or the build set them. The threshold that it scales is one for all threads.
static uint32_t vm_calls_before_translation;
#endif

/// `scale` times as many calls before the JIT translates a function; 1 is as it was. Without the JIT there is nothing to put off. The number of
/// turns of a loop that translates its function stays.
void JSC__VM__setStartupJITDeferralScale(JSRuntime *rt, double scale)
{
#ifdef LOKMA_JIT
    if (!vm_calls_before_translation)
        vm_calls_before_translation = t2_calls_before;
    double calls = vm_calls_before_translation * scale;
    t2_calls_before = calls < UINT32_MAX / 2 ? (uint32_t)calls : UINT32_MAX / 2;
#endif
}

size_t JSC__VM__heapSize(JSRuntime *rt)
{
    const VmRuntime *vm = vm_current_cycle(rt);
    return vm_used(rt) + vm->extra - vm->ended;
}

/// What the generated classes report for their living objects. Only those that can say something are asked: a server asks for its memory every few
/// seconds, and a walk through the heap holds everything still.
static size_t vm_memory_of_instances(JSRuntime *rt)
{
    size_t size = 0;
    struct list_head *el;
    list_for_each(el, &lk_runtime_of(rt)->reporting)
        size += lk_instance_memory(JS_VALUE_GET_OBJ(lk_decode(list_entry(el, LkInstance, reporting)->wrapper)));
    return size;
}

/// The memory outside of the engine's cells that live objects hold. `vm_report_extra` counts something else, what is new
/// since the last collection.
size_t JSC__VM__extraMemorySize(JSRuntime *rt)
{
    const VmRuntime *vm = vm_current_cycle(rt);
    return rt->buffer_bytes[0] + rt->buffer_bytes[1] + vm_memory_of_instances(rt) + vm->unowned + vm->requests;
}

/// `heapSize` as Bun reports it to a program: it contains the external memory. Of the buffers `vm_used` has those that the engine's allocator holds.
size_t lk_vm_heap_size(JSRuntime *rt)
{
    const VmRuntime *vm = vm_current_cycle(rt);
    return vm_used(rt) + rt->buffer_bytes[1] + vm_memory_of_instances(rt) + vm->unowned + vm->requests;
}

/// The garbage collection timer takes growth of this number for work, so the requests that have ended stay in it.
size_t JSC__VM__blockBytesAllocated(JSRuntime *rt)
{
    return vm_used(rt) + vm_current_cycle(rt)->extra;
}

size_t JSC__VM__heapCapacity(JSRuntime *rt)
{
    size_t capacity = vm_used(rt);
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        struct list_head *el;
        list_for_each(el, &rt->arena_state.free_arena_list[i]) {
            JSArena *arena = list_entry(el, JSArena, free_link);
            capacity += (size_t)(arena->n_blocks - arena->n_used_blocks) * arena_block_sizes[i];
        }
    }
    return capacity + js_start_pages_room(rt);
}

void JSC__VM__releaseWeakRefs(JSRuntime *rt);

size_t JSC__VM__runGC(JSRuntime *rt, bool sync)
{
    JSC__VM__releaseWeakRefs(rt);
    vm_collect(rt);
    if (lk_runtime_of(rt)->after_collection)
        lk_runtime_of(rt)->after_collection(rt);
    return vm_runtime(rt)->used_at_collection = lk_vm_heap_size(rt);
}

/// What `process.memoryUsage().heapUsed` reports: the size that the last collection left, 0 before the first. One that
/// was asked for counts the external memory too. Of the engine's own collections of young objects none is seen.
size_t lk_vm_used_at_collection(JSRuntime *rt)
{
    return vm_current_cycle(rt)->used_at_collection;
}

/// A request without `full` gets a collection of the young objects. Where that is not possible, one that the garbage collection
/// timer asks for waits until the heap has grown by a quarter. Until then the timer gets one more of the young objects each time, which counts
/// for nothing: a program that is quiet may have left something open in a cycle, a transaction for example. Before the first full collection there are
/// none of the young objects, so the timer brings that one, once, while the heap is small. An executable that has asked for a larger first cycle keeps it.
void JSC__VM__collectAsync(JSRuntime *rt, bool full)
{
    VmRuntime *vm = vm_current_cycle(rt);
    if (!full && !vm_option_keeps_garbage && vm_collect_young(rt, vm))
        return;
    size_t used = vm_used(rt) + (vm->extra >> vm->patience);
    if (full || lk_script_is_running(rt) || used > vm->used_after_collection + vm->allowance / 2)
        vm_collect(rt);
    else if (!vm_option_keeps_garbage && !vm_run_young(rt, vm) && vm->allowance <= VM_CYCLE_MINIMUM)
        vm_collect(rt);
}

void JSC__VM__collectAsyncIdle(JSRuntime *rt)
{
    vm_collect(rt);
}

static void vm_shrink_pool(LkRuntime *runtime)
{
    size_t capacity = 256;
    while (capacity < runtime->length)
        capacity *= 2;
    if (capacity >= runtime->capacity)
        return;
    LkValue *pool = realloc(runtime->pool, capacity * sizeof(LkValue));
    if (!pool)
        return;
    runtime->pool = pool;
    runtime->capacity = capacity;
    runtime->high_water = runtime->length;
}

bool JSC__VM__shrinkFootprintNow(JSRuntime *rt)
{
    if (lk_script_is_running(rt) || rt->gc_phase != JS_GC_PHASE_NONE)
        return false;
    vm_shrink_pool(lk_runtime_of(rt));
    return true;
}

void JSC__VM__shrinkFootprint(JSRuntime *rt)
{
    vm_collect(rt);
    vm_shrink_pool(lk_runtime_of(rt));
}

/// The end of a turn: nothing but its other references keeps the target of a `WeakRef` from here on.
void JSC__VM__releaseWeakRefs(JSRuntime *rt)
{
    LkRuntime *runtime = lk_runtime_of(rt);
    const VmRuntime *vm = runtime->states[LK_UNIT_VM].state;
    if (likely(vm && vm->ready && JS_IsUndefined(vm->kept_targets) && !runtime->dead))
        return;
    size_t mark = lk_scope_open(runtime);
    vm_let_go_of_targets(rt, vm_runtime_here(rt));
    lk_scope_close(runtime, mark);
}

/// A target that a program has given to a `WeakRef` or read from one stays until the turn ends. The engine leaves that to
/// its host.
static bool vm_keep_target(JSContext *ctx, JSValueConst target)
{
    VmRuntime *vm = vm_runtime(ctx->rt);
    if (JS_IsUndefined(vm->kept_targets)) {
        JSValue targets = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET);
        if (JS_IsException(targets))
            return false;
        if (JS_SetPrototype(ctx, targets, JS_NULL) < 0) {
            JS_FreeValue(ctx, targets);
            return false;
        }
        vm->kept_targets = targets;
    }
    JSValue added = js_map_set(ctx, vm->kept_targets, 1, &target, MAGIC_SET);
    JS_FreeValue(ctx, added);
    return !JS_IsException(added);
}

static JSValue vm_weak_ref_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JSValue reference = js_weakref_constructor(ctx, new_target, argc, argv);
    if (JS_IsException(reference) || vm_keep_target(ctx, argv[0]))
        return reference;
    JS_FreeValue(ctx, reference);
    return JS_EXCEPTION;
}

static JSValue vm_weak_ref_deref(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue target = js_weakref_deref(ctx, this_value, argc, argv);
    if (JS_IsException(target) || JS_IsUndefined(target) || vm_keep_target(ctx, target))
        return target;
    JS_FreeValue(ctx, target);
    return JS_EXCEPTION;
}

static bool vm_replace_engine_function(JSContext *ctx, JSValueConst holder, JSAtom name, JSCFunction *function)
{
    JSValue object = JS_GetProperty(ctx, holder, name);
    if (JS_IsException(object))
        return false;
    assert(JS_VALUE_GET_OBJ(object)->class_id == JS_CLASS_C_FUNCTION);
    js_replace_c_function(ctx->rt, object, function);
    JS_FreeValue(ctx, object);
    return true;
}

static bool vm_keep_weak_ref_targets(JSContext *ctx)
{
    return vm_replace_engine_function(ctx, ctx->global_obj, JS_ATOM_WeakRef, vm_weak_ref_constructor)
        && vm_replace_engine_function(ctx, ctx->class_proto[JS_CLASS_WEAK_REF], JS_ATOM_deref, vm_weak_ref_deref);
}

static size_t vm_stack_reserve(size_t room)
{
    size_t reserve = VM_STACK_RESERVE;
#ifdef __SANITIZE_ADDRESS__
    reserve += VM_STACK_RESERVE_FOR_SANITIZER;
#endif
    return reserve < room / 2 ? reserve : room / 2;
}

/// Lets JavaScript use the stack of this thread up to what native code needs when it is called from the deepest frame.
void lk_measure_stack(JSRuntime *rt)
{
    Bun__StackCheck__initialize();
    uintptr_t end = (uintptr_t)Bun__StackCheck__getMaxStack();
    JS_UpdateStackTop(rt);
    if (!end || end >= rt->stack_top)
        return;
    size_t room = rt->stack_top - end;
    size_t usable = room - vm_stack_reserve(room);
    size_t most = vm_option_stack_usage;
    JS_SetMaxStackSize(rt, most && most < usable ? most : usable);
}

void JSC__VM__getAPILock(JSRuntime *rt)
{
    vm_runtime(rt)->locks++;
    lk_measure_stack(rt);
}

void JSC__VM__releaseAPILock(JSRuntime *rt)
{
    VmRuntime *vm = vm_runtime(rt);
    assert(vm->locks > 0);
    if (--vm->locks == 0 && !lk_script_is_running(rt))
        lk_run_jobs(rt);
}

void JSC__VM__drainMicrotasks(JSRuntime *rt)
{
    lk_run_jobs(rt);
}

/// No script of this thread runs from now on.
void lk_forbid_execution(JSRuntime *rt)
{
    vm_runtime(rt)->forbids_execution = true;
}

bool JSC__VM__executionForbidden(JSRuntime *rt)
{
    return vm_runtime_here(rt)->forbids_execution;
}

bool JSC__VM__isEntered(JSRuntime *rt)
{
    return lk_script_is_running(rt);
}

void *JSC__JSGlobalObject__bunVM(JSContext *ctx)
{
    return lk_runtime(ctx)->bun_vm;
}

JSRuntime *JSC__JSGlobalObject__vm(JSContext *ctx)
{
    return ctx->rt;
}

void JSC__JSGlobalObject__handleRejectedPromises(JSContext *ctx)
{
    lk_report_rejections(ctx);
}

size_t Bun__holdRejectedPromises(JSContext *ctx)
{
    return lk_hold_rejections(ctx->rt);
}

void Bun__releaseRejectedPromises(JSContext *ctx, size_t mark)
{
    lk_release_rejections(ctx->rt, mark);
}

double JSC__JSGlobalObject__jsDateNow(JSContext *ctx)
{
    return date_now(ctx);
}

/// False for an object that is dead while its native part still waits for its end or is at it. Another object can have its address by
/// then: it is not mistaken for the dead one.
bool JSC__JSValue__isLiveCell(LkValue value)
{
    if (!lk_is_heap(value))
        return false;
    const LkInstance *ending = lk_thread_runtime->ending;
    if (ending && ending->died_as == value)
        return false;
    for (LkInstance *dead = lk_thread_runtime->dead; dead; dead = dead->next_dead)
        if (dead->died_as == value)
            return false;
    return true;
}

bool JSC__JSValue__canBeFreedWhilePinned(LkValue value)
{
    if (lk_wasm_memory_buffer(value))
        return true;
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(lk_decode(value));
    if (is_typed_array(object->class_id) || object->class_id == JS_CLASS_DATAVIEW)
        object = object->u.typed_array->buffer;
    if (object->class_id != JS_CLASS_ARRAY_BUFFER)
        return false;
    JSArrayBuffer *buffer = object->u.array_buffer;
    return buffer && !buffer->shared && array_buffer_is_resizable(buffer);
}

JSContext *lk_realm_default(JSContext *ctx)
{
    VmRealm *realm = vm_realm(ctx);
    return realm->is_bun ? realm->ctx : vm_runtime(ctx->rt)->realm;
}

bool lk_realm_is_main(JSContext *ctx)
{
    const VmRealm *realm = vm_realm(ctx);
    return realm->is_bun && !realm->derived_from;
}

bool lk_realm_is_retired(JSContext *ctx)
{
    LkContext *context = lk_context(ctx);
    return context->host ? context->host->is_retired : context->is_retired;
}

void lk_realm_derive(JSContext *derived, JSContext *from)
{
    const VmRealm *maker = vm_realm(lk_realm_default(from));
    vm_realm(derived)->derived_from = maker->derived_from ? maker->derived_from : maker->serial;
}

bool lk_realm_is_for_eval(JSContext *ctx)
{
    return vm_runtime(ctx->rt)->is_for_eval;
}

static const void *vm_dom_context(JSContext *ctx)
{
    return vm_realm(lk_realm_default(ctx))->dom_context;
}

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx)
{
    return vm_dom_context(ctx);
}

const void *Bun__Bindgen__DomContextNative__current(JSContext *ctx)
{
    const void *of_graph = lk_module_graph_context(lk_realm_default(ctx));
    return of_graph ? of_graph : vm_dom_context(ctx);
}

bool Bun__Bindgen__DomContextNative__isRealmRetired(JSContext *ctx)
{
    return lk_realm_is_retired(ctx);
}

LkValue Zig__GlobalObject__globalScope(JSContext *ctx)
{
    JSValue scope = vm_realm(lk_realm_default(ctx))->global_scope;
    return JS_IsUndefined(scope) ? LK_EMPTY : lk_own(ctx, js_dup(scope));
}

void Zig__GlobalObject__setGlobalScope(JSContext *ctx, LkValue scope)
{
    VmRealm *realm = vm_realm(lk_realm_default(ctx));
    JSValue previous = realm->global_scope;
    realm->global_scope = lk_dup(scope);
    lk_release(lk_runtime(ctx), lk_peek(previous));
}

JSContext *Zig__GlobalObject__fromValue(LkValue value)
{
    if (!lk_is_heap(value))
        return NULL;
    struct list_head *el;
    list_for_each(el, &lk_thread_runtime->rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (lk_peek(ctx->global_obj) == value)
            return lk_context(ctx) && vm_realm(ctx)->is_bun ? ctx : NULL;
    }
    return NULL;
}

JSContext *Zig__GlobalObject__fromReceiver(JSContext *ctx, LkValue receiver)
{
    if (receiver == LK_UNDEFINED || receiver == LK_NULL)
        return vm_realm(ctx)->is_bun ? vm_realm(ctx)->ctx : NULL;
    return Zig__GlobalObject__fromValue(receiver);
}

static JSValue vm_define_accessor(JSContext *ctx, JSValueConst object, const char *name, JSValue getter, JSValue setter, int flags)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (JS_IsException(getter) || JS_IsException(setter) || atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        JS_FreeAtom(ctx, atom);
        return JS_EXCEPTION;
    }
    int defined = JS_DefinePropertyGetSet(ctx, object, atom, getter, setter, flags);
    JS_FreeAtom(ctx, atom);
    return defined < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static LkValue vm_global_this(JSContext *ctx)
{
    return lk_own(ctx, js_dup(ctx->global_obj));
}

static LkValue vm_get_self(JSContext *ctx, LkCallFrame *frame)
{
    return vm_global_this(ctx);
}

static LkValue vm_set_self(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    if (JS_DefinePropertyValueStr(ctx, ctx->global_obj, "self", lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW) < 0)
        return LK_EMPTY;
    return value;
}

static LkValue vm_queue_microtask(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = frame->argc ? frame->argv[0] : LK_UNDEFINED;
    if (!JS_IsFunction(ctx, lk_decode(callback))) {
        Bun__throwInvalidArgType(ctx, callback, "callback", "function");
        return LK_EMPTY;
    }
    lk_queue_microtask(lk_realm_default(ctx), callback, 0, NULL);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue vm_report_error(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc)
        Bun__reportError(ctx, frame->argv[0]);
    return LK_UNDEFINED;
}

static LkValue vm_throw_invalid_character(JSContext *ctx)
{
    LkValue error = Bun__Bindgen__DOMExceptionMemberFunction__createWithCode(ctx, VM_INVALID_CHARACTER_ERROR, lk_own(ctx, JS_NewStringLen(ctx, "", 0)));
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
    return LK_EMPTY;
}

/// The argument of `btoa` as Latin-1. `*copy` is what the caller frees. `*is_wide`: a character does not fit.
static bool vm_binary_text(JSContext *ctx, LkValue argument, LkStringView *view, uint8_t **copy, bool *is_wide)
{
    *copy = NULL;
    *is_wide = false;
    JSValue text = JS_ToString(ctx, lk_decode(argument));
    if (JS_IsException(text) || !lk_view(ctx, lk_decode(lk_own(ctx, text)), view))
        return false;
    if (!view->is_16_bit)
        return true;
    uint8_t *narrow = js_malloc(ctx, view->length + 1);
    if (!narrow)
        return false;
    const uint16_t *characters = view->characters;
    uint16_t bits = 0;
    for (size_t i = 0; i < view->length; i++) {
        bits |= characters[i];
        narrow[i] = characters[i];
    }
    *is_wide = bits > 0xff;
    *copy = narrow;
    view->characters = narrow;
    view->is_16_bit = false;
    return true;
}

static LkValue vm_btoa(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc) {
        JS_ThrowTypeError(ctx, "btoa requires 1 argument (a string)");
        return LK_EMPTY;
    }
    LkStringView view;
    uint8_t *copy;
    bool is_wide;
    if (!vm_binary_text(ctx, frame->argv[0], &view, &copy, &is_wide))
        return LK_EMPTY;
    if (is_wide) {
        js_free(ctx, copy);
        return vm_throw_invalid_character(ctx);
    }
    size_t length = (view.length + 2) / 3 * 4;
    JSString *encoded = NULL;
    if (length > JS_STRING_LEN_MAX) {
        JSValue error = lk_error_with_code(ctx, "ERR_STRING_TOO_LONG", "Cannot create a string longer than 1073741823 characters");
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
    } else {
        encoded = js_alloc_string(ctx, length, 0);
    }
    if (encoded) {
        str8(encoded)[length] = 0;
        if (!b64_encode(ctx, view.characters, view.length, (char *)str8(encoded), b64_enc) && view.length) {
            JS_FreeValue(ctx, JS_MKPTR(JS_TAG_STRING, encoded));
            encoded = NULL;
        }
    }
    js_free(ctx, copy);
    return encoded ? lk_own(ctx, JS_MKPTR(JS_TAG_STRING, encoded)) : LK_EMPTY;
}

#ifdef __linux__
static bool vm_read_line(const char *directory, const char *name, char *line, size_t size)
{
    char path[4600];
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    FILE *file = fopen(path, "re");
    if (!file)
        return false;
    bool found = fgets(line, size, file);
    fclose(file);
    return found;
}

static bool vm_list_has(const char *list, const char *name)
{
    size_t length = strlen(name);
    for (;;) {
        if (!strncmp(list, name, length) && (!list[length] || list[length] == ','))
            return true;
        if (!(list = strchr(list, ',')))
            return false;
        list++;
    }
}

/// The limit that the files of one control group set, 0 if they set none. `unified` is true for cgroup v2.
typedef long long VmGroupLimit(const char *directory, bool unified);

/// The lowest limit of this process's control groups and of those above them, 0 if there is none. `groups` has the lines of
/// `/proc/self/cgroup`, such as `0::/a` for cgroup v2 and `4:cpu,cpuacct:/a` for v1, and `mounted` stands for `/sys/fs/cgroup`.
/// A host can have both versions, so each line counts.
static long long vm_lowest_limit(const char *groups, const char *mounted, const char *controller, VmGroupLimit *limit_of)
{
    FILE *file = fopen(groups, "re");
    if (!file)
        return 0;
    long long lowest = 0;
    char line[4096], directory[4400];
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\n")] = 0;
        char *controllers = strchr(line, ':');
        char *group = controllers ? strchr(controllers + 1, ':') : NULL;
        if (!group)
            continue;
        controllers++;
        *group++ = 0;
        bool unified = !*controllers;
        if (!unified && !vm_list_has(controllers, controller))
            continue;
        char *end = group + strlen(group);
        for (;;) {
            while (end > group && end[-1] == '/')
                end--;
            *end = 0;
            snprintf(directory, sizeof(directory), "%s%s%s%s", mounted, unified ? "" : "/", unified ? "" : controller, group);
            long long limit = limit_of(directory, unified);
            if (limit > 0 && (!lowest || limit < lowest))
                lowest = limit;
            if (end == group)
                break;
            while (end > group && end[-1] != '/')
                end--;
        }
    }
    fclose(file);
    return lowest;
}

static long long vm_processor_limit(const char *directory, bool unified)
{
    char line[128];
    long long quota = 0, period = 0;
    if (unified) {
        if (!vm_read_line(directory, "cpu.max", line, sizeof(line)) || sscanf(line, "%lld %lld", &quota, &period) != 2)
            return 0;
    } else {
        if (vm_read_line(directory, "cpu.cfs_quota_us", line, sizeof(line)))
            quota = atoll(line);
        if (vm_read_line(directory, "cpu.cfs_period_us", line, sizeof(line)))
            period = atoll(line);
    }
    if (quota <= 0 || period <= 0)
        return 0;
    return quota / period > 0 ? quota / period : 1;
}

static long long vm_memory_limit(const char *directory, bool unified)
{
    char line[128];
    return vm_read_line(directory, unified ? "memory.max" : "memory.limit_in_bytes", line, sizeof(line)) ? atoll(line) : 0;
}
#endif

/// The memory that this process may use: that of the machine, or less if a control group says so. It is asked for once.
size_t lk_ram_size(void)
{
    static _Atomic size_t known;
    size_t size = atomic_load_explicit(&known, memory_order_relaxed);
    if (size)
        return size;
    long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGESIZE);
    size = pages > 0 && page > 0 ? (size_t)pages * (size_t)page : 0;
#ifdef __linux__
    long long limit = vm_lowest_limit("/proc/self/cgroup", "/sys/fs/cgroup", "memory", vm_memory_limit);
    if (limit > 0 && (size_t)limit < size)
        size = limit;
#endif
    atomic_store_explicit(&known, size, memory_order_relaxed);
    return size;
}

/// The processors that this process may use: on Linux also by its affinity and by the quota of its control group.
int WTF__numberOfProcessorCores(void)
{
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    int processors = info.dwNumberOfProcessors;
#else
    int processors = sysconf(_SC_NPROCESSORS_ONLN);
#endif
#ifdef __linux__
    cpu_set_t allowed;
    if (!sched_getaffinity(0, sizeof(allowed), &allowed) && CPU_COUNT(&allowed) < processors)
        processors = CPU_COUNT(&allowed);
    long long quota = vm_lowest_limit("/proc/self/cgroup", "/sys/fs/cgroup", "cpu", vm_processor_limit);
    if (quota && quota < processors)
        processors = quota;
#endif
    return processors < 1 ? 1 : processors;
}

static LkValue vm_navigator_user_agent(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewString(ctx, Bun__userAgent));
}

static LkValue vm_navigator_platform(JSContext *ctx, LkCallFrame *frame)
{
#if defined(__APPLE__)
    const char *platform = "MacIntel";
#elif defined(_WIN32)
    const char *platform = "Win32";
#elif defined(__linux__)
    const char *platform = "Linux x86_64";
#elif defined(__FreeBSD__) && defined(__aarch64__)
    const char *platform = "FreeBSD arm64";
#elif defined(__FreeBSD__)
    const char *platform = "FreeBSD amd64";
#else
    const char *platform = "";
#endif
    return lk_own(ctx, JS_NewString(ctx, platform));
}

static LkValue vm_navigator_hardware_concurrency(JSContext *ctx, LkCallFrame *frame)
{
    return LK_NUMBER | (uint32_t)WTF__numberOfProcessorCores();
}

static int vm_define_tag(JSContext *ctx, JSValueConst object, const char *tag)
{
    JSValue text = JS_NewString(ctx, tag);
    return JS_IsException(text) ? -1 : JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, text, JS_PROP_CONFIGURABLE);
}

static JSValue vm_create_navigator(JSContext *ctx)
{
    static const struct {
        const char *name;
        const char *getter_name;
        LkHostFunction *getter;
    } properties[] = {
        { "userAgent", "get userAgent", vm_navigator_user_agent },
        { "platform", "get platform", vm_navigator_platform },
        { "hardwareConcurrency", "get hardwareConcurrency", vm_navigator_hardware_concurrency },
    };
    JSValue navigator = JS_NewObject(ctx);
    if (JS_IsException(navigator))
        return navigator;
    for (size_t i = 0; i < countof(properties); i++) {
        JSValue getter = lk_new_host_function(ctx, properties[i].getter_name, 0, properties[i].getter, false);
        if (JS_IsException(vm_define_accessor(ctx, navigator, properties[i].name, getter, JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE)))
            goto fail;
    }
    if (vm_define_tag(ctx, navigator, "Navigator") < 0)
        goto fail;
    return navigator;
fail:
    JS_FreeValue(ctx, navigator);
    return JS_EXCEPTION;
}

enum { VM_CONSOLE_LOG, VM_CONSOLE_WARNING, VM_CONSOLE_ERROR, VM_CONSOLE_DEBUG, VM_CONSOLE_INFO };

enum {
    VM_MESSAGE_LOG,
    VM_MESSAGE_DIR,
    VM_MESSAGE_DIR_XML,
    VM_MESSAGE_TABLE,
    VM_MESSAGE_TRACE,
    VM_MESSAGE_START_GROUP,
    VM_MESSAGE_START_GROUP_COLLAPSED,
    VM_MESSAGE_END_GROUP,
    VM_MESSAGE_CLEAR,
    VM_MESSAGE_ASSERT,
};

static LkValue vm_console_result(JSContext *ctx)
{
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue vm_console_message(JSContext *ctx, uint32_t type, uint32_t level, const LkValue *values, size_t count)
{
    if (type == VM_MESSAGE_TABLE && count >= 2 && values[1] != LK_UNDEFINED) {
        JSValue properties = lk_decode(values[1]);
        if (!JS_IsObject(properties) || JS_VALUE_GET_OBJ(properties)->class_id != JS_CLASS_ARRAY) {
            JS_ThrowTypeError(ctx, "The \"properties\" argument must be an instance of Array.");
            return LK_EMPTY;
        }
    }
    LkValue printed[VM_CONSOLE_ARGUMENTS];
    size_t printed_count = 0;
    bool is_replaced = publishConsoleCall(lk_realm_default(ctx), &type, level, values, count, printed, &printed_count);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (is_replaced) {
        values = printed;
        count = printed_count;
    }
    if (count > VM_CONSOLE_ARGUMENTS)
        count = VM_CONSOLE_ARGUMENTS;
    Bun__ConsoleObject__messageWithTypeAndLevel(type, level, ctx, values, count);
    return vm_console_result(ctx);
}

#define VM_CONSOLE_MESSAGES(X)                                             \
    X(debug, VM_MESSAGE_LOG, VM_CONSOLE_DEBUG)                             \
    X(error, VM_MESSAGE_LOG, VM_CONSOLE_ERROR)                             \
    X(log, VM_MESSAGE_LOG, VM_CONSOLE_LOG)                                 \
    X(info, VM_MESSAGE_LOG, VM_CONSOLE_INFO)                               \
    X(warn, VM_MESSAGE_LOG, VM_CONSOLE_WARNING)                            \
    X(dir, VM_MESSAGE_DIR, VM_CONSOLE_LOG)                                 \
    X(dirxml, VM_MESSAGE_DIR_XML, VM_CONSOLE_LOG)                          \
    X(trace, VM_MESSAGE_TRACE, VM_CONSOLE_LOG)                             \
    X(group, VM_MESSAGE_START_GROUP, VM_CONSOLE_LOG)                       \
    X(groupCollapsed, VM_MESSAGE_START_GROUP_COLLAPSED, VM_CONSOLE_LOG)    \
    X(groupEnd, VM_MESSAGE_END_GROUP, VM_CONSOLE_LOG)

#define X(name, type, level)                                                      \
    static LkValue vm_console_##name(JSContext *ctx, LkCallFrame *frame)          \
    {                                                                             \
        return vm_console_message(ctx, type, level, frame->argv, frame->argc);    \
    }
VM_CONSOLE_MESSAGES(X)
#undef X

static LkValue vm_console_clear(JSContext *ctx, LkCallFrame *frame)
{
    return vm_console_message(ctx, VM_MESSAGE_CLEAR, VM_CONSOLE_LOG, NULL, 0);
}

static LkValue vm_console_table(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return LK_UNDEFINED;
    return vm_console_message(ctx, VM_MESSAGE_TABLE, VM_CONSOLE_LOG, frame->argv, frame->argc);
}

static LkValue vm_console_assert(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc)
        return vm_console_message(ctx, VM_MESSAGE_ASSERT, VM_CONSOLE_ERROR, NULL, 0);
    if (JS_ToBool(ctx, lk_decode(frame->argv[0])))
        return LK_UNDEFINED;
    return vm_console_message(ctx, VM_MESSAGE_ASSERT, VM_CONSOLE_ERROR, frame->argv + 1, frame->argc - 1);
}

static bool vm_console_label(JSContext *ctx, LkCallFrame *frame, BunString *label)
{
    if (!frame->argc || frame->argv[0] == LK_UNDEFINED) {
        static const char usual[] = "default";
        *label = (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)usual, sizeof(usual) - 1 } };
        return true;
    }
    *label = lk_to_bun(ctx, lk_decode(frame->argv[0]));
    if (label->tag == LK_BUN_STRING_OUT_OF_MEMORY)
        JS_ThrowOutOfMemory(ctx);
    return label->tag != LK_BUN_STRING_DEAD && label->tag != LK_BUN_STRING_OUT_OF_MEMORY;
}

static LkValue vm_console_done(JSContext *ctx, BunString *label)
{
    if (label->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(label->impl.wtf);
    return vm_console_result(ctx);
}

static LkValue vm_console_count(JSContext *ctx, LkCallFrame *frame)
{
    BunString label;
    if (!vm_console_label(ctx, frame, &label))
        return LK_EMPTY;
    Bun__ConsoleObject__count(ctx, &label);
    return vm_console_done(ctx, &label);
}

static LkValue vm_console_countReset(JSContext *ctx, LkCallFrame *frame)
{
    BunString label;
    if (!vm_console_label(ctx, frame, &label))
        return LK_EMPTY;
    Bun__ConsoleObject__countReset(ctx, &label);
    return vm_console_done(ctx, &label);
}

static LkValue vm_console_time(JSContext *ctx, LkCallFrame *frame)
{
    BunString label;
    if (!vm_console_label(ctx, frame, &label))
        return LK_EMPTY;
    Bun__ConsoleObject__time(&label);
    return vm_console_done(ctx, &label);
}

static LkValue vm_console_timeLog(JSContext *ctx, LkCallFrame *frame)
{
    BunString label;
    if (!vm_console_label(ctx, frame, &label))
        return LK_EMPTY;
    size_t count = frame->argc ? frame->argc - 1 : 0;
    Bun__ConsoleObject__timeLog(ctx, &label, frame->argc ? frame->argv + 1 : frame->argv, count < VM_CONSOLE_ARGUMENTS ? count : VM_CONSOLE_ARGUMENTS);
    return vm_console_done(ctx, &label);
}

static LkValue vm_console_timeEnd(JSContext *ctx, LkCallFrame *frame)
{
    BunString label;
    if (!vm_console_label(ctx, frame, &label))
        return LK_EMPTY;
    Bun__ConsoleObject__timeEnd(ctx, &label);
    return vm_console_done(ctx, &label);
}

/// `profile`, `profileEnd` and `takeHeapSnapshot` read a title. Only the inspector of JavaScriptCore takes it.
static bool vm_console_reads_title(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc || frame->argv[0] == LK_UNDEFINED || frame->argv[0] == LK_NULL)
        return true;
    JSValue title = JS_ToString(ctx, lk_decode(frame->argv[0]));
    if (JS_IsException(title))
        return false;
    JS_FreeValue(ctx, title);
    return true;
}

static LkValue vm_console_for_inspector(JSContext *ctx, LkCallFrame *frame)
{
    return vm_console_reads_title(ctx, frame) ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue vm_console_ignored(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static LkValue vm_console_takeHeapSnapshot(JSContext *ctx, LkCallFrame *frame)
{
    if (!vm_console_reads_title(ctx, frame))
        return LK_EMPTY;
    Bun__ConsoleObject__takeHeapSnapshot(ctx);
    return vm_console_result(ctx);
}

static LkValue vm_console_stream(JSContext *ctx, const char *name)
{
    JSValue process = lk_realm_object(lk_realm_default(ctx), LK_REALM_PROCESS);
    if (JS_IsException(process))
        return LK_EMPTY;
    JSValue stream = JS_GetPropertyStr(ctx, process, name);
    JS_FreeValue(ctx, process);
    return lk_own(ctx, stream);
}

static LkValue vm_console_stdout(JSContext *ctx)
{
    return vm_console_stream(ctx, "stdout");
}

static LkValue vm_console_stderr(JSContext *ctx)
{
    return vm_console_stream(ctx, "stderr");
}

static LkValue vm_console_constructor(JSContext *ctx, LkValue console)
{
    LkValue create = lk_builtin_function(ctx, "createConsoleConstructor");
    return create == LK_EMPTY ? LK_EMPTY : lk_call(ctx, create, console, 1, &console);
}

static const struct {
    const char *name;
    LkHostFunction *function;
} vm_console_functions[] = {
#define X(name) { #name, vm_console_##name }
    X(debug), X(error), X(log), X(info), X(warn), X(clear), X(dir), X(dirxml), X(table), X(trace), X(assert), X(count), X(countReset),
    { "profile", vm_console_for_inspector },
    { "profileEnd", vm_console_for_inspector },
    X(time), X(timeLog), X(timeEnd),
    { "timeStamp", vm_console_ignored },
    X(takeHeapSnapshot), X(group), X(groupCollapsed), X(groupEnd),
    { "record", vm_console_ignored },
    { "recordEnd", vm_console_ignored },
    { "screenshot", vm_console_ignored },
#undef X
};

static const LkLazyProperty vm_console_properties[] = {
    { "write", LK_LAZY_BUILTIN_FUNCTION, VM_CALLABLE, 0, .text = "write" },
    { "Console", LK_LAZY_VALUE_OF_HOLDER, VM_CALLABLE, 0, .value_of_holder = vm_console_constructor },
    { "_stdout", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = vm_console_stdout },
    { "_stderr", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = vm_console_stderr },
    { "[Symbol.toStringTag]", LK_LAZY_TEXT, JS_PROP_CONFIGURABLE, 0, .text = "console" },
    { "[Symbol.asyncIterator]", LK_LAZY_BUILTIN_FUNCTION, VM_CALLABLE, 0, .text = "asyncIterator" },
};

static JSValue vm_create_console(JSContext *ctx)
{
    JSValue console = JS_NewObject(ctx);
    if (JS_IsException(console))
        return console;
    for (size_t i = 0; i < countof(vm_console_functions); i++) {
        const char *name = vm_console_functions[i].name;
        if (isBunTest && !strcmp(name, "timeStamp"))
            continue;
        JSValue function = lk_new_host_function(ctx, name, 0, vm_console_functions[i].function, false);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, console, name, function, JS_PROP_C_W_E) < 0)
            goto fail;
    }
    if (lk_lazy_define(ctx, console, vm_console_properties, countof(vm_console_properties)) < 0)
        goto fail;
    return console;
fail:
    JS_FreeValue(ctx, console);
    return JS_EXCEPTION;
}

static JSValue vm_create_util_inspect(JSContext *ctx)
{
    JSValue module = vm_builtin_module(ctx, "internal:util/inspect");
    if (JS_IsException(module))
        return module;
    JSValue inspect = JS_GetPropertyStr(ctx, module, "inspect");
    JS_FreeValue(ctx, module);
    if (JS_IsException(inspect) || JS_IsFunction(ctx, inspect))
        return inspect;
    JS_FreeValue(ctx, inspect);
    return JS_ThrowTypeError(ctx, "util.inspect is not a function");
}

static JSValue vm_create_stylize_with_color(JSContext *ctx)
{
    JSValue inspect = lk_realm_object(ctx, LK_REALM_UTIL_INSPECT);
    if (JS_IsException(inspect))
        return inspect;
    JSValue create = vm_take_builtin(ctx, "getStylizeWithColor");
    JSValue stylize = JS_EXCEPTION;
    if (!JS_IsException(create))
        stylize = JS_Call(ctx, create, JS_NULL, 1, vc(&inspect));
    JS_FreeValue(ctx, create);
    JS_FreeValue(ctx, inspect);
    return stylize;
}

static _Atomic bool vm_has_bun, vm_has_file, vm_has_crypto;

/// Each of these says that an object of a realm is there. A cut leaves the function out together with the object, and what
/// stands in its place does nothing (`scripts/build/lokma/cut-rules.ts`). Each writes to a variable of its own, so that no
/// other function has its code.
__attribute__((noinline)) void lk_bun_object_use(void)
{
    atomic_store_explicit(&vm_has_bun, true, memory_order_relaxed);
}

__attribute__((noinline)) void lk_file_class_use(void)
{
    atomic_store_explicit(&vm_has_file, true, memory_order_relaxed);
}

__attribute__((noinline)) void lk_crypto_use(void)
{
    atomic_store_explicit(&vm_has_crypto, true, memory_order_relaxed);
}

/// An object of a realm that a cut can leave out. A program that comes to it by another way than its name, as by
/// `this.crypto` in a text that `node:vm` runs, gets an error that it can catch.
static JSValue vm_take_if_there(JSContext *ctx, void (*use)(void), _Atomic bool *is_there, LkValue (*create)(JSContext *ctx), const char *name, const char *keep)
{
    use();
    if (atomic_load_explicit(is_there, memory_order_relaxed))
        return vm_take(ctx, create);
    (void)Lokma__throwForPart(ctx, name, keep);
    return JS_EXCEPTION;
}

static JSValue vm_create_object(JSContext *ctx, LkRealmObject object)
{
    switch (object) {
    case LK_REALM_BUN:
        return vm_take_if_there(ctx, lk_bun_object_use, &vm_has_bun, createBunObject, "Bun", "g:Bun");
    case LK_REALM_FILE:
        return vm_take_if_there(ctx, lk_file_class_use, &vm_has_file, createJSDOMFileConstructor, "File", "g:File");
    case LK_REALM_CRYPTO:
        return vm_take_if_there(ctx, lk_crypto_use, &vm_has_crypto, CryptoObject__create, "crypto", "g:crypto");
    case LK_REALM_NAVIGATOR:
        return vm_create_navigator(ctx);
    case LK_REALM_PERFORMANCE: {
        LkRuntime *runtime = lk_runtime(ctx);
        size_t mark = lk_scope_open(runtime);
        JSValue performance = lk_dup(Bun__Bindgen__PerformanceMemberFunction__createForRealm(ctx));
        lk_scope_close(runtime, mark);
        return performance;
    }
    case LK_REALM_PROCESS:
        return vm_take(ctx, createProcessObject);
    case LK_REALM_CONSOLE:
        return vm_create_console(ctx);
    case LK_REALM_UTIL_INSPECT:
        return vm_create_util_inspect(ctx);
    case LK_REALM_STYLIZE_WITH_COLOR:
        return vm_create_stylize_with_color(ctx);
    case LK_REALM_STYLIZE_WITH_NO_COLOR:
        return vm_take_builtin(ctx, "stylizeWithNoColor");
    default:
        abort();
    }
}

JSValue lk_realm_object(JSContext *ctx, LkRealmObject object)
{
    JSContext *owner = lk_realm_default(ctx);
    VmRealm *realm = vm_realm(owner);
    if (JS_IsUndefined(realm->objects[object])) {
        JSValue made = vm_create_object(owner, object);
        if (JS_IsException(made))
            return made;
        if (JS_IsUndefined(realm->objects[object]))
            realm->objects[object] = made;
        else
            JS_FreeValue(ctx, made);
    }
    return js_dup(realm->objects[object]);
}

LkValue Zig__GlobalObject__performanceObject(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_PERFORMANCE));
}

LkValue Zig__GlobalObject__utilInspectFunction(JSContext *ctx)
{
    return lk_own(ctx, lk_realm_object(ctx, LK_REALM_UTIL_INSPECT));
}

static LkValue vm_inspect_options(JSContext *ctx, uint32_t max_depth, bool colors)
{
    JSValue stylize = lk_realm_object(ctx, colors ? LK_REALM_STYLIZE_WITH_COLOR : LK_REALM_STYLIZE_WITH_NO_COLOR);
    if (JS_IsException(stylize))
        return LK_EMPTY;
    JSValue options = JS_NewObject(ctx);
    if (JS_IsException(options)) {
        JS_FreeValue(ctx, stylize);
        return LK_EMPTY;
    }
    LkValue result = lk_own(ctx, options);
    if (JS_DefinePropertyValueStr(ctx, options, "stylize", stylize, JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, options, "depth", JS_NewUint32(ctx, max_depth), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, options, "colors", JS_NewBool(ctx, colors), JS_PROP_C_W_E) < 0)
        return LK_EMPTY;
    return result;
}

LkValue JSC__JSValue__callCustomInspectFunction(JSContext *ctx, LkValue function, LkValue this_value, uint32_t depth, uint32_t max_depth, bool colors)
{
    LkValue arguments[3] = { lk_peek(JS_NewUint32(ctx, depth)) };
    if (lk_buffer_is_inspect_function(function)) {
        arguments[1] = lk_own(ctx, JS_NewObject(ctx));
        return arguments[1] == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, this_value, 2, arguments);
    }
    arguments[1] = vm_inspect_options(ctx, max_depth, colors);
    if (arguments[1] == LK_EMPTY)
        return LK_EMPTY;
    arguments[2] = Zig__GlobalObject__utilInspectFunction(ctx);
    return arguments[2] == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, this_value, 3, arguments);
}

static LkValue vm_gc(JSContext *ctx, LkCallFrame *frame)
{
    Bun__gc(lk_runtime(ctx)->bun_vm, true);
    return LK_UNDEFINED;
}

void JSC__JSGlobalObject__addGc(JSContext *ctx)
{
    static const LkLazyProperty gc = { "gc", LK_LAZY_FUNCTION, VM_HIDDEN, 0, .function = vm_gc };
    if (lk_lazy_define(ctx, ctx->global_obj, &gc, 1) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

#define X(name, specifier) { #name, LK_LAZY_BUILTIN_MODULE, VM_CALLABLE, 0, .text = specifier }
static const LkLazyProperty vm_module_globals[] = {
    X(ffi, "bun:ffi"),
    X(assert, "node:assert"),
    X(async_hooks, "node:async_hooks"),
    X(child_process, "node:child_process"),
    X(cluster, "node:cluster"),
    X(dgram, "node:dgram"),
    X(diagnostics_channel, "node:diagnostics_channel"),
    X(dns, "node:dns"),
    X(domain, "node:domain"),
    X(events, "node:events"),
    X(fs, "node:fs"),
    X(http, "node:http"),
    X(http2, "node:http2"),
    X(https, "node:https"),
    X(inspector, "node:inspector"),
    X(net, "node:net"),
    X(os, "node:os"),
    X(path, "node:path"),
    X(perf_hooks, "node:perf_hooks"),
    X(punycode, "node:punycode"),
    X(querystring, "node:querystring"),
    X(readline, "node:readline"),
    X(stream, "node:stream"),
    X(sys, "node:util"),
    X(timers, "node:timers"),
    X(tls, "node:tls"),
    X(trace_events, "node:trace_events"),
    X(tty, "node:tty"),
    X(url, "node:url"),
    X(util, "node:util"),
    X(v8, "node:v8"),
    X(vm, "node:vm"),
    X(wasi, "node:wasi"),
    X(sqlite, "bun:sqlite"),
    X(worker_threads, "node:worker_threads"),
    X(zlib, "node:zlib"),
    X(constants, "node:constants"),
    X(string_decoder, "node:string_decoder"),
    X(buffer, "node:buffer"),
    X(jsc, "bun:jsc"),
};
#undef X

void Bun__ExposeNodeModuleGlobals(JSContext *ctx)
{
    if (lk_lazy_define(ctx, ctx->global_obj, vm_module_globals, countof(vm_module_globals)) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

#define VM_REPL_PROTOTYPE_DEPTH 40000

LkValue Bun__REPL__evaluate(JSContext *ctx, const unsigned char *source, size_t source_length, const unsigned char *filename, size_t filename_length, LkValue *exception)
{
    char *text = js_strndup(ctx, (const char *)source, source_length);
    char *name = filename_length ? js_strndup(ctx, (const char *)filename, filename_length) : js_strdup(ctx, "[repl]");
    JSValue result = text && name ? JS_Eval(ctx, text, source_length, name, JS_EVAL_TYPE_GLOBAL) : JS_EXCEPTION;
    js_free(ctx, name);
    js_free(ctx, text);
    if (!JS_IsException(result))
        return lk_own(ctx, result);
    JSValue error = JS_GetException(ctx);
    *exception = lk_own(ctx, js_dup(error));
    if (JS_DefinePropertyValueStr(ctx, ctx->global_obj, "_error", error, JS_PROP_C_W_E) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    return LK_UNDEFINED;
}

static bool vm_repl_completion(JSContext *ctx, JSValueConst completions, uint32_t *count, JSValueConst seen, JSAtom atom, const uint8_t *prefix, size_t prefix_length)
{
    if (atom == JS_ATOM_NULL || JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_STRING || JS_GetOwnProperty(ctx, NULL, seen, atom))
        return true;
    if (JS_DefinePropertyValue(ctx, seen, atom, JS_TRUE, 0) < 0)
        return false;
    size_t length;
    const char *name = JS_AtomToCStringLen(ctx, &length, atom);
    if (!name)
        return false;
    bool is_wanted = length >= prefix_length && !memcmp(name, prefix, prefix_length);
    JS_FreeCString(ctx, name);
    if (!is_wanted)
        return true;
    JSValue text = JS_AtomToString(ctx, atom);
    return !JS_IsException(text) && JS_DefinePropertyValueUint32(ctx, completions, (*count)++, text, JS_PROP_C_W_E) >= 0;
}

static bool vm_repl_own_completions(JSContext *ctx, JSValueConst completions, uint32_t *count, JSValueConst seen, JSValueConst object, const uint8_t *prefix, size_t prefix_length)
{
    JSObject *native = JS_VALUE_GET_OBJ(object);
    const JSClassExoticMethods *exotic = ctx->rt->class_array[native->class_id].exotic;
    bool succeeded = true;
    if (native->is_exotic && exotic && exotic->get_own_property_names) {
        JSPropertyEnum *names = NULL;
        uint32_t length = 0;
        if (JS_GetOwnPropertyNames(ctx, &names, &length, object, JS_GPN_STRING_MASK) < 0)
            return false;
        for (uint32_t i = 0; succeeded && i < length; i++)
            succeeded = vm_repl_completion(ctx, completions, count, seen, names[i].atom, prefix, prefix_length);
        JS_FreePropertyEnum(ctx, names, length);
        return succeeded;
    }
    for (int i = 0; succeeded && i < native->shape->prop_count; i++)
        succeeded = vm_repl_completion(ctx, completions, count, seen, get_shape_prop(native->shape)[i].atom, prefix, prefix_length);
    return succeeded;
}

static JSValue vm_repl_completions(JSContext *ctx, JSValueConst target, const uint8_t *prefix, size_t prefix_length)
{
    JSValue object = JS_IsUndefined(target) || JS_IsNull(target) || JS_IsUninitialized(target) ? js_dup(ctx->global_obj) : JS_ToObject(ctx, target);
    if (JS_IsException(object))
        return object;
    JSValue seen = JS_NewObjectProto(ctx, JS_NULL);
    JSValue completions = JS_NewArray(ctx);
    bool succeeded = !JS_IsException(seen) && !JS_IsException(completions);
    uint32_t count = 0;
    for (unsigned depth = 0; succeeded && JS_IsObject(object) && depth <= VM_REPL_PROTOTYPE_DEPTH; depth++) {
        succeeded = vm_repl_own_completions(ctx, completions, &count, seen, object, prefix, prefix_length);
        if (!succeeded)
            break;
        JSValue prototype = JS_GetPrototype(ctx, object);
        JS_FreeValue(ctx, object);
        object = prototype;
        succeeded = !JS_IsException(object);
    }
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, seen);
    if (!succeeded) {
        JS_FreeValue(ctx, completions);
        return JS_EXCEPTION;
    }
    return completions;
}

LkValue Bun__REPL__getCompletions(JSContext *ctx, LkValue target, const unsigned char *prefix, size_t prefix_length)
{
    JSValue completions = vm_repl_completions(ctx, lk_decode(target), prefix, prefix_length);
    if (!JS_IsException(completions))
        return lk_own(ctx, completions);
    JS_FreeValue(ctx, JS_GetException(ctx));
    return LK_UNDEFINED;
}

LkValue Bun__REPL__getProperty(JSContext *ctx, LkValue base, const unsigned char *name, size_t name_length)
{
    JSValueConst target = lk_decode(base);
    if (JS_IsUndefined(target) || JS_IsNull(target) || JS_IsUninitialized(target))
        return LK_UNDEFINED;
    JSAtom atom = JS_NewAtomLen(ctx, (const char *)name, name_length);
    JSValue object = atom == JS_ATOM_NULL ? JS_EXCEPTION : JS_ToObject(ctx, target);
    JSValue value = JS_IsException(object) ? JS_EXCEPTION : JS_GetProperty(ctx, object, atom);
    JS_FreeValue(ctx, object);
    JS_FreeAtom(ctx, atom);
    if (!JS_IsException(value))
        return lk_own(ctx, value);
    JS_FreeValue(ctx, JS_GetException(ctx));
    return LK_UNDEFINED;
}

void Bun__REPL__setupGlobalRequire(JSContext *ctx, const unsigned char *cwd, size_t cwd_length)
{
    JSValue dirname = lk_new_utf8(ctx, (const char *)cwd, cwd_length);
    JSValue filename = JS_IsException(dirname) ? JS_EXCEPTION : JS_ConcatString(ctx, js_dup(dirname), JS_NewString(ctx, "/[repl]"));
    if (!JS_IsException(filename))
        lk_module_define_repl_scope(ctx, filename, dirname);
    JS_FreeValue(ctx, filename);
    JS_FreeValue(ctx, dirname);
}

void Bun__preExecutionBootstrap(JSContext *ctx)
{
    JSValue module = vm_builtin_module(ctx, "internal:process/pre_execution");
    if (!JS_IsException(module)) {
        JS_FreeValue(ctx, module);
        return;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    Bun__reportError(ctx, lk_own(ctx, JS_GetException(ctx)));
    lk_scope_close(runtime, mark);
}

void Bun__loadNodeWorkerThreadsModule(JSContext *ctx)
{
    JS_FreeValue(ctx, vm_builtin_module(lk_realm_default(ctx), "node:worker_threads"));
}

static bool vm_option_value(const char *entry, const char *name, const char **value)
{
    size_t length = strlen(name);
    if (strncmp(entry, name, length) || entry[length] != '=')
        return false;
    *value = entry + length + 1;
    return true;
}

static bool vm_parse_size(const char *text, size_t *size)
{
    char *end;
    if (*text < '0' || *text > '9')
        return false;
    errno = 0;
    *size = strtoull(text, &end, 10);
    return !*end && !errno;
}

static bool vm_parse_bool(const char *text, bool *value)
{
    *value = !strcasecmp(text, "true") || !strcasecmp(text, "yes") || !strcmp(text, "1");
    return *value || !strcasecmp(text, "false") || !strcasecmp(text, "no") || !strcmp(text, "0");
}

/// Reads the options that mean something to this engine from the environment: `BUN_JSC_maxPerThreadStackUsage`,
/// `BUN_JSC_useGC`, `BUN_JSC_useTailCalls`, `BUN_JSC_useTemporal`, `BUN_JSC_useWasm`, `BUN_JSC_useAwaitDictionary`, `BUN_JSC_useSamplingProfiler`,
/// `BUN_JSC_samplingProfilerPath` and `BUN_JSC_sampleInterval`. The others steer parts of JavaScriptCore that do not exist here and are
/// passed over.
void JSCInitialize(const char *const *envp, size_t envc, void (*on_invalid)(VmText entry), bool eval_mode, bool one_shot, bool short_lived_globals, bool runs_compiled_code, bool locks_builtins, bool is_compiler)
{
    for (size_t i = 0; i < envc; i++) {
        const char *entry = envp[i];
        const char *value;
        if (strncmp(entry, "BUN_JSC_", 8))
            continue;
        if (vm_option_value(entry + 8, "maxPerThreadStackUsage", &value)) {
            size_t usage;
            if (vm_parse_size(value, &usage))
                vm_option_stack_usage = usage;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "useGC", &value)) {
            bool collects;
            if (vm_parse_bool(value, &collects))
                vm_option_keeps_garbage = !collects;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "useTailCalls", &value)) {
            bool uses;
            if (!vm_parse_bool(value, &uses))
                on_invalid((VmText){ entry, strlen(entry) });
            else if (!uses)
                lk_error_keep_tail_frames();
        } else if (vm_option_value(entry + 8, "useTemporal", &value)) {
            bool uses;
            if (vm_parse_bool(value, &uses))
                vm_option_without_temporal = !uses;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "useWasm", &value)) {
            bool uses;
            if (vm_parse_bool(value, &uses))
                vm_option_without_wasm = !uses;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "useAwaitDictionary", &value)) {
            bool uses;
            if (vm_parse_bool(value, &uses))
                vm_option_without_await_dictionary = !uses;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "useSamplingProfiler", &value)) {
            bool uses;
            if (vm_parse_bool(value, &uses))
                vm_option_samples = uses;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        } else if (vm_option_value(entry + 8, "samplingProfilerPath", &value)) {
            free(vm_option_samples_directory);
            vm_option_samples_directory = strdup(value);
        } else if (vm_option_value(entry + 8, "sampleInterval", &value)) {
            size_t microseconds;
            if (vm_parse_size(value, &microseconds) && microseconds <= UINT32_MAX)
                vm_option_sample_interval_us = microseconds;
            else
                on_invalid((VmText){ entry, strlen(entry) });
        }
    }
}

static _Noreturn void vm_give_up(JSContext *ctx, const char *what)
{
    fprintf(stderr, "Failed to %s.\n", what);
    if (ctx && JS_HasException(ctx)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        fprintf(stderr, "%s\n", text ? text : "out of memory");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    abort();
}

/// What the engine puts on `globalThis` and Bun does not have there.
static bool vm_remove_engine_globals(JSContext *ctx)
{
    JSAtom internal_error = JS_NewAtom(ctx, "InternalError");
    bool removed = JS_DeleteProperty(ctx, ctx->global_obj, internal_error, 0) >= 0
        && JS_DeleteProperty(ctx, ctx->global_obj, JS_ATOM_Symbol_toStringTag, 0) >= 0;
    JS_FreeAtom(ctx, internal_error);
    return removed;
}

static bool vm_define_keyed_promises(JSContext *ctx)
{
    return vm_option_without_await_dictionary || lk_language_define_keyed_promises(ctx);
}

static LkValue vm_require_map(JSContext *ctx)
{
    return lk_own(ctx, lk_module_require_map(ctx));
}

static bool vm_define_natives(JSContext *ctx)
{
    static const LkLazyProperty natives[] = {
#define F(name, arity, call) { #name, LK_LAZY_FUNCTION, JS_PROP_ENUMERABLE, arity, .function = call },
#define V(name, flags, create) { #name, LK_LAZY_VALUE, JS_PROP_ENUMERABLE, 0, .value = create },
#define O(name, flags, which) { #name, LK_LAZY_OBJECT, JS_PROP_ENUMERABLE, 0, .object = which },
#define C(name, flags) V(name, flags, get##name##Constructor)
        VM_GLOBALS(F, F, V, V, O, C)
        V(processBindingConstants, 0, ProcessBindingConstants__create)
        V(requireMap, 0, vm_require_map)
#undef F
#undef V
#undef O
#undef C
    };
    LkValue object = lk_builtins_natives(ctx);
    return object != LK_EMPTY && lk_lazy_define(ctx, lk_decode(object), natives, countof(natives)) >= 0;
}

static bool vm_define_temporal_date(JSContext *ctx)
{
    if (!vm_option_without_temporal)
        return lk_temporal_define_date(ctx);
    JSAtom temporal = JS_NewAtom(ctx, "Temporal");
    bool removed = JS_DeleteProperty(ctx, ctx->global_obj, temporal, 0) >= 0;
    JS_FreeAtom(ctx, temporal);
    return removed;
}

bool lk_vm_define_temporal(JSContext *ctx)
{
    static const LkLazyProperty temporal[] = { { "Temporal", LK_LAZY_VALUE, VM_HIDDEN, 0, .value = lk_temporal_object } };
    return lk_lazy_define(ctx, ctx->global_obj, temporal, countof(temporal)) >= 0 && vm_define_temporal_date(ctx);
}

static bool vm_define_globals(JSContext *ctx)
{
    JSValueConst global = ctx->global_obj;
    JSValue getter = lk_new_host_function(ctx, "get", 0, vm_get_self, false);
    JSValue setter = lk_new_host_function(ctx, "set", 0, vm_set_self, false);
    return !JS_IsException(vm_define_accessor(ctx, global, "self", getter, setter, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE))
        && lk_lazy_define(ctx, global, vm_globals, countof(vm_globals)) >= 0
        && lk_intl_define(ctx)
        && lk_wasm_define(ctx)
        && lk_lazy_define(ctx, global, vm_more_globals, countof(vm_more_globals)) >= 0
        && vm_define_temporal_date(ctx);
}

uint32_t *Bun__coverageCounters(size_t *length);
void Bun__enableCoverageCounters(void);

/// The array that the code of `bun test --coverage` counts in, as a global of `ctx`. Nothing where coverage is off.
bool lk_coverage_define_counters(JSContext *ctx)
{
    size_t length = 0;
    uint32_t *counters = Bun__coverageCounters(&length);
    if (!counters)
        return true;
    JSValue buffer = JS_NewArrayBuffer(ctx, (uint8_t *)counters, length * sizeof(*counters), 0, NULL, NULL, false);
    if (JS_IsException(buffer))
        return false;
    JSValue array = JS_NewTypedArray(ctx, 1, (JSValueConst *)&buffer, JS_TYPED_ARRAY_UINT32);
    JS_FreeValue(ctx, buffer);
    return !JS_IsException(array) && JS_DefinePropertyValueStr(ctx, ctx->global_obj, "__lokmaCoverage", array, 0) >= 0;
}

/// Turns `bun test --coverage` on: the realms that there are and those to come get the counters.
void JSC__VM__enableControlFlowProfiler(JSRuntime *rt)
{
    Bun__enableCoverageCounters();
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (lk_context(ctx) && !lk_coverage_define_counters(ctx))
            vm_give_up(ctx, "set up code coverage");
    }
}

/// Without the default realm there is no program, so a failure ends the process. Any other realm is NULL then, with the
/// exception pending if there is one.
static JSContext *vm_create_realm(JSRuntime *rt, uint32_t identifier, bool is_default)
{
    JSContext *ctx = lk_context_create(rt, lk_runtime_of(rt)->bun_vm);
    if (!ctx && !is_default)
        return NULL;
    if (!ctx)
        vm_give_up(NULL, "allocate JavaScript global object. Did your computer run out of memory?");
    LkRuntime *runtime = lk_runtime_of(rt);
    size_t mark = lk_scope_open(runtime);
    VmRealm *realm = vm_realm(ctx);
    realm->is_bun = true;
    realm->dom_context = Bun__Bindgen__DomContextNative__createForRealm(ctx, identifier);
    if (!vm_runtime(rt)->realm)
        vm_runtime(rt)->realm = ctx;
    if (!json_install(ctx) || !collation_install(ctx) || !intl_format_install(ctx) || !vm_remove_engine_globals(ctx) || !vm_define_keyed_promises(ctx) || !vm_keep_weak_ref_targets(ctx) || !lk_builtins_init(ctx) || !vm_define_natives(ctx) || !vm_define_globals(ctx) || !lk_coverage_define_counters(ctx)) {
        if (is_default)
            vm_give_up(ctx, "set up the JavaScript global object");
        lk_scope_close(runtime, mark);
        lk_context_destroy(ctx);
        return NULL;
    }
    lk_error_install(ctx);
    lk_module_install(ctx);
    lk_node_vm_name_sources(ctx);
    if (is_default) {
        vm_runtime(rt)->realm = ctx;
        Bun__setDefaultGlobalObject(ctx);
    }
    lk_scope_close(runtime, mark);
    return ctx;
}

/// The hooks of the engine that the making of a realm sets for the whole engine instance. A realm that is made while the
/// program runs must leave those of `node:vm`, of a compiled executable and of a running `timeout` in place.
typedef struct VmHooks {
    bool normalize_has_attributes;
    bool loader_has_attributes;
    JSModuleNormalizeFunc *normalize;
    JSModuleLoaderFunc *loader;
    JSModuleCheckSupportedImportAttributes *check_attributes;
    void *loader_opaque;
    JSImportCallFunc *import_call;
    void *import_call_opaque;
    JSImportMetaFunc *import_meta;
    void *import_meta_opaque;
    JSDynamicCodeHooks dynamic_code;
    void *dynamic_code_opaque;
    JSInterruptHandler *interrupt;
    void *interrupt_opaque;
} VmHooks;

static VmHooks vm_hooks_save(const JSRuntime *rt)
{
    return (VmHooks){
        .normalize_has_attributes = rt->module_normalize_has_attr,
        .loader_has_attributes = rt->module_loader_has_attr,
        .normalize = rt->normalize_u.module_normalize_func,
        .loader = rt->u.module_loader_func,
        .check_attributes = rt->module_check_attrs,
        .loader_opaque = rt->module_loader_opaque,
        .import_call = rt->import_call,
        .import_call_opaque = rt->import_call_opaque,
        .import_meta = rt->import_meta,
        .import_meta_opaque = rt->import_meta_opaque,
        .dynamic_code = rt->dynamic_code_hooks,
        .dynamic_code_opaque = rt->dynamic_code_hooks_opaque,
        .interrupt = rt->interrupt_handler,
        .interrupt_opaque = rt->interrupt_opaque,
    };
}

static void vm_hooks_restore(JSRuntime *rt, const VmHooks *hooks)
{
    rt->module_normalize_has_attr = hooks->normalize_has_attributes;
    rt->module_loader_has_attr = hooks->loader_has_attributes;
    rt->normalize_u.module_normalize_func = hooks->normalize;
    rt->u.module_loader_func = hooks->loader;
    rt->module_check_attrs = hooks->check_attributes;
    rt->module_loader_opaque = hooks->loader_opaque;
    JS_SetImportCallFunc(rt, hooks->import_call, hooks->import_call_opaque);
    JS_SetImportMetaFunc(rt, hooks->import_meta, hooks->import_meta_opaque);
    rt->dynamic_code_hooks = hooks->dynamic_code;
    rt->dynamic_code_hooks_opaque = hooks->dynamic_code_opaque;
    JS_SetInterruptHandler(rt, hooks->interrupt, hooks->interrupt_opaque);
}

/// A realm of Bun beside the default one. NULL if it cannot be made, with the exception pending if there is one.
static JSContext *vm_create_other_realm(JSRuntime *rt, uint32_t identifier)
{
    VmHooks hooks = vm_hooks_save(rt);
    JSContext *ctx = vm_create_realm(rt, identifier, false);
    vm_hooks_restore(rt, &hooks);
    return ctx;
}

JSContext *lk_realm_create_shadow(JSContext *from)
{
    if (!vm_realm(from)->is_bun)
        return lk_node_vm_create_shadow(from);
    JSContext *ctx = vm_create_other_realm(from->rt, Bun__Bindgen__DomContextNative__generateIdentifier());
    if (ctx)
        lk_realm_derive(ctx, from);
    else if (!JS_HasException(from))
        JS_ThrowOutOfMemory(from);
    return ctx;
}

/// A second realm with the globals of Bun does not become the default one: what is loaded into it is not a test file's,
/// and lives as long as the runtime, through `bun test --isolate`.
JSContext *lk_realm_lasting(JSContext *ctx)
{
    VmRuntime *vm = vm_runtime(ctx->rt);
    if (!vm->lasting_realm) {
        vm->lasting_realm = vm_create_other_realm(ctx->rt, VM_CONTEXT_OF_MACROS);
        if (!vm->lasting_realm)
            vm_give_up(ctx, "set up the JavaScript global object");
    }
    return vm->lasting_realm;
}

static _Atomic bool vm_has_profiler;

/// Says that the profiler is there. A cut leaves this function out together with it, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`).
__attribute__((noinline)) void lk_profiler_use(void)
{
    atomic_store_explicit(&vm_has_profiler, true, memory_order_relaxed);
}

/// `BUN_JSC_useSamplingProfiler` is for whoever starts the program. Without a profiler it says so once, and the program runs.
static void vm_sample_from_start(JSContext *ctx)
{
    lk_profiler_use();
    if (atomic_load_explicit(&vm_has_profiler, memory_order_relaxed)) {
        lk_profiler_sample_from_start(ctx, vm_option_samples_directory, vm_option_sample_interval_us);
        return;
    }
    vm_option_samples = false;
    fputs("warn: BUN_JSC_useSamplingProfiler is ignored by this executable, because the profiler was left out. To keep it, build with --keep=bun:jsc\n", stderr);
}

JSContext *Zig__GlobalObject__create(int32_t context_id, bool mini_mode, bool eval_mode, uint8_t worker_kind)
{
    JSRuntime *rt = lk_runtime_create(Bun__getVM());
    VmRuntime *vm = vm_runtime(rt);
    vm->is_small = mini_mode;
    vm->is_for_eval = eval_mode && context_id != VM_CONTEXT_OF_MACROS && context_id <= 1;
    vm_begin_cycle(rt, vm);
    lk_measure_stack(rt);
    JS_SetCanBlock(rt, true);
    lk_promise_install(rt);
    lk_atomics_install(rt);
    JSContext *ctx = vm_create_realm(rt, context_id == VM_CONTEXT_OF_MACROS || context_id > 1 ? context_id : 1, true);
    if (vm_option_samples)
        vm_sample_from_start(ctx);
    return ctx;
}

/// The realm of the next test file of `bun test --isolate`, in place of `old`. Addons outlive a realm, so their
/// environments go on to the new one.
JSContext *Zig__GlobalObject__createForTestIsolation(JSContext *old)
{
    uint32_t identifier = Bun__Bindgen__DomContextNative__giveUpIdentifier(vm_realm(old)->dom_context);
    JSContext *ctx = vm_create_realm(old->rt, identifier, true);
    lk_process_share_env(ctx, old);
    lk_plugins_clear(old);
    lk_module_clear(old);
    if (JS_HasException(old))
        JS_FreeValue(old, JS_GetException(old));
    lk_napi_move_environments(ctx, old);
    lk_context_destroy(old);
    return ctx;
}

static void vm_retire(JSContext *ctx)
{
    lk_context_retire(ctx);
    lk_drop_jobs_of(ctx->rt, ctx);
    lk_promise_forget_realm(ctx);
}

void Zig__GlobalObject__retireDerivedRealmsForTestIsolation(JSContext *ctx)
{
    Lokma__WebView__retireForTestIsolation(ctx);
    lk_promise_drop_later_cleanups(ctx);
    uint32_t serial = vm_realm(ctx)->serial;
    struct list_head *el;
    list_for_each(el, &ctx->rt->context_list) {
        JSContext *derived = list_entry(el, JSContext, link);
        if (!lk_context(derived))
            continue;
        if (lk_context_host(derived) == ctx && derived != ctx)
            lk_drop_jobs_of(ctx->rt, derived);
        else if (vm_realm(derived)->derived_from == serial)
            vm_retire(derived);
    }
}

void Zig__GlobalObject__retireForTestIsolation(JSContext *ctx)
{
    vm_retire(ctx);
    Zig__GlobalObject__retireDerivedRealmsForTestIsolation(ctx);
}

void Zig__GlobalObject__stopActiveDOMObjectsForTestIsolation(JSContext *ctx)
{
    Lokma__WebView__retireForTestIsolation(ctx);
    Bun__Bindgen__DomContextNative__prepareForDestruction(ctx, vm_realm(ctx)->dom_context);
}

void JSC__JSGlobalObject__reload(JSContext *ctx)
{
    lk_module_clear(ctx);
    if (JS_HasException(ctx))
        return;
    lk_module_let_go_of_old(ctx);
    if (++vm_realm(ctx)->reloads % 2 == 0)
        vm_collect(ctx->rt);
}

static void vm_prepare_for_destruction(JSContext *ctx)
{
    const void *dom_context = vm_realm(ctx)->dom_context;
    lk_discard_jobs(ctx);
    Bun__Bindgen__DomContextNative__markTerminating(dom_context);
    Bun__Bindgen__DomContextNative__prepareForDestruction(ctx, dom_context);
}

/// The lasting realm stops with the default one, while the event loop still waits for what the two close.
void Zig__GlobalObject__prepareForDestruction(JSContext *ctx)
{
    JSContext *lasting = vm_runtime(ctx->rt)->lasting_realm;
    vm_prepare_for_destruction(ctx);
    if (lasting)
        vm_prepare_for_destruction(lasting);
}

void Zig__GlobalObject__forbidExecution(JSContext *ctx)
{
    lk_discard_jobs(ctx);
    lk_module_clear(ctx);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    lk_forbid_execution(ctx->rt);
    JSC__VM__notifyNeedTermination(ctx->rt);
}

static bool vm_has_native_part(const LkRuntime *runtime, const JSObject *object)
{
    for (const LkClass *class_info = runtime->classes; class_info; class_info = class_info->next)
        if (class_info->id == object->class_id)
            return object->u.opaque;
    return false;
}

/// The objects of the engine that have a native part, or the realms with `realms`. The caller owns the list and one
/// reference to each.
static JSValue *vm_list_natives(LkRuntime *runtime, bool realms, size_t *length)
{
    JSValue *list = NULL;
    size_t capacity = 0;
    *length = 0;
    struct list_head *el;
    list_for_each(el, &runtime->rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        JSObject *object = (JSObject *)header;
        if (realms ? object->class_id != runtime->realm_class || !object->u.opaque : !vm_has_native_part(runtime, object))
            continue;
        if (*length == capacity) {
            capacity = capacity ? capacity * 2 : 64;
            list = realloc(list, capacity * sizeof(JSValue));
            if (!list)
                abort();
        }
        list[(*length)++] = js_dup(JS_MKPTR(JS_TAG_OBJECT, object));
    }
    return list;
}

/// `process.exit()` ends the engine below frames of JavaScript that never go on. They keep what they refer to, so the
/// native part of each object and the state of each realm end here, before their objects.
static void vm_finalize_below_frames(LkRuntime *runtime)
{
    JSRuntime *rt = runtime->rt;
    size_t length;
    runtime->depth = 0;
    lk_pool_drain(runtime, 0);
    JSValue *instances = vm_list_natives(runtime, false, &length);
    size_t mark = lk_scope_open(runtime);
    for (size_t i = 0; i < length; i++) {
        lk_instance_finalizer(rt, instances[i]);
        JS_SetOpaque(instances[i], NULL);
    }
    lk_scope_close(runtime, mark);
    for (size_t i = 0; i < length; i++)
        JS_FreeValueRT(rt, instances[i]);
    free(instances);
    JSValue *realms = vm_list_natives(runtime, true, &length);
    for (size_t i = 0; i < length; i++) {
        LkContext *context = JS_GetOpaque(realms[i], runtime->realm_class);
        JS_SetContextOpaque(context->ctx, NULL);
        lk_realm_finalizer(rt, realms[i]);
        JS_SetOpaque(realms[i], NULL);
        JS_FreeValueRT(rt, realms[i]);
    }
    free(realms);
}

/// Frees the engine instance. The DOM context goes last, after everything that could still ask for it.
static void vm_destroy(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    LkRuntime *runtime = lk_runtime_of(rt);
    const void *dom_context = vm_realm(ctx)->dom_context;
    JSContext *lasting = vm_runtime(rt)->lasting_realm;
    const void *lasting_dom_context = lasting ? vm_realm(lasting)->dom_context : NULL;
    Bun__Bindgen__DomContextNative__ref(dom_context);
    runtime->settling = false;
    if (lasting) {
        Bun__Bindgen__DomContextNative__ref(lasting_dom_context);
        lk_context_destroy(lasting);
    }
    lk_context_destroy(ctx);
    if (rt->current_stack_frame)
        vm_finalize_below_frames(runtime);
    int64_t left = lk_runtime_destroy(rt);
    if (getenv("LOKMA_REPORT_LEFT_OBJECTS"))
        fprintf(stderr, "lokma: %" PRId64 " objects left at exit\n", left);
    if (lasting)
        Bun__Bindgen__DomContextNative__deref(lasting_dom_context);
    Bun__Bindgen__DomContextNative__deref(dom_context);
}

void Zig__GlobalObject__destructOnExit(JSContext *ctx)
{
    vm_destroy(ctx);
}

void WebWorker__teardownJSCVM(JSContext *ctx)
{
    vm_destroy(ctx);
}
