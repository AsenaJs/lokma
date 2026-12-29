/// Runs the bytecode of a function on tickets. It is a table: for each operation what it takes, what it gives and when it throws. What stands in no table
/// refuses, and so does everything that would throw, that writes to something, that makes an object or that calls. Nothing here knows the engine (wall.h).
#include "wall.h"

typedef enum POpcode {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) PO_##id,
#define def(id, size, n_pop, n_push, f)
#include "../engine/quickjs-opcode.h"
#undef def
#undef DEF
#undef FMT
    PO_COUNT,
} POpcode;

/// One operation in its long form: the short ones say the same about a smaller number.
typedef struct PStep {
    int op;
    int32_t n;
    int next;
} PStep;

static P_SMALL int32_t ev_read(const uint8_t *at, int size)
{
    uint32_t n = 0;
    for (int i = 0; i < size; i++)
        n |= (uint32_t)at[i] << 8 * i;
    return size == 1 ? (int8_t)n : size == 2 ? (int16_t)n : (int32_t)n;
}

static P_SMALL PStep ev_decode(const uint8_t *code, int at)
{
    static const uint8_t sizes[] = {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) size,
#define def(id, size, n_pop, n_push, f)
#include "../engine/quickjs-opcode.h"
#undef def
#undef DEF
#undef FMT
    };
    const int op = code[at];
    const uint8_t *rest = code + at + 1;
    const PStep plain = { op, 0, at + sizes[op] };
#define EV_LONG(long_op, value) (PStep){ long_op, value, plain.next }
#define EV_FOUR(first, long_op) if (op >= first && op < first + 4) return EV_LONG(long_op, op - first);
    EV_FOUR(PO_get_loc0, PO_get_loc)
    EV_FOUR(PO_put_loc0, PO_put_loc)
    EV_FOUR(PO_set_loc0, PO_set_loc)
    EV_FOUR(PO_get_arg0, PO_get_arg)
    EV_FOUR(PO_put_arg0, PO_put_arg)
    EV_FOUR(PO_set_arg0, PO_set_arg)
    EV_FOUR(PO_get_var_ref0, PO_get_var_ref)
#undef EV_FOUR
    if (op >= PO_push_minus1 && op <= PO_push_7)
        return EV_LONG(PO_push_i32, op - PO_push_0);
    switch (op) {
    case PO_push_i8: return EV_LONG(PO_push_i32, ev_read(rest, 1));
    case PO_push_i16: return EV_LONG(PO_push_i32, ev_read(rest, 2));
    case PO_push_const8: return EV_LONG(PO_push_const, rest[0]);
    case PO_get_loc8: return EV_LONG(PO_get_loc, rest[0]);
    case PO_put_loc8: return EV_LONG(PO_put_loc, rest[0]);
    case PO_set_loc8: return EV_LONG(PO_set_loc, rest[0]);
    case PO_inc_loc: case PO_dec_loc: case PO_add_loc: return EV_LONG(op, rest[0]);
    case PO_get_loc: case PO_put_loc: case PO_set_loc: case PO_get_arg: case PO_put_arg: case PO_set_arg: case PO_get_var_ref:
    case PO_get_loc_check: case PO_put_loc_check: case PO_set_loc_uninitialized: case PO_get_var_ref_check:
        return EV_LONG(op, ev_read(rest, 2) & 0xffff);
    case PO_push_i32: case PO_push_const: case PO_push_atom_value: case PO_get_field: case PO_get_field2: case PO_get_var: return EV_LONG(op, ev_read(rest, 4));
    case PO_if_false8: return EV_LONG(PO_if_false, at + 1 + ev_read(rest, 1));
    case PO_if_true8: return EV_LONG(PO_if_true, at + 1 + ev_read(rest, 1));
    case PO_goto8: return EV_LONG(PO_goto, at + 1 + ev_read(rest, 1));
    case PO_goto16: return EV_LONG(PO_goto, at + 1 + ev_read(rest, 2));
    case PO_if_false: case PO_if_true: case PO_goto: return EV_LONG(op, at + 1 + ev_read(rest, 4));
    default: return plain;
    }
#undef EV_LONG
}

/// Looks for a name in an object and in the prototypes above it.
static P_SMALL PTicket ev_find(PDesk *d, PTicket object, PName name)
{
    PTicket value;

    for (PTicket at = object; at != P_NO_TICKET; at = door_proto(d, at)) {
        door_step(d);
        door_pass(d, at);
        PFound found = door_own(d, at, name, &value);
        if (found == P_GETS)
            door_refuse(d, P_WHY("a getter"));
        if (found == P_VALUE)
            return value;
    }
    return P_NO_TICKET;
}

/// `value.name`. Of a simple value only the length of a text is known here.
static P_SMALL PTicket ev_get(PDesk *d, PTicket of, PName name)
{
    PKind kind = door_kind(d, of);

    if (kind == P_STRING && name == door_word(d, P_WORD_LENGTH))
        return door_number(d, door_text_length(d, door_same(d, of)));
    if (kind != P_OBJECT)
        door_refuse(d, P_WHY("a name of a simple value"));
    PTicket value = ev_find(d, of, name);
    return value == P_NO_TICKET ? door_simple(d, P_UNDEFINED, false) : value;
}

/// A key as a name. The conversion of any other kind could run a script.
static P_SMALL PName ev_name(PDesk *d, PTicket key)
{
    PKind kind = door_kind(d, key);

    if (kind != P_STRING && kind != P_NUMBER && kind != P_SYMBOL)
        door_refuse(d, P_WHY("a key of a rare kind"));
    return door_name(d, door_same(d, key));
}

static P_SMALL PTicket ev_global(PDesk *d, PName name)
{
    const PTicket declared = door_globals(d, true);
    PTicket value = P_NO_TICKET;

    door_pass(d, declared);
    PFound found = door_own(d, declared, name, &value);
    if (found == P_NOT_THERE)
        value = ev_find(d, door_globals(d, false), name);
    if (found == P_GETS || value == P_NO_TICKET)
        door_refuse(d, P_WHY("a name that nobody knows"));
    return value;
}

/// 0 or 1, as a value.
static P_SMALL PTicket ev_bool(PDesk *d, bool truth) { return door_simple(d, P_BOOL, truth); }
static P_SMALL bool ev_is_nothing(PKind kind) { return kind == P_UNDEFINED || kind == P_NULL; }

/// `==` where nothing has to be converted.
static P_SMALL bool ev_equal(PDesk *d, PTicket a, PTicket b)
{
    PKind x = door_kind(d, a), y = door_kind(d, b);

    if (ev_is_nothing(x) || ev_is_nothing(y))
        return ev_is_nothing(x) && ev_is_nothing(y);
    if (x != y)
        door_refuse(d, P_WHY("different kinds are compared"));
    return door_compare(d, P_STRICT, a, b);
}

static P_SMALL bool ev_instance(PDesk *d, PTicket value, PTicket type)
{
    if (door_kind(d, type) != P_OBJECT)
        door_refuse(d, P_WHY("instanceof something simple"));
    PPass pass = door_pass(d, type);
    PTicket test = ev_find(d, type, door_word(d, P_WORD_HAS_INSTANCE));
    if (test == P_NO_TICKET || !door_is_engine(d, test, P_HAS_INSTANCE) || (pass != P_SCRIPT && pass != P_ENGINE))
        door_refuse(d, P_WHY("instanceof in another way"));
    if (door_kind(d, value) != P_OBJECT)
        return false;
    PTicket wanted = ev_find(d, type, door_word(d, P_WORD_PROTOTYPE));
    if (wanted == P_NO_TICKET || door_kind(d, wanted) != P_OBJECT)
        door_refuse(d, P_WHY("instanceof without a prototype"));
    for (;;) {
        door_step(d);
        door_pass(d, value);
        value = door_proto(d, value);
        if (value == P_NO_TICKET)
            return false;
        if (door_compare(d, P_STRICT, value, wanted))
            return true;
    }
}

/// The name that `typeof` gives.
static P_SMALL PName ev_typeof(PDesk *d, PTicket t)
{
    static const PWord words[] = { [P_STRING] = P_WORD_STRING, [P_NUMBER] = P_WORD_NUMBER, [P_BOOL] = P_WORD_BOOLEAN, [P_UNDEFINED] = P_WORD_UNDEFINED, [P_NULL] = P_WORD_OBJECT, [P_SYMBOL] = P_WORD_SYMBOL };
    const PKind kind = door_kind(d, t);

    if (kind != P_OBJECT)
        return door_word(d, words[kind]);
    const PPass pass = door_pass(d, t);
    return door_word(d, pass == P_SCRIPT || pass == P_ENGINE ? P_WORD_FUNCTION : P_WORD_OBJECT);
}

/// What the function gives back.
static P_SMALL PTicket ev_run(PDesk *d)
{
    enum { MOST_PLACES = 200 };
    const PCode f = door_own_code(d);
    PTicket places[MOST_PLACES], *vars, *sp;

    if (f.arg_count + f.var_count + f.stack_size + 2 > MOST_PLACES)
        door_refuse(d, P_WHY("a large frame"));
    vars = places + f.arg_count;
    sp = vars + f.var_count;
    for (int i = 0; i < f.arg_count; i++)
        places[i] = door_argument(d, i);
    for (int i = 0; i < f.var_count; i++)
        vars[i] = door_simple(d, P_UNDEFINED, false);
    for (int at = 0;;) {
        const PStep step = ev_decode(f.code, at);
        const int n = step.n;
        door_step(d);
        at = step.next;
#define EV_ONE(value) sp[-1] = (value); break
#define EV_TWO(value) sp[-2] = (value); sp--; break
        switch (step.op) {
        case PO_nop: break;
        case PO_push_i32: *sp++ = door_number(d, n); break;
        case PO_push_const: *sp++ = door_constant(d, n); break;
        case PO_push_atom_value: *sp++ = door_text(d, n); break;
        case PO_push_empty_string: *sp++ = door_text(d, door_word(d, P_WORD_EMPTY)); break;
        case PO_undefined: *sp++ = door_simple(d, P_UNDEFINED, false); break;
        case PO_null: *sp++ = door_simple(d, P_NULL, false); break;
        case PO_push_false: case PO_push_true: *sp++ = ev_bool(d, step.op == PO_push_true); break;
        case PO_push_this:
            if (!f.is_strict && door_kind(d, door_this(d)) != P_OBJECT)
                door_refuse(d, P_WHY("this is made an object"));
            *sp++ = door_this(d);
            break;
        case PO_drop: sp--; break;
        case PO_dup: sp[0] = sp[-1]; sp++; break;
        case PO_dup2: sp[0] = sp[-2]; sp[1] = sp[-1]; sp += 2; break;
        case PO_nip: sp[-2] = sp[-1]; sp--; break;
        case PO_swap: { PTicket t = sp[-1]; sp[-1] = sp[-2]; sp[-2] = t; break; }
        case PO_get_arg: *sp++ = places[n]; break;
        case PO_put_arg: places[n] = *--sp; break;
        case PO_set_arg: places[n] = sp[-1]; break;
        case PO_set_loc_uninitialized: vars[n] = P_NO_TICKET; break;
        case PO_get_loc0_loc1: case PO_get_loc: case PO_get_loc_check:
            for (int i = n; i <= n + (step.op == PO_get_loc0_loc1); i++) {
                if (vars[i] == P_NO_TICKET)
                    door_refuse(d, P_WHY("a variable that is not there yet"));
                *sp++ = vars[i];
            }
            break;
        case PO_put_loc_check:
            if (vars[n] == P_NO_TICKET)
                door_refuse(d, P_WHY("a variable that is not there yet"));
            vars[n] = *--sp;
            break;
        case PO_put_loc: vars[n] = *--sp; break;
        case PO_set_loc: vars[n] = sp[-1]; break;
        case PO_inc_loc: case PO_dec_loc: case PO_add_loc:
            if (vars[n] == P_NO_TICKET)
                door_refuse(d, P_WHY("a variable that is not there yet"));
            vars[n] = step.op == PO_add_loc ? door_compute(d, PO_add, vars[n], *--sp) : door_compute(d, step.op == PO_inc_loc ? PO_inc : PO_dec, vars[n], vars[n]);
            break;
        case PO_get_var_ref: case PO_get_var_ref_check: *sp++ = door_cell(d, door_function(d), n); break;
        case PO_get_var: *sp++ = ev_global(d, n); break;
        case PO_get_field: EV_ONE(ev_get(d, sp[-1], n));
        case PO_get_field2: sp[0] = ev_get(d, sp[-1], n); sp++; break;
        case PO_get_length: EV_ONE(ev_get(d, sp[-1], door_word(d, P_WORD_LENGTH)));
        case PO_get_array_el: EV_TWO(ev_get(d, sp[-2], ev_name(d, sp[-1])));
        case PO_in:
            if (door_kind(d, sp[-1]) != P_OBJECT)
                door_refuse(d, P_WHY("in something simple"));
            {
                PTicket held = P_NO_TICKET;
                PName name = ev_name(d, sp[-2]);
                PFound found = P_NOT_THERE;
                for (PTicket up = sp[-1]; up != P_NO_TICKET && found == P_NOT_THERE; up = door_proto(d, up)) {
                    door_step(d);
                    door_pass(d, up);
                    found = door_own(d, up, name, &held);
                }
                EV_TWO(ev_bool(d, found != P_NOT_THERE));
            }
        case PO_instanceof: EV_TWO(ev_bool(d, ev_instance(d, sp[-2], sp[-1])));
        case PO_strict_eq: case PO_strict_neq: EV_TWO(ev_bool(d, door_compare(d, P_STRICT, sp[-2], sp[-1]) == (step.op == PO_strict_eq)));
        case PO_eq: case PO_neq: EV_TWO(ev_bool(d, ev_equal(d, sp[-2], sp[-1]) == (step.op == PO_eq)));
        case PO_lt: case PO_lte: case PO_gt: case PO_gte: EV_TWO(ev_bool(d, door_compare(d, step.op, sp[-2], sp[-1])));
        case PO_mul: case PO_div: case PO_mod: case PO_add: case PO_sub: case PO_pow: case PO_shl: case PO_sar: case PO_shr: case PO_and: case PO_or: case PO_xor:
            EV_TWO(door_compute(d, step.op, sp[-2], sp[-1]));
        case PO_neg: case PO_plus: case PO_not: case PO_inc: case PO_dec: EV_ONE(door_compute(d, step.op, sp[-1], sp[-1]));
        case PO_post_inc: case PO_post_dec:
            if (door_kind(d, sp[-1]) != P_NUMBER)
                door_refuse(d, P_WHY("no number is counted"));
            sp[0] = door_compute(d, step.op == PO_post_inc ? PO_inc : PO_dec, sp[-1], sp[-1]);
            sp++;
            break;
        case PO_lnot: EV_ONE(ev_bool(d, !door_truth(d, sp[-1])));
        case PO_is_undefined: EV_ONE(ev_bool(d, door_kind(d, sp[-1]) == P_UNDEFINED));
        case PO_is_null: EV_ONE(ev_bool(d, door_kind(d, sp[-1]) == P_NULL));
        case PO_is_undefined_or_null: EV_ONE(ev_bool(d, ev_is_nothing(door_kind(d, sp[-1]))));
        case PO_typeof: EV_ONE(door_text(d, ev_typeof(d, sp[-1])));
        case PO_typeof_is_undefined: EV_ONE(ev_bool(d, ev_typeof(d, sp[-1]) == door_word(d, P_WORD_UNDEFINED)));
        case PO_typeof_is_function: EV_ONE(ev_bool(d, ev_typeof(d, sp[-1]) == door_word(d, P_WORD_FUNCTION)));
        case PO_if_false: case PO_if_true:
            if (door_truth(d, *--sp) == (step.op == PO_if_true))
                at = n;
            break;
        case PO_goto: at = n; break;
        case PO_return: return sp[-1];
        case PO_return_undef: return door_simple(d, P_UNDEFINED, false);
        default: door_refuse(d, P_WHY("an operation that is in no table"));
        }
#undef EV_ONE
#undef EV_TWO
    }
}
