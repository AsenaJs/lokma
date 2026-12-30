/// Bytecode to the second form. The stack is followed at build time: an entry is a value in its place, or only the name of
/// one (a variable, a small number, a text). A name becomes a value when a block ends, or when the variable changes.
/// A captured variable is read at once, but its value is only lent as long as nothing else can happen: see T2_LENT.

/// stencils.ts compiles the operations with a list that is not checked in yet.
#ifdef T2_LIST_FILE
#include T2_LIST_FILE
#else
#include "t2_list.h"
#endif

enum {
    T2O_none,
#define X_(name) T2O_##name,
    T2_LIST(X_)
#undef X_
    T2O_COUNT
};

static const char *const t2_names[T2O_COUNT] = {
#define X_(name) [T2O_##name] = #name,
    T2_LIST(X_)
#undef X_
};

#ifndef T2_NATIVE
static const T2Op t2_handlers[T2O_COUNT] = {
#define X_(name) [T2O_##name] = t2_op_##name,
    T2_LIST(X_)
#undef X_
};
#endif

/// T2_LENT is the value of a captured variable, in its place but without a count of its own. `value` is the number of the word that has put
/// it there. Before anything that could change a variable or free a value, that operation becomes the one that counts. So a lent value is
/// always the one that the variable still has.
enum { T2_IN_PLACE, T2_NAMED, T2_IMMEDIATE, T2_TEXT, T2_LENT };

typedef struct T2Value {
    uint8_t kind;
    int8_t tag;
    int32_t value;
    JSString *text;
    /// Under which name a value in its place was read last, if that is known. Only a hint.
    JSAtom name;
} T2Value;

enum { T2_IS_START = 1, T2_ONE_JUMP = 2, T2_MANY_JUMPS = 254 };
#define T2_NO_PLACE UINT32_MAX

/// An end behind the function, for jumps that take the answer of their question along: it puts `value` on the stack and goes on at `target`.
typedef struct T2End {
    int target;
    uint32_t place;
    bool value;
} T2End;
enum { T2_MOST_ENDS = 64 };

/// What holds at an instruction on every way that leads there, a bit for each of the first 64 arguments and variables. Both are facts about the
/// bytecode, so they hold too where the interpreter has run the part before.
typedef struct T2Facts {
    /// The variable has been born: nobody has to ask any more.
    uint64_t known;
    /// Nothing has written the variable since the function began, so it holds nothing that has a count.
    uint64_t empty;
} T2Facts;

typedef struct T2Builder {
    JSContext *ctx;
    JSFunctionBytecode *b;
    const uint8_t *code;
    int length;
    int first_stack;
    uint16_t *level;
    int32_t *catch_at;
    /// Not 0 where a block starts, and only there the interpreter can hand over: T2_IS_START behind a jump or a suspension, and
    /// T2_ONE_JUMP for each jump that leads there. T2_MANY_JUMPS are not counted any more.
    uint8_t *starts;
    /// Where the jump that t2_jump_after() has found last leads in the bytecode.
    int was_target;
    T2End ends[T2_MOST_ENDS];
    int end_count;
    uint32_t *places;
    T2Facts *facts;
    uint8_t *checked;
    T2Facts now;
    /// Where the words of the block begin that is being made.
    uint32_t block_word;
    uint64_t *words;
    uint32_t word_count, word_size;
    uint32_t (*jumps)[2];
    uint32_t jump_count, jump_size;
    T2IC *ics;
    uint32_t ic_count, ic_size;
    T2Value *stack;
    int depth;
    bool failed, uses_arguments, writes_arg, has_calls;
    int spread;
    /// For each definition of a literal the number of its cache and, in the last bit, whether it is the last one.
    uint32_t *literals;
    /// How many notes there are for the second compiler, of calls and of values.
    uint32_t met_count, note_count;
    /// How deep the stack is behind each instruction and at the start of each block: a number of words, a depth, whether a block starts there, and how
    /// much of the stack there is up to the mark of the innermost handler. Only if somebody asks for it.
    uint32_t (*depths)[4];
    uint32_t depth_count, depth_size;
    bool wants_depths;
    /// Whether the second compiler may ever have a use for the listing. Only then it has notes.
    bool has_notes;
    int entries;
} T2Builder;

/// A test looks here at the operations that a function becomes.
#ifndef T2_MAKES
#define T2_MAKES(builder)
#endif

static bool t2_translates_all;

static bool t2_grow(T2Builder *t, void **array, uint32_t *size, uint32_t wanted, size_t item)
{
    if (wanted <= *size)
        return true;
    uint32_t bigger = max_int(wanted, *size * 2 + 64);
    void *grown = js_realloc_rt(t->ctx->rt, *array, bigger * item);
    if (!grown) {
        t->failed = true;
        return false;
    }
    *array = grown;
    *size = bigger;
    return true;
}

static int t2_size_of(const uint8_t *pc) { return short_opcode_info(*pc).size; }

static void t2_stack_change(const uint8_t *pc, int *pops, int *pushes)
{
    const JSOpCode *info = &short_opcode_info(*pc);
    *pops = info->n_pop;
    *pushes = info->n_push;
    if (info->fmt == OP_FMT_npop || info->fmt == OP_FMT_npop_u16)
        *pops += get_u16(pc + 1);
    else if (info->fmt == OP_FMT_npopx)
        *pops += *pc - OP_call0;
}

/// The target of a jump, or -1.
static int t2_target_of(const uint8_t *code, int at)
{
    switch (code[at]) {
    case OP_if_true: case OP_if_false: case OP_goto: case OP_catch: case OP_gosub: return at + 1 + (int32_t)get_u32(code + at + 1);
    case OP_goto16: return at + 1 + (int16_t)get_u16(code + at + 1);
    case OP_if_true8: case OP_if_false8: case OP_goto8: return at + 1 + (int8_t)code[at + 1];
    case OP_inlined: return t2k_jumps(code + at + 1) ? at + 2 + get_i32(code + at + 2) : -1;
    default: return -1;
    }
}

static bool t2_ends_block(int opcode)
{
    switch (opcode) {
    case OP_tail_call: case OP_tail_call_method: case OP_return: case OP_return_undef: case OP_return_async: case OP_throw: case OP_throw_error:
    case OP_ret: case OP_goto: case OP_goto8: case OP_goto16:
        return true;
    default:
        return false;
    }
}

static bool t2_is_refused(const uint8_t *pc)
{
    switch (*pc) {
    case OP_with_get_var: case OP_with_put_var: case OP_with_delete_var: case OP_with_make_ref: case OP_with_get_ref: case OP_with_get_ref_undef:
    case OP_eval: case OP_apply_eval: case OP_using_dispose_init: case OP_using_dispose: case OP_using_dispose_async: case OP_using_dispose_merge:
    case OP_using_dispose_end: case OP_using_check:
        return true;
    case OP_special_object:
        return pc[1] == OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS;
    default:
        return false;
    }
}

/// One jump more or less leads to `to`. When none is left and the way before goes on there, no block starts there.
static void t2_count_jump(T2Builder *t, int to, int change)
{
    if (t->starts[to] < T2_MANY_JUMPS)
        t->starts[to] += change * T2_ONE_JUMP;
}

/// The depth of the stack in front of each instruction, by the rules of compute_stack_size(). False if there is something in
/// the function that only the interpreter can do.
static bool t2_measure(T2Builder *t)
{
    const uint8_t *code = t->code;
    int *work = js_malloc_rt(t->ctx->rt, sizeof(int) * (t->length + 1)), count = 0;

    assert(code != js_unread_listing);
    if (!work)
        return false;
    memset(t->level, 0xff, sizeof(uint16_t) * t->length);
#define VISIT(to, depth_, catch_) do { int to_ = (to); if (t->level[to_] == 0xffff) { t->level[to_] = (depth_); t->catch_at[to_] = (catch_); work[count++] = to_; } } while (0)
    VISIT(0, 0, -1);
    while (count) {
        int at = work[--count], depth = t->level[at], catch_at = t->catch_at[at], op = code[at], pops, pushes, target = t2_target_of(code, at);
        if (t2_is_refused(code + at)) {
            js_free_rt(t->ctx->rt, work);
            return false;
        }
        switch (op) {
        case OP_put_arg: case OP_set_arg:
        case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3:
        case OP_set_arg0: case OP_set_arg1: case OP_set_arg2: case OP_set_arg3:
            t->writes_arg = true;
            break;
        }
        t2_stack_change(code + at, &pops, &pushes);
        depth += pushes - pops;
        if (op == OP_inlined) {
            if (target >= 0) {
                VISIT(target, depth, catch_at);
                t2_count_jump(t, target, 1);
                target = -1;
            }
            depth = t2k_depth(t->b, code + at + 1, depth);
            if (code[at + 1] == T2K_leave)
                catch_at = t->catch_at[t2k_part(t->b, code + at + 1)->start];
        }
        int closes = -1;
        switch (op) {
        case OP_drop: closes = depth; break;
        case OP_nip: case OP_nip1: closes = depth - 1; break;
        case OP_iterator_close: closes = depth + 2; break;
        }
        if (target >= 0) {
            VISIT(target, op == OP_gosub ? depth + 1 : depth, catch_at);
            t2_count_jump(t, target, 1);
        }
        if (op == OP_catch || op == OP_for_of_start || op == OP_for_await_of_start)
            catch_at = at;
        if (closes >= 0 && catch_at >= 0 && closes == t->level[catch_at] + (code[catch_at] != OP_catch))
            catch_at = t->catch_at[catch_at];
        if (op == OP_nip_catch) {
            depth = t->level[catch_at] + (code[catch_at] != OP_catch) + 1;
            catch_at = t->catch_at[catch_at];
        }
        if (t2_ends_block(op))
            continue;
        int next = at + t2_size_of(code + at);
        if (op == OP_gosub || op == OP_await || op == OP_yield || op == OP_yield_star || op == OP_async_yield_star || op == OP_initial_yield
            || op == OP_if_true || op == OP_if_false || op == OP_if_true8 || op == OP_if_false8 || op == OP_import)
            t->starts[next] |= T2_IS_START;
        VISIT(next, depth, catch_at);
    }
#undef VISIT
    js_free_rt(t->ctx->rt, work);
    return true;
}

/// Behind the arguments and variables of the frame come those of the functions that stand in place of a call: they lie on the stack, and no closure
/// takes them.
static bool t2_is_captured(T2Builder *t, int slot)
{
    return slot < t->first_stack && t->b->var_ref_count && (!t->b->vardefs || t->b->vardefs[slot].is_captured);
}

/// The place of the variable that an instruction reads or writes, or -1.
static int t2_variable_of(T2Builder *t, const uint8_t *pc)
{
    int op = *pc, args = t->b->arg_count;
    switch (op) {
    case OP_get_loc: case OP_put_loc: case OP_set_loc: case OP_set_loc_uninitialized: case OP_get_loc_check: case OP_put_loc_check: case OP_put_loc_check_init:
        return args + get_u16(pc + 1);
    case OP_get_arg: case OP_put_arg: case OP_set_arg: return get_u16(pc + 1);
    case OP_get_loc8: case OP_put_loc8: case OP_set_loc8: case OP_inc_loc: case OP_dec_loc: case OP_add_loc: return args + pc[1];
    case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3: return args + op - OP_get_loc0;
    case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3: return args + op - OP_put_loc0;
    case OP_set_loc0: case OP_set_loc1: case OP_set_loc2: case OP_set_loc3: return args + op - OP_set_loc0;
    case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3: return op - OP_get_arg0;
    case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3: return op - OP_put_arg0;
    case OP_set_arg0: case OP_set_arg1: case OP_set_arg2: case OP_set_arg3: return op - OP_set_arg0;
    default: return -1;
    }
}

static T2Facts t2_flow(T2Builder *t, const uint8_t *pc, T2Facts facts)
{
    int slot = t2_variable_of(t, pc);
    if (*pc == OP_inlined && pc[1] == T2K_enter) {
        const JSPart *part = t2k_part(t->b, pc + 1);
        for (int i = part->function_at + 1; i < part->stack_at && t->first_stack + i < 64; i++) {
            uint64_t own = 1ull << (t->first_stack + i);
            facts.known |= own;
            facts.empty = i > part->function_at + part->argc ? facts.empty | own : facts.empty & ~own;
        }
        return facts;
    }
    if (slot < 0 || slot >= 64)
        return facts;
    uint64_t bit = 1ull << slot;
    switch (*pc) {
    case OP_get_loc: case OP_get_loc8: case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3:
    case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
        break;
    case OP_set_loc_uninitialized: facts.known &= ~bit; break;
    case OP_get_loc_check: facts.known |= bit; break;
    case OP_put_loc: case OP_set_loc: case OP_put_loc8: case OP_set_loc8: case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3:
    case OP_set_loc0: case OP_set_loc1: case OP_set_loc2: case OP_set_loc3: case OP_put_loc_check: case OP_put_loc_check_init:
        facts.known |= bit;
        facts.empty &= ~bit;
        break;
    default: facts.empty &= ~bit; break;
    }
    return facts;
}

static T2Facts t2_both(T2Facts a, T2Facts b) { return (T2Facts){ a.known & b.known, a.empty & b.empty }; }

/// Adds what holds on one more way to `at`. Tells whether that has changed anything.
static bool t2_meet(T2Builder *t, int at, T2Facts facts)
{
    T2Facts old = t->facts[at], met = t2_both(old, facts);
    t->facts[at] = met;
    return met.known != old.known || met.empty != old.empty;
}

static void t2_find_facts(T2Builder *t)
{
    static const T2Facts nothing;
    const T2Facts first = { ~0ull, t->b->arg_count < 64 ? ~0ull << t->b->arg_count : 0 };
    bool changed = true;
    const uint8_t *code = t->code;

    memset(t->facts, 0xff, sizeof(T2Facts) * t->length);
    for (int round = 0; changed; round++) {
        T2Facts facts = first;
        bool falls = true;
        changed = false;
        for (int at = 0; at < t->length; at += t2_size_of(code + at)) {
            if (t->level[at] == 0xffff) {
                falls = false;
                continue;
            }
            if (t->starts[at]) {
                if (falls)
                    changed |= t2_meet(t, at, facts);
                facts = t->facts[at];
            } else if (!falls) {
                facts = nothing;
            }
            falls = true;
            int target = t2_target_of(code, at);
            facts = t2_flow(t, code + at, facts);
            if (target >= 0)
                changed |= t2_meet(t, target, code[at] == OP_catch ? nothing : facts);
            if (t2_ends_block(code[at]))
                falls = false;
            if (code[at] == OP_gosub)
                facts = nothing;
        }
        if (round > 20) {
            memset(t->facts, 0, sizeof(T2Facts) * t->length);
            break;
        }
    }
    T2Facts facts = first;
    for (int at = 0; at < t->length; at += t2_size_of(code + at)) {
        if (t->level[at] == 0xffff)
            continue;
        if (t->starts[at])
            facts = t->facts[at];
        if (code[at] == OP_get_loc_check || code[at] == OP_put_loc_check || code[at] == OP_put_loc_check_init) {
            int slot = t2_variable_of(t, code + at);
            if (slot >= 64 || !(facts.known >> slot & 1) || code[at] == OP_put_loc_check_init)
                t->checked[slot] = 1;
        }
        facts = t2_flow(t, code + at, facts);
        if (code[at] == OP_gosub)
            facts = nothing;
    }
}

#define OP_WORD(name) ((uint64_t)T2O_##name)
#define STACK_AT(index) ((t->first_stack + (index)) * (int)sizeof(JSValue))
#define VARIABLE_AT(slot) ((slot) * (int)sizeof(JSValue))

/// The shortest piece for a constant that `op` would write or return.
static uint64_t t2_constant_op(uint64_t op, int32_t value, int32_t tag)
{
    if (op == OP_WORD(return_imm))
        return tag == JS_TAG_UNDEFINED ? OP_WORD(return_undefined) : op;
    switch (tag) {
    case JS_TAG_UNDEFINED: return OP_WORD(undefined);
    case JS_TAG_NULL: return OP_WORD(null);
    case JS_TAG_BOOL: return value ? OP_WORD(yes) : OP_WORD(no);
    default: return op;
    }
}

static uint32_t t2_emit(T2Builder *t, uint64_t op, int32_t a, int32_t b, int32_t d, uint32_t x, const void *p)
{
    if (op == OP_WORD(imm) || op == OP_WORD(return_imm))
        op = t2_constant_op(op, a, b);
    uint32_t at = t->word_count;
    if (!t2_grow(t, (void **)&t->words, &t->word_size, at + T2_WORDS, sizeof(uint64_t)))
        return 0;
    t->words[at] = op;
    t->words[at + 1] = (uint32_t)a | (uint64_t)(uint32_t)b << 32;
    t->words[at + 2] = (uint32_t)d | (uint64_t)x << 32;
    t->words[at + 3] = (uint64_t)(uintptr_t)p;
    t->word_count += T2_WORDS;
    return at;
}

static void t2_emit_jump(T2Builder *t, uint64_t op, int32_t a, int32_t b, uint32_t x, const void *p, int target)
{
    uint32_t at = t2_emit(t, op, a, b, 0, x, p);
    if (!t2_grow(t, (void **)&t->jumps, &t->jump_size, t->jump_count + 1, sizeof(t->jumps[0])))
        return;
    t->jumps[t->jump_count][0] = at;
    t->jumps[t->jump_count++][1] = target;
}

/// The number of a cache plus one: the address is filled in at the end, when the list no longer moves.
static const void *t2_new_ic(T2Builder *t, JSAtom atom, const uint8_t *pc)
{
    if (!t2_grow(t, (void **)&t->ics, &t->ic_size, t->ic_count + 1, sizeof(T2IC)))
        return NULL;
    t->ics[t->ic_count] = (T2IC){ .pc = pc, .key = __JS_AtomIsTaggedInt(atom) || atom == JS_ATOM_NULL ? NULL : t->ctx->rt->atom_array[atom], .atom = atom, .patience = 1 };
    return (const void *)(uintptr_t)++t->ic_count;
}

/// Which definitions belong to the literal that begins `at`: those that follow, until something else touches its object. A spread, a
/// method, a name in brackets or `__proto__` ends it, and so does a name that comes twice at run time, because the numbers differ then.
/// Makes the place of the literal, the last one in the list.
static bool t2_find_literal(T2Builder *t, int at)
{
    enum { MOST = 64 };
    int depth = t->level[at], count = 0, last = 0;

    if (!t->literals && !(t->literals = js_calloc_rt(t->ctx->rt, t->length, sizeof(uint32_t))))
        return false;
    for (int i = at + t2_size_of(t->code + at); i < t->length && t->level[i] != 0xffff && t->level[i] > depth && count < MOST; i += t2_size_of(t->code + i)) {
        int pops, pushes;
        t2_stack_change(t->code + i, &pops, &pushes);
        if (t->code[i] == OP_define_field && t->level[i] == depth + 2) {
            t->literals[i] = (t->ic_count + 1) << 1;
            last = i;
            count++;
        } else if (t->level[i] - pops <= depth || t->code[i] == OP_copy_data_properties) {
            break;
        }
    }
    if (!count || !t2_new_ic(t, JS_ATOM_NULL, t->code + at + 1))
        return false;
    t->ics[t->ic_count - 1].way.offset = count;
    t->literals[last] |= 1;
    return true;
}

/// The definition at `at` has the last place in the list. Tells it whether it belongs to a literal.
static void t2_join_literal(T2Builder *t, int at)
{
    uint32_t mark = t->literals ? t->literals[at] : 0, back = t->ic_count - (mark >> 1);

    if (mark && back <= UINT16_MAX && !t->failed) {
        t->ics[t->ic_count - 1].back = back;
        t->ics[t->ic_count - 1].ends = mark & 1;
    }
}

/// Where the kinds of value at `at` are noted. Those of the parameters stand behind the counter and are passed as long as the function is counted: what compiled code finds
/// out later it notes by itself at its exits. The number of the note plus one stands where its address will be.
static void t2_note(T2Builder *t, int32_t at)
{
    if (t->has_notes)
        t2_emit(t, OP_WORD(note), at, 0, 0, 0, (const void *)(uintptr_t)++t->note_count);
}

/// Notes what the instruction has put on the stack.
static void t2_note_after(T2Builder *t, const uint8_t *pc)
{
    int below = 1;
    switch (*pc) {
    case OP_for_of_next: case OP_for_in_next: below = t->depth > 1 && t->stack[t->depth - 1].kind == T2_IN_PLACE ? 2 : 1; break;
    case OP_inlined:
        if (pc[1] != T2K_captured && pc[1] != T2K_captured_check && pc[1] != T2K_next)
            return;
        break;
    case OP_get_field: case OP_get_field2: case OP_get_length: case OP_get_array_el: case OP_get_array_el2: case OP_get_var: case OP_get_var_undef:
    case OP_get_var_ref: case OP_get_var_ref_check: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3:
    case OP_call0: case OP_call1: case OP_call2: case OP_call3: case OP_call: case OP_call_method: case OP_call_constructor: case OP_apply:
    case OP_add: case OP_sub: case OP_mul: case OP_div: case OP_mod: case OP_push_this: case OP_get_super: case OP_get_super_value: case OP_get_private_field:
    case OP_special_object: case OP_shr: case OP_neg: case OP_inc: case OP_dec:
        break;
    default: return;
    }
    if (t->depth < below)
        return;
    T2Value *v = &t->stack[t->depth - below];
    if (v->kind == T2_IN_PLACE || v->kind == T2_LENT)
        t2_note(t, STACK_AT(t->depth - below));
}

/// `at` is the instruction that comes next.
static void t2_note_depth(T2Builder *t, bool is_start, int at)
{
    if (t->wants_depths && t2_grow(t, (void **)&t->depths, &t->depth_size, t->depth_count + 1, sizeof(t->depths[0]))) {
        t->depths[t->depth_count][0] = t->word_count;
        t->depths[t->depth_count][1] = t->depth;
        const int handler = at < t->length && t->level[at] != 0xffff ? t->catch_at[at] : -1;
        t->depths[t->depth_count][3] = handler < 0 ? 0 : t->level[handler] + (t->code[handler] != OP_catch) + 1;
        t->depths[t->depth_count++][2] = is_start;
    }
}

static void t2_place(T2Builder *t, int index)
{
    T2Value *v = &t->stack[index];
    switch (v->kind) {
    case T2_IN_PLACE: return;
    case T2_NAMED: t2_emit(t, OP_WORD(dup), VARIABLE_AT(v->value), 0, STACK_AT(index), 0, NULL); break;
    case T2_IMMEDIATE:
        if (v->tag == JS_TAG_INT)
            t2_emit(t, OP_WORD(int), v->value, 0, STACK_AT(index), 0, NULL);
        else
            t2_emit(t, OP_WORD(imm), v->value, v->tag, STACK_AT(index), 0, NULL);
        break;
    case T2_TEXT: t2_emit(t, OP_WORD(string), 0, 0, STACK_AT(index), 0, v->text); break;
    case T2_LENT: t->words[v->value] = t->words[v->value] == OP_WORD(ref_lend) ? OP_WORD(ref) : OP_WORD(ref_of); break;
    }
    v->kind = T2_IN_PLACE;
}

/// Gives the lent values among the first `depth` entries a count of their own.
static void t2_own_all(T2Builder *t, int depth)
{
    for (int i = 0; i < depth; i++)
        if (t->stack[i].kind == T2_LENT)
            t2_place(t, i);
}

static void t2_place_all(T2Builder *t)
{
    for (int i = 0; i < t->depth; i++)
        t2_place(t, i);
}

static void t2_place_names_of(T2Builder *t, int slot)
{
    for (int i = 0; i < t->depth; i++)
        if (t->stack[i].kind == T2_NAMED && t->stack[i].value == slot)
            t2_place(t, i);
}

static void t2_push(T2Builder *t, T2Value v)
{
    if (t->depth >= T2_X_LAZY_BITS)
        t2_place(t, t->depth - T2_X_LAZY_BITS);
    t->stack[t->depth++] = v;
}

static void t2_push_placed(T2Builder *t) { t2_push(t, (T2Value){ .kind = T2_IN_PLACE }); }

/// What an exception needs to know when the first `depth` entries of the stack are left. Whatever can throw can also run a script, so nothing
/// stays lent below it.
static uint32_t t2_exit_at(T2Builder *t, int depth)
{
    uint32_t x = depth;
    t2_own_all(t, depth);
    for (int i = 0; i < T2_X_LAZY_BITS && i < depth; i++)
        if (t->stack[depth - 1 - i].kind != T2_IN_PLACE)
            x |= 1u << (T2_X_LAZY_SHIFT + i);
    return x;
}

/// Where the operand at `index` of the stack is, and whether the operation has to free it.
static int32_t t2_operand(T2Builder *t, int index, bool *is_owned)
{
    T2Value *v = &t->stack[index];
    if (v->kind == T2_NAMED) {
        *is_owned = false;
        return VARIABLE_AT(v->value);
    }
    if (v->kind == T2_LENT) {
        *is_owned = false;
#ifndef NDEBUG
        if (t->words[v->value] == OP_WORD(ref_lend))
            t2_emit(t, OP_WORD(helper), STACK_AT(index), T2H_is_still_lent, 0, 0, (const void *)(uintptr_t)((t->words[v->value + 1] >> 32) / sizeof(JSVarRef *) + 1));
#endif
        return STACK_AT(index);
    }
    t2_place(t, index);
    *is_owned = true;
    return STACK_AT(index);
}

static void t2_binary(T2Builder *t, uint64_t with_slot, uint64_t with_number, const uint8_t *pc)
{
    int at = t->depth - 2;
    bool owns_a, owns_b = false;
    int32_t a = t2_operand(t, at, &owns_a), b;
    T2Value *right = &t->stack[at + 1];
    bool is_number = with_number && right->kind == T2_IMMEDIATE && right->tag == JS_TAG_INT;
    b = is_number ? right->value : t2_operand(t, at + 1, &owns_b);
    uint32_t x = t2_exit_at(t, at) | (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0) | (is_number ? T2_X_NUMBER_B : 0);
    t2_emit(t, is_number ? with_number : with_slot, a, b, STACK_AT(at), x, pc + 1);
    t->depth = at;
    t2_push_placed(t);
}

/// Where a function goes on from `at` when the value on the stack counts as `truth` and nothing but questions about it follows, or -1.
static int t2_way_of_truth(const T2Builder *t, int at, bool truth)
{
    enum { MOST = 8 };
    for (int steps = 0; steps < MOST && at < t->length; steps++) {
        int next = at + t2_size_of(t->code + at);
        bool when = false;
        switch (t->code[at]) {
        case OP_lnot: truth = !truth; at = next; continue;
        case OP_if_true: case OP_if_true8: when = true; break;
        case OP_if_false: case OP_if_false8: break;
        default: return -1;
        }
        at = truth == when ? t2_target_of(t->code, at) : next;
        return t->starts[at] ? at : -1;
    }
    return -1;
}

/// `a || b` and `a && b` whose value is wanted: if the first half is `true` or `false` and decides, its value is known at the jump, and nobody has
/// to write, copy and ask it before. All jumps with the same target and value share one end. Gives the number of the end, counted from the length
/// of the function on, so that it can stand for a target, or -1 if there are too many.
static int t2_end_with(T2Builder *t, int target, bool value)
{
    int i = 0;
    while (i < t->end_count && (t->ends[i].target != target || t->ends[i].value != value))
        i++;
    if (i == T2_MOST_ENDS)
        return -1;
    if (i == t->end_count)
        t->ends[t->end_count++] = (T2End){ .target = target, .value = value };
    return t->length + i;
}

/// If the next instructions turn a truth value around and jump on it, says where to and when. Returns where to go on. The first half of
/// `a || b` and `a && b` is such a jump too. If the value that it keeps is only asked once more, it goes where that question leads. If it is
/// surely `true` or `false`, which `is_bool` says of the one that is there now, it goes to an end that knows it.
static int t2_jump_after(T2Builder *t, int next, int at, bool is_bool, int *target, bool *when)
{
    bool turned = false, keeps;
    for (;; next++) {
        if (next >= t->length || (t->starts[next] && next != at))
            return -1;
        if (t->code[next] != OP_lnot)
            break;
        turned = !turned;
        is_bool = true;
    }
    keeps = t->code[next] == OP_dup;
    if (keeps && (++next >= t->length || t->starts[next]))
        return -1;
    switch (t->code[next]) {
    case OP_if_true: case OP_if_true8: *when = true; break;
    case OP_if_false: case OP_if_false8: *when = false; break;
    default: return -1;
    }
    *target = t2_target_of(t->code, next);
    next += t2_size_of(t->code + next);
    t->was_target = *target;
    if (keeps) {
        int way = t2_way_of_truth(t, *target, *when);
        if (t->code[next] != OP_drop || t->starts[next] >= T2_ONE_JUMP)
            return -1;
        if (way < 0 && is_bool && *target > next)
            t->was_target = way = t2_end_with(t, *target, *when);
        if (way < 0)
            return -1;
        *target = way;
        next++;
    }
    *when ^= turned;
    return next;
}

/// Whether a variable surely holds nothing that has a count. Others can write a captured one at any time.
static bool t2_is_empty(T2Builder *t, int slot) { return slot < 64 && !t2_is_captured(t, slot) && t->now.empty >> slot & 1; }

/// Whether an operation reads all that it needs before it stores its one result at `d`, and stores nothing there if it throws.
static bool t2_gives_value(uint64_t op)
{
    switch (op) {
    case T2O_undefined: case T2O_null: case T2O_no: case T2O_yes: case T2O_ref_element:
    case T2O_dup: case T2O_int: case T2O_imm: case T2O_constant: case T2O_string: case T2O_ref: case T2O_ref_check: case T2O_ref_of: case T2O_ref_of_check: case T2O_home_of: case T2O_this: case T2O_get: case T2O_get_free:
    case T2O_get_var: case T2O_get_number: case T2O_length: case T2O_element: case T2O_private_get: case T2O_in: case T2O_instanceof: case T2O_literal: case T2O_object_from: case T2O_new_object: case T2O_not_bool:
    case T2O_is_true: case T2O_isnt_true: case T2O_is_nullish: case T2O_isnt_nullish: case T2O_is_tag: case T2O_isnt_tag: case T2O_is_text: case T2O_isnt_text:
    case T2O_is_type: case T2O_isnt_type: case T2O_seq_ss: case T2O_eq_ss: case T2O_lt_ss: case T2O_lte_ss: case T2O_gt_ss: case T2O_gte_ss:
    case T2O_add_ss: case T2O_add_si: case T2O_sub_ss: case T2O_sub_si: case T2O_mul_ss: case T2O_mul_si: case T2O_div_ss: case T2O_div_si:
        return true;
    default:
        return false;
    }
}

/// A debug build looks at the place that is written without freeing what is there: an empty variable, or what `mark` says.
/// As the operation in front has stored nothing yet, the question has to stand before it.
static void t2_ask_what_is_there(T2Builder *t, int32_t to, uintptr_t mark, bool before_last)
{
#ifndef NDEBUG
    uint32_t at = t2_emit(t, OP_WORD(helper), to, mark ? T2H_is_mark : T2H_is_empty, 0, 0, mark ? (const void *)mark : t->code);
    if (t->failed || !before_last)
        return;
    for (int i = 0; i < T2_WORDS; i++) {
        uint64_t word = t->words[at + i];
        t->words[at + i] = t->words[at + i - T2_WORDS];
        t->words[at + i - T2_WORDS] = word;
    }
    for (uint32_t i = t->depth_count; i-- > 0 && t->depths[i][0] == at;)
        t->depths[i][0] += T2_WORDS;
#endif
}

/// Moves the value on top of the stack into an empty variable or over the mark of a handler. If the last operation has just made it, that one
/// stores it there itself.
static void t2_move_top(T2Builder *t, int32_t to, uintptr_t mark)
{
    int32_t from = STACK_AT(t->depth - 1);
    uint64_t *last = t->word_count > t->block_word ? t->words + t->word_count - T2_WORDS : NULL;
    if (last && t2_gives_value(last[0]) && (int32_t)last[2] == from) {
        last[2] = (last[2] & ~0xffffffffull) | (uint32_t)to;
        t2_ask_what_is_there(t, to, mark, true);
    } else {
        t2_ask_what_is_there(t, to, mark, false);
        t2_emit(t, OP_WORD(move), from, 0, to, 0, NULL);
    }
}

static void t2_put(T2Builder *t, int slot)
{
    T2Value *v = &t->stack[t->depth - 1];
    int32_t from = STACK_AT(t->depth - 1), to = VARIABLE_AT(slot);
    if (v->kind == T2_NAMED && v->value == slot) {
        t->depth--;
        return;
    }
    T2Value kept = *v;
    t->depth--;
    t2_place_names_of(t, slot);
    t->depth++;
    if (t2_is_empty(t, slot)) {
        if (kept.kind == T2_NAMED) {
            t2_ask_what_is_there(t, to, 0, false);
            t2_emit(t, OP_WORD(dup), VARIABLE_AT(kept.value), 0, to, 0, NULL);
        } else if (kept.kind == T2_IMMEDIATE) {
            t2_ask_what_is_there(t, to, 0, false);
            t2_emit(t, OP_WORD(imm), kept.value, kept.tag, to, 0, NULL);
        } else {
            t2_place(t, t->depth - 1);
            t2_move_top(t, to, 0);
        }
    } else if (kept.kind == T2_NAMED) {
        t2_emit(t, OP_WORD(put_dup), VARIABLE_AT(kept.value), 0, to, 0, NULL);
    } else if (kept.kind == T2_IMMEDIATE) {
        t2_emit(t, OP_WORD(put_imm), kept.value, kept.tag, to, 0, NULL);
    } else {
        t2_place(t, t->depth - 1);
        t2_emit(t, OP_WORD(put), from, 0, to, 0, NULL);
    }
    t->depth--;
}

/// An operation that takes all of its operands from their places on the stack, by a function that knows the instruction.
static void t2_helper(T2Builder *t, int helper, const uint8_t *pc)
{
    int pops, pushes;
    t2_stack_change(pc, &pops, &pushes);
    for (int i = max_int(0, t->depth - pops); i < t->depth; i++)
        t2_place(t, i);
    t2_emit(t, OP_WORD(helper), STACK_AT(t->depth), helper, 0, t2_exit_at(t, t->depth), pc);
    t->depth -= pops;
    for (int i = 0; i < pushes; i++)
        t2_push_placed(t);
}

static void t2_name(T2Builder *t, int slot)
{
    if (t2_is_captured(t, slot)) {
        t2_emit(t, OP_WORD(dup), VARIABLE_AT(slot), 0, STACK_AT(t->depth), 0, NULL);
        t2_push_placed(t);
    } else {
        t2_push(t, (T2Value){ .kind = T2_NAMED, .value = slot });
    }
}

static void t2_immediate(T2Builder *t, int tag, int32_t value) { t2_push(t, (T2Value){ .kind = T2_IMMEDIATE, .tag = tag, .value = value }); }

/// Jumps to `target` if the answer is `when`. A jump back is the end of a loop, and each turn has to ask whether to stop, as the interpreter does
/// at each jump: then the opposite answer goes on behind the loop, at `after`, where a block starts.
static void t2_jump_if(T2Builder *t, uint64_t jumps, uint64_t jumps_not, bool when, int32_t a, int32_t b, uint32_t x, const void *p, int target, int after)
{
    if (target != t->was_target) {
        t2_count_jump(t, target, 1);
        t2_count_jump(t, t->was_target, -1);
    }
    if (target >= after) {
        t2_emit_jump(t, when ? jumps : jumps_not, a, b, x, p, target);
        return;
    }
    t2_emit_jump(t, when ? jumps_not : jumps, a, b, x, p, after);
    t2_emit_jump(t, OP_WORD(loop), 0, 0, t2_exit_at(t, t->depth), t->code + after, target);
}

/// A question about one value: `jumps` and `jumps_not` if a jump follows, otherwise `is` puts the answer on the stack.
static int t2_question(T2Builder *t, int current, int next, uint64_t jumps, uint64_t jumps_not, uint64_t is, int32_t b, const void *p)
{
    int at = t->depth - 1, target;
    bool owns, when;
    int32_t a = t2_operand(t, at, &owns);
    uint32_t x = owns ? T2_X_OWNS_A : 0;
    int after = t2_jump_after(t, next, current, next != current, &target, &when);
    t->depth--;
    t2_own_all(t, t->depth);
    if (after >= 0) {
        t2_place_all(t);
        t2_jump_if(t, jumps, jumps_not, when, a, b, x, p, target, after);
        return after;
    }
    t2_emit(t, is, a, b, STACK_AT(at), x, p);
    t2_push_placed(t);
    return next;
}
#define QUESTION(name, b, p) t2_question(t, at, next, OP_WORD(j##name), OP_WORD(jn##name), OP_WORD(is_##name), b, p)

static int t2_comparison(T2Builder *t, int next, const uint64_t ops[5], bool negated, const uint8_t *pc)
{
    int at = t->depth - 2, target;
    bool owns_a, owns_b = false, when;
    int32_t a = t2_operand(t, at, &owns_a), b;
    T2Value *right = &t->stack[at + 1];
    int after = t2_jump_after(t, next, -1, true, &target, &when);
    bool is_number = after >= 0 && right->kind == T2_IMMEDIATE && right->tag == JS_TAG_INT;
    b = is_number ? right->value : t2_operand(t, at + 1, &owns_b);
    uint32_t flags = (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0) | (is_number ? T2_X_NUMBER_B : 0);
    t->depth = at;
    if (after >= 0) {
        t2_place_all(t);
        const uint64_t *jumps = &ops[is_number ? 2 : 0];
        t2_jump_if(t, jumps[0], jumps[1], when != negated, a, b, flags | t2_exit_at(t, at), pc + 1, target, after);
        return after;
    }
    t2_emit(t, ops[4], a, b, STACK_AT(at), flags | t2_exit_at(t, at), pc + 1);
    t2_push_placed(t);
    if (negated) {
        t2_emit(t, OP_WORD(not_bool), STACK_AT(at), 0, STACK_AT(at), 0, NULL);
    }
    return next;
}
#define COMPARISON(name, negated) t2_comparison(t, next, (const uint64_t[5]){ OP_WORD(j##name##_ss), OP_WORD(jn##name##_ss), OP_WORD(j##name##_si), OP_WORD(jn##name##_si), OP_WORD(name##_ss) }, negated, pc)

/// Notes which function lies at `index`.
static void t2_note_call(T2Builder *t, int index) { t2_emit(t, OP_WORD(note_call), STACK_AT(index), 0, 0, 0, (const void *)(uintptr_t)++t->met_count); }

/// A call through `Function.prototype.call` or `apply` gets two notes: in front of the usual one stands that of the function that is meant.
static void t2_call_op(T2Builder *t, uint64_t op, int argc, int below, const uint8_t *cur_pc)
{
    int at = t->depth - argc - below;
    if (argc == 1 && below == 2 && at > 0 && t2_stores_next(cur_pc))
        t2_place(t, at - 1);
    for (int i = at; i < t->depth; i++)
        t2_place(t, i);
    t->has_calls |= op != OP_WORD(construct);
    const JSAtom name = op == OP_WORD(call_method) ? t->stack[t->depth - argc - 1].name : JS_ATOM_NULL;
    if (t->has_notes && ((name == JS_ATOM_call && argc) || (name == JS_ATOM_apply && argc == 2)))
        t2_note_call(t, at);
    if (t->has_notes)
        t2_note_call(t, op == OP_WORD(construct) ? at : t->depth - argc - 1);
    t2_emit(t, op, STACK_AT(t->depth - argc), argc, STACK_AT(at), t2_exit_at(t, at), cur_pc);
    t->depth = at;
    t2_push_placed(t);
}

/// The stack need not be empty when a function returns.
static void t2_free_below(T2Builder *t, int depth)
{
    t2_own_all(t, depth);
    for (int i = 0; i < depth; i++)
        if (t->stack[i].kind == T2_IN_PLACE)
            t2_emit(t, OP_WORD(free), STACK_AT(i), 0, 0, 0, NULL);
}

static void t2_return(T2Builder *t)
{
    T2Value *v = &t->stack[t->depth - 1];
    t2_free_below(t, t->depth - 1);
    if (v->kind == T2_NAMED)
        t2_emit(t, OP_WORD(return_dup), VARIABLE_AT(v->value), 0, 0, 0, NULL);
    else if (v->kind == T2_IMMEDIATE)
        t2_emit(t, OP_WORD(return_imm), v->value, v->tag, 0, 0, NULL);
    else {
        t2_place(t, t->depth - 1);
        t2_emit(t, OP_WORD(return), STACK_AT(t->depth - 1), 0, 0, 0, NULL);
    }
}

/// Asks whether the function on the stack is the one whose operations follow. Everything is in its place, as in front of any call.
static void t2_ask_for_code(T2Builder *t, int at)
{
    const JSPart *part = t2k_part(t->b, t->code + at + 1);
    t2_place_all(t);
    t2_emit_jump(t, OP_WORD(jncode), STACK_AT(part->function_at), 0, 0, part->code, t2_target_of(t->code, at));
}

/// A step of a loop of the engine. All values are in their places while it runs, so each turn finds what the one before has found.
static void t2_step_of_loop(T2Builder *t, const uint8_t *pc)
{
    const JSPart *part = t2k_part(t->b, pc + 1);
    const int32_t behind = STACK_AT(t->depth);
    int depth;

    t2_place_all(t);
    if (pc[1] == T2K_put)
        t->depth--;
    if (pc[1] == T2K_put && part->loop == T2_LOOP_REDUCE)
        t2_emit(t, OP_WORD(put), STACK_AT(t->depth), 0, STACK_AT(part->function_at + 1), 0, NULL);
    else if (pc[1] == T2K_put)
        t2_emit(t, OP_WORD(append_turn), behind, 0, 0, t2_exit_at(t, t->depth), pc);
    else if (t2k_jumps(pc + 1)) {
        const int gives_position = part->loop == T2_LOOP_MAP ? 2 : 3, argc = part->argc;
        const bool is_usual = pc[1] == T2K_next && (argc == gives_position || argc == gives_position - 1);
        t2_emit_jump(t, pc[1] == T2K_is_loop ? OP_WORD(jno_loop) : !is_usual ? OP_WORD(jloop_step) : part->loop == T2_LOOP_MAP ? OP_WORD(jnext_map) : OP_WORD(jnext_reduce), behind, 0, t2_exit_at(t, t->depth), pc, t2_target_of(t->code, pc - t->code));
        if (is_usual && argc == gives_position)
            t2_emit(t, OP_WORD(turn), 0, STACK_AT(part->function_at - 2), STACK_AT(part->function_at + argc), 0, NULL);
    } else
        t2_emit(t, OP_WORD(loop_step), behind, 0, 0, t2_exit_at(t, t->depth), pc);
    depth = t2k_depth(t->b, pc + 1, t->depth);
    if (pc[1] == T2K_end)
        t->depth = depth - 1;
    while (t->depth < depth)
        t2_push_placed(t);
}
static void t2_enter_part(T2Builder *t, const JSPart *part)
{
    while (t->depth < part->stack_at) {
        t2_emit(t, OP_WORD(imm), 0, JS_TAG_UNDEFINED, STACK_AT(t->depth), 0, NULL);
        t2_push_placed(t);
    }
}

/// t2_captured() for the function of a part.
static void t2_captured_of(T2Builder *t, const uint8_t *pc)
{
    const int32_t function = STACK_AT(t2k_part(t->b, pc + 1)->function_at), distance = get_u32(pc + 2) * (int)sizeof(JSVarRef *);
    if (pc[1] == T2K_captured_check) {
        t2_emit(t, OP_WORD(ref_of_check), function, distance, STACK_AT(t->depth), t2_exit_at(t, t->depth), pc + 8);
        t2_push_placed(t);
    } else {
        uint32_t word = t2_emit(t, OP_WORD(ref_of_lend), function, distance, STACK_AT(t->depth), 0, NULL);
        t2_push(t, (T2Value){ .kind = T2_LENT, .value = word });
    }
}

/// The value on top becomes the result, and everything between it and the place of the result goes. A variable or an argument that is returned hands
/// its value over and is not counted.
static void t2_leave_part(T2Builder *t, const JSPart *part)
{
    int top = t->depth - 1, below = part->result_at, from = top;
    const T2Value v = t->stack[top];
    bool is_moved = v.kind == T2_IN_PLACE;

    if (v.kind == T2_NAMED && v.value >= t->first_stack + below) {
        from = v.value - t->first_stack;
        is_moved = true;
    }
    for (int i = below; i < top; i++) {
        int slot = t->first_stack + i;
        bool is_variable = i > part->function_at && i < part->stack_at;
        if (i != from && t->stack[i].kind == T2_IN_PLACE && !(is_variable && t2_is_empty(t, slot)))
            t2_emit(t, OP_WORD(free), STACK_AT(i), 0, 0, 0, NULL);
    }
    if (is_moved) {
        if (from != below)
            t2_emit(t, OP_WORD(move), STACK_AT(from), 0, STACK_AT(below), 0, NULL);
        t->stack[below] = (T2Value){ .kind = T2_IN_PLACE };
    } else {
        t->stack[below] = v;
        t2_place(t, below);
    }
    t->depth = below + 1;
#ifndef NDEBUG
    t2_emit(t, OP_WORD(helper), STACK_AT(t->depth), T2H_left, 0, 0, t->code);
#endif
}

/// The `return` at `at` leaves a `try` or a loop over an iterator: what lies above the mark of its handler goes, and the value takes the place
/// of the mark, at `to`. A value that is only named stays so. Nothing is lent here any more.
static void t2_nip_catch(T2Builder *t, int at, int to)
{
    int from = t->depth - 1;
    int handler = t->catch_at[at];
    uintptr_t mark = T2_MARK_OF(t->code[handler] == OP_catch ? t2_target_of(t->code, handler) : 0);
    for (int i = from - 1; i > to; i--) {
        if (t->stack[i].kind != T2_IN_PLACE)
            continue;
        t2_ask_what_is_there(t, STACK_AT(i), T2_NO_MARK, false);
        t2_emit(t, OP_WORD(free), STACK_AT(i), 0, 0, 0, NULL);
    }
    if (t->stack[from].kind == T2_IN_PLACE)
        t2_move_top(t, STACK_AT(to), mark);
    else
        t2_ask_what_is_there(t, STACK_AT(to), mark, false);
    t->stack[to] = t->stack[from];
    t->depth = to + 1;
}

static void t2_field(T2Builder *t, JSAtom atom, bool keeps, const uint8_t *cur_pc)
{
    int at = t->depth - 1;
    bool owns, is_number = __JS_AtomIsTaggedInt(atom);
    const void *ic = t2_new_ic(t, atom, cur_pc);
    int32_t a = t2_operand(t, at, &owns);
    if (keeps) {
        t2_emit(t, is_number ? OP_WORD(get_number) : OP_WORD(get), a, 0, STACK_AT(t->depth), t2_exit_at(t, t->depth), ic);
    } else {
        t->depth--;
        t2_emit(t, atom == JS_ATOM_length ? OP_WORD(length) : is_number ? OP_WORD(get_number) : owns ? OP_WORD(get_free) : OP_WORD(get), a, 0, STACK_AT(at), t2_exit_at(t, at) | (owns ? T2_X_OWNS_A : 0), ic);
    }
    t2_push_placed(t);
}

static bool t2_is_put_of(const uint8_t *pc, int slot, T2Builder *t)
{
    switch (*pc) {
    case OP_put_loc: case OP_put_loc_check: case OP_put_loc8: case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3:
    case OP_put_arg: case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3:
        return t2_variable_of(t, pc) == slot;
    default: return false;
    }
}

/// Whether this instruction only reads a value and can neither suspend the function nor hand it over to the interpreter.
static bool t2_only_reads(int opcode)
{
    switch (opcode) {
    case OP_get_loc: case OP_get_loc_check: case OP_get_loc8: case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3:
    case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
    case OP_get_var_ref: case OP_get_var_ref_check: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3:
    case OP_get_field: case OP_push_this:
        return true;
    default:
        return false;
    }
}

/// Where the `append` of a call `object.push(...list)` stands whose array begins at `at`, or -1 if something else is made of the array, or if
/// the code of the list does more than read a value: the interpreter must never go on where the array is missing.
static int t2_spread_of(const T2Builder *t, int at)
{
    const uint8_t *code = t->code;
    int next = at + t2_size_of(code + at);
    if (get_u16(code + at + 1) != 0 || next >= t->length || code[next] != OP_push_0)
        return -1;
    do {
        next += t2_size_of(code + next);
        if (next + 6 > t->length || t->starts[next])
            return -1;
    } while (t2_only_reads(code[next]));
    if (code[next] != OP_append || code[next + 1] != OP_drop || code[next + 2] != OP_perm3 || code[next + 3] != OP_apply || get_u16(code + next + 4) != 0)
        return -1;
    return t->starts[next + 1] || t->starts[next + 2] || t->starts[next + 3] ? -1 : next;
}

/// The operation for a call of a method with `argc` arguments. Two functions of the engine have one of their own, which asks at run time whether
/// it is called for them.
static uint64_t t2_method_op(const T2Builder *t, int argc)
{
    const T2Value *func = &t->stack[t->depth - argc - 1];
    if (argc == 1 && func->name == JS_ATOM_getPrototypeOf)
        return OP_WORD(prototype_of);
    if (argc == 2 && func->name == JS_ATOM_call && func[-1].name == JS_ATOM_hasOwnProperty)
        return OP_WORD(has_own);
    return OP_WORD(call_method);
}

/// Whether values may stay lent over an instruction: it changes no variable and frees nothing, or it is one of those that look at a value and
/// ask t2_exit_at() or t2_own_all() for the rest of the stack.
static bool t2_keeps_lent(int opcode)
{
    switch (opcode) {
    case OP_push_i32: case OP_push_minus1: case OP_push_0: case OP_push_1: case OP_push_2: case OP_push_3: case OP_push_4: case OP_push_5: case OP_push_6: case OP_push_7:
    case OP_push_i8: case OP_push_i16: case OP_undefined: case OP_null: case OP_push_false: case OP_push_true: case OP_push_atom_value: case OP_push_empty_string:
    case OP_get_loc: case OP_get_loc_check: case OP_get_loc8: case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3: case OP_get_loc0_loc1:
    case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
    case OP_get_var_ref: case OP_get_var_ref_check: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3:
    case OP_get_field: case OP_get_field2: case OP_get_length: case OP_get_array_el: case OP_get_array_el2: case OP_in: case OP_instanceof:
    case OP_get_private_field: case OP_put_private_field: case OP_define_private_field: case OP_private_in:
    case OP_strict_eq: case OP_strict_neq: case OP_eq: case OP_neq: case OP_lt: case OP_lte: case OP_gt: case OP_gte:
    case OP_is_undefined_or_null: case OP_is_undefined: case OP_is_null: case OP_typeof_is_undefined: case OP_typeof_is_function: case OP_typeof:
    case OP_lnot: case OP_if_true: case OP_if_true8: case OP_if_false: case OP_if_false8:
        return true;
    default:
        return false;
    }
}

/// Puts the value of a captured variable on the stack.
static void t2_captured(T2Builder *t, int index, bool checks, const uint8_t *pc)
{
    int32_t distance = index * (int)sizeof(JSVarRef *);
    if (checks) {
        t2_emit(t, OP_WORD(ref_check), 0, distance, STACK_AT(t->depth), t2_exit_at(t, t->depth), pc);
        t2_push_placed(t);
    } else {
        uint32_t word = t2_emit(t, OP_WORD(ref_lend), 0, distance, STACK_AT(t->depth), 0, NULL);
        t2_push(t, (T2Value){ .kind = T2_LENT, .value = word });
    }
}

/// `list[i]` with a captured list, whose `get_var_ref` ends at `next`, and `i` a variable of the function that no closure has: one piece, and if the value
/// is only compared with `null` for a jump, this too. Says where to go on, or -1 if something else follows.
static int t2_captured_element(T2Builder *t, int index, int next)
{
    int slot, read, asks = -1, target;
    bool negated = false, when;
    if (next >= t->length || t->starts[next] || (slot = t2_variable_of(t, t->code + next)) < 0 || t2_is_captured(t, slot))
        return -1;
    switch (t->code[next]) {
    case OP_get_loc_check:
        if (slot >= 64 || !(t->now.known >> slot & 1))
            return -1;
    case OP_get_loc: case OP_get_loc8: case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3:
    case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
        break;
    default: return -1;
    }
    read = next + t2_size_of(t->code + next);
    if (read >= t->length || t->starts[read] || t->code[read] != OP_get_array_el)
        return -1;
    int32_t distance = index * (int)sizeof(JSVarRef *);
    int after = read + 1;
    uint32_t size = (uint32_t)(read - next) << T2_X_KEY_SHIFT;
    if (after < t->length && !t->starts[after]) {
        if (t->code[after] == OP_is_null) {
            asks = after + 1;
        } else if (t->code[after] == OP_null && after + 1 < t->length && !t->starts[after + 1] && (t->code[after + 1] == OP_strict_eq || t->code[after + 1] == OP_strict_neq)) {
            asks = after + 2;
            negated = t->code[after + 1] == OP_strict_neq;
        }
    }
    int jump = asks < 0 ? -1 : t2_jump_after(t, asks, -1, true, &target, &when);
    if (jump >= 0) {
        t2_own_all(t, t->depth);
        t2_place_all(t);
        t2_jump_if(t, OP_WORD(jref_element_null), OP_WORD(jnref_element_null), when != negated, VARIABLE_AT(slot), distance, t2_exit_at(t, t->depth) | size, t->code + after, target, jump);
        return jump;
    }
    t2_emit(t, OP_WORD(ref_element), VARIABLE_AT(slot), distance, STACK_AT(t->depth), t2_exit_at(t, t->depth) | size, t->code + after);
    t2_push_placed(t);
    t2_note(t, STACK_AT(t->depth - 1));
    return after;
}

/// If `next` puts a value into a variable and the instruction behind it drops the copy that was kept for it, says where to go on, else -1.
static int t2_only_put(T2Builder *t, int next)
{
    int slot, after;
    if (next >= t->length || t->starts[next])
        return -1;
    slot = t2_variable_of(t, t->code + next);
    if (slot < 0 || !t2_is_put_of(t->code + next, slot, t) || (t->code[next] == OP_put_loc_check && (slot >= 64 || !(t->now.known >> slot & 1))))
        return -1;
    after = next + t2_size_of(t->code + next);
    return after < t->length && !t->starts[after] && t->code[after] == OP_drop ? after + 1 : -1;
}

/// `in` and `instanceof`: `ops` puts the answer on the stack, jumps if it is yes, jumps if it is no.
static int t2_question_of_two(T2Builder *t, int next, const uint64_t ops[3], const void *p)
{
    int at = t->depth - 2, target;
    bool owns_a, owns_b, when, turned = ops[0] == OP_WORD(in) && ((const uint8_t *)p)[-1] == OP_private_in;
    int after = t2_jump_after(t, next, -1, true, &target, &when);
    int32_t a = t2_operand(t, at + turned, &owns_a), b = t2_operand(t, at + !turned, &owns_b);
    uint32_t owns = (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0);
    t->depth = at;
    if (after >= 0) {
        t2_place_all(t);
        t2_jump_if(t, ops[1], ops[2], when, a, b, owns | t2_exit_at(t, at), p, target, after);
        return after;
    }
    t2_emit(t, ops[0], a, b, STACK_AT(at), owns | t2_exit_at(t, at), p);
    t2_push_placed(t);
    return next;
}
#define QUESTION_OF_TWO(name, p) t2_question_of_two(t, next, (const uint64_t[3]){ OP_WORD(name), OP_WORD(j##name), OP_WORD(jn##name) }, p)

static int t2_instruction(T2Builder *t, int at)
{
    const uint8_t *pc = t->code + at;
    int op = *pc, next = at + t2_size_of(pc), slot = t2_variable_of(t, pc);
    JSFunctionBytecode *b = t->b;

    if (!t2_keeps_lent(op) && !(op == OP_inlined && (pc[1] == T2K_captured || pc[1] == T2K_captured_check)))
        t2_own_all(t, t->depth);
    switch (op) {
    case OP_push_i32: t2_immediate(t, JS_TAG_INT, get_u32(pc + 1)); break;
    case OP_push_minus1: case OP_push_0: case OP_push_1: case OP_push_2: case OP_push_3: case OP_push_4: case OP_push_5: case OP_push_6: case OP_push_7:
        t2_immediate(t, JS_TAG_INT, op - OP_push_0);
        break;
    case OP_push_i8: t2_immediate(t, JS_TAG_INT, get_i8(pc + 1)); break;
    case OP_push_i16: t2_immediate(t, JS_TAG_INT, get_i16(pc + 1)); break;
    case OP_undefined: t2_immediate(t, JS_TAG_UNDEFINED, 0); break;
    case OP_null: t2_immediate(t, JS_TAG_NULL, 0); break;
    case OP_push_false: t2_immediate(t, JS_TAG_BOOL, 0); break;
    case OP_push_true: t2_immediate(t, JS_TAG_BOOL, 1); break;
    case OP_push_bigint_i32: t2_immediate(t, JS_TAG_SHORT_BIG_INT, get_u32(pc + 1)); break;
    case OP_push_const: case OP_push_const8: {
        JSValue *constant = &b->cpool[op == OP_push_const8 ? pc[1] : get_u32(pc + 1)];
        if (T2_TAG(*constant) == JS_TAG_STRING) {
            t2_push(t, (T2Value){ .kind = T2_TEXT, .text = JS_VALUE_GET_PTR(*constant) });
        } else {
            t2_emit(t, OP_WORD(constant), 0, 0, STACK_AT(t->depth), 0, constant);
            t2_push_placed(t);
        }
        break;
    }
    case OP_push_atom_value: case OP_push_empty_string: {
        JSAtom atom = op == OP_push_empty_string ? JS_ATOM_empty_string : get_u32(pc + 1);
        if (!__JS_AtomIsTaggedInt(atom) && t->ctx->rt->atom_array[atom]->atom_type == JS_ATOM_TYPE_STRING) {
            t2_push(t, (T2Value){ .kind = T2_TEXT, .text = js_atom_string(t->ctx->rt, atom) });
            break;
        }
        t2_helper(t, T2H_atom_value, pc);
        break;
    }
    case OP_get_loc: case OP_get_loc8: case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3:
    case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
        t2_name(t, slot);
        break;
    case OP_get_loc0_loc1:
        t2_name(t, b->arg_count);
        t2_name(t, b->arg_count + 1);
        break;
    case OP_get_loc_check:
        if (slot >= 64 || !(t->now.known >> slot & 1))
            t2_emit(t, OP_WORD(check), VARIABLE_AT(slot), slot - b->arg_count, 0, t2_exit_at(t, t->depth), pc + 3);
        t2_name(t, slot);
        break;
    case OP_put_loc_check:
        if (slot >= 64 || !(t->now.known >> slot & 1)) {
            t2_place(t, t->depth - 1);
            t2_emit(t, OP_WORD(check), VARIABLE_AT(slot), slot - b->arg_count, 0, t2_exit_at(t, t->depth), pc + 3);
        }
        t2_put(t, slot);
        break;
    case OP_put_loc: case OP_put_loc8: case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3:
    case OP_put_arg: case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3:
        t2_put(t, slot);
        break;
    case OP_set_loc: case OP_set_loc8: case OP_set_loc0: case OP_set_loc1: case OP_set_loc2: case OP_set_loc3:
    case OP_set_arg: case OP_set_arg0: case OP_set_arg1: case OP_set_arg2: case OP_set_arg3: {
        T2Value v = t->stack[t->depth - 1];
        if (v.kind == T2_IN_PLACE && t2_is_captured(t, slot)) {
            t->depth--;
            t2_place_names_of(t, slot);
            t->depth++;
            t2_emit(t, OP_WORD(put_dup), STACK_AT(t->depth - 1), 0, VARIABLE_AT(slot), 0, NULL);
        } else {
            t2_put(t, slot);
            if (v.kind == T2_IN_PLACE)
                v = (T2Value){ .kind = T2_NAMED, .value = slot };
            t2_push(t, v);
        }
        break;
    }
    case OP_set_loc_uninitialized:
        t2_place_names_of(t, slot);
        if (slot >= 64 || t->checked[slot] || t2_is_captured(t, slot))
            t2_emit(t, OP_WORD(put_imm), 0, JS_TAG_UNINITIALIZED, VARIABLE_AT(slot), 0, NULL);
        break;
    case OP_put_loc_check_init:
        t2_place_names_of(t, slot);
        t2_helper(t, T2H_loc_init, pc);
        break;
    case OP_inc_loc: case OP_dec_loc:
        t2_place_names_of(t, slot);
        t2_emit(t, OP_WORD(increment), VARIABLE_AT(slot), op == OP_inc_loc ? 1 : -1, 0, t2_exit_at(t, t->depth), pc + 2);
        break;
    case OP_add_loc: {
        T2Value v = t->stack[t->depth - 1];
        int top = t->depth - 1;
        if (v.kind == T2_IN_PLACE)
            t2_emit(t, OP_WORD(move), STACK_AT(top), 0, STACK_AT(top + 1), 0, NULL);
        t->depth = top;
        t2_name(t, slot);
        t2_push(t, v);
        t2_binary(t, OP_WORD(add_ss), OP_WORD(add_si), pc + 1);
        t2_put(t, slot);
        break;
    }
    case OP_get_var_ref: case OP_get_var_ref_check: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3: {
        bool is_short = op != OP_get_var_ref && op != OP_get_var_ref_check;
        int index = is_short ? op - OP_get_var_ref0 : get_u16(pc + 1), after = t2_captured_element(t, index, next);
        if (after >= 0)
            return after;
        t2_captured(t, index, op == OP_get_var_ref_check, is_short ? NULL : pc + 3);
        break;
    }
    case OP_put_var_ref: case OP_put_var_ref_check: case OP_put_var_ref0: case OP_put_var_ref1: case OP_put_var_ref2: case OP_put_var_ref3: {
        int index = op == OP_put_var_ref || op == OP_put_var_ref_check ? get_u16(pc + 1) : op - OP_put_var_ref0;
        t2_place(t, t->depth - 1);
        t2_emit(t, op == OP_put_var_ref_check ? OP_WORD(ref_put_check) : OP_WORD(ref_put), STACK_AT(t->depth - 1), index * (int)sizeof(JSVarRef *), 0, t2_exit_at(t, t->depth), pc + 3);
        t->depth--;
        break;
    }
    case OP_set_var_ref: case OP_set_var_ref0: case OP_set_var_ref1: case OP_set_var_ref2: case OP_set_var_ref3: {
        int index = op == OP_set_var_ref ? get_u16(pc + 1) : op - OP_set_var_ref0, top = t->depth - 1;
        t2_place(t, top);
        t2_emit(t, OP_WORD(dup), STACK_AT(top), 0, STACK_AT(top + 1), 0, NULL);
        t2_emit(t, OP_WORD(ref_put), STACK_AT(top + 1), index * (int)sizeof(JSVarRef *), 0, 0, NULL);
        break;
    }
    case OP_put_var_ref_check_init: t2_helper(t, T2H_ref_init, pc); break;
    case OP_drop: {
        T2Value *v = &t->stack[t->depth - 1];
        if (v->kind == T2_IN_PLACE)
            t2_emit(t, OP_WORD(free), STACK_AT(t->depth - 1), 0, 0, 0, NULL);
        t->depth--;
        break;
    }
    case OP_dup: {
        T2Value v = t->stack[t->depth - 1];
        int target, after = t2_only_put(t, next);
        bool when;
        if (after >= 0) {
            t2_put(t, t2_variable_of(t, t->code + next));
            return after;
        }
        if (t2_jump_after(t, at, at, false, &target, &when) >= 0)
            return t2_question(t, at, at, OP_WORD(jtrue), OP_WORD(jntrue), 0, 0, NULL);
        if (v.kind == T2_IN_PLACE) {
            t2_emit(t, OP_WORD(dup), STACK_AT(t->depth - 1), 0, STACK_AT(t->depth), 0, NULL);
        }
        t2_push(t, v);
        break;
    }
    case OP_nip: case OP_nip1: case OP_dup1: case OP_dup2: case OP_dup3: case OP_insert2: case OP_insert3: case OP_insert4: case OP_perm3: case OP_perm4:
    case OP_perm5: case OP_swap: case OP_swap2: case OP_rot3l: case OP_rot3r: case OP_rot4l: case OP_rot5l:
        t2_helper(t, T2H_shuffle, pc);
        break;

    case OP_add: t2_binary(t, OP_WORD(add_ss), OP_WORD(add_si), pc); break;
    case OP_sub: t2_binary(t, OP_WORD(sub_ss), OP_WORD(sub_si), pc); break;
    case OP_mul: t2_binary(t, OP_WORD(mul_ss), OP_WORD(mul_si), pc); break;
    case OP_div: t2_binary(t, OP_WORD(div_ss), OP_WORD(div_si), pc); break;
    case OP_mod: t2_binary(t, OP_WORD(mod_ss), OP_WORD(mod_si), pc); break;
    case OP_and: {
        int left = t->depth - 2, target, after = -1;
        T2Value right = t->stack[left + 1];
        bool owns, when;
        if (right.kind == T2_IMMEDIATE && right.tag == JS_TAG_INT)
            after = t2_jump_after(t, next, -1, false, &target, &when);
        if (after >= 0) {
            int32_t a = t2_operand(t, left, &owns);
            t->depth = left;
            t2_place_all(t);
            t2_jump_if(t, OP_WORD(jand_si), OP_WORD(jnand_si), when, a, right.value, t2_exit_at(t, left) | (owns ? T2_X_OWNS_A : 0), pc + 1, target, after);
            return after;
        }
        t2_binary(t, OP_WORD(and_ss), OP_WORD(and_si), pc);
        break;
    }
    case OP_or: t2_binary(t, OP_WORD(or_ss), OP_WORD(or_si), pc); break;
    case OP_xor: t2_binary(t, OP_WORD(xor_ss), OP_WORD(xor_si), pc); break;
    case OP_shl: t2_binary(t, OP_WORD(shl_ss), OP_WORD(shl_si), pc); break;
    case OP_sar: t2_binary(t, OP_WORD(sar_ss), OP_WORD(sar_si), pc); break;
    case OP_shr: t2_binary(t, OP_WORD(shr_ss), OP_WORD(shr_si), pc); break;
    case OP_pow: t2_binary(t, OP_WORD(pow), 0, pc); break;
    case OP_lt: return COMPARISON(lt, false);
    case OP_lte: return COMPARISON(lte, false);
    case OP_gt: return COMPARISON(gt, false);
    case OP_gte: return COMPARISON(gte, false);
    case OP_eq: return COMPARISON(eq, false);
    case OP_neq: return COMPARISON(eq, true);
    case OP_strict_eq: case OP_strict_neq: {
        T2Value *right = &t->stack[t->depth - 1];
        bool negated = op == OP_strict_neq;
        if (right->kind == T2_TEXT && right->text->atom_type) {
            JSString *text = right->text;
            t->depth--;
            if (negated)
                return t2_question(t, at, next, OP_WORD(jntext), OP_WORD(jtext), OP_WORD(isnt_text), 0, text);
            return QUESTION(text, 0, text);
        }
        if (right->kind == T2_IMMEDIATE && (right->tag == JS_TAG_UNDEFINED || right->tag == JS_TAG_NULL)) {
            int tag = right->tag;
            t->depth--;
            if (negated)
                return t2_question(t, at, next, OP_WORD(jntag), OP_WORD(jtag), OP_WORD(isnt_tag), tag, NULL);
            return QUESTION(tag, tag, NULL);
        }
        return COMPARISON(seq, negated);
    }
    case OP_is_undefined_or_null: return QUESTION(nullish, 0, NULL);
    case OP_is_undefined: return QUESTION(tag, JS_TAG_UNDEFINED, NULL);
    case OP_is_null: return QUESTION(tag, JS_TAG_NULL, NULL);
    case OP_typeof_is_undefined: return QUESTION(type, JS_ATOM_undefined, NULL);
    case OP_typeof_is_function: return QUESTION(type, JS_ATOM_function, NULL);
    case OP_typeof:
        if (!t->starts[next] && t->code[next] == OP_push_atom_value && !t->starts[next + 5] && (t->code[next + 5] == OP_strict_eq || t->code[next + 5] == OP_strict_neq
                || t->code[next + 5] == OP_eq || t->code[next + 5] == OP_neq) && get_u32(t->code + next + 1) < JS_ATOM_END) {
            JSAtom atom = get_u32(t->code + next + 1);
            bool negated = t->code[next + 5] == OP_strict_neq || t->code[next + 5] == OP_neq;
            next += 6;
            if (negated)
                return t2_question(t, at, next, OP_WORD(jntype), OP_WORD(jtype), OP_WORD(isnt_type), atom, NULL);
            return QUESTION(type, atom, NULL);
        }
        t2_helper(t, T2H_typeof, pc);
        break;
    case OP_lnot: {
        T2Value *v = &t->stack[t->depth - 1];
        int target;
        bool when;
        if (v->kind == T2_IMMEDIATE && v->tag >= JS_TAG_INT && v->tag <= JS_TAG_UNDEFINED) {
            *v = (T2Value){ .kind = T2_IMMEDIATE, .tag = JS_TAG_BOOL, .value = !v->value };
            break;
        }
        if (t2_jump_after(t, at, at, false, &target, &when) >= 0)
            return t2_question(t, at, at, OP_WORD(jtrue), OP_WORD(jntrue), 0, 0, NULL);
        return t2_question(t, at, next, 0, 0, OP_WORD(isnt_true), 0, NULL);
    }
    case OP_if_true: case OP_if_true8: case OP_if_false: case OP_if_false8:
        return t2_question(t, at, at, OP_WORD(jtrue), OP_WORD(jntrue), 0, 0, NULL);
    case OP_goto: case OP_goto8: case OP_goto16: {
        int target = t2_target_of(t->code, at);
        t2_place_all(t);
        t2_emit_jump(t, target <= at ? OP_WORD(loop) : OP_WORD(goto), 0, 0, t2_exit_at(t, t->depth), pc + 1, target);
        break;
    }
    case OP_inc: case OP_dec: case OP_neg: case OP_plus: case OP_not: t2_helper(t, T2H_unary, pc); break;
    case OP_post_inc: case OP_post_dec: {
        T2Value v = t->stack[t->depth - 1];
        if (v.kind == T2_NAMED && !t->starts[next] && t2_is_put_of(t->code + next, v.value, t)) {
            int after = next + t2_size_of(t->code + next);
            if (after < t->length && !t->starts[after] && t->code[after] == OP_drop && (t->code[next] != OP_put_loc_check || (v.value < 64 && t->now.known >> v.value & 1))) {
                t->depth--;
                t2_place_names_of(t, v.value);
                t2_emit(t, OP_WORD(increment), VARIABLE_AT(v.value), op == OP_post_inc ? 1 : -1, 0, t2_exit_at(t, t->depth), pc + 1);
                return after + 1;
            }
        }
        t2_helper(t, T2H_post, pc);
        break;
    }

    case OP_get_field: case OP_get_field2:
        t2_field(t, get_u32(pc + 1), op == OP_get_field2, pc + 5);
        t->stack[t->depth - 1].name = get_u32(pc + 1);
        break;
    case OP_get_length: t2_field(t, JS_ATOM_length, false, pc + 1); break;
    case OP_put_field: {
        int object = t->depth - 2;
        bool owns;
        const void *ic = t2_new_ic(t, get_u32(pc + 1), pc + 5);
        t2_place(t, object + 1);
        int32_t a = t2_operand(t, object, &owns);
        t->depth -= 2;
        t2_emit(t, OP_WORD(set), a, STACK_AT(object + 1), 0, t2_exit_at(t, object) | (owns ? T2_X_OWNS_A : 0), ic);
        break;
    }
    case OP_define_field: {
        int object = t->depth - 2;
        const void *ic = t2_new_ic(t, get_u32(pc + 1), pc + 5);
        t2_join_literal(t, pc - t->code);
        t2_place(t, object + 1);
        t2_place(t, object);
        t->depth--;
        t2_emit(t, OP_WORD(define), STACK_AT(object), STACK_AT(object + 1), 0, t2_exit_at(t, t->depth), ic);
        break;
    }
    case OP_get_array_el: case OP_get_array_el2: {
        int object = t->depth - 2;
        bool owns_a, owns_b, keeps = op == OP_get_array_el2;
        int32_t a = t2_operand(t, object, &owns_a), key = t2_operand(t, object + 1, &owns_b);
        t->depth = object + keeps;
        t2_emit(t, OP_WORD(element), a, key, STACK_AT(t->depth), t2_exit_at(t, t->depth) | (owns_a && !keeps ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0), pc + 1);
        t2_push_placed(t);
        break;
    }
    case OP_put_array_el: {
        int object = t->depth - 3;
        bool owns_a, owns_b;
        t2_place(t, object + 2);
        int32_t a = t2_operand(t, object, &owns_a), key = t2_operand(t, object + 1, &owns_b);
        t->depth = object;
        t2_emit(t, OP_WORD(set_element), a, key, STACK_AT(object + 2), t2_exit_at(t, object) | (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0), pc + 1);
        break;
    }
    case OP_get_var: case OP_get_var_undef: {
        const void *ic = t2_new_ic(t, get_u32(pc + 1), pc + 5);
        t2_emit(t, OP_WORD(get_var), 0, op == OP_get_var, STACK_AT(t->depth), t2_exit_at(t, t->depth), ic);
        t2_push_placed(t);
        break;
    }
    case OP_in: return QUESTION_OF_TWO(in, pc + 1);
    case OP_instanceof: return QUESTION_OF_TWO(instanceof, t2_new_ic(t, JS_ATOM_NULL, pc + 1));

    case OP_call0: case OP_call1: case OP_call2: case OP_call3: t2_call_op(t, OP_WORD(call), op - OP_call0, 1, pc + 1); break;
    case OP_call: t2_call_op(t, OP_WORD(call), get_u16(pc + 1), 1, pc + 3); break;
    case OP_call_method: t2_call_op(t, t2_method_op(t, get_u16(pc + 1)), get_u16(pc + 1), 2, pc + 3); break;
    case OP_call_constructor: t2_call_op(t, OP_WORD(construct), get_u16(pc + 1), 2, pc + 1); break;
    case OP_tail_call: t2_call_op(t, OP_WORD(call), get_u16(pc + 1), 1, pc + 3); t2_return(t); break;
    case OP_tail_call_method: t2_call_op(t, t2_method_op(t, get_u16(pc + 1)), get_u16(pc + 1), 2, pc + 3); t2_return(t); break;
    case OP_return: t2_return(t); break;
    case OP_return_undef: t2_free_below(t, t->depth); t2_emit(t, OP_WORD(return_imm), 0, JS_TAG_UNDEFINED, 0, 0, NULL); break;
    case OP_object:
        if (t2_find_literal(t, pc - t->code)) {
            t2_emit(t, OP_WORD(literal), 0, 0, STACK_AT(t->depth), t2_exit_at(t, t->depth), (const void *)(uintptr_t)t->ic_count);
            t2_push_placed(t);
            break;
        }
        t2_emit(t, OP_WORD(new_object), 0, 0, STACK_AT(t->depth), t2_exit_at(t, t->depth), pc + 1);
        t2_push_placed(t);
        break;
    case OP_object_from: {
        int count = get_u16(pc + 1);
        const void *ic = t2_new_ic(t, JS_ATOM_NULL, pc + 3);
        for (int i = t->depth - count; i < t->depth; i++)
            t2_place(t, i);
        t->depth -= count;
        if (!t->failed)
            t->ics[t->ic_count - 1].way.offset = count;
        t2_emit(t, OP_WORD(object_from), STACK_AT(t->depth), 0, STACK_AT(t->depth), t2_exit_at(t, t->depth), ic);
        t2_push_placed(t);
        break;
    }
    case OP_field_name: break;
    case OP_inlined:
        switch (pc[1]) {
        case T2K_is_code: t2_ask_for_code(t, at); break;
        case T2K_enter: t2_enter_part(t, t2k_part(b, pc + 1)); break;
        case T2K_leave: t2_leave_part(t, t2k_part(b, pc + 1)); break;
        case T2K_captured: case T2K_captured_check: t2_captured_of(t, pc); break;
        case T2K_is_loop: case T2K_begin: case T2K_next: case T2K_put: case T2K_end: t2_step_of_loop(t, pc); break;
        case T2K_home_object:
            t2_emit(t, OP_WORD(home_of), STACK_AT(t2k_part(b, pc + 1)->function_at), 0, STACK_AT(t->depth), 0, NULL);
            t2_push_placed(t);
            break;
        default: abort();
        }
        break;
    case OP_for_of_next: {
        int32_t top = STACK_AT(t->depth);
        int target;
        bool when;
        int after = t2_jump_after(t, next, -1, false, &target, &when);
        if (after >= 0) {
            t2_place_all(t);
            uint32_t x = t2_exit_at(t, t->depth);
            t2_push_placed(t);
            t2_jump_if(t, OP_WORD(jdone), OP_WORD(jndone), when, top, -3 - pc[1], x, pc + 2, target, after);
            t2_note(t, top);
            return after;
        }
        t2_emit(t, OP_WORD(for_of_next), top, -3 - pc[1], 0, t2_exit_at(t, t->depth), pc + 2);
        t2_push_placed(t);
        t2_push_placed(t);
        break;
    }
    case OP_throw:
        t2_place(t, t->depth - 1);
        t2_emit(t, OP_WORD(raise), STACK_AT(t->depth - 1), 0, 0, t2_exit_at(t, t->depth - 1), pc + 1);
        break;
    case OP_catch:
        t2_emit(t, OP_WORD(catch), t2_target_of(t->code, at), 0, STACK_AT(t->depth), 0, NULL);
        t2_push_placed(t);
        break;
    case OP_gosub:
        t2_place_all(t);
        t2_emit(t, OP_WORD(int), at + 5, 0, STACK_AT(t->depth), 0, NULL);
        t2_emit_jump(t, OP_WORD(goto), 0, 0, 0, NULL, t2_target_of(t->code, at));
        break;
    case OP_nip_catch: t2_nip_catch(t, at, t->level[next] - 1); break;
    case OP_nop: break;
    case OP_ret:
        t2_place_all(t);
        t2_emit(t, OP_WORD(ret), STACK_AT(t->depth - 1), 0, 0, 0, pc);
        break;
    case OP_check_ctor_return: t2_helper(t, T2H_check_ctor_return, pc); break;
    case OP_await: case OP_yield: case OP_yield_star: case OP_async_yield_star:
        t2_place_all(t);
        t2_emit(t, OP_WORD(suspend), STACK_AT(t->depth), op == OP_await ? FUNC_RET_AWAIT : op == OP_yield ? FUNC_RET_YIELD : FUNC_RET_YIELD_STAR, JS_TAG_INT, 0, pc + 1);
        break;
    case OP_return_async: case OP_initial_yield:
        t2_place_all(t);
        t2_emit(t, OP_WORD(suspend), STACK_AT(t->depth), 0, JS_TAG_UNDEFINED, 0, pc + 1);
        break;

    case OP_special_object: if (pc[1] == OP_SPECIAL_OBJECT_ARGUMENTS) t->uses_arguments = true; t2_helper(t, T2H_special_object, pc); break;
    case OP_rest: t->uses_arguments = true; t2_helper(t, T2H_rest, pc); break;
    case OP_push_this:
        if (!b->is_strict_mode) {
            t2_helper(t, T2H_push_this, pc);
            break;
        }
        t2_emit(t, OP_WORD(this), 0, 0, STACK_AT(t->depth), 0, NULL);
        t2_push_placed(t);
        break;
    case OP_fclosure: case OP_fclosure8: t2_helper(t, T2H_closure, pc); break;
    case OP_array_from:
        t->spread = t2_spread_of(t, at);
        if (t->spread < 0)
            t2_helper(t, T2H_array_from, pc);
        else
            t2_immediate(t, JS_TAG_UNDEFINED, 0);
        break;
    case OP_apply: t2_helper(t, T2H_apply, pc); break;
    case OP_regexp: t2_helper(t, T2H_regexp, pc); break;
    case OP_get_super: t2_helper(t, T2H_get_super, pc); break;
    case OP_private_symbol: t2_helper(t, T2H_private_symbol, pc); break;
    case OP_set_name: t2_helper(t, T2H_set_name, pc); break;
    case OP_set_name_computed: t2_helper(t, T2H_set_name_computed, pc); break;
    case OP_set_proto: t2_helper(t, T2H_set_proto, pc); break;
    case OP_set_home_object: t2_helper(t, T2H_set_home_object, pc); break;
    case OP_define_method: case OP_define_method_computed: t2_helper(t, T2H_define_method, pc); break;
    case OP_define_class: case OP_define_class_computed: t2_helper(t, T2H_define_class, pc); break;
    case OP_define_array_el: t2_helper(t, T2H_define_array_el, pc); break;
    case OP_append:
        if (at != t->spread) {
            t2_helper(t, T2H_append, pc);
            break;
        }
        for (int i = t->depth - 5; i < t->depth; i++)
            t2_place(t, i);
        t2_emit(t, OP_WORD(helper), STACK_AT(t->depth), T2H_push_spread, 0, t2_exit_at(t, t->depth), pc);
        t->depth -= 5;
        t2_push_placed(t);
        next = at + 6;
        break;
    case OP_copy_data_properties: t2_place_all(t); t2_helper(t, T2H_copy_data_properties, pc); break;
    case OP_for_in_start: t2_helper(t, T2H_for_in_start, pc); break;
    case OP_for_in_next: t2_helper(t, T2H_for_in_next, pc); break;
    case OP_for_of_start: case OP_for_await_of_start: t2_helper(t, T2H_for_of_start, pc); break;
    case OP_iterator_get_value_done: t2_helper(t, T2H_iterator_get_value_done, pc); break;
    case OP_iterator_close: t2_helper(t, T2H_iterator_close, pc); break;
    case OP_iterator_next: t2_helper(t, T2H_iterator_next, pc); break;
    case OP_iterator_call: t2_helper(t, T2H_iterator_call, pc); break;
    case OP_check_object: t2_helper(t, T2H_check_object, pc); break;
    case OP_to_object: t2_helper(t, T2H_to_object, pc); break;
    case OP_to_propkey: case OP_to_propkey2: t2_helper(t, T2H_to_propkey, pc); break;
    case OP_get_super_value: t2_helper(t, T2H_get_super_value, pc); break;
    case OP_get_private_field: {
        int object = t->depth - 2;
        bool owns_a, owns_b;
        const void *ic = t2_new_ic(t, JS_ATOM_NULL, pc + 1);
        int32_t a = t2_operand(t, object, &owns_a), name = t2_operand(t, object + 1, &owns_b);
        t->depth = object;
        t2_emit(t, OP_WORD(private_get), a, name, STACK_AT(object), t2_exit_at(t, object) | (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0), ic);
        t2_push_placed(t);
        break;
    }
    case OP_put_private_field: {
        int object = t->depth - 3;
        bool owns_a, owns_b;
        const void *ic = t2_new_ic(t, JS_ATOM_NULL, pc + 1);
        t2_place(t, object + 1);
        int32_t a = t2_operand(t, object, &owns_a), name = t2_operand(t, object + 2, &owns_b);
        t->depth = object;
        t2_emit(t, OP_WORD(private_set), a, name, STACK_AT(object + 1), t2_exit_at(t, object) | (owns_a ? T2_X_OWNS_A : 0) | (owns_b ? T2_X_OWNS_B : 0), ic);
        break;
    }
    case OP_define_private_field: {
        int object = t->depth - 3;
        bool owns_name;
        const void *ic = t2_new_ic(t, JS_ATOM_NULL, pc + 1);
        t2_place(t, object + 2);
        t2_place(t, object);
        int32_t name = t2_operand(t, object + 1, &owns_name);
        t->depth = object + 1;
        t2_emit(t, OP_WORD(private_define), STACK_AT(object), name, STACK_AT(object + 2), t2_exit_at(t, t->depth) | (owns_name ? T2_X_OWNS_B : 0), ic);
        break;
    }
    case OP_check_brand: {
        const void *ic = t2_new_ic(t, JS_ATOM_NULL, pc + 1);
        t2_place(t, t->depth - 2);
        t2_place(t, t->depth - 1);
        t2_emit(t, OP_WORD(private_brand), STACK_AT(t->depth - 2), STACK_AT(t->depth - 1), 0, t2_exit_at(t, t->depth), ic);
        break;
    }
    case OP_add_brand: {
        int object = t->depth - 2;
        bool owns_home;
        const void *of_home = t2_new_ic(t, JS_ATOM_NULL, pc + 1), *of_object = t2_new_ic(t, JS_ATOM_NULL, pc + 1);
        t2_place(t, object);
        int32_t home = t2_operand(t, object + 1, &owns_home);
        t->depth = object + 1;
        t2_emit(t, OP_WORD(private_mark), home, 0, STACK_AT(object + 1), t2_exit_at(t, t->depth) | (owns_home ? T2_X_OWNS_A : 0), of_home);
        t2_emit(t, OP_WORD(undefined), 0, 0, STACK_AT(object + 2), 0, NULL);
        t2_emit(t, OP_WORD(private_define), STACK_AT(object), STACK_AT(object + 1), STACK_AT(object + 2), t2_exit_at(t, t->depth), of_object);
        t2_emit(t, OP_WORD(free), STACK_AT(object), 0, 0, 0, NULL);
        t->depth = object;
        break;
    }
    case OP_delete: t2_helper(t, T2H_delete, pc); break;
    case OP_private_in: return QUESTION_OF_TWO(in, pc + 1);
    case OP_put_var: case OP_put_var_init: t2_helper(t, T2H_put_var, pc); break;
    case OP_close_loc: {
        int index = b->arg_count + get_u16(pc + 1);
        t2_place_names_of(t, index);
        t2_emit(t, OP_WORD(close_loc), STACK_AT(t->depth), T2H_close_loc, b->vardefs[index].var_ref_idx * sizeof(JSVarRef *), t2_exit_at(t, t->depth), pc);
        break;
    }
    case OP_check_ctor: t2_helper(t, T2H_check_ctor, pc); break;
    case OP_init_ctor: t->uses_arguments = true; t2_helper(t, T2H_init_ctor, pc); break;
    case OP_keep_thrown: t2_helper(t, T2H_keep_thrown, pc); break;
    default: {
        int pops, pushes;
        t2_place_all(t);
        t2_emit(t, OP_WORD(leave), STACK_AT(t->depth), 0, 0, 0, pc);
        t2_stack_change(pc, &pops, &pushes);
        t->depth += pushes - pops;
        if (next < t->length && t->level[next] != 0xffff) {
            if (!t->starts[next])
                t->facts[next] = t2_flow(t, pc, t->now);
            t->starts[next] |= T2_IS_START;
            t->depth = t->level[next];
        }
        for (int i = 0; i < t->depth; i++)
            t->stack[i] = (T2Value){ .kind = T2_IN_PLACE };
        break;
    }
    }
    return next;
}

static bool t2_takes_cache(uint64_t op)
{
    return op == OP_WORD(literal) || op == OP_WORD(object_from) || op == OP_WORD(get) || op == OP_WORD(get_free) || op == OP_WORD(length) || op == OP_WORD(set) || op == OP_WORD(define) || op == OP_WORD(get_var)
        || op == OP_WORD(private_get) || op == OP_WORD(private_set) || op == OP_WORD(private_define) || op == OP_WORD(private_brand) || op == OP_WORD(private_mark)
        || op == OP_WORD(get_number) || op == OP_WORD(instanceof) || op == OP_WORD(jinstanceof) || op == OP_WORD(jninstanceof);
}

#ifdef T2_NATIVE
#include "t2_native.h"

/// How many times as many calls or turns as before a translation a function waits for its next attempt: a process that stays full is asked rarely.
#define T2_ASKS_AFTER 64

/// The limit of the process has refused the region. That was not an attempt of the function, so it gets another one later.
static void t2_ask_later(JSFunctionBytecode *b)
{
    b->t2_calls = t2_calls_before - T2_ASKS_AFTER * t2_calls_before;
    b->t2_loops = T2_LOOPS_BEFORE - T2_ASKS_AFTER * T2_LOOPS_BEFORE;
}
#else
static void t2_close(JSRuntime *rt) {}
#endif
/// Whether this program has the second compiler. t2_target.h says for which systems there is one, and a form without machine code has none.
#if defined(T2_NATIVE) && defined(J2_HAS_WRITER) && !defined(J2_NONE)
#define J2_IS_BUILT 1
#else
#define J2_IS_BUILT 0
#endif

/// Whether a loop of the engine stands in a second listing.
static bool t2_has_loop(const JSFunctionBytecode *b)
{
    for (int i = 1; b->parts && i < b->parts->count; i++)
        if (b->parts->list[i].loop)
            return true;
    return false;
}

static void t2_free_code(JSRuntime *rt, T2Code *code)
{
    if (code->b->parts) {
        bool was_full = rt->t2_second_bytes >= t2_second_room;
        rt->t2_second_bytes -= code->native_size;
        if (t2_has_loop(code->b))
            rt->t2_loop_bytes -= code->native_size;
        rt->t2_has_room_again |= was_full && rt->t2_second_bytes < t2_second_room;
    }
    for (uint32_t i = 0; i < code->ic_count; i++)
        t2_empty_way(rt, &code->ics[i].way);
    for (uint32_t i = 0; i < code->met_count; i++)
        t2_empty_met(rt, &code->mets[i]);
    j2_free_past(rt, code);
    list_del(&code->link);
#ifdef T2_NATIVE
    t2_native_freed(rt, code->block);
#else
    js_free_rt(rt, code->ics);
#endif
    js_free_rt(rt, code->entries);
    js_free_rt(rt, code);
}

#include "t2_looks.h"

/// Makes the list of operations. The jumps in it still count in words, and what a place beside the code will hold stands in the operation itself.
static bool t2_list(T2Builder *t)
{
    JSContext *ctx = t->ctx;
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = t->b;
    int n = t->length, at;

    t->level = js_malloc_rt(rt, sizeof(uint16_t) * n);
    t->catch_at = js_malloc_rt(rt, sizeof(int32_t) * n);
    t->starts = js_calloc_rt(rt, 1, n + 8);
    t->places = js_malloc_rt(rt, sizeof(uint32_t) * n);
    t->facts = js_malloc_rt(rt, sizeof(T2Facts) * n);
    t->checked = js_calloc_rt(rt, 1, t->first_stack + b->stack_size + 1);
    t->stack = js_malloc_rt(rt, sizeof(T2Value) * (b->stack_size + 8));
    if (!t->level || !t->catch_at || !t->starts || !t->places || !t->facts || !t->checked || !t->stack || !t2_measure(t))
        return false;
    t->starts[0] |= T2_IS_START;
    memset(t->places, 0xff, sizeof(uint32_t) * n);
    t2_find_facts(t);
    bool falls = false;
    if (!b->parts || t->has_notes)
        t2_emit(t, OP_WORD(count), 0, 0, 0, 0, b);
    for (int i = 0; i < b->arg_count; i++)
        t2_note(t, VARIABLE_AT(i));
    for (at = 0; at < n && !t->failed;) {
        if (t->level[at] == 0xffff) {
            at += t2_size_of(t->code + at);
            falls = false;
            continue;
        }
        if (t->starts[at] || !falls) {
            if (falls)
                t2_place_all(t);
            t->depth = t->level[at];
            for (int i = 0; i < t->depth; i++)
                t->stack[i] = (T2Value){ .kind = T2_IN_PLACE };
            t->now = t->starts[at] ? t->facts[at] : (T2Facts){ 0 };
            t->block_word = t->word_count;
            t->starts[at] |= T2_IS_START;
            t->entries++;
            t2_note_depth(t, true, at);
        }
        t->places[at] = t->word_count;
        int next = t2_instruction(t, at), last = at;
        for (int i = at; i < next; i += t2_size_of(t->code + i)) {
            t->now = t2_flow(t, t->code + i, t->now);
            last = i;
            if (i != at)
                t->starts[i] = 0;
        }
        if (t->has_notes && last == at)
            t2_note_after(t, t->code + at);
        t2_note_depth(t, false, next);
        if (t->code[last] == OP_gosub)
            t->now = (T2Facts){ 0 };
        falls = !t2_ends_block(t->code[last]);
        at = next;
    }
    for (int i = 0; i < t->end_count; i++) {
        T2End *end = &t->ends[i];
        end->place = t->word_count;
        t->depth = t->level[end->target] - 1;
        t2_note_depth(t, true, end->target);
        t2_emit(t, OP_WORD(imm), end->value, JS_TAG_BOOL, STACK_AT(t->level[end->target] - 1), 0, NULL);
        t2_emit_jump(t, OP_WORD(goto), 0, 0, 0, NULL, end->target);
    }
    if (t->failed || !t->word_count)
        return false;
    t2_emit(t, OP_WORD(leave), STACK_AT(0), 0, 0, 0, t->code);
    T2_MAKES(t);
    for (uint32_t i = 0; i < t->jump_count; i++) {
        uint32_t from = t->jumps[i][0], target = t->jumps[i][1], to = target < (uint32_t)n ? t->places[target] : t->ends[target - n].place;
        assert(to != T2_NO_PLACE);
        t->words[from + 2] = (t->words[from + 2] & ~0xffffffffull) | (uint32_t)(int32_t)(((int64_t)to - from) * 8);
    }
    return !t->failed;
}

static void t2_list_end(T2Builder *t)
{
    void *all[] = { t->literals, t->level, t->catch_at, t->starts, t->places, t->facts, t->checked, t->stack, t->words, t->jumps, t->ics, t->depths };
    for (int i = 0; i < countof(all); i++)
        js_free_rt(t->ctx->rt, all[i]);
}

/// Whether the listing of a function gets notes. They lie beside the machine code, so a form without that has none.
static bool t2_takes_notes(const JSFunctionBytecode *b)
{
#ifdef T2_NATIVE
    return j2_is_on && b->func_kind == JS_FUNC_NORMAL && !b->backtrace_barrier;
#else
    return false;
#endif
}

static T2Builder t2_builder_for(JSContext *ctx, JSFunctionBytecode *b)
{
    return (T2Builder){ .ctx = ctx, .b = b, .code = b->byte_code_buf, .length = b->byte_code_len, .first_stack = b->arg_count + b->var_count, .spread = -1,
        .has_notes = t2_takes_notes(b) };
}

static no_inline void t2_translate(JSContext *ctx, JSFunctionBytecode *b)
{
    JSRuntime *rt = ctx->rt;
    T2Builder builder = t2_builder_for(ctx, b), *t = &builder;
    int n = t->length, at;
    T2Code *code = NULL;
    uint64_t began = unlikely(t2_log) ? js__hrtime_ns() : 0;

    if (!t2_enabled || n > 60000 || b->stack_size > 1000 || b->backtrace_barrier || js_is_unread(b))
        return;
#ifdef T2_NATIVE
    if (rt->t2_native_off || !rt->t2_code_size)
        return;
#endif
    if (!rt->t2_lookups && !t2_make_table(rt))
        return;
    if (!t2_list(t))
        goto done;
#ifdef T2_NATIVE
    code = js_malloc_rt(rt, sizeof(T2Code));
#else
    code = js_malloc_rt(rt, sizeof(T2Code) + sizeof(uint64_t) * t->word_count);
#endif
    if (!code)
        goto done;
    uint32_t refs_at = (b->arg_count + b->var_count + b->stack_size + T2_ROOM) * sizeof(JSValue);
    *code = (T2Code){ .b = b, .j2_entry = j2_entry_in_c(), .ics = t->ics, .ic_count = t->ic_count, .word_count = t->word_count, .uses_arguments = t->uses_arguments, .pure_args = !b->var_ref_count && !t->writes_arg, .small_frame = !b->var_ref_count && b->arg_count + b->var_count + b->stack_size + T2_ROOM <= T2_SMALL_FRAME,
        .held = b->arg_count + b->var_count, .var_at = b->arg_count * sizeof(JSValue), .refs_at = refs_at, .frame_bytes = refs_at + b->var_ref_count * sizeof(JSVarRef *),
        .head = { .var_ref_count = b->var_ref_count, .arg_count = b->arg_count, .is_strict_mode = b->is_strict_mode } };
    if (!b->parts || t->has_notes) {
        code->runs_left = b->parts ? j2_runs_before : t2_runs_before;
        code->waits_for_second = b->parts != NULL;
        t->words[T2_WORDS - 1] = (uint64_t)(uintptr_t)&code->runs_left;
    }
    code->fits_small_frame = code->small_frame;
    code->only_looks = !b->parts && t2_may_only_look(b);
    code->has_calls = t->has_calls;
#ifdef LOKMA_PLANS
    code->asks_plans = p_will_ask(rt, b);
    code->small_frame &= !code->asks_plans;
#endif
    code->small_frame &= !code->only_looks;
    code->entries = js_malloc_rt(rt, sizeof(T2Entry) * (t->entries + 1));
    if (!code->entries) {
        js_free_rt(rt, code);
        goto done;
    }
    T2IC *ics = t->ics;
#ifdef T2_NATIVE
    T2Block *block = t2_block_for(t, t->words);
    if (!block) {
        if (!rt->t2_region && !rt->t2_native_off)
            t2_ask_later(b);
        goto no_room;
    }
    ics = t2_caches_of(block);
    if (t->ic_count)
        memcpy(ics, t->ics, sizeof(T2IC) * t->ic_count);
#endif
    for (uint32_t i = 0; i < t->word_count; i += T2_WORDS)
        if (t2_takes_cache(t->words[i]))
            t->words[i + 3] = (uint64_t)(uintptr_t)&ics[t->words[i + 3] - 1];
    for (at = 0; at < n; at += t2_size_of(t->code + at))
        if (t->starts[at] && t->level[at] != 0xffff && code->entry_count < (uint32_t)t->entries) {
            assert(t->places[at] != T2_NO_PLACE);
            code->entries[code->entry_count++] = (T2Entry){ at, t->places[at] * 8 };
        }
    code->ics = ics;
#ifdef T2_NATIVE
    if (!t2_assemble(t, code, t->words, block)) {
    no_room:
        t2_native_refused(rt, block);
        js_free_rt(rt, code->entries);
        js_free_rt(rt, code);
        goto done;
    }
#else
    for (uint32_t i = 0; i < t->word_count; i += T2_WORDS)
        t->words[i] = (uint64_t)(uintptr_t)t2_handlers[t->words[i]];
    memcpy(code->words, t->words, sizeof(uint64_t) * t->word_count);
    code->start = code->base = (const char *)code->words;
    t->ics = NULL;
#endif
    list_add_tail(&code->link, &rt->t2_codes);
    b->t2 = b->t2_own = code;
    if (b->parts)
        rt->t2_second_bytes += code->native_size;
    if (t2_has_loop(b))
        rt->t2_loop_bytes += code->native_size;
    if (unlikely(t2_log)) {
        char name[128];
        fprintf(t2_log, "%s\t%d\t%u\t%u\t%u\t%u\t%d\t%u\t%llx\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), n, t->word_count / T2_WORDS, code->native_size, code->ic_count, code->entry_count, b->line_num, (uint32_t)(js__hrtime_ns() - began), (unsigned long long)(uintptr_t)code->base);
        fflush(t2_log);
    }
done:
    t2_list_end(t);
}

/// The place of the entry for a position in the bytecode, `entry_count` if no block starts there.
static uint32_t t2_entry_index(const T2Code *code, uint32_t pc)
{
    uint32_t low = 0, high = code->entry_count;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (code->entries[middle].pc < pc)
            low = middle + 1;
        else
            high = middle;
    }
    return low < code->entry_count && code->entries[low].pc == pc ? low : code->entry_count;
}

/// Where the second form goes on for a position in the bytecode, or NULL if no block starts there.
static const uint64_t *t2_entry(T2Code *code, uint32_t pc)
{
    uint32_t i = t2_entry_index(code, pc);
    return i < code->entry_count ? (const uint64_t *)(code->base + code->entries[i].at) : NULL;
}

/// t2_entry() for a function that goes on again and again: mostly at the place where it was entered last, or at the next one.
static const uint64_t *t2_entry_near(T2Code *code, uint32_t pc, uint32_t *entered)
{
    uint32_t i = *entered;

    if (i >= code->entry_count || code->entries[i].pc != pc) {
        i++;
        if (i >= code->entry_count || code->entries[i].pc != pc)
            i = t2_entry_index(code, pc);
        if (i == code->entry_count)
            return NULL;
        if (*entered > T2_WATCHED_LAST && code->runs_left) {
            --*entered;
            t2_watch_on(code, &container_of(entered, JSAsyncFunctionState, t2_near)->frame);
        } else {
            *entered = i;
        }
    }
    return (const uint64_t *)(code->base + code->entries[i].at);
}

static void t2_made(JSContext *ctx, JSFunctionBytecode *b)
{
    if (unlikely(t2_translates_all))
        t2_translate(ctx, b);
}

/// LOKMA_JIT is the number of calls before a function is translated: 0 for never, 1 at its first call, `all` as soon as it is
/// there. Without it the build decides (`T2_IS_ON`). LOKMA_JIT_LOG names a file that gets one line for each translated function.
/// LOKMA_INLINE is the number of runs before a function gets a second listing, 0 for never. LOKMA_JIT2 is the number of runs with notes before the second compiler
/// takes a function, 0 for never, 1 for the usual number; without it the build decides (`J2_IS_ON`). Read once for all threads.
static void t2_read_switches_once(void)
{
    t2_check_flags();
    const char *calls = getenv("LOKMA_JIT"), *log = getenv("LOKMA_JIT_LOG"), *runs = getenv("LOKMA_INLINE");
    if (runs) {
        t2_makes_second = atoi(runs) > 0;
        t2_runs_before = t2_makes_second ? atoi(runs) : T2_RUNS_BEFORE;
        if (t2_runs_before < 100)
            t2_runs_watched = t2_runs_apart = 1, t2_runs_waited = 4;
    }
    const char *second = getenv("LOKMA_JIT2");
    if (second) {
        j2_is_on = J2_IS_BUILT && atoi(second) > 0;
        if (atoi(second) > 1)
            j2_runs_before = atoi(second);
    }
    j2_read_log();
    if (log)
        t2_log = fopen(log, "a");
    if (calls && !strcmp(calls, "all")) {
        t2_enabled = t2_translates_all = true;
        t2_calls_before = 1;
    } else if (calls) {
        t2_enabled = atoi(calls) != 0;
        t2_calls_before = max_int(1, atoi(calls));
    }
}

static void t2_read_switches(void)
{
    static js_once_t once = JS_ONCE_INIT;
    js_once(&once, t2_read_switches_once);
}

/// For `process.versions`.
static bool t2_is_on(const JSRuntime *rt)
{
#ifdef T2_NATIVE
    return t2_enabled && t2_native_works(rt);
#else
    return t2_enabled;
#endif
}
