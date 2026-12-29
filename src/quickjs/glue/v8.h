#ifndef LOKMA_V8_H
#define LOKMA_V8_H

#include "napi.h"

/// The version of Node's binary interface whose headers the layouts below are from.
#define V8_NODE_ABI 147

/// Exported under the C++ name of the interface, which an addon binds to.
///
/// A constructor and a destructor (`C1`, `C2`, `D1`, `D2` in the name) give back `this`. On macOS with arm64 C++ promises that to every caller, and clang goes on
/// with the address that comes back. On the other systems nobody looks at it.
#define V8_EXPORT __attribute__((used, retain, visibility("default")))

/// Exports a method whose result is a class that C++ does not copy byte by byte, as `std::unique_ptr` and `v8::ScriptOrigin`. The caller has memory for it. On x64 the
/// address of that memory is the first argument, in front of `this`. On arm64 it is in x8, and the other arguments begin at x0 as if there were none. So there the
/// exported name is a few instructions that make the address the first argument of the function in C. `V8_BEHIND_*` says how many arguments follow it, V8_INTO names the
/// function for whoever calls it from C.
#ifdef __aarch64__
#define V8_BEHIND_1 "mov x1, x0\n"
#define V8_BEHIND_4 "mov x4, x3\n mov x3, x2\n mov x2, x1\n " V8_BEHIND_1
#define V8_INTO(name) name##_into
#define V8_EXPORT_INTO(type, name, behind, ...) \
    static type name##_into(__VA_ARGS__); \
    V8_EXPORT __attribute__((naked)) void name(void) { __asm__(behind "mov x0, x8\n b %c0" ::"i"(name##_into)); } \
    static type name##_into(__VA_ARGS__)
#else
#define V8_INTO(name) name
#define V8_EXPORT_INTO(type, name, behind, ...) V8_EXPORT type name(__VA_ARGS__)
#endif

#ifdef __APPLE__
#define _ZN2v85Array3NewENS_5LocalINS_7ContextEEEmSt8functionIFNS_10MaybeLocalINS_5ValueEEEvEE \
    _ZN2v85Array3NewENS_5LocalINS_7ContextEEEmNSt3__18functionIFNS_10MaybeLocalINS_5ValueEEEvEEE
#define _ZN2v811CpuProfiler13CollectSampleEPNS_7IsolateESt8optionalImE \
    _ZN2v811CpuProfiler13CollectSampleEPNS_7IsolateENSt3__18optionalIyEE
#define _ZN2v86BigInt3NewEPNS_7IsolateEl _ZN2v86BigInt3NewEPNS_7IsolateEx
#define _ZN2v812HeapProfiler25StartSamplingHeapProfilerEmiNS0_13SamplingFlagsE \
    _ZN2v812HeapProfiler25StartSamplingHeapProfilerEyiNS0_13SamplingFlagsE
#define _ZN2v811ArrayBuffer3NewEPNS_7IsolateESt10shared_ptrINS_12BackingStoreEE _ZN2v811ArrayBuffer3NewEPNS_7IsolateENSt3__110shared_ptrINS_12BackingStoreEEE
#define _ZN2v84JSON5ParseENS_5LocalINS_7ContextEEENS1_INS_6StringEEESt8optionalINS_12ScriptOriginEE \
    _ZN2v84JSON5ParseENS_5LocalINS_7ContextEEENS1_INS_6StringEEENSt3__18optionalINS_12ScriptOriginEEE
#define _ZN2v86BigInt12NewFromWordsENS_5LocalINS_7ContextEEEiiPKm _ZN2v86BigInt12NewFromWordsENS_5LocalINS_7ContextEEEiiPKy
#define _ZN2v86BigInt15NewFromUnsignedEPNS_7IsolateEm _ZN2v86BigInt15NewFromUnsignedEPNS_7IsolateEy
#define _ZN2v87Isolate37AdjustAmountOfExternalAllocatedMemoryEl _ZN2v87Isolate37AdjustAmountOfExternalAllocatedMemoryEx
#define _ZNK2v86BigInt12ToWordsArrayEPiS1_Pm _ZNK2v86BigInt12ToWordsArrayEPiS1_Py
#endif

/// What V8 calls a tagged value: a small integer in the upper half, or the address of a `V8Cell` plus 1.
typedef uintptr_t V8Address;
/// `v8::Local<T>` and `v8::MaybeLocal<T>`, and `this` of a method: the address of a slot, null when it is empty.
typedef V8Address *V8Local;

/// The instance types that the inline code of the headers tells apart. An object has none whose internal fields that
/// code would read by itself, so it calls `SlowGetInternalField`.
enum {
    V8_TYPE_STRING = 0x7f,
    V8_TYPE_OBJECT = 0x80,
    V8_TYPE_CONTEXT = 0x81,
    V8_TYPE_NUMBER = 0x82,
    V8_TYPE_ODDBALL = 0x83,
};

typedef struct V8Map {
    const char *map;
    uint32_t unused;
    uint16_t type;
} V8Map;

typedef struct V8Weak V8Weak;

/// What the interface takes for an object in V8's heap. One value has one cell while the cell lives.
///
/// `references` counts the slots, the strong globals and the list of what was let go. While there is one, the cell
/// holds its value; without one it lives only for the weak globals.
typedef struct V8Cell {
    const char *map;
    union {
        LkValue value;
        double number;
        struct V8Cell *next_free;
    };
    uint32_t references;
    bool is_held;
    bool is_listed;
    V8Weak *weak;
    JSContext *realm;
} V8Cell;

/// Undefined, null, true, false and the hole: the inline code reads `kind`.
typedef struct V8Oddball {
    V8Cell cell;
    V8Address kind;
} V8Oddball;

enum {
    V8_EMBEDDER_FIELDS = 64,
};

/// What a `v8::Local<v8::Context>` names. The inline code finds the fields of the embedder through `fields` and reads
/// them behind a header of two words.
typedef struct V8Realm {
    V8Cell cell;
    V8Address unused;
    V8Address fields;
    struct {
        const char *map;
        V8Address length;
        V8Address values[V8_EMBEDDER_FIELDS];
    } data;
} V8Realm;

typedef void V8WeakCallback(const void *info);
typedef struct V8GcCallback V8GcCallback;

/// The lower bits of `state` in a `V8Global`.
enum {
    V8_GLOBAL_STRONG = 1,
    V8_GLOBAL_WEAK = 2,
};

/// What a `v8::Global` points to. The inline code reads `value`, `class_id` and `state`.
typedef struct V8Global {
    V8Address value;
    uint16_t class_id;
    uint8_t unused;
    uint8_t state;
    V8Cell *cell;
    struct V8Isolate *isolate;
    struct list_head link;
    struct list_head weak_link;
    V8WeakCallback *callback;
    void *parameter;
    /// Where the `v8::Global` has the address of this, if it wants to be emptied when the object is gone.
    V8Address **holder;
    int callback_type;
} V8Global;

/// The internal fields of an object. Counted, because a weak callback may ask for them when the object is gone.
typedef struct V8Field {
    JSValue value;
    void *pointer;
} V8Field;

typedef struct V8Fields {
    uint32_t references;
    uint32_t count;
    JSValue owner;
    V8Field fields[];
} V8Fields;

/// The weak globals of one cell and the watch over its object.
struct V8Weak {
    NapiWatch watch;
    struct V8Isolate *isolate;
    V8Cell *cell;
    V8Fields *fields;
    struct list_head globals;
};

/// `v8::internal::HandleScopeData`.
typedef struct V8Handles {
    V8Address *next;
    V8Address *limit;
    int level;
    int sealed_level;
} V8Handles;

/// `v8::HandleScope` and `v8::EscapableHandleScopeBase`, which has the last word too.
typedef struct V8Scope {
    struct V8Isolate *isolate;
    V8Address *previous_next;
    V8Address *previous_limit;
    V8Address *escape_slot;
} V8Scope;

typedef struct V8TryCatch V8TryCatch;

/// A context between `Context::Enter()` and `Exit()`, for the callback that entered it.
typedef struct V8Entered {
    struct V8Entered *previous;
    const struct V8Frame *frame;
    JSContext *ctx;
} V8Entered;

/// A callback of an addon that runs. `returned` is the slot of its return value.
typedef struct V8Frame {
    struct V8Frame *previous;
    JSContext *ctx;
    V8Address *returned;
} V8Frame;

enum {
    V8_ROOT_UNDEFINED,
    V8_ROOT_HOLE,
    V8_ROOT_NULL,
    V8_ROOT_TRUE,
    V8_ROOT_FALSE,
    V8_ROOT_EMPTY_STRING,
    V8_ROOT_COUNT,
};

/// `v8::Isolate`: the state of the engine instance of one thread. The inline code reads `handles`, `data` and `roots`
/// at these offsets. `owners[i]` is the cell that `slots[i]` holds a reference to, and nothing from `top` on is owned.
typedef struct V8Isolate {
    uint8_t before_handles[560];
    V8Handles handles;
    void *data[4];
    uint8_t before_roots[72];
    V8Address roots[V8_ROOT_COUNT];
    LkRuntime *runtime;
    napi_env env;
    /// `malloc` and `free` of the C library, which `new` and `delete` of an addon use.
    void *(*allocate)(size_t size);
    void (*deallocate)(void *memory);
    /// The private symbol under which a buffer that a `v8::BackingStore` keeps is marked, and under which `Detach` leaves
    /// the buffer that the bytes went to.
    JSAtom store_key;
    V8Address *slots;
    V8Cell **owners;
    size_t capacity;
    V8Address *top;
    V8Address *high_water;
    V8Frame *frame;
    V8Entered *entered;
    V8TryCatch *try_catch;
    JSValue api_symbols;
    JSValue api_privates;
    V8Cell *free_cells;
    void *cell_blocks;
    V8Cell **table;
    size_t table_size;
    size_t table_count;
    V8Cell **dropped;
    size_t dropped_count;
    size_t dropped_capacity;
    size_t dropped_limit;
    struct list_head globals;
    struct list_head gc_callbacks;
    JSClassID template_class;
    JSClassID function_class;
    JSClassID accessor_class;
    JSClassID object_class;
    uint32_t event_loop;
    uint32_t running_profiles;
    bool is_ready;
    bool is_ending;
    bool samples_heap;
    bool is_telling_of_collection;
} V8Isolate;

_Static_assert(offsetof(V8Isolate, handles) == 560, "Internals::kIsolateHandleScopeDataOffset");
_Static_assert(offsetof(V8Isolate, data) == 584, "Internals::kIsolateEmbedderDataOffset");
_Static_assert(offsetof(V8Isolate, roots) == 688, "Internals::kIsolateRootsOffset");
_Static_assert(offsetof(V8Global, class_id) == 8, "Internals::kNodeClassIdOffset");
_Static_assert(offsetof(V8Global, state) == 11, "Internals::kNodeFlagsOffset");
_Static_assert(offsetof(V8Map, type) == 12, "Internals::kMapInstanceTypeOffset");
_Static_assert(offsetof(V8Realm, fields) == 48, "Internals::kNativeContextEmbedderDataOffset");
_Static_assert(offsetof(V8Oddball, kind) == 40, "Internals::kOddballKindOffset");

/// `v8::TryCatch`. `frame` is the callback that made it: what is thrown in another one is not caught here.
struct V8TryCatch {
    V8Isolate *isolate;
    V8TryCatch *next;
    V8Address exception;
    int line;
    int column;
    const V8Frame *frame;
    bool has_caught;
    bool is_rethrown;
    bool is_verbose;
    /// `exception` is the one that was pending when it was made, not one that it caught.
    bool holds_earlier;
    /// The script that threw, where `line` and `column` are. They are those of the code that runs, not of the program.
    JSAtom file;
};

_Static_assert(sizeof(V8TryCatch) == 48, "the size of v8::TryCatch");

/// `v8::Maybe<bool>`, `Maybe<int32_t>`, `Maybe<uint32_t>`, `Maybe<int64_t>`, `Maybe<double>` and `Maybe<void>`.
typedef struct V8MaybeBool { bool has_value; bool value; } V8MaybeBool;
typedef struct V8MaybeInt32 { bool has_value; int32_t value; } V8MaybeInt32;
typedef struct V8MaybeUint32 { bool has_value; uint32_t value; } V8MaybeUint32;
typedef struct V8MaybeInt64 { bool has_value; int64_t value; } V8MaybeInt64;
typedef struct V8MaybeDouble { bool has_value; double value; } V8MaybeDouble;
typedef struct V8MaybeVoid { bool has_value; } V8MaybeVoid;

extern const V8Map v8_string_map;
extern const V8Map v8_object_map;
extern const V8Map v8_context_map;
extern const V8Map v8_number_map;
extern const V8Map v8_oddball_map;

static _Noreturn void v8_fatal(const char *message);

/// The isolate of this thread. Null on a thread without an engine, and before an addon was loaded.
static V8Isolate *v8_current(void);
static V8Isolate *v8_isolate_of(JSContext *ctx);
/// The realm of the callback that runs, else the one of the first addon.
static JSContext *v8_realm(const V8Isolate *isolate);
static JSContext *v8_context_of(V8Local context);

/// A new slot for `value`, whose reference it takes. With `JS_EXCEPTION` an empty handle.
static V8Local v8_local(V8Isolate *isolate, JSValue value);
static V8Local v8_local_context(V8Isolate *isolate, JSContext *ctx);
static V8Address v8_context_word(JSContext *ctx);
/// `count` slots in a row that own nothing.
static V8Address *v8_words(V8Isolate *isolate, size_t count);
/// Makes a word name `value`, whose reference it takes.
static void v8_word_set(V8Isolate *isolate, V8Address *word, JSValue value);
/// The value that a tagged word names, borrowed from its cell.
static LkValue v8_value(V8Address word);
static JSValue v8_get(V8Local local);
static inline JSValue v8_get_or_undefined(V8Local local)
{
    return local ? v8_get(local) : JS_UNDEFINED;
}

static inline V8Address v8_small(int32_t number)
{
    return (V8Address)(uint32_t)number << 32;
}

static inline V8Address v8_tag(const void *pointer)
{
    return (V8Address)pointer + 1;
}

/// Gives the pending exception to the `v8::TryCatch` of the callback that runs. Without one it stays pending.
static void v8_failed(V8Isolate *isolate);
/// The answer of an engine function that says -1 for an exception.
static V8MaybeBool v8_maybe(JSContext *ctx, int result);

static inline napi_value v8_to_napi(V8Local local)
{
    return (napi_value)(uintptr_t)v8_value(*local);
}

/// Null, which a function of Node-API leaves when it fails, gives an empty handle.
static V8Local v8_from_napi(V8Isolate *isolate, napi_value value);

static size_t v8_open(V8Isolate *isolate);
static void v8_close(V8Isolate *isolate, size_t mark);

static void v8_template_classes(V8Isolate *isolate);
static void v8_gc_callbacks_free(V8Isolate *isolate);
/// The internal fields of an object that a template made, null for any other value.
static V8Fields *v8_fields_of(const V8Isolate *isolate, JSValueConst object);
static void v8_fields_release(JSRuntime *rt, V8Fields *fields);

/// Sets a pending exception aside until the end of the block, for functions that work while one is pending.
#define V8_UNGATED(ctx) NapiStash stash_ __attribute__((cleanup(napi_unstash), unused)) = napi_stash(ctx)

#endif
