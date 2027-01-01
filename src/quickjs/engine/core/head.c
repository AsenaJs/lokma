/*
 * QuickJS Javascript Engine
 *
 * Copyright (c) 2017-2026 Fabrice Bellard
 * Copyright (c) 2017-2025 Charlie Gordon
 * Copyright (c) 2023-2026 Ben Noordhuis
 * Copyright (c) 2023-2026 Saúl Ibarra Corretgé
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <inttypes.h>
#include <string.h>
#include <assert.h>
#if !defined(_MSC_VER)
#include <sys/time.h>
#if defined(_WIN32)
#include <timezoneapi.h>
#endif
#endif
#if defined(_WIN32)
#include <intrin.h>
#endif
#include <time.h>
#include <math.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#if defined(LOKMA_SHARES_NAMES) && !defined(__linux__) && !defined(__APPLE__)
#undef LOKMA_SHARES_NAMES
#endif

#include "../cutils.h"
#include "../list.h"
#include "../quickjs.h"
#include "../write_barrier.h"
#include "../libregexp.h"
#include "../dtoa.h"

#if defined(EMSCRIPTEN) || defined(_MSC_VER)
#define DIRECT_DISPATCH  0
#else
#define DIRECT_DISPATCH  1
#endif

#if defined(__APPLE__)
#define MALLOC_OVERHEAD  0
#else
#define MALLOC_OVERHEAD  8
#endif

#if defined(__NEWLIB__)
#define NO_TM_GMTOFF
#endif

#if defined(__sun)
#include <alloca.h>
#define NO_TM_GMTOFF
#endif

// atomic_store etc. are completely busted in recent versions of tcc;
// somehow the compiler forgets to load |ptr| into %rdi when calling
// the __atomic_*() helpers in its lib/stdatomic.c and lib/atomic.S
#if !defined(__TINYC__) && !defined(EMSCRIPTEN) && !defined(__wasi__) && !__STDC_NO_ATOMICS__ && !defined(__DJGPP) && !defined(QJS_FREERTOS)
#include "../quickjs-c-atomics.h"
#define CONFIG_ATOMICS
#endif

#ifndef __GNUC__
#define __extension__
#endif

#ifndef NDEBUG
#define ENABLE_DUMPS
#endif

//#define FORCE_GC_AT_MALLOC  /* test the GC by forcing it before each object allocation */

#define check_dump_flag(rt, flag)  ((rt->dump_flags & (flag +0)) == (flag +0))

#define STRINGIFY_(x) #x
#define STRINGIFY(x)  STRINGIFY_(x)

#define QJS_VERSION_STRING \
    STRINGIFY(QJS_VERSION_MAJOR) "." STRINGIFY(QJS_VERSION_MINOR) "." STRINGIFY(QJS_VERSION_PATCH) QJS_VERSION_SUFFIX

const char* JS_GetVersion(void) {
    return QJS_VERSION_STRING;
}

#undef STRINFIGY_
#undef STRINGIFY

enum {
    /* classid tag        */    /* union usage   | properties */
    JS_CLASS_OBJECT = 1,        /* must be first */
    JS_CLASS_ARRAY,             /* u.array       | length */
    JS_CLASS_ERROR,
    JS_CLASS_NUMBER,            /* u.object_data */
    JS_CLASS_STRING,            /* u.object_data */
    JS_CLASS_BOOLEAN,           /* u.object_data */
    JS_CLASS_SYMBOL,            /* u.object_data */
    JS_CLASS_ARGUMENTS,         /* u.array       | length */
    JS_CLASS_MAPPED_ARGUMENTS,  /*               | length */
    JS_CLASS_DATE,              /* u.object_data */
    JS_CLASS_MODULE_NS,
    JS_CLASS_DEFERRED_MODULE_NS,
    JS_CLASS_THROWN,
    JS_CLASS_C_FUNCTION,        /* u.cfunc */
    JS_CLASS_BYTECODE_FUNCTION, /* u.func */
    JS_CLASS_BOUND_FUNCTION,    /* u.bound_function */
    JS_CLASS_C_FUNCTION_DATA,   /* u.c_function_data_record */
    JS_CLASS_C_CLOSURE,         /* u.c_closure_record */
    JS_CLASS_GENERATOR_FUNCTION, /* u.func */
    JS_CLASS_FOR_IN_ITERATOR,   /* u.for_in_iterator */
    JS_CLASS_REGEXP,            /* u.regexp */
    JS_CLASS_ARRAY_BUFFER,      /* u.array_buffer */
    JS_CLASS_SHARED_ARRAY_BUFFER, /* u.array_buffer */
    JS_CLASS_UINT8C_ARRAY,      /* u.array (typed_array) */
    JS_CLASS_INT8_ARRAY,        /* u.array (typed_array) */
    JS_CLASS_UINT8_ARRAY,       /* u.array (typed_array) */
    JS_CLASS_INT16_ARRAY,       /* u.array (typed_array) */
    JS_CLASS_UINT16_ARRAY,      /* u.array (typed_array) */
    JS_CLASS_INT32_ARRAY,       /* u.array (typed_array) */
    JS_CLASS_UINT32_ARRAY,      /* u.array (typed_array) */
    JS_CLASS_BIG_INT64_ARRAY,   /* u.array (typed_array) */
    JS_CLASS_BIG_UINT64_ARRAY,  /* u.array (typed_array) */
    JS_CLASS_FLOAT16_ARRAY,     /* u.array (typed_array) */
    JS_CLASS_FLOAT32_ARRAY,     /* u.array (typed_array) */
    JS_CLASS_FLOAT64_ARRAY,     /* u.array (typed_array) */
    JS_CLASS_DATAVIEW,          /* u.typed_array */
    JS_CLASS_BIG_INT,           /* u.object_data */
    JS_CLASS_MAP,               /* u.map_state */
    JS_CLASS_SET,               /* u.map_state */
    JS_CLASS_WEAKMAP,           /* u.map_state */
    JS_CLASS_WEAKSET,           /* u.map_state */
    JS_CLASS_ITERATOR,
    JS_CLASS_ITERATOR_CONCAT,   /* u.iterator_concat_data */
    JS_CLASS_ITERATOR_HELPER,   /* u.iterator_helper_data */
    JS_CLASS_ITERATOR_WRAP,     /* u.iterator_wrap_data */
    JS_CLASS_MAP_ITERATOR,      /* u.map_iterator_data */
    JS_CLASS_SET_ITERATOR,      /* u.map_iterator_data */
    JS_CLASS_ARRAY_ITERATOR,    /* u.array_iterator_data */
    JS_CLASS_STRING_ITERATOR,   /* u.array_iterator_data */
    JS_CLASS_REGEXP_STRING_ITERATOR,   /* u.regexp_string_iterator_data */
    JS_CLASS_GENERATOR,         /* u.generator_data */
    JS_CLASS_DISPOSABLE_STACK,
    JS_CLASS_PROXY,             /* u.proxy_data */
    JS_CLASS_PROMISE,           /* u.promise */
    JS_CLASS_PROMISE_RESOLVE_FUNCTION,  /* u.promise_function_data */
    JS_CLASS_PROMISE_REJECT_FUNCTION,   /* u.promise_function_data */
    JS_CLASS_ASYNC_FUNCTION,            /* u.func */
    JS_CLASS_ASYNC_FUNCTION_RESOLVE,    /* u.async_function_data */
    JS_CLASS_ASYNC_FUNCTION_REJECT,     /* u.async_function_data */
    JS_CLASS_ASYNC_FROM_SYNC_ITERATOR,  /* u.async_from_sync_iterator_data */
    JS_CLASS_ASYNC_GENERATOR_FUNCTION,  /* u.func */
    JS_CLASS_ASYNC_GENERATOR,   /* u.async_generator_data */
    JS_CLASS_ASYNC_DISPOSABLE_STACK,
    JS_CLASS_WEAK_REF,
    JS_CLASS_FINALIZATION_REGISTRY,
    JS_CLASS_DOM_EXCEPTION,
    JS_CLASS_CALL_SITE,
    JS_CLASS_RAWJSON,
#ifdef LOKMA_WASM
    JS_CLASS_WASM_MODULE,
    JS_CLASS_WASM_INSTANCE,
    JS_CLASS_WASM_MEMORY,
    JS_CLASS_WASM_TABLE,
    JS_CLASS_WASM_GLOBAL,
    JS_CLASS_WASM_FUNCTION,
    /// What an instance consists of. No script sees such an object.
    JS_CLASS_WASM_STORE,
    /// The prototypes of the three errors have their places under these.
    JS_CLASS_WASM_COMPILE_ERROR,
    JS_CLASS_WASM_LINK_ERROR,
    JS_CLASS_WASM_RUNTIME_ERROR,
#endif

    JS_CLASS_INIT_COUNT, /* last entry for predefined classes */
};

/* number of typed array types */
#define JS_TYPED_ARRAY_COUNT  (JS_CLASS_FLOAT64_ARRAY - JS_CLASS_UINT8C_ARRAY + 1)
static uint8_t const typed_array_size_log2[JS_TYPED_ARRAY_COUNT];
#define typed_array_size_log2(classid)  (typed_array_size_log2[(classid)- JS_CLASS_UINT8C_ARRAY])

typedef enum JSErrorEnum {
    JS_EVAL_ERROR,
    JS_RANGE_ERROR,
    JS_REFERENCE_ERROR,
    JS_SYNTAX_ERROR,
    JS_TYPE_ERROR,
    JS_URI_ERROR,
    JS_INTERNAL_ERROR,
    JS_AGGREGATE_ERROR,
    JS_SUPPRESSED_ERROR,

    JS_NATIVE_ERROR_COUNT, /* number of different NativeError objects */
    JS_PLAIN_ERROR = JS_NATIVE_ERROR_COUNT
} JSErrorEnum;

#define JS_MAX_LOCAL_VARS 65535
#define JS_MAX_CALL_ARGUMENTS (640 * 1024)
#define JS_STACK_SIZE_MAX 65534
#define JS_STRING_LEN_MAX ((1 << 30) - 1)
// 1,024 bytes is about the cutoff point where it starts getting
// more profitable to ref slice than to copy
#define JS_STRING_SLICE_LEN_MAX 1024 // in bytes

/* strings <= this length are not concatenated using ropes. if too
   small, the rope memory overhead becomes high. */
#define JS_STRING_ROPE_SHORT_LEN  512
/* specific threshold for initial rope use */
#define JS_STRING_ROPE_SHORT2_LEN 8192
/* rope depth at which we rebalance */
#define JS_STRING_ROPE_MAX_DEPTH 60

#define __exception __attribute__((warn_unused_result))

typedef struct JSShape JSShape;
typedef struct JSString JSString;
typedef struct JSString JSAtomStruct;
typedef struct JSStringRope JSStringRope;

#define JS_VALUE_GET_OBJ(v) ((JSObject *)JS_VALUE_GET_PTR(v))
#define JS_VALUE_GET_STRING(v) ((JSString *)JS_VALUE_GET_PTR(v))
#define JS_VALUE_GET_STRING_ROPE(v) ((JSStringRope *)JS_VALUE_GET_PTR(v))

typedef enum {
    JS_GC_PHASE_NONE,
    JS_GC_PHASE_DECREF,
    JS_GC_PHASE_REMOVE_CYCLES,
} JSGCPhaseEnum;

typedef struct JSMallocState {
    size_t malloc_count;
    size_t malloc_size;
    size_t malloc_limit;
    void *opaque; /* user opaque */
} JSMallocState;

// small blocks are allocated from 4 kB arenas, large blocks from the
// backing allocator

#define JS_ARENA_ALIGN             8
#define JS_ARENA_SIZE              4096
#define JS_ARENA_BLOCK_SIZE_COUNT  31
#define JS_ARENA_MAX_SMALL_SIZE    512
#define JS_ARENA_FREE_NIL          0xffff
/// In `block_idx`, unless it is JS_ARENA_FREE_NIL: the block stands in a start page, and the other bits say how many steps of 8 bytes
/// behind the head of that page.
#define JS_ARENA_IN_START_PAGE     0x8000
/// How many start pages a runtime may hold at a time. A runtime, its context and a small first request fit in them.
#define JS_START_PAGES             26

// gcc defines __SANITIZE_ADDRESS__ under -fsanitize=address, clang only
// answers __has_feature(address_sanitizer)
#if !defined(__SANITIZE_ADDRESS__) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#define __SANITIZE_ADDRESS__ 1
#endif
#endif

#ifdef JS_ARENA_LARGE_BLOCKS_ONLY
#elif defined(__SANITIZE_ADDRESS__) || defined(FORCE_GC_AT_MALLOC)
// one allocation per block, so ASan and GC stress tests catch use-after-free
#define JS_ARENA_LARGE_BLOCKS_ONLY 1
#else
#define JS_ARENA_LARGE_BLOCKS_ONLY 0
#endif

/// The `block_size_idx` in front of memory that lies inside of a block, in a debug build.
#define JS_NOT_A_BLOCK 0xee

// precedes every allocation; holds the GC fields, not the object itself
typedef struct JSMallocBlockHeader {
    union {
        uint16_t block_idx;   /* JS_ARENA_FREE_NIL => large or zero-size block */
    } u;
    uint8_t  block_size_idx;
    uint8_t  gc_obj_type : 4; /* JSGCObjectTypeEnum for GC objects */
    uint8_t  gc_age : 2;
    uint8_t  gc_in_set : 1;
    uint8_t  mark : 1;        /* used by the cycle collector */
    int      ref_count;
    _Alignas(JS_ARENA_ALIGN) uint8_t user_data[];
} JSMallocBlockHeader;

/// The blocks come behind the bitmap (arena_blocks_at). The bit of a block is set while it is neither in use nor in a JSBlockCache,
/// so `n_used_blocks` is the number of those that are not set. A block keeps its number for as long as the arena lives.
typedef struct JSArena {
    struct list_head free_link;   /* in free_arena_list[idx] while not full */
    struct list_head link;        /* in arena_list[idx] for the whole lifetime */
    uint8_t  block_size_idx;
    uint16_t n_used_blocks;
    uint16_t n_blocks;
    uint64_t free_bits[];
} JSArena;

/// A page of blocks of all sizes, one behind the other, for what a runtime starts with: an arena for each size would mostly stay empty.
/// `n_used_blocks` counts the blocks that are not in a list of JSStartPages, `end` is the first byte that no block has taken.
typedef struct JSStartPage {
    struct list_head link;
    uint16_t n_used_blocks;
    uint16_t end;
} JSStartPage;

/// `open` is the page that new blocks are cut from, or NULL. `free` holds what was given back, a list for each size.
typedef struct JSStartPages {
    struct list_head pages;
    JSStartPage *open;
    uint32_t count;
    void *free[JS_ARENA_BLOCK_SIZE_COUNT];
} JSStartPages;

/// Blocks that were freed a moment ago, the last one first. To their arena they are still in use.
typedef struct JSBlockCache {
    void *head;
    uint32_t count;
    uint32_t limit;
} JSBlockCache;

/// What the blocks of one size may take together, and how many there may be of a small one.
#define JS_BLOCK_CACHE_BYTES 16384
#define JS_BLOCK_CACHE_MAX 256

typedef struct JSArenaState {
    JSBlockCache cache[JS_ARENA_BLOCK_SIZE_COUNT];
    struct list_head arena_list[JS_ARENA_BLOCK_SIZE_COUNT];
    struct list_head free_arena_list[JS_ARENA_BLOCK_SIZE_COUNT];
    _Alignas(JS_ARENA_ALIGN) uint8_t zero_size_block[sizeof(JSMallocBlockHeader)];
} JSArenaState;

typedef struct JSRuntimeFinalizerState {
    struct JSRuntimeFinalizerState *next;
    JSRuntimeFinalizer *finalizer;
    void *arg;
} JSRuntimeFinalizerState;

typedef struct JSValueLink {
    struct JSValueLink *next;
    JSValueConst value;
} JSValueLink;

typedef struct JSClass {
    uint32_t class_id; /* 0 means free entry */
    JSAtom class_name;
    JSClassFinalizer *finalizer;
    JSClassGCMark *gc_mark;
    JSClassCall *call;
    /* pointers for exotic behavior, can be NULL if none are present */
    const JSClassExoticMethods *exotic;
} JSClass;

#define JS_KEPT_SHAPES 1024
/// A shape with more properties than this is changed in place while only one object has it, as a dictionary grows.
#define JS_KEPT_SHAPE_PROPERTIES 48
/// A shape that several objects share is copied when one of them gets one more name, and the next one that gets the same name finds the copy. That is
/// good for copies and rows. When few objects grow in turn each new name costs a copy, and it is always the same object that pays. So with more properties
/// than this for each that shares, an object that would copy for the ninth name in a row takes a shape that nobody finds, and goes on alone. The object counts
/// itself, and a name that it finds or adds in place sets it back. Behind a copy its shape is its own, so it only copies again if somebody has taken
/// a share in it since. A copy of an object that goes alone lets the
/// shape be found again (JS_CopyDataProperties).
#define JS_SHAPE_PROPERTIES_FOR_EACH 128
#define JS_COPIES_IN_A_ROW 8
#define JS_COPIED_EARLIER (JS_COPIES_IN_A_ROW + 1)
/// When objects get several names each in turn, all of them copy the same shape, and meet again at the next one with their last name. After as many
/// such rounds as above they all go on alone, with more properties than this for each that shares.
#define JS_SHAPE_PROPERTIES_IN_ROUNDS 4
/// Whether a new runtime keeps shapes. The host switches it on when its own start is over. A test build sets it to true.
#ifndef JS_KEEPS_SHAPES
#define JS_KEEPS_SHAPES false
#endif

static void t2_read_switches(void);
struct JSStackFrame;
static bool t2_run_kind(JSContext *ctx, struct JSStackFrame *sf, JSValue **sp, const uint8_t *kind, bool *jumps);
static void t2_forget(JSRuntime *rt, bool only_prototypes);
#ifdef LOKMA_PLANS
struct JSPlans;
static void p_read_switch(void);
static void p_forget_unused(JSRuntime *rt);
static void p_wake(JSRuntime *rt);
static void p_is_exchanged(JSRuntime *rt, const JSObject *p);
static void p_close(JSRuntime *rt);
static void p_free_all(JSRuntime *rt, struct JSPlans *plans);
static void p_mark(JSRuntime *rt, const struct JSPlans *plans, JS_MarkFunc *mark);
#endif
static void t2_close(JSRuntime *rt);
static void j2_close(JSRuntime *rt);
static void j2_mark_kept(JSRuntime *rt, JSContext *ctx, JS_MarkFunc *mark_func);
static void j2_free_kept(JSContext *ctx);
/// The addresses that all runtimes of the process hold for machine code, and the most that they may hold.
static size_t js_jit_reserved_bytes, js_jit_reserved_limit = SIZE_MAX;
/// How many addresses the memory of machine code has, which the host can choose until the first region asks.
enum { JS_JIT_UNDECIDED, JS_JIT_ONE_ADDRESS, JS_JIT_TWO_ADDRESSES };
static int js_jit_addresses;
static int js_make_all_bound(JSContext *ctx, JSObject *f);
#define JS_MOST_BOUND_WALKS 3
#define JS_MOST_BOUND_ASKED 4
#define JS_MOST_RANGES ((1 << 24) - 1)

typedef struct JSWalk JSWalk;
#ifdef LOKMA_WASM
struct WasmState;
static void js_free_wasm_state(JSRuntime *rt);
static int js_load_wasm(JSContext *ctx);
static JSValue js_wasm_autoinit(JSContext *ctx, JSObject *p, JSAtom atom, void *opaque);
struct WasmMemory;
static bool js_is_wasm_memory(JSReallocArrayBufferDataFunc *func);
static void js_forget_wasm_memory(JSRuntime *rt, struct WasmMemory *memory);
#endif
static void t2_tell(JSRuntime *rt, JSObject *p);
static void t2_let_go(JSRuntime *rt, JSObject *p);
static bool t2_copies_whole(JSRuntime *rt, JSShape *from, JSShape *empty, bool assigns);
static void t2_learn_copy(JSRuntime *rt, JSShape *from, JSShape *empty, bool assigns);

/// The shapes that are held for a while, and the hashes of those that were made a short time ago.
typedef struct JSShapeHistory {
    JSShape *kept[JS_KEPT_SHAPES];
    uint32_t seen[JS_KEPT_SHAPES];
} JSShapeHistory;

struct JSRuntime {
    JSMallocFunctions mf;
    JSMallocState malloc_state;
    JSArenaState arena_state;
    const char *rt_info;

    int atom_hash_size; /* power of two */
    int atom_count;
    int atom_size;
    int atom_count_resize; /* resize hash table at this count */
    uint32_t *atom_hash;
    JSAtomStruct **atom_array;
#ifdef LOKMA_JSVALUE64
    JSString **symbol_descriptions;
#endif
    struct T2Known *t2_lookups;
    /// The size of the table less one place, in bytes: machine code takes the place of a key with it. How often an entry has come back that had found its places taken,
    /// since the table has this size or a full collection has emptied it. And what is kept beside the table (jit/t2_looks.h).
    uint32_t t2_lookup_mask, t2_crowded;
    struct T2LookState *t2_look_state;
    /// What the calls of watched functions have met (jit/t2.h). NULL as long as nobody is watched.
    struct T2Watch *t2_watch;
    /// How many bytes of machine code belong to second listings. They come back when a function goes, and then those are asked again that got none
    /// because there was no room.
    size_t t2_second_bytes;
    /// How much of it belongs to listings in which a loop of the engine stands.
    size_t t2_loop_bytes;
    bool t2_has_room_again;
    /// Runs an operation of a second listing (jit/t2_kinds.h). It is called through this pointer because a direct way from the interpreter through it back to
    /// JS_Call() changes what the compiler makes of JS_Call(): half as long again, and 25 instructions more for each call of a script from C.
    bool (*run_kind)(JSContext *ctx, struct JSStackFrame *sf, JSValue **sp, const uint8_t *kind, bool *jumps);
    /// Grows by 8 whenever something changes that a remembered answer rests on.
    uint64_t t2_changed;
    int atom_free_index; /* 0 = none */

    JSClassID js_class_id_alloc; /* counter for user defined classes */
    int class_count;    /* size of class_array */
    uint32_t prop_hash_seed; // of the property tables of shapes; 31 bits
    // of strings, Map and Set; used from any context
    uint64_t hash_key[WYHASH_KEY_WORDS];
    uint64_t shape_hash_mul[2]; // odd numbers, as secret as hash_key
    JSClass *class_array;

    struct list_head context_list; /* list of JSContext.link */
    /* list of JSGCObjectHeader.link. List of allocated GC objects (used
       by the garbage collector) */
    struct list_head gc_obj_list;
    /* list of JSGCObjectHeader.link. Used during JS_FreeValueRT() */
    struct list_head gc_zero_ref_count_list;
    struct list_head tmp_obj_list; /* used during GC */
    /// Objects that may be held by nothing but their own functions, the oldest first, see js_ask_self_held().
    struct list_head self_held;
    uint32_t self_held_count, self_held_new;
    bool asks_self_held;
    JSGCPhaseEnum gc_phase : 8;
    size_t malloc_gc_threshold;
    /// The size of the heap at which the young objects are looked at, SIZE_MAX before the first full collection.
    size_t young_threshold;
    /// How far the heap grows from one small collection to the next, see js_set_young_step().
    size_t young_step;
    /// For how many collections of everything the small step rests, and how often it has not paid in a row, see js_judge_young().
    uint8_t young_rest, young_failures;
    /// What only young garbage held, during a small collection: older objects, which it does not free by itself.
    struct list_head left_by_young;
    bool collects_young;
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    struct list_head string_list; /* list of JSString.link */
#endif
    /* stack limitation */
    uintptr_t stack_size; /* in bytes, 0 if no limit */
    uintptr_t stack_top;
    uintptr_t stack_limit; /* lower stack limit */

    JSValue current_exception;
    JSValue exception_async_context;
    /* true if inside an out of memory error, to avoid recursing */
    bool in_out_of_memory;
    /// How often JS_ThrowOutOfMemory() was called, for code that drops errors on purpose.
    uint32_t out_of_memory_count;
    /* true if inside build_backtrace, to avoid recursing */
    bool in_build_stack_trace;
    bool frees_dead_weak_values;
    struct JSWeakRefRecord *dead_weak_values;
    /* true if inside JS_FreeRuntime */
    bool in_free;

    struct JSStackFrame *current_stack_frame;

    JSInterruptHandler *interrupt_handler;
    void *interrupt_opaque;

    JSRandomBytesFunc *random_bytes; // NULL: ask the operating system
    void *random_opaque;

    JSClockFunc *realtime_clock;            // NULL: ask the operating system
    JSClockFunc *monotonic_clock;           // NULL: ask the operating system
    JSTimezoneOffsetFunc *timezone_offset;  // NULL: ask the operating system
    JSTimeZoneNameFunc *time_zone_name;
    void *clock_opaque;

    JSHostBacktraceFunc *host_backtrace;
    JSCFunction *atomics_wait_async;
    bool (*atomics_park)(void);
    void (*atomics_unpark)(void);
    bool atomics_interrupted;
    struct JSAtomicsWaiter *atomics_waiter;
    uint64_t atomics_wake_at;

    JSPromiseHook *promise_hook;
    void *promise_hook_opaque;
    // for smuggling the parent promise from js_promise_then
    // to js_promise_constructor
    JSValueLink *parent_promise;

    JSHostPromiseRejectionTracker *host_promise_rejection_tracker;
    void *host_promise_rejection_tracker_opaque;

    JSDynamicCodeHooks dynamic_code_hooks;
    void *dynamic_code_hooks_opaque;

    struct list_head job_list; /* list of JSJobEntry.link */
    /// Set for good by the first context that holds its jobs back: until then nobody asks whose queue a job belongs to.
    bool has_held_jobs;
    JSValue async_context;
    /// That of whoever runs the jobs. Borrowed, the loop of the jobs holds it.
    JSValueConst async_context_of_jobs;

    bool module_normalize_has_attr;
    union {
        JSModuleNormalizeFunc *module_normalize_func;
        JSModuleNormalizeFunc2 *module_normalize_func2;
    } normalize_u;
    bool module_loader_has_attr;
    union {
        JSModuleLoaderFunc *module_loader_func;
        JSModuleLoaderFunc2 *module_loader_func2;
    } u;
    JSModuleCheckSupportedImportAttributes *module_check_attrs;
    void *module_loader_opaque;
    JSDynamicImportFunc *dynamic_import;
    void *dynamic_import_opaque;
    int deferred_evaluations;
    JSModuleDef *importing_module;
    JSCollectionHook *collection_hook;
    JSFreeHook *free_hook;
    /// The lengths of all buffers that live: first of those whose memory the allocator of the engine holds, then of all others, shared ones too. js_count_buffer()
    /// keeps them right.
    size_t buffer_bytes[2];
    /// Whether the memory behind a function of the host is still the engine's. Null until the host has put one of its own in front of the engine's.
    bool (*holds_engine_memory)(JSReallocArrayBufferDataFunc *realloc_func, void *opaque);
    int counts_blocks;
    JSCountedScript **counted;
    int counted_count, counted_size;
    JSImportCallFunc *import_call;
    void *import_call_opaque;
    JSImportMetaFunc *import_meta;
    void *import_meta_opaque;
    /* timestamp for internal use in module evaluation */
    int64_t module_async_evaluation_next_timestamp;

    /* used to allocate, free and clone SharedArrayBuffers */
    JSSharedArrayBufferFunctions sab_funcs;

    bool can_block; /* true if Atomics.wait can block */
    uint32_t dump_flags : 24;

    /* Shape hash table */
    int shape_hash_bits;
    int shape_hash_size;
    int shape_hash_count; /* number of hashed shapes */
    JSShape **shape_hash;
    struct list_head t2_codes;
    uint32_t t2_misses;
    bool t2_uses_prototypes;
    /// The memory of the machine code, NULL before the first translated function and after the last one has died. It belongs to the runtime, which
    /// takes it along to whatever thread runs it next.
    struct T2Region *t2_region;
    /// What the second compiler keeps for this runtime (jit2/run.h), NULL before it is used.
    struct J2Runtime *j2;
    /// The most code that the region of this runtime holds, SIZE_MAX for the usual sizes, 0 for no machine code.
    size_t t2_code_size;
    /// The system has not given the memory or its rights, so this runtime stays with the interpreter.
    bool t2_native_off;
    /// Whether a way that machine code remembers hides a name of a prototype, and how often such ways were lost because a prototype has changed.
    bool t2_hides;
    uint8_t t2_hides_lost;
    /// How often js_make_all_bound() has walked over the heap, and whether functions are bound at once since.
    uint8_t bound_walks;
    bool binds_at_once;
    uint8_t t2_copies;
    /// NULL until a layout is written down for the first time, so a runtime that keeps none has no room for them.
    JSShapeHistory *shape_history;
    uint32_t kept_shape_index;
    uint32_t seen_coin;
    bool keeps_shapes;
    struct JsonMemory *json_memory;
    void (*forget_json)(JSRuntime *rt);
    void *user_opaque;
    void *libc_opaque;
    JSHostObjects host_objects;
    JSRuntimeFinalizerState *finalizers;
#ifndef NDEBUG
    /// How many counts of captured variables the frames hold.
    int64_t var_refs_held;
    /// The handler for interrupts is being asked, and since then an object has changed or a collection has run (js_ask_host).
    bool host_is_asked, host_has_changed;
#endif
    /// What a frame says about the script that runs, a JSFrameRole.
    int (*role_of_frame)(const JSWalk *walk);
    /// What was copied last because others share it, as it was behind the name that it was copied for: how many copies in a row, how many rounds in which
    /// other copies have become the same again, by how many it was shared when the first of them was copied again, and how many have left it to go on
    /// alone.
    struct JSCopiedShape {
        const JSShape *shape;
        int prop_count;
        uint8_t row, rounds;
        uint16_t sharers, left;
    } copied_shapes[64];
    /// The machine code learns the step to the name that is being added, so its shape has to be found again.
    bool learns_step;
#ifdef LOKMA_PLANS
    /// Counts what everybody takes for granted: grows whenever the layout of a prototype or of a constructor of the engine changes, or arrays are not walked
    /// or filled in the usual way any more. It says nothing about the values that lie there, and the elements of an array without holes are values.
    uint64_t surroundings;
    /// The plans of rehearsed calls (../plans), NULL before the first one.
    struct JSPlanRoom *plans;
#endif
    /// The size of the layouts that the last collection of everything has let go of although a program had learned them, see js_room_after_collection(). It is counted while `forgets` is set.
    size_t forgotten;
    bool forgets;
#ifdef LOKMA_WASM
    /// What `../wasm` remembers while it runs, NULL before the first instance.
    struct WasmState *wasm;
#ifdef LOKMA_WASM_HOSTED
    /// Makes the `WebAssembly` of a realm, for the error classes of another one. The host sets it when it makes the first,
    /// so that only what makes one reaches `../wasm`.
    int (*load_wasm)(JSContext *ctx);
#endif
#endif
    JSStartPages start_pages;
    /// Steps of built-in functions that no counter has heard of yet (js_count_steps).
    uint32_t steps_done;
#ifdef LOKMA_SHARES_NAMES
    /// The texts of the built-in names that all runtimes read, or NULL: then every name of this one is its own.
    const struct JSSharedNames *shared_names;
    /// How many compilations of source are under way.
    int compiles;
#endif
    /// Functions point into these, so all of them stay until the runtime is freed.
    JSCodeImage **images;
    int image_count, image_size;
    /// A stop was thrown and may still be on its way to the host (js_ask_again).
    bool asks_again;
    /// The function of the host that has taken a stop and finishes its work, and how many steps the script may still go for it (js_host_takes_stop).
    struct JSStackFrame *stopped_host;
    int stopped_host_steps;
    /// What is left for all such functions together, in steps or in microseconds, whichever are more, and when that was counted last.
    int stopped_hosts_left;
    uint64_t stopped_hosts_time;
    /// JS_RunGC() was asked for while something was being freed. The next object that is made collects.
    bool collection_waits;
    /// How many symbols are keys of weak maps (JSKeySymbol), and how many collections there were.
    size_t key_symbol_count;
    uint64_t collections;
};

typedef struct JSStackFrame {
    struct JSStackFrame *prev_frame; /* NULL if first stack frame */
    JSValue cur_func; /* current function, JS_UNDEFINED if the frame is detached */
    JSValue *arg_buf; /* arguments */
    JSValue *var_buf; /* variables */
    /// Its captured arguments and variables, NULL until a closure takes one. The frame holds one count of each until it ends or
    /// leaves the block of the variable, so the next closure finds it. Not in a coroutine, which its captured variables keep alive.
    struct JSVarRef **var_refs;
    uint8_t *cur_pc; /* only used in bytecode functions : PC of the
                        instruction after the call */
    uint16_t var_ref_count; /* number of var refs */
    uint32_t arg_count;
    bool is_strict_mode;
    bool is_constructor; /* true if invoked as a constructor (new) */
    /* only used in generators. Current stack pointer value. NULL if
       the function is running. */
    JSValue *cur_sp;
    // GC object that owns the frame of a generator or async function, else NULL
    struct JSGCObjectHeader *cur_gc_obj;
    struct JSVarRef **closure_refs;
    JSValueConst t2_this;
    JSValueConst t2_new_target;
    JSValueConst *t2_argv;
    JSContext *t2_caller;
    /// The machine code that the frame was entered with. `cur_pc` lies in the listing that this code was made from. NULL as long as only the
    /// interpreter has run the frame: then it is the listing of the function.
    struct T2Code *t2_code;
    int t2_argc;
    uint8_t t2_status;
} JSStackFrame;

typedef enum {
    JS_GC_OBJ_TYPE_JS_OBJECT,
    JS_GC_OBJ_TYPE_FUNCTION_BYTECODE,
    JS_GC_OBJ_TYPE_SHAPE,
    JS_GC_OBJ_TYPE_VAR_REF,
    JS_GC_OBJ_TYPE_ASYNC_FUNCTION,
    JS_GC_OBJ_TYPE_JS_CONTEXT,
    JS_GC_OBJ_TYPE_KEY_SYMBOL,
} JSGCObjectTypeEnum;

/* header for GC objects. GC objects are C data structures with a
   reference count that can reference other GC objects. JS Objects are
   a particular type of GC object. */
struct JSGCObjectHeader {
    // ref_count, gc_obj_type and mark are in the JSMallocBlockHeader
    struct list_head link;
};

typedef struct JSVarRef {
    JSGCObjectHeader header; /* {link}; must come first so &p->header == p */
    uint8_t is_detached;
    uint8_t is_lexical; /* only used with global variables */
    uint8_t is_const; /* only used with global variables */
    // true if the var_ref holds a reference to the generator or async function
    // that owns stack_frame. Generators set cur_gc_obj on the first resume;
    // async_func_set_gc_obj() takes care of var_refs created before that.
    uint8_t is_coro;
    JSValue *pvalue; /* pointer to the value, either on the stack or
                        to 'value' */
    union {
        JSValue value; /* used when is_detached = true */
        struct {
            uint16_t var_ref_idx; /* index in JSStackFrame.var_refs[] */
            JSStackFrame *stack_frame;
        }; /* used when is_detached = false */
    };
} JSVarRef;

// ref_count, gc_obj_type and mark are in the JSMallocBlockHeader before |p|
static inline JSMallocBlockHeader *js_rc(const void *p) {
    return (JSMallocBlockHeader *)((uint8_t *)(uintptr_t)p - offsetof(JSMallocBlockHeader, user_data));
}
#define JS_REF_COUNT(p) (js_rc(p)->ref_count)
#define JS_GC_TYPE(p)   (js_rc(p)->gc_obj_type)
/// Values without a tag (LOKMA_JSVALUE64) ask the cell itself. Behind every birth of something that a value can point to and that no list of the collector holds.
#ifdef LOKMA_JSVALUE64
_Static_assert(!(offsetof(JSMallocBlockHeader, user_data) - 8), "js_cell_tag() looks at the byte behind block_size_idx");
_Static_assert(-1 - JS_GC_OBJ_TYPE_JS_OBJECT == JS_TAG_OBJECT && -1 - JS_GC_OBJ_TYPE_FUNCTION_BYTECODE == JS_TAG_FUNCTION_BYTECODE, "the kinds of the collector are the kinds of values");
_Static_assert(JS_GC_OBJ_TYPE_ASYNC_FUNCTION == JS_CELL_KIND_OF_COROUTINE, "as js_cell_tag() has it");
#define JS_CELL_KIND(p, tag) ((void)(js_rc(p)->gc_obj_type = -1 - (tag)))
/// What JS_CallInternal() gets in place of a function when a frame goes on: an address in the middle of a cell. The two lowest bits keep it from being taken for one.
#define JS_VALUE_OF_FRAME(p) (JSValue_fromCell(p) | 3)
#define JS_VALUE_GET_FRAME(v) ((void *)(uintptr_t)((v) & ~UINT64_C(3)))
#ifdef LOKMA_JIT
#error "the compilers of today know values of 16 bytes only"
#endif
#else
#define JS_VALUE_OF_FRAME(p) JS_MKPTR(JS_TAG_INT, p)
#define JS_VALUE_GET_FRAME(v) JS_VALUE_GET_PTR(v)
#define JS_CELL_KIND(p, tag) ((void)0)
#endif
#define JS_GC_MARK(p)   (js_rc(p)->mark)
#define JS_GC_AGE(p)    (js_rc(p)->gc_age)
#define JS_GC_IN_SET(p) (js_rc(p)->gc_in_set)
#define JS_GC_OLD       2
/// The heap grows by this much from one small collection to the next. A test build sets it to a few kilobytes.
#ifndef JS_YOUNG_STEP
#define JS_YOUNG_STEP   ((size_t)1 << 20)
#endif
/// The smallest step of a small heap.
#define JS_YOUNG_LEAST_STEP ((size_t)128 << 10)

// With QJS_ENABLE_REF_COUNT_SATURATION, counts that reach INT_MAX stay there.
#ifdef QJS_ENABLE_REF_COUNT_SATURATION
#define JS_REF_COUNT_INC(p) (JS_REF_COUNT(p) += (JS_REF_COUNT(p) != INT_MAX))
#define JS_REF_COUNT_DEC(p) (JS_REF_COUNT(p) -= (JS_REF_COUNT(p) != INT_MAX))
#else
#define JS_REF_COUNT_INC(p) (++JS_REF_COUNT(p))
#define JS_REF_COUNT_DEC(p) (--JS_REF_COUNT(p))
#endif

/* bigint */
typedef int32_t js_slimb_t;
typedef uint32_t js_limb_t;
typedef int64_t js_sdlimb_t;
typedef uint64_t js_dlimb_t;

#define JS_LIMB_DIGITS 9

/* Must match the size of short_big_int in JSValueUnion */
#define JS_LIMB_BITS 32
#define JS_SHORT_BIG_INT_BITS JS_LIMB_BITS
#define JS_BIGINT_MAX_SIZE ((1024 * 1024) / JS_LIMB_BITS) /* in limbs */
#define JS_SHORT_BIG_INT_MIN INT32_MIN
#define JS_SHORT_BIG_INT_MAX INT32_MAX


typedef struct JSBigInt {
    uint32_t len; /* number of limbs, >= 1 */
    js_limb_t tab[]; /* two's complement representation, always
                        normalized so that 'len' is the minimum
                        possible length >= 1 */
} JSBigInt;

/* this bigint structure can hold a 64 bit integer */
typedef struct {
#ifndef LOKMA_CORE
    js_limb_t big_int_buf[sizeof(JSBigInt) / sizeof(js_limb_t)]; /* for JSBigInt */
#else
    _Alignas(8) js_limb_t big_int_buf[sizeof(JSBigInt) / sizeof(js_limb_t)];
#endif
    /* must come just after */
    js_limb_t tab[(64 + JS_LIMB_BITS - 1) / JS_LIMB_BITS];
} JSBigIntBuf;

typedef enum {
    JS_AUTOINIT_ID_PROTOTYPE,
    JS_AUTOINIT_ID_MODULE_NS,
    JS_AUTOINIT_ID_PROP,
    JS_AUTOINIT_ID_BYTECODE,
    JS_AUTOINIT_ID_HOST,
    /// `opaque` is a function, counted: the value is this function bound to the object that the property lies in. There is no realm beside it.
    JS_AUTOINIT_ID_BOUND,
#ifdef LOKMA_WASM
    JS_AUTOINIT_ID_WASM,
#endif
} JSAutoInitIDEnum;

typedef int JSHostAutoInitFunc(JSContext *ctx, JSValueConst obj, JSAtom atom);
/// An import of `importer` has been bound to an export of `m` that nobody has read. -1 with an exception fails the linking.
/// 1 makes the linking fail once all imports of `importer` have been reported: the host reads and links again.
typedef int JSHostReadImportFunc(JSContext *ctx, JSModuleDef *m, int export_index, JSModuleDef *importer);

enum {
    JS_BUILTIN_ARRAY_FROMASYNC = 1,
    JS_BUILTIN_ITERATOR_ZIP,
    JS_BUILTIN_ITERATOR_ZIP_KEYED,
};

/* must be large enough to have a negligible runtime cost and small
   enough to call the interrupt callback often. */
#ifndef JS_INTERRUPT_COUNTER_INIT
#define JS_INTERRUPT_COUNTER_INIT 10000
#endif
/// Whoever wants a stop at the next place that counts sets the counter to this. A watched run keeps it near zero for reasons of its own.
#define JS_INTERRUPT_NOW (INT32_MIN / 2)
/// js_count_steps() sets the counter to this when it has enough of them. Nobody wants a stop for that, but somebody has to be asked, also in a watched run.
#define JS_INTERRUPT_STEPS (-2 * JS_INTERRUPT_COUNTER_INIT)

struct JSContext {
    JSGCObjectHeader header; /* must come first */
    JSRuntime *rt;
    struct list_head link;

    uint16_t binary_object_count;
    uint32_t binary_object_size : 31;

    /* true if the array prototype is "normal":
       - no small index properties which are get/set or non writable
       - its prototype is Object.prototype
       - Object.prototype has no small index properties which are get/set or non writable
       - the prototype of Object.prototype is null (always true as it is immutable)
    */
    uint8_t std_array_prototype : 1;
    uint8_t std_array_iterator : 1;
    /// Nobody has written to `Promise.prototype.then` or given `Object.prototype` a `then`.
    uint8_t std_promise_then : 1;
    /// Nobody has written to `Promise.prototype.constructor` or `Promise[Symbol.species]`.
    uint8_t std_promise_species : 1;
    /// Nobody has written to `Promise.resolve`.
    uint8_t std_promise_resolve : 1;
    uint8_t holds_jobs : 1;
    /// A `require` is evaluating: a module with a top-level `await` that nothing reaches finishes at once.
    uint8_t evaluates_required : 1;

    JSShape *array_shape;   /* initial shape for Array objects */
    JSShape *arguments_shape;  /* shape for arguments objects */
    JSShape *mapped_arguments_shape;  /* shape for mapped arguments objects */
    JSShape *regexp_shape;  /* shape for regexp objects */
    JSShape *regexp_result_shape;  /* shape for regexp result objects */

    JSValue *class_proto;
    JSValue function_proto;
    JSValue function_ctor;
    JSValue array_ctor;
    JSValue regexp_ctor;
    JSValue legacy_input;
    JSValue legacy_bytecode;
    JSValue legacy_assigned_input;
    int legacy_start;
    bool legacy_multiline;
    JSValue promise_ctor;
    JSValue native_error_proto[JS_NATIVE_ERROR_COUNT];
    JSValue error_ctor;
    JSValue error_back_trace;
    JSValue error_prepare_stack;
    JSValue error_stack_trace_limit;
    JSValue iterator_ctor;
    JSValue iterator_ctor_getset;
    JSValue iterator_proto;
    JSValue async_iterator_proto;
    JSValue array_proto_values;
    JSValue throw_type_error;
    JSValue eval_obj;

    JSValue global_obj; /* global object */
    JSValue global_var_obj; /* contains the global let/const definitions */

    int64_t monotonic_origin; // for performance.now()

    uint64_t random_state;

    /* when the counter reaches zero, JSRutime.interrupt_handler is called */
    int interrupt_counter;

    struct list_head loaded_modules; /* list of JSModuleDef.link */
    struct list_head held_jobs;

    /* if NULL, RegExp compilation is not supported */
    JSValue (*compile_regexp)(JSContext *ctx, JSValueConst pattern,
                              JSValueConst flags);
    /* if NULL, eval is not supported */
    JSValue (*eval_internal)(JSContext *ctx, JSValueConst this_obj,
                             const char *input, size_t input_len,
                             const char *filename, int line, int flags, int scope_idx);
    void *user_opaque;
    double date_now;
    bool has_date_now;
    JSValue array_iterator_next;
    JSShape *object_shape;
    JSShape *function_shape;
    JSShape *regexp_proto_shape;
    uint8_t regexp_places[11];
    uint8_t regexp_looks;
    /// What promises that no script has a class of its own for are born with. Made with the first one.
    JSShape *promise_shape;
#ifdef LOKMA_WASM
    /// The object `WebAssembly` of this realm has been made, with everything in it.
    bool has_wasm;
    /// The host does not let scripts of this realm make code (JS_SetWasmCodeGeneration).
    bool wasm_is_forbidden;
#endif
#ifdef LOKMA_JIT
    /// The layouts of the literals that the second compiler has compiled (jit2/names.h), NULL before the first one.
    struct J2Kept *j2_kept;
#endif
};

typedef union JSFloat64Union {
    double d;
    uint64_t u64;
    uint32_t u32[2];
} JSFloat64Union;

typedef enum {
    JS_WEAK_REF_KIND_MAP,
    JS_WEAK_REF_KIND_WEAK_REF,
    JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY,
    JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_TOKEN,
    JS_WEAK_REF_KIND_HOST,
    JS_WEAK_REF_KIND_KEY_SYMBOL,
} JSWeakRefKindEnum;

/// One of the weak references of an object or a symbol, in the list that begins at its `first_weak_ref`. It lies in whoever refers, and leaves the list
/// without a search (js_take_weak_ref): a script can make as many references to one object as it likes.
typedef struct JSWeakRefRecord {
    JSWeakRefKindEnum kind;
    struct JSWeakRefRecord *next_weak_ref;
    /// The pointer in the list that points here, of the one before or `first_weak_ref`.
    struct JSWeakRefRecord **weak_link;
    union {
        struct JSMapRecord *map_record;
        struct JSWeakRefData *weak_ref_data;
        struct JSFinRecEntry *fin_rec_entry;
        /// JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_TOKEN: the record lies in it.
        struct JSFinRecToken *fin_rec_token;
        /// JS_WEAK_REF_KIND_HOST: the record is memory of the host, in the list of its target exactly while this is true. The death
        /// of the target makes it false, or the host does with js_unwatch_target().
        bool *is_watching;
    } u;
} JSWeakRefRecord;

typedef struct JSMapRecord {
    uint32_t ref_count : 31; /* used during enumeration to avoid freeing the record */
    uint32_t empty : 1; /* true if the record is deleted */
    uint32_t hash; // of the key, see map_hash_key()
    struct JSMapState *map;
    struct list_head link;
    struct JSMapRecord *hash_next; // in the bucket of the hash table
    /// In a weak map the key is held by nobody, see js_weak_key_set().
    WriteBarrier key;
    WriteBarrier value;
} JSMapRecord;

/// The record of a weak map or set.
typedef struct JSWeakMapRecord {
    JSMapRecord record;
    JSWeakRefRecord weak;
} JSWeakMapRecord;

static inline JSWeakRefRecord *js_weak_ref_of(JSMapRecord *mr)
{
    return &container_of(mr, JSWeakMapRecord, record)->weak;
}

/// Stands for a symbol among the objects of the collector exactly while the symbol is a key of weak maps or sets, because the values that they
/// have for it can hold it. A symbol itself is a text in the table of names and refers to nothing else. Its `weak` is the first in the list of the
/// symbol. The count of this block is a copy of the count of the symbol, taken in each collection when the first who holds the symbol is met.
typedef struct JSKeySymbol {
    JSGCObjectHeader header;
    JSWeakRefRecord weak;
    JSString *symbol;
    size_t entries;
    /// The number of the collection that the copy is from.
    uint64_t counted_in;
} JSKeySymbol;

typedef struct JSMapState {
    bool is_weak; /* true if WeakSet/WeakMap */
    struct list_head records; /* list of JSMapRecord.link */
    uint32_t record_count;
    JSMapRecord **hash_table;
    uint32_t hash_size; /* must be a power of two */
    uint32_t record_count_threshold; /* count at which a hash table
                                        resize is needed */
} JSMapState;

enum
{
    JS_TO_STRING_IS_PROPERTY_KEY = 1 << 0,
    JS_TO_STRING_NO_SIDE_EFFECTS = 1 << 1,
};

enum {
    JS_ATOM_TYPE_STRING = 1,
    JS_ATOM_TYPE_GLOBAL_SYMBOL,
    JS_ATOM_TYPE_SYMBOL,
    JS_ATOM_TYPE_PRIVATE,
};

enum {
    JS_ATOM_HASH_SYMBOL,
    JS_ATOM_HASH_PRIVATE,
};

typedef enum {
    JS_ATOM_KIND_STRING,
    JS_ATOM_KIND_SYMBOL,
    JS_ATOM_KIND_PRIVATE,
} JSAtomKindEnum;

typedef enum {
    JS_STRING_KIND_NORMAL,
    JS_STRING_KIND_SLICE,
    JS_STRING_KIND_INDIRECT,
    JS_STRING_KIND_EXTERNAL,
} JSStringKind;

#define JS_ATOM_HASH_MASK  ((1 << 28) - 1)

struct JSString {
    uint32_t len : 31;
    uint32_t is_wide_char : 1; /* 0 = 8 bits, 1 = 16 bits characters */
    /* for JS_ATOM_TYPE_SYMBOL: hash = 0, atom_type = 3,
       for JS_ATOM_TYPE_PRIVATE: hash = 1, atom_type = 3
       XXX: could change encoding to have one more bit in hash */
    uint32_t hash : 28;
    uint32_t kind : 2;
    uint32_t atom_type : 2; /* != 0 if atom, JS_ATOM_TYPE_x */
    uint32_t hash_next; /* atom_index for JS_ATOM_TYPE_SYMBOL */
    union {
        JSWeakRefRecord *first_weak_ref;
#ifdef LOKMA_JSVALUE64
        JSString *registry_key;
#endif
    };
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    struct list_head link; /* string list */
#endif
};

typedef struct JSStringExternal {
    void *characters;
    void (*release)(JSRuntime *rt, void *characters, void *opaque);
    void *opaque;
} JSStringExternal;

typedef struct JSStringSlice {
    JSString *parent;
    uint32_t start; // in bytes, not characters
} JSStringSlice;

struct JSStringRope {
    uint32_t len;
    uint8_t is_wide_char; /* 0 = 8 bits, 1 = 16 bits characters */
    uint8_t depth;        /* max depth of the rope tree */
    JSValue left;
    JSValue right;        /* might be the empty string */
};

static inline void *strv(JSString *p)
{
    JSStringSlice *slice;
    void **indirect;

    switch (p->kind) {
    case JS_STRING_KIND_NORMAL:
        return (void *)&p[1];
    case JS_STRING_KIND_SLICE:
        slice = (void *)&p[1];
        return (char *)&slice->parent[1] + slice->start;
    case JS_STRING_KIND_INDIRECT:
    case JS_STRING_KIND_EXTERNAL:
        indirect = (void *)&p[1];
        return *indirect;
    }
    abort();
    return NULL;
}

static inline uint8_t *str8(JSString *p)
{
    return strv(p);
}

static inline uint16_t *str16(JSString *p)
{
    return strv(p);
}

typedef enum {
    JS_CLOSURE_LOCAL, /* 'var_idx' is the index of a local variable in the parent function */
    JS_CLOSURE_ARG, /* 'var_idx' is the index of an argument variable in the parent function */
    JS_CLOSURE_REF, /* 'var_idx' is the index of a closure variable in the parent function */
    JS_CLOSURE_GLOBAL_REF, /* 'var_idx' is the index of a closure variable in the parent
                              function referencing a global variable */
    JS_CLOSURE_GLOBAL_DECL, /* global variable declaration (eval code only) */
    JS_CLOSURE_GLOBAL, /* global variable (eval code only) */
    JS_CLOSURE_MODULE_DECL, /* definition of a module variable (eval code only) */
    JS_CLOSURE_MODULE_IMPORT, /* definition of a module import (eval code only) */
} JSClosureTypeEnum;

typedef struct JSClosureVar {
    uint8_t closure_type : 3; /* see JSClosureTypeEnum */
    uint8_t is_lexical : 1; /* lexical variable */
    uint8_t is_const : 1; /* const variable (is_lexical = 1 if is_const = 1) */
    uint8_t var_kind : 4; /* see JSVarKindEnum */
    /* 7 bits available */
    uint16_t var_idx; /* JS_CLOSURE_LOCAL/JS_CLOSURE_ARG: index to a normal variable of the
                    parent function. otherwise: index to a closure
                    variable of the parent function */
    JSAtom var_name;
} JSClosureVar;

#define ARG_SCOPE_INDEX 1
#define ARG_SCOPE_END (-2)

// decode the scope operand of OP_eval and OP_apply_eval
static inline int eval_scope_operand_decode(int operand)
{
    return operand == 0xFFFF ? ARG_SCOPE_END : operand - 1;
}

typedef struct JSVarScope {
    int parent;  /* index into fd->scopes of the enclosing scope */
    int first;   /* index into fd->vars of the last variable in this scope */
    uint8_t has_using : 1; /* scope has using declarations */
    uint8_t is_await_using : 1; /* scope has await using declarations */
    /// The scope holds the names of `catch ({ name })`.
    uint8_t is_catch_pattern : 1;
    /// Whether a loop of the same function is around it, so that it can be entered again.
    uint8_t in_loop : 1;
    int using_label_catch; /* label for catch handler (-1 if none) */
    int using_label_end;   /* label for end of disposal block (-1 if none) */
#ifdef LOKMA_REGISTERS
    /// The scope is a `try` with a `finally`: the label of that block, and the place of its mark.
    int using_label_finally, using_mark;
    /// Lent by whoever reads the statements of the scope. The first `using` puts it on the list, NULL where none may stand.
    struct BlockEnv *using_entry;
#endif
} JSVarScope;

typedef enum {
    /* XXX: add more variable kinds here instead of using bit fields */
    JS_VAR_NORMAL,
    JS_VAR_FUNCTION_DECL, /* lexical var with function declaration */
    JS_VAR_NEW_FUNCTION_DECL, /* lexical var with async/generator
                                 function declaration */
    JS_VAR_CATCH,
    JS_VAR_FUNCTION_NAME, /* function expression name */
    JS_VAR_PRIVATE_FIELD,
    JS_VAR_PRIVATE_METHOD,
    JS_VAR_PRIVATE_GETTER,
    JS_VAR_PRIVATE_SETTER, /* must come after JS_VAR_PRIVATE_GETTER */
    JS_VAR_PRIVATE_GETTER_SETTER, /* must come after JS_VAR_PRIVATE_SETTER */
    JS_VAR_USING, /* using declaration variable */
    JS_VAR_USING_METHOD, /* hidden local holding the cached dispose method
                            for the preceding JS_VAR_USING var (always
                            allocated immediately after it). */
#ifdef LOKMA_REGISTERS
    /// Whether an `await using` was reached. Lies behind the JS_VAR_USING_METHOD.
    JS_VAR_USING_REACHED,
#endif
} JSVarKindEnum;

/* XXX: could use a different structure in bytecode functions to save
   memory */
typedef struct JSVarDef {
    JSAtom var_name;
    /* index into fd->scopes of this variable lexical scope */
    int scope_level;
    /* during compilation:
        - if scope_level = 0: scope in which the variable is defined
        - if scope_level != 0: index into fd->vars of the next
          variable in the same or enclosing lexical scope
       in a bytecode function:
       index into fd->vars of the next
       variable in the same or enclosing lexical scope
    */
    int scope_next;
    uint8_t is_const : 1;
    uint8_t is_lexical : 1;
    uint8_t is_captured : 1;
    uint8_t is_static_private : 1; /* only used during private class field parsing */
    uint8_t var_kind : 4; /* see JSVarKindEnum */
    /* if is_captured = true, provides the index of the corresponding
       JSVarRef on stack */
    uint16_t var_ref_idx;
    /* only used during compilation: function pool index for lexical
       variables with var_kind =
       JS_VAR_FUNCTION_DECL/JS_VAR_NEW_FUNCTION_DECL or scope level of
       the definition of the 'var' variables (they have scope_level =
       0) */
    int func_pool_idx; /* only used during compilation : index in
                          the constant pool for hoisted function
                          definition */
} JSVarDef;

/* for the encoding of the pc2line table */
#define PC2LINE_BASE     (-1)
#define PC2LINE_RANGE    5
#define PC2LINE_OP_FIRST 1
#define PC2LINE_DIFF_PC_MAX ((255 - PC2LINE_OP_FIRST) / PC2LINE_RANGE)

typedef enum JSFunctionKindEnum {
    JS_FUNC_NORMAL = 0,
    JS_FUNC_GENERATOR = (1 << 0),
    JS_FUNC_ASYNC = (1 << 1),
    JS_FUNC_ASYNC_GENERATOR = (JS_FUNC_GENERATOR | JS_FUNC_ASYNC),
} JSFunctionKindEnum;

/// A frame may run code of a script. It may have left: it only waits for the call whose value it returns. Or it runs code of the host, which has no file.
typedef enum JSFrameRole {
    JS_FRAME_OF_SCRIPT,
    JS_FRAME_HAS_LEFT,
    JS_FRAME_OF_HOST,
} JSFrameRole;

/// For JS_EvalInternal(): the code is the text that a script gave to `eval` or `Function`, so it belongs to the script that runs.
#define JS_EVAL_FLAG_OF_SCRIPT (1 << 8)

#define JS_EVAL_BITS(join) (JS_EVAL_TYPE_MASK join JS_EVAL_FLAG_STRICT join JS_EVAL_FLAG_COMPLETION join JS_EVAL_FLAG_COMPILE_ONLY \
    join JS_EVAL_FLAG_BACKTRACE_BARRIER join JS_EVAL_FLAG_ASYNC join JS_EVAL_FLAG_OF_SCRIPT join JS_EVAL_FLAG_COLUMNS_AT_CALLEE_END)
_Static_assert(JS_EVAL_BITS(+) == JS_EVAL_BITS(|), "two JS_EVAL_ flags share a bit");
#undef JS_EVAL_BITS

typedef struct JSSourceText {
    int ref_count;
    int len;
    /// For the code of `eval` and `new Function` the script or module that made it, else JS_ATOM_NULL.
    JSAtom script;
    /// Behind this head, or in an image that the runtime holds.
    const char *buf;
} JSSourceText;

static bool js_text_is_own(const JSSourceText *text)
{
    return text->buf == (const char *)(text + 1);
}

/// The bytes lie in pages that nobody can write. Nothing in it belongs to a runtime, and `uses` is all that changes.
struct JSCodeImage {
    uint32_t uses; /// One for the host, and one for each runtime that has read it.
    size_t size;
    const uint8_t *bytes;
    /// Where each name lies in the bytes, and where the code begins behind them. NULL if the bytes are wrong or have a symbol among the names:
    /// then every runtime reads all of it at once.
    const uint32_t *names;
    uint32_t name_count, begin;
};

typedef struct JSFunctionBytecode {
    JSGCObjectHeader header; /* must come first */
    uint8_t is_strict_mode : 1;
    uint8_t has_prototype : 1; /* true if a prototype field is necessary */
    uint8_t has_simple_parameter_list : 1;
    uint8_t is_derived_class_constructor : 1;
    /* true if home_object needs to be initialized */
    uint8_t need_home_object : 1;
    uint8_t func_kind : 2;
    uint8_t new_target_allowed : 1;
    uint8_t super_call_allowed : 1;
    uint8_t super_allowed : 1;
    uint8_t arguments_allowed : 1;
    uint8_t backtrace_barrier : 1; /* stop backtrace on this function */
    uint8_t read_only_bytecode : 1; // byte_code_buf points into caller's buffer
    uint8_t is_builtin : 1;
    uint8_t has_place : 1; /// The text is `source_len` characters of `program` from `source_pos` on, and there is no `source`.
    /// The bound functions of this one are wanted, so no property waits for one any more (js_count_asked).
    uint8_t is_bound_at_once : 1;
    /// How many properties were left waiting for one, and how many of these somebody has asked for.
    uint8_t bound_left, bound_asked;
    int source_pos;
    uint8_t *byte_code_buf; /* (self pointer) */
    int byte_code_len;
    JSAtom func_name;
    JSVarDef *vardefs; /* arguments + local variables (arg_count + var_count) (self pointer) */
    JSClosureVar *closure_var; /* list of variables in the closure (self pointer) */
    uint16_t arg_count;
    uint16_t var_count;
    uint16_t defined_arg_count; /* for length function property */
    uint16_t stack_size; /* maximum stack size */
    uint16_t var_ref_count; /* number of local variable references */
    uint16_t closure_var_count;
    int cpool_count;
    JSContext *realm; /* function realm */
    union {
        JSValue *cpool; /* constant pool (self pointer) */
        const uint8_t *unread; /// The body in the image, as long as js_is_unread().
    };
    JSAtom filename;
    int line_num;
    int col_num;
    int source_len;
    uint32_t pc2line_bytes : 31; /// Read with js_pc2line_len().
    /// The runtime holds an image, and `pc2line_buf` lies in it. The body is a block of its own that begins at `cpool`.
    uint32_t in_image : 1;
    /// At most JS_MOST_RANGES. An error behind them names no operand.
    uint32_t ranges_len : 24;
    /// How often a property was there already and the machine code did not know the step to the layout in which it waits (t2_count_unknown).
    uint32_t bound_unknown : 8;
    const uint8_t *pc2line_buf;
    const char *source;
    union {
        JSSourceText *text;
        JSString *program; /// The text of the file, from the host. Only with `has_place`.
    };
    /// What a call runs.
    struct T2Code *t2;
    /// The machine code of this very listing, for a frame that stands in the middle of it.
    struct T2Code *t2_own;
    uint32_t t2_calls;
    uint32_t t2_loops;
    /// Another listing of the same function, which calls run from some time on. It belongs to this one.
    struct JSFunctionBytecode *second;
    /// Only a second listing has parts. Its names, variables, constants and its text are those of the first one and are not counted.
    struct JSParts *parts;
#ifdef LOKMA_PLANS
    /// The plans of its calls. They belong to it.
    struct JSPlans *plans;
    uint32_t plan_calls;
#endif
} JSFunctionBytecode;

static inline int js_pc2line_len(const JSFunctionBytecode *b)
{
    return b->pc2line_bytes;
}

/// The listing of a function of an image that nobody has called yet. Its only instruction reads the body and goes on at the first one of that.
/// Until then the function has no constants, `vardefs` and `closure_var` are NULL, and `closure_var_count` is right.
static const uint8_t js_unread_listing[] = { 0 };

static inline bool js_is_unread(const JSFunctionBytecode *b)
{
    return b->byte_code_buf == js_unread_listing;
}

/// Nothing changes if it throws. Runs no script.
static int js_read_body(JSFunctionBytecode *b);

/// One function of a second listing. Part 0 is the function that the listing belongs to. The others stand in place of a call and run in its frame.
/// Places are entries of the stack, counted from its start.
typedef struct JSPart {
    /// The first listing of the function. NULL for a function of the engine whose loop stands in the listing.
    JSFunctionBytecode *code;
    /// The last byte of the call in the first listing of `parent`.
    uint32_t call_at;
    /// Where the part begins in the second listing.
    uint32_t start;
    /// The result goes where `this` or the function lies. Arguments lie behind the function, then come the variables, then the values of the part.
    uint16_t result_at, function_at, variables_at, stack_at;
    /// How deep the stack of the frame gets at most while the part runs, without the parts inside of it.
    uint16_t most;
    /// How often the part runs in sixteen runs of the function that the listing belongs to.
    uint16_t often;
    uint16_t argc;
    uint8_t parent;
    bool is_method;
    /// Which loop, for the function of the engine and for its callback. That one has no function object, the place for it is `undefined`.
    uint8_t loop;
} JSPart;

/// The bytes of a second listing from `start` on, up to the next range, come from those from `from` on in the first listing of `part`, but from none
/// behind the one at the distance `last`: an instruction that has become longer has a range of its own.
typedef struct JSPartRange {
    uint32_t start, from;
    uint16_t last;
    uint8_t part;
} JSPartRange;

typedef struct JSParts {
    int count, range_count;
    JSPartRange *ranges;
    JSPart list[];
} JSParts;

/// What the parts of a listing take, beside the listing itself. A listing without parts is one that a function was compiled to.
static inline size_t js_parts_size(const JSParts *parts)
{
    return parts ? sizeof(*parts) + parts->count * sizeof(*parts->list) + parts->range_count * sizeof(*parts->ranges) : 0;
}

/// Which part the byte at `at` of a second listing belongs to. `position` is the byte of its first listing that it comes from.
static int js_part_of(const JSParts *parts, uint32_t at, uint32_t *position)
{
    int low = 0, high = parts->range_count - 1;
    while (low < high) {
        int middle = (low + high + 1) / 2;
        if (parts->ranges[middle].start <= at)
            low = middle;
        else
            high = middle - 1;
    }
    const JSPartRange *range = &parts->ranges[low];
    *position = range->from + min_uint32(at - range->start, range->last);
    return range->part;
}

#ifndef NDEBUG
/// What a debug build puts into `cur_pc` when a part has ended. Whoever runs something of the script, or asks who is running, first says where the frame is, so nobody finds this there.
static const uint8_t js_nowhere[1] = { 0 };
#endif

/// An error is on its way out of a second listing, and `depth` entries of the stack are left. A part whose function is not among them any more has ended.
/// Gives the place that says so: that of `pc` if its part is still there, otherwise the one behind the call in the part around it. In front of each part stands the
/// question for it, and that comes from the call.
static no_inline __attribute__((cold)) uint8_t *js_pc_at_depth(const JSFunctionBytecode *listing, uint8_t *pc, int depth)
{
    const JSParts *parts = listing->parts;
    uint32_t position;
    int number = pc ? js_part_of(parts, pc - listing->byte_code_buf - 1, &position) : 0;
    if (!number || parts->list[number].function_at < depth)
        return pc;
    for (; number && parts->list[number].function_at >= depth; number = parts->list[number].parent)
        position = parts->list[number].call_at;
    for (int i = 0; i < parts->range_count; i++) {
        const JSPartRange *range = &parts->ranges[i];
        uint32_t end = i + 1 < parts->range_count ? range[1].start : listing->byte_code_len, ahead = position - range->from;
        if (range->part == number && position >= range->from && ahead <= range->last && ahead < end - range->start)
            return listing->byte_code_buf + range->start + ahead + 1;
    }
    assert(!"a part without a question in front of it");
    return pc;
}

typedef struct JSBoundFunction {
    WriteBarrier func_obj;
    WriteBarrier this_val;
    int argc;
    WriteBarrier argv[];
} JSBoundFunction;

typedef enum JSIteratorKindEnum {
    JS_ITERATOR_KIND_KEY,
    JS_ITERATOR_KIND_VALUE,
    JS_ITERATOR_KIND_KEY_AND_VALUE,
} JSIteratorKindEnum;

typedef enum JSIteratorHelperKindEnum {
    JS_ITERATOR_HELPER_KIND_CHUNKS,
    JS_ITERATOR_HELPER_KIND_DROP,
    JS_ITERATOR_HELPER_KIND_EVERY,
    JS_ITERATOR_HELPER_KIND_FILTER,
    JS_ITERATOR_HELPER_KIND_FIND,
    JS_ITERATOR_HELPER_KIND_FLAT_MAP,
    JS_ITERATOR_HELPER_KIND_FOR_EACH,
    JS_ITERATOR_HELPER_KIND_MAP,
    JS_ITERATOR_HELPER_KIND_SOME,
    JS_ITERATOR_HELPER_KIND_TAKE,
    JS_ITERATOR_HELPER_KIND_WINDOWS,
} JSIteratorHelperKindEnum;

typedef struct JSForInIterator {
    JSValue obj;
    bool is_array;
    uint32_t array_length;
    uint32_t idx;
    /// The second compiler makes no list of the names if the layout of the object is one (jit2/names.h): then this is the layout with which the walk began, counted, and
    /// the object of the walk has no properties. `names` are those of the layout, `count` says how many there are. Otherwise `walked` is NULL and the other two say nothing.
    uint32_t count;
    JSShape *walked;
    const struct JSShapeProperty *names;
} JSForInIterator;

typedef struct JSRegExp {
    JSString *pattern;
    JSString *bytecode; /* also contains the flags */
} JSRegExp;

typedef struct JSProxyData {
    WriteBarrier target;
    WriteBarrier handler;
    uint8_t is_func;
    uint8_t is_revoked;
} JSProxyData;

typedef struct JSArrayBuffer {
    int byte_length; /* 0 if detached */
    int max_byte_length; /* -1 if not resizable; >= byte_length otherwise */
    uint8_t detached;
    uint8_t immutable;
    uint8_t shared; /* if shared, the array buffer cannot be detached */
    /// Whether the memory comes from somewhere else than the allocator of the engine.
    bool is_foreign;
    uint8_t *data; /* NULL if detached */
    uint32_t pin_count;
    struct list_head array_list;
    void *opaque;
    JSReallocArrayBufferDataFunc *realloc_func;
#ifdef LOKMA_WASM
    /// The memory of WebAssembly that it shows, or has shown before it was detached. NULL for every other buffer.
    struct WasmMemory *wasm_memory;
#endif
} JSArrayBuffer;

typedef struct JSTypedArray {
    struct list_head link; /* link to arraybuffer */
    JSObject *obj; /* back pointer to the TypedArray/DataView object */
    JSObject *buffer; /* based array buffer */
    uint32_t offset; /* byte offset in the array buffer */
    uint32_t length; /* byte length in the array buffer */
    bool track_rab; /* auto-track length of backing array buffer */
} JSTypedArray;

typedef struct JSJobEntry {
    struct list_head link;
    JSContext *ctx;
    JSJobFunc *job_func;
    WriteBarrier async_context;
    int argc;
    WriteBarrier argv[];
} JSJobEntry;

typedef struct JSAsyncFunctionState {
    JSValue this_val; /* 'this' generator argument */
    int argc; /* number of function arguments */
    bool throw_flag; /* used to throw an exception in JS_CallInternal() */
    /// The frame has what machine code reads of it and what never changes: `this`, the arguments, the captured variables.
    bool is_ready;
    /// Where the machine code of the function was entered last, for t2_entry_near().
    uint32_t t2_near;
    JSStackFrame frame;
} JSAsyncFunctionState;

/// A JSJobEntry with one argument that is part of something else.
typedef struct JSAsyncJob {
    struct list_head link;
    JSContext *ctx;
    JSJobFunc *job_func;
    WriteBarrier async_context;
    int argc;
    WriteBarrier argv[1];
} JSAsyncJob;

_Static_assert(offsetof(JSAsyncJob, ctx) == offsetof(JSJobEntry, ctx) && offsetof(JSAsyncJob, job_func) == offsetof(JSJobEntry, job_func) &&
    offsetof(JSAsyncJob, async_context) == offsetof(JSJobEntry, async_context) && offsetof(JSAsyncJob, argc) == offsetof(JSJobEntry, argc) &&
    offsetof(JSAsyncJob, argv) == offsetof(JSJobEntry, argv), "a job lies as JSJobEntry says");

/* XXX: could use an object instead to avoid the
   JS_TAG_ASYNC_FUNCTION tag for the GC */
typedef struct JSAsyncFunctionData {
    JSGCObjectHeader header; /* must come first */
    JSValue resolving_funcs[2];
    bool is_active; /* true if the async function state is valid */
    JSAsyncFunctionState func_state;
    /// What the function waits with. A suspended function waits for exactly one thing, so one place is enough: it hangs in the ring of
    /// the promise and then in a list of jobs, or in none (`link.next` is NULL). Whoever has it in a list holds a reference to the
    /// function. js_async_handler_of() tells such a job from others.
    JSAsyncJob job;
} JSAsyncFunctionData;

typedef struct JSReqModuleEntry {
    JSAtom module_name;
    JSModuleDef *module; /* used using resolution */
    JSImportPhase phase;
    bool is_eager;
    WriteBarrier attributes; /* JS_UNDEFINED or an object containing the attributes as key/value */
} JSReqModuleEntry;

typedef enum JSExportTypeEnum {
    JS_EXPORT_TYPE_LOCAL,
    JS_EXPORT_TYPE_INDIRECT,
} JSExportTypeEnum;

typedef struct JSExportEntry {
    union {
        struct {
            int var_idx; /* closure variable index */
            JSVarRef *var_ref; /* if != NULL, reference to the variable */
        } local; /* for local export */
        int req_module_idx; /* module for indirect export */
    } u;
    JSExportTypeEnum export_type;
    JSAtom local_name; /* '*' if export ns from. not used for local
                          export after compilation */
    JSAtom export_name; /* exported variable name */
} JSExportEntry;

typedef struct JSStarExportEntry {
    int req_module_idx; /* in req_module_entries */
} JSStarExportEntry;

typedef struct JSImportEntry {
    int var_idx; /* closure variable index */
    JSAtom import_name;
    int req_module_idx; /* in req_module_entries */
} JSImportEntry;

typedef enum {
    JS_MODULE_STATUS_UNLINKED,
    JS_MODULE_STATUS_LINKING,
    JS_MODULE_STATUS_LINKED,
    JS_MODULE_STATUS_EVALUATING,
    JS_MODULE_STATUS_EVALUATING_ASYNC,
    JS_MODULE_STATUS_EVALUATED,
} JSModuleStatus;

struct JSModuleDef {
    JSAtom module_name;
    struct list_head link;

    JSReqModuleEntry *req_module_entries;
    int req_module_entries_count;
    int req_module_entries_size;

    JSExportEntry *export_entries;
    int export_entries_count;
    int export_entries_size;

    JSStarExportEntry *star_export_entries;
    int star_export_entries_count;
    int star_export_entries_size;

    JSImportEntry *import_entries;
    int import_entries_count;
    int import_entries_size;

    /* import attributes the module was requested with, JS_UNDEFINED if
       none; the same module name can be loaded with different attributes
       (e.g. as both a JS module and a text module) */
    WriteBarrier attributes;

    WriteBarrier module_ns;
    WriteBarrier deferred_ns;
    WriteBarrier func_obj; /* only used for JS modules */
    JSModuleInitFunc *init_func; /* only used for C modules */
    JSHostAutoInitFunc *read_export;
    JSHostReadImportFunc *read_import;
    bool has_tla; /* true if func_obj contains await */
    bool has_import_meta;
    bool resolved;
    bool func_created;
    JSModuleStatus status : 8;
    /* temp use during js_module_link() & js_module_evaluate() */
    int dfs_index, dfs_ancestor_index;
    JSModuleDef *stack_prev;
    /* temp use during js_module_evaluate() */
    JSModuleDef **async_parent_modules;
    int async_parent_modules_count;
    int async_parent_modules_size;
    int pending_async_dependencies;
    bool async_evaluation;
    int64_t async_evaluation_timestamp;
    JSModuleDef *cycle_root;
    WriteBarrier promise; /* corresponds to spec field: capability */
    WriteBarrier resolving_funcs[2]; /* corresponds to spec field: capability */
    /* true if evaluation yielded an exception. It is saved in
       eval_exception */
    bool eval_has_exception;
    WriteBarrier eval_exception;
    WriteBarrier completion;
    JSAsyncFunctionData *body;
    WriteBarrier meta_obj; /* for import.meta */
    WriteBarrier private_value; /* private value for C modules */
};

/// Stands before a field that a remembered answer may rest on (jit/t2_looks.h). `tests/writers.ts` makes it `const` and so finds everybody who writes one.
#ifndef JS_TOLD
#define JS_TOLD
#endif

typedef struct JSProperty {
    union {
        JS_TOLD JSValue value;      /* JS_PROP_NORMAL */
        struct {            /* JS_PROP_GETSET */
            JSObject *getter; /* NULL if undefined */
            JSObject *setter; /* NULL if undefined */
        } getset;
        JSVarRef *var_ref;  /* JS_PROP_VARREF */
        struct {            /* JS_PROP_AUTOINIT */
            /* in order to use only 2 pointers, we compress the realm
               and the init function pointer */
            uintptr_t realm_and_id; /* realm and init_id (JS_AUTOINIT_ID_x)
                                       in the 2 low bits */
            void *opaque;
        } init;
    } u;
} JSProperty;

#define JS_PROP_INITIAL_SIZE 2
#define JS_PROP_INITIAL_HASH_SIZE 4 /* must be a power of two */

typedef struct JSShapeProperty {
    uint32_t hash_next : 26; /* 0 if last in list */
    JS_TOLD uint32_t flags : 6;   /* JS_PROP_XXX */
    JS_TOLD JSAtom atom; /* JS_ATOM_NULL = free property entry */
} JSShapeProperty;

// JSShapeProperty.hash_next is the index of a property plus one
#define JS_PROP_COUNT_MAX ((1 << 26) - 1)

/// What an empty shape knows about the objects that were born with it, see js_judge_births(): how many births are left until it is asked
/// again, how often it was asked, and how many objects have outgrown the room before each of js_rooms.
#define JS_ROOMS 5
#define JS_BIRTHS 64
#define JS_BIRTHS_NONE (JSBirths){ .left = JS_BIRTHS }
typedef struct JSBirths {
    uint8_t left;
    uint8_t rounds;
    uint8_t outgrown[JS_ROOMS];
} JSBirths;

struct JSShape {
    /* hash table of size hash_mask + 1 before the start of the
       structure (see prop_hash_end()). */
    JSGCObjectHeader header;
    /* true if the shape is inserted in the shape hash table. If not,
       JSShape.hash is not valid */
    uint32_t is_hashed : 1;
    // copy of JSRuntime.prop_hash_seed; a lookup has no runtime at hand
    uint32_t prop_hash_seed : 31;
    uint32_t hash; /* current hash value */
    uint32_t prop_hash_mask;
    int prop_size; /* allocated properties */
    int prop_count; /* include deleted properties */
    uint32_t deleted_prop_count : 25;
    /// A remembered answer rests on the only object that has this shape, so whoever changes that object tells it (js_tell_change).
    uint32_t is_watched : 1;
    /// The number of properties that the objects of this shape were born with room for, 0 if nobody asked for more than usual.
    uint32_t room : 4;
    /// Objects that answer for names which they have no property for, as a proxy does, share no shape with others.
    uint32_t answers_names : 1;
    /// Some property is or was something else than a value: a getter, a captured variable, a value that is made when it is first read. Never taken back.
    uint32_t has_other_kinds : 1;
    JSShape *shape_hash_next; /* in JSRuntime.shape_hash[h] list */
    JSObject *JS_TOLD proto;
    JSShape *next_shape;
    /// An empty shape has no way back, its births are counted there.
    union {
        JSShape *prev_shape;
        JSBirths births;
    };
    uint32_t hash_table[]; /* prop_hash_mask + 1 elements, then prop[prop_size] */
};

/// Lies in the promise itself and is complete as soon as the object exists: pending, not handled, no reactions, `undefined`.
/// `reactions` is the address of the oldest of a ring of jobs that wait, divided by 8. Read it with js_promise_of() only.
typedef struct JSPromiseData {
    uint64_t promise_state : 2;
    uint64_t is_handled : 1;
    /// Made by `then()`, `catch()` or `finally()`: no script has functions that settle it.
    uint64_t is_derived : 1;
    uint64_t reactions : 60;
    WriteBarrier promise_result;
} JSPromiseData;

struct JSObject {
    /* ref_count/gc_obj_type/mark live in the allocator block header; the object
       body keeps only the GC list link plus the object's own flags. */
    JSGCObjectHeader header; /* {link}; must come first so &p->header == p */
    uint8_t is_prototype : 1; /* object may be used as prototype */
    uint8_t extensible : 1;
    uint8_t free_mark : 1; /* only used when freeing objects with cycles */
    uint8_t is_exotic : 1; /* true if object has exotic property handlers */
    uint8_t fast_array : 1; /* true if u.array is used for get/put (for JS_CLASS_ARRAY, JS_CLASS_ARGUMENTS, JS_CLASS_MAPPED_ARGUMENTS and typed arrays) */
    uint8_t is_constructor : 1; /* true if object is a constructor function */
    uint8_t is_uncatchable_error : 1; /* if true, error is not catchable */
    uint8_t tmp_mark : 1; /* used in JS_WriteObjectRec() */
    uint8_t is_HTMLDDA : 1; /* specific annex B IsHtmlDDA behavior */
    uint8_t has_immutable_prototype : 1;
    /// The `u.func.var_refs` of a function stand behind its properties and are no block of their own.
    uint8_t var_refs_inside : 1;
    /// Some property may wait for this function to be bound (JS_AUTOINIT_ID_BOUND).
    uint8_t is_bound_late : 1;
    /// The names in a row for which the shape was copied because others share it, up to JS_COPIES_IN_A_ROW, or JS_COPIED_EARLIER after growing in place. A name that is found sets it back.
    uint8_t shape_copies : 4;
    uint16_t class_id; /* see JS_CLASS_x */
    /* byte offsets: 16/24 */
    JSShape *JS_TOLD shape; /* prototype and property names + flag */
    JSProperty *prop; /* array of properties */
    /* byte offsets: 24/40 */
    JSWeakRefRecord *first_weak_ref;
    /* byte offsets: 28/48 */
    union {
        void *opaque;
        struct JSBoundFunction *bound_function; /* JS_CLASS_BOUND_FUNCTION */
        struct JSCFunctionDataRecord *c_function_data_record; /* JS_CLASS_C_FUNCTION_DATA */
        struct JSCClosureRecord *c_closure_record; /* JS_CLASS_C_CLOSURE */
        struct JSForInIterator *for_in_iterator; /* JS_CLASS_FOR_IN_ITERATOR */
        struct JSArrayBuffer *array_buffer; /* JS_CLASS_ARRAY_BUFFER, JS_CLASS_SHARED_ARRAY_BUFFER */
        struct JSTypedArray *typed_array; /* JS_CLASS_UINT8C_ARRAY..JS_CLASS_DATAVIEW */
        struct JSMapState *map_state;   /* JS_CLASS_MAP..JS_CLASS_WEAKSET */
        struct JSMapIteratorData *map_iterator_data; /* JS_CLASS_MAP_ITERATOR, JS_CLASS_SET_ITERATOR */
        struct JSArrayIteratorData *array_iterator_data; /* JS_CLASS_ARRAY_ITERATOR, JS_CLASS_STRING_ITERATOR */
        struct JSRegExpStringIteratorData *regexp_string_iterator_data; /* JS_CLASS_REGEXP_STRING_ITERATOR */
        struct JSGeneratorData *generator_data; /* JS_CLASS_GENERATOR */
        struct JSIteratorConcatData *iterator_concat_data; /* JS_CLASS_ITERATOR_CONCAT */
        struct JSIteratorHelperData *iterator_helper_data; /* JS_CLASS_ITERATOR_HELPER */
        struct JSIteratorWrapData *iterator_wrap_data; /* JS_CLASS_ITERATOR_WRAP */
        struct JSProxyData *proxy_data; /* JS_CLASS_PROXY */
        JSPromiseData promise; /* JS_CLASS_PROMISE */
        struct JSPromiseFunctionData *promise_function_data; /* JS_CLASS_PROMISE_RESOLVE_FUNCTION, JS_CLASS_PROMISE_REJECT_FUNCTION */
        struct JSAsyncFunctionData *async_function_data; /* JS_CLASS_ASYNC_FUNCTION_RESOLVE, JS_CLASS_ASYNC_FUNCTION_REJECT */
        struct JSAsyncFromSyncIteratorData *async_from_sync_iterator_data; /* JS_CLASS_ASYNC_FROM_SYNC_ITERATOR */
        struct JSAsyncGeneratorData *async_generator_data; /* JS_CLASS_ASYNC_GENERATOR */
        struct { /* JS_CLASS_BYTECODE_FUNCTION: 12/24 bytes */
            /* also used by JS_CLASS_GENERATOR_FUNCTION, JS_CLASS_ASYNC_FUNCTION and JS_CLASS_ASYNC_GENERATOR_FUNCTION */
            struct JSFunctionBytecode *function_bytecode;
            JSVarRef **var_refs;
            JSObject *home_object; /* for 'super' access */
        } func;
        struct { /* JS_CLASS_C_FUNCTION: 12/20 bytes */
            JSContext *realm;
            JSCFunctionType c_function;
            uint8_t length;
            uint8_t cproto;
            int16_t magic;
            uint8_t t2_answer;
        } cfunc;
        /* array part for fast arrays and typed arrays */
        struct { /* JS_CLASS_ARRAY, JS_CLASS_ARGUMENTS, JS_CLASS_MAPPED_ARGUMENTS, JS_CLASS_UINT8C_ARRAY..JS_CLASS_FLOAT64_ARRAY */
            union {
                uint32_t size;          /* JS_CLASS_ARRAY */
                struct JSTypedArray *typed_array; /* JS_CLASS_UINT8C_ARRAY..JS_CLASS_FLOAT64_ARRAY */
            } u1;
            union {
                JSValue *values;        /* JS_CLASS_ARRAY, JS_CLASS_ARGUMENTS */
                JSVarRef **var_refs;    /* JS_CLASS_MAPPED_ARGUMENTS */
                void *ptr;              /* JS_CLASS_UINT8C_ARRAY..JS_CLASS_FLOAT64_ARRAY */
                int8_t *int8_ptr;       /* JS_CLASS_INT8_ARRAY */
                uint8_t *uint8_ptr;     /* JS_CLASS_UINT8_ARRAY, JS_CLASS_UINT8C_ARRAY */
                int16_t *int16_ptr;     /* JS_CLASS_INT16_ARRAY */
                uint16_t *uint16_ptr;   /* JS_CLASS_UINT16_ARRAY */
                int32_t *int32_ptr;     /* JS_CLASS_INT32_ARRAY */
                uint32_t *uint32_ptr;   /* JS_CLASS_UINT32_ARRAY */
                int64_t *int64_ptr;     /* JS_CLASS_INT64_ARRAY */
                uint64_t *uint64_ptr;   /* JS_CLASS_UINT64_ARRAY */
                uint16_t *fp16_ptr;     /* JS_CLASS_FLOAT16_ARRAY */
                float *float_ptr;       /* JS_CLASS_FLOAT32_ARRAY */
                double *double_ptr;     /* JS_CLASS_FLOAT64_ARRAY */
            } u;
            uint32_t count; /* <= 2^31-1. 0 for a detached typed array */
        } array;    /* 12/20 bytes */
        JSRegExp regexp;    /* JS_CLASS_REGEXP: 8/16 bytes */
        WriteBarrier object_data;
    } u;
    /* byte sizes: 40/48/72 */
};

typedef struct JSCallSiteData {
    JSValue filename;
    JSValue func;
    JSValue func_name;
    bool native;
    bool constructor;
    int line_num;
    int col_num;
} JSCallSiteData;

/// One for the two resolving functions of a promise. Each of them holds a reference to the promise until one of them is called for the
/// first time. From then on neither can do anything more, `promise` is undefined, and a program that stores them beside the promise has
/// made no ring.
typedef struct JSPromiseFunctionData {
    WriteBarrier promise;
    int ref_count;
    bool already_resolved;
} JSPromiseFunctionData;

enum {
    __JS_ATOM_NULL = JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_ ## name,
#include "../quickjs-atom.h"
#undef DEF
    JS_ATOM_END,
};
#define JS_ATOM_LAST_KEYWORD JS_ATOM_using
#define JS_ATOM_LAST_STRICT_KEYWORD JS_ATOM_yield

// JSCFunctionListEntry names in this file point into this array,
// &builtin[JS_ATOM_x] stands for the built-in atom JS_ATOM_x.
// Its contents are never read.
static const char builtin[JS_ATOM_END];

static const char js_atom_init[] =
#define DEF(name, str) str "\0"
#include "../quickjs-atom.h"
#undef DEF
;

typedef enum OPCodeFormat {
#define FMT(f) OP_FMT_ ## f,
#define DEF(id, size, n_pop, n_push, f)
#include "../quickjs-opcode.h"
#undef DEF
#undef FMT
} OPCodeFormat;

typedef enum OPCodeEnum {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) OP_ ## id,
#define def(id, size, n_pop, n_push, f)
#include "../quickjs-opcode.h"
#undef def
#undef DEF
#undef FMT
    OP_COUNT, /* excluding temporary opcodes */
    /* temporary opcodes : overlap with the short opcodes */
    OP_TEMP_START = OP_nop + 1,
    OP___dummy = OP_TEMP_START - 1,
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f)
#define def(id, size, n_pop, n_push, f) OP_ ## id,
#include "../quickjs-opcode.h"
#undef def
#undef DEF
#undef FMT
    OP_TEMP_END,
} OPCodeEnum;

static int JS_InitAtoms(JSRuntime *rt);
#ifdef LOKMA_SHARES_NAMES
#ifndef JS_SHARES_NAMES
#define JS_SHARES_NAMES false
#endif

enum { JS_SHARED_BUCKETS = 1024, JS_SHARED_HASH_START = 256 };

/// The built-in names as all sharing runtimes read them: made once in a process, then in pages that nobody can write, so a count or a
/// hash written to one of these strings stops the process. A shared string is never a value: js_atom_string() gives a runtime its own
/// first. The hash that finds them is their own, not the one of a runtime.
typedef struct JSSharedNames {
    size_t longest;
    /// What a runtime that shares takes off its limit at its birth: the most that its own copies of all names can ever need.
    size_t held_back;
    /// A bit for each js_shared_shape() that a name has: nearly every other text is turned away by it before it is hashed.
    uint32_t shapes[1024];
    uint16_t bucket[JS_SHARED_BUCKETS];
    uint16_t next[JS_ATOM_END];
    JSString *str[JS_ATOM_END];
} JSSharedNames;

static const JSSharedNames *js_shared_names;

static void js_make_shared_names(void);
static js_once_t js_shared_names_once = JS_ONCE_INIT;

static inline bool js_atom_is_shared(const JSRuntime *rt, JSAtom atom)
{
    return rt->shared_names && atom < JS_ATOM_END && rt->atom_array[atom] == rt->shared_names->str[atom];
}

static no_inline JSString *js_own_atom_string(JSRuntime *rt, JSAtom atom);
static inline size_t js_own_name_excess(void *block, size_t len);

/// The text of a name as a string of this runtime, which may be counted and kept. It cannot fail: the room was charged at the birth of
/// the runtime, and a process without memory in the C library ends.
static inline JSString *js_atom_string(JSRuntime *rt, JSAtom atom)
{
    if (unlikely(js_atom_is_shared(rt, atom)))
        return js_own_atom_string(rt, atom);
    return rt->atom_array[atom];
}
#else
/// The text of a name as a string that may be counted and kept.
#define js_atom_string(rt, atom) ((rt)->atom_array[atom])
#endif


static JSAtom __JS_NewAtomInit(JSRuntime *rt, const char *str, int len,
                               int atom_type);
static void JS_FreeAtomStruct(JSRuntime *rt, JSAtomStruct *p);
static void free_function_bytecode(JSRuntime *rt, JSFunctionBytecode *b);
static JSValue js_call_c_function(JSContext *ctx, JSValueConst func_obj,
                                  JSValueConst this_obj,
                                  int argc, JSValueConst *argv, int flags);
static JSValue js_call_bound_function(JSContext *ctx, JSValueConst func_obj,
                                      JSValueConst this_obj,
                                      int argc, JSValueConst *argv, int flags);
static JSValue JS_CallInternal(JSContext *ctx, JSValueConst func_obj,
                               JSValueConst this_obj, JSValueConst new_target,
                               int argc, JSValueConst *argv, int flags);
static JSValue JS_CallConstructorInternal(JSContext *ctx,
                                          JSValueConst func_obj,
                                          JSValueConst new_target,
                                          int argc, JSValueConst *argv, int flags);
static JSValue JS_CallFree(JSContext *ctx, JSValue func_obj, JSValueConst this_obj,
                           int argc, JSValueConst *argv);
static JSValue JS_InvokeFree(JSContext *ctx, JSValue this_val, JSAtom atom,
                             int argc, JSValueConst *argv);
static __exception int JS_ToArrayLengthFree(JSContext *ctx, uint32_t *plen,
                                            JSValue val, bool is_array_ctor);
static JSValue JS_EvalObject(JSContext *ctx, JSValueConst this_obj,
                             JSValueConst val, int flags, int scope_idx);
static JSValue js_new_suppressed_error(JSContext *ctx, JSValueConst error,
                                       JSValueConst suppressed);
static __maybe_unused void JS_DumpString(JSRuntime *rt, JSString *p);
static __maybe_unused void JS_DumpObjectHeader(JSRuntime *rt);
static __maybe_unused void JS_DumpObject(JSRuntime *rt, JSObject *p);
static __maybe_unused void JS_DumpGCObject(JSRuntime *rt, JSGCObjectHeader *p);
static __maybe_unused void JS_DumpValue(JSRuntime *rt, JSValueConst val);
static __maybe_unused void JS_DumpAtoms(JSRuntime *rt);
static __maybe_unused void JS_DumpShapes(JSRuntime *rt);

static JSValue js_function_apply(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv, int magic);
static void js_array_finalizer(JSRuntime *rt, JSValueConst val);
static void js_array_mark(JSRuntime *rt, JSValueConst val,
                          JS_MarkFunc *mark_func);
static void js_mapped_arguments_finalizer(JSRuntime *rt, JSValueConst val);
static void js_mapped_arguments_mark(JSRuntime *rt, JSValueConst val,
                                     JS_MarkFunc *mark_func);
static void js_object_data_finalizer(JSRuntime *rt, JSValueConst val);
static void js_object_data_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_c_function_finalizer(JSRuntime *rt, JSValueConst val);
static void js_c_function_mark(JSRuntime *rt, JSValueConst val,
                               JS_MarkFunc *mark_func);
static void js_bytecode_function_finalizer(JSRuntime *rt, JSValueConst val);
static void js_bytecode_function_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_bound_function_finalizer(JSRuntime *rt, JSValueConst val);
static void js_bound_function_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_for_in_iterator_finalizer(JSRuntime *rt, JSValueConst val);
static void js_for_in_iterator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_regexp_finalizer(JSRuntime *rt, JSValueConst val);
static void js_array_buffer_finalizer(JSRuntime *rt, JSValueConst val);
static void js_typed_array_finalizer(JSRuntime *rt, JSValueConst val);
static void js_typed_array_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_proxy_finalizer(JSRuntime *rt, JSValueConst val);
static void js_proxy_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_map_finalizer(JSRuntime *rt, JSValueConst val);
static void js_map_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_map_iterator_finalizer(JSRuntime *rt, JSValueConst val);
static void js_map_iterator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_array_iterator_finalizer(JSRuntime *rt, JSValueConst val);
static void js_array_iterator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_iterator_concat_finalizer(JSRuntime *rt, JSValueConst val);
static void js_iterator_concat_mark(JSRuntime *rt, JSValueConst val,
                                    JS_MarkFunc *mark_func);
static void js_iterator_helper_finalizer(JSRuntime *rt, JSValueConst val);
static void js_iterator_helper_mark(JSRuntime *rt, JSValueConst val,
                                    JS_MarkFunc *mark_func);
static void js_iterator_wrap_finalizer(JSRuntime *rt, JSValueConst val);
static void js_iterator_wrap_mark(JSRuntime *rt, JSValueConst val,
                                  JS_MarkFunc *mark_func);
static void js_regexp_string_iterator_finalizer(JSRuntime *rt,
                                                JSValueConst val);
static void js_regexp_string_iterator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_generator_finalizer(JSRuntime *rt, JSValueConst val);
static void js_generator_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_promise_finalizer(JSRuntime *rt, JSValueConst val);
static void js_promise_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_promise_resolve_function_finalizer(JSRuntime *rt, JSValueConst val);
static void js_promise_resolve_function_mark(JSRuntime *rt, JSValueConst val,
                                JS_MarkFunc *mark_func);
static void js_disposable_stack_finalizer(JSRuntime *rt, JSValueConst val);
static void js_disposable_stack_mark(JSRuntime *rt, JSValueConst val,
                                     JS_MarkFunc *mark_func);

#define HINT_STRING  0
#define HINT_NUMBER  1
#define HINT_NONE    2
#define HINT_FORCE_ORDINARY (1 << 4) // don't try Symbol.toPrimitive
static JSValue JS_ToPrimitiveFree(JSContext *ctx, JSValue val, int hint);
static JSValue JS_ToStringFree(JSContext *ctx, JSValue val);
static int JS_ToBoolFree(JSContext *ctx, JSValue val);
static int JS_ToInt32Free(JSContext *ctx, int32_t *pres, JSValue val);
static int JS_ToFloat64Free(JSContext *ctx, double *pres, JSValue val);
static int JS_ToUint8ClampFree(JSContext *ctx, int32_t *pres, JSValue val);
static JSValue JS_ToPropertyKeyInternal(JSContext *ctx, JSValueConst val,
                                        int flags);
static JSValue js_new_string8_len(JSContext *ctx, const char *buf, int len);
static JSValue js_compile_regexp(JSContext *ctx, JSValueConst pattern,
                                 JSValueConst flags);
static JSValue js_regexp_constructor_internal(JSContext *ctx, JSValueConst ctor,
                                              JSValue pattern, JSValue bc);
static void gc_decref(JSRuntime *rt);
static int JS_NewClass1(JSRuntime *rt, JSClassID class_id,
                        const JSClassDef *class_def, JSAtom name);
static JSValue js_array_push(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv, int unshift);
static JSValue js_array_constructor(JSContext *ctx, JSValueConst new_target,
                                    int argc, JSValueConst *argv);
static JSValue js_error_constructor(JSContext *ctx, JSValueConst new_target,
                                    int argc, JSValueConst *argv, int magic);
static JSValue js_object_defineProperty(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv, int magic);
static uint64_t xorshift64star(uint64_t *pstate);

typedef enum JSStrictEqModeEnum {
    JS_EQ_STRICT,
    JS_EQ_SAME_VALUE,
    JS_EQ_SAME_VALUE_ZERO,
} JSStrictEqModeEnum;

static bool js_strict_eq2(JSContext *ctx, JSValueConst op1, JSValueConst op2,
                          JSStrictEqModeEnum eq_mode);
static bool js_strict_eq(JSContext *ctx, JSValueConst op1, JSValueConst op2);
static bool js_same_value(JSContext *ctx, JSValueConst op1, JSValueConst op2);
static bool js_same_value_zero(JSContext *ctx, JSValueConst op1, JSValueConst op2);
static JSValue JS_ToObjectFree(JSContext *ctx, JSValue val);
static JSProperty *add_property(JSContext *ctx,
                                JSObject *p, JSAtom prop, int prop_flags);
static void free_property(JSRuntime *rt, JSProperty *pr, int prop_flags);
static int JS_ToBigInt64Free(JSContext *ctx, int64_t *pres, JSValue val);
static JSValue JS_ThrowStackOverflow(JSContext *ctx);
static JSValue JS_ThrowStringTooLong(JSContext *ctx);
static JSValue JS_ThrowTypeErrorRevokedProxy(JSContext *ctx);
static JSValue js_proxy_getPrototypeOf(JSContext *ctx, JSValueConst obj);
static int js_proxy_setPrototypeOf(JSContext *ctx, JSValueConst obj,
                                   JSValueConst proto_val, bool throw_flag);
static int js_proxy_isExtensible(JSContext *ctx, JSValueConst obj);
static int js_proxy_preventExtensions(JSContext *ctx, JSValueConst obj);
static int js_proxy_isArray(JSContext *ctx, JSValueConst obj);
static int JS_CreateProperty(JSContext *ctx, JSObject *p,
                             JSAtom prop, JSValueConst val,
                             JSValueConst getter, JSValueConst setter,
                             int flags);
static int js_string_memcmp(JSString *p1, JSString *p2, int len);
static void reset_weak_ref(JSRuntime *rt, JSWeakRefRecord **first_weak_ref);
/// After so many new ones they are asked. With 1 they are asked in every round of jobs, which is for tests.
#ifndef JS_SELF_HELD_STEP
#define JS_SELF_HELD_STEP 32
#endif
#define JS_SELF_HELD_MOST 1024
static inline bool js_has_self_held_to_ask(const JSRuntime *rt)
{
    return rt->self_held_new >= JS_SELF_HELD_STEP || (JS_SELF_HELD_STEP == 1 && rt->self_held_count);
}
static no_inline void js_watch_self_held(JSContext *ctx, JSValueConst value);
static no_inline void js_ask_self_held(JSRuntime *rt);
static void js_forget_self_held(JSRuntime *rt);
static bool is_valid_weakref_target(JSValueConst val);
static void insert_weakref_record(JSValueConst target,
                                  struct JSWeakRefRecord *wr);
static JSKeySymbol *js_key_symbol_of(const JSString *symbol);
static void js_free_key_symbol(JSRuntime *rt, JSKeySymbol *key);
static void js_end_key_symbol(JSRuntime *rt, JSKeySymbol *key);
static JSValue js_array_buffer_constructor3(JSContext *ctx,
                                            JSValueConst new_target,
                                            uint64_t len, uint64_t *max_len,
                                            JSClassID class_id,
                                            uint8_t *buf,
                                            JSReallocArrayBufferDataFunc *realloc_func,
                                            void *opaque, bool alloc_flag);
static void *js_array_buffer_realloc(JSRuntime *rt, void *opaque, void *ptr,
                                     size_t size);
static JSArrayBuffer *js_get_array_buffer(JSContext *ctx, JSValueConst obj);
static bool array_buffer_is_resizable(const JSArrayBuffer *abuf);
static JSValue js_typed_array_constructor(JSContext *ctx,
                                          JSValueConst this_val,
                                          int argc, JSValueConst *argv,
                                          int classid);
static JSValue js_typed_array_constructor_ta(JSContext *ctx,
                                             JSValueConst new_target,
                                             JSValueConst src_obj,
                                             int classid, uint32_t len);
static bool is_typed_array(JSClassID class_id);
static bool typed_array_is_immutable(JSObject *p);
static bool typed_array_is_oob(JSObject *p);
static uint32_t typed_array_length(JSObject *p);
static int typed_array_init(JSContext *ctx, JSValue obj, JSValue buffer,
                            uint64_t offset, uint64_t len, bool track_rab);
static JSValue JS_ThrowTypeErrorDetachedArrayBuffer(JSContext *ctx);
static JSValue JS_ThrowTypeErrorImmutableArrayBuffer(JSContext *ctx);
static JSValue JS_ThrowTypeErrorArrayBufferOOB(JSContext *ctx);
static JSVarRef *get_var_ref(JSContext *ctx, JSStackFrame *sf, int var_idx,
                             bool is_arg);
static JSVarRef *js_create_var_ref(JSContext *ctx, bool is_gc_object);
static JSValue js_call_generator_function(JSContext *ctx, JSValueConst func_obj,
                                          JSValueConst this_obj,
                                          int argc, JSValueConst *argv,
                                          int flags);
static void js_async_function_resolve_finalizer(JSRuntime *rt,
                                                JSValueConst val);
static void js_async_function_resolve_mark(JSRuntime *rt, JSValueConst val,
                                           JS_MarkFunc *mark_func);
static JSValue JS_EvalInternal(JSContext *ctx, JSValueConst this_obj,
                               const char *input, size_t input_len,
                               const char *filename, int line, int flags, int scope_idx);
static void js_free_module_def(JSContext *ctx, JSModuleDef *m);
static void js_unresolve_modules(JSContext *ctx, JSModuleDef *failed);
static int js_module_attributes_equal(JSContext *ctx, JSValueConst attr1,
                                      JSValueConst attr2);
static void js_mark_module_def(JSRuntime *rt, JSModuleDef *m,
                               JS_MarkFunc *mark_func);
static JSValue js_import_meta(JSContext *ctx);
static JSValue js_dynamic_import(JSContext *ctx, JSValueConst specifier,
                                 JSValueConst options, JSImportPhase phase);
static void free_var_ref(JSRuntime *rt, JSVarRef *var_ref);
static void js_async_function_free(JSRuntime *rt, JSAsyncFunctionData *s);
static JSValue js_async_step_job(JSContext *ctx, int argc, JSValueConst *argv);
static bool js_async_step(JSContext *ctx, JSAsyncFunctionData *s, JSValue value);
static void js_release_coro(JSRuntime *rt, JSGCObjectHeader *coro);
static JSValue js_new_promise_capability(JSContext *ctx,
                                         JSValue *resolving_funcs,
                                         JSValueConst ctor);
static __exception int perform_promise_then(JSContext *ctx,
                                            JSValueConst promise,
                                            JSValueConst *resolve_reject,
                                            JSValueConst *cap_resolving_funcs);
static int js_promise_wait_for(JSContext *ctx, JSValueConst promise, JSValueConst *handlers);
static JSValue js_promise_resolve(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv, int magic);
static JSValue js_promise_then(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv);
static JSValue js_get_this(JSContext *ctx, JSValueConst this_val);
static JSValue js_promise_resolve_thenable_job(JSContext *ctx,
                                               int argc, JSValueConst *argv);
static bool js_string_eq(JSString *p1, JSString *p2);
static int js_string_compare(JSString *p1, JSString *p2);
static int JS_NumberIsInteger(JSContext *ctx, JSValueConst val);
static bool JS_NumberIsNegativeOrMinusZero(JSContext *ctx, JSValueConst val);
static JSValue JS_ToNumberFree(JSContext *ctx, JSValue val);
static int JS_GetOwnPropertyInternal(JSContext *ctx, JSPropertyDescriptor *desc,
                                     JSObject *p, JSAtom prop);
static int JS_GetOwnPropertyFlagsInternal(JSContext *ctx, int *pflags,
                                          JSObject *p, JSAtom prop);
static JSValue JS_GetOwnPropertyNames2(JSContext *ctx, JSValueConst obj1,
                                       int flags, int kind);
static void js_free_desc(JSContext *ctx, JSPropertyDescriptor *desc);
static void async_func_mark(JSRuntime *rt, JSAsyncFunctionState *s,
                            JS_MarkFunc *mark_func);
static int JS_AddIntrinsicBasicObjects(JSContext *ctx);
static void js_free_shape(JSRuntime *rt, JSShape *sh);
static void js_free_shape_null(JSRuntime *rt, JSShape *sh);
static int js_shape_prepare_update(JSContext *ctx, JSObject *p,
                                   JSShapeProperty **pprs);
static int init_shape_hash(JSRuntime *rt);
static __exception int js_get_length32(JSContext *ctx, uint32_t *pres,
                                       JSValueConst obj);
static __exception int js_get_length64(JSContext *ctx, int64_t *pres,
                                       JSValueConst obj);
static __exception int js_set_length64(JSContext *ctx, JSValueConst obj,
                                       int64_t len);
static void free_arg_list(JSContext *ctx, JSValue *tab, uint32_t len);
static JSValue *build_arg_list(JSContext *ctx, uint32_t *plen,
                               JSValueConst array_arg);
static JSValue js_create_array(JSContext *ctx, int len, JSValueConst *tab);
static bool js_get_fast_array(JSContext *ctx, JSValue obj,
                              JSValue **arrpp, uint32_t *countp);
static int expand_fast_array(JSContext *ctx, JSObject *p, uint32_t new_len);
static JSValue JS_CreateAsyncFromSyncIterator(JSContext *ctx,
                                              JSValue sync_iter);
static void js_c_function_data_finalizer(JSRuntime *rt, JSValueConst val);
static void js_c_function_data_mark(JSRuntime *rt, JSValueConst val,
                                    JS_MarkFunc *mark_func);
static JSValue js_call_c_function_data(JSContext *ctx, JSValueConst func_obj,
                                       JSValueConst this_val,
                                       int argc, JSValueConst *argv, int flags);
static void js_c_closure_finalizer(JSRuntime *rt, JSValueConst val);
static JSValue js_call_c_closure(JSContext *ctx, JSValueConst func_obj,
                                 JSValueConst this_val,
                                 int argc, JSValueConst *argv, int flags);
static JSAtom JS_ValueToAtomInternal(JSContext *ctx, JSValueConst val,
                                     int flags);
static JSAtom js_symbol_to_atom(JSContext *ctx, JSValueConst val);
static void add_gc_object(JSRuntime *rt, JSGCObjectHeader *h,
                          JSGCObjectTypeEnum type);
static void remove_gc_object(JSGCObjectHeader *h);
static void js_async_function_free0(JSRuntime *rt, JSAsyncFunctionData *s);
static JSValue js_instantiate_prototype(JSContext *ctx, JSObject *p, JSAtom atom, void *opaque);
static JSValue js_module_ns_autoinit(JSContext *ctx, JSObject *p, JSAtom atom,
                                 void *opaque);
static JSValue JS_InstantiateFunctionListItem2(JSContext *ctx, JSObject *p,
                                               JSAtom atom, void *opaque);
static JSValue JS_NewObjectProtoList(JSContext *ctx, JSValueConst proto,
                                     const JSCFunctionListEntry *fields, int n_fields);

static void js_set_uncatchable_error(JSValueConst val, bool flag);
static bool js_ran_out_of_memory(JSContext *ctx);
static bool js_is_stopped(JSContext *ctx);

static JSValue js_new_callsite(JSContext *ctx, JSCallSiteData *csd);
static void js_new_callsite_data(JSContext *ctx, JSCallSiteData *csd, const JSWalk *walk);
static void js_new_callsite_data2(JSContext *ctx, JSCallSiteData *csd, const char *filename, int line_num, int col_num);
static int _JS_AddIntrinsicCallSite(JSContext *ctx);

static void JS_SetOpaqueInternal(JSValueConst obj, void *opaque);

static const JSClassExoticMethods js_arguments_exotic_methods;
static const JSClassExoticMethods js_string_exotic_methods;
static const JSClassExoticMethods js_proxy_exotic_methods;
static const JSClassExoticMethods js_module_ns_exotic_methods;
static const JSClassExoticMethods js_deferred_module_ns_exotic_methods;
static void js_deferred_module_ns_finalizer(JSRuntime *rt, JSValueConst val);
static void js_thrown_finalizer(JSRuntime *rt, JSValueConst val);
static void js_thrown_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func);

#include "../shared/api.h"
