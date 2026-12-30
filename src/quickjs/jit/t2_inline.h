/// The second listing of a function that runs often: its own operations, with other things in place of some of them. Here the operations of a small
/// function stand in place of its call:
///
///         inlined is_code     asks whether the function on the stack is the one that was met here, and jumps to `slow` if not
///         inlined enter       makes room for its variables
///         ...                 its operations. They find arguments and variables where they lie on the stack
///         inlined leave       its result takes the place of all that
///     join:
///         ...
///     slow:                   behind everything else
///         call                the operation of the first listing
///         goto join
///
/// It is bytecode, and the interpreter can run it from the beginning of each operation: what exists then is in the variables and on the stack of the
/// frame. So an exception, a collection or the interpreter that takes over finds nothing special.
///
/// The listing is made in one walk over the first one. At each operation the layers are asked (`t2s_layers`). One that puts something in place of it
/// writes that at the end of the listing and says how many bytes of the first listing it covers. If none does, the operation is copied.

enum {
    T2S_MOST_CALLER = 4000,
    /// So many bytes may go in for a call that runs in every second run of the caller or more often, and fewer, in proportion, for one that runs less.
    T2S_MOST_INNER = 600,
    T2S_LEAST_INNER = 24,
    /// A callback that is written into the call of a loop runs there and nowhere else, so what a request touches does not grow. The machine code that it
    /// had of its own stays, though: for the memory it is a copy.
    T2S_MOST_CALLBACK = 1800,
    /// Long callbacks could take all the room of the second listings, and the functions beside them would get none. So those with a loop share a quarter.
    T2S_LOOPS_PART = 4,
    /// For a function whose answers are remembered (t2_looks.h). A longer one is better asked.
    T2S_MOST_LOOKING = 60,
    T2S_MOST_LISTING = 16000,
    /// So many times as long as the first listing, and so many bytes more, may a second one get.
    T2S_TIMES = 4,
    T2S_MORE = 2000,
    T2S_MOST_PARTS = 255,
    T2S_MOST_STACK = 220,
    /// So much deeper may the stack of an async function get. Its frame keeps the room for that as long as the function waits, and a server has as many
    /// of those as requests that wait.
    T2S_MORE_WHEN_WAITING = 12,
    /// How many functions may stand inside of each other, without the caller itself.
    T2S_MOST_DEPTH = 5,
    /// A place that has met another function more often than once in so many times knows none.
    T2S_ONE_OTHER_IN = 8,
};

/// Where a jump goes that is not a place of the first listing: behind the last operation of the part.
#define T2S_END (-1)

/// A question that can say no, and the operations that are done then: those of the first listing of `part` from `at` on, `covers` bytes.
typedef struct T2Slow {
    uint32_t question, join;
    int part, at, covers;
} T2Slow;

typedef struct T2SecondJump {
    uint32_t at;
    int part, target;
} T2SecondJump;

typedef struct T2Second {
    JSContext *ctx;
    JSFunctionBytecode *b;
    /// The operation that has its turn: its place in the first listing of `part`, its size there, and how deep the stack of the frame is in front of it.
    /// A layer that writes something for several operations makes `covers` larger first.
    int part, at, covers, level;
    uint8_t *code;
    uint32_t size, code_size;
    JSPart *parts;
    uint32_t part_count, part_size;
    JSPartRange *ranges;
    uint32_t range_count, range_size;
    JSValue *constants;
    uint32_t constant_count, constant_size;
    T2SecondJump *jumps;
    uint32_t jump_count, jump_size;
    T2Slow *slow;
    uint32_t slow_count, slow_size;
    bool failed;
} T2Second;

static bool t2s_grow(T2Second *s, void **array, uint32_t *size, uint32_t wanted, size_t item)
{
    if (wanted <= *size)
        return true;
    uint32_t bigger = max_int(wanted, *size * 2 + 32);
    void *grown = js_realloc_rt(s->ctx->rt, *array, bigger * item);
    if (!grown) {
        s->failed = true;
        return false;
    }
    *array = grown;
    *size = bigger;
    return true;
}

/// Writes one operation, which comes from the one that has its turn. If it is as long as that one, each byte comes from the same byte there.
static void t2s_put(T2Second *s, const uint8_t *bytes, int count)
{
    enum { UNBROKEN = UINT16_MAX };
    uint32_t last = count == s->covers ? UNBROKEN : s->covers - 1;
    JSPartRange *range = s->range_count ? &s->ranges[s->range_count - 1] : NULL;

    if (s->failed || s->size + count > T2S_MOST_LISTING) {
        s->failed = true;
        return;
    }
    if (!t2s_grow(s, (void **)&s->code, &s->code_size, s->size + count, 1))
        return;
    if (!range || range->part != s->part || range->last != last || range->from + (last == UNBROKEN ? s->size - range->start : 0) != (uint32_t)s->at) {
        if (!t2s_grow(s, (void **)&s->ranges, &s->range_size, s->range_count + 1, sizeof(JSPartRange)))
            return;
        s->ranges[s->range_count++] = (JSPartRange){ .start = s->size, .from = s->at, .last = last, .part = s->part };
    }
    memcpy(s->code + s->size, bytes, count);
    s->size += count;
}

static void t2s_op(T2Second *s, int op) { t2s_put(s, &(uint8_t){ op }, 1); }

static void t2s_op16(T2Second *s, int op, int operand)
{
    uint8_t bytes[3] = { op };
    put_u16(bytes + 1, operand);
    t2s_put(s, bytes, 3);
}

static void t2s_op32(T2Second *s, int op, uint32_t operand)
{
    uint8_t bytes[5] = { op };
    put_u32(bytes + 1, operand);
    t2s_put(s, bytes, 5);
}

static void t2s_kind_of(T2Second *s, int kind, int part, uint32_t operand)
{
    uint8_t bytes[8] = { OP_inlined, kind };
    put_u32(bytes + 2, operand);
    put_u16(bytes + 6, part);
    t2s_put(s, bytes, 8);
}
static void t2s_kind(T2Second *s, int kind, int part) { t2s_kind_of(s, kind, part, 0); }

/// `target` is a place in the first listing of the part, or T2S_END. It is filled in when the part ends.
static void t2s_jump(T2Second *s, int op, int part, int target)
{
    t2s_op32(s, op, 0);
    if (!s->failed && t2s_grow(s, (void **)&s->jumps, &s->jump_size, s->jump_count + 1, sizeof(T2SecondJump)))
        s->jumps[s->jump_count++] = (T2SecondJump){ .at = s->size - 4, .part = part, .target = target };
}

/// Writes a question about what has its turn. If it says no, the frame is as it was in front of that, and all that `covers` names is then done as in
/// the first listing. There may be no jump among it. Gives the number for t2s_join().
static int t2s_ask(T2Second *s, int kind, int operand)
{
    if (s->failed || !t2s_grow(s, (void **)&s->slow, &s->slow_size, s->slow_count + 1, sizeof(T2Slow)))
        return 0;
    s->slow[s->slow_count] = (T2Slow){ .question = s->size, .part = s->part, .at = s->at, .covers = s->covers };
    t2s_kind(s, kind, operand);
    return s->slow_count++;
}

/// Here the short way and the operation itself come together, with a stack that is equally deep.
static void t2s_join(T2Second *s, int number)
{
    if (!s->failed)
        s->slow[number].join = s->size;
}

/// A part stands in place of the operation that has its turn. Gives its number. The operation has its turn again behind t2s_part_end().
static int t2s_part_begin(T2Second *s, JSPart part)
{
    if (s->failed || !t2s_grow(s, (void **)&s->parts, &s->part_size, s->part_count + 1, sizeof(JSPart)))
        return 0;
    part.parent = s->part;
    part.call_at = s->at + s->covers - 1;
    s->parts[s->part_count] = part;
    return s->part_count++;
}

/// Every jump of the part to its end, or into its own operations, finds its target now. `places` says where those have gone. One that leads into the
/// middle of what a layer has covered has none, and then there is no second listing.
static void t2s_part_end(T2Second *s, int part, const uint32_t *places, uint32_t first_jump)
{
    for (uint32_t i = first_jump; i < s->jump_count && !s->failed; i++) {
        const T2SecondJump *jump = &s->jumps[i];
        assert(jump->part == part);
        uint32_t to = jump->target == T2S_END ? s->size : places[jump->target];
        s->failed |= to == T2_NO_PLACE;
        put_u32(s->code + jump->at, to - jump->at);
    }
    s->jump_count = first_jump;
}

/// Whether an operation may stand in a function that goes into another one. Such a function writes no captured variable and gives none, makes no
/// closure, catches nothing, never waits, and asks for nothing that belongs to a frame of its own. What is not named here stays out.
static bool t2s_may_go(const JSFunctionBytecode *b, const uint8_t *pc)
{
    switch (*pc) {
    case OP_special_object:
        return pc[1] == OP_SPECIAL_OBJECT_HOME_OBJECT || pc[1] == OP_SPECIAL_OBJECT_THIS_FUNC || pc[1] == OP_SPECIAL_OBJECT_NEW_TARGET;
    case OP_push_this:
        return b->is_strict_mode;
    case OP_get_var_ref: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3: case OP_get_var_ref_check: case OP_rest:
    case OP_push_i32: case OP_push_const: case OP_push_const8: case OP_push_atom_value: case OP_push_empty_string: case OP_private_symbol: case OP_push_bigint_i32:
    case OP_push_minus1: case OP_push_0: case OP_push_1: case OP_push_2: case OP_push_3: case OP_push_4: case OP_push_5: case OP_push_6: case OP_push_7: case OP_push_i8: case OP_push_i16:
    case OP_undefined: case OP_null: case OP_push_false: case OP_push_true: case OP_object: case OP_object_from: case OP_field_name: case OP_array_from: case OP_regexp:
    case OP_drop: case OP_nip: case OP_nip1: case OP_dup: case OP_dup1: case OP_dup2: case OP_dup3: case OP_insert2: case OP_insert3: case OP_insert4: case OP_perm3: case OP_perm4: case OP_perm5:
    case OP_swap: case OP_swap2: case OP_rot3l: case OP_rot3r: case OP_rot4l: case OP_rot5l: case OP_nop:
    case OP_call: case OP_call0: case OP_call1: case OP_call2: case OP_call3: case OP_call_method: case OP_tail_call: case OP_tail_call_method: case OP_call_constructor: case OP_apply:
    case OP_return: case OP_return_undef: case OP_throw: case OP_if_true: case OP_if_false: case OP_if_true8: case OP_if_false8: case OP_goto: case OP_goto8: case OP_goto16:
    case OP_get_var: case OP_get_var_undef: case OP_put_var:
    case OP_get_field: case OP_get_field2: case OP_get_length: case OP_put_field: case OP_get_private_field: case OP_put_private_field: case OP_private_in: case OP_define_private_field: case OP_check_brand: case OP_add_brand:
    case OP_get_array_el: case OP_get_array_el2: case OP_put_array_el: case OP_define_field: case OP_define_array_el: case OP_append: case OP_copy_data_properties:
    case OP_set_name: case OP_set_name_computed: case OP_set_proto: case OP_delete: case OP_in: case OP_instanceof:
    case OP_get_loc: case OP_put_loc: case OP_set_loc: case OP_get_loc8: case OP_put_loc8: case OP_set_loc8: case OP_get_loc0_loc1:
    case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3: case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3:
    case OP_set_loc0: case OP_set_loc1: case OP_set_loc2: case OP_set_loc3: case OP_set_loc_uninitialized: case OP_get_loc_check: case OP_put_loc_check: case OP_inc_loc: case OP_dec_loc: case OP_add_loc:
    case OP_get_arg: case OP_put_arg: case OP_set_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
    case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3: case OP_set_arg0: case OP_set_arg1: case OP_set_arg2: case OP_set_arg3:
    case OP_check_object: case OP_to_object: case OP_to_propkey: case OP_to_propkey2:
    case OP_for_in_start: case OP_for_in_next: case OP_for_of_start: case OP_for_of_next: case OP_iterator_get_value_done: case OP_iterator_close: case OP_iterator_next: case OP_iterator_call: case OP_nip_catch:
    case OP_neg: case OP_plus: case OP_inc: case OP_dec: case OP_post_inc: case OP_post_dec: case OP_not: case OP_lnot: case OP_typeof:
    case OP_add: case OP_sub: case OP_mul: case OP_div: case OP_mod: case OP_pow: case OP_shl: case OP_sar: case OP_shr: case OP_and: case OP_or: case OP_xor:
    case OP_lt: case OP_lte: case OP_gt: case OP_gte: case OP_eq: case OP_neq: case OP_strict_eq: case OP_strict_neq:
    case OP_is_undefined: case OP_is_null: case OP_is_undefined_or_null: case OP_typeof_is_undefined: case OP_typeof_is_function:
        return true;
    default:
        return false;
    }
}

/// What does not depend on the place is asked once for each function.
static bool t2s_goes_in(T2Code *met)
{
    enum { UNKNOWN, YES, NO };
    const JSFunctionBytecode *b = met->b;

    if (met->goes_in == UNKNOWN) {
        bool goes = b->func_kind == JS_FUNC_NORMAL && !b->var_ref_count && !b->backtrace_barrier && b->byte_code_len <= (met->only_looks ? T2S_MOST_LOOKING : T2S_MOST_INNER);
        for (int at = 0; goes && at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at)) {
            goes = t2s_may_go(b, b->byte_code_buf + at);
            met->takes_rest |= b->byte_code_buf[at] == OP_rest;
        }
        met->goes_in = goes ? YES : NO;
    }
    return met->goes_in == YES;
}

/// The function that a call has met in the watched runs, or NULL if there was none, or another one too often. `after` is the end of the call in the
/// first listing of `b`, and `often` how often it ran in sixteen of those runs.
static T2Code *t2s_noted(JSRuntime *rt, const JSFunctionBytecode *b, const uint8_t *after, uint32_t *often)
{
    const T2Note *note = rt->t2_watch && b->t2_own && b->t2_own->watched ? t2_note_of(rt->t2_watch, after, false) : NULL;
    if (!note || note->others * T2S_ONE_OTHER_IN > note->times)
        return NULL;
    *often = 16 * note->times / b->t2_own->watched;
    return note->met->t2_own;
}

/// The function that the call has met that has its turn. The notes of a function that has a second listing are gone, but that one knows it.
/// `often` counts for sixteen runs of the function that the listing is made for.
static T2Code *t2s_met(const T2Second *s, uint32_t *often)
{
    const JSFunctionBytecode *b = s->parts[s->part].code;
    const uint32_t last = s->at + s->covers - 1;
    T2Code *met = NULL;

    if (!b->second || !s->part) {
        met = t2s_noted(s->ctx->rt, b, b->byte_code_buf + last + 1, often);
    } else {
        for (int i = 1; i < b->second->parts->count && !met; i++) {
            const JSPart *part = &b->second->parts->list[i];
            if (part->code && !part->loop && !part->parent && part->call_at == last) {
                met = part->code->t2_own;
                *often = part->often;
            }
        }
    }
    if (met && s->part)
        *often = min_int64((uint64_t)*often * s->parts[s->part].often / 16, UINT16_MAX);
    return met;
}

/// Whether a function is short enough for a call that runs so often, and the listing for it.
static bool t2s_is_short_enough(const T2Second *s, const T2Code *met, uint32_t often)
{
    const JSFunctionBytecode *b = met->b;
    bool is_copy = met->is_taken;
    for (uint32_t i = 1; i < s->part_count; i++)
        is_copy |= s->parts[i].code == b;
    int64_t may = max_int64(T2S_LEAST_INNER, min_int64(T2S_MOST_INNER, (int64_t)(is_copy ? t2_most_copy : 2 * T2S_MOST_INNER) * often / 16));
    return (uint32_t)b->byte_code_len <= may && s->size + 2 * b->byte_code_len <= (uint32_t)(T2S_TIMES * s->b->byte_code_len + T2S_MORE);
}

/// Whether a call of `met` with `argc` arguments may become a part. Fills in where that has its things.
static bool t2s_fits(const T2Second *s, T2Code *met, uint32_t often, int argc, bool is_method, JSPart *part)
{
    JSFunctionBytecode *b = met->b;
    int depth = 0, function_at = s->level - argc - 1, variables_at = function_at + 1 + max_int(argc, b->arg_count), stack_at = variables_at + b->var_count;

    if (b->realm != s->b->realm || b->is_strict_mode != s->b->is_strict_mode || b->is_builtin != s->b->is_builtin || !t2s_goes_in(met) || !t2s_is_short_enough(s, met, often))
        return false;
#ifdef LOKMA_PLANS
    if (p_is_heavy(b))
        return false;
#endif
    int most = stack_at + b->stack_size + (met->takes_rest ? argc : 0);
    if (s->b->func_kind == JS_FUNC_ASYNC && most > s->b->stack_size + T2S_MORE_WHEN_WAITING)
        return false;
    if (s->part_count >= T2S_MOST_PARTS || most > T2S_MOST_STACK || s->b->var_count + stack_at > UINT8_MAX)
        return false;
    for (int i = s->part; i >= 0; i = i ? s->parts[i].parent : -1)
        if (s->parts[i].code && (s->parts[i].code == b || depth++ == T2S_MOST_DEPTH))
            return false;
    *part = (JSPart){ .code = b, .is_method = is_method, .argc = argc, .result_at = function_at - is_method, .function_at = function_at, .variables_at = variables_at, .stack_at = stack_at, .most = most, .often = min_int(often, UINT16_MAX) };
    return true;
}

static void t2s_all_of(T2Second *s, int part);
static void t2s_copy(T2Second *s, const uint8_t *pc, bool is_last);

/// The function that runs returns the value on top of the stack.
static void t2s_return(T2Second *s, bool is_last)
{
    if (!s->part) {
        t2s_op(s, OP_return);
        return;
    }
    t2s_kind(s, T2K_leave, s->part);
    if (!is_last)
        t2s_jump(s, OP_goto, s->part, T2S_END);
}

/// Layer 1: the operations of the function that a call has met.
static int t2s_calls(T2Second *s, const uint8_t *pc)
{
    bool is_method = false;
    int argc;
    uint32_t often;
    JSPart part;

    switch (*pc) {
    case OP_call0: case OP_call1: case OP_call2: case OP_call3: argc = *pc - OP_call0; break;
    case OP_call: case OP_tail_call: argc = get_u16(pc + 1); break;
    case OP_call_method: case OP_tail_call_method: argc = get_u16(pc + 1); is_method = true; break;
    default: return 0;
    }
    T2Code *met = t2s_met(s, &often);
    if (!met || !t2s_fits(s, met, often, argc, is_method, &part))
        return 0;
    const T2Second now = *s;
    int number = t2s_part_begin(s, part), slow = t2s_ask(s, T2K_is_code, number);
    t2s_all_of(s, number);
    s->part = now.part;
    s->at = now.at;
    s->covers = now.covers;
    s->level = now.level;
    t2s_join(s, slow);
    return s->covers;
}

/// A captured variable of a callback that has no function object: a variable or an argument of the function that the listing is made for, or one that
/// this one has captured itself.
static void t2s_captured_of_callback(T2Second *s, int index, bool is_checked)
{
    const JSClosureVar *variable = &s->parts[s->part].code->closure_var[index];
    if (variable->closure_type == JS_CLOSURE_LOCAL)
        t2s_op16(s, is_checked ? OP_get_loc_check : OP_get_loc, variable->var_idx);
    else if (variable->closure_type == JS_CLOSURE_ARG)
        t2s_op16(s, OP_get_arg, variable->var_idx);
    else
        t2s_op16(s, is_checked ? OP_get_var_ref_check : OP_get_var_ref, variable->var_idx);
}

/// Whether a function that is written into the call of a loop can run without being made. It stands at this one place only, so its length counts once.
static bool t2s_is_callback(const T2Second *s, const JSFunctionBytecode *b)
{
    if (b->func_kind != JS_FUNC_NORMAL || b->var_ref_count || b->backtrace_barrier || b->realm != s->b->realm || !b->is_strict_mode || !s->b->is_strict_mode || b->byte_code_len > T2S_MOST_CALLBACK)
        return false;
    for (int at = 0; at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at)) {
        const uint8_t *pc = b->byte_code_buf + at;
        if (!t2s_may_go(b, pc) || *pc == OP_rest || (*pc == OP_special_object && pc[1] != OP_SPECIAL_OBJECT_NEW_TARGET))
            return false;
    }
    for (int i = 0; i < b->closure_var_count; i++)
        if (b->closure_var[i].closure_type > JS_CLOSURE_GLOBAL_REF)
            return false;
    return true;
}

/// The operation in front of `at`.
static const uint8_t *t2s_before(const JSFunctionBytecode *b, int at)
{
    int here = 0, size;
    while (here < at && here + (size = t2_size_of(b->byte_code_buf + here)) < at)
        here += size;
    return here < at ? b->byte_code_buf + here : NULL;
}

static bool t2s_is_jumped_into(const JSFunctionBytecode *b, int from, int to)
{
    for (int at = 0; at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at)) {
        int target = t2_target_of(b->byte_code_buf, at);
        if (target > from && target < to)
            return true;
    }
    return false;
}

/// What only puts a value down, so that nothing can be seen of it when it comes in front of the callback or not at all.
static bool t2s_is_first_value(const uint8_t *pc)
{
    switch (*pc) {
    case OP_push_i32: case OP_push_minus1: case OP_push_0: case OP_push_1: case OP_push_2: case OP_push_3: case OP_push_4: case OP_push_5: case OP_push_6: case OP_push_7: case OP_push_i8: case OP_push_i16:
    case OP_push_atom_value: case OP_push_empty_string: case OP_undefined: case OP_null: case OP_push_false: case OP_push_true: case OP_object:
        return true;
    case OP_array_from: return get_u16(pc + 1) == 0;
    default: return false;
    }
}

typedef struct T2Loop {
    JSFunctionBytecode *callback;
    /// Where the first value of `reduce` stands, 0 if there is none, and where the call ends.
    int kind, value_at, end;
} T2Loop;

/// Whether `list.map(function)` or `list.reduce(function, value)` begins at `at`, where the function would be made.
static bool t2s_loop_at(const T2Second *s, const JSFunctionBytecode *b, int at, T2Loop *loop)
{
    const uint8_t *code = b->byte_code_buf, *pc = code + at, *before;
    if ((*pc != OP_fclosure && *pc != OP_fclosure8) || !(before = t2s_before(b, at)) || *before != OP_get_field2)
        return false;
    const JSAtom name = get_u32(before + 1);
    *loop = (T2Loop){ .kind = name == JS_ATOM_map ? T2_LOOP_MAP : name == JS_ATOM_reduce ? T2_LOOP_REDUCE : T2_LOOP_NONE };
    if (loop->kind == T2_LOOP_NONE)
        return false;
    JSValueConst callback = b->cpool[*pc == OP_fclosure8 ? pc[1] : get_u32(pc + 1)];
    int call = at + t2_size_of(pc);
    if (JS_VALUE_GET_TAG(callback) != JS_TAG_FUNCTION_BYTECODE)
        return false;
    if (loop->kind == T2_LOOP_REDUCE) {
        if (call >= b->byte_code_len || !t2s_is_first_value(code + call))
            return false;
        loop->value_at = call;
        call += t2_size_of(code + call);
    }
    if (call >= b->byte_code_len || (code[call] != OP_call_method && code[call] != OP_tail_call_method) || get_u16(code + call + 1) != (loop->kind == T2_LOOP_REDUCE ? 2 : 1))
        return false;
    loop->callback = JS_VALUE_GET_PTR(callback);
    loop->end = call + t2_size_of(code + call);
    return t2s_is_callback(s, loop->callback) && !t2s_is_jumped_into(b, at, loop->end);
}

/// Whether listings with loops may still take room.
static bool t2s_loops_have_room(const JSRuntime *rt) { return rt->t2_loop_bytes < t2_second_room / T2S_LOOPS_PART; }

/// What a step of the loop itself comes from: no operation of a script, but the function of the engine.
static void t2s_of_engine(T2Second *s, int part)
{
    s->part = part;
    s->at = 0;
    s->covers = 1;
}

/// Layer 4: a loop of the engine with its callback inside. The question comes before the callback would be made, so a no has nothing to take back.
/// If the watched runs have met a function of a script there, that is no loop of the engine, and layer 1 may put it in.
static int t2s_loops(T2Second *s, const uint8_t *pc)
{
    T2Loop loop;
    uint32_t often;
    if (s->part || !t2s_loops_have_room(s->ctx->rt) || !t2s_loop_at(s, s->b, s->at, &loop) || t2s_noted(s->ctx->rt, s->b, s->b->byte_code_buf + loop.end, &often))
        return 0;
    JSFunctionBytecode *b = loop.callback;
    const int level = s->level, gives = loop.kind == T2_LOOP_REDUCE ? 4 : 3, variables_at = level + 4 + b->arg_count, stack_at = variables_at + b->var_count, most = stack_at + b->stack_size;
    if (s->part_count + 1 >= T2S_MOST_PARTS || most > T2S_MOST_STACK || s->b->var_count + stack_at > UINT8_MAX || (s->b->func_kind == JS_FUNC_ASYNC && most > s->b->stack_size + T2S_MORE_WHEN_WAITING))
        return 0;

    s->covers = loop.end - s->at;
    const T2Second now = *s;
    const uint8_t *code = s->b->byte_code_buf;
    int engine = t2s_part_begin(s, (JSPart){ .loop = loop.kind, .is_method = true, .argc = gives, .result_at = level - 2, .function_at = level - 1, .variables_at = level, .stack_at = level + 3, .most = level + 3, .often = 16 });
    int slow = t2s_ask(s, T2K_is_loop, engine);
    if (loop.value_at) {
        s->at = loop.value_at;
        s->covers = t2_size_of(code + s->at);
        t2s_copy(s, code + s->at, false);
    }
    t2s_of_engine(s, engine);
    t2s_kind(s, T2K_begin, engine);
    int inner = t2s_part_begin(s, (JSPart){ .code = b, .loop = loop.kind, .argc = min_int(b->arg_count, gives), .result_at = level + 3, .function_at = level + 3, .variables_at = variables_at, .stack_at = stack_at, .most = most, .often = 64 });
    const uint32_t again = s->size;
    t2s_kind(s, T2K_next, inner);
    t2s_all_of(s, inner);
    t2s_of_engine(s, engine);
    t2s_kind(s, T2K_put, engine);
    t2s_op32(s, OP_goto, again - (s->size + 1));
    if (!s->failed)
        put_u32(s->code + again + 2, s->size - (again + 2));
    t2s_kind(s, T2K_end, engine);
    s->part = now.part;
    s->at = now.at;
    s->covers = now.covers;
    s->level = now.level;
    t2s_join(s, slow);
    return s->covers;
}

static bool t2s_has_loop(const T2Second *s, const JSFunctionBytecode *b)
{
    T2Loop loop;
    for (int at = 0; t2s_loops_have_room(s->ctx->rt) && at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at))
        if (t2s_loop_at(s, b, at, &loop))
            return true;
    return false;
}

typedef int T2Layer(T2Second *s, const uint8_t *pc);
static T2Layer *const t2s_layers[] = { t2s_calls, t2s_loops };

/// The number of a constant of the function that runs. Those of the caller keep theirs.
static uint32_t t2s_constant(T2Second *s, uint32_t number)
{
    if (!s->part)
        return number;
    if (s->failed || !t2s_grow(s, (void **)&s->constants, &s->constant_size, s->constant_count + 1, sizeof(JSValue)))
        return 0;
    s->constants[s->constant_count] = s->parts[s->part].code->cpool[number];
    return s->constant_count++;
}

/// An operation of a function that stands in another one. Its arguments and variables are entries of the stack, which lie behind the variables of
/// the frame, so they are variables of the frame with a higher number.
static void t2s_copy_inner(T2Second *s, const uint8_t *pc)
{
    enum { GET, PUT, SET };
    static const uint8_t forms[] = { OP_get_loc, OP_put_loc, OP_set_loc };
    const JSPart *part = &s->parts[s->part];
    if (part->loop) {
        switch (*pc) {
        case OP_get_var_ref: t2s_captured_of_callback(s, get_u16(pc + 1), false); return;
        case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3: t2s_captured_of_callback(s, *pc - OP_get_var_ref0, false); return;
        case OP_get_var_ref_check: t2s_captured_of_callback(s, get_u16(pc + 1), true); return;
        }
    }
    int op = *pc, form, variable, arguments = s->b->var_count + part->function_at + 1, variables = s->b->var_count + part->variables_at;

    switch (op) {
    case OP_push_this:
        if (part->is_method)
            t2s_op16(s, OP_get_loc, s->b->var_count + part->result_at);
        else
            t2s_op(s, OP_undefined);
        return;
    case OP_push_const: t2s_op32(s, OP_push_const, t2s_constant(s, get_u32(pc + 1))); return;
    case OP_push_const8: t2s_op32(s, OP_push_const, t2s_constant(s, pc[1])); return;
    case OP_get_var_ref: t2s_kind_of(s, T2K_captured, s->part, get_u16(pc + 1)); return;
    case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3: t2s_kind_of(s, T2K_captured, s->part, op - OP_get_var_ref0); return;
    case OP_get_var_ref_check: t2s_kind_of(s, T2K_captured_check, s->part, get_u16(pc + 1)); return;
    case OP_special_object:
        if (pc[1] == OP_SPECIAL_OBJECT_HOME_OBJECT)
            t2s_kind(s, T2K_home_object, s->part);
        else if (pc[1] == OP_SPECIAL_OBJECT_THIS_FUNC)
            t2s_op16(s, OP_get_loc, s->b->var_count + part->function_at);
        else
            t2s_op(s, OP_undefined);
        return;
    case OP_rest: {
        int first = min_int(get_u16(pc + 1), part->argc), count = part->argc - first;
        for (int argument = first; argument < first + count; argument++)
            t2s_op16(s, OP_get_loc, arguments + argument);
        t2s_op16(s, OP_array_from, count);
        return;
    }
    case OP_get_loc0_loc1:
        t2s_op16(s, OP_get_loc, variables);
        t2s_op16(s, OP_get_loc, variables + 1);
        return;
    case OP_set_loc_uninitialized: case OP_get_loc_check: case OP_put_loc_check: t2s_op16(s, op, variables + get_u16(pc + 1)); return;
    case OP_inc_loc: case OP_dec_loc: case OP_add_loc: t2s_put(s, (uint8_t[]){ op, variables + pc[1] }, 2); return;
    case OP_get_loc: variable = variables + get_u16(pc + 1), form = GET; break;
    case OP_put_loc: variable = variables + get_u16(pc + 1), form = PUT; break;
    case OP_set_loc: variable = variables + get_u16(pc + 1), form = SET; break;
    case OP_get_loc8: variable = variables + pc[1], form = GET; break;
    case OP_put_loc8: variable = variables + pc[1], form = PUT; break;
    case OP_set_loc8: variable = variables + pc[1], form = SET; break;
    case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3: variable = variables + op - OP_get_loc0, form = GET; break;
    case OP_put_loc0: case OP_put_loc1: case OP_put_loc2: case OP_put_loc3: variable = variables + op - OP_put_loc0, form = PUT; break;
    case OP_set_loc0: case OP_set_loc1: case OP_set_loc2: case OP_set_loc3: variable = variables + op - OP_set_loc0, form = SET; break;
    case OP_get_arg: variable = arguments + get_u16(pc + 1), form = GET; break;
    case OP_put_arg: variable = arguments + get_u16(pc + 1), form = PUT; break;
    case OP_set_arg: variable = arguments + get_u16(pc + 1), form = SET; break;
    case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3: variable = arguments + op - OP_get_arg0, form = GET; break;
    case OP_put_arg0: case OP_put_arg1: case OP_put_arg2: case OP_put_arg3: variable = arguments + op - OP_put_arg0, form = PUT; break;
    case OP_set_arg0: case OP_set_arg1: case OP_set_arg2: case OP_set_arg3: variable = arguments + op - OP_set_arg0, form = SET; break;
    default: t2s_put(s, pc, s->covers); return;
    }
    t2s_op16(s, forms[form], variable);
}

/// An operation in whose place nothing else stands. Only jumps get another length in the function itself.
static void t2s_copy(T2Second *s, const uint8_t *pc, bool is_last)
{
    int target = t2_target_of(s->parts[s->part].code->byte_code_buf, s->at);

    switch (*pc) {
    case OP_goto: case OP_goto8: case OP_goto16: t2s_jump(s, OP_goto, s->part, target); return;
    case OP_if_true: case OP_if_true8: t2s_jump(s, OP_if_true, s->part, target); return;
    case OP_if_false: case OP_if_false8: t2s_jump(s, OP_if_false, s->part, target); return;
    case OP_catch: case OP_gosub: t2s_jump(s, *pc, s->part, target); return;
    }
    if (!s->part) {
        t2s_put(s, pc, s->covers);
        return;
    }
    switch (*pc) {
    case OP_return: t2s_return(s, is_last); break;
    case OP_return_undef:
        t2s_op(s, OP_undefined);
        t2s_return(s, is_last);
        break;
    case OP_tail_call: case OP_tail_call_method:
        t2s_op16(s, *pc == OP_tail_call ? OP_call : OP_call_method, get_u16(pc + 1));
        t2s_return(s, is_last);
        break;
    default: t2s_copy_inner(s, pc); break;
    }
}

/// How deep the stack is in front of each operation, 0xffff where none ever comes.
static uint16_t *t2s_levels(T2Second *s, JSFunctionBytecode *b)
{
    JSRuntime *rt = s->ctx->rt;
    int n = b->byte_code_len;
    T2Builder t = { .ctx = s->ctx, .b = b, .code = b->byte_code_buf, .length = n };

    t.level = js_malloc_rt(rt, sizeof(uint16_t) * n);
    t.catch_at = js_malloc_rt(rt, sizeof(int32_t) * n);
    t.starts = js_calloc_rt(rt, 1, n + 8);
    if (!t.level || !t.catch_at || !t.starts || !t2_measure(&t)) {
        js_free_rt(rt, t.level);
        t.level = NULL;
    }
    js_free_rt(rt, t.catch_at);
    js_free_rt(rt, t.starts);
    return t.level;
}

/// All operations of a part, one after the other.
static void t2s_all_of(T2Second *s, int part)
{
    JSRuntime *rt = s->ctx->rt;
    if (s->failed)
        return;
    JSFunctionBytecode *b = s->parts[part].code;
    const uint8_t *code = b->byte_code_buf;
    int base = s->parts[part].stack_at, last = 0;
    uint32_t first_jump = s->jump_count, *places = js_malloc_rt(rt, sizeof(uint32_t) * b->byte_code_len);
    uint16_t *level = t2s_levels(s, b);

    if (!places || !level) {
        s->failed = true;
        goto done;
    }
    memset(places, 0xff, sizeof(uint32_t) * b->byte_code_len);
    for (int at = 0; at < b->byte_code_len; at += t2_size_of(code + at))
        if (level[at] != 0xffff)
            last = at;
    s->parts[part].start = s->size;
    for (int at = 0, size; at < b->byte_code_len && !s->failed; at += size) {
        size = t2_size_of(code + at);
        if (level[at] == 0xffff)
            continue;
        s->part = part;
        s->at = at;
        s->covers = size;
        s->level = base + level[at];
        if (part && !at)
            t2s_kind(s, T2K_enter, part);
        places[at] = s->size;
        int covered = 0;
        for (size_t i = 0; !covered && i < countof(t2s_layers); i++)
            covered = t2s_layers[i](s, code + at);
        if (!covered) {
            t2s_copy(s, code + at, at == last);
            continue;
        }
        int end = at;
        while (end + t2_size_of(code + end) < at + covered)
            end += t2_size_of(code + end);
        assert(end + t2_size_of(code + end) == at + covered);
        if (code[end] == OP_tail_call || code[end] == OP_tail_call_method)
            t2s_return(s, end == last);
        size = covered;
    }
    t2s_part_end(s, part, places, first_jump);
done:
    js_free_rt(rt, places);
    js_free_rt(rt, level);
}

/// Behind everything else, so that the short way stays together: what is done when a question says no. All parts have ended, so a jump would find no
/// target any more. A call that returns what it gets is an ordinary one here, because the return stands behind the place where both ways meet.
static void t2s_slow_ways(T2Second *s)
{
    for (uint32_t i = 0; i < s->slow_count && !s->failed; i++) {
        const T2Slow slow = s->slow[i];
        const uint8_t *code = s->parts[slow.part].code->byte_code_buf;
        put_u32(s->code + slow.question + 2, s->size - slow.question - 2);
        s->part = slow.part;
        for (s->at = slow.at; s->at < slow.at + slow.covers; s->at += s->covers) {
            const uint8_t *pc = code + s->at;
            s->covers = t2_size_of(pc);
            if (*pc == OP_tail_call || *pc == OP_tail_call_method)
                t2s_op16(s, *pc == OP_tail_call ? OP_call : OP_call_method, get_u16(pc + 1));
            else
                t2s_copy(s, pc, false);
        }
        s->at -= s->covers;
        t2s_op32(s, OP_goto, 0);
        s->failed |= s->jump_count != 0;
        if (!s->failed)
            put_u32(s->code + s->size - 4, slow.join - (s->size - 4));
    }
}

/// The listing as bytecode. It takes over names, variables and constants of the first listing without counting them: that one holds it, and it holds
/// the functions that went in.
static JSFunctionBytecode *t2s_finish(T2Second *s)
{
    JSRuntime *rt = s->ctx->rt;
    const size_t constants_at = (sizeof(JSFunctionBytecode) + 15) & ~(size_t)15, code_at = constants_at + sizeof(JSValue) * s->constant_count;
    JSFunctionBytecode *second = js_malloc_rt(rt, code_at + s->size);
    JSParts *parts = js_malloc_rt(rt, sizeof(JSParts) + sizeof(JSPart) * s->part_count + sizeof(JSPartRange) * s->range_count);
    int most = s->b->stack_size;

    if (!second || !parts) {
        js_free_rt(rt, second);
        js_free_rt(rt, parts);
        return NULL;
    }
    parts->count = s->part_count;
    parts->range_count = s->range_count;
    memcpy(parts->list, s->parts, sizeof(JSPart) * s->part_count);
    parts->ranges = (JSPartRange *)&parts->list[s->part_count];
    memcpy(parts->ranges, s->ranges, sizeof(JSPartRange) * s->range_count);
    for (uint32_t i = 1; i < s->part_count; i++) {
        most = max_int(most, s->parts[i].most);
        if (!s->parts[i].code)
            continue;
        JS_REF_COUNT_INC(s->parts[i].code);
        if (s->parts[i].code->t2_own)
            s->parts[i].code->t2_own->is_taken = true;
    }
    memcpy(second, s->b, sizeof(*second));
    second->t2 = second->t2_own = NULL;
    second->second = NULL;
    second->parts = parts;
    second->stack_size = most;
    second->cpool_count = s->constant_count;
    second->cpool = (JSValue *)((uint8_t *)second + constants_at);
    if (s->constant_count)
        memcpy(second->cpool, s->constants, sizeof(JSValue) * s->constant_count);
    second->byte_code_buf = (uint8_t *)second + code_at;
    second->byte_code_len = s->size;
    memcpy(second->byte_code_buf, s->code, s->size);
    JS_REF_COUNT(second) = 1;
    add_gc_object(rt, &second->header, JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
    return second;
}

/// Looks through the notes that belong to a function: whether one of its calls has met something that could go in. Most functions have none, and then
/// nothing has to be made. With `drops` it lets go of them.
static bool t2s_look_through(JSRuntime *rt, const JSFunctionBytecode *b, bool drops)
{
    bool is_worth_it = false;
    uint32_t often;
    for (int i = 0; rt->t2_watch && i < countof(rt->t2_watch->notes); i++) {
        T2Note *note = &rt->t2_watch->notes[i];
        if (note->pc <= b->byte_code_buf || note->pc > b->byte_code_buf + b->byte_code_len)
            continue;
        T2Code *met = drops ? NULL : t2s_noted(rt, b, note->pc, &often);
        is_worth_it |= met && t2s_goes_in(met);
        if (drops)
            t2_drop_note(rt, note);
    }
    return is_worth_it;
}

/// Whether it is worth to watch a function at all.
static bool t2_can_have_second(const T2Code *code)
{
    const JSFunctionBytecode *b = code->b;
    return t2_makes_second && code->has_calls && !code->only_looks && (b->func_kind == JS_FUNC_NORMAL || b->func_kind == JS_FUNC_ASYNC) && b->byte_code_len <= T2S_MOST_CALLER && !b->backtrace_barrier;
}

/// Makes the second listing of a function and its machine code. If it cannot, everything stays as it is. The next calls run it, whoever is in the first
/// listing already stays there.
static no_inline __attribute__((cold)) void t2_make_second(T2Code *code)
{
    JSFunctionBytecode *b = code->b;
    JSContext *ctx = b->realm;
    JSRuntime *rt = ctx->rt;
    T2Second second = { .ctx = ctx, .b = b }, *s = &second;

    if (!t2_can_have_second(code))
        return;
    if ((t2s_look_through(rt, b, false) || t2s_has_loop(s, b)) && t2s_grow(s, (void **)&s->parts, &s->part_size, 1, sizeof(JSPart)) && t2s_grow(s, (void **)&s->constants, &s->constant_size, b->cpool_count, sizeof(JSValue))) {
        s->parts[s->part_count++] = (JSPart){ .code = b };
        if (b->cpool_count)
            memcpy(s->constants, b->cpool, sizeof(JSValue) * b->cpool_count);
        s->constant_count = b->cpool_count;
        t2s_all_of(s, 0);
        t2s_slow_ways(s);
    }
    if (!s->failed && s->part_count > 1 && (b->second = t2s_finish(s))) {
        t2_translate(ctx, b->second);
        if (b->second->t2) {
            t2_run_from(b, b->second->t2, b->second->t2->base);
        } else {
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b->second));
            b->second = NULL;
        }
    }
    t2s_look_through(rt, b, true);
    js_free_rt(rt, s->code);
    js_free_rt(rt, s->parts);
    js_free_rt(rt, s->ranges);
    js_free_rt(rt, s->constants);
    js_free_rt(rt, s->jumps);
    js_free_rt(rt, s->slow);
}
