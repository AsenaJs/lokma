/// Goes through the listing of a function, from its first operation to its last, and says in simple operations what each of them does with the kinds of
/// value that have been seen there. Where a loop begins it takes for granted that the loop changes nothing, and begins from the start again with what it
/// has learned when that turns out wrong.
#include "values.h"

#define J2_A ((int32_t)j->word[1])
#define J2_B ((int32_t)(j->word[1] >> 32))
#define J2_D ((int32_t)j->word[2])
#define J2_X ((uint32_t)(j->word[2] >> 32))
#define J2_P (j->word[3])
#define J2_SLOT(offset) ((offset) / (int)sizeof(JSValue))
/// Which of its ways the operation takes (J2Past). Most have two: a short one that trusts what was seen, and the one through C.
#define J2_STEP (j2_steps_of(j->code)[j->w])

static T2IC *j2_ic(const J2 *j) { return &j->code->ics[J2_P - 1]; }

/// The kinds that the note right behind an operation has seen. 0 if there is no note there or if it stays empty although the operation has had its turn, J2_NEVER if
/// nothing has ever come by.
#define J2_NEVER (1u << 10)
static uint32_t j2_seen_behind(const J2 *j, int slot)
{
    const uint64_t *next = j->word + T2_WORDS;
    if (j->w + 1 >= j->word_count || next[0] != T2O_note || (int32_t)next[1] != slot * (int)sizeof(JSValue))
        return 0;
    uint32_t seen = j->code->notes[next[3] - 1];
    return seen ? seen : J2_STEP ? 0 : J2_NEVER;
}


/// This way was never taken. The first JIT takes it, and the note behind the operation learns what comes out.
static void j2_leave_unseen(J2 *j)
{
    const uint32_t exit = j->b.exit_count;
    j2_leave(j);
    if (j->b.failed)
        return;
    j->b.exits[exit].note = j->word[T2_WORDS + 3];
    j->b.exits[exit].noted = J2_IS_BEHIND;
}

/// States and edges.
static J2State *j2_keep(J2 *j)
{
    J2State *state = j2_take(j, sizeof(J2State) + j->count * sizeof(J2Val));
    if (state) {
        memcpy(state->facts, j->now->facts, sizeof(state->facts));
        state->walk = j->now->walk;
        memcpy(state->v, j->v, j->count * sizeof(J2Val));
    }
    return state;
}
static void j2_restore(J2 *j, const J2State *state)
{
    memcpy(j->now->facts, state->facts, sizeof(state->facts));
    j->now->walk = state->walk;
    memcpy(j->v, state->v, j->count * sizeof(J2Val));
}
/// The same for a state that nobody asks again. There is one for each edge and for many operations, with all places, so none may stay longer than it has to.
static void j2_go_back_to(J2 *j, J2State *state)
{
    if (!state)
        return;
    j2_restore(j, state);
    j2_give_back(j, state);
}

static bool j2_is_back(const J2 *j, uint32_t to) { return j->loops[to] && j->loops[to]->state; }
static void j2_turn(J2 *j, uint32_t to);

/// A block for the way to the operation `to`. What has to happen on it is written when all ways are known; the way back of a loop is written at once. If nobody was
/// known to come to the start of a loop when it had its turn, because the ways into it have never been taken, and now one leads there from a second entrance, the
/// function stays with the first JIT.
static uint32_t j2_edge(J2 *j, uint32_t to)
{
    uint32_t block = b2_new_block(&j->b, false);
    if (j->is_passed[to])
        j->b.failed = true;
    J2State *state = j2_keep(j);
    if (!state)
        return block;
    state->block = block;
    state->next = j->edges[to];
    j->edges[to] = state;
    return block;
}

/// A place above the new depth of the stack. The listing has let go of all that lay there, but for what never had a count: it knows from the beginning of the
/// function that a variable is still empty and says nothing. The code of a loop begins in the middle and does not know, so it asks.
static void j2_leave_behind(J2 *j, int i)
{
    const J2Val *v = &j->v[i];
    if (!v->is_gone && v->own == J2_OWNED && !v->is_loose && j2_may_count(v)) {
        if (j->round) {
            j2_let_go(j, i);
        } else if (!j->b.failed) {
#ifndef NDEBUG
            char name[128], file[256];
            fprintf(stderr, "\njit2: %s:%d of %s, operation %u, %s, leaves something at place %d of %d, tag %d own %d home %d\n", JS_AtomGetStrRT(j->rt, name, sizeof(name), j->function->func_name), j->function->line_num, JS_AtomGetStrRT(j->rt, file, sizeof(file), j->function->filename), j->w, t2_names[j->word[0]], i, j->first_stack, v->tag, v->own, v->home);
            abort();
#endif
            j2_give_up(j);
        }
    }
    j->v[i] = (J2Val){ .is_gone = true };
}

static void j2_limit(J2 *j, int depth)
{
    for (int i = j->first_stack + depth; i < j->count - 1; i++)
        j2_leave_behind(j, i);
    j->depth = depth;
}

/// The end of a block that goes on at `to`.
static void j2_goto(J2 *j, uint32_t to)
{
    if (j2_is_back(j, to))
        j2_turn(j, to);
    else
        b2_jump(&j->b, j2_edge(j, to));
    j->is_reachable = false;
}

/// The end of a block that goes to `to` if the condition holds, and else to the next operation.
static void j2_goto_if(J2 *j, int type, int cc, B2V a, B2V b_, uint32_t to)
{
    B2 *b = &j->b;
    uint32_t next = b2_new_block(b, false);
    if (j2_is_back(j, to)) {
        uint32_t back = b2_new_block(b, false);
        const int depth = j->depth;
        J2State *state = j2_keep(j);
        b2_branch(b, type, cc, a, b_, back, next);
        b2_begin(b, back);
        j2_goto(j, to);
        j->is_reachable = true;
        j->depth = depth;
        j2_go_back_to(j, state);
    } else {
        b2_branch(b, type, cc, a, b_, j2_edge(j, to), next);
    }
    b2_begin(b, next);
}

static uint32_t j2_target(const J2 *j) { return j->w + J2_D / (8 * T2_WORDS); }

/// A question whose answer is known already.
static void j2_answer(J2 *j, bool answer)
{
    if (answer)
        j2_goto(j, j2_target(j));
}

static bool j2_same_value(const J2Val *a, const J2Val *b)
{
    return a->payload == b->payload && a->kind == b->kind && a->tag == b->tag;
}
/// Whether a value has this name here, so that it has its value on the way that leads here.
static bool j2_is_named(const J2Val *v, B2V payload, B2V kind)
{
    return b2_is_constant(payload) || (v->payload == payload && v->kind == kind) || (v->root == payload && v->root_kind == kind);
}
static bool j2_same_home(const J2Val *a, const J2Val *b)
{
    return a->home == b->home && (a->home == J2_IN_FRAME || (a->home == J2_IN_ARGS && a->at == b->at));
}

/// Whether the value of a place is what the operation that this way leads to begins with (`was`): at the end of a turn, and where ways meet. All of the two values is
/// compared but for what this function names, so a field that comes later is compared until somebody says here that it may differ:
///
/// - `seen`, `note` and `is_walk` are only hints. `lender`, `base` and `at` say nothing unless the value is borrowed, or lies there.
/// - A number has no count, whoever holds it, and neither has what can only be a number, `null` or a truth value (J2_FREE with an unknown kind).
/// - The loop may know less than this turn: whether somebody has looked into a place, and of which kind a value is.
/// - A value in registers needs no home. What `was` does not have in registers is read from the home, or this way gives it to a phi (`is_given`).
/// - A name that `was` uses has to be one of the value here as well, or nobody has filled its register on this way. `before` is the same value where the way began:
///   what has been asked since then gave it a new name, and the old ones still hold.
/// - It may be another value if `was` says that it does not know which one comes (`is_open`).
static bool j2_is_as(const J2Val *was, const J2Val *is, const J2Val *before, bool is_given, bool is_open)
{
    J2Val v = *is;

    if (was->is_gone)
        return v.is_gone || v.is_loose;
    v.seen = was->seen;
    v.note = was->note;
    v.is_walk = was->is_walk;
    if (!j2_may_count(&v) || v.own == J2_FREE)
        v.own = was->own, v.lender = was->lender;
    if (v.own != J2_LOCAL && was->own != J2_LOCAL)
        v.lender = was->lender;
    if (v.home != J2_HERE && was->home != J2_HERE)
        v.base = was->base;
    if (was->home == J2_IN_FRAME || was->home == J2_NO_HOME)
        v.at = was->at;
    v.is_loose |= was->is_loose;
    if (was->tag == J2_ANYTHING)
        v.tag = J2_ANYTHING;
    if (was->home == J2_NO_HOME)
        v.home = J2_NO_HOME;
    if (is_given || j2_is_named(is, was->payload, was->kind) || j2_is_named(before, was->payload, was->kind))
        v.payload = was->payload, v.kind = was->kind;
    if (!was->root || j2_is_named(is, was->root, was->root_kind) || j2_is_named(before, was->root, was->root_kind))
        v.root = was->root, v.root_kind = was->root_kind;
    if (is_open)
        v.stamp = was->stamp;
    return !memcmp(&v, was, sizeof(v));
}

/// What a place can be where two ways meet.
static J2Val j2_meet(J2 *j, const J2Val *a, const J2Val *b)
{
    J2Val v = *a;
    if (a->is_gone || b->is_gone)
        return (J2Val){ .is_gone = true };
    if (a->tag != b->tag) {
        bool is_fraction = (a->tag == JS_TAG_INT || a->tag == JS_TAG_FLOAT64) && (b->tag == JS_TAG_INT || b->tag == JS_TAG_FLOAT64);
        v.tag = is_fraction ? JS_TAG_FLOAT64 : J2_ANYTHING;
        uint32_t left = a->tag == J2_ANYTHING ? a->seen : J2_KIND(a->tag), right = b->tag == J2_ANYTHING ? b->seen : J2_KIND(b->tag);
        v.seen = left && right ? left | right : 0;
        v.note = a->tag == J2_ANYTHING ? a->note : b->note;
    } else if (a->tag == J2_ANYTHING) {
        v.seen = a->seen && b->seen ? a->seen | b->seen : 0;
    }
    v.root = v.root_kind = 0;
    if (a->root && j2_is_named(b, a->root, a->root_kind))
        v.root = a->root, v.root_kind = a->root_kind;
    else if (b->root && j2_is_named(a, b->root, b->root_kind))
        v.root = b->root, v.root_kind = b->root_kind;
    if (!j2_same_value(a, b) || v.tag != a->tag)
        v.payload = v.kind = 0;
    if (!j2_same_home(a, b) || (v.tag != a->tag && v.tag != J2_ANYTHING))
        v.home = J2_NO_HOME;
    if (a->own != b->own || (a->own == J2_LOCAL && a->lender != b->lender)) {
        if ((a->own == J2_FREE && b->own == J2_FOREVER) || (a->own == J2_FOREVER && b->own == J2_FREE))
            v.own = J2_FOREVER;
        else if (a->own == J2_LENT || b->own == J2_LENT)
            v.own = J2_LENT;
        else
            v.own = J2_OWNED;
    }
    v.is_loose = a->is_loose || b->is_loose;
    v.is_walk = a->is_walk && b->is_walk;
    if (a->stamp != b->stamp)
        v.stamp = ++j->stamp;
    return v;
}

/// A whole number where a loop or another way has one with a fraction. What lies in the frame is still the whole one.
static void j2_make_fraction(J2 *j, int slot)
{
    J2Val *v = &j->v[slot];
    if (v->tag != JS_TAG_INT)
        return;
    v->payload = j2_fraction(j, slot);
    v->tag = JS_TAG_FLOAT64;
    v->home = J2_NO_HOME;
}

/// Makes the value of a place what the place where the ways meet wants, on one of the ways.
static void j2_conform(J2 *j, int slot, const J2Val *wanted)
{
    J2Val *v = &j->v[slot];
    if (wanted->is_gone) {
        if (!v->is_gone && !v->is_loose)
            j2_let_go(j, slot);
        return;
    }
    if (wanted->tag != J2_ANYTHING && v->tag == J2_ANYTHING)
        j2_kind_of(j, slot);
    if (wanted->tag == JS_TAG_FLOAT64)
        j2_make_fraction(j, slot);
    if (wanted->own == J2_OWNED)
        j2_count(j, slot);
    if (wanted->home == J2_IN_FRAME)
        j2_flush(j, slot, false);
    if (wanted->home == J2_NO_HOME)
        j2_bring(j, slot);
}

/// The values that a phi takes from this way: the payload, and the tag if nobody knows the kind.
static void j2_set_phis(J2 *j, int slot, const J2Val *wanted, uint32_t *sets, int *count)
{
    const J2Val *v = &j->v[slot];
    if (wanted->is_gone || wanted->payload || wanted->home != J2_NO_HOME)
        return;
    if (wanted->tag == J2_ANYTHING) {
        sets[(*count)++] = j2_set_later(j, v->tag == J2_ANYTHING ? v->payload : j2_bits_of(j, v));
        sets[(*count)++] = j2_set_later(j, j2_tag_of(j, v));
    } else if (j2_has_payload(wanted->tag)) {
        sets[(*count)++] = j2_set_later(j, v->payload);
    }
}

/// All operations in front of the moves, so that these stand side by side.
static void j2_prepare_bits(J2 *j, const J2Val *wanted, J2Val *ready)
{
    for (int i = 0; i < j->count; i++) {
        ready[i] = j->v[i];
        if (!wanted[i].is_gone && !wanted[i].payload && wanted[i].home == J2_NO_HOME && wanted[i].tag == J2_ANYTHING && j->v[i].tag != J2_ANYTHING) {
            ready[i].payload = j2_bits_of(j, &j->v[i]);
            ready[i].kind = j2_tag_of(j, &j->v[i]);
            ready[i].tag = J2_ANYTHING;
        }
    }
}

/// The stack is at least as deep as the last place that holds something. Where a new instruction begins the listing says it exactly.
static void j2_find_depth(J2 *j)
{
    int depth = j->count - 1;
    while (depth > j->first_stack && j->v[depth - 1].is_gone)
        depth--;
    j->depth = depth - j->first_stack;
}

/// Whether what was known of an object at the start of a loop is still known here. Only what the start does not use may differ, everything else is compared.
static bool j2_keeps_fact(const J2 *j, J2Fact was, bool asks_shape, bool asks_array)
{
    if (!asks_shape || !was.shape)
        was.shape = NULL, was.atom = JS_ATOM_NULL;
    was.is_array &= asks_array;
    if (!was.shape && !was.is_array)
        return true;
    for (int i = 0; i < J2_FACTS; i++) {
        J2Fact now = j->now->facts[i];
        if (!was.shape)
            now.shape = NULL;
        if (!was.atom)
            now.atom = JS_ATOM_NULL;
        if (!was.is_array)
            now.is_array = false;
        if (!memcmp(&now, &was, sizeof(now)))
            return true;
    }
    return false;
}

static bool j2_keeps_facts(const J2 *j, const J2State *start, bool asks_shape, bool asks_array)
{
    for (int i = 0; i < J2_FACTS; i++)
        if (!j2_keeps_fact(j, start->facts[i], asks_shape, asks_array))
            return false;
    return true;
}

/// All ways that lead to the operation `w` are known, but for the way back of a loop. Makes one state of them.
static void j2_arrive(J2 *j)
{
    B2 *b = &j->b;
    J2State *edges = NULL, *next;
    J2Loop *loop = j->loops[j->w];
    int count = 0, depth = j->levels[j->w];

    for (J2State *edge = j->edges[j->w]; edge; edge = next) {
        next = edge->next;
        edge->next = edges;
        edges = edge;
        count++;
    }
    if (!count || b->failed) {
        j->is_reachable = false;
        return;
    }
    j->is_reachable = true;
    j2_restore(j, edges);
    if (depth == 0xffff) {
        assert(count == 1 && !loop);
        j2_find_depth(j);
        depth = j->depth;
    }
    j->depth = depth;
    if (count == 1 && !loop) {
        b2_begin(b, edges->block);
        j2_limit(j, depth);
        j2_give_back(j, edges);
        return;
    }
    J2State *met = j2_take(j, sizeof(J2State) + j->count * sizeof(J2Val));
    J2Val *ready = j2_take(j, j->count * sizeof(J2Val));
    if (!met || !ready)
        return;
    memcpy(met->facts, edges->facts, sizeof(met->facts));
    met->walk = edges->walk;
    memcpy(met->v, edges->v, j->count * sizeof(J2Val));
    for (J2State *edge = edges->next; edge; edge = edge->next) {
        for (int i = 0; i < j->count; i++)
            met->v[i] = j2_meet(j, &met->v[i], &edge->v[i]);
        if (memcmp(&met->walk, &edge->walk, sizeof(met->walk)))
            met->walk = (J2Walk){ 0 };
        for (int i = 0; i < J2_FACTS; i++) {
            J2Fact *fact = &met->facts[i];
            bool keeps_shape = false, keeps_name = false, keeps_array = false;
            for (int k = 0; k < J2_FACTS; k++)
                if (edge->facts[k].object == fact->object) {
                    keeps_shape |= edge->facts[k].shape == fact->shape;
                    keeps_name |= edge->facts[k].atom == fact->atom;
                    keeps_array |= edge->facts[k].is_array;
                }
            if (!keeps_shape)
                fact->shape = NULL;
            if (!keeps_name)
                fact->atom = JS_ATOM_NULL;
            fact->is_array &= keeps_array;
        }
    }
    for (int i = 0; i < j->count; i++) {
        J2Val *v = &met->v[i];
        J2Header *known = loop ? &loop->places[i] : NULL;
        if (i >= j->first_stack + depth && i < j->count - 1)
            v->is_gone = true;
        if (v->is_gone)
            continue;
        if (v->own == J2_LOCAL && !v->is_gone && (met->v[v->lender].is_gone || met->v[v->lender].own != J2_OWNED))
            v->own = J2_OWNED;
        if (!loop)
            continue;
        if (v->own == J2_HEAP || (known->owned && v->own != J2_FREE) || (known->owned && known->in_frame))
            v->own = J2_OWNED;
        if (v->own == J2_LOCAL && (known->changes || known->owned))
            v->own = J2_OWNED;
        if (known->is_fraction && v->tag == JS_TAG_INT) {
            v->tag = JS_TAG_FLOAT64;
            v->payload = 0;
            v->home = J2_NO_HOME;
        }
        if (known->loses_home)
            v->home = J2_NO_HOME;
        if (known->changes || known->in_frame || known->is_fraction || known->is_written)
            v->stamp = ++j->stamp;
        v->is_loose |= known->is_loose;
        if (known->loses_names && !b2_is_constant(v->payload))
            v->payload = v->kind = 0;
        if (known->loses_kind && v->tag != J2_ANYTHING) {
            v->tag = J2_ANYTHING;
            v->seen = 0;
            v->payload = v->kind = 0;
        }
        if (known->changes) {
            const int tag = v->tag == J2_ANYTHING && !known->loses_kind ? j2_single_kind(v->seen) : v->tag;
            if (tag != v->tag && tag != J2_ANYTHING && j2_has_payload(tag)) {
                v->tag = known->is_fraction && tag == JS_TAG_INT ? JS_TAG_FLOAT64 : tag;
                v->own = !j2_is_ref(tag) ? J2_FREE : known->owned ? J2_OWNED : v->own;
            }
            v->payload = v->kind = 0;
            v->home = J2_NO_HOME;
        }
        if (known->in_frame || (v->tag == J2_ANYTHING && known->changes)) {
            v->payload = v->kind = 0;
            v->home = J2_IN_FRAME;
            if (known->owned && (v->tag == J2_ANYTHING || j2_is_ref(v->tag)))
                v->own = J2_OWNED;
        }
        if (known->owned && j2_may_count(v))
            v->own = J2_OWNED;
        if (!v->payload || known->loses_names || known->loses_root)
            v->root = v->root_kind = 0;
    }
    for (int i = 0; i < j->count; i++)
        if (!met->v[i].is_gone && met->v[i].own == J2_LOCAL && (met->v[met->v[i].lender].is_gone || met->v[met->v[i].lender].own != J2_OWNED))
            met->v[i].own = J2_OWNED;
    uint32_t block = b2_new_block(b, false), *sets = j2_take(j, sizeof(uint32_t) * (count * 2 * j->count + 1));
    int each = 0;
    if (!sets)
        return;
    int number = 0;
    for (J2State *edge = edges; edge; edge = edge->next, number++) {
        int set_count = 0;
        b2_begin(b, edge->block);
        j2_restore(j, edge);
        for (int i = j->first_stack + depth; i < j->count - 1; i++)
            j2_leave_behind(j, i);
        for (int i = 0; i < j->count; i++)
            if (!met->v[i].is_gone && met->v[i].tag != J2_ANYTHING && j->v[i].tag == J2_ANYTHING)
                j2_kind_of(j, i);
        for (int i = 0; i < j->count; i++)
            if (!met->v[i].is_gone && met->v[i].own == J2_OWNED)
                j2_count(j, i);
        for (int i = 0; i < j->count; i++) {
            const J2Header *known = loop ? &loop->places[i] : NULL;
            if (i < j->first_stack + depth || i == j->count - 1)
                j2_conform(j, i, &met->v[i]);
            if (known && known->wants_loaded && !known->loses_names && !known->in_frame && !known->changes && !met->v[i].is_gone && met->v[i].home != J2_NO_HOME && !j2_is_captured(j, i)) {
                if (count == 1) {
                    j2_kind_of(j, i);
                    met->v[i] = *j2_bring(j, i);
                    if (known->loses_root)
                        met->v[i].root = met->v[i].root_kind = 0;
                }
            }
        }
        for (int i = 0; i < j->count && !b->failed; i++) {
            if (met->v[i].is_gone || j2_is_as(&met->v[i], &j->v[i], &edge->v[i], !met->v[i].payload, true))
                continue;
#ifndef NDEBUG
            const J2Val *was = &met->v[i], *v = &j->v[i];
            fprintf(stderr, "jit2: at operation %u, place %d, ways meet with tag %d own %d home %d payload %d root %d loose %d, and one brings %d %d %d %d %d %d\n", j->w, i, was->tag, was->own, was->home, (int)was->payload, (int)was->root, was->is_loose, v->tag, v->own,
                v->home, (int)v->payload, (int)v->root, v->is_loose);
            abort();
#endif
            j2_give_up(j);
        }
        if (count > 1 && !b->failed && !j2_keeps_facts(j, met, true, true)) {
            assert(false);
            j2_give_up(j);
        }
        j2_prepare_bits(j, met->v, ready);
        J2Val *whole = j->v;
        j->v = ready;
        for (int i = 0; i < j->count; i++)
            j2_set_phis(j, i, &met->v[i], sets + number * 2 * j->count, &set_count);
        j->v = whole;
        each = set_count;
        if (count == 1)
            memcpy(met->facts, j->now->facts, sizeof(met->facts));
        b2_jump(b, block);
    }
    b2_begin(b, block);
    j2_restore(j, met);
    int at = 0;
    for (int i = 0; i < j->count && !b->failed; i++) {
        J2Val *v = &j->v[i];
        if (v->is_gone || v->payload || v->home != J2_NO_HOME)
            continue;
        int parts = v->tag == J2_ANYTHING ? 2 : j2_has_payload(v->tag);
        for (int part = 0; part < parts; part++, at++) {
            B2V phi = b2_emit(b, (B2Op){ .op = B2_PHI, .type = part ? B2_I64 : j2_type_of(v->tag) });
            for (int k = 0; k < count && !b->failed; k++)
                b->ops[sets[k * 2 * j->count + at]].a = phi;
            if (part)
                v->kind = phi;
            else
                v->payload = phi;
        }
    }
    assert(b->failed || at == each);
    for (J2State *edge = edges; edge; edge = next) {
        next = edge->next;
        j2_give_back(j, edge);
    }
    j2_give_back(j, sets);
    j2_give_back(j, ready);
    j2_give_back(j, met);
    if (loop) {
        j->now->walk = (J2Walk){ 0 };
        for (int i = 0; i < J2_FACTS; i++) {
            if (loop->loses_shapes)
                j->now->facts[i].shape = NULL, j->now->facts[i].atom = JS_ATOM_NULL;
            if (loop->loses_arrays)
                j->now->facts[i].is_array = false;
        }
        loop->header = block;
        loop->state = j2_keep(j);
    }
}

/// Whether an operation is a phi at the start of a loop. Each of them gets its value at the end of each turn, also where the loop leaves the value alone: it need not
/// be in the register of the phi. The next turn may want that register again, although nobody in this turn has read it to the end, and a loop with two entrances
/// has been entered by some ways that never came past its start.
static bool j2_is_header_phi(const J2 *j, const J2Loop *loop, B2V v)
{
    return !j->b.failed && v > B2_FRAME && !b2_is_constant(v) && j->b.ops[v].op == B2_PHI && v >= j->b.blocks[loop->header].first;
}

/// The end of a turn. The state here has to be the one that the loop began with. Where it is not, the next pass knows better.
static void j2_turn(J2 *j, uint32_t to)
{
    B2 *b = &j->b;
    J2Loop *loop = j->loops[to];
    const J2State *start = loop->state;
    int depth = j->levels[to];

    for (int i = j->first_stack + depth; i < j->count - 1; i++)
        j2_leave_behind(j, i);
    if (!j2_keeps_facts(j, start, true, false))
        loop->loses_shapes = j->again = true;
    if (!j2_keeps_facts(j, start, false, true))
        loop->loses_arrays = j->again = true;
    for (int i = 0; i < j->count; i++)
        if (!start->v[i].is_gone && start->v[i].own == J2_OWNED)
            j2_count(j, i);
    for (int i = 0; i < j->count; i++) {
        const J2Val *was = &start->v[i];
        J2Val *v = &j->v[i];
        J2Header *known = &loop->places[i], before = *known;
        if (i >= j->first_stack + depth && i < j->count - 1)
            continue;
        if (was->is_gone) {
            if (!v->is_gone && !v->is_loose)
                j2_let_go(j, i);
            continue;
        }
        if (v->is_gone) {
            j2_give_up(j);
            return;
        }
        bool is_ref = v->tag == J2_ANYTHING || j2_is_ref(v->tag), is_same = v->stamp == was->stamp;
        if (was->own != J2_OWNED && is_ref && (v->own == J2_OWNED || v->own == J2_HEAP || (v->own == J2_LOCAL && (was->own != J2_LOCAL || was->lender != v->lender)) || (v->own == J2_FOREVER && was->own == J2_FREE)))
            known->owned = true;
        if (was->tag != v->tag && was->tag != J2_ANYTHING) {
            if (was->tag == JS_TAG_INT && v->tag == JS_TAG_FLOAT64)
                known->is_fraction = true;
            else if (!(was->tag == JS_TAG_FLOAT64 && v->tag == JS_TAG_INT))
                known->loses_kind = known->in_frame = known->changes = true;
        }
        if (was->tag == JS_TAG_FLOAT64)
            j2_make_fraction(j, i);
        if (was->home != J2_NO_HOME && !j2_same_home(was, v)) {
            if (was->home == J2_IN_FRAME && (known->in_frame || (was->tag == J2_ANYTHING && known->changes))) {
                j2_flush(j, i, false);
            } else {
                known->loses_home = true;
                known->changes = true;
            }
        }
        if (!is_same && was->payload)
            known->changes = true;
        else if (!is_same && !known->in_frame && !known->is_fraction)
            known->is_written = true;
        if (is_same && was->payload && !j2_is_header_phi(j, loop, was->payload) && !j2_is_named(v, was->payload, was->kind))
            known->loses_names = true;
        if (was->root && !j2_is_named(v, was->root, was->root_kind))
            known->loses_root = true;
        if (v->is_loose && !was->is_loose)
            known->is_loose = true;
        if (is_same && was->home != J2_NO_HOME && !was->payload && v->payload && !known->in_frame && !known->changes)
            known->wants_loaded = true;
        if (was->tag == J2_ANYTHING && was->home == J2_NO_HOME && known->changes)
            known->in_frame = true;
        if (memcmp(&before, known, sizeof(before)))
            j->again = true;
    }
    if (j->again) {
        b2_finish(b, (B2Op){ .op = B2_RET, .a = b2_constant(b, 0), .b = b2_constant(b, 0) });
        return;
    }
    for (int i = 0; i < j->count; i++)
        if (!start->v[i].is_gone && start->v[i].home == J2_NO_HOME && loop->places[i].changes) {
            j2_bring(j, i);
        }
    for (int i = 0; i < j->count; i++) {
        if (i >= j->first_stack + depth && i < j->count - 1)
            continue;
        const J2Val *was = &start->v[i], *v = &j->v[i];
        const J2Header *known = &loop->places[i];
        const bool is_given = !was->payload || j2_is_header_phi(j, loop, was->payload);
        if (j2_is_as(was, v, v, is_given, is_given && (known->changes || known->in_frame || known->is_fraction || known->is_written)))
            continue;
        if (j->b.failed)
            return;
#ifndef NDEBUG
        fprintf(stderr, "jit2: the turn at operation %u, place %d: began with tag %d own %d home %d payload %d root %d loose %d stamp %u, comes back with %d %d %d %d %d %d %u, known: changes %d in_frame %d owned %d loses_home %d loses_kind %d names %d root %d written %d wants_loaded %d fraction %d\n", j->w, i,
            was->tag, was->own, was->home, (int)was->payload, (int)was->root, was->is_loose, was->stamp, v->tag, v->own, v->home, (int)v->payload, (int)v->root, v->is_loose, v->stamp,
            known->changes, known->in_frame, known->owned, known->loses_home, known->loses_kind, known->loses_names, known->loses_root, known->is_written, known->wants_loaded, known->is_fraction);
        abort();
#endif
        j2_give_up(j);
        return;
    }
    int count = 0;
    B2V phis[2 * B2_MOST_MOVES];
    for (int i = 0; i < j->count; i++) {
        const J2Val *was = &start->v[i];
        const bool has_payload = j2_is_header_phi(j, loop, was->payload), has_kind = j2_is_header_phi(j, loop, was->kind);
        if (was->is_gone || !(has_payload || has_kind))
            continue;
        if (count + 2 > B2_MOST_MOVES) {
            j2_give_up(j);
            return;
        }
        const J2Val v = *j2_bring(j, i);
        if (has_payload) {
            phis[count] = was->payload;
            phis[B2_MOST_MOVES + count++] = was->tag == J2_ANYTHING ? j2_bits_of(j, &v) : v.payload;
        }
        if (has_kind) {
            phis[count] = was->kind;
            phis[B2_MOST_MOVES + count++] = j2_tag_of(j, &v);
        }
    }
    for (int i = 0; i < count; i++)
        b2_emit(b, (B2Op){ .op = B2_SET, .a = phis[i], .b = phis[B2_MOST_MOVES + i] });
    b2_jump(b, loop->header);
}
