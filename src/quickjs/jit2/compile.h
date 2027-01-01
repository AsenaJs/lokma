/// From a listing to code in the memory of the runtime.

#ifdef J2_SHOWS
/// For whoever looks for a mistake: the listing, and the operations that it became.
static void j2_show(const J2 *j)
{
    static const char *const names[] = { "nop", "param", "phi", "set", "add", "sub", "mul", "and", "or", "xor", "shl", "shr", "sar", "neg", "not", "addo", "subo", "mulo", "div", "mod", "fadd", "fsub", "fmul", "fdiv",
        "fneg", "fsqrt", "i2f", "f2i", "f2b", "b2f", "zext", "sext", "low", "ld", "st", "ldd", "where", "bottom", "lea", "addm", "setc", "call", "result2", "guard", "jmp", "br", "brdec", "ret", "exit" };
    static const char *const conditions[] = { "eq", "ne", "lt", "ge", "le", "gt", "ult", "uge", "ule", "ugt" };
    for (uint32_t i = 0; i < j->word_count; i++) {
        const uint64_t *word = j->t->words + i * T2_WORDS;
        fprintf(stderr, "%4u %-14s a %d b %d d %d x %x level %d%s\n", i, t2_names[word[0]], (int32_t)word[1] / 16, (int32_t)(word[1] >> 32), (int32_t)word[2] / 16, (uint32_t)(word[2] >> 32), (int16_t)j->levels[i], j->loops[i] ? " loop" : "");
    }
    for (uint32_t k = 0; k < j->b.begun_count; k++) {
        const B2Block *block = &j->b.blocks[j->b.beguns[k]];
        fprintf(stderr, "block %u%s\n", j->b.beguns[k], block->is_cold ? " cold" : "");
        for (uint32_t i = block->first; i < block->end; i++) {
            const B2Op *op = &j->b.ops[i];
            fprintf(stderr, "  %5u %-7s %s%s", i, names[op->op], op->type == B2_I32 ? "i" : op->type == B2_I64 ? "l" : "f", op->op == B2_GUARD || op->op == B2_BR || op->op == B2_SETC ? conditions[op->cc] : "");
            const B2V all[] = { op->a, op->b, op->c };
            for (int n = 0; n < 3; n++)
                if (b2_is_constant(all[n]) && op->op != B2_BRDEC)
                    fprintf(stderr, " #%lld", (long long)b2_value_of(&j->b, all[n]));
                else
                    fprintf(stderr, " %d", (int)all[n]);
            fprintf(stderr, " d %d", op->d);
            if (j->b.place)
                fprintf(stderr, "  -> %d", j->b.place[i]);
            fprintf(stderr, "\n");
        }
    }
}
#endif

#ifdef J2_SHOWS
/// ... and what every place holds behind an operation.
static void j2_show_state(const J2 *j)
{
    static const char own[] = "-OHLFl", home[] = " fah";
    fprintf(stderr, "%4u %-12s", j->w, t2_names[j->word[0]]);
    for (int i = 0; i < j->count; i++)
        if (!j->v[i].is_gone)
            fprintf(stderr, j->v[i].own == J2_LOCAL ? "  %d:%d%c%c%s%d<%d" : "  %d:%d%c%c%s%d", i, j->v[i].tag, own[j->v[i].own], home[j->v[i].home], j->v[i].is_loose ? "~" : "", b2_is_constant(j->v[i].payload) ? -1 : (int)j->v[i].payload, j->v[i].lender);
    fprintf(stderr, "%s\n", j->is_reachable ? "" : "  end");
}
#endif

/// Whether nothing goes on behind an operation.
static bool j2_ends(uint64_t op)
{
    switch (op) {
    case T2O_return: case T2O_return_dup: case T2O_return_imm: case T2O_return_undefined: case T2O_suspend: case T2O_leave: case T2O_ret: case T2O_raise: return true;
    default: return false;
    }
}

/// The operation behind a `gosub` of the bytecode if `w` puts its position on the stack, else 0.
static uint32_t j2_behind_finally(const J2 *j, uint32_t w)
{
    const T2Builder *t = j->t;
    const uint64_t *word = t->words + w * T2_WORDS;
    const int at = (int32_t)word[1];
    if (word[0] != T2O_int || word[T2_WORDS] != T2O_goto || at < 5 || at >= t->length || t->code[at - 5] != OP_gosub || t->places[at] == T2_NO_PLACE)
        return 0;
    return t->places[at] / T2_WORDS;
}

/// Finds every end of a `finally` that the `gosub` at `w` can come to, over all ways through it. A `finally` within it comes back to where it was left. One that is left by
/// `break` or `continue` may lead to the end of another one around it. That one has its position at another place of the stack and never comes back to here.
static bool j2_follow_finally(J2 *j, uint32_t w, uint32_t back, uint8_t *seen, uint32_t *open)
{
    const uint32_t n = j->word_count;
    uint32_t count = 0;
    memset(seen, 0, n);
    open[count++] = w + 1 + (int32_t)j->t->words[(w + 1) * T2_WORDS + 2] / (8 * T2_WORDS);
    while (count) {
        uint32_t i = open[--count];
        if (i >= n || seen[i])
            continue;
        seen[i] = 1;
        const uint64_t *word = j->t->words + i * T2_WORDS;
        const uint32_t inner = j2_behind_finally(j, i);
        if (word[0] == T2O_ret) {
            if ((int32_t)word[1] != (int32_t)j->t->words[w * T2_WORDS + 2])
                continue;
            if (!b2_grow(&j->b, (void **)&j->returns, &j->return_size, j->return_count + 1, sizeof(j->returns[0])))
                return false;
            j->returns[j->return_count][0] = i;
            j->returns[j->return_count][1] = back;
            j->returns[j->return_count++][2] = (uint32_t)j->t->words[w * T2_WORDS + 1];
            j->is_leader[back] = 1;
        } else if (inner) {
            open[count++] = inner;
        } else if (!j2_ends(word[0])) {
            if (j2_is_jump(word[0]))
                open[count++] = i + (int32_t)word[2] / (8 * T2_WORDS);
            if (word[0] != T2O_goto && word[0] != T2O_loop)
                open[count++] = i + 1;
        }
    }
    return true;
}

/// Finds out where the end of each `finally` goes on. The stack there is as deep as it was below the position that the end takes from it. A wrong place would take the mark of
/// a handler or the list of a loop from a way that has them, so code that believes in one is not made.
static bool j2_find_returns(J2 *j)
{
    uint8_t *seen = NULL;
    uint32_t *open = NULL;
    for (uint32_t i = 0; i + 1 < j->word_count; i++) {
        const uint32_t back = j2_behind_finally(j, i);
        if (!back)
            continue;
        if (j->levels[back] == 0xffff)
            return false;
        if (!seen && (!(seen = j2_take(j, j->word_count)) || !(open = j2_take(j, (2 * j->word_count + 2) * sizeof(uint32_t)))))
            return false;
        if (!j2_follow_finally(j, i, back, seen, open))
            return false;
    }
    for (uint32_t i = 0; i < j->return_count; i++) {
        const int depth = (int32_t)j->t->words[j->returns[i][0] * T2_WORDS + 1] / (int)sizeof(JSValue) - j->first_stack;
        const bool is_right = j->levels[j->returns[i][1]] == depth;
        assert(is_right);
        if (!is_right)
            return false;
    }
    return true;
}

/// Finds out where ways meet, how deep the stack is there, and where each operation lies in the code of the first JIT.
static bool j2_survey(J2 *j)
{
    const T2Builder *t = j->t;
    const uint32_t n = j->word_count;
    uint32_t at = 0;

    j->edges = j2_take(j, sizeof(J2State *) * (n + 1));
    j->loops = j2_take(j, sizeof(J2Loop *) * (n + 1));
    j->levels = j2_take(j, sizeof(uint16_t) * (n + 1));
    j->handlers = j2_take(j, sizeof(uint16_t) * (n + 1));
    j->native_at = j2_take(j, sizeof(uint32_t) * (n + 1));
    j->is_leader = j2_take(j, n + 2);
    j->is_passed = j2_take(j, n + 2);
    if (j->b.failed)
        return false;
    memset(j->levels, 0xff, sizeof(uint16_t) * (n + 1));
    memset(j->handlers, 0xff, sizeof(uint16_t) * (n + 1));
    for (uint32_t i = 0; i < t->depth_count; i++) {
        j->levels[t->depths[i][0] / T2_WORDS] = t->depths[i][1];
        j->handlers[t->depths[i][0] / T2_WORDS] = t->depths[i][3];
    }
    for (uint32_t i = 0; i < t->depth_count; i++)
        if (t->depths[i][2])
            j->levels[t->depths[i][0] / T2_WORDS] = t->depths[i][1];
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t *word = t->words + i * T2_WORDS;
        j->native_at[i] = at;
        at += t2_stencil_of(word)->size;
        if (!j2_is_jump(word[0]))
            continue;
        uint32_t to = i + (int32_t)word[2] / (8 * T2_WORDS);
        j->is_leader[to] = j->is_leader[i + 1] = 1;
        if (j->levels[to] == 0xffff)
            return false;
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t behind = j2_behind_length(j, i);
        if (!behind)
            continue;
        j->is_leader[behind] = 1;
        if (j->levels[behind] == 0xffff)
            j->levels[behind] = J2_SLOT((int32_t)t->words[i * T2_WORDS + 1]) - 1 - j->first_stack;
    }
    return at == j->code->native_size && j2_find_returns(j);
}

/// Where a block goes on: the way with this number, if there are so many. The last one is what should stand right behind it.
static bool j2_way_of(const J2 *j, uint32_t begin, int number, uint32_t *way)
{
    uint32_t ways[2];
    int count = 0;
    uint32_t w = begin;
    const uint64_t *word;
    for (;; w++) {
        word = j->t->words + w * T2_WORDS;
        if (j2_is_jump(word[0]) || j2_ends(word[0]) || w + 1 >= j->word_count)
            break;
        if (j->is_leader[w + 1]) {
            *way = w + 1;
            return number == 0;
        }
    }
    if (word[0] == T2O_ret)
        for (uint32_t i = 0; i < j->return_count; i++)
            if (j->returns[i][0] == w && count++ == number) {
                *way = j->returns[i][1];
                return true;
            }
    if (!j2_is_jump(word[0]))
        return false;
    uint32_t to = w + (int32_t)word[2] / (8 * T2_WORDS);
    if (word[0] == T2O_goto || word[0] == T2O_loop) {
        *way = to;
        return number == 0;
    }
    ways[0] = to <= w ? w + 1 : to;
    ways[1] = to <= w ? to : w + 1;
    if (number < 2)
        *way = ways[number];
    return number < 2;
}

/// Puts the blocks in order, beginning with the one where the code begins: from the deepest way back to the first, turned round. A way to a block that is not
/// finished yet is the way back of a loop.
static bool j2_put_in_order(J2 *j)
{
    enum { NEW, OPEN, DONE };
    const uint32_t n = j->word_count;
    uint8_t *state = j2_take(j, n + 1);
    uint16_t *taken = j2_take(j, (n + 1) * sizeof(uint16_t));
    uint32_t *stack = j2_take(j, (n + 1) * sizeof(uint32_t)), depth = 0, count = 0, to;

    j->order = j2_take(j, (n + 1) * sizeof(uint32_t));
    if (j->b.failed)
        return false;
    j->is_leader[j->begins_at] = 1;
    stack[depth++] = j->begins_at;
    state[j->begins_at] = OPEN;
    while (depth) {
        const uint32_t block = stack[depth - 1];
        if (!j2_way_of(j, block, taken[block]++, &to)) {
            state[block] = DONE;
            j->order[count++] = block;
            depth--;
            continue;
        }
        if (state[to] == NEW) {
            state[to] = OPEN;
            stack[depth++] = to;
        } else if (state[to] == OPEN && !j->loops[to]) {
            J2Loop *loop = j->loops[to] = j2_take(j, sizeof(J2Loop));
            if (!loop || !(loop->places = j2_take(j, sizeof(J2Header) * j->count)))
                return false;
        }
    }
    for (uint32_t i = 0; i < count / 2; i++) {
        const uint32_t other = j->order[i];
        j->order[i] = j->order[count - 1 - i];
        j->order[count - 1 - i] = other;
    }
    j->order_count = count;
    return true;
}

/// Whether some operation calls out in the usual course of things. Then the frame is complete from the beginning.
static bool j2_calls_out(const J2 *j)
{
    for (uint32_t i = 0; i < j->word_count; i++) {
        switch (j->t->words[i * T2_WORDS]) {
        case T2O_count: case T2O_note: case T2O_dup: case T2O_move: case T2O_int: case T2O_imm: case T2O_undefined: case T2O_null: case T2O_no: case T2O_yes:
        case T2O_constant: case T2O_string: case T2O_free: case T2O_put: case T2O_put_dup: case T2O_put_imm: case T2O_check: case T2O_ref: case T2O_ref_lend:
        case T2O_ref_check: case T2O_goto: case T2O_this: case T2O_return: case T2O_return_dup: case T2O_return_imm: case T2O_return_undefined: case T2O_leave:
        case T2O_not_bool: case T2O_suspend: case T2O_raise: case T2O_jnullish: case T2O_jnnullish: case T2O_is_nullish: case T2O_isnt_nullish:
        case T2O_jtag: case T2O_jntag: case T2O_is_tag: case T2O_isnt_tag:
            break;
        default: return true;
        }
    }
    return false;
}

static void j2_store_field(J2 *j, int width, size_t field, B2V v) { b2_store(&j->b, width, B2_FRAME, j->frame_at + (int)field, v); }

/// `undefined` as a field of the frame. Its payload is 0 like that of every other one: the engine reads it when it asks whether a value counts as true.
static void j2_store_nothing(J2 *j, size_t field)
{
    const J2Val nothing = j2_number(j, JS_TAG_UNDEFINED, 0);
    j2_write(j, B2_FRAME, j->frame_at + (int)field, &nothing);
}

/// So many bytes below the code itself have to be free for what it calls without a question of its own, the exit first of all.
enum { J2_BELOW = 1024 };

/// The beginning of the code: asks for room on the stack and whether to stop, and writes the frame.
static void j2_prologue(J2 *j)
{
    B2 *b = &j->b;
    const JSFunctionBytecode *listing = j->function;
    B2V params[B2_ARGUMENTS];
    uint32_t first = b2_new_block(b, false), overflow = b2_new_block(b, true), next = b2_new_block(b, false), polls = b2_new_block(b, true), stops = b2_new_block(b, true), begins = b2_new_block(b, false);

    b2_begin(b, first);
    for (int i = 0; i < B2_ARGUMENTS; i++)
        params[i] = b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = i });
    j->argv = params[0];
    B2V low = b2_emit(b, (B2Op){ .op = B2_BOTTOM, .type = B2_I64, .d = J2_BELOW });
    b2_branch(b, B2_I64, B2_ULT, low, b2_load(b, B2_M64, b2_address(b, &j->rt->stack_limit), 0), overflow, next);
    b2_begin(b, overflow);
    B2V args[] = { params[5] };
    B2V thrown = b2_call(b, B2_I64, b2_address(b, j2_overflow), 1, args, true);
    b2_finish(b, (B2Op){ .op = B2_RET, .a = thrown, .b = b2_constant(b, JS_TAG_EXCEPTION) });
    b2_begin(b, next);
    B2V counter = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = j2_ctx(j), .d = offsetof(JSContext, interrupt_counter) });
    b2_finish(b, (B2Op){ .op = B2_BRDEC, .a = counter, .b = 0, .c = polls, .d = begins });
    b2_begin(b, polls);
    B2V realm[] = { j2_ctx(j) };
    B2V says = b2_call(b, B2_I32, b2_address(b, j2_poll), 1, realm, true);
    b2_branch(b, B2_I32, B2_NE, says, b2_constant(b, 0), stops, begins);
    b2_begin(b, stops);
    b2_finish(b, (B2Op){ .op = B2_RET, .a = b2_constant(b, 0), .b = b2_constant(b, JS_TAG_EXCEPTION) });
    b2_begin(b, begins);

    j2_store_field(j, B2_M64, offsetof(JSStackFrame, t2_argv), params[0]);
    j2_store_field(j, B2_M32, offsetof(JSStackFrame, t2_argc), b2_one(b, B2_LOW, B2_I32, params[1]));
    j2_store_field(j, B2_M64, offsetof(JSStackFrame, t2_this), params[2]);
    j2_store_field(j, B2_M64, offsetof(JSStackFrame, t2_this) + offsetof(JSValue, tag), params[3]);
    j2_store_field(j, B2_M64, offsetof(JSStackFrame, cur_func), params[4]);
    j2_store_field(j, B2_M64, offsetof(JSStackFrame, t2_caller), params[5]);
    if (j->is_framed) {
        B2V current = b2_address(b, &j->rt->current_stack_frame);
        const T2FrameHead head = j->code->head;
        int64_t halves[2];
        memcpy(halves, &head, sizeof(halves));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, prev_frame), b2_load(b, B2_M64, current, 0));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, cur_func) + offsetof(JSValue, tag), b2_constant(b, JS_TAG_OBJECT));
        B2V fp = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, 0) });
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, arg_buf), fp);
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, var_buf), b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, j->args) }));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, var_refs), b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, j->count - 1) }));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, cur_pc), b2_constant(b, 0));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, var_ref_count), b2_constant(b, halves[0]));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, var_ref_count) + 8, b2_constant(b, halves[1]));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, cur_gc_obj), b2_constant(b, 0));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, closure_refs), b2_load(b, B2_M64, params[4], offsetof(JSObject, u.func.var_refs)));
        j2_store_nothing(j, offsetof(JSStackFrame, t2_new_target));
        j2_store_field(j, B2_M64, offsetof(JSStackFrame, t2_code), b2_address(b, j->code));
        b2_store(b, B2_M64, current, 0, j2_sf(j));
        for (int i = 0; i < listing->var_ref_count; i++)
            b2_store(b, B2_M64, B2_FRAME, j2_slot_at(j, j->count - 1) + i * (int)sizeof(JSVarRef *), b2_constant(b, 0));
    }
    j2_ask_entry(j);
    if (j->is_framed)
        j2_ask_shaken(j);
    if (!j->is_framed) {
        j2_store_field(j, B2_M8, offsetof(JSStackFrame, is_constructor), b2_constant(b, 0));
        j2_store_nothing(j, offsetof(JSStackFrame, t2_new_target));
    }
    uint32_t marks = b2_new_block(b, true), goes_on = b2_new_block(b, false);
    b2_branch(b, B2_I64, B2_UGE, params[1], b2_constant(b, J2_IS_NEW), marks, goes_on);
    b2_begin(b, marks);
    B2V frame[] = { j2_sf(j), params[1], b2_address(b, j->rt->j2) };
    b2_call(b, B2_I64, b2_address(b, j2_mark_new), 3, frame, true);
    b2_jump(b, goes_on);
    b2_begin(b, goes_on);

    for (int i = 0; i < j->count; i++)
        j->v[i] = (J2Val){ .is_gone = true };
    memset(j->now->facts, 0, sizeof(j->now->facts));
    j->now->walk = (J2Walk){ 0 };
    j->v[j2_this(j)] = (J2Val){ .tag = J2_ANYTHING, .own = J2_FOREVER, .home = J2_IN_FRAME, .stamp = ++j->stamp };
    for (int i = 0; i < j->args; i++) {
        J2Val v = { .tag = J2_ANYTHING, .own = J2_FOREVER, .home = J2_IN_ARGS, .at = i };
        if (j2_is_captured(j, i))
            j2_put(j, i, v);
        else {
            v.stamp = ++j->stamp;
            j->v[i] = v;
        }
    }
    for (int i = j->args; i < j->first_stack; i++)
        j2_put(j, i, j2_number(j, JS_TAG_UNDEFINED, 0));
    if (j->round) {
        for (int i = j->args; i < j->first_stack + j->levels[j->begins_at]; i++) {
            J2Val v = { .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_IN_ARGS, .at = i };
            j->v[i] = v;
            j2_bring(j, i);
            j2_flush(j, i, false);
            b2_store(b, B2_M64, j->argv, i * (int)sizeof(JSValue) + (int)offsetof(JSValue, tag), b2_constant(b, JS_TAG_UNDEFINED));
            j->v[i].payload = j->v[i].kind = 0;
            j->v[i].stamp = ++j->stamp;
            j->v[i].seen = J2_KIND(j->round_tags[i]);
        }
        for (int i = 0; i < j->args; i++)
            j->v[i].seen = J2_KIND(j->round_tags[i]);
    }
}

/// One pass over the listing.
static void j2_pass(J2 *j)
{
    while (j->pool_count > j->lasting)
        j2_give_back(j, j->pool[j->pool_count - 1]);
    b2_reset(&j->b);
    j->place_count = j->step_count = 0;
    j->again = false;
    j->stamp = 0;
    memset(j->edges, 0, sizeof(J2State *) * (j->word_count + 1));
    memset(j->is_passed, 0, j->word_count + 2);
    for (uint32_t i = 0; i < j->word_count; i++)
        if (j->loops[i])
            j->loops[i]->state = NULL;
    j->depth = j->round ? j->levels[j->begins_at] : 0;
    j->w = j->begins_at;
    j->word = j->t->words + j->w * T2_WORDS;
    j->is_reachable = true;
    j2_prologue(j);
    for (uint32_t k = 0; k < j->order_count && !j->b.failed; k++) {
        uint32_t w = j->order[k];
        for (bool is_first = true;; w++, is_first = false) {
            j->w = w;
            j->word = j->t->words + w * T2_WORDS;
            if (is_first && (k || j->loops[w])) {
                if (j->is_reachable)
                    b2_jump(&j->b, j2_edge(j, w));
                j->is_passed[w] = 1;
                j2_arrive(j);
            } else if (j->is_reachable && !is_first && j->levels[w] != 0xffff) {
                j2_limit(j, j->levels[w]);
            }
            if (!j->is_reachable || j->b.failed)
                break;
#ifdef J2_SHOWS
            if (j->last && w > j->last && j->is_reachable)
                j2_leave(j);
            else
#endif
            j2_operation(j);
#ifdef J2_SHOWS
            if (j->shows)
                j2_show_state(j);
#endif
            if (!j->is_reachable)
                break;
            j2_find_depth(j);
            if (j->is_leader[w + 1]) {
                j->w = w + 1;
                j2_goto(j, w + 1);
                break;
            }
        }
        if (j->b.op_count > 60000)
            j->b.failed = true;
    }
    if (j->is_reachable)
        j->b.failed = true;
}

/// Everything that is written stands beside the code: places, operations for C, then the tables of the exits lie in a block of their own.
static J2Code *j2_install(J2 *j)
{
    B2 *b = &j->b;
    const size_t places_size = j->place_count * sizeof(J2Place), data_size = places_size + j->step_count * sizeof(j->steps[0]);
    uint32_t used = 0, line_count = 0;

    for (uint32_t i = 2; i < b->op_count; i++)
        if (b->ops[i].op == B2_WHERE && !b->ops[i].cc)
            b->ops[i].d += places_size;
    if (!b2_compile(b))
        return NULL;
    for (uint32_t i = 0; i < b->exit_count; i++)
        if (b->exits[i].is_used)
            line_count += b->exits[i].count;
    T2Block *block = t2_take_block(j->rt, b->code_count, data_size);
    if (!block)
        return NULL;
    T2Region *region = j->rt->t2_region;
    region->live++;
    J2Code *code = js_mallocz_rt(j->rt, sizeof(J2Code) + line_count * sizeof(J2Line) + b->constant_count * sizeof(int64_t));
    J2Exit *exits = js_mallocz_rt(j->rt, (b->exit_count + 1) * sizeof(J2Exit));
    uint8_t *at = region->memory.code + block->code;
    if (!code || !exits) {
        js_free_rt(j->rt, code);
        js_free_rt(j->rt, exits);
        t2_native_freed(j->rt, block);
        return NULL;
    }
    b->owner = code;
    if (!b2_write_for(b, (uintptr_t)at, (uintptr_t)(block + 1)) || !t2_memory_put(&region->memory, at, b->code, b->code_count)) {
        js_free_rt(j->rt, code);
        js_free_rt(j->rt, exits);
        t2_native_freed(j->rt, block);
        return NULL;
    }
    *code = (J2Code){ .base = j->code, .block = block, .entry = (J2Entry *)(uintptr_t)at, .exits = exits, .round = j->round, .is_framed = j->is_framed, .frame_at = j->frame_at,
        .spill_at = b2_spill_at(b, B2_SPILL), .place_count = j->place_count, .code_size = b->code_count, .stack_bytes = b2_stack_bytes(b) + J2_BELOW };
    code->constants = (int64_t *)(code + 1);
    code->lines = (J2Line *)(code->constants + b->constant_count);
    if (b->constant_count)
        memcpy(code->constants, b->constants, b->constant_count * sizeof(int64_t));
    code->places = (J2Place *)(block + 1);
    if (j->place_count)
        memcpy(code->places, j->places, places_size);
    if (j->step_count)
        memcpy((char *)code->places + places_size, j->steps, j->step_count * sizeof(j->steps[0]));
    for (uint32_t i = 0; i < j->place_count; i++) {
        J2Place *place = &code->places[i];
        if (place->shape && place->kind == J2_OBJECT)
            j2_keep_layout(j->ctx, place->shape);
        if (place->shape && !t2_may_count(j->rt, place->shape))
            place->shape = NULL;
        if (place->shape)
            JS_REF_COUNT_INC(place->shape);
        if (place->function)
            JS_REF_COUNT_INC(place->function);
        if (place->kind == J2_NAME)
            JS_DupAtom(j->ctx, place->atom);
        if (place->holder)
            j->rt->t2_uses_prototypes = true;
    }
    for (uint32_t i = 0; i < j->place_count; i++)
        if (code->places[i].kind == J2_STEPS_FROM && !code->places[code->places[i].offset].shape)
            j2_empty_place(j->rt, &code->places[i]);
    for (uint32_t i = 0; i < b->exit_count; i++) {
        const B2Exit *from = &b->exits[i];
        J2Exit *exit = &exits[i];
        if (!from->is_used)
            continue;
        assert(from->count <= UINT16_MAX && (uintptr_t)from->place <= UINT16_MAX);
        *exit = (J2Exit){ .first = used, .count = from->count, .what = from->what, .at = from->what == J2_THROWS ? from->aux : j->native_at[from->aux], .word = from->what == J2_THROWS ? 0 : from->aux,
            .op = from->what == J2_THROWS ? 0 : j->t->words[from->aux * T2_WORDS], .place = (uintptr_t)from->place, .behind = from->behind, .note = from->note, .noted = from->noted };
        const uint32_t constant = from->asked & ~B2_CONSTANT;
        exit->asked = J2_NOT_ASKED;
        if (from->place && !b2_is_constant(from->asked))
            exit->asked = b->place[from->asked];
        else if (from->place && constant < INT16_MAX)
            exit->asked = J2_ASKED_CONSTANT - (int)constant;
        for (uint32_t k = 0; k < from->count; k++) {
            const B2Line *line = &b->lines[from->first + k];
            J2Line *to = &code->lines[used++];
            *to = (J2Line){ .slot = line->at & 0xffff, .from = line->at >> 16, .what = line->kind };
            const int what = line->kind & ~J2_COUNTS;
            if (what == J2_IS_GROWN || what == J2_IS_ASKED)
                continue;
            if (what == J2_IS_ARGUMENT) {
                to->value = b2_value_of(b, line->v);
            } else if (b2_is_constant(line->v)) {
                to->what = J2_IS_WIDE | (line->kind & J2_COUNTS);
                to->value = line->v & ~B2_CONSTANT;
                if (what == J2_IS_PAIR)
                    abort();
            } else {
                to->value = b->place[line->v];
                assert(to->value >= 0);
            }
        }
    }
#ifdef J2_ASKS
    j2_note_addresses(j->rt->j2, code, b);
#endif
    j->rt->j2->bytes += code->code_size;
    j->rt->j2->compiled++;
    return code;
}

/// A cache that has asked the table in the meantime sees more than one shape, so its place needs no exit to find that out.
static void j2_heed_caches(J2 *j)
{
    enum { OTHERS = 3 };
    uint8_t *steps = j2_steps_of(j->code);
    for (uint32_t i = 0; i < j->word_count; i++) {
        const uint64_t *word = j->t->words + i * T2_WORDS;
        if (word[0] != T2O_get && word[0] != T2O_get_free && word[0] != T2O_set && word[0] != T2O_define && word[0] != T2O_private_get && word[0] != T2O_private_set
            && word[0] != T2O_private_define && word[0] != T2O_private_brand && word[0] != T2O_private_mark)
            continue;
        const T2IC *ic = &j->code->ics[word[3] - 1];
        if (!steps[i] && ic->key && ic->way.shape && ic->patience <= T2_PATIENCE - OTHERS)
            steps[i] = 1;
    }
}

/// A function that is merged into a listing several times has its operations there as often, and what one copy has learned by leaving holds for the others: they do
/// the same work with the same kinds of things. Else each of them would have to leave and be compiled anew by itself. So all copies of an operation take the way
/// of the one that trusts the least.
static void j2_share_steps(J2 *j)
{
    const JSParts *parts = j->function->parts;
    typedef struct { uint32_t word, position; const JSFunctionBytecode *code; } Origin;
    uint8_t *steps = j2_steps_of(j->code);
    int count = 0;

    if (!parts || parts->count < 3)
        return;
    Origin *origins = j2_take(j, (j->t->length + 1) * sizeof(Origin));
    if (!origins)
        return;
    for (int at = 0; at < j->t->length; at++) {
        if (j->t->places[at] == T2_NO_PLACE)
            continue;
        Origin *o = &origins[count++];
        o->word = j->t->places[at] / T2_WORDS;
        o->code = parts->list[js_part_of(parts, at, &o->position)].code;
    }
    origins[count].word = j->word_count;
    for (int i = 0; i < count; i++) {
        for (uint32_t w = origins[i].word; w < origins[i + 1].word; w++) {
            for (int k = 0; steps[w] && origins[i].code && k < count; k++) {
                const uint32_t copy = origins[k].word + w - origins[i].word;
                if (origins[k].code == origins[i].code && origins[k].position == origins[i].position && copy < origins[k + 1].word && steps[copy] < steps[w]
                    && j->t->words[copy * T2_WORDS] == j->t->words[w * T2_WORDS])
                    steps[copy] = steps[w];
            }
        }
    }
}

/// A compile that was a lot of work counts as several tries, up to eight, so that all of them together do not stop the program for long. For the function itself one more is left:
/// the last one takes the safe way wherever an earlier one has had to leave, and stays.
static void j2_count_tries(J2Past *past, bool is_round, uint64_t work)
{
    const int more = (int)(work / (J2_MOST_WORK / 8));
    if (is_round)
        past->round_tries = min_int(past->round_tries + more, UINT8_MAX);
    else if (past->tries + more >= J2_MOST_TRIES)
        past->tries = max_int(past->tries, J2_MOST_TRIES - 1);
    else
        past->tries += more;
}

/// Compiles a listing from its beginning, or from the loop whose jump back ends at `round` in the bytecode. NULL if it cannot be done.
static no_inline J2Code *j2_compile(T2Code *code, const uint8_t *round)
{
    JSFunctionBytecode *b = code->b;
    JSContext *ctx = b->realm;
    JSRuntime *rt = ctx->rt;
    T2Builder builder = t2_builder_for(ctx, b), *t = &builder;
    J2 *j = js_mallocz_rt(rt, sizeof(J2));
    J2Code *made = NULL;
    uint64_t began = unlikely(j2_log) ? js__hrtime_ns() : 0;
    int passes = 0;
    uint64_t work = 0;

    if (!j)
        return NULL;
#ifdef J2_SHOWS
    static int number;
    const char *first = getenv("J2_FIRST"), *shown = getenv("J2_SHOWS");
    if (first && ++number > atoi(first)) {
        js_free_rt(rt, j);
        return NULL;
    }
    const bool shows = shown && (!first || number == atoi(first));
#endif
    j2_take_steps(code);
    t->wants_depths = true;
    j->rt = rt;
    j->b.grow = j2_grow_block;
    j->b.opaque = j;
    if (!t2_list(t) || t->word_count != code->word_count || t->ic_count != code->ic_count || t->note_count != code->note_count || t->met_count != code->met_count)
        goto done;
    j->ctx = ctx;
    j->function = b;
    j->t = t;
    j->code = code;
    j->past = code->past;
    j->round = round;
    j->word_count = t->word_count / T2_WORDS;
    j->args = b->arg_count;
    j->first_stack = b->arg_count + b->var_count;
    j->count = j->first_stack + b->stack_size + T2_ROOM + 1;
    assert(j->count <= J2_MOST_VALUES && j->word_count <= J2_MOST_WORDS);
    work = (uint64_t)j->count * j->word_count;
    if (work > J2_MOST_WORK) {
        j->is_too_large = true;
        goto done;
    }
    j->b.frame_bytes = J2_FRAME_SIZE(b);
    j->frame_at = -(int)(B2_KEPT_BYTES + j->b.frame_bytes);
    j->now = j2_take(j, sizeof(J2State) + j->count * sizeof(J2Val));
    if (!j->now || !j2_survey(j))
        goto done;
    j2_share_steps(j);
    j2_heed_caches(j);
    j->v = j->now->v;
#ifdef J2_SHOWS
    j->shows = shows;
    if (getenv("J2_LAST") && first && number == atoi(first))
        j->last = atoi(getenv("J2_LAST"));
#endif
    if (round) {
        const JSStackFrame *sf = rt->current_stack_frame;
        while (j->begins_at < j->word_count && (t->words[j->begins_at * T2_WORDS] != T2O_loop || t->words[j->begins_at * T2_WORDS + 3] != (uint64_t)(uintptr_t)round))
            j->begins_at++;
        if (j->begins_at == j->word_count)
            goto done;
        j->begins_at += (int32_t)t->words[j->begins_at * T2_WORDS + 2] / (8 * T2_WORDS);
        j->round_tags = j2_take(j, j->count);
        if (!j->round_tags)
            goto done;
        for (int i = 0; i < j->first_stack + j->levels[j->begins_at]; i++)
            j->round_tags[i] = T2_TAG(sf->var_buf[i - j->args]);
    }
    if (!j2_put_in_order(j))
        goto done;
    j->is_framed = round || b->var_ref_count || j2_calls_out(j);
    j->lasting = j->pool_count;
    do {
        j2_pass(j);
    } while (j->again && !j->b.failed && ++passes < J2_MOST_PASSES && work * (passes + 1) <= J2_MOST_WORK);
    j->is_too_large |= j->again && work * (passes + 1) > J2_MOST_WORK;
    if (!j->again && !j->b.failed)
        made = j2_install(j);
#ifdef J2_SHOWS
    if (shows)
        j2_show(j);
#endif
#if defined(B2_VERIFIES) && defined(J2_SHOWS)
    if (j->b.is_wrong) {
        j2_show(j);
        abort();
    }
#endif
done:
    if (unlikely(j2_log)) {
        char name[128];
        fprintf(j2_log, "%s\t%s\t%d\t%u\t%u\t%u\t%d\t%u\t%llx\n", made ? round ? "round" : "code" : "refused", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), b->line_num, t->word_count / T2_WORDS, code->native_size, made ? made->code_size : 0, passes + 1, (uint32_t)(js__hrtime_ns() - began), made ? (unsigned long long)(uintptr_t)made->entry : 0ull);
        fflush(j2_log);
    }
    if (j->is_too_large) {
        code->past->is_given_up = true;
        code->past->round_tries = UINT8_MAX;
    } else {
        j2_count_tries(code->past, round != NULL, work * (passes + 1));
    }
    b2_free(&j->b);
    for (uint32_t i = 0; i < j->pool_count; i++)
        js_free_rt(rt, j->pool[i]);
    js_free_rt(rt, j->pool);
    js_free_rt(rt, j->places);
    js_free_rt(rt, j->steps);
    js_free_rt(rt, j->returns);
    js_free_rt(rt, j);
    t2_list_end(t);
    return made;
}
