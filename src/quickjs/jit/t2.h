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

/// The size of the table that all places share.
#define T2_LOOKUP_BITS 10
#define T2_LOOKUPS (1 << T2_LOOKUP_BITS)

/// `holder` is NULL for the object itself. For a write that adds a property `next_shape` is the shape that it leads to.
typedef struct T2Way {
    JSShape *shape;
    JSObject *holder;
    JSShape *next_shape;
    uint32_t offset;
} T2Way;

/// One access to a property, and the shape that it saw first or often. `shape` and `next_shape` are counted. A way that looks at a
/// prototype is emptied as soon as any prototype changes, all are emptied before a collection. Other shapes are in the table that
/// all places share. `key` is the address of the name, NULL if it is a number. After `patience` answers from the table the shape
/// of that moment takes the place.
/// A literal keeps the shape that it ends with, and `offset` is the number of its properties. For the definitions of a literal
/// `back` is the distance to its place, `ends` marks the last one.
typedef struct T2IC {
    T2Way way;
    const uint8_t *pc;
    void *key;
    JSAtom atom;
    uint8_t patience;
    bool ends;
    uint16_t back;
} T2IC;
#define T2_PATIENCE 100

/// One place that asks a function which only looks (t2_looks.h) and jumps on what it says, like `if (is(value, Class))`: if the place knows the answer,
/// machine code jumps without reading the values and without a call (`ask`). The function and the second argument are captured variables, the first
/// one is a variable too.
///
/// What a place knows holds as long as JSRuntime.t2_changed is `stamp` and three captured variables hold what they held: these two, and `ref`, the
/// one that the function has read itself, with `seen_bits` and `seen_tag` in it. If it has read none, `ref` is one that never changes.
///
/// A kind of object is one number (t2_kind_of): its class in front of the address of its prototype. `kinds` are those that the function has said no to
/// and yes to; 0 is none. Whatever is compared here is counted, so no address comes back with another meaning. All places are emptied before a full
/// collection. An empty one has the stamp T2_NO_STAMP and no function. `nothing` is what the function has said to `null` and to `undefined`: 0 is not
/// known, 1 no, 2 yes. All other values have no kind.
///
/// `hits` counts how often the place held since it learned last. `waits` is for how many more questions that it cannot answer it does not try to learn,
/// `fruitless` how often in a row it has tried and learned nothing, or only by forgetting something else. `func_at` and `second_at` are the places of the
/// two variables in JSStackFrame.closure_refs, in bytes. `pc` is the end of the call, counted from the start of the bytecode: a debug build finds the
/// place by it.
enum { T2_KINDS = 4, T2_NO_STAMP = 1 };
typedef struct T2Question {
    uint64_t stamp;
    JSObject *func, *second;
    JSVarRef *ref;
    uint64_t seen_bits;
    int32_t seen_tag;
    uint32_t second_at;
    uint32_t hits;
    uint8_t waits, fruitless;
    uint8_t nothing[2];
    uint64_t kinds[T2_KINDS][2];
    uint32_t pc;
    uint32_t func_at;
} T2Question;
_Static_assert(sizeof(T2Question) == 128, "a place that asks takes two lines of memory");

/// What the table says about a shape and a name, for every place that sees it. The address of a name ends in three zeros, so the
/// last bits of `key` tell what for: a read, a write, a definition, a read that finds a getter. For a write and a definition
/// `holder` is the shape that they lead to, or NULL if the property is there. An entry holds a reference to its shape, to such a
/// shape, and to the name: only as long as a name lives its address belongs to one text.
typedef struct T2Known {
    JSShape *shape;
    void *holder;
    void *key;
    uint32_t offset;
    uint32_t atom;
} T2Known;
enum { T2_READ, T2_WRITE, T2_DEFINE, T2_GETTER = 4 };
/// The key under which a class has its entry for `instanceof`. No name has this address, and a place without a name has the key NULL,
/// which no entry has.
#define T2_CLASS_KEY ((void *)8)
/// Names that are longer than this are not kept, so that the table holds no large texts.
#define T2_LONGEST_NAME 128
/// In `atom`: no object of the chain has the property.
#define T2_ABSENT 0x80000000u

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
/// captured variables begin, `frame_bytes` how large it is. What a call reads and counts stands first, within 64 bytes: a new field goes
/// behind it, or each function that is called costs one more line of memory.
typedef struct T2Code {
    const char *start;
    T2FrameHead head;
    uint32_t held;
    uint32_t var_at;
    uint32_t refs_at;
    uint32_t frame_bytes;
    bool uses_arguments;
    bool pure_args;
    bool small_frame;
    /// Whether a call asks t2_looks.h for the answer first. Such a function has no small frame for the calls, so that nobody else is asked.
    bool only_looks;
    bool fits_small_frame;
    bool is_worth_looking;
    uint8_t look_modes;
    /// How many answers in a row were none for the table in front. From T2_FRONT_TRIES on that one is not asked, until there is one again.
    uint8_t look_behind;
    uint32_t look_hits;
    uint32_t look_misses;
    /// The one function object with this code that has answers. Where a second one comes, functions are made anew all the time.
    const JSObject *look_func;
    /// In JSRuntime.t2_codes. Code that has places which ask stands in front of all other.
    struct list_head link;
    struct T2Block *block;
    struct JSFunctionBytecode *b;
    T2IC *ics;
    T2Entry *entries;
    uint64_t *places;
    uint32_t place_count;
    uint32_t native_size;
    uint32_t ic_count;
    uint32_t entry_count;
    uint32_t word_count;
    /// Whether an answer of this function was ever kept. Else nobody looks for its answers when it stops being asked.
    bool has_answers;
    /// They lie behind the caches (t2_questions_of).
    uint32_t question_count;
    /// So many misses it has to have before its places are asked again what they have answered (t2_miss).
    uint32_t asks_places_at;
    uint64_t words[];
} T2Code;
_Static_assert(offsetof(T2Code, look_func) == 56, "what a call reads of the code lies within 64 bytes");

enum { T2_THROWN = 1, T2_LEFT = 2 };

#ifndef T2_CALLS_BEFORE
#define T2_CALLS_BEFORE 40
#endif
#define T2_LOOPS_BEFORE 400

/// Whether the JIT is on without LOKMA_JIT. A build says 0 where nobody has seen it run on a real machine (`jitIsOnBySwitch`).
#ifndef T2_IS_ON
#define T2_IS_ON 1
#endif

static bool t2_enabled = T2_IS_ON;
static uint32_t t2_calls_before = T2_CALLS_BEFORE;

static JSValue t2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves);
static JSValue t2_call_copy(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, int argc, JSValue *argv);
static no_inline void t2_translate(JSContext *ctx, JSFunctionBytecode *b, JSVarRef *const *refs);
static void t2_made(JSContext *ctx, JSFunctionBytecode *b);
static const uint64_t *t2_entry(T2Code *code, uint32_t pc);
static const uint64_t *t2_entry_near(T2Code *code, uint32_t pc, uint32_t *entered);
static JSValue t2_get_named(JSContext *ctx, JSValueConst object, JSAtom name);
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
