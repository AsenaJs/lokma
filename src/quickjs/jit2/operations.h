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
    case T2O_private_brand: used[0] = a, used[1] = J2_SLOT(J2_B); break;
    case T2O_set_element: case T2O_private_set: case T2O_private_define:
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
        if (J2_B == T2H_for_in_start) {
            j->v[a - 1].tag = JS_TAG_OBJECT;
            j->v[a - 1].is_walk = true;
        }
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
static void j2_note_place(J2 *j, const uint8_t *pc) { b2_store(&j->b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, cur_pc), b2_constant(&j->b, (int64_t)(uintptr_t)pc)); }
static void j2_note_position(J2 *j) { j2_note_place(j, (const uint8_t *)(uintptr_t)J2_P); }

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
    if (x & T2_X_OWNS_A && l.own == J2_HEAP) {
        j2_count(j, a);
        l = j->v[a];
    }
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

/// The lower 32 bits of a number with a fraction that was calculated from whole ones, calculated with whole ones: 0 if that is not surely the same. It is as long as every
/// step was exact, so as long as nothing needs more than 53 bits. `size` is how many it needs at most, `left` how many steps may still be looked at.
static B2V j2_bits_of_sum(J2 *j, B2V v, int *size, int *left)
{
    B2 *b = &j->b;
    if (b2_is_constant(v)) {
        const union { int64_t i; double d; } u = { .i = b2_value_of(b, v) };
        if (!(u.d >= -0x1p52 && u.d <= 0x1p52) || u.d != (double)(int64_t)u.d)
            return 0;
        const int64_t whole = (int64_t)u.d;
        *size = whole ? 64 - clz64(whole < 0 ? -whole : whole) : 0;
        return b2_constant(b, (uint32_t)whole);
    }
    if (b->failed || --*left < 0)
        return 0;
    const B2Op op = b->ops[v];
    *size = 32;
    if (op.op == B2_I2F || op.op == B2_U2F)
        return op.a;
    if (op.op == B2_FNEG) {
        const B2V turned = j2_bits_of_sum(j, op.a, size, left);
        return turned ? b2_one(b, B2_NEG, B2_I32, turned) : 0;
    }
    if (op.op != B2_FADD && op.op != B2_FSUB && op.op != B2_FMUL)
        return 0;
    int size_l, size_r;
    const B2V l = j2_bits_of_sum(j, op.a, &size_l, left), r = l ? j2_bits_of_sum(j, op.b, &size_r, left) : 0;
    if (!r || (*size = op.op == B2_FMUL ? size_l + size_r : max_int(size_l, size_r) + 1) > 53)
        return 0;
    return b2_two(b, op.op == B2_FADD ? B2_ADD : op.op == B2_FSUB ? B2_SUB : B2_MUL, B2_I32, l, r);
}

/// The 32 bits of a number for an operation with bits, or 0 if it is none.
static B2V j2_bits(J2 *j, int slot)
{
    B2 *b = &j->b;
    enum { MOST_STEPS = 16 };
    int kind = j2_number_of(j, slot), size, left = MOST_STEPS;
    if (kind == J2_NO_NUMBER)
        return j->v[slot].tag == JS_TAG_BOOL ? j2_payload(j, slot, JS_TAG_BOOL) : 0;
    if (j->v[slot].tag == JS_TAG_INT)
        return j2_payload(j, slot, JS_TAG_INT);
    const B2V v = j2_payload(j, slot, JS_TAG_FLOAT64), sum = j2_bits_of_sum(j, v, &size, &left);
    if (sum)
        return sum;
    const uint32_t far = b2_new_block(b, true), near = b2_new_block(b, false), next = b2_new_block(b, false);
    uint32_t sets[2];
    const B2V whole = b2_one(b, B2_F2L, B2_I64, v);
    b2_branch(b, B2_I64, B2_EQ, whole, b2_constant(b, INT64_MIN), far, near);
    b2_begin(b, far);
    const B2V args[] = { b2_one(b, B2_F2B, B2_I64, v) };
    sets[0] = j2_set_later(j, b2_call(b, B2_I32, b2_address(b, j2_far_bits), 1, args, true));
    b2_jump(b, next);
    b2_begin(b, near);
    sets[1] = j2_set_later(j, b2_one(b, B2_LOW, B2_I32, whole));
    b2_jump(b, next);
    b2_begin(b, next);
    return j2_phi(j, B2_I32, 2, sets);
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
    if (op == B2_SHR && !(is_number && J2_B & 31)) {
        if (J2_STEP >= 1)
            result = j2_known(JS_TAG_FLOAT64, b2_one(b, B2_U2F, B2_F64, v), J2_FREE);
        else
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
    uint32_t ask = b2_new_block(b, false), found = b2_new_block(b, false);
    B2V shape = b2_load(b, B2_M64, object, offsetof(JSObject, shape));
    B2V part = b2_two(b, B2_MUL, B2_I32, b2_one(b, B2_LOW, B2_I32, shape), b2_constant(b, 0x9e3779b1u));
    B2V other = b2_is_constant(key) ? b2_constant(b, (uint32_t)b2_value_of(b, key) * 0x2545f491u) : b2_two(b, B2_MUL, B2_I32, b2_one(b, B2_LOW, B2_I32, key), b2_constant(b, 0x2545f491u));
    B2V hash = b2_two(b, B2_SHR, B2_I32, b2_two(b, B2_ADD, B2_I32, part, other), b2_constant(b, T2_LOOKUP_SHIFT));
    B2V rt = b2_address(b, j->rt), mask = b2_load(b, B2_M32, rt, offsetof(JSRuntime, t2_lookup_mask));
    B2V at = b2_one(b, B2_ZEXT, B2_I64, b2_two(b, B2_AND, B2_I32, hash, mask));
    B2V known = b2_two(b, B2_ADD, B2_I64, at, b2_load(b, B2_M64, rt, offsetof(JSRuntime, t2_lookups)));
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, known, offsetof(T2Known, shape)), shape, ask, look);
    b2_begin(b, ask);
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, known, offsetof(T2Known, key)), key, found, look);
    b2_begin(b, found);
    return known;
}

/// What is known of a name that a walk has given, or NULL if the walk has ended or has given another one since.
static const J2Walk *j2_walk_of(const J2 *j, B2V key)
{
    const J2Walk *walk = &j->now->walk;
    return walk->name && walk->name == key && !j->v[walk->record].is_gone && j->v[walk->record].stamp == walk->stamp ? walk : NULL;
}

/// Asks that a text is a name, so that its address stands for it.
static void j2_ask_is_name(J2 *j, B2V text)
{
    B2 *b = &j->b;
    b2_guard(b, B2_I32, B2_EQ, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M32, text, T2_NAME_AT), b2_constant(b, T2_NAME)), b2_constant(b, T2_TEXT_NAME), j2_exit(j));
}

/// The short way for a name out of a walk: an object with the layout of the walk has it. The code goes on there, and behind j2_leave_walk() for every other object. Nobody has
/// asked yet whether the text is a name (j2_name_at).
static uint32_t j2_enter_walk(J2 *j, const J2Walk *walk, B2V object)
{
    B2 *b = &j->b;
    const uint32_t same = b2_new_block(b, false), other = b2_new_block(b, true);
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, object, offsetof(JSObject, shape)), walk->shape, same, other);
    b2_begin(b, same);
#ifdef J2_ASKS
    const J2Val *record = &j->v[walk->record];
    j2_ask_walk(j, object, walk->name, record->payload ? record->payload : b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, walk->record)), walk->at);
#endif
    return other;
}
static void j2_leave_walk(J2 *j, uint32_t other, uint32_t next, B2V name)
{
    b2_jump(&j->b, next);
    b2_begin(&j->b, other);
    j2_ask_is_name(j, name);
}

/// A read of an object that has one of many shapes, or a read whose name only the program knows. The table is asked as the first JIT asks it. If it does not
/// know, C looks where the value lies, and no script runs. An answer that only a script knows leaves.
static J2Val j2_read_any(J2 *j, B2V object, B2V key, int d)
{
    B2 *b = &j->b;
    const J2Walk *walk = j2_walk_of(j, key);
    uint32_t sets[4], count = 3, look = b2_new_block(b, true), next = b2_new_block(b, false), held = b2_new_block(b, false), own = b2_new_block(b, false);
    if (walk) {
        const uint32_t other = j2_enter_walk(j, walk, object);
        sets[count++] = j2_set_later(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), walk->at));
        j2_leave_walk(j, other, next, key);
    }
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
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = j2_phi(j, B2_I64, count, sets), .seen = j2_seen_behind(j, d) };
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
    const J2Walk *walk = j2_walk_of(j, key);
    uint32_t sets[3], count = 2, look = b2_new_block(b, true), next = b2_new_block(b, false);
    if (walk) {
        const uint32_t other = j2_enter_walk(j, walk, object);
        sets[count++] = j2_set_later(j, b2_constant(b, 1));
        j2_leave_walk(j, other, next, key);
    }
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
    return j2_phi(j, B2_I32, count, sets);
}

/// The address of the name that lies at `slot`, or 0 if it is none. A text that a walk has given may be none, as the number of an element is: j2_read_any and j2_has_name ask
/// where they need it.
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
    if (kind == JS_TAG_STRING && !j2_walk_of(j, name))
        j2_ask_is_name(j, name);
    return name;
}

static void j2_is_in(J2 *j, bool turned, bool jumps)
{
    const int key = J2_SLOT(J2_A), object = J2_SLOT(J2_B);
    const bool is_private = ((const uint8_t *)(uintptr_t)J2_P)[-1] == OP_private_in;
    B2V name;
    if (is_private && (J2_STEP >= 2 || j2_want_kind(j, key, JS_TAG_SYMBOL) != JS_TAG_SYMBOL)) {
        j2_general(j);
        return;
    }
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

/// `Object.prototype.hasOwnProperty.call(object, name)`, whatever the function is called in the program.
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
        j2_note_place(j, j2_ic(j)->pc);
        b2_finish(b, (B2Op){ .op = B2_EXIT, .d = j2_exit_thrown(j, J2_X) });
        j2_go_back_to(j, behind);
        b2_begin(b, goes_on);
    }
    J2Fact *fact = j2_fact(j, object, true);
    fact->shape = next;
    fact->atom = JS_ATOM_NULL;
}

/// What the first JIT asks in machine code before it calls C for a write: whether the object has the layout that the place knows at this moment, and then the value
/// goes to its property, or the object takes the step to the new name if it has room. Nothing leaves here, so a place whose layouts change now and then stays
/// quick. The code goes on where none of this holds. `sets` gets what the two ways that are done give to `next`. `name` is 0, or a private
/// name, which has to be the one of the place.
static void j2_write_by_place(J2 *j, const J2Val *object, const J2Val *v, B2V name, uint32_t *sets, uint32_t next)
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
    if (name) {
        const uint32_t named = b2_new_block(b, false);
        b2_branch(b, B2_I64, B2_EQ, name, b2_load(b, B2_M64, way, (int)offsetof(T2IC, key) - (int)offsetof(T2IC, way)), named, other);
        b2_begin(b, named);
    }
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
        j2_write_by_place(j, &object, &v, 0, sets, next);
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

/// Private fields. Asks that a name is the one that the place of the first JIT knows, whose layout holds it at this moment.
static void j2_ask_name(J2 *j, B2V name)
{
    B2 *b = &j->b;
    const T2IC *ic = j2_ic(j);
    uint32_t i = 0;
    while (i < j->place_count && (j->places[i].kind != J2_NAME || j->places[i].atom != ic->atom))
        i++;
    if (i == j->place_count) {
        if (j->place_count >= J2_MOST_PLACES)
            b->failed = true;
        if (!b2_grow(b, (void **)&j->places, &j->place_size, j->place_count + 1, sizeof(J2Place)))
            return;
        j->places[j->place_count] = (J2Place){ .atom = ic->atom, .number = j->place_count, .kind = J2_NAME };
        j->place_count++;
    }
    b2_guard(b, B2_I64, B2_EQ, name, b2_address(b, ic->key), j2_exit(j));
}
static void j2_ask_private(J2 *j, int slot)
{
    const J2Val name = *j2_bring(j, slot);
    j2_ask_name(j, j2_bits_of(j, &name));
}

/// The value of a private field, which lies at `base` + `at`.
static void j2_give_private(J2 *j, B2V base, int32_t at)
{
    const int a = J2_SLOT(J2_A), name = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    J2Val v = j2_read(j, base, at, d);
    if ((J2_X & T2_X_OWNS_A && j->v[a].own == J2_OWNED) || (J2_X & T2_X_OWNS_B && j->v[name].own == J2_OWNED))
        j2_count_value(j, &v, d);
    j2_release_operands(j);
    j2_give(j, d, v);
}

/// Where a private field lies in an object whose layout is not always the same: where the place says at this moment, or else C looks. Leaves if there is none.
static B2V j2_place_of_field(J2 *j, B2V object, int name)
{
    B2 *b = &j->b;
    const J2Val key = *j2_bring(j, name);
    const uint32_t same = b2_new_block(b, false), named = b2_new_block(b, false), look = b2_new_block(b, true), next = b2_new_block(b, false);
    const B2V bits = j2_bits_of(j, &key), ic = b2_address(b, j2_ic(j));
    uint32_t sets[2];
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, object, offsetof(JSObject, shape)), b2_load(b, B2_M64, ic, offsetof(T2IC, way.shape)), same, look);
    b2_begin(b, same);
    b2_branch(b, B2_I64, B2_EQ, bits, b2_load(b, B2_M64, ic, offsetof(T2IC, key)), named, look);
    b2_begin(b, named);
    sets[0] = j2_set_later(j, b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), b2_one(b, B2_ZEXT, B2_I64, b2_load(b, B2_M32, ic, offsetof(T2IC, way.offset)))));
    b2_jump(b, next);
    b2_begin(b, look);
    const B2V args[] = { j2_ctx(j), object, bits, ic };
    const B2V place = b2_call(b, B2_I64, b2_address(b, j2_find_private), 4, args, true);
    b2_guard(b, B2_I64, B2_NE, place, b2_constant(b, 0), j2_exit(j));
    sets[1] = j2_set_later(j, place);
    b2_jump(b, next);
    b2_begin(b, next);
    return j2_phi(j, B2_I64, 2, sets);
}

/// `object.#name`.
static void j2_private_get(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), name = J2_SLOT(J2_B), d = J2_SLOT(J2_D);
    const T2IC *ic = j2_ic(j);
    if (j2_seen_behind(j, d) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (J2_STEP < 1 && ic->way.shape && j2_want_kind(j, a, JS_TAG_OBJECT) == JS_TAG_OBJECT) {
        const B2V object = j2_payload(j, a, JS_TAG_OBJECT);
        j2_ask_private(j, name);
        j2_ask_shape(j, object, ic->way.shape, NULL, ic->atom, ic->way.offset, J2_READS);
        j2_give_private(j, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), ic->way.offset);
        return;
    }
    if (J2_STEP < 2 && j2_want_kind(j, a, JS_TAG_OBJECT) == JS_TAG_OBJECT) {
        j2_give_private(j, j2_place_of_field(j, j2_payload(j, a, JS_TAG_OBJECT), name), 0);
        return;
    }
    j2_bring(j, a);
    j2_bring(j, name);
    j2_settle(j);
    const J2Val object = *j2_bring(j, a), key = *j2_bring(j, name);
    const B2V args[] = { j2_ctx(j), j2_bits_of(j, &object), j2_tag_of(j, &object), j2_bits_of(j, &key), j2_tag_of(j, &key), b2_address(b, ic) };
    j2_give_answer(j, j2_private_get_all, args, 6, d);
}

/// `object.#name = value`, or with `defines` a new field of an object that stays where it is.
static void j2_private_set(J2 *j, bool defines)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), name = J2_SLOT(J2_B), value = J2_SLOT(J2_D);
    T2IC *ic = j2_ic(j);
    JSShape *shape = ic->way.shape, *next = ic->way.next_shape;
    if (J2_STEP >= 2 || j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_general(j);
        return;
    }
    const B2V object = j2_payload(j, a, JS_TAG_OBJECT);
    if (J2_STEP < 1 && shape && defines == (next != NULL) && (!defines || next->prop_count == shape->prop_count + 1)) {
        j2_ask_private(j, name);
        if (defines) {
            j2_ask_steps(j, object, shape, next, ic->atom, true);
            j2_forget_shape(j, shape);
            j2_add_property(j, object, shape, next, value, J2_X & T2_X_OWNS_B ? name : -1);
        } else {
            j2_ask_shape(j, object, shape, NULL, ic->atom, ic->way.offset, J2_WRITES);
            j2_settle(j);
            j2_store_over(j, b2_load(b, B2_M64, object, offsetof(JSObject, prop)), ic->way.offset, value, 0);
        }
        j2_release_operands(j);
        return;
    }
    j2_bring(j, name);
    j2_settle(j);
    j2_part_with(j, value);
    j2_count(j, value);
    const J2Val key = *j2_bring(j, name), v = *j2_bring(j, value), whole = *j2_bring(j, a);
    const B2V args[] = { j2_ctx(j), object, j2_bits_of(j, &key), b2_constant(b, (int64_t)(uintptr_t)ic + defines), j2_bits_of(j, &v), j2_tag_of(j, &v) };
    const uint32_t behind = b2_new_block(b, false);
    uint32_t sets[3];
    j2_write_by_place(j, &whole, &v, args[2], sets, behind);
    j2_ask_frame(j);
    sets[2] = j2_set_later(j, b2_call(b, B2_I32, b2_address(b, j2_private_set_all), 6, args, false));
    b2_jump(b, behind);
    b2_begin(b, behind);
    const B2V done = j2_phi(j, B2_I32, 3, sets);
    j->v[value] = (J2Val){ .is_gone = true };
    j2_effect(j);
    j2_release_operands(j);
    b2_guard(b, B2_I32, B2_GE, done, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
}

/// The mark of a class, lent from the object that has its methods.
static void j2_private_mark(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), d = J2_SLOT(J2_D);
    const T2IC *ic = j2_ic(j);
    if (J2_STEP >= 1 || !ic->way.shape || j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_general(j);
    } else {
        const B2V home = j2_payload(j, a, JS_TAG_OBJECT);
        j2_ask_shape(j, home, ic->way.shape, NULL, JS_ATOM_Private_brand, ic->way.offset, J2_READS);
        const B2V mark = b2_load(b, B2_M64, b2_load(b, B2_M64, home, offsetof(JSObject, prop)), ic->way.offset);
        j2_release_operands(j);
        j2_give(j, d, j2_known(JS_TAG_SYMBOL, mark, J2_LENT));
    }
    j->v[d].own = J2_LENT;
}

/// Whether an object has the private methods of the class of a function. Both stay where they are.
static void j2_private_brand(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), f = J2_SLOT(J2_B);
    const T2IC *ic = j2_ic(j);
    if (J2_STEP >= 1 || !ic->way.shape || !ic->way.shape->is_hashed || j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_want_kind(j, f, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_general(j);
        return;
    }
    const B2V object = j2_payload(j, a, JS_TAG_OBJECT), function = j2_payload(j, f, JS_TAG_OBJECT);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_BYTECODE_FUNCTION), j2_exit(j));
    const B2V home = b2_load(b, B2_M64, function, offsetof(JSObject, u.func.home_object));
    b2_guard(b, B2_I64, B2_NE, home, b2_constant(b, 0), j2_exit(j));
    j2_ask_shape(j, home, ic->way.next_shape, NULL, JS_ATOM_Private_brand, ic->way.offset, J2_READS);
    j2_ask_name(j, b2_load(b, B2_M64, b2_load(b, B2_M64, home, offsetof(JSObject, prop)), ic->way.offset));
    j2_ask_shape(j, object, ic->way.shape, NULL, JS_ATOM_NULL, 0, J2_SHAPE);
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

/// Calls. What was met here says which function it is, and the code asks whether it still is. `back` is 1 for the function that is called, 2 for the one that lies
/// below it if the call goes through `Function.prototype.call` or `apply` (t2_call_op).
static const T2Met *j2_met_at(const J2 *j, uint32_t back)
{
    const uint64_t *before = j->word - back * T2_WORDS;
    if (j->w < back || before[0] != T2O_note_call || (back > 1 && before[T2_WORDS] != T2O_note_call))
        return NULL;
    const T2Met *met = &j->code->mets[before[3] - 1];
    return met->what && met->others * 8 <= met->times ? met : NULL;
}
static const T2Met *j2_met(const J2 *j) { return j2_met_at(j, 1); }

/// Whether a note has met this function of the engine and nothing else.
static bool j2_has_met(const T2Met *met, const void *function) { return met && met->what == &t2_no_script && met->engine == function; }

/// The arguments lie in the frame, where the function that is called reads them. They keep the counts that they have: whoever lends them cannot lose them
/// while the call lasts.
static void j2_place_arguments(J2 *j, int first, int argc, int wanted)
{
    for (int i = 0; i < argc; i++)
        j2_flush(j, first + i, false);
    for (int i = argc; i < wanted; i++) {
        const J2Val none = j2_number(j, JS_TAG_UNDEFINED, 0);
        j2_write(j, B2_FRAME, j2_slot_at(j, first + i), &none);
    }
}

/// What lies behind the call may still have borrowed from what the call is given.
static void j2_part_with_all(J2 *j, int from, int to)
{
    for (int i = from; i < to; i++)
        for (int k = 0; k < j->count - 1; k++)
            if ((k < from || k >= to) && !j->v[k].is_gone && j->v[k].own == J2_LOCAL && j->v[k].lender == i)
                j2_count(j, k);
}


/// Enters the translated function with the bytecode `code`. Gives the two halves of what it returns.
static B2V j2_enter(J2 *j, B2V code, int first, uint64_t argc, B2V this_bits, B2V this_tag, B2V function, B2V *second)
{
    B2 *b = &j->b;
    j2_ask_frame(j);
    B2V entry = b2_load(b, B2_M64, b2_load(b, B2_M64, code, offsetof(JSFunctionBytecode, t2)), offsetof(T2Code, j2_entry));
    B2V argv = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, first) });
    B2V args[] = { argv, b2_constant(b, argc), this_bits, this_tag, function, j2_ctx(j) };
    B2V result = b2_call(b, B2_I64, entry, 6, args, false);
    *second = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
#ifdef J2_TALLY
    B2V asked[] = { j2_sf(j), b2_address(b, j->code), b2_constant(b, j->w), function };
    b2_call(b, B2_I64, b2_address(b, j2_check_frame), 4, asked, false);
#endif
    return result;
}

static void j2_ask_function(J2 *j, B2V function, JSFunctionBytecode *wanted)
{
    B2 *b = &j->b;
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_BYTECODE_FUNCTION), j2_exit(j));
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, function, offsetof(JSObject, u.func.function_bytecode)), b2_address(b, wanted), j2_exit(j));
}

/// Asks that an object is the function that was met here, and gives its bytecode. The place holds that: an address alone would belong to another function as
/// soon as this one is gone.
static B2V j2_ask_callee(J2 *j, B2V function, JSFunctionBytecode *wanted)
{
    B2 *b = &j->b;
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_BYTECODE_FUNCTION), j2_exit(j));
    if (j->place_count >= J2_MOST_PLACES)
        b->failed = true;
    if (!b2_grow(b, (void **)&j->places, &j->place_size, j->place_count + 1, sizeof(J2Place)))
        return 0;
    const uint32_t place = j->place_count++, exit = j2_exit(j);
    j->places[place] = (J2Place){ .function = wanted, .offset = wanted->arg_count, .is_alone = wanted->is_derived_class_constructor, .number = place, .kind = J2_CALLS };
    if (!b->failed) {
        b->exits[exit].place = (void *)(uintptr_t)(place + 1);
        b->exits[exit].asked = function;
        j2_line(j, J2_IS_ASKED, 0, 0, function);
    }
    B2V code = b2_load(b, B2_M64, function, offsetof(JSObject, u.func.function_bytecode));
    b2_guard(b, B2_I64, B2_EQ, code, b2_emit(b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = place * sizeof(J2Place) + offsetof(J2Place, function) }), exit);
    return code;
}

static bool j2_can_enter(const J2 *j, const T2Met *met)
{
    return met && J2_STEP < 1 && t2_is_script(met->what) && j2_can_be_entered(met->what);
}

/// The exception of a call goes on. What the call was given goes first.
static void j2_ask_thrown(J2 *j, B2V tag, const J2Val *temporaries, int count)
{
    B2 *b = &j->b;
    uint32_t thrown = b2_new_block(b, true), next = b2_new_block(b, false);
    b2_branch(b, B2_I64, B2_EQ, tag, b2_constant(b, JS_TAG_EXCEPTION), thrown, next);
    b2_begin(b, thrown);
    for (int i = 0; i < count; i++)
        j2_drop(j, &temporaries[i]);
    b2_finish(b, (B2Op){ .op = B2_EXIT, .d = j2_exit_thrown(j, J2_X) });
    b2_begin(b, next);
}

/// The values that a call was given and that it owns, taken from their places.
static int j2_take_temporaries(J2 *j, int from, int to, J2Val *temporaries)
{
    int count = 0;
    for (int i = from; i < to; i++) {
        if (j->v[i].own == J2_OWNED)
            temporaries[count++] = j->v[i];
        j->v[i] = (J2Val){ .is_gone = true };
    }
    return count;
}

/// A call as the first JIT does it, by a function in C that uses up what lies on the stack. The state is not touched. Gives the two halves of the result.
static B2V j2_call_in_c(J2 *j, bool is_method, B2V *second)
{
    B2 *b = &j->b;
    const int first = J2_SLOT(J2_A), argc = J2_B, from = first - 1 - is_method;
    for (int i = from; i < first + argc; i++) {
        J2Val v = j->v[i];
        const bool is_there = v.home == J2_IN_FRAME;
        j2_count_value(j, &v, i);
        if (!is_there)
            j2_write(j, B2_FRAME, j2_slot_at(j, i), &v);
    }
    j2_ask_frame(j);
    B2V argv = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, first) });
    B2V args[] = { j2_ctx(j), j2_sf(j), argv, b2_constant(b, argc), b2_constant(b, J2_P) };
    B2V failed = b2_call(b, B2_I32, b2_address(b, is_method ? (void *)t2_far_call_method : (void *)t2_far_call), 5, args, false);
    J2State *before = j2_keep(j);
#ifdef J2_TALLY
    B2V asked[] = { j2_sf(j), b2_address(b, j->code), b2_constant(b, j->w), b2_constant(b, 0) };
    b2_call(b, B2_I64, b2_address(b, j2_check_frame), 4, asked, false);
#endif
    for (int i = from; i < first + argc; i++)
        j->v[i] = (J2Val){ .is_gone = true };
    b2_guard(b, B2_I32, B2_EQ, failed, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
    j2_go_back_to(j, before);
    *second = b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, from) + offsetof(JSValue, tag));
    return b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, from));
}

/// `object.method = method.bind(object)`: T2_BIND looks for the object below the call, in the frame. It must not find an older value there.
static void j2_place_below_bind(J2 *j, int from)
{
    const uint64_t *word = j->word + T2_WORDS;
    uint32_t w = j->w + 1;
    for (; w < j->word_count && (word[0] == T2O_note || word[0] == T2O_note_call); w++, word += T2_WORDS)
        continue;
    if (w >= j->word_count || word[0] != T2O_set || (int32_t)(word[1] >> 32) != from * (int)sizeof(JSValue) || from <= j->first_stack)
        return;
    if (!j->v[from - 1].is_gone)
        j2_flush(j, from - 1, false);
    else
        b2_store(&j->b, B2_M64, B2_FRAME, j2_slot_at(j, from - 1) + offsetof(JSValue, tag), b2_constant(&j->b, JS_TAG_UNDEFINED));
}

/// A call of a function that only looks, with two arguments. What is remembered of its answer needs no counts and no frame, so the place asks for that first. The
/// usual call stands on a rare way. All that is borrowed from the heap has its count already, and nobody outside borrows from what goes with the call.
static B2V j2_call_looking(J2 *j, bool is_method, B2V function, const struct J2Known *engine, B2V *second)
{
    B2 *b = &j->b;
    enum { MOST = 4 };
    const int first = J2_SLOT(J2_A), from = first - 1 - is_method, argc = J2_B;
    const uint32_t known = b2_new_block(b, false), unknown = b2_new_block(b, true), next = b2_new_block(b, false);
    const J2Val a = j->v[engine && engine->of_this ? from : first], other = !engine || argc == 2 ? j->v[first + 1] : engine->of_this && argc ? j->v[first] : j2_number(j, JS_TAG_UNDEFINED, 0);
    const B2V args[] = { j2_ctx(j), function, j2_bits_of(j, &a), j2_tag_of(j, &a), j2_bits_of(j, &other), j2_tag_of(j, &other) };
    J2Val temporaries[MOST];
    uint32_t sets[4];
    B2V result = b2_call(b, B2_I64, b2_address(b, engine ? (void *)engine->answer : (void *)j2_front_answer), 6, args, false), tag = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
    b2_branch(b, B2_I64, B2_NE, tag, b2_constant(b, JS_TAG_UNINITIALIZED), known, unknown);
    J2State *before = j2_keep(j);
    if (!before)
        return result;
    b2_begin(b, unknown);
    b2_guard(b, B2_I64, B2_EQ, result, b2_constant(b, 0), j2_exit(j));
    j2_place_arguments(j, first, argc, argc);
    B2V called_tag, called = j2_call_in_c(j, is_method, &called_tag);
    sets[0] = j2_set_later(j, called);
    sets[2] = j2_set_later(j, called_tag);
    b2_jump(b, next);
    j2_go_back_to(j, before);
    b2_begin(b, known);
    const int count = j2_take_temporaries(j, from, first + argc, temporaries);
    j2_effect(j);
    for (int i = 0; i < count; i++)
        j2_drop(j, &temporaries[i]);
    sets[1] = j2_set_later(j, result);
    sets[3] = j2_set_later(j, tag);
    b2_jump(b, next);
    b2_begin(b, next);
    result = j2_phi(j, B2_I64, 2, sets);
    *second = j2_phi(j, B2_I64, 2, sets + 2);
    return result;
}

/// Whether the place has met a function that only looks and gets two arguments.
static bool j2_only_looks(const T2Met *met, int argc)
{
    return met && t2_is_script(met->what) && argc == 2 && ((JSFunctionBytecode *)met->what)->t2 && ((JSFunctionBytecode *)met->what)->t2->only_looks;
}

/// `Math.imul(a, b)` with two numbers.
static bool j2_multiply(J2 *j)
{
    B2 *b = &j->b;
    const int first = J2_SLOT(J2_A);
    if (J2_STEP >= 1 || j2_want_kind(j, first - 1, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_number_of(j, first) == J2_NO_NUMBER || j2_number_of(j, first + 1) == J2_NO_NUMBER)
        return false;
    const B2V function = j2_payload(j, first - 1, JS_TAG_OBJECT);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_C_FUNCTION), j2_exit(j));
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, function, offsetof(JSObject, u.cfunc.c_function)), b2_address(b, js_math_imul), j2_exit(j));
    const B2V l = j2_bits(j, first), v = b2_two(b, B2_MUL, B2_I32, l, j2_bits(j, first + 1));
    j2_let_go_of_call(j, first - 2, first + 2);
    j2_give(j, first - 2, j2_known(JS_TAG_INT, v, J2_FREE));
    return true;
}

/// The short answer that a place can ask for: it has only met this one function of the engine, and has not had to leave since.
static const struct J2Known *j2_known_function(J2 *j, const T2Met *met, int argc, bool is_method)
{
    for (int i = 0; met && met->what == &t2_no_script && J2_STEP < 1 && i < countof(j2_known_functions); i++)
        if (j2_known_functions[i].function == met->engine)
            return j2_known_functions[i].argc == argc && (is_method || !j2_known_functions[i].of_this) ? &j2_known_functions[i] : NULL;
    return NULL;
}

/// Asks that the function that is called is `call` or `apply` of the realm that runs. Through that of another realm the errors of a call would belong to the other one.
static bool j2_ask_through(J2 *j, const void *function)
{
    B2 *b = &j->b;
    const int slot = J2_SLOT(J2_A) - 1;
    if (j2_want_kind(j, slot, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_want_kind(j, slot - 1, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    const B2V through = j2_payload(j, slot, JS_TAG_OBJECT);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M16, through, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_C_FUNCTION), j2_exit(j));
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, through, offsetof(JSObject, u.cfunc.c_function)), b2_address(b, function), j2_exit(j));
    b2_guard(b, B2_I64, B2_EQ, b2_load(b, B2_M64, through, offsetof(JSObject, u.cfunc.realm)), j2_ctx(j), j2_exit(j));
    return true;
}

/// Whether a call goes through `Function.prototype.call` to a function of a script. The code asks for `call` then. Who had to leave here twice too often goes through C, and so does a
/// function that wants more arguments than it is given if the frame has no room for the missing ones: the code would ask in vain.
static bool j2_goes_through(J2 *j, const T2Met *met)
{
    const T2Met *meant = j2_met_at(j, 2);
    if (J2_STEP >= 2 || !j2_has_met(met, js_function_call) || (meant && meant->what == &t2_no_script))
        return false;
    if (meant) {
        const int wanted = ((JSFunctionBytecode *)meant->what)->arg_count;
        if (wanted > J2_B - 1 && (!j2_can_enter(j, meant) || J2_SLOT(J2_A) + 1 + wanted > j->count - 1))
            return false;
    }
    return j2_ask_through(j, js_function_call);
}

/// `function.apply(object, list)` without the engine's own `apply` in between. What j2_apply_list() does not take goes the usual way. Where that is known before, or one look tells it, nothing
/// is asked: a function of the engine, something that never was a list, a list that is too long. Any object can be asked for its number of elements, a wrong one only leads to a longer way.
static bool j2_apply(J2 *j)
{
    B2 *b = &j->b;
    enum { MOST = 4 };
    const int first = J2_SLOT(J2_A), from = first - 2;
    const T2Met *meant = j2_met_at(j, 2);
    J2Val temporaries[MOST];
    uint32_t sets[4];
    if (J2_STEP >= 2 || (meant && meant->what == &t2_no_script))
        return false;
    const int kind = j2_kind_of(j, first + 1);
    if (kind == J2_ANYTHING ? j->v[first + 1].seen && !(j->v[first + 1].seen & J2_KIND(JS_TAG_OBJECT)) : kind != JS_TAG_OBJECT)
        return false;
    if (!j2_ask_through(j, js_function_apply))
        return false;
    const uint32_t applied = b2_new_block(b, false), other = b2_new_block(b, true), next = b2_new_block(b, false);
    const B2V function = j2_payload(j, from, JS_TAG_OBJECT);
    for (int i = from; i < first + 2; i++)
        j2_bring(j, i);
    j2_settle(j);
    j2_part_with_all(j, from, first + 2);
    const J2Val object = j->v[first], list = j->v[first + 1];
    const B2V args[] = { j2_ctx(j), function, j2_bits_of(j, &object), j2_tag_of(j, &object), j2_bits_of(j, &list), j2_tag_of(j, &list) };
    j2_note_position(j);
    j2_ask_frame(j);
    J2State *before = j2_keep(j);
    if (!before)
        return true;
    if (kind == JS_TAG_OBJECT) {
        const uint32_t is_short = b2_new_block(b, false);
        b2_branch(b, B2_I32, B2_LE, b2_load(b, B2_M32, list.payload, offsetof(JSObject, u.array.count)), b2_constant(b, J2_MOST_APPLIED), is_short, other);
        b2_begin(b, is_short);
    }
    B2V result = b2_call(b, B2_I64, b2_address(b, j2_apply_list), 6, args, false), tag = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
    b2_branch(b, B2_I64, B2_NE, tag, b2_constant(b, JS_TAG_UNINITIALIZED), applied, other);
    b2_begin(b, other);
    B2V called_tag, called = j2_call_in_c(j, true, &called_tag);
    sets[0] = j2_set_later(j, called);
    sets[2] = j2_set_later(j, called_tag);
    b2_jump(b, next);
    j2_go_back_to(j, before);
    b2_begin(b, applied);
    const int count = j2_take_temporaries(j, from, first + 2, temporaries);
    j2_effect(j);
    j2_ask_thrown(j, tag, temporaries, count);
    for (int i = 0; i < count; i++)
        j2_drop(j, &temporaries[i]);
    sets[1] = j2_set_later(j, result);
    sets[3] = j2_set_later(j, tag);
    b2_jump(b, next);
    b2_begin(b, next);
    j2_give(j, from, j2_anything(j2_phi(j, B2_I64, 2, sets), j2_phi(j, B2_I64, 2, sets + 2), J2_OWNED));
    return true;
}

/// `Object.keys(value).length`: the operation behind the length if the call at `w` has only met that function of the engine and its list goes nowhere else, or 0.
static uint32_t j2_behind_length(const J2 *j, uint32_t w)
{
    const uint64_t *call = j->t->words + w * T2_WORDS, *length = call + T2_WORDS, *met = call - T2_WORDS;
    const int from = J2_SLOT((int32_t)call[1]) - 2;
    uint32_t at = w + 1;
    if (!w || call[0] != T2O_call_method || (int32_t)(call[1] >> 32) != 1 || from < j->first_stack || met[0] != T2O_note_call || !j2_has_met(&j->code->mets[met[3] - 1], js_object_keys))
        return 0;
    if (at < j->word_count && !j->is_leader[at] && length[0] == T2O_note)
        at++, length += T2_WORDS;
    const bool is_length = at + 1 < j->word_count && !j->is_leader[at] && length[0] == T2O_length && J2_SLOT((int32_t)length[1]) == from && J2_SLOT((int32_t)length[2]) == from && length[2] >> 32 & T2_X_OWNS_A;
    return is_length ? at + 1 : 0;
}

/// `Object.keys(value).length` for a plain object: its layout is asked how many names there are, and nobody makes the list. That way goes on behind the length. For everything else the
/// call and the length follow as always.
static void j2_count_names(J2 *j, uint32_t behind)
{
    B2 *b = &j->b;
    const int first = J2_SLOT(J2_A), from = first - 2;
    if (J2_STEP >= 1 || j2_want_kind(j, first - 1, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return;
    const B2V function = j2_payload(j, first - 1, JS_TAG_OBJECT);
    const J2Val value = *j2_bring(j, first);
    const uint32_t counted = b2_new_block(b, false), other = b2_new_block(b, true);
    const B2V args[] = { j2_ctx(j), function, j2_bits_of(j, &value), j2_tag_of(j, &value) }, count = b2_call(b, B2_I64, b2_address(b, j2_count_listed), 4, args, true);
    const int depth = j->depth;
    J2State *state = j2_keep(j);
    b2_branch(b, B2_I64, B2_GE, count, b2_constant(b, 0), counted, other);
    b2_begin(b, counted);
    j2_let_go_of_call(j, from, first + 1);
    j2_give(j, from, j2_known(JS_TAG_INT, b2_one(b, B2_LOW, B2_I32, count), J2_FREE));
    j2_goto(j, behind);
    j->is_reachable = true;
    j->depth = depth;
    j2_go_back_to(j, state);
    b2_begin(b, other);
}

/// A call. `wanted` is the function that was met here, or NULL. A function that nobody expects is entered directly as well if it has code of the second
/// compiler and does not want more arguments than there are. For everything else there is the way through C.
/// `function.call(object, ...)` goes straight to `function`, if it is one of a script: then everything that it is given lies one place further on. The way through C finds the places as
/// the first JIT has filled them, with `call` among them.
static void j2_call_function(J2 *j, bool is_method)
{
    B2 *b = &j->b;
    enum { MOST = 16 };
    const int first = J2_SLOT(J2_A), argc = J2_B, from = first - 1 - is_method;
    const T2Met *met = j2_met(j);
    const struct J2Known *engine = j2_known_function(j, met, argc, is_method);
    J2Val temporaries[MOST];
    B2V tag, result;
    int function_at = first - 1, handed = first, given = argc;

    if (j2_seen_behind(j, from) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (is_method && argc == 2 && j2_has_met(met, js_math_imul) && j2_multiply(j))
        return;
    if (j2_behind_length(j, j->w))
        j2_count_names(j, j2_behind_length(j, j->w));
    if (is_method && argc == 2 && j2_has_met(met, js_function_call) && j2_has_met(j2_met_at(j, 2), js_object_hasOwnProperty) && j2_has_own(j))
        return;
    if (is_method && argc == 2 && j2_has_met(met, js_function_apply) && j2_apply(j))
        return;
    if (is_method && argc && argc + 2 <= MOST && j2_goes_through(j, met)) {
        met = j2_met_at(j, 2);
        function_at = from, handed = first + 1, given = argc - 1;
    }
    if (is_method && argc == 1)
        j2_place_below_bind(j, from);
    const bool is_known = j2_can_enter(j, met) && handed + ((JSFunctionBytecode *)met->what)->arg_count <= j->count - 1;
    if (argc + 2 > MOST || J2_STEP >= 3 || j2_want_kind(j, function_at, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
        j2_general(j);
        return;
    }
    B2V function = j2_payload(j, function_at, JS_TAG_OBJECT), callee = is_known ? j2_ask_callee(j, function, met->what) : 0;
    for (int i = from; i < first + argc; i++)
        j2_bring(j, i);
    j2_settle(j);
    j2_part_with_all(j, from, first + argc);
    if (is_known) {
        j2_place_arguments(j, handed, given, ((JSFunctionBytecode *)met->what)->arg_count);
        J2Val receiver = handed > first ? j->v[first] : is_method ? j->v[from] : j2_number(j, JS_TAG_UNDEFINED, 0);
        j2_note_position(j);
        B2V bits = j2_bits_of(j, &receiver);
        result = j2_enter(j, callee, handed, given, bits, j2_tag_of(j, &receiver), function, &tag);
        const int count = j2_take_temporaries(j, from, first + argc, temporaries);
        j2_effect(j);
        j2_ask_thrown(j, tag, temporaries, count);
        for (int i = 0; i < count; i++)
            j2_drop(j, &temporaries[i]);
    } else if (engine || (handed == first && j2_only_looks(met, argc))) {
        result = j2_call_looking(j, is_method, function, engine, &tag);
    } else if (met && !t2_is_script(met->what)) {
        result = j2_call_in_c(j, is_method, &tag);
        for (int i = from; i < first + argc; i++)
            j->v[i] = (J2Val){ .is_gone = true };
        j2_effect(j);
    } else {
        uint32_t of_script = b2_new_block(b, false), is_translated = b2_new_block(b, false), has_code = b2_new_block(b, false), direct = b2_new_block(b, false), other = b2_new_block(b, false), next = b2_new_block(b, false), sets[4];
        j2_place_arguments(j, handed, given, given);
        J2Val receiver = handed > first ? j->v[first] : is_method ? j->v[from] : j2_number(j, JS_TAG_UNDEFINED, 0);
        B2V bits = j2_bits_of(j, &receiver);
        b2_branch(b, B2_I32, B2_EQ, b2_load(b, B2_M16, function, offsetof(JSObject, class_id)), b2_constant(b, JS_CLASS_BYTECODE_FUNCTION), of_script, other);
        b2_begin(b, of_script);
        B2V code = b2_load(b, B2_M64, function, offsetof(JSObject, u.func.function_bytecode));
        B2V listing = b2_load(b, B2_M64, code, offsetof(JSFunctionBytecode, t2));
        b2_branch(b, B2_I64, B2_NE, listing, b2_constant(b, 0), is_translated, other);
        b2_begin(b, is_translated);
        b2_branch(b, B2_I64, B2_NE, b2_load(b, B2_M64, listing, offsetof(T2Code, j2)), b2_constant(b, 0), has_code, other);
        b2_begin(b, has_code);
        b2_branch(b, B2_I32, B2_LE, b2_load(b, B2_M16, code, offsetof(JSFunctionBytecode, arg_count)), b2_constant(b, given), direct, other);
        b2_begin(b, direct);
        J2State *before = j2_keep(j);
        j2_note_position(j);
        result = j2_enter(j, code, handed, given, bits, j2_tag_of(j, &receiver), function, &tag);
        const int count = j2_take_temporaries(j, from, first + argc, temporaries);
        j2_effect(j);
        j2_ask_thrown(j, tag, temporaries, count);
        for (int i = 0; i < count; i++)
            j2_drop(j, &temporaries[i]);
        sets[0] = j2_set_later(j, result);
        sets[2] = j2_set_later(j, tag);
        b2_jump(b, next);
        J2State *behind = j2_keep(j);
        if (!before || !behind)
            return;
        j2_go_back_to(j, before);
        b2_begin(b, other);
        result = j2_call_in_c(j, is_method, &tag);
        sets[1] = j2_set_later(j, result);
        sets[3] = j2_set_later(j, tag);
        b2_jump(b, next);
        j2_go_back_to(j, behind);
        b2_begin(b, next);
        result = j2_phi(j, B2_I64, 2, sets);
        tag = j2_phi(j, B2_I64, 2, sets + 2);
    }
    j2_give(j, from, j2_anything(result, tag, J2_OWNED));
}

/// `new` of a class or a function of a script.
static B2_CALLED no_inline JSValue j2_create(JSContext *ctx, JSObject *new_target)
{
    return js_create_from_ctor(ctx, JS_MKPTR(JS_TAG_OBJECT, new_target), JS_CLASS_OBJECT);
}

static void j2_construct(J2 *j)
{
    B2 *b = &j->b;
    enum { MOST = 16 };
    const int first = J2_SLOT(J2_A), argc = J2_B, from = first - 2;
    const T2Met *met = j2_met(j);
    J2Val temporaries[MOST + 1];

    if (j2_seen_behind(j, from) == J2_NEVER) {
        j2_leave_unseen(j);
        return;
    }
    if (argc + 2 > MOST || !j2_can_enter(j, met) || j2_kind_of(j, from) != JS_TAG_OBJECT || first + ((JSFunctionBytecode *)met->what)->arg_count > j->count - 1) {
        j2_general(j);
        return;
    }
    JSFunctionBytecode *wanted = met->what;
    J2Val target = *j2_bring(j, first - 1);
    B2V function = j2_payload(j, from, JS_TAG_OBJECT);
    if (target.payload != function) {
        j2_general(j);
        return;
    }
    const B2V callee = j2_ask_callee(j, function, wanted);
    b2_guard(b, B2_I32, B2_NE, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M8, function, T2_FLAGS_AT), b2_constant(b, J2_IS_CONSTRUCTOR)), b2_constant(b, 0), j2_exit(j));
    j2_settle(j);
    j2_part_with_all(j, from, first + argc);
    j2_place_arguments(j, first, argc, wanted->arg_count);
    j2_flush(j, first - 1, false);
    for (int i = from; i < first + argc; i++)
        if (j->v[i].own == J2_OWNED)
            j2_bring(j, i);
    j2_note_position(j);
    B2V object = 0;
    int count = 0;
    J2Val made = { 0 };
    count = j2_take_temporaries(j, from, first + argc, temporaries);
    j2_effect(j);
    if (!wanted->is_derived_class_constructor) {
        B2V args[] = { j2_ctx(j), function };
        object = b2_call(b, B2_I64, b2_address(b, j2_create), 2, args, false);
        j2_ask_thrown(j, b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 }), temporaries, count);
        made = j2_known(JS_TAG_OBJECT, object, J2_OWNED);
        temporaries[count++] = made;
    }
    B2V tag, result = j2_enter(j, callee, first, argc | J2_IS_NEW, object ? object : b2_constant(b, 0), b2_constant(b, object ? JS_TAG_OBJECT : JS_TAG_UNDEFINED), function, &tag);
    j2_ask_thrown(j, tag, temporaries, count);
    if (object) {
        uint32_t other = b2_new_block(b, true), usual = b2_new_block(b, false), next = b2_new_block(b, false), sets[2];
        b2_branch(b, B2_I64, B2_EQ, tag, b2_constant(b, JS_TAG_OBJECT), other, usual);
        b2_begin(b, other);
        j2_drop(j, &made);
        sets[0] = j2_set_later(j, result);
        b2_jump(b, next);
        b2_begin(b, usual);
        const J2Val nothing = j2_anything(result, tag, J2_OWNED);
        j2_drop(j, &nothing);
        sets[1] = j2_set_later(j, object);
        b2_jump(b, next);
        b2_begin(b, next);
        result = j2_phi(j, B2_I64, 2, sets);
        count--;
    }
    for (int i = 0; i < count; i++)
        j2_drop(j, &temporaries[i]);
    j2_give(j, from, object ? j2_known(JS_TAG_OBJECT, result, J2_OWNED) : j2_anything(result, tag, J2_OWNED));
}

/// The end of the function.
static void j2_return(J2 *j, J2Val v, int from)
{
    B2 *b = &j->b;
    if (v.own == J2_LOCAL && !j->v[v.lender].is_gone && j->v[v.lender].own == J2_OWNED && !j2_is_captured(j, v.lender)) {
        j->v[v.lender] = (J2Val){ .is_gone = true };
        v.own = J2_OWNED;
    } else {
        j2_count_value(j, &v, max_int(from, 0));
    }
    if (from >= 0)
        j->v[from] = (J2Val){ .is_gone = true };
    j2_settle(j);
    if (j->function->var_ref_count) {
        uint32_t close = b2_new_block(b, true), next = b2_new_block(b, false);
        B2V any = 0;
        const int refs_at = j2_slot_at(j, j->count - 1);
        for (int i = 0; i < j->function->var_ref_count; i++) {
            B2V ref = b2_load(b, B2_M64, B2_FRAME, refs_at + i * (int)sizeof(JSVarRef *));
            any = any ? b2_two(b, B2_OR, B2_I64, any, ref) : ref;
        }
        b2_branch(b, B2_I64, B2_NE, any, b2_constant(b, 0), close, next);
        b2_begin(b, close);
        B2V args[] = { b2_address(b, j->rt), j2_sf(j) };
        b2_call(b, B2_I64, b2_address(b, j2_close_refs), 2, args, true);
        b2_jump(b, next);
        b2_begin(b, next);
    }
    for (int i = 0; i < j->count - 1; i++) {
        J2Val gone = j->v[i];
        if (gone.is_gone || (i >= j->first_stack && gone.is_loose))
            continue;
        if (gone.own == J2_OWNED && (gone.tag == J2_ANYTHING || j2_is_ref(gone.tag))) {
            j2_bring_value(j, &gone, i);
            j2_drop(j, &gone);
        }
        j->v[i] = (J2Val){ .is_gone = true };
    }
    if (j->is_framed)
        b2_store(b, B2_M64, b2_address(b, &j->rt->current_stack_frame), 0, b2_load(b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, prev_frame)));
    b2_finish(b, (B2Op){ .op = B2_RET, .a = j2_bits_of(j, &v), .b = j2_tag_of(j, &v) });
    j->is_reachable = false;
}

/// An object or a list out of the values from `from` on, which it takes over. `args` are what the function in C wants behind the realm. `pc` is the place of the birth, which only
/// the rare way writes, where there was no memory for it.
static void j2_born(J2 *j, const uint8_t *pc, const void *function, int from, int count, const B2V *args, int arg_count, int to)
{
    B2 *b = &j->b;
    B2V all[4] = { j2_ctx(j) };
    j2_ask_frame(j);
    for (int i = from; i < from + count; i++)
        j2_part_with(j, i);
    for (int i = from; i < from + count; i++)
        j2_flush(j, i, true);
    for (int i = 0; i < arg_count; i++)
        all[i + 1] = args[i];
    B2V object = b2_call(b, B2_I64, b2_address(b, function), arg_count + 1, all, false), tag = b2_emit(b, (B2Op){ .op = B2_RESULT2, .type = B2_I64 });
    for (int i = from; i < from + count; i++)
        j->v[i] = (J2Val){ .is_gone = true };
    uint32_t thrown = b2_new_block(b, true), next = b2_new_block(b, false);
    b2_branch(b, B2_I64, B2_NE, tag, b2_constant(b, JS_TAG_OBJECT), thrown, next);
    b2_begin(b, thrown);
    j2_note_place(j, pc);
    b2_finish(b, (B2Op){ .op = B2_EXIT, .d = j2_exit_thrown(j, J2_X) });
    b2_begin(b, next);
    j2_give(j, to, j2_known(JS_TAG_OBJECT, object, J2_OWNED));
}

static B2V j2_place_of(J2 *j, int slot) { return b2_emit(&j->b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = B2_FRAME, .d = j2_slot_at(j, slot) }); }

/// Whether nobody has changed how a loop goes through an array.
static void j2_ask_iterator(J2 *j)
{
    B2 *b = &j->b;
    const J2Runtime *known = j->rt->j2;
    b2_guard(b, B2_I32, B2_NE, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M8, j2_ctx(j), known->iterator_at), b2_constant(b, known->iterator_bit)), b2_constant(b, 0), j2_exit(j));
}

/// The start of a loop over a plain list, for which nobody makes an iterator: the list, the number of the first element as the payload of a value that is not
/// there, and the mark of the handler.
static bool j2_begin_list(J2 *j)
{
    const int top = J2_SLOT(J2_A);
    if (J2_STEP >= 1 || j2_want_kind(j, top - 1, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    B2V object = j2_payload(j, top - 1, JS_TAG_OBJECT);
    j2_ask_iterator(j);
    if (!j2_ask_array(j, object))
        return false;
    j2_ask_shape(j, object, j->ctx->array_shape, NULL, JS_ATOM_NULL, 0, J2_SHAPE);
    j2_give(j, top, j2_number(j, JS_TAG_UNINITIALIZED, 0));
    j2_give(j, top + 1, j2_number(j, JS_TAG_CATCH_OFFSET, 0));
    return true;
}

/// The end of such a loop by `break` or `return`, or the end of one that has nothing left.
static bool j2_close_list(J2 *j)
{
    const int top = J2_SLOT(J2_A), record = top - 3;
    if (J2_STEP >= 1)
        return false;
    if (j->v[record].tag == JS_TAG_UNDEFINED && (j->v[record + 1].tag == JS_TAG_UNDEFINED || j->v[record + 1].tag == JS_TAG_UNINITIALIZED)) {
        for (int i = record; i < top; i++)
            j->v[i] = (J2Val){ .is_gone = true };
        return true;
    }
    if (j->v[record + 1].tag != JS_TAG_UNINITIALIZED || j->v[record].tag != JS_TAG_OBJECT)
        return false;
    j2_ask_iterator(j);
    for (int i = record; i < top; i++)
        j2_let_go(j, i);
    return true;
}

/// Values that only change their places.
static bool j2_shuffle(J2 *j)
{
    const int top = J2_SLOT(J2_A);
    const uint8_t *pc = (const uint8_t *)(uintptr_t)J2_P;
    static const int8_t moves[][7] = {
        [OP_perm3 - OP_nip] = { 3, 2, 3, 1 }, [OP_perm4 - OP_nip] = { 4, 2, 4, 3, 1 }, [OP_perm5 - OP_nip] = { 5, 2, 5, 4, 3, 1 },
        [OP_rot3l - OP_nip] = { 3, 2, 1, 3 }, [OP_rot3r - OP_nip] = { 3, 1, 3, 2 }, [OP_rot4l - OP_nip] = { 4, 3, 2, 1, 4 }, [OP_rot5l - OP_nip] = { 5, 4, 3, 2, 1, 5 },
        [OP_swap - OP_nip] = { 2, 1, 2 }, [OP_swap2 - OP_nip] = { 4, 2, 1, 4, 3 },
    };
    int op = *pc, count;
    J2Val old[5];
    switch (op) {
    case OP_nip: j2_let_go(j, top - 2); count = 1; break;
    case OP_nip1: j2_let_go(j, top - 3); count = 2; break;
    case OP_insert2: count = 2; break;
    case OP_insert3: count = 3; break;
    case OP_insert4: count = 4; break;
    case OP_dup1: case OP_dup2: case OP_dup3: {
        int copies = op - OP_dup1 + 1;
        if (op == OP_dup1)
            return false;
        for (int i = 0; i < copies; i++)
            j2_give(j, top + i, j2_copy(j, top - copies + i));
        return true;
    }
    default:
        if (op < OP_nip || op - OP_nip >= countof(moves) || !(count = moves[op - OP_nip][0]))
            return false;
        break;
    }
    bool inserts = op == OP_insert2 || op == OP_insert3 || op == OP_insert4;
    for (int i = 0; i < count; i++)
        old[i] = *j2_bring(j, top - count + i);
    for (int i = top - count - 1; i <= top; i++)
        if (i >= 0)
            j2_part_with(j, i);
    for (int i = 0; i < count; i++)
        old[i] = j->v[top - count + i];
    for (int i = 0; i < count; i++)
        j->v[top - count + i] = (J2Val){ .is_gone = true };
    if (op == OP_nip || op == OP_nip1) {
        for (int i = 0; i < count; i++)
            j2_give(j, top - count - 1 + i, old[i]);
        j->v[top - 1] = (J2Val){ .is_gone = true };
        return true;
    }
    if (inserts) {
        for (int i = 0; i < count; i++)
            j2_give(j, top - count + 1 + i, old[i]);
        j2_give(j, top - count, j2_copy(j, top));
        return true;
    }
    for (int i = 0; i < count; i++)
        j2_give(j, top - count + i, old[count - moves[op - OP_nip][1 + i]]);
    return true;
}

/// The next name of `for (name in object)`. While the object has the layout with which the walk began, that is the next name of the layout, and it is still there. C does the
/// rest: another kind of walk, or an object that has changed. The listing asks right behind this whether the walk has ended, and that way leaves from here.
static bool j2_next_name(J2 *j)
{
    B2 *b = &j->b;
    const int top = J2_SLOT(J2_A), record = top - 1;
    const uint64_t *behind = j->word + T2_WORDS;
    uint32_t at = j->w + 1;
    if (at < j->word_count && !j->is_leader[at] && behind[0] == T2O_note)
        at++, behind += T2_WORDS;
    if (at >= j->word_count || j->is_leader[at] || behind[0] != T2O_jtrue || J2_SLOT((int32_t)behind[1]) != top + 1)
        return false;
    const uint32_t to = at + (int32_t)behind[2] / (8 * T2_WORDS);
    if (j2_is_back(j, to) || j->v[record].is_gone || J2_STEP >= 1 || j2_want_kind(j, record, JS_TAG_OBJECT) != JS_TAG_OBJECT)
        return false;
    j->v[record].is_walk = true;
    j2_settle(j);
    j2_flush(j, record, true);
    j2_ask_frame(j);
    const uint32_t asks = b2_new_block(b, false), quick = b2_new_block(b, false), more = b2_new_block(b, false), slow = b2_new_block(b, true), named = b2_new_block(b, true), next = b2_new_block(b, false), ends = b2_new_block(b, false);
    uint32_t names[2], shapes[2], places[2];
    const B2V it = b2_load(b, B2_M64, j2_payload(j, record, JS_TAG_OBJECT), offsetof(JSObject, u.for_in_iterator));
    const B2V walked = b2_load(b, B2_M64, it, offsetof(JSForInIterator, walked)), object = b2_load(b, B2_M64, it, offsetof(JSForInIterator, obj));
    b2_branch(b, B2_I64, B2_NE, walked, b2_constant(b, 0), asks, slow);
    b2_begin(b, asks);
    b2_branch(b, B2_I64, B2_EQ, b2_load(b, B2_M64, object, offsetof(JSObject, shape)), walked, quick, slow);
    b2_begin(b, quick);
    const B2V index = b2_load(b, B2_M32, it, offsetof(JSForInIterator, idx));
    b2_branch(b, B2_I32, B2_ULT, index, b2_load(b, B2_M32, it, offsetof(JSForInIterator, count)), more, ends);
    b2_begin(b, more);
    const B2V wide = b2_one(b, B2_ZEXT, B2_I64, index);
    const B2V property = b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, it, offsetof(JSForInIterator, names)), b2_two(b, B2_SHL, B2_I64, wide, b2_constant(b, 3)));
    const B2V atom = b2_one(b, B2_ZEXT, B2_I64, b2_load(b, B2_M32, property, offsetof(JSShapeProperty, atom)));
    const B2V atoms = b2_load(b, B2_M64, b2_address(b, j->rt), offsetof(JSRuntime, atom_array));
    const B2V text = b2_load(b, B2_M64, b2_two(b, B2_ADD, B2_I64, atoms, b2_two(b, B2_SHL, B2_I64, atom, b2_constant(b, 3))), 0);
    b2_store(b, B2_M32, it, offsetof(JSForInIterator, idx), b2_two(b, B2_ADD, B2_I32, index, b2_constant(b, 1)));
    j2_grow_count(j, text);
    names[0] = j2_set_later(j, text);
    shapes[0] = j2_set_later(j, walked);
    places[0] = j2_set_later(j, b2_two(b, B2_SHL, B2_I64, wide, b2_constant(b, 4)));
    b2_jump(b, next);
    b2_begin(b, slow);
    const B2V args[] = { j2_ctx(j), j2_sf(j), j2_place_of(j, top), b2_constant(b, J2_P) };
    const B2V failed = b2_call(b, B2_I32, b2_address(b, j2_for_in_next), 4, args, false);
    b2_guard(b, B2_I32, B2_EQ, failed, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
    b2_branch(b, B2_I32, B2_NE, b2_load(b, B2_M32, B2_FRAME, j2_slot_at(j, top + 1)), b2_constant(b, 0), ends, named);
    b2_begin(b, named);
    names[1] = j2_set_later(j, b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, top)));
    shapes[1] = j2_set_later(j, b2_constant(b, 0));
    places[1] = j2_set_later(j, b2_constant(b, 0));
    b2_jump(b, next);
    j2_effect(j);
    const int depth = j->depth;
    J2State *state = j2_keep(j);
    b2_begin(b, ends);
    j2_give(j, top, j2_number(j, JS_TAG_UNDEFINED, 0));
    j2_goto(j, to);
    j->is_reachable = true;
    j->depth = depth;
    j2_go_back_to(j, state);
    b2_begin(b, next);
    const B2V name = j2_phi(j, B2_I64, 2, names), shape = j2_phi(j, B2_I64, 2, shapes), place = j2_phi(j, B2_I64, 2, places);
    j2_give(j, top, j2_known(JS_TAG_STRING, name, J2_OWNED));
    j2_give(j, top + 1, j2_number(j, JS_TAG_BOOL, 0));
    j->now->walk = (J2Walk){ .name = name, .shape = shape, .at = place, .record = record, .stamp = j->v[record].stamp };
    return true;
}
static_assert(sizeof(JSShapeProperty) == 8 && sizeof(JSProperty) == 16 && sizeof(JSString *) == 8, "the steps of a walk");

static bool j2_helper(J2 *j)
{
    B2 *b = &j->b;
    const int top = J2_SLOT(J2_A);
    const uint8_t *pc = (const uint8_t *)(uintptr_t)J2_P;
    switch (J2_B) {
#ifndef NDEBUG
    case T2H_is_still_lent: case T2H_is_empty: case T2H_is_mark: case T2H_left: return true;
#endif
    case T2H_shuffle: return j2_shuffle(j);
    case T2H_for_in_next: return j2_next_name(j);
    case T2H_for_of_start: return *pc == OP_for_of_start && j2_begin_list(j);
    case T2H_iterator_close: return j2_close_list(j);
    case T2H_array_from: {
        const int count = get_u16(pc + 1);
        const B2V args[] = { j2_place_of(j, top - count), b2_constant(b, count) };
        j2_born(j, pc + 3, j2_list_of, top - count, count, args, 2, top - count);
        return true;
    }
    case T2H_check_ctor:
        b2_guard(b, B2_I64, B2_NE, b2_load(b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, t2_new_target) + offsetof(JSValue, tag)), b2_constant(b, JS_TAG_UNDEFINED), j2_exit(j));
        return true;
    case T2H_unary: case T2H_post: {
        const bool is_post = J2_B == T2H_post;
        int kind = j2_number_of(j, top - 1);
        if (kind == J2_NO_NUMBER)
            return false;
        J2Val result;
        const bool is_whole = j2_bring(j, top - 1)->tag == JS_TAG_INT && J2_STEP < 1;
        const B2V number = *pc == OP_not ? j2_bits(j, top - 1) : is_whole ? j2_payload(j, top - 1, JS_TAG_INT) : j2_fraction(j, top - 1);
        switch (*pc) {
        case OP_plus: return true;
        case OP_inc: case OP_post_inc: case OP_dec: case OP_post_dec: {
            const bool grows = *pc == OP_inc || *pc == OP_post_inc;
            if (is_whole) {
                result = j2_known(JS_TAG_INT, b2_emit(b, (B2Op){ .op = grows ? B2_ADDO : B2_SUBO, .type = B2_I32, .a = number, .b = b2_constant(b, 1), .d = j2_exit(j) }), J2_FREE);
            } else {
                union { double d; int64_t i; } one = { .d = 1 };
                result = j2_known(JS_TAG_FLOAT64, b2_two(b, grows ? B2_FADD : B2_FSUB, B2_F64, number, b2_constant(b, one.i)), J2_FREE);
            }
            break;
        }
        case OP_neg:
            if (is_whole) {
                b2_guard(b, B2_I32, B2_NE, b2_two(b, B2_AND, B2_I32, number, b2_constant(b, INT32_MAX)), b2_constant(b, 0), j2_exit(j));
                result = j2_known(JS_TAG_INT, b2_one(b, B2_NEG, B2_I32, number), J2_FREE);
            } else {
                result = j2_known(JS_TAG_FLOAT64, b2_one(b, B2_FNEG, B2_F64, number), J2_FREE);
            }
            break;
        case OP_not:
            result = j2_known(JS_TAG_INT, b2_one(b, B2_NOT, B2_I32, number), J2_FREE);
            break;
        default: return false;
        }
        j2_give(j, is_post ? top : top - 1, result);
        return true;
    }
    case T2H_check_object: return j2_kind_of(j, top - 1) == JS_TAG_OBJECT;
    case T2H_to_object: return j2_kind_of(j, top - 1) == JS_TAG_OBJECT;
    case T2H_to_propkey: {
        int kind = j2_kind_of(j, top - 1);
        return *pc == OP_to_propkey && (kind == JS_TAG_INT || kind == JS_TAG_STRING || kind == JS_TAG_SYMBOL);
    }
    default: return false;
    }
}

/// The next element of a loop over an array that nobody has made an iterator for: the record on the stack holds the array, and the number of the
/// element as the payload of a value that is not there.
static void j2_next_of_list(J2 *j, int turned)
{
    B2 *b = &j->b;
    const int top = J2_SLOT(J2_A), record = top + J2_B;
    J2Val *list = &j->v[record], *place = &j->v[record + 1];
    if (J2_STEP >= 1 || list->is_gone || place->is_gone) {
        j2_general(j);
        return;
    }
    if (list->tag == J2_ANYTHING)
        list->seen = J2_KIND(JS_TAG_OBJECT);
    if (place->tag == J2_ANYTHING)
        place->seen = J2_KIND(JS_TAG_UNINITIALIZED);
    if (j2_kind_of(j, record) != JS_TAG_OBJECT || j2_kind_of(j, record + 1) != JS_TAG_UNINITIALIZED) {
        j2_general(j);
        return;
    }
    B2V object = j2_payload(j, record, JS_TAG_OBJECT), index = j2_payload(j, record + 1, JS_TAG_UNINITIALIZED);
    if (!j2_ask_array(j, object)) {
        j2_general(j);
        return;
    }
    B2V count = b2_load(b, B2_M32, object, offsetof(JSObject, u.array.count));
    uint32_t more = b2_new_block(b, false), last = b2_new_block(b, true);
    b2_guard(b, B2_I32, B2_EQ, j2_length_of_list(j, object, j2_exit(j)), count, j2_exit(j));
    J2State *before = j2_keep(j);
    b2_branch(b, B2_I32, B2_ULT, index, count, more, last);
    b2_begin(b, more);
    B2V values = b2_load(b, B2_M64, object, offsetof(JSObject, u.array.u.values));
    B2V at = b2_two(b, B2_ADD, B2_I64, values, b2_two(b, B2_SHL, B2_I64, b2_one(b, B2_ZEXT, B2_I64, index), b2_constant(b, 4)));
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = at };
    j2_bring_value(j, &v, top);
    v.home = J2_NO_HOME;
    j2_give(j, record + 1, j2_known(JS_TAG_UNINITIALIZED, b2_two(b, B2_ADD, B2_I32, index, b2_constant(b, 1)), J2_FREE));
    j2_give(j, top, v);
    const uint32_t done_at = turned ? j->w + 1 : j2_target(j), more_at = turned ? j2_target(j) : j->w + 1;
    j2_goto(j, more_at);
    j->is_reachable = true;
    j2_go_back_to(j, before);
    b2_begin(b, last);
    j2_let_go(j, record);
    j2_give(j, record, j2_number(j, JS_TAG_UNDEFINED, 0));
    j2_give(j, record + 1, j2_number(j, JS_TAG_UNDEFINED, 0));
    j2_give(j, top, j2_number(j, JS_TAG_UNDEFINED, 0));
    j2_goto(j, done_at);
}

/// The end of a `finally`: goes to where it was entered from.
static void j2_return_from_finally(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A);
    uint32_t last = UINT32_MAX;
    for (uint32_t i = 0; i < j->return_count; i++)
        if (j->returns[i][0] == j->w)
            last = i;
    if (last == UINT32_MAX || j->v[a].is_gone || j2_kind_of(j, a) != JS_TAG_INT) {
        j2_leave(j);
        return;
    }
    const B2V position = j2_payload(j, a, JS_TAG_INT);
    j2_let_go(j, a);
    for (uint32_t i = 0; i < last; i++) {
        if (j->returns[i][0] != j->w)
            continue;
        if (!b2_is_constant(position))
            j2_goto_if(j, B2_I32, B2_EQ, position, b2_constant(b, j->returns[i][2]), j->returns[i][1]);
        else if (b2_value_of(b, position) == j->returns[i][2])
            last = i;
    }
    j2_goto(j, j->returns[last][1]);
}

/// `[a, b] = list`: the next element and whether there was none, for a plain list that has one more.
static void j2_next_of_pattern(J2 *j)
{
    B2 *b = &j->b;
    const int top = J2_SLOT(J2_A), record = top + J2_B;
    if (J2_STEP >= 1 || j->v[record].is_gone || j->v[record + 1].is_gone || (j->v[record + 1].tag != J2_ANYTHING && j->v[record + 1].tag != JS_TAG_UNINITIALIZED)
        || j2_want_kind(j, record, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_want_kind(j, record + 1, JS_TAG_UNINITIALIZED) != JS_TAG_UNINITIALIZED) {
        j2_general(j);
        return;
    }
    B2V object = j2_payload(j, record, JS_TAG_OBJECT), index = j2_payload(j, record + 1, JS_TAG_UNINITIALIZED);
    if (!j2_ask_array(j, object)) {
        j2_general(j);
        return;
    }
    B2V count = b2_load(b, B2_M32, object, offsetof(JSObject, u.array.count));
    b2_guard(b, B2_I32, B2_EQ, j2_length_of_list(j, object, j2_exit(j)), count, j2_exit(j));
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = j2_element_at(j, object, index) };
    j2_bring_value(j, &v, top);
    v.home = J2_NO_HOME;
    j2_give(j, record + 1, j2_known(JS_TAG_UNINITIALIZED, b2_two(b, B2_ADD, B2_I32, index, b2_constant(b, 1)), J2_FREE));
    j2_give(j, top, v);
    j2_give(j, top + 1, j2_number(j, JS_TAG_BOOL, 0));
}

/// The next turn of `map` or `reduce` with its callback inside: what lies on the stack below is the list (-5), what there is so far (-3, or for `map` -4), the
/// number of the turn (-2) and how many there are (-1). The callback has no function object, which whoever walks the stack sees by its place in the frame.
static void j2_next_turn(J2 *j, bool reduces)
{
    B2 *b = &j->b;
    const int at = J2_SLOT(J2_A);
    if (J2_STEP >= 1 || j2_want_kind(j, at - 5, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_want_kind(j, at - 2, JS_TAG_INT) != JS_TAG_INT || j2_want_kind(j, at - 1, JS_TAG_INT) != JS_TAG_INT) {
        j2_general(j);
        return;
    }
    B2V list = j2_payload(j, at - 5, JS_TAG_OBJECT), turn = j2_payload(j, at - 2, JS_TAG_INT), turns = j2_payload(j, at - 1, JS_TAG_INT);
    j2_goto_if(j, B2_I32, B2_GE, turn, turns, j2_target(j));
    J2Val v = { .tag = J2_ANYTHING, .own = J2_HEAP, .home = J2_HERE, .base = j2_element_at(j, list, turn) };
    j2_bring_value(j, &v, at);
    v.home = J2_NO_HOME;
    if (reduces) {
        J2Val so_far = *j2_bring(j, at - 3);
        j2_part_with(j, at - 3);
        j->v[at - 3] = (J2Val){ .is_gone = true };
        j2_give(j, at + 2, v);
        j2_give(j, at + 1, so_far);
        j2_give(j, at - 3, j2_number(j, JS_TAG_UNDEFINED, 0));
    } else {
        j2_give(j, at + 1, v);
    }
    j2_give(j, at, j2_number(j, JS_TAG_UNDEFINED, 0));
    j2_flush(j, at, false);
    j2_give(j, at - 2, j2_known(JS_TAG_INT, b2_two(b, B2_ADD, B2_I32, turn, b2_constant(b, 1)), J2_FREE));
}

/// What the callback of `map` gave goes behind the other answers.
static void j2_append_turn(J2 *j)
{
    B2 *b = &j->b;
    const int at = J2_SLOT(J2_A), value = at - 1;
    if (J2_STEP >= 1 || j->v[value].is_gone || j2_want_kind(j, at - 4, JS_TAG_OBJECT) != JS_TAG_OBJECT || j2_want_kind(j, at - 3, JS_TAG_INT) != JS_TAG_INT) {
        j2_general(j);
        return;
    }
    B2V list = j2_payload(j, at - 4, JS_TAG_OBJECT), index = b2_two(b, B2_SUB, B2_I32, j2_payload(j, at - 3, JS_TAG_INT), b2_constant(b, 1));
    if (!j2_ask_array(j, list)) {
        j2_general(j);
        return;
    }
    const uint32_t exit = j2_exit(j);
    const int usual = T2_IS_EXTENSIBLE | T2_IS_FAST;
    b2_guard(b, B2_I32, B2_EQ, b2_two(b, B2_AND, B2_I32, b2_load(b, B2_M16, list, T2_FLAGS_AT), b2_constant(b, usual)), b2_constant(b, usual), exit);
    b2_guard(b, B2_I32, B2_EQ, b2_load(b, B2_M32, list, offsetof(JSObject, u.array.count)), index, j2_exit(j));
    b2_guard(b, B2_I32, B2_UGT, b2_load(b, B2_M32, list, offsetof(JSObject, u.array.u1.size)), index, j2_exit(j));
    b2_guard(b, B2_I32, B2_UGT, j2_length_of_list(j, list, j2_exit(j)), index, j2_exit(j));
    j2_part_with(j, value);
    j2_count(j, value);
    const J2Val v = *j2_bring(j, value);
    B2V place = b2_two(b, B2_ADD, B2_I64, b2_load(b, B2_M64, list, offsetof(JSObject, u.array.u.values)), b2_two(b, B2_SHL, B2_I64, b2_one(b, B2_ZEXT, B2_I64, index), b2_constant(b, 4)));
    j2_write(j, place, 0, &v);
    b2_store(b, B2_M32, list, offsetof(JSObject, u.array.count), b2_two(b, B2_ADD, B2_I32, index, b2_constant(b, 1)));
    j->v[value] = (J2Val){ .is_gone = true };
}

static void j2_move(J2 *j, int from, int to)
{
    J2Val v = j->v[from];
    if (from == to)
        return;
    j->v[from] = (J2Val){ .is_gone = true };
    if (!j2_is_loaded(&v)) {
        j->v[from] = v;
        v = *j2_bring(j, from);
        j->v[from] = (J2Val){ .is_gone = true };
    }
    if (v.own == J2_LOCAL && v.lender == to)
        v.own = J2_OWNED;
    j2_give(j, to, v);
    for (int i = 0; i < j->count - 1; i++)
        if (!j->v[i].is_gone && j->v[i].own == J2_LOCAL && j->v[i].lender == from)
            j->v[i].lender = to;
}

/// `variable = value`, where the variable may hold something.
static void j2_assign(J2 *j, int to, J2Val v)
{
    if (v.own == J2_HEAP || (v.own == J2_LOCAL && v.lender == to))
        j2_count_value(j, &v, to);
    if (j2_is_captured(j, to)) {
        j2_settle(j);
        j2_count_value(j, &v, to);
        J2Val old = { .tag = J2_ANYTHING, .own = J2_OWNED, .home = J2_IN_FRAME };
        j2_bring_value(j, &old, to);
        j2_give(j, to, v);
        j2_drop(j, &old);
        return;
    }
    j2_let_go(j, to);
    j2_give(j, to, v);
}

static void j2_loop(J2 *j)
{
    B2 *b = &j->b;
    uint32_t asks = b2_new_block(b, true), next = b2_new_block(b, false);
    for (int i = 0; i < j->count - 1; i++)
        if (!j->v[i].is_gone && j->v[i].own == J2_HEAP)
            j2_count(j, i);
    b2_finish(b, (B2Op){ .op = B2_BRDEC, .a = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = j2_ctx(j), .d = offsetof(JSContext, interrupt_counter) }), .b = 0, .c = asks, .d = next });
    b2_begin(b, asks);
    B2V args[] = { j2_ctx(j) };
    b2_store(b, B2_M64, B2_FRAME, j->frame_at + offsetof(JSStackFrame, cur_pc), b2_constant(b, J2_P));
    B2V stops = b2_call(b, B2_I32, b2_address(b, j2_poll), 1, args, true);
    b2_guard(b, B2_I32, B2_EQ, stops, b2_constant(b, 0), j2_exit_thrown(j, J2_X));
    b2_jump(b, next);
    b2_begin(b, next);
    j2_goto(j, j2_target(j));
}

static void j2_close_variable(J2 *j)
{
    B2 *b = &j->b;
    j2_settle(j);
    uint32_t close = b2_new_block(b, false), next = b2_new_block(b, false);
    B2V ref = b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, j->count - 1) + J2_D);
    b2_branch(b, B2_I64, B2_NE, ref, b2_constant(b, 0), close, next);
    b2_begin(b, close);
    B2V args[] = { j2_ctx(j), j2_sf(j), b2_emit(b, (B2Op){ .op = B2_WHERE, .type = B2_I64, .d = j2_this_step(j) * sizeof(j->steps[0]) }) };
    b2_call(b, B2_I32, b2_address(b, j2_step), 3, args, false);
    b2_jump(b, next);
    b2_begin(b, next);
}

static void j2_note_of(J2 *j)
{
    const int a = J2_SLOT(J2_A);
    J2Val *v = &j->v[a];
    const uint32_t seen = j->code->notes[J2_P - 1];
    if (v->is_gone || v->tag != J2_ANYTHING || !seen || j2_is_captured(j, a))
        return;
    v->seen = seen;
    assert(J2_P <= UINT16_MAX);
    v->note = J2_P;
}

/// One operation of the listing. The function of a merged call goes to its place in the frame when the call begins: whoever walks the stack reads its name there.
static void j2_operation(J2 *j)
{
    B2 *b = &j->b;
    const int a = J2_SLOT(J2_A), d = J2_SLOT(J2_D);
    switch (j->word[0]) {
    case T2O_count: case T2O_note_call: break;
    case T2O_note: j2_note_of(j); break;
    case T2O_dup: j2_give(j, d, j2_copy(j, a)); break;
    case T2O_move: j2_move(j, a, d); break;
    case T2O_int: j2_give(j, d, j2_number(j, JS_TAG_INT, J2_A)); break;
    case T2O_imm: j2_give(j, d, j2_number(j, J2_B, J2_A)); break;
    case T2O_undefined: j2_give(j, d, j2_number(j, JS_TAG_UNDEFINED, 0)); break;
    case T2O_null: j2_give(j, d, j2_number(j, JS_TAG_NULL, 0)); break;
    case T2O_no: j2_give(j, d, j2_number(j, JS_TAG_BOOL, 0)); break;
    case T2O_yes: j2_give(j, d, j2_number(j, JS_TAG_BOOL, 1)); break;
    case T2O_constant: {
        const JSValue *value = (const JSValue *)(uintptr_t)J2_P;
        j2_give(j, d, j2_known(T2_TAG(*value), j2_is_ref(T2_TAG(*value)) ? b2_address(b, value->u.ptr) : b2_constant(b, j2_type_of(T2_TAG(*value)) == B2_I32 ? (int64_t)(uint32_t)T2_INT(*value) : (int64_t)value->u.uint64), J2_FOREVER));
        break;
    }
    case T2O_string: j2_give(j, d, j2_known(JS_TAG_STRING, b2_address(b, (void *)(uintptr_t)J2_P), J2_FOREVER)); break;
    case T2O_free: j2_let_go(j, a); break;
    case T2O_put: {
        J2Val v = *j2_bring(j, a);
        if (j2_is_captured(j, d)) {
            j2_part_with(j, a);
            j->v[a] = (J2Val){ .is_gone = true };
            j2_assign(j, d, v);
        } else {
            if (v.own == J2_HEAP)
                j2_count(j, a);
            j2_let_go(j, d);
            j2_move(j, a, d);
        }
        break;
    }
    case T2O_put_dup: j2_assign(j, d, j2_copy(j, a)); break;
    case T2O_put_imm: j2_assign(j, d, j2_number(j, J2_B, J2_A)); break;
    case T2O_check: {
        if (j2_is_captured(j, a)) {
            b2_guard(b, B2_I64, B2_NE, b2_load(b, B2_M64, B2_FRAME, j2_slot_at(j, a) + offsetof(JSValue, tag)), b2_constant(b, JS_TAG_UNINITIALIZED), j2_exit(j));
            break;
        }
        J2Val *v = &j->v[a];
        if (v->tag == JS_TAG_UNINITIALIZED)
            j2_leave(j);
        else if (v->tag == J2_ANYTHING)
            b2_guard(b, B2_I64, B2_NE, j2_bring(j, a)->kind, b2_constant(b, JS_TAG_UNINITIALIZED), j2_exit(j));
        break;
    }
    case T2O_ref: j2_ref(j, false, false, false); break;
    case T2O_ref_lend: j2_ref(j, false, false, true); break;
    case T2O_ref_check: j2_ref(j, true, false, false); break;
    case T2O_ref_of: j2_ref(j, false, true, false); break;
    case T2O_ref_of_lend: j2_ref(j, false, true, true); break;
    case T2O_ref_of_check: j2_ref(j, true, true, false); break;
    case T2O_ref_put: j2_ref_put(j, false); break;
    case T2O_ref_put_check: j2_ref_put(j, true); break;
    case T2O_home_of: {
        if (j2_want_kind(j, a, JS_TAG_OBJECT) != JS_TAG_OBJECT) {
            j2_leave(j);
            break;
        }
        B2V home = b2_load(b, B2_M64, j2_payload(j, a, JS_TAG_OBJECT), offsetof(JSObject, u.func.home_object));
        b2_guard(b, B2_I64, B2_NE, home, b2_constant(b, 0), j2_exit(j));
        j2_give(j, d, j2_known(JS_TAG_OBJECT, home, J2_HEAP));
        break;
    }
    case T2O_turn: {
        if (j2_want_kind(j, J2_SLOT(J2_B), JS_TAG_INT) != JS_TAG_INT) {
            j2_leave(j);
            break;
        }
        j2_give(j, d, j2_known(JS_TAG_INT, b2_two(b, B2_SUB, B2_I32, j2_payload(j, J2_SLOT(J2_B), JS_TAG_INT), b2_constant(b, 1)), J2_FREE));
        break;
    }
#define J2_NUMBERS(name, opcode) case T2O_##name##_ss: j2_arithmetic(j, opcode, false); break; case T2O_##name##_si: j2_arithmetic(j, opcode, true); break
    J2_NUMBERS(add, OP_add); J2_NUMBERS(sub, OP_sub); J2_NUMBERS(mul, OP_mul); J2_NUMBERS(div, OP_div); J2_NUMBERS(mod, OP_mod);
#undef J2_NUMBERS
#define J2_BITWISE(name, op) case T2O_##name##_ss: j2_bitwise(j, op, false); break; case T2O_##name##_si: j2_bitwise(j, op, true); break
    J2_BITWISE(and, B2_AND); J2_BITWISE(or, B2_OR); J2_BITWISE(xor, B2_XOR); J2_BITWISE(shl, B2_SHL); J2_BITWISE(sar, B2_SAR); J2_BITWISE(shr, B2_SHR);
#undef J2_BITWISE
#define J2_COMPARED(name, cc, strict) \
    case T2O_j##name##_ss: j2_compare(j, cc, strict, false, true, false); break; \
    case T2O_jn##name##_ss: j2_compare(j, cc, strict, true, true, false); break; \
    case T2O_j##name##_si: j2_compare(j, cc, strict, false, true, true); break; \
    case T2O_jn##name##_si: j2_compare(j, cc, strict, true, true, true); break; \
    case T2O_##name##_ss: j2_compare(j, cc, strict, false, false, false); break
    J2_COMPARED(lt, B2_LT, false); J2_COMPARED(lte, B2_LE, false); J2_COMPARED(gt, B2_GT, false); J2_COMPARED(gte, B2_GE, false);
    J2_COMPARED(eq, B2_EQ, false); J2_COMPARED(seq, B2_EQ, true);
#undef J2_COMPARED
    case T2O_jand_si: case T2O_jnand_si: {
        B2V l = j2_bits(j, a);
        if (l)
            j2_say(j, B2_I32, B2_NE, b2_two(b, B2_AND, B2_I32, l, b2_constant(b, (uint32_t)J2_B)), b2_constant(b, 0), j->word[0] == T2O_jnand_si, true);
        else
            j2_general(j);
        break;
    }
#define J2_TESTED(name, ...) \
    case T2O_j##name: { const bool turned = false, jumps = true; __VA_ARGS__; break; } \
    case T2O_jn##name: { const bool turned = true, jumps = true; __VA_ARGS__; break; } \
    case T2O_is_##name: { const bool turned = false, jumps = false; __VA_ARGS__; break; } \
    case T2O_isnt_##name: { const bool turned = true, jumps = false; __VA_ARGS__; break; }
    J2_TESTED(true, j2_truth_of(j, turned, jumps))
    J2_TESTED(nullish, j2_is_tag(j, 0, true, turned, jumps))
    J2_TESTED(tag, j2_is_tag(j, J2_B, false, turned, jumps))
    J2_TESTED(text, j2_is_text(j, turned, jumps))
    J2_TESTED(type, j2_is_of_type(j, turned, jumps))
#undef J2_TESTED
    case T2O_not_bool: {
        if (j2_want_kind(j, a, JS_TAG_BOOL) != JS_TAG_BOOL) {
            j2_leave(j);
            break;
        }
        const B2V v = j2_payload(j, a, JS_TAG_BOOL);
        if (a >= j->first_stack)
            j->v[a] = (J2Val){ .is_gone = true };
        j2_give(j, d, j2_known(JS_TAG_BOOL, b2_two(b, B2_XOR, B2_I32, v, b2_constant(b, 1)), J2_FREE));
        break;
    }
    case T2O_goto: j2_goto(j, j2_target(j)); break;
    case T2O_loop: j2_loop(j); break;
    case T2O_jncode: {
        if (J2_STEP >= 1 || j2_kind_of(j, a) != JS_TAG_OBJECT) {
            if (j->v[a].tag == J2_ANYTHING)
                j->v[a].seen = J2_KIND(JS_TAG_OBJECT);
            if (J2_STEP >= 1 || j2_kind_of(j, a) != JS_TAG_OBJECT) {
                j2_goto(j, j2_target(j));
                break;
            }
        }
        j2_ask_function(j, j2_payload(j, a, JS_TAG_OBJECT), (JSFunctionBytecode *)(uintptr_t)J2_P);
        j2_flush(j, a, false);
        break;
    }
    case T2O_get: j2_get(j, false); break;
    case T2O_get_free: j2_get(j, true); break;
    case T2O_length: j2_length(j); break;
    case T2O_get_var: j2_get_var(j); break;
    case T2O_element: j2_element(j); break;
    case T2O_ref_element: j2_ref_element(j, false, false); break;
    case T2O_jref_element_null: j2_ref_element(j, true, false); break;
    case T2O_jnref_element_null: j2_ref_element(j, true, true); break;
    case T2O_set: j2_set(j, false); break;
    case T2O_define: j2_set(j, true); break;
    case T2O_set_element: j2_set_element(j); break;
    case T2O_private_get: j2_private_get(j); break;
    case T2O_private_set: j2_private_set(j, false); break;
    case T2O_private_define: j2_private_set(j, true); break;
    case T2O_private_brand: j2_private_brand(j); break;
    case T2O_private_mark: j2_private_mark(j); break;
    case T2O_call: j2_call_function(j, false); break;
    case T2O_call_method: j2_call_function(j, true); break;
    case T2O_construct: j2_construct(j); break;
    case T2O_for_of_next: j2_next_of_pattern(j); break;
    case T2O_jnext_map: j2_next_turn(j, false); break;
    case T2O_jnext_reduce: j2_next_turn(j, true); break;
    case T2O_append_turn: j2_append_turn(j); break;
    case T2O_jdone: j2_next_of_list(j, false); break;
    case T2O_jndone: j2_next_of_list(j, true); break;
    case T2O_return: j2_return(j, *j2_bring(j, a), a); break;
    case T2O_return_dup: j2_return(j, j2_copy(j, a), -1); break;
    case T2O_return_imm: j2_return(j, j2_number(j, J2_B, J2_A), -1); break;
    case T2O_return_undefined: j2_return(j, j2_number(j, JS_TAG_UNDEFINED, 0), -1); break;
    case T2O_suspend: case T2O_leave: case T2O_raise: j2_leave(j); break;
    case T2O_ret: j2_return_from_finally(j); break;
    case T2O_catch: j2_give(j, d, j2_number(j, JS_TAG_CATCH_OFFSET, J2_A)); break;
    case T2O_this: j2_give(j, d, j2_copy(j, j2_this(j))); break;
    case T2O_close_loc: j2_close_variable(j); break;
    case T2O_in: j2_is_in(j, false, false); break;
    case T2O_jin: j2_is_in(j, false, true); break;
    case T2O_jnin: j2_is_in(j, true, true); break;
    case T2O_instanceof: j2_is_instance(j, false, false); break;
    case T2O_jinstanceof: j2_is_instance(j, false, true); break;
    case T2O_jninstanceof: j2_is_instance(j, true, true); break;
    case T2O_has_own: if (!j2_has_own(j)) j2_general(j); break;
    case T2O_prototype_of: if (!j2_prototype(j)) j2_general(j); break;
    case T2O_new_object: j2_born(j, (const uint8_t *)(uintptr_t)J2_P, j2_new_object, 0, 0, NULL, 0, d); break;
    case T2O_object_from: {
        T2IC *ic = j2_ic(j);
        if (!ic->way.shape || ic->way.shape->proto != JS_VALUE_GET_OBJ(j->ctx->class_proto[JS_CLASS_OBJECT]) || J2_STEP >= 1) {
            j2_general(j);
            break;
        }
        uint32_t place = j2_new_place(j, ic->way.shape, NULL, JS_ATOM_NULL, J2_P - 1, J2_OBJECT);
        B2V shape = b2_emit(b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = place * sizeof(J2Place) + offsetof(J2Place, shape) });
        uint32_t exit = j2_exit(j);
        if (!b->failed)
            b->exits[exit].place = (void *)(uintptr_t)(place + 1), b->exits[exit].asked = b2_constant(b, 0);
        b2_guard(b, B2_I64, B2_NE, shape, b2_constant(b, 0), exit);
        const B2V args[] = { b2_address(b, ic->way.shape), j2_place_of(j, a) };
        j2_born(j, ic->pc, j2_object_of, a, ic->way.offset, args, 2, d);
        break;
    }
    case T2O_increment: {
        if (j->v[a].tag == J2_ANYTHING && !j->v[a].seen && J2_STEP < 1)
            j2_want_kind(j, a, JS_TAG_INT);
        int kind = j2_is_captured(j, a) ? J2_NO_NUMBER : j2_number_of(j, a);
        if (kind == J2_NO_NUMBER) {
            j2_general(j);
            break;
        }
        J2Val v = *j2_bring(j, a);
        if (v.tag == JS_TAG_INT && J2_STEP < 1) {
            v = j2_known(JS_TAG_INT, b2_emit(b, (B2Op){ .op = B2_ADDO, .type = B2_I32, .a = j2_payload_of(j, &v, JS_TAG_INT), .b = b2_constant(b, (uint32_t)J2_B), .d = j2_exit(j) }), J2_FREE);
        } else {
            union { double d; int64_t i; } step = { .d = J2_B };
            v = j2_known(JS_TAG_FLOAT64, b2_two(b, B2_FADD, B2_F64, j2_fraction(j, a), b2_constant(b, step.i)), J2_FREE);
        }
        j2_give(j, a, v);
        break;
    }
    case T2O_helper:
        if (!j2_helper(j))
            j2_general(j);
        break;
    default: j2_general(j); break;
    }
}
