#ifndef LOKMA_H
#define LOKMA_H

#include "engine/list.h"
#include "engine/quickjs.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t LkValue;

enum {
    LK_KIND_OBJECT = 0,
    LK_KIND_STRING = 1,
    LK_KIND_ROPE = 2,
    LK_KIND_SYMBOL = 3,
    LK_KIND_BIGINT = 4,
};

#define LK_KIND_MASK 7ull
#define LK_EMPTY 0x0ull
#define LK_NULL 0x2ull
#define LK_FALSE 0x6ull
#define LK_TRUE 0x7ull
#define LK_UNDEFINED 0xaull
#define LK_SMALLEST_POINTER 0x1000ull
#define LK_BIGINT32 0x0001000000000000ull
#define LK_DOUBLE_OFFSET 0x0002000000000000ull
#define LK_NUMBER 0xfffe000000000000ull

typedef enum LkUnit {
    LK_UNIT_STRING,
    LK_UNIT_PROPERTY,
    LK_UNIT_COLLECTIONS,
    LK_UNIT_BUFFER,
    LK_UNIT_VALUE,
    LK_UNIT_ERROR,
    LK_UNIT_PROMISE,
    LK_UNIT_STRONG,
    LK_UNIT_CLASS,
    LK_UNIT_BINDGEN,
    LK_UNIT_VM,
    LK_UNIT_MODULE,
    LK_UNIT_CONSOLE,
    LK_UNIT_PROCESS,
    LK_UNIT_TEST,
    LK_UNIT_NET,
    LK_UNIT_STREAMS,
    LK_UNIT_CRYPTO,
    LK_UNIT_DATA,
    LK_UNIT_MISC,
    LK_UNIT_BUNDLER_PLUGIN,
    LK_UNIT_NAPI,
    LK_UNIT_NODEVM,
    LK_UNIT_FFI,
    LK_UNIT_BUILTINS,
    LK_UNIT_NODE_FS,
    LK_UNIT_NODE_BUFFER,
    LK_UNIT_STRUCTURED_CLONE,
    LK_UNIT_PLUGINS,
    LK_UNIT_HTTP,
    LK_UNIT_MODULE_MOCK,
    LK_UNIT_HEAP_SNAPSHOT,
    LK_UNIT_PROCESS_ENV,
    LK_UNIT_MOCK,
    LK_UNIT_TIMERS,
    LK_UNIT_NODE_MODULE,
    LK_UNIT_NATIVE_MODULES,
    LK_UNIT_ATOMICS,
    LK_UNIT_FFI_CALLS,
    LK_UNIT_LANGUAGE,
    LK_UNIT_MODULE_GRAPH,
    LK_UNIT_PROFILER,
    LK_UNIT_NODE_SQLITE,
    LK_UNIT_LINT_PLUGINS,
    LK_UNIT_INTL,
    LK_UNIT_BAKE,
    LK_UNIT_V8,
    LK_UNIT_WEBASSEMBLY,
    LK_UNIT_COUNT,
} LkUnit;

/// Work whose time grows with the square of the depth ends after this much stack: that is where it ends in the stock Bun.
#define LK_STACK_FOR_QUADRATIC_WORK ((size_t)8 << 20)

/// Whether the stack is used up, or what quadratic work may use of it. `start` is 0 at first and keeps where the work began.
bool lk_quadratic_work_is_too_deep(JSRuntime *rt, uintptr_t *start);

typedef struct LkInstance LkInstance;
typedef struct LkClass LkClass;

typedef struct LkStateOps {
    size_t size;
    void (*mark)(JSRuntime *rt, void *state, JS_MarkFunc *mark);
    void (*release)(JSRuntime *rt, void *state);
    void (*destroy)(JSRuntime *rt, void *state);
} LkStateOps;

typedef struct LkStateSlot {
    void *state;
    const LkStateOps *ops;
} LkStateSlot;

/// Work that native code leaves for the moment when the native function that runs has returned: its caller gets what the
/// work throws. `frame` is that of the function: another one that it calls returns before it, and leaves the work alone.
typedef struct LkAfterCall {
    struct LkAfterCall *next;
    const struct JSStackFrame *frame;
    void (*run)(JSContext *ctx, struct LkAfterCall *self);
} LkAfterCall;

typedef struct LkRuntime {
    JSRuntime *rt;
    void *bun_vm;
    LkValue *pool;
    size_t length;
    size_t capacity;
    size_t high_water;
    uint32_t depth;
    bool settling;
    /// Set for good when a file of modules leaves an async context to the next one: from then on each drain has to forget it.
    bool has_file_context;
    JSClassID host_function_class;
    JSClassID realm_class;
    JSClassID live_namespace_class;
    JSClassID module_env_class;
    LkInstance *dead;
    LkInstance *ending;
    /// The living objects of the generated classes that say how much memory they hold, by `LkInstance.reporting`.
    struct list_head reporting;
    LkClass *classes;
    LkAfterCall *after_call;
    /// The last long string that native code asked for and what it got, until the outermost scope closes: a text that a
    /// program sends many times is copied once. `text_impl` is null if there is none.
    struct JSString *text;
    struct LkStringImpl *text_impl;
    /// The last two long strings whose characters native code read in place, until the outermost scope closes: a part of
    /// one that goes back to the program shares them. Null if there is none.
    struct JSString *lent[2];
    /// What a collection that a program asks for does at its end. Null until an addon is loaded.
    void (*after_collection)(JSRuntime *rt);
    /// Set for good by lk_context_retire(): until then nobody asks whether the realm of a job is retired.
    bool has_retired_realm;
    LkStateSlot states[LK_UNIT_COUNT];
} LkRuntime;

typedef struct LkContext {
    JSContext *ctx;
    struct LkContext *host;
    JSContext *host_ctx;
    LkRuntime *runtime;
    void *bun_vm;
    bool is_retired;
    LkStateSlot states[LK_UNIT_COUNT];
} LkContext;

typedef void LkFinalizeNative(void *native);

struct LkClass {
    LkClass *next;
    JSClassID id;
    uint32_t slots;
    LkFinalizeNative *finalize;
};

struct LkInstance {
    /// Its place in `LkRuntime.reporting`, for an object of a generated class that says how much memory it holds.
    struct list_head reporting;
    LkValue died_as;
    void *native;
    LkValue wrapper;
    const LkClass *class_info;
    LkInstance *next_dead;
    JSValue slots[];
};

typedef struct LkCallFrame {
    JSContext *ctx;
    LkValue callee;
    LkValue this_value;
    LkValue new_target;
    uint32_t argc;
    const LkValue *argv;
} LkCallFrame;

typedef LkValue LkHostFunction(JSContext *ctx, LkCallFrame *frame);

typedef struct LkStringView {
    const void *characters;
    size_t length;
    bool is_16_bit;
} LkStringView;

typedef struct EncodedSlice {
    const unsigned char *ptr;
    size_t len;
} EncodedSlice;

#define LK_SLICE_UTF16 (1ull << 63)
#define LK_SLICE_UTF8 (1ull << 61)
#define LK_SLICE_POINTER ((1ull << 53) - 1)

typedef struct LkStringImpl {
    _Atomic(uint32_t) ref_count;
    uint32_t length;
    const void *characters;
    _Atomic(uint32_t) hash_and_flags;
} LkStringImpl;

#define LK_IMPL_REF 2u
#define LK_IMPL_STATIC 1u
#define LK_IMPL_OWNERSHIP 3u
#define LK_IMPL_INTERNAL 0u
#define LK_IMPL_OWNED 1u
#define LK_IMPL_SUBSTRING 2u
#define LK_IMPL_EXTERNAL 3u
#define LK_IMPL_8_BIT (1u << 2)
#define LK_IMPL_ATOM (1u << 4)
#define LK_IMPL_SYMBOL (1u << 5)
#define LK_IMPL_HASH_SHIFT 8

enum {
    LK_BUN_STRING_DEAD = 0,
    LK_BUN_STRING_IMPL = 1,
    LK_BUN_STRING_SLICE = 2,
    LK_BUN_STRING_STATIC = 3,
    LK_BUN_STRING_EMPTY = 4,
    LK_BUN_STRING_OUT_OF_MEMORY = 5,
};

typedef struct BunString {
    uint8_t tag;
    union {
        EncodedSlice encoded;
        LkStringImpl *wtf;
    } impl;
} BunString;

_Static_assert(sizeof(LkStringImpl) == 24, "the layout of WTFStringImplStruct in src/bun_alloc/lib.rs");
_Static_assert(sizeof(BunString) == 24, "the layout of String in src/bun_core/string/mod.rs");

extern _Thread_local LkRuntime *lk_thread_runtime;

/// Set by the profiler while it samples this thread: called at each poll for interrupts and around native functions.
extern _Thread_local void (*lk_sampler)(JSContext *ctx, bool after_native);
/// Set by the profiler while somebody watches the collections that Bun starts: called before and after each.
extern _Thread_local void (*lk_collection_observer)(JSRuntime *rt, bool is_done);
/// The same for addons that ask V8's interface to tell them.
extern _Thread_local void (*lk_addon_collection_observer)(JSRuntime *rt, bool is_done);

static inline LkRuntime *lk_runtime_of(JSRuntime *rt)
{
    return JS_GetRuntimeOpaque(rt);
}

static inline LkRuntime *lk_runtime(JSContext *ctx)
{
    return JS_GetRuntimeOpaque(JS_GetRuntime(ctx));
}

static inline LkContext *lk_context(JSContext *ctx)
{
    return JS_GetContextOpaque(ctx);
}

static inline bool lk_is_heap(LkValue v)
{
    return v >= LK_SMALLEST_POINTER && v < LK_BIGINT32;
}

static inline LkValue lk_peek(JSValueConst v)
{
    switch (JS_VALUE_GET_TAG(v)) {
    case JS_TAG_OBJECT:
        return (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_OBJECT;
    case JS_TAG_STRING:
        return (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_STRING;
    case JS_TAG_STRING_ROPE:
        return (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_ROPE;
    case JS_TAG_SYMBOL:
        return (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_SYMBOL;
    case JS_TAG_BIG_INT:
        return (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_BIGINT;
    case JS_TAG_INT:
        return LK_NUMBER | (uint32_t)JS_VALUE_GET_INT(v);
    case JS_TAG_BOOL:
        return JS_VALUE_GET_BOOL(v) ? LK_TRUE : LK_FALSE;
    case JS_TAG_NULL:
        return LK_NULL;
    case JS_TAG_UNDEFINED:
        return LK_UNDEFINED;
    case JS_TAG_SHORT_BIG_INT:
        return LK_BIGINT32 | (uint32_t)JS_VALUE_GET_SHORT_BIG_INT(v);
    case JS_TAG_FLOAT64: {
        union { double number; uint64_t bits; } u = { .number = JS_VALUE_GET_FLOAT64(v) };
        if (u.number != u.number && u.bits != 0xfff8000000000000ull)
            u.bits = 0x7ff8000000000000ull;
        return u.bits + LK_DOUBLE_OFFSET;
    }
    default:
        return LK_EMPTY;
    }
}

static inline JSValue lk_decode(LkValue v)
{
    if (v >= LK_NUMBER)
        return JS_MKVAL(JS_TAG_INT, (int32_t)(uint32_t)v);
    if (v >= LK_DOUBLE_OFFSET) {
        union { uint64_t bits; double number; } u = { .bits = v - LK_DOUBLE_OFFSET };
        return __JS_NewFloat64(u.number);
    }
    if (v >= LK_BIGINT32)
        return JS_MKVAL(JS_TAG_SHORT_BIG_INT, (int32_t)(uint32_t)v);
    if (v < LK_SMALLEST_POINTER) {
        switch (v) {
        case LK_NULL:
            return JS_NULL;
        case LK_FALSE:
            return JS_FALSE;
        case LK_TRUE:
            return JS_TRUE;
        case LK_UNDEFINED:
            return JS_UNDEFINED;
        default:
            return JS_EXCEPTION;
        }
    }
    void *pointer = (void *)(uintptr_t)(v & ~LK_KIND_MASK);
    switch (v & LK_KIND_MASK) {
    case LK_KIND_OBJECT:
        return JS_MKPTR(JS_TAG_OBJECT, pointer);
    case LK_KIND_STRING:
        return JS_MKPTR(JS_TAG_STRING, pointer);
    case LK_KIND_ROPE:
        return JS_MKPTR(JS_TAG_STRING_ROPE, pointer);
    case LK_KIND_SYMBOL:
        return JS_MKPTR(JS_TAG_SYMBOL, pointer);
    case LK_KIND_BIGINT:
        return JS_MKPTR(JS_TAG_BIG_INT, pointer);
    }
    abort();
}

/// As lk_peek(), for what is nearly always an object.
static inline LkValue lk_peek_object(JSValueConst v)
{
    return __builtin_expect(!!(JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT), 1) ? (uintptr_t)JS_VALUE_GET_PTR(v) | LK_KIND_OBJECT : lk_peek(v);
}

/// The address of a value that lk_is_heap() says is one.
static inline void *lk_cell(LkValue v)
{
    return (void *)(uintptr_t)(v & ~LK_KIND_MASK);
}

static inline JSValue lk_dup(LkValue v)
{
    return JS_DupValueRT(NULL, lk_decode(v));
}

/// How a file is compiled: the flags that `JS_Eval` gets besides its type. The text of an executable, and that of a file
/// that begins with `// @bun`, reaches the engine as the bundler printed it, with no transpiler and no source map in between,
/// so its positions are the ones the stock Bun shows for compiled text.
static inline int lk_eval_flags_of_file(const char *name, const char *text, size_t length)
{
    if (!strncmp(name, "/$bunfs/", 8))
        return JS_EVAL_FLAG_COLUMNS_AT_CALLEE_END;
    if (length > 1 && text[0] == '#' && text[1] == '!') {
        const char *end = memchr(text, '\n', length);
        length -= end ? (size_t)(end + 1 - text) : length;
        text = end ? end + 1 : text;
    }
    return length >= 7 && !memcmp(text, "// @bun", 7) ? JS_EVAL_FLAG_COLUMNS_AT_CALLEE_END : 0;
}

static inline LkValue lk_bool(bool value)
{
    return value ? LK_TRUE : LK_FALSE;
}

LkValue lk_own_runtime(LkRuntime *runtime, JSValue v);

/// Hands out a value that a field or a slot holds.
LkValue lk_own_again(LkRuntime *runtime, LkValue v);

static inline LkValue lk_own(JSContext *ctx, JSValue v)
{
    return lk_own_runtime(lk_runtime(ctx), v);
}

/// What lk_look() says of a name.
typedef enum LkLook {
    /// A script could notice the question, or the answer is no plain value: ask the engine.
    LK_LOOK_ASK,
    LK_LOOK_ABSENT,
    LK_LOOK_FOUND,
} LkLook;

/// Looks for `atom` on an object and its prototypes, but not on `Object.prototype` unless that is the object, as Bun reads options. It only
/// looks at shapes, so no script runs and nothing has to be held meanwhile. `value` is a new reference.
LkLook lk_look(JSContext *ctx, JSValueConst object, JSAtom atom, JSValue *value);

size_t lk_scope_open(LkRuntime *runtime);
void lk_scope_close(LkRuntime *runtime, size_t mark);
LkValue lk_scope_escape(LkRuntime *runtime, size_t mark, LkValue result);
void lk_release(LkRuntime *runtime, LkValue v);

JSRuntime *lk_runtime_create(void *bun_vm);
int64_t lk_runtime_destroy(JSRuntime *rt);
JSContext *lk_context_create(JSRuntime *rt, void *bun_vm);
void lk_context_destroy(JSContext *ctx);
/// From here on no job goes on with script of this realm.
void lk_context_retire(JSContext *ctx);

/// A second context for the program of `host`: the same global object, intrinsics and state of the units, but its own
/// registry of modules, its own `LK_UNIT_MODULE` and `LK_UNIT_MODULE_GRAPH` state, and `scope` as the object that holds
/// the lexical variables of its code. With `JS_UNDEFINED` it shares that of `host`. A module graph runs in one. The
/// caller owns the reference, `lk_context_release` gives it back.
JSContext *lk_context_share(JSContext *host, JSValueConst scope);
void lk_context_release(JSContext *ctx);

/// The context that `ctx` shares its program with, or `ctx` itself.
static inline JSContext *lk_context_host(JSContext *ctx)
{
    LkContext *context = (LkContext *)JS_GetContextOpaque(ctx);
    return context && context->host ? context->host_ctx : ctx;
}
void *lk_state(JSContext *ctx, LkUnit unit, const LkStateOps *ops);
void *lk_runtime_state(JSRuntime *rt, LkUnit unit, const LkStateOps *ops);

/// What is told about the modules of a context whose `require`s can wait. See `glue/lint_plugins.c`.
typedef struct LkModuleObserver {
    bool (*loaded)(JSContext *ctx, JSValueConst file, JSValueConst module);
    void (*imports)(JSContext *ctx, const char *referrer);
    bool (*is_deferred)(JSContext *ctx, JSValueConst object, JSAtom name);
    JSValue (*exported)(JSContext *ctx, JSValueConst object, JSAtom name);
} LkModuleObserver;

void lk_module_set_observer(JSContext *ctx, const LkModuleObserver *observer);
bool lk_module_is_wrapped(JSContext *ctx);

JSValue lk_new_host_function(JSContext *ctx, const char *name, int length, LkHostFunction *function, bool constructor);
LkValue lk_call(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv);
LkValue lk_construct(JSContext *ctx, LkValue function, uint32_t argc, const LkValue *argv);

/// Memory of a `SharedArrayBuffer`: zeroed, reference counted, freed by whichever thread drops the last reference.
/// The engine calls retain on every pointer that becomes a shared buffer, also through `JS_NewArrayBuffer`,
/// so such a pointer has to come from here or be given to `lk_shared_adopt`.
void *lk_shared_alloc(size_t size);
void lk_shared_retain(void *bytes);
void lk_shared_release(void *bytes);

/// Gives memory of somebody else to the three functions above, with one reference, which belongs to the caller until
/// `lk_shared_release` or `lk_shared_disown`. `release` runs when the last reference goes, on the thread that drops it.
/// False without memory.
bool lk_shared_adopt(void *bytes, void (*release)(void *bytes, void *hint), void *hint);
/// Drops the reference of `lk_shared_adopt` and never runs `release`: the buffer was not made.
void lk_shared_disown(void *bytes, void (*release)(void *bytes, void *hint), void *hint);

/// A string over `length` characters of somebody else, Latin-1 or with `is_16_bit` UTF-16, which are not copied.
/// `release` runs when the engine frees the string, which is in the middle of whatever lets go of it: it must not call
/// the engine.
JSValue lk_new_external_string(JSContext *ctx, void *characters, size_t length, bool is_16_bit,
    void (*release)(JSRuntime *rt, void *characters, void *opaque), void *opaque);

/// The same for characters that native code can hold on to as well: `lk_impl_of` gives it the string without a copy.
/// `release` runs once, when neither the engine nor native code has the string any more, on the thread that drops it.
JSValue lk_new_shared_string(JSContext *ctx, void *characters, size_t length, bool is_16_bit,
    void (*release)(void *characters, void *opaque), void *opaque);

/// Leaves `work` for the return of the native function that runs. False if none does or a collection runs: then nobody
/// would run it. JS thread only.
bool lk_after_call_add(LkRuntime *runtime, LkAfterCall *work);
/// Runs what waits for the function of `frame`, in the order in which it was added. False if one threw, or if an exception
/// was pending before. The first exception stays, with the async context in which it was thrown.
bool lk_after_call_run(JSContext *ctx, const struct JSStackFrame *frame);

const LkClass *lk_class_register(JSRuntime *rt, const char *name, uint32_t slots, LkFinalizeNative *finalize);
JSValue lk_instance_create(JSContext *ctx, const LkClass *class_info, JSValueConst prototype, void *native);
LkInstance *lk_instance_of(JSValueConst v, const LkClass *class_info);
JSValue lk_instance_wrapper(LkInstance *instance);
void lk_instance_set_slot(LkRuntime *runtime, LkInstance *instance, uint32_t index, JSValue v);

JSValue lk_new_latin1(JSContext *ctx, const uint8_t *characters, size_t length);
JSValue lk_new_utf16(JSContext *ctx, const uint16_t *characters, size_t length);
/// The same text stored in 16-bit units. `text` is consumed. Bun keeps a text that it decoded from UTF-16 or from
/// bytes beyond ASCII in that width, and what `JSON.parse` takes out of it shows in how `Bun.inspect` breaks lines.
JSValue lk_widen(JSContext *ctx, JSValue text);
/// The string of `length` Latin-1 characters, for Rust. LK_EMPTY: it threw.
LkValue lk_text_of_latin1(JSContext *ctx, const uint8_t *bytes, size_t length);
/// Decodes UTF-8 into UTF-16 units, with U+FFFD for what is not valid.
///
/// Without `units` it returns how many units the bytes give and ignores `capacity`. With `units` it
/// writes exactly `capacity` units and returns `capacity`: it stops before the end of the block, never
/// writes half of a surrogate pair, and fills what is left with U+FFFD. The bytes can be shared memory
/// that changes after they were counted, so pass the count the block was allocated for.
size_t lk_utf8_decode(const uint8_t *bytes, size_t length, uint16_t *units, size_t capacity);
JSValue lk_new_utf8(JSContext *ctx, const char *bytes, size_t length);
bool lk_view(JSContext *ctx, JSValueConst v, LkStringView *view);
/// Keeps a long flat string whose characters native code was given, see `LkRuntime::lent`.
void lk_lend_text(JSContext *ctx, JSValueConst text);

typedef void StringReleaseExternal(void *context, void *characters, size_t length);

typedef struct StringImplOwner {
    LkStringImpl impl;
    union {
        LkStringImpl *base;
        struct {
            void *context;
            StringReleaseExternal *release;
        } external;
        size_t pinned_at;
    } owner;
} StringImplOwner;

LkStringImpl *lk_impl_create(const void *characters, size_t length, bool is_16_bit);
/// The string of native code for `text`, which is a string and no rope: a copy, unless it is one of `lk_new_shared_string`.
/// Null without memory.
LkStringImpl *lk_impl_of(JSValueConst text);
/// Whether `impl` has its characters from `lk_new_shared_string`: they belong to the thread that made it.
bool lk_impl_is_shared(const LkStringImpl *impl);
/// Lets the name that native code gets for `text` hold the characters of `lk_new_shared_string`, if `text` is such a string and
/// no name has its characters yet. Without it a name has a copy. A unit `string` export.
void lk_name_shared_text(JSContext *ctx, JSValueConst text);
void lk_impl_ref(LkStringImpl *impl);
void lk_impl_deref(LkStringImpl *impl);
JSValue lk_from_slice(JSContext *ctx, EncodedSlice slice);
JSValue lk_from_bun(JSContext *ctx, const BunString *string);
BunString lk_to_bun(JSContext *ctx, JSValueConst v);
/// Overwrites the characters with zeros if nobody else holds the string. For a secret, right before the string is dropped.
void BunString__wipe(const BunString *string);

void lk_error_install(JSContext *ctx);
/// From here on every error about a part that the build left out is also a line on stderr, whoever catches it. For an executable
/// whose runtime was cut for its program (`src/lokma/cut`), called once before the first realm.
void lk_error_say_missing_parts(void);
/// Writes `message` to stderr as well, once: a file is there and is not loaded. No more than 20 of them in one process, whoever goes
/// through a folder has one for each file.
void lk_error_say_refused_file(const char *message);
JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message);
LkValue lk_exception_value(LkValue v);
/// The async context in which an exception was thrown, `LK_EMPTY` if `v` is not one that was pending.
LkValue lk_exception_async_context(LkValue v);
struct JSFunctionBytecode;
/// The code of the function that threw `error`, which has just been taken, and the place in it, counted from 1 and not remapped. In
/// native code there is none, and the place is 0. The code and not the function, because a callback inside of a loop has no function
/// object. False if nobody noted it. The code is borrowed.
bool lk_error_throw_site(JSContext *ctx, JSValueConst error, const struct JSFunctionBytecode **code, int *line, int *column);

#endif
