#include "../builtins.h"
#include "napi.h"

#include <dlfcn.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(napi_value) == sizeof(LkValue), "a napi_value is the handle of the value");

const void *Bun__VmHandle__retain(void *bun_vm);
void Bun__VmHandle__release(const void *handle);
bool Bun__VmHandle__scriptAllowed(const void *handle);
bool JSC__VM__executionForbidden(JSRuntime *rt);
void JSC__VM__reportExtraMemory(JSRuntime *rt, size_t size);
void JSC__JSObject__markAsUntransferable(LkValue object, JSContext *ctx);
LkValue JSBuffer__prototype(JSContext *ctx);
void Bun__reportUnhandledError(JSContext *ctx, LkValue error);

void Bun__napi_register_cleanup_zig(napi_env env);
void Bun__napi_enqueue_finalizer(napi_env env, napi_finalize callback, void *data, void *hint);
void Bun__napi_threadsafe_function_env_teardown(napi_env env, void *function);
void Bun__napi_run_finalizers_after_teardown_wait(napi_env env);
void Bun__napi_suppress_crash_on_abort_if_desired(void);

size_t Bun__encoding__writeLatin1(const uint8_t *input, size_t length, uint8_t *out, size_t out_length, uint8_t encoding);
size_t Bun__encoding__writeUTF16(const uint16_t *input, size_t length, uint8_t *out, size_t out_length, uint8_t encoding);
size_t Bun__encoding__byteLengthLatin1AsUTF8(const uint8_t *input, size_t length);
size_t Bun__encoding__byteLengthUTF16AsUTF8(const uint16_t *input, size_t length);

uint8_t Bun__codeGenerationFromStrings(void);
bool Bun__VM__allowAddons(void *bun_vm);
/// `src/runtime/removed_feature.rs`
bool Lokma__throwsWithoutNativeAddons(JSContext *ctx);
BunString Bun__resolveEmbeddedNodeFile(const BunString *path);
bool Bun__loadLibrariesBesideAddon(const BunString *name, const BunString *written_path);
BunString Bun__describeUnusableTmpdir(const BunString *path, bool is_written);
BunString URL__pathFromFileURL(const BunString *url);
void *CrashHandler__beginDlOpenAction(const char *path);
void CrashHandler__endDlOpenAction(void *action);
extern _Atomic(size_t) Bun__napi_module_register_count;
extern _Atomic(size_t) Bun__process_dlopen_count;

bool Bun__JSValue__isAsyncContextFrame(LkValue value);
LkValue lk_call_with_async_context(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv);

void lk_napi_move_environments(JSContext *to, JSContext *from);

/// The order of the encodings in `Encoding` (`src/runtime/node/types.rs`).
enum {
    NAPI_ENCODING_UTF8 = 0,
    NAPI_ENCODING_UTF16LE = 2,
    NAPI_ENCODING_LATIN1 = 3,
};

/// `CodeGenerationFromStrings::Strict` of `bun_core`: no way to run a string, not through native code either.
enum {
    NAPI_STRINGS_NEVER_RUN = 2,
};

/// The version of a module that names none, and the one of `bun:ffi`.
enum {
    NAPI_VERSION_OF_PLAIN_MODULE = 8,
    NAPI_VERSION_OF_FFI = 9,
};

/// A finalizer that the end of an environment calls, part of whatever it finalizes. The last one that was added is
/// called first.
typedef struct NapiBound {
    struct list_head link;
    napi_finalize function;
    void *data;
    void *hint;
    bool linked;
} NapiBound;

typedef struct NapiHook {
    struct list_head link;
    void (*sync)(void *);
    napi_async_cleanup_hook async;
    napi_async_cleanup_hook_handle handle;
    void *data;
    uint64_t counter;
} NapiHook;

struct napi_async_cleanup_hook_handle__ {
    napi_env env;
};

typedef struct NapiRef {
    struct list_head link;
    struct list_head pending;
    napi_env env;
    LkValue value;
    uint32_t count;
    bool holds;
    bool is_eternal;
    bool is_owned_by_runtime;
    bool is_wrap;
    NapiWatch watch;
    napi_finalize callback;
    void *data;
    void *hint;
    NapiBound bound;
} NapiRef;

/// How far the end of an environment is. From `NAPI_ENDING` on the event loop runs no finalizer any more: what waits runs with the last ones, before
/// that of the instance data. What goes after them runs no code of an ordinary addon, as in the stock Bun: it may use that data.
typedef enum NapiEnd {
    NAPI_NOT_ENDING,
    NAPI_ENDING,
    NAPI_ENDED,
} NapiEnd;

struct NapiEnv {
    struct list_head link;
    JSContext *ctx;
    LkRuntime *runtime;
    size_t ref_count;
    napi_module module;
    char *file_name;
    napi_extended_error_info last_error;
    void *instance_data;
    napi_finalize instance_finalizer;
    void *instance_hint;
    int64_t external_memory;
    const void *vm_handle;
    struct list_head refs;
    struct list_head pending_finalizers;
    struct list_head late;
    struct list_head bound;
    struct list_head hooks;
    struct list_head externals;
    struct list_head queued;
    uint64_t hook_counter;
    pthread_mutex_t functions_lock;
    void **functions;
    size_t function_count;
    size_t function_capacity;
    bool functions_are_torn_down;
    _Atomic(uint32_t) work_on_thread_pool;
    bool is_completing_for_stopped_context;
    bool is_in_collection;
    bool is_dead;
    NapiEnd end;
};

typedef struct NapiScope {
    size_t mark;
    size_t v8_mark;
    JSValue escaped;
    bool is_escapable;
    bool has_escaped;
} NapiScope;

typedef struct NapiState {
    bool is_ready;
    struct list_head envs;
    NapiScope *scopes;
    size_t scope_count;
    size_t scope_capacity;
    const LkClass *external_class;
    const LkClass *notice_class;
    JSClassID function_class;
    JSAtom type_tag_key;
    napi_module *pending_modules;
    size_t pending_count;
    size_t pending_capacity;
    uint32_t register_calls;
} NapiState;

typedef struct NapiFunction {
    napi_env env;
    napi_callback callback;
    void *data;
} NapiFunction;

typedef struct NapiCall {
    size_t argc;
    const LkValue *argv;
    LkValue this_value;
    LkValue new_target;
    void *data;
} NapiCall;

typedef struct NapiExternal {
    napi_env env;
    void *data;
    napi_finalize callback;
    void *hint;
    /// In `externals` of its environment, so that the end of a worker finds the finalizers that no collection ran.
    struct list_head link;
} NapiExternal;

/// Memory of an addon behind an `ArrayBuffer`. `is_moved`: a transfer has copied it into memory of the engine, which
/// is then what the buffer of this block has.
typedef struct NapiBytes {
    napi_env env;
    napi_finalize callback;
    void *data;
    void *hint;
    size_t length;
    NapiBound bound;
    bool is_armed;
    bool is_finalized;
    bool is_moved;
} NapiBytes;

typedef struct NapiLibrary {
    struct NapiLibrary *next;
    void *handle;
    napi_module module;
} NapiLibrary;

static pthread_mutex_t napi_libraries_lock = PTHREAD_MUTEX_INITIALIZER;
static NapiLibrary *napi_libraries;

static void napi_env_deref(napi_env env);
static void napi_env_finalize_in_collection(napi_env env, napi_finalize callback, void *data, void *hint);
static void napi_ref_delete(NapiRef *ref);
static void napi_ref_collected(NapiWatch *watch);

static JSValue napi_get(napi_value value)
{
    return lk_decode((LkValue)(uintptr_t)value);
}

static napi_value napi_hand(napi_env env, JSValue value)
{
    return (napi_value)(uintptr_t)lk_own(env->ctx, value);
}

static napi_value napi_lend(napi_env env, JSValueConst value)
{
    return napi_hand(env, JS_DupValue(env->ctx, value));
}

#pragma GCC visibility push(default)

napi_status napi_set_last_error(napi_env env, napi_status status)
{
    if (env)
        env->last_error.error_code = status;
    return status;
}

static napi_status napi_clear_error(napi_env env)
{
    env->last_error.error_code = napi_ok;
    env->last_error.engine_error_code = 0;
    env->last_error.engine_reserved = NULL;
    env->last_error.error_message = NULL;
    return napi_ok;
}

static bool napi_is_terminating(JSContext *ctx)
{
    return JS_HasException(ctx) && JS_IsUncatchableError(ctx->rt->current_exception);
}

static void napi_discard_exception(JSContext *ctx)
{
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
}

/// Sets the pending exception aside, for a function that may be called with one.
static NapiStash napi_stash(JSContext *ctx)
{
    NapiStash stash = { .ctx = ctx, .exception = JS_UNDEFINED };
    if (JS_HasException(ctx)) {
        stash.exception = JS_GetException(ctx);
        stash.is_held = true;
    }
    return stash;
}

static void napi_unstash(NapiStash *stash)
{
    if (stash->is_held) {
        stash->is_held = false;
        JS_Throw(stash->ctx, stash->exception);
    }
}

static bool napi_env_can_call_into_js(napi_env env)
{
    return !env->is_completing_for_stopped_context && Bun__VmHandle__scriptAllowed(env->vm_handle)
        && !JSC__VM__executionForbidden(env->runtime->rt);
}

static napi_status napi_env_refused(napi_env env)
{
    return env->module.nm_version >= 10 ? napi_cannot_run_js : napi_pending_exception;
}

static napi_status napi_env_entry_status(napi_env env)
{
    if (JS_HasException(env->ctx))
        return napi_is_terminating(env->ctx) ? napi_env_refused(env) : napi_pending_exception;
    if (!napi_env_can_call_into_js(env))
        return napi_env_refused(env);
    return napi_ok;
}

static void napi_env_check_gc(napi_env env)
{
    if (env->module.nm_version == NAPI_VERSION_EXPERIMENTAL && env->is_in_collection) {
        fprintf(stderr, "FATAL ERROR: Finalizer is calling a function that may affect GC state.\n"
                        "The finalizers are run directly from GC and must not affect GC state.\n"
                        "Use `node_api_post_finalizer` from inside of the finalizer to work around this issue.\n"
                        "It schedules the call as a new task in the event loop.\n");
        fflush(stderr);
        Bun__napi_suppress_crash_on_abort_if_desired();
        abort();
    }
}

#define NAPI_CHECK_ENV(env)          \
    do {                             \
        if (!(env))                  \
            return napi_invalid_arg; \
    } while (0)

#define NAPI_CHECK_ARG(env, argument)                       \
    do {                                                    \
        if (!(argument))                                    \
            return napi_set_last_error(env, napi_invalid_arg); \
    } while (0)

#define NAPI_REQUIRE(env, condition, status)          \
    do {                                              \
        if (!(condition))                             \
            return napi_set_last_error(env, status); \
    } while (0)

#define NAPI_PREAMBLE(env)                                       \
    NAPI_CHECK_ENV(env);                                         \
    do {                                                         \
        napi_status entry = napi_env_entry_status(env);          \
        if (entry != napi_ok)                                    \
            return napi_set_last_error(env, entry);              \
    } while (0)

#define NAPI_UNGATED(env) \
    NAPI_CHECK_ENV(env);  \
    NapiStash stash __attribute__((cleanup(napi_unstash))) = napi_stash((env)->ctx)

#define NAPI_RETURN_IF_EXCEPTION(env)                               \
    do {                                                            \
        if (JS_HasException((env)->ctx))                            \
            return napi_set_last_error(env, napi_pending_exception); \
    } while (0)

#define NAPI_OK(env) return napi_set_last_error(env, napi_ok)

#define NAPI_OBJECT(env, object, value)                             \
    JSValue object = lk_decode(lk_own((env)->ctx, JS_ToObject((env)->ctx, napi_get(value)))); \
    if (JS_IsException(object))                                     \
    return napi_set_last_error(env, napi_object_expected)

static void napi_state_release(JSRuntime *rt, void *opaque);

static const LkStateOps napi_state_ops = {
    .size = sizeof(NapiState),
    .release = napi_state_release,
};

static NapiState *napi_state_of(JSRuntime *rt)
{
    NapiState *state = lk_runtime_state(rt, LK_UNIT_NAPI, &napi_state_ops);
    if (!state->is_ready) {
        init_list_head(&state->envs);
        state->is_ready = true;
    }
    return state;
}

static void napi_function_finalizer(JSRuntime *rt, JSValueConst value)
{
    NapiFunction *function = JS_GetOpaque(value, JS_GetClassID(value));
    if (!function)
        return;
    napi_env_deref(function->env);
    js_free_rt(rt, function);
}

static void napi_external_finalize(void *native);
static void napi_notice_finalize(void *native);
static JSValue napi_function_call(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags);

static NapiState *napi_state_with_classes(JSRuntime *rt)
{
    NapiState *state = napi_state_of(rt);
    if (!state->external_class) {
        state->external_class = lk_class_register(rt, "NapiExternal", 0, napi_external_finalize);
        state->notice_class = lk_class_register(rt, "NapiNotice", 0, napi_notice_finalize);
        JS_NewClassID(rt, &state->function_class);
        JSClassDef definition = { .class_name = "Function", .finalizer = napi_function_finalizer, .call = napi_function_call };
        if (JS_NewClass(rt, state->function_class, &definition) < 0)
            abort();
    }
    return state;
}

static void napi_scope_open_runtime(LkRuntime *runtime, bool is_escapable)
{
    NapiState *state = napi_state_of(runtime->rt);
    if (state->scope_count == state->scope_capacity) {
        size_t capacity = state->scope_capacity ? state->scope_capacity * 2 : 16;
        NapiScope *scopes = realloc(state->scopes, capacity * sizeof(*scopes));
        if (!scopes)
            abort();
        state->scopes = scopes;
        state->scope_capacity = capacity;
    }
    state->scopes[state->scope_count++] = (NapiScope){ .mark = lk_scope_open(runtime), .v8_mark = lk_v8_open(runtime), .escaped = JS_UNDEFINED, .is_escapable = is_escapable };
}

static void *napi_scope_open(LkRuntime *runtime, bool is_escapable)
{
    napi_scope_open_runtime(runtime, is_escapable);
    return (void *)(uintptr_t)napi_state_of(runtime->rt)->scope_count;
}

static void napi_scope_close(LkRuntime *runtime, void *handle)
{
    NapiState *state = napi_state_of(runtime->rt);
    if (!handle)
        return;
    if ((uintptr_t)handle != state->scope_count) {
        fprintf(stderr, "FATAL ERROR: Unbalanced handle scope opens and closes\n");
        Bun__napi_suppress_crash_on_abort_if_desired();
        abort();
    }
    NapiScope scope = state->scopes[--state->scope_count];
    lk_v8_close(runtime, scope.v8_mark);
    lk_scope_close(runtime, scope.mark);
    if (!scope.has_escaped)
        return;
    if (runtime->depth > 0)
        lk_own_runtime(runtime, scope.escaped);
    else
        JS_FreeValueRT(runtime->rt, scope.escaped);
}

/// Forgets the scopes that a callback left open, their values go with the scope of the call.
static void napi_scope_truncate(LkRuntime *runtime, size_t count)
{
    NapiState *state = napi_state_of(runtime->rt);
    while (state->scope_count > count) {
        NapiScope scope = state->scopes[--state->scope_count];
        lk_v8_close(runtime, scope.v8_mark);
        lk_scope_close(runtime, scope.mark);
        if (scope.has_escaped)
            JS_FreeValueRT(runtime->rt, scope.escaped);
    }
}

void *NapiHandleScope__open(napi_env env, bool is_escapable)
{
    return napi_scope_open(env->runtime, is_escapable);
}

void NapiHandleScope__close(napi_env env, void *scope)
{
    napi_scope_close(env->runtime, scope);
}

/// Closes the scope of a call of `cc()` with whatever the C code has left open in it.
void NapiHandleScope__closeCall(napi_env env, void *scope)
{
    napi_scope_truncate(env->runtime, (uintptr_t)scope);
    napi_scope_close(env->runtime, scope);
}

void *HandleScopeImpl__open(JSContext *ctx)
{
    return napi_scope_open(lk_runtime(ctx), false);
}

void HandleScopeImpl__close(JSContext *ctx, void *scope)
{
    napi_scope_close(lk_runtime(ctx), scope);
}

void NapiHandleScope__append(napi_env env, LkValue value)
{
    if (lk_is_heap(value))
        lk_own(env->ctx, lk_dup(value));
}

bool NapiHandleScope__escape(void *handle, LkValue value)
{
    NapiState *state = napi_state_of(lk_thread_runtime->rt);
    size_t index = (uintptr_t)handle - 1;
    if (index >= state->scope_count)
        return false;
    NapiScope *scope = &state->scopes[index];
    if (!scope->is_escapable || scope->has_escaped)
        return false;
    scope->has_escaped = true;
    scope->escaped = value == LK_EMPTY ? JS_UNDEFINED : lk_dup(value);
    return true;
}

_Static_assert(sizeof(NapiStash) <= 80 && _Alignof(NapiStash) <= 8, "the storage of `UngatedScope` in napi_body.rs");

void NapiUngatedScope__construct(void *storage, napi_env env)
{
    *(NapiStash *)storage = napi_stash(env->ctx);
}

void NapiUngatedScope__destruct(void *storage)
{
    napi_unstash(storage);
}

static void napi_bound_add(napi_env env, NapiBound *bound, napi_finalize function, void *data, void *hint)
{
    bound->function = function;
    bound->data = data;
    bound->hint = hint;
    bound->linked = true;
    list_add_tail(&bound->link, &env->bound);
}

static void napi_bound_remove(NapiBound *bound)
{
    if (!bound->linked)
        return;
    bound->linked = false;
    list_del(&bound->link);
}

/// Runs a finalizer now, in a handle scope of its own. What it throws stays pending.
static void napi_env_call_finalizer(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback)
        return;
    size_t scopes = napi_state_of(env->runtime->rt)->scope_count;
    size_t mark = lk_scope_open(env->runtime);
    callback(env, data, hint);
    napi_scope_truncate(env->runtime, scopes);
    lk_scope_close(env->runtime, mark);
}

/// A finalizer of a module of the experimental version runs as soon as the engine tells that its object is gone, and
/// may only call what Node allows from a collection.
static void napi_env_finalize_in_collection(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback || !env->ctx)
        return;
    env->ref_count++;
    NapiStash stash = napi_stash(env->ctx);
    bool was_in_collection = env->is_in_collection;
    env->is_in_collection = true;
    napi_env_call_finalizer(env, callback, data, hint);
    env->is_in_collection = was_in_collection;
    if (JS_HasException(env->ctx)) {
        size_t mark = lk_scope_open(env->runtime);
        Bun__reportUnhandledError(env->ctx, lk_own(env->ctx, JS_GetException(env->ctx)));
        lk_scope_close(env->runtime, mark);
    }
    napi_unstash(&stash);
    napi_env_deref(env);
}

/// A finalizer that waits for the event loop, in `queued` of its environment.
typedef struct NapiQueued {
    struct list_head link;
    napi_finalize callback;
    void *data;
    void *hint;
} NapiQueued;

/// Runs the finalizer that has waited longest. The end of the environment may have run it already.
static void napi_env_run_one_queued(napi_env env, void *data, void *hint)
{
    if (list_empty(&env->queued))
        return;
    NapiQueued *queued = list_entry(env->queued.next, NapiQueued, link);
    NapiQueued it = *queued;
    list_del(&queued->link);
    free(queued);
    napi_env_call_finalizer(env, it.callback, it.data, it.hint);
}

/// Lets a finalizer of the addon wait for the event loop. The environment keeps it and the loop only gets its turn: the loop of a worker runs what is
/// left in it after the instance data is gone.
static void napi_env_queue(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback || env->is_dead || env->end == NAPI_ENDED)
        return;
    if (env->runtime != lk_thread_runtime) {
        Bun__napi_enqueue_finalizer(env, callback, data, hint);
        return;
    }
    NapiQueued *queued = malloc(sizeof(*queued));
    if (!queued)
        abort();
    *queued = (NapiQueued){ .callback = callback, .data = data, .hint = hint };
    list_add_tail(&queued->link, &env->queued);
    if (env->end == NAPI_NOT_ENDING)
        Bun__napi_enqueue_finalizer(env, napi_env_run_one_queued, NULL, NULL);
}

static void napi_env_drop_queued(napi_env env)
{
    while (!list_empty(&env->queued)) {
        NapiQueued *queued = list_entry(env->queued.next, NapiQueued, link);
        list_del(&queued->link);
        free(queued);
    }
}

typedef struct NapiLate {
    struct list_head link;
    napi_finalize callback;
    void *data;
    void *hint;
} NapiLate;

static void napi_env_finalize_late(napi_env env, void *data, void *hint)
{
    while (!list_empty(&env->late)) {
        NapiLate *late = list_entry(env->late.next, NapiLate, link);
        NapiLate it = *late;
        list_del(&late->link);
        free(late);
        napi_env_finalize_in_collection(env, it.callback, it.data, it.hint);
    }
}

static void napi_after_collection(JSRuntime *rt)
{
    struct list_head *el, *next;
    list_for_each_safe(el, next, &napi_state_of(rt)->envs)
        napi_env_finalize_late(list_entry(el, struct NapiEnv, link), NULL, NULL);
}

/// A finalizer whose object is gone runs on the event loop. One of a module of the experimental version can run before
/// that, at the end of a collection: a program that has just let go of the object does not see it run at once. When the
/// environment ends, nothing comes after that, and it runs at once.
static void napi_env_finalize_dead(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback || env->is_dead)
        return;
    if (env->module.nm_version != NAPI_VERSION_EXPERIMENTAL) {
        napi_env_queue(env, callback, data, hint);
        return;
    }
    if (env->end != NAPI_NOT_ENDING) {
        napi_env_finalize_in_collection(env, callback, data, hint);
        return;
    }
    NapiLate *late = malloc(sizeof(*late));
    if (!late)
        abort();
    *late = (NapiLate){ .callback = callback, .data = data, .hint = hint };
    if (list_empty(&env->late))
        Bun__napi_enqueue_finalizer(env, napi_env_finalize_late, env, NULL);
    list_add_tail(&late->link, &env->late);
    env->runtime->after_collection = napi_after_collection;
}

static void napi_watch_stop(LkRuntime *runtime, NapiWatch *watch)
{
    if (watch->notice) {
        watch->notice->native = NULL;
        watch->notice = NULL;
    }
    if (watch->record)
        map_delete_record(runtime->rt, &watch->map, watch->record);
}

static void napi_watch_start(JSContext *ctx, NapiWatch *watch, JSValueConst target, void (*collected)(NapiWatch *watch))
{
    JSRuntime *rt = ctx->rt;
    NapiState *state = napi_state_with_classes(rt);
    JSMapRecord *record = js_mallocz_rt(rt, sizeof(*record));
    JSWeakRefRecord *reference = js_malloc_rt(rt, sizeof(*reference));
    JSValue notice = lk_instance_create(ctx, state->notice_class, JS_NULL, watch);
    if (!record || !reference || JS_IsException(notice))
        abort();
    watch->notice = lk_instance_of(notice, state->notice_class);
    watch->collected = collected;
    watch->map.is_weak = true;
    watch->map.is_reached = true;
    watch->map.hash_table = &watch->record;
    watch->map.hash_size = 1;
    watch->map.record_count = 1;
    init_list_head(&watch->map.records);
    record->ref_count = 1;
    record->map = &watch->map;
    record->key = unsafe_unconst(target);
    record->value = notice;
    list_add_tail(&record->link, &watch->map.records);
    watch->record = record;
    reference->kind = JS_WEAK_REF_KIND_MAP;
    reference->u.map_record = record;
    record->weak = reference;
    insert_weakref_record(target, reference);
}

static bool napi_watch_is_alive(const JSRuntime *rt, const NapiWatch *watch)
{
    if (!watch->record)
        return false;
    void *pointer = JS_VALUE_GET_PTR(watch->record->key);
    if (JS_REF_COUNT(pointer) == 0)
        return false;
    return !(JS_VALUE_GET_TAG(watch->record->key) == JS_TAG_OBJECT && rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES && JS_GC_MARK(pointer));
}

static void napi_notice_finalize(void *native)
{
    NapiWatch *watch = native;
    if (!watch)
        return;
    watch->notice = NULL;
    watch->collected(watch);
}

/// Where an object keeps what Node-API adds to it: a property under a private symbol, which is added and read without
/// asking the object, so that a proxy does not see it and a frozen object does not refuse it.
static JSValueConst napi_hidden_get(JSValueConst object, JSAtom key)
{
    JSProperty *property;
    if (!find_own_property(&property, JS_VALUE_GET_OBJ(object), key))
        return JS_UNDEFINED;
    return property->u.value;
}

static void napi_hidden_set(JSContext *ctx, JSValueConst object, JSAtom key, JSValue value)
{
    JSProperty *property;
    if (find_own_property(&property, JS_VALUE_GET_OBJ(object), key)) {
        JSValue previous = property->u.value;
        property->u.value = value;
        JS_FreeValue(ctx, previous);
        return;
    }
    property = add_property(ctx, JS_VALUE_GET_OBJ(object), key, JS_PROP_CONFIGURABLE);
    if (!property)
        abort();
    property->u.value = value;
}

static JSAtom napi_private_key(JSContext *ctx, LkPrivateName name)
{
    return js_symbol_to_atom(ctx, lk_decode(lk_private_symbol(ctx->rt, name)));
}

static NapiRef *napi_wrap_of(JSContext *ctx, JSValueConst object)
{
    JSValueConst value = napi_hidden_get(object, napi_private_key(ctx, LK_PRIVATE_napiWrappedContents));
    double address;
    if (!JS_IsNumber(value) || JS_ToFloat64(ctx, &address, value) < 0)
        return NULL;
    return (NapiRef *)(uintptr_t)address;
}

static NapiRef *napi_ref_new(napi_env env, JSValueConst value, uint32_t count)
{
    NapiRef *ref = calloc(1, sizeof(*ref));
    if (!ref)
        abort();
    ref->env = env;
    ref->value = lk_peek(value);
    ref->count = count;
    init_list_head(&ref->pending);
    env->ref_count++;
    list_add_tail(&ref->link, &env->refs);
    return ref;
}

static void napi_ref_hold(NapiRef *ref)
{
    if (ref->holds)
        return;
    ref->holds = true;
    lk_dup(ref->value);
}

static bool napi_ref_is_present(const NapiRef *ref)
{
    return ref->holds || napi_watch_is_alive(ref->env->runtime->rt, &ref->watch);
}

static void napi_ref_unlink(NapiRef *ref)
{
    if (ref->pending.next != &ref->pending) {
        list_del(&ref->pending);
        init_list_head(&ref->pending);
    }
    napi_bound_remove(&ref->bound);
}

static void napi_ref_delete(NapiRef *ref)
{
    napi_env env = ref->env;
    napi_ref_unlink(ref);
    if (ref->is_wrap && !env->is_dead && napi_watch_is_alive(env->runtime->rt, &ref->watch)) {
        JSValueConst target = ref->watch.record->key;
        if (napi_wrap_of(env->ctx, target) == ref)
            napi_hidden_set(env->ctx, target, napi_private_key(env->ctx, LK_PRIVATE_napiWrappedContents), JS_UNDEFINED);
    }
    napi_watch_stop(env->runtime, &ref->watch);
    if (ref->holds) {
        ref->holds = false;
        lk_release(env->runtime, ref->value);
    }
    list_del(&ref->link);
    free(ref);
    napi_env_deref(env);
}

/// Calls the finalizer of a ref now. It may delete the ref.
static void napi_ref_finalize(NapiRef *ref)
{
    napi_finalize callback = ref->callback;
    ref->callback = NULL;
    napi_env_call_finalizer(ref->env, callback, ref->data, ref->hint);
}

/// Runs one of the finalizers of the refs whose values are gone, on the event loop: the addon can cancel one that
/// waits by deleting its ref.
static void napi_drain_one_ref_finalizer(napi_env env, void *data, void *hint)
{
    if (list_empty(&env->pending_finalizers))
        return;
    NapiRef *ref = list_entry(env->pending_finalizers.next, NapiRef, pending);
    list_del(&ref->pending);
    init_list_head(&ref->pending);
    if (!list_empty(&env->pending_finalizers))
        Bun__napi_enqueue_finalizer(env, napi_drain_one_ref_finalizer, env, NULL);
    napi_ref_finalize(ref);
}

static void napi_ref_collected(NapiWatch *watch)
{
    NapiRef *ref = list_entry(watch, NapiRef, watch);
    napi_env env = ref->env;
    if (ref->is_owned_by_runtime) {
        napi_finalize callback = ref->callback;
        void *data = ref->data;
        void *hint = ref->hint;
        env->ref_count++;
        napi_ref_delete(ref);
        napi_env_finalize_dead(env, callback, data, hint);
        napi_env_deref(env);
        return;
    }
    if (!ref->callback || env->is_dead)
        return;
    if (env->module.nm_version == NAPI_VERSION_EXPERIMENTAL) {
        napi_finalize callback = ref->callback;
        ref->callback = NULL;
        napi_env_finalize_in_collection(env, callback, ref->data, ref->hint);
        return;
    }
    if (env->end == NAPI_ENDED)
        return;
    bool was_empty = list_empty(&env->pending_finalizers);
    if (ref->pending.next == &ref->pending)
        list_add_tail(&ref->pending, &env->pending_finalizers);
    if (was_empty)
        Bun__napi_enqueue_finalizer(env, napi_drain_one_ref_finalizer, env, NULL);
}

static void napi_wrap_cleanup(napi_env env, void *data, void *hint)
{
    napi_ref_finalize(hint);
}

static void napi_external_finalize(void *native)
{
    NapiExternal *external = native;
    if (!external)
        return;
    if (external->env) {
        list_del(&external->link);
        napi_env_finalize_dead(external->env, external->callback, external->data, external->hint);
        napi_env_deref(external->env);
    }
    free(external);
}

static JSValue napi_external_new(JSContext *ctx, napi_env env, void *data, napi_finalize callback, void *hint)
{
    NapiState *state = napi_state_with_classes(ctx->rt);
    NapiExternal *external = malloc(sizeof(*external));
    if (!external)
        return JS_ThrowOutOfMemory(ctx);
    *external = (NapiExternal){ .env = env, .data = data, .callback = callback, .hint = hint };
    JSValue object = lk_instance_create(ctx, state->external_class, ctx->class_proto[JS_CLASS_OBJECT], external);
    if (JS_IsException(object)) {
        free(external);
        return object;
    }
    if (env) {
        env->ref_count++;
        list_add_tail(&external->link, &env->externals);
    }
    return object;
}

static NapiExternal *napi_external_of(JSValueConst value)
{
    if (!lk_thread_runtime || !JS_IsObject(value))
        return NULL;
    NapiState *state = napi_state_of(lk_thread_runtime->rt);
    if (!state->external_class)
        return NULL;
    LkInstance *instance = lk_instance_of(value, state->external_class);
    return instance ? instance->native : NULL;
}

bool lk_napi_external_value(LkValue value, void **pointer)
{
    NapiExternal *external = value == LK_EMPTY ? NULL : napi_external_of(lk_decode(value));
    if (!external)
        return false;
    *pointer = external->data;
    return true;
}

bool Bun__JSValue__isNapiExternal(LkValue value)
{
    return value != LK_EMPTY && napi_external_of(lk_decode(value));
}

static void napi_env_free(napi_env env)
{
    Bun__VmHandle__release(env->vm_handle);
    pthread_mutex_destroy(&env->functions_lock);
    free(env->functions);
    free(env->file_name);
    free(env);
}

static void napi_env_deref(napi_env env)
{
    if (--env->ref_count == 0)
        napi_env_free(env);
}

static napi_env napi_env_new(JSContext *ctx, const napi_module *module, const char *file_name)
{
    NapiState *state = napi_state_with_classes(ctx->rt);
    napi_env env = calloc(1, sizeof(*env));
    if (!env)
        abort();
    env->ctx = JS_DupContext(ctx);
    env->runtime = lk_runtime(ctx);
    env->ref_count = 1;
    env->module = *module;
    env->file_name = strdup(file_name ? file_name : "");
    env->last_error.error_message = "";
    env->vm_handle = Bun__VmHandle__retain(env->runtime->bun_vm);
    init_list_head(&env->refs);
    init_list_head(&env->pending_finalizers);
    init_list_head(&env->late);
    init_list_head(&env->bound);
    init_list_head(&env->hooks);
    init_list_head(&env->externals);
    init_list_head(&env->queued);
    pthread_mutex_init(&env->functions_lock, NULL);
    list_add_tail(&env->link, &state->envs);
    Bun__napi_register_cleanup_zig(env);
    return env;
}

napi_env lk_napi_env_for_v8(JSContext *ctx)
{
    NapiState *state = napi_state_of(ctx ? ctx->rt : lk_thread_runtime->rt);
    if (!ctx && !list_empty(&state->envs))
        ctx = list_entry(state->envs.next, struct NapiEnv, link)->ctx;
    const napi_module module = { .nm_version = NAPI_VERSION_OF_PLAIN_MODULE, .nm_modname = "v8" };
    return ctx ? napi_env_new(lk_context_host(ctx), &module, "") : NULL;
}

static void napi_env_release_hooks(napi_env env)
{
    while (!list_empty(&env->late)) {
        NapiLate *late = list_entry(env->late.next, NapiLate, link);
        list_del(&late->link);
        free(late);
    }
    while (!list_empty(&env->hooks)) {
        NapiHook *hook = list_entry(env->hooks.next, NapiHook, link);
        list_del(&hook->link);
        free(hook);
    }
}

/// The engine instance ends: lets go of every value that the environment holds. No code of the addon runs.
static void napi_env_release(napi_env env)
{
    env->is_dead = true;
    while (!list_empty(&env->refs))
        napi_ref_delete(list_entry(env->refs.next, NapiRef, link));
    while (!list_empty(&env->bound))
        napi_bound_remove(list_entry(env->bound.next, NapiBound, link));
    napi_env_release_hooks(env);
    napi_env_drop_queued(env);
    list_del(&env->link);
    JS_FreeContext(env->ctx);
    env->ctx = NULL;
    napi_env_deref(env);
}

bool Bun__isMainThreadVM(void);

/// A worker's engine ends: the externals of a module of the experimental version that no collection reached get their finalizer now, as when Bun
/// destroys a worker's heap. The worker takes no more work, so what a finalizer queues is refused. Those of any other module are queued there and
/// never run: its finalizers may use the data of the environment, which is gone already.
static void napi_env_finalize_externals(napi_env env)
{
    if (env->module.nm_version != NAPI_VERSION_EXPERIMENTAL)
        return;
    while (!list_empty(&env->externals) && !Bun__isMainThreadVM()) {
        NapiExternal *external = list_entry(env->externals.next, NapiExternal, link);
        list_del(&external->link);
        init_list_head(&external->link);
        napi_finalize callback = external->callback;
        external->callback = NULL;
        napi_env_call_finalizer(env, callback, external->data, external->hint);
        napi_discard_exception(env->ctx);
    }
}

static void napi_state_release(JSRuntime *rt, void *opaque)
{
    NapiState *state = opaque;
    if (!state->is_ready)
        return;
    struct list_head *el;
    list_for_each(el, &state->envs)
        napi_env_finalize_externals(list_entry(el, struct NapiEnv, link));
    while (state->scope_count) {
        NapiScope scope = state->scopes[--state->scope_count];
        if (scope.has_escaped)
            JS_FreeValueRT(rt, scope.escaped);
    }
    free(state->scopes);
    state->scopes = NULL;
    state->scope_capacity = 0;
    while (!list_empty(&state->envs))
        napi_env_release(list_entry(state->envs.next, struct NapiEnv, link));
    free(state->pending_modules);
    state->pending_modules = NULL;
    state->pending_count = state->pending_capacity = 0;
    JS_FreeAtomRT(rt, state->type_tag_key);
    state->type_tag_key = JS_ATOM_NULL;
}

void lk_napi_move_environments(JSContext *to, JSContext *from)
{
    NapiState *state = napi_state_of(to->rt);
    struct list_head *el;
    list_for_each(el, &state->envs) {
        napi_env env = list_entry(el, struct NapiEnv, link);
        if (env->ctx != from)
            continue;
        env->ctx = JS_DupContext(to);
        JS_FreeContext(from);
    }
}

napi_env ZigGlobalObject__makeNapiEnvForFFI(JSContext *ctx)
{
    napi_module module = { .nm_version = NAPI_VERSION_OF_FFI, .nm_filename = "ffi://", .nm_modname = "[ffi]" };
    napi_env env = napi_env_new(ctx, &module, "ffi://");
    env->ref_count++;
    return env;
}

JSContext *NapiEnv__globalObject(napi_env env)
{
    return env->ctx;
}

bool NapiEnv__getAndClearPendingException(napi_env env, LkValue *exception)
{
    if (!JS_HasException(env->ctx) || napi_is_terminating(env->ctx))
        return false;
    *exception = lk_own(env->ctx, JS_GetException(env->ctx));
    return true;
}

bool NapiEnv__setCompletingForStoppedContext(napi_env env, bool value)
{
    bool previous = env->is_completing_for_stopped_context;
    env->is_completing_for_stopped_context = value;
    return previous;
}

napi_status NapiEnv__entryStatus(napi_env env)
{
    return napi_env_entry_status(env);
}

bool NapiEnv__throwPendingException(napi_env env)
{
    return JS_HasException(env->ctx);
}

void NapiEnv__asyncWorkEnteredThreadPool(napi_env env)
{
    atomic_fetch_add(&env->work_on_thread_pool, 1);
}

void NapiEnv__asyncWorkLeftThreadPool(napi_env env)
{
    atomic_fetch_sub(&env->work_on_thread_pool, 1);
}

const void *NapiEnv__vmHandle(napi_env env)
{
    return env->vm_handle;
}

void NapiEnv__ref(napi_env env)
{
    env->ref_count++;
}

void NapiEnv__deref(napi_env env)
{
    napi_env_deref(env);
}

void Bun__napi_check_gc(napi_env env)
{
    napi_env_check_gc(env);
}

bool NapiEnv__registerThreadSafeFunction(napi_env env, void *function)
{
    pthread_mutex_lock(&env->functions_lock);
    bool is_open = !env->functions_are_torn_down;
    if (is_open) {
        if (env->function_count == env->function_capacity) {
            size_t capacity = env->function_capacity ? env->function_capacity * 2 : 4;
            void **functions = realloc(env->functions, capacity * sizeof(*functions));
            if (!functions)
                abort();
            env->functions = functions;
            env->function_capacity = capacity;
        }
        env->functions[env->function_count++] = function;
    }
    pthread_mutex_unlock(&env->functions_lock);
    return is_open;
}

void NapiEnv__unregisterThreadSafeFunction(napi_env env, void *function)
{
    pthread_mutex_lock(&env->functions_lock);
    for (size_t i = 0; i < env->function_count; i++) {
        if (env->functions[i] == function) {
            env->functions[i] = env->functions[--env->function_count];
            break;
        }
    }
    pthread_mutex_unlock(&env->functions_lock);
}

static void napi_env_abort_thread_safe_functions(napi_env env)
{
    pthread_mutex_lock(&env->functions_lock);
    env->functions_are_torn_down = true;
    void **functions = env->functions;
    size_t count = env->function_count;
    env->functions = NULL;
    env->function_count = env->function_capacity = 0;
    pthread_mutex_unlock(&env->functions_lock);
    for (size_t i = 0; i < count; i++) {
        size_t mark = lk_scope_open(env->runtime);
        Bun__napi_threadsafe_function_env_teardown(env, functions[i]);
        lk_scope_close(env->runtime, mark);
    }
    free(functions);
}

/// Runs the hooks, the last one first, and then those that the hooks have added, until there are none.
static void napi_env_drain_hooks(napi_env env)
{
    while (!list_empty(&env->hooks)) {
        uint64_t limit = env->hook_counter;
        for (;;) {
            NapiHook *next = NULL;
            struct list_head *el;
            list_for_each_prev(el, &env->hooks) {
                NapiHook *hook = list_entry(el, NapiHook, link);
                if (hook->counter <= limit) {
                    next = hook;
                    break;
                }
            }
            if (!next)
                break;
            NapiHook hook = *next;
            list_del(&next->link);
            free(next);
            size_t mark = lk_scope_open(env->runtime);
            if (hook.sync)
                hook.sync(hook.data);
            else
                hook.async(hook.handle, hook.data);
            lk_scope_close(env->runtime, mark);
            napi_discard_exception(env->ctx);
        }
    }
}

typedef struct NapiString {
    LkAfterCall after_call;
    napi_env env;
    napi_finalize callback;
    void *characters;
    void *hint;
    struct NapiString *next_waiting;
} NapiString;

/// The strings that another thread has let go of last, and those of an environment that ends. They wait for the next one
/// that their own thread lets go of, or for the last finalizers of their environment.
static _Atomic(NapiString *) napi_waiting_strings;

static void napi_string_free(NapiString *string)
{
    napi_env_deref(string->env);
    free(string);
}

static void napi_string_finalize(JSContext *ctx, LkAfterCall *self)
{
    NapiString *string = (NapiString *)self;
    if (!string->env->is_dead && string->env->end != NAPI_ENDED)
        napi_env_call_finalizer(string->env, string->callback, string->characters, string->hint);
    napi_string_free(string);
}

static void napi_string_wait(NapiString *string)
{
    string->next_waiting = atomic_load_explicit(&napi_waiting_strings, memory_order_relaxed);
    while (!atomic_compare_exchange_weak_explicit(&napi_waiting_strings, &string->next_waiting, string,
        memory_order_release, memory_order_relaxed))
        ;
}

static void napi_string_enqueue(NapiString *string)
{
    if (!string->env->is_dead && string->env->end == NAPI_ENDING) {
        napi_string_wait(string);
        return;
    }
    if (!string->env->is_dead && string->env->end == NAPI_NOT_ENDING)
        napi_env_queue(string->env, string->callback, string->characters, string->hint);
    napi_string_free(string);
}

static void napi_strings_take_waiting(void)
{
    if (likely(!atomic_load_explicit(&napi_waiting_strings, memory_order_relaxed)))
        return;
    NapiString *string = atomic_exchange_explicit(&napi_waiting_strings, NULL, memory_order_acquire);
    while (string) {
        NapiString *next = string->next_waiting;
        if (string->env->runtime == lk_thread_runtime)
            napi_string_enqueue(string);
        else
            napi_string_wait(string);
        string = next;
    }
}

/// Runs the finalizers of the strings of `env` that wait, also of those that such a finalizer lets go of. Says whether there was one.
static bool napi_env_finalize_waiting_strings(napi_env env)
{
    bool found, has_found = false;
    do {
        found = false;
        NapiString *string = atomic_exchange_explicit(&napi_waiting_strings, NULL, memory_order_acquire);
        while (string) {
            NapiString *next = string->next_waiting;
            if (string->env == env) {
                found = has_found = true;
                napi_string_finalize(env->ctx, &string->after_call);
                napi_discard_exception(env->ctx);
            } else {
                napi_string_wait(string);
            }
            string = next;
        }
    } while (found);
    return has_found;
}

/// Runs all finalizers of `env` that wait, also those that such a finalizer adds.
static void napi_env_finalize_waiting(napi_env env)
{
    bool found;
    do {
        found = napi_env_finalize_waiting_strings(env);
        while (!list_empty(&env->pending_finalizers)) {
            NapiRef *ref = list_entry(env->pending_finalizers.next, NapiRef, pending);
            list_del(&ref->pending);
            init_list_head(&ref->pending);
            napi_ref_finalize(ref);
            napi_discard_exception(env->ctx);
            found = true;
        }
        while (!list_empty(&env->queued)) {
            napi_env_run_one_queued(env, NULL, NULL);
            napi_discard_exception(env->ctx);
            found = true;
        }
    } while (found);
}

void NapiEnv__runFinalizers(void *opaque)
{
    napi_env env = opaque;
    if (!env->ctx)
        return;
    env->end = NAPI_ENDING;
    napi_discard_exception(env->ctx);
    napi_env_finalize_waiting(env);
    napi_env_finalize_late(env, NULL, NULL);
    while (!list_empty(&env->bound)) {
        NapiBound *bound = list_entry(env->bound.prev, NapiBound, link);
        napi_finalize function = bound->function;
        void *data = bound->data;
        void *hint = bound->hint;
        napi_bound_remove(bound);
        napi_env_call_finalizer(env, function, data, hint);
        napi_discard_exception(env->ctx);
    }
    napi_env_finalize_waiting(env);
    napi_env_call_finalizer(env, env->instance_finalizer, env->instance_data, env->instance_hint);
    env->instance_finalizer = NULL;
    env->instance_data = NULL;
    env->end = NAPI_ENDED;
    napi_env_drop_queued(env);
    napi_env_finalize_waiting_strings(env);
    napi_discard_exception(env->ctx);
}

void Bun__napi_cleanup_env_cpp(void *opaque)
{
    napi_env env = opaque;
    if (!env->ctx)
        return;
    env->end = NAPI_ENDING;
    napi_discard_exception(env->ctx);
    napi_env_drain_hooks(env);
    napi_env_abort_thread_safe_functions(env);
    napi_env_drain_hooks(env);
    napi_discard_exception(env->ctx);
    if (atomic_load(&env->work_on_thread_pool)) {
        Bun__napi_run_finalizers_after_teardown_wait(env);
        return;
    }
    NapiEnv__runFinalizers(env);
}

/// The finalizers that an environment runs at its end are those of its own wraps and buffers: what Rust has just run is
/// a callback of the addon, which is never one of them.
void Bun__napi_remove_finalizer(napi_env env, napi_finalize callback, void *hint, void *data)
{
    if (callback != napi_wrap_cleanup)
        return;
    struct list_head *el, *next;
    list_for_each_safe(el, next, &env->bound) {
        NapiBound *bound = list_entry(el, NapiBound, link);
        if (bound->function == callback && bound->hint == hint && bound->data == data)
            napi_bound_remove(bound);
    }
}

napi_status napi_get_last_error_info(napi_env env, const napi_extended_error_info **result)
{
    static const char *const messages[] = {
        NULL,
        "Invalid argument",
        "An object was expected",
        "A string was expected",
        "A string or symbol was expected",
        "A function was expected",
        "A number was expected",
        "A boolean was expected",
        "An array was expected",
        "Unknown failure",
        "An exception is pending",
        "The async work item was cancelled",
        "napi_escape_handle already called on scope",
        "Invalid handle scope usage",
        "Invalid callback scope usage",
        "Thread-safe function queue is full",
        "Thread-safe function handle is closing",
        "A bigint was expected",
        "A date was expected",
        "An arraybuffer was expected",
        "A detachable arraybuffer was expected",
        "Main thread would deadlock",
        "External buffers are not allowed",
        "Cannot run JavaScript",
    };
    _Static_assert(sizeof(messages) / sizeof(messages[0]) == napi_cannot_run_js + 1, "a message for each status");
    NAPI_CHECK_ENV(env);
    NAPI_CHECK_ARG(env, result);
    napi_status status = env->last_error.error_code;
    env->last_error.error_message = status >= 0 && status <= napi_cannot_run_js ? messages[status] : NULL;
    *result = &env->last_error;
    return napi_ok;
}

static JSValue napi_new_name(JSContext *ctx, const char *name, size_t length)
{
    if (!name)
        return js_empty_string(ctx->rt);
    if (length == NAPI_AUTO_LENGTH)
        length = strlen(name);
    return lk_new_utf8(ctx, name, length);
}

/// A function of an addon, without a `prototype` yet. Takes `name`.
static JSValue napi_function_new(napi_env env, JSValue name, napi_callback callback, void *data)
{
    JSContext *ctx = env->ctx;
    if (JS_IsException(name))
        return name;
    NapiState *state = napi_state_with_classes(ctx->rt);
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, state->function_class);
    NapiFunction *function = JS_IsException(object) ? NULL : js_malloc(ctx, sizeof(*function));
    if (!function) {
        JS_FreeValue(ctx, object);
        JS_FreeValue(ctx, name);
        return JS_EXCEPTION;
    }
    *function = (NapiFunction){ .env = env, .callback = callback, .data = data };
    env->ref_count++;
    JS_SetOpaque(object, function);
    JS_SetConstructorBit(ctx, object, true);
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_length, JS_NewInt32(ctx, 0), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_name, name, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

/// Gives a function its `prototype`, which names it as `constructor`. Takes `prototype`.
static bool napi_function_adopt(JSContext *ctx, JSValueConst function, JSValue prototype)
{
    if (JS_IsException(prototype))
        return false;
    int flags = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE;
    if (JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, JS_DupValue(ctx, function), flags) < 0) {
        JS_FreeValue(ctx, prototype);
        return false;
    }
    return JS_DefinePropertyValue(ctx, function, JS_ATOM_prototype, prototype, flags) >= 0;
}

static JSValue napi_function_complete(napi_env env, JSValue name, napi_callback callback, void *data)
{
    JSContext *ctx = env->ctx;
    JSValue function = napi_function_new(env, name, callback, data);
    if (!JS_IsException(function) && !napi_function_adopt(ctx, function, JS_NewObject(ctx))) {
        JS_FreeValue(ctx, function);
        return JS_EXCEPTION;
    }
    return function;
}

/// The object that `new` on a function of an addon hands to its callback.
static JSValue napi_construct_this(JSContext *ctx, JSValueConst callee, JSValueConst new_target)
{
    JSValue prototype = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
    if (JS_IsException(prototype))
        return prototype;
    if (!JS_IsObject(prototype)) {
        JS_FreeValue(ctx, prototype);
        if (JS_VALUE_GET_OBJ(new_target) == JS_VALUE_GET_OBJ(callee))
            return JS_ThrowTypeError(ctx, "NapiClass constructor is missing the prototype");
        JSContext *realm = JS_GetFunctionRealm(ctx, new_target);
        if (!realm)
            return JS_EXCEPTION;
        prototype = JS_DupValue(ctx, realm->class_proto[JS_CLASS_OBJECT]);
    }
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_OBJECT);
    JS_FreeValue(ctx, prototype);
    return object;
}

static JSValue napi_function_call(JSContext *caller, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    NapiFunction *function = JS_GetOpaque(callee, JS_GetClassID(callee));
    napi_env env = function->env;
    if (!env->ctx)
        return JS_UNDEFINED;
    JSContext *ctx = env->ctx;
    LkRuntime *runtime = env->runtime;
    if (js_check_stack_overflow(ctx->rt, sizeof(LkValue) * argc))
        return JS_ThrowStackOverflow(caller);
    LkValue inline_arguments[8];
    LkValue *arguments = argc <= 8 ? inline_arguments : js_malloc(ctx, sizeof(LkValue) * argc);
    if (!arguments)
        return JS_EXCEPTION;
    for (int i = 0; i < argc; i++)
        arguments[i] = lk_peek(argv[i]);
    bool constructing = flags & JS_CALL_FLAG_CONSTRUCTOR;
    size_t scopes = napi_state_of(runtime->rt)->scope_count;
    size_t mark = lk_scope_open(runtime);
    size_t v8_mark = lk_v8_open(runtime);
    NapiCall call = { .argc = argc, .argv = arguments, .this_value = lk_peek(this_value), .data = function->data };
    JSStackFrame frame = { .prev_frame = ctx->rt->current_stack_frame, .cur_func = unsafe_unconst(callee), .is_constructor = constructing };
    JSValue result = JS_EXCEPTION;
    ctx->rt->current_stack_frame = &frame;
    if (constructing) {
        call.new_target = lk_peek(this_value);
        call.this_value = lk_own(ctx, napi_construct_this(ctx, callee, this_value));
    } else if (JS_IsUndefined(this_value) || JS_IsNull(this_value)) {
        call.this_value = lk_own(ctx, JS_GetGlobalObject(ctx));
    } else if (!JS_IsObject(this_value)) {
        call.this_value = lk_own(ctx, JS_ToObject(ctx, this_value));
    }
    if (call.this_value != LK_EMPTY) {
        napi_value returned = function->callback(env, (napi_callback_info)&call);
        napi_set_last_error(env, napi_ok);
        napi_scope_truncate(runtime, scopes);
        if (!JS_HasException(ctx)) {
            if (constructing)
                result = lk_dup(call.this_value);
            else
                result = returned ? lk_dup((LkValue)(uintptr_t)returned) : JS_UNDEFINED;
        }
    }
    ctx->rt->current_stack_frame = frame.prev_frame;
    lk_v8_close(runtime, v8_mark);
    lk_pool_drain(runtime, mark);
    lk_settle(runtime, mark);
    runtime->depth--;
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
    return result;
}

napi_status napi_get_cb_info(napi_env env, napi_callback_info info, size_t *argc, napi_value *argv, napi_value *this_arg, void **data)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, info);
    const NapiCall *call = (const NapiCall *)info;
    if (this_arg)
        *this_arg = (napi_value)(uintptr_t)call->this_value;
    if (data)
        *data = call->data;
    size_t capacity = 0;
    if (argc) {
        capacity = *argc;
        *argc = call->argc;
    }
    if (argv) {
        for (size_t i = 0; i < capacity; i++)
            argv[i] = (napi_value)(uintptr_t)(i < call->argc ? call->argv[i] : LK_UNDEFINED);
    }
    NAPI_OK(env);
}

napi_status napi_get_new_target(napi_env env, napi_callback_info info, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, info);
    NAPI_CHECK_ARG(env, result);
    *result = (napi_value)(uintptr_t)((const NapiCall *)info)->new_target;
    NAPI_OK(env);
}

napi_status napi_create_function(napi_env env, const char *name, size_t length, napi_callback callback, void *data, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, callback);
    JSValue function = napi_function_complete(env, napi_new_name(env->ctx, name, length), callback, data);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, function);
    NAPI_OK(env);
}

/// The name of an accessor: `get x` or `set x`, without `x` for a symbol. Takes nothing.
static JSValue napi_accessor_name(JSContext *ctx, const char *prefix, JSAtom property, bool is_symbol)
{
    JSValue text = is_symbol ? js_empty_string(ctx->rt) : JS_AtomToString(ctx, property);
    JSValue start = JS_IsException(text) ? JS_EXCEPTION : JS_NewString(ctx, prefix);
    if (JS_IsException(start)) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    return JS_ConcatString(ctx, start, text);
}

static napi_status napi_define_property(napi_env env, JSValueConst object, const napi_property_descriptor *property)
{
    JSContext *ctx = env->ctx;
    JSValue key = JS_UNDEFINED;
    if (property->utf8name) {
        key = lk_new_utf8(ctx, property->utf8name, strlen(property->utf8name));
    } else {
        if (!property->name)
            return napi_name_expected;
        JSValueConst name = napi_get(property->name);
        if (!JS_IsString(name) && !JS_IsSymbol(name))
            return napi_name_expected;
        key = JS_DupValue(ctx, name);
    }
    bool is_symbol = JS_IsSymbol(key);
    JSAtom atom = JS_IsException(key) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
    JS_FreeValue(ctx, key);
    if (atom == JS_ATOM_NULL)
        return napi_pending_exception;
    int flags = JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_CONFIGURABLE;
    if (property->attributes & napi_enumerable)
        flags |= JS_PROP_ENUMERABLE;
    if (property->attributes & napi_configurable)
        flags |= JS_PROP_CONFIGURABLE;
    int writable = JS_PROP_HAS_WRITABLE | (property->attributes & napi_writable ? JS_PROP_WRITABLE : 0);
    napi_status refused = napi_invalid_arg;
    JSValue value = JS_UNDEFINED;
    JSValue getter = JS_UNDEFINED;
    JSValue setter = JS_UNDEFINED;
    int defined = -1;
    if (property->getter || property->setter) {
        if (property->getter) {
            getter = napi_function_complete(env, napi_accessor_name(ctx, "get ", atom, is_symbol), property->getter, property->data);
            flags |= JS_PROP_HAS_GET;
        }
        if (property->setter && !JS_IsException(getter)) {
            setter = napi_function_complete(env, napi_accessor_name(ctx, "set ", atom, is_symbol), property->setter, property->data);
            flags |= JS_PROP_HAS_SET;
        }
    } else if (property->method) {
        JSValue name = is_symbol ? js_empty_string(ctx->rt) : JS_AtomToString(ctx, atom);
        value = napi_function_complete(env, name, property->method, property->data);
        flags |= writable | JS_PROP_HAS_VALUE;
        refused = napi_generic_failure;
    } else {
        value = property->value ? JS_DupValue(ctx, napi_get(property->value)) : JS_UNDEFINED;
        flags |= writable | JS_PROP_HAS_VALUE;
    }
    if (!JS_IsException(value) && !JS_IsException(getter) && !JS_IsException(setter))
        defined = JS_DefineProperty(ctx, object, atom, value, getter, setter, flags);
    JS_FreeValue(ctx, value);
    JS_FreeValue(ctx, getter);
    JS_FreeValue(ctx, setter);
    JS_FreeAtom(ctx, atom);
    if (defined < 0)
        return napi_pending_exception;
    return defined ? napi_ok : refused;
}

napi_status napi_define_properties(napi_env env, napi_value object_value, size_t property_count, const napi_property_descriptor *properties)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, object_value);
    NAPI_REQUIRE(env, properties || property_count == 0, napi_invalid_arg);
    NAPI_OBJECT(env, object, object_value);
    for (size_t i = 0; i < property_count; i++) {
        napi_status status = napi_define_property(env, object, &properties[i]);
        NAPI_RETURN_IF_EXCEPTION(env);
        if (status != napi_ok)
            return napi_set_last_error(env, status);
    }
    NAPI_OK(env);
}

napi_status napi_define_class(napi_env env, const char *name, size_t length, napi_callback constructor, void *data,
    size_t property_count, const napi_property_descriptor *properties, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, name);
    NAPI_CHECK_ARG(env, constructor);
    NAPI_REQUIRE(env, properties || property_count == 0, napi_invalid_arg);
    JSContext *ctx = env->ctx;
    JSValue function = lk_decode(lk_own(ctx, napi_function_new(env, napi_new_name(ctx, name, length), constructor, data)));
    NAPI_RETURN_IF_EXCEPTION(env);
    JSValue prototype = JS_NewObject(ctx);
    NAPI_RETURN_IF_EXCEPTION(env);
    napi_status status = napi_ok;
    for (size_t i = 0; i < property_count && status == napi_ok; i++) {
        JSValueConst target = properties[i].attributes & napi_static ? function : prototype;
        status = napi_define_property(env, target, &properties[i]);
    }
    if (JS_HasException(ctx)) {
        JS_FreeValue(ctx, prototype);
        return napi_set_last_error(env, napi_pending_exception);
    }
    if (!napi_function_adopt(ctx, function, prototype)) {
        if (!JS_HasException(ctx))
            JS_ThrowOutOfMemory(ctx);
        return napi_set_last_error(env, napi_pending_exception);
    }
    if (status != napi_ok)
        return napi_set_last_error(env, status);
    *result = napi_lend(env, function);
    NAPI_OK(env);
}

static JSValue *napi_arguments(JSContext *ctx, size_t argc, const napi_value *argv, JSValue *inline_arguments)
{
    JSValue *arguments = argc <= 8 ? inline_arguments : js_malloc(ctx, sizeof(JSValue) * argc);
    if (!arguments)
        return NULL;
    for (size_t i = 0; i < argc; i++)
        arguments[i] = argv[i] ? napi_get(argv[i]) : JS_UNDEFINED;
    return arguments;
}

napi_status napi_call_function(napi_env env, napi_value receiver, napi_value function, size_t argc, const napi_value *argv, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, receiver);
    NAPI_REQUIRE(env, argc == 0 || argv, napi_invalid_arg);
    NAPI_CHECK_ARG(env, function);
    JSContext *ctx = env->ctx;
    LkValue callee = (LkValue)(uintptr_t)function;
    NAPI_REQUIRE(env, JS_IsFunction(ctx, lk_decode(callee)) || Bun__JSValue__isAsyncContextFrame(callee), napi_invalid_arg);
    NAPI_REQUIRE(env, argc <= INT_MAX, napi_invalid_arg);
    LkValue inline_arguments[8];
    LkValue *arguments = argc <= 8 ? inline_arguments : js_malloc(ctx, sizeof(LkValue) * argc);
    NAPI_REQUIRE(env, arguments, napi_generic_failure);
    for (size_t i = 0; i < argc; i++)
        arguments[i] = argv[i] ? (LkValue)(uintptr_t)argv[i] : LK_UNDEFINED;
    LkValue returned = lk_call_with_async_context(ctx, callee, (LkValue)(uintptr_t)receiver, argc, arguments);
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
    if (result)
        *result = (napi_value)(uintptr_t)(returned == LK_EMPTY ? LK_UNDEFINED : returned);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_new_instance(napi_env env, napi_value constructor, size_t argc, const napi_value *argv, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, constructor);
    NAPI_REQUIRE(env, argc == 0 || argv, napi_invalid_arg);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    JSValue callee = napi_get(constructor);
    NAPI_REQUIRE(env, JS_IsFunction(ctx, callee), napi_invalid_arg);
    NAPI_REQUIRE(env, argc <= INT_MAX, napi_invalid_arg);
    JSValue inline_arguments[8];
    JSValue *arguments = napi_arguments(ctx, argc, argv, inline_arguments);
    NAPI_REQUIRE(env, arguments, napi_generic_failure);
    JSValue value = JS_CallConstructor(ctx, callee, argc, vc(arguments));
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, value);
    NAPI_OK(env);
}

static JSValue napi_new_error(JSContext *ctx, JSErrorEnum type, JSValue message)
{
    if (JS_IsException(message))
        return message;
    JSValueConst prototype = type == JS_PLAIN_ERROR ? ctx->class_proto[JS_CLASS_ERROR] : ctx->native_error_proto[type];
    JSValue error = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_ERROR);
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, message);
        return error;
    }
    if (JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    build_backtrace(ctx, error, JS_UNDEFINED, NULL, 0, 0, 0);
    return error;
}

/// Takes `code`: undefined for none.
static JSValue napi_new_coded_error(JSContext *ctx, JSErrorEnum type, JSValue code, JSValue message)
{
    JSValue error = napi_new_error(ctx, type, message);
    if (JS_IsException(error) || JS_IsException(code)) {
        JS_FreeValue(ctx, code);
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    if (!JS_IsUndefined(code) && JS_DefinePropertyValueStr(ctx, error, "code", code, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return error;
}

static napi_status napi_create_error_of(napi_env env, napi_value code, napi_value message, JSErrorEnum type, napi_value *result)
{
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, message);
    NAPI_REQUIRE(env, JS_IsString(napi_get(message)) && (!code || JS_IsString(napi_get(code))), napi_string_expected);
    JSContext *ctx = env->ctx;
    NapiStash stash __attribute__((cleanup(napi_unstash))) = napi_stash(ctx);
    JSValue error = napi_new_coded_error(ctx, type, code ? JS_DupValue(ctx, napi_get(code)) : JS_UNDEFINED,
        JS_DupValue(ctx, napi_get(message)));
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, error);
    NAPI_OK(env);
}

napi_status napi_create_error(napi_env env, napi_value code, napi_value message, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_create_error_of(env, code, message, JS_PLAIN_ERROR, result);
}

napi_status napi_create_type_error(napi_env env, napi_value code, napi_value message, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_create_error_of(env, code, message, JS_TYPE_ERROR, result);
}

napi_status napi_create_range_error(napi_env env, napi_value code, napi_value message, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_create_error_of(env, code, message, JS_RANGE_ERROR, result);
}

napi_status node_api_create_syntax_error(napi_env env, napi_value code, napi_value message, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_create_error_of(env, code, message, JS_SYNTAX_ERROR, result);
}

static napi_status napi_throw_error_of(napi_env env, const char *code, const char *message, JSErrorEnum type)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, message);
    JSContext *ctx = env->ctx;
    JSValue error = napi_new_coded_error(ctx, type, code ? lk_new_utf8(ctx, code, strlen(code)) : JS_UNDEFINED,
        lk_new_utf8(ctx, message, strlen(message)));
    NAPI_RETURN_IF_EXCEPTION(env);
    JS_Throw(ctx, error);
    NAPI_OK(env);
}

napi_status napi_throw_error(napi_env env, const char *code, const char *message)
{
    return napi_throw_error_of(env, code, message, JS_PLAIN_ERROR);
}

napi_status napi_throw_type_error(napi_env env, const char *code, const char *message)
{
    return napi_throw_error_of(env, code, message, JS_TYPE_ERROR);
}

napi_status napi_throw_range_error(napi_env env, const char *code, const char *message)
{
    return napi_throw_error_of(env, code, message, JS_RANGE_ERROR);
}

napi_status node_api_throw_syntax_error(napi_env env, const char *code, const char *message)
{
    return napi_throw_error_of(env, code, message, JS_SYNTAX_ERROR);
}

napi_status napi_throw(napi_env env, napi_value error)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, error);
    JS_Throw(env->ctx, JS_DupValue(env->ctx, napi_get(error)));
    NAPI_OK(env);
}

napi_status napi_is_exception_pending(napi_env env, bool *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    *result = JS_HasException(env->ctx) && !napi_is_terminating(env->ctx);
    return napi_clear_error(env);
}

napi_status napi_get_and_clear_last_exception(napi_env env, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    if (JS_HasException(ctx) && !napi_is_terminating(ctx))
        *result = napi_hand(env, JS_GetException(ctx));
    else
        *result = napi_lend(env, JS_UNDEFINED);
    NAPI_OK(env);
}

napi_status napi_fatal_exception(napi_env env, napi_value error)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, error);
    Bun__reportUnhandledError(env->ctx, (LkValue)(uintptr_t)error);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_typeof(napi_env env, napi_value value, napi_valuetype *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    JSValueConst v = napi_get(value);
    if (JS_IsNumber(v))
        *result = napi_number;
    else if (JS_IsUndefined(v))
        *result = napi_undefined;
    else if (JS_IsNull(v))
        *result = napi_null;
    else if (JS_IsBool(v))
        *result = napi_boolean;
    else if (JS_IsString(v))
        *result = napi_string;
    else if (JS_IsSymbol(v))
        *result = napi_symbol;
    else if (JS_IsBigInt(v))
        *result = napi_bigint;
    else if (napi_external_of(v))
        *result = napi_external;
    else if (JS_IsFunction(env->ctx, v) || Bun__JSValue__isAsyncContextFrame((LkValue)(uintptr_t)value))
        *result = napi_function;
    else if (JS_IsObject(v))
        *result = napi_object;
    else
        return napi_set_last_error(env, napi_generic_failure);
    return napi_clear_error(env);
}

static napi_status napi_get_number(napi_env env, napi_value value, const void *result, double *number)
{
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, value);
    NAPI_REQUIRE(env, JS_IsNumber(napi_get(value)), napi_number_expected);
    JS_ToFloat64(env->ctx, number, napi_get(value));
    return napi_ok;
}

napi_status napi_get_value_double(napi_env env, napi_value value, double *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    double number;
    napi_status status = napi_get_number(env, value, result, &number);
    if (status != napi_ok)
        return status;
    *result = number;
    NAPI_OK(env);
}

napi_status napi_get_value_int32(napi_env env, napi_value value, int32_t *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    double number;
    napi_status status = napi_get_number(env, value, result, &number);
    if (status != napi_ok)
        return status;
    JS_ToInt32(env->ctx, result, napi_get(value));
    NAPI_OK(env);
}

napi_status napi_get_value_uint32(napi_env env, napi_value value, uint32_t *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    double number;
    napi_status status = napi_get_number(env, value, result, &number);
    if (status != napi_ok)
        return status;
    JS_ToUint32(env->ctx, result, napi_get(value));
    NAPI_OK(env);
}

napi_status napi_get_value_int64(napi_env env, napi_value value, int64_t *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    double number;
    napi_status status = napi_get_number(env, value, result, &number);
    if (status != napi_ok)
        return status;
    if (!isfinite(number))
        *result = 0;
    else if (number >= 0x1p63)
        *result = INT64_MAX;
    else if (number <= -0x1p63)
        *result = INT64_MIN;
    else
        *result = (int64_t)number;
    NAPI_OK(env);
}

napi_status napi_get_value_bool(napi_env env, napi_value value, bool *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, JS_IsBool(napi_get(value)), napi_boolean_expected);
    *result = JS_VALUE_GET_BOOL(napi_get(value));
    NAPI_OK(env);
}

napi_status napi_create_double(napi_env env, double value, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    *result = napi_hand(env, JS_NewNumber(env->ctx, value));
    NAPI_OK(env);
}

napi_status napi_create_object(napi_env env, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    JSValue object = JS_NewObject(env->ctx);
    NAPI_REQUIRE(env, !JS_IsException(object), napi_generic_failure);
    *result = napi_hand(env, object);
    NAPI_OK(env);
}

napi_status napi_get_global(napi_env env, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    *result = napi_hand(env, JS_GetGlobalObject(env->ctx));
    NAPI_OK(env);
}

/// The engine sets a property as sloppy code does: what is refused stays as it was.
static void napi_put(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value)
{
    JS_SetPropertyInternal2(ctx, object, key, JS_DupValue(ctx, value), object, 0);
}

napi_status napi_set_property(napi_env env, napi_value target, napi_value key, napi_value value)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, key);
    NAPI_CHECK_ARG(env, value);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_ValueToAtom(env->ctx, napi_get(key));
    NAPI_RETURN_IF_EXCEPTION(env);
    napi_put(env->ctx, object, atom, napi_get(value));
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_has_property(napi_env env, napi_value target, napi_value key, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, key);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_ValueToAtom(env->ctx, napi_get(key));
    NAPI_RETURN_IF_EXCEPTION(env);
    int has = JS_HasProperty(env->ctx, object, atom);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = has > 0;
    NAPI_OK(env);
}

static napi_status napi_read(napi_env env, JSValueConst object, JSAtom atom, napi_value *result)
{
    JSValue value = JS_GetProperty(env->ctx, object, atom);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, value);
    NAPI_OK(env);
}

napi_status napi_get_property(napi_env env, napi_value target, napi_value key, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, key);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_ValueToAtom(env->ctx, napi_get(key));
    NAPI_RETURN_IF_EXCEPTION(env);
    return napi_read(env, object, atom, result);
}

napi_status napi_delete_property(napi_env env, napi_value target, napi_value key, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, key);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_ValueToAtom(env->ctx, napi_get(key));
    NAPI_RETURN_IF_EXCEPTION(env);
    int deleted = JS_DeleteProperty(env->ctx, object, atom, 0);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    if (result)
        *result = deleted > 0;
    NAPI_OK(env);
}

napi_status napi_has_own_property(napi_env env, napi_value target, napi_value key, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, key);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    NAPI_REQUIRE(env, JS_IsString(napi_get(key)) || JS_IsSymbol(napi_get(key)), napi_name_expected);
    JSAtom atom = JS_ValueToAtom(env->ctx, napi_get(key));
    NAPI_RETURN_IF_EXCEPTION(env);
    int has = JS_GetOwnProperty(env->ctx, NULL, object, atom);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = has > 0;
    NAPI_OK(env);
}

static JSAtom napi_named_atom(JSContext *ctx, const char *name)
{
    JSValue text = lk_new_utf8(ctx, name, strlen(name));
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    return atom;
}

napi_status napi_set_named_property(napi_env env, napi_value target, const char *name, napi_value value)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, name);
    NAPI_CHECK_ARG(env, value);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = napi_named_atom(env->ctx, name);
    NAPI_RETURN_IF_EXCEPTION(env);
    napi_put(env->ctx, object, atom, napi_get(value));
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_has_named_property(napi_env env, napi_value target, const char *name, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, name);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = napi_named_atom(env->ctx, name);
    NAPI_RETURN_IF_EXCEPTION(env);
    int has = JS_HasProperty(env->ctx, object, atom);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = has > 0;
    NAPI_OK(env);
}

napi_status napi_get_named_property(napi_env env, napi_value target, const char *name, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, name);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = napi_named_atom(env->ctx, name);
    NAPI_RETURN_IF_EXCEPTION(env);
    return napi_read(env, object, atom, result);
}

napi_status napi_set_element(napi_env env, napi_value target, uint32_t index, napi_value value)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, value);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_NewAtomUInt32(env->ctx, index);
    NAPI_RETURN_IF_EXCEPTION(env);
    napi_put(env->ctx, object, atom, napi_get(value));
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_has_element(napi_env env, napi_value target, uint32_t index, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_NewAtomUInt32(env->ctx, index);
    NAPI_RETURN_IF_EXCEPTION(env);
    int has = JS_HasProperty(env->ctx, object, atom);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = has > 0;
    NAPI_OK(env);
}

napi_status napi_get_element(napi_env env, napi_value target, uint32_t index, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_NewAtomUInt32(env->ctx, index);
    NAPI_RETURN_IF_EXCEPTION(env);
    return napi_read(env, object, atom, result);
}

napi_status napi_delete_element(napi_env env, napi_value target, uint32_t index, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    JSAtom atom = JS_NewAtomUInt32(env->ctx, index);
    NAPI_RETURN_IF_EXCEPTION(env);
    int deleted = JS_DeleteProperty(env->ctx, object, atom, 0);
    JS_FreeAtom(env->ctx, atom);
    NAPI_RETURN_IF_EXCEPTION(env);
    if (result)
        *result = deleted > 0;
    NAPI_OK(env);
}

/// The names of an object and its prototypes, each once, in an open table that the atoms of `keys` index.
typedef struct NapiKeys {
    JSAtom *keys;
    size_t length;
    size_t capacity;
    uint32_t *table;
    size_t table_size;
} NapiKeys;

static void napi_keys_destroy(JSContext *ctx, NapiKeys *keys)
{
    for (size_t i = 0; i < keys->length; i++)
        JS_FreeAtom(ctx, keys->keys[i]);
    free(keys->keys);
    free(keys->table);
}

static size_t napi_keys_slot(const NapiKeys *keys, JSAtom atom)
{
    size_t slot = (atom * 0x9e3779b1u) & (keys->table_size - 1);
    while (keys->table[slot] && keys->keys[keys->table[slot] - 1] != atom)
        slot = (slot + 1) & (keys->table_size - 1);
    return slot;
}

static void napi_keys_add(JSContext *ctx, NapiKeys *keys, JSAtom atom)
{
    if ((keys->length + 1) * 2 > keys->table_size) {
        size_t size = keys->table_size ? keys->table_size * 2 : 64;
        free(keys->table);
        keys->table = calloc(size, sizeof(*keys->table));
        if (!keys->table)
            abort();
        keys->table_size = size;
        for (size_t i = 0; i < keys->length; i++)
            keys->table[napi_keys_slot(keys, keys->keys[i])] = i + 1;
    }
    size_t slot = napi_keys_slot(keys, atom);
    if (keys->table[slot])
        return;
    if (keys->length == keys->capacity) {
        size_t capacity = keys->capacity ? keys->capacity * 2 : 32;
        JSAtom *atoms = realloc(keys->keys, capacity * sizeof(*atoms));
        if (!atoms)
            abort();
        keys->keys = atoms;
        keys->capacity = capacity;
    }
    keys->keys[keys->length] = JS_DupAtom(ctx, atom);
    keys->table[slot] = ++keys->length;
}

/// How many prototypes a walk follows before it throws, as in JavaScriptCore: the traps of a proxy can make a chain
/// that never ends.
enum {
    NAPI_LONGEST_CHAIN = 40000,
};

/// Collects the own names of `object` and, with `prototypes`, of its chain.
static bool napi_keys_collect(JSContext *ctx, NapiKeys *keys, JSValueConst object, int flags, bool prototypes)
{
    JSValue current = JS_DupValue(ctx, object);
    for (int depth = 0; JS_IsObject(current); depth++) {
        LkValue held = lk_own(ctx, current);
        if (depth > NAPI_LONGEST_CHAIN) {
            JS_ThrowStackOverflow(ctx);
            return false;
        }
        JSPropertyEnum *names;
        uint32_t count;
        if (JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(held), flags) < 0)
            return false;
        for (uint32_t i = 0; i < count; i++)
            napi_keys_add(ctx, keys, names[i].atom);
        JS_FreePropertyEnum(ctx, names, count);
        if (!prototypes)
            return true;
        current = JS_GetPrototype(ctx, lk_decode(held));
    }
    return !JS_IsException(current);
}

/// Whether the descriptor of `key` passes the `filter`: -1 when asking for it throws. With `prototypes` the chain of
/// `object` is climbed again, up to what has the key. V8 never filters the keys of a proxy and the indices of a string
/// for being writable or configurable.
static int napi_key_passes(JSContext *ctx, JSValueConst object, bool prototypes, JSAtom key, napi_key_filter filter)
{
    LkValue owner = lk_own(ctx, JS_DupValue(ctx, object));
    JSPropertyDescriptor descriptor;
    int found;
    for (int depth = 0;; depth++) {
        if (depth > NAPI_LONGEST_CHAIN) {
            JS_ThrowStackOverflow(ctx);
            return -1;
        }
        found = JS_GetOwnProperty(ctx, &descriptor, lk_decode(owner), key);
        if (found || !prototypes)
            break;
        LkValue prototype = lk_own(ctx, JS_GetPrototype(ctx, lk_decode(owner)));
        if (prototype == LK_EMPTY)
            return -1;
        if (!JS_IsObject(lk_decode(prototype)))
            break;
        owner = prototype;
    }
    if (found < 0)
        return -1;
    if (!found)
        descriptor = (JSPropertyDescriptor){ .getter = JS_UNDEFINED, .setter = JS_UNDEFINED, .value = JS_UNDEFINED };
    JS_FreeValue(ctx, descriptor.getter);
    JS_FreeValue(ctx, descriptor.setter);
    JS_FreeValue(ctx, descriptor.value);
    const JSObject *holder = JS_VALUE_GET_OBJ(lk_decode(owner));
    uint32_t index;
    bool is_exempt = holder->class_id == JS_CLASS_PROXY
        || (holder->class_id == JS_CLASS_STRING && JS_AtomIsArrayIndex(ctx, &index, key)
            && JS_IsString(holder->u.object_data) && index < JS_VALUE_GET_STRING(holder->u.object_data)->len);
    bool include = true;
    if (filter & napi_key_enumerable)
        include = descriptor.flags & JS_PROP_ENUMERABLE;
    if (include && (filter & napi_key_writable))
        include = is_exempt || (descriptor.flags & JS_PROP_GETSET) || (descriptor.flags & JS_PROP_WRITABLE);
    if (include && (filter & napi_key_configurable))
        include = is_exempt || (descriptor.flags & JS_PROP_CONFIGURABLE);
    return include;
}

static JSValue napi_key_value(JSContext *ctx, JSAtom key, bool keep_numbers)
{
    uint32_t index;
    if (keep_numbers && JS_AtomIsArrayIndex(ctx, &index, key))
        return JS_NewUint32(ctx, index);
    return JS_AtomToValue(ctx, key);
}

static napi_status napi_list_keys(napi_env env, JSValueConst object, int flags, bool prototypes, napi_key_filter filter,
    bool keep_numbers, napi_value *result)
{
    JSContext *ctx = env->ctx;
    NapiKeys keys = { 0 };
    JSValue array = JS_UNDEFINED;
    bool failed = !napi_keys_collect(ctx, &keys, object, flags, prototypes);
    if (!failed) {
        array = JS_NewArray(ctx);
        failed = JS_IsException(array);
    }
    uint32_t length = 0;
    for (size_t i = 0; i < keys.length && !failed; i++) {
        size_t mark = lk_scope_open(env->runtime);
        int passes = filter ? napi_key_passes(ctx, object, prototypes, keys.keys[i], filter) : 1;
        lk_scope_close(env->runtime, mark);
        failed = passes < 0;
        if (passes <= 0)
            continue;
        JSValue value = napi_key_value(ctx, keys.keys[i], keep_numbers);
        failed = JS_IsException(value)
            || JS_DefinePropertyValueUint32(ctx, array, length++, value, JS_PROP_C_W_E) < 0;
    }
    napi_keys_destroy(ctx, &keys);
    if (failed) {
        JS_FreeValue(ctx, array);
        return napi_set_last_error(env, napi_pending_exception);
    }
    *result = napi_hand(env, array);
    NAPI_OK(env);
}

napi_status napi_get_property_names(napi_env env, napi_value target, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_CHECK_ARG(env, result);
    NAPI_OBJECT(env, object, target);
    return napi_list_keys(env, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY, true, 0, false, result);
}

napi_status napi_get_all_property_names(napi_env env, napi_value target, napi_key_collection_mode mode, napi_key_filter filter,
    napi_key_conversion conversion, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    NAPI_REQUIRE(env, mode == napi_key_include_prototypes || mode == napi_key_own_only, napi_invalid_arg);
    NAPI_REQUIRE(env, conversion == napi_key_keep_numbers || conversion == napi_key_numbers_to_strings, napi_invalid_arg);
    int flags = JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK;
    if (filter & napi_key_skip_symbols)
        flags = JS_GPN_STRING_MASK;
    else if (filter & napi_key_skip_strings)
        flags = JS_GPN_SYMBOL_MASK;
    napi_key_filter attributes = filter & (napi_key_enumerable | napi_key_writable | napi_key_configurable);
    return napi_list_keys(env, object, flags, mode == napi_key_include_prototypes, attributes,
        conversion == napi_key_keep_numbers, result);
}

napi_status napi_object_freeze(napi_env env, napi_value target)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    JS_FreezeObject(env->ctx, object);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status napi_object_seal(napi_env env, napi_value target)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    JS_SealObject(env->ctx, object);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_OK(env);
}

napi_status node_api_set_prototype(napi_env env, napi_value target, napi_value value)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, target);
    NAPI_OBJECT(env, object, target);
    NAPI_REQUIRE(env, JS_IsObject(napi_get(value)) || JS_IsNull(napi_get(value)), napi_invalid_arg);
    int set = JS_SetPrototypeInternal(env->ctx, object, napi_get(value), false);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_REQUIRE(env, set > 0, napi_generic_failure);
    NAPI_OK(env);
}

napi_status node_api_create_object_with_properties(napi_env env, napi_value prototype_or_null, const napi_value *names,
    const napi_value *values, size_t count, napi_value *result)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    if (count > 0) {
        NAPI_CHECK_ARG(env, names);
        NAPI_CHECK_ARG(env, values);
    }
    JSContext *ctx = env->ctx;
    for (size_t i = 0; i < count; i++)
        NAPI_REQUIRE(env, names[i] && (JS_IsString(napi_get(names[i])) || JS_IsSymbol(napi_get(names[i]))), napi_name_expected);
    JSValueConst prototype = prototype_or_null ? napi_get(prototype_or_null) : JS_NULL;
    NAPI_REQUIRE(env, JS_IsObject(prototype) || JS_IsNull(prototype), napi_invalid_arg);
    JSValue object = lk_decode(lk_own(ctx, JS_NewObjectProto(ctx, prototype)));
    NAPI_RETURN_IF_EXCEPTION(env);
    for (size_t i = 0; i < count; i++) {
        JSAtom atom = JS_ValueToAtom(ctx, napi_get(names[i]));
        NAPI_RETURN_IF_EXCEPTION(env);
        JSValue value = values[i] ? JS_DupValue(ctx, napi_get(values[i])) : JS_UNDEFINED;
        JS_DefinePropertyValue(ctx, object, atom, value, JS_PROP_C_W_E);
        JS_FreeAtom(ctx, atom);
        NAPI_RETURN_IF_EXCEPTION(env);
    }
    *result = napi_lend(env, object);
    NAPI_OK(env);
}

napi_status napi_coerce_to_bool(napi_env env, napi_value value, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    int truth = JS_ToBool(env->ctx, napi_get(value));
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, JS_NewBool(env->ctx, truth));
    NAPI_OK(env);
}

napi_status napi_coerce_to_number(napi_env env, napi_value value, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    JSValue number = JS_ToNumber(env->ctx, napi_get(value));
    NAPI_REQUIRE(env, !JS_IsException(number), napi_number_expected);
    *result = napi_hand(env, number);
    NAPI_OK(env);
}

napi_status napi_coerce_to_string(napi_env env, napi_value value, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    JSValue text = JS_ToString(env->ctx, napi_get(value));
    NAPI_REQUIRE(env, !JS_IsException(text), napi_string_expected);
    *result = napi_hand(env, text);
    NAPI_OK(env);
}

napi_status napi_coerce_to_object(napi_env env, napi_value value, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    JSValue object = JS_ToObject(env->ctx, napi_get(value));
    NAPI_REQUIRE(env, !JS_IsException(object), napi_object_expected);
    *result = napi_hand(env, object);
    NAPI_OK(env);
}

napi_status napi_instanceof(napi_env env, napi_value object, napi_value constructor, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, object);
    NAPI_CHECK_ARG(env, result);
    *result = false;
    NAPI_CHECK_ARG(env, constructor);
    JSContext *ctx = env->ctx;
    NAPI_OBJECT(env, function, constructor);
    if (!JS_IsFunction(ctx, function)) {
        napi_throw_type_error(env, "ERR_NAPI_CONS_FUNCTION", "Constructor must be a function");
        return napi_set_last_error(env, napi_function_expected);
    }
    int is_instance = JS_IsInstanceOf(ctx, napi_get(object), function);
    NAPI_REQUIRE(env, is_instance >= 0, napi_generic_failure);
    *result = is_instance;
    NAPI_OK(env);
}

static napi_status napi_get_string(napi_env env, napi_value value, void *buffer, size_t size, size_t *written_out, int encoding)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_REQUIRE(env, JS_IsString(napi_get(value)), napi_string_expected);
    LkStringView view;
    NAPI_REQUIRE(env, lk_view(env->ctx, napi_get(value), &view), napi_generic_failure);
    if (!buffer) {
        NAPI_CHECK_ARG(env, written_out);
        if (encoding != NAPI_ENCODING_UTF8)
            *written_out = view.length;
        else if (view.is_16_bit)
            *written_out = Bun__encoding__byteLengthUTF16AsUTF8(view.characters, view.length);
        else
            *written_out = Bun__encoding__byteLengthLatin1AsUTF8(view.characters, view.length);
        NAPI_OK(env);
    }
    if (size == 0) {
        if (written_out)
            *written_out = 0;
        NAPI_OK(env);
    }
    size_t longest = encoding == NAPI_ENCODING_UTF8 ? (view.is_16_bit ? 3 : 2) * view.length : view.length;
    if (size - 1 > longest)
        size = longest + 1;
    size_t bytes = encoding == NAPI_ENCODING_UTF16LE ? 2 * (size - 1) : size - 1;
    size_t written;
    if (view.is_16_bit)
        written = Bun__encoding__writeUTF16(view.characters, view.length, buffer, bytes, encoding);
    else if (encoding == NAPI_ENCODING_UTF16LE)
        written = Bun__encoding__writeLatin1(view.characters, view.length < size ? view.length : size, buffer, bytes, encoding);
    else
        written = Bun__encoding__writeLatin1(view.characters, view.length, buffer, bytes, encoding);
    if (encoding == NAPI_ENCODING_UTF16LE)
        written /= 2;
    if (written_out)
        *written_out = written;
    if (written < size) {
        if (encoding == NAPI_ENCODING_UTF16LE)
            memset((char *)buffer + 2 * written, 0, 2);
        else
            ((char *)buffer)[written] = '\0';
    }
    NAPI_OK(env);
}

napi_status napi_get_value_string_utf8(napi_env env, napi_value value, char *buffer, size_t size, size_t *written)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_get_string(env, value, buffer, size, written, NAPI_ENCODING_UTF8);
}

napi_status napi_get_value_string_latin1(napi_env env, napi_value value, char *buffer, size_t size, size_t *written)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_get_string(env, value, buffer, size, written, NAPI_ENCODING_LATIN1);
}

napi_status napi_get_value_string_utf16(napi_env env, napi_value value, char16_t *buffer, size_t size, size_t *written)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    return napi_get_string(env, value, buffer, size, written, NAPI_ENCODING_UTF16LE);
}

/// A string is freed in the middle of whatever lets go of it. If that is a native function, the finalizer runs when the
/// function has returned, and its caller gets what the finalizer throws, as in Bun. Otherwise it waits for the event loop.
static void napi_string_release(void *characters, void *opaque)
{
    NapiString *string = opaque;
    LkRuntime *runtime = lk_thread_runtime;
    if (runtime != string->env->runtime) {
        napi_string_wait(string);
        return;
    }
    napi_strings_take_waiting();
    const JSStackFrame *frame = runtime->rt->current_stack_frame;
    bool is_in_addon = frame && JS_IsObject(frame->cur_func)
        && JS_VALUE_GET_OBJ(frame->cur_func)->class_id == napi_state_of(runtime->rt)->function_class;
    if (!string->callback || string->env->is_dead || is_in_addon || !lk_after_call_add(runtime, &string->after_call))
        napi_string_enqueue(string);
}

/// The addon keeps its memory if this fails. A string of at most one character is a copy, and the addon gets its memory
/// back at once; `copied` stays false there as in Bun.
static napi_status napi_create_external_string(napi_env env, void *characters, size_t length, bool is_16_bit,
    napi_finalize callback, void *hint, napi_value *result, bool *copied)
{
    NAPI_UNGATED(env);
    NAPI_REQUIRE(env, length == 0 || characters, napi_invalid_arg);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, length == NAPI_AUTO_LENGTH || length <= INT_MAX, napi_invalid_arg);
    if (length == NAPI_AUTO_LENGTH) {
        if (is_16_bit) {
            const char16_t *units = characters;
            for (length = 0; units[length]; length++)
                ;
        } else {
            length = strlen(characters);
        }
    }
    bool is_copy = length <= 1;
    JSValue text;
    if (is_copy) {
        text = is_16_bit ? lk_new_utf16(env->ctx, characters, length) : lk_new_latin1(env->ctx, characters, length);
    } else {
        NapiString *string = malloc(sizeof(*string));
        if (!string)
            return napi_set_last_error(env, napi_generic_failure);
        *string = (NapiString){
            .after_call.run = napi_string_finalize, .env = env, .callback = callback, .characters = characters, .hint = hint,
        };
        text = lk_new_shared_string(env->ctx, characters, length, is_16_bit, napi_string_release, string);
        if (JS_IsException(text))
            free(string);
        else
            env->ref_count++;
    }
    if (JS_IsException(text)) {
        napi_discard_exception(env->ctx);
        return napi_set_last_error(env, napi_generic_failure);
    }
    *result = napi_hand(env, text);
    if (copied)
        *copied = false;
    if (is_copy)
        napi_env_call_finalizer(env, callback, characters, hint);
    NAPI_OK(env);
}

napi_status node_api_create_external_string_latin1(napi_env env, char *characters, size_t length, napi_finalize callback,
    void *hint, napi_value *result, bool *copied)
{
    return napi_create_external_string(env, characters, length, false, callback, hint, result, copied);
}

napi_status node_api_create_external_string_utf16(napi_env env, char16_t *characters, size_t length, napi_finalize callback,
    void *hint, napi_value *result, bool *copied)
{
    return napi_create_external_string(env, characters, length, true, callback, hint, result, copied);
}

napi_status node_api_create_property_key_latin1(napi_env env, const char *characters, size_t length, napi_value *result)
{
    return napi_create_string_latin1(env, characters, length, result);
}

napi_status node_api_create_property_key_utf16(napi_env env, const char16_t *characters, size_t length, napi_value *result)
{
    return napi_create_string_utf16(env, characters, length, result);
}

napi_status node_api_create_property_key_utf8(napi_env env, const char *characters, size_t length, napi_value *result)
{
    return napi_create_string_utf8(env, characters, length, result);
}

/// A symbol whose description is the text of `description`. Takes `description`.
static JSValue napi_new_symbol(JSContext *ctx, JSValue description, int type)
{
    JSValue text = JS_ToStringFree(ctx, description);
    if (!JS_IsException(text) && JS_VALUE_GET_TAG(text) == JS_TAG_STRING_ROPE)
        text = JS_ToStringFree(ctx, js_linearize_string_rope(ctx, text));
    if (JS_IsException(text))
        return text;
    return JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(text), type);
}

napi_status napi_create_symbol(napi_env env, napi_value description, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    JSValue symbol;
    if (description) {
        NAPI_REQUIRE(env, JS_IsString(napi_get(description)), napi_string_expected);
        symbol = napi_new_symbol(ctx, JS_DupValue(ctx, napi_get(description)), JS_ATOM_TYPE_SYMBOL);
    } else {
        symbol = JS_NewSymbolInternal(ctx, NULL, JS_ATOM_TYPE_SYMBOL);
    }
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, symbol);
    NAPI_OK(env);
}

napi_status node_api_symbol_for(napi_env env, const char *description, size_t length, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    if (!description) {
        NAPI_REQUIRE(env, length == 0, napi_invalid_arg);
        description = "";
    }
    JSContext *ctx = env->ctx;
    JSValue symbol = napi_new_symbol(ctx, napi_new_name(ctx, description, length), JS_ATOM_TYPE_GLOBAL_SYMBOL);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, symbol);
    NAPI_OK(env);
}

napi_status napi_get_date_value(napi_env env, napi_value value, double *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, value);
    JSValueConst date = napi_get(value);
    NAPI_REQUIRE(env, JS_IsDate(date), napi_date_expected);
    JS_ToFloat64(env->ctx, result, JS_VALUE_GET_OBJ(date)->u.object_data);
    NAPI_OK(env);
}

static bool napi_is_big_int(napi_value value)
{
    return JS_IsBigInt(napi_get(value));
}

/// The two's complement words of a BigInt. `buffer` holds them for a short one.
static const JSBigInt *napi_big_int(JSValueConst value, JSBigIntBuf *buffer)
{
    if (JS_VALUE_GET_TAG(value) == JS_TAG_SHORT_BIG_INT)
        return js_bigint_set_short(buffer, value);
    return JS_VALUE_GET_PTR(value);
}

static uint32_t napi_big_int_limb(const JSBigInt *number, size_t index)
{
    if (index < number->len)
        return number->tab[index];
    return js_bigint_sign(number) ? UINT32_MAX : 0;
}

static uint64_t napi_big_int_low(const JSBigInt *number)
{
    return napi_big_int_limb(number, 0) | (uint64_t)napi_big_int_limb(number, 1) << 32;
}

napi_status napi_create_bigint_int64(napi_env env, int64_t value, napi_value *result)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, result);
    JSValue number = JS_NewBigInt64(env->ctx, value);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, number);
    NAPI_OK(env);
}

napi_status napi_create_bigint_uint64(napi_env env, uint64_t value, napi_value *result)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, result);
    JSValue number = JS_NewBigUint64(env->ctx, value);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, number);
    NAPI_OK(env);
}

napi_status napi_create_bigint_words(napi_env env, int sign_bit, size_t word_count, const uint64_t *words, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, words);
    NAPI_REQUIRE(env, word_count <= INT_MAX, napi_invalid_arg);
    JSContext *ctx = env->ctx;
    if (word_count > (1 << 20) / 64) {
        JS_ThrowRangeError(ctx, "Out of memory");
        return napi_set_last_error(env, napi_pending_exception);
    }
    while (word_count > 0 && words[word_count - 1] == 0)
        word_count--;
    size_t length = 2 * word_count + 1;
    JSBigInt *number = js_bigint_new(ctx, length);
    NAPI_RETURN_IF_EXCEPTION(env);
    NAPI_REQUIRE(env, number, napi_generic_failure);
    uint32_t carry = 1;
    for (size_t i = 0; i < length; i++) {
        uint32_t limb = i / 2 < word_count ? (uint32_t)(words[i / 2] >> (i % 2 * 32)) : 0;
        if (sign_bit && word_count) {
            limb = ~limb + carry;
            carry = carry && limb == 0;
        }
        number->tab[i] = limb;
    }
    number = js_bigint_normalize(ctx, number);
    *result = napi_hand(env, JS_CompactBigInt(ctx, number));
    NAPI_OK(env);
}

napi_status napi_get_value_bigint_int64(napi_env env, napi_value value, int64_t *result, bool *lossless)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, lossless);
    NAPI_REQUIRE(env, napi_is_big_int(value), napi_bigint_expected);
    JSBigIntBuf buffer;
    const JSBigInt *number = napi_big_int(napi_get(value), &buffer);
    *result = (int64_t)napi_big_int_low(number);
    *lossless = number->len <= 2;
    NAPI_OK(env);
}

napi_status napi_get_value_bigint_uint64(napi_env env, napi_value value, uint64_t *result, bool *lossless)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, lossless);
    NAPI_REQUIRE(env, napi_is_big_int(value), napi_bigint_expected);
    JSBigIntBuf buffer;
    const JSBigInt *number = napi_big_int(napi_get(value), &buffer);
    *result = napi_big_int_low(number);
    bool is_negative = js_bigint_sign(number);
    *lossless = !is_negative && (number->len <= 2 || (number->len == 3 && number->tab[2] == 0));
    NAPI_OK(env);
}

napi_status napi_get_value_bigint_words(napi_env env, napi_value value, int *sign_bit, size_t *word_count, uint64_t *words)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, word_count);
    NAPI_REQUIRE(env, napi_is_big_int(value), napi_bigint_expected);
    NAPI_REQUIRE(env, (!sign_bit && !words) || (sign_bit && words), napi_invalid_arg);
    JSBigIntBuf buffer;
    const JSBigInt *number = napi_big_int(napi_get(value), &buffer);
    bool is_negative = js_bigint_sign(number);
    uint32_t *magnitude = js_malloc(env->ctx, sizeof(uint32_t) * (number->len + 1));
    NAPI_REQUIRE(env, magnitude, napi_generic_failure);
    uint32_t carry = 1;
    size_t used = 0;
    for (size_t i = 0; i < number->len; i++) {
        uint32_t limb = number->tab[i];
        if (is_negative) {
            limb = ~limb + carry;
            carry = carry && limb == 0;
        }
        magnitude[i] = limb;
        if (limb)
            used = i + 1;
    }
    magnitude[number->len] = 0;
    size_t actual = (used + 1) / 2;
    if (words) {
        *sign_bit = is_negative;
        for (size_t i = 0; i < *word_count && i < actual; i++)
            words[i] = magnitude[2 * i] | (uint64_t)(2 * i + 1 < used ? magnitude[2 * i + 1] : 0) << 32;
    }
    *word_count = actual;
    js_free(env->ctx, magnitude);
    NAPI_OK(env);
}

napi_status napi_create_external(napi_env env, void *data, napi_finalize callback, void *hint, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    JSValue external = napi_external_new(env->ctx, env, data, callback, hint);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, external);
    NAPI_OK(env);
}

napi_status napi_get_value_external(napi_env env, napi_value value, void **result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, value);
    NapiExternal *external = napi_external_of(napi_get(value));
    NAPI_REQUIRE(env, external, napi_invalid_arg);
    *result = external->data;
    NAPI_OK(env);
}

napi_status napi_wrap(napi_env env, napi_value js_object, void *native_object, napi_finalize callback, void *hint, napi_ref *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, js_object);
    JSContext *ctx = env->ctx;
    JSValueConst object = napi_get(js_object);
    NAPI_REQUIRE(env, JS_IsObject(object), napi_invalid_arg);
    NAPI_REQUIRE(env, !napi_wrap_of(ctx, object), napi_invalid_arg);
    NapiRef *ref = napi_ref_new(env, object, 0);
    ref->is_wrap = true;
    ref->is_owned_by_runtime = !result;
    ref->callback = callback;
    ref->hint = hint;
    ref->data = native_object;
    napi_bound_add(env, &ref->bound, napi_wrap_cleanup, native_object, ref);
    napi_hidden_set(ctx, object, napi_private_key(ctx, LK_PRIVATE_napiWrappedContents),
        JS_NewFloat64(ctx, (double)(uintptr_t)ref));
    napi_watch_start(ctx, &ref->watch, object, napi_ref_collected);
    if (result)
        *result = (napi_ref)ref;
    NAPI_OK(env);
}

napi_status napi_unwrap(napi_env env, napi_value js_object, void **result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, js_object);
    NAPI_CHECK_ARG(env, result);
    JSValueConst object = napi_get(js_object);
    NAPI_REQUIRE(env, JS_IsObject(object), napi_invalid_arg);
    NapiRef *ref = napi_wrap_of(env->ctx, object);
    NAPI_REQUIRE(env, ref, napi_invalid_arg);
    *result = ref->data;
    NAPI_OK(env);
}

napi_status napi_remove_wrap(napi_env env, napi_value js_object, void **result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, js_object);
    JSContext *ctx = env->ctx;
    JSValueConst object = napi_get(js_object);
    NAPI_REQUIRE(env, JS_IsObject(object), napi_invalid_arg);
    NapiRef *ref = napi_wrap_of(ctx, object);
    NAPI_REQUIRE(env, ref, napi_invalid_arg);
    napi_hidden_set(ctx, object, napi_private_key(ctx, LK_PRIVATE_napiWrappedContents), JS_UNDEFINED);
    if (result)
        *result = ref->data;
    ref->callback = NULL;
    ref->is_wrap = false;
    NAPI_OK(env);
}

napi_status napi_create_reference(napi_env env, napi_value value, uint32_t count, napi_ref *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_CHECK_ARG(env, value);
    JSValueConst v = napi_get(value);
    bool can_be_weak = JS_IsObject(v) || JS_IsSymbol(v);
    NAPI_REQUIRE(env, can_be_weak || env->module.nm_version >= 10, napi_invalid_arg);
    NapiRef *ref = napi_ref_new(env, v, count);
    if (count > 0)
        napi_ref_hold(ref);
    if (can_be_weak && is_valid_weakref_target(v)) {
        napi_watch_start(env->ctx, &ref->watch, v, napi_ref_collected);
    } else if (can_be_weak) {
        ref->is_eternal = true;
        napi_ref_hold(ref);
    }
    *result = (napi_ref)ref;
    NAPI_OK(env);
}

napi_status napi_delete_reference(napi_env env, napi_ref reference)
{
    NAPI_CHECK_ENV(env);
    NAPI_CHECK_ARG(env, reference);
    napi_ref_delete((NapiRef *)reference);
    return napi_clear_error(env);
}

napi_status napi_reference_ref(napi_env env, napi_ref reference, uint32_t *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, reference);
    NapiRef *ref = (NapiRef *)reference;
    if (ref->count > 0 || ref->is_eternal || napi_ref_is_present(ref)) {
        ref->count++;
        if (ref->count == 1)
            napi_ref_hold(ref);
    }
    if (result)
        *result = ref->count;
    NAPI_OK(env);
}

napi_status napi_reference_unref(napi_env env, napi_ref reference, uint32_t *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, reference);
    NapiRef *ref = (NapiRef *)reference;
    NAPI_REQUIRE(env, ref->count > 0, napi_generic_failure);
    ref->count--;
    uint32_t count = ref->count;
    if (count == 0 && !ref->is_eternal && ref->holds) {
        ref->holds = false;
        lk_release(env->runtime, ref->value);
    }
    if (result)
        *result = count;
    NAPI_OK(env);
}

napi_status napi_get_reference_value(napi_env env, napi_ref reference, napi_value *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, reference);
    NAPI_CHECK_ARG(env, result);
    NapiRef *ref = (NapiRef *)reference;
    bool is_readable = (ref->count > 0 || ref->is_eternal) ? ref->holds : napi_watch_is_alive(env->runtime->rt, &ref->watch);
    *result = is_readable ? napi_lend(env, lk_decode(ref->value)) : NULL;
    NAPI_OK(env);
}

napi_status napi_add_finalizer(napi_env env, napi_value js_object, void *native_object, napi_finalize callback, void *hint,
    napi_ref *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, js_object);
    NAPI_CHECK_ARG(env, callback);
    JSValueConst object = napi_get(js_object);
    NAPI_REQUIRE(env, JS_IsObject(object), napi_invalid_arg);
    NapiRef *ref = napi_ref_new(env, object, 0);
    ref->is_owned_by_runtime = !result;
    ref->callback = callback;
    ref->hint = hint;
    ref->data = native_object;
    napi_watch_start(env->ctx, &ref->watch, object, napi_ref_collected);
    if (result)
        *result = (napi_ref)ref;
    NAPI_OK(env);
}

napi_status node_api_post_finalizer(napi_env env, napi_finalize callback, void *data, void *hint)
{
    NAPI_CHECK_ENV(env);
    napi_env_queue(env, callback, data, hint);
    NAPI_OK(env);
}

static JSAtom napi_type_tag_key(JSContext *ctx)
{
    NapiState *state = napi_state_of(ctx->rt);
    if (state->type_tag_key == JS_ATOM_NULL) {
        JSValue symbol = JS_NewPrivateSymbol(ctx, "napiTypeTag");
        if (JS_IsException(symbol))
            abort();
        state->type_tag_key = js_symbol_to_atom(ctx, symbol);
        JS_DupAtom(ctx, state->type_tag_key);
        JS_FreeValue(ctx, symbol);
    }
    return state->type_tag_key;
}

napi_status napi_type_tag_object(napi_env env, napi_value value, const napi_type_tag *tag)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, tag);
    JSContext *ctx = env->ctx;
    JSValue object = lk_decode(lk_own(ctx, JS_ToObject(ctx, napi_get(value))));
    NAPI_RETURN_IF_EXCEPTION(env);
    JSAtom key = napi_type_tag_key(ctx);
    NAPI_REQUIRE(env, !JS_IsString(napi_hidden_get(object, key)), napi_invalid_arg);
    JSValue stored = lk_new_latin1(ctx, (const uint8_t *)tag, sizeof(*tag));
    NAPI_RETURN_IF_EXCEPTION(env);
    napi_hidden_set(ctx, object, key, stored);
    NAPI_OK(env);
}

napi_status napi_check_object_type_tag(napi_env env, napi_value value, const napi_type_tag *tag, bool *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, tag);
    JSContext *ctx = env->ctx;
    JSValue object = lk_decode(lk_own(ctx, JS_ToObject(ctx, napi_get(value))));
    NAPI_RETURN_IF_EXCEPTION(env);
    LkStringView stored;
    bool matches = lk_view(ctx, napi_hidden_get(object, napi_type_tag_key(ctx)), &stored) && !stored.is_16_bit
        && stored.length == sizeof(*tag) && !memcmp(stored.characters, tag, sizeof(*tag));
    if (result)
        *result = matches;
    NAPI_OK(env);
}

static void napi_bytes_free(NapiBytes *bytes)
{
    napi_bound_remove(&bytes->bound);
    napi_env_deref(bytes->env);
    free(bytes);
}

/// The contents of an external buffer are gone.
static void napi_bytes_finalize(NapiBytes *bytes)
{
    if (!bytes->is_armed || bytes->is_finalized)
        return;
    bytes->is_finalized = true;
    napi_bound_remove(&bytes->bound);
    if (bytes->callback && !bytes->env->is_dead)
        napi_env_queue(bytes->env, bytes->callback, bytes->data, bytes->hint);
}

static void napi_bytes_at_cleanup(napi_env env, void *data, void *hint)
{
    NapiBytes *bytes = hint;
    bytes->is_finalized = true;
    bytes->callback(env, data, bytes->hint);
}

static void *napi_bytes_realloc(JSRuntime *rt, void *opaque, void *pointer, size_t size)
{
    NapiBytes *bytes = opaque;
    if (size == 0) {
        if (bytes->is_moved)
            js_free_rt(rt, pointer);
        else
            napi_bytes_finalize(bytes);
        napi_bytes_free(bytes);
        return NULL;
    }
    if (bytes->is_moved)
        return js_realloc_rt(rt, pointer, size);
    void *copy = js_malloc_rt(rt, size);
    if (!copy)
        return NULL;
    memcpy(copy, pointer, size < bytes->length ? size : bytes->length);
    napi_bytes_finalize(bytes);
    bytes->is_moved = true;
    return copy;
}

/// An `ArrayBuffer` over memory of the addon. The finalizer is not armed: an addon keeps its memory if the call fails.
static JSValue napi_external_array_buffer(napi_env env, void *data, size_t length, napi_finalize callback, void *hint,
    NapiBytes **armed)
{
    JSContext *ctx = env->ctx;
    NapiBytes *bytes = calloc(1, sizeof(*bytes));
    if (!bytes)
        return JS_ThrowOutOfMemory(ctx);
    *bytes = (NapiBytes){ .env = env, .callback = callback, .data = data, .hint = hint, .length = length };
    env->ref_count++;
    JSValue buffer = JS_NewArrayBuffer(ctx, data, length, 0, napi_bytes_realloc, bytes, false);
    if (JS_IsException(buffer)) {
        napi_bytes_free(bytes);
        return buffer;
    }
    *armed = bytes;
    return buffer;
}

static void napi_bytes_arm(NapiBytes *bytes)
{
    bytes->is_armed = true;
    if (bytes->callback)
        napi_bound_add(bytes->env, &bytes->bound, napi_bytes_at_cleanup, bytes->data, bytes);
}

/// The engine holds at most 2^31 - 1 bytes in one buffer.
static bool napi_is_too_large(napi_env env, size_t length)
{
    if (length <= INT32_MAX)
        return false;
    JSContext *ctx = env->ctx;
    JSValue error = napi_new_coded_error(ctx, JS_PLAIN_ERROR, JS_NewString(ctx, "ERR_BUFFER_TOO_LARGE"),
        JS_NewString(ctx, "Cannot create a Buffer larger than 0x7fffffff bytes"));
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return true;
}

/// A `Buffer` over `length` bytes of an `ArrayBuffer`. Takes nothing.
static JSValue napi_node_buffer(JSContext *ctx, JSValueConst buffer, size_t offset, size_t length)
{
    JSValue arguments[] = { unsafe_unconst(buffer), JS_NewInt64(ctx, offset), JS_NewInt64(ctx, length) };
    JSValue view = JS_NewTypedArray(ctx, 3, vc(arguments), JS_TYPED_ARRAY_UINT8);
    if (!JS_IsException(view) && JS_SetPrototype(ctx, view, lk_decode(JSBuffer__prototype(ctx))) < 0) {
        JS_FreeValue(ctx, view);
        return JS_EXCEPTION;
    }
    return view;
}

/// A new `ArrayBuffer` of zeros, and where its bytes are.
static JSValue napi_array_buffer(JSContext *ctx, size_t length, JSClassID class_id, uint8_t **data)
{
    JSValue buffer = js_array_buffer_constructor2(ctx, JS_UNDEFINED, length, NULL, class_id);
    if (!JS_IsException(buffer)) {
        JSArrayBuffer *storage = JS_GetOpaque(buffer, class_id);
        *data = storage->data;
    }
    return buffer;
}

static napi_status napi_create_plain_buffer(napi_env env, size_t length, JSClassID class_id, void **data, napi_value *result)
{
    JSContext *ctx = env->ctx;
    NAPI_REQUIRE(env, length <= INT32_MAX, napi_generic_failure);
    uint8_t *bytes;
    JSValue buffer = napi_array_buffer(ctx, length, class_id, &bytes);
    if (JS_IsException(buffer)) {
        napi_discard_exception(ctx);
        return napi_set_last_error(env, napi_generic_failure);
    }
    if (data)
        *data = bytes;
    *result = napi_hand(env, buffer);
    NAPI_OK(env);
}

napi_status napi_create_arraybuffer(napi_env env, size_t length, void **data, napi_value *result)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    return napi_create_plain_buffer(env, length, JS_CLASS_ARRAY_BUFFER, data, result);
}

napi_status node_api_create_sharedarraybuffer(napi_env env, size_t length, void **data, napi_value *result)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    return napi_create_plain_buffer(env, length, JS_CLASS_SHARED_ARRAY_BUFFER, data, result);
}

static napi_status napi_create_node_buffer(napi_env env, size_t length, const void *source, void **data, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    if (length > INT32_MAX) {
        JS_ThrowRangeError(ctx, "Out of memory");
        return napi_set_last_error(env, napi_generic_failure);
    }
    uint8_t *bytes;
    JSValue buffer = napi_array_buffer(ctx, length, JS_CLASS_ARRAY_BUFFER, &bytes);
    NAPI_REQUIRE(env, !JS_IsException(buffer), napi_generic_failure);
    if (source && length)
        memcpy(bytes, source, length);
    JSValue view = napi_node_buffer(ctx, buffer, 0, length);
    JS_FreeValue(ctx, buffer);
    NAPI_REQUIRE(env, !JS_IsException(view), napi_generic_failure);
    if (data)
        *data = length ? bytes : NULL;
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

napi_status napi_create_buffer(napi_env env, size_t length, void **data, napi_value *result)
{
    return napi_create_node_buffer(env, length, NULL, data, result);
}

napi_status napi_create_buffer_copy(napi_env env, size_t length, const void *source, void **data, napi_value *result)
{
    NAPI_CHECK_ENV(env);
    NAPI_REQUIRE(env, length == 0 || source, napi_invalid_arg);
    return napi_create_node_buffer(env, length, source, data, result);
}

/// Runs a finalizer when `object` is gone, for memory that nothing of the engine refers to.
static void napi_finalize_with(napi_env env, JSValueConst object, napi_finalize callback, void *data, void *hint)
{
    if (!callback)
        return;
    NapiRef *ref = napi_ref_new(env, object, 0);
    ref->is_owned_by_runtime = true;
    ref->callback = callback;
    ref->data = data;
    ref->hint = hint;
    napi_watch_start(env->ctx, &ref->watch, object, napi_ref_collected);
}

/// Node gives a detached buffer for no memory, and runs the finalizer when the view is gone.
static napi_status napi_create_empty_external_buffer(napi_env env, void *data, napi_finalize callback, void *hint,
    napi_value *result)
{
    JSContext *ctx = env->ctx;
    JSValue buffer = JS_NewArrayBuffer(ctx, NULL, 0, 0, NULL, NULL, false);
    NAPI_REQUIRE(env, !JS_IsException(buffer), napi_generic_failure);
    JSValue view = napi_node_buffer(ctx, buffer, 0, 0);
    if (!JS_IsException(view)) {
        JSC__JSObject__markAsUntransferable(lk_peek(buffer), ctx);
        JS_DetachArrayBuffer(ctx, buffer);
    }
    JS_FreeValue(ctx, buffer);
    NAPI_REQUIRE(env, !JS_IsException(view), napi_generic_failure);
    napi_finalize_with(env, view, callback, data, hint);
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

napi_status napi_create_external_buffer(napi_env env, size_t length, void *data, napi_finalize callback, void *hint,
    napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, !napi_is_too_large(env, length), napi_generic_failure);
    if (!data || !length)
        return napi_create_empty_external_buffer(env, data, callback, hint, result);
    JSContext *ctx = env->ctx;
    NapiBytes *bytes;
    JSValue buffer = napi_external_array_buffer(env, data, length, callback, hint, &bytes);
    NAPI_REQUIRE(env, !JS_IsException(buffer), napi_generic_failure);
    JSValue view = napi_node_buffer(ctx, buffer, 0, length);
    if (!JS_IsException(view)) {
        JSC__JSObject__markAsUntransferable(lk_peek(buffer), ctx);
        napi_bytes_arm(bytes);
    }
    JS_FreeValue(ctx, buffer);
    NAPI_REQUIRE(env, !JS_IsException(view), napi_generic_failure);
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

napi_status napi_create_external_arraybuffer(napi_env env, void *data, size_t length, napi_finalize callback, void *hint,
    napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, !napi_is_too_large(env, length), napi_generic_failure);
    JSContext *ctx = env->ctx;
    JSValue buffer;
    if (data) {
        NapiBytes *bytes;
        buffer = napi_external_array_buffer(env, data, length, callback, hint, &bytes);
        NAPI_REQUIRE(env, !JS_IsException(buffer), napi_generic_failure);
        JSC__JSObject__markAsUntransferable(lk_peek(buffer), ctx);
        napi_bytes_arm(bytes);
    } else {
        buffer = JS_NewArrayBuffer(ctx, NULL, 0, 0, NULL, NULL, false);
        NAPI_REQUIRE(env, !JS_IsException(buffer), napi_generic_failure);
        JSC__JSObject__markAsUntransferable(lk_peek(buffer), ctx);
        JS_DetachArrayBuffer(ctx, buffer);
        napi_finalize_with(env, buffer, callback, data, hint);
    }
    *result = napi_hand(env, buffer);
    NAPI_OK(env);
}

/// The buffer is over the memory of the addon, and the finalizer runs on the thread that lets go of it last. A null
/// pointer gets an empty buffer of the engine.
napi_status node_api_create_external_sharedarraybuffer(napi_env env, void *data, size_t length, node_api_noenv_finalize callback,
    void *hint, napi_value *result)
{
    NAPI_PREAMBLE(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, !napi_is_too_large(env, length), napi_generic_failure);
    JSContext *ctx = env->ctx;
    JSValue buffer;
    if (data) {
        NAPI_REQUIRE(env, lk_shared_adopt(data, callback, hint), napi_generic_failure);
        buffer = JS_NewArrayBuffer(ctx, data, length, 0, NULL, NULL, true);
        if (JS_IsException(buffer))
            lk_shared_disown(data, callback, hint);
        else
            lk_shared_release(data);
    } else {
        uint8_t *bytes;
        buffer = napi_array_buffer(ctx, length, JS_CLASS_SHARED_ARRAY_BUFFER, &bytes);
    }
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, buffer);
    if (!data && callback)
        callback(data, hint);
    NAPI_OK(env);
}

static JSArrayBuffer *napi_array_buffer_of(JSValueConst value)
{
    JSClassID id = JS_GetClassID(value);
    if (id != JS_CLASS_ARRAY_BUFFER && id != JS_CLASS_SHARED_ARRAY_BUFFER)
        return NULL;
    return JS_GetOpaque(value, id);
}

napi_status node_api_create_buffer_from_arraybuffer(napi_env env, napi_value arraybuffer, size_t offset, size_t length,
    napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, arraybuffer);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    JSArrayBuffer *storage = napi_array_buffer_of(napi_get(arraybuffer));
    NAPI_REQUIRE(env, storage, napi_arraybuffer_expected);
    size_t available = storage->byte_length;
    if (offset > available || length > available - offset) {
        JSValue error = napi_new_coded_error(ctx, JS_RANGE_ERROR, JS_NewString(ctx, "ERR_OUT_OF_RANGE"),
            JS_NewString(ctx, "The byte offset + length is out of range"));
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
        return napi_set_last_error(env, napi_pending_exception);
    }
    JSValue view = napi_node_buffer(ctx, napi_get(arraybuffer), offset, length);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

static bool napi_is_view(JSValueConst value)
{
    JSClassID id = JS_GetClassID(value);
    return (id >= JS_CLASS_UINT8C_ARRAY && id <= JS_CLASS_DATAVIEW);
}

napi_status napi_is_buffer(napi_env env, napi_value value, bool *result)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    *result = napi_is_view(napi_get(value));
    NAPI_OK(env);
}

napi_status napi_is_typedarray(napi_env env, napi_value value, bool *result)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    *result = napi_is_view(napi_get(value)) && JS_GetClassID(napi_get(value)) != JS_CLASS_DATAVIEW;
    NAPI_OK(env);
}

napi_status napi_create_typedarray(napi_env env, napi_typedarray_type type, size_t length, napi_value arraybuffer,
    size_t offset, napi_value *result)
{
    static const JSTypedArrayEnum types[] = {
        [napi_int8_array] = JS_TYPED_ARRAY_INT8,
        [napi_uint8_array] = JS_TYPED_ARRAY_UINT8,
        [napi_uint8_clamped_array] = JS_TYPED_ARRAY_UINT8C,
        [napi_int16_array] = JS_TYPED_ARRAY_INT16,
        [napi_uint16_array] = JS_TYPED_ARRAY_UINT16,
        [napi_int32_array] = JS_TYPED_ARRAY_INT32,
        [napi_uint32_array] = JS_TYPED_ARRAY_UINT32,
        [napi_float32_array] = JS_TYPED_ARRAY_FLOAT32,
        [napi_float64_array] = JS_TYPED_ARRAY_FLOAT64,
        [napi_bigint64_array] = JS_TYPED_ARRAY_BIG_INT64,
        [napi_biguint64_array] = JS_TYPED_ARRAY_BIG_UINT64,
        [11] = JS_TYPED_ARRAY_FLOAT16,
    };
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, arraybuffer);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    NAPI_REQUIRE(env, napi_array_buffer_of(napi_get(arraybuffer)), napi_arraybuffer_expected);
    NAPI_REQUIRE(env, (size_t)type < sizeof(types) / sizeof(types[0]), napi_invalid_arg);
    JSValue arguments[] = { napi_get(arraybuffer), JS_NewInt64(ctx, offset), JS_NewInt64(ctx, length) };
    JSValue view = JS_NewTypedArray(ctx, 3, vc(arguments), types[type]);
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

napi_status napi_create_dataview(napi_env env, size_t length, napi_value arraybuffer, size_t offset, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, arraybuffer);
    NAPI_CHECK_ARG(env, result);
    JSContext *ctx = env->ctx;
    JSArrayBuffer *storage = napi_array_buffer_of(napi_get(arraybuffer));
    NAPI_REQUIRE(env, storage, napi_arraybuffer_expected);
    size_t available = storage->byte_length;
    if (offset > available || length > available - offset) {
        napi_throw_range_error(env, "ERR_NAPI_INVALID_DATAVIEW_ARGS",
            "byte_offset + byte_length should be less than or equal to the size in bytes of the array passed in");
        return napi_set_last_error(env, napi_pending_exception);
    }
    JSValue arguments[] = { napi_get(arraybuffer), JS_NewInt64(ctx, offset), JS_NewInt64(ctx, length) };
    JSValue view = js_dataview_constructor(ctx, JS_UNDEFINED, 3, vc(arguments));
    NAPI_RETURN_IF_EXCEPTION(env);
    *result = napi_hand(env, view);
    NAPI_OK(env);
}

napi_status node_api_is_sharedarraybuffer(napi_env env, napi_value value, bool *result)
{
    NAPI_CHECK_ENV(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    *result = JS_GetClassID(napi_get(value)) == JS_CLASS_SHARED_ARRAY_BUFFER;
    NAPI_OK(env);
}

napi_status napi_is_detached_arraybuffer(napi_env env, napi_value value, bool *result)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    NAPI_CHECK_ARG(env, result);
    JSArrayBuffer *storage = JS_GetOpaque(napi_get(value), JS_CLASS_ARRAY_BUFFER);
    *result = storage && storage->detached;
    NAPI_OK(env);
}

napi_status napi_detach_arraybuffer(napi_env env, napi_value value)
{
    NAPI_UNGATED(env);
    napi_env_check_gc(env);
    NAPI_CHECK_ARG(env, value);
    JSArrayBuffer *storage = JS_GetOpaque(napi_get(value), JS_CLASS_ARRAY_BUFFER);
    NAPI_REQUIRE(env, storage, napi_arraybuffer_expected);
    NAPI_REQUIRE(env, storage->detached || !storage->immutable, napi_detachable_arraybuffer_expected);
    if (!storage->detached)
        JS_DetachArrayBuffer(env->ctx, napi_get(value));
    NAPI_OK(env);
}

napi_status napi_adjust_external_memory(napi_env env, int64_t change, int64_t *adjusted)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, adjusted);
    env->external_memory = (int64_t)((uint64_t)env->external_memory + (uint64_t)change);
    if (change > 0)
        JSC__VM__reportExtraMemory(env->runtime->rt, change);
    *adjusted = env->external_memory;
    NAPI_OK(env);
}

napi_status napi_run_script(napi_env env, napi_value script, napi_value *result)
{
    NAPI_PREAMBLE(env);
    NAPI_CHECK_ARG(env, script);
    NAPI_CHECK_ARG(env, result);
    NAPI_REQUIRE(env, JS_IsString(napi_get(script)), napi_string_expected);
    JSContext *ctx = env->ctx;
    if (Bun__codeGenerationFromStrings() == NAPI_STRINGS_NEVER_RUN) {
        JSValue error = napi_new_error(ctx, JS_EVAL_ERROR, JS_NewString(ctx, "Code generation from strings disallowed for this context"));
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
        return napi_set_last_error(env, napi_generic_failure);
    }
    size_t length;
    const char *source = JS_ToCStringLen(ctx, &length, napi_get(script));
    NAPI_REQUIRE(env, source, napi_generic_failure);
    JSValue value = JS_Eval(ctx, source, length, "", JS_EVAL_TYPE_GLOBAL);
    JS_FreeCString(ctx, source);
    NAPI_REQUIRE(env, !JS_IsException(value), napi_generic_failure);
    *result = napi_hand(env, value);
    NAPI_OK(env);
}

napi_status napi_set_instance_data(napi_env env, void *data, napi_finalize callback, void *hint)
{
    NAPI_UNGATED(env);
    env->instance_data = data;
    env->instance_finalizer = callback;
    env->instance_hint = hint;
    NAPI_OK(env);
}

napi_status napi_get_instance_data(napi_env env, void **data)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, data);
    *data = env->instance_data;
    NAPI_OK(env);
}

static NapiHook *napi_env_find_hook(napi_env env, void (*sync)(void *), napi_async_cleanup_hook async, void *data)
{
    struct list_head *el;
    list_for_each(el, &env->hooks) {
        NapiHook *hook = list_entry(el, NapiHook, link);
        if (hook->sync == sync && hook->async == async && hook->data == data)
            return hook;
    }
    return NULL;
}

/// As Node, which checks this in every build: the same hook is never added twice.
static NapiHook *napi_env_add_hook(napi_env env, void (*sync)(void *), napi_async_cleanup_hook async, void *data)
{
    if (napi_env_find_hook(env, sync, async, data)) {
        fprintf(stderr, "Attempted to add a duplicate %sNAPI environment cleanup hook\n", async ? "async " : "");
        Bun__napi_suppress_crash_on_abort_if_desired();
        abort();
    }
    NapiHook *hook = calloc(1, sizeof(*hook));
    if (!hook)
        abort();
    hook->sync = sync;
    hook->async = async;
    hook->data = data;
    hook->counter = ++env->hook_counter;
    list_add_tail(&hook->link, &env->hooks);
    return hook;
}

napi_status napi_add_env_cleanup_hook(napi_env env, napi_cleanup_hook function, void *data)
{
    NAPI_UNGATED(env);
    if (function)
        napi_env_add_hook(env, function, NULL, data);
    NAPI_OK(env);
}

napi_status napi_remove_env_cleanup_hook(napi_env env, napi_cleanup_hook function, void *data)
{
    NAPI_UNGATED(env);
    NapiHook *hook = function ? napi_env_find_hook(env, function, NULL, data) : NULL;
    if (hook) {
        list_del(&hook->link);
        free(hook);
    }
    NAPI_OK(env);
}

napi_status napi_add_async_cleanup_hook(napi_env env, napi_async_cleanup_hook function, void *data,
    napi_async_cleanup_hook_handle *handle_out)
{
    NAPI_UNGATED(env);
    if (function) {
        NapiHook *hook = napi_env_add_hook(env, NULL, function, data);
        hook->handle = malloc(sizeof(*hook->handle));
        if (!hook->handle)
            abort();
        hook->handle->env = env;
        env->ref_count++;
        if (handle_out)
            *handle_out = hook->handle;
    }
    NAPI_OK(env);
}

/// The addon owns the handle. It may remove it after the hook has run, which is how it says that it is done.
napi_status napi_remove_async_cleanup_hook(napi_async_cleanup_hook_handle handle)
{
    if (!handle)
        return napi_invalid_arg;
    napi_env env = handle->env;
    struct list_head *el;
    list_for_each(el, &env->hooks) {
        NapiHook *hook = list_entry(el, NapiHook, link);
        if (hook->handle == handle) {
            list_del(&hook->link);
            free(hook);
            break;
        }
    }
    free(handle);
    napi_set_last_error(env, napi_ok);
    napi_env_deref(env);
    return napi_ok;
}

napi_status node_api_get_module_file_name(napi_env env, const char **result)
{
    NAPI_UNGATED(env);
    NAPI_CHECK_ARG(env, result);
    *result = env->file_name;
    NAPI_OK(env);
}

static void napi_pending_add(NapiState *state, const napi_module *module)
{
    if (state->pending_count == state->pending_capacity) {
        size_t capacity = state->pending_capacity ? state->pending_capacity * 2 : 4;
        napi_module *modules = realloc(state->pending_modules, capacity * sizeof(*modules));
        if (!modules)
            abort();
        state->pending_modules = modules;
        state->pending_capacity = capacity;
    }
    state->pending_modules[state->pending_count++] = module ? *module : (napi_module){ 0 };
}

/// Runs in a static constructor of a library, inside `dlopen`, where nothing can be thrown: the module waits for
/// `process.dlopen` to run it.
void napi_module_register(napi_module *module)
{
    if (!lk_thread_runtime)
        return;
    NapiState *state = napi_state_of(lk_thread_runtime->rt);
    state->register_calls++;
    napi_pending_add(state, module);
    if (module && module->nm_register_func)
        atomic_fetch_add(&Bun__napi_module_register_count, 1);
}

static void napi_libraries_add(void *handle, const napi_module *module)
{
    NapiLibrary *library = malloc(sizeof(*library));
    if (!library)
        abort();
    library->handle = handle;
    library->module = *module;
    library->next = NULL;
    pthread_mutex_lock(&napi_libraries_lock);
    NapiLibrary **end = &napi_libraries;
    while (*end)
        end = &(*end)->next;
    *end = library;
    pthread_mutex_unlock(&napi_libraries_lock);
}

/// Queues again what the library registered when it was loaded first: its static constructors do not run twice.
static bool napi_libraries_replay(NapiState *state, void *handle)
{
    bool found = false;
    pthread_mutex_lock(&napi_libraries_lock);
    for (NapiLibrary *library = napi_libraries; library; library = library->next) {
        if (library->handle == handle) {
            napi_pending_add(state, &library->module);
            if (library->module.nm_register_func)
                atomic_fetch_add(&Bun__napi_module_register_count, 1);
            found = true;
        }
    }
    pthread_mutex_unlock(&napi_libraries_lock);
    return found;
}

/// An error with a code, thrown.
static LkValue napi_fail(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = lk_error_with_code(ctx, code, message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

static LkValue napi_fail_type(JSContext *ctx, const char *message)
{
    JS_ThrowTypeError(ctx, "%s", message);
    return LK_EMPTY;
}

/// Stores `module.exports` as sloppy code does: a module that only has a getter keeps what it has.
static bool napi_set_exports(JSContext *ctx, JSValueConst module, JSValueConst exports)
{
    JSAtom atom = JS_NewAtom(ctx, "exports");
    if (atom == JS_ATOM_NULL)
        return false;
    napi_put(ctx, module, atom, exports);
    JS_FreeAtom(ctx, atom);
    return !JS_HasException(ctx);
}

/// Keeps the handle of the library where `onBeforeParse` of the bundler finds it.
static bool napi_keep_library(JSContext *ctx, napi_env env, JSValueConst target, void *handle)
{
    JSValue external = napi_external_new(ctx, env, handle, NULL, NULL);
    if (JS_IsException(external))
        return false;
    napi_hidden_set(ctx, target, napi_private_key(ctx, LK_PRIVATE_napiDlopenHandle), external);
    return true;
}

/// Runs a module that registered itself with `napi_module_register`.
static bool napi_run_module(JSContext *ctx, const napi_module *module, void *handle, JSValueConst object)
{
    if (!module->nm_register_func) {
        JSValue error = napi_new_error(ctx, JS_PLAIN_ERROR, JS_NewString(ctx, "Module has no declared entry point."));
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
        return false;
    }
    napi_env env = napi_env_new(ctx, module, module->nm_filename);
    JSValue current = lk_decode(lk_own(ctx, JS_GetPropertyStr(ctx, unsafe_unconst(object), "exports")));
    if (JS_IsException(current))
        return false;
    JSValue exports = lk_decode(lk_own(ctx, JS_ToObject(ctx, current)));
    if (JS_IsException(exports))
        return false;
    void *scope = napi_scope_open(env->runtime, false);
    napi_value returned = module->nm_register_func(env, napi_lend(env, object));
    JSValue result = returned ? lk_dup((LkValue)(uintptr_t)returned) : JS_UNINITIALIZED;
    napi_scope_close(env->runtime, scope);
    result = returned ? lk_decode(lk_own(ctx, result)) : result;
    if (JS_HasException(ctx))
        return false;
    const char *name = module->nm_modname ? module->nm_modname : "";
    if (!returned || !JS_IsObject(result)) {
        size_t size = strlen(name) + 64;
        char *message = js_malloc(ctx, size);
        if (!message)
            return false;
        if (returned)
            snprintf(message, size, "Expected Node-API module \"%s\" to return an exports object", name);
        else
            snprintf(message, size, "Node-API module \"%s\" returned an error", name);
        JSValue error = napi_new_error(ctx, JS_PLAIN_ERROR, lk_new_utf8(ctx, message, strlen(message)));
        js_free(ctx, message);
        if (!JS_IsException(error))
            JS_Throw(ctx, error);
        return false;
    }
    if (!napi_keep_library(ctx, env, result, handle))
        return false;
    if (JS_VALUE_GET_OBJ(exports) != JS_VALUE_GET_OBJ(result))
        return napi_set_exports(ctx, object, result);
    return true;
}

static bool napi_run_pending(JSContext *ctx, NapiState *state, void *handle, JSValueConst object, bool remember)
{
    while (state->pending_count) {
        size_t count = state->pending_count;
        napi_module *modules = state->pending_modules;
        state->pending_modules = NULL;
        state->pending_count = state->pending_capacity = 0;
        if (remember) {
            for (size_t i = 0; i < count; i++)
                napi_libraries_add(handle, &modules[i]);
            remember = false;
        }
        bool ran = true;
        for (size_t i = 0; i < count && ran; i++)
            ran = modules[i].nm_flags & NAPI_MODULE_OF_V8 ? lk_v8_run_module(ctx, modules[i].nm_priv, object)
                                                          : napi_run_module(ctx, &modules[i], handle, object);
        free(modules);
        if (!ran)
            return false;
    }
    return true;
}

/// The `file:` URL of a path, as `node_api_get_module_file_name` gives it.
static char *napi_file_url(const char *path)
{
    static const char plain[] = "_-.!~*'()/:";
    static const char digits[] = "0123456789abcdef";
    char *url = malloc(strlen(path) * 3 + sizeof("file://"));
    if (!url)
        abort();
    memcpy(url, "file://", 7);
    size_t length = 7;
    for (const char *at = path; *at; at++) {
        unsigned char c = *at;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(plain, c)) {
            url[length++] = c;
        } else {
            url[length++] = '%';
            url[length++] = digits[c >> 4];
            url[length++] = digits[c & 15];
        }
    }
    url[length] = '\0';
    return url;
}

/// Loads a library that has no static constructor of its own: its `napi_register_module_v1`.
static LkValue napi_load_exported_module(JSContext *ctx, void *library, const char *path, JSValueConst object, JSValueConst exports)
{
    napi_addon_register_func register_module = (napi_addon_register_func)dlsym(library, "napi_register_module_v1");
    int32_t (*get_version)(void) = (int32_t (*)(void))dlsym(library, "node_api_module_get_api_version_v1");
    if (!register_module) {
        dlclose(library);
        return napi_fail_type(ctx, "symbol 'napi_register_module_v1' not found in native module. Is this a Node API (napi) module?");
    }
    char *url = napi_file_url(path);
    napi_module module = {
        .nm_version = get_version ? get_version() : NAPI_VERSION_OF_PLAIN_MODULE,
        .nm_modname = "[no modname]",
    };
    napi_env env = napi_env_new(ctx, &module, url);
    env->module.nm_filename = env->file_name;
    free(url);
    void *scope = napi_scope_open(env->runtime, false);
    napi_value returned = register_module(env, napi_lend(env, exports));
    JSValue value = returned ? lk_dup((LkValue)(uintptr_t)returned) : JS_DupValue(ctx, exports);
    napi_scope_close(env->runtime, scope);
    LkValue result = lk_own(ctx, value);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (JS_IsObject(lk_decode(result))) {
        const char **plugin = dlsym(library, "BUN_PLUGIN_NAME");
        if (plugin && !napi_keep_library(ctx, env, lk_decode(result), library))
            return LK_EMPTY;
    }
    bool is_kept = lk_is_heap(result) && JS_IsSameValue(ctx, lk_decode(result), exports);
    if (!is_kept && !napi_set_exports(ctx, object, lk_decode(result)))
        return LK_EMPTY;
    return result;
}

/// Opens the library at `path`. `embedded` is the name in the executable when the path is that of a file that was
/// written from it, empty otherwise.
static void *napi_open_library(JSContext *ctx, const char *path, const BunString *embedded, bool from_embedded)
{
    void *library = dlopen(path, RTLD_LAZY);
    if (!library && from_embedded) {
        BunString written = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)path | LK_SLICE_UTF8), strlen(path) } };
        if (Bun__loadLibrariesBesideAddon(embedded, &written))
            library = dlopen(path, RTLD_LAZY);
    }
    return library;
}

/// A crash report names the addon until this returns, because its functions run after `dlopen`.
static LkValue napi_load(JSContext *ctx, const char *path, const BunString *embedded, bool from_embedded, JSValueConst object,
    JSValueConst exports)
{
    NapiState *state = napi_state_of(ctx->rt);
    napi_module *outer_modules = state->pending_modules;
    size_t outer_count = state->pending_count;
    size_t outer_capacity = state->pending_capacity;
    uint32_t outer_calls = state->register_calls;
    state->pending_modules = NULL;
    state->pending_count = state->pending_capacity = 0;
    state->register_calls = 0;
    atomic_fetch_add(&Bun__process_dlopen_count, 1);
    LkValue result = LK_EMPTY;
    void *action = CrashHandler__beginDlOpenAction(path);
    void *library = napi_open_library(ctx, path, embedded, from_embedded);
    if (!library) {
        const char *reason = dlerror();
        char *message = strdup(reason ? reason : "dlopen failed");
        if (embedded->tag != LK_BUN_STRING_DEAD) {
            BunString more = Bun__describeUnusableTmpdir(embedded, from_embedded);
            if (more.tag == LK_BUN_STRING_IMPL) {
                JSValue text = lk_from_bun(ctx, &more);
                const char *tail = JS_IsException(text) ? NULL : JS_ToCString(ctx, text);
                if (tail) {
                    char *whole = malloc(strlen(message) + strlen(tail) + 1);
                    if (!whole)
                        abort();
                    strcpy(whole, message);
                    strcat(whole, tail);
                    free(message);
                    message = whole;
                    JS_FreeCString(ctx, tail);
                }
                JS_FreeValue(ctx, text);
                lk_impl_deref(more.impl.wtf);
            }
        }
        napi_fail(ctx, "ERR_DLOPEN_FAILED", message);
        free(message);
    } else if (state->register_calls) {
        if (napi_run_pending(ctx, state, library, object, true))
            result = LK_UNDEFINED;
    } else if (napi_libraries_replay(state, library)) {
        if (napi_run_pending(ctx, state, library, object, false))
            result = LK_UNDEFINED;
    } else {
        result = napi_load_exported_module(ctx, library, path, object, exports);
    }
    CrashHandler__endDlOpenAction(action);
    free(state->pending_modules);
    state->pending_modules = outer_modules;
    state->pending_count = outer_count;
    state->pending_capacity = outer_capacity;
    state->register_calls = outer_calls;
    return result;
}

static bool napi_has_prefix(const char *text, const char *prefix)
{
    return !strncmp(text, prefix, strlen(prefix));
}

static bool napi_has_suffix(const char *text, size_t length, const char *suffix)
{
    size_t size = strlen(suffix);
    return length >= size && !memcmp(text + length - size, suffix, size);
}

static int napi_has_exports(JSContext *ctx, JSValueConst object)
{
    JSAtom atom = JS_NewAtom(ctx, "exports");
    if (atom == JS_ATOM_NULL)
        return -1;
    int has = JS_HasProperty(ctx, object, atom);
    JS_FreeAtom(ctx, atom);
    return has;
}

int32_t Bun__addonNeedsGlibcOnMusl(const char *path, size_t path_length, uint8_t *soname, size_t soname_capacity);

/// A glibc addon in a musl program crashes inside of the loader: it is refused before, as the C++ of Bun did.
static bool napi_refuse_glibc_addon(JSContext *ctx, const char *path)
{
    char soname[64] = { 0 };
    if (!Bun__addonNeedsGlibcOnMusl(path, strlen(path), (uint8_t *)soname, sizeof(soname)))
        return false;
    DynBuf message;
    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, path);
    dbuf_putstr(&message, " is linked against glibc (DT_NEEDED ");
    dbuf_putstr(&message, soname);
    dbuf_putstr(&message, "), but this Bun build uses musl. glibc-targeted native addons cannot be loaded on Alpine/musl even with gcompat. "
        "Use a glibc-based image (e.g. oven/bun:debian) or install a musl build of this addon.");
    dbuf_putc(&message, '\0');
    if (dbuf_error(&message))
        JS_ThrowOutOfMemory(ctx);
    else
        napi_fail(ctx, "ERR_DLOPEN_FAILED", (const char *)message.buf);
    dbuf_free(&message);
    return true;
}

/// `process.dlopen(module, filename)`.
LkValue Process_functionDlopen(JSContext *ctx, LkCallFrame *frame)
{
    if (Lokma__throwsWithoutNativeAddons(ctx))
        return LK_EMPTY;
    if (!Bun__VM__allowAddons(lk_runtime(ctx)->bun_vm))
        return napi_fail(ctx, "ERR_DLOPEN_DISABLED", "Cannot load native addon because loading addons is disabled.");
    if (frame->argc < 2)
        return napi_fail_type(ctx, "dlopen requires 2 arguments");
    JSValueConst object = lk_decode(frame->argv[0]);
    if (!JS_IsObject(object))
        return napi_fail_type(ctx, "dlopen requires an object as first argument");
    int has_exports = napi_has_exports(ctx, object);
    if (has_exports < 0)
        return LK_EMPTY;
    if (!has_exports)
        return napi_fail_type(ctx, "dlopen requires an object with an exports property");
    LkValue exports = lk_own(ctx, JS_GetPropertyStr(ctx, unsafe_unconst(object), "exports"));
    if (exports == LK_EMPTY)
        return LK_EMPTY;
    LkValue filename = lk_own(ctx, JS_ToString(ctx, lk_decode(frame->argv[1])));
    if (filename == LK_EMPTY)
        return LK_EMPTY;
    LkStringView view;
    if (!lk_view(ctx, lk_decode(filename), &view))
        return LK_EMPTY;
    if (!view.length)
        return napi_fail_type(ctx, "dlopen requires a non-empty string as the second argument");
    const char *text = JS_ToCString(ctx, lk_decode(filename));
    if (!text)
        return LK_EMPTY;
    if (napi_has_prefix(text, "file://")) {
        BunString url = lk_to_bun(ctx, lk_decode(filename));
        BunString path = URL__pathFromFileURL(&url);
        if (url.tag == LK_BUN_STRING_IMPL)
            lk_impl_deref(url.impl.wtf);
        JS_FreeCString(ctx, text);
        if (path.tag != LK_BUN_STRING_IMPL)
            return napi_fail_type(ctx, "invalid file: URL passed to dlopen");
        filename = lk_own(ctx, lk_from_bun(ctx, &path));
        lk_impl_deref(path.impl.wtf);
        text = filename == LK_EMPTY ? NULL : JS_ToCString(ctx, lk_decode(filename));
        if (!text)
            return LK_EMPTY;
    }
    BunString embedded = { .tag = LK_BUN_STRING_DEAD };
    bool from_embedded = false;
    if (napi_has_prefix(text, "/$bunfs/")) {
        BunString name = lk_to_bun(ctx, lk_decode(filename));
        BunString resolved = Bun__resolveEmbeddedNodeFile(&name);
        embedded = name;
        if (resolved.tag == LK_BUN_STRING_IMPL) {
            JS_FreeCString(ctx, text);
            LkValue written = lk_own(ctx, lk_from_bun(ctx, &resolved));
            lk_impl_deref(resolved.impl.wtf);
            text = written == LK_EMPTY ? NULL : JS_ToCString(ctx, lk_decode(written));
            from_embedded = true;
        }
    }
    LkValue result = LK_EMPTY;
    if (text && !JS_HasException(ctx)) {
        size_t length = strlen(text);
        if (napi_has_suffix(text, length, "better_sqlite3.node"))
            napi_fail(ctx, "ERR_DLOPEN_FAILED",
                "'better-sqlite3' is not yet supported in Bun.\nIn the meantime, you could try bun:sqlite which has a similar API.");
        else if (length >= PATH_MAX)
            napi_fail(ctx, "ERR_DLOPEN_FAILED", "dlopen failed: File name too long");
        else if (from_embedded || !napi_refuse_glibc_addon(ctx, text))
            result = napi_load(ctx, text, &embedded, from_embedded, object, lk_decode(exports));
    }
    if (text)
        JS_FreeCString(ctx, text);
    if (embedded.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(embedded.impl.wtf);
    return result;
}

#pragma GCC visibility pop
