/// What compiled code calls, and what calls it.

/// Where the frame of a function lies in the frame of its code: a JSStackFrame, then arguments, variables and stack as the first JIT has them, then the
/// references to captured variables.
#define J2_FRAME_SIZE(b) ((sizeof(JSStackFrame) + ((b)->arg_count + (b)->var_count + (b)->stack_size + T2_ROOM) * sizeof(JSValue) + (b)->var_ref_count * sizeof(JSVarRef *) + 15) & ~(size_t)15)

/// The code of a function, as C calls it. `argv` has at least as many values as the function has parameters, and they stay with the caller. Behind the
/// number of arguments J2_IS_NEW says that `new` was called, with argv[-1], or if J2_IS_APART is there as well with what C has left in J2Runtime.new_target. So a long
/// list of arguments does not have to be copied for the one value in front of it.
typedef B2_CALLED JSValue J2Entry(JSValueConst *argv, uint64_t argc, JSValueConst this_obj, JSObject *function, JSContext *caller);
#define J2_IS_NEW (1ull << 32)
#define J2_IS_APART (1ull << 33)

/// What a place beside the code remembers: a shape, which it counts, and what a name leads to in it. A guard compares with `shape`, the rest was built
/// into the code. Without a shape it was emptied, and j2_fill() puts it back if everything is as it was.
typedef struct J2Place {
    JSShape *shape;
    JSObject *holder;
    /// The address of the shape when the code was made, its hash and how many names it had. Only to compare: it may be dead.
    const JSShape *was;
    uint32_t hash;
    int prop_count;
    /// J2_CALLS: the function that is entered, which the place holds like a shape.
    JSFunctionBytecode *function;
    /// Only one object has this shape.
    bool is_alone;
    /// J2_STEPS_FROM: the name is defined and not written, so no prototype has a say.
    bool defines;
    JSAtom atom;
    uint32_t offset;
    /// Which place of the code this is.
    uint16_t number;
    /// J2_GLOBALS and J2_VARIABLES: the shapes of the two objects of the realm that hold global names. `offset` is not used for these.
    /// J2_SHAPE: the shape is all that counts.
    /// J2_OBJECT: the shape that objects are born with. The place `offset` of the first JIT finds it again when it makes such an object.
    /// J2_CLASS: a function whose `prototype` lies at the lower half of `offset`, and that `instanceof` asks in the usual way.
    /// J2_STEPS_FROM: a new name leads from this shape to that of the place `offset`, which is J2_STEPS_TO.
    /// J2_NAME: there is no shape. The code compares with the address of the private name `atom`, which the place holds until the code is freed.
    /// J2_CALLS: there is no shape. The code has built in how many parameters the function has (`offset`) and whether it makes its `this` by itself (`is_alone`).
    uint8_t kind;
} J2Place;
enum { J2_READS, J2_WRITES, J2_GLOBALS, J2_VARIABLES, J2_SHAPE, J2_OBJECT, J2_CLASS, J2_STEPS_FROM, J2_STEPS_TO, J2_CALLS, J2_NAME };

/// A line of an exit, as small as it goes: which place of the frame, and where its value is now.
typedef struct J2Line {
    uint16_t slot;
    uint8_t what, from;
    int32_t value;
} J2Line;
enum {
    /// The place holds the value already, only its count is missing.
    J2_IS_GROWN,
    /// The argument with this number, which the caller holds.
    J2_IS_ARGUMENT,
    /// `value` is a whole number or something without a payload, `from` is the tag.
    J2_IS_NUMBER,
    /// The payload is in a register or spilled, `from` is the tag.
    J2_IS_PAYLOAD,
    /// The payload, and in the next line the tag.
    J2_IS_PAIR,
    /// The payload has the number `value` in the list of constants, `from` is the tag.
    J2_IS_WIDE,
    /// Nothing for the frame: the object whose shape was asked.
    J2_IS_ASKED,
    /// ... and it needs a count.
    J2_COUNTS = 16,
};

/// What a function may have at most: operations, and values in its frame (arguments, variables, stack, references to captured variables). `j2_may_compile` asks once,
/// before anything is made. The narrow fields rest on it: the slot of a line and of a lender, the depth of the stack, the number of a note, the lines of an exit,
/// of which a value takes two at most. J2_MOST_PLACES and J2_MOST_NAMES are asked where a place beside the code is made (j2_new_place).
enum { J2_MOST_WORDS = 4000, J2_MOST_VALUES = 4000, J2_MOST_PLACES = UINT16_MAX - 1, J2_MOST_NAMES = 1 << 24 };
static_assert(2 * J2_MOST_VALUES + 2 <= UINT16_MAX && J2_MOST_WORDS < UINT16_MAX && (int64_t)J2_MOST_NAMES * (int64_t)sizeof(JSProperty) <= INT32_MAX / 2, "too narrow");

typedef struct J2Exit {
    uint32_t first;
    uint16_t count;
    /// J2_BEFORE: the first JIT goes on at `at`, the distance from the start of its code. J2_THROWS: an exception, and `at` is how deep the stack is.
    uint8_t what;
    uint8_t taken;
    uint32_t at;
    /// The operation of the listing: its number, and what it is.
    uint32_t word;
    uint8_t op;
    /// The place that was asked, plus one, and where the object is whose shape was compared: in a register or spilled, or J2_ASKED_CONSTANT minus its number among the constants of the
    /// code, or J2_NOT_ASKED. If the place was only empty the code goes on behind the guard.
    uint16_t place;
    int16_t asked;
    uint32_t behind;
    /// The note that learns the kind of the value at the place `noted`, plus one. J2_IS_BEHIND: it is the one behind the operation, which the first JIT writes.
    uint32_t note;
    uint32_t noted;
} J2Exit;
enum { J2_BEFORE, J2_THROWS };
enum { J2_NOT_ASKED = -1, J2_ASKED_CONSTANT = -2 };
#define J2_IS_BEHIND UINT32_MAX

typedef struct J2Code {
    struct list_head link;
    T2Code *base;
    T2Block *block;
    J2Entry *entry;
    J2Exit *exits;
    J2Line *lines;
    int64_t *constants;
    J2Place *places;
    struct J2Code *next;
    uint32_t place_count, code_size;
    /// After so many exits the listing is compiled anew. Each time it takes twice as many, and the last code stays: 0.
    uint32_t exits_taken, exits_allowed;
    /// For the code of a loop the end of its jump back in the bytecode, NULL for the function itself.
    const uint8_t *round;
    /// Whether the frame is complete and `current_stack_frame` while the code runs.
    bool is_framed;
    /// Nobody enters it any more, and it must not hold anything.
    bool is_dead;
    int32_t frame_at;
    int32_t spill_at;
    /// So much of the stack has to be free when the code begins.
    uint32_t stack_bytes;
#ifdef J2_ASKS
    /// An address in the code whose block has been freed.
    uintptr_t dead_address;
#endif
} J2Code;

/// What is known about a listing from the times that it was compiled: how often each operation has had to leave, and how often it was tried.
typedef struct J2Past {
    J2Code *rounds;
    uint32_t polls;
    uint8_t tries, round_tries;
    /// How often the counter of interrupts was at its end at a call (j2_asks_loop).
    uint8_t asks;
    bool is_given_up;
    /// Only within j2_bury(): a frame of the listing stands on the stack.
    bool is_running;
    /// For each operation the exits since the last time, and behind these which of its ways it takes: 0 is the shortest, which trusts the most. Whoever had to
    /// leave takes the next one when the listing is compiled again, and never skips one.
    uint8_t fails[];
} J2Past;

/// The bit of T2_FLAGS_OF that says that an object can be called with `new`.
#define J2_IS_CONSTRUCTOR 0x0020

/// The layout of a plain object, and that of the list of its names for a loop: NULL if the layout of the object is that list itself (j2_is_list_of_names).
typedef struct J2Names {
    JSShape *of, *names;
} J2Names;
enum { J2_NAMES = 64, J2_WALKS = 8 };

/// What `j2_add` is told: which of its texts go over to it, and that the first one is a variable that gets the sum.
enum { J2_OWNS_A = 1, J2_OWNS_B = 2, J2_REPLACES = 4 };

/// A frame whose rest runs in the code of loops, one after the other. Whoever leaves such code and comes to a loop again puts the values back here and ends:
/// if it went on by itself, each time would lie on the stack above the one before, and a loop that leaves often would run out of it.
typedef struct J2Round {
    struct J2Round *outer;
    /// The values, the arguments first. Those are not to be freed if `borrowed`.
    JSValue *home, *end;
    bool borrowed;
    /// The frame that has left the code and goes on in the first JIT or in the interpreter.
    JSStackFrame *left;
} J2Round;

/// What code of a loop gives back if the frame goes on in the next one (J2Round). No value has this tag.
enum { J2_AGAIN = 100 };

typedef struct J2Runtime {
    /// The frame that goes on in the code of a loop, and that code.
    JSStackFrame *round_frame;
    J2Code *round_code;
    J2Round *in_round;
    /// Code that nobody calls any more. Some of it may still be running.
    struct list_head dead;
    size_t bytes;
    uint64_t exits, compiled;
    /// Only from j2_call() to the first lines of the code, where no script runs in between.
    JSValueConst new_target;
    /// The realm whose code has left last.
    JSContext *realm;
    /// Where a realm says that nobody has changed how a loop goes through an array: a byte, and the bit in it.
    uint32_t iterator_at;
    uint8_t iterator_bit;
    /// Emptied like the caches when a prototype changes and before a full collection.
    bool has_names;
    /// The texts of one letter that came out of longer ones.
    JSString *letters[256];
    J2Names names[J2_NAMES];
    /// The objects of walks that have ended, for the next ones: without object and layout, and nobody else has them. They go before each full collection.
    JSObject *walks[J2_WALKS];
    uint32_t walk_count;
#ifdef J2_ASKS
    /// Every address that is written into living code (ask.h).
    struct J2Address *addresses;
    uint32_t address_count, address_size;
    /// Which addresses may be among them, by their lower bits.
    uint8_t *may_have;
#endif
} J2Runtime;

/// At most so many bytes of code for a runtime, so many times for a listing, so many exits before it is compiled anew, and so many of one operation before that one is
/// taken for the reason.
enum { J2_ROOM = 12 << 20, J2_MOST_TRIES = 16, J2_MOST_EXITS = 20, J2_LEAST_FAILS = 3, J2_RUNS_AGAIN = 60 };

/// So often has the host been asked in the loops of a listing before one of them gets code of its own. A test build takes 0, with a short JS_INTERRUPT_COUNTER_INIT:
/// then frames go from round to round all the time.
#ifndef J2_POLLS_BEFORE
#define J2_POLLS_BEFORE 2
#endif

static bool j2_is_write(int kind) { return kind == J2_WRITES || kind == J2_STEPS_FROM || kind == J2_STEPS_TO; }

static FILE *j2_log;

/// LOKMA_JIT2_LOG names a file that gets a line for each function that is compiled, and for the first exits of each place.
static void j2_read_log(void)
{
    const char *log = getenv("LOKMA_JIT2_LOG");
    if (log)
        j2_log = fopen(log, "a");
}

static void j2_forget_names(JSRuntime *rt);
static bool j2_is_kept(const JSContext *ctx, const JSShape *shape);
static JSValue j2_letter(JSContext *ctx, uint32_t letter, const uint8_t *pc);
static void j2_free_letters(JSRuntime *rt);
static J2Code *j2_compile(T2Code *code, const uint8_t *round);

static B2_CALLED JSValue j2_enter_any(JSValueConst *argv, uint64_t argc, JSValueConst this_obj, JSObject *function, JSContext *caller);

static J2Runtime *j2_runtime(JSRuntime *rt)
{
    if (rt->j2)
        return rt->j2;
    J2Runtime *made = js_mallocz_rt(rt, sizeof(J2Runtime));
    JSContext *empty = made ? js_mallocz_rt(rt, sizeof(JSContext)) : NULL;
    if (!empty) {
        js_free_rt(rt, made);
        return NULL;
    }
    init_list_head(&made->dead);
    empty->std_array_iterator = true;
    while (!((uint8_t *)empty)[made->iterator_at])
        made->iterator_at++;
    made->iterator_bit = ((uint8_t *)empty)[made->iterator_at];
    js_free_rt(rt, empty);
    return rt->j2 = made;
}

static J2Past *j2_past(JSRuntime *rt, T2Code *code)
{
    if (!code->past)
        code->past = js_mallocz_rt(rt, sizeof(J2Past) + 2 * (code->word_count / T2_WORDS + 1));
    return code->past;
}

static uint8_t *j2_steps_of(const T2Code *code) { return code->past->fails + code->word_count / T2_WORDS + 1; }

/// Before a listing is compiled: who has left takes his next way.
static void j2_take_steps(const T2Code *code)
{
    enum { LAST = 3 };
    uint8_t *steps = j2_steps_of(code);
    const bool is_last_time = code->past->tries >= J2_MOST_TRIES;
    for (uint32_t i = 0; i < code->word_count / T2_WORDS; i++) {
        if (code->past->fails[i] >= J2_LEAST_FAILS && steps[i] < LAST)
            steps[i]++;
        if (is_last_time && code->past->fails[i])
            steps[i] = LAST;
        code->past->fails[i] = 0;
    }
}

static void j2_empty_place(JSRuntime *rt, J2Place *place)
{
    JSShape *shape = place->shape;
    JSFunctionBytecode *function = place->function;
    place->shape = NULL;
    place->function = NULL;
    js_free_shape_null(rt, shape);
    if (function)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, function));
}

#ifdef J2_ASKS
enum { J2_MAY_HAVE = 1 << 24 };
/// An address that stands in the code, and who has written it.
typedef struct J2Address {
    uintptr_t at;
    J2Code *code;
} J2Address;

static void j2_forget_addresses(JSRuntime *rt, const J2Code *code)
{
    J2Runtime *own = rt->j2;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < own->address_count; i++)
        if (own->addresses[i].code != code)
            own->addresses[kept++] = own->addresses[i];
    own->address_count = kept;
}

/// A block is freed. If an address in it stands in living code, somebody has to have held it: the place that names it, which is empty then and lets nobody
/// pass, or the function itself, which dies too and is never entered again. So a place that is not empty is wrong now, everything else as soon as the code is
/// entered (j2_do_ask_entry).
static void j2_ask_freed(JSRuntime *rt, void *ptr, size_t size)
{
    const J2Runtime *own = rt->j2;
    bool may_have = size >= 4096;
    for (size_t at = 0; own && !may_have && at < size; at += 8)
        may_have = own->may_have && own->may_have[(((uintptr_t)ptr + at) >> 3) % J2_MAY_HAVE];
    if (!may_have)
        return;
    for (uint32_t i = 0; own && i < own->address_count; i++) {
        const J2Address *address = &own->addresses[i];
        if (likely(address->at - (uintptr_t)ptr >= size) || address->code->is_dead)
            continue;
        bool is_named = false;
        for (uint32_t k = 0; k < address->code->place_count; k++) {
            const J2Place *place = &address->code->places[k];
            if ((uintptr_t)place->was != address->at && (uintptr_t)place->holder != address->at)
                continue;
            is_named = true;
            if (place->shape) {
                fprintf(stderr, "jit2 asks: the block at %p is freed, and place %u of kind %d still names it\n", ptr, k, place->kind);
                abort();
            }
        }
        if (!is_named)
            address->code->dead_address = address->at;
    }
}

/// Whether a frame of the machine still returns into the code that is freed now.
static no_inline __attribute__((no_sanitize("address", "undefined"))) void j2_ask_buried(const J2Code *code)
{
    const uintptr_t *frame = __builtin_frame_address(0), from = (uintptr_t)code->entry;
    while (frame && !(frame[0] & 7) && frame[0] > (uintptr_t)frame && frame[0] - (uintptr_t)frame < 8 << 20) {
        if (frame[1] > from && frame[1] < from + code->code_size) {
            fprintf(stderr, "jit2 asks: code is freed that a frame still returns to\n");
            abort();
        }
        frame = (const uintptr_t *)frame[0];
    }
}
#endif

static void j2_free_code(JSRuntime *rt, J2Code *code)
{
#ifdef J2_ASKS
    j2_ask_buried(code);
    j2_forget_addresses(rt, code);
#endif
    for (uint32_t i = 0; i < code->place_count; i++) {
        j2_empty_place(rt, &code->places[i]);
        if (code->places[i].kind == J2_NAME)
            JS_FreeAtomRT(rt, code->places[i].atom);
    }
    rt->j2->bytes -= code->code_size;
    t2_native_freed(rt, code->block);
    js_free_rt(rt, code->exits);
    js_free_rt(rt, code);
}

/// The function that a listing belongs to.
static JSFunctionBytecode *j2_function_of(const T2Code *code) { return code->b->parts ? code->b->parts->list[0].code : code->b; }

/// Nobody enters the code any more. Its memory stays as long as a frame of its listing stands on the stack: that one may still come back to it.
static void j2_retire(JSRuntime *rt, J2Code *code)
{
    T2Code *base = code->base;
    if (!base)
        return;
    if (code->round) {
        J2Code **at = &base->past->rounds;
        while (*at != code)
            at = &(*at)->next;
        *at = code->next;
    } else {
        base->j2 = NULL;
        base->j2_entry = (void *)j2_enter_any;
    }
    for (uint32_t i = 0; i < code->place_count; i++)
        j2_empty_place(rt, &code->places[i]);
    code->is_dead = true;
    list_add_tail(&code->link, &rt->j2->dead);
}

/// Says to each listing of the stack whether it has a frame there. Code without a frame gets one before it calls anything (j2_link).
static void j2_mark_running(const JSRuntime *rt, bool is_running)
{
    for (const JSStackFrame *sf = rt->current_stack_frame; sf; sf = sf->prev_frame)
        if (T2_TAG(sf->cur_func) == JS_TAG_OBJECT && js_class_has_bytecode(JS_VALUE_GET_OBJ(sf->cur_func)->class_id) && sf->t2_code && sf->t2_code->past)
            sf->t2_code->past->is_running = is_running;
}

/// Frees code that nobody enters any more, but for that of a listing that is running. If the listing is gone its function is too, and nobody runs it.
static void j2_bury(JSRuntime *rt)
{
    struct list_head *el, *next;
    if (list_empty(&rt->j2->dead))
        return;
    j2_mark_running(rt, true);
    list_for_each_safe(el, next, &rt->j2->dead) {
        J2Code *code = list_entry(el, J2Code, link);
        if (code->base && code->base->past->is_running)
            continue;
        list_del(&code->link);
        j2_free_code(rt, code);
    }
    j2_mark_running(rt, false);
}

/// The listing dies, and with it everything that was made of it. Nobody runs it any more. The function itself dies too, or has died already in the same
/// collection: it must not be touched.
static void j2_free_past(JSRuntime *rt, T2Code *code)
{
    J2Past *past = code->past;
    if (code->j2) {
        j2_free_code(rt, code->j2);
        code->j2 = NULL;
    }
    while (past && past->rounds) {
        J2Code *round = past->rounds;
        past->rounds = round->next;
        j2_free_code(rt, round);
    }
    if (rt->j2) {
        struct list_head *el;
        list_for_each(el, &rt->j2->dead) {
            J2Code *dead = list_entry(el, J2Code, link);
            if (dead->base == code)
                dead->base = NULL;
        }
    }
    code->past = NULL;
    js_free_rt(rt, past);
}

static void j2_close(JSRuntime *rt)
{
    if (rt->j2)
        j2_bury(rt);
    j2_forget_names(rt);
    j2_free_letters(rt);
#ifdef J2_ASKS
    if (rt->j2) {
        free(rt->j2->addresses);
        free(rt->j2->may_have);
        rt->j2->may_have = NULL;
        rt->j2->addresses = NULL;
        rt->j2->address_count = 0;
    }
#endif
    js_free_rt(rt, rt->j2);
    rt->j2 = NULL;
}

static void j2_forget_places(JSRuntime *rt, J2Code *code, bool only_prototypes)
{
    for (uint32_t i = 0; i < code->place_count; i++)
        if (!only_prototypes || code->places[i].holder)
            j2_empty_place(rt, &code->places[i]);
}

static void j2_forget(JSRuntime *rt, T2Code *code, bool only_prototypes)
{
    if (code->j2)
        j2_forget_places(rt, code->j2, only_prototypes);
    for (J2Code *round = code->past ? code->past->rounds : NULL; round; round = round->next)
        j2_forget_places(rt, round, only_prototypes);
}

/// Whether an object has the shape that a place had when the code was made. The operations behind the guard take all of the shape for granted and not only the
/// name that was asked for, so another one that gives the same answer here will not do. The old shape may be dead and its address taken by another one, which
/// its hash and the number of its names tell. A shape that belongs to one object alone had no hash. Behind a guard for such a one every name is asked for by
/// itself (j2_ask_shape), so there it is enough that this name leads to the same. An object that tells of its changes (t2_looks.h) has a shape that compiled
/// code must not write by.
static bool j2_is_same_shape(const J2Place *place, const JSShape *shape)
{
    if (place->is_alone)
        return !(shape->is_watched && j2_is_write(place->kind));
    return shape == place->was && shape->is_hashed && shape->hash == place->hash && shape->prop_count == place->prop_count && !(shape->is_watched && j2_is_write(place->kind));
}

/// Whether a global name still leads to the same: to a property of the global object, or to a place that the object itself gives out.
static bool j2_is_same_global(JSContext *ctx, const J2Place *place)
{
    JSObject *vars = JS_VALUE_GET_OBJ(ctx->global_var_obj), *global = JS_VALUE_GET_OBJ(ctx->global_obj);
    JSProperty *pr;
    if (find_own_property1(vars, place->atom))
        return false;
    JSShapeProperty *prs = find_own_property(&pr, global, place->atom);
    if (prs)
        return !place->holder && !(prs->flags & JS_PROP_TMASK) && (uint32_t)((char *)pr - (char *)global->prop) == place->offset;
    const JSClassExoticMethods *em = global->is_exotic ? ctx->rt->class_array[global->class_id].exotic : NULL;
    return place->holder && em && em->get_own_value_slot && (void *)em->get_own_value_slot(ctx, ctx->global_obj, place->atom) == (void *)place->holder;
}

/// Whether what a place stood for when the code was made still holds for the object `p`. For a step `to` is the place of the layout that it leads to, and `next`
/// gets that layout. No script runs here.
static bool j2_still_holds(JSRuntime *rt, const J2Place *place, const J2Place *to, JSObject *p, JSShape **next)
{
    JSObject *holder = NULL;
    uint32_t offset = 0;
    bool is_absent;
    JSProperty *pr;
    JSShapeProperty *prs;

    if (!j2_is_same_shape(place, p->shape))
        return false;
    switch (place->kind) {
    case J2_SHAPE:
        if (place->is_alone)
            return false;
        break;
    case J2_GLOBALS: case J2_VARIABLES:
        if (!j2_is_same_global(rt->j2->realm, place))
            return false;
        break;
    case J2_CLASS: {
        T2IC asked = { .patience = 1 };
        const JSValue *prototype = t2_prototype_of(rt->j2->realm, p, &asked);
        const bool is_same = prototype && asked.way.offset == place->offset;
        t2_empty_way(rt, &asked.way);
        if (!is_same)
            return false;
        break;
    }
    case J2_STEPS_FROM: {
        bool hides;
        *next = find_hashed_shape_prop(rt, p->shape, place->atom, JS_PROP_C_W_E);
        if (!*next || !j2_is_same_shape(to, *next) || !t2_passes_names(p) || (!place->defines && !t2_may_hide(p->shape->proto, place->atom, &hides)))
            return false;
        break;
    }
    case J2_WRITES:
        prs = find_own_property(&pr, p, place->atom);
        if (!prs || (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) != JS_PROP_WRITABLE || (p->is_prototype && js_is_iteration_name(place->atom)) || (uint32_t)((char *)pr - (char *)p->prop) != place->offset)
            return false;
        break;
    default:
        if (!t2_find(p, place->atom, &holder, &offset, &is_absent)) {
            if (!is_absent)
                return false;
            holder = &t2_nothing;
        }
        if (holder != place->holder || offset != place->offset)
            return false;
        break;
    }
    return true;
}

/// Whether compiled code can enter a function by itself. It has been translated then, and stays so as long as it lives.
static bool j2_can_be_entered(const JSFunctionBytecode *b) { return b->func_kind == JS_FUNC_NORMAL && b->t2 && !b->t2->only_looks; }

/// An empty place of a call takes any function that the code can enter as it stands.
static bool j2_fill_call(J2Place *place, JSObject *p)
{
    if (place->function || p->class_id != JS_CLASS_BYTECODE_FUNCTION)
        return false;
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    if (!j2_can_be_entered(b) || b->arg_count != place->offset || b->is_derived_class_constructor != place->is_alone)
        return false;
    JS_REF_COUNT_INC(b);
    place->function = b;
    return true;
}

/// An empty place takes the shape of `p` again if everything is as it was.
static bool j2_fill(JSRuntime *rt, J2Place *place, JSObject *p)
{
    J2Place *to = place->kind == J2_STEPS_FROM ? place + ((int)place->offset - (int)place->number) : NULL;
    JSShape *next = NULL;

    if (place->kind == J2_CALLS)
        return j2_fill_call(place, p);
    if (place->shape || !j2_still_holds(rt, place, to, p, &next) || !t2_may_count(rt, p->shape))
        return false;
    bool hides = false;
    if (to && !place->defines && t2_may_hide(p->shape->proto, place->atom, &hides) && hides && !t2_remembers_hiding(rt, p->shape, place->atom, JS_PROP_C_W_E))
        return false;
    if (to && !to->shape) {
        if (!t2_may_count(rt, next))
            return false;
        JS_REF_COUNT_INC(next);
        to->shape = next;
    }
    rt->t2_hides |= hides;
    if (place->holder)
        rt->t2_uses_prototypes = true;
    JS_REF_COUNT_INC(p->shape);
    place->shape = p->shape;
    return true;
}

/// Where a read finds its value when the table that all places share does not say it, or NULL if only the first JIT can tell. `key` is the address of the
/// name. No script runs here.
static B2_CALLED no_inline const JSValue *j2_find(JSContext *ctx, void *key, JSObject *p)
{
    JSAtom atom = js_get_atom_index(ctx->rt, key);
    T2Way way;
    return __JS_AtomIsTaggedInt(atom) ? NULL : t2_find_shared(ctx, p, atom, key, &way, true);
}

/// Where the `prototype` of a class lies when the table does not say it, or NULL if only a script can tell what `instanceof` means there. The table learns it.
static B2_CALLED no_inline const JSValue *j2_find_prototype(JSContext *ctx, JSObject *type)
{
    JSShape *none = type->shape;
    T2IC asked = { .way.shape = none, .patience = 2 };
    return t2_prototype_of(ctx, type, &asked);
}

/// Reads and writes whose place has seen too much for a guard. They do all that the first JIT would do, scripts included, with the operands in registers. What they
/// give has a count of its own.
static B2_CALLED no_inline JSValue j2_get_all(JSContext *ctx, uint64_t payload, int64_t tag, T2IC *ic)
{
    const JSValue object = { .u.uint64 = payload, .tag = tag };
    if (tag == JS_TAG_OBJECT && ic->key) {
        const T2Known *known = t2_look(ctx->rt, JS_VALUE_GET_OBJ(object)->shape, ic->key);
        if (known)
            return js_dup(*t2_found_at(known->holder, known->offset, JS_VALUE_GET_OBJ(object)));
    }
    js_dup(object);
    const JSValue v = t2_get_slow(ctx, ctx->rt->current_stack_frame, object, ic);
    JS_FreeValueRT(ctx->rt, object);
    return v;
}

static B2_CALLED no_inline JSValue j2_length_all(JSContext *ctx, uint64_t payload, int64_t tag, T2IC *ic)
{
    return tag == JS_TAG_STRING ? js_int32(((JSString *)(uintptr_t)payload)->len) : j2_get_all(ctx, payload, tag, ic);
}

static B2_CALLED no_inline JSValue j2_element_all(JSContext *ctx, uint64_t payload, int64_t tag, uint64_t key, int64_t key_tag, const uint8_t *pc)
{
    const JSValue object = { .u.uint64 = payload, .tag = tag }, at = { .u.uint64 = key, .tag = key_tag };
    if (key_tag == JS_TAG_INT && tag == JS_TAG_STRING && (uint32_t)T2_INT(at) < JS_VALUE_GET_STRING(object)->len)
        return j2_letter(ctx, string_get(JS_VALUE_GET_STRING(object), T2_INT(at)), pc);
    if (key_tag == JS_TAG_INT && tag == JS_TAG_OBJECT) {
        const JSObject *p = JS_VALUE_GET_OBJ(object);
        if (p->class_id == JS_CLASS_ARRAY && p->fast_array && (uint32_t)T2_INT(at) < p->u.array.count)
            return js_dup(p->u.array.u.values[T2_INT(at)]);
    }
    js_dup(object);
    const JSValue v = t2_element_slow(ctx, ctx->rt->current_stack_frame, object, at, 0, pc);
    JS_FreeValueRT(ctx->rt, object);
    return v;
}

/// `ic` is one more for the definition of a property. The value goes over. Below 0 after an exception.
static B2_CALLED no_inline int j2_set_all(JSContext *ctx, uint64_t object, int64_t object_tag, uintptr_t ic, uint64_t payload, int64_t tag)
{
    return t2_set_slow(ctx, ctx->rt->current_stack_frame, (JSValue){ .u.uint64 = object, .tag = object_tag }, (JSValue){ .u.uint64 = payload, .tag = tag }, (T2IC *)(ic & ~(uintptr_t)1), ic & 1 ? T2_DEFINE : T2_WRITE);
}

/// The frame has the position already.
static B2_CALLED no_inline int j2_set_element_all(JSContext *ctx, JSObject *p, uint64_t key, int64_t key_tag, uint64_t payload, int64_t tag)
{
    JSStackFrame *sf = ctx->rt->current_stack_frame;
    return t2_set_element_slow(ctx, sf, JS_MKPTR(JS_TAG_OBJECT, p), (JSValue){ .u.uint64 = key, .tag = key_tag }, (JSValue){ .u.uint64 = payload, .tag = tag }, 0, sf->cur_pc);
}

/// `object.#name` of any value, with all that the first JIT would do for it.
static B2_CALLED no_inline JSValue j2_private_get_all(JSContext *ctx, uint64_t payload, int64_t tag, uint64_t name, int64_t name_tag, T2IC *ic)
{
    return t2_private_get_slow(ctx, ctx->rt->current_stack_frame, (JSValue){ .u.uint64 = payload, .tag = tag }, (JSValue){ .u.uint64 = name, .tag = name_tag }, ic);
}

/// Where the private field `name` of an object lies when the place does not say it, or NULL if it has none or `name` is no name yet. No script runs here.
static B2_CALLED no_inline const JSValue *j2_find_private(JSContext *ctx, JSObject *p, void *name, T2IC *ic) { return name ? t2_find_private(ctx, p, name, ic) : NULL; }

/// `object.#name = value` of an object. `ic` is one more for a new field. The value goes over. A variable that has no private name yet has no payload either.
static B2_CALLED no_inline int j2_private_set_all(JSContext *ctx, JSObject *p, uint64_t name, uintptr_t ic, uint64_t payload, int64_t tag)
{
    const JSValue key = { .u.uint64 = name, .tag = name ? JS_TAG_SYMBOL : JS_TAG_UNINITIALIZED };
    return t2_private_set_slow(ctx, ctx->rt->current_stack_frame, JS_MKPTR(JS_TAG_OBJECT, p), key, (JSValue){ .u.uint64 = payload, .tag = tag }, (T2IC *)(ic & ~(uintptr_t)1), ic & 1 ? T2_DEFINE : T2_WRITE);
}

/// `list[index] = value` right behind the last element of a plain list that has room, or false.
static B2_CALLED no_inline int j2_append(JSContext *ctx, JSObject *p, uint32_t index, uint64_t payload, int64_t tag)
{
    if (index != p->u.array.count || p->shape != ctx->array_shape || !p->fast_array || !p->extensible || !ctx->std_array_prototype || T2_TAG(p->prop[0].u.value) != JS_TAG_INT
        || index >= INT32_MAX || (uint32_t)T2_INT(p->prop[0].u.value) != index || (index >= p->u.array.u1.size && expand_fast_array(ctx, p, index + 1))) {
        if (JS_HasException(ctx))
            JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    p->u.array.u.values[index] = (JSValue){ .u.uint64 = payload, .tag = tag };
    p->u.array.count = index + 1;
    p->prop[0].u.value = js_int32(index + 1);
    return true;
}

/// The step to a new name for an object whose properties have no room for it. `next` is where the name leads. It takes the value over.
static B2_CALLED no_inline int j2_add_with_room(JSContext *ctx, JSObject *p, JSShape *next, uint64_t payload, int64_t tag)
{
    return t2_add_known(ctx, p, next, (JSValue){ .u.uint64 = payload, .tag = tag });
}

/// Whether a name leads to anything in an object: 0 no, 1 to a property of its own, 2 to one of a prototype, -1 if only a script or the first JIT can tell.
static B2_CALLED no_inline int j2_whose(JSContext *ctx, void *key, JSObject *p)
{
    JSAtom atom = js_get_atom_index(ctx->rt, key);
    T2Way way;
    if (__JS_AtomIsTaggedInt(atom) || !t2_find_shared(ctx, p, atom, key, &way, true))
        return -1;
    return way.holder == &t2_nothing ? 0 : way.holder ? 2 : 1;
}

/// The object of a literal whose shape is known. It takes the values over.
static B2_CALLED no_inline JSValue j2_object_of(JSContext *ctx, JSShape *shape, const JSValue *values) { return js_new_object_of_values(ctx, shape, values); }
static B2_CALLED no_inline JSValue j2_new_object(JSContext *ctx) { return JS_NewObject(ctx); }
static B2_CALLED no_inline JSValue j2_list_of(JSContext *ctx, const JSValue *values, int count) { return js_new_array_of_values(ctx, count, values); }

/// What is remembered of the answer of a function with two arguments that only looks, or a value without a tag that a script knows. Its payload is 1 if the
/// function does not only look any more and has code of its own: then the place is better off with a direct call. The arguments stay with the
/// caller and need no counts: nothing is let go of, made or run here.
static B2_CALLED no_inline JSValue j2_front_answer(JSContext *ctx, JSObject *f, uint64_t first, int64_t first_tag, uint64_t second, int64_t second_tag)
{
    const JSValue argv[] = { { .u.uint64 = first, .tag = first_tag }, { .u.uint64 = second, .tag = second_tag } };
    const T2Looks *looks = t2_look_state(ctx->rt)->looks;
    const T2Fast *e = NULL;
    T2Code *code;

    if (unlikely(f->class_id != JS_CLASS_BYTECODE_FUNCTION || !(code = f->u.func.function_bytecode->t2) || !looks))
        return JS_MKVAL(JS_TAG_UNINITIALIZED, 0);
    if (unlikely(!code->only_looks))
        return JS_MKVAL(JS_TAG_UNINITIALIZED, code->j2 != NULL);
    if (likely(first_tag == JS_TAG_OBJECT && second_tag == JS_TAG_OBJECT))
        e = t2_ask_front_of_two(ctx->rt, looks, f, JS_VALUE_GET_OBJ(argv[0]), JS_VALUE_GET_OBJ(argv[1]));
    if (!e && !(e = t2_ask_front(ctx->rt, f, code, 2, argv)))
        return JS_MKVAL(JS_TAG_UNINITIALIZED, 0);
    T2_TAKES(LOOKED);
    return t2_take_front(ctx, f, code, 2, argv, e);
}

static B2_CALLED no_inline void j2_free(JSContext *ctx, uint64_t payload, int64_t tag)
{
    js_free_value_rt(ctx->rt, (JSValue){ .u.uint64 = payload, .tag = tag });
}
static B2_CALLED no_inline int j2_truth(JSContext *ctx, uint64_t payload, int64_t tag) { return JS_ToBool(ctx, (JSValue){ .u.uint64 = payload, .tag = tag }); }
static B2_CALLED no_inline int j2_same(JSContext *ctx, uint64_t a, int64_t tag_a, uint64_t b, int64_t tag_b)
{
    return js_strict_eq(ctx, (JSValue){ .u.uint64 = a, .tag = tag_a }, (JSValue){ .u.uint64 = b, .tag = tag_b });
}
static B2_CALLED no_inline int j2_same_text(JSContext *ctx, JSString *a, JSString *b) { return t2_same_text(a, b); }
static B2_CALLED no_inline int j2_is_type(JSContext *ctx, uint64_t payload, int64_t tag, JSAtom type)
{
    return js_operator_typeof(ctx, (JSValue){ .u.uint64 = payload, .tag = tag }) == (int)type;
}

#if defined(J2_TALLY) || defined(J2_SHOWS) || defined(J2_ASKS)
/// Whether these are the bits of a value: a tag that exists, something alive behind a pointer, and 0 behind `null` and `undefined`.
static bool j2_is_sound(JSValue v)
{
    const int64_t tag = v.tag;
    if (tag < JS_TAG_FIRST || tag > JS_TAG_FLOAT64)
        return false;
    if (tag < 0)
        return (uintptr_t)v.u.ptr >= 4096 && JS_REF_COUNT(v.u.ptr) > 0;
    return (tag != JS_TAG_NULL && tag != JS_TAG_UNDEFINED) || !(uint32_t)v.u.uint64;
}

/// Who called whom, for a message.
static const char *j2_say_frames(const JSStackFrame *sf)
{
    static char text[1200];
    int at = 0;
    text[0] = 0;
    for (int i = 0; i < 7 && sf && at < 1000; i++, sf = sf->prev_frame) {
        if (T2_TAG(sf->cur_func) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(sf->cur_func)->class_id != JS_CLASS_BYTECODE_FUNCTION) {
            at += snprintf(text + at, sizeof(text) - at, " < C");
            continue;
        }
        const JSFunctionBytecode *b = js_code_of(sf);
        char name[128];
        at += snprintf(text + at, sizeof(text) - at, " < %s:%d%s%s at %d argv %p fp %p", JS_AtomGetStrRT(b->realm->rt, name, sizeof(name), b->func_name), b->line_num, sf->t2_code && sf->t2_code->j2 ? " (2)" : "", b->parts ? "+" : "",
            sf->cur_pc ? (int)(sf->cur_pc - b->byte_code_buf) : -1, (void *)sf->t2_argv, (void *)sf->arg_buf);
    }
    return text;
}
#endif

#ifdef J2_TALLY
/// For whoever looks for what is worth to be done in the code itself: how often each operation came here. For programs with one thread: workers count into the same
/// numbers and lose some. When the table of exits is full, new ones are left out.
static uint64_t j2_counts[T2O_COUNT], j2_counts_of_helpers[T2H_COUNT];
static struct { char name[40]; uint32_t line, word; const char *op; uint64_t times; } j2_exits_at[4096];
static void j2_count_exit(const char *name, uint32_t line, uint32_t word, const char *op)
{
    uint32_t i = (line * 31 + word * 7919 + (uint8_t)name[0]) % 4096;
    int steps = 0;
    while (j2_exits_at[i].times && (j2_exits_at[i].line != line || j2_exits_at[i].word != word || strncmp(j2_exits_at[i].name, name, 39))) {
        if (++steps == 4096)
            return;
        i = (i + 1) % 4096;
    }
    if (!j2_exits_at[i].times++) {
        strncpy(j2_exits_at[i].name, name, 39);
        j2_exits_at[i].line = line, j2_exits_at[i].word = word, j2_exits_at[i].op = op;
    }
}
static __attribute__((destructor)) void j2_say_counts(void)
{
    FILE *to = getenv("J2_TALLY") ? fopen(getenv("J2_TALLY"), "w") : NULL;
    for (int i = 0; to && i < T2O_COUNT; i++)
        if (j2_counts[i])
            fprintf(to, "%llu\t%s\n", (unsigned long long)j2_counts[i], t2_names[i]);
    for (int i = 0; to && i < T2H_COUNT; i++)
        if (j2_counts_of_helpers[i])
            fprintf(to, "%llu\thelper %d\n", (unsigned long long)j2_counts_of_helpers[i], i);
    for (int i = 0; to && i < 4096; i++)
        if (j2_exits_at[i].times)
            fprintf(to, j2_exits_at[i].line >> 30 ? "%llu\tstep %s:%u %s a %u b %d\n" : "%llu\texit %s:%u %s@%u\n", (unsigned long long)j2_exits_at[i].times, j2_exits_at[i].name, j2_exits_at[i].line & ~(1u << 30), j2_exits_at[i].op, j2_exits_at[i].line >> 30 ? j2_exits_at[i].word >> 16 : j2_exits_at[i].word, (int16_t)j2_exits_at[i].word);
    if (to)
        fclose(to);
}
#endif

/// One operation of a listing, done in C with its operands in the frame. -1 after an exception, else whether it jumps.
static B2_CALLED no_inline int j2_step(JSContext *ctx, JSStackFrame *sf, const uint64_t *word)
{
    JSValue *fp = sf->arg_buf;
    const int32_t a = (int32_t)word[1], b = (int32_t)(word[1] >> 32), d = (int32_t)word[2];
    const uint32_t x = word[2] >> 32;
    const uint8_t *pc = (const uint8_t *)(uintptr_t)word[3];
    T2IC *ic = (T2IC *)(uintptr_t)word[3];
#ifdef J2_TALLY
    static uint64_t steps;
    j2_counts[word[0]]++;
    if (getenv("J2_TALLY")) {
        char where[128];
        const JSFunctionBytecode *listing = sf->t2_code->b;
        j2_count_exit(JS_AtomGetStrRT(ctx->rt, where, sizeof(where), listing->func_name), listing->line_num | 1u << 30, (uint32_t)(a / 16) << 16 | ((b / 16) & 0xffff), t2_names[word[0]]);
    }
    if (word[0] == T2O_helper)
        j2_counts_of_helpers[b]++;
    if (++steps % 100000 == 0 && getenv("J2_TALLY"))
        j2_say_counts();
#endif
#define J2_AT(offset) ((JSValue *)((char *)fp + (offset)))
#define J2_THREW(call) ((call) ? -1 : 0)
#define J2_BINARY(name, opcode) case T2O_##name##_ss: case T2O_##name##_si: return J2_THREW(t2_binary_slow(ctx, sf, fp, a, b, d, x, pc, opcode))
#define J2_COMPARE(name, opcode) \
    case T2O_j##name##_ss: case T2O_j##name##_si: return t2_compare_slow(ctx, sf, fp, a, b, x, pc, opcode); \
    case T2O_jn##name##_ss: case T2O_jn##name##_si: { int r = t2_compare_slow(ctx, sf, fp, a, b, x, pc, opcode); return r < 0 ? r : !r; } \
    case T2O_##name##_ss: { int r = t2_compare_slow(ctx, sf, fp, a, b, x, pc, opcode); if (r < 0) return r; *J2_AT(d) = js_bool(r); return 0; }
    switch (word[0]) {
    J2_BINARY(add, OP_add); J2_BINARY(sub, OP_sub); J2_BINARY(mul, OP_mul); J2_BINARY(div, OP_div); J2_BINARY(mod, OP_mod);
    J2_BINARY(and, OP_and); J2_BINARY(or, OP_or); J2_BINARY(xor, OP_xor); J2_BINARY(shl, OP_shl); J2_BINARY(sar, OP_sar); J2_BINARY(shr, OP_shr);
    case T2O_pow: return J2_THREW(t2_binary_slow(ctx, sf, fp, a, b, d, x, pc, OP_pow));
    J2_COMPARE(lt, OP_lt) J2_COMPARE(lte, OP_lte) J2_COMPARE(gt, OP_gt) J2_COMPARE(gte, OP_gte) J2_COMPARE(eq, OP_eq) J2_COMPARE(seq, OP_strict_eq)
    case T2O_jand_si: return t2_and_slow(ctx, sf, fp, a, b, x, pc);
    case T2O_jnand_si: { int r = t2_and_slow(ctx, sf, fp, a, b, x, pc); return r < 0 ? r : !r; }
    case T2O_get: return J2_THREW(t2_far_get(ctx, sf, J2_AT(a), J2_AT(d), ic));
    case T2O_get_free: return J2_THREW(t2_far_get_free(ctx, sf, J2_AT(a), J2_AT(d), ic));
    case T2O_get_number: return J2_THREW(x & T2_X_OWNS_A ? t2_far_get_free(ctx, sf, J2_AT(a), J2_AT(d), ic) : t2_far_get(ctx, sf, J2_AT(a), J2_AT(d), ic));
    case T2O_length: return J2_THREW(t2_far_length(ctx, sf, J2_AT(a), J2_AT(d), ic, x & T2_X_OWNS_A));
    case T2O_set: return J2_THREW(t2_far_set(ctx, sf, J2_AT(a), J2_AT(b), ic, x & T2_X_OWNS_A));
    case T2O_define: return J2_THREW(t2_far_define(ctx, sf, J2_AT(a), J2_AT(b), ic));
    case T2O_get_var: return J2_THREW(t2_far_get_var(ctx, sf, J2_AT(d), ic, b));
    case T2O_element: return J2_THREW(t2_far_element(ctx, sf, J2_AT(a), J2_AT(b), J2_AT(d), x, pc));
    case T2O_ref_element: return J2_THREW(t2_far_element(ctx, sf, sf->closure_refs[b / (int)sizeof(JSVarRef *)]->pvalue, J2_AT(a), J2_AT(d), x, pc));
    case T2O_jref_element_null: return t2_far_element_null(ctx, sf, sf->closure_refs[b / (int)sizeof(JSVarRef *)]->pvalue, J2_AT(a), x, pc);
    case T2O_jnref_element_null: { int r = t2_far_element_null(ctx, sf, sf->closure_refs[b / (int)sizeof(JSVarRef *)]->pvalue, J2_AT(a), x, pc); return r < 0 ? r : !r; }
    case T2O_private_get: return J2_THREW(t2_far_private_get(ctx, sf, J2_AT(a), J2_AT(b), J2_AT(d), x, ic));
    case T2O_private_set: return J2_THREW(t2_far_private_set(ctx, sf, J2_AT(a), J2_AT(b), J2_AT(d), x, ic));
    case T2O_private_define: return J2_THREW(t2_far_private_define(ctx, sf, J2_AT(a), J2_AT(b), J2_AT(d), x, ic));
    case T2O_private_mark: return J2_THREW(t2_far_private_mark(ctx, sf, J2_AT(a), J2_AT(d), x, ic));
    case T2O_private_brand: return J2_THREW(t2_far_private_brand(ctx, sf, J2_AT(a), J2_AT(b), ic));
    case T2O_set_element: return J2_THREW(t2_far_set_element(ctx, sf, J2_AT(a), J2_AT(b), J2_AT(d), x, pc));
    case T2O_construct: return J2_THREW(t2_far_construct(ctx, sf, J2_AT(a), b, pc));
    case T2O_call: return J2_THREW(t2_far_call(ctx, sf, J2_AT(a), b, pc));
    case T2O_call_method: case T2O_prototype_of: case T2O_has_own: return J2_THREW(t2_far_call_method(ctx, sf, J2_AT(a), b, pc));
    case T2O_helper: case T2O_close_loc: return J2_THREW(t2_helpers[b](ctx, sf, J2_AT(a), pc));
    case T2O_object_from: return J2_THREW(t2_far_object_from(ctx, J2_AT(a), J2_AT(d), ic));
    case T2O_literal: return J2_THREW(t2_far_literal(ctx, J2_AT(d), ic));
    case T2O_new_object: return J2_THREW(t2_far_object(ctx, sf, J2_AT(d), pc));
    case T2O_loop_step: case T2O_append_turn: return t2_loop_step(ctx, sf, J2_AT(a), pc) < 0 ? -1 : 0;
    case T2O_jloop_step: case T2O_jno_loop: case T2O_jnext_map: case T2O_jnext_reduce: return t2_loop_step(ctx, sf, J2_AT(a), pc);
    case T2O_for_of_next: return J2_THREW(t2_for_of_next(ctx, sf, J2_AT(a), b, pc));
    case T2O_jdone: { int r = t2_for_of_next(ctx, sf, J2_AT(a), b, pc); return r < 0 ? -1 : T2_INT(J2_AT(a)[1]) != 0; }
    case T2O_jndone: { int r = t2_for_of_next(ctx, sf, J2_AT(a), b, pc); return r < 0 ? -1 : T2_INT(J2_AT(a)[1]) == 0; }
    case T2O_increment: return J2_THREW(t2_increment_slow(ctx, sf, J2_AT(a), b, pc));
    case T2O_in: case T2O_jin: case T2O_jnin: {
        int r = t2_in(ctx, sf, J2_AT(a), J2_AT(b), x, pc);
        if (r < 0 || word[0] != T2O_in)
            return r < 0 ? r : word[0] == T2O_jin ? r : !r;
        *J2_AT(d) = js_bool(r);
        return 0;
    }
    case T2O_instanceof: case T2O_jinstanceof: case T2O_jninstanceof: {
        int r = t2_instanceof(ctx, sf, J2_AT(a), J2_AT(b), x, ic);
        if (r < 0 || word[0] != T2O_instanceof)
            return r < 0 ? r : word[0] == T2O_jinstanceof ? r : !r;
        *J2_AT(d) = js_bool(r);
        return 0;
    }
    default: abort();
    }
#undef J2_BINARY
#undef J2_COMPARE
}

/// The fields of a frame that its code has not written: all but the function, `this`, the arguments, the realm of the caller, and whether `new` has called it.
static void j2_complete_frame(const J2Code *code, JSStackFrame *sf)
{
    const JSFunctionBytecode *b = code->base->b;
    JSValue *fp = (JSValue *)(sf + 1);
    JSObject *function = JS_VALUE_GET_OBJ(sf->cur_func);
    sf->cur_func = JS_MKPTR(JS_TAG_OBJECT, function);
    sf->arg_buf = fp;
    sf->var_buf = fp + b->arg_count;
    sf->var_refs = (JSVarRef **)(fp + b->arg_count + b->var_count + b->stack_size + T2_ROOM);
    sf->cur_pc = NULL;
    sf->var_ref_count = b->var_ref_count;
    sf->arg_count = b->arg_count;
    sf->is_strict_mode = b->is_strict_mode;
    sf->cur_gc_obj = NULL;
    sf->closure_refs = function->u.func.var_refs;
    sf->t2_code = code->base;
    for (int i = 0; i < b->var_ref_count; i++)
        sf->var_refs[i] = NULL;
}

/// The frame of a function that has done without one, for the length of a call on a rare way.
static B2_CALLED no_inline void j2_link(const J2Code *code, JSStackFrame *sf)
{
    JSRuntime *rt = code->base->b->realm->rt;
    j2_complete_frame(code, sf);
    sf->prev_frame = rt->current_stack_frame;
    rt->current_stack_frame = sf;
}

/// The values that a frame still holds go, and the frame with them.
static void j2_end_frame(JSRuntime *rt, JSStackFrame *sf, int from)
{
    const T2Code *base = sf->t2_code;
    if (sf->var_ref_count)
        t2_close_var_refs(rt, sf);
    for (uint32_t i = from; i < base->held; i++)
        JS_FreeValueRT(rt, sf->arg_buf[i]);
    rt->current_stack_frame = sf->prev_frame;
}

/// Closes the captured variables of a frame that returns.
static B2_CALLED no_inline void j2_close_refs(JSRuntime *rt, JSStackFrame *sf) { t2_close_var_refs(rt, sf); }

/// `new` has called the function.
static B2_CALLED no_inline void j2_mark_new(JSStackFrame *sf, uint64_t argc, const J2Runtime *own)
{
    sf->is_constructor = true;
    sf->t2_new_target = argc & J2_IS_APART ? own->new_target : ((JSValueConst *)sf->t2_argv)[-1];
}

static B2_CALLED no_inline JSValue j2_overflow(JSContext *ctx) { return JS_ThrowStackOverflow(ctx); }
/// The bits that an operation with bits takes from a number, for the ones that do not fit into 64.
static B2_CALLED no_inline int32_t j2_far_bits(uint64_t number)
{
    int32_t bits;
    JS_ToInt32Free(NULL, &bits, (JSValue){ .u.uint64 = number, .tag = JS_TAG_FLOAT64 });
    return bits;
}

static B2_CALLED no_inline int j2_poll(JSContext *ctx) { return js_counter_is_out(ctx); }

#ifdef LOKMA_PLANS
/// Compiled code that calls a function enters its machine code directly. While the calls of the function ask for a plan they go through C, where that is done.
static void j2_choose_entry(T2Code *code) { code->j2_entry = code->j2 && !code->asks_plans ? (void *)code->j2->entry : (void *)j2_enter_any; }
#endif

static void j2_judge_again(T2Code *code, uint32_t runs);
/// Code has left too often. It is thrown away, and after some more runs with notes the listing is compiled anew.
static no_inline void j2_think_again(JSRuntime *rt, J2Code *code)
{
    T2Code *base = code->base;
    bool is_round = code->round != NULL;
    j2_retire(rt, code);
    if (is_round)
        return;
    j2_judge_again(base, J2_RUNS_AGAIN);
}


#ifdef J2_TALLY
/// Behind each call: the frame of the function that has called is the current one again.
static B2_CALLED no_inline void j2_check_frame(JSStackFrame *sf, const T2Code *code, uint32_t word, void *callee)
{
    JSRuntime *rt = code->b->realm->rt;
    if (rt->current_stack_frame == sf)
        return;
    char name[128];
    fprintf(stderr, "jit2: behind operation %u of %s:%d another frame is the current one, stack%s\n", word, JS_AtomGetStrRT(rt, name, sizeof(name), code->b->func_name), code->b->line_num, j2_say_frames(rt->current_stack_frame));
    if (callee) {
        const JSFunctionBytecode *b = ((const JSObject *)callee)->u.func.function_bytecode;
        fprintf(stderr, "jit2: it has called %s:%d\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), b->line_num);
    }
    abort();
}
#endif

/// A guard has failed, or a function that was called has thrown. The frame gets what it would hold if the first JIT had come so far, and then that one
/// goes on, or the interpreter looks for the handler.
B2_CALLED B2Pair b2_take_exit(uint64_t *registers, void *owner, uint32_t number, char *frame)
{
    J2Code *code = owner;
    T2Code *base = code->base;
    J2Exit *exit = &code->exits[number];
    JSStackFrame *sf = (JSStackFrame *)(frame + code->frame_at);
    JSValue *fp = (JSValue *)(sf + 1), ret;
    JSRuntime *rt = base->b->realm->rt;

#define J2_VALUE_AT(place) ((place) < B2_SPILL ? registers[place] : *(uint64_t *)(frame + code->spill_at - 8 * ((place) - B2_SPILL)))
    registers[B2_GOES_ON] = 0;
    if (exit->place && !code->places[exit->place - 1].shape && !code->places[exit->place - 1].function && !code->is_dead) {
        J2Place *place = &code->places[exit->place - 1];
        JSContext *ctx = base->b->realm;
        JSObject *p = place->kind == J2_GLOBALS ? JS_VALUE_GET_OBJ(ctx->global_obj) : place->kind == J2_VARIABLES ? JS_VALUE_GET_OBJ(ctx->global_var_obj)
            : exit->asked >= 0 ? (JSObject *)(uintptr_t)J2_VALUE_AT(exit->asked) : exit->asked <= J2_ASKED_CONSTANT ? (JSObject *)(uintptr_t)code->constants[J2_ASKED_CONSTANT - exit->asked] : NULL;
        rt->j2->realm = ctx;
        const JSShape *born = place->kind != J2_OBJECT ? NULL : j2_is_kept(ctx, place->was) ? place->was : base->ics[place->offset].way.shape;
        if (born && j2_is_same_shape(place, born) && t2_may_count(rt, born)) {
            JS_REF_COUNT_INC(born);
            place->shape = (JSShape *)born;
        }
        if (place->kind == J2_OBJECT ? place->shape != NULL : p && j2_fill(rt, place, p)) {
            registers[B2_GOES_ON] = (uintptr_t)code->entry + exit->behind;
            return (B2Pair){ 0 };
        }
    }
    if (!code->is_framed)
        j2_link(code, sf);
    if (code->round)
        rt->j2->in_round->left = sf;
    for (const J2Line *line = &code->lines[exit->first], *end = line + exit->count; line < end; line++) {
        JSValue *to = &fp[line->slot];
        bool counts = line->what & J2_COUNTS;
        switch (line->what & ~J2_COUNTS) {
        case J2_IS_ASKED: continue;
        case J2_IS_GROWN: counts = true; break;
        case J2_IS_ARGUMENT: *to = ((JSValue *)sf->t2_argv)[line->value]; counts = true; break;
        case J2_IS_NUMBER: *to = JS_MKVAL((int8_t)line->from, line->value); break;
        case J2_IS_PAYLOAD: *to = (JSValue){ .u.uint64 = J2_VALUE_AT(line->value), .tag = (int8_t)line->from }; break;
        case J2_IS_PAIR: *to = (JSValue){ .u.uint64 = J2_VALUE_AT(line->value), .tag = (int64_t)J2_VALUE_AT(line[1].value) }; line++; break;
        case J2_IS_WIDE: *to = (JSValue){ .u.uint64 = code->constants[line->value], .tag = (int8_t)line->from }; break;
        }
        if (counts)
            js_dup(*to);
    }
#if defined(J2_TALLY) || defined(J2_SHOWS) || defined(J2_ASKS)
    for (const J2Line *line = &code->lines[exit->first], *end = line + exit->count; line < end; line++) {
        const JSValue v = fp[line->slot];
        const int tag = T2_TAG(v);
        if ((line->what & ~J2_COUNTS) == J2_IS_ASKED || (line > code->lines && (line[-1].what & ~J2_COUNTS) == J2_IS_PAIR && line[-1].slot == line->slot && line > &code->lines[exit->first]))
            continue;
        if (!j2_is_sound(v)) {
            char name[128];
            fprintf(stderr, "jit2: the exit of %s:%d at operation %u, %s, kind %d, leaves %p with the tag %d at place %d of %d, line %d from %d value %d, argv %p, below%s\n", JS_AtomGetStrRT(rt, name, sizeof(name), base->b->func_name), base->b->line_num, exit->word, t2_names[exit->op], exit->what, v.u.ptr, tag, line->slot, base->held, line->what, line->from, line->value, (void *)sf->t2_argv, j2_say_frames(sf->prev_frame));
            abort();
        }
    }
    if (!j2_is_sound(unsafe_unconst(sf->t2_new_target)) || !j2_is_sound(unsafe_unconst(sf->t2_this))) {
        fprintf(stderr, "jit2: an exit finds a `new.target` or a `this` that is no value, below%s\n", j2_say_frames(sf->prev_frame));
        abort();
    }
    for (uint32_t i = 0; i < base->held; i++) {
        const int tag = T2_TAG(fp[i]);
        if (!j2_is_sound(fp[i])) {
            char name[128];
            fprintf(stderr, "jit2: the exit of %s:%d at operation %u, %s, kind %d, finds %p with the tag %d at place %d of %d\n", JS_AtomGetStrRT(rt, name, sizeof(name), base->b->func_name), base->b->line_num, exit->word, t2_names[exit->op], exit->what, fp[i].u.ptr, tag, i, base->held);
            abort();
        }
    }
#endif
    bool has_learned = false;
    if (exit->note && exit->noted == J2_IS_BEHIND) {
        has_learned = !exit->taken || base->notes[exit->note - 1];
    } else if (exit->note && exit->noted < base->held) {
        const uint32_t kind = 1u << (T2_TAG(fp[exit->noted]) & 31);
        has_learned = !(base->notes[exit->note - 1] & kind);
        base->notes[exit->note - 1] |= kind;
    }
    if (exit->what == J2_THROWS) {
        sf->cur_sp = fp + base->held + exit->at;
        sf->t2_status = T2_THROWN;
        ret = t2_call_unwind(sf->t2_caller, sf, sf->is_constructor ? JS_CALL_FLAG_CONSTRUCTOR : 0, false, 0);
        return (B2Pair){ ret.u.uint64, ret.tag };
    }
    rt->j2->exits++;
#ifdef J2_TALLY
    char where[128];
    j2_count_exit(JS_AtomGetStrRT(rt, where, sizeof(where), base->b->func_name), base->b->line_num, exit->word, t2_names[exit->op]);
#endif
    if (exit->taken < UINT8_MAX)
        exit->taken++;
    if (unlikely(j2_log) && exit->taken < 3) {
        char name[128];
        fprintf(j2_log, "exit\t%s\t%d\t%u\t%s\n", JS_AtomGetStrRT(rt, name, sizeof(name), base->b->func_name), base->b->line_num, exit->word, t2_names[exit->op]);
        fflush(j2_log);
    }
    if (exit->op == T2O_raise || exit->op == T2O_leave)
        goto go_on;
    if (base->past && !has_learned && base->past->fails[exit->word] < UINT8_MAX)
        base->past->fails[exit->word]++;
    if (++code->exits_taken == code->exits_allowed && code->base)
        j2_think_again(rt, code);
go_on:
    ret = t2_go(base, base->base + exit->at, fp, base->b->realm, sf);
    if (likely(!JS_IsException(ret)))
        j2_end_frame(rt, sf, 0);
    else
        ret = t2_call_unwind(sf->t2_caller, sf, sf->is_constructor ? JS_CALL_FLAG_CONSTRUCTOR : 0, false, 0);
    return (B2Pair){ ret.u.uint64, ret.tag };
}

#if defined(J2_TALLY) && defined(__x86_64__)
__attribute__((used)) _Thread_local void *volatile j2_entered;
__attribute__((used)) _Thread_local volatile uint64_t j2_changed;
/// Enters code and looks whether it brings back the registers that belong to the caller.
__attribute__((naked, used)) static JSValue j2_enter_watched(JSValueConst *argv, uint64_t argc, JSValueConst this_obj, JSObject *function, JSContext *caller)
{
    __asm__("pushq %rbp\n movq %rsp, %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n subq $8, %rsp\n"
        "movq $0x1111, %rbx\n movq $0x2222, %r12\n movq $0x3333, %r13\n movq $0x4444, %r14\n movq $0x5555, %r15\n movq %fs:j2_entered@tpoff, %rax\n call *%rax\n"
        "xorl %ecx, %ecx\n cmpq $0x1111, %rbx\n je 1f\n orl $1, %ecx\n 1: cmpq $0x2222, %r12\n je 1f\n orl $2, %ecx\n 1: cmpq $0x3333, %r13\n je 1f\n orl $4, %ecx\n"
        "1: cmpq $0x4444, %r14\n je 1f\n orl $8, %ecx\n 1: cmpq $0x5555, %r15\n je 1f\n orl $16, %ecx\n 1: movq %rcx, %fs:j2_changed@tpoff\n"
        "leaq -40(%rbp), %rsp\n popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");
}
#endif
/// Goes into the code. A sanitizer would look for a mark in front of it.
static inline __attribute__((always_inline, no_sanitize("function"))) JSValue j2_go(J2Entry *entry, JSValueConst *argv, uint64_t argc, JSValueConst this_obj, JSObject *function, JSContext *caller)
{
    return entry(argv, argc, this_obj, function, caller);
}

/// Calls the code of a function. `argv` belongs to the caller, or goes over if `moves`.
static no_inline JSValue j2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves)
{
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    JSRuntime *rt = caller_ctx->rt;
    J2Entry *entry = b->t2->j2->entry;
    const JSValue *given = argv;
    uint64_t count = argc;
    JSValue ret;

    if (argc < b->arg_count) {
        if (unlikely(js_check_stack_overflow(rt, b->arg_count * sizeof(JSValue))))
            return moves ? t2_overflow_free(caller_ctx, argv, argc) : JS_ThrowStackOverflow(caller_ctx);
        JSValue *padded = alloca(b->arg_count * sizeof(JSValue));
        for (int i = 0; i < b->arg_count; i++)
            padded[i] = i < argc ? argv[i] : JS_UNDEFINED;
        given = padded;
    }
    if (flags & JS_CALL_FLAG_CONSTRUCTOR) {
        rt->j2->new_target = new_target;
        count |= J2_IS_NEW | J2_IS_APART;
    }
    if (!moves)
        JS_REF_COUNT_INC(p);
#if defined(J2_TALLY) && defined(__x86_64__)
    const JSStackFrame *current = rt->current_stack_frame;
    const uint64_t exits = rt->j2->exits;
    const J2Code *code = b->t2->j2;
    const bool framed = code->is_framed;
    j2_entered = (void *)entry;
    ret = j2_enter_watched(vc((JSValue *)given), count, this_obj, p, caller_ctx);
    if (j2_changed) {
        char name[128];
        fprintf(stderr, "jit2: %s:%d with %d operations changed the registers %x, framed %d, exits in between %d, result tag %d, code %p\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), b->line_num, (int)b->t2->word_count / 4, (int)j2_changed, framed, (int)(rt->j2->exits - exits), T2_TAG(ret), (void *)entry);
        abort();
    }
#else
    ret = j2_go(entry, vc((JSValue *)given), count, this_obj, p, caller_ctx);
#endif
#ifdef J2_ASKS
    if (T2_TAG(ret) != JS_TAG_EXCEPTION && !j2_is_sound(ret)) {
        char name[128];
        fprintf(stderr, "jit2 asks: %s:%d gives back something that is no value, tag %d\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), b->line_num, T2_TAG(ret));
        abort();
    }
#endif
#if defined(J2_TALLY) && defined(__x86_64__)
    if (rt->current_stack_frame != current) {
        char name[128];
        fprintf(stderr, "jit2: %s:%d with %d operations came back and left another frame, framed %d, exits in between %d, result tag %d, exits %u, stack%s\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), b->line_num, (int)b->t2->word_count / 4, framed, (int)(rt->j2->exits - exits), T2_TAG(ret), code->exits_taken, j2_say_frames(rt->current_stack_frame));
        abort();
    }
#endif
    if (!moves)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p));
    for (int i = 0; moves && i < argc; i++)
        JS_FreeValueRT(rt, argv[i]);
    return ret;
}

/// What compiled code calls for a function that has no code of its own yet, or none any more. One that only looks may have answered before.
static B2_CALLED JSValue j2_enter_any(JSValueConst *argv, uint64_t argc, JSValueConst this_obj, JSObject *function, JSContext *caller)
{
    JSValueConst new_target = argc & J2_IS_NEW ? argv[-1] : JS_UNDEFINED;
    const T2Code *code = function->u.func.function_bytecode->t2;
    JSValue answer;
    if (code && code->only_looks && !(argc & J2_IS_NEW) && t2_ask(caller, function, (uint32_t)argc, (const JSValue *)argv, &answer))
        return answer;
    return JS_CallInternal(caller, JS_MKPTR(JS_TAG_OBJECT, function), this_obj, new_target, (uint32_t)argc, argv, JS_CALL_FLAG_COPY_ARGV | (argc & J2_IS_NEW ? JS_CALL_FLAG_CONSTRUCTOR : 0));
}

static void *j2_entry_in_c(void) { return (void *)j2_enter_any; }

/// Whether the second compiler has anything to do with a listing at all.
static bool j2_may_compile(const T2Code *code)
{
    const JSFunctionBytecode *b = code->b;
    return j2_is_on && b->func_kind == JS_FUNC_NORMAL && !b->backtrace_barrier && code->word_count <= J2_MOST_WORDS * T2_WORDS
        && b->arg_count + b->var_count + b->stack_size + b->var_ref_count + T2_ROOM + 1 <= J2_MOST_VALUES;
}

/// What a listing was judged by has changed: it is judged again after so many more runs with notes. Whoever is in it goes on in it.
static void j2_judge_again(T2Code *code, uint32_t runs)
{
    code->waits_for_second = true;
    code->runs_left = runs;
    t2_run_from(j2_function_of(code), code, code->base);
}

/// A function does not only look any more, so nobody remembers its answers. If it was refused for that it gets another judgement.
static void j2_looks_no_more(T2Code *code)
{
    if (!j2_is_on || code->b->t2 != code || code->j2 || code->runs_left || code->waits_for_second)
        return;
    if (unlikely(j2_log)) {
        char name[128];
        fprintf(j2_log, "again\t%s\t%d\n", JS_AtomGetStrRT(code->b->realm->rt, name, sizeof(name), code->b->func_name), code->b->line_num);
    }
    j2_judge_again(code, j2_runs_before);
}

/// A listing has run often enough with notes.
static void j2_judge(T2Code *code)
{
    JSRuntime *rt = code->b->realm->rt;
    J2Past *past;
    enum { RUNS_WITHOUT_ROOM = 1 << 16 };

    if (!j2_may_compile(code) || code->only_looks || code->j2 || !j2_runtime(rt) || !(past = j2_past(rt, code)) || past->is_given_up) {
        if (unlikely(j2_log && j2_is_on)) {
            char name[128];
            fprintf(j2_log, "unfit\t%s\t%d\tkind %d looks %d words %d\n", JS_AtomGetStrRT(rt, name, sizeof(name), code->b->func_name), code->b->line_num, code->b->func_kind, code->only_looks, code->word_count / T2_WORDS);
        }
        return;
    }
    j2_bury(rt);
    if (rt->j2->bytes >= J2_ROOM) {
        j2_judge_again(code, RUNS_WITHOUT_ROOM);
        return;
    }
    if (++past->tries > J2_MOST_TRIES || !(code->j2 = j2_compile(code, NULL))) {
        past->is_given_up = true;
        return;
    }
    code->j2->exits_allowed = past->tries < J2_MOST_TRIES ? J2_MOST_EXITS << min_int(past->tries - 1, 10) : 0;
    code->j2_entry = (void *)code->j2->entry;
#ifdef LOKMA_PLANS
    j2_choose_entry(code);
#endif
}

/// The host was asked in a loop of the first JIT and lets it go on. After some such times the loop itself is compiled, and the frame goes over to it.
static bool j2_wants_round(JSContext *ctx, JSStackFrame *sf, const uint8_t *pc)
{
    enum { MOST_ROUNDS = 8, ROOM = 4096 };
    T2Code *code = sf->t2_code;
    JSRuntime *rt = ctx->rt;
    J2Past *past;
    J2Code *round;
    int count = 0;

    if (!j2_is_on || !code || !j2_may_compile(code) || code->b->var_ref_count || code->uses_arguments || sf->is_constructor || !j2_runtime(rt) || !(past = j2_past(rt, code)))
        return false;
    if (++past->polls <= J2_POLLS_BEFORE)
        return false;
    for (round = past->rounds; round && round->round != pc; round = round->next)
        count++;
    if (!round) {
        if (count >= MOST_ROUNDS || rt->j2->bytes >= J2_ROOM || past->round_tries >= 2 * MOST_ROUNDS)
            return false;
        past->round_tries++;
        round = j2_compile(code, pc);
        if (!round)
            return false;
        round->exits_allowed = J2_MOST_EXITS << min_int(past->round_tries, 7);
        round->next = past->rounds;
        past->rounds = round;
    }
    if (js_check_stack_overflow(rt, round->stack_bytes + ROOM))
        return false;
    rt->j2->round_frame = sf;
    rt->j2->round_code = round;
    return true;
}

/// The counter of interrupts was at its end at a call of a listing, so no loop was asked whether it wants code of its own. A loop with the same calls in each turn can
/// go on like that for ever, so the next question comes up to seven steps earlier, each time at another distance.
static void j2_asks_loop(JSContext *ctx, const JSStackFrame *sf)
{
    J2Past *past;
    if (j2_is_on && sf->t2_code && j2_may_compile(sf->t2_code) && (past = j2_past(ctx->rt, sf->t2_code)) && ctx->interrupt_counter > 8)
        ctx->interrupt_counter -= ++past->asks & 7;
}

static bool j2_begins_round(JSRuntime *rt, const JSStackFrame *sf) { return rt->j2 && rt->j2->round_frame == sf; }

/// The rest of a function, from the start of a loop on. Its arguments stay in the old frame, the code takes everything else over. Then the old frame ends.
/// If `borrowed` the arguments are those of the caller. A frame that has left the code of a loop itself only hands its values over (J2Round).
static no_inline JSValue j2_go_round(JSStackFrame *sf, bool borrowed)
{
    const T2Code *base = sf->t2_code;
    const JSFunctionBytecode *b = base->b;
    JSRuntime *rt = b->realm->rt;
    JSValue *fp = sf->var_buf - b->arg_count, ret;
    J2Round *outer = rt->j2->in_round, own = { .outer = outer, .home = fp, .end = sf->cur_sp, .borrowed = borrowed };

    rt->j2->round_frame = NULL;
    rt->current_stack_frame = sf->prev_frame;
    sf->cur_sp = NULL;
    if (outer && outer->left == sf) {
        assert(!borrowed);
        for (int i = outer->borrowed ? b->arg_count : 0; i < outer->end - outer->home; i++)
            JS_FreeValueRT(rt, outer->home[i]);
        memcpy(outer->home, fp, (own.end - fp) * sizeof(JSValue));
        outer->end = outer->home + (own.end - fp);
        outer->borrowed = false;
        return JS_MKVAL(J2_AGAIN, 0);
    }
    rt->j2->in_round = &own;
    do {
        own.left = NULL;
        ret = j2_go(rt->j2->round_code->entry, vc(fp), sf->t2_argc, sf->t2_this, JS_VALUE_GET_OBJ(sf->cur_func), sf->t2_caller);
    } while (T2_TAG(ret) == J2_AGAIN);
    rt->j2->in_round = outer;
    for (JSValue *at = own.borrowed ? fp + b->arg_count : fp; at < own.end; at++) {
        JS_FreeValueRT(rt, *at);
        *at = JS_UNDEFINED;
    }
    return ret;
}
