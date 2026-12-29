/// What each operation of a listing becomes. An operation that has nothing of its own here is done by j2_step() in C, with its operands in the frame.

/// The operation in C that the first JIT would do on its rare way.
static uint32_t j2_this_step(J2 *j)
{
    if (!b2_grow(&j->b, (void **)&j->steps, &j->step_size, j->step_count + 1, sizeof(j->steps[0])))
        return 0;
    memcpy(j->steps[j->step_count], j->word, sizeof(j->steps[0]));
    if (t2_takes_cache(j->word[0]))
        j->steps[j->step_count][3] = (uint64_t)(uintptr_t)j2_ic(j);
    return j->step_count++;
}

static void j2_take_operand(J2 *j, int slot, bool owned)
{
    if (owned)
        j->v[slot] = (J2Val){ .is_gone = true };
}

static int j2_pops(const J2 *j, int *pushes)
{
    int pops;
    t2_stack_change((const uint8_t *)(uintptr_t)J2_P, &pops, pushes);
    return pops;
}

static bool j2_is_jump(uint64_t op)
{
    switch (op) {
#define J2_JUMPS_OF(name) case T2O_j##name##_ss: case T2O_jn##name##_ss: case T2O_j##name##_si: case T2O_jn##name##_si
    J2_JUMPS_OF(lt): J2_JUMPS_OF(lte): J2_JUMPS_OF(gt): J2_JUMPS_OF(gte): J2_JUMPS_OF(eq): J2_JUMPS_OF(seq):
#undef J2_JUMPS_OF
    case T2O_jand_si: case T2O_jnand_si: case T2O_jtrue: case T2O_jntrue: case T2O_jnullish: case T2O_jnnullish: case T2O_jtag: case T2O_jntag:
    case T2O_jtext: case T2O_jntext: case T2O_jtype: case T2O_jntype: case T2O_goto: case T2O_loop: case T2O_jncode: case T2O_jref_element_null:
    case T2O_jnref_element_null: case T2O_jdone: case T2O_jndone: case T2O_jin: case T2O_jnin: case T2O_jinstanceof: case T2O_jninstanceof:
    case T2O_jloop_step: case T2O_jno_loop: case T2O_jnext_map: case T2O_jnext_reduce:
        return true;
    default: return false;
    }
}

/// The kind of what an operation gives, if it always is the same.
static int j2_kind_given(uint64_t op)
{
    switch (op) {
    case T2O_object_from: case T2O_literal: case T2O_new_object: return JS_TAG_OBJECT;
    case T2O_lt_ss: case T2O_lte_ss: case T2O_gt_ss: case T2O_gte_ss: case T2O_eq_ss: case T2O_seq_ss: case T2O_in: case T2O_instanceof: return JS_TAG_BOOL;
    default: return J2_ANYTHING;
    }
}

/// Everything that j2_step() has to find in the frame, and what it leaves there.
static void j2_general(J2 *j)
{
    B2 *b = &j->b;
    const uint64_t op = j->word[0];
    const int a = J2_SLOT(J2_A), d = J2_SLOT(J2_D);
    const uint32_t x = J2_X;
    const bool owns_a = x & T2_X_OWNS_A || op == T2O_get_free, owns_b = x & T2_X_OWNS_B, has_b = !(x & T2_X_NUMBER_B) && op != T2O_jand_si && op != T2O_jnand_si;
    int used[3] = { -1, -1, -1 }, from = 0, to = 0, gives = -1, takes[3] = { -1, -1, -1 }, pops = 0, pushes = 0;
    bool is_region = false, has_all = false;

#ifdef J2_TALLY
    if (j2_log)
        fprintf(j2_log, "general\t%s\t%u\t%s\t%d\ta %d %x\tb %d %x\tfails %d behind %x ic %d\n", JS_AtomGetStr(j->ctx, (char[64]){ 0 }, 64, j->function->func_name), j->w, t2_names[op], op == T2O_helper ? J2_B : 0,
            a < j->count && a >= 0 ? j->v[a].tag : -99, a < j->count && a >= 0 ? j->v[a].seen : 0, J2_SLOT(J2_B) < j->count && J2_SLOT(J2_B) >= 0 ? j->v[J2_SLOT(J2_B)].tag : -99, J2_SLOT(J2_B) < j->count && J2_SLOT(J2_B) >= 0 ? j->v[J2_SLOT(J2_B)].seen : 0,
            J2_STEP, j2_seen_behind(j, d), t2_takes_cache(op) ? (j2_ic(j)->way.shape != NULL) + 2 * (j2_ic(j)->way.next_shape != NULL) + 4 * (j2_ic(j)->way.holder != NULL) : -1);
#endif
    switch (op) {
    case T2O_get: case T2O_get_free: case T2O_get_number: case T2O_length:
        used[0] = a, gives = d;
        if (owns_a) takes[0] = a;
        break;
    case T2O_get_var: case T2O_new_object: case T2O_literal: gives = d; break;
    case T2O_set: case T2O_define:
        used[0] = a, used[1] = J2_SLOT(J2_B), takes[1] = J2_SLOT(J2_B);
        if (owns_a && op == T2O_set) takes[0] = a;
        break;
    case T2O_set_element:
        used[0] = a, used[1] = J2_SLOT(J2_B), used[2] = d, takes[2] = d;
        if (owns_a) takes[0] = a;
        if (owns_b) takes[1] = J2_SLOT(J2_B);
        break;
    case T2O_ref_element: used[0] = a, gives = d; break;
    case T2O_jref_element_null: case T2O_jnref_element_null: used[0] = a; break;
    case T2O_increment: used[0] = a; break;
    case T2O_call: from = a - 1, to = a + J2_B, is_region = true, gives = a - 1; break;
    case T2O_construct: case T2O_call_method: case T2O_prototype_of: case T2O_has_own: from = a - 2, to = a + J2_B, is_region = true, gives = a - 2; break;
    case T2O_object_from: from = a, to = a + (int)j2_ic(j)->way.offset, is_region = true, gives = d; break;
    case T2O_close_loc: break;
    case T2O_helper: {
        const uint8_t *pc = (const uint8_t *)(uintptr_t)J2_P;
        pops = j2_pops(j, &pushes);
        if (J2_B == T2H_push_spread)
            pops = 5, pushes = 1;
        from = a - pops, to = a;
        has_all = J2_B == T2H_copy_data_properties;
        if (J2_B == T2H_loc_init) {
            int variable = j->args + get_u16(pc + 1);
            j2_flush(j, variable, true);
            j2_found_in_frame(j, variable, false);
        }
        if (J2_B == T2H_ref_init || J2_B == T2H_put_var)
            is_region = false;
        break;
    }
    case T2O_loop_step: case T2O_append_turn: case T2O_jloop_step: case T2O_jno_loop: case T2O_jnext_map: case T2O_jnext_reduce:
    case T2O_for_of_next: case T2O_jdone: case T2O_jndone:
        has_all = true;
        break;
    default:
        used[0] = a;
        if (owns_a) takes[0] = a;
        if (has_b && op != T2O_increment) {
            used[1] = J2_SLOT(J2_B);
            if (owns_b) takes[1] = J2_SLOT(J2_B);
        }
        if (!j2_is_jump(op)) gives = d;
        break;
    }
    for (int i = 0; i < 3; i++)
        if (takes[i] >= 0)
            j2_part_with(j, takes[i]);
    for (int i = has_all ? j->first_stack : from, end = has_all ? j->count - 1 : to; i < end; i++)
        j2_part_with(j, i);
    for (int i = 0; i < 3; i++)
        if (used[i] >= 0)
            j2_flush(j, used[i], true);
    for (int i = has_all ? j->first_stack : from, end = has_all ? j->count - 1 : to; i < end; i++)
        j2_flush(j, i, true);
    if (op == T2O_increment)
        j2_part_with(j, a);
    j2_settle(j);
    j2_ask_frame(j);
    B2V args[4] = { j2_ctx(j), j2_sf(j) }, result;
    const bool is_direct = op == T2O_helper;
    if (is_direct) {
        args[2] = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, a) });
        args[3] = b2_constant(b, J2_P);
        result = b2_call(b, B2_I32, b2_address(b, J2_B == T2H_for_in_start ? j2_for_in_start : J2_B == T2H_for_in_next ? j2_for_in_next : t2_helpers[J2_B]), 4, args, false);
    } else {
        args[2] = b2_emit(b, (B2Op){ .op = B2_WHERE, .type = B2_I64, .d = j2_this_step(j) * sizeof(j->steps[0]) });
        result = b2_call(b, B2_I32, b2_address(b, j2_step), 3, args, false);
    }
    j2_effect(j);
    for (int i = 0; i < 3; i++)
        if (takes[i] >= 0)
            j2_take_operand(j, takes[i], true);
    if (is_region)
        for (int i = from; i < to; i++)
            j2_take_operand(j, i, true);
    if (op == T2O_helper)
        for (int i = from; i < to; i++)
            j2_found_in_frame(j, i, true);
    if (has_all)
        for (int i = j->first_stack; i < j->count - 1; i++)
            if (!j->v[i].is_gone)
                j2_found_in_frame(j, i, true);
    b2_guard(b, B2_I32, is_direct ? B2_EQ : B2_GE, result, b2_constant(b, 0), j2_exit_thrown(j, x));
    if (op == T2O_helper) {
        for (int i = from; i < to; i++)
            j->v[i] = (J2Val){ .is_gone = true };
        for (int i = 0; i < pushes; i++)
            j2_found_in_frame(j, a - pops + i, false);
    }
    if (op == T2O_for_of_next || op == T2O_jdone || op == T2O_jndone) {
        j2_found_in_frame(j, a, false);
        if (op == T2O_for_of_next)
            j2_found_in_frame(j, a + 1, false);
    } else if (has_all) {
        for (int i = j->first_stack; i < j->count - 1; i++)
            j2_found_in_frame(j, i, true);
    }
    if (op == T2O_increment)
        j2_found_in_frame(j, a, false);
    if (gives >= 0) {
        j2_found_in_frame(j, gives, false);
        const int tag = j2_kind_given(op);
        if (tag != J2_ANYTHING && !j2_is_captured(j, gives)) {
            j->v[gives].tag = tag;
            j->v[gives].own = j2_is_ref(tag) ? J2_OWNED : J2_FREE;
        }
    }
    if (j2_is_jump(op))
        j2_goto_if(j, B2_I32, B2_NE, result, b2_constant(b, 0), j2_target(j));
}

/// The result of an operation goes to its place. Operands that the operation owns have to be gone by then.
static void j2_give(J2 *j, int slot, J2Val v)
{
    if (!j->v[slot].is_gone)
        j->v[slot].is_gone = true;
    j2_put(j, slot, v);
}

static void j2_release_operands(J2 *j)
{
    if (J2_X & T2_X_OWNS_A)
        j2_let_go(j, J2_SLOT(J2_A));
    if (J2_X & T2_X_OWNS_B)
        j2_let_go(j, J2_SLOT(J2_B));
}

/// A copy of what lies at `slot`, borrowed from there.
static J2Val j2_copy(J2 *j, int slot)
{
    J2Val v;
    if (j2_is_captured(j, slot)) {
        v = (J2Val){ .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = B2_FRAME, .at = j2_slot_at(j, slot) };
        j2_bring_value(j, &v, slot);
    } else {
        v = *j2_bring(j, slot);
        if (v.own == J2_OWNED) {
            v.own = J2_LOCAL;
            v.lender = slot;
        }
        if (v.own == J2_LENT)
            v.own = J2_HEAP;
    }
    v.home = J2_NO_HOME;
    return v;
}

/// Where the function is, for whoever asks while something else runs.
static void j2_note_position(J2 *j)
{
    b2_store(&j->b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, cur_pc), b2_constant(&j->b, J2_P));
}

/// The kinds that a value can have, as far as they were seen. 0 if nobody knows.
static uint32_t j2_kinds_of(const J2 *j, int slot) { return j->v[slot].tag == J2_ANYTHING ? j->v[slot].seen : J2_KIND(j->v[slot].tag); }

/// Whether the next operation puts the sum of this one into the variable that it began with, which holds a count of its own.
static bool j2_is_replaced(const J2 *j, int slot, int d)
{
    const uint64_t *word = j->word + T2_WORDS;
    uint32_t w = j->w + 1;
    if (slot >= j->first_stack || j->v[slot].own != J2_OWNED || j2_is_captured(j, slot))
        return false;
    for (; w < j->word_count && word[0] == T2O_note; w++, word += T2_WORDS)
        continue;
    return w < j->word_count && (word[0] == T2O_put || word[0] == T2O_put_dup) && (int32_t)word[1] == d * (int)sizeof(JSValue) && (int32_t)word[2] == slot * (int)sizeof(JSValue);
}

/// `a + b` where one of them is a text and the other one as well, or a number, or something else that no script has to be asked for. A value that this place
/// owns goes over, so that a text that nobody else holds can grow where it lies.
static bool j2_add_texts(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), other = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    const uint32_t texts = J2_KIND(JS_TAG_STRING) | J2_KIND(JS_TAG_STRING_ROPE), x = J2_X, left = j2_kinds_of(j, a);
    const bool is_number = x & T2_X_NUMBER_B;
    const uint32_t right = is_number ? J2_KIND(JS_TAG_INT) : j2_kinds_of(j, other);
    if (!((left && !(left & ~texts)) || (right && !(right & ~texts))))
        return false;
    J2Val l = *j2_bring(j, a), r = is_number ? j2_number(j, JS_TAG_INT, J2_B) : *j2_bring(j, other);
    const bool gives_l = x & T2_X_OWNS_A && l.own == J2_OWNED, gives_r = x & T2_X_OWNS_B && r.own == J2_OWNED;
    const bool replaces = !(x & T2_X_OWNS_A) && j2_is_replaced(j, a, d);
    if (gives_l || replaces)
        j2_part_with(j, a);
    if (gives_r)
        j2_part_with(j, other);
    j2_settle(j);
    j2_note_position(j);
    B2V args[] = { j2_ctx(j), j2_bits_of(j, &l), j2_tag_of(j, &l), j2_bits_of(j, &r), j2_tag_of(j, &r), b2_constant(b, (gives_l ? J2_OWNS_A : 0) | (gives_r ? J2_OWNS_B : 0) | (replaces ? J2_REPLACES : 0)) };
    j2_ask_frame(j);
    B2V result = b2_call(b, B2_I64, b2_address(b, j2_add), 6, args, false), tag = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
    j2_effect(j);
    if (x & T2_X_OWNS_A) {
        if (gives_l)
            j->v[a] = (J2Val){ .is_gone = true };
        else
            j2_let_go(j, a);
    }
    if (x & T2_X_OWNS_B) {
        if (gives_r)
            j->v[other] = (J2Val){ .is_gone = true };
        else
            j2_let_go(j, other);
    }
    b2_guard(b, B2_I64, B2_NE, tag, b2_constant(b, JS_TAG_EXCEPTION), j2_exit_thrown(j, x));
    j2_give(j, d, j2_anything(result, tag, J2_OWNED));
    return true;
}

/// Arithmetic.
static void j2_arithmetic(J2 *j, int opcode, bool is_number)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), other = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    int left = j2_number_of(j, a), right = is_number ? J2_WHOLE : left == J2_NO_NUMBER ? J2_NO_NUMBER : j2_number_of(j, other);
    if (left == J2_NO_NUMBER || right == J2_NO_NUMBER) {
        if (opcode != OP_add || !j2_add_texts(j))
            j2_general(j);
        return;
    }
    left = j->v[a].tag == JS_TAG_INT ? J2_WHOLE : J2_FRACTION;
    J2Val result = { 0 };
    uint32_t seen = j2_seen_behind(j, d);
    if (left == J2_WHOLE && right == J2_WHOLE && opcode != OP_div && (J2_STEP < 1 || opcode == OP_mod)) {
        if (J2_STEP >= 1) {
            j2_general(j);
            return;
        }
        B2V l = j2_payload(j, a, JS_TAG_INT), r = is_number ? b2_constant(b, (uint32_t)J2_B) : j2_payload(j, other, JS_TAG_INT), v;
        uint32_t exit = j2_exit(j);
        if (opcode == OP_mod) {
            b2_guard(b, B2_I32, B2_GE, l, b2_constant(b, 0), exit);
            b2_guard(b, B2_I32, B2_GT, r, b2_constant(b, 0), j2_exit(j));
            v = b2_two(b, B2_MOD, B2_I32, l, r);
        } else {
            v = b2_emit(b, (B2Op){ .op = opcode == OP_add ? B2_ADDO : opcode == OP_sub ? B2_SUBO : B2_MULO, .type = B2_I32, .a = l, .b = r, .d = exit });
            if (opcode == OP_mul && !(is_number && J2_B > 0)) {
                uint32_t zero = b2_new_block(b, true), next = b2_new_block(b, false), exit_zero = j2_exit(j);
                b2_branch(b, B2_I32, B2_EQ, v, b2_constant(b, 0), zero, next);
                b2_begin(b, zero);
                b2_guard(b, B2_I32, B2_GE, b2_two(b, B2_OR, B2_I32, l, r), b2_constant(b, 0), exit_zero);
                b2_jump(b, next);
                b2_begin(b, next);
            }
        }
        result = j2_known(JS_TAG_INT, v, J2_FREE);
    } else if (opcode == OP_mod) {
        j2_general(j);
        return;
    } else {
        B2V l = j2_fraction(j, a), r;
        if (is_number) {
            union { double d; int64_t i; } u = { .d = J2_B };
            r = b2_constant(b, u.i);
        } else {
            r = j2_fraction(j, other);
        }
        static const uint8_t ops[] = { [OP_add - OP_mul] = B2_FADD, [OP_sub - OP_mul] = B2_FSUB, [OP_mul - OP_mul] = B2_FMUL, [OP_div - OP_mul] = B2_FDIV };
        B2V v = b2_two(b, ops[opcode - OP_mul], B2_F64, l, r);
        if (opcode == OP_div && seen == J2_KIND(JS_TAG_INT) && J2_STEP < 1)
            result = j2_known(JS_TAG_INT, b2_emit(b, (B2Op){ .op = B2_F2I, .type = B2_I32, .a = v, .d = j2_exit(j) }), J2_FREE);
        else
            result = j2_known(JS_TAG_FLOAT64, v, J2_FREE);
    }
    j2_release_operands(j);
    j2_give(j, d, result);
}

/// A whole number for an operation with bits, or 0.
static B2V j2_bits(J2 *j, int slot)
{
    int kind = j2_number_of(j, slot);
    if (kind == J2_NO_NUMBER)
        return j->v[slot].tag == JS_TAG_BOOL ? j2_payload(j, slot, JS_TAG_BOOL) : 0;
    if (j->v[slot].tag == JS_TAG_INT)
        return j2_payload(j, slot, JS_TAG_INT);
    if (J2_STEP >= 1)
        return 0;
    return b2_emit(&j->b, (B2Op){ .op = B2_F2I, .type = B2_I32, .a = j2_payload(j, slot, JS_TAG_FLOAT64), .d = j2_exit(j) });
}

static void j2_bitwise(J2 *j, int op, bool is_number)
{
    B2 *b = &j->b;
    B2V l = j2_bits(j, J2_SLOT(J2_A)), r = !l ? 0 : is_number ? b2_constant(b, (uint32_t)J2_B) : j2_bits(j, J2_SLOT(J2_B));
    if (!l || !r) {
        j2_general(j);
        return;
    }
    B2V v = b2_two(b, op, B2_I32, l, r);
    J2Val result = j2_known(JS_TAG_INT, v, J2_FREE);
    if (op == B2_SHR) {
        if (J2_STEP >= 1) {
            j2_general(j);
            return;
        }
        b2_guard(b, B2_I32, B2_GE, v, b2_constant(b, 0), j2_exit(j));
    }
    j2_release_operands(j);
    j2_give(j, J2_SLOT(J2_D), result);
}

/// The answer of a question: a value, or a jump. `turned` if the operation asks for the opposite.
static void j2_say(J2 *j, int type, int cc, B2V l, B2V r, bool turned, bool jumps)
{
    static const uint8_t opposite[] = { [B2_EQ] = B2_NE, [B2_NE] = B2_EQ, [B2_LT] = B2_GE, [B2_GE] = B2_LT, [B2_LE] = B2_GT, [B2_GT] = B2_LE, [B2_ULT] = B2_UGE, [B2_UGE] = B2_ULT, [B2_ULE] = B2_UGT, [B2_UGT] = B2_ULE };
    B2 *b = &j->b;
    const bool frees = (J2_X & T2_X_OWNS_A && j2_may_count(&j->v[J2_SLOT(J2_A)])) || (J2_X & T2_X_OWNS_B && j2_may_count(&j->v[J2_SLOT(J2_B)]));
    if (!jumps || frees || (type == B2_F64 && turned)) {
        B2V v = b2_emit(b, (B2Op){ .op = B2_SETC, .type = type, .cc = cc, .a = l, .b = r });
        j2_release_operands(j);
        if (!jumps) {
            if (turned)
                v = b2_two(b, B2_XOR, B2_I32, v, b2_constant(b, 1));
            j2_give(j, J2_SLOT(J2_D), j2_known(JS_TAG_BOOL, v, J2_FREE));
        } else {
            j2_goto_if(j, B2_I32, turned ? B2_EQ : B2_NE, v, b2_constant(b, 0), j2_target(j));
        }
        return;
    }
    j2_release_operands(j);
    j2_goto_if(j, type, turned ? opposite[cc] : cc, l, r, j2_target(j));
}

static void j2_say_known(J2 *j, bool answer, bool turned, bool jumps)
{
    j2_release_operands(j);
    if (jumps)
        j2_answer(j, answer != turned);
    else
        j2_give(j, J2_SLOT(J2_D), j2_number(j, JS_TAG_BOOL, answer != turned));
}

/// `value == null`: also true for the one kind of object that pretends not to be there.
static void j2_is_nothing(J2 *j, int slot, bool turned, bool jumps)
{
    B2 *b = &j->b;
    J2Val v = *j2_bring(j, slot);
    if (v.tag != J2_ANYTHING && v.tag != JS_TAG_OBJECT) {
        j2_say_known(j, v.tag == JS_TAG_NULL || v.tag == JS_TAG_UNDEFINED, turned, jumps);
        return;
    }
    uint32_t object = b2_new_block(b, false), other = b2_new_block(b, false), next = b2_new_block(b, false), sets[2];
    B2V kind = j2_tag_of(j, &v);
    b2_branch(b, B2_I64, B2_EQ, kind, b2_constant(b, JS_TAG_OBJECT), object, other);
    b2_begin(b, object);
    sets[0] = j2_set_later(j, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M16, v.payload, T2_FLAGS_AT), b2_constant(b, T2_IS_HTMLDDA)));
    b2_jump(b, next);
    b2_begin(b, other);
    sets[1] = j2_set_later(j, b2_emit(b, (B2Op){ .op = B2_SETC, .type = B2_I64, .cc = B2_EQ, .a = b2_two(b, B2_OR, B2_I64, kind, b2_constant(b, 1)), .b = b2_constant(b, JS_TAG_UNDEFINED) }));
    b2_jump(b, next);
    b2_begin(b, next);
    j2_say(j, B2_I32, B2_NE, j2_phi(j, B2_I32, 2, sets), b2_constant(b, 0), turned, jumps);
}

static void j2_compare(J2 *j, int cc, bool strict, bool turned, bool jumps, bool is_number)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), other = J2_SLOT(J2_B);
    int left = j2_number_of(j, a), right = is_number ? J2_WHOLE : j2_number_of(j, other);
    if (left != J2_NO_NUMBER && right != J2_NO_NUMBER) {
        if (j->v[a].tag == JS_TAG_INT && (is_number || j->v[other].tag == JS_TAG_INT)) {
            j2_say(j, B2_I32, cc, j2_payload(j, a, JS_TAG_INT), is_number ? b2_constant(b, (uint32_t)J2_B) : j2_payload(j, other, JS_TAG_INT), turned, jumps);
            return;
        }
        union { double d; int64_t i; } u = { .d = J2_B };
        B2V l = j2_fraction(j, a);
        j2_say(j, B2_F64, cc, l, is_number ? b2_constant(b, u.i) : j2_fraction(j, other), turned, jumps);
        return;
    }
    int kind = j->v[a].tag, its = is_number ? JS_TAG_INT : j->v[other].tag;
    if (cc == B2_EQ && kind != J2_ANYTHING && kind == its && (kind == JS_TAG_OBJECT || kind == JS_TAG_SYMBOL || kind == JS_TAG_BOOL)) {
        B2V l = j2_payload(j, a, kind);
        j2_say(j, j2_type_of(kind), cc, l, j2_payload(j, other, kind), turned, jumps);
        return;
    }
    if (cc == B2_EQ && strict && kind != J2_ANYTHING && its != J2_ANYTHING && kind != its && kind <= JS_TAG_UNDEFINED && its <= JS_TAG_UNDEFINED
        && !(kind == JS_TAG_STRING && its == JS_TAG_STRING_ROPE) && !(kind == JS_TAG_STRING_ROPE && its == JS_TAG_STRING)) {
        j2_say_known(j, false, turned, jumps);
        return;
    }
    if (cc == B2_EQ && !strict && !is_number && (kind == JS_TAG_NULL || kind == JS_TAG_UNDEFINED || its == JS_TAG_NULL || its == JS_TAG_UNDEFINED)) {
        const int asked = its == JS_TAG_NULL || its == JS_TAG_UNDEFINED ? a : other;
        j2_is_nothing(j, asked, turned, jumps);
        return;
    }
    if (cc == B2_EQ && kind == JS_TAG_STRING && its == JS_TAG_STRING)
        strict = true;
    if (!strict) {
        j2_general(j);
        return;
    }
    J2Val l = *j2_bring(j, a), r = is_number ? j2_number(j, JS_TAG_INT, J2_B) : *j2_bring(j, other);
    B2V l_bits = j2_bits_of(j, &l), r_bits = j2_bits_of(j, &r);
    uint32_t sets[2], same = b2_new_block(b, false), ask = b2_new_block(b, false), next = b2_new_block(b, false);
    bool are_texts = kind == JS_TAG_STRING && its == JS_TAG_STRING;
    if (are_texts) {
        b2_branch(b, B2_I64, B2_EQ, l_bits, r_bits, same, ask);
        b2_begin(b, same);
        sets[0] = j2_set_later(j, b2_constant(b, 1));
        b2_jump(b, next);
        b2_begin(b, ask);
    }
    B2V args[] = { j2_ctx(j), l_bits, are_texts ? r_bits : j2_tag_of(j, &l), r_bits, j2_tag_of(j, &r) };
    B2V v = b2_call(b, B2_I32, b2_address(b, are_texts ? (void *)j2_same_text : (void *)j2_same), are_texts ? 3 : 5, args, false);
    v = b2_two(b, B2_AND, B2_I32, v, b2_constant(b, 1));
    if (are_texts) {
        sets[1] = j2_set_later(j, v);
        b2_jump(b, next);
        b2_begin(b, next);
        v = j2_phi(j, B2_I32, 2, sets);
    }
    j2_say(j, B2_I32, B2_NE, v, b2_constant(b, 0), turned, jumps);
}

/// Whether a value counts as true.
static void j2_truth_of(J2 *j, bool turned, bool jumps)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A);
    int kind = j2_kind_of(j, a);
    const B2V none = b2_constant(b, 0);
    switch (kind) {
    case JS_TAG_INT: case JS_TAG_BOOL: {
        J2Val *v = j2_bring(j, a);
        if (b2_is_constant(v->payload))
            j2_say_known(j, (int32_t)b2_value_of(b, v->payload) != 0, turned, jumps);
        else
            j2_say(j, B2_I32, B2_NE, v->payload, none, turned, jumps);
        return;
    }
    case JS_TAG_NULL: case JS_TAG_UNDEFINED: j2_say_known(j, false, turned, jumps); return;
    case JS_TAG_STRING: {
        B2V length = b2_load(b, B2_M32, j2_payload(j, a, JS_TAG_STRING), 0);
        j2_say(j, B2_I32, B2_NE, b2_two(b, B2_AND, B2_I32, length, b2_constant(b, T2_LENGTH)), none, turned, jumps);
        return;
    }
    case JS_TAG_OBJECT: {
        B2V flags = b2_load(b, B2_M16, j2_payload(j, a, JS_TAG_OBJECT), T2_FLAGS_AT);
        j2_say(j, B2_I32, B2_EQ, b2_two(b, B2_AND, B2_I32, flags, b2_constant(b, T2_IS_HTMLDDA)), none, turned, jumps);
        return;
    }
    }
    J2Val v = *j2_bring(j, a);
    const uint32_t simple = J2_KIND(JS_TAG_OBJECT) | J2_KIND(JS_TAG_NULL) | J2_KIND(JS_TAG_UNDEFINED);
    if (v.tag == J2_ANYTHING && v.seen && !(v.seen & ~simple) && J2_STEP < 1) {
        uint32_t object = b2_new_block(b, false), other = b2_new_block(b, false), next = b2_new_block(b, false), sets[2], exit = j2_exit(j);
        if (!b->failed)
            b->exits[exit].note = v.note, b->exits[exit].noted = a;
        b2_branch(b, B2_I64, B2_EQ, v.kind, b2_constant(b, JS_TAG_OBJECT), object, other);
        b2_begin(b, object);
        B2V flags = b2_load(b, B2_M16, v.payload, T2_FLAGS_AT);
        sets[0] = j2_set_later(j, b2_two(b, B2_AND, B2_I32, flags, b2_constant(b, T2_IS_HTMLDDA)));
        b2_jump(b, next);
        b2_begin(b, other);
        b2_guard(b, B2_I64, B2_EQ, b2_two(b, B2_OR, B2_I64, v.kind, b2_constant(b, 1)), b2_constant(b, JS_TAG_UNDEFINED), exit);
        sets[1] = j2_set_later(j, b2_constant(b, T2_IS_HTMLDDA));
        b2_jump(b, next);
        b2_begin(b, next);
        j2_say(j, B2_I32, B2_EQ, j2_phi(j, B2_I32, 2, sets), none, turned, jumps);
        return;
    }
    B2V args[] = { j2_ctx(j), j2_bits_of(j, &v), j2_tag_of(j, &v) };
    j2_say(j, B2_I32, B2_NE, b2_call(b, B2_I32, b2_address(b, j2_truth), 3, args, false), none, turned, jumps);
}

static void j2_is_tag(J2 *j, int tag, bool nullish, bool turned, bool jumps)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A);
    J2Val *v = &j->v[a];
    if (v->tag == J2_ANYTHING && j2_single_kind(v->seen) != J2_ANYTHING)
        j2_kind_of(j, a);
    if (v->tag != J2_ANYTHING) {
        j2_say_known(j, nullish ? v->tag == JS_TAG_NULL || v->tag == JS_TAG_UNDEFINED : v->tag == tag, turned, jumps);
        return;
    }
    j2_bring(j, a);
    B2V kind = v->kind;
    if (nullish)
        kind = b2_two(b, B2_OR, B2_I64, kind, b2_constant(b, 1));
    j2_say(j, B2_I64, B2_EQ, kind, b2_constant(b, nullish ? JS_TAG_UNDEFINED : tag), turned, jumps);
}

static void j2_is_text(J2 *j, bool turned, bool jumps)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A);
    JSString *text = (JSString *)(uintptr_t)J2_P;
    int kind = j2_kind_of(j, a);
    if (kind != J2_ANYTHING && kind != JS_TAG_STRING && kind != JS_TAG_STRING_ROPE) {
        j2_say_known(j, false, turned, jumps);
        return;
    }
    J2Val v = *j2_bring(j, a);
    uint32_t sets[3], count = 0, next = b2_new_block(b, false), ask = b2_new_block(b, false), other = b2_new_block(b, false);
    uint32_t yes = b2_new_block(b, false);
    b2_branch(b, B2_I64, B2_EQ, v.payload, b2_address(b, text), yes, other);
    b2_begin(b, yes);
    sets[count++] = j2_set_later(j, kind == JS_TAG_STRING ? b2_constant(b, 1) : b2_emit(b, (B2Op){ .op = B2_SETC, .type = B2_I64, .cc = B2_EQ, .a = j2_tag_of(j, &v), .b = b2_constant(b, JS_TAG_STRING) }));
    b2_jump(b, next);
    b2_begin(b, other);
    if (kind == JS_TAG_STRING && text->atom_type == JS_ATOM_TYPE_STRING) {
        uint32_t no = b2_new_block(b, false);
        B2V name = b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M32, j2_payload_of(j, &v, JS_TAG_STRING), T2_NAME_AT), b2_constant(b, T2_NAME));
        b2_branch(b, B2_I32, B2_EQ, name, b2_constant(b, T2_TEXT_NAME), no, ask);
        b2_begin(b, no);
        sets[count++] = j2_set_later(j, b2_constant(b, 0));
        b2_jump(b, next);
    } else {
        b2_jump(b, ask);
    }
    b2_begin(b, ask);
    B2V args[] = { j2_ctx(j), v.payload, j2_tag_of(j, &v), b2_address(b, text), b2_constant(b, JS_TAG_STRING) };
    B2V said = b2_call(b, B2_I32, b2_address(b, j2_same), 5, args, false);
    sets[count++] = j2_set_later(j, b2_two(b, B2_AND, B2_I32, said, b2_constant(b, 1)));
    b2_jump(b, next);
    b2_begin(b, next);
    j2_say(j, B2_I32, B2_NE, j2_phi(j, B2_I32, count, sets), b2_constant(b, 0), turned, jumps);
}

static void j2_is_of_type(J2 *j, bool turned, bool jumps)
{
    const int a = J2_SLOT(J2_A), type = J2_B;
    int kind = j2_kind_of(j, a), known = -1;
    switch (kind) {
    case JS_TAG_INT: case JS_TAG_FLOAT64: known = JS_ATOM_number; break;
    case JS_TAG_BOOL: known = JS_ATOM_boolean; break;
    case JS_TAG_UNDEFINED: known = JS_ATOM_undefined; break;
    case JS_TAG_NULL: known = JS_ATOM_object; break;
    case JS_TAG_STRING: case JS_TAG_STRING_ROPE: known = JS_ATOM_string; break;
    case JS_TAG_SYMBOL: known = JS_ATOM_symbol; break;
    }
    if (known >= 0) {
        j2_say_known(j, known == type, turned, jumps);
        return;
    }
    B2 *b = &j->b;
    J2Val v = *j2_bring(j, a);
    B2V args[] = { j2_ctx(j), j2_bits_of(j, &v), j2_tag_of(j, &v), b2_constant(b, type) };
    j2_say(j, B2_I32, B2_NE, b2_call(b, B2_I32, b2_address(b, j2_is_type), 4, args, false), b2_constant(b, 0), turned, jumps);
}

/// Properties.
static uint32_t j2_new_place(J2 *j, JSShape *shape, JSObject *holder, JSAtom atom, uint32_t offset, int kind)
{
    if (j->place_count >= J2_MOST_PLACES || shape->prop_count > J2_MOST_NAMES)
        j->b.failed = true;
    if (!b2_grow(&j->b, (void **)&j->places, &j->place_size, j->place_count + 1, sizeof(J2Place)))
        return 0;
    j->places[j->place_count] = (J2Place){ .shape = shape, .was = shape, .hash = shape->hash, .prop_count = shape->prop_count, .is_alone = !shape->is_hashed, .holder = holder, .atom = atom, .offset = offset, .number = j->place_count, .kind = kind };
    return j->place_count++;
}

/// Asks that `object` has the shape, unless it is known. What is known of one stays so for every name of the object itself, but not for a shape that only one
/// object has. A name that leads to a prototype or nowhere is asked for by itself: its place is emptied when a prototype changes, and it is filled again only
/// if this very name still leads to the same.
static void j2_ask_shape(J2 *j, B2V object, JSShape *shape, JSObject *holder, JSAtom atom, uint32_t offset, int kind)
{
    B2 *b = &j->b;
    J2Fact *fact = b2_is_constant(object) ? NULL : j2_fact(j, object, true);
#ifdef J2_ASKS
    const J2Place claim = { .was = shape, .hash = shape->hash, .prop_count = shape->prop_count, .is_alone = !shape->is_hashed, .holder = holder, .atom = atom, .offset = offset, .kind = kind };
#endif
    const JSAtom needs = holder ? atom : JS_ATOM_NULL;
    if (fact && fact->shape == shape && (!needs || fact->atom == needs)) {
        j2_ask_claim(j, object, &claim, NULL);
        return;
    }
    uint32_t place = j2_new_place(j, shape, holder, atom, offset, kind), exit = j2_exit(j);
    if (!b->failed) {
        b->exits[exit].place = (void *)(uintptr_t)(place + 1);
        b->exits[exit].asked = object;
        j2_line(j, J2_IS_ASKED, 0, 0, object);
    }
    B2V now = b2_load(b, B2_M64, object, offsetof(JSObject, shape));
    b2_guard(b, B2_I64, B2_EQ, now, b2_emit(b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = place * sizeof(J2Place) + offsetof(J2Place, shape) }), exit);
    if (kind != J2_GLOBALS)
        j2_ask_claim(j, object, &claim, NULL);
    if (fact && shape->is_hashed) {
        if (needs || fact->shape != shape)
            fact->atom = needs;
        fact->shape = shape;
    }
}

/// Asks that an object has the shape from which a name leads to `next`, and holds both. When a prototype changes the step may be wrong, and the place is
/// emptied.
static void j2_ask_steps(J2 *j, B2V object, JSShape *shape, JSShape *next, JSAtom atom, bool defines)
{
    B2 *b = &j->b;
    uint32_t held = j2_new_place(j, next, next->proto, atom, 0, J2_STEPS_TO), place = j2_new_place(j, shape, shape->proto, atom, held, J2_STEPS_FROM), exit = j2_exit(j);
    if (!b->failed) {
        j->places[place].defines = defines;
        b->exits[exit].place = (void *)(uintptr_t)(place + 1);
        b->exits[exit].asked = object;
        j2_line(j, J2_IS_ASKED, 0, 0, object);
    }
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, object, offsetof(JSObject, shape)), b2_emit(b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = place * sizeof(J2Place) + offsetof(J2Place, shape) }), exit);
    if (!b->failed)
        j2_ask_claim(j, object, &j->places[place], &j->places[held]);
}

/// The value at a place in memory that the operation has read, with the kind that the note behind it promises.
static J2Val j2_read(J2 *j, B2V base, int32_t at, int to)
{
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = base, .at = at, .seen = j2_seen_behind(j, to) };
    if (v.seen == J2_NEVER)
        v.seen = 0;
    if (J2_STEP < 2)
        j2_kind_of_value(j, &v, to);
    j2_bring_value(j, &v, to);
    v.home = J2_NO_HOME;
    return v;
}

static void j2_give_read(J2 *j, int d, J2Val v, bool owns, int a)
{
    if (owns) {
        if (j->v[a].own == J2_OWNED)
            j2_count_value(j, &v, d);
        j2_let_go(j, a);
    }
    j2_give(j, d, v);
}

/// The entry of the table that all places share for a shape and a name, `key` is the address of the name. Goes to `look` if it is not there.
static B2V j2_ask_table(J2 *j, B2V object, B2V key, uint32_t look)
{
    B2 *b = &j->b;
    enum { SHIFT = 27 - T2_LOOKUP_BITS };
    uint32_t ask = b2_new_block(b, false), found = b2_new_block(b, false);
    B2V shape = b2_load(b, B2_M64, object, offsetof(JSObject, shape));
    B2V part = b2_two(b, B2_MUL, B2_I32, b2_one(b, B2_LOW, B2_I32, shape), b2_constant(b, 0x9e3779b1u));
    B2V other = b2_is_constant(key) ? b2_constant(b, (uint32_t)b2_value_of(b, key) * 0x2545f491u) : b2_two(b, B2_MUL, B2_I32, b2_one(b, B2_LOW, B2_I32, key), b2_constant(b, 0x2545f491u));
    B2V hash = b2_two(b, B2_SHR, B2_I32, b2_two(b, B2_ADD, B2_I32, part, other), b2_constant(b, SHIFT));
    B2V at = b2_one(b, B2_ZEXT, B2_I64, b2_two(b, B2_AND, B2_I32, hash, b2_constant(b, (T2_LOOKUPS - 1) * 32)));
    B2V known = b2_two(b, B2_ADD, B2_I64, at, b2_address(b, j->rt->t2_lookups));
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, known, offsetof(T2Known, shape)), shape, ask, look);
    b2_begin(b, ask);
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, known, offsetof(T2Known, key)), key, found, look);
    b2_begin(b, found);
    return known;
}

/// A read of an object that has one of many shapes, or a read whose name only the program knows. The table is asked as the first JIT asks it. If it does not
/// know, C looks where the value lies, and no script runs. An answer that only a script knows leaves.
static J2Val j2_read_any(J2 *j, B2V object, B2V key, int d)
{
    B2 *b = &j->b;
    uint32_t sets[3], look = b2_new_block(b, true), next = b2_new_block(b, false), held = b2_new_block(b, false), own = b2_new_block(b, false);
    B2V known = j2_ask_table(j, object, key, look);
    B2V holder = b2_load(b, B2_M64, known, offsetof(T2Known, holder));
    B2V offset = b2_one(b, B2_ZEXT, B2_I64, b2_load(b, B2_M32, known, offsetof(T2Known, offset)));
    b2_branch(b, B2_I64, B2_NE, holder, b2_constant(b, 0), held, own);
    b2_begin(b, held);
    sets[0] = j2_set_later(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, holder, offsetof(JSObject, prop)), offset));
    b2_jump(b, next);
    b2_begin(b, own);
    sets[1] = j2_set_later(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), offset));
    b2_jump(b, next);
    b2_begin(b, look);
    B2V args[] = { j2_ctx(j), key, object };
    B2V place = b2_call(b, B2_I64, b2_address(b, j2_find), 3, args, true);
    b2_guard(b, B2_I64, B2_NE, place, b2_constant(b, 0), j2_exit(j));
    sets[2] = j2_set_later(j, place);
    b2_jump(b, next);
    b2_begin(b, next);
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = j2_phi(j, B2_I64, 3, sets), .seen = j2_seen_behind(j, d) };
    if (v.seen == J2_NEVER)
        v.seen = 0;
    if (J2_STEP < 2)
        j2_kind_of_value(j, &v, d);
    j2_bring_value(j, &v, d);
    v.home = J2_NO_HOME;
    return v;
}

/// Whether a name leads to something in an object, or with `owns` to a property of its own. 1 or 0.
static B2V j2_has_name(J2 *j, B2V object, B2V key, bool owns)
{
    B2 *b = &j->b;
    uint32_t sets[2], look = b2_new_block(b, true), next = b2_new_block(b, false);
    B2V known = j2_ask_table(j, object, key, look), is_there = b2_two(b, B2_SHR, B2_I32, b2_two(b, B2_XOR, B2_I32, b2_load(b, B2_M32, known, offsetof(T2Known, atom)), b2_constant(b, T2_ABSENT)), b2_constant(b, 31));
    if (owns)
        is_there = b2_two(b, B2_AND, B2_I32, is_there, b2_emit(b, (B2Op){ .op = B2_SETC, .type = B2_I64, .cc = B2_EQ, .a = b2_load(b, B2_M64, known, offsetof(T2Known, holder)), .b = b2_constant(b, 0) }));
    sets[0] = j2_set_later(j, is_there);
    b2_jump(b, next);
    b2_begin(b, look);
    B2V args[] = { j2_ctx(j), key, object };
    B2V whose = b2_call(b, B2_I32, b2_address(b, j2_whose), 3, args, true);
    b2_guard(b, B2_I32, B2_GE, whose, b2_constant(b, 0), j2_exit(j));
    sets[1] = j2_set_later(j, b2_emit(b, (B2Op){ .op = B2_SETC, .type = B2_I32, .cc = owns ? B2_EQ : B2_NE, .a = whose, .b = b2_constant(b, owns) }));
    b2_jump(b, next);
    b2_begin(b, next);
    return j2_phi(j, B2_I32, 2, sets);
}

/// The address of the name that lies at `slot`, or 0 if it is none.
static B2V j2_name_at(J2 *j, int slot)
{
    B2 *b = &j->b;
    int kind = j2_kind_of(j, slot);
    if (kind == J2_ANYTHING)
        kind = j2_want_kind(j, slot, JS_TAG_STRING);
    if (kind != JS_TAG_STRING && kind != JS_TAG_SYMBOL)
        return 0;
    B2V name = j2_payload(j, slot, kind);
    if (kind == JS_TAG_STRING && b2_is_constant(name))
        return T2_IS_NAME((void *)(uintptr_t)b2_value_of(b, name)) ? name : 0;
    if (kind == JS_TAG_STRING)
        b2_guard(b, B2_I32, B2_EQ, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M32, name, T2_NAME_AT), b2_constant(b, T2_NAME)), b2_constant(b, T2_TEXT_NAME), j2_exit(j));
    return name;
}

static void j2_is_in(J2 *j, bool turned, bool jumps)
{
    const int key = J2_SLOT(J2_A), object = J2_SLOT(J2_B);
    B2V name;
    if (J2_STEP >= 2 || j2_want_kind(j, object, JS_TAG_OBJECT) != JS_TAG_OBJECT || !(name = j2_name_at(j, key))) {
        j2_general(j);
        return;
    }
    B2V is_there = j2_has_name(j, j2_payload(j, object, JS_TAG_OBJECT), name, false);
    j2_say(j, B2_I32, B2_NE, is_there, b2_constant(&j->b, 0), turned, jumps);
}

/// The address of the `prototype` of a class, for a place that meets several. The table that all places share is asked as t2_prototype_of() asks it, then C, which
/// runs no script. What only a script can tell leaves.
static B2V j2_prototype_of_any(J2 *j, B2V type)
{
    B2 *b = &j->b;
    uint32_t sets[2], look = b2_new_block(b, true), same = b2_new_block(b, false), next = b2_new_block(b, false);
    B2V known = j2_ask_table(j, type, b2_constant(b, (int64_t)(uintptr_t)T2_CLASS_KEY), look);
    B2V offset = b2_load(b, B2_M32, known, offsetof(T2Known, offset));
    b2_branch(b, B2_I32, B2_EQ, b2_two(b, B2_SHR, B2_I32, offset, b2_constant(b, 16)), b2_load(b, B2_M16, type, offsetof(JSObject, class_id)), same, look);
    b2_begin(b, same);
    sets[0] = j2_set_later(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, type, offsetof(JSObject, prop)), b2_one(b, B2_ZEXT, B2_I64, b2_two(b, B2_AND, B2_I32, offset, b2_constant(b, 0xffff)))));
    b2_jump(b, next);
    b2_begin(b, look);
    B2V args[] = { j2_ctx(j), type };
    B2V place = b2_call(b, B2_I64, b2_address(b, j2_find_prototype), 2, args, true);
    b2_guard(b, B2_I64, B2_NE, place, b2_constant(b, 0), j2_exit(j));
    sets[1] = j2_set_later(j, place);
    b2_jump(b, next);
    b2_begin(b, next);
    return j2_phi(j, B2_I64, 2, sets);
}

/// `value instanceof type`, where the place in the first JIT knows the layout of the type.
static void j2_is_instance(J2 *j, bool turned, bool jumps)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), other = J2_SLOT(J2_B);
    const T2IC *ic = j2_ic(j);
    if (J2_STEP >= 3 || (J2_STEP < 2 && !ic->way.shape) || j2_want_kind(j, other, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_general(j);
        return;
    }
    B2V type = j2_payload(j, other, JS_TAG_OBJECT), at_prototype;
    if (J2_STEP >= 2) {
        at_prototype = j2_prototype_of_any(j, type);
    } else {
        const uint32_t offset = ic->way.offset;
        j2_ask_shape(j, type, ic->way.shape, ic->way.holder, JS_ATOM_prototype, offset, J2_CLASS);
        b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, type, offsetof(JSObject, class_id)), b2_constant(b, offset >> 16), j2_exit(j));
        at_prototype = b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, type, offsetof(JSObject, prop)), b2_constant(b, offset & 0xffff));
    }
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, at_prototype, offsetof(JSValue, tag)), b2_constant(b, JS_TAG_OBJECT), j2_exit(j));
    B2V wanted = b2_load(b, B2_M64, at_prototype, 0);
    int kind = j2_kind_of(j, a);
    if (kind != J2_ANYTHING && kind != JS_TAG_OBJECT) {
        j2_say_known(j, false, turned, jumps);
        return;
    }
    J2Val v = *j2_bring(j, a);
    uint32_t object = b2_new_block(b, false), turn = b2_new_block(b, false), up = b2_new_block(b, false), on = b2_new_block(b, false), yes = b2_new_block(b, false), end = b2_new_block(b, false), no = b2_new_block(b, false), next = b2_new_block(b, false), sets[3], first, count = 0;
    const uint32_t exit = j2_exit(j);
    if (kind == J2_ANYTHING) {
        b2_branch(b, B2_I64, B2_EQ, v.kind, b2_constant(b, JS_TAG_OBJECT), object, no);
        b2_begin(b, no);
        sets[count++] = j2_set_later(j, b2_constant(b, 0));
        b2_jump(b, next);
        b2_begin(b, object);
    }
    first = j2_set_later(j, v.payload);
    b2_jump(b, turn);
    b2_begin(b, turn);
    B2V at = j2_phi(j, B2_I64, 1, &first);
    B2V above = b2_load(b, B2_M64, b2_load(b, B2_M64, at, offsetof(JSObject, shape)), offsetof(JSShape, proto));
    b2_branch(b, B2_I64, B2_NE, above, b2_constant(b, 0), up, end);
    b2_begin(b, up);
    b2_branch(b, B2_I64, B2_EQ, above, wanted, yes, on);
    b2_begin(b, on);
    b2_emit(b, (B2Op){ .op = B2_SET, .a = at, .b = above });
    b2_jump(b, turn);
    b2_begin(b, end);
    b2_guard(b, B2_I32, B2_NE, b2_load(b, B2_M16, at, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_PROXY), exit);
    sets[count++] = j2_set_later(j, b2_constant(b, 0));
    b2_jump(b, next);
    b2_begin(b, yes);
    sets[count++] = j2_set_later(j, b2_constant(b, 1));
    b2_jump(b, next);
    b2_begin(b, next);
    j2_say(j, B2_I32, B2_NE, j2_phi(j, B2_I32, count, sets), b2_constant(b, 0), turned, jumps);
}

/// Asks that a value is the function of the engine with this number (t2_answer_of).
static bool j2_ask_answer(J2 *j, int slot, int number)
{
    B2 *b = &j->b;
    if (j2_want_kind(j, slot, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    B2V function = j2_payload(j, slot, JS_TAG_OBJECT);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_C_FUNCTION), j2_exit(j));
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M8, function, offsetof(JSObject, u.cfunc.t2_answer)), b2_constant(b, number), j2_exit(j));
    return true;
}

static void j2_let_go_of_call(J2 *j, int from, int to)
{
    for (int i = from; i < to; i++)
        j2_let_go(j, i);
}

/// `Object.prototype.hasOwnProperty.call(object, name)`.
static bool j2_has_own(J2 *j)
{
    const int first = J2_SLOT(J2_A);
    B2V name;
    if (J2_STEP >= 2 || !j2_ask_answer(j, first - 1, T2_CALL) || !j2_ask_answer(j, first - 2, T2_HAS_OWN) || j2_want_kind(j, first, JS_TAG_OBJECT) != JS_TAG_OBJECT || !(name = j2_name_at(j, first + 1)))
        return false;
    B2V owns = j2_has_name(j, j2_payload(j, first, JS_TAG_OBJECT), name, true);
    j2_let_go_of_call(j, first - 2, first + 2);
    j2_give(j, first - 2, j2_known(JS_TAG_BOOL, owns, J2_FREE));
    return true;
}

/// `Object.getPrototypeOf(object)`. A way up along the prototypes ends with `null`, so that is an answer like any other as soon as the place has seen it.
static bool j2_prototype(J2 *j)
{
    B2 *b = &j->b;
    const int first = J2_SLOT(J2_A);
    if (J2_STEP >= 3 || !j2_ask_answer(j, first - 1, T2_PROTOTYPE_OF) || j2_want_kind(j, first, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    B2V object = j2_payload(j, first, JS_TAG_OBJECT);
    b2_guard(b, B2_I32, B2_NE, b2_load(b, B2_M16, object, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_PROXY), j2_exit(j));
    B2V prototype = b2_load(b, B2_M64, b2_load(b, B2_M64, object, offsetof(JSObject, shape)), offsetof(JSShape, proto));
    J2Val v = j2_known(JS_TAG_OBJECT, prototype, J2_HEAP);
    if (J2_STEP < 1) {
        b2_guard(b, B2_I64, B2_NE, prototype, b2_constant(b, 0), j2_exit(j));
    } else {
        const uint32_t some = b2_new_block(b, false), none = b2_new_block(b, false), next = b2_new_block(b, false);
        uint32_t sets[2];
        b2_branch(b, B2_I64, B2_NE, prototype, b2_constant(b, 0), some, none);
        b2_begin(b, some);
        sets[0] = j2_set_later(j, b2_constant(b, JS_TAG_OBJECT));
        b2_jump(b, next);
        b2_begin(b, none);
        sets[1] = j2_set_later(j, b2_constant(b, JS_TAG_NULL));
        b2_jump(b, next);
        b2_begin(b, next);
        v = j2_anything(prototype, j2_phi(j, B2_I64, 2, sets), J2_HEAP);
    }
    j2_count_value(j, &v, first);
    j2_let_go_of_call(j, first - 2, first + 1);
    j2_give(j, first - 2, v);
    return true;
}

/// What `ic` knows of a property of an object, whichever operation has asked.
/// C has answered for a read: the operands go, and the answer comes with a count of its own.
static void j2_give_answer(J2 *j, const void *function, const B2V *args, int count, int d)
{
    B2 *b = &j->b;
    j2_ask_frame(j);
    B2V result = b2_call(b, B2_I64, b2_address(b, function), count, args, false), tag = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
    j2_effect(j);
    j2_release_operands(j);
    b2_guard(b, B2_I64, B2_NE, tag, b2_constant(b, JS_TAG_EXCEPTION), j2_exit_thrown(j, J2_X));
    J2Val v = j2_anything(result, tag, J2_OWNED);
    v.seen = j2_seen_behind(j, d);
    if (v.seen == J2_NEVER)
        v.seen = 0;
    j2_give(j, d, v);
}

/// `value.name` of any value, with all that the first JIT would do for it.
static void j2_read_all(J2 *j, const void *function)
{
    const int a = J2_SLOT(J2_A);
    j2_bring(j, a);
    j2_settle(j);
    const J2Val v = *j2_bring(j, a);
    const B2V args[] = { j2_ctx(j), j2_bits_of(j, &v), j2_tag_of(j, &v), b2_address(&j->b, j2_ic(j)) };
    j2_give_answer(j, function, args, 4, J2_SLOT(J2_D));
}

/// `value[key]` of any value.
static void j2_element_of_all(J2 *j, const J2Val *object, int key)
{
    const J2Val at = *j2_bring(j, key);
    const B2V args[] = { j2_ctx(j), j2_bits_of(j, object), j2_tag_of(j, object), j2_bits_of(j, &at), j2_tag_of(j, &at), b2_constant(&j->b, J2_P) };
    j2_give_answer(j, j2_element_all, args, 6, J2_SLOT(J2_D));
}

static void j2_get(J2 *j, bool owns)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), d = J2_SLOT(J2_D);
    T2IC *ic = j2_ic(j);
    if (j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    int kind = j2_kind_of(j, a);
    if (kind == J2_ANYTHING && J2_STEP < 2)
        kind = j2_want_kind(j, a, j->v[a].seen & J2_KIND(JS_TAG_OBJECT) || !(j->v[a].seen & J2_KIND(JS_TAG_STRING)) ? JS_TAG_OBJECT : JS_TAG_STRING);
    if (kind == JS_TAG_STRING && ic->way.next_shape && ic->way.holder && ic->key && J2_STEP < 3) {
        JSObject *texts = JS_VALUE_GET_OBJ(j->ctx->class_proto[JS_CLASS_STRING]);
        if (texts->shape == ic->way.next_shape) {
            JSObject *holder = ic->way.holder;
            j2_ask_shape(j, b2_address(b, texts), texts->shape, holder == texts ? NULL : holder, ic->atom, ic->way.offset, J2_READS);
            B2V props = b2_load(b, B2_M64, b2_address(b, holder), offsetof(JSObject, prop));
            j2_give_read(j, d, j2_read(j, props, ic->way.offset, d), owns, a);
            return;
        }
    }
    if (kind != JS_TAG_OBJECT || !ic->key || J2_STEP >= 2 || !ic->way.shape) {
        j2_read_all(j, j2_get_all);
        return;
    }
    B2V object = j2_payload(j, a, JS_TAG_OBJECT);
    if (J2_STEP >= 1) {
        j2_give_read(j, d, j2_read_any(j, object, b2_address(b, ic->key), d), owns, a);
        return;
    }
    JSObject *holder = ic->way.holder;
    j2_ask_shape(j, object, ic->way.shape, holder, ic->atom, ic->way.offset, J2_READS);
    if (holder == &t2_nothing) {
        if (owns)
            j2_let_go(j, a);
        j2_give(j, d, j2_number(j, JS_TAG_UNDEFINED, 0));
        return;
    }
    B2V props = b2_load(b, B2_M64, holder ? b2_address(b, holder) : object, offsetof(JSObject, prop));
    j2_give_read(j, d, j2_read(j, props, ic->way.offset, d), owns, a);
}

/// Asks that an object is an array, which it stays.
static bool j2_ask_array(J2 *j, B2V object)
{
    B2 *b = &j->b;
    J2Fact *fact = j2_fact(j, object, true);
    if (fact->is_array)
        return true;
    if (J2_STEP >= 1)
        return false;
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, object, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_ARRAY), j2_exit(j));
    fact = j2_fact(j, object, true);
    fact->is_array = true;
    return true;
}

/// The length of an array, if it is a whole number. From 2^31 on it is one with a fraction, whose lower half says nothing.
static B2V j2_length_of_list(J2 *j, B2V list, uint32_t exit)
{
    B2 *b = &j->b;
    B2V props = b2_load(b, B2_M64, list, offsetof(JSObject, prop));
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, props, offsetof(JSValue, tag)), b2_constant(b, JS_TAG_INT), exit);
    return b2_load(b, B2_M32, props, 0);
}

/// `value.length` where texts and arrays have come by.
static void j2_length_of_both(J2 *j, int a, int d, bool owns)
{
    B2 *b = &j->b;
    J2Val v = *j2_bring(j, a);
    uint32_t text = b2_new_block(b, false), other = b2_new_block(b, false), next = b2_new_block(b, false), sets[2], exit = j2_exit(j);
    if (!b->failed)
        b->exits[exit].note = v.note, b->exits[exit].noted = a;
    b2_branch(b, B2_I64, B2_EQ, v.kind, b2_constant(b, JS_TAG_STRING), text, other);
    b2_begin(b, text);
    sets[0] = j2_set_later(j, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M32, v.payload, 0), b2_constant(b, T2_LENGTH)));
    b2_jump(b, next);
    b2_begin(b, other);
    b2_guard(b, B2_I64, B2_EQ, v.kind, b2_constant(b, JS_TAG_OBJECT), exit);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, v.payload, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_ARRAY), exit);
    sets[1] = j2_set_later(j, j2_length_of_list(j, v.payload, exit));
    b2_jump(b, next);
    b2_begin(b, next);
    J2Val length = j2_known(JS_TAG_INT, j2_phi(j, B2_I32, 2, sets), J2_FREE);
    if (owns)
        j2_let_go(j, a);
    j2_give(j, d, length);
}

static void j2_length(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), d = J2_SLOT(J2_D);
    const bool owns = J2_X & T2_X_OWNS_A;
    if (j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    const uint32_t both = J2_KIND(JS_TAG_STRING) | J2_KIND(JS_TAG_OBJECT);
    if (j->v[a].tag == J2_ANYTHING && (j->v[a].seen & both) == both && J2_STEP < 1) {
        j2_length_of_both(j, a, d, owns);
        return;
    }
    if (J2_STEP >= 1 && j2_ic(j)->way.shape) {
        j2_get(j, owns);
        return;
    }
    int kind = j2_kind_of(j, a);
    if (kind == J2_ANYTHING && J2_STEP < 1)
        kind = j2_want_kind(j, a, j->v[a].seen & J2_KIND(JS_TAG_OBJECT) || !(j->v[a].seen & J2_KIND(JS_TAG_STRING)) ? JS_TAG_OBJECT : JS_TAG_STRING);
    if (kind == JS_TAG_STRING) {
        B2V length = b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M32, j2_payload(j, a, JS_TAG_STRING), 0), b2_constant(b, T2_LENGTH));
        if (owns)
            j2_let_go(j, a);
        j2_give(j, d, j2_known(JS_TAG_INT, length, J2_FREE));
        return;
    }
    if (kind == JS_TAG_OBJECT) {
        B2V object = j2_payload(j, a, JS_TAG_OBJECT);
        if (j2_ask_array(j, object)) {
            j2_give_read(j, d, j2_read(j, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), 0, d), owns, a);
            return;
        }
    }
    j2_read_all(j, j2_length_all);
}

/// Where the element `index` of an array lies. Leaves if the array has none there.
static B2V j2_element_at(J2 *j, B2V object, B2V index)
{
    B2 *b = &j->b;
    b2_guard(b, B2_I32, B2_ULT, index, b2_load(b, B2_M32, object, offsetof(JSObject, u.array.count)), j2_exit(j));
    B2V values = b2_load(b, B2_M64, object, offsetof(JSObject, u.array.u.values));
    if (b2_is_constant(index))
        return b2_two(b, B2_ADD, B2_I64, values, b2_constant(b, (b2_value_of(b, index) & INT32_MAX) * (int64_t)sizeof(JSValue)));
    B2V wide = b2_one(b, B2_ZEXT, B2_I64, index);
    return b2_two(b, B2_ADD, B2_I64, values, b2_two(b, B2_SHL, B2_I64, wide, b2_constant(b, 4)));
}

/// `object[name]`.
static bool j2_element_by_name(J2 *j)
{
    const int a = J2_SLOT(J2_A), key = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    B2V name;
    if (J2_STEP >= 2 || !(name = j2_name_at(j, key)) || j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    J2Val v = j2_read_any(j, j2_payload(j, a, JS_TAG_OBJECT), name, d);
    if ((J2_X & T2_X_OWNS_A && j->v[a].own == J2_OWNED) || (J2_X & T2_X_OWNS_B && j->v[key].own == J2_OWNED))
        j2_count_value(j, &v, d);
    j2_release_operands(j);
    j2_give(j, d, v);
    return true;
}

static void j2_element(J2 *j)
{
    const int a = J2_SLOT(J2_A), key = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    if (j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (J2_STEP < 1 && j2_kind_of(j, key) == JS_TAG_INT && j2_want_kind(j, a, JS_TAG_OBJECT) == JS_TAG_OBJECT) {
        B2V object = j2_payload(j, a, JS_TAG_OBJECT), index = j2_payload(j, key, JS_TAG_INT);
        if (j2_ask_array(j, object)) {
            J2Val v = j2_read(j, j2_element_at(j, object, index), 0, d);
            if (J2_X & T2_X_OWNS_A) {
                if (j->v[a].own == J2_OWNED)
                    j2_count_value(j, &v, d);
                j2_let_go(j, a);
            }
            if (J2_X & T2_X_OWNS_B)
                j2_let_go(j, key);
            j2_give(j, d, v);
            return;
        }
    }
    if (j2_element_by_name(j))
        return;
    j2_bring(j, a);
    j2_bring(j, key);
    j2_settle(j);
    const J2Val object = *j2_bring(j, a);
    j2_element_of_all(j, &object, key);
}

/// The value goes over from its place on the stack into memory, and the old one goes.
static void j2_store_over(J2 *j, B2V base, int32_t at, int from, uint32_t was_seen)
{
    j2_part_with(j, from);
    j2_count(j, from);
    J2Val v = *j2_bring(j, from), old = { .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_HERE, .base = base, .at = at, .seen = was_seen };
    j2_bring_value(j, &old, from);
    j2_write(j, base, at, &v);
    j->v[from] = (J2Val){ .is_gone = true };
    j2_drop(j, &old);
}

/// Gives an object a new property, whose name leads from its shape to `next`, and nobody else has to be asked. If its properties have no room for one more, C
/// gives them some, or an exception: then the object goes from its place `owned` on the stack, if it lies there.
static void j2_add_property(J2 *j, B2V object, JSShape *shape, JSShape *next, int value, int owned)
{
    B2 *b = &j->b;
    const int32_t count_at = (int)offsetof(JSMallocBlockHeader, ref_count) - (int)offsetof(JSMallocBlockHeader, user_data);
    B2V flags = b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M16, object, T2_FLAGS_AT), b2_constant(b, T2_IS_EXTENSIBLE | T2_IS_PROTOTYPE));
    b2_guard(b, B2_I32, B2_EQ, flags, b2_constant(b, T2_IS_EXTENSIBLE), j2_exit(j));
    j2_part_with(j, value);
    j2_count(j, value);
    J2Val v = *j2_bring(j, value);
    B2V to = b2_address(b, next), from = b2_address(b, shape);
    if (next->prop_size == shape->prop_size) {
        j2_write(j, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), (next->prop_count - 1) * (int)sizeof(JSProperty), &v);
        b2_emit(b, (B2Op){ .op = B2_ADDM, .a = to, .c = b2_constant(b, 1), .d = count_at });
        b2_store(b, B2_M64, object, offsetof(JSObject, shape), to);
        b2_emit(b, (B2Op){ .op = B2_ADDM, .a = from, .c = b2_constant(b, -1), .d = count_at });
        j->v[value] = (J2Val){ .is_gone = true };
    } else {
        B2V args[] = { j2_ctx(j), object, to, j2_bits_of(j, &v), j2_tag_of(j, &v) };
        B2V failed = b2_call(b, B2_I32, b2_address(b, j2_add_with_room), 5, args, false);
        j->v[value] = (J2Val){ .is_gone = true };
        uint32_t thrown = b2_new_block(b, true), goes_on = b2_new_block(b, false);
        b2_branch(b, B2_I32, B2_LT, failed, b2_constant(b, 0), thrown, goes_on);
        J2State *behind = j2_keep(j);
        b2_begin(b, thrown);
        if (owned >= 0)
            j2_let_go(j, owned);
        b2_finish(b, (B2Op){ .op = B2_EXIT, .d = j2_exit_thrown(j, J2_X) });
        if (behind)
            j2_restore(j, behind);
        b2_begin(b, goes_on);
    }
    J2Fact *fact = j2_fact(j, object, true);
    fact->shape = next;
    fact->atom = JS_ATOM_NULL;
}

/// What the first JIT asks in machine code before it calls C for a write: whether the object has the layout that the place knows at this moment, and then the value
/// goes to its property, or the object takes the step to the new name if it has room. Nothing leaves here, so a place whose layouts change now and then stays
/// quick. The code goes on where none of this holds. `sets` gets what the two ways that are done give to `next`.
static void j2_write_by_place(J2 *j, const J2Val *object, const J2Val *v, uint32_t *sets, uint32_t next)
{
    B2 *b = &j->b;
    const int32_t count_at = (int)offsetof(JSMallocBlockHeader, ref_count) - (int)offsetof(JSMallocBlockHeader, user_data);
    const uint32_t known = b2_new_block(b, false), plain = b2_new_block(b, false), steps = b2_new_block(b, false), fits = b2_new_block(b, false), adds = b2_new_block(b, false), other = b2_new_block(b, false);
    const B2V way = b2_address(b, &j2_ic(j)->way), p = j2_bits_of(j, object);
    if (object->tag == J2_ANYTHING) {
        const uint32_t asks = b2_new_block(b, false);
        b2_branch(b, B2_I64, B2_EQ, object->kind, b2_constant(b, JS_TAG_OBJECT), asks, other);
        b2_begin(b, asks);
    }
    const B2V shape = b2_load(b, B2_M64, p, offsetof(JSObject, shape));
    b2_branch(b, B2_I64, B2_EQ, shape, b2_load(b, B2_M64, way, offsetof(T2Way, shape)), known, other);
    b2_begin(b, known);
    const B2V to = b2_load(b, B2_M64, way, offsetof(T2Way, next_shape));
    b2_branch(b, B2_I64, B2_EQ, to, b2_constant(b, 0), plain, steps);
    b2_begin(b, plain);
    const B2V at = b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, p, offsetof(JSObject, prop)), b2_one(b, B2_ZEXT, B2_I64, b2_load(b, B2_M32, way, offsetof(T2Way, offset))));
    J2Val old = { .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_HERE, .base = at };
    j2_bring_value(j, &old, 0);
    j2_write(j, at, 0, v);
    j2_drop(j, &old);
    sets[0] = j2_set_later(j, b2_constant(b, 0));
    b2_jump(b, next);
    b2_begin(b, steps);
    b2_branch(b, B2_I32, B2_EQ, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M16, p, T2_FLAGS_AT), b2_constant(b, T2_IS_EXTENSIBLE | T2_IS_PROTOTYPE)), b2_constant(b, T2_IS_EXTENSIBLE), fits, other);
    b2_begin(b, fits);
    b2_branch(b, B2_I32, B2_EQ, b2_load(b, B2_M32, to, offsetof(JSShape, prop_size)), b2_load(b, B2_M32, shape, offsetof(JSShape, prop_size)), adds, other);
    b2_begin(b, adds);
    const B2V behind = b2_two(b, B2_SHL, B2_I64, b2_one(b, B2_ZEXT, B2_I64, b2_load(b, B2_M32, to, offsetof(JSShape, prop_count))), b2_constant(b, 4));
    j2_write(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, p, offsetof(JSObject, prop)), behind), -(int)sizeof(JSProperty), v);
    b2_emit(b, (B2Op){ .op = B2_ADDM, .a = to, .c = b2_constant(b, 1), .d = count_at });
    b2_store(b, B2_M64, p, offsetof(JSObject, shape), to);
    b2_emit(b, (B2Op){ .op = B2_ADDM, .a = shape, .c = b2_constant(b, -1), .d = count_at });
    sets[1] = j2_set_later(j, b2_constant(b, 0));
    b2_jump(b, next);
    b2_begin(b, other);
}

/// A write to any value, with all that the first JIT would do for it. A method that is bound late stands in the object already, and what comes here is only the
/// mark that says so.
static void j2_write_all(J2 *j, bool defines)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), value = J2_SLOT(J2_B);
    j2_bring(j, a);
    j2_settle(j);
    j2_part_with(j, value);
    j2_count(j, value);
    const J2Val object = *j2_bring(j, a), v = *j2_bring(j, value);
    const B2V args[] = { j2_ctx(j), j2_bits_of(j, &object), j2_tag_of(j, &object), b2_constant(b, (int64_t)(uintptr_t)j2_ic(j) + defines), j2_bits_of(j, &v), j2_tag_of(j, &v) };
    const bool may_be_done = v.tag == J2_ANYTHING && v.seen & J2_KIND(JS_TAG_UNINITIALIZED);
    uint32_t writes = 0, next = 0, was_there = 0, sets[4];
    int count = 0;
    if (may_be_done) {
        const uint32_t there = b2_new_block(b, false);
        writes = b2_new_block(b, false), next = b2_new_block(b, false);
        b2_branch(b, B2_I64, B2_EQ, args[5], b2_constant(b, JS_TAG_UNINITIALIZED), there, writes);
        b2_begin(b, there);
        was_there = j2_set_later(j, b2_constant(b, 0));
        b2_jump(b, next);
        b2_begin(b, writes);
    }
    if (j2_ic(j)->key && !j2_ic(j)->back && (object.tag == J2_ANYTHING || object.tag == JS_TAG_OBJECT)) {
        next = next ? next : b2_new_block(b, false);
        j2_write_by_place(j, &object, &v, sets, next);
        count = 2;
    }
    j2_ask_frame(j);
    B2V done = b2_call(b, B2_I32, b2_address(b, j2_set_all), 6, args, false);
    if (may_be_done || count) {
        sets[count++] = j2_set_later(j, done);
        if (may_be_done)
            sets[count++] = was_there;
        b2_jump(b, next);
        b2_begin(b, next);
        done = j2_phi(j, B2_I32, count, sets);
    }
    j->v[value] = (J2Val){ .is_gone = true };
    j2_effect(j);
    if (!defines && J2_X & T2_X_OWNS_A)
        j2_let_go(j, a);
    b2_guard(b, B2_I32, B2_GE, done, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
}

/// Whether another object can have the shape, now that this one may get a new one.
static void j2_forget_shape(J2 *j, const JSShape *shape)
{
    for (int i = 0; i < J2_FACTS; i++)
        if (j->now->facts[i].shape == shape)
            j->now->facts[i].shape = NULL;
}

/// `object.name = value`, or the definition of a property. `defines` leaves the object where it is.
static void j2_set(J2 *j, bool defines)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), value = J2_SLOT(J2_B);
    T2IC *ic = j2_ic(j);
    JSShape *shape = ic->way.shape, *next = ic->way.next_shape;
    const bool adds = next && shape && next->prop_count == shape->prop_count + 1;
    if (J2_STEP >= 1 || (j->v[value].tag == J2_ANYTHING && j->v[value].seen & J2_KIND(JS_TAG_UNINITIALIZED)) || !ic->key || ic->back || !shape || !(adds || (!next && !defines)) || j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_write_all(j, defines);
        return;
    }
    B2V object = j2_payload(j, a, JS_TAG_OBJECT);
    if (adds) {
        j2_ask_steps(j, object, shape, next, ic->atom, defines);
        j2_forget_shape(j, shape);
        j2_add_property(j, object, shape, next, value, !defines && J2_X & T2_X_OWNS_A ? a : -1);
    } else {
        j2_ask_shape(j, object, shape, NULL, ic->atom, ic->way.offset, J2_WRITES);
        j2_settle(j);
        j2_store_over(j, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), ic->way.offset, value, 0);
    }
    if (!defines && J2_X & T2_X_OWNS_A)
        j2_let_go(j, a);
}

static void j2_set_element(J2 *j)
{
    const int a = J2_SLOT(J2_A), key = J2_SLOT(J2_B), value = J2_SLOT(J2_D);
    if (J2_STEP < 1 && j2_want_kind(j, key, JS_TAG_INT) == JS_TAG_INT && j2_want_kind(j, a, JS_TAG_OBJECT) == JS_TAG_OBJECT) {
        B2V object = j2_payload(j, a, JS_TAG_OBJECT), index = j2_payload(j, key, JS_TAG_INT);
        if (j2_ask_array(j, object)) {
            B2 *b = &j->b;
            uint32_t there = b2_new_block(b, false), behind = b2_new_block(b, false), next = b2_new_block(b, false);
            j2_settle(j);
            j2_part_with(j, value);
            j2_count(j, value);
            const J2Val v = *j2_bring(j, value);
            const uint32_t exit = j2_exit(j);
            j2_never_doubt(j, exit);
            b2_branch(b, B2_I32, B2_ULT, index, b2_load(b, B2_M32, object, offsetof(JSObject, u.array.count)), there, behind);
            b2_begin(b, there);
            B2V at = b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, object, offsetof(JSObject, u.array.u.values)), b2_two(b, B2_SHL, B2_I64, b2_one(b, B2_ZEXT, B2_I64, index), b2_constant(b, 4)));
            J2Val old = { .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_HERE, .base = at };
            j2_bring_value(j, &old, value);
            j2_write(j, at, 0, &v);
            j2_drop(j, &old);
            b2_jump(b, next);
            b2_begin(b, behind);
            B2V args[] = { j2_ctx(j), object, index, j2_bits_of(j, &v), j2_tag_of(j, &v) };
            b2_guard(b, B2_I32, B2_NE, b2_call(b, B2_I32, b2_address(b, j2_append), 5, args, false), b2_constant(b, 0), exit);
            b2_jump(b, next);
            b2_begin(b, next);
            j->v[value] = (J2Val){ .is_gone = true };
            j2_release_operands(j);
            return;
        }
    }
    if (j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT || J2_STEP >= 2) {
        j2_general(j);
        return;
    }
    B2 *b = &j->b;
    j2_bring(j, a);
    j2_bring(j, key);
    j2_settle(j);
    j2_part_with(j, value);
    j2_count(j, value);
    j2_note_position(j);
    const J2Val at = *j2_bring(j, key), v = *j2_bring(j, value);
    const B2V args[] = { j2_ctx(j), j2_payload(j, a, JS_TAG_OBJECT), j2_bits_of(j, &at), j2_tag_of(j, &at), j2_bits_of(j, &v), j2_tag_of(j, &v) };
    j2_ask_frame(j);
    B2V done = b2_call(b, B2_I32, b2_address(b, j2_set_element_all), 6, args, false);
    j->v[value] = (J2Val){ .is_gone = true };
    j2_effect(j);
    j2_release_operands(j);
    b2_guard(b, B2_I32, B2_GE, done, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
}

static void j2_get_var(J2 *j)
{
    B2 *b = &j->b;
    const int d = J2_SLOT(J2_D);
    T2IC *ic = j2_ic(j);
    JSObject *global = JS_VALUE_GET_OBJ(j->ctx->global_obj), *vars = JS_VALUE_GET_OBJ(j->ctx->global_var_obj);
    if (j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (ic->way.shape != global->shape || ic->way.next_shape != vars->shape || J2_STEP >= 1) {
        j2_general(j);
        return;
    }
    j2_ask_shape(j, b2_address(b, global), global->shape, ic->way.holder, ic->atom, ic->way.offset, J2_GLOBALS);
    j2_ask_shape(j, b2_address(b, vars), vars->shape, ic->way.holder, ic->atom, ic->way.offset, J2_VARIABLES);
    B2V base = ic->way.holder ? b2_address(b, ic->way.holder) : b2_load(b, B2_M64, b2_address(b, global), offsetof(JSObject, prop));
    j2_give(j, d, j2_read(j, base, ic->way.holder ? 0 : ic->way.offset, d));
}

/// Captured variables.
static B2V j2_ref_at(J2 *j, bool is_part)
{
    B2 *b = &j->b;
    B2V refs;
    if (is_part)
        refs = b2_load(b, B2_M64, j2_payload(j, J2_SLOT(J2_A), JS_TAG_OBJECT), offsetof(JSObject, u.func.var_refs));
    else
        refs = b2_load(b, B2_M64, b2_load(b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, cur_func)), offsetof(JSObject, u.func.var_refs));
    return b2_load(b, B2_M64, b2_load(b, B2_M64, refs, J2_B), offsetof(JSVarRef, pvalue));
}

static void j2_ref(J2 *j, bool checks, bool is_part, bool lends)
{
    const int d = J2_SLOT(J2_D);
    if (checks && j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (is_part && j2_want_kind(j, J2_SLOT(J2_A), JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_leave(j);
        return;
    }
    J2Val v = { .tag = J2_ANYTHING, .own = lends ? J2_LENT : J2_HEAP, .home = J2_HERE, .base = j2_ref_at(j, is_part), .seen = j2_seen_behind(j, d) };
    if (v.seen == J2_NEVER)
        v.seen = 0;
    if (J2_STEP < 1 && !lends)
        j2_kind_of_value(j, &v, d);
    j2_bring_value(j, &v, d);
    if (checks && v.tag == J2_ANYTHING)
        b2_guard(&j->b, B2_I64, B2_NE, v.kind, b2_constant(&j->b, JS_TAG_UNINITIALIZED), j2_exit(j));
    v.home = J2_NO_HOME;
    j2_give(j, d, v);
    if (lends)
        j->v[d].own = J2_LENT;
}

static void j2_ref_put(J2 *j, bool checks)
{
    B2V at = j2_ref_at(j, false);
    if (checks)
        b2_guard(&j->b, B2_I64, B2_NE, b2_load(&j->b, B2_M64, at, offsetof(JSValue, tag)), b2_constant(&j->b, JS_TAG_UNINITIALIZED), j2_exit(j));
    j2_settle(j);
    j2_store_over(j, at, 0, J2_SLOT(J2_A), 0);
}

/// `list[i]` with a captured list.
static void j2_ref_element(J2 *j, bool asks_null, bool turned)
{
    B2 *b = &j->b;
    const int key = J2_SLOT(J2_A);
    if (J2_STEP < 1 && j2_kind_of(j, key) == JS_TAG_INT) {
        B2V index = j2_payload(j, key, JS_TAG_INT), at = j2_ref_at(j, false);
        b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, at, offsetof(JSValue, tag)), b2_constant(b, JS_TAG_OBJECT), j2_exit(j));
        B2V object = b2_load(b, B2_M64, at, 0);
        if (j2_ask_array(j, object)) {
            B2V place = j2_element_at(j, object, index);
            if (asks_null)
                j2_goto_if(j, B2_I64, turned ? B2_NE : B2_EQ, b2_load(b, B2_M64, place, offsetof(JSValue, tag)), b2_constant(b, JS_TAG_NULL), j2_target(j));
            else
                j2_give(j, J2_SLOT(J2_D), j2_read(j, place, 0, J2_SLOT(J2_D)));
            return;
        }
    }
    if (asks_null) {
        j2_general(j);
        return;
    }
    j2_bring(j, key);
    j2_settle(j);
    B2V at = j2_ref_at(j, false), kind = b2_load(b, B2_M64, at, offsetof(JSValue, tag));
    b2_guard(b, B2_I64, B2_NE, kind, b2_constant(b, JS_TAG_UNINITIALIZED), j2_exit(j));
    const J2Val object = j2_anything(b2_load(b, B2_M64, at, 0), kind, J2_LENT);
    j2_element_of_all(j, &object, key);
}

