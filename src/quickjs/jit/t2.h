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
/// The checker of the tests runs functions in the interpreter for a while.
#ifndef T2_IS_BUILT
#define T2_IS_BUILT 1
#endif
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

/// The size of the table that all places share: it begins with the first one, and grows up to the last one when a program knows more (t2_grow_table).
#ifndef T2_LOOKUPS
#define T2_LOOKUPS 1024
#endif
#ifndef T2_MOST_LOOKUPS
#define T2_MOST_LOOKUPS 8192
#endif
/// The table grows when so many entries have come back that had found their places taken, between two full collections, in parts of its size (t2_comes_back).
#ifndef T2_CROWDED_PART
#define T2_CROWDED_PART 8
#endif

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

/// How often ways that hide a name of a prototype may be thrown away because a prototype has changed, until none is remembered any more, and how much of
/// that a full collection forgives.
#define T2_MOST_HIDES_LOST 32
#define T2_HIDES_FORGIVEN 8

/// Which function a call has met, a guess at the one that it meets most: the bytecode of one of a script, which the place holds until the next full collection, or for
/// any other one the address of `t2_no_script`. That one is not held: an object that dies with the call must not live on because of a note. `others` counts all
/// calls of another function since then and is kept when one of these takes the place, so that the compiler sees a call that meets several. A guess that is
/// wrong costs an exit and no result.
typedef struct T2Met {
    void *what;
    uint32_t times, others;
    /// Which function of the engine has been met, or `t2_no_script` if there were several.
    const void *engine;
} T2Met;
static char t2_no_script;
static inline bool t2_is_script(const void *what) { return what && what != &t2_no_script; }

/// What the table says about a shape and a name, for every place that sees it. The address of a name ends in three zeros, so the
/// last bits of `key` tell what for: a read, a write, a definition, a property that waits for a function to be bound, a read that finds a
/// getter. For a write and a definition `holder` is the shape that they lead to, or NULL if the property is there. For one that waits it is
/// always the shape with it. An entry holds a reference to its shape, to such a
/// shape, and to the name: only as long as a name lives its address belongs to one text.
typedef struct T2Known {
    JSShape *shape;
    void *holder;
    void *key;
    uint32_t offset;
    uint32_t atom;
} T2Known;
enum { T2_READ, T2_WRITE, T2_DEFINE, T2_BIND_LATE, T2_GETTER };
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

/// `at` is the distance from `base` of the code in bytes.
typedef struct T2Entry {
    uint32_t pc;
    uint32_t at;
} T2Entry;

/// `held` is the number of arguments and variables. `var_at` and `refs_at` say where in the frame the variables and the references to
/// captured variables begin, `frame_bytes` how large it is. What a call reads and counts stands first, within 64 bytes: a new field goes
/// behind it, or each function that is called costs one more line of memory.
typedef struct T2Code {
    /// Where a call begins. That is `base`, where the runs are counted, until the function is judged, and from then on the operation behind.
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
    bool fits_small_frame : 1;
#ifdef LOKMA_PLANS
    /// Its calls ask for a plan first, see ../plans.
    bool asks_plans : 1;
#endif
    bool is_worth_looking : 1;
    /// How many answers in a row were none for the table in front. From T2_FRONT_TRIES on that one is not asked, until there is one again.
    uint8_t look_behind;
    uint16_t look_modes;
    uint32_t look_hits;
    uint32_t look_misses;
    /// The one function object with this code that has answers. Where a second one comes, functions are made anew all the time.
    const JSObject *look_func;
    struct list_head link;
    struct T2Block *block;
    struct JSFunctionBytecode *b;
    T2IC *ics;
    T2Entry *entries;
    const char *base;
    uint64_t *places;
    /// So many runs are still to come before t2_judge(). Nobody counts any more once it is 0.
    uint32_t runs_left;
    uint32_t place_count;
    uint32_t native_size;
    uint32_t ic_count;
    uint32_t entry_count;
    uint32_t word_count;
    /// Whether the function may stand in place of a call: 0 if nobody has asked yet, 1 yes, 2 no.
    uint8_t goes_in;
    /// How many of its runs have been watched since the last collection.
    uint8_t watched;
    bool has_calls;
    /// Known as soon as `goes_in` is.
    bool takes_rest;
    /// There was no room for a second listing when the function had run often enough.
    bool waits_for_room;
    /// The runs are counted for the second compiler.
    bool waits_for_second;
    /// A second listing has taken the function in.
    bool is_taken;
    /// Whether an answer of this function was ever kept. Else nobody looks for its answers when it stops being asked.
    bool has_answers;
    /// Where the notes lie that the second compiler reads, and how many. The first of them belong to the calls.
    T2Met *mets;
    uint32_t *notes;
    uint32_t met_count, note_count;
    /// What the second compiler has made of the listing, and what it remembers of earlier times (jit2/run.h).
    struct J2Code *j2;
    struct J2Past *past;
    /// Where code of the second compiler enters the function: the code in `j2`, or a function in C as long as there is none.
    void *j2_entry;
    uint64_t words[];
} T2Code;
_Static_assert(offsetof(T2Code, look_func) == 56, "what a call reads of the code lies within 64 bytes");

/// T2_ROUND: the frame stands at the start of a loop, which the second compiler has made (j2_go_round).
enum { T2_THROWN = 1, T2_LEFT = 2, T2_ROUND = 3 };

/// Which functions a call has met in watched runs. A call says nothing about that by itself, and it costs nothing that somebody wants to know: each call
/// asks anyway whether the counter of interrupts is at its end, and in a watched run it always is. So all calls take the rare way then, where they leave
/// a note, and what would have been taken from the counter is taken from `counter` here. A run is watched until it returns or has met T2_MOST_WATCHED
/// things that count. A collection ends it all.
typedef struct T2Note {
    /// The end of the call in the bytecode of its function, NULL if the place is free.
    const uint8_t *pc;
    /// The function that it has met most, which the note holds, and how often it was that one and how often another one since then.
    struct JSFunctionBytecode *met;
    uint32_t times, others;
} T2Note;
/// In place of the number of an entry (t2_entry_near()): the function waits in the middle of a watched run, which goes on when the function does. It is one
/// less each time, and behind T2_WATCHED_LAST that is over: a function that waits in a loop for as long as the program runs is not watched for so long.
#define T2_WATCHED_FRAME (UINT32_MAX - 1)
#define T2_WATCHED_LAST (T2_WATCHED_FRAME - 64)
enum { T2_NOTES = 512, T2_NOTE_TRIES = 4, T2_MOST_WATCHED = 2000 };
typedef struct T2Watch {
    /// The realm of the run that is watched now, or NULL.
    JSContext *ctx;
    int counter, left;
    /// Where the stack of the machine stood when the run began. Whoever stands higher has come back from it.
    uintptr_t begin;
    /// The frame that it began with. When an async function goes out, the next one stands where it stood, so the place on the stack does not end its run.
    const JSStackFrame *frame;
    T2Note notes[T2_NOTES + T2_NOTE_TRIES];
} T2Watch;

#ifndef T2_CALLS_BEFORE
#define T2_CALLS_BEFORE 40
#endif
#define T2_LOOPS_BEFORE 400
/// How often a function is entered in machine code before it is judged.
#ifndef T2_RUNS_BEFORE
#define T2_RUNS_BEFORE 1000
#endif

/// Whether the JIT is on without LOKMA_JIT. A build says 0 where nobody has seen it run on a real machine (`jitIsOnBySwitch`).
#ifndef T2_IS_ON
#define T2_IS_ON 1
#endif

static bool t2_enabled = T2_IS_ON;
static FILE *t2_log;
static uint32_t t2_calls_before = T2_CALLS_BEFORE;
static uint32_t t2_runs_before = T2_RUNS_BEFORE;
static bool t2_makes_second = true;
/// Before a function is judged so many of its runs are watched, one of every `t2_runs_apart`.
static uint32_t t2_runs_watched = T2_RUNS_BEFORE < 100 ? 1 : 8, t2_runs_apart = T2_RUNS_BEFORE < 100 ? 1 : 16;
/// So many runs of an async function lie between the last one that is watched and the judgement. What is called behind an `await` leaves its note only when
/// that run goes on, and in a server a run of its own stands there for each request that waits.
static uint32_t t2_runs_waited = 512;
/// So many bytes of bytecode may a function have that another listing has already, for each time its call runs in one run of the caller. A copy is cold
/// where the function itself is warm, and each byte is 35 to 40 of machine code: beyond this it costs more than the call.
static int t2_most_copy = 90;
/// For the machine code of all second listings of a runtime. Whoever is warm first takes from it and gives nothing back as long as he lives, so in a
/// server that has been asked for one thing something must be left for the next.
#ifndef T2_SECOND_ROOM
#define T2_SECOND_ROOM (2048 << 10)
#endif
static size_t t2_second_room = T2_SECOND_ROOM;

/// Whether the second compiler is on (jit2/). The listings get notes for it then. A function has run so often with notes before it is compiled.
#ifndef J2_IS_ON
#define J2_IS_ON 0
#endif
#ifndef J2_RUNS_BEFORE
#define J2_RUNS_BEFORE 300
#endif
static void *j2_entry_in_c(void);
static bool j2_is_on = J2_IS_ON;
static uint32_t j2_runs_before = J2_RUNS_BEFORE;

static JSValue t2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves);
static JSValue t2_call_copy(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, int argc, JSValue *argv);
static no_inline void t2_translate(JSContext *ctx, JSFunctionBytecode *b);
static void t2_made(JSContext *ctx, JSFunctionBytecode *b);
static const uint64_t *t2_entry(T2Code *code, uint32_t pc);
static const uint64_t *t2_entry_near(T2Code *code, uint32_t pc, uint32_t *entered);
static JSValue t2_get_named(JSContext *ctx, JSValueConst object, JSAtom name);
static void t2_free_code(JSRuntime *rt, T2Code *code);
static bool t2_can_have_second(const T2Code *code);
static no_inline void t2_make_second(T2Code *code);
static no_inline void t2_watch_on(T2Code *code, const JSStackFrame *sf);
static void t2_watch_no_more(JSRuntime *rt, const JSAsyncFunctionState *s);
static no_inline bool t2_run_kind(JSContext *ctx, JSStackFrame *sf, JSValue **sp, const uint8_t *kind, bool *jumps);

static void j2_forget(JSRuntime *rt, T2Code *code, bool only_prototypes);
static void j2_forget_names(JSRuntime *rt);
static void j2_free_walks(JSRuntime *rt);
static no_inline JSValue j2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves);
static void j2_judge(T2Code *code);
#ifdef LOKMA_PLANS
static void j2_choose_entry(T2Code *code);
#endif
static void j2_looks_no_more(T2Code *code);
#ifdef J2_TALLY
static const char *j2_say_frames(const JSStackFrame *sf);
#endif
static void j2_read_log(void);
static void j2_free_past(JSRuntime *rt, T2Code *code);
static bool j2_wants_round(JSContext *ctx, JSStackFrame *sf, const uint8_t *pc);
static bool j2_begins_round(JSRuntime *rt, const JSStackFrame *sf);
static void j2_asks_loop(JSContext *ctx, const JSStackFrame *sf);
static no_inline JSValue j2_go_round(JSStackFrame *sf, bool borrowed);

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
