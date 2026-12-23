/// The second form of a function's code, for functions that run often. Bytecode is a stack machine that is read byte by
/// byte. This form names the places of its operands, so reading a variable is no instruction any more, and each access to a
/// property has a cache of its own. The frame is the interpreter's: arguments, variables, stack, one after the other. So the
/// interpreter can take over at every instruction and goes on with exactly the state it would have had itself.
#ifndef T2_H
#define T2_H

#define T2_CC __attribute__((preserve_none))
#define T2_PARAMS const uint64_t *ip, JSValue *fp, JSContext *ctx, JSStackFrame *sf
#define T2_WORDS 4
#define T2_TAG(v) JS_VALUE_GET_TAG(v)
#define T2_INT(v) JS_VALUE_GET_INT(v)
#define T2_IS_BUILT 1
/// Places on the stack that the second form may use beyond what the bytecode needs.
#define T2_ROOM 2
/// Frames with up to so many places and no captured variable have a size that the compiler knows.
#define T2_SMALL_FRAME 16
/// With LOKMA_JIT alone the second form is machine code. T2_MAKE_STENCILS builds the object that stencils.ts takes the machine code
/// from, T2_THREADED the second form without machine code, to tell a mistake of the translator from one of a stencil.
#if !defined(T2_MAKE_STENCILS) && !defined(T2_THREADED)
#define T2_NATIVE
#endif

typedef JSValue (T2_CC *T2Op)(T2_PARAMS);

#ifndef T2_WAYS
#define T2_WAYS 4
#endif
/// The size of the table that all places share.
#define T2_LOOKUPS 1024

typedef struct T2Way {
    JSShape *shape;
    JSObject *holder;
    JSShape *next_shape;
    uint32_t offset;
    JSAtom atom;
} T2Way;

/// What one access to a property found lately. `shape` and `next_shape` are counted, `holder` is NULL for the object itself.
/// Ways that look at a prototype are emptied as soon as any prototype changes, all are emptied before a collection.
typedef struct T2IC {
    T2Way way[T2_WAYS];
    const uint8_t *pc;
    JSAtom atom;
    uint8_t next;
    uint8_t refills;
} T2IC;

/// What a frame says about its function, as it lies in JSStackFrame from `var_ref_count` on: a call copies it in one move.
typedef struct T2FrameHead {
    _Alignas(8) uint16_t var_ref_count;
    uint32_t arg_count;
    bool is_strict_mode;
    bool is_constructor;
    uint8_t none[6];
} T2FrameHead;

/// `at` is the distance from the start of the code in bytes.
typedef struct T2Entry {
    uint32_t pc;
    uint32_t at;
} T2Entry;

/// `held` is the number of arguments and variables. `var_at` and `refs_at` say where in the frame the variables and the references to
/// captured variables begin, `frame_bytes` how large it is.
typedef struct T2Code {
    struct list_head link;
    const char *start;
    uint32_t native_size;
    uint64_t *places;
    uint32_t place_count;
    struct JSFunctionBytecode *b;
    T2IC *ics;
    T2Entry *entries;
    uint32_t ic_count;
    uint32_t entry_count;
    uint32_t word_count;
    bool uses_arguments;
    bool pure_args;
    bool small_frame;
    uint32_t held;
    uint32_t var_at;
    uint32_t refs_at;
    uint32_t frame_bytes;
    T2FrameHead head;
    uint64_t words[];
} T2Code;

enum { T2_THROWN = 1, T2_LEFT = 2 };

#ifndef T2_CALLS_BEFORE
#define T2_CALLS_BEFORE 40
#endif
#define T2_LOOPS_BEFORE 400

static bool t2_enabled = true;
static uint32_t t2_calls_before = T2_CALLS_BEFORE;

static JSValue t2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves);
static JSValue t2_call_copy(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, int argc, JSValue *argv);
static no_inline void t2_translate(JSContext *ctx, JSFunctionBytecode *b);
static void t2_made(JSContext *ctx, JSFunctionBytecode *b);
static const uint64_t *t2_entry(T2Code *code, uint32_t pc);
static void t2_free_code(JSRuntime *rt, T2Code *code);

/// Runs the second form from `at`, which is machine code or a list of operations. A sanitizer would look for a mark in front of it.
static inline __attribute__((always_inline, no_sanitize("function"))) JSValue t2_go(const T2Code *code, const void *at, JSValue *fp, JSContext *ctx, JSStackFrame *sf)
{
#ifdef T2_NATIVE
    return ((T2Op)(uintptr_t)at)(NULL, fp, ctx, sf);
#else
    return ((T2Op)(uintptr_t)*(const uint64_t *)at)(at, fp, ctx, sf);
#endif
}

#endif
